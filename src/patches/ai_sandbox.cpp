#include "patches/ai_sandbox.h"

#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

#include <dk2/CWorld.h>
#include <dk2/MyComputerPlayer.h>
#include <dk2/MyPlayerConfig.h>
#include <dk2/PlayerList.h>
#include <dk2/components/CFrontEndComponent.h>
#include <dk2/entities/CCreature.h>
#include <dk2/entities/CDoor.h>
#include <dk2/entities/CPlayer.h>
#include <dk2/entities/CRoom.h>
#include <dk2/entities/CTrap.h>
#include <dk2/entities/data/MyCreatureDataObj.h>
#include <dk2/room_type.h>
#include <dk2_functions.h>
#include <dk2_globals.h>
#include <patches/logging.h>
#include <patches/smart_ai.h>
#include <tools/flame_config.h>

namespace {

    flame_config::define_flame_option<bool> o_skip_intro(
        "flame:skip-intro", flame_config::OG_Config,
        "Skip Bullfrog/EA/DK2 startup intro movies and launch straight into Main Menu\n",
        false
    );
    flame_config::define_flame_option<bool> o_sandbox_enabled(
        "flame:sandbox:enabled", flame_config::OG_Config,
        "Enable automated headless/accelerated AI-vs-AI Skirmish sandbox mode\n",
        false
    );
    flame_config::define_flame_option<int> o_sandbox_fast_forward(
        "flame:sandbox:fast-forward", flame_config::OG_Config,
        "Simulation ticks to run per rendered frame in sandbox mode (1..60)\n",
        20
    );
    flame_config::define_flame_option<int> o_sandbox_max_ticks(
        "flame:sandbox:max-ticks", flame_config::OG_Config,
        "Maximum game ticks before declaring a timeout decision and exiting\n",
        15000
    );
    flame_config::define_flame_option<int> o_sandbox_ai_count(
        "flame:sandbox:ai-count", flame_config::OG_Config,
        "Number of opponent AI Keepers to add in Skirmish (0 = fill all map slots)\n",
        0
    );
    flame_config::define_flame_option<int> o_sandbox_p1_ai_level(
        "flame:sandbox:p1-ai-level", flame_config::OG_Config,
        "Stock AI personality/level (0..7) assigned when converting Player 1 into AI\n",
        0
    );
    flame_config::define_flame_option<int> o_sandbox_vanilla_mask(
        "flame:sandbox:vanilla-player-mask", flame_config::OG_Config,
        "Bitmask of Keeper slot indices (bit 0 = first Keeper, bit 1 = second Keeper, ...) "
        "forced to run original vanilla DK2 AI for A/B tournaments\n",
        0
    );
    flame_config::define_flame_option<int> o_sandbox_seed(
        "flame:sandbox:seed", flame_config::OG_Config,
        "Optional non-zero deterministic world gameSeed override on tick 1\n",
        0
    );
    flame_config::define_flame_option<std::string> o_sandbox_tag(
        "flame:sandbox:tag", flame_config::OG_Config,
        "Scenario label written into sandbox_results.jsonl\n",
        "default"
    );
    flame_config::define_flame_option<std::string> o_sandbox_result_path(
        "flame:sandbox:result-path", flame_config::OG_Config,
        "Output JSONL file path for sandbox match results\n",
        "sandbox/sandbox_results.jsonl"
    );
    flame_config::define_flame_option<bool> o_sandbox_fair_payment_all(
        "flame:sandbox:fair-payment-all", flame_config::OG_Config,
        "Enforce fair room payment for vanilla AI Keepers as well during symmetric sandbox tests\n",
        false
    );
    flame_config::define_flame_option<bool> o_sandbox_ally_vanilla_team(
        "flame:sandbox:ally-vanilla-team", flame_config::OG_Config,
        "Ally all forced-vanilla AI Keepers into a single team against Smart AI (for 1v3 team challenges)\n",
        false
    );

    struct TrackedKeeper {
        uint16_t tagId = 0;
        uint8_t playerNum = 0;
        int slotIdx = 0;
        bool forcedVanilla = false;
        bool alive = true;
        uint32_t eliminatedTick = 0;
    };

    struct SandboxState {
        bool frontEndTriggered = false;
        bool matchInitialized = false;
        bool matchFinished = false;
        uint32_t lastSeenTick = 0;
        uint32_t lastCheckTick = 0;
        uint32_t initialSeed = 0;
        std::string mapName;
        std::vector<TrackedKeeper> keepers;
    };

    SandboxState g_sb;
    thread_local bool g_forcedVanillaEval = false;

    LONG WINAPI sandboxExceptionFilter(EXCEPTION_POINTERS *ep) {
        if (ep && ep->ExceptionRecord && ep->ContextRecord) {
            DWORD eip = ep->ContextRecord->Eip;
            HMODULE hMod = nullptr;
            char modName[MAX_PATH] = "unknown";
            DWORD modOff = 0;
            if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                   (LPCSTR) (uintptr_t) eip, &hMod) && hMod) {
                GetModuleFileNameA(hMod, modName, MAX_PATH);
                modOff = eip - (DWORD) (uintptr_t) hMod;
            }
            std::ofstream ofs("sandbox/crash.log", std::ios::out | std::ios::app);
            if (ofs) {
                ofs << "CRASH tag=" << o_sandbox_tag.get()
                    << " map=" << g_sb.mapName
                    << " code=0x" << std::hex << ep->ExceptionRecord->ExceptionCode
                    << " eip=0x" << eip
                    << " mod=" << modName << "+0x" << modOff
                    << " addr=0x" << ep->ExceptionRecord->ExceptionInformation[1]
                    << std::dec << "\n";
                ofs.flush();
            }
        }
        return EXCEPTION_EXECUTE_HANDLER;
    }

    bool hasLivingHeart(dk2::CPlayer *p) {
        if (!p) return false;
        // v28.0 Phase F9 (#50d): Check live DungeonHeart room FIRST regardless of victory status
        // (fixes onSessionStopped falsely marking the winning Keeper alive=false on 4P KOs!).
        dk2::CRoom *heart = nullptr;
        if (p->findRoomOfType(CRoom_typeId_DungeonHeart, &heart) != 0 && heart) {
            if (!heart->destroyed && !heart->beingDeleted && heart->health > 0) {
                return true;
            }
            return false;
        }
        if (p->status == 1 || p->status == 3) return false;
        // v30.0 Wave E5-3 (HYP-S1): Never fall back to always-true getDungeonHeartPosition() != nullptr when
        // findRoomOfType(DungeonHeart) already proved no living Heart room exists!
        return false;
    }

    bool isKeeperVanillaBySlot(int slotIdx) {
        if (slotIdx < 0 || slotIdx >= 16) return false;
        int mask = o_sandbox_vanilla_mask.get();
        return (mask & (1 << slotIdx)) != 0;
    }

    int findKeeperSlot(const dk2::CPlayer *p) {
        if (!p) return -1;
        for (const TrackedKeeper &k : g_sb.keepers) {
            if (k.tagId == p->f0_tagId) return k.slotIdx;
        }
        // v29.0 Stage 0 (#27): Fallback during CWorld::loadLevel before onWorldTick populates g_sb.keepers!
        if (g_sb.keepers.empty() && p->playerNumber >= 3) {
            return (int) p->playerNumber - 3;
        }
        return -1;
    }

    std::string escapeJson(const std::string &s) {
        std::string out;
        out.reserve(s.size() + 8);
        for (char c : s) {
            if (c == '\"' || c == '\\') {
                out.push_back('\\');
                out.push_back(c);
            } else if ((unsigned char) c >= 0x20u) {
                out.push_back(c);
            }
        }
        return out;
    }

    std::string wideToAscii(const wchar_t *ws) {
        if (!ws) return "";
        std::string out;
        for (const wchar_t *p = ws; *p; ++p) {
            wchar_t ch = *p;
            out.push_back((ch >= 0x20 && ch < 0x7F) ? (char) ch : '_');
        }
        return out;
    }

    struct KeeperSnapshot {
        uint16_t tagId = 0;
        int slotIdx = 0;
        bool vanilla = false;
        bool alive = false;
        uint32_t elimTick = 0;
        int gold = 0;
        int goldMined = 0;
        int goldSpent = 0;
        int mana = 0;
        int maxMana = 0;
        int netMana = 0;
        int area = 0;
        int imps = 0;
        int army = 0;
        int melee = 0;
        int rangedMag = 0;
        double avgLv = 0.0;
        int maxLv = 0;
        int kills = 0;
        int converted = 0;
        int rooms = 0;
        int slabs = 0;
        int doors = 0;
        int traps = 0;
        int researched = 0;
        bool hasLib = false;
        bool hasPit = false;
        bool hasWksp = false;
        bool hasPrison = false;
        bool hasTorture = false;
        bool hasGraveyard = false;
        bool hasTemple = false;
        int score = 0;
    };

    KeeperSnapshot collectKeeperSnapshot(dk2::CWorld *world, const TrackedKeeper &tk) {
        KeeperSnapshot s;
        s.tagId = tk.tagId;
        s.slotIdx = tk.slotIdx;
        s.vanilla = tk.forcedVanilla;
        s.alive = tk.alive;
        s.elimTick = tk.eliminatedTick;
        if (!world || tk.tagId == 0 || tk.tagId >= 4096u || !dk2::sceneObjectsPresent[tk.tagId]) {
            return s;
        }
        dk2::CPlayer *p = (dk2::CPlayer *) dk2::sceneObjects[tk.tagId];
        if (!p) return s;

        s.gold = p->money;
        s.goldMined = std::max(0, p->statictics.goldMined);
        s.goldSpent = std::max(0, p->statictics.moneySpent);
        s.mana = p->mana;
        s.maxMana = p->maxMana;
        s.netMana = p->fun_4C1770();
        s.area = p->dungeonArea;
        s.kills = std::max(0, p->statictics.enemyCreaturesKilled);
        s.converted = std::max(0, p->statictics.creaturesConverted);

        int lvlSum = 0;
        uint16_t cTag = (uint16_t) p->ownedCreature_first;
        for (int guard = 0; guard < 512 && cTag > 0 && cTag < 4096u; ++guard) {
            if (!dk2::sceneObjectsPresent[cTag]) break;
            dk2::CCreature *c = (dk2::CCreature *) dk2::sceneObjects[cTag];
            if (!c) break;
            uint16_t nextTag = c->fC_playerNodeY;
            if (c->f3C_health > 0 && c->creatureData) {
                if ((c->creatureData->flags & 1u) != 0) {
                    ++s.imps;
                } else {
                    ++s.army;
                    int lv = (int) c->level;
                    lvlSum += lv;
                    if (lv > s.maxLv) s.maxLv = lv;
                    if (patch::smart_ai::creatureDropRole(c) == patch::smart_ai::DropRole::RangedOrMagic) ++s.rangedMag;
                    else ++s.melee;
                }
            }
            if (nextTag == cTag) break;
            cTag = nextTag;
        }
        if (s.army > 0) s.avgLv = (double) lvlSum / (double) s.army;

        uint16_t rTag = p->roomList;
        for (int guard = 0; guard < 256 && rTag > 0 && rTag < 4096u; ++guard) {
            if (!dk2::sceneObjectsPresent[rTag]) break;
            dk2::CRoom *r = (dk2::CRoom *) dk2::sceneObjects[rTag];
            if (!r) break;
            uint16_t nextTag = r->playerRoomListNodeY;
            if (!r->destroyed && !r->beingDeleted && r->playerId == p->f0_tagId) {
                ++s.rooms;
                s.slabs += (int) r->size;
                if (r->typeId == CRoom_typeId_Library) s.hasLib = true;
                else if (r->typeId == CRoom_typeId_CombatPit) s.hasPit = true;
                else if (r->typeId == CRoom_typeId_Workshop) s.hasWksp = true;
                else if (r->typeId == CRoom_typeId_Prison) s.hasPrison = true;
                else if (r->typeId == CRoom_typeId_TortureRoom) s.hasTorture = true;
                else if (r->typeId == CRoom_typeId_Graveyard) s.hasGraveyard = true;
                else if (r->typeId == CRoom_typeId_Temple) s.hasTemple = true;
            }
            if (nextTag == rTag) break;
            rTag = nextTag;
        }

        uint16_t dTag = (uint16_t) p->ownedDoor_first;
        for (int guard = 0; guard < 256 && dTag > 0 && dTag < 4096u; ++guard) {
            if (!dk2::sceneObjectsPresent[dTag]) break;
            dk2::CDoor *d = (dk2::CDoor *) dk2::sceneObjects[dTag];
            if (!d) break;
            uint16_t nextTag = d->fC_playerNodeY;
            if (d->blueprint == 0) ++s.doors;
            if (nextTag == dTag) break;
            dTag = nextTag;
        }

        uint16_t tTag = (uint16_t) p->ownedTrap_first;
        for (int guard = 0; guard < 256 && tTag > 0 && tTag < 4096u; ++guard) {
            if (!dk2::sceneObjectsPresent[tTag]) break;
            dk2::CTrap *t = (dk2::CTrap *) dk2::sceneObjects[tTag];
            if (!t) break;
            uint16_t nextTag = t->fC_playerNodeY;
            if (t->f3C_health > 0) ++s.traps;
            if (nextTag == tTag) break;
            tTag = nextTag;
        }

        int maxSpells = world->v_getAvailableSpellCount();
        for (int sid = 1; sid <= maxSpells && sid < 64; ++sid) {
            if (p->fun_4BAFA0((uint8_t) sid) == 3) ++s.researched;
        }

        s.score = (s.alive ? 100000 : 0)
                  + s.kills * 250
                  + s.converted * 400
                  + (int) std::lround(s.army * (100.0 + s.avgLv * 45.0))
                  + s.area * 5
                  + s.goldMined / 50
                  + s.researched * 150;
        return s;
    }

    void writeMatchResultAndExit(dk2::CWorld *world, uint32_t tick, bool timedOut) {
        if (g_sb.matchFinished) return;
        g_sb.matchFinished = true;

        std::vector<KeeperSnapshot> snaps;
        snaps.reserve(g_sb.keepers.size());
        for (const TrackedKeeper &tk : g_sb.keepers) {
            snaps.push_back(collectKeeperSnapshot(world, tk));
        }

        int winnerSlot = -1;
        uint16_t winnerTag = 0;
        std::string winnerMode = "none";
        const KeeperSnapshot *bestSnap = nullptr;
        for (const KeeperSnapshot &s : snaps) {
            bool better = (!bestSnap);
            if (bestSnap) {
                // v28.0 Phase F9 (#50d): Strict tuple priority: alive -> has rooms -> longest survivor -> score!
                if (s.alive != bestSnap->alive) {
                    better = s.alive;
                } else if ((s.rooms > 0) != (bestSnap->rooms > 0)) {
                    better = (s.rooms > 0);
                } else if (s.elimTick != bestSnap->elimTick) {
                    better = (s.elimTick > bestSnap->elimTick);
                } else {
                    better = (s.score > bestSnap->score);
                }
            }
            if (better) {
                bestSnap = &s;
                winnerSlot = s.slotIdx;
                winnerTag = s.tagId;
                winnerMode = s.vanilla ? "vanilla" : "smart";
            }
        }

        std::string outPath = o_sandbox_result_path.get();
        if (outPath.empty()) outPath = "sandbox/sandbox_results.jsonl";
        {
            // Ensure parent directory exists
            size_t slash = outPath.find_last_of("/\\");
            if (slash != std::string::npos) {
                std::string dir = outPath.substr(0, slash);
                CreateDirectoryA(dir.c_str(), nullptr);
            }
            std::ofstream ofs(outPath.c_str(), std::ios::out | std::ios::app);
            if (ofs) {
                ofs << "{"
                    << "\"tag\":\"" << escapeJson(o_sandbox_tag.get()) << "\","
                    << "\"map\":\"" << escapeJson(g_sb.mapName) << "\","
                    << "\"seed\":" << g_sb.initialSeed << ","
                    << "\"endTick\":" << tick << ","
                    << "\"timeout\":" << (timedOut ? "true" : "false") << ","
                    << "\"winnerSlot\":" << winnerSlot << ","
                    << "\"winnerTag\":" << (unsigned) winnerTag << ","
                    << "\"winnerMode\":\"" << winnerMode << "\","
                    << "\"keepers\":[";
                for (size_t i = 0; i < snaps.size(); ++i) {
                    const KeeperSnapshot &s = snaps[i];
                    if (i > 0) ofs << ",";
                    char avgBuf[16];
                    snprintf(avgBuf, sizeof(avgBuf), "%.2f", s.avgLv);
                    ofs << "{"
                        << "\"slot\":" << s.slotIdx << ","
                        << "\"tag\":" << (unsigned) s.tagId << ","
                        << "\"mode\":\"" << (s.vanilla ? "vanilla" : "smart") << "\","
                        << "\"alive\":" << (s.alive ? "true" : "false") << ","
                        << "\"elimTick\":" << s.elimTick << ","
                        << "\"gold\":" << s.gold << ","
                        << "\"mined\":" << s.goldMined << ","
                        << "\"spent\":" << s.goldSpent << ","
                        << "\"mana\":" << s.mana << ","
                        << "\"netMana\":" << s.netMana << ","
                        << "\"area\":" << s.area << ","
                        << "\"imps\":" << s.imps << ","
                        << "\"army\":" << s.army << ","
                        << "\"melee\":" << s.melee << ","
                        << "\"rangedMag\":" << s.rangedMag << ","
                        << "\"avgLv\":" << avgBuf << ","
                        << "\"maxLv\":" << s.maxLv << ","
                        << "\"kills\":" << s.kills << ","
                        << "\"conv\":" << s.converted << ","
                        << "\"rooms\":" << s.rooms << ","
                        << "\"slabs\":" << s.slabs << ","
                        << "\"doors\":" << s.doors << ","
                        << "\"traps\":" << s.traps << ","
                        << "\"res\":" << s.researched << ","
                        << "\"lib\":" << (s.hasLib ? 1 : 0) << ","
                        << "\"pit\":" << (s.hasPit ? 1 : 0) << ","
                        << "\"wksp\":" << (s.hasWksp ? 1 : 0) << ","
                        << "\"pris\":" << (s.hasPrison ? 1 : 0) << ","
                        << "\"tort\":" << (s.hasTorture ? 1 : 0) << ","
                        << "\"grav\":" << (s.hasGraveyard ? 1 : 0) << ","
                        << "\"tmpl\":" << (s.hasTemple ? 1 : 0) << ","
                        << "\"score\":" << s.score
                        << "}";
                }
                ofs << "]}\n";
                ofs.flush();
            }
        }

        uint32_t deadTagMask = 0u;
        for (const KeeperSnapshot &s : snaps) {
            if (!s.alive && s.tagId < 32u) {
                deadTagMask |= (1u << (unsigned) s.tagId);
            }
        }
        patch::smart_ai::emitMatchEndSummary(deadTagMask);
        patch::log::dbg("[ai_sandbox] finished map=%s tick=%u timeout=%d winner=slot%d(%s)",
                        g_sb.mapName.c_str(), tick, (int) timedOut, winnerSlot, winnerMode.c_str());
        ExitProcess(0);
    }

}  // namespace

bool patch::ai_sandbox::enabled() {
    return o_sandbox_enabled.get();
}

static int s_hiddenWindowCached = -1;

void patch::ai_sandbox::setHiddenWindow(bool hidden) {
    s_hiddenWindowCached = hidden ? 1 : 0;
}

bool patch::ai_sandbox::isHiddenWindow() {
    if (s_hiddenWindowCached < 0) {
        // Use GetCommandLineW() (stock MyResources::getExePath mutates GetCommandLineA() in-place!)
        const wchar_t *wcmd = GetCommandLineW();
        s_hiddenWindowCached = (wcmd && wcsstr(wcmd, L"-hidden-sandbox") != nullptr) ? 1 : 0;
    }
    return s_hiddenWindowCached != 0;
}

bool patch::ai_sandbox::skipIntro() {
    return o_skip_intro.get() || o_sandbox_enabled.get();
}

bool patch::ai_sandbox::fairPaymentAll() {
    return o_sandbox_enabled.get() && o_sandbox_fair_payment_all.get();
}

int patch::ai_sandbox::fastForwardTicks() {
    if (!enabled()) return 1;
    return std::clamp(o_sandbox_fast_forward.get(), 1, 120);
}

int patch::ai_sandbox::maxMatchTicks() {
    return std::clamp(o_sandbox_max_ticks.get(), 600, 120000);
}

int patch::ai_sandbox::seedOverride() {
    return o_sandbox_seed.get();
}

void patch::ai_sandbox::reset() {
    g_sb.matchInitialized = false;
    g_sb.matchFinished = false;
    g_sb.lastSeenTick = 0;
    g_sb.lastCheckTick = 0;
    g_sb.initialSeed = 0;
    g_sb.mapName.clear();
    g_sb.keepers.clear();
    g_forcedVanillaEval = false;
}

bool patch::ai_sandbox::onFrontEndMain(dk2::CFrontEndComponent *front) {
    if (!enabled() || !front) return false;
    if (g_sb.frontEndTriggered) return false;
    g_sb.frontEndTriggered = true;

    patch::log::dbg("[ai_sandbox] auto-launching Skirmish from Main Menu");

    // Step 1: Enter Skirmish setup (applies flame:preselected-map automatically).
    dk2::CButton_handleLeftClick_changeMenu(0, 21, front);

    // Step 2: Explicitly configure Slot 0 as local player (converted to AI on tick 1)
    // and Slots 1..targetAis as opponent AI Keepers before action 90 builds gameCfg.aiType[].
    uint8_t mapMaxPlayers = (uint8_t) (front->b4_mapPlayersCount_goldDencity_loseHeartType >> 4);
    if (mapMaxPlayers < 2) mapMaxPlayers = 2;
    if (mapMaxPlayers > 7) mapMaxPlayers = 7;
    int targetAis = o_sandbox_ai_count.get();
    if (targetAis <= 0 || targetAis >= (int) mapMaxPlayers) {
        targetAis = (int) mapMaxPlayers - 1;
    }
    int totalSlots = std::clamp(targetAis + 1, 2, 7);
    front->playerIdx11 = 0;
    for (int i = 0; i < 7; ++i) {
        dk2::MyPlayerConfig *pc = &dk2::g_MyPlayerConfig_instance_arr[i];
        pc->totalTimeMs_shr4 = 0;
        pc->_physMem_mb = 0;
        if (i == 0) {
            pc->flags = (uint8_t) ((pc->flags & 0xD8u) | 2u);  // local player -> aiType[0] = 255
        } else if (i < totalSlots) {
            pc->flags = (uint8_t) ((pc->flags & 0xF8u) | 1u | 0x18u);  // opponent AI -> aiType[i] = 0..7
            *(DWORD *) pc->name_or_aiId = (DWORD) ((i - 1) % 8);
        } else {
            pc->flags = (uint8_t) (pc->flags & 0xF8u);  // empty slot -> aiType[i] = 9
        }
    }
    dk2::g__humanPlayersCount = 1;
    dk2::g__aiPlayersCount = (uint32_t) (totalSlots - 1);

    // Step 3: Start Skirmish immediately (Apply button = action 90 / 0x5A).
    dk2::CButton_handleLeftClick_changeMenu(0, 90, front);
    return true;
}

void patch::ai_sandbox::onWorldTick(dk2::CWorld *world) {
    if (!enabled() || !world || g_sb.matchFinished) return;

    uint32_t tick = world->getGameTick();
    std::string curMap = wideToAscii(dk2::MyResources_instance.gameCfg.levelName);
    if (g_sb.matchInitialized
        && (tick < g_sb.lastSeenTick || (!curMap.empty() && curMap != g_sb.mapName))) {
        reset();
    }
    g_sb.lastSeenTick = tick;

    if (!g_sb.matchInitialized || (tick <= 10u && g_sb.keepers.size() < 2u)) {
        SetUnhandledExceptionFilter(sandboxExceptionFilter);
        int seedOverride = o_sandbox_seed.get();
        if (seedOverride != 0 && g_sb.initialSeed == 0) {
            world->gameSeed = (uint32_t) seedOverride;
        }
        g_sb.initialSeed = world->gameSeed;
        g_sb.mapName = curMap;

        // v29.0 Stage 0 (#27): Populate g_sb.keepers FIRST (sorted by tagId) so slot 0..3 forcedVanilla flags
        // are already set before converting local Player 1 via me->setAiLevel()!
        g_sb.matchInitialized = true;
        g_sb.keepers.clear();

        int slot = 0;
        int pGuard = 0;
        for (uint16_t pTag = world->playerList.allocatedList; pTag != 0 && pGuard < 32; ++pGuard) {
            if (pTag >= 4096u || !dk2::sceneObjects[pTag]) break;
            dk2::CPlayer *p = (dk2::CPlayer *) dk2::sceneObjects[pTag];
            uint16_t nextTag = p->nextIdx;
            if (pTag != dk2::g_neutralPlayerId && pTag != dk2::g_goodPlayerId
                && (hasLivingHeart(p) || p->computerPlayerOn != 0)) {
                TrackedKeeper tk;
                tk.tagId = pTag;
                tk.playerNum = p->playerNumber;
                tk.slotIdx = slot;
                tk.forcedVanilla = isKeeperVanillaBySlot(slot);
                tk.alive = true;
                g_sb.keepers.push_back(tk);
                ++slot;
            }
            if (nextTag == pTag) break;
            pTag = nextTag;
        }

        // Sort keepers by ascending playerNum/tagId; keep slotIdx aligned with findKeeperSlot's (playerNum - 3)
        // so non-contiguous playerNumber maps (e.g. 3 & 5) match vanilla-player-mask identically in loadLevel & onWorldTick!
        std::sort(g_sb.keepers.begin(), g_sb.keepers.end(),
                  [](const TrackedKeeper &a, const TrackedKeeper &b) {
                      return (a.playerNum != b.playerNum) ? (a.playerNum < b.playerNum) : (a.tagId < b.tagId);
                  });
        for (size_t ki = 0; ki < g_sb.keepers.size(); ++ki) {
            int mappedSlot = (g_sb.keepers[ki].playerNum >= 3)
                             ? (g_sb.keepers[ki].playerNum - 3)
                             : (int) ki;
            g_sb.keepers[ki].slotIdx = mappedSlot;
            g_sb.keepers[ki].forcedVanilla = isKeeperVanillaBySlot(mappedSlot);
        }

        uint16_t meTag = world->v_getMEPlayerTagId();
        if (meTag > 0 && meTag < 4096u && dk2::sceneObjects[meTag]) {
            dk2::CPlayer *me = (dk2::CPlayer *) dk2::sceneObjects[meTag];
            if (me && me->computerPlayerOn == 0) {
                me->initAsAiPlayer();
                me->setAiLevel(std::clamp(o_sandbox_p1_ai_level.get(), 0, 7));
            }
        }

        // Optional 1v3 team challenge: ally all forced-vanilla Keepers into one united team!
        // Verified from DKII.EXE isAlly (0x004BF3D0) / isHostile (0x004BF390):
        // player->ally[*(uint8_t*)(other + 0x10FC)] == 1 => allied, 0 => hostile.
        if (o_sandbox_ally_vanilla_team.get()) {
            int alliedPairs = 0;
            for (size_t i = 0; i < g_sb.keepers.size(); ++i) {
                if (!g_sb.keepers[i].forcedVanilla) continue;
                dk2::CPlayer *pA = (dk2::CPlayer *) dk2::sceneObjects[g_sb.keepers[i].tagId];
                if (!pA) continue;
                uint8_t idxA = *((const uint8_t *) pA + 0x10FC);
                for (size_t j = i + 1; j < g_sb.keepers.size(); ++j) {
                    if (!g_sb.keepers[j].forcedVanilla) continue;
                    dk2::CPlayer *pB = (dk2::CPlayer *) dk2::sceneObjects[g_sb.keepers[j].tagId];
                    if (!pB) continue;
                    uint8_t idxB = *((const uint8_t *) pB + 0x10FC);
                    if (idxA < 8u && idxB < 8u) {
                        reinterpret_cast<uint8_t *>(pA)[0x1AEu + idxB] = 1u;
                        reinterpret_cast<uint8_t *>(pB)[0x1AEu + idxA] = 1u;
                        ++alliedPairs;
                    }
                }
            }
            patch::log::dbg("[ai_sandbox] ally-vanilla-team enabled: %d allied pairs locked", alliedPairs);
        }

        patch::log::dbg("[ai_sandbox] match init: map=%s seed=%u keepers=%zu vanillaMask=0x%X ff=%d maxTicks=%d",
                        g_sb.mapName.c_str(), g_sb.initialSeed, g_sb.keepers.size(),
                        (unsigned) o_sandbox_vanilla_mask.get(), fastForwardTicks(), maxMatchTicks());
        return;
    }

    if (tick < 60u) return;
    if (g_sb.lastCheckTick != 0u && tick >= g_sb.lastCheckTick && (tick - g_sb.lastCheckTick) < 30u) {
        return;
    }
    g_sb.lastCheckTick = tick;

    int aliveCount = 0;
    int aliveSmart = 0;
    int aliveVanilla = 0;
    for (TrackedKeeper &tk : g_sb.keepers) {
        if (!tk.alive) continue;
        dk2::CPlayer *p = (tk.tagId > 0 && tk.tagId < 4096u && dk2::sceneObjectsPresent[tk.tagId])
                          ? (dk2::CPlayer *) dk2::sceneObjects[tk.tagId]
                          : nullptr;
        if (!hasLivingHeart(p)) {
            tk.alive = false;
            tk.eliminatedTick = tick;
        } else {
            ++aliveCount;
            if (tk.forcedVanilla) ++aliveVanilla;
            else ++aliveSmart;
        }
    }

    int initialSmart = 0;
    int initialVanilla = 0;
    for (const TrackedKeeper &tk : g_sb.keepers) {
        if (tk.forcedVanilla) ++initialVanilla;
        else ++initialSmart;
    }
    bool teamEnd = o_sandbox_ally_vanilla_team.get() && o_sandbox_vanilla_mask.get() != 0
                   && initialSmart > 0 && initialVanilla > 0
                   && g_sb.keepers.size() >= 2u
                   && (aliveSmart == 0 || aliveVanilla == 0);
    if ((g_sb.keepers.size() >= 2u && aliveCount <= 1) || teamEnd) {
        writeMatchResultAndExit(world, tick, false);
        return;
    }
    if ((int) tick >= maxMatchTicks()) {
        writeMatchResultAndExit(world, tick, true);
        return;
    }
}

void patch::ai_sandbox::onSessionStopped(dk2::CWorld *world) {
    if (!enabled() || !world || g_sb.matchFinished || !g_sb.matchInitialized) return;
    uint32_t tick = world->getGameTick();
    if (tick < 60u) return;
    // Update alive flags before recording (e.g. when local ME player died in a 3p/4p match
    // and DK2 halted the session with the defeat screen).
    for (TrackedKeeper &tk : g_sb.keepers) {
        if (!tk.alive) continue;
        dk2::CPlayer *p = (tk.tagId > 0 && tk.tagId < 4096u && dk2::sceneObjectsPresent[tk.tagId])
                          ? (dk2::CPlayer *) dk2::sceneObjects[tk.tagId]
                          : nullptr;
        if (!hasLivingHeart(p)) {
            tk.alive = false;
            tk.eliminatedTick = tick;
        }
    }
    writeMatchResultAndExit(world, tick, false);
}

bool patch::ai_sandbox::isCurrentPlayerForcedVanilla() {
    return g_forcedVanillaEval;
}

patch::ai_sandbox::ScopedPlayerEval::ScopedPlayerEval(const dk2::CPlayer *player)
    : prevForcedVanilla_(g_forcedVanillaEval) {
    if (enabled() && player) {
        int slot = findKeeperSlot(player);
        g_forcedVanillaEval = (slot >= 0) ? isKeeperVanillaBySlot(slot) : false;
    }
}

patch::ai_sandbox::ScopedPlayerEval::~ScopedPlayerEval() {
    g_forcedVanillaEval = prevForcedVanilla_;
}
