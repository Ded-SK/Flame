#include "smart_ai_internal.h"

using namespace patch::smart_ai::detail;

bool patch::smart_ai::smartArenaTactics() {
    return o_smart_arena_tactics.get();
}

int patch::smart_ai::arenaMaxLevel() {
    return std::clamp(o_arena_max_level.get(), 2, 10);
}

bool patch::smart_ai::arenaSeparateRoles() {
    return o_arena_separate_roles.get();
}

int patch::smart_ai::arenaLowHpPercent() {
    return std::clamp(o_arena_low_hp_percent.get(), 0, 90);
}

int patch::smart_ai::arenaCareIntervalTicks() {
    return std::clamp(o_arena_care_interval_ticks.get(), 10, 6000);
}

int patch::smart_ai::arenaHealCooldownTicks() {
    return std::clamp(o_arena_heal_cooldown_ticks.get(), 15, 6000);
}

namespace patch::smart_ai::detail {
    // v25.0: Shared logical-complement predicate between dispatchSmartArenaTraining (!P) and
    // tickArenaCare (P) — makes Arena dispatch <-> evacuation ping-pong mathematically impossible!
    // Allows safe rear CombatPit training & arena-rotation during minor distant border skirmishes
    // while immediately evacuating on Heart danger, siege, active CTA, small army (<8), or major battles (>33%).
    bool isArenaCombatEmergency(dk2::MyComputerPlayer *cp, const patch::smart_ai::detail::PlayerTactics *tactics) {
        // v26.0 Wave 4G (#53): Check heartInDanger / siegeAlarmActive BEFORE !hasRealCombatImpl(cp) so a
        // 1-tick combat flicker during siege never leaks fighters into CombatPit only for tickArenaCare to
        // evacuate them 10t later (eliminates 326x arena-dispatch -> arena-care ping-pongs while keeping exact complement!).
        if (tactics && (tactics->situation.heartInDanger || tactics->siegeAlarmActive)) return true;
        if (!patch::smart_ai::detail::hasRealCombatImpl(cp)) return false;
        if (!tactics) return true;
        if ((cp->flags & MCPF_CallToArmsInUse) != 0 || tactics->fairCtaActive) return true;
        int living = patch::smart_ai::detail::countLivingCombatCreatures(cp);
        if (living < 8) return true;
        if (tactics->situation.fightingCount * 3 > living) return true;
        return false;
    }
}

bool patch::smart_ai::isPrePaydayTrainingFreeze(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world) return false;
    // v27.0 Gold-Control Guard: Always freeze paid Training Room whenever gold < 4,000g (stops draining
    // last 1,996g on training dummies!) OR Payday is tight OR within 400t of Payday below 115% wages!
    int money = cp->cplayer->money;
    if (money < 4000) return true;
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics) return false;
    if (tactics->paydayTight || tactics->proactiveCashTight) return true;
    int ticksLeft = tactics->ticksToPayday;
    if (ticksLeft <= 0 || ticksLeft > 400) return false;
    int wage = tactics->totalArmyWage;
    if (wage <= 0) return false;
    return money < (wage * 115) / 100;
}

char patch::smart_ai::dispatchSmartArenaTraining(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartArenaTactics()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;
    uint32_t tick = cp->world->getGameTick();
    // v16.2/v25.0 + v26.0 Wave 4G (#53): NEVER pull fighters off an active CTA, real combat emergency,
    // or within 180t of a CombatPit emergency evacuation!
    if (isArenaCombatEmergency(cp, tactics) || (cp->flags & MCPF_CallToArmsInUse) != 0 || tactics->fairCtaActive
        || (tactics->lastArenaCombatEvacTick != 0u && tick >= tactics->lastArenaCombatEvacTick
            && (tick - tactics->lastArenaCombatEvacTick) < 180u)) {
        return tendancySpeedLeft;
    }
    bool distantSkirmish = hasRealCombatImpl(cp);
    if (!g_aiState.arenaTacticsInitLogged) {
        g_aiState.arenaTacticsInitLogged = true;
        aiLog("[smart_ai] smart-arena-tactics enabled: nativeTrainCap=%d (Obj6F2550::f3AC) "
              "arenaMaxLvl=%d separateRoles=%d lowHp=%d%% careInt=%d healCd=%d",
              nativeTrainingRoomMaxLevel(), arenaMaxLevel(), (int) arenaSeparateRoles(),
              arenaLowHpPercent(), arenaCareIntervalTicks(), arenaHealCooldownTicks());
    }
    if (smartArenaFirstEconomy() && !g_aiState.arenaFirstEcoInitLogged) {
        g_aiState.arenaFirstEcoInitLogged = true;
        aiLog("[smart_ai] smart-arena-first-economy enabled: arena-forbid-skeletons=%d "
              "warlock-research-synergy=%d",
              (int) arenaForbidSkeletons(), (int) arenaWarlockResearchSynergy());
    }

    if (tactics->arenaCombatEvacUntilTick != 0u && tick < tactics->arenaCombatEvacUntilTick) {
        return tendancySpeedLeft;
    }
    if (tactics->situation.heartInDanger) {
        return tendancySpeedLeft;
    }
    // v28.0 Phase F6: Never drop fighters into CombatPit/Training during active direct confrontation or CTA!
    // Fighters level up in battle too and are needed on the frontline!
    if (hasRealCombatImpl(cp) || (cp->flags & MCPF_CallToArmsInUse) != 0 || tactics->fairCtaActive) {
        return tendancySpeedLeft;
    }

    const char *paidBlockReason = nullptr;
    if (smartMacroStrategy() && tactics->paydayTight) {
        paidBlockReason = "macro-payday";
    } else if (smartProactiveStrategy() && tactics->proactiveCashTight) {
        paidBlockReason = "proactive-cash-reserve";
    } else if ((smartRoomPlanning() || smartArenaTactics()) && shouldHoldGoldForLibrary(cp)) {
        paidBlockReason = "library-reserve";
    } else if (smartResourceManagement() && cp->cplayer->money < goldTrainingMinGold()) {
        paidBlockReason = "low-gold";
    }
    bool paidTrainBlocked = (paidBlockReason != nullptr);
    bool arenaFirstEco = smartArenaFirstEconomy();
    if (paidTrainBlocked && !arenaFirstEco) {
        if (shouldLogThrottled(tactics->arenaLogSet, tactics->lastArenaLogTick, tick, 600u)) {
            aiLog("[smart_ai] arena-dispatch skip: player=%d tick=%u reason=%s gold=%d",
                  cp->cplayer->f0_tagId, tick, paidBlockReason, cp->cplayer->money);
        }
        return tendancySpeedLeft;
    }

    const char *altFocus = nullptr;
    if (shouldYieldFocusForRotation(cp, *tactics, PlayerTactics::FocusKind::Train, tick, altFocus)) {
        if (shouldLogThrottled(tactics->antiStagLogSet, tactics->lastAntiStagLogTick, tick, 480u)) {
            aiLog("[smart_ai] anti-stagnation: player=%d tick=%u rotating focus from Train (streak=%u) -> %s",
                  cp->cplayer->f0_tagId, tick, (unsigned) tactics->sameFocusStreak, altFocus);
        }
        tactics->lastFocusKind = PlayerTactics::FocusKind::None;
        tactics->sameFocusStreak = 0;
        return tendancySpeedLeft;
    }

    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));

    dk2::CRoom *trainingRooms[16] = {};
    int trainingCount = 0;
    dk2::CRoom *combatPits[16] = {};
    int pitCount = 0;
    dk2::CRoom *smallPits[8] = {};
    int smallPitCount = 0;

    uint16_t roomTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(roomTag); ++guard) {
        dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
        uint16_t nextTag = room->playerRoomListNodeY;
        if (!room->destroyed && !room->beingDeleted && room->functional != 0
            && room->playerId == cp->cplayer->f0_tagId
            && isRoomSafeForNonCombat(cp, room, hotPoints, hotCount, tick)) {
            if (room->typeId == kRoomTraining && trainingCount < 16) {
                trainingRooms[trainingCount++] = room;
            } else if (room->typeId == kRoomCombatPit) {
                // v27.0 Live-Spectator Fix: NEVER drop creatures into a cramped 3x3 CombatPit (size < 12)!
                // A 3x3 pit has only 1 interior slab so a lone creature sits idle forever without sparring.
                if (room->size >= 12) {
                    if (pitCount < 16) combatPits[pitCount++] = room;
                } else {
                    if (smallPitCount < 8) smallPits[smallPitCount++] = room;
                }
            }
        }
        if (nextTag == roomTag) break;
        roomTag = nextTag;
    }

    // Evacuate any creature stuck inside a 3x3 (size < 12) CombatPit straight back to Library/Lair/Hatchery!
    if (smallPitCount > 0 && tendancySpeedLeft > 0) {
        for (int sp = 0; sp < smallPitCount && tendancySpeedLeft > 0; ++sp) {
            dk2::CRoom *tinyPit = smallPits[sp];
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (tendancySpeedLeft <= 0) break;
                if (!isLivingCombatCreature(c) || !c->_belongsTo(cp->cplayer->f0_tagId)) continue;
                if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                if ((c->stateFlags & 0x00200001u) != 0) continue;
                if (c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xD8) continue;
                if (!creatureIsInRoom(cp, c, tinyPit)) continue;
                uint16_t destX = 0, destY = 0;
                const char *destName = nullptr;
                if (isWarlockCreature(c) && playerHasPendingResearch(cp)) {
                    dk2::CRoom *lib = nullptr;
                    if (cp->cplayer->findRoomOfType(CRoom_typeId_Library, &lib) != 0 && lib
                        && !lib->destroyed && roomHasFreeSpot(lib)
                        && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, lib, destX, destY)) {
                        destName = "Library";
                    }
                }
                if (!destName) {
                    dk2::CRoom *lair = nullptr;
                    if (cp->cplayer->findRoomOfType(CRoom_typeId_unk_2, &lair) != 0 && lair
                        && !lair->destroyed
                        && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, lair, destX, destY)) {
                        destName = "Lair";
                    }
                }
                if (!destName) {
                    dk2::CRoom *hatch = nullptr;
                    if (cp->cplayer->findRoomOfType(CRoom_typeId_Hatchery, &hatch) != 0 && hatch
                        && !hatch->destroyed
                        && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, hatch, destX, destY)) {
                        destName = "Hatchery";
                    }
                }
                if (destName && safeMoveCreatureToTile(cp, c, destX, destY, "arena-3x3-evac")) {
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] arena-3x3-evac: player=%d tick=%u pulled tag=%d(lvl=%d) out of 3x3 CombatPit(size=%u) -> %s(%u,%u)",
                          (int) cp->cplayer->f0_tagId, tick, (int) c->f0_tagId, (int) c->level,
                          (unsigned) tinyPit->size, destName, (unsigned) destX, (unsigned) destY);
                }
            }
        }
    }

    if (distantSkirmish && cp->cplayer->money < 25000) {
        trainingCount = 0;  // v25.0 + v26.0 (#19): Keep Training active on rich bases (>=25k) even during distant border skirmishes!
    }
    if (paidTrainBlocked) {
        if (pitCount == 0) {
            if (shouldLogThrottled(tactics->arenaLogSet, tactics->lastArenaLogTick, tick, 600u)) {
                aiLog("[smart_ai] arena-dispatch skip: player=%d tick=%u reason=%s gold=%d (no-CombatPit)",
                      cp->cplayer->f0_tagId, tick, paidBlockReason, cp->cplayer->money);
            }
            return tendancySpeedLeft;
        }
        trainingCount = 0; // CombatPit is free; only block paid TrainingRoom
    }

    if (trainingCount == 0 && pitCount == 0) return tendancySpeedLeft;

    int maxArenaLvl = arenaMaxLevel();
    if (smartArenaMastery() && pitCount > 0 && !hasRealCombatImpl(cp)
        && cp->cplayer->maxMana > 0
        && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 40) {
        maxArenaLvl = std::max(maxArenaLvl, 7);
    }
    int trainCap = std::min(nativeTrainingRoomMaxLevel(), maxArenaLvl);
    bool separateRoles = arenaSeparateRoles();
    bool forbidSkels = arenaForbidSkeletons();
    bool warlockSyn = arenaWarlockResearchSynergy();
    bool pendingRes = warlockSyn && playerHasPendingResearch(cp);
    bool reserveWarlocksForLib = false;
    // v15.2/v24.6: Use true countActiveResearchers() (DK2's player->numberOfResearchingCreatures is
    // always 0, which previously banned ALL Warlocks/DarkAngels/Vampires from CombatPit forever!).
    // Reserve researchers only until 2 are in Library pre-Heal, or 1 post-Heal, so surplus casters train!
    int activeResNow = countActiveResearchers(cp->cplayer);
    int minResForPit = isSpellPendingResearch(cp, kSpellHeal) ? 2 : 1;
    if (smartLibraryGrowth() && playerHasPendingResearch(cp)
        && activeResNow < minResForPit) {
        dk2::CRoom *libRoom = nullptr;
        if (cp->cplayer->findRoomOfType(CRoom_typeId_Library, &libRoom)
            && libRoom && !libRoom->destroyed && !libRoom->beingDeleted
            && roomHasFreeSpot(libRoom)) {
            reserveWarlocksForLib = true;
        }
    }

    bool skipFillersInPit = false;
    if (smartEarlyRosterSculpt() && pitCount > 0) {
        dk2::CRoom *libCheck = nullptr;
        if (cp->cplayer->findRoomOfType(CRoom_typeId_Library, &libCheck)
            && libCheck && !libCheck->destroyed && !libCheck->beingDeleted) {
            int nonFillerCombat = 0;
            for (dk2::CCreature *cc : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(cc)) continue;
                uint8_t ctid = cc->typeId;
                if (ctid != 7 && ctid != 33 && ctid != 12 && ctid != 32) {
                    ++nonFillerCombat;
                }
            }
            if (nonFillerCombat >= 2) {
                skipFillersInPit = true;
            }
        }
    }

    struct TraineeCandidate {
        dk2::CCreature *creature = nullptr;
        int level = 1;
        int hpPercent = 100;
        DropRole role = DropRole::Melee;
        bool preferPit = false;
        int score = 0;
    };
    std::vector<TraineeCandidate> candidates;

    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isCreatureEligibleForSmartTraining(cp, c, tick)) continue;
        if (distantSkirmish) {
            if (shouldSkipRecentlyMicroMoved(cp, c)) continue;
            int cx = (int) (c->f16_pos.x >> 12);
            int cy = (int) (c->f16_pos.y >> 12);
            bool nearHot = false;
            for (int hi = 0; hi < hotCount; ++hi) {
                if (std::max(std::abs(cx - (int) hotPoints[hi].x), std::abs(cy - (int) hotPoints[hi].y)) <= 14) {
                    nearHot = true;
                    break;
                }
            }
            if (nearHot) continue;
        }
        if (wasTagOnCooldown(tactics->arenaCreatureCooldowns,
                             (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                             c->f0_tagId, tick, 90u)) {
            continue;
        }
        int hp = creatureHealthPercent(c);
        int lvl = (int) c->level;
        bool isSkel = forbidSkels && isSkeletonCreature(c);
        bool isWarlock = isWarlockCreature(c);
        // v28.0 Phase E (E4): Core spells check = Heal + Thunderbolt (don't block Warlock leveling until final Inferno!).
        bool fullCoreSpellsNow = (cp->cplayer->fun_4BAFA0(kSpellHeal) != 2
                                  && cp->cplayer->fun_4BAFA0(kSpellThunderbolt) != 2);
        bool isBilePre = isBileDemonCreature(c);
        int totalCraftersNow = (int) cp->cplayer->GetNumberOfCreaturesOfType(10u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(35u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(3u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(41u);
        bool allowBileLv4Train = (isBilePre && lvl < 4 && totalCraftersNow >= 2);
        if (isProtectedResearcher(cp, c)
            || (!allowBileLv4Train && isProtectedWorkshopCrafter(cp, c))
            || (!fullCoreSpellsNow && reserveWarlocksForLib && creatureHasJob(c, kJobResearch))) {
            continue;
        }
        // v28.0 Phase E (E4): Exclude unique Elites (32/33) from early filler filter — only normal Goblin(7)/Firefly(12)!
        bool isEarlyFiller = (c->typeId == 7 || c->typeId == 12);
        if (skipFillersInPit && isEarlyFiller) {
            continue;
        }
        bool isMistress = isMistressCreature(c);
        bool isBile = isBilePre;
        bool isVamp = isVampireCreature(c);
        bool isDarkAngel = isDarkAngelCreature(c);
        // v22.3 + v28.0 Phase E: Protect sole Workshop Bile Demon, while allowing 1 Bile Demon Lv 1-3 to level
        // to Lv 4 (Gas Cloud!) in CombatPit when >= 2 crafters exist; keep unhappy Mistresses calming in TortureRoom.
        if (isValidRoomTag(c->roomId)) {
            const dk2::CRoom *curRm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (curRm && isBile && !allowBileLv4Train && curRm->typeId == CRoom_typeId_Workshop
                && cp->cplayer->manufactures.numberOfUsedItems > 0) {
                continue;
            }
            if (curRm && isMistress && curRm->typeId == CRoom_typeId_TortureRoom
                && (c->cstate.anger.state > 0 || c->paymentAttempts > 0)) {
                continue;
            }
        }
        // v17.1/v22.6 + v26.0 + v27.0 + v28.0 Phase F11 (#58): Keep 1 Warlock researching while releasing
        // Lv 1-3 Warlocks to power-level to Lv 4 in CombatPit; NEVER put Lv 4+ Warlocks/Wizards back into
        // CombatPit while research is still pending (kills 400x arena-dispatch <-> warlocks-lv4-to-lib ping-pong!).
        if ((isWarlock || isHeroWizard(c)) && pendingRes && lvl >= 4) {
            continue;
        }
        bool allowWarlockLv4Rush = (pitCount > 0 && lvl <= 3
                                    && (countActiveResearchers(cp->cplayer) >= 1 || !isSpellPendingResearch(cp, kSpellHeal)));
        if ((isWarlock || isHeroWizard(c)) && pendingRes && !allowWarlockLv4Rush
            && (isSpellPendingResearch(cp, kSpellHeal)
                || (hasFreeLibraryBookcaseSlotCached(cp) && countActiveResearchers(cp->cplayer) < 2))) {
            continue;
        }
        DropRole role = creatureDropRole(c);
        bool arenaRot = smartArenaRotation();
        if (arenaRot && wasTagOnCooldown(tactics->arenaRotateCooldowns, 12, c->f0_tagId, tick, 150u)) {
            continue;
        }

        bool prePaydayFreeze = patch::smart_ai::isPrePaydayTrainingFreeze(cp);
        bool gemBoomTrainLv13 = (tactics->gemEconomyOnline && !prePaydayFreeze
                                 && cp->cplayer->money >= 16000 && trainingCount > 0 && lvl < trainCap);
        bool deadGoldOverflow = !prePaydayFreeze
                                && (tactics->ticksToPayday <= 0 || tactics->ticksToPayday > 500)
                                && (cp->cplayer->money >= 22000
                                    || (tactics->archetype == PlayerTactics::KeeperArchetype::GoldenTycoon
                                        && cp->cplayer->money >= 16000));
        bool forPit = false;
        // v28.0 Phase E (E4): Combat Pit is 5x faster than Training Room (123s vs 615s for Lv1->4)!
        // Removed gemBoomTrainLv13 forced detour — only Skeletons & Lv1-3 Vampires go straight to Training,
        // while surplus Lv1-3 overflow into Training ONLY when Combat Pit is already full (deadGoldOverflow below!).
        if (isSkel || (isVamp && lvl < 4)) {
            if (prePaydayFreeze || lvl >= trainCap || trainingCount == 0 || hp <= 50) continue;
            forPit = false;
        } else {
            forPit = (lvl >= trainCap);
            bool hasPitHealMana = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3)
                                  && cp->cplayer->maxMana > 0
                                  && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 30;
            // Lv4+ Vampires only enter CombatPit when healthy (>=85%) AND Heal spell + mana are ready!
            if (isVamp && (!hasPitHealMana || hp < 85)) {
                continue;
            }
            // v27.0 Aggressive Frequent Training: throw all non-critical fighters into CombatPit from 55%/62% HP
            // (safely above critical 35-40% arenaCare evac threshold so they level up fast without dying!).
            int minPitHp = hasPitHealMana ? 55 : 62;
            if (!forPit && (arenaFirstEco || arenaRot) && pitCount > 0 && hp > minPitHp) {
                if (trainingCount == 0
                    || isWarlock
                    || isMistress
                    || isDarkAngel
                    || role == DropRole::RangedOrMagic
                    || arenaRot
                    || (lvl >= 2 && cp->cplayer->money < roomRichGold())) {
                    forPit = true;
                }
            }
            // v27.0 Wave 1: Convert idle "dead gold" (22k+ or 16k+ GoldenTycoon) into Lv1-4 training overflow
            // when CombatPit is full (or unavailable) so surplus gold turns into real avgLv!
            if (forPit && deadGoldOverflow && trainingCount > 0 && lvl < trainCap && hp > 55) {
                bool anyFreePit = false;
                for (int pi = 0; pi < pitCount; ++pi) {
                    if (roomHasFreeSpot(combatPits[pi])) { anyFreePit = true; break; }
                }
                if (!anyFreePit) {
                    forPit = false;
                }
            }
            if (forPit) {
                if (pitCount == 0 || hp <= minPitHp) continue;
            } else {
                if (prePaydayFreeze) continue;
                // v24.0 + v27.0 Wave 1: Normally skip paid TrainingRoom when CombatPit exists,
                // EXCEPT dead-gold overflow (>=22k / >=16k GoldenTycoon) when CombatPit is full!
                if (pitCount > 0 && arenaFirstEco && !deadGoldOverflow) continue;
                if (trainingCount == 0 || hp <= 50) continue;
            }
        }

        int score = (forPit ? 1000 : 0) + lvl * 50 + hp;
        // v28.0 Phase F3: Spectators idling on the CombatPit rim clearly have nothing better to do ->
        // prioritize tossing them straight into the Pit to spar with matching-role fighters!
        if (forPit && isValidRoomTag(c->roomId)) {
            const dk2::CRoom *spRm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (spRm && spRm->typeId == kRoomCombatPit && (c->stateFlags & 0x00008000u) == 0u && c->isInBattleFlag == 0) {
                score += 280;
            }
            // v28.0 Phase F4: Calm Dark Mistress idling on her Torture rack -> pull straight into CombatPit!
            if (isMistress && spRm && spRm->typeId == CRoom_typeId_TortureRoom && c->cstate.anger.state == 0) {
                score += 180;
            }
        }
        if (warlockSyn && isWarlock) {
            if (forPit && lvl < 4) score += 350;
            else if (pendingRes && lvl >= 4) score -= 250;
        }
        if (forPit && isDarkAngel && lvl < 8) {
            score += 220;
        }
        // v22.6: Level converted Hero Bosses & Elite Heroes cleanly in CombatPit up to Lv8!
        if (forPit && lvl < 8) {
            if (isHeroBossCreature(c)) score += 240;
            else if (isHeroEliteTank(c) || isHeroWizard(c) || isHeroMonk(c)) score += 175;
            else if (c->typeId == 17 /*Elf*/ || c->typeId == 20 /*Fairy*/) score += 130;
        }
        if (arenaFirstEco && forPit && !isSkel && (isMistress || role == DropRole::RangedOrMagic) && lvl < 5) {
            score += 120;
        }
        // v22.3 Bile Demon Ascension: when Workshop queue is empty, level Bile Demons to Lv4-6 in CombatPit
        // so they unlock Gas Cloud AoE + huge HP pool for frontline/killbox drops!
        if (forPit && isBile && lvl < 6 && cp->cplayer->manufactures.numberOfUsedItems == 0
            && (tactics->synergy.trapKillboxWeight >= 55 || tactics->synergy.bastionWeight >= 55
                || tactics->synergy.siegeWeight >= 55 || tactics->synergy.pyroWeight >= 55
                || tactics->synergy.tycoonWeight >= 55 || tactics->synergy.veteranSnowballWeight >= 55)) {
            score += (lvl < 4) ? 165 : 105;
        }

        TraineeCandidate cand;
        cand.creature = c;
        cand.level = lvl;
        cand.hpPercent = hp;
        cand.role = role;
        cand.preferPit = forPit;
        cand.score = score;
        candidates.push_back(cand);
    }

        // v18.5: Run Lv4 Imp Teleport Training cleanly even when there are no idle fighter trainees
        // (previously unreachable behind `if (candidates.empty()) return;` and exhausted `tendancySpeedLeft`).
        auto tryTrainTeleportImp = [&]() {
            if (tendancySpeedLeft <= 0 || trainingCount <= 0 || tactics->situation.heartInDanger
                || tactics->paydayTight || patch::smart_ai::isPrePaydayTrainingFreeze(cp)) {
                return;
            }
            if (tactics->lastImpTrainTick != 0u && tick >= tactics->lastImpTrainTick
                && (tick - tactics->lastImpTrainTick) < 240u) {
                return;
            }
            bool fastImpArch = (tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord
                                || tactics->archetype == PlayerTactics::KeeperArchetype::TempoAggressor
                                || tactics->archetype == PlayerTactics::KeeperArchetype::ShadowRaider
                                || tactics->archetype == PlayerTactics::KeeperArchetype::GoldenTycoon
                                || tactics->archetype == PlayerTactics::KeeperArchetype::SiegeBreaker);
            int minImpTrainGold = (tactics->archetype == PlayerTactics::KeeperArchetype::ShadowRaider
                                   || tactics->archetype == PlayerTactics::KeeperArchetype::GoldenTycoon) ? 4500
                                  : (fastImpArch ? 5000 : 6200);
            int wantTeleportImps = (tactics->gemEconomyOnline
                                    || tactics->archetype == PlayerTactics::KeeperArchetype::ShadowRaider
                                    || tactics->archetype == PlayerTactics::KeeperArchetype::GoldenTycoon) ? 5
                                   : (fastImpArch ? 4 : 3);
            if (cp->cplayer->money < minImpTrainGold) return;

            int totalImps = 0, lv4Imps = 0, trainingImps = 0;
            dk2::CCreature *bestImp = nullptr;
            int bestImpScore = INT32_MIN;
            forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
                if (!ic || !isWorker(ic) || ic->f3C_health <= 0) return true;
                ++totalImps;
                if (ic->level >= 4) {
                    ++lv4Imps;
                    return true;
                }
                if (isValidRoomTag(ic->roomId)) {
                    const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[ic->roomId];
                    if (rm && rm->typeId == kRoomTraining) {
                        ++trainingImps;
                        return true;
                    }
                }
                if (cp->cplayer->hasThingInHand(ic->f0_tagId)) return true;
                if ((ic->stateFlags & 0x00200001u) != 0) return true;
                if (ic->cstate.currentStateId == 0xD8 || ic->cstate.currentStateId == 0x4C) return true;
                if (creatureHealthPercent(ic) < 75) return true;
                int sc = (int) ic->level * 100 + (ic->cstate.sub_478A20() == 5 ? 80 : 0);
                if (sc > bestImpScore) {
                    bestImpScore = sc;
                    bestImp = ic;
                }
                return true;
            });
            int maxTrainImps = (totalImps >= 8) ? 2 : 1;
            if (bestImp && totalImps >= 5 && lv4Imps < wantTeleportImps && trainingImps < maxTrainImps) {
                dk2::CRoom *trainRoom = nullptr;
                for (int ti = 0; ti < trainingCount; ++ti) {
                    if (roomHasFreeSpot(trainingRooms[ti])) {
                        trainRoom = trainingRooms[ti];
                        break;
                    }
                }
                uint16_t dx = 0, dy = 0;
                if (trainRoom && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, bestImp, trainRoom, dx, dy)
                    && safeMoveCreatureToTile(cp, bestImp, dx, dy, "imp-lv4-train")) {
                    tactics->lastImpTrainTick = tick;
                    ++tactics->impLv4TrainDispatches;
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] imp-lv4-train: player=%d tick=%u tag=%d lvl=%d -> TrainingRoom(%u,%u) (lv4Imps=%d/%d total=%d)",
                          (int) cp->cplayer->f0_tagId, tick, (int) bestImp->f0_tagId, (int) bestImp->level,
                          (unsigned) dx, (unsigned) dy, lv4Imps, wantTeleportImps, totalImps);
                }
            }
        };

        // v27.0 Pro Imp Macro + Audit Fix (3.6): When Training Room exists & gold >= 8k in peacetime,
        // prioritize leveling 2 Imps to Lv 4 (Teleport!) BEFORE filling all slots with fighters!
        if (!distantSkirmish && trainingCount > 0 && cp->cplayer->money >= 8000) {
            tryTrainTeleportImp();
        }
        if (candidates.empty()) {
            // v27.0 + v28.0 Phase F11 (#58): Require >= 150t alone in pit (pitSoloSinceTick[pi]) before
            // pulling a solo creature out so we don't yank fighters whose partner stepped out briefly to eat!
            bool soloEvacOffCd = (tactics->lastArenaRotateTick == 0u || tick < tactics->lastArenaRotateTick
                                  || (tick - tactics->lastArenaRotateTick) >= 90u);
            for (int pi = 0; pi < pitCount && tendancySpeedLeft > 0; ++pi) {
                dk2::CRoom *pit = combatPits[pi];
                int mCnt = 0, rCnt = 0, pMin = 99, pMax = 0;
                inspectRoomRoles(cp, pit, mCnt, rCnt, &pMin, &pMax);
                if (mCnt + rCnt == 1) {
                    if (pi < 4) {
                        if (tactics->pitSoloSinceTick[pi] == 0u || tick < tactics->pitSoloSinceTick[pi]) {
                            tactics->pitSoloSinceTick[pi] = tick;
                        }
                        if ((tick - tactics->pitSoloSinceTick[pi]) < 150u) continue;
                    }
                    if (!soloEvacOffCd) continue;
                    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                        if (!isLivingCombatCreature(c) || !c->_belongsTo(cp->cplayer->f0_tagId)) continue;
                        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                        if ((c->stateFlags & 0x00200001u) != 0) continue;
                        if (c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xD8) continue;
                        if (!creatureIsInRoom(cp, c, pit)) continue;
                        uint16_t dx = 0, dy = 0;
                        const char *dn = nullptr;
                        dk2::CRoom *rm = nullptr;
                        if ((isWarlockCreature(c) || isHeroWizard(c)) && playerHasPendingResearch(cp)
                            && cp->cplayer->findRoomOfType(CRoom_typeId_Library, &rm) != 0 && rm && !rm->destroyed
                            && roomHasFreeSpot(rm) && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, rm, dx, dy)) {
                            dn = "Library";
                        } else if (cp->cplayer->findRoomOfType(kRoomLair, &rm) != 0 && rm && !rm->destroyed
                                   && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, rm, dx, dy)) {
                            dn = "Lair";
                        } else if (cp->cplayer->findRoomOfType(kRoomHatchery, &rm) != 0 && rm && !rm->destroyed
                                   && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, rm, dx, dy)) {
                            dn = "Hatchery";
                        }
                        if (dn && safeMoveCreatureToTile(cp, c, dx, dy, "arena-solo-evac")) {
                            tactics->lastArenaRotateTick = tick;
                            if (pi < 4) tactics->pitSoloSinceTick[pi] = 0u;
                            recordTagCooldown(tactics->arenaRotateCooldowns, 12,
                                              tactics->arenaRotateCooldownNext, c->f0_tagId, tick, true);
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] arena-rotation: player=%d tick=%u rotated solo tag=%d(lvl=%d) out of CombatPit(slabs=%u) reason=solo-no-cands -> %s(%u,%u)",
                                  (int) cp->cplayer->f0_tagId, tick, (int) c->f0_tagId, (int) c->level,
                                  (unsigned) pit->size, dn, (unsigned) dx, (unsigned) dy);
                        }
                        break;
                    }
                } else if (pi < 4) {
                    tactics->pitSoloSinceTick[pi] = 0u;
                }
            }
            tryTrainTeleportImp();
            return tendancySpeedLeft;
        }

    // v13.5 + v27.0 smart-arena-rotation: role-strict partner tracking (separate Melee vs Ranged counts!)
    bool arenaRot = smartArenaRotation();
    if (arenaRot && pitCount > 0) {
        int waitingNovices = 0;
        int waitingRangedNovices = 0;
        int waitingRangedAll = 0;
        int waitingMeleeNovices = 0;
        int waitingHighLvl = 0;
        int waitingMeleeByLevel[11] = {};
        int waitingRangedByLevel[11] = {};
        for (const TraineeCandidate &c : candidates) {
            if (!c.preferPit) continue;
            if (c.role == DropRole::RangedOrMagic) ++waitingRangedAll;
            if (c.level <= 3) {
                ++waitingNovices;
                if (c.role == DropRole::RangedOrMagic) ++waitingRangedNovices;
                else ++waitingMeleeNovices;
            }
            if (c.level >= 5) ++waitingHighLvl;
            if (c.level >= 1 && c.level <= 10) {
                if (c.role == DropRole::RangedOrMagic) ++waitingRangedByLevel[c.level];
                else ++waitingMeleeByLevel[c.level];
            }
        }

        // v27.0 Live-Spectator Fix: Shorter pull-out window (60t = 3s) and faster Melee<->Warlock batch swap
        // (360t = 18s) so Warlocks reliably get full sparring batches without EVER mixing Melee & Ranged!
        bool rotateOffCd = (tactics->lastArenaRotateTick == 0u || tick < tactics->lastArenaRotateTick
                            || (tick - tactics->lastArenaRotateTick) >= 60u);
        if (rotateOffCd && tendancySpeedLeft > 0) {
            for (int pi = 0; pi < pitCount; ++pi) {
                dk2::CRoom *pit = combatPits[pi];
                int meleeCnt = 0;
                int rangedCnt = 0;
                int pitMinLvl = 99;
                int pitMaxLvl = 0;
                inspectRoomRoles(cp, pit, meleeCnt, rangedCnt, &pitMinLvl, &pitMaxLvl);
                int totalInPit = meleeCnt + rangedCnt;
                // v28.0 Phase F11 (#58): Track per-pit solo duration (up to 4 pits) with wrap guard!
                bool soloGraceElapsed = true;
                if (totalInPit == 1) {
                    if (pi < 4) {
                        if (tactics->pitSoloSinceTick[pi] == 0u || tick < tactics->pitSoloSinceTick[pi]) {
                            tactics->pitSoloSinceTick[pi] = tick;
                        }
                        soloGraceElapsed = ((tick - tactics->pitSoloSinceTick[pi]) >= 150u);
                    }
                } else if (pi < 4) {
                    tactics->pitSoloSinceTick[pi] = 0u;
                }
                // Strictly check SAME-ROLE waiting partner when separateRoles is ON!
                // Previously counting Melee knights as "partners" for a solo Warlock left the lone Warlock
                // stuck inside the CombatPit forever blocking all Melee fighters!
                bool hasPartnerWaiting = false;
                for (int lv = std::max(1, pitMaxLvl - 5); lv <= std::min(10, pitMaxLvl + 5); ++lv) {
                    int eligibleCount = 0;
                    if (!separateRoles) {
                        eligibleCount = waitingMeleeByLevel[lv] + waitingRangedByLevel[lv];
                    } else if (rangedCnt > 0 && meleeCnt == 0) {
                        eligibleCount = waitingRangedByLevel[lv];
                    } else if (meleeCnt > 0 && rangedCnt == 0) {
                        eligibleCount = waitingMeleeByLevel[lv];
                    }
                    if (eligibleCount > 0) {
                        hasPartnerWaiting = true;
                        break;
                    }
                }
                // 1) Whenever ANY single creature sits alone in CombatPit >= 150t with NO eligible sparring partner, pull it out!
                // 2) Clean Role-Batch Turn Rotation (ZERO mixing!): on a 1-pit base, when Melee has reached Lv4+
                //    (or trained for >= 360t) while >= 2 Ranged/Warlocks (incl. >= 1 Lv1-3 novice) wait outside,
                //    rotate the Melee batch out so Warlocks/Ranged train together! Once Warlocks reach Lv4+, return to Library!
                bool soloAloneInPit = (totalInPit == 1 && !hasPartnerWaiting && soloGraceElapsed);
                bool soloRoleBlocker = (pitCount == 1 && pit->size < 16 && separateRoles && totalInPit == 1
                                        && meleeCnt == 1 && rangedCnt == 0
                                        && waitingRangedAll >= 2 && waitingMeleeNovices == 0);
                bool batchSwapElapsed = (tactics->lastArenaRotateTick == 0u && tick >= 1800u)
                                        || (tactics->lastArenaRotateTick != 0u && tick >= tactics->lastArenaRotateTick
                                            && (tick - tactics->lastArenaRotateTick) >= (pitMinLvl >= 4 ? 240u : 360u));
                // v28.0 Phase F7 + F8 (#36): Pairwise O(N^2) check over ALL waiting ranged candidates (so
                // DarkAngel Lv7 at [0] never hides a compatible Warlock Lv1 + Warlock Lv2 pair at [1]+[2]!).
                bool hasCompatibleRangedPair = false;
                if (waitingRangedAll >= 2 && waitingRangedNovices >= 1) {
                    dk2::CCreature *waitR[16] = {};
                    int nWaitR = 0;
                    for (const TraineeCandidate &rc : candidates) {
                        if (!rc.preferPit || rc.role != DropRole::RangedOrMagic) continue;
                        if (nWaitR < 16) waitR[nWaitR++] = rc.creature;
                    }
                    for (int a = 0; a < nWaitR && !hasCompatibleRangedPair; ++a) {
                        for (int b = a + 1; b < nWaitR; ++b) {
                            if (areCombatPitBuddiesCompatible(waitR[a]->typeId, (int) waitR[a]->level,
                                                              waitR[b]->typeId, (int) waitR[b]->level, true)) {
                                hasCompatibleRangedPair = true;
                                break;
                            }
                        }
                    }
                }
                bool swapMeleeForWarlocks = (pitCount == 1 && separateRoles && meleeCnt > 0 && rangedCnt == 0
                                             && hasCompatibleRangedPair && batchSwapElapsed);
                bool graduateWarlocksToLib = (pitCount == 1 && separateRoles && rangedCnt > 0 && meleeCnt == 0
                                              && pitMinLvl >= 4
                                              && (playerHasPendingResearch(cp) || waitingMeleeNovices >= 2));
                if (soloAloneInPit || soloRoleBlocker || swapMeleeForWarlocks || graduateWarlocksToLib) {
                    int maxEvacBatch = (swapMeleeForWarlocks || graduateWarlocksToLib)
                                       ? std::min<int>(totalInPit, (int) tendancySpeedLeft)
                                       : 1;
                    int rotatedNow = 0;
                    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                        if (rotatedNow >= maxEvacBatch || tendancySpeedLeft <= 0) break;
                        if (!isLivingCombatCreature(c) || !c->_belongsTo(cp->cplayer->f0_tagId)) continue;
                        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                        if ((c->stateFlags & 0x00200001u) != 0) continue;
                        if (c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xD8) continue;
                        if (!creatureIsInRoom(cp, c, pit)) continue;
                        uint16_t destX = 0;
                        uint16_t destY = 0;
                        const char *destName = nullptr;
                        if ((isWarlockCreature(c) || isHeroWizard(c)) && playerHasPendingResearch(cp)) {
                            dk2::CRoom *lib = nullptr;
                            if (cp->cplayer->findRoomOfType(CRoom_typeId_Library, &lib) != 0 && lib
                                && !lib->destroyed && roomHasFreeSpot(lib)
                                && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, lib, destX, destY)) {
                                destName = "Library";
                            }
                        }
                        if (!destName) {
                            // v28.0 Phase F7: Prefer a Lair with free bed capacity before falling back to a full Lair!
                            dk2::CRoom *freeLair = nullptr;
                            dk2::CRoom *anyLair = nullptr;
                            uint16_t lrTag = cp->cplayer->roomList;
                            for (int lg = 0; lg < 128 && isValidRoomTag(lrTag); ++lg) {
                                dk2::CRoom *lr = (dk2::CRoom *) dk2::sceneObjects[lrTag];
                                uint16_t nextLr = lr->playerRoomListNodeY;
                                if (!lr->destroyed && !lr->beingDeleted && lr->playerId == cp->cplayer->f0_tagId
                                    && lr->typeId == kRoomLair) {
                                    if (!anyLair) anyLair = lr;
                                    if (!freeLair && roomHasFreeSpot(lr)) freeLair = lr;
                                }
                                if (nextLr == lrTag) break;
                                lrTag = nextLr;
                            }
                            dk2::CRoom *pickLair = freeLair ? freeLair : anyLair;
                            if (pickLair && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, pickLair, destX, destY)) {
                                destName = "Lair";
                            }
                        }
                        if (!destName) {
                            dk2::CRoom *hatch = nullptr;
                            if (cp->cplayer->findRoomOfType(kRoomHatchery, &hatch) != 0 && hatch
                                && !hatch->destroyed
                                && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, hatch, destX, destY)) {
                                destName = "Hatchery";
                            }
                        }
                        if (!destName) {
                            dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
                            if (heart && findValidDropTileAroundPoint(cp->world, cp->cplayer->f0_tagId, c,
                                                                      heart->x, heart->y, 2, destX, destY)) {
                                destName = "DungeonHeart";
                            }
                        }
                        if (destName && safeMoveCreatureToTile(cp, c, destX, destY, "arena-rotation")) {
                            ++rotatedNow;
                            ++tactics->arenaNoviceRotations;
                            recordTagCooldown(tactics->arenaRotateCooldowns, 12,
                                              tactics->arenaRotateCooldownNext,
                                              c->f0_tagId, tick, true);
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] arena-rotation: player=%d tick=%u rotated tag=%d(lvl=%d) "
                                  "out of CombatPit(roomTag=%u,slabs=%u) reason=%s -> %s(%u,%u)",
                                  cp->cplayer->f0_tagId, tick, c->f0_tagId, (int) c->level,
                                  (unsigned) pit->f0_tagId, (unsigned) pit->size,
                                  swapMeleeForWarlocks ? "batch-for-warlocks"
                                                       : (graduateWarlocksToLib ? "warlocks-lv4-to-lib" : "solo-evac"),
                                  destName, (unsigned) destX, (unsigned) destY);
                        }
                    }
                    if (rotatedNow > 0) {
                        if (pi < 4) tactics->pitSoloSinceTick[pi] = 0u;
                        // Only advance lastArenaRotateTick once the whole batch is cleared so multi-unit
                        // swaps finish cleanly on the next tick if tendancySpeedLeft ran out!
                        if (rotatedNow >= totalInPit) {
                            tactics->lastArenaRotateTick = tick;
                        }
                        break;
                    }
                }
            }
        }

        // v26.0 Wave 4H-B/C (#73 / #12): Archetype-tuned frontline melee tank quota (PyroDespot 35%,
        // ArcaneOverlord 30%, others 25%) + Salamander/BlackKnight training priority for PyroDespot!
        int totMeleeAr = 0, totCombatAr = 0;
        for (dk2::CCreature *ac : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(ac)) continue;
            ++totCombatAr;
            if (creatureDropRole(ac) == DropRole::Melee) ++totMeleeAr;
        }
        int wantMeleePctAr = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::PyroDespot) ? 35
                             : ((tactics && tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord) ? 30 : 25);
        bool needFrontlineTanksAr = (totCombatAr >= 6 && totMeleeAr * 100 < totCombatAr * wantMeleePctAr);
        bool isPyroAr = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::PyroDespot);

        // Re-score CombatPit candidates to lift army average level (avgLv) instead of
        // letting a lone lvl 6-8 veteran monopolize the pit while novices sit idle.
        for (TraineeCandidate &cand : candidates) {
            // v27.0 Live-Spectator Fix: Give Lv 1-3 Warlocks/Wizards high training priority (+280) so they
            // aren't starved out by Lv 4-5 Black Knights — leveling them to Lv 4+ makes Library research 2-3x faster!
            if (cand.creature && cand.level <= 3
                && (isWarlockCreature(cand.creature) || isHeroWizard(cand.creature))) {
                cand.score += 280;
            }
            if (needFrontlineTanksAr && cand.role == DropRole::Melee) {
                cand.score += 180;
            }
            if (isPyroAr && cand.creature
                && (cand.creature->typeId == 11u || cand.creature->typeId == 39u || cand.creature->typeId == 22u)) {
                cand.score += 110;
            }
            if (!cand.preferPit) continue;
            bool matchesExistingPit = false;
            bool hasEmptyPit = false;
            for (int pi = 0; pi < pitCount; ++pi) {
                dk2::CRoom *pit = combatPits[pi];
                if (!roomHasFreeSpot(pit)) continue;
                int meleeCnt = 0, rangedCnt = 0, pitMinLvl = 99, pitMaxLvl = 0;
                inspectRoomRoles(cp, pit, meleeCnt, rangedCnt, &pitMinLvl, &pitMaxLvl);
                if (meleeCnt + rangedCnt == 0) {
                    hasEmptyPit = true;
                } else {
                    bool roleOk = !separateRoles
                                  || (cand.role == DropRole::Melee && rangedCnt == 0)
                                  || (cand.role == DropRole::RangedOrMagic && meleeCnt == 0);
                    if (roleOk && std::abs(cand.level - pitMaxLvl) <= 3 && std::abs(cand.level - pitMinLvl) <= 3) {
                        matchesExistingPit = true;
                    }
                }
            }
            if (matchesExistingPit) {
                cand.score += (cand.level <= 3) ? 380 : 220;
            } else if (hasEmptyPit && waitingNovices >= 2) {
                if (cand.level <= 3) {
                    // Prioritize novices so two novices pair up immediately and raise avgLv.
                    cand.score += 300 + (4 - cand.level) * 40;
                } else if (cand.level >= 5 && waitingHighLvl < 2) {
                    // Solo veteran with no sparring peer yields the empty pit to novices.
                    cand.score -= 350;
                }
            }
        }
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const TraineeCandidate &a, const TraineeCandidate &b) {
                  return a.score > b.score;
              });

    int movesLimit = distantSkirmish
                     ? 1
                     : (smartDoctrinePlanner()
                        ? ((pitCount > 0 && !hasRealCombatImpl(cp))
                           ? std::min<int>(8, (int) tendancySpeedLeft)
                           : ((cp->cplayer->money >= 25000 || pitCount > 0)
                              ? std::min<int>(4, (int) tendancySpeedLeft)
                              : std::min<int>(2, (int) tendancySpeedLeft)))
                        : std::min<int>(4, (int) tendancySpeedLeft));
    tactics->drillAttempted = true;
    tactics->lastDrillTick = tick;
    int movesDone = 0;
    for (const TraineeCandidate &cand : candidates) {
        if (movesDone >= movesLimit || tendancySpeedLeft <= 0) break;
        if (arenaRot && wasTagOnCooldown(tactics->arenaRotateCooldowns, 12, cand.creature->f0_tagId, tick, 150u)) {
            continue;
        }

        dk2::CRoom *chosenRoom = nullptr;
        if (cand.preferPit) {
            dk2::CRoom *emptyPit = nullptr;
            dk2::CRoom *sameRolePit = nullptr;
            dk2::CRoom *looseRolePit = nullptr;
            dk2::CRoom *anyFreePit = nullptr;
            for (int i = 0; i < pitCount; ++i) {
                dk2::CRoom *pit = combatPits[i];
                if (!roomHasFreeSpot(pit)) continue;
                if (!anyFreePit) anyFreePit = pit;
                int meleeCnt = 0;
                int rangedCnt = 0;
                int pitMinLvl = 99;
                int pitMaxLvl = 0;
                inspectRoomRoles(cp, pit, meleeCnt, rangedCnt, &pitMinLvl, &pitMaxLvl);
                // v28.0 Phase F1 (#10) Combat Pit Buddy System: unified areCombatPitBuddiesCompatible() at BOTH
                // non-empty and empty pit sites! Allow up to 2.8x for Lv<=4 or when Heal+mana>=45% (unblocks
                // BlackKnight Lv2 + Mistress/Salamander!), keeping strict <= 2.2x against Lv5+ veteran oneshots!
                bool hasPitHeal45 = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3
                                     && cp->cplayer->maxMana > 0
                                     && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 45);
                bool buddyPowerMatch = true;
                if (meleeCnt + rangedCnt > 0) {
                    for (dk2::CCreature *pc : safeOwnedCreatures(cp->cplayer)) {
                        if (!pc || pc->roomId != pit->f0_tagId || !isLivingCombatCreature(pc)) continue;
                        if ((pc->stateFlags & 0x00008000u) == 0u && pc->isInBattleFlag == 0) continue;  // skip rim spectators!
                        bool allow28x = (std::max(cand.level, (int) pc->level) <= 4) || hasPitHeal45;
                        if (!areCombatPitBuddiesCompatible(cand.creature->typeId, cand.level,
                                                           pc->typeId, (int) pc->level, allow28x)) {
                            buddyPowerMatch = false;
                            break;
                        }
                    }
                }
                bool levelMatch = (meleeCnt + rangedCnt == 0)
                                  || (buddyPowerMatch && std::abs(cand.level - pitMaxLvl) <= 5 && std::abs(cand.level - pitMinLvl) <= 5);
                if (meleeCnt == 0 && rangedCnt == 0) {
                    if (!emptyPit) emptyPit = pit;
                } else if (cand.role == DropRole::Melee && rangedCnt == 0) {
                    if (levelMatch && !sameRolePit) sameRolePit = pit;
                    else if (!arenaFirstEco && buddyPowerMatch && !looseRolePit) looseRolePit = pit;
                } else if (cand.role == DropRole::RangedOrMagic && meleeCnt == 0) {
                    if (levelMatch && !sameRolePit) sameRolePit = pit;
                    else if (!arenaFirstEco && buddyPowerMatch && !looseRolePit) looseRolePit = pit;
                }
            }
            if (!sameRolePit && looseRolePit && (!arenaFirstEco || cand.level >= 4)) {
                sameRolePit = looseRolePit;
            }
            if (separateRoles) {
                // v27.0 + v28.0 Phase F1 (#10): STRICTLY NEVER mix Melee and Ranged/Magic in the same CombatPit,
                // AND require >= 1 same-role Buddy via unified areCombatPitBuddiesCompatible()!
                if (sameRolePit) {
                    chosenRoom = sameRolePit;
                } else if (emptyPit) {
                    bool hasPitHeal45E = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3
                                          && cp->cplayer->maxMana > 0
                                          && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 45);
                    int sameRolePeers = 0;
                    bool passedSelf = false;
                    for (const TraineeCandidate &peer : candidates) {
                        if (peer.creature == cand.creature) { passedSelf = true; continue; }
                        if (!passedSelf || !peer.preferPit) continue;
                        if (peer.role != cand.role) continue;
                        bool allow28xE = (std::max(cand.level, peer.level) <= 4) || hasPitHeal45E;
                        if (!areCombatPitBuddiesCompatible(cand.creature->typeId, cand.level,
                                                           peer.creature->typeId, peer.level, allow28xE)) continue;
                        if (arenaRot && wasTagOnCooldown(tactics->arenaRotateCooldowns, 12, peer.creature->f0_tagId, tick, 150u)) {
                            continue;
                        }
                        ++sameRolePeers;
                    }
                    // v28.0 Phase F9 (#49d): Avoid dropping a lone fighter into an empty Pit without budget for
                    // the 2nd partner (only enforce >=2 budget when cp->tendancySpeed >= 3 so speed==2 never deadlocks!).
                    bool canPairThisTick = (cp->tendancySpeed < 3)
                                           || (tendancySpeedLeft >= 2 && (movesLimit - movesDone) >= 2);
                    if (sameRolePeers >= 1 && canPairThisTick) {
                        chosenRoom = emptyPit;
                    }
                }
                if (!chosenRoom && anyFreePit
                    && shouldLogThrottled(tactics->arenaLogSet, tactics->lastArenaLogTick, tick, 300u)) {
                    aiLog("[smart_ai] arena-dispatch skip: player=%d tick=%u tag=%d(%s,lvl=%d) "
                          "reason=pit-role-separation",
                          cp->cplayer->f0_tagId, tick, cand.creature->f0_tagId,
                          dropRoleName(cand.role), cand.level);
                }
            } else {
                chosenRoom = anyFreePit;
            }
        } else {
            dk2::CRoom *sameRoleRoom = nullptr;
            dk2::CRoom *emptyRoom = nullptr;
            dk2::CRoom *anyFreeRoom = nullptr;
            for (int i = 0; i < trainingCount; ++i) {
                dk2::CRoom *tr = trainingRooms[i];
                if (!roomHasFreeSpot(tr)) continue;
                if (!anyFreeRoom) anyFreeRoom = tr;
                if (separateRoles) {
                    int meleeCnt = 0;
                    int rangedCnt = 0;
                    inspectRoomRoles(cp, tr, meleeCnt, rangedCnt);
                    if (meleeCnt == 0 && rangedCnt == 0) {
                        if (!emptyRoom) emptyRoom = tr;
                    } else if (cand.role == DropRole::Melee && rangedCnt == 0) {
                        if (!sameRoleRoom) sameRoleRoom = tr;
                    } else if (cand.role == DropRole::RangedOrMagic && meleeCnt == 0) {
                        if (!sameRoleRoom) sameRoleRoom = tr;
                    }
                }
            }
            if (separateRoles) {
                chosenRoom = sameRoleRoom ? sameRoleRoom : (emptyRoom ? emptyRoom : anyFreeRoom);
            } else {
                chosenRoom = anyFreeRoom;
            }
        }

        if (!chosenRoom) continue;

        uint16_t dropX = 0;
        uint16_t dropY = 0;
        if (!findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, cand.creature, chosenRoom,
                                   dropX, dropY)) {
            continue;
        }

        bool moved = safeMoveCreatureToTile(cp, cand.creature, dropX, dropY, "arena-dispatch");
        recordTagCooldown(tactics->arenaCreatureCooldowns,
                          (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                          tactics->arenaCreatureCooldownNext,
                          cand.creature->f0_tagId, tick, moved);
        if (moved) {
            ++movesDone;
            --tendancySpeedLeft;
            recordFocusAction(*tactics, PlayerTactics::FocusKind::Train, tick);
            aiLog("[smart_ai] arena-dispatch: player=%d tick=%u tag=%d lvl=%d hp=%d%% role=%s "
                  "-> %s(roomTag=%u) at %u,%u",
                  cp->cplayer->f0_tagId, tick, cand.creature->f0_tagId, cand.level,
                  cand.hpPercent, dropRoleName(cand.role),
                  cand.preferPit ? "CombatPit" : "TrainingRoom",
                  (unsigned) chosenRoom->f0_tagId, (unsigned) dropX, (unsigned) dropY);
        }
    }

    tryTrainTeleportImp();

    return tendancySpeedLeft;
}
char patch::smart_ai::tickArenaCare(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartArenaTactics()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();

    // Emergency evacuation of CombatPit fighters when base is under real attack or siege alarm is active.
    // Friendly sparring inside CombatPit does not trigger evacuation.
    // v25.0: Exact logical complement of dispatchSmartArenaTraining() — evacuates CombatPit on real
    // emergency (Heart danger, siege, CTA, small army, or >33% fighting), NOT on minor distant skirmishes!
    bool combatEmergency = isArenaCombatEmergency(cp, tactics);
    if (combatEmergency) {
        bool evacOffCd = (tactics->lastArenaCombatEvacTick == 0u || tick < tactics->lastArenaCombatEvacTick
                          || (tick - tactics->lastArenaCombatEvacTick) >= 60u);
        if (evacOffCd) {
            tactics->lastArenaCombatEvacTick = tick;
            struct PitEvacCand {
                dk2::CCreature *creature = nullptr;
                int score = 0;
                int hp = 100;
            };
            std::vector<PitEvacCand> pitFighters;
            int minCombatHp = (arenaLowHpPercent() > 0) ? arenaLowHpPercent() : 25;
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(c)) continue;
                if (!isCreatureInCombatPit(c)) continue;
                if (!c->_belongsTo(cp->cplayer->f0_tagId)) continue;
                if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                if ((c->stateFlags & 0x00200001u) != 0) continue;
                if (c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xD8
                    || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52) continue;
                int hp = creatureHealthPercent(c);
                if (hp <= minCombatHp) continue;
                pitFighters.push_back({c, creatureCombatScore(c), hp});
            }
            if (!pitFighters.empty()) {
                std::sort(pitFighters.begin(), pitFighters.end(),
                          [](const PitEvacCand &a, const PitEvacCand &b) {
                              return a.score > b.score;
                          });

                uint16_t rallyX = 0;
                uint16_t rallyY = 0;
                const char *evacReason = "threat";
                if (getNumberOfEventTasks(cp) > 0) {
                    int idx = getCurrentEventTask(cp);
                    if (idx >= 0 && idx < 3 && (cp->respondToAttack[idx].x != 0 || cp->respondToAttack[idx].y != 0)) {
                        rallyX = cp->respondToAttack[idx].x;
                        rallyY = cp->respondToAttack[idx].y;
                    }
                }
                if (rallyX == 0 && rallyY == 0 && tactics->siegeAlarmActive
                    && (tactics->siegeAlarmX != 0 || tactics->siegeAlarmY != 0)) {
                    rallyX = tactics->siegeAlarmX;
                    rallyY = tactics->siegeAlarmY;
                    evacReason = tactics->siegeAlarmReason ? tactics->siegeAlarmReason : "siege";
                }
                if (rallyX == 0 && rallyY == 0) {
                    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
                    if (heart) {
                        rallyX = heart->x;
                        rallyY = heart->y;
                        evacReason = "heart-defense";
                    }
                }

                int movedCount = 0;
                int evacMax = std::min<int>(2, (int) tendancySpeedLeft);
                for (const PitEvacCand &cand : pitFighters) {
                    if (movedCount >= evacMax || tendancySpeedLeft <= 0) break;
                    uint16_t dropX = 0;
                    uint16_t dropY = 0;
                    bool foundDrop = (rallyX != 0 || rallyY != 0)
                                     && findValidDropTileAroundPoint(cp->world, cp->cplayer->f0_tagId,
                                                                     cand.creature, rallyX, rallyY, 3,
                                                                     dropX, dropY);
                    if (!foundDrop) {
                        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
                        if (heart) {
                            foundDrop = findValidDropTileAroundPoint(cp->world, cp->cplayer->f0_tagId,
                                                                     cand.creature, heart->x, heart->y, 3,
                                                                     dropX, dropY);
                        }
                    }
                    if (!foundDrop) continue;
                    bool moved = safeMoveCreatureToTile(cp, cand.creature, dropX, dropY, "arena-combat-evac");
                    recordTagCooldown(tactics->arenaCreatureCooldowns,
                                      (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                                      tactics->arenaCreatureCooldownNext,
                                      cand.creature->f0_tagId, tick, moved);
                    if (moved) {
                        ++movedCount;
                        --tendancySpeedLeft;
                        tactics->arenaCombatEvacUntilTick = tick + 180u;
                        aiLog("[smart_ai] arena-care: combat-evac player=%d tick=%u tag=%d lvl=%d hp=%d%% "
                              "-> (%u,%u) reason=%s",
                              cp->cplayer->f0_tagId, tick, cand.creature->f0_tagId,
                              (int) cand.creature->level, cand.hp,
                              (unsigned) dropX, (unsigned) dropY, evacReason);
                    }
                }
                if (movedCount > 0) {
                    return tendancySpeedLeft;
                }
            }
        }
    }

    if (arenaLowHpPercent() <= 0) return tendancySpeedLeft;

    // v27.0 Gold-Control Training Unload & Door Lock:
    // Whenever gold < 4,000g or Payday is tight (isPrePaydayTrainingFreeze), immediately evacuate creatures
    // out of paid Training Room into Library / Workshop / free CombatPit / GuardPost / Lair / Hatchery,
    // and lock any dedicated Training Room entrance door (unlocking cleanly once gold >= 8,000g!).
    bool trainFreezeNow = patch::smart_ai::isPrePaydayTrainingFreeze(cp);
    if (!combatEmergency && (tactics->lastPrePaydayUnloadTick == 0u || tick < tactics->lastPrePaydayUnloadTick
                             || (tick - tactics->lastPrePaydayUnloadTick) >= 60u)) {
        if (trainFreezeNow && tendancySpeedLeft > 0) {
            tactics->lastPrePaydayUnloadTick = tick;
            dk2::CRoom *freePit = nullptr;
            dk2::CRoom *freeLib = nullptr;
            dk2::CRoom *freeWksp = nullptr;
            dk2::CRoom *freeGuard = nullptr;
            dk2::CRoom *freeLair = nullptr;
            dk2::CRoom *freeHatch = nullptr;
            int traineesStillInRoom = 0;
            forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *r) {
                if (!r || r->functional == 0) return;
                if (r->typeId == CRoom_typeId_unk_7) traineesStillInRoom += (int) r->usedCapacity;
                if (!roomHasFreeSpot(r)) return;
                if (r->typeId == CRoom_typeId_CombatPit && r->size >= 12u && !freePit) freePit = r;
                else if (r->typeId == CRoom_typeId_Library && !freeLib) freeLib = r;
                else if (r->typeId == CRoom_typeId_Workshop && !freeWksp) freeWksp = r;
                else if (r->typeId == CRoom_typeId_GuardPost && !freeGuard) freeGuard = r;
                else if (r->typeId == CRoom_typeId_unk_2 && !freeLair) freeLair = r;
                else if (r->typeId == CRoom_typeId_Hatchery && !freeHatch) freeHatch = r;
            });
            int unloaded = 0;
            int maxUnload = std::min<int>(4, (int) tendancySpeedLeft);
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (unloaded >= maxUnload || tendancySpeedLeft <= 0) break;
                if (!c || !c->creatureData || c->f3C_health <= 0) continue;
                if (!c->_belongsTo(cp->cplayer->f0_tagId) || cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                if ((c->stateFlags & 0x00200001u) != 0 || c->isInBattleFlag != 0) continue;
                if (!isValidRoomTag(c->roomId)) continue;
                const dk2::CRoom *curRm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                if (!curRm || curRm->destroyed || curRm->typeId != CRoom_typeId_unk_7) continue;

                // Audit Fix (3.2): Also unload Imps burning gold inside Training Room so traineesStillInRoom hits 0
                // and the dedicated Training Room door can cleanly lock!
                if (isWorker(c)) {
                    dk2::Pos2us *hh = cp->cplayer->getDungeonHeartPosition();
                    uint16_t hxD = 0, hyD = 0;
                    if (hh && findValidDropTileAroundPoint(cp->world, cp->cplayer->f0_tagId, c,
                                                           hh->x, hh->y, 3, hxD, hyD)
                        && safeMoveCreatureToTile(cp, c, hxD, hyD, "low-gold-train-unload")) {
                        ++unloaded;
                        --tendancySpeedLeft;
                    }
                    continue;
                }

                dk2::CRoom *dest = nullptr;
                bool canPit = (freePit && !isSkeletonCreature(c)
                               && (!isVampireCreature(c) || c->level >= 4)
                               && creatureHealthPercent(c) >= 65);
                if (canPit && arenaSeparateRoles()) {
                    int mCnt = 0, rCnt = 0;
                    inspectRoomRoles(cp, freePit, mCnt, rCnt, nullptr, nullptr);
                    DropRole cr = creatureDropRole(c);
                    // Audit Fix (3.2): Require at least 1 same-role peer in freePit so arena-solo-evac
                    // does not immediately yank a lone fighter back out 20t later!
                    if ((cr == DropRole::Melee && (rCnt > 0 || mCnt == 0))
                        || (cr == DropRole::RangedOrMagic && (mCnt > 0 || rCnt == 0))) {
                        canPit = false;
                    }
                }
                if (freeLib && (isWarlockCreature(c) || isHeroWizard(c)) && playerHasPendingResearch(cp)) {
                    dest = freeLib;
                } else if (freeWksp && isWorkshopSpecialist(c) && cp->cplayer->manufactures.numberOfUsedItems > 0) {
                    dest = freeWksp;
                } else if (canPit) {
                    dest = freePit;
                } else if (freeGuard && c->typeId != CCreature_typeId_BlackKnight) {
                    dest = freeGuard;
                } else if (freeLib && creatureHasJob(c, kJobResearch) && playerHasPendingResearch(cp)) {
                    dest = freeLib;
                } else if (freeWksp && creatureHasJob(c, kJobManufacture)) {
                    dest = freeWksp;
                } else if (freeLair) {
                    dest = freeLair;
                } else if (freeHatch) {
                    dest = freeHatch;
                }
                if (!dest) continue;
                uint16_t dx = 0, dy = 0;
                if (findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, dest, dx, dy)
                    && safeMoveCreatureToTile(cp, c, dx, dy, "low-gold-train-unload")) {
                    if (dest == freePit) {
                        recordTagCooldown(tactics->arenaRotateCooldowns,
                                          (int) (sizeof(tactics->arenaRotateCooldowns) / sizeof(tactics->arenaRotateCooldowns[0])),
                                          tactics->arenaRotateCooldownNext, c->f0_tagId, tick, true);
                    }
                    ++unloaded;
                    --tendancySpeedLeft;
                }
            }
            // Lock any dedicated Training Room entrance door ONLY when Training Room is empty (zero trapped units!)
            if (traineesStillInRoom - unloaded <= 0) {
                uint16_t myTagD = cp->cplayer->f0_tagId;
                uint16_t dTag = (uint16_t) cp->cplayer->ownedDoor_first;
                static const int kDD[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                for (int dg = 0; dg < 64 && dTag > 0 && dTag < 4096u; ++dg) {
                    if (!dk2::sceneObjectsPresent[dTag]) break;
                    dk2::CDoor *door = (dk2::CDoor *) dk2::sceneObjects[dTag];
                    if (!door) break;
                    uint16_t nextD = door->fC_playerNodeY;
                    if (door->f24_playerId == myTagD && door->blueprint == 0 && door->doorLock == 0
                        && !door->v_f28_hasNoHealth()) {
                        int ddx = door->f16_pos.x >> 12, ddy = door->f16_pos.y >> 12;
                        bool adjTrain = false, adjOtherRoom = false;
                        for (int k = 0; k < 4; ++k) {
                            int nx = ddx + kDD[k][0], ny = ddy + kDD[k][1];
                            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) nx, (uint32_t) ny)) continue;
                            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                            uint16_t rtid = nme ? (nme->_roomIdFFF & 0x0FFFu) : 0u;
                            if (isValidRoomTag(rtid)) {
                                dk2::CRoom *nrm = (dk2::CRoom *) dk2::sceneObjects[rtid];
                                if (nrm && nrm->typeId == CRoom_typeId_unk_7) adjTrain = true;
                                else if (nrm) adjOtherRoom = true;
                            }
                        }
                        if (adjTrain && !adjOtherRoom) {
                            door->sub_4A6800(1);
                            aiLog("[smart_ai] low-gold-train-door: player=%d tick=%u LOCKED TrainingRoom door=%u at (%d,%d) gold=%d",
                                  (int) myTagD, tick, (unsigned) door->f0_tagId, ddx, ddy, cp->cplayer->money);
                        }
                    }
                    if (nextD == dTag) break;
                    dTag = nextD;
                }
            }
            if (unloaded > 0) {
                aiLog("[smart_ai] low-gold-train-unload: player=%d tick=%u unloaded=%d gold=%d wage=%d paydayIn=%d",
                      (int) cp->cplayer->f0_tagId, tick, unloaded, cp->cplayer->money,
                      tactics->totalArmyWage, tactics->ticksToPayday);
                return tendancySpeedLeft;
            }
        } else if (!trainFreezeNow && cp->cplayer->money >= 8000) {
            // Gold recovered (>= 8,000g): unlock any dedicated Training Room doors cleanly!
            tactics->lastPrePaydayUnloadTick = tick;
            uint16_t myTagD = cp->cplayer->f0_tagId;
            uint16_t dTag = (uint16_t) cp->cplayer->ownedDoor_first;
            static const int kDD[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
            for (int dg = 0; dg < 64 && dTag > 0 && dTag < 4096u; ++dg) {
                if (!dk2::sceneObjectsPresent[dTag]) break;
                dk2::CDoor *door = (dk2::CDoor *) dk2::sceneObjects[dTag];
                if (!door) break;
                uint16_t nextD = door->fC_playerNodeY;
                if (door->f24_playerId == myTagD && door->blueprint == 0 && door->doorLock != 0
                    && !door->v_f28_hasNoHealth()) {
                    int ddx = door->f16_pos.x >> 12, ddy = door->f16_pos.y >> 12;
                    bool adjTrain = false, adjOtherRoom = false;
                    for (int k = 0; k < 4; ++k) {
                        int nx = ddx + kDD[k][0], ny = ddy + kDD[k][1];
                        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) nx, (uint32_t) ny)) continue;
                        dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                        uint16_t rtid = nme ? (nme->_roomIdFFF & 0x0FFFu) : 0u;
                        if (isValidRoomTag(rtid)) {
                            dk2::CRoom *nrm = (dk2::CRoom *) dk2::sceneObjects[rtid];
                            if (nrm && nrm->typeId == CRoom_typeId_unk_7) adjTrain = true;
                            else if (nrm) adjOtherRoom = true;
                        }
                    }
                    if (adjTrain && !adjOtherRoom) {
                        door->sub_4A6800(0);
                        aiLog("[smart_ai] low-gold-train-door: player=%d tick=%u UNLOCKED TrainingRoom door=%u at (%d,%d) gold=%d",
                              (int) myTagD, tick, (unsigned) door->f0_tagId, ddx, ddy, cp->cplayer->money);
                    }
                }
                if (nextD == dTag) break;
                dTag = nextD;
            }
        }
    }

    int careManaPct = (cp->cplayer->maxMana > 0)
                      ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana), 0, 100)
                      : 0;
    bool hasHealForPit = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3);
    int interval = (hasHealForPit && careManaPct >= 30)
                   ? std::min(15, arenaCareIntervalTicks())
                   : arenaCareIntervalTicks();
    if (tactics->arenaCareAttempted && tick >= tactics->lastArenaCareTick
        && (int32_t) (tick - tactics->lastArenaCareTick) < interval) {
        return tendancySpeedLeft;
    }
    tactics->arenaCareAttempted = true;
    tactics->lastArenaCareTick = tick;

    int lowHpThreshold = arenaLowHpPercent();
    bool arenaRotCare = smartArenaRotation();
    int evacCutoff = arenaRotCare ? std::max(25, lowHpThreshold) : lowHpThreshold;
    // v28.0 Phase E1 + Phase F1 (#10): Balanced proactive CombatPit heal thresholds (65% at >=70% mana,
    // 50% at >=45%, 40% at >=30% or during Horny banking) for continuous 5x5 sparring without mana drain!
    bool hornyBankNow = isHornyManaBankingActive(cp, tactics, tick);
    int proactiveHealCutoff = (!hornyBankNow && careManaPct >= 70)
                              ? std::max(evacCutoff, 65)
                              : ((!hornyBankNow && careManaPct >= 45)
                                 ? std::max(evacCutoff, 50)
                                 : ((careManaPct >= 30)
                                    ? std::max(evacCutoff, 40)
                                    : (arenaRotCare
                                       ? std::max(evacCutoff, 35)
                                       : (smartArenaFirstEconomy() ? std::max(lowHpThreshold, 40) : lowHpThreshold))));
    dk2::CCreature *bestVictim = nullptr;
    int bestVictimHp = 101;
    int bestVictimPriority = -1;
    const char *bestRoomName = "arena";

    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c)) continue;
        if (!c->_belongsTo(cp->cplayer->f0_tagId)) continue;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
        if ((c->stateFlags & 0x00200001u) != 0) continue;  // InHand or CreatureDying
        if (c->cstate.currentStateId == 0xD8 || isHeldCaptiveByEnemy(cp->cplayer, c)) continue;

        bool inArena = false;
        const char *roomLabel = "arena";
        if (isValidRoomTag(c->roomId)) {
            const dk2::CRoom *r = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (r && r->typeId == kRoomCombatPit) {
                inArena = true;
                roomLabel = "CombatPit";
            } else if (r && r->typeId == kRoomTraining) {
                inArena = true;
                roomLabel = "TrainingRoom";
            }
        }
        if (!inArena && (c->stateFlags & 0x00008000u) != 0) {
            inArena = true;
            roomLabel = "CombatPitFighter";
        }
        if (!inArena) continue;

        int hp = creatureHealthPercent(c);
        bool isPitUnit = (strcmp(roomLabel, "TrainingRoom") != 0);
        int cutoff = isPitUnit ? proactiveHealCutoff : lowHpThreshold;
        bool vipPitSave = isPitUnit && (isVampireCreature(c) || isDarkAngelCreature(c)
                                        || isHeroBossCreature(c) || isHeroMonk(c)
                                        || isHeroWizard(c) || c->typeId == 20 /*Fairy*/);
        if (vipPitSave) {
            cutoff = std::max(cutoff, 55);
        }
        if (hp > cutoff) continue;

        int priority = (isPitUnit ? 1000 : 0) + (vipPitSave ? 500 : 0) + (100 - hp) * 10 + (int) c->level;
        if (!bestVictim || priority > bestVictimPriority || (priority == bestVictimPriority && hp < bestVictimHp)) {
            bestVictim = c;
            bestVictimHp = hp;
            bestVictimPriority = priority;
            bestRoomName = roomLabel;
        }
    }

    if (!bestVictim) {
        // v13.5: non-arena critical low-HP (< 25%) combat ally fallback to Lair when Heal
        // is unavailable (low mana / not researched / cooldown) so wounded fighters survive.
        if ((arenaRotCare || smartHealLightningSynergy()) && tendancySpeedLeft > 0
            && !hasRealCombatImpl(cp)
            && (tactics->lastLowHpEvacTick == 0u || tick < tactics->lastLowHpEvacTick
                || (tick - tactics->lastLowHpEvacTick) >= 90u)) {
            int healCost = 0;
            const char *healReason = nullptr;
            bool canHealNow = canPlayerCastSpellNow(cp, kSpellHeal, effectiveManaReserve(cp), healCost, healReason);
            if (!canHealNow) {
                dk2::CCreature *critAlly = nullptr;
                int critHp = 25;
                for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                    if (!isLivingCombatCreature(c) || !c->_belongsTo(cp->cplayer->f0_tagId)) continue;
                    if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                    if ((c->stateFlags & 0x00200001u) != 0) continue;
                    if (c->cstate.currentStateId == 0xD8 || c->cstate.currentStateId == 0x4C) continue;
                    if (creatureAlreadyInRecoveryRoom(c)) continue;
                    if (wasTagOnCooldown(tactics->lowHpEvacCooldowns, 12, c->f0_tagId, tick, 300u)) continue;
                    int hp = creatureHealthPercent(c);
                    if (hp < critHp) {
                        critHp = hp;
                        critAlly = c;
                    }
                }
                if (critAlly) {
                    dk2::CRoom *lair = nullptr;
                    uint16_t dx = 0, dy = 0;
                    if (cp->cplayer->findRoomOfType(kRoomLair, &lair) != 0 && lair && !lair->destroyed
                        && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, critAlly, lair, dx, dy)
                        && safeMoveCreatureToTile(cp, critAlly, dx, dy, "low-hp-lair-evac")) {
                        tactics->lastLowHpEvacTick = tick;
                        recordTagCooldown(tactics->lowHpEvacCooldowns, 12,
                                          tactics->lowHpEvacCooldownNext, critAlly->f0_tagId, tick, true);
                        int grace = woundedRecoveryGraceTicks();
                        if (grace > 0) rememberWoundedRecovery(*tactics, critAlly->f0_tagId, tick, grace);
                        --tendancySpeedLeft;
                        aiLog("[smart_ai] low-hp-lair-evac: player=%d tick=%u tag=%d lvl=%d hp=%d%% -> Lair(%u,%u) (heal=%s)",
                              cp->cplayer->f0_tagId, tick, critAlly->f0_tagId, (int) critAlly->level,
                              critHp, (unsigned) dx, (unsigned) dy, healReason ? healReason : "unavailable");
                    }
                }
            }
        }
        return tendancySpeedLeft;
    }

    // Action 1: Heal if affordable above reserve and heal cooldown has elapsed (strictly non-imp).
    // v27.0 Live-Spectator Pro Pit Healing: Fast 35t/50t Heal cadence in CombatPit when mana >= 45%/30%
    // with a clean 25% mana reserve floor so sparring never stalls while mana is plentiful!
    int healCd = (careManaPct >= 45) ? std::min(35, arenaHealCooldownTicks())
                 : ((careManaPct >= 30) ? std::min(50, arenaHealCooldownTicks()) : arenaHealCooldownTicks());
    bool healOffCooldown = !tactics->arenaHealAttempted || tick < tactics->lastArenaHealTick
                           || (int32_t) (tick - tactics->lastArenaHealTick) >= healCd;
    if (healOffCooldown && !isWorker(bestVictim)) {
        int pitManaReserve = (cp->cplayer->maxMana > 0)
                             ? std::min(effectiveManaReserve(cp), (int) ((int64_t) cp->cplayer->maxMana * 25 / 100))
                             : effectiveManaReserve(cp);
        int reserve = (bestVictimHp > evacCutoff) ? pitManaReserve : spellMinMana();
        int spellCost = 0;
        const char *availReason = nullptr;
        if (canPlayerCastSpellNow(cp, kSpellHeal, reserve, spellCost, availReason)) {
            const char *mode = nullptr;
            const char *failReason = nullptr;
            int manaBefore = cp->cplayer->mana;
            if (castSpellAtTargetCreature(cp, kSpellHeal, bestVictim, mode, failReason)) {
                tactics->arenaHealAttempted = true;
                tactics->lastArenaHealTick = tick;
                --tendancySpeedLeft;
                aiLog("[smart_ai] arena-care: heal player=%d tick=%u tag=%d lvl=%d hp=%d%% "
                      "in=%s mode=%s cost=%d mana=%d->%d",
                      cp->cplayer->f0_tagId, tick, bestVictim->f0_tagId, (int) bestVictim->level,
                      bestVictimHp, bestRoomName, mode, spellCost, manaBefore, cp->cplayer->mana);
                return tendancySpeedLeft;
            }
        }
    }

    if (bestVictimHp > evacCutoff) {
        return tendancySpeedLeft;
    }

    // Action 2: Evacuate low-HP trainee/sparrer to Lair -> Temple -> Dungeon Heart (fast 90t window!).
    if (wasTagOnCooldown(tactics->arenaCreatureCooldowns,
                         (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                         bestVictim->f0_tagId, tick, 90u)) {
        return tendancySpeedLeft;
    }

    HotPoint acHotPoints[16];
    int acHotCount = collectHotPoints(cp, acHotPoints, (int) (sizeof(acHotPoints) / sizeof(acHotPoints[0])));
    uint16_t destX = 0;
    uint16_t destY = 0;
    const char *destLabel = nullptr;
    const int recoveryTypes[] = {kRoomLair, kRoomTemple};
    for (int roomType : recoveryTypes) {
        // v28.0 Phase E (E1) + F8 (#27): Pick SAFE functional Lair/Temple via findBestSafeOwnRoom (allowing
        // full safe Lair so our creature still returns to its own bed, never dropping into attacked rooms!).
        bool allowFull = (roomType == kRoomLair);
        dk2::CRoom *recRoom = findBestSafeOwnRoom(cp, roomType, true, allowFull, acHotPoints, acHotCount, tick);
        if (recRoom && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, bestVictim, recRoom, destX, destY)) {
            destLabel = recoveryRoomName(roomType);
            break;
        }
    }
    if (!destLabel) {
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (heart && findValidDropTileAroundPoint(cp->world, cp->cplayer->f0_tagId, bestVictim,
                                                  heart->x, heart->y, 1, destX, destY)) {
            destLabel = "DungeonHeart";
        }
    }
    if (!destLabel) return tendancySpeedLeft;

    bool moved = safeMoveCreatureToTile(cp, bestVictim, destX, destY, "arena-care-evacuate");
    recordTagCooldown(tactics->arenaCreatureCooldowns,
                      (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                      tactics->arenaCreatureCooldownNext,
                      bestVictim->f0_tagId, tick, moved);
    if (moved) {
        int grace = woundedRecoveryGraceTicks();
        if (grace > 0) {
            rememberWoundedRecovery(*tactics, bestVictim->f0_tagId, tick, grace);
        }
        --tendancySpeedLeft;
        aiLog("[smart_ai] arena-care: evacuate player=%d tick=%u tag=%d lvl=%d hp=%d%% "
              "from=%s to=%s(%u,%u)",
              cp->cplayer->f0_tagId, tick, bestVictim->f0_tagId, (int) bestVictim->level,
              bestVictimHp, bestRoomName, destLabel, (unsigned) destX, (unsigned) destY);
    }
    return tendancySpeedLeft;
}
bool patch::smart_ai::unconsciousRescue() {
    return o_unconscious_rescue.get();
}

int patch::smart_ai::unconsciousRescueIntervalTicks() {
    return std::clamp(o_unconscious_rescue_interval_ticks.get(), 10, 6000);
}

int patch::smart_ai::unconsciousRescueMaxMoves() {
    return std::clamp(o_unconscious_rescue_max_moves.get(), 1, 8);
}

int patch::smart_ai::unconsciousRescueCooldownTicks() {
    return std::clamp(o_unconscious_rescue_cooldown_ticks.get(), 30, 12000);
}

char patch::smart_ai::tickUnconsciousRescue(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !unconsciousRescue()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.unconsciousRescueInitLogged) {
        g_aiState.unconsciousRescueInitLogged = true;
        aiLog("[smart_ai] unconscious-rescue enabled: state=0xD8, checkAllowDrop=checkPlayerAllowToDrop | "
              "interval=%d maxMoves=%d cooldown=%d",
              unconsciousRescueIntervalTicks(), unconsciousRescueMaxMoves(),
              unconsciousRescueCooldownTicks());
    }

    bool postSkirmish = isPostSkirmishWindowActive(tactics, tick);
    // v28.0 Phase F6: Fast 10t reaction interval for 0xD8 rescue (0 cost when no 0xD8 allies exist!)
    int interval = std::min(10, postSkirmish ? std::max(8, unconsciousRescueIntervalTicks() / 3)
                                             : unconsciousRescueIntervalTicks());
    if (tactics->rescueAttempted && tick >= tactics->lastRescueTick
        && (int32_t) (tick - tactics->lastRescueTick) < interval) {
        return tendancySpeedLeft;
    }
    tactics->rescueAttempted = true;
    tactics->lastRescueTick = tick;

    RoomInventory rooms;
    collectRoomInventory(cp, rooms);
    if (rooms.lair.rooms <= 0) {
        // v19.9: Only log no-lair skip if an owned creature is ACTUALLY unconscious (0xD8),
        // eliminating 166 idle skip lines from tick=1 before any battle happens.
        bool anyUnconscious = false;
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (c->creatureData && !isWorker(c) && c->cstate.currentStateId == 0xD8) {
                anyUnconscious = true;
                break;
            }
        }
        if (anyUnconscious && shouldLogThrottled(tactics->rescueSkipLogged, tactics->lastRescueSkipLogTick, tick, 600u)) {
            aiLog("[smart_ai] unconscious-rescue skip: player=%d tick=%u reason=no-lair",
                  cp->cplayer->f0_tagId, tick);
        }
        return tendancySpeedLeft;
    }

    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));

    bool combatRescueAllowed = unconsciousRescueInCombat();
    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> *visGridPtr = nullptr;
    if (combatRescueAllowed) {
        visGridPtr = &getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    }
    int totalLivingImps = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
    int lv4TeleportImps = 0;
    for (dk2::CCreature *icT : safeOwnedCreatures(cp->cplayer)) {
        if (icT && isWorker(icT) && icT->f3C_health > 0 && icT->level >= 4
            && icT->carryingId == 0 && icT->draggingId == 0 && icT->isInBattleFlag == 0
            && !cp->cplayer->hasThingInHand(icT->f0_tagId)
            && (icT->stateFlags & 0x00200001u) == 0 && icT->cstate.currentStateId != 0xD8) {
            ++lv4TeleportImps;
        }
    }
    // v28.0 Phase F3: Protect only the very last Imp (<2) — never let a losing side with 2-4 Imps abandon
    // its own Lv3-8 unconscious fighters lying on its own floor!
    bool impPoolHealthy = (totalLivingImps >= 2);

    struct UnconsciousTarget {
        dk2::CCreature *creature = nullptr;
        uint16_t tileX = 0;
        uint16_t tileY = 0;
        int level = 1;
        int health = 0;
        bool inCombatWindow = false;
        int enemiesNear = 0;
        int alliesCovering = 0;
    };
    std::vector<UnconsciousTarget> targets;
    std::vector<dk2::CCreature *> freeImps;

    int rescueCd = std::min(75, unconsciousRescueCooldownTicks());
    uint16_t myTag = cp->cplayer->f0_tagId;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!c->creatureData) continue;
        if (isWorker(c)) {
            if (c->f3C_health > 0
                && c->_belongsTo(myTag)
                && !cp->cplayer->hasThingInHand(c->f0_tagId)
                && c->carryingId == 0 && c->draggingId == 0
                && c->isInBattleFlag == 0
                && (c->stateFlags & 0x00200001u) == 0
                && c->cstate.currentStateId != 51
                && c->cstate.currentStateId != 52
                && c->cstate.currentStateId != 193
                && c->cstate.currentStateId != 0xD8) {
                freeImps.push_back(c);
            }
            continue;
        }

        if (c->cstate.currentStateId != 0xD8) continue;
        // v15.0 Phase 3C (verified from live 0xD8 stateFlags=0x10280022):
        // bit 0x00200000 is the Unconscious flag itself (always set on 0xD8!), while
        // bit 0x00000001 is CreatureDying (Safety Contract #1: MUST keep!). Use hasThingInHand for InHand.
        if (c->beingDragged != 0 || (c->stateFlags & 0x00000001u) != 0
            || cp->cplayer->hasThingInHand(c->f0_tagId)) {
            continue;
        }
        if (wasTagOnCooldown(tactics->rescueTargetCooldowns,
                             (int) (sizeof(tactics->rescueTargetCooldowns) / sizeof(tactics->rescueTargetCooldowns[0])),
                             c->f0_tagId, tick, (uint32_t) rescueCd)) {
            continue;
        }

        uint16_t tx = (uint16_t) (c->f16_pos.x >> 12);
        uint16_t ty = (uint16_t) (c->f16_pos.y >> 12);
        bool onOwnTile = false;
        if (cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) {
            dk2::MyMapElement *me = cp->world->v_getMapElem((int) tx, (int) ty);
            onOwnTile = (me && (me->_playerIdFFF & 0x0FFFu) == myTag);
        }
        // v28.0 Phase F3: Realistic human-pro 0xD8 rescue risk model!
        // Losing a 1,500-mana Imp to save a Lv3-8 Warlock/BlackKnight/Mistress/BileDemon on OUR OWN FLOOR is
        // hugely profitable! Never require alliesCovering >= enemiesNear + 1 on own floor (that always fails when losing!).
        //  - Always rescue immediately on cleared own floor (enemiesNear == 0 && enRanged6 == 0).
        //  - On own floor during active fight: rescue whenever NO enemy stands right on top (r<=1 for Lv4+ teleport
        //    Imps, r<=2 for normal Imps) AND (lv4TeleportImps > 0 || valuableAlly || alliesCovering + 2 >= effThreat)!
        bool inDigDanger = isTileInDigDangerZone(*tactics, (int) tx, (int) ty, tick, 4);
        if ((inDigDanger || !visGridPtr) && !visGridPtr) {
            visGridPtr = &getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
        }
        bool nearHot = (hotCount > 0 && isTileNearAnyHotPoint(tx, ty, hotPoints, hotCount, 3));
        int enemiesNear = visGridPtr
                          ? countFairEnemyCombatNearTile(cp, *visGridPtr, visW, visH, (int) tx, (int) ty, 5)
                          : 0;
        int alliesCovering = 0;
        int enRanged6 = visGridPtr ? countFairEnemyRangedNearTile(cp, *visGridPtr, visW, visH, (int) tx, (int) ty, 6) : 0;
        bool valuableAlly = ((int) c->level >= 3 || c->typeId == 22u || c->typeId == 5u || c->typeId == 4u
                             || c->typeId == 3u || c->typeId == 8u || c->typeId == 23u || c->typeId >= 32u);
        if (inDigDanger || nearHot || enemiesNear > 0 || enRanged6 >= 2) {
            if (onOwnTile && enemiesNear == 0 && enRanged6 == 0) {
                // Cleared own floor: ALWAYS rescue peacefully regardless of stale digDangerZone / hotPoint!
            } else {
                if (!combatRescueAllowed || !impPoolHealthy || !visGridPtr) {
                    continue;
                }
                for (dk2::CCreature *ally : safeOwnedCreatures(cp->cplayer)) {
                    if (!isLivingCombatCreature(ally) || ally == c) continue;
                    if (ally->cstate.currentStateId == 0xD8 || creatureHealthPercent(ally) < 35) continue;
                    if (isNearTile(ally, tx, ty, 5)) ++alliesCovering;
                }
                // v28.0 Phase F5 + F8 (#34): Lv4+ Teleport Imps can snatch from own floor (r=0), while Lv1-3
                // non-teleport Imps require enOnTopRad >= 1 and effThreat <= alliesCovering (stops Imp wipeout!).
                int onTopRadius = (onOwnTile && lv4TeleportImps > 0) ? 0 : (onOwnTile ? 1 : 2);
                int enemiesOnTop = countFairEnemyCombatNearTile(cp, *visGridPtr, visW, visH, (int) tx, (int) ty, onTopRadius);
                if (enemiesOnTop > 0) {
                    continue;
                }
                int effThreat = std::max(enemiesNear, enRanged6);
                if (!onOwnTile) {
                    if (inDigDanger || (effThreat > 0 && alliesCovering < effThreat + 1)) {
                        continue;
                    }
                } else {
                    if (lv4TeleportImps == 0 && effThreat > alliesCovering) {
                        continue;
                    }
                    // v28.0 Phase F10: Even Lv4+ Teleport Imps should not dive into a 5+ enemy meatgrinder
                    // just for a disposable Lv1-2 non-valuable body!
                    if (!valuableAlly && effThreat >= 5 && effThreat > alliesCovering + 2) {
                        continue;
                    }
                }
            }
        }

        UnconsciousTarget tgt;
        tgt.creature = c;
        tgt.tileX = tx;
        tgt.tileY = ty;
        tgt.level = (int) c->level;
        tgt.health = c->f3C_health;
        tgt.inCombatWindow = nearHot;
        tgt.enemiesNear = enemiesNear;
        tgt.alliesCovering = alliesCovering;
        targets.push_back(tgt);
    }

    if (targets.empty() || freeImps.empty()) return tendancySpeedLeft;

    std::sort(targets.begin(), targets.end(),
              [](const UnconsciousTarget &a, const UnconsciousTarget &b) {
                  if (a.level != b.level) return a.level > b.level;
                  return a.health < b.health;
              });

    int baseRescueMoves = postSkirmish ? (unconsciousRescueMaxMoves() + 1) : unconsciousRescueMaxMoves();
    int maxMoves = std::min<int>(baseRescueMoves, (int) tendancySpeedLeft);
    int movesDone = 0;

    for (const UnconsciousTarget &tgt : targets) {
        if (movesDone >= maxMoves || tendancySpeedLeft <= 0) break;

        // v15.0 Phase 3 (Safety Contract #1): skip only if an imp is already dragging this exact target
        // (do not cancel rescue just because a busy imp walked within 2 tiles).
        bool alreadyDragged = false;
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (!isWorker(c) || c->f3C_health <= 0 || c->cstate.currentStateId == 0xD8) continue;
            if (c->draggingId == tgt.creature->f0_tagId) {
                alreadyDragged = true;
                break;
            }
        }
        if (alreadyDragged) continue;

        dk2::CCreature *bestImp = nullptr;
        int bestImpScore = INT32_MIN;
        for (dk2::CCreature *imp : freeImps) {
            if (!imp || imp->f3C_health <= 0 || cp->cplayer->hasThingInHand(imp->f0_tagId)) continue;
            // v28.0 Phase F8 (#34): Match imp-emergency-save shield (>50% HP) so rescued Imps don't immediately bounce back!
            int minRescueImpHp = (imp->level >= 4) ? 55 : 65;
            if (creatureHealthPercent(imp) < minRescueImpHp) continue;
            // v28.0 Phase F3: Short 30t (not 120t!) move cooldown so healthy Imps just evacuated to Heart
            // are IMMEDIATELY available to grab unconscious allies before they bleed out!
            if (wasRecentlyImpMoved(*tactics, imp->f0_tagId, tick, 30)) continue;
            int impRecent = 0;
            for (const RecentImpMove &rm : tactics->rescueImpCooldowns) {
                if (rm.used && rm.tag == imp->f0_tagId && tick >= rm.tick && (tick - rm.tick) < 90u) {
                    impRecent = 1;
                    break;
                }
            }
            if (impRecent) continue;
            if (hotCount > 0 && isNearAnyHotPoint(imp, hotPoints, hotCount, 2)) continue;

            // v27.0 Pro Imp Rescue: Strongly prioritize Lv 4+ Teleport Imps (instant teleport to Lair, ~0% death risk!)
            int dSq = distanceToThreatSq(imp, tgt.tileX, tgt.tileY);
            int sc = (imp->level >= 4 ? 10000 : 0) + (imp->cstate.sub_478A20() == 5 ? 200 : 0) - std::min(dSq, 4000);
            if (sc > bestImpScore) {
                bestImpScore = sc;
                bestImp = imp;
            }
        }
        if (!bestImp) continue;

        uint16_t dropX = 0;
        uint16_t dropY = 0;
        // v27.0 Live-Spectator Fix: Drop Imp on own tile directly on unconscious ally, OR fall back up to
        // radius 8 to the nearest own claimed tile (strictly 100% fair via checkPlayerAllowToDrop!) so
        // allies knocked out on neutral center-gold dirt 2-8 tiles beyond claimed floor are actually rescued!
        if (cp->world->v_testCoordsInBounds_509090((uint32_t) tgt.tileX, (uint32_t) tgt.tileY)
            && dk2::checkPlayerAllowToDrop(cp->world, cp->cplayer->f0_tagId, (dk2::CThing *) bestImp,
                                           (int) tgt.tileX, (int) tgt.tileY)) {
            dropX = tgt.tileX;
            dropY = tgt.tileY;
        } else if (!findValidDropTileAroundPoint(cp->world, cp->cplayer->f0_tagId, bestImp,
                                                 tgt.tileX, tgt.tileY, 8, dropX, dropY)) {
            continue;
        }

        bool moved = safeMoveCreatureToTile(cp, bestImp, dropX, dropY, "unconscious-rescue");
        recordTagCooldown(tactics->rescueTargetCooldowns,
                          (int) (sizeof(tactics->rescueTargetCooldowns) / sizeof(tactics->rescueTargetCooldowns[0])),
                          tactics->rescueTargetCooldownNext,
                          tgt.creature->f0_tagId, tick, moved);
        // v28.0 Phase F10: Use evicting recordImpOnRecentArray (16 slots!) so late-game Imps (>16 rescues)
        // are NEVER silently dropped from the 90t imp-emergency-save shield!
        recordImpOnRecentArray(tactics->rescueImpCooldowns, 16, bestImp->f0_tagId, tick, moved);
        if (moved) {
            ++movesDone;
            --tendancySpeedLeft;
            aiLog("[smart_ai] unconscious-rescue: player=%d tick=%u imp=%d -> ally=%d(lvl=%d,state=0xD8,hp=%d) "
                  "drop=%u,%u combatWin=%d enemies3=%d allies4=%d",
                  cp->cplayer->f0_tagId, tick, bestImp->f0_tagId, tgt.creature->f0_tagId,
                  tgt.level, tgt.health, (unsigned) dropX, (unsigned) dropY,
                  (int) tgt.inCombatWindow, tgt.enemiesNear, tgt.alliesCovering);
        }
    }

    return tendancySpeedLeft;
}
bool patch::smart_ai::smartResourceManagement() {
    return o_smart_resource_management.get();
}

int patch::smart_ai::manaHighPercent() {
    return std::clamp(o_mana_high_percent.get(), 15, 100);
}

int patch::smart_ai::manaReservePercent() {
    return std::clamp(o_mana_reserve_percent.get(), 0, 90);
}

int patch::smart_ai::resourceIntervalTicks() {
    return std::clamp(o_resource_interval_ticks.get(), 15, 6000);
}

int patch::smart_ai::peaceHealHpPercent() {
    return std::clamp(o_peace_heal_hp_percent.get(), 0, 95);
}

int patch::smart_ai::createGoldBelowGold() {
    return std::clamp(o_create_gold_below_gold.get(), 0, 500000);
}

int patch::smart_ai::createGoldCooldownTicks() {
    return std::clamp(o_create_gold_cooldown_ticks.get(), 30, 36000);
}

int patch::smart_ai::goldTrainingMinGold() {
    return std::clamp(o_gold_training_min_gold.get(), 0, 500000);
}

int patch::smart_ai::emergencyImpMin() {
    return std::clamp(o_emergency_imp_min.get(), 0, 16);
}

int patch::smart_ai::emergencyImpCooldownTicks() {
    return std::clamp(o_emergency_imp_cooldown_ticks.get(), 30, 36000);
}

int patch::smart_ai::emergencyCreateGoldBelow() {
    return std::clamp(o_emergency_create_gold_below.get(), 0, 100000);
}

int patch::smart_ai::emergencyCreateGoldCooldownTicks() {
    return std::clamp(o_emergency_create_gold_cooldown_ticks.get(), 60, 36000);
}

char patch::smart_ai::tickSmartResourceManagement(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartResourceManagement()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.resourceMgmtInitLogged) {
        g_aiState.resourceMgmtInitLogged = true;
        aiLog("[smart_ai] smart-resource-management enabled: maxManaOff=+0x10EA createGoldValidate=0x004BB8A0 "
              "cast=0x004BBD30 | manaHigh=%d%% manaReserve=%d%% interval=%d peaceHeal=%d%% "
              "createGoldBelow=%d cooldown=%d trainMinGold=%d emImpMin=%d emImpCd=%d "
              "emGoldBelow=%d emGoldCd=%d",
              manaHighPercent(), manaReservePercent(), resourceIntervalTicks(),
              peaceHealHpPercent(), createGoldBelowGold(), createGoldCooldownTicks(),
              goldTrainingMinGold(), emergencyImpMin(), emergencyImpCooldownTicks(),
              emergencyCreateGoldBelow(), emergencyCreateGoldCooldownTicks());
    }

    bool fighting = hasRealCombatImpl(cp);
    bool heartInDanger = false;

    if ((cp->flagsFFFF & 0x10) != 0) {
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        HotPoint hotPoints[16];
        int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));
        heartInDanger = heart && hotCount > 0
                        && isTileNearAnyHotPoint(heart->x, heart->y, hotPoints, hotCount,
                                                 impEvacuateHeartDangerRadius());

        // Emergency Safeguard A: keep a small floor of working Imps even during
        // long battles (or late-game surplus mana >= 40000), provided Heart is safe.
        int minFloor = emergencyImpMin();
        bool underCombatStress = fighting || isSiegeCombatAlarmActive(cp);
        int emMaxMana = std::max(1, cp->cplayer->maxMana);
        int emManaPct = std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / emMaxMana), 0, 100);
        bool recentImpLossNow = (tactics->lastImpLossTick != 0u && tick >= tactics->lastImpLossTick
                                 && (tick - tactics->lastImpLossTick) <= 240u);
        // v18.5: Relax safe imp scale from 55% (110k) to 30% (60k) and keep 6-imp floor when
        // mana >= 15% without recent imp losses so prolonged skirmishes never starve economy at 4/22 imps.
        bool highManaSafeImpScale = (emManaPct >= 30 && !recentImpLossNow && !heartInDanger);
        if (smartDoctrinePlanner() && cp->cplayer->mana >= 40000 && minFloor > 0
            && (!impManaDiscipline() || !underCombatStress || highManaSafeImpScale)) {
            minFloor = std::max(minFloor, 6);
        }
        if (smartEndgameEconomy() && cp->cplayer->mana >= 60000
            && playerActiveImpTaskCount(cp) >= 6
            && (playerNetManaPerSecond(cp) - impUpkeepPerSecond(cp)) >= impMinNetManaRegen()
            && (!impManaDiscipline() || !underCombatStress || highManaSafeImpScale)) {
            minFloor = std::max(minFloor, highManaSafeImpScale ? 8 : 7);
        }
        if (manaExpansionFocus() && highManaSafeImpScale
            && cp->cplayer->maxManaGainPerSecond > 0u
            && playerNetManaPerSecond(cp) < (int) cp->cplayer->maxManaGainPerSecond - 30) {
            minFloor = std::max(minFloor, 8);
        }
        if (impManaDiscipline() && underCombatStress && !highManaSafeImpScale) {
            // v28.0 Phase F9 (#42): Allow combat floor up to 6 Imps whenever mana >= 20,000 && !heartInDanger!
            int combatFloorCap = (cp->cplayer->mana >= 16000 && !heartInDanger) ? 6 : 4;
            minFloor = std::min(minFloor, combatFloorCap);
        }
        int emImpTarget = std::min(minFloor, (int) cp->maximumImps);
        int currentImps = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
        const char *emDiscReason = nullptr;
        int emLosses300 = 0;
        bool emDiscAllowed = updateAndCheckImpManaDiscipline(cp, *tactics, tick, currentImps, true,
                                                             underCombatStress, emDiscReason, emLosses300);
        // v17.1 + v26.0 Wave 4A (#17): True critical zero/near-zero emergency strictly at imps <= 2
        // (so imps == 3 respects recent-imp-meatgrinder 180t brake during active combat!).
        bool criticalZeroImp = (currentImps <= 2 && cp->cplayer->mana >= 6000);
        if (emImpTarget > 0 && currentImps < emImpTarget && (!heartInDanger || criticalZeroImp)) {
            if (!emDiscAllowed && !criticalZeroImp) {
                if (shouldLogThrottled(tactics->impDisciplineSkipLogged,
                                       tactics->lastImpDisciplineLogTick, tick, 300u)) {
                    int manaPct = (cp->cplayer->maxMana > 0)
                                  ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana), 0, 100)
                                  : 100;
                    aiLog("[smart_ai] imp-mana-discipline: skip player=%d tick=%u source=emergency "
                          "reason=%s imps=%d/%d mana=%d%% losses300t=%d",
                          cp->cplayer->f0_tagId, tick, emDiscReason ? emDiscReason : "blocked",
                          currentImps, emImpTarget, manaPct, emLosses300);
                }
            } else {
                int impCd = criticalZeroImp ? std::min(emergencyImpCooldownTicks(), 90) : emergencyImpCooldownTicks();
                uint32_t lastAnyImpTick = tactics->impSpawnTicks[(tactics->impSpawnTickNext + 7u) & 7u];
                bool sharedImpCool = (lastAnyImpTick != 0u && tick >= lastAnyImpTick && (tick - lastAnyImpTick) < 30u);
                bool offCooldown = !sharedImpCool
                                   && (!tactics->emergencyImpAttempted || tick < tactics->lastEmergencyImpTick
                                       || (int32_t) (tick - tactics->lastEmergencyImpTick) >= impCd);
                if (offCooldown) {
                    int spellCost = 0;
                    const char *availReason = nullptr;
                    int impReserve = criticalZeroImp ? 0 : spellMinMana();
                    if (canPlayerCastSpellNow(cp, kSpellCreateImp, impReserve, spellCost, availReason)) {
                        dk2::Vec3i pos = {0, 0, 0};
                        uint16_t tileX = 0;
                        uint16_t tileY = 0;
                        if (findCreateImpTile(cp, pos, tileX, tileY)) {
                            tactics->emergencyImpAttempted = true;
                            tactics->lastEmergencyImpTick = tick;
                            int manaBefore = cp->cplayer->mana;
                            if (cp->cplayer->fun_4BBD30(kSpellCreateImp, &pos, nullptr)) {
                                invalidateTickCaches(cp);
                                recordImpSpawnTick(*tactics, tick);
                                --tendancySpeedLeft;
                                aiLog("[smart_ai] smart-resource: emergency-imp player=%d tick=%u imps=%d/%d "
                                      "tile=%u,%u fighting=%d cost=%d mana=%d->%d",
                                      cp->cplayer->f0_tagId, tick, currentImps, emImpTarget,
                                      (unsigned) tileX, (unsigned) tileY, (int) fighting,
                                      spellCost, manaBefore, cp->cplayer->mana);
                                return tendancySpeedLeft;
                            }
                        } else if (shouldLogThrottled(tactics->emergencyResourceSkipLogged,
                                                      tactics->lastEmergencyResourceSkipLogTick, tick, 600u)) {
                            aiLog("[smart_ai] smart-resource: emergency-imp skip player=%d tick=%u "
                                  "reason=no-valid-tile imps=%d/%d",
                                  cp->cplayer->f0_tagId, tick, currentImps, emImpTarget);
                        }
                    } else if (strcmp(availReason, "not-researched") != 0
                               && strcmp(availReason, "engine-recharge") != 0
                               && shouldLogThrottled(tactics->emergencyResourceSkipLogged,
                                                     tactics->lastEmergencyResourceSkipLogTick, tick, 600u)) {
                        aiLog("[smart_ai] smart-resource: emergency-imp skip player=%d tick=%u reason=%s "
                              "imps=%d/%d mana=%d cost=%d reserve=%d",
                              cp->cplayer->f0_tagId, tick, availReason, currentImps, emImpTarget,
                              cp->cplayer->mana, spellCost, spellMinMana());
                    }
                }
            }
        }

        // Emergency Safeguard B: cast Create Gold when treasury gold collapses,
        // subject to v13.5 create-gold-min-mana-percent discipline when army wages are large.
        int emGoldBelow = emergencyCreateGoldBelow();
        int curGold = cp->cplayer->money;
        int cgMinManaPct = createGoldMinManaPercent();
        int cgMaxMana = std::max(1, cp->cplayer->maxMana);
        int cgCurMana = cp->cplayer->mana;
        int cgCurManaPct = std::clamp((int) ((int64_t) cgCurMana * 100 / cgMaxMana), 0, 100);
        int cgArmyWage = tactics->totalArmyWage;
        bool cgHornyReady = summonHorny() && (cp->cplayer->fun_4BAFA0(kSpellSummonHorny) == 3);
        bool cgEnemyPressure = (tactics->situation.observedEnemyContacts > 0 || tactics->situation.recentAttackCount > 0);
        // v16.2b + v26.0 (#5 + Wave 4D #31): Allow CreateGold relief cleanly:
        // peace: mana >= 45% & gold < 20k (without undercutting Horny reserve when Horny is ready + pressured!);
        // combat: gold < 2,000 & mana >= 50%;
        // exhausted-gold endgame: gold < 1,500 & mana >= max(55k, 35%) (bypasses L5644 active-combat lock!).
        bool hornyManaProtected = (cgHornyReady && cgEnemyPressure && cgCurMana >= 85000);
        bool exhaustedGoldRelief = (curGold < 1500
                                    && isMapGoldExhausted(cp, *tactics, tick)
                                    && cgCurMana >= std::max(55000, (int) ((int64_t) cgMaxMana * 35 / 100)));
        bool manaOverflowDump = (!heartInDanger
                                 && ((cgCurManaPct >= 95 && curGold < 20000 && !fighting)
                                     || (!fighting && !hornyManaProtected && cgCurManaPct >= 45 && curGold < 20000)
                                     || (cgCurManaPct >= 50 && curGold < 2000)
                                     || exhaustedGoldRelief));
        if (tendancySpeedLeft > 0 && ((emGoldBelow > 0 && curGold < emGoldBelow) || manaOverflowDump) && !heartInDanger) {
            // v28.0 Phase F7: Fast 45t CreateGold pump during budget crash (gold < 4500 & mana >= 45k)
            // so Treasury refills before payday instead of waiting 240-360t at 0g!
            bool urgentCashPump = (!fighting && curGold < 4500 && cgCurMana >= 45000);
            int emGoldCd = urgentCashPump ? 45 : emergencyCreateGoldCooldownTicks();
            int peaceGoldCd = urgentCashPump ? 45 : createGoldCooldownTicks();
            bool emOffCooldown = !tactics->emergencyCreateGoldAttempted
                                 || tick < tactics->lastEmergencyCreateGoldTick
                                 || (int32_t) (tick - tactics->lastEmergencyCreateGoldTick) >= emGoldCd;
            bool peaceOffCooldown = !tactics->createGoldAttempted
                                    || tick < tactics->lastCreateGoldTick
                                    || (int32_t) (tick - tactics->lastCreateGoldTick) >= peaceGoldCd;
            if (emOffCooldown && peaceOffCooldown) {
                int spellCost = 0;
                const char *availReason = nullptr;
                int emReserve = spellMinMana();
                bool blockedByDiscipline = false;
                const char *discReason = nullptr;
                bool veinlessEmergency = (curGold < 1000 && cp->cplayer->statictics.goldMined == 0 && tick >= 900u);
                bool richManaBankruptcy = (curGold < 4500 && cgCurMana >= 55000 && !fighting);
                if (veinlessEmergency) {
                    emReserve = std::min(emReserve, (int) ((int64_t) cgMaxMana * 15 / 100));
                }
                if (cgMinManaPct > 0 && !manaOverflowDump && !richManaBankruptcy) {
                    int estCost = cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(kSpellCreateGold);
                    int postPct = (int) ((int64_t) std::max(0, cgCurMana - estCost) * 100 / cgMaxMana);
                    // v20.1 + v26.0 Wave 4E (#34): Hoist rebellionRelief above if(fighting), check estCost + 25k,
                    // preserve user spellMinMana() floor via std::max(emReserve, 25000), and do NOT override with 45% reserve!
                    bool rebellionRelief = false;
                    if (fighting) {
                        rebellionRelief = (curGold < 500
                                           && cgCurMana >= std::max(45000, estCost + 25000)
                                           && !heartInDanger
                                           && (tactics->unhappyCount > 0 || tactics->paydayTight));
                        if (!rebellionRelief) {
                            blockedByDiscipline = true;
                            discReason = "active-combat";
                        } else {
                            emReserve = std::max(emReserve, 25000);
                        }
                    } else if (veinlessEmergency) {
                        if (postPct < 15) {
                            blockedByDiscipline = true;
                            discReason = "veinless-mana-floor";
                        }
                    } else if (cgHornyReady && cgEnemyPressure && cgCurMana >= 85000
                               && (cgCurMana - estCost) < summonHornyMinMana()) {
                        blockedByDiscipline = true;
                        discReason = "preserve-horny";
                    } else if (cgArmyWage >= 3500 && postPct < cgMinManaPct) {
                        blockedByDiscipline = true;
                        discReason = "high-wage-low-mana";
                    } else if (cgArmyWage < 3500 && postPct < std::max(20, cgMinManaPct - 20)) {
                        blockedByDiscipline = true;
                        discReason = "mana-floor";
                    }
                    if (!blockedByDiscipline && !veinlessEmergency && !rebellionRelief && cgArmyWage >= 3500) {
                        emReserve = std::max(emReserve, (int) ((int64_t) cgMaxMana * cgMinManaPct / 100));
                    }
                }
                if (blockedByDiscipline) {
                    if (shouldLogThrottled(tactics->createGoldDisciplineLogSet,
                                           tactics->lastCreateGoldDisciplineLogTick, tick, 600u)) {
                        aiLog("[smart_ai] create-gold-discipline: player=%d tick=%u held emergency-create-gold "
                              "reason=%s gold=%d wage=%d mana=%d/%d(%d%%) minPct=%d%%",
                              cp->cplayer->f0_tagId, tick, discReason, curGold, cgArmyWage,
                              cgCurMana, cgMaxMana, cgCurManaPct, cgMinManaPct);
                    }
                } else if (canPlayerCastSpellNow(cp, kSpellCreateGold, emReserve, spellCost, availReason)) {
                    dk2::Vec3i pos = {0, 0, 0};
                    uint16_t tileX = 0;
                    uint16_t tileY = 0;
                    if (findCreateGoldTile(cp, pos, tileX, tileY)) {
                        tactics->emergencyCreateGoldAttempted = true;
                        tactics->lastEmergencyCreateGoldTick = tick;
                        tactics->createGoldAttempted = true;
                        tactics->lastCreateGoldTick = tick;
                        int manaBefore = cp->cplayer->mana;
                        if (cp->cplayer->fun_4BBD30(kSpellCreateGold, &pos, nullptr)) {
                            invalidateTickCaches(cp);
                            ++tactics->createGoldCastCount;
                            tactics->createGoldManaSpent += std::max(0, manaBefore - cp->cplayer->mana);
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] smart-resource: emergency-create-gold player=%d tick=%u "
                                  "tile=%u,%u gold=%d fighting=%d cost=%d mana=%d->%d",
                                  cp->cplayer->f0_tagId, tick, (unsigned) tileX, (unsigned) tileY,
                                  curGold, (int) fighting, spellCost, manaBefore, cp->cplayer->mana);
                            return tendancySpeedLeft;
                        }
                    } else if (shouldLogThrottled(tactics->emergencyResourceSkipLogged,
                                                  tactics->lastEmergencyResourceSkipLogTick, tick, 600u)) {
                        aiLog("[smart_ai] smart-resource: emergency-create-gold skip player=%d tick=%u "
                              "reason=no-valid-tile gold=%d",
                              cp->cplayer->f0_tagId, tick, curGold);
                    }
                } else if (strcmp(availReason, "not-researched") == 0) {
                    if (shouldLogThrottled(tactics->createGoldResearchLogSet,
                                           tactics->lastCreateGoldResearchLogTick, tick, 600u)) {
                        RoomInventory resRooms;
                        collectRoomInventory(cp, resRooms);
                        int researcherCount = 0;
                        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                            if (c->f3C_health > 0 && isValidRoomTag(c->roomId)) {
                                dk2::CRoom *r = (dk2::CRoom *) dk2::sceneObjects[c->roomId];
                                if (r && r->playerId == cp->cplayer->f0_tagId && r->typeId == kRoomLibrary) {
                                    ++researcherCount;
                                }
                            }
                        }
                        aiLog("[smart_ai] smart-resource: create-gold status player=%d tick=%u "
                              "reason=not-researched gold=%d mana=%d libraries=%d researchers=%d",
                              cp->cplayer->f0_tagId, tick, curGold, cp->cplayer->mana,
                              resRooms.library.rooms, researcherCount);
                    }
                } else if (strcmp(availReason, "engine-recharge") != 0
                           && shouldLogThrottled(tactics->emergencyResourceSkipLogged,
                                                 tactics->lastEmergencyResourceSkipLogTick, tick, 600u)) {
                    aiLog("[smart_ai] smart-resource: emergency-create-gold skip player=%d tick=%u "
                          "reason=%s gold=%d mana=%d cost=%d reserve=%d",
                          cp->cplayer->f0_tagId, tick, availReason, curGold,
                          cp->cplayer->mana, spellCost, emReserve);
                }
            }
        }
    }

    if (fighting) {
        return tendancySpeedLeft;
    }

    int interval = resourceIntervalTicks();
    if (tactics->resourceAttempted && tick >= tactics->lastResourceTick
        && (int32_t) (tick - tactics->lastResourceTick) < interval) {
        return tendancySpeedLeft;
    }
    tactics->resourceAttempted = true;
    tactics->lastResourceTick = tick;

    // v26.0 (#5): Pro Human Gold-Shuttle (forward Treasury -> own Heart/home Treasury) & Depleted Depot Sell!
    // Runs on peace resource interval REGARDLESS of mana level so full forward depots get drained into our
    // Heart/home vault while Imps keep mining, then empty dry depots get sold cleanly for refund gold!
    if (tendancySpeedLeft > 0 && !fighting && !heartInDanger && cp->cplayer->thingsInHand_count == 0u) {
        dk2::Pos2us *hPos = cp->cplayer->getDungeonHeartPosition();
        if (hPos) {
            uint16_t myTag = cp->cplayer->f0_tagId;
            int mapW = cp->world->v_getCMapWidth_508FA0();
            int mapH = cp->world->v_getCMapHeight_508FB0();
            dk2::CRoom *heartRoom = nullptr;
            cp->cplayer->findRoomOfType(CRoom_typeId_DungeonHeart, &heartRoom);
            dk2::CRoom *homeTreasury = nullptr;
            int homeTreasurySlabs = 0;
            dk2::CRoom *fullForwardDepot = nullptr;
            dk2::CRoom *emptyForwardDepot = nullptr;

            uint16_t rTag = cp->cplayer->roomList;
            for (int rg = 0; rg < 256 && isValidRoomTag(rTag); ++rg) {
                dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rTag];
                if (!rm) break;
                uint16_t nextR = rm->playerRoomListNodeY;
                if (!rm->destroyed && !rm->beingDeleted && rm->playerId == myTag
                    && rm->typeId == CRoom_typeId_Treasury) {
                    int dx = (int) rm->centrePos.x - (int) hPos->x;
                    int dy = (int) rm->centrePos.y - (int) hPos->y;
                    int dSq = dx * dx + dy * dy;
                    if (dSq < 12 * 12) {
                        homeTreasurySlabs += (int) rm->size;
                        int rmUsed = std::max((int) rm->usedCapacity, (int) rm->usedObjectCapacity);
                        int htUsed = homeTreasury ? std::max((int) homeTreasury->usedCapacity, (int) homeTreasury->usedObjectCapacity) : 0;
                        if (!homeTreasury || ((int) rm->totalCapacity - rmUsed) > ((int) homeTreasury->totalCapacity - htUsed)) {
                            homeTreasury = rm;
                        }
                    } else if (rm->size <= 8u) {
                        int depotUsed = std::max((int) rm->usedCapacity, (int) rm->usedObjectCapacity);
                        if (rm->totalCapacity > 0u && depotUsed >= 1 && depotUsed * 2 >= (int) rm->totalCapacity) {
                            fullForwardDepot = rm;
                        } else if (rm->size <= 6u && depotUsed == 0) {
                            emptyForwardDepot = rm;
                        }
                    }
                }
                if (nextR == rTag) break;
                rTag = nextR;
            }

            // A) Shuttle a gold stack from forward depot directly onto a valid Home Treasury / Heart slab!
            // v26.0 Stage 1 #4: Require genuine home Treasury (>=9 slabs, dist<12) AND for Heart sum actual
            // heartGold in heartRoom->objectList (never confuse total player money with Heart's 16,000g cap!).
            if (fullForwardDepot && homeTreasury != nullptr && homeTreasurySlabs >= 9) {
                dk2::CObject *bestGold = nullptr;
                int bestAmt = 0;
                uint16_t oTag = fullForwardDepot->objectList;
                for (int og = 0; og < 64 && oTag > 0u && oTag < 4096u && dk2::sceneObjectsPresent[oTag]; ++og) {
                    dk2::CThing *th = (dk2::CThing *) dk2::sceneObjects[oTag];
                    if (!th || th->fE_type != 2) break;
                    dk2::CObject *obj = (dk2::CObject *) th;
                    uint16_t nextO = obj->roomNode.y;
                    if (obj->typeObj && (obj->typeObj->flags & 0x40) != 0
                        && obj->unionData.l40_gold.goldHeld >= 1000
                        && obj->unionData.l40_gold.goldHeld > bestAmt) {
                        bestGold = obj;
                        bestAmt = obj->unionData.l40_gold.goldHeld;
                    }
                    if (nextO == oTag) break;
                    oTag = nextO;
                }
                dk2::CRoom *dstRoom = nullptr;
                if (bestGold) {
                    int htUsed = std::max((int) homeTreasury->usedCapacity, (int) homeTreasury->usedObjectCapacity);
                    if (htUsed < (int) homeTreasury->totalCapacity) {
                        dstRoom = homeTreasury;
                    } else if (heartRoom && !heartRoom->destroyed) {
                        int heartGold = 0;
                        uint16_t hoTag = heartRoom->objectList;
                        for (int og = 0; og < 64 && hoTag > 0u && hoTag < 4096u && dk2::sceneObjectsPresent[hoTag]; ++og) {
                            dk2::CThing *th = (dk2::CThing *) dk2::sceneObjects[hoTag];
                            if (!th || th->fE_type != 2) break;
                            dk2::CObject *hobj = (dk2::CObject *) th;
                            uint16_t nextO = hobj->roomNode.y;
                            if (hobj->typeObj && (hobj->typeObj->flags & 0x40) != 0) {
                                heartGold += std::max(0, hobj->unionData.l40_gold.goldHeld);
                            }
                            if (nextO == hoTag) break;
                            hoTag = nextO;
                        }
                        if (heartGold + bestAmt <= 16000) {
                            dstRoom = heartRoom;
                        }
                    }
                }
                if (dstRoom && bestGold) {
                    uint16_t dstX = 0, dstY = 0;
                    dk2::Pos2ub loc = dstRoom->firstSlab;
                    for (int s = 0; s < 64 && (loc.x || loc.y); ++s) {
                        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                        dk2::MyMapElement *me = cp->world->v_getMapElem((int) loc.x, (int) loc.y);
                        if (!me) break;
                        if ((me->_roomIdFFF & 0x0FFFu) == dstRoom->f0_tagId
                            && dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) bestGold,
                                                           (int) loc.x, (int) loc.y)) {
                            dstX = loc.x;
                            dstY = loc.y;
                            break;
                        }
                        if (me->nextSlab.x == loc.x && me->nextSlab.y == loc.y) break;
                        loc = me->nextSlab;
                    }
                    if (dstX > 0 && dstY > 0 && safeMoveGoldObjectToTile(cp, bestGold, dstX, dstY)) {
                        invalidateTickCaches(cp);
                        --tendancySpeedLeft;
                        aiLog("[smart_ai] forward-gold-shuttle: player=%d tick=%u moved %dg (tag=%u) depot(%u,%u) -> %s(%u,%u)",
                              (int) myTag, tick, bestAmt, (unsigned) bestGold->f0_tagId,
                              (unsigned) fullForwardDepot->centrePos.x, (unsigned) fullForwardDepot->centrePos.y,
                              (dstRoom == heartRoom) ? "Heart" : "HomeTreasury",
                              (unsigned) dstX, (unsigned) dstY);
                        return tendancySpeedLeft;
                    }
                }
            }

            // B) Sell empty depleted forward depot (0 fairly-explored kTerrainGold/kTerrainGems within r=5) once home Treasury exists!
            if (emptyForwardDepot && homeTreasurySlabs >= 9) {
                int cx = (int) emptyForwardDepot->centrePos.x;
                int cy = (int) emptyForwardDepot->centrePos.y;
                bool hasGoldNear = false;
                for (int yy = std::max(1, cy - 5); yy <= std::min(mapH - 2, cy + 5) && !hasGoldNear; ++yy) {
                    for (int xx = std::max(1, cx - 5); xx <= std::min(mapW - 2, cx + 5); ++xx) {
                        if (!isTileExplored(*tactics, xx, yy)) continue;
                        dk2::MyMapElement *me = cp->world->v_getMapElem(xx, yy);
                        if (me && (me->arr6DA4A8_idx == kTerrainGold || me->arr6DA4A8_idx == kTerrainGems)) {
                            hasGoldNear = true;
                            break;
                        }
                    }
                }
                if (!hasGoldNear) {
                    int sold = 0;
                    dk2::Pos2ub loc = emptyForwardDepot->firstSlab;
                    std::vector<dk2::Pos2ub> depotSlabs;
                    for (int s = 0; s < 16 && (loc.x || loc.y); ++s) {
                        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                        dk2::MyMapElement *me = cp->world->v_getMapElem((int) loc.x, (int) loc.y);
                        if (!me) break;
                        depotSlabs.push_back(loc);
                        if (me->nextSlab.x == loc.x && me->nextSlab.y == loc.y) break;
                        loc = me->nextSlab;
                    }
                    for (const dk2::Pos2ub &sl : depotSlabs) {
                        if (cp->world->fun_5092B0((int) sl.x, (int) sl.y, (int16_t) myTag)) {
                            cp->world->rooms.sub_4F0840((int) sl.x, (int) sl.y, (int) sl.x, (int) sl.y);
                            cp->cplayer->destroyRoom((int) sl.x, (int) sl.y, 1);
                            cp->world->rooms.sub_4F09B0((uint32_t) sl.x, (uint32_t) sl.y, (uint32_t) sl.x, (uint32_t) sl.y);
                            ++sold;
                        }
                    }
                    if (sold > 0) {
                        invalidateTickCaches(cp);
                        --tendancySpeedLeft;
                        aiLog("[smart_ai] depleted-depot-sell: player=%d tick=%u sold %d empty forward Treasury slabs at (%d,%d) (gold=%d)",
                              (int) myTag, tick, sold, cx, cy, cp->cplayer->money);
                        return tendancySpeedLeft;
                    }
                }
            }

            // C) v26.0 Wave 4B (#20) + Wave 4C (#27): Safe cleanup of far empty CAPTURED enemy duplicate rooms!
            // Calls updateRoomOwners() unconditionally (works even if sell-contested-rooms=false) and requires
            // isRoomCapturedByPlayer() so our own 2x2 Forward Proxy Hatchery & forward depots are NEVER sold!
            if ((cp->flags & MCPF_CallToArmsInUse) == 0 && tick >= 4500u) {
                updateRoomOwners(cp->world, tick);
                bool hasHomeRoom[17] = {};
                uint16_t hrTag = cp->cplayer->roomList;
                for (int rg = 0; rg < 256 && isValidRoomTag(hrTag); ++rg) {
                    dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[hrTag];
                    if (!rm) break;
                    uint16_t nextR = rm->playerRoomListNodeY;
                    if (!rm->destroyed && !rm->beingDeleted && rm->playerId == myTag
                        && rm->typeId < 17u && rm->size >= 9u) {
                        int dx = (int) rm->centrePos.x - (int) hPos->x;
                        int dy = (int) rm->centrePos.y - (int) hPos->y;
                        if (dx * dx + dy * dy < 18 * 18) {
                            hasHomeRoom[rm->typeId] = true;
                        }
                    }
                    if (nextR == hrTag) break;
                    hrTag = nextR;
                }
                dk2::CRoom *farDup = nullptr;
                uint16_t frTag = cp->cplayer->roomList;
                for (int rg = 0; rg < 256 && isValidRoomTag(frTag); ++rg) {
                    dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[frTag];
                    if (!rm) break;
                    uint16_t nextR = rm->playerRoomListNodeY;
                    if (!rm->destroyed && !rm->beingDeleted && rm->playerId == myTag
                        && isRoomCapturedByPlayer(rm->f0_tagId, myTag)
                        && (rm->typeId == CRoom_typeId_Treasury || rm->typeId == CRoom_typeId_unk_2
                            || rm->typeId == CRoom_typeId_Hatchery || rm->typeId == CRoom_typeId_unk_7
                            || rm->typeId == CRoom_typeId_Workshop)
                        && hasHomeRoom[rm->typeId]
                        && rm->size <= 64u
                        && rm->usedCapacity == 0u && rm->usedObjectCapacity == 0u
                        && rm->objectList == 0u && rm->creatureList == 0u) {
                        // Never sell any room participating in an active Elite Creature pattern!
                        bool isElitePart = false;
                        if (tactics->activeElitePattern != 0u) {
                            if (rm->f0_tagId == tactics->eliteBaseRoomTag) {
                                isElitePart = true;
                            } else {
                                int nProt = std::clamp((int) tactics->eliteTileCount, 0, 24);
                                for (int ci = 0; ci < nProt; ++ci) {
                                    if (rm->firstSlab.x == tactics->eliteCornerX[ci]
                                        && rm->firstSlab.y == tactics->eliteCornerY[ci]) {
                                        isElitePart = true;
                                        break;
                                    }
                                }
                            }
                        }
                        if (isElitePart) {
                            if (nextR == frTag) break;
                            frTag = nextR;
                            continue;
                        }
                        int cx = (int) rm->centrePos.x, cy = (int) rm->centrePos.y;
                        int dx = cx - (int) hPos->x, dy = cy - (int) hPos->y;
                        if (dx * dx + dy * dy >= 24 * 24) {
                            bool keepRoom = false;
                            if (rm->typeId == CRoom_typeId_Treasury) {
                                int visWT = 0, visHT = 0;
                                const std::vector<uint8_t> &visT = getFairVisibilityGrid(cp, *tactics, 3, 5, visWT, visHT);
                                for (int yy = std::max(1, cy - 6); yy <= std::min(mapH - 2, cy + 6) && !keepRoom; ++yy) {
                                    for (int xx = std::max(1, cx - 6); xx <= std::min(mapW - 2, cx + 6); ++xx) {
                                        if (!isGridCellVisible(visT, visWT, visHT, xx, yy)) continue;
                                        dk2::MyMapElement *me = cp->world->v_getMapElem(xx, yy);
                                        if (me && (me->arr6DA4A8_idx == kTerrainGold || me->arr6DA4A8_idx == kTerrainGems)) {
                                            keepRoom = true;
                                            break;
                                        }
                                    }
                                }
                            } else if (rm->typeId == CRoom_typeId_Hatchery) {
                                // Preserve Forward Proxy Hatchery (v18.1) near any known enemy frontline!
                                for (int ei = 0; ei < 16 && !keepRoom; ++ei) {
                                    if (!tactics->enemyMemory[ei].seen) continue;
                                    int ex = (int) tactics->enemyMemory[ei].lastContactX;
                                    int ey = (int) tactics->enemyMemory[ei].lastContactY;
                                    if (std::max(std::abs(cx - ex), std::abs(cy - ey)) <= 16) {
                                        keepRoom = true;
                                    }
                                }
                            }
                            if (!keepRoom) {
                                farDup = rm;
                                break;
                            }
                        }
                    }
                    if (nextR == frTag) break;
                    frTag = nextR;
                }
                if (farDup) {
                    int cx = (int) farDup->centrePos.x, cy = (int) farDup->centrePos.y;
                    uint8_t rType = farDup->typeId;
                    std::vector<dk2::Pos2ub> dupSlabs;
                    dk2::Pos2ub loc = farDup->firstSlab;
                    for (int s = 0; s < 128 && (loc.x || loc.y); ++s) {
                        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                        dk2::MyMapElement *me = cp->world->v_getMapElem((int) loc.x, (int) loc.y);
                        if (!me) break;
                        dupSlabs.push_back(loc);
                        if (me->nextSlab.x == loc.x && me->nextSlab.y == loc.y) break;
                        loc = me->nextSlab;
                    }
                    int sold = 0;
                    for (const dk2::Pos2ub &sl : dupSlabs) {
                        if (cp->world->fun_5092B0((int) sl.x, (int) sl.y, (int16_t) myTag)) {
                            cp->world->rooms.sub_4F0840((int) sl.x, (int) sl.y, (int) sl.x, (int) sl.y);
                            cp->cplayer->destroyRoom((int) sl.x, (int) sl.y, 1);
                            cp->world->rooms.sub_4F09B0((uint32_t) sl.x, (uint32_t) sl.y, (uint32_t) sl.x, (uint32_t) sl.y);
                            ++sold;
                        }
                    }
                    if (sold > 0) {
                        invalidateTickCaches(cp);
                        --tendancySpeedLeft;
                        aiLog("[smart_ai] far-dup-room-sell: player=%d tick=%u sold %d empty far %s slabs at (%d,%d) (gold=%d)",
                              (int) myTag, tick, sold, friendlyRoomName((int) rType), cx, cy, cp->cplayer->money);
                        return tendancySpeedLeft;
                    }
                }
            }
        }
    }

    int mana = cp->cplayer->mana;
    int maxMana = cp->cplayer->maxMana;
    int manaPct = (maxMana > 0) ? std::clamp((int) ((int64_t) mana * 100 / maxMana), 0, 100) : 0;
    int reserve = effectiveManaReserve(cp);
    bool highMana = (maxMana > 0 && manaPct >= manaHighPercent())
                    || (maxMana <= 0 && mana >= reserve + 20000);
    bool doctrineSurplusHeal = smartDoctrinePlanner() && (manaPct >= 80 || mana >= 40000) && !heartInDanger;
    bool proactiveRecoveryHeal = smartProactiveStrategy()
                                 && tactics->tempoState == PlayerTactics::TempoState::Recovering;
    bool postSkirmishHeal = isPostSkirmishWindowActive(tactics, tick);
    bool proactiveCashTopUp = smartProactiveStrategy()
                              && tactics->proactiveCashTight
                              && !heartInDanger;
    int goldBelow = createGoldBelowGold();
    int gold = cp->cplayer->money;
    bool urgentGoldTopUp = smartManaArbitrage() && !heartInDanger && goldBelow > 0 && gold < 3000;
    // v27.0 Gem-Boom Discipline: NEVER waste 12,000 mana casting Create Gold when accessible Gems
    // are online and gold >= 8,000g (keep 100% mana for combat spells, Heal & Imps!).
    bool proGoldConvert = !heartInDanger && manaPct >= 45 && gold < 20000
                          && !(tactics->gemEconomyOnline && gold >= 8000)
                          && cp->cplayer->fun_4BAFA0(kSpellCreateGold) == 3;
    if (!highMana && !doctrineSurplusHeal && !proactiveRecoveryHeal && !postSkirmishHeal
        && !proactiveCashTopUp && !urgentGoldTopUp && !proGoldConvert) {
        return tendancySpeedLeft;
    }

    // Priority 1 (v26.0 #2): Disciplined peace-time Heal — never waste 5,000 mana healing an 89% HP
    // unit at 25% mana, and NEVER heal Turncoat/Chicken/captive units!
    int healThreshold = std::min(peaceHealHpPercent(), 70);
    if ((proactiveRecoveryHeal || postSkirmishHeal) && healThreshold > 0 && manaPct >= 55) {
        healThreshold = std::min(70, std::max(healThreshold, 65));
    }
    if (manaPct >= 80 && !heartInDanger && healThreshold > 0) {
        healThreshold = std::min(75, std::max(healThreshold, 70));
    }
    if (manaPct >= 45 && (highMana || doctrineSurplusHeal || proactiveRecoveryHeal || postSkirmishHeal)
        && healThreshold > 0
        && (!tactics->peaceHealAttempted || tick < tactics->lastPeaceHealTick
            || (int32_t) (tick - tactics->lastPeaceHealTick) >= 60)) {
        const char *healArbReason = nullptr;
        int healReserve = smartManaArbitrage()
                          ? computeArbitratedManaReserve(cp, tactics, ManaConsumer::PeaceHeal, &healArbReason)
                          : ((proactiveRecoveryHeal && !highMana) ? spellMinMana() : reserve);
        int spellCost = 0;
        const char *availReason = nullptr;
        if (canPlayerCastSpellNow(cp, kSpellHeal, healReserve, spellCost, availReason)) {
            dk2::CCreature *bestAlly = nullptr;
            int bestHp = healThreshold + 1;
            int bestLevel = -1;
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(c)) continue;
                if (!c->_belongsTo(cp->cplayer->f0_tagId)) continue;
                if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                if ((c->stateFlags & 0x00200001u) != 0) continue;
                if (c->cstate.currentStateId == 0xD8) continue;
                if (c->turncoatTimer != 0 || c->chickenTimer != 0) continue;
                // v24.1: NEVER peace-heal our own captured creatures inside enemy Prison / TortureRoom!
                if (isHeldCaptiveByEnemy(cp->cplayer, c)) continue;

                int hp = creatureHealthPercent(c);
                if (hp > healThreshold) continue;
                int lvl = (int) c->level;
                if (!bestAlly || hp < bestHp || (hp == bestHp && lvl > bestLevel)) {
                    bestAlly = c;
                    bestHp = hp;
                    bestLevel = lvl;
                }
            }
            if (bestAlly) {
                const char *mode = nullptr;
                const char *failReason = nullptr;
                int manaBefore = cp->cplayer->mana;
                if (castSpellAtTargetCreature(cp, kSpellHeal, bestAlly, mode, failReason)) {
                    tactics->peaceHealAttempted = true;
                    tactics->lastPeaceHealTick = tick;
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] smart-resource: peace-heal player=%d tick=%u tag=%d lvl=%d "
                          "hp=%d%% mode=%s cost=%d mana=%d->%d/%d(%d%%)",
                          cp->cplayer->f0_tagId, tick, bestAlly->f0_tagId, bestLevel,
                          bestHp, mode, spellCost, manaBefore, cp->cplayer->mana, maxMana, manaPct);
                    if (smartSpellValue() && aiTelemetrySnapshots()) {
                        char chosenBuf[64];
                        snprintf(chosenBuf, sizeof(chosenBuf), "PeaceHeal->tag%d(hp=%d%%)",
                                 bestAlly->f0_tagId, bestHp);
                        char rBuf[96];
                        snprintf(rBuf, sizeof(rBuf), "mana=%d%% cost=%d lvl=%d", manaPct, spellCost, bestLevel);
                        logAiDecision(cp, tactics, tick, "spell", chosenBuf, "HoldMana", rBuf);
                    }
                    return tendancySpeedLeft;
                }
            }
        } else if (smartManaArbitrage() && availReason && strcmp(availReason, "mana-reserve") == 0
                   && mana >= spellCost
                   && shouldLogThrottled(tactics->manaArbitrageLogSet, tactics->lastManaArbitrageLogTick, tick, 600u)) {
            aiLog("[smart_ai] mana-arbitrage: player=%d tick=%u consumer=%s held reserve=%d mana=%d cost=%d reason=%s",
                  cp->cplayer->f0_tagId, tick, manaConsumerName(ManaConsumer::PeaceHeal),
                  healReserve, mana, spellCost, healArbReason ? healArbReason : "reserve");
        }
    }

    // Priority 2: Surplus-mana or proactive/arbitrated Create Gold near Dungeon Heart / Treasury.
    int createGoldCd = createGoldCooldownTicks();
    bool anyEnemySeen = false;
    for (int ei = 0; ei < 16; ++ei) {
        if (tactics->enemyMemory[ei].seen) {
            anyEnemySeen = true;
            break;
        }
    }
    const char *goldArbReason = nullptr;
    int goldSpellReserve = smartManaArbitrage()
                           ? computeArbitratedManaReserve(cp, tactics, ManaConsumer::CreateGold, &goldArbReason)
                           : reserve;
    if (!smartManaArbitrage() && smartProactiveStrategy()) {
        int skirmishFloor = proactiveSkirmishManaReserve();
        if (proactiveCashTopUp) {
            goldSpellReserve = std::max(spellMinMana(), skirmishFloor);
        } else if (anyEnemySeen || tactics->tempoState == PlayerTactics::TempoState::PowerWindow) {
            goldSpellReserve = std::max(reserve, skirmishFloor);
        }
    } else if (smartManaArbitrage() && smartProactiveStrategy() && gold >= 3000
               && (anyEnemySeen || tactics->tempoState == PlayerTactics::TempoState::PowerWindow)) {
        goldSpellReserve = std::max(goldSpellReserve, proactiveSkirmishManaReserve());
    }
    bool resourcePushGold = smartSpellValue() && smartTacticalPatterns()
                            && tactics->activePattern == PlayerTactics::TacticalPattern::ResourcePush
                            && manaPct >= 55 && gold < 6000;
    bool endgameSurplusGold = smartEndgameEconomy() && manaPct >= 70 && !heartInDanger
                              && gold < std::max(goldBelow, 12000);
    // v28.0 Phase F5: Peacetime Idle-Mana CreateGold Converter ("Heart Gold Stash")!
    // Even if Treasury is full, Create Gold drops gold piles cleanly onto r=2..3 floor tiles around the Heart
    // so excess mana never wastes at cap and Imps refill Treasury the instant gold is spent or Payday hits!
    RoomInventory cgInv;
    collectRoomInventory(cp, cgInv);
    int cgVaultCap = cgInv.treasury.slabs * 3000 + 16000;
    bool vaultFullNow = (gold + 1500 >= cgVaultCap);
    bool peaceBuildGoldTopUp = (!hasRealCombatImpl(cp) && !heartInDanger
                                && manaPct >= (vaultFullNow ? 88 : 60) && gold < 32000);
    bool manaOverflowDump = (manaPct >= (vaultFullNow ? 90 : 82) && gold < 48000 && !tactics->situation.heartInDanger);
    bool needGold = (highMana && goldBelow > 0 && (gold < goldBelow || (manaPct >= 90 && gold < goldBelow * 2)))
                    || (proactiveCashTopUp && gold < tactics->proactiveGoldBuffer + 1000)
                    || (urgentGoldTopUp && gold < goldBelow)
                    || resourcePushGold
                    || endgameSurplusGold
                    || peaceBuildGoldTopUp
                    || manaOverflowDump;
    // P1 #6: Do NOT burn mana on Create Gold while banking for Summon Horny or breaking a 4P stalemate!
    bool saveManaForHorny = isHornyManaBankingActive(cp, tactics, tick)
                            || (tactics->stalemateBreakActive
                                && cp->cplayer->fun_4BAFA0(kSpellSummonHorny) == 3
                                && cp->cplayer->mana < 115000 && gold >= 4000);
    if (saveManaForHorny && manaPct < 95) {
        needGold = false;
    }
    if (smartSpellValue() && needGold && !manaOverflowDump && !peaceBuildGoldTopUp) {
        dk2::CRoom *treasuryCheck = nullptr;
        bool hasTreasury = (cp->cplayer->findRoomOfType(CRoom_typeId_Treasury, &treasuryCheck) != 0);
        if (!hasTreasury || (!endgameSurplusGold && gold >= 4000 && tactics->goldNetPer300Ticks >= 2000 && manaPct < 90)) {
            needGold = false;
        }
    }
    bool hornyReadyNow = summonHorny() && (cp->cplayer->fun_4BAFA0(kSpellSummonHorny) == 3)
                         && (anyEnemySeen || tactics->situation.recentAttackCount > 0);
    int cgEstNow = cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(kSpellCreateGold);
    bool peaceRichManaBankruptcy = (gold < 4500 && mana >= 55000)
                                   || (manaPct >= 95 && gold < 15000)
                                   || (manaOverflowDump && (!hornyReadyNow || (mana - cgEstNow) >= summonHornyMinMana()))
                                   || (peaceBuildGoldTopUp && (!hornyReadyNow || (mana - cgEstNow) >= summonHornyMinMana())
                                       && (int) ((int64_t) std::max(0, mana - cgEstNow) * 100 / std::max(1, maxMana)) >= 50);
    bool fastBankruptcyPump = (!hasRealCombatImpl(cp) && gold < 4500 && mana >= 45000);
    int effCreateGoldCd = vaultFullNow
                          ? std::max(180, createGoldCd)
                          : (fastBankruptcyPump ? 45
                             : (manaOverflowDump ? std::min(createGoldCd, 90)
                                : (peaceBuildGoldTopUp ? std::min(createGoldCd, 150) : createGoldCd)));
    if (needGold && createGoldMinManaPercent() > 0 && !peaceRichManaBankruptcy) {
        int minPct = createGoldMinManaPercent();
        int estCost = cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(kSpellCreateGold);
        int effMaxMana = std::max(1, maxMana);
        int postPct = (int) ((int64_t) std::max(0, mana - estCost) * 100 / effMaxMana);
        bool hornyReady = summonHorny() && (cp->cplayer->fun_4BAFA0(kSpellSummonHorny) == 3);
        bool hornyPressure = hornyReady && (anyEnemySeen || tactics->situation.recentAttackCount > 0);
        int requiredPct = (tactics->totalArmyWage >= 3500) ? minPct : std::max(25, minPct - 15);
        int floorMana = (int) ((int64_t) effMaxMana * requiredPct / 100);
        goldSpellReserve = std::max(goldSpellReserve, floorMana);
        if (hornyPressure) {
            goldSpellReserve = std::max(goldSpellReserve, summonHornyMinMana());
        }
        if (postPct < requiredPct || (hornyPressure && (mana - estCost) < summonHornyMinMana())) {
            needGold = false;
            if (shouldLogThrottled(tactics->createGoldDisciplineLogSet,
                                   tactics->lastCreateGoldDisciplineLogTick, tick, 600u)) {
                aiLog("[smart_ai] create-gold-discipline: player=%d tick=%u held create-gold "
                      "gold=%d wage=%d mana=%d/%d(%d%%) postPct=%d%% minPct=%d%% hornyHold=%d",
                      cp->cplayer->f0_tagId, tick, gold, tactics->totalArmyWage,
                      mana, effMaxMana, manaPct, postPct, requiredPct, (int) hornyPressure);
            }
        }
    }
    if (needGold
        && (!tactics->createGoldAttempted || tick < tactics->lastCreateGoldTick
            || (int32_t) (tick - tactics->lastCreateGoldTick) >= effCreateGoldCd)) {
        int spellCost = 0;
        const char *availReason = nullptr;
        if (!canPlayerCastSpellNow(cp, kSpellCreateGold, goldSpellReserve, spellCost, availReason)) {
            if (smartManaArbitrage() && strcmp(availReason, "mana-reserve") == 0
                && mana >= spellCost
                && shouldLogThrottled(tactics->manaArbitrageLogSet, tactics->lastManaArbitrageLogTick, tick, 600u)) {
                aiLog("[smart_ai] mana-arbitrage: player=%d tick=%u consumer=%s held reserve=%d mana=%d cost=%d reason=%s",
                      cp->cplayer->f0_tagId, tick, manaConsumerName(ManaConsumer::CreateGold),
                      goldSpellReserve, mana, spellCost, goldArbReason ? goldArbReason : "reserve");
            } else if (strcmp(availReason, "not-researched") != 0
                && shouldLogThrottled(tactics->resourceSkipLogged, tactics->lastResourceSkipLogTick, tick, 600u)) {
                aiLog("[smart_ai] smart-resource: create-gold skip player=%d tick=%u reason=%s "
                      "mana=%d/%d(%d%%) reserve=%d cost=%d gold=%d",
                      cp->cplayer->f0_tagId, tick, availReason, mana, maxMana, manaPct,
                      goldSpellReserve, spellCost, gold);
            }
            return tendancySpeedLeft;
        }

        dk2::Vec3i pos = {0, 0, 0};
        uint16_t tileX = 0;
        uint16_t tileY = 0;
        if (!findCreateGoldTile(cp, pos, tileX, tileY)) {
            if (shouldLogThrottled(tactics->resourceSkipLogged, tactics->lastResourceSkipLogTick, tick, 600u)) {
                aiLog("[smart_ai] smart-resource: create-gold skip player=%d tick=%u reason=no-valid-tile gold=%d",
                      cp->cplayer->f0_tagId, tick, gold);
            }
            return tendancySpeedLeft;
        }

        tactics->createGoldAttempted = true;
        tactics->lastCreateGoldTick = tick;
        int manaBefore = cp->cplayer->mana;
        if (cp->cplayer->fun_4BBD30(kSpellCreateGold, &pos, nullptr)) {
            invalidateTickCaches(cp);
            ++tactics->createGoldCastCount;
            tactics->createGoldManaSpent += std::max(0, manaBefore - cp->cplayer->mana);
            --tendancySpeedLeft;
            aiLog("[smart_ai] smart-resource: create-gold player=%d tick=%u tile=%u,%u "
                  "gold=%d cost=%d mana=%d->%d/%d(%d%%)",
                  cp->cplayer->f0_tagId, tick, (unsigned) tileX, (unsigned) tileY,
                  gold, spellCost, manaBefore, cp->cplayer->mana, maxMana, manaPct);
            if (smartSpellValue() && aiTelemetrySnapshots()) {
                char rBuf[96];
                snprintf(rBuf, sizeof(rBuf), "gold=%d flow=%d mana=%d%%",
                         gold, tactics->goldNetPer300Ticks, manaPct);
                logAiDecision(cp, tactics, tick, "spell", "CreateGold", "HoldMana", rBuf);
            }
        }
    }

    return tendancySpeedLeft;
}

// ============================================================================
// v28.0 Phase A (A6): Honest Low-APM Post-CTA Hand-Redistribute
// Runs for 90t after cancelCallToArmsClean() at human-pace (1-2 units every 4t)
// strictly on leftover action budget (never preempting Heal/Bolt/Horny!).
// Enforces all CombatPit role-separation, Skeleton/Vampire, and Training Lv<4 invariants!
// ============================================================================
namespace patch::smart_ai {
static char runPostCtaHandRedistributeImpl(dk2::MyComputerPlayer *cp, char tendancySpeedLeft, bool heartOnly) {
    if (!enabled() || !smartRoleMicro() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    if ((cp->flags & MCPF_CallToArmsInUse) != 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (tactics->postCtaRedistributeUntilTick == 0u || tick >= tactics->postCtaRedistributeUntilTick
        || (tactics->postCtaRedistributeUntilTick - tick) > 1000u) {
        tactics->postCtaRedistributeUntilTick = 0u;
        return tendancySpeedLeft;
    }
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;
    uint16_t myTag = cp->cplayer->f0_tagId;
    bool heartUrgent = (tactics->postCtaWasHeartDanger || tactics->situation.heartInDanger);
    // v28.0 Phase D2 (D2.2): From careBudget (heartOnly=true), run ONLY on genuine Heart danger so
    // peaceful Library/Workshop redistribution NEVER steals careBudget=1 from unconsciousRescue/prisonerHaul/doors!
    if (heartOnly && !heartUrgent) return tendancySpeedLeft;
    if (!heartUrgent && hasRealCombatImpl(cp)) return tendancySpeedLeft;

    // Honest human-pace APM: max 1-2 units every 4 ticks (0.2s)
    if (tactics->lastPostCtaRedistTick != 0u && tick >= tactics->lastPostCtaRedistTick
        && (tick - tactics->lastPostCtaRedistTick) < 4u) {
        return tendancySpeedLeft;
    }
    tactics->lastPostCtaRedistTick = tick;

    dk2::CRoom *anySafeLair = nullptr, *freeHatch = nullptr, *freeLib = nullptr;
    dk2::CRoom *freeWksp = nullptr, *freePit = nullptr, *freeTrain = nullptr;
    bool pendingRes = playerHasPendingResearch(cp);
    bool pendingMfg = (cp->cplayer->manufactures.numberOfUsedItems > 0);
    bool canPaidTrain = (cp->cplayer->money >= goldTrainingMinGold() && !isPrePaydayTrainingFreeze(cp));

    if (!heartUrgent) {
        HotPoint hotPoints[16];
        int hotCount = collectHotPoints(cp, hotPoints, 16);
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *rm) {
            if (!rm || rm->functional == 0) return;
            // v28.0 Phase D (D4): Verify every destination room is safe (isRoomSafeForNonCombat) AND
            // allow returning wounded/existing veterans into a FULL Lair where their beds already sit!
            if (!isRoomSafeForNonCombat(cp, rm, hotPoints, hotCount, tick)) return;
            if (rm->typeId == CRoom_typeId_unk_2) {
                if (!anySafeLair || (!roomHasFreeSpot(anySafeLair) && roomHasFreeSpot(rm))) anySafeLair = rm;
                return;
            }
            if (rm->typeId == CRoom_typeId_Hatchery) {
                if (!freeHatch && rm->size >= 9u) freeHatch = rm;
                return;
            }
            if (!roomHasFreeSpot(rm)) return;
            if (rm->typeId == CRoom_typeId_Library && !freeLib) freeLib = rm;
            else if (rm->typeId == CRoom_typeId_Workshop && !freeWksp) freeWksp = rm;
            else if (rm->typeId == CRoom_typeId_CombatPit && rm->size >= 12u && !freePit) freePit = rm;
            else if (rm->typeId == CRoom_typeId_unk_7 && rm->size >= 9u && !freeTrain) freeTrain = rm;
        });
    }

    int maxMoves = std::min<int>(2, (int) tendancySpeedLeft);
    int moved = 0;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (moved >= maxMoves || tendancySpeedLeft <= 0) break;
        if (!c || !isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
        if (c->isInBattleFlag != 0 || cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
        if ((c->creatureData->flags & 0x4000) != 0) continue;  // never Horny/special
        if ((c->stateFlags & 0x00208001u) != 0) continue;
        if (c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xD8
            || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52
            || c->cstate.currentStateId == 193) continue;
        if (c->typeId == 7u || c->typeId == 12u) continue;  // never hand-recall trash fillers
        int cx = (int) (c->f16_pos.x >> 12);
        int cy = (int) (c->f16_pos.y >> 12);
        int dHeart = std::max(std::abs(cx - (int) heart->x), std::abs(cy - (int) heart->y));
        if (dHeart <= 14) continue;  // already home!
        if (wasTagOnCooldown(tactics->roleMicroCooldowns,
                             (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                             c->f0_tagId, tick, 60u)) continue;

        int hpPct = creatureHealthPercent(c);
        uint16_t dropX = 0, dropY = 0;
        const char *destName = nullptr;
        bool isPitDrop = false;

        if (heartUrgent) {
            if (hpPct < 50) continue;
            if (findNearestSafeOwnDropTile(cp, c, heart->x, heart->y, 5, dropX, dropY)
                || findValidDropTileAroundPoint(cp->world, myTag, c, heart->x, heart->y, 4, dropX, dropY)) {
                destName = "HeartDefense";
            }
        } else {
            dk2::CRoom *dest = nullptr;
            bool isHungry = (c->cstate.fun_478050() == 13 && !isSkeletonCreature(c) && !isVampireCreature(c));
            if (hpPct < 75) {
                dest = anySafeLair ? anySafeLair : freeHatch;
                destName = anySafeLair ? "Lair(heal)" : "Hatchery(heal)";
            } else if (isHungry && freeHatch) {
                dest = freeHatch;
                destName = "Hatchery(feed)";
            } else if (freeLib && pendingRes && (isWarlockCreature(c) || isHeroWizard(c))) {
                dest = freeLib;
                destName = "Library";
            } else if (freeWksp && pendingMfg && isWorkshopSpecialist(c)) {
                dest = freeWksp;
                destName = "Workshop";
            } else {
                // v28.0 Phase D (D4): No 75..79% HP dead zone — healthy fighters >= 80% enter CombatPit,
                // 75..79% fall smoothly into Training (lv < 4) or safe Lair/Hatchery!
                bool canPit = (hpPct >= 80 && freePit && !isSkeletonCreature(c)
                               && (!isVampireCreature(c) || c->level >= 4)
                               && c->level < arenaMaxLevel());
                if (canPit && arenaSeparateRoles()) {
                    int mCnt = 0, rCnt = 0;
                    inspectRoomRoles(cp, freePit, mCnt, rCnt, nullptr, nullptr);
                    DropRole cr = creatureDropRole(c);
                    if ((cr == DropRole::Melee && (rCnt > 0 || mCnt == 0))
                        || (cr == DropRole::RangedOrMagic && (mCnt > 0 || rCnt == 0))) {
                        canPit = false;
                    }
                }
                if (canPit) {
                    dest = freePit;
                    destName = "CombatPit";
                    isPitDrop = true;
                } else if (freeTrain && canPaidTrain && c->level < 4) {
                    dest = freeTrain;
                    destName = "Training";
                } else if (anySafeLair) {
                    dest = anySafeLair;
                    destName = "Lair";
                } else if (freeHatch) {
                    dest = freeHatch;
                    destName = "Hatchery";
                }
            }
            if (dest && findValidRoomDropTile(cp->world, myTag, c, dest, dropX, dropY)) {
                // dropX/dropY ready
            } else {
                destName = nullptr;
            }
        }

        if (destName && dropX > 0 && dropY > 0
            && safeMoveCreatureToTile(cp, c, dropX, dropY, "post-cta-redist")) {
            recordTagCooldown(tactics->roleMicroCooldowns,
                              (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                              tactics->roleMicroCooldownNext, c->f0_tagId, tick, true);
            if (isPitDrop) {
                recordTagCooldown(tactics->arenaRotateCooldowns,
                                  (int) (sizeof(tactics->arenaRotateCooldowns) / sizeof(tactics->arenaRotateCooldowns[0])),
                                  tactics->arenaRotateCooldownNext, c->f0_tagId, tick, true);
            }
            ++moved;
            ++tactics->postCtaRedistMoves;
            --tendancySpeedLeft;
            if (tactics->postCtaRedistMoves <= 10 || (tactics->postCtaRedistMoves % 15) == 0) {
                aiLog("[smart_ai] post-cta-redist: player=%d tick=%u tag=%d(type=%u lv=%d hp=%d%%) (%d,%d) -> %s(%u,%u) (total=%d)",
                      (int) myTag, tick, (int) c->f0_tagId, (unsigned) c->typeId, (int) c->level, hpPct,
                      cx, cy, destName, (unsigned) dropX, (unsigned) dropY, tactics->postCtaRedistMoves);
            }
        }
    }
    return tendancySpeedLeft;
}
}  // namespace patch::smart_ai

char patch::smart_ai::tickPostCtaHandRedistribute(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    return runPostCtaHandRedistributeImpl(cp, tendancySpeedLeft, false);
}

char patch::smart_ai::tickPostCtaHeartEmergencyRecall(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    return runPostCtaHandRedistributeImpl(cp, tendancySpeedLeft, true);
}

