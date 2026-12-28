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
        // v26.0 + v29.0 A15++: Heart danger or a CLOSE base siege (<= 22 tiles from Heart!) immediately
        // evacuates & pauses CombatPit; distant center-map skirmishes (> 22 tiles from Heart without CTA
        // and <= 50% army engaged) NEVER stall rear Arena training (fixes 71-second Blue Arena drought!).
        if (tactics && tactics->situation.heartInDanger) return true;
        if (tactics && tactics->siegeAlarmActive) {
            dk2::Pos2us *hPos = (cp && cp->cplayer) ? cp->cplayer->getDungeonHeartPosition() : nullptr;
            bool closeSiege = (!hPos || tactics->siegeAlarmX == 0u || tactics->siegeAlarmY == 0u)
                              || (std::max(std::abs((int) tactics->siegeAlarmX - (int) hPos->x),
                                           std::abs((int) tactics->siegeAlarmY - (int) hPos->y)) <= 22);
            if (closeSiege) return true;
        }
        if (!patch::smart_ai::detail::hasRealCombatImpl(cp)) return false;
        if (!tactics) return true;
        if ((cp->flags & MCPF_CallToArmsInUse) != 0 || tactics->fairCtaActive) return true;
        int living = patch::smart_ai::detail::countLivingCombatCreatures(cp);
        if (living < 8) return true;
        if (tactics->situation.fightingCount * 2 > living) return true;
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
    if (ticksLeft <= 0 || ticksLeft > 600) return false;
    int wage = tactics->totalArmyWage;
    if (wage <= 0) return false;
    // v29.0 A4-1 (#70): Freeze paid Training Room whenever gold < 130% of upcoming Payday wages!
    return money < (wage * 130) / 100;
}

char patch::smart_ai::dispatchSmartArenaTraining(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartArenaTactics()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;
    uint32_t tick = cp->world->getGameTick();
    // v29.0 A7-1: 12t internal throttle prevents 80 scans/sec when peace RNG skip is bypassed!
    if (tactics->lastArenaScanTick != 0u && tick >= tactics->lastArenaScanTick
        && (tick - tactics->lastArenaScanTick) < 12u) {
        return tendancySpeedLeft;
    }
    tactics->lastArenaScanTick = tick;
    // v16.2/v25.0 + v26.0 Wave 4G (#53): NEVER pull fighters off an active CTA, real combat emergency,
    // or within 180t of a CombatPit emergency evacuation!
    if (isArenaCombatEmergency(cp, tactics) || (cp->flags & MCPF_CallToArmsInUse) != 0 || tactics->fairCtaActive
        || (tactics->lastArenaCombatEvacTick != 0u && tick >= tactics->lastArenaCombatEvacTick
            && (tick - tactics->lastArenaCombatEvacTick) < 90u)) {
        return tendancySpeedLeft;
    }
    bool distantSkirmish = hasRealCombatImpl(cp);
    // v30.0 Wave E7-3: When MyComputerPlayer passes full 2 slots for tendancySpeed == 2 in peace,
    // keep 1 macro slot on ALL routine pre-steps, pitCount == 0, and occ >= 4; spend both slots
    // strictly for 0->2 atomic-pair, <4 fast-fill, or batch-for-warlocks evacuation!
    const bool softReserveOneSlot = (smartTickBudget() && cp->tendancySpeed == 2
                                     && tendancySpeedLeft == 2 && !distantSkirmish);
    const int minSlotsToKeep = softReserveOneSlot ? 1 : 0;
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
    // v29.0 Stage 1 (#36): Restore distantSkirmish behavior — block Training/Pit ONLY on active CTA or
    // real base/arena emergency (already checked above), while distantSkirmish still runs at reduced pace!
    if ((cp->flags & MCPF_CallToArmsInUse) != 0 || tactics->fairCtaActive) {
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
    if (smallPitCount > 0 && tendancySpeedLeft > minSlotsToKeep) {
        for (int sp = 0; sp < smallPitCount && tendancySpeedLeft > minSlotsToKeep; ++sp) {
            dk2::CRoom *tinyPit = smallPits[sp];
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (tendancySpeedLeft <= minSlotsToKeep) break;
                if (!isLivingCombatCreature(c) || !c->_belongsTo(cp->cplayer->f0_tagId)) continue;
                if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                if ((c->stateFlags & 0x00200001u) != 0) continue;
                if (c->cstate.currentStateId == 0x4C || isUnconsciousBody(c)) continue;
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
    // v15.2/v24.6 + v29.0 A16-118 (SSOT Shadow-Gate Sweep): Use true countActiveResearchers() and
    // obey single unifiedLibQuotaArena = computeDesiredLibraryResearchers(cp, tactics) with 0 hardcoded caps!
    int activeResNow = countActiveResearchers(cp->cplayer);
    bool corePendPre = isSpellPendingResearch(cp, kSpellHeal) || isSpellPendingResearch(cp, kSpellThunderbolt);
    int unifiedLibQuotaArena = pendingRes ? computeDesiredLibraryResearchers(cp, tactics) : 0;
    if (smartLibraryGrowth() && pendingRes && activeResNow < unifiedLibQuotaArena) {
        dk2::CRoom *libRoom = nullptr;
        if (cp->cplayer->findRoomOfType(CRoom_typeId_Library, &libRoom)
            && libRoom && !libRoom->destroyed && !libRoom->beingDeleted
            && roomHasFreeSpot(libRoom)) {
            reserveWarlocksForLib = true;
        }
    }

    // v30.0 Wave E7-6: Count non-filler combat creatures once (excluding Goblin/Firefly/Troll & their uniques)
    // so core-tier priority & filler penalty (-120) activate cleanly when >= 4 stronger fighters exist!
    int nonFillerCombatTotal = 0;
    for (dk2::CCreature *cc : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(cc)) continue;
        uint8_t ctid = cc->typeId;
        if (ctid != CCreature_typeId_Goblin && ctid != CCreature_typeId_EliteGoblin
            && ctid != CCreature_typeId_Firefly && ctid != CCreature_typeId_EliteFirefly
            && ctid != CCreature_typeId_Troll && ctid != CCreature_typeId_EliteKnud) {
            ++nonFillerCombatTotal;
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
                if (ctid != CCreature_typeId_Goblin && ctid != CCreature_typeId_EliteGoblin
                    && ctid != CCreature_typeId_Firefly && ctid != CCreature_typeId_EliteFirefly) {
                    ++nonFillerCombat;
                }
            }
            if (nonFillerCombat >= 2) {
                skipFillersInPit = true;
            }
        }
    }

    // v29.0 A7-1 + A7-2: Pre-scan ABOVE isCreatureEligibleForSmartTraining (which filters Lv8+ & wounded!):
    //  1) Wounded Arena Spectators (standing on CombatPit rim or Idle with hp <= minPitHp):
    //     - Branch A (async CShot Heal!): cast Heal + mark spectatorHealPending(30t) + arenaReadyReturnTags (NO fallthrough!)
    //     - Branch B (no Heal / low mana / hp < 35%): ferry immediately to Hatchery (>=25%, non-undead) or Lair + arenaReadyReturnTags!
    //  2) Idle Lv8+ Arena Graduates -> Temple prayer (strictly when creaturePrayerMana(c) > 0 && mana < 85%!)
    {
        uint16_t myTagPre = cp->cplayer->f0_tagId;
        // v30.0 Wave E4a-1 (S6-01): Sync minPitHpPre strictly with main dispatch loop (40/48% at >=25% mana)
        // so arena-spectator-recover never tug-of-wars 41..62% HP fighters back out of CombatPit!
        bool hasPitHealManaPre = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3)
                                 && cp->cplayer->maxMana > 0
                                 && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 25;
        int minPitHpPre = hasPitHealManaPre ? 40 : 48;
        bool healOnDeck = (!distantSkirmish && !tactics->situation.heartInDanger
                           && cp->cplayer->fun_4BAFA0(kSpellHeal) == 3
                           && !isHornyManaBankingActive(cp, tactics, tick)
                           && (tactics->lastSpectatorHealTick == 0u || tick < tactics->lastSpectatorHealTick
                               || (tick - tactics->lastSpectatorHealTick) >= 30u));
        int hWarFloor = 105000;
        bool hWarHeld = isHornyWarchestHeld(cp, tactics, tick, &hWarFloor);
        dk2::CRoom *safeHatchPre = nullptr;
        dk2::CRoom *safeLairPre = nullptr;
        dk2::CRoom *safeTemplePre = nullptr;
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *rm) {
            if (!rm || rm->destroyed || rm->beingDeleted) return;
            if (rm->typeId == kRoomHatchery && rm->functional != 0 && (!safeHatchPre || rm->size > safeHatchPre->size)) {
                safeHatchPre = rm;
            } else if (rm->typeId == kRoomLair && (!safeLairPre || rm->size > safeLairPre->size)) {
                safeLairPre = rm;
            } else if (rm->typeId == CRoom_typeId_Temple && rm->functional != 0 && roomHasFreeSpot(rm)
                       && (!safeTemplePre || rm->size > safeTemplePre->size)) {
                safeTemplePre = rm;
            }
        });
        int specActs = 0;
        int manaPctPre = (cp->cplayer->maxMana > 0)
                         ? (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) : 100;
        auto markArenaReadyReturn = [&](uint16_t cTag) {
            for (int ri = 0; ri < 16; ++ri) {
                if (tactics->arenaReadyReturnTags[ri] == cTag) {
                    tactics->arenaReadyReturnTick[ri] = tick;
                    return;
                }
            }
            uint8_t slot = tactics->arenaReadyReturnNext & 15u;
            tactics->arenaReadyReturnNext = (uint8_t) ((tactics->arenaReadyReturnNext + 1u) & 15u);
            tactics->arenaReadyReturnTags[slot] = cTag;
            tactics->arenaReadyReturnTick[slot] = tick;
        };
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (specActs >= 2 || tendancySpeedLeft <= minSlotsToKeep) break;
            if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTagPre)) continue;
            if (cp->cplayer->hasThingInHand(c->f0_tagId) || c->isInBattleFlag != 0) continue;
            if ((c->stateFlags & 0x00308001u) != 0u) continue;
            if (isUnconsciousBody(c) || c->cstate.currentStateId == 0x4C
                || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52
                || c->cstate.currentStateId == 193) continue;
            if (isProtectedResearcher(cp, c) || isProtectedWorkshopCrafter(cp, c)) continue;
            bool spectatingPit = isCreatureSpectatingPit(c);
            bool isIdlePre = (c->cstate.sub_478A20() == 5);
            if (!spectatingPit && !isIdlePre) continue;
            if (isWoundedRecoveryActive(cp, c) || wasRecentlyEvacuated(*tactics, c->f0_tagId, tick)) continue;
            if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, c->f0_tagId, tick, 90u)) continue;
            if (wasTagOnCooldown(tactics->spectatorHealPending, c->f0_tagId, tick, 30u)) continue;

            int chp = creatureHealthPercent(c);
            int clv = (int) c->level;
            // (1) Idle Lv8+ Arena Graduates -> Temple prayer when creaturePrayerMana > 0 & mana < 85%!
            // v30.0 Wave E15-P2-7 (BUG-S6-02): Use SSOT creatureIsInRoom (handles roomId == 0 cleanly!).
            if (!distantSkirmish && clv >= 8 && chp >= 75 && safeTemplePre && manaPctPre < 85
                && creaturePrayerMana(c) > 0 && !creatureIsInRoom(cp, c, safeTemplePre)
                && !wasTagOnCooldown(tactics->roleMicroCooldowns, c->f0_tagId, tick, 240u)) {
                uint16_t tx = 0, ty = 0;
                if (findValidRoomDropTile(cp->world, myTagPre, c, safeTemplePre, tx, ty)
                    && safeMoveCreatureToTile(cp, c, tx, ty, "arena-grad-temple")) {
                    recordTagCooldown(tactics->roleMicroCooldowns, tactics->roleMicroCooldownNext, c->f0_tagId, tick, true);
                    --tendancySpeedLeft;
                    ++specActs;
                    aiLog("[smart_ai] arena-grad-temple: player=%d tick=%u tag=%d(lvl=%d) -> Temple(%u,%u)",
                          (int) myTagPre, tick, (int) c->f0_tagId, clv, (unsigned) tx, (unsigned) ty);
                }
                continue;
            }
            // (2) Wounded Pit Spectator / Idle fighter below Pit entry HP threshold!
            if (pitCount == 0 || clv >= 8) continue;
            int needHpCut = (isVampireCreature(c) || isSkeletonCreature(c)) ? 75 : minPitHpPre;
            if (chp > needHpCut) continue;
            if (wasTagOnCooldown(tactics->arenaCreatureCooldowns, c->f0_tagId, tick, 90u)) continue;
            int effV = effectiveUnitValue(c->typeId, clv);
            // Branch A: Async CShot Heal (if Heal ready & mana safe & not Lv1 fodder < 450 & hp >= 35%)!
            int minHealMana = (effV >= 1500) ? 15000 : 25000;
            bool allowSpecHeal = healOnDeck && effV >= 450 && chp >= 35
                                 && cp->cplayer->mana >= minHealMana
                                 && (!hWarHeld || (cp->cplayer->mana - 5000) >= hWarFloor);
            if (allowSpecHeal) {
                int spCost = 0;
                const char *spMode = nullptr;
                const char *spReas = nullptr;
                if (canPlayerCastSpellNow(cp, kSpellHeal, minHealMana - 5000, spCost, spReas)
                    && castSpellAtTargetCreature(cp, kSpellHeal, c, spMode, spReas)) {
                    tactics->lastSpectatorHealTick = tick;
                    recordTagCooldown(tactics->spectatorHealPending, tactics->spectatorHealPendingNext,
                                      c->f0_tagId, tick, true);
                    markArenaReadyReturn(c->f0_tagId);
                    --tendancySpeedLeft;
                    ++specActs;
                    aiLog("[smart_ai] arena-spectator-heal: player=%d tick=%u tag=%d(lvl=%d,hp=%d%%) mode=%s mana=%d",
                          (int) myTagPre, tick, (int) c->f0_tagId, clv, chp, spMode ? spMode : "cast", cp->cplayer->mana);
                    continue;  // Async CShot: NEVER fall through to Branch B on same tick!
                }
            }
            // v30.0 Wave E4a-1 (S6-01): Branch B — NEVER send Skeletons to Lair (Lair does not heal Skeletons!),
            // send to Hatchery ONLY when actually hungry (fun_478050() == 13), otherwise Lair, AND check physical tile!
            if (isSkeletonCreature(c)) continue;
            bool hungryPre = (!isVampireCreature(c) && c->cstate.fun_478050() == 13);
            dk2::CRoom *recRm = (hungryPre && safeHatchPre) ? safeHatchPre : safeLairPre;
            if (recRm) {
                bool alreadyInRec = (c->roomId == recRm->f0_tagId);
                if (!alreadyInRec) {
                    int cxR = (int) (c->f16_pos.x >> 12);
                    int cyR = (int) (c->f16_pos.y >> 12);
                    if (cp->world->v_testCoordsInBounds_509090((uint32_t) cxR, (uint32_t) cyR)) {
                        dk2::MyMapElement *meR = cp->world->v_getMapElem(cxR, cyR);
                        if (meR && (uint16_t) (meR->_roomIdFFF & 0x0FFFu) == recRm->f0_tagId) {
                            alreadyInRec = true;
                        }
                    }
                }
                if (alreadyInRec) continue;
                uint16_t rx = 0, ry = 0;
                if (findValidRoomDropTile(cp->world, myTagPre, c, recRm, rx, ry)
                    && safeMoveCreatureToTile(cp, c, rx, ry, "arena-spectator-recover")) {
                    rememberWoundedRecovery(*tactics, c->f0_tagId, tick, 150);
                    markArenaReadyReturn(c->f0_tagId);
                    recordTagCooldown(tactics->arenaCreatureCooldowns, tactics->arenaCreatureCooldownNext,
                                      c->f0_tagId, tick, true);
                    --tendancySpeedLeft;
                    ++specActs;
                    aiLog("[smart_ai] arena-spectator-recover: player=%d tick=%u tag=%d(lvl=%d,hp=%d%%) -> %s(%u,%u)",
                          (int) myTagPre, tick, (int) c->f0_tagId, clv, chp,
                          friendlyRoomName((int) recRm->typeId), (unsigned) rx, (unsigned) ry);
                }
            }
        }
        if (tendancySpeedLeft <= 0) return 0;
    }

    struct TraineeCandidate {
        dk2::CCreature *creature = nullptr;
        int level = 1;
        int hpPercent = 100;
        DropRole role = DropRole::Melee;
        bool preferPit = false;
        bool inTrainingNow = false;
        bool isCoreTier = false;
        bool corePrioApplied = false;
        bool e20Overdrive = false;
        bool e20RimPull = false;
        bool e20bGuardPull = false;
        bool e20bDarkAngelPit = false;
        bool e20cHybridPit = false;
        bool isRimRangedNovice = false;
        int score = 0;
    };
    std::vector<TraineeCandidate> candidates;

    // v30.0 Wave E20b-1 + E20c-1: Hybrid elites/bruisers (DarkAngel 23/44, Maiden 45, Vampire 8/42, Monk 19)
    // Lv1..7 spar with Melee in CombatPit (NOT fragile novice casters!)
    auto isHybridArenaMelee = [](const dk2::CCreature *ac) -> bool {
        if (!ac || (int) ac->level >= 8) return false;
        return isDarkAngelCreature(ac) || ac->typeId == 45u /*Maiden*/
               || isVampireCreature(ac) || isHeroMonk(ac);
    };
    auto arenaRoleFor = [&](const dk2::CCreature *ac) -> DropRole {
        if (ac && pitCount > 0 && isHybridArenaMelee(ac)) {
            return DropRole::Melee;
        }
        return creatureDropRole(ac);
    };
    auto inspectPitRolesE20b = [&](dk2::CRoom *pit, int &outM, int &outR,
                                   int *outMinL = nullptr, int *outMaxL = nullptr) {
        outM = 0;
        outR = 0;
        if (outMinL) *outMinL = 99;
        if (outMaxL) *outMaxL = 0;
        if (!pit) return;
        for (dk2::CCreature *pc : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(pc) || !isActiveOrFreshPitOccupant(cp, pc, pit)) continue;
            int plv = (int) pc->level;
            if (outMinL && plv < *outMinL) *outMinL = plv;
            if (outMaxL && plv > *outMaxL) *outMaxL = plv;
            if (arenaRoleFor(pc) == DropRole::RangedOrMagic) ++outR;
            else ++outM;
        }
    };
    bool hasWarlockOwnedPit = (cp->cplayer->GetNumberOfCreaturesOfType(5u /*Warlock*/)
                               + cp->cplayer->GetNumberOfCreaturesOfType(34u /*Almeric*/)
                               + cp->cplayer->GetNumberOfCreaturesOfType(16u /*Wizard*/)) > 0;
    bool guardPullPeaceNow = (pitCount > 0 && !tactics->situation.heartInDanger && !hasRealCombatImpl(cp));

    dk2::CRoom *hatchHoldChk = nullptr;
    bool hasHatchForHold = (cp->cplayer->findRoomOfType(kRoomHatchery, &hatchHoldChk) != 0
                            && hatchHoldChk && !hatchHoldChk->destroyed && hatchHoldChk->functional != 0);
    // v29.0 A16-42: Compute Lair free beds ONCE before candidate scan — homeless newcomers (lairId == 0)
    // may enter CombatPit STRICTLY when a functional Lair has >= 1 free bed so evacuation at 15% HP ALWAYS works!
    RoomInventory arenaLairInv;
    collectRoomInventory(cp, arenaLairInv);
    bool hasFunctionalLairNow = (arenaLairInv.lair.functionalRooms > 0);
    int freeLairBedsNow = std::max(0, arenaLairInv.lair.capacity - arenaLairInv.lair.used);
    dk2::CRoom *fastLibRoom = nullptr;
    if (pendingRes && activeResNow < unifiedLibQuotaArena && hasFreeLibraryBookcaseSlotCached(cp)) {
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *rm) {
            if (!rm || rm->destroyed || rm->beingDeleted || rm->functional == 0) return;
            if (rm->typeId == CRoom_typeId_Library && roomHasFreeSpot(rm) && !fastLibRoom) {
                fastLibRoom = rm;
            }
        });
    }
    const int e20PitMaxLvl = std::min(8, arenaMaxLevel());
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        // v30.0 Wave E20-3: Detect CombatPit rim spectators physically (works even when c->roomId == 0!).
        bool isPitRimSpectator = false;
        if (pitCount > 0 && c && isLivingCombatCreature(c) && c->isInBattleFlag == 0
            && (c->stateFlags & 0x00008000u) == 0u) {
            for (int piR = 0; piR < pitCount; ++piR) {
                if (creatureIsInRoom(cp, c, combatPits[piR])
                    && !isActiveOrFreshPitOccupant(cp, c, combatPits[piR])) {
                    isPitRimSpectator = true;
                    break;
                }
            }
        }
        // v30.0 Wave E20b-2: Detect GuardPost patrollers ABOVE L547 filter — both standing physically on GuardPost
        // (roomId or tile _roomIdFFF) AND walking to / actively guarding GuardPost (BIN DKII-DX.EXE 0x00462850 /
        // 0x0047D4D4: GuardState 0x61..0x64, PatrolState 0xAA, transit st=6..9 with utilityNewState 0x61..0x64)!
        bool isGuardPostPatroller = false;
        if (guardPullPeaceNow && c && isLivingCombatCreature(c) && c->isInBattleFlag == 0
            && (c->stateFlags & 0x00008000u) == 0u) {
            uint16_t gpTag = c->roomId;
            if (!isValidRoomTag(gpTag) && cp->world) {
                int gtx = (int) (c->f16_pos.x >> 12);
                int gty = (int) (c->f16_pos.y >> 12);
                if (cp->world->v_testCoordsInBounds_509090((uint32_t) gtx, (uint32_t) gty)) {
                    dk2::MyMapElement *gme = cp->world->v_getMapElem(gtx, gty);
                    if (gme) gpTag = (uint16_t) (gme->_roomIdFFF & 0x0FFFu);
                }
            }
            if (isValidRoomTag(gpTag)) {
                const dk2::CRoom *gpRm = (const dk2::CRoom *) dk2::sceneObjects[gpTag];
                if (gpRm && !gpRm->destroyed && !gpRm->beingDeleted && gpRm->typeId == CRoom_typeId_GuardPost) {
                    isGuardPostPatroller = true;
                }
            }
            if (!isGuardPostPatroller) {
                uint32_t stG = c->cstate.currentStateId;
                int ustG = c->cstate.utilityNewState;
                if ((stG >= 0x61u && stG <= 0x64u) || stG == 0xAAu
                    || (stG >= 6u && stG <= 9u && ustG >= 0x61 && ustG <= 0x64)) {
                    isGuardPostPatroller = true;
                }
            }
        }
        bool eligibleStd = isCreatureEligibleForSmartTraining(cp, c, tick);
        bool e20Overdrive = false;
        bool e20RimPullCand = false;
        bool e20bGuardPullCand = false;
        bool e20bDarkAngelPull = false;
        if (c && pitCount > 0 && isLivingCombatCreature(c) && c->creatureData
            && (c->creatureData->flags & 0x4000) == 0
            && c->_belongsTo(cp->cplayer->f0_tagId)
            && !cp->cplayer->hasThingInHand(c->f0_tagId)
            && c->isInBattleFlag == 0
            && (e20PitMaxLvl <= 0 || (int) c->level < e20PitMaxLvl)
            && (c->stateFlags & 0x00208001u) == 0u
            && c->cstate.currentStateId != 0x4Cu
            && c->cstate.currentStateId != 51u
            && c->cstate.currentStateId != 52u
            && c->cstate.currentStateId != 193u
            && !isUnconsciousBody(c)
            && !c->fun_48F350()
            && !c->fun_4888C0_checkState()
            && c->fun_45A6D0(0)
            && !isWoundedRecoveryActive(cp, c)
            && !isSlapDropProtected(cp, c, 100)
            && c->cstate.anger.state == 0
            && c->paymentNeeded == 0 && c->paymentAttempts == 0) {
            int hpPre = creatureHealthPercent(c);
            uint16_t myTagE20 = cp->cplayer->f0_tagId;
            bool isHybridPitLv1to7 = isHybridArenaMelee(c)
                                     && !(isVampireCreature(c) && (int) c->level < 4);
            bool inLibE20 = isCreatureInOwnLibrary(cp->world, myTagE20, c);
            bool inWkspE20 = isCreatureInOwnWorkshop(cp->world, myTagE20, c);
            bool inTempleE20 = false;
            if (isValidRoomTag(c->roomId)) {
                const dk2::CRoom *rmE20 = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                if (rmE20 && rmE20->typeId == CRoom_typeId_Temple) inTempleE20 = true;
            } else if (cp->world) {
                int ttx = (int) (c->f16_pos.x >> 12);
                int tty = (int) (c->f16_pos.y >> 12);
                if (cp->world->v_testCoordsInBounds_509090((uint32_t) ttx, (uint32_t) tty)) {
                    dk2::MyMapElement *tme = cp->world->v_getMapElem(ttx, tty);
                    uint16_t trTag = tme ? (uint16_t) (tme->_roomIdFFF & 0x0FFFu) : 0u;
                    if (isValidRoomTag(trTag)) {
                        const dk2::CRoom *trRm = (const dk2::CRoom *) dk2::sceneObjects[trTag];
                        if (trRm && !trRm->destroyed && !trRm->beingDeleted && trRm->typeId == CRoom_typeId_Temple) {
                            inTempleE20 = true;
                        }
                    }
                }
            }
            // v30.0 Wave E20b-1 + E20c-1: Exclude hybrid Lv1..7 (DarkAngel/Maiden/Vampire4+/Monk) from Library/Temple lock!
            bool inProdRoomE20 = inWkspE20 || (!isHybridPitLv1to7 && (inLibE20 || inTempleE20));
            if (isPitRimSpectator && hpPre >= 72 && c->lastDroppedCounter >= 40u) {
                e20RimPullCand = true;
            }
            if (isGuardPostPatroller && !inProdRoomE20 && !isCreatureSatisfyingBasicNeed(cp, c)
                && hpPre >= 72 && c->lastDroppedCounter >= 40u) {
                e20bGuardPullCand = true;
            }
            // v30.0 Wave E20b-1 + E20c-1: Pull healthy happy DarkAngel/Maiden/Vampire4+/Monk Lv1..7 from Library/Temple to Pit!
            if (!eligibleStd && isHybridPitLv1to7 && (inLibE20 || inTempleE20)
                && (!inLibE20 || hasWarlockOwnedPit)
                && !isCreatureSatisfyingBasicNeed(cp, c) && hpPre >= 72 && c->lastDroppedCounter >= 40u) {
                e20bDarkAngelPull = true;
            }
            // v30.0 Wave E20-2 (Training Overdrive): Pull happy (anger==0), healthy (>=80% HP), paid creatures
            // right off routine Lair/Hatchery rest/food into CombatPit (strictly honoring anger>0 / hp<70 / payday!).
            if (!eligibleStd && !inProdRoomE20 && hpPre >= 80 && c->lastDroppedCounter >= 50u
                && isCreatureSatisfyingBasicNeed(cp, c)) {
                e20Overdrive = true;
            }
        }
        if (!eligibleStd && !e20Overdrive && !e20RimPullCand && !e20bGuardPullCand && !e20bDarkAngelPull) continue;
        // v29.0 A16-42 (Lair-Safe Arena Gate): NEVER send a homeless non-Skeleton creature (lairId == 0)
        // into CombatPit unless a functional Lair with >= 1 free bed exists to evacuate & heal it at 15% HP!
        if (!isSkeletonCreature(c) && c->lairId == 0u && (!hasFunctionalLairNow || freeLairBedsNow <= 0)) {
            continue;
        }
        // v29.0 A7-2 (hold_needy) + v30.0 Wave E20-2: Respect hungry/unpaid holds, while allowing happy
        // (anger==0) healthy (>=75% HP) paid creatures to enter CombatPit Overdrive without food-idle stalls!
        bool isHungryHold = (!e20Overdrive && !isSkeletonCreature(c) && !isVampireCreature(c) && hasHatchForHold
                             && c->cstate.fun_478050() == 13);
        bool isUnpaidHold = (!isSkeletonCreature(c)
                             && (c->paymentAttempts > 0 || c->paymentNeeded > 0)
                             && cp->cplayer->money >= std::max(1, (int) c->paymentNeeded));
        if (isHungryHold || isUnpaidHold) {
            uint32_t heldSince = 0u;
            for (int ni = 0; ni < 16; ++ni) {
                if (tactics->needyHoldSince[ni].used && tactics->needyHoldSince[ni].tag == c->f0_tagId) {
                    heldSince = tactics->needyHoldSince[ni].tick;
                    break;
                }
            }
            if (heldSince == 0u || tick < heldSince) {
                recordTagCooldown(tactics->needyHoldSince, tactics->needyHoldSinceNext, c->f0_tagId, tick, true);
                continue;
            }
            if ((tick - heldSince) < 1200u) {
                continue;
            }
        } else {
            // v29.0 A11-17: Clear needyHoldSince once creature is fed & paid so future Paydays aren't bypassed!
            for (int ni = 0; ni < 16; ++ni) {
                if (tactics->needyHoldSince[ni].used && tactics->needyHoldSince[ni].tag == c->f0_tagId) {
                    tactics->needyHoldSince[ni].used = false;
                    tactics->needyHoldSince[ni].tag = 0u;
                    tactics->needyHoldSince[ni].tick = 0u;
                }
            }
        }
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
        // v29.0 hotfix: Detect fighters inside paid TrainingRoom early so we can immediately promote
        // them to a free compatible CombatPit (45t cooldown instead of 180t, #1 priority score).
        bool inTrainingNow = false;
        // v29.0 A15++ + A16-7 + Wave E20-3: Detect GuardPost wanderers (isPitRimSpectator already detected physically!)
        bool isGuardPostLoafer = false;
        if (isValidRoomTag(c->roomId)) {
            const dk2::CRoom *curRmEarly = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (curRmEarly && curRmEarly->typeId == kRoomTraining) {
                inTrainingNow = true;
            } else if (curRmEarly && curRmEarly->typeId == kRoomCombatPit
                       && (c->stateFlags & 0x00008000u) == 0u && c->isInBattleFlag == 0) {
                isPitRimSpectator = true;
            } else if (curRmEarly && curRmEarly->typeId == CRoom_typeId_GuardPost
                       && !tactics->situation.heartInDanger && !hasRealCombatImpl(cp)) {
                isGuardPostLoafer = true;
            }
        }
        if (c->lastDroppedCounter < 40u) continue;  // Symmetric drop-stun guard (Expirience #3!)
        // v29.0 A7-1 <-> A10-3 seam: Healed fighters in arenaReadyReturnTags bypass arenaCreatureCooldowns at hp>=82%!
        bool fastArenaReturn = false;
        int hp = creatureHealthPercent(c);
        if (hp >= 82 && !isWoundedRecoveryActive(cp, c)) {
            for (int ri = 0; ri < 16; ++ri) {
                if (tactics->arenaReadyReturnTags[ri] == c->f0_tagId
                    && tick >= tactics->arenaReadyReturnTick[ri]
                    && (tick - tactics->arenaReadyReturnTick[ri]) <= 600u) {
                    fastArenaReturn = true;
                    break;
                }
            }
        }
        bool idlePitReentry = (pitCount > 0 && c->cstate.sub_478A20() == 5 && !isWoundedRecoveryActive(cp, c));
        // v30.0 Wave E20-2/E20-3/E20b-2: Keep 90u per-tag CD on rim spectators & GuardPost patrollers (0 spam!)
        // and 120u on Overdrive!
        uint32_t arenaCdTicks = (inTrainingNow && pitCount > 0)
                                ? 45u
                                : ((isPitRimSpectator || e20bGuardPullCand || e20bDarkAngelPull) ? 90u
                                   : (e20Overdrive ? 120u
                                      : (((isGuardPostLoafer || idlePitReentry) && pitCount > 0) ? 60u : 90u)));
        if (!fastArenaReturn && wasTagOnCooldown(tactics->arenaCreatureCooldowns,
                             (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                             c->f0_tagId, tick, arenaCdTicks)) {
            continue;
        }
        int lvl = (int) c->level;
        bool isSkel = forbidSkels && isSkeletonCreature(c);
        bool isWarlock = isWarlockCreature(c);
        bool isBilePre = isBileDemonCreature(c);
        bool isDarkAngelPre = isDarkAngelCreature(c);
        bool isHybridMeleePre = isHybridArenaMelee(c);
        int totalCraftersNow = (int) cp->cplayer->GetNumberOfCreaturesOfType(10u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(35u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(3u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(41u);
        bool allowBileLv4Train = (isBilePre && lvl < 4 && totalCraftersNow >= 2);
        bool skipLibReserveForDA = ((isDarkAngelPre || isHybridMeleePre) && lvl < 8 && pitCount > 0 && hasWarlockOwnedPit);
        // v29.0 A16-118 + v30.0 Wave E20b-1: Obey SSOT unifiedLibQuotaArena strictly, while freeing
        // DarkAngel Lv1..7 to level in CombatPit whenever Warlocks/Wizards are available for Library!
        if (isProtectedResearcher(cp, c)
            || (!allowBileLv4Train && isProtectedWorkshopCrafter(cp, c))
            || (!skipLibReserveForDA && reserveWarlocksForLib && activeResNow < unifiedLibQuotaArena && creatureHasJob(c, kJobResearch))) {
            continue;
        }
        // v28.0 Phase E (E4): Exclude unique Elites (32/33) from early filler filter — only normal Goblin(7)/Firefly(12)!
        bool isEarlyFiller = (c->typeId == 7 || c->typeId == 12);
        if (skipFillersInPit && isEarlyFiller) {
            continue;
        }
        // v31.0 Wave E12-2: Under !enableDoors() && !enableTraps(), skip excess Lv1-2 Trolls in CombatPit
        // (keep 1 only if mfgQ > 0 && bileCount == 0, and never freeze Pit if map has < 2 non-filler units!).
        if (!enableDoors() && !enableTraps() && c->typeId == CCreature_typeId_Troll && lvl <= 2
            && nonFillerCombatTotal >= 2) {
            int trollCntPit = (int) cp->cplayer->GetNumberOfCreaturesOfType(10u);
            int bileCntPit = (int) cp->cplayer->GetNumberOfCreaturesOfType(3u)
                             + (int) cp->cplayer->GetNumberOfCreaturesOfType(41u);
            int mfgQPit = (int) cp->cplayer->manufactures.numberOfUsedItems;
            int minTrollsPit = (mfgQPit > 0 && bileCntPit == 0) ? 1 : 0;
            if (trollCntPit > minTrollsPit) {
                if (tactics->lastE12TrollLeanLogTick == 0u || tick < tactics->lastE12TrollLeanLogTick
                    || (tick - tactics->lastE12TrollLeanLogTick) >= 600u) {
                    tactics->lastE12TrollLeanLogTick = tick;
                    aiLog("[smart_ai] [e12-troll-lean] player=%d tick=%u action=pit-skip tag=%d lvl=%d trolls=%d/%d mfgQ=%d",
                          (int) cp->cplayer->f0_tagId, tick, (int) c->f0_tagId, lvl,
                          trollCntPit, minTrollsPit, mfgQPit);
                }
                continue;
            }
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
        // v29.0 A16-43/44 + A16-96 (Unified Warlock Lv4 2.5x Research Parity + SSOT isCreatureInOwnLibrary):
        //  - Use SSOT isCreatureInOwnLibrary (never re-drop a Warlock standing on Library tile with roomId==0!).
        //  - Under urgent empty-Library CreateGold/StoneBridge crisis, halve parity CD 120u -> 60u!
        bool cInLibNow = isCreatureInOwnLibrary(cp->world, cp->cplayer->f0_tagId, c);
        int resLeftAfter = activeResNow - (cInLibNow ? 1 : 0);
        if ((isWarlock || isHeroWizard(c)) && pendingRes) {
            bool urgentLibCrisis = (activeResNow == 0
                                    && ((isSpellPendingResearch(cp, kSpellCreateGold) && cp->cplayer->money < 5000)
                                        || (tactics->passport.computed
                                            && tactics->passport.hasLava
                                            && (tactics->passport.isIslandMap || tactics->passport.lavaWaterRatioPct >= 15)
                                            && cp->cplayer->fun_4BAB20(CRoom_typeId__StoneBridge) == 2)));
            uint32_t parityRoleCd = urgentLibCrisis ? 60u : 120u;
            bool libNeedsThisCaster = (fastLibRoom != nullptr && !cInLibNow
                                       && !isCreatureSatisfyingBasicNeed(cp, c)
                                       && activeResNow < unifiedLibQuotaArena
                                       && (lvl >= 4 || activeResNow == 0 || corePendPre));
            if (libNeedsThisCaster && tendancySpeedLeft > minSlotsToKeep && hp >= 50
                && !wasTagOnCooldown(tactics->roleMicroCooldowns, c->f0_tagId, tick, parityRoleCd)) {
                uint16_t lx = 0, ly = 0;
                if (findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, fastLibRoom, lx, ly)
                    && safeMoveCreatureToTile(cp, c, lx, ly, "arena-to-library-parity")) {
                    recordTagCooldown(tactics->roleMicroCooldowns, tactics->roleMicroCooldownNext, c->f0_tagId, tick, true);
                    ++activeResNow;
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] role-micro: library player=%d tick=%u tag=%d lvl=%d -> Library(roomTag=%u) at %u,%u [%s Q=%d]",
                          (int) cp->cplayer->f0_tagId, tick, (int) c->f0_tagId, lvl,
                          (unsigned) fastLibRoom->f0_tagId, (unsigned) lx, (unsigned) ly,
                          urgentLibCrisis ? "parity-urgent" : "parity", unifiedLibQuotaArena);
                    if (activeResNow >= unifiedLibQuotaArena || !hasFreeLibraryBookcaseSlotCached(cp)) {
                        fastLibRoom = nullptr;
                    }
                    continue;
                }
            }
            bool allowWarlockLv4Rush = (pitCount > 0 && lvl <= 3 && resLeftAfter >= unifiedLibQuotaArena);
            // v29.0 A16-133b: Never drop a Lv4+ Warlock/Wizard into CombatPit while pending research + free bookcase
            // still needs Lv4 scholars (< unifiedLibQuotaArena) — kills 12t Pit -> warlocks-lv4-to-lib ping-pong!
            int lv4InLibPre = 0;
            if (lvl >= 4 && (isWarlock || isHeroWizard(c)) && hasFreeLibraryBookcaseSlotCached(cp)) {
                for (dk2::CCreature *wcP : safeOwnedCreatures(cp->cplayer)) {
                    if (wcP && wcP->f3C_health > 0 && wcP->level >= 4
                        && (isWarlockCreature(wcP) || isHeroWizard(wcP))
                        && isCreatureInOwnLibrary(cp->world, cp->cplayer->f0_tagId, wcP)) {
                        ++lv4InLibPre;
                    }
                }
            }
            int lv4InLibAfter = lv4InLibPre - (cInLibNow ? 1 : 0);
            bool needThisLv4InLib = (lvl >= 4 && (isWarlock || isHeroWizard(c))
                                     && hasFreeLibraryBookcaseSlotCached(cp)
                                     && lv4InLibAfter < std::max(1, unifiedLibQuotaArena));
            bool allowExcessVeteranPit = (pitCount > 0 && lvl >= 4 && !cInLibNow && !needThisLv4InLib
                                          && resLeftAfter >= unifiedLibQuotaArena);
            if (needThisLv4InLib
                || (!allowWarlockLv4Rush && !allowExcessVeteranPit
                    && (corePendPre
                        || (hasFreeLibraryBookcaseSlotCached(cp) && resLeftAfter < unifiedLibQuotaArena)))) {
                continue;
            }
        }
        DropRole role = arenaRoleFor(c);
        bool arenaRot = smartArenaRotation();
        // v30.0 Wave E20-3 + E20b-2: Happy healthy rim spectators & GuardPost patrollers (Melee/DarkAngel or Lv4+)
        // pull straight into bowl without waiting on arenaRotateCooldowns; Lv1..3 ranged/magic accelerate rotation to 450u!
        bool e20RimFastPull = (e20RimPullCand && pitCount > 0 && (role == DropRole::Melee || lvl >= 4));
        bool e20RimRangedNovice = (e20RimPullCand && pitCount > 0 && role == DropRole::RangedOrMagic && lvl <= 3);
        bool e20bGuardFastPull = (e20bGuardPullCand && pitCount > 0 && (role == DropRole::Melee || lvl >= 4));
        bool e20bGuardRangedNovice = (e20bGuardPullCand && pitCount > 0 && role == DropRole::RangedOrMagic && lvl <= 3);
        // v30.0 Wave E17-3: Shorten solo-pair-fill retry CD from 240u -> 60u when a CombatPit has free bowl capacity!
        bool hasEmptyOrFreePitCand = false;
        if (pitCount > 0) {
            for (int piE = 0; piE < pitCount; ++piE) {
                int pmE = 0, prE = 0;
                inspectPitRolesE20b(combatPits[piE], pmE, prE);
                if ((pmE + prE) < effectiveCombatPitFighterCap(cp->world, combatPits[piE])) {
                    hasEmptyOrFreePitCand = true;
                    break;
                }
            }
        }
        uint32_t rotCdTicks = ((inTrainingNow || hasEmptyOrFreePitCand) && pitCount > 0) ? 60u : 240u;
        if (!e20RimFastPull && !e20bGuardFastPull && arenaRot
            && wasTagOnCooldown(tactics->arenaRotateCooldowns, 12, c->f0_tagId, tick, rotCdTicks)) {
            continue;
        }

        bool prePaydayFreeze = patch::smart_ai::isPrePaydayTrainingFreeze(cp);
        bool forPit = false;
        // v28.0 Phase E (E4) + v29.0 A6-14: Allow Zero-Wage Skeletons in CombatPit via canSkeletonEnterCombatPit!
        bool allowSkelPit = isSkel && canSkeletonEnterCombatPit(cp, tactics, c);
        if ((isSkel && !allowSkelPit) || (isVamp && lvl < 4)) {
            if (prePaydayFreeze || lvl >= trainCap || trainingCount == 0 || hp <= 50) continue;
            forPit = false;
        } else if (allowSkelPit) {
            forPit = (pitCount > 0);
            if (!forPit && (inTrainingNow || prePaydayFreeze || lvl >= trainCap || trainingCount == 0 || hp <= 50)) continue;
        } else {
            forPit = (lvl >= trainCap);
            bool hasPitHealMana = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3)
                                  && cp->cplayer->maxMana > 0
                                  && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 30;
            // Lv4+ Vampires only enter CombatPit when healthy (>=85%) AND Heal spell + mana are ready!
            if (isVamp && (!hasPitHealMana || hp < 85)) {
                continue;
            }
            // v29.0 A15++: With 10% evac floor, push healthy/moderately-wounded idle fighters straight into
            // CombatPit from 40% HP (with Heal & mana >= 25%) or 48% HP (without Heal) for max XP throughput!
            bool hasPitHeal25 = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3)
                                && cp->cplayer->maxMana > 0
                                && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 25;
            int minPitHp = hasPitHeal25 ? 40 : 48;
            if (!forPit && (arenaFirstEco || arenaRot || inTrainingNow) && pitCount > 0 && hp > minPitHp) {
                if (trainingCount == 0
                    || inTrainingNow
                    || isWarlock
                    || isMistress
                    || isDarkAngel
                    || role == DropRole::RangedOrMagic
                    || arenaRot
                    || (lvl >= 2 && cp->cplayer->money < roomRichGold())) {
                    forPit = true;
                }
            }
            // v29.0 Stage 1 (#9) + A13-0: Fighters currently in TrainingRoom or calm Mistresses in TortureRoom
            // may ONLY be picked up for direct promotion to a free compatible CombatPit!
            bool calmMistressInTorture = false;
            if (isValidRoomTag(c->roomId)) {
                const dk2::CRoom *curRmChk = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                if (curRmChk && isMistress && curRmChk->typeId == CRoom_typeId_TortureRoom
                    && c->cstate.anger.state == 0 && c->prisonOwner == 0) {
                    calmMistressInTorture = true;
                }
            }
            bool requireConcretePit = (inTrainingNow || calmMistressInTorture);
            if (requireConcretePit && (!forPit || pitCount == 0 || hp <= minPitHp)) {
                continue;
            }
            if (forPit) {
                if (pitCount == 0 || hp <= minPitHp) continue;
            } else {
                // v30.0 Wave E20-2/E20-3/E20b: Happy overdrive, rim, guard & DA pulls target CombatPit strictly!
                if (e20Overdrive || e20RimPullCand || e20bGuardPullCand || e20bDarkAngelPull) continue;
                if (prePaydayFreeze) continue;
                // Vanilla mode: NEVER drop living fighters into slow gold-burning TrainingRoom when CombatPit exists!
                if (pitCount > 0 && arenaFirstEco) continue;
                if (trainingCount == 0 || hp <= 50) continue;
            }
        }

        int score = (forPit ? 1000 : 0) + (fastArenaReturn ? 400 : 0) + lvl * 50 + hp;
        // v29.0 A13-0: #1 priority — immediately promote living fighters out of starter TrainingRoom into CombatPit!
        if (inTrainingNow && forPit) {
            score += 520;
        }
        // v29.0 A4-1 (#66): Prioritize Level Breakpoints where next level gives >= 1.5x creaturePowerTier jump!
        if (forPit && lvl < 9) {
            int pNow = (int) creaturePowerTier(c->typeId, lvl);
            int pNext = (int) creaturePowerTier(c->typeId, lvl + 1);
            if (pNext * 10 >= pNow * 15) {
                score += 160;
            }
        }
        // v28.0 Phase F3 + v29.0 A15++ + A16-7 + A16-42 + Wave E20-3: Rim spectators (+650 fast-pull / +450),
        // Portal Express newcomers (+420, strictly guaranteed free Lair bed!), GuardPost loafers (+360), idle (+220)!
        bool isFreshPortalCand = (!isSkel && c->typeId != 7u && c->typeId != 12u && lvl <= 2
                                  && hasFunctionalLairNow && freeLairBedsNow >= 1
                                  && (c->lairId == 0u || c->cstate.utilityNewState == 80
                                      || (isValidRoomTag(c->roomId)
                                          && ((const dk2::CRoom *) dk2::sceneObjects[c->roomId])->typeId == CRoom_typeId_Entrance)));
        if (forPit && (e20RimFastPull || e20bGuardFastPull)) {
            score += 650;
        } else if (forPit && isPitRimSpectator) {
            score += 450;
        } else if (forPit && isFreshPortalCand) {
            score += 420;
        } else if (forPit && (isGuardPostLoafer || isGuardPostPatroller)) {
            score += 360;
        } else if (forPit && (c->roomId == 0u || isIdleCombatCreature(cp, c))) {
            score += 220;
        }
        if (forPit && isValidRoomTag(c->roomId)) {
            const dk2::CRoom *spRm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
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
            score += (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::DarkTemplar) ? 350 : 220;
            if (e20bDarkAngelPull) score += 160;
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

        // v30.0 Wave E7-6: Calibrated core-tier CombatPit priority (named CCreature_typeId_* only, no double-count
        // over existing Warlock/DarkAngel/HeroBoss bonuses; lifts BlackKnight from 0 bonus & penalizes fodder at >=4!)
        bool isCoreBlackKnight = (c->typeId == CCreature_typeId_BlackKnight
                                  || c->typeId == CCreature_typeId_EliteKaleb);
        bool isCoreMidTier = isMistress || isBile || (isVamp && lvl >= 4)
                             || c->typeId == CCreature_typeId_Salamander
                             || c->typeId == CCreature_typeId_EliteFurnace
                             || c->typeId == CCreature_typeId_DarkElf
                             || c->typeId == CCreature_typeId_EliteZenobia;
        bool isCoreApexTier = isDarkAngel || isHeroBossCreature(c) || isHeroEliteTank(c);
        bool isCoreTier = isCoreBlackKnight || isCoreMidTier || isCoreApexTier;
        bool isFillerTier = (c->typeId == CCreature_typeId_Troll
                             || c->typeId == CCreature_typeId_Goblin
                             || c->typeId == CCreature_typeId_Firefly);
        bool corePrioApplied = false;
        if (forPit) {
            if (isCoreBlackKnight) {
                score += 160;
                corePrioApplied = true;
            } else if (isCoreMidTier) {
                score += 100;
                corePrioApplied = true;
            } else if (isCoreApexTier) {
                score += 80;
                corePrioApplied = true;
            } else if (isFillerTier && nonFillerCombatTotal >= 4) {
                score -= 120;
            }
        }

        TraineeCandidate cand;
        cand.creature = c;
        cand.level = lvl;
        cand.hpPercent = hp;
        cand.role = role;
        cand.preferPit = forPit;
        cand.inTrainingNow = inTrainingNow;
        cand.isCoreTier = isCoreTier;
        cand.corePrioApplied = corePrioApplied;
        cand.e20Overdrive = (forPit && e20Overdrive);
        cand.e20RimPull = (forPit && (e20RimFastPull || e20RimRangedNovice));
        cand.e20bGuardPull = (forPit && (e20bGuardFastPull || e20bGuardRangedNovice));
        cand.e20bDarkAngelPit = (forPit && isDarkAngel && lvl < 8);
        cand.e20cHybridPit = (forPit && isHybridArenaMelee(c));
        cand.isRimRangedNovice = (forPit && (e20RimRangedNovice || e20bGuardRangedNovice));
        cand.score = score;
        candidates.push_back(cand);
    }

        // v18.5: Run Lv4 Imp Teleport Training cleanly even when there are no idle fighter trainees
        // (previously unreachable behind `if (candidates.empty()) return;` and exhausted `tendancySpeedLeft`).
        auto tryTrainTeleportImp = [&]() {
            // v29.0 A14-0c: In pure vanilla DK2, Imp Training Room leveling takes 12+ min & ~3,600g;
            // skip whenever CombatPit is available on the map!
            if (isCombatPitAvailableOnMap(cp)) return;
            if (tendancySpeedLeft <= minSlotsToKeep || trainingCount <= 0 || tactics->situation.heartInDanger
                || tactics->paydayTight || patch::smart_ai::isPrePaydayTrainingFreeze(cp)) {
                return;
            }
            if (tactics->lastImpTrainTick != 0u && tick >= tactics->lastImpTrainTick
                && (tick - tactics->lastImpTrainTick) < 240u) {
                return;
            }
            if (cp->cplayer->money < 6200) {
                return;
            }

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
                if (ic->carryingId != 0 || ic->draggingId != 0 || ic->isInBattleFlag != 0) return true;
                if ((ic->stateFlags & 0x00200001u) != 0) return true;
                if (isUnconsciousBody(ic) || ic->cstate.currentStateId == 0x4C) return true;
                if (wasRecentlyImpMoved(*tactics, ic->f0_tagId, tick, 90)) return true;
                if (creatureHealthPercent(ic) < 75) return true;
                int sc = (int) ic->level * 100 + (ic->cstate.sub_478A20() == 5 ? 80 : 0);
                if (sc > bestImpScore) {
                    bestImpScore = sc;
                    bestImp = ic;
                }
                return true;
            });
            if (bestImp && totalImps >= 5 && lv4Imps < 3 && trainingImps < 1) {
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
                    rememberImpMove(*tactics, bestImp->f0_tagId, tick, true, 120);
                    tactics->lastImpTrainTick = tick;
                    ++tactics->impLv4TrainDispatches;
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] imp-lv4-train: player=%d tick=%u tag=%d lvl=%d -> TrainingRoom(%u,%u) (lv4Imps=%d/3 total=%d)",
                          (int) cp->cplayer->f0_tagId, tick, (int) bestImp->f0_tagId, (int) bestImp->level,
                          (unsigned) dx, (unsigned) dy, lv4Imps, totalImps);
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
            for (int pi = 0; pi < pitCount && tendancySpeedLeft > minSlotsToKeep; ++pi) {
                dk2::CRoom *pit = combatPits[pi];
                int mCnt = 0, rCnt = 0, pMin = 99, pMax = 0;
                inspectPitRolesE20b(pit, mCnt, rCnt, &pMin, &pMax);
                if (mCnt + rCnt == 1) {
                    if (pi < 4) {
                        if (tactics->pitSoloRoomTag[pi] != pit->f0_tagId
                            || tactics->pitSoloSinceTick[pi] == 0u || tick < tactics->pitSoloSinceTick[pi]) {
                            tactics->pitSoloRoomTag[pi] = pit->f0_tagId;
                            tactics->pitSoloSinceTick[pi] = tick;
                        }
                        if ((tick - tactics->pitSoloSinceTick[pi]) < 150u) continue;
                    }
                    if (!soloEvacOffCd) continue;
                    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                        if (!isLivingCombatCreature(c) || !c->_belongsTo(cp->cplayer->f0_tagId)) continue;
                        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                        if ((c->stateFlags & 0x00200001u) != 0) continue;
                        if (c->cstate.currentStateId == 0x4C || isUnconsciousBody(c)) continue;
                        // v30.0 Wave E7-2: Target ONLY active/fresh Pit fighters (never evict rim spectators!)
                        if (!isActiveOrFreshPitOccupant(cp, c, pit)) continue;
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
                            aiLog("[smart_ai] arena-rotation: player=%d tick=%u rotated solo tag=%d(lvl=%d) out of CombatPit(slabs=%u) reason=solo-no-cands -> %s(%u,%u) [e7-occ]",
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
    bool drainingMeleeForWarlocks = false;
    if (arenaRot && pitCount > 0) {
        int waitingNovices = 0;
        int waitingRangedNovices = 0;
        int waitingRangedAll = 0;
        int waitingMeleeNovices = 0;
        int waitingHighLvl = 0;
        for (const TraineeCandidate &c : candidates) {
            if (!c.preferPit) continue;
            if (c.role == DropRole::RangedOrMagic) ++waitingRangedAll;
            if (c.level <= 3) {
                ++waitingNovices;
                if (c.role == DropRole::RangedOrMagic) ++waitingRangedNovices;
                else ++waitingMeleeNovices;
            }
            if (c.level >= 5) ++waitingHighLvl;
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
                inspectPitRolesE20b(pit, meleeCnt, rangedCnt, &pitMinLvl, &pitMaxLvl);
                int totalInPit = meleeCnt + rangedCnt;
                // v28.0 Phase F11 (#58) + v29.0 Stage 1 (#36): Bind pitSoloSinceTick to room->f0_tagId!
                bool soloGraceElapsed = true;
                if (totalInPit == 1) {
                    if (pi < 4) {
                        if (tactics->pitSoloRoomTag[pi] != pit->f0_tagId
                            || tactics->pitSoloSinceTick[pi] == 0u || tick < tactics->pitSoloSinceTick[pi]) {
                            tactics->pitSoloRoomTag[pi] = pit->f0_tagId;
                            tactics->pitSoloSinceTick[pi] = tick;
                        }
                        soloGraceElapsed = ((tick - tactics->pitSoloSinceTick[pi]) >= 180u);
                    }
                } else if (pi < 4) {
                    tactics->pitSoloSinceTick[pi] = 0u;
                    tactics->pitSoloRoomTag[pi] = 0u;
                }
                // v30.0 Wave E4a-3 (S6-03): Exact partner check using actual soloOccupant (via isActiveOrFreshPitOccupant)
                // + areCombatPitBuddiesCompatible SSOT over real candidates — eliminates 2,148t PIT-SOLO-LOCKOUT!
                bool hasPartnerWaiting = false;
                if (totalInPit == 1) {
                    dk2::CCreature *soloOccupant = nullptr;
                    for (dk2::CCreature *pc : safeOwnedCreatures(cp->cplayer)) {
                        if (!isActiveOrFreshPitOccupant(cp, pc, pit)) continue;
                        soloOccupant = pc;
                        break;
                    }
                    if (soloOccupant) {
                        DropRole soloRole = arenaRoleFor(soloOccupant);
                        for (const TraineeCandidate &cand : candidates) {
                            if (!cand.preferPit || !cand.creature || cand.creature == soloOccupant) continue;
                            if (separateRoles && cand.role != soloRole) continue;
                            if (areCombatPitBuddiesCompatible(cand.creature, soloOccupant, true)) {
                                hasPartnerWaiting = true;
                                break;
                            }
                        }
                    }
                }
                // v29.0 A16-131: When no partner is waiting and >=2 trainees wait outside, fast-evict solo blocker
                // after 90t (>50t drop-stun) instead of 180t!
                bool fastSoloEvacReady = (pi < 4 && tactics->pitSoloSinceTick[pi] > 0u && tick >= tactics->pitSoloSinceTick[pi]
                                          && (tick - tactics->pitSoloSinceTick[pi]) >= 90u
                                          && (waitingMeleeNovices >= 2 || waitingRangedNovices >= 2));
                bool soloAloneInPit = (totalInPit == 1 && !hasPartnerWaiting && (soloGraceElapsed || fastSoloEvacReady));
                bool soloRoleBlocker = (pitCount == 1 && pit->size < 16 && separateRoles && totalInPit == 1
                                        && soloGraceElapsed && meleeCnt == 1 && rangedCnt == 0
                                        && waitingRangedAll >= 2 && waitingMeleeNovices == 0);
                // v29.0 A15+-10 + A16-132 + v30.0 Wave E20-1/E20-3:
                // Full 2-phase Melee <-> Ranged/Magic rotation for ALL ranged/casters (Warlock, DarkElf, Mistress,
                // Wizard, Elf) on single-Pit maps even when !separateRoles!
                // 450u fast phase when Warlocks need Lv4 research OR >=2 Lv1..3 ranged/magic rim spectators wait; 600u normal!
                bool hasCompatibleRangedPair = false;
                bool hasCompatibleWarlockPair = false;
                int rimWaitingRangedNovices = 0;
                if (waitingRangedNovices >= 2 || waitingRangedAll >= 2) {
                    dk2::CCreature *waitR[16] = {};
                    int nWaitR = 0;
                    for (const TraineeCandidate &rc : candidates) {
                        if (!rc.preferPit || rc.role != DropRole::RangedOrMagic || rc.level >= 4) continue;
                        // v30.0 Wave E7-2: Never count a caster locked in Library at/below unifiedLibQuotaArena!
                        if (pendingRes && activeResNow <= unifiedLibQuotaArena
                            && isCreatureInOwnLibrary(cp->world, cp->cplayer->f0_tagId, rc.creature)) {
                            continue;
                        }
                        if (rc.isRimRangedNovice) ++rimWaitingRangedNovices;
                        if (nWaitR < 16) waitR[nWaitR++] = rc.creature;
                    }
                    // Also include Lv4..7 ranged/magic candidates if <2 novices wait (so Lv4 DarkElf/Mistress pairs rotate cleanly!)
                    if (nWaitR < 2) {
                        for (const TraineeCandidate &rc : candidates) {
                            if (!rc.preferPit || rc.role != DropRole::RangedOrMagic || rc.level < 4) continue;
                            if (pendingRes && activeResNow <= unifiedLibQuotaArena
                                && isCreatureInOwnLibrary(cp->world, cp->cplayer->f0_tagId, rc.creature)) {
                                continue;
                            }
                            if (nWaitR < 16) waitR[nWaitR++] = rc.creature;
                        }
                    }
                    for (int a = 0; a < nWaitR; ++a) {
                        for (int b = a + 1; b < nWaitR; ++b) {
                            if (areCombatPitBuddiesCompatible(waitR[a], waitR[b], true)) {
                                hasCompatibleRangedPair = true;
                                if ((isWarlockCreature(waitR[a]) || isHeroWizard(waitR[a]))
                                    && (isWarlockCreature(waitR[b]) || isHeroWizard(waitR[b]))) {
                                    hasCompatibleWarlockPair = true;
                                }
                            }
                        }
                    }
                }
                int lv4WarlocksOwned = 0;
                int lv4WarlocksInLib = 0;
                for (dk2::CCreature *wcAll : safeOwnedCreatures(cp->cplayer)) {
                    if (!wcAll || wcAll->f3C_health <= 0 || wcAll->level < 4) continue;
                    if (!isWarlockCreature(wcAll) && !isHeroWizard(wcAll)) continue;
                    ++lv4WarlocksOwned;
                    if (isCreatureInOwnLibrary(cp->world, cp->cplayer->f0_tagId, wcAll)) ++lv4WarlocksInLib;
                }
                bool warlockResearchUrgent = (hasCompatibleWarlockPair && playerHasPendingResearch(cp)
                                              && lv4WarlocksOwned < 2);
                uint32_t meleeToRangedCd = (warlockResearchUrgent || rimWaitingRangedNovices >= 2) ? 450u : 600u;
                bool batchSwapElapsed = (tactics->lastBatchSwapTick == 0u && tick >= 1200u)
                                        || (tactics->lastBatchSwapTick != 0u && tick >= tactics->lastBatchSwapTick
                                            && (tick - tactics->lastBatchSwapTick) >= 600u);
                bool fastBatchSwapElapsed = (tactics->lastBatchSwapTick == 0u && tick >= 1200u)
                                            || (tactics->lastBatchSwapTick != 0u && tick >= tactics->lastBatchSwapTick
                                                && (tick - tactics->lastBatchSwapTick) >= meleeToRangedCd);
                // v29.0 A16-109 + v30.0 Wave E20-1: Allow 1-Pit Ranged/Magic rotation in BOTH separateRoles AND
                // Mixed-Arena (!separateRoles) for ALL ranged/casters (Warlocks, DarkElves, Mistresses, Wizards, Elves)!
                bool mixedWarlockSwap = (pitCount == 1 && !separateRoles && meleeCnt > 0 && rangedCnt == 0
                                         && warlockResearchUrgent && fastBatchSwapElapsed);
                bool mixedRangedSwap = (pitCount == 1 && !separateRoles && meleeCnt > 0 && rangedCnt == 0
                                        && hasCompatibleRangedPair && fastBatchSwapElapsed);
                bool swapMeleeForWarlocks = ((pitCount == 1 && separateRoles && meleeCnt > 0 && rangedCnt == 0
                                              && hasCompatibleRangedPair && fastBatchSwapElapsed)
                                             || mixedWarlockSwap || mixedRangedSwap);
                if (swapMeleeForWarlocks) drainingMeleeForWarlocks = true;
                bool hasFreeLibForGrad = false;
                bool pitHasWarlockLv4 = false;
                // v29.0 A16-109: Graduate Lv4+ Warlocks straight to free Library in BOTH separateRoles AND
                // Mixed-Arena (!separateRoles), regardless of pitCount, right at the Lv4 (2.50x) ROI peak!
                if (rangedCnt > 0 && playerHasPendingResearch(cp)
                    && lv4WarlocksInLib < std::max(1, unifiedLibQuotaArena)) {
                    forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *lr) {
                        if (!hasFreeLibForGrad && lr && !lr->destroyed && !lr->beingDeleted
                            && lr->typeId == CRoom_typeId_Library && lr->functional != 0
                            && roomHasFreeSpot(lr) && roomHasFreeBookcaseSlot(cp->world, lr)) {
                            hasFreeLibForGrad = true;
                        }
                    });
                    if (hasFreeLibForGrad) {
                        for (dk2::CCreature *wc : safeOwnedCreatures(cp->cplayer)) {
                            if (wc && wc->f3C_health > 0 && wc->level >= 4
                                && (isWarlockCreature(wc) || isHeroWizard(wc))
                                && ((wc->stateFlags & 0x00008000u /*StateFlags1_CombatPitFighter*/) != 0u
                                    || wc->isInBattleFlag != 0)
                                && !wasTagOnCooldown(tactics->arenaRotateCooldowns, 12, wc->f0_tagId, tick, 240u)
                                && creatureIsInRoom(cp, wc, pit)) {
                                pitHasWarlockLv4 = true;
                                break;
                            }
                        }
                    }
                }
                // v29.0 A15++b-3 + A16-109 + v30.0 Wave E20-1: Mirror return Ranged -> Melee works in BOTH
                // separateRoles AND Mixed-Arena (!separateRoles) once Pit casters reach Lv4+ or 600u phase expires!
                bool graduateWarlocksToLib = (hasFreeLibForGrad && pitHasWarlockLv4);
                bool swapRangedForMelee = (pitCount == 1 && rangedCnt > 0 && meleeCnt == 0
                                           && waitingMeleeNovices >= 2 && batchSwapElapsed
                                           && (pitMinLvl >= 4 || !hasCompatibleRangedPair));
                // v29.0 A16-54: In single-Pit mixed mode (!separateRoles), when veterans >= Lv6 have occupied
                // the sole CombatPit for >= 600t while >= 3 compatible Lv1-3 novices wait outside (no-compatible-pair!),
                // rotate the veterans out to productive rooms so novices rush Lv1->Lv4 instead of idling!
                bool hasBlockedNoviceTriplet = false;
                if (pitCount == 1 && !separateRoles && totalInPit >= 2 && pitMinLvl >= 6 && batchSwapElapsed) {
                    dk2::CCreature *waitNov[16] = {};
                    int nWaitNov = 0;
                    for (const TraineeCandidate &nc : candidates) {
                        if (!nc.preferPit || nc.level > 3) continue;
                        if (nWaitNov < 16) waitNov[nWaitNov++] = nc.creature;
                    }
                    if (nWaitNov >= 3) {
                        int compatNovPairs = 0;
                        for (int a = 0; a < nWaitNov; ++a) {
                            for (int b = a + 1; b < nWaitNov; ++b) {
                                if (areCombatPitBuddiesCompatible(waitNov[a], waitNov[b], true)) {
                                    ++compatNovPairs;
                                }
                            }
                        }
                        if (compatNovPairs >= 2) hasBlockedNoviceTriplet = true;
                    }
                }
                // v29.0 Stage 1 (#7): Evict Lv 8+ (or >= arenaMaxLevel) veterans out of CombatPit so they stop
                // hogging sparring slots and return to Library/Workshop/Lair!
                int pitCapLvl = std::min(8, arenaMaxLevel());
                bool hasGraduatedVeteran = (pitCapLvl > 0 && pitMaxLvl >= pitCapLvl);
                if (soloAloneInPit || soloRoleBlocker || swapMeleeForWarlocks || graduateWarlocksToLib
                    || swapRangedForMelee || hasBlockedNoviceTriplet || hasGraduatedVeteran) {
                    // v30.0 Wave E7-3 + E20-1: Under softReserveOneSlot (speed==2 peace), allow 2-slot batch eviction
                    // strictly for swapMeleeForWarlocks / swapRangedForMelee / hasBlockedNoviceTriplet!
                    int availRotSlots = (softReserveOneSlot && !swapMeleeForWarlocks && !swapRangedForMelee && !hasBlockedNoviceTriplet)
                                        ? std::max(0, (int) tendancySpeedLeft - 1)
                                        : (int) tendancySpeedLeft;
                    int maxEvacBatch = (swapMeleeForWarlocks || graduateWarlocksToLib || swapRangedForMelee
                                        || hasBlockedNoviceTriplet || hasGraduatedVeteran)
                                       ? std::min<int>(totalInPit, availRotSlots)
                                       : (availRotSlots > 0 ? 1 : 0);
                    bool onlyGraduatedVet = (hasGraduatedVeteran && !soloAloneInPit && !soloRoleBlocker
                                             && !swapMeleeForWarlocks && !graduateWarlocksToLib
                                             && !swapRangedForMelee && !hasBlockedNoviceTriplet);
                    bool onlyGradWarlocks = (graduateWarlocksToLib && !soloAloneInPit && !soloRoleBlocker
                                             && !swapMeleeForWarlocks && !swapRangedForMelee && !hasBlockedNoviceTriplet);
                    bool onlyGradRanged = (swapRangedForMelee && !soloAloneInPit && !soloRoleBlocker
                                           && !swapMeleeForWarlocks && !hasBlockedNoviceTriplet);
                    bool onlyNoviceSwap = (hasBlockedNoviceTriplet && !soloAloneInPit && !soloRoleBlocker
                                           && !swapMeleeForWarlocks && !graduateWarlocksToLib && !swapRangedForMelee);
                    int rotatedNow = 0;
                    uint16_t evictedTags[8] = {};
                    int evictedTagCnt = 0;
                    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                        if (rotatedNow >= maxEvacBatch || tendancySpeedLeft <= 0) break;
                        if (!isLivingCombatCreature(c) || !c->_belongsTo(cp->cplayer->f0_tagId)) continue;
                        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                        if ((c->stateFlags & 0x00200001u) != 0) continue;
                        if (c->cstate.currentStateId == 0x4C || isUnconsciousBody(c)) continue;
                        // v30.0 Wave E7-2: Evict ONLY active/fresh Pit fighters (never rim spectators!)
                        if (!isActiveOrFreshPitOccupant(cp, c, pit)) continue;
                        if (onlyGraduatedVet && (int) c->level < pitCapLvl) continue;
                        if (onlyGradWarlocks
                            && !((isWarlockCreature(c) || isHeroWizard(c)) && (int) c->level >= 4
                                 && ((c->stateFlags & 0x00008000u /*StateFlags1_CombatPitFighter*/) != 0u
                                     || c->isInBattleFlag != 0)
                                 && !wasTagOnCooldown(tactics->arenaRotateCooldowns, 12, c->f0_tagId, tick, 240u))
                            && !(hasGraduatedVeteran && (int) c->level >= pitCapLvl)) {
                            continue;
                        }
                        // v29.0 A15-12 (P1 #9): When rotating ranged out for melee, NEVER evict spectating melee novices!
                        if (onlyGradRanged && arenaRoleFor(c) != DropRole::RangedOrMagic
                            && !(hasGraduatedVeteran && (int) c->level >= pitCapLvl)) {
                            continue;
                        }
                        // v29.0 A16-118b: Exact mirror symmetry — under batch-for-warlocks, NEVER evict a
                        // spectating/entering Warlock/caster from the Pit we are clearing FOR Warlocks!
                        if (swapMeleeForWarlocks && !soloAloneInPit && !soloRoleBlocker
                            && arenaRoleFor(c) == DropRole::RangedOrMagic
                            && !(hasGraduatedVeteran && (int) c->level >= pitCapLvl)) {
                            continue;
                        }
                        if (onlyNoviceSwap && (int) c->level < 6) {
                            continue;
                        }
                        uint16_t destX = 0;
                        uint16_t destY = 0;
                        const char *destName = nullptr;
                        if ((isWarlockCreature(c) || isHeroWizard(c)) && playerHasPendingResearch(cp)) {
                            // Scan ALL Libraries with a free spot (not just the first one!)
                            uint16_t lbTag = cp->cplayer->roomList;
                            for (int lg = 0; lg < 128 && isValidRoomTag(lbTag); ++lg) {
                                dk2::CRoom *lib = (dk2::CRoom *) dk2::sceneObjects[lbTag];
                                if (!lib) break;
                                uint16_t nextLb = lib->playerRoomListNodeY;
                                if (!lib->destroyed && !lib->beingDeleted && lib->playerId == cp->cplayer->f0_tagId
                                    && lib->typeId == CRoom_typeId_Library && lib->functional != 0
                                    && roomHasFreeSpot(lib) && roomHasFreeBookcaseSlot(cp->world, lib)
                                    && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, lib, destX, destY)) {
                                    destName = "Library";
                                    break;
                                }
                                if (nextLb == lbTag) break;
                                lbTag = nextLb;
                            }
                        }
                        // v29.0 A16-109 + A16-140 HARD-ZERO ARMOR: NEVER drop a Lv4-7 Warlock into Lair/Temple
                        // under "warlocks-lv4-to-lib" if all Library shelves filled up (even when hasGraduatedVeteran is also true!).
                        if (graduateWarlocksToLib && !swapMeleeForWarlocks && !swapRangedForMelee && !soloAloneInPit
                            && !soloRoleBlocker && !hasBlockedNoviceTriplet
                            && !destName && !(hasGraduatedVeteran && (int) c->level >= pitCapLvl)) {
                            continue;
                        }
                        if (!destName && (isBileDemonCreature(c) || c->typeId == 10u || c->typeId == 35u)
                            && cp->cplayer->manufactures.numberOfUsedItems > 0) {
                            dk2::CRoom *wk = nullptr;
                            if (cp->cplayer->findRoomOfType(CRoom_typeId_Workshop, &wk) != 0 && wk
                                && !wk->destroyed && roomHasFreeSpot(wk)
                                && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, wk, destX, destY)) {
                                destName = "Workshop";
                            }
                        }
                        if (!destName && creaturePrayerMana(c) > 0) {
                            dk2::CRoom *tm = nullptr;
                            if (cp->cplayer->findRoomOfType(CRoom_typeId_Temple, &tm) != 0 && tm
                                && !tm->destroyed && tm->functional != 0 && roomHasFreeSpot(tm)
                                && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, c, tm, destX, destY)) {
                                destName = "Temple";
                            }
                        }
                        if (!destName) {
                            // v28.0 Phase F7: Prefer a Lair with free bed capacity before falling back to a full Lair!
                            dk2::CRoom *freeLair = nullptr;
                            dk2::CRoom *anyLair = nullptr;
                            uint16_t lrTag = cp->cplayer->roomList;
                            for (int lg = 0; lg < 128 && isValidRoomTag(lrTag); ++lg) {
                                dk2::CRoom *lr = (dk2::CRoom *) dk2::sceneObjects[lrTag];
                                if (!lr) break;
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
                            if (evictedTagCnt < 8) evictedTags[evictedTagCnt++] = c->f0_tagId;
                            ++tactics->arenaNoviceRotations;
                            recordTagCooldown(tactics->arenaRotateCooldowns, 12,
                                              tactics->arenaRotateCooldownNext,
                                              c->f0_tagId, tick, true);
                            --tendancySpeedLeft;
                            const char *rotReason = swapMeleeForWarlocks
                                                    ? "batch-for-warlocks"
                                                    : ((hasGraduatedVeteran && (int) c->level >= pitCapLvl && std::strcmp(destName, "Library") != 0)
                                                       ? "graduated-lv8"
                                                       : ((graduateWarlocksToLib && std::strcmp(destName, "Library") == 0)
                                                          ? "warlocks-lv4-to-lib"
                                                          : (swapRangedForMelee ? "batch-for-melee"
                                                             : (hasBlockedNoviceTriplet ? "novice-batch-swap"
                                                                : (hasGraduatedVeteran && (int) c->level >= pitCapLvl ? "graduated-lv8" : "solo-evac")))));
                            bool e20PitRotTag = (swapMeleeForWarlocks || swapRangedForMelee);
                            aiLog("[smart_ai] arena-rotation: player=%d tick=%u rotated tag=%d(lvl=%d) "
                                  "out of CombatPit(roomTag=%u,slabs=%u) reason=%s -> %s(%u,%u)%s%s",
                                  cp->cplayer->f0_tagId, tick, c->f0_tagId, (int) c->level,
                                  (unsigned) pit->f0_tagId, (unsigned) pit->size,
                                  rotReason,
                                  destName, (unsigned) destX, (unsigned) destY,
                                  (std::strcmp(rotReason, "solo-evac") == 0) ? " [e7-occ]" : "",
                                  e20PitRotTag ? " [e20-pit-rotate]" : "");
                        }
                    }
                    if (rotatedNow > 0) {
                        if (pi < 4) tactics->pitSoloSinceTick[pi] = 0u;
                        // v30.0 Wave E7-2: STRICTLY AFTER resetting pitSoloSinceTick[pi], if warlocks-lv4-to-lib
                        // left exactly 1 fragile novice caster alone in the Pit (excluding dt=0t evictedTags!) with
                        // no compatible waiting partner, fast-arm pitSoloSinceTick[pi] = tick - 150u so it exits in 30-60t!
                        if (graduateWarlocksToLib && !swapMeleeForWarlocks && pi < 4) {
                            int remMeleeCnt = 0;
                            int remRangedCnt = 0;
                            dk2::CCreature *remSoloCaster = nullptr;
                            for (dk2::CCreature *rc : safeOwnedCreatures(cp->cplayer)) {
                                if (!isActiveOrFreshPitOccupant(cp, rc, pit)) continue;
                                bool justEv = false;
                                for (int ei = 0; ei < evictedTagCnt; ++ei) {
                                    if (evictedTags[ei] == rc->f0_tagId) { justEv = true; break; }
                                }
                                if (justEv) continue;
                                if (arenaRoleFor(rc) == DropRole::RangedOrMagic) {
                                    ++remRangedCnt;
                                    remSoloCaster = rc;
                                } else {
                                    ++remMeleeCnt;
                                }
                            }
                            if (remMeleeCnt == 0 && remRangedCnt == 1 && remSoloCaster
                                && isFragileNoviceCaster(remSoloCaster->typeId, (int) remSoloCaster->level)) {
                                bool hasCasterPeer = false;
                                for (const TraineeCandidate &candPeer : candidates) {
                                    if (!candPeer.preferPit || !candPeer.creature
                                        || candPeer.creature == remSoloCaster) {
                                        continue;
                                    }
                                    bool peerEv = false;
                                    for (int ei = 0; ei < evictedTagCnt; ++ei) {
                                        if (evictedTags[ei] == candPeer.creature->f0_tagId) { peerEv = true; break; }
                                    }
                                    if (peerEv) continue;
                                    if (areCombatPitBuddiesCompatible(candPeer.creature, remSoloCaster, true)) {
                                        hasCasterPeer = true;
                                        break;
                                    }
                                }
                                if (!hasCasterPeer) {
                                    tactics->pitSoloRoomTag[pi] = pit->f0_tagId;
                                    tactics->pitSoloSinceTick[pi] = (tick > 150u) ? (tick - 150u) : 1u;
                                    aiLog("[smart_ai] arena-rotation: player=%d tick=%u warlock-solo-fast-arm "
                                          "pitTag=%u soloTag=%d(lvl=%d)",
                                          (int) cp->cplayer->f0_tagId, tick, (unsigned) pit->f0_tagId,
                                          (int) remSoloCaster->f0_tagId, (int) remSoloCaster->level);
                                }
                            }
                        }
                        // v29.0 A16-136: For batch-for-warlocks, verify remainingMeleeInPit == 0 (incl. 0x4C
                        // via isActiveOrFreshPitOccupant, excluding dt=0t evictedTags!) before setting 900t CD,
                        // and hold a 72t warlockBatchLockUntilTick so Melee cannot jump back in before Warlocks!
                        int remainingMeleeInPit = 0;
                        if (swapMeleeForWarlocks) {
                            tactics->warlockBatchLockUntilTick = tick + 72u;
                            for (dk2::CCreature *rc : safeOwnedCreatures(cp->cplayer)) {
                                if (!isActiveOrFreshPitOccupant(cp, rc, pit)) continue;
                                if (arenaRoleFor(rc) != DropRole::Melee) continue;
                                bool justEv = false;
                                for (int ei = 0; ei < evictedTagCnt; ++ei) {
                                    if (evictedTags[ei] == rc->f0_tagId) { justEv = true; break; }
                                }
                                if (!justEv) ++remainingMeleeInPit;
                            }
                        }
                        // Only advance lastArenaRotateTick / lastBatchSwapTick once the whole batch is truly clear!
                        if (rotatedNow >= totalInPit && (!swapMeleeForWarlocks || remainingMeleeInPit == 0)) {
                            tactics->lastArenaRotateTick = tick;
                            if (swapMeleeForWarlocks || swapRangedForMelee || hasBlockedNoviceTriplet) {
                                tactics->lastBatchSwapTick = tick;
                            }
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
        int wantMeleePctAr = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::JuggernautTide) ? 55
                             : ((tactics && tactics->archetype == PlayerTactics::KeeperArchetype::PyroDespot) ? 35
                                : ((tactics && tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord) ? 30 : 25));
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
                && (cand.creature->typeId == CCreature_typeId_Salamander
                    || cand.creature->typeId == CCreature_typeId_EliteFurnace
                    || cand.creature->typeId == CCreature_typeId_BlackKnight)) {
                cand.score += 110;
            }
            if (!cand.preferPit) continue;
            // v30.0 Wave E7-6: Lv3->5/6 breakpoint boost (+120) for core-tier CombatPit fighters!
            if (cand.isCoreTier && cand.level >= 3 && cand.level <= 5) {
                cand.score += 120;
                cand.corePrioApplied = true;
            }
            bool matchesExistingPit = false;
            bool hasEmptyPit = false;
            for (int pi = 0; pi < pitCount; ++pi) {
                dk2::CRoom *pit = combatPits[pi];
                int meleeCnt = 0, rangedCnt = 0, pitMinLvl = 99, pitMaxLvl = 0;
                inspectPitRolesE20b(pit, meleeCnt, rangedCnt, &pitMinLvl, &pitMaxLvl);
                if ((meleeCnt + rangedCnt) >= effectiveCombatPitFighterCap(cp->world, pit)) continue;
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
                    // v30.0 Wave E7-6 + Wave E8-2: Lift the -350 penalty for Lv5 veterans ONLY in Quiet peace
                    // (adaptedPressureLevel < 1) when a compatible Lv3..6 peer waits; in war keep Lv5+ battle-ready!
                    bool hasLv5CompatPeer = false;
                    if (cand.level == 5 && cand.creature && tactics->adaptedPressureLevel < 1) {
                        for (const TraineeCandidate &peer5 : candidates) {
                            if (!peer5.preferPit || !peer5.creature || peer5.creature == cand.creature) continue;
                            if (peer5.level < 3 || peer5.level > 6) continue;
                            if (separateRoles && peer5.role != cand.role) continue;
                            if (areCombatPitBuddiesCompatible(cand.creature, peer5.creature, true)) {
                                hasLv5CompatPeer = true;
                                break;
                            }
                        }
                    }
                    if (!hasLv5CompatPeer) {
                        // Solo veteran with no sparring peer yields the empty pit to novices.
                        cand.score -= 350;
                    }
                }
            }
        }
    }

    std::sort(candidates.begin(), candidates.end(),
              [](const TraineeCandidate &a, const TraineeCandidate &b) {
                  return a.score > b.score;
              });

    int movesLimit = distantSkirmish
                     ? std::min<int>(2, (int) tendancySpeedLeft)
                     : (pitCount > 0
                        ? std::min<int>(8, (int) tendancySpeedLeft)
                        : (smartDoctrinePlanner()
                           ? ((cp->cplayer->money >= 25000)
                              ? std::min<int>(4, (int) tendancySpeedLeft)
                              : std::min<int>(2, (int) tendancySpeedLeft))
                           : std::min<int>(4, (int) tendancySpeedLeft)));
    // v30.0 Wave E7-3 + Wave E8-2: Enforce macro budget under softReserveOneSlot (speed==2 peace):
    // allow spending both slots STRICTLY for launching an empty CombatPit (occ == 0) below HighPressure;
    // once any Pit is running (occ >= 2) or on pitCount == 0, strictly preserve 1 macro slot for dig/expansion!
    if (softReserveOneSlot) {
        bool allowTwoPitMoves = false;
        // v30.0 Wave E16-P1-1: Allow atomic 0->2 launch of an empty CombatPit in peace even under press=2!
        if (pitCount > 0) {
            for (int pi = 0; pi < pitCount; ++pi) {
                int mCapChk = 0, rCapChk = 0;
                inspectPitRolesE20b(combatPits[pi], mCapChk, rCapChk);
                if ((mCapChk + rCapChk) == 0) {
                    allowTwoPitMoves = true;
                    break;
                }
            }
        }
        int reservedForMacro = allowTwoPitMoves ? 0 : 1;
        movesLimit = std::min<int>(allowTwoPitMoves ? 2 : 1,
                                   std::max(0, (int) tendancySpeedLeft - reservedForMacro));
    }
    tactics->drillAttempted = true;
    tactics->lastDrillTick = tick;
    int movesDone = 0;
    int totalRangedPitCands = 0;
    int totalMeleePitCands = 0;
    for (const TraineeCandidate &rc : candidates) {
        if (!rc.preferPit) continue;
        if (rc.role == DropRole::RangedOrMagic) ++totalRangedPitCands;
        else ++totalMeleePitCands;
    }
    uint16_t pairedSkipTags[8] = {};
    int pairedSkipCount = 0;
    // v29.0 A16-119: Track same-tick (dt=0t) Pit drops while GameAction is still queued!
    struct SameTickPitDrop {
        uint16_t pitTag = 0u;
        const dk2::CCreature *creature = nullptr;
        uint8_t typeId = 0u;
        int level = 1;
        DropRole role = DropRole::Melee;
    };
    SameTickPitDrop sameTickDrops[8] = {};
    int sameTickDropCount = 0;
    for (const TraineeCandidate &cand : candidates) {
        if (movesDone >= movesLimit || tendancySpeedLeft <= 0) break;
        bool alreadyPaired = false;
        for (int psi = 0; psi < pairedSkipCount; ++psi) {
            if (pairedSkipTags[psi] == cand.creature->f0_tagId) { alreadyPaired = true; break; }
        }
        if (alreadyPaired) continue;
        // v30.0 Wave E17-3: Shorten solo-pair-fill retry CD from 240u -> 60u when >=2 same-role candidates wait!
        bool candSameRolePairWaiting = (cand.preferPit && pitCount > 0
                                        && ((cand.role == DropRole::Melee && totalMeleePitCands >= 2)
                                            || (cand.role == DropRole::RangedOrMagic && totalRangedPitCands >= 2)));
        uint32_t candRotCd = ((cand.inTrainingNow || candSameRolePairWaiting) && pitCount > 0) ? 60u : 240u;
        bool candRimFastBypass = ((cand.e20RimPull || cand.e20bGuardPull)
                                  && (cand.role == DropRole::Melee || cand.level >= 4));
        if (!candRimFastBypass && arenaRot
            && wasTagOnCooldown(tactics->arenaRotateCooldowns, 12, cand.creature->f0_tagId, tick, candRotCd)) {
            continue;
        }
        bool warlockBatchHold = drainingMeleeForWarlocks
                                || (tactics->warlockBatchLockUntilTick > tick && totalRangedPitCands >= 2);
        if (warlockBatchHold && cand.preferPit && cand.role == DropRole::Melee) {
            continue;  // A10-3 + A16-136: Block Melee re-entry while batch-for-warlocks clears Pit & drops Warlock pair!
        }

        dk2::CRoom *chosenRoom = nullptr;
        const TraineeCandidate *atomicPairPeer = nullptr;
        if (cand.preferPit) {
            dk2::CRoom *emptyPit = nullptr;
            dk2::CRoom *sameRolePit = nullptr;
            dk2::CRoom *looseRolePit = nullptr;
            auto isNoviceRangedOrFragile = [](const dk2::CCreature *c, DropRole r, int lv) -> bool {
                if (!c || lv > 3) return false;
                return r == DropRole::RangedOrMagic || isFragileNoviceCaster(c->typeId, lv);
            };
            auto countNoviceRangedInPit = [&](dk2::CRoom *pit) -> int {
                int nrCnt = 0;
                for (dk2::CCreature *pc : safeOwnedCreatures(cp->cplayer)) {
                    if (!isActiveOrFreshPitOccupant(cp, pc, pit)) continue;
                    if (isNoviceRangedOrFragile(pc, arenaRoleFor(pc), (int) pc->level)) ++nrCnt;
                }
                for (int stdi = 0; stdi < sameTickDropCount; ++stdi) {
                    if (sameTickDrops[stdi].pitTag != pit->f0_tagId) continue;
                    if (sameTickDrops[stdi].creature && isActiveOrFreshPitOccupant(cp, sameTickDrops[stdi].creature, pit)) continue;
                    if (isNoviceRangedOrFragile(sameTickDrops[stdi].creature, sameTickDrops[stdi].role, sameTickDrops[stdi].level)) {
                        ++nrCnt;
                    }
                }
                return nrCnt;
            };
            dk2::CRoom *anyFreePit = nullptr;
            for (int i = 0; i < pitCount; ++i) {
                dk2::CRoom *pit = combatPits[i];
                int meleeCnt = 0;
                int rangedCnt = 0;
                int pitMinLvl = 99;
                int pitMaxLvl = 0;
                inspectPitRolesE20b(pit, meleeCnt, rangedCnt, &pitMinLvl, &pitMaxLvl);
                // Include same-tick (dt=0t) queued drops into this Pit (skip already-counted occupants)!
                for (int stdi = 0; stdi < sameTickDropCount; ++stdi) {
                    if (sameTickDrops[stdi].pitTag != pit->f0_tagId) continue;
                    if (sameTickDrops[stdi].creature && isActiveOrFreshPitOccupant(cp, sameTickDrops[stdi].creature, pit)) continue;
                    if (sameTickDrops[stdi].role == DropRole::RangedOrMagic) ++rangedCnt;
                    else ++meleeCnt;
                    if (sameTickDrops[stdi].level < pitMinLvl) pitMinLvl = sameTickDrops[stdi].level;
                    if (sameTickDrops[stdi].level > pitMaxLvl) pitMaxLvl = sameTickDrops[stdi].level;
                }
                // v29.0 A15++ + Wave E16c-1: Use real CombatPit bowl capacity SSOT (4x4 -> 6, 5x5 -> 11, 6x6 -> 12)!
                int pitFighterCap = effectiveCombatPitFighterCap(cp->world, pit);
                if ((meleeCnt + rangedCnt) >= pitFighterCap) continue;
                if (!anyFreePit) anyFreePit = pit;
                // v30.0 Wave E18-0: Hard novice-caster role lock — NEVER drop melee into a Pit containing Lv1-3
                // ranged/fragile casters (noviceRangedCnt > 0) OR into a ranged-only Pit (0M/1+R), and NEVER drop
                // Lv1-3 casters into melee (occM > 0)! Mixed Pit (1+M/1+R) with Lv4+ Mistress remains open to melee!
                int noviceRangedCnt = (rangedCnt > 0) ? countNoviceRangedInPit(pit) : 0;
                bool pureCasterPit = (rangedCnt > 0 && (noviceRangedCnt > 0 || meleeCnt == 0 || (rangedCnt >= 2 && pitMinLvl <= 4)));
                if ((cand.role == DropRole::Melee && pureCasterPit)
                    || (isNoviceRangedOrFragile(cand.creature, cand.role, cand.level) && meleeCnt > 0)) {
                    continue;
                }
                // v28.0 Phase F1 (#10) + v29.0 A16-119 Combat Pit Buddy System SSOT:
                // Use unified isActiveOrFreshPitOccupant (creatureIsInRoom + 0x4C/<75u) AND sameTickDrops so
                // neither dt=0t, dt=1..75t drop-stun, nor roomId==0 can ever bypass areCombatPitBuddiesCompatible!
                bool hasPitHeal45 = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3
                                     && cp->cplayer->maxMana > 0
                                     && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 45);
                bool buddyPowerMatch = true;
                if (meleeCnt + rangedCnt > 0) {
                    for (dk2::CCreature *pc : safeOwnedCreatures(cp->cplayer)) {
                        if (!isActiveOrFreshPitOccupant(cp, pc, pit)) continue;
                        bool allow28x = (std::max(cand.level, (int) pc->level) <= 4) || hasPitHeal45;
                        if (!areCombatPitBuddiesCompatible(cand.creature, pc, allow28x)) {
                            buddyPowerMatch = false;
                            break;
                        }
                    }
                    if (buddyPowerMatch) {
                        for (int stdi = 0; stdi < sameTickDropCount; ++stdi) {
                            if (sameTickDrops[stdi].pitTag != pit->f0_tagId) continue;
                            bool allow28x = (std::max(cand.level, sameTickDrops[stdi].level) <= 4) || hasPitHeal45;
                            if (!areCombatPitBuddiesCompatible(cand.creature, sameTickDrops[stdi].creature, allow28x)) {
                                buddyPowerMatch = false;
                                break;
                            }
                        }
                    }
                }
                bool levelMatch = (meleeCnt + rangedCnt == 0)
                                  || (buddyPowerMatch && std::abs(cand.level - pitMaxLvl) <= 5 && std::abs(cand.level - pitMinLvl) <= 5);
                if (meleeCnt == 0 && rangedCnt == 0) {
                    // v29.0 A16-46 + A16-101 (2-Pit Auto Role-Split & Novice/Veteran Tiering):
                    // When 2+ CombatPits exist and >=2 Ranged/Magic trainees are waiting, dedicate Pit #0 to Melee
                    // and Pit #1+ to Ranged/Magic (775 & 825 XP/min simultaneously, zero queue!); otherwise fall back
                    // to Pit #0 Veterans / Pit #1 Novices so Pit #1 NEVER sits idle!
                    bool twoPitRoleSplit = (pitCount >= 2 && totalRangedPitCands >= 2);
                    bool candIsNoviceTier = (cand.level <= 3 && rawPower1v1(cand.creature->typeId, cand.level) < 1800);
                    bool preferredTierSlot = (pitCount < 2)
                                             ? true
                                             : (twoPitRoleSplit
                                                ? ((cand.role == DropRole::RangedOrMagic) ? (i >= 1) : (i == 0))
                                                : (candIsNoviceTier ? (i >= 1) : (i == 0)));
                    if (!emptyPit || preferredTierSlot) emptyPit = pit;
                } else if (pitCount >= 2 && totalRangedPitCands >= 2) {
                    // v29.0 A16-101: In 2+ Pit mode with Ranged/Magic roster, keep Pit #0 Melee-only and Pit #1+ Ranged-only!
                    if (cand.role == DropRole::Melee && rangedCnt == 0) {
                        if (levelMatch && !sameRolePit) sameRolePit = pit;
                        else if (buddyPowerMatch && !looseRolePit) looseRolePit = pit;
                    } else if (cand.role == DropRole::RangedOrMagic && meleeCnt == 0) {
                        if (levelMatch && !sameRolePit) sameRolePit = pit;
                        else if (buddyPowerMatch && !looseRolePit) looseRolePit = pit;
                    }
                } else if (!separateRoles) {
                    // v29.0 A16-8 + A16-101: Mixed Pit enforces areCombatPitBuddiesCompatible SSOT
                    // (protects Lv1-3 fragile casters from Melee AND prevents Lv1 vs Lv7 oneshots!)
                    if (levelMatch && !sameRolePit) sameRolePit = pit;
                    else if (buddyPowerMatch && !looseRolePit) looseRolePit = pit;
                } else if (cand.role == DropRole::Melee && rangedCnt == 0) {
                    if (levelMatch && !sameRolePit) sameRolePit = pit;
                    else if (!arenaFirstEco && buddyPowerMatch && !looseRolePit) looseRolePit = pit;
                } else if (cand.role == DropRole::RangedOrMagic && meleeCnt == 0) {
                    if (levelMatch && !sameRolePit) sameRolePit = pit;
                    else if (!arenaFirstEco && buddyPowerMatch && !looseRolePit) looseRolePit = pit;
                }
            }
            if (!sameRolePit && looseRolePit && (!arenaFirstEco || !separateRoles || cand.level >= 4)) {
                sameRolePit = looseRolePit;
            }
            if (sameRolePit) {
                chosenRoom = sameRolePit;
            } else if (emptyPit) {
                bool hasPitHeal45E = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3
                                      && cp->cplayer->maxMana > 0
                                      && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 45);
                bool passedSelf = false;
                bool twoPitSplitNow = (pitCount >= 2 && totalRangedPitCands >= 2);
                for (const TraineeCandidate &peer : candidates) {
                    if (peer.creature == cand.creature) { passedSelf = true; continue; }
                    if (!passedSelf || !peer.preferPit) continue;
                    if ((separateRoles || twoPitSplitNow) && peer.role != cand.role) continue;
                    // v30.0 Wave E18-0: Never pair Lv1-3 Ranged/Fragile Caster with Melee in atomicPairPeer!
                    if (cand.role != peer.role
                        && ((cand.role == DropRole::Melee && isNoviceRangedOrFragile(peer.creature, peer.role, peer.level))
                            || (peer.role == DropRole::Melee && isNoviceRangedOrFragile(cand.creature, cand.role, cand.level)))) {
                        continue;
                    }
                    bool peerPaired = false;
                    for (int psi = 0; psi < pairedSkipCount; ++psi) {
                        if (pairedSkipTags[psi] == peer.creature->f0_tagId) { peerPaired = true; break; }
                    }
                    if (peerPaired) continue;
                    bool allow28xE = (std::max(cand.level, peer.level) <= 4) || hasPitHeal45E;
                    if (!areCombatPitBuddiesCompatible(cand.creature, peer.creature, allow28xE)) continue;
                    bool peerSameRolePairWaiting = (peer.preferPit && pitCount > 0
                                                    && ((peer.role == DropRole::Melee && totalMeleePitCands >= 2)
                                                        || (peer.role == DropRole::RangedOrMagic && totalRangedPitCands >= 2)));
                    uint32_t peerRotCd = ((peer.inTrainingNow || peerSameRolePairWaiting) && pitCount > 0) ? 60u : 240u;
                    if (arenaRot && wasTagOnCooldown(tactics->arenaRotateCooldowns, 12, peer.creature->f0_tagId, tick, peerRotCd)) {
                        continue;
                    }
                    atomicPairPeer = &peer;
                    break;
                }
                // v28.0 Phase F9 (#49d) + v29.0 A6-8: Keep cp->tendancySpeed < 3 guard so speed==2 never deadlocks!
                bool canPairThisTick = (cp->tendancySpeed < 3)
                                       || (tendancySpeedLeft >= 2 && (movesLimit - movesDone) >= 2);
                if (atomicPairPeer != nullptr && canPairThisTick) {
                    chosenRoom = emptyPit;
                } else {
                    atomicPairPeer = nullptr;
                }
            }
            if (!chosenRoom && anyFreePit
                && shouldLogThrottled(tactics->arenaLogSet, tactics->lastArenaLogTick, tick, 300u)) {
                const char *skipReasonPit = (emptyPit != nullptr || !separateRoles)
                                            ? "no-compatible-pair" : "pit-role-separation";
                aiLog("[smart_ai] arena-dispatch skip: player=%d tick=%u tag=%d(%s,lvl=%d) "
                      "reason=%s",
                      cp->cplayer->f0_tagId, tick, cand.creature->f0_tagId,
                      dropRoleName(cand.role), cand.level, skipReasonPit);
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

        int preOccM = 0, preOccR = 0, preOccNoviceR = 0;
        bool e7CompatPrimary = false;
        if (chosenRoom->typeId == kRoomCombatPit) {
            inspectPitRolesE20b(chosenRoom, preOccM, preOccR);
            int candHpMax = std::max(100, maxHealthFor(cand.creature));
            for (dk2::CCreature *pc : safeOwnedCreatures(cp->cplayer)) {
                if (!isActiveOrFreshPitOccupant(cp, pc, chosenRoom)) continue;
                if ((int) pc->level <= 3
                    && (arenaRoleFor(pc) == DropRole::RangedOrMagic || isFragileNoviceCaster(pc->typeId, (int) pc->level))) {
                    ++preOccNoviceR;
                }
                if (!e7CompatPrimary) {
                    int pcHpMax = std::max(100, maxHealthFor(pc));
                    if (std::max(candHpMax, pcHpMax) * 10 > std::min(candHpMax, pcHpMax) * 32) {
                        e7CompatPrimary = true;
                    }
                }
            }
            for (int stdi = 0; stdi < sameTickDropCount; ++stdi) {
                if (sameTickDrops[stdi].pitTag != chosenRoom->f0_tagId) continue;
                if (sameTickDrops[stdi].creature && isActiveOrFreshPitOccupant(cp, sameTickDrops[stdi].creature, chosenRoom)) continue;
                if (sameTickDrops[stdi].role == DropRole::RangedOrMagic) ++preOccR;
                else ++preOccM;
                if (sameTickDrops[stdi].level <= 3
                    && (sameTickDrops[stdi].role == DropRole::RangedOrMagic
                        || (sameTickDrops[stdi].creature && isFragileNoviceCaster(sameTickDrops[stdi].creature->typeId, sameTickDrops[stdi].level)))) {
                    ++preOccNoviceR;
                }
                if (!e7CompatPrimary && sameTickDrops[stdi].creature) {
                    int sHpMax = std::max(100, maxHealthFor(sameTickDrops[stdi].creature));
                    if (std::max(candHpMax, sHpMax) * 10 > std::min(candHpMax, sHpMax) * 32) {
                        e7CompatPrimary = true;
                    }
                }
            }
        }
        if (chosenRoom->typeId == kRoomCombatPit) {
            if ((cand.role == DropRole::Melee && (preOccNoviceR > 0 || (preOccM == 0 && preOccR > 0)))
                || (cand.level <= 3
                    && (cand.role == DropRole::RangedOrMagic || isFragileNoviceCaster(cand.creature->typeId, cand.level))
                    && preOccM > 0)) {
                continue;
            }
        }
        bool moved = safeMoveCreatureToTile(cp, cand.creature, dropX, dropY, "arena-dispatch");
        recordTagCooldown(tactics->arenaCreatureCooldowns,
                          (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                          tactics->arenaCreatureCooldownNext,
                          cand.creature->f0_tagId, tick, moved);
        if (moved) {
            int curOccM = preOccM;
            int curOccR = preOccR;
            int curOccNoviceR = preOccNoviceR;
            if (cand.role == DropRole::RangedOrMagic) ++curOccR;
            else ++curOccM;
            if (cand.level <= 3
                && (cand.role == DropRole::RangedOrMagic || isFragileNoviceCaster(cand.creature->typeId, cand.level))) {
                ++curOccNoviceR;
            }
            if (chosenRoom->typeId == kRoomCombatPit && sameTickDropCount < 8) {
                sameTickDrops[sameTickDropCount++] = {
                    chosenRoom->f0_tagId, cand.creature, cand.creature->typeId, cand.level, cand.role
                };
            }
            if (chosenRoom->typeId == kRoomCombatPit && cand.role == DropRole::RangedOrMagic && preOccR >= 1) {
                tactics->warlockBatchLockUntilTick = 0u;  // Warlock pair seated cleanly -> release lock!
            }
            for (int ri = 0; ri < 16; ++ri) {
                if (tactics->arenaReadyReturnTags[ri] == cand.creature->f0_tagId) tactics->arenaReadyReturnTags[ri] = 0u;
            }
            ++movesDone;
            --tendancySpeedLeft;
            recordFocusAction(*tactics, PlayerTactics::FocusKind::Train, tick);
            bool e7FastFillTag = (softReserveOneSlot && chosenRoom->typeId == kRoomCombatPit
                                  && movesDone >= 2 && (preOccM + preOccR) < 4);
            bool e17PitTopupTag = (chosenRoom->typeId == kRoomCombatPit
                                   && (preOccM + preOccR) >= 2
                                   && (preOccM + preOccR) < std::min(6, effectiveCombatPitFighterCap(cp->world, chosenRoom)));
            aiLog("[smart_ai] arena-dispatch: player=%d tick=%u tag=%d type=%u lvl=%d hp=%d%% role=%s "
                  "-> %s(roomTag=%u) at %u,%u occ=(%dM/%dR)%s%s%s%s%s%s%s%s%s%s",
                  cp->cplayer->f0_tagId, tick, cand.creature->f0_tagId, (unsigned) cand.creature->typeId,
                  cand.level, cand.hpPercent, dropRoleName(cand.role),
                  (chosenRoom->typeId == kRoomCombatPit) ? "CombatPit" : "TrainingRoom",
                  (unsigned) chosenRoom->f0_tagId, (unsigned) dropX, (unsigned) dropY,
                  preOccM, preOccR,
                  cand.inTrainingNow ? " [from-Training]" : "",
                  e7CompatPrimary ? " [e7-compat]" : "",
                  cand.corePrioApplied ? " [e7-core-prio]" : "",
                  e7FastFillTag ? " [fast-fill-e7]" : "",
                  e17PitTopupTag ? " [e17-pit-fill]" : "",
                  cand.e20Overdrive ? " [e20-overdrive]" : "",
                  cand.e20RimPull ? " [e20-rim-pull]" : "",
                  (chosenRoom->typeId == kRoomCombatPit && cand.e20bGuardPull) ? " [e20b-guard-pit]" : "",
                  (chosenRoom->typeId == kRoomCombatPit && cand.e20bDarkAngelPit) ? " [e20b-da-pit]" : "",
                  (chosenRoom->typeId == kRoomCombatPit && cand.e20cHybridPit) ? " [e20c-hybrid-pit]" : "");
            // v29.0 A6-8 + v30.0 Wave E7-3: Immediately drop the paired buddy into the empty CombatPit in the same tick
            // using real active fighter capacity chosenPitCap (never blocked by rim spectators in roomHasFreeSpot!)
            const int chosenPitCap = (chosenRoom->typeId == kRoomCombatPit)
                                     ? effectiveCombatPitFighterCap(cp->world, chosenRoom) : 0;
            bool pairRoleOk = atomicPairPeer && atomicPairPeer->creature
                              && !((atomicPairPeer->role == DropRole::Melee
                                    && (curOccNoviceR > 0 || (curOccM == 0 && curOccR > 0)))
                                   || (atomicPairPeer->level <= 3
                                       && (atomicPairPeer->role == DropRole::RangedOrMagic
                                           || isFragileNoviceCaster(atomicPairPeer->creature->typeId, atomicPairPeer->level))
                                       && curOccM > 0));
            if (cand.preferPit && chosenRoom->typeId == kRoomCombatPit && pairRoleOk
                && tendancySpeedLeft > 0 && movesDone < movesLimit
                && (curOccM + curOccR) < chosenPitCap) {
                uint16_t pDropX = 0, pDropY = 0;
                if (findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, atomicPairPeer->creature, chosenRoom,
                                          pDropX, pDropY)) {
                    bool pMoved = safeMoveCreatureToTile(cp, atomicPairPeer->creature, pDropX, pDropY, "arena-dispatch");
                    recordTagCooldown(tactics->arenaCreatureCooldowns,
                                      (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                                      tactics->arenaCreatureCooldownNext,
                                      atomicPairPeer->creature->f0_tagId, tick, pMoved);
                    if (pMoved) {
                        if (sameTickDropCount < 8) {
                            sameTickDrops[sameTickDropCount++] = {
                                chosenRoom->f0_tagId, atomicPairPeer->creature,
                                atomicPairPeer->creature->typeId,
                                atomicPairPeer->level, atomicPairPeer->role
                            };
                        }
                        if (atomicPairPeer->role == DropRole::RangedOrMagic) {
                            tactics->warlockBatchLockUntilTick = 0u;  // Atomic Warlock pair seated -> release lock!
                        }
                        for (int ri = 0; ri < 16; ++ri) {
                            if (tactics->arenaReadyReturnTags[ri] == atomicPairPeer->creature->f0_tagId) tactics->arenaReadyReturnTags[ri] = 0u;
                        }
                        if (pairedSkipCount < 8) pairedSkipTags[pairedSkipCount++] = atomicPairPeer->creature->f0_tagId;
                        ++movesDone;
                        --tendancySpeedLeft;
                        int hp1 = std::max(100, maxHealthFor(cand.creature));
                        int hp2 = std::max(100, maxHealthFor(atomicPairPeer->creature));
                        bool e7CompatPair = (std::max(hp1, hp2) * 10 > std::min(hp1, hp2) * 32);
                        aiLog("[smart_ai] arena-dispatch: player=%d tick=%u tag=%d type=%u lvl=%d hp=%d%% role=%s "
                              "-> CombatPit(roomTag=%u) at %u,%u occ=(%dM/%dR) [%s%s]%s%s%s%s%s%s%s",
                              cp->cplayer->f0_tagId, tick, atomicPairPeer->creature->f0_tagId,
                              (unsigned) atomicPairPeer->creature->typeId, atomicPairPeer->level,
                              atomicPairPeer->hpPercent, dropRoleName(atomicPairPeer->role),
                              (unsigned) chosenRoom->f0_tagId, (unsigned) pDropX, (unsigned) pDropY,
                              curOccM, curOccR,
                              softReserveOneSlot ? "atomic-pair-e7" : "atomic-pair",
                              atomicPairPeer->inTrainingNow ? ",from-Training" : "",
                              e7CompatPair ? " [e7-compat]" : "",
                              atomicPairPeer->corePrioApplied ? " [e7-core-prio]" : "",
                              atomicPairPeer->e20Overdrive ? " [e20-overdrive]" : "",
                              atomicPairPeer->e20RimPull ? " [e20-rim-pull]" : "",
                              atomicPairPeer->e20bGuardPull ? " [e20b-guard-pit]" : "",
                              atomicPairPeer->e20bDarkAngelPit ? " [e20b-da-pit]" : "",
                              atomicPairPeer->e20cHybridPit ? " [e20c-hybrid-pit]" : "");
                        if (atomicPairPeer->role == DropRole::RangedOrMagic) ++curOccR;
                        else ++curOccM;
                        if (atomicPairPeer->level <= 3
                            && (atomicPairPeer->role == DropRole::RangedOrMagic
                                || isFragileNoviceCaster(atomicPairPeer->creature->typeId, atomicPairPeer->level))) {
                            ++curOccNoviceR;
                        }

                        // v30.0 Wave E17-3 + E18-0: After launching the 1st compatible pair in the bowl, top up compatible
                        // same-role buddies up to min(6, chosenPitCap) with strict live curOccM/curOccR & occupant checks!
                        int pitFillTarget = std::min(6, chosenPitCap);
                        int pitCurFill = curOccM + curOccR;
                        bool hasPitHeal45Fill = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3
                                                 && cp->cplayer->maxMana > 0
                                                 && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 45);
                        for (const TraineeCandidate &extra : candidates) {
                            if (pitCurFill >= pitFillTarget || tendancySpeedLeft <= 0 || movesDone >= movesLimit) break;
                            if (!extra.preferPit || !extra.creature || extra.creature == cand.creature
                                || extra.creature == atomicPairPeer->creature) continue;
                            if (extra.role != cand.role) continue;
                            if ((extra.role == DropRole::Melee
                                 && (curOccNoviceR > 0 || (curOccM == 0 && curOccR > 0)))
                                || (extra.level <= 3
                                    && (extra.role == DropRole::RangedOrMagic
                                        || isFragileNoviceCaster(extra.creature->typeId, extra.level))
                                    && curOccM > 0)) {
                                continue;
                            }
                            bool extraUsed = false;
                            for (int psi = 0; psi < pairedSkipCount; ++psi) {
                                if (pairedSkipTags[psi] == extra.creature->f0_tagId) { extraUsed = true; break; }
                            }
                            if (extraUsed) continue;
                            if (extra.creature->lastDroppedCounter < 40u) continue;
                            bool allow28xF = (std::max(extra.level, cand.level) <= 4) || hasPitHeal45Fill;
                            if (!areCombatPitBuddiesCompatible(extra.creature, cand.creature, allow28xF)
                                || !areCombatPitBuddiesCompatible(extra.creature, atomicPairPeer->creature, allow28xF)) {
                                continue;
                            }
                            bool extraCompatAll = true;
                            for (dk2::CCreature *pc : safeOwnedCreatures(cp->cplayer)) {
                                if (!isActiveOrFreshPitOccupant(cp, pc, chosenRoom)) continue;
                                bool a28 = (std::max(extra.level, (int) pc->level) <= 4) || hasPitHeal45Fill;
                                if (!areCombatPitBuddiesCompatible(extra.creature, pc, a28)) {
                                    extraCompatAll = false;
                                    break;
                                }
                            }
                            if (!extraCompatAll) continue;
                            for (int stdi = 0; stdi < sameTickDropCount; ++stdi) {
                                if (sameTickDrops[stdi].pitTag != chosenRoom->f0_tagId || !sameTickDrops[stdi].creature) continue;
                                bool a28 = (std::max(extra.level, sameTickDrops[stdi].level) <= 4) || hasPitHeal45Fill;
                                if (!areCombatPitBuddiesCompatible(extra.creature, sameTickDrops[stdi].creature, a28)) {
                                    extraCompatAll = false;
                                    break;
                                }
                            }
                            if (!extraCompatAll) continue;
                            uint16_t eDropX = 0, eDropY = 0;
                            if (!findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, extra.creature, chosenRoom,
                                                       eDropX, eDropY)) {
                                break;
                            }
                            bool eMoved = safeMoveCreatureToTile(cp, extra.creature, eDropX, eDropY, "arena-dispatch");
                            recordTagCooldown(tactics->arenaCreatureCooldowns,
                                              (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                                              tactics->arenaCreatureCooldownNext,
                                              extra.creature->f0_tagId, tick, eMoved);
                            if (eMoved) {
                                int logOccM = curOccM;
                                int logOccR = curOccR;
                                if (extra.role == DropRole::RangedOrMagic) ++curOccR;
                                else ++curOccM;
                                if (extra.level <= 3
                                    && (extra.role == DropRole::RangedOrMagic
                                        || isFragileNoviceCaster(extra.creature->typeId, extra.level))) {
                                    ++curOccNoviceR;
                                }
                                if (sameTickDropCount < 8) {
                                    sameTickDrops[sameTickDropCount++] = {
                                        chosenRoom->f0_tagId, extra.creature, extra.creature->typeId,
                                        extra.level, extra.role
                                    };
                                }
                                for (int ri = 0; ri < 16; ++ri) {
                                    if (tactics->arenaReadyReturnTags[ri] == extra.creature->f0_tagId) tactics->arenaReadyReturnTags[ri] = 0u;
                                }
                                if (pairedSkipCount < 8) pairedSkipTags[pairedSkipCount++] = extra.creature->f0_tagId;
                                ++movesDone;
                                --tendancySpeedLeft;
                                pitCurFill = curOccM + curOccR;
                                aiLog("[smart_ai] arena-dispatch: player=%d tick=%u tag=%d type=%u lvl=%d hp=%d%% role=%s "
                                      "-> CombatPit(roomTag=%u) at %u,%u occ=(%dM/%dR) fill=%d/%d [e17-pit-fill]%s%s%s%s%s",
                                      cp->cplayer->f0_tagId, tick, extra.creature->f0_tagId,
                                      (unsigned) extra.creature->typeId, extra.level, extra.hpPercent,
                                      dropRoleName(extra.role), (unsigned) chosenRoom->f0_tagId,
                                      (unsigned) eDropX, (unsigned) eDropY, logOccM, logOccR, pitCurFill, pitFillTarget,
                                      extra.e20Overdrive ? " [e20-overdrive]" : "",
                                      extra.e20RimPull ? " [e20-rim-pull]" : "",
                                      extra.e20bGuardPull ? " [e20b-guard-pit]" : "",
                                      extra.e20bDarkAngelPit ? " [e20b-da-pit]" : "",
                                      extra.e20cHybridPit ? " [e20c-hybrid-pit]" : "");
                            }
                        }
                    }
                }
            }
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
    // v29.0 A4-1 (#50, Tech #4) + v30.0 Wave E8-2 (Full Multi-Tick Pit Decisive-Battle Drain SSOT):
    // Drain CombatPit on defensive emergencies, defensive CTA, OR decisive active battles (CTA + fightingCount>=4),
    // always dropping CTA-drained fighters safely near Heart (0 frontline 0x4C drop-stun feed & 0 minor-CTA spam!).
    // Catch roomId==0 fighters via isCreatureOnOwnCombatPitTile and engage 120t CD ONLY once drained (or 0 drops).
    bool defCtaDrainNow = (((cp->flags & MCPF_CallToArmsInUse) != 0) || tactics->fairCtaActive)
                          && (tactics->fairCtaIsDefense || tactics->situation.heartInDanger
                              || tactics->situation.fightingCount >= 4);
    bool combatEmergency = isArenaCombatEmergency(cp, tactics) || defCtaDrainNow;
    if (combatEmergency && !defCtaDrainNow && !tactics->situation.heartInDanger && !hasRealCombatImpl(cp)) {
        dk2::Pos2us *hEv = cp->cplayer->getDungeonHeartPosition();
        if (hEv) {
            int vwE = 0, vhE = 0;
            const std::vector<uint8_t> &vgE = getFairVisibilityGrid(cp, *tactics, 3, 5, vwE, vhE);
            if (countFairEnemyCombatNearTile(cp, vgE, vwE, vhE, (int) hEv->x, (int) hEv->y, 18) == 0) {
                combatEmergency = false;
            }
        }
    }
    if (combatEmergency) {
        bool evacOffCd = (tactics->lastArenaEvacBurstTick == 0u || tick < tactics->lastArenaEvacBurstTick
                          || (tick - tactics->lastArenaEvacBurstTick) >= 120u);
        if (evacOffCd) {
            tactics->lastArenaCombatEvacTick = tick;
            struct PitEvacCand {
                dk2::CCreature *creature = nullptr;
                int score = 0;
                int hp = 100;
            };
            std::vector<PitEvacCand> pitFighters;
            int minCombatHp = (arenaLowHpPercent() > 0) ? arenaLowHpPercent() : 25;
            uint16_t myTagEvac = cp->cplayer->f0_tagId;
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(c)) continue;
                bool inOwnPitEvac = isCreatureInCombatPit(c)
                                    || isCreatureOnOwnCombatPitTile(cp->world, myTagEvac, c);
                if (!inOwnPitEvac) continue;
                if ((c->stateFlags & 0x00008000u) == 0u && c->isInBattleFlag == 0) continue;
                if (!c->_belongsTo(myTagEvac)) continue;
                if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                if ((c->stateFlags & 0x00200001u) != 0) continue;
                if (c->cstate.currentStateId == 0x4C || isUnconsciousBody(c)
                    || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52) continue;
                int hp = creatureHealthPercent(c);
                if (hp <= minCombatHp) continue;
                pitFighters.push_back({c, creatureCombatScore(c), hp});
            }
            if (pitFighters.empty()) {
                tactics->lastArenaEvacBurstTick = tick;
            } else {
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
                        evacReason = defCtaDrainNow ? "def-cta-drain" : "heart-defense";
                    }
                }

                int movedCount = 0;
                int evacMax = std::min<int>(4, (int) tendancySpeedLeft);
                for (const PitEvacCand &cand : pitFighters) {
                    if (movedCount >= evacMax || tendancySpeedLeft <= 0) break;
                    uint16_t dropX = 0;
                    uint16_t dropY = 0;
                    bool foundDrop = (rallyX != 0 || rallyY != 0)
                                     && findNearestSafeOwnDropTile(cp, cand.creature, rallyX, rallyY, 6, dropX, dropY);
                    if (!foundDrop) {
                        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
                        if (heart) {
                            foundDrop = findNearestSafeOwnDropTile(cp, cand.creature, heart->x, heart->y, 5, dropX, dropY);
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
                        tactics->arenaCombatEvacUntilTick = tick + 90u;
                        aiLog("[smart_ai] arena-care: combat-evac player=%d tick=%u tag=%d lvl=%d hp=%d%% "
                              "-> (%u,%u) reason=%s [e8-pit-drain]",
                              cp->cplayer->f0_tagId, tick, cand.creature->f0_tagId,
                              (int) cand.creature->level, cand.hp,
                              (unsigned) dropX, (unsigned) dropY, evacReason);
                    }
                }
                // v30.0 Wave E8-2: Only engage 120t burst CD once ALL Pit fighters are drained (or no drop tile)!
                if ((int) pitFighters.size() <= movedCount || movedCount == 0) {
                    tactics->lastArenaEvacBurstTick = tick;
                }
                if (movedCount > 0) {
                    return tendancySpeedLeft;
                }
            }
        }
    }

    if (arenaLowHpPercent() <= 0) return tendancySpeedLeft;

    // v27.0: Whenever Payday is tight (isPrePaydayTrainingFreeze), unload trainees from any starter Training Room.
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
            dk2::CCreature *sameTickPitDrops[4] = {};
            int sameTickPitDropCount = 0;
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
                bool canPit = (freePit && (!isSkeletonCreature(c) || canSkeletonEnterCombatPit(cp, tactics, c))
                               && (!isVampireCreature(c) || c->level >= 4)
                               && (int) c->level < std::min(8, arenaMaxLevel())
                               && creatureHealthPercent(c) >= 65);
                if (canPit) {
                    // v29.0 Stage 2 (#36) + A16-119 + v30.0 Wave E4a-5 (S6-05):
                    // NEVER solo-drop into an empty Pit (mCnt + rCnt == 0 — only dispatchSmartArenaTraining forms
                    // atomic pairs!), and check BOTH existing occupants AND sameTickPitDrops via SSOT!
                    int mCnt = 0, rCnt = 0;
                    inspectRoomRoles(cp, freePit, mCnt, rCnt, nullptr, nullptr);
                    DropRole cr = creatureDropRole(c);
                    if (mCnt + rCnt == 0) {
                        canPit = false;
                    }
                    if (canPit && arenaSeparateRoles()
                        && ((cr == DropRole::Melee && rCnt > 0)
                            || (cr == DropRole::RangedOrMagic && mCnt > 0))) {
                        canPit = false;
                    }
                    if (canPit) {
                        for (dk2::CCreature *pc : safeOwnedCreatures(cp->cplayer)) {
                            if (!isActiveOrFreshPitOccupant(cp, pc, freePit)) continue;
                            if (!areCombatPitBuddiesCompatible(c, pc, true)) {
                                canPit = false;
                                break;
                            }
                        }
                    }
                    if (canPit) {
                        for (int si = 0; si < sameTickPitDropCount; ++si) {
                            if ((arenaSeparateRoles() && creatureDropRole(sameTickPitDrops[si]) != cr)
                                || !areCombatPitBuddiesCompatible(c, sameTickPitDrops[si], true)) {
                                canPit = false;
                                break;
                            }
                        }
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
                        if (sameTickPitDropCount < 4) sameTickPitDrops[sameTickPitDropCount++] = c;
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
        } else if (!trainFreezeNow && cp->cplayer->money >= 4000) {
            // v29.0 A5-3 (#16): Aligned with smart_ai_doors.cpp (4,000g) so Training Room doors never ping-pong!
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
    // v29.0 A15++: Honor exact configured evacuation threshold (default 10% HP!) so fighters spar to
    // maximum XP before hand evacuation; Skeletons keep a 35% shatter-guard (DK2 Skeletons die at 0% instead of 0xD8!).
    int evacCutoff = lowHpThreshold;
    // v28.0 Phase E1 + Phase F1 + v30.0 Wave E7-6 + Wave E8-2:
    // Balanced combat-ready Pit HP floor (60% at >=70% mana, 50% at >=45%, 40% at >=30% or Horny banking)
    // keeps all non-filler Pit fighters battle-ready without burning 375x PitHeals, while keeping E7-6 filler skip!
    bool hornyBankNow = isHornyManaBankingActive(cp, tactics, tick);
    int proactiveHealCutoff = (!hornyBankNow && careManaPct >= 70)
                              ? std::max(evacCutoff, 60)
                              : ((!hornyBankNow && careManaPct >= 45)
                                 ? std::max(evacCutoff, 50)
                                 : ((careManaPct >= 30)
                                    ? std::max(evacCutoff, 40)
                                    : (arenaRotCare
                                       ? std::max(evacCutoff, 35)
                                       : (smartArenaFirstEconomy() ? std::max(lowHpThreshold, 40) : lowHpThreshold))));
    auto isLowTierPitFiller = [](const dk2::CCreature *fc) -> bool {
        if (!fc || (int) fc->level > 2) return false;
        uint8_t ft = fc->typeId;
        return (ft == CCreature_typeId_Troll || ft == CCreature_typeId_Goblin
                || ft == CCreature_typeId_Firefly)
               && effectiveUnitValue(ft, (int) fc->level) < 600;
    };
    dk2::CCreature *bestVictim = nullptr;
    int bestVictimHp = 101;
    int bestVictimPriority = -1;
    const char *bestRoomName = "arena";
    // v30.0 Wave E20-2: Immediately pull any CombatPit fighter who turns unhappy (anger.state > 0) before riot!
    dk2::CCreature *unhappyPitVictim = nullptr;
    int unhappyPitHp = 100;
    const char *unhappyPitRoomName = "CombatPit";

    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c)) continue;
        if (!c->_belongsTo(cp->cplayer->f0_tagId)) continue;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
        if ((c->stateFlags & 0x00200001u) != 0) continue;  // InHand or CreatureDying
        if (isUnconsciousBody(c) || isHeldCaptiveByEnemy(cp->cplayer, c)) continue;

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
        if (isPitUnit && c->cstate.anger.state > 0 && c->lastDroppedCounter >= 40u
            && !wasTagOnCooldown(tactics->arenaCreatureCooldowns,
                                 (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                                 c->f0_tagId, tick, 45u)) {
            if (!unhappyPitVictim || c->cstate.anger.state > unhappyPitVictim->cstate.anger.state
                || (c->cstate.anger.state == unhappyPitVictim->cstate.anger.state && hp < unhappyPitHp)) {
                unhappyPitVictim = c;
                unhappyPitHp = hp;
                unhappyPitRoomName = roomLabel;
            }
        }
        int cutoff = isPitUnit ? proactiveHealCutoff : lowHpThreshold;
        bool vipPitSave = isPitUnit && (isVampireCreature(c) || isDarkAngelCreature(c)
                                        || isHeroBossCreature(c) || isHeroMonk(c)
                                        || isHeroWizard(c) || c->typeId == CCreature_typeId_Fairy);
        if (vipPitSave) {
            cutoff = std::max(cutoff, 55);
        } else if (isPitUnit && isSkeletonCreature(c)) {
            // v29.0 A6-14: Skeletons shatter instead of entering 0xD8 -> raise CombatPit Heal/evac threshold to 48%!
            cutoff = std::max(cutoff, 48);
        } else if (isPitUnit && careManaPct < 88 && isLowTierPitFiller(c)) {
            // v30.0 Wave E7-6: Lv1-2 fillers (Troll/Goblin/Firefly <600 value) skip 5,000m Heal below 88% mana
            // and never steal bestVictim from core fighters at 23..58% HP — straight free Lair evac at <=22% HP!
            if (hp > std::max(evacCutoff, 22) && hp <= proactiveHealCutoff
                && shouldLogThrottled(tactics->arenaLogSet, tactics->lastArenaLogTick, tick, 120u)) {
                aiLog("[smart_ai] arena-care: skip-filler-heal player=%d tick=%u tag=%d type=%u lvl=%d "
                      "hp=%d%% mana=%d%% [e7-heal-skip-filler]",
                      (int) cp->cplayer->f0_tagId, tick, (int) c->f0_tagId, (unsigned) c->typeId,
                      (int) c->level, hp, careManaPct);
            }
            cutoff = std::max(evacCutoff, 22);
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

    // v30.0 Wave E20-2: Immediately evacuate any CombatPit fighter turning unhappy (anger.state > 0) before riot!
    if (unhappyPitVictim && tendancySpeedLeft > 0
        && (!bestVictim || bestVictimHp > evacCutoff)) {
        HotPoint uhHotPoints[16];
        int uhHotCount = collectHotPoints(cp, uhHotPoints, (int) (sizeof(uhHotPoints) / sizeof(uhHotPoints[0])));
        uint16_t uDestX = 0, uDestY = 0;
        const char *uDestLabel = nullptr;
        bool uNeedsPay = (unhappyPitVictim->paymentNeeded > 0
                          && cp->cplayer->money >= (int) unhappyPitVictim->paymentNeeded);
        if (uNeedsPay) {
            dk2::CRoom *trsRm = findBestSafeOwnRoom(cp, CRoom_typeId_Treasury, true, true, uhHotPoints, uhHotCount, tick);
            if (trsRm && getRoomStoredGold(trsRm) > 0u
                && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, unhappyPitVictim, trsRm, uDestX, uDestY)) {
                uDestLabel = "Treasury";
            }
        }
        if (!uDestLabel && unhappyPitHp >= 55 && !uNeedsPay) {
            dk2::CRoom *tmpRm = findBestSafeOwnRoom(cp, kRoomTemple, true, false, uhHotPoints, uhHotCount, tick);
            if (tmpRm && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, unhappyPitVictim, tmpRm, uDestX, uDestY)) {
                uDestLabel = "Temple";
            }
        }
        if (!uDestLabel) {
            const int uFallback[] = {kRoomLair, kRoomHatchery};
            for (int rType : uFallback) {
                dk2::CRoom *rm = findBestSafeOwnRoom(cp, rType, true, true, uhHotPoints, uhHotCount, tick);
                if (rm && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, unhappyPitVictim, rm, uDestX, uDestY)) {
                    uDestLabel = (rType == kRoomLair) ? "Lair" : "Hatchery";
                    break;
                }
            }
        }
        if (uDestLabel && safeMoveCreatureToTile(cp, unhappyPitVictim, uDestX, uDestY, "arena-care-unhappy")) {
            recordTagCooldown(tactics->arenaCreatureCooldowns,
                              (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                              tactics->arenaCreatureCooldownNext,
                              unhappyPitVictim->f0_tagId, tick, true);
            recordTagCooldown(tactics->arenaRotateCooldowns, 12,
                              tactics->arenaRotateCooldownNext,
                              unhappyPitVictim->f0_tagId, tick, true);
            --tendancySpeedLeft;
            aiLog("[smart_ai] arena-care: evacuate player=%d tick=%u tag=%d lvl=%d hp=%d%% "
                  "from=%s to=%s(%u,%u) reason=unhappy-overdrive-guard [e20-overdrive]",
                  cp->cplayer->f0_tagId, tick, unhappyPitVictim->f0_tagId, (int) unhappyPitVictim->level,
                  unhappyPitHp, unhappyPitRoomName, uDestLabel, (unsigned) uDestX, (unsigned) uDestY);
            return tendancySpeedLeft;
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
                    if (isUnconsciousBody(c) || c->cstate.currentStateId == 0x4C) continue;
                    // v30.0 Wave E14-4b: Use SSOT isCreatureInOwnHealingRoom + isWoundedRecoveryActive + lastDroppedCounter>=50u
                    // + !isSkeletonCreature (kills pull-out -> low-hp-lair-evac xmod_pp40!).
                    if (isCreatureInOwnHealingRoom(cp->world, cp->cplayer->f0_tagId, c)
                        || isWoundedRecoveryActive(cp, c)
                        || c->lastDroppedCounter < 50u
                        || isSkeletonCreature(c)) {
                        if (c->lastDroppedCounter < 50u || isWoundedRecoveryActive(cp, c)) {
                            if (tactics->lastE14XmodSyncLogTick == 0u || tick < tactics->lastE14XmodSyncLogTick
                                || (tick - tactics->lastE14XmodSyncLogTick) >= 240u) {
                                tactics->lastE14XmodSyncLogTick = tick;
                                aiLog("[smart_ai] e14-xmod-sync: player=%d tick=%u src=low-hp-lair-evac tag=%d dropAge=%u recov=%d [e14-xmod-sync]",
                                      (int) cp->cplayer->f0_tagId, tick, (int) c->f0_tagId,
                                      (unsigned) c->lastDroppedCounter, isWoundedRecoveryActive(cp, c) ? 1 : 0);
                            }
                        }
                        continue;
                    }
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
    bool skipFillerHeal = (careManaPct < 88 && bestVictim && strcmp(bestRoomName, "TrainingRoom") != 0
                           && isLowTierPitFiller(bestVictim));
    if (healOffCooldown && !isWorker(bestVictim) && !skipFillerHeal) {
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

    int effectiveEvacCutoff = (bestVictim && isSkeletonCreature(bestVictim))
                              ? std::max(evacCutoff, 35)
                              : (skipFillerHeal ? std::max(evacCutoff, 22) : evacCutoff);
    if (bestVictimHp > effectiveEvacCutoff) {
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
              "from=%s to=%s(%u,%u)%s",
              cp->cplayer->f0_tagId, tick, bestVictim->f0_tagId, (int) bestVictim->level,
              bestVictimHp, bestRoomName, destLabel, (unsigned) destX, (unsigned) destY,
              skipFillerHeal ? " [e7-heal-skip-filler]" : "");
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
            if (c->creatureData && !isWorker(c) && isUnconsciousBody(c)) {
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
    // v29.0 A6-4: Count ONLY genuinely ready-to-drop Lv4+ Teleport Imps (healthy, off-CD, outside hotPoints)!
    for (dk2::CCreature *icT : safeOwnedCreatures(cp->cplayer)) {
        if (!icT || !isWorker(icT) || icT->f3C_health <= 0 || icT->level < 4) continue;
        if (icT->carryingId != 0 || icT->draggingId != 0 || icT->isInBattleFlag != 0) continue;
        if (cp->cplayer->hasThingInHand(icT->f0_tagId)) continue;
        if ((icT->stateFlags & 0x00200001u) != 0 || isUnconsciousBody(icT)
            || icT->cstate.currentStateId == 51 || icT->cstate.currentStateId == 52
            || icT->cstate.currentStateId == 193) continue;
        if (creatureHealthPercent(icT) < 55) continue;
        if (wasRecentlyImpMoved(*tactics, icT->f0_tagId, tick, 30)) continue;
        if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, icT->f0_tagId, tick, 150u)) continue;
        if (hotCount > 0 && isNearAnyHotPoint(icT, hotPoints, hotCount, 2)) continue;
        if (isImpOnRecentArray(tactics->rescueImpCooldowns, 16, icT->f0_tagId, tick, 135u)
            || isImpOnRecentArray(tactics->prisonerImpCooldowns, 16, icT->f0_tagId, tick, 135u)) continue;
        ++lv4TeleportImps;
    }
    bool impPoolHealthy = (totalLivingImps >= 2);

    struct UnconsciousTarget {
        dk2::CCreature *creature = nullptr;
        uint16_t tileX = 0;
        uint16_t tileY = 0;
        int level = 1;
        int health = 0;
        int rawPwr = 0;
        bool inCombatWindow = false;
        bool needsLv4Imp = false;
        bool strictExactDrop = false;
        int enemiesNear = 0;
        int alliesCovering = 0;
    };
    std::vector<UnconsciousTarget> targets;
    std::vector<dk2::CCreature *> freeImps;

    int rescueCd = std::min(35, unconsciousRescueCooldownTicks());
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
                && !isUnconsciousBody(c)) {
                freeImps.push_back(c);
            }
            continue;
        }

        if (!isUnconsciousBody(c)) continue;
        // v15.0 Phase 3C (verified from live 0xD8 stateFlags=0x10280022):
        // bit 0x00200000 is the Unconscious flag itself (always set on 0xD8!), while
        // bit 0x00000001 is CreatureDying (Safety Contract #1: MUST keep!). Use hasThingInHand for InHand.
        if (c->beingDragged != 0 || (c->stateFlags & 0x00000001u) != 0
            || cp->cplayer->hasThingInHand(c->f0_tagId)) {
            continue;
        }
        uint32_t bodyRetryCd = std::max<uint32_t>((uint32_t) rescueCd,
                                                  getBodyRetryCooldownTicks(*tactics, c->f0_tagId, tick));
        // v29.0 A16-19: On cleared/quiet floor with an urgent 0xD8 body (< 180t remaining), cap retry CD at 55u
        // so a distracted/scared first Imp NEVER lets a Lv6 Warlock expire on our own floor!
        if (c->f3C_health > 0 && c->f3C_health < 180) {
            uint16_t qx = (uint16_t) (c->f16_pos.x >> 12), qy = (uint16_t) (c->f16_pos.y >> 12);
            if (!visGridPtr || countFairEnemyCombatNearTile(cp, *visGridPtr, visW, visH, (int) qx, (int) qy, 5) <= 1) {
                bodyRetryCd = std::min<uint32_t>(bodyRetryCd, 55u);
            }
        }
        if (wasTagOnCooldown(tactics->rescueTargetCooldowns,
                             (int) (sizeof(tactics->rescueTargetCooldowns) / sizeof(tactics->rescueTargetCooldowns[0])),
                             c->f0_tagId, tick, bodyRetryCd)) {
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
        int bodyTimerTicks = c->f3C_health;
        if (bodyTimerTicks <= 0) continue;
        // v29.0 A6-4: In 0xD8/0xD9, raw c->f3C_health is the remaining countdown ticks (240->0)!
        // Skip hopeless <35t bodies unless we have a ready Lv4+ Teleport Imp able to drop directly on (tx,ty)!
        bool tightTimerNeedsLv4 = (bodyTimerTicks < 35);
        if (tightTimerNeedsLv4 && (!onOwnTile || lv4TeleportImps == 0)) continue;

        int unitRawPwr = rawPower1v1(c->typeId, (int) c->level);
        bool valuableAlly = ((int) c->level >= 3 || unitRawPwr >= 1500
                             || c->typeId == 22u || c->typeId == 5u || c->typeId == 4u
                             || c->typeId == 3u || c->typeId == 8u || c->typeId == 23u || c->typeId >= 32u);
        bool needLv4Here = tightTimerNeedsLv4;
        bool strictExactHere = tightTimerNeedsLv4;
        if (inDigDanger || nearHot || enemiesNear > 0 || enRanged6 >= 2) {
            if (onOwnTile && enemiesNear == 0 && enRanged6 == 0) {
                // Cleared own floor: ALWAYS rescue peacefully regardless of stale digDangerZone / hotPoint!
            } else {
                if (!combatRescueAllowed || !impPoolHealthy || !visGridPtr) {
                    continue;
                }
                for (dk2::CCreature *ally : safeOwnedCreatures(cp->cplayer)) {
                    if (!isLivingCombatCreature(ally) || ally == c) continue;
                    if (isUnconsciousBody(ally) || creatureHealthPercent(ally) < 35) continue;
                    if (isNearTile(ally, tx, ty, 5)) ++alliesCovering;
                }
                int enR0 = countFairEnemyCombatNearTile(cp, *visGridPtr, visW, visH, (int) tx, (int) ty, 0);
                int enR1 = countFairEnemyCombatNearTile(cp, *visGridPtr, visW, visH, (int) tx, (int) ty, 1);
                if (enR0 > 0) continue;
                int effThreat = std::max(enemiesNear, enRanged6);
                if (!onOwnTile) {
                    if (enR1 > 0 || inDigDanger || (effThreat > 0 && alliesCovering < effThreat + 1)) {
                        continue;
                    }
                    if (totalLivingImps <= 5) {
                        if (lv4TeleportImps == 0) continue;
                        needLv4Here = true;
                    }
                } else {
                    // v29.0 A6-4 + A12-7: Strict anti-suicide thresholds on own floor (kills 742x rescue->imp-save!)
                    // Walking Lv1-3 Imps forbidden at enemiesNear >= 3 (or >= 1 for Lv<=2 ally);
                    // Lv4+ Teleport Imps forbidden at enemiesNear >= 4 (except VIP lvl>=5 || rawPwr>=2500 with enR1==0)!
                    bool vipRescue = ((int) c->level >= 5 || unitRawPwr >= 2500);
                    if (enemiesNear >= 4 && !(vipRescue && enR1 == 0 && lv4TeleportImps > 0)) {
                        continue;
                    }
                    if (enemiesNear >= 4 || totalLivingImps <= 5
                        || enemiesNear >= 3
                        || ((int) c->level <= 2 && enemiesNear >= 1)
                        || (enR1 > 1 && alliesCovering < 2)
                        || (!valuableAlly && effThreat > alliesCovering)) {
                        if (lv4TeleportImps == 0) continue;
                        needLv4Here = true;
                    } else if (effThreat > 0) {
                        strictExactHere = true;  // Combat walking Imp must land directly on (tx,ty) — no r=1..8 trek!
                    }
                }
            }
        }
        // v29.0 A16-19: On own floor with <= 1 enemy nearby, drop the rescue Imp strictly on the exact (tx,ty)
        // tile of the 0xD8 body so DK2 immediately triggers Rescue instead of Claiming an adjacent tile!
        if (onOwnTile && enemiesNear <= 1) {
            strictExactHere = true;
        }

        UnconsciousTarget tgt;
        tgt.creature = c;
        tgt.tileX = tx;
        tgt.tileY = ty;
        tgt.level = (int) c->level;
        tgt.health = bodyTimerTicks;
        tgt.rawPwr = unitRawPwr;
        tgt.inCombatWindow = nearHot;
        tgt.needsLv4Imp = needLv4Here;
        tgt.strictExactDrop = strictExactHere;
        tgt.enemiesNear = enemiesNear;
        tgt.alliesCovering = alliesCovering;
        targets.push_back(tgt);
    }

    if (targets.empty() || freeImps.empty()) return tendancySpeedLeft;

    // v29.0 A6-4: Prioritize urgent VIP bodies (f3C_health <= 120 & rawPwr >= 1500) before fresh low-value bodies!
    std::sort(targets.begin(), targets.end(),
              [](const UnconsciousTarget &a, const UnconsciousTarget &b) {
                  int sa = a.rawPwr + a.level * 300 + ((a.health <= 120) ? 4000 : 0) + (240 - std::min(240, a.health)) * 12;
                  int sb = b.rawPwr + b.level * 300 + ((b.health <= 120) ? 4000 : 0) + (240 - std::min(240, b.health)) * 12;
                  return sa > sb;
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
            if (!isWorker(c) || c->f3C_health <= 0 || isUnconsciousBody(c)) continue;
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
            if (tgt.needsLv4Imp && imp->level < 4) continue;
            // v28.0 Phase F8 (#34) + v29.0 A11-7: Match imp-emergency-save shield (hp>=70 Lv1-3, >=55 Lv4+) & cross-check all Imp CDs!
            int minRescueImpHp = (imp->level >= 4) ? 55 : 70;
            if (creatureHealthPercent(imp) < minRescueImpHp) continue;
            if (wasRecentlyImpMoved(*tactics, imp->f0_tagId, tick, 30)) continue;
            if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, imp->f0_tagId, tick, 150u)) continue;
            // v29.0 A10-3: Skip Imps still in drop-stun (never block fresh CreateImp with lastDroppedCounter==0!)
            if (imp->cstate.currentStateId == 0x4C
                || (imp->lastDroppedCounter < 35u && wasRecentlyImpMoved(*tactics, imp->f0_tagId, tick, 40))) {
                continue;
            }
            if (isImpOnRecentArray(tactics->rescueImpCooldowns, 16, imp->f0_tagId, tick, 135u)
                || isImpOnRecentArray(tactics->prisonerImpCooldowns, 16, imp->f0_tagId, tick, 135u)) {
                continue;
            }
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
        } else if (tgt.strictExactDrop) {
            continue;
        } else {
            // v29.0 A10-12 + v31.0 IMP-4: Verify real walkable path <= 8 steps AND among equal-walkDist own
            // fallback tiles, prefer cells with 0 visible enemy 4-neighbors (strictly visGrid-only!).
            const uint8_t *rWalk = computeLocalWalkDist(cp, *tactics, (int) tgt.tileX, (int) tgt.tileY, 8);
            int visWImp = 0, visHImp = 0;
            const std::vector<uint8_t> &visImp = getFairVisibilityGrid(cp, *tactics, 3, 5, visWImp, visHImp);
            uint16_t myTagR = cp->cplayer->f0_tagId;
            uint8_t bestWd = 255u;
            int bestEnAdj = 99;
            int bestDistSq = INT32_MAX;
            bool foundFallbackR = false;
            constexpr int kR4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (int dy = -8; dy <= 8; ++dy) {
                int cy = (int) tgt.tileY + dy;
                for (int dx = -8; dx <= 8; ++dx) {
                    int cx = (int) tgt.tileX + dx;
                    if (!cp->world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) continue;
                    uint8_t wd = sampleLocalWalkDist(rWalk, (int) tgt.tileX, (int) tgt.tileY, cx, cy);
                    if (wd > 8u || wd > bestWd) continue;
                    if (!dk2::checkPlayerAllowToDrop(cp->world, myTagR, (dk2::CThing *) bestImp, cx, cy)) continue;
                    // v30.0 Wave E14-5b (100% Fair visGrid-only): On any fallback tile (cx != tgt.tileX || cy != tgt.tileY),
                    // forbid dropping an Imp within r <= 3 of visible enemy combat creatures!
                    if ((cx != (int) tgt.tileX || cy != (int) tgt.tileY)
                        && countFairEnemyCombatNearTile(cp, visImp, visWImp, visHImp, cx, cy, 3) > 0) {
                        if (tactics->lastE14HaulShieldLogTick == 0u || tick < tactics->lastE14HaulShieldLogTick
                            || (tick - tactics->lastE14HaulShieldLogTick) >= 240u) {
                            tactics->lastE14HaulShieldLogTick = tick;
                            aiLog("[smart_ai] e14-haul-shield: player=%d tick=%u src=rescue-fallback tile=(%d,%d) blocked-enR3 [e14-haul-shield]",
                                  (int) myTagR, tick, cx, cy);
                        }
                        continue;
                    }
                    int enAdj = 0;
                    for (int d = 0; d < 4; ++d) {
                        int nx = cx + kR4[d][0], ny = cy + kR4[d][1];
                        if (!isGridCellVisible(visImp, visWImp, visHImp, nx, ny)) continue;
                        dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                        if (!nme) continue;
                        uint16_t ow = (uint16_t) (nme->_playerIdFFF & 0x0FFFu);
                        if (ow != 0u && ow != myTagR && ow != dk2::g_neutralPlayerId && isHostileKeeperId(cp, ow)) {
                            ++enAdj;
                        }
                    }
                    int dSq = dx * dx + dy * dy;
                    if (wd < bestWd || (wd == bestWd && (enAdj < bestEnAdj || (enAdj == bestEnAdj && dSq < bestDistSq)))) {
                        bestWd = wd;
                        bestEnAdj = enAdj;
                        bestDistSq = dSq;
                        dropX = (uint16_t) cx;
                        dropY = (uint16_t) cy;
                        foundFallbackR = true;
                    }
                }
            }
            if (!foundFallbackR) continue;
        }

        bool moved = safeMoveCreatureToTile(cp, bestImp, dropX, dropY, "unconscious-rescue");
        recordTagCooldown(tactics->rescueTargetCooldowns,
                          (int) (sizeof(tactics->rescueTargetCooldowns) / sizeof(tactics->rescueTargetCooldowns[0])),
                          tactics->rescueTargetCooldownNext,
                          tgt.creature->f0_tagId, tick, moved);
        recordBodyRetryAttempt(*tactics, tgt.creature->f0_tagId, tick);
        // v28.0 Phase F10: Use evicting recordImpOnRecentArray (16 slots!) so late-game Imps (>16 rescues)
        // are NEVER silently dropped from the 90t imp-emergency-save shield!
        recordImpOnRecentArray(tactics->rescueImpCooldowns, 16, bestImp->f0_tagId, tick, moved);
        if (moved) {
            rememberImpMove(*tactics, bestImp->f0_tagId, tick, true, 120);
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
            // v28.0 Phase F9 (#42) + v29.0 A10-5: Keep combat floor up to 7 Imps at >=12k mana (kills 82.4% imp-starve deaths!)
            int combatFloorCap = (cp->cplayer->mana >= 12000 && !heartInDanger) ? 7 : 5;
            minFloor = std::min(minFloor, combatFloorCap);
        }
        int currentImps = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
        const char *emDiscReason = nullptr;
        int emLosses300 = 0;
        bool emDiscAllowed = updateAndCheckImpManaDiscipline(cp, *tactics, tick, currentImps, true,
                                                             underCombatStress, emDiscReason, emLosses300);
        // v17.1 + v26.0 + v29.0 A6-9 + A10-5 + A16-17 + A16-52 + A16-97 + v31.0 Wave E12-5:
        //  - Require mana >= 12000 for emergency-imp whenever currentImps >= 4!
        //  - Block emergency-imp during active CTA meatgrinder (emLosses300 >= 2 && CTA) at currentImps >= 4!
        bool emCtaLossBrake = (emLosses300 >= 2 && (cp->flags & MCPF_CallToArmsInUse) != 0 && currentImps >= 4);
        bool emLowManaBrake = (currentImps >= 4 && cp->cplayer->mana < 12000);
        bool peaceImpRecover = (!fighting && !heartInDanger && currentImps <= 4
                                && cp->cplayer->mana >= (currentImps >= 4 ? 12000 : 8000));
        bool combat5ImpHold = (!heartInDanger && !emCtaLossBrake && emLosses300 >= 2 && emLosses300 <= 4
                               && currentImps < 5 && cp->cplayer->mana >= 25000
                               && !isHornyManaBankingActive(cp, tactics, tick));
        // v30.0 Wave E16-P1-6 + E16d-5: Safe 3-tier combat CreateImp scale (5 @ 12k, 6 @ max(24k,35%),
        // 7 @ max(60k,45%) + recentSpawns300<3 + CD>=90u), preserving 2x Heal (manaAfter>=10k), losses300==0,
        // netMana>0 & !isHornyManaBankingActive (0 MANA-VAMPIRE!).
        int emRecentSpawns300 = 0;
        for (int si = 0; si < 8; ++si) {
            uint32_t st = tactics->impSpawnTicks[si];
            if (st != 0u && tick >= st && (tick - st) <= 300u) ++emRecentSpawns300;
        }
        int emImpCostE16d = std::max(1500, (int) cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(kSpellCreateImp));
        int emManaAfterE16d = cp->cplayer->mana - emImpCostE16d;
        uint32_t emLastImpTickE16d = tactics->impSpawnTicks[(tactics->impSpawnTickNext + 7u) & 7u];
        bool emTier7CdReady = (emLastImpTickE16d == 0u || tick < emLastImpTickE16d
                               || (tick - emLastImpTickE16d) >= 90u);
        bool emSafeCombatScale = (!heartInDanger && emLosses300 == 0
                                  && playerNetManaPerSecond(cp) > 0
                                  && !isHornyManaBankingActive(cp, tactics, tick)
                                  && emManaAfterE16d >= 10000);
        int emBypass12kCap = 7;
        if (fighting) {
            emBypass12kCap = 5;
            if (emSafeCombatScale) {
                int tier6Mana = std::max(24000, (int) ((int64_t) cp->cplayer->maxMana * 35 / 100));
                int tier7Mana = std::max(60000, (int) ((int64_t) cp->cplayer->maxMana * 45 / 100));
                if (cp->cplayer->mana >= tier7Mana && emRecentSpawns300 < 3 && emTier7CdReady) {
                    emBypass12kCap = 7;
                } else if (cp->cplayer->mana >= tier6Mana) {
                    emBypass12kCap = 6;
                }
            }
        }
        bool criticalZeroImp = !emCtaLossBrake && !emLowManaBrake
                               && ((currentImps <= 2 && cp->cplayer->mana >= 3000)
                                   || peaceImpRecover
                                   || combat5ImpHold
                                   || (!heartInDanger && emLosses300 < 2
                                       && ((currentImps < 4 && cp->cplayer->mana >= 5000)
                                           || (currentImps < emBypass12kCap && cp->cplayer->mana >= 12000)))
                                   || (!heartInDanger && emLosses300 >= 2
                                       && currentImps < 4 && cp->cplayer->mana >= 12000));
        int effMinFloor = criticalZeroImp
                          ? std::max(minFloor, (emLosses300 >= 2 && !peaceImpRecover) ? (combat5ImpHold ? 5 : 4) : emBypass12kCap)
                          : minFloor;
        int emImpTarget = std::min(effMinFloor, (int) cp->maximumImps);
        if (emImpTarget > 0 && currentImps < emImpTarget && !emCtaLossBrake && !emLowManaBrake
            && (!heartInDanger || criticalZeroImp)) {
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
                    // A10-5 + A11-18 + E16d-5: Keep 2x Heal (10k) bank for 6th/7th combat Imp!
                    int impReserve = criticalZeroImp
                                     ? (fighting ? ((currentImps <= 3) ? 0 : ((currentImps == 4) ? 1500 : 10000)) : 0)
                                     : spellMinMana();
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
                                      "tile=%u,%u fighting=%d cost=%d mana=%d->%d%s",
                                      cp->cplayer->f0_tagId, tick, currentImps, emImpTarget,
                                      (unsigned) tileX, (unsigned) tileY, (int) fighting,
                                      spellCost, manaBefore, cp->cplayer->mana,
                                      (fighting && criticalZeroImp && currentImps >= 5) ? " [e16d-imp-tier]" : "");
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

        // ====================================================================
        // v29.0 A16-32/33/34: Unified 4-Tier Peace Create Gold Converter (+ Mutiny-Only Combat Guard)
        // Replaces the two conflicting CreateGold blocks with ONE mathematically calibrated brain:
        //   Tier 0 (ROI=inf): Anti-Overcap (mana >= maxMana - cost - max(5k, netMana*10))
        //   Tier 1 (ROI=5-10x): Proactive Payday Solvency (scaled to exact deficit = wage + 2k - gold)
        //   Tier 2 (ROI=3-6x): Core Room Bootstrap (no Pit / Library<12 / Prison without Torture)
        //   Tier 3 (ROI=1.5-3x): NetMana Surplus Pump (respects exact hornyFloor=130k & paybackSec)
        //   Combat (fighting==1): STRICTLY mutiny at <1k gold with >=45k mana (leaves >=30k for 6x Heal!)
        // ====================================================================
        int curGold = cp->cplayer->money;
        int cgMaxMana = std::max(1, cp->cplayer->maxMana);
        int cgCurMana = cp->cplayer->mana;
        int cgCurManaPct = std::clamp((int) ((int64_t) cgCurMana * 100 / cgMaxMana), 0, 100);
        int cgArmyWage = tactics->totalArmyWage;
        int cgNetMana = playerNetManaPerSecond(cp);
        int estCost = cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(kSpellCreateGold);
        if (estCost <= 0) estCost = 15000;
        bool cgHornyReady = summonHorny() && (cp->cplayer->fun_4BAFA0(kSpellSummonHorny) == 3);
        bool cgEnemyPressure = (tactics->situation.observedEnemyContacts > 0 || tactics->situation.recentAttackCount > 0);
        bool hornyBankActiveCg = isHornyManaBankingActive(cp, tactics, tick);
        int hornyFloor = (cgHornyReady && cgEnemyPressure)
                         ? computeEffHornyMinMana(cp->cplayer)
                         : 0;
        int safePeaceFloor = cgEnemyPressure ? 45000 : 25000;
        int paybackSec = (cgNetMana > 0) ? (estCost / cgNetMana) : 999;
        int cgYield = 1000;  // Conservative Lv1 yield (Lv2 = 2000g gives extra safety margin)

        // v31.0 Wave E12-5: Prioritize CreateGold(13) before Payday when ticksToPayday <= 1200 && money < totalArmyWage
        // && mana >= 35000 && !heartInDanger && !isHornyManaBankingActive (prevents unpaid wage spirals!).
        bool paydayCgUrgent = (!hornyBankActiveCg && cgArmyWage > 0
                               && tactics->ticksToPayday > 0 && tactics->ticksToPayday <= 1200
                               && curGold < cgArmyWage && cgCurMana >= 35000);

        int cgTier = -1;
        int cgCd = createGoldCooldownTicks();
        int cgPostReserve = spellMinMana();
        const char *cgTierName = "none";

        if (!heartInDanger && tendancySpeedLeft > 0) {
            if (fighting) {
                // Combat: emergency mutiny guard OR imminent payday solvency with safe combat Heal reserve!
                if (curGold < 1000 && tactics->unhappyCount >= 2 && cgCurMana >= 45000) {
                    cgTier = 9;
                    cgCd = 90;
                    cgPostReserve = 30000;  // Keep 30k = 6x Heal!
                    cgTierName = "combat-mutiny";
                } else if (paydayCgUrgent) {
                    cgTier = 9;
                    cgCd = 90;
                    cgPostReserve = 20000;  // Keep 20k = 4x Heal during distant skirmish!
                    cgTierName = "[e12-payday-cg]";
                }
            } else {
                // Peacetime 4-Tier Optimizer!
                int overcapTrigger = cgMaxMana - estCost - std::max(5000, cgNetMana * 10);
                int goldCap0 = std::max(45000, cgArmyWage * 3);
                if (cgCurMana >= overcapTrigger && curGold < goldCap0) {
                    // Tier 0: Anti-Overcap (burns free excess regen even on Gem maps!)
                    cgTier = 0;
                    cgCd = 45;
                    cgPostReserve = std::max(spellMinMana(), overcapTrigger - estCost);
                    cgTierName = "anti-overcap";
                } else if (paydayCgUrgent) {
                    // Tier 1-E12: Urgent Payday Solvency (even if gemEconomyOnline briefly lags behind wage!)
                    cgTier = 1;
                    cgCd = (tactics->ticksToPayday <= 600) ? 45 : 60;
                    cgPostReserve = 15000;
                    cgTierName = "[e12-payday-cg]";
                } else if (!tactics->gemEconomyOnline) {
                    // Tier 1: Proactive Payday Solvency (exact deficit math!)
                    int deficit = std::max(0, cgArmyWage + 2000 - curGold);
                    int castsNeed = (deficit + cgYield - 1) / cgYield;
                    int leadWindow = std::min(2200, castsNeed * 180 + 400);
                    bool criticalMutinyPeace = (tactics->unhappyCount >= 3 && curGold < 2000 && cgCurMana >= estCost + 10000);
                    bool plannedPaydayTopUp = (deficit > 0 && cgArmyWage > 0
                                               && ((tactics->ticksToPayday > 0 && tactics->ticksToPayday <= leadWindow)
                                                   || (tactics->unhappyCount >= 2 && curGold < cgArmyWage))
                                               && cgCurMana >= estCost + 25000);
                    bool veinlessEmerg = (curGold < 1000 && cp->cplayer->statictics.goldMined == 0 && tick >= 900u
                                          && cgCurMana >= estCost + 15000);
                    if (criticalMutinyPeace || plannedPaydayTopUp || veinlessEmerg) {
                        cgTier = 1;
                        cgCd = (criticalMutinyPeace || veinlessEmerg || (tactics->ticksToPayday > 0 && tactics->ticksToPayday <= 600)) ? 45 : 90;
                        cgPostReserve = criticalMutinyPeace ? 10000 : (veinlessEmerg ? 15000 : 25000);
                        cgTierName = criticalMutinyPeace ? "peace-mutiny" : (veinlessEmerg ? "veinless" : "proactive-payday");
                    } else {
                        // Tier 2: Core Room Bootstrap (no Pit / cramped Library<12 / Prison without Torture)
                        RoomInventory cgCoreInv;
                        collectRoomInventory(cp, cgCoreInv);
                        bool needCoreGold = ((isCombatPitAvailableOnMap(cp) && cgCoreInv.combatPit.rooms == 0)
                                             || (cgCoreInv.library.slabs < 12)
                                             || (cgCoreInv.prison.used > 0 && cgCoreInv.torture.rooms == 0));
                        if (needCoreGold && curGold < 12000 && !hornyBankActiveCg
                            && (cgCurMana - estCost) >= safePeaceFloor
                            && (paybackSec <= 60 || cgCurMana >= 65000)) {
                            cgTier = 2;
                            cgCd = 60;
                            cgPostReserve = safePeaceFloor;
                            cgTierName = "core-room-boot";
                        } else if ((cp->flags & MCPF_CallToArmsInUse) == 0) {
                            // Tier 3: NetMana Surplus Pump (above safePeaceFloor / exact hornyFloor=130k!)
                            int targetGold = std::max(24000, cgArmyWage * 2);
                            if (curGold < targetGold) {
                                bool surplusOk = (hornyFloor > 0)
                                                 ? ((cgCurMana - estCost) >= hornyFloor)
                                                 : (!hornyBankActiveCg
                                                    && (cgCurMana - estCost) >= std::max(safePeaceFloor, 55000)
                                                    && (paybackSec <= 45 || cgCurMana >= 100000));
                                if (surplusOk) {
                                    cgTier = 3;
                                    cgCd = (cgNetMana >= 500) ? 60 : 90;
                                    cgPostReserve = (hornyFloor > 0) ? hornyFloor : std::max(safePeaceFloor, 55000);
                                    cgTierName = "surplus-pump";
                                }
                            }
                        }
                    }
                }
            }
        }
        if (cgTier >= 0) {
            bool emOffCooldown = !tactics->emergencyCreateGoldAttempted
                                 || tick < tactics->lastEmergencyCreateGoldTick
                                 || (int32_t) (tick - tactics->lastEmergencyCreateGoldTick) >= cgCd;
            bool peaceOffCooldown = !tactics->createGoldAttempted
                                    || tick < tactics->lastCreateGoldTick
                                    || (int32_t) (tick - tactics->lastCreateGoldTick) >= cgCd;
            if (emOffCooldown && peaceOffCooldown) {
                int spellCost = 0;
                const char *availReason = nullptr;
                if (canPlayerCastSpellNow(cp, kSpellCreateGold, cgPostReserve, spellCost, availReason)) {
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
                            aiLog("[smart_ai] smart-resource: %s player=%d tick=%u "
                                  "tile=%u,%u gold=%d wage=%d fighting=%d tier=%s cost=%d mana=%d->%d net=%d",
                                  fighting ? "emergency-create-gold" : "create-gold",
                                  cp->cplayer->f0_tagId, tick, (unsigned) tileX, (unsigned) tileY,
                                  curGold, cgArmyWage, (int) fighting, cgTierName,
                                  spellCost, manaBefore, cp->cplayer->mana, cgNetMana);
                            return tendancySpeedLeft;
                        }
                    } else if (shouldLogThrottled(tactics->emergencyResourceSkipLogged,
                                                  tactics->lastEmergencyResourceSkipLogTick, tick, 600u)) {
                        aiLog("[smart_ai] smart-resource: create-gold skip player=%d tick=%u "
                              "reason=no-valid-tile gold=%d",
                              cp->cplayer->f0_tagId, tick, curGold);
                    }
                } else if (availReason && strcmp(availReason, "not-researched") == 0) {
                    if (shouldLogThrottled(tactics->createGoldResearchLogSet,
                                           tactics->lastCreateGoldResearchLogTick, tick, 600u)) {
                        aiLog("[smart_ai] smart-resource: create-gold status player=%d tick=%u "
                              "reason=not-researched gold=%d mana=%d",
                              cp->cplayer->f0_tagId, tick, curGold, cp->cplayer->mana);
                    }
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
                if (isUnconsciousBody(c)) continue;
                if (c->turncoatTimer != 0 || c->chickenTimer != 0) continue;
                // v24.1: NEVER peace-heal our own captured creatures inside enemy Prison / TortureRoom!
                if (isHeldCaptiveByEnemy(cp->cplayer, c)) continue;
                // v30.0 Wave E8-3 (BIN CCreature.cpp:153): Never burn 5,000m PeaceHeal on freshly dropped 0x4C units!
                if (c->cstate.currentStateId == 0x4C) continue;
                // v30.0 Wave E6-1 (Model M1): Let units already inside own Lair/Hatchery heal for free unless near overcap (>=88%)!
                if (manaPct < 88 && isCreatureInOwnHealingRoom(cp->world, cp->cplayer->f0_tagId, c)) continue;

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

    // Priority 2: Unified into the 4-tier Peace/Combat Create Gold Converter above (v29.0 A16-32/33/34)
    // so there is strictly ONE single brain managing Create Gold without duplicate cooldown conflicts!
    (void) proactiveCashTopUp;
    (void) goldBelow;
    (void) gold;
    (void) urgentGoldTopUp;
    (void) proGoldConvert;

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
    bool elasticRetreat = tactics->postCtaWasElasticDisengage;
    // v28.0 Phase D2 (D2.2) + v29.0 A11-22: Allow elastic-disengage survivor extraction even while rear skirmish lingers!
    if (heartOnly && !heartUrgent) return tendancySpeedLeft;
    if (!heartUrgent && !elasticRetreat && hasRealCombatImpl(cp)) return tendancySpeedLeft;
    if (!heartUrgent && !elasticRetreat && (tactics->lastFightAnchorX > 0 || tactics->lastFightAnchorY > 0)) {
        int vWE = 0, vHE = 0;
        const std::vector<uint8_t> &vGE = getFairVisibilityGrid(cp, *tactics, 3, 5, vWE, vHE);
        if (countFairEnemyCombatNearTile(cp, vGE, vWE, vHE,
                                         (int) tactics->lastFightAnchorX, (int) tactics->lastFightAnchorY, 10) > 0) {
            return tendancySpeedLeft;
        }
    }

    // Honest human-pace APM: max 1-2 units every 4 ticks (0.2s)
    if (tactics->lastPostCtaRedistTick != 0u && tick >= tactics->lastPostCtaRedistTick
        && (tick - tactics->lastPostCtaRedistTick) < 4u) {
        return tendancySpeedLeft;
    }
    tactics->lastPostCtaRedistTick = tick;

    dk2::CRoom *anySafeLair = nullptr, *freeHatch = nullptr, *freeLib = nullptr;
    dk2::CRoom *freeWksp = nullptr, *freePit = nullptr, *freeTrain = nullptr;
    bool hasSafePit = false;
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
            if (rm->typeId == CRoom_typeId_CombatPit && rm->size >= 12u) {
                hasSafePit = true;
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
    dk2::CCreature *sameTickPitDrops[4] = {};
    int sameTickPitDropCount = 0;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (moved >= maxMoves || tendancySpeedLeft <= 0) break;
        if (!c || !isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
        if (c->isInBattleFlag != 0 || cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
        if ((c->creatureData->flags & 0x4000) != 0) continue;  // never Horny/special
        if ((c->stateFlags & 0x00208001u) != 0) continue;
        if (c->cstate.currentStateId == 0x4C || isUnconsciousBody(c)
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
        // v30.0 Wave E14-4a (Cross-Module Purity): Respect fresh hand drops (lastDroppedCounter < 50u),
        // combatMicroCooldowns (90u), and sniperDropImmunity (90u) -> eliminates defender/proxy/kite -> post-cta-redist!
        if (c->lastDroppedCounter < 50u
            || wasTagOnCooldown(tactics->combatMicroCooldowns, 64, c->f0_tagId, tick, 90u)
            || wasTagOnCooldown(tactics->sniperDropImmunity, c->f0_tagId, tick, 90u)) {
            if (tactics->lastE14XmodSyncLogTick == 0u || tick < tactics->lastE14XmodSyncLogTick
                || (tick - tactics->lastE14XmodSyncLogTick) >= 240u) {
                tactics->lastE14XmodSyncLogTick = tick;
                aiLog("[smart_ai] e14-xmod-sync: player=%d tick=%u src=post-cta-redist tag=%d dropAge=%u [e14-xmod-sync]",
                      (int) myTag, tick, (int) c->f0_tagId, (unsigned) c->lastDroppedCounter);
            }
            continue;
        }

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
                // v28.0 Phase D (D4) + v30.0 Wave E17-3: Lower post-combat CombatPit re-entry floor for Lv1-3
                // from 80% -> 72% when Heal is researched & mana >= 45% (and do NOT impose 240u arenaRotateCooldowns!).
                bool hasHeal45Post = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3
                                      && cp->cplayer->maxMana > 0
                                      && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 45);
                int postPitMinHp = (c->level <= 3 && hasHeal45Post) ? 72 : 80;
                bool canPit = (!elasticRetreat && hpPct >= postPitMinHp && freePit
                               && (!isSkeletonCreature(c) || canSkeletonEnterCombatPit(cp, tactics, c))
                               && (!isVampireCreature(c) || c->level >= 4)
                               && (int) c->level < std::min(8, arenaMaxLevel()));
                if (canPit) {
                    // v29.0 A16-119 + v30.0 Wave E4a-5 (S6-05): NEVER solo-drop into an empty Pit (mCnt + rCnt == 0),
                    // and validate against BOTH existing occupants AND sameTickPitDrops via SSOT!
                    int mCnt = 0, rCnt = 0;
                    inspectRoomRoles(cp, freePit, mCnt, rCnt, nullptr, nullptr);
                    DropRole cr = creatureDropRole(c);
                    if (mCnt + rCnt == 0) {
                        canPit = false;
                    }
                    if (canPit && arenaSeparateRoles()
                        && ((cr == DropRole::Melee && rCnt > 0)
                            || (cr == DropRole::RangedOrMagic && mCnt > 0))) {
                        canPit = false;
                    }
                    if (canPit) {
                        for (dk2::CCreature *pc : safeOwnedCreatures(cp->cplayer)) {
                            if (!isActiveOrFreshPitOccupant(cp, pc, freePit)) continue;
                            if (!areCombatPitBuddiesCompatible(c, pc, true)) {
                                canPit = false;
                                break;
                            }
                        }
                    }
                    if (canPit) {
                        for (int si = 0; si < sameTickPitDropCount; ++si) {
                            if ((arenaSeparateRoles() && creatureDropRole(sameTickPitDrops[si]) != cr)
                                || !areCombatPitBuddiesCompatible(c, sameTickPitDrops[si], true)) {
                                canPit = false;
                                break;
                            }
                        }
                    }
                }
                bool trainOnlyUndead = (isSkeletonCreature(c) && !canSkeletonEnterCombatPit(cp, tactics, c))
                                       || (isVampireCreature(c) && c->level < 4);
                if (canPit) {
                    dest = freePit;
                    destName = "CombatPit";
                    isPitDrop = true;
                } else if (freeTrain && canPaidTrain && c->level < 4
                           && (!hasSafePit || trainOnlyUndead)) {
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
                if (sameTickPitDropCount < 4) sameTickPitDrops[sameTickPitDropCount++] = c;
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

