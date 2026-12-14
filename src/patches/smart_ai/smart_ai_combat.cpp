#include "smart_ai_internal.h"

using namespace patch::smart_ai::detail;

namespace patch::smart_ai::detail {


    const char *keeperSpellName(int spellId) {
        switch (spellId) {
        case kSpellSightOfEvil: return "SightOfEvil";
        case kSpellPossession: return "Possession";
        case kSpellCallToArms: return "CallToArms";
        case kSpellCreateImp: return "CreateImp";
        case kSpellSummonHorny: return "SummonHorny";
        case kSpellThunderbolt: return "Thunderbolt";
        case kSpellTurncoat: return "Turncoat";
        case kSpellTremor: return "Tremor";
        case kSpellInferno: return "Inferno";
        case kSpellHeal: return "Heal";
        case kSpellChicken: return "Chicken";
        case kSpellCreateGold: return "CreateGold";
        case kSpellOneShotReaper: return "OneShotReaper";
        default: return "CustomSpell";
        }
    }

    const char *doorTypeName(int doorType) {
        switch (doorType) {
        case 1: return "Wooden";
        case 2: return "Steel";
        case 3: return "Braced";
        case 4: return "Magic";
        case 5: return "Secret";
        case 6: return "Barricade";
        case 7: return "HeroBarricade";
        case 8: return "HeroPortcullis";
        default: return "Door";
        }
    }

    const char *trapTypeName(int trapType) {
        switch (trapType) {
        case 1: return "Gas";
        case 2: return "Boulder";
        case 3: return "Sentry";
        case 4: return "Alarm";
        case 5: return "Fireburst";
        case 6: return "Lightning";
        case 7: return "Freeze";
        case 8: return "Fear";
        case 9: return "Trigger";
        case 10: return "Spike";
        case 11: return "GuardPost";
        case 16: return "JackInBox";
        default: return "Trap";
        }
    }

    const char *chokeRoleName(uint8_t role) {
        switch (role) {
        case 1: return "MainHeartApproach";
        case 2: return "CriticalRoomGuard";
        case 3: return "NarrowBottleneck";
        case 4: return "OpenFireZone";
        case 0:
        default: return "FlankPath";
        }
    }

    const char *styleBiasName(PlayerTactics::StyleBias b) {
        switch (b) {
        case PlayerTactics::StyleBias::Aggressive: return "Aggressive";
        case PlayerTactics::StyleBias::Fortress: return "Fortress";
        case PlayerTactics::StyleBias::Arcane: return "Arcane";
        case PlayerTactics::StyleBias::Opportunist: return "Opportunist";
        case PlayerTactics::StyleBias::Measured:
        default: return "Measured";
        }
    }

    const char *tacticalPatternName(PlayerTactics::TacticalPattern p) {
        switch (p) {
        case PlayerTactics::TacticalPattern::ActivePressure: return "ActivePressure";
        case PlayerTactics::TacticalPattern::FlankRecon: return "FlankRecon";
        case PlayerTactics::TacticalPattern::RegroupRecover: return "RegroupRecover";
        case PlayerTactics::TacticalPattern::ResourcePush: return "ResourcePush";
        case PlayerTactics::TacticalPattern::ChokeControl:
        default: return "ChokeControl";
        }
    }

    bool shouldLogThrottled(bool &loggedFlag, uint32_t &lastTick, uint32_t tick, uint32_t cooldown) {
        if (!loggedFlag || tick < lastTick || (int32_t) (tick - lastTick) >= (int32_t) cooldown) {
            loggedFlag = true;
            lastTick = tick;
            return true;
        }
        return false;
    }

    bool isValidCreatureTag(uint16_t tag) {
        return tag != 0 && tag < 4096 && dk2::sceneObjectsPresent[tag] != 0
               && dk2::sceneObjects[tag] != nullptr;
    }

    int combatDistSqQ12(const dk2::CCreature *a, const dk2::CCreature *b) {
        if (!a || !b) return 0x7FFFFFFF;
        int64_t dx = std::abs((int64_t) a->f16_pos.x - (int64_t) b->f16_pos.x);
        int64_t dy = std::abs((int64_t) a->f16_pos.y - (int64_t) b->f16_pos.y);
        int64_t sqX = (dx * dx) >> 12;
        int64_t sqY = (dy * dy) >> 12;
        return (int) std::min<int64_t>(sqX + sqY, INT32_MAX);
    }

    bool playerHasHornedReaper(dk2::CPlayer *player) {
        if (!player) return false;
        for (dk2::CCreature *creature : safeOwnedCreatures(player)) {
            if (creature->f3C_health <= 0 || !creature->creatureData) continue;
            if ((creature->creatureData->flags & 0x4000) != 0) return true;
        }
        return false;
    }

    dk2::MyKeeperSpellDataObj *getKeeperSpellData(dk2::CWorld *world, int spellId) {
        if (!world || spellId <= 0) return nullptr;
        int maxSpells = world->v_getAvailableSpellCount();
        if (spellId > maxSpells) return nullptr;
        return (dk2::MyKeeperSpellDataObj *) (uintptr_t) world->v_fun_50DD60((uint8_t) spellId);
    }

    bool canPlayerCastSpellNow(dk2::MyComputerPlayer *cp, int spellId, int minReserve,
                               int &outCost, const char *&outFailReason) {
        outCost = 0;
        outFailReason = "unknown";
        if (!cp || !cp->cplayer || !cp->world) {
            outFailReason = "invalid-state";
            return false;
        }
        if (spellId <= 0 || spellId > cp->world->v_getAvailableSpellCount()) {
            outFailReason = "out-of-range";
            return false;
        }
        if (cp->cplayer->fun_4BAFA0((uint8_t) spellId) != 3) {
            outFailReason = "not-researched";
            return false;
        }
        if (cp->cplayer->sub_4BE390(spellId) != 0) {
            outFailReason = "engine-recharge";
            return false;
        }
        int cost = cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(spellId);
        outCost = cost;
        if (!cp->cplayer->fun_4C1740(cost)) {
            outFailReason = "insufficient-mana";
            return false;
        }
        if (minReserve > 0 && cp->cplayer->mana - cost < minReserve) {
            outFailReason = "mana-reserve";
            return false;
        }
        outFailReason = "ok";
        return true;
    }

    bool invokeThingTargetSpell(dk2::MyComputerPlayer *cp, int spellId, uint16_t targetTagId) {
        if (!cp || !cp->cplayer || !targetTagId) return false;
        int expectedCost = cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(spellId);
        int manaBefore = cp->cplayer->mana;
        int manaLossBefore = cp->cplayer->oneShotManaLoss;
        // CPlayer::sub_4BBF90 (004BBF90) unconditionally returns 0 (xor eax, eax at 004BC275)
        // even after spawning the shot and deducting mana (004BC1F6..004BC210).
        cp->cplayer->sub_4BBF90(spellId, targetTagId, 0);
        if (expectedCost > 0) {
            return cp->cplayer->mana < manaBefore || cp->cplayer->oneShotManaLoss != manaLossBefore;
        }
        return cp->cplayer->sub_4BE390(spellId) != 0;
    }

    bool castSpellAtTargetCreature(dk2::MyComputerPlayer *cp, int spellId,
                                   const dk2::CCreature *target,
                                   const char *&outMode, const char *&outFailReason) {
        outMode = "unknown";
        outFailReason = "unknown";
        if (!cp || !cp->cplayer || !cp->world || !target || !target->f0_tagId) {
            outFailReason = "invalid-target";
            return false;
        }
        int isThingTarget = cp->world->v_fun_5177B0(spellId);
        if (isThingTarget) {
            outMode = "thing";
            if (!cp->cplayer->sub_4BBA40(spellId, target->f0_tagId, 0)) {
                outFailReason = "sub_4BBA40-rejected";
                return false;
            }
            if (!invokeThingTargetSpell(cp, spellId, target->f0_tagId)) {
                outFailReason = "sub_4BBF90-failed";
                return false;
            }
            invalidateTickCaches(cp);
            return true;
        }
        outMode = "pos";
        dk2::Vec3i pos = target->f16_pos;
        if (!cp->cplayer->sub_4BB8A0(spellId, (int) (uintptr_t) &pos, 0)) {
            outFailReason = "sub_4BB8A0-rejected";
            return false;
        }
        if (!cp->cplayer->fun_4BBD30(spellId, &pos, nullptr)) {
            outFailReason = "fun_4BBD30-failed";
            return false;
        }
        invalidateTickCaches(cp);
        return true;
    }


    bool isValidRoomTag(uint16_t tag) {
        return tag != 0 && tag < 4096 && dk2::sceneObjectsPresent[tag] != 0
               && dk2::sceneObjects[tag] != nullptr;
    }

    int getTortureHealCount(const PlayerTactics &tactics, uint16_t tag) {
        if (!tag) return 0;
        int count = std::clamp(tactics.tortureHealedCount, 0, 64);
        for (int i = 0; i < count; ++i) {
            if (tactics.tortureHealedTags[i] == tag) return (int) tactics.tortureHealCounts[i];
        }
        return 0;
    }

    bool hasTortureHealedTag(const PlayerTactics &tactics, uint16_t tag) {
        return getTortureHealCount(tactics, tag) > 0;
    }

    void markTortureHealedTag(PlayerTactics &tactics, uint16_t tag) {
        if (!tag) return;
        int count = std::clamp(tactics.tortureHealedCount, 0, 64);
        for (int i = 0; i < count; ++i) {
            if (tactics.tortureHealedTags[i] == tag) {
                if (tactics.tortureHealCounts[i] < 250u) ++tactics.tortureHealCounts[i];
                return;
            }
        }
        if (tactics.tortureHealedCount < 64) {
            int idx = tactics.tortureHealedCount++;
            tactics.tortureHealedTags[idx] = tag;
            tactics.tortureHealCounts[idx] = 1u;
            return;
        }
        for (int i = 1; i < 64; ++i) {
            tactics.tortureHealedTags[i - 1] = tactics.tortureHealedTags[i];
            tactics.tortureHealCounts[i - 1] = tactics.tortureHealCounts[i];
        }
        tactics.tortureHealedTags[63] = tag;
        tactics.tortureHealCounts[63] = 1u;
    }

    bool findFreeTortureSlab(dk2::CWorld *world, dk2::CRoom *tortureRoom,
                             dk2::Vec3i &outPos, uint8_t &outTileX, uint8_t &outTileY) {
        if (!world || !tortureRoom) return false;
        dk2::Pos2ub loc = tortureRoom->firstSlab;
        for (int steps = 0; steps < 256 && (loc.x || loc.y); ++steps) {
            if (!world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
            dk2::MyMapElement *mapElem = world->v_getMapElem(loc.x, loc.y);
            if (!mapElem) break;
            dk2::Pos2ub nextLoc = mapElem->nextSlab;
            if ((mapElem->_roomIdFFF & 0x0FFF) == tortureRoom->f0_tagId) {
                uint8_t dummyDir = 0;
                bool hasDevice = (mapElem->sub_454110() != 0)
                                 || (mapElem->sub_454230(&dummyDir) != 0);
                if (hasDevice) {
                    bool occupied = false;
                    uint16_t objTag = mapElem->sceneObjIdx;
                    // v26.0: mapElem->sceneObjIdx is a mixed CThing chain (torture rack CObject fE_type==2 +
                    // creatures fE_type==0 + objects)! Walk ALL valid sceneObjects instead of aborting on the rack!
                    for (int objSteps = 0; objSteps < 64 && objTag > 0u && objTag < 4096u
                                           && dk2::sceneObjectsPresent[objTag]; ++objSteps) {
                        dk2::CThing *thing = (dk2::CThing *) dk2::sceneObjects[objTag];
                        if (!thing) break;
                        if (thing->fE_type == 0) {
                            dk2::CCreature *creature = (dk2::CCreature *) thing;
                            if (creature->f3C_health > 0 && creature->fun_485210() != 0) {
                                occupied = true;
                                break;
                            }
                        }
                        if (thing->f8_mapWhoNodeY == objTag) break;
                        objTag = thing->f8_mapWhoNodeY;
                    }
                    if (!occupied) {
                        outTileX = loc.x;
                        outTileY = loc.y;
                        outPos.x = ((int) loc.x << 12) + 2048;
                        outPos.y = ((int) loc.y << 12) + 2048;
                        outPos.z = 0;
                        return true;
                    }
                }
            }
            if (nextLoc.x == loc.x && nextLoc.y == loc.y) break;
            loc = nextLoc;
        }
        return false;
    }

    void updateRoomOwners(dk2::CWorld *world, uint32_t tick) {
        if (!world) return;
        if (g_aiState.roomOwnersScanned && tick >= g_aiState.lastRoomOwnerScanTick
            && (tick - g_aiState.lastRoomOwnerScanTick) < 15u) {
            return;
        }
        g_aiState.roomOwnersScanned = true;
        g_aiState.lastRoomOwnerScanTick = tick;

        for (RoomOwnerRecord &rec : g_aiState.roomOwners) {
            rec.seenInScan = false;
        }

        uint16_t roomTag = world->rooms.firstRoomId;
        for (int guard = 0; guard < 2048 && isValidRoomTag(roomTag); ++guard) {
            dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
            uint16_t nextTag = room->roomManagerNode.y;
            if (!room->destroyed && !room->beingDeleted && room->f0_tagId != 0) {
                RoomOwnerRecord *existing = nullptr;
                for (RoomOwnerRecord &rec : g_aiState.roomOwners) {
                    if (rec.roomTagId == room->f0_tagId) {
                        existing = &rec;
                        break;
                    }
                }
                if (existing) {
                    existing->seenInScan = true;
                    if (existing->typeId != room->typeId) {
                        existing->typeId = room->typeId;
                        existing->initialOwnerId = room->playerId;
                        existing->lastOwnerId = room->playerId;
                        existing->captured = false;
                        existing->capturedAtTick = 0;
                    } else if (room->playerId != existing->lastOwnerId) {
                        if (existing->lastOwnerId != 0 && room->playerId != 0) {
                            existing->captured = true;
                            existing->capturedAtTick = tick;
                        }
                        existing->lastOwnerId = room->playerId;
                    }
                } else {
                    RoomOwnerRecord rec;
                    rec.roomTagId = room->f0_tagId;
                    rec.typeId = room->typeId;
                    rec.initialOwnerId = room->playerId;
                    rec.lastOwnerId = room->playerId;
                    rec.captured = false;
                    rec.capturedAtTick = 0;
                    rec.seenInScan = true;
                    g_aiState.roomOwners.push_back(rec);
                }
            }
            if (nextTag == roomTag) break;
            roomTag = nextTag;
        }

        g_aiState.roomOwners.erase(
            std::remove_if(g_aiState.roomOwners.begin(), g_aiState.roomOwners.end(),
                           [](const RoomOwnerRecord &rec) { return !rec.seenInScan; }),
            g_aiState.roomOwners.end());
    }

    bool isRoomCapturedByPlayer(uint16_t roomTagId, uint16_t playerTagId) {
        if (!roomTagId || !playerTagId) return false;
        for (const RoomOwnerRecord &rec : g_aiState.roomOwners) {
            if (rec.roomTagId == roomTagId) {
                return rec.captured && rec.lastOwnerId == playerTagId
                       && rec.initialOwnerId != playerTagId;
            }
        }
        return false;
    }

    bool isProtectedRoomType(uint8_t typeId) {
        switch (typeId) {
        case CRoom_typeId_Treasury:
        case CRoom_typeId_Entrance:
        case CRoom_typeId_DungeonHeart:
        case CRoom_typeId_WoodenBridge:
        case CRoom_typeId__StoneBridge:
        case CRoom_typeId_HeroGateFrontEnd:
        case CRoom_typeId_MercenaryGate:
        case CRoom_typeId_HeroPortal:
            return true;
        default:
            return false;
        }
    }

}  // namespace patch::smart_ai::detail

bool patch::smart_ai::smartSpells() {
    return o_smart_spells.get();
}

int patch::smart_ai::spellCooldownTicks() {
    return std::clamp(o_spell_cooldown_ticks.get(), 0, 36000);
}

int patch::smart_ai::spellMinMana() {
    return std::clamp(o_spell_min_mana.get(), 0, 500000);
}

int patch::smart_ai::spellHealHpPercent() {
    return std::clamp(o_spell_heal_hp_percent.get(), 0, 95);
}

bool patch::smart_ai::spellAllowTurncoat() {
    return o_spell_allow_turncoat.get();
}

bool patch::smart_ai::spellAllowTremor() {
    return o_spell_allow_tremor.get();
}

bool patch::smart_ai::summonHorny() {
    return o_summon_horny.get();
}

int patch::smart_ai::summonHornyMinMana() {
    return std::clamp(o_summon_horny_min_mana.get(), 0, 1000000);
}

int patch::smart_ai::summonHornyCooldownTicks() {
    return std::clamp(o_summon_horny_cooldown_ticks.get(), 60, 36000);
}

int patch::smart_ai::summonHornyMinThreat() {
    return std::clamp(o_summon_horny_min_threat.get(), 0, 10000);
}

char patch::smart_ai::castSmartCombatSpells(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartSpells()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    bool siegeAlarm = smartSiegeDefense() && isSiegeCombatAlarmActive(cp);
    // v26.0 Wave 4H-C (#3): Unified emergencySpellMode + hoisted O(P) possessedIntruders scan BEFORE L446
    // so solo Possessed intruders & fight=0 Heart/threat sieges are NEVER dropped by early return!
    bool emergencySpellMode = siegeAlarm || tactics->situation.heartInDanger || hasActiveThreat(cp);
    dk2::CCreature *possessedIntruders[4] = {};
    int possessedIntruderCount = 0;
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && possessedIntruderCount < 4; ) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        pTag = other->nextIdx;
        if (other == cp->cplayer || other->status != 0) continue;
        if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
        uint16_t pCreTag = other->creaturePossessed;
        if (pCreTag > 0u && pCreTag < 4096u && dk2::sceneObjectsPresent[pCreTag]) {
            dk2::CCreature *pc = (dk2::CCreature *) dk2::sceneObjects[pCreTag];
            if (pc && pc->f3C_health > 0 && pc->creatureData && !isWorker(pc)
                && pc->turncoatTimer == 0 && pc->chickenTimer == 0
                && pc->beingDragged == 0 && (pc->stateFlags & 0x00200001u) == 0) {
                possessedIntruders[possessedIntruderCount++] = pc;
            }
        }
    }
    if ((cp->flags & MCPF_FightGoingOn) == 0 && !emergencySpellMode && possessedIntruderCount == 0) {
        return tendancySpeedLeft;
    }

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.smartSpellsInitLogged) {
        g_aiState.smartSpellsInitLogged = true;
        aiLog("[smart_ai] smart-spells enabled: def_503060=0x00503060, validateThing=0x004BBA40, "
              "castThing=0x004BBF90, validatePos=0x004BB8A0, castPos=0x004BBD30 | "
              "cooldown=%d ticks, minMana=%d, healHp=%d%%, turncoat=%d, tremor=%d",
              spellCooldownTicks(), spellMinMana(), spellHealHpPercent(),
              (int) spellAllowTurncoat(), (int) spellAllowTremor());
    }

    int cooldown = spellCooldownTicks();
    bool emergencyHealOnly = false;
    bool fastVipBoltAllowed = false;
    bool hornyManaBank = isHornyManaBankingActive(cp, tactics, tick);
    if (tactics->spellCastAttempted && cooldown > 0 && tick >= tactics->lastSpellCastTick
        && (int32_t) (tick - tactics->lastSpellCastTick) < cooldown) {
        int32_t sinceSpell = (int32_t) (tick - tactics->lastSpellCastTick);
        int curManaPct = (cp->cplayer->maxMana > 0)
                         ? (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) : 0;
        // v26.0 (#9/#10 + Wave 4H-A #57/#63): Human-tempo Burst-Heal (10t when mana>=20%, 15t when >=10%) &
        // Double-Thunderbolt VIP focus-burst at sinceSpell>=11 (strictly 1t AFTER Burst-Heal!), disabled while
        // Horny Mana-Banking is active, with >=38% mana gate (relaxed to >=25% for Possessed/HeartDanger)!
        int fastHealMinGap = (curManaPct >= 20) ? 10 : 15;
        bool allowFastHeal = smartHealFirstEconomy()
                             && sinceSpell >= fastHealMinGap
                             && curManaPct >= 10
                             && cp->cplayer->fun_4BAFA0(kSpellHeal) == 3;
        bool allowFastBolt = smartHealFirstEconomy()
                             && !hornyManaBank
                             && sinceSpell >= 11
                             && (curManaPct >= 25 || tactics->situation.heartInDanger)
                             && cp->cplayer->fun_4BAFA0(kSpellThunderbolt) == 3;
        if (!allowFastHeal && !allowFastBolt) {
            return tendancySpeedLeft;
        }
        emergencyHealOnly = true;
        fastVipBoltAllowed = allowFastBolt;
    }

    // Gather fighting friendly anchors and enemy player pointers without mutating lists.
    dk2::CCreature *anchors[16];
    int anchorCount = 0;
    dk2::CPlayer *enemyPlayers[8];
    int enemyPlayerCount = 0;

    for (dk2::CCreature *creature : safeOwnedCreatures(cp->cplayer)) {
        if (creature->f3C_health <= 0 || !creature->creatureData) continue;
        if (creature->cstate.fun_478050() != 22) continue;
        if (isCreatureInCombatPit(creature)) continue;

        uint16_t targetTag = creature->fight.attacking;
        if (isValidCreatureTag(targetTag)) {
            dk2::CCreature *sparringTarget = (dk2::CCreature *) dk2::sceneObjects[targetTag];
            if (sparringTarget && sparringTarget->f26_pPlayer_owner == cp->cplayer) {
                continue;
            }
        }

        if (anchorCount < (int) (sizeof(anchors) / sizeof(anchors[0]))) {
            anchors[anchorCount++] = creature;
        }

        if (!isValidCreatureTag(targetTag)) continue;
        dk2::CCreature *target = (dk2::CCreature *) dk2::sceneObjects[targetTag];
        dk2::CPlayer *owner = target ? target->f26_pPlayer_owner : nullptr;
        if (!owner || owner == cp->cplayer) continue;
        if (cp->cplayer->isAlly(owner->f0_tagId)) continue;

        bool knownOwner = false;
        for (int i = 0; i < enemyPlayerCount; ++i) {
            if (enemyPlayers[i] == owner) {
                knownOwner = true;
                break;
            }
        }
        if (!knownOwner && enemyPlayerCount < (int) (sizeof(enemyPlayers) / sizeof(enemyPlayers[0]))) {
            enemyPlayers[enemyPlayerCount++] = owner;
        }
    }

    uint16_t siegeAnchorsX[8] = {};
    uint16_t siegeAnchorsY[8] = {};
    int siegeAnchorCount = 0;
    if (anchorCount == 0) {
        if (!emergencySpellMode && possessedIntruderCount == 0) return tendancySpeedLeft;
        if (emergencySpellMode) {
            auto pushSiegeAnchor = [&](uint16_t ax, uint16_t ay) {
                if ((ax == 0 && ay == 0) || siegeAnchorCount >= 8) return;
                for (int si = 0; si < siegeAnchorCount; ++si) {
                    if (siegeAnchorsX[si] == ax && siegeAnchorsY[si] == ay) return;
                }
                siegeAnchorsX[siegeAnchorCount] = ax;
                siegeAnchorsY[siegeAnchorCount] = ay;
                ++siegeAnchorCount;
            };
            pushSiegeAnchor(tactics->siegeAlarmX, tactics->siegeAlarmY);
            for (int ti = 0; ti < 3; ++ti) {
                if (cp->respondToAttack[ti]._threatLevel > 0) {
                    pushSiegeAnchor(cp->respondToAttack[ti].x, cp->respondToAttack[ti].y);
                }
            }
            dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
            if (heart) pushSiegeAnchor(heart->x, heart->y);
            if (siegeAnchorCount == 0 && possessedIntruderCount == 0) return tendancySpeedLeft;

            for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
                dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                if (!other) break;
                pTag = other->nextIdx;
                if (other == cp->cplayer || other->status != 0) continue;
                if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
                if (enemyPlayerCount < (int) (sizeof(enemyPlayers) / sizeof(enemyPlayers[0]))) {
                    enemyPlayers[enemyPlayerCount++] = other;
                }
            }
        }
    }

    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    // 10 tiles in Q12 squared units matches def_503060 (0x19000 at 005033C4).
    constexpr int kCombatSpellRadiusSqQ12 = 0x19000;
    // 3 tiles in Q12 squared units for AoE cluster detection.
    constexpr int kClusterRadiusSqQ12 = 0x9000;

    int maxMana = std::max(1, cp->cplayer->maxMana);
    int manaPct = std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / maxMana), 0, 100);
    bool valueMode = smartSpellValue();
    if (valueMode && !g_aiState.spellValueInitLogged) {
        g_aiState.spellValueInitLogged = true;
        aiLog("[smart_ai] smart-spell-value enabled: utility/friendly-fire/overkill/Payday scoring active");
    }

    std::vector<SpellCandidate> healCandidates;
    int healThreshold = spellHealHpPercent();
    if (valueMode && healThreshold > 0) {
        bool highOrRecov = (manaPct >= 75)
                           || (smartTacticalPatterns()
                               && tactics->activePattern == PlayerTactics::TacticalPattern::RegroupRecover);
        healThreshold = std::max(healThreshold, highOrRecov ? 65 : 55);
    }
    if (healThreshold > 0) {
        for (dk2::CCreature *ally : safeOwnedCreatures(cp->cplayer)) {
            if (ally->f3C_health <= 0 || !ally->creatureData) continue;
            if (isWorker(ally)) continue;  // Strictly never waste Heal mana on Imps
            if ((ally->stateFlags & 0x200000) != 0) continue;  // matches 0050342B
            // v26.0 (#2): NEVER waste 5,000 mana healing a Turncoated traitor or a helpless Chicken!
            if (ally->turncoatTimer != 0 || ally->chickenTimer != 0) continue;
            // v24.1: NEVER heal our own captured creatures sitting inside an enemy Prison or TortureRoom!
            if (isHeldCaptiveByEnemy(cp->cplayer, ally)) continue;
            if (isCreatureInCombatPit(ally) && !isRealCombatFighter(cp->cplayer, ally)) continue;
            int hp = creatureHealthPercent(ally);
            if (hp > healThreshold) continue;

            bool nearFight = false;
            if (anchorCount > 0) {
                for (int a = 0; a < anchorCount; ++a) {
                    if (combatDistSqQ12(ally, anchors[a]) < kCombatSpellRadiusSqQ12) {
                        nearFight = true;
                        break;
                    }
                }
            } else {
                int ax = (int) (ally->f16_pos.x >> 12);
                int ay = (int) (ally->f16_pos.y >> 12);
                for (int a = 0; a < siegeAnchorCount; ++a) {
                    int dx = ax - (int) siegeAnchorsX[a];
                    int dy = ay - (int) siegeAnchorsY[a];
                    if (dx * dx + dy * dy <= 10 * 10) {
                        nearFight = true;
                        break;
                    }
                }
            }
            if (!nearFight) continue;

            SpellCandidate cand;
            cand.creature = ally;
            cand.hpPercent = hp;
            cand.level = (int) ally->level;
            cand.combatScore = creatureCombatScore(ally);
            cand.role = creatureDropRole(ally);
            cand.priority = (100 - hp) * 10 + cand.combatScore;
            healCandidates.push_back(cand);
        }
        std::sort(healCandidates.begin(), healCandidates.end(),
                  [](const SpellCandidate &lhs, const SpellCandidate &rhs) {
                      if (lhs.hpPercent != rhs.hpPercent) return lhs.hpPercent < rhs.hpPercent;
                      return lhs.combatScore > rhs.combatScore;
                  });
    }

    std::vector<SpellCandidate> enemyCandidates;
    int activeTurncoats = 0;
    for (int p = 0; p < enemyPlayerCount; ++p) {
        dk2::CPlayer *enemyPlayer = enemyPlayers[p];
        if (!enemyPlayer) continue;
        for (dk2::CCreature *enemy : safeOwnedCreatures(enemyPlayer)) {
            if (enemyCandidates.size() >= 32) break;
            if (enemy->f3C_health <= 0 || !enemy->creatureData) continue;
            // v15.2b/v23.5: never cast combat spells at unconscious, dying, dragged or in-hand enemies!
            // When an Imp drags an unconscious creature, currentStateId leaves 0xD8 while beingDragged != 0
            // or stateFlags bit 0x00200000(Unconscious)/0x00000001(Dying) stays set — previously caused
            // 4x wasted Thunderbolts in a row on a 1% HP unconscious enemy!
            if (enemy->beingDragged != 0
                || (enemy->stateFlags & 0x00200001u) != 0
                || enemyPlayer->hasThingInHand(enemy->f0_tagId)
                || enemy->cstate.currentStateId == 0xD8
                || enemy->cstate.currentStateId == 0x4C
                || enemy->cstate.currentStateId == 51
                || enemy->cstate.currentStateId == 52
                || enemy->cstate.currentStateId == 193) {
                continue;
            }
            // v15.5: never nuke/sabotage an already-turncoated ally-for-now or waste mana on a defenseless Chicken!
            if (enemy->turncoatTimer != 0) {
                ++activeTurncoats;
                continue;
            }
            if (enemy->chickenTimer != 0) continue;
            if (isValidRoomTag(enemy->roomId)) {
                const dk2::CRoom *er = (const dk2::CRoom *) dk2::sceneObjects[enemy->roomId];
                if (er && er->playerId == cp->cplayer->f0_tagId
                    && (er->typeId == CRoom_typeId_Prison || er->typeId == CRoom_typeId_TortureRoom)) {
                    continue;
                }
            }

            bool nearFight = false;
            int ex = (int) (enemy->f16_pos.x >> 12);
            int ey = (int) (enemy->f16_pos.y >> 12);
            if (isGridCellVisible(visGrid, visW, visH, ex, ey)) {
                if (anchorCount > 0) {
                    for (int a = 0; a < anchorCount; ++a) {
                        if (combatDistSqQ12(enemy, anchors[a]) < kCombatSpellRadiusSqQ12) {
                            nearFight = true;
                            break;
                        }
                    }
                } else {
                    for (int a = 0; a < siegeAnchorCount; ++a) {
                        int dx = ex - (int) siegeAnchorsX[a];
                        int dy = ey - (int) siegeAnchorsY[a];
                        if (dx * dx + dy * dy <= 12 * 12) {
                            nearFight = true;
                            break;
                        }
                    }
                }
            }
            if (!nearFight) continue;

            SpellCandidate cand;
            cand.creature = enemy;
            cand.hpPercent = creatureHealthPercent(enemy);
            cand.level = (int) enemy->level;
            cand.combatScore = creatureCombatScore(enemy);
            cand.isPossessed = (enemyPlayer->creaturePossessed != 0u
                                && enemyPlayer->creaturePossessed == enemy->f0_tagId);
            if (cp->world->v_testCoordsInBounds_509090((uint32_t) ex, (uint32_t) ey)) {
                dk2::MyMapElement *eme = cp->world->v_getMapElem(ex, ey);
                cand.onOwnTile = (eme && (eme->_playerIdFFF & 0x0FFFu) == cp->cplayer->f0_tagId);
            }
            if (valueMode && !tactics->chokepoints.empty()) {
                uint16_t ex = (uint16_t) (enemy->f16_pos.x >> 12);
                uint16_t ey = (uint16_t) (enemy->f16_pos.y >> 12);
                for (const PlayerTactics::ChokepointTile &cpTile : tactics->chokepoints) {
                    if (std::max(std::abs((int) ex - (int) cpTile.x),
                                 std::abs((int) ey - (int) cpTile.y)) <= 3) {
                        cand.nearChoke = true;
                        break;
                    }
                }
            }
            enemyCandidates.push_back(cand);
        }
    }

    // v26.0 Wave 4H-A (#56 P0 PvE Possession): Inject any fairly-visible standalone Possessed non-Imp
    // intruder on our territory or within r <= 16 of our Heart/rooms even when anchorCount == 0!
    if (possessedIntruderCount > 0 && enemyCandidates.size() < 32) {
        dk2::Pos2us *spHeart = cp->cplayer->getDungeonHeartPosition();
        uint16_t mySpellTag = cp->cplayer->f0_tagId;
        for (int pi = 0; pi < possessedIntruderCount && enemyCandidates.size() < 32; ++pi) {
            dk2::CCreature *pc = possessedIntruders[pi];
            if (!pc) continue;
            bool dup = false;
            for (const SpellCandidate &ec : enemyCandidates) {
                if (ec.creature && ec.creature->f0_tagId == pc->f0_tagId) { dup = true; break; }
            }
            if (dup) continue;
            int px = (int) (pc->f16_pos.x >> 12);
            int py = (int) (pc->f16_pos.y >> 12);
            if (!isGridCellVisible(visGrid, visW, visH, px, py)) continue;
            bool onOwn = false;
            if (cp->world->v_testCoordsInBounds_509090((uint32_t) px, (uint32_t) py)) {
                dk2::MyMapElement *pme = cp->world->v_getMapElem(px, py);
                onOwn = (pme && (pme->_playerIdFFF & 0x0FFFu) == mySpellTag);
            }
            bool nearBase = onOwn;
            if (!nearBase && spHeart) {
                int dx = px - (int) spHeart->x;
                int dy = py - (int) spHeart->y;
                if (dx * dx + dy * dy <= 16 * 16) nearBase = true;
            }
            if (!nearBase) {
                uint16_t rTagP = cp->cplayer->roomList;
                for (int rg = 0; rg < 64 && isValidRoomTag(rTagP); ++rg) {
                    const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[rTagP];
                    if (!rm) break;
                    uint16_t nextR = rm->playerRoomListNodeY;
                    if (!rm->destroyed && rm->playerId == mySpellTag) {
                        int dx = px - (int) rm->centrePos.x;
                        int dy = py - (int) rm->centrePos.y;
                        if (dx * dx + dy * dy <= 16 * 16) {
                            nearBase = true;
                            break;
                        }
                    }
                    if (nextR == rTagP) break;
                    rTagP = nextR;
                }
            }
            if (!nearBase) continue;
            SpellCandidate cand;
            cand.creature = pc;
            cand.hpPercent = creatureHealthPercent(pc);
            cand.level = (int) pc->level;
            cand.combatScore = creatureCombatScore(pc);
            cand.role = creatureDropRole(pc);
            cand.isPossessed = true;
            cand.onOwnTile = onOwn;
            enemyCandidates.push_back(cand);
        }
    }

    for (size_t i = 0; i < enemyCandidates.size(); ++i) {
        int cluster = 1;
        for (size_t j = 0; j < enemyCandidates.size(); ++j) {
            if (i == j) continue;
            if (combatDistSqQ12(enemyCandidates[i].creature, enemyCandidates[j].creature) < kClusterRadiusSqQ12) {
                ++cluster;
            }
        }
        enemyCandidates[i].nearbyEnemies = cluster;
        if (valueMode) {
            int allyClust = 0;
            if (anchorCount > 0) {
                for (int a = 0; a < anchorCount; ++a) {
                    if (combatDistSqQ12(enemyCandidates[i].creature, anchors[a]) < kClusterRadiusSqQ12) {
                        ++allyClust;
                    }
                    if (anchors[a]->fight.attacking == enemyCandidates[i].creature->f0_tagId) {
                        ++enemyCandidates[i].attackersOnTarget;
                    }
                }
            } else {
                for (dk2::CCreature *ally : safeOwnedCreatures(cp->cplayer)) {
                    if (ally->f3C_health <= 0 || !isLivingCombatCreature(ally)) continue;
                    if (combatDistSqQ12(enemyCandidates[i].creature, ally) < kClusterRadiusSqQ12) {
                        ++allyClust;
                    }
                }
            }
            enemyCandidates[i].allyCluster = allyClust;
        }
        enemyCandidates[i].priority = enemyCandidates[i].combatScore
                                      + (enemyCandidates[i].hpPercent <= 35 ? 150 : 0)
                                      + cluster * 40;
    }

    if (healCandidates.empty() && enemyCandidates.empty()) {
        return tendancySpeedLeft;
    }
    if (emergencyHealOnly) {
        // v26.0 Wave 4H-B (#1 / Trap #2): Synchronize Lv1 low-mana & hornyManaBank filter identically with
        // kSpellHeal so a skipped Lv1 Goblin never sets hasCriticalFastHeal=true and clears enemyCandidates!
        int fastManaPct = (cp->cplayer->maxMana > 0)
                          ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana), 0, 100)
                          : 100;
        bool hasCriticalFastHeal = false;
        for (const SpellCandidate &hc : healCandidates) {
            if (fastManaPct < 35 && hc.level <= 1 && !tactics->situation.heartInDanger) {
                uint8_t htid = hc.creature ? hc.creature->typeId : 0u;
                if (!((htid >= 34u && htid <= 45u) || htid == 22u || htid == 23u)) continue;
            }
            if (hornyManaBank) {
                if (hc.hpPercent <= 45) { hasCriticalFastHeal = true; break; }
            } else if (hc.hpPercent <= 45 || (hc.level >= 4 && hc.hpPercent <= 55)) {
                hasCriticalFastHeal = true;
                break;
            }
        }
        if (!hasCriticalFastHeal && !fastVipBoltAllowed) {
            return tendancySpeedLeft;
        }
        if (hasCriticalFastHeal) {
            enemyCandidates.clear();
        } else {
            // Burst-Heal not needed right now -> clear healCandidates so vip-double-bolt can actually fire!
            healCandidates.clear();
        }
    }

    int minReserve = smartManaArbitrage()
                     ? computeArbitratedManaReserve(cp, tactics, ManaConsumer::CombatSpell, nullptr)
                     : spellMinMana();
    int infernoReserve = std::min(minReserve, 10000);
    // v15.0 Phase 3 (proven Batch 6 & 8): keep at least 15k / 20% mana buffer for single-target combat spells
    // when Heart is not in danger so Heal, Inferno and offensive CallToArms always stay funded.
    if (!tactics->situation.heartInDanger && cp->cplayer->maxMana > 0) {
        int secondaryFloor = std::min(15000, (int) ((int64_t) cp->cplayer->maxMana * 20 / 100));
        minReserve = std::max(minReserve, secondaryFloor);
    }
    int healReserve = smartManaArbitrage()
                      ? computeArbitratedManaReserve(cp, tactics, ManaConsumer::EmergencyHeal, nullptr)
                      : 0;
    int playerManaBefore = cp->cplayer->mana;
    bool hadReadySpell = false;
    bool hadReserveBlock = false;
    const char *lastSkipReason = "no-ready-spell";
    int lastSkipSpellId = 0;

    bool casted = false;

    // v15.0 Phase 1: unified combat spell value scorer (removed ~170 lines of legacy !valueMode duplication).
    {
        struct ScoredSpellOption {
            int spellId = 0;
            int reserve = 0;
            int cost = 0;
            int valueScore = INT32_MIN;
            std::vector<SpellCandidate> rankedTargets;
            const char *reason = "value";
        };
        std::vector<ScoredSpellOption> options;
        int netMana = cp->cplayer->fun_4C1770();
        bool lowGoldPayday = (cp->cplayer->money < 3000 || tactics->paydayTight);
        bool protectCreateGold = lowGoldPayday && (cp->cplayer->fun_4BAFA0(kSpellCreateGold) == 3);
        int cgCost = protectCreateGold ? cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(kSpellCreateGold) : 0;

        int offenseMod = 0;
        if (smartTacticalPatterns()) {
            if (tactics->activePattern == PlayerTactics::TacticalPattern::ActivePressure
                || tactics->styleBias == PlayerTactics::StyleBias::Arcane) {
                offenseMod += 25;
            } else if (tactics->activePattern == PlayerTactics::TacticalPattern::RegroupRecover
                       || tactics->activePattern == PlayerTactics::TacticalPattern::ChokeControl) {
                offenseMod -= 20;
            }
        }

        auto calcManaPenalty = [&](int spellId, int cost) -> int {
            // v15.0 Phase 3: cap high-cost spell penalty (previously cost/50 = -1000 killed Inferno).
            int pen = (manaPct < 35 || netMana < 15)
                      ? std::min(480, cost / 100)
                      : std::min(320, cost / 180);
            if (protectCreateGold && spellId != kSpellHeal
                && (playerManaBefore - cost) < (cgCost + minReserve)) {
                pen += 120;
            }
            return pen;
        };

        auto addSpellOption = [&](int spellId, int spellRes, const std::vector<SpellCandidate> &list,
                                  auto &&scoreFn, const char *reasonTag) {
            int cost = 0;
            const char *availReason = nullptr;
            if (!canPlayerCastSpellNow(cp, spellId, spellRes, cost, availReason)) {
                if (availReason && strcmp(availReason, "mana-reserve") == 0) {
                    hadReserveBlock = true;
                    lastSkipReason = "mana-reserve";
                    lastSkipSpellId = spellId;
                }
                return;
            }
            hadReadySpell = true;
            int manaPen = calcManaPenalty(spellId, cost);
            struct PairItem {
                SpellCandidate c;
                int s;
            };
            // v18.5: Pre-check read-only engine spell eligibility (sub_4BBA40 / sub_4BB8A0)
            // BEFORE truncating to top-3 targets so spells like Thunderbolt (which require
            // owned/valid tile) never waste their slot on 3 enemies on enemy land while
            // other visible enemies stand right on our own tiles!
            int isThingTarget = cp->world->v_fun_5177B0(spellId);
            std::vector<PairItem> scored;
            for (const SpellCandidate &cand : list) {
                if (!cand.creature || !cand.creature->f0_tagId) continue;
                int sc = scoreFn(cand, manaPen);
                if (sc <= INT32_MIN / 2) continue;
                if (isThingTarget) {
                    if (!cp->cplayer->sub_4BBA40(spellId, cand.creature->f0_tagId, 0)) continue;
                } else {
                    dk2::Vec3i pos = cand.creature->f16_pos;
                    if (!cp->cplayer->sub_4BB8A0(spellId, (int) (uintptr_t) &pos, 0)) continue;
                }
                scored.push_back({cand, sc});
            }
            if (scored.empty()) return;
            std::sort(scored.begin(), scored.end(),
                      [](const PairItem &a, const PairItem &b) { return a.s > b.s; });
            ScoredSpellOption opt;
            opt.spellId = spellId;
            opt.reserve = spellRes;
            opt.cost = cost;
            opt.valueScore = scored[0].s;
            opt.reason = reasonTag;
            int lim = std::min<int>(3, (int) scored.size());
            for (int k = 0; k < lim; ++k) opt.rankedTargets.push_back(scored[k].c);
            options.push_back(std::move(opt));
        };

        bool healLightSyn = smartHealLightningSynergy();
        bool wantPrisonCapture = healLightSyn && computeFairImprisonWant(cp);
        bool healFirstEco = smartHealFirstEconomy();
        int combatManaPct = (cp->cplayer->maxMana > 0)
                            ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana), 0, 100)
                            : 100;
        // v26.0 Wave 4C (#25): Low-mana (<35%) Lv1 Heal discipline (saves 26%-34% wasted combat mana!)
        // synchronized identically between kSpellHeal AND hasCriticalAllyHeal so unhealed Lv1 units never
        // silence Double-Thunderbolt VIP focus-bursts!
        auto isSkipLowManaLv1Heal = [&](const SpellCandidate &sc) -> bool {
            if (combatManaPct >= 35 || sc.level > 1 || tactics->situation.heartInDanger) return false;
            uint8_t tid = sc.creature ? sc.creature->typeId : 0u;
            if ((tid >= 34u && tid <= 45u) || tid == 22u || tid == 23u) return false;
            return true;
        };
        bool hasUrgentAllyHeal = false;
        bool hasCriticalAllyHeal = false;
        if (healFirstEco) {
            for (const SpellCandidate &hc : healCandidates) {
                if (isSkipLowManaLv1Heal(hc)) continue;
                if ((hc.level >= 3 && hc.hpPercent <= 72) || hc.hpPercent <= 55) {
                    hasUrgentAllyHeal = true;
                }
                if (hc.hpPercent <= 45 || (hc.level >= 4 && hc.hpPercent <= 55)) {
                    hasCriticalAllyHeal = true;
                }
            }
        }

        if (!healCandidates.empty()) {
            bool regroupBonus = smartTacticalPatterns()
                                && (tactics->activePattern == PlayerTactics::TacticalPattern::RegroupRecover
                                    || tactics->activePattern == PlayerTactics::TacticalPattern::ChokeControl);
            addSpellOption(
                kSpellHeal, healReserve, healCandidates,
                [&](const SpellCandidate &c, int manaPen) -> int {
                    if (isSkipLowManaLv1Heal(c)) {
                        return INT32_MIN;
                    }
                    // v26.0 Wave 4H-A (#63): During Horny Mana-Banking, save mana for SummonHorny
                    // and only cast critical emergency Heal (<= 45% HP)!
                    if (hornyManaBank && c.hpPercent > 45) {
                        return INT32_MIN;
                    }
                    // v26.0 (#2b): Don't dump the last trickle of mana (<25%) spamming Heal on doomed Lv1-2
                    // units when our army is already wiped & outnumbered 3:1!
                    if (combatManaPct < 25 && c.level <= 2 && !tactics->situation.heartInDanger
                        && (int) enemyCandidates.size() >= std::max(6, (int) healCandidates.size() * 3)) {
                        return INT32_MIN;
                    }
                    int healLawBonus = 0;
                    if (healFirstEco) {
                        if (c.hpPercent <= 45) healLawBonus += 180;
                        else if (c.level >= 3 && c.hpPercent <= 68) healLawBonus += 120;
                        else if (c.hpPercent <= 75) healLawBonus += 60;
                    }
                    int val = (100 - c.hpPercent) * 4 + c.level * 45 + c.combatScore / 2
                              + (c.role == DropRole::RangedOrMagic ? 35 : 20)
                              + (c.hpPercent <= 25 ? 180 : 0)
                              + (healLightSyn ? (60 + (c.hpPercent <= 40 ? 95 : 0)) : 0)
                              + healLawBonus
                              + (regroupBonus ? 35 : 0) - manaPen / 2;
                    if (c.hpPercent <= 35) val = std::max(val, healLightSyn ? 320 : 220);
                    return val;
                },
                "save-ally");
        }

        if (emergencyHealOnly && fastVipBoltAllowed && !hornyManaBank && !hasCriticalAllyHeal && !enemyCandidates.empty()) {
            // v26.0 (#10 + #25 + Wave 4H-A #57): Double-Thunderbolt VIP focus-burst at sinceSpell>=11
            // (1t AFTER Burst-Heal!), requires mana>=38% (except Possessed/HeartDanger), disabled during Horny bank!
            addSpellOption(
                kSpellThunderbolt, minReserve, enemyCandidates,
                [&](const SpellCandidate &c, int manaPen) -> int {
                    bool possessedIntruder = (c.isPossessed && !isWorker(c.creature));
                    if (!possessedIntruder && !tactics->situation.heartInDanger && combatManaPct < 38) {
                        return INT32_MIN;
                    }
                    if (!possessedIntruder && (c.level < 4 || c.hpPercent <= 5 || c.hpPercent > 58 || isWorker(c.creature))) {
                        return INT32_MIN;
                    }
                    return c.combatScore + c.level * 55 + (possessedIntruder ? 400 : 160) - manaPen;
                },
                "vip-double-bolt");
        }
        bool hasPossessedCandidate = false;
        for (const SpellCandidate &ec : enemyCandidates) {
            if (ec.isPossessed) { hasPossessedCandidate = true; break; }
        }
        if (!enemyCandidates.empty() && !emergencyHealOnly && (!hornyManaBank || hasPossessedCandidate)) {
            bool infernoUnlocked = (cp->cplayer->fun_4BAFA0(kSpellInferno) == 3);
            // v22.2: Collect visible enemy Call-to-Arms flags (strictly fair visGrid) for surgical anti-rally Inferno!
            int enemyCtaX[4] = {}, enemyCtaY[4] = {};
            int enemyCtaCount = 0;
            if (infernoUnlocked) {
                for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && enemyCtaCount < 4; ) {
                    dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                    if (!other) break;
                    pTag = other->nextIdx;
                    if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
                    uint16_t fTag = other->callToArmsTag;
                    if (fTag > 0u && fTag < 4096u && dk2::sceneObjectsPresent[fTag]) {
                        dk2::CThing *flag = (dk2::CThing *) dk2::sceneObjects[fTag];
                        if (flag) {
                            int fx = (int) (flag->f16_pos.x >> 12);
                            int fy = (int) (flag->f16_pos.y >> 12);
                            if (isGridCellVisible(visGrid, visW, visH, fx, fy)) {
                                enemyCtaX[enemyCtaCount] = fx;
                                enemyCtaY[enemyCtaCount] = fy;
                                ++enemyCtaCount;
                            }
                        }
                    }
                }
            }
            bool infernoSpamBlocked = (!tactics->situation.heartInDanger
                                       && tactics->lastInfernoCastTick != 0u
                                       && tick >= tactics->lastInfernoCastTick
                                       && (tick - tactics->lastInfernoCastTick) < 150u);
            int effInfernoReserve = (tactics->synergy.pyroWeight >= 55 || enemyCtaCount > 0)
                                    ? std::min(infernoReserve, 6000) : infernoReserve;
            if (!infernoSpamBlocked && !hornyManaBank) {
                addSpellOption(
                    kSpellInferno, effInfernoReserve, enemyCandidates,
                    [&](const SpellCandidate &c, int manaPen) -> int {
                        if (!(c.nearbyEnemies >= 2 || (c.level >= 5 && c.allyCluster == 0))) return INT32_MIN;
                        int maxAllies = (c.nearbyEnemies >= 4) ? (c.nearbyEnemies + 1) : c.nearbyEnemies;
                        if (c.allyCluster > maxAllies) return INT32_MIN;
                        bool nearEnemyCta = false;
                        int cx = (int) (c.creature->f16_pos.x >> 12);
                        int cy = (int) (c.creature->f16_pos.y >> 12);
                        for (int fi = 0; fi < enemyCtaCount; ++fi) {
                            if (std::max(std::abs(cx - enemyCtaX[fi]), std::abs(cy - enemyCtaY[fi])) <= 4) {
                                nearEnemyCta = true;
                                break;
                            }
                        }
                        // v22.2 Surgical Anti-CTA / Own-Territory Deathball Wipe (zero spam, massive payoff!):
                        bool ctaDeathballPunish = (c.nearbyEnemies >= 4 && c.allyCluster <= 2
                                                   && (nearEnemyCta || c.onOwnTile));
                        int effPen = ctaDeathballPunish ? (manaPen / 4)
                                     : ((c.nearbyEnemies >= 4 && c.allyCluster <= 1) ? (manaPen / 3)
                                        : ((c.nearbyEnemies >= 3 && c.allyCluster <= 1) ? (manaPen / 2) : manaPen));
                        int crowdBonus = (healFirstEco && c.nearbyEnemies >= 3) ? 200 : 0;
                        int cleanWipeBonus = (c.nearbyEnemies >= 4 && c.allyCluster <= 1) ? 180 : 0;
                        int ctaPunishBonus = ctaDeathballPunish ? (nearEnemyCta ? 360 : 240) : 0;
                        int pyroBonus = (tactics->synergy.pyroWeight >= 55 && c.nearbyEnemies >= 3)
                                        ? (200 + ((combatManaPct >= 50 && (c.nearChoke || nearEnemyCta)) ? 90 : 0))
                                        : 0;
                        int rangedBonus = (c.role == DropRole::RangedOrMagic) ? (c.allyCluster == 0 ? 120 : 60) : 0;
                        int arcBonus = (tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord
                                        && c.nearbyEnemies >= 3) ? 120 : 0;
                        int capPen = (tactics->synergy.captureModeActive && !tactics->situation.heartInDanger
                                      && c.onOwnTile && c.hpPercent <= 45 && c.allyCluster >= 2 && !nearEnemyCta) ? 160 : 0;
                        return c.nearbyEnemies * 260 + c.level * 25 + rangedBonus + (c.nearChoke ? 60 : 0)
                               + crowdBonus + cleanWipeBonus + ctaPunishBonus + pyroBonus + arcBonus
                               - capPen - c.allyCluster * 95 + offenseMod - effPen;
                    },
                    enemyCtaCount > 0 ? "inferno-cta-punish" : "aoe-cluster");
            }

            bool tremorSpamBlocked = (tactics->lastTremorCastTick != 0u
                                      && tick >= tactics->lastTremorCastTick
                                      && (tick - tactics->lastTremorCastTick) < 90u);
            if (spellAllowTremor() && !hornyManaBank && !tremorSpamBlocked) {
                // v22.2 Pro Tremor Discipline: Tremor (30k mana) is for SHATTERING enemy Reinforced Walls
                // (see tremor-wall-breach!) or huge dense packs (>=5 enemies, or >=4 clean in a choke) —
                // NEVER waste 30,000 mana on 2-3 random enemies!
                int tremorReserve = tactics->situation.heartInDanger
                                    ? minReserve
                                    : std::max(minReserve, 30000);
                addSpellOption(
                    kSpellTremor, tremorReserve, enemyCandidates,
                    [&](const SpellCandidate &c, int manaPen) -> int {
                        bool hugePack = (c.nearbyEnemies >= 5 && c.allyCluster <= 2);
                        bool chokePack = (c.nearChoke && c.nearbyEnemies >= 4 && c.allyCluster <= 1);
                        if (!hugePack && !chokePack) return INT32_MIN;
                        // v26.0 Wave 4G (#52): Never burn 30,000 mana (= 6x Heal / 3x Chicken!) on Lv 1 field
                        // Tremor outside Heart siege! Require Heart danger OR mana >= 65% + Lv 4+ target in pack.
                        if (!tactics->situation.heartInDanger
                            && (combatManaPct < 65 || c.level < 4)) {
                            return INT32_MIN;
                        }
                        int crowdBonus = (healFirstEco && c.nearbyEnemies >= 5) ? 120 : 0;
                        int capPen = (tactics->synergy.captureModeActive && !tactics->situation.heartInDanger
                                      && c.onOwnTile && c.hpPercent <= 45 && c.allyCluster >= 2) ? 140 : 0;
                        int fortBonus = (tactics->synergy.siegeWeight >= 55) ? 95 : 35;
                        int infHoldMana = (tactics->synergy.pyroWeight >= 55) ? 40000 : 52000;
                        int yieldToInferno = (infernoUnlocked && !infernoSpamBlocked && playerManaBefore >= infHoldMana
                                              && c.nearbyEnemies >= 4 && c.allyCluster <= 1) ? 320 : 0;
                        return c.nearbyEnemies * 115 + (c.nearChoke ? 65 : 0)
                               + crowdBonus + fortBonus - capPen - yieldToInferno - c.allyCluster * 70 + offenseMod - manaPen;
                    },
                    "choke-disrupt");
            }

            if (spellAllowTurncoat()) {
                // v15.5 Virtuoso Turncoat (20k mana): protect Heal mana reserve (>= 18k except Heart siege),
                // check real DKII.EXE immunity flags (0x4200), require healthy elite inside an enemy pack (>= 3)
                // so the traitor causes maximum friendly-fire chaos and cannot be picked up by its Keeper!
                int turncoatReserve = tactics->situation.heartInDanger
                                      ? minReserve
                                      : std::max(minReserve, 18000);
                int oppBias = (fairOpponentProfiling()
                               && (tactics->opponentProfile == PlayerTactics::OpponentProfile::HeavySiege
                                   || tactics->opponentProfile == PlayerTactics::OpponentProfile::ArcaneController))
                              ? 45 : 0;
                bool allowTurncoatNow = (!hasUrgentAllyHeal || tactics->situation.heartInDanger)
                                        && (combatManaPct >= 20 || tactics->situation.heartInDanger);
                if (allowTurncoatNow) {
                    // v16.0 + v18.0: 26k min mana preserves Heal headroom while letting ArcaneOverlord/tactical Turncoat shine!
                    int tcPostFloor = tactics->situation.heartInDanger ? 5000 : 6000;
                    int tcMinMana = std::max(minReserve, 20000 + tcPostFloor);
                    int tcArchBonus = (tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord) ? 120 : 35;
                    addSpellOption(
                        kSpellTurncoat, tcMinMana, enemyCandidates,
                        [&](const SpellCandidate &c, int manaPen) -> int {
                            if (isCreatureImmuneToTurncoat(c.creature)) return INT32_MIN;
                            bool heartClutch = (tactics->situation.heartInDanger && c.onOwnTile);
                            // v26.0 Wave 4F (#40): Turncoat a Possessed non-worker fighter when surrounded by >=2 allies!
                            bool possessedPack = (c.isPossessed && !isWorker(c.creature) && c.nearbyEnemies >= 2);
                            if (hornyManaBank && !possessedPack) return INT32_MIN;
                            // v26.0 Wave 4H-B (#9): Stop burning 20k mana per Turncoat in lost field skirmishes
                            // with < 35% mana & < 2 allies nearby (fixes G05 P4 360k Turncoat mana drain!).
                            if (!heartClutch && !possessedPack && combatManaPct < 35 && c.allyCluster < 2) {
                                return INT32_MIN;
                            }
                            int minCluster = (heartClutch || possessedPack) ? 2 : 3;
                            if (c.hpPercent < 55 || c.nearbyEnemies < minCluster) return INT32_MIN;
                            if (!possessedPack && (c.level < 3 || (c.level < 4 && c.combatScore < 240))) return INT32_MIN;
                            // v26.0 Wave 4H-C (#12 DarkInquisitor): Only hold Turncoat for Prison capture when we
                            // ACTUALLY have a TortureRoom AND hold local advantage (allyCluster >= nearbyEnemies)!
                            dk2::CRoom *torChkTc = nullptr;
                            bool hasTorForCap = (cp->cplayer->findRoomOfType(CRoom_typeId_TortureRoom, &torChkTc) != 0
                                                 && torChkTc && !torChkTc->destroyed);
                            if (wantPrisonCapture && hasTorForCap && c.onOwnTile && c.nearbyEnemies <= 2
                                && c.allyCluster >= c.nearbyEnemies && !heartClutch && !possessedPack) {
                                return INT32_MIN;
                            }
                            int stackPen = (activeTurncoats >= 2) ? 240 : (activeTurncoats == 1 ? 90 : 0);
                            int hpBonus = (c.hpPercent >= 80) ? 80 : 25;
                            int eliteBonus = (c.level >= 5) ? ((c.nearbyEnemies >= 4) ? 230 : 120) : 0;
                            int roleBonus = (c.role == DropRole::Melee) ? 55 : 40;
                            int chokeBonus = c.nearChoke ? 75 : 0;
                            int clutchBonus = heartClutch ? 140 : 0;
                            int possPackBonus = possessedPack ? 180 : 0;
                            int effPen = (c.nearbyEnemies >= 4) ? (manaPen / 2) : manaPen;
                            return 260 + c.level * 75 + c.combatScore / 2 + (c.nearbyEnemies - 1) * 90
                                   + hpBonus + eliteBonus + roleBonus + chokeBonus + clutchBonus + possPackBonus
                                   + tcArchBonus + offenseMod + oppBias - effPen - stackPen;
                        },
                        "chaos-elite-turncoat");
                }
            }

            {
                // v15.5 + v18.0 Virtuoso Chicken (10k mana): shut down enemy Lv4+ tanks & uncontested casters!
                int chickenReserve = tactics->situation.heartInDanger
                                     ? minReserve
                                     : std::max(minReserve, 10000);
                int chBias = (fairOpponentProfiling()
                              && (tactics->opponentProfile == PlayerTactics::OpponentProfile::HeavySiege
                                  || tactics->opponentProfile == PlayerTactics::OpponentProfile::ArcaneController))
                             ? 45 : 0;
                int chArchBonus = (tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord
                                   || tactics->synergy.assassinWeight >= 55) ? 125 : 40;
                bool allowChickenNow = (!hasUrgentAllyHeal || tactics->situation.heartInDanger);
                if (allowChickenNow) {
                    int chPostFloor = tactics->situation.heartInDanger ? 5000 : 6000;
                    int chMinMana = std::max(chickenReserve, 10000 + chPostFloor);
                    addSpellOption(
                        kSpellChicken, chMinMana, enemyCandidates,
                        [&](const SpellCandidate &c, int manaPen) -> int {
                            if (isCreatureImmuneToChicken(c.creature)) return INT32_MIN;
                            // v26.0 Wave 4F (#40): Surgical Chicken on ANY visible non-worker Possessed combatant
                            // instantly kicks the human out of Possession & shuts down kiting (never waste 10k on a Possessed Imp!).
                            bool possessedIntruder = (c.isPossessed && !isWorker(c.creature));
                            if (hornyManaBank && !possessedIntruder) return INT32_MIN;
                            if (!possessedIntruder) {
                                if (c.hpPercent < 40) return INT32_MIN;
                                if (c.level < 3 || (c.level < 4 && c.combatScore < 220)) return INT32_MIN;
                            }
                            bool heartClutch = (tactics->situation.heartInDanger && c.onOwnTile);
                            bool backlineShut = (c.role == DropRole::RangedOrMagic && c.level >= 4
                                                 && c.attackersOnTarget == 0);
                            if (c.allyCluster == 0 && !heartClutch && !backlineShut && !possessedIntruder) {
                                return INT32_MIN;
                            }
                            if (wantPrisonCapture && c.onOwnTile && c.hpPercent <= 50 && !heartClutch && !possessedIntruder) {
                                return INT32_MIN;
                            }
                            int fullHpBonus = (c.hpPercent >= 70) ? 105 : 35;
                            int tankShutdown = (c.role == DropRole::Melee && c.level >= 4) ? 75 : 0;
                            int killSetupBonus = std::min(c.allyCluster, 4) * 80
                                                 + (c.attackersOnTarget >= 1 ? 75 : 0);
                            int backlineBonus = backlineShut ? 70 : 0;
                            int clutchBonus = heartClutch ? 130 : 0;
                            int possBonus = possessedIntruder ? 450 : 0;
                            int mobPen = (c.nearbyEnemies >= 6 && c.allyCluster <= 1) ? 130 : 0;
                            return c.level * 70 + c.combatScore / 2 + fullHpBonus + tankShutdown + killSetupBonus
                                   + backlineBonus + clutchBonus + possBonus + chArchBonus + offenseMod + chBias - manaPen - mobPen;
                        },
                        "surgical-chicken-kill");
                }
            }

            addSpellOption(
                kSpellThunderbolt, minReserve, enemyCandidates,
                [&](const SpellCandidate &c, int manaPen) -> int {
                    bool possessedIntruder = (c.isPossessed && !isWorker(c.creature));
                    if (hornyManaBank && !possessedIntruder) {
                        return INT32_MIN;
                    }
                    // v25.0b: Never waste 4,000 mana on Thunderbolt against a 0-3% HP dying target!
                    if (c.hpPercent <= 3 && !possessedIntruder) {
                        return INT32_MIN;
                    }
                    // v26.0 Wave 4H-A (#75): Lava Knockback Thunderbolt (+350 instant-kill bonus for Lv4+ non-lava-immune
                    // non-flying enemies standing on a lava bridge or within 1 tile of kTerrainLava; disabled during
                    // Horny bank or critically low mana < 15% so emergency Heal keeps priority!).
                    int lavaKnockbackBonus = 0;
                    uint8_t cTid = c.creature->typeId;
                    if (!hornyManaBank && combatManaPct >= 15 && c.level >= 4 && !isWorker(c.creature)
                        && cTid != 11 /*Salamander*/ && cTid != 39 /*Furnace*/
                        && cTid != 12 /*Firefly*/ && cTid != 32 /*EliteFirefly*/ && cTid != 20 /*Fairy*/) {
                        int ex = (int) (c.creature->f16_pos.x >> 12);
                        int ey = (int) (c.creature->f16_pos.y >> 12);
                        static const int kLavaDir[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                        for (int ld = 0; ld < 4; ++ld) {
                            int lx = ex + kLavaDir[ld][0];
                            int ly = ey + kLavaDir[ld][1];
                            if (cp->world->v_testCoordsInBounds_509090((uint32_t) lx, (uint32_t) ly)) {
                                dk2::MyMapElement *lme = cp->world->v_getMapElem(lx, ly);
                                if (lme && (lme->_roomIdFFF & 0x0FFFu) == 0 && lme->arr6DA4A8_idx == kTerrainLava) {
                                    lavaKnockbackBonus = 350;
                                    break;
                                }
                            }
                        }
                    }
                    // v26.0 Wave 4G (#52): Stop burning 4,000 mana per bolt on Lv 1 fodder (was 47.6% of casts!)
                    // unless Heart is in danger, Possessed intruder, Hero boss, or finishing <=35% HP / mana >= 75%!
                    if (!tactics->situation.heartInDanger && !possessedIntruder && lavaKnockbackBonus == 0
                        && c.level <= 1 && !isHeroBossCreature(c.creature)
                        && (c.hpPercent > 35 || isWorker(c.creature))
                        && combatManaPct < 75) {
                        return INT32_MIN;
                    }
                    // v14.0 Stage 3 (Heal-First Mana Law): protect combat mana for Heal over
                    // low-value Thunderbolt pokes when mana < 55% or an elite ally needs Heal.
                    if (healFirstEco && !tactics->situation.heartInDanger && !possessedIntruder && lavaKnockbackBonus == 0
                        && (combatManaPct < 55 || hasUrgentAllyHeal)) {
                        bool isExecute = (c.hpPercent <= 24 && c.level >= 3);
                        bool isOwnCapture = (wantPrisonCapture && c.onOwnTile && c.level >= 2
                                             && !isWorker(c.creature) && c.hpPercent <= 45);
                        if (!isExecute && !isOwnCapture) {
                            return INT32_MIN;
                        }
                    }
                    int overkillPen = (c.hpPercent <= 20 && c.attackersOnTarget >= 2 && c.level <= 4) ? 220 : 0;
                    int synMod = 0;
                    if (healLightSyn) {
                        if (c.hpPercent <= 40) synMod += 160;
                        if (wantPrisonCapture && c.onOwnTile && !isWorker(c.creature)
                            && (c.hpPercent <= 65 || c.nearbyEnemies <= 2)) {
                            synMod += 135;
                        }
                        if (!c.onOwnTile && c.hpPercent > 75 && !healCandidates.empty()) {
                            synMod -= 110;
                        }
                    }
                    // v19.5/v21.0 VIP Execute-Confirm: snipe fleeing elites before enemy Keeper rescues!
                    int vipExec = (c.level >= 4 && c.hpPercent <= 30 && !isWorker(c.creature)) ? 145
                                  : ((tactics->synergy.assassinWeight >= 55 && c.level >= 3 && c.hpPercent <= 40 && !isWorker(c.creature)) ? 120 : 0);
                    int possBonus = possessedIntruder ? 380 : 0;
                    return c.combatScore + c.level * 30 + (c.hpPercent <= 50 ? 110 : 0) + vipExec + possBonus
                           + lavaKnockbackBonus + (c.attackersOnTarget == 0 ? 40 : 0) + offenseMod + synMod - manaPen - overkillPen;
                },
                wantPrisonCapture ? "finish-or-capture" : "focus-nuke");
        }

        int maxSpells = emergencyHealOnly ? 0 : cp->world->v_getAvailableSpellCount();
        for (int sid = 1; sid <= maxSpells; ++sid) {
            if (sid == kSpellSightOfEvil || sid == kSpellPossession || sid == kSpellCallToArms
                || sid == kSpellCreateImp || sid == kSpellSummonHorny || sid == kSpellThunderbolt
                || sid == kSpellTurncoat || sid == kSpellTremor || sid == kSpellInferno
                || sid == kSpellHeal || sid == kSpellChicken || sid == kSpellCreateGold
                || sid == kSpellOneShotReaper) {
                continue;
            }
            dk2::MyKeeperSpellDataObj *data = getKeeperSpellData(cp->world, sid);
            if (!data || (data->f54 & 0x10) != 0) continue;
            bool isOff = (data->f54 & 4) != 0;
            bool isDef = (data->f54 & 8) != 0;
            if (isDef && !healCandidates.empty()) {
                addSpellOption(sid, 0, healCandidates,
                               [&](const SpellCandidate &c, int manaPen) -> int {
                                   return (100 - c.hpPercent) * 3 + c.combatScore / 2 - manaPen / 2;
                               },
                               "custom-def");
            } else if (isOff && !enemyCandidates.empty() && !hornyManaBank) {
                addSpellOption(sid, minReserve, enemyCandidates,
                               [&](const SpellCandidate &c, int manaPen) -> int {
                                   return c.combatScore + c.nearbyEnemies * 35 + offenseMod - manaPen;
                               },
                               "custom-off");
            }
        }

        std::sort(options.begin(), options.end(),
                  [](const ScoredSpellOption &a, const ScoredSpellOption &b) {
                      return a.valueScore > b.valueScore;
                  });

        int minAcceptScore = (manaPct < 35 || tactics->paydayTight) ? 180 : 120;
        if (smartOutcomeReflection() && tactics->outcome.confSpell < 0) {
            minAcceptScore += std::min(80, -tactics->outcome.confSpell * 3);
        }
        for (size_t oi = 0; oi < options.size() && !casted; ++oi) {
            const ScoredSpellOption &opt = options[oi];
            bool urgentHealSave = (opt.spellId == kSpellHeal && !opt.rankedTargets.empty()
                                   && opt.rankedTargets[0].hpPercent <= 35);
            if (!urgentHealSave && opt.valueScore < minAcceptScore) {
                lastSkipReason = "low-value-hold";
                lastSkipSpellId = opt.spellId;
                break;
            }
            for (const SpellCandidate &cand : opt.rankedTargets) {
                const char *mode = nullptr;
                const char *failReason = nullptr;
                if (castSpellAtTargetCreature(cp, opt.spellId, cand.creature, mode, failReason)) {
                    casted = true;
                    tactics->spellCastAttempted = true;
                    tactics->lastSpellCastTick = tick;
                    ++tactics->outcome.spellsCastWindow;
                    if (opt.spellId == kSpellInferno) {
                        tactics->lastInfernoCastTick = tick;
                    } else if (opt.spellId == kSpellTremor) {
                        tactics->lastTremorCastTick = tick;
                    }
                    // v19.0/v21.0 Control-Spell -> Punish-Drop Synergy: open a 90-tick micro burst window!
                    if (opt.spellId == kSpellTurncoat || opt.spellId == kSpellChicken
                        || opt.spellId == kSpellTremor || opt.spellId == kSpellInferno) {
                        tactics->lastControlSpellTick = tick;
                        tactics->controlSpellX = (int16_t) (cand.creature->f16_pos.x >> 12);
                        tactics->controlSpellY = (int16_t) (cand.creature->f16_pos.y >> 12);
                        tactics->controlSpellId = (uint8_t) opt.spellId;
                    }

                    char altsBuf[128] = "HoldMana";
                    int altOff = 0;
                    for (size_t aj = 0, added = 0; aj < options.size() && added < 2; ++aj) {
                        if (aj == oi) continue;
                        int n = snprintf(altsBuf + altOff, sizeof(altsBuf) - (size_t) altOff,
                                         "%s%s:%d", added > 0 ? "|" : "",
                                         keeperSpellName(options[aj].spellId), options[aj].valueScore);
                        if (n > 0) altOff += std::min(n, (int) sizeof(altsBuf) - altOff - 1);
                        ++added;
                    }
                    aiLog("[smart_ai] spell cast: player=%d tick=%u spell=%d(%s) mode=%s "
                          "targetTag=%d targetHp=%d%% targetLvl=%d nearby=%d allyClust=%d val=%d "
                          "cost=%d mana=%d->%d alts=[%s] reason=%s",
                          cp->cplayer->f0_tagId, tick, opt.spellId, keeperSpellName(opt.spellId), mode,
                          cand.creature->f0_tagId, cand.hpPercent, cand.level, cand.nearbyEnemies,
                          cand.allyCluster, opt.valueScore, opt.cost, playerManaBefore, cp->cplayer->mana,
                          altsBuf, opt.reason);
                    if (aiTelemetrySnapshots()) {
                        char chosenBuf[64];
                        snprintf(chosenBuf, sizeof(chosenBuf), "%s->tag%d(val=%d)",
                                 keeperSpellName(opt.spellId), cand.creature->f0_tagId, opt.valueScore);
                        char rBuf[96];
                        snprintf(rBuf, sizeof(rBuf), "%s mana=%d%% nearby=%d ally=%d",
                                 opt.reason, manaPct, cand.nearbyEnemies, cand.allyCluster);
                        logAiDecision(cp, tactics, tick, "spell", chosenBuf, altsBuf, rBuf);
                    }
                    break;
                }
                lastSkipReason = failReason;
                lastSkipSpellId = opt.spellId;
            }
        }
    }

    if (casted) {
        return (char) (tendancySpeedLeft - 1);
    }

    // v18.3 cleanup: Removed duplicate heal-fallback-lair pullout here because tickProCombatUnitMicro()
    // handles low-HP pull-out with unified cooldowns, Hatchery/Lair selection & frontline guard (zero ping-pong!).

    if (shouldLogThrottled(tactics->spellSkipLogged, tactics->lastSpellSkipLogTick, tick, 300u)) {
        const char *reason = hadReadySpell ? lastSkipReason
                             : hadReserveBlock ? "mana-reserve"
                             : "no-ready-spell";
        aiLog("[smart_ai] spell skip: player=%d tick=%u reason=%s spell=%d(%s) "
              "mana=%d reserve=%d alliesWounded=%d enemies=%d",
              cp->cplayer->f0_tagId, tick, reason, lastSkipSpellId,
              keeperSpellName(lastSkipSpellId), cp->cplayer->mana, minReserve,
              (int) healCandidates.size(), (int) enemyCandidates.size());
    }
    return tendancySpeedLeft;
}
char patch::smart_ai::trySummonHorny(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !summonHorny()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) return tendancySpeedLeft;
    if ((cp->flagsFFFF & 0x10) == 0) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.summonHornyInitLogged) {
        g_aiState.summonHornyInitLogged = true;
        aiLog("[smart_ai] summon-horny enabled: spellId=5(SummonHorny), validate=0x004BB8A0, "
              "cast=0x004BBD30, createReaperShot=0x004AFB40 | minMana=%d, cooldown=%d ticks, "
              "minThreat=%d (note: original AI never casts spellId=5)",
              summonHornyMinMana(), summonHornyCooldownTicks(), summonHornyMinThreat());
    }

    int cooldown = summonHornyCooldownTicks();
    if (tactics->hornyAttempted && tick >= tactics->lastHornyTick
        && (int32_t) (tick - tactics->lastHornyTick) < cooldown) {
        return tendancySpeedLeft;
    }
    if (tactics->hornyRetryBackoffSet && tick >= tactics->lastHornyRetryTick
        && (int32_t) (tick - tactics->lastHornyRetryTick) < 120) {
        return tendancySpeedLeft;
    }

    if (cp->cplayer->fun_4BAFA0((uint8_t) kSpellSummonHorny) != 3) {
        if (!tactics->hornyUnavailableLogged) {
            tactics->hornyUnavailableLogged = true;
            aiLog("[smart_ai] summon-horny skip: player=%d tick=%u reason=not-available-on-map",
                  cp->cplayer->f0_tagId, tick);
        }
        return tendancySpeedLeft;
    }

    if (playerHasHornedReaper(cp->cplayer)) {
        return tendancySpeedLeft;
    }

    if (cp->cplayer->sub_4BE390(kSpellSummonHorny) != 0) {
        return tendancySpeedLeft;
    }

    bool siegeDefenseOn = smartSiegeDefense();
    if (siegeDefenseOn) {
        if (cp->cplayer->status != 0) return tendancySpeedLeft;
        dk2::CRoom *heartRoom = nullptr;
        bool heartAlive = (cp->cplayer->findRoomOfType(CRoom_typeId_DungeonHeart, &heartRoom) != 0)
                          && heartRoom && !heartRoom->destroyed && !heartRoom->beingDeleted
                          && heartRoom->health > 0;
        if (!heartAlive) {
            return tendancySpeedLeft;
        }
    }

    int maxThreat = 0;
    uint16_t anchorX = 0;
    uint16_t anchorY = 0;
    bool hasThreatAnchor = false;
    for (int i = 0; i < 3; ++i) {
        if (cp->respondToAttack[i]._threatLevel > maxThreat) {
            maxThreat = cp->respondToAttack[i]._threatLevel;
            anchorX = cp->respondToAttack[i].x;
            anchorY = cp->respondToAttack[i].y;
            hasThreatAnchor = true;
        }
    }

    bool inFight = (cp->flags & MCPF_FightGoingOn) != 0;
    int fightingCount = 0;
    uint16_t fightAnchorX = 0;
    uint16_t fightAnchorY = 0;
    if (inFight) {
        for (dk2::CCreature *creature : safeOwnedCreatures(cp->cplayer)) {
            if (creature->f3C_health <= 0) continue;
            if (creature->cstate.fun_478050() != 22) continue;
            if (isCreatureInCombatPit(creature)) continue;
            uint16_t targetTag = creature->fight.attacking;
            if (isValidCreatureTag(targetTag)) {
                dk2::CCreature *target = (dk2::CCreature *) dk2::sceneObjects[targetTag];
                if (target && target->f26_pPlayer_owner == cp->cplayer) continue;
            }
            if (fightingCount == 0) {
                fightAnchorX = (uint16_t) (creature->f16_pos.x >> 12);
                fightAnchorY = (uint16_t) (creature->f16_pos.y >> 12);
            }
            ++fightingCount;
        }
    }

    bool siegeAlarm = siegeDefenseOn && tactics->siegeAlarmActive;
    if (!hasThreatAnchor && siegeAlarm && (tactics->siegeAlarmX != 0 || tactics->siegeAlarmY != 0)) {
        anchorX = tactics->siegeAlarmX;
        anchorY = tactics->siegeAlarmY;
        hasThreatAnchor = true;
    }

    // v14.0 Stage 1: Offensive Closer CTA + Summon Horny synchronization
    bool offensiveCtaSync = false;
    if (!hasThreatAnchor && smartOffensiveCloser()
        && (cp->flags & MCPF_CallToArmsInUse) != 0
        && !tactics->fairCtaIsDefense) {
        int ctaX = cp->callToArmsPos.x >> 12;
        int ctaY = cp->callToArmsPos.y >> 12;
        int ownNearCta = countOwnCombatNearTile(cp, ctaX, ctaY, 10);
        if (ownNearCta >= 5 && cp->cplayer->mana >= summonHornyMinMana()) {
            anchorX = (uint16_t) std::clamp(ctaX, 0, 255);
            anchorY = (uint16_t) std::clamp(ctaY, 0, 255);
            hasThreatAnchor = true;
            offensiveCtaSync = true;
        }
    }

    if (maxThreat <= 0 && (!inFight || fightingCount == 0) && !siegeAlarm && !offensiveCtaSync) {
        return tendancySpeedLeft;
    }

    uint16_t chkX = hasThreatAnchor ? anchorX : fightAnchorX;
    uint16_t chkY = hasThreatAnchor ? anchorY : fightAnchorY;
    int visEnemiesAtAnchor = 0;
    int visEnemiesAtHeart = 0;
    bool hasReachableEnemyRoomNear = false;
    bool hasReachableEnemyHeartNear = false;
    if (siegeDefenseOn) {
        int visW = 0;
        int visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
        // v26.0 Wave 4F (#44): Count strictly openly-reachable visible enemies near anchor (r<=8) so Horny
        // NEVER burns 100k mana on 1 unreachable enemy across lava! Separate Heart threats and relocate anchor!
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            pTag = other->nextIdx;
            if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
            for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
                if (!isLivingCombatCreature(ec)) continue;
                int ex = (int) (ec->f16_pos.x >> 12);
                int ey = (int) (ec->f16_pos.y >> 12);
                if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) continue;
                if (std::max(std::abs(ex - (int) chkX), std::abs(ey - (int) chkY)) <= 8
                    && isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) ex, (uint16_t) ey)) {
                    ++visEnemiesAtAnchor;
                }
            }
            if (!hasReachableEnemyHeartNear || !hasReachableEnemyRoomNear) {
                uint16_t rTagH = other->roomList;
                for (int rg = 0; rg < 96 && isValidRoomTag(rTagH); ++rg) {
                    dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rTagH];
                    uint16_t nextR = rm->playerRoomListNodeY;
                    if (!rm->destroyed && !rm->beingDeleted
                        // v26.0 Wave 4H-B (#8): Bridges are CRoom in DK2 — never burn 100k Horny on an enemy bridge!
                        && rm->typeId != CRoom_typeId_WoodenBridge
                        && rm->typeId != CRoom_typeId__StoneBridge
                        && std::max(std::abs((int) rm->centrePos.x - (int) chkX),
                                    std::abs((int) rm->centrePos.y - (int) chkY)) <= 6
                        && isGridCellVisible(visGrid, visW, visH, (int) rm->centrePos.x, (int) rm->centrePos.y)
                        && isTileReachableByOpenGrid(cp, visGrid, visW, visH, rm->centrePos.x, rm->centrePos.y)) {
                        if (rm->typeId == CRoom_typeId_DungeonHeart) {
                            hasReachableEnemyHeartNear = true;
                        } else {
                            hasReachableEnemyRoomNear = true;
                        }
                        if (hasReachableEnemyHeartNear) break;
                    }
                    if (nextR == rTagH) break;
                    rTagH = nextR;
                }
            }
        }
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (visEnemiesAtAnchor == 0 && heart) {
            if (siegeAlarm || tactics->situation.heartInDanger) {
                visEnemiesAtHeart = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, (int) heart->x, (int) heart->y, 12);
            } else {
                for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
                    dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                    if (!other) break;
                    pTag = other->nextIdx;
                    if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
                    for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
                        if (!isLivingCombatCreature(ec)) continue;
                        int ex = (int) (ec->f16_pos.x >> 12);
                        int ey = (int) (ec->f16_pos.y >> 12);
                        if (isGridCellVisible(visGrid, visW, visH, ex, ey)
                            && std::max(std::abs(ex - (int) heart->x), std::abs(ey - (int) heart->y)) <= 12
                            && isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) ex, (uint16_t) ey)) {
                            ++visEnemiesAtHeart;
                        }
                    }
                }
            }
            if (visEnemiesAtHeart > 0) {
                // Triggered by Heart danger -> relocate Horny spawn anchor straight to own Heart!
                anchorX = heart->x;
                anchorY = heart->y;
                hasThreatAnchor = true;
                offensiveCtaSync = false;
                visEnemiesAtAnchor = visEnemiesAtHeart;
            }
        }
        if (fightingCount == 0 && visEnemiesAtAnchor == 0 && !hasReachableEnemyRoomNear && !hasReachableEnemyHeartNear) {
            if (shouldLogThrottled(tactics->hornySkipLogged, tactics->lastHornySkipLogTick, tick, 300u)) {
                aiLog("[smart_ai] summon-horny skip: player=%d tick=%u reason=no-visible-enemies "
                      "maxThreat=%d siegeAlarm=%d",
                      cp->cplayer->f0_tagId, tick, maxThreat, (int) siegeAlarm);
            }
            return tendancySpeedLeft;
        }
    }

    int minThreat = summonHornyMinThreat();
    // v26.0 Wave 4H-B (#8): Stop idle 100k Horny summons on fighting=1 scouts (G07/G09/G14/G16/G17),
    // while ALWAYS allowing direct finisher summons onto a reachable enemy Dungeon Heart!
    bool nonSiegeReady = (fightingCount >= 2 || visEnemiesAtAnchor >= 4 || hasReachableEnemyHeartNear
                          || (hasReachableEnemyRoomNear && visEnemiesAtAnchor >= 2));
    bool fightSatisfiesThreshold = (inFight && (fightingCount >= 2 || (minThreat <= 1 && visEnemiesAtAnchor >= 4)))
                                   || (siegeAlarm && (visEnemiesAtAnchor >= 3
                                                      || std::strcmp(tactics->siegeAlarmReason, "heart-damaged") == 0))
                                   || (offensiveCtaSync && nonSiegeReady);
    if (!tactics->situation.heartInDanger && !nonSiegeReady) {
        fightSatisfiesThreshold = false;
        maxThreat = 0;  // Never waste 100k mana on an empty bridgehead outside siege!
    }
    if (minThreat > 0 && maxThreat < minThreat && !fightSatisfiesThreshold) {
        if (shouldLogThrottled(tactics->hornySkipLogged, tactics->lastHornySkipLogTick, tick, 300u)) {
            aiLog("[smart_ai] summon-horny skip: player=%d tick=%u reason=threat-below-threshold "
                  "maxThreat=%d minThreat=%d fighting=%d",
                  cp->cplayer->f0_tagId, tick, maxThreat, minThreat, fightingCount);
        }
        return tendancySpeedLeft;
    }

    int spellCost = cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(kSpellSummonHorny);
    const char *arbReason = nullptr;
    int arbReserve = computeArbitratedManaReserve(cp, tactics, ManaConsumer::SummonHorny, &arbReason);
    // v22.9: During a real Heart siege / heart-in-danger, summon Horny as soon as we can afford
    // spellCost + 5k (don't die with 112k mana waiting for the 120k peacetime luxury floor!).
    bool emergencyHorny = (siegeAlarm || tactics->situation.heartInDanger);
    int requiredMana = emergencyHorny
                       ? (spellCost + 5000)
                       : std::max({spellCost, summonHornyMinMana(), smartManaArbitrage() ? arbReserve : 0});
    if (cp->cplayer->mana < requiredMana || !cp->cplayer->fun_4C1740(spellCost)) {
        if (smartManaArbitrage() && cp->cplayer->mana >= std::max(spellCost, summonHornyMinMana())
            && shouldLogThrottled(tactics->manaArbitrageLogSet, tactics->lastManaArbitrageLogTick, tick, 600u)) {
            aiLog("[smart_ai] mana-arbitrage: player=%d tick=%u consumer=%s held reserve=%d mana=%d cost=%d reason=%s",
                  cp->cplayer->f0_tagId, tick, manaConsumerName(ManaConsumer::SummonHorny),
                  requiredMana, cp->cplayer->mana, spellCost, arbReason ? arbReason : "reserve");
        } else if (shouldLogThrottled(tactics->hornySkipLogged, tactics->lastHornySkipLogTick, tick, 300u)) {
            aiLog("[smart_ai] summon-horny skip: player=%d tick=%u reason=insufficient-mana "
                  "mana=%d required=%d cost=%d maxThreat=%d fighting=%d",
                  cp->cplayer->f0_tagId, tick, cp->cplayer->mana, requiredMana,
                  spellCost, maxThreat, fightingCount);
        }
        return tendancySpeedLeft;
    }

    if (!hasThreatAnchor) {
        anchorX = fightAnchorX;
        anchorY = fightAnchorY;
    }

    dk2::Vec3i summonPos = {0, 0, 0};
    bool foundTile = false;
    auto searchRing = [&](uint16_t cx, uint16_t cy, int minR, int maxR) {
        for (int r = minR; r <= maxR && !foundTile; ++r) {
            for (int dy = -r; dy <= r && !foundTile; ++dy) {
                for (int dx = -r; dx <= r && !foundTile; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                    int tx = (int) cx + dx;
                    int ty = (int) cy + dy;
                    if (tx < 0 || ty < 0) continue;
                    if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                    dk2::Vec3i candidate = {(tx << 12) + 2048, (ty << 12) + 2048, 0};
                    if (cp->cplayer->sub_4BB8A0(kSpellSummonHorny,
                                                (int) (uintptr_t) &candidate, 0)) {
                        summonPos = candidate;
                        foundTile = true;
                    }
                }
            }
        }
    };

    searchRing(anchorX, anchorY, 0, 4);
    if (!foundTile) {
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (heart) {
            searchRing(heart->x, heart->y, 1, 3);
        }
    }

    if (!foundTile) {
        tactics->hornyRetryBackoffSet = true;
        tactics->lastHornyRetryTick = tick;
        if (shouldLogThrottled(tactics->hornySkipLogged, tactics->lastHornySkipLogTick, tick, 300u)) {
            aiLog("[smart_ai] summon-horny skip: player=%d tick=%u reason=no-valid-tile "
                  "anchor=%d,%d mana=%d",
                  cp->cplayer->f0_tagId, tick, (int) anchorX, (int) anchorY, cp->cplayer->mana);
        }
        return tendancySpeedLeft;
    }

    // Record attempt before calling fun_4BBD30 so a failed drop cannot spin every tick.
    tactics->hornyAttempted = true;
    tactics->lastHornyTick = tick;
    tactics->hornyRetryBackoffSet = false;

    int manaBefore = cp->cplayer->mana;
    int castOk = cp->cplayer->fun_4BBD30(kSpellSummonHorny, &summonPos, nullptr);
    if (castOk) {
        invalidateTickCaches(cp);
        // v26.0 (#11b + Stage 1 #2 Pro-Horny): Synchronize Call to Arms right onto Horny's summon point
        // with full fairCta* reset, fairCallToArms() gate, and tendancySpeedLeft > 1 underflow guard!
        if (fairCallToArms() && tendancySpeedLeft > 1
            && !tactics->situation.heartInDanger && (cp->flags & MCPF_CallToArmsInUse) == 0
            && cp->cplayer->fun_4BAFA0(kSpellCallToArms) == 3
            && cp->cplayer->mana >= 12000) {
            if (cp->cplayer->fun_4BBD30(kSpellCallToArms, &summonPos, nullptr)) {
                invalidateTickCaches(cp);
                cp->flags |= MCPF_CallToArmsInUse;
                cp->callToArmsPos = summonPos;
                cp->callToArmsCounter = (int) cp->removeCallToArmsAfter;
                tactics->fairCtaActive = true;
                tactics->fairCtaIsDefense = false;
                tactics->fairCtaStartTick = (int) tick;
                tactics->fairCtaTotalOriginTick = (int) tick;
                tactics->fairCtaNoEnemySinceTick = -1;
                tactics->fairCtaSawCombat = true;
                tactics->fairCtaStartLosses = tactics->totalArmyLosses;
                tactics->rollingCtaAdvances = 0;
                tactics->fairCtaTargetX = (uint16_t) (summonPos.x >> 12);
                tactics->fairCtaTargetY = (uint16_t) (summonPos.y >> 12);
                --tendancySpeedLeft;
            }
        }
        aiLog("[smart_ai] summon-horny: player=%d tick=%u summoned at %d,%d "
              "(anchor=%d,%d maxThreat=%d fighting=%d cost=%d mana=%d->%d)",
              cp->cplayer->f0_tagId, tick,
              summonPos.x >> 12, summonPos.y >> 12,
              (int) anchorX, (int) anchorY, maxThreat, fightingCount,
              spellCost, manaBefore, cp->cplayer->mana);
        return (char) std::max(0, (int) tendancySpeedLeft - 1);
    }

    aiLog("[smart_ai] summon-horny failed: player=%d tick=%u fun_4BBD30 returned 0 at %d,%d (mana=%d)",
          cp->cplayer->f0_tagId, tick, summonPos.x >> 12, summonPos.y >> 12, cp->cplayer->mana);
    return tendancySpeedLeft;
}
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

    std::vector<dk2::CRoom *> prisons;
    std::vector<dk2::CRoom *> tortureRooms;
    uint16_t roomTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(roomTag); ++guard) {
        dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
        uint16_t nextTag = room->playerRoomListNodeY;
        if (!room->destroyed && !room->beingDeleted && room->playerId == cp->cplayer->f0_tagId) {
            if (room->typeId == CRoom_typeId_Prison) prisons.push_back(room);
            else if (room->typeId == CRoom_typeId_TortureRoom) tortureRooms.push_back(room);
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
                        choice.combatScore = creatureCombatScore(creature);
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
                        aiLog("[smart_ai] prison-torture skip: player=%d tick=%u reason=no-torture-room "
                              "eligiblePrisoners=%d",
                              cp->cplayer->f0_tagId, tick, (int) candidates.size());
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
                    for (const PrisonerChoice &best : candidates) {
                        if (transfersDone >= maxTransfers || tendancySpeedLeft <= 0) break;
                        // v26.0 Wave 4H-A (#79): Prisoner split — keep Lv 1-2 fodder (Goblin/Firefly/Troll) in
                        // Prison to starve into free Skeletons when Torture racks are scarce (<= 1 free rack)
                        // instead of clogging racks needed for Lv3+ / Warlock / Mistress / BlackKnight / Heroes!
                        uint8_t bTid = best.creature->typeId;
                        bool isLowFiller = (best.level <= 2
                                            && (bTid == 7 || bTid == 10 || bTid == 12 || bTid == 32 || bTid == 33));
                        if (isLowFiller && (freeTortureRacks - transfersDone) <= 1) {
                            continue;
                        }
                        dk2::CRoom *targetTorture = nullptr;
                        dk2::Vec3i dropPos = {0, 0, 0};
                        uint8_t dropTileX = 0;
                        uint8_t dropTileY = 0;
                        for (dk2::CRoom *room : tortureRooms) {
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

                        tactics->prisonTransferAttempted = true;
                        tactics->lastPrisonTransferTick = tick;

                        cp->cplayer->fun_4BFBD0(best.creature);
                        cp->cplayer->takeThingInHand(best.creature->f0_tagId);
                        if (cp->cplayer->hasThingInHand(best.creature->f0_tagId)) {
                            uint16_t dir = 0;
                            cp->cplayer->dropThingFromHand(&dropPos, &dir);
                            if (!cp->cplayer->hasThingInHand(best.creature->f0_tagId)) {
                                invalidateTickCaches(cp);
                                ++transfersDone;
                                --tendancySpeedLeft;
                                aiLog("[smart_ai] prison-torture: player=%d tick=%u moved prisonerTag=%d "
                                      "type=%u level=%d hp=%d%% prisonTag=%d -> tortureTag=%d slab=%u,%u",
                                      cp->cplayer->f0_tagId, tick, best.creature->f0_tagId,
                                      (unsigned) best.creature->typeId, best.level, best.hpPercent,
                                      best.prison->f0_tagId, targetTorture->f0_tagId,
                                      (unsigned) dropTileX, (unsigned) dropTileY);
                                // v22.9 + v26.0 Wave 4F (#43) + Wave 4H-A (#79) + Wave 4H-B (#12):
                                // Immediate on-rack heal for low-HP valuable captives (12k mana floor for Lv4+ <=25% HP!).
                                int effRackMana = (best.level >= 4 && best.hpPercent <= 25)
                                                  ? std::min(12000, tortureHealMinMana())
                                                  : tortureHealMinMana();
                                if (tortureHealOnce() && !isLowFiller && best.hpPercent <= 35
                                    && !tactics->situation.heartInDanger
                                    && cp->cplayer->mana >= effRackMana
                                    && cp->cplayer->fun_4BAFA0(kSpellHeal) == 3
                                    && cp->cplayer->sub_4BBA40(kSpellHeal, best.creature->f0_tagId, 0)) {
                                    int mBefore = cp->cplayer->mana;
                                    if (invokeThingTargetSpell(cp, kSpellHeal, best.creature->f0_tagId)) {
                                        markTortureHealedTag(*tactics, best.creature->f0_tagId);
                                        tactics->tortureHealAttempted = true;
                                        tactics->lastTortureHealTick = tick;
                                        if (tendancySpeedLeft > 0) --tendancySpeedLeft;
                                        aiLog("[smart_ai] torture-heal: player=%d tick=%u healed prisonerTag=%d "
                                              "level=%d hp=%d%% tortureTag=%d mana=%d->%d (immediate-on-rack)",
                                              cp->cplayer->f0_tagId, tick, best.creature->f0_tagId,
                                              best.level, best.hpPercent, targetTorture->f0_tagId,
                                              mBefore, cp->cplayer->mana);
                                    }
                                }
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

    // Part B: One-time Heal (spellId = 10) on tortured prisoners inside Torture Chamber.
    if (tortureHealOnce() && tendancySpeedLeft > 0 && !tortureRooms.empty()) {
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
                        // v22.6 + v26.0 Wave 4F (#43) + Wave 4H-A (#79): Never burn 5,000 mana on torture-heal
                        // for Lv 1-2 fodder (Goblin/Firefly/Troll) — save mana & racks for VIPs / Heroes!
                        uint8_t hTid = creature->typeId;
                        bool isLowFillerHeal = (creature->level <= 2
                                                && (hTid == 7 || hTid == 10 || hTid == 12 || hTid == 32 || hTid == 33));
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

            // v18.0 "Living Keeper": Also heal valuable starving prisoners inside Prison (Biervampir signature!)
            // when TortureRoom exists (or DarkInquisitor archetype) so elite captives survive until conversion!
            if (healCandidates.empty() && !prisons.empty()
                && (!tortureRooms.empty() || tactics->archetype == PlayerTactics::KeeperArchetype::DarkInquisitor)
                && cp->cplayer->mana >= 45000 && !tactics->situation.heartInDanger) {
                for (dk2::CRoom *pr : prisons) {
                    uint16_t cTag = pr->creatureList;
                    for (int guard = 0; guard < 128 && isValidCreatureTag(cTag); ++guard) {
                        dk2::CCreature *creature = (dk2::CCreature *) dk2::sceneObjects[cTag];
                        uint16_t nextCTag = creature->roomNodeY;
                        if (creature->f3C_health > 0 && creature->creatureData
                            && cp->cplayer->fun_4BF390(creature->f24_playerId) != 0
                            && creature->roomId == pr->f0_tagId
                            && (creature->stateFlags & 0x200000) == 0
                            && !hasTortureHealedTag(*tactics, creature->f0_tagId)) {
                            int tid = creature->typeId;
                            // v21.0 NecroLord: deliberately let weak lv1-2 prisoners starve into free Skeletons!
                            if (tactics->synergy.necroWeight >= 55 && creature->level <= 2) {
                                if (nextCTag == cTag) break;
                                cTag = nextCTag;
                                continue;
                            }
                            bool valuable = (creature->level >= 3 || tid == 4 || tid == 5 || tid == 8
                                             || tid == 22 || tid == 23 || (tid >= 34 && tid <= 45)
                                             || heroConversionTier((uint8_t) tid) >= 3);
                            int hp = creatureHealthPercent(creature);
                            if (valuable && hp <= 34) {
                                TortureHealCandidate cand;
                                cand.creature = creature;
                                cand.room = pr;
                                cand.hpPercent = hp;
                                cand.level = (int) creature->level;
                                cand.combatScore = creatureCombatScore(creature);
                                healCandidates.push_back(cand);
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
                bool valuableTarget = (target.level >= 2 || heroConversionTier(target.creature->typeId) >= 3
                                       || target.creature->typeId == 4 || target.creature->typeId == 5
                                       || target.creature->typeId == 8 || target.creature->typeId == 22
                                       || target.creature->typeId == 23
                                       || (target.creature->typeId >= 34 && target.creature->typeId <= 45));
                // v22.9 + v25.0b (#6): Heal costs only ~2,500 mana — NEVER let high-level / elite prisoners
                // die on the rack just because a distant skirmish is happening elsewhere on the map!
                bool allowMinorCombatHeal = !tactics->situation.heartInDanger
                                            && (cp->cplayer->mana >= 12000
                                                || ((valuableTarget || target.hpPercent <= 30)
                                                    && cp->cplayer->mana >= tortureHealMinMana()));
                if (activeCombat && !allowMinorCombatHeal) {
                    if (shouldLogThrottled(tactics->tortureHealSkipLogged,
                                           tactics->lastTortureHealSkipLogTick, tick, 300u)) {
                        aiLog("[smart_ai] torture-heal skip: player=%d tick=%u reason=active-combat "
                              "candidates=%d",
                              cp->cplayer->f0_tagId, tick, (int) healCandidates.size());
                    }
                } else {
                    int cost = 0;
                    const char *availReason = nullptr;
                    // v26.0 Wave 4H-B (#12): Allow VIP Lv4+ captives at <=25% HP on the rack to heal from 12k mana!
                    int minReserve = (target.level >= 4 && target.hpPercent <= 25)
                                     ? std::min(12000, tortureHealMinMana())
                                     : tortureHealMinMana();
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
                            markTortureHealedTag(*tactics, target.creature->f0_tagId);
                            tactics->tortureHealAttempted = true;
                            tactics->lastTortureHealTick = tick;
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] torture-heal: player=%d tick=%u healed prisonerTag=%d "
                                  "level=%d hp=%d%% tortureTag=%d cost=%d mana=%d->%d (one-time)",
                                  cp->cplayer->f0_tagId, tick, target.creature->f0_tagId,
                                  target.level, target.hpPercent, target.room->f0_tagId,
                                  cost, manaBefore, cp->cplayer->mana);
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
    if (tactics->roomsSoldCount >= maxPerMatch) return tendancySpeedLeft;

    int interval = sellRoomIntervalTicks();
    if (tactics->sellRoomAttempted && tick >= tactics->lastSellRoomTick
        && (int32_t) (tick - tactics->lastSellRoomTick) < interval) {
        return tendancySpeedLeft;
    }

    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;

    HotPoint hotPoints[16];
    int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));

    int lairCount = 0;
    int hatcheryCount = 0;
    uint16_t roomTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(roomTag); ++guard) {
        dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
        uint16_t nextTag = room->playerRoomListNodeY;
        if (!room->destroyed && !room->beingDeleted && room->playerId == cp->cplayer->f0_tagId) {
            if (room->typeId == CRoom_typeId_unk_2) ++lairCount;
            else if (room->typeId == CRoom_typeId_Hatchery) ++hatcheryCount;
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
            if (!isProtectedRoomType(room->typeId)
                && !(room->typeId == CRoom_typeId_unk_2 && lairCount <= 1)
                && !(room->typeId == CRoom_typeId_Hatchery && hatcheryCount <= 1)) {
                int dx = (int) room->centrePos.x - (int) heart->x;
                int dy = (int) room->centrePos.y - (int) heart->y;
                int distSq = dx * dx + dy * dy;
                bool nearThreat = isTileNearAnyHotPoint(room->centrePos.x, room->centrePos.y,
                                                        hotPoints, hotCount, 8)
                                  || (room->gameTickStartFight > 0
                                      && tick >= (uint32_t) room->gameTickStartFight
                                      && (tick - (uint32_t) room->gameTickStartFight) <= 300u);

                if (distSq < minDistSq) {
                    // v26.0 Wave 4H-A (#70): Silently skip near-Heart rooms (kills 833 spam log lines!).
                } else if (capturedOnly && !captured) {
                    // Not captured, skip silently.
                } else if (requireThreat && !nearThreat) {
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
        ++tactics->roomsSoldCount;
        invalidateTickCaches(cp);
        tactics->lastAiRoomSaleTick = tick;
        --tendancySpeedLeft;
        aiLog("[smart_ai] sell-room: player=%d tick=%u roomTag=%d type=%u(%s) centre=%u,%u "
              "slabs=%d/%d captured=%d threat=%d distSq=%d gold=%d->%d soldCount=%d/%d",
              cp->cplayer->f0_tagId, tick, soldRoomTag, (unsigned) soldRoomType,
              friendlyRoomName(soldRoomType), (unsigned) centreX, (unsigned) centreY,
              soldSlabs, (int) slabs.size(), (int) bestCaptured, (int) bestThreat, bestDistSq,
              goldBefore, cp->cplayer->money, tactics->roomsSoldCount, maxPerMatch);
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

    void collectFreeIdleImps(dk2::MyComputerPlayer *cp, const HotPoint *hotPoints, int hotCount,
                             std::vector<dk2::CCreature *> &outImps) {
        outImps.clear();
        if (!cp || !cp->cplayer) return;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int guard = 0;
        for (dk2::CCreature *c = (dk2::CCreature *) getSceneObjectSafe(cp->cplayer->ownedCreature_first);
             c && guard < 512;
             ++guard) {
            uint16_t nextTag = c->fC_playerNodeY;
            if (c->creatureData && isWorker(c)
                && c->f3C_health > 0
                && c->_belongsTo((int16_t) myTag)
                && !cp->cplayer->hasThingInHand(c->f0_tagId)
                && c->carryingId == 0 && c->draggingId == 0
                && c->isInBattleFlag == 0
                && (c->stateFlags & 0x00200001u) == 0
                && c->cstate.currentStateId != 51
                && c->cstate.currentStateId != 52
                && c->cstate.currentStateId != 193
                && c->cstate.currentStateId != 0xD8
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
        if (!world || !thing) return false;
        dk2::CRoom *rooms = world->rooms.CRoom_arr_p;
        if (!rooms) return false;
        int limit = (int) patch::override_max_room_count::getLimit() * 7;

        int bestDistSq = INT32_MAX;
        bool found = false;
        for (int i = 0; i < limit; ++i) {
            const dk2::CRoom *room = &rooms[i];
            if (room->f0_tagId == 0 || room->typeId != targetRoomType) continue;
            if (room->playerId != playerTagId || room->destroyed || room->beingDeleted) continue;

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
        }
        return found;
    }

    bool findLooseGoldDropTile(dk2::MyComputerPlayer *cp, dk2::CObject *obj,
                               uint16_t &outX, uint16_t &outY, const char *&outDestName) {
        outDestName = "none";
        if (!cp || !cp->world || !cp->cplayer || !obj) return false;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int gx = (int) (obj->f16_pos.x >> 12);
        int gy = (int) (obj->f16_pos.y >> 12);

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
            bool ecIsUnconscious = (ec->cstate.currentStateId == 0xD8);
            bool ecValidFlags = ecIsUnconscious
                                ? ((ec->stateFlags & 0x00000001u) == 0 && !other->hasThingInHand(ec->f0_tagId))
                                : ((ec->stateFlags & 0x00200001u) == 0);
            bool ecInOwnCaptiveRoom = (ec->cstate.currentStateId == 0x4C)
                                      || (ec->turncoatTimer != 0)
                                      || (ec->chickenTimer != 0);
            if (!ecInOwnCaptiveRoom && isValidRoomTag(ec->roomId)) {
                const dk2::CRoom *er = (const dk2::CRoom *) dk2::sceneObjects[ec->roomId];
                if (er && er->playerId == myTag
                    && (er->typeId == CRoom_typeId_Prison || er->typeId == CRoom_typeId_TortureRoom)) {
                    ecInOwnCaptiveRoom = true;
                }
            }
            if (ec->creatureData && ec->f3C_health > 0 && ecValidFlags && !ecInOwnCaptiveRoom) {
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
                    ve.unconscious = (ec->cstate.currentStateId == 0xD8);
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
                if (isWorker(c) && c->f3C_health > 0 && c->cstate.currentStateId != 0xD8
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
    bool canChickenStraggler = !bestTarget->worker
                               && !isCreatureImmuneToChicken(bestTarget->creature)
                               && bestTarget->level >= 4 && bestTarget->hpPct >= 60
                               && countOwnCombatNearTile(cp, bestTarget->tx, bestTarget->ty, 5) > 0;
    int chickenStragReserve = std::max(minReserve, 12000);
    if (preferBoltForCapture
        && canPlayerCastSpellNow(cp, kSpellThunderbolt, minReserve, spellCost, availReason)) {
        chosenSpell = kSpellThunderbolt;
    } else if (smartSpellValue() && canChickenStraggler && bestTarget->level >= 5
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
            && (c->stateFlags & 0x00200001u) == 0 && c->cstate.currentStateId != 0xD8) {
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
                && (ec->stateFlags & 0x00200001u) == 0 && ec->cstate.currentStateId != 0xD8) {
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
            && c->cstate.currentStateId != 0xD8
            && !creatureIsRecovering(c)
            && !isWoundedRecoveryActive(cp, c)
            && !wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, c->f0_tagId, tick, effPreserveCd)) {
            int tx = (int) (c->f16_pos.x >> 12);
            int ty = (int) (c->f16_pos.y >> 12);
            if (tx >= 0 && ty >= 0 && cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                uint16_t tileOwner = me ? (me->_playerIdFFF & 0x0FFFu) : 0;
                if (tileOwner != myTag && !isInsideFriendlyCallToArms(cp, *tactics, tx, ty)) {
                    int distFromHeart = std::max(std::abs(tx - (int) heart->x), std::abs(ty - (int) heart->y));
                    bool onEnemyTile = isHostileKeeperId(cp, tileOwner);

                    int allies = 0;
                    for (const UnitPos &up : ownCombat) {
                        if (up.tag == c->f0_tagId) continue;
                        if (std::max(std::abs(up.x - tx), std::abs(up.y - ty)) <= 5) ++allies;
                    }
                    int enemies = 0;
                    for (const UnitPos &ep : visibleHostiles) {
                        if (std::max(std::abs(ep.x - tx), std::abs(ep.y - ty)) <= 6) ++enemies;
                    }

                    int hpPct = creatureHealthPercent(c);
                    bool worker = isWorker(c);
                    bool friendlyCtaActive = ((cp->flags & MCPF_CallToArmsInUse) != 0) || tactics->fairCtaActive;
                    const char *reason = nullptr;
                    int prio = 0;

                    // v16.0 Phase 1 + v26.0 Wave 4H-A (#71): Stop sabotaging our own CTA waves & imp-room-raid Imps!
                    if (worker) {
                        if (allies == 0 && enemies > 0
                            && (onEnemyTile || distFromHeart > maxDist / 2 || hpPct <= hpThreshold)) {
                            // v25.0 + Wave 4H-A (#71): Never immediately recall a healthy (>=80% HP) imp-room-raid
                            // Imp (recorded in selfPreserveCooldowns for 180t) or peaceful border Imp!
                            if (onEnemyTile && hpPct >= 80
                                && wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, c->f0_tagId, tick, 240u)) {
                                reason = nullptr;
                            } else {
                                reason = onEnemyTile ? "imp-enemy-tile" : "imp-isolated-threat";
                                prio = 250 + (100 - hpPct) + enemies * 25 + (onEnemyTile ? 60 : 0);
                            }
                        }
                    } else if (allies <= 1 && (distFromHeart > maxDist || onEnemyTile)) {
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

        if (!isWorker(cand.creature) && cand.hpPct <= hpThreshold) {
            WoundedMoveResult res;
            if (moveWoundedToRecovery(cp, cand.creature, res) && res.moved) {
                moved = true;
                destX = res.tileX;
                destY = res.tileY;
                destName = res.usedRoom ? recoveryRoomName(res.roomType) : "Heart";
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

    bool postSkirmish = isPostSkirmishWindowActive(tactics, tick);
    bool hungryGold = patch::smart_ai::smartDigLogistics()
                      && (cp->cplayer->money < 3000
                          || tactics->activePattern == PlayerTactics::TacticalPattern::ResourcePush);
    int interval = (postSkirmish || hungryGold) ? std::max(15, looseGoldIntervalTicks() / 2) : looseGoldIntervalTicks();
    if (tactics->looseGoldAttempted && tick >= tactics->lastLooseGoldTick
        && (int32_t) (tick - tactics->lastLooseGoldTick) < interval) {
        return tendancySpeedLeft;
    }
    tactics->looseGoldAttempted = true;
    tactics->lastLooseGoldTick = tick;

    // v19.9: Stop 20-39x infinite loose-gold-pickup loops when Treasury is full or Heart is at its 16k cap!
    RoomInventory lgInv;
    collectRoomInventory(cp, lgInv);
    if (lgInv.treasury.rooms == 0 && cp->cplayer->money >= 15500) {
        return tendancySpeedLeft;
    }
    if (lgInv.treasury.rooms > 0 && lgInv.treasury.capacity > 0
        && lgInv.treasury.used >= lgInv.treasury.capacity
        && cp->cplayer->money >= 15500 + lgInv.treasury.slabs * 2500) {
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
                        && obj->unionData.l40_gold.goldHeld >= minGold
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
                            if ((onOwnTile || isNearOwnTerritory(cp->world, myTag, gx, gy, 2))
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
        // v19.9: Never pick up a gold pile and drop it right back onto the exact same tile/Heart perimeter!
        if (std::max(std::abs((int) cand.tx - (int) destX), std::abs((int) cand.ty - (int) destY)) <= 2) {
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
            if (isWorker(c) && c->f3C_health > 0 && c->cstate.currentStateId != 0xD8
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
        if (bestImp && findValidDropTileAroundPoint(cp->world, myTag, bestImp,
                                                    cand.tx, cand.ty, 2, dropX, dropY)) {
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
// v11.1 Stage 1: Contextual Strategy Getters, Friendly-Slap Guard & Room Geometry Fix
// ============================================================================

bool patch::smart_ai::smartContextualStrategy() {
    return o_smart_contextual_strategy.get();
}

bool patch::smart_ai::smartRoomGeometryFix() {
    return o_smart_room_geometry_fix.get();
}

int patch::smart_ai::roomGeometryIntervalTicks() {
    return std::clamp(o_room_geometry_interval_ticks.get(), 60, 2400);
}

bool patch::smart_ai::preventFriendlySlap() {
    return o_prevent_friendly_slap.get();
}

void patch::smart_ai::logFriendlySlapBlocked(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !preventFriendlySlap() || !cp || !cp->cplayer || !cp->world) return;
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    uint32_t tick = cp->world->getGameTick();

    if (!g_aiState.preventSlapInitLogged) {
        g_aiState.preventSlapInitLogged = true;
        aiLog("[smart_ai] prevent-friendly-slap enabled: blocking MyComputerPlayer::fun_502F00 "
              "(0x00502F00, GameAction 0x3E)");
    }
    if (!tactics) return;
    ++tactics->slapBlockedCount;
    if (shouldLogThrottled(tactics->slapBlockLogSet, tactics->lastSlapBlockLogTick, tick, 1200u)) {
        aiLog("[smart_ai] prevent-friendly-slap: player=%d tick=%u blocked fun_502F00 (0x3E slap) count=%d",
              (int) cp->cplayer->f0_tagId, tick, tactics->slapBlockedCount);
    }
}

char patch::smart_ai::tickRoomGeometryRepair(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartRoomGeometryFix()) return tendancySpeedLeft;
    if (!cp || !cp->cplayer || !cp->world || !isActiveComputerPlayer(cp->cplayer) || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (!g_aiState.roomGeoInitLogged) {
        g_aiState.roomGeoInitLogged = true;
        aiLog("[smart_ai] smart-room-geometry-fix enabled: interval=%d ticks (3x3-core check + expand/dig/sell)",
              roomGeometryIntervalTicks());
    }

    int interval = roomGeometryIntervalTicks();
    if (tactics->roomGeoAttempted && tick >= tactics->lastRoomGeoTick
        && (int32_t) (tick - tactics->lastRoomGeoTick) < interval) {
        return tendancySpeedLeft;
    }
    tactics->roomGeoAttempted = true;
    tactics->lastRoomGeoTick = tick;

    if (tactics->situation.heartInDanger) {
        return tendancySpeedLeft;
    }

    uint16_t myTag = cp->cplayer->f0_tagId;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    if (mapW <= 4 || mapH <= 4) return tendancySpeedLeft;

    int activeBuildRoom = (getTask(cp) >= 1 && getTask(cp) <= 3)
                          ? (int) (cp->currentRoomToBuild & 0x7Fu)
                          : 0;
    bool paydayTight = (smartMacroStrategy() && tactics->paydayTight)
                       || (smartProactiveStrategy() && tactics->proactiveCashTight);
    bool paydayBudget = smartPaydayRoomBudget();
    bool wkspBudgetGuard = smartWorkshopBudgetGuard();
    bool holdForFirstWorkshop = false;
    bool holdForFirstTorture = false;
    bool holdForFirstGraveyard = false;
    int lairDemand = 0;
    int desiredLairSlabs = 9;
    int curLairSlabs = 0;
    int curLairCap = 0;
    int desiredTreasurySlabs = 9;
    int maxTreasurySlabs = (tactics->archetype == PlayerTactics::KeeperArchetype::GoldenTycoon) ? 16 : 12;
    int curTreasurySlabs = 0;
    int curTreasuryCap = 0;
    int curPrisonUsed = 0;
    int curPrisonCap = 0;
    if (paydayBudget || wkspBudgetGuard) {
        PlayerEconomyStats geoStats = computePlayerEconomyStats(cp->world, cp->cplayer);
        RoomInventory geoInv;
        collectRoomInventory(cp, geoInv);
        curPrisonUsed = geoInv.prison.used;
        curPrisonCap = geoInv.prison.capacity;
        if (wkspBudgetGuard && hasLibraryOrUnavailable(cp, geoInv) && geoInv.workshop.rooms == 0
            && cp->cplayer->fun_4BAB20(CRoom_typeId_Workshop) == 3
            && cp->cplayer->money < 14000) {
            holdForFirstWorkshop = true;
        }
        // v26.0 Wave 4G (#48) + Wave 4H-A (#58): Unified TortureRoom hold BEFORE room loop —
        // strictly keeps money >= 2,500g when curPrisonUsed >= 1 (preserving +105% conversions!),
        // and holds preventively from money >= 5,000g when Prison exists with 0 prisoners (< 14,500g)!
        if (geoInv.prison.rooms > 0 && geoInv.torture.rooms == 0
            && cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) == 3
            && !isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom)
            && cp->cplayer->money < 14500
            && ((curPrisonUsed >= 1 && cp->cplayer->money >= 2500)
                || (curPrisonUsed == 0 && cp->cplayer->money >= 5000))) {
            holdForFirstTorture = true;
        }
        // v26.0 Wave 4H-A (#58): Safe holdForFirstGraveyard (18,000g 3x3 — fixes 0/51 Graveyards!)
        // strictly guarded so it NEVER delays core rooms (Library/Workshop/CombatPit/Torture), Lair beds,
        // full Library bookcases, or Payday!
        bool lairBedEmergencyGeo = (geoInv.lair.capacity > 0
                                    && (std::max(geoInv.lair.used, geoStats.combatCount + geoInv.prison.used) + 1 >= geoInv.lair.capacity));
        bool libBookcaseFullGeo = (geoInv.library.rooms > 0 && playerHasPendingResearch(cp)
                                   && !hasFreeLibraryBookcaseSlotCached(cp));
        bool coreRoomsOnlineForGy = (geoInv.library.rooms > 0
                                     && (geoInv.workshop.rooms > 0 || isRoomBuildDisabled(cp, CRoom_typeId_Workshop))
                                     && (geoInv.combatPit.rooms > 0 || isRoomBuildDisabled(cp, CRoom_typeId_CombatPit))
                                     && (geoInv.torture.rooms > 0 || geoInv.prison.rooms == 0
                                         || isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom)));
        if (smartEndgameEconomy() && coreRoomsOnlineForGy
            && !lairBedEmergencyGeo && !libBookcaseFullGeo && !paydayTight
            && geoInv.graveyard.rooms == 0
            && cp->cplayer->fun_4BAB20(CRoom_typeId_Graveyard) == 3
            && !isRoomBuildDisabled(cp, CRoom_typeId_Graveyard)
            && cp->cplayer->money >= 8000 && cp->cplayer->money < 18500) {
            holdForFirstGraveyard = true;
        }
        if (paydayBudget) {
            // v15.6: include prisoners sitting in Prison as anticipated Lair demand so beds are ready
            // when converted Heroes / enemies join our army!
            lairDemand = std::max(geoInv.lair.used, geoStats.combatCount + geoInv.prison.used);
            desiredLairSlabs = (lairDemand >= 16) ? 25 : ((lairDemand >= 10) ? 20 : ((lairDemand >= 6) ? 16 : 9));
            curLairSlabs = geoInv.lair.slabs;
            curLairCap = geoInv.lair.capacity;
            curTreasurySlabs = geoInv.treasury.slabs;
            curTreasuryCap = geoInv.treasury.capacity;
            int curGold = cp->cplayer->money;
            int goldNeed = std::max(curGold + 4000, geoStats.totalWage * 2);
            // v24.0/v25.0: Cap Treasury at 12 slabs (16 for GoldenTycoon) so bases stay clean & compact.
            desiredTreasurySlabs = (goldNeed >= 26000) ? maxTreasurySlabs : 9;
            tactics->lairExpandBlocked = false;
        }
    }

    // v24.2 + v26.0 Stage 1 #3 & Wave 4B #21 Phase 1: Restore 4-corner slabs OR cleanly sell temporary
    // 16/24-slab outer ring once the Elite has arrived (checked via stock DK2 flag @ CPlayer+0xFCE+id*4 AND live roster!).
    if (tactics->activeElitePattern != 0) {
        static const uint8_t kPatEliteId[10] = {0u, 34u, 35u, 37u, 39u, 40u, 38u, 43u, 44u, 41u};
        static const char *const kPatEliteName[10] = {
            "None", "Almeric", "Knud", "Bane", "Furnace", "Gervaise", "Dominique", "Kaleb", "Zachariah", "Bloz"
        };
        uint8_t pat = (tactics->activeElitePattern <= 9u) ? tactics->activeElitePattern : 1u;
        uint8_t targetEliteId = kPatEliteId[pat];
        const char *eliteName = kPatEliteName[pat];
        uint32_t engineAttrFlag = *(const uint32_t *) ((const uint8_t *) cp->cplayer + 0xFCEu + (size_t) targetEliteId * 4u);
        int liveEliteCount = 0;
        for (dk2::CCreature *ec : safeOwnedCreatures(cp->cplayer)) {
            if (ec && ec->f3C_health > 0 && ec->typeId == targetEliteId) ++liveEliteCount;
        }
        // v26.0 Wave 4H-B (#15 — binary-verified @ DKII-DX.exe 0x004B7919 / 0x004DD10C):
        // sub_4DCF50 sets CPlayer::creaturesUsed[id]=1 STRICTLY AFTER createCreature2 succeeds, while stock v1.70
        // replaces the Elite typeId with baseTypeId (e.g., 35 Knud -> 10 Troll) when flag 0x08000000 is set!
        // Restore corners cleanly +60t after engineAttrFlag flips (or immediately if liveEliteCount > 0 in mods).
        if (engineAttrFlag != 0u && liveEliteCount == 0 && tactics->eliteFlagDetectedTick == 0u) {
            tactics->eliteFlagDetectedTick = tick;
        }
        bool flagSpawnGraceDone = (engineAttrFlag != 0u && tactics->eliteFlagDetectedTick != 0u
                                   && tick >= tactics->eliteFlagDetectedTick
                                   && (tick - tactics->eliteFlagDetectedTick) >= 60u);
        bool arrived = (liveEliteCount > 0 || flagSpawnGraceDone);
        bool timedOut = (tick >= tactics->elitePatternStartTick
                         && (tick - tactics->elitePatternStartTick) >= 2400u);
        if (arrived || timedOut) {
            if (tactics->eliteTeardownStartTick == 0u) {
                tactics->eliteTeardownStartTick = tick;
            }
            bool teardownExpired = (tick >= tactics->eliteTeardownStartTick
                                    && (tick - tactics->eliteTeardownStartTick) >= 600u);
            int restored = 0;
            int deferredOccupied = 0;
            int nTiles = std::clamp((int) tactics->eliteTileCount, 0, 24);
            if (nTiles == 0) nTiles = 4;
            int baseCost = tactics->eliteRestoreToBase ? roomSlabCost(cp->world, (int) tactics->eliteBaseRoomType) : 0;
            for (int ci = 0; ci < nTiles; ++ci) {
                int cx = (int) tactics->eliteCornerX[ci];
                int cy = (int) tactics->eliteCornerY[ci];
                if (cx < 2 || cy < 2 || cx >= mapW - 2 || cy >= mapH - 2) continue;
                dk2::MyMapElement *cme = cp->world->v_getMapElem(cx, cy);
                uint16_t crId = cme ? (uint16_t) (cme->_roomIdFFF & 0x0FFFu) : 0u;
                // For temporary ring/frame teardown (!eliteRestoreToBase), skip slabs belonging to a currently
                // occupied temporary Lair/Prison/TortureRoom during the +600t grace window so we don't evict beds/prisoners!
                if (!tactics->eliteRestoreToBase) {
                    if (crId == 0u) continue;
                    if (!teardownExpired && isValidRoomTag(crId)) {
                        const dk2::CRoom *cr = (const dk2::CRoom *) dk2::sceneObjects[crId];
                        if (cr && cr->playerId == myTag
                            && (cr->typeId == CRoom_typeId_unk_2 || cr->typeId == CRoom_typeId_Prison
                                || cr->typeId == CRoom_typeId_TortureRoom)
                            && (cr->usedCapacity > 0u || cr->creatureList != 0u)) {
                            ++deferredOccupied;
                            continue;
                        }
                    }
                }
                if (cp->world->fun_5092B0(cx, cy, (int16_t) myTag)) {
                    cp->world->rooms.sub_4F0840(cx, cy, cx, cy);
                    cp->cplayer->destroyRoom(cx, cy, 1);
                    cp->world->rooms.sub_4F09B0((uint32_t) cx, (uint32_t) cy, (uint32_t) cx, (uint32_t) cy);
                    if (!tactics->eliteRestoreToBase) ++restored;
                }
                if (tactics->eliteRestoreToBase && (baseCost <= 0 || cp->cplayer->money >= baseCost)) {
                    if (cp->cplayer->fun_4C5B40((uint32_t) cx, (uint32_t) cy,
                                                (int) tactics->eliteBaseRoomType, 0, 0)) {
                        ++restored;
                    }
                }
            }
            if (deferredOccupied > 0 && !teardownExpired) {
                if (restored > 0) {
                    invalidateTickCaches(cp);
                    --tendancySpeedLeft;
                }
                return tendancySpeedLeft;
            }
            bool wasRestoreToBase = tactics->eliteRestoreToBase;
            tactics->eliteAttractedMask |= (uint16_t) (1u << (pat - 1u));
            tactics->activeElitePattern = 0u;
            tactics->eliteBaseRoomTag = 0u;
            tactics->eliteFlagDetectedTick = 0u;
            tactics->eliteTeardownStartTick = 0u;
            tactics->eliteTileCount = 0u;
            tactics->eliteRestoreToBase = true;
            invalidateTickCaches(cp);
            --tendancySpeedLeft;
            aiLog("[smart_ai] elite-attract: player=%d tick=%u %s %s(id=%u,flag=%u,live=%d) -> %s %d/%d slabs (%s)",
                  (int) myTag, tick, arrived ? "ARRIVED" : "TIMEOUT", eliteName, (unsigned) targetEliteId,
                  engineAttrFlag, liveEliteCount,
                  wasRestoreToBase ? "restored" : "cleaned-ring",
                  restored, nTiles, friendlyRoomName((int) tactics->eliteBaseRoomType));
            return tendancySpeedLeft;
        }
    }

    // v24.2 + v26.0 (#14 + #21 + Wave 4H-A #55) Phase 2: Fair Official DK2 Elite Creature Patterns (verified @ 0x006A1998):
    //   5x5+4 corners: Almeric(34), Knud(35), Bane(37), Furnace(39), Gervaise(40)
    //   5x5/7x7 ring/frame (rich late-game): Dominique(38), Kaleb(43), Zachariah(44), Bloz(41)
    // Never start building a pattern if army exceeds Portal cap (e.g. 20/12 from Skeletons/conversions!)
    // or is at Portal cap with 0 Lv<=3 cull candidates!
    // v26.0 Wave 4H-C (#2 P0): On Skirmish maps cp->cplayer->maxCreatures is 0 — derive honest Portal cap
    // from owned Entrance count (std::max(15, ownedPortals * 15)) instead of std::max(1, 0) == 1!
    bool elitePortalRoomAvailable = true;
    if (tendancySpeedLeft > 0 && tactics->activeElitePattern == 0u
        && !tactics->situation.heartInDanger && cp->cplayer->money >= 2500) {
        int livingCombatEl = countLivingCombatCreatures(cp);
        int rawCapEl = (int) cp->cplayer->maxCreatures;
        int portalCapEl = rawCapEl;
        if (portalCapEl <= 0) {
            int ownedPortalsEl = 0;
            uint16_t rtEl = cp->cplayer->roomList;
            for (int g = 0; g < 128 && isValidRoomTag(rtEl); ++g) {
                dk2::CRoom *rmEl = (dk2::CRoom *) dk2::sceneObjects[rtEl];
                if (!rmEl) break;
                if (!rmEl->destroyed && !rmEl->beingDeleted && rmEl->typeId == CRoom_typeId_Entrance) {
                    ++ownedPortalsEl;
                }
                if (rmEl->playerRoomListNodeY == rtEl) break;
                rtEl = rmEl->playerRoomListNodeY;
            }
            portalCapEl = std::max(15, std::max(1, ownedPortalsEl) * 15);
        }
        if (livingCombatEl > portalCapEl) {
            elitePortalRoomAvailable = false;
        } else if (livingCombatEl == portalCapEl) {
            bool hasCullCandLv3 = false;
            for (dk2::CCreature *ec : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(ec) || !ec->_belongsTo((int16_t) myTag)) continue;
                if ((ec->creatureData->flags & 0x4000) != 0) continue;
                uint8_t etid = ec->typeId;
                if (ec->level <= 3 && (etid == 12 || etid == 32 || etid == 7 || etid == 33 || etid == 10)) {
                    hasCullCandLv3 = true;
                    break;
                }
            }
            if (!hasCullCandLv3) elitePortalRoomAvailable = false;
        }
    }
    if (elitePortalRoomAvailable && tendancySpeedLeft > 0 && tactics->activeElitePattern == 0u
        && !tactics->situation.heartInDanger && cp->cplayer->money >= 2500) {
        dk2::CRoom *entChk = nullptr;
        if (cp->cplayer->findRoomOfType(CRoom_typeId_Entrance, &entChk) != 0 && entChk && !entChk->destroyed) {
            struct EliteSpec {
                uint8_t patternId;
                uint8_t eliteTypeId;
                uint8_t baseRoom;
                uint8_t cornerRoom;
                const char *name;
            };
            static const EliteSpec kSpecs[5] = {
                {1u, 34u, CRoom_typeId_Library,  CRoom_typeId_unk_2,    "Almeric"},  // 5x5 Library + 4 Lair corners
                {2u, 35u, CRoom_typeId_Workshop, CRoom_typeId_unk_2,    "Knud"},     // 5x5 Workshop + 4 Lair corners
                {3u, 37u, CRoom_typeId_Prison,   CRoom_typeId_Treasury, "Bane"},     // 5x5 Prison + 4 Treasury corners
                {4u, 39u, CRoom_typeId_unk_7,    CRoom_typeId_unk_2,    "Furnace"},  // 5x5 Training + 4 Lair corners
                {5u, 40u, CRoom_typeId_Casino,   CRoom_typeId_Treasury, "Gervaise"}, // 5x5 Casino + 4 Treasury corners
            };
            for (const EliteSpec &sp : kSpecs) {
                uint16_t bit = (uint16_t) (1u << (sp.patternId - 1u));
                if ((tactics->eliteAttractedMask & bit) != 0) continue;
                uint32_t alreadyAttr = *(const uint32_t *) ((const uint8_t *) cp->cplayer + 0xFCEu + (size_t) sp.eliteTypeId * 4u);
                if (alreadyAttr != 0u) {
                    tactics->eliteAttractedMask |= bit;
                    continue;
                }
                if (cp->cplayer->fun_4BAB20(sp.cornerRoom) != 3) continue;
                dk2::CRoom *baseRm = nullptr;
                if (cp->cplayer->findRoomOfType((char) sp.baseRoom, &baseRm) == 0 || !baseRm
                    || baseRm->destroyed || baseRm->beingDeleted || baseRm->size < 21u) {
                    continue;
                }
                int cornerPlayerAndRoom = (int) myTag | ((int) sp.cornerRoom << 16);
                int rCx = (int) baseRm->centrePos.x, rCy = (int) baseRm->centrePos.y;
                int foundX0 = -1, foundY0 = -1;
                for (int y0 = std::max(2, rCy - 4); y0 <= std::min(mapH - 7, rCy) && foundX0 < 0; ++y0) {
                    for (int x0 = std::max(2, rCx - 4); x0 <= std::min(mapW - 7, rCx) && foundX0 < 0; ++x0) {
                        bool cross21Ok = true;
                        for (int dy = 0; dy < 5 && cross21Ok; ++dy) {
                            for (int dx = 0; dx < 5; ++dx) {
                                bool isCorner = ((dx == 0 || dx == 4) && (dy == 0 || dy == 4));
                                if (isCorner) continue;
                                dk2::MyMapElement *me = cp->world->v_getMapElem(x0 + dx, y0 + dy);
                                if (!me || (me->_roomIdFFF & 0x0FFFu) != baseRm->f0_tagId) {
                                    cross21Ok = false;
                                    break;
                                }
                            }
                        }
                        if (!cross21Ok) continue;
                        int cxArr[4] = {x0, x0 + 4, x0, x0 + 4};
                        int cyArr[4] = {y0, y0, y0 + 4, y0 + 4};
                        bool cornersOk = true;
                        for (int ci = 0; ci < 4; ++ci) {
                            dk2::MyMapElement *cme = cp->world->v_getMapElem(cxArr[ci], cyArr[ci]);
                            if (!cme) { cornersOk = false; break; }
                            // v24.2 (verified @ 0x004DD1D6): DK2 checks `cornerRoom->size == 1`!
                            // Reject corner if orthogonally adjacent to another room of type `sp.cornerRoom` (would merge to size > 1!).
                            static const int kAdj4[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
                            for (int ad = 0; ad < 4; ++ad) {
                                dk2::MyMapElement *ame = cp->world->v_getMapElem(cxArr[ci] + kAdj4[ad][0], cyArr[ci] + kAdj4[ad][1]);
                                uint16_t arId = ame ? (uint16_t) (ame->_roomIdFFF & 0x0FFFu) : 0u;
                                if (arId != 0 && isValidRoomTag(arId)) {
                                    const dk2::CRoom *ar = (const dk2::CRoom *) dk2::sceneObjects[arId];
                                    if (ar && ar->playerId == myTag && ar->typeId == sp.cornerRoom) {
                                        cornersOk = false;
                                        break;
                                    }
                                }
                            }
                            if (!cornersOk) break;
                            uint16_t crId = (uint16_t) (cme->_roomIdFFF & 0x0FFFu);
                            if (crId == baseRm->f0_tagId) {
                                if (!cp->world->fun_5092B0(cxArr[ci], cyArr[ci], (int16_t) myTag)) {
                                    cornersOk = false; break;
                                }
                            } else if (crId != 0) {
                                const dk2::CRoom *cr = isValidRoomTag(crId) ? (const dk2::CRoom *) dk2::sceneObjects[crId] : nullptr;
                                if (!cr || cr->playerId != myTag || cr->typeId != sp.cornerRoom) {
                                    cornersOk = false; break;
                                }
                            } else {
                                if (!cp->world->v_sub_509280(cxArr[ci], cyArr[ci], cornerPlayerAndRoom, (int) sp.cornerRoom)) {
                                    cornersOk = false; break;
                                }
                            }
                        }
                        if (cornersOk) {
                            foundX0 = x0;
                            foundY0 = y0;
                        }
                    }
                }
                if (foundX0 >= 0) {
                    int cornerCost = roomSlabCost(cp->world, (int) sp.cornerRoom);
                    if (cornerCost > 0 && cp->cplayer->money < cornerCost * 4 + std::max(2000, tactics->paydayProtectedBuffer)) {
                        continue;
                    }
                    int cxArr[4] = {foundX0, foundX0 + 4, foundX0, foundX0 + 4};
                    int cyArr[4] = {foundY0, foundY0, foundY0 + 4, foundY0 + 4};
                    bool builtOk[4] = {};
                    bool destroyedBase[4] = {};
                    int builtCorners = 0;
                    for (int ci = 0; ci < 4; ++ci) {
                        dk2::MyMapElement *cme = cp->world->v_getMapElem(cxArr[ci], cyArr[ci]);
                        uint16_t crId = cme ? (uint16_t) (cme->_roomIdFFF & 0x0FFFu) : 0u;
                        if (crId == baseRm->f0_tagId) {
                            cp->world->rooms.sub_4F0840(cxArr[ci], cyArr[ci], cxArr[ci], cyArr[ci]);
                            cp->cplayer->destroyRoom(cxArr[ci], cyArr[ci], 1);
                            cp->world->rooms.sub_4F09B0((uint32_t) cxArr[ci], (uint32_t) cyArr[ci],
                                                        (uint32_t) cxArr[ci], (uint32_t) cyArr[ci]);
                            destroyedBase[ci] = true;
                            crId = 0u;
                        }
                        if (crId == 0u) {
                            if (cp->cplayer->fun_4C5B40((uint32_t) cxArr[ci], (uint32_t) cyArr[ci],
                                                        (int) sp.cornerRoom, 0, 0)) {
                                builtOk[ci] = true;
                                ++builtCorners;
                            }
                        } else {
                            ++builtCorners;
                        }
                        tactics->eliteCornerX[ci] = (uint8_t) cxArr[ci];
                        tactics->eliteCornerY[ci] = (uint8_t) cyArr[ci];
                    }
                    // Atomic rollback on partial failure (never burn eliteAttractedMask or leave broken corners!):
                    if (builtCorners < 4) {
                        for (int ci = 0; ci < 4; ++ci) {
                            if (builtOk[ci]) {
                                cp->world->rooms.sub_4F0840(cxArr[ci], cyArr[ci], cxArr[ci], cyArr[ci]);
                                cp->cplayer->destroyRoom(cxArr[ci], cyArr[ci], 1);
                                cp->world->rooms.sub_4F09B0((uint32_t) cxArr[ci], (uint32_t) cyArr[ci],
                                                            (uint32_t) cxArr[ci], (uint32_t) cyArr[ci]);
                            }
                            if (destroyedBase[ci]) {
                                cp->cplayer->fun_4C5B40((uint32_t) cxArr[ci], (uint32_t) cyArr[ci],
                                                        (int) sp.baseRoom, 0, 0);
                            }
                        }
                        invalidateTickCaches(cp);
                        continue;
                    }
                    tactics->activeElitePattern = sp.patternId;
                    tactics->eliteBaseRoomType = sp.baseRoom;
                    tactics->eliteCornerRoomType = sp.cornerRoom;
                    tactics->eliteBaseRoomTag = baseRm->f0_tagId;
                    tactics->elitePatternStartTick = tick;
                    tactics->eliteTileCount = 4u;
                    tactics->eliteRestoreToBase = true;
                    invalidateTickCaches(cp);
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] elite-attract: player=%d tick=%u BUILT 5x5 %s(%d,%d) + %d/4 %s corners for %s(id=%u)!",
                          (int) myTag, tick, friendlyRoomName((int) sp.baseRoom), foundX0, foundY0,
                          builtCorners, friendlyRoomName((int) sp.cornerRoom), sp.name, (unsigned) sp.eliteTypeId);
                    return tendancySpeedLeft;
                }
            }

            // v26.0 (#14b + Stage 1 #3 + Wave 4B #21) Rich Late-Game Ring/Frame Elites (zero spellbook loss,
            // atomic builtOk[24] rollback on partial failure, Payday buffer guard, clean tear-down!):
            //   6 = Dominique(38): 3x3 Prison + 16 Torture ring (DarkInquisitor/CrimsonAssassin or gold>=45k)
            //   7 = Kaleb(43):     5x5 CombatPit + 24 Training ring (gold>=38k)
            //   8 = Zachariah(44): 5x5 Temple + 7 Trs(L) + 7 Trn(R) + 5 Lai(T) + 5 Tor(B) (gold>=32k)
            //   9 = Bloz(41):      5x5 Hatchery + 24 Workshop ring (gold>=32k, verified @ 0x006A1998!)
            // v26.0 Wave 4H-B (#64): Allow 5x5 Dominique(38) ring around existing 3x3 Prison from 26,000g!
            if (cp->cplayer->money >= 26000 && !tactics->paydayTight) {
                struct RingSpec {
                    uint8_t patternId;
                    uint8_t eliteTypeId;
                    uint8_t coreRoom;
                    int coreSide;       // 3 or 5
                    int minGold;
                    const char *name;
                };
                static const RingSpec kRingSpecs[4] = {
                    {6u, 38u, CRoom_typeId_Prison,    3, 26000, "Dominique"},
                    {7u, 43u, CRoom_typeId_CombatPit, 5, 38000, "Kaleb"},
                    {8u, 44u, CRoom_typeId_Temple,    5, 32000, "Zachariah"},
                    {9u, 41u, CRoom_typeId_Hatchery,  5, 32000, "Bloz"},
                };
                bool gemRichAllArch = (cp->cplayer->money >= 50000);
                for (const RingSpec &rs : kRingSpecs) {
                    uint16_t bit = (uint16_t) (1u << (rs.patternId - 1u));
                    if ((tactics->eliteAttractedMask & bit) != 0) continue;
                    if (cp->cplayer->money < rs.minGold) continue;
                    if (rs.patternId == 6u) {
                        bool domArch = gemRichAllArch
                                       || (tactics->archetype == PlayerTactics::KeeperArchetype::DarkInquisitor
                                           || tactics->archetype == PlayerTactics::KeeperArchetype::CrimsonAssassin);
                        if (cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) != 3
                            || isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom)) continue;
                        if (!domArch && cp->cplayer->money < 38000) continue;
                    }
                    uint32_t alreadyAttr = *(const uint32_t *) ((const uint8_t *) cp->cplayer + 0xFCEu + (size_t) rs.eliteTypeId * 4u);
                    if (alreadyAttr != 0u) {
                        tactics->eliteAttractedMask |= bit;
                        continue;
                    }
                    dk2::CRoom *coreRm = nullptr;
                    if (cp->cplayer->findRoomOfType((char) rs.coreRoom, &coreRm) == 0 || !coreRm
                        || coreRm->destroyed || coreRm->beingDeleted
                        || (int) coreRm->size != rs.coreSide * rs.coreSide) {
                        continue;
                    }
                    // Verify exact square core (3x3 or 5x5) via firstSlab bounding box
                    int minX = 9999, maxX = -1, minY = 9999, maxY = -1, sCnt = 0;
                    dk2::Pos2ub sl = coreRm->firstSlab;
                    for (int step = 0; step < 64 && (sl.x || sl.y); ++step) {
                        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) sl.x, (uint32_t) sl.y)) break;
                        dk2::MyMapElement *me = cp->world->v_getMapElem((int) sl.x, (int) sl.y);
                        if (!me) break;
                        minX = std::min(minX, (int) sl.x); maxX = std::max(maxX, (int) sl.x);
                        minY = std::min(minY, (int) sl.y); maxY = std::max(maxY, (int) sl.y);
                        ++sCnt;
                        if (me->nextSlab.x == sl.x && me->nextSlab.y == sl.y) break;
                        sl = me->nextSlab;
                    }
                    if (sCnt != rs.coreSide * rs.coreSide || (maxX - minX + 1) != rs.coreSide
                        || (maxY - minY + 1) != rs.coreSide) {
                        continue;
                    }
                    int bx0 = minX - 1, by0 = minY - 1;
                    int fullSide = rs.coreSide + 2;
                    if (bx0 < 2 || by0 < 2 || bx0 + fullSide >= mapW - 1 || by0 + fullSide >= mapH - 1) continue;

                    struct RingTile { int x, y; uint8_t rType; };
                    RingTile ring[24];
                    int ringN = 0;
                    bool ringOk = true;
                    static const int kAdj4[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
                    for (int dy = 0; dy < fullSide && ringOk; ++dy) {
                        for (int dx = 0; dx < fullSide && ringOk; ++dx) {
                            if (dx > 0 && dx < fullSide - 1 && dy > 0 && dy < fullSide - 1) continue;
                            uint8_t rTy = 0u;
                            if (rs.patternId == 6u) rTy = CRoom_typeId_TortureRoom;
                            else if (rs.patternId == 7u) rTy = CRoom_typeId_unk_7;
                            else if (rs.patternId == 9u) rTy = CRoom_typeId_Workshop;
                            else {
                                // Zachariah 7x7 frame: Left col(7)=Trs, Right col(7)=Trn, Top mid(5)=Lai, Bottom mid(5)=Tor
                                if (dx == 0) rTy = CRoom_typeId_Treasury;
                                else if (dx == fullSide - 1) rTy = CRoom_typeId_unk_7;
                                else if (dy == 0) rTy = CRoom_typeId_unk_2;
                                else rTy = CRoom_typeId_TortureRoom;
                            }
                            if (cp->cplayer->fun_4BAB20(rTy) != 3) { ringOk = false; break; }
                            int tx = bx0 + dx, ty = by0 + dy;
                            dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                            if (!me || (me->_roomIdFFF & 0x0FFFu) != 0) { ringOk = false; break; }
                            int pAndR = (int) myTag | ((int) rTy << 16);
                            if (!cp->world->v_sub_509280(tx, ty, pAndR, (int) rTy)) { ringOk = false; break; }
                            // Strict non-merge check: ring tile must NOT touch any existing room of type rTy!
                            for (int ad = 0; ad < 4; ++ad) {
                                dk2::MyMapElement *ame = cp->world->v_getMapElem(tx + kAdj4[ad][0], ty + kAdj4[ad][1]);
                                uint16_t arId = ame ? (uint16_t) (ame->_roomIdFFF & 0x0FFFu) : 0u;
                                if (arId != 0 && isValidRoomTag(arId)) {
                                    const dk2::CRoom *ar = (const dk2::CRoom *) dk2::sceneObjects[arId];
                                    if (ar && ar->playerId == myTag && ar->typeId == rTy) {
                                        ringOk = false;
                                        break;
                                    }
                                }
                            }
                            if (ringOk && ringN < 24) ring[ringN++] = {tx, ty, rTy};
                        }
                    }
                    if (!ringOk || ringN == 0) continue;
                    int totalCost = 0;
                    for (int ri = 0; ri < ringN; ++ri) totalCost += roomSlabCost(cp->world, (int) ring[ri].rType);
                    int minSafeBuffer = std::max(6000, tactics->paydayProtectedBuffer);
                    if (cp->cplayer->money < totalCost + minSafeBuffer) continue;

                    bool builtOk[24] = {};
                    int builtRing = 0;
                    for (int ri = 0; ri < ringN; ++ri) {
                        if (cp->cplayer->fun_4C5B40((uint32_t) ring[ri].x, (uint32_t) ring[ri].y,
                                                    (int) ring[ri].rType, 0, 0)) {
                            builtOk[ri] = true;
                            ++builtRing;
                        }
                        tactics->eliteCornerX[ri] = (uint8_t) ring[ri].x;
                        tactics->eliteCornerY[ri] = (uint8_t) ring[ri].y;
                    }
                    // Stage 1 #3: Atomic rollback on incomplete ring (never leave partial 15/24 ring stuck 2400t
                    // and do NOT set eliteAttractedMask on transient failure!).
                    if (builtRing < ringN) {
                        for (int ri = 0; ri < ringN; ++ri) {
                            if (builtOk[ri] && cp->world->fun_5092B0(ring[ri].x, ring[ri].y, (int16_t) myTag)) {
                                cp->world->rooms.sub_4F0840(ring[ri].x, ring[ri].y, ring[ri].x, ring[ri].y);
                                cp->cplayer->destroyRoom(ring[ri].x, ring[ri].y, 1);
                                cp->world->rooms.sub_4F09B0((uint32_t) ring[ri].x, (uint32_t) ring[ri].y,
                                                            (uint32_t) ring[ri].x, (uint32_t) ring[ri].y);
                            }
                        }
                        invalidateTickCaches(cp);
                        continue;
                    }
                    tactics->activeElitePattern = rs.patternId;
                    tactics->eliteBaseRoomType = rs.coreRoom;
                    tactics->eliteCornerRoomType = ring[0].rType;
                    tactics->eliteBaseRoomTag = coreRm->f0_tagId;
                    tactics->elitePatternStartTick = tick;
                    tactics->eliteTeardownStartTick = 0u;
                    tactics->eliteTileCount = (uint8_t) ringN;
                    tactics->eliteRestoreToBase = false;
                    invalidateTickCaches(cp);
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] elite-attract: player=%d tick=%u BUILT %dx%d RING around %s(%d,%d) (%d/%d slabs, cost=%dg) for %s(id=%u)!",
                          (int) myTag, tick, fullSide, fullSide, friendlyRoomName((int) rs.coreRoom),
                          bx0, by0, builtRing, ringN, totalCost, rs.name, (unsigned) rs.eliteTypeId);
                    return tendancySpeedLeft;
                }
            }
        }
    }

    // v26.0 Wave 4D Consolidation: Reuse single per-tick cached Heart-connectivity BFS grid (-55 lines)!
    const std::vector<uint8_t> *heartConn = getHeartConnectedGrid(cp);

    uint16_t roomTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(roomTag); ++guard) {
        dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
        uint16_t nextRoomTag = room->playerRoomListNodeY;

        // v26.0 Wave 4B (#19): Anti-isolation check — if a functional owned room has NO open path to Heart
        // (e.g. walled-off CombatPit in elite.SAV!), immediately dig a safe 1-4 tile Earth connector!
        if (heartConn && !heartConn->empty() && !room->destroyed && !room->beingDeleted && room->playerId == myTag
            && room->typeId != CRoom_typeId_DungeonHeart && room->typeId != CRoom_typeId_Entrance
            && room->functional != 0 && room->size >= 4u
            && room->firstSlab.x >= 2 && room->firstSlab.y >= 2
            && room->firstSlab.x < mapW - 2 && room->firstSlab.y < mapH - 2
            && !(*heartConn)[(size_t) room->firstSlab.y * (size_t) mapW + (size_t) room->firstSlab.x]
            && !wasTagOnCooldown(tactics->roomGeoCooldowns, 16, room->f0_tagId, tick, 240u)) {
            int sx = -1, sy = -1, fdSq = INT32_MAX;
            // Seed BFS strictly from Heart's connected component (heartConn) so the isolated room itself is NOT a dist=0 seed!
            int dug = dispatchDigCorridorToward(cp, (int) room->centrePos.x, (int) room->centrePos.y, 4, sx, sy, fdSq, heartConn);
            recordTagCooldown(tactics->roomGeoCooldowns, 16, tactics->roomGeoCooldownNext, room->f0_tagId, tick, true);
            if (dug > 0) {
                --tendancySpeedLeft;
                aiLog("[smart_ai] room-anti-isolation: player=%d tick=%u roomTag=%u type=%d(%s) at (%u,%u) isolated from Heart -> dug %d connector tile(s) at (%d,%d)",
                      (int) myTag, tick, (unsigned) room->f0_tagId, (int) room->typeId,
                      friendlyRoomName((int) room->typeId), (unsigned) room->centrePos.x,
                      (unsigned) room->centrePos.y, dug, sx, sy);
                return tendancySpeedLeft;
            }
        }

        if (tactics->activeElitePattern != 0) {
            bool isProtectedElitePart = (room->f0_tagId == tactics->eliteBaseRoomTag);
            if (!isProtectedElitePart && tactics->eliteTileCount > 0u) {
                int nProt = std::clamp((int) tactics->eliteTileCount, 0, 24);
                for (int ci = 0; ci < nProt; ++ci) {
                    if (room->firstSlab.x == tactics->eliteCornerX[ci]
                        && room->firstSlab.y == tactics->eliteCornerY[ci]) {
                        isProtectedElitePart = true;
                        break;
                    }
                }
            }
            if (isProtectedElitePart) {
                if (nextRoomTag == roomTag) break;
                roomTag = nextRoomTag;
                continue;
            }
        }

        bool wantLairExpand = paydayBudget && !paydayTight && room->typeId == CRoom_typeId_unk_2
                              && (curLairSlabs < 9 || (curLairCap > 0 && lairDemand + 1 >= curLairCap));
        // Lair and Treasury give full capacity from any contiguous layout (no strict square needed).
        int curTrsGoldCap = curTreasurySlabs * 3000 + 16000;
        bool wantTreasuryExpand = paydayBudget && room->typeId == CRoom_typeId_Treasury
                                  && curTreasurySlabs < maxTreasurySlabs
                                  && (curTreasurySlabs < desiredTreasurySlabs
                                      || (cp->cplayer->money >= curTrsGoldCap - 3500));
        if (!room->destroyed && !room->beingDeleted && room->playerId == myTag
            && (isRoomRequiring3x3Core((int) room->typeId) || wantLairExpand || wantTreasuryExpand)
            && (int) room->typeId != activeBuildRoom
            && !(room->gameTickLastOnChangeSize > 0 && tick >= (uint32_t) room->gameTickLastOnChangeSize
                 && (tick - (uint32_t) room->gameTickLastOnChangeSize) < 120u)
            && !wasTagOnCooldown(tactics->roomGeoCooldowns, 16, room->f0_tagId, tick, 240u)) {

            std::vector<dk2::Pos2ub> slabs;
            dk2::Pos2ub loc = room->firstSlab;
            int minX = INT32_MAX, maxX = INT32_MIN;
            int minY = INT32_MAX, maxY = INT32_MIN;
            for (int steps = 0; steps < 256 && (loc.x || loc.y); ++steps) {
                if (!cp->world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                dk2::MyMapElement *elem = cp->world->v_getMapElem((int) loc.x, (int) loc.y);
                if (!elem) break;
                dk2::Pos2ub nextLoc = elem->nextSlab;
                if ((elem->_roomIdFFF & 0x0FFFu) == room->f0_tagId) {
                    slabs.push_back(loc);
                    minX = std::min(minX, (int) loc.x);
                    maxX = std::max(maxX, (int) loc.x);
                    minY = std::min(minY, (int) loc.y);
                    maxY = std::max(maxY, (int) loc.y);
                }
                if (nextLoc.x == loc.x && nextLoc.y == loc.y) break;
                loc = nextLoc;
            }

            if (!slabs.empty()) {
                int bbW = maxX - minX + 1;
                int bbH = maxY - minY + 1;
                int slabCount = (int) slabs.size();
                int core3x3Count = 0;

                if (bbW >= 3 && bbH >= 3 && slabCount >= 9) {
                    for (int cy = minY + 1; cy <= maxY - 1; ++cy) {
                        for (int cx = minX + 1; cx <= maxX - 1; ++cx) {
                            bool all9 = true;
                            for (int dy = -1; dy <= 1 && all9; ++dy) {
                                for (int dx = -1; dx <= 1; ++dx) {
                                    dk2::MyMapElement *me = cp->world->v_getMapElem(cx + dx, cy + dy);
                                    if (!me || (me->_roomIdFFF & 0x0FFFu) != room->f0_tagId) {
                                        all9 = false;
                                        break;
                                    }
                                }
                            }
                            if (all9) {
                                ++core3x3Count;
                                break;
                            }
                        }
                        if (core3x3Count > 0) break;
                    }
                }

                bool crooked = isRoomRequiring3x3Core((int) room->typeId)
                               && (core3x3Count == 0)
                               && (bbW < 3 || bbH < 3 || slabCount < 9
                                   || (room->functional == 0 && room->totalCapacity == 0));
                bool wantTemple5x5 = (cp->cplayer->money >= 36000
                                      && (tactics->synergy.casterPreserveWeight >= 60
                                          || tactics->synergy.bastionWeight >= 55
                                          || tactics->synergy.tycoonWeight >= 55))
                                     || cp->cplayer->money >= 48000;
                int desiredTempleSlabs = wantTemple5x5 ? 25 : 16;
                bool undersizedTemple = !crooked
                                        && (smartEndgameEconomy() || smartArenaFirstEconomy())
                                        && room->typeId == CRoom_typeId_Temple
                                        && slabCount < desiredTempleSlabs
                                        && !paydayTight;
                // v24.6/v25.0: Base cap = 16 slabs (4x4); expand ONLY ONE room at a time to 25 (5x5)
                // when rich (>=15k gold & army>=10 & not saving for TortureRoom), in ARCHETYPE order:
                // Engineers (Trapmaster/IronBastion/SiegeBreaker) -> Workshop(Knud) first; others -> Library(Almeric) first!
                bool richFor5x5 = (!holdForFirstWorkshop && cp->cplayer->money >= 15000 && lairDemand >= 10
                                   && tactics->activeElitePattern == 0);
                bool engEliteOrder = (tactics->archetype == PlayerTactics::KeeperArchetype::Trapmaster
                                      || tactics->archetype == PlayerTactics::KeeperArchetype::IronBastion
                                      || tactics->archetype == PlayerTactics::KeeperArchetype::SiegeBreaker);
                bool wantLib5x5 = false;
                bool wantWksp5x5 = false;
                if (richFor5x5) {
                    if (engEliteOrder) {
                        if (!(tactics->eliteAttractedMask & 2u)) wantWksp5x5 = true;
                        else if (!(tactics->eliteAttractedMask & 1u)) wantLib5x5 = true;
                    } else {
                        if (!(tactics->eliteAttractedMask & 1u)) wantLib5x5 = true;
                        else if (!(tactics->eliteAttractedMask & 2u)) wantWksp5x5 = true;
                    }
                }
                bool wantPit5x5 = richFor5x5 && !wantLib5x5 && !wantWksp5x5
                                  && cp->cplayer->money >= 22000 && lairDemand >= 14;
                int desiredPitSlabs = wantPit5x5 ? 25 : 16;
                bool undersizedPit = !crooked
                                     && (smartArenaRotation() || smartArenaMastery())
                                     && room->typeId == CRoom_typeId_CombatPit
                                     && slabCount < desiredPitSlabs
                                     && (slabCount < 16 ? (lairDemand >= 5) : (lairDemand >= 14))
                                     && !paydayTight;
                int desiredLibSlabs = wantLib5x5 ? 25 : 16;
                int libBookTiles = (room->typeId == CRoom_typeId_Library)
                                   ? countLibraryBookcaseTiles(cp->world, cp->cplayer) : 0;
                bool libBookcaseFull = (room->typeId == CRoom_typeId_Library
                                        && playerHasPendingResearch(cp)
                                        && !hasFreeLibraryBookcaseSlotCached(cp)
                                        && slabCount < 16
                                        && cp->cplayer->money >= 2000);
                bool undersizedLibrary = !crooked
                                         && smartLibraryGrowth()
                                         && room->typeId == CRoom_typeId_Library
                                         && (libBookcaseFull
                                             || ((slabCount < desiredLibSlabs
                                                  || (playerHasPendingResearch(cp) && libBookTiles < 4 && slabCount < 16))
                                                 && (slabCount < 16 ? playerHasPendingResearch(cp) : wantLib5x5)
                                                 && !paydayTight));
                bool undersizedLair = !crooked
                                      && paydayBudget
                                      && !paydayTight
                                      && room->typeId == CRoom_typeId_unk_2
                                      && (curLairSlabs < 9 || (curLairCap > 0 && lairDemand + 1 >= curLairCap));
                // v15.6 + v26.0: Canonical atomic full-side expansion for Hatchery (4x4 -> 5x5 when Workshop
                // is online for Bile Demons & Bloz(41)!), Prison, TortureRoom & Workshop under budget discipline.
                bool wantHatch5x5 = false;
                if (room->typeId == CRoom_typeId_Hatchery && cp->cplayer->money >= 10000) {
                    dk2::CRoom *wChk = nullptr, *lChk = nullptr, *pChk = nullptr, *tChk = nullptr;
                    wantHatch5x5 = (cp->cplayer->findRoomOfType(CRoom_typeId_Workshop, &wChk) != 0 && wChk && !wChk->destroyed)
                                   && (cp->cplayer->findRoomOfType(CRoom_typeId_Library, &lChk) != 0 && lChk && !lChk->destroyed)
                                   && ((cp->cplayer->findRoomOfType(CRoom_typeId_CombatPit, &pChk) != 0 && pChk && !pChk->destroyed)
                                       || (cp->cplayer->findRoomOfType(CRoom_typeId_unk_7, &tChk) != 0 && tChk && !tChk->destroyed));
                }
                int desiredHatchSlabs = wantHatch5x5 ? 25 : 16;
                bool undersizedHatchery = !crooked && !paydayTight
                                          && room->typeId == CRoom_typeId_Hatchery
                                          && slabCount < desiredHatchSlabs
                                          && (wantHatch5x5 || lairDemand >= 14)
                                          && cp->cplayer->money >= 8000;
                if (undersizedHatchery && slabCount <= 6) {
                    dk2::Pos2us *geoHeartH = cp->cplayer->getDungeonHeartPosition();
                    if (geoHeartH) {
                        int hdx = (int) room->centrePos.x - (int) geoHeartH->x;
                        int hdy = (int) room->centrePos.y - (int) geoHeartH->y;
                        if (hdx * hdx + hdy * hdy >= 14 * 14) {
                            undersizedHatchery = false;  // Keep Forward Proxy Hatchery compact 2x2!
                        }
                    }
                }
                bool undersizedPrison = !crooked && !paydayTight
                                        && room->typeId == CRoom_typeId_Prison
                                        && slabCount < 16
                                        && ((curPrisonCap <= 2 && cp->cplayer->money >= 4000)
                                            || ((curPrisonUsed >= 2
                                                 || (curPrisonCap > 0 && curPrisonUsed + 2 >= curPrisonCap))
                                                && cp->cplayer->money >= 9000));
                bool undersizedTorture = !crooked && !paydayTight
                                         && room->typeId == CRoom_typeId_TortureRoom
                                         && slabCount < 16
                                         && (curPrisonUsed >= 1 || room->usedCapacity >= 1)
                                         && cp->cplayer->money >= 6500;
                int desiredWkspSlabs = wantWksp5x5 ? 25 : 16;
                bool undersizedWorkshop = !crooked && !paydayTight
                                          && room->typeId == CRoom_typeId_Workshop
                                          && slabCount < desiredWkspSlabs
                                          && (cp->cplayer->money >= 12000
                                              || (tactics->situation.valid && tactics->situation.manufactureQueue >= 2));
                bool undersizedTreasury = !crooked && wantTreasuryExpand;
                if (undersizedTreasury && smartForwardTreasury() && slabCount <= 8) {
                    dk2::Pos2us *geoHeart = cp->cplayer->getDungeonHeartPosition();
                    if (geoHeart) {
                        int fdx = (int) room->centrePos.x - (int) geoHeart->x;
                        int fdy = (int) room->centrePos.y - (int) geoHeart->y;
                        if (fdx * fdx + fdy * fdy >= 11 * 11) {
                            undersizedTreasury = false;  // Keep forward depots & Gem Treasury rings compact!
                        }
                    }
                }
                // v14.0 Stage 2: While waiting for the first Workshop 3x3 (5,400g), hold
                // non-critical room expansions so AI does not spend its gold upgrading
                // Treasury/Library/excess Lair before Workshop is built.
                if (holdForFirstWorkshop && !crooked) {
                    undersizedTemple = false;
                    undersizedPit = false;
                    undersizedHatchery = false;
                    undersizedPrison = false;
                    undersizedTorture = false;
                    undersizedWorkshop = false;
                    // v26.0 Wave 4E (#39): Never block expanding a physically full 4x3 Library!
                    if (slabCount >= 12 && !libBookcaseFull) undersizedLibrary = false;
                    if (curTreasurySlabs >= maxTreasurySlabs) undersizedTreasury = false;
                    if (curLairCap > 0 && lairDemand + 2 < curLairCap) undersizedLair = false;
                }
                if (holdForFirstTorture && !crooked) {
                    undersizedTemple = false;
                    undersizedHatchery = false;
                    undersizedWorkshop = false;
                    if (slabCount >= 9) undersizedPit = false;
                    if (!libBookcaseFull) undersizedLibrary = false;
                    if (curPrisonCap > 2) undersizedPrison = false;
                }
                if (holdForFirstGraveyard && !crooked) {
                    undersizedTemple = false;
                    undersizedHatchery = false;
                    undersizedWorkshop = false;
                    undersizedPrison = false;
                    undersizedTorture = false;
                    if (slabCount >= 16) undersizedPit = false;
                    if (!libBookcaseFull) undersizedLibrary = false;
                }
                bool flexCapacityRoom = (undersizedLair || undersizedTreasury);
                bool wantCanonical4x4 = (undersizedTemple || undersizedPit || undersizedLibrary
                                         || undersizedHatchery || undersizedPrison
                                         || undersizedTorture || undersizedWorkshop);
                if (crooked || wantCanonical4x4 || flexCapacityRoom) {
                    struct AdjCand {
                        int x = 0;
                        int y = 0;
                        int prio = 0;
                    };
                    std::vector<AdjCand> buildCands;
                    std::vector<AdjCand> digCands;
                    static const int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                    int playerAndRoom = (int) myTag | ((int) room->typeId << 16);

                    auto hasCand = [](const std::vector<AdjCand> &vec, int x, int y) {
                        for (const AdjCand &c : vec) {
                            if (c.x == x && c.y == y) return true;
                        }
                        return false;
                    };

                    int targetSide = ((undersizedLibrary && desiredLibSlabs >= 25)
                                      || (undersizedPit && desiredPitSlabs >= 25)
                                      || (undersizedWorkshop && desiredWkspSlabs >= 25)
                                      || (undersizedTemple && desiredTempleSlabs >= 25)
                                      || (undersizedHatchery && desiredHatchSlabs >= 25)) ? 5
                                     : (wantCanonical4x4 ? 4
                                        : (undersizedLair ? (desiredLairSlabs >= 25 ? 5 : 4) : 3));
                    // v24.1 + v26.0 Atomic Full-Side Rectangular Room Expansion:
                    // Pick ONE side (0=Left,1=Right,2=Top,3=Bottom) ONLY if 100% of its `len` tiles are
                    // buildable or diggable (never glue 1-2 partial tiles onto a rock/wall-blocked side!).
                    int bestSide = -1;
                    int bestSideLen = 0;
                    bool bestSideAllBuildable = false;
                    bool isPartialRect = (slabCount < bbW * bbH);
                    if (!flexCapacityRoom && !isPartialRect) {
                        int bestSideScore = -1;
                        auto evalSide = [&](int sideIdx, int fx0, int fy0, int dxStep, int dyStep, int len) {
                            int buildable = 0, diggable = 0;
                            for (int k = 0; k < len; ++k) {
                                int tx = fx0 + dxStep * k;
                                int ty = fy0 + dyStep * k;
                                if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) return;
                                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                                if (!me || (me->_roomIdFFF & 0x0FFFu) != 0) return;
                                if (cp->world->v_sub_509280(tx, ty, playerAndRoom, (int) room->typeId)) {
                                    ++buildable;
                                } else if (isTileDiggableForPlayer(cp->world, myTag, tx, ty, mapW, mapH, true)
                                           && !isProtectedChokeWall(tactics, tx, ty)) {
                                    ++diggable;
                                }
                            }
                            // v26.0: STRICT full-side requirement — never start expanding a side that cannot finish cleanly!
                            if (buildable + diggable < len) return;
                            int sc = buildable * 40 + diggable * 12 + ((buildable == len) ? 200 : 0);
                            if (sc > bestSideScore) {
                                bestSideScore = sc;
                                bestSide = sideIdx;
                                bestSideLen = len;
                                bestSideAllBuildable = (buildable == len);
                            }
                        };
                        if (bbW < targetSide) {
                            evalSide(0, minX - 1, minY, 0, 1, bbH);  // Left
                            evalSide(1, maxX + 1, minY, 0, 1, bbH);  // Right
                        }
                        if (bbH < targetSide) {
                            evalSide(2, minX, minY - 1, 1, 0, bbW);  // Top
                            evalSide(3, minX, maxY + 1, 1, 0, bbW);  // Bottom
                        }
                    }

                    for (const dk2::Pos2ub &s : slabs) {
                        for (int d = 0; d < 4; ++d) {
                            int ax = (int) s.x + kDirs[d][0];
                            int ay = (int) s.y + kDirs[d][1];
                            if (ax < 2 || ay < 2 || ax >= mapW - 2 || ay >= mapH - 2) continue;
                            dk2::MyMapElement *me = cp->world->v_getMapElem(ax, ay);
                            if (!me || (me->_roomIdFFF & 0x0FFFu) != 0) continue;

                            int widenPrio = 0;
                            bool deferBuildUntilFullSide = false;
                            if (flexCapacityRoom) {
                                int adjOwnRoom = 0;
                                for (int nd = 0; nd < 4; ++nd) {
                                    dk2::MyMapElement *nme = cp->world->v_getMapElem(ax + kDirs[nd][0], ay + kDirs[nd][1]);
                                    if (nme && (nme->_roomIdFFF & 0x0FFFu) == room->f0_tagId) ++adjOwnRoom;
                                }
                                widenPrio = adjOwnRoom * 60;
                            } else {
                                bool insideRect = (ax >= minX && ax <= maxX && ay >= minY && ay <= maxY);
                                // v24.2: NEVER stretch a canonical room beyond targetSide (fixes 10x4 sausages & guarantees clean 5x5 for Elites!).
                                if (!insideRect && (ax < minX || ax > maxX) && bbW >= targetSide) continue;
                                if (!insideRect && (ay < minY || ay > maxY) && bbH >= targetSide) continue;
                                if (insideRect) {
                                    widenPrio += 500;  // Always square off partial rectangles first!
                                } else if (bestSide >= 0) {
                                    bool onChosenSide = (bestSide == 0 && ax == minX - 1 && ay >= minY && ay <= maxY)
                                                        || (bestSide == 1 && ax == maxX + 1 && ay >= minY && ay <= maxY)
                                                        || (bestSide == 2 && ay == minY - 1 && ax >= minX && ax <= maxX)
                                                        || (bestSide == 3 && ay == maxY + 1 && ax >= minX && ax <= maxX);
                                    if (onChosenSide) {
                                        widenPrio += 300;
                                        if (!bestSideAllBuildable) {
                                            deferBuildUntilFullSide = true;  // Dig remaining wall tiles FIRST, then build whole side atomically!
                                        }
                                    } else {
                                        continue;  // Never scatter 1-slab stubs on multiple sides!
                                    }
                                } else if (!crooked) {
                                    // v26.0: When no full clean side exists on an already-functional room, NEVER bulge out partial stubs!
                                    continue;
                                } else {
                                    if (bbW < targetSide && (ax < minX || ax > maxX)) widenPrio += 100;
                                    if (bbH < targetSide && (ay < minY || ay > maxY)) widenPrio += 100;
                                }
                            }

                            if (cp->world->v_sub_509280(ax, ay, playerAndRoom, (int) room->typeId)) {
                                if (!deferBuildUntilFullSide && !hasCand(buildCands, ax, ay)) {
                                    buildCands.push_back({ax, ay, widenPrio});
                                }
                            } else {
                                bool digOk = isTileDiggableForPlayer(cp->world, myTag, ax, ay, mapW, mapH, false);
                                if (!digOk && (flexCapacityRoom || wantCanonical4x4 || crooked)
                                    && !isProtectedChokeWall(tactics, ax, ay)
                                    && isTileDiggableForPlayer(cp->world, myTag, ax, ay, mapW, mapH, true)) {
                                    int bx = ax + kDirs[d][0];
                                    int by = ay + kDirs[d][1];
                                    if (bx >= 2 && by >= 2 && bx < mapW - 2 && by < mapH - 2
                                        && isTileExplored(*tactics, bx, by)) {
                                        dk2::MyMapElement *bme = cp->world->v_getMapElem(bx, by);
                                        if (bme) {
                                            uint16_t bOwn = (uint16_t) (bme->_playerIdFFF & 0x0FFFu);
                                            bool safeSolid = (bOwn == 0u || bOwn == myTag)
                                                             && !isTerrainWalkableFloor(cp->world->v_f70_508DD0_getTerrainDataObj(bme->arr6DA4A8_idx))
                                                             && bme->arr6DA4A8_idx != kTerrainImpenetrableRock
                                                             && bme->arr6DA4A8_idx != kTerrainWater
                                                             && bme->arr6DA4A8_idx != kTerrainLava
                                                             && bme->arr6DA4A8_idx != kTerrainGems;
                                            bool ownFloorBeyond = (bOwn == myTag)
                                                                  && isTerrainWalkableFloor(cp->world->v_f70_508DD0_getTerrainDataObj(bme->arr6DA4A8_idx));
                                            if (flexCapacityRoom ? !ownFloorBeyond : safeSolid) digOk = true;
                                        }
                                    }
                                }
                                if (digOk && !hasTileDigTask(cp->cplayer, ax, ay)) {
                                    if (!hasCand(digCands, ax, ay)) {
                                        digCands.push_back({ax, ay, widenPrio});
                                    }
                                }
                            }
                        }
                    }

                    auto sortByPrio = [](const AdjCand &a, const AdjCand &b) { return a.prio > b.prio; };
                    std::sort(buildCands.begin(), buildCands.end(), sortByPrio);
                    std::sort(digCands.begin(), digCands.end(), sortByPrio);

                    int slabCost = roomSlabCost(cp->world, (int) room->typeId);
                    uint8_t rType = room->typeId;
                    uint16_t rTag = room->f0_tagId;
                    uint16_t rCx = room->centrePos.x;
                    uint16_t rCy = room->centrePos.y;
                    int rFunc = room->functional;
                    uint16_t rCap = room->totalCapacity;

                    int lairHalfBuffer = (undersizedLair && tactics->paydayProtectedBuffer > 0)
                                         ? (tactics->paydayProtectedBuffer / 2) : 0;
                    bool lairBedEmergency = undersizedLair && curLairCap > 0 && lairDemand >= curLairCap
                                            && cp->cplayer->money >= slabCost * 2;
                    bool treasuryFullEmergency = undersizedTreasury && curTreasuryCap > 0
                                                 && cp->cplayer->money * 100 >= curTreasuryCap * 85
                                                 && cp->cplayer->money >= slabCost * 2;
                    bool brokenNoCore = (rFunc == 0);
                    bool libFullEmergency = (undersizedLibrary && libBookcaseFull && cp->cplayer->money >= 3000);
                    bool blockOnPayday = (brokenNoCore || (undersizedLair && lairBedEmergency)
                                          || treasuryFullEmergency || libFullEmergency)
                                         ? false : paydayTight;
                    int minGoldToExpand = brokenNoCore
                                          ? slabCost
                                          : (undersizedTemple
                                             ? (slabCost * 2 + 6000)
                                             : ((undersizedPit && slabCount < 16)
                                                ? (slabCost * 2 + 1200)
                                                : ((undersizedLibrary && (slabCount < 16 || !(tactics->eliteAttractedMask & 1u)))
                                                   ? (slabCost * 2 + 1200)
                                                   : ((undersizedPit || undersizedLibrary)
                                                      ? (slabCost * 2 + 4000)
                                                      : (undersizedLair && !lairBedEmergency ? (slabCost + lairHalfBuffer) : slabCost)))));
                    const char *upgradeTag = undersizedTemple ? " temple-upgrade"
                                                              : (undersizedPit ? " pit-upgrade"
                                                                 : (undersizedLibrary ? " library-upgrade"
                                                                    : (undersizedHatchery ? " hatchery-upgrade"
                                                                       : (undersizedPrison ? " prison-upgrade"
                                                                          : (undersizedTorture ? " torture-upgrade"
                                                                             : (undersizedWorkshop ? " workshop-upgrade"
                                                                                : (undersizedLair ? " lair-upgrade"
                                                                                   : (undersizedTreasury ? " treasury-upgrade" : ""))))))));

                    if (undersizedLair) {
                        tactics->lairExpandBlocked = (buildCands.empty() && digCands.empty());
                    }
                    if (undersizedLibrary && libBookcaseFull) {
                        tactics->libExpandBlocked = (buildCands.empty() && digCands.empty());
                    }

                    // 1. Expand directly onto adjacent claimed buildable slabs (atomically full side for canonical rooms!).
                    int atomicMinGold = minGoldToExpand;
                    if (bestSide >= 0 && bestSideAllBuildable && bestSideLen > 0 && slabCost > 0) {
                        atomicMinGold = std::max(atomicMinGold, bestSideLen * slabCost);
                    }
                    if (!buildCands.empty() && !blockOnPayday && (slabCost <= 0 || cp->cplayer->money >= atomicMinGold)) {
                        int built = 0;
                        int stepCap = std::max(wantCanonical4x4 ? 5 : 3, bestSideAllBuildable ? bestSideLen : 0);
                        for (size_t bi = 0; bi < buildCands.size() && built < stepCap; ++bi) {
                            if (slabCost > 0 && cp->cplayer->money < slabCost) break;
                            if (cp->cplayer->fun_4C5B40((uint32_t) buildCands[bi].x,
                                                        (uint32_t) buildCands[bi].y,
                                                        (int) rType, 0, 0)) {
                                ++built;
                            }
                        }
                        recordTagCooldown(tactics->roomGeoCooldowns, 16,
                                          tactics->roomGeoCooldownNext, rTag, tick, built > 0);
                        if (built > 0) {
                            invalidateTickCaches(cp);
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] room-geometry-fix: player=%d tick=%u roomTag=%u type=%u(%s) "
                                  "at (%u,%u) bb=%dx%d slabs=%d func=%d cap=%u%s -> expanded +%d slab(s)",
                                  (int) myTag, tick, (unsigned) rTag, (unsigned) rType,
                                  friendlyRoomName((int) rType), (unsigned) rCx, (unsigned) rCy,
                                  bbW, bbH, slabCount, rFunc, (unsigned) rCap,
                                  upgradeTag, built);
                            return tendancySpeedLeft;
                        }
                    }

                    // 2. Dig adjacent dirt along the narrow axis so future expansion becomes legal.
                    if (!digCands.empty() && cp->cplayer->taskStack
                        && cp->cplayer->taskStack->numberOfFreeTasks > 20) {
                        int dug = 0;
                        for (size_t di = 0; di < digCands.size() && dug < 3; ++di) {
                            if (cp->cplayer->taskStack->numberOfFreeTasks <= 20) break;
                            uint32_t packed = ((uint32_t) (uint16_t) digCands[di].y << 16)
                                              | (uint16_t) digCands[di].x;
                            dk2::GameAction act{};
                            act.data1 = packed;
                            act.data2 = packed;
                            act.data3 = 0;
                            act.actionKind = 40;
                            act.playerTagId = myTag;
                            if (cp->world->callActionHandler(&act) != 0) ++dug;
                        }
                        recordTagCooldown(tactics->roomGeoCooldowns, 16,
                                          tactics->roomGeoCooldownNext, rTag, tick, dug > 0);
                        if (dug > 0) {
                            --tendancySpeedLeft;
                            // v26.0 Wave 4G (#51): When a physically full 3x3 Library just tagged dig-expand tiles,
                            // fairly drop 1 nearest free healthy Imp (strictly own tile, !carryingId, !draggingId,
                            // not falling/unconscious, skip if another free Imp is ALREADY within r<=3!) right beside digCands[0]!
                            int libDigImpTag = 0;
                            if (undersizedLibrary && libBookcaseFull && tendancySpeedLeft > 0
                                && !digCands.empty()
                                && (tactics->lastLibDigImpTick == 0u || tick < tactics->lastLibDigImpTick
                                    || (tick - tactics->lastLibDigImpTick) >= 180u)) {
                                uint16_t impDropX = 0, impDropY = 0;
                                dk2::CCreature *bestDigImp = nullptr;
                                int bestImpDistSq = INT32_MAX;
                                bool impAlreadyNear = false;
                                for (dk2::CCreature *ic : safeOwnedCreatures(cp->cplayer)) {
                                    if (!ic || !isWorker(ic) || ic->f3C_health <= 0) continue;
                                    if (!ic->_belongsTo((int16_t) myTag)) continue;
                                    if (ic->isInBattleFlag != 0 || ic->draggingId != 0 || ic->carryingId != 0) continue;
                                    if (cp->cplayer->hasThingInHand(ic->f0_tagId)) continue;
                                    if ((ic->stateFlags & 0x00200001u) != 0
                                        || ic->cstate.currentStateId == 0xD8 || ic->cstate.currentStateId == 0x4C
                                        || ic->cstate.currentStateId == 51 || ic->cstate.currentStateId == 52) continue;
                                    if (creatureHealthPercent(ic) < 55) continue;
                                    int ix = (int) (ic->f16_pos.x >> 12);
                                    int iy = (int) (ic->f16_pos.y >> 12);
                                    int dSq = (ix - digCands[0].x) * (ix - digCands[0].x)
                                              + (iy - digCands[0].y) * (iy - digCands[0].y);
                                    if (dSq <= 3 * 3) {
                                        impAlreadyNear = true;
                                        break;
                                    }
                                    if (!cp->world->v_testCoordsInBounds_509090((uint32_t) ix, (uint32_t) iy)) continue;
                                    dk2::MyMapElement *ime = cp->world->v_getMapElem(ix, iy);
                                    if (!ime || (ime->_playerIdFFF & 0x0FFFu) != myTag) continue;
                                    if (dSq < bestImpDistSq) {
                                        bestImpDistSq = dSq;
                                        bestDigImp = ic;
                                    }
                                }
                                if (!impAlreadyNear && bestDigImp
                                    && findValidDropTileAroundPoint(cp->world, myTag, bestDigImp,
                                                                    (uint16_t) digCands[0].x, (uint16_t) digCands[0].y,
                                                                    2, impDropX, impDropY)
                                    && safeMoveCreatureToTile(cp, bestDigImp, impDropX, impDropY, "lib-dig-imp")) {
                                    tactics->lastLibDigImpTick = tick;
                                    libDigImpTag = (int) bestDigImp->f0_tagId;
                                    --tendancySpeedLeft;
                                }
                            }
                            aiLog("[smart_ai] room-geometry-fix: player=%d tick=%u roomTag=%u type=%u(%s) "
                                  "at (%u,%u) bb=%dx%d slabs=%d func=%d cap=%u%s -> dig-expand %d tile(s) impDrop=%d",
                                  (int) myTag, tick, (unsigned) rTag, (unsigned) rType,
                                  friendlyRoomName((int) rType), (unsigned) rCx, (unsigned) rCy,
                                  bbW, bbH, slabCount, rFunc, (unsigned) rCap,
                                  upgradeTag, dug, libDigImpTag);
                            return tendancySpeedLeft;
                        }
                    }

                    // 3. Completely boxed-in non-functional strip (rFunc == 0, rCap == 0) OR v26.0 Wave 4E (#38):
                    // Stalled cash-starved secondary room (Training/Workshop/Prison, func=0, size<9) sitting broken
                    // for >=2400t (or >=600t with 0 expansion tiles) at gold < 1500 using native CRoom::gameTickLastOnChangeSize!
                    bool deadCrookedStrip = (rFunc == 0 && rCap == 0 && room->usedCreatureCapacity == 0
                                             && buildCands.empty() && digCands.empty());
                    uint32_t roomBrokenAge = (room->gameTickLastOnChangeSize > 0
                                              && tick >= (uint32_t) room->gameTickLastOnChangeSize)
                                             ? (tick - (uint32_t) room->gameTickLastOnChangeSize) : 0u;
                    bool isSellableSecondary = (rType == CRoom_typeId_unk_7
                                                || rType == CRoom_typeId_Workshop
                                                || rType == CRoom_typeId_Prison);
                    bool stalledBrokenSecondary = (rFunc == 0 && slabCount < 9 && isSellableSecondary
                                                   && cp->cplayer->money < 1500
                                                   && room->usedCapacity == 0
                                                   && room->usedCreatureCapacity == 0
                                                   && room->creatureList == 0
                                                   && room->objectList == 0
                                                   && room->f0_tagId != tactics->eliteBaseRoomTag
                                                   && (roomBrokenAge >= 2400u
                                                       || (roomBrokenAge >= 600u && buildCands.empty() && digCands.empty())));
                    // v26.0 Wave 4H-C (#8): Never demolish near-complete (>=7 slabs) Library/Torture/Training/Workshop
                    // as deadCrookedStrip, and NEVER sell our sole Library (losing unlocked spells)!
                    int ownedLibCount = 0;
                    if (rType == CRoom_typeId_Library) {
                        uint16_t lrt = cp->cplayer->roomList;
                        for (int lg = 0; lg < 128 && isValidRoomTag(lrt); ++lg) {
                            dk2::CRoom *lrm = (dk2::CRoom *) dk2::sceneObjects[lrt];
                            if (!lrm) break;
                            if (!lrm->destroyed && !lrm->beingDeleted && lrm->typeId == CRoom_typeId_Library) {
                                ++ownedLibCount;
                            }
                            if (lrm->playerRoomListNodeY == lrt) break;
                            lrt = lrm->playerRoomListNodeY;
                        }
                    }
                    bool protectNearComplete = (slabCount >= 7
                                                && (rType == CRoom_typeId_Library || rType == CRoom_typeId_TortureRoom
                                                    || rType == CRoom_typeId_unk_7 || rType == CRoom_typeId_Workshop
                                                    || rType == CRoom_typeId_Graveyard));
                    bool protectSoleLibrary = (rType == CRoom_typeId_Library && ownedLibCount <= 1);
                    bool allowStripSell = !protectSoleLibrary
                                          && (stalledBrokenSecondary
                                              || (deadCrookedStrip && !protectNearComplete
                                                  && ((!undersizedTemple && !undersizedLair && !undersizedTreasury && !isProtectedRoomType(rType))
                                                      || rType == CRoom_typeId_Library
                                                      || rType == CRoom_typeId_Workshop
                                                      || rType == CRoom_typeId_CombatPit)));
                    if (allowStripSell
                        && cp->world->v_testCoordsInBounds_509090((uint32_t) room->firstSlab.x,
                                                                  (uint32_t) room->firstSlab.y)
                        && cp->world->fun_5092B0(room->firstSlab.x, room->firstSlab.y, (int16_t) myTag)) {
                        int goldBefore = cp->cplayer->money;
                        int sold = 0;
                        for (const dk2::Pos2ub &s : slabs) {
                            int sx = (int) s.x;
                            int sy = (int) s.y;
                            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) sx, (uint32_t) sy)) continue;
                            if (!cp->world->fun_5092B0(sx, sy, (int16_t) myTag)) continue;
                            cp->world->rooms.sub_4F0840(sx, sy, sx, sy);
                            int ok = cp->cplayer->destroyRoom(sx, sy, 1);
                            cp->world->rooms.sub_4F09B0((uint32_t) sx, (uint32_t) sy, (uint32_t) sx, (uint32_t) sy);
                            if (ok) ++sold;
                        }
                        recordTagCooldown(tactics->roomGeoCooldowns, 16,
                                          tactics->roomGeoCooldownNext, rTag, tick, sold > 0);
                        if (sold > 0) {
                            invalidateTickCaches(cp);
                            tactics->lastAiRoomSaleTick = tick;
                            if (stalledBrokenSecondary) {
                                tactics->lastBrokenRoomSellType = (uint8_t) rType;
                                tactics->lastBrokenRoomSellTick = tick;
                            }
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] room-geometry-fix: player=%d tick=%u roomTag=%u type=%u(%s) "
                                  "at (%u,%u) bb=%dx%d slabs=%d func=%d cap=%u -> %s "
                                  "(sold=%d gold=%d->%d)",
                                  (int) myTag, tick, (unsigned) rTag, (unsigned) rType,
                                  friendlyRoomName((int) rType), (unsigned) rCx, (unsigned) rCy,
                                  bbW, bbH, slabCount, rFunc, (unsigned) rCap,
                                  stalledBrokenSecondary ? "sold-stalled-broken" : "sold-useless-strip",
                                  sold, goldBefore, cp->cplayer->money);
                            return tendancySpeedLeft;
                        }
                    }
                }
            }
        }

        if (nextRoomTag == roomTag) break;
        roomTag = nextRoomTag;
    }

    return tendancySpeedLeft;
}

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

    // Select best honestly discovered enemy base/room/contact from fair EnemyContactMemory (prefer discovered rooms!)
    int bestTargetX = -1, bestTargetY = -1;
    int bestTargetScore = INT32_MIN;
    int bestObsPwr = 0;
    for (int i = 0; i < 16; ++i) {
        const PlayerTactics::EnemyContactMemory &mem = tactics->enemyMemory[i];
        if (!mem.seen) continue;
        uint32_t age = (tick >= mem.lastContactTick) ? (tick - mem.lastContactTick) : 0u;
        if (age > 4800u && !mem.hasDiscoveredRoom) continue;
        int tx = mem.hasDiscoveredRoom ? (int) mem.discoveredRoomX : (int) mem.lastContactX;
        int ty = mem.hasDiscoveredRoom ? (int) mem.discoveredRoomY : (int) mem.lastContactY;
        if (tx <= 2 || ty <= 2) continue;
        int sc = (mem.hasDiscoveredRoom ? 400 : 120) - (int) std::min<uint32_t>(age / 30u, 200u);
        if (sc > bestTargetScore) {
            bestTargetScore = sc;
            bestTargetX = tx;
            bestTargetY = ty;
            bestObsPwr = mem.observedPower;
        }
    }
    if (bestTargetX < 0 || bestTargetY < 0) return tendancySpeedLeft;

    // ------------------------------------------------------------------------
    // v22.2 PHASE A: PROACTIVE FIRST-STRIKE, COUNTER-PUSH & HEART CLOSE-OUT CTA
    // Stock DK2 often sits passive for 10,000+ ticks even with 200+ kills & 2:1 army advantage.
    // Actively seize tempo on winning defenses (Counter-Push) or clear military advantage!
    // ------------------------------------------------------------------------
    bool ctaActiveNow = ((cp->flags & MCPF_CallToArmsInUse) != 0);
    int manaPctNow = (cp->cplayer->maxMana > 0)
                     ? (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana)
                     : 0;
    // v26.0 Wave 4D (#29b): Don't let a minor 1-unit border skirmish block a planned army push!
    if (!ctaActiveNow && !tactics->situation.heartInDanger
        && tactics->situation.fightingCount * 3 <= living
        && cp->cplayer->fun_4BAFA0(kSpellCallToArms) == 3
        && manaPctNow >= 22 && avgHp >= 72
        && (tactics->lastProactiveCtaTick == 0u || tick < tactics->lastProactiveCtaTick
            || (tick - tactics->lastProactiveCtaTick) >= 360u)) {
        auto arch = tactics->archetype;
        int minPushArmy = (arch == PlayerTactics::KeeperArchetype::TempoAggressor
                           || arch == PlayerTactics::KeeperArchetype::SiegeBreaker
                           || arch == PlayerTactics::KeeperArchetype::BloodWarlord) ? 9
                          : ((arch == PlayerTactics::KeeperArchetype::GoldenTycoon) ? 13 : 11);
        int ownPwr = 0;
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (isLivingCombatCreature(c)) ownPwr += std::max(50, defenceFor(c));
        }
        int killsTot = std::max(0, (int) cp->cplayer->statictics.enemyCreaturesKilled);
        bool counterPushReady = isPostSkirmishWindowActive(tactics, tick) && living >= 8
                                && ownPwr >= std::max(300, bestObsPwr);
        bool dominancePush = (living >= minPushArmy)
                             && (tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage
                                 || killsTot >= tactics->totalArmyLosses + 8
                                 || ownPwr * 100 >= std::max(300, bestObsPwr) * 120
                                 || (tick >= 4800u && living >= minPushArmy + 3));
        if (counterPushReady || dominancePush) {
            tactics->fairCtaTargetX = (uint16_t) bestTargetX;
            tactics->fairCtaTargetY = (uint16_t) bestTargetY;
            tactics->lastProactiveCtaTick = tick;
            char afterCta = patch::smart_ai::tickFairCallToArmsStart(cp, tendancySpeedLeft);
            if (afterCta < tendancySpeedLeft) {
                ++tactics->proactiveCtaCount;
                aiLog("[smart_ai] proactive-tempo-push: player=%d tick=%u mode=%s target=(%d,%d) army=%d avgHp=%d%% ownPwr=%d obsPwr=%d (total=%d)",
                      (int) cp->cplayer->f0_tagId, tick,
                      counterPushReady ? "counter-push" : "first-strike-closeout",
                      bestTargetX, bestTargetY, living, avgHp, ownPwr, bestObsPwr, tactics->proactiveCtaCount);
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
                int d = std::abs(x - bestTargetX) + std::abs(y - bestTargetY);
                if (d < bestWallDist) {
                    bestWallDist = d;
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
    if (tagged > 0) {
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
                    wantLock = false;
                    reason = "area-safe";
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
            if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, ex, ey, 5) > 0) continue;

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

    std::vector<dk2::CCreature *> freeImps;
    collectFreeIdleImps(cp, hotPoints, hotCount, freeImps);
    if (freeImps.empty()) return tendancySpeedLeft;

    dk2::CCreature *bestImp = pickNearestIdleImp(
        cp, *tactics, freeImps, tactics->prisonerImpCooldowns, 8, bestX, bestY, tick);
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
    // v16.0 Phase 2: Cap total built bridge slabs (prevents 64-slab sideways water gold drain on AI_NeonDuel!).
    if (tactics->bridgesBuiltSlabs >= 24) {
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
    // v15.0 Phase 2 (Alcatraz / Islands): allow spanning wide 10..14 tile straits once midgame army & gold allow.
    int maxBridgeRay = (allowExpansionBridges && bridgeArmy >= 12 && cp->cplayer->money >= minCost * 4 + 2000) ? 14 : 9;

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

                // Never burn WoodenBridge over Lava: require StoneBridge if any Lava tile is in the span
                bool hasLava = (firstTerr == kTerrainLava);
                if (hasLava && !canStone) continue;

                int span = 0;
                int landX = -1, landY = -1;
                bool validSpan = true;
                for (int step = 0; step < maxBridgeRay; ++step) {
                    int px = sx + dx * step;
                    int py = sy + dy * step;
                    if (px < 2 || py < 2 || px >= mapW - 2 || py >= mapH - 2) {
                        validSpan = false;
                        break;
                    }
                    bool tileKnown = isGridCellVisible(visGrid, visW, visH, px, py)
                                     || isTileExplored(*tactics, px, py);
                    if (!tileKnown) {
                        // v19.6 Loser-Autopsy Fix: Allow up to 8-tile ocean exploration probes toward MapCenter
                        // on wide island maps (e.g., Islands / Alcatraz) when army >= 8 so keepers fairly
                        // bridge across 6-10 tile straits instead of sitting isolated for 18,000 ticks!
                        int dCurCtr = std::abs(sx - mapW / 2) + std::abs(sy - mapH / 2);
                        int dNextCtr = std::abs(px - mapW / 2) + std::abs(py - mapH / 2);
                        int maxFogStep = (allowExpansionBridges && (bridgeArmy >= 8 || trappedOnSmallIsland)
                                          && dNextCtr < dCurCtr) ? 8 : 5;
                        if (step >= 1 && step <= maxFogStep) {
                            landX = px;
                            landY = py;
                            span = step;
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
                        if (hasLava && !canStone) { validSpan = false; break; }
                        ++span;
                        continue;
                    }
                    // Hit opposite shore!
                    landX = px;
                    landY = py;
                    break;
                }
                if (!validSpan || span <= 0 || landX < 0) continue;

                // Evaluate opposite shore strictly using fair visibility / explored info
                int bType = hasLava ? CRoom_typeId__StoneBridge
                                    : (canWood ? CRoom_typeId_WoodenBridge : CRoom_typeId__StoneBridge);
                int bCost = (bType == CRoom_typeId__StoneBridge) ? stoneCost : woodCost;
                int minMoneyNeeded = islandGoldFamine
                                     ? (bCost * 2)
                                     : ((span > 9) ? (bCost * 4 + 2000) : (bCost * std::min(span, 3) + 800));
                if (cp->cplayer->money < minMoneyNeeded) continue;
                if (span > 9 && (!allowExpansionBridges || (!islandGoldFamine && bridgeArmy < 12))) continue;

                int shoreValue = 0;
                const char *reason = "shore";
                bool shoreKnown = isGridCellVisible(visGrid, visW, visH, landX, landY)
                                  || isTileExplored(*tactics, landX, landY);
                if (!shoreKnown) {
                    if (!allowExpansionBridges) continue;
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
                    if (!ltd || lTerr == kTerrainImpenetrableRock
                        || ((ltd->_flags & 0x01) != 0 && (ltd->_flags & 0x08) == 0)) continue;
                    if (lOwner == myTag) continue;

                    bool isEnemy = (lOwner != 0 && lOwner != dk2::g_neutralPlayerId
                                    && lOwner != dk2::g_goodPlayerId
                                    && lOwner < 4096u && dk2::sceneObjectsPresent[lOwner]
                                    && cp->cplayer->fun_4BF390(lOwner) != 0);
                    bool isReadyHeroShore = (lOwner == dk2::g_goodPlayerId
                                             && bridgeInv.prison.rooms > 0
                                             && bridgeArmy >= 6);
                    if (goldHintHasRemainingGold(cp->world, landX, landY, 3, tactics)) {
                        if (!allowGoldBridges) continue;
                        shoreValue = 620;
                        reason = "gold-vein";
                    } else if (lTerr == kTerrainNeutralManaVault) {
                        if (!allowExpansionBridges) continue;
                        shoreValue = 560;
                        reason = "mana-vault";
                    } else if (isEnemy) {
                        if (!allowExpansionBridges) continue;
                        shoreValue = 540;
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
    int maxBuildNow = std::min(3, bestSpan);
    for (int step = 0; step < maxBuildNow; ++step) {
        if (cp->cplayer->money < costPerSlab) break;
        int bx = bestStartX + bestDx * step;
        int by = bestStartY + bestDy * step;
        if (cp->cplayer->fun_4C5B40((uint32_t) bx, (uint32_t) by, bestBridgeType, 0, 0)) {
            ++built;
        } else {
            break;
        }
    }
    if (built > 0) {
        invalidateTickCaches(cp);
        if (!bestFromExisting) {
            tactics->lastNewBridgeStartTick = tick;
        }
        tactics->bridgesBuiltSlabs += built;
        aiLog("[smart_ai] smart-bridge-builder: player=%d tick=%u built %d/%d %s slab(s) from (%d,%d) dir=(%d,%d) target=%s (total=%d)",
              (int) myTag, tick, built, bestSpan,
              (bestBridgeType == CRoom_typeId__StoneBridge) ? "StoneBridge" : "WoodenBridge",
              bestStartX, bestStartY, bestDx, bestDy, bestReason, tactics->bridgesBuiltSlabs);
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
        case 120u:  // WeakenWalls: fire when enemy is known & pushing/breaching (never stack 3x in 40 ticks!)
            if (typeOnCooldown(120u, 2400u)) break;
            if (contacts > 0 && (ctaActive || tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage || tick >= 6000u)) {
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
                            // Also include 1 adjacent bridge slab so enemies cannot instantly step onto the next tile
                            for (const dk2::Pos2ub &s : slabs) {
                                if (sellSlabs.size() >= 4u) break;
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
                                    // Sell up to 3 middle slabs of the bridge to cleanly sever the crossing
                                    size_t mid = slabs.size() / 2;
                                    size_t lo = (mid > 0) ? (mid - 1) : 0;
                                    size_t hi = std::min(slabs.size(), lo + 3);
                                    for (size_t si = lo; si < hi; ++si) {
                                        sellSlabs.push_back(slabs[si]);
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
    bool defReady = (tactics->lastDefensiveMicroTick == 0u || tick < tactics->lastDefensiveMicroTick
                     || (tick - tactics->lastDefensiveMicroTick) >= 6u);
    bool offReady = (tactics->lastCombatMicroTick == 0u || tick < tactics->lastCombatMicroTick
                     || (tick - tactics->lastCombatMicroTick) >= offCd);
    if (!defReady && !offReady) return tendancySpeedLeft;

    const bool ctaActive = ((cp->flags & MCPF_CallToArmsInUse) != 0) || tactics->fairCtaActive;
    const bool inCombat = hasRealCombat(cp) || isSiegeCombatAlarmActive(cp);
    if (!inCombat && !ctaActive) return tendancySpeedLeft;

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

    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        pTag = other->nextIdx;
        if (other == cp->cplayer || other->status != 0) continue;
        if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
        bool keeperOwner = (other->f0_tagId != dk2::g_goodPlayerId && other->f0_tagId != dk2::g_neutralPlayerId);
        uint16_t cTag = other->ownedCreature_first;
        for (int guard = 0; guard < 256 && cTag > 0 && enemyCount < 32; ++guard) {
            dk2::CCreature *ec = (dk2::CCreature *) getSceneObjectSafe(cTag);
            if (!ec) break;
            uint16_t nextTag = ec->fC_playerNodeY;
            if (ec->f3C_health > 0 && ec->creatureData && !isWorker(ec)
                && ec->cstate.currentStateId != 0xD8
                && ec->cstate.currentStateId != 51
                && ec->cstate.currentStateId != 52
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
        if (!c || !isLivingCombatCreature(c) || !c->_belongsTo(myTag)) return false;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) return false;
        if ((c->stateFlags & 0x00200001u) != 0) return false;
        if (c->cstate.currentStateId == 0xD8 || c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xC5
            || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52) return false;
        if (isCreatureInCombatPit(c)) return false;
        int cx = (int) (c->f16_pos.x >> 12);
        int cy = (int) (c->f16_pos.y >> 12);
        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) return false;
        dk2::MyMapElement *me = cp->world->v_getMapElem(cx, cy);
        return me && (me->_playerIdFFF & 0x0FFFu) == myTag;
    };

    auto isBusyInEcoRoom = [&](const dk2::CCreature *c) -> bool {
        if (!c) return false;
        // v24.5: Never sniper-drop / proxy-drop a creature freshly moved by role-micro or dismissed into Entrance!
        if (wasTagOnCooldown(tactics->roleMicroCooldowns, c->f0_tagId, tick, 120u)) return true;
        int cx = (int) (c->f16_pos.x >> 12);
        int cy = (int) (c->f16_pos.y >> 12);
        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) return false;
        dk2::MyMapElement *me = cp->world->v_getMapElem(cx, cy);
        if (!me) return false;
        dk2::CRoom *rm = me->getRoom();
        if (!rm || rm->destroyed) return false;
        // v26.0 Wave 4D (#33): Unified researcher & Workshop crafter guards (no duplicate rules!).
        if (isProtectedResearcher(cp, c) || isProtectedWorkshopCrafter(cp, c)) return true;
        return false;
    };

    auto countEnemiesWithin = [&](int tx, int ty, int chebR, bool meleeOnly = false, bool openOnly = false) -> int {
        int cnt = 0;
        for (int i = 0; i < enemyCount; ++i) {
            if (meleeOnly && enemies[i].role != DropRole::Melee) continue;
            if (std::max(std::abs(enemies[i].x - tx), std::abs(enemies[i].y - ty)) <= chebR) {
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

    auto isTrueBacklinerType = [](int tid) -> bool {
        return tid == 5 /*Warlock*/ || tid == 6 /*DarkElf*/ || tid == 8 /*Vampire*/
               || tid == 23 /*DarkAngel*/ || tid == 4 /*Mistress*/
               || tid == 34 /*Almeric*/ || tid == 36 /*Zenobia*/ || tid == 38 /*Dominique*/
               || tid == 42 /*Kessler*/ || tid == 44 /*Zachariah*/ || tid == 45 /*Maiden*/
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
        ai.isBackliner = isTrueBacklinerType(tid);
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
            if (!reaperDanger) {
                if (a.inRecovery) continue;
                // When Heart itself is under direct assault, keep close defenders (< 7 tiles) on duty
                int dHeart = std::max(std::abs(a.x - heartX), std::abs(a.y - heartY));
                if (tactics->situation.heartInDanger && dHeart <= 7) continue;
                // v17.1 Self-Play Audit Fix: Never strip a thin frontline (<= 3 allies left on this front!)
                // and keep elite pull-out threshold disciplined (<= 30% elite, <= 24% std) so Heal gets value!
                int localAllies = 0;
                for (const AllyInfo &o : allies) {
                    if (!o.inRecovery && !o.isScout && o.hpPct > 25
                        && std::max(std::abs(o.x - a.x), std::abs(o.y - a.y)) <= 5) {
                        ++localAllies;
                    }
                }
                // v17.1 + v26.0 Wave 4C (#24): Never abandon Lv5+ VIP veterans/backliners away from Heart just
                // because <=3 healthy allies remain on a thinning front!
                int minLocalAllies = (a.level >= 5 && (a.isElite || a.isBackliner)) ? 1 : (a.level >= 4 ? 2 : 3);
                if (localAllies <= minLocalAllies) continue;
                int cutoff = a.isElite ? 30 : (a.level >= 2 ? 24 : 18);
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
                // v21.0 NecroLord Vampire Preservation (<= 40% HP so Vampires never lose a level) & CrimsonAssassin Mistress save!
                if (syn.necroWeight >= 55 && a.c->typeId == 8 /*Vampire*/) {
                    cutoff = std::max(cutoff, 40);
                }
                if (syn.assassinWeight >= 55 && (a.c->typeId == 4 /*Mistress*/ || a.level >= 4)) {
                    cutoff = std::max(cutoff, 35);
                }
                // v22.3/v22.4/v22.6 Slow Bile Demon, Dark Angel & Converted Hero Virtuoso Hand-Saves!
                if (isBileDemonCreature(a.c)) {
                    cutoff = std::max(cutoff, (a.level >= 4) ? 38 : 32);
                }
                if (isDarkAngelCreature(a.c)) {
                    cutoff = std::max(cutoff, 38);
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
                if (a.hpPct > cutoff) continue;
                if (wasRecentlyEvacuated(*tactics, a.c->f0_tagId, tick)) continue;
                // v26.0 Wave 4E (#36): Never ping-pong a creature already resting in an own Lair/Hatchery/Temple
                // after pull-out when no enemy is in melee (r<=2) and it isn't actively in battle!
                if (findWoundedRecovery(*tactics, a.c->f0_tagId, tick) != nullptr
                    && a.c->isInBattleFlag == 0
                    && countEnemiesWithin(a.x, a.y, 2, false, true) == 0) {
                    dk2::MyMapElement *ame = cp->world->v_getMapElem(a.x, a.y);
                    dk2::CRoom *arm = ame ? ame->getRoom() : nullptr;
                    if (arm && !arm->destroyed && arm->playerId == myTag
                        && (arm->typeId == kRoomLair || arm->typeId == kRoomHatchery || arm->typeId == kRoomTemple)) {
                        continue;
                    }
                }
                // v26.0 Wave 4C (#24) + Wave 4H-A (#59): Keep 40t urgent rescue for fresh Lv4+/Elite pull-out,
                // but enforce 120t cooldown if already in woundedRecovery (kills the remaining 43 pull-out|pull-out repeats!).
                uint32_t pullMicroCd = (findWoundedRecovery(*tactics, a.c->f0_tagId, tick) != nullptr)
                                       ? 120u
                                       : ((a.level >= 4 || a.isElite) ? 40u : 240u);
                if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, pullMicroCd)) continue;
                if (minDistToEnemy(a.x, a.y, true) > 5) continue;
                if (isThreatNearHeart(cp, (uint16_t) a.x, (uint16_t) a.y)) continue;
            } else {
                if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 100u)) continue;
            }

            int sc = (reaperDanger ? 700 : 0) + (a.isElite ? 450 : 140) + a.level * 60 + (45 - std::min(45, a.hpPct)) * 9;
            if (sc > worstScore) {
                worstScore = sc;
                worstAlly = &a;
                worstIsReaperEvac = reaperDanger;
            }
        }
        if (worstAlly) {
            uint16_t destX = 0, destY = 0;
            const char *destLabel = nullptr;
            bool preferHatch = (worstAlly->hpPct >= 18 && cp->cplayer->mana < 40000);
            // v26.0 Wave 4E (#36) + Wave 4F (#44): Scan ALL owned rooms of roomType (never drop into a
            // frontline 2x2 Forward Proxy Hatchery!), reject any room within r<=8 of an enemy Horned Reaper,
            // and strongly prefer r<=5 enemy-free + closest to own Heart (fallback to r<=3 if needed)!
            auto tryRoom = [&](uint8_t roomType, const char *label) -> bool {
                uint16_t bestRx = 0, bestRy = 0;
                int bestRScore = INT32_MIN;
                uint16_t rTagP = cp->cplayer->roomList;
                for (int rg = 0; rg < 128 && isValidRoomTag(rTagP); ++rg) {
                    dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rTagP];
                    uint16_t nextR = rm->playerRoomListNodeY;
                    if (!rm->destroyed && !rm->beingDeleted && rm->playerId == myTag && rm->typeId == roomType) {
                        uint16_t rx = 0, ry = 0;
                        if (findValidRoomDropTile(cp->world, myTag, worstAlly->c, rm, rx, ry)) {
                            if (countEnemiesWithin((int) rx, (int) ry, 3, false, true) == 0
                                && !isVisibleEnemyReaperNear(cp, visGrid, visW, visH, (int) rx, (int) ry, 8)) {
                                bool safeR5 = (countEnemiesWithin((int) rx, (int) ry, 5, false, true) == 0);
                                int dH = std::abs((int) rx - heartX) + std::abs((int) ry - heartY);
                                int sc = (safeR5 ? 500 : 0) + (rm->size >= 9 ? 120 : 0) - dH * 6;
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
            bool foundDest = preferHatch
                ? (tryRoom(kRoomHatchery, "Hatchery") || tryRoom(kRoomLair, "Lair") || tryRoom(kRoomTemple, "Temple"))
                : (tryRoom(kRoomLair, "Lair") || tryRoom(kRoomHatchery, "Hatchery") || tryRoom(kRoomTemple, "Temple"));

            if (foundDest && safeMoveCreatureToTile(cp, worstAlly->c, destX, destY, "pro-micro-pullout")) {
                tactics->lastDefensiveMicroTick = tick;
                ++tactics->combatMicroPullOuts;
                recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                  tactics->combatMicroCooldownNext, worstAlly->c->f0_tagId, tick, true);
                int grace = (worstIsReaperEvac && worstAlly->hpPct >= 80)
                            ? 100
                            : std::max(210, woundedRecoveryGraceTicks());
                rememberWoundedRecovery(*tactics, worstAlly->c->f0_tagId, tick, grace);
                invalidateTickCaches(cp);
                aiLog("[smart_ai] combat-micro: player=%d tick=%u action=%s tag=%d type=%d lvl=%d hp=%d%% -> %s(%u,%u)",
                      (int) myTag, tick, worstIsReaperEvac ? "reaper-evac" : "pull-out",
                      (int) worstAlly->c->f0_tagId, (int) worstAlly->c->typeId,
                      worstAlly->level, worstAlly->hpPct, destLabel, (unsigned) destX, (unsigned) destY);
                return (char) (tendancySpeedLeft - 1);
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
                if (std::max(std::abs(a.x - tc.x), std::abs(a.y - tc.y)) > 2) continue;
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
            if (safeMoveCreatureToTile(cp, turncoatVictim->c, safeX, safeY, "anti-turncoat-save")) {
                tactics->lastDefensiveMicroTick = tick;
                ++tactics->combatMicroPullOuts;
                recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                  tactics->combatMicroCooldownNext, turncoatVictim->c->f0_tagId, tick, true);
                invalidateTickCaches(cp);
                aiLog("[smart_ai] combat-micro: player=%d tick=%u action=anti-turncoat-save tag=%d type=%d lvl=%d hp=%d%% -> Heart(%u,%u)",
                      (int) myTag, tick, (int) turncoatVictim->c->f0_tagId, (int) turncoatVictim->c->typeId,
                      turncoatVictim->level, turncoatVictim->hpPct, (unsigned) safeX, (unsigned) safeY);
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
            if (a.hpPct <= 42) continue;
            int adjMelee = countEnemiesWithin(a.x, a.y, 1, true, true);
            // v19.0 Arcane Caster Preservation: kite proactively if melee closes to <= 2 tiles on a wounded caster
            if (adjMelee <= 0 && !(syn.casterPreserveWeight >= 55 && a.hpPct < 75
                                   && countEnemiesWithin(a.x, a.y, 2, true, true) > 0)) {
                continue;
            }
            if (tid == 4 /*Mistress*/ && a.hpPct >= 68 && adjMelee < 2) continue;
            if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 160u)) continue;

            int sc = a.level * 55 + std::max(1, adjMelee) * 130 + (100 - a.hpPct);
            if (sc > bestKiteScore) {
                bestKiteScore = sc;
                pinnedRanged = &a;
            }
        }
        if (pinnedRanged) {
            int bestX = -1, bestY = -1, bestTileScore = INT32_MIN;
            int toHeartX = heartX - fightX;
            int toHeartY = heartY - fightY;
            for (int dy = -5; dy <= 5; ++dy) {
                for (int dx = -5; dx <= 5; ++dx) {
                    int step = std::max(std::abs(dx), std::abs(dy));
                    if (step < 2 || step > 5) continue;
                    int tx = pinnedRanged->x + dx;
                    int ty = pinnedRanged->y + dy;
                    if (!isValidOwnDropTile(pinnedRanged->c, tx, ty)) continue;
                    int dEn = minDistToEnemy(tx, ty, true);
                    if (dEn < 2 || dEn > 5) continue;
                    if (countEnemiesWithin(tx, ty, 1, false, true) > 0) continue;

                    int sc = (dEn == 3 ? 220 : (dEn == 2 || dEn == 4 ? 160 : 80));
                    int nearTanks = countFriendlyTanksNear(tx, ty, 3, pinnedRanged->c);
                    sc += std::min(nearTanks, 3) * 80;
                    if ((tx - fightX) * toHeartX + (ty - fightY) * toHeartY > 0) sc += 85;
                    // v19.0 Trap-Killbox Anchor: kite back directly behind friendly Sentry/Freeze/Lightning traps!
                    if (syn.trapKillboxWeight >= 40) {
                        int forts = countOwnFortsBehindLine(tx, ty, 3);
                        if (forts > 0) sc += std::min(forts, 2) * 115;
                    }
                    if (sc > bestTileScore) {
                        bestTileScore = sc;
                        bestX = tx;
                        bestY = ty;
                    }
                }
            }
            if (bestX >= 0 && safeMoveCreatureToTile(cp, pinnedRanged->c,
                                                     (uint16_t) bestX, (uint16_t) bestY, "pro-micro-kite")) {
                tactics->lastDefensiveMicroTick = tick;
                tactics->lastKiteBackTick = tick;
                ++tactics->combatMicroKites;
                recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                  tactics->combatMicroCooldownNext, pinnedRanged->c->f0_tagId, tick, true);
                invalidateTickCaches(cp);
                aiLog("[smart_ai] combat-micro: player=%d tick=%u action=kite-back tag=%d type=%d lvl=%d hp=%d%% (%d,%d)->(%d,%d) dEn=%d",
                      (int) myTag, tick, (int) pinnedRanged->c->f0_tagId, (int) pinnedRanged->c->typeId,
                      pinnedRanged->level, pinnedRanged->hpPct, pinnedRanged->x, pinnedRanged->y,
                      bestX, bestY, minDistToEnemy(bestX, bestY, true));
                --tendancySpeedLeft;
                if (tendancySpeedLeft <= 0) return 0;
            }
        }
    }

    // v26.0 Wave 4H-B (#74 — binary-verified against DKII-DX.exe 0x004918D7!):
    // Standalone Combat Mistress Slap pass over allies (NOT right after dropThingFromHand, because
    // sub_4918B0 explicitly returns 0 in state 0x4C / 76 drop-stun!). Strictly Mistress (4) / Dominique (38),
    // strictly on own tile, hp >= 85%, isInBattleFlag == 0, speedChangeTimer == 0, currentStateId != 0x4C,
    // with wrap-safe >= 45t lastWorkSlapTick cooldown so async GameAction(62) never spams every tick!
    bool mistressSlapCdReady = (tactics->lastWorkSlapTick == 0u || tick < tactics->lastWorkSlapTick
                                || (tick - tactics->lastWorkSlapTick) >= 45u);
    if ((enemyCount > 0 || ctaActive) && mistressSlapCdReady && tendancySpeedLeft > 0) {
        for (const AllyInfo &a : allies) {
            dk2::CCreature *c = a.c;
            if (!c || a.inRecovery || a.isScout) continue;
            uint8_t tid = c->typeId;
            if (tid != 4u /*Mistress*/ && tid != 38u /*Dominique*/) continue;
            if (c->f3C_health <= 0 || c->isInBattleFlag != 0 || c->speedChangeTimer != 0) continue;
            if (c->cstate.currentStateId == 0x4C || (c->stateFlags & 0x00200001u) != 0) continue;
            if (a.hpPct < 85 || cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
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
                --tendancySpeedLeft;
                aiLog("[smart_ai] combat-micro: player=%d tick=%u action=combat-mistress-slap tag=%d type=%u lvl=%d hp=%d%%",
                      (int) myTag, tick, (int) c->f0_tagId, (unsigned) tid, (int) c->level, a.hpPct);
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
                if (a.role != DropRole::Melee || a.hpPct < 70 || a.c->isInBattleFlag != 0) continue;
                if (assassinOnMage->level >= 3 && a.level < 2 && !a.isElite) continue;
                if (wasRecentlyEvacuated(*tactics, a.c->f0_tagId, tick)) continue;
                if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, a.c->f0_tagId, tick, 180u)) continue;
                if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, 240u)) continue;
                if (wasTagOnCooldown(tactics->roleMicroCooldowns,
                                     (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                                     a.c->f0_tagId, tick, 300u)) continue;
                int dToMage = std::max(std::abs(a.x - threatenedMage->x), std::abs(a.y - threatenedMage->y));
                if (dToMage <= 3) continue;
                int sc = a.level * 55 + a.hpPct + (a.isElite ? 120 : 0);
                if (sc > bgScore) {
                    bgScore = sc;
                    bodyguard = &a;
                }
            }
            if (bodyguard) {
                uint16_t peelX = 0, peelY = 0;
                if (findValidDropTileAroundPoint(cp->world, myTag, bodyguard->c,
                                                 (uint16_t) threatenedMage->x, (uint16_t) threatenedMage->y,
                                                 2, peelX, peelY)
                    && isValidOwnDropTile(bodyguard->c, (int) peelX, (int) peelY)
                    && hasDirectOpenPath((int) peelX, (int) peelY, threatenedMage->x, threatenedMage->y)
                    && countEnemiesWithin((int) peelX, (int) peelY, 3, false, true)
                       < countFriendlyTanksNear((int) peelX, (int) peelY, 3, bodyguard->c) + 3
                    && safeMoveCreatureToTile(cp, bodyguard->c, peelX, peelY, "pro-micro-peel")) {
                    tactics->lastCombatMicroTick = tick;
                    tactics->lastPeelDropTick = tick;
                    ++tactics->combatMicroDrops;
                    recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                      tactics->combatMicroCooldownNext, bodyguard->c->f0_tagId, tick, true);
                    invalidateTickCaches(cp);
                    aiLog("[smart_ai] combat-micro: player=%d tick=%u action=peel-drop tag=%d type=%d lvl=%d hp=%d%% -> (%u,%u) guarding mage=%d vs assassin(type=%u lv%d)",
                          (int) myTag, tick, (int) bodyguard->c->f0_tagId, (int) bodyguard->c->typeId,
                          bodyguard->level, bodyguard->hpPct, (unsigned) peelX, (unsigned) peelY,
                          (int) threatenedMage->c->f0_tagId, (unsigned) assassinOnMage->c->typeId, assassinOnMage->level);
                    --tendancySpeedLeft;
                    if (tendancySpeedLeft <= 0) return 0;
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // MANEUVER 3: TANK SNIPER-DROP ONTO EXPOSED REACHABLE ENEMY BACKLINE / BREACH
    // Strict open-path check prevents 100% of wall-drop loops against sealed Heroes!
    // ------------------------------------------------------------------------
    if (enemyCount > 0) {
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
            if (enemies[i].role == DropRole::RangedOrMagic && ourTanksOn < 2) {
                int sc = 360 + enemies[i].level * 45 - ourTanksOn * 120
                         + (enemies[i].isKeeperEnemy ? 80 : 0) + synTgtBonus;
                if (sc > bestTargetScore) {
                    bestTargetScore = sc;
                    targetEnemyIdx = i;
                }
            } else if ((vipExecute || homeBreach || (ourTanksOn == 0 && enemyCount >= 2)) && enemies[i].isKeeperEnemy) {
                int sc = 160 + enemies[i].level * 30 + synTgtBonus;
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
                if (!a.pickable || a.isScout || a.busyEco || a.hpPct < 70) continue;
                // v18.2/v21.3: Only true frontline fighters (or healthy Mistress >= 70% for CrimsonAssassin / >= 75% otherwise)
                // qualify for sniper-drop; NEVER drop fragile Warlocks/DarkElves/Vampires into melee!
                int mistressHpFloor = (syn.assassinWeight >= 55) ? 70 : 75;
                bool healthyMistress = (a.c->typeId == 4 /*Mistress*/ && a.hpPct >= mistressHpFloor);
                if (a.isBackliner && !healthyMistress) continue;
                if (a.role != DropRole::Melee && !healthyMistress) continue;
                // Don't feed Lv1 goblins to Lv5+ enemies — send real combat tanks!
                if (tgt.level >= 5 && a.level < 3 && !a.isElite) continue;
                if (wasRecentlyEvacuated(*tactics, a.c->f0_tagId, tick)) continue;
                if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, a.c->f0_tagId, tick, 180u)) continue;
                // v26.0 Wave 4H-B (#11): Respect roleMicroCooldowns (300u) in sniper-drop just like proxy-drop
                // so freshly seated Workshop crafters aren't yanked back out into battle!
                if (wasTagOnCooldown(tactics->roleMicroCooldowns,
                                     (int) (sizeof(tactics->roleMicroCooldowns) / sizeof(tactics->roleMicroCooldowns[0])),
                                     a.c->f0_tagId, tick, 300u)) continue;
                uint32_t sniperCd = (syn.assassinWeight >= 55) ? 240u : 360u;
                if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, a.c->f0_tagId, tick, sniperCd)) continue;
                int dToTgt = std::max(std::abs(a.x - tgt.x), std::abs(a.y - tgt.y));
                int minSnipeDist = (syn.assassinWeight >= 55) ? 4 : 6;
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
                for (int dy = -2; dy <= 2; ++dy) {
                    for (int dx = -2; dx <= 2; ++dx) {
                        int d = std::max(std::abs(dx), std::abs(dy));
                        if (d < 1 || d > 2) continue;
                        int tx = tgt.x + dx;
                        int ty = tgt.y + dy;
                        if (!isValidOwnDropTile(bestTank->c, tx, ty)) continue;
                        // CRITICAL: verify direct open path from drop tile to target (no wall between them!)
                        if (!hasDirectOpenPath(tx, ty, tgt.x, tgt.y)) continue;
                        if (countEnemiesWithin(tx, ty, 0) > 0) continue;
                        // v17.2 Self-Play Audit Fix: Anti-suicide drop! Never drop a solo tank into >= 3 outnumbered enemies!
                        int localEn3 = countEnemiesWithin(tx, ty, 3, false, true);
                        int localAl3 = countFriendlyTanksNear(tx, ty, 3, bestTank->c);
                        if (localEn3 >= localAl3 + 3) continue;
                        int adjEn = countEnemiesWithin(tx, ty, 1, false, true);
                        int sc = (d == 1 ? 180 : 140) - std::max(0, adjEn - 1) * 70;
                        if (sc > bestDropScore) {
                            bestDropScore = sc;
                            dropX = tx;
                            dropY = ty;
                        }
                    }
                }
                if (dropX >= 0 && safeMoveCreatureToTile(cp, bestTank->c,
                                                         (uint16_t) dropX, (uint16_t) dropY, "pro-micro-sniper")) {
                    tactics->lastCombatMicroTick = tick;
                    ++tactics->combatMicroDrops;
                    recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                      tactics->combatMicroCooldownNext, bestTank->c->f0_tagId, tick, true);
                    invalidateTickCaches(cp);
                    --tendancySpeedLeft;
                    aiLog("[smart_ai] combat-micro: player=%d tick=%u action=sniper-drop tag=%d type=%d lvl=%d hp=%d%% -> (%d,%d) vs enemy(%s lv%d at %d,%d)",
                          (int) myTag, tick, (int) bestTank->c->f0_tagId, (int) bestTank->c->typeId,
                          bestTank->level, bestTank->hpPct, dropX, dropY,
                          dropRoleName(tgt.role), tgt.level, tgt.x, tgt.y);
                    return tendancySpeedLeft;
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
    if ((enemyCount > 0 && (inCombat || ctaActive)) || freshCtaSurge) {
        struct StragCand {
            const AllyInfo *ally = nullptr;
            int score = INT32_MIN;
        };
        std::vector<StragCand> stragCands;
        stragCands.reserve(16);
        for (const AllyInfo &a : allies) {
            if (!a.pickable || a.isScout || a.busyEco || a.inRecovery) continue;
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
            if ((a.c->typeId == 5 /*Warlock*/ || a.c->typeId == 34 /*Almeric*/)
                && isSpellPendingResearch(cp, kSpellHeal)) continue;
            if (countEnemiesWithin(a.x, a.y, 2, false, true) > 0) continue;

            int dFight = std::max(std::abs(a.x - fightX), std::abs(a.y - fightY));
            // Only proxy-drop real combat strength (lv >= 2 or elite) when far from frontline!
            // v25.0b + v26.0 (#19): Unified isProtectedResearcher() across all 4 call sites!
            if (isProtectedResearcher(cp, a.c)) {
                continue;
            }
            // v22.3/v22.6: Slow Bile Demons & Giants qualify for hand-drop even from dFight >= 9!
            bool isBile = isBileDemonCreature(a.c);
            bool isGiant = (a.c->typeId == 15);
            int minProxyDist = (isBile || isGiant) ? 9 : 14;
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

        if (!stragCands.empty()) {
            std::sort(stragCands.begin(), stragCands.end(),
                      [](const StragCand &a, const StragCand &b) { return a.score > b.score; });
            // v26.0 (#11 + Stage 1 #6 + Wave 4D Consolidation): Coordinated wave proxy-drop (2-3 units)
            // with droppedX/Y[] anti-stacking AND unified O(1) cached isTileConnectedToHeart() (-40 lines,
            // exact tol=0 & guaranteed Heart connectivity across bridges/doors!).
            int waveCap = (enemyCount >= 8 && tendancySpeedLeft >= 3) ? 3
                          : ((enemyCount >= 5 && tendancySpeedLeft >= 2) ? 2 : 1);
            int droppedInWave = 0;
            int droppedX[3] = {-1, -1, -1};
            int droppedY[3] = {-1, -1, -1};
            int bestPX = -1, bestPY = -1;

            for (size_t ci = 0; ci < stragCands.size() && droppedInWave < waveCap && tendancySpeedLeft > 0; ++ci) {
                const AllyInfo *straggler = stragCands[ci].ally;
                int curDist = std::max(std::abs(straggler->x - fightX), std::abs(straggler->y - fightY));
                int wantMinD = (straggler->role == DropRole::RangedOrMagic) ? 3 : 2;
                int wantMaxD = (straggler->role == DropRole::RangedOrMagic) ? 9 : 8;
                int candPX = -1, candPY = -1, bestPScore = INT32_MIN;

                for (int dy = -wantMaxD; dy <= wantMaxD; ++dy) {
                    for (int dx = -wantMaxD; dx <= wantMaxD; ++dx) {
                        int d = std::max(std::abs(dx), std::abs(dy));
                        if (d < wantMinD || d > wantMaxD) continue;
                        if (curDist - d < 10) continue;  // must genuinely save >= 10 tiles!
                        int tx = fightX + dx;
                        int ty = fightY + dy;
                        if (tx < 1 || ty < 1 || tx >= mapW - 1 || ty >= mapH - 1) continue;
                        if (!isValidOwnDropTile(straggler->c, tx, ty)) continue;
                        if (countEnemiesWithin(tx, ty, 0) > 0) continue;
                        if (straggler->role == DropRole::RangedOrMagic && countEnemiesWithin(tx, ty, 1, false, true) > 0) continue;
                        // v17.2 Self-Play Audit Fix: Never proxy-drop a lone straggler into an outnumbered enemy killbox!
                        int localEn3 = countEnemiesWithin(tx, ty, 3, false, true);
                        int localWaveNear3 = 0;
                        for (int wi = 0; wi < droppedInWave; ++wi) {
                            if (std::max(std::abs(droppedX[wi] - tx), std::abs(droppedY[wi] - ty)) <= 3) {
                                ++localWaveNear3;
                            }
                        }
                        int localAl3 = countFriendlyTanksNear(tx, ty, 3, straggler->c) + localWaveNear3;
                        if (localEn3 >= localAl3 + 3) continue;
                        // O(1) cached Heart-connectivity check (exact tol=0, bridges passable, never drops into isolated pocket!)
                        if (!isTileConnectedToHeart(cp, (uint16_t) tx, (uint16_t) ty)) continue;
                        if (d <= 6 && !hasDirectOpenPath(tx, ty, fightX, fightY)) continue;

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
                        int sc = (20 - d) * 40 - countEnemiesWithin(tx, ty, 1, false, true) * 65 - crowdAllies * 35;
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

                if (candPX >= 0 && safeMoveCreatureToTile(cp, straggler->c,
                                                          (uint16_t) candPX, (uint16_t) candPY,
                                                          "pro-micro-proxy")) {
                    tactics->lastCombatMicroTick = tick;
                    ++tactics->combatMicroDrops;
                    recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                      tactics->combatMicroCooldownNext, straggler->c->f0_tagId, tick, true);
                    invalidateTickCaches(cp);
                    --tendancySpeedLeft;
                    if (droppedInWave < 3) {
                        droppedX[droppedInWave] = candPX;
                        droppedY[droppedInWave] = candPY;
                    }
                    ++droppedInWave;
                    bestPX = candPX;
                    bestPY = candPY;
                    aiLog("[smart_ai] combat-micro: player=%d tick=%u action=proxy-drop tag=%d type=%d lvl=%d hp=%d%% (%d,%d)->(%d,%d) savedDist=%d",
                          (int) myTag, tick,
                          (int) straggler->c->f0_tagId, (int) straggler->c->typeId,
                          straggler->level, straggler->hpPct, straggler->x, straggler->y,
                          candPX, candPY, curDist - std::max(std::abs(candPX - fightX), std::abs(candPY - fightY)));
                }
            }

            if (droppedInWave > 0 && bestPX >= 0) {

                // v18.1 "Shadow Tactician" (Biervampir signature!): Forward 2x2 Proxy Hatchery near frontline!
                // When our forward staging tile is >= 20 tiles from Heart, gold >= 8,500 & area is safe,
                // build a tiny 2x2 Hatchery (4 slabs) right at the front so pulled-out fighters heal in 3s!
                int dProxyHeart = std::max(std::abs(bestPX - heartX), std::abs(bestPY - heartY));
                int minProxyDist = (syn.assassinWeight >= 55) ? 16 : 20;
                int minProxyGold = (syn.assassinWeight >= 55 || syn.tycoonWeight >= 55) ? 6500 : 8500;
                if (dProxyHeart >= minProxyDist && cp->cplayer->money >= minProxyGold
                    && tactics->proxyHatcheriesBuilt < 2
                    && !tactics->situation.heartInDanger
                    && (tactics->lastProxyHatcheryTick == 0u || tick < tactics->lastProxyHatcheryTick
                        || (tick - tactics->lastProxyHatcheryTick) >= 1800u)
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
                            if (std::max(std::abs(rx - bestPX), std::abs(ry - bestPY)) <= 14) {
                                nearHatchExists = true;
                                break;
                            }
                        }
                        if (nextR == rTag) break;
                        rTag = nextR;
                    }
                    if (!nearHatchExists) {
                        int hx0 = -1, hy0 = -1;
                        for (int oy = -2; oy <= 1 && hx0 < 0; ++oy) {
                            for (int ox = -2; ox <= 1 && hx0 < 0; ++ox) {
                                bool ok2x2 = true;
                                for (int dy = 0; dy < 2 && ok2x2; ++dy) {
                                    for (int dx = 0; dx < 2; ++dx) {
                                        int tx = bestPX + ox + dx, ty = bestPY + oy + dy;
                                        if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) { ok2x2 = false; break; }
                                        dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                                        if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag
                                            || (me->_roomIdFFF & 0x0FFFu) != 0
                                            || me->sub_454110()) {
                                            ok2x2 = false;
                                            break;
                                        }
                                        dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                                        if (!isTerrainWalkableFloor(td)) { ok2x2 = false; break; }
                                    }
                                }
                                if (ok2x2) { hx0 = bestPX + ox; hy0 = bestPY + oy; }
                            }
                        }
                        if (hx0 >= 0) {
                            int built = 0;
                            for (int dy = 0; dy < 2; ++dy) {
                                for (int dx = 0; dx < 2; ++dx) {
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
                                aiLog("[smart_ai] proxy-hatchery: player=%d tick=%u built forward 2x2 Hatchery (%d/4 slabs) at (%d,%d) distHeart=%d",
                                      (int) myTag, tick, built, hx0, hy0, dProxyHeart);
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
    uint32_t impRaidCd = (syn.siegeWeight >= 55) ? 100u : ((syn.guerillaRaidWeight >= 55) ? 110u : 180u);
    if (tendancySpeedLeft > 0 && enemyCount >= 1 && !tactics->situation.heartInDanger
        && (tactics->lastImpRaidTick == 0u || tick < tactics->lastImpRaidTick
            || (tick - tactics->lastImpRaidTick) >= impRaidCd)) {
        int raidDropX = -1, raidDropY = -1;
        uint8_t raidRoomType = 0;
        int bestRaidScore = INT32_MIN;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            pTag = other->nextIdx;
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
                    if ((ic->stateFlags & 0x00200001u) != 0 || ic->isInBattleFlag != 0) return true;
                    if (!ic->fun_45A6D0(0) || ic->fun_48F350()) return true;
                    if (wasTagOnCooldown(tactics->selfPreserveCooldowns, 32, ic->f0_tagId, tick, 120u)) return true;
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
                // v26.0 Wave 4H-A (#71): Record dropped raid Imp in selfPreserveCooldowns so straggler-self-preserve
                // does not immediately bounce it back as imp-enemy-tile before it claims the enemy room!
                recordTagCooldown(tactics->selfPreserveCooldowns, 32,
                                  tactics->selfPreserveCooldownNext, raidImp->f0_tagId, tick, true);
                invalidateTickCaches(cp);
                aiLog("[smart_ai] imp-room-raid: player=%d tick=%u dropped imp tag=%d(lv%d) -> (%d,%d) to claim enemy roomType=%u",
                      (int) myTag, tick, (int) raidImp->f0_tagId, (int) raidImp->level,
                      raidDropX, raidDropY, (unsigned) raidRoomType);
                return (char) (tendancySpeedLeft - 1);
            }
        }
    }

    return tendancySpeedLeft;
}

// ============================================================================
// v19.5 "Grandmaster Mind": POST-SKIRMISH FRONTLINE IMP CLAIM PUSH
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
    if (tactics->situation.heartInDanger || tactics->lastFightAnchorTick == 0u) return tendancySpeedLeft;
    if (tick < tactics->lastFightAnchorTick || (tick - tactics->lastFightAnchorTick) > 450u) {
        return tendancySpeedLeft;
    }
    uint32_t claimCd = (tactics->synergy.siegeWeight >= 55) ? 150u
                       : ((tactics->synergy.guerillaRaidWeight >= 55 || tactics->synergy.tempoBlitzWeight >= 55) ? 180u : 260u);
    if (tactics->lastFrontlineClaimTick != 0u && tick >= tactics->lastFrontlineClaimTick
        && (tick - tactics->lastFrontlineClaimTick) < claimCd) {
        return tendancySpeedLeft;
    }
    if (hasRealCombatImpl(cp)) return tendancySpeedLeft;

    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    if (visGrid.empty()) return tendancySpeedLeft;

    int anchorX = (int) tactics->lastFightAnchorX;
    int anchorY = (int) tactics->lastFightAnchorY;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    uint16_t myTag = cp->cplayer->f0_tagId;
    if (anchorX < 2 || anchorY < 2 || anchorX >= mapW - 2 || anchorY >= mapH - 2) return tendancySpeedLeft;

    // Verify zero visible hostile combat creatures near the cleared front (R=6)
    if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, anchorX, anchorY, 6) > 0) {
        return tendancySpeedLeft;
    }

    // Find an own walkable border tile near anchor that touches unclaimed/enemy walkable floor!
    int bestX = -1, bestY = -1, bestTileScore = INT32_MIN;
    static const int kDir4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
    for (int dy = -6; dy <= 6; ++dy) {
        for (int dx = -6; dx <= 6; ++dx) {
            int tx = anchorX + dx, ty = anchorY + dy;
            if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) continue;
            dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
            if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag || me->sub_454110()) continue;
            dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
            if (!isTerrainWalkableFloor(td)) continue;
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

    // Skip if one of our Imps is already claiming right there
    int totalImps = 0;
    bool impNear = false;
    dk2::CCreature *bestImp = nullptr;
    int bestImpScore = INT32_MIN;
    forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *ic) -> bool {
        if (!ic || !isWorker(ic) || ic->f3C_health <= 0) return true;
        ++totalImps;
        int ix = (int) (ic->f16_pos.x >> 12), iy = (int) (ic->f16_pos.y >> 12);
        int d = std::max(std::abs(ix - bestX), std::abs(iy - bestY));
        if (d <= 4) { impNear = true; return true; }
        if (cp->cplayer->hasThingInHand(ic->f0_tagId)) return true;
        if ((ic->stateFlags & 0x00200001u) != 0) return true;
        if (creatureHealthPercent(ic) < 75) return true;
        if (wasRecentlyEvacuated(*tactics, ic->f0_tagId, tick)) return true;
        if (d < 8) return true;
        int sc = (ic->level >= 4 ? 260 : 0) + (int) ic->level * 30 + (ic->cstate.sub_478A20() == 5 ? 90 : 0);
        if (sc > bestImpScore) {
            bestImpScore = sc;
            bestImp = ic;
        }
        return true;
    });
    if (impNear || totalImps < 4 || !bestImp) return tendancySpeedLeft;

    if (safeMoveCreatureToTile(cp, bestImp, (uint16_t) bestX, (uint16_t) bestY, "frontline-imp-claim")) {
        tactics->lastFrontlineClaimTick = tick;
        ++tactics->frontlineClaimCount;
        invalidateTickCaches(cp);
        aiLog("[smart_ai] frontline-imp-claim: player=%d tick=%u dropped imp tag=%d(lv%d) -> (%d,%d) near cleared front (%d,%d) total=%d",
              (int) myTag, tick, (int) bestImp->f0_tagId, (int) bestImp->level,
              bestX, bestY, anchorX, anchorY, tactics->frontlineClaimCount);
        return (char) (tendancySpeedLeft - 1);
    }
    return tendancySpeedLeft;
}
