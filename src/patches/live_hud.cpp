#include "live_hud.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <ddraw.h>
#include <dk2/CBridge.h>
#include <dk2/CCamera.h>
#include <dk2/CPCEngineInterface.h>
#include <dk2/CWorld.h>
#include <dk2/GameAction.h>
#include <dk2/GameActionCtx.h>
#include <dk2/Obj6F2550.h>
#include <dk2/entities/CCreature.h>
#include <dk2/entities/CDoor.h>
#include <dk2/entities/CPlayer.h>
#include <dk2/entities/CRoom.h>
#include <dk2/entities/CTrap.h>
#include <dk2/entities/data/MyCreatureDataObj.h>
#include <dk2/MyDdSurfaceEx.h>
#include <dk2/utils/Vec3i.h>
#include "dk2_globals.h"
#include "patches/ai_sandbox.h"
#include "patches/logging.h"
#include "patches/opengl/opengl_patch.h"
#include "patches/smart_ai.h"
#include "tools/flame_config.h"

flame_config::define_flame_option<bool> o_player_no_fog_of_war(
    "flame:player-no-fog-of-war", flame_config::OG_Config,
    "Reveal the entire dungeon & minimap strictly for the human player in Single Player.\n"
    "- Automatically disabled in Multiplayer.\n"
    "- Smart AI stays 100% blind behind its own fair fog-of-war (visGrid).\n",
    false
);

flame_config::define_flame_option<bool> o_spectator_mode(
    "flame:spectator-mode", flame_config::OG_Config,
    "Interactive Spectator Mode (Single Player Skirmish only):\n"
    "- Converts Player 1 to Smart AI so all Keepers play AI vs AI in real time.\n"
    "- Reveals the whole dungeon & minimap for you (while every AI stays 100% fair on visGrid).\n"
    "- Gives you 100% free camera movement (WASD/mouse/wheel/minimap + F10 to jump between Keepers)\n"
    "  while blocking all world-mutating clicks so you cannot accidentally interfere.\n"
    "- Toggle FLAME LIVE HUD anytime with F9 (or enable 'Show Live HUD on Start [F9]').\n",
    false
);

flame_config::define_flame_option<bool> o_live_hud_default(
    "flame:live-hud", flame_config::OG_Config,
    "Show the Obsidian & Forged Gold FLAME LIVE HUD overlay on match start (toggle anytime with F9).\n"
    "- Player mode: strictly your own honest economy/army/tech/FPS metrics.\n"
    "- Spectator / AI Sandbox mode: multi-Keeper live scoreboard + [F10] Keeper inspector.\n",
    false
);

namespace {

    bool g_hudInitialized = false;
    bool g_hudVisible = false;
    bool g_spectatorActive = false;
    int g_spectatorFocusIdx = 0;
    bool g_pendingCameraJump = false;
    DWORD g_lastF9Ms = 0;
    DWORD g_lastF10Ms = 0;

    DWORD g_fpsLastMs = 0;
    int g_fpsFrames = 0;
    int g_fpsCached = 0;

    struct KeeperRow {
        int tag = 0;
        int playerNum = 0;
        bool isLocal = false;
        bool alive = true;
        int gold = 0;
        int mana = 0;
        int maxMana = 200000;
        int netMana = 0;
        int army = 0;
        int imps = 0;
        int avgLvX10 = 10;
        int wage = 0;
        int researched = 0;
        int rooms = 0;
        int doors = 0;
        int traps = 0;
        int kills = 0;
        uint16_t heartX = 0;
        uint16_t heartY = 0;
        uint8_t typeCounts[48] = {};
    };

    std::vector<KeeperRow> g_cachedRows;
    DWORD g_lastRowsMs = 0;
    dk2::CWorld *g_lastRowsWorld = nullptr;
    bool g_cachedLocalAliveHuman = false;

    void ensureHudInit() {
        if (!g_hudInitialized) {
            g_hudInitialized = true;
            g_hudVisible = o_live_hud_default.get() || g_spectatorActive;
        }
    }

    void toggleHud() {
        ensureHudInit();
        DWORD now = GetTickCount();
        if (now - g_lastF9Ms < 180u) return;
        g_lastF9Ms = now;
        g_hudVisible = !g_hudVisible;
    }

    bool g_lastRenderSpectatorMode = false;

    void cycleSpectatorFocus() {
        if (!g_spectatorActive && !g_lastRenderSpectatorMode && !patch::ai_sandbox::enabled()) return;
        DWORD now = GetTickCount();
        if (now - g_lastF10Ms < 180u) return;
        g_lastF10Ms = now;
        ++g_spectatorFocusIdx;
        g_pendingCameraJump = true;
    }

    // 100% VERIFIED directly from Data/editor/Creatures.kwd (DK2 v1.70)
    const char *shortCreatureTag(uint8_t tid) {
        switch (tid) {
        case 3u:  return "Bile";
        case 4u:  return "Mist";
        case 5u:  return "Wlk";
        case 6u:  return "Elf";
        case 7u:  return "Gob";
        case 8u:  return "Vamp";
        case 9u:  return "Skel";
        case 10u: return "Trl";
        case 11u: return "Sal";
        case 12u: return "Fly";
        case 22u: return "BK";
        case 23u: return "DA";
        case 24u: return "Rog";
        case 27u: return "HR";
        case 32u: return "E-Fly";
        case 33u: return "E-Gob";
        case 34u: return "E-Wlk";
        case 35u: return "E-Trl";
        case 36u: return "E-Elf";
        case 37u: return "E-Skel";
        case 38u: return "E-Mist";
        case 39u: return "E-Sal";
        case 40u: return "E-Rog";
        case 41u: return "E-Bile";
        case 42u: return "E-Vamp";
        case 43u: return "E-BK";
        case 44u: return "E-DA";
        case 45u: return "Maid";
        case 46u: return "Jack";
        default:  return "Hero";
        }
    }

    const char *keeperColorLabel(int slotIdx) {
        switch (slotIdx) {
        case 0: return "RED";
        case 1: return "BLU";
        case 2: return "GRN";
        case 3: return "YEL";
        default: return "KPR";
        }
    }

    COLORREF keeperColorRgb(int slotIdx, bool alive) {
        if (!alive) return RGB(140, 92, 86);
        switch (slotIdx) {
        case 0: return RGB(255, 118, 102);
        case 1: return RGB(114, 186, 255);
        case 2: return RGB(130, 232, 134);
        case 3: return RGB(248, 218, 110);
        default: return RGB(238, 224, 196);
        }
    }

    KeeperRow collectKeeperRow(dk2::CPlayer *pl, int localTag) {
        KeeperRow row{};
        if (!pl) return row;
        row.tag = (int) pl->f0_tagId;
        row.playerNum = (int) pl->playerNumber;
        row.isLocal = (row.tag == localTag);
        row.alive = (pl->status == 0 || pl->status == 2);
        row.gold = pl->money;
        row.mana = pl->mana;
        row.maxMana = std::max(1, pl->maxMana);
        row.netMana = pl->fun_4C1770();
        row.researched = (int) pl->statictics.numberOfThingsResearched;
        row.kills = (int) pl->statictics.enemyCreaturesKilled;
        if (dk2::Pos2us *hp = pl->getDungeonHeartPosition()) {
            row.heartX = hp->x;
            row.heartY = hp->y;
        }

        int lvSum = 0;
        uint16_t cTag = (uint16_t) pl->ownedCreature_first;
        for (int g = 0; g < 512 && cTag > 0 && cTag < 4096u; ++g) {
            if (!dk2::sceneObjectsPresent[cTag]) break;
            auto *c = (dk2::CCreature *) dk2::sceneObjects[cTag];
            if (!c) break;
            uint16_t nextTag = (uint16_t) c->fC_playerNodeY;
            if (c->f3C_health > 0 && c->creatureData) {
                if (c->typeId == 1u) {
                    ++row.imps;
                } else {
                    ++row.army;
                    int lvl = std::max(1, (int) c->level);
                    lvSum += lvl;
                    int baseWage = (int) (uint16_t) c->creatureData->f69A;
                    static_assert(offsetof(dk2::Obj6F2550, healthMultiplier_byLevel) == 0xE1);
                    int mult = (lvl > 1 && dk2::g_pObj6F2550)
                               ? (int) reinterpret_cast<const int16_t *>(
                                     reinterpret_cast<const uint8_t *>(dk2::g_pObj6F2550) + 0x12Du)[std::clamp(lvl, 2, 10) - 2]
                               : 100;
                    int w = (lvl <= 1) ? baseWage : (baseWage * mult) / 100;
                    row.wage += std::max(0, w) + std::max(0, c->paymentNeeded);
                    if (c->typeId < 48u) ++row.typeCounts[c->typeId];
                }
            }
            if (nextTag == cTag) break;
            cTag = nextTag;
        }
        row.avgLvX10 = (row.army > 0) ? ((lvSum * 10) / row.army) : 0;

        uint16_t rTag = pl->roomList;
        for (int g = 0; g < 256 && rTag > 0 && rTag < 4096u; ++g) {
            if (!dk2::sceneObjectsPresent[rTag]) break;
            auto *r = (dk2::CRoom *) dk2::sceneObjects[rTag];
            if (!r) break;
            uint16_t nextTag = r->playerRoomListNodeY;
            if (!r->destroyed && !r->beingDeleted && r->playerId == pl->f0_tagId) {
                ++row.rooms;
            }
            if (nextTag == rTag) break;
            rTag = nextTag;
        }
        uint16_t dTag = (uint16_t) pl->ownedDoor_first;
        for (int g = 0; g < 128 && dTag > 0 && dTag < 4096u; ++g) {
            if (!dk2::sceneObjectsPresent[dTag]) break;
            auto *d = (dk2::CDoor *) dk2::sceneObjects[dTag];
            if (!d) break;
            uint16_t nextTag = (uint16_t) d->fC_playerNodeY;
            if (d->f3C_health > 0) ++row.doors;
            if (nextTag == dTag) break;
            dTag = nextTag;
        }
        uint16_t tTag = (uint16_t) pl->ownedTrap_first;
        for (int g = 0; g < 128 && tTag > 0 && tTag < 4096u; ++g) {
            if (!dk2::sceneObjectsPresent[tTag]) break;
            auto *t = (dk2::CTrap *) dk2::sceneObjects[tTag];
            if (!t) break;
            uint16_t nextTag = (uint16_t) t->fC_playerNodeY;
            if (t->f3C_health > 0) ++row.traps;
            if (nextTag == tTag) break;
            tTag = nextTag;
        }
        return row;
    }

    std::string buildRosterSummary(const KeeperRow &r) {
        // Priority display order using 100% verified Data/editor/Creatures.kwd IDs:
        static const uint8_t kOrder[] = {
            27u, 23u, 44u, 22u, 43u, 8u, 42u, 4u, 38u, 5u, 34u, 3u, 41u,
            11u, 39u, 6u, 36u, 10u, 35u, 24u, 40u, 9u, 37u, 45u, 7u, 33u, 12u, 32u
        };
        std::string out;
        char tok[24];
        int shown = 0;
        for (uint8_t tid : kOrder) {
            if (r.typeCounts[tid] > 0 && shown < 8) {
                if (!out.empty()) out += " ";
                std::snprintf(tok, sizeof(tok), "%ux%s", (unsigned) r.typeCounts[tid], shortCreatureTag(tid));
                out += tok;
                ++shown;
            }
        }
        // Complete DK2 v1.70 Hero IDs: 2 (Tristran), 13..21 (Knight..Reginald), 25..26 (Guard/Felix), 28..31 (Stone/Lord/Royal/Balder)
        int heroes = r.typeCounts[2u] + r.typeCounts[25u] + r.typeCounts[26u];
        for (uint8_t tid = 13u; tid <= 21u; ++tid) heroes += r.typeCounts[tid];
        for (uint8_t tid = 28u; tid <= 31u; ++tid) heroes += r.typeCounts[tid];
        if (heroes > 0) {
            if (!out.empty()) out += " ";
            std::snprintf(tok, sizeof(tok), "%dxHero", heroes);
            out += tok;
        }
        if (out.empty()) out = "(no combat units)";
        return out;
    }

    HFONT getHudFont(bool bold, int height) {
        static HFONT s_titleFont = nullptr;
        static HFONT s_bodyFont = nullptr;
        HFONT &slot = bold ? s_titleFont : s_bodyFont;
        if (!slot) {
            slot = CreateFontA(
                -height, 0, 0, 0,
                bold ? FW_BOLD : FW_NORMAL,
                FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                CLEARTYPE_QUALITY, FIXED_PITCH | FF_MODERN,
                bold ? "Georgia" : "Consolas"
            );
        }
        return slot;
    }

    void revealMapForHumanOnly(dk2::CWorld *world) {
        using FnDisableFog = void (__thiscall *)(void *);
        auto fnDisableFog = reinterpret_cast<FnDisableFog>(0x00451EF0u);
        fnDisableFog(&world->cmap);
    }

    bool g_asyncF9Down = false;
    bool g_asyncF10Down = false;

    void pollHudHotkeys() {
        HWND fg = GetForegroundWindow();
        if (!fg) {
            g_asyncF9Down = false;
            g_asyncF10Down = false;
            return;
        }
        DWORD fgPid = 0;
        GetWindowThreadProcessId(fg, &fgPid);
        if (fgPid != GetCurrentProcessId()) {
            g_asyncF9Down = false;
            g_asyncF10Down = false;
            return;
        }
        bool f9Now = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        if (f9Now && !g_asyncF9Down) toggleHud();
        g_asyncF9Down = f9Now;

        bool f10Now = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
        if (f10Now && !g_asyncF10Down) cycleSpectatorFocus();
        g_asyncF10Down = f10Now;
    }

    void paintHudPanel(
        HDC hdc, int x0, int y0, int panelW, int panelH,
        bool spectatorMode, uint32_t tick, const std::vector<KeeperRow> &rows
    ) {
        int x1 = x0 + panelW;
        int y1 = y0 + panelH;

        // Cached static GDI brushes/pens (0 per-frame GDI allocations!)
        static HBRUSH bgBrush  = CreateSolidBrush(RGB(14, 10, 8));
        static HBRUSH hdrBrush = CreateSolidBrush(RGB(30, 18, 12));
        static HBRUSH focBrush = CreateSolidBrush(RGB(24, 16, 11));
        static HPEN outerGold  = CreatePen(PS_SOLID, 2, RGB(204, 154, 74));
        static HPEN innerGold  = CreatePen(PS_SOLID, 1, RGB(126, 90, 40));

        RECT rcPanel{x0, y0, x1, y1};
        RECT rcHdr{x0 + 2, y0 + 2, x1 - 2, y0 + 26};
        FillRect(hdc, &rcPanel, bgBrush);
        FillRect(hdc, &rcHdr, hdrBrush);

        HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        HGDIOBJ oldPen = SelectObject(hdc, outerGold);
        Rectangle(hdc, x0, y0, x1, y1);
        SelectObject(hdc, innerGold);
        Rectangle(hdc, x0 + 3, y0 + 3, x1 - 3, y1 - 3);

        SetBkMode(hdc, TRANSPARENT);
        HGDIOBJ oldFont = SelectObject(hdc, getHudFont(true, 13));
        SetTextColor(hdc, RGB(246, 206, 122));

        // Exact 20Hz simulation clock: immune to 60-240 FPS drift, freezes on Pause/Esc, accurate when HUD hidden!
        uint32_t elapsedSec = tick / 20u;
        uint32_t elapsedMin = elapsedSec / 60u;
        uint32_t elapsedRemSec = elapsedSec % 60u;

        char hdrBuf[160];
        if (spectatorMode) {
            std::snprintf(hdrBuf, sizeof(hdrBuf), "SPECTATOR [F9|F10]  %02u:%02u (t=%u)  |  %d FPS",
                          elapsedMin, elapsedRemSec, tick, g_fpsCached);
        } else {
            std::snprintf(hdrBuf, sizeof(hdrBuf), "FLAME HUD [F9]  %02u:%02u (t=%u)  |  %d FPS",
                          elapsedMin, elapsedRemSec, tick, g_fpsCached);
        }
        TextOutA(hdc, x0 + 10, y0 + 7, hdrBuf, (int) std::strlen(hdrBuf));

        SelectObject(hdc, getHudFont(false, 12));
        char line[192];

        if (!spectatorMode) {
            const KeeperRow *me = nullptr;
            for (const auto &r : rows) {
                if (r.isLocal) { me = &r; break; }
            }
            if (me) {
                int manaPct = (int) ((int64_t) me->mana * 100 / me->maxMana);
                int curY = y0 + 34;

                SetTextColor(hdc, RGB(246, 206, 122));
                std::snprintf(line, sizeof(line), "Gold: %-7d   Wage: %-6d", me->gold, me->wage);
                TextOutA(hdc, x0 + 12, curY, line, (int) std::strlen(line));
                curY += 19;

                SetTextColor(hdc, RGB(122, 198, 246));
                std::snprintf(line, sizeof(line), "Mana: %d/%d (%d%%)  Net: %+d/s",
                              me->mana, me->maxMana, manaPct, me->netMana);
                TextOutA(hdc, x0 + 12, curY, line, (int) std::strlen(line));
                curY += 19;

                SetTextColor(hdc, RGB(236, 220, 194));
                std::snprintf(line, sizeof(line), "Army: %-3d (avgLv %.1f)   Imps: %-2d",
                              me->army, me->avgLvX10 / 10.0, me->imps);
                TextOutA(hdc, x0 + 12, curY, line, (int) std::strlen(line));
                curY += 19;

                SetTextColor(hdc, RGB(166, 224, 152));
                std::snprintf(line, sizeof(line), "Tech: %-2d   Rooms: %-2d   Kills: %-4d",
                              me->researched, me->rooms, me->kills);
                TextOutA(hdc, x0 + 12, curY, line, (int) std::strlen(line));
                curY += 19;

                SetTextColor(hdc, RGB(168, 146, 118));
                std::snprintf(line, sizeof(line), "Tick: %u   (%02u:%02u @20Hz)",
                              tick, (tick / 1200u), (tick / 20u) % 60u);
                TextOutA(hdc, x0 + 12, curY, line, (int) std::strlen(line));
            }
        } else {
            int focusIdx = g_spectatorFocusIdx % (int) rows.size();
            int curY = y0 + 32;
            SetTextColor(hdc, RGB(180, 154, 114));
            const char *colHdr = "  CLR  Gold    Mana%(Net)  Army Imp  AvgLv Tech D/T  Kills";
            TextOutA(hdc, x0 + 8, curY, colHdr, (int) std::strlen(colHdr));
            curY += 18;

            for (int i = 0; i < (int) rows.size(); ++i) {
                const KeeperRow &r = rows[i];
                int colorSlot = (r.playerNum >= 3 && r.playerNum <= 6) ? (r.playerNum - 3) : i;
                int manaPct = (int) ((int64_t) r.mana * 100 / r.maxMana);
                SetTextColor(hdc, keeperColorRgb(colorSlot, r.alive));
                std::snprintf(line, sizeof(line), "%c %s  %-7d %3d%%(%+4d)  %-4d %-3d  %4.1f  %-4d %d/%-2d %-4d %s",
                              (i == focusIdx) ? '>' : ' ',
                              keeperColorLabel(colorSlot), r.gold, manaPct, r.netMana,
                              r.army, r.imps, r.avgLvX10 / 10.0, r.researched,
                              r.doors, r.traps, r.kills, r.alive ? "" : "KO");
                TextOutA(hdc, x0 + 8, curY, line, (int) std::strlen(line));
                curY += 20;
            }

            // Focused Keeper live detail panel (Archetype + Gambit/Phase + Tempo + exact Mana/Wage + Creatures!)
            curY += 4;
            RECT rcFoc{x0 + 6, curY, x1 - 6, y1 - 6};
            FillRect(hdc, &rcFoc, focBrush);
            const KeeperRow &fr = rows[focusIdx];
            int focColorSlot = (fr.playerNum >= 3 && fr.playerNum <= 6) ? (fr.playerNum - 3) : focusIdx;
            const char *archNm = "Keeper";
            const char *gambNm = "-";
            const char *phasNm = "-";
            const char *tempNm = "-";
            bool hasBrief = patch::smart_ai::getKeeperLiveBrief((uint16_t) fr.tag, archNm, gambNm, phasNm, tempNm);

            SetTextColor(hdc, RGB(246, 206, 122));
            if (hasBrief) {
                std::snprintf(line, sizeof(line), "[F10] %s [%s]  %s(%s) | %s",
                              keeperColorLabel(focColorSlot), archNm, gambNm, phasNm, tempNm);
            } else {
                std::snprintf(line, sizeof(line), "[F10] %s (Human/Vanilla)  Rooms=%d",
                              keeperColorLabel(focColorSlot), fr.rooms);
            }
            TextOutA(hdc, x0 + 10, curY + 4, line, (int) std::min<size_t>(std::strlen(line), 72u));

            SetTextColor(hdc, RGB(144, 208, 246));
            std::snprintf(line, sizeof(line), "Gold=%d  Wage=%d  Mana=%d/%d  Rooms=%d",
                          fr.gold, fr.wage, fr.mana, fr.maxMana, fr.rooms);
            TextOutA(hdc, x0 + 10, curY + 22, line, (int) std::min<size_t>(std::strlen(line), 72u));

            SetTextColor(hdc, RGB(214, 204, 184));
            std::string roster = "Units: " + buildRosterSummary(fr);
            TextOutA(hdc, x0 + 10, curY + 40, roster.c_str(), (int) std::min<size_t>(roster.size(), 72u));
        }

        SelectObject(hdc, oldFont);
        SelectObject(hdc, oldPen);
        SelectObject(hdc, oldBrush);
    }

    // v30.0 Wave E5-2 (BUG-S1-03): Shared winner-banner renderer using 1-based Keeper P1..P4 + color label!
    void paintWinnerBanner(HDC hdc, int bx, int by, int bw, int bh, const KeeperRow *spectatorWinner) {
        if (!spectatorWinner) return;
        RECT brc{bx, by, bx + bw, by + bh};
        HBRUSH bgBr = CreateSolidBrush(RGB(18, 14, 10));
        FillRect(hdc, &brc, bgBr);
        DeleteObject(bgBr);
        HPEN bPen = CreatePen(PS_SOLID, 2, RGB(225, 185, 70));
        HGDIOBJ oldP = SelectObject(hdc, bPen);
        HGDIOBJ oldB = SelectObject(hdc, GetStockObject(NULL_BRUSH));
        Rectangle(hdc, bx, by, bx + bw, by + bh);
        SelectObject(hdc, oldB);
        SelectObject(hdc, oldP);
        DeleteObject(bPen);
        SetBkMode(hdc, TRANSPARENT);
        static HFONT s_bannerFont = nullptr;
        if (!s_bannerFont) {
            s_bannerFont = CreateFontA(18, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY,
                                       DEFAULT_PITCH | FF_SWISS, "Segoe UI");
        }
        HGDIOBJ oldF = s_bannerFont ? SelectObject(hdc, s_bannerFont) : nullptr;
        char msg[200];
        int wSlot = (spectatorWinner->playerNum >= 3 && spectatorWinner->playerNum <= 6)
                    ? (spectatorWinner->playerNum - 3) : 0;
        int dispNum = (spectatorWinner->playerNum >= 3 && spectatorWinner->playerNum <= 6)
                      ? (wSlot + 1) : spectatorWinner->playerNum;
        const char *wCol = keeperColorLabel(wSlot);
        const char *wArch = nullptr, *wGam = nullptr, *wPh = nullptr, *wTmp = nullptr;
        if (patch::smart_ai::getKeeperLiveBrief((uint16_t) spectatorWinner->tag, wArch, wGam, wPh, wTmp) && wArch) {
            std::snprintf(msg, sizeof(msg), "MATCH FINISHED  -  WINNER: Keeper P%d [%s] (%s)  |  Press ESC to exit",
                          dispNum, wCol, wArch);
        } else {
            std::snprintf(msg, sizeof(msg), "MATCH FINISHED  -  WINNER: Keeper P%d [%s]  |  Press ESC to exit",
                          dispNum, wCol);
        }
        SetTextColor(hdc, RGB(255, 220, 96));
        DrawTextA(hdc, msg, -1, &brc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (oldF) SelectObject(hdc, oldF);
    }

    // Software DIB -> DirectDraw Lock fallback if GetDC fails on any GPU/wrapper
    bool blitHudViaLock(
        LPDIRECTDRAWSURFACE ddSurf, int x0, int y0, int panelW, int panelH,
        bool spectatorMode, uint32_t tick, const std::vector<KeeperRow> &rows,
        const KeeperRow *bannerWinner = nullptr
    ) {
        static HDC s_memDc = nullptr;
        static HBITMAP s_dib = nullptr;
        static HGDIOBJ s_oldBmp = nullptr;
        static uint32_t *s_bits = nullptr;
        static int s_dibW = 0;
        static int s_dibH = 0;

        if (!s_memDc) {
            s_memDc = CreateCompatibleDC(nullptr);
            if (!s_memDc) return false;
        }
        if (!s_dib || s_dibW < panelW || s_dibH < panelH) {
            if (s_dib) {
                if (s_oldBmp) {
                    SelectObject(s_memDc, s_oldBmp);
                    s_oldBmp = nullptr;
                }
                DeleteObject(s_dib);
                s_dib = nullptr;
                s_bits = nullptr;
            }
            int allocW = std::max(panelW, 600);
            int allocH = std::max(panelH, 260);
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = allocW;
            bmi.bmiHeader.biHeight = -allocH;  // top-down 32-bit BGRX
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            void *bits = nullptr;
            s_dib = CreateDIBSection(s_memDc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (!s_dib || !bits) return false;
            s_oldBmp = SelectObject(s_memDc, s_dib);
            s_bits = (uint32_t *) bits;
            s_dibW = allocW;
            s_dibH = allocH;
        }

        if (bannerWinner) {
            paintWinnerBanner(s_memDc, 0, 0, panelW, panelH, bannerWinner);
        } else {
            paintHudPanel(s_memDc, 0, 0, panelW, panelH, spectatorMode, tick, rows);
        }
        GdiFlush();

        DDSURFACEDESC ddsd{};
        ddsd.dwSize = sizeof(ddsd);
        RECT rc{x0, y0, x0 + panelW, y0 + panelH};
        if (FAILED(ddSurf->Lock(&rc, &ddsd, DDLOCK_WAIT | DDLOCK_WRITEONLY, nullptr)) || !ddsd.lpSurface) {
            return false;
        }

        const int bpp = (int) ddsd.ddpfPixelFormat.dwRGBBitCount;
        const int pitch = (int) ddsd.lPitch;
        uint8_t *dstBase = (uint8_t *) ddsd.lpSurface;

        if (bpp == 32) {
            for (int y = 0; y < panelH; ++y) {
                std::memcpy(dstBase + y * pitch, s_bits + y * s_dibW, (size_t) panelW * 4u);
            }
        } else if (bpp == 16) {
            bool is565 = (ddsd.ddpfPixelFormat.dwGBitMask == 0x07E0u);
            for (int y = 0; y < panelH; ++y) {
                const uint32_t *srcRow = s_bits + y * s_dibW;
                uint16_t *dstRow = (uint16_t *) (dstBase + y * pitch);
                for (int x = 0; x < panelW; ++x) {
                    uint32_t px = srcRow[x];
                    uint32_t r = (px >> 16) & 0xFFu;
                    uint32_t g = (px >> 8) & 0xFFu;
                    uint32_t b = px & 0xFFu;
                    if (is565) {
                        dstRow[x] = (uint16_t) (((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
                    } else {
                        dstRow[x] = (uint16_t) (((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
                    }
                }
            }
        }

        ddSurf->Unlock(ddsd.lpSurface);
        return (bpp == 32 || bpp == 16);
    }

}  // namespace

    void patch::live_hud::onMatchStart(dk2::CWorld *world, bool isLoadedSave) {
    bool wasSpectator = g_spectatorActive;
    g_spectatorActive = false;
    g_lastRenderSpectatorMode = false;
    g_spectatorFocusIdx = 0;
    g_pendingCameraJump = false;
    g_cachedRows.clear();
    g_lastRowsMs = 0;
    g_lastRowsWorld = nullptr;
    g_cachedLocalAliveHuman = false;
    if (!world) {
        if (wasSpectator) g_hudVisible = o_live_hud_default.get();
        return;
    }

    auto &cfg = dk2::MyResources_instance.gameCfg;
    // Strictly Single Player Skirmish only for Spectator Mode (useFe_playMode == 2 is Skirmish, 1=Campaign, 3=MP);
    // Player-Only No Fog of War allowed in SP Skirmish & Campaign, never MP or menu diorama or AI sandbox!
    if (cfg.useFe_playMode == 3 || cfg.useFe3d || cfg.useFe2d_unk1) {
        if (wasSpectator) g_hudVisible = o_live_hud_default.get();
        return;
    }
    if (patch::ai_sandbox::enabled()) return;

    // v29.0 Stage 0 (#29): Never hijack a human-controlled loaded save into AI Spectator Mode!
    bool activateSpectator = (o_spectator_mode.get() && cfg.useFe_playMode == 2);
    if (activateSpectator && isLoadedSave) {
        uint16_t meTagChk = world->v_getMEPlayerTagId();
        if (meTagChk > 0u && meTagChk < 4096u && dk2::sceneObjectsPresent[meTagChk]) {
            auto *meChk = (dk2::CPlayer *) dk2::sceneObjects[meTagChk];
            if (meChk && meChk->computerPlayerOn == 0) {
                activateSpectator = false;
            }
        }
    }

    if (activateSpectator) {
        // 1) Hand over Player 1 cleanly to Smart AI (Ded_AI_v28) so all Keepers play AI vs AI live!
        uint16_t meTag = world->v_getMEPlayerTagId();
        if (meTag > 0u && meTag < 4096u && dk2::sceneObjectsPresent[meTag]) {
            auto *me = (dk2::CPlayer *) dk2::sceneObjects[meTag];
            if (me && me->computerPlayerOn == 0 && !isLoadedSave) {
                me->initAsAiPlayer();
                me->setAiLevel(0);
            }
        }
        // 2) Reveal full dungeon & minimap strictly for the spectator (every AI remains 100% blind on visGrid!)
        revealMapForHumanOnly(world);
        // 3) Activate read-only spectator guard; respect flame:live-hud (default OFF, toggle anytime with F9)
        g_spectatorActive = true;
        g_hudInitialized = true;
        g_hudVisible = o_live_hud_default.get();
        patch::log::dbg("[live_hud] Interactive Spectator Mode ACTIVE (P1->AI, full vision for viewer, read-only camera, F9=HUD, F10=Jump Keeper)");
    } else {
        // v29.0 Stage 0 (#29): Reset g_hudVisible only when exiting Spectator Mode (keeps normal F9 toggle intact!).
        if (wasSpectator) g_hudVisible = o_live_hud_default.get();
        if (o_player_no_fog_of_war.get()) {
            revealMapForHumanOnly(world);
            patch::log::dbg("[live_hud] player-only No Fog of War applied (SP only; AI visGrid remains 100%% fair)");
        }
    }
}

bool patch::live_hud::isSpectatorModeActive() {
    auto &cfg = dk2::MyResources_instance.gameCfg;
    if (cfg.useFe_playMode == 3 || cfg.useFe3d || cfg.useFe2d_unk1) return false;
    return g_spectatorActive;
}

void patch::live_hud::filterSpectatorActions(dk2::CWorld *world, dk2::GameActionCtx &actions) {
    (void) world;
    if (!isSpectatorModeActive() || actions.actionArr_count == 0u) return;
    // Allow ONLY non-gameplay session/UI actions (Quit=1, Pause/ESC=92, Restart=102, Pause/Speed/Menu=116, Resync=117, Exit=125);
    // drop ALL world-mutating actions (dig, build, sell, pickup, drop, slap, spells, doors, traps, possession)!
    uint32_t outCnt = 0u;
    for (uint32_t i = 0u; i < actions.actionArr_count && i < 16u; ++i) {
        const dk2::GameAction &act = actions.actionArr[i];
        bool allow = (act.actionKind == 1u || act.actionKind == 92u || act.actionKind == 102u
                      || act.actionKind == 116u || act.actionKind == 117u || act.actionKind == 125u);
        if (allow) {
            if (outCnt != i) {
                actions.actionArr[outCnt] = act;
            }
            ++outCnt;
        }
    }
    actions.actionArr_count = outCnt;
}

void patch::live_hud::onKeyboard(DIDEVICEOBJECTDATA *data) {
    if (!data) return;
    bool isPressed = (data->dwData & 0x80) != 0;
    if (!isPressed) return;
    if (data->dwOfs == DIK_F9) {
        toggleHud();
    } else if (data->dwOfs == DIK_F10) {
        cycleSpectatorFocus();
    }
}

void patch::live_hud::window_proc(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam) {
    (void) hWnd;
    (void) lParam;
    if (Msg == WM_KEYDOWN) {
        if (wParam == VK_F9) toggleHud();
        else if (wParam == VK_F10) cycleSpectatorFocus();
    }
}

void patch::live_hud::render(dk2::MyDdSurfaceEx *offScreenSurf) {
    ensureHudInit();
    pollHudHotkeys();
    DWORD nowMs = GetTickCount();
    ++g_fpsFrames;
    if (g_fpsLastMs == 0u) {
        g_fpsLastMs = nowMs;
    } else if (nowMs - g_fpsLastMs >= 500u) {
        g_fpsCached = (int) ((int64_t) g_fpsFrames * 1000 / std::max<DWORD>(1u, nowMs - g_fpsLastMs));
        g_fpsFrames = 0;
        g_fpsLastMs = nowMs;
    }

    auto &cfg = dk2::MyResources_instance.gameCfg;
    if (cfg.useFe3d || cfg.useFe2d_unk1) return;
    // v30.0 Wave E5-2 (BUG-S1-03): Keep spectator winner banner reachable even when live-hud = false!
    if (!g_hudVisible && !g_pendingCameraJump && !g_spectatorActive) return;

    dk2::CWorld *world = &dk2::CWorld_instance;
    if (!world || world->cmap.width <= 20 || world->cmap.height <= 20) return;

    int localTag = world->v_getMEPlayerTagId();
    bool isMp = (cfg.useFe_playMode == 3);

    // v29.0 Stage 2 (#37) + A5-1 (#6): 20 Hz row-collection cache (50ms), cleared on match start!
    bool needRefreshRows = g_pendingCameraJump
                           || g_cachedRows.empty()
                           || g_lastRowsWorld != world
                           || (nowMs - g_lastRowsMs) >= 50u;
    if (needRefreshRows) {
        g_cachedRows.clear();
        g_cachedLocalAliveHuman = false;
        bool wantAllKeepers = (!isMp && (g_spectatorActive || patch::ai_sandbox::enabled()));
        // Also check local player alive status first so defeated SP player still gets Spectator rows
        if (!wantAllKeepers && localTag > 0 && localTag < 4096 && dk2::sceneObjectsPresent[localTag]) {
            auto *mePl = (dk2::CPlayer *) dk2::sceneObjects[localTag];
            if (mePl && mePl->status != 0 && mePl->status != 2 && !isMp) {
                wantAllKeepers = true;
            }
        }
        int pGuard = 0;
        for (uint16_t pTag = world->playerList.allocatedList; pTag != 0 && pGuard < 32; ++pGuard) {
            if (pTag >= 4096u || !dk2::sceneObjectsPresent[pTag]) break;
            auto *pl = (dk2::CPlayer *) dk2::sceneObjects[pTag];
            if (!pl) break;
            pTag = pl->nextIdx;
            if (pl->f0_tagId == dk2::g_neutralPlayerId || pl->f0_tagId == dk2::g_goodPlayerId) continue;
            if (!wantAllKeepers && (int) pl->f0_tagId != localTag) continue;
            KeeperRow r = collectKeeperRow(pl, localTag);
            if (r.isLocal && (r.alive || pl->status == 2) && !patch::ai_sandbox::enabled() && !g_spectatorActive) {
                g_cachedLocalAliveHuman = true;
            }
            g_cachedRows.push_back(r);
        }
        std::sort(g_cachedRows.begin(), g_cachedRows.end(), [](const KeeperRow &a, const KeeperRow &b) {
            return a.tag < b.tag;
        });
        g_lastRowsMs = nowMs;
        g_lastRowsWorld = world;
    }
    const std::vector<KeeperRow> &rows = g_cachedRows;
    bool localIsAliveHuman = g_cachedLocalAliveHuman;
    if (rows.empty()) return;

    bool spectatorMode = (!isMp && (g_spectatorActive || !localIsAliveHuman));
    g_lastRenderSpectatorMode = spectatorMode;

    // Handle F10 camera jump to focused Keeper's Dungeon Heart (keeps camera 100% free afterward!)
    if (spectatorMode && g_pendingCameraJump) {
        g_pendingCameraJump = false;
        int fi = g_spectatorFocusIdx % (int) rows.size();
        const KeeperRow &tgt = rows[fi];
        if (tgt.heartX > 0 && tgt.heartY > 0 && dk2::CPCEngineInterface_instance_start.pCBridge) {
            dk2::CCamera *cam = dk2::CPCEngineInterface_instance_start.pCBridge->v_fD0_getCamera();
            if (cam) {
                dk2::Vec3i pos{};
                pos.x = ((int) tgt.heartX << 12) + 2048;
                pos.y = ((int) tgt.heartY << 12) + 2048;
                pos.z = 0;
                cam->fun_449AC0(&pos);
            }
        }
    }

    if (!offScreenSurf || !offScreenSurf->dd_surf.dd_surface) return;
    if (patch::opengl_patch::enabled) return;

    uint32_t tick = world->getGameTick();
    // v29.0 A14-4: Spectator Mode winner banner (strictly visual, never auto-closes, zero sandbox impact!)
    const KeeperRow *spectatorWinner = nullptr;
    if (spectatorMode && !patch::ai_sandbox::enabled() && tick >= 300u && rows.size() >= 2) {
        int aliveKeepers = 0;
        for (const KeeperRow &r : rows) {
            if (r.alive) {
                ++aliveKeepers;
                spectatorWinner = &r;
            }
        }
        if (aliveKeepers != 1) spectatorWinner = nullptr;
    }
    if (!g_hudVisible && !spectatorWinner) return;

    int surfW = offScreenSurf->surf.size.w;
    int surfH = offScreenSurf->surf.size.h;
    if (surfW < 640 || surfH < 480) {
        DDSURFACEDESC sd{};
        sd.dwSize = sizeof(sd);
        if (SUCCEEDED(offScreenSurf->dd_surf.dd_surface->GetSurfaceDesc(&sd))) {
            if ((int) sd.dwWidth >= 640) surfW = (int) sd.dwWidth;
            if ((int) sd.dwHeight >= 480) surfH = (int) sd.dwHeight;
        }
    }
    surfW = std::max(640, surfW);
    surfH = std::max(480, surfH);

    HDC hdc = nullptr;
    if (SUCCEEDED(offScreenSurf->dd_surf.dd_surface->GetDC(&hdc)) && hdc) {
        RECT clipRc{};
        if (GetClipBox(hdc, &clipRc) != ERROR && (clipRc.right - clipRc.left) >= 640) {
            surfW = std::min(surfW, (int) (clipRc.right - clipRc.left));
        }
        if (g_hudVisible) {
            int panelW = spectatorMode ? std::min(510, surfW - 24) : 320;
            int panelH = spectatorMode ? (58 + (int) rows.size() * 20 + 72) : 138;
            int x0 = std::max(10, surfW - panelW - 14);
            int y0 = 12;
            if (y0 + panelH <= surfH) {
                paintHudPanel(hdc, x0, y0, panelW, panelH, spectatorMode, tick, rows);
            }
        }
        if (spectatorWinner) {
            int bw = std::min(600, surfW - 40);
            int bh = 54;
            int bx = (surfW - bw) / 2;
            int by = 18;
            paintWinnerBanner(hdc, bx, by, bw, bh, spectatorWinner);
        }
        offScreenSurf->dd_surf.dd_surface->ReleaseDC(hdc);
        return;
    }

    if (g_hudVisible) {
        int panelW = spectatorMode ? std::min(510, surfW - 24) : 320;
        int panelH = spectatorMode ? (58 + (int) rows.size() * 20 + 72) : 138;
        int x0 = std::max(10, surfW - panelW - 14);
        int y0 = 12;
        if (x0 + panelW <= surfW && y0 + panelH <= surfH) {
            blitHudViaLock(offScreenSurf->dd_surf.dd_surface, x0, y0, panelW, panelH, spectatorMode, tick, rows);
        }
    }
    if (spectatorWinner) {
        int bw = std::min(600, surfW - 40);
        int bh = 54;
        int bx = (surfW - bw) / 2;
        int by = 18;
        if (bx >= 0 && by >= 0 && bx + bw <= surfW && by + bh <= surfH) {
            blitHudViaLock(offScreenSurf->dd_surf.dd_surface, bx, by, bw, bh, spectatorMode, tick, rows, spectatorWinner);
        }
    }
}
