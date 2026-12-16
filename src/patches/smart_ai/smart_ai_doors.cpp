#include "smart_ai_internal.h"

using namespace patch::smart_ai::detail;

// ============================================================================
// v11.2 Stage 2 Options: Task Audit, Mana Arbitrage, Anti-Stagnation,
// Post-Skirmish Recovery & Fair Combat Adaptation
// ============================================================================

bool patch::smart_ai::smartManaArbitrage() {
    return o_smart_mana_arbitrage.get();
}

bool patch::smart_ai::smartAntiStagnation() {
    return o_smart_anti_stagnation.get();
}

bool patch::smart_ai::postSkirmishRecovery() {
    return o_post_skirmish_recovery.get();
}

int patch::smart_ai::postSkirmishWindowTicks() {
    return std::clamp(o_post_skirmish_window_ticks.get(), 60, 1200);
}

bool patch::smart_ai::fairCombatAdaptation() {
    return o_fair_combat_adaptation.get();
}

// ============================================================================
// v12.1 Stage 1 Options: Situation Model & Symmetric AI Telemetry
// ============================================================================

bool patch::smart_ai::smartSituationModel() {
    return o_smart_situation_model.get();
}

bool patch::smart_ai::aiTelemetrySnapshots() {
    return o_ai_telemetry_snapshots.get();
}

int patch::smart_ai::aiTelemetryIntervalTicks() {
    return std::clamp(o_ai_telemetry_interval_ticks.get(), 30, 3600);
}

bool patch::smart_ai::smartDoctrinePlanner() {
    return o_smart_doctrine_planner.get();
}

bool patch::smart_ai::smartTickBudget() {
    return o_smart_tick_budget.get();
}

bool patch::smart_ai::smartOperationalPlanner() {
    return o_smart_operational_planner.get();
}

bool patch::smart_ai::shouldSuppressVanillaAction(dk2::MyComputerPlayer *cp, int vanillaKind) {
    if (!enabled() || !smartTickBudget() || !cp || !cp->cplayer) return false;
    if (!g_aiState.tickBudgetInitLogged) {
        g_aiState.tickBudgetInitLogged = true;
        aiLog("[smart_ai] smart-tick-budget enabled: suppressing overlapping vanilla RNG micro & reserving macro slot");
    }
    switch (vanillaKind) {
    case 1:  // def_5000A0
        return smartArenaTactics() || smartRoleMicro();
    case 2:  // fun_503690 (vanilla research creature scatter)
        return smartRoleMicro();
    case 3:  // fun_5006D0 (vanilla happy/workshop creature scatter)
        return smartRoleMicro() || smartChokepointDefense();
    default:
        return false;
    }
}

// ============================================================================
// v12.3 Options: Tactical Patterns, Spell Value, Topology Fortify & Logging
// ============================================================================

bool patch::smart_ai::smartTacticalPatterns() {
    return o_smart_tactical_patterns.get();
}

bool patch::smart_ai::smartSpellValue() {
    return o_smart_spell_value.get();
}

bool patch::smart_ai::smartTopologyFortify() {
    return o_smart_topology_fortify.get();
}

bool patch::smart_ai::smartContextLogging() {
    return o_smart_context_logging.get();
}

// ============================================================================
// v12.4 Options: Outcome Self-Reflection, Fair Opponent Profiling & Dig Logistics
// ============================================================================

bool patch::smart_ai::smartOutcomeReflection() {
    return o_smart_outcome_reflection.get();
}

bool patch::smart_ai::fairOpponentProfiling() {
    return o_fair_opponent_profiling.get();
}

bool patch::smart_ai::smartDigLogistics() {
    return o_smart_dig_logistics.get();
}

void patch::smart_ai::noteTaskTimeout(dk2::MyComputerPlayer *cp, int prevTask) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world) return;
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return;

    uint32_t tick = cp->world->getGameTick();
    int rt = (int) (cp->currentRoomToBuild & 0x7Fu);
    if (rt == 0 && (cp->flags & MCPF_NextRoomToBuildSet) != 0) {
        rt = (int) (cp->nextRoomToBuild & 0x7Fu);
    }
    if (rt > 0 && rt < 32 && (prevTask == 1 || prevTask == 2 || prevTask == 3 || prevTask == 7)) {
        bool isCriticalRoom = (rt == kRoomLair || rt == kRoomHatchery
                               || rt == kRoomLibrary || rt == kRoomCombatPit);
        // v15.0 + v17.3: For critical core rooms, try Direct 3x3 Room Placer on the VERY FIRST timeout
        // (and carve a 3x3 pocket if no open 3x3 floor exists!) instead of banning Library for 2,250 ticks!
        if ((prevTask == 1 || prevTask == 2 || prevTask == 3)
            && (isCriticalRoom || tactics->roomBuildFailCount[rt] >= 1u)) {
            if (tryBuildPlannedRoomDirectly(cp, *tactics, rt, tick)) {
                tactics->roomBuildFailCount[rt] = 0;
                tactics->roomBuildCooldownUntil[rt] = 0;
                cp->currentRoomToBuild = 0;
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                return;
            }
            if (isCriticalRoom) {
                tryCarveRoomPocketNearBase(cp, *tactics, rt, tick);
            }
        }
        if (tactics->roomBuildFailCount[rt] < 250u) ++tactics->roomBuildFailCount[rt];
        tactics->roomBuildCooldownUntil[rt] = tick + (isCriticalRoom ? 150u : 450u);
    }
    if (smartOutcomeReflection()) {
        ++tactics->outcome.buildTimeoutsWindow;
    }
    aiLog("[smart_ai] task-timeout: player=%d tick=%u prevTask=%d room=%d(%s) fails=%u",
          (int) cp->cplayer->f0_tagId, tick, prevTask, rt,
          rt > 0 ? friendlyRoomName(rt) : "none",
          (rt > 0 && rt < 32) ? (unsigned) tactics->roomBuildFailCount[rt] : 0u);
}

bool patch::smart_ai::smartSiegeDefense() {
    return o_smart_siege_defense.get();
}

bool patch::smart_ai::smartEndgameEconomy() {
    return o_smart_endgame_economy.get();
}

bool patch::smart_ai::isSiegeCombatAlarmActive(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !smartSiegeDefense() || !cp || !cp->cplayer) return false;
    PlayerTactics *tactics = findOrCreateTactics(cp);
    return tactics && tactics->siegeAlarmActive;
}

bool patch::smart_ai::smartArenaFirstEconomy() {
    return o_smart_arena_first_economy.get();
}

bool patch::smart_ai::arenaForbidSkeletons() {
    return o_arena_forbid_skeletons.get();
}

bool patch::smart_ai::arenaWarlockResearchSynergy() {
    return o_arena_warlock_research_synergy.get();
}

bool patch::smart_ai::impManaDiscipline() {
    return o_imp_mana_discipline.get();
}

int patch::smart_ai::impDisciplineMinManaPercent() {
    return std::clamp(o_imp_discipline_min_mana_percent.get(), 10, 70);
}

bool patch::smart_ai::isCreatureInCombatPit(const dk2::CCreature *creature) {
    if (!creature) return false;
    if (isValidRoomTag(creature->roomId)) {
        const dk2::CRoom *room = (const dk2::CRoom *) dk2::sceneObjects[creature->roomId];
        if (room && !room->destroyed && !room->beingDeleted) {
            return room->typeId == CRoom_typeId_CombatPit;
        }
    }
    return (creature->stateFlags & 0x00008000u) != 0;
}

bool patch::smart_ai::isThreatNearHeart(dk2::MyComputerPlayer *cp, uint16_t threatX, uint16_t threatY) {
    if (!cp || !cp->cplayer) return false;
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return false;
    int r = std::max(8, heartRadius() + 4);
    int dx = (int) threatX - (int) heart->x;
    int dy = (int) threatY - (int) heart->y;
    return dx * dx + dy * dy <= r * r;
}

bool patch::smart_ai::hasRealCombat(dk2::MyComputerPlayer *cp) {
    if (!enabled()) return cp && cp->cplayer && (hasActiveThreat(cp) || (cp->flags & MCPF_FightGoingOn) != 0);
    return hasRealCombatImpl(cp);
}

bool patch::smart_ai::smartPaydayRoomBudget() {
    return enabled() && o_smart_payday_room_budget.get();
}

bool patch::smart_ai::strictFogDeepExploration() {
    return enabled() && o_strict_fog_deep_exploration.get();
}

bool patch::smart_ai::smartDigQueueCleanup() {
    return enabled() && o_smart_dig_queue_cleanup.get();
}

bool patch::smart_ai::smartArenaRotation() {
    return enabled() && o_smart_arena_rotation.get();
}

int patch::smart_ai::createGoldMinManaPercent() {
    return std::clamp(o_create_gold_min_mana_percent.get(), 0, 90);
}

bool patch::smart_ai::unconsciousRescueInCombat() {
    return enabled() && o_unconscious_rescue_in_combat.get();
}

bool patch::smart_ai::manaExpansionFocus() {
    return enabled() && o_mana_expansion_focus.get();
}

bool patch::smart_ai::smartHealLightningSynergy() {
    return enabled() && o_smart_heal_lightning_synergy.get();
}

bool patch::smart_ai::smartTrapChains() {
    return enabled() && o_smart_trap_chains.get();
}

bool patch::smart_ai::smartTacticalDrop() {
    return enabled() && o_smart_tactical_drop.get();
}

bool patch::smart_ai::matchAnalyticsSummary() {
    return enabled() && o_match_analytics_summary.get();
}

bool patch::smart_ai::smartRosterCulling() {
    return enabled() && o_smart_roster_culling.get();
}

bool patch::smart_ai::smartBreachDetection() {
    return enabled() && o_smart_breach_detection.get();
}

bool patch::smart_ai::smartWaveDefense() {
    return enabled() && o_smart_wave_defense.get();
}

bool patch::smart_ai::smartTimingPressure() {
    return enabled() && o_smart_timing_pressure.get();
}

bool patch::smart_ai::smartElitePullout() {
    return enabled() && o_smart_elite_pullout.get();
}

bool patch::smart_ai::smartPrisonTorturePriority() {
    return enabled() && o_smart_prison_torture_priority.get();
}

bool patch::smart_ai::smartLibraryGrowth() {
    return enabled() && o_smart_library_growth.get();
}

bool patch::smart_ai::smartBurstWaveDrop() {
    return enabled() && o_smart_burst_wave_drop.get();
}

bool patch::smart_ai::smartOffensiveCloser() {
    return enabled() && o_smart_offensive_closer.get();
}

bool patch::smart_ai::smartTacticalDoors() {
    return enabled() && o_smart_tactical_doors.get();
}

bool patch::smart_ai::smartGraveyardVampires() {
    return enabled() && o_smart_graveyard_vampires.get();
}

bool patch::smart_ai::smartOpeningImpRamp() {
    return enabled() && o_smart_opening_imp_ramp.get();
}

bool patch::smart_ai::smartImpDangerUntag() {
    return enabled() && o_smart_imp_danger_untag.get();
}

bool patch::smart_ai::smartWorkshopBudgetGuard() {
    return enabled() && o_smart_workshop_budget_guard.get();
}

bool patch::smart_ai::smartEarlyRosterSculpt() {
    return enabled() && o_smart_early_roster_sculpt.get();
}

// ============================================================================
// v14.0 Stage 1: Burst-Wave Drop, Offensive Closer, Tactical Doors & Graveyard->Vampires
// ============================================================================

int patch::smart_ai::computeBurstDefenseBonus(dk2::MyComputerPlayer *cp,
                                              uint16_t threatX, uint16_t threatY,
                                              bool heartUnderAttack) {
    if (!enabled() || !smartBurstWaveDrop()) return 0;
    if (!cp || !cp->cplayer || !cp->world) return 0;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return 0;

    uint32_t tick = cp->world->getGameTick();
    if (tactics->lastBurstDropTick != 0u && tick >= tactics->lastBurstDropTick
        && (tick - tactics->lastBurstDropTick) < 20u) {
        return 0;
    }

    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    int visEnemies = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, (int) threatX, (int) threatY, 7);
    // v25.0b (#10) + v26.0 (#11c + Wave 4D Consolidation): Detect visible Possessed intruder OR enemy Horned Reaper!
    bool possessedAssassin = false;
    bool enemyReaperNearThreat = !heartUnderAttack
                                 && isVisibleEnemyReaperNear(cp, visGrid, visW, visH, (int) threatX, (int) threatY, 9);
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && !possessedAssassin; ) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        pTag = other->nextIdx;
        if (other == cp->cplayer || other->status != 0) continue;
        if (!isHostileKeeperId(cp, other->f0_tagId)) continue;
        if (other->creaturePossessed > 0u && other->creaturePossessed < 4096u
            && dk2::sceneObjectsPresent[other->creaturePossessed]) {
            dk2::CCreature *pc = (dk2::CCreature *) dk2::sceneObjects[other->creaturePossessed];
            if (pc && pc->f3C_health > 0) {
                int px = (int) (pc->f16_pos.x >> 12);
                int py = (int) (pc->f16_pos.y >> 12);
                if (isGridCellVisible(visGrid, visW, visH, px, py)
                    && std::max(std::abs(px - (int) threatX), std::abs(py - (int) threatY)) <= 9) {
                    possessedAssassin = true;
                }
            }
        }
    }
    // Anti-Horny: NEVER feed burst-wave defender drops straight into an invulnerable enemy Horned Reaper
    // away from our Heart — let the enemy burn their 100k mana hitting empty ground/doors!
    if (enemyReaperNearThreat && !heartUnderAttack) {
        return 0;
    }
    if (!heartUnderAttack && !possessedAssassin && visEnemies < 3) {
        return 0;
    }

    int healthyAvailable = 0;
    uint16_t myTag = cp->cplayer->f0_tagId;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c) || !c->_belongsTo(myTag)) continue;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
        if ((c->stateFlags & 0x00200001u) != 0) continue;
        if (creatureHealthPercent(c) < ((heartUnderAttack || possessedAssassin) ? 30 : 55)) continue;
        ++healthyAvailable;
    }
    if (healthyAvailable < (possessedAssassin ? 2 : 4)) return 0;

    tactics->lastBurstDropTick = tick;
    ++tactics->burstDropCount;
    int bonus = possessedAssassin ? 3 : 2;
    if (shouldLogThrottled(tactics->burstDropLogSet, tactics->lastBurstDropLogTick, tick, 120u)) {
        aiLog("[smart_ai] burst-wave-drop: player=%d tick=%u threat=(%u,%u) visEnemies=%d heart=%d poss=%d avail=%d bonus=+%d (total=%d)",
              (int) myTag, tick, (unsigned) threatX, (unsigned) threatY,
              visEnemies, (int) heartUnderAttack, (int) possessedAssassin, healthyAvailable, bonus, tactics->burstDropCount);
    }
    return bonus;
}

char patch::smart_ai::tickSmartOffensiveCloser(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartOffensiveCloser()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    // v23.1: Execute delayed wall-breach dig 3 ticks AFTER Tremor so the engine has actually
    // converted the enemy ReinforcedWall into soft diggable earth (fixes same-tick dug=0!).
    if (tactics->pendingBreachDigX >= 0 && tactics->pendingBreachDigTick > 0u
        && tick >= tactics->pendingBreachDigTick) {
        int px = (int) tactics->pendingBreachDigX;
        int py = (int) tactics->pendingBreachDigY;
        tactics->pendingBreachDigX = -1;
        tactics->pendingBreachDigY = -1;
        tactics->pendingBreachDigTick = 0u;
        int sx = -1, sy = -1, fdSq = INT32_MAX;
        int dug = dispatchDigCorridorToward(cp, px, py, 6, sx, sy, fdSq);
        if (dug > 0) {
            aiLog("[smart_ai] tremor-wall-breach-dig: player=%d tick=%u tagged %d softened tile(s) at (%d,%d) -> (%d,%d)",
                  (int) cp->cplayer->f0_tagId, tick, dug, sx, sy, px, py);
        }
    }
    if (tick < 2400u || tactics->situation.heartInDanger) return tendancySpeedLeft;

    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;

    int living = countLivingCombatCreatures(cp);
    int avgHp = tactics->situation.avgHpPct;
    if (living < 8 || avgHp < 70) return tendancySpeedLeft;

    RoomInventory closerInv;
    collectRoomInventory(cp, closerInv);
    if (!hasLibraryOrUnavailable(cp, closerInv)) return tendancySpeedLeft;

    // Select best honestly discovered enemy base/room/contact from fair EnemyContactMemory
    // v27.0 Wave 1: On 3P/4P maps (multiple contacts), prioritize finishing off the WEAKEST discovered neighbor
    // (lower observedPower) to break 4P stalemates!
    int bestTargetX = -1, bestTargetY = -1;
    int bestTargetScore = INT32_MIN;
    int bestObsPwr = 0;
    int seenEnemyCnt = countSeenEnemyContacts(*tactics);
    for (int i = 0; i < 16; ++i) {
        const PlayerTactics::EnemyContactMemory &mem = tactics->enemyMemory[i];
        if (!mem.seen) continue;
        uint32_t age = (tick >= mem.lastContactTick) ? (tick - mem.lastContactTick) : 0u;
        if (age > 4800u && !mem.hasDiscoveredRoom && !mem.hasDiscoveredHeart) continue;
        int tx = mem.hasDiscoveredHeart ? (int) mem.discoveredHeartX
                 : (mem.hasDiscoveredRoom ? (int) mem.discoveredRoomX : (int) mem.lastContactX);
        int ty = mem.hasDiscoveredHeart ? (int) mem.discoveredHeartY
                 : (mem.hasDiscoveredRoom ? (int) mem.discoveredRoomY : (int) mem.lastContactY);
        if (tx <= 2 || ty <= 2) continue;
        int sc = (mem.hasDiscoveredHeart ? 620 : (mem.hasDiscoveredRoom ? 400 : 120))
                 - (int) std::min<uint32_t>(age / 30u, 200u);
        if (seenEnemyCnt >= 2 && mem.observedPower > 0) {
            sc += std::clamp(220 - mem.observedPower / 12, 0, 220);
        }
        if (sc > bestTargetScore) {
            bestTargetScore = sc;
            bestTargetX = tx;
            bestTargetY = ty;
            bestObsPwr = mem.observedPower;
        }
    }
    if (bestTargetX < 0 || bestTargetY < 0) return tendancySpeedLeft;

    // ------------------------------------------------------------------------
    // v22.2 + v27.0 Wave 1 PHASE A: PROACTIVE FIRST-STRIKE, COUNTER-PUSH & HEART CLOSE-OUT CTA
    // Uses BeliefBlackboard (zero redundant full-army scan!) + NecroLord/4P stalemate close-out!
    // ------------------------------------------------------------------------
    bool ctaActiveNow = ((cp->flags & MCPF_CallToArmsInUse) != 0);
    int manaPctNow = (cp->cplayer->maxMana > 0)
                     ? (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana)
                     : 0;
    // v26.0 Wave 4D (#29b) + v27.0: Don't hijack an active 120t Feint & Pincer with a premature front CTA!
    if (!ctaActiveNow && !tactics->feintActive && !tactics->situation.heartInDanger
        && tactics->situation.fightingCount * 3 <= living
        && cp->cplayer->fun_4BAFA0(kSpellCallToArms) == 3
        && manaPctNow >= 22 && avgHp >= 72
        && (tactics->lastProactiveCtaTick == 0u || tick < tactics->lastProactiveCtaTick
            || (tick - tactics->lastProactiveCtaTick) >= 360u)) {
        auto arch = tactics->archetype;
        const PlayerTactics::BeliefBlackboard &bb = refreshBeliefBlackboard(cp, *tactics);
        int minPushArmy = (arch == PlayerTactics::KeeperArchetype::TempoAggressor
                           || arch == PlayerTactics::KeeperArchetype::SiegeBreaker
                           || arch == PlayerTactics::KeeperArchetype::BloodWarlord
                           || arch == PlayerTactics::KeeperArchetype::NecroLord) ? 9
                          : ((arch == PlayerTactics::KeeperArchetype::GoldenTycoon) ? 12 : 11);
        int ownPwr = bb.ownCombatPower;
        int killsTot = std::max(0, (int) cp->cplayer->statictics.enemyCreaturesKilled);
        bool counterPushReady = isPostSkirmishWindowActive(tactics, tick) && living >= 8
                                && ownPwr >= std::max(300, bestObsPwr);
        bool necroCloserPush = (arch == PlayerTactics::KeeperArchetype::NecroLord
                                && living >= 10 && bb.avgCombatLevelX10 >= 32
                                && (killsTot >= tactics->totalArmyLosses + 4 || ownPwr >= std::max(300, bestObsPwr)));
        bool multiFrontFinisher = (seenEnemyCnt >= 2 && (living >= 18 || bb.avgCombatLevelX10 >= 42)
                                   && ownPwr * 100 >= std::max(300, bestObsPwr) * 110);
        bool dominancePush = necroCloserPush || multiFrontFinisher || tactics->stalemateBreakActive
                             || (tactics->activeGambitPhase == PlayerTactics::GambitPhase::Execute && living >= 10)
                             || ((living >= minPushArmy)
                                 && (tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage
                                     || killsTot >= tactics->totalArmyLosses + 8
                                     || ownPwr * 100 >= std::max(300, bestObsPwr) * 120
                                     || (tick >= 4800u && living >= minPushArmy + 3)));
        if (tactics->lanchesterHoldActive && !tactics->stalemateBreakActive && !counterPushReady) {
            dominancePush = false;
        }
        if (counterPushReady || dominancePush) {
            // v27.0 Wave 2: If frontal target is a high-threat killbox (>=180) and VulnerabilityMap found
            // a softer flank target, automatically shift push vector onto the vulnerable flank!
            int pushX = bestTargetX;
            int pushY = bestTargetY;
            if (tactics->influence.valid
                && (sampleInfluenceThreat(*tactics, bestTargetX, bestTargetY) >= 180
                    || tactics->stalemateBreakActive
                    || tactics->activeGambit == PlayerTactics::GambitKind::FlankVectorShift
                    || tactics->activeTempoMode == PlayerTactics::TempoModeKind::ExposedRear)) {
                uint16_t flX = 0, flY = 0;
                int flSc = 0;
                if (findBestVulnerabilityFlankTarget(*tactics, 0, 0, 0, flX, flY, flSc) && flSc >= 85) {
                    pushX = (int) flX;
                    pushY = (int) flY;
                }
            }
            tactics->fairCtaTargetX = (uint16_t) pushX;
            tactics->fairCtaTargetY = (uint16_t) pushY;
            tactics->lastProactiveCtaTick = tick;
            char afterCta = patch::smart_ai::tickFairCallToArmsStart(cp, tendancySpeedLeft);
            if (afterCta < tendancySpeedLeft) {
                tactics->lastMajorAttackTick = tick;
                ++tactics->proactiveCtaCount;
                aiLog("[smart_ai] proactive-tempo-push: player=%d tick=%u mode=%s target=(%d,%d) army=%d avgHp=%d%% ownPwr=%d obsPwr=%d (total=%d)",
                      (int) cp->cplayer->f0_tagId, tick,
                      counterPushReady ? "counter-push"
                                       : (tactics->stalemateBreakActive ? "stalemate-flank-break" : "first-strike-closeout"),
                      pushX, pushY, living, avgHp, ownPwr, bestObsPwr, tactics->proactiveCtaCount);
                return afterCta;
            }
        }
    }

    // ------------------------------------------------------------------------
    // v22.2 + v26.0 Wave 4D (#30) PHASE B: PRO WALL-BREACH TREMOR (STRICTLY OFFENSIVE SIEGE TOOL!)
    // Require mana >= 55% & PressAdvantage, 900t cooldown (1,500t after dug==0 via honest lastBreachDugZero),
    // radius <= 4 around lastBreachWallX/Y, and invalidateTickCaches() after shattering!
    // ------------------------------------------------------------------------
    uint32_t breachTremorCd = tactics->lastBreachDugZero ? 1500u : 900u;
    if (spellAllowTremor() && cp->cplayer->fun_4BAFA0(kSpellTremor) == 3
        && tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage
        && manaPctNow >= 55 && cp->cplayer->mana >= 55000 && living >= 9
        && (tactics->lastBreachTremorTick == 0u || tick < tactics->lastBreachTremorTick
            || (tick - tactics->lastBreachTremorTick) >= breachTremorCd)
        && cp->cplayer->GetNumberOfCreaturesOfType(1u) >= 3) {
        int visW = 0, visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
        int mapW = (int) cp->world->cmap.width;
        int mapH = (int) cp->world->cmap.height;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int wallX = -1, wallY = -1, bestWallDist = INT32_MAX;
        int sMinX = std::max(2, bestTargetX - 10), sMaxX = std::min(mapW - 3, bestTargetX + 10);
        int sMinY = std::max(2, bestTargetY - 10), sMaxY = std::min(mapH - 3, bestTargetY + 10);
        for (int y = sMinY; y <= sMaxY; ++y) {
            for (int x = sMinX; x <= sMaxX; ++x) {
                if (!isGridCellVisible(visGrid, visW, visH, x, y)) continue;
                dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                if (!me || me->arr6DA4A8_idx != kTerrainReinforcedWall) continue;
                uint16_t owner = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                if (owner == 0 || owner == myTag || owner == dk2::g_neutralPlayerId) continue;
                if (!cp->cplayer->fun_4BF390(owner)) continue;
                // v22.8 Zero-Waste Breach Tremor: skip recently blasted wall & REQUIRE an openly reachable
                // imp approach tile within <= 2 tiles (or own claimed floor within <= 4 tiles) BEFORE spending 30k mana!
                if (tactics->lastBreachWallX >= 0 && tactics->lastBreachTremorTick > 0u
                    && tick >= tactics->lastBreachTremorTick && (tick - tactics->lastBreachTremorTick) < 1800u
                    && std::max(std::abs(x - (int) tactics->lastBreachWallX),
                                std::abs(y - (int) tactics->lastBreachWallY)) <= 4) {
                    continue;
                }
                bool impCanReachWall = false;
                for (int wy = std::max(2, y - 2); wy <= std::min(mapH - 3, y + 2) && !impCanReachWall; ++wy) {
                    for (int wx = std::max(2, x - 2); wx <= std::min(mapW - 3, x + 2); ++wx) {
                        if (wx == x && wy == y) continue;
                        if (isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) wx, (uint16_t) wy)) {
                            impCanReachWall = true;
                            break;
                        }
                    }
                }
                if (!impCanReachWall) continue;
                // v27.0 Wave 2: Weight Tremor wall-breach target by VulnerabilityMap & ThreatMap
                // so we shatter walls adjacent to vulnerable Heart/Library/Pit rather than a heavy killbox!
                int d = std::abs(x - bestTargetX) + std::abs(y - bestTargetY);
                int wallCost = d * 10;
                if (tactics->influence.valid) {
                    wallCost -= sampleInfluenceVulnerability(*tactics, x, y);
                    wallCost += sampleInfluenceThreat(*tactics, x, y) / 2;
                }
                if (wallCost < bestWallDist) {
                    bestWallDist = wallCost;
                    wallX = x;
                    wallY = y;
                }
            }
        }
        if (wallX >= 0) {
            dk2::Vec3i tPos = {((int) wallX << 12) + 2048, ((int) wallY << 12) + 2048, 0};
            if (cp->cplayer->fun_4BBD30(kSpellTremor, &tPos, nullptr)) {
                invalidateTickCaches(cp);
                tactics->lastBreachTremorTick = tick;
                tactics->lastBreachWallX = (int16_t) wallX;
                tactics->lastBreachWallY = (int16_t) wallY;
                tactics->pendingBreachDigX = (int16_t) wallX;
                tactics->pendingBreachDigY = (int16_t) wallY;
                tactics->pendingBreachDigTick = tick + 3u;
                ++tactics->breachTremorCount;
                int sx = -1, sy = -1, fdSq = INT32_MAX;
                int dug = dispatchDigCorridorToward(cp, wallX, wallY, 5, sx, sy, fdSq);
                tactics->lastBreachDugZero = (dug == 0);
                aiLog("[smart_ai] tremor-wall-breach: player=%d tick=%u shattered enemy ReinforcedWall at (%d,%d) dug=%d mana=%d (total=%d)",
                      (int) myTag, tick, wallX, wallY, dug, cp->cplayer->mana, tactics->breachTremorCount);
                return (char) (tendancySpeedLeft - 1);
            }
        }
    }

    // ------------------------------------------------------------------------
    // v22.2 PHASE C: PARALLEL UNEXPECTED-ANGLE FLANK DIGS
    // Distract enemy with main army on Front A while digging from an unexpected flank B
    // (3 rotating angles: Wide Left +12, Wide Right -12, Deep Backdoor Wraparound)!
    // ------------------------------------------------------------------------
    bool parallelFlankArch = (tactics->synergy.flankBreachBias >= 55
                              || tactics->synergy.guerillaRaidWeight >= 55
                              || tactics->synergy.siegeWeight >= 55
                              || tactics->synergy.assassinWeight >= 55);
    // v24.1: Stop non-flanker archetypes from spamming tunnels in every direction every 18s on 3P/4P maps!
    uint32_t flankDigCd = parallelFlankArch ? 540u : 900u;
    if (tactics->lastFlankDigTick != 0u && tick >= tactics->lastFlankDigTick
        && (tick - tactics->lastFlankDigTick) < flankDigCd) {
        return tendancySpeedLeft;
    }
    bool hasBlockedCta = false;
    for (int bi = 0; bi < 8; ++bi) {
        if (tactics->ctaBlockedTargets[bi].used && tactics->ctaBlockedTargets[bi].expireTick > tick) {
            hasBlockedCta = true;
            break;
        }
    }
    // v26.0 Wave 4F (#42): Allow anti-turtle flank digging at living >= 7 when PressAdvantage + blocked CTA!
    int minFlankLiving = (hasBlockedCta && tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage) ? 7 : 10;
    bool allowDuringDistraction = parallelFlankArch && (ctaActiveNow || hasRealCombatImpl(cp)) && living >= minFlankLiving;
    if (hasRealCombatImpl(cp) && !allowDuringDistraction) return tendancySpeedLeft;
    if (tactics->paydayTight && living < 12) return tendancySpeedLeft;
    if (living < minFlankLiving || avgHp < 72) return tendancySpeedLeft;
    if (cp->cplayer->GetNumberOfCreaturesOfType(1u) < 4) return tendancySpeedLeft;
    if (cp->cplayer->taskStack && cp->cplayer->taskStack->numberInTaskList[1] >= 10) return tendancySpeedLeft;

    bool directBlockedOrFortified = hasBlockedCta
                                    || allowDuringDistraction
                                    || hasExploredBarrier(cp->world, tactics,
                                                          (int) heart->x, (int) heart->y,
                                                          bestTargetX, bestTargetY)
                                    || (tactics->opponentProfile == PlayerTactics::OpponentProfile::TurtleFortifier)
                                    || (tactics->observedEnemyFortCount > 0);
    if (!directBlockedOrFortified) {
        return tendancySpeedLeft;
    }

    int mapW = (int) cp->world->cmap.width;
    int mapH = (int) cp->world->cmap.height;
    int dx = bestTargetX - (int) heart->x;
    int dy = bestTargetY - (int) heart->y;
    int distSq = dx * dx + dy * dy;
    if (distSq < 10 * 10) return tendancySpeedLeft;

    // v26.0 Wave 4F (#42): Commit to ONE valid flank tunnel vector (flankCommitX/Y) instead of biting 6 tiles
    // into 3 different directions every 540t! Only rotate when committed target is explored, blocked, or dug==0.
    int midX = -1, midY = -1;
    const char *angleName = "committed-flank";
    if (tactics->flankCommitX >= 3 && tactics->flankCommitY >= 3
        && tactics->flankCommitX < mapW - 3 && tactics->flankCommitY < mapH - 3
        && !isTileExplored(*tactics, (int) tactics->flankCommitX, (int) tactics->flankCommitY)) {
        midX = (int) tactics->flankCommitX;
        midY = (int) tactics->flankCommitY;
    } else {
        double dist = std::sqrt((double) distSq);
        double ux = (double) dx / dist;
        double uy = (double) dy / dist;
        double px = -uy;
        double py =  ux;
        for (int attempt = 0; attempt < 3; ++attempt) {
            uint8_t mode = (uint8_t) ((tactics->flankDigSideToggle + attempt) % 3u);
            int cx = 0, cy = 0;
            if (mode == 2) {
                double side = ((tactics->flankDigCount & 1) == 0) ? 1.0 : -1.0;
                cx = bestTargetX + (int) std::lround(ux * 6.0 + px * side * 10.0);
                cy = bestTargetY + (int) std::lround(uy * 6.0 + py * side * 10.0);
            } else {
                double sign = (mode == 0) ? 1.0 : -1.0;
                cx = (int) heart->x + (dx * 3) / 5 + (int) std::lround(px * sign * 12.0);
                cy = (int) heart->y + (dy * 3) / 5 + (int) std::lround(py * sign * 12.0);
            }
            cx = std::clamp(cx, 3, std::max(3, mapW - 4));
            cy = std::clamp(cy, 3, std::max(3, mapH - 4));
            // Skip midpoint obviously blocked by explored impenetrable rock/lava!
            if (isTileExplored(*tactics, cx, cy)) {
                dk2::MyMapElement *cme = cp->world->v_getMapElem(cx, cy);
                if (cme && (cme->arr6DA4A8_idx == kTerrainImpenetrableRock
                            || cme->arr6DA4A8_idx == kTerrainLava
                            || cme->arr6DA4A8_idx == kTerrainWater)) {
                    continue;
                }
            }
            midX = cx;
            midY = cy;
            angleName = (mode == 0) ? "wide-left" : ((mode == 1) ? "wide-right" : "backdoor-wrap");
            tactics->flankDigSideToggle = (uint8_t) ((mode + 1u) % 3u);
            break;
        }
    }
    if (midX < 0 || midY < 0) return tendancySpeedLeft;

    int startX = -1;
    int startY = -1;
    int frontierDistSq = INT32_MAX;
    int tagged = dispatchDigCorridorToward(cp, midX, midY, 6, startX, startY, frontierDistSq);
    tactics->lastFlankDigTick = tick;
    // P1 #6: Reject degenerate 0-length flank-dig (startX == midX && startY == midY on Platform cliffs!)
    if (tagged > 0 && (startX != midX || startY != midY)) {
        tactics->flankCommitX = (int16_t) midX;
        tactics->flankCommitY = (int16_t) midY;
        ++tactics->flankDigCount;
        aiLog("[smart_ai] offensive-closer: player=%d tick=%u flank-dig(%s%s) %d tile(s) from (%d,%d) toward (%d,%d) enemy=(%d,%d) army=%d avgHp=%d%%",
              (int) cp->cplayer->f0_tagId, tick, angleName,
              allowDuringDistraction ? "+parallel-distract" : "",
              tagged, startX, startY, midX, midY, bestTargetX, bestTargetY, living, avgHp);
        return (char) (tendancySpeedLeft - 1);
    } else {
        tactics->flankCommitX = -1;
        tactics->flankCommitY = -1;
    }
    return tendancySpeedLeft;
}

char patch::smart_ai::tickSmartTacticalDoors(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartTacticalDoors()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    bool heartDanger = tactics->situation.heartInDanger;
    if (!heartDanger && tactics->lastTacticalDoorTick != 0u
        && (tick < tactics->lastTacticalDoorTick || (tick - tactics->lastTacticalDoorTick) < 20u)) {
        return tendancySpeedLeft;
    }
    if (tactics->lastTacticalDoorTick < tick) tactics->lastTacticalDoorTick = tick;

    uint16_t dTag = (uint16_t) cp->cplayer->ownedDoor_first;
    if (dTag == 0 || dTag >= 4096u) return tendancySpeedLeft;

    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    bool ctaActive = (cp->flags & MCPF_CallToArmsInUse) != 0;
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    uint16_t myTag = cp->cplayer->f0_tagId;

    int changes = 0;
    for (int guard = 0; guard < 128 && dTag > 0 && dTag < 4096u; ++guard) {
        if (!dk2::sceneObjectsPresent[dTag]) break;
        dk2::CDoor *door = (dk2::CDoor *) dk2::sceneObjects[dTag];
        if (!door) break;
        uint16_t nextTag = door->fC_playerNodeY;

        if (door->f24_playerId == myTag && door->blueprint == 0 && !door->v_f28_hasNoHealth()) {
            int dx = door->f16_pos.x >> 12;
            int dy = door->f16_pos.y >> 12;
            bool nearHeart = false;
            if (heart) {
                int hdx = dx - (int) heart->x;
                int hdy = dy - (int) heart->y;
                nearHeart = (hdx * hdx + hdy * hdy <= 6 * 6);
            }
            int enemiesNear = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, dx, dy, 7);
            // v26.0 Wave 4H-A/C (#62 / #5): Wide spatial hysteresis (lock at r <= 7, unlock area-safe at r <= 11 == 0
            // with dedicated 180t areaSafeOnCooldown) kills all 211 80t door-flapping cycles!
            int enemiesNearUnlock = (door->doorLock != 0)
                                    ? countFairEnemyCombatNearTile(cp, visGrid, visW, visH, dx, dy, 11)
                                    : enemiesNear;
            int ownNear = countOwnCombatNearTile(cp, dx, dy, 5);

            // v26.0 (#11c + Wave 4D Consolidation): Single Anti-Horny helper (hornedReaperTypeId / 27)!
            bool reaperNearDoor = !heartDanger && !nearHeart
                                  && isVisibleEnemyReaperNear(cp, visGrid, visW, visH, dx, dy, 8);
            // v26.0 Wave 4F (#40): Detect visible enemy Possessed creature (INCLUDING Possessed Imp!) approaching
            // an inner base door (r<=16 from Heart) STRICTLY FROM OUTSIDE (dist(poss,heart) > dist(door,heart))!
            bool possessedApproachingDoor = false;
            if (!heartDanger && !nearHeart && heart) {
                int doorHDx = dx - (int) heart->x;
                int doorHDy = dy - (int) heart->y;
                int doorHDistSq = doorHDx * doorHDx + doorHDy * doorHDy;
                if (doorHDistSq <= 16 * 16) {
                    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
                        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                        if (!other) break;
                        pTag = other->nextIdx;
                        if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
                        if (other->creaturePossessed > 0u && other->creaturePossessed < 4096u
                            && dk2::sceneObjectsPresent[other->creaturePossessed]) {
                            dk2::CCreature *pc = (dk2::CCreature *) dk2::sceneObjects[other->creaturePossessed];
                            if (pc && pc->f3C_health > 0) {
                                int px = (int) (pc->f16_pos.x >> 12);
                                int py = (int) (pc->f16_pos.y >> 12);
                                if (isGridCellVisible(visGrid, visW, visH, px, py)
                                    && std::max(std::abs(px - dx), std::abs(py - dy)) <= 8) {
                                    int pHDx = px - (int) heart->x;
                                    int pHDy = py - (int) heart->y;
                                    if (pHDx * pHDx + pHDy * pHDy > doorHDistSq) {
                                        possessedApproachingDoor = true;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
            }

            // v26.0 Wave 4H-B (#76): Safe Bait-and-Lock Killbox ("Mousetrap") — count enemies & live traps
            // strictly INSIDE behind this door (distSq < doorHDistSq) and seal ONLY when we have traps >= 2
            // and local defenders can crush the trapped vanguard (enemiesInside <= ownInside + 2)!
            bool killboxSealActive = false;
            if (!ctaActive && !heartDanger && !nearHeart && !reaperNearDoor && !possessedApproachingDoor && heart) {
                int doorHDx = dx - (int) heart->x;
                int doorHDy = dy - (int) heart->y;
                int doorHDistSq = doorHDx * doorHDx + doorHDy * doorHDy;
                int trapsInside = 0;
                uint16_t tTagK = (uint16_t) cp->cplayer->ownedTrap_first;
                for (int tg = 0; tg < 128 && tTagK > 0 && tTagK < 4096u; ++tg) {
                    dk2::CTrap *tr = (dk2::CTrap *) getSceneObjectSafe(tTagK);
                    if (!tr) break;
                    uint16_t nextT = tr->fC_playerNodeY;
                    uint8_t ttid = tr->typeId;
                    if (tr->f3C_health > 0 && (ttid == 1 || ttid == 3 || ttid == 6 || ttid == 7)) {
                        int tx = (int) (tr->f16_pos.x >> 12);
                        int ty = (int) (tr->f16_pos.y >> 12);
                        if (std::max(std::abs(tx - dx), std::abs(ty - dy)) <= 6) {
                            int tHDx = tx - (int) heart->x;
                            int tHDy = ty - (int) heart->y;
                            if (tHDx * tHDx + tHDy * tHDy < doorHDistSq) {
                                ++trapsInside;
                            }
                        }
                    }
                    if (nextT == tTagK) break;
                    tTagK = nextT;
                }
                if (trapsInside >= 2) {
                    int enemiesInside = 0;
                    for (uint16_t pTagK = cp->world->playerList.allocatedList; pTagK != 0; ) {
                        dk2::CPlayer *op = (dk2::CPlayer *) getSceneObjectSafe(pTagK);
                        if (!op) break;
                        pTagK = op->nextIdx;
                        if (op == cp->cplayer || op->status != 0 || !cp->cplayer->fun_4BF390(op->f0_tagId)) continue;
                        for (dk2::CCreature *ec : safeOwnedCreatures(op)) {
                            if (!isLivingCombatCreature(ec)) continue;
                            int ex = (int) (ec->f16_pos.x >> 12);
                            int ey = (int) (ec->f16_pos.y >> 12);
                            if (std::max(std::abs(ex - dx), std::abs(ey - dy)) > 6) continue;
                            if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) continue;
                            if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) ex, (uint16_t) ey)) continue;
                            int eHDx = ex - (int) heart->x;
                            int eHDy = ey - (int) heart->y;
                            if (eHDx * eHDx + eHDy * eHDy < doorHDistSq) {
                                ++enemiesInside;
                            }
                        }
                    }
                    int ownInside = 0;
                    if (enemiesInside >= 3) {
                        for (dk2::CCreature *oc : safeOwnedCreatures(cp->cplayer)) {
                            if (!isLivingCombatCreature(oc)) continue;
                            int ox = (int) (oc->f16_pos.x >> 12);
                            int oy = (int) (oc->f16_pos.y >> 12);
                            if (std::max(std::abs(ox - dx), std::abs(oy - dy)) > 7) continue;
                            int oHDx = ox - (int) heart->x;
                            int oHDy = oy - (int) heart->y;
                            if (oHDx * oHDx + oHDy * oHDy <= doorHDistSq) {
                                ++ownInside;
                            }
                        }
                    }
                    if (ownNear >= 1 && enemiesInside >= 3 && ownInside >= 2
                        && enemiesInside <= ownInside + 2 && enemiesNear <= ownInside + 4) {
                        killboxSealActive = true;
                    }
                }
            }

            bool currentlyLocked = (door->doorLock != 0);
            bool wantLock = currentlyLocked;
            const char *reason = nullptr;
            bool doorOnCooldown = !heartDanger
                                  && wasTagOnCooldown(tactics->tacticalDoorCooldowns, 16, door->f0_tagId, tick, 80u);
            // v26.0 Wave 4H-C (#5): Dedicated 180t hysteresis strictly for area-safe unlock (so cta-counterattack
            // and local-advantage STILL unlock after 80t without trapping our own army!).
            bool areaSafeOnCooldown = !heartDanger
                                      && wasTagOnCooldown(tactics->tacticalDoorCooldowns, 16, door->f0_tagId, tick, 180u);

            if (!currentlyLocked) {
                if (!doorOnCooldown && reaperNearDoor && ownNear < 2) {
                    wantLock = true;
                    reason = "anti-horny-stall";
                } else if (!doorOnCooldown && possessedApproachingDoor && ownNear < 2) {
                    wantLock = true;
                    reason = "anti-possessed-lock";
                } else if (!doorOnCooldown && killboxSealActive) {
                    wantLock = true;
                    reason = "trap-killbox-seal";
                } else if (!doorOnCooldown && !ctaActive && !heartDanger && !nearHeart
                    && enemiesNear >= 2 && (ownNear == 0 || enemiesNear > ownNear + 1)) {
                    wantLock = true;
                    reason = (ownNear == 0) ? "delay-undefended-flank" : "outnumbered-regroup";
                }
            } else {
                if (heartDanger) {
                    wantLock = false;
                    reason = "heart-danger-reinforce";
                } else if (reaperNearDoor && ownNear < 2) {
                    wantLock = true;  // keep stalling enemy Horned Reaper without trapping retreating allies!
                } else if (possessedApproachingDoor && ownNear < 2) {
                    wantLock = true;  // symmetric hold BEFORE ctaActive — zero 80t flap!
                } else if (doorOnCooldown) {
                    wantLock = true;  // 80t hysteresis prevents boundary flapping at ownNear 1 <-> 2
                } else if (!areaSafeOnCooldown && enemiesNearUnlock == 0) {
                    // v27.0 Gold-Control Guard + Audit Fix (3.2): Synchronize unlock threshold with economy.cpp (8,000g)
                    // so the Training Room door never flaps open at 4,000g while economy.cpp waits for 8,000g!
                    bool holdLockedTrainDoor = false;
                    if (patch::smart_ai::isPrePaydayTrainingFreeze(cp) || cp->cplayer->money < 8000) {
                        static const int kTD[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                        bool adjTr = false, adjOt = false;
                        for (int k = 0; k < 4; ++k) {
                            int nx = dx + kTD[k][0], ny = dy + kTD[k][1];
                            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) nx, (uint32_t) ny)) continue;
                            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                            uint16_t rtid = nme ? (nme->_roomIdFFF & 0x0FFFu) : 0u;
                            if (isValidRoomTag(rtid)) {
                                dk2::CRoom *nrm = (dk2::CRoom *) dk2::sceneObjects[rtid];
                                if (nrm && nrm->typeId == CRoom_typeId_unk_7) adjTr = true;
                                else if (nrm) adjOt = true;
                            }
                        }
                        holdLockedTrainDoor = (adjTr && !adjOt);
                    }
                    if (!holdLockedTrainDoor) {
                        wantLock = false;
                        reason = "area-safe";
                    }
                } else if (ctaActive) {
                    wantLock = false;
                    reason = "cta-counterattack";
                } else if (killboxSealActive) {
                    wantLock = true;  // symmetric hold BEFORE local-advantage — zero 80t killbox flap!
                } else if (ownNear >= enemiesNear + 2
                           || ((reaperNearDoor || possessedApproachingDoor) && ownNear >= 2)) {
                    wantLock = false;
                    reason = "local-advantage";
                }
            }

            if (wantLock != currentlyLocked) {
                door->sub_4A6800(wantLock ? 1 : 0);
                recordTagCooldown(tactics->tacticalDoorCooldowns, 16,
                                  tactics->tacticalDoorCooldownNext, door->f0_tagId, tick, true);
                ++tactics->doorLockActions;
                ++changes;
                aiLog("[smart_ai] tactical-door: player=%d tick=%u door=%u at (%d,%d) %s (enemies=%d own=%d reason=%s)",
                      (int) myTag, tick, (unsigned) door->f0_tagId, dx, dy,
                      wantLock ? "LOCK" : "UNLOCK", enemiesNear, ownNear, reason ? reason : "state");
                if (changes >= 2) break;
            }
        }

        if (nextTag == dTag) break;
        dTag = nextTag;
    }

    if (changes > 0) {
        // v23.4/v24.4: Always set 80-tick (4s) hysteresis after toggling a door
        // (heartDanger still bypasses cooldown on entry to unlock immediately, but
        // prevents UNLOCK -> instant LOCK flapping 20t later when heartDanger flickers!).
        tactics->lastTacticalDoorTick = tick + 60u;
        return (char) std::max(0, (int) tendancySpeedLeft - 1);
    }
    return tendancySpeedLeft;
}

char patch::smart_ai::tickSmartGraveyardVampires(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartGraveyardVampires()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (tactics->lastGraveyardSweepTick != 0u && tick >= tactics->lastGraveyardSweepTick
        && (tick - tactics->lastGraveyardSweepTick) < 30u) {
        return tendancySpeedLeft;
    }
    // v21.0 NecroLord: haul corpses to Graveyard even during distant non-Heart skirmishes to snowball Vampires!
    if (tactics->situation.heartInDanger || (hasRealCombatImpl(cp) && tactics->synergy.necroWeight < 55)) {
        return tendancySpeedLeft;
    }

    // Require at least one built Graveyard with free dead-body capacity
    bool hasFreeGraveyard = false;
    uint16_t myTag = cp->cplayer->f0_tagId;
    uint16_t rTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(rTag); ++guard) {
        dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[rTag];
        if (!room) break;
        uint16_t nextTag = room->playerRoomListNodeY;
        if (!room->destroyed && !room->beingDeleted && room->playerId == myTag
            && room->typeId == CRoom_typeId_Graveyard
            && room->usedCapacity < room->totalCapacity
            && room->usedDeadBodyCapacity < room->totalCapacity) {
            hasFreeGraveyard = true;
            break;
        }
        if (nextTag == rTag) break;
        rTag = nextTag;
    }
    if (!hasFreeGraveyard) return tendancySpeedLeft;

    tactics->lastGraveyardSweepTick = tick;

    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, 16);

    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    dk2::CDeadBody *bestBody = nullptr;
    uint16_t bestX = 0;
    uint16_t bestY = 0;
    int bestDistSq = INT32_MAX;

    uint16_t bTag = cp->world->creatures.firstDeadBodyId;
    for (int guard = 0; guard < 256 && bTag > 0 && bTag < 4096u; ++guard) {
        if (!dk2::sceneObjectsPresent[bTag]) break;
        dk2::CDeadBody *body = (dk2::CDeadBody *) dk2::sceneObjects[bTag];
        if (!body) break;
        uint16_t nextTag = body->f4_typeNodeY;

        if (body->roomId == 0 && body->beingDragged == 0 && body->relocatingMode == 0
            && !wasTagOnCooldown(tactics->corpseCooldowns, 12, body->f0_tagId, tick, 300u)) {
            int bx = body->f16_pos.x >> 12;
            int by = body->f16_pos.y >> 12;
            if (bx >= 1 && by >= 1
                && cp->world->v_testCoordsInBounds_509090((uint32_t) bx, (uint32_t) by)
                && isGridCellVisible(visGrid, visW, visH, bx, by)) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(bx, by);
                bool onOwn = (me && (me->_playerIdFFF & 0x0FFFu) == myTag);
                if ((onOwn || isNearOwnTerritory(cp->world, myTag, bx, by, 2))
                    && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, bx, by, 7) == 0
                    && (hotCount <= 0 || !isTileNearAnyHotPoint((uint16_t) bx, (uint16_t) by, hotPoints, hotCount, 3))) {
                    int distSq = heart
                        ? ((bx - (int) heart->x) * (bx - (int) heart->x) + (by - (int) heart->y) * (by - (int) heart->y))
                        : 0;
                    if (distSq < bestDistSq) {
                        bestDistSq = distSq;
                        bestBody = body;
                        bestX = (uint16_t) bx;
                        bestY = (uint16_t) by;
                    }
                }
            }
        }

        if (nextTag == bTag) break;
        bTag = nextTag;
    }
    if (!bestBody) return tendancySpeedLeft;

    // Skip if an Imp is already next to the corpse
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (isWorker(c) && c->f3C_health > 0 && c->cstate.currentStateId != 0xD8
            && isNearTile(c, bestX, bestY, 2)) {
            return tendancySpeedLeft;
        }
    }

    std::vector<dk2::CCreature *> freeImps;
    collectFreeIdleImps(cp, hotPoints, hotCount, freeImps);
    if (freeImps.empty()) return tendancySpeedLeft;

    dk2::CCreature *bestImp = pickNearestIdleImp(
        cp, *tactics, freeImps, tactics->corpseImpCooldowns, 8, bestX, bestY, tick);
    uint16_t dropX = 0;
    uint16_t dropY = 0;
    if (bestImp && findValidDropTileAroundPoint(cp->world, myTag, bestImp, bestX, bestY, 2, dropX, dropY)) {
        bool moved = safeMoveCreatureToTile(cp, bestImp, dropX, dropY, "graveyard-corpse-imp");
        recordTagCooldown(tactics->corpseCooldowns, 12, tactics->corpseCooldownNext,
                          bestBody->f0_tagId, tick, moved);
        recordImpOnRecentArray(tactics->corpseImpCooldowns, 8, bestImp->f0_tagId, tick, moved);
        if (moved) {
            ++tactics->corpseDispatches;
            aiLog("[smart_ai] graveyard-vampires: player=%d tick=%u body=%u(type=%u,lvl=%u) at (%u,%u) -> imp=%d drop=(%u,%u) (total=%d)",
                  (int) myTag, tick, (unsigned) bestBody->f0_tagId,
                  (unsigned) bestBody->typeId, (unsigned) bestBody->level,
                  (unsigned) bestX, (unsigned) bestY,
                  (int) bestImp->f0_tagId, (unsigned) dropX, (unsigned) dropY,
                  tactics->corpseDispatches);
            return (char) (tendancySpeedLeft - 1);
        }
    }
    return tendancySpeedLeft;
}

// ============================================================================
// v14.0 Stage 3: Forward Treasury Depot & Active Prisoner Haul Pipeline
// ============================================================================

bool patch::smart_ai::smartForwardTreasury() {
    return enabled() && o_smart_forward_treasury.get();
}

bool patch::smart_ai::smartHealFirstEconomy() {
    return enabled() && o_smart_heal_first_economy.get();
}

bool patch::smart_ai::smartArenaMastery() {
    return enabled() && o_smart_arena_mastery.get();
}

bool patch::smart_ai::smartRollingCta() {
    return enabled() && o_smart_rolling_cta.get();
}

bool patch::smart_ai::smartPrisonerHaul() {
    return enabled() && o_smart_prisoner_haul.get();
}

bool patch::smart_ai::smartChokeCasterDoctrine() {
    return enabled() && o_smart_choke_caster_doctrine.get();
}

char patch::smart_ai::tickSmartForwardTreasury(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartForwardTreasury()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (tick < 1800u) return tendancySpeedLeft;
    if (tactics->lastForwardTreasuryTick != 0u && tick >= tactics->lastForwardTreasuryTick
        && (tick - tactics->lastForwardTreasuryTick) < 180u) {
        return tendancySpeedLeft;
    }
    if (hasRealCombatImpl(cp) || tactics->situation.heartInDanger || tactics->paydayTight) {
        return tendancySpeedLeft;
    }
    if (cp->cplayer->fun_4BAB20(CRoom_typeId_Treasury) != 3
        || isRoomBuildDisabled(cp, CRoom_typeId_Treasury)) {
        return tendancySpeedLeft;
    }

    int slabCost = std::max(1, roomSlabCost(cp->world, CRoom_typeId_Treasury));
    if (cp->cplayer->money < slabCost * 4 + 2000) return tendancySpeedLeft;

    RoomInventory inv;
    collectRoomInventory(cp, inv);
    if (!hasLibraryOrUnavailable(cp, inv)) return tendancySpeedLeft;
    if (shouldHoldGoldForLibrary(cp)) return tendancySpeedLeft;
    if (smartWorkshopBudgetGuard() && inv.workshop.rooms == 0
        && cp->cplayer->fun_4BAB20(CRoom_typeId_Workshop) == 3
        && !isRoomBuildDisabled(cp, CRoom_typeId_Workshop)
        && cp->cplayer->money < 12000) {
        return tendancySpeedLeft;
    }

    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;

    // v27.0 Live-Spectator Pro Hook: Sell exhausted remote Forward Treasury depots (<=6 slabs, dist>=10 from Heart,
    // 0 stored gold piles & 0 remaining gold/gem tiles within r<=7) to reclaim 50% gold & keep bases clean!
    if (inv.treasury.rooms >= 2) {
        dk2::CRoom *deadDepot = nullptr;
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *r) {
            if (deadDepot || !r || r->typeId != CRoom_typeId_Treasury) return;
            if ((int) r->size > 6) return;
            if (r->usedObjectCapacity > 0u || r->usedCapacity > 0u) return;
            int distH = std::max(std::abs((int) r->centrePos.x - (int) heart->x),
                                 std::abs((int) r->centrePos.y - (int) heart->y));
            if (distH < 10) return;
            if (goldHintHasRemainingGold(cp->world, (int) r->centrePos.x, (int) r->centrePos.y, 7)) return;
            deadDepot = r;
        });
        if (deadDepot) {
            int sold = sellRoomSlabsSafe(cp, deadDepot);
            if (sold > 0) {
                tactics->lastForwardTreasuryTick = tick;
                aiLog("[smart_ai] forward-treasury: player=%d tick=%u SOLD exhausted remote depot (%u,%u) slabs=%d gold=%d",
                      (int) cp->cplayer->f0_tagId, tick,
                      (unsigned) deadDepot->centrePos.x, (unsigned) deadDepot->centrePos.y,
                      sold, cp->cplayer->money);
                return (char) (tendancySpeedLeft - 1);
            }
        }
    }

    tactics->lastForwardTreasuryTick = tick;
    uint16_t myTag = cp->cplayer->f0_tagId;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    if (mapW <= 6 || mapH <= 6) return tendancySpeedLeft;

    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    auto canBuildTreasurySlab = [&](int x, int y) -> bool {
        if (x < 2 || y < 2 || x >= mapW - 2 || y >= mapH - 2) return false;
        dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
        if (!me) return false;
        if ((me->_playerIdFFF & 0x0FFFu) != myTag) return false;
        if ((me->_roomIdFFF & 0x0FFFu) != 0) return false;
        dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
        if (!isTerrainWalkableFloor(td)) return false;
        if (me->sub_454110()) return false;
        return true;
    };

    // v15.6 + v26.0 (#16) Lifehack #1: Gem Seam 8-Tile Treasury Ring — strictly capped by total Treasury slab
    // budget (16 normal, 20 GoldenTycoon) so Gem-cluster maps (e.g. BottleneckPlus) never bloat to 46 slabs!
    int maxGemTrsSlabs = (tactics->synergy.tycoonWeight >= 55) ? 20 : 16;
    if (inv.treasury.slabs < maxGemTrsSlabs && cp->cplayer->money >= slabCost * 2 + 1200) {
        int bestGemX = -1, bestGemY = -1;
        int bestGemDistSq = INT32_MAX;
        for (int gy = 2; gy < mapH - 2; ++gy) {
            for (int gx = 2; gx < mapW - 2; ++gx) {
                if (!isTileExplored(*tactics, gx, gy)) continue;
                dk2::MyMapElement *gme = cp->world->v_getMapElem(gx, gy);
                if (!gme || gme->arr6DA4A8_idx != kTerrainGems) continue;
                if (!isGridCellVisible(visGrid, visW, visH, gx, gy)) continue;
                if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, gx, gy, 7) > 0) continue;
                // Must have at least 1 own claimed adjacent tile AND at least 1 missing ring slab (buildable or diggable)
                bool hasOwnAdj = false;
                bool needsRingWork = false;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        int nx = gx + dx, ny = gy + dy;
                        dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                        if (!nme) continue;
                        if ((nme->_playerIdFFF & 0x0FFFu) == myTag) hasOwnAdj = true;
                        uint16_t rId = (uint16_t) (nme->_roomIdFFF & 0x0FFFu);
                        if (rId != 0 && isValidRoomTag(rId)) {
                            const dk2::CRoom *rr = (const dk2::CRoom *) dk2::sceneObjects[rId];
                            if (rr && rr->typeId == CRoom_typeId_Treasury && rr->playerId == myTag) continue;
                        }
                        if (canBuildTreasurySlab(nx, ny)) {
                            needsRingWork = true;
                        } else if (nme->arr6DA4A8_idx == 2 || nme->arr6DA4A8_idx == kTerrainGold) {
                            needsRingWork = true;  // diggable earth/gold beside the gem seam
                        }
                    }
                }
                if (hasOwnAdj && needsRingWork) {
                    int dSq = (gx - (int) heart->x) * (gx - (int) heart->x)
                              + (gy - (int) heart->y) * (gy - (int) heart->y);
                    if (dSq < bestGemDistSq) {
                        bestGemDistSq = dSq;
                        bestGemX = gx;
                        bestGemY = gy;
                    }
                }
            }
        }
        if (bestGemX >= 0) {
            tactics->gemSeamX = (int16_t) bestGemX;
            tactics->gemSeamY = (int16_t) bestGemY;
            if (!tactics->gemEconomyOnline) {
                tactics->gemEconomyOnline = true;
                aiLog("[smart_ai] gem-boom: player=%d tick=%u detected accessible Gem seam at (%d,%d) -> Gem-Boom mode ON",
                      (int) myTag, tick, bestGemX, bestGemY);
            }
            int ringBuilt = 0;
            int ringDug = 0;
            int ringTotalTreas = 0;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    int nx = bestGemX + dx, ny = bestGemY + dy;
                    dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                    if (!nme) continue;
                    uint16_t rId = (uint16_t) (nme->_roomIdFFF & 0x0FFFu);
                    if (rId != 0 && isValidRoomTag(rId)) {
                        const dk2::CRoom *rr = (const dk2::CRoom *) dk2::sceneObjects[rId];
                        if (rr && rr->typeId == CRoom_typeId_Treasury && rr->playerId == myTag) {
                            ++ringTotalTreas;
                            continue;
                        }
                    }
                    if (ringBuilt < 3 && (inv.treasury.slabs + ringBuilt) < maxGemTrsSlabs
                        && cp->cplayer->money >= slabCost + 1200 && canBuildTreasurySlab(nx, ny)) {
                        if (cp->cplayer->fun_4C5B40((uint32_t) nx, (uint32_t) ny, CRoom_typeId_Treasury, 0, 0)) {
                            invalidateTickCaches(cp);
                            ++ringBuilt;
                            ++ringTotalTreas;
                        }
                    } else if (ringDug < 3 && cp->cplayer->taskStack
                               && cp->cplayer->taskStack->numberOfFreeTasks > 20
                               && (nme->arr6DA4A8_idx == 2 || nme->arr6DA4A8_idx == kTerrainGold)) {
                        uint32_t packed = ((uint32_t) (uint16_t) ny << 16) | (uint16_t) nx;
                        dk2::GameAction act{};
                        act.data1 = packed;
                        act.data2 = packed;
                        act.data3 = 0;
                        act.actionKind = 40;
                        act.playerTagId = myTag;
                        if (cp->world->callActionHandler(&act) != 0) {
                            ++ringDug;
                        }
                    }
                }
            }
            if (ringBuilt > 0 || ringDug > 0) {
                invalidateTickCaches(cp);
                tactics->gemTreasuryRingSlabs += ringBuilt;
                aiLog("[smart_ai] gem-treasury-ring: player=%d tick=%u gem=(%d,%d) built=%d dug=%d ring=%d/8 gold=%d (totalBuilt=%d)",
                      (int) myTag, tick, bestGemX, bestGemY, ringBuilt, ringDug, ringTotalTreas,
                      cp->cplayer->money, tactics->gemTreasuryRingSlabs);
                return (char) (tendancySpeedLeft - 1);
            }
        }
    }

    if (inv.treasury.rooms >= 3) return tendancySpeedLeft;

    struct Pt { int x = 0; int y = 0; };
    std::vector<Pt> existingTreasuries;
    uint16_t rTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(rTag); ++guard) {
        dk2::CRoom *r = (dk2::CRoom *) dk2::sceneObjects[rTag];
        if (!r) break;
        uint16_t nextR = r->playerRoomListNodeY;
        if (!r->destroyed && !r->beingDeleted && r->playerId == myTag
            && r->typeId == CRoom_typeId_Treasury) {
            existingTreasuries.push_back({(int) r->centrePos.x, (int) r->centrePos.y});
        }
        if (nextR == rTag) break;
        rTag = nextR;
    }

    std::vector<Pt> goldAnchors;
    if (cp->cplayer->taskStack && cp->cplayer->taskStack->numberInTaskList[2] > 0) {
        dk2::MyTask task{};
        if (cp->cplayer->taskStack->getTaskByListHeadIdx(2u, (char *) &task)) {
            for (int guard = 0; guard < 64; ++guard) {
                int gx = (int) task.positionX;
                int gy = (int) task.positionY;
                if (gx >= 3 && gy >= 3 && gx < mapW - 3 && gy < mapH - 3) {
                    goldAnchors.push_back({gx, gy});
                }
                if (!cp->cplayer->taskStack->getTaskByIdx(task.id, &task)) break;
            }
        }
    }
    for (int di = 0; di < 4; ++di) {
        if (cp->goldDeposits[di].x || cp->goldDeposits[di].y) {
            int gx = (int) cp->goldDeposits[di].x;
            int gy = (int) cp->goldDeposits[di].y;
            if (isTileExplored(*tactics, gx, gy) && goldHintHasRemainingGold(cp->world, gx, gy, 2, tactics)) {
                goldAnchors.push_back({gx, gy});
            }
        }
    }
    if (goldAnchors.empty()) return tendancySpeedLeft;

    for (const Pt &ga : goldAnchors) {
        int hdx = ga.x - (int) heart->x;
        int hdy = ga.y - (int) heart->y;
        if (hdx * hdx + hdy * hdy < 13 * 13) continue;
        if (!isGridCellVisible(visGrid, visW, visH, ga.x, ga.y)) continue;
        if (smartImpDangerUntag() && isTileInDigDangerZone(*tactics, ga.x, ga.y, tick, 8)) continue;
        if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, ga.x, ga.y, 9) > 0) continue;

        bool alreadyHasNearbyDepot = false;
        for (const Pt &tr : existingTreasuries) {
            int tdx = ga.x - tr.x;
            int tdy = ga.y - tr.y;
            if (tdx * tdx + tdy * tdy <= 10 * 10) {
                alreadyHasNearbyDepot = true;
                break;
            }
        }
        if (alreadyHasNearbyDepot) continue;

        int bestBx = -1, bestBy = -1;
        int bestDistSq = INT32_MAX;
        for (int dy = -4; dy <= 3; ++dy) {
            for (int dx = -4; dx <= 3; ++dx) {
                int bx = ga.x + dx;
                int by = ga.y + dy;
                if (canBuildTreasurySlab(bx, by) && canBuildTreasurySlab(bx + 1, by)
                    && canBuildTreasurySlab(bx, by + 1) && canBuildTreasurySlab(bx + 1, by + 1)) {
                    int dSq = dx * dx + dy * dy;
                    if (dSq < bestDistSq) {
                        bestDistSq = dSq;
                        bestBx = bx;
                        bestBy = by;
                    }
                }
            }
        }
        if (bestBx < 0) continue;

        int built = 0;
        static const int kOff[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
        for (int k = 0; k < 4; ++k) {
            if (cp->cplayer->money < slabCost) break;
            if (cp->cplayer->fun_4C5B40((uint32_t) (bestBx + kOff[k][0]),
                                        (uint32_t) (bestBy + kOff[k][1]),
                                        CRoom_typeId_Treasury, 0, 0)) {
                ++built;
            }
        }
        if (built > 0) {
            invalidateTickCaches(cp);
            ++tactics->forwardTreasuryBuilt;
            aiLog("[smart_ai] forward-treasury: player=%d tick=%u built %d-slab depot at (%d,%d) beside gold (%d,%d) (total=%d)",
                  (int) myTag, tick, built, bestBx, bestBy, ga.x, ga.y, tactics->forwardTreasuryBuilt);
            return (char) (tendancySpeedLeft - 1);
        }
    }
    return tendancySpeedLeft;
}

char patch::smart_ai::tickSmartPrisonerHaul(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartPrisonerHaul()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (tactics->lastPrisonerHaulTick != 0u && tick >= tactics->lastPrisonerHaulTick
        && (tick - tactics->lastPrisonerHaulTick) < 25u) {
        return tendancySpeedLeft;
    }
    if (tactics->situation.heartInDanger) return tendancySpeedLeft;
    // Never risk the last 1-2 Imps on prisoner hauling!
    if ((int) cp->cplayer->GetNumberOfCreaturesOfType(1u) < 3) return tendancySpeedLeft;

    RoomInventory inv;
    collectRoomInventory(cp, inv);
    if (inv.prison.rooms <= 0 || inv.prison.used >= inv.prison.capacity) {
        return tendancySpeedLeft;
    }

    tactics->lastPrisonerHaulTick = tick;
    uint16_t myTag = cp->cplayer->f0_tagId;
    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, 16);

    dk2::CCreature *bestPrisoner = nullptr;
    uint16_t bestX = 0, bestY = 0;
    int bestScore = INT32_MIN;

    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        pTag = other->nextIdx;
        if (other == cp->cplayer || !cp->cplayer->fun_4BF390(other->f0_tagId)) continue;

        for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
            if (!ec->creatureData || isWorker(ec)) continue;
            if ((ec->creatureData->flags & 0x4000) != 0) continue;
            if (ec->cstate.currentStateId != 0xD8) continue;  // Unconscious
            if (ec->beingDragged != 0) continue;
            // v15.0 Phase 3C: bit 0x00200000 is Unconscious (always 1 on 0xD8); keep 0x00000001 (CreatureDying)!
            if ((ec->stateFlags & 0x00000001u) != 0 || other->hasThingInHand(ec->f0_tagId)) continue;
            if (wasTagOnCooldown(tactics->prisonerHaulCooldowns, 12, ec->f0_tagId, tick, 240u)) continue;

            if (isValidRoomTag(ec->roomId)) {
                const dk2::CRoom *r = (const dk2::CRoom *) dk2::sceneObjects[ec->roomId];
                if (r && r->typeId == CRoom_typeId_Prison) continue;
            }

            int ex = ec->f16_pos.x >> 12;
            int ey = ec->f16_pos.y >> 12;
            if (ex < 1 || ey < 1
                || !cp->world->v_testCoordsInBounds_509090((uint32_t) ex, (uint32_t) ey)
                || !isGridCellVisible(visGrid, visW, visH, ex, ey)) {
                continue;
            }
            dk2::MyMapElement *me = cp->world->v_getMapElem(ex, ey);
            bool onOwn = (me && (me->_playerIdFFF & 0x0FFFu) == myTag);
            bool isGoodHero = (other->f0_tagId == dk2::g_goodPlayerId);
            bool nearOwn = onOwn || isNearOwnTerritory(cp->world, myTag, ex, ey, isGoodHero ? 6 : 4);
            if (!nearOwn) {
                // v15.3: allow hauling knocked-out Heroes/enemies lying on cleared neutral/Hero floor
                // as long as the tile is open-reachable from our territory and safe.
                if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) ex, (uint16_t) ey)) {
                    continue;
                }
            }
            // v27.0 Smart Covered Prisoner Haul:
            //  - NEVER drop onto an enemy (r<=2 must have 0 live enemies!).
            //  - On OWN floor: allow hauling when 0 enemies in r<=4 OR our covering allies >= enemies + 1!
            //  - On foreign/neutral floor: require 0 enemies within r<=5.
            int enOnTop = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, ex, ey, 2);
            if (enOnTop > 0) continue;
            int enNear4 = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, ex, ey, onOwn ? 4 : 5);
            if (enNear4 > 0) {
                if (!onOwn) continue;
                int alliesCov = 0;
                for (dk2::CCreature *ac : safeOwnedCreatures(cp->cplayer)) {
                    if (!isLivingCombatCreature(ac) || ac->cstate.currentStateId == 0xD8
                        || creatureHealthPercent(ac) < 35) continue;
                    if (isNearTile(ac, (uint16_t) ex, (uint16_t) ey, 4)) ++alliesCov;
                }
                if (alliesCov < enNear4 + 1) continue;
            }

            int score = (int) ec->level * 120 + (creatureDropRole(ec) == DropRole::RangedOrMagic ? 80 : 30)
                        + (isGoodHero ? 120 : 0) + (onOwn ? 50 : 0);
            if (score > bestScore) {
                bestScore = score;
                bestPrisoner = ec;
                bestX = (uint16_t) ex;
                bestY = (uint16_t) ey;
            }
        }
    }
    if (!bestPrisoner) return tendancySpeedLeft;

    // v15.0 Phase 3 (Safety Contract #1): skip only if an imp is already dragging this exact prisoner.
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (isWorker(c) && c->f3C_health > 0 && c->cstate.currentStateId != 0xD8
            && c->draggingId == bestPrisoner->f0_tagId) {
            return tendancySpeedLeft;
        }
    }

    // v27.0 Pro Prisoner Haul Imp Selection: Pick healthy non-carrying/non-dragging Imps (not ONLY idle!),
    // strongly prioritizing Lv 4+ Teleport Imps FIRST (instant teleport straight to Prison, ~0% death risk!)
    dk2::CCreature *bestImp = nullptr;
    int bestImpScore = INT32_MIN;
    for (dk2::CCreature *ic : safeOwnedCreatures(cp->cplayer)) {
        if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || !ic->_belongsTo((int16_t) myTag)) continue;
        if (cp->cplayer->hasThingInHand(ic->f0_tagId)) continue;
        if (ic->carryingId != 0 || ic->draggingId != 0 || ic->isInBattleFlag != 0) continue;
        if ((ic->stateFlags & 0x00200001u) != 0 || ic->cstate.currentStateId == 0xD8
            || ic->cstate.currentStateId == 51 || ic->cstate.currentStateId == 52
            || ic->cstate.currentStateId == 193) continue;
        if (creatureHealthPercent(ic) < 75) continue;
        if (hotCount > 0 && isNearAnyHotPoint(ic, hotPoints, hotCount, 3)) continue;
        bool impRecent = false;
        for (const RecentImpMove &rm : tactics->prisonerImpCooldowns) {
            if (rm.used && rm.tag == ic->f0_tagId && tick >= rm.tick && (tick - rm.tick) < 120u) {
                impRecent = true; break;
            }
        }
        if (impRecent) continue;
        int dSq = distanceToThreatSq(ic, bestX, bestY);
        int sc = (ic->level >= 4 ? 10000 : 0) + (ic->cstate.sub_478A20() == 5 ? 300 : 0) - std::min(dSq, 4000);
        if (sc > bestImpScore) {
            bestImpScore = sc;
            bestImp = ic;
        }
    }
    uint16_t dropX = 0, dropY = 0;
    bool haveDrop = false;
    if (bestImp) {
        if (findValidDropTileAroundPoint(cp->world, myTag, bestImp, bestX, bestY, 3, dropX, dropY)) {
            haveDrop = true;
        } else {
            // v15.3: Prisoner lies on neutral/Hero floor away from claimed territory — drop an idle imp
            // on the closest safe own claimed frontier tile toward (bestX, bestY) so it walks out & hauls!
            dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
            if (heart) {
                int steps = 16;
                for (int s = 1; s <= steps && !haveDrop; ++s) {
                    int px = (int) bestX + (((int) heart->x - (int) bestX) * s) / steps;
                    int py = (int) bestY + (((int) heart->y - (int) bestY) * s) / steps;
                    if (px < 1 || py < 1 || !cp->world->v_testCoordsInBounds_509090((uint32_t) px, (uint32_t) py)) continue;
                    if (findValidDropTileAroundPoint(cp->world, myTag, bestImp, (uint16_t) px, (uint16_t) py, 2, dropX, dropY)) {
                        int dToP = std::max(std::abs((int) dropX - (int) bestX), std::abs((int) dropY - (int) bestY));
                        if (dToP <= 18) {
                            haveDrop = true;
                        }
                    }
                }
            }
        }
    }
    if (bestImp && haveDrop) {
        bool moved = safeMoveCreatureToTile(cp, bestImp, dropX, dropY, "prisoner-haul-imp");
        recordTagCooldown(tactics->prisonerHaulCooldowns, 12, tactics->prisonerHaulCooldownNext,
                          bestPrisoner->f0_tagId, tick, moved);
        recordImpOnRecentArray(tactics->prisonerImpCooldowns, 8, bestImp->f0_tagId, tick, moved);
        if (moved) {
            ++tactics->prisonerHaulDispatches;
            aiLog("[smart_ai] prisoner-haul: player=%d tick=%u enemy=%u(type=%u,lvl=%u) at (%u,%u) -> imp=%d drop=(%u,%u) prison=%d/%d (total=%d)",
                  (int) myTag, tick, (unsigned) bestPrisoner->f0_tagId,
                  (unsigned) bestPrisoner->typeId, (unsigned) bestPrisoner->level,
                  (unsigned) bestX, (unsigned) bestY,
                  (int) bestImp->f0_tagId, (unsigned) dropX, (unsigned) dropY,
                  inv.prison.used, inv.prison.capacity, tactics->prisonerHaulDispatches);
            return (char) (tendancySpeedLeft - 1);
        }
    }
    return tendancySpeedLeft;
}

// ============================================================================
// v14.1: Proactive Honest Bridge Planner & Builder (Water & Lava universality)
// ============================================================================

bool patch::smart_ai::smartBridgeBuilder() {
    return enabled() && o_smart_bridge_builder.get();
}

char patch::smart_ai::tickSmartBridgeBuilder(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartBridgeBuilder()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (tick < 900u) return tendancySpeedLeft;
    if (tactics->lastBridgeBuildTick != 0u && tick >= tactics->lastBridgeBuildTick
        && (tick - tactics->lastBridgeBuildTick) < 90u) {
        return tendancySpeedLeft;
    }
    if (tactics->lastBridgeTrapSellTick != 0u && tick >= tactics->lastBridgeTrapSellTick
        && (tick - tactics->lastBridgeTrapSellTick) < 360u) {
        return tendancySpeedLeft;  // v15.6: keep collapsed lava bridge open while enemies burn / vanguard dies!
    }
    // Audit Fix (#3a): Compute liquidHeavyMap BEFORE the slab cap so wide 16-22 tile straits on
    // Alcatraz/Hopping/Islands are NOT cut off mid-ocean at 24 slabs!
    bool liquidHeavyMap = (tactics->passport.computed
                           && (tactics->passport.isIslandMap || tactics->passport.lavaWaterRatioPct >= 15));
    int maxBridgeSlabs = liquidHeavyMap ? 56 : 24;
    if (tactics->bridgesBuiltSlabs >= maxBridgeSlabs) {
        return tendancySpeedLeft;
    }
    if (hasRealCombatImpl(cp) || tactics->situation.heartInDanger) {
        return tendancySpeedLeft;
    }

    bool canWood = (cp->cplayer->fun_4BAB20(CRoom_typeId_WoodenBridge) == 3)
                   && !isRoomBuildDisabled(cp, CRoom_typeId_WoodenBridge);
    bool canStone = (cp->cplayer->fun_4BAB20(CRoom_typeId__StoneBridge) == 3)
                    && !isRoomBuildDisabled(cp, CRoom_typeId__StoneBridge);
    if (!canWood && !canStone) return tendancySpeedLeft;

    int woodCost = canWood ? std::max(1, roomSlabCost(cp->world, CRoom_typeId_WoodenBridge)) : 999999;
    int stoneCost = canStone ? std::max(1, roomSlabCost(cp->world, CRoom_typeId__StoneBridge)) : 999999;
    int minCost = std::min(woodCost, stoneCost);
    int bridgeArmy = countLivingCombatCreatures(cp);
    // v22.1 Island-Famine Breakout: On mined-out water/lava islands (Islands, Styx, FireAndWater),
    // paydayTight + 1800g reserve created a Catch-22 deadlock (can't mine gold without a 200g bridge,
    // can't build bridge because no gold!). Allow breakout bridging with >= 2x slab cost!
    bool islandGoldFamine = (tick >= 2400u && bridgeArmy >= 6
                             && cp->cplayer->money >= minCost * 2
                             && (tactics->outcome.consecutiveDigStalls >= 1
                                 || tactics->goldStallRecoveries >= 2
                                 || (tactics->paydayTight && tactics->goldNetPer300Ticks <= 0)));
    if (tactics->paydayTight && !islandGoldFamine) {
        return tendancySpeedLeft;
    }
    if (!islandGoldFamine && cp->cplayer->money < minCost * 3 + 1200) return tendancySpeedLeft;
    if (cp->cplayer->money < minCost * 2) return tendancySpeedLeft;
    if (!islandGoldFamine && shouldHoldGoldForLibrary(cp) && cp->cplayer->money < 8000) return tendancySpeedLeft;

    RoomInventory bridgeInv;
    collectRoomInventory(cp, bridgeInv);
    // Do not open water/lava bridges into unexplored/Hero/enemy shores before AI has a real defense force
    // (v15.1b: require Library/unavailable + >=6 fighters for gold bridges, or true famine <2000g after t=1800,
    // so AI never bridges its undefended base wide open on minute 1 as on Frosty S1).
    bool libReady = hasLibraryOrUnavailable(cp, bridgeInv);
    // v19.7 10-Map Autopsy Fix: If trapped on a tiny water/lava starting island (<= 115 tiles,
    // unable to place Lair like FireAndWater), allow immediate expansion bridge to the mainland!
    bool trappedOnSmallIsland = (tick >= 900u && (int) cp->cplayer->dungeonArea <= 115
                                 && bridgeInv.lair.rooms == 0
                                 && cp->cplayer->money >= minCost * 3 + 1200);
    bool allowExpansionBridges = (libReady && bridgeArmy >= 10) || trappedOnSmallIsland || islandGoldFamine;
    bool allowGoldBridges = (libReady && bridgeArmy >= 6)
                            || (bridgeArmy >= 4 && cp->cplayer->money < 2000 && tick >= 1800u)
                            || trappedOnSmallIsland || islandGoldFamine;
    if (!allowExpansionBridges && !allowGoldBridges) return tendancySpeedLeft;
    // v15.1: throttle starting brand-new bridges (600t, or 1200t once >=14 slabs built) while still
    // completing any partially-built bridge (fromExistingBridge) every 90 ticks.
    uint32_t newBridgeCd = (tactics->bridgesBuiltSlabs >= 14) ? 1200u : 600u;
    bool canStartNewBridge = (tactics->lastNewBridgeStartTick == 0u || tick < tactics->lastNewBridgeStartTick
                              || (tick - tactics->lastNewBridgeStartTick) >= newBridgeCd);
    // P0 #5: On water/lava-heavy maps (liquidHeavyMap computed above), extend bridge ray to 22 tiles!
    int maxBridgeRay = (allowExpansionBridges && liquidHeavyMap && bridgeArmy >= 10
                        && cp->cplayer->money >= minCost * 3 + 1500)
                       ? 22
                       : ((allowExpansionBridges && bridgeArmy >= 12 && cp->cplayer->money >= minCost * 4 + 2000) ? 14 : 9);

    tactics->lastBridgeBuildTick = tick;

    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    if (mapW <= 6 || mapH <= 6) return tendancySpeedLeft;

    uint16_t myTag = cp->cplayer->f0_tagId;
    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    static const int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int bestStartX = -1, bestStartY = -1;
    int bestDx = 0, bestDy = 0;
    int bestSpan = 0;
    int bestBridgeType = 0;
    int bestScore = INT32_MIN;
    bool bestFromExisting = false;
    bool bestLavaWoodHop = false;
    const char *bestReason = "land";

    // v15.0 Phase 1: bounding-box acceleration around own rooms, creatures and Heart
    // (avoids scanning full 128x128 maps when 2-4 Smart AIs run concurrently).
    int bbMinX = mapW - 3, bbMaxX = 2;
    int bbMinY = mapH - 3, bbMaxY = 2;
    auto expandBb = [&](int x, int y, int pad) {
        bbMinX = std::min(bbMinX, std::max(2, x - pad));
        bbMaxX = std::max(bbMaxX, std::min(mapW - 3, x + pad));
        bbMinY = std::min(bbMinY, std::max(2, y - pad));
        bbMaxY = std::max(bbMaxY, std::min(mapH - 3, y + pad));
    };
    if (dk2::Pos2us *bh = cp->cplayer->getDungeonHeartPosition()) {
        expandBb((int) bh->x, (int) bh->y, 16);
    }
    uint16_t bbRoomTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(bbRoomTag); ++guard) {
        const dk2::CRoom *r = (const dk2::CRoom *) dk2::sceneObjects[bbRoomTag];
        if (!r) break;
        uint16_t nextR = r->playerRoomListNodeY;
        if (!r->destroyed && !r->beingDeleted && r->playerId == myTag) {
            expandBb((int) r->centrePos.x, (int) r->centrePos.y, 12);
        }
        if (nextR == bbRoomTag) break;
        bbRoomTag = nextR;
    }
    forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
        if (c->f3C_health > 0) {
            expandBb((int) (c->f16_pos.x >> 12), (int) (c->f16_pos.y >> 12), 10);
        }
        return true;
    });
    if (bbMinX > bbMaxX || bbMinY > bbMaxY) {
        bbMinX = 2; bbMaxX = mapW - 3;
        bbMinY = 2; bbMaxY = mapH - 3;
    }

    for (int y = bbMinY; y <= bbMaxY; ++y) {
        for (int x = bbMinX; x <= bbMaxX; ++x) {
            if (!isGridCellVisible(visGrid, visW, visH, x, y)
                && !isTileExplored(*tactics, x, y)) {
                continue;
            }
            dk2::MyMapElement *ownMe = cp->world->v_getMapElem(x, y);
            if (!ownMe || (ownMe->_playerIdFFF & 0x0FFFu) != myTag) continue;
            dk2::MyTerrainDataObj *ownTd = cp->world->v_f70_508DD0_getTerrainDataObj(ownMe->arr6DA4A8_idx);
            if (!isTerrainWalkableFloor(ownTd)) continue;

            // Check if this own tile is already a bridge (prioritize completing partial bridges!)
            bool fromExistingBridge = false;
            uint16_t ownRoomTag = (uint16_t) (ownMe->_roomIdFFF & 0x0FFFu);
            if (isValidRoomTag(ownRoomTag)) {
                const dk2::CRoom *r = (const dk2::CRoom *) dk2::sceneObjects[ownRoomTag];
                if (r && (r->typeId == CRoom_typeId_WoodenBridge || r->typeId == CRoom_typeId__StoneBridge)) {
                    fromExistingBridge = true;
                }
            }
            if (!fromExistingBridge && !canStartNewBridge) continue;

            for (int d = 0; d < 4; ++d) {
                int dx = kDirs[d][0];
                int dy = kDirs[d][1];
                int sx = x + dx;
                int sy = y + dy;
                if (sx < 2 || sy < 2 || sx >= mapW - 2 || sy >= mapH - 2) continue;

                dk2::MyMapElement *liqMe = cp->world->v_getMapElem(sx, sy);
                if (!liqMe || (liqMe->_roomIdFFF & 0x0FFFu) != 0) continue;
                uint8_t firstTerr = liqMe->arr6DA4A8_idx;
                if (firstTerr != kTerrainWater && firstTerr != kTerrainLava) continue;
                if (!isGridCellVisible(visGrid, visW, visH, sx, sy)
                    && !isTileExplored(*tactics, sx, sy)) {
                    continue;
                }
                if (smartImpDangerUntag() && isTileInDigDangerZone(*tactics, sx, sy, tick, 7)) continue;

                // Pass #14: On Lava maps where StoneBridge is disabled by the map itself (Alcatraz, Hopping, Islands:
                // !canStone && canWood), allow safe ONE-TICK WoodenBridge "lava hops" (span <= 6, strictly to a
                // visible solid shore, never into fog!) so Keepers can actually cross stepping stones!
                bool hasLava = (firstTerr == kTerrainLava);
                bool allowLavaWoodHop = (!canStone && canWood && allowExpansionBridges && !fromExistingBridge);
                if (hasLava && !canStone && !allowLavaWoodHop) continue;

                int span = 0;
                int landX = -1, landY = -1;
                bool validSpan = true;
                int rayLimit = (hasLava && !canStone) ? std::min(maxBridgeRay, 7) : maxBridgeRay;
                for (int step = 0; step < rayLimit; ++step) {
                    int px = sx + dx * step;
                    int py = sy + dy * step;
                    if (px < 2 || py < 2 || px >= mapW - 2 || py >= mapH - 2) {
                        validSpan = false;
                        break;
                    }
                    bool tileKnown = isGridCellVisible(visGrid, visW, visH, px, py)
                                     || isTileExplored(*tactics, px, py);
                    if (!tileKnown) {
                        // NEVER probe blind fog over Lava with burning WoodenBridge!
                        if (hasLava && !canStone) { validSpan = false; break; }
                        // P0 #5: Never reject a wide sea ray just because Sight of Evil revealed >8 water tiles!
                        // When probing toward map center (or extending an existing bridge) on water/lava maps,
                        // advance the bridge incrementally toward the fog horizon!
                        int dCurCtr = std::abs(sx - mapW / 2) + std::abs(sy - mapH / 2);
                        int dNextCtr = std::abs(px - mapW / 2) + std::abs(py - mapH / 2);
                        bool towardCenter = (dNextCtr < dCurCtr);
                        int maxFogStep = (allowExpansionBridges && (liquidHeavyMap || fromExistingBridge)
                                          && (towardCenter || fromExistingBridge))
                                         ? (maxBridgeRay - 1)
                                         : ((allowExpansionBridges && (bridgeArmy >= 8 || trappedOnSmallIsland)
                                             && towardCenter) ? 10 : 5);
                        if (step >= 1 && step <= maxFogStep) {
                            landX = px;
                            landY = py;
                            span = std::min(step, 6);
                        } else {
                            validSpan = false;
                        }
                        break;
                    }
                    dk2::MyMapElement *pme = cp->world->v_getMapElem(px, py);
                    if (!pme) { validSpan = false; break; }
                    uint8_t tIdx = pme->arr6DA4A8_idx;
                    if ((pme->_roomIdFFF & 0x0FFFu) == 0 && (tIdx == kTerrainWater || tIdx == kTerrainLava)) {
                        if (tIdx == kTerrainLava) hasLava = true;
                        if (hasLava && !canStone && (!allowLavaWoodHop || span >= 6)) { validSpan = false; break; }
                        ++span;
                        // P0 #5: If Sight of Evil revealed an entire 22-tile open sea strait toward map center
                        // on an island/liquid map, step the bridge forward 3 slabs at a time instead of aborting!
                        if (!(hasLava && !canStone) && step == maxBridgeRay - 1 && allowExpansionBridges && liquidHeavyMap) {
                            int dCurCtr = std::abs(sx - mapW / 2) + std::abs(sy - mapH / 2);
                            int dEndCtr = std::abs(px - mapW / 2) + std::abs(py - mapH / 2);
                            if (dEndCtr < dCurCtr || fromExistingBridge) {
                                landX = px;
                                landY = py;
                                span = 3;
                            }
                        }
                        continue;
                    }
                    // Hit opposite shore!
                    landX = px;
                    landY = py;
                    break;
                }
                if (!validSpan || span <= 0 || landX < 0) continue;
                bool isLavaWoodHop = (hasLava && !canStone && canWood);
                if (isLavaWoodHop && span > 6) continue;
                if (isPeaceTruceActive(tick)) {
                    dk2::Pos2us *ownHb = cp->cplayer->getDungeonHeartPosition();
                    bool bridgeToEnemyHalf = false;
                    if (ownHb) {
                        int dOwnSq = (landX - (int) ownHb->x) * (landX - (int) ownHb->x)
                                     + (landY - (int) ownHb->y) * (landY - (int) ownHb->y);
                        int pGuardB = 0;
                        for (uint16_t pTagB = cp->world->playerList.allocatedList; pTagB != 0 && pGuardB < 32; ++pGuardB) {
                            dk2::CPlayer *op = (dk2::CPlayer *) getSceneObjectSafe(pTagB);
                            if (!op) break;
                            pTagB = op->nextIdx;
                            if (op->f0_tagId == myTag || !isHostileKeeperId(cp, op->f0_tagId)) continue;
                            if (op->f0_tagId == dk2::g_goodPlayerId || op->f0_tagId == dk2::g_neutralPlayerId) continue;
                            dk2::Pos2us *eh = op->getDungeonHeartPosition();
                            if (!eh || (eh->x == 0 && eh->y == 0)) continue;
                            int dEnSq = (landX - (int) eh->x) * (landX - (int) eh->x)
                                        + (landY - (int) eh->y) * (landY - (int) eh->y);
                            if (dOwnSq + 80 >= dEnSq) {
                                bridgeToEnemyHalf = true;
                                break;
                            }
                        }
                    }
                    if (bridgeToEnemyHalf) continue;
                }

                // Evaluate opposite shore strictly using fair visibility / explored info
                int bType = (hasLava && canStone) ? CRoom_typeId__StoneBridge
                                                  : (canWood ? CRoom_typeId_WoodenBridge : CRoom_typeId__StoneBridge);
                int bCost = (bType == CRoom_typeId__StoneBridge) ? stoneCost : woodCost;
                int minMoneyNeeded = isLavaWoodHop
                                     ? (bCost * span + 1200)
                                     : (islandGoldFamine
                                        ? (bCost * 2)
                                        : ((span > 9) ? (bCost * 4 + 2000) : (bCost * std::min(span, 3) + 800)));
                if (cp->cplayer->money < minMoneyNeeded) continue;
                if (span > 9 && (!allowExpansionBridges || (!islandGoldFamine && bridgeArmy < 12))) continue;

                int shoreValue = 0;
                const char *reason = "shore";
                bool shoreKnown = isGridCellVisible(visGrid, visW, visH, landX, landY)
                                  || isTileExplored(*tactics, landX, landY);
                if (!shoreKnown) {
                    if (!allowExpansionBridges || isLavaWoodHop) continue;
                    shoreValue = islandGoldFamine ? 420 : 340;
                    reason = "unexplored-shore";
                } else {
                    dk2::MyMapElement *lme = cp->world->v_getMapElem(landX, landY);
                    if (!lme) continue;
                    uint8_t lTerr = lme->arr6DA4A8_idx;
                    uint16_t lOwner = (uint16_t) (lme->_playerIdFFF & 0x0FFFu);
                    uint16_t lRoom = (uint16_t) (lme->_roomIdFFF & 0x0FFFu);
                    dk2::MyTerrainDataObj *ltd = cp->world->v_f70_508DD0_getTerrainDataObj(lTerr);

                    // Reject impenetrable / non-diggable solid rock (allow diggable Earth/Gold/Gems with 0x08!)
                    bool openSeaProbe = (!isLavaWoodHop && liquidHeavyMap && allowExpansionBridges
                                         && (lTerr == kTerrainWater || lTerr == kTerrainLava));
                    if (!openSeaProbe && (!ltd || lTerr == kTerrainImpenetrableRock
                        || ((ltd->_flags & 0x01) != 0 && (ltd->_flags & 0x08) == 0))) continue;
                    if (!openSeaProbe && lOwner == myTag) continue;

                    bool isEnemy = (!openSeaProbe && lOwner != 0 && lOwner != dk2::g_neutralPlayerId
                                    && lOwner != dk2::g_goodPlayerId
                                    && lOwner < 4096u && dk2::sceneObjectsPresent[lOwner]
                                    && cp->cplayer->fun_4BF390(lOwner) != 0);
                    bool isReadyHeroShore = (!openSeaProbe && lOwner == dk2::g_goodPlayerId
                                             && bridgeInv.prison.rooms > 0
                                             && bridgeArmy >= 6);
                    if (openSeaProbe) {
                        shoreValue = fromExistingBridge ? 360 : 290;
                        reason = "open-sea-probe";
                    } else if (goldHintHasRemainingGold(cp->world, landX, landY, 3, tactics)) {
                        if (!allowGoldBridges) continue;
                        shoreValue = 620;
                        reason = "gold-vein";
                    } else if (lTerr == kTerrainNeutralManaVault) {
                        if (!allowExpansionBridges) continue;
                        shoreValue = 560;
                        reason = "mana-vault";
                    } else if (isEnemy) {
                        if (!allowExpansionBridges || isPeaceTruceActive(tick)) continue;
                        // v27.0 Wave 2 Amphibious Bridge-Breach: bonus from VulnerabilityMap for low-threat enemy flanks!
                        int vulnBonus = tactics->influence.valid
                                        ? std::min(180, sampleInfluenceVulnerability(*tactics, landX, landY))
                                        : 0;
                        shoreValue = 540 + vulnBonus;
                        reason = (lRoom != 0) ? "enemy-room" : "enemy-flank";
                    } else if (isReadyHeroShore) {
                        if (!allowExpansionBridges) continue;
                        shoreValue = 510;
                        reason = "hero-island";
                    } else if (lRoom != 0 && lOwner == dk2::g_neutralPlayerId) {
                        if (!allowExpansionBridges) continue;
                        shoreValue = 500;
                        reason = "neutral-room";
                    } else if (ltd && ((ltd->_flags & 0x08) != 0 || isTerrainWalkableFloor(ltd))) {
                        if (!allowExpansionBridges) continue;
                        shoreValue = 320;
                        reason = "open-land";
                    } else {
                        continue;
                    }
                }

                // Skip if a parallel own bridge already exists right beside (sx,sy) to avoid wasting gold on 3-wide bridges
                int px1 = sx - dy, py1 = sy + dx;
                int px2 = sx + dy, py2 = sy - dx;
                bool parallelBridge = false;
                for (int side = 0; side < 2; ++side) {
                    int ax = (side == 0) ? px1 : px2;
                    int ay = (side == 0) ? py1 : py2;
                    if (ax >= 2 && ay >= 2 && ax < mapW - 2 && ay < mapH - 2) {
                        dk2::MyMapElement *ame = cp->world->v_getMapElem(ax, ay);
                        if (ame && (ame->_playerIdFFF & 0x0FFFu) == myTag) {
                            uint16_t arTag = (uint16_t) (ame->_roomIdFFF & 0x0FFFu);
                            if (isValidRoomTag(arTag)) {
                                const dk2::CRoom *ar = (const dk2::CRoom *) dk2::sceneObjects[arTag];
                                if (ar && (ar->typeId == CRoom_typeId_WoodenBridge || ar->typeId == CRoom_typeId__StoneBridge)) {
                                    parallelBridge = true;
                                }
                            }
                        }
                    }
                }
                if (parallelBridge && !fromExistingBridge) continue;
                // Audit Fix (#3b): For ocean/fog probes from an existing bridge, extend STRICTLY straight ahead
                // from the bridge tip (tile behind x-dx,y-dy is own floor/bridge AND no parallel bridge beside sx,sy)
                // so open-sea-probe NEVER grows sideways T-branches into empty ocean!
                bool isSeaProbeReason = (std::strcmp(reason, "open-sea-probe") == 0
                                         || std::strcmp(reason, "unexplored-shore") == 0);
                if (fromExistingBridge && isSeaProbeReason) {
                    if (parallelBridge) continue;
                    int backX = x - dx, backY = y - dy;
                    if (backX < 1 || backY < 1 || backX >= mapW - 1 || backY >= mapH - 1) continue;
                    dk2::MyMapElement *bme = cp->world->v_getMapElem(backX, backY);
                    if (!bme || (bme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                }

                int score = shoreValue + (fromExistingBridge ? 450 : 0) - span * (span > 9 ? 55 : 75);
                if (score > bestScore) {
                    bestScore = score;
                    bestStartX = sx;
                    bestStartY = sy;
                    bestDx = dx;
                    bestDy = dy;
                    bestSpan = span;
                    bestBridgeType = bType;
                    bestFromExisting = fromExistingBridge;
                    bestLavaWoodHop = isLavaWoodHop;
                    bestReason = reason;
                }
            }
        }
    }

    if (bestStartX < 0 || bestBridgeType == 0) return tendancySpeedLeft;
    if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, bestStartX, bestStartY, 7) > 0) {
        return tendancySpeedLeft;
    }

    int costPerSlab = std::max(1, roomSlabCost(cp->world, bestBridgeType));
    int built = 0;
    // Pass #14: One-tick full-span lay for burning WoodenBridge lava-hops (span <= 6, strictly 1 tile wide!)
    int maxBuildNow = bestLavaWoodHop ? bestSpan : std::min(3, bestSpan);
    // v27.0 Wave 1: Budget-gated 2-tile assault bridges! Under tight gold (<11k) keep 1-tile economical span;
    // when rich (>=11k) or assaulting an enemy shore with surplus gold, lay a parallel 2nd lane to end traffic jams!
    bool isAssaultBridge = (std::strcmp(bestReason, "enemy-room") == 0
                            || std::strcmp(bestReason, "enemy-flank") == 0);
    // Audit Fix (4.6): Check if a parallel own bridge already exists beside bestStartX/Y (prevents building 3-wide bridges!)
    // and try BOTH perpendicular sides (-bestDy,+bestDx) and (+bestDy,-bestDx) when laying a 2-tile bridge!
    auto isOwnBridgeAt = [&](int ax, int ay) -> bool {
        if (ax < 2 || ay < 2 || ax >= mapW - 2 || ay >= mapH - 2) return false;
        dk2::MyMapElement *ame = cp->world->v_getMapElem(ax, ay);
        if (!ame || (ame->_playerIdFFF & 0x0FFFu) != myTag) return false;
        uint16_t arTag = (uint16_t) (ame->_roomIdFFF & 0x0FFFu);
        if (!isValidRoomTag(arTag)) return false;
        const dk2::CRoom *ar = (const dk2::CRoom *) dk2::sceneObjects[arTag];
        return ar && (ar->typeId == CRoom_typeId_WoodenBridge || ar->typeId == CRoom_typeId__StoneBridge);
    };
    bool alreadyHasParallel = isOwnBridgeAt(bestStartX - bestDy, bestStartY + bestDx)
                              || isOwnBridgeAt(bestStartX + bestDy, bestStartY - bestDx);
    bool isSeaProbe = (std::strcmp(bestReason, "open-sea-probe") == 0
                       || std::strcmp(bestReason, "unexplored-shore") == 0);
    bool wantWideBridge = !bestLavaWoodHop && !isSeaProbe && !alreadyHasParallel && !tactics->paydayTight
                          && (cp->cplayer->money >= 11000
                              || (isAssaultBridge && cp->cplayer->money >= costPerSlab * 4 + 2500));
    int perpSides[2][2] = {{-bestDy, bestDx}, {bestDy, -bestDx}};
    int chosenSide = -1;
    for (int step = 0; step < maxBuildNow; ++step) {
        if (cp->cplayer->money < costPerSlab) break;
        int bx = bestStartX + bestDx * step;
        int by = bestStartY + bestDy * step;
        if (cp->cplayer->fun_4C5B40((uint32_t) bx, (uint32_t) by, bestBridgeType, 0, 0)) {
            ++built;
            if (wantWideBridge && cp->cplayer->money >= costPerSlab + 1500) {
                for (int sIdx = 0; sIdx < 2; ++sIdx) {
                    int s = (chosenSide >= 0) ? chosenSide : sIdx;
                    int wx = bx + perpSides[s][0];
                    int wy = by + perpSides[s][1];
                    if (wx >= 2 && wy >= 2 && wx < mapW - 2 && wy < mapH - 2) {
                        dk2::MyMapElement *wme = cp->world->v_getMapElem(wx, wy);
                        if (wme && (wme->_roomIdFFF & 0x0FFFu) == 0
                            && (wme->arr6DA4A8_idx == kTerrainWater
                                || (wme->arr6DA4A8_idx == kTerrainLava && bestBridgeType == CRoom_typeId__StoneBridge))) {
                            if (cp->cplayer->fun_4C5B40((uint32_t) wx, (uint32_t) wy, bestBridgeType, 0, 0)) {
                                chosenSide = s;
                                ++built;
                                break;
                            }
                        }
                    }
                    if (chosenSide >= 0) break;
                }
            }
        } else {
            break;
        }
    }
    if (built > 0) {
        invalidateTickCaches(cp);
        if (!bestFromExisting) {
            tactics->lastNewBridgeStartTick = tick;
        }
        // Temporary burning WoodenBridge lava-hops count lightly (2) so burned hops don't exhaust the cap forever!
        tactics->bridgesBuiltSlabs += bestLavaWoodHop ? 2 : built;
        aiLog("[smart_ai] smart-bridge-builder: player=%d tick=%u built %d/%d %s slab(s) from (%d,%d) dir=(%d,%d) target=%s%s (total=%d)",
              (int) myTag, tick, built, bestSpan,
              (bestBridgeType == CRoom_typeId__StoneBridge) ? "StoneBridge" : "WoodenBridge",
              bestStartX, bestStartY, bestDx, bestDy, bestReason,
              bestLavaWoodHop ? "[lava-hop]" : "", tactics->bridgesBuiltSlabs);
        // Pass #14(d): Strictly check built == bestSpan && tendancySpeedLeft > 1 before dropping 1 healthy Imp
        // onto the far bridge tip to claim the opposite shore before the wooden planks burn!
        if (bestLavaWoodHop && built == bestSpan && tendancySpeedLeft > 1) {
            int tipX = bestStartX + bestDx * (bestSpan - 1);
            int tipY = bestStartY + bestDy * (bestSpan - 1);
            dk2::CCreature *hopImp = nullptr;
            int bestImpLv = -1;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
                if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || !ic->_belongsTo((int16_t) myTag)) return true;
                if (cp->cplayer->hasThingInHand(ic->f0_tagId) || ic->carryingId != 0 || ic->draggingId != 0) return true;
                if ((ic->stateFlags & 0x00200001u) != 0 || ic->isInBattleFlag != 0) return true;
                if (creatureHealthPercent(ic) < 80) return true;
                if ((int) ic->level > bestImpLv) { bestImpLv = (int) ic->level; hopImp = ic; }
                return true;
            });
            if (hopImp && safeMoveCreatureToTile(cp, hopImp, (uint16_t) tipX, (uint16_t) tipY, "lava-hop-imp")) {
                recordTagCooldown(tactics->selfPreserveCooldowns, 32,
                                  tactics->selfPreserveCooldownNext, hopImp->f0_tagId, tick, true);
                --tendancySpeedLeft;
            }
        }
        return (char) (tendancySpeedLeft - 1);
    }
    return tendancySpeedLeft;
}

// ============================================================================
// v15.3: Fair Neutral Creature Recruitment & Controlled Good/Hero Chamber Harvest
// ============================================================================

char patch::smart_ai::tickNeutralAndHeroHarvest(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;
    if ((cp->flags2 & (1u << 30)) != 0 || cp->cannotAttackCounter != 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;
    if (tactics->situation.heartInDanger || hasRealCombatImpl(cp) || tactics->siegeAlarmActive) {
        return tendancySpeedLeft;
    }

    uint32_t tick = cp->world->getGameTick();
    uint16_t myTag = cp->cplayer->f0_tagId;
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;

    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    // Part A: Recruit fairly-discovered Neutral (unowned) creatures (g_neutralPlayerId).
    // In DK2, neutral creatures join the first Keeper who reaches/claims adjacent to them!
    if (tactics->lastNeutralRecruitTick == 0u || tick < tactics->lastNeutralRecruitTick
        || (tick - tactics->lastNeutralRecruitTick) >= 90u) {
        int bestIdx = -1;
        int bestDistSq = INT32_MAX;
        uint16_t bestNx = 0, bestNy = 0;
        for (int ni = 0; ni < 8; ++ni) {
            auto &ns = tactics->discoveredNeutrals[ni];
            if (!ns.used) continue;
            if (!isValidCreatureTag(ns.tag)) {
                ns.used = false;
                continue;
            }
            const dk2::CCreature *nc = (const dk2::CCreature *) dk2::sceneObjects[ns.tag];
            if (!nc || nc->f3C_health <= 0 || nc->f24_playerId != dk2::g_neutralPlayerId) {
                ns.used = false;
                continue;
            }
            if (ns.attempts >= 3u) continue;
            uint32_t retryCd = 300u << std::min<uint32_t>(ns.attempts, 2u);
            if (ns.lastDispatchTick != 0u && tick >= ns.lastDispatchTick
                && (tick - ns.lastDispatchTick) < retryCd) {
                continue;
            }
            // v26.0 strict fog-of-war: only refresh neutral coords while visible in visGrid; otherwise use last seen ns.x/ns.y!
            int liveNx = (int) (nc->f16_pos.x >> 12);
            int liveNy = (int) (nc->f16_pos.y >> 12);
            if (isGridCellVisible(visGrid, visW, visH, liveNx, liveNy)) {
                ns.x = (uint16_t) liveNx;
                ns.y = (uint16_t) liveNy;
            }
            int nx = (int) ns.x;
            int ny = (int) ns.y;
            if (nx < 1 || ny < 1 || !cp->world->v_testCoordsInBounds_509090((uint32_t) nx, (uint32_t) ny)) continue;
            if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, nx, ny, 5) > 0) continue;
            int dx = nx - (int) heart->x;
            int dy = ny - (int) heart->y;
            int dSq = dx * dx + dy * dy;
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                bestIdx = ni;
                bestNx = (uint16_t) nx;
                bestNy = (uint16_t) ny;
            }
        }

        if (bestIdx >= 0) {
            auto &ns = tactics->discoveredNeutrals[bestIdx];
            tactics->lastNeutralRecruitTick = tick;
            ns.lastDispatchTick = tick;

            bool openReach = isTileReachableByOpenGrid(cp, visGrid, visW, visH, bestNx, bestNy);
            if (openReach) {
                HotPoint hotPoints[16];
                int hotCount = collectHotPoints(cp, hotPoints, 16);
                std::vector<dk2::CCreature *> freeImps;
                collectFreeIdleImps(cp, hotPoints, hotCount, freeImps);
                dk2::CCreature *imp = freeImps.empty()
                                      ? nullptr
                                      : pickNearestIdleImp(cp, *tactics, freeImps, tactics->prisonerImpCooldowns,
                                                           8, bestNx, bestNy, tick);
                if (imp) {
                    uint16_t dropX = 0, dropY = 0;
                    bool foundDrop = findValidDropTileAroundPoint(cp->world, myTag, imp, bestNx, bestNy, 3, dropX, dropY);
                    if (!foundDrop) {
                        for (int s = 1; s <= 16 && !foundDrop; ++s) {
                            int px = (int) bestNx + (((int) heart->x - (int) bestNx) * s) / 16;
                            int py = (int) bestNy + (((int) heart->y - (int) bestNy) * s) / 16;
                            if (px < 1 || py < 1 || !cp->world->v_testCoordsInBounds_509090((uint32_t) px, (uint32_t) py)) continue;
                            if (findValidDropTileAroundPoint(cp->world, myTag, imp, (uint16_t) px, (uint16_t) py, 2, dropX, dropY)) {
                                foundDrop = true;
                            }
                        }
                    }
                    if (foundDrop && safeMoveCreatureToTile(cp, imp, dropX, dropY, "neutral-recruit-imp")) {
                        ++ns.attempts;
                        ++tactics->neutralRecruitDispatches;
                        aiLog("[smart_ai] neutral-recruit: player=%d tick=%u mode=imp-claim target=%u(lvl=%u) at (%u,%u) -> imp=%d drop=(%u,%u) (attempt=%u total=%d)",
                              (int) myTag, tick, (unsigned) ns.tag, (unsigned) ns.level,
                              (unsigned) bestNx, (unsigned) bestNy, (int) imp->f0_tagId,
                              (unsigned) dropX, (unsigned) dropY, (unsigned) ns.attempts,
                              tactics->neutralRecruitDispatches);
                        return (char) (tendancySpeedLeft - 1);
                    }
                }
            } else {
                // Neutral creature sits behind diggable earth — carve a direct 6-tile shaft to claim it!
                ++ns.attempts;
                int digX = -1, digY = -1, fDistSq = INT32_MAX;
                int tagged = dispatchDigCorridorToward(cp, (int) bestNx, (int) bestNy, 6, digX, digY, fDistSq);
                if (tagged > 0) {
                    ++tactics->neutralRecruitDispatches;
                    aiLog("[smart_ai] neutral-recruit: player=%d tick=%u mode=dig-breach target=%u(lvl=%u) at (%u,%u) tagged=%d at (%d,%d) (attempt=%u total=%d)",
                          (int) myTag, tick, (unsigned) ns.tag, (unsigned) ns.level,
                          (unsigned) bestNx, (unsigned) bestNy, tagged, digX, digY,
                          (unsigned) ns.attempts, tactics->neutralRecruitDispatches);
                    return (char) (tendancySpeedLeft - 1);
                }
            }
        }
    }

    // Part B: Controlled Good/Hero Chamber Breach (only AFTER Library + functional 3x3 Prison + 1.4x power!).
    if (tactics->goodHeroesSeen
        && (tactics->goodHeroX || tactics->goodHeroY)
        && tick >= tactics->goodHeroLastSeenTick
        && (tick - tactics->goodHeroLastSeenTick) <= 1800u
        && (tactics->lastHeroHarvestTick == 0u || tick < tactics->lastHeroHarvestTick
            || (tick - tactics->lastHeroHarvestTick) >= 240u)) {
        if (std::max(std::abs((int) tactics->goodHeroX - (int) tactics->lastHeroBreachX),
                     std::abs((int) tactics->goodHeroY - (int) tactics->lastHeroBreachY)) > 6) {
            tactics->goodHeroBreachAttempts = 0;
        }
        RoomInventory inv;
        collectRoomInventory(cp, inv);
        if (tactics->goodHeroBreachAttempts < 3u
            && hasLibraryOrUnavailable(cp, inv)
            && inv.prison.rooms > 0 && inv.prison.capacity >= 4 && inv.prison.used < inv.prison.capacity
            && tactics->situation.valid
            && tactics->situation.combatCount >= 7
            && tactics->situation.avgHpPct >= 75) {
            int ownPower = 0;
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(c) || c->f3C_health <= 0) continue;
                ownPower += std::max(50, defenceFor(c));
            }
            int heroPwr = std::max(350, tactics->goodHeroPower);
            if (ownPower * 100 >= heroPwr * 140) {
                tactics->lastHeroHarvestTick = tick;
                tactics->lastHeroBreachX = tactics->goodHeroX;
                tactics->lastHeroBreachY = tactics->goodHeroY;
                if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, tactics->goodHeroX, tactics->goodHeroY)) {
                    ++tactics->goodHeroBreachAttempts;
                    int digX = -1, digY = -1, fDistSq = INT32_MAX;
                    int tagged = dispatchDigCorridorToward(cp, (int) tactics->goodHeroX, (int) tactics->goodHeroY,
                                                           6, digX, digY, fDistSq);
                    if (tagged > 0) {
                        ++tactics->heroHarvestDispatches;
                        aiLog("[smart_ai] hero-harvest: player=%d tick=%u mode=breach-chamber heroes=%d(pwr=%d,maxLv=%d) at (%u,%u) ownPwr=%d prison=%d/%d tagged=%d at (%d,%d) (attempt=%u total=%d)",
                              (int) myTag, tick, tactics->goodHeroCount, heroPwr, tactics->goodHeroMaxLevel,
                              (unsigned) tactics->goodHeroX, (unsigned) tactics->goodHeroY,
                              ownPower, inv.prison.used, inv.prison.capacity,
                              tagged, digX, digY, (unsigned) tactics->goodHeroBreachAttempts,
                              tactics->heroHarvestDispatches);
                        return (char) (tendancySpeedLeft - 1);
                    }
                }
            }
        }
    }

    return tendancySpeedLeft;
}

// ============================================================================
// v15.4: Tactical Magic Special Box Acquisition (Unguarded & Guarded) + Virtuoso Activation
// ============================================================================

char patch::smart_ai::tickSmartSpecialBoxManager(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;
    if ((cp->flags2 & (1u << 30)) != 0 || cp->cannotAttackCounter != 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;
    if (tactics->situation.heartInDanger || hasRealCombatImpl(cp) || tactics->siegeAlarmActive) {
        return tendancySpeedLeft;
    }

    uint32_t tick = cp->world->getGameTick();
    if (tactics->lastSpecialManageTick != 0u && tick >= tactics->lastSpecialManageTick
        && (tick - tactics->lastSpecialManageTick) < 75u) {
        return tendancySpeedLeft;
    }

    uint16_t myTag = cp->cplayer->f0_tagId;
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;

    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    int bestIdx = -1;
    int bestScore = INT32_MIN;
    for (int si = 0; si < 16; ++si) {
        auto &ss = tactics->discoveredSpecials[si];
        if (!ss.used) continue;
        if (ss.attempts >= 3u) continue;
        if (wasTagOnCooldown(tactics->specialTagCooldowns, 16, ss.tag, tick, 480u)) continue;
        uint32_t retryCd = 240u << std::min<uint32_t>(ss.attempts, 2u);
        if (ss.lastDispatchTick != 0u && tick >= ss.lastDispatchTick
            && (tick - ss.lastDispatchTick) < retryCd) {
            continue;
        }
        if (ss.tag == 0 || ss.tag >= 4096u || !dk2::sceneObjectsPresent[ss.tag]) {
            ss.used = false;
            continue;
        }
        const dk2::CThing *th = (const dk2::CThing *) dk2::sceneObjects[ss.tag];
        if (!th || th->fE_type != 2 || !isMagicSpecialObject((const dk2::CObject *) th)) {
            ss.used = false;
            continue;
        }
        // v26.0 strict fog-of-war: only update special box coords while visible in visGrid; otherwise use last seen ss.x/ss.y!
        int liveBx = (int) (th->f16_pos.x >> 12);
        int liveBy = (int) (th->f16_pos.y >> 12);
        if (isGridCellVisible(visGrid, visW, visH, liveBx, liveBy)) {
            ss.x = (uint16_t) liveBx;
            ss.y = (uint16_t) liveBy;
        }
        int bx = (int) ss.x;
        int by = (int) ss.y;
        if (bx < 1 || by < 1 || !cp->world->v_testCoordsInBounds_509090((uint32_t) bx, (uint32_t) by)) continue;
        dk2::MyMapElement *bme = cp->world->v_getMapElem(bx, by);
        if (bme && (bme->_playerIdFFF & 0x0FFFu) == myTag) {
            tactics->hasOwnedSpecialBox = true;
            ss.used = false;
            continue;
        }
        int dist = std::max(std::abs(bx - (int) heart->x), std::abs(by - (int) heart->y));
        int score = magicSpecialValue(ss.typeId) + (ss.guarded ? -350 : 400) - dist * 8;
        if (score > bestScore) {
            bestScore = score;
            bestIdx = si;
        }
    }
    if (bestIdx < 0) return tendancySpeedLeft;

    auto &ss = tactics->discoveredSpecials[bestIdx];
    bool openReach = isTileReachableByOpenGrid(cp, visGrid, visW, visH, ss.x, ss.y);
    int liveEnemyNear = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, (int) ss.x, (int) ss.y, 6);
    bool isGuarded = ss.guarded || (liveEnemyNear > 0);

    // Case A: Unguarded Magic Special Box — claim immediately via Imp or short dig tunnel!
    if (!isGuarded) {
        tactics->lastSpecialManageTick = tick;
        ss.lastDispatchTick = tick;
        if (openReach) {
            HotPoint hotPoints[16];
            int hotCount = collectHotPoints(cp, hotPoints, 16);
            std::vector<dk2::CCreature *> freeImps;
            collectFreeIdleImps(cp, hotPoints, hotCount, freeImps);
            dk2::CCreature *imp = freeImps.empty()
                                  ? nullptr
                                  : pickNearestIdleImp(cp, *tactics, freeImps, tactics->prisonerImpCooldowns,
                                                       8, ss.x, ss.y, tick);
            if (imp) {
                uint16_t dropX = 0, dropY = 0;
                bool foundDrop = false;
                auto isOwnClaimedDrop = [&](uint16_t dx, uint16_t dy) -> bool {
                    dk2::MyMapElement *dme = cp->world->v_getMapElem((int) dx, (int) dy);
                    return dme && ((dme->_playerIdFFF & 0x0FFFu) == myTag);
                };
                if (findValidDropTileAroundPoint(cp->world, myTag, imp, ss.x, ss.y, 3, dropX, dropY)
                    && isOwnClaimedDrop(dropX, dropY)) {
                    foundDrop = true;
                }
                if (!foundDrop) {
                    for (int s = 1; s <= 16 && !foundDrop; ++s) {
                        int px = (int) ss.x + (((int) heart->x - (int) ss.x) * s) / 16;
                        int py = (int) ss.y + (((int) heart->y - (int) ss.y) * s) / 16;
                        if (px < 1 || py < 1 || !cp->world->v_testCoordsInBounds_509090((uint32_t) px, (uint32_t) py)) continue;
                        if (findValidDropTileAroundPoint(cp->world, myTag, imp, (uint16_t) px, (uint16_t) py, 2, dropX, dropY)
                            && isOwnClaimedDrop(dropX, dropY)) {
                            foundDrop = true;
                        }
                    }
                }
                if (foundDrop && safeMoveCreatureToTile(cp, imp, dropX, dropY, "special-collect-imp")) {
                    ++ss.attempts;
                    recordTagCooldown(tactics->specialTagCooldowns, 16, tactics->specialTagCooldownNext,
                                      ss.tag, tick, true);
                    ++tactics->specialCollectDispatches;
                    aiLog("[smart_ai] special-collect: player=%d tick=%u mode=imp-claim box=%s(id=%u,tag=%u) at (%u,%u) -> imp=%d drop=(%u,%u) (attempt=%u total=%d)",
                          (int) myTag, tick, magicSpecialName(ss.typeId), (unsigned) ss.typeId, (unsigned) ss.tag,
                          (unsigned) ss.x, (unsigned) ss.y, (int) imp->f0_tagId,
                          (unsigned) dropX, (unsigned) dropY, (unsigned) ss.attempts,
                          tactics->specialCollectDispatches);
                    return (char) (tendancySpeedLeft - 1);
                }
            }
        } else {
            ++ss.attempts;
            recordTagCooldown(tactics->specialTagCooldowns, 16, tactics->specialTagCooldownNext,
                              ss.tag, tick, true);
            int digX = -1, digY = -1, fDistSq = INT32_MAX;
            int tagged = dispatchDigCorridorToward(cp, (int) ss.x, (int) ss.y, 6, digX, digY, fDistSq);
            if (tagged > 0) {
                ++tactics->specialCollectDispatches;
                aiLog("[smart_ai] special-collect: player=%d tick=%u mode=dig-breach box=%s(id=%u,tag=%u) at (%u,%u) tagged=%d at (%d,%d) (attempt=%u total=%d)",
                      (int) myTag, tick, magicSpecialName(ss.typeId), (unsigned) ss.typeId, (unsigned) ss.tag,
                      (unsigned) ss.x, (unsigned) ss.y, tagged, digX, digY, (unsigned) ss.attempts,
                      tactics->specialCollectDispatches);
                return (char) (tendancySpeedLeft - 1);
            }
        }
        return tendancySpeedLeft;
    }

    // Case B: Guarded Magic Special Box — ZERO imp suicide! Hold until army has >= 1.4x power over guards!
    RoomInventory inv;
    collectRoomInventory(cp, inv);
    int ownCount = 0;
    int ownPower = 0;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c) || c->f3C_health <= 0) continue;
        ++ownCount;
        ownPower += std::max(50, defenceFor(c));
    }
    int guardPwr = std::max(300, ss.guardPower);
    bool libOk = hasLibraryOrUnavailable(cp, inv);
    // v18.1 "Shadow Tactician": Contest guarded Magic Special Boxes proactively (>= 1.2x power & >= 5 army!)
    int minHpNeed = (ownPower * 100 >= guardPwr * 180) ? 62 : 70;
    bool hpOk = (!tactics->situation.valid || tactics->situation.avgHpPct >= minHpNeed);
    bool pwrOk = (ownPower * 100 >= guardPwr * 120);
    bool armyReady = libOk && ownCount >= 5 && hpOk && pwrOk;
    if (!armyReady) {
        if (shouldLogThrottled(tactics->specialHoldLogged, tactics->lastSpecialHoldLogTick, tick, 600u)) {
            const char *holdReason = !libOk ? "no-library"
                                     : (ownCount < 6 ? "small-army"
                                        : (!hpOk ? "low-army-hp" : "need-1.4x-power"));
            aiLog("[smart_ai] special-guarded: player=%d tick=%u holding box=%s(id=%u) at (%u,%u) guardPwr=%d ownPwr=%d army=%d reason=%s",
                  (int) myTag, tick, magicSpecialName(ss.typeId), (unsigned) ss.typeId,
                  (unsigned) ss.x, (unsigned) ss.y, guardPwr, ownPower, ownCount, holdReason);
        }
        return tendancySpeedLeft;
    }

    // Army IS ready (>= 1.4x guards): if walled off, carve a controlled breach shaft!
    // (If open-reachable, planFairAttack automatically launches a coordinated CTA onto the guards!)
    if (!openReach) {
        tactics->lastSpecialManageTick = tick;
        ss.lastDispatchTick = tick;
        ++ss.attempts;
        recordTagCooldown(tactics->specialTagCooldowns, 16, tactics->specialTagCooldownNext,
                          ss.tag, tick, true);
        int digX = -1, digY = -1, fDistSq = INT32_MAX;
        int tagged = dispatchDigCorridorToward(cp, (int) ss.x, (int) ss.y, 6, digX, digY, fDistSq);
        if (tagged > 0) {
            ++tactics->specialCollectDispatches;
            aiLog("[smart_ai] special-assault: player=%d tick=%u mode=breach-guarded box=%s(id=%u) at (%u,%u) guardPwr=%d ownPwr=%d tagged=%d at (%d,%d) (attempt=%u)",
                  (int) myTag, tick, magicSpecialName(ss.typeId), (unsigned) ss.typeId,
                  (unsigned) ss.x, (unsigned) ss.y, guardPwr, ownPower, tagged, digX, digY,
                  (unsigned) ss.attempts);
            return (char) (tendancySpeedLeft - 1);
        }
    }
    return tendancySpeedLeft;
}

char patch::smart_ai::tickSmartSpecialActivation(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics || !tactics->hasOwnedSpecialBox) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (tactics->lastSpecialUseTick != 0u && tick >= tactics->lastSpecialUseTick
        && (tick - tactics->lastSpecialUseTick) < 20u) {
        return tendancySpeedLeft;
    }

    uint16_t myTag = cp->cplayer->f0_tagId;
    std::vector<dk2::CObject *> ownedBoxes;
    ownedBoxes.reserve(8);

    auto collectBoxesFromPlayer = [&](dk2::CPlayer *pl) {
        if (!pl) return;
        int16_t objTag = pl->ownedObject_first;
        for (int guard = 0; guard < 512 && objTag > 0 && objTag < 4096; ++guard) {
            if (!dk2::sceneObjectsPresent[objTag]) break;
            dk2::CThing *th = (dk2::CThing *) dk2::sceneObjects[objTag];
            if (!th) break;
            int16_t nextObj = (int16_t) th->fC_playerNodeY;
            if (th->fE_type == 2) {
                dk2::CObject *obj = (dk2::CObject *) th;
                if (isMagicSpecialObject(obj) && (obj->flags & 2u) == 0
                    && !cp->cplayer->hasThingInHand(obj->f0_tagId)) {
                    int ox = (int) (obj->f16_pos.x >> 12);
                    int oy = (int) (obj->f16_pos.y >> 12);
                    if (ox >= 1 && oy >= 1 && cp->world->v_testCoordsInBounds_509090((uint32_t) ox, (uint32_t) oy)) {
                        dk2::MyMapElement *ome = cp->world->v_getMapElem(ox, oy);
                        if (ome && (ome->_playerIdFFF & 0x0FFFu) == myTag) {
                            ownedBoxes.push_back(obj);
                        }
                    }
                }
            }
            if (nextObj == objTag) break;
            objTag = nextObj;
        }
    };
    collectBoxesFromPlayer(cp->cplayer);
    if (ownedBoxes.empty()) {
        // Also check neutral list in case tile was just claimed on this tick before object ownership flipped
        collectBoxesFromPlayer((dk2::CPlayer *) getSceneObjectSafe(dk2::g_neutralPlayerId));
    }
    if (ownedBoxes.empty()) {
        tactics->hasOwnedSpecialBox = false;
        return tendancySpeedLeft;
    }

    // Gather live combat & economy context (O(1) cached inventory/stats + battle HP telemetry)
    RoomInventory inv;
    collectRoomInventory(cp, inv);
    PlayerEconomyStats stats = computePlayerEconomyStats(cp->world, cp->cplayer);

    bool combatNow = hasRealCombatImpl(cp) || tactics->siegeAlarmActive;
    bool ctaActive = ((cp->flags & MCPF_CallToArmsInUse) != 0) || tactics->fairCtaActive;
    int maxCap = std::max(12, (int) cp->cplayer->maxCreatures);
    int money = cp->cplayer->money;
    int maxMana = std::max(1, cp->cplayer->maxMana);
    int manaPct = std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / maxMana), 0, 100);
    int contacts = countSeenEnemyContacts(*tactics);

    int fightingCount = 0;
    int fightHpSum = 0;
    int woundedInBattle = 0;
    int woundedTotal = 0;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c) || c->f3C_health <= 0) continue;
        int hp = creatureHealthPercent(c);
        if (hp < 70) ++woundedTotal;
        if (c->isInBattleFlag != 0) {
            ++fightingCount;
            fightHpSum += hp;
            if (hp < 65) ++woundedInBattle;
        }
    }
    int avgFightHp = (fightingCount > 0) ? (fightHpSum / fightingCount) : 100;

    // Pre-scan best visible enemy creature ONLY if we hold a KillCreatures (127) box!
    bool haveKillBox = false;
    for (dk2::CObject *o : ownedBoxes) {
        if (o->typeId == 127u) {
            haveKillBox = true;
            break;
        }
    }
    dk2::CCreature *bestSnipeTarget = nullptr;
    int bestSnipeScore = INT32_MIN;
    int bestSnipeLevel = 0;
    if (haveKillBox) {
        int visW = 0, visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            pTag = other->nextIdx;
            if (other == cp->cplayer || !cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
            for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
                if (!ec->creatureData || ec->f3C_health <= 0 || isWorker(ec)) continue;
                if ((ec->creatureData->flags & 0x4000) != 0) continue;  // skip Reaper/invulnerable
                if (ec->f0_tagId == tactics->lastKillSpecialTargetTag
                    && tick >= tactics->lastKillSpecialTargetTick
                    && (tick - tactics->lastKillSpecialTargetTick) < 240u) {
                    continue;
                }
                if (ec->cstate.currentStateId == 0xD8 || ec->cstate.currentStateId == 0x4C) continue;
                if ((ec->stateFlags & 0x00200001u) != 0) continue;
                if (isValidRoomTag(ec->roomId)) {
                    const dk2::CRoom *er = (const dk2::CRoom *) dk2::sceneObjects[ec->roomId];
                    if (er && er->playerId == myTag
                        && (er->typeId == CRoom_typeId_Prison || er->typeId == CRoom_typeId_TortureRoom)) {
                        continue;
                    }
                }
                int ex = (int) (ec->f16_pos.x >> 12);
                int ey = (int) (ec->f16_pos.y >> 12);
                if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) continue;
                int s = (int) ec->level * 250 + defenceFor(ec) + (ec->isInBattleFlag != 0 ? 400 : 0);
                if (s > bestSnipeScore) {
                    bestSnipeScore = s;
                    bestSnipeTarget = ec;
                    bestSnipeLevel = (int) ec->level;
                }
            }
        }
    }

    dk2::CObject *bestObj = nullptr;
    uint16_t bestTargetTag = 0;
    const char *bestReason = nullptr;
    int bestUrgency = 0;

    auto typeOnCooldown = [&](uint8_t tid, uint32_t cd) -> bool {
        if (tid < 117u || tid > 128u) return false;
        uint32_t lastT = tactics->lastSpecialTypeTick[tid - 117u];
        return (lastT != 0u && tick >= lastT && (tick - lastT) < cd);
    };

    for (dk2::CObject *obj : ownedBoxes) {
        int urg = 0;
        uint16_t tgt = 0;
        const char *rsn = nullptr;

        switch (obj->typeId) {
        case 128u:  // HealAll: combat trump card!
            if (typeOnCooldown(128u, 240u)) break;
            // v26.0 Wave 4H-B (#14 P0): NEVER waste HealAll on a 100% HP army with 0 wounded (G20 t=5,972)!
            if (tactics->situation.heartInDanger && (woundedTotal >= 2 || stats.avgHpPercent <= 80)) {
                urg = 1000; rsn = "heart-siege-heal";
            } else if (fightingCount >= 3 && (avgFightHp <= 68 || woundedInBattle >= 2)) {
                urg = 990; rsn = "mid-battle-heal";
            } else if (!combatNow && woundedTotal >= 4 && stats.avgHpPercent <= 72) {
                urg = 840; rsn = "post-battle-recovery";
            }
            break;
        case 127u:  // KillCreatures: snipe strongest visible enemy combat creature!
            if (bestSnipeTarget) {
                if (bestSnipeLevel >= 4 || (bestSnipeLevel >= 2 && (combatNow || ctaActive))
                    || (tick >= 7200u && bestSnipeTarget->isInBattleFlag != 0)) {
                    urg = 960;
                    tgt = bestSnipeTarget->f0_tagId;
                    rsn = (bestSnipeLevel >= 4) ? "snipe-elite-enemy" : "snipe-combat-enemy";
                }
            }
            break;
        case 117u:  // IncreaseLevel: v26.0 Wave 4H-B (#10 / Trap #3) — hold until strong mass/levels!
            // Completely removed old (combatCount * 100 >= maxCap * 70) that burned box on 9 Lv1s at t=1.7k!
            if (stats.combatCount >= 13
                || (stats.combatCount >= 10 && stats.avgLevelTenths >= 25)) {
                urg = 920; rsn = "full-army-levelup";
            } else if (tactics->situation.heartInDanger && stats.combatCount >= 6) {
                urg = 950; rsn = "heart-defense-levelup";
            } else if (fightingCount >= 6 && stats.combatCount >= 9) {
                urg = 940; rsn = "decisive-battle-levelup";
            } else if (tick >= 6000u && stats.combatCount >= 9) {
                urg = 890; rsn = "midgame-levelup";
            }
            break;
        case 118u:  // RevealMap: activate once per match (never waste a 2nd RevealMap!)
            if (!tactics->revealMapSpecialActive) {
                urg = 900; rsn = "legal-map-reveal";
            }
            break;
        case 122u:  // ManaBoost: use when mana drops below 50% (or 68% in combat)
            if (manaPct <= 50 || (combatNow && manaPct <= 68)) {
                urg = combatNow ? 890 : 830;
                rsn = combatNow ? "combat-mana-refill" : "low-mana-refill";
            }
            break;
        case 121u:  // IncreaseGold: use when cash is tight without overflowing Treasury
            if (money < 12000 || tactics->paydayTight
                || (money < 22000 && (inv.treasury.capacity == 0 || inv.treasury.capacity - money >= 5000))) {
                urg = (money < 6000 || tactics->paydayTight) ? 880 : 810;
                rsn = tactics->paydayTight ? "payday-gold-boost" : "economy-gold-boost";
            }
            break;
        case 125u:  // MakeHappy: use when creatures are actually unhappy
            if (typeOnCooldown(125u, 240u)) break;
            if (stats.unhappyCount >= 2 || (stats.unhappyCount >= 1 && (combatNow || ctaActive))) {
                urg = 850; rsn = "restore-morale";
            }
            break;
        case 124u:  // ReceiveImps: use when below target imp roster
            if (stats.impCount < std::min(16, (int) cp->maximumImps) || stats.impCount < 10) {
                urg = 820; rsn = "reinforce-imps";
            }
            break;
        case 119u:  // MakeSafe: fortify dungeon once base rooms are carved (2400t per-type cooldown)
            if (typeOnCooldown(119u, 2400u)) break;
            if (stats.dungeonArea >= 120 || tick >= 2400u || contacts > 0) {
                urg = 790; rsn = "fortify-dungeon-walls";
            }
            break;
        case 120u:  // WeakenWalls: fire strictly when pushing/breaching (v27.0: removed stray `|| tick >= 6000u`!)
            if (typeOnCooldown(120u, 2400u)) break;
            if (contacts > 0 && (ctaActive || tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage)) {
                urg = 780; rsn = "breach-enemy-walls";
            }
            break;
        case 123u:  // StunImps: disrupt enemy economy/hauling during pressure or battle
            if (typeOnCooldown(123u, 600u)) break;
            if (contacts > 0 && (combatNow || ctaActive || tick >= 3000u)) {
                urg = 770; rsn = "disrupt-enemy-imps";
            }
            break;
        case 126u:  // MakeUnhappy: sabotage enemy morale right before/during fight
            if (typeOnCooldown(126u, 600u)) break;
            if (contacts > 0 && (combatNow || ctaActive || tick >= 3600u)) {
                urg = 760; rsn = "sabotage-enemy-morale";
            }
            break;
        default:
            break;
        }

        if (urg > bestUrgency) {
            bestUrgency = urg;
            bestObj = obj;
            bestTargetTag = tgt;
            bestReason = rsn;
        }
    }

    if (!bestObj || !bestReason) return tendancySpeedLeft;

    uint8_t actType = bestObj->typeId;
    uint16_t actTag = bestObj->f0_tagId;
    // Exact GameActionHandler_N58 (0x00513760) activation sequence:
    if (bestObj->f188 != 0 && cp->world->currentNoOfGeneratedSpecialsOnLevel > 0) {
        --cp->world->currentNoOfGeneratedSpecialsOnLevel;
    }
    bestObj->sub_4A3FC0(cp->cplayer, bestTargetTag);
    bestObj->v_f20_setHealth0();

    tactics->lastSpecialUseTick = tick;
    if (actType >= 117u && actType <= 128u) {
        tactics->lastSpecialTypeTick[actType - 117u] = tick;
    }
    if (actType == 127u && bestTargetTag != 0) {
        tactics->lastKillSpecialTargetTag = bestTargetTag;
        tactics->lastKillSpecialTargetTick = tick;
    }
    ++tactics->specialActivatedCount;
    invalidateTickCaches(cp);

    if (actType == 118u) {
        // RevealMap legitimately reveals the entire map for the activating Keeper!
        tactics->revealMapSpecialActive = true;
        tactics->fairVisibilityUpdated = false;
        invalidateFairVisibilityCache(*tactics);
        updateFairVisibilityAndMemory(cp);
    }

    aiLog("[smart_ai] magic-special: player=%d tick=%u ACTIVATED %s(id=%u,tag=%u) target=%u reason=%s "
          "(army=%d fight=%d avgHp=%d%% gold=%d mana=%d%% total=%d)",
          (int) myTag, tick, magicSpecialName(actType), (unsigned) actType, (unsigned) actTag,
          (unsigned) bestTargetTag, bestReason,
          stats.combatCount, fightingCount, combatNow ? avgFightHp : stats.avgHpPercent,
          money, manaPct, tactics->specialActivatedCount);

    return (char) (tendancySpeedLeft - 1);
}

// ============================================================================
// v15.6 Lifehack #2: Tactical StoneBridge Lava-Drop & Split-Army Cutoff!
// ============================================================================

char patch::smart_ai::tickSmartBridgeTrap(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    // Strictly O(1) fast-exit on maps/states where AI owns zero StoneBridges!
    RoomInventory inv;
    collectRoomInventory(cp, inv);
    if (inv.stoneBridges <= 0) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (tactics->lastBridgeTrapSellTick != 0u && tick >= tactics->lastBridgeTrapSellTick
        && (tick - tactics->lastBridgeTrapSellTick) < 180u) {
        return tendancySpeedLeft;
    }

    uint16_t myTag = cp->cplayer->f0_tagId;
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;

    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    if (mapW <= 6 || mapH <= 6) return tendancySpeedLeft;

    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    // Collect all visible living conscious enemy combat creatures once (O(E)).
    struct VisEnemyPt {
        int x = 0;
        int y = 0;
        int level = 1;
        int power = 0;
        bool onOwnFloor = false;
    };
    std::vector<VisEnemyPt> enemies;
    enemies.reserve(32);
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        pTag = other->nextIdx;
        if (other == cp->cplayer || !cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
        for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
            if (!ec->creatureData || ec->f3C_health <= 0 || isWorker(ec)) continue;
            if (ec->cstate.currentStateId == 0xD8 || ec->cstate.currentStateId == 0x4C) continue;
            if ((ec->stateFlags & 0x00200001u) != 0 || ec->turncoatTimer != 0) continue;
            int ex = (int) (ec->f16_pos.x >> 12);
            int ey = (int) (ec->f16_pos.y >> 12);
            if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) continue;
            dk2::MyMapElement *eme = cp->world->v_getMapElem(ex, ey);
            bool onOwn = (eme && (eme->_playerIdFFF & 0x0FFFu) == myTag);
            enemies.push_back({ex, ey, (int) ec->level, std::max(50, defenceFor(ec)), onOwn});
        }
    }
    if (enemies.empty()) return tendancySpeedLeft;

    // Collect all own living creatures + imps for ABSOLUTE zero-friendly-fire safety check!
    struct OwnUnitPt {
        int x = 0;
        int y = 0;
        int power = 0;
        bool combat = false;
    };
    std::vector<OwnUnitPt> ownUnits;
    ownUnits.reserve(48);
    forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
        if (!c->creatureData || c->f3C_health <= 0) return true;
        int ox = (int) (c->f16_pos.x >> 12);
        int oy = (int) (c->f16_pos.y >> 12);
        bool isCbt = isLivingCombatCreature(c);
        ownUnits.push_back({ox, oy, isCbt ? std::max(50, defenceFor(c)) : 0, isCbt});
        return true;
    });

    uint16_t rTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(rTag); ++guard) {
        dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[rTag];
        if (!room) break;
        uint16_t nextR = room->playerRoomListNodeY;

        if (!room->destroyed && !room->beingDeleted && room->playerId == myTag
            && room->typeId == CRoom_typeId__StoneBridge) {
            std::vector<dk2::Pos2ub> slabs;
            dk2::Pos2ub loc = room->firstSlab;
            for (int steps = 0; steps < 128 && (loc.x || loc.y); ++steps) {
                if (!cp->world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                dk2::MyMapElement *me = cp->world->v_getMapElem((int) loc.x, (int) loc.y);
                if (!me) break;
                dk2::Pos2ub nextLoc = me->nextSlab;
                if ((me->_roomIdFFF & 0x0FFFu) == room->f0_tagId) {
                    slabs.push_back(loc);
                }
                if (nextLoc.x == loc.x && nextLoc.y == loc.y) break;
                loc = nextLoc;
            }

            if (!slabs.empty()) {
                // Verify this StoneBridge actually spans Lava (adjacent non-bridge tiles have kTerrainLava).
                int adjLavaCount = 0;
                for (const dk2::Pos2ub &s : slabs) {
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            if (dx == 0 && dy == 0) continue;
                            int nx = (int) s.x + dx, ny = (int) s.y + dy;
                            if (nx < 1 || ny < 1 || nx >= mapW - 1 || ny >= mapH - 1) continue;
                            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                            if (nme && (nme->_roomIdFFF & 0x0FFFu) == 0 && nme->arr6DA4A8_idx == kTerrainLava) {
                                ++adjLavaCount;
                            }
                        }
                    }
                }
                if (adjLavaCount >= 2) {
                    // v16.0 Phase 3: ABSOLUTE SAFETY on bridge slabs themselves (0 own units on any slab
                    // of this StoneBridge), without blocking lava-drop when shore defenders hold solid land!
                    bool ownOnBridge = false;
                    for (const OwnUnitPt &ou : ownUnits) {
                        for (const dk2::Pos2ub &s : slabs) {
                            // v26.0 Wave 4H-A (#72): Strict <= 1 tile safety margin so we NEVER drop own
                            // combat creatures or Imps stepping onto a Lava bridge when selling it!
                            if (std::abs(ou.x - (int) s.x) <= 1 && std::abs(ou.y - (int) s.y) <= 1) {
                                ownOnBridge = true;
                                break;
                            }
                        }
                        if (ownOnBridge) break;
                    }
                    if (!ownOnBridge) {
                        // Mode A: Lava-Drop — count enemies standing DIRECTLY on this bridge's slabs!
                        int onBridgeCnt = 0;
                        int onBridgeMaxLv = 0;
                        int onBridgePwr = 0;
                        std::vector<dk2::Pos2ub> sellSlabs;
                        for (const dk2::Pos2ub &s : slabs) {
                            bool hasEnemyHere = false;
                            for (const VisEnemyPt &e : enemies) {
                                if (e.x == (int) s.x && e.y == (int) s.y) {
                                    ++onBridgeCnt;
                                    onBridgeMaxLv = std::max(onBridgeMaxLv, e.level);
                                    onBridgePwr += e.power;
                                    hasEnemyHere = true;
                                }
                            }
                            if (hasEnemyHere) {
                                sellSlabs.push_back(s);
                            }
                        }

                        const char *trapMode = nullptr;
                        int ourSideCnt = 0, ourSidePwr = 0, farSideCnt = 0, ownDefCnt = 0, ownDefPwr = 0;
                        if (onBridgeCnt >= 2 || (onBridgeCnt >= 1 && onBridgeMaxLv >= 4)) {
                            trapMode = "bridge-lava-drop";
                            // v27.0 Wave 1: Cap raised 4 -> 6 slabs so BOTH parallel lanes of a 2-tile assault
                            // bridge drop together instead of leaving the 2nd lane intact!
                            for (const dk2::Pos2ub &s : slabs) {
                                if (sellSlabs.size() >= 6u) break;
                                bool already = false;
                                bool adjToSold = false;
                                for (const dk2::Pos2ub &ss : sellSlabs) {
                                    if (ss.x == s.x && ss.y == s.y) { already = true; break; }
                                    if (std::abs((int) ss.x - (int) s.x) + std::abs((int) ss.y - (int) s.y) == 1) {
                                        adjToSold = true;
                                    }
                                }
                                if (!already && adjToSold) sellSlabs.push_back(s);
                            }
                        } else if (slabs.size() >= 2u) {
                            // Mode B: Split-Army Cutoff — small enemy vanguard crossed onto our side while
                            // their main force is still on the far side, and our local army crushes the vanguard >= 2.0x!
                            int bcx = (int) room->centrePos.x;
                            int bcy = (int) room->centrePos.y;
                            int bridgeHeartDistSq = (bcx - (int) heart->x) * (bcx - (int) heart->x)
                                                    + (bcy - (int) heart->y) * (bcy - (int) heart->y);
                            for (const VisEnemyPt &e : enemies) {
                                int dBridge = std::max(std::abs(e.x - bcx), std::abs(e.y - bcy));
                                if (dBridge > 14) continue;
                                int eHeartDistSq = (e.x - (int) heart->x) * (e.x - (int) heart->x)
                                                   + (e.y - (int) heart->y) * (e.y - (int) heart->y);
                                if (e.onOwnFloor || eHeartDistSq + 16 < bridgeHeartDistSq) {
                                    ++ourSideCnt;
                                    ourSidePwr += e.power;
                                } else {
                                    ++farSideCnt;
                                }
                            }
                            // v26.0 Wave 4H-B (#3 / #72): Require a real vanguard (ourSidePwr >= 250 || ourSideCnt >= 2)
                            // so we NEVER saw our own StoneBridge in half for a lone Lv1 Goblin (pwr=50)!
                            if (ourSideCnt >= 1 && ourSideCnt <= 5 && farSideCnt >= 2
                                && (ourSidePwr >= 250 || ourSideCnt >= 2)) {
                                for (const OwnUnitPt &ou : ownUnits) {
                                    if (!ou.combat) continue;
                                    int dBridge = std::max(std::abs(ou.x - bcx), std::abs(ou.y - bcy));
                                    if (dBridge <= 18) {
                                        ++ownDefCnt;
                                        ownDefPwr += ou.power;
                                    }
                                }
                                if (ownDefCnt >= ourSideCnt + 2 && ownDefPwr >= std::max(400, ourSidePwr * 2)) {
                                    trapMode = "bridge-army-cutoff";
                                    // Audit Fix (4.6): Sell up to 6 adjacent middle slabs so BOTH lanes of a 2-wide bridge are severed!
                                    size_t mid = slabs.size() / 2;
                                    sellSlabs.push_back(slabs[mid]);
                                    for (const dk2::Pos2ub &s : slabs) {
                                        if (sellSlabs.size() >= 6u) break;
                                        bool already = false;
                                        bool adjToSold = false;
                                        for (const dk2::Pos2ub &ss : sellSlabs) {
                                            if (ss.x == s.x && ss.y == s.y) { already = true; break; }
                                            if (std::abs((int) ss.x - (int) s.x) + std::abs((int) ss.y - (int) s.y) == 1) {
                                                adjToSold = true;
                                            }
                                        }
                                        if (!already && adjToSold) sellSlabs.push_back(s);
                                    }
                                }
                            }
                        }

                        if (trapMode && !sellSlabs.empty()) {
                            int sold = 0;
                            for (const dk2::Pos2ub &s : sellSlabs) {
                                int sx = (int) s.x, sy = (int) s.y;
                                if (!cp->world->fun_5092B0(sx, sy, (int16_t) myTag)) continue;
                                cp->world->rooms.sub_4F0840(sx, sy, sx, sy);
                                int ok = cp->cplayer->destroyRoom(sx, sy, 1);
                                cp->world->rooms.sub_4F09B0((uint32_t) sx, (uint32_t) sy, (uint32_t) sx, (uint32_t) sy);
                                if (ok) ++sold;
                            }
                            if (sold > 0) {
                                tactics->lastBridgeTrapSellTick = tick;
                                ++tactics->bridgeTrapCount;
                                invalidateTickCaches(cp);
                                aiLog("[smart_ai] bridge-trap: player=%d tick=%u mode=%s bridgeTag=%u sold=%d/%d "
                                      "onBridge=%d(maxLv=%d,pwr=%d) ourSide=%d(pwr=%d) farSide=%d ownDef=%d(pwr=%d) (total=%d)",
                                      (int) myTag, tick, trapMode, (unsigned) room->f0_tagId,
                                      sold, (int) slabs.size(), onBridgeCnt, onBridgeMaxLv, onBridgePwr,
                                      ourSideCnt, ourSidePwr, farSideCnt, ownDefCnt, ownDefPwr,
                                      tactics->bridgeTrapCount);
                                return (char) (tendancySpeedLeft - 1);
                            }
                        }
                    }
                }
            }
        }
        if (nextR == rTag) break;
        rTag = nextR;
    }

    return tendancySpeedLeft;
}

