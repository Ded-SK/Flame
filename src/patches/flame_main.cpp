//
// Created by DiaLight on 9/8/2025.
//

#include "flame_main.h"

#include <algorithm>

#include <iostream>
#include <patches/game_version_patch.h>
#include <patches/logging.h>
#include <patches/big_resolution_fix/screen_resolution.h>
#include <stdexcept>
#include <thread>
#include <tools/flame_config.h>
#include "gog_patch.h"
#include "patches/inspect_tools.h"
#include "patches/micro_patches.h"
#include "patches/original_compatible.h"
#include "tools/bug_hunter.h"
#include "tools/command_line.h"
#include "tools/console.h"

#if __has_include(<dk2_research.h>)
#include "dk2_research.h"
#endif
#include "alternative_resources.h"
#include "patches/protocol_dump.h"
#include "patches/welcome_window/welcome_window.h"
#include "patches/wine_support.h"
#include "dk2_functions.h"
#include "dk2_globals.h"
#include <dk2/CWorld.h>
#include <dk2/world/map/MyMapElement.h>
#include <dk2/entities/CPlayer.h>
#include <dk2/entities/CCreature.h>
#include <dk2/entities/CRoom.h>
#include <dk2/entities/data/MyTerrainDataObj.h>
#include <cstring>
#include <cmath>

namespace {

    // v21.2 + v25.0b: Surgical null-pointer guards for 6 verified stock DKII-DX.exe v1.7 crashes:
    //  1) #108 CState_leavingDungeon_195 @ 0x0045A059: [eax+0x27] when 0x004559B0 returns NULL (no Portal)
    //  2)      sub_512D20                @ 0x00512DD6: [eax+0x17B] when arr6DA4A8[terrainIdx] is NULL
    //  3) #1/#117 MyTaskStack_508200+10  @ 0x00508210: [esi+eax*2+0x4678] when player->taskStack (esi) is NULL
    //  4) #5   MyMapElement_sub_454040   @ 0x00454082: [eax+0x18] when sceneObjects[roomId] is NULL
    //  5) #110 CRoom_sub_4E7CD0+C        @ 0x004E7CDC: [eax+0x43E] when room->roomData (eax) is NULL
    //  6) #114 CCreature_4D0E60+42       @ 0x004D0EA2: [edx+0x10FC] when creature->f26_pPlayer_owner (edx) is NULL
    const uintptr_t kLeaveOk   = 0x0045A05Cu;
    const uintptr_t kLeaveNull = 0x0045A0C7u;
    __declspec(naked) void leavingDungeon_195_nullGuard() {
        __asm {
            mov [esp + 0x1C], ebx
            test eax, eax
            jz null_room
            mov eax, [eax + 0x27]
            jmp dword ptr [kLeaveOk]
        null_room:
            jmp dword ptr [kLeaveNull]
        }
    }

    const uintptr_t kSub512Ok   = 0x00512DE3u;
    const uintptr_t kSub512Null = 0x00512EC1u;
    __declspec(naked) void sub_512D20_nullGuard() {
        __asm {
            test eax, eax
            jz null_terrain
            test byte ptr [eax + 0x17B], 8
            jz null_terrain
            jmp dword ptr [kSub512Ok]
        null_terrain:
            jmp dword ptr [kSub512Null]
        }
    }

    const uintptr_t kTask5082Next = 0x00508219u;
    const uintptr_t kTask5082Null = 0x00508279u;
    __declspec(naked) void myTaskStack_508200_nullGuard() {
        __asm {
            test esi, esi
            jz null_taskstack
            cmp word ptr [esi + eax*2 + 0x4678], 0
            jmp dword ptr [kTask5082Next]
        null_taskstack:
            jmp dword ptr [kTask5082Null]
        }
    }

    const uintptr_t kMap4540Ok   = 0x00454082u;
    const uintptr_t kMap4540Null = 0x00454094u;
    __declspec(naked) void myMapElement_454040_nullGuard() {
        __asm {
            mov eax, dword ptr [eax*4 + 0x006EE540]
            test eax, eax
            jz null_map_room
            jmp dword ptr [kMap4540Ok]
        null_map_room:
            jmp dword ptr [kMap4540Null]
        }
    }

    const uintptr_t kRoom4E7COk   = 0x004E7CE9u;
    const uintptr_t kRoom4E7CNull = 0x004E7F64u;
    __declspec(naked) void cRoom_4E7CD0_nullGuard() {
        __asm {
            test eax, eax
            jz null_roomdata
            test byte ptr [eax + 0x43E], 0x10
            jz null_roomdata
            jmp dword ptr [kRoom4E7COk]
        null_roomdata:
            jmp dword ptr [kRoom4E7CNull]
        }
    }

    const uintptr_t kCrea4D0EOk = 0x004D0EA8u;
    __declspec(naked) void cCreature_4D0E60_nullGuard() {
        __asm {
            test edx, edx
            jz null_owner
            mov cl, byte ptr [edx + 0x10FC]
        null_owner:
            jmp dword ptr [kCrea4D0EOk]
        }
    }

    // Flame gameplay bug fixes (all byte-verified against stock DKII-DX.exe v1.7):
    //  7) #76  CTrap::sub_4A9350 @ 0x004A9380: ignore unconscious (0x200000) or Imp-dragged ([+0x3C7]!=0) bodies
    //  8) #24  CState::addAnger  @ 0x00478B8E: do not accrue anger against own Keeper while imprisoned by an enemy
    //  9) #11  CPlayer::tickPayday @ 0x004BE206: accrue owed wage during active CTA instead of skipping Payday for free
    const uintptr_t kTrap4A93Ok   = 0x004A9388u;
    const uintptr_t kTrap4A93Skip = 0x004A937Bu;
    __declspec(naked) void cTrap_4A9350_unconsciousFix() {
        __asm {
            mov eax, dword ptr [esp + 4]
            test eax, eax
            jz trap_skip
            test dword ptr [eax + 0x3E6], 0x200000
            jnz trap_skip
            cmp dword ptr [eax + 0x3C7], 0
            jne trap_skip
            mov edx, dword ptr [esp + 0xC]
            jmp dword ptr [kTrap4A93Ok]
        trap_skip:
            xor eax, eax
            jmp dword ptr [kTrap4A93Skip]
        }
    }

    const uintptr_t kAngerOk   = 0x00478B9Bu;
    const uintptr_t kAngerSkip = 0x00478C25u;
    __declspec(naked) void cState_478B8E_enemyPrisonAngerFix() {
        __asm {
            test byte ptr [ecx + 0x68A], 4
            jnz skip_anger
            cmp dword ptr [esp + 0x14], 0
            jle allow_anger
            movzx edx, word ptr [eax + 0x3CB]
            test edx, edx
            jz allow_anger
            cmp dx, word ptr [eax + 0x28]
            je allow_anger
        skip_anger:
            jmp dword ptr [kAngerSkip]
        allow_anger:
            jmp dword ptr [kAngerOk]
        }
    }

    const uintptr_t kFnIsHeedingCta = 0x004888C0u;
    const uintptr_t kFnAddPayDue    = 0x0048B6B0u;
    const uintptr_t kPayNormal      = 0x004BE20Fu;
    const uintptr_t kPayClear3E2    = 0x004BE233u;
    const uintptr_t kPayNextCre     = 0x004BE239u;
    __declspec(naked) void cPlayer_4BE206_paydayCtaFix() {
        __asm {
            call dword ptr [kFnIsHeedingCta]
            test eax, eax
            jz normal_payday
            cmp dword ptr [esi + 0x3E2], ebx
            jne clear_3e2
            mov ecx, esi
            call dword ptr [kFnAddPayDue]
            add ebp, eax
            mov byte ptr [esi + 0x474], bl
            jmp dword ptr [kPayNextCre]
        clear_3e2:
            jmp dword ptr [kPayClear3E2]
        normal_payday:
            jmp dword ptr [kPayNormal]
        }
    }

    bool patchNByteJmp(uintptr_t addr, const uint8_t *expected, size_t len, void *target) {
        if (len < 5u) return false;
        auto *dst = reinterpret_cast<uint8_t *>(addr);
        if (std::memcmp(dst, expected, len) != 0) return false;
        DWORD oldProt = 0;
        if (!VirtualProtect(dst, len, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        dst[0] = 0xE9;
        int32_t rel = (int32_t) ((uintptr_t) target - (addr + 5u));
        std::memcpy(dst + 1, &rel, 4);
        for (size_t i = 5u; i < len; ++i) dst[i] = 0x90;
        DWORD dummy = 0;
        VirtualProtect(dst, len, oldProt, &dummy);
        FlushInstructionCache(GetCurrentProcess(), dst, len);
        return true;
    }

    void installStockEngineNullGuards() {
        static bool installed = false;
        if (installed) return;
        installed = true;
        static const uint8_t kExpLeave[7]   = {0x89, 0x5C, 0x24, 0x1C, 0x8B, 0x40, 0x27};
        static const uint8_t kExpSub512[7]  = {0xF6, 0x80, 0x7B, 0x01, 0x00, 0x00, 0x08};
        static const uint8_t kExpTask508[9] = {0x66, 0x83, 0xBC, 0x46, 0x78, 0x46, 0x00, 0x00, 0x00};
        static const uint8_t kExpMap454[7]  = {0x8B, 0x04, 0x85, 0x40, 0xE5, 0x6E, 0x00};
        static const uint8_t kExpRoom4E7[7] = {0xF6, 0x80, 0x3E, 0x04, 0x00, 0x00, 0x10};
        static const uint8_t kExpCrea4D0[6] = {0x8A, 0x8A, 0xFC, 0x10, 0x00, 0x00};
        static const uint8_t kExpTrap76[8]  = {0x8B, 0x44, 0x24, 0x04, 0x8B, 0x54, 0x24, 0x0C};
        static const uint8_t kExpAnger24[7] = {0xF6, 0x81, 0x8A, 0x06, 0x00, 0x00, 0x04};
        static const uint8_t kExpPay11[9]   = {0xE8, 0xB5, 0xA6, 0xFC, 0xFF, 0x85, 0xC0, 0x75, 0x2A};
        bool okLeave   = patchNByteJmp(0x0045A055u, kExpLeave,   sizeof(kExpLeave),   (void *) &leavingDungeon_195_nullGuard);
        bool okSub512  = patchNByteJmp(0x00512DD6u, kExpSub512,  sizeof(kExpSub512),  (void *) &sub_512D20_nullGuard);
        bool okTask508 = patchNByteJmp(0x00508210u, kExpTask508, sizeof(kExpTask508), (void *) &myTaskStack_508200_nullGuard);
        bool okMap454  = patchNByteJmp(0x0045407Bu, kExpMap454,  sizeof(kExpMap454),  (void *) &myMapElement_454040_nullGuard);
        bool okRoom4E7 = patchNByteJmp(0x004E7CDCu, kExpRoom4E7, sizeof(kExpRoom4E7), (void *) &cRoom_4E7CD0_nullGuard);
        bool okCrea4D0 = patchNByteJmp(0x004D0EA2u, kExpCrea4D0, sizeof(kExpCrea4D0), (void *) &cCreature_4D0E60_nullGuard);
        bool okTrap76  = patchNByteJmp(0x004A9380u, kExpTrap76,  sizeof(kExpTrap76),  (void *) &cTrap_4A9350_unconsciousFix);
        bool okAnger24 = patchNByteJmp(0x00478B8Eu, kExpAnger24, sizeof(kExpAnger24), (void *) &cState_478B8E_enemyPrisonAngerFix);
        bool okPay11   = patchNByteJmp(0x004BE206u, kExpPay11,   sizeof(kExpPay11),   (void *) &cPlayer_4BE206_paydayCtaFix);
        patch::log::dbg("[engine_guards] stock guards: leave195=%d sub512=%d task508=%d map454=%d room4E7=%d crea4D0=%d | fixes: trap76=%d anger24=%d pay11=%d",
                        (int) okLeave, (int) okSub512, (int) okTask508, (int) okMap454, (int) okRoom4E7, (int) okCrea4D0,
                        (int) okTrap76, (int) okAnger24, (int) okPay11);
    }

}  // namespace


flame_config::define_flame_option<bool> o_console(
    "flame:console", flame_config::OG_Config,
    "Show console window to see logs\n",
    false
);
flame_config::define_flame_option<bool> o_windowed(
    "flame:windowed", flame_config::OG_Config,
    "Open game in windowed mode\n",
    false
);
flame_config::define_flame_option<bool> o_single_core(
    "flame:single-core", flame_config::OG_Config,
    "Limit game threading to one core\n"
    "This is what gog patches doing by default but in some cases they might be disabled\n"
    "Added this option as duplicate of gog:misc:SingleCore, but it will work in all cases\n"
    "",
    true
);
flame_config::define_flame_option<bool> o_skip_launcher(
    "flame:skip-launcher", flame_config::OG_Config,
    "Do not show flame launcher. Works only from command line\n"
    "DKII-DX.EXE -skip-launcher",
    false
);


void patch::flameInit(int argc, const char **argv) {
    command_line_init(argc, argv);
    initConsole(false);
    bug_hunter::init();

    if (cmdl::hasFlag("h") || cmdl::hasFlag("help") || cmdl::hasFlag("-help")) {
        initConsole();
        flame_config::help();
        std::cout << '\n' << "Press a key to continue...";
        std::cin.get();
        return;
    }
    if (cmdl::hasFlag("v") || cmdl::hasFlag("version") || cmdl::hasFlag("-version")) {
        initConsole();
        std::string version = "<unknown>";
        if(auto *ver = patch::game_version_patch::getFileVersion()) version = ver;
        std::replace(version.begin(), version.end(), '\n', ' ');
        std::cout << "DKII" << version << std::endl;
        std::cout << '\n' << "Press a key to continue...";
        std::cin.get();
        return;
    }

    {
        std::string config = "flame/config.toml";
        auto it = cmdl::dict.find("c");
        if (it == cmdl::dict.end()) it = cmdl::dict.find("-config");
        if (it != cmdl::dict.end()) {
            if (!it->second.empty()) config = it->second;
        }
        flame_config::load(config);
    }

    auto skipLauncher = flame_config::get_cmdl_option(o_skip_launcher.path);
    if(skipLauncher.ty != flame_config::VT_Boolean || !skipLauncher.bool_value) {
        patch::welcome_window::welcome_data_t res;
        res.win32_class_name = L"Flame_win32";
        res.win32_title = L"Dungeon Keeper 2 \x2014 Flame";
        res.win32_size = {440, 660};
        patch::welcome_window::imgui_main(res);  // long blocking call
        if(!res.play) {
            flameCleanup();
            ExitProcess(0);
        }
    }

    flame_config::save();
    // in windowed mode we can attach console with flag
    if(o_console.get()) {
        initConsole();
    }

    if (*o_single_core) {
        HANDLE hProc = GetCurrentProcess();
        SetProcessAffinityMask(hProc, 1);
    }
    if(o_windowed.get()) {
        o_gog_enabled.set_tmp(false);  // gog is incompatible with windowed mode
        patch::control_windowed_mode::enabled = true;
    }

    patch::alternative_resources::init();
    patch::wine_support::init();
    patch::inspect_tools::init();
    patch::multi_interface_fix::init();
    patch::original_compatible::init();
    patch::protocol_dump::init();
    patch::screen_resolution::init();
    installStockEngineNullGuards();

#if __has_include(<dk2_research.h>)
    bug_hunter::init_keyWatcher();
#endif
    if(*o_gog_enabled) gog::patch_init();
}

void patch::flameCleanup() {
#if __has_include(<dk2_research.h>)
    bug_hunter::stop_keyWatcher();
#endif
    if (flame_config::changed()) flame_config::save();
}

void patch::flameStaticCleanup() {
    // all global dk2 objects destructors was called
    patch::log::dbg("flame static cleanup");
    if (flame_config::changed()) flame_config::save();
}

void patch::tickEngineGameplayFixes(dk2::CWorld *world) {
    if (!world) return;
    uint32_t tick = world->getGameTick();
    struct StuckTrack {
        int32_t lastX = 0;
        int32_t lastY = 0;
        uint16_t stillTicks = 0;
        uint16_t lastPlayerId = 0;
        uint8_t lastTypeId = 0;
        uint32_t lastSeenTick = 0;
    };
    static StuckTrack s_track[4096];
    static uint32_t s_lastRunTick = 0;
    static dk2::CWorld *s_lastWorld = nullptr;
    if (world != s_lastWorld || tick <= 2u || tick < s_lastRunTick) {
        std::memset(s_track, 0, sizeof(s_track));
        s_lastWorld = world;
        s_lastRunTick = tick;
        return;
    }
    if ((tick - s_lastRunTick) < 20u) return;
    uint32_t dt = tick - s_lastRunTick;
    s_lastRunTick = tick;

    int mapW = world->v_getCMapWidth_508FA0();
    int mapH = world->v_getCMapHeight_508FB0();
    if (mapW <= 4 || mapH <= 4 || mapW > 512 || mapH > 512) return;

    auto isWalkableSafeTile = [&](int x, int y) -> bool {
        if (x < 2 || y < 2 || x >= mapW - 2 || y >= mapH - 2) return false;
        if (!world->v_testCoordsInBounds_509090((uint32_t) x, (uint32_t) y)) return false;
        dk2::MyMapElement *me = world->v_getMapElem(x, y);
        if (!me) return false;
        dk2::MyTerrainDataObj *td = world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
        if (!td) return false;
        return (td->_flags & 0x03) == 0;
    };

    int pGuard = 0;
    for (uint16_t pTag = world->playerList.allocatedList;
         pTag > 0u && pTag < 4096u && dk2::sceneObjectsPresent[pTag] && pGuard < 32;
         ++pGuard) {
        dk2::CPlayer *pl = (dk2::CPlayer *) dk2::sceneObjects[pTag];
        if (!pl) break;
        uint16_t nextPTag = pl->nextIdx;
        uint16_t pId = pl->f0_tagId;
        bool ctaActive = (pl->playerFlags & 4u) != 0u;

        int cGuard = 0;
        for (uint16_t cTag = pl->ownedCreature_first;
             cTag > 0u && cTag < 4096u && dk2::sceneObjectsPresent[cTag] && cGuard < 512;
             ++cGuard) {
            dk2::CCreature *c = (dk2::CCreature *) dk2::sceneObjects[cTag];
            if (!c) break;
            uint16_t nextCTag = c->fC_playerNodeY;

            if (c->f0_tagId > 0u && c->f0_tagId < 4096u && c->f3C_health > 0
                && !pl->hasThingInHand(c->f0_tagId)
                && (c->stateFlags & 0x00200001u) == 0u
                && c->cstate.currentStateId != 0xD8
                && c->cstate.currentStateId != 0x4C) {
                StuckTrack &tr = s_track[c->f0_tagId];
                if (tr.lastSeenTick == 0u || (tick - tr.lastSeenTick) > 60u
                    || tr.lastTypeId != c->typeId || tr.lastPlayerId != pId
                    || std::abs(c->f16_pos.x - tr.lastX) > 256
                    || std::abs(c->f16_pos.y - tr.lastY) > 256) {
                    tr.lastX = c->f16_pos.x;
                    tr.lastY = c->f16_pos.y;
                    tr.lastTypeId = c->typeId;
                    tr.lastPlayerId = pId;
                    tr.stillTicks = 0u;
                } else {
                    tr.stillTicks = (uint16_t) std::min<uint32_t>(10000u, (uint32_t) tr.stillTicks + dt);
                }
                tr.lastSeenTick = tick;

                int tx = (int) (c->f16_pos.x >> 12);
                int ty = (int) (c->f16_pos.y >> 12);
                dk2::MyMapElement *curMe = (tx >= 1 && ty >= 1 && tx < mapW - 1 && ty < mapH - 1)
                                           ? world->v_getMapElem(tx, ty) : nullptr;

                // Fix Flame #66: Imps freeze permanently when 2+ Imps grab the same wounded/unconscious rescue task.
                if (c->typeId == 1u && c->isInBattleFlag == 0 && tr.stillTicks >= 60u) {
                    int st = c->cstate.currentStateId;
                    bool staleDrag = false;
                    if (c->draggingId > 0u && c->draggingId < 4096u) {
                        if (!dk2::sceneObjectsPresent[c->draggingId]) {
                            staleDrag = true;
                        } else {
                            dk2::CThing *tObj = (dk2::CThing *) dk2::sceneObjects[c->draggingId];
                            if (tObj && tObj->fE_type == 0) {
                                dk2::CCreature *dragged = (dk2::CCreature *) tObj;
                                int ddx = std::abs((int) (dragged->f16_pos.x >> 12) - tx);
                                int ddy = std::abs((int) (dragged->f16_pos.y >> 12) - ty);
                                if (dragged->f3C_health <= 0 || (dragged->stateFlags & 0x00200000u) == 0u
                                    || ddx > 3 || ddy > 3 || tr.stillTicks >= 140u) {
                                    staleDrag = true;
                                }
                            }
                        }
                    } else if (st >= 30 && st <= 65 && st != 38 && st != 39) {
                        // Imp stuck in a carry/rescue substate next to an already-being-dragged unconscious unit
                        int g2 = 0;
                        for (uint16_t oTag = pl->ownedCreature_first;
                             oTag > 0u && oTag < 4096u && dk2::sceneObjectsPresent[oTag] && g2 < 256;
                             ++g2) {
                            dk2::CCreature *oc = (dk2::CCreature *) dk2::sceneObjects[oTag];
                            if (!oc) break;
                            if (oc != c && (oc->stateFlags & 0x00200000u) != 0u && oc->beingDragged != 0
                                && std::abs((int) (oc->f16_pos.x >> 12) - tx) <= 2
                                && std::abs((int) (oc->f16_pos.y >> 12) - ty) <= 2) {
                                staleDrag = true;
                                break;
                            }
                            if (oc->fC_playerNodeY == oTag) break;
                            oTag = oc->fC_playerNodeY;
                        }
                    }
                    if (staleDrag) {
                        if (c->draggingId != 0u) c->sub_48B500();
                        c->setCurrentState_48AD30(0x0A);  // Reset frozen Imp cleanly to Idle
                        tr.stillTicks = 0u;
                    }
                }

                // Fix Flame #59 & #12: Newborn Skeletons in own Prison get stuck in the Prison door when CTA is active.
                if (c->typeId == 9u && ctaActive && c->prisonOwner == 0u && c->isInBattleFlag == 0
                    && tr.stillTicks >= 40u && curMe
                    && (std::abs((int) pl->callToArmsPositionX - tx)
                        + std::abs((int) pl->callToArmsPositionY - ty)) > 4) {
                    bool nearOwnPrison = curMe->sub_453A20(11) != 0;
                    if (!nearOwnPrison) {
                        static const int kD4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                        for (int d = 0; d < 4; ++d) {
                            dk2::MyMapElement *nb = world->v_getMapElem(tx + kD4[d][0], ty + kD4[d][1]);
                            if (nb && nb->sub_453A20(11) != 0 && (nb->_playerIdFFF & 0x0FFFu) == pId) {
                                nearOwnPrison = true;
                                break;
                            }
                        }
                    }
                    if (nearOwnPrison) {
                        int bestX = -1, bestY = -1;
                        for (int rad = 1; rad <= 3 && bestX < 0; ++rad) {
                            for (int dy = -rad; dy <= rad && bestX < 0; ++dy) {
                                for (int dx = -rad; dx <= rad && bestX < 0; ++dx) {
                                    if (std::max(std::abs(dx), std::abs(dy)) != rad) continue;
                                    int nx = tx + dx, ny = ty + dy;
                                    if (!isWalkableSafeTile(nx, ny)) continue;
                                    dk2::MyMapElement *nme = world->v_getMapElem(nx, ny);
                                    if (!nme || nme->sub_453A20(11) != 0) continue;
                                    uint16_t nOwn = (uint16_t) (nme->_playerIdFFF & 0x0FFFu);
                                    if (nOwn != pId && nOwn != dk2::g_neutralPlayerId && nOwn != 0u) continue;
                                    bestX = nx; bestY = ny;
                                }
                            }
                        }
                        if (bestX > 0) {
                            dk2::Vec3i dst = {(bestX << 12) + 2048, (bestY << 12) + 2048, c->f16_pos.z};
                            c->fun_4B5560(&dst);
                            c->lastPosition = dst;
                            c->pilotNavigation.calcPath_setPosVel_4D1070(c);
                            tr.stillTicks = 0u;
                        }
                    }
                }

                // Fix Flame #78: Vampires & creatures stranded inside Temple water pool (after >=80t motionless,
                // safely beyond any legitimate Temple sacrifice which resolves immediately on drop!).
                if (c->typeId != 1u && c->prisonOwner == 0u && c->isInBattleFlag == 0
                    && tr.stillTicks >= 80u && curMe
                    && curMe->sub_453A20(13) != 0 && curMe->sub_454110() != 0) {
                    uint16_t rTag = (uint16_t) (curMe->_roomIdFFF & 0x0FFFu);
                    if (rTag > 0u && rTag < 4096u && dk2::sceneObjectsPresent[rTag]) {
                        dk2::CRoom *temple = (dk2::CRoom *) dk2::sceneObjects[rTag];
                        if (temple && !temple->destroyed && temple->typeId == 13u) {
                            int bestX = -1, bestY = -1, bestDist = 9999;
                            dk2::Pos2ub loc = temple->firstSlab;
                            for (int s = 0; s < 128 && (loc.x || loc.y); ++s) {
                                if (!world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                                dk2::MyMapElement *me = world->v_getMapElem((int) loc.x, (int) loc.y);
                                if (!me) break;
                                if ((me->_roomIdFFF & 0x0FFFu) == rTag && me->sub_454110() == 0) {
                                    int d = std::abs((int) loc.x - tx) + std::abs((int) loc.y - ty);
                                    if (d < bestDist) {
                                        bestDist = d;
                                        bestX = (int) loc.x;
                                        bestY = (int) loc.y;
                                    }
                                }
                                if (me->nextSlab.x == loc.x && me->nextSlab.y == loc.y) break;
                                loc = me->nextSlab;
                            }
                            if (bestX > 0) {
                                dk2::Vec3i dst = {(bestX << 12) + 2048, (bestY << 12) + 2048, c->f16_pos.z};
                                c->fun_4B5560(&dst);
                                c->lastPosition = dst;
                                c->pilotNavigation.calcPath_setPosVel_4D1070(c);
                                tr.stillTicks = 0u;
                            }
                        }
                    }
                }
            }

            if (nextCTag == cTag) break;
            cTag = nextCTag;
        }

        if (nextPTag == pTag) break;
        pTag = nextPTag;
    }
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    switch(fdwReason) {
    case DLL_PROCESS_ATTACH:
        break;
    case DLL_THREAD_ATTACH:
        // Do thread-specific initialization.
        break;
    case DLL_THREAD_DETACH:
        // Do thread-specific cleanup.
        break;
    case DLL_PROCESS_DETACH:
        if (lpvReserved != nullptr) {
            break; // do not do cleanup if process termination scenario
        }
        // Perform any necessary cleanup.
        break;
    }
    return TRUE;
}
