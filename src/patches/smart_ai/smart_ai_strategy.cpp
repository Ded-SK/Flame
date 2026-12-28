#include "smart_ai_internal.h"

using namespace patch::smart_ai::detail;

namespace patch::smart_ai::detail {

    namespace {
        FILE *g_teleLogFp = nullptr;
        std::string g_teleLogPath;
        bool g_teleAtExitRegistered = false;
        uint32_t g_teleLinesSinceFlush = 0;

        void __cdecl closeTeleLogFile() {
            if (g_teleLogFp) {
                std::fflush(g_teleLogFp);
                std::fclose(g_teleLogFp);
                g_teleLogFp = nullptr;
            }
            g_teleLogPath.clear();
            g_teleLinesSinceFlush = 0;
        }
    }  // namespace

    void telemetryLog(const char *format, ...) {
        const std::string &path = o_player_telemetry_log.get();
        if (path.empty()) return;
        char msg[2048];
        va_list args;
        va_start(args, format);
        vsnprintf(msg, sizeof(msg), format, args);
        va_end(args);
        if (!g_teleLogFp || g_teleLogPath != path) {
            closeTeleLogFile();
            g_teleLogFp = std::fopen(path.c_str(), "a");
            if (!g_teleLogFp) return;
            std::setvbuf(g_teleLogFp, nullptr, _IOFBF, 8192);
            g_teleLogPath = path;
            if (!g_teleAtExitRegistered) {
                g_teleAtExitRegistered = true;
                std::atexit(closeTeleLogFile);
            }
        }
        std::fputs(msg, g_teleLogFp);
        std::fputc('\n', g_teleLogFp);
        if (++g_teleLinesSinceFlush >= 32u) {
            std::fflush(g_teleLogFp);
            g_teleLinesSinceFlush = 0;
        }
    }

    const char *macroPhaseName(PlayerTactics::MacroPhase phase) {
        switch (phase) {
        case PlayerTactics::MacroPhase::Opening: return "Opening";
        case PlayerTactics::MacroPhase::Midgame: return "Midgame";
        case PlayerTactics::MacroPhase::Lategame: return "Lategame";
        case PlayerTactics::MacroPhase::UnderSiege: return "UnderSiege";
        }
        return "Opening";
    }

    const char *focusKindName(PlayerTactics::FocusKind kind) {
        switch (kind) {
        case PlayerTactics::FocusKind::Train: return "Train";
        case PlayerTactics::FocusKind::Research: return "Research";
        case PlayerTactics::FocusKind::Scout: return "Scout";
        case PlayerTactics::FocusKind::Economy: return "Economy";
        case PlayerTactics::FocusKind::Defense: return "Defense";
        default: return "None";
        }
    }

    int countPendingResearch(dk2::CWorld *world, dk2::CPlayer *player) {
        if (!world || !player) return 0;
        if (world->recearchOrder.opened != 0 && world->recearchOrder.items != 0
            && world->recearchOrder.numberOfUsedItems > 0) {
            dk2::CRoom *existingLib = nullptr;
            bool hasLib = (player->findRoomOfType(CRoom_typeId_Library, &existingLib) != 0);
            if (hasLib && player->researchPoint == 0) {
                return 0;
            }
            int count = 0;
            int total = world->recearchOrder.numberOfUsedItems;
            for (int idx = 1; idx <= total; ++idx) {
                if (player->fun_4C30F0(idx) != 0) ++count;
            }
            if (count == 0 && player->researchPoint > 0 && player->researchPoint <= total) {
                count = 1; // active spell upgrade in progress (base spell state == 3)
            }
            return count;
        }
        int count = 0;
        int maxSpells = world->v_getAvailableSpellCount();
        for (int i = 1; i <= maxSpells; ++i) {
            if (player->fun_4BAFA0((uint8_t) i) == 2) ++count;
        }
        int maxRooms = world->v_getAvailableRoomsCount();
        for (int i = 1; i <= maxRooms; ++i) {
            if (player->fun_4BAB20((uint8_t) i) == 2) ++count;
        }
        return count;
    }

    void updateGoldFlowSample(int curMoney, uint32_t tick, bool &init, int &sampleMoney,
                              uint32_t &sampleTick, int &netPer300Ticks) {
        if (!init || tick < sampleTick) {
            init = true;
            sampleMoney = curMoney;
            sampleTick = tick;
            netPer300Ticks = 0;
        } else if ((tick - sampleTick) >= 150u) {
            int dt = (int) (tick - sampleTick);
            int deltaPer300 = ((curMoney - sampleMoney) * 300) / std::max(1, dt);
            netPer300Ticks = (netPer300Ticks + deltaPer300) / 2;
            sampleMoney = curMoney;
            sampleTick = tick;
        }
    }

    void updateRollingStatWindow(int curMined, int curSpent, uint32_t tick, bool &init,
                                 uint32_t &windowTick, int &baseMined, int &baseSpent,
                                 int &outMinedWindow, int &outSpentWindow) {
        if (!init || tick < windowTick || curMined < baseMined || curSpent < baseSpent) {
            init = true;
            windowTick = tick;
            baseMined = curMined;
            baseSpent = curSpent;
            outMinedWindow = 0;
            outSpentWindow = 0;
            return;
        }
        if ((tick - windowTick) >= 300u) {
            int dt = (int) (tick - windowTick);
            int dm = std::max(0, curMined - baseMined);
            int ds = std::max(0, curSpent - baseSpent);
            outMinedWindow = (dm * 300) / std::max(1, dt);
            outSpentWindow = (ds * 300) / std::max(1, dt);
            baseMined = curMined;
            baseSpent = curSpent;
            windowTick = tick;
        }
    }

    // v29.0 A16-94 (SSOT): Unified reachable hostile combat check near own Dungeon Heart!
    // Excludes unconscious bodies (0xD8/0xD9 where f3C_health>0!), dying/in-hand (0x00200001u),
    // and prisoners (51/52 / isEnemyHiddenOrCaptive), while intentionally KEEPING 0x4C drop-stun
    // so enemy hand-drops right next to our Heart trigger immediate siege alarm!
    bool hasReachableHostileCombatNearHeart(dk2::MyComputerPlayer *cp,
                                            const std::vector<uint8_t> &visGrid, int visW, int visH,
                                            const dk2::Pos2us *heart, int radius) {
        if (!cp || !cp->cplayer || !cp->world || !heart) return false;
        int plGuardSt1 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardSt1 < 32; ++plGuardSt1) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextP = other->nextIdx;
            pTag = (nextP == pTag) ? 0u : nextP;
            if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
            for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
                if (!isLivingCombatCreature(ec)) continue;
                if ((ec->stateFlags & 0x00200001u) != 0u) continue;
                if (isUnconsciousBody(ec) || ec->cstate.currentStateId == 51u || ec->cstate.currentStateId == 52u
                    || isEnemyHiddenOrCaptive(ec)) {
                    continue;
                }
                int ex = (int) (ec->f16_pos.x >> 12);
                int ey = (int) (ec->f16_pos.y >> 12);
                if (std::max(std::abs(ex - (int) heart->x), std::abs(ey - (int) heart->y)) <= radius
                    && isGridCellVisible(visGrid, visW, visH, ex, ey)
                    && isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) ex, (uint16_t) ey)) {
                    return true;
                }
            }
        }
        return false;
    }

    PlayerTactics::MacroPhase classifyMacroPhase(uint32_t tick, const PlayerEconomyStats &stats,
                                                   const RoomInventory &inv, bool underSiege,
                                                   const SituationAssessment *sit,
                                                   int researchedTotal, int goldMinedWindow) {
        if (underSiege) return PlayerTactics::MacroPhase::UnderSiege;
        if (patch::smart_ai::smartSituationModel() && ((sit && sit->valid) || researchedTotal > 0 || goldMinedWindow > 0)) {
            int resTotal = (sit && sit->valid) ? sit->researchedTotal : researchedTotal;
            int minedWin = (sit && sit->valid) ? sit->goldMinedWindow : goldMinedWindow;
            int area = (sit && sit->valid) ? sit->dungeonArea : stats.dungeonArea;
            int funcCore = 0;
            if (inv.treasury.rooms > 0) ++funcCore;
            if (inv.lair.rooms > 0) ++funcCore;
            if (inv.hatchery.rooms > 0) ++funcCore;
            bool libUnavail = (sit && sit->valid && sit->libraryUnavailable);
            if (inv.library.functionalRooms > 0 || inv.library.rooms > 0 || libUnavail) ++funcCore;
            if (inv.training.functionalRooms > 0) ++funcCore;
            if (inv.workshop.functionalRooms > 0) ++funcCore;
            if (inv.prison.functionalRooms > 0) ++funcCore;
            if (inv.combatPit.functionalRooms > 0) ++funcCore;
            if (inv.temple.functionalRooms > 0) ++funcCore;

            int devScore = funcCore * 10;
            // v15.0 Phase 2: maps without Library never earn resTotal bonuses; compensate +30 so AI transitions to Midgame/Lategame.
            if (libUnavail) devScore += 30;
            if (stats.combatCount >= 6) devScore += 20;
            if (stats.combatCount >= 12) devScore += 20;
            if (stats.avgLevelTenths >= 35) devScore += 15;
            if (stats.avgLevelTenths >= 50) devScore += 15;
            if (resTotal >= 3) devScore += 15;
            if (resTotal >= 6) devScore += 15;
            if (area >= 80) devScore += 10;
            if (area >= 160) devScore += 10;
            if (minedWin >= 6000) devScore += 10;

            if (devScore < 45 || (inv.treasury.rooms + inv.lair.rooms + inv.hatchery.rooms < 2 && stats.combatCount < 4)) {
                return PlayerTactics::MacroPhase::Opening;
            }
            if (devScore >= 95 || (stats.combatCount >= 14 && stats.avgLevelTenths >= 45)
                || (tick >= 12000u && devScore >= 70)) {
                return PlayerTactics::MacroPhase::Lategame;
            }
            return PlayerTactics::MacroPhase::Midgame;
        }
        if (tick < 3600u || stats.combatCount < 6
            || inv.treasury.rooms == 0 || inv.lair.rooms == 0
            || inv.hatchery.rooms == 0 || inv.training.rooms == 0) {
            return PlayerTactics::MacroPhase::Opening;
        }
        if (tick >= 10800u || stats.combatCount >= 14 || stats.avgLevelTenths >= 50) {
            return PlayerTactics::MacroPhase::Lategame;
        }
        return PlayerTactics::MacroPhase::Midgame;
    }

    void computeSituationAssessment(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                    PlayerEconomyStats &outStats, RoomInventory &outInv) {
        outStats = PlayerEconomyStats();
        outInv = RoomInventory();
        if (!cp || !cp->cplayer || !cp->world) return;

        if (patch::smart_ai::smartSituationModel() && !g_aiState.situationModelInitLogged) {
            g_aiState.situationModelInitLogged = true;
            aiLog("[smart_ai] smart-situation-model enabled: unified honest SituationAssessment & hybrid phase active");
        }

        outStats = computePlayerEconomyStats(cp->world, cp->cplayer);
        collectRoomInventory(cp, outInv);

        int curMoney = cp->cplayer->money;
        updateGoldFlowSample(curMoney, tick, tactics.goldFlowInit, tactics.goldFlowSampleMoney,
                             tactics.goldFlowSampleTick, tactics.goldNetPer300Ticks);
        int minedTot = std::max(0, cp->cplayer->statictics.goldMined);
        int spentTot = std::max(0, cp->cplayer->statictics.moneySpent);
        updateRollingStatWindow(minedTot, spentTot, tick, tactics.statWindowInit, tactics.statWindowTick,
                                tactics.statWindowBaseMined, tactics.statWindowBaseSpent,
                                tactics.goldMinedWindow, tactics.moneySpentWindow);

        SituationAssessment &s = tactics.situation;
        s = SituationAssessment();
        s.valid = true;
        s.tick = tick;

        // Economy & mana
        s.gold = curMoney;
        s.goldNetPer300 = tactics.goldNetPer300Ticks;
        s.goldMinedWindow = tactics.goldMinedWindow;
        s.moneySpentWindow = tactics.moneySpentWindow;
        s.goldMinedTotal = minedTot;
        s.moneySpentTotal = spentTot;
        s.ticksToPayday = outStats.ticksToPayday;
        s.totalWage = outStats.totalWage;
        int reqPay = (outStats.totalWage * patch::smart_ai::paydayBufferMultiplierPercent()) / 100;
        if (outStats.totalWage <= 0) {
            s.paydayCoveragePct = 200;
            s.paydayRiskIndex = 0;
        } else {
            int den = std::max(1, reqPay);
            s.paydayCoveragePct = std::clamp((int) ((int64_t) std::max(0, curMoney) * 100 / den), 0, 300);
            int deficitPct = std::max(0, 100 - s.paydayCoveragePct);
            int urgency = (outStats.ticksToPayday <= 600) ? 100
                          : (outStats.ticksToPayday <= 1200) ? 75
                          : (outStats.ticksToPayday <= 2400) ? 45 : 25;
            s.paydayRiskIndex = std::clamp((deficitPct * urgency) / 100, 0, 100);
            if (tactics.goldNetPer300Ticks < 0 && s.paydayCoveragePct < 120) {
                s.paydayRiskIndex = std::clamp(s.paydayRiskIndex + 15, 0, 100);
            }
        }

        s.mana = cp->cplayer->mana;
        s.maxMana = std::max(1, cp->cplayer->maxMana);
        s.manaPct = std::clamp((int) ((int64_t) s.mana * 100 / s.maxMana), 0, 100);
        s.netManaPerSec = cp->cplayer->fun_4C1770();
        s.manaReserve = effectiveManaReserve(cp);
        int eco = 25;
        eco += std::clamp(curMoney / 400, 0, 30);
        eco += std::clamp((tactics.goldNetPer300Ticks + 1500) / 150, -15, 20);
        eco += std::clamp(s.manaPct / 4, 0, 20);
        eco += (s.netManaPerSec >= 30) ? 5 : ((s.netManaPerSec < 0) ? -10 : 0);
        eco -= (s.paydayRiskIndex * 35) / 100;
        s.economyIndex = std::clamp(eco, 0, 100);

        // Base & logistics
        s.dungeonArea = outStats.dungeonArea;
        s.totalRooms = outInv.totalRooms;
        s.totalSlabs = outInv.totalSlabs;
        s.functional3x3Rooms = outInv.functional3x3Rooms;
        s.crooked3x3Rooms = outInv.crooked3x3Rooms;
        s.lairUsed = outInv.lair.used;
        s.lairCap = outInv.lair.capacity;
        s.prisonUsed = outInv.prison.used;
        s.prisonCap = outInv.prison.capacity;
        s.researchedTotal = std::max(0, cp->cplayer->statictics.numberOfThingsResearched);
        s.pendingResearchCount = countPendingResearch(cp->world, cp->cplayer);
        s.activeResearchers = outStats.researchingCount;
        s.manufacturedTotal = std::max(0, cp->cplayer->statictics.itemsManufactured);
        s.manufactureQueue = std::max(0, (int) cp->cplayer->manufactures.numberOfUsedItems);
        s.activeManufacturers = outStats.manufacturingCount;
        s.chokepointCount = (int) tactics.chokepoints.size();
        for (int i = 0; i < 4; ++i) {
            if (cp->goldDeposits[i].f4 > 0 || cp->goldDeposits[i].x != 0 || cp->goldDeposits[i].y != 0) {
                ++s.knownGoldDeposits;
                s.goldReachable = true;
            }
        }
        for (const PlayerTactics::StaticPoi &poi : tactics.briefingPois) {
            if (poi.kind == 4u && !poi.scouted) ++s.knownGoldDeposits;
        }
        if (cp->cplayer->taskStack) {
            s.activeDigTasks = (int) cp->cplayer->taskStack->numberInTaskList[1];
            s.activeGoldTasks = (int) cp->cplayer->taskStack->numberInTaskList[2];
        }
        s.impTasksStalled = tactics.impTasksStalled;
        s.libraryUnavailable = (outInv.library.rooms == 0 && hasLibraryOrUnavailable(cp, outInv));

        int coreScore = 0;
        if (outInv.treasury.rooms > 0) coreScore += 10;
        if (outInv.lair.rooms > 0) coreScore += 10;
        if (outInv.hatchery.rooms > 0) coreScore += 10;
        if (outInv.library.functionalRooms > 0 || s.libraryUnavailable) coreScore += 10;
        if (outInv.training.functionalRooms > 0) coreScore += 10;
        if (outInv.workshop.functionalRooms > 0) coreScore += 8;
        if (outInv.prison.functionalRooms > 0) coreScore += 7;
        if (outInv.combatPit.functionalRooms > 0) coreScore += 8;
        if (outInv.temple.functionalRooms > 0) coreScore += 7;
        int baseSc = coreScore + std::clamp(s.dungeonArea / 12, 0, 15) + (s.goldReachable ? 5 : 0);
        baseSc -= std::min(25, s.crooked3x3Rooms * 8);
        if (s.impTasksStalled) baseSc -= 10;
        s.baseIndex = std::clamp(baseSc, 0, 100);

        // Combat & operational
        s.impCount = outStats.impCount;
        s.combatCount = outStats.combatCount;
        s.meleeCount = outStats.meleeCount;
        s.rangedOnlyCount = outStats.rangedOnlyCount;
        s.magicCount = outStats.magicCount;
        s.avgLevelTenths = outStats.avgLevelTenths;
        s.maxLevel = outStats.maxLevel;
        s.avgHpPct = outStats.avgHpPercent;
        s.idleCombatCount = outStats.idleCombatCount;
        s.unhappyCount = outStats.unhappyCount;
        s.unconsciousCount = outStats.unconsciousCount;
        s.fightingCount = outStats.fightingCount;
        s.recentLosses = std::max(0, tactics.totalArmyLosses - tactics.lossWindowBaseLosses);
        s.killsTotal = std::max(0, cp->cplayer->statictics.enemyCreaturesKilled);
        s.convertedTotal = std::max(0, cp->cplayer->statictics.creaturesConverted);

        for (int i = 0; i < 16; ++i) {
            if (tactics.enemyMemory[i].seen) {
                ++s.observedEnemyContacts;
                s.maxObservedEnemyPower = std::max(s.maxObservedEnemyPower, tactics.enemyMemory[i].observedPower);
            }
        }
        for (uint32_t t : tactics.observedAttackTicks) {
            if (t > 0u && tick >= t && (tick - t) <= 2400u) ++s.recentAttackCount;
        }
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        // v16.0 + v26.0 + v29.0 A16-94 (SSOT): heartInDanger ONLY on openly-reachable visible LIVE hostile combat
        // creatures within 8 tiles of Heart (excluding 0xD8 bodies & 51/52 prisoners in own Prison/Torture!) OR
        // actual heart-damaged siege alarm — kills 28x false [ASLEEP-IN-SIEGE] from own prisoners & tick=1 walls!
        if (heart) {
            int visW = 0, visH = 0;
            const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);
            if (hasReachableHostileCombatNearHeart(cp, visGrid, visW, visH, heart, 8)) {
                s.heartInDanger = true;
            }
        }
        s.fightActive = hasRealCombatImpl(cp)
                        || outStats.fightingCount > 0;
        if (patch::smart_ai::smartSiegeDefense() && tactics.siegeAlarmActive
            && std::strcmp(tactics.siegeAlarmReason, "heart-damaged") == 0) {
            s.heartInDanger = true;
        }
        s.postSkirmishActive = isPostSkirmishWindowActive(&tactics, tick);
        s.pressureLevel = tactics.adaptedPressureLevel;

        int cbt = std::clamp(s.combatCount * 4, 0, 40)
                  + std::clamp(s.avgLevelTenths / 2, 0, 25)
                  + std::clamp(s.avgHpPct / 4, 0, 25)
                  + ((s.meleeCount >= 2 && (s.rangedOnlyCount + s.magicCount) >= 2) ? 10 : 0);
        cbt -= std::min(20, s.unhappyCount * 4 + s.unconsciousCount * 3);
        cbt -= std::min(20, s.recentLosses * 4);
        if (s.heartInDanger) cbt -= 15;
        s.combatIndex = std::clamp(cbt, 0, 100);
    }

    uint32_t hashDecisionStrings(const char *a, const char *b, const char *c) {
        uint32_t h = 2166136261u;
        const char *parts[3] = {a ? a : "", b ? b : "", c ? c : ""};
        for (const char *p : parts) {
            while (*p) {
                h ^= (uint8_t) *p++;
                h *= 16777619u;
            }
            h ^= '|';
            h *= 16777619u;
        }
        return h;
    }

    void logAiDecision(dk2::MyComputerPlayer *cp, PlayerTactics *tactics, uint32_t tick,
                       const char *domain, const char *chosen, const char *alts, const char *reason) {
        if (!patch::smart_ai::aiTelemetrySnapshots() || !cp || !cp->cplayer) return;
        // v29.0 A16-117: Hash (domain, chosen) without volatile numeric reason strings so unchanged
        // periodic decisions genuinely throttle to 1200u while real flips log immediately!
        uint32_t sig = hashDecisionStrings(domain, chosen, "");
        if (tactics) {
            if (patch::smart_ai::smartContextLogging()) {
                uint32_t dHash = hashDecisionStrings(domain, "", "");
                PlayerTactics::DecisionDomainSlot *slot = nullptr;
                int oldestIdx = 0;
                for (int i = 0; i < 8; ++i) {
                    if (tactics->decisionSlots[i].used && tactics->decisionSlots[i].domainHash == dHash) {
                        slot = &tactics->decisionSlots[i];
                        break;
                    }
                    if (!tactics->decisionSlots[i].used) {
                        slot = &tactics->decisionSlots[i];
                        break;
                    }
                    if (tactics->decisionSlots[i].lastTick < tactics->decisionSlots[oldestIdx].lastTick) {
                        oldestIdx = i;
                    }
                }
                if (!slot) slot = &tactics->decisionSlots[oldestIdx];
                bool changed = (!slot->used || slot->domainHash != dHash || sig != slot->lastSig);
                // v29.0 A16-117: Compress unchanged periodic DECISION echoes (300u -> 1200u, changed 30u -> 60u)
                uint32_t minGap = changed ? 60u : 1200u;
                if (slot->used && slot->domainHash == dHash && tick >= slot->lastTick
                    && (tick - slot->lastTick) < minGap) {
                    return;
                }
                slot->used = true;
                slot->domainHash = dHash;
                slot->lastTick = tick;
                slot->lastSig = sig;
            } else {
                bool changed = (sig != tactics->lastDecisionSig);
                uint32_t minGap = changed ? 60u : 1200u;
                if (tactics->decisionLogSet && tick >= tactics->lastDecisionLogTick
                    && (tick - tactics->lastDecisionLogTick) < minGap) {
                    return;
                }
                tactics->decisionLogSet = true;
                tactics->lastDecisionLogTick = tick;
                tactics->lastDecisionSig = sig;
            }
        }
        const SituationAssessment *s = (tactics && tactics->situation.valid) ? &tactics->situation : nullptr;
        const char *pat = (tactics && patch::smart_ai::smartTacticalPatterns())
                          ? tacticalPatternName(tactics->activePattern)
                          : "Default";
        const char *sty = (tactics && patch::smart_ai::smartTacticalPatterns())
                          ? styleBiasName(tactics->styleBias)
                          : "Default";
        const char *opp = (tactics && patch::smart_ai::fairOpponentProfiling())
                          ? opponentProfileName(tactics->opponentProfile)
                          : "Default";
        aiLog("[smart_ai] DECISION tick=%u player=%u domain=%s chosen=%s alts=[%s] reason=%s "
              "pat=%s(%s) opp=%s idx=(eco=%d base=%d cbt=%d payRisk=%d)",
              tick, (unsigned) cp->cplayer->f0_tagId,
              domain ? domain : "none",
              chosen ? chosen : "none",
              alts ? alts : "",
              reason ? reason : "none",
              pat, sty, opp,
              s ? s->economyIndex : -1, s ? s->baseIndex : -1,
              s ? s->combatIndex : -1, s ? s->paydayRiskIndex : -1);
    }

    void tickContextTelemetryEvents(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                    const PlayerEconomyStats &stats, const RoomInventory &inv,
                                    uint32_t tick) {
        if (!patch::smart_ai::smartContextLogging() || !patch::smart_ai::aiTelemetrySnapshots()) return;
        if (!cp || !cp->cplayer) return;
        if (!g_aiState.contextLoggingInitLogged) {
            g_aiState.contextLoggingInitLogged = true;
            aiLog("[smart_ai] smart-context-logging enabled: per-domain DECISION & CONTEXT_EVENT watchers active");
        }

        const SituationAssessment &s = tactics.situation;
        const char *docStr = patch::smart_ai::smartDoctrinePlanner() ? doctrineName(tactics.activeDoctrine) : "Default";
        const char *opStr = patch::smart_ai::smartOperationalPlanner() ? opPlanName(tactics.activeOpPlan) : "Default";
        const char *patStr = patch::smart_ai::smartTacticalPatterns() ? tacticalPatternName(tactics.activePattern) : "Default";

        int maxThreat = 0;
        for (int i = 0; i < 3; ++i) {
            maxThreat = std::max(maxThreat, (int) cp->respondToAttack[i]._threatLevel);
        }
        // v29.0 A16-117: Filter minor THREAT_SPIKE noise (require >=400 and >=25% / +500 jump, 240u CD)
        bool threatSpike = (maxThreat >= 400 && tactics.prevContextThreat == 0)
                           || (maxThreat >= 400
                               && maxThreat >= tactics.prevContextThreat + std::max(500, tactics.prevContextThreat / 4));
        if (threatSpike && (tactics.lastThreatSpikeTick == 0u || tick < tactics.lastThreatSpikeTick
                            || (tick - tactics.lastThreatSpikeTick) >= 240u)) {
            tactics.lastThreatSpikeTick = tick;
            aiLog("[smart_ai] CONTEXT_EVENT tick=%u player=%u type=THREAT_SPIKE threat=%d->%d "
                  "doc=%s op=%s pat=%s gold=%d mana=%d%% army=%d",
                  tick, (unsigned) cp->cplayer->f0_tagId, tactics.prevContextThreat, maxThreat,
                  docStr, opStr, patStr, cp->cplayer->money, s.manaPct, stats.combatCount);
        }
        tactics.prevContextThreat = maxThreat;

        bool paydayRiskNow = (s.valid && s.paydayRiskIndex >= 60);
        bool paydayClearNow = (s.valid && s.paydayRiskIndex < 25);
        if ((paydayRiskNow && !tactics.prevContextPaydayRisk)
            || (paydayClearNow && tactics.prevContextPaydayRisk)) {
            if (tactics.lastPaydayEventTick == 0u || tick < tactics.lastPaydayEventTick
                || (tick - tactics.lastPaydayEventTick) >= 180u) {
                tactics.lastPaydayEventTick = tick;
                aiLog("[smart_ai] CONTEXT_EVENT tick=%u player=%u type=%s payRisk=%d paydayIn=%d wage=%d gold=%d flow=%d",
                      tick, (unsigned) cp->cplayer->f0_tagId,
                      paydayRiskNow ? "PAYDAY_RISK" : "PAYDAY_SAFE",
                      s.paydayRiskIndex, s.ticksToPayday, s.totalWage, cp->cplayer->money, s.goldNetPer300);
            }
            tactics.prevContextPaydayRisk = paydayRiskNow;
        }

        bool goldLowNow = (cp->cplayer->money < 2000);
        bool goldRecoveredNow = (cp->cplayer->money >= 4500);
        if ((goldLowNow && !tactics.prevContextGoldLow)
            || (goldRecoveredNow && tactics.prevContextGoldLow)) {
            if (tactics.lastGoldEventTick == 0u || tick < tactics.lastGoldEventTick
                || (tick - tactics.lastGoldEventTick) >= 180u) {
                tactics.lastGoldEventTick = tick;
                aiLog("[smart_ai] CONTEXT_EVENT tick=%u player=%u type=%s gold=%d flow=%d doc=%s pat=%s rooms=%d",
                      tick, (unsigned) cp->cplayer->f0_tagId,
                      goldLowNow ? "GOLD_COLLAPSE" : "GOLD_RECOVERED",
                      cp->cplayer->money, s.goldNetPer300, docStr, patStr, inv.totalRooms);
            }
            tactics.prevContextGoldLow = goldLowNow;
        }

        if (tactics.lastFocusKind != PlayerTactics::FocusKind::None
            && tactics.lastFocusKind != tactics.prevLoggedFocus) {
            if (tactics.lastFocusShiftTick == 0u || tick < tactics.lastFocusShiftTick
                || (tick - tactics.lastFocusShiftTick) >= 360u) {
                tactics.lastFocusShiftTick = tick;
                aiLog("[smart_ai] CONTEXT_EVENT tick=%u player=%u type=FOCUS_SHIFT %s->%s doc=%s pat=%s",
                      tick, (unsigned) cp->cplayer->f0_tagId,
                      focusKindName(tactics.prevLoggedFocus), focusKindName(tactics.lastFocusKind),
                      docStr, patStr);
            }
            tactics.prevLoggedFocus = tactics.lastFocusKind;
        }
    }

    // v29.0 A16-114 & A16-116: High-frequency (every strategic pulse ~15-30t) own Heart HP milestones & end-summary cache.
    // Runs on every macro pulse instead of 300t snapshot so fast 7-second Heart melts reliably log 75/50/25/10%!
    int updateOwnHeartTelemetry(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                const PlayerEconomyStats &stats, uint32_t tick) {
        if (!cp || !cp->cplayer) return 0;
        int heartHpPct = computeOwnHeartHpPercent(cp, tactics);
        tactics.summaryPlayerTag = cp->cplayer->f0_tagId;
        tactics.lastSummaryHeartHpPct = heartHpPct;
        tactics.lastSummaryArmy = stats.combatCount;
        tactics.lastSummaryAvgLv10 = stats.avgLevelTenths;
        tactics.lastSummaryKills = std::max(0, cp->cplayer->statictics.enemyCreaturesKilled)
                                   + std::max(0, cp->cplayer->statictics.heroesDestroyed);
        tactics.lastSummaryConv = std::max(0, cp->cplayer->statictics.creaturesConverted);

        static constexpr int kHeartMarks[4] = {75, 50, 25, 10};
        if (tick >= 100u && tactics.initialHeartHealth > 0) {
            int crossedMark = -1;
            for (int mi = 0; mi < 4; ++mi) {
                uint8_t bit = (uint8_t) (1u << (unsigned) mi);
                if ((tactics.heartMilestoneMask & bit) == 0u && heartHpPct <= kHeartMarks[mi]) {
                    tactics.heartMilestoneMask |= bit;
                    crossedMark = kHeartMarks[mi];
                }
            }
            if (crossedMark >= 0) {
                aiLog("[smart_ai] HEART_MILESTONE tick=%u player=%u mark<=%d%% hp=%d%% army=%d fight=%d mana=%d gold=%d",
                      tick, (unsigned) cp->cplayer->f0_tagId, crossedMark, heartHpPct,
                      stats.combatCount, stats.fightingCount,
                      cp->cplayer->mana, cp->cplayer->money);
            }
        }
        return heartHpPct;
    }

    void emitAiTelemetrySnapshot(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 const PlayerEconomyStats &stats, const RoomInventory &inv, uint32_t tick) {
        if (!patch::smart_ai::aiTelemetrySnapshots() || !cp || !cp->cplayer) return;
        if (!g_aiState.aiTelemetryInitLogged) {
            g_aiState.aiTelemetryInitLogged = true;
            aiLog("[smart_ai] ai-telemetry-snapshots enabled: interval=%d ticks situationModel=%d",
                  patch::smart_ai::aiTelemetryIntervalTicks(), (int) patch::smart_ai::smartSituationModel());
        }
        int interval = patch::smart_ai::aiTelemetryIntervalTicks();
        if (tactics.aiSnapshotLogged && tick >= tactics.lastAiSnapshotTick
            && (int32_t) (tick - tactics.lastAiSnapshotTick) < interval) {
            return;
        }
        tactics.aiSnapshotLogged = true;
        tactics.lastAiSnapshotTick = tick;

        const SituationAssessment &s = tactics.situation;
        const char *doctrine = patch::smart_ai::smartDoctrinePlanner()
                               ? doctrineName(tactics.activeDoctrine)
                               : (patch::smart_ai::smartContextualStrategy()
                                  ? contextualStrategyModeName(tactics.roomStrategyMode)
                                  : "Default");
        const char *opPlan = patch::smart_ai::smartOperationalPlanner()
                             ? opPlanName(tactics.activeOpPlan)
                             : "Default";
        const char *pattern = patch::smart_ai::smartTacticalPatterns()
                              ? tacticalPatternName(tactics.activePattern)
                              : "Default";
        const char *style = patch::smart_ai::smartTacticalPatterns()
                            ? styleBiasName(tactics.styleBias)
                            : "Default";
        const char *tempo = patch::smart_ai::smartProactiveStrategy()
                            ? tempoStateName(tactics.tempoState)
                            : "Default";
        const char *oppProf = patch::smart_ai::fairOpponentProfiling()
                              ? opponentProfileName(tactics.opponentProfile)
                              : "Default";
        const char *oppErr = (patch::smart_ai::smartOutcomeReflection() && tactics.outcome.lastErrorTag)
                             ? tactics.outcome.lastErrorTag
                             : "none";
        // v29.0 A16-111 & A16-114 & A16-116: Heart HP%, active CTA coords, live CombatPit fighters!
        int heartHpPct = updateOwnHeartTelemetry(cp, tactics, stats, tick);
        bool ctaOnNow = ((cp->flags & MCPF_CallToArmsInUse) != 0);
        int ctaSnapX = ctaOnNow ? (cp->callToArmsPos.x >> 12) : 0;
        int ctaSnapY = ctaOnNow ? (cp->callToArmsPos.y >> 12) : 0;
        int pitFightersNow = 0;
        if (inv.combatPit.rooms > 0) {
            dk2::CRoom *ownPitsSnap[8] = {};
            int ownPitSnapCnt = 0;
            uint16_t pRmTag = cp->cplayer->roomList;
            for (int guard = 0; guard < 256 && isValidRoomTag(pRmTag); ++guard) {
                dk2::CRoom *prm = (dk2::CRoom *) dk2::sceneObjects[pRmTag];
                if (!prm) break;
                uint16_t nextPRm = prm->playerRoomListNodeY;
                if (!prm->destroyed && !prm->beingDeleted && prm->functional != 0
                    && prm->typeId == CRoom_typeId_CombatPit
                    && prm->playerId == cp->cplayer->f0_tagId
                    && ownPitSnapCnt < 8) {
                    ownPitsSnap[ownPitSnapCnt++] = prm;
                }
                if (nextPRm == pRmTag) break;
                pRmTag = nextPRm;
            }
            // v30.0 Wave E7-5: Count CombatPit fighters via unified isActiveOrFreshPitOccupant SSOT
            // (closes 36-44% AI_SNAPSHOT undercount from roomId==0 / 0x4C drop-stun while ignoring rim spectators!).
            if (ownPitSnapCnt > 0) {
                for (dk2::CCreature *pc : safeOwnedCreatures(cp->cplayer)) {
                    if (!isLivingCombatCreature(pc) || isUnconsciousBody(pc)) continue;
                    for (int pi = 0; pi < ownPitSnapCnt; ++pi) {
                        if (isActiveOrFreshPitOccupant(cp, pc, ownPitsSnap[pi])) {
                            ++pitFightersNow;
                            break;
                        }
                    }
                }
            }
        }

        const char *postureStr = strategicPostureName(tactics.posture);
        aiLog("[smart_ai] AI_SNAPSHOT tick=%u player=%u phase=%s posture=%s tempo=%s doctrine=%s opPlan=%s pattern=%s style=%s opp=%s(%d) err=%s conf=(%d/%d/%d) focus=%s "
              "heart=%d%% cta=%d(%d,%d) "
              "idx=(eco=%d base=%d cbt=%d payRisk=%d press=%d) "
              "gold=%d flow=%d minedWin=%d spentWin=%d minedTot=%d spentTot=%d "
              "paydayIn=%d wage=%d cov=%d%% tight=%d/%d "
              "mana=%d/%d(%d%%) netMana=%d resv=%d area=%d imps=%d "
              "tasks=(dig=%d gold=%d stall=%d) "
              "army=%d(M=%d R=%d Mag=%d avgLv=%.1f maxLv=%d avgHp=%d%% idle=%d unhap=%d unc=%d fight=%d loss=%d kills=%d conv=%d) "
              "rooms=%d(slabs=%d func3x3=%d crook3x3=%d T=%d L=%d(%d/%d) H=%d Tr=%d Lib=%d W=%d P=%d(%d/%d) To=%d Pi=%d(%d) Te=%d) "
              "tech=(res=%d pend=%d rsch=%d mfg=%d q=%d craft=%d) "
              "def=(d=%d t=%d chokes=%d) contacts=%d(maxPwr=%d atk=%d)",
              tick, (unsigned) cp->cplayer->f0_tagId,
              macroPhaseName(tactics.macroPhase), postureStr, tempo, doctrine, opPlan, pattern, style,
              oppProf, tactics.opponentConfidence, oppErr,
              tactics.outcome.confEconomy, tactics.outcome.confCombat, tactics.outcome.confBuild,
              focusKindName(tactics.lastFocusKind),
              heartHpPct, (int) ctaOnNow, ctaSnapX, ctaSnapY,
              s.economyIndex, s.baseIndex, s.combatIndex, s.paydayRiskIndex, s.pressureLevel,
              s.gold, s.goldNetPer300, s.goldMinedWindow, s.moneySpentWindow, s.goldMinedTotal, s.moneySpentTotal,
              s.ticksToPayday, s.totalWage, s.paydayCoveragePct,
              (int) tactics.paydayTight, (int) tactics.proactiveCashTight,
              s.mana, s.maxMana, s.manaPct, s.netManaPerSec, s.manaReserve,
              s.dungeonArea, stats.impCount,
              s.activeDigTasks, s.activeGoldTasks, (int) s.impTasksStalled,
              stats.combatCount, stats.meleeCount, stats.rangedOnlyCount, stats.magicCount,
              stats.avgLevelTenths / 10.0, stats.maxLevel, stats.avgHpPercent,
              stats.idleCombatCount, stats.unhappyCount, stats.unconsciousCount,
              stats.fightingCount, tactics.totalArmyLosses, s.killsTotal, s.convertedTotal,
              inv.totalRooms, inv.totalSlabs, inv.functional3x3Rooms, inv.crooked3x3Rooms,
              inv.treasury.rooms, inv.lair.rooms, inv.lair.used, inv.lair.capacity,
              inv.hatchery.rooms, inv.training.rooms, inv.library.rooms, inv.workshop.rooms,
              inv.prison.rooms, inv.prison.used, inv.prison.capacity,
              inv.torture.rooms, inv.combatPit.rooms, pitFightersNow, inv.temple.rooms,
              s.researchedTotal, s.pendingResearchCount, s.activeResearchers,
              s.manufacturedTotal, s.manufactureQueue, s.activeManufacturers,
              stats.doorCount, stats.trapCount, s.chokepointCount,
              s.observedEnemyContacts, s.maxObservedEnemyPower, s.recentAttackCount);
    }

    /**
     * v13.5 honest periodic match analytics layer (strictly zero maphack):
     * diagnoses real AI bottlenecks every 1800 ticks (or on UnderSiege alert)
     * across training avgLv lag, 500 mana/s regen cap gap, dig-queue stalls,
     * Create Gold mana burn, hand-hold watchdog, Portal cap vs Lair beds,
     * Workshop/fortification coverage and Prison->Torture conversions.
     */
    void emitMatchAnalyticsSummary(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                   const PlayerEconomyStats &stats, const RoomInventory &inv, uint32_t tick) {
        if (!patch::smart_ai::matchAnalyticsSummary() || !cp || !cp->cplayer) return;
        bool underSiegeNow = (tactics.macroPhase == PlayerTactics::MacroPhase::UnderSiege);
        uint32_t interval = underSiegeNow ? 900u : 1800u;
        if (tactics.matchAnalyticsLogged && tick >= tactics.lastMatchAnalyticsTick
            && (tick - tactics.lastMatchAnalyticsTick) < interval) {
            return;
        }
        tactics.matchAnalyticsLogged = true;
        tactics.lastMatchAnalyticsTick = tick;

        const SituationAssessment &s = tactics.situation;
        int maxManaCap = (int) cp->cplayer->maxManaGainPerSecond;
        int manaCapGap = (maxManaCap > 0) ? std::max(0, maxManaCap - s.netManaPerSec) : 0;
        int maxPortalCap = computeEffectivePortalCap(cp);
        int avgLvGapTenths = std::max(0, stats.maxLevel * 10 - stats.avgLevelTenths);

        // Identify the primary honest bottleneck for post-match tuning.
        const char *bottleneck = "balanced";
        if (tactics.impTasksStalled || s.activeDigTasks >= 12) {
            bottleneck = "dig-queue-stall";
        } else if (tick >= 3600u && stats.combatCount >= 10 && stats.avgLevelTenths < 25) {
            bottleneck = "novice-training-lag";
        } else if (tick >= 3600u && manaCapGap >= 100) {
            bottleneck = "mana-cap-area-gap";
        } else if (tactics.createGoldManaSpent >= 90000 && s.manaPct < 35) {
            bottleneck = "create-gold-mana-burn";
        } else if (tick >= 4500u && inv.workshop.rooms == 0) {
            bottleneck = "missing-workshop";
        } else if (tick >= 5400u && inv.workshop.rooms > 0 && stats.doorCount + stats.trapCount == 0) {
            bottleneck = "zero-fortifications";
        } else if (tactics.handMaxHoldTicks > 2u || tactics.handForcedReleases >= 5) {
            bottleneck = "hand-hold-stuck";
        } else if (inv.lair.capacity > 0 && stats.combatCount >= inv.lair.capacity) {
            bottleneck = "lair-bed-cap";
        }

        aiLog("[smart_ai] MATCH_ANALYTICS tick=%u player=%u phase=%s bottleneck=%s "
              "army=%d/%d(avgLv=%.1f maxLv=%d lvGap=%.1f rot=%d cull=%d loss=%d kills=%d conv=%d) "
              "mana=%d%% net=%d/%d(gap=%d area=%d imps=%d/%u) "
              "dig=(list1=%d list2=%d pruned=%d stall=%d) "
              "createGold=(casts=%d manaSpent=%d) "
              "hand=(inHand=%u maxHold=%ut forced=%d) "
              "base=(L=%d/%d Tr=%d Pi=%d Lib=%d W=%d P=%d To=%d d=%d t=%d br=%d)",
              tick, (unsigned) cp->cplayer->f0_tagId, macroPhaseName(tactics.macroPhase), bottleneck,
              stats.combatCount, maxPortalCap,
              stats.avgLevelTenths / 10.0, stats.maxLevel, avgLvGapTenths / 10.0,
              tactics.arenaNoviceRotations, tactics.rosterCullCount,
              tactics.totalArmyLosses, s.killsTotal, s.convertedTotal,
              s.manaPct, s.netManaPerSec, maxManaCap, manaCapGap, s.dungeonArea,
              stats.impCount, (unsigned) cp->maximumImps,
              s.activeDigTasks, s.activeGoldTasks, tactics.staleDigTasksCleared, (int) s.impTasksStalled,
              tactics.createGoldCastCount, tactics.createGoldManaSpent,
              (unsigned) cp->cplayer->thingsInHand_count, (unsigned) tactics.handMaxHoldTicks,
              tactics.handForcedReleases,
              inv.lair.used, inv.lair.capacity, inv.training.rooms, inv.combatPit.rooms,
              inv.library.rooms, inv.workshop.rooms, inv.prison.rooms, inv.torture.rooms,
              stats.doorCount, stats.trapCount, tactics.wideBreachCount);
    }

    bool isFastScoutCreature(const dk2::CCreature *c) {
        if (!c || !c->creatureData) return false;
        // v28.0 Phase E (E5): Scout ONLY with disposable Firefly(12) (or spare Imps), NEVER risking
        // valuable Dark Elves(6/36), Rogues(24/40), or unique Elites(32/33)!
        return c->typeId == 12u;
    }

    bool isSolidOrBlockedTile(dk2::CWorld *world, int x, int y) {
        if (!world || !world->v_testCoordsInBounds_509090((uint32_t) x, (uint32_t) y)) return true;
        dk2::MyMapElement *me = world->v_getMapElem(x, y);
        if (!me) return true;
        dk2::MyTerrainDataObj *td = world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
        return !isTerrainWalkableFloor(td);
    }

    void refreshChokepoints(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!cp || !cp->world || !cp->cplayer) return;
        int curArea = (int) cp->cplayer->dungeonArea;
        bool areaGrew = (std::abs(curArea - tactics.lastChokeRefreshArea) >= 40);
        if (tactics.lastChokepointScanTick != 0 && tick >= tactics.lastChokepointScanTick) {
            uint32_t age = tick - tactics.lastChokepointScanTick;
            if (!areaGrew && age < 300u && !tactics.chokepoints.empty()) {
                return;
            }
            if (areaGrew && age < 120u && !tactics.chokepoints.empty()) {
                return;
            }
        }
        tactics.lastChokepointScanTick = tick;
        tactics.lastChokeRefreshArea = curArea;
        tactics.chokepoints.clear();
        tactics.wideBreachCount = 0;

        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart) return;

        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if (w <= 4 || h <= 4) return;
        if (tactics.exploredGrid.size() != (size_t) (w * h)) {
            int tmpW = 0, tmpH = 0;
            (void) getFairVisibilityGrid(cp, tactics, 3, 5, tmpW, tmpH);
        }

        uint16_t myTag = cp->cplayer->f0_tagId;
        dk2::CRoom *critRooms[16] = {};
        int critRoomCount = 0;
        {
            uint16_t rt = cp->cplayer->roomList;
            for (int guard = 0; guard < 256 && isValidRoomTag(rt) && critRoomCount < 16; ++guard) {
                dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rt];
                if (!rm) break;
                if (!rm->destroyed && !rm->beingDeleted && rm->playerId == myTag
                    && (rm->typeId == kRoomTreasury || rm->typeId == kRoomLibrary || rm->typeId == CRoom_typeId_DungeonHeart)) {
                    critRooms[critRoomCount++] = rm;
                }
                if (rm->playerRoomListNodeY == rt) break;
                rt = rm->playerRoomListNodeY;
            }
        }
        int scanR = patch::smart_ai::smartOperationalPlanner()
                    ? computeScaledBaseScanRadius(cp->world, cp->cplayer)
                    : 24;
        int maxDistCap = std::max(22, scanR - 2);
        int minX = std::max(2, (int) heart->x - scanR);
        int maxX = std::min(w - 3, (int) heart->x + scanR);
        int minY = std::max(2, (int) heart->y - scanR);
        int maxY = std::min(h - 3, (int) heart->y + scanR);

        for (int y = minY; y <= maxY; ++y) {
            for (int x = minX; x <= maxX; ++x) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                if (!me || (me->_playerIdFFF & 0x0FFF) != myTag) continue;
                if ((me->_roomIdFFF & 0x0FFFu) != 0) continue;
                if (isSolidOrBlockedTile(cp->world, x, y)) continue;

                int dist = std::max(std::abs(x - (int) heart->x), std::abs(y - (int) heart->y));
                if (dist < 4 || dist > maxDistCap) continue;

                bool wallW = isSolidOrBlockedTile(cp->world, x - 1, y);
                bool wallE = isSolidOrBlockedTile(cp->world, x + 1, y);
                bool wallN = isSolidOrBlockedTile(cp->world, x, y - 1);
                bool wallS = isSolidOrBlockedTile(cp->world, x, y + 1);
                bool openW = !wallW;
                bool openE = !wallE;
                bool openN = !wallN;
                bool openS = !wallS;

                int score = 0;
                int8_t axisX = 0;
                int8_t axisY = 0;
                uint8_t width = 1;
                // 1-tile corridor N-S or E-W
                if (wallW && wallE && openN && openS) {
                    score = 100 + dist * 2;
                    axisY = 1;
                } else if (wallN && wallS && openW && openE) {
                    score = 100 + dist * 2;
                    axisX = 1;
                } else if (wallW && openE && isSolidOrBlockedTile(cp->world, x + 2, y) && openN && openS) {
                    // 2-tile corridor along Y
                    score = 60 + dist * 2;
                    axisY = 1;
                    width = 2;
                } else if (wallN && openS && isSolidOrBlockedTile(cp->world, x, y + 2) && openW && openE) {
                    // 2-tile corridor along X
                    score = 60 + dist * 2;
                    axisX = 1;
                    width = 2;
                } else if (patch::smart_ai::smartBreachDetection()) {
                    // v13.6: Detect wider 3-tile corridors and open perimeter breaches
                    // where own claimed floor meets unowned/neutral/enemy walkable floor.
                    if (wallW && openE && !isSolidOrBlockedTile(cp->world, x + 2, y)
                        && isSolidOrBlockedTile(cp->world, x + 3, y) && openN && openS) {
                        score = 52 + dist * 2;
                        axisY = 1;
                        width = 3;
                    } else if (wallN && openS && !isSolidOrBlockedTile(cp->world, x, y + 2)
                               && isSolidOrBlockedTile(cp->world, x, y + 3) && openW && openE) {
                        score = 52 + dist * 2;
                        axisX = 1;
                        width = 3;
                    } else if (tick >= 1800u || curArea >= 120 || tactics.situation.observedEnemyContacts > 0) {
                        static const int kBDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                        bool touchesForeignOpen = false;
                        int bxDir = 0, byDir = 0;
                        for (int bd = 0; bd < 4; ++bd) {
                            int nx = x + kBDirs[bd][0];
                            int ny = y + kBDirs[bd][1];
                            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) nx, (uint32_t) ny)) continue;
                            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                            if (!nme) continue;
                            uint16_t nOwner = (uint16_t) (nme->_playerIdFFF & 0x0FFFu);
                            if (nOwner == myTag) continue;
                            dk2::MyTerrainDataObj *ntd = cp->world->v_f70_508DD0_getTerrainDataObj(nme->arr6DA4A8_idx);
                            if (isTerrainWalkableFloor(ntd)) {
                                touchesForeignOpen = true;
                                bxDir = kBDirs[bd][0];
                                byDir = kBDirs[bd][1];
                                break;
                            }
                        }
                        if (touchesForeignOpen) {
                            score = 72 + dist * 2;
                            axisX = (int8_t) (bxDir != 0 ? 1 : 0);
                            axisY = (int8_t) (byDir != 0 ? 1 : 0);
                            width = 4;
                            ++tactics.wideBreachCount;
                        }
                    }
                }
                if (score <= 0) continue;

                int fwd = 0;
                int bwd = 0;
                for (int step = 1; step <= 4; ++step) {
                    if (!isSolidOrBlockedTile(cp->world, x + axisX * step, y + axisY * step)) ++fwd;
                    else break;
                }
                for (int step = 1; step <= 4; ++step) {
                    if (!isSolidOrBlockedTile(cp->world, x - axisX * step, y - axisY * step)) ++bwd;
                    else break;
                }
                // v27.0 Live-Spectator Fix: Strictly reject:
                //  (a) dead-end alcoves & closed internal room pockets (Portal/Hatchery/Lair/Library),
                //  (b) internal base loop corridors where Side A still reaches Side B around the room (<=28 steps),
                //  (c) back-of-base corridors strictly behind Dungeon Heart away from map center with 0 foreign contact!
                if (width < 4) {
                    if (fwd == 0 || bwd == 0) continue;
                    if ((x <= 4 || x >= w - 5 || y <= 4 || y >= h - 5) && (fwd <= 1 || bwd <= 1)) continue;
                    int sxA = x + axisX, syA = y + axisY;
                    int sxB = x - axisX, syB = y - axisY;
                    auto checkSide = [&](int sx, int sy, int otherX, int otherY, bool &outTouchesForeign, bool &outLoopsToOther) -> bool {
                        outTouchesForeign = false;
                        outLoopsToOther = false;
                        bool touchesOwnHeart = false;
                        if (isSolidOrBlockedTile(cp->world, sx, sy)) return false;
                        int qx[64], qy[64];
                        uint8_t seenLoc[15 * 15] = {};
                        int qh = 0, qt = 0;
                        qx[qt] = sx; qy[qt] = sy; ++qt;
                        if (std::abs(sx - x) <= 7 && std::abs(sy - y) <= 7) {
                            seenLoc[(sy - y + 7) * 15 + (sx - x + 7)] = 1u;
                        }
                        static const int kSD[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                        while (qh < qt && qt < 56) {
                            int cx = qx[qh], cy = qy[qh]; ++qh;
                            if (cx == otherX && cy == otherY) {
                                outLoopsToOther = true;
                                return false;  // Internal base loop — door blocks NOTHING!
                            }
                            if (std::max(std::abs(cx - (int) heart->x), std::abs(cy - (int) heart->y)) <= 3) {
                                touchesOwnHeart = true;
                            }
                            dk2::MyMapElement *cme = cp->world->v_getMapElem(cx, cy);
                            if (cme && (cme->_playerIdFFF & 0x0FFFu) != myTag) {
                                outTouchesForeign = true;
                            }
                            for (int d = 0; d < 4 && qt < 56; ++d) {
                                int nx = cx + kSD[d][0], ny = cy + kSD[d][1];
                                if (nx == x && ny == y) continue;  // Do not cross back through the door tile
                                if (nx < 2 || ny < 2 || nx >= w - 2 || ny >= h - 2) continue;
                                // v29.0 Stage 0 (#34): Stay strictly within fair explored tiles in checkSide!
                                if (!isTileExplored(tactics, nx, ny)) {
                                    continue;
                                }
                                if (isSolidOrBlockedTile(cp->world, nx, ny)) continue;
                                int ldx = nx - x + 7, ldy = ny - y + 7;
                                bool seen = false;
                                if (ldx >= 0 && ldx < 15 && ldy >= 0 && ldy < 15) {
                                    if (seenLoc[ldy * 15 + ldx]) seen = true;
                                    else seenLoc[ldy * 15 + ldx] = 1u;
                                } else {
                                    for (int k = 0; k < qt; ++k) {
                                        if (qx[k] == nx && qy[k] == ny) { seen = true; break; }
                                    }
                                }
                                if (!seen) { qx[qt] = nx; qy[qt] = ny; ++qt; }
                            }
                        }
                        // Audit Fix (4.5): Compact early/mid bases (<48 tiles behind the main entrance) contain our own
                        // Dungeon Heart — NEVER reject our own main entrance doorway!
                        return outTouchesForeign || touchesOwnHeart || (qt >= 36);
                    };
                    bool fA = false, loopA = false, fB = false, loopB = false;
                    bool okA = checkSide(sxA, syA, sxB, syB, fA, loopA);
                    if (!okA || loopA) continue;
                    bool okB = checkSide(sxB, syB, sxA, syA, fB, loopB);
                    if (!okB || loopB) continue;
                    // Reject back-of-base doorways strictly behind Dungeon Heart (away from map center) unless touching foreign floor!
                    int64_t dotCenter = (int64_t) (x - (int) heart->x) * (w / 2 - (int) heart->x)
                                        + (int64_t) (y - (int) heart->y) * (h / 2 - (int) heart->y);
                    if (dotCenter < -16 && !fA && !fB) continue;
                }
                uint8_t corridorRun = (uint8_t) std::min(255, 1 + fwd + bwd);

                bool facingEnemy = false;
                if (patch::smart_ai::smartProactiveStrategy() || patch::smart_ai::smartTopologyFortify()) {
                    for (int ei = 0; ei < 16; ++ei) {
                        const PlayerTactics::EnemyContactMemory &mem = tactics.enemyMemory[ei];
                        if (!mem.seen || (!mem.lastContactX && !mem.lastContactY)) continue;
                        int cx = mem.lastContactX ? (int) mem.lastContactX : (int) mem.discoveredRoomX;
                        int cy = mem.lastContactY ? (int) mem.lastContactY : (int) mem.discoveredRoomY;
                        int64_t dot = (int64_t) (x - (int) heart->x) * (cx - (int) heart->x)
                                      + (int64_t) (y - (int) heart->y) * (cy - (int) heart->y);
                        if (dot > 0) {
                            facingEnemy = true;
                            score += 60;
                            break;
                        }
                    }
                }

                bool nearCritRoom = (dist <= 8);
                if (!nearCritRoom) {
                    for (int ci = 0; ci < critRoomCount; ++ci) {
                        const dk2::CRoom *rm = critRooms[ci];
                        if (std::max(std::abs(x - (int) rm->centrePos.x),
                                     std::abs(y - (int) rm->centrePos.y)) <= 6) {
                            nearCritRoom = true;
                            break;
                        }
                    }
                }

                uint8_t role = 0;  // FlankPath
                // v27.0 Wave 1: Outer non-frontline corridors (dist >= 10, !facingEnemy, !nearCritRoom) keep
                // role = 0 (FlankPath) even when width == 1, fixing 2/1,167 FlankPath starvation!
                if (facingEnemy && dist <= 14) {
                    role = 1;  // MainHeartApproach
                    score += 120;
                } else if (nearCritRoom && width < 4) {
                    role = 2;  // CriticalRoomGuard
                    score += 90;
                } else if (dist >= 10 && !facingEnemy && !nearCritRoom) {
                    role = 0;  // FlankPath
                    score += 45;
                } else if (width == 1 && corridorRun >= 3) {
                    role = 3;  // NarrowBottleneck
                    score += 60;
                }

                bool merged = false;
                for (PlayerTactics::ChokepointTile &existing : tactics.chokepoints) {
                    if (std::max(std::abs(x - (int) existing.x), std::abs(y - (int) existing.y)) <= 2) {
                        if (score > existing.score) {
                            existing.x = (uint16_t) x;
                            existing.y = (uint16_t) y;
                            existing.axisX = axisX;
                            existing.axisY = axisY;
                            existing.score = score;
                            existing.role = role;
                            existing.width = width;
                            existing.corridorRun = corridorRun;
                        }
                        merged = true;
                        break;
                    }
                }
                if (!merged && tactics.chokepoints.size() < 48u) {
                    tactics.chokepoints.push_back({(uint16_t) x, (uint16_t) y, axisX, axisY,
                                                   score, role, width, corridorRun});
                }
            }
        }

        std::sort(tactics.chokepoints.begin(), tactics.chokepoints.end(),
                  [](const PlayerTactics::ChokepointTile &a, const PlayerTactics::ChokepointTile &b) {
                      return a.score > b.score;
                  });
    }

    // v15.0 Phase 2 (Safety Contract #4): Universal Direct 3x3 Room Placer.
    // Strictly called inside runFairRoomPlanningCall() when vanilla Task 1 (fun_4FC690) fails
    // on open/irregular dungeon layouts (e.g. GoldRush, GreatDivide). Never builds on chokepoints,
    // aborts cleanly if tile 0 fails so no 1x1 stub is ever left behind.
    bool tryBuildPlannedRoomDirectly(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                     int roomType, uint32_t tick) {
        if (!cp || !cp->cplayer || !cp->world) return false;
        if (roomType <= 0 || roomType >= 32) return false;
        if (roomType == CRoom_typeId_DungeonHeart || roomType == CRoom_typeId_Entrance
            || roomType == CRoom_typeId_WoodenBridge || roomType == CRoom_typeId__StoneBridge
            || roomType == CRoom_typeId_CombatPit
            || roomType == 25) {
            return false;
        }
        if (cp->cplayer->fun_4BAB20(roomType) != 3
            || patch::smart_ai::isRoomBuildDisabled(cp, roomType)) {
            return false;
        }
        // Never build a duplicate room via Direct Placer when one of this type already exists.
        dk2::CRoom *existingRoom = nullptr;
        if (cp->cplayer->findRoomOfType((char) roomType, &existingRoom) != 0 && existingRoom
            && !existingRoom->destroyed && !existingRoom->beingDeleted) {
            return false;
        }

        int slabCost = roomSlabCost(cp->world, roomType);
        if (slabCost <= 0) return false;
        if (cp->cplayer->money < slabCost * 9) return false;

        uint16_t myTag = cp->cplayer->f0_tagId;
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (mapW <= 8 || mapH <= 8) return false;

        int anchorX = 0;
        int anchorY = 0;
        if (roomType == CRoom_typeId_TortureRoom) {
            dk2::CRoom *prison = nullptr;
            if (cp->cplayer->findRoomOfType(CRoom_typeId_Prison, &prison) != 0 && prison
                && !prison->destroyed && !prison->beingDeleted) {
                anchorX = (int) prison->centrePos.x;
                anchorY = (int) prison->centrePos.y;
            }
        }
        if (anchorX == 0 && anchorY == 0) {
            dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
            if (!heart) return false;
            anchorX = (int) heart->x;
            anchorY = (int) heart->y;
        }

        HotPoint hotPoints[16];
        int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));
        RoomReservation dirResRects[16];
        int dirResCount = buildRoomReservationTable(cp, tactics, dirResRects);
        bool dirIgnoreExp = (roomType > 0 && roomType < 32 && tactics.roomBuildFailCount[roomType] >= 2u);

        auto isOnOrAdjacentChokepoint = [&](int tx, int ty) -> bool {
            for (const PlayerTactics::ChokepointTile &ct : tactics.chokepoints) {
                if (std::abs((int) ct.x - tx) <= 1 && std::abs((int) ct.y - ty) <= 1) {
                    return true;
                }
            }
            return false;
        };

        int pAndRDirect = (int) myTag | (roomType << 16);
        auto isEmptyOwnFloor = [&](int tx, int ty) -> bool {
            if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) return false;
            if (isTileReservedForRoomFootprint(dirResRects, dirResCount, tx, ty, 0u, dirIgnoreExp)) return false;
            dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
            if (!me) return false;
            if ((me->_playerIdFFF & 0x0FFFu) != myTag) return false;
            if ((me->_roomIdFFF & 0x0FFFu) != 0) return false;
            dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
            if (!isTerrainWalkableFloor(td)) return false;
            if (me->sub_454110()) return false;
            if (isOnOrAdjacentChokepoint(tx, ty)) return false;
            // v29.0 A14-12: Validate with engine room validator BEFORE stamping slab 1 (eliminates 8/9 stubs!)
            if (!cp->world->v_sub_509280(tx, ty, pAndRDirect, roomType)) return false;
            return true;
        };

        int bestCx = -1;
        int bestCy = -1;
        int bestScore = INT32_MIN;
        static const int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

        const int scanR = 22;
        int yMin = std::max(3, anchorY - scanR);
        int yMax = std::min(mapH - 4, anchorY + scanR);
        int xMin = std::max(3, anchorX - scanR);
        int xMax = std::min(mapW - 4, anchorX + scanR);

        for (int cy = yMin; cy <= yMax; ++cy) {
            for (int cx = xMin; cx <= xMax; ++cx) {
                int dist = std::max(std::abs(cx - anchorX), std::abs(cy - anchorY));
                if (dist < 4) continue;
                if (hotCount > 0 && isTileNearAnyHotPoint((uint16_t) cx, (uint16_t) cy, hotPoints, hotCount, 5)) {
                    continue;
                }
                // v30.0 Wave E4b-5 (S8-02): Enforce rear-room safety for non-forward rooms (exempts Treasury/GuardPost/Bridges internally!)
                if (!isTileSafeForRearRoomBuild(cp, tactics, cx, cy, tick, roomType, hotPoints, hotCount)) {
                    continue;
                }

                bool ok3x3 = true;
                for (int dy = -1; dy <= 1 && ok3x3; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (!isEmptyOwnFloor(cx + dx, cy + dy)) {
                            ok3x3 = false;
                            break;
                        }
                    }
                }
                if (!ok3x3) continue;

                // Score: prefer close to heart/anchor and tucked against walls or existing rooms
                // rather than blocking central main corridors.
                int wallOrRoomAdj = 0;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx != -1 && dx != 1 && dy != -1 && dy != 1) continue;
                        for (int d = 0; d < 4; ++d) {
                            int nx = cx + dx + kDirs[d][0];
                            int ny = cy + dy + kDirs[d][1];
                            if (nx >= cx - 1 && nx <= cx + 1 && ny >= cy - 1 && ny <= cy + 1) continue;
                            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                            if (!nme) continue;
                            if ((nme->_roomIdFFF & 0x0FFFu) != 0) {
                                wallOrRoomAdj += 2;
                            } else {
                                dk2::MyTerrainDataObj *ntd = cp->world->v_f70_508DD0_getTerrainDataObj(nme->arr6DA4A8_idx);
                                if (!isTerrainWalkableFloor(ntd)) {
                                    wallOrRoomAdj += 3;
                                }
                            }
                        }
                    }
                }

                int score = 300 - dist * 10 + wallOrRoomAdj * 4;
                if (score > bestScore) {
                    bestScore = score;
                    bestCx = cx;
                    bestCy = cy;
                }
            }
        }

        if (bestCx < 0 || bestCy < 0) return false;
        if (slabCost > 0 && cp->cplayer->money < slabCost * 9) return false;

        int built = 0;
        int goldBefore = cp->cplayer->money;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                int tx = bestCx + dx;
                int ty = bestCy + dy;
                if (cp->cplayer->money < slabCost) break;
                int res = cp->cplayer->fun_4C5B40((uint32_t) tx, (uint32_t) ty, roomType, 0, 0);
                if (!res) {
                    if (built == 0) {
                        // First slab failed: abort cleanly without leaving a 1x1 stub.
                        return false;
                    }
                    continue;
                }
                ++built;
            }
        }
        if (built <= 0) return false;

        invalidateTickCaches(cp);
        aiLog("[smart_ai] direct-room-placer: player=%d tick=%u built room=%d(%s) slabs=%d/9 at (%d,%d) gold=%d->%d",
              (int) myTag, tick, roomType, friendlyRoomName(roomType),
              built, bestCx, bestCy, goldBefore, cp->cplayer->money);
        return true;
    }

    bool tryCarveRoomPocketNearBase(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                     int roomType, uint32_t tick) {
        if (!cp || !cp->cplayer || !cp->world) return false;
        // v29.0 A14-10: Never carve a duplicate pocket when parallel-room-build is already carving this room type,
        // or when a repairable Temple (>= 4 slabs) already exists!
        if (tactics.parallelRoomType == (uint8_t) roomType && tactics.parallelRoomSide >= 3u) {
            return false;
        }
        if (roomType == CRoom_typeId_Temple) {
            bool hasRepairableTemple = false;
            forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *tr) {
                if (tr && !tr->destroyed && !tr->beingDeleted && tr->typeId == CRoom_typeId_Temple && tr->size >= 4u) {
                    hasRepairableTemple = true;
                }
            });
            if (hasRepairableTemple) return false;
        }
        if (tactics.lastRoomPocketCarveTick != 0u && tick >= tactics.lastRoomPocketCarveTick
            && (tick - tactics.lastRoomPocketCarveTick) < 180u) {
            return false;
        }
        if (!cp->cplayer->taskStack || cp->cplayer->taskStack->numberOfFreeTasks <= 24) {
            return false;
        }

        uint16_t myTag = cp->cplayer->f0_tagId;
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (mapW <= 8 || mapH <= 8) return false;

        int anchorX = 0;
        int anchorY = 0;
        if (roomType == CRoom_typeId_TortureRoom) {
            dk2::CRoom *prison = nullptr;
            if (cp->cplayer->findRoomOfType(CRoom_typeId_Prison, &prison) != 0 && prison
                && !prison->destroyed && !prison->beingDeleted) {
                anchorX = (int) prison->centrePos.x;
                anchorY = (int) prison->centrePos.y;
            }
        }
        if (anchorX == 0 && anchorY == 0) {
            dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
            if (!heart) return false;
            anchorX = (int) heart->x;
            anchorY = (int) heart->y;
        }

        HotPoint hotPoints[16];
        int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));
        RoomReservation carveResRects[16];
        int carveResCount = buildRoomReservationTable(cp, tactics, carveResRects);
        bool carveIgnoreExp = (roomType > 0 && roomType < 32 && tactics.roomBuildFailCount[roomType] >= 2u);

        int bestCx = -1;
        int bestCy = -1;
        int bestScore = INT32_MIN;
        static const int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

        for (int cy = std::max(3, anchorY - 14); cy <= std::min(mapH - 4, anchorY + 14); ++cy) {
            for (int cx = std::max(3, anchorX - 14); cx <= std::min(mapW - 4, anchorX + 14); ++cx) {
                int dist = std::max(std::abs(cx - anchorX), std::abs(cy - anchorY));
                if (dist < 4) continue;
                if (doesRectOverlapReservation(carveResRects, carveResCount, cx - 1, cy - 1, 3, 3, 0u, carveIgnoreExp)) {
                    continue;
                }
                if (hotCount > 0 && isTileNearAnyHotPoint((uint16_t) cx, (uint16_t) cy, hotPoints, hotCount, 5)) {
                    continue;
                }

                bool validPocket = true;
                int digNeeded = 0;
                for (int dy = -1; dy <= 1 && validPocket; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        int tx = cx + dx;
                        int ty = cy + dy;
                        dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                        if (!me || (me->_roomIdFFF & 0x0FFFu) != 0) {
                            validPocket = false;
                            break;
                        }
                        bool canCarveTile = isTileDiggableForPlayer(
                                cp->world, myTag, tx, ty, mapW, mapH,
                                !isProtectedChokeWall(&tactics, tx, ty));
                        if (canCarveTile) {
                            ++digNeeded;
                        } else {
                            dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                            bool passableEmptyOwned = isTerrainWalkableFloor(td)
                                                      && ((me->_playerIdFFF & 0x0FFFu) == myTag);
                            if (!passableEmptyOwned) {
                                validPocket = false;
                                break;
                            }
                        }
                    }
                }
                if (!validPocket || digNeeded < 1 || digNeeded > 9) continue;

                // Ensure at least one orthogonal edge touches owned passable territory so imps can dig immediately.
                bool touchesOwnedFloor = false;
                for (int dy = -1; dy <= 1 && !touchesOwnedFloor; ++dy) {
                    for (int dx = -1; dx <= 1 && !touchesOwnedFloor; ++dx) {
                        for (int d = 0; d < 4; ++d) {
                            int nx = cx + dx + kDirs[d][0];
                            int ny = cy + dy + kDirs[d][1];
                            if (nx >= cx - 1 && nx <= cx + 1 && ny >= cy - 1 && ny <= cy + 1) continue;
                            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) nx, (uint32_t) ny)) continue;
                            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                            if (!nme || (nme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                            dk2::MyTerrainDataObj *ntd = cp->world->v_f70_508DD0_getTerrainDataObj(nme->arr6DA4A8_idx);
                            if (isTerrainWalkableFloor(ntd)) {
                                touchesOwnedFloor = true;
                                break;
                            }
                        }
                    }
                }
                if (!touchesOwnedFloor) continue;

                int score = 1000 - dist * 25 - digNeeded * 15;
                if (score > bestScore) {
                    bestScore = score;
                    bestCx = cx;
                    bestCy = cy;
                }
            }
        }

        if (bestCx < 0) return false;

        int dug = 0;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                if (cp->cplayer->taskStack->numberOfFreeTasks <= 16) break;
                int tx = bestCx + dx;
                int ty = bestCy + dy;
                if (!isTileDiggableForPlayer(cp->world, myTag, tx, ty, mapW, mapH,
                                             !isProtectedChokeWall(&tactics, tx, ty))
                    || hasTileDigTask(cp->cplayer, tx, ty)) {
                    continue;
                }
                uint32_t packed = ((uint32_t) (uint16_t) ty << 16) | (uint16_t) tx;
                dk2::GameAction act{};
                act.data1 = packed;
                act.data2 = packed;
                act.data3 = 0;
                act.actionKind = 40;
                act.playerTagId = myTag;
                if (cp->world->callActionHandler(&act) != 0) ++dug;
            }
        }
        if (dug > 0) {
            tactics.lastRoomPocketCarveTick = tick;
            // v29.0 A14-9: Reserve fresh 3x3 pocket for Library / CombatPit / Temple (450t TTL) so treasury/lair
            // upgrades never encroach into it and create broken 5..7-slab crooked Libraries!
            if (roomType == CRoom_typeId_Library || roomType == CRoom_typeId_CombatPit
                || roomType == CRoom_typeId_Temple) {
                tactics.pocketReserve = {
                    (uint16_t) (bestCx - 1), (uint16_t) (bestCy - 1),
                    3u, 3u, (uint8_t) roomType, tick + 450u
                };
            }
            aiLog("[smart_ai] room-pocket-carve: player=%d tick=%u room=%d(%s) center=(%d,%d) dug=%d",
                  (int) myTag, tick, roomType, friendlyRoomName(roomType), bestCx, bestCy, dug);
            return true;
        }
        return false;
    }

    void runStaticMapBriefing(dk2::MyComputerPlayer *cp, PlayerTactics &tactics) {
        if (tactics.mapBriefingDone || !cp || !cp->world || !cp->cplayer) return;
        if (!patch::smart_ai::smartScouting() && !patch::smart_ai::smartChokepointDefense()
            && !patch::smart_ai::smartMacroStrategy()
            && !patch::smart_ai::fairVisionGold() && !patch::smart_ai::fairVisionRooms()) {
            return;
        }
        uint32_t tick = cp->world->getGameTick();
        // v28.0 Phase C (C1): Never run map briefing in 3D/2D main menu diorama, and wait until tick >= 2
        // + Dungeon Heart exists so Sandbox P1->AI handover NEVER fires an empty duplicate tick-1 briefing!
        if (dk2::MyResources_instance.gameCfg.useFe3d || dk2::MyResources_instance.gameCfg.useFe2d_unk1) return;
        if (tick < 2u) return;
        if (!cp->cplayer->getDungeonHeartPosition() && tick < 20u) return;

        tactics.briefingPois.clear();
        tactics.briefingEnemyStarts.clear();
        tactics.briefingFlankRoutes.clear();
        tactics.briefingDijkstraStage = 0u;
        tactics.briefingDijkstraPen.clear();
        tactics.briefingMainPathLen = 0;
        tactics.activeBriefingFlankIdx = 0u;
        tactics.lastBriefingFlankDigTick = 0u;
        tactics.briefingFlankDigCount = 0u;
        tactics.briefingDebriefScanDone = false;

        refreshChokepoints(cp, tactics, tick);
        if (!patch::smart_ai::fairStaticMapBriefing()) {
            tactics.mapBriefingDone = true;
            tactics.briefingDijkstraStage = 3u;
            aiLog("[smart_ai] map-briefing: player=%d tick=%u mode=strict-fog chokes=%d (static POIs disabled)",
                  (int) cp->cplayer->f0_tagId, tick, (int) tactics.chokepoints.size());
            return;
        }

        int portals = 0;
        int neutralRooms = 0;
        int manaVaults = 0;
        int goldHints = 0;

        auto addPoi = [&](int x, int y, uint8_t kind, int dedupR) {
            for (const PlayerTactics::StaticPoi &p : tactics.briefingPois) {
                if (p.kind == kind && std::max(std::abs(x - (int) p.x), std::abs(y - (int) p.y)) <= dedupR) {
                    return false;
                }
            }
            if (tactics.briefingPois.size() >= 64u) return false;
            PlayerTactics::StaticPoi poi;
            poi.x = (uint16_t) x;
            poi.y = (uint16_t) y;
            poi.kind = kind;
            tactics.briefingPois.push_back(poi);
            return true;
        };

        // 1. Static neutral rooms/portals + enemy starting Dungeon Heart positions from map preview.
        dk2::CRoom *rooms = cp->world->rooms.CRoom_arr_p;
        int limit = (int) patch::override_max_room_count::getLimit() * 7;
        uint16_t myTag = cp->cplayer->f0_tagId;
        uint16_t neutralId = dk2::g_neutralPlayerId;
        uint16_t goodId = dk2::g_goodPlayerId;
        if (rooms) {
            for (int i = 0; i < limit; ++i) {
                const dk2::CRoom *r = &rooms[i];
                if (r->f0_tagId == 0 || r->typeId == 0 || r->destroyed || r->beingDeleted) continue;
                if (r->playerId == neutralId) {
                    bool isPortal = (r->typeId == CRoom_typeId_Entrance || r->typeId == 25u);
                    if (addPoi((int) r->centrePos.x, (int) r->centrePos.y, isPortal ? 1u : 2u, 3)) {
                        if (isPortal) ++portals;
                        else ++neutralRooms;
                    }
                } else if (r->playerId == goodId) {
                    // v28.0 Phase D (D6): Store Hero pockets as dedicated poi.kind == 5 (read ONLY by PreDigSafety
                    // Sight of Evil, NEVER dug blindly by smartScouting!).
                    addPoi((int) r->centrePos.x, (int) r->centrePos.y, 5u, 4);
                } else if (r->typeId == CRoom_typeId_DungeonHeart
                           && r->playerId != myTag) {
                    // v29.0 Stage 2 (#4): Skip inactive/dead Keeper slots (status != 0) in map-briefing!
                    dk2::CPlayer *ownerPl = (dk2::CPlayer *) getSceneObjectSafe(r->playerId);
                    if (!ownerPl || ownerPl->status != 0) continue;
                    bool dup = false;
                    for (const auto &es : tactics.briefingEnemyStarts) {
                        if (es.playerTag == r->playerId) { dup = true; break; }
                    }
                    if (!dup && tactics.briefingEnemyStarts.size() < 8u) {
                        PlayerTactics::BriefingEnemyStart es;
                        es.playerTag = r->playerId;
                        es.heartX = r->centrePos.x;
                        es.heartY = r->centrePos.y;
                        tactics.briefingEnemyStarts.push_back(es);
                    }
                }
            }
        }

        // 2. Static Mana Vaults and gold-seam regions — v29.0 A16-57: collect all veins/hints FIRST,
        // sort by distance to ownHeart (Gems first, then closest!) so lower-map 4P players (P5/P6)
        // NEVER lose their own nearby gold veins to top-of-map enemy veins hitting the 64/160 cap!
        tactics.briefingGoldVeins.clear();
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        dk2::Pos2us *ownHeart = cp->cplayer->getDungeonHeartPosition();
        int ohx = ownHeart ? (int) ownHeart->x : (w / 2);
        int ohy = ownHeart ? (int) ownHeart->y : (h / 2);
        struct RawGoldCand {
            uint16_t x = 0;
            uint16_t y = 0;
            bool isGem = false;
            int distHeart = 0;
        };
        std::vector<RawGoldCand> rawGoldHints;
        std::vector<RawGoldCand> rawVeins;
        rawGoldHints.reserve(128u);
        rawVeins.reserve(256u);
        for (int y = 1; y < h - 1; ++y) {
            for (int x = 1; x < w - 1; ++x) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                if (!me) continue;
                if (me->arr6DA4A8_idx == kTerrainNeutralManaVault) {
                    if (addPoi(x, y, 3u, 4)) ++manaVaults;
                } else {
                    bool isGem = (me->arr6DA4A8_idx == kTerrainGems);
                    dk2::MyTerrainDataObj *td = cp->world->v_sub_509450(x, y);
                    if (isGem || (td && td->f185 > 0)) {
                        int dH = std::abs(x - ohx) + std::abs(y - ohy);
                        bool sealedBorderEdge = (x <= 1 || y <= 1 || x >= w - 2 || y >= h - 2);
                        if (!sealedBorderEdge) {
                            rawGoldHints.push_back({(uint16_t) x, (uint16_t) y, isGem, dH});
                        }
                        if (isGem || ((x & 1) == 0 && (y & 1) == 0)) {
                            rawVeins.push_back({(uint16_t) x, (uint16_t) y, isGem, dH});
                        }
                    }
                }
            }
        }
        auto sortByHeartThenGem = [](const RawGoldCand &a, const RawGoldCand &b) {
            if (a.isGem != b.isGem) return a.isGem > b.isGem;
            if (a.distHeart != b.distHeart) return a.distHeart < b.distHeart;
            return (a.y != b.y) ? (a.y < b.y) : (a.x < b.x);
        };
        std::sort(rawGoldHints.begin(), rawGoldHints.end(), sortByHeartThenGem);
        for (const RawGoldCand &gc : rawGoldHints) {
            if (addPoi((int) gc.x, (int) gc.y, 4u, 8)) ++goldHints;
        }
        std::sort(rawVeins.begin(), rawVeins.end(), sortByHeartThenGem);
        for (const RawGoldCand &rv : rawVeins) {
            if (tactics.briefingGoldVeins.size() >= 160u) break;
            PlayerTactics::BriefingGoldVein gv;
            gv.x = rv.x;
            gv.y = rv.y;
            gv.isGem = rv.isGem;
            gv.initGold = rv.isGem ? 0 : 12000;
            tactics.briefingGoldVeins.push_back(gv);
        }

        // If map rooms/tiles aren't populated yet on tick 2, retry next tick without double-logging!
        if (portals == 0 && goldHints == 0 && tactics.briefingEnemyStarts.empty() && tick < 20u) {
            return;
        }
        tactics.mapBriefingDone = true;

        int nearEnemyD = 0;
        if (ownHeart && !tactics.briefingEnemyStarts.empty()) {
            std::sort(tactics.briefingEnemyStarts.begin(), tactics.briefingEnemyStarts.end(),
                      [&](const PlayerTactics::BriefingEnemyStart &a, const PlayerTactics::BriefingEnemyStart &b) {
                          int da = std::abs((int) a.heartX - (int) ownHeart->x) + std::abs((int) a.heartY - (int) ownHeart->y);
                          int db = std::abs((int) b.heartX - (int) ownHeart->x) + std::abs((int) b.heartY - (int) ownHeart->y);
                          return (da != db) ? (da < db) : (a.playerTag < b.playerTag);
                      });
            nearEnemyD = std::max(std::abs((int) tactics.briefingEnemyStarts[0].heartX - ohx),
                                  std::abs((int) tactics.briefingEnemyStarts[0].heartY - ohy));
            for (auto &gv : tactics.briefingGoldVeins) {
                int dMy = std::abs((int) gv.x - ohx) + std::abs((int) gv.y - ohy);
                int dEn = INT32_MAX;
                for (const auto &es : tactics.briefingEnemyStarts) {
                    int de = std::abs((int) gv.x - (int) es.heartX) + std::abs((int) gv.y - (int) es.heartY);
                    if (de < dEn) dEn = de;
                }
                gv.ownHalf = (dMy * 10 <= dEn * 8);
            }
            for (auto &poi : tactics.briefingPois) {
                int dMy = std::abs((int) poi.x - ohx) + std::abs((int) poi.y - ohy);
                int dEn = INT32_MAX;
                for (const auto &es : tactics.briefingEnemyStarts) {
                    int de = std::abs((int) poi.x - (int) es.heartX) + std::abs((int) poi.y - (int) es.heartY);
                    if (de < dEn) dEn = de;
                }
                poi.ownHalf = (dMy * 10 <= dEn * 9);
            }
        } else {
            for (auto &gv : tactics.briefingGoldVeins) gv.ownHalf = true;
            for (auto &poi : tactics.briefingPois) poi.ownHalf = true;
            tactics.briefingDijkstraStage = 3u;
        }
        int heroPockets = 0, ownGemsCnt = 0, nearPortalD = 999;
        for (const auto &poi : tactics.briefingPois) {
            if (poi.kind == PlayerTactics::StaticPoi::kHeroPocket) ++heroPockets;
            else if (poi.kind == PlayerTactics::StaticPoi::kPortal) {
                int dp = std::max(std::abs((int) poi.x - ohx), std::abs((int) poi.y - ohy));
                if (dp < nearPortalD) nearPortalD = dp;
            }
        }
        if (nearPortalD == 999) nearPortalD = 0;
        for (const auto &gv : tactics.briefingGoldVeins) {
            if (gv.isGem && gv.ownHalf) ++ownGemsCnt;
        }

        // v29.0 A16-59: Enriched briefing telemetry (preserves all existing fields for audit_run.py!)
        aiLog("[smart_ai] map-briefing: player=%d tick=%u portals=%d neutralRooms=%d manaVaults=%d goldHints=%d "
              "chokes=%d enemyStarts=%d heroPockets=%d ownGems=%d nearPortalD=%d nearEnemyD=%d",
              (int) cp->cplayer->f0_tagId, tick, portals, neutralRooms, manaVaults, goldHints,
              (int) tactics.chokepoints.size(), (int) tactics.briefingEnemyStarts.size(),
              heroPockets, ownGemsCnt, nearPortalD, nearEnemyD);
    }

    // v28.0 Phase C (C1): Staggered 3-pass static terrain Dijkstra across ticks t=2..15
    // (strictly 1 pass per tick per AI, staggered by player slot -> ZERO tick-1 freeze on 4P 128x128,
    //  100% deterministic (dist, y*w+x) tie-break!).
    void tickBriefingFlankPlanner(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!tactics.mapBriefingDone || !cp || !cp->world || !cp->cplayer) return;
        // v29.0 A16-58: On 3P/4P maps, when primary flank target (briefingEnemyStarts[0]) is eliminated,
        // automatically pop the dead Keeper and recompute briefingFlankRoutes for the next live opponent!
        if (tactics.briefingDijkstraStage >= 3u) {
            if (patch::smart_ai::fairStaticMapBriefing() && tactics.briefingEnemyStarts.size() > 1u
                && (tick % 300u) == 0u) {
                auto *curEn = (dk2::CPlayer *) getSceneObjectSafe(tactics.briefingEnemyStarts[0].playerTag);
                if (!curEn || curEn->status != 0) {
                    tactics.briefingEnemyStarts.erase(tactics.briefingEnemyStarts.begin());
                    while (!tactics.briefingEnemyStarts.empty()) {
                        auto *nxtEn = (dk2::CPlayer *) getSceneObjectSafe(tactics.briefingEnemyStarts[0].playerTag);
                        if (nxtEn && nxtEn->status == 0) break;
                        tactics.briefingEnemyStarts.erase(tactics.briefingEnemyStarts.begin());
                    }
                    if (!tactics.briefingEnemyStarts.empty()) {
                        tactics.briefingFlankRoutes.clear();
                        tactics.briefingDijkstraPen.clear();
                        tactics.briefingMainPathLen = 0;
                        tactics.briefingDijkstraStage = 0u;
                    }
                }
            }
            if (tactics.briefingDijkstraStage >= 3u) return;
        }
        if (!patch::smart_ai::fairStaticMapBriefing()) {
            tactics.briefingDijkstraStage = 3u;
            return;
        }
        if (tactics.briefingEnemyStarts.empty()) {
            tactics.briefingDijkstraStage = 3u;
            return;
        }
        uint16_t myTag = cp->cplayer->f0_tagId;
        uint32_t slotOffset = (myTag >= 3u && myTag <= 6u) ? (uint32_t) (myTag - 3u) : 0u;
        uint32_t targetTick = 2u + slotOffset * 3u + (uint32_t) tactics.briefingDijkstraStage;
        if (tick < targetTick) return;

        dk2::Pos2us *ownHeart = cp->cplayer->getDungeonHeartPosition();
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if (!ownHeart || w <= 12 || h <= 12 || w > 160 || h > 160) {
            tactics.briefingDijkstraStage = 3u;
            tactics.briefingDijkstraPen.clear();
            tactics.briefingDijkstraPen.shrink_to_fit();
            return;
        }

        const int total = w * h;
        if ((int) tactics.briefingDijkstraPen.size() != total) {
            tactics.briefingDijkstraPen.assign((size_t) total, 0);
        }

        std::vector<uint8_t> baseCost((size_t) total, 255u);
        for (int y = 1; y < h - 1; ++y) {
            for (int x = 1; x < w - 1; ++x) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                if (!me) continue;
                uint8_t idx = (uint8_t) me->arr6DA4A8_idx;
                // v29.0 A16-56: Treat Water (14) & Lava (22) as bridgeable crossings instead of solid rock (255)!
                // Fixes flankRoutes=0 (mainLen=0) on all 7 liquid maps (Islands/Pressure/Clover/U Turn/Frosty's Lair/Siege)!
                if (idx == kTerrainImpenetrableRock || idx == kTerrainGems || idx == 30u) {
                    continue;
                }
                uint8_t c = 2u;
                if (idx == 2u) c = 3u;
                else if (idx == kTerrainGold) c = 5u;
                else if (idx == kTerrainReinforcedWall) c = 8u;
                else if (idx == kTerrainWater) c = 14u;
                else if (idx == kTerrainLava) c = 22u;
                baseCost[(size_t) (y * w + x)] = c;
            }
        }

        auto runStaticDijkstra = [&](int sx, int sy, int gx, int gy, const std::vector<int> &extraPen,
                                     std::vector<std::pair<uint16_t, uint16_t>> &outPath) -> bool {
            outPath.clear();
            if (sx <= 0 || sy <= 0 || gx <= 0 || gy <= 0 || sx >= w - 1 || sy >= h - 1 || gx >= w - 1 || gy >= h - 1) {
                return false;
            }
            const int INF = 1000000000;
            std::vector<int> dist((size_t) total, INF);
            std::vector<int> parent((size_t) total, -1);
            using QItem = std::pair<int, int>;  // (dist, y*w+x) -> strictly deterministic (y,x) tie-break!
            std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> pq;
            int sIdx = sy * w + sx;
            int gIdx = gy * w + gx;
            dist[(size_t) sIdx] = 0;
            pq.push({0, sIdx});
            static const int kDx[4] = {1, -1, 0, 0};
            static const int kDy[4] = {0, 0, 1, -1};
            while (!pq.empty()) {
                auto [d, u] = pq.top();
                pq.pop();
                if (d != dist[(size_t) u]) continue;
                if (u == gIdx) break;
                int ux = u % w;
                int uy = u / w;
                for (int dir = 0; dir < 4; ++dir) {
                    int vx = ux + kDx[dir];
                    int vy = uy + kDy[dir];
                    if (vx <= 0 || vy <= 0 || vx >= w - 1 || vy >= h - 1) continue;
                    int v = vy * w + vx;
                    uint8_t bc = baseCost[(size_t) v];
                    if (bc == 255u && v != gIdx) continue;
                    int step = (bc == 255u ? 2 : (int) bc) + extraPen[(size_t) v];
                    int nd = d + step;
                    if (nd < dist[(size_t) v]) {
                        dist[(size_t) v] = nd;
                        parent[(size_t) v] = u;
                        pq.push({nd, v});
                    }
                }
            }
            if (parent[(size_t) gIdx] < 0) return false;
            for (int cur = gIdx; cur >= 0; cur = parent[(size_t) cur]) {
                outPath.push_back({(uint16_t) (cur % w), (uint16_t) (cur / w)});
                if (cur == sIdx) break;
            }
            std::reverse(outPath.begin(), outPath.end());
            return outPath.size() >= 12u;
        };

        auto paintCorridorPenalty = [&](const std::vector<std::pair<uint16_t, uint16_t>> &path,
                                        std::vector<int> &pen, int radius, int val) {
            int n = (int) path.size();
            int i0 = std::min(n, 9);
            int i1 = std::max(i0, n - 9);
            for (int i = i0; i < i1; ++i) {
                int px = (int) path[(size_t) i].first;
                int py = (int) path[(size_t) i].second;
                for (int dy = -radius; dy <= radius; ++dy) {
                    int ny = py + dy;
                    if (ny <= 0 || ny >= h - 1) continue;
                    for (int dx = -radius; dx <= radius; ++dx) {
                        int nx = px + dx;
                        if (nx <= 0 || nx >= w - 1) continue;
                        pen[(size_t) (ny * w + nx)] += val;
                    }
                }
            }
        };

        const auto &primaryTarget = tactics.briefingEnemyStarts[0];
        if (tactics.briefingDijkstraStage == 0u) {
            std::vector<std::pair<uint16_t, uint16_t>> mainPath;
            if (runStaticDijkstra((int) ownHeart->x, (int) ownHeart->y,
                                  (int) primaryTarget.heartX, (int) primaryTarget.heartY,
                                  tactics.briefingDijkstraPen, mainPath)) {
                tactics.briefingMainPathLen = (int) mainPath.size();
                paintCorridorPenalty(mainPath, tactics.briefingDijkstraPen, 5, 450);
                tactics.briefingDijkstraStage = 1u;
            } else {
                tactics.briefingDijkstraStage = 3u;
            }
        } else {
            // Stage 1 or 2: discover independent alternate rock-bypass flank corridor
            std::vector<std::pair<uint16_t, uint16_t>> altPath;
            bool accepted = false;
            if (runStaticDijkstra((int) ownHeart->x, (int) ownHeart->y,
                                  (int) primaryTarget.heartX, (int) primaryTarget.heartY,
                                  tactics.briefingDijkstraPen, altPath)
                && (int) altPath.size() <= tactics.briefingMainPathLen * 2 + 24) {
                int midStart = (int) altPath.size() / 4;
                int midEnd = ((int) altPath.size() * 3) / 4;
                int overlap = 0;
                int midCnt = std::max(1, midEnd - midStart);
                for (int i = midStart; i < midEnd; ++i) {
                    if (tactics.briefingDijkstraPen[(size_t) ((int) altPath[(size_t) i].second * w
                                                              + (int) altPath[(size_t) i].first)] > 0) {
                        ++overlap;
                    }
                }
                if (overlap * 100 / midCnt <= 28) {
                    PlayerTactics::BriefingFlankRoute route;
                    route.targetPlayerTag = primaryTarget.playerTag;
                    route.tiles = std::move(altPath);
                    route.progressIdx = 0u;
                    route.blockedStrikes = 0u;
                    paintCorridorPenalty(route.tiles, tactics.briefingDijkstraPen, 5, 450);
                    tactics.briefingFlankRoutes.push_back(std::move(route));
                    accepted = true;
                }
            }
            tactics.briefingDijkstraStage = accepted ? (uint8_t) (tactics.briefingDijkstraStage + 1u) : 3u;
        }

        if (tactics.briefingDijkstraStage >= 3u) {
            tactics.briefingDijkstraPen.clear();
            tactics.briefingDijkstraPen.shrink_to_fit();
            if (!tactics.briefingFlankRoutes.empty()) {
                // v28.0 Phase D2 (D2.4): Pure match-invariant map geometry + myTag (no per-player mainPathLen!)
                // so 2P/3P/4P Keepers strictly alternate flanks 0, 1, 0, 1 deterministically!
                uint32_t mix = (uint32_t) (w * 7 + h * 13) + (uint32_t) myTag;
                tactics.activeBriefingFlankIdx = (uint8_t) (mix % (uint32_t) tactics.briefingFlankRoutes.size());
            }
            aiLog("[smart_ai] map-briefing-flanks: player=%d tick=%u flankRoutes=%d(mainLen=%d activeIdx=%u targetP=%d)",
                  (int) myTag, tick, (int) tactics.briefingFlankRoutes.size(),
                  tactics.briefingMainPathLen, (unsigned) tactics.activeBriefingFlankIdx,
                  (int) primaryTarget.playerTag);
        }
    }

    void updateMacroStrategy(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                             const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv) {
        if (!patch::smart_ai::smartMacroStrategy() || !cp || !cp->cplayer || !cp->world) return;
        if (!g_aiState.macroStrategyInitLogged) {
            g_aiState.macroStrategyInitLogged = true;
            aiLog("[smart_ai] smart-macro-strategy enabled: bufferMult=%d%% protectWindow=%d ticks",
                  patch::smart_ai::paydayBufferMultiplierPercent(),
                  patch::smart_ai::paydayProtectWindowTicks());
        }

        PlayerEconomyStats localStats;
        const PlayerEconomyStats &stats = cachedStats
                                          ? *cachedStats
                                          : (localStats = computePlayerEconomyStats(cp->world, cp->cplayer));
        RoomInventory localInv;
        if (!cachedInv) collectRoomInventory(cp, localInv);
        const RoomInventory &inv = cachedInv ? *cachedInv : localInv;

        int window = patch::smart_ai::paydayProtectWindowTicks();
        int mult = patch::smart_ai::paydayBufferMultiplierPercent();
        int buffer = 0;
        if (patch::smart_ai::smartPaydayRoomBudget()) {
            if (stats.ticksToPayday <= std::min(750, window)) {
                buffer = (stats.totalWage * mult) / 100;
            } else if (stats.ticksToPayday <= window) {
                buffer = (stats.totalWage * 65) / 100;
            } else {
                // Align with selectSmartNextRoom(): outside Payday window keep a 35% safety
                // floor instead of prematurely freezing Training/Workshop/room growth.
                buffer = (stats.totalWage * 35) / 100;
            }
        } else {
            buffer = (stats.ticksToPayday <= window)
                     ? (stats.totalWage * mult) / 100
                     : (stats.totalWage * 50) / 100;
        }

        tactics.totalArmyWage = stats.totalWage;
        tactics.ticksToPayday = stats.ticksToPayday;
        // v31.0 Wave E11-3: GoldenTycoon keeps an extra +25% spending-protection Payday cushion (without inflating
        // canonical paydayTight telemetry!) so it stops luxury spending well before Payday (curing PayT=60.3%/Unhap=49.1%).
        int protectedBuf = buffer;
        if (stats.totalWage > 0
            && (tactics.archetype == PlayerTactics::KeeperArchetype::GoldenTycoon
                || tactics.synergy.tycoonWeight >= 55)) {
            int tycoonFloor = (stats.ticksToPayday <= window)
                              ? (stats.totalWage * (mult + 20)) / 100
                              : (stats.totalWage * 60) / 100;
            protectedBuf = std::max(buffer, tycoonFloor);
        }
        tactics.paydayProtectedBuffer = protectedBuf;
        tactics.paydayTight = (stats.totalWage > 0 && cp->cplayer->money < buffer);
        tactics.unhappyCount = stats.unhappyCount;
        int lairDemand = std::max(inv.lair.used, stats.combatCount);
        int targetLairSlabs = (lairDemand >= 12) ? 25 : ((lairDemand >= 6) ? 16 : 9);
        tactics.needLairOrHatchery = (inv.lair.rooms == 0
                                      || (inv.lair.capacity > 0 && lairDemand + 1 >= inv.lair.capacity)
                                      || (patch::smart_ai::smartPaydayRoomBudget() && inv.lair.slabs < targetLairSlabs)
                                      || inv.hatchery.rooms == 0);

        if (patch::smart_ai::smartChokepointDefense() || patch::smart_ai::smartTopologyFortify()) {
            int curArea = (int) cp->cplayer->dungeonArea;
            bool areaGrew = (std::abs(curArea - tactics.lastChokeRefreshArea) >= 40);
            bool chokeDue = (tactics.lastChokepointScanTick == 0u || tick < tactics.lastChokepointScanTick)
                            || (tactics.chokepoints.empty() && curArea >= 70 && (tick - tactics.lastChokepointScanTick) >= 240u)
                            || (areaGrew && (tick - tactics.lastChokepointScanTick) >= 180u)
                            || ((tick - tactics.lastChokepointScanTick) >= 600u);
            if (chokeDue) {
                refreshChokepoints(cp, tactics, tick);
            }
        }

        bool underSiege = false;
        if (tactics.situation.valid && tactics.situation.tick == tick) {
            underSiege = tactics.situation.heartInDanger;
        } else {
            dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
            if (heart) {
                int visW = 0, visH = 0;
                const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);
                if (hasReachableHostileCombatNearHeart(cp, visGrid, visW, visH, heart, 8)) {
                    underSiege = true;
                }
            }
            if (patch::smart_ai::smartSiegeDefense() && tactics.siegeAlarmActive
                && std::strcmp(tactics.siegeAlarmReason, "heart-damaged") == 0) {
                underSiege = true;
            }
        }

        // v29.0 A16-114 & A16-116: Track own Heart HP milestones & end-summary on every strategic pulse (~15-30t)
        updateOwnHeartTelemetry(cp, tactics, stats, tick);

        PlayerTactics::MacroPhase prevPhase = tactics.macroPhase;
        PlayerTactics::MacroPhase nextPhase = classifyMacroPhase(
            tick, stats, inv, underSiege,
            tactics.situation.valid ? &tactics.situation : nullptr,
            cp->cplayer->statictics.numberOfThingsResearched,
            tactics.goldMinedWindow);
        tactics.macroPhase = nextPhase;

        if (tactics.paydayTight && cp->cplayer->taskStack && cp->cplayer->taskStack->numberInTaskList[2] == 0) {
            patch::smart_ai::callVanillaGoldDigIfAllowed(cp);
        }

        // v29.0 A16-117: Change-only macro phase logging with 180u anti-flap (periodic telemetry lives in AI_SNAPSHOT!)
        if (nextPhase != prevPhase
            && shouldLogThrottled(tactics.macroLogSet, tactics.lastMacroLogTick, tick, 180u)) {
            aiLog("[smart_ai] smart-macro-strategy: player=%d tick=%u phase=%s gold=%d mana=%d/%d netMana=%d "
                  "paydayIn=%d wage=%d buf=%d tight=%d imps=%d army=%d avgLv=%.1f maxLv=%d comp=%d/%d avgHp=%d%% "
                  "unhappy=%d losses=%d goldFlow=%d needLairHatch=%d "
                  "rooms=%d(T=%d L=%d H=%d Tr=%d Lib=%d W=%d P=%d To=%d Pi=%d Te=%d) d/t=%d/%d tempo=%s",
                  (int) cp->cplayer->f0_tagId, tick, macroPhaseName(nextPhase),
                  cp->cplayer->money, cp->cplayer->mana, cp->cplayer->maxMana, cp->cplayer->fun_4C1770(),
                  stats.ticksToPayday, stats.totalWage, buffer,
                  (int) tactics.paydayTight, stats.impCount, stats.combatCount,
                  stats.avgLevelTenths / 10.0, stats.maxLevel,
                  stats.meleeCount, stats.rangedCount, stats.avgHpPercent,
                  stats.unhappyCount, tactics.totalArmyLosses, tactics.goldNetPer300Ticks,
                  (int) tactics.needLairOrHatchery,
                  inv.totalRooms, inv.treasury.rooms, inv.lair.rooms, inv.hatchery.rooms,
                  inv.training.rooms, inv.library.rooms, inv.workshop.rooms,
                  inv.prison.rooms, inv.torture.rooms, inv.combatPit.rooms, inv.temple.rooms,
                  stats.doorCount, stats.trapCount, tempoStateName(tactics.tempoState));
        }
    }

    void updateProactiveState(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                              const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv) {
        if (!cp || !cp->cplayer || !cp->world) return;

        PlayerEconomyStats localStats;
        const PlayerEconomyStats &stats = cachedStats
                                          ? *cachedStats
                                          : (localStats = computePlayerEconomyStats(cp->world, cp->cplayer));
        RoomInventory localInv;
        if (!cachedInv) collectRoomInventory(cp, localInv);
        const RoomInventory &inv = cachedInv ? *cachedInv : localInv;
        checkAndLogRoomMilestones(false, cp->cplayer->f0_tagId, tick, inv, tactics.loggedRoomMilestonesMask);

        int curMoney = cp->cplayer->money;
        updateGoldFlowSample(curMoney, tick, tactics.goldFlowInit, tactics.goldFlowSampleMoney,
                             tactics.goldFlowSampleTick, tactics.goldNetPer300Ticks);

        if (tactics.pendingPortalDismissals > 0 && tick > tactics.pendingPortalDismissalUntilTick) {
            tactics.pendingPortalDismissals = 0;
        }
        if (tactics.prevCombatCount >= 0 && stats.combatCount < tactics.prevCombatCount) {
            int drop = tactics.prevCombatCount - stats.combatCount;
            if (tactics.pendingPortalDismissals > 0 && !hasRealCombatImpl(cp)) {
                int excused = std::min(drop, tactics.pendingPortalDismissals);
                tactics.pendingPortalDismissals -= excused;
                drop -= excused;
            }
            if (drop > 0) {
                tactics.totalArmyLosses += drop;
            }
        }
        tactics.prevCombatCount = stats.combatCount;

        if (tactics.rollingArmyPeakTick == 0u || tick < tactics.rollingArmyPeakTick
            || (tick - tactics.rollingArmyPeakTick) >= 300u
            || stats.combatCount > tactics.rollingArmyPeak) {
            tactics.rollingArmyPeak = stats.combatCount;
            tactics.rollingArmyPeakTick = tick;
        }

        updateStaleTaskAudit(cp, tactics, tick);
        updatePostSkirmishState(cp, tactics, stats, tick);
        updateFairCombatAdaptation(cp, tactics, tick);

        if (!patch::smart_ai::smartProactiveStrategy()) return;

        if (!g_aiState.proactiveInitLogged) {
            g_aiState.proactiveInitLogged = true;
            aiLog("[smart_ai] smart-proactive-strategy enabled: manaReserve=%d minArmy=%d minAvgHp=%d%% chokeGarrison=%d recoveryTicks=%d",
                  patch::smart_ai::proactiveSkirmishManaReserve(),
                  patch::smart_ai::proactivePowerWindowMinArmy(),
                  patch::smart_ai::proactivePowerWindowMinAvgHp(),
                  patch::smart_ai::proactiveChokeGarrisonMax(),
                  patch::smart_ai::proactiveRecoveryTicks());
        }

        int lookaheadWindow = patch::smart_ai::paydayProtectWindowTicks() + 600;
        int requiredPayday = (stats.totalWage * patch::smart_ai::paydayBufferMultiplierPercent()) / 100;
        int projTicks = std::min(stats.ticksToPayday, lookaheadWindow);
        int projectedGold = curMoney + (tactics.goldNetPer300Ticks * projTicks) / 300;
        bool manaArbReleaseCashTight = patch::smart_ai::smartManaArbitrage()
                                       && requiredPayday > 0
                                       && curMoney >= (requiredPayday * 75) / 100
                                       && tactics.goldNetPer300Ticks > 0
                                       && stats.ticksToPayday > 600;
        if (stats.totalWage > 0 && !manaArbReleaseCashTight
            && (tactics.paydayTight || (stats.ticksToPayday <= lookaheadWindow && projectedGold < requiredPayday))) {
            tactics.proactiveCashTight = true;
            tactics.proactiveGoldBuffer = std::max(tactics.paydayProtectedBuffer, requiredPayday);
            tactics.paydayProtectedBuffer = std::max(tactics.paydayProtectedBuffer, tactics.proactiveGoldBuffer);
            if ((cp->flagsFFFF & 2) != 0 && cp->cplayer->taskStack && cp->cplayer->taskStack->numberInTaskList[2] == 0) {
                patch::smart_ai::callVanillaGoldDigIfAllowed(cp);
            }
        } else {
            tactics.proactiveCashTight = false;
            tactics.proactiveGoldBuffer = tactics.paydayProtectedBuffer;
        }

        int lossTrigger = std::max(3, tactics.rollingArmyPeak / 4);
        // v26.0 Wave 4H-C (#4): Don't trigger 600t proactive recovery when army is strong & healthy
        // (avgHp >= 75%, >= 12 fighters, >= 80% healthy) — stops killing winning counterattacks!
        bool strongHealthyArmy = (stats.avgHpPercent >= 75 && stats.combatCount >= 12
                                  && stats.healthyCount * 100 >= stats.combatCount * 80);
        if (stats.combatCount > 0 && !strongHealthyArmy
            && ((tactics.rollingArmyPeak >= 4 && (tactics.rollingArmyPeak - stats.combatCount) >= lossTrigger)
                || stats.avgHpPercent < 60)) {
            tactics.recoveryUntilTick = tick + (uint32_t) patch::smart_ai::proactiveRecoveryTicks();
            tactics.rollingArmyPeak = stats.combatCount;
            tactics.rollingArmyPeakTick = tick;
        }

        bool inRecovery = (tactics.recoveryUntilTick != 0u && tick < tactics.recoveryUntilTick
                           && (tactics.recoveryUntilTick - tick) < 100000u);
        bool hasHealSpell = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3);
        bool hasManaSupport = (cp->cplayer->mana >= patch::smart_ai::proactiveSkirmishManaReserve());
        int minArmy = patch::smart_ai::proactivePowerWindowMinArmy();
        if (tactics.gambitInitialized && tactics.activeGambit == PlayerTactics::GambitKind::EarlyTempoSpike
            && minArmy > 4) {
            --minArmy;  // EarlyTempoSpike gambit: slightly sharper midgame timing wave
        }
        bool compBalanced = (stats.meleeCount >= 2 && stats.rangedCount >= 1)
                            || stats.combatCount >= (minArmy + 3)
                            || stats.avgLevelTenths >= 30;
        bool armyReady = (stats.combatCount >= minArmy)
                         && (stats.healthyCount * 100 >= std::max(1, stats.combatCount) * 75)
                         && (stats.avgHpPercent >= patch::smart_ai::proactivePowerWindowMinAvgHp())
                         && compBalanced;
        bool ecoReady = !tactics.paydayTight && !tactics.proactiveCashTight && (!hasHealSpell || hasManaSupport);

        PlayerTactics::TempoState prevTempo = tactics.tempoState;
        PlayerTactics::TempoState nextTempo = PlayerTactics::TempoState::Building;
        // v26.0 Wave 4H-B (#2 / #68): Do NOT flip a healthy army (>=75% HP & >=75% healthy) into
        // TempoState::Recovering solely because MacroPhase == UnderSiege — EmergencyDefense already handles
        // defense, while forcing Recovering killed 79.3% of counterattack-after-defense windows!
        bool siegeNeedsRecovery = (tactics.macroPhase == PlayerTactics::MacroPhase::UnderSiege)
                                  && (stats.avgHpPercent < 75
                                      || stats.healthyCount * 100 < std::max(1, stats.combatCount) * 75);
        if (inRecovery || siegeNeedsRecovery) {
            nextTempo = PlayerTactics::TempoState::Recovering;
        } else if (armyReady && ecoReady) {
            nextTempo = PlayerTactics::TempoState::PowerWindow;
        }
        tactics.tempoState = nextTempo;

        // v29.0 A16-117: Change-only tempo logging with 180u anti-flap (periodic telemetry lives in AI_SNAPSHOT!)
        if (nextTempo != prevTempo
            && shouldLogThrottled(tactics.proactiveLogSet, tactics.lastProactiveLogTick, tick, 180u)) {
            aiLog("[smart_ai] smart-proactive: player=%d tick=%u tempo=%s army=%d(M=%d R=%d healthy=%d avgHp=%d%% avgLv=%.1f losses=%d) "
                  "goldFlow=%d/300t cashTight=%d manaSupport=%d",
                  (int) cp->cplayer->f0_tagId, tick, tempoStateName(nextTempo),
                  stats.combatCount, stats.meleeCount, stats.rangedCount,
                  stats.healthyCount, stats.avgHpPercent, stats.avgLevelTenths / 10.0,
                  tactics.totalArmyLosses, tactics.goldNetPer300Ticks,
                  (int) tactics.proactiveCashTight, (int) hasManaSupport);
        }
    }

    void tickGoldStallWatchdog(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!patch::smart_ai::enabled() || !patch::smart_ai::goldStallWatchdog()) return;
        if (!cp || !cp->cplayer || !cp->world || !cp->cplayer->taskStack) return;

        if (!g_aiState.goldStallInitLogged) {
            g_aiState.goldStallInitLogged = true;
            aiLog("[smart_ai] gold-stall-watchdog enabled: belowGold=%d stallTicks=%d libReserve=%d",
                  patch::smart_ai::goldStallBelowGold(), patch::smart_ai::goldStallTicks(),
                  patch::smart_ai::libraryReserveGold());
        }

        int curMoney = cp->cplayer->money;
        int curMined = std::max(0, cp->cplayer->statictics.goldMined);

        // v27.0 Live-Spectator Fix + Audit Fix (3.4/5): Imp-Scaled Proactive Nearby Visible Gold Mining!
        // Uses lastNearbyGoldMineTick (no fragile tick%60 dependency) and strictly validates/resets gemEconomyOnline
        // based on OWN claimed floor adjacency (never neutral floor across lava/water or lost seams!).
        int nearGoldImps = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
        int targetNearGoldTasks = std::clamp(nearGoldImps, 4, 12);
        uint32_t nearGoldStagger = ((uint32_t) cp->cplayer->f0_tagId * 15u) % 60u;
        bool nearGoldDue = (tactics.lastNearbyGoldMineTick == 0u || tick < tactics.lastNearbyGoldMineTick
                            || ((tick - tactics.lastNearbyGoldMineTick) >= 60u
                                && (((tick + nearGoldStagger) % 60u) < 15u
                                    || (tick - tactics.lastNearbyGoldMineTick) >= 75u)));
        if (nearGoldDue && !tactics.situation.heartInDanger
            && cp->cplayer->taskStack->numberOfFreeTasks > 24u) {
            // v28.0 Phase F2 (#13 & #11): Staggered O(100) SafeEconomyBudget + SmartGemCap (MP-safe GameAction 41)!
            updateSafeEconomyBudget(cp, tactics, tick);
            updateSmartGemCap(cp, tactics, tick);
            tactics.lastNearbyGoldMineTick = tick;
            RoomInventory goldInv;
            collectRoomInventory(cp, goldInv);
            int vaultGoldCap = goldInv.treasury.slabs * 3000 + 16000;
            int effGoldCap = std::min(vaultGoldCap - 2000, tactics.gemStopCap);
            bool needMoreGoldTasks = ((int) cp->cplayer->taskStack->numberInTaskList[2] < targetNearGoldTasks
                                      && curMoney < effGoldCap);
            // v28.0 Phase F8 (#33): Always run when gemEconomyOnline (even while gemMiningPaused!) so losing
            // the gem seam during pause properly resets gemEconomyOnline -> false!
            if (needMoreGoldTasks || tactics.gemEconomyOnline) {
                dk2::Pos2us *gHeart = cp->cplayer->getDungeonHeartPosition();
                int mw = cp->world->v_getCMapWidth_508FA0();
                int mh = cp->world->v_getCMapHeight_508FB0();
                if (gHeart && mw > 4 && mh > 4 && mw <= 512 && mh <= 512) {
                    int visW = 0, visH = 0;
                    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 2, 3, visW, visH);
                    uint16_t myTag = cp->cplayer->f0_tagId;
                    struct NearGold {
                        int x, y;
                        int stepX, stepY; // optional 1-tile earth bridge to gold
                        int distSq;
                    };
                    NearGold cands[32];
                    int candN = 0;
                    bool foundOwnAccessibleGem = false;
                    static const int kD4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                    // v28.0 Phase F7: Scan ALL fairly-visible/explored tiles on the map (once per 60t, O(1) fog skip)
                    // so gold veins reached by our tunnels at dist > 22 from Heart are mined IMMEDIATELY!
                    for (int gy = 1; gy < mh - 1; ++gy) {
                        for (int gx = 1; gx < mw - 1; ++gx) {
                            if (!isTileExplored(tactics, gx, gy) && !isGridCellVisible(visGrid, visW, visH, gx, gy)) continue;
                            dk2::MyMapElement *me = cp->world->v_getMapElem(gx, gy);
                            if (!me || (me->arr6DA4A8_idx != kTerrainGold && me->arr6DA4A8_idx != kTerrainGems)) continue;
                            if (me->arr6DA4A8_idx == kTerrainGems && tactics.gemMiningPaused) continue;
                            if (isTileOrWorkPosInFiringZone(tactics, gx, gy, tick)) continue;
                            int gDistHeart = std::max(std::abs(gx - (int) gHeart->x), std::abs(gy - (int) gHeart->y));
                            bool isRearSafeGemM = (me->arr6DA4A8_idx == kTerrainGems && gDistHeart <= 12
                                                   && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, gx, gy, 5) == 0);
                            if (isTileInDigDangerZone(tactics, gx, gy, tick, (gDistHeart > 20) ? 10 : 5)) {
                                // v29.0 A11-3 + A10-11: Protect safe rear Gems (cheb<=12 of Heart, 0 enemies r=5) from digDangerZone!
                                if (!isRearSafeGemM) continue;
                            }
                            // v29.0 A16-20: NEVER send Imps to distant contested gold (dHeart > 20) through an active
                            // frontline meatgrinder! Skip when rich (>= 20k gold) during combat OR when the corridor
                            // Heart -> Gold crosses digDangerZone / lastFightAnchor / visible enemies!
                            if (gDistHeart > 20 && !isRearSafeGemM) {
                                bool recentFightGold = hasRealCombatImpl(cp)
                                                       || (tactics.lastFightAnchorTick > 0u && tick >= tactics.lastFightAnchorTick
                                                           && (tick - tactics.lastFightAnchorTick) <= 600u);
                                if (recentFightGold && gDistHeart > 22 && curMoney >= 20000 && !tactics.paydayTight) {
                                    continue;
                                }
                                if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, gx, gy, 10) > 0) {
                                    continue;
                                }
                                bool corridorHot = false;
                                if (tactics.lastFightAnchorTick > 0u && tick >= tactics.lastFightAnchorTick
                                    && (tick - tactics.lastFightAnchorTick) <= 600u
                                    && tactics.lastFightAnchorX > 2u && tactics.lastFightAnchorY > 2u) {
                                    if (std::max(std::abs(gx - (int) tactics.lastFightAnchorX),
                                                 std::abs(gy - (int) tactics.lastFightAnchorY)) <= 10) {
                                        corridorHot = true;
                                    }
                                }
                                for (int sIdx = 1; sIdx <= 3 && !corridorHot; ++sIdx) {
                                    int mx = (int) gHeart->x + ((gx - (int) gHeart->x) * sIdx) / 4;
                                    int my = (int) gHeart->y + ((gy - (int) gHeart->y) * sIdx) / 4;
                                    if (isTileInDigDangerZone(tactics, mx, my, tick, 7)
                                        || countFairEnemyCombatNearTile(cp, visGrid, visW, visH, mx, my, 8) > 0) {
                                        corridorHot = true;
                                    } else if (tactics.lastFightAnchorTick > 0u && tick >= tactics.lastFightAnchorTick
                                               && (tick - tactics.lastFightAnchorTick) <= 600u
                                               && tactics.lastFightAnchorX > 2u && tactics.lastFightAnchorY > 2u
                                               && std::max(std::abs(mx - (int) tactics.lastFightAnchorX),
                                                           std::abs(my - (int) tactics.lastFightAnchorY)) <= 8) {
                                        corridorHot = true;
                                    }
                                }
                                if (corridorHot) continue;
                            }
                            // Check direct adjacency to OWN walkable floor (anywhere on map!), neutral walkable floor
                            // (within r<=22 of Heart), OR 1 diggable earth tile from OWN floor!
                            bool directOwnAdj = false;
                            bool directNeutralAdj = false;
                            int bridgeX = -1, bridgeY = -1;
                            int hdSq = (gx - (int) gHeart->x) * (gx - (int) gHeart->x)
                                       + (gy - (int) gHeart->y) * (gy - (int) gHeart->y);
                            for (int d = 0; d < 4; ++d) {
                                int nx = gx + kD4[d][0], ny = gy + kD4[d][1];
                                if (nx < 1 || ny < 1 || nx >= mw - 1 || ny >= mh - 1) continue;
                                dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                                if (!nme) continue;
                                dk2::MyTerrainDataObj *ntd = cp->world->v_f70_508DD0_getTerrainDataObj(nme->arr6DA4A8_idx);
                                if (isTerrainWalkableFloor(ntd)) {
                                    uint16_t nOwn = (uint16_t) (nme->_playerIdFFF & 0x0FFFu);
                                    if (nOwn == myTag) { directOwnAdj = true; break; }
                                    if (nOwn == 0u && hdSq <= 22 * 22) directNeutralAdj = true;
                                }
                                if (bridgeX < 0 && nme->arr6DA4A8_idx == 2 /*Earth*/
                                    && isTileDiggableForPlayer(cp->world, myTag, nx, ny, mw, mh, false)) {
                                    for (int d2 = 0; d2 < 4; ++d2) {
                                        int fx = nx + kD4[d2][0], fy = ny + kD4[d2][1];
                                        if (fx < 1 || fy < 1 || fx >= mw - 1 || fy >= mh - 1) continue;
                                        dk2::MyMapElement *fme = cp->world->v_getMapElem(fx, fy);
                                        if (!fme || (fme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                                        dk2::MyTerrainDataObj *ftd = cp->world->v_f70_508DD0_getTerrainDataObj(fme->arr6DA4A8_idx);
                                        if (isTerrainWalkableFloor(ftd)) {
                                            bridgeX = nx;
                                            bridgeY = ny;
                                            break;
                                        }
                                    }
                                }
                            }
                            if (me->arr6DA4A8_idx == kTerrainGems && (directOwnAdj || bridgeX >= 0)) {
                                foundOwnAccessibleGem = true;
                                tactics.gemSeamX = (int16_t) gx;
                                tactics.gemSeamY = (int16_t) gy;
                            }
                            if (!needMoreGoldTasks) continue;
                            if (hasTileDigTask(cp->cplayer, gx, gy)) continue;
                            bool directAdj = directOwnAdj || directNeutralAdj;
                            if (!directAdj && bridgeX < 0) continue;
                            // v29.0 A12-5: Check live enemy combat near ONLY the 1..8 accessible adjacent veins (0 TPS hit!),
                            // while preserving A10-11 rear Gems (cheb<=12, enemies(r=5)==0)!
                            bool isRearSafeGemN = (me->arr6DA4A8_idx == kTerrainGems
                                                   && std::max(std::abs(gx - (int) gHeart->x), std::abs(gy - (int) gHeart->y)) <= 12
                                                   && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, gx, gy, 5) == 0);
                            if (!isRearSafeGemN && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, gx, gy, 7) > 0) {
                                continue;
                            }
                            int dSq = (gx - (int) gHeart->x) * (gx - (int) gHeart->x)
                                      + (gy - (int) gHeart->y) * (gy - (int) gHeart->y)
                                      + (directAdj ? 0 : 100);
                            if (candN < 32) {
                                cands[candN++] = {gx, gy, directAdj ? -1 : bridgeX, directAdj ? -1 : bridgeY, dSq};
                            } else {
                                // v28.0 Phase F8 (#23): Top-32 closest replacement so northern veins never evict
                                // nearby gold of southern Keepers before sorting!
                                int worstI = 0;
                                for (int ci = 1; ci < 32; ++ci) {
                                    if (cands[ci].distSq > cands[worstI].distSq) worstI = ci;
                                }
                                if (dSq < cands[worstI].distSq) {
                                    cands[worstI] = {gx, gy, directAdj ? -1 : bridgeX, directAdj ? -1 : bridgeY, dSq};
                                }
                            }
                        }
                    }
                    // Audit Fix (2.3): If gemEconomyOnline was enabled by tickForwardTreasury on a distant gem seam
                    // (r > 22), verify our remembered (gemSeamX, gemSeamY) still has own floor adjacency before turning OFF!
                    if (!foundOwnAccessibleGem && tactics.gemEconomyOnline
                        && tactics.gemSeamX > 1 && tactics.gemSeamY > 1
                        && tactics.gemSeamX < mw - 1 && tactics.gemSeamY < mh - 1) {
                        dk2::MyMapElement *gmeS = cp->world->v_getMapElem((int) tactics.gemSeamX, (int) tactics.gemSeamY);
                        if (gmeS && gmeS->arr6DA4A8_idx == kTerrainGems) {
                            for (int dy = -1; dy <= 1 && !foundOwnAccessibleGem; ++dy) {
                                for (int dx = -1; dx <= 1; ++dx) {
                                    if (dx == 0 && dy == 0) continue;
                                    dk2::MyMapElement *nmeS = cp->world->v_getMapElem((int) tactics.gemSeamX + dx, (int) tactics.gemSeamY + dy);
                                    if (nmeS && (nmeS->_playerIdFFF & 0x0FFFu) == myTag) {
                                        dk2::MyTerrainDataObj *tdS = cp->world->v_f70_508DD0_getTerrainDataObj(nmeS->arr6DA4A8_idx);
                                        if (isTerrainWalkableFloor(tdS)) {
                                            foundOwnAccessibleGem = true;
                                            break;
                                        }
                                    }
                                }
                            }
                        }
                    }
                    if (foundOwnAccessibleGem && !tactics.gemEconomyOnline) {
                        tactics.gemEconomyOnline = true;
                        aiLog("[smart_ai] gem-boom: player=%d tick=%u detected OWN accessible Gem seam (%d,%d) -> Gem-Boom mode ON",
                              (int) myTag, tick, (int) tactics.gemSeamX, (int) tactics.gemSeamY);
                    } else if (!foundOwnAccessibleGem && tactics.gemEconomyOnline) {
                        tactics.gemEconomyOnline = false;
                        tactics.gemSeamX = 0;
                        tactics.gemSeamY = 0;
                        aiLog("[smart_ai] gem-boom: player=%d tick=%u lost own accessible Gem seam -> Gem-Boom mode OFF",
                              (int) myTag, tick);
                    }
                    if (candN > 0) {
                        std::sort(cands, cands + candN,
                                  [](const NearGold &a, const NearGold &b) { return a.distSq < b.distSq; });
                        int taggedGold = 0;
                        int wantTags = std::max(1, targetNearGoldTasks - (int) cp->cplayer->taskStack->numberInTaskList[2]);
                        for (int ci = 0; ci < candN && taggedGold < wantTags; ++ci) {
                            if (cp->cplayer->taskStack->numberOfFreeTasks <= 20u) break;
                            if (cands[ci].stepX >= 0 && !hasTileDigTask(cp->cplayer, cands[ci].stepX, cands[ci].stepY)) {
                                uint32_t bp = ((uint32_t) (uint16_t) cands[ci].stepY << 16) | (uint16_t) cands[ci].stepX;
                                dk2::GameAction ba{};
                                ba.data1 = bp; ba.data2 = bp; ba.actionKind = 40; ba.playerTagId = myTag;
                                cp->world->callActionHandler(&ba);
                            }
                            uint32_t gp = ((uint32_t) (uint16_t) cands[ci].y << 16) | (uint16_t) cands[ci].x;
                            dk2::GameAction ga{};
                            ga.data1 = gp; ga.data2 = gp; ga.actionKind = 40; ga.playerTagId = myTag;
                            if (cp->world->callActionHandler(&ga) != 0) {
                                ++taggedGold;
                            }
                        }
                        if (taggedGold > 0) {
                            aiLog("[smart_ai] nearby-gold-mine: player=%d tick=%u tagged %d visible gold tile(s) near Heart(%u,%u) first=(%d,%d) gold=%d/%d",
                                  (int) myTag, tick, taggedGold, (unsigned) gHeart->x, (unsigned) gHeart->y,
                                  cands[0].x, cands[0].y, curMoney, vaultGoldCap);
                        }
                    }
                }
            }
        }
        // v22.7/v22.8/v23.3: Close the 1,500g..6,800g opening gold-stall dead-zone (tick <= 4800),
        // track TRUE goldMined, NEVER trigger during first 30s (tick < 600) or at >=6,000g treasury,
        // and NEVER wipe live taskList[2] mining jobs unless imps are truly stalled!
        dk2::CRoom *libWatchChk = nullptr;
        dk2::CRoom *pitWatchChk = nullptr;
        bool needCoreTechGold = (tick <= 4800u && curMoney < 6800
                                 && ((cp->cplayer->findRoomOfType(CRoom_typeId_Library, &libWatchChk) == 0
                                      && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3)
                                     || (cp->cplayer->findRoomOfType(CRoom_typeId_CombatPit, &pitWatchChk) == 0
                                         && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3)));
        bool goldLow = (curMoney < patch::smart_ai::goldStallBelowGold())
                       || (tactics.paydayTight && curMoney < 6000)
                       || needCoreTechGold;
        if (!tactics.goldWatchInitialized || tick < tactics.goldWatchLastIncreaseTick) {
            tactics.goldWatchInitialized = true;
            tactics.goldWatchLastMoney = curMoney;
            tactics.goldWatchLastMined = curMined;
            tactics.goldWatchLastIncreaseTick = tick;
            return;
        }
        if (curMined > tactics.goldWatchLastMined || curMoney > tactics.goldWatchLastMoney || !goldLow) {
            if (curMined > tactics.goldWatchLastMined) {
                tactics.consecutiveGoldStalls = 0u;
            }
            tactics.goldWatchLastMoney = curMoney;
            tactics.goldWatchLastMined = curMined;
            tactics.goldWatchLastIncreaseTick = tick;
            return;
        }
        tactics.goldWatchLastMoney = curMoney;
        tactics.goldWatchLastMined = curMined;
        if (tick < 600u) return;

        int stallWindow = patch::smart_ai::goldStallTicks();
        bool softCoreTechOnly = needCoreTechGold && !tactics.paydayTight
                                && curMoney >= patch::smart_ai::goldStallBelowGold();
        if (softCoreTechOnly) stallWindow *= 2;
        int32_t stallAge = (int32_t) (tick - tactics.goldWatchLastIncreaseTick);
        if (stallAge < stallWindow) return;
        int backoffMult = (tactics.consecutiveGoldStalls >= 10u) ? 6
                          : ((tactics.consecutiveGoldStalls >= 6u) ? 3
                             : ((tactics.consecutiveGoldStalls >= 3u) ? 2 : 1));
        int recoveryCd = stallWindow * backoffMult;
        if (tactics.lastGoldStallRecoveryTick != 0 && tick >= tactics.lastGoldStallRecoveryTick
            && (int32_t) (tick - tactics.lastGoldStallRecoveryTick) < recoveryCd) {
            return;
        }

        uint16_t beforeTasks = cp->cplayer->taskStack->numberInTaskList[2];
        // v23.3 + v26.0 Wave 4H-B (#13): Never sabotage live opening gold-mining tasks while Imps are still
        // digging to the initial tagged vein (fixes G01 P3 2,700t opening gold=300 stall!).
        if (beforeTasks > 0
            && ((!tactics.impTasksStalled && stallAge < stallWindow * 2)
                || (tick < 1500u && cp->goldDeposits[0].x == 0 && cp->goldDeposits[0].y == 0))) {
            return;
        }
        int cleared = 0;
        if (beforeTasks > 0) {
            std::vector<uint32_t> packedCoords;
            packedCoords.reserve(std::min<size_t>(beforeTasks, 128u));
            dk2::MyTask task{};
            if (cp->cplayer->taskStack->getTaskByListHeadIdx(2u, (char *) &task)) {
                for (int guard = 0; guard < 500; ++guard) {
                    uint32_t packed = ((uint32_t) task.positionY << 16) | (uint32_t) task.positionX;
                    packedCoords.push_back(packed);
                    if (!cp->cplayer->taskStack->getTaskByIdx(task.id, &task)) break;
                }
            }
            for (uint32_t packed : packedCoords) {
                dk2::GameAction act{};
                act.data1 = packed;
                act.data2 = packed;
                act.data3 = 0;
                act.actionKind = 41;
                act.playerTagId = cp->cplayer->f0_tagId;
                if (cp->world->callActionHandler(&act) != 0) {
                    ++cleared;
                }
            }
        }

        cp->fun_501C10();
        tactics.goldProspectAttempted = false;
        if ((cp->flagsFFFF & 2) != 0) {
            patch::smart_ai::callVanillaGoldDigIfAllowed(cp);
        }
        uint16_t afterTasks = cp->cplayer->taskStack->numberInTaskList[2];
        int guidedTagged = 0;
        int guidedX = -1;
        int guidedY = -1;
        int guidedTargetX = -1;
        int guidedTargetY = -1;
        int guidedDistSq = INT32_MAX;
        bool prospectDispatched = false;

        if (afterTasks == 0) {
            // v26.0 Wave 4D (#32): Clear stale distant non-gold dig tasks (taskList[1], dist > 14 from Heart)
            // BEFORE routing to known gold deposits — fixes 4,700t eco-zero-mining when deep-prospect buried
            // Imps under 70 tiles of corner earth while a known gold vein sat right beside base!
            dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
            if (heart && cp->cplayer->taskStack->numberInTaskList[1] >= 8) {
                std::vector<uint32_t> farDigs;
                dk2::MyTask dTask{};
                if (cp->cplayer->taskStack->getTaskByListHeadIdx(1u, (char *) &dTask)) {
                    for (int guard = 0; guard < 256; ++guard) {
                        int ddx = (int) dTask.positionX - (int) heart->x;
                        int ddy = (int) dTask.positionY - (int) heart->y;
                        if (ddx * ddx + ddy * ddy > 14 * 14) {
                            farDigs.push_back(((uint32_t) dTask.positionY << 16) | (uint32_t) dTask.positionX);
                        }
                        if (!cp->cplayer->taskStack->getTaskByIdx(dTask.id, &dTask)) break;
                    }
                }
                for (uint32_t packed : farDigs) {
                    dk2::GameAction act{};
                    act.data1 = packed;
                    act.data2 = packed;
                    act.data3 = 0;
                    act.actionKind = 41;
                    act.playerTagId = cp->cplayer->f0_tagId;
                    if (cp->world->callActionHandler(&act) != 0) ++cleared;
                }
            }

            // Always check KNOWN safe gold deposits FIRST, and fall back to blind tryDispatchProspectDig()
            // ONLY when candCount == 0 (inverted broken priority order from L1636)!
            struct GoldSeamTarget {
                int x = 0;
                int y = 0;
                int score = INT32_MAX;
            };
            GoldSeamTarget cands[20];
            int candCount = 0;
            bool canBridge = playerCanBuildBridge(cp->cplayer);

            int wVis = 0;
            int hVis = 0;
            (void) getFairVisibilityGrid(cp, tactics, 3, 5, wVis, hVis);
            bool strictFogNoBriefing = patch::smart_ai::fairVisionGold() && !patch::smart_ai::fairStaticMapBriefing();
            auto pushGoldTarget = [&](int gx, int gy, int penalty) {
                if (gx <= 1 || gy <= 1) return;
                uint16_t packedTag = (uint16_t) ((gy << 8) | (gx & 0xFF));
                if (wasTagOnCooldown(tactics.goldStallBlockedCoords, 12, packedTag, tick, 1800u)) {
                    return;
                }
                if (strictFogNoBriefing && !isTileExplored(tactics, gx, gy)) {
                    return;
                }
                if (!patch::smart_ai::fairVisionGold() || isTileExplored(tactics, gx, gy)) {
                    if (!goldHintHasRemainingGold(cp->world, gx, gy, 3,
                                                  patch::smart_ai::fairVisionGold() ? &tactics : nullptr)) return;
                }
                for (int i = 0; i < candCount; ++i) {
                    if (std::max(std::abs(cands[i].x - gx), std::abs(cands[i].y - gy)) <= 3) return;
                }
                if (candCount >= 20) return;
                int dSq = heart ? ((gx - (int) heart->x) * (gx - (int) heart->x)
                                   + (gy - (int) heart->y) * (gy - (int) heart->y)) : 0;
                if (heart && !canBridge && hasExploredBarrier(cp->world, &tactics, (int) heart->x, (int) heart->y, gx, gy)) {
                    dSq += 4000;
                }
                cands[candCount++] = {gx, gy, dSq + penalty};
            };

            for (int di = 0; di < 4; ++di) {
                if (cp->goldDeposits[di].x || cp->goldDeposits[di].y) {
                    pushGoldTarget((int) cp->goldDeposits[di].x, (int) cp->goldDeposits[di].y, 0);
                }
            }
            if (patch::smart_ai::fairStaticMapBriefing()) {
                for (const PlayerTactics::StaticPoi &poi : tactics.briefingPois) {
                    if (poi.kind == 4u && !poi.scouted && !isPoiOnCooldown(poi, tick)) {
                        pushGoldTarget((int) poi.x, (int) poi.y, 100);
                    }
                }
            }

            std::sort(cands, cands + candCount,
                      [](const GoldSeamTarget &a, const GoldSeamTarget &b) { return a.score < b.score; });

            for (int ci = 0; ci < candCount && ci < 4; ++ci) {
                int sx = -1;
                int sy = -1;
                int fDistSq = INT32_MAX;
                int tagged = dispatchDigCorridorToward(cp, cands[ci].x, cands[ci].y, 8, sx, sy, fDistSq);
                if (tagged > 0) {
                    bool sameTarget = (cands[ci].x == (int) tactics.goldStallTargetX
                                       && cands[ci].y == (int) tactics.goldStallTargetY);
                    if (sameTarget && fDistSq >= tactics.goldStallBestDistSq) {
                        uint16_t packedTag = (uint16_t) ((cands[ci].y << 8) | (cands[ci].x & 0xFF));
                        recordTagCooldown(tactics.goldStallBlockedCoords, 12,
                                          tactics.goldStallBlockedNext, packedTag, tick, false);
                        continue;
                    }
                    int veinTagged = 0;
                    // v28.0 Phase F7 + F11 (#63): Once corridor touches gold deposit (fDistSq <= 4), tag up to 6
                    // explored gold tiles in ascending |dx|+|dy| order, requiring an orthogonal walkable or tagged neighbor!
                    if (fDistSq <= 4 && cp->cplayer->taskStack->numberOfFreeTasks > 20u) {
                        int mwG = cp->world->v_getCMapWidth_508FA0();
                        int mhG = cp->world->v_getCMapHeight_508FB0();
                        static const int kVG4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                        for (int manh = 0; manh <= 4 && veinTagged < 6; ++manh) {
                            for (int dy = -2; dy <= 2 && veinTagged < 6; ++dy) {
                                for (int dx = -2; dx <= 2 && veinTagged < 6; ++dx) {
                                    if (std::abs(dx) + std::abs(dy) != manh) continue;
                                    int vx = cands[ci].x + dx, vy = cands[ci].y + dy;
                                    if (vx < 1 || vy < 1 || vx >= mwG - 1 || vy >= mhG - 1) continue;
                                    if (!isTileExplored(tactics, vx, vy)) continue;
                                    dk2::MyMapElement *vme = cp->world->v_getMapElem(vx, vy);
                                    if (!vme || (vme->arr6DA4A8_idx != kTerrainGold
                                                 && (vme->arr6DA4A8_idx != kTerrainGems || tactics.gemMiningPaused))) continue;
                                    if (hasTileDigTask(cp->cplayer, vx, vy)) continue;
                                    bool hasOrthoConn = false;
                                    for (int d = 0; d < 4; ++d) {
                                        int ox = vx + kVG4[d][0], oy = vy + kVG4[d][1];
                                        if (ox < 1 || oy < 1 || ox >= mwG - 1 || oy >= mhG - 1) continue;
                                        if (hasTileDigTask(cp->cplayer, ox, oy)) { hasOrthoConn = true; break; }
                                        dk2::MyMapElement *ome = cp->world->v_getMapElem(ox, oy);
                                        if (ome && isImpWalkableFloorOrBridge(cp->world, ome)) {
                                            uint16_t oOwn = (uint16_t) (ome->_playerIdFFF & 0x0FFFu);
                                            if (oOwn == cp->cplayer->f0_tagId || oOwn == 0u || oOwn == dk2::g_neutralPlayerId) {
                                                hasOrthoConn = true; break;
                                            }
                                        }
                                    }
                                    if (!hasOrthoConn) continue;
                                    uint32_t vp = ((uint32_t) (uint16_t) vy << 16) | (uint16_t) vx;
                                    dk2::GameAction va{};
                                    va.data1 = vp; va.data2 = vp; va.actionKind = 40; va.playerTagId = cp->cplayer->f0_tagId;
                                    if (cp->world->callActionHandler(&va) != 0) ++veinTagged;
                                }
                            }
                        }
                    }
                    guidedTagged = tagged + veinTagged;
                    guidedX = sx;
                    guidedY = sy;
                    guidedTargetX = cands[ci].x;
                    guidedTargetY = cands[ci].y;
                    guidedDistSq = fDistSq;
                    tactics.goldStallTargetX = (uint16_t) cands[ci].x;
                    tactics.goldStallTargetY = (uint16_t) cands[ci].y;
                    tactics.goldStallBestDistSq = sameTarget
                                                  ? std::min(tactics.goldStallBestDistSq, fDistSq)
                                                  : fDistSq;
                    break;
                } else {
                    uint16_t packedTag = (uint16_t) ((cands[ci].y << 8) | (cands[ci].x & 0xFF));
                    recordTagCooldown(tactics.goldStallBlockedCoords, 12,
                                      tactics.goldStallBlockedNext, packedTag, tick, false);
                }
            }

            if (guidedTagged == 0) {
                if (patch::smart_ai::smartDigQueueCleanup()
                    && tactics.impTasksStalled
                    && cp->cplayer->taskStack->numberInTaskList[1] >= 12u) {
                    int prunedL1 = pruneStaleDigTasksList1(cp, tactics, tick, true);
                    if (prunedL1 == 0) {
                        prunedL1 = pruneStaleDigTasksList1(cp, tactics, tick, false);
                    }
                    if (prunedL1 > 0) {
                        cleared += prunedL1;
                    }
                }
                if (patch::smart_ai::strictFogDeepExploration()) {
                    tactics.goldProspectAttempted = false;
                    // v19.9/v21.1: Blacklist stalled prospect target for 1800t & rotate sector ring
                    // so we NEVER ping-pong 15-34x between two unreachable corners!
                    if (tactics.lastDigTargetX >= 0 && tactics.lastDigTargetY >= 0) {
                        uint16_t packedTgt = (uint16_t) (((tactics.lastDigTargetX & 0xFF) << 8) | (tactics.lastDigTargetY & 0xFF));
                        if (packedTgt != 0) {
                            recordTagCooldown(tactics.failedProspectTargets, 8, tactics.failedProspectNext,
                                              packedTgt, tick, true);
                        }
                    }
                    if (tactics.goldStallRecoveries >= 1) {
                        tactics.strictScoutRing = (uint8_t) ((tactics.strictScoutRing + 1u) & 3u);
                        tactics.goldProspectDir = (uint8_t) ((tactics.goldProspectDir + 1u) & 3u);
                    }
                }
                uint16_t curDigTasks = cp->cplayer->taskStack ? cp->cplayer->taskStack->numberInTaskList[1] : 0u;
                // v25.0: On exhausted maps (>=8 consecutive zero-gold stalls), don't pile extra empty-corner
                // prospect tunnels when >=12 dig tasks are already queued.
                bool exhaustedSkip = (tactics.consecutiveGoldStalls >= 8u && curDigTasks >= 12u);
                if (!exhaustedSkip && (curDigTasks < 12u || tactics.impTasksStalled)) {
                    prospectDispatched = tryDispatchProspectDig(cp, tactics, tick);
                }
            }
            afterTasks = cp->cplayer->taskStack->numberInTaskList[2];
        }

        tactics.lastGoldStallRecoveryTick = tick;
        tactics.goldWatchLastIncreaseTick = tick;
        ++tactics.goldStallRecoveries;
        if (tactics.consecutiveGoldStalls < 250u) ++tactics.consecutiveGoldStalls;

        if (guidedTagged > 0) {
            aiLog("[smart_ai] gold-stall-watchdog: player=%d tick=%u guided-dig %d tile(s) at (%d,%d) "
                  "-> deposit(%d,%d) frontierDistSq=%d (gold=%d tight=%d recoveries=%d)",
                  (int) cp->cplayer->f0_tagId, tick, guidedTagged, guidedX, guidedY,
                  guidedTargetX, guidedTargetY, guidedDistSq,
                  curMoney, (int) tactics.paydayTight, tactics.goldStallRecoveries);
        } else if (prospectDispatched) {
            uint16_t digTasks = cp->cplayer->taskStack ? cp->cplayer->taskStack->numberInTaskList[1] : 0;
            aiLog("[smart_ai] gold-stall-watchdog: player=%d tick=%u prospect-dig "
                  "(gold=%d tight=%d ring=%u target=(%d,%d) digTasks=%u recoveries=%d)",
                  (int) cp->cplayer->f0_tagId, tick, curMoney, (int) tactics.paydayTight,
                  (unsigned) tactics.strictScoutRing, tactics.lastDigTargetX, tactics.lastDigTargetY,
                  (unsigned) digTasks, tactics.goldStallRecoveries);
        } else {
            const char *stallOutcome = (afterTasks > 0u || cleared > 0) ? "recovered stall" : "no-reachable-gold";
            aiLog("[smart_ai] gold-stall-watchdog: player=%d tick=%u %s "
                  "(gold=%d tight=%d clearedTasks=%d before=%u after=%u nearestDeposit=(%u,%u) recoveries=%d)",
                  (int) cp->cplayer->f0_tagId, tick, stallOutcome, curMoney, (int) tactics.paydayTight,
                  cleared, (unsigned) beforeTasks, (unsigned) afterTasks,
                  (unsigned) cp->goldDeposits[0].x, (unsigned) cp->goldDeposits[0].y,
                  tactics.goldStallRecoveries);
        }
    }

    void tickMacroMoodCare(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!patch::smart_ai::smartMacroStrategy() || !cp || !cp->cplayer || !cp->world) return;
        // v29.0 A16-35 (Payday Express): Run for happy creatures too during the 420t post-Payday window!
        bool postPaydayExpressWin = (!hasRealCombatImpl(cp) && !tactics.situation.heartInDanger
                                     && (cp->flags & MCPF_CallToArmsInUse) == 0
                                     && cp->cplayer->lastPayDayTime > 0u
                                     && tick >= cp->cplayer->lastPayDayTime
                                     && (tick - cp->cplayer->lastPayDayTime) <= 420u
                                     && cp->cplayer->money >= 200);
        if (tactics.unhappyCount <= 0 && !postPaydayExpressWin) return;
        // v28.0 Phase F8 (#40) + F9 (#45) + F11 (#52): Per-creature 180t CD + 30t PaydayExpress / 120t/240t mood CD!
        if (tactics.situation.heartInDanger || cp->cplayer->thingsInHand_count != 0) return;
        uint32_t moodCd = postPaydayExpressWin ? 30u : ((tactics.unhappyCount >= 4) ? 120u : 240u);
        if (tactics.lastMoodCareTick != 0 && tick >= tactics.lastMoodCareTick
            && (tick - tactics.lastMoodCareTick) < moodCd) {
            return;
        }
        tactics.lastMoodCareTick = tick;

        HotPoint hotPoints[16];
        int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));

        dk2::CRoom *temple = findBestSafeOwnRoom(cp, CRoom_typeId_Temple, true, false, hotPoints, hotCount, tick);
        dk2::CRoom *torture = findBestSafeOwnRoom(cp, CRoom_typeId_TortureRoom, true, false, hotPoints, hotCount, tick);
        dk2::CRoom *hatch = findBestSafeOwnRoom(cp, CRoom_typeId_Hatchery, false, true, hotPoints, hotCount, tick);
        dk2::CRoom *casino = (cp->cplayer->money >= 8000)
                             ? findBestSafeOwnRoom(cp, CRoom_typeId_Casino, true, false, hotPoints, hotCount, tick)
                             : nullptr;
        dk2::CRoom *freeLair = findBestSafeOwnRoom(cp, CRoom_typeId_unk_2, true, false, hotPoints, hotCount, tick);
        // v29.0 A7-2 + A16-35 + v30.0 Wave E16-P2-1: Locate funded DungeonHeart & nearest-to-Heart Treasury
        // holding ACTUAL gold >= req (stops ferrying veterans 56 tiles to a conquered distant depot!).
        dk2::CRoom *goldTreasury = nullptr;
        uint32_t bestTreasuryGold = 0u;
        dk2::CRoom *fundedTreas[16] = {};
        uint32_t fundedTreasGold[16] = {};
        int fundedTreasCount = 0;
        dk2::CRoom *heartRoomMood = nullptr;
        uint32_t heartStoredGold = 0u;
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *rm) {
            if (!rm || rm->destroyed || rm->beingDeleted) return;
            if (rm->typeId == CRoom_typeId_DungeonHeart) {
                heartRoomMood = rm;
                heartStoredGold = getRoomStoredGold(rm);
            } else if (rm->typeId == CRoom_typeId_Treasury
                       && (hotCount == 0 || !isTileNearAnyHotPoint(rm->centrePos.x, rm->centrePos.y, hotPoints, hotCount, 7))) {
                // v29.0 A16-85 (P0 Empty-Treasury Mood Loop Fix): Require ACTUAL stored gold (tg > 0u) so
                // mood-treasury NEVER drops unpaid creatures 20x into an empty 0g Home Treasury when gold sits in a depot!
                uint32_t tg = getRoomStoredGold(rm);
                if (tg > 0u) {
                    if (fundedTreasCount < 16) {
                        fundedTreas[fundedTreasCount] = rm;
                        fundedTreasGold[fundedTreasCount] = tg;
                        ++fundedTreasCount;
                    }
                    if (!goldTreasury || tg > bestTreasuryGold) {
                        goldTreasury = rm;
                        bestTreasuryGold = tg;
                    }
                }
            }
        });
        auto pickFundedPayRoom = [&](int wageNeed) -> dk2::CRoom * {
            uint32_t req = (uint32_t) std::max(1, wageNeed);
            // v31.0 Wave E12-6 + v30.0 Wave E16-P2-1: Pick the NEAREST-to-Heart Treasury holding >= req gold
            // (fallback to Heart >= req, then max-gold Treasury, then Heart > 0).
            dk2::CRoom *nearestFunded = nullptr;
            int bestHeartDist = INT32_MAX;
            uint32_t nearestGold = 0u;
            for (int ti = 0; ti < fundedTreasCount; ++ti) {
                if (fundedTreasGold[ti] < req) continue;
                int dH = heartRoomMood
                         ? std::max(std::abs((int) fundedTreas[ti]->centrePos.x - (int) heartRoomMood->centrePos.x),
                                    std::abs((int) fundedTreas[ti]->centrePos.y - (int) heartRoomMood->centrePos.y))
                         : 0;
                if (!nearestFunded || dH < bestHeartDist || (dH == bestHeartDist && fundedTreasGold[ti] > nearestGold)) {
                    nearestFunded = fundedTreas[ti];
                    bestHeartDist = dH;
                    nearestGold = fundedTreasGold[ti];
                }
            }
            if (nearestFunded) return nearestFunded;
            if (heartRoomMood && heartStoredGold >= req) return heartRoomMood;
            if (goldTreasury && bestTreasuryGold > 0u) return goldTreasury;
            if (heartRoomMood && heartStoredGold > 0u) return heartRoomMood;
            return nullptr;
        };
        auto isPhysicallyInRoom = [&](const dk2::CCreature *cr, const dk2::CRoom *rm) -> bool {
            if (!cr || !rm) return false;
            if (cr->roomId == rm->f0_tagId) return true;
            int tx = (int) (cr->f16_pos.x >> 12), ty = (int) (cr->f16_pos.y >> 12);
            // v30.0 Wave E4a-7 (S8-01): DungeonHeart drops land in r<=3 around centrePos (outside 3x3 Heart tiles),
            // so treat chebDist <= 4 from Heart centre as already at DungeonHeart (eliminates 270x repeat drops!).
            if (rm->typeId == CRoom_typeId_DungeonHeart) {
                if (std::max(std::abs(tx - (int) rm->centrePos.x),
                             std::abs(ty - (int) rm->centrePos.y)) <= 4) {
                    return true;
                }
            }
            if (cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                if (me && (uint16_t) (me->_roomIdFFF & 0x0FFFu) == rm->f0_tagId) return true;
            }
            return false;
        };
        if (!goldTreasury && heartRoomMood && heartStoredGold > 0u) goldTreasury = heartRoomMood;
        if (!temple && !torture && !hatch && !casino && !freeLair && !goldTreasury && !heartRoomMood) return;

        bool peacePaydayExpressOk = (!hasRealCombatImpl(cp) && !tactics.situation.heartInDanger
                                     && (cp->flags & MCPF_CallToArmsInUse) == 0);
        int maxMoodMoves = (peacePaydayExpressOk || tactics.unhappyCount >= 6) ? 3
                           : ((tactics.unhappyCount >= 4) ? 2 : 1);
        uint16_t movedTags[3] = {};
        int movedCount = 0;
        for (int pass = 0; pass < maxMoodMoves; ++pass) {
            if (cp->cplayer->thingsInHand_count != 0) break;
            dk2::CCreature *unhappy = nullptr;
            dk2::CRoom *destRoom = nullptr;
            const char *moodLabel = "mood care";
            int bestMoodScore = INT32_MIN;
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(c) || !c->_belongsTo(cp->cplayer->f0_tagId)) continue;
                bool alreadyDone = false;
                for (int mi = 0; mi < movedCount; ++mi) {
                    if (movedTags[mi] == c->f0_tagId) { alreadyDone = true; break; }
                }
                if (alreadyDone) continue;
                if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                if (c->isInBattleFlag != 0 || isUnconsciousBody(c) || c->cstate.currentStateId == 76) continue;
                // v30.0 Wave E16-P0-5: Separate StateFlags1_CallToArms (0x00100000) from hard InHand|Pit|Dying
                // (0x00208001) so unpaid angry rear-base units can still get paid during long offensive CTAs!
                if ((c->stateFlags & 0x00208001u) != 0) continue;
                bool hasCtaFlag = ((c->stateFlags & 0x00100000u) != 0u);
                if (patch::smart_ai::isCreatureInCombatPit(c)) continue;
                if (c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52) continue;
                bool allowAngryOutOfRec = (c->cstate.anger.state >= 1 && creatureHealthPercent(c) >= 40);
                if (wasRecentlyEvacuated(tactics, c->f0_tagId, tick)
                    || (!allowAngryOutOfRec && isWoundedRecoveryActive(cp, c))
                    || wasTagOnCooldown(tactics.combatMicroCooldowns, 64, c->f0_tagId, tick, 90u)
                    || wasTagOnCooldown(tactics.moodCareCooldowns, 16, c->f0_tagId, tick, 360u)) {
                    continue;
                }
                if (hotCount > 0 && isNearAnyHotPoint(c, hotPoints, hotCount, 8)) continue;

                // v29.0 A16-35 (Payday Express): Proactively ferry creatures ALREADY walking for Payday (state 0xBB)
                // when gold exists and walk distance beats 40t drop-stun (>=7 slow / >=10 fast), saving 20-40s!
                bool isGoingForPayday = (c->cstate.currentStateId == 0xBB);
                if (peacePaydayExpressOk && !hasCtaFlag && !isSkeletonCreature(c) && c->paymentNeeded > 0
                    && (isGoingForPayday || c->paymentAttempts > 0 || c->cstate.anger.state >= 1)
                    && c->lastDroppedCounter >= 50u
                    && cp->cplayer->money >= std::max(1, (int) c->paymentNeeded)) {
                    dk2::CRoom *payRm = pickFundedPayRoom(c->paymentNeeded);
                    if (payRm && !isPhysicallyInRoom(c, payRm)) {
                        int cxP = (int) (c->f16_pos.x >> 12), cyP = (int) (c->f16_pos.y >> 12);
                        int distP = std::max(std::abs(cxP - (int) payRm->centrePos.x),
                                             std::abs(cyP - (int) payRm->centrePos.y));
                        uint8_t ptid = c->typeId;
                        bool isSlowUnit = (ptid == 3u /*Bile*/ || ptid == 10u /*Troll*/ || ptid == 15u /*Giant*/
                                           || ptid == 5u /*Warlock*/ || ptid == 16u /*Wizard*/ || ptid == 22u /*BK*/
                                           || ptid == 23u /*DA*/ || ptid == 11u /*Sal*/ || ptid == 19u /*Monk*/);
                        int minDistBreakEven = (c->paymentAttempts > 0 || c->cstate.anger.state >= 1)
                                               ? 4 : (isSlowUnit ? 7 : 10);
                        if (distP >= minDistBreakEven) {
                            int sc = 500 + distP * (isSlowUnit ? 14 : 9)
                                     + ((int) c->cstate.anger.state * 80)
                                     + ((ptid == 5u || ptid == 22u || ptid == 3u || ptid == 23u) ? 40 : 0);
                            if (sc > bestMoodScore) {
                                bestMoodScore = sc;
                                unhappy = c;
                                destRoom = payRm;
                                moodLabel = isGoingForPayday ? "payday-express" : "mood-treasury";
                            }
                            continue;
                        }
                    }
                }
                if (c->cstate.anger.state > 0 || c->paymentAttempts > 0) {
                    bool isUndead = isSkeletonCreature(c) || isVampireCreature(c);
                    // v29.0 A7-2 + A11-17 + v30.0 Wave E4a-7 + v31.0 Wave E12-6:
                    // Priority #1 — unpaid creature -> funded Treasury/Heart, skipping mood-treasury during
                    // distant offensive CTA so fighting/marching units are never yanked off the assault!
                    bool distantOffCtaMood = ((cp->flags & MCPF_CallToArmsInUse) != 0 && !tactics.situation.heartInDanger);
                    dk2::CRoom *payRmFallback = pickFundedPayRoom(std::max(100, (int) c->paymentNeeded));
                    if (!isSkeletonCreature(c) && c->paymentNeeded > 0
                        && (c->paymentAttempts > 0 || c->cstate.anger.state >= 1)
                        && cp->cplayer->money >= std::max(100, (int) c->paymentNeeded)
                        && payRmFallback && !isPhysicallyInRoom(c, payRmFallback)) {
                        if (distantOffCtaMood || hasCtaFlag) {
                            // v30.0 Wave E16-P0-5: Fix RICH-MUTINY during long offensive CTAs strictly for
                            // rear-base unpaid angry/payAttempts>=2 units (frontline fighters are NEVER touched!).
                            int cxM = (int) (c->f16_pos.x >> 12), cyM = (int) (c->f16_pos.y >> 12);
                            int dHeartM = heartRoomMood
                                          ? std::max(std::abs(cxM - (int) heartRoomMood->centrePos.x),
                                                     std::abs(cyM - (int) heartRoomMood->centrePos.y))
                                          : 999;
                            int dPayM = std::max(std::abs(cxM - (int) payRmFallback->centrePos.x),
                                                 std::abs(cyM - (int) payRmFallback->centrePos.y));
                            bool inRearBaseForPay = (hotCount == 0 || !isNearAnyHotPoint(c, hotPoints, hotCount, 12))
                                                    && (dHeartM <= 18 || dPayM <= 14);
                            bool urgentRearPayOk = (c->cstate.anger.state >= 1 || c->paymentAttempts >= 2)
                                                   && inRearBaseForPay;
                            if (!urgentRearPayOk) {
                                if (tactics.lastE12MoodSkipLogTick == 0u || tick < tactics.lastE12MoodSkipLogTick
                                    || (tick - tactics.lastE12MoodSkipLogTick) >= 600u) {
                                    tactics.lastE12MoodSkipLogTick = tick;
                                    aiLog("[smart_ai] [e12-mood-treasury] player=%d tick=%u action=skip-off-cta tag=%d wage=%d anger=%d",
                                          (int) cp->cplayer->f0_tagId, tick, (int) c->f0_tagId,
                                          (int) c->paymentNeeded, (int) c->cstate.anger.state);
                                }
                                continue;
                            }
                        }
                        int sc = 450 + (int) c->cstate.anger.state * 80;
                        if (sc > bestMoodScore) {
                            bestMoodScore = sc; unhappy = c; destRoom = payRmFallback; moodLabel = "mood-treasury";
                        }
                        continue;
                    }
                    if (hasCtaFlag) continue;
                    // v29.0 Stage 2 (#36) + v30.0 Wave E4a-7 (S8-01): Use physical tile check isPhysicallyInRoom
                    // for ALL mood rooms (Temple/Torture/Hatchery/Casino/Lair) — fixes c->roomId == 0 2,084x loop!
                    if ((temple && isPhysicallyInRoom(c, temple))
                        || (torture && isMistressCreature(c) && isPhysicallyInRoom(c, torture))) {
                        continue;
                    }
                    dk2::CRoom *candRm = nullptr;
                    const char *candLbl = "mood care";
                    if (!isUndead && c->cstate.fun_478050() == 13 && hatch && !isPhysicallyInRoom(c, hatch)) {
                        candRm = hatch; candLbl = "mood-feed";
                    } else if (isMistressCreature(c) && torture && !isPhysicallyInRoom(c, torture)) {
                        candRm = torture; candLbl = "mistress-torture-mood";
                    } else if (temple && c->paymentNeeded <= 0 && !isPhysicallyInRoom(c, temple)) {
                        // v31.0 Wave E12-6: NEVER send unpaid creatures (c->paymentNeeded > 0) to Temple!
                        candRm = temple; candLbl = "mood care";
                    } else if (casino && !isPhysicallyInRoom(c, casino)) {
                        candRm = casino; candLbl = "mood-casino";
                    } else if (!isSkeletonCreature(c) && freeLair && !isPhysicallyInRoom(c, freeLair)
                               && (c->lairId == 0u || c->cstate.fun_478050() == 16 || creatureHealthPercent(c) < 85)) {
                        candRm = freeLair; candLbl = "mood-lair";
                    }
                    if (candRm) {
                        int sc = 200 + (int) c->cstate.anger.state * 80 + (int) c->level * 15;
                        if (sc > bestMoodScore) {
                            bestMoodScore = sc; unhappy = c; destRoom = candRm; moodLabel = candLbl;
                        }
                    }
                }
            }
            if (!unhappy || !destRoom) break;

            uint16_t dx = 0;
            uint16_t dy = 0;
            // v29.0 A16-35: NEVER drop onto Dungeon Heart centre — use findNearestSafeOwnDropTile(..., 3) for 0 redirects!
            bool dropPosOk = (destRoom->typeId == CRoom_typeId_DungeonHeart)
                             ? findNearestSafeOwnDropTile(cp, unhappy, destRoom->centrePos.x, destRoom->centrePos.y, 3, dx, dy)
                             : findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, unhappy, destRoom, dx, dy);
            if (dropPosOk && safeMoveCreatureToTile(cp, unhappy, dx, dy, moodLabel)) {
                if (movedCount < 3) movedTags[movedCount++] = unhappy->f0_tagId;
                recordTagCooldown(tactics.moodCareCooldowns, 16, tactics.moodCareCooldownNext,
                                  unhappy->f0_tagId, tick, true);
                // v29.0 A16-121d: Stamp roleMicroCooldowns too so rear-combat-library / idle-library
                // NEVER ping-pongs an unhappy Warlock straight back out of Lair/Temple (M04 L1745..L1844)!
                recordTagCooldown(tactics.roleMicroCooldowns, tactics.roleMicroCooldownNext,
                                  unhappy->f0_tagId, tick, true);
                bool isMoodTreas = (std::strcmp(moodLabel, "mood-treasury") == 0
                                    || std::strcmp(moodLabel, "payday-express") == 0);
                aiLog("[smart_ai] smart-macro-strategy: %s player=%d tick=%u tag=%d -> %s(%u,%u)%s",
                      moodLabel, (int) cp->cplayer->f0_tagId, tick, (int) unhappy->f0_tagId,
                      friendlyRoomName((int) destRoom->typeId), (unsigned) dx, (unsigned) dy,
                      isMoodTreas ? " [e12-mood-treasury]" : "");
            } else {
                // v29.0 A5-3 (#15) + A7-2 + v31.0 Wave E12-6: Sync shortMoodStamp (tick - 270u vs 360u window = genuine 90t CD!)
                uint32_t shortMoodStamp = (tick > 270u) ? (tick - 270u) : 0u;
                recordTagCooldown(tactics.moodCareCooldowns, 16, tactics.moodCareCooldownNext,
                                  unhappy->f0_tagId, shortMoodStamp, false);
                if (movedCount < 3) movedTags[movedCount++] = unhappy->f0_tagId;
            }
        }
    }

    // ========================================================================
    // v29.0 A16-73..75: Optional Skirmish-only Living Good Heroes AI
    // Strictly disabled in Campaign (useFe_playMode != 2) & enabled by default in Skirmish (flame:ai:living-heroes = true).
    // Uses 100% native DK2 CState::gotoLoc (0x00471890) over open walkable corridors — ZERO teleports, ZERO statics!
    // ========================================================================
    void tickLivingGoodHeroes(dk2::CWorld *world) {
        if (!o_living_heroes.get() || !world) return;
        if (dk2::MyResources_instance.gameCfg.useFe_playMode != 2) return;  // Strictly Skirmish-only!
        uint16_t goodId = dk2::g_goodPlayerId;
        if (goodId == 0u || goodId >= 4096u || !dk2::sceneObjectsPresent[goodId]) return;
        dk2::CPlayer *goodPl = (dk2::CPlayer *) dk2::sceneObjects[goodId];
        if (!goodPl || goodPl->status != 0) return;

        uint32_t tick = world->getGameTick();
        auto &gs = g_aiState.goodHeroes;
        if (gs.lastTick == tick) return;  // Run at most once per game tick across all AI Keepers!
        gs.lastTick = tick;

        if (!gs.initLogged) {
            gs.initLogged = true;
            aiLog("[smart_ai] living-heroes enabled (Skirmish-only, playMode=2): Garrison Alarm + Counter-Raid + Prison Break + Dwarf Breach");
        }
        if (gs.lastRunTick != 0u && tick >= gs.lastRunTick && (tick - gs.lastRunTick) < 40u) {
            return;
        }
        gs.lastRunTick = tick;

        int w = world->v_getCMapWidth_508FA0();
        int h = world->v_getCMapHeight_508FB0();
        if (w < 8 || h < 8 || w > 256 || h > 256) return;

        auto isPassableForHeroes = [&](int tx, int ty, bool allowClosedDoors) -> bool {
            if (tx < 1 || ty < 1 || tx >= w - 1 || ty >= h - 1) return false;
            dk2::MyMapElement *me = world->v_getMapElem(tx, ty);
            if (!me) return false;
            uint8_t terr = me->arr6DA4A8_idx;
            if (terr == kTerrainWater || terr == kTerrainLava || terr == kTerrainImpenetrableRock || terr == kTerrainGems) {
                uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                if (isValidRoomTag(rTag)) {
                    const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rTag];
                    if (br && !br->destroyed && !br->beingDeleted
                        && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                        return true;
                    }
                }
                return false;
            }
            dk2::MyTerrainDataObj *td = world->v_f70_508DD0_getTerrainDataObj(terr);
            if (isTerrainWalkableFloor(td)) return true;
            if (allowClosedDoors && (me->_roomIdFFF & 0x0FFFu) == 0u && me->sub_454110()) {
                return true;
            }
            return false;
        };

        std::vector<dk2::CCreature *> fighters;
        std::vector<dk2::CCreature *> dwarves;
        fighters.reserve(32);
        dwarves.reserve(8);
        dk2::CCreature *alarmSource = nullptr;
        int alarmX = -1, alarmY = -1;

        for (dk2::CCreature *c : safeOwnedCreatures(goodPl)) {
            if (!c || c->f3C_health <= 0 || !c->creatureData) continue;
            if (!c->_belongsTo((int16_t) goodId)) continue;
            if (isUnconsciousBody(c) || c->beingDragged != 0) continue;
            if ((c->stateFlags & 0x00208001u) != 0u) continue;
            if (c->chickenTimer != 0 || c->turncoatTimer != 0) continue;
            if (c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xC5
                || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52
                || c->cstate.currentStateId == 193) continue;
            if (isHeldCaptiveByEnemy(goodPl, c)) continue;

            if (c->typeId == 14u /*Dwarf*/ || isWorker(c)) {
                dwarves.push_back(c);
                continue;
            }
            fighters.push_back(c);
            int hpPct = creatureHealthPercent(c);
            if (!alarmSource && (c->isInBattleFlag != 0 || hpPct < 90)) {
                alarmSource = c;
                alarmX = (int) (c->f16_pos.x >> 12);
                alarmY = (int) (c->f16_pos.y >> 12);
            }
        }

        if (fighters.empty() && dwarves.empty()) return;

        // Track last Keeper who attacked Good Heroes (nearest living enemy to alarmSource)
        if (alarmSource && alarmX > 0 && alarmY > 0) {
            uint16_t bestKeeper = 0u;
            int bestDSq = 16 * 16;
            int plGuardSt2 = 0;
            for (uint16_t pTag = world->playerList.allocatedList; pTag != 0u && plGuardSt2 < 32; ++plGuardSt2) {
                dk2::CPlayer *pl = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                if (!pl) break;
                uint16_t nextP = pl->nextIdx;
                pTag = (nextP == pTag) ? 0u : nextP;
                if (pl->status != 0 || pl->f0_tagId == goodId || pl->f0_tagId == dk2::g_neutralPlayerId) continue;
                for (dk2::CCreature *ec : safeOwnedCreatures(pl)) {
                    if (!ec || ec->f3C_health <= 0 || isUnconsciousBody(ec)) continue;
                    int dx = (int) (ec->f16_pos.x >> 12) - alarmX;
                    int dy = (int) (ec->f16_pos.y >> 12) - alarmY;
                    int dSq = dx * dx + dy * dy;
                    if (dSq < bestDSq) {
                        bestDSq = dSq;
                        bestKeeper = pl->f0_tagId;
                    }
                }
            }
            if (bestKeeper != 0u) {
                gs.lastAttackerKeeper = bestKeeper;
                gs.lastAttackTick = tick;
            }
        }

        static const int kD4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        auto sendHeroWalk = [&](dk2::CCreature *hero, int tx, int ty, uint16_t atkKeeperId) -> bool {
            if (!hero || tx < 1 || ty < 1 || tx >= w - 1 || ty >= h - 1) return false;
            if (wasTagOnCooldown(gs.heroOrderCds, 32, hero->f0_tagId, tick, 160u)) return false;
            dk2::Vec3i dst{};
            dst.x = (tx << 12) + 2048;
            dst.y = (ty << 12) + 2048;
            dst.z = 0;
            if (atkKeeperId != 0u) hero->goodAttackPlayerId = atkKeeperId;
            if (hero->cstate.gotoLoc(&dst, 1, 0) != 0) {
                recordTagCooldown(gs.heroOrderCds, 32, gs.heroOrderNext, hero->f0_tagId, tick, true);
                return true;
            }
            return false;
        };

        // --------------------------------------------------------------------
        // PHASE 1 (A16-73): Garrison Alarm (r <= 14 open BFS around fighting/wounded Hero!)
        // --------------------------------------------------------------------
        if (alarmSource && alarmX >= 1 && alarmY >= 1 && alarmX < w - 1 && alarmY < h - 1
            && (gs.lastAlarmTick == 0u || tick < gs.lastAlarmTick || (tick - gs.lastAlarmTick) >= 80u)) {
            int nCells = w * h;
            std::vector<int8_t> dist((size_t) nCells, -1);
            std::vector<int> q;
            q.reserve(256);
            int sIdx = alarmY * w + alarmX;
            dist[(size_t) sIdx] = 0;
            q.push_back(sIdx);
            for (size_t qi = 0; qi < q.size(); ++qi) {
                int u = q[qi];
                int8_t du = dist[(size_t) u];
                if (du >= 15) continue;
                int ux = u % w, uy = u / w;
                for (int d = 0; d < 4; ++d) {
                    int nx = ux + kD4[d][0], ny = uy + kD4[d][1];
                    if (nx < 1 || ny < 1 || nx >= w - 1 || ny >= h - 1) continue;
                    int v = ny * w + nx;
                    if (dist[(size_t) v] >= 0) continue;
                    if (!isPassableForHeroes(nx, ny, true)) continue;
                    dist[(size_t) v] = (int8_t) (du + 1);
                    q.push_back(v);
                }
            }
            int rallied = 0;
            for (dk2::CCreature *hf : fighters) {
                if (rallied >= 8) break;
                if (hf == alarmSource || hf->isInBattleFlag != 0) continue;
                int hx = (int) (hf->f16_pos.x >> 12);
                int hy = (int) (hf->f16_pos.y >> 12);
                if (hx < 1 || hy < 1 || hx >= w - 1 || hy >= h - 1) continue;
                int8_t dh = dist[(size_t) (hy * w + hx)];
                if (dh >= 4 && dh <= 14) {
                    if (sendHeroWalk(hf, alarmX, alarmY, gs.lastAttackerKeeper)) {
                        ++rallied;
                    }
                }
            }
            if (rallied > 0) {
                gs.lastAlarmTick = tick;
                gs.alarmCount += rallied;
                aiLog("[smart_ai] living-heroes: garrison-alarm tick=%u at (%d,%d) rallied=%d vs=P%u (total=%d)",
                      tick, alarmX, alarmY, rallied, (unsigned) gs.lastAttackerKeeper, gs.alarmCount);
            }
        }

        // --------------------------------------------------------------------
        // PHASE 2 (A16-74 + Wave E16b-2): Organized Hero Counter-Raid & Prison Break (open corridors only!)
        // Strictly gated on !isPeaceTruceActive(tick), bounds-safe vis[], and 240t scan backoff on sealed pockets!
        // --------------------------------------------------------------------
        if (!isPeaceTruceActive(tick) && tick >= 3600u && (int) fighters.size() >= 4
            && (gs.lastRaidTick == 0u || tick < gs.lastRaidTick || (tick - gs.lastRaidTick) >= 1200u)
            && (gs.lastRaidScanTick == 0u || tick < gs.lastRaidScanTick || (tick - gs.lastRaidScanTick) >= 240u)) {
            // Find largest idle cluster of >= 4 fighters
            dk2::CCreature *anchor = nullptr;
            int bestClusterSz = 0;
            for (dk2::CCreature *cand : fighters) {
                if (cand->isInBattleFlag != 0) continue;
                int cx = (int) (cand->f16_pos.x >> 12), cy = (int) (cand->f16_pos.y >> 12);
                int cnt = 0;
                for (dk2::CCreature *other : fighters) {
                    if (other->isInBattleFlag != 0) continue;
                    int ox = (int) (other->f16_pos.x >> 12), oy = (int) (other->f16_pos.y >> 12);
                    if (std::max(std::abs(ox - cx), std::abs(oy - cy)) <= 10) ++cnt;
                }
                if (cnt > bestClusterSz) {
                    bestClusterSz = cnt;
                    anchor = cand;
                }
            }
            if (anchor && bestClusterSz >= 4) {
                int ax = (int) (anchor->f16_pos.x >> 12);
                int ay = (int) (anchor->f16_pos.y >> 12);
                if (ax >= 1 && ay >= 1 && ax < w - 1 && ay < h - 1) {
                    gs.lastOpenPathToKeeper = false;
                    int nCells = w * h;
                    std::vector<uint8_t> vis((size_t) nCells, 0u);
                    std::vector<int> q;
                    q.reserve(1024);
                    vis[(size_t) (ay * w + ax)] = 1u;
                    q.push_back(ay * w + ax);
                    for (size_t qi = 0; qi < q.size(); ++qi) {
                        int u = q[qi];
                        int ux = u % w, uy = u / w;
                        for (int d = 0; d < 4; ++d) {
                            int nx = ux + kD4[d][0], ny = uy + kD4[d][1];
                            if (nx < 1 || ny < 1 || nx >= w - 1 || ny >= h - 1) continue;
                            int v = ny * w + nx;
                            if (vis[(size_t) v] != 0u) continue;
                            if (!isPassableForHeroes(nx, ny, true)) continue;
                            vis[(size_t) v] = 1u;
                            q.push_back(v);
                        }
                    }
                    // Check reachable Keepers: Priority 1 = Prison Break (occupied Prison!), Priority 2 = Counter-Raid (Heart!)
                    uint16_t raidTargetKeeper = 0u;
                    int raidX = -1, raidY = -1;
                    const char *raidKind = nullptr;
                    int bestTargetSc = INT32_MIN;

                    uint16_t rmTag = world->rooms.firstRoomId;
                    for (int rg = 0; rg < 2048 && isValidRoomTag(rmTag); ++rg) {
                        dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rmTag];
                        if (!rm) break;
                        uint16_t nextRm = rm->roomManagerNode.y;
                        if (!rm->destroyed && !rm->beingDeleted
                            && rm->playerId != 0u && rm->playerId != goodId && rm->playerId != dk2::g_neutralPlayerId
                            && (rm->typeId == CRoom_typeId_Prison || rm->typeId == CRoom_typeId_DungeonHeart)) {
                            int rx = (int) rm->centrePos.x, ry = (int) rm->centrePos.y;
                            if (rx > 0 && ry > 0 && rx < w - 1 && ry < h - 1 && vis[(size_t) (ry * w + rx)] != 0u) {
                                gs.lastOpenPathToKeeper = true;
                                bool isPrisonBreak = (rm->typeId == CRoom_typeId_Prison && rm->usedCreatureCapacity > 0u);
                                if (isPrisonBreak || rm->typeId == CRoom_typeId_DungeonHeart) {
                                    int sc = isPrisonBreak ? 5000 : 1000;
                                    if (rm->playerId == gs.lastAttackerKeeper && tick >= gs.lastAttackTick
                                        && (tick - gs.lastAttackTick) < 3600u) {
                                        sc += 1200;
                                    }
                                    int dSq = (rx - ax) * (rx - ax) + (ry - ay) * (ry - ay);
                                    sc -= std::min(800, dSq / 4);
                                    if (sc > bestTargetSc) {
                                        bestTargetSc = sc;
                                        raidTargetKeeper = rm->playerId;
                                        raidX = rx;
                                        raidY = ry;
                                        raidKind = isPrisonBreak ? "prison-break" : "counter-raid";
                                    }
                                }
                            }
                        }
                        if (nextRm == rmTag) break;
                        rmTag = nextRm;
                    }

                    int sent = 0;
                    if (raidTargetKeeper != 0u && raidX > 0 && raidY > 0 && raidKind) {
                        for (dk2::CCreature *hf : fighters) {
                            if (sent >= 8) break;
                            if (hf->isInBattleFlag != 0) continue;
                            int hx = (int) (hf->f16_pos.x >> 12), hy = (int) (hf->f16_pos.y >> 12);
                            if (hx < 1 || hy < 1 || hx >= w - 1 || hy >= h - 1) continue;
                            if (vis[(size_t) (hy * w + hx)] == 0u) continue;
                            if (std::max(std::abs(hx - ax), std::abs(hy - ay)) > 12) continue;
                            if (sendHeroWalk(hf, raidX, raidY, raidTargetKeeper)) {
                                ++sent;
                            }
                        }
                        if (sent >= 3) {
                            gs.lastRaidTick = tick;
                            if (raidKind[0] == 'p') ++gs.prisonBreakCount;
                            else ++gs.raidCount;
                            aiLog("[smart_ai] living-heroes: %s tick=%u party=%d -> P%u at (%d,%d) (raids=%d breaks=%d)",
                                  raidKind, tick, sent, (unsigned) raidTargetKeeper, raidX, raidY,
                                  gs.raidCount, gs.prisonBreakCount);
                        }
                    }
                    if (sent < 3) {
                        gs.lastRaidScanTick = tick;
                    }
                }
            }
        }

        // --------------------------------------------------------------------
        // PHASE 3 (A16-75 + Wave E16b-2): Living Dwarves breach 1-3 thin earth tiles out of sealed Hero pockets (>= 4800t)
        // --------------------------------------------------------------------
        if (!isPeaceTruceActive(tick) && tick >= 4800u && !dwarves.empty() && !gs.lastOpenPathToKeeper
            && (gs.lastDwarfTick == 0u || tick < gs.lastDwarfTick || (tick - gs.lastDwarfTick) >= 480u)) {
            bool breachedAny = false;
            for (dk2::CCreature *dw : dwarves) {
                if (breachedAny) break;
                int dx0 = (int) (dw->f16_pos.x >> 12);
                int dy0 = (int) (dw->f16_pos.y >> 12);
                if (dx0 <= 2 || dy0 <= 2 || dx0 >= w - 3 || dy0 >= h - 3) continue;
                // Probe 4 cardinal directions for 1..3 thin kTerrainEarth tiles leading to non-Good open floor!
                for (int d = 0; d < 4; ++d) {
                    int bx[3] = {}, by[3] = {};
                    int earthLen = 0;
                    bool reachedOutside = false;
                    for (int step = 1; step <= 6; ++step) {
                        int tx = dx0 + kD4[d][0] * step;
                        int ty = dy0 + kD4[d][1] * step;
                        if (tx < 2 || ty < 2 || tx >= w - 2 || ty >= h - 2) break;
                        dk2::MyMapElement *me = world->v_getMapElem(tx, ty);
                        if (!me) break;
                        uint8_t terr = me->arr6DA4A8_idx;
                        uint16_t own = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                        if (terr == kTerrainImpenetrableRock || terr == kTerrainGems || terr == kTerrainWater || terr == kTerrainLava) {
                            break;
                        }
                        if (terr == 2u /*Earth*/) {
                            if (earthLen >= 3) break;
                            bx[earthLen] = tx;
                            by[earthLen] = ty;
                            ++earthLen;
                        } else if (earthLen > 0) {
                            dk2::MyTerrainDataObj *td = world->v_f70_508DD0_getTerrainDataObj(terr);
                            if (isTerrainWalkableFloor(td) && own != goodId) {
                                reachedOutside = true;
                                break;
                            }
                            break;
                        } else {
                            dk2::MyTerrainDataObj *td = world->v_f70_508DD0_getTerrainDataObj(terr);
                            if (!isTerrainWalkableFloor(td)) {
                                break;
                            }
                        }
                    }
                    if (reachedOutside && earthLen > 0) {
                        int dug = 0;
                        for (int k = 0; k < earthLen; ++k) {
                            uint32_t packed = ((uint32_t) (uint16_t) by[k] << 16) | (uint16_t) bx[k];
                            dk2::GameAction act{};
                            act.data1 = packed;
                            act.data2 = packed;
                            act.actionKind = 40;
                            act.playerTagId = goodId;
                            if (world->callActionHandler(&act) != 0) ++dug;
                        }
                        if (dug > 0) {
                            gs.lastDwarfTick = tick;
                            ++gs.dwarfBreachCount;
                            aiLog("[smart_ai] living-heroes: dwarf-breach tick=%u from (%d,%d) -> (%d,%d) tiles=%d (total=%d)",
                                  tick, dx0, dy0, bx[earthLen - 1], by[earthLen - 1], dug, gs.dwarfBreachCount);
                            breachedAny = true;
                            break;
                        }
                    }
                }
            }
        }
    }

}  // namespace patch::smart_ai::detail

char patch::smart_ai::tickSmartScouting(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartScouting() || tendancySpeedLeft <= 0) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;
    runStaticMapBriefing(cp, *tactics);

    uint32_t tick = cp->world->getGameTick();
    // v29.0 A16-73..75: Optional Skirmish-only Living Good Heroes AI (guarded inside by o_living_heroes & playMode==2)
    tickLivingGoodHeroes(cp->world);
    if (!g_aiState.scoutingInitLogged) {
        g_aiState.scoutingInitLogged = true;
        aiLog("[smart_ai] smart-scouting enabled: interval=%d ticks sightCooldown=%d ticks",
              scoutingIntervalTicks(), scoutingSightCooldownTicks());
    }
    // v29.0 A16-55: Wait 1 tick for runStaticMapBriefing (tick>=2) before scouting so AI NEVER digs
    // blind SectorR1 tunnels on tick=1 before briefingPois is populated (47x in random30)!
    if (fairStaticMapBriefing() && !tactics->mapBriefingDone && tick < 20u) {
        return tendancySpeedLeft;
    }

    if (hasRealCombatImpl(cp)) return tendancySpeedLeft;
    if (smartMacroStrategy() && tactics->macroPhase == PlayerTactics::MacroPhase::UnderSiege) {
        return tendancySpeedLeft;
    }
    if (isPostSkirmishWindowActive(tactics, tick)) {
        return tendancySpeedLeft;
    }
    const char *altScoutFocus = nullptr;
    if (shouldYieldFocusForRotation(cp, *tactics, PlayerTactics::FocusKind::Scout, tick, altScoutFocus)) {
        if (shouldLogThrottled(tactics->antiStagLogSet, tactics->lastAntiStagLogTick, tick, 480u)) {
            aiLog("[smart_ai] anti-stagnation: player=%d tick=%u rotating focus from Scout (streak=%u) -> %s",
                  (int) cp->cplayer->f0_tagId, tick, (unsigned) tactics->sameFocusStreak, altScoutFocus);
        }
        tactics->lastFocusKind = PlayerTactics::FocusKind::None;
        tactics->sameFocusStreak = 0;
        return tendancySpeedLeft;
    }

    int interval = scoutingIntervalTicks();
    if (tactics->scoutingAttempted && tick >= tactics->lastScoutingTick
        && (int32_t) (tick - tactics->lastScoutingTick) < interval) {
        return tendancySpeedLeft;
    }

    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    for (PlayerTactics::StaticPoi &poi : tactics->briefingPois) {
        if (!poi.scouted && isGridCellVisible(visGrid, visW, visH, (int) poi.x, (int) poi.y)) {
            poi.scouted = true;
        }
    }

    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;

    struct ScoutCandidate {
        PlayerTactics::StaticPoi *poi = nullptr;
        int targetX = 0;
        int targetY = 0;
        const char *kindName = "Poi";
        int priority = INT32_MIN;
        int sectorIdx = -1;
    };
    ScoutCandidate candidates[6];
    int candCount = 0;

    // Count owned Portals & current gold/goldTasks so smart-scouting doesn't carve spaghetti tunnels
    // across the center when rich (>= 12k) or toward enemy Portals when we already own 2 Portals!
    int ownedPortalsScout = 0;
    {
        uint16_t rtS = cp->cplayer->roomList;
        for (int gs = 0; gs < 128 && isValidRoomTag(rtS); ++gs) {
            dk2::CRoom *rmS = (dk2::CRoom *) dk2::sceneObjects[rtS];
            if (!rmS) break;
            if (!rmS->destroyed && !rmS->beingDeleted && rmS->typeId == CRoom_typeId_Entrance) ++ownedPortalsScout;
            if (rmS->playerRoomListNodeY == rtS) break;
            rtS = rmS->playerRoomListNodeY;
        }
    }
    bool truceActiveScout = isPeaceTruceActive(tick);
    uint16_t activeGoldTasksScout = cp->cplayer->taskStack ? cp->cplayer->taskStack->numberInTaskList[2] : 0u;
    bool richEnoughNoGoldScout = (cp->cplayer->money >= 12000 || activeGoldTasksScout >= 3u);
    // v29.0 A16-76 + v31.0 Wave N2-1/N2-2/N2-4: Unified SSOT isHeroCapturePipelineReady & ActiveObjective!
    const auto &activeObjScout = evaluateBestMapObjective(cp, *tactics, tick);
    bool allowHeroPocketBreach = false;
    {
        RoomInventory hpInv;
        collectRoomInventory(cp, hpInv);
        const PlayerTactics::BeliefBlackboard &hpBb = refreshBeliefBlackboard(cp, *tactics);
        bool isCrusaderHp = (tactics->archetype == PlayerTactics::KeeperArchetype::HeroCrusader);
        if (!truceActiveScout && !hasRealCombatImpl(cp)
            && tick >= 2400u && isHeroCapturePipelineReady(cp, tactics, &hpInv)
            && (hpBb.avgCombatLevelX10 >= (isCrusaderHp ? 24 : 30))) {
            allowHeroPocketBreach = true;
        }
    }

    bool hasCooldownPois = false;
    for (PlayerTactics::StaticPoi &poi : tactics->briefingPois) {
        if (poi.scouted) continue;
        if (poi.kind == PlayerTactics::StaticPoi::kHeroPocket && !allowHeroPocketBreach) continue;
        // Skip GoldHint spaghetti digging when already rich (>= 12k) or actively mining >= 3 gold tiles!
        if (poi.kind == PlayerTactics::StaticPoi::kGoldHint && richEnoughNoGoldScout) continue;
        // Skip digging across the map for extra Portals once we already own >= 2 Portals!
        if (poi.kind == PlayerTactics::StaticPoi::kPortal && ownedPortalsScout >= 2) continue;
        if (isPoiOnCooldown(poi, tick)) {
            hasCooldownPois = true;
            continue;
        }
        // v28.0 Phase F8 (#37): In normal matches too, once we own >= 1 Portal, skip enemy-half corner Portals
        // during opening (< 3000t) using fair briefingEnemyStarts!
        if (poi.kind == PlayerTactics::StaticPoi::kPortal && ownedPortalsScout >= 1 && tick < 3000u && !tactics->briefingEnemyStarts.empty()) {
            int dOwnSq = ((int) poi.x - (int) heart->x) * ((int) poi.x - (int) heart->x)
                         + ((int) poi.y - (int) heart->y) * ((int) poi.y - (int) heart->y);
            bool enemyHalfPortal = false;
            for (const auto &es : tactics->briefingEnemyStarts) {
                int dEnSq = ((int) poi.x - (int) es.heartX) * ((int) poi.x - (int) es.heartX)
                            + ((int) poi.y - (int) es.heartY) * ((int) poi.y - (int) es.heartY);
                if (dOwnSq > dEnSq + 100) {
                    enemyHalfPortal = true;
                    break;
                }
            }
            if (enemyHalfPortal) continue;
        }
        // During peace truce, skip POIs on another Keeper's half strictly using fair briefing/discovered enemy starts!
        if (truceActiveScout) {
            int dOwnSq = ((int) poi.x - (int) heart->x) * ((int) poi.x - (int) heart->x)
                         + ((int) poi.y - (int) heart->y) * ((int) poi.y - (int) heart->y);
            bool enemyHalfPoi = false;
            for (const PlayerTactics::BriefingEnemyStart &es : tactics->briefingEnemyStarts) {
                if (es.heartX == 0 && es.heartY == 0) continue;
                int dEnSq = ((int) poi.x - (int) es.heartX) * ((int) poi.x - (int) es.heartX)
                            + ((int) poi.y - (int) es.heartY) * ((int) poi.y - (int) es.heartY);
                if (dOwnSq + 80 >= dEnSq) {
                    enemyHalfPoi = true;
                    break;
                }
            }
            if (enemyHalfPoi) continue;
        }
        int weight = (poi.kind == PlayerTactics::StaticPoi::kPortal) ? 4000
                     : (poi.kind == PlayerTactics::StaticPoi::kManaVault) ? 3000
                     : (poi.kind == PlayerTactics::StaticPoi::kHeroPocket) ? ((tactics->archetype == PlayerTactics::KeeperArchetype::HeroCrusader) ? 3200 : 2400)
                     : (poi.kind == PlayerTactics::StaticPoi::kNeutralRoom) ? 2000 : 1000;
        int dx = (int) poi.x - (int) heart->x;
        int dy = (int) poi.y - (int) heart->y;
        int chebPoiS = std::max(std::abs(dx), std::abs(dy));
        // v31.0 Wave N2-4: Expand HeroPocket radius 32 -> 36 strictly when isHeroCapturePipelineReady!
        if (poi.kind == PlayerTactics::StaticPoi::kHeroPocket && chebPoiS > 36) continue;
        // v29.0 A16-57: In opening (<4500t), skip distant (>35 tiles) enemy-half ManaVaults & GoldHints
        // that cause 650x barrier cooldown=1200/3600/7200 loops, and reward ownHalf POIs (+400)!
        if (tick < 4500u && !poi.ownHalf
            && (poi.kind == PlayerTactics::StaticPoi::kManaVault || poi.kind == PlayerTactics::StaticPoi::kGoldHint)
            && chebPoiS > 35) {
            continue;
        }
        int objBoostS = (activeObjScout.horizon != 0u && poi.failCount == 0u
                         && std::abs((int) poi.x - (int) activeObjScout.x) <= 3
                         && std::abs((int) poi.y - (int) activeObjScout.y) <= 3)
                        ? 350 : 0;
        int prio = weight + (poi.ownHalf ? 400 : 0) + objBoostS - (dx * dx + dy * dy) - (int) poi.failCount * 400;

        int ins = std::min(candCount, 5);
        while (ins > 0 && prio > candidates[ins - 1].priority) {
            if (ins < 6) candidates[ins] = candidates[ins - 1];
            --ins;
        }
        if (candCount < 6 || ins < 5) {
            candidates[ins].poi = &poi;
            candidates[ins].targetX = (int) poi.x;
            candidates[ins].targetY = (int) poi.y;
            candidates[ins].kindName = (poi.kind == PlayerTactics::StaticPoi::kPortal) ? "Portal"
                                       : (poi.kind == PlayerTactics::StaticPoi::kManaVault) ? "ManaVault"
                                       : (poi.kind == PlayerTactics::StaticPoi::kHeroPocket) ? "HeroPocket"
                                       : (poi.kind == PlayerTactics::StaticPoi::kNeutralRoom) ? "NeutralRoom" : "GoldHint";
            candidates[ins].priority = prio;
            if (candCount < 6) ++candCount;
        }
    }

    if (candCount == 0) {
        int targetX = -1;
        int targetY = -1;
        const char *targetKind = nullptr;
        uint32_t bestAge = 0;
        bool hasSeenContact = false;
        for (int i = 0; i < 16; ++i) {
            const PlayerTactics::EnemyContactMemory &mem = tactics->enemyMemory[i];
            if (!mem.seen) continue;
            hasSeenContact = true;
            // v31.0 Wave N4-2: Honor empty-contact Sight backoff (1200 -> 2400 -> 4800t) to kill 97-100% QuietContact dupes!
            uint32_t emptyCd = computeEmptyContactSightBackoff(mem.emptySightStreak);
            if (emptyCd > 0u && mem.lastSightCheckedTick != 0u && tick >= mem.lastSightCheckedTick
                && (tick - mem.lastSightCheckedTick) < emptyCd) {
                continue;
            }
            if (mem.lastSightScoutTick != 0u && tick >= mem.lastSightScoutTick
                && (tick - mem.lastSightScoutTick) < 1200u) {
                continue;
            }
            uint32_t age = (tick >= mem.lastContactTick) ? (tick - mem.lastContactTick) : 0u;
            if (age >= 300u && age > bestAge && (mem.lastContactX || mem.lastContactY)) {
                bestAge = age;
                targetX = (int) mem.lastContactX;
                targetY = (int) mem.lastContactY;
                targetKind = "QuietContact";
            }
        }
        // v28.0 Phase F11 (#53): In briefing mode, if all POIs are barrier-blocked/cooled OR zero enemy
        // contacts exist yet, allow falling back into sector exploration so island/lava maps (Alcatraz,
        // Hopping, Pressure, Frosty's Lair) dig perimeter land routes & find bridge shores!
        bool allowBriefingSectorFallback = (!hasSeenContact || hasCooldownPois);
        if (targetX >= 0) {
            candidates[0].poi = nullptr;
            candidates[0].targetX = targetX;
            candidates[0].targetY = targetY;
            candidates[0].kindName = targetKind;
            candCount = 1;
        } else if (strictFogDeepExploration() && (!fairStaticMapBriefing() || allowBriefingSectorFallback)) {
            StrictFogTarget fogTargets[4];
            int fCount = collectStrictFogSectorTargets(cp, *tactics, 4, fogTargets);
            for (int fi = 0; fi < fCount && candCount < 4; ++fi) {
                candidates[candCount].poi = nullptr;
                candidates[candCount].targetX = fogTargets[fi].x;
                candidates[candCount].targetY = fogTargets[fi].y;
                candidates[candCount].kindName = fogTargets[fi].kindName;
                candidates[candCount].sectorIdx = fogTargets[fi].sectorIdx;
                ++candCount;
            }
        } else if (!fairStaticMapBriefing() || allowBriefingSectorFallback) {
            // Only fall back to blind radial "Sector" earth-digging when map briefing is OFF!
            // With Veteran Map Knowledge (fairStaticMapBriefing == true), every static Portal, Gold/Gem seam,
            // Mana Vault and Neutral Room is already in briefingPois — no useless random dirt corridors!
            static const int kSec[8][2] = {
                {1, 0}, {1, 1}, {0, 1}, {-1, 1},
                {-1, 0}, {-1, -1}, {0, -1}, {1, -1}
            };
            int baseSec = tactics->fairSightSectorIdx & 7;
            tactics->fairSightSectorIdx = (baseSec + 1) & 7;
            int stepDist = smartOperationalPlanner()
                           ? std::clamp(std::max(visW, visH) / 4, 18, 32)
                           : 18;
            // Generate up to 4 sector directions (prioritizing unexplored directions) so strict-fog
            // exploration does not stall on one map edge.
            for (int pass = 0; pass < 2 && candCount < 4; ++pass) {
                for (int si = 0; si < 8 && candCount < 4; ++si) {
                    int sec = (baseSec + si * 3) & 7;
                    if (tactics->scoutSectorCooldownUntil[sec] > tick) continue;
                    int sx = std::clamp((int) heart->x + kSec[sec][0] * stepDist, 2, std::max(3, visW - 3));
                    int sy = std::clamp((int) heart->y + kSec[sec][1] * stepDist, 2, std::max(3, visH - 3));
                    if (std::max(std::abs(sx - (int) heart->x), std::abs(sy - (int) heart->y)) < 4) continue;
                    bool alreadyExplored = isTileExplored(*tactics, sx, sy);
                    if ((pass == 0 && alreadyExplored) || (pass == 1 && !alreadyExplored)) continue;
                    bool dup = false;
                    for (int ci = 0; ci < candCount; ++ci) {
                        if (std::max(std::abs(candidates[ci].targetX - sx),
                                     std::abs(candidates[ci].targetY - sy)) <= 4) {
                            dup = true;
                            break;
                        }
                    }
                    if (dup) continue;
                    candidates[candCount].poi = nullptr;
                    candidates[candCount].targetX = sx;
                    candidates[candCount].targetY = sy;
                    candidates[candCount].kindName = "Sector";
                    candidates[candCount].sectorIdx = sec;
                    ++candCount;
                }
            }
        }
    }

    tactics->scoutingAttempted = true;
    tactics->lastScoutingTick = tick;
    // v29.0 Stage 2 (#36): Guard against candCount == 0 so SightOfEvil never casts at uninitialized (0,0)!
    if (candCount <= 0) return tendancySpeedLeft;

    // Option A: Honest Sight of Evil — routed through unified N4-1 tryCastFairSightOfEvil gate
    // (LRU SightIntelSlot[16] dedup + hornyBank + arbitrated reserve + synchronous harvestPostSightIntel!).
    int sightCd = scoutingSightCooldownTicks();
    if (!tactics->revealMapSpecialActive
        && cp->cplayer->fun_4BAFA0(kSpellSightOfEvil) == 3
        && (!tactics->fairSightAttempted || tick < tactics->lastFairSightTick
            || (int32_t) (tick - tactics->lastFairSightTick) >= sightCd)) {
        int sx = candidates[0].targetX;
        int sy = candidates[0].targetY;
        bool isQuietContact = (candidates[0].kindName && std::strcmp(candidates[0].kindName, "QuietContact") == 0);
        bool sightWorthwhile = !isGridCellVisible(visGrid, visW, visH, sx, sy)
                               && (isQuietContact || countUnexploredNear(*tactics, sx, sy, 4) >= 14);
        int mana = cp->cplayer->mana;
        int maxMana = std::max(1, cp->cplayer->maxMana);
        int scManaPct = std::clamp((int) ((int64_t) mana * 100 / maxMana), 0, 100);
        // v29.0 A16-28 + v31.0 N4-2: Align smart-scouting SightOfEvil with fair-sight-of-evil (15k floor & Sector >= 75% blind only!)
        bool isSectorScout = (candidates[0].kindName && std::strncmp(candidates[0].kindName, "Sector", 6) == 0);
        if (isSectorScout && (scManaPct < 75 || countSeenEnemyContacts(*tactics) > 0)) {
            sightWorthwhile = false;
        }
        int scContactIdx = -1;
        if (isQuietContact) {
            for (int ci = 0; ci < 16; ++ci) {
                const auto &cm = tactics->enemyMemory[ci];
                if (cm.seen && (int) cm.lastContactX == sx && (int) cm.lastContactY == sy) {
                    scContactIdx = ci;
                    break;
                }
            }
        }
        if (sightWorthwhile && scManaPct >= 25
            && tryCastFairSightOfEvil(cp, *tactics, sx, sy, candidates[0].kindName, tick, scContactIdx, false, false)) {
            recordFocusAction(*tactics, PlayerTactics::FocusKind::Scout, tick);
            aiLog("[smart_ai] smart-scouting: player=%d tick=%u sight-of-evil (%d,%d) target=%s",
                  (int) cp->cplayer->f0_tagId, tick, sx, sy, candidates[0].kindName);
            return (char) (tendancySpeedLeft - 1);
        }
    }

    // Option B: Pick an idle fast scout or spare imp if available.
    // Never pull Troll/BileDemon/Warlock/Mistress/Skeleton or creatures busy in Library/Workshop/CombatPit.
    int impCount = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
    bool hasRes = playerHasPendingResearch(cp);
    dk2::CCreature *bestScout = nullptr;
    int bestScoutScore = INT32_MIN;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!c->creatureData || c->f3C_health <= 0) continue;
        if (!c->_belongsTo((int16_t) cp->cplayer->f0_tagId)) continue;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
        if (c->isInBattleFlag != 0 || c->carryingId != 0 || c->draggingId != 0) continue;
        if ((c->stateFlags & 0x00208001u) != 0) continue;
        if (isCreatureInCombatPit(c)) continue;
        if (c->cstate.currentStateId == 0x4C || isUnconsciousBody(c)
            || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52) {
            continue;
        }
        if (creatureHealthPercent(c) < 80) continue;
        if (isWoundedRecoveryActive(cp, c)) continue;
        if (wasTagOnCooldown(tactics->scoutCooldowns, 8, c->f0_tagId, tick, 600u)) continue;

        bool worker = isWorker(c);
        if (worker && (impCount < 6 || c->cstate.sub_478A20() != 5)) continue;
        if (!worker) {
            if (!isFastScoutCreature(c)) continue;
            // v28.0 Phase F1 (#5): Don't hijack Firefly(12) for scouting when instantTrashMode wants to kick it!
            if (c->typeId == 12u && smartEarlyRosterSculpt()) {
                RoomInventory scInv;
                collectRoomInventory(cp, scInv);
                dk2::CRoom *gpS = nullptr;
                bool hasGpS = (cp->cplayer->findRoomOfType(CRoom_typeId_GuardPost, &gpS) != 0 && gpS && !gpS->destroyed);
                bool hasTechS = (scInv.library.rooms > 0 || scInv.workshop.rooms > 0 || scInv.training.rooms > 0
                                 || scInv.torture.rooms > 0 || hasGpS);
                int nonFillerS = 0;
                for (dk2::CCreature *cc : safeOwnedCreatures(cp->cplayer)) {
                    if (isLivingCombatCreature(cc) && cc->typeId != 7u && cc->typeId != 12u) ++nonFillerS;
                }
                if (hasTechS && nonFillerS >= 3) continue;
            }
            if (isValidRoomTag(c->roomId)) {
                const dk2::CRoom *r = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                if (r && (r->typeId == kRoomLibrary || r->typeId == kRoomWorkshop)) continue;
            }
            if (hasRes && creatureHasJob(c, 3u)) continue;
        }

        int score = worker ? 300 : 1000;
        if (c->cstate.sub_478A20() == 5) score += 200;
        if (!bestScout || score > bestScoutScore) {
            bestScout = c;
            bestScoutScore = score;
        }
    }

    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));

    uint16_t myTag = cp->cplayer->f0_tagId;
    int steps = 16;
    for (int ci = 0; ci < candCount; ++ci) {
        ScoutCandidate &cand = candidates[ci];
        int targetX = cand.targetX;
        int targetY = cand.targetY;
        const char *targetKind = cand.kindName;
        PlayerTactics::StaticPoi *selectedPoi = cand.poi;

        uint16_t dropX = 0;
        uint16_t dropY = 0;
        bool foundFrontier = false;
        for (int s = 0; s <= steps && !foundFrontier; ++s) {
            int px = targetX + (((int) heart->x - targetX) * s) / steps;
            int py = targetY + (((int) heart->y - targetY) * s) / steps;
            if (px < 1 || py < 1 || px >= visW - 1 || py >= visH - 1) continue;
            if (bestScout) {
                if (findValidDropTileAroundPoint(cp->world, myTag, bestScout,
                                                 (uint16_t) px, (uint16_t) py, 1, dropX, dropY)) {
                    // Strictly enforce own claimed & explored territory so Imps are never
                    // dropped onto unclaimed neutral dirt across the Fog of War.
                    dk2::MyMapElement *dme = cp->world->v_getMapElem((int) dropX, (int) dropY);
                    bool ownExplored = dme && ((dme->_playerIdFFF & 0x0FFFu) == myTag)
                                       && isTileExplored(*tactics, (int) dropX, (int) dropY);
                    if (ownExplored
                        && (!smartAntiStagnation()
                            || !isTileNearAnyHotPoint(dropX, dropY, hotPoints, hotCount, 4))) {
                        foundFrontier = true;
                    }
                }
            } else {
                for (int r = 0; r <= 1 && !foundFrontier; ++r) {
                    for (int dy = -r; dy <= r && !foundFrontier; ++dy) {
                        for (int dx = -r; dx <= r; ++dx) {
                            int fx = px + dx;
                            int fy = py + dy;
                            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) fx, (uint32_t) fy)) continue;
                            dk2::MyMapElement *fme = cp->world->v_getMapElem(fx, fy);
                            if (!fme || (fme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                            dk2::MyTerrainDataObj *ftd = cp->world->v_f70_508DD0_getTerrainDataObj(fme->arr6DA4A8_idx);
                            if (isTerrainWalkableFloor(ftd)) {
                                if (smartAntiStagnation()
                                    && isTileNearAnyHotPoint((uint16_t) fx, (uint16_t) fy, hotPoints, hotCount, 4)) {
                                    continue;
                                }
                                dropX = (uint16_t) fx;
                                dropY = (uint16_t) fy;
                                foundFrontier = true;
                                break;
                            }
                        }
                    }
                }
            }
        }
        if (!foundFrontier) continue;

        bool barrierAhead = hasExploredBarrier(cp->world, tactics, (int) dropX, (int) dropY, targetX, targetY);
        int deltaX = targetX - (int) dropX;
        int deltaY = targetY - (int) dropY;
        int chebDist = std::max(std::abs(deltaX), std::abs(deltaY));
        bool canBridge = playerCanBuildBridge(cp->cplayer);
        bool isGoldHintPoi = (selectedPoi && selectedPoi->kind == 4u);

        if (barrierAhead && (isGoldHintPoi || !canBridge)) {
            if (selectedPoi) {
                if (isGoldHintPoi && selectedPoi->failCount < 2u) {
                    selectedPoi->failCount = 2u;
                } else if (selectedPoi->failCount < 255u) {
                    ++selectedPoi->failCount;
                }
                uint32_t cd = computePoiBackoffTicks(selectedPoi->failCount);
                if (selectedPoi->kind == 1u || selectedPoi->kind == 2u || selectedPoi->kind == 3u) {
                    cd = std::min<uint32_t>(cd, 1200u);
                }
                selectedPoi->cooldownUntilTick = tick + cd;
                aiLog("[smart_ai] smart-scouting: player=%d tick=%u skipping barrier POI (%d,%d %s) cooldown=%u",
                      (int) myTag, tick, targetX, targetY, targetKind, cd);
            }
            continue;
        }

        bool pathBlocked = false;
        int probeSteps = std::min(5, chebDist);
        for (int ps = 1; ps <= probeSteps; ++ps) {
            int sx = (int) dropX + (deltaX * ps) / std::max(1, chebDist);
            int sy = (int) dropY + (deltaY * ps) / std::max(1, chebDist);
            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) sx, (uint32_t) sy)) {
                pathBlocked = true;
                break;
            }
            dk2::MyMapElement *sme = cp->world->v_getMapElem(sx, sy);
            dk2::MyTerrainDataObj *stdObj = sme ? cp->world->v_f70_508DD0_getTerrainDataObj(sme->arr6DA4A8_idx) : nullptr;
            if (!isTerrainWalkableFloor(stdObj)) {
                pathBlocked = true;
                break;
            }
        }

        if (pathBlocked) {
            // v26.0 Wave 4D (#32): Never bury Imps under extra scouting tunnels when already busy (>=8 dig tasks)
            // OR when cash-tight while a known gold vein/active mining exists! (Under strict-fog with 0 known
            // veins & <8 dig tasks, scouting continues cleanly to find new gold!)
            int curDigTasks = cp->cplayer->taskStack ? (int) cp->cplayer->taskStack->numberInTaskList[1] : 0;
            bool hasKnownOrActiveGold = (cp->goldDeposits[0].x != 0 || cp->goldDeposits[0].y != 0
                                         || (cp->cplayer->taskStack && cp->cplayer->taskStack->numberInTaskList[2] > 0));
            if (curDigTasks >= 8 || (hasKnownOrActiveGold && (tactics->paydayTight || cp->cplayer->money < 3000))) {
                continue;
            }
            int digX = -1;
            int digY = -1;
            int frontierDistSq = INT32_MAX;
            int corridorTiles = strictFogDeepExploration()
                                ? ((cp->cplayer->money < 3000 || tactics->goldStallRecoveries > 0) ? 8 : 6)
                                : 5;
            bool isHeroPocketDig = (selectedPoi && selectedPoi->kind == PlayerTactics::StaticPoi::kHeroPocket);
            int maxDevScout = isHeroPocketDig ? 10 : -1;
            int tagged = dispatchDigCorridorToward(cp, targetX, targetY, corridorTiles, digX, digY, frontierDistSq,
                                                   nullptr, false, maxDevScout, isHeroPocketDig);
            uint16_t clampedDist = (uint16_t) std::min(frontierDistSq, 0xFFFE);
            if (tagged > 0) {
                // v15.0 Phase 2 (Hotheart anti-stall): if a sector dig repeats twice with <=1 area growth,
                // put that sector on a 1200-tick cooldown and move to the next sector / bridge.
                if (!selectedPoi && cand.sectorIdx >= 0 && cand.sectorIdx < 8) {
                    int curArea = (int) cp->cplayer->dungeonArea;
                    if (tactics->lastScoutSectorIdx == (uint8_t) cand.sectorIdx
                        && tactics->lastScoutSectorArea >= 0
                        && curArea <= tactics->lastScoutSectorArea + 1) {
                        if (tactics->sameSectorZeroAreaStreak < 255u) ++tactics->sameSectorZeroAreaStreak;
                        if (tactics->sameSectorZeroAreaStreak >= 2u) {
                            tactics->scoutSectorCooldownUntil[cand.sectorIdx] = tick + 1200u;
                            tactics->sameSectorZeroAreaStreak = 0u;
                            tactics->lastScoutSectorIdx = 255u;
                            aiLog("[smart_ai] smart-scouting: player=%d tick=%u cooling stalled sector=%d for 1200t (area=%d)",
                                  (int) myTag, tick, cand.sectorIdx, curArea);
                            continue;
                        }
                    } else {
                        tactics->lastScoutSectorIdx = (uint8_t) cand.sectorIdx;
                        tactics->lastScoutSectorArea = curArea;
                        tactics->sameSectorZeroAreaStreak = 1u;
                    }
                }
                if (selectedPoi) {
                    if (selectedPoi->lastBestDistSq == 0xFFFFu || clampedDist < selectedPoi->lastBestDistSq) {
                        selectedPoi->lastBestDistSq = clampedDist;
                        selectedPoi->failCount = 0;
                    } else if (selectedPoi->failCount < 255) {
                        ++selectedPoi->failCount;
                    }
                }
                tactics->sameScoutDropStreak = 0;
                tactics->strictScoutRingStalls = 0;
                aiLog("[smart_ai] smart-scouting: player=%d tick=%u dig-corridor %d tile(s) at (%d,%d) toward (%d,%d %s)%s",
                      (int) myTag, tick, tagged, digX, digY, targetX, targetY, targetKind,
                      isHeroPocketDig ? " [N2-hero-breach-ready]" : "");
                return (char) (tendancySpeedLeft - 1);
            }

            if (!selectedPoi && cand.sectorIdx >= 0 && cand.sectorIdx < 8) {
                tactics->scoutSectorCooldownUntil[cand.sectorIdx] = tick + 1200u;
                aiLog("[smart_ai] smart-scouting: player=%d tick=%u cooling unreachable sector=%d for 1200t",
                      (int) myTag, tick, cand.sectorIdx);
            }
            if (selectedPoi) {
                bool progressed = (selectedPoi->lastBestDistSq == 0xFFFFu && clampedDist < 0xFFFEu)
                                  || (clampedDist < selectedPoi->lastBestDistSq);
                if (progressed) {
                    selectedPoi->lastBestDistSq = clampedDist;
                    selectedPoi->failCount = 0;
                    if (tactics->poiDigWaitX == (uint16_t) targetX && tactics->poiDigWaitY == (uint16_t) targetY) {
                        tactics->poiDigWaitStartTick = tick;
                    }
                    return tendancySpeedLeft;
                }
                // v29.0 A14-3: Do NOT slap a false 3600t blocked-POI ban on a nearby ManaVault/Portal/Gem
                // while active taskList[1] dig marks are already waiting for busy Imps (max wait 900t)!
                bool hasActiveCorridorDig = false;
                if (cp->cplayer->GetNumberOfCreaturesOfType(1u) > 0u && cp->cplayer->taskStack
                    && cp->cplayer->taskStack->numberInTaskList[1] > 0) {
                    int checkCx = (digX > 0 && digY > 0) ? digX : targetX;
                    int checkCy = (digX > 0 && digY > 0) ? digY : targetY;
                    for (int dy = -8; dy <= 8 && !hasActiveCorridorDig; ++dy) {
                        for (int dx = -8; dx <= 8; ++dx) {
                            if (hasTileDigTask(cp->cplayer, checkCx + dx, checkCy + dy)) {
                                hasActiveCorridorDig = true;
                                break;
                            }
                        }
                    }
                }
                if (hasActiveCorridorDig) {
                    if (tactics->poiDigWaitX != (uint16_t) targetX || tactics->poiDigWaitY != (uint16_t) targetY
                        || tactics->poiDigWaitStartTick == 0u || tick < tactics->poiDigWaitStartTick) {
                        tactics->poiDigWaitX = (uint16_t) targetX;
                        tactics->poiDigWaitY = (uint16_t) targetY;
                        tactics->poiDigWaitStartTick = tick;
                    }
                    if ((tick - tactics->poiDigWaitStartTick) < 900u) {
                        selectedPoi->cooldownUntilTick = tick + 180u;
                        continue;
                    }
                }
                if (selectedPoi->failCount < 255) ++selectedPoi->failCount;
                if (selectedPoi->failCount >= 2 || selectedPoi->lastBestDistSq != 0xFFFFu) {
                    uint32_t cd = computePoiBackoffTicks(selectedPoi->failCount);
                    // v29.0 A15+-7: Cap Portal(1) / NeutralRoom(2) / ManaVault(3) POI backoff at 1200t (never 3600t/7200t exile!)
                    if (selectedPoi->kind == 1u || selectedPoi->kind == 2u || selectedPoi->kind == 3u) {
                        cd = std::min<uint32_t>(cd, 1200u);
                    }
                    selectedPoi->cooldownUntilTick = tick + cd;
                    aiLog("[smart_ai] smart-scouting: player=%d tick=%u rotating blocked POI (%d,%d %s) cooldown=%u",
                          (int) myTag, tick, targetX, targetY, targetKind, cd);
                    continue;
                }
            }
            continue;
        }

        if (!bestScout) continue;
        if (isGoldHintPoi && !isWorker(bestScout) && chebDist > 8) {
            if (selectedPoi) {
                if (selectedPoi->failCount < 255) ++selectedPoi->failCount;
                selectedPoi->cooldownUntilTick = tick + computePoiBackoffTicks(selectedPoi->failCount);
            }
            continue;
        }

        if (dropX == tactics->lastScoutDropX && dropY == tactics->lastScoutDropY
            && targetX == (int) tactics->lastScoutTargetX && targetY == (int) tactics->lastScoutTargetY) {
            if (tactics->sameScoutDropStreak < 255) ++tactics->sameScoutDropStreak;
            if (tactics->sameScoutDropStreak >= 2) {
                uint32_t cd = 1200u;
                if (selectedPoi) {
                    if (selectedPoi->failCount < 255) ++selectedPoi->failCount;
                    cd = computePoiBackoffTicks(selectedPoi->failCount);
                    if (selectedPoi->kind == 1u || selectedPoi->kind == 2u || selectedPoi->kind == 3u) {
                        cd = std::min<uint32_t>(cd, 1200u);
                    }
                    selectedPoi->cooldownUntilTick = tick + cd;
                }
                tactics->sameScoutDropStreak = 0;
                aiLog("[smart_ai] smart-scouting: player=%d tick=%u rotating stalled drop frontier(%u,%u) target=(%d,%d %s) cooldown=%u",
                      (int) myTag, tick, (unsigned) dropX, (unsigned) dropY, targetX, targetY, targetKind, cd);
                continue;
            }
        } else {
            tactics->sameScoutDropStreak = 1;
            tactics->lastScoutDropX = dropX;
            tactics->lastScoutDropY = dropY;
            tactics->lastScoutTargetX = (uint16_t) targetX;
            tactics->lastScoutTargetY = (uint16_t) targetY;
        }

        bool moved = safeMoveCreatureToTile(cp, bestScout, dropX, dropY, "smart-scouting");
        recordTagCooldown(tactics->scoutCooldowns, 8, tactics->scoutCooldownNext, bestScout->f0_tagId, tick, moved);
        if (moved) {
            tactics->strictScoutRingStalls = 0;
            recordFocusAction(*tactics, PlayerTactics::FocusKind::Scout, tick);
            aiLog("[smart_ai] smart-scouting: player=%d tick=%u unit tag=%d(type=%u) -> frontier(%u,%u) target=(%d,%d %s)",
                  (int) myTag, tick, (int) bestScout->f0_tagId, (unsigned) bestScout->typeId,
                  (unsigned) dropX, (unsigned) dropY, targetX, targetY, targetKind);
            return (char) (tendancySpeedLeft - 1);
        }
    }
    if (strictFogDeepExploration() && !fairStaticMapBriefing() && candCount > 0 && !candidates[0].poi) {
        if (tactics->strictScoutRingStalls < 255u) ++tactics->strictScoutRingStalls;
        if (tactics->strictScoutRingStalls >= 1u) {
            tactics->strictScoutRing = (uint8_t) ((tactics->strictScoutRing + 1u) & 3u);
            tactics->strictScoutRingStalls = 0;
        }
    }
    return tendancySpeedLeft;
}

char patch::smart_ai::tickFortificationAlerts(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartChokepointDefense() || tendancySpeedLeft <= 0) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    uint16_t myTag = cp->cplayer->f0_tagId;

    // 1A: Reinforce owned doors that actually lost HP since last check or have visible enemies nearby.
    if (tick >= tactics->lastDoorAlertTick && (tick - tactics->lastDoorAlertTick) >= 90u) {
        int visW = 0;
        int visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

        PlayerTactics::TrackedDoorHealth newDoors[64] = {};
        int newDoorCount = 0;
        dk2::CDoor *alertDoor = nullptr;
        uint16_t alertDoorX = 0;
        uint16_t alertDoorY = 0;
        bool alertWasDrop = false;
        int alertBestHpPct = 101;

        uint16_t dTag = (uint16_t) cp->cplayer->ownedDoor_first;
        for (int guard = 0; guard < 128 && dTag > 0 && dTag < 4096; ++guard) {
            dk2::CDoor *door = (dk2::CDoor *) getSceneObjectSafe(dTag);
            if (!door) break;
            uint16_t nextTag = door->fC_playerNodeY;
            if (door->blueprint == 0 && door->typeData && door->f3C_health > 0) {
                int maxHp = std::max(1, (int) door->typeData->health);
                int curHp = door->f3C_health;
                if (newDoorCount < 64) {
                    newDoors[newDoorCount].tag = door->f0_tagId;
                    newDoors[newDoorCount].health = curHp;
                    ++newDoorCount;
                }
                bool foundPrev = false;
                int prevHp = curHp;
                for (int pi = 0; pi < tactics->trackedDoorCount; ++pi) {
                    if (tactics->trackedDoors[pi].tag == door->f0_tagId) {
                        foundPrev = true;
                        prevHp = tactics->trackedDoors[pi].health;
                        break;
                    }
                }
                bool hpDropped = (foundPrev && curHp < prevHp);
                bool damaged = (curHp < maxHp);
                if (hpDropped || damaged) {
                    uint16_t dx = (uint16_t) (door->f16_pos.x >> 12);
                    uint16_t dy = (uint16_t) (door->f16_pos.y >> 12);
                    bool enemyNear = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, (int) dx, (int) dy, 5) > 0;
                    if (hpDropped || enemyNear) {
                        int hpPct = (curHp * 100) / maxHp;
                        if (!alertDoor || (hpDropped && !alertWasDrop)
                            || (hpDropped == alertWasDrop && hpPct < alertBestHpPct)) {
                            alertDoor = door;
                            alertDoorX = dx;
                            alertDoorY = dy;
                            alertWasDrop = hpDropped;
                            alertBestHpPct = hpPct;
                        }
                    }
                }
            }
            if (nextTag == dTag) break;
            dTag = nextTag;
        }
        for (int i = 0; i < newDoorCount; ++i) {
            tactics->trackedDoors[i] = newDoors[i];
        }
        tactics->trackedDoorCount = newDoorCount;

        if (alertDoor && alertDoor->typeData) {
            // v26.0 Anti-Horny guard (unified helper): do NOT feed door-alert defenders into enemy Horned Reaper!
            bool reaperAtAlertDoor = false;
            if (!tactics->situation.heartInDanger) {
                int visW = 0, visH = 0;
                const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
                reaperAtAlertDoor = isVisibleEnemyReaperNear(cp, visGrid, visW, visH,
                                                             (int) alertDoorX, (int) alertDoorY, 8);
            }
            int reinforced = 0;
            for (int tries = 0; !reaperAtAlertDoor && tries < 2 && tendancySpeedLeft > 0; ++tries) {
                dk2::CCreature *bestDef = nullptr;
                int bestScore = INT32_MIN;
                for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                    if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
                    if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                    if ((c->stateFlags & 0x00208001u) != 0) continue;
                    if (isCreatureInCombatPit(c)) continue;
                    if (isProtectedResearcher(cp, c)) continue;  // 5th call site: never yank Library researcher!
                    if (c->cstate.currentStateId == 0x4C || isUnconsciousBody(c)
                        || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52) {
                        continue;
                    }
                    if (c->isInBattleFlag != 0 || creatureHealthPercent(c) < 40) continue;
                    if (isNearTile(c, alertDoorX, alertDoorY, 3)) continue;
                    if (isWoundedRecoveryActive(cp, c)) continue;
                    int score = creatureCombatScore(c) - distanceToThreatSq(c, alertDoorX, alertDoorY);
                    if (!bestDef || score > bestScore) {
                        bestDef = c;
                        bestScore = score;
                    }
                }
                if (!bestDef) break;
                uint16_t dropX = 0;
                uint16_t dropY = 0;
                if (!findValidDropTileAroundPoint(cp->world, myTag, bestDef, alertDoorX, alertDoorY, 2, dropX, dropY)) {
                    break;
                }
                if (safeMoveCreatureToTile(cp, bestDef, dropX, dropY, "chokepoint-door-defense")) {
                    invalidateTickCaches(cp);
                    ++reinforced;
                    --tendancySpeedLeft;
                } else {
                    break;
                }
            }
            if (reinforced > 0) {
                tactics->lastDoorAlertTick = tick;
                // v26.0 Wave 4H-A (#72): Anti-Possession door-sniping counter — if the attacked door is LOCKED
                // and 0 enemies are visible nearby (ranged sniper in fog!), cast SightOfEvil (if !hornyBank)
                // or unlock for a sally once >= 2 defenders are at the door (with tacticalDoorCooldowns guard!).
                if (alertWasDrop && alertDoor->doorLock != 0 && !reaperAtAlertDoor) {
                    int visWS = 0, visHS = 0;
                    const std::vector<uint8_t> &visS = getFairVisibilityGrid(cp, *tactics, 3, 5, visWS, visHS);
                    int visEnAtDoor = countFairEnemyCombatNearTile(cp, visS, visWS, visHS, (int) alertDoorX, (int) alertDoorY, 6);
                    if (visEnAtDoor == 0) {
                        bool castSight = false;
                        if (fairSightOfEvil() && cp->cplayer->mana >= 20000 && tendancySpeedLeft > 0
                            && tryCastFairSightOfEvil(cp, *tactics, (int) alertDoorX, (int) alertDoorY,
                                                      "DoorSniper", tick, -1, true, false)) {
                            --tendancySpeedLeft;
                            castSight = true;
                            aiLog("[smart_ai] fair-sight-of-evil: player=%d tick=%u scouted (%u,%u) kind=DoorSniper val=165",
                                  (int) myTag, tick, (unsigned) alertDoorX, (unsigned) alertDoorY);
                        }
                        if (!castSight && countOwnCombatNearTile(cp, (int) alertDoorX, (int) alertDoorY, 5) >= 2
                            && !wasTagOnCooldown(tactics->tacticalDoorCooldowns, 16, alertDoor->f0_tagId, tick, 80u)) {
                            alertDoor->sub_4A6800(0);
                            recordTagCooldown(tactics->tacticalDoorCooldowns, 16,
                                              tactics->tacticalDoorCooldownNext, alertDoor->f0_tagId, tick, true);
                        }
                    }
                }
                aiLog("[smart_ai] smart-chokepoint-defense: player=%d tick=%u reinforced attacked door "
                      "tag=%u(%s) at (%u,%u) hp=%d/%u sent=%d",
                      (int) myTag, tick, (unsigned) alertDoor->f0_tagId,
                      doorTypeName((int) alertDoor->typeId),
                      (unsigned) alertDoorX, (unsigned) alertDoorY,
                      alertDoor->f3C_health, (unsigned) alertDoor->typeData->health, reinforced);
                return tendancySpeedLeft;
            }
        }
    }

    // 1B: React to triggered or being-disarmed traps on key approaches.
    if (smartTopologyFortify() && tendancySpeedLeft > 0
        && (tactics->lastTrapAlertTick == 0u || tick < tactics->lastTrapAlertTick
            || (tick - tactics->lastTrapAlertTick) >= 120u)) {
        uint16_t tTag = (uint16_t) cp->cplayer->ownedTrap_first;
        for (int guard = 0; guard < 128 && tTag > 0 && tTag < 4096; ++guard) {
            dk2::CTrap *trap = (dk2::CTrap *) getSceneObjectSafe(tTag);
            if (!trap) break;
            uint16_t nextTag = trap->fC_playerNodeY;
            if (trap->f3C_health > 0 && (trap->triggeringCreature != 0 || trap->beingDisarmed != 0)) {
                uint16_t trapX = (uint16_t) (trap->f16_pos.x >> 12);
                uint16_t trapY = (uint16_t) (trap->f16_pos.y >> 12);
                bool urgent = (trap->beingDisarmed != 0);
                if (!urgent) {
                    for (const PlayerTactics::ChokepointTile &cpTile : tactics->chokepoints) {
                        if ((cpTile.role == 1 || cpTile.role == 2)
                            && std::max(std::abs((int) cpTile.x - (int) trapX),
                                        std::abs((int) cpTile.y - (int) trapY)) <= 4) {
                            urgent = true;
                            break;
                        }
                    }
                }
                if (urgent) {
                    // v26.0 Anti-Horny guard (unified helper): do NOT feed trap-alert defenders into enemy Horned Reaper!
                    bool reaperAtTrap = false;
                    if (!tactics->situation.heartInDanger) {
                        int visW = 0, visH = 0;
                        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
                        reaperAtTrap = isVisibleEnemyReaperNear(cp, visGrid, visW, visH,
                                                                (int) trapX, (int) trapY, 8);
                    }
                    dk2::CCreature *bestDef = nullptr;
                    int bestScore = INT32_MIN;
                    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                        if (reaperAtTrap) break;
                        if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
                        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                        if ((c->stateFlags & 0x00208001u) != 0) continue;
                        if (isCreatureInCombatPit(c)) continue;
                        if (isProtectedResearcher(cp, c)) continue;
                        if (c->cstate.currentStateId == 0x4C || isUnconsciousBody(c)
                            || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52) {
                            continue;
                        }
                        if (c->isInBattleFlag != 0 || creatureHealthPercent(c) < 50) continue;
                        if (isNearTile(c, trapX, trapY, 4)) continue;
                        if (isWoundedRecoveryActive(cp, c)) continue;
                        int score = creatureCombatScore(c) - distanceToThreatSq(c, trapX, trapY);
                        if (!bestDef || score > bestScore) {
                            bestDef = c;
                            bestScore = score;
                        }
                    }
                    uint16_t dropX = 0;
                    uint16_t dropY = 0;
                    if (bestDef && findValidDropTileAroundPoint(cp->world, myTag, bestDef, trapX, trapY, 2, dropX, dropY)
                        && safeMoveCreatureToTile(cp, bestDef, dropX, dropY, "topology-trap-alert")) {
                        invalidateTickCaches(cp);
                        tactics->lastTrapAlertTick = tick;
                        --tendancySpeedLeft;
                        aiLog("[smart_ai] smart-topology-fortify: trap-alert player=%d tick=%u trap=%u(%s) "
                              "at=(%u,%u) disarmed=%u trig=%u -> sent tag=%d to (%u,%u)",
                              (int) myTag, tick, (unsigned) trap->f0_tagId,
                              trapTypeName((int) trap->typeId),
                              (unsigned) trapX, (unsigned) trapY,
                              (unsigned) trap->beingDisarmed, (unsigned) trap->triggeringCreature,
                              bestDef->f0_tagId, (unsigned) dropX, (unsigned) dropY);
                        if (aiTelemetrySnapshots()) {
                            char chosenBuf[64];
                            snprintf(chosenBuf, sizeof(chosenBuf), "AlertTrap%s->tag%d",
                                     trapTypeName((int) trap->typeId), bestDef->f0_tagId);
                            char rBuf[96];
                            snprintf(rBuf, sizeof(rBuf), "disarmed=%u trig=%u",
                                     (unsigned) trap->beingDisarmed, (unsigned) trap->triggeringCreature);
                            logAiDecision(cp, tactics, tick, "fortify", chosenBuf, "IgnoreAlert", rBuf);
                        }
                        return tendancySpeedLeft;
                    }
                }
            }
            if (nextTag == tTag) break;
            tTag = nextTag;
        }
    }

    return tendancySpeedLeft;
}

char patch::smart_ai::tickSmartChokepointDefense(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartChokepointDefense() || tendancySpeedLeft <= 0) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;
    runStaticMapBriefing(cp, *tactics);

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.chokepointInitLogged) {
        g_aiState.chokepointInitLogged = true;
        aiLog("[smart_ai] smart-chokepoint-defense enabled: interval=%d maxDoors=%d maxTraps=%d",
              chokepointIntervalTicks(), chokepointMaxDoors(), chokepointMaxTraps());
    }
    if (smartTopologyFortify() && !g_aiState.topologyFortifyInitLogged) {
        g_aiState.topologyFortifyInitLogged = true;
        aiLog("[smart_ai] smart-topology-fortify enabled: role-scored doors/traps, corridor-run Boulder check, Workshop discipline");
    }
    uint16_t myTag = cp->cplayer->f0_tagId;

    // Priority 2: Build doors & traps on detected chokepoints when Workshop/budget allow.
    int interval = chokepointIntervalTicks();
    if (tactics->chokeAttempted && tick >= tactics->lastChokeTick
        && (int32_t) (tick - tactics->lastChokeTick) < interval) {
        return tendancySpeedLeft;
    }
    if (tactics->situation.heartInDanger) {
        return tendancySpeedLeft;
    }
    // v18.5: Do not freeze ALL Workshop fortifications during distant mid-map skirmishes;
    // collect active hot combat points and only skip blueprints within radius 6 of live fighting!
    bool combatNow = hasRealCombatImpl(cp);
    HotPoint hotPoints[24];
    int hotCount = combatNow ? collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0]))) : 0;
    auto isFortTileSafe = [&](int tx, int ty) -> bool {
        if (hotCount <= 0) return true;
        return !isTileNearAnyHotPoint((uint16_t) tx, (uint16_t) ty, hotPoints, hotCount, 6);
    };

    tactics->chokeAttempted = true;
    tactics->lastChokeTick = tick;

    refreshChokepoints(cp, *tactics, tick);

    dk2::CRoom *workshop = nullptr;
    if (cp->cplayer->findRoomOfType(CRoom_typeId_Workshop, &workshop) == 0 || !workshop || workshop->destroyed) {
        return tendancySpeedLeft;
    }
    int mfgQueue = (int) cp->cplayer->manufactures.numberOfUsedItems;
    if (mfgQueue >= 8) return tendancySpeedLeft;

    // v30.0 E3-6 (S8-03): Do NOT early-return when chokepoints.empty() — open/pre-dug maps still need
    // Heart Killbox, Frontline Turrets, Heart-Perimeter & Fire-Zone Batteries (chokepoint loops safely no-op)!
    PlayerEconomyStats stats = computePlayerEconomyStats(cp->world, cp->cplayer);
    bool topoMode = smartTopologyFortify();
    if (topoMode && mfgQueue >= 4 && stats.manufacturingCount == 0) {
        if (shouldLogThrottled(tactics->chokeLogSet, tactics->lastChokeLogTick, tick, 600u)) {
            aiLog("[smart_ai] smart-topology-fortify: player=%d tick=%u fortify-skip reason=workshop-idle-backlog queue=%d",
                  (int) myTag, tick, mfgQueue);
        }
        return tendancySpeedLeft;
    }

    int protectedReserve = smartMacroStrategy()
                           ? std::max(tactics->paydayProtectedBuffer, smartProactiveStrategy() ? tactics->proactiveGoldBuffer : 0)
                           : (smartProactiveStrategy() ? tactics->proactiveGoldBuffer : 0);
    if (smartPaydayRoomBudget() && stats.totalWage > 0) {
        protectedReserve = computePaydayCushion(stats.totalWage, stats.ticksToPayday,
                                                protectedReserve, 0, false, true);
    }
    // v27.0 Wave 1: DarkInquisitor must build CombatPit (or Training) & core >=6 army BEFORE freezing 13,500g
    // for TortureRoom (fixes avgLv 1.31 / 20% WR on DarkInquisitor in 50-match v26.0 baseline!).
    RoomInventory fortInv;
    collectRoomInventory(cp, fortInv);
    bool inquisitorTortureHold = (tactics->archetype == PlayerTactics::KeeperArchetype::DarkInquisitor
                                  && fortInv.prison.rooms > 0 && fortInv.torture.rooms == 0
                                  && (fortInv.combatPit.rooms > 0 || fortInv.training.rooms > 0)
                                  && stats.combatCount >= 6
                                  && cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) == 3
                                  && !isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom)
                                  && (!enableDoors() || stats.doorCount >= 2) && cp->cplayer->money < 14000);
    if (inquisitorTortureHold) {
        protectedReserve = std::max(protectedReserve, 13500);
    }
    int spendableGold = cp->cplayer->money - protectedReserve - 800;
    // v26.0 Wave 4H-B (#73): 2-level soft paydayTight guard — when Payday is > 450 ticks away and we hold
    // >= 2,500g, allow up to 1,500g for cheap flank doors/traps (stops 0-fortification naked bases while
    // NEVER draining cash right before Payday or overriding inquisitorTortureHold!).
    bool softFlankFortBudget = false;
    if (spendableGold <= 0 && !inquisitorTortureHold
        && stats.ticksToPayday > 450 && cp->cplayer->money >= 2500
        && ((enableDoors() && stats.doorCount < 2) || (enableTraps() && stats.trapCount < 3))) {
        spendableGold = 1500;
        softFlankFortBudget = true;
    }
    if (spendableGold <= 0) return tendancySpeedLeft;

    bool ecoConstrained = topoMode && ((spendableGold < 2500)
                                       || (smartTacticalPatterns()
                                           && (tactics->activePattern == PlayerTactics::TacticalPattern::ResourcePush
                                               || tactics->activePattern == PlayerTactics::TacticalPattern::RegroupRecover)));
    if (ecoConstrained && mfgQueue >= 2) {
        return tendancySpeedLeft;
    }

    // Count & check existing door locations.
    auto hasDoorNear = [&](int tx, int ty, int radius) {
        uint16_t dTag = (uint16_t) cp->cplayer->ownedDoor_first;
        for (int guard = 0; guard < 128 && dTag > 0 && dTag < 4096; ++guard) {
            dk2::CDoor *d = (dk2::CDoor *) getSceneObjectSafe(dTag);
            if (!d) break;
            if (d->f3C_health > 0) {
                int dx = (int) (d->f16_pos.x >> 12) - tx;
                int dy = (int) (d->f16_pos.y >> 12) - ty;
                if (std::max(std::abs(dx), std::abs(dy)) <= radius) return true;
            }
            if (d->fC_playerNodeY == dTag) break;
            dTag = d->fC_playerNodeY;
        }
        return false;
    };
    auto hasTrapNear = [&](int tx, int ty, int radius, int filterTypeId) {
        uint16_t tTag = (uint16_t) cp->cplayer->ownedTrap_first;
        for (int guard = 0; guard < 128 && tTag > 0 && tTag < 4096; ++guard) {
            dk2::CTrap *t = (dk2::CTrap *) getSceneObjectSafe(tTag);
            if (!t) break;
            if (t->f3C_health > 0 && (filterTypeId <= 0 || (int) t->typeId == filterTypeId)) {
                int dx = (int) (t->f16_pos.x >> 12) - tx;
                int dy = (int) (t->f16_pos.y >> 12) - ty;
                if (std::max(std::abs(dx), std::abs(dy)) <= radius) return true;
            }
            if (t->fC_playerNodeY == tTag) break;
            tTag = t->fC_playerNodeY;
        }
        return false;
    };

    // 2A. Place Door on best chokepoint using topology & budget scoring.
    // v13.7: When smart-trap-chains is enabled and we already have >= 2 doors while traps lag
    // behind (traps < doors * 2), defer new doors for one cycle so Step 2B places traps too.
    int effectiveMaxTrapsForDoorInterleave = chokepointMaxTraps();
    if (smartTrapChains() && smartBreachDetection()
        && (tactics->chokepoints.size() >= 4u || tactics->wideBreachCount > 0)) {
        effectiveMaxTrapsForDoorInterleave = std::min(16, effectiveMaxTrapsForDoorInterleave + 4);
    }
    bool deferDoorForTraps = enableTraps() && smartTrapChains()
                             && stats.doorCount >= 2
                             && stats.trapCount < std::min(effectiveMaxTrapsForDoorInterleave, stats.doorCount * 2);
    int effectiveMaxDoors = enableDoors()
                            ? (chokepointMaxDoors() + ((tactics->synergy.bastionWeight >= 55) ? 2 : 0))
                            : 0;
    if (!deferDoorForTraps && stats.doorCount < effectiveMaxDoors) {
        int doorTypesCount = cp->world->v_getAvailableDoorsCount();
        if (topoMode) {
            int bestDoorScore = INT32_MIN;
            int bestDoorType = 0;
            int bestDoorCost = 0;
            int secondDoorType = 0;
            const PlayerTactics::ChokepointTile *bestChoke = nullptr;

            for (const PlayerTactics::ChokepointTile &cpTile : tactics->chokepoints) {
                if (ecoConstrained && !softFlankFortBudget && cpTile.role != 1 && cpTile.role != 2
                    && !(stats.doorCount >= 2 && (cpTile.role == 0 || cpTile.role == 3))) continue;
                if (!isFortTileSafe((int) cpTile.x, (int) cpTile.y)) continue;
                if (hasDoorNear((int) cpTile.x, (int) cpTile.y, 2)) continue;

                for (int dt = 1; dt <= std::min(6, doorTypesCount); ++dt) {
                    if (cp->cplayer->fun_4BACD0((uint8_t) dt) != 3) continue;
                    dk2::MyDoorDataObj *ddata = cp->world->v_f138_getMyDoorDataObj((uint8_t) dt);
                    if (!ddata) continue;
                    int cost = (int) (uint16_t) ddata->f8F;
                    if (cost > spendableGold) continue;
                    int flag = (ddata->f8B & 0x40) ? 1 : 0;
                    if (!cp->world->v_sub_5093E0((int) cpTile.x, (int) cpTile.y, (int16_t) myTag, flag)) continue;

                    int score = (int) ddata->health / 3 + cost / 12;
                    score += (cpTile.role == 1) ? 180 : (cpTile.role == 2) ? 140 : (cpTile.role == 3) ? 80 : 20;
                    // v27.0 Wave 2 Heart Killbox: Prioritize Magic (4) / Steel (2) Door on MainHeartApproach
                    // within dist <= 10 of Heart so every Keeper seals the mandatory Heart killbox!
                    if (cpTile.role == 1 && (dt == 4 || dt == 2)) {
                        dk2::Pos2us *kbHeart = cp->cplayer->getDungeonHeartPosition();
                        if (kbHeart) {
                            int hd = std::max(std::abs((int) cpTile.x - (int) kbHeart->x),
                                              std::abs((int) cpTile.y - (int) kbHeart->y));
                            if (hd <= 10) score += (stats.doorCount < 2) ? 240 : 140;
                        }
                    }
                    // v26.0 Wave 4H-B (#67): Reserve ~25-30% fortification quota for FlankPath (0) /
                    // NarrowBottleneck (3) once MainHeartApproach has >= 2 doors so flank tunnels stay sealed!
                    if (stats.doorCount >= 2 && (cpTile.role == 0 || cpTile.role == 3)) {
                        score += 170;
                    }
                    // v26.0 (#12b): Never waste a MainHeartApproach / PrimaryChoke slot on a fragile Barricade (5)
                    // when Steel (2), Braced (3) or Magic (4) Door is unlocked and affordable!
                    if (dt == 5 && (cpTile.role == 1 || cpTile.role == 2) && spendableGold >= 1500
                        && (cp->cplayer->fun_4BACD0(2u) == 3 || cp->cplayer->fun_4BACD0(4u) == 3
                            || cp->cplayer->fun_4BACD0(3u) == 3)) {
                        continue;
                    }
                    if (dt == 5) {
                        score += (cpTile.role == 0) ? 60 : -400;
                    } else if (cpTile.role == 1 || cpTile.role == 2) {
                        if (dt == 4) score += 220 + (tactics->synergy.bastionWeight >= 55 ? 110 : 0);
                        else if (dt == 2) score += 180 + (tactics->synergy.bastionWeight >= 55 ? 90 : 0);
                        else if (dt == 3) score += 90;
                        else if (dt == 1 && spendableGold >= 2500) score -= 80;
                    } else {
                        if (dt == 3) score += 120;
                        else if (dt == 1 || dt == 6) score += 90;
                    }
                    if (ecoConstrained && dt == 4) score -= 90;
                    if (smartTacticalPatterns()
                        && (tactics->styleBias == PlayerTactics::StyleBias::Fortress
                            || tactics->activePattern == PlayerTactics::TacticalPattern::ChokeControl)
                        && (dt == 2 || dt == 4)) {
                        score += 40;
                    }
                    if (fairOpponentProfiling()) {
                        if ((tactics->opponentProfile == PlayerTactics::OpponentProfile::FlankTunneler
                             || tactics->opponentProfile == PlayerTactics::OpponentProfile::EarlyRaider)
                            && cpTile.role == 0 && (dt == 3 || dt == 1)) {
                            score += 80;
                        } else if (tactics->opponentProfile == PlayerTactics::OpponentProfile::HeavySiege
                                   && (dt == 2 || dt == 4)) {
                            score += 70;
                        }
                    }
                    // v28.0 Phase E (E5): Strongly reward doors framed by Impenetrable Rock or Reinforced Wall
                    // (cannot be trivially dug around through soft Dirt!).
                    {
                        auto isHardWall = [&](int wx, int wy) -> bool {
                            dk2::MyMapElement *wme = cp->world->v_getMapElem(wx, wy);
                            return wme && (wme->arr6DA4A8_idx == kTerrainImpenetrableRock
                                           || wme->arr6DA4A8_idx == kTerrainReinforcedWall);
                        };
                        bool hardNS = isHardWall((int) cpTile.x, (int) cpTile.y - 1)
                                      && isHardWall((int) cpTile.x, (int) cpTile.y + 1);
                        bool hardWE = isHardWall((int) cpTile.x - 1, (int) cpTile.y)
                                      && isHardWall((int) cpTile.x + 1, (int) cpTile.y);
                        if (hardNS || hardWE) score += 110;
                    }
                    if (score > bestDoorScore) {
                        if (bestDoorType > 0 && dt != bestDoorType) secondDoorType = bestDoorType;
                        bestDoorScore = score;
                        bestDoorType = dt;
                        bestDoorCost = cost;
                        bestChoke = &cpTile;
                    }
                }
            }
            if (bestDoorType > 0 && bestChoke
                && cp->cplayer->sub_4C33B0((int) bestChoke->x, (int) bestChoke->y, bestDoorType)) {
                invalidateTickCaches(cp);
                ++tactics->outcome.fortifyPlacedWindow;
                aiLog("[smart_ai] smart-chokepoint-defense: player=%d tick=%u placed door type=%d(%s) "
                      "role=%s cost=%d score=%d at (%u,%u) totalDoors=%d",
                      (int) myTag, tick, bestDoorType, doorTypeName(bestDoorType),
                      chokeRoleName(bestChoke->role), bestDoorCost, bestDoorScore,
                      (unsigned) bestChoke->x, (unsigned) bestChoke->y, stats.doorCount + 1);
                if (aiTelemetrySnapshots()) {
                    char chosenBuf[64];
                    snprintf(chosenBuf, sizeof(chosenBuf), "Door:%s(%u,%u)",
                             doorTypeName(bestDoorType), (unsigned) bestChoke->x, (unsigned) bestChoke->y);
                    char altBuf[64];
                    snprintf(altBuf, sizeof(altBuf), "%s|Skip",
                             secondDoorType > 0 ? doorTypeName(secondDoorType) : "Wait");
                    char rBuf[96];
                    snprintf(rBuf, sizeof(rBuf), "role=%s cost=%d q=%d",
                             chokeRoleName(bestChoke->role), bestDoorCost, mfgQueue);
                    logAiDecision(cp, tactics, tick, "fortify", chosenBuf, altBuf, rBuf);
                }
                return (char) (tendancySpeedLeft - 1);
            }
        } else {
            int bestDoorType = 0;
            int bestDoorScore = -1;
            int bestDoorFlag = 0;
            int bestDoorCost = 0;
            for (int dt = 1; dt <= std::min(6, doorTypesCount); ++dt) {
                if (cp->cplayer->fun_4BACD0((uint8_t) dt) != 3) continue;
                dk2::MyDoorDataObj *ddata = cp->world->v_f138_getMyDoorDataObj((uint8_t) dt);
                if (!ddata) continue;
                int cost = (int) (uint16_t) ddata->f8F;
                if (cost > spendableGold) continue;
                int score = (int) ddata->health + cost / 10;
                if (score > bestDoorScore) {
                    bestDoorScore = score;
                    bestDoorType = dt;
                    bestDoorCost = cost;
                    bestDoorFlag = (ddata->f8B & 0x40) ? 1 : 0;
                }
            }
            if (bestDoorType > 0) {
                for (const PlayerTactics::ChokepointTile &cpTile : tactics->chokepoints) {
                    if (!isFortTileSafe((int) cpTile.x, (int) cpTile.y)) continue;
                    if (hasDoorNear((int) cpTile.x, (int) cpTile.y, 2)) continue;
                    if (!cp->world->v_sub_5093E0((int) cpTile.x, (int) cpTile.y, (int16_t) myTag, bestDoorFlag)) continue;
                    if (cp->cplayer->sub_4C33B0((int) cpTile.x, (int) cpTile.y, bestDoorType)) {
                        invalidateTickCaches(cp);
                        aiLog("[smart_ai] smart-chokepoint-defense: player=%d tick=%u placed door type=%d "
                              "cost=%d at (%u,%u) totalDoors=%d",
                              (int) myTag, tick, bestDoorType, bestDoorCost,
                              (unsigned) cpTile.x, (unsigned) cpTile.y, stats.doorCount + 1);
                        return (char) (tendancySpeedLeft - 1);
                    }
                }
            }
        }
    }

    // 2B. Place defensive Trap on or adjacent to prioritized chokepoint/door
    //     (with v13.5 smart-trap-chains + v15.6 Wide Open Fire-Zone Sentry/Lightning Batteries
    //      & anti-spam Fear Trap spacing!).
    //     v27.0 Audit Fix (3.1): Require Library + working 4x4 CombatPit (>=16 slabs) — NEVER block traps &
    //     Heart Killbox permanently just because TortureRoom isn't built or CombatPit is 4x4 against a wall!
    RoomInventory trapInv;
    collectRoomInventory(cp, trapInv);
    bool coreRoomsReadyForTraps = (trapInv.library.rooms > 0
                                   && (trapInv.combatPit.slabs >= 16
                                       || isRoomBuildDisabled(cp, CRoom_typeId_CombatPit)
                                       || cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) != 3));
    bool urgentThreatForTraps = (countSeenEnemyContacts(*tactics) > 0 && hasRealCombatImpl(cp));
    bool allowTrapsNow = coreRoomsReadyForTraps || urgentThreatForTraps || (cp->cplayer->money >= 18000);
    int effectiveMaxTraps = chokepointMaxTraps();
    bool heartTurretsOnly = !enableTraps();
    int trapManaPct = (cp->cplayer->maxMana > 0)
                      ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana), 0, 100)
                      : 100;
    // v31.0 Wave E12-3 (Variant C Adaptive Traps Without Doors): Allow up to +3 narrow-choke traps
    // (total base cap 7-8) once economy/temple/mana are healthy, mfgQueue == 0 & !isHornyManaBankingActive!
    int hCap = (cp->cplayer->money >= 20000 || tactics->situation.heartInDanger) ? 5 : 4;
    bool allowAdaptiveChokeTraps = (!enableDoors()
                                    && tick >= 4000u
                                    && (trapInv.temple.rooms > 0 || cp->cplayer->money >= 30000 || tactics->hasSafeGem)
                                    && mfgQueue == 0
                                    && !tactics->paydayTight
                                    && trapManaPct >= 30
                                    && !isHornyManaBankingActive(cp, tactics, tick));
    if (!allowTrapsNow) {
        effectiveMaxTraps = 0;
    } else if (heartTurretsOnly) {
        int totalCapC = hCap + (allowAdaptiveChokeTraps ? 3 : 0);
        effectiveMaxTraps = (cp->cplayer->money >= 12000 || tactics->situation.heartInDanger)
                            ? std::min(totalCapC, chokepointMaxTraps()) : 0;
    } else {
        if (smartTrapChains() && smartBreachDetection()
            && (tactics->chokepoints.size() >= 4u || tactics->wideBreachCount > 0)) {
            effectiveMaxTraps = std::min(16, effectiveMaxTraps + 4);
        }
        if (smartTrapChains() && spendableGold >= 6000
            && (tactics->wideBreachCount > 0 || stats.dungeonArea >= 200)) {
            effectiveMaxTraps = std::min(20, effectiveMaxTraps + 4);
        }
    }
    if (stats.trapCount < effectiveMaxTraps) {
        int trapTypesCount = cp->world->v_getAvailableTrapsCount();
        int netMana = playerNetManaPerSecond(cp);
        bool trapChains = smartTrapChains();
        int ownedFearTraps = 0;
        int ownedBoulders = 0;
        int ownedSentries = 0;
        int ownedLightnings = 0;
        int ownedJackInBoxes = 0;
        int ownedFreezes = 0;
        int ownedHeartTraps = 0;
        int ownedHeartSentries = 0;
        int ownedHeartFears = 0;
        int ownedHeartLightnings = 0;
        int ownedHeartFreezes = 0;
        int ownedChokeTraps = 0;
        dk2::Pos2us *htpOwn = cp->cplayer->getDungeonHeartPosition();
        {
            uint16_t ftTag = (uint16_t) cp->cplayer->ownedTrap_first;
            for (int guard = 0; guard < 128 && ftTag > 0 && ftTag < 4096; ++guard) {
                dk2::CTrap *t = (dk2::CTrap *) getSceneObjectSafe(ftTag);
                if (!t) break;
                if (t->f3C_health > 0) {
                    if (t->typeId == 8) ++ownedFearTraps;
                    else if (t->typeId == 2) ++ownedBoulders;
                    else if (t->typeId == 3) ++ownedSentries;
                    else if (t->typeId == 6) ++ownedLightnings;
                    else if (t->typeId == 7) ++ownedFreezes;
                    else if (t->typeId == 16) ++ownedJackInBoxes;
                    int trx = (int) (t->f16_pos.x >> 12);
                    int try_ = (int) (t->f16_pos.y >> 12);
                    bool inHeartBox = (htpOwn && std::max(std::abs(trx - (int) htpOwn->x), std::abs(try_ - (int) htpOwn->y)) <= 7);
                    if (inHeartBox) {
                        ++ownedHeartTraps;
                        if (t->typeId == 3) ++ownedHeartSentries;
                        else if (t->typeId == 8) ++ownedHeartFears;
                        else if (t->typeId == 6) ++ownedHeartLightnings;
                        else if (t->typeId == 7) ++ownedHeartFreezes;
                    } else {
                        ++ownedChokeTraps;
                    }
                }
                if (t->fC_playerNodeY == ftTag) break;
                ftTag = t->fC_playerNodeY;
            }
        }
        (void) ownedFreezes;
        auto countTrapsNear = [&](int tx, int ty, int radius) {
            int cnt = 0;
            uint16_t tTag = (uint16_t) cp->cplayer->ownedTrap_first;
            for (int guard = 0; guard < 128 && tTag > 0 && tTag < 4096; ++guard) {
                dk2::CTrap *t = (dk2::CTrap *) getSceneObjectSafe(tTag);
                if (!t) break;
                if (t->f3C_health > 0) {
                    int dx = (int) (t->f16_pos.x >> 12) - tx;
                    int dy = (int) (t->f16_pos.y >> 12) - ty;
                    if (std::max(std::abs(dx), std::abs(dy)) <= radius) ++cnt;
                }
                if (t->fC_playerNodeY == tTag) break;
                tTag = t->fC_playerNodeY;
            }
            return cnt;
        };
        if (topoMode) {
            int bestTrapScore = INT32_MIN;
            int bestTrapType = 0;
            int bestTrapCost = 0;
            int bestTx = -1;
            int bestTy = -1;
            int secondTrapType = 0;
            uint8_t bestRole = 0;
            bool bestIsChokeE12 = false;
            bool bestIsKillboxE12 = false;
            // v29.0 Stage 1 (#40): Build room footprint reservation table once so Heart turrets never
            // block expanding rooms (with fallback allowed during heartInDanger!).
            RoomReservation trapResRects[16];
            int trapResCount = buildRoomReservationTable(cp, *tactics, trapResRects);

            auto evalTrapTile = [&](int tx, int ty, uint8_t role, int corridorRun, bool isCenterTile, int extraBonus) {
                if (tx < 1 || ty < 1 || !cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) return;
                // v27.0 Live-Spectator Fix: NEVER place a trap on top of ANY room slab (Hatchery, TortureRoom,
                // Lair, Library, etc.) — traps belong strictly on claimed corridor/hallway floor!
                dk2::MyMapElement *tme = cp->world->v_getMapElem(tx, ty);
                if (!tme || (tme->_roomIdFFF & 0x0FFFu) != 0) return;
                bool onReservedRoomStrip = isTileReservedForRoomFootprint(trapResRects, trapResCount, tx, ty, 0u, false);
                if (onReservedRoomStrip && !tactics->situation.heartInDanger) return;
                if (onReservedRoomStrip) extraBonus -= 500;  // Strict last-resort fallback on cramped Heart siege!
                if (!isFortTileSafe(tx, ty)) return;
                if (hasDoorNear(tx, ty, 0)) return;
                if (trapChains) {
                    if (hasTrapNear(tx, ty, 0, 0)) return;
                    int chainNearby = countTrapsNear(tx, ty, 2);
                    if (chainNearby >= 3) return;  // cap chain cluster at 3 traps in series
                } else {
                    if (hasTrapNear(tx, ty, 1, 0)) return;
                }
                if (!cp->world->v_sub_509430(tx, ty, (int16_t) myTag)) return;

                bool nearOwnedDoor = hasDoorNear(tx, ty, 2);
                bool hasAlarmNearby = hasTrapNear(tx, ty, 5, 4);
                bool hasFearNearby = hasTrapNear(tx, ty, 5, 8);
                bool hasSentryNear4 = hasTrapNear(tx, ty, 4, 3);
                bool hasLightningNear4 = hasTrapNear(tx, ty, 4, 6);
                int adjTraps = trapChains ? countTrapsNear(tx, ty, 1) : 0;
                int nearTraps2 = trapChains ? countTrapsNear(tx, ty, 2) : 0;
                // Chain synergy: 2-3 traps in series on a key approach multiply lethality.
                int chainBonus = 0;
                if (trapChains && (role == 1 || role == 2 || role == 3)) {
                    if (adjTraps == 1) chainBonus = 110;
                    else if (nearTraps2 == 1) chainBonus = 85;
                    else if (nearTraps2 == 2) chainBonus = 55;
                }

                bool nearHeartSpot = (htpOwn && std::max(std::abs(tx - (int) htpOwn->x), std::abs(ty - (int) htpOwn->y)) <= 7);
                bool isAdaptiveChokeSpot = (!enableDoors() && !nearHeartSpot && allowAdaptiveChokeTraps
                                            && ownedChokeTraps < 3 && (role == 1 || role == 2 || role == 3));
                bool manaTurretAllowed = (trapManaPct >= 25 && netMana >= 20);

                for (int tt = 1; tt <= trapTypesCount; ++tt) {
                    // Skip utility/hero non-defense IDs: 9=Trigger, 11=GuardPost, 12..15=Door/Hero slots
                    if (tt == 9 || tt == 11 || (tt >= 12 && tt <= 15)) continue;
                    // v31.0 Wave E12-3: Hard-ban low-ROI / door-dependent traps whenever !enableDoors()!
                    if (!enableDoors() && (tt == 2 || tt == 4 || tt == 5 || tt == 9 || tt == 10 || tt == 16)) {
                        continue;
                    }
                    // v28.0 Phase F3 + v29.0 A16-106 + v31.0 Wave E12-3:
                    // Heart Killbox (5 slots): 2x Sentry(3) -> 1x Fear(8) -> 1x Lightning(6) -> 1x Freeze(7).
                    // Narrow Chokes (up to +3 slots): Sentry(3) / Gas(1) / Freeze(7) / Fear(8) (max 1 Fear/node).
                    bool allowHeartFear = (ownedHeartFears == 0
                                           && ownedHeartSentries >= 2
                                           && (hasSentryNear4 || hasLightningNear4)
                                           && !hasFearNearby);
                    if (heartTurretsOnly) {
                        if (nearHeartSpot) {
                            if (ownedHeartTraps >= hCap) continue;
                            if (tt != 3 && tt != 6 && tt != 7 && !(tt == 8 && allowHeartFear)
                                && !(tt == 1 && !manaTurretAllowed)) {
                                continue;
                            }
                        } else if (isAdaptiveChokeSpot) {
                            if (tt != 3 && tt != 1 && tt != 7 && !(tt == 8 && !hasFearNearby)) continue;
                        } else {
                            continue;
                        }
                    }
                    if (cp->cplayer->fun_4BAE30((uint8_t) tt) != 3) continue;
                    dk2::MyTrapDataObj *tdata = cp->world->v_f160_getMyTrapDataObj((uint8_t) tt);
                    if (!tdata) continue;
                    int cost = (int) (uint16_t) tdata->f92;
                    if (cost > spendableGold) continue;
                    // v31.0 Wave E12-3: Block mana-consuming turrets when manaPct < 25% || netMana < 20 (leaving 0-mana Gas(1)!)
                    if (tdata->_manaCost > 0 && !manaTurretAllowed) continue;

                    if (tt == 2) {
                        // v26.0 Wave 4H-B (#67): Boulder in genuine straight 1-tile corridor centers with run >= 3, capped at 2
                        if (!isCenterTile || corridorRun < 3 || role == 4 || ownedBoulders >= 2) continue;
                    }
                    // v26.0 (#12a + Wave 4H-C #12 PyroDespot): Require >= 2 doors BEFORE placing expensive
                    // Fireburst (5, 6000g) so enemies actually stack on a door for full AoE value!
                    if (tt == 5) {
                        bool richPyro = (tactics->synergy.pyroWeight >= 55 && spendableGold >= 14000);
                        if (stats.doorCount < 2 || (tick < 6000u && !richPyro) || hasTrapNear(tx, ty, 2, 5)) continue;
                    }
                    // v26.0 (#13): Patch 1.7 Jack-In-The-Box (16) ambush trap — cap at 2, flanks & open zones!
                    if (tt == 16) {
                        if (ownedJackInBoxes >= 2 || (role != 3 && role != 4 && role != 0)) continue;
                    }
                    // v15.6/v22.2 Fear Trap discipline & NecroLord Undead Immunity Synergy!
                    bool isNecro = (tactics->synergy.necroWeight >= 55);
                    if (tt == 8) {
                        if (heartTurretsOnly) {
                            if (nearHeartSpot ? !allowHeartFear : (!isAdaptiveChokeSpot || hasFearNearby)) continue;
                        } else {
                            int maxFear = isNecro ? 3 : 2;
                            if (hasFearNearby || ownedFearTraps >= maxFear || role == 4) continue;
                            if (!isNecro) {
                                if (role == 2 && !nearOwnedDoor) continue;
                                if (!nearOwnedDoor && adjTraps == 0) continue;
                            } else {
                                if (!nearOwnedDoor && adjTraps == 0 && role != 1 && role != 3) continue;
                            }
                        }
                    }
                    // v15.6 + v26.0 + v29.0 A16-106 Open Fire-Zone (role == 4): allow 1 Fear Trap in heartTurretsOnly too!
                    if (role == 4 && tt != 3 && tt != 6 && tt != 5 && tt != 7 && tt != 1 && tt != 4 && tt != 16
                        && !(tt == 8 && heartTurretsOnly && allowHeartFear)) {
                        continue;
                    }

                    // v15.6b + v31.0 Wave E12-3: Remove Lightning(6) cost-inflation bias when !enableDoors() so
                    // Heart Killbox cleanly builds 2x Sentry(3) -> 1x Fear(8) -> 1x Lightning(6) -> 1x Freeze(7)!
                    int baseDurability = enableDoors() ? std::min(160, (int) tdata->health / 40)
                                                       : std::min(100, (int) tdata->health / 60);
                    int baseCostScore = enableDoors() ? std::min(120, cost / 35) : 0;
                    int score = baseDurability + baseCostScore + chainBonus + extraBonus;
                    score += (role == 1) ? 140 : (role == 4) ? 135 : (role == 2) ? 115 : (role == 3) ? 95 : 25;

                    if (role == 4) {
                        // Wide open-territory Sentry + Lightning kill-zone battery!
                        if (tt == 3) score += 330 + (hasLightningNear4 ? 130 : 0) - (hasSentryNear4 ? 45 : 0);
                        else if (tt == 6 && netMana >= 20) score += 325 + (hasSentryNear4 ? 130 : 0) - (hasLightningNear4 ? 45 : 0);
                        else if (tt == 5) score += 210;
                        else if (tt == 7) score += 200;
                        else if (tt == 1) score += 165;
                        else if (tt == 4 && !hasAlarmNearby) score += 170;
                    } else if (role == 1) {
                        if (tt == 3) score += 290 + (hasLightningNear4 ? 115 : 0);
                        else if (tt == 6 && netMana >= 20) score += 285 + (hasSentryNear4 ? 115 : 0);
                        else if (tt == 5) score += 250;
                        else if (tt == 7) score += 235;
                        else if (tt == 1) score += 210;
                    } else if (role == 2) {
                        if (tt == 3) score += 285 + (hasLightningNear4 ? 105 : 0);
                        else if (tt == 6 && netMana >= 20) score += 280 + (hasSentryNear4 ? 105 : 0);
                        else if (tt == 7) score += 235;
                        else if (tt == 1) score += 195;
                        else if (tt == 8 && nearOwnedDoor) score += 110;
                    } else if (role == 3) {
                        if (tt == 2) score += 250;
                        else if (tt == 3) score += 265 + (hasLightningNear4 ? 95 : 0);
                        else if (tt == 6 && netMana >= 20) score += 260 + (hasSentryNear4 ? 95 : 0);
                        else if (tt == 1) score += 205;
                        else if (tt == 5) score += 210;
                        else if (tt == 10) score += 170;
                    } else {
                        if (tt == 4 && !hasAlarmNearby) score += 250;
                        else if (tt == 3) score += 265 + (hasLightningNear4 ? 95 : 0);
                        else if (tt == 6 && netMana >= 20) score += 260 + (hasSentryNear4 ? 95 : 0);
                        else if (tt == 10) score += 185;
                        else if (tt == 8 && nearOwnedDoor) score += 95;
                    }

                    // v18.0 + v25.0b (#11) True Killbox Complexes (Fear/Freeze outside door -> Sentry/Lightning behind door!):
                    bool hasFreezeNear4 = hasTrapNear(tx, ty, 4, 7);
                    bool defComplexArch = (tactics->archetype == PlayerTactics::KeeperArchetype::Trapmaster
                                           || tactics->archetype == PlayerTactics::KeeperArchetype::IronBastion
                                           || tactics->archetype == PlayerTactics::KeeperArchetype::SiegeBreaker
                                           || (tactics->gambitInitialized
                                               && tactics->activeGambit == PlayerTactics::GambitKind::MagicFortressShift));
                    if (defComplexArch && nearOwnedDoor) {
                        dk2::Pos2us *kbHeart = cp->cplayer->getDungeonHeartPosition();
                        if (kbHeart) {
                            int tileHeartSq = (tx - (int) kbHeart->x) * (tx - (int) kbHeart->x)
                                              + (ty - (int) kbHeart->y) * (ty - (int) kbHeart->y);
                            int doorHeartSq = -1;
                            uint16_t dTag = (uint16_t) cp->cplayer->ownedDoor_first;
                            for (int dg = 0; dg < 128 && dTag > 0u && dTag < 4096u; ++dg) {
                                dk2::CDoor *dr = (dk2::CDoor *) getSceneObjectSafe(dTag);
                                if (!dr) break;
                                if (dr->f3C_health > 0) {
                                    int drx = (int) (dr->f16_pos.x >> 12);
                                    int dry = (int) (dr->f16_pos.y >> 12);
                                    if (std::max(std::abs(drx - tx), std::abs(dry - ty)) <= 2) {
                                        doorHeartSq = (drx - (int) kbHeart->x) * (drx - (int) kbHeart->x)
                                                      + (dry - (int) kbHeart->y) * (dry - (int) kbHeart->y);
                                        break;
                                    }
                                }
                                if (dr->fC_playerNodeY == dTag) break;
                                dTag = dr->fC_playerNodeY;
                            }
                            if (doorHeartSq >= 0) {
                                bool outsideDoor = (tileHeartSq > doorHeartSq);
                                if (outsideDoor && (tt == 7 || tt == 8)) {
                                    score += 185;  // Outer threshold: Freeze / Fear stall right outside door!
                                } else if (!outsideDoor && (tt == 3 || tt == 6)) {
                                    score += 175;  // Inner firing line: Sentry / Lightning safely behind door!
                                }
                            }
                        }
                    }
                    bool e12KillboxSlot = false;
                    // v30.0 Wave E15-P2-7 (BUG-S8-03): Check Lightning(6) availability on map for Freeze(7) fallback!
                    bool lightningAvailHeart = (cp->cplayer->fun_4BAE30(6u) == 3);
                    if (!enableDoors() && nearHeartSpot) {
                        // v30.0 Wave E12-3: Deterministic 5-slot Heart Killbox order:
                        //   Slot 1-2: 2x Sentry(3) -> Slot 3: 1x Fear(8) -> Slot 4: 1x Lightning(6) -> Slot 5: 1x Freeze(7)
                        if (ownedHeartSentries < 2) {
                            if (tt == 3) { score += 520; e12KillboxSlot = true; }
                            else if (tt == 6 || tt == 7) score -= 180;
                        } else if (ownedHeartFears == 0 && allowHeartFear) {
                            if (tt == 8) { score += 680; e12KillboxSlot = true; }
                        } else if (ownedHeartLightnings == 0 && manaTurretAllowed && lightningAvailHeart) {
                            if (tt == 6) { score += 540; e12KillboxSlot = true; }
                        } else if (ownedHeartFreezes == 0 && manaTurretAllowed) {
                            if (tt == 7) { score += 520; e12KillboxSlot = true; }
                        }
                    }
                    bool wantFreezeCombo = (tt == 7 && !hasFreezeNear4 && (hasSentryNear4 || hasLightningNear4)
                                            && ((!enableDoors() && nearHeartSpot)
                                                ? (ownedHeartSentries >= 2 && ownedHeartFears >= 1
                                                   && (ownedHeartLightnings >= 1 || !manaTurretAllowed || !lightningAvailHeart))
                                                : (ownedSentries + ownedLightnings >= 2)));
                    if (wantFreezeCombo) {
                        score += (tactics->archetype == PlayerTactics::KeeperArchetype::Trapmaster) ? 210 : 145;
                    }
                    // v21.0 PyroDespot: Fireburst (5) trap specialist in chokes & killboxes!
                    if (tt == 5 && tactics->synergy.pyroWeight >= 55) {
                        score += 180;
                    }
                    // v26.0 (#12c/#13 + Wave 4H-B #67): Straight tunnel Boulder bonus (run >= 3), flank quota, Fear & Jack-In-The-Box!
                    if (tt == 2 && corridorRun >= 3) {
                        score += (corridorRun >= 5) ? 180 : 120;
                    }
                    if (stats.trapCount >= 3 && (role == 0 || role == 3)) {
                        score += 110;
                    }
                    if (tt == 8 && nearOwnedDoor && (hasSentryNear4 || hasLightningNear4)) {
                        score += 75;
                    }
                    // v29.0 A16-106b (Closed Feedback Loop calibration): Place 1 Fear Trap (tt=8) cleanly as the
                    // 4th Heart-killbox slot (~1100 score: strictly AFTER >=2 Sentry/Lightning & 1st Freeze=1142+,
                    // beating 2nd Freeze=867 & 4th Lightning=1005!), capped at ownedFearTraps == 0!
                    bool wantHeartFearCombo = (tt == 8 && heartTurretsOnly && allowHeartFear);
                    if (wantHeartFearCombo) {
                        score += 560;
                    }
                    if (tt == 16) {
                        bool ambushArch = (tactics->archetype == PlayerTactics::KeeperArchetype::Trapmaster
                                           || tactics->archetype == PlayerTactics::KeeperArchetype::ShadowRaider);
                        score += ambushArch ? 220 : 120;
                    }
                    // v22.2 NecroLord: Fear Trap (8) specialist paired with Freeze/Sentry/Lightning/Doors!
                    if (tt == 8 && tactics->synergy.necroWeight >= 55) {
                        score += 240 + ((hasSentryNear4 || hasLightningNear4 || hasFreezeNear4 || nearOwnedDoor) ? 95 : 0);
                    }
                    // v22.3 Bile Demon + Gas Trap (1) Killbox Synergy: Bile Demons are immune to Gas Traps
                    // and hold living enemies inside toxic chokes for Trapmaster & IronBastion!
                    if (tt == 1 && (role == 1 || role == 2 || role == 3)
                        && (tactics->synergy.trapKillboxWeight >= 55 || tactics->synergy.bastionWeight >= 55)
                        && (cp->cplayer->GetNumberOfCreaturesOfType(3u) > 0
                            || cp->cplayer->GetNumberOfCreaturesOfType(41u) > 0)) {
                        score += 95;
                    }
                    // v16.0 Phase 3: Exempt Lightning (6) from mfgQueue>=3 penalty when Sentries outnumber
                    // Lightnings >= 2:1 (with healthy mana >= 25), creating true 1:1-2:1 mixed batteries!
                    bool wantMixedLightning = (tt == 6 && netMana >= 25 && spendableGold >= cost
                                               && ownedSentries >= 2 && ownedLightnings * 2 < ownedSentries);
                    if (wantMixedLightning || wantFreezeCombo || wantHeartFearCombo) {
                        score += 85;
                    } else if (spendableGold < 3000 || mfgQueue >= 3) {
                        score -= ((int) tdata->manufactureRequired / 10 + cost / 15);
                    }
                    if (fairOpponentProfiling()) {
                        if ((tactics->opponentProfile == PlayerTactics::OpponentProfile::FlankTunneler
                             || tactics->opponentProfile == PlayerTactics::OpponentProfile::EarlyRaider)
                            && role == 0 && (tt == 4 || tt == 8)) {
                            score += 80;
                        } else if (tactics->opponentProfile == PlayerTactics::OpponentProfile::HeavySiege
                                   && (tt == 7 || tt == 5)) {
                            score += 70;
                        }
                    }

                    if (score > bestTrapScore) {
                        if (bestTrapType > 0 && tt != bestTrapType) secondTrapType = bestTrapType;
                        bestTrapScore = score;
                        bestTrapType = tt;
                        bestTrapCost = cost;
                        bestTx = tx;
                        bestTy = ty;
                        bestRole = role;
                        bestIsChokeE12 = isAdaptiveChokeSpot;
                        bestIsKillboxE12 = e12KillboxSlot;
                    }
                }
            };

            for (const PlayerTactics::ChokepointTile &cpTile : tactics->chokepoints) {
                if (ecoConstrained && !softFlankFortBudget && cpTile.role != 1 && cpTile.role != 2
                    && !(stats.trapCount >= 3 && (cpTile.role == 0 || cpTile.role == 3))) continue;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        evalTrapTile((int) cpTile.x + dx, (int) cpTile.y + dy,
                                     cpTile.role, (int) cpTile.corridorRun, (dx == 0 && dy == 0), 0);
                    }
                }
            }
            // v27.0 + v29.0 A14-1 Anti-Veteran Heart Killbox: Guarantee a dense inner battery (Freeze/Lightning/Sentry)
            // directly around the Dungeon Heart perimeter (walkDist <= 7 + direct Bresenham LOS into Heart chamber,
            // +45 directional bias toward map center/threat -> NEVER places blind turrets behind solid walls!).
            dk2::Pos2us *kbHeartTrap = cp->cplayer->getDungeonHeartPosition();
            const uint8_t *heartTrapWalk = kbHeartTrap
                                           ? computeLocalWalkDist(cp, *tactics, (int) kbHeartTrap->x, (int) kbHeartTrap->y, 7)
                                           : nullptr;
            int kbDirX = 0, kbDirY = 0;
            if (kbHeartTrap) {
                int mapWC = cp->world->v_getCMapWidth_508FA0();
                int mapHC = cp->world->v_getCMapHeight_508FB0();
                int refX = (tactics->lastFightAnchorTick > 0u && tactics->lastFightAnchorX > 2)
                           ? (int) tactics->lastFightAnchorX : (mapWC / 2);
                int refY = (tactics->lastFightAnchorTick > 0u && tactics->lastFightAnchorY > 2)
                           ? (int) tactics->lastFightAnchorY : (mapHC / 2);
                kbDirX = refX - (int) kbHeartTrap->x;
                kbDirY = refY - (int) kbHeartTrap->y;
            }
            auto hasHeartChamberLos = [&](int sx, int sy) -> bool {
                if (!kbHeartTrap) return false;
                int hx0 = (int) kbHeartTrap->x, hy0 = (int) kbHeartTrap->y;
                auto checkRay = [&](int gx, int gy) -> bool {
                    int x = sx, y = sy;
                    int adx = std::abs(gx - sx), ady = std::abs(gy - sy);
                    int stepX = (sx < gx) ? 1 : -1;
                    int stepY = (sy < gy) ? 1 : -1;
                    int err = adx - ady;
                    for (int guard = 0; guard < 16; ++guard) {
                        if (x == gx && y == gy) return true;
                        if (!(x == sx && y == sy) && isSolidOrBlockedTile(cp->world, x, y)) return false;
                        int e2 = 2 * err;
                        if (e2 > -ady) { err -= ady; x += stepX; }
                        if (e2 < adx)  { err += adx; y += stepY; }
                    }
                    return false;
                };
                if (checkRay(hx0, hy0)) return true;
                // Fallback: line of sight to any inner 3x3 Heart chamber tile (handles narrow Heart entrances!)
                for (int hyD = -1; hyD <= 1; ++hyD) {
                    for (int hxD = -1; hxD <= 1; ++hxD) {
                        if (hxD == 0 && hyD == 0) continue;
                        if (checkRay(hx0 + hxD, hy0 + hyD)) return true;
                    }
                }
                return false;
            };
            if (kbHeartTrap) {
                int heartTrapsNow = countTrapsNear((int) kbHeartTrap->x, (int) kbHeartTrap->y, 7);
                if (heartTrapsNow < hCap) {
                    int kbBonus = (heartTrapsNow < 2) ? 260 : 190;
                    for (int dy = -5; dy <= 5; ++dy) {
                        for (int dx = -5; dx <= 5; ++dx) {
                            int cheb = std::max(std::abs(dx), std::abs(dy));
                            if (cheb < 3 || cheb > 5) continue;
                            // Ring corners & mid-entrances around the 5x5 Heart room
                            if (std::abs(dx) != cheb && std::abs(dy) != cheb) continue;
                            if ((dx + dy) % 2 != 0 && std::abs(dx) != 0 && std::abs(dy) != 0) continue;
                            int tx = (int) kbHeartTrap->x + dx;
                            int ty = (int) kbHeartTrap->y + dy;
                            if (heartTrapWalk && sampleLocalWalkDist(heartTrapWalk, (int) kbHeartTrap->x, (int) kbHeartTrap->y, tx, ty) > 7u) {
                                continue;
                            }
                            if (!hasHeartChamberLos(tx, ty)) continue;
                            int sideBonus = (dx * kbDirX + dy * kbDirY > 0) ? 45 : 0;
                            evalTrapTile(tx, ty, 1u, 1, false, kbBonus + sideBonus);
                        }
                    }
                }
            }

            // v27.0 Live-Spectator Pro Play: Center / Frontline Open-Space Fire Support!
            // When Workshop is online and a big center battleground is claimed (lastFightAnchor within 1800t),
            // place up to 3 Sentry (3) / Lightning (6) turrets right on our claimed frontline open space!
            if (trapInv.workshop.rooms > 0 && spendableGold >= 4000
                && tactics->lastFightAnchorTick > 0u && tick >= tactics->lastFightAnchorTick
                && (tick - tactics->lastFightAnchorTick) <= 1800u
                && tactics->lastFightAnchorX > 2 && tactics->lastFightAnchorY > 2) {
                int fx = (int) tactics->lastFightAnchorX;
                int fy = (int) tactics->lastFightAnchorY;
                int frontTrapsNow = countTrapsNear(fx, fy, 7);
                if (frontTrapsNow < 3) {
                    int frontBonus = (frontTrapsNow == 0) ? 230 : 175;
                    for (int dy = -5; dy <= 5; ++dy) {
                        for (int dx = -5; dx <= 5; ++dx) {
                            int cheb = std::max(std::abs(dx), std::abs(dy));
                            if (cheb < 2 || cheb > 5) continue;
                            if ((dx + dy) % 2 != 0) continue;
                            int tx = fx + dx, ty = fy + dy;
                            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                            dk2::MyMapElement *fme = cp->world->v_getMapElem(tx, ty);
                            if (!fme || (fme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                            evalTrapTile(tx, ty, 4u /*OpenFireZone: Sentry+Lightning*/, 1, false, frontBonus);
                        }
                    }
                }
            }

            // Dedicate preventive Heart-perimeter traps (radius 3..5 from Dungeon Heart)
            // so part of the fortifications always guards the Heart against final pushes.
            if (trapChains) {
                dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
                if (heart) {
                    int heartTraps = countTrapsNear((int) heart->x, (int) heart->y, 5);
                    int wantHeartTraps = (tactics->situation.pressureLevel > 0
                                          || tactics->situation.recentAttackCount > 0) ? 3 : 2;
                    if (heartTraps < wantHeartTraps) {
                        int heartBonus = (heartTraps == 0) ? 140 : 95;
                        if (tactics->situation.pressureLevel > 0) heartBonus += 60;
                        for (int dy = -5; dy <= 5; ++dy) {
                            for (int dx = -5; dx <= 5; ++dx) {
                                int cheb = std::max(std::abs(dx), std::abs(dy));
                                if (cheb < 3 || cheb > 5) continue;
                                int tx = (int) heart->x + dx;
                                int ty = (int) heart->y + dy;
                                if (tx < 1 || ty < 1 || !cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                                if (heartTrapWalk && sampleLocalWalkDist(heartTrapWalk, (int) heart->x, (int) heart->y, tx, ty) > 7u) continue;
                                if (!hasHeartChamberLos(tx, ty)) continue;
                                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                                if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag) continue;
                                if ((me->_roomIdFFF & 0x0FFFu) != 0) continue;  // keep traps outside room interiors
                                int sideBonus = (dx * kbDirX + dy * kbDirY > 0) ? 45 : 0;
                                evalTrapTile(tx, ty, 1u, 0, false, heartBonus + sideBonus);
                            }
                        }
                    }
                }
            }

            // v15.6: Wide Open-Territory Fire-Zone Batteries (Sentry + Lightning mixed lines!)
            // Covers wide corridors & open claimed borders where narrow chokepoints don't stop enemy imps/raiders.
            if (trapChains && !ecoConstrained && (cp->cplayer->fun_4BAE30(3u) == 3 || cp->cplayer->fun_4BAE30(6u) == 3)) {
                dk2::Pos2us *fzHeart = cp->cplayer->getDungeonHeartPosition();
                if (fzHeart) {
                    int mapW = cp->world->v_getCMapWidth_508FA0();
                    int mapH = cp->world->v_getCMapHeight_508FB0();
                    int fzBudget = 48;
                    int rMin = 4, rMax = 18;
                    for (int y = std::max(3, (int) fzHeart->y - rMax);
                         y <= std::min(mapH - 4, (int) fzHeart->y + rMax) && fzBudget > 0;
                         y += 2) {
                        for (int x = std::max(3, (int) fzHeart->x - rMax);
                             x <= std::min(mapW - 4, (int) fzHeart->x + rMax) && fzBudget > 0;
                             x += 2) {
                            int cheb = std::max(std::abs(x - (int) fzHeart->x), std::abs(y - (int) fzHeart->y));
                            if (cheb < rMin || cheb > rMax) continue;
                            dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                            if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag) continue;
                            if ((me->_roomIdFFF & 0x0FFFu) != 0) continue;  // never clutter rooms
                            if (hasTrapNear(x, y, 2, 0)) continue;          // clean turret spacing!
                            // Confirm this is a wide open frontier tile (>= 4 walkable neighbors AND near neutral/enemy/outer floor)
                            int walkNbr = 0;
                            bool nearFrontier = false;
                            for (int dy = -2; dy <= 2; ++dy) {
                                for (int dx = -2; dx <= 2; ++dx) {
                                    if (dx == 0 && dy == 0) continue;
                                    int nx = x + dx, ny = y + dy;
                                    if (nx < 1 || ny < 1 || nx >= mapW - 1 || ny >= mapH - 1) continue;
                                    dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                                    if (!nme) continue;
                                    dk2::MyTerrainDataObj *ntd = cp->world->v_f70_508DD0_getTerrainDataObj(nme->arr6DA4A8_idx);
                                    if (isTerrainWalkableFloor(ntd)) {
                                        if (std::abs(dx) <= 1 && std::abs(dy) <= 1) ++walkNbr;
                                        uint16_t no = (uint16_t) (nme->_playerIdFFF & 0x0FFFu);
                                        if (no != myTag) nearFrontier = true;
                                    }
                                }
                            }
                            if (walkNbr >= 4 && (nearFrontier || tactics->wideBreachCount > 0 || stats.dungeonArea >= 140)) {
                                --fzBudget;
                                int fzBonus = nearFrontier ? 140 : 85;
                                evalTrapTile(x, y, 4u, 0, false, fzBonus);
                            }
                        }
                    }
                }
            }

            if (bestTrapType > 0 && cp->cplayer->sub_4C3860(bestTx, bestTy, bestTrapType)) {
                invalidateTickCaches(cp);
                ++tactics->nextTrapCategory;
                ++tactics->outcome.fortifyPlacedWindow;
                aiLog("[smart_ai] smart-chokepoint-defense: player=%d tick=%u placed trap type=%d(%s) "
                      "role=%s cost=%d score=%d at (%d,%d) totalTraps=%d%s",
                      (int) myTag, tick, bestTrapType, trapTypeName(bestTrapType),
                      chokeRoleName(bestRole), bestTrapCost, bestTrapScore,
                      bestTx, bestTy, stats.trapCount + 1,
                      bestIsChokeE12 ? " [e12-trap-choke]" : (bestIsKillboxE12 ? " [e12-killbox-opt]" : ""));
                if (aiTelemetrySnapshots()) {
                    char chosenBuf[64];
                    snprintf(chosenBuf, sizeof(chosenBuf), "Trap:%s(%d,%d)",
                             trapTypeName(bestTrapType), bestTx, bestTy);
                    char altBuf[64];
                    snprintf(altBuf, sizeof(altBuf), "%s|Wait",
                             secondTrapType > 0 ? trapTypeName(secondTrapType) : "Skip");
                    char rBuf[96];
                    snprintf(rBuf, sizeof(rBuf), "role=%s cost=%d q=%d",
                             chokeRoleName(bestRole), bestTrapCost, mfgQueue);
                    logAiDecision(cp, tactics, tick, "fortify", chosenBuf, altBuf, rBuf);
                }
                return (char) (tendancySpeedLeft - 1);
            }
        } else {
            int bestTrapType = 0;
            int bestTrapScore = -1;
            int bestTrapCost = 0;
            int preferControl = (tactics->nextTrapCategory & 1);
            for (int tt = 1; tt <= trapTypesCount; ++tt) {
                if (tt == 9 || tt == 11 || (tt >= 12 && tt <= 15)) continue;
                if (cp->cplayer->fun_4BAE30((uint8_t) tt) != 3) continue;
                dk2::MyTrapDataObj *tdata = cp->world->v_f160_getMyTrapDataObj((uint8_t) tt);
                if (!tdata) continue;
                int cost = (int) (uint16_t) tdata->f92;
                if (cost > spendableGold) continue;
                if (tdata->_manaCost > 0 && netMana < 15) continue;
                int score = cost + (int) tdata->health / 2 + ((tt % 2 == preferControl) ? 200 : 0);
                if (score > bestTrapScore) {
                    bestTrapScore = score;
                    bestTrapType = tt;
                    bestTrapCost = cost;
                }
            }
            if (bestTrapType > 0) {
                for (const PlayerTactics::ChokepointTile &cpTile : tactics->chokepoints) {
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            int tx = (int) cpTile.x + dx;
                            int ty = (int) cpTile.y + dy;
                            if (tx < 1 || ty < 1 || !cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                            if (!isFortTileSafe(tx, ty)) continue;
                            if (hasDoorNear(tx, ty, 0) || hasTrapNear(tx, ty, 1, 0)) continue;
                            if (!cp->world->v_sub_509430(tx, ty, (int16_t) myTag)) continue;
                            if (cp->cplayer->sub_4C3860(tx, ty, bestTrapType)) {
                                invalidateTickCaches(cp);
                                ++tactics->nextTrapCategory;
                                aiLog("[smart_ai] smart-chokepoint-defense: player=%d tick=%u placed trap type=%d "
                                      "cost=%d at (%d,%d) totalTraps=%d",
                                      (int) myTag, tick, bestTrapType, bestTrapCost, tx, ty, stats.trapCount + 1);
                                return (char) (tendancySpeedLeft - 1);
                            }
                        }
                    }
                }
            }
        }
    }

    // Priority 3 (v9 proactive): Station a small healthy garrison behind top chokepoint during peacetime.
    if (smartProactiveStrategy() && proactiveChokeGarrisonMax() > 0 && tendancySpeedLeft > 0
        && tactics->tempoState != PlayerTactics::TempoState::Recovering
        && stats.combatCount >= proactivePowerWindowMinArmy()
        && (!tactics->lastChokeGarrisonTick || tick < tactics->lastChokeGarrisonTick
            || (tick - tactics->lastChokeGarrisonTick) >= 360u)
        && !tactics->chokepoints.empty()) {
        tactics->lastChokeGarrisonTick = tick;
        const PlayerTactics::ChokepointTile &topChoke = tactics->chokepoints[0];
        int nearChoke = 0;
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        int nearHeart = 0;
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(c) || c->f24_playerId != (int16_t) myTag) continue;
            if (isNearTile(c, topChoke.x, topChoke.y, 4)) ++nearChoke;
            if (heart && isNearTile(c, heart->x, heart->y, heartRadius())) ++nearHeart;
        }
        int minHeartKeep = getAdaptedHeartGarrison(cp);
        int chokeMax = proactiveChokeGarrisonMax() + (fairCombatAdaptation() ? tactics->adaptedChokeGarrisonBonus : 0);
        // v28.0 Phase E (E5): Before enemy contact, don't pull Lv 1-6 trainees away from a free Combat Pit!
        bool pitHasRoomForTraining = false;
        if (countSeenEnemyContacts(*tactics) == 0) {
            forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *pr) {
                if (pr && pr->typeId == CRoom_typeId_CombatPit && pr->functional != 0
                    && pr->size >= 12u && roomHasFreeSpot(pr)) {
                    pitHasRoomForTraining = true;
                }
            });
        }
        if (nearChoke < chokeMax) {
            dk2::CCreature *bestGuard = nullptr;
            int bestGuardScore = INT32_MIN;
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
                if (pitHasRoomForTraining && (int) c->level < 7) continue;
                if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                if (c->isInBattleFlag != 0 || c->carryingId != 0 || c->draggingId != 0) continue;
                if ((c->stateFlags & 0x00208001u) != 0) continue;
                if (c->cstate.sub_478A20() != 5) continue;
                if (isProtectedResearcher(cp, c)) continue;
                if (creatureHealthPercent(c) < 80 || isWoundedRecoveryActive(cp, c)) continue;
                if (isNearTile(c, topChoke.x, topChoke.y, 4)) continue;
                if (heart && nearHeart <= minHeartKeep && isNearTile(c, heart->x, heart->y, heartRadius())) {
                    continue;
                }
                int sc = creatureCombatScore(c);
                if (!bestGuard || sc > bestGuardScore) {
                    bestGuard = c;
                    bestGuardScore = sc;
                }
            }
            if (bestGuard && heart) {
                int anchorX = (int) topChoke.x + ((int) heart->x > (int) topChoke.x ? 1 : ((int) heart->x < (int) topChoke.x ? -1 : 0));
                int anchorY = (int) topChoke.y + ((int) heart->y > (int) topChoke.y ? 1 : ((int) heart->y < (int) topChoke.y ? -1 : 0));
                uint16_t dropX = 0;
                uint16_t dropY = 0;
                if (findValidDropTileAroundPoint(cp->world, myTag, bestGuard, (uint16_t) anchorX, (uint16_t) anchorY, 2, dropX, dropY)
                    && safeMoveCreatureToTile(cp, bestGuard, dropX, dropY, "proactive-choke-garrison")) {
                    invalidateTickCaches(cp);
                    recordFocusAction(*tactics, PlayerTactics::FocusKind::Defense, tick);
                    aiLog("[smart_ai] smart-proactive: player=%d tick=%u stationed garrison tag=%d at (%u,%u) near choke(%u,%u)",
                          (int) myTag, tick, (int) bestGuard->f0_tagId, (unsigned) dropX, (unsigned) dropY,
                          (unsigned) topChoke.x, (unsigned) topChoke.y);
                    return (char) (tendancySpeedLeft - 1);
                }
            }
        }
    }

    return tendancySpeedLeft;
}

namespace patch::smart_ai::detail {

    void flushPendingHumanRoom(uint32_t tick) {
        HumanTelemetryState &ht = g_aiState.humanTelemetry;
        if (!ht.pendingRoom || ht.pendingSlabs <= 0) return;
        telemetryLog("[player_telemetry] EVENT %s tick=%u room=%d(%s) slabs=%d at=(%d,%d)",
                     ht.pendingIsSell ? "ROOM_SELL" : "ROOM_BUILD",
                     tick, ht.pendingRoomType, friendlyRoomName(ht.pendingRoomType),
                     ht.pendingSlabs, ht.pendingX, ht.pendingY);
        ht.pendingRoom = false;
        ht.pendingSlabs = 0;
    }

    void flushPendingHumanDig(uint32_t tick) {
        HumanTelemetryState &ht = g_aiState.humanTelemetry;
        if (!ht.pendingDig || ht.pendingDigCount <= 0) return;
        telemetryLog("[player_telemetry] EVENT %s tick=%u tiles=%d at=(%d,%d)",
                     ht.pendingDigIsUntag ? "DIG_UNTAG" : "DIG_TAG",
                     tick, ht.pendingDigCount, ht.pendingDigX, ht.pendingDigY);
        ht.pendingDig = false;
        ht.pendingDigCount = 0;
    }

}  // namespace patch::smart_ai::detail

void patch::smart_ai::noteHumanRoomAction(dk2::CPlayer *player, int roomType, int x, int y, bool isSell) {
    if (!playerTelemetryEnabled() || !isHumanControlledPlayer(player) || !dk2::g_pCWorld) return;
    if (player->f0_tagId != dk2::g_pCWorld->v_getMEPlayerTagId()) return;
    roomType &= 0x7F;
    if (roomType == 0) return;

    syncMapState();
    uint32_t tick = dk2::g_pCWorld->getGameTick();
    HumanTelemetryState &ht = g_aiState.humanTelemetry;
    if (ht.pendingRoom
        && (ht.pendingIsSell != isSell || ht.pendingRoomType != roomType
            || (tick >= ht.pendingLastTick && (tick - ht.pendingLastTick) > 15u))) {
        flushPendingHumanRoom(ht.pendingLastTick);
    }
    if (!ht.pendingRoom) {
        ht.pendingRoom = true;
        ht.pendingIsSell = isSell;
        ht.pendingRoomType = roomType;
        ht.pendingSlabs = 0;
        ht.pendingX = x;
        ht.pendingY = y;
    }
    ++ht.pendingSlabs;
    ht.pendingLastTick = tick;
}

void patch::smart_ai::noteHumanGameAction(dk2::CWorld *world, const dk2::GameAction &action) {
    if (!playerTelemetryEnabled() || !world) return;
    if (action.playerTagId != world->v_getMEPlayerTagId()) return;
    dk2::CPlayer *p = (dk2::CPlayer *) getSceneObjectSafe(action.playerTagId);
    if (!isHumanControlledPlayer(p)) return;

    syncMapState();
    uint32_t tick = world->getGameTick();
    HumanTelemetryState &ht = g_aiState.humanTelemetry;
    switch (action.actionKind) {
    case 0x28:
    case 0x29: {
        bool isUntag = (action.actionKind == 0x29);
        int x1 = (int) (action.data1 & 0xFFFFu);
        int y1 = (int) ((action.data1 >> 16) & 0xFFFFu);
        int x2 = (int) (action.data2 & 0xFFFFu);
        int y2 = (int) ((action.data2 >> 16) & 0xFFFFu);
        int tiles = std::max(1, (std::abs(x2 - x1) + 1) * (std::abs(y2 - y1) + 1));
        if (ht.pendingDig
            && (ht.pendingDigIsUntag != isUntag
                || (tick >= ht.pendingDigLastTick && (tick - ht.pendingDigLastTick) > 15u))) {
            flushPendingHumanDig(ht.pendingDigLastTick);
        }
        if (!ht.pendingDig) {
            ht.pendingDig = true;
            ht.pendingDigIsUntag = isUntag;
            ht.pendingDigCount = 0;
            ht.pendingDigX = x1;
            ht.pendingDigY = y1;
        }
        ht.pendingDigCount += tiles;
        ht.pendingDigLastTick = tick;
        break;
    }
    case 0x32: {
        int x = (int) (action.data1 & 0xFFFFu);
        int y = (int) ((action.data1 >> 16) & 0xFFFFu);
        int doorType = (int) (action.data2 & 0xFFu);
        telemetryLog("[player_telemetry] EVENT DOOR_PLACE tick=%u type=%d(%s) at=(%d,%d) gold=%d",
                     tick, doorType, doorTypeName(doorType), x, y, p->money);
        break;
    }
    case 0x33: {
        int x = (int) (action.data1 & 0xFFFFu);
        int y = (int) ((action.data1 >> 16) & 0xFFFFu);
        ++ht.doorsSold;
        telemetryLog("[player_telemetry] EVENT DOOR_SELL tick=%u at=(%d,%d) totalSold=%d gold=%d",
                     tick, x, y, ht.doorsSold, p->money);
        break;
    }
    case 0x34: {
        int x = (int) (action.data1 & 0xFFFFu);
        int y = (int) ((action.data1 >> 16) & 0xFFFFu);
        int trapType = (int) (action.data2 & 0xFFu);
        telemetryLog("[player_telemetry] EVENT TRAP_PLACE tick=%u type=%d(%s) at=(%d,%d) gold=%d",
                     tick, trapType, trapTypeName(trapType), x, y, p->money);
        break;
    }
    case 0x35: {
        int x = (int) (action.data1 & 0xFFFFu);
        int y = (int) ((action.data1 >> 16) & 0xFFFFu);
        ++ht.trapsSold;
        telemetryLog("[player_telemetry] EVENT TRAP_SELL tick=%u at=(%d,%d) totalSold=%d gold=%d",
                     tick, x, y, ht.trapsSold, p->money);
        break;
    }
    case 0x36: {
        int spellId = (int) (action.data1 & 0xFFu);
        int x = (int) (action.data2 >> 12);
        int y = (int) (action.data3 >> 12);
        telemetryLog("[player_telemetry] EVENT SPELL_CAST tick=%u spell=%d(%s) at=(%d,%d) mana=%d",
                     tick, spellId, keeperSpellName(spellId), x, y, p->mana);
        break;
    }
    case 0x37: {
        int spellId = (int) (action.data1 & 0xFFu);
        int tag = (int) (action.data2 & 0xFFFFu);
        telemetryLog("[player_telemetry] EVENT SPELL_TARGET tick=%u spell=%d(%s) tag=%d mana=%d",
                     tick, spellId, keeperSpellName(spellId), tag, p->mana);
        break;
    }
    case 0x38: {
        int spellId = (int) (action.data1 & 0xFFu);
        uint32_t p1 = (action.data1 >> 16) & 0xFFFFu;
        uint32_t p2 = action.data2 & 0xFFFFu;
        telemetryLog("[player_telemetry] EVENT SPELL_SPECIAL tick=%u spell=%d(%s) p1=%u p2=%u mana=%d",
                     tick, spellId, keeperSpellName(spellId), (unsigned) p1, (unsigned) p2, p->mana);
        break;
    }
    case 0x39:
    case 0x3A:
    case 0x3B:
    case 0x3C: {
        ++ht.handPickups;
        uint16_t tag = (uint16_t) (action.data1 & 0xFFFFu);
        if (ht.lastHandLogTick == 0u || tick < ht.lastHandLogTick || (tick - ht.lastHandLogTick) >= 15u) {
            ht.lastHandLogTick = tick;
            telemetryLog("[player_telemetry] EVENT HAND_PICKUP tick=%u kind=0x%02X tag=%u totalPickups=%d",
                         tick, (unsigned) (action.actionKind & 0xFFu), (unsigned) tag, ht.handPickups);
        }
        break;
    }
    case 0x3D: {
        ++ht.handDrops;
        int tx = (int) (action.data1 >> 12);
        int ty = (int) (action.data2 >> 12);
        if (tick == ht.lastDropActionTick) {
            ++ht.sameTickDropIndex;
        } else {
            ht.lastDropActionTick = tick;
            ht.sameTickDropIndex = 0;
        }
        uint16_t tag = 0;
        if (p->thingsInHand_count > 0 && p->thingsInHand_count <= 64u) {
            int stackIdx = (int) p->thingsInHand_count - 1 - ht.sameTickDropIndex;
            if (stackIdx >= 0 && stackIdx < (int) p->thingsInHand_count) {
                tag = p->thingsInHand[stackIdx];
            }
        }
        if (tag == 0) {
            uint16_t raw3 = (uint16_t) (action.data3 & 0xFFFFu);
            if (getSceneObjectSafe(raw3) != nullptr) tag = raw3;
        }
        int dropRoomType = 0;
        const char *intoName = "Ground";
        if (world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) {
            dk2::MyMapElement *me = world->v_getMapElem(tx, ty);
            uint16_t roomTag = me ? (uint16_t) (me->_roomIdFFF & 0x0FFFu) : 0u;
            if (isValidRoomTag(roomTag)) {
                const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[roomTag];
                if (rm && !rm->destroyed && !rm->beingDeleted) {
                    dropRoomType = (int) rm->typeId;
                    intoName = friendlyRoomName(dropRoomType);
                }
            }
        }
        if (dropRoomType == kRoomTraining || dropRoomType == kRoomCombatPit) {
            ++ht.dropsToTrain;
        } else if (dropRoomType == kRoomLibrary) {
            ++ht.dropsToResearch;
        } else if (dropRoomType == kRoomWorkshop) {
            ++ht.dropsToWorkshop;
        } else if (dropRoomType == kRoomTorture) {
            ++ht.dropsToTorture;
        }
        if (ht.lastHandLogTick == 0u || tick < ht.lastHandLogTick || (tick - ht.lastHandLogTick) >= 15u) {
            ht.lastHandLogTick = tick;
            int dropLvl = -1;
            int dropHp = -1;
            dk2::CThing *droppedThing = (dk2::CThing *) getSceneObjectSafe(tag);
            if (droppedThing && droppedThing->fE_type == 0) {
                dk2::CCreature *c = (dk2::CCreature *) droppedThing;
                dropLvl = (int) c->level;
                dropHp = creatureHealthPercent(c);
            }
            telemetryLog("[player_telemetry] EVENT HAND_DROP tick=%u tag=%u at=(%d,%d) into=%s lvl=%d hp=%d%% totalDrops=%d",
                         tick, (unsigned) tag, tx, ty, intoName, dropLvl, dropHp, ht.handDrops);
        }
        break;
    }
    case 0x3E: {
        ++ht.slapCount;
        uint16_t tag = (uint16_t) (action.data1 & 0xFFFFu);
        if (ht.lastSlapLogTick == 0u || tick < ht.lastSlapLogTick || (tick - ht.lastSlapLogTick) >= 30u) {
            ht.lastSlapLogTick = tick;
            telemetryLog("[player_telemetry] EVENT SLAP_CREATURE tick=%u tag=%u totalSlaps=%d",
                         tick, (unsigned) tag, ht.slapCount);
        }
        break;
    }
    case 0x3F: {
        uint16_t tag = (uint16_t) (action.data1 & 0xFFFFu);
        if (p->callToArmsTag != 0 && tag == p->callToArmsTag) {
            telemetryLog("[player_telemetry] EVENT CTA_CANCEL tick=%u mana=%d", tick, p->mana);
        } else {
            ++ht.slapCount;
            if (ht.lastSlapLogTick == 0u || tick < ht.lastSlapLogTick || (tick - ht.lastSlapLogTick) >= 30u) {
                ht.lastSlapLogTick = tick;
                telemetryLog("[player_telemetry] EVENT SLAP_OBJECT tick=%u tag=%u totalSlaps=%d",
                             tick, (unsigned) tag, ht.slapCount);
            }
        }
        break;
    }
    case 0x40: {
        uint16_t tag = (uint16_t) (action.data1 & 0xFFFFu);
        telemetryLog("[player_telemetry] EVENT TRAP_TOGGLE tick=%u tag=%u gold=%d",
                     tick, (unsigned) tag, p->money);
        break;
    }
    case 0x6A: {
        uint16_t tag = (uint16_t) (action.data1 & 0xFFFFu);
        uint32_t mark = action.data2 & 0xFFFFu;
        telemetryLog("[player_telemetry] EVENT MARK_PRISON tick=%u tag=%u mark=%u",
                     tick, (unsigned) tag, (unsigned) mark);
        break;
    }
    default:
        break;
    }
}

void patch::smart_ai::tickHumanPlayerTelemetry(dk2::CWorld *world) {
    if (!playerTelemetryEnabled() || !world) return;
    syncMapState();

    uint16_t meTag = world->v_getMEPlayerTagId();
    dk2::CPlayer *player = (dk2::CPlayer *) getSceneObjectSafe(meTag);
    if (!isHumanControlledPlayer(player)) return;
    if (player->status == 1 || player->status == 3) return;

    uint32_t tick = world->getGameTick();
    HumanTelemetryState &ht = g_aiState.humanTelemetry;
    if (ht.snapshotLogged && tick < ht.lastSnapshotTick) {
        ht = HumanTelemetryState();
    }
    if (ht.pendingRoom && tick >= ht.pendingLastTick && (tick - ht.pendingLastTick) >= 15u) {
        flushPendingHumanRoom(ht.pendingLastTick);
    }
    if (ht.pendingDig && tick >= ht.pendingDigLastTick && (tick - ht.pendingDigLastTick) >= 15u) {
        flushPendingHumanDig(ht.pendingDigLastTick);
    }

    PlayerEconomyStats stats = computePlayerEconomyStats(world, player);
    RoomInventory inv;
    collectPlayerRoomInventory(world, player, inv);
    checkAndLogRoomMilestones(true, player->f0_tagId, tick, inv, ht.loggedRoomMilestonesMask);

    updateGoldFlowSample(player->money, tick, ht.goldFlowInit, ht.goldFlowSampleMoney,
                         ht.goldFlowSampleTick, ht.goldNetPer300Ticks);
    int minedTot = std::max(0, player->statictics.goldMined);
    int spentTot = std::max(0, player->statictics.moneySpent);
    updateRollingStatWindow(minedTot, spentTot, tick, ht.statWindowInit, ht.statWindowTick,
                            ht.statWindowBaseMined, ht.statWindowBaseSpent,
                            ht.goldMinedWindow, ht.moneySpentWindow);

    int curResearched = std::max(0, player->statictics.numberOfThingsResearched);
    if (ht.prevResearched >= 0 && curResearched > ht.prevResearched) {
        telemetryLog("[player_telemetry] EVENT RESEARCH_DONE tick=%u total=%d delta=%d",
                     tick, curResearched, curResearched - ht.prevResearched);
    }
    ht.prevResearched = curResearched;

    int curMfg = std::max(0, player->statictics.itemsManufactured);
    if (ht.prevManufactured >= 0 && curMfg > ht.prevManufactured) {
        telemetryLog("[player_telemetry] EVENT MANUFACTURE_DONE tick=%u total=%d delta=%d queue=%d",
                     tick, curMfg, curMfg - ht.prevManufactured,
                     (int) player->manufactures.numberOfUsedItems);
    }
    ht.prevManufactured = curMfg;

    if (ht.prevPayDayTime >= 0 && player->lastPayDayTime != ht.prevPayDayTime) {
        telemetryLog("[player_telemetry] EVENT PAYDAY tick=%u gold=%d wage=%d nextIn=%d",
                     tick, player->money, stats.totalWage, stats.ticksToPayday);
    }
    ht.prevPayDayTime = player->lastPayDayTime;

    bool ctaNow = (player->callToArmsTag != 0);
    if (ctaNow != ht.prevCtaActive) {
        telemetryLog("[player_telemetry] EVENT %s tick=%u at=(%u,%u) mana=%d army=%d",
                     ctaNow ? "CTA_START" : "CTA_END", tick,
                     (unsigned) player->callToArmsPositionX, (unsigned) player->callToArmsPositionY,
                     player->mana, stats.combatCount);
        ht.prevCtaActive = ctaNow;
    }

    uint16_t possNow = player->creaturePossessed;
    if (possNow != ht.prevPossessed) {
        telemetryLog("[player_telemetry] EVENT %s tick=%u creature=%u",
                     possNow != 0 ? "POSSESS_START" : "POSSESS_END",
                     tick, (unsigned) (possNow != 0 ? possNow : ht.prevPossessed));
        ht.prevPossessed = possNow;
    }

    int curKills = std::max(0, player->statictics.enemyCreaturesKilled);
    if (ht.prevKills >= 0 && curKills > ht.prevKills) {
        telemetryLog("[player_telemetry] EVENT COMBAT_KILLS tick=%u total=%d delta=%d",
                     tick, curKills, curKills - ht.prevKills);
    }
    ht.prevKills = curKills;

    int curConv = std::max(0, player->statictics.creaturesConverted);
    if (ht.prevConverted >= 0 && curConv > ht.prevConverted) {
        telemetryLog("[player_telemetry] EVENT CREATURE_CONVERTED tick=%u total=%d delta=%d",
                     tick, curConv, curConv - ht.prevConverted);
    }
    ht.prevConverted = curConv;

    bool fightingNow = (stats.fightingCount > 0);
    if (ht.prevArmyCount >= 0 && stats.combatCount < ht.prevArmyCount) {
        int lost = ht.prevArmyCount - stats.combatCount;
        ht.totalLosses += lost;
        telemetryLog("[player_telemetry] EVENT ARMY_LOSS tick=%u lost=%d totalLosses=%d army=%d fighting=%d",
                     tick, lost, ht.totalLosses, stats.combatCount, stats.fightingCount);
    }
    ht.prevArmyCount = stats.combatCount;

    if (fightingNow != ht.prevFighting) {
        telemetryLog("[player_telemetry] EVENT %s tick=%u fighting=%d army=%d",
                     fightingNow ? "FIGHT_START" : "FIGHT_END",
                     tick, stats.fightingCount, stats.combatCount);
        ht.prevFighting = fightingNow;
    }

    PlayerTactics::MacroPhase phase = classifyMacroPhase(
        tick, stats, inv, false, nullptr, curResearched, ht.goldMinedWindow);
    if ((int) phase != ht.prevPhase) {
        telemetryLog("[player_telemetry] EVENT PHASE tick=%u phase=%s", tick, macroPhaseName(phase));
        ht.prevPhase = (int) phase;
    }

    int humanMaxMana = std::max(1, player->maxMana);
    int humanManaPct = std::clamp((int) ((int64_t) player->mana * 100 / humanMaxMana), 0, 100);
    if (smartContextLogging()) {
        bool goldLowNow = (player->money < 2000);
        bool goldRecNow = (player->money >= 4500);
        if ((goldLowNow && !ht.prevGoldLow) || (goldRecNow && ht.prevGoldLow)) {
            if (ht.lastGoldEventTick == 0u || tick < ht.lastGoldEventTick || (tick - ht.lastGoldEventTick) >= 180u) {
                ht.lastGoldEventTick = tick;
                telemetryLog("[player_telemetry] EVENT %s tick=%u gold=%d flow=%d",
                             goldLowNow ? "GOLD_LOW" : "GOLD_RECOVERED",
                             tick, player->money, ht.goldNetPer300Ticks);
            }
            ht.prevGoldLow = goldLowNow;
        }

        bool payRiskNow = (stats.totalWage > 0 && stats.ticksToPayday <= 900 && player->money < stats.totalWage);
        if (payRiskNow && !ht.prevPaydayRisk) {
            if (ht.lastPaydayRiskTick == 0u || tick < ht.lastPaydayRiskTick || (tick - ht.lastPaydayRiskTick) >= 180u) {
                ht.lastPaydayRiskTick = tick;
                telemetryLog("[player_telemetry] EVENT PAYDAY_RISK tick=%u gold=%d wage=%d paydayIn=%d",
                             tick, player->money, stats.totalWage, stats.ticksToPayday);
            }
        }
        ht.prevPaydayRisk = payRiskNow;

        bool hpLowNow = (stats.combatCount >= 3 && stats.avgHpPercent < 60);
        if (hpLowNow && !ht.prevHpLow) {
            if (ht.lastHpDropTick == 0u || tick < ht.lastHpDropTick || (tick - ht.lastHpDropTick) >= 180u) {
                ht.lastHpDropTick = tick;
                telemetryLog("[player_telemetry] EVENT ARMY_HP_DROP tick=%u army=%d avgHp=%d%%",
                             tick, stats.combatCount, stats.avgHpPercent);
            }
        }
        ht.prevHpLow = hpLowNow;

        bool manaSurplusNow = (humanManaPct >= 85);
        if (manaSurplusNow && !ht.prevManaSurplus) {
            if (ht.lastManaSurplusTick == 0u || tick < ht.lastManaSurplusTick || (tick - ht.lastManaSurplusTick) >= 180u) {
                ht.lastManaSurplusTick = tick;
                telemetryLog("[player_telemetry] EVENT MANA_SURPLUS tick=%u mana=%d/%d(%d%%) netMana=%d",
                             tick, player->mana, player->maxMana, humanManaPct, player->fun_4C1770());
            }
        }
        ht.prevManaSurplus = manaSurplusNow;
    }

    int interval = playerTelemetryIntervalTicks();
    if (ht.snapshotLogged && tick >= ht.lastSnapshotTick && (int32_t) (tick - ht.lastSnapshotTick) < interval) {
        return;
    }
    ht.snapshotLogged = true;
    ht.lastSnapshotTick = tick;
    if (!g_aiState.humanTelemetryInitLogged) {
        g_aiState.humanTelemetryInitLogged = true;
        aiLog("[smart_ai] player-telemetry active: path=\"%s\" interval=%d ticks player=%u",
              o_player_telemetry_log.get().c_str(), interval, (unsigned) player->f0_tagId);
    }

    int pendingRes = countPendingResearch(world, player);
    int maxMana = humanMaxMana;
    int manaPct = humanManaPct;
    int dGold = 0;
    int dArea = 0;
    int dKills = 0;
    int dLoss = 0;
    if (ht.prevSnapDeltaInit) {
        dGold = player->money - ht.prevSnapGold;
        dArea = stats.dungeonArea - ht.prevSnapArea;
        dKills = curKills - ht.prevSnapKills;
        dLoss = ht.totalLosses - ht.prevSnapLosses;
    }
    ht.prevSnapDeltaInit = true;
    ht.prevSnapGold = player->money;
    ht.prevSnapArea = stats.dungeonArea;
    ht.prevSnapKills = curKills;
    ht.prevSnapLosses = ht.totalLosses;

    telemetryLog(
        "[player_telemetry] SNAPSHOT tick=%u phase=%s player=%u gold=%d flow=%d minedWin=%d spentWin=%d "
        "minedTot=%d spentTot=%d paydayIn=%d wage=%d mana=%d/%d(%d%%) netMana=%d area=%d imps=%d "
        "army=%d(M=%d R=%d Mag=%d avgLv=%.1f maxLv=%d avgHp=%d%% idle=%d unhap=%d unc=%d fight=%d loss=%d kills=%d conv=%d) "
        "rooms=%d(slabs=%d func3x3=%d crook3x3=%d T=%d L=%d(%d/%d) H=%d Tr=%d Lib=%d W=%d P=%d(%d/%d) To=%d Pi=%d Te=%d) "
        "tech=(res=%d pend=%d rsch=%d mfg=%d q=%d craft=%d) "
        "def=(d=%d t=%d) cta=%d(%u,%u) possess=%u micro=(pick=%d drop=%d slap=%d) "
        "delta=(g=%+d a=%+d k=%+d l=%+d) place=(tr=%d lib=%d wk=%d to=%d) sold=(d=%d t=%d)",
        tick, macroPhaseName(phase), (unsigned) player->f0_tagId,
        player->money, ht.goldNetPer300Ticks, ht.goldMinedWindow, ht.moneySpentWindow,
        minedTot, spentTot, stats.ticksToPayday, stats.totalWage,
        player->mana, player->maxMana, manaPct, player->fun_4C1770(),
        stats.dungeonArea, stats.impCount,
        stats.combatCount, stats.meleeCount, stats.rangedOnlyCount, stats.magicCount,
        stats.avgLevelTenths / 10.0, stats.maxLevel, stats.avgHpPercent,
        stats.idleCombatCount, stats.unhappyCount, stats.unconsciousCount,
        stats.fightingCount, ht.totalLosses, curKills, curConv,
        inv.totalRooms, inv.totalSlabs, inv.functional3x3Rooms, inv.crooked3x3Rooms,
        inv.treasury.rooms, inv.lair.rooms, inv.lair.used, inv.lair.capacity,
        inv.hatchery.rooms, inv.training.rooms, inv.library.rooms, inv.workshop.rooms,
        inv.prison.rooms, inv.prison.used, inv.prison.capacity,
        inv.torture.rooms, inv.combatPit.rooms, inv.temple.rooms,
        curResearched, pendingRes, stats.researchingCount,
        curMfg, (int) player->manufactures.numberOfUsedItems, stats.manufacturingCount,
        stats.doorCount, stats.trapCount,
        (int) ctaNow, (unsigned) player->callToArmsPositionX, (unsigned) player->callToArmsPositionY,
        (unsigned) possNow, ht.handPickups, ht.handDrops, ht.slapCount,
        dGold, dArea, dKills, dLoss,
        ht.dropsToTrain, ht.dropsToResearch, ht.dropsToWorkshop, ht.dropsToTorture,
        ht.doorsSold, ht.trapsSold);
}

// ============================================================================
// v15.0 Phase 4: Unified Utility Action Bus (Safety Contract #6)
// ============================================================================

char patch::smart_ai::dispatchPeacefulUtilityBus(dk2::MyComputerPlayer *cp, char budgetLeft) {
    if (budgetLeft <= 0 || !enabled() || !cp || !cp->cplayer || !cp->world) return budgetLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return budgetLeft;

    uint32_t tick = cp->world->getGameTick();
    int money = cp->cplayer->money;
    int maxMana = std::max(1, cp->cplayer->maxMana);
    int manaPct = std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / maxMana), 0, 100);
    bool combatNow = hasRealCombatImpl(cp) || tactics->siegeAlarmActive;
    const SituationAssessment &sit = tactics->situation;

    // Strictly O(1) cached room inventory & economy stats (populated once per tick).
    RoomInventory inv;
    collectRoomInventory(cp, inv);

    struct BusEntry {
        int urgency = 0;
        int tieOrder = 0;
        char (*fn)(dk2::MyComputerPlayer *, char) = nullptr;
    };
    BusEntry entries[32];
    int count = 0;

    auto add = [&](int urgency, char (*fn)(dk2::MyComputerPlayer *, char)) {
        if (urgency > 0 && count < 32) {
            entries[count].urgency = urgency;
            entries[count].tieOrder = count;
            entries[count].fn = fn;
            ++count;
        }
    };

    // 1. ArenaCare: urgent combat evacuation from CombatPit (960), pit healing (880), or general low-hp evac (620)
    if (smartArenaTactics()) {
        int u = (inv.combatPit.rooms > 0 || inv.training.rooms > 0)
                ? (combatNow ? 960 : 880)
                : 620;
        add(u, &tickArenaCare);
    }

    // 2. ResourceManagement: emergency imp/gold crisis (930) > peace heal/CreateGold (780)
    if (smartResourceManagement()) {
        int imps = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
        bool crisis = (imps < emergencyImpMin())
                      || (emergencyCreateGoldBelow() > 0 && money < emergencyCreateGoldBelow());
        int u = crisis ? 930 : ((manaPct >= 50 || sit.avgHpPct < 80) ? 780 : 640);
        add(u, &tickSmartResourceManagement);
    }

    // 3. RoleMicro (Research/Workshop/Temple): understaffed Library (860) / idle Workshop (860) > Temple (810) > routine (660)
    if (smartRoleMicro()) {
        bool understaffedLib = (inv.library.rooms > 0 && sit.pendingResearchCount > 0
                                && countActiveResearchers(cp->cplayer) < 2);
        bool emptyWksp = (inv.workshop.rooms > 0 && sit.manufactureQueue > 0 && sit.activeManufacturers == 0);
        int u = (understaffedLib || emptyWksp) ? 860 : ((inv.temple.rooms > 0 && manaPct < 45) ? 810 : 660);
        add(u, &tickSmartRoleMicro);
    }

    // 3b. v27.0 Equal-Priority Frequent Training & Max-Size Same-Role Packs:
    //     Check every 20t (1s) when CombatPit has free space & waiting fighters strictly in peace (!combatNow,
    //     where hasActiveThreat already filters stale respondToAttack via visGrid A16-129b -> 0 Pit<->War churn!).
    if (smartArenaTactics() && !combatNow
        && (inv.combatPit.rooms > 0 || inv.training.rooms > 0)
        && (!tactics->drillAttempted || tick < tactics->lastDrillTick
            || (int32_t) (tick - tactics->lastDrillTick) >= 20)) {
        bool pitHasFreeSlot = (inv.combatPit.rooms > 0 && inv.combatPit.slabs >= 12
                               && inv.combatPit.used < inv.combatPit.capacity);
        bool trainHasFreeSlot = (inv.training.rooms > 0 && inv.training.used < inv.training.capacity
                                 && money >= goldTrainingMinGold());
        bool hasWaitingArmy = (sit.combatCount > (inv.combatPit.used + inv.training.used + 1));
        int tu = ((pitHasFreeSlot || trainHasFreeSlot) && hasWaitingArmy) ? 855 : 660;
        add(tu, &dispatchSmartArenaTraining);
    }

    // 4. ChokepointDefense: wide breaches / unfortified chokes (820) > routine traps (720)
    // v30.0 E3-6 (S8-03): Allow Heart Killbox & open-base turrets whenever Workshop exists even if chokepoints.empty()!
    if (smartChokepointDefense() && (!tactics->chokepoints.empty() || inv.workshop.rooms > 0)
        && (!tactics->chokeAttempted || tick < tactics->lastChokeTick
            || (int32_t) (tick - tactics->lastChokeTick) >= chokepointIntervalTicks())) {
        bool urgentFort = (tactics->wideBreachCount > 0)
                          || (sit.valid && sit.chokepointCount > 0
                              && tactics->lastDoorAlertTick + 300u > tick);
        add(urgentFort ? 820 : 720, &tickSmartChokepointDefense);
    }

    // 5. Scouting: blind map / low gold priority (790) so FaceOff & exploration never starve
    if (smartScouting()
        && (!tactics->scoutingAttempted || tick < tactics->lastScoutingTick
            || (int32_t) (tick - tactics->lastScoutingTick) >= scoutingIntervalTicks())) {
        bool needExplore = (sit.observedEnemyContacts == 0) || (money < 3000) || (tactics->goldStallRecoveries > 0);
        add(needExplore ? 790 : 600, &tickSmartScouting);
    }

    // 5b. v15.3 Neutral Recruitment & Hero Harvest (O(1) gated: zero cost when no neutrals/heroes seen!)
    if (!combatNow) {
        bool hasNeutralSight = false;
        for (int ni = 0; ni < 8; ++ni) {
            if (tactics->discoveredNeutrals[ni].used) {
                hasNeutralSight = true;
                break;
            }
        }
        HeroFarmEval busHeroEval = tactics->goodHeroesSeen ? evaluateHeroFarmState(cp, *tactics) : HeroFarmEval{};
        bool hasHeroOpportunity = tactics->goodHeroesSeen
                                  && (busHeroEval.killMode
                                      || (inv.prison.rooms > 0 && inv.prison.used < inv.prison.capacity));
        if (hasNeutralSight || hasHeroOpportunity) {
            add(hasNeutralSight ? 795 : 745, &tickNeutralAndHeroHarvest);
        }
        bool hasUnguardedSpecial = false;
        bool hasGuardedSpecial = false;
        for (int si = 0; si < 16; ++si) {
            if (!tactics->discoveredSpecials[si].used) continue;
            if (tactics->discoveredSpecials[si].guarded) hasGuardedSpecial = true;
            else hasUnguardedSpecial = true;
        }
        if (hasUnguardedSpecial || hasGuardedSpecial) {
            add(hasUnguardedSpecial ? 810 : 755, &tickSmartSpecialBoxManager);
        }
    }

    // 5c. v27.0 + v28.0 Phase A (A5): Coordinated Parallel Pre-Dig & Room Builder:
    //     Phase 1 (completing an already-dug rear room) AND rich distant-combat rear builds (>=12k, 150t CD)
    //     run even during long offensive CTA pushes (strictly below combat/arena/resource priorities!).
    if (smartRoomPlanning() && !tactics->situation.heartInDanger
        && (tactics->lastParallelBuildTick == 0u || tick < tactics->lastParallelBuildTick
            || (tick - tactics->lastParallelBuildTick) >= 45u)) {
        int impCntP = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
        int activeDigP = cp->cplayer->taskStack
                         ? ((int) cp->cplayer->taskStack->numberInTaskList[1] + (int) cp->cplayer->taskStack->numberInTaskList[2])
                         : 0;
        bool urgentTortureNow = (inv.prison.used >= 1 && inv.torture.rooms == 0 && money >= 10000
                                 && cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) == 3
                                 && !isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom));
        bool rearCombatCdOk = (tactics->lastRearCombatBuildTick == 0u || tick < tactics->lastRearCombatBuildTick
                               || (tick - tactics->lastRearCombatBuildTick) >= 150u);
        bool richCombatRear = (combatNow && money >= 12000 && rearCombatCdOk);
        bool openLairParallel = (!combatNow && inv.lair.functionalRooms == 0 && money >= 2700);
        bool openHatchParallel = (!combatNow && inv.library.rooms > 0 && inv.hatchery.rooms == 0 && money >= 2700);
        // v30.0 Wave E5-12 (S8-05): Align UtilityBus gate with tickParallelRoomBuilder opening Library & Pit!
        bool openLibParallel = (!combatNow && inv.library.rooms == 0 && money >= 5400);
        bool openPitParallel = (!combatNow && inv.library.rooms > 0 && inv.combatPit.rooms == 0
                                && tick < 700u && money >= 11000);
        if (tactics->parallelRoomType != 0u
            || urgentTortureNow
            || richCombatRear
            || openLairParallel
            || openHatchParallel
            || openLibParallel
            || openPitParallel
            || (!combatNow && ((money >= 4000 && impCntP >= 5 && activeDigP < impCntP)
                               || (money >= 18000 && getTask(cp) >= 1 && getTask(cp) <= 3)))) {
            int parUrg = (tactics->parallelRoomType != 0u) ? 800 : (combatNow ? 730 : 770);
            add(parUrg, &tickParallelRoomBuilder);
        }
    }

    // 5d. v28.0 Phase A (A6): Honest Low-APM Post-CTA Hand-Redistribute (1-2 units every 4t on leftover budget)
    if (smartRoleMicro() && tactics->postCtaRedistributeUntilTick > tick
        && (tactics->postCtaRedistributeUntilTick - tick) <= 1000u
        && (cp->flags & MCPF_CallToArmsInUse) == 0) {
        add(tactics->postCtaWasHeartDanger ? 890 : 680, &tickPostCtaHandRedistribute);
    }

    // 6. BridgeBuilder: water/lava expansion & gold bridges (760)
    if (smartBridgeBuilder() && tick >= 900u
        && (tactics->lastBridgeBuildTick == 0u || tick < tactics->lastBridgeBuildTick
            || (tick - tactics->lastBridgeBuildTick) >= 90u)) {
        add(760, &tickSmartBridgeBuilder);
    }

    // 7. GraveyardVampires: haul corpses before decay (740, strictly above LooseGold!)
    if (smartGraveyardVampires() && inv.graveyard.rooms > 0) {
        add(740, &tickSmartGraveyardVampires);
    }

    // 8. ForwardTreasury, Heart Treasury Pocket (790 when Heart near cap!) & Gem Seam 8-Tile Treasury Ring (710)
    if (smartForwardTreasury() && money >= 2000
        && (tactics->lastForwardTreasuryTick == 0u || tick < tactics->lastForwardTreasuryTick
            || (tick - tactics->lastForwardTreasuryTick) >= 180u)) {
        bool urgentHeartPocket = (inv.treasury.rooms == 0 && money >= 11000);
        add(urgentHeartPocket ? 790 : 710, &tickSmartForwardTreasury);
    }

    // 9. OffensiveCloser: Tremor wall-breach dig (840), flanking breach & proactive closer CTA (700/745)
    // v30.0 Wave E15-P1-9 (BUG-S8-01): Unblock UtilityBus on pendingTremorDig, flankDigDue (240u) OR proCtaDue (150u)!
    if (smartOffensiveCloser() && !isPeaceTruceActive(tick)) {
        bool pendingTremorDig = (tactics->pendingBreachDigX >= 0 && tactics->pendingBreachDigTick > 0u
                                 && tick >= tactics->pendingBreachDigTick);
        bool flankDigDue = (tick >= 3600u
                            && (tactics->lastFlankDigTick == 0u || tick < tactics->lastFlankDigTick
                                || (tick - tactics->lastFlankDigTick) >= 240u));
        bool proCtaDue = (tick >= 2400u && (cp->flags & MCPF_CallToArmsInUse) == 0
                          && (tactics->lastProactiveCtaTick == 0u || tick < tactics->lastProactiveCtaTick
                              || (tick - tactics->lastProactiveCtaTick) >= 150u));
        if (pendingTremorDig || flankDigDue || proCtaDue) {
            int u = pendingTremorDig
                    ? 840
                    : ((tactics->stalemateBreakActive
                        || tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage) ? 745 : 700);
            add(u, &tickSmartOffensiveCloser);
        }
    }

    // 9b. v27.0 Wave 2 Breach Orchestrator (Feint & Pincer + Horny Spearhead!)
    if (!isPeaceTruceActive(tick) && tick >= 4800u && (tactics->feintActive || tactics->hornySpearheadActive
                          || tactics->stalemateBreakActive
                          || tactics->activeGambit == PlayerTactics::GambitKind::FlankVectorShift
                          || tactics->activeTempoMode == PlayerTactics::TempoModeKind::ExposedRear)) {
        int bu = (tactics->feintActive || tactics->hornySpearheadActive) ? 875 : 750;
        add(bu, &tickSmartBreachOrchestrator);
    }

    // 10. ManaTileFocus: capture nearby neutral mana vaults (740 in StrangleMapControl, 680 hungry, else 540)
    if (manaTileFocus()) {
        int mu = (tactics->activeTempoMode == PlayerTactics::TempoModeKind::StrangleMapControl) ? 740
                 : ((manaPct < 55 || sit.netManaPerSec < 350) ? 680 : 540);
        add(mu, &tickManaTileFocus);
    }

    // 11. RosterCulling (v28.0 Phase B): lift instantTrashMode priority 660 -> 830 so Goblins(7)/Fireflies(12)
    //     get kicked promptly instead of lingering 30-90s in midgame! (Always gated by tech room inside workers.cpp.)
    if (smartRosterCulling()) {
        bool hasInstantTrash = smartEarlyRosterSculpt()
                               && (cp->cplayer->GetNumberOfCreaturesOfType(7u) > 0u
                                   || cp->cplayer->GetNumberOfCreaturesOfType(12u) > 0u);
        if (hasInstantTrash || !sit.valid || sit.combatCount >= 6) {
            bool brokeDroughtUrgent = (!tactics->gemEconomyOnline && tactics->unhappyCount >= 5
                                       && tactics->brokeDroughtSinceTick > 0u && tick >= tactics->brokeDroughtSinceTick
                                       && (tick - tactics->brokeDroughtSinceTick) >= 1800u);
            add(hasInstantTrash ? 830 : (brokeDroughtUrgent ? 760 : 560), &tickSmartRosterCulling);
        }
    }

    // 12. LooseGoldPickup: high priority when broke OR when stacking gold onto Heart without a Treasury (690),
    //     otherwise low-priority cleanup (380) so it never starves Graveyard, Bridges, Closer or Scouting.
    if (smartLooseGoldPickup()) {
        dk2::CRoom *trChk = nullptr;
        bool needHeartStack = (cp->cplayer->findRoomOfType(CRoom_typeId_Treasury, &trChk) == 0);
        add((money < 2500 || needHeartStack) ? 690 : 380, &tickLooseGoldPickup);
    }

    // 13. v29.0 A6-5: Smart Imp Dig-Ferry (strictly non-teleport Lv1-3 Imps, chebDist>=10, 3-level combat parity!)
    //     Low urgency (520 normal, 660 when broke/gold-stall) so combat/0xD8 rescue/prisoner-haul ALWAYS win!
    if (!sit.heartInDanger && (tactics->lastDigFerryTick == 0u || tick < tactics->lastDigFerryTick
                               || (tick - tactics->lastDigFerryTick) >= 150u)) {
        add((money < 4000) ? 660 : 520, &tickSmartImpDigFerry);
    }

    // 14. v29.0 A7-4: Release Imps trapped inside own CombatPit / Prison (60t CD)
    if (tactics->lastStuckImpCheckTick == 0u || tick < tactics->lastStuckImpCheckTick
        || (tick - tactics->lastStuckImpCheckTick) >= 60u) {
        add(640, &tickReleaseTrappedImps);
    }

    // 15. v29.0 A7-6 + A11-5 + Wave E16b-6: Active Turret / Magic Door Assault (blocked during Peace Truce!)
    if (!isPeaceTruceActive(tick) && !sit.heartInDanger && tactics->visHostileDeviceCount > 0u
        && tick >= tactics->nextTurretAssaultTick) {
        add(770, &tickActiveTurretAssault);
    }

    // Sort descending by urgency (stable via tieOrder)
    for (int i = 1; i < count; ++i) {
        BusEntry key = entries[i];
        int j = i - 1;
        while (j >= 0 && (entries[j].urgency < key.urgency
                          || (entries[j].urgency == key.urgency && entries[j].tieOrder > key.tieOrder))) {
            entries[j + 1] = entries[j];
            --j;
        }
        entries[j + 1] = key;
    }

    // Safety Contract #6: iterate with fallback until budgetLeft is consumed or all candidates tried.
    for (int i = 0; i < count && budgetLeft > 0; ++i) {
        budgetLeft = entries[i].fn(cp, budgetLeft);
    }
    return budgetLeft;
}

