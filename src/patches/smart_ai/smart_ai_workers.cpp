#include "smart_ai_internal.h"

using namespace patch::smart_ai::detail;

bool patch::smart_ai::smartRoleMicro() {
    return o_smart_role_micro.get();
}

int patch::smart_ai::roleMicroIntervalTicks() {
    return std::clamp(o_role_micro_interval_ticks.get(), 30, 6000);
}

int patch::smart_ai::roleMicroMaxMoves() {
    return std::clamp(o_role_micro_max_moves.get(), 1, 4);
}

int patch::smart_ai::roleMicroCreatureCooldownTicks() {
    return std::clamp(o_role_micro_creature_cooldown_ticks.get(), 60, 12000);
}

bool patch::smart_ai::templeManaMicro() {
    return o_temple_mana_micro.get();
}

int patch::smart_ai::templeManaBelowPercent() {
    return std::clamp(o_temple_mana_below_percent.get(), 10, 90);
}

int patch::smart_ai::templeMaxPrayers() {
    return std::clamp(o_temple_max_prayers.get(), 0, 8);
}

char patch::smart_ai::tickSmartRoleMicro(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartRoleMicro()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.roleMicroInitLogged) {
        g_aiState.roleMicroInitLogged = true;
        aiLog("[smart_ai] smart-role-micro enabled: jobTable=mcd4_1(+0x628,job=3) prayMana=f6A2(+0x6A2) | "
              "interval=%d maxMoves=%d creatureCd=%d templeMana=%d below=%d%% maxPrayers=%d",
              roleMicroIntervalTicks(), roleMicroMaxMoves(), roleMicroCreatureCooldownTicks(),
              (int) templeManaMicro(), templeManaBelowPercent(), templeMaxPrayers());
    }

    bool inCombatOrCta = hasRealCombatImpl(cp) || (cp->flags & MCPF_CallToArmsInUse) != 0;
    // v17.2 Self-Play Audit Fix: Never starve Library research of Heal during border skirmishes!
    // If Heal is still unresearched and Heart is safe (< 2 researchers), allow library-only role-micro
    // for idle/safe Warlocks even while border skirmishes are active.
    bool emergencyHealResearchOnly = false;
    bool emergencyWorkshopOnly = false;
    int activeResearchers = countActiveResearchers(cp->cplayer);
    if (inCombatOrCta) {
        bool zeroRes = (activeResearchers == 0);
        bool needHealRes = !tactics->situation.heartInDanger
                           && (zeroRes || (cp->flags & MCPF_CallToArmsInUse) == 0)
                           && isSpellPendingResearch(cp, kSpellHeal)
                           && playerHasPendingResearch(cp)
                           && activeResearchers < (zeroRes ? 1 : 2);
        // v19.7 + v26.0 + v27.0 Anti-Veteran: Keep 2-3 safe rear Warlocks researching whenever pend > 0
        // and free bookcases exist, AND keep 1-2 Workshop Crafters active whenever mfgQueue > 0
        // (eliminates Tech=4 stall & workshop-idle-backlog mfg=0 q=7!).
        int researchedNow = (int) cp->cplayer->statictics.numberOfThingsResearched;
        int wantResearchers = (researchedNow < 6) ? 3 : 2;
        int minArmyForMidgameTech = (researchedNow <= 4) ? 4 : 6;
        bool needMidgameTech = !tactics->situation.heartInDanger
                               && activeResearchers < wantResearchers
                               && (cp->flags & MCPF_CallToArmsInUse) == 0
                               && playerHasPendingResearch(cp)
                               && hasFreeLibraryBookcaseSlotCached(cp)
                               && countLivingCombatCreatures(cp) >= minArmyForMidgameTech;
        int mfgQNow = (int) cp->cplayer->manufactures.numberOfUsedItems;
        int wantCrafters = (mfgQNow >= 3) ? 2 : 1;
        bool needRearWorkshop = !tactics->situation.heartInDanger
                                && (cp->flags & MCPF_CallToArmsInUse) == 0
                                && mfgQNow > 0
                                && countActiveCrafters(cp->cplayer) < wantCrafters
                                && countLivingCombatCreatures(cp) >= 5;
        if (!needHealRes && !needMidgameTech && !needRearWorkshop) {
            return tendancySpeedLeft;
        }
        emergencyHealResearchOnly = true;
        emergencyWorkshopOnly = needRearWorkshop;
    }
    bool endgameEco = smartEndgameEconomy();
    if (endgameEco && !g_aiState.endgameEconomyInitLogged) {
        g_aiState.endgameEconomyInitLogged = true;
        aiLog("[smart_ai] smart-endgame-economy enabled: research/workshop pull, Torture/Temple unblock, Imp workload floor & stalled dig recovery");
    }

    int interval = roleMicroIntervalTicks();
    int curMfgQ = (int) cp->cplayer->manufactures.numberOfUsedItems;
    int curCrafters = countActiveCrafters(cp->cplayer);
    if ((smartWorkshopBudgetGuard() || smartLibraryGrowth())
        && !tactics->situation.heartInDanger
        && ((playerHasPendingResearch(cp) && activeResearchers < 2)
            || (curMfgQ > 0 && curCrafters < (curMfgQ >= 3 ? 2 : 1)))) {
        interval = std::min(interval, 40);
    }
    if (tactics->roleMicroAttempted && tick >= tactics->lastRoleMicroTick
        && (int32_t) (tick - tactics->lastRoleMicroTick) < interval) {
        return tendancySpeedLeft;
    }
    tactics->roleMicroAttempted = true;
    tactics->lastRoleMicroTick = tick;

    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));

    dk2::CRoom *libraries[16] = {};
    int libraryCount = 0;
    dk2::CRoom *temples[16] = {};
    int templeCount = 0;
    dk2::CRoom *workshops[16] = {};
    int workshopCount = 0;

    uint16_t roomTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(roomTag); ++guard) {
        dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
        uint16_t nextTag = room->playerRoomListNodeY;
        if (!room->destroyed && !room->beingDeleted && room->functional != 0
            && room->playerId == cp->cplayer->f0_tagId) {
            // v27.0 Live-Spectator Fix: For rear Temple & Library, only block if a combat hotPoint is
            // ACTUALLY close (r <= 6) instead of blocking all Temple mana prayer during distant hallway fights!
            bool roomSafe = false;
            if ((room->typeId == CRoom_typeId_Temple || room->typeId == CRoom_typeId_Library)
                && !tactics->situation.heartInDanger) {
                roomSafe = !isTileNearAnyHotPoint(room->centrePos.x, room->centrePos.y, hotPoints, hotCount, 6);
            } else {
                roomSafe = isRoomSafeForNonCombat(cp, room, hotPoints, hotCount, tick);
            }
            if (!roomSafe) {
                if (nextTag == roomTag) break;
                roomTag = nextTag;
                continue;
            }
            if (room->typeId == CRoom_typeId_Library && libraryCount < 16) {
                libraries[libraryCount++] = room;
            } else if (room->typeId == CRoom_typeId_Temple && templeCount < 16) {
                temples[templeCount++] = room;
            } else if (room->typeId == CRoom_typeId_Workshop && workshopCount < 16) {
                workshops[workshopCount++] = room;
            }
        }
        if (nextTag == roomTag) break;
        roomTag = nextTag;
    }

    if (libraryCount == 0 && templeCount == 0 && (!smartDoctrinePlanner() || workshopCount == 0)) {
        return tendancySpeedLeft;
    }

    dk2::CRoom *freeLibrary = nullptr;
    for (int i = 0; i < libraryCount; ++i) {
        if (roomHasFreeSpot(libraries[i]) && roomHasFreeBookcaseSlot(cp->world, libraries[i])) {
            freeLibrary = libraries[i];
            break;
        }
    }

    dk2::CRoom *freeTemple = nullptr;
    for (int i = 0; i < templeCount; ++i) {
        if (roomHasFreeSpot(temples[i])) {
            freeTemple = temples[i];
            break;
        }
    }

    dk2::CRoom *freeWorkshop = nullptr;
    for (int i = 0; i < workshopCount; ++i) {
        if (roomHasFreeSpot(workshops[i])) {
            freeWorkshop = workshops[i];
            break;
        }
    }

    auto isCommonEligible = [&](dk2::CCreature *c, uint32_t cdTicks, bool relaxDropCd = false,
                                bool allowDroppedJob = false, bool allowProtectedResearcher = false) -> bool {
        if (!c || !c->creatureData) return false;
        if (!isLivingCombatCreature(c)) return false;
        if ((c->creatureData->flags & 0x4000) != 0) return false;
        if (!c->_belongsTo(cp->cplayer->f0_tagId)) return false;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) return false;
        if (c->isInBattleFlag != 0) return false;
        uint32_t dropLimit = relaxDropCd ? 150u : 300u;
        if (tick > 300u && c->lastDroppedCounter <= dropLimit) return false;
        if (c->cstate.droppedToDoJobId != 0 && !(allowDroppedJob && c->lastDroppedCounter > 240u)) return false;
        if ((c->stateFlags & 0x00208001u) != 0) return false;
        if (c->cstate.currentStateId == 0x4C
            || c->cstate.currentStateId == 0xC5
            || c->cstate.currentStateId == 51
            || c->cstate.currentStateId == 52
            || c->cstate.currentStateId == 193
            || isUnconsciousBody(c)) {
            return false;
        }
        if (c->fun_48F350()) return false;
        if (c->fun_4888C0_checkState()) return false;
        if (!c->fun_45A6D0(0)) return false;
        int job = c->cstate.fun_478050();
        if (job == 13 || job == 16 || job == 22) return false;
        if (isWoundedRecoveryActive(cp, c)) return false;
        if (!allowProtectedResearcher && isProtectedResearcher(cp, c)) return false;
        if (wasTagOnCooldown(tactics->roleMicroCooldowns,
                             (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                             c->f0_tagId, tick, cdTicks)) {
            return false;
        }
        return true;
    };

    int maxMoves = std::min<int>(roleMicroMaxMoves(), (int) tendancySpeedLeft);
    int movesDone = 0;
    uint32_t creatureCd = (uint32_t) roleMicroCreatureCooldownTicks();
    bool pendingResearch = playerHasPendingResearch(cp);

    // v15.2/v24.6 + v26.0 (#19 + Wave 4H-B #9): Sync desiredResearchers with pendingResearch so
    // Library NEVER sits at rsch=0 for 15 minutes when 1-2 Warlocks exist & Chicken/Turncoat/Horny remain!
    bool healPending = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 2);
    bool boltPending = (cp->cplayer->fun_4BAFA0(kSpellThunderbolt) == 2);
    bool infernoPending = pendingResearch && (cp->cplayer->fun_4BAFA0(kSpellInferno) == 2);
    bool midSpellsPending = pendingResearch
                            && (cp->cplayer->fun_4BAFA0(kSpellChicken) == 2
                                || cp->cplayer->fun_4BAFA0(kSpellTurncoat) == 2
                                || cp->cplayer->fun_4BAFA0(kSpellSummonHorny) == 2
                                || cp->cplayer->fun_4BAFA0(kSpellCreateGold) == 2
                                || cp->cplayer->fun_4BAFA0(kSpellTremor) == 2);
    bool stoneBridgePendingIsland = (tactics->passport.computed && tactics->passport.isIslandMap
                                     && tactics->passport.hasLava
                                     && cp->cplayer->fun_4BAB20(CRoom_typeId__StoneBridge) == 2);
    bool fullCoreSpellsRole = (!healPending && !boltPending && !infernoPending && !midSpellsPending
                               && !stoneBridgePendingIsland);
    int desiredResearchers = (infernoPending || midSpellsPending || stoneBridgePendingIsland) ? 3 : 2;
    // v27.0 Balanced Research & Training Priority: Once a usable CombatPit (>=12 slabs) exists,
    // cap Library researchers at 2 so Research and Arena Training share casters at equal 50/50 priority!
    if (desiredResearchers > 2) {
        dk2::CRoom *pitChk = nullptr;
        if (cp->cplayer->findRoomOfType(CRoom_typeId_CombatPit, &pitChk) != 0
            && pitChk && !pitChk->destroyed && !pitChk->beingDeleted && pitChk->size >= 12u) {
            desiredResearchers = 2;
        }
    }
    if (fullCoreSpellsRole) {
        int totalCastersRole = 0;
        for (dk2::CCreature *rc : safeOwnedCreatures(cp->cplayer)) {
            if (isLivingCombatCreature(rc) && creatureHasJob(rc, kJobResearch)) ++totalCastersRole;
        }
        desiredResearchers = (totalCastersRole >= 1 && pendingResearch) ? 1 : 0;
    }
    bool needLibraryBoost = (endgameEco || smartLibraryGrowth()) && pendingResearch
                            && activeResearchers < desiredResearchers;
    bool needWorkshopBoost = endgameEco && cp->cplayer->manufactures.numberOfUsedItems > 0
                             && cp->cplayer->numberOfManufacturingCreatures == 0;
    bool wantWorkshopStaff = (smartDoctrinePlanner() || endgameEco) && freeWorkshop != nullptr
                             && (cp->cplayer->manufactures.numberOfUsedItems > 0
                                 || tactics->activeDoctrine == PlayerTactics::Doctrine::FortifiedEngineer);
    bool prioritizeWorkshopFirst = freeWorkshop != nullptr
                                   && ((needWorkshopBoost
                                        && (activeResearchers >= 2
                                            || (activeResearchers >= 1 && tactics->lastRoleMicroWasLibrary)
                                            || !pendingResearch
                                            || freeLibrary == nullptr))
                                       || (wantWorkshopStaff
                                           && cp->cplayer->manufactures.numberOfUsedItems >= 2
                                           && cp->cplayer->numberOfManufacturingCreatures < 2
                                           && activeResearchers >= 2
                                           && tactics->lastRoleMicroWasLibrary));
    bool warlockSyn = arenaWarlockResearchSynergy();
    int libraryBudget = maxMoves;
    int workshopBudget = maxMoves;
    if (smartArenaFirstEconomy() || endgameEco) {
        if (wantWorkshopStaff && pendingResearch && freeLibrary != nullptr) {
            if (tendancySpeedLeft >= 2 && (needWorkshopBoost || maxMoves >= 2)) {
                libraryBudget = std::max(1, maxMoves);
                workshopBudget = 1;
                maxMoves = libraryBudget + workshopBudget;
            }
        }
    }
    int libMovesDone = 0;
    int wkspMovesDone = 0;

    auto runLibraryPhase = [&]() {
        while (movesDone < maxMoves && libMovesDone < libraryBudget
               && tendancySpeedLeft > 0 && pendingResearch && freeLibrary != nullptr) {
            if (fullCoreSpellsRole && activeResearchers >= desiredResearchers) break;
            // v26.0 Wave 4C (#23): Stop dropping Warlocks into 100% physically full Library shelves (120x waste)!
            if (!hasFreeLibraryBookcaseSlotCached(cp)) break;
            dk2::CCreature *bestResearcher = nullptr;
            int bestScore = INT32_MIN;

            bool needUrgentHealRes = (healPending && activeResearchers < 2);
            bool libraryFullyIdle = (needLibraryBoost && activeResearchers == 0);
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                bool allowDroppedRes = (needUrgentHealRes || libraryFullyIdle) && creatureHasJob(c, kJobResearch);
                if (!isCommonEligible(c, creatureCd, needLibraryBoost || needUrgentHealRes, allowDroppedRes, true)) continue;
                if (!creatureHasJob(c, kJobResearch)) continue;
                int hp = creatureHealthPercent(c);
                // v23.3: Break pre-Heal low-HP Warlock deadlock (e.g. 43% HP Warlock with 100% mana & fight=0!).
                int minLibHp = (needUrgentHealRes && !hasRealCombatImpl(cp)) ? 30 : 50;
                if (hp <= minLibHp) continue;

                bool isIdle = (c->cstate.sub_478A20() == 5);
                bool pullTrained = needLibraryBoost
                                   || (smartDoctrinePlanner()
                                       && (tactics->activeDoctrine != PlayerTactics::Doctrine::EarlyPressure
                                           || (int) c->level >= 3));
                if (isValidRoomTag(c->roomId)) {
                    const dk2::CRoom *curRoom = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                    if (curRoom && curRoom->typeId == CRoom_typeId_Library) continue;
                    if (warlockSyn && curRoom && curRoom->typeId == kRoomCombatPit
                        && isWarlockCreature(c) && (int) c->level < 4
                        && !needLibraryBoost && activeResearchers >= 1) {
                        continue;
                    }
                    if (curRoom && (curRoom->typeId == kRoomTraining || curRoom->typeId == kRoomCombatPit)
                        && !isIdle && !pullTrained) {
                        continue;
                    }
                }
                // Audit Fix (3.3): When >=1 researcher is already researching AND a usable CombatPit (>=12 slabs)
                // exists, don't tug-of-war Lv 1-3 Warlocks out of the Arena rotation back into Library!
                if (activeResearchers >= 1 && isWarlockCreature(c) && (int) c->level <= 3
                    && !healPending) {
                    dk2::CRoom *pitChkR = nullptr;
                    if (cp->cplayer->findRoomOfType(CRoom_typeId_CombatPit, &pitChkR) != 0
                        && pitChkR && !pitChkR->destroyed && !pitChkR->beingDeleted && pitChkR->size >= 12u) {
                        continue;
                    }
                }

                int score = (isIdle ? 1000 : 0) + (int) c->level * 50 + hp;
                if (isHeroWizard(c)) {
                    score += 350;  // v22.6: Converted Wizards research faster than Warlocks!
                }
                if (c->typeId == 34 /*Almeric*/) {
                    score += 650;  // v24.2: Almeric researches 3.6x faster than normal Warlocks!
                }
                if (warlockSyn && isWarlockCreature(c) && (int) c->level >= 4) {
                    score += 300;
                }
                // v28.0 Phase E (E3): Prioritize Warlocks over Lv 1-2 Maidens in Library so Maidens train in CombatPit!
                if (isWarlockCreature(c)) score += 180;
                if (c->typeId == 45u /*Maiden*/ && c->level <= 2) score -= 160;
                if (!bestResearcher || score > bestScore) {
                    bestResearcher = c;
                    bestScore = score;
                }
            }

            if (!bestResearcher) break;

            dk2::CRoom *targetLib = nullptr;
            for (int i = 0; i < libraryCount; ++i) {
                if (roomHasFreeSpot(libraries[i])) {
                    targetLib = libraries[i];
                    break;
                }
            }
            if (!targetLib) break;

            uint16_t dropX = 0;
            uint16_t dropY = 0;
            if (!findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, bestResearcher, targetLib,
                                       dropX, dropY)) {
                break;
            }

            int hp = creatureHealthPercent(bestResearcher);
            bool moved = safeMoveCreatureToTile(cp, bestResearcher, dropX, dropY, "role-micro-library");
            recordTagCooldown(tactics->roleMicroCooldowns,
                              (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                              tactics->roleMicroCooldownNext,
                              bestResearcher->f0_tagId, tick, moved);
            if (!moved) break;

            ++movesDone;
            ++libMovesDone;
            --tendancySpeedLeft;
            tactics->lastRoleMicroWasLibrary = true;
            recordFocusAction(*tactics, PlayerTactics::FocusKind::Research, tick);
            aiLog("[smart_ai] role-micro: library player=%d tick=%u tag=%d lvl=%d hp=%d%% -> Library(roomTag=%u) at %u,%u",
                  cp->cplayer->f0_tagId, tick, bestResearcher->f0_tagId, (int) bestResearcher->level,
                  hp, (unsigned) targetLib->f0_tagId, (unsigned) dropX, (unsigned) dropY);
        }
    };

    auto runWorkshopPhase = [&]() {
        if (emergencyHealResearchOnly && !emergencyWorkshopOnly) return;
        int wkspCap = emergencyWorkshopOnly ? 1 : workshopBudget;
        while (movesDone < maxMoves && wkspMovesDone < wkspCap
               && tendancySpeedLeft > 0 && wantWorkshopStaff) {
            dk2::CCreature *bestCrafter = nullptr;
            int bestScore = INT32_MIN;

            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (emergencyWorkshopOnly && !isWorkshopSpecialist(c) && !isBileDemonCreature(c)) continue;
                bool allowPulledCrafter = needWorkshopBoost
                                          && (isWorkshopSpecialist(c) || creatureHasJob(c, kJobManufacture));
                if (!isCommonEligible(c, creatureCd, needWorkshopBoost, allowPulledCrafter)) continue;
                bool canCraft = creatureHasJob(c, kJobManufacture)
                                || (needWorkshopBoost && c->creatureData->level1ProductionSpeed > 0);
                if (!canCraft) continue;
                int hp = creatureHealthPercent(c);
                if (hp <= 50) continue;

                bool isIdle = (c->cstate.sub_478A20() == 5);
                if (isValidRoomTag(c->roomId)) {
                    const dk2::CRoom *curRoom = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                    if (curRoom && curRoom->typeId == CRoom_typeId_Workshop) continue;
                    if (curRoom && curRoom->typeId == CRoom_typeId_Library && pendingResearch) continue;
                    if (curRoom && (curRoom->typeId == kRoomTraining || curRoom->typeId == kRoomCombatPit)
                        && !isIdle && !needWorkshopBoost
                        && tactics->activeDoctrine != PlayerTactics::Doctrine::FortifiedEngineer) {
                        continue;
                    }
                }

                int prodSpeed = (int) c->creatureData->level1ProductionSpeed;
                int score = (isIdle ? 1000 : 0) + prodSpeed * 20 + (int) c->level * 30 + hp;
                if (isWorkshopSpecialist(c)) score += 250;
                if (c->typeId == 35 /*Knud*/) score += 500;  // v24.2: Knud crafts 2.5x faster than normal Trolls!
                if (isBileDemonCreature(c)) score += 180;
                if (!bestCrafter || score > bestScore) {
                    bestCrafter = c;
                    bestScore = score;
                }
            }

            if (!bestCrafter) break;

            dk2::CRoom *targetWorkshop = nullptr;
            for (int i = 0; i < workshopCount; ++i) {
                if (roomHasFreeSpot(workshops[i])) {
                    targetWorkshop = workshops[i];
                    break;
                }
            }
            if (!targetWorkshop) break;

            uint16_t dropX = 0;
            uint16_t dropY = 0;
            if (!findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, bestCrafter, targetWorkshop,
                                       dropX, dropY)) {
                break;
            }

            int hp = creatureHealthPercent(bestCrafter);
            bool moved = safeMoveCreatureToTile(cp, bestCrafter, dropX, dropY, "role-micro-workshop");
            recordTagCooldown(tactics->roleMicroCooldowns,
                              (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                              tactics->roleMicroCooldownNext,
                              bestCrafter->f0_tagId, tick, moved);
            if (!moved) break;

            ++movesDone;
            ++wkspMovesDone;
            --tendancySpeedLeft;
            tactics->lastRoleMicroWasLibrary = false;
            recordFocusAction(*tactics, PlayerTactics::FocusKind::Economy, tick);
            aiLog("[smart_ai] role-micro: workshop player=%d tick=%u tag=%d lvl=%d prodSpd=%u hp=%d%% -> Workshop(roomTag=%u) at %u,%u",
                  cp->cplayer->f0_tagId, tick, bestCrafter->f0_tagId, (int) bestCrafter->level,
                  (unsigned) bestCrafter->creatureData->level1ProductionSpeed,
                  hp, (unsigned) targetWorkshop->f0_tagId, (unsigned) dropX, (unsigned) dropY);
        }
    };

    if (prioritizeWorkshopFirst) {
        runWorkshopPhase();
        runLibraryPhase();
    } else {
        runLibraryPhase();
        runWorkshopPhase();
    }

    // v26.0: Temple (4x4 -> 5x5) & Hatchery (4x4 -> 5x5 for Bile Demons & Bloz(41)) expansions are now
    // unified inside tickRoomGeometryRepair() using strict atomic full-side rectangular expansion +
    // v_sub_509280 + !isProtectedChokeWall (eliminates greedy 1-slab stubs & preserves clean 5x5 Elite squares!).

    // Phase 2: Send mana-generating creatures (f6A2 > 0) when mana is low, OR angry minions (anger.state > 0)
    // to calm down in the Temple (v16.0 Phase 3 — prevents strikes & desertion!).
    bool wantTempleMana = templeManaMicro() && templeMaxPrayers() > 0 && isTempleManaRecoveryActive(cp, false);
    bool wantTempleCalm = (freeTemple != nullptr && !hasRealCombatImpl(cp));
    if (movesDone < maxMoves && tendancySpeedLeft > 0 && freeTemple != nullptr
        && (wantTempleMana || wantTempleCalm)) {
        int prayingNow = 0;
        forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
            if (!isLivingCombatCreature(c) || !c->_belongsTo(cp->cplayer->f0_tagId)) return true;
            if (isValidRoomTag(c->roomId)) {
                const dk2::CRoom *r = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                if (r && r->typeId == CRoom_typeId_Temple) {
                    ++prayingNow;
                }
            }
            return true;
        });

        bool isDarkTemplarPray = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::DarkTemplar);
        int maxPrayers = std::max(1, templeMaxPrayers()) + (isDarkTemplarPray ? 2 : 0);
        while (movesDone < maxMoves && tendancySpeedLeft > 0 && prayingNow < maxPrayers) {
            dk2::CCreature *bestPrayer = nullptr;
            int bestScore = INT32_MIN;
            int bestPrayMana = 0;

            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
                if (!isCommonEligible(c, creatureCd)) return true;
                int prayMana = creaturePrayerMana(c);
                bool isAngry = (c->cstate.anger.state > 0);
                if (!(wantTempleMana && prayMana > 0) && !(wantTempleCalm && isAngry)) return true;
                int hp = creatureHealthPercent(c);
                if (hp <= 40) return true;

                bool isIdle = (c->cstate.sub_478A20() == 5);
                if (isValidRoomTag(c->roomId)) {
                    const dk2::CRoom *curRoom = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                    if (curRoom && curRoom->typeId == CRoom_typeId_Temple) return true;
                    if (curRoom && curRoom->typeId == CRoom_typeId_Library && pendingResearch && !isAngry) return true;
                    if (curRoom && (curRoom->typeId == kRoomTraining || curRoom->typeId == kRoomCombatPit) && !isIdle && !isAngry) {
                        return true;
                    }
                }

                int score = (isIdle ? 500 : 0) + (isAngry ? 600 : 0) + prayMana * 10 + (int) c->level * 20;
                if (isHeroMonk(c)) {
                    score += 320;  // v22.6: Converted Monks generate huge mana & stay Happy in Temple!
                }
                if (isDarkTemplarPray && prayMana > 0 && (c->level >= 8 || isDarkAngelCreature(c))) {
                    score += 240;  // v29.0 A8-2: DarkTemplar Lv8+ graduates & Dark Angels fuel Prayer Mana Engine!
                }
                if (!bestPrayer || score > bestScore) {
                    bestPrayer = c;
                    bestScore = score;
                    bestPrayMana = prayMana;
                }
                return true;
            });

            if (!bestPrayer) break;

            dk2::CRoom *targetTemple = nullptr;
            for (int i = 0; i < templeCount; ++i) {
                if (roomHasFreeSpot(temples[i])) {
                    targetTemple = temples[i];
                    break;
                }
            }
            if (!targetTemple) break;

            uint16_t dropX = 0;
            uint16_t dropY = 0;
            if (!findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, bestPrayer, targetTemple,
                                       dropX, dropY)) {
                break;
            }

            bool moved = safeMoveCreatureToTile(cp, bestPrayer, dropX, dropY, "role-micro-temple");
            recordTagCooldown(tactics->roleMicroCooldowns,
                              (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                              tactics->roleMicroCooldownNext,
                              bestPrayer->f0_tagId, tick, moved);
            if (!moved) break;

            ++movesDone;
            ++prayingNow;
            --tendancySpeedLeft;
            recordFocusAction(*tactics, PlayerTactics::FocusKind::Research, tick);
            aiLog("[smart_ai] role-micro: temple-pray player=%d tick=%u tag=%d lvl=%d prayMana=%d "
                  "praying=%d/%d mana=%d/%d netMana=%d -> Temple(roomTag=%u) at %u,%u",
                  cp->cplayer->f0_tagId, tick, bestPrayer->f0_tagId, (int) bestPrayer->level,
                  bestPrayMana, prayingNow, maxPrayers, cp->cplayer->mana, cp->cplayer->maxMana,
                  playerNetManaPerSecond(cp), (unsigned) targetTemple->f0_tagId,
                  (unsigned) dropX, (unsigned) dropY);
        }
    }

    // v28.0 Phase B (B5): Staff free Guard Post with an idle Dark Elf (type=6) for long fog-of-war vision & sniper fire!
    if (movesDone < maxMoves && tendancySpeedLeft > 0 && !hasRealCombatImpl(cp)) {
        dk2::CRoom *freeGuard = nullptr;
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *r) {
            if (!freeGuard && r && r->typeId == CRoom_typeId_GuardPost && r->functional != 0 && roomHasFreeSpot(r)) {
                freeGuard = r;
            }
        });
        if (freeGuard) {
            dk2::CCreature *bestElf = nullptr;
            int bestElfSc = INT32_MIN;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
                if (!isCommonEligible(c, creatureCd)) return true;
                if (c->typeId != 6u /*DarkElf*/) return true;
                if (creatureHealthPercent(c) < 75) return true;
                if (isValidRoomTag(c->roomId)) {
                    const dk2::CRoom *curRm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                    if (curRm && (curRm->typeId == CRoom_typeId_GuardPost || curRm->typeId == kRoomCombatPit
                                  || curRm->typeId == kRoomTraining)) return true;
                }
                int sc = (c->cstate.sub_478A20() == 5 ? 300 : 0) + (int) c->level * 25;
                if (sc > bestElfSc) { bestElfSc = sc; bestElf = c; }
                return true;
            });
            uint16_t gx = 0, gy = 0;
            if (bestElf && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, bestElf, freeGuard, gx, gy)
                && safeMoveCreatureToTile(cp, bestElf, gx, gy, "role-micro-guard-elf")) {
                recordTagCooldown(tactics->roleMicroCooldowns,
                                  (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                                  tactics->roleMicroCooldownNext, bestElf->f0_tagId, tick, true);
                ++movesDone;
                --tendancySpeedLeft;
                aiLog("[smart_ai] role-micro: guard-elf player=%d tick=%u tag=%d lvl=%d -> GuardPost(%u,%u)",
                      (int) cp->cplayer->f0_tagId, tick, (int) bestElf->f0_tagId, (int) bestElf->level,
                      (unsigned) gx, (unsigned) gy);
            }
        }
    }

    return tendancySpeedLeft;
}

char patch::smart_ai::tickSmartRosterCulling(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartRosterCulling()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (!tactics->rosterCullInitLogged) {
        tactics->rosterCullInitLogged = true;
        aiLog("[smart_ai] smart-roster-culling enabled: peacetime Portal sculpting of weak lvl 1-2 fillers at cap");
    }

    // v28.0 Phase F1 (#5): Allow instant trash dismissal (Goblin 7 / Firefly 12 Lv<=3, strictly non-battle)
    // even while distant Call to Arms is active — while keeping Temple sacrifices & general culling strictly !ctaActive!
    bool ctaActive = ((cp->flags & MCPF_CallToArmsInUse) != 0);
    if (tactics->situation.heartInDanger) return tendancySpeedLeft;
    bool earlySculpt = smartEarlyRosterSculpt();
    int maxCullTotal = earlySculpt ? 64 : 20;
    int maxCap = (cp->cplayer->maxCreatures > 0) ? (int) cp->cplayer->maxCreatures : 15;
    RoomInventory inv;
    collectRoomInventory(cp, inv);
    bool eliteTechOnline = (inv.combatPit.functionalRooms > 0
                            && (inv.torture.functionalRooms > 0 || inv.workshop.functionalRooms > 0
                                || inv.temple.functionalRooms > 0));

    // v24.0 Pro Temple Sacrifices (100% fair, verified DK2 1.7 official recipes):
    // 1) 2x Salamander(11) -> Dark Mistress!   2) 2x Rogue(24) -> Salamander!
    // 3) 2x Dark Elf(6)    -> Troll (when Workshop has 0 crafters)!
    // 4) 1x Guard(25) + 1x Dark Mistress(4) -> Black Knight (when >= 2 Mistresses)!
    // v28.0 Phase F8 (#39): Require tendancySpeedLeft >= 2 (drops 2 creatures!), find functional Temple >= 9
    // across ALL owned Temples (not single findRoomOfType!), never sacrifice Salamanders on Lava maps,
    // and increment pendingPortalDismissals by +1 (net -1 portal slot: 2 sacrificed -> 1 summoned)!
    if (!ctaActive && tendancySpeedLeft >= 2 && inv.temple.rooms > 0
        && (tactics->lastTempleSacrificeTick == 0u || tick < tactics->lastTempleSacrificeTick
            || (tick - tactics->lastTempleSacrificeTick) >= 360u)) {
        dk2::CRoom *temple = nullptr;
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *tr) {
            if (tr && !tr->destroyed && !tr->beingDeleted && tr->typeId == CRoom_typeId_Temple
                && tr->functional != 0 && tr->size >= 9u) {
                if (!temple || tr->size > temple->size) temple = tr;
            }
        });
        if (temple) {
            uint16_t myTagS = cp->cplayer->f0_tagId;
            int totalCombatS = 0;
            dk2::CCreature *sals[2] = {}, *rogs[2] = {}, *delfs[2] = {}, *trolls[2] = {};
            dk2::CCreature *guardHero = nullptr, *extraMistress = nullptr;
            int nSal = 0, nRog = 0, nDelf = 0, nTroll = 0, nMist = 0, nCraft = 0, nWarlock = 0;
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(c)) continue;
                ++totalCombatS;
                uint8_t tid = c->typeId;
                if (tid == 10 || tid == 35 || tid == 3 || tid == 41) ++nCraft;
                if (tid == 4 || tid == 38) ++nMist;
                if (tid == 5 || tid == 34) ++nWarlock;
                if (!c->_belongsTo((int16_t) myTagS) || cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                if ((c->creatureData->flags & 0x4000) != 0 || (c->stateFlags & 0x00208001u) != 0) continue;
                if (c->isInBattleFlag != 0 || isCreatureInCombatPit(c)) continue;
                if (c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xC5 || isUnconsciousBody(c)
                    || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52
                    || c->cstate.currentStateId == 193) continue;
                if (shouldSkipRecentlyMicroMoved(cp, c)) continue;
                if (tid == 11 && c->level <= 4 && nSal < 2) sals[nSal++] = c;
                else if (tid == 24 && c->level <= 4 && nRog < 2) rogs[nRog++] = c;
                else if (tid == 6 && c->level <= 4 && nDelf < 2) delfs[nDelf++] = c;
                else if (tid == 10 && c->level <= 3 && nTroll < 2) trolls[nTroll++] = c;
                else if (tid == 25 && !guardHero) guardHero = c;
                else if (tid == 4 && c->level <= 3 && !extraMistress) extraMistress = c;
            }
            dk2::CCreature *sacA = nullptr, *sacB = nullptr;
            const char *recipeName = nullptr;
            // v26.0 Wave 4H-C (#12): Protect Salamanders for PyroDespot & when melee share is below quota!
            int sacMeleeCnt = 0;
            for (dk2::CCreature *sc : safeOwnedCreatures(cp->cplayer)) {
                if (isLivingCombatCreature(sc) && creatureDropRole(sc) == DropRole::Melee) ++sacMeleeCnt;
            }
            int wantMeleePctSac = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::JuggernautTide) ? 55
                                  : ((tactics && tactics->archetype == PlayerTactics::KeeperArchetype::PyroDespot) ? 35
                                     : ((tactics && tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord) ? 30 : 25));
            bool allowSalSac = (!tactics || (tactics->archetype != PlayerTactics::KeeperArchetype::PyroDespot
                                             && !tactics->passport.hasLava))
                               && (sacMeleeCnt * 100 >= std::max(1, totalCombatS) * wantMeleePctSac);
            if (totalCombatS >= 6) {
                if (guardHero && extraMistress && nMist >= 2) {
                    sacA = guardHero; sacB = extraMistress; recipeName = "Guard+Mistress->BlackKnight";
                } else if (nSal >= 2 && allowSalSac) {
                    sacA = sals[0]; sacB = sals[1]; recipeName = "2xSalamander->DarkMistress";
                } else if (nRog >= 2) {
                    sacA = rogs[0]; sacB = rogs[1]; recipeName = "2xRogue->Salamander";
                } else if (nDelf >= 2 && inv.workshop.rooms > 0 && nCraft == 0) {
                    sacA = delfs[0]; sacB = delfs[1]; recipeName = "2xDarkElf->Troll";
                } else if (nTroll >= 2 && nCraft >= 4 && nWarlock <= 2 && inv.library.rooms > 0) {
                    sacA = trolls[0]; sacB = trolls[1]; recipeName = "2xTroll->Warlock";
                }
            }
            if (sacA && sacB && sacA != sacB) {
                // v24.5: Locate the true inner Temple water-pool tile via DK2's exact engine predicate
                // te->sub_454110() (verified at DKII-DX.exe 0x0046EC34 -> 0x00454125: fC==0xFF & no statue!)
                // instead of fC==4 (which is Entrance vortex, NOT Temple pool!).
                uint16_t tx = 0, ty = 0;
                dk2::Pos2ub tloc = temple->firstSlab;
                for (int ts = 0; ts < 128 && (tloc.x || tloc.y); ++ts) {
                    if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tloc.x, (uint32_t) tloc.y)) break;
                    dk2::MyMapElement *te = cp->world->v_getMapElem((int) tloc.x, (int) tloc.y);
                    if (!te) break;
                    if ((te->_roomIdFFF & 0x0FFFu) == temple->f0_tagId && te->sub_454110() != 0) {
                        tx = tloc.x;
                        ty = tloc.y;
                        break;
                    }
                    if (te->nextSlab.x == tloc.x && te->nextSlab.y == tloc.y) break;
                    tloc = te->nextSlab;
                }
                // v26.0: Pre-check BOTH sacA and sacB droppability before dropping sacA (never waste 1st sacrifice alone!)
                if (tx > 1 && ty > 1
                    && dk2::checkPlayerAllowToDrop(cp->world, myTagS, (dk2::CThing *) sacA, (int) tx, (int) ty)
                    && dk2::checkPlayerAllowToDrop(cp->world, myTagS, (dk2::CThing *) sacB, (int) tx, (int) ty)
                    && safeMoveCreatureToTile(cp, sacA, tx, ty, "temple-sacrifice-1")) {
                    bool ok2 = safeMoveCreatureToTile(cp, sacB, tx, ty, "temple-sacrifice-2");
                    invalidateTickCaches(cp);
                    recordTagCooldown(tactics->roleMicroCooldowns, tactics->roleMicroCooldownNext, sacA->f0_tagId, tick, true);
                    if (ok2) recordTagCooldown(tactics->roleMicroCooldowns, tactics->roleMicroCooldownNext, sacB->f0_tagId, tick, true);
                    tactics->lastTempleSacrificeTick = tick;
                    ++tactics->templeSacrificeCount;
                    tactics->pendingPortalDismissals += 1;
                    tactics->pendingPortalDismissalUntilTick = tick + 240u;
                    tendancySpeedLeft = (char) std::max(0, (int) tendancySpeedLeft - (ok2 ? 2 : 1));
                    aiLog("[smart_ai] temple-sacrifice: player=%d tick=%u recipe=%s tags=(%d,%d) -> TemplePool(%u,%u) ok2=%d (total=%d)",
                          (int) myTagS, tick, recipeName, (int) sacA->f0_tagId, (int) sacB->f0_tagId,
                          (unsigned) tx, (unsigned) ty, (int) ok2, tactics->templeSacrificeCount);
                    return tendancySpeedLeft;
                }
            }
        }
    }

    int fillerCountNow = (int) cp->cplayer->GetNumberOfCreaturesOfType(7u)
                         + (int) cp->cplayer->GetNumberOfCreaturesOfType(12u);
    // v27.0 Live-Spectator Pro Rule: As soon as ANY normal Goblin(7) or Firefly(12) enters the dungeon,
    // immediately toss it straight back into the Entrance Portal (40t CD) so it never wastes Lair beds,
    // Hatchery chickens, Portal slots, or Payday wages! (Paused only if Heart is in danger or active battle with <3 real fighters.)
    bool instantTrashMode = (earlySculpt && fillerCountNow >= 1 && !tactics->situation.heartInDanger);
    uint32_t cullCdTicks = instantTrashMode
                           ? 20u
                           : ((earlySculpt && eliteTechOnline) ? 180u : (earlySculpt ? 240u : 360u));
    if (tactics->rosterCullCount >= maxCullTotal) return tendancySpeedLeft;
    if (tactics->lastRosterCullTick != 0u && tick >= tactics->lastRosterCullTick
        && (tick - tactics->lastRosterCullTick) < cullCdTicks) {
        return tendancySpeedLeft;
    }
    // For non-trash culling (Trolls/Salamanders/Elites), require Library + CombatPit/Training first;
    // for instant Goblin/Firefly dismissal, kick immediately as soon as Entrance exists!
    bool techReadyForGeneralCull = hasLibraryOrUnavailable(cp, inv)
                                   && (inv.combatPit.rooms > 0 || inv.training.rooms > 0);
    if (!instantTrashMode && !techReadyForGeneralCull) {
        return tendancySpeedLeft;
    }

    dk2::CRoom *entrance = nullptr;
    if (cp->cplayer->findRoomOfType(CRoom_typeId_Entrance, &entrance) == 0 || !entrance
        || entrance->destroyed || entrance->beingDeleted) {
        return tendancySpeedLeft;
    }

    int livingCombat = 0;
    int portalUsed = 0;
    int meleeCount = 0;
    int fireflyCount = 0;
    int goblinCount = 0;
    int crafterCount = 0;
    int trollCount = 0;
    int bileCount = 0;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c)) continue;
        ++livingCombat;
        // v28.0 Phase E (E4): Skeletons(9), Vampires(8) & Converted Heroes do NOT occupy Portal cap slots
        // (Elites 32..44 DO arrive via Portal & occupy a Portal slot, so keep them counted in portalUsed!).
        if (c->typeId != 9u && c->typeId != 8u && !isConvertedHeroFighter(c)) {
            ++portalUsed;
        }
        if (creatureDropRole(c) == DropRole::Melee) ++meleeCount;
        if (c->typeId == 12 || c->typeId == 32) ++fireflyCount;
        if (c->typeId == 7 || c->typeId == 33) ++goblinCount;
        if (c->typeId == 10 || c->typeId == 35) { ++crafterCount; ++trollCount; }
        if (c->typeId == 3 || c->typeId == 41) { ++crafterCount; ++bileCount; }
    }

    int nonFillerCombat = std::max(0, livingCombat - fireflyCount - goblinCount);
    // v28.0 Phase B (B1): Keep mandatory gate that >= 1 tech room attracting non-trash creatures exists
    // (Library || Workshop || Training || Torture || GuardPost) so we NEVER enter a spawn-Goblin->kick loop!
    dk2::CRoom *gpChk = nullptr;
    bool hasGuardPost = (cp->cplayer->findRoomOfType(CRoom_typeId_GuardPost, &gpChk) != 0 && gpChk && !gpChk->destroyed);
    bool hasNonTrashTechRoom = (inv.library.rooms > 0 || inv.workshop.rooms > 0 || inv.training.rooms > 0
                                || inv.torture.rooms > 0 || hasGuardPost);
    if (instantTrashMode && (!hasNonTrashTechRoom || (nonFillerCombat < 3 && hasRealCombatImpl(cp)))) {
        instantTrashMode = false;
        if (!techReadyForGeneralCull) return tendancySpeedLeft;
    }
    if (ctaActive && !instantTrashMode) {
        return tendancySpeedLeft;
    }

    // v15.0/v22.5/v24.0/v27.0 + v28.0 Phase E (E2): Dark Angel requires a full 5x5 Temple (25 slabs, NOT 15!).
    bool readyForDarkAngel = (cp->cplayer->GetNumberOfCreaturesOfType(23u) == 0);
    if (readyForDarkAngel) {
        dk2::CRoom *tChk = nullptr;
        readyForDarkAngel = (cp->cplayer->findRoomOfType(CRoom_typeId_Temple, &tChk) != 0
                             && tChk && !tChk->destroyed && tChk->size >= 25u);
    }
    bool needWorkshopCrafter = (inv.workshop.rooms > 0 && crafterCount <= 1 && goblinCount >= 1);
    bool needElitePortalSlot = (tactics && tactics->activeElitePattern != 0u && portalUsed >= maxCap);
    // v29.0 A5-3 (#8) + A10-7 (Broke-Drought Roster Trim): Track sustained gold drought (< max(1000, wage/4),
    // resetting ONLY at >= max(2500, wage)) so 250g Imp drops don't reset the timer!
    if (tactics) {
        int droughtLow = std::max(1000, tactics->totalArmyWage / 4);
        int droughtReset = std::max(2500, tactics->totalArmyWage);
        if (cp->cplayer->money < droughtLow) {
            if (tactics->brokeDroughtSinceTick == 0u || tick < tactics->brokeDroughtSinceTick) {
                tactics->brokeDroughtSinceTick = tick;
            }
        } else if (cp->cplayer->money >= droughtReset) {
            tactics->brokeDroughtSinceTick = 0u;
        }
    }
    bool brokeDroughtTrim = (tactics && !tactics->gemEconomyOnline && !ctaActive && livingCombat >= 14
                             && tactics->unhappyCount >= 5
                             && tactics->brokeDroughtSinceTick > 0u && tick >= tactics->brokeDroughtSinceTick
                             && (tick - tactics->brokeDroughtSinceTick) >= 1800u);
    bool ecoCullMode = brokeDroughtTrim
                       || (tactics && !tactics->gemEconomyOnline && !ctaActive && livingCombat >= 12
                           && tactics->totalArmyWage > 0 && cp->cplayer->money < tactics->totalArmyWage
                           && (!tactics->safeEcoComputed || tactics->safeGoldRemaining < 20000));
    int normalMinArmyToCull = needElitePortalSlot
                              ? maxCap
                              : (needWorkshopCrafter
                                 ? 8
                                 : (readyForDarkAngel
                                    ? std::max(10, maxCap - 3)
                                    : (earlySculpt ? std::max(11, maxCap - 4) : std::max(14, maxCap - 1))));
    if (ecoCullMode) {
        normalMinArmyToCull = std::min(normalMinArmyToCull, 12);
    }
    int minArmyToCull = instantTrashMode ? 1 : normalMinArmyToCull;
    if ((instantTrashMode ? livingCombat : (ecoCullMode ? livingCombat : portalUsed)) < minArmyToCull) {
        return tendancySpeedLeft;
    }
    // v29.0 Stage 0 (#24): Strictly isolate instantTrashMode (20t CD, minArmy=1) to Goblin(7)/Firefly(12)
    // so general culling of Trolls/Salamanders STILL obeys full normalMinArmyToCull and general CD!
    uint32_t normalCullCd = (earlySculpt && eliteTechOnline) ? 180u : (earlySculpt ? 240u : 360u);
    bool allowGeneralNonTrashCull = (techReadyForGeneralCull || ecoCullMode)
                                    && !ctaActive
                                    && (ecoCullMode ? livingCombat : portalUsed) >= normalMinArmyToCull
                                    && (tactics->lastRosterCullTick == 0u || tick < tactics->lastRosterCullTick
                                        || (tick - tactics->lastRosterCullTick) >= normalCullCd);

    dk2::CCreature *bestVictim = nullptr;
    int bestScore = INT32_MIN;
    uint16_t myTag = cp->cplayer->f0_tagId;
    // v26.0 Wave 4H-B (#73): Soft >= 25% frontline melee tank quota — protect melee tanks from culling
    // when melee share falls below 25% (except weak Lv1-2 Goblins when portal slot is urgently needed).
    int cullMeleeCount = 0;
    for (dk2::CCreature *mc : safeOwnedCreatures(cp->cplayer)) {
        if (isLivingCombatCreature(mc) && mc->_belongsTo((int16_t) myTag)
            && creatureDropRole(mc) == DropRole::Melee) {
            ++cullMeleeCount;
        }
    }
    int wantMeleePctCull = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::JuggernautTide) ? 55
                           : ((tactics && tactics->archetype == PlayerTactics::KeeperArchetype::PyroDespot) ? 35
                              : ((tactics && tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord) ? 30 : 25));
    bool protectMeleeQuota = (livingCombat >= 8 && cullMeleeCount * 100 < livingCombat * wantMeleePctCull);

    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
        if ((c->creatureData->flags & 0x4000) != 0) continue;  // never Reaper/special
        if ((c->stateFlags & 0x00208001u) != 0) continue;
        if (c->isInBattleFlag != 0 || isCreatureInCombatPit(c)) continue;
        if (c->roomId == entrance->f0_tagId) continue;  // Already inside Entrance Portal leaving!
        if (isConvertedHeroFighter(c)) continue;  // v22.6: never dismiss converted Hero forces!
        if (c->typeId >= 32 && c->typeId <= 45) continue;  // v24.2 + v26.0: NEVER dismiss unique Elites or Maiden of the Nest (45)!
        bool juggRogueCull = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::JuggernautTide
                              && c->typeId == 24u /*Rogue*/ && c->level <= 2);
        if (protectMeleeQuota && !needElitePortalSlot && !juggRogueCull && creatureDropRole(c) == DropRole::Melee
            && c->typeId != 7 && c->typeId != 33) {
            continue;
        }
        if (c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xC5 || isUnconsciousBody(c)
            || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52
            || c->cstate.currentStateId == 193) {
            continue;
        }
        if (shouldSkipRecentlyMicroMoved(cp, c)) continue;  // v24.5: never yank freshly combat-micro'd units!
        uint8_t tid = c->typeId;
        if (ctaActive && (tid != 7u && tid != 12u)) continue;  // Under CTA, dismiss strictly Goblin(7)/Firefly(12)!
        bool isWeakFiller = (tid == 12 || tid == 32 || tid == 7 || tid == 33);
        // v28.0 Phase B (B1): Always allow kicking normal Goblins(7)/Fireflies(12) up to Lv 3!
        int maxCullLevel = ((tid == 7 || tid == 12)
                            || ecoCullMode
                            || (earlySculpt && isWeakFiller && livingCombat >= maxCap && eliteTechOnline)
                            || (needElitePortalSlot && (isWeakFiller || tid == 10)))
                           ? 3
                           : 2;
        if (c->level > maxCullLevel) continue;  // preserve trained veterans
        if (isValidRoomTag(c->roomId)) {
            const dk2::CRoom *r = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (r && (r->typeId == kRoomLibrary || r->typeId == kRoomWorkshop)) continue;
        }

        int score = INT32_MIN;
        if (tid == 12) {
            // v27.0 Instant Trash Dismissal: Kick ANY normal Firefly immediately back into Portal when earlySculpt is on!
            if (instantTrashMode || fireflyCount > 1 || tick >= 3200u) score = 1050 - (int) c->level * 120;
        } else if (tid == 7) {
            // v27.0 Instant Trash Dismissal: Kick ANY normal Goblin immediately back into Portal!
            score = 1000 - (int) c->level * 120;
        } else if (!allowGeneralNonTrashCull) {
            continue;  // Strictly gate Trolls/Salamanders by normal CD & normal minArmy (never instantTrashMode!)
        } else if (tid == 10 || tid == 35) {
            // v28.0 Phase B (B2): Safe Troll quota — keep 2 when bile < 2, keep 1 when bile == 2 (backup while
            // Bile Demons fight on CTA!), and only dismiss to 0 when bile >= 3 AND manufacture queue is empty!
            int minTrollsToKeep = (bileCount < 2) ? 2
                                  : ((bileCount == 2 || cp->cplayer->manufactures.numberOfUsedItems > 0) ? 1 : 0);
            if (trollCount > minTrollsToKeep) score = 650 - (int) c->level * 120;
        } else if (tid == 11 || tid == 39) {
            // v28.0 Phase B (B3) + F11 (#66): NEVER dismiss Salamanders on any lava/liquid map (hasLava || >=6%);
            // on completely dry maps only cull Lv1-2 surplus at full cap when an Elite Portal slot is needed & meleeCount >= 8!
            if (tactics && tactics->passport.computed
                && (tactics->passport.hasLava || tactics->passport.lavaWaterRatioPct >= 6)) {
                continue;
            }
            if (livingCombat >= maxCap && needElitePortalSlot && meleeCount >= 8 && c->level <= 2) {
                score = 550 - (int) c->level * 120;
            }
        } else if (tid == 24u /*Rogue*/) {
            // v29.0 A8-1: JuggernautTide culls low-level Rogues (24u) to free Portal slots for Black Knights & Bile Demons!
            if (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::JuggernautTide
                && livingCombat >= 10 && c->level <= 2) {
                score = 720 - (int) c->level * 120;
            }
        }
        // v29.0 A4-1 (#70) + A5-3 (#8) + A10-7: Economic / Broke-Drought Roster Trim using effectiveUnitValue < 500
        // (NEVER dismisses DarkMistress(4), Warlock(5), Skeleton(9), Monk(19), or Salamander(11) on lava maps!).
        int unitEffCull = effectiveUnitValue(tid, (int) c->level);
        bool keepForLava = (tid == 11u && tactics && tactics->passport.computed && tactics->passport.hasLava);
        if (ecoCullMode && allowGeneralNonTrashCull && unitEffCull < 500 && c->level <= maxCullLevel
            && tid != 4u && tid != 5u && tid != 9u && tid != 16u && tid != 19u && tid != 34u
            && !keepForLava && !(tid == 10u && trollCount <= 1)) {
            score = std::max(score, (brokeDroughtTrim ? 900 : 820) - unitEffCull / 2 - (int) c->level * 90);
        }
        if (score <= INT32_MIN / 2) continue;
        if (c->cstate.sub_478A20() == 5) score += 80;  // prefer idle filler

        if (!bestVictim || score > bestScore) {
            bestVictim = c;
            bestScore = score;
        }
    }

    if (!bestVictim) return tendancySpeedLeft;

    // v24.4: Drop directly into the Entrance vortex center (elem->fC == 4) rather than firstSlab stone rim
    // so dismissed Goblins/Fireflies actually leave through the Portal on the 1st drop instead of walking off 5-6x!
    uint16_t dropX = 0;
    uint16_t dropY = 0;
    {
        dk2::Pos2ub eloc = entrance->firstSlab;
        for (int es = 0; es < 32 && (eloc.x || eloc.y); ++es) {
            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) eloc.x, (uint32_t) eloc.y)) break;
            dk2::MyMapElement *ee = cp->world->v_getMapElem((int) eloc.x, (int) eloc.y);
            if (!ee) break;
            if ((ee->_roomIdFFF & 0x0FFFu) == entrance->f0_tagId && ee->fC == 4
                && dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) bestVictim, (int) eloc.x, (int) eloc.y)) {
                dropX = eloc.x;
                dropY = eloc.y;
                break;
            }
            if (ee->nextSlab.x == eloc.x && ee->nextSlab.y == eloc.y) break;
            eloc = ee->nextSlab;
        }
    }
    if (dropX == 0 && dropY == 0) {
        if (!findValidRoomDropTile(cp->world, myTag, bestVictim, entrance, dropX, dropY)) {
            return tendancySpeedLeft;
        }
    }

    if (safeMoveCreatureToTile(cp, bestVictim, dropX, dropY, "smart-roster-culling")) {
        tactics->lastRosterCullTick = tick;
        // Audit Fix (3.5) + v29.0 Stage 0 (#24): Increment rosterCullCount strictly by victim type!
        if (bestVictim->typeId != 7u && bestVictim->typeId != 12u) {
            ++tactics->rosterCullCount;
        }
        // Suppress false combat-loss accounting when this creature enters the Portal,
        // and block scout/arena/role-micro from grabbing it back off the Entrance.
        ++tactics->pendingPortalDismissals;
        tactics->pendingPortalDismissalUntilTick = tick + 600u;
        recordTagCooldown(tactics->scoutCooldowns, 8, tactics->scoutCooldownNext, bestVictim->f0_tagId, tick, true);
        recordTagCooldown(tactics->arenaCreatureCooldowns,
                          (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                          tactics->arenaCreatureCooldownNext, bestVictim->f0_tagId, tick, true);
        recordTagCooldown(tactics->roleMicroCooldowns,
                          (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                          tactics->roleMicroCooldownNext, bestVictim->f0_tagId, tick, true);
        --tendancySpeedLeft;
        aiLog("[smart_ai] smart-roster-culling: player=%d tick=%u dismissed tag=%d(type=%u,lvl=%d) "
              "-> Entrance(%u,%u) army=%d/%d culled=%d",
              (int) myTag, tick, (int) bestVictim->f0_tagId, (unsigned) bestVictim->typeId,
              (int) bestVictim->level, (unsigned) dropX, (unsigned) dropY,
              livingCombat, maxCap, tactics->rosterCullCount);
    }
    return tendancySpeedLeft;
}

bool patch::smart_ai::dynamicImpControl() {
    return o_dynamic_imp_control.get();
}

int patch::smart_ai::impMinNetManaRegen() {
    return std::clamp(o_imp_min_net_mana_regen.get(), 0, 500);
}

int patch::smart_ai::impIdleCap() {
    return std::clamp(o_imp_idle_cap.get(), 2, 32);
}

int patch::smart_ai::impWorkloadTasksPerImp() {
    return std::clamp(o_imp_workload_tasks_per_imp.get(), 1, 20);
}

char patch::smart_ai::tickDynamicImpControl(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !dynamicImpControl()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.dynamicImpInitLogged) {
        g_aiState.dynamicImpInitLogged = true;
        aiLog("[smart_ai] dynamic-imp-control enabled: netMana=fun_4C1770(0x004C1770) upkeep=spellData(4).f5C | "
              "minNetMana=%d idleCap=%d tasksPerImp=%d",
              impMinNetManaRegen(), impIdleCap(), impWorkloadTasksPerImp());
    }

    int currentImpsPre = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
    bool openingRampTick = smartOpeningImpRamp()
                           && tick < 3200u
                           && !hasRealCombatImpl(cp)
                           && !tactics->situation.heartInDanger
                           && countSeenEnemyContacts(*tactics) == 0
                           && currentImpsPre < 12;
    int impCheckInterval = (openingRampTick && currentImpsPre < 10) ? 30 : 60;
    // v29.0 A10-5: Lift criticalLowImpPre to < 7 @ 12k, < 5 @ 5k (closes 82.4% imp-starved defeat cause!)
    bool criticalLowImpPre = (!tactics->situation.heartInDanger
                              && ((currentImpsPre < 7 && cp->cplayer->mana >= 12000)
                                  || (currentImpsPre < 5 && cp->cplayer->mana >= 5000)));
    if (criticalLowImpPre) impCheckInterval = 30;
    if (tactics->dynamicImpAttempted && tick >= tactics->lastDynamicImpTick
        && (int32_t) (tick - tactics->lastDynamicImpTick) < impCheckInterval) {
        return tendancySpeedLeft;
    }
    tactics->dynamicImpAttempted = true;
    tactics->lastDynamicImpTick = tick;

    int currentImps = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
    // v26.0 (#12): Balanced pro Imp ceiling (15 normal, 18 GoldenTycoon) + shared cooldown with emergency-imp!
    int archImpCap = (tactics->synergy.tycoonWeight >= 55) ? 18 : 15;
    // v29.0 A4-1 (#68, Tech #5) + A10-11 + A11-3: Throttle untag at 60t via lastDynImpUntagTick & raise floor 6->7!
    bool dynFighting = hasRealCombatImpl(cp);
    const char *dynDiscReason = nullptr;
    int dynLosses300 = 0;
    bool dynDiscAllowed = updateAndCheckImpManaDiscipline(cp, *tactics, tick, currentImps, false,
                                                          dynFighting, dynDiscReason, dynLosses300);
    if (dynLosses300 >= 2) {
        if (tactics->lastDynImpUntagTick == 0u || tick < tactics->lastDynImpUntagTick
            || (tick - tactics->lastDynImpUntagTick) >= 60u) {
            tactics->lastDynImpUntagTick = tick;
            HotPoint hpImp[8];
            int hpImpCnt = collectHotPoints(cp, hpImp, 8);
            for (int hi = 0; hi < hpImpCnt; ++hi) {
                untagDigTasksNearPoint(cp, *tactics, (int) hpImp[hi].x, (int) hpImp[hi].y, 5, tick);
            }
        }
        archImpCap = std::min(archImpCap, (dynLosses300 >= 3) ? 7 : 8);
    } else if (dynFighting && tick >= 4800u) {
        archImpCap = std::min(archImpCap, 8);
    }
    int maxImps = std::min((int) cp->maximumImps, archImpCap);
    uint32_t lastAnyImpTick = tactics->impSpawnTicks[(tactics->impSpawnTickNext + 7u) & 7u];
    if (lastAnyImpTick != 0u && tick >= lastAnyImpTick && (tick - lastAnyImpTick) < 30u) {
        return tendancySpeedLeft;
    }
    if (currentImps >= maxImps) return tendancySpeedLeft;
    // v29.0 A6-9 + A10-5: criticalLowImpBypass (< 7 @ 12k, < 5 @ 5k; respects 30t anti-spam & <5 spawns/300t!)
    int recentSpawns300 = 0;
    for (int si = 0; si < 8; ++si) {
        uint32_t st = tactics->impSpawnTicks[si];
        if (st != 0u && tick >= st && (tick - st) <= 300u) ++recentSpawns300;
    }
    bool criticalLowImpBypass = (!tactics->situation.heartInDanger && recentSpawns300 < 5
                                 && ((currentImps < 7 && cp->cplayer->mana >= 12000)
                                     || (currentImps < 5 && cp->cplayer->mana >= 5000)));
    if (!dynDiscAllowed && !criticalLowImpBypass) {
        if (shouldLogThrottled(tactics->impDisciplineSkipLogged,
                               tactics->lastImpDisciplineLogTick, tick, 300u)) {
            int manaPct = (cp->cplayer->maxMana > 0)
                          ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana), 0, 100)
                          : 100;
            aiLog("[smart_ai] imp-mana-discipline: skip player=%d tick=%u source=dynamic "
                  "reason=%s imps=%d/%d mana=%d%% losses300t=%d",
                  cp->cplayer->f0_tagId, tick, dynDiscReason ? dynDiscReason : "blocked",
                  currentImps, maxImps, manaPct, dynLosses300);
        }
        return tendancySpeedLeft;
    }

    int activeTasks = playerActiveImpTaskCount(cp);
    int netMana = playerNetManaPerSecond(cp);
    int upkeep = impUpkeepPerSecond(cp);
    int floorImps = smartResourceManagement()
                    ? std::clamp(emergencyImpMin(), 2, std::max(2, maxImps))
                    : std::min(4, maxImps);
    floorImps = std::min(floorImps, maxImps);
    int areaTarget = cp->tilesPerImpRatio > 0
                     ? (int) (cp->cplayer->dungeonArea / cp->tilesPerImpRatio)
                     : floorImps;
    int tasksPerImp = impWorkloadTasksPerImp();
    int idleCap = std::min(impIdleCap(), maxImps);
    if (smartMacroStrategy() && tactics->macroPhase == PlayerTactics::MacroPhase::Lategame) {
        idleCap = std::min(idleCap, 8);
    }

    int desiredImps = floorImps;
    if (activeTasks == 0) {
        desiredImps = std::max(floorImps, std::min({maxImps, areaTarget, idleCap}));
    } else {
        int workloadTarget = std::min(maxImps, floorImps + (activeTasks + tasksPerImp - 1) / tasksPerImp);
        desiredImps = std::min(maxImps, std::max({floorImps, areaTarget, workloadTarget}));
    }
    if (openingRampTick && activeTasks >= 2) {
        int openingFloor = std::min(maxImps, (netMana >= 180) ? 12 : 10);
        desiredImps = std::max(desiredImps, openingFloor);
    }
    if (smartEndgameEconomy() && activeTasks >= 6
        && (cp->cplayer->mana >= 45000 || (cp->cplayer->money >= 15000 && cp->cplayer->mana >= 20000 && netMana >= 150))) {
        int workFloor = std::min(12, floorImps + activeTasks / std::max(1, tasksPerImp));
        desiredImps = std::min(maxImps, std::max(desiredImps, workFloor));
    }
    if (dynFighting) {
        // v26.0 (#12): Stop feeding 67 Imps into battle meatgrinders while keeping 9 working Imps alive
        // (11 for GoldenTycoon when mana >= 25% & Heart safe)!
        int maxFightImps = (tactics->synergy.tycoonWeight >= 55 && !tactics->situation.heartInDanger
                            && cp->cplayer->maxMana > 0
                            && (int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana >= 25) ? 11 : 9;
        desiredImps = std::min(desiredImps, std::min(maxImps, maxFightImps));
    }
    if (manaExpansionFocus() && cp->cplayer->maxManaGainPerSecond > 0u
        && netMana < (int) cp->cplayer->maxManaGainPerSecond - 40
        && activeTasks >= 4 && cp->cplayer->mana >= 30000 && !dynFighting) {
        int expandFloor = std::min(maxImps, std::min(16, floorImps + 6));
        desiredImps = std::max(desiredImps, expandFloor);
    }

    uint16_t goldTasks = (cp->cplayer->taskStack) ? cp->cplayer->taskStack->numberInTaskList[2] : 0;
    bool cashLowOrTight = (cp->cplayer->money < 1500)
                          || (smartMacroStrategy() && tactics->paydayTight)
                          || (smartProactiveStrategy() && tactics->proactiveCashTight);
    bool endgameImpOverride = smartEndgameEconomy()
                              && (cp->cplayer->money >= 3000 || cp->cplayer->mana >= 60000);
    bool bankruptcyBrake = !endgameImpOverride && cashLowOrTight && goldTasks == 0
                           && tactics->goldNetPer300Ticks <= 0
                           && !(openingRampTick && currentImps < 8 && activeTasks >= 4);
    int safeBrakeCap = std::max(floorImps, idleCap);
    if (bankruptcyBrake && !criticalLowImpBypass) {
        desiredImps = std::min(desiredImps, safeBrakeCap);
    }
    if (criticalLowImpBypass) {
        desiredImps = std::max(desiredImps, std::min(7, maxImps));
    }

    if (currentImps >= desiredImps) {
        if (bankruptcyBrake && activeTasks > 0
            && shouldLogThrottled(tactics->impBankruptcyBrakeLogSet,
                                  tactics->lastImpBankruptcyBrakeLogTick, tick, 600u)) {
            aiLog("[smart_ai] dynamic-imp: skip player=%d tick=%u reason=bankruptcy-brake "
                  "imps=%d/%d cap=%d gold=%d goldTasks=%u goldFlow=%d tasks=%d",
                  cp->cplayer->f0_tagId, tick, currentImps, desiredImps, safeBrakeCap,
                  cp->cplayer->money, (unsigned) goldTasks, tactics->goldNetPer300Ticks, activeTasks);
        }
        return tendancySpeedLeft;
    }

    if (currentImps >= floorImps && !criticalLowImpBypass && (netMana - upkeep) < impMinNetManaRegen()) {
        if (shouldLogThrottled(tactics->dynamicImpSkipLogged, tactics->lastDynamicImpSkipLogTick, tick, 600u)) {
            aiLog("[smart_ai] dynamic-imp: skip player=%d tick=%u reason=mana-upkeep-brake "
                  "imps=%d/%d tasks=%d netMana=%d upkeep=%d minNet=%d",
                  cp->cplayer->f0_tagId, tick, currentImps, desiredImps, activeTasks,
                  netMana, upkeep, impMinNetManaRegen());
        }
        return tendancySpeedLeft;
    }

    // v26.0 Wave 4H-B (#4): Dynamic-Imp Mana Discipline (closes the #1 mana vampire: 17.7M mana burned!).
    // 1) During Horny Mana-Banking, pause Imp creation above critical floor (currentImps > 4).
    // 2) For >= 10th Imp (cost >= 10.5k!), require mana >= 60% AND zero recent Imp bleeding (dynLosses300 == 0).
    // 3) For >= 8th Imp, enforce post-cast combat reserve >= min(25000, maxMana * 25 / 100).
    int dynManaPct = (cp->cplayer->maxMana > 0)
                     ? (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana)
                     : 100;
    if (isHornyManaBankingActive(cp, tactics, tick) && currentImps > 4 && !criticalLowImpBypass) {
        return tendancySpeedLeft;
    }
    bool richParallelImpBoost = (cp->cplayer->money >= 15000 && cp->cplayer->mana >= 20000
                                 && netMana >= 150 && activeTasks >= 6 && currentImps < 12 && !dynFighting);
    if (currentImps >= 10 && (dynLosses300 > 0
                              || (dynManaPct < 60
                                  && !(dynManaPct >= 45 && currentImps < 13 && activeTasks >= 4)
                                  && !richParallelImpBoost))) {
        return tendancySpeedLeft;
    }

    const char *impArbReason = nullptr;
    int reserve = (currentImps < floorImps) ? spellMinMana() : effectiveManaReserve(cp);
    if (criticalLowImpBypass) {
        // v29.0 A10-5 + A11-18: Lower combat reserve (<=3: 0, 4: 1500, >=5: 2500) so 5k/12k triggers actually fire!
        reserve = dynFighting ? ((currentImps <= 3) ? 0 : ((currentImps == 4) ? 1500 : 2500)) : 0;
    } else if (currentImps >= floorImps && smartManaArbitrage()) {
        reserve = computeArbitratedManaReserve(cp, tactics, ManaConsumer::CreateImp, &impArbReason);
    } else {
        if (currentImps >= floorImps && cp->cplayer->money < 1500
            && cp->cplayer->fun_4BAFA0(kSpellCreateGold) == 3) {
            int createGoldCost = cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(kSpellCreateGold);
            if (createGoldCost > 0) {
                reserve = std::max(reserve, createGoldCost + spellMinMana());
            }
        }
        if (currentImps >= floorImps && smartProactiveStrategy()) {
            bool combatAlert = (tactics->tempoState == PlayerTactics::TempoState::PowerWindow);
            if (!combatAlert) {
                for (int ei = 0; ei < 16; ++ei) {
                    if (tactics->enemyMemory[ei].seen) {
                        combatAlert = true;
                        break;
                    }
                }
            }
            if (combatAlert) {
                reserve = std::max(reserve, proactiveSkirmishManaReserve());
            }
        }
    }
    // v26.0 Wave 4H-B (#4): Enforce post-cast combat reserve floor AFTER smartManaArbitrage()
    // so computeArbitratedManaReserve never overwrites impCombatFloor for >= 8th Imp!
    if (currentImps >= 8) {
        int impCombatFloor = std::min(25000, (int) ((int64_t) std::max(1, cp->cplayer->maxMana) * 25 / 100));
        reserve = std::max(reserve, impCombatFloor);
    }
    int spellCost = 0;
    const char *availReason = nullptr;
    if (!canPlayerCastSpellNow(cp, kSpellCreateImp, reserve, spellCost, availReason)) {
        if (smartManaArbitrage()
            && strcmp(availReason, "not-researched") != 0
            && strcmp(availReason, "engine-recharge") != 0
            && cp->cplayer->mana >= spellCost
            && shouldLogThrottled(tactics->manaArbitrageLogSet, tactics->lastManaArbitrageLogTick, tick, 600u)) {
            aiLog("[smart_ai] mana-arbitrage: player=%d tick=%u consumer=%s held reserve=%d mana=%d cost=%d reason=%s",
                  cp->cplayer->f0_tagId, tick, manaConsumerName(ManaConsumer::CreateImp),
                  reserve, cp->cplayer->mana, spellCost, impArbReason ? impArbReason : "reserve");
        } else if (strcmp(availReason, "not-researched") != 0
            && strcmp(availReason, "engine-recharge") != 0
            && shouldLogThrottled(tactics->dynamicImpSkipLogged, tactics->lastDynamicImpSkipLogTick, tick, 600u)) {
            aiLog("[smart_ai] dynamic-imp: skip player=%d tick=%u reason=%s imps=%d/%d mana=%d cost=%d reserve=%d",
                  cp->cplayer->f0_tagId, tick, availReason, currentImps, desiredImps,
                  cp->cplayer->mana, spellCost, reserve);
        }
        return tendancySpeedLeft;
    }

    dk2::Vec3i pos = {0, 0, 0};
    uint16_t tileX = 0;
    uint16_t tileY = 0;
    if (!findCreateImpTile(cp, pos, tileX, tileY)) {
        if (shouldLogThrottled(tactics->dynamicImpSkipLogged, tactics->lastDynamicImpSkipLogTick, tick, 600u)) {
            aiLog("[smart_ai] dynamic-imp: skip player=%d tick=%u reason=no-valid-tile imps=%d/%d",
                  cp->cplayer->f0_tagId, tick, currentImps, desiredImps);
        }
        return tendancySpeedLeft;
    }

    tactics->dynamicImpAttempted = true;
    tactics->lastDynamicImpTick = tick;
    int manaBefore = cp->cplayer->mana;
    if (cp->cplayer->fun_4BBD30(kSpellCreateImp, &pos, nullptr)) {
        invalidateTickCaches(cp);
        recordImpSpawnTick(*tactics, tick);
        --tendancySpeedLeft;
        aiLog("[smart_ai] dynamic-imp: created player=%d tick=%u imps=%d->%d/%d (target=%d) "
              "tasks=%d netMana=%d upkeep=%d tile=%u,%u cost=%d mana=%d->%d",
              cp->cplayer->f0_tagId, tick, currentImps, currentImps + 1, maxImps, desiredImps,
              activeTasks, netMana, upkeep, (unsigned) tileX, (unsigned) tileY,
              spellCost, manaBefore, cp->cplayer->mana);
    }

    return tendancySpeedLeft;
}

// ============================================================================
// v19.5 "Grandmaster Mind": PRO HUMAN WORK-SLAP HASTE
// Strictly safe replacement for vanilla's reckless fun_502F00:
// ONLY slaps healthy, calm (anger == 0), non-fighting, non-hasted (speedChangeTimer == 0)
// Imps (dig/mine/claim), Library Researchers (doubling Heal/spell research!), and
// Workshop Crafters (doubling trap/door output!) — zero deaths, zero anger spirals!
// ============================================================================
char patch::smart_ai::tickProWorkSlap(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (tactics->situation.heartInDanger) return tendancySpeedLeft;
    // Human-like rhythmic slap cadence (1 slap every 55t max; faster 40t in Opening / ShadowRaider)
    uint32_t slapCadence = (tactics->synergy.tycoonWeight >= 55) ? 35u
                           : ((tick < 3600u || tactics->synergy.guerillaRaidWeight >= 55) ? 40u : 55u);
    if (tactics->lastWorkSlapTick != 0u && tick >= tactics->lastWorkSlapTick
        && (tick - tactics->lastWorkSlapTick) < slapCadence) {
        return tendancySpeedLeft;
    }

    uint16_t myTag = cp->cplayer->f0_tagId;
    bool needHealResearch = isSpellPendingResearch(cp, kSpellHeal);
    int activeImpTasks = playerActiveImpTaskCount(cp);
    int mfgQueue = (int) cp->cplayer->manufactures.numberOfUsedItems;

    dk2::CCreature *bestTarget = nullptr;
    int bestScore = INT32_MIN;
    const char *bestRole = "imp";

    forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
        if (!c || !c->creatureData || c->f3C_health <= 0) return true;
        if (!c->_belongsTo((int16_t) myTag)) return true;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) return true;
        if ((c->stateFlags & 0x00200001u) != 0) return true;
        if (c->isInBattleFlag != 0) return true;
        if (isUnconsciousBody(c) || c->cstate.currentStateId == 0x4C) return true;
        if (c->cstate.anger.state > 0 || c->paymentAttempts > 0) return true;
        // Already hasted or slapped recently -> skip!
        if (c->speedChangeTimer > 0) return true;
        if (c->lastSlapTick > 0 && (int) tick >= c->lastSlapTick && ((int) tick - c->lastSlapTick) < 240) {
            return true;
        }
        int hpPct = creatureHealthPercent(c);
        bool worker = isWorker(c);
        // v27.0 Live-Spectator Fix: NEVER work-slap non-Imp creatures (Warlocks, Trolls, CombatPit fighters)!
        // Slapping non-Imp creatures drains their happiness and causes anger spirals; Imps never get angry!
        // (Dark Mistresses are still slapped in combat-micro because Mistresses canonically enjoy slaps.)
        if (worker) {
            // v28.0 Phase F8 (#40): Never slap freshly saved/evacuated or rescuing Imps back toward low HP!
            if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, c->f0_tagId, tick, 90u)) return true;
            for (const RecentImpMove &rm : tactics->rescueImpCooldowns) {
                if (rm.used && rm.tag == c->f0_tagId && tick >= rm.tick && (tick - rm.tick) < 90u) return true;
            }
            // v19.8: Require >= 85% HP on Imps so a single work-slap (~20% HP on Lv1) never drops below 65%.
            if (hpPct < 85) return true;
            if (activeImpTasks <= 0 && tick >= 3600u) return true;
            // Skip idle Imps (state 5); slap Imps actively working/digging/claiming/hauling
            if (c->cstate.sub_478A20() == 5) return true;
            if (!c->sub_4918B0(myTag)) return true;
            int sc = 160 + (c->level >= 4 ? 50 : 0) + (tick < 3000u ? 60 : 0) + std::min(activeImpTasks, 12) * 5;
            if (sc > bestScore) {
                bestScore = sc;
                bestTarget = c;
                bestRole = "imp";
            }
        }
        return true;
    });

    // Audit Fix (4.4): Peacetime Stray-Imp Rally runs BEFORE slap's early return on its own clean 90t timer
    // (no longer dead code behind bestTarget + tick%90!) and NEVER pulls Imps mining Gold/Gems or claiming Mana Vaults!
    if (tendancySpeedLeft > 0 && !hasRealCombatImpl(cp)
        && (tactics->lastImpRallyTick == 0u || tick < tactics->lastImpRallyTick
            || (tick - tactics->lastImpRallyTick) >= 90u)) {
        int bldX = 0, bldY = 0;
        if ((getTask(cp) == 1 || getTask(cp) == 2) && cp->digRoomAtX > 2 && cp->digRoomAtY > 2) {
            bldX = (int) cp->digRoomAtX;
            bldY = (int) cp->digRoomAtY;
        } else if (tactics->parallelRoomType != 0u && tactics->parallelRoomX0 > 2 && tactics->parallelRoomY0 > 2) {
            bldX = (int) tactics->parallelRoomX0 + (int) tactics->parallelRoomSide / 2;
            bldY = (int) tactics->parallelRoomY0 + (int) tactics->parallelRoomSide / 2;
        }
        dk2::Pos2us *rHeart = cp->cplayer->getDungeonHeartPosition();
        if (bldX > 2 && bldY > 2 && rHeart) {
            tactics->lastImpRallyTick = tick;
            int mapWR = cp->world->v_getCMapWidth_508FA0();
            int mapHR = cp->world->v_getCMapHeight_508FB0();
            auto impBusyOnValuable = [&](int ix, int iy) -> bool {
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        int nx = ix + dx, ny = iy + dy;
                        if (nx < 1 || ny < 1 || nx >= mapWR - 1 || ny >= mapHR - 1) continue;
                        dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                        if (!nme) continue;
                        if (nme->arr6DA4A8_idx == kTerrainGold || nme->arr6DA4A8_idx == kTerrainGems
                            || nme->arr6DA4A8_idx == kTerrainNeutralManaVault) {
                            return true;
                        }
                    }
                }
                return false;
            };
            int impsAtBuild = 0;
            dk2::CCreature *strayImp = nullptr;
            int bestStrayDistSq = 0;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
                if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || !ic->_belongsTo((int16_t) myTag)) return true;
                int ix = (int) (ic->f16_pos.x >> 12), iy = (int) (ic->f16_pos.y >> 12);
                int dBld = std::max(std::abs(ix - bldX), std::abs(iy - bldY));
                if (dBld <= 5) { ++impsAtBuild; return true; }
                if (ic->carryingId != 0 || ic->draggingId != 0 || ic->isInBattleFlag != 0) return true;
                if (cp->cplayer->hasThingInHand(ic->f0_tagId) || (ic->stateFlags & 0x00200001u) != 0) return true;
                if (isUnconsciousBody(ic) || ic->cstate.currentStateId == 51 || ic->cstate.currentStateId == 52) return true;
                if (creatureHealthPercent(ic) < 70) return true;
                if (wasRecentlyImpMoved(*tactics, ic->f0_tagId, tick, patch::smart_ai::impEvacuateWorkerCooldown())
                    || wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, ic->f0_tagId, tick, 120u)
                    || isImpOnProtectedTask(*tactics, ic, tick)) return true;
                if (impBusyOnValuable(ix, iy)) return true;
                int dH = std::max(std::abs(ix - (int) rHeart->x), std::abs(iy - (int) rHeart->y));
                if (dBld >= 14 && dH >= 12) {
                    int dSq = (ix - bldX) * (ix - bldX) + (iy - bldY) * (iy - bldY);
                    if (dSq > bestStrayDistSq) {
                        bestStrayDistSq = dSq;
                        strayImp = ic;
                    }
                }
                return true;
            });
            if (impsAtBuild < 2 && strayImp) {
                uint16_t dropX = 0, dropY = 0;
                if (findValidDropTileAroundPoint(cp->world, myTag, strayImp,
                                                 (uint16_t) bldX, (uint16_t) bldY, 3, dropX, dropY)
                    && safeMoveCreatureToTile(cp, strayImp, dropX, dropY, "imp-rally-build")) {
                    rememberImpMove(*tactics, strayImp->f0_tagId, tick, true, 90);
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] imp-rally-build: player=%d tick=%u rallied stray imp=%d(lv%d) -> build(%u,%u)",
                          (int) myTag, tick, (int) strayImp->f0_tagId, (int) strayImp->level,
                          (unsigned) dropX, (unsigned) dropY);
                    if (tendancySpeedLeft <= 0) return 0;
                }
            }
        }
    }

    if (bestTarget && tendancySpeedLeft > 0) {
        dk2::GameAction act{};
        act.data1 = bestTarget->f0_tagId;
        act.data2 = 0;
        act.data3 = 0;
        act.actionKind = 62;  // SlapCreature (0x3E)
        act.playerTagId = myTag;
        if (cp->world->callActionHandler(&act) != 0) {
            tactics->lastWorkSlapTick = tick;
            ++tactics->workSlapCount;
            if (tactics->workSlapCount <= 5 || (tactics->workSlapCount % 20) == 0) {
                aiLog("[smart_ai] pro-work-slap: player=%d tick=%u role=%s tag=%d(lv%d hp=%d%%) total=%d",
                      (int) myTag, tick, bestRole, (int) bestTarget->f0_tagId,
                      (int) bestTarget->level, creatureHealthPercent(bestTarget), tactics->workSlapCount);
            }
            return (char) (tendancySpeedLeft - 1);
        }
    }
    return tendancySpeedLeft;
}

bool patch::smart_ai::manaTileFocus() {
    return o_mana_tile_focus.get();
}

int patch::smart_ai::manaTileIntervalTicks() {
    return std::clamp(o_mana_tile_interval_ticks.get(), 60, 6000);
}

int patch::smart_ai::manaTileScanRadius() {
    return std::clamp(o_mana_tile_scan_radius.get(), 6, 48);
}

int patch::smart_ai::manaTileMinArmy() {
    return std::clamp(o_mana_tile_min_army.get(), 0, 30);
}

char patch::smart_ai::tickManaTileFocus(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !manaTileFocus()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.manaTileInitLogged) {
        g_aiState.manaTileInitLogged = true;
        aiLog("[smart_ai] mana-tile-focus enabled: vaultIdx=%u (Terrain.kwd Mana Vault->+100 mana) | "
              "interval=%d radius=%d minArmy=%d",
              (unsigned) kTerrainNeutralManaVault, manaTileIntervalTicks(),
              manaTileScanRadius(), manaTileMinArmy());
    }

    if (tactics->situation.heartInDanger || (cp->flags & MCPF_CallToArmsInUse) != 0) {
        return tendancySpeedLeft;
    }
    bool endgameEco = smartEndgameEconomy();
    if (endgameEco && !g_aiState.endgameEconomyInitLogged) {
        g_aiState.endgameEconomyInitLogged = true;
        aiLog("[smart_ai] smart-endgame-economy enabled: research/workshop pull, Torture/Temple unblock, Imp workload floor & stalled dig recovery");
    }

    int interval = manaTileIntervalTicks();
    if (tactics->manaTileAttempted && tick >= tactics->lastManaTileTick
        && (int32_t) (tick - tactics->lastManaTileTick) < interval) {
        return tendancySpeedLeft;
    }
    tactics->manaTileAttempted = true;
    tactics->lastManaTileTick = tick;

    int livingArmy = countLivingCombatCreatures(cp);
    if (livingArmy < manaTileMinArmy()) return tendancySpeedLeft;

    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;

    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));

    std::vector<dk2::CCreature *> freeImps;
    forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
        if (!isWorker(c) || c->f3C_health <= 0) return true;
        if (!c->_belongsTo(cp->cplayer->f0_tagId)) return true;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) return true;
        if (isImpOnProtectedTask(*tactics, c, tick)) return true;
        if (wasRecentlyImpMoved(*tactics, c->f0_tagId, tick, 300)) return true;
        bool onCooldown = false;
        for (const RecentImpMove &rm : tactics->rescueImpCooldowns) {
            if (rm.used && rm.tag == c->f0_tagId && tick >= rm.tick && (tick - rm.tick) < 300u) {
                onCooldown = true;
                break;
            }
        }
        if (!onCooldown) {
            for (const RecentImpMove &rm : tactics->manaTileImpCooldowns) {
                if (rm.used && rm.tag == c->f0_tagId && tick >= rm.tick && (tick - rm.tick) < 300u) {
                    onCooldown = true;
                    break;
                }
            }
        }
        if (onCooldown) return true;
        if (hotCount > 0 && isNearAnyHotPoint(c, hotPoints, hotCount, 4)) return true;
        freeImps.push_back(c);
        return true;
    });

    if (freeImps.empty()) return tendancySpeedLeft;

    dk2::CCreature *sampleImp = freeImps.front();
    int radius = manaTileScanRadius();
    int minX = std::max(1, (int) heart->x - radius);
    int maxX = (int) heart->x + radius;
    int minY = std::max(1, (int) heart->y - radius);
    int maxY = (int) heart->y + radius;

    uint16_t bestVaultX = 0;
    uint16_t bestVaultY = 0;
    int bestHeartDistSq = INT32_MAX;

    bool strictVaultFog = fairVisionGold() && !fairStaticMapBriefing();
    for (int y = minY; y <= maxY; ++y) {
        for (int x = minX; x <= maxX; ++x) {
            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) x, (uint32_t) y)) continue;
            if (strictVaultFog && !isTileExplored(*tactics, x, y)) continue;
            dk2::MyMapElement *me = cp->world->v_getMapElem((uint32_t) x, (uint32_t) y);
            if (!me || me->arr6DA4A8_idx != kTerrainNeutralManaVault) continue;
            if (hotCount > 0 && isTileNearAnyHotPoint((uint16_t) x, (uint16_t) y, hotPoints, hotCount, 6)) {
                continue;
            }

            bool impNearby = false;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
                if (!isWorker(c) || c->f3C_health <= 0 || isUnconsciousBody(c)) return true;
                if (isNearTile(c, (uint16_t) x, (uint16_t) y, 2)) {
                    impNearby = true;
                    return false;
                }
                return true;
            });
            if (impNearby) continue;

            uint16_t probeDropX = 0;
            uint16_t probeDropY = 0;
            if (!findValidDropTileAroundPoint(cp->world, cp->cplayer->f0_tagId, sampleImp,
                                              (uint16_t) x, (uint16_t) y, 2,
                                              probeDropX, probeDropY)) {
                continue;
            }

            int dx = x - (int) heart->x;
            int dy = y - (int) heart->y;
            int distSq = dx * dx + dy * dy;
            if (distSq < bestHeartDistSq) {
                bestHeartDistSq = distSq;
                bestVaultX = (uint16_t) x;
                bestVaultY = (uint16_t) y;
            }
        }
    }

    if (!bestVaultX && !bestVaultY) {
        // v13.5 mana-expansion-focus: each claimed tile adds +1 mana/sec up to
        // CPlayer::maxManaGainPerSecond (500 on Skirmish maps, verified at 004C1770 / 004559D0).
        // When netMana is still below cap and base is calm, steadily expand contiguous
        // territory around the perimeter without running blindly across the map.
        int maxManaCap = (int) cp->cplayer->maxManaGainPerSecond;
        int curNetMana = playerNetManaPerSecond(cp);
        if (manaExpansionFocus() && maxManaCap > 60 && curNetMana < maxManaCap - 30
            && !tactics->situation.heartInDanger && !tactics->paydayTight
            && (int) cp->cplayer->GetNumberOfCreaturesOfType(1u) >= 6
            && cp->cplayer->taskStack
            && (cp->cplayer->money >= 1000 || cp->cplayer->taskStack->numberInTaskList[2] > 0u)
            && cp->cplayer->taskStack->numberInTaskList[1] < 10u
            && cp->cplayer->taskStack->numberOfFreeTasks > 24u
            && (tactics->lastManaExpandDigTick == 0u || tick < tactics->lastManaExpandDigTick
                || (tick - tactics->lastManaExpandDigTick) >= 240u)) {
            int mapW = cp->world->v_getCMapWidth_508FA0();
            int mapH = cp->world->v_getCMapHeight_508FB0();
            uint16_t myTag = cp->cplayer->f0_tagId;
            static const int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            int expRadius = std::min(26, std::max(14, radius));
            int exMinX = std::max(3, (int) heart->x - expRadius);
            int exMaxX = std::min(mapW - 4, (int) heart->x + expRadius);
            int exMinY = std::max(3, (int) heart->y - expRadius);
            int exMaxY = std::min(mapH - 4, (int) heart->y + expRadius);

            int bestX = -1;
            int bestY = -1;
            int bestScore = INT32_MIN;
            for (int y = exMinY; y <= exMaxY; ++y) {
                for (int x = exMinX; x <= exMaxX; ++x) {
                    if (!isTileDiggableForPlayer(cp->world, myTag, x, y, mapW, mapH, false)) continue;
                    if (hasTileDigTask(cp->cplayer, x, y)) continue;
                    if (isProtectedChokeWall(tactics, x, y)) continue;
                    if (hotCount > 0 && isTileNearAnyHotPoint((uint16_t) x, (uint16_t) y, hotPoints, hotCount, 6)) continue;
                    int ownAdj = 0;
                    int diggableAdj = 0;
                    int unexploredAdj = 0;
                    for (int d = 0; d < 4; ++d) {
                        int nx = x + kDirs[d][0];
                        int ny = y + kDirs[d][1];
                        dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                        if (!nme) continue;
                        if ((nme->_playerIdFFF & 0x0FFFu) == myTag) {
                            dk2::MyTerrainDataObj *ntd = cp->world->v_f70_508DD0_getTerrainDataObj(nme->arr6DA4A8_idx);
                            if (isTerrainWalkableFloor(ntd)) ++ownAdj;
                        } else if (isTileDiggableForPlayer(cp->world, myTag, nx, ny, mapW, mapH, false)) {
                            ++diggableAdj;
                            if (!isTileExplored(*tactics, nx, ny)) ++unexploredAdj;
                        }
                    }
                    if (ownAdj == 0) continue;
                    int dx = x - (int) heart->x;
                    int dy = y - (int) heart->y;
                    int dSq = dx * dx + dy * dy;
                    // Prefer compact contiguous pockets close to own floor with unexplored growth potential.
                    int sc = ownAdj * 80 + diggableAdj * 40 + unexploredAdj * 25 - dSq / 2;
                    if (sc > bestScore) {
                        bestScore = sc;
                        bestX = x;
                        bestY = y;
                    }
                }
            }
            if (bestX >= 0 && bestY >= 0) {
                int tagged = 0;
                int candX[9] = {bestX, bestX + 1, bestX - 1, bestX, bestX, bestX + 1, bestX - 1, bestX + 1, bestX - 1};
                int candY[9] = {bestY, bestY, bestY, bestY + 1, bestY - 1, bestY + 1, bestY + 1, bestY - 1, bestY - 1};
                int maxTag = (curNetMana < maxManaCap - 120) ? 6 : 4;
                for (int ci = 0; ci < 9 && tagged < maxTag; ++ci) {
                    int tx = candX[ci];
                    int ty = candY[ci];
                    if (tx < 3 || ty < 3 || tx >= mapW - 3 || ty >= mapH - 3) continue;
                    if (!isTileDiggableForPlayer(cp->world, myTag, tx, ty, mapW, mapH, false)) continue;
                    if (hasTileDigTask(cp->cplayer, tx, ty)) continue;
                    if (isProtectedChokeWall(tactics, tx, ty)) continue;
                    // v28.0 Phase F11 (#63): Never tag isolated diagonal corners boxed off from own floor/tagged chain!
                    if (ci >= 5) {
                        bool orthoConn = false;
                        for (int od = 0; od < 4; ++od) {
                            int ox = tx + kDirs[od][0], oy = ty + kDirs[od][1];
                            if (hasTileDigTask(cp->cplayer, ox, oy)) { orthoConn = true; break; }
                            dk2::MyMapElement *ome = cp->world->v_getMapElem(ox, oy);
                            if (ome && (ome->_playerIdFFF & 0x0FFFu) == myTag
                                && isImpWalkableFloorOrBridge(cp->world, ome)) {
                                orthoConn = true; break;
                            }
                        }
                        if (!orthoConn) continue;
                    }
                    uint32_t packed = ((uint32_t) (uint16_t) ty << 16) | (uint16_t) tx;
                    dk2::GameAction act{};
                    act.data1 = packed;
                    act.data2 = packed;
                    act.data3 = 0;
                    act.actionKind = 40;
                    act.playerTagId = myTag;
                    if (cp->world->callActionHandler(&act) != 0) ++tagged;
                }
                if (tagged > 0) {
                    tactics->lastManaExpandDigTick = tick;
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] mana-expansion-focus: player=%d tick=%u tagged %d contiguous tile(s) "
                          "at (%d,%d) area=%d netMana=%d/%d",
                          (int) myTag, tick, tagged, bestX, bestY,
                          cp->cplayer->dungeonArea, curNetMana, maxManaCap);
                }
            }
        }
        // v29.0 A6-14 (W3): 100% Fair Portal & Vein Denial!
        // When we have >= 8 Imps, no Heart danger, and aren't sandwiched, deny explored neutral Portals
        // near a fairly discovered enemy Heart (enemyMemory.hasDiscoveredHeart) if enemies(r=6) == 0!
        bool antiSandwichDenial = false;
        if (countLivingHostileKeepers(cp) >= 2) {
            int ra = 0;
            for (int ai = 0; ai < 16; ++ai) {
                uint32_t rt = tactics->recentAttackerTick[ai];
                if (rt > 0u && tick >= rt && (tick - rt) <= 600u) ++ra;
            }
            antiSandwichDenial = (ra >= 2);
        }
        if (!tactics->situation.heartInDanger && !antiSandwichDenial && !freeImps.empty() && tendancySpeedLeft > 0
            && (int) cp->cplayer->GetNumberOfCreaturesOfType(1u) >= 8) {
            int visWD = 0, visHD = 0;
            const std::vector<uint8_t> &visD = getFairVisibilityGrid(cp, *tactics, 3, 5, visWD, visHD);
            int mapWD = cp->world->v_getCMapWidth_508FA0();
            int mapHD = cp->world->v_getCMapHeight_508FB0();
            uint16_t denyX = 0, denyY = 0;
            for (int ei = 0; ei < 16 && !denyX; ++ei) {
                const auto &em = tactics->enemyMemory[ei];
                if (!em.seen || !em.hasDiscoveredHeart) continue;
                int ex0 = std::max(2, (int) em.discoveredHeartX - 20);
                int ex1 = std::min(mapWD - 3, (int) em.discoveredHeartX + 20);
                int ey0 = std::max(2, (int) em.discoveredHeartY - 20);
                int ey1 = std::min(mapHD - 3, (int) em.discoveredHeartY + 20);
                for (int y = ey0; y <= ey1 && !denyX; ++y) {
                    for (int x = ex0; x <= ex1; ++x) {
                        if (!isTileExplored(*tactics, x, y)) continue;
                        dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                        if (!me) continue;
                        dk2::CRoom *pr = me->getRoom();
                        if (!pr || pr->destroyed || pr->typeId != CRoom_typeId_Entrance
                            || pr->playerId != dk2::g_neutralPlayerId) continue;
                        if (countFairEnemyCombatNearTile(cp, visD, visWD, visHD, x, y, 6) > 0) continue;
                        uint16_t dx = 0, dy = 0;
                        if (findValidDropTileAroundPoint(cp->world, cp->cplayer->f0_tagId, sampleImp,
                                                         (uint16_t) x, (uint16_t) y, 2, dx, dy)) {
                            denyX = dx;
                            denyY = dy;
                            break;
                        }
                    }
                }
            }
            if (denyX > 0 && safeMoveCreatureToTile(cp, sampleImp, denyX, denyY, "portal-denial")) {
                rememberImpMove(*tactics, sampleImp->f0_tagId, tick, true, 300);
                --tendancySpeedLeft;
                aiLog("[smart_ai] portal-denial: player=%d tick=%u imp=%d -> neutral Portal drop(%u,%u)",
                      (int) cp->cplayer->f0_tagId, tick, (int) sampleImp->f0_tagId,
                      (unsigned) denyX, (unsigned) denyY);
                return tendancySpeedLeft;
            }
        }
        return tendancySpeedLeft;
    }

    dk2::CCreature *bestImp = nullptr;
    int bestImpScore = INT32_MIN;
    for (dk2::CCreature *imp : freeImps) {
        if (!imp || imp->f3C_health <= 0 || cp->cplayer->hasThingInHand(imp->f0_tagId)) continue;
        bool isIdle = (imp->cstate.sub_478A20() == 5);
        int dSq = distanceToThreatSq(imp, bestVaultX, bestVaultY);
        int score = (isIdle ? 100000 : 0) - dSq;
        if (!bestImp || score > bestImpScore) {
            bestImp = imp;
            bestImpScore = score;
        }
    }
    if (!bestImp) return tendancySpeedLeft;

    uint16_t dropX = 0;
    uint16_t dropY = 0;
    if (!findValidDropTileAroundPoint(cp->world, cp->cplayer->f0_tagId, bestImp,
                                      bestVaultX, bestVaultY, 2, dropX, dropY)) {
        return tendancySpeedLeft;
    }

    bool moved = safeMoveCreatureToTile(cp, bestImp, dropX, dropY, "mana-tile-focus");
    constexpr uint32_t kCap = (uint32_t) (sizeof(tactics->manaTileImpCooldowns) / sizeof(tactics->manaTileImpCooldowns[0]));
    RecentImpMove &slot = tactics->manaTileImpCooldowns[tactics->manaTileImpCooldownNext % kCap];
    tactics->manaTileImpCooldownNext = (tactics->manaTileImpCooldownNext + 1u) % kCap;
    slot.tag = bestImp->f0_tagId;
    slot.tick = tick;
    slot.success = moved;
    slot.used = true;

    if (moved) {
        --tendancySpeedLeft;
        aiLog("[smart_ai] mana-tile-focus: player=%d tick=%u imp=%d -> neutral ManaVault(%u,%u) "
              "drop=%u,%u army=%d netMana=%d",
              cp->cplayer->f0_tagId, tick, bestImp->f0_tagId,
              (unsigned) bestVaultX, (unsigned) bestVaultY,
              (unsigned) dropX, (unsigned) dropY,
              livingArmy, playerNetManaPerSecond(cp));
    }

    return tendancySpeedLeft;
}

// ============================================================================
// v29.0 Block A6-5: Smart Imp Dig-Ferry (non-teleport Lv1-3 Imps, chebDist>=10,
// orthogonal walkable neighbor ONLY, 3-level combat parity, O(1) zero-BFS!)
// ============================================================================
char patch::smart_ai::detail::tickSmartImpDigFerry(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!patch::smart_ai::enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    if (!cp->cplayer->taskStack) return tendancySpeedLeft;
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (tactics->situation.heartInDanger) return tendancySpeedLeft;
    // v29.0 A6-13: Anti-Sandwich Turtle — keep Imps home when >=2 hostile Keepers raid our Heart!
    if (countLivingHostileKeepers(cp) >= 2) {
        int ra = 0;
        for (int ai = 0; ai < 16; ++ai) {
            uint32_t rt = tactics->recentAttackerTick[ai];
            if (rt > 0u && tick >= rt && (tick - rt) <= 600u) ++ra;
        }
        if (ra >= 2) return tendancySpeedLeft;
    }
    if (tactics->lastDigFerryTick != 0u && tick >= tactics->lastDigFerryTick
        && (tick - tactics->lastDigFerryTick) < 150u) {
        return tendancySpeedLeft;
    }
    tactics->lastDigFerryTick = tick;

    uint16_t myTag = cp->cplayer->f0_tagId;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    if (mapW <= 6 || mapH <= 6) return tendancySpeedLeft;

    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    // Level 2 Parity Gate: Full veto whenever ANY own unconscious body OR visible enemy unconscious body
    // (while our Prison has free capacity) exists on the map — 0xD8/0xD9 rescue & capture ALWAYS win!
    bool anyUnconsciousBody = false;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (c && !isWorker(c) && c->f3C_health > 0 && isUnconsciousBody(c) && c->beingDragged == 0) {
            anyUnconsciousBody = true;
            break;
        }
    }
    if (!anyUnconsciousBody) {
        RoomInventory pChk;
        collectRoomInventory(cp, pChk);
        if (pChk.prison.rooms > 0 && pChk.prison.used < pChk.prison.capacity) {
            for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && !anyUnconsciousBody; ) {
                auto *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                if (!other) break;
                pTag = other->nextIdx;
                if (other == cp->cplayer || !cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
                for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
                    if (!ec || isWorker(ec) || ec->f3C_health <= 0 || !isUnconsciousBody(ec) || ec->beingDragged != 0) continue;
                    int ex = (int) (ec->f16_pos.x >> 12), ey = (int) (ec->f16_pos.y >> 12);
                    if (isGridCellVisible(visGrid, visW, visH, ex, ey)) {
                        anyUnconsciousBody = true;
                        break;
                    }
                }
            }
        }
    }
    if (anyUnconsciousBody) return tendancySpeedLeft;

    bool combatOrCta = hasRealCombatImpl(cp) || ((cp->flags & MCPF_CallToArmsInUse) != 0) || tactics->fairCtaActive;
    int totalImps = 0;
    int readyImpsCount = 0;
    std::vector<dk2::CCreature *> walkImps;
    walkImps.reserve(16);

    auto impNearValuable = [&](int ix, int iy) -> bool {
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                int nx = ix + dx, ny = iy + dy;
                if (nx < 1 || ny < 1 || nx >= mapW - 1 || ny >= mapH - 1) continue;
                dk2::MyMapElement *me = cp->world->v_getMapElem(nx, ny);
                if (!me) continue;
                if (me->arr6DA4A8_idx == kTerrainGold || me->arr6DA4A8_idx == kTerrainGems
                    || me->arr6DA4A8_idx == kTerrainNeutralManaVault) {
                    return true;
                }
            }
        }
        return false;
    };

    // Pre-collect own Imp coords & visible hostile combat coords ONCE on stack (O(1) inside evalDigTile -> 0 TPS overhead!)
    int ownImpX[32], ownImpY[32];
    int ownImpCnt = 0;
    for (dk2::CCreature *ic : safeOwnedCreatures(cp->cplayer)) {
        if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || !ic->_belongsTo((int16_t) myTag)) continue;
        int ix = (int) (ic->f16_pos.x >> 12), iy = (int) (ic->f16_pos.y >> 12);
        if (ownImpCnt < 32) { ownImpX[ownImpCnt] = ix; ownImpY[ownImpCnt] = iy; ++ownImpCnt; }
        ++totalImps;
        if (ic->carryingId != 0 || ic->draggingId != 0 || ic->isInBattleFlag != 0) continue;
        if (cp->cplayer->hasThingInHand(ic->f0_tagId) || (ic->stateFlags & 0x00200001u) != 0) continue;
        if (isUnconsciousBody(ic) || ic->cstate.currentStateId == 0x4C
            || ic->cstate.currentStateId == 51 || ic->cstate.currentStateId == 52
            || ic->cstate.currentStateId == 193) continue;
        if (creatureHealthPercent(ic) < 70) continue;
        ++readyImpsCount;
        // Strictly NEVER ferry Lv4+ Teleport Imps (they teleport faster than 28t drop-stun and stay in rescue reserve!)
        if (ic->level >= 4) continue;
        // Protect Imps training in TrainingRoom (zero conflict with imp-lv4-train!)
        if (isValidRoomTag(ic->roomId)) {
            const dk2::CRoom *irm = (const dk2::CRoom *) dk2::sceneObjects[ic->roomId];
            if (irm && irm->typeId == kRoomTraining) continue;
        }
        if (wasRecentlyImpMoved(*tactics, ic->f0_tagId, tick, 150)
            || wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, ic->f0_tagId, tick, 150u)
            || isImpOnProtectedTask(*tactics, ic, tick)) continue;
        // v29.0 A11-20: Never steal an Imp actively digging/adjacent to a tagged taskList[1] tile!
        bool adjDigTask = false;
        for (int dyT = -1; dyT <= 1 && !adjDigTask; ++dyT) {
            for (int dxT = -1; dxT <= 1 && !adjDigTask; ++dxT) {
                if (hasTileDigTask(cp->cplayer, ix + dxT, iy + dyT)) adjDigTask = true;
            }
        }
        if (adjDigTask) continue;
        if (impNearValuable(ix, iy)) continue;
        walkImps.push_back(ic);
    }
    if (walkImps.empty()) return tendancySpeedLeft;

    // Level 1 Parity Gate: During combat/CTA, keep max(2, totalImps/3) Imps untouched in reserve!
    int combatReserve = combatOrCta ? std::max(2, totalImps / 3) : 0;
    if (readyImpsCount <= combatReserve) return tendancySpeedLeft;

    int visEnX[64], visEnY[64];
    int visEnCnt = 0;
    for (uint16_t pTagE = cp->world->playerList.allocatedList; pTagE != 0 && visEnCnt < 64; ) {
        auto *otherE = (dk2::CPlayer *) getSceneObjectSafe(pTagE);
        if (!otherE) break;
        pTagE = otherE->nextIdx;
        if (otherE == cp->cplayer || otherE->status != 0 || !cp->cplayer->fun_4BF390(otherE->f0_tagId)) continue;
        for (dk2::CCreature *ec : safeOwnedCreatures(otherE)) {
            if (!ec || isWorker(ec) || ec->f3C_health <= 0 || isUnconsciousBody(ec) || isEnemyHiddenOrCaptive(ec)) continue;
            int ex = (int) (ec->f16_pos.x >> 12), ey = (int) (ec->f16_pos.y >> 12);
            if (isGridCellVisible(visGrid, visW, visH, ex, ey) && visEnCnt < 64) {
                visEnX[visEnCnt] = ex; visEnY[visEnCnt] = ey; ++visEnCnt;
            }
        }
    }

    // Collect up to 24 O(1) dig/gold task candidates from taskStack (zero BFS!)
    struct DigTarget {
        int tx = 0, ty = 0;
        uint16_t dropX = 0, dropY = 0;
        int tierPrio = 0;
    };
    DigTarget bestTgt{};
    static const int kO4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int money = cp->cplayer->money;

    auto evalDigTile = [&](int tx, int ty, int basePrio) {
        if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) return;
        if (basePrio <= bestTgt.tierPrio) return;
        if (combatOrCta && basePrio < 100) return;  // Level 1: Tier S ONLY during combat/CTA!
        if (isTileInDigDangerZone(*tactics, tx, ty, tick, 6)
            || isTileOrWorkPosInFiringZone(*tactics, tx, ty, tick)) return;
        int enRad = combatOrCta ? 8 : 6;
        for (int ei = 0; ei < visEnCnt; ++ei) {
            if (std::max(std::abs(visEnX[ei] - tx), std::abs(visEnY[ei] - ty)) <= enRad) return;
        }
        // Skip if >= 2 own Imps are already working within r <= 3
        int nearImps = 0;
        for (int ii = 0; ii < ownImpCnt; ++ii) {
            if (std::max(std::abs(ownImpX[ii] - tx), std::abs(ownImpY[ii] - ty)) <= 3 && ++nearImps >= 2) return;
        }
        // Strictly pick 1 of the 4 ORTHOGONAL own walkable neighbors (NEVER drop across a wall!)
        for (int d = 0; d < 4; ++d) {
            int nx = tx + kO4[d][0], ny = ty + kO4[d][1];
            if (nx < 1 || ny < 1 || nx >= mapW - 1 || ny >= mapH - 1) continue;
            if (dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) walkImps[0], nx, ny)) {
                if (basePrio > bestTgt.tierPrio) {
                    bestTgt.tx = tx;
                    bestTgt.ty = ty;
                    bestTgt.dropX = (uint16_t) nx;
                    bestTgt.dropY = (uint16_t) ny;
                    bestTgt.tierPrio = basePrio;
                }
                return;
            }
        }
    };

    int scanned = 0;
    for (uint8_t listIdx : {2u, 1u}) {
        dk2::MyTask task{};
        if (cp->cplayer->taskStack->numberInTaskList[listIdx] > 0
            && cp->cplayer->taskStack->getTaskByListHeadIdx(listIdx, (char *) &task)) {
            int g = 0;
            do {
                int tx = (int) task.positionX, ty = (int) task.positionY;
                if (tx >= 2 && ty >= 2 && tx < mapW - 2 && ty < mapH - 2) {
                    dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                    int prio = 45;
                    if (me && me->arr6DA4A8_idx == kTerrainGems) prio = 100;
                    else if (listIdx == 2u && money < 4000) prio = 100;
                    else if (listIdx == 2u && tick < 6000u) prio = 75;
                    else if (tactics->parallelRoomType != 0u
                             && tx >= tactics->parallelRoomX0 && tx < tactics->parallelRoomX0 + tactics->parallelRoomSide
                             && ty >= tactics->parallelRoomY0 && ty < tactics->parallelRoomY0 + tactics->parallelRoomSide) {
                        prio = (tactics->parallelRoomType == CRoom_typeId_Library
                                || tactics->parallelRoomType == CRoom_typeId_CombatPit
                                || tactics->parallelRoomType == CRoom_typeId_TortureRoom) ? 100 : 75;
                    } else if (tactics->routeOrder.active && tactics->routeOrder.obstacleKind == 2u
                               && std::max(std::abs(tx - (int) tactics->routeOrder.breachX),
                                           std::abs(ty - (int) tactics->routeOrder.breachY)) <= 4) {
                        prio = 75;
                    }
                    evalDigTile(tx, ty, prio);
                }
                if (++scanned >= 24) break;
            } while (++g < 32 && cp->cplayer->taskStack->getTaskByIdx(task.id, &task));
        }
        if (scanned >= 24) break;
    }

    if (bestTgt.tierPrio == 0) return tendancySpeedLeft;

    // Pick best walking Lv1-3 Imp with chebDist >= 10 to dropX/dropY (drop-stun ~28t < 10*7t walking!)
    dk2::CCreature *bestImp = nullptr;
    int bestImpScore = INT32_MIN;
    for (dk2::CCreature *ic : walkImps) {
        int ix = (int) (ic->f16_pos.x >> 12), iy = (int) (ic->f16_pos.y >> 12);
        int d = std::max(std::abs(ix - (int) bestTgt.dropX), std::abs(iy - (int) bestTgt.dropY));
        if (d < 10) continue;
        bool isIdle = (ic->cstate.sub_478A20() == 5);
        int sc = (isIdle ? 5000 : 0) + d * 20;
        if (sc > bestImpScore) {
            bestImpScore = sc;
            bestImp = ic;
        }
    }
    if (!bestImp) return tendancySpeedLeft;

    if (safeMoveCreatureToTile(cp, bestImp, bestTgt.dropX, bestTgt.dropY, "imp-dig-ferry")) {
        rememberImpMove(*tactics, bestImp->f0_tagId, tick, true, 90);
        --tendancySpeedLeft;
        aiLog("[smart_ai] imp-dig-ferry: player=%d tick=%u imp=%d(lv%d) -> (%u,%u) for dig(%d,%d) tier=%d",
              (int) myTag, tick, (int) bestImp->f0_tagId, (int) bestImp->level,
              (unsigned) bestTgt.dropX, (unsigned) bestTgt.dropY, bestTgt.tx, bestTgt.ty, bestTgt.tierPrio);
    }
    return tendancySpeedLeft;
}

// ============================================================================
// v29.0 Block A10-9: Dedicated Rear Library Scholar Placement During Distant Combat!
// Closes the 90.4% rsch==0 research stall in protracted 3P/4P wars (28,658t silence!)
// with a dedicated 1-action slot (90t CD, strictly !heartInDanger, strictly safe rear casters!).
// ============================================================================
char patch::smart_ai::tickRearLibraryDuringDistantCombat(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartRoleMicro() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics || tactics->situation.heartInDanger) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    // v29.0 A12+-2: Fast 45u pre-gate BEFORE countActiveResearchers; 90u when activeResNow > 0, 45u when == 0!
    // Backoff derived from rearLibCd so empty passes ALWAYS wait 30t (never 20Hz spin!).
    if (tactics->lastRearLibTick != 0u && tick >= tactics->lastRearLibTick
        && (tick - tactics->lastRearLibTick) < 45u) {
        return tendancySpeedLeft;
    }
    if (!playerHasPendingResearch(cp)) return tendancySpeedLeft;
    int activeResNow = countActiveResearchers(cp->cplayer);
    if (activeResNow >= 2) return tendancySpeedLeft;
    uint32_t rearLibCd = (activeResNow == 0) ? 45u : 90u;
    if (tactics->lastRearLibTick != 0u && tick >= tactics->lastRearLibTick
        && (tick - tactics->lastRearLibTick) < rearLibCd) {
        return tendancySpeedLeft;
    }
    if (!hasFreeLibraryBookcaseSlotCached(cp)) return tendancySpeedLeft;

    uint32_t emptyBackoffTick = (rearLibCd > 30u && tick > (rearLibCd - 30u))
                                ? (tick - (rearLibCd - 30u)) : tick;
    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, 16);
    dk2::CRoom *safeLib = findBestSafeOwnRoom(cp, CRoom_typeId_Library, true, false, hotPoints, hotCount, tick);
    if (!safeLib || safeLib->functional == 0) {
        tactics->lastRearLibTick = emptyBackoffTick;
        return tendancySpeedLeft;
    }

    // v29.0 A11-2: Resolve active CTA coordinates so distant offensive CTA (dCta > 20 from Library) does NOT
    // block Warlocks with InCallToArms bit (0x00100000) from being returned to Library!
    bool distantCtaActive = false;
    if ((cp->flags & MCPF_CallToArmsInUse) != 0) {
        int ctaX = (tactics->fairCtaTargetX > 0) ? (int) tactics->fairCtaTargetX : (int) (cp->callToArmsPos.x >> 12);
        int ctaY = (tactics->fairCtaTargetY > 0) ? (int) tactics->fairCtaTargetY : (int) (cp->callToArmsPos.y >> 12);
        if (ctaX > 0 && ctaY > 0
            && std::max(std::abs(ctaX - (int) safeLib->centrePos.x),
                        std::abs(ctaY - (int) safeLib->centrePos.y)) > 20) {
            distantCtaActive = true;
        }
    }
    uint32_t stateMask = distantCtaActive ? 0x00208001u : 0x00308001u;

    uint16_t myTag = cp->cplayer->f0_tagId;
    dk2::CCreature *bestCaster = nullptr;
    int bestSc = INT32_MIN;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
        if (!creatureHasJob(c, kJobResearch)) continue;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
        if (c->isInBattleFlag != 0 || isCreatureInCombatPit(c)) continue;
        if ((c->stateFlags & stateMask) != 0u) continue;
        if (isUnconsciousBody(c) || c->cstate.currentStateId == 0x4C
            || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52
            || c->cstate.currentStateId == 193) continue;
        if (c->roomId == safeLib->f0_tagId) continue;
        if (isValidRoomTag(c->roomId)) {
            const dk2::CRoom *curRm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (curRm && curRm->typeId == CRoom_typeId_Library) continue;
        }
        if (creatureHealthPercent(c) < 60) continue;
        if (isWoundedRecoveryActive(cp, c) || wasRecentlyEvacuated(*tactics, c->f0_tagId, tick)) continue;
        if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, c->f0_tagId, tick, 90u)) continue;
        if (wasTagOnCooldown(tactics->roleMicroCooldowns, c->f0_tagId, tick, 180u)) continue;
        if (hotCount > 0 && isNearAnyHotPoint(c, hotPoints, hotCount, 10)) continue;
        int sc = (int) c->level * 120 + (c->cstate.sub_478A20() == 5 ? 300 : 0)
                 + (isWarlockCreature(c) || isHeroWizard(c) ? 200 : 0);
        if (sc > bestSc) {
            bestSc = sc;
            bestCaster = c;
        }
    }
    if (!bestCaster) {
        tactics->lastRearLibTick = emptyBackoffTick;
        return tendancySpeedLeft;
    }
    tactics->lastRearLibTick = tick;

    uint16_t dx = 0, dy = 0;
    if (findValidRoomDropTile(cp->world, myTag, bestCaster, safeLib, dx, dy)
        && safeMoveCreatureToTile(cp, bestCaster, dx, dy, "rear-combat-library")) {
        recordTagCooldown(tactics->roleMicroCooldowns, tactics->roleMicroCooldownNext,
                          bestCaster->f0_tagId, tick, true);
        --tendancySpeedLeft;
        aiLog("[smart_ai] role-micro: rear-combat-library player=%d tick=%u tag=%d lvl=%d -> Library(roomTag=%u) at %u,%u",
              (int) myTag, tick, (int) bestCaster->f0_tagId, (int) bestCaster->level,
              (unsigned) safeLib->f0_tagId, (unsigned) dx, (unsigned) dy);
    }
    return tendancySpeedLeft;
}

// ============================================================================
// v29.0 Block A7-4: Release Imps Trapped Inside Own CombatPit / Prison!
// Tracks stuck Imps (impStuck[8], >= 90t on same tile, accounts for doorLock!=0),
// skips busy/dragging/fighting/0x4C Imps, and moves them to nearest safe tile outside!
// ============================================================================
char patch::smart_ai::detail::tickReleaseTrappedImps(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!patch::smart_ai::enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;
    uint32_t tick = cp->world->getGameTick();
    if (tactics->lastStuckImpCheckTick != 0u && tick >= tactics->lastStuckImpCheckTick
        && (tick - tactics->lastStuckImpCheckTick) < 60u) {
        return tendancySpeedLeft;
    }
    tactics->lastStuckImpCheckTick = tick;

    uint16_t myTag = cp->cplayer->f0_tagId;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    static const int kO4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

    // v29.0 A11-22: Clear impStuck[8] entries for Imps that already exited CombatPit/Prison or died!
    for (int si = 0; si < 8; ++si) {
        uint16_t stTag = tactics->impStuck[si].tag;
        if (stTag == 0u) continue;
        bool stillInPitOrPris = false;
        if (isValidCreatureTag(stTag)) {
            auto *sc = (dk2::CCreature *) dk2::sceneObjects[stTag];
            if (sc && sc->f3C_health > 0 && sc->_belongsTo((int16_t) myTag) && isValidRoomTag(sc->roomId)) {
                const dk2::CRoom *srm = (const dk2::CRoom *) dk2::sceneObjects[sc->roomId];
                if (srm && !srm->destroyed && (srm->typeId == kRoomCombatPit || srm->typeId == CRoom_typeId_Prison)) {
                    stillInPitOrPris = true;
                }
            }
        }
        if (!stillInPitOrPris) tactics->impStuck[si] = {};
    }

    for (dk2::CCreature *ic : safeOwnedCreatures(cp->cplayer)) {
        if (tendancySpeedLeft <= 0) break;
        if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || !ic->_belongsTo((int16_t) myTag)) continue;
        if (cp->cplayer->hasThingInHand(ic->f0_tagId) || ic->draggingId != 0 || ic->isInBattleFlag != 0) continue;
        if (isUnconsciousBody(ic) || ic->cstate.currentStateId == 0x4C
            || (ic->stateFlags & 0x00200001u) != 0u) continue;
        if (!isValidRoomTag(ic->roomId)) continue;
        const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[ic->roomId];
        if (!rm || rm->destroyed || rm->playerId != myTag) continue;
        if (rm->typeId != kRoomCombatPit && rm->typeId != CRoom_typeId_Prison) continue;

        int ix = (int) (ic->f16_pos.x >> 12);
        int iy = (int) (ic->f16_pos.y >> 12);
        // Check if surrounded or blocked (walkable interior room tiles count as clear unless door-locked!)
        bool hasClearExit = false;
        int interiorSameRoomNbrs = 0;
        for (int d = 0; d < 4; ++d) {
            int nx = ix + kO4[d][0], ny = iy + kO4[d][1];
            if (nx < 1 || ny < 1 || nx >= mapW - 1 || ny >= mapH - 1) continue;
            if (isSolidOrBlockedTile(cp->world, nx, ny)) continue;
            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
            if (!nme) continue;
            if ((nme->_roomIdFFF & 0x0FFFu) == rm->f0_tagId) { ++interiorSameRoomNbrs; continue; }
            bool lockedDoor = false;
            if (nme->sub_454110()) {
                int pGuardD = 0;
                for (uint16_t pTagD = cp->world->playerList.allocatedList; pTagD != 0 && !lockedDoor && pGuardD < 32; ++pGuardD) {
                    auto *plD = (dk2::CPlayer *) getSceneObjectSafe(pTagD);
                    if (!plD) break;
                    uint16_t nextPD = plD->nextIdx;
                    uint16_t dTag = (uint16_t) plD->ownedDoor_first;
                    for (int dg = 0; dg < 64 && dTag > 0 && dTag < 4096; ++dg) {
                        auto *dr = (dk2::CDoor *) getSceneObjectSafe(dTag);
                        if (!dr) break;
                        if ((int) (dr->f16_pos.x >> 12) == nx && (int) (dr->f16_pos.y >> 12) == ny
                            && (dr->doorLock != 0 || plD->f0_tagId != myTag)) {
                            lockedDoor = true; break;
                        }
                        if (dr->fC_playerNodeY == dTag) break;
                        dTag = dr->fC_playerNodeY;
                    }
                    if (nextPD == pTagD) break;
                    pTagD = nextPD;
                }
            }
            if (!lockedDoor) { hasClearExit = true; break; }
        }
        if (interiorSameRoomNbrs >= 3) hasClearExit = true;  // Interior room slab, not trapped at rim!
        // Track per-Imp stuck timer in impStuck[8]
        int slotIdx = -1;
        for (int si = 0; si < 8; ++si) {
            if (tactics->impStuck[si].tag == ic->f0_tagId) { slotIdx = si; break; }
        }
        if (slotIdx < 0) {
            for (int si = 0; si < 8; ++si) {
                if (tactics->impStuck[si].tag == 0u || tick >= tactics->impStuck[si].sinceTick + 600u) {
                    slotIdx = si; break;
                }
            }
            if (slotIdx < 0) slotIdx = 0;
            tactics->impStuck[slotIdx] = {ic->f0_tagId, (int16_t) ix, (int16_t) iy, tick};
            continue;
        }
        auto &st = tactics->impStuck[slotIdx];
        if (std::abs((int) st.x - ix) > 1 || std::abs((int) st.y - iy) > 1) {
            st.x = (int16_t) ix; st.y = (int16_t) iy; st.sinceTick = tick;
            continue;
        }
        if (hasClearExit && (tick < st.sinceTick || (tick - st.sinceTick) < 180u)) continue;
        if (!hasClearExit && (tick < st.sinceTick || (tick - st.sinceTick) < 90u)) continue;

        uint16_t destX = 0, destY = 0;
        bool foundOut = false;
        // Prefer nearest walkable own tile OUTSIDE this Pit/Prison (fallback: Heart)
        for (int r = 2; r <= 6 && !foundOut; ++r) {
            for (int dy = -r; dy <= r && !foundOut; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                    int tx = ix + dx, ty = iy + dy;
                    if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) continue;
                    dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                    if (!me || (me->_roomIdFFF & 0x0FFFu) == rm->f0_tagId) continue;
                    if (dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) ic, tx, ty)) {
                        destX = (uint16_t) tx; destY = (uint16_t) ty; foundOut = true; break;
                    }
                }
            }
        }
        if (!foundOut && heart) {
            foundOut = findValidDropTileAroundPoint(cp->world, myTag, ic, heart->x, heart->y, 3, destX, destY);
        }
        if (foundOut && safeMoveCreatureToTile(cp, ic, destX, destY, "trapped-imp-rescue")) {
            rememberImpMove(*tactics, ic->f0_tagId, tick, true, 90);
            st.tag = 0u;
            --tendancySpeedLeft;
            aiLog("[smart_ai] trapped-imp-rescue: player=%d tick=%u imp=%d freed from %s -> (%u,%u)",
                  (int) myTag, tick, (int) ic->f0_tagId, friendlyRoomName((int) rm->typeId),
                  (unsigned) destX, (unsigned) destY);
            break;
        }
    }
    return tendancySpeedLeft;
}

bool patch::smart_ai::fairRoomPayment() {
    return o_fair_room_payment.get();
}

bool patch::smart_ai::fairHandDrops() {
    return o_fair_hand_drops.get();
}

bool patch::smart_ai::disableMapAiLevelOverride() {
    return o_disable_map_ai_level_override.get();
}

bool patch::smart_ai::fairImprisonToggle() {
    return o_fair_imprison_toggle.get();
}

bool patch::smart_ai::fairVisionGold() {
    return o_fair_vision_gold.get();
}

bool patch::smart_ai::fairVisionRooms() {
    return o_fair_vision_rooms.get();
}

bool patch::smart_ai::fairVisionAttacks() {
    return o_fair_vision_attacks.get();
}

bool patch::smart_ai::fairSightOfEvil() {
    return o_fair_sight_of_evil.get();
}

bool patch::smart_ai::fairCallToArms() {
    return o_fair_call_to_arms.get();
}

bool patch::smart_ai::fairStaticMapBriefing() {
    return enabled() && o_fair_static_map_briefing.get();
}

bool patch::smart_ai::hasPendingResearch(dk2::MyComputerPlayer *cp) {
    return playerHasPendingResearch(cp);
}

