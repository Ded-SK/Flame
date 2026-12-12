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
#include <cstring>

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
        bool okLeave   = patchNByteJmp(0x0045A055u, kExpLeave,   sizeof(kExpLeave),   (void *) &leavingDungeon_195_nullGuard);
        bool okSub512  = patchNByteJmp(0x00512DD6u, kExpSub512,  sizeof(kExpSub512),  (void *) &sub_512D20_nullGuard);
        bool okTask508 = patchNByteJmp(0x00508210u, kExpTask508, sizeof(kExpTask508), (void *) &myTaskStack_508200_nullGuard);
        bool okMap454  = patchNByteJmp(0x0045407Bu, kExpMap454,  sizeof(kExpMap454),  (void *) &myMapElement_454040_nullGuard);
        bool okRoom4E7 = patchNByteJmp(0x004E7CDCu, kExpRoom4E7, sizeof(kExpRoom4E7), (void *) &cRoom_4E7CD0_nullGuard);
        bool okCrea4D0 = patchNByteJmp(0x004D0EA2u, kExpCrea4D0, sizeof(kExpCrea4D0), (void *) &cCreature_4D0E60_nullGuard);
        patch::log::dbg("[engine_guards] stock null guards: leave195=%d sub512=%d task508200=%d map454040=%d room4E7CD0=%d crea4D0E60=%d",
                        (int) okLeave, (int) okSub512, (int) okTask508, (int) okMap454, (int) okRoom4E7, (int) okCrea4D0);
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
