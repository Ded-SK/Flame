#include "smart_ai_internal.h"
#include <random>

using namespace patch::smart_ai::detail;

namespace patch::smart_ai::detail {
    AiState g_aiState;

    // v21.5: Track last rolled single-player archetype per player slot so consecutive Skirmish matches
    // (including Main Menu restarts / Restart Level) NEVER repeat the exact same archetype twice in a row.
    static int8_t g_lastSpArchetype[16] = {
        -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1
    };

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
        g_aiState = AiState();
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
        uint32_t base = (cp && cp->world) ? cp->world->gameSeed : 0u;
        return base ^ g_aiState.matchEntropy;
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
            clearAllAiState(currentMap);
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
        case PlayerTactics::KeeperArchetype::NecroLord:       return "NecroLord";
        case PlayerTactics::KeeperArchetype::IronBastion:     return "IronBastion";
        case PlayerTactics::KeeperArchetype::CrimsonAssassin: return "CrimsonAssassin";
        case PlayerTactics::KeeperArchetype::PyroDespot:      return "PyroDespot";
        case PlayerTactics::KeeperArchetype::GoldenTycoon:    return "GoldenTycoon";
        case PlayerTactics::KeeperArchetype::SiegeBreaker:    return "SiegeBreaker";
        }
        return "TempoAggressor";
    }

    PlayerTactics::KeeperArchetype rollArchetypeForPlayer(dk2::MyComputerPlayer *cp, uint32_t &outSeed) {
        uint32_t seed = effectiveMatchSeed(cp);
        outSeed = seed;
        uint32_t tag = (uint32_t) cp->cplayer->f0_tagId;
        // P1 #7: Guarantee 0% duplicate archetypes on the same map (2P/3P/4P) via coprime permutation!
        // gcd(5, 12) == 1 -> slots 0, 1, 2, 3 always map to 4 strictly distinct archetypes, 100% MP-deterministic!
        uint32_t baseH = seed ^ 0x9E3779B9u;
        baseH ^= (baseH >> 16);
        baseH *= 0x85EBCA6Bu;
        baseH ^= (baseH >> 13);
        uint32_t pNum = (uint32_t) cp->cplayer->playerNumber;
        uint32_t pSlot = (pNum >= 3u && pNum <= 14u) ? (pNum - 3u) : (tag & 15u);
        uint32_t idx = ((baseH % 12u) + (pSlot * 5u)) % 12u;
        bool isMp = (dk2::MyResources_instance.gameCfg.useFe_playMode == 3);
        if (!isMp && !patch::ai_sandbox::enabled() && pSlot == 0u) {
            uint32_t slot = tag & 15u;
            if ((int8_t) idx == g_lastSpArchetype[slot]) {
                // Audit Fix (#5): +1 mod 12 yields offsets {1, 5, 10, 3} mod 12 -> strictly 0% duplicates in 2P/3P/4P SP!
                idx = (idx + 1u) % 12u;
            }
            g_lastSpArchetype[slot] = (int8_t) idx;
        }
        return (PlayerTactics::KeeperArchetype) idx;
    }

    PlayerTactics *findOrCreateTactics(dk2::MyComputerPlayer *cp) {
        if (!cp) return nullptr;
        PlayerTactics *existing = findTactics(cp);
        if (existing) {
            if (!existing->archetypeInitialized && cp->cplayer && cp->world) {
                uint32_t seed = 0u;
                existing->archetype = rollArchetypeForPlayer(cp, seed);
                existing->midgameGambit = (uint8_t) (((seed >> 4) ^ ((uint32_t) cp->cplayer->f0_tagId * 131u)) & 3u);
                existing->archetypeInitialized = true;
                aiLog("[smart_ai] keeper-archetype: player=%d archetype=%s gambit=%u (seed=%u)",
                      (int) cp->cplayer->f0_tagId, keeperArchetypeName(existing->archetype),
                      (unsigned) existing->midgameGambit, seed);
            }
            return existing;
        }
        PlayerTactics entry;
        entry.cp = cp;
        if (cp->cplayer && cp->world) {
            uint32_t seed = 0u;
            entry.archetype = rollArchetypeForPlayer(cp, seed);
            entry.midgameGambit = (uint8_t) (((seed >> 4) ^ ((uint32_t) cp->cplayer->f0_tagId * 131u)) & 3u);
            entry.archetypeInitialized = true;
            aiLog("[smart_ai] keeper-archetype: player=%d archetype=%s gambit=%u (seed=%u)",
                  (int) cp->cplayer->f0_tagId, keeperArchetypeName(entry.archetype),
                  (unsigned) entry.midgameGambit, seed);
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
        for (RecentEvacAttempt &attempt : tactics.evacAttempts) {
            if (!attempt.used || attempt.tag != tag) continue;
            attempt.tick = tick;
            attempt.success = success;
            return;
        }
        constexpr uint32_t kCap = (uint32_t) (sizeof(tactics.evacAttempts) / sizeof(tactics.evacAttempts[0]));
        RecentEvacAttempt &slot = tactics.evacAttempts[tactics.evacAttemptNext % kCap];
        tactics.evacAttemptNext = (tactics.evacAttemptNext + 1u) % kCap;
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
        for (WoundedRecovery &recovery : tactics.recoveries) {
            if (!recovery.used || recovery.tag != tag) continue;
            recovery.startTick = tick;
            recovery.endTick = tick + (uint32_t) graceTicks;
            recovery.used = true;
            return;
        }
        constexpr uint32_t kCap = (uint32_t) (sizeof(tactics.recoveries) / sizeof(tactics.recoveries[0]));
        WoundedRecovery &slot = tactics.recoveries[tactics.recoveryNext % kCap];
        tactics.recoveryNext = (tactics.recoveryNext + 1u) % kCap;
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
        for (RecentImpMove &move : tactics.impMoves) {
            if (!move.used || move.tag != tag) continue;
            move.tick = tick;
            move.success = success;
            return;
        }
        constexpr uint32_t kCap = (uint32_t) (sizeof(tactics.impMoves) / sizeof(tactics.impMoves[0]));
        RecentImpMove &slot = tactics.impMoves[tactics.impMoveNext % kCap];
        tactics.impMoveNext = (tactics.impMoveNext + 1u) % kCap;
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
        for (int wi = 0; wi < 4; ++wi) t->localWalkCache[wi].valid = false;
        t->blackboard.markDirty(true, true, false);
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
                    if ((ec->stateFlags & 0x00200001u) != 0 || ec->cstate.currentStateId == 0xD8) continue;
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
        if (isRoomRequiring3x3Core((int) room->typeId)
            && room->functional == 0 && room->totalCapacity == 0) {
            ++group.crookedRooms;
        } else {
            ++group.functionalRooms;
        }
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
                    if (room->functional == 0 && room->totalCapacity == 0) {
                        ++inventory.crooked3x3Rooms;
                    } else {
                        ++inventory.functional3x3Rooms;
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
        bool fightingState = (creature->isInBattleFlag != 0) || (creature->cstate.fun_478050() == 22);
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
        if (patch::smart_ai::isCreatureInCombatPit(creature)) {
            return hasEnemyTarget;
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
    bool hasFreeLibraryBookcaseSlot(dk2::CWorld *world, dk2::CPlayer *player) {
        if (!world || !player) return false;
        uint16_t myTag = player->f0_tagId;
        uint16_t rTag = player->roomList;
        for (int rg = 0; rg < 256 && isValidRoomTag(rTag); ++rg) {
            const dk2::CRoom *r = (const dk2::CRoom *) dk2::sceneObjects[rTag];
            if (!r) break;
            uint16_t nextR = r->playerRoomListNodeY;
            if (!r->destroyed && !r->beingDeleted && r->playerId == myTag && r->typeId == kRoomLibrary) {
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

    // v26.0 Wave 4H-A (#63): Horny Mana-Banking — strictly anchored to summonHornyMinMana() (no 105k vs 120k
    // oscillation!), requires netMana >= 120 (or >=75% hornyReq) & hard 500t timeout + 600t cooldown!
    bool isHornyManaBankingActive(dk2::MyComputerPlayer *cp, PlayerTactics *tactics, uint32_t tick) {
        if (!cp || !cp->cplayer || !tactics) return false;
        if (!patch::smart_ai::summonHorny()) return false;
        // v27.0 Wave 1 + Audit Fix (5): Count ONLY living hostile Keepers (exclude Good Heroes & eliminated players!)
        int livingHostileKeepers = 0;
        if (cp->world) {
            int pgH = 0;
            for (uint16_t ptH = cp->world->playerList.allocatedList; ptH != 0 && pgH < 32; ++pgH) {
                auto *op = (dk2::CPlayer *) getSceneObjectSafe(ptH);
                if (!op) break;
                ptH = op->nextIdx;
                if (op->status == 0 && isHostileKeeperId(cp, op->f0_tagId)) {
                    ++livingHostileKeepers;
                }
            }
        }
        const PlayerTactics::BeliefBlackboard &bb = refreshBeliefBlackboard(cp, *tactics);
        bool multiFrontDom = (livingHostileKeepers >= 2 && (bb.livingCombatCount >= 18 || bb.avgCombatLevelX10 >= 45));
        // v28.0 Phase F9 (#47): Earlier Horny Mana-Banking (10k in 3P/4P, 12k in 1v1) to break stalemates!
        uint32_t minHornyTick = multiFrontDom ? 10000u : 12000u;
        if (tick < minHornyTick) return false;
        if (tactics->situation.heartInDanger) return false;
        if (cp->cplayer->fun_4BAFA0(kSpellSummonHorny) != 3) return false;
        if (tactics->hornyBankCooldownUntilTick > tick) return false;
        if (tactics->activeOpPlan != PlayerTactics::OpPlan::PressAdvantage
            && tactics->activeOpPlan != PlayerTactics::OpPlan::ContainChokes) {
            tactics->hornyBankStartTick = 0u;
            return false;
        }
        int hornyReq = std::max(100000, patch::smart_ai::summonHornyMinMana());
        if (cp->cplayer->maxMana < hornyReq) return false;
        int bankLowPct = multiFrontDom ? 55 : 60;
        int bankLow = (int) ((int64_t) hornyReq * bankLowPct / 100);
        int bankHigh = hornyReq + 4000;
        int mana = cp->cplayer->mana;
        if (mana < bankLow || mana >= bankHigh) {
            tactics->hornyBankStartTick = 0u;
            return false;
        }
        int netMana = cp->cplayer->fun_4C1770();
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
        forEachOwnedCreatureSafe(player, [&](dk2::CCreature *c) -> bool {
            if (!c || !c->creatureData || !isLivingCombatCreature(c)) return true;
            if (c->f24_playerId != (int16_t) myTag) return true;
            if (c->isInBattleFlag != 0 || player->hasThingInHand(c->f0_tagId)) return true;
            if (!creatureHasJob(c, kJobResearch)) return true;
            if (!isValidRoomTag(c->roomId)) return true;
            const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (rm && !rm->destroyed && !rm->beingDeleted
                && rm->typeId == kRoomLibrary && rm->playerId == myTag) {
                ++cnt;
            }
            return true;
        });
        return std::max(cnt, std::max(0, player->numberOfResearchingCreatures));
    }

    // v26.0 Wave 4B (#19/#20): Single source of truth protecting active Library researchers across ALL 4
    // call sites (tickSmartRoleMicro, dispatchSmartArenaTraining, moveCreaturesToThreat/burst-wave-drop,
    // and wave proxy-drop), eliminating inter-subsystem Warlock ping-pong!
    bool isProtectedResearcher(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature) {
        if (!cp || !cp->world || !cp->cplayer || !creature || !creature->creatureData) return false;
        uint8_t tid = creature->typeId;
        if (tid != 5 /*Warlock*/ && tid != 34 /*Almeric*/ && tid != 16 /*Wizard*/) return false;
        PlayerTactics *tactics = findTactics(cp);
        if (tactics && tactics->situation.heartInDanger) return false;
        bool inOwnLibrary = false;
        if (isValidRoomTag(creature->roomId)) {
            const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[creature->roomId];
            if (rm && !rm->destroyed && !rm->beingDeleted
                && rm->typeId == kRoomLibrary && rm->playerId == cp->cplayer->f0_tagId) {
                inOwnLibrary = true;
            }
        }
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
        bool usablePitForWarlock = false;
        {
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
        }
        bool healStillPending = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 2);
        int totalWarlocksNow = (int) cp->cplayer->GetNumberOfCreaturesOfType(5u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(34u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(16u);
        if (usablePitForWarlock && (int) creature->level <= 3
            && (!healStillPending || totalWarlocksNow >= 2)) {
            // Protect ONLY the single highest-level Warlock (rank 0); release all other Lv 1-3 Warlocks to CombatPit!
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
                return higherRank < 1;
            });
            if (higherRank >= 1) {
                return false;  // Release this Lv 1-3 Warlock so CombatPit levels it to Lv 4+!
            }
        }

        // v27.0 Forensic Fix (#3): Also protect up to 2 off-room Warlocks (returning from eating/sleeping)
        // when res < 8, !CTA, !inBattle, and activeResearchers < 2 so proxy-drop/sniper-drop stop stealing them!
        if (!inOwnLibrary) {
            if ((cp->flags & MCPF_CallToArmsInUse) != 0 || creature->isInBattleFlag != 0) return false;
            if ((int) cp->cplayer->statictics.numberOfThingsResearched >= 8) return false;
            if (countLivingCombatCreatures(cp) < 5) return false;
            int activeRes = countActiveResearchers(cp->cplayer);
            if (activeRes >= 2) return false;
            // Ranked prefix among non-fighting casters so at most (2 - activeRes) off-room casters are held
            int wantOffRoom = 2 - activeRes;
            int offRank = 0;
            uint16_t myTagOff = cp->cplayer->f0_tagId;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
                if (!c || c == creature || !c->creatureData || !isLivingCombatCreature(c)) return true;
                if (c->f24_playerId != (int16_t) myTagOff || c->isInBattleFlag != 0 || cp->cplayer->hasThingInHand(c->f0_tagId)) return true;
                uint8_t ct = c->typeId;
                if (ct != 5 && ct != 34 && ct != 16) return true;
                if (c->level > creature->level || (c->level == creature->level && c->f0_tagId < creature->f0_tagId)) {
                    ++offRank;
                }
                return offRank < wantOffRoom;
            });
            return offRank < wantOffRoom;
        }

        auto isSpellPending = [&](int spId) -> bool {
            return cp->cplayer->fun_4BAFA0(spId) == 2;
        };
        // Pre-Heal: always protect Library researchers ONLY when Heal is actually pending on this map!
        if (isSpellPending(kSpellHeal)) return true;

        // v26.0 Wave 4H-C (#7): Full sync with tickSmartRoleMicro — include Chicken/Turncoat/Horny in
        // midSpellsPending, close living==5 -> cap=0 hole, keep cap>=1 while pendingRes>0, and hold >=2
        // researchers for ArcaneOverlord until Horny is unlocked!
        int cap = 0;
        bool midSpellsPending = (isSpellPending(kSpellChicken)
                                 || isSpellPending(kSpellTurncoat)
                                 || isSpellPending(kSpellSummonHorny));
        bool fullCoreSpells = (!isSpellPending(kSpellHeal)
                               && !isSpellPending(kSpellThunderbolt)
                               && !isSpellPending(kSpellInferno)
                               && !midSpellsPending);
        int livingRes = countLivingCombatCreatures(cp);
        if (fullCoreSpells) {
            int totalCasters = (int) cp->cplayer->GetNumberOfCreaturesOfType(5u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(34u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(16u);
            cap = (totalCasters >= 1 && pendingRes > 0) ? 1 : 0;
        } else if (cp->cplayer->statictics.numberOfThingsResearched <= 4) {
            cap = (livingRes >= 4) ? 2 : 1;
        } else {
            cap = (livingRes >= 6) ? 2 : 1;
        }
        if (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord
            && livingRes >= 4 && pendingRes > 0
            && cp->cplayer->fun_4BAFA0(kSpellSummonHorny) != 3) {
            cap = std::max(cap, 2);
        }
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
            if (!isValidRoomTag(c->roomId)) return true;
            const dk2::CRoom *crm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (!crm || crm->destroyed || crm->beingDeleted
                || crm->typeId != kRoomLibrary || crm->playerId != myTag) {
                return true;
            }
            if (c->level > creature->level || (c->level == creature->level && c->f0_tagId < creature->f0_tagId)) {
                ++rank;
            }
            return rank < cap;
        });
        return rank < cap;
    }

    // v26.0 Wave 4D (#33): True active Workshop crafter counter (mirrors countActiveResearchers — never
    // trusts potentially-zero engine counters!) & unified ranked crafter guard capped at min(2, queue)!
    int countActiveCrafters(dk2::CPlayer *player) {
        if (!player) return 0;
        int cnt = 0;
        uint16_t myTag = player->f0_tagId;
        forEachOwnedCreatureSafe(player, [&](dk2::CCreature *c) -> bool {
            if (!c || !c->creatureData || !isLivingCombatCreature(c)) return true;
            if (c->f24_playerId != (int16_t) myTag) return true;
            if (c->isInBattleFlag != 0 || player->hasThingInHand(c->f0_tagId)) return true;
            if (!creatureHasJob(c, kJobManufacture)) return true;
            if (!isValidRoomTag(c->roomId)) return true;
            const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (rm && !rm->destroyed && !rm->beingDeleted
                && rm->typeId == CRoom_typeId_Workshop && rm->playerId == myTag) {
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
        bool inOwnWorkshop = false;
        if (isValidRoomTag(creature->roomId)) {
            const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[creature->roomId];
            if (rm && !rm->destroyed && !rm->beingDeleted
                && rm->typeId == CRoom_typeId_Workshop && rm->playerId == cp->cplayer->f0_tagId) {
                inOwnWorkshop = true;
            }
        }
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
            if (!isValidRoomTag(c->roomId)) return true;
            const dk2::CRoom *crm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (!crm || crm->destroyed || crm->beingDeleted
                || crm->typeId != CRoom_typeId_Workshop || crm->playerId != myTag) {
                return true;
            }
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
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            pTag = other->nextIdx;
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
            if (c->cstate.currentStateId == 0xD8 && (c->creatureData->flags & 1) == 0 && c->f3C_health > 0) {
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
            int lvlIdx = std::clamp(lvl, 0, 8);
            int mult = (lvl > 1 && dk2::g_pObj6F2550)
                       ? (int) dk2::g_pObj6F2550->field_129__money_byLevel[lvlIdx]
                       : 100;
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
    void updateRollingStatWindow(int curMined, int curSpent, uint32_t tick, bool &init,
                                 uint32_t &windowTick, int &baseMined, int &baseSpent,
                                 int &outMinedWindow, int &outSpentWindow);
    void runStaticMapBriefing(dk2::MyComputerPlayer *cp, PlayerTactics &tactics);
    bool tryDispatchProspectDig(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    int countOwnCombatNearTile(dk2::MyComputerPlayer *cp, int centerX, int centerY, int radius);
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
                                 bool allowOwnReinforcedWall = false);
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
    int countFairEnemyCombatNearTile(dk2::MyComputerPlayer *cp,
                                     const std::vector<uint8_t> &visGrid, int visW, int visH,
                                     int centerX, int centerY, int radius);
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
        if (!cp) return false;
        for (int i = 0; i < 3; ++i) {
            if (cp->respondToAttack[i]._threatLevel > 0) return true;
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
        for (int i = 0; i < 3 && count < capacity; ++i) {
            if (cp->respondToAttack[i]._threatLevel > 0) {
                points[count].x = cp->respondToAttack[i].x;
                points[count].y = cp->respondToAttack[i].y;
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
        if (!pickUpCreature(cp, creature)) return false;
        bool moved = dropCreatureAt(cp, creature, tileX, tileY);
        if (!moved) {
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
        dk2::MyTaskStack *ts = cp->cplayer->taskStack;
        int rSq = radius * radius;
        std::vector<uint32_t> toUntag;
        for (uint32_t listIdx = 1u; listIdx <= 2u; ++listIdx) {
            if (ts->numberInTaskList[listIdx] == 0) continue;
            dk2::MyTask task{};
            if (ts->getTaskByListHeadIdx(listIdx, (char *) &task)) {
                for (int guard = 0; guard < 256; ++guard) {
                    int dx = (int) task.positionX - cx;
                    int dy = (int) task.positionY - cy;
                    if (dx * dx + dy * dy <= rSq) {
                        uint32_t packed = ((uint32_t) task.positionY << 16) | (uint32_t) task.positionX;
                        toUntag.push_back(packed);
                    }
                    if (!ts->getTaskByIdx(task.id, &task)) break;
                }
            }
        }
        int cleared = 0;
        uint16_t myTag = cp->cplayer->f0_tagId;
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
            tactics.digDangerUntagged += cleared;
            aiLog("[smart_ai] imp-danger-untag: player=%d tick=%u cleared %d dig/gold task(s) near (%d,%d) r=%d (total=%d)",
                  (int) myTag, tick, cleared, cx, cy, radius, tactics.digDangerUntagged);
            // v28.0 Phase F11 (#63): Immediately clean any corridor tail orphaned by untagging entrance tile(s)!
            pruneOrphanedDigTasks(cp, tactics, tick, false);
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

            // v28.0 Phase F3: NEVER yank an Imp that is actively dragging an unconscious ally/prisoner
            // or was just dropped by unconscious-rescue within the last 90t (unless critically wounded <= 45% HP)!
            if (creature->draggingId != 0 && creatureHealthPercent(creature) > 45) {
                continue;
            }
            {
                bool onRescueMission = false;
                for (const RecentImpMove &rm : tactics.rescueImpCooldowns) {
                    if (rm.used && rm.tag == creature->f0_tagId && tick >= rm.tick && (tick - rm.tick) < 90u) {
                        onRescueMission = true;
                        break;
                    }
                }
                if (!onRescueMission) {
                    for (const RecentImpMove &rm : tactics.prisonerImpCooldowns) {
                        if (rm.used && rm.tag == creature->f0_tagId && tick >= rm.tick && (tick - rm.tick) < 90u) {
                            onRescueMission = true;
                            break;
                        }
                    }
                }
                if (onRescueMission && creatureHealthPercent(creature) > 50) continue;
            }
            ++workersNear;

            bool atHeart = workerX == (int) heart->x && workerY == (int) heart->y;
            if (atHeart || isNearTile(creature, heart->x, heart->y, heartSafeRadius)) {
                ++skippedHeartSafe;
                continue;
            }
            if (wasRecentlyImpMoved(tactics, creature->f0_tagId, tick, workerCooldown)) {
                ++skippedRecent;
                continue;
            }
            if (nearWorkerCount < (int) (sizeof(nearWorkers) / sizeof(nearWorkers[0]))) {
                nearWorkers[nearWorkerCount++] = creature;
            }
        }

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
                        recordDigDangerZone(tactics, fromX, fromY, tick, 720u);
                        untagDigTasksNearPoint(cp, tactics, fromX, fromY, 6, tick);
                    }
                }
            }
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

bool patch::smart_ai::isActiveComputerPlayer(const dk2::CPlayer *player) {
    return player != nullptr && player->computerPlayerOn != 0 && player->pComputerPlayer != nullptr;
}

bool patch::smart_ai::isHumanControlledPlayer(const dk2::CPlayer *player) {
    return player != nullptr && player->computerPlayerOn == 0;
}

void patch::smart_ai::reset() {
    patch::ai_sandbox::reset();
    if (!g_aiState.tuned.empty() || !g_aiState.tactics.empty()) {
        aiLog("[smart_ai] state reset on new game: %d tuned players and %d tactical states dropped",
              (int) g_aiState.tuned.size(), (int) g_aiState.tactics.size());
    }
    clearAllAiState(std::wstring());
    endMatchLogFile();
}

void patch::smart_ai::onMatchStart(dk2::CWorld *world, bool isLoadedSave, const char *savePath) {
    std::wstring currentMap;
    if (dk2::MyResources_instance.gameCfg.levelName) {
        currentMap = dk2::MyResources_instance.gameCfg.levelName;
    }
    clearAllAiState(currentMap);
    g_aiState.lastWorldPtr = world;
    g_aiState.lastObservedWorldTick = world ? world->getGameTick() : 0u;
    beginMatchLogFile(currentMap, isLoadedSave, savePath);
    int playMode = (int) dk2::MyResources_instance.gameCfg.useFe_playMode;
    aiLog("[smart_ai] match-start: version=Ded_AI_v28.0 (%s %s) map=%ls playMode=%d loadedSave=%d save=%s tick=%u entropy=%u (worldSeed=%u)",
          __DATE__, __TIME__, currentMap.c_str(), playMode, (int) isLoadedSave,
          (savePath && savePath[0]) ? savePath : "-",
          world ? world->getGameTick() : 0u,
          g_aiState.matchEntropy, world ? world->gameSeed : 0u);
    flushAiLogs();
}

void patch::smart_ai::onSaveGame(dk2::CWorld *world, const char *savePath) {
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
    g_aiState.lastWorldPtr = world;
    g_aiState.lastObservedWorldTick = world ? world->getGameTick() : 0u;
    beginMatchLogFile(currentMap, true, savePath);
    aiLog("[smart_ai] === GAME LOADED (in-game): version=Ded_AI_v28.0 (%s %s) save=%s map=%ls tick=%u ===",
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
    if (!enabled() || woundedRecoveryGraceTicks() <= 0) return false;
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
    // v18.5/v24.5: Unified cross-module anti-ping-pong guard so vanilla defender/role-drop does not
    // immediately overwrite a fresh self-preserve (120t), combat-micro (90t), or role-micro (120t) drop!
    if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, creature->f0_tagId, tick, 120u)) {
        return true;
    }
    if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, creature->f0_tagId, tick, 90u)) {
        return true;
    }
    if (wasTagOnCooldown(tactics->roleMicroCooldowns, creature->f0_tagId, tick, 120u)) {
        return true;
    }
    // v26.0 Wave 4B (#19/#20) + Wave 4D (#33): Unified researcher & Workshop crafter guards!
    if (isProtectedResearcher(cp, creature) || isProtectedWorkshopCrafter(cp, creature)) {
        return true;
    }
    return false;
}

void patch::smart_ai::noteDefenderDropped(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature) {
    if (!enabled() || !cp || !cp->world || !creature || !creature->f0_tagId) return;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return;
    uint32_t tick = cp->world->getGameTick();
    // v28.0 Phase F8 (#30): Protect freshly dropped defenders from immediate straggler-self-preserve bounce-back!
    recordTagCooldown(tactics->selfPreserveCooldowns, 32,
                      tactics->selfPreserveCooldownNext, creature->f0_tagId, tick, true);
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
    dk2::CRoom *ownHeartRm = nullptr;
    if (cp->cplayer->findRoomOfType(CRoom_typeId_DungeonHeart, &ownHeartRm) != 0
        && ownHeartRm && !ownHeartRm->destroyed && ownHeartRm->health > 0) {
        int observedMaxH = std::max(ownHeartRm->health, 4000);
        if (tactics && observedMaxH > tactics->initialHeartHealth) {
            tactics->initialHeartHealth = observedMaxH;
        }
        int denom = (tactics && tactics->initialHeartHealth > 0) ? tactics->initialHeartHealth : observedMaxH;
        return std::clamp((int) ((int64_t) ownHeartRm->health * 100 / denom), 0, 100);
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
    if (!reservePreserveActive(cp)) return false;
    if (!cp || !cp->cplayer || !candidate) return false;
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

        for (int guard = 0; guard < 256 && isValidRoomTag(rt); ++guard) {
            const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[rt];
            if (!rm) break;
            uint16_t nextTag = rm->playerRoomListNodeY;
            if (!rm->destroyed && !rm->beingDeleted && rm->playerId == myTag) {
                ++curRooms;
                curTotalRoomSlabs += std::max(0, (int) rm->size);
                int rHp = std::max(0, rm->health);
                curRoomHealthSum += (uint64_t) rHp;
                if (rm->typeId == CRoom_typeId_DungeonHeart) {
                    curHeartHp = rHp;
                    heartX = rm->centrePos.x;
                    heartY = rm->centrePos.y;
                } else {
                    if (curRoomsHealthCount < 64) {
                        curRoomsHealth[curRoomsHealthCount++] = {
                            rm->f0_tagId, rHp, rm->centrePos.x, rm->centrePos.y
                        };
                    }
                    for (int pi = 0; pi < tactics.prevRoomHealthCount; ++pi) {
                        if (tactics.prevRoomHealth[pi].tag == rm->f0_tagId) {
                            int drop = tactics.prevRoomHealth[pi].health - rHp;
                            if (drop > bestDamagedDrop) {
                                bestDamagedDrop = drop;
                                damagedRoomX = rm->centrePos.x;
                                damagedRoomY = rm->centrePos.y;
                            }
                            break;
                        }
                    }
                }
                // v26.0 Wave 4D (#28): Exclude CombatPit training sparring (ONLY when 0 visible enemies are
                // actually fighting in the Pit!) and distant forward outposts (>26 tiles from Heart)!
                if (rm->gameTickLastFightEffect > 0 && tick >= (uint32_t) rm->gameTickLastFightEffect
                    && (tick - (uint32_t) rm->gameTickLastFightEffect) <= 90u) {
                    int rHdx = (int) rm->centrePos.x - (int) heartX;
                    int rHdy = (int) rm->centrePos.y - (int) heartY;
                    bool nearHomeBase = (heartX == 0 && heartY == 0) || (rHdx * rHdx + rHdy * rHdy <= 26 * 26);
                    bool isPitSpar = false;
                    if (rm->typeId == CRoom_typeId_CombatPit) {
                        int visWP = 0, visHP = 0;
                        const std::vector<uint8_t> &visP = getFairVisibilityGrid(cp, tactics, 3, 5, visWP, visHP);
                        isPitSpar = (countFairEnemyCombatNearTile(cp, visP, visWP, visHP,
                                                                  (int) rm->centrePos.x, (int) rm->centrePos.y, 6) == 0);
                    }
                    if (nearHomeBase && !isPitSpar) {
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

        if (tactics.prevHeartHealth > 0 && curHeartHp < tactics.prevHeartHealth) {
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
                for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
                    dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                    if (!other) break;
                    pTag = other->nextIdx;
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
            tactics.siegeAlarmUntilTick = tick + 240u;
            tactics.siegeAlarmX = ax;
            tactics.siegeAlarmY = ay;
            tactics.siegeAlarmReason = triggeredReason;
            if (shouldLogThrottled(tactics.siegeAlarmLogSet, tactics.lastSiegeAlarmLogTick, tick, 180u)) {
                aiLog("[smart_ai] smart-siege-defense: player=%d tick=%u alarm=%s at=(%u,%u) heartHp=%d rooms=%d",
                      (int) myTag, tick, triggeredReason, (unsigned) ax, (unsigned) ay, curHeartHp, curRooms);
            }
        } else if (tactics.siegeAlarmActive) {
            // v26.0 Wave 4D (#28): NEVER extend home siegeAlarmActive indefinitely on distant 40-tile border
            // skirmishes (hasRealCombatImpl)! Extend ONLY on genuine Heart danger (with respondToAttack r<=14
            // fallback because updateSiegeDamageAlarm runs before computeSituationAssessment!).
            bool activeHeartThreat = (tactics.situation.valid && tactics.situation.heartInDanger);
            if (!activeHeartThreat && (heartX != 0 || heartY != 0)) {
                // P0 fix: MyComputerPlayer::respondToAttack has strictly 3 elements ([0..2], MyComputerPlayer.h:44),
                // and stale coordinates remain non-zero after _threatLevel drops to 0!
                for (int ri = 0; ri < 3; ++ri) {
                    if (cp->respondToAttack[ri]._threatLevel <= 0) continue;
                    if (cp->respondToAttack[ri].x == 0 && cp->respondToAttack[ri].y == 0) continue;
                    int rdx = (int) cp->respondToAttack[ri].x - (int) heartX;
                    int rdy = (int) cp->respondToAttack[ri].y - (int) heartY;
                    if (rdx * rdx + rdy * rdy <= 14 * 14) {
                        activeHeartThreat = true;
                        break;
                    }
                }
            }
            if (activeHeartThreat) {
                tactics.siegeAlarmUntilTick = std::max(tactics.siegeAlarmUntilTick, tick + 60u);
            } else if (tick > tactics.siegeAlarmUntilTick) {
                tactics.siegeAlarmActive = false;
                tactics.siegeAlarmReason = "none";
            }
        }
    }

patch::smart_ai::TickScope::TickScope(dk2::MyComputerPlayer *player) : cp(player) {
    if (!cp || !enabled() || !cp->cplayer) return;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return;

    releaseStuckHandThings(cp);
    runStaticMapBriefing(cp, *tactics);
    uint32_t tickPre = cp->world ? cp->world->getGameTick() : 0u;
    tickBriefingFlankPlanner(cp, *tactics, tickPre);
    updateFairVisibilityAndMemory(cp);
    tickFairImprisonPolicy(cp);

    uint32_t tick = cp->world ? cp->world->getGameTick() : 0;
    tactics->cachedRoomInvValid = false;
    tactics->cachedEcoStatsValid = false;
    updateSiegeDamageAlarm(cp, *tactics, tick);
    PlayerEconomyStats cachedStats;
    RoomInventory cachedInv;
    bool haveCachedSituation = false;
    if (patch::smart_ai::smartSituationModel() || patch::smart_ai::aiTelemetrySnapshots()) {
        computeSituationAssessment(cp, *tactics, tick, cachedStats, cachedInv);
        haveCachedSituation = true;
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
    evaluateOperationalPlan(cp, *tactics, tick,
                            haveCachedSituation ? &cachedStats : nullptr);
    // Audit Fix (3.5): Wire canonical Wave 2 activePriority veto hierarchy into legacy OpPlan
    // so active GambitExecution cleanly overrides passive Economy/Consolidate plans!
    if (tactics->activePriority == PlayerTactics::TacticalPriority::SurvivalSiege) {
        tactics->activeOpPlan = PlayerTactics::OpPlan::EmergencyDefense;
    } else if (tactics->activePriority == PlayerTactics::TacticalPriority::GambitExecution
               && tactics->activeOpPlan != PlayerTactics::OpPlan::EmergencyDefense) {
        tactics->activeOpPlan = PlayerTactics::OpPlan::PressAdvantage;
    }
    evaluateTacticalPattern(cp, *tactics, tick,
                            haveCachedSituation ? &cachedStats : nullptr,
                            haveCachedSituation ? &cachedInv : nullptr);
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
    // Any non-zero task, including a negative retreat order, means the army
    // is still busy and must not be sent to the training room.
    for (int i = 0; i < 3; ++i) {
        if (cp->respondToAttack[i]._threatLevel != 0) return 0;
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
    if (health < 0) health = 0;
    if (health > maxHealth) health = maxHealth;
    return std::clamp(health * 100 / maxHealth, 0, 100);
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
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            pTag = other->nextIdx;
            if (other == cp->cplayer || other->status != 0) continue;
            if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
            uint16_t cTag = other->ownedCreature_first;
            for (int guard = 0; guard < 256 && cTag > 0 && enemyCount < 24; ++guard) {
                dk2::CCreature *ec = (dk2::CCreature *) getSceneObjectSafe(cTag);
                if (!ec) break;
                uint16_t nextTag = ec->fC_playerNodeY;
                if (ec->f3C_health > 0 && ec->cstate.currentStateId != 0xD8
                    && ec->cstate.currentStateId != 51 && ec->cstate.currentStateId != 52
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
        if (ac->cstate.currentStateId == 0xD8) continue;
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
    // v28.0 Phase A (A1) + F11 (#59): Reject drop tiles in adjacent parallel tunnels separated by walls,
    // allowing up to 12 walk steps for RangedOrMagic on scanR=5 (around room corners) so casters don't fallback!
    int maxDropWalk = (role == DropRole::RangedOrMagic) ? 12 : 10;
    const uint8_t *tactWalkGrid = tactics ? computeLocalWalkDist(cp, *tactics, threatX, threatY, maxDropWalk) : nullptr;
    bool anyWalkReachable = false;
    if (tactWalkGrid) {
        for (int i = 0; i < 25 * 25; ++i) {
            if (tactWalkGrid[i] <= (uint8_t) maxDropWalk) { anyWalkReachable = true; break; }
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
            uint8_t wd = sampleLocalWalkDist(tactWalkGrid, threatX, threatY, tx, ty);
            if (anyWalkReachable && wd > (uint8_t) maxDropWalk) continue;

            int onEnemy = enemyCountAtDist(tx, ty, 0);
            int adjEnemy = enemyCountAtDist(tx, ty, 1);
            int distFromThreat = std::max(std::abs(tx - threatX), std::abs(ty - threatY));

            int score = (wd <= (uint8_t) maxDropWalk) ? (-(int) wd * 20) : 0;
            // v28.0 Phase F11 (#55): Strongly penalize tiles near a visible invulnerable Horned Reaper!
            int reaperAvoidR = (role == DropRole::RangedOrMagic) ? 4 : 3;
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
                    // Melee: drop 1-2 tiles off the enemy so get-up completes safely before contact.
                    if (distFromThreat == 1) score += 150;
                    else if (distFromThreat == 2) score += 120;
                    else if (distFromThreat == 0) score -= 350;
                    if (adjEnemy >= 3) score -= 180;  // avoid dropping solo melee straight into enemy crowd
                    if (towardHeart) score += 70;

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
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
        auto *pl = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!pl) break;
        pTag = pl->nextIdx;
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
    const uint8_t *walkGrid = tactics
                              ? computeLocalWalkDist(cp, *tactics, (int) threatX, (int) threatY,
                                                     std::min(12, maxRadius + 4))
                              : nullptr;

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
                uint8_t wd = sampleLocalWalkDist(walkGrid, (int) threatX, (int) threatY, tx, ty);
                if (wd <= 12u) {
                    if (wd < bestWalk || (wd == bestWalk && dSq < bestWalkDistSq)) {
                        bestWalk = wd;
                        bestWalkDistSq = dSq;
                        walkX = (uint16_t) tx;
                        walkY = (uint16_t) ty;
                    }
                }
                if (dSq < bestFallbackDistSq) {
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
        // Stop as soon as the reserve is already over strength: in that case
        // one reservist can be released without dropping below the request.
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
    const int roomTypes[] = {kRoomLair, kRoomTemple};
    for (int roomType : roomTypes) {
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
        result.tileX = heart->x;
        result.tileY = heart->y;
        result.moved = dropCreatureAt(cp, creature, heart->x, heart->y);
        result.usedHeart = result.moved;
        if (recoveryRoom && result.moved) {
            // handled below
        } else if (!recoveryRoom && result.moved) {
            aiLog("[smart_ai] wounded evacuation: tick=%u no free Lair/Temple, creature tag %d "
                  "hp=%d%% moved to the dungeon heart %d,%d",
                  tick, creature->f0_tagId, healthPercent, (int) heart->x, (int) heart->y);
        }
    }

    if (!result.moved) {
        // Last resort: put the creature back on its own tile instead of
        // keeping it in hand and breaking the owned-creature iteration.
        uint16_t homeX = (uint16_t) (creature->f16_pos.x >> 12);
        uint16_t homeY = (uint16_t) (creature->f16_pos.y >> 12);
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
    if (!creature) return;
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
    if (!cp || !cp->world) return;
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
    if (!creature) return;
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
    if (!creature) return;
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

