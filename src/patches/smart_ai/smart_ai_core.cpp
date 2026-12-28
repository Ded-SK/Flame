#include "smart_ai_internal.h"
#include "patches/live_hud.h"
#include <random>

using namespace patch::smart_ai::detail;

namespace patch::smart_ai::detail {
    AiState g_aiState;

    inline uint32_t hashArchetypeSeed(uint32_t seed) {
        uint32_t h = seed ^ 0x9E3779B9u;
        h ^= (h >> 16);
        h *= 0x85EBCA6Bu;
        h ^= (h >> 13);
        h *= 0xC2B2AE35u;
        h ^= (h >> 16);
        return h;
    }

    PlayerTactics::KeeperArchetype pickBudgetTierArchetype(dk2::MyComputerPlayer *cp,
                                                           const PlayerTactics *tactics,
                                                           PlayerTactics::EconomyTier tier,
                                                           uint32_t seedH, uint32_t slot, uint32_t matchShift) {
        // v29.0 Block A8-0 ("Sixteen Keepers 4x4"): Strictly disjoint Poor[5] / Mid[5] / Rich[6] pools
        // (0% duplicates even across Strict-Fog tier upgrades!), map-wide availability filter, deterministic
        // Fisher-Yates shuffle, and POST-shuffle slot 0..3 swap boost for map-matched HeroCrusader/RiftTactician!
        using KA = PlayerTactics::KeeperArchetype;
        KA pool[6] = {};
        int n = 0;
        auto roomAvail = [&](uint8_t rt) -> bool {
            if (!cp || !cp->cplayer) return true;
            return cp->cplayer->fun_4BAB20(rt) != 0 && !patch::smart_ai::isRoomBuildDisabled(cp, (int) rt);
        };
        uint32_t tIdx = std::min<uint32_t>((uint32_t) tier, 2u);
        KA boostArch = KA::TempoAggressor;
        bool hasBoost = false;
        if (tIdx == 0u) {
            pool[n++] = KA::TempoAggressor;
            pool[n++] = KA::ShadowRaider;
            pool[n++] = KA::Trapmaster;
            pool[n++] = KA::SiegeBreaker;
            if (roomAvail(CRoom_typeId_WoodenBridge) || roomAvail(CRoom_typeId__StoneBridge)) {
                pool[n++] = KA::RiftTactician;
                if (tactics && tactics->passport.computed
                    && (tactics->passport.isIslandMap || tactics->passport.lavaWaterRatioPct >= 10)) {
                    boostArch = KA::RiftTactician;
                    hasBoost = true;
                }
            }
        } else if (tIdx == 1u) {
            pool[n++] = KA::BloodWarlord;
            pool[n++] = KA::DarkInquisitor;
            pool[n++] = KA::CrimsonAssassin;
            pool[n++] = KA::IronBastion;
            if (roomAvail(CRoom_typeId_Prison) && roomAvail(CRoom_typeId_TortureRoom)) {
                pool[n++] = KA::HeroCrusader;
                if (tactics) {
                    // v29.0 A11-15 + A12-11 + v31.0 Wave E11-4: Boost HeroCrusader STRICTLY on true Hero maps
                    // (StaticPoi::kHeroPocket in fairStaticMapBriefing OR >= 6 honestly seen living Good Heroes),
                    // preventing HeroCrusader from crowding out ordinary skirmish Mid-tier shuffles!
                    bool mapHasHeroes = (tactics->goodHeroesSeenCount >= 6u);
                    if (!mapHasHeroes && patch::smart_ai::fairStaticMapBriefing()) {
                        for (const auto &poi : tactics->briefingPois) {
                            if (poi.kind == PlayerTactics::StaticPoi::kHeroPocket) {
                                mapHasHeroes = true;
                                break;
                            }
                        }
                    }
                    if (mapHasHeroes) {
                        boostArch = KA::HeroCrusader;
                        hasBoost = true;
                    }
                }
            }
        } else {
            pool[n++] = KA::GoldenTycoon;
            pool[n++] = KA::PyroDespot;
            pool[n++] = KA::ArcaneOverlord;
            if (roomAvail(CRoom_typeId_CombatPit)) pool[n++] = KA::JuggernautTide;
            if (roomAvail(CRoom_typeId_Temple))    pool[n++] = KA::DarkTemplar;
            if (n < 4) pool[n++] = KA::JuggernautTide;  // Rich-exclusive fallback (never collides with Mid!)
        }
        if (n <= 0) return KA::TempoAggressor;

        // Deterministic map-wide Fisher-Yates shuffle (identical for all players in the same tier -> 0% dupes!)
        uint32_t rng = seedH ^ (tIdx * 0x9E3779B9u) ^ (matchShift * 0x85EBCA6Bu);
        auto nextRng = [&]() -> uint32_t {
            rng ^= rng << 13;
            rng ^= rng >> 17;
            rng ^= rng << 5;
            return rng;
        };
        for (int i = n - 1; i > 0; --i) {
            int j = (int) (nextRng() % (uint32_t) (i + 1));
            std::swap(pool[i], pool[j]);
        }
        // POST-shuffle map boost: if boosted archetype landed outside slots 0..3, swap into [0..min(4,n)-1]!
        if (hasBoost && n > 4) {
            int bIdx = -1;
            for (int i = 0; i < n; ++i) {
                if (pool[i] == boostArch) { bIdx = i; break; }
            }
            if (bIdx >= 4) {
                int dst = (int) (nextRng() % (uint32_t) std::min(4, n));
                std::swap(pool[bIdx], pool[dst]);
            }
        }
        return pool[slot % (uint32_t) n];
    }

    uint32_t generateFreshMatchEntropy() {
        static uint32_t s_matchCounter = 0;
        ++s_matchCounter;
        LARGE_INTEGER qpc{};
        QueryPerformanceCounter(&qpc);
        uint32_t osRand = 0u;
        try {
            std::random_device rd;
            osRand = rd() ^ (rd() << 16);
        } catch (...) {
            osRand = (uint32_t) GetTickCount() * 2246822519u;
        }
        uint32_t ent = osRand ^ (uint32_t) GetTickCount() ^ (uint32_t) qpc.LowPart
                       ^ (uint32_t) qpc.HighPart ^ ((uint32_t) GetCurrentProcessId() * 3266489917u)
                       ^ (s_matchCounter * 2654435761u);
        ent ^= (ent >> 16);
        ent *= 0x85EBCA6Bu;
        ent ^= (ent >> 13);
        ent *= 0xC2B2AE35u;
        ent ^= (ent >> 16);
        return ent ? ent : (0x9E3779B9u ^ s_matchCounter);
    }

    void clearRetreatNoneKey() {
        g_aiState.lastRetreatNone = RetreatNoneKey();
    }

    void flushPendingHumanRoom(uint32_t tick);
    void flushPendingHumanDig(uint32_t tick);

    void clearAllAiState(const std::wstring &newMapName) {
        flushAiLogs();
        uint32_t prevSpSeed = g_aiState.spLastMatchSeed;
        uint32_t prevSpShift = g_aiState.spLastMatchShift;
        int8_t prevSpArch = g_aiState.spLastSlot0Arch;
        g_aiState = AiState();
        g_aiState.spLastMatchSeed = prevSpSeed;
        g_aiState.spLastMatchShift = prevSpShift;
        g_aiState.spLastSlot0Arch = prevSpArch;
        g_aiState.tactics.reserve(16);
        g_aiState.mapName = newMapName;
        // v20.3/v21.5: In single-player Skirmish/Campaign, stock DK2 resets CWorld::gameSeed to a fixed
        // constant per map on every match start. Mix OS CSPRNG + high-res clock + match counter so EVERY
        // match start (Main Menu, Restart Level, new launch) rolls a fresh seed & archetype,
        // while keeping Multiplayer (playMode == 3) and Sandbox 100% deterministic.
        bool isMp = (dk2::MyResources_instance.gameCfg.useFe_playMode == 3);
        if (!isMp && !patch::ai_sandbox::enabled()) {
            g_aiState.matchEntropy = generateFreshMatchEntropy();
        } else {
            g_aiState.matchEntropy = 0u;
        }
        clearRetreatNoneKey();
    }

    uint32_t effectiveMatchSeed(const dk2::MyComputerPlayer *cp) {
        if (patch::ai_sandbox::enabled()) {
            int sbSeed = patch::ai_sandbox::seedOverride();
            if (sbSeed != 0) return (uint32_t) sbSeed;
        }
        // v29.0 A16-83: Capture CWorld::gameSeed once per match (reset in clearAllAiState) so all Keepers
        // in live Skirmish/MP share one deterministic match seed -> guaranteed 0% duplicate initialArch!
        if (!g_aiState.initialWorldSeedSet && cp && cp->world) {
            g_aiState.initialWorldSeed = cp->world->gameSeed;
            g_aiState.initialWorldSeedSet = true;
        }
        return g_aiState.initialWorldSeed ^ g_aiState.matchEntropy;
    }

    void syncMapState() {
        std::wstring currentMap;
        if (dk2::MyResources_instance.gameCfg.levelName) {
            currentMap = dk2::MyResources_instance.gameCfg.levelName;
        }
        dk2::CWorld *curWorld = dk2::g_pCWorld;
        uint32_t curTick = curWorld ? curWorld->getGameTick() : 0u;

        const char *resetReason = nullptr;
        if (currentMap != g_aiState.mapName) {
            resetReason = "map-changed";
        } else if (curWorld != nullptr && g_aiState.lastWorldPtr != nullptr
                   && curWorld != g_aiState.lastWorldPtr) {
            resetReason = "world-recreated";
        } else if (curWorld != nullptr && g_aiState.lastObservedWorldTick > 5u
                   && curTick + 5u < g_aiState.lastObservedWorldTick) {
            resetReason = "tick-rewound";
        }

        if (resetReason != nullptr) {
            if (g_aiState.humanTelemetry.pendingRoom) {
                flushPendingHumanRoom(g_aiState.humanTelemetry.pendingLastTick);
            }
            if (g_aiState.humanTelemetry.pendingDig) {
                flushPendingHumanDig(g_aiState.humanTelemetry.pendingDigLastTick);
            }
            if (!g_aiState.tuned.empty() || !g_aiState.tactics.empty()
                || g_aiState.humanTelemetry.snapshotLogged) {
                aiLog("[smart_ai] state reset (%s: %ls -> %ls, tick %u -> %u), dropping %d tuned players and %d tactical states",
                      resetReason, g_aiState.mapName.c_str(), currentMap.c_str(),
                      g_aiState.lastObservedWorldTick, curTick,
                      (int) g_aiState.tuned.size(), (int) g_aiState.tactics.size());
            }
            bool wasMatchStarted = g_aiState.matchStarted;
            clearAllAiState(currentMap);
            // v30.0 Wave E5-1 (BUG-S2-01): Preserve matchStarted across in-match Restart Level / MP Resync
            // (never fabricate matchStarted during pre-match FrontEnd -> map transition -> 0 double_p3_archetype!).
            if (wasMatchStarted && curWorld != nullptr && dk2::MyResources_instance.gameCfg.useFe_playMode != 0
                && !currentMap.empty() && currentMap != L"FrontEnd3DLevel") {
                g_aiState.matchStarted = true;
            }
            if (currentMap.empty() || currentMap == L"FrontEnd3DLevel") {
                endMatchLogFile();
            }
        }

        g_aiState.lastWorldPtr = curWorld;
        if (curWorld) {
            g_aiState.lastObservedWorldTick = curTick;
        }
    }

    PlayerTactics *findTactics(dk2::MyComputerPlayer *cp) {
        if (!cp) return nullptr;
        for (PlayerTactics &entry : g_aiState.tactics) {
            if (entry.cp == cp) return &entry;
        }
        return nullptr;
    }

    const char *keeperArchetypeName(PlayerTactics::KeeperArchetype a) {
        switch (a) {
        case PlayerTactics::KeeperArchetype::TempoAggressor:  return "TempoAggressor";
        case PlayerTactics::KeeperArchetype::DarkInquisitor:  return "DarkInquisitor";
        case PlayerTactics::KeeperArchetype::Trapmaster:      return "Trapmaster";
        case PlayerTactics::KeeperArchetype::ArcaneOverlord:  return "ArcaneOverlord";
        case PlayerTactics::KeeperArchetype::BloodWarlord:    return "BloodWarlord";
        case PlayerTactics::KeeperArchetype::ShadowRaider:    return "ShadowRaider";
        case PlayerTactics::KeeperArchetype::Deprecated_Unused6: return "Deprecated";
        case PlayerTactics::KeeperArchetype::IronBastion:     return "IronBastion";
        case PlayerTactics::KeeperArchetype::CrimsonAssassin: return "CrimsonAssassin";
        case PlayerTactics::KeeperArchetype::PyroDespot:      return "PyroDespot";
        case PlayerTactics::KeeperArchetype::GoldenTycoon:    return "GoldenTycoon";
        case PlayerTactics::KeeperArchetype::SiegeBreaker:    return "SiegeBreaker";
        case PlayerTactics::KeeperArchetype::JuggernautTide:  return "JuggernautTide";
        case PlayerTactics::KeeperArchetype::DarkTemplar:     return "DarkTemplar";
        case PlayerTactics::KeeperArchetype::HeroCrusader:    return "HeroCrusader";
        case PlayerTactics::KeeperArchetype::RiftTactician:   return "RiftTactician";
        }
        return "TempoAggressor";
    }

    PlayerTactics::KeeperArchetype rollArchetypeForPlayer(dk2::MyComputerPlayer *cp, uint32_t &outSeed) {
        uint32_t seed = effectiveMatchSeed(cp);
        uint32_t tag = (uint32_t) cp->cplayer->f0_tagId;
        uint32_t baseH = hashArchetypeSeed(seed);
        uint32_t pNum = (uint32_t) cp->cplayer->playerNumber;
        uint32_t pSlot = (pNum >= 3u && pNum <= 14u) ? (pNum - 3u) : (tag & 15u);

        uint32_t matchShift = 0u;
        uint32_t maskedH = baseH & 0xCFFFFFFFu;
        bool isMp = (dk2::MyResources_instance.gameCfg.useFe_playMode == 3);
        if (!isMp && !patch::ai_sandbox::enabled()) {
            if (seed != g_aiState.spLastMatchSeed) {
                PlayerTactics::KeeperArchetype s0 = pickBudgetTierArchetype(
                    cp, nullptr, PlayerTactics::EconomyTier::Mid, maskedH, 0u, 0u);
                g_aiState.spLastMatchShift = ((int8_t) s0 == g_aiState.spLastSlot0Arch) ? 1u : 0u;
                uint32_t shiftedSeed = maskedH | ((g_aiState.spLastMatchShift & 3u) << 28);
                g_aiState.spLastSlot0Arch = (int8_t) pickBudgetTierArchetype(
                    cp, nullptr, PlayerTactics::EconomyTier::Mid, shiftedSeed, 0u, g_aiState.spLastMatchShift);
                g_aiState.spLastMatchSeed = seed;
            }
            matchShift = g_aiState.spLastMatchShift;
        }
        // Encode unified hashed seed + matchShift (bit 28..29) so Phase 1 & Phase 2 produce identical Mid picks!
        outSeed = maskedH | ((matchShift & 3u) << 28);
        return pickBudgetTierArchetype(cp, nullptr, PlayerTactics::EconomyTier::Mid, outSeed, pSlot, matchShift);
    }

    const char *economyTierName(PlayerTactics::EconomyTier t) {
        switch (t) {
        case PlayerTactics::EconomyTier::Poor: return "Poor";
        case PlayerTactics::EconomyTier::Rich: return "Rich";
        case PlayerTactics::EconomyTier::Mid:
        default: return "Mid";
        }
    }

    const char *openingBranchName(PlayerTactics::OpeningBranch b) {
        switch (b) {
        case PlayerTactics::OpeningBranch::PitToLib: return "Pit->Lib";
        case PlayerTactics::OpeningBranch::LibToTrainWksp: return "Lib->Train/Wksp";
        case PlayerTactics::OpeningBranch::LibToPit:
        default: return "Lib->Pit";
        }
    }

    // v29.0 Stage 3 (Block B #1): Exact DKII.exe (0x004DC150 + 0x004DCE70) Portal species cap math!
    PortalSpeciesBudget computePortalSpeciesBudget(dk2::MyComputerPlayer *cp, const RoomInventory &inv) {
        PortalSpeciesBudget b{};
        if (!cp || !cp->cplayer || !cp->world) return b;
        b.portalCap = computeEffectivePortalCap(cp);
        b.ownedPortals = 0;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *r) {
            if (!r || r->destroyed || r->beingDeleted) return;
            if (r->typeId == CRoom_typeId_Entrance) {
                ++b.ownedPortals;
                return;
            }
            if (isRoomRequiring3x3Core((int) r->typeId) && (r->functional == 0 || r->size < 9u)) return;
            if (r->typeId == CRoom_typeId_CombatPit) {
                // Exact isCenterTile count (all 8 neighbors belong to this CombatPit): 3x3=1, 4x3=2, 4x4=4, 5x5=9!
                int centers = 0;
                dk2::Pos2ub loc = r->firstSlab;
                for (int st = 0; st < 64 && (loc.x || loc.y); ++st) {
                    if (!cp->world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                    dk2::MyMapElement *me = cp->world->v_getMapElem(loc.x, loc.y);
                    if (!me) break;
                    if ((me->_roomIdFFF & 0x0FFFu) == r->f0_tagId) {
                        bool isCtr = true;
                        for (int dy = -1; dy <= 1 && isCtr; ++dy) {
                            for (int dx = -1; dx <= 1; ++dx) {
                                if (dx == 0 && dy == 0) continue;
                                int nx = (int) loc.x + dx, ny = (int) loc.y + dy;
                                if (nx < 0 || ny < 0 || nx >= w || ny >= h) { isCtr = false; break; }
                                dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                                if (!nme || (nme->_roomIdFFF & 0x0FFFu) != r->f0_tagId) { isCtr = false; break; }
                            }
                        }
                        if (isCtr) ++centers;
                    }
                    dk2::Pos2ub nl = me->nextSlab;
                    if (nl.x == loc.x && nl.y == loc.y) break;
                    loc = nl;
                }
                b.blackKnightCap += std::max(1, centers);
            } else if (r->typeId == CRoom_typeId_Temple) {
                if (r->size >= 25u) b.darkAngelCap += 2;
            } else if (r->typeId == CRoom_typeId_Library) {
                b.warlockCap += effectiveRoomCapacity(r);
            } else if (r->typeId == CRoom_typeId_TortureRoom) {
                b.mistressCap += effectiveRoomCapacity(r);
            } else if (r->typeId == CRoom_typeId_Workshop) {
                b.bileTrollCap += effectiveRoomCapacity(r);
            } else if (r->typeId == CRoom_typeId_unk_7 || r->typeId == CRoom_typeId_GuardPost
                       || r->typeId == CRoom_typeId_Casino) {
                b.otherCap += effectiveRoomCapacity(r);
            }
        });
        if (b.ownedPortals < 1) b.ownedPortals = 1;
        // Count Bile Demons only if Hatchery >= 25 (5x5) + Workshop exists; otherwise Workshop attracts Trolls
        int effectiveBileTroll = (inv.hatchery.slabs >= 25 && inv.workshop.functionalRooms > 0)
                                 ? (b.bileTrollCap * 2) : b.bileTrollCap;
        b.speciesCapTotal = b.blackKnightCap + b.darkAngelCap + b.warlockCap + b.mistressCap
                            + effectiveBileTroll + b.otherCap;
        b.speciesDeficit = std::max(0, b.portalCap - b.speciesCapTotal);
        return b;
    }

    // v29.0 Stage 3 (Block B #1): Event-driven Phase 1 -> Phase 2 Budget-Tiered Archetype Specialization (0% dupes!)
    void evaluateTwoStageArchetypeSpecialization(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                                 const RoomInventory &inv, uint32_t tick) {
        if (!cp || !cp->cplayer || !cp->world || !tactics.archetypeInitialized) return;
        if (tactics.archetypePivoted) return;  // Do not overwrite late-game counter-pivot
        if (tick > 4600u && tactics.phase2Specialized) return;
        if (tactics.lastSpecEvalTick != 0u && tick >= tactics.lastSpecEvalTick
            && (tick - tactics.lastSpecEvalTick) < 60u) {
            return;
        }
        tactics.lastSpecEvalTick = tick;

        auto pickTierArchetype = [&](PlayerTactics::EconomyTier tier) {
            uint32_t seedH = tactics.archSeedSaved;
            uint32_t matchShift = (seedH >> 28) & 3u;
            return pickBudgetTierArchetype(cp, &tactics, tier, seedH, (uint32_t) tactics.archPlayerSlot, matchShift);
        };

        int ownedPortals = countRoomsOfType(cp, CRoom_typeId_Entrance);
        int totalWealth = cp->cplayer->money + (int) cp->cplayer->statictics.goldMined;
        bool knownGemRich = tactics.gemEconomyOnline || tactics.hasSafeGem;
        // v29.0 A11-15 + A16-102: Symmetric map-fair Poor/Mid/Rich thresholds! Under fairStaticMapBriefing(),
        // inspect map-wide briefingPois & briefingGoldVeins for BOTH Poor AND Rich (ownHalfGems>=1 or abundant mapGems),
        // restoring canonical ~25-30% Rich[5] variety (ArcaneOverlord/GoldenTycoon/PyroDespot/JuggernautTide/DarkTemplar)
        // after core4x4-first sped up CombatPit (724t) ahead of first Gem mine! Zero dupes (disjoint 5/5/5 pools).
        bool briefingPoorMap = false;
        bool briefingRichMap = false;
        if (patch::smart_ai::fairStaticMapBriefing() && (!tactics.briefingPois.empty() || !tactics.briefingGoldVeins.empty())) {
            int mapGems = 0, ownHalfGems = 0, mapPortals = 0;
            for (const auto &poi : tactics.briefingPois) {
                if (poi.kind == PlayerTactics::StaticPoi::kPortal) ++mapPortals;
            }
            for (const auto &v : tactics.briefingGoldVeins) {
                if (v.isGem) {
                    ++mapGems;
                    if (v.ownHalf) ++ownHalfGems;
                }
            }
            int pCnt = std::max(2, (int) tactics.passport.playerCount);
            if (mapGems == 0 && mapPortals <= pCnt) {
                briefingPoorMap = true;
            }
            // v29.0 A16-126: Balanced 3-tier calibration (~33% Rich / ~37% Mid / ~30% Poor instead of 58/29/13%!)
            if (ownHalfGems >= 2 || (mapGems >= pCnt + 2 && mapPortals >= pCnt)) {
                briefingRichMap = true;
            }
        }
        // v31.0 Wave E11-4: Calibrate Poor / Mid / Rich economy tiers (~28-33% Poor, ~35-42% Mid, ~28-33% Rich)
        // instead of Mid absorbing 68.6% of all slots (lifting Poor[5] & Rich[5] archetype representation cleanly).
        bool richSignals = (knownGemRich && totalWealth >= 24000)
                           || briefingRichMap
                           || (tactics.hasSafeGem && ownedPortals >= 2)
                           || totalWealth >= 56000;
        bool poorSignals = !richSignals && !knownGemRich && ownedPortals <= 1
                           && (briefingPoorMap
                               || tactics.passport.isIslandMap
                               || tactics.safeEcoDeficitMode
                               || totalWealth < 24500
                               || (tactics.safeEcoComputed && tactics.safeGoldRemaining < 65000 && cp->cplayer->money < 26000));
        PlayerTactics::EconomyTier evalTier = richSignals ? PlayerTactics::EconomyTier::Rich
                                                          : (poorSignals ? PlayerTactics::EconomyTier::Poor
                                                                         : PlayerTactics::EconomyTier::Mid);

        // Event-driven Phase 1 -> Phase 2 trigger: immediately once Library + CombatPit are online (>= t=600) or t >= 1400!
        if (!tactics.phase2Specialized) {
            bool triggerNow = (inv.library.functionalRooms > 0 && inv.combatPit.functionalRooms > 0 && tick >= 600u)
                              || tick >= 1400u;
            if (!triggerNow) return;
            tactics.phase2Specialized = true;
            tactics.economyTier = evalTier;
            PlayerTactics::KeeperArchetype prevArch = tactics.archetype;
            tactics.archetype = pickTierArchetype(evalTier);
            tactics.styleBias = styleBiasForArchetype(cp, tactics.archetype);
            tactics.styleBiasInit = true;
            // v29.0 A5-2 (#4): Re-initialize gambit on archetype specialization while still in Prep so EarlyTempoSpike works!
            if (tactics.archetype != prevArch && tactics.activeGambitPhase == PlayerTactics::GambitPhase::Prep) {
                tactics.gambitInitialized = false;
            }
            aiLog("[smart_ai] phase2-archetype: player=%d tick=%u opening=%s tier=%s -> archetype=%s style=%s (portals=%d gems=%d wealth=%d)",
                  (int) cp->cplayer->f0_tagId, tick, openingBranchName(tactics.openingBranch),
                  economyTierName(evalTier), keeperArchetypeName(tactics.archetype),
                  styleBiasName(tactics.styleBias),
                  ownedPortals, (int) knownGemRich, totalWealth);
            return;
        }

        // Strict-Fog 1-way upward tier upgrade (Poor -> Mid -> Rich, max once before t=4500, preserving pSlot -> 0% dupes!)
        if (!patch::smart_ai::fairStaticMapBriefing() && !tactics.strictFogTierUpgraded && tick <= 4500u
            && (tactics.gemEconomyOnline || ownedPortals >= 2)
            && (uint8_t) evalTier > (uint8_t) tactics.economyTier) {
            PlayerTactics::EconomyTier oldTier = tactics.economyTier;
            PlayerTactics::KeeperArchetype prevArchUp = tactics.archetype;
            tactics.economyTier = evalTier;
            tactics.strictFogTierUpgraded = true;
            tactics.archetype = pickTierArchetype(evalTier);
            tactics.styleBias = styleBiasForArchetype(cp, tactics.archetype);
            tactics.styleBiasInit = true;
            if (tactics.archetype != prevArchUp && tactics.activeGambitPhase == PlayerTactics::GambitPhase::Prep) {
                tactics.gambitInitialized = false;
            }
            aiLog("[smart_ai] strict-fog-tier-upgrade: player=%d tick=%u %s -> %s archetype=%s style=%s (portals=%d gems=%d)",
                  (int) cp->cplayer->f0_tagId, tick, economyTierName(oldTier), economyTierName(evalTier),
                  keeperArchetypeName(tactics.archetype), styleBiasName(tactics.styleBias),
                  ownedPortals, (int) tactics.gemEconomyOnline);
        }
    }

    PlayerTactics *findOrCreateTactics(dk2::MyComputerPlayer *cp) {
        if (!cp) return nullptr;
        PlayerTactics *existing = findTactics(cp);
        auto initTacticsArch = [&](PlayerTactics &t) {
            uint32_t seed = 0u;
            t.archetype = rollArchetypeForPlayer(cp, seed);
            uint32_t pNum = (uint32_t) cp->cplayer->playerNumber;
            uint32_t pSlot = (pNum >= 3u && pNum <= 14u) ? (pNum - 3u) : ((uint32_t) cp->cplayer->f0_tagId & 15u);
            t.archSeedSaved = seed;
            t.archPlayerSlot = (uint8_t) (pSlot & 15u);
            t.midgameGambit = 0u;
            // v31.0 Wave E11-2: Allow OpeningBranch::Pit->Lib STRICTLY on rich starts (startGold >= 13500) so
            // 4x4 CombatPit (12k) builds immediately without freezing Library; otherwise strictly Lib->Pit!
            int startGold = cp->cplayer->money;
            bool pitOk = (cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                          && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_CombatPit));
            bool pitRoll = (((seed >> 2) + pSlot) & 3u) == 0u;
            bool pitBranchGuarded = false;
            if (!pitOk) {
                t.openingBranch = PlayerTactics::OpeningBranch::LibToTrainWksp;
            } else if (pitRoll && startGold >= 13500) {
                t.openingBranch = PlayerTactics::OpeningBranch::PitToLib;
            } else {
                t.openingBranch = PlayerTactics::OpeningBranch::LibToPit;
                if (pitRoll && startGold < 13500) pitBranchGuarded = true;
            }
            t.styleBias = styleBiasForArchetype(cp, t.archetype);
            t.styleBiasInit = true;
            t.gambitInitialized = false;
            t.archetypeInitialized = true;
            aiLog("[smart_ai] keeper-archetype: player=%d opening=%s initialArch=%s style=%s startGold=%d (seed=%u slot=%u) [e11-opening]%s",
                  (int) cp->cplayer->f0_tagId, openingBranchName(t.openingBranch),
                  keeperArchetypeName(t.archetype), styleBiasName(t.styleBias),
                  startGold, seed, (unsigned) pSlot,
                  pitBranchGuarded ? " [e11-pit-branch-guard]" : "");
        };
        const wchar_t *curLvlName = dk2::MyResources_instance.gameCfg.levelName;
        bool realMatchMapReady = (g_aiState.matchStarted && cp->world != nullptr && g_aiState.lastWorldPtr == cp->world
                                  && dk2::MyResources_instance.gameCfg.useFe_playMode != 0
                                  && curLvlName != nullptr && curLvlName[0] != L'\0'
                                  && std::wcscmp(curLvlName, L"FrontEnd3DLevel") != 0);
        if (existing) {
            // v29.0 A15+-12 + A16-1: Defer initTacticsArch until real match map (never FrontEnd3DLevel!) & tick >= 3u!
            if (!existing->archetypeInitialized && realMatchMapReady && cp->cplayer && cp->world
                && cp->world->getGameTick() >= 3u) {
                initTacticsArch(*existing);
            }
            return existing;
        }
        PlayerTactics entry;
        entry.cp = cp;
        if (realMatchMapReady && cp->cplayer && cp->world && cp->world->getGameTick() >= 3u) {
            initTacticsArch(entry);
        }
        g_aiState.tactics.push_back(entry);
        return &g_aiState.tactics.back();
    }

    bool wasRecentlyEvacuated(PlayerTactics &tactics, uint16_t tag, uint32_t tick) {
        if (!tag) return false;
        for (const RecentEvacAttempt &attempt : tactics.evacAttempts) {
            if (!attempt.used || attempt.tag != tag) continue;
            if (tick < attempt.tick) continue;  // game tick was reset
            uint32_t cooldown = attempt.success ? 600u : 300u;
            if (tick - attempt.tick < cooldown) return true;
        }
        return false;
    }

    void *getSceneObjectSafe(uint16_t tag) {
        if (tag == 0 || tag >= 4096u || !dk2::sceneObjectsPresent[tag]) return nullptr;
        return dk2::sceneObjects[tag];
    }

    void rememberEvacAttempt(PlayerTactics &tactics, uint16_t tag, uint32_t tick, bool success) {
        if (!tag) return;
        constexpr uint32_t kCap = (uint32_t) (sizeof(tactics.evacAttempts) / sizeof(tactics.evacAttempts[0]));
        int targetIdx = -1;
        int oldestIdx = 0;
        uint32_t oldestTick = UINT32_MAX;
        for (uint32_t i = 0; i < kCap; ++i) {
            RecentEvacAttempt &attempt = tactics.evacAttempts[i];
            if (attempt.used && attempt.tag == tag) {
                attempt.tick = tick;
                attempt.success = success;
                return;
            }
            if (!attempt.used && targetIdx < 0) {
                targetIdx = (int) i;
            } else if (attempt.used && attempt.tick <= oldestTick) {
                oldestTick = attempt.tick;
                oldestIdx = (int) i;
            }
        }
        int dst = (targetIdx >= 0) ? targetIdx : oldestIdx;
        RecentEvacAttempt &slot = tactics.evacAttempts[dst];
        tactics.evacAttemptNext = (uint32_t) ((dst + 1) % (int) kCap);
        slot.tag = tag;
        slot.tick = tick;
        slot.success = success;
        slot.used = true;
    }

    /**
     * Returns the active grace record for a tag, or nullptr when there is no
     * record, it expired, or the game tick was reset (new game / map reload).
     * Expired and stale records are dropped in place.
     */
    WoundedRecovery *findWoundedRecovery(PlayerTactics &tactics, uint16_t tag, uint32_t tick) {
        if (!tag) return nullptr;
        for (WoundedRecovery &recovery : tactics.recoveries) {
            if (!recovery.used || recovery.tag != tag) continue;
            if (tick < recovery.startTick || tick >= recovery.endTick) {
                recovery.used = false;
                return nullptr;
            }
            return &recovery;
        }
        return nullptr;
    }

    void rememberWoundedRecovery(PlayerTactics &tactics, uint16_t tag, uint32_t tick,
                                 int graceTicks) {
        if (!tag || graceTicks <= 0) return;
        constexpr uint32_t kCap = (uint32_t) (sizeof(tactics.recoveries) / sizeof(tactics.recoveries[0]));
        int targetIdx = -1;
        int oldestIdx = 0;
        uint32_t oldestEnd = UINT32_MAX;
        for (uint32_t i = 0; i < kCap; ++i) {
            WoundedRecovery &recovery = tactics.recoveries[i];
            if (recovery.used && recovery.tag == tag) {
                recovery.startTick = tick;
                recovery.endTick = tick + (uint32_t) graceTicks;
                recovery.used = true;
                return;
            }
            bool expired = (!recovery.used || tick < recovery.startTick || tick >= recovery.endTick);
            if (expired && targetIdx < 0) {
                targetIdx = (int) i;
            } else if (!expired && recovery.endTick <= oldestEnd) {
                oldestEnd = recovery.endTick;
                oldestIdx = (int) i;
            }
        }
        int dst = (targetIdx >= 0) ? targetIdx : oldestIdx;
        WoundedRecovery &slot = tactics.recoveries[dst];
        tactics.recoveryNext = (uint32_t) ((dst + 1) % (int) kCap);
        slot.tag = tag;
        slot.startTick = tick;
        slot.endTick = tick + (uint32_t) graceTicks;
        slot.used = true;
    }

    bool shouldLogRecovery(PlayerTactics &tactics, uint16_t tag, uint32_t tick) {
        if (!tag) return false;
        for (const RecentRecoveryLog &entry : tactics.recoveryLogs) {
            if (!entry.used || entry.tag != tag) continue;
            if (tick < entry.tick) break;  // game tick was reset, allow one line
            if (tick - entry.tick < 300u) return false;
            break;
        }
        for (RecentRecoveryLog &entry : tactics.recoveryLogs) {
            if (!entry.used || entry.tag != tag) continue;
            entry.tick = tick;
            return true;
        }
        constexpr uint32_t kCap = (uint32_t) (sizeof(tactics.recoveryLogs) / sizeof(tactics.recoveryLogs[0]));
        RecentRecoveryLog &slot = tactics.recoveryLogs[tactics.recoveryLogNext % kCap];
        tactics.recoveryLogNext = (tactics.recoveryLogNext + 1u) % kCap;
        slot.tag = tag;
        slot.tick = tick;
        slot.used = true;
        return true;
    }

    bool wasRecentlyImpMoved(PlayerTactics &tactics, uint16_t tag, uint32_t tick, int cooldown) {
        if (!tag || cooldown <= 0) return false;
        for (const RecentImpMove &move : tactics.impMoves) {
            if (!move.used || move.tag != tag) continue;
            if (tick < move.tick) continue;  // game tick was reset
            if (tick - move.tick < (uint32_t) cooldown) return true;
        }
        return false;
    }

    void rememberImpMove(PlayerTactics &tactics, uint16_t tag, uint32_t tick, bool success, int cooldown) {
        if (!tag || cooldown <= 0) return;
        constexpr uint32_t kCap = (uint32_t) (sizeof(tactics.impMoves) / sizeof(tactics.impMoves[0]));
        int targetIdx = -1;
        int oldestIdx = 0;
        uint32_t oldestTick = UINT32_MAX;
        for (uint32_t i = 0; i < kCap; ++i) {
            RecentImpMove &move = tactics.impMoves[i];
            if (move.used && move.tag == tag) {
                move.tick = tick;
                move.success = success;
                return;
            }
            bool expired = (!move.used || tick < move.tick || (tick - move.tick) >= (uint32_t) cooldown);
            if (expired && targetIdx < 0) {
                targetIdx = (int) i;
            } else if (!expired && move.tick <= oldestTick) {
                oldestTick = move.tick;
                oldestIdx = (int) i;
            }
        }
        int dst = (targetIdx >= 0) ? targetIdx : oldestIdx;
        RecentImpMove &slot = tactics.impMoves[dst];
        tactics.impMoveNext = (uint32_t) ((dst + 1) % (int) kCap);
        slot.tag = tag;
        slot.tick = tick;
        slot.success = success;
        slot.used = true;
    }

    bool shouldLogImpEvacSkip(PlayerTactics &tactics, uint32_t tick) {
        if (!tactics.impEvacSkipLogged) {
            tactics.impEvacSkipLogged = true;
            tactics.lastImpEvacSkipLogTick = tick;
            return true;
        }
        if (tick < tactics.lastImpEvacSkipLogTick) {
            tactics.lastImpEvacSkipLogTick = tick;
            return true;
        }
        if (tick - tactics.lastImpEvacSkipLogTick >= 300u) {
            tactics.lastImpEvacSkipLogTick = tick;
            return true;
        }
        return false;
    }

    void rememberThreatScan(dk2::MyComputerPlayer *cp, uint16_t threatX, uint16_t threatY,
                            const patch::smart_ai::ThreatScanInfo &scan) {
        if (!cp) return;
        PlayerTactics *tactics = findOrCreateTactics(cp);
        if (!tactics) return;
        uint32_t tick = cp->world ? cp->world->getGameTick() : 0;
        tactics->lastThreatConsidered = scan.considered;
        tactics->lastThreatX = threatX;
        tactics->lastThreatY = threatY;
        tactics->lastThreatTick = tick;
        tactics->lastThreatUsed = true;
    }

    bool shouldLogRole(PlayerTactics &tactics, uint16_t tag, uint32_t tick) {
        if (!tag) return false;
        for (const RecentRoleLog &entry : tactics.roleLogs) {
            if (!entry.used || entry.tag != tag) continue;
            if (tick < entry.tick) continue;
            if (tick - entry.tick < 300u) return false;
        }
        for (RecentRoleLog &entry : tactics.roleLogs) {
            if (!entry.used || entry.tag != tag) continue;
            entry.tick = tick;
            return true;
        }
        constexpr uint32_t kCap = (uint32_t) (sizeof(tactics.roleLogs) / sizeof(tactics.roleLogs[0]));
        RecentRoleLog &slot = tactics.roleLogs[tactics.roleLogNext % kCap];
        tactics.roleLogNext = (tactics.roleLogNext + 1u) % kCap;
        slot.tag = tag;
        slot.tick = tick;
        slot.used = true;
        return true;
    }


    const char *recoveryRoomName(int roomType) {
        switch (roomType) {
        case kRoomLair: return "Lair";
        case kRoomHatchery: return "Hatchery";
        case kRoomTemple: return "Temple";
        default: return "room";
        }
    }

    const char *friendlyRoomName(int roomType) {
        switch (roomType) {
        case CRoom_typeId_unk_2: return "Lair";
        case CRoom_typeId_unk_7: return "Training";
        default: return CRoom_typeId_toString(roomType);
        }
    }

    bool isRecoveryRoomType(int roomType) {
        return roomType == kRoomLair || roomType == kRoomTemple;
    }

    int effectiveRoomCapacity(const dk2::CRoom *room) {
        if (!room) return 0;
        if (room->totalCapacity == 0xFFFFu) {
            return std::max(1, (int) room->size);
        }
        return (int) room->totalCapacity;
    }

    // v30.0 Wave E16c-1: Real CombatPit inner bowl capacity SSOT (4x4 -> inner=4 -> cap=6, 5x5 -> 11, 6x6 -> 12).
    // Prevents overfilling 4x4 bowl (which forced 95x rim drops & Mentor "Expand CombatPit!" spam!).
    int countCombatPitInteriorSlabs(dk2::CWorld *world, const dk2::CRoom *pit) {
        if (!world || !pit || pit->destroyed || pit->beingDeleted) return 0;
        int inner = 0;
        dk2::Pos2ub loc = pit->firstSlab;
        static const int kD4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (int steps = 0; steps < 256 && (loc.x || loc.y); ++steps) {
            if (!world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
            dk2::MyMapElement *elem = world->v_getMapElem((int) loc.x, (int) loc.y);
            if (!elem) break;
            dk2::Pos2ub nextLoc = elem->nextSlab;
            if ((elem->_roomIdFFF & 0x0FFFu) == pit->f0_tagId) {
                bool all4Inside = true;
                for (int d = 0; d < 4; ++d) {
                    int nx = (int) loc.x + kD4[d][0], ny = (int) loc.y + kD4[d][1];
                    if (!world->v_testCoordsInBounds_509090((uint32_t) nx, (uint32_t) ny)) {
                        all4Inside = false;
                        break;
                    }
                    dk2::MyMapElement *nme = world->v_getMapElem(nx, ny);
                    if (!nme || (nme->_roomIdFFF & 0x0FFFu) != pit->f0_tagId) {
                        all4Inside = false;
                        break;
                    }
                }
                if (all4Inside) ++inner;
            }
            if (nextLoc.x == loc.x && nextLoc.y == loc.y) break;
            loc = nextLoc;
        }
        return inner;
    }

    int effectiveCombatPitFighterCap(dk2::CWorld *world, const dk2::CRoom *pit) {
        if (!world || !pit || pit->destroyed || pit->beingDeleted) return 0;
        int inner = countCombatPitInteriorSlabs(world, pit);
        if (inner <= 0) return 0;
        int capLim = std::min(12, effectiveRoomCapacity(pit));
        if (capLim < 2) return 0;
        return std::clamp(inner + 2, 2, capLim);
    }

    bool roomHasFreeSpot(const dk2::CRoom *room) {
        if (!room) return false;
        if (room->beingDeleted || room->destroyed) return false;
        // v28.0 Phase F8 (#28): Reject broken 3x3-requiring rooms (functional == 0), while keeping
        // compact Lair/Treasury/Hatchery (< 9 slabs) valid even if functional == 0!
        if (isRoomRequiring3x3Core((int) room->typeId) && room->functional == 0) return false;
        // Only Temple/Casino use totalCapacity == 0 as "no explicit capacity limit".
        if (room->totalCapacity == 0) {
            return room->typeId == CRoom_typeId_Temple || room->typeId == CRoom_typeId_Casino;
        }
        // Prison uses 0xFFFF sentinel in DK2; bound against effective tile capacity.
        int cap = effectiveRoomCapacity(room);
        int used = (int) room->usedCreatureCapacity;
        if (room->typeId == kRoomLair || room->typeId == CRoom_typeId_Treasury) {
            used = std::max(used, std::max((int) room->usedCapacity, (int) room->usedObjectCapacity));
        } else if (room->typeId == CRoom_typeId_Graveyard) {
            used = std::max(used, std::max((int) room->usedCapacity, (int) room->usedDeadBodyCapacity));
        }
        return used < cap;
    }

    dk2::CRoom *findBestSafeOwnRoom(dk2::MyComputerPlayer *cp, int roomType, bool preferFreeSpot,
                                    bool allowFullFallback, const HotPoint *hotPoints, int hotCount,
                                    uint32_t tick, uint16_t excludeRoomTag) {
        if (!cp || !cp->cplayer || !cp->world) return nullptr;
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        dk2::CRoom *bestFree = nullptr;
        int bestFreeDistSq = INT32_MAX;
        dk2::CRoom *bestAny = nullptr;
        int bestAnyDistSq = INT32_MAX;
        bool need3x3 = isRoomRequiring3x3Core(roomType);
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *rm) {
            if (!rm || rm->destroyed || rm->beingDeleted) return;
            if ((int) rm->typeId != roomType) return;
            if (excludeRoomTag != 0u && rm->f0_tagId == excludeRoomTag) return;
            if (need3x3 && rm->functional == 0) return;
            if (hotPoints && !isRoomSafeForNonCombat(cp, rm, hotPoints, hotCount, tick)) return;
            int dSq = heart ? ((int) rm->centrePos.x - (int) heart->x) * ((int) rm->centrePos.x - (int) heart->x)
                              + ((int) rm->centrePos.y - (int) heart->y) * ((int) rm->centrePos.y - (int) heart->y)
                            : 0;
            bool hasFree = roomHasFreeSpot(rm);
            if (hasFree && roomType == CRoom_typeId_Library) {
                hasFree = roomHasFreeBookcaseSlot(cp->world, rm);
            }
            if (hasFree && dSq < bestFreeDistSq) {
                bestFreeDistSq = dSq;
                bestFree = rm;
            }
            if (dSq < bestAnyDistSq) {
                bestAnyDistSq = dSq;
                bestAny = rm;
            }
        });
        if (preferFreeSpot) {
            if (bestFree) return bestFree;
            return allowFullFallback ? bestAny : nullptr;
        }
        return bestAny ? bestAny : bestFree;
    }

    bool isRoomRequiring3x3Core(int roomType);
    bool creatureHasJob(const dk2::CCreature *creature, uint8_t jobId);
    int creaturePrayerMana(const dk2::CCreature *creature);
    bool isValidRoomTag(uint16_t tag);

    void invalidateTickCaches(dk2::MyComputerPlayer *cp) {
        if (!cp) return;
        PlayerTactics *t = findTactics(cp);
        if (!t) return;
        t->cachedRoomInvValid = false;
        t->cachedEcoStatsValid = false;
        t->cachedOpenGridValid = false;
        t->cachedHeartConnValid = false;
        t->cachedLibStatusValid = false;
        t->cachedResPitTick = 0xFFFFFFFFu;
        t->cachedReserveActiveTick = 0xFFFFFFFFu;
        for (int wi = 0; wi < 4; ++wi) t->localWalkCache[wi].valid = false;
        // v30.0 Wave E18-1: Do NOT invalidate walk fields on every unit drop! Map topology changes at dig/door
        // timescales (>= 20t), so TTL=20t/30t refreshes automatically without thrashing 4P TPS!
        t->blackboard.markDirty(true, true, false);
    }

    // v30.0 Wave E18-1: Unified flat uint8_t CachedWalkField builder (0 heap allocs after init, 0 static, 100% Fair!)
    const PlayerTactics::CachedWalkField *ensureCachedWalkField(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        PlayerTactics::CachedWalkField &field,
        const std::vector<uint8_t> &visGrid, int visW, int visH,
        int originX, int originY, int maxSteps, uint32_t ttlTicks, int maxOriginShift) {
        if (!cp || !cp->world || !cp->cplayer) return nullptr;
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (mapW <= 4 || mapH <= 4 || mapW > 256 || mapH > 256) return nullptr;
        if (originX < 1 || originY < 1 || originX >= mapW - 1 || originY >= mapH - 1) return nullptr;

        uint32_t tick = cp->world->getGameTick();
        if (field.isFresh(originX, originY, tick, maxOriginShift) && field.maxSteps >= maxSteps) {
            return &field;
        }

        const int clampedSteps = std::clamp(maxSteps, 1, 96);
        const int minX = std::max(1, originX - clampedSteps);
        const int minY = std::max(1, originY - clampedSteps);
        const int maxX = std::min(mapW - 2, originX + clampedSteps);
        const int maxY = std::min(mapH - 2, originY + clampedSteps);
        const int spanW = maxX - minX + 1;
        const int spanH = maxY - minY + 1;
        if (spanW <= 0 || spanH <= 0) return nullptr;

        const size_t nCells = (size_t) spanW * (size_t) spanH;
        field.dist.assign(nCells, PlayerTactics::CachedWalkField::kInf);
        field.originX = originX;
        field.originY = originY;
        field.minX = minX;
        field.minY = minY;
        field.spanW = spanW;
        field.spanH = spanH;
        field.maxSteps = clampedSteps;
        field.builtTick = tick;
        field.ttlTicks = std::max<uint32_t>(1u, ttlTicks);
        field.valid = true;

        const uint16_t myTag = cp->cplayer->f0_tagId;
        // Pre-collect blocking doors ONCE per walk-field build (own locked doors + strictly visible hostile doors!)
        int16_t doorX[64] = {};
        int16_t doorY[64] = {};
        int doorCnt = 0;
        int plGuardD = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList;
             pTag != 0 && pTag < 4096u && dk2::sceneObjectsPresent[pTag] && plGuardD < 32;
             ++plGuardD) {
            auto *pl = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!pl) break;
            uint16_t nextP = pl->nextIdx;
            bool isOwnPl = (pl->f0_tagId == myTag);
            bool isHostilePl = (!isOwnPl && cp->cplayer->fun_4BF390(pl->f0_tagId) != 0);
            if (isOwnPl || isHostilePl) {
                // FOW-OK: hostile doors are strictly gated by isGridCellVisible(visGrid, visW, visH, dx, dy) below!
                uint16_t dTag = (uint16_t) pl->ownedDoor_first;
                for (int dg = 0; dg < 64 && dTag > 0u && dTag < 4096u && doorCnt < 64; ++dg) {
                    auto *dr = (dk2::CDoor *) getSceneObjectSafe(dTag);
                    if (!dr) break;
                    uint16_t nextD = dr->fC_playerNodeY;
                    if (dr->blueprint == 0 && !dr->v_f28_hasNoHealth()) {
                        int dx = (int) (dr->f16_pos.x >> 12);
                        int dy = (int) (dr->f16_pos.y >> 12);
                        if (dx >= minX && dx <= maxX && dy >= minY && dy <= maxY) {
                            bool blocks = isOwnPl ? (dr->doorLock != 0)
                                                  : isGridCellVisible(visGrid, visW, visH, dx, dy);
                            if (blocks) {
                                doorX[doorCnt] = (int16_t) dx;
                                doorY[doorCnt] = (int16_t) dy;
                                ++doorCnt;
                            }
                        }
                    }
                    if (nextD == dTag) break;
                    dTag = nextD;
                }
            }
            if (nextP == pTag) break;
            pTag = nextP;
        }

        auto isDoorBlocked = [&](int x, int y) -> bool {
            for (int di = 0; di < doorCnt; ++di) {
                if ((int) doorX[di] == x && (int) doorY[di] == y) return true;
            }
            return false;
        };

        const bool allowExplored = (clampedSteps > 24);
        auto isPassable = [&](int x, int y) -> bool {
            if (x < minX || y < minY || x > maxX || y > maxY) return false;
            if (doorCnt > 0 && isDoorBlocked(x, y)) return false;
            dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
            if (!me) return false;
            uint32_t tIdx = me->arr6DA4A8_idx;
            // Fast O(1) wall/rock reject BEFORE visGrid & virtual terrain lookup!
            if (tIdx == kTerrainImpenetrableRock || tIdx == kTerrainGold
                || tIdx == kTerrainGems || tIdx == kTerrainReinforcedWall) {
                return false;
            }
            uint16_t own = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
            if (own != myTag && !isGridCellVisible(visGrid, visW, visH, x, y)
                && !(allowExplored && isTileExplored(tactics, x, y))) {
                return false;
            }
            if (me->sub_454110() && (me->_roomIdFFF & 0x0FFFu) == 0u) return false;
            dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(tIdx);
            if (isTerrainWalkableFloor(td)) return true;
            uint16_t rt = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
            if (rt != 0u && isValidRoomTag(rt)) {
                const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rt];
                if (br && !br->destroyed && !br->beingDeleted
                    && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                    return true;
                }
            }
            return false;
        };

        std::vector<int> &q = tactics.walkFieldQueueScratch;
        q.clear();
        if (q.capacity() < std::min<size_t>(nCells, 4096u)) {
            q.reserve(std::min<size_t>(nCells, 4096u));
        }

        constexpr int kD4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        if (isPassable(originX, originY)) {
            int lIdx = (originY - minY) * spanW + (originX - minX);
            field.dist[(size_t) lIdx] = 0u;
            q.push_back(lIdx);
        } else {
            for (int d = 0; d < 4; ++d) {
                int nx = originX + kD4[d][0];
                int ny = originY + kD4[d][1];
                if (isPassable(nx, ny)) {
                    int nIdx = (ny - minY) * spanW + (nx - minX);
                    if (field.dist[(size_t) nIdx] > 1u) {
                        field.dist[(size_t) nIdx] = 1u;
                        q.push_back(nIdx);
                    }
                }
            }
        }

        size_t head = 0;
        while (head < q.size()) {
            int curIdx = q[head++];
            uint8_t cd = field.dist[(size_t) curIdx];
            if ((int) cd >= clampedSteps) continue;
            int cx = minX + (curIdx % spanW);
            int cy = minY + (curIdx / spanW);
            uint8_t nd = (uint8_t) (cd + 1u);
            for (int d = 0; d < 4; ++d) {
                int nx = cx + kD4[d][0];
                int ny = cy + kD4[d][1];
                if (nx < minX || ny < minY || nx > maxX || ny > maxY) continue;
                int nIdx = (ny - minY) * spanW + (nx - minX);
                if (field.dist[(size_t) nIdx] <= nd) continue;
                if (!isPassable(nx, ny)) continue;
                field.dist[(size_t) nIdx] = nd;
                q.push_back(nIdx);
            }
        }
        return &field;
    }

    const PlayerTactics::CachedWalkField *ensureFightWalkField(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH, int fx, int fy) {
        return ensureCachedWalkField(cp, tactics, tactics.fightWalkField, visGrid, visW, visH, fx, fy, 14, 25u, 3);
    }

    const PlayerTactics::CachedWalkField *ensureThreatWalkField(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH, int tx, int ty) {
        return ensureCachedWalkField(cp, tactics, tactics.threatWalkField, visGrid, visW, visH, tx, ty, 14, 25u, 2);
    }

    const PlayerTactics::CachedWalkField *ensureCtaWalkField(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH, int gx, int gy) {
        return ensureCachedWalkField(cp, tactics, tactics.ctaWalkField, visGrid, visW, visH, gx, gy, 76, 35u, 4);
    }

    const PlayerTactics::CachedWalkField *ensureHeartWalkField(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH) {
        if (!cp || !cp->cplayer) return nullptr;
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart) return nullptr;
        return ensureCachedWalkField(cp, tactics, tactics.heartWalkField, visGrid, visW, visH,
                                     (int) heart->x, (int) heart->y, 14, 35u, 1);
    }

    const PlayerTactics::BeliefBlackboard &refreshBeliefBlackboard(dk2::MyComputerPlayer *cp,
                                                                   PlayerTactics &tactics) {
        PlayerTactics::BeliefBlackboard &bb = tactics.blackboard;
        if (!cp || !cp->cplayer || !cp->world) return bb;
        uint32_t tick = cp->world->getGameTick();
        if (bb.tick == tick && !bb.dirtyUnits && !bb.dirtyRooms && !bb.dirtyVis) {
            return bb;
        }

        bb.tick = tick;
        bb.dirtyUnits = false;
        bb.dirtyRooms = false;
        bb.dirtyVis = false;
        bb.livingCombatCount = 0;
        bb.ownCombatPower = 0;
        int lvlSum = 0;
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(c)) continue;
            ++bb.livingCombatCount;
            bb.ownCombatPower += std::max(50, defenceFor(c));
            lvlSum += std::max(1, (int) c->level);
        }
        bb.avgCombatLevelX10 = (bb.livingCombatCount > 0) ? ((lvlSum * 10) / bb.livingCombatCount) : 10;

        bb.visibleEnemyCount = 0;
        bb.visibleEnemyPower = 0;
        bb.nearestEnemyHeartDistSq = INT32_MAX;
        bb.nearestEnemyX = 0;
        bb.nearestEnemyY = 0;
        bb.visibleEnemySnapCount = 0;

        int visW = 0, visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        uint16_t myTag = cp->cplayer->f0_tagId;
        int pGuard = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && pGuard < 32; ++pGuard) {
            dk2::CPlayer *pl = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!pl) break;
            pTag = pl->nextIdx;
            if (pl->f0_tagId != myTag && pl->f0_tagId != dk2::g_neutralPlayerId
                && cp->cplayer->fun_4BF390(pl->f0_tagId) != 0) {
                for (dk2::CCreature *ec : safeOwnedCreatures(pl)) {
                    if (!ec || !ec->creatureData || ec->f3C_health <= 0) continue;
                    if ((ec->stateFlags & 0x00200001u) != 0 || isUnconsciousBody(ec)) continue;
                    if (isEnemyHiddenOrCaptive(ec)) continue;
                    int ex = (int) (ec->f16_pos.x >> 12);
                    int ey = (int) (ec->f16_pos.y >> 12);
                    if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) continue;
                    bool worker = isWorker(ec);
                    bool reaper = isCreatureHornedReaper(cp->world, ec);
                    int pwr = worker ? 15 : std::max(50, defenceFor(ec));
                    if (!worker) {
                        ++bb.visibleEnemyCount;
                        bb.visibleEnemyPower += pwr;
                        if (heart) {
                            int dx = ex - (int) heart->x;
                            int dy = ey - (int) heart->y;
                            int dSq = dx * dx + dy * dy;
                            if (dSq < bb.nearestEnemyHeartDistSq) {
                                bb.nearestEnemyHeartDistSq = dSq;
                                bb.nearestEnemyX = (uint16_t) ex;
                                bb.nearestEnemyY = (uint16_t) ey;
                            }
                        }
                    }
                    // Audit Fix (5): Combat fighters ALWAYS take priority over Imps in visibleEnemies[48]
                    // so 20 enemy Imps in a 4P brawl can NEVER evict enemy Dark Angels / Black Knights!
                    int writeIdx = -1;
                    if (bb.visibleEnemySnapCount < 48) {
                        writeIdx = bb.visibleEnemySnapCount++;
                    } else if (!worker) {
                        for (int ri = 0; ri < 48; ++ri) {
                            if ((bb.visibleEnemies[ri].flags & 1u) != 0) {
                                writeIdx = ri;
                                break;
                            }
                        }
                    }
                    if (writeIdx >= 0) {
                        PlayerTactics::VisibleEnemySnap &snap = bb.visibleEnemies[writeIdx];
                        snap.tag = ec->f0_tagId;
                        snap.ownerTag = pl->f0_tagId;
                        snap.x = (uint16_t) ex;
                        snap.y = (uint16_t) ey;
                        snap.level = (uint8_t) std::clamp((int) ec->level, 1, 10);
                        snap.hpPct = (uint8_t) std::clamp(creatureHealthPercent(ec), 0, 100);
                        snap.typeId = ec->typeId;
                        snap.flags = (uint8_t) ((worker ? 1u : 0u) | (reaper ? 2u : 0u));
                        snap.power = pwr;
                    }
                }
            }
        }
        return bb;
    }

    int computePaydayCushion(int totalWage, int ticksToPayday, int paydayProtectedBuffer,
                             int proactiveGoldBuffer, bool useProactive, bool minFloorMode) {
        int paydayWin = patch::smart_ai::paydayProtectWindowTicks();
        int wageFloor = 0;
        if (totalWage > 0) {
            if (ticksToPayday <= std::min(750, paydayWin)) {
                wageFloor = totalWage + 1500;
            } else if (ticksToPayday <= paydayWin) {
                wageFloor = (totalWage * 65) / 100 + 800;
            } else {
                wageFloor = (totalWage * 35) / 100 + 500;
            }
        }
        int cushion = 0;
        if (minFloorMode) {
            cushion = (ticksToPayday <= paydayWin)
                      ? std::max(paydayProtectedBuffer, wageFloor)
                      : std::min(paydayProtectedBuffer, wageFloor);
        } else {
            int activePayBuf = (ticksToPayday <= paydayWin)
                               ? paydayProtectedBuffer
                               : std::min(paydayProtectedBuffer, wageFloor);
            cushion = std::max(activePayBuf, wageFloor);
        }
        if (useProactive && ticksToPayday <= paydayWin) {
            cushion = std::max(cushion, proactiveGoldBuffer);
        }
        return cushion;
    }

    void addRoomToGroup(RoomGroupInfo &group, const dk2::CRoom *room) {
        if (!room) return;
        ++group.rooms;
        int used = (int) room->usedCreatureCapacity;
        // v18.5: In DK2, Lair beds & Treasury gold stacks are tracked in usedCapacity/usedObjectCapacity
        // (while usedCreatureCapacity stays 0 for Lairs); Graveyard tracks corpses in usedDeadBodyCapacity.
        if (room->typeId == kRoomLair || room->typeId == kRoomTreasury) {
            used = std::max({used, (int) room->usedCapacity, (int) room->usedObjectCapacity});
        } else if (room->typeId == kRoomGraveyard) {
            used = std::max({used, (int) room->usedCapacity, (int) room->usedDeadBodyCapacity});
        }
        group.used += used;
        group.capacity += effectiveRoomCapacity(room);
        group.slabs += (int) room->size;
        // v29.0 Stage 1 (#43.1): Differentiated functionalRooms — 3x3-core rooms strictly require
        // functional != 0 && size >= 9, while flexible rooms (Treasury/Lair/Hatchery/Prison) preserve
        // small starting rooms (Treasury >= 1, Lair/Hatchery/Prison >= 4 or totalCapacity > 0).
        if (isRoomRequiring3x3Core((int) room->typeId)) {
            if (room->functional != 0 && room->size >= 9) {
                ++group.functionalRooms;
            } else {
                ++group.crookedRooms;
            }
        } else if (room->typeId == kRoomTreasury) {
            if (room->size >= 1) ++group.functionalRooms;
        } else if (room->typeId == kRoomLair || room->typeId == CRoom_typeId_Hatchery || room->typeId == kRoomPrison) {
            if (room->size >= 4 || room->totalCapacity > 0) ++group.functionalRooms;
        } else if (room->size > 0) {
            ++group.functionalRooms;
        }
    }

    int countHomeHatcherySlabs(dk2::MyComputerPlayer *cp, int maxHeartDist) {
        if (!cp || !cp->cplayer || !cp->world) return 0;
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        int slabs = 0;
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *r) {
            if (!r || r->destroyed || r->beingDeleted || r->typeId != CRoom_typeId_Hatchery) return;
            if (!heart) {
                slabs += (int) r->size;
                return;
            }
            int d = std::max(std::abs((int) r->centrePos.x - (int) heart->x),
                             std::abs((int) r->centrePos.y - (int) heart->y));
            if (d <= maxHeartDist) {
                slabs += (int) r->size;
            }
        });
        return slabs;
    }

    int countRoomsOfType(dk2::MyComputerPlayer *cp, int roomType) {
        if (!cp || !cp->cplayer) return 0;
        int cnt = 0;
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *r) {
            if (!r || r->destroyed || r->beingDeleted) return;
            if ((int) r->typeId == roomType) ++cnt;
        });
        return cnt;
    }

    int buildRoomReservationTable(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, RoomReservation outRects[16]) {
        int count = 0;
        if (!cp || !cp->cplayer || !cp->world) return 0;
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        auto addRect = [&](int x0, int y0, int rw, int rh, uint16_t ownerTag, uint8_t rt, bool isExp) {
            if (count >= 16 || rw <= 0 || rh <= 0) return;
            int cx0 = std::max(1, x0);
            int cy0 = std::max(1, y0);
            int cx1 = std::min(w - 1, x0 + rw);
            int cy1 = std::min(h - 1, y0 + rh);
            if (cx1 <= cx0 || cy1 <= cy0) return;
            outRects[count++] = {(int16_t) cx0, (int16_t) cy0, (int8_t) (cx1 - cx0), (int8_t) (cy1 - cy0),
                                 ownerTag, rt, isExp};
        };

        // 1) Active parallel-room-build footprint (highest priority, non-expansion)
        if (tactics.parallelRoomType != 0u && tactics.parallelRoomSide >= 3u
            && tactics.parallelRoomX0 > 0u && tactics.parallelRoomY0 > 0u) {
            addRect((int) tactics.parallelRoomX0, (int) tactics.parallelRoomY0,
                    (int) tactics.parallelRoomSide, (int) tactics.parallelRoomSide,
                    0u, tactics.parallelRoomType, false);
        }

        // 2) Active vanilla Task 1/2/3 digRoomAtX/Y footprint
        int curTask = getTask(cp);
        int curRt = (int) (cp->currentRoomToBuild & 0x7Fu);
        if ((curTask == 1 || curTask == 2 || curTask == 3) && curRt > 0 && curRt < 32
            && cp->digRoomAtX > 0 && cp->digRoomAtY > 0) {
            int ddx = (cp->digDX < 0) ? -1 : 1;
            int ddy = (cp->digDY < 0) ? -1 : 1;
            int mx = std::clamp((int) std::abs((int) cp->maxX), 3, 6);
            int my = std::clamp((int) std::abs((int) cp->maxY), 3, 6);
            int x1 = (int) cp->digRoomAtX + ddx * (mx - 1);
            int y1 = (int) cp->digRoomAtY + ddy * (my - 1);
            int minRx = std::min((int) cp->digRoomAtX, x1);
            int minRy = std::min((int) cp->digRoomAtY, y1);
            addRect(minRx, minRy, std::abs(x1 - (int) cp->digRoomAtX) + 1,
                    std::abs(y1 - (int) cp->digRoomAtY) + 1, 0u, (uint8_t) curRt, false);
        }

        // 3) Unfinished crooked (func == 0) 3x3-core rooms: reserve their minimal 3x3 core bounding box
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *rm) {
            if (count >= 14 || !rm || rm->destroyed || rm->beingDeleted) return;
            if (!isRoomRequiring3x3Core((int) rm->typeId)) return;
            if (rm->functional != 0 && rm->size >= 9) return;
            int minX = 9999, minY = 9999, maxX = -1, maxY = -1;
            dk2::Pos2ub loc = rm->firstSlab;
            for (int st = 0; st < 64 && (loc.x || loc.y); ++st) {
                if (!cp->world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                dk2::MyMapElement *me = cp->world->v_getMapElem(loc.x, loc.y);
                if (!me) break;
                minX = std::min(minX, (int) loc.x);
                minY = std::min(minY, (int) loc.y);
                maxX = std::max(maxX, (int) loc.x);
                maxY = std::max(maxY, (int) loc.y);
                dk2::Pos2ub nextLoc = me->nextSlab;
                if (nextLoc.x == loc.x && nextLoc.y == loc.y) break;
                loc = nextLoc;
            }
            if (maxX >= minX && maxY >= minY) {
                int rw = std::max(3, maxX - minX + 1);
                int rh = std::max(3, maxY - minY + 1);
                addRect(minX, minY, std::min(5, rw), std::min(5, rh), rm->f0_tagId, rm->typeId, false);
            }
        });

        // 4) Up to 4 live directional expansion reserves (lazily refreshed by room-geometry-fix, 900t TTL!)
        uint32_t resvTick = cp->world ? cp->world->getGameTick() : 0u;
        for (int s = 0; s < 4 && count < 16; ++s) {
            ExpansionReserveSlot &slot = tactics.expansionReserves[s];
            if (slot.roomTag == 0u || slot.w < 3 || slot.h < 3) continue;
            bool slotExpired = (slot.updatedTick > 0u && resvTick >= slot.updatedTick
                                && (resvTick - slot.updatedTick) > 900u);
            if (slotExpired || !isValidRoomTag(slot.roomTag)) {
                slot = ExpansionReserveSlot();
                continue;
            }
            dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[slot.roomTag];
            if (!rm || rm->destroyed || rm->beingDeleted || rm->playerId != cp->cplayer->f0_tagId
                || rm->typeId != slot.roomType || (int) rm->size >= (int) slot.w * (int) slot.h) {
                slot = ExpansionReserveSlot();
                continue;
            }
            addRect(slot.x0, slot.y0, slot.w, slot.h, slot.roomTag, slot.roomType, true);
        }

        // 5) Active elite-attract pattern bounding box (if any pending)
        if (tactics.activeElitePattern != 0u && tactics.eliteTileCount > 0u && count < 16) {
            int eMinX = 9999, eMinY = 9999, eMaxX = -1, eMaxY = -1;
            int eCnt = std::min<int>((int) tactics.eliteTileCount, 24);
            for (int ei = 0; ei < eCnt; ++ei) {
                if (tactics.eliteCornerX[ei] > 0u && tactics.eliteCornerY[ei] > 0u) {
                    eMinX = std::min(eMinX, (int) tactics.eliteCornerX[ei]);
                    eMinY = std::min(eMinY, (int) tactics.eliteCornerY[ei]);
                    eMaxX = std::max(eMaxX, (int) tactics.eliteCornerX[ei]);
                    eMaxY = std::max(eMaxY, (int) tactics.eliteCornerY[ei]);
                }
            }
            if (eMaxX >= eMinX && eMaxY >= eMinY) {
                addRect(eMinX, eMinY, eMaxX - eMinX + 1, eMaxY - eMinY + 1,
                        tactics.eliteBaseRoomTag, tactics.eliteBaseRoomType, false);
            }
        }

        // 5b) Active room-pocket-carve / starter-revision footprint reserve (450t TTL, auto-clears once room built!)
        if (tactics.pocketReserve.roomType != 0u && tactics.pocketReserve.w >= 3u
            && tactics.pocketReserve.h >= 3u && count < 16) {
            bool expired = (resvTick >= tactics.pocketReserve.expireTick);
            bool alreadyBuilt = false;
            if (!expired) {
                forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *pr) {
                    if (alreadyBuilt || !pr || pr->destroyed || pr->beingDeleted) return;
                    if (pr->typeId == tactics.pocketReserve.roomType
                        && (!isRoomRequiring3x3Core((int) pr->typeId) || (pr->functional != 0 && pr->size >= 9u))) {
                        alreadyBuilt = true;
                    }
                });
            }
            if (expired || alreadyBuilt) {
                tactics.pocketReserve = PlayerTactics::PocketReserve{};
            } else {
                addRect((int) tactics.pocketReserve.x0, (int) tactics.pocketReserve.y0,
                        (int) tactics.pocketReserve.w, (int) tactics.pocketReserve.h,
                        0u, tactics.pocketReserve.roomType, false);
            }
        }
        return count;
    }

    void collectPlayerRoomInventory(dk2::CWorld *world, dk2::CPlayer *player, RoomInventory &inventory) {
        inventory = RoomInventory();
        if (!world || !player) return;

        uint32_t tick = world->getGameTick();
        PlayerTactics *tactics = (player->computerPlayerOn != 0 && player->pComputerPlayer)
                                 ? findTactics(player->pComputerPlayer)
                                 : nullptr;
        if (tactics && tactics->cachedRoomInvValid && tactics->cachedRoomInvTick == tick) {
            inventory = tactics->cachedRoomInv;
            return;
        }

        // Direct player->roomList traversal (~10 rooms) instead of scanning 672 global CRoom_arr_p slots.
        uint16_t myTag = player->f0_tagId;
        uint16_t rTag = player->roomList;
        for (int guard = 0; guard < 256 && isValidRoomTag(rTag); ++guard) {
            const dk2::CRoom *room = (const dk2::CRoom *) dk2::sceneObjects[rTag];
            if (!room) break;
            uint16_t nextTag = room->playerRoomListNodeY;
            if (room->f0_tagId != 0 && room->typeId != 0 && room->playerId == myTag
                && !room->destroyed && !room->beingDeleted) {
                ++inventory.totalRooms;
                inventory.totalSlabs += (int) room->size;
                if (isRoomRequiring3x3Core((int) room->typeId)) {
                    if (room->functional != 0 && room->size >= 9) {
                        ++inventory.functional3x3Rooms;
                    } else {
                        ++inventory.crooked3x3Rooms;
                    }
                }
                switch ((int) room->typeId) {
                case kRoomTreasury:    addRoomToGroup(inventory.treasury, room); break;
                case kRoomTraining:    addRoomToGroup(inventory.training, room); break;
                case kRoomCombatPit:   addRoomToGroup(inventory.combatPit, room); break;
                case kRoomLair:        addRoomToGroup(inventory.lair, room); break;
                case kRoomLibrary:     addRoomToGroup(inventory.library, room); break;
                case kRoomWorkshop:    addRoomToGroup(inventory.workshop, room); break;
                case kRoomPrison:      addRoomToGroup(inventory.prison, room); break;
                case kRoomTorture:     addRoomToGroup(inventory.torture, room); break;
                case kRoomGraveyard:   addRoomToGroup(inventory.graveyard, room); break;
                case kRoomTemple:      addRoomToGroup(inventory.temple, room); break;
                case kRoomHatchery:    addRoomToGroup(inventory.hatchery, room); break;
                case CRoom_typeId__StoneBridge: ++inventory.stoneBridges; break;
                default: break;
                }
            }
            if (nextTag == rTag) break;
            rTag = nextTag;
        }

        if (tactics) {
            tactics->cachedRoomInv = inventory;
            tactics->cachedRoomInvTick = tick;
            tactics->cachedRoomInvValid = true;
        }
    }

    /**
     * Counts the key rooms owned by the computer player.
     */
    void collectRoomInventory(dk2::MyComputerPlayer *cp, RoomInventory &inventory) {
        if (!cp) {
            inventory = RoomInventory();
            return;
        }
        collectPlayerRoomInventory(cp->world, cp->cplayer, inventory);
    }

    /**
     * Returns true when an owned creature is engaged in real enemy combat rather than
     * friendly CombatPit sparring or an internal squabble against our own creature.
     */
    bool isRealCombatFighter(const dk2::CPlayer *owner, dk2::CCreature *creature) {
        if (!owner || !creature || creature->f3C_health <= 0 || !creature->creatureData) return false;
        bool fightingState = (creature->isInBattleFlag != 0);
        if (!fightingState) return false;

        bool hasEnemyTarget = false;
        uint16_t targetTag = creature->fight.attacking;
        if (targetTag != 0) {
            const dk2::CThing *tThing = (const dk2::CThing *) getSceneObjectSafe(targetTag);
            if (tThing && tThing->fE_type == 0) {
                const dk2::CCreature *target = (const dk2::CCreature *) tThing;
                if (target->f26_pPlayer_owner) {
                    if (target->f26_pPlayer_owner == owner) return false;
                    hasEnemyTarget = true;
                }
            }
        }
        dk2::MyComputerPlayer *cpOwn = (owner->computerPlayerOn != 0) ? owner->pComputerPlayer : nullptr;
        bool onOwnPit = patch::smart_ai::isCreatureInCombatPit(creature)
                        || (cpOwn && cpOwn->world
                            && isCreatureOnOwnCombatPitTile(cpOwn->world, owner->f0_tagId, creature));
        if (onOwnPit) {
            if (hasEnemyTarget) return true;
            // v30.0 Wave E7-5 (P0 ASLEEP-IN-SIEGE Guard + O(1) TPS fast-path): NEVER hide a real enemy invasion
            // inside our CombatPit when fight.attacking == 0 — gate the visGrid enemy scan on O(1) anyBaseThreat
            // (siegeAlarm / heartInDanger / respondToAttack[0..2]) so peaceful 4P sparring pays 0 CPU overhead!
            if (cpOwn) {
                PlayerTactics *tPit = findTactics(cpOwn);
                if (tPit) {
                    bool anyBaseThreat = tPit->siegeAlarmActive || tPit->situation.heartInDanger
                                         || cpOwn->respondToAttack[0]._threatLevel > 0
                                         || cpOwn->respondToAttack[1]._threatLevel > 0
                                         || cpOwn->respondToAttack[2]._threatLevel > 0;
                    if (anyBaseThreat) {
                        int vwP = 0, vhP = 0;
                        const std::vector<uint8_t> &visP = getFairVisibilityGrid(cpOwn, *tPit, 3, 5, vwP, vhP);
                        int cxP = (int) (creature->f16_pos.x >> 12);
                        int cyP = (int) (creature->f16_pos.y >> 12);
                        if (vwP > 0 && vhP > 0 && countFairEnemyCombatNearTile(cpOwn, visP, vwP, vhP, cxP, cyP, 6) > 0) {
                            return true;
                        }
                    }
                }
            }
            return false;
        }
        // v20.1: An angry own creature vandalizing our rooms with no enemy target is NOT enemy combat
        // (prevents locking CreateGold/Arena out in a gold=0 anger-rebellion death spiral!).
        if (creature->cstate.anger.state >= 2 && !hasEnemyTarget) {
            return false;
        }
        return true;
    }

    int countLibraryBookcaseTiles(dk2::CWorld *world, dk2::CPlayer *player) {
        if (!world || !player) return 0;
        int interiorTiles = 0;
        uint16_t myTag = player->f0_tagId;
        uint16_t rTag = player->roomList;
        for (int guard = 0; guard < 256 && isValidRoomTag(rTag); ++guard) {
            const dk2::CRoom *room = (const dk2::CRoom *) dk2::sceneObjects[rTag];
            if (!room) break;
            uint16_t nextTag = room->playerRoomListNodeY;
            if (!room->destroyed && !room->beingDeleted
                && room->typeId == CRoom_typeId_Library && room->playerId == myTag) {
                dk2::Pos2ub loc = room->firstSlab;
                for (int steps = 0; steps < 256 && (loc.x || loc.y); ++steps) {
                    if (!world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                    dk2::MyMapElement *me = world->v_getMapElem((int) loc.x, (int) loc.y);
                    if (!me) break;
                    if ((me->_roomIdFFF & 0x0FFFu) == room->f0_tagId && me->sub_454110() != 0) {
                        ++interiorTiles;
                    }
                    if (me->nextSlab.x == loc.x && me->nextSlab.y == loc.y) break;
                    loc = me->nextSlab;
                }
            }
            if (nextTag == rTag) break;
            rTag = nextTag;
        }
        return interiorTiles;
    }

    // v26.0 Wave 4C (#23): Exact binary-verified Library physical bookcase slot check (DKII-DX.exe
    // 0x004E0EC0..0x004E10D8: each sub_454110() interior slab holds up to 2 CObject books with
    // typeId == 4 || (typeObj->flags & 0x04) != 0 belonging to room->f0_tagId). Immune to lost/rebuilt
    // Libraries because it inspects live physical shelves rather than monotonic numberOfThingsResearched!
    bool roomHasFreeBookcaseSlot(dk2::CWorld *world, const dk2::CRoom *r) {
        if (!world || !r || r->destroyed || r->beingDeleted || r->typeId != kRoomLibrary) return false;
        dk2::Pos2ub loc = r->firstSlab;
        for (int s = 0; s < 256 && (loc.x || loc.y); ++s) {
            if (!world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
            dk2::MyMapElement *elem = world->v_getMapElem((int) loc.x, (int) loc.y);
            if (!elem) break;
            if ((elem->_roomIdFFF & 0x0FFFu) == r->f0_tagId && elem->sub_454110() != 0) {
                int booksOnTile = 0;
                uint16_t objTag = elem->sceneObjIdx;
                for (int os = 0; os < 64 && objTag > 0u && objTag < 4096u
                                 && dk2::sceneObjectsPresent[objTag]; ++os) {
                    const dk2::CThing *th = (const dk2::CThing *) dk2::sceneObjects[objTag];
                    if (!th) break;
                    if (th->fE_type == 2) {
                        const dk2::CObject *obj = (const dk2::CObject *) th;
                        if ((obj->typeId == 4u || (obj->typeObj && (obj->typeObj->flags & 0x04) != 0))
                            && obj->roomId == r->f0_tagId) {
                            ++booksOnTile;
                        }
                    }
                    if (th->f8_mapWhoNodeY == objTag) break;
                    objTag = th->f8_mapWhoNodeY;
                }
                if (booksOnTile < 2) return true;
            }
            if (elem->nextSlab.x == loc.x && elem->nextSlab.y == loc.y) break;
            loc = elem->nextSlab;
        }
        return false;
    }

    bool hasFreeLibraryBookcaseSlot(dk2::CWorld *world, dk2::CPlayer *player) {
        if (!world || !player) return false;
        uint16_t myTag = player->f0_tagId;
        uint16_t rTag = player->roomList;
        for (int rg = 0; rg < 256 && isValidRoomTag(rTag); ++rg) {
            const dk2::CRoom *r = (const dk2::CRoom *) dk2::sceneObjects[rTag];
            if (!r) break;
            uint16_t nextR = r->playerRoomListNodeY;
            if (!r->destroyed && !r->beingDeleted && r->playerId == myTag && r->typeId == kRoomLibrary) {
                if (roomHasFreeBookcaseSlot(world, r)) return true;
            }
            if (nextR == rTag) break;
            rTag = nextR;
        }
        return false;
    }

    // v26.0 Wave 4H-A (#60): Per-tick cached bookcase slot lookup (reuses cachedLibStatusValid,
    // invalidated cleanly in invalidateTickCaches() — eliminates 6 uncached Library->Slabs->Objects walks!).
    bool hasFreeLibraryBookcaseSlotCached(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->world || !cp->cplayer) return false;
        PlayerTactics *tactics = findTactics(cp);
        uint32_t tick = cp->world->getGameTick();
        if (tactics && tactics->cachedLibStatusValid && tactics->cachedLibStatusTick == tick) {
            return tactics->cachedHasFreeBookSlot;
        }
        int pendingRes = countPendingResearch(cp->world, cp->cplayer);
        bool hasSlot = hasFreeLibraryBookcaseSlot(cp->world, cp->cplayer);
        if (tactics) {
            tactics->cachedPendingResearch = pendingRes;
            tactics->cachedHasFreeBookSlot = hasSlot;
            tactics->cachedLibStatusTick = tick;
            tactics->cachedLibStatusValid = true;
        }
        return hasSlot;
    }

    // v29.0 Block A6-0: Strictly count living hostile KEEPERS (excludes g_goodPlayerId & g_neutralPlayerId!)
    // so 2P maps with Good Heroes (HeroCove, FaerieGrotto, GoldVault) NEVER misfire 3P/4P FFA rules!
    int countLivingHostileKeepers(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->cplayer || !cp->world) return 0;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int cnt = 0;
        int guard = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && guard < 32; ++guard) {
            auto *op = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!op) break;
            pTag = op->nextIdx;
            if (op->f0_tagId == myTag || op->f0_tagId == dk2::g_neutralPlayerId
                || op->f0_tagId == dk2::g_goodPlayerId) {
                continue;
            }
            if (op->status == 0 && cp->cplayer->fun_4BF390(op->f0_tagId) != 0) {
                ++cnt;
            }
        }
        return cnt;
    }

    // v31.0 Wave E13-1 (Module 1 — SSOT Mode Split: FFA vs 2v2 vs 2P):
    // Strictly count living ALLIED Keepers via the same fun_4BF390 == 0 check (excluding myTag/neutral/good)
    // so 4P 2v2 teams NEVER misfire FFA-only brakes (ffaStartFloor, ffa-mana-floor, Anti-Sandwich, FFA Horny)!
    int countLivingAlliedKeepers(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->cplayer || !cp->world) return 0;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int cnt = 0;
        int guard = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && guard < 32; ++guard) {
            auto *op = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!op) break;
            pTag = op->nextIdx;
            if (op->f0_tagId == myTag || op->f0_tagId == dk2::g_neutralPlayerId
                || op->f0_tagId == dk2::g_goodPlayerId) {
                continue;
            }
            if (op->status == 0 && cp->cplayer->fun_4BF390(op->f0_tagId) == 0) {
                ++cnt;
            }
        }
        return cnt;
    }

    bool isMultiKeeperFfa(dk2::MyComputerPlayer *cp) {
        return countLivingHostileKeepers(cp) >= 2 && countLivingAlliedKeepers(cp) == 0;
    }

    bool isTeamKeeperMode(dk2::MyComputerPlayer *cp) {
        return countLivingAlliedKeepers(cp) >= 1;
    }

    // v31.0 Wave E13-4 (Module 4 — Dead-Keeper Spoils): Returns fallen enemyMemory slot index (0..15)
    // if a previously seen Keeper died within the last 2400t (lastElimObservedTick is set strictly when
    // oldMem.seen == true on public op->status != 0, while seen/hasDiscoveredHeart are cleared for CTA safety!)
    // and (x,y) lies within r <= 28 of their known base!
    int findFallenSpoilsSlotNear(const PlayerTactics &tactics, int x, int y, uint32_t tick) {
        for (int fi = 0; fi < 16; ++fi) {
            const auto &fm = tactics.enemyMemory[fi];
            if (fm.lastElimObservedTick == 0u || tick < fm.lastElimObservedTick) continue;
            if ((tick - fm.lastElimObservedTick) > 2400u) continue;
            int fx = (int) fm.discoveredHeartX;
            int fy = (int) fm.discoveredHeartY;
            if (fx <= 0 && fy <= 0) continue;
            if (std::max(std::abs(x - fx), std::abs(y - fy)) <= 28) {
                return fi;
            }
        }
        return -1;
    }

    // v31.0 Wave E12-1: Pure non-Hero TortureRoom defer SSOT (no kHeroPocket, !goodHeroesSeen, prison.used == 0)
    // when money < 22000 || paydayTight so early gold goes to CombatPit/Workshop/Payday instead of idle racks.
    bool shouldDeferNonHeroTorture(const PlayerTactics *tactics, const RoomInventory &inv, int money) {
        if (!tactics || inv.torture.rooms > 0 || inv.prison.used > 0 || tactics->goodHeroesSeen) {
            return false;
        }
        for (const PlayerTactics::StaticPoi &poi : tactics->briefingPois) {
            if (poi.kind == PlayerTactics::StaticPoi::kHeroPocket) {
                return false;
            }
        }
        return (money < 22000 || tactics->paydayTight);
    }

    // v31.0 Wave E12-4: Unified effHornyMin SSOT — guarantees 40k-60k post-summon work mana at 150k-200k maxMana
    // (cutting Horny self-dismiss from 40-49% down to <= 10%) while scaling cleanly on lower-maxMana maps.
    int computeEffHornyMinMana(const dk2::CPlayer *pl) {
        int maxM = (pl && pl->maxMana > 105000) ? pl->maxMana : 200000;
        int effHornyMin = std::min(160000, std::max(115000, maxM - 10000));
        if (pl && pl->maxMana > 0 && pl->maxMana < effHornyMin) {
            effHornyMin = std::max(105000, pl->maxMana - 5000);
        }
        return effHornyMin;
    }

    // v29.0 Block A6-0 + A16-23 + v31.0 Wave E12-4: Unified Horny Warchest predicate shared across Prison-Heal,
    // CreateGold & Combat Spells using computeEffHornyMinMana SSOT!
    bool isHornyWarchestHeld(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                             uint32_t tick, int *outFloor) {
        int effHornyMin = computeEffHornyMinMana(cp ? cp->cplayer : nullptr);
        int maxM = (cp && cp->cplayer && cp->cplayer->maxMana > 105000) ? cp->cplayer->maxMana : 200000;
        int hornyTarget = std::min(std::max(effHornyMin, patch::smart_ai::summonHornyMinMana()),
                                   std::max(105000, maxM - 5000));
        int floor = hornyTarget + 5000;
        if (outFloor) *outFloor = floor;
        if (!cp || !cp->cplayer || !tactics || !patch::smart_ai::summonHorny()) return false;
        if (playerHasHornedReaper(cp->cplayer)) return false;
        if (cp->cplayer->fun_4BAFA0(kSpellSummonHorny) != 3) return false;
        if (cp->cplayer->sub_4BE390(kSpellSummonHorny) != 0) return false;
        if (tactics->hornyAttempted && tick >= tactics->lastHornyTick
            && (int32_t) (tick - tactics->lastHornyTick) < patch::smart_ai::summonHornyCooldownTicks()) {
            return false;
        }
        return cp->cplayer->mana >= hornyTarget;
    }

    // v29.0 Block A6-14 (W1): Allow zero-wage Skeletons in CombatPit ONLY on poor non-gem maps / NecroLord
    // with Heal unlocked & safe mana (>=35k) so they scale to Lv7-8 without shattering!
    bool canSkeletonEnterCombatPit(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                                   const dk2::CCreature *c) {
        if (!cp || !cp->cplayer || !tactics || !c) return false;
        if (c->typeId != 9u && c->typeId != 37u) return false;
        bool poorNonGem = (!tactics->gemEconomyOnline && !tactics->hasSafeGem
                           && (tactics->economyTier == PlayerTactics::EconomyTier::Poor
                               || tactics->safeEcoDeficitMode
                               || cp->cplayer->money < 6000));
        if (!poorNonGem) return false;
        if (cp->cplayer->fun_4BAFA0(kSpellHeal) != 3 || cp->cplayer->mana < 35000) return false;
        if ((int) c->level >= 8) return false;
        return patch::smart_ai::creatureHealthPercent(c) >= 80;
    }

    // v26.0 Wave 4H-A (#63) + v29.0 A6-0: Horny Mana-Banking — strictly uses countLivingHostileKeepers,
    // and IMMEDIATELY releases whenever Horny is already alive, on engine recharge, or on AI cooldown!
    bool isHornyManaBankingActive(dk2::MyComputerPlayer *cp, PlayerTactics *tactics, uint32_t tick) {
        if (!cp || !cp->cplayer || !tactics) return false;
        if (!patch::smart_ai::summonHorny()) return false;
        if (playerHasHornedReaper(cp->cplayer)) return false;
        if (cp->cplayer->fun_4BAFA0(kSpellSummonHorny) != 3) return false;
        if (cp->cplayer->sub_4BE390(kSpellSummonHorny) != 0) return false;
        if (tactics->hornyAttempted && tick >= tactics->lastHornyTick
            && (int32_t) (tick - tactics->lastHornyTick) < patch::smart_ai::summonHornyCooldownTicks()) {
            return false;
        }
        // v31.0 Wave E13-1 & E13-5: Strictly use isMultiKeeperFfa(cp) so 4P 2v2 keeps base bankLow=55k
        // (never throttling combat spells!), while 3P/4P FFA stalemates (tick >= 12000, 0 elims in 3600t,
        // netMana >= 150) lower banking threshold to 40k to break 4P bunkers with SummonHorny!
        bool isFfaModeH = isMultiKeeperFfa(cp);
        const PlayerTactics::BeliefBlackboard &bb = refreshBeliefBlackboard(cp, *tactics);
        bool multiFrontDom = (isFfaModeH && (bb.livingCombatCount >= 16 || bb.avgCombatLevelX10 >= 40));
        bool calmWindow = (tactics->situation.fightingCount <= (multiFrontDom ? 4 : 2));
        uint32_t minHornyTick = (multiFrontDom || calmWindow) ? 7500u : 10000u;
        if (tick < minHornyTick) return false;
        if (tactics->situation.heartInDanger) return false;
        if (tactics->hornyBankCooldownUntilTick > tick) return false;
        if (!calmWindow
            && tactics->activeOpPlan != PlayerTactics::OpPlan::PressAdvantage
            && tactics->activeOpPlan != PlayerTactics::OpPlan::ContainChokes) {
            tactics->hornyBankStartTick = 0u;
            return false;
        }
        int effHornyMin = computeEffHornyMinMana(cp->cplayer);
        int hornyReq = std::min(std::max(effHornyMin, patch::smart_ai::summonHornyMinMana()),
                                std::max(105000, cp->cplayer->maxMana - 5000));
        if (cp->cplayer->maxMana < 105000) return false;
        int netMana = cp->cplayer->fun_4C1770();
        bool anyRecentElim3600 = false;
        if (isFfaModeH && tick >= 12000u) {
            for (int eiH = 0; eiH < 16; ++eiH) {
                uint32_t et = tactics->enemyMemory[eiH].lastElimObservedTick;
                if (et > 0u && tick >= et && (tick - et) <= 3600u) {
                    anyRecentElim3600 = true;
                    break;
                }
            }
        }
        bool ffaStalemateHorny = (isFfaModeH && calmWindow && tick >= 12000u && !anyRecentElim3600 && netMana >= 150);
        int bankLow = ffaStalemateHorny
                      ? 40000
                      : ((calmWindow && multiFrontDom) ? 45000
                         : (calmWindow ? 55000 : (int) ((int64_t) hornyReq * 60 / 100)));
        int bankHigh = hornyReq + 4000;
        int mana = cp->cplayer->mana;
        if (mana < bankLow || mana >= bankHigh) {
            tactics->hornyBankStartTick = 0u;
            return false;
        }
        if (netMana < 120 && mana < (int) ((int64_t) hornyReq * 75 / 100)) {
            tactics->hornyBankStartTick = 0u;
            return false;
        }
        if (tactics->hornyBankStartTick == 0u || tick < tactics->hornyBankStartTick) {
            tactics->hornyBankStartTick = tick;
            tactics->hornyBankStartMana = mana;
        } else if ((tick - tactics->hornyBankStartTick) >= 500u) {
            if (mana < tactics->hornyBankStartMana + 8000) {
                tactics->hornyBankStartTick = 0u;
                tactics->hornyBankCooldownUntilTick = tick + 600u;
                return false;
            }
            // Mana genuinely grew >= 8k -> roll window forward cleanly
            tactics->hornyBankStartTick = tick;
            tactics->hornyBankStartMana = mana;
        }
        return true;
    }

    // v26.0 Wave 4H-B + v28.0 Phase E (E3): Canonical Horned Reaper detector with strict AND 0x4000 check
    // so custom mods converting Horny into a normal mortal creature don't misclassify it (and campaign bosses aren't caught)!
    bool isCreatureHornedReaper(const dk2::CWorld *world, const dk2::CCreature *c) {
        if (!c || !c->creatureData) return false;
        if ((c->creatureData->flags & 0x4000u) == 0u) return false;
        uint8_t tid = c->typeId;
        if (tid == 27u) return true;
        if (world && world->hornedReaperTypeId > 0 && tid == (uint8_t) world->hornedReaperTypeId) {
            return true;
        }
        return false;
    }

    // v26.0 Wave 4H-B (#18 / #77): Record a freshly cast Sight of Evil reveal AND immediately invalidate
    // visCache[0..2] so combat spells in the same tick see newly uncovered enemy casters/snipers!
    void recordSightOfEvilReveal(PlayerTactics &tactics, int x, int y, uint32_t tick) {
        PlayerTactics::SightReveal &slot = tactics.sightReveals[tactics.sightRevealNext & 7u];
        tactics.sightRevealNext = (tactics.sightRevealNext + 1u) & 7u;
        slot.x = (uint16_t) std::clamp(x, 0, 255);
        slot.y = (uint16_t) std::clamp(y, 0, 255);
        slot.expireTick = tick + 360u;
        slot.used = true;
        tactics.fairVisibilityUpdated = false;
        invalidateFairVisibilityCache(tactics);
    }

    int countActiveResearchers(dk2::CPlayer *player) {
        if (!player) return 0;
        int cnt = 0;
        uint16_t myTag = player->f0_tagId;
        dk2::CWorld *world = dk2::g_pCWorld;
        forEachOwnedCreatureSafe(player, [&](dk2::CCreature *c) -> bool {
            if (!c || !c->creatureData || !isLivingCombatCreature(c)) return true;
            if (c->f24_playerId != (int16_t) myTag) return true;
            if (c->isInBattleFlag != 0 || player->hasThingInHand(c->f0_tagId)) return true;
            if (!creatureHasJob(c, kJobResearch)) return true;
            if (isCreatureInOwnLibrary(world, myTag, c)) {
                ++cnt;
            }
            return true;
        });
        return std::max(cnt, std::max(0, player->numberOfResearchingCreatures));
    }

    // v29.0 A16-43: Single Source of Truth for Warlock Library vs CombatPit parity quota (Tier 1/2/3)!
    // Backed by GlobalVariables.kwd (65,17): Lv1=1.0x, Lv4=2.5x (+75% peak jump, 47s payback!), Lv8=4.5x.
    int computeDesiredLibraryResearchers(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics) {
        if (!cp || !cp->cplayer || !cp->world) return 0;
        if (!playerHasPendingResearch(cp)) return 0;
        int shelves = countLibraryBookcaseTiles(cp->world, cp->cplayer);
        if (shelves <= 0) return 0;
        int totalResUnits = 0;
        int noviceWarlocks = 0;
        int lv4PlusResearchers = 0;
        for (dk2::CCreature *rc : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(rc) || !creatureHasJob(rc, kJobResearch)) continue;
            ++totalResUnits;
            if ((int) rc->level >= 4) {
                ++lv4PlusResearchers;
            } else if (isWarlockCreature(rc) || isHeroWizard(rc)) {
                ++noviceWarlocks;
            }
        }
        if (totalResUnits <= 0) return 0;
        bool hasWorkingPit = false;
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *rm) {
            if (!rm || rm->destroyed || rm->beingDeleted || rm->functional == 0) return;
            if (rm->typeId == CRoom_typeId_CombatPit && rm->size >= 12u) hasWorkingPit = true;
        });
        auto isSpPend = [&](int sid) -> bool { return cp->cplayer->fun_4BAFA0(sid) == 2; };
        bool tier1Core = isSpPend(kSpellHeal) || isSpPend(kSpellThunderbolt);
        // v29.0 A16-96: On non-Gem / island maps after opening (t>=2400), if CreateGold is still pending and gold is
        // running dry (<5k with tight payday / low mining / high banked mana), elevate CreateGold to Tier 1 so
        // Islands/Pressure never lock into 200k-mana bankruptcy (MANA-PARALYSIS)!
        bool createGoldCrisis = (cp->world->getGameTick() >= 2400u
                                 && isSpPend(kSpellCreateGold)
                                 && cp->cplayer->money < 5000
                                 && (!tactics || !tactics->gemEconomyOnline)
                                 && (!tactics || tactics->paydayTight
                                     || tactics->goldMinedWindow < 3000
                                     || cp->cplayer->mana >= 80000));
        // v31.0 Wave N3-3: Promote StoneBridge to Tier-1 Research on Lava Island / Lava-heavy maps (>=15% liquid)
        // to break the bankruptcy Catch-22 before t=6000! (0 impact on non-lava maps!)
        bool stoneBridgeIsl = (tactics && tactics->passport.computed
                               && tactics->passport.hasLava
                               && (tactics->passport.isIslandMap || tactics->passport.lavaWaterRatioPct >= 15)
                               && cp->cplayer->fun_4BAB20(CRoom_typeId__StoneBridge) == 2);
        bool tier2Crit = isSpPend(kSpellTurncoat)
                         || isSpPend(kSpellInferno)
                         || isSpPend(kSpellSummonHorny)
                         || isSpPend(kSpellCreateGold)
                         || isSpPend(kSpellChicken)
                         || isSpPend(kSpellTremor)
                         || (cp->cplayer->fun_4BAB20(CRoom_typeId_Temple) == 2);
        int quota = 1;
        // v29.0 A16-109 (Binary-Verified Lv4 2.50x Warlock Research Pipeline — Obj6F2550+0x201):
        // Warlock Lv1->4 takes ~94s (Warlock vs Warlock) and jumps research speed 1.00x -> 2.50x (+75% at Lv3->4,
        // Break-Even=157s, +63%..+85% net research gain!). Because [A16-101] requires a PAIR of novice Warlocks
        // in CombatPit, release EXACTLY 2 Lv1-3 Warlocks when totalResUnits >= 3 & lv4PlusResearchers < 2
        // (keeping >= 1 researcher in Library at all times so dead_library% never rises!).
        bool pairWarlockLv4Boost = (hasWorkingPit && noviceWarlocks >= 2 && lv4PlusResearchers < 2
                                    && totalResUnits >= 3
                                    && (cp->flags & MCPF_CallToArmsInUse) == 0
                                    && (!tactics || !tactics->situation.heartInDanger)
                                    && !createGoldCrisis && !stoneBridgeIsl
                                    && !(cp->world->getGameTick() >= 900u
                                         && cp->cplayer->statictics.numberOfThingsResearched == 0u));
        if (tier1Core || createGoldCrisis || stoneBridgeIsl) {
            if (pairWarlockLv4Boost) {
                // Keep >=1 researching Heal/Bolt while releasing a full pair (2) of Lv1-3 Warlocks to CombatPit!
                quota = std::max(1, totalResUnits - 2);
            } else {
                quota = hasWorkingPit ? std::min(totalResUnits, (totalResUnits >= 3 ? 2 : totalResUnits))
                                      : totalResUnits;
            }
        } else if (tier2Crit) {
            // Tier 2 (Turncoat / Inferno / Horny / CreateGold / Temple): Lv1->4 pair pipeline!
            // v29.0 A16-118c: With only 2 researchers (totalResUnits <= 2) we cannot form a Warlock Pit pair
            // anyway (A16-101 forbids solo Lv1 Warlock vs melee!) — keep both researching (quota=2) so
            // Dead Library (rsch==0) never spikes while one eats/sleeps!
            if (pairWarlockLv4Boost) {
                quota = std::clamp(totalResUnits - 2, 1, 3);
            } else if (totalResUnits <= 2) {
                quota = totalResUnits;
            } else if (totalResUnits <= 4) {
                quota = 2;
            } else {
                quota = 3;
            }
        } else {
            // Tier 3 (secondary / Lv2 upgrades): keep 2 when >=4 researchers exist (prevents eat/sleep rsch==0), else 1.
            quota = (totalResUnits >= 4) ? 2 : 1;
        }
        // v29.0 A16-118c: Emergency res==0 floor applies across ALL tiers (including Clover where Heal isn't Tier 1!)
        if (cp->world->getGameTick() >= 900u && cp->cplayer->statictics.numberOfThingsResearched == 0u) {
            quota = std::max(quota, std::min(totalResUnits, 2));
        }
        return std::clamp(quota, 1, std::min(totalResUnits, shelves));
    }

    // v26.0 Wave 4B (#19/#20) + v29.0 A16-43/45: Single source of truth protecting active Library researchers!
    bool isProtectedResearcher(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature) {
        if (!cp || !cp->world || !cp->cplayer || !creature || !creature->creatureData) return false;
        uint8_t tid = creature->typeId;
        if (tid != 5 /*Warlock*/ && tid != 34 /*Almeric*/ && tid != 16 /*Wizard*/) return false;
        PlayerTactics *tactics = findTactics(cp);
        if (tactics && tactics->situation.heartInDanger) return false;
        // v30.0 Wave E4a-6 (BUG-S2-03): Use SSOT isCreatureInOwnLibrary across all 4 checks (fixes c->roomId == 0!).
        uint16_t myTagSelf = cp->cplayer->f0_tagId;
        bool inOwnLibrary = isCreatureInOwnLibrary(cp->world, myTagSelf, creature);
        // Per-tick cache for pendingResearch & hasFreeLibraryBookcaseSlot (eliminates O(C * Slabs * Objects)!)
        uint32_t tick = cp->world->getGameTick();
        int pendingRes = 0;
        bool hasBookSlot = false;
        if (tactics && tactics->cachedLibStatusValid && tactics->cachedLibStatusTick == tick) {
            pendingRes = tactics->cachedPendingResearch;
            hasBookSlot = tactics->cachedHasFreeBookSlot;
        } else {
            pendingRes = countPendingResearch(cp->world, cp->cplayer);
            hasBookSlot = (pendingRes > 0) && hasFreeLibraryBookcaseSlot(cp->world, cp->cplayer);
            if (tactics) {
                tactics->cachedPendingResearch = pendingRes;
                tactics->cachedHasFreeBookSlot = hasBookSlot;
                tactics->cachedLibStatusTick = tick;
                tactics->cachedLibStatusValid = true;
            }
        }
        if (pendingRes <= 0 || !hasBookSlot) return false;
        // v27.0 Live-Spectator Pro Fix: Warlock Research + CombatPit Leveling Rotation!
        // Lv 1-3 Warlocks research at snail speed compared to Lv 4+ Warlocks (2-3x faster!).
        // When a usable CombatPit (size >= 12) exists AND (Heal is already researched OR we have >= 2 Warlocks),
        // protect ONLY 1 highest-level Warlock in Library and let Lv 1-3 Warlocks level up to Lv 4 in CombatPit!
        // v29.0 A4-1 (Tech #6): Per-player per-tick cache stored cleanly in PlayerTactics (0 global statics!).
        bool usablePitForWarlock = false;
        int totalWarlocksNow = 0;
        if (tactics && tactics->cachedResPitTick == tick) {
            usablePitForWarlock = tactics->cachedResUsablePit;
            totalWarlocksNow = tactics->cachedResTotalWarlocks;
        } else {
            uint16_t rtW = cp->cplayer->roomList;
            for (int gw = 0; gw < 128 && isValidRoomTag(rtW); ++gw) {
                const dk2::CRoom *rW = (const dk2::CRoom *) dk2::sceneObjects[rtW];
                if (!rW) break;
                if (!rW->destroyed && !rW->beingDeleted && rW->functional != 0
                    && rW->typeId == CRoom_typeId_CombatPit && rW->size >= 12u) {
                    usablePitForWarlock = true;
                    break;
                }
                if (rW->playerRoomListNodeY == rtW) break;
                rtW = rW->playerRoomListNodeY;
            }
            totalWarlocksNow = (int) cp->cplayer->GetNumberOfCreaturesOfType(5u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(34u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(16u);
            if (tactics) {
                tactics->cachedResPitTick = tick;
                tactics->cachedResUsablePit = usablePitForWarlock;
                tactics->cachedResTotalWarlocks = totalWarlocksNow;
            }
        }
        // v29.0 Stage 1 (#43.3): Critical-Tech Researcher Shield using isSpellPendingResearch(Heal || Bolt)
        // so maps without Heal/Bolt never softlock! Protect 1 Warlock when totalWarlocks <= 2 (so 2nd Warlock
        // levels to Lv4 Fireball!), and 2 when totalWarlocks >= 3 or emergency (tick >= 900 && res == 0).
        bool stoneBridgePendingIsland = (tactics && tactics->passport.computed
                                         && tactics->passport.hasLava
                                         && (tactics->passport.isIslandMap || tactics->passport.lavaWaterRatioPct >= 15)
                                         && cp->cplayer->fun_4BAB20(CRoom_typeId__StoneBridge) == 2);
        bool coreSpellPending = isSpellPendingResearch(cp, kSpellHeal)
                                || isSpellPendingResearch(cp, kSpellThunderbolt)
                                || stoneBridgePendingIsland;
        // v29.0 A16-43/45 + A16-118: Sync protectQuota with unified computeDesiredLibraryResearchers!
        int unifiedLibQuota = computeDesiredLibraryResearchers(cp, tactics);
        int protectQuota = std::max(1, unifiedLibQuota);
        // Protect 1 Lv4+ researcher in Library even during distant skirmishes while Tier 1/2 tech is pending (A16-45)!
        if (inOwnLibrary && (int) creature->level >= 4 && totalWarlocksNow >= 3 && unifiedLibQuota >= 1) {
            int higherInLib = 0;
            uint16_t myTagL4 = cp->cplayer->f0_tagId;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
                if (!c || c == creature || !c->creatureData || !isLivingCombatCreature(c)) return true;
                if (c->f24_playerId != (int16_t) myTagL4 || c->isInBattleFlag != 0) return true;
                if (c->typeId != 5 && c->typeId != 34 && c->typeId != 16) return true;
                if (!isCreatureInOwnLibrary(cp->world, myTagL4, c)) return true;
                if (c->level > creature->level || (c->level == creature->level && c->f0_tagId < creature->f0_tagId)) {
                    ++higherInLib;
                }
                return higherInLib < protectQuota;
            });
            if (higherInLib < protectQuota) return true;
        }
        if (usablePitForWarlock && (int) creature->level <= 3
            && (!coreSpellPending || totalWarlocksNow > protectQuota)) {
            int higherRank = 0;
            uint16_t myTagW = cp->cplayer->f0_tagId;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
                if (!c || c == creature || !c->creatureData || !isLivingCombatCreature(c)) return true;
                if (c->f24_playerId != (int16_t) myTagW || c->isInBattleFlag != 0 || cp->cplayer->hasThingInHand(c->f0_tagId)) return true;
                uint8_t ct = c->typeId;
                if (ct != 5 && ct != 34 && ct != 16) return true;
                if (c->level > creature->level || (c->level == creature->level && c->f0_tagId < creature->f0_tagId)) {
                    ++higherRank;
                }
                return higherRank < protectQuota;
            });
            if (higherRank >= protectQuota) {
                return false;  // Release this Lv 1-3 Warlock so CombatPit levels it to Lv 4+!
            }
        }

        // v27.0 Forensic Fix (#3): Also protect up to 2 off-room Warlocks (returning from eating/sleeping)
        // when res < 8, !CTA, !inBattle, and activeResearchers < 2 so proxy-drop/sniper-drop stop stealing them!
        if (!inOwnLibrary) {
            if ((cp->flags & MCPF_CallToArmsInUse) != 0 || creature->isInBattleFlag != 0) return false;
            int resDone = (int) cp->cplayer->statictics.numberOfThingsResearched;
            if (resDone >= 8 && !playerHasPendingResearch(cp)) return false;
            if (countLivingCombatCreatures(cp) < 5) return false;
            int activeRes = countActiveResearchers(cp->cplayer);
            // v29.0 A16-118: Obey SSOT unifiedLibQuota in off-room protection instead of hardcoded 2!
            int targetKeepOff = std::min(2, unifiedLibQuota);
            int wantOffRoom = targetKeepOff - activeRes;
            if (wantOffRoom <= 0) return false;
            int offRank = 0;
            uint16_t myTagOff = cp->cplayer->f0_tagId;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
                if (!c || c == creature || !c->creatureData || !isLivingCombatCreature(c)) return true;
                if (c->f24_playerId != (int16_t) myTagOff || c->isInBattleFlag != 0 || cp->cplayer->hasThingInHand(c->f0_tagId)) return true;
                if (isCreatureInOwnLibrary(cp->world, myTagOff, c)) return true;
                uint8_t ct = c->typeId;
                if (ct != 5 && ct != 34 && ct != 16) return true;
                if (c->level > creature->level || (c->level == creature->level && c->f0_tagId < creature->f0_tagId)) {
                    ++offRank;
                }
                return offRank < wantOffRoom;
            });
            return offRank < wantOffRoom;
        }

        // v29.0 A16-118 (SSOT Shadow-Gate Sweep): Unconditionally derive in-Library protection cap from
        // unifiedLibQuota = computeDesiredLibraryResearchers(cp, tactics) (which already accounts for
        // Heal/Bolt, StoneBridge, CreateGoldCrisis, res==0 emergency, and A16-109 pairWarlockLv4Boost!).
        int cap = protectQuota;
        if (cap <= 0) return false;

        // Ranked prefix protection (rank < cap, deterministic by higher level then smaller f0_tagId!):
        // Fixes "all-or-nothing" bug where 3 researchers with cap=2 returned false for ALL 3 simultaneously!
        int rank = 0;
        uint16_t myTag = cp->cplayer->f0_tagId;
        forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
            if (!c || c == creature || !c->creatureData || !isLivingCombatCreature(c)) return true;
            if (c->f24_playerId != (int16_t) myTag || c->isInBattleFlag != 0 || cp->cplayer->hasThingInHand(c->f0_tagId)) return true;
            uint8_t ctid = c->typeId;
            if (ctid != 5 && ctid != 34 && ctid != 16) return true;
            if (!isCreatureInOwnLibrary(cp->world, myTag, c)) return true;
            if (c->level > creature->level || (c->level == creature->level && c->f0_tagId < creature->f0_tagId)) {
                ++rank;
            }
            return rank < cap;
        });
        return rank < cap;
    }

    // v26.0 Wave 4D (#33) + v30.0 Wave E4a-6 (BUG-S2-03): True active Workshop crafter counter via SSOT
    // isCreatureInOwnWorkshop (never misses crafting Trolls/BileDemons with c->roomId == 0!)
    int countActiveCrafters(dk2::CPlayer *player) {
        if (!player) return 0;
        int cnt = 0;
        uint16_t myTag = player->f0_tagId;
        dk2::CWorld *world = dk2::g_pCWorld;
        forEachOwnedCreatureSafe(player, [&](dk2::CCreature *c) -> bool {
            if (!c || !c->creatureData || !isLivingCombatCreature(c)) return true;
            if (c->f24_playerId != (int16_t) myTag) return true;
            if (c->isInBattleFlag != 0 || player->hasThingInHand(c->f0_tagId)) return true;
            if (!creatureHasJob(c, kJobManufacture)) return true;
            if (isCreatureInOwnWorkshop(world, myTag, c)) {
                ++cnt;
            }
            return true;
        });
        return std::max(cnt, std::max(0, player->numberOfManufacturingCreatures));
    }

    bool isProtectedWorkshopCrafter(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature) {
        if (!cp || !cp->world || !cp->cplayer || !creature || !creature->creatureData) return false;
        int queued = (int) cp->cplayer->manufactures.numberOfUsedItems;
        if (queued <= 0) return false;
        uint8_t tid = creature->typeId;
        if (tid != 10 /*Troll*/ && tid != 35 /*Knud*/ && tid != 3 /*BileDemon*/ && tid != 41 /*Bloz*/) {
            return false;
        }
        PlayerTactics *tactics = findTactics(cp);
        if (tactics && tactics->situation.heartInDanger) return false;
        uint16_t myTagSelf = cp->cplayer->f0_tagId;
        bool inOwnWorkshop = isCreatureInOwnWorkshop(cp->world, myTagSelf, creature);
        // v27.0 Forensic Fix (#3): Also protect 1 off-room Troll/BileDemon when mfgQueue >= 2, activeCrafters == 0,
        // !CTA, !inBattle so proxy-drop/burst-wave-drop don't keep Workshop empty at q=5..7!
        if (!inOwnWorkshop) {
            if (queued < 2 || (cp->flags & MCPF_CallToArmsInUse) != 0 || creature->isInBattleFlag != 0) return false;
            if (countLivingCombatCreatures(cp) < 5 || countActiveCrafters(cp->cplayer) >= 1) return false;
            int myScoreOff = ((tid == 10 || tid == 35) ? 100 : 0) + (int) creature->level;
            uint16_t myTagOff = cp->cplayer->f0_tagId;
            bool beaten = false;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
                if (!c || c == creature || !c->creatureData || !isLivingCombatCreature(c)) return true;
                if (c->f24_playerId != (int16_t) myTagOff || c->isInBattleFlag != 0 || cp->cplayer->hasThingInHand(c->f0_tagId)) return true;
                if (isCreatureInOwnWorkshop(cp->world, myTagOff, c)) return true;
                uint8_t ct = c->typeId;
                if (ct != 10 && ct != 35 && ct != 3 && ct != 41) return true;
                int cs = ((ct == 10 || ct == 35) ? 100 : 0) + (int) c->level;
                if (cs > myScoreOff || (cs == myScoreOff && c->f0_tagId < creature->f0_tagId)) {
                    beaten = true;
                    return false;
                }
                return true;
            });
            return !beaten;
        }
        int cap = std::min(2, queued);
        // Ranked prefix protection (rank < cap, prefer Trolls/Knud then higher level, tie-break f0_tagId):
        int myScore = ((tid == 10 || tid == 35) ? 100 : 0) + (int) creature->level;
        int rank = 0;
        uint16_t myTag = cp->cplayer->f0_tagId;
        forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
            if (!c || c == creature || !c->creatureData || !isLivingCombatCreature(c)) return true;
            if (c->f24_playerId != (int16_t) myTag || c->isInBattleFlag != 0 || cp->cplayer->hasThingInHand(c->f0_tagId)) return true;
            uint8_t ctid = c->typeId;
            if (ctid != 10 && ctid != 35 && ctid != 3 && ctid != 41) return true;
            if (!isCreatureInOwnWorkshop(cp->world, myTag, c)) return true;
            int cScore = ((ctid == 10 || ctid == 35) ? 100 : 0) + (int) c->level;
            if (cScore > myScore || (cScore == myScore && c->f0_tagId < creature->f0_tagId)) {
                ++rank;
            }
            return rank < cap;
        });
        return rank < cap;
    }

    // v26.0 Wave 4D (#29/#31): Honest exhausted-gold predicate — zero false positives when buying rooms!
    bool isMapGoldExhausted(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics, uint32_t tick) {
        if (!cp || !cp->cplayer || !cp->cplayer->taskStack) return false;
        if (tick < 6000u || cp->cplayer->money >= 2500) return false;
        if (tactics.goldMinedWindow > 0) return false;
        if (tick < tactics.goldWatchLastIncreaseTick || (tick - tactics.goldWatchLastIncreaseTick) < 900u) return false;
        if (cp->goldDeposits[0].x != 0 || cp->goldDeposits[0].y != 0) return false;
        if (cp->cplayer->taskStack->numberInTaskList[2] != 0) return false;
        return true;
    }

    // v26.0 Wave 4D Consolidation (P0 fix: Horned Reaper = typeId 27 / hornedReaperTypeId, NOT 2 = Prince Tristran!):
    bool isVisibleEnemyReaperNear(dk2::MyComputerPlayer *cp, const std::vector<uint8_t> &visGrid,
                                  int visW, int visH, int x, int y, int radius) {
        if (!cp || !cp->world || !cp->cplayer) return false;
        uint8_t reaperTid = cp->world->hornedReaperTypeId;
        int plGuardC1 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardC1 < 32; ++plGuardC1) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextP = other->nextIdx;
            pTag = (nextP == pTag) ? 0u : nextP;
            if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
            for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
                if (ec && ec->f3C_health > 0 && isCreatureHornedReaper(cp->world, ec)) {
                    int rx = (int) (ec->f16_pos.x >> 12);
                    int ry = (int) (ec->f16_pos.y >> 12);
                    if (isGridCellVisible(visGrid, visW, visH, rx, ry)
                        && std::max(std::abs(rx - x), std::abs(ry - y)) <= radius) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    PlayerEconomyStats computePlayerEconomyStats(dk2::CWorld *world, dk2::CPlayer *player) {
        PlayerEconomyStats stats;
        if (!world || !player) return stats;
        uint32_t uTick = world->getGameTick();
        PlayerTactics *tactics = (player->computerPlayerOn != 0 && player->pComputerPlayer)
                                 ? findTactics(player->pComputerPlayer)
                                 : nullptr;
        if (tactics && tactics->cachedEcoStatsValid && tactics->cachedEcoStatsTick == uTick) {
            return tactics->cachedEcoStats;
        }
        int tick = (int) uTick;
        if (player->worldPayDayTime > tick) {
            stats.ticksToPayday = player->worldPayDayTime - tick;
        }
        stats.dungeonArea = std::max(0, player->dungeonArea);
        stats.researchingCount = countActiveResearchers(player);
        stats.manufacturingCount = std::max(0, player->numberOfManufacturingCreatures);

        forEachOwnedCreatureSafe(player, [&](dk2::CCreature *c) -> bool {
            if (!c->creatureData) return true;
            if (c->f24_playerId != (int16_t) player->f0_tagId) return true;
            // v16.0 Phase 1 fix: count 0xD8 unconscious BEFORE skipping bit 0x00200000 (which IS Unconscious!).
            if (isUnconsciousBody(c) && (c->creatureData->flags & 1) == 0 && c->f3C_health > 0) {
                ++stats.unconsciousCount;
                return true;
            }
            if ((c->stateFlags & 0x00200000u) != 0) return true;
            if (c->f3C_health <= 0) return true;
            if ((c->creatureData->flags & 1) != 0 || c->typeId == 1) {
                ++stats.impCount;
                return true;
            }
            ++stats.combatCount;
            int hpPct = patch::smart_ai::creatureHealthPercent(c);
            stats.hpPercentSum += hpPct;
            if (hpPct >= 75) ++stats.healthyCount;
            // v26.0 Wave 4G (#54): Check canonical DropRole::Melee BEFORE timeLastFiredSpell so true melee
            // tanks (BlackKnight, BileDemon, Salamander, Giant, Knight) don't get misclassified as magicCount
            // after using their level-up abilities (restores accurate Melee counts & combatIndex synergy!).
            if (patch::smart_ai::creatureDropRole(c) == patch::smart_ai::DropRole::Melee) {
                ++stats.meleeCount;
            } else {
                bool isMagic = creatureHasJob(c, 3u);
                if (!isMagic) {
                    for (int si = 0; si < 3; ++si) {
                        if (c->timeLastFiredSpell[si] > 0) {
                            isMagic = true;
                            break;
                        }
                    }
                }
                if (isMagic) {
                    ++stats.magicCount;
                    ++stats.rangedCount;
                } else {
                    ++stats.rangedOnlyCount;
                    ++stats.rangedCount;
                }
            }
            int lvl = std::clamp((int) c->level, 1, 10);
            stats.levelSum += lvl;
            if (lvl > stats.maxLevel) stats.maxLevel = lvl;
            if (c->cstate.sub_478A20() == 5) ++stats.idleCombatCount;
            if (isValidRoomTag(c->roomId)) {
                const dk2::CRoom *curRoom = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                if (curRoom && (curRoom->typeId == kRoomTraining || curRoom->typeId == kRoomCombatPit)) {
                    ++stats.trainingCount;
                }
            }
            if (isRealCombatFighter(player, c)) ++stats.fightingCount;
            if (c->cstate.anger.state > 0 || c->paymentAttempts > 0) ++stats.unhappyCount;

            int baseWage = (int) (uint16_t) c->creatureData->f69A;
            int mult = readObj6F2550LevelMult(dk2::g_pObj6F2550, 0x12Du, lvl);
            int wage = (lvl <= 1) ? baseWage : (baseWage * mult) / 100;
            stats.totalWage += std::max(0, wage) + std::max(0, c->paymentNeeded);
            return true;
        });
        if (stats.combatCount > 0) {
            stats.avgLevelTenths = (stats.levelSum * 10) / stats.combatCount;
            stats.avgHpPercent = stats.hpPercentSum / stats.combatCount;
        }

        uint16_t dTag = (uint16_t) player->ownedDoor_first;
        for (int guard = 0; guard < 128 && dTag > 0 && dTag < 4096; ++guard) {
            dk2::CDoor *door = (dk2::CDoor *) getSceneObjectSafe(dTag);
            if (!door) break;
            if (door->f3C_health > 0) ++stats.doorCount;
            if (door->fC_playerNodeY == dTag) break;
            dTag = door->fC_playerNodeY;
        }

        uint16_t tTag = (uint16_t) player->ownedTrap_first;
        for (int guard = 0; guard < 128 && tTag > 0 && tTag < 4096; ++guard) {
            dk2::CTrap *trap = (dk2::CTrap *) getSceneObjectSafe(tTag);
            if (!trap) break;
            if (trap->f3C_health > 0) ++stats.trapCount;
            if (trap->fC_playerNodeY == tTag) break;
            tTag = trap->fC_playerNodeY;
        }

        if (tactics) {
            tactics->cachedEcoStats = stats;
            tactics->cachedEcoStatsTick = uTick;
            tactics->cachedEcoStatsValid = true;
        }
        return stats;
    }

    void telemetryLog(const char *format, ...);

    const char *tempoStateName(PlayerTactics::TempoState s) {
        switch (s) {
        case PlayerTactics::TempoState::Building: return "Building";
        case PlayerTactics::TempoState::PowerWindow: return "PowerWindow";
        case PlayerTactics::TempoState::Recovering: return "Recovering";
        }
        return "Building";
    }

    void checkAndLogRoomMilestones(bool isHuman, uint16_t playerTag, uint32_t tick,
                                   const RoomInventory &inv, uint16_t &mask) {
        struct Entry {
            uint16_t bit;
            const char *name;
            int rooms;
        };
        const Entry entries[] = {
            {1u << 0, "Library", inv.library.rooms},
            {1u << 1, "Training", inv.training.rooms},
            {1u << 2, "Workshop", inv.workshop.rooms},
            {1u << 3, "Prison", inv.prison.rooms},
            {1u << 4, "TortureRoom", inv.torture.rooms},
            {1u << 5, "CombatPit", inv.combatPit.rooms},
            {1u << 6, "Temple", inv.temple.rooms},
        };
        for (const Entry &e : entries) {
            if (e.rooms > 0 && (mask & e.bit) == 0) {
                mask |= e.bit;
                if (isHuman) {
                    telemetryLog("[player_telemetry] EVENT MILESTONE tick=%u room=%s player=%u",
                                 tick, e.name, (unsigned) playerTag);
                } else {
                    aiLog("[smart_ai] milestone: player=%u tick=%u room=%s",
                          (unsigned) playerTag, tick, e.name);
                }
            }
        }
    }

    PlayerTactics::MacroPhase classifyMacroPhase(uint32_t tick, const PlayerEconomyStats &stats,
                                                   const RoomInventory &inv, bool underSiege,
                                                   const SituationAssessment *sit = nullptr,
                                                   int researchedTotal = 0,
                                                   int goldMinedWindow = 0);
    int countPendingResearch(dk2::CWorld *world, dk2::CPlayer *player);
    void updateGoldFlowSample(int curMoney, uint32_t tick, bool &init, int &sampleMoney,
                              uint32_t &sampleTick, int &netPer300Ticks);
    void runStaticMapBriefing(dk2::MyComputerPlayer *cp, PlayerTactics &tactics);
    bool tryDispatchProspectDig(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    int countSeenEnemyContacts(const PlayerTactics &tactics);
    bool tryCarveRoomPocketNearBase(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                     int roomType, uint32_t tick);
    void computeSituationAssessment(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                    PlayerEconomyStats &outStats, RoomInventory &outInv);
    void logAiDecision(dk2::MyComputerPlayer *cp, PlayerTactics *tactics, uint32_t tick,
                       const char *domain, const char *chosen, const char *alts, const char *reason);
    void emitAiTelemetrySnapshot(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 const PlayerEconomyStats &stats, const RoomInventory &inv, uint32_t tick);
    void emitMatchAnalyticsSummary(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                   const PlayerEconomyStats &stats, const RoomInventory &inv, uint32_t tick);
    bool isSolidOrBlockedTile(dk2::CWorld *world, int x, int y);
    bool wasTagOnCooldown(const RecentEvacAttempt *arr, int count, uint16_t tag,
                          uint32_t tick, uint32_t cooldownTicks);
    void recordTagCooldown(RecentEvacAttempt *arr, int count, uint32_t &nextIdx,
                           uint16_t tag, uint32_t tick, bool success);
    bool findValidRoomDropTile(dk2::CWorld *world, uint16_t playerTagId,
                               dk2::CCreature *creature, dk2::CRoom *room,
                               uint16_t &outX, uint16_t &outY);
    bool safeMoveCreatureToTile(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                                uint16_t destX, uint16_t destY, const char *reason);
    bool hasTileDigTask(dk2::CPlayer *player, int x, int y);
    bool isTileDiggableForPlayer(dk2::CWorld *world, uint16_t myTag, int x, int y, int w, int h,
                                 bool allowOwnReinforcedWall, bool allowEnemyReinforcedWall);
    void updateMacroStrategy(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                             const PlayerEconomyStats *cachedStats = nullptr,
                             const RoomInventory *cachedInv = nullptr);
    void updateProactiveState(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                              const PlayerEconomyStats *cachedStats = nullptr,
                              const RoomInventory *cachedInv = nullptr);
    void tickGoldStallWatchdog(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    void tickMacroMoodCare(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    void evaluateContextualRoomStrategy(dk2::MyComputerPlayer *cp, PlayerTactics &tactics);
    const char *doctrineName(PlayerTactics::Doctrine d);
    const char *opPlanName(PlayerTactics::OpPlan p);
    void evaluateDoctrinePlanner(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                 const PlayerEconomyStats *cachedStats = nullptr,
                                 const RoomInventory *cachedInv = nullptr);
    void evaluateOperationalPlan(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                 const PlayerEconomyStats *cachedStats = nullptr);
    int scoreRoomForDoctrine(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics, int roomType,
                             const RoomInventory &inv, const PlayerEconomyStats &stats, int gold);
    int computeScaledBaseScanRadius(dk2::CWorld *world, dk2::CPlayer *player);
    const char *styleBiasName(PlayerTactics::StyleBias b);
    const char *tacticalPatternName(PlayerTactics::TacticalPattern p);
    const char *chokeRoleName(uint8_t role);
    const char *doorTypeName(int doorType);
    const char *trapTypeName(int trapType);
    void evaluateTacticalPattern(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                 const PlayerEconomyStats *cachedStats = nullptr,
                                 const RoomInventory *cachedInv = nullptr);
    void tickContextTelemetryEvents(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                    const PlayerEconomyStats &stats, const RoomInventory &inv,
                                    uint32_t tick);
    bool shouldLogThrottled(bool &loggedFlag, uint32_t &lastTick, uint32_t tick, uint32_t cooldown);
    const std::vector<uint8_t> &getFairVisibilityGrid(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                                      int borderRadius, int unitRadius,
                                                      int &outW, int &outH);
    void invalidateFairVisibilityCache(PlayerTactics &tactics);
    void buildFairVisibilityGrid(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 int borderRadius, int unitRadius,
                                 std::vector<uint8_t> &grid, int &outW, int &outH);
    bool isGridCellVisible(const std::vector<uint8_t> &grid, int w, int h, int x, int y);
    bool isTileExplored(const PlayerTactics &tactics, int x, int y);
    const char *opponentProfileName(PlayerTactics::OpponentProfile p);
    const char *countermeasureName(PlayerTactics::OpponentProfile p);
    void updateOutcomeReflection(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv,
                                 uint32_t tick);
    void updateFairOpponentProfile(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);

    const char *manaConsumerName(ManaConsumer consumer);
    int getAdaptedHeartGarrison(dk2::MyComputerPlayer *cp);
    bool isPostSkirmishWindowActive(const PlayerTactics *tactics, uint32_t tick);
    int computeArbitratedManaReserve(dk2::MyComputerPlayer *cp, PlayerTactics *tactics,
                                     ManaConsumer consumer, const char **outReason);
    bool isRoomSafeForNonCombat(dk2::MyComputerPlayer *cp, const dk2::CRoom *room,
                                const HotPoint *hotPoints, int hotCount, uint32_t tick);
    bool shouldYieldFocusForRotation(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                     PlayerTactics::FocusKind kind, uint32_t tick,
                                     const char *&outAltReason);
    void recordFocusAction(PlayerTactics &tactics, PlayerTactics::FocusKind kind, uint32_t tick);
    void updateStaleTaskAudit(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    void updatePostSkirmishState(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 const PlayerEconomyStats &stats, uint32_t tick);
    void updateFairCombatAdaptation(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);

    bool creatureAlreadyInRecoveryRoom(const dk2::CCreature *creature) {
        if (!creature || !isValidRoomTag(creature->roomId)) return false;
        const dk2::CRoom *room = (const dk2::CRoom *) dk2::sceneObjects[creature->roomId];
        if (!room || room->destroyed || room->beingDeleted) return false;
        // v29.0 Stage 2 (#37): Verify own room ownership (fighting inside enemy Lair/Temple is NOT recovering!).
        if (creature->f26_pPlayer_owner && room->playerId != creature->f26_pPlayer_owner->f0_tagId) {
            return false;
        }
        if (isRecoveryRoomType(room->typeId)) return true;
        // v18.4 legacy fix: wounded creatures eating in Hatchery are actively recovering too!
        if (room->typeId == kRoomHatchery && creatureHealthPercent(creature) < 82) return true;
        return false;
    }

    bool pickUpCreature(dk2::MyComputerPlayer *cp, dk2::CCreature *creature) {
        if (!cp || !cp->cplayer || !creature) return false;
        // v26.0 Wave 4H-B (#17 Defense-in-Depth): Native ownership/tile check directly in base helper so
        // no future feature can ever pick up a creature off an enemy/neutral tile!
        if (!creature->_belongsTo((int16_t) cp->cplayer->f0_tagId)) return false;
        cp->cplayer->fun_4BFBD0(creature);
        cp->cplayer->takeThingInHand(creature->f0_tagId);
        return cp->cplayer->hasThingInHand(creature->f0_tagId);
    }

    bool dropCreatureAt(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                        uint16_t tileX, uint16_t tileY) {
        if (!cp || !cp->cplayer || !creature) return false;
        dk2::Vec3i dropLoc = {0, 0, 0};
        dropLoc.x = ((int) tileX << 12) + 2048 + 256;
        dropLoc.y = ((int) tileY << 12) + 2048 + 256;
        dropLoc.z = 0;
        uint16_t direction = 0;
        cp->cplayer->dropThingFromHand(&dropLoc, &direction);
        return !cp->cplayer->hasThingInHand(creature->f0_tagId);
    }

    bool isWorker(const dk2::CCreature *creature) {
        if (!creature || !creature->creatureData) return false;
        return (creature->creatureData->flags & 1) != 0 || creature->typeId == 1;
    }

    bool isLivingCombatCreature(const dk2::CCreature *creature) {
        if (!creature || !creature->creatureData) return false;
        if (creature->f3C_health <= 0) return false;
        return !isWorker(creature);
    }

    int countLivingCombatCreatures(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->cplayer) return 0;
        int count = 0;
        for (dk2::CCreature *creature : safeOwnedCreatures(cp->cplayer)) {
            if (isLivingCombatCreature(creature)) ++count;
        }
        return count;
    }

    bool hasActiveThreat(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->cplayer) return false;
        // v29.0 A16-129b (Shadow-Gate Sweep!): Mirror collectHotPoints SSOT — DK2 leaves stale
        // respondToAttack[i]._threatLevel > 0 for thousands of ticks after combat ends (paralyzing
        // hasRealCombatImpl & dispatchSmartArenaTraining for 2,761t on M10_SK_FireAndWater!).
        PlayerTactics *thTactics = findTactics(cp);
        int visWT = 0, visHT = 0;
        const std::vector<uint8_t> *visTPtr = thTactics
                                              ? &getFairVisibilityGrid(cp, *thTactics, 3, 5, visWT, visHT)
                                              : nullptr;
        for (int i = 0; i < 3; ++i) {
            if (cp->respondToAttack[i]._threatLevel > 0) {
                uint16_t rx = cp->respondToAttack[i].x;
                uint16_t ry = cp->respondToAttack[i].y;
                if (visTPtr && visWT > 0 && visHT > 0
                    && countFairEnemyCombatNearTile(cp, *visTPtr, visWT, visHT, (int) rx, (int) ry, 8) <= 0) {
                    continue;
                }
                return true;
            }
        }
        return false;
    }

    /**
     * Distinguishes real external threats/fights from friendly sparring in CombatPit.
     * Returns true when base threats, siege alarm, or at least one owned creature
     * engaged outside friendly CombatPit sparring exist.
     * Note: cp->playersAttackedFlags is a long-lived strategic attack-intent bitmask,
     * NOT active combat — treating it as combat would starve Workshop, Library, Arena,
     * PeaceHeal and roster culling during every peaceful window after an attack plan starts.
     */
    bool hasRealCombatImpl(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->cplayer) return false;
        if (hasActiveThreat(cp)) return true;
        if (patch::smart_ai::isSiegeCombatAlarmActive(cp)) return true;
        if ((cp->flags & MCPF_FightGoingOn) == 0) return false;

        uint16_t cTag = (uint16_t) cp->cplayer->ownedCreature_first;
        for (int guard = 0; guard < 512 && cTag > 0; ++guard) {
            dk2::CCreature *c = (dk2::CCreature *) getSceneObjectSafe(cTag);
            if (!c) break;
            if (isRealCombatFighter(cp->cplayer, c)) return true;
            if (c->fC_playerNodeY == cTag) break;
            cTag = c->fC_playerNodeY;
        }
        return false;
    }

    bool isIdleCombatCreature(dk2::MyComputerPlayer *cp, dk2::CCreature *creature) {
        if (!cp || !cp->cplayer || !creature || !creature->creatureData) return false;
        if (!isLivingCombatCreature(creature)) return false;
        if ((creature->creatureData->flags & 0x4000) != 0) return false;
        if (creature->fun_4888C0_checkState()) return false;
        if (!creature->fun_45A6D0(0)) return false;
        if (creature->cstate.currentStateId == 51
            || creature->cstate.currentStateId == 52
            || creature->cstate.currentStateId == 193) return false;
        if (cp->cplayer->hasThingInHand(creature->f0_tagId)) return false;
        if (creature->fun_48F350()) return false;
        if (creature->isInBattleFlag != 0) return false;
        return true;
    }

    int countIdleCombatCreatures(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->cplayer) return 0;
        int count = 0;
        for (dk2::CCreature *creature : safeOwnedCreatures(cp->cplayer)) {
            if (isIdleCombatCreature(cp, creature)) ++count;
        }
        return count;
    }


    int collectHotPoints(dk2::MyComputerPlayer *cp, HotPoint *points, int capacity) {
        if (!cp || !cp->cplayer || !points || capacity <= 0) return 0;
        int count = 0;
        // v29.0 A16-129: DK2 leaves cp->respondToAttack[i]._threatLevel > 0 for thousands of ticks after a
        // skirmish ends (banning CombatPit for 2,700t on M10_SK_FireAndWater!). Validate strictly against
        // live visible hostile fighters (100% visGrid-only) before treating respondToAttack[i] as a live hotPoint!
        PlayerTactics *hpTactics = findTactics(cp);
        int visWH = 0, visHH = 0;
        const std::vector<uint8_t> *visHPtr = hpTactics
                                              ? &getFairVisibilityGrid(cp, *hpTactics, 3, 5, visWH, visHH)
                                              : nullptr;
        for (int i = 0; i < 3 && count < capacity; ++i) {
            if (cp->respondToAttack[i]._threatLevel > 0) {
                uint16_t rx = cp->respondToAttack[i].x;
                uint16_t ry = cp->respondToAttack[i].y;
                if (visHPtr && visWH > 0 && visHH > 0
                    && countFairEnemyCombatNearTile(cp, *visHPtr, visWH, visHH, (int) rx, (int) ry, 7) <= 0) {
                    continue;
                }
                points[count].x = rx;
                points[count].y = ry;
                ++count;
            }
        }
        // Own creatures that are already fighting mark the rest of the combat
        // zone. This also covers a fight that moved away from the last report.
        forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *creature) -> bool {
            if (count >= capacity) return false;
            if (!isLivingCombatCreature(creature)) return true;
            if (!isRealCombatFighter(cp->cplayer, creature)) return true;
            points[count].x = (uint16_t) (creature->f16_pos.x >> 12);
            points[count].y = (uint16_t) (creature->f16_pos.y >> 12);
            ++count;
            return true;
        });
        return count;
    }

    bool isNearAnyHotPoint(const dk2::CCreature *creature, const HotPoint *points, int count,
                           int radius) {
        if (!creature) return false;
        for (int i = 0; i < count; ++i) {
            if (isNearTile(creature, points[i].x, points[i].y, radius)) return true;
        }
        return false;
    }

    bool isTileNearAnyHotPoint(uint16_t tileX, uint16_t tileY, const HotPoint *points, int count,
                               int radius) {
        int64_t radiusSq = (int64_t) radius * radius;
        for (int i = 0; i < count; ++i) {
            int64_t deltaX = (int64_t) tileX - (int64_t) points[i].x;
            int64_t deltaY = (int64_t) tileY - (int64_t) points[i].y;
            if (deltaX * deltaX + deltaY * deltaY <= radiusSq) return true;
        }
        return false;
    }

    bool moveCreatureToTile(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                            uint16_t tileX, uint16_t tileY, const char *reason) {
        if (!cp || !cp->cplayer || !creature) return false;
        uint16_t origX = (uint16_t) std::max(0, (int) (creature->f16_pos.x >> 12));
        uint16_t origY = (uint16_t) std::max(0, (int) (creature->f16_pos.y >> 12));
        if (!pickUpCreature(cp, creature)) return false;
        bool moved = dropCreatureAt(cp, creature, tileX, tileY);
        if (!moved) {
            // v29.0 Stage 2 (#37): Immediately roll back to original tile / Heart so creature never stays stuck in hand!
            if (cp->cplayer->hasThingInHand(creature->f0_tagId)) {
                if (!dropCreatureAt(cp, creature, origX, origY)) {
                    if (dk2::Pos2us *h = cp->cplayer->getDungeonHeartPosition()) {
                        dropCreatureAt(cp, creature, h->x, h->y);
                    }
                }
            }
            uint32_t tick = cp->world ? cp->world->getGameTick() : 0u;
            aiLog("[smart_ai] %s: player=%d tick=%u creature tag %d could not be dropped at %d,%d",
                  reason, (int) cp->cplayer->f0_tagId, tick, creature->f0_tagId, (int) tileX, (int) tileY);
        }
        return moved;
    }

    void updateCounterattack(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        int window = patch::smart_ai::counterattackWindowTicks();
        bool optionEnabled = patch::smart_ai::counterattackAfterDefense();
        bool defenseDetected = false;
        int defenseTask = -1;

        for (int i = 0; i < 3; ++i) {
            int level = cp->respondToAttack[i]._threatLevel;
            if (!tactics.threatSeen[i]) {
                tactics.threatSeen[i] = true;
                tactics.lastThreatLevel[i] = level;
                continue;
            }
            int previous = tactics.lastThreatLevel[i];
            tactics.lastThreatLevel[i] = level;
            // A successful defense resets the pooled threat to exactly 0.
            // A negative value means the keeper is already in the retreat
            // phase, so it must not be treated as a counterattack opening.
            if (previous > 0 && level == 0) {
                defenseDetected = true;
                defenseTask = i;
            }
        }

        int living = countLivingCombatCreatures(cp);
        int minCreatures = patch::smart_ai::counterattackMinCreatures();
        int minArmyPercent = patch::smart_ai::counterattackMinArmyPercent();
        bool reserveHold = patch::smart_ai::reservePreserveActive(cp);
        // v27.0 Wave 1: Fix 73.7% CAD proactive-recovery aborts!
        //  1) Replace absolute `startLiving - 1` (which aborted 25-34 army 4P sieges on 2 cheap losses!)
        //     with percentage floor (>= 82% of startLiving, min 1 loss tolerance).
        //  2) Add 45-tick debounce on avgHpPct < 62 so frontline contact doesn't abort on tick 1
        //     before Burst-Heal fires!
        bool cadReopenReady = (tactics.lastCadEndTick == 0u || tick < tactics.lastCadEndTick
                               || (tick - tactics.lastCadEndTick) >= 90u);
        if (!tactics.counterattackActive || tactics.situation.avgHpPct >= 62) {
            tactics.cadLowHpSinceTick = 0u;
        } else if (tactics.cadLowHpSinceTick == 0u || tick < tactics.cadLowHpSinceTick) {
            tactics.cadLowHpSinceTick = tick;
        }
        bool cadHpHealthy = (tactics.situation.avgHpPct >= 62)
                            || (tactics.cadLowHpSinceTick != 0u
                                && tick >= tactics.cadLowHpSinceTick
                                && (tick - tactics.cadLowHpSinceTick) < 45u);
        int minHoldLiving = (tactics.counterattackStartLiving > 0)
                            ? std::min(tactics.counterattackStartLiving - 1,
                                       (tactics.counterattackStartLiving * 82) / 100)
                            : 0;
        bool healthyForCounter = tactics.counterattackActive
                                 ? (cadHpHealthy
                                    && tactics.counterattackStartLiving > 0
                                    && living >= minHoldLiving)
                                 : (tactics.situation.avgHpPct >= 72 && cadReopenReady);
        bool proactiveRecover = patch::smart_ai::smartProactiveStrategy()
                                && tactics.tempoState == PlayerTactics::TempoState::Recovering
                                && !healthyForCounter;

        // Army-loss guard: compare the current living combat army with the
        // size captured when the window opened. This is what stops a long
        // counterattack from consuming the whole defensive core.
        bool armyLoss = false;
        if (tactics.counterattackActive && minArmyPercent > 0
            && tactics.counterattackStartLiving > 0
            && (int64_t) living * 100
               < (int64_t) tactics.counterattackStartLiving * minArmyPercent) {
            armyLoss = true;
        }
        bool armyTooSmall = living < minCreatures;

        int cadPlayerId = cp->cplayer ? (int) cp->cplayer->f0_tagId : 0;
        if (optionEnabled && defenseDetected && !armyLoss && !armyTooSmall && !reserveHold && !proactiveRecover) {
            if (!tactics.counterattackActive) {
                tactics.counterattackActive = true;
                tactics.counterattackStartTick = tick;
                tactics.counterattackEndTick = tick + (uint32_t) window;
                tactics.counterattackStartLiving = living;
                tactics.lastCadExtLogTick = tick;
                aiLog("[smart_ai] counterattack-after-defense: player=%d tick=%u window started "
                      "for %d ticks (task=%d, threat reset, livingCombat=%d, "
                      "minCreatures=%d, minArmyPercent=%d)",
                      cadPlayerId, tick, window, defenseTask, living, minCreatures, minArmyPercent);
            } else if ((int32_t) (tick + (uint32_t) window - tactics.counterattackEndTick) > 0) {
                tactics.counterattackEndTick = tick + (uint32_t) window;
                // v26.0 Wave 4H-A (#65): Throttle window-extended logs (300t) & include player=%d!
                if (tactics.lastCadExtLogTick == 0u || tick < tactics.lastCadExtLogTick
                    || (tick - tactics.lastCadExtLogTick) >= 300u) {
                    tactics.lastCadExtLogTick = tick;
                    aiLog("[smart_ai] counterattack-after-defense: player=%d tick=%u window extended until %u "
                          "(task=%d, livingCombat=%d, startCombat=%d, "
                          "minCreatures=%d, minArmyPercent=%d)",
                          cadPlayerId, tick, tactics.counterattackEndTick, defenseTask, living,
                          tactics.counterattackStartLiving, minCreatures, minArmyPercent);
                }
            }
        } else if (optionEnabled && defenseDetected && (reserveHold || proactiveRecover)
                   && !armyLoss && !armyTooSmall && !tactics.counterattackActive) {
            if (tactics.lastCadExtLogTick == 0u || tick < tactics.lastCadExtLogTick
                || (tick - tactics.lastCadExtLogTick) >= 300u) {
                tactics.lastCadExtLogTick = tick;
                aiLog("[smart_ai] counterattack-after-defense: player=%d tick=%u window blocked by %s (task=%d, livingCombat=%d)",
                      cadPlayerId, tick,
                      proactiveRecover ? "proactive recovery" : "reserve guard",
                      defenseTask, living);
            }
        }

        if (tactics.counterattackActive) {
            bool expired = (int32_t) (tick - tactics.counterattackEndTick) >= 0;
            if (expired || !optionEnabled || armyTooSmall || armyLoss || reserveHold || proactiveRecover) {
                const char *reason = !optionEnabled ? "disabled"
                                     : expired ? "expired"
                                     : armyLoss ? "army-loss"
                                     : armyTooSmall ? "below-min-creatures"
                                     : proactiveRecover ? "proactive-recovery"
                                     : "reserve-low-army";
                aiLog("[smart_ai] counterattack-after-defense: player=%d tick=%u window ended "
                      "(started=%u, duration=%u, activeThreat=%d, reason=%s, "
                      "livingCombat=%d, startCombat=%d, minCreatures=%d, "
                      "minArmyPercent=%d, reserveMin=%d, reserveGuard=%d)",
                      cadPlayerId, tick, tactics.counterattackStartTick,
                      tick - tactics.counterattackStartTick,
                      (int) hasActiveThreat(cp), reason, living,
                      tactics.counterattackStartLiving, minCreatures, minArmyPercent,
                      patch::smart_ai::reserveMinCreatures(), (int) reserveHold);
                tactics.counterattackActive = false;
                tactics.lastCadEndTick = tick;
            }
        }
    }

    void recordDigDangerZone(PlayerTactics &tactics, int x, int y, uint32_t tick, uint32_t duration) {
        if (x <= 0 || y <= 0) return;
        uint32_t expiry = tick + duration;
        for (int i = 0; i < 8; ++i) {
            auto &z = tactics.digDangerZones[i];
            if (z.untilTick > tick && std::abs((int) z.x - x) <= 5 && std::abs((int) z.y - y) <= 5) {
                z.x = (uint16_t) x;
                z.y = (uint16_t) y;
                z.untilTick = std::max(z.untilTick, expiry);
                return;
            }
        }
        auto &slot = tactics.digDangerZones[tactics.digDangerNext & 7u];
        tactics.digDangerNext = (uint8_t) ((tactics.digDangerNext + 1u) & 7u);
        slot.x = (uint16_t) x;
        slot.y = (uint16_t) y;
        slot.untilTick = expiry;
    }

    bool isTileInDigDangerZone(const PlayerTactics &tactics, int x, int y, uint32_t tick, int radius) {
        int rSq = radius * radius;
        for (int i = 0; i < 8; ++i) {
            const auto &z = tactics.digDangerZones[i];
            if (z.untilTick == 0u || tick >= z.untilTick) continue;
            int dx = x - (int) z.x;
            int dy = y - (int) z.y;
            if (dx * dx + dy * dy <= rSq) return true;
        }
        return false;
    }

    int untagDigTasksNearPoint(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                               int cx, int cy, int radius, uint32_t tick) {
        if (!cp || !cp->cplayer || !cp->world || !cp->cplayer->taskStack) return 0;
        // v29.0 A12-5: 4-slot spatial/temporal dedup (cheb<=3 && dt<30t) kills dt=0 same-point untag bursts!
        for (int ui = 0; ui < 4; ++ui) {
            const auto &u = tactics.lastUntagSpots[ui];
            if (u.tick > 0u && tick >= u.tick && (tick - u.tick) < 30u
                && std::max(std::abs((int) u.x - cx), std::abs((int) u.y - cy)) <= 3) {
                return 0;
            }
        }
        dk2::MyTaskStack *ts = cp->cplayer->taskStack;
        int rSq = radius * radius;
        std::vector<uint32_t> toUntag;
        uint16_t myTag = cp->cplayer->f0_tagId;
        dk2::Pos2us *uHeart = cp->cplayer->getDungeonHeartPosition();
        int uVisW = 0, uVisH = 0;
        const std::vector<uint8_t> *uVisPtr = nullptr;
        for (uint32_t listIdx = 1u; listIdx <= 2u; ++listIdx) {
            if (ts->numberInTaskList[listIdx] == 0) continue;
            dk2::MyTask task{};
            if (ts->getTaskByListHeadIdx(listIdx, (char *) &task)) {
                for (int guard = 0; guard < 256; ++guard) {
                    int dx = (int) task.positionX - cx;
                    int dy = (int) task.positionY - cy;
                    if (dx * dx + dy * dy <= rSq) {
                        // v29.0 A10-11 + A7-6: Never untag safe rear Gems within r<=12 of our Heart when
                        // enemies(r=5) == 0 AND not inside any active firingZone!
                        bool protectRearGem = false;
                        bool inBoundsT = cp->world->v_testCoordsInBounds_509090((uint32_t) task.positionX,
                                                                                (uint32_t) task.positionY) != 0;
                        dk2::MyMapElement *gme = inBoundsT
                                                 ? cp->world->v_getMapElem((int) task.positionX, (int) task.positionY)
                                                 : nullptr;
                        if (listIdx == 2u && uHeart && gme) {
                            if (gme->arr6DA4A8_idx == kTerrainGems
                                && std::max(std::abs((int) task.positionX - (int) uHeart->x),
                                            std::abs((int) task.positionY - (int) uHeart->y)) <= 12
                                && !isTileOrWorkPosInFiringZone(tactics, (int) task.positionX, (int) task.positionY, tick)) {
                                if (!uVisPtr) uVisPtr = &getFairVisibilityGrid(cp, tactics, 3, 5, uVisW, uVisH);
                                if (countFairEnemyCombatNearTile(cp, *uVisPtr, uVisW, uVisH,
                                                                 (int) task.positionX, (int) task.positionY, 5) == 0) {
                                    protectRearGem = true;
                                }
                            }
                        }
                        // v30.0 Wave E16c-5: Protect intentional assault breach digs (taskList[1] ONLY, never gold!)
                        // on enemy ReinforcedWall or during offensive CTA when covered by >=4 allies & 0 enemies in r<=2!
                        bool protectAssaultBreach = false;
                        if (listIdx == 1u && inBoundsT) {
                            bool isEnemyWallDig = (gme && gme->arr6DA4A8_idx == kTerrainReinforcedWall
                                                   && (uint16_t) (gme->_playerIdFFF & 0x0FFFu) != myTag);
                            bool isOffCtaDig = (tactics.fairCtaActive && !tactics.fairCtaIsDefense);
                            if ((isEnemyWallDig || isOffCtaDig)
                                && countOwnCombatNearTile(cp, (int) task.positionX, (int) task.positionY, 8) >= 4) {
                                if (!uVisPtr) uVisPtr = &getFairVisibilityGrid(cp, tactics, 3, 5, uVisW, uVisH);
                                if (countFairEnemyCombatNearTile(cp, *uVisPtr, uVisW, uVisH,
                                                                 (int) task.positionX, (int) task.positionY, 2) == 0) {
                                    protectAssaultBreach = true;
                                }
                            }
                        }
                        if (!protectRearGem && !protectAssaultBreach) {
                            uint32_t packed = ((uint32_t) task.positionY << 16) | (uint32_t) task.positionX;
                            toUntag.push_back(packed);
                        }
                    }
                    if (!ts->getTaskByIdx(task.id, &task)) break;
                }
            }
        }
        int cleared = 0;
        for (uint32_t packed : toUntag) {
            dk2::GameAction act{};
            act.data1 = packed;
            act.data2 = packed;
            act.data3 = 0;
            act.actionKind = 41;
            act.playerTagId = myTag;
            if (cp->world->callActionHandler(&act) != 0) {
                ++cleared;
            }
        }
        if (cleared > 0) {
            tactics.lastUntagSpots[tactics.lastUntagSpotNext & 3u] = {(int16_t) cx, (int16_t) cy, tick};
            tactics.lastUntagSpotNext = (uint8_t) ((tactics.lastUntagSpotNext + 1u) & 3u);
            tactics.digDangerUntagged += cleared;
            // v29.0 A11-3: Record digDangerZone (600t) so vanilla/nearby-gold-mine/gem-ring stop re-tagging at 20Hz!
            recordDigDangerZone(tactics, cx, cy, tick, 600u);
            aiLog("[smart_ai] imp-danger-untag: player=%d tick=%u cleared %d dig/gold task(s) near (%d,%d) r=%d (total=%d)",
                  (int) myTag, tick, cleared, cx, cy, radius, tactics.digDangerUntagged);

            // v31.0 Wave N1-2 (Cascade Local Tail-Prune, dt=0t async GameAction(41) safe!):
            // callActionHandler(41) executes asynchronously on the next action pass, so tiles in `toUntag`
            // are STILL in taskList[1] on this tick! Collect nearby taskList[1] tiles (<=8t from untagged
            // area, NEVER touching taskList[2] gold veins!), run a tiny local connectivity BFS excluding
            // `toUntag` against cached getHeartConnectedGrid(cp, true), collect cut-off tail first, then untag!
            int wT = cp->world->v_getCMapWidth_508FA0();
            int hT = cp->world->v_getCMapHeight_508FB0();
            if (wT > 4 && hT > 4 && wT <= 512 && hT <= 512 && ts->numberInTaskList[1] > 0u) {
                const std::vector<uint8_t> *hcGrid = getHeartConnectedGrid(cp, true);
                if (hcGrid && hcGrid->size() == (size_t) (wT * hT)) {
                    int tailWin = radius + 8;
                    struct LocalDigTile { uint16_t x; uint16_t y; bool anchored; bool visited; };
                    std::vector<LocalDigTile> localDigs;
                    localDigs.reserve(64);
                    auto isInUntag = [&](uint32_t pk) -> bool {
                        for (uint32_t u : toUntag) {
                            if (u == pk) return true;
                        }
                        return false;
                    };
                    dk2::MyTask lt{};
                    if (ts->getTaskByListHeadIdx(1u, (char *) &lt)) {
                        for (int guard = 0; guard < 256; ++guard) {
                            uint32_t pk = ((uint32_t) lt.positionY << 16) | (uint32_t) lt.positionX;
                            if (!isInUntag(pk)
                                && lt.positionX >= 1u && lt.positionY >= 1u
                                && (int) lt.positionX < wT - 1 && (int) lt.positionY < hT - 1) {
                                int ch = std::max(std::abs((int) lt.positionX - cx),
                                                  std::abs((int) lt.positionY - cy));
                                if (ch <= tailWin) {
                                    bool isAnchor = (ch > tailWin - 1);  // boundary tile may connect outside window
                                    constexpr int kTD4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                                    for (int d = 0; d < 4 && !isAnchor; ++d) {
                                        int nx = (int) lt.positionX + kTD4[d][0];
                                        int ny = (int) lt.positionY + kTD4[d][1];
                                        size_t nIdx = (size_t) ny * (size_t) wT + (size_t) nx;
                                        if ((*hcGrid)[nIdx] != 0u) {
                                            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                                            if (nme && isImpWalkableFloorOrBridge(cp->world, nme)) {
                                                isAnchor = true;
                                            }
                                        }
                                    }
                                    localDigs.push_back({lt.positionX, lt.positionY, isAnchor, isAnchor});
                                }
                            }
                            if (!ts->getTaskByIdx(lt.id, &lt)) break;
                        }
                    }
                    if (!localDigs.empty()) {
                        std::vector<size_t> bfsIdx;
                        bfsIdx.reserve(localDigs.size());
                        for (size_t li = 0; li < localDigs.size(); ++li) {
                            if (localDigs[li].visited) bfsIdx.push_back(li);
                        }
                        for (size_t qh = 0; qh < bfsIdx.size(); ++qh) {
                            const LocalDigTile &curT = localDigs[bfsIdx[qh]];
                            for (size_t lj = 0; lj < localDigs.size(); ++lj) {
                                if (localDigs[lj].visited) continue;
                                int md = std::abs((int) localDigs[lj].x - (int) curT.x)
                                         + std::abs((int) localDigs[lj].y - (int) curT.y);
                                if (md == 1) {
                                    localDigs[lj].visited = true;
                                    bfsIdx.push_back(lj);
                                }
                            }
                        }
                        std::vector<uint32_t> tailToUntag;
                        for (const LocalDigTile &ld : localDigs) {
                            if (ld.visited) continue;
                            bool nearUntagged = false;
                            for (uint32_t u : toUntag) {
                                int ux = (int) (u & 0xFFFFu);
                                int uy = (int) (u >> 16);
                                if (std::max(std::abs((int) ld.x - ux), std::abs((int) ld.y - uy)) <= 8) {
                                    nearUntagged = true;
                                    break;
                                }
                            }
                            if (nearUntagged) {
                                tailToUntag.push_back(((uint32_t) ld.y << 16) | (uint32_t) ld.x);
                            }
                        }
                        int tailCleared = 0;
                        for (uint32_t tpk : tailToUntag) {
                            dk2::GameAction tact{};
                            tact.data1 = tpk;
                            tact.data2 = tpk;
                            tact.data3 = 0;
                            tact.actionKind = 41;
                            tact.playerTagId = myTag;
                            if (cp->world->callActionHandler(&tact) != 0) {
                                ++tailCleared;
                                toUntag.push_back(tpk);
                            }
                        }
                        if (tailCleared > 0) {
                            tactics.digDangerUntagged += tailCleared;
                            aiLog("[smart_ai] imp-danger-untag: player=%d tick=%u cascaded %d cut-off tail tile(s) near (%d,%d) [N1-tail-prune]",
                                  (int) myTag, tick, tailCleared, cx, cy);
                        }
                    }
                }
            }
            // v28.0 Phase F11 (#63) + v31.0 Wave N1-2: Pass `toUntag` so same-tick orphan prune excludes async-queued removals!
            pruneOrphanedDigTasks(cp, tactics, tick, false, &toUntag);
        }
        return cleared;
    }

    void evacuateImps(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!patch::smart_ai::impEvacuateOnThreat()) return;
        if (!cp || !cp->cplayer) return;
        if (!hasActiveThreat(cp)) return;

        if (!g_aiState.impEvacEnabledLogged) {
            aiLog("[smart_ai] imp-evacuate-on-threat enabled: radius=%d, maxMoves=%d, interval=%d ticks, "
                  "heartSafeRadius=%d, heartDangerRadius=%d, workerCooldown=%d ticks",
                  patch::smart_ai::impEvacuateRadius(),
                  patch::smart_ai::impEvacuateMaxMoves(),
                  patch::smart_ai::impEvacuateInterval(),
                  patch::smart_ai::impEvacuateHeartSafeRadius(),
                  patch::smart_ai::impEvacuateHeartDangerRadius(),
                  patch::smart_ai::impEvacuateWorkerCooldown());
            g_aiState.impEvacEnabledLogged = true;
        }

        int interval = patch::smart_ai::impEvacuateInterval();
        if (tactics.impEvacAttempted
            && (int32_t) (tick - tactics.lastImpEvacTick) < interval) {
            return;
        }
        tactics.impEvacAttempted = true;
        tactics.lastImpEvacTick = tick;

        HotPoint points[11];
        int pointCount = collectHotPoints(cp, points, (int) (sizeof(points) / sizeof(points[0])));
        if (pointCount <= 0) return;

        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart) return;

        int radius = patch::smart_ai::impEvacuateRadius();
        int maxMoves = patch::smart_ai::impEvacuateMaxMoves();
        int heartSafeRadius = patch::smart_ai::impEvacuateHeartSafeRadius();
        int heartDangerRadius = patch::smart_ai::impEvacuateHeartDangerRadius();
        int workerCooldown = patch::smart_ai::impEvacuateWorkerCooldown();
        int workersNear = 0;
        int moved = 0;
        int skippedHeartSafe = 0;
        int skippedRecent = 0;

        // If the heart itself is already inside a threat or combat zone,
        // moving a worker to the heart tile cannot make it safer. Skip the
        // whole attempt instead of producing "moved from 81,16 to 81,16"
        // churn and pointless pickups.
        if (isTileNearAnyHotPoint(heart->x, heart->y, points, pointCount, heartDangerRadius)) {
            if (shouldLogImpEvacSkip(tactics, tick)) {
                aiLog("[smart_ai] imp evacuation skipped: player=%d tick=%u dungeon heart %d,%d is within %d tiles "
                      "of an active threat/combat zone",
                      (int) cp->cplayer->f0_tagId, tick, (int) heart->x, (int) heart->y, heartDangerRadius);
            }
            return;
        }

        // v26.0 Wave 4G (#48) + Wave 4H-A (#60/#65): Lazy-init fair visibility grid ONLY on first hot Imp
        // passing isNearAnyHotPoint (zero wasted visGrid work on quiet ticks!), protect prisoner-dragging Imps,
        // skip false evacuations of healthy Imps (hp >= 85%) with 0 visible enemies in r <= 5, and include player=%d!
        int visWE = 0, visHE = 0;
        const std::vector<uint8_t> *visEvacPtr = nullptr;
        bool shouldLogEvac = !tactics.impEvacLogged
                             || tick < tactics.lastImpEvacLogTick
                             || (int32_t) (tick - tactics.lastImpEvacLogTick) >= 300;
        int evacPlayerId = (int) cp->cplayer->f0_tagId;

        // Collect candidates first and move them only after the list walk has
        // finished. Picking a creature up can relink the owned-creature list,
        // so walking it while moving would risk a skipped node or a loop.
        dk2::CCreature *nearWorkers[64];
        int nearWorkerCount = 0;
        for (dk2::CCreature *creature : safeOwnedCreatures(cp->cplayer)) {
            if (!isWorker(creature)) continue;
            if (creature->f3C_health <= 0) continue;
            if (!creature->_belongsTo(cp->cplayer->f0_tagId)) continue;
            if (cp->cplayer->hasThingInHand(creature->f0_tagId)) continue;
            if (creature->cstate.currentStateId == 51
                || creature->cstate.currentStateId == 52
                || creature->cstate.currentStateId == 193) continue;
            int impHpPct = patch::smart_ai::creatureHealthPercent(creature);
            // Never interrupt an Imp actively dragging a captured prisoner to Prison while healthy!
            if (creature->draggingId != 0 && impHpPct >= 50) continue;
            if (!isNearAnyHotPoint(creature, points, pointCount, radius)) continue;

            int workerX = (int) (creature->f16_pos.x >> 12);
            int workerY = (int) (creature->f16_pos.y >> 12);
            if (impHpPct >= 85) {
                if (!visEvacPtr) {
                    visEvacPtr = &getFairVisibilityGrid(cp, tactics, 3, 5, visWE, visHE);
                }
                if (countFairEnemyCombatNearTile(cp, *visEvacPtr, visWE, visHE, workerX, workerY, 5) == 0) {
                    continue;
                }
            }

            // v28.0 Phase F3 + v30.0 Wave E14-5: Protect Imps actively dragging OR on 210u rescue/prisoner-haul
            // strictly when (draggingId != 0 || ihp >= 75); wounded Imps (<= 50% HP) ALWAYS evacuate immediately!
            int evacImpHp = creatureHealthPercent(creature);
            if (creature->draggingId != 0 && evacImpHp > 45) {
                continue;
            }
            {
                uint32_t haulShieldWin = (creature->draggingId != 0 || evacImpHp >= 75) ? 210u : 90u;
                bool onRescueMission = false;
                for (const RecentImpMove &rm : tactics.rescueImpCooldowns) {
                    if (rm.used && rm.tag == creature->f0_tagId && tick >= rm.tick && (tick - rm.tick) < haulShieldWin) {
                        onRescueMission = true;
                        break;
                    }
                }
                if (!onRescueMission) {
                    for (const RecentImpMove &rm : tactics.prisonerImpCooldowns) {
                        if (rm.used && rm.tag == creature->f0_tagId && tick >= rm.tick && (tick - rm.tick) < haulShieldWin) {
                            onRescueMission = true;
                            break;
                        }
                    }
                }
                if (onRescueMission && evacImpHp > 50) {
                    if (tactics.lastE14HaulShieldLogTick == 0u || tick < tactics.lastE14HaulShieldLogTick
                        || (tick - tactics.lastE14HaulShieldLogTick) >= 240u) {
                        tactics.lastE14HaulShieldLogTick = tick;
                        aiLog("[smart_ai] e14-haul-shield: player=%d tick=%u src=evacuateImps imp=%d hp=%d%% drag=%u win=%ut [e14-haul-shield]",
                              cp->cplayer ? (int) cp->cplayer->f0_tagId : 0, tick, (int) creature->f0_tagId, evacImpHp, (unsigned) creature->draggingId, haulShieldWin);
                    }
                    continue;
                }
            }
            ++workersNear;

            bool atHeart = workerX == (int) heart->x && workerY == (int) heart->y;
            if (atHeart || isNearTile(creature, heart->x, heart->y, heartSafeRadius)) {
                ++skippedHeartSafe;
                continue;
            }
            if (wasRecentlyImpMoved(tactics, creature->f0_tagId, tick, workerCooldown)
                || wasTagOnCooldown(tactics.selfPreserveCooldowns, 32, creature->f0_tagId, tick, 120u)
                || (creature->f0_tagId == tactics.lastImpDecoyTag && tick < tactics.lastImpDecoyProtectUntil)) {
                ++skippedRecent;
                continue;
            }
            if (nearWorkerCount < (int) (sizeof(nearWorkers) / sizeof(nearWorkers[0]))) {
                nearWorkers[nearWorkerCount++] = creature;
            }
        }

        int evacClusterX[4] = {}, evacClusterY[4] = {};
        int evacClusterCnt = 0;
        for (int i = 0; i < nearWorkerCount && moved < maxMoves; ++i) {
            dk2::CCreature *creature = nearWorkers[i];
            if (!creature || creature->f3C_health <= 0) continue;
            if (cp->cplayer->hasThingInHand(creature->f0_tagId)) continue;
            if (wasRecentlyImpMoved(tactics, creature->f0_tagId, tick, workerCooldown)) {
                ++skippedRecent;
                continue;
            }
            int fromX = (int) (creature->f16_pos.x >> 12);
            int fromY = (int) (creature->f16_pos.y >> 12);
            bool movedOk = moveCreatureToTile(cp, creature, heart->x, heart->y, "imp evacuation");
            rememberImpMove(tactics, creature->f0_tagId, tick, movedOk, workerCooldown);
            if (movedOk) {
                recordTagCooldown(tactics.selfPreserveCooldowns, 32,
                                  tactics.selfPreserveCooldownNext, creature->f0_tagId, tick, true);
                ++moved;
                if (shouldLogEvac) {
                    aiLog("[smart_ai] imp evacuation: player=%d tick=%u worker tag %d moved from %d,%d to heart %d,%d",
                          evacPlayerId, tick, creature->f0_tagId,
                          fromX, fromY,
                          (int) heart->x, (int) heart->y);
                }
                if (patch::smart_ai::smartImpDangerUntag()) {
                    int hdx = fromX - (int) heart->x;
                    int hdy = fromY - (int) heart->y;
                    if (hdx * hdx + hdy * hdy > 5 * 5) {
                        bool dupCluster = false;
                        for (int ci = 0; ci < evacClusterCnt; ++ci) {
                            if (std::max(std::abs(evacClusterX[ci] - fromX), std::abs(evacClusterY[ci] - fromY)) <= 3) {
                                dupCluster = true;
                                break;
                            }
                        }
                        if (!dupCluster && evacClusterCnt < 4) {
                            evacClusterX[evacClusterCnt] = fromX;
                            evacClusterY[evacClusterCnt] = fromY;
                            ++evacClusterCnt;
                        }
                    }
                }
            }
        }
        // v29.0 A12-5: Call untagDigTasksNearPoint ONCE per distinct evacuation cluster (up to 4 fronts)!
        for (int ci = 0; ci < evacClusterCnt; ++ci) {
            recordDigDangerZone(tactics, evacClusterX[ci], evacClusterY[ci], tick, 720u);
            untagDigTasksNearPoint(cp, tactics, evacClusterX[ci], evacClusterY[ci], 6, tick);
        }

        if (workersNear > 0 && shouldLogEvac) {
            tactics.impEvacLogged = true;
            tactics.lastImpEvacLogTick = tick;
            aiLog("[smart_ai] imp evacuation: player=%d tick=%u threats=%d radius=%d "
                  "workersNear=%d moved=%d heartSafe=%d recent=%d heart=%d,%d",
                  evacPlayerId, tick, pointCount, radius, workersNear, moved,
                  skippedHeartSafe, skippedRecent,
                  (int) heart->x, (int) heart->y);
        }
    }
}

bool patch::smart_ai::enabled() {
    if (!o_enabled.get()) return false;
    if (patch::original_compatible::enable) return false;
    if (patch::ai_sandbox::isCurrentPlayerForcedVanilla()) return false;
    if (!o_multiplayer.get() && dk2::MyResources_instance.gameCfg.useFe_playMode == 3) return false;
    return true;
}

bool patch::smart_ai::multiplayerEnabled() {
    return o_multiplayer.get();
}

bool patch::smart_ai::isActiveComputerPlayer(const dk2::CPlayer *player) {
    return player != nullptr && player->computerPlayerOn != 0 && player->pComputerPlayer != nullptr;
}

bool patch::smart_ai::isHumanControlledPlayer(const dk2::CPlayer *player) {
    return player != nullptr && player->computerPlayerOn == 0;
}

void patch::smart_ai::emitMatchEndSummary(uint32_t deadPlayerTagMask) {
    if (g_aiState.matchEndSummaryLogged || !g_aiState.matchStarted
        || g_aiState.lastObservedWorldTick < 600u || g_aiState.tactics.empty()) {
        return;
    }
    g_aiState.matchEndSummaryLogged = true;
    uint32_t endTick = g_aiState.lastObservedWorldTick;
    for (const PlayerTactics &t : g_aiState.tactics) {
        if (t.summaryPlayerTag == 0u) continue;
        int finalHeartPct = t.lastSummaryHeartHpPct;
        if (t.summaryPlayerTag < 32u && (deadPlayerTagMask & (1u << (unsigned) t.summaryPlayerTag)) != 0u) {
            finalHeartPct = 0;
        }
        aiLog("[smart_ai] MATCH_END_SUMMARY tick=%u player=%u arch=%s heart=%d%% army=%d avgLv=%.1f "
              "kills=%d loss=%d conv=%d cg=%d horny=%d",
              endTick, (unsigned) t.summaryPlayerTag, keeperArchetypeName(t.archetype),
              finalHeartPct, t.lastSummaryArmy, t.lastSummaryAvgLv10 / 10.0,
              t.lastSummaryKills, t.totalArmyLosses, t.lastSummaryConv,
              t.createGoldCastCount, t.hornyCastCount);
    }
    flushAiLogs();
}

void patch::smart_ai::reset() {
    emitMatchEndSummary();
    patch::ai_sandbox::reset();
    if (!g_aiState.tuned.empty() || !g_aiState.tactics.empty()) {
        aiLog("[smart_ai] state reset on new game: %d tuned players and %d tactical states dropped",
              (int) g_aiState.tuned.size(), (int) g_aiState.tactics.size());
    }
    clearAllAiState(std::wstring());
    endMatchLogFile();
}

void patch::smart_ai::onMatchStart(dk2::CWorld *world, bool isLoadedSave, const char *savePath) {
    emitMatchEndSummary();
    std::wstring currentMap;
    if (dk2::MyResources_instance.gameCfg.levelName) {
        currentMap = dk2::MyResources_instance.gameCfg.levelName;
    }
    // v30.0 Wave E16-P1-11: Preserve post-loadLevel g_aiState.tuned entries belonging to the same world!
    std::vector<TunedPlayer> preservedTuned;
    if (world) {
        for (const TunedPlayer &entry : g_aiState.tuned) {
            if (entry.cp && entry.cp->world == world) {
                preservedTuned.push_back(entry);
            }
        }
    }
    clearAllAiState(currentMap);
    if (!preservedTuned.empty()) {
        g_aiState.tuned = std::move(preservedTuned);
    }
    if (!enabled()) {
        endMatchLogFile();
        return;
    }
    g_aiState.matchStarted = (!currentMap.empty() && currentMap != L"FrontEnd3DLevel");
    g_aiState.lastWorldPtr = world;
    g_aiState.lastObservedWorldTick = world ? world->getGameTick() : 0u;
    beginMatchLogFile(currentMap, isLoadedSave, savePath);
    int playMode = (int) dk2::MyResources_instance.gameCfg.useFe_playMode;
    // v29.0 A16-112 + v30.0 Wave E15-P2-4: Unified Ded_AI_v30.0 version banner!
    aiLog("[smart_ai] match-start: version=Ded_AI_v30.0 (%s %s) map=%ls playMode=%d loadedSave=%d save=%s tick=%u entropy=%u (worldSeed=%u) "
          "cfg=(doors=%d traps=%d heroes=%d brief=%d arenaSep=%d compat=%d truce=%d spec=%d)",
          __DATE__, __TIME__, currentMap.c_str(), playMode, (int) isLoadedSave,
          (savePath && savePath[0]) ? savePath : "-",
          world ? world->getGameTick() : 0u,
          g_aiState.matchEntropy, world ? world->gameSeed : 0u,
          (int) o_enable_doors.get(), (int) o_enable_traps.get(), (int) o_living_heroes.get(),
          (int) o_fair_static_map_briefing.get(), (int) o_arena_separate_roles.get(),
          (int) patch::original_compatible::enable, o_peace_truce_ticks.get(),
          (int) patch::live_hud::isSpectatorModeActive());
    flushAiLogs();
}

void patch::smart_ai::onSaveGame(dk2::CWorld *world, const char *savePath) {
    if (!enabled()) return;
    std::wstring currentMap = g_aiState.mapName;
    if (currentMap.empty() && dk2::MyResources_instance.gameCfg.levelName) {
        currentMap = dk2::MyResources_instance.gameCfg.levelName;
    }
    uint32_t tick = world ? world->getGameTick() : 0u;
    noteMatchLogSaved(savePath, currentMap, tick);
}

void patch::smart_ai::onLoadGame(dk2::CWorld *world, const char *savePath) {
    std::wstring currentMap;
    if (dk2::MyResources_instance.gameCfg.levelName) {
        currentMap = dk2::MyResources_instance.gameCfg.levelName;
    }
    clearAllAiState(currentMap);
    if (!enabled()) {
        endMatchLogFile();
        return;
    }
    // v30.0 Wave E5-1 (BUG-S2-01): Keep matchStarted alive after in-game Load Save so archetypes,
    // Phase-2 specialization & MATCH_END_SUMMARY work cleanly after reload!
    if (world != nullptr && dk2::MyResources_instance.gameCfg.useFe_playMode != 0
        && !currentMap.empty() && currentMap != L"FrontEnd3DLevel") {
        g_aiState.matchStarted = true;
    }
    g_aiState.lastWorldPtr = world;
    g_aiState.lastObservedWorldTick = world ? world->getGameTick() : 0u;
    beginMatchLogFile(currentMap, true, savePath);
    aiLog("[smart_ai] === GAME LOADED (in-game): version=Ded_AI_v30.0 (%s %s) save=%s map=%ls tick=%u ===",
          __DATE__, __TIME__,
          (savePath && savePath[0]) ? savePath : "-",
          currentMap.c_str(),
          world ? world->getGameTick() : 0u);
    flushAiLogs();
}

void patch::smart_ai::apply(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !cp || !cp->cplayer) return;
    syncMapState();

    auto it = std::find_if(g_aiState.tuned.begin(), g_aiState.tuned.end(),
                           [cp](const TunedPlayer &entry) { return entry.cp == cp; });
    if (it == g_aiState.tuned.end()) {
        TunedPlayer entry;
        entry.cp = cp;
        entry.tendancySpeed = cp->tendancySpeed;
        entry.maximumImps = cp->maximumImps;
        entry.tilesPerImpRatio = cp->tilesPerImpRatio;
        entry.defaultRoomSize = cp->defaultRoomSize;
        entry.buildFlags = cp->buildFlags;
        entry.flags2 = cp->flags2;
        g_aiState.tuned.push_back(entry);
        it = g_aiState.tuned.end() - 1;
    }
    const TunedPlayer &original = *it;

    int profile = std::clamp(o_profile.get(), 0, 2);
    int speedBonus = o_speed_bonus.get();
    int impBonus = o_imp_bonus.get();
    int areaDivisor = o_imp_area_divisor.get();
    int creatureSkill = o_creature_skill.get();
    int keeperSpells = o_keeper_spells.get();

    switch (profile) {
    case 1:  // economy: faster development and more imps
        speedBonus = std::max(speedBonus, 1);
        impBonus = std::max(impBonus, 4);
        if (areaDivisor <= 0) {
            areaDivisor = std::max(1, (int) original.tilesPerImpRatio * 3 / 4);
        }
        break;
    case 2:  // aggressive: faster reaction, better fighters, keeper spells
        speedBonus = std::max(speedBonus, 1);
        impBonus = std::max(impBonus, 2);
        if (creatureSkill <= 0) creatureSkill = 10;
        if (keeperSpells < 0) keeperSpells = 5;
        break;
    default:  // custom
        break;
    }

    uint8_t newSpeed = clampUnsignedByte((int) original.tendancySpeed + speedBonus, 1);
    uint8_t newImps = clampUnsignedByte((int) original.maximumImps + impBonus, 1);
    uint8_t newArea = areaDivisor > 0 ? clampUnsignedByte(areaDivisor, 1) : original.tilesPerImpRatio;

    uint32_t newBuildFlags = original.buildFlags;
    if (creatureSkill > 0) {
        uint32_t skill = (uint32_t) std::clamp(creatureSkill, 1, 15);
        newBuildFlags = (newBuildFlags & ~MCPBF_IACreatureSkillLevel)
                        | (skill << 19) & MCPBF_IACreatureSkillLevel;
    }

    uint32_t newFlags2 = original.flags2;
    if (keeperSpells >= 0) {
        uint32_t spells = (uint32_t) std::clamp(keeperSpells, 0, 7);
        newFlags2 = (newFlags2 & ~MCPF2_UseKeeperSpells)
                    | (spells & MCPF2_UseKeeperSpells);
    }

    // v15.0 Phase 2 (Safety Contract #8): normalize numeric thresholds across stock aiLevel (0..7)
    // so low/eccentric map aiLevels (e.g. aiLevel=1) do not throttle imps, CTA duration, or Sight of Evil.
    if (newImps < 10u) newImps = 10u;
    if (keeperSpells < 0 && (newFlags2 & MCPF2_UseKeeperSpells) < 4u) {
        newFlags2 = (newFlags2 & ~MCPF2_UseKeeperSpells) | 5u;
    }
    if ((newFlags2 & MCPF2_UseSightOfEvil) == 0u) {
        newFlags2 |= (1u << 20);
    }
    if (cp->removeCallToArmsAfter < 360u) {
        cp->removeCallToArmsAfter = 360u;
    }
    if (cp->defaultRoomSize < 9u) {
        cp->defaultRoomSize = 9u;
    }

    cp->tendancySpeed = newSpeed;
    cp->maximumImps = newImps;
    cp->tilesPerImpRatio = newArea;
    cp->buildFlags = newBuildFlags;
    cp->flags2 = newFlags2;

    uint32_t tuneTick = cp->world ? cp->world->getGameTick() : 0u;
    aiLog(
        "[smart_ai] player %d tuned: tick=%u profile=%d, speed %u->%u, imps %u->%u, area %u->%u, "
        "skillFlags %08X->%08X, spellFlags %08X->%08X, nearest=%d, maxDist=%d, "
        "garrison=%d/%d, retreat=%d, wounded=%d, qualityBand=%d, "
        "countOnlyOnSuccess=%d, roomIndexFix=%d, "
        "scoring=%d, roleDrop=%d, woundedEvac=%d/%d%%, "
        "impEvac=%d/%d/%d/%d heartSafe=%d heartDanger=%d workerCooldown=%d, "
        "counterattack=%d/%d/%d/%d%%, idleDrill=%d/%d/%d/%d, "
        "woundedGrace=%d, reserve=%d/%d, disableCasino=%d, "
        "smartSpells=%d/%d/%d/%d%%/%d/%d, summonHorny=%d/%d/%d/%d, "
        "prisonTorture=%d/%d healOnce=%d/%d%%/%d/%d, "
        "sellRooms=%d/cap=%d/thr=%d/dist=%d/int=%d/max=%d",
        cp->cplayer->f0_tagId,
        tuneTick,
        profile,
        original.tendancySpeed, newSpeed,
        original.maximumImps, newImps,
        original.tilesPerImpRatio, newArea,
        original.buildFlags, newBuildFlags,
        original.flags2, newFlags2,
        (int) threatNearest(), threatMaxDistance(), heartGarrison(), heartRadius(),
        retreatRadius(), woundedRetreatThreshold(), defenderQualityBand(),
        (int) countOnlyOnSuccess(), (int) roomIndexFix(),
        (int) smartTargetScoring(), (int) roleAwareDrop(),
        (int) woundedEvacToLair(), woundedHpPercent(),
        (int) patch::smart_ai::impEvacuateOnThreat(),
        patch::smart_ai::impEvacuateRadius(),
        patch::smart_ai::impEvacuateMaxMoves(),
        patch::smart_ai::impEvacuateInterval(),
        patch::smart_ai::impEvacuateHeartSafeRadius(),
        patch::smart_ai::impEvacuateHeartDangerRadius(),
        patch::smart_ai::impEvacuateWorkerCooldown(),
        (int) patch::smart_ai::counterattackAfterDefense(),
        patch::smart_ai::counterattackWindowTicks(),
        patch::smart_ai::counterattackMinCreatures(),
        patch::smart_ai::counterattackMinArmyPercent(),
        (int) idleArmyDrill(), idleArmyDrillInterval(), idleArmyDrillMoves(),
        (int) idleArmyDrillRequireRoom(),
        woundedRecoveryGraceTicks(),
        (int) reservePreserveOnLowArmy(), reserveMinCreatures(),
        (int) disableCasino(),
        (int) smartSpells(), spellCooldownTicks(), spellMinMana(),
        spellHealHpPercent(), (int) spellAllowTurncoat(), (int) spellAllowTremor(),
        (int) summonHorny(), summonHornyMinMana(), summonHornyCooldownTicks(),
        summonHornyMinThreat(),
        (int) prisonTorturePipeline(), prisonTortureCooldownTicks(),
        (int) tortureHealOnce(), tortureHealHpPercent(),
        tortureHealMinMana(), tortureHealCooldownTicks(),
        (int) sellContestedRooms(), (int) sellRoomCapturedOnly(),
        (int) sellRoomRequireThreat(), sellRoomMinHeartDistance(),
        sellRoomIntervalTicks(), sellRoomMaxPerMatch()
    );
    aiLog("[smart_ai] scoring tuning: tick=%u healthWeight=%d, criticalHp=%d%%, criticalPenalty=%d, "
          "novicePenalty=%d, level2Penalty=%d, noDefenderLogCooldown=%d",
          tuneTick,
          scoringHealthWeight(), scoringCriticalHealthPercent(), scoringCriticalPenalty(),
          scoringNovicePenalty(), scoringLevel2Penalty(), noDefenderLogCooldown());
    aiLog("[smart_ai] v5 tuning: tick=%u smartRoomPlanning=%d sizes=%d/%d/%d gold=%d/%d disableRooms=\"%s\", "
          "smartArena=%d maxLvl=%d sepRoles=%d lowHp=%d%% careInt=%d healCd=%d, "
          "unconsciousRescue=%d int=%d max=%d cd=%d, "
          "smartResource=%d manaHigh=%d%% manaRes=%d%% int=%d peaceHeal=%d%% createGold<%d cd=%d trainMinGold=%d "
          "emImp=%d/%d emGold<%d/%d",
          tuneTick,
          (int) smartRoomPlanning(), roomSizeSmall(), roomSizeMedium(), roomSizeLarge(),
          roomTightGold(), roomRichGold(), o_disable_rooms.get().c_str(),
          (int) smartArenaTactics(), arenaMaxLevel(), (int) arenaSeparateRoles(),
          arenaLowHpPercent(), arenaCareIntervalTicks(), arenaHealCooldownTicks(),
          (int) unconsciousRescue(), unconsciousRescueIntervalTicks(),
          unconsciousRescueMaxMoves(), unconsciousRescueCooldownTicks(),
          (int) smartResourceManagement(), manaHighPercent(), manaReservePercent(),
          resourceIntervalTicks(), peaceHealHpPercent(), createGoldBelowGold(),
          createGoldCooldownTicks(), goldTrainingMinGold(),
          emergencyImpMin(), emergencyImpCooldownTicks(),
          emergencyCreateGoldBelow(), emergencyCreateGoldCooldownTicks());
    aiLog("[smart_ai] v13.5 tuning: tick=%u digCleanup=%d arenaRot=%d createGoldMinMana=%d%% "
          "rescueInCombat=%d manaExpand=%d healLightSyn=%d trapChains=%d tacticalDrop=%d analytics=%d",
          tuneTick,
          (int) smartDigQueueCleanup(), (int) smartArenaRotation(), createGoldMinManaPercent(),
          (int) unconsciousRescueInCombat(), (int) manaExpansionFocus(),
          (int) smartHealLightningSynergy(), (int) smartTrapChains(),
          (int) smartTacticalDrop(), (int) matchAnalyticsSummary());
    aiLog("[smart_ai] v13.6 tuning: tick=%u rosterCull=%d breachDetect=%d waveDef=%d timingPress=%d",
          tuneTick,
          (int) smartRosterCulling(), (int) smartBreachDetection(),
          (int) smartWaveDefense(), (int) smartTimingPressure());
    aiLog("[smart_ai] v13.7 tuning: tick=%u elitePullout=%d prisonTorturePrio=%d libGrowth=%d",
          tuneTick,
          (int) smartElitePullout(), (int) smartPrisonTorturePriority(),
          (int) smartLibraryGrowth());
    aiLog("[smart_ai] v14.0 tuning: tick=%u burstDrop=%d offensiveCloser=%d tacticalDoors=%d graveyardVamp=%d "
          "openImpRamp=%d impDangerUntag=%d wkspBudgetGuard=%d earlyRosterSculpt=%d "
          "fwdTreas=%d healFirst=%d arenaMastery=%d rollCta=%d prisHaul=%d chokeCaster=%d bridgeBuild=%d",
          tuneTick,
          (int) smartBurstWaveDrop(), (int) smartOffensiveCloser(),
          (int) smartTacticalDoors(), (int) smartGraveyardVampires(),
          (int) smartOpeningImpRamp(), (int) smartImpDangerUntag(),
          (int) smartWorkshopBudgetGuard(), (int) smartEarlyRosterSculpt(),
          (int) smartForwardTreasury(), (int) smartHealFirstEconomy(),
          (int) smartArenaMastery(), (int) smartRollingCta(),
          (int) smartPrisonerHaul(), (int) smartChokeCasterDoctrine(),
          (int) smartBridgeBuilder());
}

bool patch::smart_ai::threatNearest() {
    return o_threat_nearest.get();
}

int patch::smart_ai::threatMaxDistance() {
    return std::clamp(o_threat_max_distance.get(), 0, 255);
}

int patch::smart_ai::heartGarrison() {
    return std::clamp(o_heart_garrison.get(), 0, 255);
}

int patch::smart_ai::heartRadius() {
    return std::clamp(o_heart_radius.get(), 1, 64);
}

bool patch::smart_ai::countOnlyOnSuccess() {
    return o_count_only_on_success.get();
}

int patch::smart_ai::retreatRadius() {
    return std::clamp(o_retreat_radius.get(), 1, 64);
}

bool patch::smart_ai::roomIndexFix() {
    return o_room_index_fix.get();
}

bool patch::smart_ai::disableCasino() {
    return o_disable_casino.get();
}

namespace patch::smart_ai::detail {
    bool isRoomTypeInDisableList(int baseRoomType) {
        if (baseRoomType <= 0
            || baseRoomType == CRoom_typeId_Entrance
            || baseRoomType == CRoom_typeId_DungeonHeart) {
            return false;
        }
        const std::string &list = o_disable_rooms.get();
        if (list.empty()) return false;
        const char *p = list.c_str();
        while (*p) {
            while (*p && (*p == ' ' || *p == '\t' || *p == ',' || *p == ';')) ++p;
            if (!*p) break;
            char *end = nullptr;
            long val = std::strtol(p, &end, 10);
            if (end == p) {
                ++p;
                continue;
            }
            if ((int) val == baseRoomType) return true;
            p = end;
        }
        return false;
    }
}

bool patch::smart_ai::isRoomBuildDisabled(dk2::MyComputerPlayer *cp, int roomType) {
    if (!enabled() || !cp) return false;
    int baseType = roomType & 0x7F;
    if (baseType <= 0
        || baseType == CRoom_typeId_Entrance
        || baseType == CRoom_typeId_DungeonHeart) {
        return false;
    }
    if (disableCasino() && baseType == CRoom_typeId_Casino) return true;
    // v29.0 A14-0c: Block vanilla Training Room whenever CombatPit is available on the map!
    if (baseType == CRoom_typeId_unk_7 && smartArenaFirstEconomy()
        && isCombatPitAvailableOnMap(cp)) {
        return true;
    }
    // v31.0 Wave E12-1: Hard-disable Graveyard auto-build across ALL vanilla & Smart AI build paths
    // (tickSmartGraveyardVampires remains intact for maps with pre-placed Graveyards!).
    if (baseType == CRoom_typeId_Graveyard) {
        return true;
    }
    // v29.0 A14-14: Never rebuild a starter unneeded room (Casino/Training/GuardPost) that we intentionally sold!
    if (baseType == CRoom_typeId_Casino || baseType == CRoom_typeId_unk_7 || baseType == CRoom_typeId_GuardPost) {
        if (PlayerTactics *tSold = findTactics(cp)) {
            if ((tSold->starterSoldMask & (1u << (uint32_t) baseType)) != 0u) return true;
        }
    }
    return isRoomTypeInDisableList(baseType);
}

void patch::smart_ai::logRoomBuildBlocked(dk2::MyComputerPlayer *cp, int roomType,
                                          const char *stage) {
    if (!cp) return;
    // Detect a map change even if apply() has not run yet, so the per-map block
    // counter and the log cooldown never leak from one map to the next.
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    uint32_t tick = cp->world ? cp->world->getGameTick() : 0;
    int baseType = roomType & 0x7F;
    int blocked = 1;
    if (tactics) {
        ++tactics->casinoBlockCount;
        blocked = tactics->casinoBlockCount;
        // v28.0 Phase F9 (#51): Log room-block ONCE per (player, baseType) instead of every 300t (cuts ~7,800 spam lines!)
        if (baseType >= 0 && baseType < 32) {
            uint32_t bit = (1u << (uint32_t) baseType);
            if ((tactics->roomBlockLoggedMask & bit) != 0u) return;
            tactics->roomBlockLoggedMask |= bit;
        }
        tactics->casinoBlockLogged = true;
        tactics->lastCasinoBlockLogTick = tick;
    }
    aiLog("[smart_ai] room-block: computer player %d skipped %s (room type %d, raw=%d) "
          "at %s (blocked=%d, tick=%u)",
          cp->cplayer ? cp->cplayer->f0_tagId : -1,
          friendlyRoomName(baseType), baseType, roomType,
          stage ? stage : "unknown", blocked, tick);
}

int patch::smart_ai::woundedRetreatThreshold() {
    return std::clamp(o_wounded_retreat_threshold.get(), 0, 100);
}

int patch::smart_ai::defenderQualityBand() {
    return std::clamp(o_defender_quality_band.get(), 0, 64);
}

bool patch::smart_ai::impEvacuateOnThreat() {
    return o_imp_evacuate_on_threat.get();
}

int patch::smart_ai::impEvacuateRadius() {
    return std::clamp(o_imp_evacuate_radius.get(), 1, 64);
}

int patch::smart_ai::impEvacuateMaxMoves() {
    return std::clamp(o_imp_evacuate_max_moves.get(), 1, 16);
}

int patch::smart_ai::impEvacuateInterval() {
    return std::clamp(o_imp_evacuate_interval.get(), 0, 36000);
}

int patch::smart_ai::impEvacuateHeartSafeRadius() {
    return std::clamp(o_imp_evacuate_heart_safe_radius.get(), 0, 64);
}

int patch::smart_ai::impEvacuateHeartDangerRadius() {
    return std::clamp(o_imp_evacuate_heart_danger_radius.get(), 0, 64);
}

int patch::smart_ai::impEvacuateWorkerCooldown() {
    return std::clamp(o_imp_evacuate_worker_cooldown.get(), 0, 36000);
}

bool patch::smart_ai::counterattackAfterDefense() {
    return o_counterattack_after_defense.get();
}

int patch::smart_ai::counterattackWindowTicks() {
    return std::clamp(o_counterattack_window_ticks.get(), 1, 36000);
}

int patch::smart_ai::counterattackMinCreatures() {
    return std::clamp(o_counterattack_min_creatures.get(), 1, 64);
}

int patch::smart_ai::counterattackMinArmyPercent() {
    return std::clamp(o_counterattack_min_army_percent.get(), 0, 100);
}

bool patch::smart_ai::idleArmyDrill() {
    return o_idle_army_drill.get();
}

int patch::smart_ai::idleArmyDrillInterval() {
    return std::clamp(o_idle_army_drill_interval.get(), 1, 36000);
}

int patch::smart_ai::idleArmyDrillMoves() {
    return std::clamp(o_idle_army_drill_moves.get(), 1, 4);
}

bool patch::smart_ai::idleArmyDrillRequireRoom() {
    return o_idle_army_drill_require_room.get();
}

bool patch::smart_ai::smartTargetScoring() {
    return o_smart_target_scoring.get();
}

bool patch::smart_ai::roleAwareDrop() {
    return o_role_aware_drop.get();
}

bool patch::smart_ai::woundedEvacToLair() {
    return o_wounded_evac_to_lair.get();
}

int patch::smart_ai::woundedHpPercent() {
    return std::clamp(o_wounded_hp_percent.get(), 0, 100);
}

int patch::smart_ai::scoringHealthWeight() {
    return std::clamp(o_scoring_health_weight.get(), 0, 100);
}

int patch::smart_ai::scoringCriticalHealthPercent() {
    return std::clamp(o_scoring_critical_health_percent.get(), 0, 100);
}

int patch::smart_ai::scoringCriticalPenalty() {
    return std::clamp(o_scoring_critical_penalty.get(), 0, 100000);
}

int patch::smart_ai::scoringNovicePenalty() {
    return std::clamp(o_scoring_novice_penalty.get(), 0, 100000);
}

int patch::smart_ai::scoringLevel2Penalty() {
    return std::clamp(o_scoring_level2_penalty.get(), 0, 100000);
}

int patch::smart_ai::noDefenderLogCooldown() {
    return std::clamp(o_no_defender_log_cooldown.get(), 0, 36000);
}

int patch::smart_ai::woundedRecoveryGraceTicks() {
    return std::clamp(o_wounded_recovery_grace_ticks.get(), 0, 36000);
}

int patch::smart_ai::reserveMinCreatures() {
    return std::clamp(o_reserve_min_creatures.get(), 0, 64);
}

bool patch::smart_ai::reservePreserveOnLowArmy() {
    return o_reserve_preserve_on_low_army.get();
}

bool patch::smart_ai::isWoundedRecoveryActive(dk2::MyComputerPlayer *cp,
                                              const dk2::CCreature *creature) {
    // v29.0 Stage 0 (#33): Never bypass existing recovery records even if wounded-recovery-grace-ticks == 0!
    if (!enabled()) return false;
    if (!cp || !creature || !creature->f0_tagId) return false;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return false;
    uint32_t tick = cp->world ? cp->world->getGameTick() : 0;
    WoundedRecovery *rec = findWoundedRecovery(*tactics, creature->f0_tagId, tick);
    if (!rec) return false;
    // v18.5 + v28.0 Phase F5 + F9 (#45): Release healed units at >=82% HP after 30t settle ONLY once
    // they are no longer actively looking for food (job 13 = FindFood) so hungry fighters finish eating!
    if (tick >= rec->startTick && (tick - rec->startTick) >= 30u
        && creatureHealthPercent(creature) >= 82
        && const_cast<dk2::CCreature *>(creature)->cstate.fun_478050() != 13) {
        rec->used = false;
        return false;
    }
    return true;
}

bool patch::smart_ai::shouldHoldWoundedRecovery(dk2::MyComputerPlayer *cp,
                                                dk2::CCreature *creature) {
    if (!isWoundedRecoveryActive(cp, creature)) return false;
    PlayerTactics *tactics = findTactics(cp);
    uint32_t tick = (cp && cp->world) ? cp->world->getGameTick() : 0;
    if (tactics && shouldLogRecovery(*tactics, creature->f0_tagId, tick)) {
        WoundedRecovery *recovery = findWoundedRecovery(*tactics, creature->f0_tagId, tick);
        uint32_t remaining = (recovery && tick < recovery->endTick)
                             ? recovery->endTick - tick : 0;
        aiLog("[smart_ai] wounded recovery grace: player=%d tick=%u creature tag %d held out of battle, "
              "remaining=%u ticks (hp=%d%%, level=%d)",
              (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : 0,
              tick, creature->f0_tagId, remaining, creatureHealthPercent(creature),
              (int) creature->level);
    }
    return true;
}

bool patch::smart_ai::shouldSkipRecentlyMicroMoved(dk2::MyComputerPlayer *cp,
                                                   const dk2::CCreature *creature) {
    if (!enabled() || !cp || !cp->world || !creature || !creature->f0_tagId) return false;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return false;
    uint32_t tick = cp->world->getGameTick();
    if (creature->cstate.currentStateId == 0xC5 /*197: Portal dismissal in progress*/) {
        return true;
    }
    // v29.0 A16-38 + v30.0 Wave E14-1: Unified Slap-Drop shield (LRU slapProtectCooldowns 80u + speedChangeTimer)
    if (isSlapDropProtected(cp, creature, 100)) {
        return true;
    }
    // v18.5/v24.5: Unified cross-module anti-ping-pong guard so vanilla defender/role-drop does not
    // immediately overwrite a fresh self-preserve (120t), combat-micro (90t), role-micro (120t), or arena (45t) drop!
    if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, creature->f0_tagId, tick, 120u)) {
        return true;
    }
    if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, creature->f0_tagId, tick, 90u)) {
        return true;
    }
    if (wasTagOnCooldown(tactics->roleMicroCooldowns, creature->f0_tagId, tick, 120u)) {
        return true;
    }
    // v30.0 Wave E14-4c: Respect fresh arenaCreatureCooldowns (45u) outside Heart attack (kills arena->defender pp40!)
    if (isFreshArenaDropLock(cp, creature, 45u)) {
        return true;
    }
    // v26.0 Wave 4B (#19/#20) + Wave 4D (#33): Unified researcher & Workshop crafter guards!
    if (isProtectedResearcher(cp, creature) || isProtectedWorkshopCrafter(cp, creature)) {
        return true;
    }
    return false;
}

bool patch::smart_ai::isFreshCombatMicroDropLock(dk2::MyComputerPlayer *cp,
                                                 const dk2::CCreature *creature,
                                                 uint32_t lockTicks) {
    if (!enabled() || !cp || !cp->world || !creature || !creature->f0_tagId) return false;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return false;
    uint32_t tick = cp->world->getGameTick();
    if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, creature->f0_tagId, tick, lockTicks)
        || wasTagOnCooldown(tactics->sniperDropImmunity, creature->f0_tagId, tick, lockTicks)) {
        return true;
    }
    return false;
}

bool patch::smart_ai::isSlapDropProtected(dk2::MyComputerPlayer *cp,
                                          const dk2::CCreature *creature,
                                          int heartHpPct) {
    if (!enabled() || !cp || !cp->world || !creature || !creature->f0_tagId) return false;
    if (heartHpPct < 35 || creatureHealthPercent(creature) <= 22) return false;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return false;
    uint32_t tick = cp->world->getGameTick();
    // v30.0 Wave E15-P0-1 (BUG-S2-01+S3-01, DKII-DX.EXE 0x0048BC48 vs 0x004B01FB):
    // Distinguish genuine Slap speed buff (writes workFasterTimer != 0 & stateFlags2 0x10000 == 0)
    // from enemy Slow/Freeze/Speed spells (workFasterTimer == 0, Slow sets stateFlags2 |= 0x00010000u)!
    bool onRing = wasTagOnCooldown(tactics->slapProtectCooldowns, 16, creature->f0_tagId, tick, 80u);
    bool slapSpeedActive = (creature->speedChangeTimer != 0
                            && creature->workFasterTimer != 0
                            && (creature->stateFlags2 & 0x00010000u) == 0u);
    bool recentSlap = (creature->lastSlapTick > 0 && tick >= (uint32_t) creature->lastSlapTick
                       && (tick - (uint32_t) creature->lastSlapTick) < 80u);
    if (onRing || slapSpeedActive || recentSlap) {
        if (tactics->lastE14SlapShieldLogTick == 0u || tick < tactics->lastE14SlapShieldLogTick
            || (tick - tactics->lastE14SlapShieldLogTick) >= 240u) {
            tactics->lastE14SlapShieldLogTick = tick;
            aiLog("[smart_ai] e14-slap-shield: player=%d tick=%u tag=%d type=%u onRing=%d spd=%d heartHp=%d%% [e14-slap-shield]",
                  cp->cplayer ? (int) cp->cplayer->f0_tagId : 0, tick, (int) creature->f0_tagId,
                  (unsigned) creature->typeId, onRing ? 1 : 0, (int) creature->speedChangeTimer, heartHpPct);
        }
        return true;
    }
    return false;
}

bool patch::smart_ai::isFreshArenaDropLock(dk2::MyComputerPlayer *cp,
                                           const dk2::CCreature *creature,
                                           uint32_t lockTicks) {
    if (!enabled() || !cp || !cp->world || !creature || !creature->f0_tagId) return false;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return false;
    uint32_t tick = cp->world->getGameTick();
    if (wasTagOnCooldown(tactics->arenaCreatureCooldowns, creature->f0_tagId, tick, lockTicks)) {
        if (tactics->lastE14XmodSyncLogTick == 0u || tick < tactics->lastE14XmodSyncLogTick
            || (tick - tactics->lastE14XmodSyncLogTick) >= 240u) {
            tactics->lastE14XmodSyncLogTick = tick;
            aiLog("[smart_ai] e14-xmod-sync: player=%d tick=%u src=arena-def-lock tag=%d cd=%ut [e14-xmod-sync]",
                  cp->cplayer ? (int) cp->cplayer->f0_tagId : 0, tick, (int) creature->f0_tagId, lockTicks);
        }
        return true;
    }
    return false;
}

bool patch::smart_ai::hasHealthyPrimaryMeleeTank(dk2::MyComputerPlayer *cp) {
    if (!cp || !cp->cplayer) return false;
    uint16_t myTag = cp->cplayer->f0_tagId;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
        if (!isPrimaryMeleeTankType(c->typeId)) continue;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
        if ((c->stateFlags & 0x00200001u) != 0) continue;
        if (creatureHealthPercent(c) >= 65) return true;
    }
    return false;
}

void patch::smart_ai::noteE14MistressGuard(dk2::MyComputerPlayer *cp,
                                           const dk2::CCreature *creature,
                                           const char *stage) {
    if (!cp || !cp->world || !creature) return;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return;
    uint32_t tick = cp->world->getGameTick();
    if (tactics->lastE14MistressGuardLogTick == 0u || tick < tactics->lastE14MistressGuardLogTick
        || (tick - tactics->lastE14MistressGuardLogTick) >= 240u) {
        tactics->lastE14MistressGuardLogTick = tick;
        aiLog("[smart_ai] e14-mistress-guard: player=%d tick=%u stage=%s tag=%d lv=%d hp=%d%% [e14-mistress-guard]",
              cp->cplayer ? (int) cp->cplayer->f0_tagId : 0, tick, stage ? stage : "def",
              (int) creature->f0_tagId, (int) creature->level, creatureHealthPercent(creature));
    }
}

void patch::smart_ai::noteDefenderDropped(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature) {
    if (!enabled() || !cp || !cp->world || !creature || !creature->f0_tagId) return;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return;
    uint32_t tick = cp->world->getGameTick();
    // v28.0 Phase F8 (#30) + v29.0 A15+-4 + v30.0 Wave E14-3a + E16d-2:
    // Record into selfPreserveCooldowns + sniperDropImmunity (checked by isFreshCombatMicroDropLock, kite-back & peel-drop)
    // WITHOUT polluting combatMicroCooldowns (which locked proxy-drop for 420t and sniper/heart-tank for 180t!).
    recordTagCooldown(tactics->selfPreserveCooldowns, 32,
                      tactics->selfPreserveCooldownNext, creature->f0_tagId, tick, true);
    recordTagCooldown(tactics->sniperDropImmunity,
                      tactics->sniperDropImmunityNext, creature->f0_tagId, tick, true);
    if (tactics->lastE14LockSyncLogTick == 0u || tick < tactics->lastE14LockSyncLogTick
        || (tick - tactics->lastE14LockSyncLogTick) >= 300u) {
        tactics->lastE14LockSyncLogTick = tick;
        aiLog("[smart_ai] e14-lock-sync: player=%d tick=%u src=defender-drop tag=%d [e14-lock-sync] [e16d-def-unlock]",
              cp->cplayer ? (int) cp->cplayer->f0_tagId : 0, tick, (int) creature->f0_tagId);
    }
    for (int sri = 0; sri < 3; ++sri) {
        if (tactics->splitRaidTags[sri] == creature->f0_tagId) {
            tactics->splitRaidTags[sri] = 0u;
        }
    }
}

bool patch::smart_ai::isRecentlyPulledOutWounded(dk2::MyComputerPlayer *cp, dk2::CCreature *creature) {
    if (!enabled() || !cp || !cp->world || !creature || !creature->f0_tagId) return false;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return false;
    uint32_t tick = cp->world->getGameTick();
    return wasRecentlyEvacuated(*tactics, creature->f0_tagId, tick)
           || isWoundedRecoveryActive(cp, creature);
}

int patch::smart_ai::getDungeonHeartHpPercent(dk2::MyComputerPlayer *cp) {
    if (!cp || !cp->cplayer) return 100;
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (tactics) {
        return computeOwnHeartHpPercent(cp, *tactics);
    }
    dk2::CRoom *ownHeartRm = nullptr;
    if (cp->cplayer->findRoomOfType(CRoom_typeId_DungeonHeart, &ownHeartRm) != 0
        && ownHeartRm && !ownHeartRm->destroyed && !ownHeartRm->beingDeleted) {
        int maxH = 4000;
        int curH = readDungeonHeartCrystalHealth(ownHeartRm, maxH);
        if (curH > 0) {
            return std::clamp((int) ((int64_t) curH * 100 / std::max(1, maxH)), 0, 100);
        }
    }
    return 0;
}

bool patch::smart_ai::isVisibleEnemyReaperNearTile(dk2::MyComputerPlayer *cp, int tx, int ty, int radius) {
    if (!enabled() || !cp || !cp->world || !cp->cplayer) return false;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return false;
    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    return isVisibleEnemyReaperNear(cp, visGrid, visW, visH, tx, ty, radius);
}

void patch::smart_ai::clearSuppressedThreatSlot(dk2::MyComputerPlayer *cp, int eventSlot) {
    if (!cp) return;
    PlayerTactics *tactics = findTactics(cp);
    if (tactics && eventSlot >= 0 && eventSlot < 3) {
        tactics->lastThreatLevel[eventSlot] = 0;
    }
}

void patch::smart_ai::noteReaperThreatSuppressed(dk2::MyComputerPlayer *cp, int tx, int ty, int eventSlot) {
    if (!cp || !cp->world) return;
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return;
    uint32_t tick = cp->world->getGameTick();
    tactics->reaperSuppressX = (int16_t) tx;
    tactics->reaperSuppressY = (int16_t) ty;
    tactics->reaperSuppressUntilTick = tick + 50u;
    if (eventSlot >= 0 && eventSlot < 3) {
        tactics->lastThreatLevel[eventSlot] = 0;
    }
}

bool patch::smart_ai::isReaperThreatSuppressed(dk2::MyComputerPlayer *cp, int tx, int ty) {
    if (!cp || !cp->world) return false;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics || tactics->reaperSuppressX < 0) return false;
    uint32_t tick = cp->world->getGameTick();
    if (tick >= tactics->reaperSuppressUntilTick) return false;
    int dx = tx - (int) tactics->reaperSuppressX;
    int dy = ty - (int) tactics->reaperSuppressY;
    return (dx * dx + dy * dy) <= 4 * 4;
}

bool patch::smart_ai::reservePreserveActive(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !reservePreserveOnLowArmy()) return false;
    int threshold = reserveMinCreatures();
    if (threshold <= 0) return false;
    int living = countLivingCombatCreatures(cp);
    return living > 0 && living <= threshold;
}

bool patch::smart_ai::shouldHoldReserve(dk2::MyComputerPlayer *cp,
                                        const dk2::CCreature *candidate,
                                        uint16_t threatX, uint16_t threatY) {
    if (!cp || !cp->cplayer || !candidate) return false;
    // v29.0 A4-1 (Tech #6): Per-player per-tick cache in PlayerTactics (0 global statics!).
    PlayerTactics *tactics = findTactics(cp);
    uint32_t curTick = cp->world ? cp->world->getGameTick() : 0u;
    bool resvActive = false;
    if (tactics && tactics->cachedReserveActiveTick == curTick) {
        resvActive = tactics->cachedReserveActiveVal;
    } else {
        resvActive = reservePreserveActive(cp);
        if (tactics) {
            tactics->cachedReserveActiveTick = curTick;
            tactics->cachedReserveActiveVal = resvActive;
        }
    }
    if (!resvActive) return false;
    int radius = heartRadius();
    // A creature that is already fighting on the threat tile is committed
    // already; pulling it back would only weaken the defense.
    if (isNearTile(candidate, threatX, threatY, radius)) return false;
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return false;
    return isNearTile(candidate, heart->x, heart->y, radius);
}

void patch::smart_ai::logReserveHold(dk2::MyComputerPlayer *cp, const ThreatScanInfo &scan) {
    if (!cp || !scan.reserveGuard || scan.reserveHeld <= 0) return;
    PlayerTactics *tactics = findTactics(cp);
    uint32_t tick = cp->world ? cp->world->getGameTick() : 0;
    if (tactics) {
        if (tactics->reserveHoldLogged && tick >= tactics->lastReserveHoldLogTick
            && tick - tactics->lastReserveHoldLogTick < 300u) {
            return;
        }
        tactics->reserveHoldLogged = true;
        tactics->lastReserveHoldLogTick = tick;
    }
    int task = getCurrentEventTask(cp);
    aiLog("[smart_ai] reserve guard: player=%d tick=%u holding %d creature(s) near the dungeon heart "
          "(livingCombat=%d, reserveMin=%d, threat=%d,%d, maxDist=%d)",
          (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : 0,
          tick, scan.reserveHeld, countLivingCombatCreatures(cp), reserveMinCreatures(),
          (int) cp->respondToAttack[task].x, (int) cp->respondToAttack[task].y,
          scan.maxDistance);
}

    void updateSiegeDamageAlarm(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!patch::smart_ai::smartSiegeDefense() || !cp || !cp->cplayer || !cp->world) {
            tactics.siegeAlarmActive = false;
            return;
        }
        if (!g_aiState.siegeDefenseInitLogged) {
            g_aiState.siegeDefenseInitLogged = true;
            aiLog("[smart_ai] smart-siege-defense enabled: monitoring Heart/room damage & fight=0 siege spell/Horny budget");
        }

        uint16_t myTag = cp->cplayer->f0_tagId;
        int curHeartHp = 0;
        int heartMaxHp = std::max(4000, tactics.initialHeartHealth);
        uint64_t curRoomHealthSum = 0;
        int curRooms = 0;
        uint16_t fightRoomX = 0;
        uint16_t fightRoomY = 0;
        uint16_t heartX = 0;
        uint16_t heartY = 0;
        if (dk2::Pos2us *hp = cp->cplayer->getDungeonHeartPosition()) {
            heartX = hp->x;
            heartY = hp->y;
        }
        bool recentRoomFight = false;

        uint16_t rt = cp->cplayer->roomList;
        int curTotalRoomSlabs = 0;
        PlayerTactics::TrackedRoomHealth curRoomsHealth[64] = {};
        int curRoomsHealthCount = 0;
        int bestDamagedDrop = 0;
        uint16_t damagedRoomX = 0;
        uint16_t damagedRoomY = 0;

        if (dk2::Pos2us *hPosPre = cp->cplayer->getDungeonHeartPosition()) {
            heartX = hPosPre->x;
            heartY = hPosPre->y;
        }
        int visWS = 0, visHS = 0;
        const std::vector<uint8_t> *visSPtr = nullptr;
        auto countEnemyNearRoom = [&](int rx, int ry) -> int {
            if (!visSPtr) visSPtr = &getFairVisibilityGrid(cp, tactics, 3, 5, visWS, visHS);
            return countFairEnemyCombatNearTile(cp, *visSPtr, visWS, visHS, rx, ry, 6);
        };

        for (int guard = 0; guard < 256 && isValidRoomTag(rt); ++guard) {
            const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[rt];
            if (!rm) break;
            uint16_t nextTag = rm->playerRoomListNodeY;
            if (!rm->destroyed && !rm->beingDeleted && rm->playerId == myTag) {
                bool isBridgeRm = (rm->typeId == CRoom_typeId_WoodenBridge || rm->typeId == CRoom_typeId__StoneBridge);
                int rHdx = (int) rm->centrePos.x - (int) heartX;
                int rHdy = (int) rm->centrePos.y - (int) heartY;
                int rDistSq = (heartX == 0 && heartY == 0) ? 0 : (rHdx * rHdx + rHdy * rHdy);
                bool isHeartRm = (rm->typeId == CRoom_typeId_DungeonHeart);
                // v29.0 A11-4 + A12-10: Exclude bridges & distant outposts (>22t); require >=2 enemies OR drop>=150 (catches solo Lv10 Boss!)
                if (isHeartRm || (!isBridgeRm && rDistSq <= 22 * 22)) {
                    ++curRooms;
                    curTotalRoomSlabs += std::max(0, (int) rm->size);
                    int rHp = 0;
                    if (isHeartRm) {
                        int hMax = 4000;
                        rHp = readDungeonHeartCrystalHealth(rm, hMax);
                        if (hMax > tactics.initialHeartHealth) tactics.initialHeartHealth = hMax;
                        if (hMax > heartMaxHp) heartMaxHp = hMax;
                    } else {
                        rHp = std::max(0, rm->health);
                    }
                    curRoomHealthSum += (uint64_t) rHp;
                    if (isHeartRm) {
                        curHeartHp = rHp;
                        heartX = rm->centrePos.x;
                        heartY = rm->centrePos.y;
                    } else {
                        if (curRoomsHealthCount < 64) {
                            curRoomsHealth[curRoomsHealthCount++] = {
                                rm->f0_tagId, rHp, rm->centrePos.x, rm->centrePos.y
                            };
                        }
                        if (rDistSq <= 18 * 18) {
                            for (int pi = 0; pi < tactics.prevRoomHealthCount; ++pi) {
                                if (tactics.prevRoomHealth[pi].tag == rm->f0_tagId) {
                                    int drop = tactics.prevRoomHealth[pi].health - rHp;
                                    if (drop > bestDamagedDrop) {
                                        int enRm = countEnemyNearRoom((int) rm->centrePos.x, (int) rm->centrePos.y);
                                        if (enRm >= 2 || (enRm >= 1 && drop >= 150)) {
                                            bestDamagedDrop = drop;
                                            damagedRoomX = rm->centrePos.x;
                                            damagedRoomY = rm->centrePos.y;
                                        }
                                    }
                                    break;
                                }
                            }
                        }
                    }
                }
                if (!isBridgeRm && rm->gameTickLastFightEffect > 0 && tick >= (uint32_t) rm->gameTickLastFightEffect
                    && (tick - (uint32_t) rm->gameTickLastFightEffect) <= 20u
                    && rDistSq <= 18 * 18) {
                    int enRmF = countEnemyNearRoom((int) rm->centrePos.x, (int) rm->centrePos.y);
                    if (enRmF >= 2 || (enRmF >= 1 && bestDamagedDrop >= 150)) {
                        recentRoomFight = true;
                        fightRoomX = rm->centrePos.x;
                        fightRoomY = rm->centrePos.y;
                    }
                }
            }
            if (nextTag == rt) break;
            rt = nextTag;
        }

        bool recentAiSale = (tactics.lastAiRoomSaleTick != 0u && tick >= tactics.lastAiRoomSaleTick
                             && (tick - tactics.lastAiRoomSaleTick) <= 30u);
        const char *triggeredReason = nullptr;
        uint16_t ax = heartX;
        uint16_t ay = heartY;

        // v30.0 Wave E16d-1: Require genuine Heart damage (>=500 drop, <98% HP, or visible enemy near Heart r<=10)
        // so minor 99.85% scratches never latch UnderSiege/heart-damaged alarm!
        int heartDropE16d = (tactics.prevHeartHealth > 0 && curHeartHp < tactics.prevHeartHealth)
                            ? (tactics.prevHeartHealth - curHeartHp) : 0;
        int visEnNearHeart10 = 0;
        if (heartDropE16d > 0 && (heartX != 0 || heartY != 0)) {
            if (!visSPtr) visSPtr = &getFairVisibilityGrid(cp, tactics, 3, 5, visWS, visHS);
            visEnNearHeart10 = countFairEnemyCombatNearTile(cp, *visSPtr, visWS, visHS,
                                                            (int) heartX, (int) heartY, 10);
        }
        bool realHeartDamage = (heartDropE16d >= 500)
                               || (curHeartHp > 0
                                   && (int64_t) curHeartHp * 100 < (int64_t) std::max(1, heartMaxHp) * 98)
                               || (heartDropE16d > 0 && visEnNearHeart10 > 0);
        if (heartDropE16d > 0 && realHeartDamage) {
            triggeredReason = "heart-damaged";
        } else if (recentRoomFight) {
            triggeredReason = "room-under-attack";
            if (fightRoomX != 0 || fightRoomY != 0) {
                ax = fightRoomX;
                ay = fightRoomY;
            }
        } else if (!recentAiSale && tactics.prevRoomHealthSum > 0 && curRoomHealthSum < tactics.prevRoomHealthSum
                   && curRooms <= tactics.prevTrackedRooms && bestDamagedDrop > 0) {
            triggeredReason = "room-damaged";
            if (damagedRoomX != 0 || damagedRoomY != 0) {
                ax = damagedRoomX;
                ay = damagedRoomY;
            }
        } else if (!recentAiSale && tactics.prevTrackedRooms > 0 && curRooms < tactics.prevTrackedRooms
                   && tactics.prevTrackedRoomSlabs > 0 && curTotalRoomSlabs < tactics.prevTrackedRoomSlabs) {
            triggeredReason = "room-lost";
        }

        if (triggeredReason && (ax == 0 && ay == 0)) {
            dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
            if (heart) {
                ax = heart->x;
                ay = heart->y;
            }
        }

        tactics.prevHeartHealth = curHeartHp;
        tactics.prevRoomHealthSum = curRoomHealthSum;
        tactics.prevTrackedRooms = curRooms;
        tactics.prevTrackedRoomSlabs = curTotalRoomSlabs;
        tactics.prevRoomHealthCount = curRoomsHealthCount;
        for (int ci = 0; ci < curRoomsHealthCount; ++ci) {
            tactics.prevRoomHealth[ci] = curRoomsHealth[ci];
        }

        if (!triggeredReason) {
            dk2::Pos2us *possHeart = cp->cplayer->getDungeonHeartPosition();
            if (possHeart) {
                int pVisW = 0, pVisH = 0;
                const std::vector<uint8_t> &pVis = getFairVisibilityGrid(cp, tactics, 3, 5, pVisW, pVisH);
                int plGuardC2 = 0;
                for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardC2 < 32; ++plGuardC2) {
                    dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                    if (!other) break;
                    uint16_t nextP = other->nextIdx;
                    pTag = (nextP == pTag) ? 0u : nextP;
                    if (other == cp->cplayer || other->status != 0) continue;
                    if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
                    if (other->creaturePossessed > 0u && other->creaturePossessed < 4096u
                        && dk2::sceneObjectsPresent[other->creaturePossessed]) {
                        dk2::CCreature *pc = (dk2::CCreature *) dk2::sceneObjects[other->creaturePossessed];
                        if (pc && pc->f3C_health > 0 && (pc->stateFlags & 0x00200001u) == 0u) {
                            int px = (int) (pc->f16_pos.x >> 12);
                            int py = (int) (pc->f16_pos.y >> 12);
                            if (isGridCellVisible(pVis, pVisW, pVisH, px, py)) {
                                dk2::MyMapElement *pme = cp->world->v_getMapElem(px, py);
                                bool onOwn = (pme && (pme->_playerIdFFF & 0x0FFFu) == myTag);
                                int dhx = px - (int) possHeart->x;
                                int dhy = py - (int) possHeart->y;
                                if (onOwn || (dhx * dhx + dhy * dhy <= 14 * 14)) {
                                    triggeredReason = "possessed-assassin";
                                    ax = (uint16_t) px;
                                    ay = (uint16_t) py;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }

        if (triggeredReason) {
            tactics.siegeAlarmActive = true;
            tactics.siegeAlarmUntilTick = tick + 140u;
            tactics.siegeAlarmX = ax;
            tactics.siegeAlarmY = ay;
            tactics.siegeAlarmReason = triggeredReason;
            if (shouldLogThrottled(tactics.siegeAlarmLogSet, tactics.lastSiegeAlarmLogTick, tick, 180u)) {
                aiLog("[smart_ai] smart-siege-defense: player=%d tick=%u alarm=%s at=(%u,%u) heartHp=%d rooms=%d",
                      (int) myTag, tick, triggeredReason, (unsigned) ax, (unsigned) ay, curHeartHp, curRooms);
            }
        } else if (tactics.siegeAlarmActive) {
            // v26.0 Wave 4D (#28) + v30.0 Wave E16d-1: Break circular self-latch with strategy.cpp
            // (heartInDanger <- siegeAlarmActive)! NEVER read tactics.situation.heartInDanger here; extend ONLY
            // on live visible enemies near Heart (r <= 10) OR visGrid-validated respondToAttack[] within r <= 14.
            bool activeHeartThreat = false;
            if (heartX != 0 || heartY != 0) {
                int sVisW = 0, sVisH = 0;
                const std::vector<uint8_t> &sVis = getFairVisibilityGrid(cp, tactics, 3, 5, sVisW, sVisH);
                if (!sVis.empty()) {
                    if (countFairEnemyCombatNearTile(cp, sVis, sVisW, sVisH,
                                                     (int) heartX, (int) heartY, 10) > 0) {
                        activeHeartThreat = true;
                    } else {
                        for (int ri = 0; ri < 3; ++ri) {
                            if (cp->respondToAttack[ri]._threatLevel <= 0) continue;
                            if (cp->respondToAttack[ri].x == 0 && cp->respondToAttack[ri].y == 0) continue;
                            int rdx = (int) cp->respondToAttack[ri].x - (int) heartX;
                            int rdy = (int) cp->respondToAttack[ri].y - (int) heartY;
                            if (rdx * rdx + rdy * rdy <= 14 * 14
                                && countFairEnemyCombatNearTile(cp, sVis, sVisW, sVisH,
                                                                (int) cp->respondToAttack[ri].x,
                                                                (int) cp->respondToAttack[ri].y, 8) > 0) {
                                activeHeartThreat = true;
                                break;
                            }
                        }
                    }
                }
            }
            if (activeHeartThreat) {
                tactics.siegeAlarmUntilTick = std::max(tactics.siegeAlarmUntilTick, tick + 60u);
            } else if (tick > tactics.siegeAlarmUntilTick) {
                const char *prevReason = tactics.siegeAlarmReason ? tactics.siegeAlarmReason : "none";
                tactics.siegeAlarmActive = false;
                tactics.siegeAlarmReason = "none";
                aiLog("[smart_ai] smart-siege-defense: clear player=%d tick=%u prev=%s heartHp=%d [e16d-siege-clear]",
                      (int) myTag, tick, prevReason, curHeartHp);
            }
        }
    }

    const char *patch::smart_ai::detail::strategicPostureName(PlayerTactics::StrategicPosture p) {
        switch (p) {
        case PlayerTactics::StrategicPosture::GreedScaleBoom:       return "GreedScale";
        case PlayerTactics::StrategicPosture::DesperateTimingAllIn: return "TimingAllIn";
        case PlayerTactics::StrategicPosture::SurgicalKillPush:     return "SurgicalKill";
        case PlayerTactics::StrategicPosture::AsymmetricGuerrilla:  return "Guerrilla";
        case PlayerTactics::StrategicPosture::SurvivalFortress:     return "SurvivalFort";
        case PlayerTactics::StrategicPosture::AttritionStrangle:
        default: return "Attrition";
        }
    }

    // v29.0 A4-3 (#67, Mine #8) + A5-2 (#1, #2, #6): Unified StrategicPosture Master-to-Adapter Commander!
    void patch::smart_ai::detail::updateUnifiedStrategicPosture(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                       const PlayerEconomyStats *stats, const RoomInventory *inv, uint32_t tick) {
        if (!cp || !cp->cplayer || !cp->world) return;
        // Expire stale enemyDeathballDetected (180t TTL) so SurvivalFortress can NEVER permanently latch!
        if (tactics.enemyDeathballDetected && tick >= tactics.enemyDeathballSeenTick
            && (tick - tactics.enemyDeathballSeenTick) > 180u) {
            tactics.enemyDeathballDetected = false;
        }
        bool freshDeathball = tactics.enemyDeathballDetected
                              && (tick < tactics.enemyDeathballSeenTick || (tick - tactics.enemyDeathballSeenTick) <= 180u);
        // v29.0 A6-13 + A12-10: Anti-Sandwich Turtle — shorten 600u -> 240u & clear immediately if enemies(r=18 of Heart)==0!
        int recentAttackers = 0;
        if (countLivingHostileKeepers(cp) >= 2) {
            for (int ai = 0; ai < 16; ++ai) {
                uint32_t rt = tactics.recentAttackerTick[ai];
                if (rt > 0u && tick >= rt && (tick - rt) <= 240u) ++recentAttackers;
            }
        }
        bool antiSandwichNow = false;
        if (recentAttackers >= 2) {
            if (tactics.situation.heartInDanger) {
                antiSandwichNow = true;
            } else if (dk2::Pos2us *hAS = cp->cplayer->getDungeonHeartPosition()) {
                int vW2 = 0, vH2 = 0;
                const std::vector<uint8_t> &vis2 = getFairVisibilityGrid(cp, tactics, 3, 5, vW2, vH2);
                antiSandwichNow = (countFairEnemyCombatNearTile(cp, vis2, vW2, vH2, (int) hAS->x, (int) hAS->y, 18) > 0);
            }
        }
        // Only trust activePriority == SurvivalSiege when fresh stats exist (prevents self-feeding lock when !stats!).
        bool emergencyNow = tactics.situation.heartInDanger || freshDeathball || antiSandwichNow
                            || (stats != nullptr && tactics.activePriority == PlayerTactics::TacticalPriority::SurvivalSiege);
        if (!emergencyNow && !stats && tactics.activePriority == PlayerTactics::TacticalPriority::SurvivalSiege) {
            tactics.activePriority = PlayerTactics::TacticalPriority::ArchetypeBias;
        }
        bool exitingEmergency = (!emergencyNow && tactics.posture == PlayerTactics::StrategicPosture::SurvivalFortress
                                 && (tactics.lastPostureChangeTick == 0u || tick < tactics.lastPostureChangeTick
                                     || (tick - tactics.lastPostureChangeTick) >= 20u));
        if (!emergencyNow && !exitingEmergency && tactics.lastPostureEvalTick != 0u && tick >= tactics.lastPostureEvalTick
            && (tick - tactics.lastPostureEvalTick) < 90u) {
            return;
        }
        tactics.lastPostureEvalTick = tick;

        PlayerTactics::StrategicPosture want = PlayerTactics::StrategicPosture::AttritionStrangle;
        if (emergencyNow) {
            want = PlayerTactics::StrategicPosture::SurvivalFortress;
        } else {
            const PlayerTactics::BeliefBlackboard &bb = refreshBeliefBlackboard(cp, tactics);
            int minEnemyObsPwr = INT32_MAX;
            int minFreshEnemyObsPwr = INT32_MAX;
            int seenEnemies = 0;
            for (int ei = 0; ei < 16; ++ei) {
                const auto &m = tactics.enemyMemory[ei];
                if (!m.seen) continue;
                ++seenEnemies;
                if (m.observedPower > 0) {
                    minEnemyObsPwr = std::min(minEnemyObsPwr, m.observedPower);
                    uint32_t age = (tick >= m.lastContactTick) ? (tick - m.lastContactTick) : 0u;
                    if (age <= 1200u && m.observedPower >= 350) {
                        minFreshEnemyObsPwr = std::min(minFreshEnemyObsPwr, m.observedPower);
                    }
                }
            }
            bool hasKillzoneActive = false;
            for (int k = 0; k < 4; ++k) {
                if (tactics.killzones[k].fails >= 2u && tactics.killzones[k].untilTick > tick) {
                    hasKillzoneActive = true;
                    break;
                }
            }
            int ownedPortals = countRoomsOfType(cp, CRoom_typeId_Entrance);
            int avgLv10 = stats ? stats->avgLevelTenths : 10;
            int armyCnt = stats ? stats->combatCount : 0;
            bool scalingOnOurSide = tactics.gemEconomyOnline || tactics.hasSafeGem || ownedPortals >= 2;
            bool timeAgainstUs = !scalingOnOurSide && tactics.safeEcoDeficitMode
                                 && tick >= 3600u && armyCnt >= 10 && avgLv10 >= 30;
            // v29.0 A5-2 (#6) + A6-12 + A6-10 + A16-108: int64_t overflow-safe Dominant Force & Weak Enemy checks!
            bool dominantForce = (minFreshEnemyObsPwr < INT32_MAX
                                  && (int64_t) bb.ownCombatPower >= (int64_t) minFreshEnemyObsPwr * 2LL);
            bool dominantPeakReady = (seenEnemies > 0 && armyCnt >= 14 && avgLv10 >= 60
                                      && cp->cplayer->mana >= 15000);
            bool ironBastionSteamroller = (tactics.archetype == PlayerTactics::KeeperArchetype::IronBastion
                                           && avgLv10 >= 50 && armyCnt >= 16);
            bool weakEnemyFound = (minEnemyObsPwr < INT32_MAX && minEnemyObsPwr >= 250
                                   && bb.ownCombatPower >= 1200
                                   && (int64_t) minEnemyObsPwr * 100LL < (int64_t) bb.ownCombatPower * 70LL);
            bool peakKillReady = (armyCnt >= 14 && avgLv10 >= 45 && cp->cplayer->mana >= 70000
                                  && (tactics.ticksToPayday <= 0 || tactics.ticksToPayday > 300 || cp->cplayer->money >= tactics.totalArmyWage));

            if (hasKillzoneActive) {
                want = PlayerTactics::StrategicPosture::AsymmetricGuerrilla;
            } else if (dominantForce || dominantPeakReady || ironBastionSteamroller) {
                want = PlayerTactics::StrategicPosture::SurgicalKillPush;
            } else if (tactics.observedEnemyFortCount >= 6 && armyCnt >= 10) {
                want = PlayerTactics::StrategicPosture::AsymmetricGuerrilla;
            } else if (peakKillReady || (weakEnemyFound && armyCnt >= 12)) {
                want = PlayerTactics::StrategicPosture::SurgicalKillPush;
            } else if (timeAgainstUs) {
                want = PlayerTactics::StrategicPosture::DesperateTimingAllIn;
            } else if (scalingOnOurSide && (seenEnemies == 0 || (avgLv10 < 50 && tick < 9000u))) {
                want = PlayerTactics::StrategicPosture::GreedScaleBoom;
            } else {
                want = PlayerTactics::StrategicPosture::AttritionStrangle;
            }
        }

        bool hysteresisOk = (want == PlayerTactics::StrategicPosture::SurvivalFortress)
                            || exitingEmergency
                            || (tactics.lastPostureChangeTick == 0u || tick < tactics.lastPostureChangeTick
                                || (tick - tactics.lastPostureChangeTick) >= 180u);
        if (want != tactics.posture && hysteresisOk) {
            tactics.posture = want;
            tactics.lastPostureChangeTick = tick;
        }

        // v29.0 A5-2 (#1, #2): Sync opPlanChangeTick, patternChangeTick/patternLogged, and tempoModeLockUntilTick
        // cleanly, and always allow exiting EmergencyDefense when !emergencyNow (fixes 49% SurvivalFortress lock!).
        PlayerTactics::OpPlan prevOpSync = tactics.activeOpPlan;
        switch (tactics.posture) {
        case PlayerTactics::StrategicPosture::SurvivalFortress:
            tactics.activeOpPlan = PlayerTactics::OpPlan::EmergencyDefense;
            tactics.activePriority = PlayerTactics::TacticalPriority::SurvivalSiege;
            break;
        case PlayerTactics::StrategicPosture::SurgicalKillPush:
        case PlayerTactics::StrategicPosture::DesperateTimingAllIn:
            if (!emergencyNow) {
                tactics.activeOpPlan = PlayerTactics::OpPlan::PressAdvantage;
                tactics.activeTempoMode = PlayerTactics::TempoModeKind::TimingPush;
                tactics.tempoModeLockUntilTick = std::max(tactics.tempoModeLockUntilTick, tick + 120u);
            }
            break;
        case PlayerTactics::StrategicPosture::AsymmetricGuerrilla:
            if (!emergencyNow) {
                tactics.activeOpPlan = PlayerTactics::OpPlan::FlankProbe;
                tactics.activePattern = PlayerTactics::TacticalPattern::FlankRecon;
                tactics.patternChangeTick = tick;
                tactics.patternLogged = true;
            }
            break;
        case PlayerTactics::StrategicPosture::GreedScaleBoom:
            if (!emergencyNow) {
                tactics.activeOpPlan = PlayerTactics::OpPlan::ContainChokes;
                tactics.activePattern = PlayerTactics::TacticalPattern::ResourcePush;
                tactics.patternChangeTick = tick;
                tactics.patternLogged = true;
            }
            break;
        case PlayerTactics::StrategicPosture::AttritionStrangle:
        default:
            if (!emergencyNow) {
                if (tactics.activeOpPlan == PlayerTactics::OpPlan::EmergencyDefense) {
                    tactics.activeOpPlan = PlayerTactics::OpPlan::ContainChokes;
                    tactics.opPlanChangeTick = 0u;
                    prevOpSync = tactics.activeOpPlan;  // Allow evaluateOperationalPlan immediate re-eval!
                }
                tactics.activeTempoMode = PlayerTactics::TempoModeKind::StrangleMapControl;
                tactics.tempoModeLockUntilTick = std::max(tactics.tempoModeLockUntilTick, tick + 120u);
            }
            break;
        }
        if (tactics.activeOpPlan != prevOpSync) {
            tactics.opPlanChangeTick = tick;
        }
        (void) inv;
    }

patch::smart_ai::TickScope::TickScope(dk2::MyComputerPlayer *player) : cp(player) {
    if (!cp || !enabled() || !cp->cplayer) return;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return;

    releaseStuckHandThings(cp);
    updateFairVisibilityAndMemory(cp);
    runStaticMapBriefing(cp, *tactics);
    uint32_t tickPre = cp->world ? cp->world->getGameTick() : 0u;
    tickBriefingFlankPlanner(cp, *tactics, tickPre);
    tickFairImprisonPolicy(cp);

    uint32_t tick = cp->world ? cp->world->getGameTick() : 0;
    if (tactics->initialHeartHealth <= 0) {
        (void) patch::smart_ai::getDungeonHeartHpPercent(cp);
    }
    tactics->cachedRoomInvValid = false;
    tactics->cachedEcoStatsValid = false;
    updateSiegeDamageAlarm(cp, *tactics, tick);
    PlayerEconomyStats cachedStats;
    RoomInventory cachedInv;
    bool haveCachedSituation = false;
    if (patch::smart_ai::smartSituationModel() || patch::smart_ai::aiTelemetrySnapshots()) {
        computeSituationAssessment(cp, *tactics, tick, cachedStats, cachedInv);
        haveCachedSituation = true;
        evaluateTwoStageArchetypeSpecialization(cp, *tactics, cachedInv, tick);
    } else if (tick <= 4600u && (tick % 60u) == 0u) {
        RoomInventory specInv;
        collectRoomInventory(cp, specInv);
        evaluateTwoStageArchetypeSpecialization(cp, *tactics, specInv, tick);
    }
    updateMacroStrategy(cp, *tactics, tick,
                        haveCachedSituation ? &cachedStats : nullptr,
                        haveCachedSituation ? &cachedInv : nullptr);
    updateProactiveState(cp, *tactics, tick,
                         haveCachedSituation ? &cachedStats : nullptr,
                         haveCachedSituation ? &cachedInv : nullptr);
    updateOutcomeReflection(cp, *tactics,
                            haveCachedSituation ? &cachedStats : nullptr,
                            haveCachedSituation ? &cachedInv : nullptr,
                            tick);
    updateFairOpponentProfile(cp, *tactics, tick);
    evaluateDoctrinePlanner(cp, *tactics, tick,
                            haveCachedSituation ? &cachedStats : nullptr,
                            haveCachedSituation ? &cachedInv : nullptr);
    if (haveCachedSituation) {
        updateWave2GambitAndTempo(cp, *tactics, cachedStats, cachedInv, tick);
    }
    // v29.0 A4-3 Hotfix: Gate evaluateOperationalPlan when StrategicPosture is already holding an active
    // override (SurvivalFortress / SurgicalKillPush / GreedScaleBoom) so they NEVER oscillate every tick!
    if (tactics->posture == PlayerTactics::StrategicPosture::AttritionStrangle
        || !tactics->lastPostureEvalTick) {
        evaluateOperationalPlan(cp, *tactics, tick,
                                haveCachedSituation ? &cachedStats : nullptr);
    }
    // Audit Fix (3.5): Wire canonical Wave 2 activePriority veto hierarchy into legacy OpPlan
    // so active GambitExecution cleanly overrides passive Economy/Consolidate plans!
    if (tactics->activePriority == PlayerTactics::TacticalPriority::SurvivalSiege) {
        tactics->activeOpPlan = PlayerTactics::OpPlan::EmergencyDefense;
    } else if (tactics->activePriority == PlayerTactics::TacticalPriority::GambitExecution
               && tactics->activeOpPlan != PlayerTactics::OpPlan::EmergencyDefense) {
        tactics->activeOpPlan = PlayerTactics::OpPlan::PressAdvantage;
    }
    // v29.0 A5-2 (#2): Run evaluateTacticalPattern BEFORE updateUnifiedStrategicPosture so posture wins cleanly!
    evaluateTacticalPattern(cp, *tactics, tick,
                            haveCachedSituation ? &cachedStats : nullptr,
                            haveCachedSituation ? &cachedInv : nullptr);
    updateUnifiedStrategicPosture(cp, *tactics,
                                  haveCachedSituation ? &cachedStats : nullptr,
                                  haveCachedSituation ? &cachedInv : nullptr,
                                  tick);
    if (haveCachedSituation && patch::smart_ai::aiTelemetrySnapshots()) {
        tickContextTelemetryEvents(cp, *tactics, cachedStats, cachedInv, tick);
        emitAiTelemetrySnapshot(cp, *tactics, cachedStats, cachedInv, tick);
    }
    if (haveCachedSituation && patch::smart_ai::matchAnalyticsSummary()) {
        emitMatchAnalyticsSummary(cp, *tactics, cachedStats, cachedInv, tick);
    }
    tickGoldStallWatchdog(cp, *tactics, tick);
    tickMacroMoodCare(cp, *tactics, tick);
    updateCounterattack(cp, *tactics, tick);
    evacuateImps(cp, *tactics, tick);

    if (isPeaceTruceActive(tick)) {
        savedFlags2 = cp->flags2;
        savedBuildFlags = cp->buildFlags;
        cp->flags2 |= MCPF2_NeverAttack;
        cp->buildFlags |= MCPBF_IAOnlyAttackAttackers;
        modifiedFlags = true;
    } else if (patch::smart_ai::counterattackAfterDefense() && tactics->counterattackActive
        && (int32_t) (tick - tactics->counterattackEndTick) < 0) {
        savedFlags2 = cp->flags2;
        savedBuildFlags = cp->buildFlags;
        cp->flags2 &= ~MCPF2_NeverAttack;
        cp->buildFlags &= ~MCPBF_IAOnlyAttackAttackers;
        modifiedFlags = true;
    }
}

patch::smart_ai::TickScope::~TickScope() {
    if (!modifiedFlags || !cp) return;
    cp->flags2 = (cp->flags2 & ~MCPF2_NeverAttack)
                 | (savedFlags2 & MCPF2_NeverAttack);
    cp->buildFlags = (cp->buildFlags & ~MCPBF_IAOnlyAttackAttackers)
                     | (savedBuildFlags & MCPBF_IAOnlyAttackAttackers);
}

int patch::smart_ai::TickScope::drillIdleArmy(int budget) {
    if (!cp || !enabled() || !cp->cplayer || !cp->world) return 0;
    if (!idleArmyDrill() || budget <= 0) return 0;
    // Negative threat = active retreat order; positive threats are validated by hasRealCombatImpl() below! (v30.0 Wave E5-4 / BUG-S2-04)
    for (int i = 0; i < 3; ++i) {
        if (cp->respondToAttack[i]._threatLevel < 0) return 0;
    }
    if (hasRealCombatImpl(cp)) return 0;
    if (smartArenaTactics() && smartArenaFirstEconomy()) {
        RoomInventory preRooms;
        collectRoomInventory(cp, preRooms);
        bool canFreeArena = (preRooms.combatPit.rooms > 0 && preRooms.combatPit.used < preRooms.combatPit.capacity);
        if (!canFreeArena) {
            if (cp->cplayer->money <= (int) cp->tendancyMoney) return 0;
            if (smartResourceManagement() && cp->cplayer->money < goldTrainingMinGold()) return 0;
            if ((smartRoomPlanning() || smartArenaTactics()) && shouldHoldGoldForLibrary(cp)) return 0;
        }
    } else {
        if (cp->cplayer->money <= (int) cp->tendancyMoney) return 0;
        if (smartResourceManagement() && cp->cplayer->money < goldTrainingMinGold()) return 0;
        if ((smartRoomPlanning() || smartArenaTactics()) && shouldHoldGoldForLibrary(cp)) return 0;
    }

    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return 0;
    if (tactics->situation.heartInDanger) {
        return 0;
    }
    if ((smartMacroStrategy() && tactics->paydayTight) || patch::smart_ai::isPrePaydayTrainingFreeze(cp)) {
        RoomInventory preRooms;
        collectRoomInventory(cp, preRooms);
        bool canFreeArena = smartArenaTactics() && smartArenaFirstEconomy()
                            && preRooms.combatPit.rooms > 0 && preRooms.combatPit.used < preRooms.combatPit.capacity;
        if (!canFreeArena) return 0;
    }

    uint32_t tick = cp->world->getGameTick();
    int interval = idleArmyDrillInterval();
    if (tactics->drillAttempted
        && (int32_t) (tick - tactics->lastDrillTick) < interval) {
        return 0;
    }

    int idle = countIdleCombatCreatures(cp);
    if (idle <= 0) return 0;

    int request = std::min({idleArmyDrillMoves(), budget, idle});
    if (request <= 0) return 0;

    // Mark first: a failed drop must not cause a retry loop on every tick.
    tactics->drillAttempted = true;
    tactics->lastDrillTick = tick;

    RoomInventory rooms;
    collectRoomInventory(cp, rooms);
    bool hasTrainingRoom = rooms.training.rooms > 0 || rooms.combatPit.rooms > 0;

    auto logDrillState = [&](int sent, const char *reason) {
        int drillPid = (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : 0;
        aiLog("[smart_ai] rear mobilization: player=%d idle army drill tick=%u money=%d threshold=%u "
              "idle=%d requested=%d sent=%d reason=%s "
              "rooms[training=%d %d/%d, combatPit=%d %d/%d, lair=%d %d/%d, "
              "temple=%d %d/%d, hatchery=%d] imps=%d combat=%d",
              drillPid, tick, cp->cplayer->money, (unsigned int) cp->tendancyMoney,
              idle, request, sent, reason,
              rooms.training.rooms, rooms.training.used, rooms.training.capacity,
              rooms.combatPit.rooms, rooms.combatPit.used, rooms.combatPit.capacity,
              rooms.lair.rooms, rooms.lair.used, rooms.lair.capacity,
              rooms.temple.rooms, rooms.temple.used, rooms.temple.capacity,
              rooms.hatchery.rooms,
              cp->cplayer->GetNumberOfCreaturesOfType(1u),
              countLivingCombatCreatures(cp));
        if (tactics->lastThreatUsed) {
            uint32_t age = tick >= tactics->lastThreatTick
                           ? tick - tactics->lastThreatTick : 0;
            aiLog("[smart_ai] last threat scan: player=%d tick=%u threat=%d,%d considered=%d age=%u ticks",
                  drillPid, tick,
                  (int) tactics->lastThreatX, (int) tactics->lastThreatY,
                  tactics->lastThreatConsidered, age);
        }
    };

    // The original routine only sends creatures to training rooms or the
    // combat pit. Calling it when neither exists consumes an AI action and
    // always returns the full budget, which was visible in the battle log.
    if (idleArmyDrillRequireRoom() && !hasTrainingRoom) {
        // v19.9: Skip silently when no Training/CombatPit exists (eliminated 236 idle no-training-room lines).
        return 0;
    }

    // fun_4FF5C0_drop1_1 is the original "move creatures to a training room
    // or combat pit" routine already used in MyComputerPlayer::tick().
    // When smart-arena-tactics is active, use the role/level/health-aware
    // dispatcher instead.
    int sent = 0;
    const char *doneReason = "original-returned-budget";
    if (smartArenaTactics()) {
        char remaining = dispatchSmartArenaTraining(cp, (char) request);
        sent = request - (int) (unsigned char) remaining;
        if (sent < 0) sent = 0;
        if (sent > request) sent = request;
        doneReason = sent > 0 ? "smart-arena-sent" : "smart-arena-none";
    } else {
        char remaining = cp->fun_4FF5C0_drop1_1((char) request);
        sent = request - (int) (unsigned char) remaining;
        if (sent < 0) sent = 0;
        if (sent > request) sent = request;
        if (sent > 0) doneReason = "sent";
    }

    logDrillState(sent, doneReason);
    return sent;
}

int patch::smart_ai::creatureHealthPercent(const dk2::CCreature *creature) {
    if (!creature) return 0;
    int maxHealth = maxHealthFor(creature);
    if (maxHealth <= 0) return 0;
    int health = creature->f3C_health;
    if (health <= 0) return 0;
    if (health > maxHealth) health = maxHealth;
    // v29.0 A16-127: Living creatures (f3C_health > 0) report >= 1% HP so 0% strictly means dead/0 HP!
    return std::clamp(std::max(1, health * 100 / maxHealth), 1, 100);
}

int patch::smart_ai::creatureCombatScore(const dk2::CCreature *creature) {
    if (!creature) return 0;
    int healthPercent = creatureHealthPercent(creature);
    int level = std::clamp((int) creature->level, 1, 10);
    int defence = std::min(defenceFor(creature), 500);
    int attackRangeSquared = creature->fight.attackRangeSquared;
    int rangeBonus = 0;
    if (attackRangeSquared > 0) {
        // A positive squared attack range means the creature can strike
        // beyond its own tile. Keep the bonus small: it is only a tie-breaker
        // inside the configured distance band, never a replacement for range.
        rangeBonus = std::min(10, attackRangeSquared >> 12);
    }
    return healthPercent * 2 + level * 10 + defence + rangeBonus;
}

patch::smart_ai::DropRole patch::smart_ai::creatureDropRole(const dk2::CCreature *creature) {
    if (!creature) return DropRole::Melee;
    int tid = (int) creature->typeId;
    // v28.0 Phase A (A4) + F11 (#59): Dark Mistress (4)/Dominique (38) and Maiden (45) have NO ranged
    // attack until Lv 4 — treat Lv 1-3 (with attackRangeSquared == 0 for Maiden) as Melee!
    if (tid == 4 /*DarkMistress*/ || tid == 38 /*Dominique*/) {
        return (creature->level >= 4) ? DropRole::RangedOrMagic : DropRole::Melee;
    }
    if (tid == 45 /*Maiden*/) {
        return (creature->level >= 4 || creature->fight.attackRangeSquared > 0)
               ? DropRole::RangedOrMagic : DropRole::Melee;
    }
    // v23.2/v24.2 + v26.0 Wave 4H-A (#66): Explicit innate Ranged/Magic (including Monk 19 backline healer!)
    if (tid == 5 /*Warlock*/ || tid == 6 /*DarkElf*/
        || tid == 8 /*Vampire*/ || tid == 16 /*Wizard*/ || tid == 17 /*Elf*/
        || tid == 19 /*Monk*/ || tid == 20 /*Fairy*/ || tid == 23 /*DarkAngel*/
        || tid == 34 /*Almeric*/ || tid == 36 /*Zenobia*/
        || tid == 42 /*Kessler*/ || tid == 44 /*Zachariah*/) {
        return DropRole::RangedOrMagic;
    }
    // v26.0 Wave 4H-A (#66 P0 CORE FIX): Innate Melee tanks/fighters ALWAYS stay DropRole::Melee even after
    // casting level-up abilities (timeLastFiredSpell[i] > 0) — fixes BlackKnight/BileDemon/Salamander turning
    // into RangedOrMagic and breaking meleeCount, countFriendlyTanksNear, proxy-drop, sniper-drop & combatIndex!
    switch (tid) {
    case 2: case 3: case 7: case 9: case 10: case 11: case 13: case 14: case 15:
    case 18: case 21: case 22: case 24: case 25: case 26: case 27: case 28:
    case 29: case 30: case 31: case 33: case 35: case 37: case 39: case 40:
    case 41: case 43:
        return DropRole::Melee;
    default:
        break;
    }
    if (creature->fight.attackRangeSquared > 0) return DropRole::RangedOrMagic;
    for (int i = 0; i < 3; ++i) {
        if (creature->timeLastFiredSpell[i] > 0) return DropRole::RangedOrMagic;
    }
    return DropRole::Melee;
}

const char *patch::smart_ai::dropRoleName(DropRole role) {
    switch (role) {
    case DropRole::RangedOrMagic: return "ranged/magic";
    case DropRole::Melee:
    default: return "melee";
    }
}

int patch::smart_ai::targetScoringPenalty(const dk2::CCreature *creature) {
    if (!creature) return 0;
    int healthPercent = creatureHealthPercent(creature);
    int level = std::clamp((int) creature->level, 1, 10);
    int penalty = 0;
    // Health is the primary signal. The weight is expressed in squared tiles
    // so the result can be added directly to distanceToThreatSq(). The
    // coefficients are configurable; defaults preserve the battle-verified
    // behavior.
    if (healthPercent < 100) {
        penalty += (100 - healthPercent) * scoringHealthWeight();
    }
    int criticalHp = scoringCriticalHealthPercent();
    if (criticalHp > 0 && healthPercent <= criticalHp) {
        penalty += scoringCriticalPenalty();
    }
    if (level <= 1) penalty += scoringNovicePenalty();
    else if (level == 2) penalty += scoringLevel2Penalty();
    // v30.0 Wave E14-6: Deprioritize fragile Lv1-3 Dark Mistress (typeId == 4) as a frontline tank!
    // Lv4+ Mistress (unlocked Lightning) carries zero penalty.
    if (creature->typeId == CCreature_typeId_DarkMistress && level <= 3) {
        penalty += 180;
    }
    return penalty;
}

int patch::smart_ai::targetScoringCost(const dk2::CCreature *creature, int distanceSq) {
    if (distanceSq < 0) distanceSq = 0;
    int64_t cost = (int64_t) distanceSq + (int64_t) targetScoringPenalty(creature);
    return (int) std::min<int64_t>(cost, INT32_MAX);
}

int patch::smart_ai::computeRoleDropPositions(const dk2::CCreature *creature,
                                              uint16_t baseX, uint16_t baseY,
                                              DropPosition *out, int capacity) {
    if (!out || capacity <= 0) return 0;
    DropRole role = creatureDropRole(creature);
    if (role != DropRole::RangedOrMagic) return 0;

    int baseTileX = (int) baseX;
    int baseTileY = (int) baseY;
    int creatureX = creature ? (int) (creature->f16_pos.x >> 12) : baseTileX;
    int creatureY = creature ? (int) (creature->f16_pos.y >> 12) : baseTileY;

    // Move away from the threat along the defender's approach axis. If the
    // defender is already on the threat tile (or the signal is missing), use
    // a deterministic sideways step instead.
    int deltaX = creatureX - baseTileX;
    int deltaY = creatureY - baseTileY;
    int dirX = 0;
    int dirY = 0;
    if (std::abs(deltaX) >= std::abs(deltaY)) {
        dirX = deltaX < 0 ? -1 : 1;
    } else {
        dirY = deltaY < 0 ? -1 : 1;
    }
    int sideX = -dirY;
    int sideY = dirX;

    struct TileOffset {
        int x;
        int y;
    };
    TileOffset tiles[3] = {
        {baseTileX + dirX, baseTileY + dirY},
        {baseTileX + sideX, baseTileY + sideY},
        {baseTileX + dirX + sideX, baseTileY + dirY + sideY},
    };

    int count = 0;
    for (const TileOffset &tile : tiles) {
        if (tile.x < 0 || tile.y < 0) continue;
        if (tile.x > 0xFFFF || tile.y > 0xFFFF) continue;
        bool duplicate = false;
        for (int i = 0; i < count; ++i) {
            if (out[i].x == (uint16_t) tile.x && out[i].y == (uint16_t) tile.y) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;
        out[count].x = (uint16_t) tile.x;
        out[count].y = (uint16_t) tile.y;
        out[count].role = role;
        ++count;
        if (count >= capacity) break;
    }
    return count;
}

int patch::smart_ai::computeTacticalDropPositions(dk2::MyComputerPlayer *cp,
                                                  const dk2::CCreature *creature,
                                                  uint16_t baseX, uint16_t baseY,
                                                  DropPosition *out, int capacity) {
    if (!out || capacity <= 0) return 0;
    if (!cp || !cp->cplayer || !cp->world || !creature) {
        return computeRoleDropPositions(creature, baseX, baseY, out, capacity);
    }

    PlayerTactics *tactics = findOrCreateTactics(cp);
    DropRole role = creatureDropRole(creature);
    uint16_t myTag = cp->cplayer->f0_tagId;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();

    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> *visGridPtr = nullptr;
    if (tactics) {
        visGridPtr = &getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    }

    // Gather strictly fair-visible enemy positions near the threat (radius <= 6), flagging Horned Reapers!
    struct Pos2 {
        int x = 0;
        int y = 0;
        bool isReaper = false;
    };
    Pos2 enemies[24];
    int enemyCount = 0;
    int enemySumX = 0;
    int enemySumY = 0;
    if (visGridPtr && !visGridPtr->empty()) {
        int plGuardC3 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardC3 < 32; ++plGuardC3) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextP = other->nextIdx;
            pTag = (nextP == pTag) ? 0u : nextP;
            if (other == cp->cplayer || other->status != 0) continue;
            if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
            uint16_t cTag = other->ownedCreature_first;
            for (int guard = 0; guard < 256 && cTag > 0 && enemyCount < 24; ++guard) {
                dk2::CCreature *ec = (dk2::CCreature *) getSceneObjectSafe(cTag);
                if (!ec) break;
                uint16_t nextTag = ec->fC_playerNodeY;
                if (ec->f3C_health > 0 && !isUnconsciousBody(ec)
                    && !isEnemyHiddenOrCaptive(ec)
                    && !isWorker(ec)) {
                    int ex = (int) (ec->f16_pos.x >> 12);
                    int ey = (int) (ec->f16_pos.y >> 12);
                    if (std::max(std::abs(ex - (int) baseX), std::abs(ey - (int) baseY)) <= 6
                        && isGridCellVisible(*visGridPtr, visW, visH, ex, ey)) {
                        bool isRpr = isCreatureHornedReaper(cp->world, ec);
                        enemies[enemyCount++] = {ex, ey, isRpr};
                        enemySumX += ex;
                        enemySumY += ey;
                    }
                }
                if (nextTag == cTag) break;
                cTag = nextTag;
            }
        }
    }

    // Gather friendly combat units already near the fight to detect pincer/flank opportunities.
    int allySumX = 0;
    int allySumY = 0;
    int allyNearCount = 0;
    for (dk2::CCreature *ac : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(ac) || ac == creature) continue;
        if (isUnconsciousBody(ac)) continue;
        int ax = (int) (ac->f16_pos.x >> 12);
        int ay = (int) (ac->f16_pos.y >> 12);
        if (std::max(std::abs(ax - (int) baseX), std::abs(ay - (int) baseY)) <= 4) {
            allySumX += ax;
            allySumY += ay;
            ++allyNearCount;
        }
    }

    int threatX = (enemyCount > 0) ? (enemySumX / enemyCount) : (int) baseX;
    int threatY = (enemyCount > 0) ? (enemySumY / enemyCount) : (int) baseY;
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    int heartX = heart ? (int) heart->x : (int) baseX;
    int heartY = heart ? (int) heart->y : (int) baseY;

    auto enemyCountAtDist = [&](int tx, int ty, int chebR) {
        int cnt = 0;
        for (int i = 0; i < enemyCount; ++i) {
            if (std::max(std::abs(enemies[i].x - tx), std::abs(enemies[i].y - ty)) <= chebR) ++cnt;
        }
        return cnt;
    };
    auto isNarrowCorridor = [&](int tx, int ty) {
        if (tx <= 1 || ty <= 1 || tx >= mapW - 2 || ty >= mapH - 2) return false;
        bool solidN = isSolidOrBlockedTile(cp->world, tx, ty - 1);
        bool solidS = isSolidOrBlockedTile(cp->world, tx, ty + 1);
        bool solidW = isSolidOrBlockedTile(cp->world, tx - 1, ty);
        bool solidE = isSolidOrBlockedTile(cp->world, tx + 1, ty);
        return (solidN && solidS && !solidW && !solidE) || (solidW && solidE && !solidN && !solidS);
    };

    struct ScoredTile {
        uint16_t x = 0;
        uint16_t y = 0;
        int score = INT32_MIN;
    };
    ScoredTile cands[121];
    int candCount = 0;

    // v28.0 Phase F9 (#49a): Expand RangedOrMagic scanR 3 -> 5 (with cands[121]!) so casters drop safely
    // at dEn=3..5 behind melee instead of dEn=1..2 -> instant kite-back ping-pong!
    int scanR = (role == DropRole::RangedOrMagic) ? 5 : (smartWaveDefense() ? 3 : 2);
    int toHeartX = heartX - threatX;
    int toHeartY = heartY - threatY;
    int allyVecX = (allyNearCount > 0) ? (allySumX / allyNearCount - threatX) : 0;
    int allyVecY = (allyNearCount > 0) ? (allySumY / allyNearCount - threatY) : 0;
    bool waveRallyStage = smartWaveDefense() && enemyCount >= 4 && allyNearCount < 2
                          && !isThreatNearHeart(cp, baseX, baseY);
    // v29.0 A16-80 (Possessed Intercept-Ahead): Detect visible non-worker Possessed intruder on our own tiles
    // near threat -> reward tiles 2-4 steps AWAY from Heart (blocking kiter's exit corridor!).
    bool possessedOnOwnNear = false;
    {
        dk2::MyMapElement *tmeP = cp->world->v_getMapElem(threatX, threatY);
        bool threatOnOwn = (tmeP && (uint16_t) (tmeP->_playerIdFFF & 0x0FFFu) == myTag);
        if (threatOnOwn && tactics) {
            int visWP = 0, visHP = 0;
            const std::vector<uint8_t> &visGridP = getFairVisibilityGrid(cp, *tactics, 3, 5, visWP, visHP);
            int plGuardC4 = 0;
            for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0u && plGuardC4 < 32; ++plGuardC4) {
                dk2::CPlayer *othP = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                if (!othP) break;
                uint16_t nextP = othP->nextIdx;
                pTag = (nextP == pTag) ? 0u : nextP;
                if (othP == cp->cplayer || othP->status != 0 || !isHostileKeeperId(cp, othP->f0_tagId)) continue;
                if (othP->creaturePossessed > 0u && othP->creaturePossessed < 4096u
                    && dk2::sceneObjectsPresent[othP->creaturePossessed]) {
                    dk2::CCreature *pcP = (dk2::CCreature *) dk2::sceneObjects[othP->creaturePossessed];
                    if (pcP && pcP->f3C_health > 0 && !isWorker(pcP)) {
                        int px = (int) (pcP->f16_pos.x >> 12), py = (int) (pcP->f16_pos.y >> 12);
                        if (std::max(std::abs(px - threatX), std::abs(py - threatY)) <= 5
                            && isGridCellVisible(visGridP, visWP, visHP, px, py)) {
                            possessedOnOwnNear = true;
                            break;
                        }
                    }
                }
            }
        }
    }
    // v28.0 Phase A (A1) + F11 (#59) + v30.0 Wave E18-3: STRICTLY reject drop tiles separated by solid walls!
    // Deleted the old !anyWalkReachable bypass that disabled the BFS filter when an enemy was behind rock/wall.
    int maxDropWalk = (role == DropRole::RangedOrMagic) ? 12 : 10;
    const PlayerTactics::CachedWalkField *tactWf = nullptr;
    const PlayerTactics::CachedWalkField *tactHeartWf = nullptr;
    bool threatNearOwnHeart = false;
    if (tactics) {
        int tVisW = 0, tVisH = 0;
        const std::vector<uint8_t> &tVis = getFairVisibilityGrid(cp, *tactics, 3, 5, tVisW, tVisH);
        tactWf = ensureThreatWalkField(cp, *tactics, tVis, tVisW, tVisH, threatX, threatY);
        dk2::Pos2us *ownH = cp->cplayer->getDungeonHeartPosition();
        if (ownH && std::max(std::abs(threatX - (int) ownH->x), std::abs(threatY - (int) ownH->y)) <= 8) {
            threatNearOwnHeart = true;
            tactHeartWf = ensureHeartWalkField(cp, *tactics, tVis, tVisW, tVisH);
        }
    }

    for (int dy = -scanR; dy <= scanR; ++dy) {
        for (int dx = -scanR; dx <= scanR; ++dx) {
            int tx = (int) baseX + dx;
            int ty = (int) baseY + dy;
            if (tx < 1 || ty < 1 || tx >= mapW - 1 || ty >= mapH - 1) continue;
            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
            if (!dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) creature, tx, ty)) continue;
            // Match dropTileSafe() filters so top-ranked candidates never waste slots on
            // nav-blocked tiles or room objects/doors.
            dk2::MyMapElement *dropElem = cp->world->v_getMapElem(tx, ty);
            if (!dropElem || (dropElem->_playerIdFFF & 0x0FFFu) != myTag) continue;
            if (dropElem->sub_454110()) continue;
            if (cp->world->cmap.pNavigationSystem
                && (cp->world->cmap.pNavigationSystem->map.mapBuf[
                        ty * cp->world->cmap.pNavigationSystem->map.width + tx] & 8) != 0) {
                continue;
            }
            uint8_t wd = tactWf ? tactWf->sample(tx, ty) : PlayerTactics::CachedWalkField::kInf;
            bool heartHallOk = (threatNearOwnHeart && tactHeartWf && tactHeartWf->sample(tx, ty) <= 12u);
            if (tactWf && wd > (uint8_t) maxDropWalk && !heartHallOk) continue;

            int onEnemy = enemyCountAtDist(tx, ty, 0);
            int adjEnemy = enemyCountAtDist(tx, ty, 1);
            int distFromThreat = std::max(std::abs(tx - threatX), std::abs(ty - threatY));

            int score = (wd <= (uint8_t) maxDropWalk) ? (-(int) wd * 20) : 0;
            // v28.0 Phase F11 (#55) + v30.0 Wave E15-P2-3: Unified Reaper avoidance radius r = 4!
            int reaperAvoidR = 4;
            for (int ri = 0; ri < enemyCount; ++ri) {
                if (enemies[ri].isReaper
                    && std::max(std::abs(enemies[ri].x - tx), std::abs(enemies[ri].y - ty)) <= reaperAvoidR) {
                    score -= 2500;
                    break;
                }
            }
            // Core rule: NEVER drop directly on top of an enemy-occupied tile (free get-up stun damage).
            if (onEnemy > 0) {
                score -= 900 * onEnemy;
            }
            if (role == DropRole::RangedOrMagic) {
                // v28.0 Phase F9 (#49a): Strongly prefer safe backline tiles (dEn=3..5, adjEnemy==0) so
                // threat drop never dumps casters in melee range -> 2,253x kite-back ping-pongs!
                if (adjEnemy > 0) score -= 1500 * adjEnemy;
                if (distFromThreat == 3 || distFromThreat == 4) score += 180;
                else if (distFromThreat == 5) score += 120;
                else if (distFromThreat == 2) score += 90;
                else if (distFromThreat == 1) score -= 120;
                else if (distFromThreat == 0) score -= 500;
                int relX = tx - threatX;
                int relY = ty - threatY;
                if (relX * toHeartX + relY * toHeartY > 0) score += 90;
            } else {
                int relX = tx - threatX;
                int relY = ty - threatY;
                bool towardHeart = (relX * toHeartX + relY * toHeartY > 0);
                if (waveRallyStage) {
                    // Anti-trickle wave rally: against a large enemy pack (>= 4) when no allies
                    // have formed a line yet, stage 2-3 tiles toward Heart instead of diving solo.
                    if (adjEnemy > 0) score -= 240 * adjEnemy;
                    if (distFromThreat == 2 || distFromThreat == 3) score += 170;
                    else if (distFromThreat == 1) score -= 60;
                    else if (distFromThreat == 0) score -= 450;
                    if (towardHeart) score += 150;
                } else {
                    // v29.0 A16-37 (Safe Drop Inequality): NEVER drop a melee defender into r<=2 of >=3 enemies!
                    // 40t drop-stun inside 3+ enemies melts 100% -> 9-22% HP before swinging once (346x in random30)!
                    int enR2 = enemyCountAtDist(tx, ty, 2);
                    if (enR2 >= 3) {
                        score -= 420 * (enR2 - 2);
                        if (adjEnemy > 0) score -= 360 * adjEnemy;
                        if (distFromThreat == 3 || distFromThreat == 4) score += 240;
                        else if (distFromThreat <= 1) score -= 220;
                        if (towardHeart) score += 160;
                    } else {
                        // v29.0 A16-52: Prefer adjEnemy == 0 && distFromThreat 2..3 (+180) over touching enemy melee
                        // (adjEnemy >= 1 -> -260) so 40t drop-stun finishes cleanly before first enemy swing!
                        if (adjEnemy == 0 && (distFromThreat == 2 || distFromThreat == 3)) score += 180;
                        else if (distFromThreat == 1) score += 90;
                        else if (distFromThreat == 2) score += 120;
                        else if (distFromThreat == 0) score -= 350;
                        if (adjEnemy >= 1) score -= 260 * adjEnemy;
                        if (possessedOnOwnNear && !towardHeart && distFromThreat >= 2 && distFromThreat <= 4) {
                            score += 220;  // v29.0 A16-80: Cut off Possessed kiter's retreat vector!
                        } else if (towardHeart) {
                            score += 90;
                        }
                    }

                    // Pincer / flank / cut-off bonus: if allies already engage from one side,
                    // drop on the opposite side or narrow corridor to block enemy retreat.
                    if (allyNearCount >= 1 && (allyVecX != 0 || allyVecY != 0)) {
                        int dotAlly = relX * allyVecX + relY * allyVecY;
                        if (dotAlly < 0 && onEnemy == 0) {
                            score += 140;  // pincer flank behind/opposite the enemy
                        }
                    }
                }
                if (isNarrowCorridor(tx, ty) && onEnemy == 0) {
                    score += 90;  // seal narrow corridor
                }
            }

            if (candCount < 121) {
                cands[candCount++] = {(uint16_t) tx, (uint16_t) ty, score};
            }
        }
    }

    if (candCount == 0) {
        return computeRoleDropPositions(creature, baseX, baseY, out, capacity);
    }

    std::sort(cands, cands + candCount,
              [](const ScoredTile &a, const ScoredTile &b) { return a.score > b.score; });

    int outCount = std::min(candCount, capacity);
    for (int i = 0; i < outCount; ++i) {
        out[i].x = cands[i].x;
        out[i].y = cands[i].y;
        out[i].role = role;
    }
    return outCount;
}

const uint8_t *patch::smart_ai::detail::computeLocalWalkDist(
    dk2::MyComputerPlayer *cp, PlayerTactics &tactics, int originX, int originY, int maxSteps
) {
    if (!cp || !cp->world || !cp->cplayer) return nullptr;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    if (mapW <= 4 || mapH <= 4 || originX < 0 || originY < 0 || originX >= mapW || originY >= mapH) {
        return nullptr;
    }
    int clampedSteps = std::clamp(maxSteps, 1, 12);
    uint32_t tick = cp->world->getGameTick();
    for (int wi = 0; wi < 4; ++wi) {
        const auto &slot = tactics.localWalkCache[wi];
        if (slot.valid && slot.tick == tick
            && (int) slot.originX == originX
            && (int) slot.originY == originY
            && (int) slot.maxSteps >= clampedSteps) {
            return slot.dist;
        }
    }

    auto &slot = tactics.localWalkCache[tactics.localWalkCacheNext & 3u];
    tactics.localWalkCacheNext = (uint8_t) ((tactics.localWalkCacheNext + 1u) & 3u);
    uint8_t *dist = slot.dist;
    std::memset(dist, 255, 25 * 25);
    slot.valid = true;
    slot.tick = tick;
    slot.originX = (uint16_t) originX;
    slot.originY = (uint16_t) originY;
    slot.maxSteps = (uint8_t) clampedSteps;

    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);
    uint16_t myTag = cp->cplayer->f0_tagId;
    uint16_t neutralTag = dk2::g_neutralPlayerId;

    // Pre-mark locked doors & live-visible hostile doors inside the 25x25 window (O(doors), zero Fog-of-War X-ray!)
    uint8_t doorBlocked[25 * 25] = {};
    int plGuardC5 = 0;
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardC5 < 32; ++plGuardC5) {
        auto *pl = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!pl) break;
        uint16_t nextP = pl->nextIdx;
        pTag = (nextP == pTag) ? 0u : nextP;
        uint16_t dTag = pl->ownedDoor_first;
        for (int g = 0; g < 128 && dTag > 0; ++g) {
            auto *dr = (dk2::CDoor *) getSceneObjectSafe(dTag);
            if (!dr) break;
            uint16_t nextD = dr->fC_playerNodeY;
            if (dr->blueprint == 0 && dr->f3C_health > 0) {
                int drX = (int) (dr->f16_pos.x >> 12);
                int drY = (int) (dr->f16_pos.y >> 12);
                int dx = drX - originX + 12;
                int dy = drY - originY + 12;
                if (dx >= 0 && dy >= 0 && dx < 25 && dy < 25) {
                    bool hostileDoor = (dr->f24_playerId != myTag && dr->f24_playerId != neutralTag);
                    // v28.0 Phase D (D2): NEVER peek at enemy doors / doorLock through Fog of War!
                    if (hostileDoor && !isGridCellVisible(visGrid, visW, visH, drX, drY)) {
                        if (nextD == dTag) break;
                        dTag = nextD;
                        continue;
                    }
                    if (hostileDoor || dr->doorLock != 0) {
                        doorBlocked[dy * 25 + dx] = 1u;
                    }
                }
            }
            if (nextD == dTag) break;
            dTag = nextD;
        }
    }

    auto isWalkableCell = [&](int wx, int wy) -> bool {
        if (wx < 1 || wy < 1 || wx >= mapW - 1 || wy >= mapH - 1) return false;
        int lx = wx - originX + 12;
        int ly = wy - originY + 12;
        if (lx < 0 || ly < 0 || lx >= 25 || ly >= 25) return false;
        if (doorBlocked[ly * 25 + lx]) return false;
        // Strictly obey live Fog of War ALWAYS (even when briefing=true!) — never X-ray newly dug enemy tunnels!
        if (!isTileExplored(tactics, wx, wy) && !isGridCellVisible(visGrid, visW, visH, wx, wy)) {
            return false;
        }
        dk2::MyMapElement *me = cp->world->v_getMapElem(wx, wy);
        if (!me) return false;
        dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
        if (isTerrainWalkableFloor(td)) return true;
        uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
        if (isValidRoomTag(rTag)) {
            const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rTag];
            if (br && !br->destroyed && !br->beingDeleted
                && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                return true;
            }
        }
        return false;
    };

    int q[25 * 25];
    int qHead = 0, qTail = 0;
    static const int kDx[4] = {1, -1, 0, 0};
    static const int kDy[4] = {0, 0, 1, -1};

    if (isWalkableCell(originX, originY)) {
        dist[12 * 25 + 12] = 0u;
        q[qTail++] = 12 * 25 + 12;
    } else {
        // Origin may sit on a Heart pedestal, wall, lava, or locked door: seed from walkable 4-neighbors!
        for (int d = 0; d < 4; ++d) {
            int nx = originX + kDx[d];
            int ny = originY + kDy[d];
            if (isWalkableCell(nx, ny)) {
                int idx = (12 + kDy[d]) * 25 + (12 + kDx[d]);
                if (dist[idx] == 255u) {
                    dist[idx] = 1u;
                    q[qTail++] = idx;
                }
            }
        }
    }

    while (qHead < qTail) {
        int cur = q[qHead++];
        uint8_t cd = dist[cur];
        if ((int) cd >= clampedSteps) continue;
        int lx = cur % 25;
        int ly = cur / 25;
        int wx = originX + (lx - 12);
        int wy = originY + (ly - 12);
        for (int d = 0; d < 4; ++d) {
            int nlx = lx + kDx[d];
            int nly = ly + kDy[d];
            if (nlx < 0 || nly < 0 || nlx >= 25 || nly >= 25) continue;
            int nidx = nly * 25 + nlx;
            if (dist[nidx] != 255u) continue;
            if (!isWalkableCell(wx + kDx[d], wy + kDy[d])) continue;
            dist[nidx] = (uint8_t) (cd + 1u);
            q[qTail++] = nidx;
        }
    }
    return dist;
}

bool patch::smart_ai::findNearestSafeOwnDropTile(dk2::MyComputerPlayer *cp,
                                                 const dk2::CCreature *creature,
                                                 uint16_t threatX, uint16_t threatY,
                                                 int maxRadius,
                                                 uint16_t &outX, uint16_t &outY) {
    if (!cp || !cp->cplayer || !cp->world || !creature || maxRadius <= 0) return false;
    uint16_t myTag = cp->cplayer->f0_tagId;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    const PlayerTactics::CachedWalkField *threatWf = nullptr;
    const PlayerTactics::CachedWalkField *heartWf = nullptr;
    if (tactics) {
        int nVisW = 0, nVisH = 0;
        const std::vector<uint8_t> &nVis = getFairVisibilityGrid(cp, *tactics, 3, 5, nVisW, nVisH);
        threatWf = ensureThreatWalkField(cp, *tactics, nVis, nVisW, nVisH, (int) threatX, (int) threatY);
        heartWf = ensureHeartWalkField(cp, *tactics, nVis, nVisW, nVisH);
    }

    uint8_t bestWalk = 255u;
    int bestWalkDistSq = INT32_MAX;
    uint16_t walkX = 0, walkY = 0;

    int bestFallbackDistSq = INT32_MAX;
    bool foundFallback = false;
    uint16_t fbX = 0, fbY = 0;

    for (int r = 1; r <= maxRadius; ++r) {
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                int tx = (int) threatX + dx;
                int ty = (int) threatY + dy;
                if (tx < 1 || ty < 1 || tx >= mapW - 1 || ty >= mapH - 1) continue;
                if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag) continue;
                if (me->sub_454110()) continue;
                if (cp->world->cmap.pNavigationSystem
                    && (cp->world->cmap.pNavigationSystem->map.mapBuf[
                            ty * cp->world->cmap.pNavigationSystem->map.width + tx] & 8) != 0) {
                    continue;
                }
                if (!dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) creature, tx, ty)) continue;
                int dSq = dx * dx + dy * dy;
                uint8_t wd = threatWf ? threatWf->sample(tx, ty) : PlayerTactics::CachedWalkField::kInf;
                if (wd <= 12u) {
                    if (wd < bestWalk || (wd == bestWalk && dSq < bestWalkDistSq)) {
                        bestWalk = wd;
                        bestWalkDistSq = dSq;
                        walkX = (uint16_t) tx;
                        walkY = (uint16_t) ty;
                    }
                }
                // v30.0 Wave E18-6: Reject wall-piercing fallback candidates (require heartWalkField R=16 reachability!)
                if (heartWf && heartWf->sample(tx, ty) <= 16u && dSq < bestFallbackDistSq) {
                    bestFallbackDistSq = dSq;
                    fbX = (uint16_t) tx;
                    fbY = (uint16_t) ty;
                    foundFallback = true;
                }
            }
        }
        // Early stop once we have a same-corridor walkable tile with short path!
        if (bestWalk <= (uint8_t) (r + 2)) break;
    }
    if (bestWalk <= 12u) {
        outX = walkX;
        outY = walkY;
        return true;
    }
    if (foundFallback) {
        // v28.0 Phase F1 (#9): Never dump Melee troops onto a lava/water shore facing an unreachable enemy
        // across liquid (bestWalk == 255) unless Heart is threatened or creature is a lava-walking Salamander(11/39)!
        // For Ranged/Magic, allow shore drop ONLY at close range (<=6) when enemy ranged/bridge threat is live or near Heart.
        dk2::Pos2us *ownHeart = cp->cplayer->getDungeonHeartPosition();
        bool nearHeart = (ownHeart
                          && std::max(std::abs((int) threatX - (int) ownHeart->x),
                                      std::abs((int) threatY - (int) ownHeart->y)) <= 12);
        bool isSalamander = (creature->typeId == 11u || creature->typeId == 39u);
        if (!nearHeart && !isSalamander) {
            if (creatureDropRole(creature) == DropRole::Melee) {
                return false;
            }
            if (bestFallbackDistSq > 6 * 6) {
                return false;
            }
            bool allowRangedShore = false;
            if (tactics) {
                int rVisW = 0, rVisH = 0;
                const std::vector<uint8_t> &rVisGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, rVisW, rVisH);
                if (countFairEnemyRangedNearTile(cp, rVisGrid, rVisW, rVisH, (int) threatX, (int) threatY, 4) > 0) {
                    allowRangedShore = true;
                } else {
                    for (int by = -3; by <= 3 && !allowRangedShore; ++by) {
                        for (int bx = -3; bx <= 3; ++bx) {
                            int ux = (int) threatX + bx, uy = (int) threatY + by;
                            if (ux < 1 || uy < 1 || ux >= mapW - 1 || uy >= mapH - 1) continue;
                            if (!isGridCellVisible(rVisGrid, rVisW, rVisH, ux, uy)) continue;
                            dk2::MyMapElement *bme = cp->world->v_getMapElem(ux, uy);
                            uint16_t brTag = bme ? (uint16_t) (bme->_roomIdFFF & 0x0FFFu) : 0u;
                            if (brTag != 0u && isValidRoomTag(brTag)) {
                                const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[brTag];
                                if (br && !br->destroyed && br->playerId != myTag
                                    && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                                    allowRangedShore = true;
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            if (!allowRangedShore) return false;
        }
        outX = fbX;
        outY = fbY;
        return true;
    }
    return false;
}

void patch::smart_ai::logRoleDrop(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature,
                                  uint16_t baseX, uint16_t baseY,
                                  uint16_t dropX, uint16_t dropY,
                                  bool adjusted, bool fallback) {
    if (!cp || !creature) return;
    if (!enabled() || !roleAwareDrop()) return;
    DropRole role = creatureDropRole(creature);
    if (role == DropRole::Melee && !adjusted && !fallback) return;

    PlayerTactics *tactics = findOrCreateTactics(cp);
    uint32_t tick = cp->world ? cp->world->getGameTick() : 0;
    if (tactics && !shouldLogRole(*tactics, creature->f0_tagId, tick)) return;
    // v26.0 Wave 4H-A (#65): Throttle noisy role-drop logs (120t per player) & include player=%d!
    if (tactics && tactics->lastRoleDropLogTick != 0u && tick >= tactics->lastRoleDropLogTick
        && (tick - tactics->lastRoleDropLogTick) < 120u) {
        return;
    }
    if (tactics) tactics->lastRoleDropLogTick = tick;

    aiLog("[smart_ai] role drop: player=%d tick=%u creature tag %d role=%s hp=%d%% level=%d rangeSq=%d "
          "base=%d,%d drop=%d,%d%s%s",
          cp->cplayer ? (int) cp->cplayer->f0_tagId : 0,
          tick,
          creature->f0_tagId, dropRoleName(role),
          creatureHealthPercent(creature), (int) creature->level,
          creature->fight.attackRangeSquared,
          (int) baseX, (int) baseY, (int) dropX, (int) dropY,
          adjusted ? " (offset used)" : "",
          fallback ? " (fallback to safe tile)" : "");
}

int patch::smart_ai::distanceToThreatSq(const dk2::CCreature *creature, uint16_t threatX, uint16_t threatY) {
    if (!creature) return 0x7FFFFFFF;
    int64_t centerX = ((int64_t) threatX << 12) + 2048;
    int64_t centerY = ((int64_t) threatY << 12) + 2048;
    int64_t deltaX = (int64_t) creature->f16_pos.x - centerX;
    int64_t deltaY = (int64_t) creature->f16_pos.y - centerY;
    int64_t distanceSq = ((deltaX * deltaX) >> 24) + ((deltaY * deltaY) >> 24);
    return (int) std::min<int64_t>(distanceSq, INT32_MAX);
}

// v29.0 A15-1 + v30.0 Wave E18-6: Keep HARD ZERO #1 (`dist_le4_threat == 0`) strictly intact (`distanceSq <= 4`),
// and use O(1) cached threatWalkField (walkDist <= 6) for 4 < distanceSq <= 16 so fighters behind walls mobilize cleanly!
bool patch::smart_ai::isAlreadyOnThreatFrontline(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature,
                                                uint16_t threatX, uint16_t threatY, int distanceSq) {
    if (!creature) return false;
    if (distanceSq <= 4) return true;  // Already <= 2 tiles from threat (HARD ZERO #1 guard!)
    if (creature->isInBattleFlag != 0 && distanceSq <= 49) return true;  // Actively fighting within 7 tiles!
    if (distanceSq <= 16 && cp && cp->world) {
        PlayerTactics *tactics = findOrCreateTactics(cp);
        if (tactics) {
            int fVisW = 0, fVisH = 0;
            const std::vector<uint8_t> &fVis = getFairVisibilityGrid(cp, *tactics, 3, 5, fVisW, fVisH);
            const PlayerTactics::CachedWalkField *wf = ensureThreatWalkField(
                cp, *tactics, fVis, fVisW, fVisH, (int) threatX, (int) threatY);
            int cx = (int) (creature->f16_pos.x >> 12);
            int cy = (int) (creature->f16_pos.y >> 12);
            if (wf && wf->sample(cx, cy) <= 6u) {
                return true;
            }
        }
    }
    return false;
}

bool patch::smart_ai::isGarrisonReserve(dk2::MyComputerPlayer *cp, const dk2::CCreature *candidate,
                                        uint16_t threatX, uint16_t threatY) {
    if (!enabled()) return false;
    int garrison = getAdaptedHeartGarrison(cp);
    if (garrison <= 0) return false;
    int radius = heartRadius();
    if (isNearTile(candidate, threatX, threatY, radius)) return false;
    if (!cp || !cp->cplayer) return false;
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return false;
    return isNearTile(candidate, heart->x, heart->y, radius);
}

bool patch::smart_ai::shouldGarrisonSkip(dk2::MyComputerPlayer *cp, const dk2::CCreature *candidate,
                                         uint16_t threatX, uint16_t threatY) {
    if (!isGarrisonReserve(cp, candidate, threatX, threatY)) return false;
    if (!cp || !cp->cplayer) return false;
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return false;

    int radius = heartRadius();
    int garrison = getAdaptedHeartGarrison(cp);
    int nearHeart = 0;
    for (dk2::CCreature *creature : safeOwnedCreatures(cp->cplayer)) {
        // v29.0 Stage 2 (#35): Count strictly living combat creatures (never Imps/dead/captives!) in garrison reserve!
        if (!isLivingCombatCreature(creature)) continue;
        if (nearHeart > garrison) break;
        if (isNearTile(creature, heart->x, heart->y, radius)) ++nearHeart;
    }
    return nearHeart <= garrison;
}

bool patch::smart_ai::creatureIsRecovering(const dk2::CCreature *creature) {
    return creatureAlreadyInRecoveryRoom(creature);
}

bool patch::smart_ai::shouldEvacuateWounded(dk2::MyComputerPlayer *cp, dk2::CCreature *creature) {
    if (!enabled() || !woundedEvacToLair()) return false;
    if (!cp || !cp->cplayer || !creature || !creature->creatureData) return false;
    if (isWorker(creature)) return false;
    if (creature->f3C_health <= 0) return false;
    if (!creature->_belongsTo(cp->cplayer->f0_tagId)) return false;
    int threshold = woundedHpPercent();
    if (threshold <= 0) return false;
    // A creature inside its post-evacuation grace must not be evacuated again
    // on the next retreat tick.
    if (isWoundedRecoveryActive(cp, creature)) return false;
    return creatureHealthPercent(creature) <= threshold;
}

bool patch::smart_ai::moveWoundedToRecovery(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                                            WoundedMoveResult &result) {
    result = WoundedMoveResult();
    if (!enabled() || !woundedEvacToLair()) return false;
    if (!cp || !cp->cplayer || !creature || !creature->creatureData) return false;
    if (isWorker(creature)) return false;
    if (creature->f3C_health <= 0) return false;
    if (!creature->_belongsTo(cp->cplayer->f0_tagId)) return false;
    if (cp->cplayer->hasThingInHand(creature->f0_tagId)) return false;
    if (creatureAlreadyInRecoveryRoom(creature)) return false;
    if (isWoundedRecoveryActive(cp, creature)) return false;

    int healthPercent = creatureHealthPercent(creature);
    if (healthPercent > woundedHpPercent()) return false;

    uint32_t tick = cp->world ? cp->world->getGameTick() : 0;
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return false;
    if (wasRecentlyEvacuated(*tactics, creature->f0_tagId, tick)) return false;

    dk2::CRoom *recoveryRoom = nullptr;
    int recoveryRoomType = 0;
    // v28.0 Phase F8 (#27): Select SAFE functional Lair/Temple via findBestSafeOwnRoom (allowing full safe Lair
    // so a wounded veteran who already owns a bed still heals at home!) and resolve drop tile STRICTLY via
    // findValidRoomDropTile (dry Temple rim, NEVER sacrificial pool centrePos!).
    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));
    uint16_t recDropX = 0, recDropY = 0;
    // v30.0 Wave E15-P2-2 (BUG-S2-03): Evacuate wounded fighters strictly to real healing rooms {Lair, Hatchery}
    // (skipping Lair/Hatchery for Skeletons & Hatchery for Vampires; NEVER dropping wounded into non-healing Temple!).
    bool isSkelRec = isSkeletonCreature(creature);
    bool isVampRec = isVampireCreature(creature);
    const int roomTypes[] = {kRoomLair, kRoomHatchery};
    for (int roomType : roomTypes) {
        if (isSkelRec) continue;
        if (isVampRec && roomType == kRoomHatchery) continue;
        bool allowFull = (roomType == kRoomLair);
        dk2::CRoom *room = findBestSafeOwnRoom(cp, roomType, true, allowFull, hotPoints, hotCount, tick,
                                               creature->roomId);
        if (!room) continue;
        uint16_t dx = 0, dy = 0;
        if (findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, creature, room, dx, dy)) {
            recoveryRoom = room;
            recoveryRoomType = roomType;
            recDropX = dx;
            recDropY = dy;
            break;
        }
    }

    // Resolve the destination before touching the creature so a missing
    // heart or room can never leave it stuck in the player's hand.
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!recoveryRoom && !heart) {
        rememberEvacAttempt(*tactics, creature->f0_tagId, tick, false);
        aiLog("[smart_ai] wounded evacuation: player=%d tick=%u creature tag %d hp=%d%% has no free "
              "Lair/Temple and no dungeon heart, keeping the original retreat",
              (int) cp->cplayer->f0_tagId, tick, creature->f0_tagId, healthPercent);
        return false;
    }

    // v29.0 Stage 2 (#37): Capture origHomeX/Y BEFORE pickUpCreature() overwrites f16_pos with hand coords!
    uint16_t origHomeX = (uint16_t) std::max(0, (int) (creature->f16_pos.x >> 12));
    uint16_t origHomeY = (uint16_t) std::max(0, (int) (creature->f16_pos.y >> 12));
    if (!pickUpCreature(cp, creature)) {
        rememberEvacAttempt(*tactics, creature->f0_tagId, tick, false);
        aiLog("[smart_ai] wounded evacuation: player=%d tick=%u creature tag %d hp=%d%% could not be picked up",
              (int) cp->cplayer->f0_tagId, tick, creature->f0_tagId, healthPercent);
        return false;
    }

    if (recoveryRoom) {
        result.roomType = recoveryRoomType;
        result.tileX = recDropX;
        result.tileY = recDropY;
        if (result.tileX || result.tileY) {
            result.moved = dropCreatureAt(cp, creature, result.tileX, result.tileY);
            result.usedRoom = result.moved;
        }
        if (!result.moved) {
            result.fallback = true;
            aiLog("[smart_ai] wounded evacuation: player=%d tick=%u creature tag %d hp=%d%% could not be "
                  "dropped into %s room type %d at %d,%d, falling back to the dungeon heart "
                  "or the original tile",
                  (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : 0,
                  tick, creature->f0_tagId, healthPercent,
                  recoveryRoomName(recoveryRoomType), recoveryRoomType,
                  (int) result.tileX, (int) result.tileY);
        }
    }

    if (!result.moved && heart) {
        uint16_t safeHX = heart->x, safeHY = heart->y;
        findNearestSafeOwnDropTile(cp, creature, heart->x, heart->y, 4, safeHX, safeHY);
        result.tileX = safeHX;
        result.tileY = safeHY;
        result.moved = dropCreatureAt(cp, creature, safeHX, safeHY);
        result.usedHeart = result.moved;
        if (recoveryRoom && result.moved) {
            // handled below
        } else if (!recoveryRoom && result.moved) {
            aiLog("[smart_ai] wounded evacuation: tick=%u no free Lair/Hatchery, creature tag %d "
                  "hp=%d%% moved to the dungeon heart %d,%d",
                  tick, creature->f0_tagId, healthPercent, (int) safeHX, (int) safeHY);
        }
    }

    if (!result.moved) {
        // Last resort: put the creature back on its pre-pickup tile instead of
        // keeping it in hand and breaking the owned-creature iteration.
        uint16_t homeX = origHomeX;
        uint16_t homeY = origHomeY;
        result.tileX = homeX;
        result.tileY = homeY;
        result.moved = dropCreatureAt(cp, creature, homeX, homeY);
        result.usedRoom = false;
        result.usedHeart = false;
    }

    rememberEvacAttempt(*tactics, creature->f0_tagId, tick, result.moved);
    if (!result.moved) {
        aiLog("[smart_ai] wounded evacuation: tick=%u creature tag %d hp=%d%% could not be dropped "
              "at a recovery room, the dungeon heart or its original tile",
              tick, creature->f0_tagId, healthPercent);
        return false;
    }

    if (result.usedRoom || result.usedHeart) {
        aiLog("[smart_ai] wounded evacuation: player=%d tick=%u creature tag %d hp=%d%% -> %s %d at %d,%d%s",
              (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : 0,
              tick, creature->f0_tagId, healthPercent,
              result.usedRoom ? recoveryRoomName(result.roomType) : "DungeonHeart",
              result.usedRoom ? result.roomType : 0,
              (int) result.tileX, (int) result.tileY,
              result.fallback ? " (fallback)" : "");
        int graceTicks = woundedRecoveryGraceTicks();
        if (graceTicks > 0) {
            rememberWoundedRecovery(*tactics, creature->f0_tagId, tick, graceTicks);
            aiLog("[smart_ai] wounded recovery grace: player=%d tick=%u creature tag %d started for %d ticks "
                  "after evacuation to %s %d at %d,%d",
                  (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : 0,
                  tick, creature->f0_tagId, graceTicks,
                  result.usedRoom ? recoveryRoomName(result.roomType) : "DungeonHeart",
                  result.usedRoom ? result.roomType : 0,
                  (int) result.tileX, (int) result.tileY);
        }
    } else {
        aiLog("[smart_ai] wounded evacuation: player=%d tick=%u creature tag %d hp=%d%% restored to its "
              "original tile %d,%d after every recovery drop failed",
              (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : 0,
              tick, creature->f0_tagId, healthPercent,
              (int) result.tileX, (int) result.tileY);
    }
    return true;
}

void patch::smart_ai::logThreatChoice(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature,
                                      int distanceSq, const ThreatScanInfo &scan,
                                      bool distanceFallback, bool heldFallback,
                                      bool recoveryFallback) {
    if (!creature) return;
    int task = getCurrentEventTask(cp);
    uint16_t tx = cp->respondToAttack[task].x;
    uint16_t ty = cp->respondToAttack[task].y;
    rememberThreatScan(cp, tx, ty, scan);

    uint32_t tick = (cp && cp->world) ? cp->world->getGameTick() : 0;
    PlayerTactics *tactics = findOrCreateTactics(cp);
    int suppressed = 0;
    if (tactics) {
        bool criticalFallback = heldFallback || recoveryFallback;
        bool nearPrev = tactics->threatLogUsed
                        && std::max(std::abs((int) tx - (int) tactics->threatLogX),
                                    std::abs((int) ty - (int) tactics->threatLogY)) <= 4;
        uint32_t dt = (tactics->threatLogUsed && tick >= tactics->threatLogTick)
                      ? (tick - tactics->threatLogTick) : 9999u;
        if (!criticalFallback && nearPrev
            && (dt < 30u || (dt < 60u && distanceFallback == tactics->threatLogLastFallback))) {
            ++tactics->threatLogSuppressed;
            return;
        }
        suppressed = tactics->threatLogSuppressed;
        tactics->threatLogUsed = true;
        tactics->threatLogTick = tick;
        tactics->threatLogX = tx;
        tactics->threatLogY = ty;
        tactics->threatLogCreatureTag = creature->f0_tagId;
        tactics->threatLogLastFallback = distanceFallback;
        tactics->threatLogSuppressed = 0;
    }

    int penalty = scan.smartScoring ? targetScoringPenalty(creature) : 0;
    int cost = scan.smartScoring ? targetScoringCost(creature, distanceSq) : distanceSq;
    aiLog(
        "[smart_ai] threat player=%d tick=%u %d,%d -> creature tag %d at %d,%d distance^2=%d "
        "hp=%d%% level=%d defence=%d score=%d rangeSq=%d penalty=%d cost=%d "
        "maxDist=%d considered=%d tooFar=%d reserved=%d reserveHeld=%d "
        "recoveryHeld=%d reserveGuard=%d qualityBand=%d suppressed=%d%s%s%s%s%s",
        (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : 0,
        tick,
        tx,
        ty,
        creature->f0_tagId,
        creature->f16_pos.x >> 12,
        creature->f16_pos.y >> 12,
        distanceSq,
        creatureHealthPercent(creature),
        (int) creature->level,
        defenceFor(creature),
        creatureCombatScore(creature),
        creature->fight.attackRangeSquared,
        penalty,
        cost,
        scan.maxDistance,
        scan.considered,
        scan.tooFar,
        scan.garrisonReserved,
        scan.reserveHeld,
        scan.recoveryHeld,
        (int) scan.reserveGuard,
        scan.qualityBand,
        suppressed,
        scan.qualityBandUsed ? " (quality band)" : "",
        scan.smartScoring ? " (smart scoring)" : "",
        distanceFallback ? " (distance fallback)" : "",
        heldFallback ? " (held-back fallback)" : "",
        recoveryFallback ? " (recovery grace fallback)" : ""
    );
}

void patch::smart_ai::logNoSuitableDefender(dk2::MyComputerPlayer *cp, uint16_t threatX,
                                            uint16_t threatY, const ThreatScanInfo &scan) {
    uint32_t tick = (cp && cp->world) ? cp->world->getGameTick() : 0;
    PlayerTactics *tactics = findOrCreateTactics(cp);
    int suppressed = 0;
    if (tactics) {
        NoDefenderLog &last = tactics->noDefenderLog;
        int cooldown = noDefenderLogCooldown();
        // v16.0 Phase 1: Throttle globally per player (not just exact threat tile) to kill 14k+ spam lines.
        if (last.used && cooldown > 0 && tick >= last.tick
            && tick - last.tick < (uint32_t) cooldown) {
            ++last.suppressed;
            rememberThreatScan(cp, threatX, threatY, scan);
            return;
        }
        // Carry the hidden-repeat count into the next emitted line, even if
        // the threat tile changed in the meantime.
        suppressed = last.suppressed;
        last.x = threatX;
        last.y = threatY;
        last.tick = tick;
        last.suppressed = 0;
        last.used = true;
    }
    rememberThreatScan(cp, threatX, threatY, scan);
    aiLog(
        "[smart_ai] no suitable defender player=%d tick=%u for threat %d,%d "
        "(maxDist=%d, considered=%d, tooFar=%d, reserved=%d, reserveHeld=%d, "
        "recoveryHeld=%d, reserveGuard=%d, scoring=%d, suppressed=%d)",
        (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : 0,
        tick, threatX, threatY, scan.maxDistance, scan.considered, scan.tooFar,
        scan.garrisonReserved, scan.reserveHeld, scan.recoveryHeld,
        (int) scan.reserveGuard, (int) scan.smartScoring, suppressed
    );
}

void patch::smart_ai::logRetreatChoice(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature,
                                       int radius, bool woundedPriority) {
    if (!enabled() || !creature) return;
    int task = getCurrentEventTask(cp);
    uint32_t tick = (cp && cp->world) ? cp->world->getGameTick() : 0u;
    aiLog(
        "[smart_ai] retreat threat player=%d tick=%u %d,%d -> creature tag %d at %d,%d "
        "hp=%d%% level=%d defence=%d threatLevel=%d radius=%d%s",
        (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : 0,
        tick,
        cp->respondToAttack[task].x,
        cp->respondToAttack[task].y,
        creature->f0_tagId,
        creature->f16_pos.x >> 12,
        creature->f16_pos.y >> 12,
        creatureHealthPercent(creature),
        (int) creature->level,
        defenceFor(creature),
        (int) cp->respondToAttack[task]._threatLevel,
        radius,
        woundedPriority ? " (wounded first)" : ""
    );
}

void patch::smart_ai::logRetreatNone(dk2::MyComputerPlayer *cp, uint16_t threatX,
                                     uint16_t threatY, int radius, int inRadius) {
    if (!enabled() || !cp || !cp->world) return;
    int task = getCurrentEventTask(cp);
    int threatLvl = (int) cp->respondToAttack[task]._threatLevel;
    // v28.0 Phase F9 (#51) + F11 (#61): Skip spam log on neutral/negative threatLevel <= -1000 with 0 inRadius,
    // and throttle per-player to 1800t on any threatLvl < 0 (600t otherwise)!
    if (threatLvl <= -1000 && inRadius == 0) return;
    uint32_t tick = cp->world->getGameTick();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    uint32_t throttleTicks = (threatLvl < 0) ? 1800u : 600u;
    if (tactics) {
        if (tactics->lastRetreatNoneLogTick != 0u && tick >= tactics->lastRetreatNoneLogTick
            && (tick - tactics->lastRetreatNoneLogTick) < throttleTicks) {
            return;
        }
        tactics->lastRetreatNoneLogTick = tick;
    }

    aiLog(
        "[smart_ai] no evacuable creature player=%d tick=%u within retreat radius %d for threat %d,%d "
        "(inRadius=%d, threatLevel=%d, countOnlyOnSuccess=%d)",
        (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : 0,
        tick, radius, threatX, threatY, inRadius,
        threatLvl,
        (int) countOnlyOnSuccess()
    );
}

void patch::smart_ai::logDefenderMoved(const dk2::CCreature *creature, bool moved,
                                       int threatBefore, int threatAfter) {
    if (!enabled() || !creature) return;
    uint32_t tick = g_aiState.lastObservedWorldTick;
    PlayerTactics *tactics = nullptr;
    uint16_t ownerTag = (uint16_t) creature->f24_playerId;
    for (PlayerTactics &entry : g_aiState.tactics) {
        if (entry.cp && entry.cp->cplayer && entry.cp->cplayer->f0_tagId == ownerTag) {
            tactics = &entry;
            if (entry.cp->world) tick = entry.cp->world->getGameTick();
            break;
        }
    }
    int suppressed = 0;
    if (tactics) {
        uint32_t minGap = moved ? 15u : 60u;
        if (tactics->defenderLogUsed && tick >= tactics->defenderLogTick
            && (tick - tactics->defenderLogTick) < minGap) {
            ++tactics->defenderLogSuppressed;
            return;
        }
        suppressed = tactics->defenderLogSuppressed;
        tactics->defenderLogUsed = true;
        tactics->defenderLogTick = tick;
        tactics->defenderLogSuppressed = 0;
    }
    if (moved) {
        aiLog(
            "[smart_ai] defender player=%d tick=%u tag %d moved, threat %d -> %d "
            "(hp=%d%%, level=%d, defence=%d, suppressed=%d)",
            (int) ownerTag, tick, creature->f0_tagId, threatBefore, threatAfter,
            creatureHealthPercent(creature), (int) creature->level, defenceFor(creature), suppressed
        );
    } else {
        aiLog(
            "[smart_ai] defender player=%d tick=%u tag %d was not moved, threat counter unchanged "
            "(threat=%d, hp=%d%%, level=%d, defence=%d, suppressed=%d)",
            (int) ownerTag, tick, creature->f0_tagId, threatBefore,
            creatureHealthPercent(creature), (int) creature->level, defenceFor(creature), suppressed
        );
    }
}

void patch::smart_ai::logCreatureRetreated(const dk2::CCreature *creature, bool moved,
                                           int threatBefore, int threatAfter,
                                           bool woundedPriority) {
    if (!enabled() || !creature) return;
    uint32_t tick = dk2::g_pCWorld ? dk2::g_pCWorld->getGameTick() : 0u;
    uint16_t retOwner = (uint16_t) creature->f24_playerId;
    if (moved) {
        aiLog(
            "[smart_ai] creature player=%d tick=%u tag %d retreated, threat %d -> %d "
            "(hp=%d%%, level=%d, defence=%d)%s",
            (int) retOwner, tick, creature->f0_tagId, threatBefore, threatAfter,
            creatureHealthPercent(creature), (int) creature->level, defenceFor(creature),
            woundedPriority ? " (wounded first)" : ""
        );
    } else {
        aiLog(
            "[smart_ai] creature player=%d tick=%u tag %d was not retreated, threat counter unchanged "
            "(threat=%d, hp=%d%%, level=%d, defence=%d)%s",
            (int) retOwner, tick, creature->f0_tagId, threatBefore,
            creatureHealthPercent(creature), (int) creature->level, defenceFor(creature),
            woundedPriority ? " (wounded first)" : ""
        );
    }
}

void patch::smart_ai::logRoomIndexFix(dk2::MyComputerPlayer *cp, int loopIndex,
                                      int fixedRoomType, int originalRoomType) {
    if (!cp) return;
    uint32_t tick = cp->world ? cp->world->getGameTick() : 0u;
    aiLog(
        "[smart_ai] room-index-fix: tick=%u loop=%d picked room type %d from roomList[%d] "
        "(original index would read %d)",
        tick, loopIndex, fixedRoomType, loopIndex - 1, originalRoomType
    );
}

