#include "smart_ai_internal.h"

using namespace patch::smart_ai::detail;

bool patch::smart_ai::prisonTorturePipeline() {
    return o_prison_torture_pipeline.get();
}

int patch::smart_ai::prisonTortureCooldownTicks() {
    return std::clamp(o_prison_torture_cooldown_ticks.get(), 30, 36000);
}

bool patch::smart_ai::tortureHealOnce() {
    return o_torture_heal_once.get();
}

int patch::smart_ai::tortureHealHpPercent() {
    return std::clamp(o_torture_heal_hp_percent.get(), 1, 90);
}

int patch::smart_ai::tortureHealMinMana() {
    return std::clamp(o_torture_heal_min_mana.get(), 0, 500000);
}

int patch::smart_ai::tortureHealCooldownTicks() {
    return std::clamp(o_torture_heal_cooldown_ticks.get(), 0, 36000);
}

char patch::smart_ai::tickPrisonTorturePipeline(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || (!prisonTorturePipeline() && !tortureHealOnce())) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.prisonTortureInitLogged) {
        g_aiState.prisonTortureInitLogged = true;
        aiLog("[smart_ai] prison-torture enabled: origHandler=0x005006D0, tortureDevice=(0x00454110|0x00454230), "
              "isTortured=0x00485210, healRule=0x00517800(spell=10, validate=0x004BBA40, cast=0x004BBF90) | "
              "pipeline=%d cooldown=%d healOnce=%d hp=%d%% minMana=%d healCooldown=%d",
              (int) prisonTorturePipeline(), prisonTortureCooldownTicks(),
              (int) tortureHealOnce(), tortureHealHpPercent(), tortureHealMinMana(),
              tortureHealCooldownTicks());
    }

    HotPoint ptHotPoints[16];
    int ptHotCount = collectHotPoints(cp, ptHotPoints, (int) (sizeof(ptHotPoints) / sizeof(ptHotPoints[0])));
    std::vector<dk2::CRoom *> prisons;
    std::vector<dk2::CRoom *> tortureRooms;
    bool anyTortureRoomExists = false;
    uint16_t roomTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(roomTag); ++guard) {
        dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
        uint16_t nextTag = room->playerRoomListNodeY;
        if (!room->destroyed && !room->beingDeleted && room->playerId == cp->cplayer->f0_tagId) {
            if (room->typeId == CRoom_typeId_Prison) {
                prisons.push_back(room);
            } else if (room->typeId == CRoom_typeId_TortureRoom && room->functional != 0) {
                anyTortureRoomExists = true;
                if (isRoomSafeForNonCombat(cp, room, ptHotPoints, ptHotCount, tick)) {
                    tortureRooms.push_back(room);
                }
            }
        }
        if (nextTag == roomTag) break;
        roomTag = nextTag;
    }

    // Part A: Prison -> Torture Chamber transfer.
    if (prisonTorturePipeline() && tendancySpeedLeft > 0 && !prisons.empty()) {
        int transferCooldown = prisonTortureCooldownTicks();
        bool onCooldown = tactics->prisonTransferAttempted
                          && tick >= tactics->lastPrisonTransferTick
                          && (int32_t) (tick - tactics->lastPrisonTransferTick) < transferCooldown;
        if (!onCooldown) {
            uint32_t minDropWait = smartEndgameEconomy() ? 120u : 300u;
            int maxTransfers = (smartEndgameEconomy() && tendancySpeedLeft >= 2) ? 2 : 1;
            struct PrisonerChoice {
                dk2::CCreature *creature = nullptr;
                dk2::CRoom *prison = nullptr;
                int level = 1;
                int combatScore = 0;
                int hpPercent = 100;
                bool isGoodHero = false;
            };
            std::vector<PrisonerChoice> candidates;
            for (dk2::CRoom *prison : prisons) {
                uint16_t cTag = prison->creatureList;
                for (int guard = 0; guard < 128 && isValidCreatureTag(cTag); ++guard) {
                    dk2::CCreature *creature = (dk2::CCreature *) dk2::sceneObjects[cTag];
                    uint16_t nextCTag = creature->roomNodeY;
                    if (creature->f3C_health > 0 && creature->creatureData
                        && cp->cplayer->fun_4BF390(creature->f24_playerId) != 0
                        && (creature->lastDroppedCounter > minDropWait || tick <= minDropWait)
                        && !cp->cplayer->hasThingInHand(creature->f0_tagId)
                        && creature->cstate.currentStateId != 76
                        && !creature->fun_48F350()
                        && creature->_belongsTo((int16_t) cp->cplayer->f0_tagId)) {
                        PrisonerChoice choice;
                        choice.creature = creature;
                        choice.prison = prison;
                        choice.level = (int) creature->level;
                        choice.combatScore = (int) creaturePowerTier(creature->typeId, (int) creature->level);
                        choice.hpPercent = creatureHealthPercent(creature);
                        choice.isGoodHero = (creature->f24_playerId == dk2::g_goodPlayerId);
                        candidates.push_back(choice);
                    }
                    if (nextCTag == cTag) break;
                    cTag = nextCTag;
                }
            }

            if (!candidates.empty()) {
                if (tortureRooms.empty()) {
                    if (shouldLogThrottled(tactics->prisonSkipLogged, tactics->lastPrisonSkipLogTick, tick, 300u)) {
                        aiLog("[smart_ai] prison-torture skip: player=%d tick=%u reason=%s "
                              "eligiblePrisoners=%d",
                              cp->cplayer->f0_tagId, tick,
                              anyTortureRoomExists ? "torture-room-unsafe" : "no-torture-room",
                              (int) candidates.size());
                    }
                } else {
                    std::sort(candidates.begin(), candidates.end(),
                              [](const PrisonerChoice &a, const PrisonerChoice &b) {
                                  // v22.6: Prioritize high-value Heroes (Bosses > Wizard/Monk/Knight/Giant > Elf/Fairy)
                                  // so elite Good forces ALWAYS get the first TortureRoom racks!
                                  int aTier = heroConversionTier(a.creature->typeId);
                                  int bTier = heroConversionTier(b.creature->typeId);
                                  int aEff = a.level + (aTier > 0 ? aTier : (a.isGoodHero ? 2 : 0));
                                  int bEff = b.level + (bTier > 0 ? bTier : (b.isGoodHero ? 2 : 0));
                                  if (aEff != bEff) return aEff > bEff;
                                  if (a.combatScore != b.combatScore) return a.combatScore > b.combatScore;
                                  return a.hpPercent > b.hpPercent;
                              });
                    int freeTortureRacks = 0;
                    for (dk2::CRoom *tr : tortureRooms) {
                        freeTortureRacks += std::max(0, (int) tr->totalCapacity - (int) tr->usedCreatureCapacity);
                    }
                    int transfersDone = 0;
                    bool fullLogged = false;
                    uint16_t usedTortureTags[8] = {};
                    int usedTortureCount = 0;
                    for (const PrisonerChoice &best : candidates) {
                        if (transfersDone >= maxTransfers || tendancySpeedLeft <= 0) break;
                        // v26.0 Wave 4H-A (#79) + v29.0 A6-14 (Zero-Wage Skeleton Flood):
                        // On poor non-gem maps / NecroLord, ALWAYS keep Lv 1-2 fodder (rawPower < 500 & heroTier < 3,
                        // incl. Goblin/Troll/Firefly/Dwarf/Thief) in Prison to starve into free 0-wage Skeletons!
                        uint8_t bTid = best.creature->typeId;
                        bool poorOrNecroSkel = (tactics->synergy.necroWeight >= 55)
                                               || (!tactics->gemEconomyOnline && !tactics->hasSafeGem
                                                   && (tactics->economyTier == PlayerTactics::EconomyTier::Poor
                                                       || tactics->safeEcoDeficitMode
                                                       || cp->cplayer->money < 6000));
                        bool isLowFodderAll = (best.level <= 2 && rawPower1v1(bTid, best.level) < 500
                                               && heroConversionTier(bTid) < 3);
                        bool isLowFiller = (best.level <= 2 && (bTid == 7 || bTid == 10 || bTid == 12));
                        // v31.0 Wave E12-2: Under !enableDoors() && !enableTraps(), never torture Lv1-2 Trolls (typeId==10) —
                        // let them starve in Prison into free 0-wage Skeletons!
                        if (!enableDoors() && !enableTraps() && bTid == 10u && best.level <= 2) {
                            if (tactics->lastE12TrollLeanLogTick == 0u || tick < tactics->lastE12TrollLeanLogTick
                                || (tick - tactics->lastE12TrollLeanLogTick) >= 600u) {
                                tactics->lastE12TrollLeanLogTick = tick;
                                aiLog("[smart_ai] [e12-troll-lean] player=%d tick=%u action=torture-skip tag=%d lvl=%d",
                                      (int) cp->cplayer->f0_tagId, tick, (int) best.creature->f0_tagId, best.level);
                            }
                            continue;
                        }
                        if (poorOrNecroSkel && isLowFodderAll) {
                            continue;
                        }
                        if (isLowFiller && (freeTortureRacks - transfersDone) <= 1) {
                            continue;
                        }
                        dk2::CRoom *targetTorture = nullptr;
                        dk2::Vec3i dropPos = {0, 0, 0};
                        uint8_t dropTileX = 0;
                        uint8_t dropTileY = 0;
                        for (dk2::CRoom *room : tortureRooms) {
                            // v29.0 Stage 1 (#1): Max 1 prisoner dropped into the same TortureRoom per tick
                            // so the engine registers rack occupancy before a second transfer!
                            bool alreadyUsedRoom = false;
                            for (int ut = 0; ut < usedTortureCount; ++ut) {
                                if (usedTortureTags[ut] == room->f0_tagId) { alreadyUsedRoom = true; break; }
                            }
                            if (alreadyUsedRoom) continue;
                            if (findFreeTortureSlab(cp->world, room, dropPos, dropTileX, dropTileY)) {
                                targetTorture = room;
                                break;
                            }
                        }

                        if (!targetTorture) {
                            if (transfersDone == 0 && !fullLogged
                                && shouldLogThrottled(tactics->prisonSkipLogged, tactics->lastPrisonSkipLogTick, tick, 300u)) {
                                fullLogged = true;
                                aiLog("[smart_ai] prison-torture skip: player=%d tick=%u reason=torture-room-full "
                                      "eligiblePrisoners=%d tortureRooms=%d",
                                      cp->cplayer->f0_tagId, tick, (int) candidates.size(), (int) tortureRooms.size());
                            }
                            break;
                        }

                        // v28.0 Phase F8 (#32): Never pick up prisoner while hand already holds another object!
                        if (cp->cplayer->thingsInHand_count != 0) break;

                        tactics->prisonTransferAttempted = true;
                        tactics->lastPrisonTransferTick = tick;

                        cp->cplayer->fun_4BFBD0(best.creature);
                        cp->cplayer->takeThingInHand(best.creature->f0_tagId);
                        if (cp->cplayer->hasThingInHand(best.creature->f0_tagId)) {
                            uint16_t dir = 0;
                            cp->cplayer->dropThingFromHand(&dropPos, &dir);
                            if (!cp->cplayer->hasThingInHand(best.creature->f0_tagId)) {
                                invalidateTickCaches(cp);
                                if (usedTortureCount < 8) usedTortureTags[usedTortureCount++] = targetTorture->f0_tagId;
                                ++transfersDone;
                                --tendancySpeedLeft;
                                aiLog("[smart_ai] prison-torture: player=%d tick=%u moved prisonerTag=%d "
                                      "type=%u level=%d hp=%d%% prisonTag=%d -> tortureTag=%d slab=%u,%u",
                                      cp->cplayer->f0_tagId, tick, best.creature->f0_tagId,
                                      (unsigned) best.creature->typeId, best.level, best.hpPercent,
                                      best.prison->f0_tagId, targetTorture->f0_tagId,
                                      (unsigned) dropTileX, (unsigned) dropTileY);
                                // v30.0 Wave E5-5 (BUG-S3-04): Removed dead immediate-on-rack heal block
                                // (Part B heals safely on t+1 with full A15-8 Horny/mana reserve guards!).
                            } else {
                                // Safely return to the Prison center so the creature cannot stay stuck in hand.
                                dk2::Vec3i fallbackPos = {
                                    ((int) best.prison->centrePos.x << 12) + 2048,
                                    ((int) best.prison->centrePos.y << 12) + 2048,
                                    0
                                };
                                uint16_t fallbackDir = 0;
                                cp->cplayer->dropThingFromHand(&fallbackPos, &fallbackDir);
                                aiLog("[smart_ai] prison-torture: player=%d tick=%u drop failed at tortureTag=%d "
                                      "slab=%u,%u, returned prisonerTag=%d to prisonTag=%d (inHand=%d)",
                                      cp->cplayer->f0_tagId, tick, targetTorture->f0_tagId,
                                      (unsigned) dropTileX, (unsigned) dropTileY,
                                      best.creature->f0_tagId, best.prison->f0_tagId,
                                      cp->cplayer->hasThingInHand(best.creature->f0_tagId));
                            }
                        } else if (shouldLogThrottled(tactics->prisonSkipLogged, tactics->lastPrisonSkipLogTick, tick, 300u)) {
                            aiLog("[smart_ai] prison-torture skip: player=%d tick=%u reason=pickup-failed "
                                  "prisonerTag=%d",
                                  cp->cplayer->f0_tagId, tick, best.creature->f0_tagId);
                        }
                    }
                }
            }
        }
    }

    // Part B: Heal (spellId = 10) on tortured prisoners inside Torture Chamber AND
    // v29.0 A6-1: Targeted budget-safe Prison-Heal for VIP prisoners (ALL 12 archetypes) while TortureRoom is pending!
    bool tortureAvailableOnMap = (cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) == 3
                                  && !isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom));
    if (tortureHealOnce() && tendancySpeedLeft > 0
        && (!tortureRooms.empty() || (!prisons.empty() && tortureAvailableOnMap))) {
        int healCooldown = tortureHealCooldownTicks();
        bool onCooldown = tactics->tortureHealAttempted
                          && healCooldown > 0
                          && tick >= tactics->lastTortureHealTick
                          && (int32_t) (tick - tactics->lastTortureHealTick) < healCooldown;
        if (!onCooldown) {
            int hpThreshold = tortureHealHpPercent();
            struct TortureHealCandidate {
                dk2::CCreature *creature = nullptr;
                dk2::CRoom *room = nullptr;
                int hpPercent = 100;
                int level = 1;
                int combatScore = 0;
                bool fromPrisonNoTorture = false;
                bool isPrisonHeal = false;
                int reqMinReserve = 0;
            };
            std::vector<TortureHealCandidate> healCandidates;
            for (dk2::CRoom *room : tortureRooms) {
                uint16_t cTag = room->creatureList;
                for (int guard = 0; guard < 128 && isValidCreatureTag(cTag); ++guard) {
                    dk2::CCreature *creature = (dk2::CCreature *) dk2::sceneObjects[cTag];
                    uint16_t nextCTag = creature->roomNodeY;
                    if (creature->f3C_health > 0 && creature->creatureData
                        && cp->cplayer->fun_4BF390(creature->f24_playerId) != 0
                        && creature->roomId == room->f0_tagId
                        && (creature->stateFlags & 0x200000) == 0
                        && (creature->fun_485210() != 0 || creature->torturedDuration > 0)) {
                        uint8_t hTid = creature->typeId;
                        bool isLowFillerHeal = (creature->level <= 2
                                                && (hTid == 7 || hTid == 10 || hTid == 12));
                        if (isLowFillerHeal) {
                            if (nextCTag == cTag) break;
                            cTag = nextCTag;
                            continue;
                        }
                        int hTier = heroConversionTier(creature->typeId);
                        int maxRackHeals = (hTier >= 8 || creature->level >= 6) ? 3
                                           : ((hTier >= 3 || creature->level >= 3
                                               || creature->typeId == 4 || creature->typeId == 5
                                               || creature->typeId == 8 || creature->typeId == 11 /*Salamander*/
                                               || creature->typeId == 22 || creature->typeId == 23
                                               || isBileDemonCreature(creature)
                                               || (creature->typeId >= 34 && creature->typeId <= 45)) ? 2 : 1);
                        if (getTortureHealCount(*tactics, creature->f0_tagId) < maxRackHeals) {
                            int hp = creatureHealthPercent(creature);
                            int effHpThresh = (maxRackHeals >= 2 || creature->level >= 3)
                                              ? std::max(hpThreshold, 45) : hpThreshold;
                            if (hp <= effHpThresh) {
                                TortureHealCandidate cand;
                                cand.creature = creature;
                                cand.room = room;
                                cand.hpPercent = hp;
                                cand.level = (int) creature->level;
                                cand.combatScore = creatureCombatScore(creature);
                                healCandidates.push_back(cand);
                            }
                        }
                    }
                    if (nextCTag == cTag) break;
                    cTag = nextCTag;
                }
            }

            // v29.0 A6-1: Targeted Prison-Heal when TortureRoom is available (building or realistic gold),
            // strictly synced with combat, CTA, Horny warchest, Imps>=6, and Payday Solvency!
            bool curCtaOn = ((cp->flags & MCPF_CallToArmsInUse) != 0) || tactics->fairCtaActive;
            bool inFightNow = hasRealCombatImpl(cp);
            int curImpsPr = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
            bool paydayHoldPr = (tactics->ticksToPayday > 0 && tactics->ticksToPayday <= 900
                                 && tactics->totalArmyWage > 0 && cp->cplayer->money < tactics->totalArmyWage
                                 && cp->cplayer->mana < 35000);
            int hornyFloorPr = 0;
            bool hornyHeldPr = isHornyWarchestHeld(cp, tactics, tick, &hornyFloorPr);
            bool hornyBankPr = isHornyManaBankingActive(cp, tactics, tick);
            int curBuildTaskPr = getTask(cp);
            bool tortureInProgress = (!tortureRooms.empty())
                                     || (tactics->parallelRoomType == CRoom_typeId_TortureRoom)
                                     || (curBuildTaskPr >= 1 && curBuildTaskPr <= 3
                                         && cp->currentRoomToBuild != 0xE5u
                                         && (cp->currentRoomToBuild & 0x7Fu) == CRoom_typeId_TortureRoom)
                                     || ((cp->flags & MCPF_NextRoomToBuildSet) != 0
                                         && (cp->nextRoomToBuild & 0x7Fu) == CRoom_typeId_TortureRoom);
            bool realisticTortureEco = tortureInProgress
                                       || (cp->cplayer->money >= 6000 || tactics->gemEconomyOnline || tactics->hasSafeGem);
            if (healCandidates.empty() && !prisons.empty() && tortureAvailableOnMap && realisticTortureEco
                && !tactics->situation.heartInDanger && !inFightNow && !curCtaOn
                && !hornyBankPr && curImpsPr >= 6 && !paydayHoldPr) {
                for (dk2::CRoom *pr : prisons) {
                    uint16_t cTag = pr->creatureList;
                    for (int guard = 0; guard < 128 && isValidCreatureTag(cTag); ++guard) {
                        dk2::CCreature *creature = (dk2::CCreature *) dk2::sceneObjects[cTag];
                        uint16_t nextCTag = creature->roomNodeY;
                        if (creature->f3C_health > 0 && creature->creatureData
                            && cp->cplayer->fun_4BF390(creature->f24_playerId) != 0
                            && creature->roomId == pr->f0_tagId
                            && (creature->stateFlags & 0x200000) == 0) {
                            uint8_t tid = creature->typeId;
                            int lv = (int) creature->level;
                            int hTier = heroConversionTier(tid);
                            int rPwr = rawPower1v1(tid, lv);
                            bool uberVip = (lv >= 5 || hTier >= 6 || rPwr >= 3000);
                            bool stdVip = !uberVip && (lv == 4 || hTier >= 4 || (tid >= 34u && tid <= 45u && lv >= 3));
                            if (tactics->synergy.necroWeight >= 55 && !uberVip) {
                                stdVip = false;  // NecroLord keeps non-uber prisoners for free Skeletons!
                            }
                            if (uberVip || stdVip) {
                                int maxPrisonHeals = uberVip ? 2 : 1;
                                int hpLimit = uberVip ? 32 : 28;
                                int hp = creatureHealthPercent(creature);
                                int needResv = (uberVip && tactics->archetype == PlayerTactics::KeeperArchetype::HeroCrusader)
                                               ? 14000 : (uberVip ? 18000 : 30000);
                                if (hornyHeldPr) needResv = std::max(needResv, hornyFloorPr);
                                if (getTortureHealCount(*tactics, creature->f0_tagId, true) < maxPrisonHeals
                                    && hp <= hpLimit) {
                                    TortureHealCandidate cand;
                                    cand.creature = creature;
                                    cand.room = pr;
                                    cand.hpPercent = hp;
                                    cand.level = lv;
                                    cand.combatScore = creatureCombatScore(creature);
                                    cand.fromPrisonNoTorture = tortureRooms.empty();
                                    cand.isPrisonHeal = true;
                                    cand.reqMinReserve = needResv;
                                    healCandidates.push_back(cand);
                                }
                            }
                        }
                        if (nextCTag == cTag) break;
                        cTag = nextCTag;
                    }
                }
            }

            if (!healCandidates.empty()) {
                std::sort(healCandidates.begin(), healCandidates.end(),
                          [](const TortureHealCandidate &a, const TortureHealCandidate &b) {
                              if (a.hpPercent != b.hpPercent) return a.hpPercent < b.hpPercent;
                              if (a.level != b.level) return a.level > b.level;
                              return a.combatScore > b.combatScore;
                          });
                const TortureHealCandidate &target = healCandidates.front();
                bool activeCombat = hasRealCombatImpl(cp);
                int minReserve = 0;
                bool blockedByCombat = false;
                if (target.isPrisonHeal) {
                    // Strictly honor A6-1 Prison-Heal reserve & peace gate (NEVER let critVipRack overwrite to 1000!)
                    minReserve = target.reqMinReserve;
                    blockedByCombat = activeCombat || tactics->situation.heartInDanger;
                } else {
                    // v29.0 A15-8 (P0 #5): Protect mana on Torture-Heal with hornyBankPr, hornyHeldPr, paydayHoldPr
                    // and realistic reserves (>=12k for Lv3-4, >=6k ONLY for Lv6+/bosses outside Heart siege!).
                    bool highTierVip = (target.level >= 6 || heroConversionTier(target.creature->typeId) >= 6
                                        || rawPower1v1(target.creature->typeId, target.level) >= 3000);
                    bool critVipRack = (target.hpPercent <= 25 && highTierVip);
                    bool vipRackTarget = (highTierVip || target.level >= 4
                                          || heroConversionTier(target.creature->typeId) >= 4
                                          || target.creature->typeId == 4 || target.creature->typeId == 5
                                          || target.creature->typeId == 8 || target.creature->typeId == 22
                                          || target.creature->typeId == 23
                                          || (target.creature->typeId >= 34 && target.creature->typeId <= 45));
                    int reqRackMana = critVipRack ? 12000 : (vipRackTarget ? 18000 : tortureHealMinMana());
                    bool allowMinorCombatHeal = !tactics->situation.heartInDanger
                                                && !hornyBankPr && !paydayHoldPr
                                                && cp->cplayer->mana >= reqRackMana;
                    blockedByCombat = tactics->situation.heartInDanger
                                      || hornyBankPr || paydayHoldPr
                                      || (activeCombat && !allowMinorCombatHeal);
                    minReserve = critVipRack
                                 ? 6000
                                 : (vipRackTarget
                                    ? std::min(12000, tortureHealMinMana())
                                    : tortureHealMinMana());
                    if (hornyHeldPr) {
                        minReserve = std::max(minReserve, hornyFloorPr);
                    }
                    if (target.reqMinReserve > 0) {
                        minReserve = std::max(minReserve, target.reqMinReserve);
                    }
                }
                if (blockedByCombat) {
                    if (shouldLogThrottled(tactics->tortureHealSkipLogged,
                                           tactics->lastTortureHealSkipLogTick, tick, 300u)) {
                        aiLog("[smart_ai] torture-heal skip: player=%d tick=%u reason=active-combat "
                              "candidates=%d",
                              cp->cplayer->f0_tagId, tick, (int) healCandidates.size());
                    }
                } else {
                    int cost = 0;
                    const char *availReason = nullptr;
                    if (!canPlayerCastSpellNow(cp, kSpellHeal, minReserve, cost, availReason)) {
                        if (shouldLogThrottled(tactics->tortureHealSkipLogged,
                                               tactics->lastTortureHealSkipLogTick, tick, 300u)) {
                            aiLog("[smart_ai] torture-heal skip: player=%d tick=%u reason=%s "
                                  "targetTag=%d mana=%d cost=%d reserve=%d",
                                  cp->cplayer->f0_tagId, tick, availReason,
                                  target.creature->f0_tagId, cp->cplayer->mana, cost, minReserve);
                        }
                    } else if (!cp->cplayer->sub_4BBA40(kSpellHeal, target.creature->f0_tagId, 0)) {
                        if (shouldLogThrottled(tactics->tortureHealSkipLogged,
                                               tactics->lastTortureHealSkipLogTick, tick, 300u)) {
                            aiLog("[smart_ai] torture-heal skip: player=%d tick=%u reason=sub_4BBA40-rejected "
                                  "targetTag=%d roomTag=%d",
                                  cp->cplayer->f0_tagId, tick, target.creature->f0_tagId,
                                  target.room->f0_tagId);
                        }
                    } else {
                        int manaBefore = cp->cplayer->mana;
                        if (invokeThingTargetSpell(cp, kSpellHeal, target.creature->f0_tagId)) {
                            invalidateTickCaches(cp);
                            markTortureHealedTag(*tactics, target.creature->f0_tagId, target.isPrisonHeal);
                            int healedCntNow = getTortureHealCount(*tactics, target.creature->f0_tagId, target.isPrisonHeal);
                            tactics->tortureHealAttempted = true;
                            tactics->lastTortureHealTick = tick;
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] torture-heal: player=%d tick=%u healed prisonerTag=%d "
                                  "level=%d hp=%d%% tortureTag=%d cost=%d mana=%d->%d (heal#%d)",
                                  cp->cplayer->f0_tagId, tick, target.creature->f0_tagId,
                                  target.level, target.hpPercent, target.room->f0_tagId,
                                  cost, manaBefore, cp->cplayer->mana, healedCntNow);
                        } else if (shouldLogThrottled(tactics->tortureHealSkipLogged,
                                                      tactics->lastTortureHealSkipLogTick, tick, 300u)) {
                            aiLog("[smart_ai] torture-heal skip: player=%d tick=%u reason=sub_4BBF90-failed "
                                  "targetTag=%d",
                                  cp->cplayer->f0_tagId, tick, target.creature->f0_tagId);
                        }
                    }
                }
            }
        }
    }

    return tendancySpeedLeft;
}
bool patch::smart_ai::sellContestedRooms() {
    return o_sell_contested_rooms.get();
}

bool patch::smart_ai::sellRoomCapturedOnly() {
    return o_sell_room_captured_only.get();
}

bool patch::smart_ai::sellRoomRequireThreat() {
    return o_sell_room_require_threat.get();
}

int patch::smart_ai::sellRoomMinHeartDistance() {
    return std::clamp(o_sell_room_min_heart_distance.get(), 6, 128);
}

int patch::smart_ai::sellRoomIntervalTicks() {
    return std::clamp(o_sell_room_interval_ticks.get(), 60, 36000);
}

int patch::smart_ai::sellRoomMaxPerMatch() {
    return std::clamp(o_sell_room_max_per_match.get(), 1, 32);
}

char patch::smart_ai::tickSellContestedRooms(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !sellContestedRooms()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    // Always keep room ownership history updated even when at cap or on cooldown.
    updateRoomOwners(cp->world, tick);

    if (!g_aiState.sellRoomsInitLogged) {
        g_aiState.sellRoomsInitLogged = true;
        aiLog("[smart_ai] sell-contested-rooms enabled: destroyRoom=0x004C5DB0, actionN30=0x00512890, "
              "sub_4F0840=0x004F0840, sub_4F09B0=0x004F09B0, canSell=0x005092B0/0x0044F770, "
              "changeOwner=0x004E5650 | capturedOnly=%d requireThreat=%d minHeartDist=%d "
              "interval=%d maxPerMatch=%d",
              (int) sellRoomCapturedOnly(), (int) sellRoomRequireThreat(),
              sellRoomMinHeartDistance(), sellRoomIntervalTicks(), sellRoomMaxPerMatch());
    }

    int maxPerMatch = sellRoomMaxPerMatch();
    int effectiveMaxSell = std::max(maxPerMatch, 8);
    // v29.0 A7-5: Track capturedRoomsSoldCount (< 24) separately so selling 8 contested rooms never blocks captured cleanup!
    bool canSellOwn = (tactics->roomsSoldCount < effectiveMaxSell);
    bool canSellCaptured = (tactics->capturedRoomsSoldCount < 24);
    if (!canSellOwn && !canSellCaptured) return tendancySpeedLeft;

    int interval = sellRoomIntervalTicks();
    if (tactics->sellRoomAttempted && tick >= tactics->lastSellRoomTick
        && (int32_t) (tick - tactics->lastSellRoomTick) < interval) {
        return tendancySpeedLeft;
    }
    if (tick < tactics->sellRoomBackoffUntilTick) {
        return tendancySpeedLeft;
    }

    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;

    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));

    int lairCount = 0;
    int hatcheryCount = 0;
    int treasuryCount = 0;
    uint16_t roomTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(roomTag); ++guard) {
        dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
        uint16_t nextTag = room->playerRoomListNodeY;
        if (!room->destroyed && !room->beingDeleted && room->playerId == cp->cplayer->f0_tagId) {
            if (room->typeId == CRoom_typeId_unk_2) ++lairCount;
            else if (room->typeId == CRoom_typeId_Hatchery) ++hatcheryCount;
            else if (room->typeId == CRoom_typeId_Treasury) ++treasuryCount;
        }
        if (nextTag == roomTag) break;
        roomTag = nextTag;
    }

    bool capturedOnly = sellRoomCapturedOnly();
    bool requireThreat = sellRoomRequireThreat();
    int minDist = sellRoomMinHeartDistance();
    int minDistSq = minDist * minDist;

    dk2::CRoom *bestRoom = nullptr;
    int bestScore = INT32_MIN;
    bool bestCaptured = false;
    bool bestThreat = false;
    int bestDistSq = 0;
    int capturedSkipped = 0;
    const char *capturedSkipReason = nullptr;

    roomTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(roomTag); ++guard) {
        dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
        uint16_t nextTag = room->playerRoomListNodeY;
        if (!room->destroyed && !room->beingDeleted && room->playerId == cp->cplayer->f0_tagId) {
            // v26.0: Never sell any room participating in an active Elite Creature pattern!
            if (tactics->activeElitePattern != 0u) {
                bool isElitePart = (room->f0_tagId == tactics->eliteBaseRoomTag);
                if (!isElitePart) {
                    int nProt = std::clamp((int) tactics->eliteTileCount, 0, 24);
                    for (int ci = 0; ci < nProt; ++ci) {
                        if (room->firstSlab.x == tactics->eliteCornerX[ci]
                            && room->firstSlab.y == tactics->eliteCornerY[ci]) {
                            isElitePart = true;
                            break;
                        }
                    }
                }
                if (isElitePart) {
                    if (nextTag == roomTag) break;
                    roomTag = nextTag;
                    continue;
                }
            }
            bool captured = isRoomCapturedByPlayer(room->f0_tagId, cp->cplayer->f0_tagId);
            // v29.0 Stage 1 (#41) + A11-13: Hoist funcSameType & thisRoomFunc out of local scope so
            // peacefulCapturedCleanup NEVER sells a sole functional captured Temple/Graveyard/CombatPit/TortureRoom!
            bool protectSoleFunctionalRoom = false;
            int funcSameType = 0;
            bool thisRoomFunc = isRoomRequiring3x3Core((int) room->typeId)
                                ? (room->functional != 0 && room->size >= 9u)
                                : (room->size >= (room->typeId == CRoom_typeId_Treasury ? 1u : 4u) || room->totalCapacity > 0u);
            forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *chkR) {
                if (!chkR || chkR->destroyed || chkR->beingDeleted || chkR->typeId != room->typeId) return;
                bool isF = isRoomRequiring3x3Core((int) chkR->typeId)
                           ? (chkR->functional != 0 && chkR->size >= 9u)
                           : (chkR->size >= (chkR->typeId == CRoom_typeId_Treasury ? 1u : 4u) || chkR->totalCapacity > 0u);
                if (isF) ++funcSameType;
            });
            if (funcSameType <= 1) {
                int rDistCheb = std::max(std::abs((int) room->centrePos.x - (int) heart->x),
                                         std::abs((int) room->centrePos.y - (int) heart->y));
                if (rDistCheb <= 22) {
                    protectSoleFunctionalRoom = true;
                } else {
                    int ownNearRm = 0;
                    for (dk2::CCreature *oc : safeOwnedCreatures(cp->cplayer)) {
                        if (!isLivingCombatCreature(oc)) continue;
                        int ox = (int) (oc->f16_pos.x >> 12), oy = (int) (oc->f16_pos.y >> 12);
                        if (std::max(std::abs(ox - (int) room->centrePos.x), std::abs(oy - (int) room->centrePos.y)) <= 6) {
                            ++ownNearRm;
                            break;
                        }
                    }
                    if (ownNearRm > 0) protectSoleFunctionalRoom = true;
                }
            }
            // v29.0 A7-5 + A11-13: Do NOT mark captured Treasury occupied by usedObjectCapacity/usedCapacity (L777-922 loots gold first!);
            // only keep Treasury if active gold veins sit within r=8!
            bool capturedOccupied = false;
            if (captured) {
                if (room->typeId == CRoom_typeId_unk_2 && (room->usedCapacity > 0u || room->usedObjectCapacity > 0u)) {
                    capturedOccupied = true;
                } else if ((room->typeId == CRoom_typeId_Prison || room->typeId == CRoom_typeId_TortureRoom)
                           && (room->usedCreatureCapacity > 0u || room->creatureList != 0u)) {
                    capturedOccupied = true;
                } else if ((room->typeId == CRoom_typeId_Library || room->typeId == CRoom_typeId_Workshop)
                           && (room->usedObjectCapacity > 0u || room->objectList != 0u)) {
                    capturedOccupied = true;
                } else if (room->typeId == CRoom_typeId_Graveyard && room->usedDeadBodyCapacity > 0u) {
                    capturedOccupied = true;
                } else if (room->typeId == CRoom_typeId_Treasury
                           && goldHintHasRemainingGold(cp->world, (int) room->centrePos.x, (int) room->centrePos.y, 8, tactics)) {
                    capturedOccupied = true;
                }
            }
            uint32_t capAtTick = captured ? getRoomCapturedAtTick(room->f0_tagId, cp->cplayer->f0_tagId) : 0u;
            int capChebH = std::max(std::abs((int) room->centrePos.x - (int) heart->x),
                                    std::abs((int) room->centrePos.y - (int) heart->y));
            bool peacefulCapturedCleanup = (captured && canSellCaptured && !capturedOccupied
                                            && !(thisRoomFunc && funcSameType <= 1) && room->creatureList == 0u
                                            && capChebH > 22 && capAtTick > 0u && tick >= capAtTick
                                            && (tick - capAtTick) >= 180u
                                            && !isTileNearAnyHotPoint(room->centrePos.x, room->centrePos.y, hotPoints, hotCount, 6));
            // v27.0 Pro Loot-And-Sell + Audit Fix (3.6): Only loot & sell a captured enemy Treasury if we have
            // AT LEAST ONE OTHER Treasury (treasuryCount >= 2) or our money fits inside our Dungeon Heart (<14k)!
            bool capturedEnemyTreasury = (captured && room->typeId == CRoom_typeId_Treasury && !capturedOccupied
                                          && (treasuryCount >= 2 || cp->cplayer->money < 14000));
            bool keepCapturedFrontHatch = (captured && room->typeId == CRoom_typeId_Hatchery
                                           && tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage);
            if (!protectSoleFunctionalRoom
                && (!isProtectedRoomType(room->typeId) || capturedEnemyTreasury)
                && !(room->typeId == CRoom_typeId_unk_2 && lairCount <= 1)
                && !(room->typeId == CRoom_typeId_Hatchery && (hatcheryCount <= 1 || keepCapturedFrontHatch))
                && ((captured && canSellCaptured) || (!captured && canSellOwn))) {
                int dx = (int) room->centrePos.x - (int) heart->x;
                int dy = (int) room->centrePos.y - (int) heart->y;
                int distSq = dx * dx + dy * dy;
                bool nearThreat = isTileNearAnyHotPoint(room->centrePos.x, room->centrePos.y,
                                                        hotPoints, hotCount, 8)
                                  || (room->gameTickStartFight > 0
                                      && tick >= (uint32_t) room->gameTickStartFight
                                      && (tick - (uint32_t) room->gameTickStartFight) <= 300u);

                if (distSq < minDistSq && !peacefulCapturedCleanup) {
                    // v26.0 Wave 4H-A (#70): Silently skip near-Heart rooms (kills 833 spam log lines!).
                } else if (capturedOnly && !captured) {
                    // Not captured, skip silently.
                } else if (requireThreat && !nearThreat && !peacefulCapturedCleanup) {
                    if (captured) {
                        ++capturedSkipped;
                        capturedSkipReason = "no-active-threat";
                    }
                } else {
                    // v22.9: Check ALL slabs of the captured room (not just firstSlab!) so a single occupied/contested
                    // corner slab never falsely marks an entire captured room as engine-unsellable!
                    bool hasAnySellableSlab = false;
                    int rCx = (int) room->centrePos.x, rCy = (int) room->centrePos.y;
                    for (int sy = std::max(1, rCy - 3); sy <= rCy + 3 && !hasAnySellableSlab; ++sy) {
                        for (int sx = std::max(1, rCx - 3); sx <= rCx + 3 && !hasAnySellableSlab; ++sx) {
                            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) sx, (uint32_t) sy)) continue;
                            dk2::MyMapElement *sme = cp->world->v_getMapElem(sx, sy);
                            if (!sme || (sme->_roomIdFFF & 0x0FFFu) != room->f0_tagId) continue;
                            if (cp->world->fun_5092B0((uint32_t) sx, (uint32_t) sy, (int16_t) cp->cplayer->f0_tagId)) {
                                hasAnySellableSlab = true;
                            }
                        }
                    }
                    if (!hasAnySellableSlab) {
                        if (captured) {
                            ++capturedSkipped;
                            capturedSkipReason = "engine-unsellable";
                        }
                    } else {
                        int score = (captured ? 10000 : 0)
                                    + (nearThreat ? 5000 : 0)
                                    + std::min(distSq, 4000)
                                    - (int) room->usedCreatureCapacity * 150;
                        if (score > bestScore) {
                            bestScore = score;
                            bestRoom = room;
                            bestCaptured = captured;
                            bestThreat = nearThreat;
                            bestDistSq = distSq;
                        }
                    }
                }
            }
        }
        if (nextTag == roomTag) break;
        roomTag = nextTag;
    }

    if (!bestRoom) {
        if (capturedSkipped > 0 && capturedSkipReason
            && shouldLogThrottled(tactics->sellRoomSkipLogged,
                                  tactics->lastSellRoomSkipLogTick, tick, 600u)) {
            aiLog("[smart_ai] sell-room skip: player=%d tick=%u reason=%s capturedCount=%d",
                  cp->cplayer->f0_tagId, tick, capturedSkipReason, capturedSkipped);
        }
        return tendancySpeedLeft;
    }

    // Collect all slabs before calling destroyRoom(), since destroyRoom() splits/frees CRoom.
    std::vector<dk2::Pos2ub> slabs;
    dk2::Pos2ub loc = bestRoom->firstSlab;
    for (int steps = 0; steps < 256 && (loc.x || loc.y); ++steps) {
        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
        dk2::MyMapElement *mapElem = cp->world->v_getMapElem(loc.x, loc.y);
        if (!mapElem) break;
        dk2::Pos2ub nextLoc = mapElem->nextSlab;
        if ((mapElem->_roomIdFFF & 0x0FFF) == bestRoom->f0_tagId) {
            slabs.push_back(loc);
        }
        if (nextLoc.x == loc.x && nextLoc.y == loc.y) break;
        loc = nextLoc;
    }

    if (slabs.empty()) return tendancySpeedLeft;

    uint16_t soldRoomTag = bestRoom->f0_tagId;
    uint8_t soldRoomType = bestRoom->typeId;
    uint16_t centreX = bestRoom->centrePos.x;
    uint16_t centreY = bestRoom->centrePos.y;
    int goldBefore = cp->cplayer->money;

    tactics->sellRoomAttempted = true;
    tactics->lastSellRoomTick = tick;

    // v27.0 + v28.0 Phase F8 (#26): Loot ALL gold piles from captured enemy Treasury into ANY own Treasury
    // slab with free space (< 2500g) -> Heart BEFORE selling! If gold remains, skip destroyRoom (never burn
    // 7,000g!) and use dedicated sellRoomBackoffUntilTick if vaults are completely full!
    if (soldRoomType == CRoom_typeId_Treasury && bestCaptured) {
        uint16_t myTagS = cp->cplayer->f0_tagId;
        int lootedPiles = 0;
        int lootedGold = 0;
        bool usedTreasuryDest = false;
        auto goldOnRoomSlab = [&](dk2::CRoom *rm, int tx, int ty) -> int {
            int sum = 0;
            uint16_t oT = rm->objectList;
            for (int g = 0; g < 96 && oT > 0u && oT < 4096u && dk2::sceneObjectsPresent[oT]; ++g) {
                dk2::CThing *th = (dk2::CThing *) dk2::sceneObjects[oT];
                if (!th || th->fE_type != 2) break;
                dk2::CObject *o = (dk2::CObject *) th;
                uint16_t nO = o->roomNode.y;
                if (o->typeObj && (o->typeObj->flags & 0x40) != 0
                    && (int) (o->f16_pos.x >> 12) == tx && (int) (o->f16_pos.y >> 12) == ty) {
                    sum += std::max(0, o->unionData.l40_gold.goldHeld);
                }
                if (nO == oT) break;
                oT = nO;
            }
            return sum;
        };
        auto findFreeTreasuryDest = [&](dk2::CObject *obj, uint16_t &outX, uint16_t &outY) -> bool {
            bool found = false;
            int bestG = 2500;
            forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *r) {
                if (!r || r->destroyed || r->beingDeleted || r->f0_tagId == soldRoomTag) return;
                if (r->typeId != CRoom_typeId_Treasury) return;
                dk2::Pos2ub tloc = r->firstSlab;
                for (int ts = 0; ts < 64 && (tloc.x || tloc.y); ++ts) {
                    if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tloc.x, (uint32_t) tloc.y)) break;
                    dk2::MyMapElement *tme = cp->world->v_getMapElem((int) tloc.x, (int) tloc.y);
                    if (!tme) break;
                    if ((tme->_roomIdFFF & 0x0FFFu) == r->f0_tagId
                        && dk2::checkPlayerAllowToDrop(cp->world, myTagS, (dk2::CThing *) obj,
                                                       (int) tloc.x, (int) tloc.y)) {
                        int gHere = goldOnRoomSlab(r, (int) tloc.x, (int) tloc.y);
                        if (gHere < bestG) {
                            bestG = gHere;
                            outX = tloc.x;
                            outY = tloc.y;
                            found = true;
                            if (gHere == 0) return;
                        }
                    }
                    if (tme->nextSlab.x == tloc.x && tme->nextSlab.y == tloc.y) break;
                    tloc = tme->nextSlab;
                }
            });
            return found;
        };
        if (cp->cplayer->thingsInHand_count == 0 && tendancySpeedLeft >= 1) {
            int maxLootNow = std::min<int>(4, (int) tendancySpeedLeft);
            auto lootPlayerGoldOnRoom = [&](dk2::CPlayer *owner) {
                if (!owner) return;
                int16_t firstT = owner->ownedObject_first;
                if (firstT <= 0) return;
                uint16_t oTag = (uint16_t) firstT;
                for (int og = 0; og < 2048 && oTag > 0u && oTag < 4096u && lootedPiles < maxLootNow; ++og) {
                    if (!dk2::sceneObjectsPresent[oTag]) break;
                    dk2::CThing *th = (dk2::CThing *) dk2::sceneObjects[oTag];
                    if (!th) break;
                    uint16_t nextO = th->fC_playerNodeY;
                    if (th->fE_type == 2) {
                        dk2::CObject *obj = (dk2::CObject *) th;
                        if (obj->typeId >= 1 && obj->typeId <= 3 && obj->typeObj && (obj->typeObj->flags & 0x40) != 0
                            && obj->unionData.l40_gold.goldHeld > 0 && !obj->v_f74()
                            && !cp->cplayer->hasThingInHand(obj->f0_tagId)) {
                            int ox = (int) (obj->f16_pos.x >> 12);
                            int oy = (int) (obj->f16_pos.y >> 12);
                            bool onSoldRoom = false;
                            for (const dk2::Pos2ub &sl : slabs) {
                                if ((int) sl.x == ox && (int) sl.y == oy) { onSoldRoom = true; break; }
                            }
                            if (onSoldRoom && obj->sub_49C160((int16_t) myTagS)) {
                                uint16_t hDropX = 0, hDropY = 0;
                                bool gotDest = findFreeTreasuryDest(obj, hDropX, hDropY);
                                if (gotDest) {
                                    usedTreasuryDest = true;
                                } else {
                                    gotDest = findClosestValidRoomSlabForThing(cp->world, myTagS, (dk2::CThing *) obj,
                                                                               CRoom_typeId_DungeonHeart, ox, oy, hDropX, hDropY);
                                }
                                int pileGold = obj->unionData.l40_gold.goldHeld;
                                if (gotDest && safeMoveGoldObjectToTile(cp, obj, hDropX, hDropY)) {
                                    ++lootedPiles;
                                    --tendancySpeedLeft;
                                    lootedGold += pileGold;
                                }
                            }
                        }
                    }
                    if (nextO == oTag) break;
                    oTag = nextO;
                }
            };
            lootPlayerGoldOnRoom(cp->cplayer);
            if (dk2::g_neutralPlayerId > 0 && dk2::g_neutralPlayerId < 4096u && dk2::sceneObjectsPresent[dk2::g_neutralPlayerId]) {
                lootPlayerGoldOnRoom((dk2::CPlayer *) dk2::sceneObjects[dk2::g_neutralPlayerId]);
            }
            if (lootedPiles > 0) {
                aiLog("[smart_ai] captured-treasury-loot: player=%d tick=%u scooped %d gold pile(s) (%dg) -> %s before selling roomTag=%d",
                      (int) myTagS, tick, lootedPiles, lootedGold, usedTreasuryDest ? "Treasury" : "Heart", (int) soldRoomTag);
            }
        }
        // Recount remaining gold on soldRoom slabs — NEVER destroy gold by selling a non-empty Treasury!
        int remainingGold = 0;
        auto countGoldOnSlabs = [&](dk2::CPlayer *owner) {
            if (!owner || owner->ownedObject_first <= 0) return;
            uint16_t oTag = (uint16_t) owner->ownedObject_first;
            for (int og = 0; og < 2048 && oTag > 0u && oTag < 4096u; ++og) {
                if (!dk2::sceneObjectsPresent[oTag]) break;
                dk2::CThing *th = (dk2::CThing *) dk2::sceneObjects[oTag];
                if (!th) break;
                uint16_t nextO = th->fC_playerNodeY;
                if (th->fE_type == 2) {
                    dk2::CObject *obj = (dk2::CObject *) th;
                    if (obj->typeId >= 1 && obj->typeId <= 3 && obj->typeObj && (obj->typeObj->flags & 0x40) != 0
                        && obj->unionData.l40_gold.goldHeld > 0 && !obj->v_f74()) {
                        int ox = (int) (obj->f16_pos.x >> 12), oy = (int) (obj->f16_pos.y >> 12);
                        for (const dk2::Pos2ub &sl : slabs) {
                            if ((int) sl.x == ox && (int) sl.y == oy) {
                                remainingGold += obj->unionData.l40_gold.goldHeld;
                                break;
                            }
                        }
                    }
                }
                if (nextO == oTag) break;
                oTag = nextO;
            }
        };
        countGoldOnSlabs(cp->cplayer);
        if (dk2::g_neutralPlayerId > 0 && dk2::g_neutralPlayerId < 4096u && dk2::sceneObjectsPresent[dk2::g_neutralPlayerId]) {
            countGoldOnSlabs((dk2::CPlayer *) dk2::sceneObjects[dk2::g_neutralPlayerId]);
        }
        if (remainingGold > 0) {
            if (lootedPiles == 0) {
                // Vaults full or hand busy -> dedicated backoff without inverting lastSellRoomTick!
                tactics->sellRoomBackoffUntilTick = tick + 420u;
            } else {
                // Made progress looting -> allow next tick to finish looting & selling without 600t cooldown!
                tactics->sellRoomAttempted = false;
            }
            return tendancySpeedLeft;
        }
        if (tendancySpeedLeft <= 0) {
            tactics->sellRoomAttempted = false;
            return 0;
        }
    }

    uint32_t capAtTickSell = bestCaptured ? getRoomCapturedAtTick((uint16_t) soldRoomTag, cp->cplayer->f0_tagId) : 0u;
    uint32_t capAgeSell = (bestCaptured && capAtTickSell > 0u && tick >= capAtTickSell) ? (tick - capAtTickSell) : 0u;
    int soldSlabs = 0;
    for (const dk2::Pos2ub &slab : slabs) {
        int sx = (int) slab.x;
        int sy = (int) slab.y;
        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) sx, (uint32_t) sy)) continue;
        if (!cp->world->fun_5092B0(sx, sy, (int16_t) cp->cplayer->f0_tagId)) continue;
        cp->world->rooms.sub_4F0840(sx, sy, sx, sy);
        int ok = cp->cplayer->destroyRoom(sx, sy, 1);
        cp->world->rooms.sub_4F09B0((uint32_t) sx, (uint32_t) sy, (uint32_t) sx, (uint32_t) sy);
        if (ok) ++soldSlabs;
    }

    if (soldSlabs > 0) {
        int shownSoldCnt = bestCaptured ? ++tactics->capturedRoomsSoldCount : ++tactics->roomsSoldCount;
        invalidateTickCaches(cp);
        tactics->lastAiRoomSaleTick = tick;
        --tendancySpeedLeft;
        char capAgeBuf[32] = "";
        if (bestCaptured) {
            snprintf(capAgeBuf, sizeof(capAgeBuf), " capAge=%ut", capAgeSell);
        }
        aiLog("[smart_ai] sell-room: player=%d tick=%u roomTag=%d type=%u(%s) centre=%u,%u "
              "slabs=%d/%d captured=%d%s threat=%d distSq=%d gold=%d->%d soldCount=%d/%d",
              cp->cplayer->f0_tagId, tick, soldRoomTag, (unsigned) soldRoomType,
              friendlyRoomName(soldRoomType), (unsigned) centreX, (unsigned) centreY,
              soldSlabs, (int) slabs.size(), (int) bestCaptured, capAgeBuf, (int) bestThreat, bestDistSq,
              goldBefore, cp->cplayer->money, shownSoldCnt, maxPerMatch);
    } else if (shouldLogThrottled(tactics->sellRoomSkipLogged,
                                  tactics->lastSellRoomSkipLogTick, tick, 600u)) {
        aiLog("[smart_ai] sell-room skip: player=%d tick=%u reason=destroyRoom-returned-0 "
              "roomTag=%d type=%u slabs=%d",
              cp->cplayer->f0_tagId, tick, soldRoomTag, (unsigned) soldRoomType, (int) slabs.size());
    }

    return tendancySpeedLeft;
}

bool patch::smart_ai::smartStragglerPunish() {
    return o_smart_straggler_punish.get();
}

int patch::smart_ai::stragglerPunishIntervalTicks() {
    return std::clamp(o_straggler_punish_interval_ticks.get(), 30, 1200);
}

int patch::smart_ai::stragglerPunishHpPercent() {
    return std::clamp(o_straggler_punish_hp_percent.get(), 20, 100);
}

int patch::smart_ai::stragglerPunishMaxGroup() {
    return std::clamp(o_straggler_punish_max_group.get(), 1, 5);
}

int patch::smart_ai::stragglerPunishManaReserve() {
    return std::clamp(o_straggler_punish_mana_reserve.get(), 0, 200000);
}

bool patch::smart_ai::stragglerSelfPreserve() {
    return o_straggler_self_preserve.get();
}

int patch::smart_ai::stragglerPreserveIntervalTicks() {
    return std::clamp(o_straggler_preserve_interval_ticks.get(), 15, 600);
}

int patch::smart_ai::stragglerPreserveMaxDist() {
    return std::clamp(o_straggler_preserve_max_dist.get(), 6, 48);
}

int patch::smart_ai::stragglerPreserveHpPercent() {
    return std::clamp(o_straggler_preserve_hp_percent.get(), 25, 100);
}

int patch::smart_ai::stragglerPreserveCooldownTicks() {
    return std::clamp(o_straggler_preserve_cooldown_ticks.get(), 60, 3600);
}

bool patch::smart_ai::smartLooseGoldPickup() {
    return o_smart_loose_gold_pickup.get();
}

int patch::smart_ai::looseGoldIntervalTicks() {
    return std::clamp(o_loose_gold_interval_ticks.get(), 30, 1200);
}

int patch::smart_ai::looseGoldMinAmount() {
    return std::clamp(o_loose_gold_min_amount.get(), 1, 5000);
}

int patch::smart_ai::looseGoldMaxMoves() {
    return std::clamp(o_loose_gold_max_moves.get(), 1, 4);
}

namespace patch::smart_ai::detail {

    bool isImpOnRecentArray(const RecentImpMove *arr, int count, uint16_t impTag,
                            uint32_t tick, uint32_t cooldownTicks) {
        if (!arr || !impTag) return false;
        for (int i = 0; i < count; ++i) {
            if (arr[i].used && arr[i].tag == impTag && tick >= arr[i].tick
                && (tick - arr[i].tick) < cooldownTicks) {
                return true;
            }
        }
        return false;
    }

    void recordImpOnRecentArray(RecentImpMove *arr, int count, uint16_t impTag,
                                uint32_t tick, bool success) {
        if (!arr || !impTag) return;
        for (int i = 0; i < count; ++i) {
            if (!arr[i].used || arr[i].tag == impTag) {
                arr[i].tag = impTag;
                arr[i].tick = tick;
                arr[i].success = success;
                arr[i].used = true;
                return;
            }
        }
        // Replace oldest entry if all slots are occupied.
        int oldestIdx = 0;
        for (int i = 1; i < count; ++i) {
            if (arr[i].tick < arr[oldestIdx].tick) oldestIdx = i;
        }
        arr[oldestIdx].tag = impTag;
        arr[oldestIdx].tick = tick;
        arr[oldestIdx].success = success;
        arr[oldestIdx].used = true;
    }

    bool isHostileKeeperId(dk2::MyComputerPlayer *cp, uint16_t playerId) {
        if (!cp || !cp->cplayer || playerId == 0 || playerId >= 4096u) return false;
        if (playerId == cp->cplayer->f0_tagId || playerId == dk2::g_neutralPlayerId) return false;
        if (!dk2::sceneObjectsPresent[playerId]) return false;
        return cp->cplayer->fun_4BF390(playerId) != 0;
    }

    bool isNearOwnTerritory(dk2::CWorld *world, uint16_t myTag, int tx, int ty, int radius) {
        if (!world) return false;
        for (int dy = -radius; dy <= radius; ++dy) {
            for (int dx = -radius; dx <= radius; ++dx) {
                int cx = tx + dx;
                int cy = ty + dy;
                if (cx < 0 || cy < 0) continue;
                if (!world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) continue;
                dk2::MyMapElement *me = world->v_getMapElem(cx, cy);
                if (!me) continue;
                if ((me->_playerIdFFF & 0x0FFF) == myTag) return true;
            }
        }
        return false;
    }

    bool isImpOnProtectedTask(const PlayerTactics &tactics, const dk2::CCreature *ic, uint32_t tick) {
        if (!ic) return true;
        if (ic->draggingId != 0 || ic->carryingId != 0 || ic->isInBattleFlag != 0) return true;
        if ((ic->stateFlags & 0x00200001u) != 0) return true;
        uint32_t st = ic->cstate.currentStateId;
        if (st == 0x4C || st == 0xD8 || st == 0xD9 || st == 51 || st == 52 || st == 193) return true;
        // v30.0 Wave E15-P1-3: Sync 210u haul shield window in isImpOnProtectedTask when dragging or hp >= 75%!
        uint32_t haulProtWin = (ic->draggingId != 0 || creatureHealthPercent(ic) >= 75) ? 210u : 135u;
        for (const RecentImpMove &rm : tactics.rescueImpCooldowns) {
            if (rm.used && rm.tag == ic->f0_tagId && tick >= rm.tick && (tick - rm.tick) < haulProtWin) return true;
        }
        for (const RecentImpMove &rm : tactics.prisonerImpCooldowns) {
            if (rm.used && rm.tag == ic->f0_tagId && tick >= rm.tick && (tick - rm.tick) < haulProtWin) return true;
        }
        return false;
    }

    void collectFreeIdleImps(dk2::MyComputerPlayer *cp, const HotPoint *hotPoints, int hotCount,
                             std::vector<dk2::CCreature *> &outImps) {
        outImps.clear();
        if (!cp || !cp->cplayer) return;
        uint16_t myTag = cp->cplayer->f0_tagId;
        PlayerTactics *tactics = findTactics(cp);
        uint32_t tick = cp->world ? cp->world->getGameTick() : 0u;
        int guard = 0;
        for (dk2::CCreature *c = (dk2::CCreature *) getSceneObjectSafe(cp->cplayer->ownedCreature_first);
             c && guard < 512;
             ++guard) {
            uint16_t nextTag = c->fC_playerNodeY;
            if (c->creatureData && isWorker(c)
                && c->f3C_health > 0
                && c->_belongsTo((int16_t) myTag)
                && !cp->cplayer->hasThingInHand(c->f0_tagId)
                && !isSlapDropProtected(cp, c, 100)
                && (!tactics ? (c->carryingId == 0 && c->draggingId == 0 && c->isInBattleFlag == 0
                                && (c->stateFlags & 0x00200001u) == 0
                                && c->cstate.currentStateId != 0x4C
                                && c->cstate.currentStateId != 51 && c->cstate.currentStateId != 52
                                && c->cstate.currentStateId != 193 && !isUnconsciousBody(c))
                             : !isImpOnProtectedTask(*tactics, c, tick))
                && (hotCount <= 0 || !isNearAnyHotPoint(c, hotPoints, hotCount, 3))) {
                outImps.push_back(c);
            }
            if (nextTag == 0 || nextTag == c->f0_tagId || nextTag >= 4096u || !dk2::sceneObjectsPresent[nextTag]) {
                break;
            }
            c = (dk2::CCreature *) dk2::sceneObjects[nextTag];
        }
    }

    dk2::CCreature *pickNearestIdleImp(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                       const std::vector<dk2::CCreature *> &imps,
                                       const RecentImpMove *localCooldowns, int localCooldownCount,
                                       uint16_t targetX, uint16_t targetY, uint32_t tick) {
        dk2::CCreature *bestImp = nullptr;
        int bestDistSq = INT32_MAX;
        for (dk2::CCreature *imp : imps) {
            if (!imp || imp->f3C_health <= 0 || cp->cplayer->hasThingInHand(imp->f0_tagId)) continue;
            if (isImpOnProtectedTask(tactics, imp, tick)) continue;
            if (wasRecentlyImpMoved(tactics, imp->f0_tagId, tick, 180)) continue;
            if (isImpOnRecentArray(localCooldowns, localCooldownCount, imp->f0_tagId, tick, 180u)) {
                continue;
            }
            int dSq = patch::smart_ai::distanceToThreatSq(imp, targetX, targetY);
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                bestImp = imp;
            }
        }
        return bestImp;
    }

    bool isInsideFriendlyCallToArms(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics, int tx, int ty) {
        if (!cp || !cp->cplayer) return false;
        if (tactics.fairCtaActive && (tactics.fairCtaTargetX || tactics.fairCtaTargetY)) {
            if (std::max(std::abs(tx - (int) tactics.fairCtaTargetX),
                         std::abs(ty - (int) tactics.fairCtaTargetY)) <= 8) {
                return true;
            }
        }
        if ((cp->flags & MCPF_CallToArmsInUse) != 0) {
            uint16_t ctaTag = cp->cplayer->callToArmsTag;
            if (ctaTag > 0 && ctaTag < 4096u && dk2::sceneObjectsPresent[ctaTag] && dk2::sceneObjects[ctaTag]) {
                dk2::CThing *ctaThing = (dk2::CThing *) dk2::sceneObjects[ctaTag];
                int cx = (int) (ctaThing->f16_pos.x >> 12);
                int cy = (int) (ctaThing->f16_pos.y >> 12);
                if (std::max(std::abs(tx - cx), std::abs(ty - cy)) <= 8) return true;
            }
        }
        return false;
    }

    bool isGoldObjectAlreadyStored(dk2::CWorld *world, uint16_t myTag, const dk2::CObject *obj) {
        if (!world || !obj) return false;
        if (isValidRoomTag(obj->roomId)) {
            dk2::CRoom *r = (dk2::CRoom *) dk2::sceneObjects[obj->roomId];
            if (r && r->playerId == myTag
                && (r->typeId == kRoomTreasury || r->typeId == CRoom_typeId_DungeonHeart)) {
                return true;
            }
        }
        int tx = (int) (obj->f16_pos.x >> 12);
        int ty = (int) (obj->f16_pos.y >> 12);
        if (tx >= 0 && ty >= 0 && world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) {
            dk2::MyMapElement *me = world->v_getMapElem(tx, ty);
            if (me) {
                uint16_t roomTag = me->_roomIdFFF & 0x0FFFu;
                if (isValidRoomTag(roomTag)) {
                    dk2::CRoom *r = (dk2::CRoom *) dk2::sceneObjects[roomTag];
                    if (r && r->playerId == myTag
                        && (r->typeId == kRoomTreasury || r->typeId == CRoom_typeId_DungeonHeart)) {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    bool findClosestValidRoomSlabForThing(dk2::CWorld *world, uint16_t playerTagId,
                                          dk2::CThing *thing, int targetRoomType,
                                          int srcX, int srcY,
                                          uint16_t &outX, uint16_t &outY) {
        if (!world || !thing || playerTagId == 0u || playerTagId >= 4096u
            || !dk2::sceneObjectsPresent[playerTagId]) return false;
        dk2::CPlayer *pl = (dk2::CPlayer *) getSceneObjectSafe(playerTagId);
        if (!pl) return false;

        int bestDistSq = INT32_MAX;
        bool found = false;
        forEachOwnRoom(pl, [&](dk2::CRoom *room) {
            if (!room || room->f0_tagId == 0 || room->typeId != targetRoomType) return;
            if (room->playerId != playerTagId || room->destroyed || room->beingDeleted) return;

            dk2::Pos2ub loc = room->firstSlab;
            for (int steps = 0; steps < 256 && (loc.x || loc.y); ++steps) {
                if (!world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                dk2::MyMapElement *elem = world->v_getMapElem((int) loc.x, (int) loc.y);
                if (!elem) break;
                dk2::Pos2ub nextLoc = elem->nextSlab;
                if ((elem->_roomIdFFF & 0x0FFFu) == room->f0_tagId
                    && dk2::checkPlayerAllowToDrop(world, playerTagId, thing, (int) loc.x, (int) loc.y)) {
                    int dx = (int) loc.x - srcX;
                    int dy = (int) loc.y - srcY;
                    int dSq = dx * dx + dy * dy;
                    if (dSq < bestDistSq) {
                        bestDistSq = dSq;
                        outX = loc.x;
                        outY = loc.y;
                        found = true;
                    }
                }
                if (nextLoc.x == loc.x && nextLoc.y == loc.y) break;
                loc = nextLoc;
            }
        });
        return found;
    }

    bool findLooseGoldDropTile(dk2::MyComputerPlayer *cp, dk2::CObject *obj,
                               uint16_t &outX, uint16_t &outY, const char *&outDestName) {
        outDestName = "none";
        if (!cp || !cp->world || !cp->cplayer || !obj) return false;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int gx = (int) (obj->f16_pos.x >> 12);
        int gy = (int) (obj->f16_pos.y >> 12);

        // v27.0 Live-Spectator Pro Hook: Stack loose gold directly onto the Dungeon Heart before Payday
        // (ticksToPayday <= 450) OR when holding >= 14,000g (Heart stacks gold infinitely and auto-refills
        // up to 16,000g the moment rooms/traps are built, and creatures grab wages right at the Heart!).
        PlayerTactics *tactics = findTactics(cp);
        bool preferHeartGoldStack = (tactics && tactics->ticksToPayday > 0 && tactics->ticksToPayday <= 450)
                                    || cp->cplayer->money >= 14000;
        if (preferHeartGoldStack
            && findClosestValidRoomSlabForThing(cp->world, myTag, (dk2::CThing *) obj,
                                                CRoom_typeId_DungeonHeart, gx, gy, outX, outY)) {
            outDestName = "HeartStack";
            return true;
        }
        if (findClosestValidRoomSlabForThing(cp->world, myTag, (dk2::CThing *) obj,
                                             kRoomTreasury, gx, gy, outX, outY)) {
            outDestName = "Treasury";
            return true;
        }
        if (findClosestValidRoomSlabForThing(cp->world, myTag, (dk2::CThing *) obj,
                                             CRoom_typeId_DungeonHeart, gx, gy, outX, outY)) {
            outDestName = "Heart";
            return true;
        }
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (heart) {
            for (int r = 0; r <= 2; ++r) {
                for (int dy = -r; dy <= r; ++dy) {
                    for (int dx = -r; dx <= r; ++dx) {
                        if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                        int tx = (int) heart->x + dx;
                        int ty = (int) heart->y + dy;
                        if (tx < 0 || ty < 0) continue;
                        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                        dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                        if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag) continue;
                        if (dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) obj, tx, ty)) {
                            outX = (uint16_t) tx;
                            outY = (uint16_t) ty;
                            outDestName = "Heart";
                            return true;
                        }
                    }
                }
            }
        }
        return false;
    }

    bool dropObjectSafeAt(dk2::CPlayer *player, dk2::CObject *obj, uint16_t destX, uint16_t destY) {
        if (!player || !obj) return false;
        dk2::Vec3i dropLoc = { ((int) destX << 12) + 2048, ((int) destY << 12) + 2048, 0 };
        uint16_t direction = 0;
        // CPlayer::dropThingFromHand reads inst__playerAction.evData3 to assign
        // whoGetsThisFromADrop to a creature; zero it cleanly for room/ground gold drops.
        uint32_t savedEvData3 = player->inst__playerAction.evData3;
        player->inst__playerAction.evData3 = 0;
        int dropped = player->dropThingFromHand(&dropLoc, &direction);
        player->inst__playerAction.evData3 = savedEvData3;
        return dropped != 0 && !player->hasThingInHand(obj->f0_tagId);
    }

    bool safeMoveGoldObjectToTile(dk2::MyComputerPlayer *cp, dk2::CObject *obj,
                                  uint16_t destX, uint16_t destY) {
        if (!cp || !cp->cplayer || !cp->world || !obj || obj->f0_tagId == 0 || obj->fE_type != 2) {
            return false;
        }
        dk2::CPlayer *p = cp->cplayer;
        if (p->thingsInHand_count != 0 || p->maxNumberOfThingsInHand == 0) return false;
        if (p->hasThingInHand(obj->f0_tagId)) return false;
        if (!obj->sub_49C160((int16_t) p->f0_tagId)) return false;
        if (!dk2::checkPlayerAllowToDrop(cp->world, p->f0_tagId, (dk2::CThing *) obj,
                                         (int) destX, (int) destY)) {
            return false;
        }

        uint16_t origX = (uint16_t) (obj->f16_pos.x >> 12);
        uint16_t origY = (uint16_t) (obj->f16_pos.y >> 12);
        if (!p->takeThingInHand(obj->f0_tagId)) return false;
        if (dropObjectSafeAt(p, obj, destX, destY)) {
            invalidateTickCaches(cp);
            return true;
        }

        if (p->hasThingInHand(obj->f0_tagId)) {
            if (!dropObjectSafeAt(p, obj, origX, origY)) {
                dk2::Pos2us *heart = p->getDungeonHeartPosition();
                if (heart) dropObjectSafeAt(p, obj, heart->x, heart->y);
            }
        }
        return false;
    }

}  // namespace patch::smart_ai::detail

char patch::smart_ai::tickStragglerPunish(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartStragglerPunish()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || !isActiveComputerPlayer(cp->cplayer) || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (isPeaceTruceActive(tick)) return tendancySpeedLeft;
    if (!g_aiState.stragglerPunishInitLogged) {
        g_aiState.stragglerPunishInitLogged = true;
        aiLog("[smart_ai] smart-straggler-punish enabled: fair-vis=true | interval=%d hp<=%d%% maxGroup=%d manaReserve=%d",
              stragglerPunishIntervalTicks(), stragglerPunishHpPercent(),
              stragglerPunishMaxGroup(), stragglerPunishManaReserve());
    }

    int interval = stragglerPunishIntervalTicks();
    if (tactics->stragglerPunishAttempted && tick >= tactics->lastStragglerPunishTick
        && (int32_t) (tick - tactics->lastStragglerPunishTick) < interval) {
        return tendancySpeedLeft;
    }
    tactics->stragglerPunishAttempted = true;
    tactics->lastStragglerPunishTick = tick;

    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    if (visGrid.empty()) return tendancySpeedLeft;

    RoomInventory rooms;
    collectRoomInventory(cp, rooms);
    bool hasPrisonSpace = (rooms.prison.rooms > 0 && rooms.prison.used < rooms.prison.capacity);

    // v27.0 Wave 1 Polish + v30.0 Wave E5-6 (BUG-S3-05): Keep Part 1 (0xD8 unconscious capture-imp) reachable
    // when Prison has free space even if 0 standing enemies are visible on visGrid!
    const PlayerTactics::BeliefBlackboard &bbStrag = refreshBeliefBlackboard(cp, *tactics);
    if (bbStrag.visibleEnemySnapCount == 0 && !hasPrisonSpace) {
        return tendancySpeedLeft;
    }

    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));

    struct VisibleEnemy {
        dk2::CCreature *creature = nullptr;
        uint16_t ownerTag = 0;
        uint16_t tx = 0;
        uint16_t ty = 0;
        int hpPct = 100;
        int level = 1;
        bool worker = false;
        bool unconscious = false;
        bool onOwnTile = false;
        bool nearTerritory = false;
    };
    std::vector<VisibleEnemy> visibleEnemies;

    uint16_t myTag = cp->cplayer->f0_tagId;
    int pGuard = 0;
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && pGuard < 32; ++pGuard) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        pTag = other->nextIdx;
        if (!isHostileKeeperId(cp, other->f0_tagId)) continue;

        int cGuard = 0;
        for (dk2::CCreature *ec = (dk2::CCreature *) getSceneObjectSafe(other->ownedCreature_first);
             ec && cGuard < 512;
             ++cGuard) {
            uint16_t nextCTag = ec->fC_playerNodeY;
            bool ecIsUnconscious = (isUnconsciousBody(ec));
            bool ecValidFlags = ecIsUnconscious
                                ? ((ec->stateFlags & 0x00000001u) == 0 && !other->hasThingInHand(ec->f0_tagId))
                                : ((ec->stateFlags & 0x00200001u) == 0);
            // v30.0 Wave E15-P1-3 (BUG-S3-03): Never skip drop-stunned (0x4C) enemies in ecInOwnCaptiveRoom!
            bool ecInOwnCaptiveRoom = (ec->turncoatTimer != 0)
                                      || (ec->chickenTimer != 0)
                                      || isEnemyHiddenOrCaptive(ec);
            if (ec->creatureData && ec->f3C_health > 0 && ecValidFlags && !ecInOwnCaptiveRoom
                && !isCreatureHornedReaper(cp->world, ec)) {
                int ex = (int) (ec->f16_pos.x >> 12);
                int ey = (int) (ec->f16_pos.y >> 12);
                if (isGridCellVisible(visGrid, visW, visH, ex, ey)) {
                    VisibleEnemy ve;
                    ve.creature = ec;
                    ve.ownerTag = other->f0_tagId;
                    ve.tx = (uint16_t) ex;
                    ve.ty = (uint16_t) ey;
                    ve.hpPct = creatureHealthPercent(ec);
                    ve.level = (int) ec->level;
                    ve.worker = isWorker(ec);
                    ve.unconscious = (isUnconsciousBody(ec));
                    dk2::MyMapElement *me = cp->world->v_getMapElem(ex, ey);
                    ve.onOwnTile = (me && (me->_playerIdFFF & 0x0FFFu) == myTag);
                    ve.nearTerritory = ve.onOwnTile || isNearOwnTerritory(cp->world, myTag, ex, ey, 4);
                    visibleEnemies.push_back(ve);
                }
            }
            if (nextCTag == 0 || nextCTag == ec->f0_tagId || nextCTag >= 4096u || !dk2::sceneObjectsPresent[nextCTag]) {
                break;
            }
            ec = (dk2::CCreature *) dk2::sceneObjects[nextCTag];
        }
    }

    if (visibleEnemies.empty()) return tendancySpeedLeft;

    // 1. Capture an unconscious enemy straggler (0xD8) when a Prison has free capacity
    //    and no conscious enemy fighters are guarding it nearby.
    if (hasPrisonSpace && tendancySpeedLeft > 0) {
        const VisibleEnemy *bestCapture = nullptr;
        for (const VisibleEnemy &ve : visibleEnemies) {
            if (!ve.unconscious || !ve.nearTerritory) continue;
            if (ve.creature->beingDragged != 0) continue;
            if (isValidRoomTag(ve.creature->roomId)) {
                dk2::CRoom *r = (dk2::CRoom *) dk2::sceneObjects[ve.creature->roomId];
                if (r && r->playerId == myTag && r->typeId == kRoomPrison) continue;
            }
            if (wasTagOnCooldown(tactics->stragglerPunishCooldowns, 16,
                                 ve.creature->f0_tagId, tick, 240u)) {
                continue;
            }
            bool guarded = false;
            for (const VisibleEnemy &otherE : visibleEnemies) {
                if (otherE.unconscious || otherE.worker) continue;
                if (std::max(std::abs((int) otherE.tx - (int) ve.tx),
                             std::abs((int) otherE.ty - (int) ve.ty)) <= 3) {
                    guarded = true;
                    break;
                }
            }
            if (guarded) continue;

            // Skip if one of our healthy imps is already adjacent.
            bool impNear = false;
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (isWorker(c) && c->f3C_health > 0 && !isUnconsciousBody(c)
                    && isNearTile(c, ve.tx, ve.ty, 2)) {
                    impNear = true;
                    break;
                }
            }
            if (impNear) continue;

            if (!bestCapture || ve.level > bestCapture->level) {
                bestCapture = &ve;
            }
        }

        if (bestCapture) {
            std::vector<dk2::CCreature *> freeImps;
            collectFreeIdleImps(cp, hotPoints, hotCount, freeImps);
            dk2::CCreature *bestImp = pickNearestIdleImp(
                cp, *tactics, freeImps, tactics->stragglerImpCooldowns, 8,
                bestCapture->tx, bestCapture->ty, tick);
            uint16_t dropX = 0;
            uint16_t dropY = 0;
            if (bestImp && findValidDropTileAroundPoint(cp->world, myTag, bestImp,
                                                        bestCapture->tx, bestCapture->ty, 2, dropX, dropY)) {
                bool moved = safeMoveCreatureToTile(cp, bestImp, dropX, dropY, "straggler-capture-imp");
                recordTagCooldown(tactics->stragglerPunishCooldowns, 16,
                                  tactics->stragglerPunishCooldownNext,
                                  bestCapture->creature->f0_tagId, tick, moved);
                recordImpOnRecentArray(tactics->stragglerImpCooldowns, 8, bestImp->f0_tagId, tick, moved);
                if (moved) {
                    // v30.0 Wave E15-P1-3: Protect capture-imp from immediate evacuateImps/emerg-save!
                    recordImpOnRecentArray(tactics->prisonerImpCooldowns, 16, bestImp->f0_tagId, tick, true);
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] straggler-punish: player=%d tick=%u capture-imp tag=%d -> "
                          "unconscious enemy tag=%d(lvl=%d) at (%u,%u) drop=%u,%u",
                          (int) myTag, tick, bestImp->f0_tagId, bestCapture->creature->f0_tagId,
                          bestCapture->level, (unsigned) bestCapture->tx, (unsigned) bestCapture->ty,
                          (unsigned) dropX, (unsigned) dropY);
                }
            }
        }
    }

    // 2. Finish off / disable a detached conscious enemy straggler with Thunderbolt / Chicken,
    //    or deliver a Thunderbolt capture series onto an enemy standing on own territory when
    //    Prison has free space (Prison -> TortureRoom synergy).
    bool captureSeriesMode = smartHealLightningSynergy() && hasPrisonSpace;
    uint32_t spellCooldown = captureSeriesMode ? (uint32_t) std::min(interval, 45)
                                               : (uint32_t) std::max(interval, 120);
    if (tendancySpeedLeft <= 0
        || (tactics->lastStragglerSpellTick != 0 && tick >= tactics->lastStragglerSpellTick
            && (tick - tactics->lastStragglerSpellTick) < spellCooldown)) {
        return tendancySpeedLeft;
    }

    int maxGroup = stragglerPunishMaxGroup();
    int maxHpPct = stragglerPunishHpPercent();
    const VisibleEnemy *bestTarget = nullptr;
    int bestTargetGroup = 0;
    int bestScore = INT32_MIN;

    for (const VisibleEnemy &ve : visibleEnemies) {
        if (ve.unconscious || !ve.nearTerritory) continue;
        if (ve.creature->beingDragged != 0
            || (ve.creature->stateFlags & 0x00200001u) != 0
            || ve.creature->cstate.currentStateId == 51
            || ve.creature->cstate.currentStateId == 52
            || ve.creature->cstate.currentStateId == 193) {
            continue;
        }
        uint32_t targetCd = (captureSeriesMode && ve.onOwnTile && !ve.worker) ? 45u : 240u;
        if (wasTagOnCooldown(tactics->stragglerPunishCooldowns, 16,
                             ve.creature->f0_tagId, tick, targetCd)) {
            continue;
        }

        int nearbyGroup = 0;
        for (const VisibleEnemy &otherE : visibleEnemies) {
            if (otherE.unconscious || otherE.worker) continue;
            if (otherE.ownerTag != ve.ownerTag) continue;
            if (std::max(std::abs((int) otherE.tx - (int) ve.tx),
                         std::abs((int) otherE.ty - (int) ve.ty)) <= 5) {
                ++nearbyGroup;
            }
        }
        int effectiveGroup = std::max(1, nearbyGroup);
        if (effectiveGroup > maxGroup) continue;

        bool lowHp = (ve.hpPct <= maxHpPct);
        bool loneTrespasser = (ve.onOwnTile && effectiveGroup == 1 && (!ve.worker || ve.hpPct <= 75));
        bool captureCandidate = captureSeriesMode && ve.onOwnTile && !ve.worker && effectiveGroup <= 2;
        if (!lowHp && !loneTrespasser && !captureCandidate) continue;
        // v29.0 A11-22: Respect Horny mana bank/warchest & never waste Bolt on full-HP Lv1 fodder!
        if (!tactics->situation.heartInDanger) {
            if (isHornyManaBankingActive(cp, tactics, tick)) continue;
            int hFloorSt = 105000;
            if (isHornyWarchestHeld(cp, tactics, tick, &hFloorSt) && (cp->cplayer->mana - 6000) < hFloorSt) continue;
            if (ve.level <= 1 && ve.hpPct >= 95 && !ve.worker && effectiveUnitValue(ve.creature->typeId, ve.level) < 500) continue;
        }

        // v29.0 A6-6: Spare <25% HP valuable Good Heroes in CaptureMode from lethal straggler Bolt!
        if (tactics->synergy.captureModeActive && !tactics->situation.heartInDanger && hasPrisonSpace
            && ve.creature && ve.creature->f24_playerId == dk2::g_goodPlayerId && ve.hpPct < 25) {
            uint8_t hTid = ve.creature->typeId;
            if (hTid == 19u || hTid == 16u || hTid == 13u || hTid == 15u || hTid == 20u
                || hTid == 28u || hTid == 30u || isHeroBossCreature(ve.creature)
                || ((hTid == 17u || hTid == 25u) && ve.level >= 3)) {
                continue;
            }
        }
        if (smartSpellValue() && !captureCandidate && ve.hpPct <= 25 && ve.level <= 4) {
            int ownFightersNear = 0;
            for (dk2::CCreature *oc : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(oc) || oc->f3C_health <= 0) continue;
                if (isNearTile(oc, ve.tx, ve.ty, 2)) ++ownFightersNear;
            }
            if (ownFightersNear >= 2) continue;
        }

        int score = (100 - ve.hpPct) * 3 + ve.level * 25
                    + (ve.onOwnTile ? (captureCandidate ? 120 : 40) : 0)
                    + (!ve.worker ? 35 : 0)
                    + (hasPrisonSpace ? 20 : 0)
                    - effectiveGroup * 15;
        if (score > bestScore) {
            bestScore = score;
            bestTarget = &ve;
            bestTargetGroup = effectiveGroup;
        }
    }

    if (!bestTarget) return tendancySpeedLeft;

    // v14.0 Heal-First sync: during active main combat, never drain combat Heal mana
    // on low-value straggler pokes or enemy workers when mana is below safe headroom.
    if (smartHealFirstEconomy() && hasRealCombatImpl(cp) && cp->cplayer->maxMana > 0) {
        int sManaPct = std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana), 0, 100);
        if (bestTarget->worker && sManaPct < 70) {
            return tendancySpeedLeft;
        }
        bool highValueCapture = (captureSeriesMode && bestTarget->onOwnTile
                                 && !bestTarget->worker && bestTarget->hpPct <= 45);
        if (sManaPct < 55 && !highValueCapture) {
            return tendancySpeedLeft;
        }
    }

    const char *stragArbReason = nullptr;
    int baseReserve = smartManaArbitrage()
                      ? computeArbitratedManaReserve(cp, tactics, ManaConsumer::StragglerPunish, &stragArbReason)
                      : effectiveManaReserve(cp);
    int minReserve = std::max(baseReserve, stragglerPunishManaReserve());
    int spellCost = 0;
    const char *availReason = "unknown";
    int chosenSpell = 0;
    bool preferBoltForCapture = captureSeriesMode && bestTarget->onOwnTile && !bestTarget->worker;
    int ownNearStrag = countOwnCombatNearTile(cp, bestTarget->tx, bestTarget->ty, 5);
    int stragRawPwr = bestTarget->creature ? rawPower1v1(bestTarget->creature->typeId, bestTarget->level) : 0;
    // v29.0 A16-64: On tanky Lv5+ lone stragglers (rawPower >= 3000, HP >= 70%, >= 2 allies nearby),
    // Chicken (10k, 60-90s disable) mathematically crushes Thunderbolt (6k, ~15% HP chip)!
    bool canChickenStraggler = !bestTarget->worker
                               && !isCreatureImmuneToChicken(bestTarget->creature)
                               && effectiveUnitValue(bestTarget->creature->typeId, bestTarget->level) >= 1500
                               && bestTarget->level >= 4 && bestTarget->hpPct >= 60
                               && ownNearStrag > 0;
    bool preferChickenTankStrag = (canChickenStraggler && !preferBoltForCapture
                                   && stragRawPwr >= 2500 && bestTarget->hpPct >= 65 && ownNearStrag >= 1);
    int chickenStragReserve = std::max(minReserve, 12000);
    if (preferBoltForCapture
        && canPlayerCastSpellNow(cp, kSpellThunderbolt, minReserve, spellCost, availReason)) {
        chosenSpell = kSpellThunderbolt;
    } else if (smartSpellValue() && (preferChickenTankStrag || (canChickenStraggler && bestTarget->level >= 5))
        && canPlayerCastSpellNow(cp, kSpellChicken, chickenStragReserve, spellCost, availReason)) {
        chosenSpell = kSpellChicken;
    } else if (canPlayerCastSpellNow(cp, kSpellThunderbolt, minReserve, spellCost, availReason)) {
        chosenSpell = kSpellThunderbolt;
    } else if (canChickenStraggler
               && canPlayerCastSpellNow(cp, kSpellChicken, chickenStragReserve, spellCost, availReason)) {
        chosenSpell = kSpellChicken;
    }

    if (chosenSpell == 0) {
        if (smartManaArbitrage() && availReason && strcmp(availReason, "mana-reserve") == 0
            && cp->cplayer->mana >= std::max(spellCost, stragglerPunishManaReserve())
            && shouldLogThrottled(tactics->manaArbitrageLogSet, tactics->lastManaArbitrageLogTick, tick, 600u)) {
            aiLog("[smart_ai] mana-arbitrage: player=%d tick=%u consumer=%s held reserve=%d mana=%d cost=%d reason=%s",
                  (int) myTag, tick, manaConsumerName(ManaConsumer::StragglerPunish),
                  minReserve, cp->cplayer->mana, spellCost, stragArbReason ? stragArbReason : "reserve");
        }
        return tendancySpeedLeft;
    }

    int manaBefore = cp->cplayer->mana;
    const char *castMode = "unknown";
    const char *failReason = "unknown";
    bool castOk = castSpellAtTargetCreature(cp, chosenSpell, bestTarget->creature, castMode, failReason);
    recordTagCooldown(tactics->stragglerPunishCooldowns, 16,
                      tactics->stragglerPunishCooldownNext,
                      bestTarget->creature->f0_tagId, tick, castOk);
    if (castOk) {
        tactics->lastStragglerSpellTick = tick;
        --tendancySpeedLeft;
        aiLog("[smart_ai] straggler-punish: player=%d tick=%u cast %s(%s) -> enemy tag=%d(lvl=%d hp=%d%% grp=%d) "
              "at (%u,%u) cost=%d mana=%d->%d",
              (int) myTag, tick, keeperSpellName(chosenSpell), castMode,
              bestTarget->creature->f0_tagId, bestTarget->level, bestTarget->hpPct, bestTargetGroup,
              (unsigned) bestTarget->tx, (unsigned) bestTarget->ty,
              spellCost, manaBefore, cp->cplayer->mana);
        if (smartSpellValue() && aiTelemetrySnapshots()) {
            char chosenBuf[64];
            snprintf(chosenBuf, sizeof(chosenBuf), "%s->tag%d(straggler)",
                     keeperSpellName(chosenSpell), bestTarget->creature->f0_tagId);
            char rBuf[96];
            snprintf(rBuf, sizeof(rBuf), "lvl=%d hp=%d%% grp=%d",
                     bestTarget->level, bestTarget->hpPct, bestTargetGroup);
            logAiDecision(cp, tactics, tick, "spell", chosenBuf, "SaveMana", rBuf);
        }
    }

    return tendancySpeedLeft;
}

char patch::smart_ai::tickStragglerSelfPreserve(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !stragglerSelfPreserve()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || !isActiveComputerPlayer(cp->cplayer) || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.selfPreserveInitLogged) {
        g_aiState.selfPreserveInitLogged = true;
        aiLog("[smart_ai] straggler-self-preserve enabled: fair-vis=true | interval=%d maxDist=%d hp<=%d%% cd=%d",
              stragglerPreserveIntervalTicks(), stragglerPreserveMaxDist(),
              stragglerPreserveHpPercent(), stragglerPreserveCooldownTicks());
    }

    int interval = stragglerPreserveIntervalTicks();
    if (tactics->selfPreserveAttempted && tick >= tactics->lastSelfPreserveTick
        && (int32_t) (tick - tactics->lastSelfPreserveTick) < interval) {
        return tendancySpeedLeft;
    }
    tactics->selfPreserveAttempted = true;
    tactics->lastSelfPreserveTick = tick;

    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;

    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    if (visGrid.empty()) return tendancySpeedLeft;

    uint16_t myTag = cp->cplayer->f0_tagId;

    // Collect positions of our living conscious combat units and fairly visible hostile combat units.
    struct UnitPos {
        uint16_t tag = 0;
        int x = 0;
        int y = 0;
    };
    std::vector<UnitPos> ownCombat;
    std::vector<UnitPos> visibleHostiles;

    int ownGuard = 0;
    for (dk2::CCreature *c = (dk2::CCreature *) getSceneObjectSafe(cp->cplayer->ownedCreature_first);
         c && ownGuard < 512;
         ++ownGuard) {
        uint16_t nextTag = c->fC_playerNodeY;
        if (c->creatureData && !isWorker(c) && c->f3C_health > 0
            && (c->stateFlags & 0x00200001u) == 0 && !isUnconsciousBody(c)) {
            ownCombat.push_back({c->f0_tagId, (int) (c->f16_pos.x >> 12), (int) (c->f16_pos.y >> 12)});
        }
        if (nextTag == 0 || nextTag == c->f0_tagId || nextTag >= 4096u || !dk2::sceneObjectsPresent[nextTag]) {
            break;
        }
        c = (dk2::CCreature *) dk2::sceneObjects[nextTag];
    }

    int pGuard = 0;
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && pGuard < 32; ++pGuard) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        pTag = other->nextIdx;
        if (!isHostileKeeperId(cp, other->f0_tagId)) continue;
        int cGuard = 0;
        for (dk2::CCreature *ec = (dk2::CCreature *) getSceneObjectSafe(other->ownedCreature_first);
             ec && cGuard < 512;
             ++cGuard) {
            uint16_t nextCTag = ec->fC_playerNodeY;
            if (ec->creatureData && !isWorker(ec) && ec->f3C_health > 0
                && (ec->stateFlags & 0x00200001u) == 0 && !isUnconsciousBody(ec)
                && !isEnemyHiddenOrCaptive(ec)) {
                int ex = (int) (ec->f16_pos.x >> 12);
                int ey = (int) (ec->f16_pos.y >> 12);
                if (isGridCellVisible(visGrid, visW, visH, ex, ey)) {
                    visibleHostiles.push_back({ec->f0_tagId, ex, ey});
                }
            }
            if (nextCTag == 0 || nextCTag == ec->f0_tagId || nextCTag >= 4096u || !dk2::sceneObjectsPresent[nextCTag]) {
                break;
            }
            ec = (dk2::CCreature *) dk2::sceneObjects[nextCTag];
        }
    }

    struct PreserveCandidate {
        dk2::CCreature *creature = nullptr;
        int tx = 0;
        int ty = 0;
        int hpPct = 100;
        int allies = 0;
        int enemies = 0;
        int priority = 0;
        const char *reason = "";
    };
    std::vector<PreserveCandidate> candidates;

    int maxDist = stragglerPreserveMaxDist();
    int hpThreshold = stragglerPreserveHpPercent();
    int cooldown = stragglerPreserveCooldownTicks();

    ownGuard = 0;
    for (dk2::CCreature *c = (dk2::CCreature *) getSceneObjectSafe(cp->cplayer->ownedCreature_first);
         c && ownGuard < 512;
         ++ownGuard) {
        uint16_t nextTag = c->fC_playerNodeY;
        uint32_t effPreserveCd = isWorker(c) ? std::max<uint32_t>((uint32_t) cooldown, 480u) : (uint32_t) cooldown;
        if (c->creatureData && c->f3C_health > 0 && c->_belongsTo((int16_t) myTag)
            && !cp->cplayer->hasThingInHand(c->f0_tagId)
            && (c->stateFlags & 0x00200001u) == 0
            && !isUnconsciousBody(c)
            && !creatureIsRecovering(c)
            && !isWoundedRecoveryActive(cp, c)
            && !wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, c->f0_tagId, tick, effPreserveCd)) {
            int tx = (int) (c->f16_pos.x >> 12);
            int ty = (int) (c->f16_pos.y >> 12);
            if (tx >= 0 && ty >= 0 && cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                uint16_t tileOwner = me ? (me->_playerIdFFF & 0x0FFFu) : 0;
                if (tileOwner != myTag) {
                    int distFromHeart = std::max(std::abs(tx - (int) heart->x), std::abs(ty - (int) heart->y));
                    bool onEnemyTile = isHostileKeeperId(cp, tileOwner);
                    bool inFriendlyCta = isInsideFriendlyCallToArms(cp, *tactics, tx, ty);

                    int allies = 0;
                    int enemies = 0;
                    // v30.0 Wave E18-5: Wall-aware anti-bait counts (O(1) fightWalkField + fast midpoint check, 0 per-pair BFS!)
                    const PlayerTactics::CachedWalkField *spWf =
                        (tactics->fightWalkField.valid && tactics->fightWalkField.sample(tx, ty) < PlayerTactics::CachedWalkField::kInf)
                        ? &tactics->fightWalkField : nullptr;
                    for (const UnitPos &ep : visibleHostiles) {
                        if (std::max(std::abs(ep.x - tx), std::abs(ep.y - ty)) <= 6) {
                            bool sameSide = spWf ? (spWf->sample(ep.x, ep.y) < PlayerTactics::CachedWalkField::kInf)
                                                 : (!isSolidOrBlockedTile(cp->world, (tx + ep.x) / 2, (ty + ep.y) / 2));
                            if (sameSide) ++enemies;
                        }
                    }
                    for (const UnitPos &up : ownCombat) {
                        if (up.tag == c->f0_tagId) continue;
                        if (std::max(std::abs(up.x - tx), std::abs(up.y - ty)) <= 5) {
                            if (!spWf || spWf->sample(up.x, up.y) < PlayerTactics::CachedWalkField::kInf) ++allies;
                        }
                    }

                    int hpPct = creatureHealthPercent(c);
                    bool worker = isWorker(c);
                    bool friendlyCtaActive = ((cp->flags & MCPF_CallToArmsInUse) != 0) || tactics->fairCtaActive;
                    const char *reason = nullptr;
                    int prio = 0;

                    // v16.0 Phase 1 + v26.0 Wave 4H-A (#71): Stop sabotaging our own CTA waves & imp-room-raid Imps!
                    if (worker) {
                        // v28.0 Phase F3 + F9 (#44) + v30.0 Wave E14-5a: Extend rescue/prisoner-haul shield to 210u
                        // strictly when (draggingId != 0 || hpPct >= 75); wounded Imps (<= 50% HP) ALWAYS evacuate!
                        bool onRescueMissionW = (c->draggingId != 0 && hpPct > 50);
                        if (!onRescueMissionW && hpPct > 50) {
                            uint32_t haulWinW = (c->draggingId != 0 || hpPct >= 75) ? 210u : 90u;
                            for (const RecentImpMove &rm : tactics->rescueImpCooldowns) {
                                if (rm.used && rm.tag == c->f0_tagId && tick >= rm.tick && (tick - rm.tick) < haulWinW) {
                                    onRescueMissionW = true;
                                    break;
                                }
                            }
                            for (const RecentImpMove &rm : tactics->prisonerImpCooldowns) {
                                if (rm.used && rm.tag == c->f0_tagId && tick >= rm.tick && (tick - rm.tick) < haulWinW) {
                                    onRescueMissionW = true;
                                    break;
                                }
                            }
                        }
                        if (!onRescueMissionW && !inFriendlyCta && allies == 0 && enemies > 0
                            && (onEnemyTile || distFromHeart > maxDist / 2 || hpPct <= hpThreshold)) {
                            reason = onEnemyTile ? "imp-enemy-tile" : "imp-isolated-threat";
                            prio = 250 + (100 - hpPct) + enemies * 25 + (onEnemyTile ? 60 : 0);
                        }
                    } else {
                        // v27.0 Anti-Bait / Anti-Kite Self-Preserve + Audit Fix (4.2):
                        // Never pull a healthy (>70% HP) frontline vanguard tank out of our OWN active CTA push
                        // while the rest of the column is walking through a narrow doorway!
                        bool severeBait = (!inFriendlyCta || hpPct <= 60)
                                          && ((allies == 0 && ((onEnemyTile && enemies >= 2) || enemies >= 3))
                                              || (allies == 1 && (enemies >= 4 || (onEnemyTile && enemies >= 3 && hpPct <= 75))));
                        if (severeBait) {
                            // v29.0 A11-8: 151u (<=150t) immunity window; 22% floor for melee, 28% for fragile VIP/backliners!
                            int immHpFloor = (creatureDropRole(c) == DropRole::RangedOrMagic || isDarkAngelCreature(c)
                                              || isVampireCreature(c) || isHeroMonk(c)) ? 28 : 22;
                            if ((hpPct > immHpFloor && wasTagOnCooldown(tactics->sniperDropImmunity, c->f0_tagId, tick, 151u))
                                || (hpPct >= 75 && wasTagOnCooldown(tactics->combatMicroCooldowns, 64, c->f0_tagId, tick, 60u))) {
                                reason = nullptr;
                            } else {
                                reason = "anti-bait-outnumbered";
                                prio = 340 + (enemies - allies) * 45 + (100 - hpPct) * 2 + (int) c->level * 20;
                            }
                        } else if (!inFriendlyCta && allies <= 1 && (distFromHeart > maxDist || onEnemyTile)) {
                            // v18.5 + v26.0 Wave 4G (#53): Never bounce a healthy fighter back within 240t of a pro
                            // combat-micro drop (kills 751x hidden proxy-drop <-> straggler-self-preserve ping-pongs!).
                            if (hpPct > 40 && wasTagOnCooldown(tactics->combatMicroCooldowns, 64, c->f0_tagId, tick, 240u)) {
                                reason = nullptr;
                            } else if (hpPct <= hpThreshold && (enemies > 0 || c->isInBattleFlag != 0 || onEnemyTile)) {
                                reason = "wounded-detached";
                                prio = 300 + (100 - hpPct) * 3 + (int) c->level * 20;
                            } else if (!friendlyCtaActive && enemies > allies + 1) {
                                reason = "outnumbered-detached";
                                prio = 220 + (enemies - allies) * 40 + (int) c->level * 20;
                            } else if (!friendlyCtaActive && onEnemyTile && allies == 0 && distFromHeart > maxDist) {
                                reason = "deep-enemy-territory";
                                prio = 180 + distFromHeart * 4 + (int) c->level * 15;
                            }
                        }
                    }

                    if (reason) {
                        candidates.push_back({c, tx, ty, hpPct, allies, enemies, prio, reason});
                    }
                }
            }
        }
        if (nextTag == 0 || nextTag == c->f0_tagId || nextTag >= 4096u || !dk2::sceneObjectsPresent[nextTag]) {
            break;
        }
        c = (dk2::CCreature *) dk2::sceneObjects[nextTag];
    }

    if (candidates.empty()) return tendancySpeedLeft;

    std::sort(candidates.begin(), candidates.end(),
              [](const PreserveCandidate &a, const PreserveCandidate &b) {
                  return a.priority > b.priority;
              });

    int maxMoves = std::min(2, (int) tendancySpeedLeft);
    int movesDone = 0;
    for (const PreserveCandidate &cand : candidates) {
        if (movesDone >= maxMoves || tendancySpeedLeft <= 0) break;

        bool moved = false;
        uint16_t destX = heart->x;
        uint16_t destY = heart->y;
        const char *destName = "Heart";

        if (!isWorker(cand.creature)) {
            // v27.0 Live-Spectator Fix: Purposeful Need-Based Rescue Destination!
            // Never drop wounded/unhappy/specialist creatures aimlessly onto bare Heart floor:
            //  - Angry -> Temple -> Lair -> Hatchery
            //  - Wounded (< 85% HP) -> Lair / Hatchery / Temple (moveWoundedToRecovery)
            //  - Healthy Warlock w/ pending research -> Library; healthy Crafter w/ queue -> Workshop
            //  - Healthy w/ no specific need -> Lair / Hatchery / Heart!
            HotPoint spHotPoints[16];
            int spHotCount = collectHotPoints(cp, spHotPoints, (int) (sizeof(spHotPoints) / sizeof(spHotPoints[0])));
            auto trySmartDropRoom = [&](uint8_t rType, const char *rLbl) -> bool {
                bool allowFull = (rType == kRoomLair);
                dk2::CRoom *rm = findBestSafeOwnRoom(cp, (int) rType, true, allowFull, spHotPoints, spHotCount, tick);
                uint16_t rx = 0, ry = 0;
                if (rm && findValidRoomDropTile(cp->world, myTag, cand.creature, rm, rx, ry)
                    && safeMoveCreatureToTile(cp, cand.creature, rx, ry, "straggler-self-preserve")) {
                    moved = true;
                    destX = rx;
                    destY = ry;
                    destName = rLbl;
                    return true;
                }
                return false;
            };
            if (cand.creature->cstate.anger.state >= 1) {
                trySmartDropRoom(kRoomTemple, "Temple") || trySmartDropRoom(kRoomLair, "Lair") || trySmartDropRoom(kRoomHatchery, "Hatchery");
            } else if (cand.hpPct < 85) {
                WoundedMoveResult res;
                if (moveWoundedToRecovery(cp, cand.creature, res) && res.moved) {
                    moved = true;
                    destX = res.tileX;
                    destY = res.tileY;
                    destName = res.usedRoom ? recoveryRoomName(res.roomType) : "Heart";
                }
            } else {
                if ((isWarlockCreature(cand.creature) || isHeroWizard(cand.creature)) && playerHasPendingResearch(cp)) {
                    trySmartDropRoom(kRoomLibrary, "Library");
                } else if (isWorkshopSpecialist(cand.creature) && cp->cplayer->manufactures.numberOfUsedItems > 0) {
                    trySmartDropRoom(kRoomWorkshop, "Workshop");
                }
                if (!moved) {
                    trySmartDropRoom(kRoomLair, "Lair") || trySmartDropRoom(kRoomHatchery, "Hatchery");
                }
            }
        }
        if (!moved) {
            if (findValidDropTileAroundPoint(cp->world, myTag, cand.creature,
                                             heart->x, heart->y, 3, destX, destY)) {
                moved = safeMoveCreatureToTile(cp, cand.creature, destX, destY, "straggler-self-preserve");
            }
        }

        recordTagCooldown(tactics->selfPreserveCooldowns, 32,
                          tactics->selfPreserveCooldownNext,
                          cand.creature->f0_tagId, tick, moved);
        if (moved) {
            if (isWorker(cand.creature)) {
                // v18.5/v25.0: Sync worker evacuation cooldown AND untag dangerous dig/gold tasks around
                // the recall point so the Imp doesn't walk straight back into the same ambush 5s later!
                rememberEvacAttempt(*tactics, cand.creature->f0_tagId, tick, true);
                rememberImpMove(*tactics, cand.creature->f0_tagId, tick, true, patch::smart_ai::impEvacuateWorkerCooldown());
                untagDigTasksNearPoint(cp, *tactics, cand.tx, cand.ty, 5, tick);
            } else {
                // v26.0 Wave 4G (#53): Mutual cooldown with proxy-drop so a recalled fighter isn't
                // immediately thrown back onto the frontline!
                recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                  tactics->combatMicroCooldownNext, cand.creature->f0_tagId, tick, true);
            }
            ++movesDone;
            --tendancySpeedLeft;
            aiLog("[smart_ai] straggler-self-preserve: player=%d tick=%u recalled %s tag=%d(lvl=%d hp=%d%%) "
                  "from (%d,%d) -> (%u,%u %s) allies=%d enemies=%d reason=%s",
                  (int) myTag, tick, isWorker(cand.creature) ? "imp" : "fighter",
                  cand.creature->f0_tagId, (int) cand.creature->level, cand.hpPct,
                  cand.tx, cand.ty, (unsigned) destX, (unsigned) destY, destName,
                  cand.allies, cand.enemies, cand.reason);
        }
    }

    return tendancySpeedLeft;
}

char patch::smart_ai::tickLooseGoldPickup(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartLooseGoldPickup()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || !isActiveComputerPlayer(cp->cplayer) || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.looseGoldInitLogged) {
        g_aiState.looseGoldInitLogged = true;
        aiLog("[smart_ai] smart-loose-gold-pickup enabled: fair-vis=true fair-drop=true | interval=%d minGold=%d maxMoves=%d",
              looseGoldIntervalTicks(), looseGoldMinAmount(), looseGoldMaxMoves());
    }

    RoomInventory lgInv;
    collectRoomInventory(cp, lgInv);
    bool noTreasuryYet = (lgInv.treasury.rooms == 0);
    bool postSkirmish = isPostSkirmishWindowActive(tactics, tick);
    bool hungryGold = patch::smart_ai::smartDigLogistics()
                      && (cp->cplayer->money < 3000
                          || tactics->activePattern == PlayerTactics::TacticalPattern::ResourcePush);
    // v27.0 Live-Spectator Fix: When no Treasury exists yet, check every 30t (1.5s) and NEVER bail out at
    // money >= 15,500g — always pick up loose floor gold and stack it onto the Dungeon Heart so Goblins/strays
    // cannot steal it! (isGoldObjectAlreadyStored already prevents any re-pickup once stacked on Heart/Treasury!)
    int interval = noTreasuryYet
                   ? 30
                   : ((postSkirmish || hungryGold) ? std::max(15, looseGoldIntervalTicks() / 2) : looseGoldIntervalTicks());
    if (tactics->looseGoldAttempted && tick >= tactics->lastLooseGoldTick
        && (int32_t) (tick - tactics->lastLooseGoldTick) < interval) {
        return tendancySpeedLeft;
    }
    tactics->looseGoldAttempted = true;
    tactics->lastLooseGoldTick = tick;

    // v29.0 Stage 1 (#11): Real DK2 vault capacity is 16,000 + slabs * 3,000 (not 15,500 + slabs * 2,500)!
    if (lgInv.treasury.rooms > 0 && lgInv.treasury.capacity > 0
        && lgInv.treasury.used >= lgInv.treasury.capacity
        && cp->cplayer->money >= 16000 + lgInv.treasury.slabs * 3000 - 250
        && !(tactics->ticksToPayday > 0 && tactics->ticksToPayday <= 450)) {
        return tendancySpeedLeft;
    }

    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    if (visGrid.empty()) return tendancySpeedLeft;

    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));

    uint16_t myTag = cp->cplayer->f0_tagId;
    int minGold = looseGoldMinAmount();

    struct LooseGoldCandidate {
        dk2::CObject *obj = nullptr;
        uint16_t tx = 0;
        uint16_t ty = 0;
        int goldHeld = 0;
        bool onOwnTile = false;
    };
    std::vector<LooseGoldCandidate> candidates;
    std::vector<uint16_t> seenObjTags;

    auto scanPlayerObjects = [&](dk2::CPlayer *owner) {
        if (!owner) return;
        int16_t firstTag = owner->ownedObject_first;
        if (firstTag <= 0) return;
        uint16_t tag = (uint16_t) firstTag;
        int guard = 0;
        while (tag != 0 && tag < 4096u && guard < 2048) {
            ++guard;
            if (!dk2::sceneObjectsPresent[tag]) break;
            dk2::CThing *thing = (dk2::CThing *) dk2::sceneObjects[tag];
            if (!thing) break;
            uint16_t nextTag = thing->fC_playerNodeY;

            if (thing->fE_type == 2) {
                bool dup = false;
                for (uint16_t s : seenObjTags) {
                    if (s == thing->f0_tagId) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) {
                    seenObjTags.push_back(thing->f0_tagId);
                    dk2::CObject *obj = (dk2::CObject *) thing;
                    if (obj->typeId >= 1 && obj->typeId <= 3
                        && obj->typeObj != nullptr
                        && (obj->typeObj->flags & 0x40) != 0
                        && obj->unionData.l40_gold.goldHeld >= 50
                        && !obj->v_f74()
                        && !cp->cplayer->hasThingInHand(obj->f0_tagId)
                        && obj->gameTicksToDestination == 0
                        && !wasTagOnCooldown(tactics->looseGoldCooldowns, 16, obj->f0_tagId, tick, 3600u)
                        && !isGoldObjectAlreadyStored(cp->world, myTag, obj)) {
                        int gx = (int) (obj->f16_pos.x >> 12);
                        int gy = (int) (obj->f16_pos.y >> 12);
                        if (gx >= 0 && gy >= 0
                            && cp->world->v_testCoordsInBounds_509090((uint32_t) gx, (uint32_t) gy)
                            && isGridCellVisible(visGrid, visW, visH, gx, gy)) {
                            dk2::MyMapElement *me = cp->world->v_getMapElem(gx, gy);
                            bool onOwnTile = (me && (me->_playerIdFFF & 0x0FFFu) == myTag);
                            // v29.0 Stage 1 (#11): Pick up 50g+ crumbs strictly on own floor; keep full minGold elsewhere!
                            int effMinGold = onOwnTile ? 50 : minGold;
                            if (obj->unionData.l40_gold.goldHeld >= effMinGold
                                && (onOwnTile || isNearOwnTerritory(cp->world, myTag, gx, gy, 2))
                                && (hotCount <= 0
                                    || !isTileNearAnyHotPoint((uint16_t) gx, (uint16_t) gy, hotPoints, hotCount, 2))) {
                                candidates.push_back({
                                    obj, (uint16_t) gx, (uint16_t) gy,
                                    obj->unionData.l40_gold.goldHeld, onOwnTile
                                });
                            }
                        }
                    }
                }
            }

            if (nextTag == tag) break;
            tag = nextTag;
        }
    };

    scanPlayerObjects(cp->cplayer);
    uint16_t neutralTag = dk2::g_neutralPlayerId;
    if (neutralTag > 0 && neutralTag < 4096u && dk2::sceneObjectsPresent[neutralTag]) {
        dk2::CPlayer *neutralPlayer = (dk2::CPlayer *) dk2::sceneObjects[neutralTag];
        if (neutralPlayer && neutralPlayer != cp->cplayer) {
            scanPlayerObjects(neutralPlayer);
        }
    }

    if (candidates.empty()) return tendancySpeedLeft;

    std::sort(candidates.begin(), candidates.end(),
              [](const LooseGoldCandidate &a, const LooseGoldCandidate &b) {
                  return a.goldHeld > b.goldHeld;
              });

    bool impsCollected = false;
    std::vector<dk2::CCreature *> freeImps;
    int maxMoves = std::min<int>(looseGoldMaxMoves() + ((postSkirmish || hungryGold) ? 1 : 0), (int) tendancySpeedLeft);
    int movesDone = 0;

    for (const LooseGoldCandidate &cand : candidates) {
        if (movesDone >= maxMoves || tendancySpeedLeft <= 0) break;

        uint16_t destX = 0;
        uint16_t destY = 0;
        const char *destName = "none";
        if (!findLooseGoldDropTile(cp, cand.obj, destX, destY, destName)) {
            continue;
        }
        // v19.9 + v27.0 Live-Spectator Fix: Only skip if dropping onto the EXACT same tile — NEVER skip gold
        // lying 1-2 tiles OUTSIDE the Heart/Treasury edge! (isGoldObjectAlreadyStored already filters stored piles!)
        if (cand.tx == destX && cand.ty == destY) {
            recordTagCooldown(tactics->looseGoldCooldowns, 16,
                              tactics->looseGoldCooldownNext,
                              cand.obj->f0_tagId, tick, true);
            continue;
        }

        // Method 1: Safe Keeper Hand transfer for gold piles already on own floor/tiles.
        if (cand.onOwnTile && cp->cplayer->thingsInHand_count == 0
            && cand.obj->sub_49C160((int16_t) myTag)) {
            bool moved = safeMoveGoldObjectToTile(cp, cand.obj, destX, destY);
            recordTagCooldown(tactics->looseGoldCooldowns, 16,
                              tactics->looseGoldCooldownNext,
                              cand.obj->f0_tagId, tick, moved);
            if (moved) {
                ++movesDone;
                --tendancySpeedLeft;
                recordFocusAction(*tactics, PlayerTactics::FocusKind::Economy, tick);
                aiLog("[smart_ai] loose-gold-pickup: player=%d tick=%u obj=%u(gold=%d) "
                      "at (%u,%u) -> (%u,%u %s) method=hand",
                      (int) myTag, tick, (unsigned) cand.obj->f0_tagId, cand.goldHeld,
                      (unsigned) cand.tx, (unsigned) cand.ty,
                      (unsigned) destX, (unsigned) destY, destName);
                continue;
            }
        }

        // Method 2: Dispatch an idle Imp to haul adjacent/unclaimed loose gold cleanly.
        bool impNear = false;
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (isWorker(c) && c->f3C_health > 0 && !isUnconsciousBody(c)
                && isNearTile(c, cand.tx, cand.ty, 2)) {
                impNear = true;
                break;
            }
        }
        if (impNear) continue;

        if (!impsCollected) {
            impsCollected = true;
            collectFreeIdleImps(cp, hotPoints, hotCount, freeImps);
        }
        if (freeImps.empty()) continue;

        dk2::CCreature *bestImp = pickNearestIdleImp(
            cp, *tactics, freeImps, tactics->looseGoldImpCooldowns, 8,
            cand.tx, cand.ty, tick);
        uint16_t dropX = 0;
        uint16_t dropY = 0;
        if (bestImp && !tactics->situation.heartInDanger
            && findValidDropTileAroundPoint(cp->world, myTag, bestImp,
                                            cand.tx, cand.ty, 2, dropX, dropY)) {
            // v29.0 A15-14 (P1 #11): Never drop loose-gold Imps into active siege/enemies (r<=6) or digDangerZone!
            int lgVisW = 0, lgVisH = 0;
            const std::vector<uint8_t> &lgVis = getFairVisibilityGrid(cp, *tactics, 3, 5, lgVisW, lgVisH);
            if (isTileInDigDangerZone(*tactics, (int) dropX, (int) dropY, tick, 4)
                || countFairEnemyCombatNearTile(cp, lgVis, lgVisW, lgVisH, (int) dropX, (int) dropY, 6) > 0) {
                continue;
            }
            // v20.0: Verify direct open path from Imp drop tile to loose gold (never drop Imps across a solid wall/lava!).
            bool openToGold = !hasLiquidOrImpenetrableBarrier(cp->world, (int) dropX, (int) dropY, (int) cand.tx, (int) cand.ty);
            if (openToGold) {
                int steps = std::max(std::abs((int) cand.tx - (int) dropX), std::abs((int) cand.ty - (int) dropY));
                for (int s = 1; s < steps; ++s) {
                    int mx = (int) dropX + (((int) cand.tx - (int) dropX) * s) / steps;
                    int my = (int) dropY + (((int) cand.ty - (int) dropY) * s) / steps;
                    if (isSolidOrBlockedTile(cp->world, mx, my)) {
                        openToGold = false;
                        break;
                    }
                }
            }
            if (!openToGold) {
                recordTagCooldown(tactics->looseGoldCooldowns, 16,
                                  tactics->looseGoldCooldownNext,
                                  cand.obj->f0_tagId, tick, false);
                continue;
            }
            bool moved = safeMoveCreatureToTile(cp, bestImp, dropX, dropY, "loose-gold-imp");
            recordTagCooldown(tactics->looseGoldCooldowns, 16,
                              tactics->looseGoldCooldownNext,
                              cand.obj->f0_tagId, tick, moved);
            recordImpOnRecentArray(tactics->looseGoldImpCooldowns, 8, bestImp->f0_tagId, tick, moved);
            if (moved) {
                ++movesDone;
                --tendancySpeedLeft;
                recordFocusAction(*tactics, PlayerTactics::FocusKind::Economy, tick);
                aiLog("[smart_ai] loose-gold-pickup: player=%d tick=%u obj=%u(gold=%d) "
                      "at (%u,%u) -> (%u,%u %s) method=imp imp=%d drop=%u,%u",
                      (int) myTag, tick, (unsigned) cand.obj->f0_tagId, cand.goldHeld,
                      (unsigned) cand.tx, (unsigned) cand.ty,
                      (unsigned) destX, (unsigned) destY, destName,
                      bestImp->f0_tagId, (unsigned) dropX, (unsigned) dropY);
            }
        }
    }

    return tendancySpeedLeft;
}


// ============================================================================
// v17.0b Pro PvP Combat Unit Micro (100% Strict-Fog, Open-Reachable & Fair Hand Rules)
// Audited across 5 real matches:
//   - Zero wall-drop loops (strict open-path reachability check to target enemy!)
//   - Zero Library/Workshop/Firefly disruption
//   - Fast independent defensive cadence (6 ticks) for pull-out (<=38% elite / <=28% std) & ranged kiting
//   - Disciplined offensive sniper-drop (real melee tanks only) & frontline proxy-drop (420t CD, savedDist>=10)
// ============================================================================
char patch::smart_ai::tickProCombatUnitMicro(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    // v19.0 Unified Tactical Synergy: dynamic wave cadence synced to TempoBlitz & Control-Spell punish window!
    const PlayerTactics::SynergyProfile &syn = tactics->synergy;
    bool controlPunishWindow = (tactics->lastControlSpellTick != 0u && tick >= tactics->lastControlSpellTick
                                && (tick - tactics->lastControlSpellTick) <= 90u);
    uint32_t offCd = (syn.tempoBlitzWeight >= 65 || controlPunishWindow) ? 10u
                     : ((tactics->archetype == PlayerTactics::KeeperArchetype::TempoAggressor || syn.tempoBlitzWeight >= 45) ? 14u : 20u);
    // v29.0 A4-1 (#50): 10t defensive micro cadence outside Heart danger (cuts 4P Swiss Cheese load in half!),
    // keeping crisp 6t instant reaction during Heart siege!
    uint32_t defCd = tactics->situation.heartInDanger ? 6u : 10u;
    bool defReady = (tactics->lastDefensiveMicroTick == 0u || tick < tactics->lastDefensiveMicroTick
                     || (tick - tactics->lastDefensiveMicroTick) >= defCd);
    bool offReady = (tactics->lastCombatMicroTick == 0u || tick < tactics->lastCombatMicroTick
                     || (tick - tactics->lastCombatMicroTick) >= offCd);
    if (!defReady && !offReady) return tendancySpeedLeft;

    bool ctaActive = ((cp->flags & MCPF_CallToArmsInUse) != 0) || tactics->fairCtaActive;
    const bool inCombat = hasRealCombat(cp) || isSiegeCombatAlarmActive(cp);
    if (!inCombat && !ctaActive) return tendancySpeedLeft;

    // v27.0 Dual-Brain Blackboard O(1) fast-path: skip full enemy walks when visGrid sees 0 enemies!
    const PlayerTactics::BeliefBlackboard &bbMic = refreshBeliefBlackboard(cp, *tactics);
    if (bbMic.visibleEnemySnapCount == 0 && !tactics->situation.heartInDanger) {
        return tendancySpeedLeft;
    }

    uint16_t myTag = cp->cplayer->f0_tagId;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    if (mapW < 6 || mapH < 6) return tendancySpeedLeft;

    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    int heartX = heart ? (int) heart->x : (mapW / 2);
    int heartY = heart ? (int) heart->y : (mapH / 2);

    // 1. Gather strictly fair-visible living combat enemies via visGrid
    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    if (visGrid.empty()) return tendancySpeedLeft;

    struct EnemyInfo {
        dk2::CCreature *c = nullptr;
        int x = 0, y = 0;
        int level = 1;
        int hpPct = 100;
        DropRole role = DropRole::Melee;
        bool nearOwnLand = false;
        bool onOwnTile = false;
        bool isKeeperEnemy = false;
    };
    EnemyInfo enemies[32];
    int enemyCount = 0;

    int plGuardM1 = 0;
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardM1 < 32; ++plGuardM1) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        uint16_t nextPTag = other->nextIdx;
        if (nextPTag == pTag) break;
        pTag = nextPTag;
        if (other == cp->cplayer || other->status != 0) continue;
        if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
        bool keeperOwner = (other->f0_tagId != dk2::g_goodPlayerId && other->f0_tagId != dk2::g_neutralPlayerId);
        uint16_t cTag = other->ownedCreature_first;
        for (int guard = 0; guard < 256 && cTag > 0 && enemyCount < 32; ++guard) {
            dk2::CCreature *ec = (dk2::CCreature *) getSceneObjectSafe(cTag);
            if (!ec) break;
            uint16_t nextTag = ec->fC_playerNodeY;
            if (ec->f3C_health > 0 && ec->creatureData && !isWorker(ec)
                && !isUnconsciousBody(ec)
                && !isEnemyHiddenOrCaptive(ec)
                && (ec->stateFlags & 0x00200001u) == 0) {
                int ex = (int) (ec->f16_pos.x >> 12);
                int ey = (int) (ec->f16_pos.y >> 12);
                if (isGridCellVisible(visGrid, visW, visH, ex, ey)) {
                    EnemyInfo &ei = enemies[enemyCount++];
                    ei.c = ec;
                    ei.x = ex;
                    ei.y = ey;
                    ei.level = std::clamp((int) ec->level, 1, 10);
                    ei.hpPct = creatureHealthPercent(ec);
                    ei.role = creatureDropRole(ec);
                    ei.nearOwnLand = isNearOwnTerritory(cp->world, myTag, ex, ey, 3);
                    dk2::MyMapElement *eme = cp->world->v_getMapElem(ex, ey);
                    ei.onOwnTile = (eme && (eme->_playerIdFFF & 0x0FFFu) == myTag);
                    ei.isKeeperEnemy = keeperOwner;
                }
            }
            if (nextTag == cTag) break;
            cTag = nextTag;
        }
    }

    if (enemyCount == 0 && !ctaActive) return tendancySpeedLeft;

    // Fast open-corridor line check: ensures drop tile & enemy are NOT separated by a solid wall!
    auto hasDirectOpenPath = [&](int x0, int y0, int x1, int y1) -> bool {
        if (hasLiquidOrImpenetrableBarrier(cp->world, x0, y0, x1, y1)) return false;
        int steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
        if (steps <= 1) return true;
        for (int s = 1; s < steps; ++s) {
            int tx = x0 + ((x1 - x0) * s) / steps;
            int ty = y0 + ((y1 - y0) * s) / steps;
            if (isSolidOrBlockedTile(cp->world, tx, ty)) return false;
        }
        return true;
    };

    // Determine primary REACHABLE fight focal point
    int fightX = heartX;
    int fightY = heartY;
    bool haveReachableFight = false;
    if (enemyCount > 0) {
        int bestIdx = -1;
        int bestScore = INT32_MAX;
        for (int i = 0; i < enemyCount; ++i) {
            // Skip walled-off Heroes/neutrals that aren't reachable from our dungeon!
            if (!enemies[i].isKeeperEnemy
                && !isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) enemies[i].x, (uint16_t) enemies[i].y)) {
                continue;
            }
            int dH = std::max(std::abs(enemies[i].x - heartX), std::abs(enemies[i].y - heartY));
            int sc = dH - (enemies[i].nearOwnLand ? 25 : 0) - (enemies[i].isKeeperEnemy ? 10 : 0);
            if (sc < bestScore) {
                bestScore = sc;
                bestIdx = i;
            }
        }
        if (bestIdx >= 0) {
            haveReachableFight = true;
            int sumX = 0, sumY = 0, clusterCnt = 0;
            for (int i = 0; i < enemyCount; ++i) {
                if (std::max(std::abs(enemies[i].x - enemies[bestIdx].x),
                             std::abs(enemies[i].y - enemies[bestIdx].y)) <= 6) {
                    sumX += enemies[i].x;
                    sumY += enemies[i].y;
                    ++clusterCnt;
                }
            }
            fightX = (clusterCnt > 0) ? (sumX / clusterCnt) : enemies[bestIdx].x;
            fightY = (clusterCnt > 0) ? (sumY / clusterCnt) : enemies[bestIdx].y;
            tactics->lastFightAnchorX = (int16_t) fightX;
            tactics->lastFightAnchorY = (int16_t) fightY;
            tactics->lastFightAnchorTick = tick;
        }
    }
    if (!haveReachableFight && ctaActive) {
        int cx = (int) (cp->callToArmsPos.x >> 12);
        int cy = (int) (cp->callToArmsPos.y >> 12);
        if (cx > 1 && cy > 1 && cx < mapW - 1 && cy < mapH - 1
            && isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) cx, (uint16_t) cy)) {
            fightX = cx;
            fightY = cy;
            haveReachableFight = true;
        }
    }
    if (!haveReachableFight && enemyCount == 0) return tendancySpeedLeft;

    auto isValidOwnDropTile = [&](dk2::CCreature *c, int tx, int ty) -> bool {
        if (tx < 1 || ty < 1 || tx >= mapW - 1 || ty >= mapH - 1) return false;
        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) return false;
        dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
        if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag) return false;
        if (me->sub_454110()) return false;
        if (!dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) c, tx, ty)) return false;
        if (cp->world->cmap.pNavigationSystem
            && (cp->world->cmap.pNavigationSystem->map.mapBuf[
                    ty * cp->world->cmap.pNavigationSystem->map.width + tx] & 8) != 0) {
            return false;
        }
        return true;
    };

    auto isCreaturePickableFairly = [&](dk2::CCreature *c) -> bool {
        // v27.0 Anti-Bait / Fair Native Pickup Fix:
        // In DK2, ANY Keeper (human or AI) can pick up their own creature on ANY tile on the map
        // (own floor, neutral floor, water, bridge, or enemy corridor) EXCEPT inside an enemy room
        // or enemy CombatPit — which c->_belongsTo(myTag) already enforces natively (CCreature.cpp:226-249)!
        // Previously checking `_playerIdFFF == myTag` here blinded ALL 6-tick combat micro (pull-out,
        // anti-Horny, backline kite) the instant a creature crossed a river onto enemy/neutral ground!
        // Drops remain 100% strictly own-tile via isValidOwnDropTile() + checkPlayerAllowToDrop().
        if (!c || !isLivingCombatCreature(c) || !c->_belongsTo(myTag)) return false;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) return false;
        if ((c->stateFlags & 0x00200001u) != 0) return false;
        if (isUnconsciousBody(c) || c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xC5
            || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52) return false;
        if (isCreatureInCombatPit(c)) return false;
        int cx = (int) (c->f16_pos.x >> 12);
        int cy = (int) (c->f16_pos.y >> 12);
        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) return false;
        dk2::MyMapElement *me = cp->world->v_getMapElem(cx, cy);
        return me != nullptr;
    };

    auto isBusyInEcoRoom = [&](const dk2::CCreature *c) -> bool {
        if (!c) return false;
        // v24.5: Never sniper-drop / proxy-drop a creature freshly moved by role-micro or dismissed into Entrance!
        if (wasTagOnCooldown(tactics->roleMicroCooldowns, c->f0_tagId, tick, 120u)) return true;
        // v26.0 Wave 4D (#33) + v30.0 E3-3 (BUG-S3-02): Call unified researcher & Workshop crafter guards directly
        // (both handle off-room corridor protection AND return false during heartInDanger / CTA!).
        if (isProtectedResearcher(cp, c) || isProtectedWorkshopCrafter(cp, c)) return true;
        return false;
    };

    // v30.0 Wave E18-1/E18-5: Build O(1)-sampled cached fightWalkField; build heartWalkField lazily ONLY when
    // Heart is threatened or we need Heart safety (0 wasted Heart BFS on distant 4P skirmishes!).
    const PlayerTactics::CachedWalkField *fightWf = ensureFightWalkField(
        cp, *tactics, visGrid, visW, visH, fightX, fightY);
    const PlayerTactics::CachedWalkField *heartWf =
        (tactics->situation.heartInDanger
         || std::max(std::abs(fightX - heartX), std::abs(fightY - heartY)) <= 18)
        ? ensureHeartWalkField(cp, *tactics, visGrid, visW, visH)
        : (tactics->heartWalkField.valid ? &tactics->heartWalkField : nullptr);

    auto countEnemiesWithin = [&](int tx, int ty, int chebR, bool meleeOnly = false, bool openOnly = false,
                                  const PlayerTactics::CachedWalkField *wf = nullptr) -> int {
        int cnt = 0;
        uint8_t txW = (wf && wf->valid) ? wf->sample(tx, ty) : PlayerTactics::CachedWalkField::kInf;
        bool useWf = (wf && wf->valid && txW < PlayerTactics::CachedWalkField::kInf);
        for (int i = 0; i < enemyCount; ++i) {
            if (meleeOnly && enemies[i].role != DropRole::Melee) continue;
            if (std::max(std::abs(enemies[i].x - tx), std::abs(enemies[i].y - ty)) <= chebR) {
                if (useWf) {
                    uint8_t enW = wf->sample(enemies[i].x, enemies[i].y);
                    if (enW == PlayerTactics::CachedWalkField::kInf) continue;
                }
                if (openOnly && !hasDirectOpenPath(tx, ty, enemies[i].x, enemies[i].y)) continue;
                ++cnt;
            }
        }
        return cnt;
    };

    auto minDistToEnemy = [&](int tx, int ty, bool openOnly = false) -> int {
        int best = 999;
        for (int i = 0; i < enemyCount; ++i) {
            int d = std::max(std::abs(enemies[i].x - tx), std::abs(enemies[i].y - ty));
            if (d < best) {
                if (openOnly && d <= 6 && !hasDirectOpenPath(tx, ty, enemies[i].x, enemies[i].y)) continue;
                best = d;
            }
        }
        return best;
    };

    auto isTrueBacklinerType = [](int tid, int level) -> bool {
        // v28.0 Phase A (A4) + F11 (#59) + v29.0 Stage 2 (#35): Dark Mistress(4)/Dominique(38)/Maiden(45)
        // fight in melee until Lv 4; Monk(19) is a backline healer/anti-undead caster!
        if (tid == 4 /*Mistress*/ || tid == 38 /*Dominique*/ || tid == 45 /*Maiden*/) return level >= 4;
        return tid == 5 /*Warlock*/ || tid == 6 /*DarkElf*/ || tid == 8 /*Vampire*/
               || tid == 19 /*Monk*/ || tid == 23 /*DarkAngel*/
               || tid == 34 /*Almeric*/ || tid == 36 /*Zenobia*/
               || tid == 42 /*Kessler*/ || tid == 44 /*Zachariah*/
               || tid == 16 /*Wizard*/ || tid == 17 /*Elf*/ || tid == 20 /*Fairy*/;
    };

    struct AllyInfo {
        dk2::CCreature *c = nullptr;
        int x = 0, y = 0;
        int level = 1;
        int hpPct = 100;
        DropRole role = DropRole::Melee;
        bool pickable = false;
        bool inRecovery = false;
        bool busyEco = false;
        bool isElite = false;
        bool isScout = false;
        bool isBackliner = false;
    };
    std::vector<AllyInfo> allies;
    allies.reserve(32);

    forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
        if (!isLivingCombatCreature(c)) return true;
        AllyInfo ai;
        ai.c = c;
        ai.x = (int) (c->f16_pos.x >> 12);
        ai.y = (int) (c->f16_pos.y >> 12);
        ai.level = std::clamp((int) c->level, 1, 10);
        ai.hpPct = creatureHealthPercent(c);
        int tid = c->typeId;
        ai.isBackliner = isTrueBacklinerType(tid, ai.level);
        // Unify role so Lv1 Warlocks/DarkElves are ALWAYS treated as RangedOrMagic before first cast!
        ai.role = ai.isBackliner ? DropRole::RangedOrMagic : creatureDropRole(c);
        ai.pickable = isCreaturePickableFairly(c);
        ai.inRecovery = creatureAlreadyInRecoveryRoom(c);
        ai.busyEco = isBusyInEcoRoom(c);
        ai.isScout = (tid == 12 /*Firefly*/);
        ai.isElite = (ai.level >= 4 || tid == 4 /*Mistress*/ || tid == 5 /*Warlock*/
                      || tid == 8 /*Vampire*/ || tid == 22 /*BlackKnight*/ || tid == 23 /*DarkAngel*/
                      || (tid >= 34 && tid <= 45)  // v24.2 + v26.0: all DK2 1.7 Elites + Maiden of the Nest (45)!
                      || isHeroBossCreature(c) || isHeroEliteTank(c)
                      || isHeroWizard(c) || isHeroMonk(c)
                      || tid == 17 /*Elf*/ || tid == 20 /*Fairy*/);
        allies.push_back(ai);
        return true;
    });

    if (allies.empty()) return tendancySpeedLeft;

    auto countFriendlyTanksNear = [&](int tx, int ty, int chebR, dk2::CCreature *exclude) -> int {
        int cnt = 0;
        for (const AllyInfo &a : allies) {
            if (a.c == exclude || a.role != DropRole::Melee || a.isScout || a.hpPct < 30) continue;
            if (std::max(std::abs(a.x - tx), std::abs(a.y - ty)) <= chebR) ++cnt;
        }
        return cnt;
    };

    // v19.0 Trap-Killbox Micro Synergy: lightweight check for nearby friendly traps/doors (only when killbox weight >= 40).
    struct FortCoord { int16_t x; int16_t y; };
    FortCoord ownForts[32];
    int ownFortCount = 0;
    if (syn.trapKillboxWeight >= 40) {
        uint16_t tTag = (uint16_t) cp->cplayer->ownedTrap_first;
        for (int g = 0; g < 64 && tTag > 0 && tTag < 4096 && ownFortCount < 32; ++g) {
            dk2::CTrap *tr = (dk2::CTrap *) getSceneObjectSafe(tTag);
            if (!tr) break;
            if (tr->f3C_health > 0) {
                ownForts[ownFortCount++] = {(int16_t) (tr->f16_pos.x >> 12), (int16_t) (tr->f16_pos.y >> 12)};
            }
            if (tr->fC_playerNodeY == tTag) break;
            tTag = tr->fC_playerNodeY;
        }
        uint16_t dTag = (uint16_t) cp->cplayer->ownedDoor_first;
        for (int g = 0; g < 64 && dTag > 0 && dTag < 4096 && ownFortCount < 32; ++g) {
            dk2::CDoor *dr = (dk2::CDoor *) getSceneObjectSafe(dTag);
            if (!dr) break;
            if (dr->f3C_health > 0) {
                ownForts[ownFortCount++] = {(int16_t) (dr->f16_pos.x >> 12), (int16_t) (dr->f16_pos.y >> 12)};
            }
            if (dr->fC_playerNodeY == dTag) break;
            dTag = dr->fC_playerNodeY;
        }
    }
    auto countOwnFortsBehindLine = [&](int tx, int ty, int chebR) -> int {
        if (ownFortCount <= 0) return 0;
        int dTileHeart = std::max(std::abs(tx - heartX), std::abs(ty - heartY));
        int cnt = 0;
        for (int i = 0; i < ownFortCount; ++i) {
            if (std::max(std::abs((int) ownForts[i].x - tx), std::abs((int) ownForts[i].y - ty)) <= chebR) {
                int dFortHeart = std::max(std::abs((int) ownForts[i].x - heartX), std::abs((int) ownForts[i].y - heartY));
                // Tile is AT or BEHIND our trap/door toward Heart (enemies must cross traps to reach it)
                if (dTileHeart <= dFortHeart + 1) ++cnt;
            }
        }
        return cnt;
    };

    // ------------------------------------------------------------------------
    // DEFENSIVE MICRO (6-tick pro reaction! Never blocked by offensive drops!)
    // MANEUVER 1: ANTI-SKELETON / ANTI-PRISONER / ANTI-HORNY VIP PULL-OUT
    // ------------------------------------------------------------------------
    if (defReady && enemyCount > 0) {
        const AllyInfo *worstAlly = nullptr;
        bool worstIsReaperEvac = false;
        bool worstIsBaitEvac = false;
        int worstScore = INT32_MIN;
        for (const AllyInfo &a : allies) {
            if (!a.pickable || a.isScout) continue;
            // v26.0 Wave 4F (#44) + Wave 4G (#50): Detect visible enemy Horned Reaper (typeId == 27 / hornedReaperTypeId)
            // within <= 4 tiles of true high-value VIPs (Lv5+ or genuine elite types — NOT Lv1-4 Goblins/Trolls!)
            // BEFORE upper filters, with 100u CD and separate action=reaper-evac telemetry!
            uint8_t atid = a.c->typeId;
            bool isTrueReaperVip = (a.level >= 5
                                    || atid == 23 /*DarkAngel*/ || atid == 22 /*BlackKnight*/
                                    || atid == 8 /*Vampire*/ || atid == 4 /*Mistress*/
                                    || isBileDemonCreature(a.c)
                                    || (atid >= 34 && atid <= 45)
                                    || isHeroBossCreature(a.c) || isHeroWizard(a.c) || isHeroMonk(a.c));
            bool reaperDanger = isTrueReaperVip
                                && isVisibleEnemyReaperNear(cp, visGrid, visW, visH, a.x, a.y, 4);
            bool baitedIntoAmbush = false;
            if (!reaperDanger) {
                if (a.inRecovery) continue;
                // v27.0 Live-Spectator Fix: Dying defenders (<=22% HP, or <=28% for Lv4+/Elite/Backliner)
                // on our own territory MUST ALWAYS be rescued into Lair/Hatchery — even near the Heart or when
                // only 1-2 defenders remain! Letting a 10% HP fighter die on the next hit feeds free enemy kills!
                bool criticalNearDeath = (a.hpPct <= 22 || ((a.level >= 4 || a.isElite || a.isBackliner) && a.hpPct <= 28));
                // When Heart itself is under direct assault, keep healthy/mid-HP defenders (>22%) on duty,
                // while still rescuing critically dying fighters so they heal instead of dying!
                int dHeart = std::max(std::abs(a.x - heartX), std::abs(a.y - heartY));
                if (tactics->situation.heartInDanger && dHeart <= 7 && !criticalNearDeath) continue;
                dk2::MyMapElement *ame = cp->world->v_getMapElem(a.x, a.y);
                uint16_t allyTileOwner = ame ? (ame->_playerIdFFF & 0x0FFFu) : 0u;
                bool allyOnOwnTile = (allyTileOwner == myTag);
                bool allyOnEnemyTile = isHostileKeeperId(cp, allyTileOwner);
                int localAllies = 0;
                for (const AllyInfo &o : allies) {
                    // v29.0 Stage 2 (#35): Always include the evaluated unit itself in localAllies so a solo
                    // fighter at 19-25% HP gets localAllies == 1 instead of 0 (fixes anti-bait-pull miss!).
                    if (!o.inRecovery && !o.isScout && (o.c == a.c || o.hpPct > 25)
                        && std::max(std::abs(o.x - a.x), std::abs(o.y - a.y)) <= 5) {
                        ++localAllies;
                    }
                }
                int localEnemies = countEnemiesWithin(a.x, a.y, 6, false, false, fightWf);
                // v27.0 Anti-1-Unit-Bait & Anti-Hand-Drop Ambush Protection:
                // localAllies <= 2 already protects any 3+ fighter stack within r <= 5 from anti-bait-pull!
                bool soloChaseOnEnemyDropFloor = (allyOnEnemyTile && !ctaActive && !tactics->situation.heartInDanger
                                                  && localAllies == 1 && localEnemies >= 1);
                bool pairChaseOnEnemyDropFloor = (allyOnEnemyTile && !ctaActive && !tactics->situation.heartInDanger
                                                  && localAllies == 2 && (int) allies.size() >= 5 && localEnemies >= 2);
                // v29.0 A16-80 (Anti-Chase Leash): Never let a solo slow melee fighter (BileDemon/BlackKnight)
                // chase a lone Possessed kiter indefinitely across neutral/enemy ground with 0 contact!
                bool soloSlowChasingPossessed = (!allyOnOwnTile && !tactics->situation.heartInDanger
                                                 && localAllies == 1 && localEnemies == 1
                                                 && a.role == DropRole::Melee && a.c->isInBattleFlag == 0
                                                 && (a.c->typeId == 3u || a.c->typeId == 22u));
                if (soloSlowChasingPossessed) {
                    bool loneEnPoss = false;
                    for (int ei = 0; ei < enemyCount; ++ei) {
                        if (std::max(std::abs(enemies[ei].x - a.x), std::abs(enemies[ei].y - a.y)) <= 6
                            && enemies[ei].c && enemies[ei].c->f24_playerId > 0
                            && enemies[ei].c->f24_playerId < 4096
                            && dk2::sceneObjectsPresent[enemies[ei].c->f24_playerId]) {
                            dk2::CPlayer *ep = (dk2::CPlayer *) dk2::sceneObjects[enemies[ei].c->f24_playerId];
                            if (ep && ep->creaturePossessed == enemies[ei].c->f0_tagId) {
                                loneEnPoss = true;
                                break;
                            }
                        }
                    }
                    soloSlowChasingPossessed = loneEnPoss;
                }
                baitedIntoAmbush = soloChaseOnEnemyDropFloor || pairChaseOnEnemyDropFloor || soloSlowChasingPossessed
                                   || (!allyOnOwnTile && !tactics->situation.heartInDanger
                                       && (!ctaActive || a.hpPct <= 60)
                                       && localAllies <= 2
                                       && ((localAllies == 1 && (localEnemies >= 3 || (allyOnEnemyTile && localEnemies >= 2)))
                                           || (localAllies == 2 && (localEnemies >= 4 || (allyOnEnemyTile && localEnemies >= 3)))));
                // v29.0 A11-8: Unconditionally suppress baitedIntoAmbush on 150t (<=150u -> 151u) immunity window;
                // block non-critical pull-out: drop-stun (0..40t) > 22%, post-stun (41..150t) > 22% melee / > 28% backliner/VIP!
                bool hasDropImm = wasTagOnCooldown(tactics->sniperDropImmunity, a.c->f0_tagId, tick, 151u);
                if (hasDropImm) {
                    baitedIntoAmbush = false;
                    bool inDropStunImm = wasTagOnCooldown(tactics->sniperDropImmunity, a.c->f0_tagId, tick, 41u);
                    bool isFragileVip = a.isBackliner || isDarkAngelCreature(a.c) || isVampireCreature(a.c) || isHeroMonk(a.c);
                    int immFloor = (!inDropStunImm && isFragileVip) ? 28 : 22;
                    if (!reaperDanger && a.hpPct > immFloor) continue;
                }
                int minLocalAllies = (a.level >= 5 && (a.isElite || a.isBackliner)) ? 1 : (a.level >= 4 ? 2 : 3);
                if (allyOnOwnTile && localAllies <= minLocalAllies && !criticalNearDeath) continue;
                int cutoff = a.isElite ? 30 : (a.level >= 2 ? 24 : 18);
                if (baitedIntoAmbush) {
                    // 1v2+ on enemy ground or 1v3+ on neutral/river -> pull immediately at full HP!
                    // 2v4+ or 2v3+ on enemy ground -> pull backliners at 100%, fighters at <= 85%/70%!
                    if (localAllies <= 1) {
                        cutoff = 100;
                    } else if (a.isBackliner) {
                        cutoff = 100;
                    } else {
                        cutoff = std::max(cutoff, (localEnemies >= 4) ? 85 : 70);
                    }
                }
                if (a.level >= 5 && (a.isElite || a.isBackliner)) {
                    cutoff = std::max(cutoff, 38);
                }
                // v19.0 Arcane Caster Preservation: pull back valuable backliners slightly earlier (<= 38%)
                if (syn.casterPreserveWeight >= 55 && a.isBackliner && (a.isElite || a.level >= 3)) {
                    cutoff = std::max(cutoff, 38);
                }
                // v19.5 BloodWarlord Veteran Preservation: protect Lv4+ veterans at <= 36% HP to snowball elites!
                if (syn.veteranSnowballWeight >= 55 && a.level >= 4) {
                    cutoff = std::max(cutoff, 36);
                }
                // Universal Vampire Preservation (<= 40% HP so Vampires never lose a level on resurrection)!
                if (a.c->typeId == 8 /*Vampire*/) {
                    cutoff = std::max(cutoff, 40);
                }
                // v29.0 A14-15 + A15+-2 + A16-39: Split-Push raid squad fast evac ONLY while actually in raid zone
                // (cheb(splitTarget) <= 12) AND far from our Heart (dHeart > 18), capped at 55%/40% (kills 85x 100% HP pull-out!).
                if (tactics->splitRaidUntilTick > tick) {
                    for (int sri = 0; sri < 3; ++sri) {
                        if (tactics->splitRaidTags[sri] != 0u && tactics->splitRaidTags[sri] == a.c->f0_tagId) {
                            int dSplitTgt = std::max(std::abs(a.x - (int) tactics->splitTargetX),
                                                     std::abs(a.y - (int) tactics->splitTargetY));
                            if (dSplitTgt <= 12 && dHeart > 18) {
                                cutoff = std::max(cutoff, (localEnemies >= 4) ? 55 : 40);
                            } else {
                                tactics->splitRaidTags[sri] = 0u;  // Returned home / rejoined main fight!
                            }
                            break;
                        }
                    }
                }
                if (syn.assassinWeight >= 55 && (a.c->typeId == 4 /*Mistress*/ || a.level >= 4)) {
                    cutoff = std::max(cutoff, 35);
                }
                // v22.3/v22.4/v22.6 Slow Bile Demon, Dark Angel & Converted Hero Virtuoso Hand-Saves!
                if (isBileDemonCreature(a.c)) {
                    cutoff = std::max(cutoff, (a.level >= 4) ? 38 : 32);
                }
                if (isDarkAngelCreature(a.c)) {
                    cutoff = std::max(cutoff, (tactics->archetype == PlayerTactics::KeeperArchetype::DarkTemplar) ? 42 : 38);
                }
                if (isHeroMonk(a.c)) {
                    cutoff = std::max(cutoff, 42);  // Army healer + anti-Undead specialist!
                } else if (isHeroBossCreature(a.c) || isHeroWizard(a.c) || a.c->typeId == 20 /*Fairy*/) {
                    cutoff = std::max(cutoff, 40);
                } else if (a.c->typeId == 15 /*Giant*/) {
                    cutoff = std::max(cutoff, 36);  // Slow Giant tank — never let him die waddling home!
                } else if (a.c->typeId == 13 /*Knight*/ || a.c->typeId == 17 /*Elf*/) {
                    cutoff = std::max(cutoff, 34);
                }
                // v29.0 A16-40 (Heal-Before-PullOut): When Heal (5k) is ready & mana >= 25k (and no Reaper/Ambush),
                // let Heal restore 33-42% HP fighters to 100% WITHOUT breaking the frontline & eating 40t drop-stun!
                if (!reaperDanger && !baitedIntoAmbush && cutoff > 32
                    && cp->cplayer->mana >= 25000
                    && cp->cplayer->fun_4BAFA0(kSpellHeal) == 3
                    && cp->cplayer->sub_4BE390(kSpellHeal) == 0) {
                    cutoff = 32;
                }
                if (a.hpPct > cutoff) continue;
                // v29.0 A15-2 + A15+-6: Do NOT pull out a fighter while Heal projectile is flying (26u window matches A12-4!)
                if (!reaperDanger && a.hpPct > 12
                    && wasTagOnCooldown(tactics->combatHealCooldowns, 16, a.c->f0_tagId, tick, 26u)) {
                    continue;
                }
                if (wasRecentlyEvacuated(*tactics, a.c->f0_tagId, tick)) continue;
                // v26.0 Wave 4E (#36) + v29.0 A6-8 + A15-4: Never ping-pong a creature already resting in a healing
                // Lair/Hatchery (or Temple ONLY when >= 55% HP — Temple does NOT restore HP!) when no enemy is in melee!
                if (!baitedIntoAmbush
                    && a.c->isInBattleFlag == 0
                    && countEnemiesWithin(a.x, a.y, 2, false, true) == 0) {
                    dk2::MyMapElement *ame = cp->world->v_getMapElem(a.x, a.y);
                    dk2::CRoom *arm = ame ? ame->getRoom() : nullptr;
                    if (arm && !arm->destroyed && arm->playerId == myTag
                        && (arm->typeId == kRoomLair || arm->typeId == kRoomHatchery
                            || (arm->typeId == kRoomTemple && a.hpPct >= 55))) {
                        continue;
                    }
                }
                // v29.0 A4-1 + A6-8 + v30.0 Wave E14-8 (Heart-Siege Pull-Out Cascade Calibration):
                // NEVER touch level0Rescue for HP <= 22%! At a falling/besieged Heart (heartHp <= 50% && dHeart <= 8),
                // hold non-VIP (level < 6 && !isElite) pull-outs in 23..35% HP so we don't shatter the tank wall!
                int heartHpPullE14 = (dHeart <= 8) ? getDungeonHeartHpPercent(cp) : 100;
                bool heartSiegeNonVipHold = (dHeart <= 8 && heartHpPullE14 <= 50
                                             && !a.isElite && a.level < 6
                                             && a.hpPct >= 23 && a.hpPct <= 35);
                int unitPwr1v1 = rawPower1v1(a.c->typeId, a.level);
                bool valuableForFastSave = (a.level >= 3 || a.isElite || effectiveUnitValue(a.c->typeId, a.level) >= 900);
                bool level0Rescue = valuableForFastSave
                                    && ((a.hpPct <= 22)
                                        || (!heartSiegeNonVipHold && a.hpPct <= 25)
                                        || (!heartSiegeNonVipHold && a.isBackliner && unitPwr1v1 <= 500 && a.hpPct <= 28
                                            && countEnemiesWithin(a.x, a.y, 1, false, true) > 0));
                if (!level0Rescue && !baitedIntoAmbush) {
                    if (heartSiegeNonVipHold) {
                        if (tactics->lastE14CascadeSplitLogTick == 0u || tick < tactics->lastE14CascadeSplitLogTick
                            || (tick - tactics->lastE14CascadeSplitLogTick) >= 180u) {
                            tactics->lastE14CascadeSplitLogTick = tick;
                            aiLog("[smart_ai] e14-cascade-split: player=%d tick=%u held heart-siege non-VIP tag=%d lv=%d hp=%d%% heartHp=%d%% dHeart=%d [e14-cascade-split]",
                                  (int) myTag, tick, (int) a.c->f0_tagId, a.level, a.hpPct, heartHpPullE14, dHeart);
                        }
                        continue;
                    }
                    bool heavyClashOrHome = (tactics->situation.fightingCount >= 6 || dHeart <= 12);
                    if (heavyClashOrHome && tactics->lastPullOutTick != 0u && tick >= tactics->lastPullOutTick
                        && (tick - tactics->lastPullOutTick) < 30u) {
                        if (a.hpPct >= 23 && a.hpPct <= 35
                            && (tactics->lastE14CascadeSplitLogTick == 0u || tick < tactics->lastE14CascadeSplitLogTick
                                || (tick - tactics->lastE14CascadeSplitLogTick) >= 180u)) {
                            tactics->lastE14CascadeSplitLogTick = tick;
                            aiLog("[smart_ai] e14-cascade-split: player=%d tick=%u throttled cascade tag=%d lv=%d hp=%d%% dHeart=%d [e14-cascade-split]",
                                  (int) myTag, tick, (int) a.c->f0_tagId, a.level, a.hpPct, dHeart);
                        }
                        continue;
                    }
                    if (!a.isBackliner && a.hpPct > 25 && localAllies <= 3 && heavyClashOrHome) {
                        if (tactics->lastE14CascadeSplitLogTick == 0u || tick < tactics->lastE14CascadeSplitLogTick
                            || (tick - tactics->lastE14CascadeSplitLogTick) >= 180u) {
                            tactics->lastE14CascadeSplitLogTick = tick;
                            aiLog("[smart_ai] e14-cascade-split: player=%d tick=%u held tank-wall tag=%d lv=%d hp=%d%% allies=%d [e14-cascade-split]",
                                  (int) myTag, tick, (int) a.c->f0_tagId, a.level, a.hpPct, localAllies);
                        }
                        continue;  // Keep frontline tank wall intact instead of cascading 11 pull-outs in 100t!
                    }
                }
                uint32_t pullMicroCd = baitedIntoAmbush
                                       ? (a.hpPct >= 75 ? 120u : 60u)
                                       : ((findWoundedRecovery(*tactics, a.c->f0_tagId, tick) != nullptr)
                                          ? 120u
                                          : ((a.level >= 4 || a.isElite) ? 50u : 240u));
                bool alreadyRecovering = (findWoundedRecovery(*tactics, a.c->f0_tagId, tick) != nullptr);
                uint32_t effPullCd = alreadyRecovering ? 180u : (level0Rescue ? 30u : pullMicroCd);
                if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, effPullCd)) continue;
                // On foreign/enemy ground or while actively in battle, check distance without straight-line wall
                // clipping so corner-wall kiting cannot hide attackers!
                bool useCornerSafeDist = (baitedIntoAmbush || !allyOnOwnTile || a.c->isInBattleFlag != 0);
                if (minDistToEnemy(a.x, a.y, !useCornerSafeDist) > (useCornerSafeDist ? 6 : 5)) continue;
                if (!criticalNearDeath && isThreatNearHeart(cp, (uint16_t) a.x, (uint16_t) a.y)) continue;
            } else {
                if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 180u)) continue;
            }

            int pwrBonus = std::min(800, (int) creaturePowerTier(a.c->typeId, a.level) / 12);
            int sc = (reaperDanger ? 700 : 0) + (baitedIntoAmbush ? 360 : 0)
                     + pwrBonus + (a.isElite ? 350 : 120) + a.level * 50 + (45 - std::min(45, a.hpPct)) * 9;
            if (sc > worstScore) {
                worstScore = sc;
                worstAlly = &a;
                worstIsReaperEvac = reaperDanger;
                worstIsBaitEvac = baitedIntoAmbush;
            }
        }
        if (worstAlly) {
            uint16_t destX = 0, destY = 0;
            const char *destLabel = nullptr;
            // v29.0 A16-105 (Chicken Discipline): Wounded (<55% HP) fighters heal for free in Lair WITHOUT
            // devouring 2-4 chickens each and starving hungry teammates! Prefer Hatchery strictly when
            // actively hungry (engine-verified jobNow == 13 FindFood) OR when home Hatchery is rich (>=25 slabs,
            // 0 unhappy, hp >= 30%, low mana < 20k) and never for undead!
            bool isUndeadPull = isSkeletonCreature(worstAlly->c) || isVampireCreature(worstAlly->c);
            bool isHungryPull = (!isUndeadPull && worstAlly->c->cstate.fun_478050() == 13);
            int homeHatchPullSlabs = countHomeHatcherySlabs(cp, 18);
            bool preferHatch = isHungryPull
                               || (!isUndeadPull && homeHatchPullSlabs >= 25
                                   && worstAlly->hpPct >= 30 && cp->cplayer->mana < 20000
                                   && tactics->situation.unhappyCount == 0);
            // v26.0 Wave 4E (#36) + Wave 4F (#44) + v29.0 A6-8: Skip rm->f0_tagId == curRoomTag and chebDist <= 3
            // inside tryRoom so pull-out NEVER drops a creature into the exact same room/tile it's already in
            // (preserving Hatchery/Temple/Heart fallback when Lair itself is under siege!).
            dk2::MyMapElement *wmeCur = cp->world->v_getMapElem(worstAlly->x, worstAlly->y);
            dk2::CRoom *wrmCur = wmeCur ? wmeCur->getRoom() : nullptr;
            uint16_t curRoomTag = (wrmCur && !wrmCur->destroyed) ? wrmCur->f0_tagId : 0u;
            auto tryRoom = [&](uint8_t roomType, const char *label) -> bool {
                uint16_t bestRx = 0, bestRy = 0;
                int bestRScore = INT32_MIN;
                uint16_t rTagP = cp->cplayer->roomList;
                for (int rg = 0; rg < 128 && isValidRoomTag(rTagP); ++rg) {
                    dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rTagP];
                    uint16_t nextR = rm->playerRoomListNodeY;
                    if (!rm->destroyed && !rm->beingDeleted && rm->playerId == myTag && rm->typeId == roomType
                        && (curRoomTag == 0u || rm->f0_tagId != curRoomTag)) {
                        uint16_t rx = 0, ry = 0;
                        if (findValidRoomDropTile(cp->world, myTag, worstAlly->c, rm, rx, ry)) {
                            if (std::max(std::abs((int) rx - worstAlly->x), std::abs((int) ry - worstAlly->y)) <= 3) {
                                if (nextR == rTagP) break;
                                rTagP = nextR;
                                continue;
                            }
                            if (countEnemiesWithin((int) rx, (int) ry, 4, false, false) == 0
                                && !isVisibleEnemyReaperNear(cp, visGrid, visW, visH, (int) rx, (int) ry, 8)) {
                                bool safeR5 = (countEnemiesWithin((int) rx, (int) ry, 5, false, false) == 0);
                                int dH = std::abs((int) rx - heartX) + std::abs((int) ry - heartY);
                                // v29.0 A15-4 (P0 #2): Prefer rear rooms furthest from visible approaching enemies!
                                int dEn = std::min(24, minDistToEnemy((int) rx, (int) ry, false));
                                int sc = (safeR5 ? 500 : 0) + (rm->size >= 9 ? 120 : 0) + dEn * 15 - dH * 6;
                                if (sc > bestRScore) {
                                    bestRScore = sc;
                                    bestRx = rx;
                                    bestRy = ry;
                                }
                            }
                        }
                    }
                    if (nextR == rTagP) break;
                    rTagP = nextR;
                }
                if (bestRScore == INT32_MIN) return false;
                destX = bestRx;
                destY = bestRy;
                destLabel = label;
                return true;
            };
            // v27.0 + v29.0 A15-4 (P0 #2): Purposeful Need-Based Pull-Out Destination!
            //  - Wounded (< 55% HP, EVEN if angry!): ALWAYS healing Hatchery/Lair first, NEVER non-healing Temple!
            //  - Angry & healthy (>= 55% HP): Temple -> Lair -> Hatchery
            //  - Healthy (>= 80% HP, e.g. anti-bait/reaper-evac): Library/Workshop -> Lair -> Hatchery -> Temple
            bool foundDest = false;
            if (worstAlly->hpPct < 55) {
                foundDest = preferHatch
                    ? (tryRoom(kRoomHatchery, "Hatchery") || tryRoom(kRoomLair, "Lair"))
                    : (tryRoom(kRoomLair, "Lair") || tryRoom(kRoomHatchery, "Hatchery"));
            } else if (worstAlly->c->cstate.anger.state >= 1) {
                foundDest = tryRoom(kRoomTemple, "Temple") || tryRoom(kRoomLair, "Lair") || tryRoom(kRoomHatchery, "Hatchery");
            } else if (worstAlly->hpPct >= 80) {
                if ((isWarlockCreature(worstAlly->c) || isHeroWizard(worstAlly->c)) && playerHasPendingResearch(cp)) {
                    foundDest = tryRoom(kRoomLibrary, "Library");
                } else if (isWorkshopSpecialist(worstAlly->c) && cp->cplayer->manufactures.numberOfUsedItems > 0) {
                    foundDest = tryRoom(kRoomWorkshop, "Workshop");
                }
                if (!foundDest) {
                    foundDest = tryRoom(kRoomLair, "Lair") || tryRoom(kRoomHatchery, "Hatchery") || tryRoom(kRoomTemple, "Temple");
                }
            } else {
                foundDest = preferHatch
                    ? (tryRoom(kRoomHatchery, "Hatchery") || tryRoom(kRoomLair, "Lair") || tryRoom(kRoomTemple, "Temple"))
                    : (tryRoom(kRoomLair, "Lair") || tryRoom(kRoomHatchery, "Hatchery") || tryRoom(kRoomTemple, "Temple"));
            }
            if (!foundDest && (worstIsBaitEvac || worstIsReaperEvac || worstAlly->hpPct <= 28)) {
                // v29.0 A16-41: NEVER drop onto the illegal Dungeon Heart centre (kills 47x fair-hand-drops redirects)!
                if (findNearestSafeOwnDropTile(cp, worstAlly->c,
                                               (uint16_t) heartX, (uint16_t) heartY, 3, destX, destY)
                    && std::max(std::abs((int) destX - worstAlly->x), std::abs((int) destY - worstAlly->y)) > 3
                    && (!worstIsReaperEvac
                        || !isVisibleEnemyReaperNear(cp, visGrid, visW, visH, (int) destX, (int) destY, 8))) {
                    destLabel = "Heart";
                    foundDest = true;
                }
            }

            if (foundDest && safeMoveCreatureToTile(cp, worstAlly->c, destX, destY, "pro-micro-pullout")) {
                for (int sri = 0; sri < 3; ++sri) {
                    if (tactics->splitRaidTags[sri] == worstAlly->c->f0_tagId) {
                        tactics->splitRaidTags[sri] = 0u;
                    }
                }
                if (!worstIsReaperEvac && !worstIsBaitEvac) {
                    tactics->lastPullOutTick = tick;
                }
                tactics->lastDefensiveMicroTick = tick;
                ++tactics->combatMicroPullOuts;
                recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                  tactics->combatMicroCooldownNext, worstAlly->c->f0_tagId, tick, true);
                int grace = ((worstIsReaperEvac || worstIsBaitEvac) && worstAlly->hpPct >= 80)
                            ? 90
                            : std::max(210, woundedRecoveryGraceTicks());
                rememberWoundedRecovery(*tactics, worstAlly->c->f0_tagId, tick, grace);
                invalidateTickCaches(cp);
                const char *actName = worstIsReaperEvac ? "reaper-evac"
                                                        : (worstIsBaitEvac ? "anti-bait-pull" : "pull-out");
                aiLog("[smart_ai] combat-micro: player=%d tick=%u action=%s tag=%d type=%d lvl=%d hp=%d%% -> %s(%u,%u)",
                      (int) myTag, tick, actName,
                      (int) worstAlly->c->f0_tagId, (int) worstAlly->c->typeId,
                      worstAlly->level, worstAlly->hpPct, destLabel, (unsigned) destX, (unsigned) destY);
                return (char) (tendancySpeedLeft - 1);
            }
        }
        // v27.0 Pro Imp Anti-Suicide Micro (6-tick reaction!):
        // Rescue any endangered Imp (in battle OR HP <= 65% with visible enemy within r<=4) straight back to
        // Dungeon Heart & untag deadly dig tiles — stops Imps walking into combat/AoE and bleeding down to 3 Imps!
        if (!worstAlly && tendancySpeedLeft > 0) {
            dk2::CCreature *endangeredImp = nullptr;
            int worstImpScore = INT32_MIN;
            int eImpX = 0, eImpY = 0, eImpHp = 100;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
                if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || !ic->_belongsTo((int16_t) myTag)) return true;
                if (cp->cplayer->hasThingInHand(ic->f0_tagId)) return true;
                if ((ic->stateFlags & 0x00200001u) != 0 || isUnconsciousBody(ic)
                    || ic->cstate.currentStateId == 51 || ic->cstate.currentStateId == 52) return true;
                int ix = (int) (ic->f16_pos.x >> 12);
                int iy = (int) (ic->f16_pos.y >> 12);
                if (std::max(std::abs(ix - heartX), std::abs(iy - heartY)) <= 5) return true;
                int ihp = creatureHealthPercent(ic);
                // Pass #15 + v29.0 Stage 0 (#23): Differentiated CD — 30t for wounded Imps, 150t for healthy Imps;
                // NEVER pull back our intentional imp-caster-decoy within 120t!
                if (ic->f0_tagId == tactics->lastImpDecoyTag && tick < tactics->lastImpDecoyProtectUntil) return true;
                uint32_t impSaveCd = (ihp <= 65) ? 90u : 150u;
                if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, ic->f0_tagId, tick, impSaveCd)) return true;
                // v28.0 Phase F1/F3 + F9 (#44) + v29.0 A11-7 + v30.0 Wave E14-5a:
                // Extend rescueImpCooldowns & prisonerImpCooldowns shield from 135u -> 210u STRICTLY when
                // (draggingId != 0 || ihp >= 75); wounded Imps (ihp <= 50) ALWAYS evacuate immediately!
                uint32_t haulShieldImpWin = (ic->draggingId != 0 || ihp >= 75) ? 210u : 135u;
                bool onRescueOrHaul = false;
                bool freshRescueDropStun = false;
                for (const RecentImpMove &rm : tactics->rescueImpCooldowns) {
                    if (rm.used && rm.tag == ic->f0_tagId && tick >= rm.tick && (tick - rm.tick) < haulShieldImpWin) {
                        onRescueOrHaul = true;
                        if ((tick - rm.tick) < 90u) freshRescueDropStun = true;
                        break;
                    }
                }
                for (const RecentImpMove &rm : tactics->prisonerImpCooldowns) {
                    if (rm.used && rm.tag == ic->f0_tagId && tick >= rm.tick && (tick - rm.tick) < haulShieldImpWin) {
                        onRescueOrHaul = true;
                        if ((tick - rm.tick) < 90u) freshRescueDropStun = true;
                        break;
                    }
                }
                if (ic->draggingId != 0 && ihp > 50) {
                    if (tactics->lastE14HaulShieldLogTick == 0u || tick < tactics->lastE14HaulShieldLogTick
                        || (tick - tactics->lastE14HaulShieldLogTick) >= 240u) {
                        tactics->lastE14HaulShieldLogTick = tick;
                        aiLog("[smart_ai] e14-haul-shield: player=%d tick=%u src=imp-emerg-drag imp=%d hp=%d%% [e14-haul-shield]",
                              (int) myTag, tick, (int) ic->f0_tagId, ihp);
                    }
                    return true;
                }
                if (onRescueOrHaul && ihp > 50) {
                    if (ic->level >= 4 && ihp > 50) return true;
                    if (ic->level < 4 && (freshRescueDropStun || ihp >= 75) && ihp >= 70) {
                        if (tactics->lastE14HaulShieldLogTick == 0u || tick < tactics->lastE14HaulShieldLogTick
                            || (tick - tactics->lastE14HaulShieldLogTick) >= 240u) {
                            tactics->lastE14HaulShieldLogTick = tick;
                            aiLog("[smart_ai] e14-haul-shield: player=%d tick=%u src=imp-emerg-210u imp=%d hp=%d%% win=%ut [e14-haul-shield]",
                                  (int) myTag, tick, (int) ic->f0_tagId, ihp, haulShieldImpWin);
                        }
                        return true;
                    }
                    if (ic->level < 4) {
                        int enR1 = countEnemiesWithin(ix, iy, 1, false, false, fightWf);
                        int enR2 = countEnemiesWithin(ix, iy, 2, false, false, fightWf);
                        if ((ihp >= 70 && enR1 == 0) || (ihp >= 85 && enR2 <= 1)) return true;
                    }
                }
                if (ic->isInBattleFlag == 0 && ihp > 65) return true;
                // P0 #2: 73.1% of imp-emergency-save spam was pulling 100% HP Imps safely covered by >=2 friendly fighters!
                if (ihp >= 98 && countOwnCombatNearTile(cp, ix, iy, 3, fightWf) >= 2) return true;
                int enNear = countEnemiesWithin(ix, iy, 4, false, false, fightWf);
                if (enNear <= 0) return true;
                int sc = (100 - ihp) * 6 + (ic->level >= 4 ? 220 : (int) ic->level * 30) + enNear * 40;
                if (sc > worstImpScore) {
                    worstImpScore = sc;
                    endangeredImp = ic;
                    eImpX = ix; eImpY = iy; eImpHp = ihp;
                }
                return true;
            });
            if (endangeredImp) {
                uint16_t safeIX = 0, safeIY = 0;
                const char *impDestName = nullptr;
                // v29.0 A15-10 (P0 #7) + v30.0 Wave E18-5: Wall-aware Heart safety check via heartWf!
                bool heartSafeForImp = (countEnemiesWithin(heartX, heartY, 5, false, false, heartWf) == 0);
                if (heartSafeForImp
                    && findValidDropTileAroundPoint(cp->world, myTag, endangeredImp,
                                                    (uint16_t) heartX, (uint16_t) heartY, 3, safeIX, safeIY)) {
                    impDestName = "Heart";
                } else {
                    // Fallback: pick safest rear room (Lair / Treasury / Hatchery) with 0 enemies in r<=5!
                    int bestRSc = INT32_MIN;
                    uint16_t rTagI = cp->cplayer->roomList;
                    for (int rg = 0; rg < 128 && isValidRoomTag(rTagI); ++rg) {
                        dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rTagI];
                        uint16_t nextR = rm->playerRoomListNodeY;
                        if (!rm->destroyed && !rm->beingDeleted && rm->playerId == myTag
                            && (rm->typeId == kRoomLair || rm->typeId == CRoom_typeId_Treasury || rm->typeId == kRoomHatchery)) {
                            uint16_t rx = 0, ry = 0;
                            if (findValidRoomDropTile(cp->world, myTag, endangeredImp, rm, rx, ry)
                                && countEnemiesWithin((int) rx, (int) ry, 5, false, false) == 0) {
                                int dEn = std::min(24, minDistToEnemy((int) rx, (int) ry, false));
                                if (dEn > bestRSc) {
                                    bestRSc = dEn;
                                    safeIX = rx; safeIY = ry;
                                    impDestName = "RearRoom";
                                }
                            }
                        }
                        if (nextR == rTagI) break;
                        rTagI = nextR;
                    }
                }
                if (impDestName
                    && safeMoveCreatureToTile(cp, endangeredImp, safeIX, safeIY, "imp-emergency-save")) {
                    tactics->lastDefensiveMicroTick = tick;
                    recordTagCooldown(tactics->selfPreserveCooldowns, 32,
                                      tactics->selfPreserveCooldownNext, endangeredImp->f0_tagId, tick, true);
                    rememberImpMove(*tactics, endangeredImp->f0_tagId, tick, true, patch::smart_ai::impEvacuateWorkerCooldown());
                    // P0 #2: ALWAYS untag dig tasks & record digDangerZone on imp-emergency-save (regardless of HP)
                    // so the saved Imp does not immediately sprint straight back into the exact same ambush!
                    untagDigTasksNearPoint(cp, *tactics, eImpX, eImpY, 4, tick);
                    recordDigDangerZone(*tactics, eImpX, eImpY, tick, 480u);
                    invalidateTickCaches(cp);
                    aiLog("[smart_ai] combat-micro: player=%d tick=%u action=imp-emergency-save tag=%d lvl=%d hp=%d%% from=(%d,%d) -> %s(%u,%u)",
                          (int) myTag, tick, (int) endangeredImp->f0_tagId, (int) endangeredImp->level,
                          eImpHp, eImpX, eImpY, impDestName, (unsigned) safeIX, (unsigned) safeIY);
                    return (char) (tendancySpeedLeft - 1);
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // MANEUVER 1B (v26.0 Wave 4H-A #63): ANTI-TURNCOAT BACKLINER SAVE
    // If an enemy cast Turncoat on one of our creatures (strictly ally->turncoatTimer != 0),
    // immediately pull 1 neighboring pickable fragile backliner (r <= 2) to safety and record
    // combatMicroCooldowns so proxy-drop does NOT toss it back to the traitor!
    // ------------------------------------------------------------------------
    if (defReady && tendancySpeedLeft > 0) {
        const AllyInfo *turncoatVictim = nullptr;
        int tcScore = INT32_MIN;
        for (const AllyInfo &tc : allies) {
            if (!tc.c || tc.c->turncoatTimer == 0) continue;
            // Don't pull a mage to the Heart if the turncoated traitor is already right at the Heart!
            if (std::max(std::abs(tc.x - heartX), std::abs(tc.y - heartY)) <= 4) continue;
            for (const AllyInfo &a : allies) {
                if (&a == &tc || !a.pickable || !a.isBackliner || a.isScout) continue;
                if (a.c->turncoatTimer != 0) continue;
                if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 120u)) continue;
                int dTc = std::max(std::abs(a.x - tc.x), std::abs(a.y - tc.y));
                if (dTc > 2) continue;
                // v30.0 Wave E14-3c: Respect lastDroppedCounter >= 45u and !sniperDropImmunity unless traitor is at r <= 1!
                if (dTc > 1 && (a.c->lastDroppedCounter < 45u
                                || wasTagOnCooldown(tactics->sniperDropImmunity, a.c->f0_tagId, tick, 45u))) {
                    if (tactics->lastE14LockSyncLogTick == 0u || tick < tactics->lastE14LockSyncLogTick
                        || (tick - tactics->lastE14LockSyncLogTick) >= 240u) {
                        tactics->lastE14LockSyncLogTick = tick;
                        aiLog("[smart_ai] e14-lock-sync: player=%d tick=%u src=anti-turncoat tag=%d dropAge=%u dTc=%d [e14-lock-sync]",
                              (int) myTag, tick, (int) a.c->f0_tagId, (unsigned) a.c->lastDroppedCounter, dTc);
                    }
                    continue;
                }
                int sc = a.level * 60 + (a.isElite ? 200 : 0) + (100 - a.hpPct);
                if (sc > tcScore) {
                    tcScore = sc;
                    turncoatVictim = &a;
                }
            }
        }
        if (turncoatVictim) {
            uint16_t safeX = (uint16_t) heartX;
            uint16_t safeY = (uint16_t) heartY;
            const char *tcDestLbl = "Heart";
            HotPoint tcHot[16];
            int tcHotN = collectHotPoints(cp, tcHot, (int) (sizeof(tcHot) / sizeof(tcHot[0])));
            auto tryTcRoom = [&](uint8_t rType, const char *rLbl) -> bool {
                bool allowFull = (rType == kRoomLair);
                dk2::CRoom *rm = findBestSafeOwnRoom(cp, (int) rType, true, allowFull, tcHot, tcHotN, tick);
                uint16_t rx = 0, ry = 0;
                if (rm && findValidRoomDropTile(cp->world, myTag, turncoatVictim->c, rm, rx, ry)
                    && countEnemiesWithin((int) rx, (int) ry, 3, false, false) == 0) {
                    safeX = rx;
                    safeY = ry;
                    tcDestLbl = rLbl;
                    return true;
                }
                return false;
            };
            bool foundTcRoom = false;
            if (turncoatVictim->hpPct < 80) {
                foundTcRoom = tryTcRoom(kRoomLair, "Lair") || tryTcRoom(kRoomHatchery, "Hatchery");
            } else {
                if ((isWarlockCreature(turncoatVictim->c) || isHeroWizard(turncoatVictim->c)) && playerHasPendingResearch(cp)) {
                    foundTcRoom = tryTcRoom(kRoomLibrary, "Library");
                }
                if (!foundTcRoom) {
                    foundTcRoom = tryTcRoom(kRoomLair, "Lair") || tryTcRoom(kRoomHatchery, "Hatchery");
                }
            }
            if (safeMoveCreatureToTile(cp, turncoatVictim->c, safeX, safeY, "anti-turncoat-save")) {
                tactics->lastDefensiveMicroTick = tick;
                ++tactics->combatMicroPullOuts;
                recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                  tactics->combatMicroCooldownNext, turncoatVictim->c->f0_tagId, tick, true);
                invalidateTickCaches(cp);
                aiLog("[smart_ai] combat-micro: player=%d tick=%u action=anti-turncoat-save tag=%d type=%d lvl=%d hp=%d%% -> %s(%u,%u)",
                      (int) myTag, tick, (int) turncoatVictim->c->f0_tagId, (int) turncoatVictim->c->typeId,
                      turncoatVictim->level, turncoatVictim->hpPct, tcDestLbl, (unsigned) safeX, (unsigned) safeY);
                return (char) (tendancySpeedLeft - 1);
            }
        }
    }

    // ------------------------------------------------------------------------
    // MANEUVER 1C (v28.0 Phase F5 + F8 #18): Express Flee/Hungry Ferry (strictly BELOW Anti-Turncoat!)
    // Skip Skeletons (type=9/37: neither eat nor sleep!), never ferry full-HP non-hungry units under brief
    // Fear (type=22 Black Knight / type=45 Maiden!), and send to Hatchery ONLY when genuinely hungry!
    // ------------------------------------------------------------------------
    if (defReady && tendancySpeedLeft > 0) {
        const AllyInfo *fleeCand = nullptr;
        int fleeScore = INT32_MIN;
        bool fleeWantHatch = false;
        for (const AllyInfo &a : allies) {
            if (!a.pickable || a.isScout || a.inRecovery) continue;
            if (isSkeletonCreature(a.c)) continue;  // Skeletons (9/37) neither eat nor sleep!
            bool isUndead = isVampireCreature(a.c);
            int jobNow = a.c->cstate.fun_478050();
            // v28.0 Phase F9 (#45): Use strictly engine-verified jobNow == 13 (FindFood), NEVER f4C_hungerNeed > 0
            // (which is an int32 timer > 0 for 99% of well-fed creatures!).
            bool isHungryJob = (!isUndead && jobNow == 13);
            bool isFleeing = ((a.c->stateFlags2 & 0x00100000u) != 0u);
            bool validFlee = isFleeing && (a.hpPct < 75 || isHungryJob);
            bool walkingToEatOrSleep = (isHungryJob || (jobNow == 16 && a.hpPct < 82));
            if (a.hpPct >= 85) {
                if (!isHungryJob || a.c->isInBattleFlag != 0) continue;
                // v28.0 Phase F11 (#60): Never ferry a healthy 85%+ fighter off active CTA or active combat (r<=8)!
                if ((a.c->stateFlags & 0x00100000u) != 0u) continue;
                if (countEnemiesWithin(a.x, a.y, 8, false, true) > 0) continue;
            }
            if (!validFlee && !walkingToEatOrSleep) continue;
            if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 120u)) continue;
            int nearRecRad = (a.hpPct >= 85) ? 16 : 10;
            bool nearRecoveryRoom = false;
            forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *rm) {
                if (nearRecoveryRoom || !rm || rm->destroyed || rm->beingDeleted) return;
                if (rm->typeId == kRoomHatchery || rm->typeId == kRoomLair) {
                    if (std::max(std::abs((int) rm->centrePos.x - a.x), std::abs((int) rm->centrePos.y - a.y)) <= nearRecRad) {
                        nearRecoveryRoom = true;
                    }
                }
            });
            if (nearRecoveryRoom) continue;
            int sc = (validFlee ? 300 : 120) + a.level * 50 + (a.isElite ? 200 : 0) + (100 - a.hpPct) * 2;
            if (sc > fleeScore) {
                fleeScore = sc;
                fleeCand = &a;
                fleeWantHatch = isHungryJob;
            }
        }
        if (fleeCand) {
            uint16_t fdx = 0, fdy = 0;
            const char *fLabel = nullptr;
            bool candUndead = isVampireCreature(fleeCand->c);
            auto tryFerryRoom = [&](uint8_t rType, const char *lbl) -> bool {
                if (candUndead && rType == kRoomHatchery) return false;
                uint16_t bestX = 0, bestY = 0;
                int bestSc = INT32_MIN;
                forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *rm) {
                    if (!rm || rm->destroyed || rm->beingDeleted || rm->typeId != rType) return;
                    if (isRoomRequiring3x3Core((int) rType) && rm->functional == 0) return;
                    if (rm->size < 3u) return;
                    uint16_t rx = 0, ry = 0;
                    if (findValidRoomDropTile(cp->world, myTag, fleeCand->c, rm, rx, ry)
                        && countEnemiesWithin((int) rx, (int) ry, 4, false, true) == 0) {
                        int dUnit = std::abs((int) rx - fleeCand->x) + std::abs((int) ry - fleeCand->y);
                        int sc = (rm->size >= 9 ? 150 : 60) - dUnit * 3;
                        if (sc > bestSc) { bestSc = sc; bestX = rx; bestY = ry; }
                    }
                });
                if (bestSc > INT32_MIN) { fdx = bestX; fdy = bestY; fLabel = lbl; return true; }
                return false;
            };
            bool gotFerry = fleeWantHatch
                            ? (tryFerryRoom(kRoomHatchery, "Hatchery") || tryFerryRoom(kRoomLair, "Lair"))
                            : (tryFerryRoom(kRoomLair, "Lair") || tryFerryRoom(kRoomHatchery, "Hatchery"));
            if (gotFerry && safeMoveCreatureToTile(cp, fleeCand->c, fdx, fdy, "flee-ferry")) {
                tactics->lastDefensiveMicroTick = tick;
                recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                  tactics->combatMicroCooldownNext, fleeCand->c->f0_tagId, tick, true);
                // v28.0 Phase F11 (#60): Do NOT put healthy 85%+ food-ferried fighters on 120t wounded recovery!
                if (fleeCand->hpPct < 85) {
                    int grace = (fleeCand->hpPct >= 50) ? 120 : 210;
                    rememberWoundedRecovery(*tactics, fleeCand->c->f0_tagId, tick, grace);
                }
                invalidateTickCaches(cp);
                aiLog("[smart_ai] combat-micro: player=%d tick=%u action=flee-ferry tag=%d type=%d lvl=%d hp=%d%% (%d,%d) -> %s(%u,%u)",
                      (int) myTag, tick, (int) fleeCand->c->f0_tagId, (int) fleeCand->c->typeId,
                      fleeCand->level, fleeCand->hpPct, fleeCand->x, fleeCand->y,
                      fLabel, (unsigned) fdx, (unsigned) fdy);
                return (char) (tendancySpeedLeft - 1);
            }
        }
    }

    // ------------------------------------------------------------------------
    // MANEUVER 2: LIVE BACKLINE RANGED/MAGIC KITING BEHIND FRIENDLY TANKS
    // v26.0 Wave 4H-B/C (#7 / #1): Dedicated wrap-safe >= 45t cooldown, skip hp <= 42% (let pull-out save
    // immediately — kills 521 kite->pull ping-pongs!), and do NOT early-return before sniper/proxy-drop!
    // ------------------------------------------------------------------------
    bool kiteCadenceReady = (tactics->lastKiteBackTick == 0u || tick < tactics->lastKiteBackTick
                             || (tick - tactics->lastKiteBackTick) >= 45u);
    if (defReady && kiteCadenceReady && enemyCount > 0 && tendancySpeedLeft > 0) {
        const AllyInfo *pinnedRanged = nullptr;
        int bestKiteScore = INT32_MIN;
        for (const AllyInfo &a : allies) {
            if (!a.pickable || a.inRecovery || a.isScout || !a.isBackliner) continue;
            int tid = a.c->typeId;
            // v29.0 A10-2: Require hp >= 58% for kite-back so 28t drop-stun doesn't cascade into pull-out (510x)!
            if (a.hpPct < 58) continue;
            // v28.0 Phase F11 (#59) + v29.0 A15+-4 + v30.0 Wave E15-P0-1 + E16d-2:
            if (a.c->lastDroppedCounter < 45u) continue;
            if (wasTagOnCooldown(tactics->sniperDropImmunity, a.c->f0_tagId, tick, 45u)) continue;
            if (isSlapDropProtected(cp, a.c, 100)) continue;
            // v29.0 A16-36 (Anti-Self-Stun Kite Math): ONLY kite when enemy melee is genuinely adjacent (dEn <= 2)!
            // Previously kited casters with dEn=8..9 and avg step=3.9 (< 4.4t enemy walk during 40t drop-stun!).
            int adjMelee = countEnemiesWithin(a.x, a.y, 1, true, true);
            int closeMelee = (adjMelee > 0) ? adjMelee : countEnemiesWithin(a.x, a.y, 2, true, true);
            if (closeMelee <= 0) continue;
            if (adjMelee <= 0 && !(a.hpPct < 75 && syn.casterPreserveWeight >= 55)) continue;
            if ((tid == 4 /*Mistress*/ || tid == 38 /*Dominique*/ || tid == 45 /*Maiden*/)
                && a.hpPct >= 68 && adjMelee < 2) continue;
            if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 160u)) continue;

            int sc = a.level * 55 + std::max(1, adjMelee) * 130 + (100 - a.hpPct);
            if (sc > bestKiteScore) {
                bestKiteScore = sc;
                pinnedRanged = &a;
            }
        }
        if (pinnedRanged) {
            int bestX = -1, bestY = -1, bestTileScore = INT32_MIN, bestKiteBfs = 0;
            int toHeartX = heartX - fightX;
            int toHeartY = heartY - fightY;
            // v29.0 A16-36 + v30.0 Wave E18-1: Pure O(1) CachedWalkField lookup (fightWf R=24, TTL=20t) —
            // eliminates 722x per-tick mini-BFS while preserving 0 cross-rock dead-end pockets!
            uint8_t unitFightWd = fightWf ? fightWf->sample(pinnedRanged->x, pinnedRanged->y) : PlayerTactics::CachedWalkField::kInf;
            bool unitConnectedFight = (unitFightWd <= 18u);
            for (int dy = -9; dy <= 9; ++dy) {
                for (int dx = -9; dx <= 9; ++dx) {
                    int step = std::max(std::abs(dx), std::abs(dy));
                    if (step < 6 || step > 9) continue;
                    int tx = pinnedRanged->x + dx;
                    int ty = pinnedRanged->y + dy;
                    if (tx < 1 || ty < 1 || tx >= mapW - 1 || ty >= mapH - 1) continue;
                    uint8_t wdFight = fightWf ? fightWf->sample(tx, ty) : PlayerTactics::CachedWalkField::kInf;
                    if (wdFight > 14u) continue;
                    if (!isValidOwnDropTile(pinnedRanged->c, tx, ty)) continue;
                    int dEn = minDistToEnemy(tx, ty, false);
                    if (dEn < 4 || dEn > 9) continue;
                    if (countEnemiesWithin(tx, ty, 3, false, false, fightWf) > 0) continue;
                    if (!isTileConnectedToHeart(cp, (uint16_t) tx, (uint16_t) ty)) continue;
                    int nearTanks = countFriendlyTanksNear(tx, ty, 4, pinnedRanged->c);
                    int sc = (dEn >= 5 && dEn <= 7 ? 260 : 180) + step * 18;
                    sc += std::min(nearTanks, 3) * 85;
                    if ((tx - fightX) * toHeartX + (ty - fightY) * toHeartY > 0) sc += 95;
                    if (syn.trapKillboxWeight >= 40) {
                        int forts = countOwnFortsBehindLine(tx, ty, 3);
                        if (forts > 0) sc += std::min(forts, 2) * 115;
                    }
                    if (sc <= bestTileScore) continue;
                    if (!unitConnectedFight
                        && fairBoundedLocalWalkDist(cp, visGrid, visW, visH,
                                                    pinnedRanged->x, pinnedRanged->y, tx, ty, 14) > 14) {
                        continue;
                    }
                    bestTileScore = sc;
                    bestX = tx;
                    bestY = ty;
                    bestKiteBfs = (int) wdFight;
                }
            }
            if (bestX >= 0 && safeMoveCreatureToTile(cp, pinnedRanged->c,
                                                     (uint16_t) bestX, (uint16_t) bestY, "pro-micro-kite")) {
                tactics->lastDefensiveMicroTick = tick;
                tactics->lastKiteBackTick = tick;
                ++tactics->combatMicroKites;
                recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                  tactics->combatMicroCooldownNext, pinnedRanged->c->f0_tagId, tick, true);
                recordTagCooldown(tactics->sniperDropImmunity,
                                  tactics->sniperDropImmunityNext, pinnedRanged->c->f0_tagId, tick, true);
                invalidateTickCaches(cp);
                aiLog("[smart_ai] combat-micro: player=%d tick=%u action=kite-back tag=%d type=%d lvl=%d hp=%d%% (%d,%d)->(%d,%d) dEn=%d bfs=%d",
                      (int) myTag, tick, (int) pinnedRanged->c->f0_tagId, (int) pinnedRanged->c->typeId,
                      pinnedRanged->level, pinnedRanged->hpPct, pinnedRanged->x, pinnedRanged->y,
                      bestX, bestY, minDistToEnemy(bestX, bestY, true), bestKiteBfs);
                --tendancySpeedLeft;
                if (tendancySpeedLeft <= 0) return 0;
            }
        }
    }

    // v26.0 Wave 4H-B (#74 — binary-verified against DKII-DX.exe 0x004918D7!) + v31.0 Wave E10a-4 ([V30-06d]):
    // Standalone Combat & Long-March CTA Mistress Slap pass (STRICTLY Mistress=4 / Dominique=38, NEVER regular
    // fighters!). Strictly on own tile, hp >= 85%, anger == 0, isInBattleFlag == 0, speedChangeTimer == 0,
    // currentStateId != 0x4C, lastDroppedCounter >= 45u & 45u drop-cooldowns (slap_in_dropstun == 0!).
    bool mistressSlapCdReady = (tactics->lastWorkSlapTick == 0u || tick < tactics->lastWorkSlapTick
                                || (tick - tactics->lastWorkSlapTick) >= 45u);
    uint16_t slappedMistressTagThisTick = 0u;
    if ((enemyCount > 0 || ctaActive) && mistressSlapCdReady && tendancySpeedLeft > 0) {
        int ctaSlapX = ctaActive ? (int) (cp->callToArmsPos.x >> 12) : 0;
        int ctaSlapY = ctaActive ? (int) (cp->callToArmsPos.y >> 12) : 0;
        bool validCtaSlapPos = (ctaActive && ctaSlapX > 1 && ctaSlapY > 1
                                && ctaSlapX < mapW - 1 && ctaSlapY < mapH - 1);
        for (const AllyInfo &a : allies) {
            dk2::CCreature *c = a.c;
            if (!c || a.inRecovery || a.isScout) continue;
            uint8_t tid = c->typeId;
            if (tid != 4u /*Mistress*/ && tid != 38u /*Dominique*/) continue;
            if (c->f3C_health <= 0 || c->cstate.anger.state != 0
                || c->isInBattleFlag != 0 || c->speedChangeTimer != 0) continue;
            if (c->cstate.currentStateId == 0x4C || (c->stateFlags & 0x00200001u) != 0) continue;
            // v29.0 A15+-5 + v31.0 E10a-4: Strictly >= 45t after ANY hand drop (slap_in_dropstun == 0!).
            if (c->lastDroppedCounter < 45u
                || wasTagOnCooldown(tactics->combatMicroCooldowns, 64, c->f0_tagId, tick, 45u)
                || wasTagOnCooldown(tactics->sniperDropImmunity, c->f0_tagId, tick, 45u)) {
                continue;
            }
            if (a.hpPct < 85 || cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
            // v28.0 Phase F11 (#66): Never slap a Mistress recently pulled out to home Lair/recovery;
            // allow proximity to real combat (r<=8 / CTA fight r<=10) OR long march toward active CTA (dToCta >= 10)!
            if (wasRecentlyEvacuated(*tactics, c->f0_tagId, tick) || isWoundedRecoveryActive(cp, c)) continue;
            bool nearCombatForSlap = (countEnemiesWithin(a.x, a.y, 8, false, true) > 0)
                                     || (ctaActive && std::max(std::abs(a.x - fightX), std::abs(a.y - fightY)) <= 10);
            int dToCtaSlap = validCtaSlapPos
                             ? std::max(std::abs(a.x - ctaSlapX), std::abs(a.y - ctaSlapY)) : 0;
            bool longMarchCtaSlap = (validCtaSlapPos && !nearCombatForSlap && dToCtaSlap >= 10 && !a.busyEco);
            if (!nearCombatForSlap && !longMarchCtaSlap) continue;
            if (c->lastSlapTick > 0 && (int) tick >= c->lastSlapTick && ((int) tick - c->lastSlapTick) < 240) continue;
            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) a.x, (uint32_t) a.y)) continue;
            dk2::MyMapElement *me = cp->world->v_getMapElem(a.x, a.y);
            if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag) continue;
            if (!c->sub_4918B0(myTag)) continue;
            dk2::GameAction act{};
            act.data1 = c->f0_tagId;
            act.data2 = 0;
            act.data3 = 0;
            act.actionKind = 62;  // SlapCreature (0x3E)
            act.playerTagId = myTag;
            if (cp->world->callActionHandler(&act) != 0) {
                tactics->lastWorkSlapTick = tick;
                slappedMistressTagThisTick = c->f0_tagId;
                recordTagCooldown(tactics->combatMicroCooldowns, 64, tactics->combatMicroCooldownNext,
                                  c->f0_tagId, tick, true);
                // v30.0 Wave E14-1: Record into dedicated LRU slapProtectCooldowns[16] (80u shield across ALL droppers!)
                recordTagCooldown(tactics->slapProtectCooldowns, 16, tactics->slapProtectCooldownNext,
                                  c->f0_tagId, tick, true);
                --tendancySpeedLeft;
                aiLog("[smart_ai] combat-micro: player=%d tick=%u action=%s tag=%d type=%u lvl=%d hp=%d%%",
                      (int) myTag, tick,
                      longMarchCtaSlap ? "cta-mistress-slap" : "combat-mistress-slap",
                      (int) c->f0_tagId, (unsigned) tid, (int) c->level, a.hpPct);
                if (tendancySpeedLeft <= 0) return 0;
                break;  // max 1 mistress slap per tick
            }
        }
    }

    if (!offReady || !haveReachableFight || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    // ------------------------------------------------------------------------
    // MANEUVER 2B (v26.0 Wave 4H-B/C #78 / #1): PEEL DROP (BODYGUARD FOR MAGES)
    // Dedicated >= 75t cooldown, valuable mages only (lv >= 3 || hp < 80%), quality tank filter,
    // anti-suicide (localEn3 < localAl3 + 3), and NO early return when tendancySpeedLeft > 1!
    // ------------------------------------------------------------------------
    bool peelCadenceReady = (tactics->lastPeelDropTick == 0u || tick < tactics->lastPeelDropTick
                             || (tick - tactics->lastPeelDropTick) >= 75u);
    if (peelCadenceReady && enemyCount > 0 && tendancySpeedLeft > 0) {
        const AllyInfo *threatenedMage = nullptr;
        const EnemyInfo *assassinOnMage = nullptr;
        int bestPeelScore = INT32_MIN;
        for (const AllyInfo &m : allies) {
            if (m.inRecovery || m.isScout) continue;
            if (m.level < 3 && m.hpPct >= 80) continue;
            uint8_t mtid = m.c->typeId;
            if (mtid != 5u /*Warlock*/ && mtid != 6u /*DarkElf*/ && mtid != 16u /*Wizard*/
                && mtid != 34u /*Almeric*/ && mtid != 36u /*Zenobia*/) continue;
            if (countFriendlyTanksNear(m.x, m.y, 2, m.c) >= 2) continue;
            for (int ei = 0; ei < enemyCount; ++ei) {
                const EnemyInfo &e = enemies[ei];
                if (!e.c) continue;
                // Trap #1 safeguard: NEVER peel-drop a tank onto an invulnerable Horned Reaper!
                if (isCreatureHornedReaper(cp->world, e.c)) continue;
                bool isAssassin = (e.role == DropRole::Melee || e.c->typeId == 4u || e.c->typeId == 38u);
                if (!isAssassin) continue;
                if (std::max(std::abs(e.x - m.x), std::abs(e.y - m.y)) > 2) continue;
                if (!hasDirectOpenPath(e.x, e.y, m.x, m.y)) continue;
                int sc = m.level * 60 + e.level * 40 + (100 - m.hpPct);
                if (sc > bestPeelScore) {
                    bestPeelScore = sc;
                    threatenedMage = &m;
                    assassinOnMage = &e;
                }
            }
        }
        if (threatenedMage && assassinOnMage) {
            const AllyInfo *bodyguard = nullptr;
            int bgScore = INT32_MIN;
            for (const AllyInfo &a : allies) {
                if (!a.pickable || a.isScout || a.busyEco || a.inRecovery) continue;
                // v29.0 A16-37/38: Peel-drop STRICTLY real durable tanks (lv >= 3, hp >= 75%, non-slap-buffed)
                // and ONLY when dToMage >= 6 (walking <6 tiles is faster than 40t drop-stun!).
                if (a.role != DropRole::Melee || a.hpPct < 75 || a.level < 3 || a.c->isInBattleFlag != 0) continue;
                uint8_t bgTid = a.c->typeId;
                if (bgTid == 7u || bgTid == 12u || bgTid == 4u) continue;  // No Goblin/Firefly/fragile Mistress as bodyguard!
                if (a.c->lastDroppedCounter < 45u) continue;
                if (wasTagOnCooldown(tactics->sniperDropImmunity, a.c->f0_tagId, tick, 45u)) continue;
                if (isSlapDropProtected(cp, a.c, 100)) continue;
                if (wasRecentlyEvacuated(*tactics, a.c->f0_tagId, tick)) continue;
                if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, a.c->f0_tagId, tick, 180u)) continue;
                if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 240u)) continue;
                if (wasTagOnCooldown(tactics->roleMicroCooldowns,
                                     (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                                     a.c->f0_tagId, tick, 300u)) continue;
                int dToMage = std::max(std::abs(a.x - threatenedMage->x), std::abs(a.y - threatenedMage->y));
                if (dToMage < 6) continue;
                int sc = a.level * 55 + a.hpPct + (a.isElite ? 120 : 0);
                if (sc > bgScore) {
                    bgScore = sc;
                    bodyguard = &a;
                }
            }
            if (bodyguard) {
                uint16_t peelX = 0, peelY = 0;
                uint8_t peelBfsFight = PlayerTactics::CachedWalkField::kInf;
                if (findValidDropTileAroundPoint(cp->world, myTag, bodyguard->c,
                                                 (uint16_t) threatenedMage->x, (uint16_t) threatenedMage->y,
                                                 2, peelX, peelY)
                    && isValidOwnDropTile(bodyguard->c, (int) peelX, (int) peelY)
                    && isTileConnectedToHeart(cp, peelX, peelY)
                    && hasDirectOpenPath((int) peelX, (int) peelY, threatenedMage->x, threatenedMage->y)
                    && fightWf && (peelBfsFight = fightWf->sample((int) peelX, (int) peelY)) <= 14u
                    && (fightWf->sample(bodyguard->x, bodyguard->y) <= 18u
                        || fairBoundedLocalWalkDist(cp, visGrid, visW, visH,
                                                    bodyguard->x, bodyguard->y,
                                                    (int) peelX, (int) peelY, 14) <= 14)
                    && countEnemiesWithin((int) peelX, (int) peelY, 3, false, false, fightWf)
                       < countFriendlyTanksNear((int) peelX, (int) peelY, 3, bodyguard->c) + 3
                    && safeMoveCreatureToTile(cp, bodyguard->c, peelX, peelY, "pro-micro-peel")) {
                    tactics->lastCombatMicroTick = tick;
                    tactics->lastPeelDropTick = tick;
                    ++tactics->combatMicroDrops;
                    recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                      tactics->combatMicroCooldownNext, bodyguard->c->f0_tagId, tick, true);
                    recordTagCooldown(tactics->sniperDropImmunity,
                                      tactics->sniperDropImmunityNext, bodyguard->c->f0_tagId, tick, true);
                    invalidateTickCaches(cp);
                    aiLog("[smart_ai] combat-micro: player=%d tick=%u action=peel-drop tag=%d type=%d lvl=%d hp=%d%% -> (%u,%u) guarding mage=%d vs assassin(type=%u lv%d) bfs=%d",
                          (int) myTag, tick, (int) bodyguard->c->f0_tagId, (int) bodyguard->c->typeId,
                          bodyguard->level, bodyguard->hpPct, (unsigned) peelX, (unsigned) peelY,
                          (int) threatenedMage->c->f0_tagId, (unsigned) assassinOnMage->c->typeId,
                          assassinOnMage->level, (int) peelBfsFight);
                    --tendancySpeedLeft;
                    if (tendancySpeedLeft <= 0) return 0;
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // v27.0 GRANDMASTER MANEUVER: "HEART-TANK AMBUSH" ("Танкануть Сердцем")
    // When outnumbered by a stronger advancing enemy force (enemyPwr >= 1.25x ownPwr)
    // and our Dungeon Heart is healthy (>= 55% HP):
    //   Phase A (enemy at dHeart = 11..26): HOLD outward sniper/proxy drops so we stop
    //           bleeding 1-2 units in outer corridors and gather a full fist at base!
    //   Phase B (enemy enters dHeart <= 10): DROP the full healthy fist right around our
    //           fearless 10,000+ HP Dungeon Heart (Warlocks behind Heart, Melee flanking)
    //           so Heart + spawning Imps + Heart Killbox soak aggro while we shred them!
    // ------------------------------------------------------------------------
    bool heartTankHoldBack = false;
    // v29.0 A5-2 (#1): Always decay stale enemyDeathballDetected after 180t even when enemyCount < 3!
    if (tactics->enemyDeathballDetected && tick >= tactics->enemyDeathballSeenTick
        && (tick - tactics->enemyDeathballSeenTick) > 180u) {
        tactics->enemyDeathballDetected = false;
    }

    // v29.0 Stage 2 (#35) + A5-2 (#1): Run Deathball detector & Last-Stand CTA at ANY Heart HP%
    // (previously gated behind heartHpPct >= 55, disabling Last-Stand CTA exactly when the Heart was dying!).
    if (enemyCount >= 3 && (!ctaActive || tactics->fairCtaIsDefense)) {
        // v30.0 Wave E16-P0-1: Real Dungeon Heart Crystal HP% SSOT (CObject typeId == 0x0D)!
        dk2::CRoom *ownHeartRm = nullptr;
        (void) cp->cplayer->findRoomOfType(CRoom_typeId_DungeonHeart, &ownHeartRm);
        int heartHpPct = computeOwnHeartHpPercent(cp, *tactics);
        int visKeeperEnemyCnt = 0;
        int visKeeperEnemyPwr = 0;
        int visMaxEnLv = 1;
        int minEnHeartDist = 999;
        int enSumX = 0, enSumY = 0;
        int ownMeleeScreen = 0;
        for (const AllyInfo &a : allies) {
            if (!a.isScout && !a.inRecovery && a.role == DropRole::Melee && a.hpPct >= 45) ++ownMeleeScreen;
        }
        int enMeleeScreen = 0;
        for (int i = 0; i < enemyCount; ++i) {
            if (enemies[i].isKeeperEnemy && enemies[i].role == DropRole::Melee) ++enMeleeScreen;
        }
        for (int i = 0; i < enemyCount; ++i) {
            if (!enemies[i].isKeeperEnemy) continue;
            int dH = std::max(std::abs(enemies[i].x - heartX), std::abs(enemies[i].y - heartY));
            if (dH <= 26) {
                ++visKeeperEnemyCnt;
                // v29.0 A4-1 (#66): Real effectiveTeamCombatPower (250..10,000 scale, no 500 cap!)
                visKeeperEnemyPwr += effectiveTeamCombatPower(enemies[i].c, enMeleeScreen >= 3);
                if (enemies[i].level > visMaxEnLv) visMaxEnLv = enemies[i].level;
                if (dH < minEnHeartDist) minEnHeartDist = dH;
                enSumX += enemies[i].x;
                enSumY += enemies[i].y;
            }
        }
        int ownHealthyPwr = 0;
        for (const AllyInfo &a : allies) {
            if (!a.isScout && !a.inRecovery && a.hpPct >= 50) {
                ownHealthyPwr += effectiveTeamCombatPower(a.c, ownMeleeScreen >= 3);
            }
        }
        // v29.0 A4-1 Hotfix: Require enemy Deathball to actually threaten our base (minEnHeartDist <= 14)
        // so distant 4P midfield skirmishes never lock StrategicPosture into SurvivalFortress!
        int denseEnCluster = (visKeeperEnemyCnt > 0 && minEnHeartDist <= 14)
                             ? countEnemiesWithin(enSumX / visKeeperEnemyCnt, enSumY / visKeeperEnemyCnt, 7, false, false)
                             : 0;
        bool deathballNow = (minEnHeartDist <= 14)
                            && ((denseEnCluster >= 8)
                                || (visKeeperEnemyCnt >= 6 && visMaxEnLv >= 6
                                    && ownHealthyPwr > 0 && visKeeperEnemyPwr * 100 >= ownHealthyPwr * 115));
        if (deathballNow) {
            tactics->enemyDeathballDetected = true;
            tactics->enemyDeathballSeenTick = tick;
        } else if (tactics->enemyDeathballDetected && tick >= tactics->enemyDeathballSeenTick
                   && (tick - tactics->enemyDeathballSeenTick) > 180u) {
            tactics->enemyDeathballDetected = false;
        }
        // v29.0 A4-1 Hotfix + A5-2 (#1): Set cp->callToArmsPos + cp->callToArmsCounter cleanly on Last-Stand CTA
        // at ANY Heart HP% (including < 55%!) when under genuine Heart siege (minEnHeartDist <= 9 && heartInDanger)!
        bool lsCtaOffCd = (tactics->lastLastStandCtaTick == 0u || tick < tactics->lastLastStandCtaTick
                           || (tick - tactics->lastLastStandCtaTick) >= 240u);
        if (tactics->situation.heartInDanger && visKeeperEnemyCnt >= 4 && minEnHeartDist <= 9
            && !ctaActive && lsCtaOffCd
            && cp->cplayer->fun_4BAFA0(kSpellCallToArms) == 3
            && cp->cplayer->sub_4BE390(kSpellCallToArms) == 0
            && cp->cplayer->mana >= 3000) {
            int enCxD = enSumX / std::max(1, visKeeperEnemyCnt);
            int enCyD = enSumY / std::max(1, visKeeperEnemyCnt);
            int rawRallyX = heartX + std::clamp(enCxD - heartX, -4, 4);
            int rawRallyY = heartY + std::clamp(enCyD - heartY, -4, 4);
            // v30.0 Wave E18-3: Validate last-stand-cta rally tile via heartWalkField (walkable floor only, 0 flags in wall/lava!)
            int rallyX = -1, rallyY = -1;
            int bestRallyD = INT32_MAX;
            for (int ry = -3; ry <= 3; ++ry) {
                for (int rx = -3; rx <= 3; ++rx) {
                    int qx = rawRallyX + rx;
                    int qy = rawRallyY + ry;
                    if (qx < 2 || qy < 2 || qx >= mapW - 2 || qy >= mapH - 2) continue;
                    if (heartWf && heartWf->sample(qx, qy) > 12u) continue;
                    if (isSolidOrBlockedTile(cp->world, qx, qy)) continue;
                    if (isTileInCombatPitRoom(cp->world, qx, qy)) continue;
                    int d = std::abs(rx) + std::abs(ry);
                    if (d < bestRallyD) {
                        bestRallyD = d;
                        rallyX = qx;
                        rallyY = qy;
                    }
                }
            }
            if (rallyX > 0 && rallyY > 0
                && cp->world->v_testCoordsInBounds_509090((uint32_t) rallyX, (uint32_t) rallyY)) {
                dk2::Vec3i ctaPos = {(rallyX << 12) + 2048, (rallyY << 12) + 2048, 0};
                if (cp->cplayer->fun_4BBD30(kSpellCallToArms, &ctaPos, nullptr)) {
                    cp->flags |= MCPF_CallToArmsInUse;
                    cp->callToArmsPos = ctaPos;
                    cp->callToArmsCounter = std::max<int>((int) cp->removeCallToArmsAfter, 240);
                    tactics->fairCtaActive = true;
                    tactics->fairCtaIsDefense = true;
                    tactics->fairCtaTargetX = (uint16_t) rallyX;
                    tactics->fairCtaTargetY = (uint16_t) rallyY;
                    tactics->fairCtaOriginX = (uint16_t) rallyX;
                    tactics->fairCtaOriginY = (uint16_t) rallyY;
                    tactics->fairCtaStartTick = (int) tick;
                    tactics->fairCtaTotalOriginTick = (int) tick;
                    // v30.0 Wave E15-P1-5 (BUG-S5-04): Initialize full CTA baselines on last-stand-cta!
                    tactics->fairCtaStartLosses = tactics->totalArmyLosses;
                    tactics->fairCtaStartKills = tactics->situation.killsTotal;
                    tactics->ctaOriginLosses = tactics->totalArmyLosses;
                    tactics->ctaOriginKills = tactics->situation.killsTotal;
                    tactics->fairCtaTargetEnemyIdx = -1;
                    tactics->fairCtaSawCombat = false;
                    tactics->rollingCtaAdvances = 0u;
                    tactics->fairCtaNoEnemySinceTick = -1;
                    tactics->ctaPeakEnemyEhp = 0;
                    tactics->lastLastStandCtaTick = tick;
                    tactics->feintActive = false;
                    ctaActive = true;
                    aiLog("[smart_ai] last-stand-cta: player=%d tick=%u placed Heart counter-fist at (%d,%d) vs enemies=%d(pwr=%d/own=%d deathball=%d hp=%d%%) [e18-wall-guard]",
                          (int) myTag, tick, rallyX, rallyY, visKeeperEnemyCnt, visKeeperEnemyPwr, ownHealthyPwr, (int) deathballNow, heartHpPct);
                }
            }
        }
        // v30.0 Wave E15-P0-2 (BUG-S3-02): Outer gate heartHpPct > 0 so <=40% desperation unlocks in
        // heart-corner-cannon & heart-tank-drop are 100% reachable; Phase A hold-back stays >= 55%!
        if (heartHpPct > 0) {
            bool outnumberedByPush = (visKeeperEnemyCnt >= 4 && ownHealthyPwr > 0
                                      && visKeeperEnemyPwr * 100 >= ownHealthyPwr * 125);
            // P1 #6: Don't spam heart-corner-cannon when our own army dominates >=1.8x (breaks 4P defensive stalemates!)
            bool dominantOverPush = (ownHealthyPwr > 0 && ownHealthyPwr * 10 >= std::max(1, visKeeperEnemyPwr) * 18);
            if (heartHpPct >= 55 && outnumberedByPush && minEnHeartDist > 10 && minEnHeartDist <= 26) {
                heartTankHoldBack = true;  // Phase A: stop bleeding into outer halls — gather fist!
            } else if (!dominantOverPush && visKeeperEnemyCnt >= 3 && minEnHeartDist <= 10 && tendancySpeedLeft > 0
                       && (heartHpPct <= 55 || outnumberedByPush || visKeeperEnemyPwr * 100 >= std::max(1, ownHealthyPwr) * 110)) {
                // Phase B: Enemy is AT our Heart!
                // v27.0 GRANDMASTER "CORNER CANNON" ("Стрелковая пушка из угла в угол"):
                // Stack ALL ranged/magic casters onto ONE exact safe back-corner tile behind the Heart so they
                // stand up on the EXACT same tick and fire a synchronized one-shot burst volley (1 залп = 1 труп!).
                // The moment any enemy closes within r<=2 of that corner, flip the entire cannon to the OPPOSITE
                // safe corner behind the Heart! Melee tanks flank beside the Heart while Heart + Imps soak aggro.
                int enCx = enSumX / std::max(1, visKeeperEnemyCnt);
                int enCy = enSumY / std::max(1, visKeeperEnemyCnt);

                // v28.0 Phase A (A2): Line-of-Sight check that NEVER treats the Dungeon Heart pedestal (cheb <= 1)
                // as an opaque wall, while blocking real walls, rock, and locked doors!
                uint16_t heartRoomTag = ownHeartRm ? ownHeartRm->f0_tagId : 0u;
                auto hasHeartLineOfSight = [&](int x0, int y0, int x1, int y1) -> bool {
                    int steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
                    if (steps <= 1) return true;
                    for (int s = 1; s < steps; ++s) {
                        int px = x0 + ((x1 - x0) * s + (x1 >= x0 ? steps / 2 : -steps / 2)) / steps;
                        int py = y0 + ((y1 - y0) * s + (y1 >= y0 ? steps / 2 : -steps / 2)) / steps;
                        if (px == x0 && py == y0) continue;
                        if (px == x1 && py == y1) continue;
                        // Heart pedestal (cheb <= 1) is low & shootable over!
                        if (std::max(std::abs(px - heartX), std::abs(py - heartY)) <= 1) continue;
                        if (isSolidOrBlockedTile(cp->world, px, py)) return false;
                        // Also reject shooting through locked doors
                        dk2::MyMapElement *lme = cp->world->v_getMapElem(px, py);
                        if (lme && lme->sub_454110()) {
                            uint16_t dTag = cp->cplayer->ownedDoor_first;
                            for (int g = 0; g < 64 && dTag > 0; ++g) {
                                auto *dr = (dk2::CDoor *) getSceneObjectSafe(dTag);
                                if (!dr) break;
                                uint16_t nextD = dr->fC_playerNodeY;
                                if (dr->blueprint == 0 && dr->doorLock != 0
                                    && (int) (dr->f16_pos.x >> 12) == px
                                    && (int) (dr->f16_pos.y >> 12) == py) {
                                    return false;
                                }
                                if (nextD == dTag) break;
                                dTag = nextD;
                            }
                        }
                    }
                    return true;
                };

                // Pick a representative backliner to validate corner drop tiles
                dk2::CCreature *sampleBack = nullptr;
                for (const AllyInfo &a : allies) {
                    if (a.pickable && a.isBackliner && !a.isScout && a.hpPct >= 55) { sampleBack = a.c; break; }
                }
                if (sampleBack) {
                    int curCX = (int) tactics->heartCannonX;
                    int curCY = (int) tactics->heartCannonY;
                    int curCheb = std::max(std::abs(curCX - heartX), std::abs(curCY - heartY));
                    int curDEn = std::abs(curCX - enCx) + std::abs(curCY - enCy);
                    bool curCornerValid = (curCX > 2 && curCY > 2
                                           && curCheb >= 2 && curCheb <= 4
                                           && curDEn >= 2 && curDEn <= 8
                                           && isValidOwnDropTile(sampleBack, curCX, curCY)
                                           && hasHeartLineOfSight(curCX, curCY, heartX, heartY)
                                           && hasHeartLineOfSight(curCX, curCY, enCx, enCy));
                    int enOnCurCorner = curCornerValid
                                        ? countEnemiesWithin(curCX, curCY, 2, false, false, heartWf)
                                        : 99;
                    bool wantFlipCorner = (!curCornerValid || enOnCurCorner > 0
                                           || (tactics->lastHeartCannonFlipTick > 0u && tick >= tactics->lastHeartCannonFlipTick
                                               && (tick - tactics->lastHeartCannonFlipTick) >= 160u
                                               && countEnemiesWithin(curCX, curCY, 3, false, false, heartWf) > 0));
                    if (wantFlipCorner) {
                        int bestCX = -1, bestCY = -1, bestCSc = INT32_MIN;
                        for (int dy = -4; dy <= 4; ++dy) {
                            for (int dx = -4; dx <= 4; ++dx) {
                                int cheb = std::max(std::abs(dx), std::abs(dy));
                                if (cheb < 2 || cheb > 4) continue;
                                int tx = heartX + dx, ty = heartY + dy;
                                if (!isValidOwnDropTile(sampleBack, tx, ty)) continue;
                                if (heartWf && heartWf->sample(tx, ty) > 12u) continue;
                                if (countEnemiesWithin(tx, ty, 2, false, false, heartWf) > 0) continue;
                                if (!hasHeartLineOfSight(tx, ty, heartX, heartY)) continue;
                                if (!hasHeartLineOfSight(tx, ty, enCx, enCy)) continue;
                                int dToEn = std::abs(tx - enCx) + std::abs(ty - enCy);
                                if (dToEn < 2 || dToEn > 8) continue;
                                int enR3 = countEnemiesWithin(tx, ty, 3, false, false, heartWf);
                                dk2::MyMapElement *cme = cp->world->v_getMapElem(tx, ty);
                                bool inHeartRoom = (cme && heartRoomTag != 0u
                                                    && (uint16_t) (cme->_roomIdFFF & 0x0FFFu) == heartRoomTag);
                                bool isHeartCorner = (cheb == 2 && std::abs(dx) == 2 && std::abs(dy) == 2 && inHeartRoom);
                                bool isOuterCorner = (std::abs(dx) >= 2 && std::abs(dy) >= 2);
                                int dPrev = curCornerValid
                                            ? std::max(std::abs(tx - curCX), std::abs(ty - curCY))
                                            : 0;
                                // Reward true Heart room corners (cheb==2) strongly & ideal caster firing range (3..7 tiles)!
                                int rangeBonus = (dToEn >= 3 && dToEn <= 7) ? (160 - std::abs(dToEn - 5) * 20) : 40;
                                int sc = rangeBonus + (isHeartCorner ? 320 : (inHeartRoom ? 180 : (isOuterCorner ? 50 : 0)))
                                         - enR3 * 160 + (curCornerValid && dPrev >= 4 ? 180 : 0);
                                if (sc > bestCSc) {
                                    bestCSc = sc;
                                    bestCX = tx;
                                    bestCY = ty;
                                }
                            }
                        }
                        if (bestCX >= 0) {
                            tactics->heartCannonX = (int16_t) bestCX;
                            tactics->heartCannonY = (int16_t) bestCY;
                            tactics->lastHeartCannonFlipTick = tick;
                        } else {
                            // Audit Fix (4.3): All corners overrun by enemies -> clear stale corner so Pass 1
                            // does NOT keep dropping casters straight into an occupied enemy corner!
                            tactics->heartCannonX = 0;
                            tactics->heartCannonY = 0;
                        }
                    }
                }

                int dropsDone = 0;
                int maxHeartDrops = std::min<int>(6, (int) tendancySpeedLeft);
                // Pass 1: Synchronized 1-tile Corner Cannon for ALL pickable Backliners/Casters FIRST!
                // v30.0 Wave E14-7 (Corner-Cannon Safety): Require ownHealthyPwr * 3 >= visKeeperEnemyPwr || heartHpPct <= 40,
                // countEnemiesWithin(cx, cy, 2) == 0 before EVERY drop, hpPct >= 72, and lastDroppedCounter >= 45u!
                if (tactics->heartCannonX > 2 && tactics->heartCannonY > 2) {
                    int cx = (int) tactics->heartCannonX;
                    int cy = (int) tactics->heartCannonY;
                    bool cannonPowerSafe = (ownHealthyPwr * 3 >= visKeeperEnemyPwr || heartHpPct <= 40);
                    if (!cannonPowerSafe) {
                        if (tactics->lastE14CannonSafeLogTick == 0u || tick < tactics->lastE14CannonSafeLogTick
                            || (tick - tactics->lastE14CannonSafeLogTick) >= 240u) {
                            tactics->lastE14CannonSafeLogTick = tick;
                            aiLog("[smart_ai] e14-cannon-safe: player=%d tick=%u held corner(%d,%d) ownPwr=%d enPwr=%d heartHp=%d%% [e14-cannon-safe]",
                                  (int) myTag, tick, cx, cy, ownHealthyPwr, visKeeperEnemyPwr, heartHpPct);
                        }
                    } else for (const AllyInfo &a : allies) {
                        if (dropsDone >= maxHeartDrops || tendancySpeedLeft <= 0) break;
                        if (!a.pickable || !a.isBackliner || a.isScout || a.hpPct < 72) continue;
                        // v30.0 Wave E14-2b: Respect BOTH a.inRecovery AND isWoundedRecoveryActive(cp, a.c)!
                        bool recovActiveC = a.inRecovery || isWoundedRecoveryActive(cp, a.c);
                        if (recovActiveC) {
                            if (!a.inRecovery && (tactics->lastE14RecovHoldLogTick == 0u || tick < tactics->lastE14RecovHoldLogTick
                                                  || (tick - tactics->lastE14RecovHoldLogTick) >= 240u)) {
                                tactics->lastE14RecovHoldLogTick = tick;
                                aiLog("[smart_ai] e14-recov-hold: player=%d tick=%u src=heart-corner-cannon tag=%d hp=%d%% [e14-recov-hold]",
                                      (int) myTag, tick, (int) a.c->f0_tagId, a.hpPct);
                            }
                            continue;
                        }
                        if (a.c->typeId == 7u || a.c->typeId == 12u) continue;
                        // v30.0 Wave E14-1: Unified Slap-Drop shield
                        if (a.c->f0_tagId == slappedMistressTagThisTick
                            || isSlapDropProtected(cp, a.c, heartHpPct)) continue;
                        // v30.0 Wave E14-7 + E18-5: Verify corner tile has 0 same-corridor visible enemies within r <= 2!
                        if (countEnemiesWithin(cx, cy, 2, false, false, heartWf) > 0) {
                            if (tactics->lastE14CannonSafeLogTick == 0u || tick < tactics->lastE14CannonSafeLogTick
                                || (tick - tactics->lastE14CannonSafeLogTick) >= 240u) {
                                tactics->lastE14CannonSafeLogTick = tick;
                                aiLog("[smart_ai] e14-cannon-safe: player=%d tick=%u corner(%d,%d) enemy-in-r2 aborted [e14-cannon-safe]",
                                      (int) myTag, tick, cx, cy);
                            }
                            break;
                        }
                        int dToCorner = std::max(std::abs(a.x - cx), std::abs(a.y - cy));
                        if (dToCorner <= 1) continue;  // Already stacked in active cannon corner!
                        // v28.0 Phase D (D7): Do NOT yank a caster who is ALREADY standing safely in the Heart hall
                        // (cheb <= 4, no enemies in r <= 2) with clean LOS & firing range (<= 7) onto the enemy!
                        bool enemyOnCaster = (countEnemiesWithin(a.x, a.y, 2, false, false, heartWf) > 0);
                        int aChebH = std::max(std::abs(a.x - heartX), std::abs(a.y - heartY));
                        int aDEn = std::abs(a.x - enCx) + std::abs(a.y - enCy);
                        if (!enemyOnCaster && aChebH >= 2 && aChebH <= 4 && aDEn >= 2 && aDEn <= 7
                            && hasHeartLineOfSight(a.x, a.y, enCx, enCy)) {
                            continue;
                        }
                        // v29.0 A15-11 + A15+-4 + v30.0 Wave E14-7: Unconditional 45t drop-stun guard!
                        if (a.c->lastDroppedCounter < 45u) continue;
                        if (!enemyOnCaster && a.c->lastDroppedCounter < 50u) continue;
                        uint32_t cannonCd = enemyOnCaster ? 130u : 150u;
                        if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, cannonCd)) continue;
                        if (!isValidOwnDropTile(a.c, cx, cy)) continue;
                        if (safeMoveCreatureToTile(cp, a.c, (uint16_t) cx, (uint16_t) cy, "heart-corner-cannon")) {
                            tactics->lastCombatMicroTick = tick;
                            ++tactics->combatMicroDrops;
                            recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                              tactics->combatMicroCooldownNext, a.c->f0_tagId, tick, true);
                            recordTagCooldown(tactics->sniperDropImmunity,
                                              tactics->sniperDropImmunityNext, a.c->f0_tagId, tick, true);
                            invalidateTickCaches(cp);
                            ++dropsDone;
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] combat-micro: player=%d tick=%u action=heart-corner-cannon tag=%d type=%d lvl=%d hp=%d%% -> corner(%d,%d) heartHp=%d%% enPwr=%d/own=%d [e14-cannon-safe]",
                                  (int) myTag, tick, (int) a.c->f0_tagId, (int) a.c->typeId,
                                  a.level, a.hpPct, cx, cy, heartHpPct, visKeeperEnemyPwr, ownHealthyPwr);
                        }
                    }
                }
                // Pass 2: Pull remaining melee fighters to flank around the Heart
                // v29.0 A4-1 (#46 + #55) + v30.0 Wave E14-1/E14-2a/E14-2b/E14-6:
                // Anti-Trickle: at heartHp >= 40% && totalHealthyOwn > 2, never trickle <3 tanks into enPwr >= ownNearPwr * 3!
                int totalHealthyOwnH = 0;
                int ownNearHeartPwrH = 0;
                int readyHeartTanksH = 0;
                bool hasPrimaryTankHeart = hasHealthyPrimaryMeleeTank(cp);
                for (const AllyInfo &a : allies) {
                    if (!a.isScout && !a.inRecovery && !isWoundedRecoveryActive(cp, a.c) && a.hpPct >= 60) {
                        ++totalHealthyOwnH;
                        if (std::max(std::abs(a.x - heartX), std::abs(a.y - heartY)) <= 10
                            && (!heartWf || heartWf->sample(a.x, a.y) <= 14u)) {
                            ownNearHeartPwrH += effectiveTeamCombatPower(a.c, ownMeleeScreen >= 3);
                        }
                        if (a.pickable && !a.isBackliner && a.c->isInBattleFlag == 0
                            && a.c->lastDroppedCounter >= 50u && a.c->typeId != 7u && a.c->typeId != 12u
                            && std::max(std::abs(a.x - heartX), std::abs(a.y - heartY)) > 6
                            && !wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 180u)) {
                            ++readyHeartTanksH;
                        }
                    }
                }
                // v30.0 Wave E15-P0-2 (BUG-S3-02): Narrow Anti-Trickle strictly to true trickle into empty hall
                // (minEnHeartDist > 5, ownNearHeartPwrH < 8000, readyHeartTanksH in 1..2 -> kills ready=0 fake logs & ASLEEP-IN-SIEGE!).
                bool antiTrickleBlockH = (heartHpPct >= 40 && totalHealthyOwnH > 2
                                          && minEnHeartDist > 5 && ownNearHeartPwrH < 8000
                                          && visKeeperEnemyPwr >= std::max(1, ownNearHeartPwrH) * 3
                                          && readyHeartTanksH > 0 && readyHeartTanksH < 3);
                if (antiTrickleBlockH) {
                    if (tactics->lastE14AntiTrickleLogTick == 0u || tick < tactics->lastE14AntiTrickleLogTick
                        || (tick - tactics->lastE14AntiTrickleLogTick) >= 240u) {
                        tactics->lastE14AntiTrickleLogTick = tick;
                        aiLog("[smart_ai] e14-anti-trickle: player=%d tick=%u held trickle ready=%d healthyOwn=%d enPwr=%d ownNear=%d heartHp=%d%% [e14-anti-trickle]",
                              (int) myTag, tick, readyHeartTanksH, totalHealthyOwnH, visKeeperEnemyPwr, ownNearHeartPwrH, heartHpPct);
                    }
                } else for (int tankPass = 0; tankPass < 2 && dropsDone < maxHeartDrops && tendancySpeedLeft > 0; ++tankPass) {
                    // Pass 0: primary melee tanks (and Lv4+ Mistresses); Pass 1: fragile Lv1-3 Mistresses (only >=80% HP if needed)
                    for (const AllyInfo &a : allies) {
                        if (dropsDone >= maxHeartDrops || tendancySpeedLeft <= 0) break;
                        if (!a.pickable || a.isBackliner || a.isScout || a.hpPct < 60) continue;
                        bool recovActiveT = a.inRecovery || isWoundedRecoveryActive(cp, a.c);
                        if (recovActiveT) {
                            if (!a.inRecovery && (tactics->lastE14RecovHoldLogTick == 0u || tick < tactics->lastE14RecovHoldLogTick
                                                  || (tick - tactics->lastE14RecovHoldLogTick) >= 240u)) {
                                tactics->lastE14RecovHoldLogTick = tick;
                                aiLog("[smart_ai] e14-recov-hold: player=%d tick=%u src=heart-tank-drop tag=%d hp=%d%% [e14-recov-hold]",
                                      (int) myTag, tick, (int) a.c->f0_tagId, a.hpPct);
                            }
                            continue;
                        }
                        if (a.c->isInBattleFlag != 0) continue;
                        if (a.c->lastDroppedCounter < 50u) continue;
                        if (a.c->typeId == 7u || a.c->typeId == 12u) continue;
                        // v30.0 Wave E14-1: Unified Slap-Drop shield
                        if (a.c->f0_tagId == slappedMistressTagThisTick
                            || isSlapDropProtected(cp, a.c, heartHpPct)) continue;
                        // v30.0 Wave E14-6: Deprioritize fragile Lv1-3 Dark Mistress as primary tank & require HP >= 80%
                        bool fragileMistressH = (a.c->typeId == CCreature_typeId_DarkMistress && a.level <= 3);
                        if (hasPrimaryTankHeart && fragileMistressH) {
                            if (tankPass == 0) {
                                noteE14MistressGuard(cp, a.c, "heart-tank-defer");
                                continue;
                            }
                            if (a.hpPct < 80) {
                                noteE14MistressGuard(cp, a.c, "heart-tank-hp80");
                                continue;
                            }
                        } else if (tankPass == 1) {
                            continue;
                        }
                        int dCurH = std::max(std::abs(a.x - heartX), std::abs(a.y - heartY));
                        if (dCurH <= 6) continue;  // Already fighting/staging at the Heart!
                        if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 180u)) continue;
                        int bestHX = -1, bestHY = -1, bestHSc = INT32_MIN;
                        bool overwhelmingHeartEnemy = (visKeeperEnemyPwr > ownHealthyPwr * 3 / 2 && heartHpPct >= 80);
                        for (int dy = -5; dy <= 5; ++dy) {
                            for (int dx = -5; dx <= 5; ++dx) {
                                int cheb = std::max(std::abs(dx), std::abs(dy));
                                if (cheb < 2 || cheb > 4) continue;
                                int tx = heartX + dx, ty = heartY + dy;
                                if (!isValidOwnDropTile(a.c, tx, ty)) continue;
                                // v30.0 Wave E18-3: Require heartWalkField <= 12 -> 0 drops behind Heart wall!
                                // (Do NOT gate on fightWf: in 4P multi-front fights fightX/Y can be 40 tiles away!)
                                if (heartWf && heartWf->sample(tx, ty) > 12u) continue;
                                if (countEnemiesWithin(tx, ty, 0, false, false, heartWf) > 0) continue;
                                int enR2H = countEnemiesWithin(tx, ty, 2, false, false, heartWf);
                                if (overwhelmingHeartEnemy && enR2H >= 3) continue;
                                int dToEn = std::abs(tx - enCx) + std::abs(ty - enCy);
                                int sc = 120 - std::abs(dToEn - (overwhelmingHeartEnemy ? 4 : 3)) * 18 - cheb * 6
                                         - enR2H * 35;
                                if (sc > bestHSc) {
                                    bestHSc = sc;
                                    bestHX = tx;
                                    bestHY = ty;
                                }
                            }
                        }
                        if (bestHX >= 0 && safeMoveCreatureToTile(cp, a.c, (uint16_t) bestHX, (uint16_t) bestHY, "heart-tank-drop")) {
                            tactics->lastCombatMicroTick = tick;
                            ++tactics->combatMicroDrops;
                            recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                              tactics->combatMicroCooldownNext, a.c->f0_tagId, tick, true);
                            recordTagCooldown(tactics->sniperDropImmunity,
                                              tactics->sniperDropImmunityNext, a.c->f0_tagId, tick, true);
                            invalidateTickCaches(cp);
                            ++dropsDone;
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] combat-micro: player=%d tick=%u action=heart-tank-drop tag=%d type=%d lvl=%d hp=%d%% -> (%d,%d) heartHp=%d%% enPwr=%d/own=%d [e18-wall-guard]",
                                  (int) myTag, tick, (int) a.c->f0_tagId, (int) a.c->typeId,
                                  a.level, a.hpPct, bestHX, bestHY, heartHpPct, visKeeperEnemyPwr, ownHealthyPwr);
                        }
                    }
                }
                if (dropsDone > 0) return tendancySpeedLeft;
            }
        }
    }

    // ------------------------------------------------------------------------
    // 1.75) v29.0 Block A6-6 + A10-1 + A11-21: Hero Lure & Snap-Drop!
    // Skip during offensive CTA, check busyEco/role/arena CDs, anti-suicide check, & spread tanks across tiles!
    // ------------------------------------------------------------------------
    bool offensiveCtaNow = (ctaActive && !tactics->fairCtaIsDefense);
    if (tendancySpeedLeft > 0 && !offensiveCtaNow && tactics->synergy.captureModeActive && !tactics->situation.heartInDanger
        && (tactics->lastHeroSnapDropTick == 0u || tick < tactics->lastHeroSnapDropTick
            || (tick - tactics->lastHeroSnapDropTick) >= 150u)) {
        RoomInventory snapPrisInv;
        collectRoomInventory(cp, snapPrisInv);
        if (snapPrisInv.prison.rooms > 0 && snapPrisInv.prison.used < snapPrisInv.prison.capacity) {
            int luredHeroIdx = -1;
            int luredHeroScore = INT32_MIN;
            for (int ei = 0; ei < enemyCount; ++ei) {
                const EnemyInfo &e = enemies[ei];
                if (!e.c || e.c->f24_playerId != (int16_t) dk2::g_goodPlayerId) continue;
                if (e.c->prisonOwner != 0 || isEnemyHiddenOrCaptive(e.c)) continue;
                dk2::MyMapElement *hme = cp->world->v_getMapElem(e.x, e.y);
                if (!hme || (hme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                dk2::CRoom *hrm = hme->getRoom();
                if (hrm && (hrm->typeId == CRoom_typeId_Prison || hrm->typeId == CRoom_typeId_TortureRoom)) continue;
                if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) e.x, (uint16_t) e.y)) continue;
                // Anti-suicide: don't snap-drop 3 tanks into a huge 5+ Hero pack!
                if (countEnemiesWithin(e.x, e.y, 4, false, false) >= 5) continue;
                int sc = effectiveUnitValue(e.c->typeId, e.level) + e.level * 100;
                if (sc > luredHeroScore) {
                    luredHeroScore = sc;
                    luredHeroIdx = ei;
                }
            }
            if (luredHeroIdx >= 0) {
                const EnemyInfo &hero = enemies[luredHeroIdx];
                const uint8_t *heroWalkDist = computeLocalWalkDist(cp, *tactics, hero.x, hero.y, 4);
                int pinningTanks = 0;
                for (const AllyInfo &a : allies) {
                    if (!a.isBackliner && !a.isScout && !a.inRecovery && a.hpPct >= 45
                        && std::max(std::abs(a.x - hero.x), std::abs(a.y - hero.y)) <= 3) {
                        ++pinningTanks;
                    }
                }
                if (pinningTanks < 3) {
                    int snapDropped = 0;
                    int usedSnapX[3] = {-1, -1, -1}, usedSnapY[3] = {-1, -1, -1};
                    int maxSnap = std::min<int>(3 - pinningTanks, (int) tendancySpeedLeft);
                    for (const AllyInfo &a : allies) {
                        if (snapDropped >= maxSnap || tendancySpeedLeft <= 0) break;
                        if (!a.pickable || a.isBackliner || a.isScout || a.busyEco || a.hpPct < 75) continue;
                        // v30.0 Wave E14-2b: Respect BOTH a.inRecovery AND isWoundedRecoveryActive(cp, a.c)!
                        if (a.inRecovery || isWoundedRecoveryActive(cp, a.c)) {
                            if (!a.inRecovery && (tactics->lastE14RecovHoldLogTick == 0u || tick < tactics->lastE14RecovHoldLogTick
                                                  || (tick - tactics->lastE14RecovHoldLogTick) >= 240u)) {
                                tactics->lastE14RecovHoldLogTick = tick;
                                aiLog("[smart_ai] e14-recov-hold: player=%d tick=%u src=hero-snap-drop tag=%d hp=%d%% [e14-recov-hold]",
                                      (int) myTag, tick, (int) a.c->f0_tagId, a.hpPct);
                            }
                            continue;
                        }
                        if (a.c->isInBattleFlag != 0 || a.c->lastDroppedCounter < 50u
                            || a.c->f0_tagId == slappedMistressTagThisTick
                            || isSlapDropProtected(cp, a.c, 100)) continue;
                        if (a.c->typeId == 7u || a.c->typeId == 12u) continue;
                        if (std::max(std::abs(a.x - hero.x), std::abs(a.y - hero.y)) <= 4) continue;
                        if (wasTagOnCooldown(tactics->sniperDropImmunity, a.c->f0_tagId, tick, 151u)
                            || wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 90u)
                            || wasTagOnCooldown(tactics->roleMicroCooldowns, a.c->f0_tagId, tick, 90u)
                            || wasTagOnCooldown(tactics->arenaCreatureCooldowns, a.c->f0_tagId, tick, 90u)) continue;
                        int bestSX = -1, bestSY = -1, bestSSc = INT32_MIN;
                        for (int dy = -2; dy <= 2; ++dy) {
                            for (int dx = -2; dx <= 2; ++dx) {
                                if (dx == 0 && dy == 0) continue;
                                int sx = hero.x + dx, sy = hero.y + dy;
                                if (!isValidOwnDropTile(a.c, sx, sy)) continue;
                                if (sampleLocalWalkDist(heroWalkDist, hero.x, hero.y, sx, sy) > 4u) continue;
                                if (countEnemiesWithin(sx, sy, 0) > 0) continue;
                                bool alreadyPicked = false;
                                for (int u = 0; u < snapDropped; ++u) {
                                    if (usedSnapX[u] == sx && usedSnapY[u] == sy) { alreadyPicked = true; break; }
                                }
                                int dH = std::abs(sx - heartX) + std::abs(sy - heartY);
                                int sc = dH * 10 - (std::abs(dx) + std::abs(dy)) * 15 - (alreadyPicked ? 120 : 0);
                                if (sc > bestSSc) {
                                    bestSSc = sc;
                                    bestSX = sx;
                                    bestSY = sy;
                                }
                            }
                        }
                        if (bestSX >= 0 && safeMoveCreatureToTile(cp, a.c, (uint16_t) bestSX, (uint16_t) bestSY, "hero-snap-drop")) {
                            if (snapDropped < 3) { usedSnapX[snapDropped] = bestSX; usedSnapY[snapDropped] = bestSY; }
                            tactics->lastCombatMicroTick = tick;
                            tactics->lastHeroSnapDropTick = tick;
                            ++tactics->combatMicroDrops;
                            recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                              tactics->combatMicroCooldownNext, a.c->f0_tagId, tick, true);
                            recordTagCooldown(tactics->sniperDropImmunity,
                                              tactics->sniperDropImmunityNext, a.c->f0_tagId, tick, true);
                            invalidateTickCaches(cp);
                            ++snapDropped;
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] combat-micro: player=%d tick=%u action=hero-snap-drop tag=%d lvl=%d -> (%d,%d) behind Hero(%d,%d)",
                                  (int) myTag, tick, (int) a.c->f0_tagId, a.level, bestSX, bestSY, hero.x, hero.y);
                        }
                    }
                    if (snapDropped > 0) return tendancySpeedLeft;
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // 1.85) v29.0 Block A6-14 (W2): Synchronized Volley Drop!
    // Strictly in mid-defensive ring dHeart in [11..18] (or heartHpPct < 55 so we NEVER
    // compete with heart-corner-cannon!), when >= 2 healthy frontline tanks hold the line
    // against >= 5 clustered enemies: burst-drop up to 3 ranged/casters simultaneously
    // on 150t CD (splitting across 2 adjacent safe tiles if an enemy Bile Demon is in r<=5!).
    // ------------------------------------------------------------------------
    if (tendancySpeedLeft > 0 && enemyCount >= 5
        && (tactics->lastVolleyDropTick == 0u || tick < tactics->lastVolleyDropTick
            || (tick - tactics->lastVolleyDropTick) >= 150u)) {
        // Find densest enemy cluster in dHeart in [11..18] (or any dHeart <= 18 if Heart < 55% HP)
        // v30.0 Wave E16-P0-1: Real Dungeon Heart Crystal HP% SSOT (CObject typeId == 0x0D)!
        int volleyHeartHp = computeOwnHeartHpPercent(cp, *tactics);
        int bestClusterX = -1, bestClusterY = -1, bestClusterCnt = 0;
        for (int ei = 0; ei < enemyCount; ++ei) {
            int dH = std::max(std::abs(enemies[ei].x - heartX), std::abs(enemies[ei].y - heartY));
            if (dH > 18 || (dH < 11 && volleyHeartHp >= 55)) continue;
            int cnt = countEnemiesWithin(enemies[ei].x, enemies[ei].y, 6, false, false);
            if (cnt >= 5 && cnt > bestClusterCnt) {
                bestClusterCnt = cnt;
                bestClusterX = enemies[ei].x;
                bestClusterY = enemies[ei].y;
            }
        }
        if (bestClusterCnt >= 5) {
            int frontTanks = 0;
            for (const AllyInfo &a : allies) {
                if (!a.isBackliner && !a.isScout && !a.inRecovery && a.hpPct >= 45
                    && std::max(std::abs(a.x - bestClusterX), std::abs(a.y - bestClusterY)) <= 6) {
                    ++frontTanks;
                }
            }
            if (frontTanks >= 2) {
                bool bileDemonNear = false;
                for (int ei = 0; ei < enemyCount; ++ei) {
                    if (enemies[ei].c && isBileDemonCreature(enemies[ei].c)
                        && std::max(std::abs(enemies[ei].x - bestClusterX), std::abs(enemies[ei].y - bestClusterY)) <= 5) {
                        bileDemonNear = true;
                        break;
                    }
                }
                // Find up to 2 safe own tiles at range 4..6 behind the tank screen (closer to Heart)
                int vTileX[2] = {-1, -1}, vTileY[2] = {-1, -1}, vTileSc[2] = {INT32_MIN, INT32_MIN};
                int dClustHeart = std::abs(bestClusterX - heartX) + std::abs(bestClusterY - heartY);
                for (int dy = -6; dy <= 6; ++dy) {
                    for (int dx = -6; dx <= 6; ++dx) {
                        int r = std::max(std::abs(dx), std::abs(dy));
                        if (r < 4 || r > 6) continue;
                        int tx = bestClusterX + dx, ty = bestClusterY + dy;
                        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                        dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                        if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag || isSolidOrBlockedTile(cp->world, tx, ty)) continue;
                        if (fightWf && fightWf->sample(tx, ty) > 14u) continue;
                        if (!isTileConnectedToHeart(cp, (uint16_t) tx, (uint16_t) ty)) continue;
                        if (countEnemiesWithin(tx, ty, 3, false, false, fightWf) > 0) continue;
                        if (!hasDirectOpenPath(tx, ty, bestClusterX, bestClusterY)) continue;
                        int dH = std::abs(tx - heartX) + std::abs(ty - heartY);
                        if (dH > dClustHeart + 1) continue;
                        int sc = 200 - std::abs(r - 5) * 20 - dH * 3;
                        if (sc > vTileSc[0]) {
                            vTileSc[1] = vTileSc[0]; vTileX[1] = vTileX[0]; vTileY[1] = vTileY[0];
                            vTileSc[0] = sc; vTileX[0] = tx; vTileY[0] = ty;
                        } else if (sc > vTileSc[1] && (tx != vTileX[0] || ty != vTileY[0])) {
                            vTileSc[1] = sc; vTileX[1] = tx; vTileY[1] = ty;
                        }
                    }
                }
                if (vTileX[0] >= 0) {
                    int volleyDropped = 0;
                    int maxVolley = std::min<int>(3, (int) tendancySpeedLeft);
                    for (const AllyInfo &a : allies) {
                        if (volleyDropped >= maxVolley || tendancySpeedLeft <= 0) break;
                        if (!a.pickable || !a.isBackliner || a.isScout || a.busyEco || a.hpPct < 55) continue;
                        // v30.0 Wave E14-2b: Respect BOTH a.inRecovery AND isWoundedRecoveryActive(cp, a.c)!
                        if (a.inRecovery || isWoundedRecoveryActive(cp, a.c)) {
                            if (!a.inRecovery && (tactics->lastE14RecovHoldLogTick == 0u || tick < tactics->lastE14RecovHoldLogTick
                                                  || (tick - tactics->lastE14RecovHoldLogTick) >= 240u)) {
                                tactics->lastE14RecovHoldLogTick = tick;
                                aiLog("[smart_ai] e14-recov-hold: player=%d tick=%u src=volley-drop tag=%d hp=%d%% [e14-recov-hold]",
                                      (int) myTag, tick, (int) a.c->f0_tagId, a.hpPct);
                            }
                            continue;
                        }
                        if (isProtectedResearcher(cp, a.c)) continue;
                        if (std::max(std::abs(a.x - bestClusterX), std::abs(a.y - bestClusterY)) <= 6) continue;
                        if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 90u)
                            || wasTagOnCooldown(tactics->sniperDropImmunity, a.c->f0_tagId, tick, 151u)
                            || wasTagOnCooldown(tactics->roleMicroCooldowns, a.c->f0_tagId, tick, 90u)
                            || wasRecentlyEvacuated(*tactics, a.c->f0_tagId, tick)) continue;
                        // v30.0 Wave E14-1: Unified Slap-Drop shield (LRU slapProtectCooldowns 80u + speedChangeTimer)
                        if (a.c->f0_tagId == slappedMistressTagThisTick
                            || isSlapDropProtected(cp, a.c, 100)) continue;
                        int slot = (bileDemonNear && (volleyDropped & 1) == 1 && vTileX[1] >= 0) ? 1 : 0;
                        int tx = vTileX[slot], ty = vTileY[slot];
                        if (!isValidOwnDropTile(a.c, tx, ty)) continue;
                        if (safeMoveCreatureToTile(cp, a.c, (uint16_t) tx, (uint16_t) ty, "volley-drop")) {
                            tactics->lastCombatMicroTick = tick;
                            tactics->lastVolleyDropTick = tick;
                            ++tactics->combatMicroDrops;
                            recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                              tactics->combatMicroCooldownNext, a.c->f0_tagId, tick, true);
                            recordTagCooldown(tactics->sniperDropImmunity,
                                              tactics->sniperDropImmunityNext, a.c->f0_tagId, tick, true);
                            invalidateTickCaches(cp);
                            ++volleyDropped;
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] combat-micro: player=%d tick=%u action=volley-drop tag=%d type=%d lvl=%d -> (%d,%d) cluster=%d(%d,%d) split=%d",
                                  (int) myTag, tick, (int) a.c->f0_tagId, (int) a.c->typeId, a.level,
                                  tx, ty, bestClusterCnt, bestClusterX, bestClusterY, bileDemonNear ? 1 : 0);
                        }
                    }
                    if (volleyDropped > 0) return tendancySpeedLeft;
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // MANEUVER 3: TANK SNIPER-DROP ONTO EXPOSED REACHABLE ENEMY BACKLINE / BREACH
    // Strict open-path check prevents 100% of wall-drop loops against sealed Heroes!
    // ------------------------------------------------------------------------
    if (enemyCount > 0 && !heartTankHoldBack) {
        int targetEnemyIdx = -1;
        int bestTargetScore = INT32_MIN;
        for (int i = 0; i < enemyCount; ++i) {
            if (!enemies[i].nearOwnLand) continue;
            // v26.0 Wave 4H-B (#6 P0): NEVER sniper-drop tanks onto an invulnerable Horned Reaper!
            if (isCreatureHornedReaper(cp->world, enemies[i].c)) continue;
            // Must be openly reachable from our dungeon (never behind a closed wall!)
            if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) enemies[i].x, (uint16_t) enemies[i].y)) continue;
            int ourTanksOn = countFriendlyTanksNear(enemies[i].x, enemies[i].y, 2, nullptr);
            // v19.0/v19.5 Synergy modifiers: Anti-Caster focus, Inquisitor own-tile capture,
            // Control-Spell punish burst, VIP Low-HP Execute Finisher, and Split-Front Home Breach Plug!
            int synTgtBonus = 0;
            if (syn.antiCasterFocus >= 50 && enemies[i].role == DropRole::RangedOrMagic) {
                synTgtBonus += 140;
            }
            if (syn.captureModeActive && enemies[i].onOwnTile && enemies[i].hpPct <= 65) {
                synTgtBonus += 135;
            }
            if (controlPunishWindow
                && std::max(std::abs(enemies[i].x - (int) tactics->controlSpellX),
                            std::abs(enemies[i].y - (int) tactics->controlSpellY)) <= 5) {
                synTgtBonus += 160;
            }
            // VIP Low-HP Execute Finisher: jump fleeing Lv3+ enemy before rival Keeper pulls/heals it!
            int execHpCap = (syn.assassinWeight >= 55) ? 45 : 38;
            bool vipExecute = (enemies[i].level >= 3 && enemies[i].hpPct <= execHpCap && enemies[i].isKeeperEnemy);
            if (vipExecute) {
                synTgtBonus += 180 + (syn.assassinWeight >= 55 ? 120 : (syn.guerillaRaidWeight >= 55 || syn.veteranSnowballWeight >= 55 ? 60 : 0));
            }
            // Split-Front Home Breach Plug: if enemy is inside home perimeter while main fight is far away!
            int dEnHeart = std::max(std::abs(enemies[i].x - heartX), std::abs(enemies[i].y - heartY));
            int dFightHeart = std::max(std::abs(fightX - heartX), std::abs(fightY - heartY));
            bool homeBreach = (dEnHeart <= 12 && dFightHeart >= 14 && ourTanksOn < 2);
            if (homeBreach) {
                synTgtBonus += 240;
            }
            // v29.0 A16-37: Sniper-drop STRICTLY enemy RangedOrMagic / Hero Monks (or genuine homeBreach plug)!
            // Eliminates suicide sniper-drops into enemy melee packs (where 40t drop-stun feeds free damage!).
            bool isSniperCasterOrHealer = (enemies[i].role == DropRole::RangedOrMagic
                                           || (enemies[i].c && isHeroMonk(enemies[i].c)));
            if (isSniperCasterOrHealer && ourTanksOn < 2) {
                int sc = 360 + enemies[i].level * 45 - ourTanksOn * 120
                         + (enemies[i].isKeeperEnemy ? 80 : 0) + synTgtBonus;
                if (sc > bestTargetScore) {
                    bestTargetScore = sc;
                    targetEnemyIdx = i;
                }
            } else if (homeBreach && enemies[i].isKeeperEnemy) {
                int sc = 180 + enemies[i].level * 30 + synTgtBonus;
                if (sc > bestTargetScore) {
                    bestTargetScore = sc;
                    targetEnemyIdx = i;
                }
            }
        }

        if (targetEnemyIdx >= 0) {
            const EnemyInfo &tgt = enemies[targetEnemyIdx];
            const AllyInfo *bestTank = nullptr;
            int bestTankScore = INT32_MIN;
            for (const AllyInfo &a : allies) {
                // v29.0 A10-2 + v31.0 Wave E11-3: Raise CrimsonAssassin Mistress HP floor 72% -> 82%,
                // minSnipeDist 4 -> 6, sniperCd 240t -> 330t (450t for ShadowRaider to stop 43.6/slot spam!).
                int mistressHpFloor = (syn.assassinWeight >= 55) ? 82 : 75;
                if (!a.pickable || a.isScout || a.busyEco || a.hpPct < mistressHpFloor) continue;
                if (isWoundedRecoveryActive(cp, a.c)) continue;
                bool healthyMistress = (a.c->typeId == 4 /*Mistress*/ && a.hpPct >= mistressHpFloor);
                if (!healthyMistress && a.hpPct < 75) continue;
                if (a.isBackliner && !healthyMistress) continue;
                if (a.role != DropRole::Melee && !healthyMistress) continue;
                // v27.0 + v29.0 A16-37/38 + v30.0 Wave E14-1: Unified Slap-Drop shield!
                if (a.c->typeId == 7u || a.c->typeId == 12u || a.level < 2) continue;
                if (a.c->f0_tagId == slappedMistressTagThisTick
                    || isSlapDropProtected(cp, a.c, 100)) continue;
                // Don't feed Lv1 goblins to Lv5+ enemies — send real combat tanks!
                if (tgt.level >= 5 && a.level < 3 && !a.isElite) continue;
                if (wasRecentlyEvacuated(*tactics, a.c->f0_tagId, tick)) continue;
                if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, a.c->f0_tagId, tick, 180u)) continue;
                // v26.0 Wave 4H-B (#11): Respect roleMicroCooldowns (300u) in sniper-drop just like proxy-drop
                // so freshly seated Workshop crafters aren't yanked back out into battle!
                if (wasTagOnCooldown(tactics->roleMicroCooldowns,
                                     (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                                     a.c->f0_tagId, tick, 300u)) continue;
                uint32_t sniperCd = (syn.assassinWeight >= 55) ? 330u : 360u;
                if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, sniperCd)) continue;
                int dToTgt = std::max(std::abs(a.x - tgt.x), std::abs(a.y - tgt.y));
                int minSnipeDist = 6;
                if (dToTgt < minSnipeDist) continue;
                if (countEnemiesWithin(a.x, a.y, 1, false, true) > 0) continue;

                int sc = a.level * 60 + a.hpPct + (a.isElite ? 140 : 0)
                         + (syn.assassinWeight >= 55 && healthyMistress ? 140 : 0)
                         + (isBileDemonCreature(a.c) && a.level >= 4 && enemyCount >= 3
                            && (syn.trapKillboxWeight >= 55 || syn.bastionWeight >= 55
                                || syn.siegeWeight >= 55 || syn.pyroWeight >= 55) ? 150 : 0)
                         + std::min(dToTgt, 18) * 5;
                if (sc > bestTankScore) {
                    bestTankScore = sc;
                    bestTank = &a;
                }
            }
            if (bestTank) {
                int dropX = -1, dropY = -1, bestDropScore = INT32_MIN;
                bool guardedSnipeCrowd = false;
                bool isCrimsonAssassinDrop = (syn.assassinWeight >= 55);
                bool isShadowRaiderFragile = (tactics->archetype == PlayerTactics::KeeperArchetype::ShadowRaider
                                              && bestTank->level <= 3);
                int bestSnipeBfs = 0;
                for (int dy = -2; dy <= 2; ++dy) {
                    for (int dx = -2; dx <= 2; ++dx) {
                        int d = std::max(std::abs(dx), std::abs(dy));
                        if (d < 1 || d > 2) continue;
                        int tx = tgt.x + dx;
                        int ty = tgt.y + dy;
                        if (!isValidOwnDropTile(bestTank->c, tx, ty)) continue;
                        // CRITICAL: verify direct open path from drop tile to target (no wall between them!)
                        if (!hasDirectOpenPath(tx, ty, tgt.x, tgt.y)) continue;
                        // v30.0 Wave E18-1: O(1) CachedWalkField guard against cross-rock dead-end pockets!
                        if (!isTileConnectedToHeart(cp, (uint16_t) tx, (uint16_t) ty)) continue;
                        uint8_t snipeBfsFight = fightWf ? fightWf->sample(tx, ty) : PlayerTactics::CachedWalkField::kInf;
                        if (snipeBfsFight > 14u) continue;
                        if (fightWf && fightWf->sample(bestTank->x, bestTank->y) > 18u
                            && fairBoundedLocalWalkDist(cp, visGrid, visW, visH,
                                                        bestTank->x, bestTank->y, tx, ty, 14) > 14) {
                            continue;
                        }
                        if (countEnemiesWithin(tx, ty, 0) > 0) continue;
                        // v29.0 A4-1 (#46/#55): Never sniper-drop a lone tank into a dense Deathball (>=6 enemies)!
                        int localEn4 = countEnemiesWithin(tx, ty, 4, false, false);
                        int localEn2 = countEnemiesWithin(tx, ty, 2, false, false);
                        int localAl3 = countFriendlyTanksNear(tx, ty, 3, bestTank->c);
                        if (localEn4 >= 6 && localAl3 < 3) continue;
                        if (localEn4 >= localAl3 + 3) continue;
                        // v31.0 Wave E11-3: Require localEn2 <= 2 strictly for CrimsonAssassin & fragile ShadowRaider
                        // drops (never nerfing other archetypes' Mistresses/tanks!).
                        if ((isCrimsonAssassinDrop || isShadowRaiderFragile) && localEn2 > 2) {
                            guardedSnipeCrowd = true;
                            continue;
                        }
                        // v29.0 A12-8: Never sniper-drop fragile Lv1 (incl. Mistress!) or Lv2 non-elite into >=3 enemies!
                        if ((bestTank->level == 1 || (bestTank->level == 2 && !bestTank->isElite))
                            && localEn2 >= 3 && localAl3 <= localEn2) continue;
                        int adjEn = countEnemiesWithin(tx, ty, 1, false, true);
                        int sc = (d == 1 ? 180 : 140) - std::max(0, adjEn - 1) * 70;
                        if (sc > bestDropScore) {
                            bestDropScore = sc;
                            dropX = tx;
                            dropY = ty;
                            bestSnipeBfs = snipeBfsFight;
                        }
                    }
                }
                if (dropX < 0 && guardedSnipeCrowd
                    && (tactics->lastE11ArchTuneLogTick == 0u || tick < tactics->lastE11ArchTuneLogTick
                        || (tick - tactics->lastE11ArchTuneLogTick) >= 360u)) {
                    tactics->lastE11ArchTuneLogTick = tick;
                    aiLog("[smart_ai] [e11-arch-tune] player=%d tick=%u tag=%s unit=%d(lv%d,hp%d%%) blocked-crowd-drop",
                          (int) myTag, tick, isCrimsonAssassinDrop ? "crimson-snipe-guard" : "raider-snipe-guard",
                          (int) bestTank->c->typeId, bestTank->level, bestTank->hpPct);
                }
                if (dropX >= 0 && safeMoveCreatureToTile(cp, bestTank->c,
                                                         (uint16_t) dropX, (uint16_t) dropY, "pro-micro-sniper")) {
                    tactics->lastCombatMicroTick = tick;
                    ++tactics->combatMicroDrops;
                    recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                      tactics->combatMicroCooldownNext, bestTank->c->f0_tagId, tick, true);
                    // v29.0 A4-1 (#46) + A10-2: Template overload (32 slots), 120t immunity while hp > 32%!
                    recordTagCooldown(tactics->sniperDropImmunity,
                                      tactics->sniperDropImmunityNext, bestTank->c->f0_tagId, tick, true);
                    invalidateTickCaches(cp);
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] combat-micro: player=%d tick=%u action=sniper-drop tag=%d type=%d lvl=%d hp=%d%% -> (%d,%d) vs enemy(%s lv%d at %d,%d) bfs=%d",
                          (int) myTag, tick, (int) bestTank->c->f0_tagId, (int) bestTank->c->typeId,
                          bestTank->level, bestTank->hpPct, dropX, dropY,
                          dropRoleName(tgt.role), tgt.level, tgt.x, tgt.y, bestSnipeBfs);
                    return tendancySpeedLeft;
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // MANEUVER 3B (v27.0): PRO IMP-DECOY ON ENEMY RANGED/CASTER CLUSTER
    // Strictly gated to avoid Imp/mana bleeding: requires surplus Imps (>=9) & mana >= 45%
    // (or heartInDanger with >=5 Imps), uses ONLY cheap Lv1-2 Imps (never Lv4 Teleport Imps!),
    // 180t cooldown, and targets >=2 enemy casters with 0 friendly tanks on top of them!
    // ------------------------------------------------------------------------
    if (enemyCount >= 2 && !heartTankHoldBack && tendancySpeedLeft > 0
        && (tactics->lastImpDecoyTick == 0u || tick < tactics->lastImpDecoyTick
            || (tick - tactics->lastImpDecoyTick) >= 180u)) {
        int curImpCntD = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
        int curManaPctD = (cp->cplayer->maxMana > 0)
                          ? (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) : 0;
        int recentImpLossesD = (tactics->impLossWindowStartTick != 0u && tick >= tactics->impLossWindowStartTick
                                && (tick - tactics->impLossWindowStartTick) <= 300u)
                               ? tactics->impLossWindowCount : 0;
        // v29.0 A15-9 (P0 #6): Never throw our last 5 Imps into 4-9 casters on 1-4% mana or during meatgrinder!
        bool impDecoyAffordable = (curImpCntD >= 9 && curManaPctD >= 45 && recentImpLossesD < 2)
                                  || (tactics->situation.heartInDanger && curImpCntD >= 7
                                      && curManaPctD >= 15 && recentImpLossesD < 2);
        if (impDecoyAffordable) {
            int bestCasterIdx = -1;
            int bestCasterCluster = 0;
            for (int i = 0; i < enemyCount; ++i) {
                if (!enemies[i].isKeeperEnemy || enemies[i].role != DropRole::RangedOrMagic) continue;
                if (!enemies[i].nearOwnLand) continue;
                if (isCreatureHornedReaper(cp->world, enemies[i].c)) continue;
                if (countFriendlyTanksNear(enemies[i].x, enemies[i].y, 2, nullptr) > 0) continue;
                // Must be actively threatening a real friendly force (at least 4 friendly fighters within r<=6)
                int alliesInFire = 0;
                for (const AllyInfo &a : allies) {
                    if (!a.isScout && !a.inRecovery && std::max(std::abs(a.x - enemies[i].x), std::abs(a.y - enemies[i].y)) <= 6) {
                        ++alliesInFire;
                    }
                }
                if (alliesInFire < 4) continue;
                int casterCluster = 0;
                for (int j = 0; j < enemyCount; ++j) {
                    if (enemies[j].role == DropRole::RangedOrMagic
                        && std::max(std::abs(enemies[j].x - enemies[i].x), std::abs(enemies[j].y - enemies[i].y)) <= 2) {
                        ++casterCluster;
                    }
                }
                if (casterCluster >= 2 && casterCluster > bestCasterCluster) {
                    bestCasterCluster = casterCluster;
                    bestCasterIdx = i;
                }
            }
            if (bestCasterIdx >= 0) {
                const EnemyInfo &ctgt = enemies[bestCasterIdx];
                // Pick ONLY a cheap Lv 1-2 healthy non-carrying Imp (never sacrifice Lv 3-4+ Teleport Imps!)
                dk2::CCreature *decoyImp = nullptr;
                int bestImpLvl = 99;
                forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
                    if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || ic->level > 2) return true;
                    if (!ic->_belongsTo((int16_t) myTag) || cp->cplayer->hasThingInHand(ic->f0_tagId)) return true;
                    if (ic->carryingId != 0 || ic->draggingId != 0 || ic->isInBattleFlag != 0) return true;
                    if ((ic->stateFlags & 0x00200001u) != 0 || isUnconsciousBody(ic)
                        || ic->cstate.currentStateId == 0x4C
                        || ic->cstate.currentStateId == 51 || ic->cstate.currentStateId == 52) return true;
                    if (isSlapDropProtected(cp, ic, 100)) return true;
                    if (creatureHealthPercent(ic) < 75) return true;
                    if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, ic->f0_tagId, tick, 120u)
                        || wasRecentlyImpMoved(*tactics, ic->f0_tagId, tick, patch::smart_ai::impEvacuateWorkerCooldown())) return true;
                    if ((int) ic->level < bestImpLvl) {
                        bestImpLvl = (int) ic->level;
                        decoyImp = ic;
                    }
                    return true;
                });
                if (decoyImp) {
                    int dropX = -1, dropY = -1;
                    for (int r = 0; r <= 1 && dropX < 0; ++r) {
                        for (int dy = -r; dy <= r && dropX < 0; ++dy) {
                            for (int dx = -r; dx <= r; ++dx) {
                                int tx = ctgt.x + dx, ty = ctgt.y + dy;
                                if (!isValidOwnDropTile(decoyImp, tx, ty)) continue;
                                if (!hasDirectOpenPath(tx, ty, ctgt.x, ctgt.y)) continue;
                                dropX = tx;
                                dropY = ty;
                                break;
                            }
                        }
                    }
                    if (dropX >= 0 && safeMoveCreatureToTile(cp, decoyImp, (uint16_t) dropX, (uint16_t) dropY, "imp-caster-decoy")) {
                        tactics->lastImpDecoyTick = tick;
                        tactics->lastImpDecoyTag = decoyImp->f0_tagId;
                        tactics->lastImpDecoyProtectUntil = tick + 120u;
                        tactics->lastCombatMicroTick = tick;
                        // Audit Fix (4.1) + v29.0 Stage 0 (#23): Sync both selfPreserveCooldowns and rememberImpMove!
                        recordTagCooldown(tactics->selfPreserveCooldowns, 32,
                                          tactics->selfPreserveCooldownNext, decoyImp->f0_tagId, tick, true);
                        rememberImpMove(*tactics, decoyImp->f0_tagId, tick, true, 120);
                        invalidateTickCaches(cp);
                        --tendancySpeedLeft;
                        aiLog("[smart_ai] combat-micro: player=%d tick=%u action=imp-caster-decoy tag=%d lvl=%d -> (%d,%d) distracting %d enemy casters (imps=%d mana=%d%%)",
                              (int) myTag, tick, (int) decoyImp->f0_tagId, (int) decoyImp->level,
                              dropX, dropY, bestCasterCluster, curImpCntD, curManaPctD);
                        if (tendancySpeedLeft <= 0) return 0;
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // MANEUVER 4 & 5: DISCIPLINED FRONTLINE PROXY HAND-DROP & HEALED VETERAN RE-ENGAGE
    // v17.0c: Fire ONLY when visible enemies are actually engaged (enemyCount > 0) OR during the
    // initial 150-tick surge of a fresh CTA push (kills empty-CTA drop churn on closed/water maps!).
    // ------------------------------------------------------------------------
    bool freshCtaSurge = ctaActive && tactics->fairCtaStartTick >= 0
                         && (int) tick >= tactics->fairCtaStartTick
                         && ((int) tick - tactics->fairCtaStartTick) <= 150;
    // v28.0 Phase A (A3): Never yank defenders 22 tiles away from our Heart when enemies are attacking Heart (r<=10)!
    bool heartSiegeBlocksFarProxy = (tactics->situation.heartInDanger
                                     || countEnemiesWithin(heartX, heartY, 10, false, false) > 0)
                                    && std::max(std::abs(fightX - heartX), std::abs(fightY - heartY)) > 12;
    if (!heartTankHoldBack && !heartSiegeBlocksFarProxy
        && ((enemyCount > 0 && (inCombat || ctaActive)) || freshCtaSurge)) {
        // v30.0 Wave E9-2 (Proportional Threat Escalation SSOT): During non-CTA minor border skirmishes
        // (1-2 weak enemies, <25% ownPower, dHeart>10, heart=100%, not Possessed/Reaper/Boss/Lv7+),
        // cap local defenders around fightX,fightY at max(3, enemyCount*2+1) instead of dumping whole army!
        int minorProxyRemainingCap = 99;
        if (!ctaActive && !tactics->situation.heartInDanger) {
            LocalThreatReport proxyThreat = assessLocalThreatTier(cp, *tactics, visGrid, visW, visH, fightX, fightY, 9);
            if (!proxyThreat.isMajorThreat) {
                int minorCapAllies = std::max(4, proxyThreat.enemyCount * 2 + 2);
                minorProxyRemainingCap = std::max(0, minorCapAllies - proxyThreat.ownHealthyNear);
                if (minorProxyRemainingCap <= 0) {
                    if (tactics->lastMinorProxyCapLogTick == 0u || tick < tactics->lastMinorProxyCapLogTick
                        || (tick - tactics->lastMinorProxyCapLogTick) >= 240u) {
                        tactics->lastMinorProxyCapLogTick = tick;
                        aiLog("[smart_ai] combat-micro: player=%d tick=%u action=minor-proxy-cap "
                              "at=(%d,%d) visEn=%d enPwr=%d ownNear=%d cap=%d [e9-minor-proxy-cap]",
                              (int) myTag, tick, fightX, fightY, proxyThreat.enemyCount,
                              proxyThreat.enemyPower, proxyThreat.ownHealthyNear, minorCapAllies);
                    }
                }
            }
        }
        struct StragCand {
            const AllyInfo *ally = nullptr;
            int score = INT32_MIN;
        };
        std::vector<StragCand> stragCands;
        if (minorProxyRemainingCap > 0) {
        stragCands.reserve(16);
        for (const AllyInfo &a : allies) {
            if (!a.pickable || a.isScout || a.busyEco || a.inRecovery || a.hpPct < 75) continue;
            // v18.3 cleanup: Zero ping-pong! Respect recent evacuation, role-micro (Library/Workshop),
            // arena dispatch, and keep Warlocks researching until Heal is unlocked!
            if (wasRecentlyEvacuated(*tactics, a.c->f0_tagId, tick)) continue;
            if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, a.c->f0_tagId, tick, 300u)) continue;
            if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 420u)) continue;
            if (wasTagOnCooldown(tactics->roleMicroCooldowns,
                                 (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                                 a.c->f0_tagId, tick, 300u)) continue;
            if (wasTagOnCooldown(tactics->arenaCreatureCooldowns,
                                 (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                                 a.c->f0_tagId, tick, 180u)) continue;
            // v30.0 Wave E10a + E14-1: Unified Slap-Drop shield (LRU slapProtectCooldowns 80u + speedChangeTimer)!
            if (a.c->f0_tagId == slappedMistressTagThisTick
                || isSlapDropProtected(cp, a.c, 100)) continue;
            if ((a.c->typeId == 5 /*Warlock*/ || a.c->typeId == 34 /*Almeric*/)
                && isSpellPendingResearch(cp, kSpellHeal)) continue;
            if (countEnemiesWithin(a.x, a.y, 2, false, true) > 0) continue;

            int dFight = std::max(std::abs(a.x - fightX), std::abs(a.y - fightY));
            // Only proxy-drop real combat strength (lv >= 2 or elite) when far from frontline!
            // v25.0b + v26.0 (#19) + v30.0 E3-3 (BUG-S3-02): Unified researcher & Workshop crafter guards!
            if (isProtectedResearcher(cp, a.c) || isProtectedWorkshopCrafter(cp, a.c)) {
                continue;
            }
            // v22.3/v22.6: Slow Bile Demons & Giants qualify for hand-drop even from dFight >= 9!
            bool isBile = isBileDemonCreature(a.c);
            bool isGiant = (a.c->typeId == 15);
            int minProxyDist = (isBile || isGiant) ? 9 : 14;
            // v27.0: Never waste proxy-drop hand actions on Goblins(7) or Fireflies(12)!
            if (a.c->typeId == 7u || a.c->typeId == 12u) continue;
            // v26.0 Wave 4G (#53): Never feed Lv 1 backliners (Warlocks/DarkElves) into frontline proxy-drop!
            if (a.level < 2 && a.isBackliner && !tactics->situation.heartInDanger) continue;
            if (a.hpPct < 75 || dFight < minProxyDist || (a.level < 2 && !a.isElite && !isBile && !isGiant)) continue;
            int sc = (a.role == DropRole::Melee ? 190 : 150) + a.level * 50 + dFight * 4;
            // v22.6 Converted Hero Virtuoso Drops: Bosses/Knights/Giants spearhead frontline, Monks heal behind!
            if (isHeroBossCreature(a.c)) {
                sc += 240;
            } else if (isGiant) {
                sc += 200;
            } else if (a.c->typeId == 13 /*Knight*/) {
                sc += 160;
            } else if (isHeroMonk(a.c)) {
                sc += 170;
            } else if (isHeroWizard(a.c) || a.c->typeId == 17 /*Elf*/ || a.c->typeId == 20 /*Fairy*/
                       || a.c->typeId == 45 /*Maiden*/) {
                sc += 120;
            }
            // v22.3 Bile Demon Gas-Cloud Vanguard Drop: erase slow speed by dropping Lv4+ Bile Demons FIRST
            // straight into frontline chokes / killboxes / enemy melee blobs!
            if (isBile && (syn.trapKillboxWeight >= 55 || syn.bastionWeight >= 55
                           || syn.siegeWeight >= 55 || syn.pyroWeight >= 55
                           || syn.tycoonWeight >= 55 || syn.veteranSnowballWeight >= 55)) {
                int frontTanks = countFriendlyTanksNear(fightX, fightY, 5, nullptr);
                if (frontTanks < 3 || enemyCount >= 3) {
                    sc += (a.level >= 4) ? 220 : 130;
                }
            }
            // v19.0/v21.0 Wave-Sync Blitz & NecroLord Undead Vanguard:
            // drop frontline tanks (or disposable Skeletons for NecroLord) FIRST, then ranged/Vampires behind!
            if (isDarkAngelCreature(a.c)) {
                sc += 180;
            }
            if (syn.necroWeight >= 55 && a.c->typeId == 9 /*Skeleton*/) {
                sc += 110;
            }
            if (syn.tempoBlitzWeight >= 55 || syn.siegeWeight >= 55) {
                int frontTanks = countFriendlyTanksNear(fightX, fightY, 5, nullptr);
                if (frontTanks < 3 && a.role == DropRole::Melee) sc += 95;
                else if (frontTanks >= 3 && a.role == DropRole::RangedOrMagic) sc += 75;
            }
            stragCands.push_back({&a, sc});
        }
        }

        if (!stragCands.empty()) {
            std::sort(stragCands.begin(), stragCands.end(),
                      [](const StragCand &a, const StragCand &b) { return a.score > b.score; });
            // v26.0 (#11 + Stage 1 #6 + Wave 4D Consolidation): Coordinated wave proxy-drop (2-3 units)
            // with droppedX/Y[] anti-stacking AND unified O(1) cached isTileConnectedToHeart() (-40 lines,
            // exact tol=0 & guaranteed Heart connectivity across bridges/doors!).
            int waveCap = (enemyCount >= 8 && tendancySpeedLeft >= 3) ? 3
                          : ((enemyCount >= 5 && tendancySpeedLeft >= 2) ? 2 : 1);
            waveCap = std::min(waveCap, minorProxyRemainingCap);
            int droppedInWave = 0;
            int droppedX[3] = {-1, -1, -1};
            int droppedY[3] = {-1, -1, -1};
            int bestPX = -1, bestPY = -1;
            // v28.0 Phase A (A1) + v30.0 Wave E18-1: Use O(1) cached fightWf (R=24) & ctaWf (R=64) hoisted
            // OUTSIDE stragCands loop — 0 per-unit BFS rebuilds!
            bool frontierRelayChecked = false;
            bool frontierRelayAvail = false;
            int frRelayX = -1, frRelayY = -1, frRelayWd = 0;
            const PlayerTactics::CachedWalkField *relayCtaWf = nullptr;

            for (size_t ci = 0; ci < stragCands.size() && droppedInWave < waveCap && tendancySpeedLeft > 0; ++ci) {
                const AllyInfo *straggler = stragCands[ci].ally;
                int curDist = std::max(std::abs(straggler->x - fightX), std::abs(straggler->y - fightY));
                int wantMinD = (straggler->role == DropRole::RangedOrMagic) ? 3 : 2;
                int wantMaxD = (straggler->role == DropRole::RangedOrMagic) ? 9 : 8;
                int candPX = -1, candPY = -1, bestPScore = INT32_MIN;
                bool usedFrontierRelay = false;

                for (int dy = -wantMaxD; dy <= wantMaxD; ++dy) {
                    for (int dx = -wantMaxD; dx <= wantMaxD; ++dx) {
                        int d = std::max(std::abs(dx), std::abs(dy));
                        if (d < wantMinD || d > wantMaxD) continue;
                        if (curDist - d < 10) continue;  // must genuinely save >= 10 tiles!
                        int tx = fightX + dx;
                        int ty = fightY + dy;
                        if (tx < 1 || ty < 1 || tx >= mapW - 1 || ty >= mapH - 1) continue;
                        uint8_t wd = fightWf ? fightWf->sample(tx, ty) : PlayerTactics::CachedWalkField::kInf;
                        if (wd > 12u) continue;
                        if (!isValidOwnDropTile(straggler->c, tx, ty)) continue;
                        if (countEnemiesWithin(tx, ty, 0, false, false, fightWf) > 0) continue;
                        if (straggler->role == DropRole::RangedOrMagic && countEnemiesWithin(tx, ty, 1, false, false, fightWf) > 0) continue;
                        // v17.2 Self-Play Audit Fix + v29.0 A11-8: openOnly=false so enemies around corner walls count!
                        int localEn3 = countEnemiesWithin(tx, ty, 3, false, false, fightWf);
                        int localWaveNear3 = 0;
                        for (int wi = 0; wi < droppedInWave; ++wi) {
                            if (std::max(std::abs(droppedX[wi] - tx), std::abs(droppedY[wi] - ty)) <= 3) {
                                ++localWaveNear3;
                            }
                        }
                        int localAl3 = countFriendlyTanksNear(tx, ty, 3, straggler->c) + localWaveNear3;
                        if (localEn3 >= localAl3 + 3) continue;
                        // v28.0 Phase F9 (#49c) + v29.0 A12-8: Never proxy-drop Lv1 (even Mistress!) into >=3 enemies,
                        // and keep Lv2 non-elite outnumbered guard!
                        int localEn2 = countEnemiesWithin(tx, ty, 2, false, false, fightWf);
                        if (straggler->level == 1 && localEn2 >= 3 && localAl3 <= localEn2) continue;
                        if (straggler->level <= 2 && !straggler->isElite && localEn3 >= 2 && localAl3 < localEn3) continue;
                        // O(1) cached Heart-connectivity check (exact tol=0, bridges passable, never drops into isolated pocket!)
                        if (!isTileConnectedToHeart(cp, (uint16_t) tx, (uint16_t) ty)) continue;

                        // v18.3 + Stage 1 #6: Spread wave drops cleanly — forbid exact duplicate tile & include prior wave units!
                        bool exactWaveDup = false;
                        int crowdAllies = 0;
                        for (int wi = 0; wi < droppedInWave; ++wi) {
                            if (droppedX[wi] == tx && droppedY[wi] == ty) { exactWaveDup = true; break; }
                            if (std::max(std::abs(droppedX[wi] - tx), std::abs(droppedY[wi] - ty)) <= 1) ++crowdAllies;
                        }
                        if (exactWaveDup) continue;
                        for (const AllyInfo &o : allies) {
                            if (std::max(std::abs(o.x - tx), std::abs(o.y - ty)) <= 1) ++crowdAllies;
                        }
                        if (crowdAllies >= 4) continue;
                        int sc = (20 - (int) wd) * 40 - countEnemiesWithin(tx, ty, 1, false, true, fightWf) * 65 - crowdAllies * 35;
                        // v19.0 Trap-Killbox Anchor & Control-Spell Punish Drop synergy
                        if (syn.trapKillboxWeight >= 45 && ownFortCount > 0) {
                            int forts = countOwnFortsBehindLine(tx, ty, 3);
                            if (forts > 0) sc += std::min(forts, 2) * 85;
                        }
                        if (controlPunishWindow
                            && std::max(std::abs(tx - (int) tactics->controlSpellX),
                                        std::abs(ty - (int) tactics->controlSpellY)) <= 5) {
                            sc += 110;
                        }
                        if (sc > bestPScore) {
                            bestPScore = sc;
                            candPX = tx;
                            candPY = ty;
                        }
                    }
                }

                // v31.0 Wave E10a-3 + v30.0 Wave E18-1: Deep-frontier relay using O(1) cached ensureCtaWalkField!
                if (candPX < 0 && curDist >= 22) {
                    if (!frontierRelayChecked) {
                        frontierRelayChecked = true;
                        frontierRelayAvail = findFurthestSafeOwnFrontierTileToward(
                            cp, *tactics, visGrid, visW, visH, fightX, fightY, 72,
                            frRelayX, frRelayY, frRelayWd);
                        if (frontierRelayAvail && frRelayX >= 0) {
                            relayCtaWf = ensureCtaWalkField(cp, *tactics, visGrid, visW, visH, fightX, fightY);
                        }
                    }
                    if (frontierRelayAvail && frRelayX >= 0) {
                        auto relayWalkDist = [&](int qx, int qy) -> int {
                            if (!relayCtaWf) return 0xFFFF;
                            uint8_t d = relayCtaWf->sample(qx, qy);
                            return (d == PlayerTactics::CachedWalkField::kInf) ? 0xFFFF : (int) d;
                        };
                        bool slowRelay = isBileDemonCreature(straggler->c) || (straggler->c->typeId == 15u /*Giant*/);
                        int minRelaySave = slowRelay ? 12 : 16;
                        int curWalkF = relayWalkDist(straggler->x, straggler->y);
                        if (curWalkF >= 0xFFFF) curWalkF = std::max(73, curDist);
                        int stageWalkF = relayWalkDist(frRelayX, frRelayY);
                        if (stageWalkF >= 0xFFFF) stageWalkF = frRelayWd;
                        int dToStageF = std::max(std::abs(straggler->x - frRelayX), std::abs(straggler->y - frRelayY));
                        if ((curWalkF - stageWalkF) >= minRelaySave && dToStageF >= 14) {
                            for (int r = 0; r <= 3 && candPX < 0; ++r) {
                                for (int oy = -r; oy <= r && candPX < 0; ++oy) {
                                    for (int ox = -r; ox <= r && candPX < 0; ++ox) {
                                        if (std::max(std::abs(ox), std::abs(oy)) != r) continue;
                                        int tx = frRelayX + ox;
                                        int ty = frRelayY + oy;
                                        if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) continue;
                                        if (!isValidOwnDropTile(straggler->c, tx, ty)) continue;
                                        if (isTileInCombatPitRoom(cp->world, tx, ty)) continue;
                                        if (!isTileConnectedToHeart(cp, (uint16_t) tx, (uint16_t) ty)) continue;
                                        if (countEnemiesWithin(tx, ty, 3, false, false) > 0) continue;
                                        if (isVisibleEnemyReaperNear(cp, visGrid, visW, visH, tx, ty, 8)) continue;
                                        int dropWalkF = relayWalkDist(tx, ty);
                                        if (dropWalkF >= 0xFFFF || (curWalkF - dropWalkF) < (minRelaySave - 2)) continue;
                                        bool exactWaveDup = false;
                                        int crowdAllies = 0;
                                        for (int wi = 0; wi < droppedInWave; ++wi) {
                                            if (droppedX[wi] == tx && droppedY[wi] == ty) { exactWaveDup = true; break; }
                                            if (std::max(std::abs(droppedX[wi] - tx), std::abs(droppedY[wi] - ty)) <= 1) ++crowdAllies;
                                        }
                                        if (exactWaveDup) continue;
                                        for (const AllyInfo &o : allies) {
                                            if (std::max(std::abs(o.x - tx), std::abs(o.y - ty)) <= 1) ++crowdAllies;
                                        }
                                        if (crowdAllies >= 4) continue;
                                        candPX = tx;
                                        candPY = ty;
                                        usedFrontierRelay = true;
                                    }
                                }
                            }
                        }
                    }
                }

                if (candPX >= 0 && safeMoveCreatureToTile(cp, straggler->c,
                                                          (uint16_t) candPX, (uint16_t) candPY,
                                                          "pro-micro-proxy")) {
                    tactics->lastCombatMicroTick = tick;
                    ++tactics->combatMicroDrops;
                    recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                      tactics->combatMicroCooldownNext, straggler->c->f0_tagId, tick, true);
                    recordTagCooldown(tactics->sniperDropImmunity,
                                      tactics->sniperDropImmunityNext, straggler->c->f0_tagId, tick, true);
                    invalidateTickCaches(cp);
                    --tendancySpeedLeft;
                    if (droppedInWave < 3) {
                        droppedX[droppedInWave] = candPX;
                        droppedY[droppedInWave] = candPY;
                    }
                    ++droppedInWave;
                    bestPX = candPX;
                    bestPY = candPY;
                    aiLog("[smart_ai] combat-micro: player=%d tick=%u action=proxy-drop tag=%d type=%d lvl=%d hp=%d%% (%d,%d)->(%d,%d) savedDist=%d%s",
                          (int) myTag, tick,
                          (int) straggler->c->f0_tagId, (int) straggler->c->typeId,
                          straggler->level, straggler->hpPct, straggler->x, straggler->y,
                          candPX, candPY, curDist - std::max(std::abs(candPX - fightX), std::abs(candPY - fightY)),
                          usedFrontierRelay ? " [frontier-relay]" : "");
                }
            }

            if (droppedInWave > 0 && bestPX >= 0) {

                // v18.1 "Shadow Tactician" (Biervampir signature!): Forward 2x2 Proxy Hatchery near frontline!
                // When our forward staging tile is >= 20 tiles from Heart, gold >= 8,500 & area is safe,
                // build a tiny 2x2 Hatchery (4 slabs) right at the front so pulled-out fighters heal in 3s!
                int dProxyHeart = std::max(std::abs(bestPX - heartX), std::abs(bestPY - heartY));
                // v28.0 Phase F4: Build forward Proxy Hatchery earlier (dist>=14, gold>=4500, CD 900t)
                // and support narrow corridor 1x2/2x1 fallback when a 2x2 square doesn't fit in a tight passage!
                int minProxyDist = 14;
                int minProxyGold = 4500;
                if (dProxyHeart >= minProxyDist && cp->cplayer->money >= minProxyGold
                    && tactics->proxyHatcheriesBuilt < 2
                    && !tactics->situation.heartInDanger
                    && (tactics->lastProxyHatcheryTick == 0u || tick < tactics->lastProxyHatcheryTick
                        || (tick - tactics->lastProxyHatcheryTick) >= 900u)
                    && countEnemiesWithin(bestPX, bestPY, 3, false, true) == 0) {
                    bool nearHatchExists = false;
                    uint16_t rTag = cp->cplayer->roomList;
                    for (int rg = 0; rg < 128 && isValidRoomTag(rTag); ++rg) {
                        dk2::CRoom *rm = (dk2::CRoom *) getSceneObjectSafe(rTag);
                        if (!rm) break;
                        uint16_t nextR = rm->playerRoomListNodeY;
                        if (!rm->destroyed && rm->typeId == kRoomHatchery) {
                            int rx = (int) rm->centrePos.x;
                            int ry = (int) rm->centrePos.y;
                            if (std::max(std::abs(rx - bestPX), std::abs(ry - bestPY)) <= 12) {
                                nearHatchExists = true;
                                break;
                            }
                        }
                        if (nextR == rTag) break;
                        rTag = nextR;
                    }
                    if (!nearHatchExists) {
                        auto isOwnEmptyHatchFloor = [&](int tx, int ty) -> bool {
                            if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) return false;
                            dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                            if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag
                                || (me->_roomIdFFF & 0x0FFFu) != 0 || me->sub_454110()) return false;
                            dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                            return isTerrainWalkableFloor(td);
                        };
                        int hx0 = -1, hy0 = -1, hw = 2, hh = 2;
                        // v28.0 Phase F6: Prefer roomy 3x2 / 2x3 / 2x2 (4-6 slabs so chickens spawn fast for big
                        // frontline armies!), fallback 3x1 / 1x3 in narrow hallways (never useless 2-slab 2x1!).
                        static const int kShapes[5][2] = {{3, 2}, {2, 3}, {2, 2}, {3, 1}, {1, 3}};
                        for (int si = 0; si < 5 && hx0 < 0; ++si) {
                            int sw = kShapes[si][0], sh = kShapes[si][1];
                            for (int oy = -4; oy <= 3 && hx0 < 0; ++oy) {
                                for (int ox = -4; ox <= 3 && hx0 < 0; ++ox) {
                                    bool okShape = true;
                                    for (int dy = 0; dy < sh && okShape; ++dy) {
                                        for (int dx = 0; dx < sw; ++dx) {
                                            if (!isOwnEmptyHatchFloor(bestPX + ox + dx, bestPY + oy + dy)) {
                                                okShape = false;
                                                break;
                                            }
                                        }
                                    }
                                    if (okShape) { hx0 = bestPX + ox; hy0 = bestPY + oy; hw = sw; hh = sh; }
                                }
                            }
                        }
                        if (hx0 >= 0) {
                            int built = 0;
                            for (int dy = 0; dy < hh; ++dy) {
                                for (int dx = 0; dx < hw; ++dx) {
                                    if (cp->cplayer->fun_4C5B40((uint32_t) (hx0 + dx), (uint32_t) (hy0 + dy),
                                                                kRoomHatchery, 0, 0)) {
                                        ++built;
                                    }
                                }
                            }
                            if (built > 0) {
                                tactics->lastProxyHatcheryTick = tick;
                                ++tactics->proxyHatcheriesBuilt;
                                invalidateTickCaches(cp);
                                aiLog("[smart_ai] proxy-hatchery: player=%d tick=%u built forward %dx%d Hatchery (%d slabs) at (%d,%d) distHeart=%d",
                                      (int) myTag, tick, hw, hh, built, hx0, hy0, dProxyHeart);
                            }
                        }
                    }
                }
                return tendancySpeedLeft;
            }
        }
    }

    // ------------------------------------------------------------------------
    // v18.1 "Shadow Tactician": COMBAT IMP ROOM RAID (Biervampir video #2!)
    // While armies clash, drop 1 spare healthy Imp (preferring Lv4 Teleport Imp!) right beside an
    // undefended fair-visible enemy Portal / Lair / Treasury / Hatchery touching our territory!
    // ------------------------------------------------------------------------
    // v29.0 A6-9 + A6-13 + A10-5: Forbid risky imp-room-raid when imps <= 6 on ALL maps (incl. 2P!) OR under Anti-Sandwich!
    int raidImpCnt = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
    bool ffaProtectLowImps = (raidImpCnt <= 6);
    if (!ffaProtectLowImps && countLivingHostileKeepers(cp) >= 2) {
        int ra = 0;
        for (int ai = 0; ai < 16; ++ai) {
            uint32_t rt = tactics->recentAttackerTick[ai];
            if (rt > 0u && tick >= rt && (tick - rt) <= 600u) ++ra;
        }
        ffaProtectLowImps = (ra >= 2);
    }
    uint32_t impRaidCd = (syn.siegeWeight >= 55) ? 100u : ((syn.guerillaRaidWeight >= 55) ? 110u : 180u);
    if (!ffaProtectLowImps && !isPeaceTruceActive(tick) && tendancySpeedLeft > 0 && enemyCount >= 1 && !tactics->situation.heartInDanger
        && (tactics->lastImpRaidTick == 0u || tick < tactics->lastImpRaidTick
            || (tick - tactics->lastImpRaidTick) >= impRaidCd)) {
        int raidDropX = -1, raidDropY = -1;
        uint8_t raidRoomType = 0;
        int bestRaidScore = INT32_MIN;
        int plGuardM2 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardM2 < 32; ++plGuardM2) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextPTag = other->nextIdx;
            if (nextPTag == pTag) break;
            pTag = nextPTag;
            if (other == cp->cplayer || other->status != 0) continue;
            if (other->f0_tagId == dk2::g_goodPlayerId || other->f0_tagId == dk2::g_neutralPlayerId) continue;
            if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
            uint16_t rTag = other->roomList;
            for (int rg = 0; rg < 64 && isValidRoomTag(rTag); ++rg) {
                dk2::CRoom *rm = (dk2::CRoom *) getSceneObjectSafe(rTag);
                if (!rm) break;
                uint16_t nextR = rm->playerRoomListNodeY;
                uint8_t rt = rm->typeId;
                // v18.2 fix: CRoom_typeId_Entrance (3) is the real Portal CRoom ID (12 is TortureRoom!)
                if (!rm->destroyed && (rt == CRoom_typeId_Entrance || rt == kRoomLair
                                       || rt == kRoomTreasury || rt == kRoomHatchery || rt == kRoomTorture)) {
                    int rx = (int) rm->centrePos.x;
                    int ry = (int) rm->centrePos.y;
                    if (isGridCellVisible(visGrid, visW, visH, rx, ry)
                        && countEnemiesWithin(rx, ry, 3, false, true) == 0) {
                        int baseVal = (rt == CRoom_typeId_Entrance) ? 450
                                      : (rt == kRoomLair ? 320
                                         : (rt == kRoomTreasury ? 270
                                            : (rt == kRoomTorture ? 250 : 220)));
                        // Skip if one of our Imps is already claiming right next to this room!
                        bool impAlreadyOnRoom = false;
                        forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
                            if (!ic || !isWorker(ic) || ic->f3C_health <= 0) return true;
                            int ix = (int) (ic->f16_pos.x >> 12), iy = (int) (ic->f16_pos.y >> 12);
                            if (std::max(std::abs(ix - rx), std::abs(iy - ry)) <= 4) {
                                impAlreadyOnRoom = true;
                                return false;
                            }
                            return true;
                        });
                        if (impAlreadyOnRoom) {
                            if (nextR == rTag) break;
                            rTag = nextR;
                            continue;
                        }
                        // Look for our own valid drop tile within 3 tiles of this undefended enemy room!
                        for (int dy = -3; dy <= 3; ++dy) {
                            for (int dx = -3; dx <= 3; ++dx) {
                                int tx = rx + dx, ty = ry + dy;
                                if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) continue;
                                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                                if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag || me->sub_454110()) continue;
                                dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                                if (!isTerrainWalkableFloor(td)) continue;
                                if (!hasDirectOpenPath(tx, ty, rx, ry)) continue;
                                int sc = baseVal - (std::abs(dx) + std::abs(dy)) * 30;
                                if (sc > bestRaidScore) {
                                    bestRaidScore = sc;
                                    raidDropX = tx;
                                    raidDropY = ty;
                                    raidRoomType = rt;
                                }
                            }
                        }
                    }
                }
                if (nextR == rTag) break;
                rTag = nextR;
            }
        }
        if (raidDropX >= 0) {
            int livingImps = 0;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
                if (ic && isWorker(ic) && ic->f3C_health > 0) ++livingImps;
                return true;
            });
            dk2::CCreature *raidImp = nullptr;
            int bestImpScore = INT32_MIN;
            if (livingImps >= 5) {
                forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
                    if (!ic || !isWorker(ic) || ic->f3C_health <= 0) return true;
                    if (cp->cplayer->hasThingInHand(ic->f0_tagId)) return true;
                    if (isImpOnProtectedTask(*tactics, ic, tick)) return true;
                    if (!ic->fun_45A6D0(0) || ic->fun_48F350()) return true;
                    if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, ic->f0_tagId, tick, 120u)
                        || wasRecentlyImpMoved(*tactics, ic->f0_tagId, tick, patch::smart_ai::impEvacuateWorkerCooldown())) return true;
                    if (creatureHealthPercent(ic) < 75) return true;
                    int ix = (int) (ic->f16_pos.x >> 12), iy = (int) (ic->f16_pos.y >> 12);
                    int dToRaid = std::max(std::abs(ix - raidDropX), std::abs(iy - raidDropY));
                    if (dToRaid <= 4) return true;  // already right there
                    dk2::MyMapElement *ime = cp->world->v_testCoordsInBounds_509090((uint32_t) ix, (uint32_t) iy)
                                             ? cp->world->v_getMapElem(ix, iy) : nullptr;
                    if (!ime || (ime->_playerIdFFF & 0x0FFFu) != myTag) return true;
                    // Strongly prefer Lv4+ Teleport Imps!
                    int sc = (ic->level >= 4 ? 300 : 0) + (int) ic->level * 40 + (ic->cstate.sub_478A20() == 5 ? 80 : 0);
                    if (sc > bestImpScore) {
                        bestImpScore = sc;
                        raidImp = ic;
                    }
                    return true;
                });
            }
            if (raidImp && isValidOwnDropTile(raidImp, raidDropX, raidDropY)
                && safeMoveCreatureToTile(cp, raidImp, (uint16_t) raidDropX, (uint16_t) raidDropY, "imp-room-raid")) {
                tactics->lastImpRaidTick = tick;
                ++tactics->impRoomRaids;
                // v26.0 Wave 4H-A (#71) + v29.0 Stage 0 (#23): Sync selfPreserveCooldowns & rememberImpMove!
                recordTagCooldown(tactics->selfPreserveCooldowns, 32,
                                  tactics->selfPreserveCooldownNext, raidImp->f0_tagId, tick, true);
                rememberImpMove(*tactics, raidImp->f0_tagId, tick, true, 180);
                invalidateTickCaches(cp);
                aiLog("[smart_ai] imp-room-raid: player=%d tick=%u dropped imp tag=%d(lv%d) -> (%d,%d) to claim enemy roomType=%u",
                      (int) myTag, tick, (int) raidImp->f0_tagId, (int) raidImp->level,
                      raidDropX, raidDropY, (unsigned) raidRoomType);
                return (char) (tendancySpeedLeft - 1);
            }
        }
    }

    // v28.0 Phase E (E3): Anti-Imp-Harass with strict Anti-Bait & Own-Floor Discipline!
    // Triggers ONLY when enemy Imps actively invade OUR claimed territory (onOwn || (r<=1 && fighting our Imp))
    // AND 0 enemy combat fighters lurk in r<=6, with 360t CD (never chasing peaceful enemy gold miners on neutral dirt!).
    if (tendancySpeedLeft > 0 && !tactics->situation.heartInDanger
        && (tactics->lastAntiImpHarassScanTick == 0u || tick < tactics->lastAntiImpHarassScanTick
            || (tick - tactics->lastAntiImpHarassScanTick) >= 15u)
        && (tactics->lastAntiImpHarassTick == 0u || tick < tactics->lastAntiImpHarassTick
            || (tick - tactics->lastAntiImpHarassTick) >= 360u)) {
        tactics->lastAntiImpHarassScanTick = tick;
        int harassX = -1, harassY = -1;
        int bestHarassSc = 0;
        int plGuardM3 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardM3 < 32; ++plGuardM3) {
            auto *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextPTag = other->nextIdx;
            if (nextPTag == pTag) break;
            pTag = nextPTag;
            if (other == cp->cplayer || other->status != 0) continue;
            if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
            forEachOwnedCreatureSafe(other, [&](dk2::CCreature *ec) -> bool {
                if (!ec || !isWorker(ec) || ec->f3C_health <= 0) return true;
                if (isEnemyHiddenOrCaptive(ec)) return true;
                int ex = (int) (ec->f16_pos.x >> 12);
                int ey = (int) (ec->f16_pos.y >> 12);
                if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) return true;
                dk2::MyMapElement *eme = cp->world->v_getMapElem(ex, ey);
                bool onOurFloor = (eme && (eme->_playerIdFFF & 0x0FFFu) == myTag);
                bool hittingOurImp = (ec->isInBattleFlag != 0);
                if (!onOurFloor && !(hittingOurImp && isNearOwnTerritory(cp->world, myTag, ex, ey, 1))) {
                    return true;
                }
                // Anti-bait: NEVER drop a solo defender if real enemy combat fighters are lurking in r<=6!
                if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, ex, ey, 6) > 0) return true;
                int impSwarm = 0;
                forEachOwnedCreatureSafe(other, [&](dk2::CCreature *ec2) -> bool {
                    if (ec2 && isWorker(ec2) && ec2->f3C_health > 0 && ec2->invisibleTimer == 0u) {
                        int ex2 = (int) (ec2->f16_pos.x >> 12);
                        int ey2 = (int) (ec2->f16_pos.y >> 12);
                        if (std::max(std::abs(ex2 - ex), std::abs(ey2 - ey)) <= 3
                            && isGridCellVisible(visGrid, visW, visH, ex2, ey2)) {
                            ++impSwarm;
                        }
                    }
                    return true;
                });
                if (!hittingOurImp && impSwarm < 2) return true;
                if (countOwnCombatNearTile(cp, ex, ey, 4) > 0) return true;
                int sc = impSwarm * 100 + (hittingOurImp ? 180 : 0);
                if (sc > bestHarassSc) { bestHarassSc = sc; harassX = ex; harassY = ey; }
                return true;
            });
        }
        if (harassX > 1 && harassY > 1) {
            dk2::CCreature *chaser = nullptr;
            int chaserSc = INT32_MIN;
            for (const AllyInfo &a : allies) {
                if (!a.pickable || a.isScout || a.inRecovery || a.busyEco || a.hpPct < 75) continue;
                // v30.0 E3-2 + E15-P0-1: Binary-exact Slap-Drop shield (never blocks Slowed units!)
                if (a.c->isInBattleFlag != 0 || a.c->lastDroppedCounter < 50u
                    || isSlapDropProtected(cp, a.c, 100)) continue;
                if (countEnemiesWithin(a.x, a.y, 4, false, false) > 0) continue;
                if (wasRecentlyEvacuated(*tactics, a.c->f0_tagId, tick) || isWoundedRecoveryActive(cp, a.c)) continue;
                if (a.c->typeId == 7u || a.c->typeId == 12u || a.c->typeId == 10u) continue;
                if (a.level < 2 && a.isBackliner) continue;
                if (isProtectedResearcher(cp, a.c) || isProtectedWorkshopCrafter(cp, a.c)) continue;
                if (wasTagOnCooldown(tactics->sniperDropImmunity, a.c->f0_tagId, tick, 151u)
                    || wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 300u)
                    || wasTagOnCooldown(tactics->selfPreserveCooldowns, a.c->f0_tagId, tick, 120u)
                    || wasTagOnCooldown(tactics->roleMicroCooldowns, a.c->f0_tagId, tick, 120u)
                    || wasTagOnCooldown(tactics->arenaCreatureCooldowns, a.c->f0_tagId, tick, 120u)) continue;
                int sc = (a.role == DropRole::Melee ? 200 : 120) + a.level * 20
                         - std::max(std::abs(a.x - harassX), std::abs(a.y - harassY)) * 4;
                if (sc > chaserSc) { chaserSc = sc; chaser = a.c; }
            }
            uint16_t dxH = 0, dyH = 0;
            if (chaser && findNearestSafeOwnDropTile(cp, chaser, (uint16_t) harassX, (uint16_t) harassY, 3, dxH, dyH)
                && safeMoveCreatureToTile(cp, chaser, dxH, dyH, "anti-imp-harass")) {
                tactics->lastAntiImpHarassTick = tick;
                recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                  tactics->combatMicroCooldownNext, chaser->f0_tagId, tick, true);
                recordTagCooldown(tactics->sniperDropImmunity,
                                  tactics->sniperDropImmunityNext, chaser->f0_tagId, tick, true);
                invalidateTickCaches(cp);
                aiLog("[smart_ai] anti-imp-harass: player=%d tick=%u dropped tag=%d(type=%u lv=%d) -> (%u,%u) vs enemy Imps at (%d,%d)",
                      (int) myTag, tick, (int) chaser->f0_tagId, (unsigned) chaser->typeId, (int) chaser->level,
                      (unsigned) dxH, (unsigned) dyH, harassX, harassY);
                return (char) (tendancySpeedLeft - 1);
            }
        }
    }

    return tendancySpeedLeft;
}
// After winning a skirmish (recent fight anchor cleared with 0 visible enemies within R=6),
// drop 1 spare healthy/Lv4 Imp onto our forward claimed border tile facing the cleared front
// so territory & drop-zones creep forward toward the enemy base just like a human pro!
// ============================================================================
char patch::smart_ai::tickFrontlineImpClaim(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (tactics->situation.heartInDanger || isPeaceTruceActive(tick)) return tendancySpeedLeft;
    // v29.0 A9-7 + A11-14: Hoist creepBurst above lastFightAnchorTick & apply 20u claimCd + creepClaimX/Y anchor!
    bool creepBurst = (tactics->creepClaimUntilTick > tick && tactics->creepClaimX > 0 && tactics->creepClaimY > 0);
    if (!creepBurst) {
        if (tactics->lastFightAnchorTick == 0u || tick < tactics->lastFightAnchorTick
            || (tick - tactics->lastFightAnchorTick) > 450u) {
            return tendancySpeedLeft;
        }
    }
    uint32_t claimCd = creepBurst
                       ? 20u
                       : ((tactics->synergy.siegeWeight >= 55) ? 150u
                          : ((tactics->synergy.guerillaRaidWeight >= 55 || tactics->synergy.tempoBlitzWeight >= 55) ? 180u : 260u));
    uint32_t lastClaimRef = creepBurst ? tactics->lastCreepClaimImpTick : tactics->lastFrontlineClaimTick;
    if (lastClaimRef != 0u && tick >= lastClaimRef && (tick - lastClaimRef) < claimCd) {
        return tendancySpeedLeft;
    }
    int fcImps = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
    if (fcImps <= 6) {
        return tendancySpeedLeft;
    }
    if (countLivingHostileKeepers(cp) >= 2) {
        int ra = 0;
        for (int ai = 0; ai < 16; ++ai) {
            uint32_t rt = tactics->recentAttackerTick[ai];
            if (rt > 0u && tick >= rt && (tick - rt) <= 600u) ++ra;
        }
        if (ra >= 2) {
            return tendancySpeedLeft;
        }
    }
    bool claimCreepMode = ((cp->flags & MCPF_CallToArmsInUse) != 0
                           || tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage)
                          && fcImps >= 5;
    if (hasRealCombatImpl(cp) && !claimCreepMode && !creepBurst) return tendancySpeedLeft;

    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    if (visGrid.empty()) return tendancySpeedLeft;

    int anchorX = creepBurst ? (int) tactics->creepClaimX : (int) tactics->lastFightAnchorX;
    int anchorY = creepBurst ? (int) tactics->creepClaimY : (int) tactics->lastFightAnchorY;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    uint16_t myTag = cp->cplayer->f0_tagId;
    if (anchorX < 2 || anchorY < 2 || anchorX >= mapW - 2 || anchorY >= mapH - 2) return tendancySpeedLeft;

    int visEnemyNear = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, anchorX, anchorY, 6);
    if (visEnemyNear > 0) {
        if (!claimCreepMode || countOwnCombatNearTile(cp, anchorX, anchorY, 4) < 2
            || isTileInDigDangerZone(*tactics, anchorX, anchorY, tick, 3)) {
            return tendancySpeedLeft;
        }
    }

    // Find an own walkable border tile near anchor that touches unclaimed/enemy walkable floor!
    const PlayerTactics::CachedWalkField *claimWf = ensureThreatWalkField(
        cp, *tactics, visGrid, visW, visH, anchorX, anchorY);
    int bestX = -1, bestY = -1, bestTileScore = INT32_MIN;
    static const int kDir4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
    for (int dy = -6; dy <= 6; ++dy) {
        for (int dx = -6; dx <= 6; ++dx) {
            int tx = anchorX + dx, ty = anchorY + dy;
            if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) continue;
            if (claimWf && claimWf->sample(tx, ty) > 12u) continue;
            dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
            if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag || me->sub_454110()) continue;
            dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
            if (!isTerrainWalkableFloor(td)) continue;
            // Audit Fix (#5): Re-verify digDangerZone & local enemy/ally cover at the ACTUAL drop tile (tx,ty),
            // not just anchorX/Y up to 6 tiles away!
            if (isTileInDigDangerZone(*tactics, tx, ty, tick, 3)) continue;
            if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, tx, ty, 4, claimWf) > 0
                && (!claimCreepMode || countOwnCombatNearTile(cp, tx, ty, 3, claimWf) < 2)) {
                continue;
            }
            int adjClaimable = 0;
            for (int k = 0; k < 4; ++k) {
                dk2::MyMapElement *nme = cp->world->v_getMapElem(tx + kDir4[k][0], ty + kDir4[k][1]);
                if (!nme) continue;
                uint16_t nOwner = nme->_playerIdFFF & 0x0FFFu;
                if (nOwner == myTag) continue;
                dk2::MyTerrainDataObj *ntd = cp->world->v_f70_508DD0_getTerrainDataObj(nme->arr6DA4A8_idx);
                if (isTerrainWalkableFloor(ntd) && !nme->sub_454110()) {
                    adjClaimable += isHostileKeeperId(cp, nOwner) ? 2 : 1;
                }
            }
            if (adjClaimable <= 0) continue;
            int sc = adjClaimable * 80 - (std::abs(dx) + std::abs(dy)) * 20;
            if (sc > bestTileScore) {
                bestTileScore = sc;
                bestX = tx;
                bestY = ty;
            }
        }
    }
    if (bestX < 0) return tendancySpeedLeft;
    // v29.0 A16-19: Rescue before Claim! Never distract Imps by dropping them to claim tiles while an
    // undragged unconscious (0xD8) ally is lying within r <= 8 of (bestX, bestY) waiting to be rescued!
    for (dk2::CCreature *ac : safeOwnedCreatures(cp->cplayer)) {
        if (!ac || isWorker(ac) || !isUnconsciousBody(ac) || ac->beingDragged != 0) continue;
        int ax = (int) (ac->f16_pos.x >> 12), ay = (int) (ac->f16_pos.y >> 12);
        if (std::max(std::abs(ax - bestX), std::abs(ay - bestY)) <= 8) {
            return tendancySpeedLeft;
        }
    }

    // v29.0 A9-7 + A11-14: Allow up to 3 creeping Imps during Post-Skirmish Creeping Drop-Line window (1 Imp / 20t)!
    int maxNearImps = creepBurst ? 3 : 1;
    int totalImps = 0;
    int impsNearCount = 0;
    dk2::CCreature *bestImp = nullptr;
    int bestImpScore = INT32_MIN;
    forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
        if (!ic || !isWorker(ic) || ic->f3C_health <= 0) return true;
        ++totalImps;
        int ix = (int) (ic->f16_pos.x >> 12), iy = (int) (ic->f16_pos.y >> 12);
        int d = std::max(std::abs(ix - bestX), std::abs(iy - bestY));
        if (d <= 4) { ++impsNearCount; return true; }
        if (cp->cplayer->hasThingInHand(ic->f0_tagId)) return true;
        if (ic->carryingId != 0 || ic->draggingId != 0) return true;
        if (isImpOnProtectedTask(*tactics, ic, tick)) return true;
        if (creatureHealthPercent(ic) < 75) return true;
        if (wasRecentlyEvacuated(*tactics, ic->f0_tagId, tick)) return true;
        if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, ic->f0_tagId, tick, 120u)
            || wasRecentlyImpMoved(*tactics, ic->f0_tagId, tick, patch::smart_ai::impEvacuateWorkerCooldown())) return true;
        if (d < 8) return true;
        int sc = (ic->level >= 4 ? 260 : 0) + (int) ic->level * 30 + (ic->cstate.sub_478A20() == 5 ? 90 : 0);
        if (sc > bestImpScore) {
            bestImpScore = sc;
            bestImp = ic;
        }
        return true;
    });
    if (impsNearCount >= maxNearImps || totalImps <= 6 || !bestImp) return tendancySpeedLeft;

    if (safeMoveCreatureToTile(cp, bestImp, (uint16_t) bestX, (uint16_t) bestY, "frontline-imp-claim")) {
        tactics->lastFrontlineClaimTick = tick;
        if (creepBurst) tactics->lastCreepClaimImpTick = tick;
        ++tactics->frontlineClaimCount;
        // Audit Fix (#5) + v29.0 Stage 0 (#23): Sync selfPreserveCooldowns & rememberImpMove!
        recordTagCooldown(tactics->selfPreserveCooldowns, 32,
                          tactics->selfPreserveCooldownNext, bestImp->f0_tagId, tick, true);
        rememberImpMove(*tactics, bestImp->f0_tagId, tick, true, 180);
        invalidateTickCaches(cp);
        aiLog("[smart_ai] frontline-imp-claim: player=%d tick=%u dropped imp tag=%d(lv%d) -> (%d,%d) near cleared front (%d,%d) total=%d",
              (int) myTag, tick, (int) bestImp->f0_tagId, (int) bestImp->level,
              bestX, bestY, anchorX, anchorY, tactics->frontlineClaimCount);
        return (char) (tendancySpeedLeft - 1);
    }
    return tendancySpeedLeft;
}

// ============================================================================
// v29.0 Block A7-6: Active Turret & Magic Door Assault (O(1) via visHostileDevices[16]!)
// Strictly verifies orthogonal walkability (computeLocalWalkDist <= 6u) straight to the
// device itself (never drowns tanks behind lava/walls!), checks readyTanks >= needTanks
// BEFORE first drop, prioritizes isCreatureFearless against Fear Trap (typeId == 8),
// records sniperDropImmunity (120t), and untags Gems/Gold under active turret fire!
// ============================================================================
char patch::smart_ai::detail::tickActiveTurretAssault(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!patch::smart_ai::enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics || tactics->situation.heartInDanger || tactics->visHostileDeviceCount == 0u) {
        return tendancySpeedLeft;
    }
    uint32_t tick = cp->world->getGameTick();
    if (isPeaceTruceActive(tick) || tick < tactics->nextTurretAssaultTick) {
        return tendancySpeedLeft;
    }

    uint16_t myTag = cp->cplayer->f0_tagId;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    static const int kO4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};

    // Step 1: Untag any gold/gem mining tile whose tile OR working neighbor lies in an active firingZone!
    if (cp->cplayer->taskStack && cp->cplayer->taskStack->numberInTaskList[2] > 0u) {
        std::vector<uint32_t> fireUntag;
        dk2::MyTask task{};
        if (cp->cplayer->taskStack->getTaskByListHeadIdx(2u, (char *) &task)) {
            int g = 0;
            do {
                int tx = (int) task.positionX, ty = (int) task.positionY;
                if (isTileOrWorkPosInFiringZone(*tactics, tx, ty, tick)) {
                    fireUntag.push_back(((uint32_t) task.positionY << 16) | (uint32_t) task.positionX);
                }
            } while (++g < 64 && cp->cplayer->taskStack->getTaskByIdx(task.id, &task));
        }
        for (uint32_t pk : fireUntag) {
            dk2::GameAction act{};
            act.data1 = pk; act.data2 = pk; act.actionKind = 41; act.playerTagId = myTag;
            cp->world->callActionHandler(&act);
        }
    }

    // Step 2: Find a visible hostile turret/MagicDoor threatening our floor/Gems/route across ALL 4 orthogonal sides!
    int bestDevIdx = -1;
    int bestDropX = -1, bestDropY = -1;
    int bestClusterCnt = 0;
    bool bestHasFear = false;
    int bestScore = INT32_MIN;

    for (int di = 0; di < (int) tactics->visHostileDeviceCount; ++di) {
        const auto &dev = tactics->visHostileDevices[di];
        if (dev.x < 2 || dev.y < 2 || dev.x >= mapW - 2 || dev.y >= mapH - 2) continue;
        // v29.0 A12+-3: Per-target 360u backoff after 2 failed assaults on the exact same turret/door!
        bool turretOnBackoff = false;
        for (int ti = 0; ti < 8; ++ti) {
            auto &tr = tactics->turretAssaults[ti];
            if (tr.tag == dev.tag) {
                if (tr.lastTick > 0u && tick >= tr.lastTick && (tick - tr.lastTick) >= 360u) {
                    tr.attempts = 0u;
                } else if (tr.attempts >= 2u && tick >= tr.lastTick && (tick - tr.lastTick) < 360u) {
                    turretOnBackoff = true;
                }
                break;
            }
        }
        if (turretOnBackoff) continue;
        bool nearOwnOrValuable = isNearOwnTerritory(cp->world, myTag, (int) dev.x, (int) dev.y, 8);
        if (!nearOwnOrValuable && tactics->routeOrder.active
            && std::max(std::abs((int) dev.x - (int) tactics->routeOrder.breachX),
                        std::abs((int) dev.y - (int) tactics->routeOrder.breachY)) <= 8) {
            nearOwnOrValuable = true;
        }
        if (!nearOwnOrValuable) continue;

        int candDropX = -1, candDropY = -1, candDist = 99;
        for (int d = 0; d < 4; ++d) {
            int nx = (int) dev.x + kO4[d][0], ny = (int) dev.y + kO4[d][1];
            if (nx < 2 || ny < 2 || nx >= mapW - 2 || ny >= mapH - 2) continue;
            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
            if (!nme || !isImpWalkableFloorOrBridge(cp->world, nme)) continue;
            const uint8_t *walkMap = computeLocalWalkDist(cp, *tactics, nx, ny, 6);
            for (int dy = -5; dy <= 5; ++dy) {
                for (int dx = -5; dx <= 5; ++dx) {
                    int tx = nx + dx, ty = ny + dy;
                    if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) continue;
                    uint8_t wd = sampleLocalWalkDist(walkMap, nx, ny, tx, ty);
                    if (wd > 6u || (int) wd >= candDist) continue;
                    dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                    if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag || !isImpWalkableFloorOrBridge(cp->world, me)) continue;
                    candDist = (int) wd;
                    candDropX = tx;
                    candDropY = ty;
                }
            }
        }
        if (candDropX < 0) continue;

        int clusterCnt = 0;
        bool hasFear = false;
        for (int dj = 0; dj < (int) tactics->visHostileDeviceCount; ++dj) {
            const auto &o = tactics->visHostileDevices[dj];
            if (std::max(std::abs((int) o.x - (int) dev.x), std::abs((int) o.y - (int) dev.y)) <= 7) {
                ++clusterCnt;
                if (o.kind == 1u && o.typeId == 8u) hasFear = true;
            }
        }
        int sc = clusterCnt * 120 + (int) dev.range * 25 - candDist * 20;
        if (sc > bestScore) {
            bestScore = sc;
            bestDevIdx = di;
            bestDropX = candDropX;
            bestDropY = candDropY;
            bestClusterCnt = clusterCnt;
            bestHasFear = hasFear;
        }
    }
    if (bestDevIdx < 0) {
        tactics->nextTurretAssaultTick = tick + 30u;
        return tendancySpeedLeft;
    }

    const auto &targetDev = tactics->visHostileDevices[bestDevIdx];
    int visWT = 0, visHT = 0;
    const std::vector<uint8_t> &visT = getFairVisibilityGrid(cp, *tactics, 3, 5, visWT, visHT);
    int guardsNear = countFairEnemyCombatNearTile(cp, visT, visWT, visHT, (int) targetDev.x, (int) targetDev.y, 7);
    int needTanks = std::clamp(bestClusterCnt * 2 + (guardsNear > 0 ? 2 : 0), 2, 6);

    int tanksAlreadyNear = 0;
    std::vector<std::pair<int, dk2::CCreature *>> tankPool;
    int fearlessCount = 0;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
        bool fl = isCreatureFearless(cp->world, c, tick);
        bool fearRes = isCreatureResistantToFearTrap(cp->world, c, tick);
        bool isMelee = (creatureDropRole(c) == DropRole::Melee);
        int cx = (int) (c->f16_pos.x >> 12), cy = (int) (c->f16_pos.y >> 12);
        if ((isMelee || fearRes) && std::max(std::abs(cx - (int) targetDev.x), std::abs(cy - (int) targetDev.y)) <= 4) {
            ++tanksAlreadyNear;
            continue;
        }
        if (cp->cplayer->hasThingInHand(c->f0_tagId) || c->isInBattleFlag != 0) continue;
        if ((c->stateFlags & 0x00308001u) != 0u) continue;
        if (isUnconsciousBody(c) || c->cstate.currentStateId == 0x4C) continue;
        if (isProtectedResearcher(cp, c) || isProtectedWorkshopCrafter(cp, c)) continue;
        if (isWoundedRecoveryActive(cp, c) || wasRecentlyEvacuated(*tactics, c->f0_tagId, tick)) continue;
        if (creatureHealthPercent(c) < 75) continue;
        if (c->typeId == 7u || c->typeId == 12u) continue;
        if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, c->f0_tagId, tick, 90u)) continue;
        if (fearRes) ++fearlessCount;
        if (bestHasFear && !fearRes) continue;
        if (!isMelee && !fearRes) continue;
        int sc = (fl ? 400 : (fearRes ? 250 : 0)) + (int) c->level * 80 + rawPower1v1(c->typeId, (int) c->level) / 40;
        tankPool.push_back({sc, c});
    }
    int remainingNeed = needTanks - tanksAlreadyNear;
    if (remainingNeed <= 0 || (bestHasFear && fearlessCount == 0) || (int) tankPool.size() < remainingNeed) {
        tactics->nextTurretAssaultTick = tick + 30u;
        return tendancySpeedLeft;
    }
    int keeperBusCap = std::max(1, (int) cp->tendancySpeed - 1);
    int minBatch = (tanksAlreadyNear >= 1) ? 1 : std::min({remainingNeed, 2, keeperBusCap});
    if ((int) tendancySpeedLeft < minBatch) {
        tactics->nextTurretAssaultTick = tick + 5u;
        return tendancySpeedLeft;
    }
    std::sort(tankPool.begin(), tankPool.end(), [](const auto &a, const auto &b) { return a.first > b.first; });

    static const int kSpread[5][2] = {{0, 0}, {1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int dropped = 0;
    int maxNow = std::min<int>(remainingNeed, (int) tendancySpeedLeft);
    for (int i = 0; i < (int) tankPool.size() && dropped < maxNow && tendancySpeedLeft > 0; ++i) {
        dk2::CCreature *c = tankPool[i].second;
        int dxTile = bestDropX, dyTile = bestDropY;
        bool foundTile = false;
        for (int s = 0; s < 5; ++s) {
            int tx = bestDropX + kSpread[(dropped + s) % 5][0];
            int ty = bestDropY + kSpread[(dropped + s) % 5][1];
            if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) continue;
            if (dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) c, tx, ty)) {
                dxTile = tx; dyTile = ty; foundTile = true; break;
            }
        }
        if (!foundTile) continue;
        if (safeMoveCreatureToTile(cp, c, (uint16_t) dxTile, (uint16_t) dyTile, "turret-assault")) {
            tactics->lastTurretAssaultTick = tick;
            tactics->nextTurretAssaultTick = tick + 120u;
            recordTagCooldown(tactics->combatMicroCooldowns, 64, tactics->combatMicroCooldownNext, c->f0_tagId, tick, true);
            recordTagCooldown(tactics->sniperDropImmunity, tactics->sniperDropImmunityNext, c->f0_tagId, tick, true);
            ++dropped;
            --tendancySpeedLeft;
        }
    }
    if (dropped > 0) {
        bool trackedT = false;
        for (int ti = 0; ti < 8; ++ti) {
            auto &tr = tactics->turretAssaults[ti];
            if (tr.tag == targetDev.tag) {
                if (tr.lastTick == 0u || tick < tr.lastTick || (tick - tr.lastTick) >= 360u) tr.attempts = 1u;
                else if (tr.attempts < 10u) ++tr.attempts;
                tr.lastTick = tick;
                trackedT = true;
                break;
            }
        }
        if (!trackedT) {
            uint8_t slotT = tactics->turretAssaultNext & 7u;
            tactics->turretAssaultNext = (uint8_t) ((tactics->turretAssaultNext + 1u) & 7u);
            tactics->turretAssaults[slotT] = {targetDev.tag, 1u, tick};
        }
        invalidateTickCaches(cp);
        aiLog("[smart_ai] turret-assault: player=%d tick=%u dropped=%d/%d -> (%d,%d) vs %s(type=%u) at (%d,%d) cluster=%d fear=%d",
              (int) myTag, tick, dropped, remainingNeed, bestDropX, bestDropY,
              targetDev.kind == 2u ? "MagicDoor" : "Trap", (unsigned) targetDev.typeId,
              (int) targetDev.x, (int) targetDev.y, bestClusterCnt, bestHasFear ? 1 : 0);
    } else {
        tactics->nextTurretAssaultTick = tick + 30u;
    }
    return tendancySpeedLeft;
}
