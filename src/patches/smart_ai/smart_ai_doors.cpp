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
    int rt = (cp->currentRoomToBuild == 0xE5u) ? 0 : (int) (cp->currentRoomToBuild & 0x7Fu);
    if ((rt == 0 || rt >= 32) && (cp->flags & MCPF_NextRoomToBuildSet) != 0) {
        rt = (int) (cp->nextRoomToBuild & 0x7Fu);
    }
    if (rt > 0 && rt < 32 && (prevTask == 1 || prevTask == 2 || prevTask == 3 || prevTask == 7)) {
        // v29.0 A5-3 (#4): Prevent double failCount increment on the next selectSmartNextRoom call!
        tactics->lastSelectedRoomType = 0u;
        tactics->lastSelectedRoomCount = 0u;
        bool isCriticalRoom = (rt == kRoomLair || rt == kRoomHatchery
                               || rt == kRoomLibrary || rt == kRoomCombatPit);
        // v15.0 + v17.3: For critical core rooms, try Direct 3x3 Room Placer on the VERY FIRST timeout
        // (and carve a 3x3 pocket if no open 3x3 floor exists!) instead of banning Library for 2,250 ticks!
        if ((prevTask == 1 || prevTask == 2 || prevTask == 3)
            && (isCriticalRoom || tactics->roomBuildFailCount[rt] >= 1u)) {
            if (tryBuildPlannedRoomDirectly(cp, *tactics, rt, tick)) {
                tactics->roomBuildFailCount[rt] = 0;
                tactics->roomBuildCooldownUntil[rt] = 0;
                cp->currentRoomToBuild = 0xE5u;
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
    int plGuardD1 = 0;
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && !possessedAssassin && plGuardD1 < 32; ++plGuardD1) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        uint16_t nextP = other->nextIdx;
        pTag = (nextP == pTag) ? 0u : nextP;
        if (other == cp->cplayer || other->status != 0) continue;
        if (!isHostileKeeperId(cp, other->f0_tagId)) continue;
        if (other->creaturePossessed > 0u && other->creaturePossessed < 4096u
            && dk2::sceneObjectsPresent[other->creaturePossessed]) {
            dk2::CCreature *pc = (dk2::CCreature *) dk2::sceneObjects[other->creaturePossessed];
            if (pc && pc->f3C_health > 0 && (pc->stateFlags & 0x00200001u) == 0u
                && !isUnconsciousBody(pc) && !isEnemyHiddenOrCaptive(pc)) {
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
    // v28.0 Phase F1 (#9): Never burst-drop our army onto a lava/water shore when the threat has NO walkable
    // path to any of our own tiles within r<=8 (uses 4-slot cached LocalWalkDist -> O(1) same-tick hit!),
    // unless enemy ranged units are actively shooting across narrow lava or building a bridge!
    if (!heartUnderAttack) {
        const uint8_t *bWalk = computeLocalWalkDist(cp, *tactics, (int) threatX, (int) threatY, 12);
        bool hasWalkableOwnTile = false;
        int mapWb = cp->world->v_getCMapWidth_508FA0();
        int mapHb = cp->world->v_getCMapHeight_508FB0();
        uint16_t myTagB = cp->cplayer->f0_tagId;
        for (int dy = -8; dy <= 8 && !hasWalkableOwnTile; ++dy) {
            for (int dx = -8; dx <= 8; ++dx) {
                int ux = (int) threatX + dx, uy = (int) threatY + dy;
                if (ux < 1 || uy < 1 || ux >= mapWb - 1 || uy >= mapHb - 1) continue;
                if (sampleLocalWalkDist(bWalk, (int) threatX, (int) threatY, ux, uy) > 12u) continue;
                dk2::MyMapElement *me = cp->world->v_getMapElem(ux, uy);
                if (me && (me->_playerIdFFF & 0x0FFFu) == myTagB && !me->sub_454110()) {
                    hasWalkableOwnTile = true;
                    break;
                }
            }
        }
        if (!hasWalkableOwnTile) {
            bool narrowRangedThreat = (countFairEnemyRangedNearTile(cp, visGrid, visW, visH, (int) threatX, (int) threatY, 4) > 0
                                       && isNearOwnTerritory(cp->world, myTagB, (int) threatX, (int) threatY, 5));
            bool enemyBridgeBuilding = false;
            for (int by = -3; by <= 3 && !enemyBridgeBuilding; ++by) {
                for (int bx = -3; bx <= 3; ++bx) {
                    int ux = (int) threatX + bx, uy = (int) threatY + by;
                    if (ux < 1 || uy < 1 || ux >= mapWb - 1 || uy >= mapHb - 1) continue;
                    if (!isGridCellVisible(visGrid, visW, visH, ux, uy)) continue;
                    dk2::MyMapElement *bme = cp->world->v_getMapElem(ux, uy);
                    uint16_t brTag = bme ? (uint16_t) (bme->_roomIdFFF & 0x0FFFu) : 0u;
                    if (brTag != 0u && isValidRoomTag(brTag)) {
                        const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[brTag];
                        if (br && !br->destroyed && br->playerId != myTagB
                            && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                            enemyBridgeBuilding = true;
                            break;
                        }
                    }
                }
            }
            if (!narrowRangedThreat && !enemyBridgeBuilding) {
                return 0;
            }
        }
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
    if ((cp->flags2 & MCPF2_NeverAttack) != 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    // v23.1 + v29.0 Stage 2 (#37): Execute delayed wall-breach dig 3 ticks AFTER Tremor; clear stale entries!
    if (tactics->pendingBreachDigX >= 0 && tactics->pendingBreachDigTick > 0u) {
        if (tick < tactics->pendingBreachDigTick && (tactics->pendingBreachDigTick - tick) > 120u) {
            tactics->pendingBreachDigX = -1;
            tactics->pendingBreachDigY = -1;
            tactics->pendingBreachDigTick = 0u;
        } else if (tick >= tactics->pendingBreachDigTick) {
            int px = (int) tactics->pendingBreachDigX;
            int py = (int) tactics->pendingBreachDigY;
            bool expired = (tick - tactics->pendingBreachDigTick) > 120u;
            tactics->pendingBreachDigX = -1;
            tactics->pendingBreachDigY = -1;
            tactics->pendingBreachDigTick = 0u;
            if (!expired) {
                int sx = -1, sy = -1, fdSq = INT32_MAX;
                int dug = dispatchDigCorridorToward(cp, px, py, 6, sx, sy, fdSq);
                if (dug > 0) {
                    aiLog("[smart_ai] tremor-wall-breach-dig: player=%d tick=%u tagged %d softened tile(s) at (%d,%d) -> (%d,%d)",
                          (int) cp->cplayer->f0_tagId, tick, dug, sx, sy, px, py);
                }
            }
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

    // v29.0 A6-13: Anti-Sandwich Turtle — hold offensive closer while >=2 hostile Keepers raid our Heart!
    if (countLivingHostileKeepers(cp) >= 2) {
        int activeAtk = 0;
        for (int ai = 0; ai < 16; ++ai) {
            uint32_t rt = tactics->recentAttackerTick[ai];
            if (rt > 0u && tick >= rt && (tick - rt) <= 600u) ++activeAtk;
        }
        if (activeAtk >= 2) return tendancySpeedLeft;
    }
    // v29.0 A6-14 (W3): Capture-Snowball Timing Pivot (hard 480t max pause, 1800t CD, functional TortureRoom!)
    if (!tactics->situation.heartInDanger && closerInv.torture.functionalRooms > 0 && closerInv.torture.used >= 2) {
        if (tactics->captureSnowballPauseUntilTick > tick) {
            return tendancySpeedLeft;
        }
        if (tick >= tactics->captureSnowballCooldownUntilTick) {
            tactics->captureSnowballPauseUntilTick = tick + 480u;
            tactics->captureSnowballCooldownUntilTick = tick + 1800u;
            return tendancySpeedLeft;
        }
    }

    // Select best honestly discovered enemy base/room/contact from fair EnemyContactMemory
    // v27.0 Wave 1 + v29.0 A6-13 (Vulture): NEVER reward observedPower == 0; reward fresh weakened neighbors!
    int bestTargetX = -1, bestTargetY = -1;
    int bestTargetScore = INT32_MIN;
    int bestObsPwr = 0;
    bool bestTargetIsHeart = false;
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
        if (seenEnemyCnt >= 2 && mem.observedPower > 0 && age <= 900u) {
            sc += std::clamp(220 - mem.observedPower / 12, 0, 220);
            if (mem.peakObservedPower >= 1000 && mem.observedPower * 100 <= mem.peakObservedPower * 65) {
                sc += 260;  // Vulture third-party punish!
            }
        }
        if (sc > bestTargetScore) {
            bestTargetScore = sc;
            bestTargetX = tx;
            bestTargetY = ty;
            bestObsPwr = mem.observedPower;
            bestTargetIsHeart = mem.hasDiscoveredHeart;
        }
    }
    // v29.0 A6-12: Deadlock Breaker in tickSmartOffensiveCloser — if stalled >= 3000t with army >= 12,
    // explicitly compute WeightedNavGrid attack route so bridge/breach builders get their order!
    if (bestTargetX > 2 && bestTargetY > 2 && living >= 12 && !isPeaceTruceActive(tick)
        && tactics->lastKillProgressTick > 0u && tick >= tactics->lastKillProgressTick
        && (tick - tactics->lastKillProgressTick) >= 3000u) {
        tactics->stalemateBreakActive = true;
        (void) computeAttackRouteOrder(cp, *tactics, bestTargetX, bestTargetY, tick);
    }
    // v28.0 Phase C (C1) + Phase D (D5) + Phase F3: Conscious Briefing Flank Route Digger!
    // NEVER dig pointless flank tunnels while under siege / recovering / heavily fighting, or when already winning
    // directly on the enemy base (ownPwr >= 1.6x obsPwr -> push straight to Heart!).
    if (fairStaticMapBriefing() && !tactics->briefingFlankRoutes.empty()
        && tick >= 3600u && !tactics->situation.heartInDanger
        && tactics->activeOpPlan != PlayerTactics::OpPlan::EmergencyDefense
        && tactics->activeOpPlan != PlayerTactics::OpPlan::RegroupRecover
        && tactics->macroPhase != PlayerTactics::MacroPhase::UnderSiege
        && tactics->situation.fightingCount < 3
        && living >= 11 && avgHp >= 75
        && cp->cplayer->GetNumberOfCreaturesOfType(1u) >= 5
        && cp->cplayer->taskStack && cp->cplayer->taskStack->numberInTaskList[1] < 14
        && (tactics->lastBriefingFlankDigTick == 0u || tick < tactics->lastBriefingFlankDigTick
            || (tick - tactics->lastBriefingFlankDigTick) >= 240u)) {
        bool hasBlockedNow = false;
        for (int bi = 0; bi < 8; ++bi) {
            if (tactics->ctaBlockedTargets[bi].used && tactics->ctaBlockedTargets[bi].expireTick > tick) {
                hasBlockedNow = true;
                break;
            }
        }
        // v28.0 Phase F4: Only dig briefing flank tunnels when the front is ACTUALLY blocked/stalled
        // (NEVER waste Imps carving long edge tunnels along Solid Rock while already fighting directly or
        // when the enemy Heart is already discovered and open to finish!).
        bool frontStalled = (tactics->stalemateBreakActive || hasBlockedNow);
        if (frontStalled && !bestTargetIsHeart) {
            uint8_t rIdx = (uint8_t) (tactics->activeBriefingFlankIdx % (uint8_t) tactics->briefingFlankRoutes.size());
            auto &route = tactics->briefingFlankRoutes[rIdx];
            int mapW = (int) cp->world->cmap.width;
            int mapH = (int) cp->world->cmap.height;
            uint16_t myTag = cp->cplayer->f0_tagId;
            // Don't stack new long blue dig strips while >= 2 tiles on this route are STILL waiting to be dug!
            int existingRouteDigs = 0;
            for (size_t rk = route.progressIdx; rk < route.tiles.size() && rk < route.progressIdx + 12u; ++rk) {
                if (hasTileDigTask(cp->cplayer, (int) route.tiles[rk].first, (int) route.tiles[rk].second)) {
                    ++existingRouteDigs;
                }
            }
            if (existingRouteDigs >= 2) {
                tactics->lastBriefingFlankDigTick = tick;
                tactics->lastFlankDigTick = tick;
            } else {
            int fVisW = 0, fVisH = 0;
            const std::vector<uint8_t> &fVisGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, fVisW, fVisH);
            auto isRouteTileDiggable = [&](int tx, int ty) -> bool {
                if (tx < 1 || ty < 1 || tx >= mapW - 1 || ty >= mapH - 1) return false;
                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                if (!me) return false;
                uint8_t idx = (uint8_t) me->arr6DA4A8_idx;
                if (idx == kTerrainGems || idx == kTerrainImpenetrableRock || idx == 30u) return false;
                dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(idx);
                if (!td || (td->_flags & 0x08) == 0) return false;
                uint16_t owner = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                if (owner == myTag) return (idx == kTerrainReinforcedWall);
                if (owner != 0 && owner != dk2::g_neutralPlayerId) return false;
                return true;
            };
            size_t maxIdx = (route.tiles.size() > 6u) ? (route.tiles.size() - 5u) : route.tiles.size();
            // v28.0 Phase D (D5): STOP advancing progressIdx at unexplored fog tiles — NEVER peek past enemy fog!
            while (route.progressIdx < maxIdx) {
                int rx = (int) route.tiles[route.progressIdx].first;
                int ry = (int) route.tiles[route.progressIdx].second;
                if (!isTileExplored(*tactics, rx, ry) && !isGridCellVisible(fVisGrid, fVisW, fVisH, rx, ry)) {
                    break;
                }
                if (!isRouteTileDiggable(rx, ry)) ++route.progressIdx;
                else break;
            }
            if (route.progressIdx < maxIdx) {
                int ex = (int) route.tiles[route.progressIdx].first;
                int ey = (int) route.tiles[route.progressIdx].second;
                bool entryAdjOpen = false;
                static const int kDx[4] = {1, -1, 0, 0};
                static const int kDy[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    int ax = ex + kDx[d], ay = ey + kDy[d];
                    if (ax > 0 && ay > 0 && ax < mapW - 1 && ay < mapH - 1
                        && (isTileExplored(*tactics, ax, ay) || isGridCellVisible(fVisGrid, fVisW, fVisH, ax, ay))) {
                        dk2::MyMapElement *ame = cp->world->v_getMapElem(ax, ay);
                        if (ame && (ame->_playerIdFFF & 0x0FFFu) == myTag
                            && isTerrainWalkableFloor(cp->world->v_f70_508DD0_getTerrainDataObj(ame->arr6DA4A8_idx))) {
                            entryAdjOpen = true;
                            break;
                        }
                    }
                }
                int tagged = 0;
                int lastTx = ex, lastTy = ey;
                if (!entryAdjOpen) {
                    int sx = -1, sy = -1, fdSq = INT32_MAX;
                    tagged = dispatchDigCorridorToward(cp, ex, ey, 6, sx, sy, fdSq, nullptr, true);
                } else {
                    int prevTx = ex, prevTy = ey;
                    for (size_t k = route.progressIdx; k < maxIdx && tagged < 3; ++k) {
                        int tx = (int) route.tiles[k].first;
                        int ty = (int) route.tiles[k].second;
                        if (k > route.progressIdx && (std::abs(tx - prevTx) + std::abs(ty - prevTy)) > 1) {
                            break;  // Never tag a disconnected floating strip in solid earth!
                        }
                        if (!isRouteTileDiggable(tx, ty)) {
                            break;
                        }
                        prevTx = tx; prevTy = ty;
                        if (hasTileDigTask(cp->cplayer, tx, ty)) {
                            lastTx = tx; lastTy = ty;
                            continue;
                        }
                        dk2::GameAction act{};
                        act.data1 = ((uint32_t) (uint16_t) ty << 16) | (uint16_t) tx;
                        act.data2 = act.data1;
                        act.actionKind = 40;
                        act.playerTagId = myTag;
                        if (cp->world->callActionHandler(&act) != 0) {
                            ++tagged;
                            lastTx = tx; lastTy = ty;
                        }
                    }
                }
                tactics->lastBriefingFlankDigTick = tick;
                tactics->lastFlankDigTick = tick;
                if (tagged > 0) {
                    route.blockedStrikes = 0u;
                    ++tactics->briefingFlankDigCount;
                    aiLog("[smart_ai] briefing-flank-dig: player=%d tick=%u route=%d/%d progress=%u/%u tagged=%d (%d,%d)->(%d,%d) targetP=%d",
                          (int) myTag, tick, (int) rIdx + 1, (int) tactics->briefingFlankRoutes.size(),
                          (unsigned) route.progressIdx, (unsigned) maxIdx, tagged,
                          ex, ey, lastTx, lastTy, (int) route.targetPlayerTag);
                    return (char) (tendancySpeedLeft - 1);
                } else if (++route.blockedStrikes >= 2u && tactics->briefingFlankRoutes.size() > 1u) {
                    route.blockedStrikes = 0u;
                    tactics->activeBriefingFlankIdx = (uint8_t) ((rIdx + 1u) % (uint8_t) tactics->briefingFlankRoutes.size());
                }
            }
            }
        }
    }

    if (bestTargetX < 0 || bestTargetY < 0) return tendancySpeedLeft;

    // ------------------------------------------------------------------------
    // v22.2 + v27.0 + v28.0 Phase F4: PROACTIVE FIRST-STRIKE, COUNTER-PUSH & INSTANT HEART CLOSE-OUT CTA!
    // ------------------------------------------------------------------------
    bool ctaActiveNow = ((cp->flags & MCPF_CallToArmsInUse) != 0);
    int manaPctNow = (cp->cplayer->maxMana > 0)
                     ? (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana)
                     : 0;
    const PlayerTactics::BeliefBlackboard &bbPre = refreshBeliefBlackboard(cp, *tactics);
    // v28.0 Phase F4: When enemy Heart is ALREADY discovered and we hold clear superiority,
    // NEVER stall behind AttackReadiness or a 360t CTA cooldown — finish the Heart immediately!
    bool heartKillReady = bestTargetIsHeart && living >= 7
                          && (bbPre.ownCombatPower * 10 >= std::max(300, bestObsPwr) * 12
                              || (living >= 10 && bestObsPwr < 1200));
    uint32_t effProCtaCd = heartKillReady ? 150u : 360u;
    int effMinManaPct = heartKillReady ? 12 : 22;
    int effMinAvgHp = heartKillReady ? 62 : 72;
    if (!ctaActiveNow && !tactics->feintActive && !tactics->situation.heartInDanger
        && (heartKillReady || tactics->situation.fightingCount * 3 <= living)
        && cp->cplayer->fun_4BAFA0(kSpellCallToArms) == 3
        && manaPctNow >= effMinManaPct && avgHp >= effMinAvgHp
        && (tactics->lastProactiveCtaTick == 0u || tick < tactics->lastProactiveCtaTick
            || (tick - tactics->lastProactiveCtaTick) >= effProCtaCd)) {
        auto arch = tactics->archetype;
        const PlayerTactics::BeliefBlackboard &bb = bbPre;
        // v29.0 A12-13: Remove SiegeBreaker from minPushArmy=9 (now 11) so it builds Pit+Workshop before pushing!
        int minPushArmy = (arch == PlayerTactics::KeeperArchetype::TempoAggressor
                           || arch == PlayerTactics::KeeperArchetype::BloodWarlord) ? 9
                          : ((arch == PlayerTactics::KeeperArchetype::GoldenTycoon) ? 12 : 11);
        int ownPwr = bb.ownCombatPower;
        int killsTot = std::max(0, (int) cp->cplayer->statictics.enemyCreaturesKilled);
        bool counterPushReady = isPostSkirmishWindowActive(tactics, tick) && living >= 8
                                && ownPwr >= std::max(300, bestObsPwr);
        bool ironBastionSteamroller = (tactics->archetype == PlayerTactics::KeeperArchetype::IronBastion
                                       && bb.avgCombatLevelX10 >= 50 && living >= 16);
        bool multiFrontFinisher = (seenEnemyCnt >= 2 && (living >= 18 || bb.avgCombatLevelX10 >= 42)
                                   && ownPwr * 100 >= std::max(300, bestObsPwr) * 110);
        bool dominancePush = heartKillReady || ironBastionSteamroller || multiFrontFinisher
                             || tactics->stalemateBreakActive
                             || (tactics->activeGambitPhase == PlayerTactics::GambitPhase::Execute && living >= 10)
                             || ((living >= minPushArmy)
                                 && (tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage
                                     || killsTot >= tactics->totalArmyLosses + 8
                                     || ownPwr * 100 >= std::max(300, bestObsPwr) * 120
                                     || (tick >= 4800u && living >= minPushArmy + 3)));
        // v28.0 Phase F2/F4: Apply unified AttackReadiness gate — NEVER blocks heartKillReady, Counter-Push,
        // stalemateBreak, ironBastionSteamroller, or >=1.5x intel overmatch!
        if (dominancePush && !heartKillReady && !counterPushReady && !tactics->stalemateBreakActive
            && !ironBastionSteamroller) {
            int oppConfC = tactics->opponentConfidence;
            AttackReadinessEval arC = evaluateAttackReadiness(cp, *tactics, bestObsPwr, oppConfC, false);
            bool intelOvermatch = (oppConfC >= 55 && bestObsPwr > 0 && ownPwr * 10 >= bestObsPwr * 15);
            if (!intelOvermatch && (!arC.powerSpikeReady || ownPwr * 100 < arC.estEnemyPower * 105)) {
                dominancePush = false;
            }
        }
        // v28.0 Phase F8 (#19): Removed erroneous hardRushRanged override here — tickSmartOffensiveCloser
        // targets enemy Keepers (enemyMemory[]), NOT Good Heroes! hardRushRanged belongs strictly in planFairAttack!
        if (tactics->lanchesterHoldActive && !tactics->stalemateBreakActive && !counterPushReady && !ironBastionSteamroller) {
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
    bool breachHornyBank = isHornyManaBankingActive(cp, tactics, tick);
    if (spellAllowTremor() && cp->cplayer->fun_4BAFA0(kSpellTremor) == 3
        && !breachHornyBank && !tactics->situation.heartInDanger
        && tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage
        && manaPctNow >= 50 && cp->cplayer->mana >= 55000 && living >= 9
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
    // v26.0 Wave 4F (#42) + v29.0 A12-13: Require Pit(>=16) & army>=12 for SiegeBreaker flank digging!
    int minFlankLiving = (tactics->archetype == PlayerTactics::KeeperArchetype::SiegeBreaker)
                         ? 12
                         : ((hasBlockedCta && tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage) ? 7 : 10);
    if (tactics->archetype == PlayerTactics::KeeperArchetype::SiegeBreaker) {
        dk2::CRoom *pitChkSB = nullptr;
        if (!cp->cplayer->findRoomOfType(CRoom_typeId_CombatPit, &pitChkSB)
            || !pitChkSB || pitChkSB->destroyed || pitChkSB->size < 16u) {
            return tendancySpeedLeft;
        }
    }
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
    int tagged = dispatchDigCorridorToward(cp, midX, midY, 6, startX, startY, frontierDistSq, nullptr, true);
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
        // v28.0 Phase D (D5): Honest strict-fog rock-bypass BFS fallback — when the straight flank ray hits
        // impenetrable rock, search explored/visible open tiles (strictly visGrid/exploredGrid!) to find a
        // diggable dirt/gold edge wrapping around the rock toward (bestTargetX, bestTargetY)!
        int sfVisW = 0, sfVisH = 0;
        const std::vector<uint8_t> &sfVis = getFairVisibilityGrid(cp, *tactics, 3, 5, sfVisW, sfVisH);
        uint16_t sfTag = cp->cplayer->f0_tagId;
        int bestEdgeX = -1, bestEdgeY = -1, bestEdgeSc = INT32_MIN;
        for (int y = 2; y < mapH - 2; ++y) {
            for (int x = 2; x < mapW - 2; ++x) {
                if (!isTileExplored(*tactics, x, y) && !isGridCellVisible(sfVis, sfVisW, sfVisH, x, y)) continue;
                if (!isTileDiggableForPlayer(cp->world, sfTag, x, y, mapW, mapH, false, !isPeaceTruceActive(tick))) continue;
                if (hasTileDigTask(cp->cplayer, x, y)) continue;
                // Require adjacency to an explored walkable tile AND rock nearby (true rock-edge bypass)
                bool adjWalk = false, adjRock = false;
                static const int kDx[4] = {1, -1, 0, 0};
                static const int kDy[4] = {0, 0, 1, -1};
                for (int d = 0; d < 4; ++d) {
                    int nx = x + kDx[d], ny = y + kDy[d];
                    if (!isTileExplored(*tactics, nx, ny) && !isGridCellVisible(sfVis, sfVisW, sfVisH, nx, ny)) {
                        continue;  // v28.0 Phase D2 (D2.5): NEVER peek at unexplored rock tiles in strict-fog!
                    }
                    dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                    if (!nme) continue;
                    if (nme->arr6DA4A8_idx == kTerrainImpenetrableRock) adjRock = true;
                    else if (!isSolidOrBlockedTile(cp->world, nx, ny)) adjWalk = true;
                }
                if (!adjWalk) continue;
                int dEn = std::abs(x - bestTargetX) + std::abs(y - bestTargetY);
                int dH = std::abs(x - (int) heart->x) + std::abs(y - (int) heart->y);
                if (dH < 10) continue;
                int sc = 200 - dEn * 4 + (adjRock ? 35 : 0);
                if (sc > bestEdgeSc) { bestEdgeSc = sc; bestEdgeX = x; bestEdgeY = y; }
            }
        }
        if (bestEdgeX > 0 && bestEdgeY > 0) {
            // v30.0 Wave E17-6: Skip side strict-fog-rock-bypass tunnel if an open BFS path <= 16 already reaches
            // the target AND our local frontline ratio is >= 150%!
            int ownNearSf = countOwnCombatNearTile(cp, bestTargetX, bestTargetY, 12);
            int visEnSf = countFairEnemyCombatNearTile(cp, sfVis, sfVisW, sfVisH, bestTargetX, bestTargetY, 12);
            if (ownNearSf >= 3 && ownNearSf * 2 >= std::max(1, visEnSf) * 3) {
                int frontSfX = -1, frontSfY = -1, bestSfD = INT32_MAX;
                for (dk2::CCreature *oc : safeOwnedCreatures(cp->cplayer)) {
                    if (!isLivingCombatCreature(oc) || isUnconsciousBody(oc) || oc->f3C_health <= 0) continue;
                    int ox = (int) (oc->f16_pos.x >> 12), oy = (int) (oc->f16_pos.y >> 12);
                    int d = std::max(std::abs(ox - bestTargetX), std::abs(oy - bestTargetY));
                    if (d < bestSfD) { bestSfD = d; frontSfX = ox; frontSfY = oy; }
                }
                if (frontSfX >= 0) {
                    int bfsSfW = 0, bfsSfH = 0;
                    computeFairLocalWalkBfs(cp, *tactics, sfVis, sfVisW, sfVisH, &frontSfX, &frontSfY, 1, 16, bfsSfW, bfsSfH);
                    if (bfsSfW > 0 && bestTargetX >= 0 && bestTargetY >= 0 && bestTargetX < bfsSfW && bestTargetY < bfsSfH
                        && tactics->navCostScratch[bestTargetY * bfsSfW + bestTargetX] <= 16u) {
                        if (tactics->lastE17FlankSkipLogTick == 0u || tick < tactics->lastE17FlankSkipLogTick
                            || (tick - tactics->lastE17FlankSkipLogTick) >= 360u) {
                            tactics->lastE17FlankSkipLogTick = tick;
                            aiLog("[smart_ai] offensive-closer: skip strict-fog-rock-bypass player=%d tick=%u openBfs=%u own=%d visEn=%d [e17-flank-skip]",
                                  (int) sfTag, tick,
                                  (unsigned) tactics->navCostScratch[bestTargetY * bfsSfW + bestTargetX], ownNearSf, visEnSf);
                        }
                        return tendancySpeedLeft;
                    }
                }
            }
            int sfx = -1, sfy = -1, sfDist = INT32_MAX;
            int sfDug = dispatchDigCorridorToward(cp, bestEdgeX, bestEdgeY, 6, sfx, sfy, sfDist, nullptr, true);
            if (sfDug > 0) {
                // Project commit waypoint +4 tiles past bestEdge toward enemy so it isn't already explored next tick!
                int pdx = bestTargetX - bestEdgeX;
                int pdy = bestTargetY - bestEdgeY;
                double plen = std::max(1.0, std::sqrt((double) (pdx * pdx + pdy * pdy)));
                tactics->flankCommitX = (int16_t) std::clamp(bestEdgeX + (int) std::lround((double) pdx * 4.0 / plen), 3, mapW - 4);
                tactics->flankCommitY = (int16_t) std::clamp(bestEdgeY + (int) std::lround((double) pdy * 4.0 / plen), 3, mapH - 4);
                ++tactics->flankDigCount;
                aiLog("[smart_ai] offensive-closer: player=%d tick=%u flank-dig(strict-fog-rock-bypass) %d tile(s) from (%d,%d) toward (%d,%d) enemy=(%d,%d)",
                      (int) sfTag, tick, sfDug, sfx, sfy, bestEdgeX, bestEdgeY, bestTargetX, bestTargetY);
                return (char) (tendancySpeedLeft - 1);
            }
        }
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
            // v30.0 E3-4 (S5-05): Split outside approach (lock when ownNear<2 to keep kiter OUT)
            // vs inside trap (lock ONLY when ownNear>=2 && !ctaActive to trap kiter IN with defenders!).
            bool possessedOutsideApproach = false;
            bool possessedInsideTrap = false;
            if (!heartDanger && !nearHeart && heart) {
                int doorHDx = dx - (int) heart->x;
                int doorHDy = dy - (int) heart->y;
                int doorHDistSq = doorHDx * doorHDx + doorHDy * doorHDy;
                if (doorHDistSq <= 16 * 16) {
                    int plGuardD2 = 0;
                    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardD2 < 32; ++plGuardD2) {
                        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                        if (!other) break;
                        uint16_t nextP = other->nextIdx;
                        pTag = (nextP == pTag) ? 0u : nextP;
                        if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
                        if (other->creaturePossessed > 0u && other->creaturePossessed < 4096u
                            && dk2::sceneObjectsPresent[other->creaturePossessed]) {
                            dk2::CCreature *pc = (dk2::CCreature *) dk2::sceneObjects[other->creaturePossessed];
                            if (pc && pc->f3C_health > 0 && (pc->stateFlags & 0x00200001u) == 0u
                                && !isUnconsciousBody(pc) && !isEnemyHiddenOrCaptive(pc)) {
                                int px = (int) (pc->f16_pos.x >> 12);
                                int py = (int) (pc->f16_pos.y >> 12);
                                if (isGridCellVisible(visGrid, visW, visH, px, py)
                                    && std::max(std::abs(px - dx), std::abs(py - dy)) <= 8) {
                                    int pHDx = px - (int) heart->x;
                                    int pHDy = py - (int) heart->y;
                                    int pHDistSq = pHDx * pHDx + pHDy * pHDy;
                                    if (pHDistSq > doorHDistSq) {
                                        possessedOutsideApproach = true;
                                        break;
                                    } else if (!isWorker(pc) && pHDistSq < doorHDistSq) {
                                        dk2::MyMapElement *pmeD = cp->world->v_getMapElem(px, py);
                                        if (pmeD && (uint16_t) (pmeD->_playerIdFFF & 0x0FFFu) == cp->cplayer->f0_tagId) {
                                            possessedInsideTrap = true;
                                            break;
                                        }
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
            if (!ctaActive && !heartDanger && !nearHeart && !reaperNearDoor
                && !possessedOutsideApproach && !possessedInsideTrap && heart) {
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
                    int plGuardD3 = 0;
                    for (uint16_t pTagK = cp->world->playerList.allocatedList; pTagK != 0 && plGuardD3 < 32; ++plGuardD3) {
                        dk2::CPlayer *op = (dk2::CPlayer *) getSceneObjectSafe(pTagK);
                        if (!op) break;
                        uint16_t nextP = op->nextIdx;
                        pTagK = (nextP == pTagK) ? 0u : nextP;
                        if (op == cp->cplayer || op->status != 0 || !cp->cplayer->fun_4BF390(op->f0_tagId)) continue;
                        for (dk2::CCreature *ec : safeOwnedCreatures(op)) {
                            if (!isLivingCombatCreature(ec) || isUnconsciousBody(ec)
                                || (ec->stateFlags & 0x00200001u) != 0u || isEnemyHiddenOrCaptive(ec)) continue;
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
                } else if (!doorOnCooldown && possessedOutsideApproach && ownNear < 2) {
                    wantLock = true;
                    reason = "anti-possessed-lock";
                } else if (!doorOnCooldown && possessedInsideTrap && ownNear >= 2 && !ctaActive) {
                    wantLock = true;
                    reason = "anti-possessed-trap-lock";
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
                } else if (possessedOutsideApproach && ownNear < 2) {
                    wantLock = true;  // symmetric hold BEFORE ctaActive — zero 80t flap!
                } else if (possessedInsideTrap && ownNear >= 2 && !ctaActive) {
                    wantLock = true;  // symmetric trap hold BEFORE local-advantage — zero 80t flap!
                } else if (doorOnCooldown) {
                    wantLock = true;  // 80t hysteresis prevents boundary flapping at ownNear 1 <-> 2
                } else if (!areaSafeOnCooldown && enemiesNearUnlock == 0) {
                    // v29.0 Stage 2 (#36): Align Training Room door unlock threshold cleanly to 4,000g (matching
                    // isPrePaydayTrainingFreeze) so door never ping-pongs between 4,000g and 8,000g!
                    bool holdLockedTrainDoor = false;
                    if (patch::smart_ai::isPrePaydayTrainingFreeze(cp) || cp->cplayer->money < 4000) {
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
                } else if ((possessedInsideTrap && ownNear < 2)
                           || ownNear >= enemiesNear + 2
                           || ((reaperNearDoor || possessedOutsideApproach) && ownNear >= 2)) {
                    wantLock = false;
                    reason = (possessedInsideTrap && ownNear < 2) ? "possessed-inside-release" : "local-advantage";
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
                    && !isTileInDigDangerZone(*tactics, bx, by, tick, 4)
                    && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, bx, by, 7) == 0
                    && countFairEnemyRangedNearTile(cp, visGrid, visW, visH, bx, by, 6) == 0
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
        if (isWorker(c) && c->f3C_health > 0 && !isUnconsciousBody(c)
            && isNearTile(c, bestX, bestY, 2)) {
            return tendancySpeedLeft;
        }
    }

    // v28.0 Phase B (B4): Pick healthy non-carrying/non-dragging Imp with Lv 4+ Teleport priority (+10000)
    // and drop directly on (bestX, bestY) (fallback r <= 2), matching unconscious-rescue & prisoner-haul!
    dk2::CCreature *bestImp = nullptr;
    int bestImpScore = INT32_MIN;
    for (dk2::CCreature *ic : safeOwnedCreatures(cp->cplayer)) {
        if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || !ic->_belongsTo((int16_t) myTag)) continue;
        if (cp->cplayer->hasThingInHand(ic->f0_tagId)) continue;
        if (ic->carryingId != 0 || ic->draggingId != 0 || ic->isInBattleFlag != 0) continue;
        if ((ic->stateFlags & 0x00200001u) != 0 || isUnconsciousBody(ic)
            || ic->cstate.currentStateId == 0x4C
            || ic->cstate.currentStateId == 51 || ic->cstate.currentStateId == 52
            || ic->cstate.currentStateId == 193) continue;
        if (isSlapDropProtected(cp, ic, 100)) continue;
        if (creatureHealthPercent(ic) < 75) continue;
        if (hotCount > 0 && isNearAnyHotPoint(ic, hotPoints, hotCount, 3)) continue;
        bool impRecent = false;
        for (const RecentImpMove &rm : tactics->corpseImpCooldowns) {
            if (rm.used && rm.tag == ic->f0_tagId && tick >= rm.tick && (tick - rm.tick) < 120u) {
                impRecent = true; break;
            }
        }
        if (impRecent) continue;
        int dSq = distanceToThreatSq(ic, bestX, bestY);
        int sc = (ic->level >= 4 ? 10000 : 0) + (ic->cstate.sub_478A20() == 5 ? 300 : 0) - std::min(dSq, 4000);
        if (sc > bestImpScore) { bestImpScore = sc; bestImp = ic; }
    }
    uint16_t dropX = 0;
    uint16_t dropY = 0;
    bool haveCorpseDrop = false;
    if (bestImp) {
        if (cp->world->v_testCoordsInBounds_509090((uint32_t) bestX, (uint32_t) bestY)
            && dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) bestImp, (int) bestX, (int) bestY)) {
            dropX = bestX;
            dropY = bestY;
            haveCorpseDrop = true;
        } else if (findValidDropTileAroundPoint(cp->world, myTag, bestImp, bestX, bestY, 2, dropX, dropY)) {
            haveCorpseDrop = true;
        }
    }
    if (bestImp && haveCorpseDrop) {
        bool moved = safeMoveCreatureToTile(cp, bestImp, dropX, dropY, "graveyard-corpse-imp");
        recordTagCooldown(tactics->corpseCooldowns, 12, tactics->corpseCooldownNext,
                          bestBody->f0_tagId, tick, moved);
        recordImpOnRecentArray(tactics->corpseImpCooldowns, 8, bestImp->f0_tagId, tick, moved);
        if (moved) {
            rememberImpMove(*tactics, bestImp->f0_tagId, tick, true, 120);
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
    RoomInventory inv;
    collectRoomInventory(cp, inv);
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;
    uint16_t myTag = cp->cplayer->f0_tagId;

    // v29.0 A7-3: Build FIRST Treasury right beside fairly explored Gems within dHeart <= 15 (before heart-treasury-pocket!)
    if (inv.treasury.rooms == 0 && cp->cplayer->money >= slabCost * 4 + 400) {
        int mapWG = cp->world->v_getCMapWidth_508FA0();
        int mapHG = cp->world->v_getCMapHeight_508FB0();
        int hx = (int) heart->x, hy = (int) heart->y;
        int visWG = 0, visHG = 0;
        const std::vector<uint8_t> &visGG = getFairVisibilityGrid(cp, *tactics, 3, 5, visWG, visHG);
        int nearGemX = -1, nearGemY = -1, bestGemD = 999;
        for (int gy = std::max(2, hy - 15); gy <= std::min(mapHG - 3, hy + 15); ++gy) {
            for (int gx = std::max(2, hx - 15); gx <= std::min(mapWG - 3, hx + 15); ++gx) {
                if (!isTileExplored(*tactics, gx, gy)) continue;
                dk2::MyMapElement *gme = cp->world->v_getMapElem(gx, gy);
                if (!gme || gme->arr6DA4A8_idx != kTerrainGems) continue;
                int dH = std::max(std::abs(gx - hx), std::abs(gy - hy));
                if (dH <= 15 && dH < bestGemD
                    && countFairEnemyCombatNearTile(cp, visGG, visWG, visHG, gx, gy, 8) == 0) {
                    bestGemD = dH;
                    nearGemX = gx;
                    nearGemY = gy;
                }
            }
        }
        if (nearGemX >= 0 && !isTileOrWorkPosInFiringZone(*tactics, nearGemX, nearGemY, tick)) {
            int pAndR = (int) myTag | ((int) CRoom_typeId_Treasury << 16);
            RoomReservation gemResRects[16];
            int gemResCount = buildRoomReservationTable(cp, *tactics, gemResRects);
            auto canGemTrSlab = [&](int tx, int ty) -> bool {
                if (tx < 2 || ty < 2 || tx >= mapWG - 2 || ty >= mapHG - 2) return false;
                if (isTileOrWorkPosInFiringZone(*tactics, tx, ty, tick)) return false;
                if (isTileReservedForRoomFootprint(gemResRects, gemResCount, tx, ty, 0u)) return false;
                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag || (me->_roomIdFFF & 0x0FFFu) != 0) return false;
                if (me->sub_454110()) return false;
                dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                return isTerrainWalkableFloor(td) && cp->world->v_sub_509280(tx, ty, pAndR, CRoom_typeId_Treasury);
            };
            // v29.0 A11-22: Place a clean 2x2 block beside Gems with exits >= 2 & RoomReservation safety!
            int bestGX = -1, bestGY = -1;
            static const int kGT4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
            for (int dy = -2; dy <= 1 && bestGX < 0; ++dy) {
                for (int dx = -2; dx <= 1 && bestGX < 0; ++dx) {
                    int bx = nearGemX + dx, by = nearGemY + dy;
                    if (!canGemTrSlab(bx, by) || !canGemTrSlab(bx + 1, by)
                        || !canGemTrSlab(bx, by + 1) || !canGemTrSlab(bx + 1, by + 1)) continue;
                    int exits = 0;
                    for (int py = by - 1; py <= by + 2; ++py) {
                        for (int px = bx - 1; px <= bx + 2; ++px) {
                            if (px >= bx && px <= bx + 1 && py >= by && py <= by + 1) continue;
                            if ((px < bx || px > bx + 1) && (py < by || py > by + 1)) continue;
                            if (px < 1 || py < 1 || px >= mapWG - 1 || py >= mapHG - 1) continue;
                            dk2::MyMapElement *eme = cp->world->v_getMapElem(px, py);
                            if (eme && isImpWalkableFloorOrBridge(cp->world, eme)) ++exits;
                        }
                    }
                    if (exits >= 2) { bestGX = bx; bestGY = by; }
                }
            }
            int builtGemT = 0;
            if (bestGX >= 0) {
                for (int dy = 0; dy < 2; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        if (cp->cplayer->fun_4C5B40((uint32_t) (bestGX + dx), (uint32_t) (bestGY + dy),
                                                    CRoom_typeId_Treasury, 0, 0)) {
                            ++builtGemT;
                        }
                    }
                }
            }
            if (builtGemT > 0) {
                invalidateTickCaches(cp);
                tactics->lastForwardTreasuryTick = tick;
                aiLog("[smart_ai] forward-treasury: player=%d tick=%u FIRST Treasury (%d slabs 2x2) right beside Gems(%d,%d)",
                      (int) myTag, tick, builtGemT, nearGemX, nearGemY);
                return (char) (tendancySpeedLeft - 1);
            }
        }
    }

    // v28.0 Phase D (D7): Run compact 2x2 Heart Treasury pocket ABOVE tick<1800, Library & Workshop gates!
    // Triggers when 0 Treasuries exist & Heart gold vault is nearly full (vaultFree < 5,000g -> money >= 11,000g),
    // with mandatory exits >= 2 check so it NEVER blocks a corridor!
    int vaultGoldCapNow = inv.treasury.slabs * 3000 + 16000;
    if (inv.treasury.rooms == 0 && (vaultGoldCapNow - cp->cplayer->money) < 5000
        && cp->cplayer->money >= slabCost * 4 + 400) {
        int mapW0 = cp->world->v_getCMapWidth_508FA0();
        int mapH0 = cp->world->v_getCMapHeight_508FB0();
        int hx = (int) heart->x, hy = (int) heart->y;
        RoomReservation hpResRects[16];
        int hpResCount = buildRoomReservationTable(cp, *tactics, hpResRects);
        int bestPX = -1, bestPY = -1, bestPSc = INT32_MIN;
        for (int y = std::max(2, hy - 6); y <= std::min(mapH0 - 4, hy + 5); ++y) {
            for (int x = std::max(2, hx - 6); x <= std::min(mapW0 - 4, hx + 5); ++x) {
                int dH = std::max(std::abs(x - hx), std::abs(y - hy));
                if (dH < 3 || dH > 6) continue;
                if (doesRectOverlapReservation(hpResRects, hpResCount, x, y, 2, 2, 0u, false)) continue;
                bool ok = true;
                for (int dy = 0; dy < 2 && ok; ++dy) {
                    for (int dx = 0; dx < 2; ++dx) {
                        dk2::MyMapElement *me = cp->world->v_getMapElem(x + dx, y + dy);
                        if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag
                            || (me->_roomIdFFF & 0x0FFFu) != 0 || me->sub_454110()
                            || me->arr6DA4A8_idx == kTerrainWater || me->arr6DA4A8_idx == kTerrainLava
                            || me->arr6DA4A8_idx == kTerrainNeutralManaVault) {
                            ok = false; break;
                        }
                        dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                        int pAndR = (int) myTag | ((int) CRoom_typeId_Treasury << 16);
                        if (!isTerrainWalkableFloor(td)
                            || !cp->world->v_sub_509280(x + dx, y + dy, pAndR, CRoom_typeId_Treasury)) {
                            ok = false; break;
                        }
                    }
                }
                if (!ok) continue;
                // Require >= 2 walkable exits around the 2x2 pocket so it never plugs a 1-tile tunnel!
                int exits = 0;
                for (int px = x; px < x + 2; ++px) {
                    if (!isSolidOrBlockedTile(cp->world, px, y - 1)) ++exits;
                    if (!isSolidOrBlockedTile(cp->world, px, y + 2)) ++exits;
                }
                for (int py = y; py < y + 2; ++py) {
                    if (!isSolidOrBlockedTile(cp->world, x - 1, py)) ++exits;
                    if (!isSolidOrBlockedTile(cp->world, x + 2, py)) ++exits;
                }
                if (exits < 2) continue;
                int sc = 100 - dH * 15 + std::min(exits, 4) * 10;
                if (sc > bestPSc) { bestPSc = sc; bestPX = x; bestPY = y; }
            }
        }
        if (bestPX >= 0) {
            int built = 0;
            for (int dy = 0; dy < 2; ++dy) {
                for (int dx = 0; dx < 2; ++dx) {
                    if (cp->cplayer->fun_4C5B40((uint32_t) (bestPX + dx), (uint32_t) (bestPY + dy),
                                                CRoom_typeId_Treasury, 0, 0) != 0) {
                        ++built;
                    }
                }
            }
            if (built > 0) {
                invalidateTickCaches(cp);
                tactics->lastForwardTreasuryTick = tick;
                aiLog("[smart_ai] heart-treasury-pocket: player=%d tick=%u built %d/4 slabs at (%d,%d) gold=%d",
                      (int) myTag, tick, built, bestPX, bestPY, cp->cplayer->money);
                return (char) (tendancySpeedLeft - 1);
            }
        }
    }

    if (tick < 1800u) return tendancySpeedLeft;
    if (cp->cplayer->money < slabCost * 4 + 2000) return tendancySpeedLeft;
    if (!hasLibraryOrUnavailable(cp, inv)) return tendancySpeedLeft;
    if (shouldHoldGoldForLibrary(cp)) return tendancySpeedLeft;
    if (smartWorkshopBudgetGuard() && inv.workshop.rooms == 0
        && cp->cplayer->fun_4BAB20(CRoom_typeId_Workshop) == 3
        && !isRoomBuildDisabled(cp, CRoom_typeId_Workshop)
        && cp->cplayer->money < 12000) {
        return tendancySpeedLeft;
    }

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
            if (goldHintHasRemainingGold(cp->world, (int) r->centrePos.x, (int) r->centrePos.y, 7, tactics)) return;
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
                if (isTileOrWorkPosInFiringZone(*tactics, gx, gy, tick)) continue;
                if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, gx, gy, 7) > 0) continue;
                if (isTileInDigDangerZone(*tactics, gx, gy, tick, 5)) {
                    int gChebH = std::max(std::abs(gx - (int) heart->x), std::abs(gy - (int) heart->y));
                    if (gChebH > 12 || countFairEnemyCombatNearTile(cp, visGrid, visW, visH, gx, gy, 5) > 0) continue;
                }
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
            // v28.0 Phase F11 (#63): Iterate orthogonal neighbors (|dx|+|dy|==1) BEFORE diagonal corners (==2)
            // and require orthogonal adjacency to walkable floor/bridge or already-tagged dig tile!
            static const int kGR4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
            for (int manh = 1; manh <= 2; ++manh) {
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (std::abs(dx) + std::abs(dy) != manh) continue;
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
                                   && (nme->arr6DA4A8_idx == 2 || nme->arr6DA4A8_idx == kTerrainGold)
                                   && !isTileOrWorkPosInFiringZone(*tactics, nx, ny, tick)
                                   && !hasTileDigTask(cp->cplayer, nx, ny)) {
                            bool orthoReach = false;
                            for (int od = 0; od < 4; ++od) {
                                int ox = nx + kGR4[od][0], oy = ny + kGR4[od][1];
                                if (ox < 1 || oy < 1 || ox >= mapW - 1 || oy >= mapH - 1) continue;
                                if (hasTileDigTask(cp->cplayer, ox, oy)) { orthoReach = true; break; }
                                dk2::MyMapElement *ome = cp->world->v_getMapElem(ox, oy);
                                if (ome && isImpWalkableFloorOrBridge(cp->world, ome)) {
                                    uint16_t oOwn = (uint16_t) (ome->_playerIdFFF & 0x0FFFu);
                                    if (oOwn == myTag || oOwn == 0u || oOwn == dk2::g_neutralPlayerId) {
                                        orthoReach = true; break;
                                    }
                                }
                            }
                            if (!orthoReach) continue;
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
        && (tick - tactics->lastPrisonerHaulTick) < 10u) {
        return tendancySpeedLeft;
    }
    // v28.0 Phase F5 + F11 (#62): Protect only the very last Imp (<2), and during heartInDanger allow
    // surgical VIP Lv 5+ prisoner snatches on safe own floor strictly via a free Lv 4+ Teleport Imp!
    bool siegeVipOnly = tactics->situation.heartInDanger;
    int totalHaulImps = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
    if (totalHaulImps < 2) return tendancySpeedLeft;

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

    // v29.0 A6-4: Count ONLY genuinely ready-to-drop Lv4+ Teleport Imps!
    int lv4HaulImps = 0;
    for (dk2::CCreature *icH : safeOwnedCreatures(cp->cplayer)) {
        if (!icH || !isWorker(icH) || icH->f3C_health <= 0 || icH->level < 4) continue;
        if (icH->carryingId != 0 || icH->draggingId != 0 || icH->isInBattleFlag != 0) continue;
        if (cp->cplayer->hasThingInHand(icH->f0_tagId)) continue;
        if ((icH->stateFlags & 0x00200001u) != 0 || isUnconsciousBody(icH)
            || icH->cstate.currentStateId == 51 || icH->cstate.currentStateId == 52
            || icH->cstate.currentStateId == 193) continue;
        if (creatureHealthPercent(icH) < 55) continue;
        if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, icH->f0_tagId, tick, 150u)) continue;
        if (hotCount > 0 && isNearAnyHotPoint(icH, hotPoints, hotCount, 2)) continue;
        if (isImpOnRecentArray(tactics->prisonerImpCooldowns, 16, icH->f0_tagId, tick, 135u)
            || isImpOnRecentArray(tactics->rescueImpCooldowns, 16, icH->f0_tagId, tick, 135u)) continue;
        ++lv4HaulImps;
    }
    if (siegeVipOnly && lv4HaulImps == 0) return tendancySpeedLeft;

    dk2::CCreature *bestPrisoner = nullptr;
    uint16_t bestX = 0, bestY = 0;
    int bestScore = INT32_MIN;
    bool bestNeedsLv4Imp = false;
    bool bestStrictExact = false;

    int plGuardD4 = 0;
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardD4 < 32; ++plGuardD4) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        uint16_t nextP = other->nextIdx;
        pTag = (nextP == pTag) ? 0u : nextP;
        if (other == cp->cplayer || !cp->cplayer->fun_4BF390(other->f0_tagId)) continue;

        for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
            if (!ec->creatureData || isWorker(ec)) continue;
            if ((ec->creatureData->flags & 0x4000) != 0) continue;
            if (!isUnconsciousBody(ec) || ec->f3C_health <= 0) continue;  // 0xD8 || 0xD9 with live timer!
            if (ec->beingDragged != 0) continue;
            // v15.0 Phase 3C: bit 0x00200000 is Unconscious (always 1 on 0xD8); keep 0x00000001 (CreatureDying)!
            if ((ec->stateFlags & 0x00000001u) != 0 || other->hasThingInHand(ec->f0_tagId)) continue;
            uint32_t prisRetryCd = getBodyRetryCooldownTicks(*tactics, ec->f0_tagId, tick);
            if (wasTagOnCooldown(tactics->prisonerHaulCooldowns, 12, ec->f0_tagId, tick, prisRetryCd)) continue;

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
            // v28.0 Phase F5 + F8 (#34): Safe nimble Prisoner Haul — Lv4+ Teleport Imps can snatch from own
            // floor with cover, while Lv1-3 non-teleport Imps require enOnTopRad >= 1 and effT <= alliesCov!
            int bodyTicksP = ec->f3C_health;
            bool tightTimerP = (bodyTicksP < 35);
            if (tightTimerP && (!onOwn || lv4HaulImps == 0)) continue;
            int alliesCov = 0;
            for (dk2::CCreature *ac : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(ac) || isUnconsciousBody(ac)
                    || creatureHealthPercent(ac) < 35) continue;
                if (isNearTile(ac, (uint16_t) ex, (uint16_t) ey, 5)) ++alliesCov;
            }
            bool needsLv4ForThis = tightTimerP;
            bool strictExactForThis = tightTimerP;
            int enR0 = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, ex, ey, 0);
            int enR1 = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, ex, ey, 1);
            if (enR0 > 0) continue;
            int enNear4 = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, ex, ey, onOwn ? 4 : 5);
            if (siegeVipOnly && (ec->level < 5 || !onOwn || enNear4 > 0)) continue;
            int enRanged6 = countFairEnemyRangedNearTile(cp, visGrid, visW, visH, ex, ey, 6);
            if (!onOwn && isTileInDigDangerZone(*tactics, ex, ey, tick, 4)) {
                continue;
            }
            int ecRawPwr = rawPower1v1(ec->typeId, (int) ec->level);
            bool vipBodyP = (ec->level >= 4 || ecRawPwr >= 1500 || isGoodHero);
            if (enNear4 > 0 || enRanged6 >= 2 || enR1 > 0) {
                // v29.0 A12-7: Sync anti-suicide thresholds with tickUnconsciousRescue (kills 308x haul->imp-save!)
                bool superVipP = ((int) ec->level >= 5 || ecRawPwr >= 2500);
                if (enNear4 >= 4 && !(superVipP && enR1 == 0 && lv4HaulImps > 0)) {
                    continue;
                }
                int effT = std::max(enNear4, enRanged6);
                if (!onOwn) {
                    if (enR1 > 0 || alliesCov < effT + 1) continue;
                    if (totalHaulImps <= 5 || enNear4 >= 3 || ((int) ec->level <= 2 && enNear4 >= 1)) {
                        if (lv4HaulImps == 0) continue;
                        needsLv4ForThis = true;
                    }
                } else if (enNear4 >= 4 || totalHaulImps <= 5
                           || enNear4 >= 3
                           || ((int) ec->level <= 2 && enNear4 >= 1)
                           || (enR1 > 1 && alliesCov < 2)
                           || (!vipBodyP && effT > alliesCov)) {
                    if (lv4HaulImps == 0) continue;
                    needsLv4ForThis = true;
                } else {
                    strictExactForThis = true;
                }
            }

            int urgencyTimerBonus = (bodyTicksP <= 120 && vipBodyP) ? 450 : ((240 - std::min(240, bodyTicksP)) * 2);
            int score = (int) ec->level * 120 + std::min(800, ecRawPwr / 6) + urgencyTimerBonus
                        + (creatureDropRole(ec) == DropRole::RangedOrMagic ? 80 : 30)
                        + (isGoodHero ? 180 : 0) + (onOwn ? 90 : 0);
            if (score > bestScore) {
                bestScore = score;
                bestPrisoner = ec;
                bestX = (uint16_t) ex;
                bestY = (uint16_t) ey;
                bestNeedsLv4Imp = needsLv4ForThis;
                bestStrictExact = strictExactForThis;
            }
        }
    }
    if (!bestPrisoner) return tendancySpeedLeft;

    // v15.0 Phase 3 (Safety Contract #1): skip only if an imp is already dragging this exact prisoner.
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (isWorker(c) && c->f3C_health > 0 && !isUnconsciousBody(c)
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
        if ((siegeVipOnly || bestNeedsLv4Imp) && ic->level < 4) continue;
        if (cp->cplayer->hasThingInHand(ic->f0_tagId)) continue;
        if (ic->carryingId != 0 || ic->draggingId != 0 || ic->isInBattleFlag != 0) continue;
        if ((ic->stateFlags & 0x00200001u) != 0 || isUnconsciousBody(ic)
            || ic->cstate.currentStateId == 0x4C
            || (ic->lastDroppedCounter < 35u && wasRecentlyImpMoved(*tactics, ic->f0_tagId, tick, 40))
            || ic->cstate.currentStateId == 51 || ic->cstate.currentStateId == 52
            || ic->cstate.currentStateId == 193) continue;
        // v28.0 Phase F8 (#34) + v29.0 A11-7: Match imp-emergency-save shield (hp>=70 Lv1-3, >=55 Lv4+) & cross-check all Imp CDs!
        int minHaulHp = (ic->level >= 4) ? 55 : 70;
        if (creatureHealthPercent(ic) < minHaulHp) continue;
        if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, ic->f0_tagId, tick, 150u)) continue;
        if (hotCount > 0 && isNearAnyHotPoint(ic, hotPoints, hotCount, 2)) continue;
        if (isImpOnRecentArray(tactics->prisonerImpCooldowns, 16, ic->f0_tagId, tick, 135u)
            || isImpOnRecentArray(tactics->rescueImpCooldowns, 16, ic->f0_tagId, tick, 135u)) continue;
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
        // v29.0 A6-4: Check EXACT target tile (bestX, bestY) explicitly FIRST; under strictExact (combat walking Imp),
        // forbid r=1..8 fallback so Imps never walk into fire!
        if (cp->world->v_testCoordsInBounds_509090((uint32_t) bestX, (uint32_t) bestY)
            && dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) bestImp, (int) bestX, (int) bestY)) {
            dropX = bestX;
            dropY = bestY;
            haveDrop = true;
        } else if (!bestStrictExact) {
            // v29.0 A10-12 + v31.0 IMP-4: Find closest walkable own fallback tile (<= 6 / <= 8 for Lv4+ Imp)
            // and among equal-walkDist cells, prefer 0 visible enemy 4-neighbors (strictly visGrid-only!).
            const uint8_t *wDist = computeLocalWalkDist(cp, *tactics, (int) bestX, (int) bestY, 8);
            int maxFallbackDist = (bestImp->level >= 4) ? 8 : 6;
            uint8_t bestWdP = 255u;
            int bestEnAdjP = 99;
            int bestDistSqP = INT32_MAX;
            constexpr int kP4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (int dy = -maxFallbackDist; dy <= maxFallbackDist; ++dy) {
                int cy = (int) bestY + dy;
                for (int dx = -maxFallbackDist; dx <= maxFallbackDist; ++dx) {
                    int cx = (int) bestX + dx;
                    if (cx < 1 || cy < 1 || !cp->world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) continue;
                    uint8_t wd = sampleLocalWalkDist(wDist, (int) bestX, (int) bestY, cx, cy);
                    if (wd > 8u || wd > bestWdP) continue;
                    if (!dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) bestImp, cx, cy)) continue;
                    // v30.0 Wave E14-5b (100% Fair visGrid-only): On any fallback tile (cx != bestX || cy != bestY),
                    // forbid dropping a prisoner-hauling Imp within r <= 3 of visible enemy combat creatures!
                    if ((cx != (int) bestX || cy != (int) bestY)
                        && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, cx, cy, 3) > 0) {
                        if (tactics->lastE14HaulShieldLogTick == 0u || tick < tactics->lastE14HaulShieldLogTick
                            || (tick - tactics->lastE14HaulShieldLogTick) >= 240u) {
                            tactics->lastE14HaulShieldLogTick = tick;
                            aiLog("[smart_ai] e14-haul-shield: player=%d tick=%u src=prisoner-fallback tile=(%d,%d) blocked-enR3 [e14-haul-shield]",
                                  (int) myTag, tick, cx, cy);
                        }
                        continue;
                    }
                    int enAdj = 0;
                    for (int d = 0; d < 4; ++d) {
                        int nx = cx + kP4[d][0], ny = cy + kP4[d][1];
                        if (!isGridCellVisible(visGrid, visW, visH, nx, ny)) continue;
                        dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                        if (!nme) continue;
                        uint16_t ow = (uint16_t) (nme->_playerIdFFF & 0x0FFFu);
                        if (ow != 0u && ow != myTag && ow != dk2::g_neutralPlayerId && isHostileKeeperId(cp, ow)) {
                            ++enAdj;
                        }
                    }
                    int dSq = dx * dx + dy * dy;
                    if (wd < bestWdP || (wd == bestWdP && (enAdj < bestEnAdjP || (enAdj == bestEnAdjP && dSq < bestDistSqP)))) {
                        bestWdP = wd;
                        bestEnAdjP = enAdj;
                        bestDistSqP = dSq;
                        dropX = (uint16_t) cx;
                        dropY = (uint16_t) cy;
                        haveDrop = true;
                    }
                }
            }
        }
    }
    if (bestImp && haveDrop) {
        bool moved = safeMoveCreatureToTile(cp, bestImp, dropX, dropY, "prisoner-haul-imp");
        recordTagCooldown(tactics->prisonerHaulCooldowns, 12, tactics->prisonerHaulCooldownNext,
                          bestPrisoner->f0_tagId, tick, moved);
        recordBodyRetryAttempt(*tactics, bestPrisoner->f0_tagId, tick);
        recordImpOnRecentArray(tactics->prisonerImpCooldowns, 16, bestImp->f0_tagId, tick, moved);
        // Protect freshly-dropped prisoner-hauling Imp from evacuateImps/imp-emergency-save for 90t!
        recordImpOnRecentArray(tactics->rescueImpCooldowns, 16, bestImp->f0_tagId, tick, moved);
        if (moved) {
            rememberImpMove(*tactics, bestImp->f0_tagId, tick, true, 120);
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
    // v29.0 A16-90: Allow early water WoodenBridge to safe neutral Portals/ManaVaults/Gems/Specials from t>=120;
    // normal expansion/gold/assault bridges still strictly wait for tick >= 900u below!
    if (tick < 120u) return tendancySpeedLeft;
    if (tactics->lastBridgeBuildTick != 0u && tick >= tactics->lastBridgeBuildTick
        && (tick - tactics->lastBridgeBuildTick) < 90u) {
        return tendancySpeedLeft;
    }
    if (tactics->lastBridgeTrapSellTick != 0u && tick >= tactics->lastBridgeTrapSellTick
        && (tick - tactics->lastBridgeTrapSellTick) < 360u) {
        return tendancySpeedLeft;  // v15.6: keep collapsed lava bridge open while enemies burn / vanguard dies!
    }
    // v29.0 Stage 2 (#39): Split bridge budgets — mainBridgeCap (28 / 56 liquidHeavyMap) +
    // islandObjectiveCap (+20 strictly for short span <= 6 bridges to verified fair Island Objectives:
    // Dungeon Special, neutral Portal, ManaVault, Gems, or neutral room!).
    bool liquidHeavyMap = (tactics->passport.computed
                           && (tactics->passport.isIslandMap || tactics->passport.lavaWaterRatioPct >= 15));
    int riftBridgeBonus = (tactics->archetype == PlayerTactics::KeeperArchetype::RiftTactician) ? 12 : 0;
    int mainBridgeCap = (liquidHeavyMap ? 56 : 28) + riftBridgeBonus;
    int islandObjCap = 20;
    // v29.0 A9-1 + A15+-11: Dynamically expand assaultBridgeCap (+16 every 3000t of deadlock, up to 96)
    // including 0-kill island deadlocks (lastKillProgressTick == 0u after tick >= 5400)!
    uint32_t lastProgTickBr = (tactics->lastKillProgressTick > 0u) ? tactics->lastKillProgressTick : 2400u;
    int deadlockExtraSlabs = 0;
    if (tick >= lastProgTickBr && (tick - lastProgTickBr) >= 3000u && cp->cplayer->money >= 3000) {
        deadlockExtraSlabs = std::min(72, (int) ((tick - lastProgTickBr) / 3000u) * 16);
    }
    int assaultBridgeCap = 24 + riftBridgeBonus + deadlockExtraSlabs;
    bool hasActiveLiquidRoute = (tactics->routeOrder.active
                                 && (tactics->routeOrder.obstacleKind == 3u
                                     || (tactics->routeOrder.obstacleKind == 2u && tactics->routeOrder.hasLiquidAhead))
                                 && tick >= tactics->routeOrder.createdTick
                                 && (tick - tactics->routeOrder.createdTick) <= 1200u);
    bool mainBudgetLeft = (tactics->bridgesBuiltSlabs < mainBridgeCap);
    bool islandBudgetLeft = (tactics->islandBridgeBuiltSlabs < islandObjCap);
    bool assaultBudgetLeft = (hasActiveLiquidRoute && tactics->assaultBridgeBuiltSlabs < assaultBridgeCap);
    if (!mainBudgetLeft && !islandBudgetLeft && !assaultBudgetLeft) {
        return tendancySpeedLeft;
    }
    if (tactics->situation.heartInDanger) {
        return tendancySpeedLeft;
    }
    bool inMinorCombatOnly = false;
    if (hasRealCombatImpl(cp)) {
        if (hasActiveLiquidRoute && tactics->situation.fightingCount <= 3 && (mainBudgetLeft || assaultBudgetLeft)) {
            inMinorCombatOnly = true;
        } else {
            return tendancySpeedLeft;
        }
    }

    bool canWood = (cp->cplayer->fun_4BAB20(CRoom_typeId_WoodenBridge) == 3)
                   && !isRoomBuildDisabled(cp, CRoom_typeId_WoodenBridge);
    bool canStone = (cp->cplayer->fun_4BAB20(CRoom_typeId__StoneBridge) == 3)
                    && !isRoomBuildDisabled(cp, CRoom_typeId__StoneBridge);
    bool stoneBridgeAvailableOnMap = (cp->cplayer->fun_4BAB20(CRoom_typeId__StoneBridge) != 0)
                                     && !isRoomBuildDisabled(cp, CRoom_typeId__StoneBridge);
    if (!canWood && !canStone) return tendancySpeedLeft;

    // v29.0 A9-1 + A11-10 + A12-2 + v31.0 Wave N3-2/N3-3:
    //  - Early gold-starved lava island hop (t>=2700, minedWin==0, money<15000, !canStone, Lv4+ Imp, span<=5);
    //  - Sectoral 10x10 shore dock cap (shoreDockCoords[8]) + multi-tile dispatchDigCorridorToward approach!
    bool isIslandMapNow = (tactics->passport.computed && tactics->passport.isIslandMap);
    bool hasFreeLv4ImpForLavaHop = false;
    if (isIslandMapNow && canWood && !canStone) {
        uint16_t myTagImpCheck = cp->cplayer->f0_tagId;
        forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
            if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || !ic->_belongsTo((int16_t) myTagImpCheck)) return true;
            if ((int) ic->level < 4) return true;
            if (cp->cplayer->hasThingInHand(ic->f0_tagId) || isImpCarryingCargo(ic)) return true;
            if ((ic->stateFlags & 0x00200001u) != 0 || ic->isInBattleFlag != 0) return true;
            if (creatureHealthPercent(ic) < 80) return true;
            hasFreeLv4ImpForLavaHop = true;
            return false;
        });
    }
    bool earlyLavaIslandHop = (isIslandMapNow && canWood && !canStone && tick >= 2700u
                               && tactics->goldMinedWindow == 0 && cp->cplayer->money < 15000
                               && hasFreeLv4ImpForLavaHop);
    bool islandLavaDeadlock = (isIslandMapNow && canWood && tick >= 6000u
                               && tick >= lastProgTickBr && (tick - lastProgTickBr) >= 2400u)
                              || earlyLavaIslandHop;
    bool canPierceLava = canStone || (canWood && (!stoneBridgeAvailableOnMap || islandLavaDeadlock));
    auto isShoreSectorOccupied = [&](int sxD, int syD) -> bool {
        for (uint8_t di = 0; di < tactics->shoreDockCount && di < 8u; ++di) {
            if (std::abs((int) tactics->shoreDockCoordsX[di] - sxD) < 10
                && std::abs((int) tactics->shoreDockCoordsY[di] - syD) < 10) {
                return true;
            }
        }
        return false;
    };
    auto recordShoreDock = [&](int sxD, int syD) {
        if (isShoreSectorOccupied(sxD, syD)) return;
        uint8_t slot = (tactics->shoreDockCount < 8u)
                       ? tactics->shoreDockCount++
                       : (uint8_t) (tactics->shorePiercesBuilt % 8u);
        tactics->shoreDockCoordsX[slot] = (uint16_t) sxD;
        tactics->shoreDockCoordsY[slot] = (uint16_t) syD;
    };
    bool canShorePierce = (tick >= 900u) && (tactics->shorePiercesBuilt < 8u)
                          && (tactics->lastShorePierceTick == 0u || tick < tactics->lastShorePierceTick
                              || (tick - tactics->lastShorePierceTick) >= 180u);
    if (hasActiveLiquidRoute && canShorePierce
        && cp->cplayer->taskStack && cp->cplayer->taskStack->numberOfFreeTasks > 16u) {
        int bx = (int) tactics->routeOrder.breachX;
        int by = (int) tactics->routeOrder.breachY;
        int mapWS = cp->world->v_getCMapWidth_508FA0();
        int mapHS = cp->world->v_getCMapHeight_508FB0();
        uint16_t myTagS = cp->cplayer->f0_tagId;
        if (bx >= 2 && by >= 2 && bx < mapWS - 2 && by < mapHS - 2) {
            constexpr int kO4S[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            bool hasOwnFloorAdj = false;
            for (int d = 0; d < 4; ++d) {
                dk2::MyMapElement *nme = cp->world->v_getMapElem(bx + kO4S[d][0], by + kO4S[d][1]);
                if (nme && (nme->_playerIdFFF & 0x0FFFu) == myTagS) {
                    dk2::MyTerrainDataObj *ntd = cp->world->v_f70_508DD0_getTerrainDataObj(nme->arr6DA4A8_idx);
                    if (isTerrainWalkableFloor(ntd)) { hasOwnFloorAdj = true; break; }
                }
            }
            bool wantPiercePhase1 = (tactics->routeOrder.obstacleKind == 2u && tactics->routeOrder.hasLiquidAhead)
                                    ? true
                                    : !hasOwnFloorAdj;
            if (wantPiercePhase1) {
                int pierceX = -1, pierceY = -1;
                auto tryShoreWall = [&](int wx, int wy) -> bool {
                    if (wx < 2 || wy < 2 || wx >= mapWS - 2 || wy >= mapHS - 2) return false;
                    if (isShoreSectorOccupied(wx, wy)) return false;
                    if (!isTileDiggableForPlayer(cp->world, myTagS, wx, wy, mapWS, mapHS, true)) return false;
                    if (hasTileDigTask(cp->cplayer, wx, wy)) return false;
                    if (isProtectedChokeWall(tactics, wx, wy)
                        || isTileInDigDangerZone(*tactics, wx, wy, tick, 6)
                        || isTileOrWorkPosInFiringZone(*tactics, wx, wy, tick)) return false;
                    bool adjLiquidOk = false;
                    bool adjOwnRoom = false;
                    for (int od = 0; od < 4; ++od) {
                        int ox = wx + kO4S[od][0], oy = wy + kO4S[od][1];
                        dk2::MyMapElement *ome = cp->world->v_getMapElem(ox, oy);
                        if (!ome) continue;
                        if ((ome->_roomIdFFF & 0x0FFFu) != 0) { adjOwnRoom = true; break; }
                        if (ome->arr6DA4A8_idx == kTerrainWater) {
                            adjLiquidOk = true;
                        } else if (ome->arr6DA4A8_idx == kTerrainLava && canPierceLava) {
                            if (canStone) {
                                adjLiquidOk = true;
                            } else {
                                // Lava wood-hop: verify span <= 5 (early) / 6 opposite shore OR island fog horizon >= 2!
                                int maxLavaSt = earlyLavaIslandHop ? 5 : 6;
                                for (int st = 1; st <= maxLavaSt; ++st) {
                                    int rx = ox + kO4S[od][0] * st, ry = oy + kO4S[od][1] * st;
                                    if (rx < 2 || ry < 2 || rx >= mapWS - 2 || ry >= mapHS - 2) break;
                                    if (!isTileExplored(*tactics, rx, ry)) {
                                        if (isIslandMapNow && !earlyLavaIslandHop && st >= 2) { adjLiquidOk = true; break; }
                                        break;
                                    }
                                    dk2::MyMapElement *rme = cp->world->v_getMapElem(rx, ry);
                                    if (!rme) break;
                                    if (rme->arr6DA4A8_idx != kTerrainLava && rme->arr6DA4A8_idx != kTerrainWater
                                        && rme->arr6DA4A8_idx != kTerrainImpenetrableRock) {
                                        adjLiquidOk = true; break;
                                    }
                                }
                            }
                        }
                    }
                    if (adjOwnRoom || !adjLiquidOk) return false;
                    pierceX = wx; pierceY = wy;
                    return true;
                };
                if (!tryShoreWall(bx, by)) {
                    for (int d = 0; d < 4; ++d) {
                        if (tryShoreWall(bx + kO4S[d][0], by + kO4S[d][1])) break;
                    }
                }
                // v31.0 Wave N3-2: Multi-tile approach (3..8 tiles behind coastal wall) when routeOrder.hasLiquidAhead!
                if (pierceX < 0 && tactics->routeOrder.hasLiquidAhead && !isShoreSectorOccupied(bx, by)
                    && !isTileInDigDangerZone(*tactics, bx, by, tick, 6)
                    && !isTileOrWorkPosInFiringZone(*tactics, bx, by, tick)) {
                    pierceX = bx;
                    pierceY = by;
                }
                if (pierceX >= 0) {
                    int dsx = -1, dsy = -1, dSq = INT32_MAX;
                    int dug = dispatchDigCorridorToward(cp, pierceX, pierceY, 6, dsx, dsy, dSq,
                                                        nullptr, false, 10, false);
                    if (dug == 0 && isTileDiggableForPlayer(cp->world, myTagS, pierceX, pierceY, mapWS, mapHS, true)
                        && !hasTileDigTask(cp->cplayer, pierceX, pierceY)) {
                        uint32_t pk = ((uint32_t) (uint16_t) pierceY << 16) | (uint16_t) pierceX;
                        dk2::GameAction act{};
                        act.data1 = pk; act.data2 = pk; act.actionKind = 40; act.playerTagId = myTagS;
                        if (cp->world->callActionHandler(&act) != 0) dug = 1;
                    }
                    if (dug > 0) {
                        tactics->lastBridgeBuildTick = tick;
                        tactics->lastShorePierceTick = tick;
                        if (tactics->shorePiercesBuilt < 250u) ++tactics->shorePiercesBuilt;
                        recordShoreDock(pierceX, pierceY);
                        aiLog("[smart_ai] shore-wall-pierce: player=%d tick=%u pierced %d shore tile(s) at (%d,%d) for bridge dock [N3-dock-pierce]",
                              (int) myTagS, tick, dug, pierceX, pierceY);
                    }
                }
            }
        }
    }

    int woodCost = canWood ? std::max(1, roomSlabCost(cp->world, CRoom_typeId_WoodenBridge)) : 999999;
    int stoneCost = canStone ? std::max(1, roomSlabCost(cp->world, CRoom_typeId__StoneBridge)) : 999999;
    int minCost = std::min(woodCost, stoneCost);
    int bridgeArmy = countLivingCombatCreatures(cp);
    // v29.0 A9-1 + A12-2: Lower islandDeadlockBypass money floor to minCost*2 + 200 on isIslandMap!
    int bypassMinGold = isIslandMapNow ? (minCost * 2 + 200) : (minCost * 4 + 800);
    bool islandDeadlockBypass = ((isIslandMapNow
                                  || tactics->stalemateBreakActive
                                  || (tick >= lastProgTickBr && (tick - lastProgTickBr) >= 3000u))
                                 && (tactics->ticksToPayday <= 0 || tactics->ticksToPayday > 300
                                     || cp->cplayer->money >= tactics->totalArmyWage + minCost * 2)
                                 && cp->cplayer->money >= bypassMinGold
                                 && bridgeArmy >= 8)
                                || (earlyLavaIslandHop && cp->cplayer->money >= woodCost * 2 + 600 && bridgeArmy >= 4);
    bool islandGoldFamine = (tick >= 2400u && bridgeArmy >= 6
                             && cp->cplayer->money >= minCost * 2
                             && (tactics->outcome.consecutiveDigStalls >= 1
                                 || tactics->goldStallRecoveries >= 2
                                 || (tactics->paydayTight && tactics->goldNetPer300Ticks <= 0)));
    if (tactics->paydayTight && !islandGoldFamine && !islandDeadlockBypass) {
        return tendancySpeedLeft;
    }
    // v29.0 A16-90d (P0 Early Pro Portal Bridge): A human player seeing a neutral Portal / ManaVault / Gem / Special
    // across a narrow water (WoodenBridge) or lava (StoneBridge, once researched/available!) channel (span <= 7)
    // builds the bridge immediately instead of waiting for bridgeArmy >= 10 (Catch-22: you NEED the 2nd Portal to
    // reach >= 10 fighters!). Burning WoodenBridge lava-hops remain strictly forbidden in blind fog (L2602).
    bool canPortalWood = (canWood && cp->cplayer->money >= woodCost * 4 + 600);
    bool canPortalStone = (canStone && cp->cplayer->money >= stoneCost * 4 + 600);
    bool allowPortalBridge = ((canPortalWood || canPortalStone) && !tactics->paydayTight && tick >= 120u);
    if (!allowPortalBridge && !islandGoldFamine && !islandDeadlockBypass && cp->cplayer->money < minCost * 3 + 1200) return tendancySpeedLeft;
    if (cp->cplayer->money < minCost * 2) return tendancySpeedLeft;
    if (!allowPortalBridge && !islandGoldFamine && shouldHoldGoldForLibrary(cp) && cp->cplayer->money < 8000) return tendancySpeedLeft;

    RoomInventory bridgeInv;
    collectRoomInventory(cp, bridgeInv);
    // Do not open water/lava bridges into unexplored/Hero/enemy shores before AI has a real defense force
    // (v15.1b: require Library/unavailable + >=6 fighters for gold bridges, or true famine <2000g after t=1800,
    // so AI never bridges its undefended base wide open on minute 1 as on Frosty S1).
    bool libReady = hasLibraryOrUnavailable(cp, bridgeInv);
    bool afterNormalBridgeTick = (tick >= 900u);
    // v19.7 10-Map Autopsy Fix: If trapped on a tiny water/lava starting island (<= 115 tiles,
    // unable to place Lair like FireAndWater), allow immediate expansion bridge to the mainland!
    bool trappedOnSmallIsland = (tick >= 900u && (int) cp->cplayer->dungeonArea <= 115
                                 && bridgeInv.lair.rooms == 0
                                 && cp->cplayer->money >= minCost * 3 + 1200);
    bool allowExpansionBridges = afterNormalBridgeTick
                                 && ((libReady && bridgeArmy >= 10) || trappedOnSmallIsland || islandGoldFamine || islandDeadlockBypass);
    bool allowGoldBridges = afterNormalBridgeTick
                            && ((libReady && bridgeArmy >= 6)
                                || (bridgeArmy >= 4 && cp->cplayer->money < 2000 && tick >= 1800u)
                                || trappedOnSmallIsland || islandGoldFamine || islandDeadlockBypass);
    if (!allowExpansionBridges && !allowGoldBridges && !allowPortalBridge) return tendancySpeedLeft;
    // v15.1: throttle starting brand-new bridges (600t, or 1200t once >=14 slabs built) while still
    // completing any partially-built bridge (fromExistingBridge) every 90 ticks.
    uint32_t newBridgeCd = (tactics->bridgesBuiltSlabs >= 14) ? 1200u : 600u;
    bool canStartNewBridge = (tactics->lastNewBridgeStartTick == 0u || tick < tactics->lastNewBridgeStartTick
                              || (tick - tactics->lastNewBridgeStartTick) >= newBridgeCd);
    bool canStartAssaultBridge = hasActiveLiquidRoute
                                 && (tactics->lastNewBridgeStartTick == 0u || tick < tactics->lastNewBridgeStartTick
                                     || (tick - tactics->lastNewBridgeStartTick) >= 240u);
    bool canStartPortalBridge = allowPortalBridge
                                && (tactics->lastNewBridgeStartTick == 0u || tick < tactics->lastNewBridgeStartTick
                                    || (tick - tactics->lastNewBridgeStartTick) >= 180u);
    // P0 #5 + v29.0 A6-7 + A9-1: Extend bridge ray to 22 on liquidHeavyMap / islandDeadlockBypass!
    int maxBridgeRay = ((allowExpansionBridges || islandDeadlockBypass) && liquidHeavyMap && bridgeArmy >= 8
                        && cp->cplayer->money >= minCost * 3 + 800)
                       ? 22
                       : (((hasActiveLiquidRoute || islandDeadlockBypass) && bridgeArmy >= 8 && cp->cplayer->money >= minCost * 4 + 800)
                          ? 16
                          : ((allowExpansionBridges && bridgeArmy >= 12 && cp->cplayer->money >= minCost * 4 + 2000) ? 14 : 9));

    tactics->lastBridgeBuildTick = tick;

    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    if (mapW <= 6 || mapH <= 6) return tendancySpeedLeft;

    uint16_t myTag = cp->cplayer->f0_tagId;
    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    int ownedPortalsBr = 0;
    {
        uint16_t rtBr = cp->cplayer->roomList;
        for (int gb = 0; gb < 128 && isValidRoomTag(rtBr); ++gb) {
            const dk2::CRoom *rmB = (const dk2::CRoom *) dk2::sceneObjects[rtBr];
            if (!rmB) break;
            if (!rmB->destroyed && !rmB->beingDeleted && rmB->typeId == CRoom_typeId_Entrance) ++ownedPortalsBr;
            if (rmB->playerRoomListNodeY == rtBr) break;
            rtBr = rmB->playerRoomListNodeY;
        }
    }
    bool spoilsPortalBridgeOk = (ownedPortalsBr < 3 && (ownedPortalsBr < 2 || !tactics->paydayTight));

    static const int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int bestStartX = -1, bestStartY = -1;
    int bestDx = 0, bestDy = 0;
    int bestSpan = 0;
    int bestBridgeType = 0;
    int bestScore = INT32_MIN;
    bool bestFromExisting = false;
    bool bestLavaWoodHop = false;
    bool bestIsMixedStrait = false;
    bool bestIsIslandObjective = false;
    bool bestIsRouteAssault = false;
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
    // v29.0 A16-90c: Expand scan bounding box around briefing Portals / ManaVaults (+-10) using canonical
    // StaticPoi::kPortal (1u) & StaticPoi::kManaVault (3u) (ZERO-MEMORY CONSTANT LAW!).
    if (fairStaticMapBriefing()) {
        for (const auto &poi : tactics->briefingPois) {
            if (poi.kind == PlayerTactics::StaticPoi::kPortal
                || poi.kind == PlayerTactics::StaticPoi::kManaVault) {
                expandBb((int) poi.x, (int) poi.y, 10);
            }
        }
    }
    // v31.0 Wave N3-1: Always expand bridge scan bbox around active liquid routeOrder (breach +-12, goal +-8,
    // and 2D bridgeWaypoints +-8) so remote straits & L-shaped bends are NEVER blind-clipped!
    if (hasActiveLiquidRoute) {
        if (tactics->routeOrder.breachX > 2u && tactics->routeOrder.breachY > 2u) {
            expandBb((int) tactics->routeOrder.breachX, (int) tactics->routeOrder.breachY, 12);
        }
        if (tactics->routeOrder.goalX > 2u && tactics->routeOrder.goalY > 2u) {
            expandBb((int) tactics->routeOrder.goalX, (int) tactics->routeOrder.goalY, 8);
        }
        for (uint8_t wi = 0; wi < tactics->routeOrder.bridgeWaypointCount && wi < 4u; ++wi) {
            if (tactics->routeOrder.bridgeWaypointsX[wi] > 2u && tactics->routeOrder.bridgeWaypointsY[wi] > 2u) {
                expandBb((int) tactics->routeOrder.bridgeWaypointsX[wi],
                         (int) tactics->routeOrder.bridgeWaypointsY[wi], 8);
            }
        }
    }
    if (bbMinX > bbMaxX || bbMinY > bbMaxY) {
        bbMinX = 2; bbMaxX = mapW - 3;
        bbMinY = 2; bbMaxY = mapH - 3;
    }
    // v29.0 A13-2: Cached Heart-connectivity grid (0 extra BFS!) to reject useless open-land bridge loops
    // back into our own already-reachable shore or its boundary walls (fixes The_Deep_End 29-slab blobs!).
    const std::vector<uint8_t> *heartConnBr = getHeartConnectedGrid(cp, false);
    auto isTileHeartConnectedBr = [&](int cx, int cy) -> bool {
        if (!heartConnBr || cx < 0 || cy < 0 || cx >= mapW || cy >= mapH) return false;
        size_t idx = (size_t) (cy * mapW + cx);
        return idx < heartConnBr->size() && (*heartConnBr)[idx] != 0u;
    };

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
            if (!fromExistingBridge && !canStartNewBridge && !canStartAssaultBridge && !canStartPortalBridge) continue;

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
                // v31.0 Wave N3-4: Never start a bridge inside an active visible firingZone!
                if (isTileOrWorkPosInFiringZone(*tactics, sx, sy, tick)) continue;

                // v29.0 Stage 2 (#39) + A12-2 + v31.0 Wave N3-3/N3-4:
                // Track BOTH Water and Lava across mixed straits; enforce span <= 5 & Lv4+ Imp for earlyLavaIslandHop!
                bool hasWater = (firstTerr == kTerrainWater);
                bool hasLava = (firstTerr == kTerrainLava);
                bool allowLavaWoodHop = ((!stoneBridgeAvailableOnMap || islandLavaDeadlock)
                                         && canWood && (allowExpansionBridges || islandDeadlockBypass) && !fromExistingBridge);
                if (hasLava && !canStone && !allowLavaWoodHop) continue;

                int span = 0;
                int landX = -1, landY = -1;
                bool validSpan = true;
                int lavaHopSpanCap = earlyLavaIslandHop ? 5 : 6;
                int rayLimit = (hasLava && !canStone) ? std::min(maxBridgeRay, lavaHopSpanCap + 1) : maxBridgeRay;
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
                        // v29.0 A15+-11: Also advance across wide water straits toward active routeOrder breach!
                        bool towardRouteOrder = false;
                        if (hasActiveLiquidRoute && assaultBudgetLeft) {
                            int rtx = (int) tactics->routeOrder.breachX, rty = (int) tactics->routeOrder.breachY;
                            if (rtx > 2 && rty > 2) {
                                towardRouteOrder = (std::abs(px - rtx) + std::abs(py - rty)
                                                    < std::abs(sx - rtx) + std::abs(sy - rty));
                            }
                        }
                        int maxFogStep = (allowExpansionBridges && (liquidHeavyMap || fromExistingBridge || towardRouteOrder)
                                          && (towardCenter || towardRouteOrder || fromExistingBridge))
                                         ? (maxBridgeRay - 1)
                                         : ((allowExpansionBridges && (bridgeArmy >= 8 || trappedOnSmallIsland)
                                             && (towardCenter || towardRouteOrder)) ? 10 : 5);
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
                        if (tIdx == kTerrainWater) hasWater = true;
                        if (tIdx == kTerrainLava) hasLava = true;
                        if (hasLava && !canStone && (!allowLavaWoodHop || span >= lavaHopSpanCap)) { validSpan = false; break; }
                        ++span;
                        // P0 #5: If Sight of Evil revealed an entire 22-tile open sea strait toward map center
                        // on an island/liquid map, step the bridge forward 3 slabs at a time instead of aborting!
                        if (!(hasLava && !canStone) && step == maxBridgeRay - 1 && allowExpansionBridges && liquidHeavyMap) {
                            int dCurCtr = std::abs(sx - mapW / 2) + std::abs(sy - mapH / 2);
                            int dEndCtr = std::abs(px - mapW / 2) + std::abs(py - mapH / 2);
                            bool towardGoal = false;
                            if (hasActiveLiquidRoute && tactics->routeOrder.goalX > 2 && tactics->routeOrder.goalY > 2) {
                                towardGoal = (std::abs(px - (int) tactics->routeOrder.goalX) + std::abs(py - (int) tactics->routeOrder.goalY)
                                              < std::abs(sx - (int) tactics->routeOrder.goalX) + std::abs(sy - (int) tactics->routeOrder.goalY));
                            }
                            if (dEndCtr < dCurCtr || towardGoal || fromExistingBridge) {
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
                // v31.0 Wave N3-4: Reject bridges landing directly inside an active visible firingZone!
                if (isGridCellVisible(visGrid, visW, visH, landX, landY)
                    && isTileOrWorkPosInFiringZone(*tactics, landX, landY, tick)) continue;
                bool isLavaWoodHop = (hasLava && !canStone && canWood);
                if (isLavaWoodHop && (!allowLavaWoodHop || span > lavaHopSpanCap)) continue;
                bool isMixedStrait = (hasWater && hasLava && canWood && canStone);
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
                                     ? (bCost * span + (earlyLavaIslandHop ? 600 : 1200))
                                     : ((islandGoldFamine || islandDeadlockBypass)
                                        ? (bCost * 2 + 400)
                                        : ((span > 9) ? (bCost * 4 + 2000) : (bCost * std::min(span, 3) + 800)));
                if (cp->cplayer->money < minMoneyNeeded) continue;
                // v29.0 A6-7: Detect isRouteAssaultCand EARLY (BEFORE budget/span/minorCombat gates!)
                // NEVER extend span > 6 for burning isLavaWoodHop!
                bool isRouteAssaultCand = false;
                if (hasActiveLiquidRoute && !isLavaWoodHop) {
                    int dStartGoal = std::abs(sx - (int) tactics->routeOrder.goalX) + std::abs(sy - (int) tactics->routeOrder.goalY);
                    int dLandGoal = std::abs(landX - (int) tactics->routeOrder.goalX) + std::abs(landY - (int) tactics->routeOrder.goalY);
                    int dToBreach = std::max(std::abs(sx - (int) tactics->routeOrder.breachX),
                                             std::abs(sy - (int) tactics->routeOrder.breachY));
                    if (dToBreach <= 8 || dLandGoal + 2 < dStartGoal) {
                        isRouteAssaultCand = true;
                    }
                }
                if (inMinorCombatOnly && !isRouteAssaultCand) continue;
                bool normalOrAssaultStartOk = (fromExistingBridge || canStartNewBridge
                                               || (isRouteAssaultCand && canStartAssaultBridge));
                bool portalBridgeMediumOk = ((!hasLava || canStone)
                                             && cp->cplayer->money >= bCost * std::min(span, 4) + 600);
                if (!normalOrAssaultStartOk && !(canStartPortalBridge && portalBridgeMediumOk && span <= 7)) continue;
                if (span > 9) {
                    bool assaultSpanOk = (isRouteAssaultCand && span <= 16 && !isLavaWoodHop
                                          && (!hasLava || canStone) && bridgeArmy >= 8);
                    if (!assaultSpanOk && (!allowExpansionBridges || (!islandGoldFamine && bridgeArmy < 12))) continue;
                }

                int shoreValue = 0;
                const char *reason = "shore";
                bool isIslandObjective = false;
                bool shoreKnown = isGridCellVisible(visGrid, visW, visH, landX, landY)
                                  || isTileExplored(*tactics, landX, landY);
                // Check if a fairly discovered Dungeon Special sits on this island (r<=6 from landX,landY)
                // v30.0 Wave E16c-6: Skip specials ALREADY connected to our Dungeon Heart (no 2nd bridge to same island!)
                bool hasIslandSpecial = false;
                if (shoreKnown && span <= 6) {
                    for (int si = 0; si < 16; ++si) {
                        const auto &ds = tactics->discoveredSpecials[si];
                        if (ds.used && std::max(std::abs((int) ds.x - landX), std::abs((int) ds.y - landY)) <= 6
                            && !isTileHeartConnectedBr((int) ds.x, (int) ds.y)) {
                            hasIslandSpecial = true;
                            break;
                        }
                    }
                }
                // v29.0 A16-90d: Check fair static briefingPois for an unreached Portal / ManaVault straight
                // across the water OR lava (with StoneBridge!) channel (fwd 1..10, lat <= 4) using canonical
                // StaticPoi::kPortal (1u) & StaticPoi::kManaVault (3u). Burning Wood lava-hops stay banned!
                bool briefingPortalAhead = false;
                bool briefingVaultAhead = false;
                bool fallenSpoilsPortalAhead = false;
                if (fairStaticMapBriefing() && (!hasLava || canStone) && span <= 7) {
                    for (const auto &poi : tactics->briefingPois) {
                        if (poi.kind != PlayerTactics::StaticPoi::kPortal
                            && poi.kind != PlayerTactics::StaticPoi::kManaVault) {
                            continue;
                        }
                        if (isTileHeartConnectedBr((int) poi.x, (int) poi.y)) continue;
                        // v30.0 Wave E15-P0-4 (BUG-S5-02): Live tile ownership STRICTLY under visGrid (0 fog maphack!)
                        if (isGridCellVisible(visGrid, visW, visH, (int) poi.x, (int) poi.y)) {
                            dk2::MyMapElement *pmeB = cp->world->v_getMapElem((int) poi.x, (int) poi.y);
                            if (pmeB) {
                                uint16_t pOwnB = (uint16_t) (pmeB->_playerIdFFF & 0x0FFFu);
                                if (pOwnB != 0u && pOwnB != dk2::g_neutralPlayerId) continue;
                            }
                        }
                        int fwd = ((int) poi.x - sx) * dx + ((int) poi.y - sy) * dy;
                        int lat = std::abs(((int) poi.x - sx) * (-dy) + ((int) poi.y - sy) * dx);
                        if (fwd >= 1 && fwd <= 10 && lat <= 4) {
                            if (poi.kind == PlayerTactics::StaticPoi::kPortal) {
                                briefingPortalAhead = true;
                                if (spoilsPortalBridgeOk
                                    && findFallenSpoilsSlotNear(*tactics, (int) poi.x, (int) poi.y, tick) >= 0) {
                                    fallenSpoilsPortalAhead = true;
                                }
                            } else {
                                briefingVaultAhead = true;
                            }
                        }
                    }
                }
                auto isOwnBridgeTileBr = [&](int ax, int ay) -> bool {
                    if (ax < 2 || ay < 2 || ax >= mapW - 2 || ay >= mapH - 2) return false;
                    dk2::MyMapElement *ame = cp->world->v_getMapElem(ax, ay);
                    if (!ame || (ame->_playerIdFFF & 0x0FFFu) != myTag) return false;
                    uint16_t arTag = (uint16_t) (ame->_roomIdFFF & 0x0FFFu);
                    if (!isValidRoomTag(arTag)) return false;
                    const dk2::CRoom *ar = (const dk2::CRoom *) dk2::sceneObjects[arTag];
                    return ar && (ar->typeId == CRoom_typeId_WoodenBridge || ar->typeId == CRoom_typeId__StoneBridge);
                };
                bool earlyPortalSafe = ((allowPortalBridge || fallenSpoilsPortalAhead) && portalBridgeMediumOk && span <= 7
                                        && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, landX, landY, 6) == 0);
                if (!shoreKnown) {
                    if ((briefingPortalAhead || briefingVaultAhead) && (allowExpansionBridges || earlyPortalSafe)) {
                        shoreValue = fallenSpoilsPortalAhead ? 1150 : (briefingPortalAhead ? 880 : 680);
                        reason = fallenSpoilsPortalAhead ? "dead-keeper-spoils-portal"
                                 : (briefingPortalAhead ? "neutral-portal[briefing-fog]" : "mana-vault[briefing-fog]");
                        isIslandObjective = true;
                    } else {
                        if (!normalOrAssaultStartOk) continue;
                        if (!allowExpansionBridges || isLavaWoodHop || (!mainBudgetLeft && !(isRouteAssaultCand && assaultBudgetLeft))) continue;
                        shoreValue = islandGoldFamine ? 420 : 340;
                        reason = "unexplored-shore";
                    }
                } else {
                    dk2::MyMapElement *lme = cp->world->v_getMapElem(landX, landY);
                    if (!lme) continue;
                    uint8_t lTerr = lme->arr6DA4A8_idx;
                    // v30.0 Wave E15-P0-4 (BUG-S5-02): Read live ownership/roomId STRICTLY when land tile is currently
                    // visible in visGrid (static terrain water/lava/gems remains on shoreKnown; 0 dark-fog maphack!).
                    bool landVisNow = isGridCellVisible(visGrid, visW, visH, landX, landY);
                    uint16_t lOwner = landVisNow ? (uint16_t) (lme->_playerIdFFF & 0x0FFFu) : 0u;
                    uint16_t lRoom = landVisNow ? (uint16_t) (lme->_roomIdFFF & 0x0FFFu) : 0u;
                    dk2::MyTerrainDataObj *ltd = cp->world->v_f70_508DD0_getTerrainDataObj(lTerr);

                    // Reject impenetrable / non-diggable solid rock (allow diggable Earth/Gold/Gems with 0x08!)
                    bool openSeaProbe = (!isLavaWoodHop && liquidHeavyMap && allowExpansionBridges
                                         && (lTerr == kTerrainWater || lTerr == kTerrainLava));
                    if (!openSeaProbe && (!ltd || lTerr == kTerrainImpenetrableRock
                        || ((ltd->_flags & 0x01) != 0 && (ltd->_flags & 0x08) == 0))) continue;
                    if (!openSeaProbe && landVisNow && lOwner == myTag) continue;

                    bool isEnemy = (!openSeaProbe && landVisNow && lOwner != 0 && lOwner != dk2::g_neutralPlayerId
                                    && lOwner != dk2::g_goodPlayerId
                                    && lOwner < 4096u && dk2::sceneObjectsPresent[lOwner]
                                    && cp->cplayer->fun_4BF390(lOwner) != 0);
                    bool isReadyHeroShore = (!openSeaProbe && landVisNow && lOwner == dk2::g_goodPlayerId
                                             && bridgeInv.prison.rooms > 0
                                             && bridgeArmy >= 6);
                    bool nearGemShore = (lTerr == kTerrainGems);
                    bool visNeutralPortal = false;
                    bool visNeutralManaVault = (lTerr == kTerrainNeutralManaVault);
                    // v29.0 A16-90c + v30.0 E15-P0-4: Static terrain (Gems/ManaVault) on explored/visible;
                    // live Portal ownership (grm->playerId) STRICTLY under isGridCellVisible!
                    if (span <= 7) {
                        int scR = 5;
                        for (int gy = std::max(1, landY - scR); gy <= std::min(mapH - 2, landY + scR); ++gy) {
                            for (int gx = std::max(1, landX - scR); gx <= std::min(mapW - 2, landX + scR); ++gx) {
                                bool gVisNow = isGridCellVisible(visGrid, visW, visH, gx, gy);
                                if (!gVisNow && !isTileExplored(*tactics, gx, gy)) continue;
                                dk2::MyMapElement *gme = cp->world->v_getMapElem(gx, gy);
                                if (!gme) continue;
                                if (!nearGemShore && std::max(std::abs(gx - landX), std::abs(gy - landY)) <= 3
                                    && gme->arr6DA4A8_idx == kTerrainGems) {
                                    nearGemShore = true;
                                }
                                if (!visNeutralManaVault && gme->arr6DA4A8_idx == kTerrainNeutralManaVault) {
                                    visNeutralManaVault = true;
                                }
                                if (!visNeutralPortal && gVisNow) {
                                    uint16_t grTag = (uint16_t) (gme->_roomIdFFF & 0x0FFFu);
                                    if (grTag != 0u && isValidRoomTag(grTag)) {
                                        const dk2::CRoom *grm = (const dk2::CRoom *) dk2::sceneObjects[grTag];
                                        if (grm && !grm->destroyed && !grm->beingDeleted
                                            && grm->typeId == CRoom_typeId_Entrance
                                            && grm->playerId == dk2::g_neutralPlayerId) {
                                            visNeutralPortal = true;
                                        }
                                    }
                                }
                            }
                        }
                    }
                    bool nearNeutralPortal = visNeutralPortal || briefingPortalAhead;
                    bool nearNeutralManaVault = visNeutralManaVault || briefingVaultAhead;
                    if (!normalOrAssaultStartOk && !nearNeutralPortal && !nearNeutralManaVault) continue;
                    if (openSeaProbe) {
                        shoreValue = fromExistingBridge ? 360 : 290;
                        reason = "open-sea-probe";
                        // v29.0 A15+-11: Let open-sea-probe toward active liquid routeOrder draw from assaultBridgeCap
                        // so wide water moats (e.g. Pressure) never stall at 15 slabs after mainBudgetLeft runs out!
                        if (hasActiveLiquidRoute && assaultBudgetLeft) {
                            int rtx = (int) tactics->routeOrder.breachX, rty = (int) tactics->routeOrder.breachY;
                            if (rtx > 2 && rty > 2
                                && (std::abs(landX - rtx) + std::abs(landY - rty)
                                    < std::abs(sx - rtx) + std::abs(sy - rty))) {
                                isRouteAssaultCand = true;
                                shoreValue += 180;
                            }
                        }
                    } else if (nearNeutralPortal) {
                        if (!allowExpansionBridges && !earlyPortalSafe) continue;
                        shoreValue = 880;
                        reason = visNeutralPortal ? "neutral-portal[vis]" : "neutral-portal[briefing-shore]";
                        isIslandObjective = (span <= 7);
                    } else if (hasIslandSpecial) {
                        if (!allowExpansionBridges && !allowGoldBridges && !earlyPortalSafe) continue;
                        shoreValue = 720;
                        reason = "island-special";
                        isIslandObjective = true;
                    } else if (nearGemShore) {
                        if (!allowExpansionBridges && !allowGoldBridges && !earlyPortalSafe) continue;
                        shoreValue = 680;
                        reason = "island-gem";
                        isIslandObjective = true;
                    } else if (nearNeutralManaVault) {
                        if (!allowExpansionBridges && !earlyPortalSafe) continue;
                        shoreValue = 680;
                        reason = visNeutralManaVault ? "mana-vault[vis]" : "mana-vault[briefing-shore]";
                        isIslandObjective = (span <= 7);
                    } else if (goldHintHasRemainingGold(cp->world, landX, landY, 3, tactics)) {
                        if (!allowGoldBridges) continue;
                        shoreValue = 620;
                        reason = "gold-vein";
                    } else if (isEnemy) {
                        if (!allowExpansionBridges || isPeaceTruceActive(tick)) continue;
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
                        shoreValue = 560;
                        reason = "neutral-room";
                        isIslandObjective = (span <= 6);
                    } else if (ltd && ((ltd->_flags & 0x08) != 0 || isTerrainWalkableFloor(ltd))) {
                        if (!allowExpansionBridges) continue;
                        // v29.0 A13-2 + v30.0 Wave E16c-6 + E16d-3: NEVER build an open-land bridge along an already-connected
                        // shoreline (moat-paving: BOTH start-side and target-side on the SAME flank are connected non-bridge!)
                        // OR to Earth within forward/side r<=3 of already heart-connected land (never look backward onto start shore!).
                        if (isTileHeartConnectedBr(landX, landY)) continue;
                        bool moatPaving = false;
                        for (int side = -1; side <= 1; side += 2) {
                            int sNx = sx + side * (-dy);
                            int sNy = sy + side * dx;
                            int lNx = landX + side * (-dy);
                            int lNy = landY + side * dx;
                            if (isTileHeartConnectedBr(sNx, sNy) && !isOwnBridgeTileBr(sNx, sNy)
                                && isTileHeartConnectedBr(lNx, lNy) && !isOwnBridgeTileBr(lNx, lNy)) {
                                moatPaving = true;
                                break;
                            }
                        }
                        if (moatPaving) continue;
                        if (!isTerrainWalkableFloor(ltd)) {
                            bool earthNearConnected = false;
                            for (int oy = -3; oy <= 3 && !earthNearConnected; ++oy) {
                                for (int ox = -3; ox <= 3; ++ox) {
                                    if (ox * dx + oy * dy < 0) continue;
                                    if (isTileHeartConnectedBr(landX + ox, landY + oy)) {
                                        earthNearConnected = true;
                                        break;
                                    }
                                }
                            }
                            if (earthNearConnected) continue;
                        }
                        shoreValue = 320;
                        reason = "open-land";
                    } else {
                        continue;
                    }
                    if (!openSeaProbe && !isRouteAssaultCand && !isEnemy && !nearNeutralPortal
                        && isTileHeartConnectedBr(landX, landY)) {
                        // v31.0 Wave N3-4: Never waste bridge gold spanning to ground already reachable on foot!
                        continue;
                    }
                    if (!mainBudgetLeft && !(isIslandObjective && span <= 7 && islandBudgetLeft)
                        && !(isRouteAssaultCand && assaultBudgetLeft)) {
                        continue;
                    }
                }

                // v29.0 A13-2: Anti-duplicate parallel bridge check!
                //  - Immediate +-1 neighbor: blocks 3-wide blobs AND sideways open-land branches off existing bridges;
                //  - Corridor +-1..3 for fresh non-assault bridge starts: prevents side-by-side duplicate bridges
                //    spanning the same lava/water pool (preserves linear forward extensions & route-assault bridges!).
                bool parallelBridgeAdj = isOwnBridgeTileBr(sx - dy, sy + dx) || isOwnBridgeTileBr(sx + dy, sy - dx);
                bool parallelBridgeNear = parallelBridgeAdj;
                if (!parallelBridgeNear && !fromExistingBridge && !isRouteAssaultCand) {
                    for (int pd = 2; pd <= 3 && !parallelBridgeNear; ++pd) {
                        if (isOwnBridgeTileBr(sx - dy * pd, sy + dx * pd)
                            || isOwnBridgeTileBr(sx + dy * pd, sy - dx * pd)) {
                            parallelBridgeNear = true;
                        }
                    }
                }
                bool isOpenLandReason = (std::strcmp(reason, "open-land") == 0);
                bool isPortalOrVaultReason = (std::strncmp(reason, "neutral-portal", 14) == 0
                                              || std::strncmp(reason, "mana-vault", 10) == 0);
                if (parallelBridgeNear && !fromExistingBridge) continue;
                if (fromExistingBridge && (isOpenLandReason || isPortalOrVaultReason)) {
                    if (parallelBridgeAdj) continue;
                    // INVARIANT: Never sprout a 90-deg T-branch sideways off the middle of a completed bridge!
                    int backX = x - dx, backY = y - dy;
                    if (backX < 1 || backY < 1 || backX >= mapW - 1 || backY >= mapH - 1) continue;
                    dk2::MyMapElement *bme = cp->world->v_getMapElem(backX, backY);
                    if (!bme || (bme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                }
                // Audit Fix (#3b): For ocean/fog probes from an existing bridge, extend STRICTLY straight ahead
                // from the bridge tip (tile behind x-dx,y-dy is own floor/bridge AND no parallel bridge beside sx,sy)
                // so open-sea-probe NEVER grows sideways T-branches into empty ocean!
                bool isSeaProbeReason = (std::strcmp(reason, "open-sea-probe") == 0
                                         || std::strcmp(reason, "unexplored-shore") == 0);
                if (fromExistingBridge && isSeaProbeReason) {
                    if (parallelBridgeAdj) continue;
                    int backX = x - dx, backY = y - dy;
                    if (backX < 1 || backY < 1 || backX >= mapW - 1 || backY >= mapH - 1) continue;
                    dk2::MyMapElement *bme = cp->world->v_getMapElem(backX, backY);
                    if (!bme || (bme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                }

                int score = shoreValue + (fromExistingBridge ? 450 : 0) - span * (span > 9 ? 55 : 75);
                // v29.0 A4-2 (#60) + A6-7: Strongly prioritize route-assault-bridge along ActiveAttackRouteOrder!
                if (isRouteAssaultCand) {
                    score += 520;
                    reason = "route-assault-bridge";
                }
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
                    bestIsMixedStrait = isMixedStrait;
                    bestIsIslandObjective = isIslandObjective;
                    bestIsRouteAssault = isRouteAssaultCand;
                    bestReason = reason;
                }
            }
        }
    }

    // v31.0 Wave N3-1: 2D Route-Guided Waypoint Bridge (L-shaped / corner tiles around ImpenetrableRock!).
    // Runs when straight rays found nothing OR failed to find a route-assault-bridge while active Dijkstra
    // routeOrder provides 1..4 concrete liquid waypoints! Strictly honors DK2 orthogonal adjacency & firingZone!
    if (hasActiveLiquidRoute && tactics->routeOrder.bridgeWaypointCount > 0u
        && (bestStartX < 0 || (!bestIsRouteAssault && !bestIsIslandObjective))
        && (mainBudgetLeft || assaultBudgetLeft)
        && !isPeaceTruceActive(tick)
        && (allowExpansionBridges || islandDeadlockBypass)) {
        int wpBuilt = 0;
        int wpWood = 0, wpStone = 0;
        int wpFirstX = -1, wpFirstY = -1;
        int wpLastType = 0;
        for (uint8_t wi = 0; wi < tactics->routeOrder.bridgeWaypointCount && wi < 4u && wpBuilt < 2; ++wi) {
            int wx = (int) tactics->routeOrder.bridgeWaypointsX[wi];
            int wy = (int) tactics->routeOrder.bridgeWaypointsY[wi];
            if (wx < 2 || wy < 2 || wx >= mapW - 2 || wy >= mapH - 2) continue;
            if (!isGridCellVisible(visGrid, visW, visH, wx, wy) && !isTileExplored(*tactics, wx, wy)) continue;
            if (smartImpDangerUntag() && isTileInDigDangerZone(*tactics, wx, wy, tick, 7)) continue;
            if (isTileOrWorkPosInFiringZone(*tactics, wx, wy, tick)) continue;
            if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, wx, wy, 7) > 0) continue;
            dk2::MyMapElement *wme = cp->world->v_getMapElem(wx, wy);
            if (!wme || (wme->_roomIdFFF & 0x0FFFu) != 0) continue;
            uint8_t wt = wme->arr6DA4A8_idx;
            int wpType = 0;
            if (wt == kTerrainWater) {
                wpType = canWood ? CRoom_typeId_WoodenBridge : (canStone ? CRoom_typeId__StoneBridge : 0);
            } else if (wt == kTerrainLava) {
                wpType = canStone ? CRoom_typeId__StoneBridge : 0;  // Never lay single burning Wood tiles on Lava!
            }
            if (wpType == 0) continue;
            int wpCost = (wpType == CRoom_typeId__StoneBridge) ? stoneCost : woodCost;
            if (cp->cplayer->money < wpCost + 400) continue;
            // DK2 physics: bridge tile MUST be orthogonally adjacent to own walkable floor or own bridge!
            bool orthoAdjOwn = false;
            for (int d = 0; d < 4; ++d) {
                dk2::MyMapElement *nme = cp->world->v_getMapElem(wx + kDirs[d][0], wy + kDirs[d][1]);
                if (!nme || (nme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                dk2::MyTerrainDataObj *ntd = cp->world->v_f70_508DD0_getTerrainDataObj(nme->arr6DA4A8_idx);
                if (isTerrainWalkableFloor(ntd)) { orthoAdjOwn = true; break; }
                uint16_t nrTag = (uint16_t) (nme->_roomIdFFF & 0x0FFFu);
                if (isValidRoomTag(nrTag)) {
                    const dk2::CRoom *nr = (const dk2::CRoom *) dk2::sceneObjects[nrTag];
                    if (nr && !nr->destroyed
                        && (nr->typeId == CRoom_typeId_WoodenBridge || nr->typeId == CRoom_typeId__StoneBridge)) {
                        orthoAdjOwn = true;
                        break;
                    }
                }
            }
            if (!orthoAdjOwn) continue;
            if (cp->cplayer->fun_4C5B40((uint32_t) wx, (uint32_t) wy, wpType, 0, 0)) {
                if (wpFirstX < 0) { wpFirstX = wx; wpFirstY = wy; }
                wpLastType = wpType;
                if (wpType == CRoom_typeId__StoneBridge) ++wpStone; else ++wpWood;
                ++wpBuilt;
            }
        }
        if (wpBuilt > 0) {
            invalidateTickCaches(cp);
            tactics->lastNewBridgeStartTick = tick;
            tactics->assaultBridgeBuiltSlabs += wpBuilt;
            bool wpMixed = (wpWood > 0 && wpStone > 0);
            aiLog("[smart_ai] smart-bridge-builder: player=%d tick=%u built %d/%u %s waypoint slab(s) at (%d,%d) target=route-waypoint-bridge (total=%d) [N3-waypoint-bridge]%s",
                  (int) myTag, tick, wpBuilt, (unsigned) tactics->routeOrder.bridgeWaypointCount,
                  (wpLastType == CRoom_typeId__StoneBridge) ? "StoneBridge" : "WoodenBridge",
                  wpFirstX, wpFirstY, tactics->assaultBridgeBuiltSlabs,
                  wpMixed ? " [N3-mixed-bridge]" : "");
            return (char) std::max(0, (int) tendancySpeedLeft - 1);
        }
    }

    if (bestStartX < 0 || bestBridgeType == 0) {
        // v29.0 A9-1 + A11-10 + A12-2: Island Shoreline Dock Pierce Phase 2!
        // Supports Lava docks via canPierceLava (with span<=6 or island fog horizon check when !canStone!),
        // caps at shorePiercesBuilt < 8, and skips if >= 2 passable open docks already exist near aim (fixes 31x Clover)!
        if ((liquidHeavyMap || islandDeadlockBypass) && (allowExpansionBridges || islandDeadlockBypass)
            && (mainBudgetLeft || assaultBudgetLeft)
            && cp->cplayer->taskStack && cp->cplayer->taskStack->numberOfFreeTasks > 16u
            && (canStartNewBridge || canStartAssaultBridge) && canShorePierce) {
            int aimX = (tactics->routeOrder.active && tactics->routeOrder.goalX > 0) ? (int) tactics->routeOrder.goalX : (mapW / 2);
            int aimY = (tactics->routeOrder.active && tactics->routeOrder.goalY > 0) ? (int) tactics->routeOrder.goalY : (mapH / 2);
            int openLiquidShores = 0;
            bool openDockNearRoute = false;
            for (int y = bbMinY; y <= bbMaxY && openLiquidShores < 4; ++y) {
                for (int x = bbMinX; x <= bbMaxX && openLiquidShores < 4; ++x) {
                    dk2::MyMapElement *ome = cp->world->v_getMapElem(x, y);
                    if (!ome || (ome->_playerIdFFF & 0x0FFFu) != myTag) continue;
                    dk2::MyTerrainDataObj *otd = cp->world->v_f70_508DD0_getTerrainDataObj(ome->arr6DA4A8_idx);
                    if (!isTerrainWalkableFloor(otd)) continue;
                    for (int d = 0; d < 4; ++d) {
                        dk2::MyMapElement *fme = cp->world->v_getMapElem(x + kDirs[d][0], y + kDirs[d][1]);
                        if (!fme || (fme->_roomIdFFF & 0x0FFFu) != 0) continue;
                        uint8_t ft = fme->arr6DA4A8_idx;
                        if (ft == kTerrainWater || (ft == kTerrainLava && canPierceLava)) {
                            ++openLiquidShores;
                            if (hasActiveLiquidRoute
                                && std::max(std::abs(x - (int) tactics->routeOrder.breachX),
                                            std::abs(y - (int) tactics->routeOrder.breachY)) <= 10) {
                                openDockNearRoute = true;
                            }
                            break;
                        }
                    }
                }
            }
            bool skipRedundantPierce = (openLiquidShores >= 2) && (!hasActiveLiquidRoute || openDockNearRoute);
            int bestPX = -1, bestPY = -1, bestP2X = -1, bestP2Y = -1, bestPScore = INT32_MIN;
            auto hasAdjRoomAt = [&](int rx, int ry) -> bool {
                for (int od = 0; od < 4; ++od) {
                    dk2::MyMapElement *ome = cp->world->v_getMapElem(rx + kDirs[od][0], ry + kDirs[od][1]);
                    if (ome && (ome->_roomIdFFF & 0x0FFFu) != 0) return true;
                }
                return false;
            };
            auto isLavaWoodHopRayValid = [&](int sxL, int syL, int dxL, int dyL) -> bool {
                if (canStone) return true;
                int dCurAim = std::abs(sxL - aimX) + std::abs(syL - aimY);
                int dNextAim = std::abs((sxL + dxL) - aimX) + std::abs((syL + dyL) - aimY);
                bool towardAim = (dNextAim < dCurAim);
                for (int st = 1; st <= 6; ++st) {
                    int rx = sxL + dxL * st, ry = syL + dyL * st;
                    if (rx < 2 || ry < 2 || rx >= mapW - 2 || ry >= mapH - 2) return false;
                    bool knownR = isGridCellVisible(visGrid, visW, visH, rx, ry) || isTileExplored(*tactics, rx, ry);
                    if (!knownR) return (isIslandMapNow && st >= 2 && towardAim);
                    dk2::MyMapElement *rme = cp->world->v_getMapElem(rx, ry);
                    if (!rme) return false;
                    uint8_t rt = rme->arr6DA4A8_idx;
                    if (rt != kTerrainLava && rt != kTerrainWater) {
                        return (rt != kTerrainImpenetrableRock);
                    }
                }
                return false;
            };
            if (!skipRedundantPierce) {
            for (int y = bbMinY; y <= bbMaxY; ++y) {
                for (int x = bbMinX; x <= bbMaxX; ++x) {
                    if (isShoreSectorOccupied(x, y)) continue;
                    if (!isGridCellVisible(visGrid, visW, visH, x, y) && !isTileExplored(*tactics, x, y)) continue;
                    if (!isTileDiggableForPlayer(cp->world, myTag, x, y, mapW, mapH, true)) continue;
                    if (hasTileDigTask(cp->cplayer, x, y)) continue;
                    if (isProtectedChokeWall(tactics, x, y)
                        || isTileInDigDangerZone(*tactics, x, y, tick, 6)
                        || isTileOrWorkPosInFiringZone(*tactics, x, y, tick)) continue;
                    if (hasAdjRoomAt(x, y)) continue;
                    for (int d = 0; d < 4; ++d) {
                        int dx = kDirs[d][0], dy = kDirs[d][1];
                        dk2::MyMapElement *bme = cp->world->v_getMapElem(x - dx, y - dy);
                        dk2::MyMapElement *fme = cp->world->v_getMapElem(x + dx, y + dy);
                        if (!bme || !fme) continue;
                        if ((bme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                        dk2::MyTerrainDataObj *btd = cp->world->v_f70_508DD0_getTerrainDataObj(bme->arr6DA4A8_idx);
                        if (!isTerrainWalkableFloor(btd)) continue;
                        if ((fme->_roomIdFFF & 0x0FFFu) != 0) continue;
                        uint8_t ft = fme->arr6DA4A8_idx;
                        int p2x = -1, p2y = -1;
                        uint8_t liqTerr = ft;
                        int lx = x + dx, ly = y + dy;
                        if (ft != kTerrainWater && !(ft == kTerrainLava && canPierceLava && isLavaWoodHopRayValid(lx, ly, dx, dy))) {
                            int x2 = x + dx, y2 = y + dy;
                            int x3 = x + 2 * dx, y3 = y + 2 * dy;
                            if (x3 < 2 || y3 < 2 || x3 >= mapW - 2 || y3 >= mapH - 2) continue;
                            if (!isGridCellVisible(visGrid, visW, visH, x2, y2) && !isTileExplored(*tactics, x2, y2)) continue;
                            if (!isGridCellVisible(visGrid, visW, visH, x3, y3) && !isTileExplored(*tactics, x3, y3)) continue;
                            if (!isTileDiggableForPlayer(cp->world, myTag, x2, y2, mapW, mapH, true)) continue;
                            if (hasTileDigTask(cp->cplayer, x2, y2) || hasAdjRoomAt(x2, y2)) continue;
                            if (isProtectedChokeWall(tactics, x2, y2)
                                || isTileInDigDangerZone(*tactics, x2, y2, tick, 6)
                                || isTileOrWorkPosInFiringZone(*tactics, x2, y2, tick)) continue;
                            dk2::MyMapElement *lme2 = cp->world->v_getMapElem(x3, y3);
                            if (!lme2 || (lme2->_roomIdFFF & 0x0FFFu) != 0) continue;
                            liqTerr = lme2->arr6DA4A8_idx;
                            if (liqTerr != kTerrainWater
                                && !(liqTerr == kTerrainLava && canPierceLava && isLavaWoodHopRayValid(x3, y3, dx, dy))) continue;
                            p2x = x2; p2y = y2;
                            lx = x3; ly = y3;
                        }
                        int distAim = std::abs(lx - aimX) + std::abs(ly - aimY);
                        int sc = 1000 - distAim * 10 + (liqTerr == kTerrainWater ? 40 : 0) - (p2x >= 0 ? 60 : 0);
                        if (sc > bestPScore) {
                            bestPScore = sc;
                            bestPX = x; bestPY = y;
                            bestP2X = p2x; bestP2Y = p2y;
                        }
                    }
                }
            }
            }
            if (bestPX >= 0) {
                uint32_t pk = ((uint32_t) (uint16_t) bestPY << 16) | (uint16_t) bestPX;
                dk2::GameAction act{};
                act.data1 = pk; act.data2 = pk; act.actionKind = 40; act.playerTagId = myTag;
                if (cp->world->callActionHandler(&act) != 0) {
                    if (bestP2X >= 0) {
                        uint32_t pk2 = ((uint32_t) (uint16_t) bestP2Y << 16) | (uint16_t) bestP2X;
                        dk2::GameAction act2{};
                        act2.data1 = pk2; act2.data2 = pk2; act2.actionKind = 40; act2.playerTagId = myTag;
                        cp->world->callActionHandler(&act2);
                    }
                    tactics->lastShorePierceTick = tick;
                    if (tactics->shorePiercesBuilt < 250u) ++tactics->shorePiercesBuilt;
                    recordShoreDock(bestPX, bestPY);
                    aiLog("[smart_ai] shore-wall-pierce: player=%d tick=%u opened island dock at (%d,%d)%s toward (%d,%d) [N3-dock-pierce]",
                          (int) myTag, tick, bestPX, bestPY, (bestP2X >= 0 ? " (2-tile)" : ""), aimX, aimY);
                }
            }
        }
        return tendancySpeedLeft;
    }
    if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, bestStartX, bestStartY, 7) > 0) {
        return tendancySpeedLeft;
    }

    int costPerSlab = std::max(1, roomSlabCost(cp->world, bestBridgeType));
    int built = 0;
    // Pass #14 + v29.0 A16-90c: One-tick full-span lay for lava-hops AND short (<=5) neutral-portal bridges!
    int maxBuildNow = (bestLavaWoodHop || (std::strncmp(bestReason, "neutral-portal", 14) == 0 && bestSpan <= 5))
                      ? bestSpan : std::min(3, bestSpan);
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
    bool spendingAssaultCap = (bestIsRouteAssault && assaultBudgetLeft);
    // v29.0 A13-2: Clean 1-tile bridges by default! Only widen to 2 lanes on genuine enemy-shore assault
    // bridges AND strictly verify the 2nd lane's far landing tile is walkable floor (never dead-ends into Rock!).
    bool wantWideBridge = isAssaultBridge && !bestLavaWoodHop && !isSeaProbe && !spendingAssaultCap
                          && !alreadyHasParallel && !tactics->paydayTight
                          && cp->cplayer->money >= costPerSlab * 4 + 2500;
    int perpSides[2][2] = {{-bestDy, bestDx}, {bestDy, -bestDx}};
    auto isWideLaneLandingWalkable = [&](int s) -> bool {
        int lx = bestStartX + bestDx * bestSpan + perpSides[s][0];
        int ly = bestStartY + bestDy * bestSpan + perpSides[s][1];
        if (lx < 2 || ly < 2 || lx >= mapW - 2 || ly >= mapH - 2) return false;
        dk2::MyMapElement *lme = cp->world->v_getMapElem(lx, ly);
        if (!lme) return false;
        dk2::MyTerrainDataObj *ltd = cp->world->v_f70_508DD0_getTerrainDataObj(lme->arr6DA4A8_idx);
        return isTerrainWalkableFloor(ltd);
    };
    int chosenSide = -1;
    int builtWood = 0, builtStone = 0;
    for (int step = 0; step < maxBuildNow; ++step) {
        int bx = bestStartX + bestDx * step;
        int by = bestStartY + bestDy * step;
        // v31.0 Wave N3-4: Per-tile economy on mixed (Water+Lava) straits — lay WoodenBridge on kTerrainWater
        // and StoneBridge strictly on kTerrainLava!
        int tileBridgeType = bestBridgeType;
        if (canWood && canStone && !bestLavaWoodHop) {
            dk2::MyMapElement *tme = cp->world->v_getMapElem(bx, by);
            if (tme && tme->arr6DA4A8_idx == kTerrainWater) {
                tileBridgeType = CRoom_typeId_WoodenBridge;
            } else if (tme && tme->arr6DA4A8_idx == kTerrainLava) {
                tileBridgeType = CRoom_typeId__StoneBridge;
            }
        }
        int tileCost = (tileBridgeType == CRoom_typeId__StoneBridge) ? stoneCost : woodCost;
        if (cp->cplayer->money < tileCost) break;
        if (cp->cplayer->fun_4C5B40((uint32_t) bx, (uint32_t) by, tileBridgeType, 0, 0)) {
            ++built;
            if (tileBridgeType == CRoom_typeId__StoneBridge) ++builtStone; else ++builtWood;
            if (wantWideBridge && cp->cplayer->money >= tileCost + 1500) {
                for (int sIdx = 0; sIdx < 2; ++sIdx) {
                    int s = (chosenSide >= 0) ? chosenSide : sIdx;
                    if (chosenSide < 0 && !isWideLaneLandingWalkable(s)) continue;
                    int wx = bx + perpSides[s][0];
                    int wy = by + perpSides[s][1];
                    if (wx >= 2 && wy >= 2 && wx < mapW - 2 && wy < mapH - 2) {
                        dk2::MyMapElement *wme = cp->world->v_getMapElem(wx, wy);
                        if (wme && (wme->_roomIdFFF & 0x0FFFu) == 0
                            && (wme->arr6DA4A8_idx == kTerrainWater
                                || (wme->arr6DA4A8_idx == kTerrainLava && canStone))) {
                            int wideType = (wme->arr6DA4A8_idx == kTerrainLava)
                                           ? CRoom_typeId__StoneBridge
                                           : (canWood ? CRoom_typeId_WoodenBridge : CRoom_typeId__StoneBridge);
                            if (cp->cplayer->fun_4C5B40((uint32_t) wx, (uint32_t) wy, wideType, 0, 0)) {
                                chosenSide = s;
                                ++built;
                                if (wideType == CRoom_typeId__StoneBridge) ++builtStone; else ++builtWood;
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
        // v29.0 Stage 2 (#39): Charge island-objective bridges to separate +20 islandObjectiveCap when main cap is spent!
        int slabsCharge = bestLavaWoodHop ? 2 : built;
        if (spendingAssaultCap) {
            tactics->assaultBridgeBuiltSlabs += slabsCharge;
        } else if (bestIsIslandObjective && (!mainBudgetLeft || tactics->bridgesBuiltSlabs >= mainBridgeCap)) {
            tactics->islandBridgeBuiltSlabs += slabsCharge;
        } else {
            tactics->bridgesBuiltSlabs += slabsCharge;
        }
        int shownTotalSlabs = spendingAssaultCap ? tactics->assaultBridgeBuiltSlabs : tactics->bridgesBuiltSlabs;
        bool usedMixedEconomy = ((builtWood > 0 && builtStone > 0) || (bestIsMixedStrait && builtWood > 0));
        bool usedEarlyLavaHop = (bestLavaWoodHop && earlyLavaIslandHop);
        aiLog("[smart_ai] smart-bridge-builder: player=%d tick=%u built %d/%d %s slab(s) from (%d,%d) dir=(%d,%d) target=%s%s (total=%d)%s%s",
              (int) myTag, tick, built, bestSpan,
              (bestBridgeType == CRoom_typeId__StoneBridge) ? "StoneBridge" : "WoodenBridge",
              bestStartX, bestStartY, bestDx, bestDy, bestReason,
              bestLavaWoodHop ? "[lava-hop]" : "", shownTotalSlabs,
              usedEarlyLavaHop ? " [N3-lava-early-hop]" : "",
              usedMixedEconomy ? " [N3-mixed-bridge]" : "");
        // Pass #14(d) + v28.0 Phase F9 (#46): Allow Imp hop-drop even when tendancySpeedLeft == 1 (so
        // dispatchPeacefulUtilityBus budgetLeft==1 never builds a burning WoodenBridge without dropping the Imp!).
        if (bestLavaWoodHop && built == bestSpan && tendancySpeedLeft >= 1) {
            int tipX = bestStartX + bestDx * (bestSpan - 1);
            int tipY = bestStartY + bestDy * (bestSpan - 1);
            dk2::CCreature *hopImp = nullptr;
            int bestImpLv = -1;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
                if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || !ic->_belongsTo((int16_t) myTag)) return true;
                if (cp->cplayer->hasThingInHand(ic->f0_tagId) || isImpCarryingCargo(ic)) return true;
                if ((ic->stateFlags & 0x00200001u) != 0 || ic->isInBattleFlag != 0
                    || ic->cstate.currentStateId == 0x4C || isSlapDropProtected(cp, ic, 100)) return true;
                if (creatureHealthPercent(ic) < 80) return true;
                if ((int) ic->level > bestImpLv) { bestImpLv = (int) ic->level; hopImp = ic; }
                return true;
            });
            if (hopImp && safeMoveCreatureToTile(cp, hopImp, (uint16_t) tipX, (uint16_t) tipY, "lava-hop-imp")) {
                recordTagCooldown(tactics->selfPreserveCooldowns, 32,
                                  tactics->selfPreserveCooldownNext, hopImp->f0_tagId, tick, true);
                if (tendancySpeedLeft > 1) --tendancySpeedLeft;
            }
        }
        return (char) std::max(0, (int) tendancySpeedLeft - 1);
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
                                                           16, bestNx, bestNy, tick);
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
                        rememberImpMove(*tactics, imp->f0_tagId, tick, true, 120);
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
        // v31.0 Wave N2-1 (Unified SSOT isHeroCapturePipelineReady): Fixes fun_4BAB20 != 3 bug (status==2
        // researching in Library is now strictly blocked; status==0 Torture-less maps cleanly allowed!).
        bool pipelineReady = isHeroCapturePipelineReady(cp, tactics, &inv);
        if (!pipelineReady) {
            if (tactics->lastHeroPipelineGateLogTick == 0u || tick < tactics->lastHeroPipelineGateLogTick
                || (tick - tactics->lastHeroPipelineGateLogTick) >= 300u) {
                tactics->lastHeroPipelineGateLogTick = tick;
                aiLog("[smart_ai] hero-harvest: player=%d tick=%u held chamber (%u,%u) prison=%d(%d/%d) tort=%d(st=%d) army=%d [N2-hero-pipeline-gate]",
                      (int) myTag, tick, (unsigned) tactics->goodHeroX, (unsigned) tactics->goodHeroY,
                      inv.prison.functionalRooms, inv.prison.used, inv.prison.capacity,
                      inv.torture.functionalRooms, (int) cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom),
                      tactics->situation.combatCount);
            }
        }
        if (tactics->goodHeroBreachAttempts < 3u
            && pipelineReady
            && tactics->situation.valid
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
                    // v31.0 Wave N2-4: Enforce maxDeviationFromGoal=10 & allowHeroBreach=true (0 far_dig >= 15t!)
                    int tagged = dispatchDigCorridorToward(cp, (int) tactics->goodHeroX, (int) tactics->goodHeroY,
                                                           6, digX, digY, fDistSq, nullptr, false, 10, true);
                    if (tagged > 0) {
                        ++tactics->heroHarvestDispatches;
                        aiLog("[smart_ai] hero-harvest: player=%d tick=%u mode=breach-chamber heroes=%d(pwr=%d,maxLv=%d) at (%u,%u) ownPwr=%d prison=%d/%d tort=%d tagged=%d at (%d,%d) (attempt=%u total=%d) [N2-hero-breach-ready]",
                              (int) myTag, tick, tactics->goodHeroCount, heroPwr, tactics->goodHeroMaxLevel,
                              (unsigned) tactics->goodHeroX, (unsigned) tactics->goodHeroY,
                              ownPower, inv.prison.used, inv.prison.capacity, inv.torture.functionalRooms,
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
    // v28.0 Phase F11 (#64): Only early-return on heartInDanger here; move hasRealCombatImpl || siegeAlarmActive
    // into Case B (guarded box) so safe unguarded IncreaseLevel/Special boxes still get grabbed during distant skirmishes!
    if (tactics->situation.heartInDanger) {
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
        if (ss.attempts >= 6u) continue;
        if (wasTagOnCooldown(tactics->specialTagCooldowns, 16, ss.tag, tick, 180u)) continue;
        uint32_t retryCd = (ss.attempts >= 3u) ? 360u : 180u;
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
                                                       16, ss.x, ss.y, tick);
            if (imp) {
                uint16_t dropX = 0, dropY = 0;
                bool foundDrop = false;
                // v28.0 Phase F11 (#64): Scan for the CLOSEST safe own border tile (adjacent to unclaimed floor)
                // within r <= 14 of the box (instead of a blind box->Heart ray that misses curved corridors and
                // drops Imps 15 tiles back at home!).
                int mapWSpec = cp->world->v_getCMapWidth_508FA0();
                int mapHSpec = cp->world->v_getCMapHeight_508FB0();
                int bestDropDistSq = INT32_MAX;
                bool bestIsBorder = false;
                static const int kSD4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                for (int dy = -14; dy <= 14; ++dy) {
                    int ty = (int) ss.y + dy;
                    if (ty < 1 || ty >= mapHSpec - 1) continue;
                    for (int dx = -14; dx <= 14; ++dx) {
                        int tx = (int) ss.x + dx;
                        if (tx < 1 || tx >= mapWSpec - 1) continue;
                        int dSq = dx * dx + dy * dy;
                        if (bestIsBorder && dSq >= bestDropDistSq) continue;
                        dk2::MyMapElement *dme = cp->world->v_getMapElem(tx, ty);
                        if (!dme || (dme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                        if (!isImpWalkableFloorOrBridge(cp->world, dme)) continue;
                        if (!dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) imp, tx, ty)) continue;
                        if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, tx, ty, 4) > 0) continue;
                        bool adjUnclaimed = false;
                        for (int od = 0; od < 4; ++od) {
                            int ax = tx + kSD4[od][0], ay = ty + kSD4[od][1];
                            if (ax < 1 || ay < 1 || ax >= mapWSpec - 1 || ay >= mapHSpec - 1) continue;
                            dk2::MyMapElement *ame = cp->world->v_getMapElem(ax, ay);
                            if (ame && (ame->_playerIdFFF & 0x0FFFu) != myTag && isImpWalkableFloorOrBridge(cp->world, ame)) {
                                adjUnclaimed = true;
                                break;
                            }
                        }
                        if ((adjUnclaimed && (!bestIsBorder || dSq < bestDropDistSq))
                            || (!bestIsBorder && dSq < bestDropDistSq)) {
                            bestIsBorder = adjUnclaimed;
                            bestDropDistSq = dSq;
                            dropX = (uint16_t) tx;
                            dropY = (uint16_t) ty;
                            foundDrop = true;
                        }
                    }
                }
                if (foundDrop && safeMoveCreatureToTile(cp, imp, dropX, dropY, "special-collect-imp")) {
                    // v29.0 Stage 2 (#6): Track real approach progress — reset attempts when genuinely closing gap!
                    int curDist = std::max(std::abs((int) dropX - (int) ss.x), std::abs((int) dropY - (int) ss.y));
                    if (curDist < (int) ss.bestApproachDist) {
                        ss.bestApproachDist = (int16_t) curDist;
                        ss.attempts = 1u;
                    } else {
                        ++ss.attempts;
                    }
                    recordTagCooldown(tactics->specialTagCooldowns, 16, tactics->specialTagCooldownNext,
                                      ss.tag, tick, true);
                    recordTagCooldown(tactics->selfPreserveCooldowns, 32, tactics->selfPreserveCooldownNext,
                                      imp->f0_tagId, tick, true);
                    rememberImpMove(*tactics, imp->f0_tagId, tick, true, 120);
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
            int digX = -1, digY = -1, fDistSq = INT32_MAX;
            int tagged = dispatchDigCorridorToward(cp, (int) ss.x, (int) ss.y, 6, digX, digY, fDistSq);
            if (tagged > 0) {
                int curDigDist = (fDistSq < INT32_MAX) ? (int) std::sqrt((double) fDistSq) : 9999;
                if (curDigDist < (int) ss.bestApproachDist) {
                    ss.bestApproachDist = (int16_t) curDigDist;
                    ss.attempts = 1u;
                } else {
                    ++ss.attempts;
                }
                recordTagCooldown(tactics->specialTagCooldowns, 16, tactics->specialTagCooldownNext,
                                  ss.tag, tick, true);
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

    // Case B: Guarded Magic Special Box — ZERO imp suicide! Hold during active battle/siege or until >= 1.2x power!
    if (hasRealCombatImpl(cp) || tactics->siegeAlarmActive) {
        return tendancySpeedLeft;
    }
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
        // v29.0 A15-16 (P1 #13): Pass Heart-connected component so special-assault always digs from our
        // main connected dungeon instead of jumping between disconnected patches across the map!
        const std::vector<uint8_t> *spHeartConn = getHeartConnectedGrid(cp);
        int digX = -1, digY = -1, fDistSq = INT32_MAX;
        int tagged = dispatchDigCorridorToward(cp, (int) ss.x, (int) ss.y, 6, digX, digY, fDistSq, spHeartConn);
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
    int lv8PlusCount = 0;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c) || c->f3C_health <= 0) continue;
        if (c->level >= 8u) ++lv8PlusCount;
        int hp = creatureHealthPercent(c);
        if (hp < 70) ++woundedTotal;
        if (c->isInBattleFlag != 0) {
            ++fightingCount;
            fightHpSum += hp;
            if (hp < 65) ++woundedInBattle;
        }
    }
    int avgFightHp = (fightingCount > 0) ? (fightHpSum / fightingCount) : 100;

    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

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
        int plGuardD5 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardD5 < 32; ++plGuardD5) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextP = other->nextIdx;
            pTag = (nextP == pTag) ? 0u : nextP;
            if (other == cp->cplayer || !cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
            for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
                if (!ec->creatureData || ec->f3C_health <= 0 || isWorker(ec)) continue;
                if ((ec->creatureData->flags & 0x4000) != 0) continue;  // skip Reaper/invulnerable
                if (ec->f0_tagId == tactics->lastKillSpecialTargetTag
                    && tick >= tactics->lastKillSpecialTargetTick
                    && (tick - tactics->lastKillSpecialTargetTick) < 240u) {
                    continue;
                }
                if (isUnconsciousBody(ec)) continue;
                if ((ec->stateFlags & 0x00200001u) != 0) continue;
                if (isEnemyHiddenOrCaptive(ec)) continue;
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

    dk2::Pos2us *sHeart = cp->cplayer->getDungeonHeartPosition();
    for (dk2::CObject *obj : ownedBoxes) {
        int urg = 0;
        uint16_t tgt = 0;
        const char *rsn = nullptr;

        // v29.0 A16-103 (Unified Special Box Optimal-Stopping Storage & Theft-Risk Model):
        //  - safelyStored: inside own Library (<=24) or Heart/Treasury/Lair (<=16), !heartInDanger, !DigDanger(r<=8)
        //  - theftThreat:  !safelyStored AND (enemy within r<=10 OR DigDanger(r<=8) OR far dHeart>26 OR no Library)
        //    (In safe rear base d<=26 with Lib>0 & enNear10==0, theftThreat==false so Imps carry box to Library!)
        bool safelyStored = false;
        int bx = (int) (obj->f16_pos.x >> 12), by = (int) (obj->f16_pos.y >> 12);
        int dBoxHeart = sHeart ? std::max(std::abs(bx - (int) sHeart->x), std::abs(by - (int) sHeart->y)) : 0;
        bool boxInDanger = isTileInDigDangerZone(*tactics, bx, by, tick, 8);
        if (sHeart && !tactics->situation.heartInDanger && !isTileInDigDangerZone(*tactics, bx, by, tick, 8)
            && cp->world->v_testCoordsInBounds_509090((uint32_t) bx, (uint32_t) by)) {
            dk2::MyMapElement *bme = cp->world->v_getMapElem(bx, by);
            if (bme && (bme->_playerIdFFF & 0x0FFFu) == myTag) {
                uint16_t bRmTag = (uint16_t) (bme->_roomIdFFF & 0x0FFFu);
                if (bRmTag != 0u && isValidRoomTag(bRmTag)) {
                    const dk2::CRoom *brm = (const dk2::CRoom *) dk2::sceneObjects[bRmTag];
                    if (brm && !brm->destroyed && !brm->beingDeleted && brm->playerId == myTag) {
                        if (brm->typeId == CRoom_typeId_Library && dBoxHeart <= 24) {
                            safelyStored = true;
                        } else if (dBoxHeart <= 16
                                   && (brm->typeId == CRoom_typeId_DungeonHeart
                                       || brm->typeId == CRoom_typeId_Treasury
                                       || brm->typeId == CRoom_typeId_unk_2)) {
                            safelyStored = true;
                        }
                    }
                }
            }
        }
        bool theftThreat = false;
        if (!safelyStored) {
            bool enNearBox = (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, bx, by, 10) > 0);
            theftThreat = (enNearBox || boxInDanger || dBoxHeart > 26 || inv.library.rooms == 0);
        }

        switch (obj->typeId) {
        case 128u:  // Class I: HealAll (100% army heal = 25k-60k mana eq; NEVER burn at >=88% HP & <2 wounded!)
            if (typeOnCooldown(128u, 240u)) break;
            if (stats.avgHpPercent >= 88 && woundedTotal < 2) break;
            if (tactics->situation.heartInDanger && (woundedTotal >= 2 || stats.avgHpPercent <= 80)) {
                urg = 1000; rsn = "heart-siege-heal";
            } else if (fightingCount >= 3 && (avgFightHp <= 65 || woundedInBattle >= 3)) {
                urg = 990; rsn = "mid-battle-heal";
            } else if (!combatNow && cp->cplayer->mana < 25000 && woundedTotal >= 5 && stats.avgHpPercent <= 68) {
                urg = 850; rsn = "post-battle-dry-heal";
            } else if (theftThreat && (woundedTotal >= 3 || stats.avgHpPercent <= 75)) {
                urg = 840; rsn = "exposed-heal-prevent";
            }
            break;
        case 127u:  // Class I: KillCreatures (instant 0-mana snipe, strictly visGrid-only!)
            if (bestSnipeTarget) {
                int snipeRaw = rawPower1v1(bestSnipeTarget->typeId, bestSnipeLevel);
                int snipeRng = rangedThreatValue(bestSnipeTarget->typeId, bestSnipeLevel);
                bool eliteSnipe = (snipeRaw >= 3000 || snipeRng >= 2000);
                if (eliteSnipe) {
                    urg = 970; tgt = bestSnipeTarget->f0_tagId; rsn = "snipe-elite-enemy";
                } else if (tactics->situation.heartInDanger && bestSnipeLevel >= 3) {
                    urg = 955; tgt = bestSnipeTarget->f0_tagId; rsn = "snipe-siege-enemy";
                } else if (tick >= 12000u && bestSnipeLevel >= 5 && bestSnipeTarget->isInBattleFlag != 0) {
                    urg = 930; tgt = bestSnipeTarget->f0_tagId; rsn = "snipe-combat-enemy";
                } else if (theftThreat && bestSnipeLevel >= 3) {
                    urg = 860; tgt = bestSnipeTarget->f0_tagId; rsn = "exposed-snipe-prevent";
                }
            }
            break;
        case 117u:  // Class I: IncreaseLevel (convex Obj6F2550 m(L)^2: Lv8->9 is 6.4x Lv2->3 + breaks Pit Lv8 cap + full Heal!)
            if (tactics->situation.heartInDanger && stats.combatCount >= 6) {
                urg = 960; rsn = "heart-defense-levelup";
            } else if (fightingCount >= 5 && stats.combatCount >= 10 && (avgFightHp <= 75 || stats.avgLevelTenths >= 40)) {
                urg = 950; rsn = "decisive-battle-levelup";
            } else if (lv8PlusCount >= 4 || (stats.combatCount >= 14 && stats.avgLevelTenths >= 55)) {
                urg = 935; rsn = "lv8-peak-levelup";
            } else if (tick >= 18000u && stats.combatCount >= 10 && stats.avgLevelTenths >= 35) {
                urg = 890; rsn = "lategame-levelup";
            } else if (theftThreat && stats.combatCount >= 8) {
                urg = 850; rsn = "exposed-levelup-prevent";
            }
            break;
        case 118u:  // Class II: RevealMap (time-discounted: fire immediately once, NEVER waste a 2nd!)
            if (!tactics->revealMapSpecialActive) {
                urg = 910; rsn = "legal-map-reveal";
            }
            break;
        case 122u:  // Class I: ManaBoost (+50,000 mana, BIN 0x004A40E6): Library-storage hold & anti-overcap!
        {
            int curMana = cp->cplayer->mana;
            int headroom = std::max(0, maxMana - curMana);
            bool hornyReady = (cp->cplayer->fun_4BAFA0(kSpellSummonHorny) == 3);
            if (tactics->situation.heartInDanger && manaPct <= 45) {
                urg = 920; rsn = "heart-siege-mana-refill";
            } else if (headroom >= 45000) {
                if ((combatNow || ctaActive) && manaPct <= 60) {
                    urg = 890; rsn = "combat-mana-refill";
                } else if (hornyReady && curMana >= 60000 && curMana < 110000) {
                    urg = 870; rsn = "horny-unlock-refill";
                } else if (theftThreat && manaPct <= 55) {
                    urg = 830; rsn = "exposed-box-refill";
                } else if (safelyStored && curMana < 20000) {
                    urg = 820; rsn = "stored-emergency-refill";
                }
            }
            break;
        }
        case 121u:  // Class II: IncreaseGold (zero Treasury overflow via realVaultCap = 16k + slabs*3k)
        {
            int realVaultCap = 16000 + inv.treasury.slabs * 3000;
            int goldRoom = realVaultCap - money;
            if (tactics->paydayTight || money < 12000
                || (money < 20000 && goldRoom >= 6000)
                || (theftThreat && goldRoom >= 5000)) {
                urg = (money < 6000 || tactics->paydayTight) ? 880 : 810;
                rsn = tactics->paydayTight ? "payday-gold-boost" : "economy-gold-boost";
            }
            break;
        }
        case 125u:  // Class III: MakeHappy (V_now == 0 when unhappyCount == 0!)
            if (typeOnCooldown(125u, 240u)) break;
            if (stats.unhappyCount >= 3
                || (stats.unhappyCount >= 1 && (combatNow || ctaActive))
                || (stats.unhappyCount >= 2 && tactics->paydayTight)) {
                urg = 850; rsn = "restore-morale";
            }
            break;
        case 124u:  // Class II: ReceiveImps (immediate tempo gain; hold in Library ONLY if already at maxImps cap!)
            if (stats.impCount <= std::max(4, (int) cp->maximumImps - 2) || stats.impCount < 12) {
                urg = 840; rsn = "reinforce-imps";
            }
            break;
        case 119u:  // Class II: MakeSafe (fortify entire base after core rooms carved — saves 10k-30k imp-ticks!)
            if (typeOnCooldown(119u, 2400u)) break;
            if (stats.dungeonArea >= 120 || tick >= 2400u || contacts > 0 || theftThreat) {
                urg = 795; rsn = "fortify-dungeon-walls";
            }
            break;
        case 120u:  // Class III: WeakenWalls (strictly during push/breach — direct synergy with A16-99!)
            if (typeOnCooldown(120u, 2400u)) break;
            if (contacts > 0 && (ctaActive || tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage)) {
                urg = 785; rsn = "breach-enemy-walls";
            }
            break;
        case 123u:  // Class III: StunImps (strictly during live combat / CTA push — removed idle tick>=3000!)
            if (typeOnCooldown(123u, 600u)) break;
            if (contacts > 0 && (combatNow || ctaActive)) {
                urg = 775; rsn = "disrupt-enemy-imps";
            }
            break;
        case 126u:  // Class III: MakeUnhappy (strictly during live combat / CTA push — removed idle tick>=3600!)
            if (typeOnCooldown(126u, 600u)) break;
            if (contacts > 0 && (combatNow || ctaActive)) {
                urg = 765; rsn = "sabotage-enemy-morale";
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
    int plGuardD6 = 0;
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardD6 < 32; ++plGuardD6) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        uint16_t nextP = other->nextIdx;
        pTag = (nextP == pTag) ? 0u : nextP;
        if (other == cp->cplayer || !cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
        for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
            if (!ec->creatureData || ec->f3C_health <= 0 || isWorker(ec)) continue;
            if (isUnconsciousBody(ec)) continue;
            if ((ec->stateFlags & 0x00200001u) != 0 || ec->turncoatTimer != 0 || isEnemyHiddenOrCaptive(ec)) continue;
            // v30.0 E3-5 (S5-06): Never blow up own StoneBridge under lava-immune Salamanders(11)/Furnace(39)
            // or flying Fireflies(12)/EliteFireflies(32)/Fairies(20) — 0 lava damage, 360t self-ban!
            if (isCreatureImmuneToInferno(ec) || ec->typeId == 11u || ec->typeId == 39u
                || ec->typeId == 12u || ec->typeId == 32u || ec->typeId == 20u) continue;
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
                        // v28.0 Phase F11 (#66): Remove self-sabotaging bridge-army-cutoff completely and add
                        // strict local farSideOwn == 0 + active offensive CTA check for bridge-lava-drop so we
                        // NEVER strand our own army across lava!
                        int bcx = (int) room->centrePos.x;
                        int bcy = (int) room->centrePos.y;
                        int bridgeHeartDistSq = (bcx - (int) heart->x) * (bcx - (int) heart->x)
                                                + (bcy - (int) heart->y) * (bcy - (int) heart->y);
                        bool ownOnFarShore = false;
                        for (const OwnUnitPt &ou : ownUnits) {
                            int dBridge = std::max(std::abs(ou.x - bcx), std::abs(ou.y - bcy));
                            if (dBridge > 18) continue;
                            int uHeartDistSq = (ou.x - (int) heart->x) * (ou.x - (int) heart->x)
                                               + (ou.y - (int) heart->y) * (ou.y - (int) heart->y);
                            if (uHeartDistSq > bridgeHeartDistSq + 16) {
                                ownOnFarShore = true;
                                break;
                            }
                        }
                        if (!ownOnFarShore && (cp->flags & MCPF_CallToArmsInUse) != 0 && !tactics->fairCtaIsDefense) {
                            int ctaTx = (int) (cp->callToArmsPos.x >> 12);
                            int ctaTy = (int) (cp->callToArmsPos.y >> 12);
                            int ctaHeartDistSq = (ctaTx - (int) heart->x) * (ctaTx - (int) heart->x)
                                                 + (ctaTy - (int) heart->y) * (ctaTy - (int) heart->y);
                            if (ctaHeartDistSq > bridgeHeartDistSq) {
                                ownOnFarShore = true;
                            }
                        }
                        if (!ownOnFarShore && (onBridgeCnt >= 2 || (onBridgeCnt >= 1 && onBridgeMaxLv >= 4))) {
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

