// Dual-Brain A/B Arena guest DLL entry point (compiled ONLY under FLAME_LEGACY_BRAIN_DLL=1).
// Links strictly against DKII.dll + local copies of MyComputerPlayer & smart_ai/*.cpp (0 hooks on DKII-DX.EXE!).

#include "patches/legacy_brain_abi.h"

#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include <dk2/CWorld.h>
#include <dk2/MyComputerPlayer.h>
#include <dk2/entities/CCreature.h>
#include <dk2/entities/CDeadBody.h>
#include <dk2/entities/CObject.h>
#include <dk2/entities/CPlayer.h>
#include <dk2/entities/CThing.h>
#include <dk2/entities/data/MyRoomDataObj.h>
#include <dk2/utils/Vec3i.h>
#include <dk2/world/map/MyMapElement.h>
#include <dk2_globals.h>

#include "dk2/room_type.h"
#include "patches/ai_sandbox.h"
#include "patches/logging.h"
#include "patches/micro_patches.h"
#include "patches/original_compatible.h"
#include "patches/smart_ai.h"
#include "tools/command_line.h"
#include "tools/flame_config.h"

namespace {
    struct LegacyGuestState {
        LegacyBrainHostApi host;
        std::string brainTag = "legacy";
        bool initialized = false;
    };

    LegacyGuestState g_guest;

    void emitGuestLogLine(const char *raw) {
        if (!raw || !raw[0] || !g_guest.host.logLine) return;
        char buf[2304];
        const char *tag = g_guest.brainTag.empty() ? "legacy" : g_guest.brainTag.c_str();
        if (std::strncmp(raw, "[smart_ai]", 10) == 0) {
            std::snprintf(buf, sizeof(buf), "[legacy_ai:%s]%s", tag, raw + 10);
        } else {
            std::snprintf(buf, sizeof(buf), "[legacy_ai:%s] %s", tag, raw);
        }
        g_guest.host.logLine(buf);
    }
}  // namespace

// ---- Minimal self-contained stubs required by MyComputerPlayer, smart_ai/* & flame_config ----
namespace cmdl {
    std::map<std::string, std::string> dict;
    std::vector<std::string> flags;
    bool hasFlag(const std::string &name) {
        for (const std::string &f : flags) {
            if (f == name) return true;
        }
        return false;
    }
}  // namespace cmdl

bool initConsole(bool) { return true; }

void toLowerCase(std::string &s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char) std::tolower(c); });
}

const char *CRoom_typeId_toString(int ty) {
    switch (ty) {
#define _CRoom_typeId_toString(id, pascalName) case CRoom_typeId_##pascalName: return #pascalName;
        CRoom_types(_CRoom_typeId_toString)
#undef _CRoom_typeId_toString
        default: return "Unknown";
    }
}

namespace patch::game_version_patch {
    char *getFileVersion() {
        static const char kVer[] = "LegacyBrain";
        return const_cast<char *>(kVer);
    }
}

namespace patch::override_max_room_count {
    flame_config::define_flame_option<int> o_legacyRoomsLimit(
        "flame:experimental:rooms-limit", flame_config::OG_Config,
        "Extending rooms limit. DK2 1.7 value is 96. max value: 255\n",
        255
    );
    uint8_t getLimit() {
        int lim = o_legacyRoomsLimit.get();
        return (uint8_t) std::clamp(lim, 96, 255);
    }
}

// Engine trampolines for the 4 DK2 methods replaced in Flame.dll (excluded from dkii.lib).
// Resolve via Flame.dll exports FIRST so fairHandDrops & fairRoomPayment run identically for Legacy & Current!
namespace {
    struct FlameBridgeFns {
        bool resolved = false;
        void *fnBelongsTo = nullptr;
        void *fnDropThingFromHand = nullptr;
        void *fnFun4C5B40 = nullptr;
        void *fnDestroyRoom = nullptr;
    };

    FlameBridgeFns g_bridge;

    void resolveFlameBridge() {
        if (g_bridge.resolved) return;
        g_bridge.resolved = true;
        HMODULE hFlame = GetModuleHandleA("Flame.dll");
        if (hFlame) {
            g_bridge.fnBelongsTo = (void *) GetProcAddress(hFlame, "?_belongsTo@CCreature@dk2@@QAEHF@Z");
            g_bridge.fnDropThingFromHand = (void *) GetProcAddress(hFlame, "?dropThingFromHand@CPlayer@dk2@@QAEHPAUVec3i@2@PAG@Z");
            g_bridge.fnFun4C5B40 = (void *) GetProcAddress(hFlame, "?fun_4C5B40@CPlayer@dk2@@QAEHIIHHH@Z");
            g_bridge.fnDestroyRoom = (void *) GetProcAddress(hFlame, "?destroyRoom@CPlayer@dk2@@QAEHHHH@Z");
        }
        if (!g_bridge.fnBelongsTo) g_bridge.fnBelongsTo = (void *) (uintptr_t) 0x0048E6A0u;
        if (!g_bridge.fnDropThingFromHand) g_bridge.fnDropThingFromHand = (void *) (uintptr_t) 0x004BC710u;
        if (!g_bridge.fnFun4C5B40) g_bridge.fnFun4C5B40 = (void *) (uintptr_t) 0x004C5B40u;
        if (!g_bridge.fnDestroyRoom) g_bridge.fnDestroyRoom = (void *) (uintptr_t) 0x004C5DB0u;
    }
}  // namespace

namespace dk2 {
    BOOL CCreature::_belongsTo(int16_t playerId) {
        resolveFlameBridge();
        using Fn = BOOL (__thiscall *)(CCreature *, int16_t);
        return reinterpret_cast<Fn>(g_bridge.fnBelongsTo)(this, playerId);
    }

    int CPlayer::dropThingFromHand(Vec3i *a2_pos, uint16_t *a3_pDirection) {
        resolveFlameBridge();
        using Fn = int (__thiscall *)(CPlayer *, Vec3i *, uint16_t *);
        return reinterpret_cast<Fn>(g_bridge.fnDropThingFromHand)(this, a2_pos, a3_pDirection);
    }

    int CPlayer::fun_4C5B40(uint32_t a2_x, uint32_t a3_y, int a4_roomTypeId, int a5_freeFlag, int a6_bool) {
        resolveFlameBridge();
        using Fn = int (__thiscall *)(CPlayer *, uint32_t, uint32_t, int, int, int);
        return reinterpret_cast<Fn>(g_bridge.fnFun4C5B40)(this, a2_x, a3_y, a4_roomTypeId, a5_freeFlag, a6_bool);
    }

    int CPlayer::destroyRoom(int a2_x, int a3_y, int a4_flag) {
        resolveFlameBridge();
        using Fn = int (__thiscall *)(CPlayer *, int, int, int);
        return reinterpret_cast<Fn>(g_bridge.fnDestroyRoom)(this, a2_x, a3_y, a4_flag);
    }

    bool checkPlayerAllowToDrop(CWorld *world, uint16_t playerTagId, CThing *thingInHand, int a4_x, int a5_y) {
        if (!world || !thingInHand) return false;
        if (thingInHand->fE_type == 0) {
            CCreature *creature = (CCreature *) thingInHand;
            MyMapElement *a5_ya = world->v_getMapElem(a4_x, a5_y);
            if (!a5_ya) return false;
            if (!world->v_sub_509310(a4_x, a5_y, playerTagId, creature->typeId)) {
                unsigned int stateFlags2 = creature->stateFlags2;
                return (stateFlags2 & 0x100u) != 0u
                       && a5_ya->arr6DA4A8_idx == 35
                       && (stateFlags2 & 0x400u) == 0u;
            }
            if (playerTagId != creature->f24_playerId) {
                if (a5_ya->sub_453A20(3) && a5_ya->fC == 4) return false;
            }
            unsigned int stateFlags2 = creature->stateFlags2;
            if ((stateFlags2 & 0x100u) != 0u && (stateFlags2 & 0x400u) == 0u) {
                if ((a5_ya->_roomIdFFF & 0xFFFu) == 0u) return true;
                if ((!a5_ya->sub_453A20(11) && !a5_ya->sub_453A20(13) && !a5_ya->sub_453A20(16))
                    || !a5_ya->sub_454110()) {
                    return !a5_ya->sub_453A20(12);
                }
                return false;
            }
            return true;
        }
        if (thingInHand->fE_type == 2)
            return world->v_sub_509340(a4_x, a5_y, playerTagId, ((CObject *) thingInHand)->typeId) != 0;
        if (thingInHand->fE_type == 6)
            return world->v_sub_509370(a4_x, a5_y, playerTagId, ((CDeadBody *) thingInHand)->typeId) != 0;
        return true;
    }
}  // namespace dk2

namespace patch::original_compatible {
    bool enable = false;
}

namespace patch::response_to_threat_fix {
    bool enabled = true;
}

namespace patch::blocking_response_to_threat_fix {
    bool enabled = true;
}

namespace patch::live_hud {
    bool isSpectatorModeActive() { return false; }
}

namespace patch::log {
    void dbg(const char *format, ...) {
        if (!format) return;
        char msg[2048];
        va_list args;
        va_start(args, format);
        std::vsnprintf(msg, sizeof(msg), format, args);
        va_end(args);
        emitGuestLogLine(msg);
    }
    void spmsg(const char *, ...) {}
    void sock(const char *, ...) {}
    void data(const char *, ...) {}
    void gdata(const char *, ...) {}
    void err(const char *format, ...) {
        if (!format) return;
        char msg[2048];
        va_list args;
        va_start(args, format);
        std::vsnprintf(msg, sizeof(msg), format, args);
        va_end(args);
        emitGuestLogLine(msg);
    }
    void v_weanetr(const char *, va_list) {}
}  // namespace patch::log

namespace patch::ai_sandbox {
    bool enabled() { return true; }
    bool isHiddenWindow() { return true; }
    void setHiddenWindow(bool) {}
    bool skipIntro() { return true; }
    bool fairPaymentAll() { return false; }
    int fastForwardTicks() { return 1; }
    int maxMatchTicks() { return 35000; }
    int seedOverride() { return (int) g_guest.host.seedOverride; }
    void reset() {}
    bool onFrontEndMain(dk2::CFrontEndComponent *) { return false; }
    void onWorldTick(dk2::CWorld *) {}
    void onSessionStopped(dk2::CWorld *) {}
    bool isCurrentPlayerForcedVanilla() { return false; }
    ScopedPlayerEval::ScopedPlayerEval(const dk2::CPlayer *) : prevForcedVanilla_(false) {}
    ScopedPlayerEval::~ScopedPlayerEval() = default;
}  // namespace patch::ai_sandbox

// ---- Exported C-ABI (10 functions) ----
extern "C" {

__declspec(dllexport) int __cdecl legacy_ai_init(const LegacyBrainHostApi *host) {
    if (!host || host->abiVersion != kLegacyBrainAbiVersion) {
        return 0;
    }
    g_guest.host = *host;
    g_guest.brainTag = (host->brainTag && host->brainTag[0]) ? host->brainTag : "legacy";

    if (host->configTomlPath && host->configTomlPath[0]) {
        std::string cfgPath(host->configTomlPath);
        flame_config::load(cfgPath);
    }
    // Critical: prevent guest DLL from opening a second FILE* handle to the host's log file!
    // Update cached define_flame_option::value directly via iterateDefinedOptions so guest aiLog()
    // skips fopen() completely and routes 100% of log lines via patch::log::dbg -> host->logLine().
    flame_config::iterateDefinedOptions([](flame_config::defined_flame_option &opt) {
        if (!opt.path) return;
        if (std::strcmp(opt.path, "flame:ai:log-file") == 0
            || std::strcmp(opt.path, "flame:ai:player-telemetry-log") == 0) {
            opt.value = flame_config::flame_value("");
        } else if (std::strcmp(opt.path, "flame:ai:match-logs") == 0) {
            opt.value = flame_config::flame_value(false);
        }
    });

    patch::smart_ai::reset();
    g_guest.initialized = true;
    emitGuestLogLine("legacy-brain initialized cleanly (ABI v1)");
    return 1;
}

__declspec(dllexport) void __cdecl legacy_ai_shutdown() {
    if (g_guest.initialized) {
        patch::smart_ai::reset();
        g_guest.initialized = false;
    }
    g_guest.host = LegacyBrainHostApi{};
}

__declspec(dllexport) void __cdecl legacy_ai_reset() {
    if (!g_guest.initialized) return;
    patch::smart_ai::reset();
}

__declspec(dllexport) void __cdecl legacy_ai_on_match_start(dk2::CWorld *world, int hasSave, const char *saveName) {
    if (!g_guest.initialized) return;
    patch::smart_ai::onMatchStart(world, hasSave != 0, saveName);
}

__declspec(dllexport) int __cdecl legacy_ai_tick(dk2::MyComputerPlayer *cp) {
    if (!g_guest.initialized || !cp) return 0;
    return cp->tick();
}

__declspec(dllexport) char __cdecl legacy_ai_tick_respond_to_attack(dk2::MyComputerPlayer *cp, char tendancySpeed) {
    if (!g_guest.initialized || !cp) return 0;
    return cp->tickRespondToAttack(tendancySpeed);
}

__declspec(dllexport) void __cdecl legacy_ai_scan_gold(dk2::MyComputerPlayer *cp) {
    if (!g_guest.initialized || !cp) return;
    cp->fun_501C10();
}

__declspec(dllexport) int __cdecl legacy_ai_is_room_build_disabled(dk2::MyComputerPlayer *cp, int roomTypeId) {
    if (!g_guest.initialized || !cp) return 0;
    if (patch::smart_ai::isRoomBuildDisabled(cp, roomTypeId)) {
        patch::smart_ai::logRoomBuildBlocked(cp, roomTypeId, "build");
        return 1;
    }
    return 0;
}

__declspec(dllexport) void __cdecl legacy_ai_note_room_payment_shortfall(dk2::CPlayer *pl, int roomTypeId, int, int) {
    if (!g_guest.initialized || !pl || !pl->pComputerPlayer || !dk2::g_pCWorld) return;
    if (patch::smart_ai::enabled() && patch::smart_ai::fairRoomPayment()) {
        auto *rData = dk2::g_pCWorld->v_f98_50D0B0_getMyRoomDataObj((uint8_t) roomTypeId);
        uint32_t moneyCost = rData ? (uint32_t) rData->moneyCost : 0u;
        uint32_t curMoney = (uint32_t) (pl->money > 0 ? pl->money : 0);
        patch::smart_ai::noteFairRoomPaymentShortfall(pl->pComputerPlayer, roomTypeId, moneyCost, curMoney);
    }
}

__declspec(dllexport) int __cdecl legacy_ai_resolve_fair_hand_drop(dk2::CPlayer *pl, dk2::CThing *thing,
                                                                   const dk2::Vec3i *inPos, dk2::Vec3i *outPos) {
    if (!g_guest.initialized || !pl || !thing || !inPos || !outPos) return 1;
    if (patch::smart_ai::enabled() && patch::smart_ai::fairHandDrops()) {
        return patch::smart_ai::resolveFairHandDropPos(pl, thing, *inPos, *outPos) ? 1 : 0;
    }
    *outPos = *inPos;
    return 1;
}

__declspec(dllexport) int __cdecl legacy_ai_select_next_room(dk2::MyComputerPlayer *cp) {
    if (!g_guest.initialized || !cp) return 0;
    return cp->fun_4F93B0();
}

__declspec(dllexport) int __cdecl legacy_ai_set_ai_level(dk2::CPlayer *pl, int level) {
    if (!g_guest.initialized || !pl || !pl->pComputerPlayer) return 0;
    if (patch::smart_ai::enabled() && patch::smart_ai::disableMapAiLevelOverride()) {
        dk2::CWorld *world = pl->pComputerPlayer->world;
        if (world) {
            char mapNameCopy[64] = {};
            std::strncpy(mapNameCopy, (const char *) world->gap9D80, sizeof(mapNameCopy) - 1);
            uint8_t savedFirstByte = world->gap9D80[0];
            world->gap9D80[0] = 0;
            pl->pComputerPlayer->setAiLevel(level);
            world->gap9D80[0] = savedFirstByte;
            patch::smart_ai::logMapAiLevelOverrideDisabled(pl->pComputerPlayer, level, mapNameCopy);
            patch::smart_ai::apply(pl->pComputerPlayer);
            return 1;
        }
    }
    pl->pComputerPlayer->setAiLevel(level);
    patch::smart_ai::apply(pl->pComputerPlayer);
    return 1;
}

}  // extern "C"
