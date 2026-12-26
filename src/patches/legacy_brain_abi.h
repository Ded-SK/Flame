#ifndef FLAME_LEGACY_BRAIN_ABI_H
#define FLAME_LEGACY_BRAIN_ABI_H

#include <cstdint>

namespace dk2 {
    struct CWorld;
    struct CPlayer;
    struct CThing;
    struct MyComputerPlayer;
    struct Vec3i;
}

static constexpr uint32_t kLegacyBrainAbiVersion = 1u;

struct LegacyBrainHostApi {
    uint32_t abiVersion = kLegacyBrainAbiVersion;
    void (__cdecl *logLine)(const char *line) = nullptr;
    const char *configTomlPath = nullptr;
    const char *brainTag = nullptr;
    int32_t seedOverride = 0;
};

using FnLegacyAiInit = int (__cdecl *)(const LegacyBrainHostApi *host);
using FnLegacyAiShutdown = void (__cdecl *)();
using FnLegacyAiReset = void (__cdecl *)();
using FnLegacyAiOnMatchStart = void (__cdecl *)(dk2::CWorld *world, int hasSave, const char *saveName);
using FnLegacyAiTick = int (__cdecl *)(dk2::MyComputerPlayer *cp);
using FnLegacyAiTickRespondToAttack = char (__cdecl *)(dk2::MyComputerPlayer *cp, char tendancySpeed);
using FnLegacyAiScanGold = void (__cdecl *)(dk2::MyComputerPlayer *cp);
using FnLegacyAiIsRoomBuildDisabled = int (__cdecl *)(dk2::MyComputerPlayer *cp, int roomTypeId);
using FnLegacyAiNoteRoomPaymentShortfall = void (__cdecl *)(dk2::CPlayer *pl, int roomTypeId, int x, int y);
using FnLegacyAiResolveFairHandDrop = int (__cdecl *)(dk2::CPlayer *pl, dk2::CThing *thing,
                                                      const dk2::Vec3i *inPos, dk2::Vec3i *outPos);
using FnLegacyAiSelectNextRoom = int (__cdecl *)(dk2::MyComputerPlayer *cp);
using FnLegacyAiSetAiLevel = int (__cdecl *)(dk2::CPlayer *pl, int level);

#ifdef FLAME_LEGACY_BRAIN_DLL
extern "C" {
    __declspec(dllexport) int  __cdecl legacy_ai_init(const LegacyBrainHostApi *host);
    __declspec(dllexport) void __cdecl legacy_ai_shutdown();
    __declspec(dllexport) void __cdecl legacy_ai_reset();
    __declspec(dllexport) void __cdecl legacy_ai_on_match_start(dk2::CWorld *world, int hasSave, const char *saveName);
    __declspec(dllexport) int  __cdecl legacy_ai_tick(dk2::MyComputerPlayer *cp);
    __declspec(dllexport) char __cdecl legacy_ai_tick_respond_to_attack(dk2::MyComputerPlayer *cp, char tendancySpeed);
    __declspec(dllexport) void __cdecl legacy_ai_scan_gold(dk2::MyComputerPlayer *cp);
    __declspec(dllexport) int  __cdecl legacy_ai_is_room_build_disabled(dk2::MyComputerPlayer *cp, int roomTypeId);
    __declspec(dllexport) void __cdecl legacy_ai_note_room_payment_shortfall(dk2::CPlayer *pl, int roomTypeId, int x, int y);
    __declspec(dllexport) int  __cdecl legacy_ai_resolve_fair_hand_drop(dk2::CPlayer *pl, dk2::CThing *thing,
                                                                        const dk2::Vec3i *inPos, dk2::Vec3i *outPos);
    __declspec(dllexport) int  __cdecl legacy_ai_select_next_room(dk2::MyComputerPlayer *cp);
    __declspec(dllexport) int  __cdecl legacy_ai_set_ai_level(dk2::CPlayer *pl, int level);
}
#endif

#endif  // FLAME_LEGACY_BRAIN_ABI_H
