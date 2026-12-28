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
#include "patches/ai_sandbox.h"
#include "patches/smart_ai.h"
#include "patches/micro_patches.h"
#include "patches/imp_haul_pathing.h"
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
#include <dk2/CState.h>
#include <dk2/world/map/MyMapElement.h>
#include <dk2/entities/CPlayer.h>
#include <dk2/entities/CCreature.h>
#include <dk2/entities/CDoor.h>
#include <dk2/entities/CRoom.h>
#include <dk2/entities/data/MyTerrainDataObj.h>
#include <cstdio>
#include <cstring>
#include <cmath>

extern flame_config::define_flame_option<std::string> o_tremor_effect_mode;
extern flame_config::define_flame_option<bool> o_fix_angry_drop_needs;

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

    // BIN(DKII-DX.EXE 0x00512E60): sub_512D20 +0x140 loads ecx = [player + 0x1105] (computerPlayer)
    // and dereferences word ptr [ecx + 0x4650] without NULL check -> 0xC0000005 @ 0x4650 (AI_IronCrossroad).
    const uintptr_t kSub512E60Ok = 0x00512E68u;
    __declspec(naked) void sub_512E60_nullGuard() {
        __asm {
            test ecx, ecx
            jz null_cp
            cmp word ptr [ecx + 0x4650], 0x14
            jmp dword ptr [kSub512E60Ok]
        null_cp:
            jmp dword ptr [kSub512Null]
        }
    }

    // BIN(DKII-DX.EXE 0x00512CA6): sub_512A20 +0x286 loads eax = arr6DA4A8[dl] without NULL check
    // before `test byte ptr [eax + 0x17B], 8; je 0x512CE8` -> 0xC0000005 @ 0x17B (Clover, SK_VolcanicTriad).
    const uintptr_t kSub512CA6Ok   = 0x00512CAFu;
    const uintptr_t kSub512CA6Skip = 0x00512CE8u;
    __declspec(naked) void sub_512CA6_nullGuard() {
        __asm {
            test eax, eax
            jz null_terr
            test byte ptr [eax + 0x17B], 8
            jz null_terr
            jmp dword ptr [kSub512CA6Ok]
        null_terr:
            jmp dword ptr [kSub512CA6Skip]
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

    //  7) v27.0 #9  CEffectElement::init @ 0x00446F48..0x00446FB6:
    //     Protect all 3 dereferences on mid-effect save loads:
    //       (a) pHeadWord (eax == NULL at 0x00446F65),
    //       (b) curElem = sceneEffects[selfTag] (ecx == NULL at 0x00446F6E),
    //       (c) prevHead = sceneEffects[headTag] (ecx == NULL at 0x00446F99).
    //     When linking is skipped, do NOT set linked-on-map flag bit 0 at [esi+0x100], and zero ebx per 0x00446FBE.
    static int __fastcall cEffectElement_446F48_linkSafe(uint16_t *pHeadWord, uint32_t selfTagRaw) {
        if (!pHeadWord) return 0;
        uint16_t selfTag = (uint16_t) (selfTagRaw & 0xFFFFu);
        if (selfTag == 0u || selfTag >= 4096u) return 0;
        auto **sceneEffectsTbl = reinterpret_cast<uint8_t **>(0x006D6458u);
        uint8_t *curElem = sceneEffectsTbl[selfTag];
        if (!curElem) return 0;

        uint16_t oldWord = *pHeadWord;
        uint16_t headTag = (uint16_t) (oldWord & 0x1FFFu);
        // v27.0 Audit Fix (1.4 + P0 #1): Walk up to 64 links before prepending selfTag so we NEVER create
        // a cycle of ANY length (1, 2, 3...) if unlink #13 skipped an existing node on the same tile!
        if (headTag == selfTag) return 1;
        {
            uint16_t walk = headTag;
            for (int step = 0; step < 64 && walk != 0u && walk < 4096u; ++step) {
                if (walk == selfTag) return 1;
                uint8_t *wElem = sceneEffectsTbl[walk];
                if (!wElem) break;
                uint16_t nxt = *reinterpret_cast<uint16_t *>(wElem + 6u);
                if (nxt == walk) break;
                walk = nxt;
            }
        }
        *reinterpret_cast<uint16_t *>(curElem + 6u) = headTag;

        if (headTag != 0u && headTag < 4096u) {
            uint8_t *prevHead = sceneEffectsTbl[headTag];
            if (prevHead) {
                *reinterpret_cast<uint16_t *>(prevHead + 4u) = selfTag;
            }
        }
        *pHeadWord = (uint16_t) ((oldWord & ~0x1FFFu) | (selfTag & 0x1FFFu));
        return 1;
    }

    const uintptr_t kEff446Linked  = 0x00446FB6u;
    const uintptr_t kEff446Skipped = 0x00446FC6u;
    __declspec(naked) void cEffectElement_446F48_nullGuard() {
        __asm {
            mov ecx, eax
            movzx edx, word ptr [esi + 0xF2]
            call cEffectElement_446F48_linkSafe
            test eax, eax
            jz eff446_skip
            jmp dword ptr [kEff446Linked]
        eff446_skip:
            xor ebx, ebx
            jmp dword ptr [kEff446Skipped]
        }
    }

    //  7b) v27.0 #9b CEffectElement::init sibling link block @ 0x00446E48..0x00446F10:
    //      Exact twin of 0x00446F48 when effect is already linked (jumps to 0x00446FC6 with ebx=0).
    //      Audit Fix (1.4) + v29.0 Stage 0 (#30): Use 1-byte `and byte ptr [esi+0x100], 0xFE` so we never
    //      touch adjacent flags, and keep eax==0 failure clearing linked bit cleanly.
    __declspec(naked) void cEffectElement_446E48_nullGuard() {
        __asm {
            mov ecx, eax
            movzx edx, word ptr [esi + 0xF2]
            call cEffectElement_446F48_linkSafe
            test eax, eax
            jnz eff446e_done
            and byte ptr [esi + 0x100], 0xFE
        eff446e_done:
            xor ebx, ebx
            jmp dword ptr [kEff446Skipped]
        }
    }

    //  7d) v27.0 #13 + v29.0 Stage 0 (#30) + A5-1 (#1) CEffectElement::init unlink block @ 0x00446D19:
    //      If ebp == NULL, reload edx=[esp+0x20] and jump cleanly past the unlink epilogue (0x00446E19: mov ecx, [edx])
    //      so 0x00446DA1 never dereferences [NULL+6]; 0x00446D2E is used strictly when eax == NULL.
    const uintptr_t kEff446DOk      = 0x00446D20u;
    const uintptr_t kEff446DSkip    = 0x00446D2Eu;
    const uintptr_t kEff446DEbpNull = 0x00446E19u;
    __declspec(naked) void cEffectElement_446D19_nullGuard() {
        __asm {
            test ebp, ebp
            jz eff446d_ebp_null
            test eax, eax
            jz eff446d_skip
            mov cx, word ptr [eax]
            mov dx, word ptr [ebp + 6]
            jmp dword ptr [kEff446DOk]
        eff446d_skip:
            jmp dword ptr [kEff446DSkip]
        eff446d_ebp_null:
            mov edx, dword ptr [esp + 0x20]
            jmp dword ptr [kEff446DEbpNull]
        }
    }

    //  7e) v27.0 #14 MyComputerPlayer::fun_4FC690 @ 0x004FC97F (reported live crash at 0x004FC981):
    //      When currentRoomToBuild == 0 (or invalid roomId), v_getRoomDataObj returns NULL (eax==0)
    //      and 0x004FC981 crashes reading [eax+0x43F]. Jump cleanly to epilogue 0x004FC95C on NULL!
    const uintptr_t kRoom4FC9Ok   = 0x004FC988u;
    const uintptr_t kRoom4FC9Exit = 0x004FC95Cu;
    __declspec(naked) void myComputerPlayer_4FC97F_nullGuard() {
        __asm {
            xor edx, edx
            test eax, eax
            jz room4fc9_null
            mov dx, word ptr [eax + 0x43F]
            jmp dword ptr [kRoom4FC9Ok]
        room4fc9_null:
            jmp dword ptr [kRoom4FC9Exit]
        }
    }

    //  7f) v27.0 #15/#16 MyMapElement::fun_4545C0 @ 0x004545C7 & 0x00454957 (from sandbox crash.log):
    //      #15 (0x004545CE on Spiral): this (edi) out of map element buffer -> crash reading [edi+2].
    //      #16 (0x0045495E on AI_DwarfMines): arr6DA4A8[terrainIdx] == NULL -> crash reading [eax+0x17B].
    static int __fastcall myMapElement_isInBounds(const void *pElem) {
        uintptr_t ptr = reinterpret_cast<uintptr_t>(pElem);
        if (ptr < 0x10000u) return 0;
        uintptr_t base = *reinterpret_cast<const uintptr_t *>(0x006DA49Cu);
        uint32_t w = *reinterpret_cast<const uint32_t *>(0x006DA490u);
        uint32_t h = *reinterpret_cast<const uint32_t *>(0x006DA494u);
        if (!base || w == 0u || h == 0u || w > 512u || h > 512u) return 0;
        uintptr_t byteSize = (uintptr_t) w * (uintptr_t) h * 16u;
        return (ptr >= base && (ptr - base) + 16u <= byteSize) ? 1 : 0;
    }

    const uintptr_t kMap4545COk   = 0x004545D2u;
    const uintptr_t kMap4545CExit = 0x00454ABFu;
    __declspec(naked) void myMapElement_4545C7_boundsGuard() {
        __asm {
            mov edi, ecx
            call myMapElement_isInBounds
            mov ecx, 0x1000
            test eax, eax
            jz map4545c_oob
            mov ax, word ptr [edi + 2]
            jmp dword ptr [kMap4545COk]
        map4545c_oob:
            mov dword ptr [esp + 0x14], ecx
            jmp dword ptr [kMap4545CExit]
        }
    }

    const uintptr_t kMap4549Ok   = 0x00454964u;
    const uintptr_t kMap4549Exit = 0x00454ABFu;
    __declspec(naked) void myMapElement_454957_nullTerrainGuard() {
        __asm {
            cmp eax, 64
            jae map4549_null
            mov eax, dword ptr [eax*4 + 0x006DA4A8]
            test eax, eax
            jz map4549_null
            mov eax, dword ptr [eax + 0x17B]
            jmp dword ptr [kMap4549Ok]
        map4549_null:
            jmp dword ptr [kMap4549Exit]
        }
    }

    //  7g) v27.0 #17 CState @ 0x0047B5F2 -> 0x0047B5FD (caught twice in R2: Jibbits1_3P & Patrol_4P):
    //      Stock DKII-DX.exe loads edx = sceneObjects[creature->roomId] without checking ecx < 4096 or edx != NULL,
    //      crashing at 0x0047B5FD comparing [edx + 0x1D] when room was destroyed/sold (addr = 0x1D).
    const uintptr_t kSt47B5Ok   = 0x0047B5F9u;
    const uintptr_t kSt47B5Skip = 0x0047B61Cu;
    __declspec(naked) void cState_47B5F2_nullRoomGuard() {
        __asm {
            cmp ecx, 4096
            jae st47b5_null
            mov edx, dword ptr [ecx*4 + 0x006EE540]
            test edx, edx
            jz st47b5_null
            jmp dword ptr [kSt47B5Ok]
        st47b5_null:
            jmp dword ptr [kSt47B5Skip]
        }
    }

    //  7h) v28.0 #18a/#18b CBridge::fun_43D9B0 @ 0x0043DA7C & CBridge::fun_4484A0 @ 0x004484BE
    //      (caught on M48_AI_BastionFour_4P: eip=0x004484E1 addr=0x0 & eip=0x0043DAF0 addr=0x17B):
    //      Stock DKII-DX.exe fun_43D9B0 clamps x1>=0 and x2<=w-1, FORGETS to clamp x1<=w-1 / y1<=h-1,
    //      and then swaps (x1,x2) if x1>x2 -> iterating x=w (OOB!) and crashing in [arr6DA4A8[idx]+0x17B]
    //      or NULL getPFEffectId(x, y) deref! Guard both sites with cmap_size + mapElem + terrain bounds!
    const uintptr_t kBr43DAOk   = 0x0043DA82u;
    const uintptr_t kBr43DASkip = 0x0043DB2Eu;
    __declspec(naked) void cBridge_43DA7C_oobTileGuard() {
        __asm {
            mov edx, dword ptr [esp + 0x14]     // edx = this (CBridge*)
            cmp ebp, dword ptr [edx + 0x32E]    // x < cmap_size.w ?
            jae br43da_skip
            cmp ebx, dword ptr [edx + 0x332]    // y < cmap_size.h ?
            jae br43da_skip
            push eax
            mov ecx, eax
            call myMapElement_isInBounds
            test eax, eax
            pop eax
            jz br43da_skip
            xor ecx, ecx
            mov cl, byte ptr [eax + 0x0A]
            cmp ecx, 64
            jae br43da_skip
            cmp dword ptr [ecx*4 + 0x006DA4A8], 0
            jz br43da_skip
            mov esi, eax
            mov ax, word ptr [esi + 8]
            jmp dword ptr [kBr43DAOk]
        br43da_skip:
            jmp dword ptr [kBr43DASkip]
        }
    }

    const uintptr_t kBr4484Ok   = 0x004484C3u;
    const uintptr_t kBr4484Exit = 0x0044856Au;
    __declspec(naked) void cBridge_4484BE_oobTileGuard() {
        __asm {
            cmp ebx, dword ptr [esi + 0x32E]    // x < cmap_size.w ?
            jae br4484_exit
            cmp edi, dword ptr [esi + 0x332]    // y < cmap_size.h ?
            jae br4484_exit
            push eax
            mov ecx, eax
            call myMapElement_isInBounds
            test eax, eax
            pop eax
            jz br4484_exit
            xor ecx, ecx
            mov cl, byte ptr [eax + 0x0A]
            cmp ecx, 64
            jae br4484_exit
            cmp dword ptr [ecx*4 + 0x006DA4A8], 0
            jz br4484_exit
            jmp dword ptr [kBr4484Ok]
        br4484_exit:
            jmp dword ptr [kBr4484Exit]
        }
    }

    //  7i) v29.0 CCreature/CState terrain lookup null/OOB guard @ 0x00469CBB
    //      (caught on T08_SK_CalderaCrown_3P: eip=0x00469CC7 addr=0x17B):
    //      Stock DKII-DX.exe dereferences [g_terrainDataArr[me->arr6DA4A8_idx] + 0x17B] without
    //      checking me bounds or NULL terrain slot. Guard both and skip cleanly to 0x00469E21!
    const uintptr_t kCrea469COk   = 0x00469CC7u;
    const uintptr_t kCrea469CSkip = 0x00469E21u;
    __declspec(naked) void cCreature_469CBB_oobTileGuard() {
        __asm {
            push eax
            mov ecx, eax
            call myMapElement_isInBounds
            test eax, eax
            pop eax
            jz crea469c_skip
            xor ecx, ecx
            mov cl, byte ptr [eax + 0x0A]
            cmp ecx, 64
            jae crea469c_skip
            mov edx, dword ptr [ecx*4 + 0x006DA4A8]
            test edx, edx
            jz crea469c_skip
            jmp dword ptr [kCrea469COk]
        crea469c_skip:
            jmp dword ptr [kCrea469CSkip]
        }
    }

    //  7j) v29.0 Stock DKII-DX.exe MyComputerPlayer::sub_502230 infinite loop fix @ 0x00502353
    //      (caught live on M12_Caverns_4P t=21488: 100% CPU hang):
    //      The inner water/lava span loop 0x00502353..0x00502412 steps (x,y) toward (tx,ty) via
    //      (delta < 0 ? -1 : +1) without checking (x == tx && y == ty), oscillating ty <-> ty+1 forever
    //      whenever the destination tile itself is water/lava. Exit cleanly to 0x00502418 upon reaching (tx,ty)!
    const uintptr_t kBr5023Ok   = 0x00502359u;
    const uintptr_t kBr5023Exit = 0x00502418u;
    __declspec(naked) void myComputerPlayer_502353_bridgeLoopGuard() {
        __asm {
            mov ax, word ptr [esp + 0x10]
            cmp ax, word ptr [edi + 0x72]
            jne br5023_step
            mov ax, word ptr [esp + 0x12]
            cmp ax, word ptr [edi + 0x74]
            je br5023_exit
        br5023_step:
            mov ebx, dword ptr [esp + 0x12]
            xor ecx, ecx
            jmp dword ptr [kBr5023Ok]
        br5023_exit:
            jmp dword ptr [kBr5023Exit]
        }
    }

    //  7k) v29.0 A16-123: Stock DKII-DX.exe MyComputerPlayer_502230 wall-hugger infinite loop fix
    //      @ 0x005024F8 / 0x00502514 (caught live on M59_Frosty_s_Lair_3P t=2830: 192s 100% CPU hang):
    //      The perimeter walker loop 0x00502514..0x00502712 walks until (cx,cy)==([edi+0x7a],[edi+0x7c])
    //      with ZERO step limit; on island/disconnected geometry it loops forever. Reset a deterministic
    //      step counter at 0x005024F8 and cleanly exit via 0x00502756 (return 0) after 4096 steps!
    uint32_t g_wallLoop502230Steps = 0u;
    const uintptr_t kWl5024Ok   = 0x005024FEu;
    const uintptr_t kWl5025Ok   = 0x00502519u;
    const uintptr_t kWl5025Fail = 0x00502756u;
    __declspec(naked) void myComputerPlayer_5024F8_wallLoopInit() {
        __asm {
            mov dword ptr [g_wallLoop502230Steps], 0
            mov bl, byte ptr [edi + 0x8E]
            jmp dword ptr [kWl5024Ok]
        }
    }
    __declspec(naked) void myComputerPlayer_502514_wallLoopGuard() {
        __asm {
            inc dword ptr [g_wallLoop502230Steps]
            cmp dword ptr [g_wallLoop502230Steps], 4096
            ja wl5025_abort
            mov dx, word ptr [esp + 0x28]
            jmp dword ptr [kWl5025Ok]
        wl5025_abort:
            jmp dword ptr [kWl5025Fail]
        }
    }

    //  7b2) v29.0 A16-139 (Pre-Release 160-match Sweep): sub_4CFFD0 @ 0x004D0078..0x004D0086
    //      Stock DKII-DX.EXE computes Q14 line-intersection t = (num << 14) / den using 32-bit `idiv` BEFORE
    //      checking `t < -0x4000 || t > +0x4000` -> crashes with 0xC0000095 (STATUS_INTEGER_OVERFLOW) on
    //      nearly-parallel segments (AI_FourLegacies t=21093 & Swiss Cheese)!
    //      Exact 64-bit signed division returning 0x7FFF/-0x7FFF when out-of-range (triggers vanilla 0x4D0138 exit).
    static int32_t __stdcall sub_4D0084_divQ14Safe(int32_t num, int32_t den) {
        if (den == 0) return 0x7FFF;
        int64_t q = (static_cast<int64_t>(num) << 14) / static_cast<int64_t>(den);
        if (q < -0x4000LL) return -0x7FFF;
        if (q >  0x4000LL) return  0x7FFF;
        return static_cast<int32_t>(q);
    }
    const uintptr_t kDiv4D0087 = 0x004D0087u;
    __declspec(naked) void sub_4D0084_safeDivQ14() {
        __asm {
            push ecx
            push dword ptr [ebp + 8]
            push dword ptr [ebp + 0xC]
            call sub_4D0084_divQ14Safe
            pop  ecx
            jmp  dword ptr [kDiv4D0087]
        }
    }

    //  7c) v27.0 #12 CWorld::sub_5090C0 @ 0x005090C0 (bounds guard for out-of-bounds particle/effect pos):
    //      Stock DKII-DX.exe indexes [mapGrid + (y>>12)*w + (x>>12)] without checking 0<=x<w, 0<=y<h.
    static int __fastcall cWorld_5090C0_safe(uint8_t *pWorld, int32_t *posXY) {
        if (!pWorld || !posXY) return 0;
        uint8_t *grid = *reinterpret_cast<uint8_t **>(pWorld + 0x9F2u);
        if (!grid) return 0;
        grid += 4u;
        int32_t w = *reinterpret_cast<int32_t *>(grid + 4u);
        int32_t h = *reinterpret_cast<int32_t *>(grid + 8u);
        uint8_t *buf = *reinterpret_cast<uint8_t **>(grid + 12u);
        if (!buf || w <= 0 || h <= 0) return 0;
        int32_t tx = posXY[0] >> 12;
        int32_t ty = posXY[1] >> 12;
        if (tx < 0 || ty < 0 || tx >= w || ty >= h) return 0;
        return (int) ((buf[ty * w + tx] >> 3) & 1u);
    }

    __declspec(naked) void cWorld_5090C0_boundsGuard() {
        __asm {
            mov edx, dword ptr [esp + 4]
            call cWorld_5090C0_safe
            ret 4
        }
    }

    //  8) v27.0 #10 Player_TaskStack::getTaskByListHeadIdx @ 0x00507E40 (65 B, __thiscall, ret 8):
    //     Stock DKII-DX.exe v1.7 Imp AI (0x00469B51 & 4 other callers) calls with this == NULL on eliminated
    //     players, crashing at 0x00507E4A reading [0 + 1*2 + 0x4678] = 0x467A (caught on M39_Onslaught_3P).
    //     Also bounds-checks listIdx < 17 (17 slots 0x4656..0x4676) and zeroes outTask (36 B) on failure.
    const uintptr_t kTask507EOk = 0x00507E4Au;
    __declspec(naked) void playerTaskStack_507E40_nullGuard() {
        __asm {
            mov edx, dword ptr [esp + 4]
            and edx, 0xFF
            test ecx, ecx
            jz task507e_fail
            cmp edx, 17
            jae task507e_fail
            cmp dword ptr [esp + 8], 0
            jz task507e_fail
            jmp dword ptr [kTask507EOk]
        task507e_fail:
            mov eax, dword ptr [esp + 8]
            test eax, eax
            jz task507e_ret0
            push edi
            mov edi, eax
            xor eax, eax
            mov ecx, 9
            cld
            rep stosd
            pop edi
        task507e_ret0:
            xor eax, eax
            ret 8
        }
    }

    //  9) v27.0 #11 Player_TaskStack::fun_507BB0 @ 0x00507BBB:
    //     Sibling stock DKII-DX.exe v1.7 Imp AI crash on eliminated player (this == NULL -> [0 + 0x4650],
    //     caught on M39_Onslaught_3P @ t=51,973 right after 0x00507E40 fix let it pass t=18,717!).
    const uintptr_t kTask507BNext = 0x00507BC2u;
    const uintptr_t kTask507BNull = 0x00507E2Fu;
    __declspec(naked) void playerTaskStack_507BB0_nullGuard() {
        __asm {
            test esi, esi
            jz task507b_null
            cmp word ptr [esi + 0x4650], bx
            jmp dword ptr [kTask507BNext]
        task507b_null:
            mov dword ptr [esp + 0x10], ebx
            jmp dword ptr [kTask507BNull]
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

    // 10) v27.0 Wave 3 + v29.0 Stage 0 (#28): Unified 60-240 FPS-safe & Pause-safe camera shake helper
    //     shared by BOTH CBridge::sub_441250 @ 0x00441250 AND CBridge::updateCameraState (CBridge.cpp:669)!
    //     Single s_lastShakeTick + cached (s_offX, s_offY) guarantees f132B decrements strictly once per
    //     gameTick advance (never double-decremented, zero 240Hz jitter, zero shake on pause or "off").
    static void __fastcall cBridge_441250_shakeSafe(uint8_t *pBridge, int32_t *outCamXY) {
        patch::applyFpsSafeCameraShake(pBridge, outCamXY);
    }

    __declspec(naked) void cBridge_441250_fpsSafeCameraShake() {
        __asm {
            mov edx, dword ptr [esp + 4]
            call cBridge_441250_shakeSafe
            ret 4
        }
    }

    // v31.0 IMP-3 Hook A @ 0x004718BB (CState_gotoLoc -> call 0x004D0F60):
    // Captures nextState ([esp+0x28] on entry via 5-byte CALL) into g_pendingGotoNextState,
    // invokes 0x004D0F60 (__thiscall, ret 0x0C), and unconditionally resets g_pendingGotoNextState = -1.
    __declspec(naked) void cState_4718BB_impGotoNextStateHook() {
        __asm {
            mov  eax, dword ptr [esp + 0x28]
            mov  dword ptr [patch::smart_imp_haul_pathing::g_pendingGotoNextState], eax
            push dword ptr [esp + 0x0C]
            push dword ptr [esp + 0x0C]
            push dword ptr [esp + 0x0C]
            mov  eax, 0x004D0F60
            call eax
            mov  dword ptr [patch::smart_imp_haul_pathing::g_pendingGotoNextState], -1
            ret  0x0C
        }
    }

    // v31.0 IMP-3 Hook B @ 0x004D5150 (MyPilotNavigation_4D5100 -> call 0x004D0E10, __cdecl):
    // Calls impHaulTryCalcPath(esi=nav, outBuf, startX16, startY16, endX16, endY16).
    // Returns directly to 0x004D5155 if handled (eax!=0), else tail-jumps cleanly to vanilla 0x004D0E10.
    __declspec(naked) void myPilotNav_4D5150_impHaulPathHook() {
        __asm {
            push dword ptr [esp + 0x14]
            push dword ptr [esp + 0x14]
            push dword ptr [esp + 0x14]
            push dword ptr [esp + 0x14]
            push dword ptr [esp + 0x14]
            push esi
            call patch::smart_imp_haul_pathing::impHaulTryCalcPath
            add  esp, 0x18
            test eax, eax
            jz   imp_haul_fallback_vanilla
            ret
        imp_haul_fallback_vanilla:
            mov  eax, 0x004D0E10
            jmp  eax
        }
    }

    // v30.0 Wave E19: Engine fix `flame:fix-angry-drop-needs` (DKII-DX.EXE v1.70):
    //   Hook A @ 0x00477229 (CState_476FC0): Prevent chooseAngryJob/chooseUnhappyJob from hijacking
    //     Drop-Stun (0x4C), Temple (grp=12), funded Casino (grp=17 && goldHeld>0), and the short
    //     0x01/0x59 landing window (droppedToDoJobId!=0 && lastDroppedCounter<40u).
    //   Hook B @ 0x004727BF (CState_sub_472740 = 0xBD PayTakeGold, taken==0): When dropped onto an empty
    //     Treasury/Heart tile while player actually has enough gold, redirect to 0xBB PayWalk instead of
    //     incrementing paymentAttempts and triggering false payday anger!
    //   Hook C @ 0x00478393 (CState_4782C0 = chooseUnhappyJob): Fix Bullfrog copy-paste offset
    //     `mov [esi+0x101], eax` -> `mov [esi+0xF9], eax` (unhappyJobCooldown).
    uint32_t g_e19AngryDropLogCount = 0u;
    uint32_t g_e19AngryDropLastLogTick = 0u;

    void logE19AngryDropFix(const dk2::CState *st, const char *kind, uint32_t sid, uint8_t grp) {
        uint32_t tick = (st && st->world) ? st->world->getGameTick() : 0u;
        bool allowLog = (g_e19AngryDropLogCount < 5u)
                        || (tick < g_e19AngryDropLastLogTick)
                        || (tick >= g_e19AngryDropLastLogTick && (tick - g_e19AngryDropLastLogTick) >= 600u);
        if (!allowLog) return;
        ++g_e19AngryDropLogCount;
        g_e19AngryDropLastLogTick = tick;
        const dk2::CCreature *cr = st ? st->creature : nullptr;
        const dk2::CPlayer *pl = cr ? cr->f26_pPlayer_owner : nullptr;
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "[engine_fixes] angry-drop-needs: player=%d tick=%u tag=%u kind=%s st=0x%02X grp=%u job=%d dropAge=%u [e19-angry-drop-fix]",
                      pl ? (int) pl->f0_tagId : 0,
                      tick,
                      cr ? (unsigned) cr->f0_tagId : 0u,
                      kind ? kind : "?",
                      (unsigned) sid,
                      (unsigned) grp,
                      st ? st->droppedToDoJobId : 0,
                      cr ? (unsigned) cr->lastDroppedCounter : 0u);
        patch::smart_ai::logExternal(buf);
    }

    int __stdcall shouldDeferAngerOverride_477229(const dk2::CState *st) {
        if (!st) return 0;
        uint32_t sid = st->currentStateId;
        if (sid >= 300u) return 0;
        const uint8_t *entry = reinterpret_cast<const uint8_t *>(0x006DA8B0u + sid * 25u);
        uint8_t f16 = entry[0x16];
        uint8_t grp = entry[0x17];
        // Stock vanilla shield (always preserved):
        if (f16 == 7u) return 1;
        if (!o_fix_angry_drop_needs.get()) return 0;
        // Fix #1: Never hijack 0x4C Drop-Stun mid-air before landing & CCreature_4E8DA0 room-job assignment!
        if (sid == 0x4Cu) {
            logE19AngryDropFix(st, "drop-stun", sid, grp);
            return 1;
        }
        // Fix #2a: Let Temple prayer (grp=12: 0x65..0x68) finish calming the creature!
        if (grp == 12u) {
            logE19AngryDropFix(st, "temple", sid, grp);
            return 1;
        }
        // Fix #2b: Let funded Casino play (grp=17: 0x91..0x97) continue strictly while creature holds gold!
        if (grp == 17u && st->creature && st->creature->goldHeld > 0) {
            logE19AngryDropFix(st, "casino", sid, grp);
            return 1;
        }
        // Fix #3: Protect short post-drop landing window (0x01/0x59) so droppedToDoJobId gets dispatched!
        if ((sid == 0x01u || sid == 0x59u) && st->droppedToDoJobId != 0
            && st->creature && st->creature->lastDroppedCounter < 40u) {
            logE19AngryDropFix(st, "drop-job", sid, grp);
            return 1;
        }
        return 0;
    }

    const uintptr_t kAngryDefer_477239 = 0x00477239u;
    const uintptr_t kAngryRun_47723D   = 0x0047723Du;
    __declspec(naked) void cState_477229_angryDropNeedsHook() {
        __asm {
            push ecx
            push edx
            push esi
            call shouldDeferAngerOverride_477229
            test eax, eax
            pop edx
            pop ecx
            jnz defer_477239
            jmp dword ptr [kAngryRun_47723D]
        defer_477239:
            jmp dword ptr [kAngryDefer_477239]
        }
    }

    int __stdcall handlePayEmptyTile_4727BF(dk2::CState *st) {
        if (!st || !st->creature) return 0;
        dk2::CCreature *cr = st->creature;
        if (o_fix_angry_drop_needs.get()
            && cr->lastDroppedCounter < 60u
            && cr->f26_pPlayer_owner
            && cr->paymentNeeded > 0
            && cr->f26_pPlayer_owner->money >= cr->paymentNeeded) {
            cr->paymentAttempts = 0;
            logE19AngryDropFix(st, "pay-empty-tile", st->currentStateId, 0u);
            st->setCurrentState_476D30(0xBB, nullptr);
            return 1;
        }
        ++cr->paymentAttempts;
        return 0;
    }

    const uintptr_t kPayFail_4727D0 = 0x004727D0u;
    const uintptr_t kPayOk_4727D2   = 0x004727D2u;
    __declspec(naked) void cState_4727BF_payEmptyTileHook() {
        __asm {
            push esi
            call handlePayEmptyTile_4727BF
            test eax, eax
            jnz ret1_4727D2
            jmp dword ptr [kPayFail_4727D0]
        ret1_4727D2:
            jmp dword ptr [kPayOk_4727D2]
        }
    }

    bool patchExactBytes(uintptr_t addr, const uint8_t *expected, const uint8_t *replacement, size_t len) {
        if (!expected || !replacement || len == 0u) return false;
        auto *dst = reinterpret_cast<uint8_t *>(addr);
        if (std::memcmp(dst, expected, len) != 0) return false;
        DWORD oldProt = 0;
        if (!VirtualProtect(dst, len, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        std::memcpy(dst, replacement, len);
        DWORD dummy = 0;
        VirtualProtect(dst, len, oldProt, &dummy);
        FlushInstructionCache(GetCurrentProcess(), dst, len);
        return true;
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

    bool patchNByteCall(uintptr_t addr, const uint8_t *expected, size_t len, void *target) {
        if (len < 5u) return false;
        auto *dst = reinterpret_cast<uint8_t *>(addr);
        if (std::memcmp(dst, expected, len) != 0) return false;
        DWORD oldProt = 0;
        if (!VirtualProtect(dst, len, PAGE_EXECUTE_READWRITE, &oldProt)) return false;
        dst[0] = 0xE8;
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
        static const uint8_t kExpEff446[7]  = {0x66, 0x8B, 0x8E, 0xF2, 0x00, 0x00, 0x00};
        static const uint8_t kExpEff446E[7] = {0x66, 0x8B, 0x8E, 0xF2, 0x00, 0x00, 0x00};
        static const uint8_t kExpEff446D[7] = {0x66, 0x8B, 0x08, 0x66, 0x8B, 0x55, 0x06};
        static const uint8_t kExpRoom4FC9[9] = {0x33, 0xD2, 0x66, 0x8B, 0x90, 0x3F, 0x04, 0x00, 0x00};
        static const uint8_t kExpMap4545C[11] = {0x8B, 0xF9, 0xB9, 0x00, 0x10, 0x00, 0x00, 0x66, 0x8B, 0x47, 0x02};
        static const uint8_t kExpMap4549[13]  = {0x8B, 0x04, 0x85, 0xA8, 0xA4, 0x6D, 0x00, 0x8B, 0x80, 0x7B, 0x01, 0x00, 0x00};
        static const uint8_t kExpSt47B5[7]    = {0x8B, 0x14, 0x8D, 0x40, 0xE5, 0x6E, 0x00};
        static const uint8_t kExpBr43DA[6]    = {0x8B, 0xF0, 0x66, 0x8B, 0x46, 0x08};
        static const uint8_t kExpBr4484[5]    = {0x33, 0xC9, 0x8A, 0x48, 0x0A};
        static const uint8_t kExpCrea469C[12] = {0x33, 0xC9, 0x8A, 0x48, 0x0A, 0x8B, 0x14, 0x8D, 0xA8, 0xA4, 0x6D, 0x00};
        static const uint8_t kExpW5090[6]   = {0x8B, 0x81, 0xF2, 0x09, 0x00, 0x00};
        static const uint8_t kExpTask507[10] = {0x8B, 0x54, 0x24, 0x04, 0x81, 0xE2, 0xFF, 0x00, 0x00, 0x00};
        static const uint8_t kExpTask507B[7] = {0x66, 0x39, 0x9E, 0x50, 0x46, 0x00, 0x00};
        static const uint8_t kExpCam4412[6]  = {0x8B, 0x81, 0x2B, 0x13, 0x00, 0x00};
        static const uint8_t kExpTrap76[8]  = {0x8B, 0x44, 0x24, 0x04, 0x8B, 0x54, 0x24, 0x0C};
        static const uint8_t kExpAnger24[7] = {0xF6, 0x81, 0x8A, 0x06, 0x00, 0x00, 0x04};
        static const uint8_t kExpPay11[9]   = {0xE8, 0xB5, 0xA6, 0xFC, 0xFF, 0x85, 0xC0, 0x75, 0x2A};
        static const uint8_t kExpBr5023[6]  = {0x8B, 0x5C, 0x24, 0x12, 0x33, 0xC9};
        static const uint8_t kExpWl5024[6]  = {0x8A, 0x9F, 0x8E, 0x00, 0x00, 0x00};
        static const uint8_t kExpWl5025[5]  = {0x66, 0x8B, 0x54, 0x24, 0x28};
        static const uint8_t kExpDiv4D00[15] = {
            0x8B, 0x45, 0x0C, 0x33, 0xD2, 0x0F, 0xA4, 0xC2,
            0x0E, 0xC1, 0xE0, 0x0E, 0xF7, 0x7D, 0x08
        };
        static const uint8_t kExpSub512E60[8] = {0x66, 0x83, 0xB9, 0x50, 0x46, 0x00, 0x00, 0x14};
        static const uint8_t kExpSub512CA6[9] = {0xF6, 0x80, 0x7B, 0x01, 0x00, 0x00, 0x08, 0x74, 0x39};
        bool okLeave   = patchNByteJmp(0x0045A055u, kExpLeave,   sizeof(kExpLeave),   (void *) &leavingDungeon_195_nullGuard);
        bool okSub512  = patchNByteJmp(0x00512DD6u, kExpSub512,  sizeof(kExpSub512),  (void *) &sub_512D20_nullGuard);
        bool okSub512E = patchNByteJmp(0x00512E60u, kExpSub512E60, sizeof(kExpSub512E60), (void *) &sub_512E60_nullGuard);
        bool okSub512C = patchNByteJmp(0x00512CA6u, kExpSub512CA6, sizeof(kExpSub512CA6), (void *) &sub_512CA6_nullGuard);
        (void) okSub512E;
        (void) okSub512C;
        bool okTask508 = patchNByteJmp(0x00508210u, kExpTask508, sizeof(kExpTask508), (void *) &myTaskStack_508200_nullGuard);
        bool okMap454  = patchNByteJmp(0x0045407Bu, kExpMap454,  sizeof(kExpMap454),  (void *) &myMapElement_454040_nullGuard);
        bool okRoom4E7 = patchNByteJmp(0x004E7CDCu, kExpRoom4E7, sizeof(kExpRoom4E7), (void *) &cRoom_4E7CD0_nullGuard);
        bool okCrea4D0 = patchNByteJmp(0x004D0EA2u, kExpCrea4D0, sizeof(kExpCrea4D0), (void *) &cCreature_4D0E60_nullGuard);
        bool okEff446  = patchNByteJmp(0x00446F48u, kExpEff446,  sizeof(kExpEff446),  (void *) &cEffectElement_446F48_nullGuard);
        bool okEff446E = patchNByteJmp(0x00446E48u, kExpEff446E, sizeof(kExpEff446E), (void *) &cEffectElement_446E48_nullGuard);
        bool okEff446D = patchNByteJmp(0x00446D19u, kExpEff446D, sizeof(kExpEff446D), (void *) &cEffectElement_446D19_nullGuard);
        bool okRoom4FC = patchNByteJmp(0x004FC97Fu, kExpRoom4FC9, sizeof(kExpRoom4FC9), (void *) &myComputerPlayer_4FC97F_nullGuard);
        bool okMap4545 = patchNByteJmp(0x004545C7u, kExpMap4545C, sizeof(kExpMap4545C), (void *) &myMapElement_4545C7_boundsGuard);
        bool okMap4549 = patchNByteJmp(0x00454957u, kExpMap4549,  sizeof(kExpMap4549),  (void *) &myMapElement_454957_nullTerrainGuard);
        bool okSt47B5  = patchNByteJmp(0x0047B5F2u, kExpSt47B5,   sizeof(kExpSt47B5),   (void *) &cState_47B5F2_nullRoomGuard);
        bool okBr43DA  = patchNByteJmp(0x0043DA7Cu, kExpBr43DA,   sizeof(kExpBr43DA),   (void *) &cBridge_43DA7C_oobTileGuard);
        bool okBr4484  = patchNByteJmp(0x004484BEu, kExpBr4484,   sizeof(kExpBr4484),   (void *) &cBridge_4484BE_oobTileGuard);
        bool okCr469C  = patchNByteJmp(0x00469CBBu, kExpCrea469C, sizeof(kExpCrea469C), (void *) &cCreature_469CBB_oobTileGuard);
        bool okBr5023  = patchNByteJmp(0x00502353u, kExpBr5023,   sizeof(kExpBr5023),   (void *) &myComputerPlayer_502353_bridgeLoopGuard);
        bool okWl5024  = patchNByteJmp(0x005024F8u, kExpWl5024,   sizeof(kExpWl5024),   (void *) &myComputerPlayer_5024F8_wallLoopInit);
        bool okWl5025  = patchNByteJmp(0x00502514u, kExpWl5025,   sizeof(kExpWl5025),   (void *) &myComputerPlayer_502514_wallLoopGuard);
        bool okDiv4D00 = patchNByteJmp(0x004D0078u, kExpDiv4D00,  sizeof(kExpDiv4D00),  (void *) &sub_4D0084_safeDivQ14);
        (void) okWl5024;
        (void) okWl5025;
        (void) okDiv4D00;
        bool okW5090   = patchNByteJmp(0x005090C0u, kExpW5090,   sizeof(kExpW5090),   (void *) &cWorld_5090C0_boundsGuard);
        bool okTask507 = patchNByteJmp(0x00507E40u, kExpTask507, sizeof(kExpTask507), (void *) &playerTaskStack_507E40_nullGuard);
        bool okTask507B = patchNByteJmp(0x00507BBBu, kExpTask507B, sizeof(kExpTask507B), (void *) &playerTaskStack_507BB0_nullGuard);
        bool okCam4412 = patchNByteJmp(0x00441250u, kExpCam4412, sizeof(kExpCam4412), (void *) &cBridge_441250_fpsSafeCameraShake);
        bool okTrap76 = false, okAnger24 = false, okPay11 = false;
        bool okImpGoto4718 = false, okImpNav4D51 = false;
        bool okAngryDrop = false, okPayDrop = false, okUnhapCd = false;
        if (!patch::original_compatible::enable) {
            okTrap76  = patchNByteJmp(0x004A9380u, kExpTrap76,  sizeof(kExpTrap76),  (void *) &cTrap_4A9350_unconsciousFix);
            okAnger24 = patchNByteJmp(0x00478B8Eu, kExpAnger24, sizeof(kExpAnger24), (void *) &cState_478B8E_enemyPrisonAngerFix);
            okPay11   = patchNByteJmp(0x004BE206u, kExpPay11,   sizeof(kExpPay11),   (void *) &cPlayer_4BE206_paydayCtaFix);
            static const uint8_t kExpGoto4718BB[5] = {0xE8, 0xA0, 0xF6, 0x05, 0x00};
            static const uint8_t kExpNav4D5150[5]  = {0xE8, 0xBB, 0xBC, 0xFF, 0xFF};
            okImpGoto4718 = patchNByteCall(0x004718BBu, kExpGoto4718BB, sizeof(kExpGoto4718BB), (void *) &cState_4718BB_impGotoNextStateHook);
            okImpNav4D51  = patchNByteCall(0x004D5150u, kExpNav4D5150,  sizeof(kExpNav4D5150),  (void *) &myPilotNav_4D5150_impHaulPathHook);
            static const uint8_t kExpAngryDrop477229[16] = {
                0x8B, 0x46, 0x10, 0x8D, 0x04, 0x80, 0x80, 0xBC,
                0x80, 0xC6, 0xA8, 0x6D, 0x00, 0x07, 0x75, 0x04
            };
            static const uint8_t kExpPayDrop4727BF[17] = {
                0x8B, 0x76, 0x08, 0x8A, 0x86, 0x74, 0x04, 0x00,
                0x00, 0xFE, 0xC0, 0x88, 0x86, 0x74, 0x04, 0x00, 0x00
            };
            static const uint8_t kExpUnhapCd478393[6] = {0x89, 0x86, 0x01, 0x01, 0x00, 0x00};
            static const uint8_t kNewUnhapCd478393[6] = {0x89, 0x86, 0xF9, 0x00, 0x00, 0x00};
            okAngryDrop = patchNByteJmp(0x00477229u, kExpAngryDrop477229, sizeof(kExpAngryDrop477229), (void *) &cState_477229_angryDropNeedsHook);
            okPayDrop   = patchNByteJmp(0x004727BFu, kExpPayDrop4727BF,   sizeof(kExpPayDrop4727BF),   (void *) &cState_4727BF_payEmptyTileHook);
            if (o_fix_angry_drop_needs.get()) {
                okUnhapCd = patchExactBytes(0x00478393u, kExpUnhapCd478393, kNewUnhapCd478393, sizeof(kExpUnhapCd478393));
            }
        }
        patch::log::dbg("[engine_guards] stock guards: leave195=%d sub512=%d task508=%d map454=%d room4E7=%d crea4D0=%d eff446=%d eff446E=%d eff446D=%d room4FC=%d map4545=%d map4549=%d st47B5=%d br43DA=%d br4484=%d cr469C=%d br5023=%d w5090=%d task507=%d task507B=%d cam4412=%d | fixes: trap76=%d anger24=%d pay11=%d impGoto4718=%d impNav4D51=%d angryDrop=%d payDrop=%d unhapCd=%d",
                        (int) okLeave, (int) okSub512, (int) okTask508, (int) okMap454, (int) okRoom4E7, (int) okCrea4D0,
                        (int) okEff446, (int) okEff446E, (int) okEff446D, (int) okRoom4FC, (int) okMap4545, (int) okMap4549, (int) okSt47B5,
                        (int) okBr43DA, (int) okBr4484, (int) okCr469C, (int) okBr5023, (int) okW5090, (int) okTask507, (int) okTask507B, (int) okCam4412,
                        (int) okTrap76, (int) okAnger24, (int) okPay11, (int) okImpGoto4718, (int) okImpNav4D51,
                        (int) okAngryDrop, (int) okPayDrop, (int) okUnhapCd);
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
flame_config::define_flame_option<bool> o_fix_angry_drop_needs(
    "flame:fix-angry-drop-needs", flame_config::OG_Config,
    "Prevent angry/unhappy creatures from ignoring room needs (eat/sleep/pay/temple/casino) when dropped by Hand\n",
    true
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
        if(!patch::welcome_window::imgui_main(res)) {
            res.play = true;  // Launcher DX9 init failed (VM/Wine) -> fall through to game instead of silent exit
        }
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

    for (int i = 1; i < argc; ++i) {
        if (argv[i] && _stricmp(argv[i], "-hidden-sandbox") == 0) {
            patch::ai_sandbox::setHiddenWindow(true);
            break;
        }
    }
    if (*o_single_core) {
        int coreIdx = 0;
        for (int i = 1; i + 1 < argc; ++i) {
            if (argv[i] && _stricmp(argv[i], "-cpu-core") == 0 && argv[i + 1]) {
                int parsed = atoi(argv[i + 1]);
                if (parsed >= 0 && parsed < 32) coreIdx = parsed;
                break;
            }
        }
        HANDLE hProc = GetCurrentProcess();
        DWORD_PTR procMask = 0, sysMask = 0;
        DWORD_PTR targetMask = ((DWORD_PTR) 1u) << coreIdx;
        if (GetProcessAffinityMask(hProc, &procMask, &sysMask) && (sysMask & targetMask) != 0) {
            SetProcessAffinityMask(hProc, targetMask);
        } else {
            SetProcessAffinityMask(hProc, 1);
        }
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

namespace {
    struct EngineStuckTrack {
        int32_t lastX = 0;
        int32_t lastY = 0;
        uint16_t stillTicks = 0;
        uint16_t hornyPrisonTicks = 0;
        uint16_t lastPlayerId = 0;
        uint8_t lastTypeId = 0;
        uint32_t lastSeenTick = 0;
    };
    EngineStuckTrack g_engineFixTrack[4096];
    uint32_t g_engineFixLastRunTick = 0;
    dk2::CWorld *g_engineFixLastWorld = nullptr;
    uint8_t *g_shakeLastBridge = nullptr;
    int32_t g_shakeLastTick = -1;
    int32_t g_shakePrevLeft = 0;
    int32_t g_shakeOffX = 0;
    int32_t g_shakeOffY = 0;
    bool g_shakeTickAdvanced = false;
}  // namespace

void patch::applyFpsSafeCameraShake(uint8_t *pBridge, int32_t *outCamXY) {
    if (!pBridge || !outCamXY) return;
    int32_t &shakeLeft = *reinterpret_cast<int32_t *>(pBridge + 0x132Bu);
    if (shakeLeft <= 0) {
        g_shakePrevLeft = 0;
        return;
    }
    if (o_tremor_effect_mode.get() == "off") {
        shakeLeft = 0;
        g_shakePrevLeft = 0;
        g_shakeOffX = 0;
        g_shakeOffY = 0;
        return;
    }

    int32_t gameTick = *reinterpret_cast<int32_t *>(pBridge + 0x2629u);
    uint32_t tickFrac = *reinterpret_cast<uint32_t *>(pBridge + 0x262Du);

    if (pBridge != g_shakeLastBridge || gameTick < g_shakeLastTick) {
        g_shakeLastBridge = pBridge;
        g_shakeLastTick = gameTick;
        g_shakePrevLeft = shakeLeft;
        g_shakeOffX = 0;
        g_shakeOffY = 0;
        g_shakeTickAdvanced = false;
    } else if (gameTick != g_shakeLastTick) {
        bool freshShake = (g_shakePrevLeft <= 0 || shakeLeft > g_shakePrevLeft);
        int32_t delta = freshShake
                        ? 1
                        : ((gameTick > g_shakeLastTick && (gameTick - g_shakeLastTick) <= 8)
                           ? (gameTick - g_shakeLastTick) : 1);
        shakeLeft = (shakeLeft > delta) ? (shakeLeft - delta) : 0;
        g_shakeLastTick = gameTick;
        g_shakePrevLeft = shakeLeft;
        g_shakeTickAdvanced = true;
        if (shakeLeft <= 0) {
            g_shakeOffX = 0;
            g_shakeOffY = 0;
            return;
        }
        float t = (float) (gameTick % 4096) + (float) (tickFrac & 0xFFu) / 256.0f;
        float env = (shakeLeft < 8) ? ((float) shakeLeft / 8.0f) : 1.0f;
        g_shakeOffX = (int32_t) (std::sin(t * 2.7f) * 85.0f * env);
        g_shakeOffY = (int32_t) (std::cos(t * 3.1f + 0.8f) * 85.0f * env);
    }
    if (shakeLeft <= 0 || !g_shakeTickAdvanced) return;
    if (dk2::CWorld_instance.pGameSession && dk2::CWorld_instance.pGameSession->inMenu) return;
    outCamXY[0] += g_shakeOffX;
    outCamXY[1] += g_shakeOffY;
}

void patch::resetEngineGameplayFixes() {
    std::memset(g_engineFixTrack, 0, sizeof(g_engineFixTrack));
    g_engineFixLastRunTick = 0;
    g_engineFixLastWorld = nullptr;
    g_shakeLastBridge = nullptr;
    g_shakeLastTick = -1;
    g_shakePrevLeft = 0;
    g_shakeOffX = 0;
    g_shakeOffY = 0;
    g_shakeTickAdvanced = false;
    g_e19AngryDropLogCount = 0u;
    g_e19AngryDropLastLogTick = 0u;
    patch::smart_imp_haul_pathing::reset();
}

void patch::tickEngineGameplayFixes(dk2::CWorld *world) {
    if (!world || patch::original_compatible::enable) return;
    uint32_t tick = world->getGameTick();
    if (world != g_engineFixLastWorld || tick <= 2u || tick < g_engineFixLastRunTick
        || (tick - g_engineFixLastRunTick) > 100u) {
        std::memset(g_engineFixTrack, 0, sizeof(g_engineFixTrack));
        g_engineFixLastWorld = world;
        g_engineFixLastRunTick = tick;
        return;
    }
    if ((tick - g_engineFixLastRunTick) < 20u) return;
    uint32_t dt = tick - g_engineFixLastRunTick;
    g_engineFixLastRunTick = tick;
    using StuckTrack = EngineStuckTrack;
    auto &s_track = g_engineFixTrack;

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
                // Audit Fix (1.3): Update tag-recycle & stillTicks BEFORE horny-prison-recall so recycled tags reset cleanly!
                if (tr.lastSeenTick == 0u || (tick - tr.lastSeenTick) > 60u
                    || tr.lastTypeId != c->typeId || tr.lastPlayerId != pId) {
                    tr.lastX = c->f16_pos.x;
                    tr.lastY = c->f16_pos.y;
                    tr.lastTypeId = c->typeId;
                    tr.lastPlayerId = pId;
                    tr.stillTicks = 0u;
                    tr.hornyPrisonTicks = 0u;
                } else if (std::abs(c->f16_pos.x - tr.lastX) > 256
                           || std::abs(c->f16_pos.y - tr.lastY) > 256) {
                    tr.lastX = c->f16_pos.x;
                    tr.lastY = c->f16_pos.y;
                    tr.stillTicks = 0u;
                } else {
                    tr.stillTicks = (uint16_t) std::min<uint32_t>(10000u, (uint32_t) tr.stillTicks + dt);
                }
                tr.lastSeenTick = tick;

                int tx = (int) (c->f16_pos.x >> 12);
                int ty = (int) (c->f16_pos.y >> 12);
                dk2::MyMapElement *curMe = (tx >= 1 && ty >= 1 && tx < mapW - 1 && ty < mapH - 1)
                                           ? world->v_getMapElem(tx, ty) : nullptr;

                // v27.0 Symmetric Anti-Exploit Fix + Audit Fix (1.3) (100% fair for BOTH Human & AI):
                // Only recall a Horned Reaper if he is TRULY walled/caged inside an enemy Prison (typeId == 11, NOT 9!)
                // AND NOT fighting AND actually stuck (stillTicks >= 40t or surrounded with no walkable non-prison exit)
                // for >= 80t (~4 sec). Walking/fighting inside an open enemy Prison NEVER triggers recall!
                bool isReaper = (c->typeId == 27u
                                 || (world->hornedReaperTypeId > 0 && c->typeId == (uint8_t) world->hornedReaperTypeId));
                if (isReaper && !patch::original_compatible::enable
                    && c->isInBattleFlag == 0
                    && c->cstate.currentStateId != 0xF2 && c->cstate.currentStateId != 0xF1) {
                    bool inEnemyPrison = false;
                    auto checkRoomIsEnemyPrison = [&](uint16_t rTag) -> bool {
                        if (rTag == 0u || rTag >= 4096u || !dk2::sceneObjectsPresent[rTag]) return false;
                        auto *rm = (const dk2::CRoom *) dk2::sceneObjects[rTag];
                        return rm && !rm->destroyed && !rm->beingDeleted
                               && rm->typeId == 11 /*CRoom_typeId_Prison*/
                               && rm->playerId != pId
                               && pl->fun_4BF390(rm->playerId) != 0;
                    };
                    if (checkRoomIsEnemyPrison((uint16_t) c->roomId)) {
                        inEnemyPrison = true;
                    } else if (curMe && checkRoomIsEnemyPrison((uint16_t) (curMe->_roomIdFFF & 0x0FFFu))) {
                        inEnemyPrison = true;
                    }
                    if (inEnemyPrison) {
                        // Audit Fix (2.4): Whole-room BFS (up to 48 tiles) to check if the enemy Prison has ANY
                        // walkable exit to a non-prison tile without a locked enemy door!
                        // - Sealed/walled cage (!hasOpenExit): recall after 80t even if Horny paces inside the 3x3 cage!
                        // - Open Prison (hasOpenExit): NEVER recall while moving/fighting; only if truly stuck >= 120t!
                        auto hasLockedDoorAt = [&](int x, int y) -> bool {
                            int pGuardD = 0;
                            for (uint16_t dpTag = world->playerList.allocatedList;
                                 dpTag != 0u && dpTag < 4096u && pGuardD < 32; ++pGuardD) {
                                if (!dk2::sceneObjectsPresent[dpTag]) break;
                                auto *dpl = (dk2::CPlayer *) dk2::sceneObjects[dpTag];
                                if (!dpl) break;
                                dpTag = dpl->nextIdx;
                                if (dpl->f0_tagId == pId) continue;
                                uint16_t dTag = (uint16_t) dpl->ownedDoor_first;
                                for (int dg = 0; dg < 128 && dTag > 0u && dTag < 4096u; ++dg) {
                                    if (!dk2::sceneObjectsPresent[dTag]) break;
                                    auto *dr = (dk2::CDoor *) dk2::sceneObjects[dTag];
                                    if (!dr) break;
                                    uint16_t nextD = dr->fC_playerNodeY;
                                    if (dr->blueprint == 0 && dr->f3C_health > 0 && dr->doorLock != 0
                                        && (int) (dr->f16_pos.x >> 12) == x && (int) (dr->f16_pos.y >> 12) == y) {
                                        return true;
                                    }
                                    if (nextD == dTag) break;
                                    dTag = nextD;
                                }
                            }
                            return false;
                        };
                        bool hasOpenExit = false;
                        int qx[48], qy[48];
                        int qh = 0, qt = 0;
                        qx[qt] = tx; qy[qt] = ty; ++qt;
                        static const int kDx4[4] = {1, -1, 0, 0};
                        static const int kDy4[4] = {0, 0, 1, -1};
                        while (qh < qt && !hasOpenExit) {
                            int cx = qx[qh], cy = qy[qh]; ++qh;
                            for (int d = 0; d < 4; ++d) {
                                int nx = cx + kDx4[d], ny = cy + kDy4[d];
                                if (!isWalkableSafeTile(nx, ny)) continue;
                                if (hasLockedDoorAt(nx, ny)) continue;
                                dk2::MyMapElement *nme = world->v_getMapElem(nx, ny);
                                if (!nme) continue;
                                if (!checkRoomIsEnemyPrison((uint16_t) (nme->_roomIdFFF & 0x0FFFu))) {
                                    hasOpenExit = true;
                                    break;
                                }
                                if (qt < 48) {
                                    bool seen = false;
                                    for (int k = 0; k < qt; ++k) {
                                        if (qx[k] == nx && qy[k] == ny) { seen = true; break; }
                                    }
                                    if (!seen) { qx[qt] = nx; qy[qt] = ny; ++qt; }
                                }
                            }
                        }
                        if (!hasOpenExit) {
                            tr.hornyPrisonTicks = (uint16_t) std::min<uint32_t>(60000u, (uint32_t) tr.hornyPrisonTicks + dt);
                            if (tr.hornyPrisonTicks >= 80u) {
                                tr.hornyPrisonTicks = 0u;
                                c->cstate.setCurrentState_476D30(0xF2, nullptr);
                                patch::log::dbg("[engine_fixes] horny-prison-recall: player=%u tick=%u tag=%u walled/locked inside enemy Prison -> recalled (0xF2)",
                                                (unsigned) pId, tick, (unsigned) c->f0_tagId);
                            }
                        } else if (tr.stillTicks >= 120u) {
                            tr.hornyPrisonTicks = 0u;
                            c->cstate.setCurrentState_476D30(0xF2, nullptr);
                            patch::log::dbg("[engine_fixes] horny-prison-recall: player=%u tick=%u tag=%u stuck(still=%u) in open enemy Prison -> recalled (0xF2)",
                                            (unsigned) pId, tick, (unsigned) c->f0_tagId, (unsigned) tr.stillTicks);
                        } else {
                            tr.hornyPrisonTicks = 0u;
                        }
                    } else {
                        tr.hornyPrisonTicks = 0u;
                    }
                } else {
                    tr.hornyPrisonTicks = 0u;
                }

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
