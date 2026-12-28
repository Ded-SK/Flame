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

    int getTortureHealCount(const PlayerTactics &tactics, uint16_t tag, bool isPrison) {
        if (!tag) return 0;
        int count = std::clamp(tactics.tortureHealedCount, 0, 64);
        for (int i = 0; i < count; ++i) {
            if (tactics.tortureHealedTags[i] == tag) {
                uint8_t packed = tactics.tortureHealCounts[i];
                return isPrison ? (int) ((packed >> 4) & 0x0Fu) : (int) (packed & 0x0Fu);
            }
        }
        return 0;
    }

    bool hasTortureHealedTag(const PlayerTactics &tactics, uint16_t tag) {
        return getTortureHealCount(tactics, tag, false) > 0;
    }

    void markTortureHealedTag(PlayerTactics &tactics, uint16_t tag, bool isPrison) {
        if (!tag) return;
        int count = std::clamp(tactics.tortureHealedCount, 0, 64);
        auto bumpPacked = [&](uint8_t &packed) {
            uint8_t lo = (uint8_t) (packed & 0x0Fu);
            uint8_t hi = (uint8_t) ((packed >> 4) & 0x0Fu);
            if (isPrison) { if (hi < 15u) ++hi; }
            else          { if (lo < 15u) ++lo; }
            packed = (uint8_t) ((hi << 4) | lo);
        };
        for (int i = 0; i < count; ++i) {
            if (tactics.tortureHealedTags[i] == tag) {
                bumpPacked(tactics.tortureHealCounts[i]);
                return;
            }
        }
        uint8_t initPacked = isPrison ? 0x10u : 0x01u;
        if (tactics.tortureHealedCount < 64) {
            int idx = tactics.tortureHealedCount++;
            tactics.tortureHealedTags[idx] = tag;
            tactics.tortureHealCounts[idx] = initPacked;
            return;
        }
        for (int i = 1; i < 64; ++i) {
            tactics.tortureHealedTags[i - 1] = tactics.tortureHealedTags[i];
            tactics.tortureHealCounts[i - 1] = tactics.tortureHealCounts[i];
        }
        tactics.tortureHealedTags[63] = tag;
        tactics.tortureHealCounts[63] = initPacked;
    }

    bool findFreeTortureSlab(dk2::CWorld *world, dk2::CRoom *tortureRoom,
                             dk2::Vec3i &outPos, uint8_t &outTileX, uint8_t &outTileY) {
        if (!world || !tortureRoom) return false;
        // v29.0 Stage 1 (#1): Check live capacity first so we never over-drop onto a full TortureRoom!
        if (tortureRoom->totalCapacity > 0 && tortureRoom->usedCreatureCapacity >= tortureRoom->totalCapacity) {
            return false;
        }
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
                    // v26.0 + v29.0 Stage 1 (#1): Walk mixed CThing chain; treat ANY living enemy creature
                    // (including newly dropped prisoners still in 0x4C drop-stun with fun_485210()==0!) as occupying the rack!
                    for (int objSteps = 0; objSteps < 64 && objTag > 0u && objTag < 4096u
                                           && dk2::sceneObjectsPresent[objTag]; ++objSteps) {
                        dk2::CThing *thing = (dk2::CThing *) dk2::sceneObjects[objTag];
                        if (!thing) break;
                        if (thing->fE_type == 0) {
                            dk2::CCreature *creature = (dk2::CCreature *) thing;
                            if (creature->f3C_health > 0
                                && (creature->fun_485210() != 0
                                    || (creature->f26_pPlayer_owner
                                        && creature->f26_pPlayer_owner->f0_tagId != tortureRoom->playerId))) {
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

    uint32_t getRoomCapturedAtTick(uint16_t roomTagId, uint16_t playerTagId) {
        if (!roomTagId || !playerTagId) return 0u;
        for (const RoomOwnerRecord &rec : g_aiState.roomOwners) {
            if (rec.roomTagId == roomTagId && rec.captured
                && rec.lastOwnerId == playerTagId && rec.initialOwnerId != playerTagId) {
                return rec.capturedAtTick;
            }
        }
        return 0u;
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
    int plGuardS1 = 0;
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && possessedIntruderCount < 4 && plGuardS1 < 32; ++plGuardS1) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        uint16_t nextPTag = other->nextIdx;
        if (nextPTag == pTag) break;
        pTag = nextPTag;
        if (other == cp->cplayer || other->status != 0) continue;
        if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
        uint16_t pCreTag = other->creaturePossessed;
        if (pCreTag > 0u && pCreTag < 4096u && dk2::sceneObjectsPresent[pCreTag]) {
            dk2::CCreature *pc = (dk2::CCreature *) dk2::sceneObjects[pCreTag];
            if (pc && pc->f3C_health > 0 && pc->creatureData && !isWorker(pc)
                && pc->turncoatTimer == 0 && pc->chickenTimer == 0
                && pc->beingDragged == 0 && (pc->stateFlags & 0x00200001u) == 0
                && !isEnemyHiddenOrCaptive(pc) && !isCreatureHornedReaper(cp->world, pc)) {
                // v28.0 Phase F8 (#39): Fog-safe proximity gate — ignore enemy Possession deep in fog so
                // human Possession at their own base never forces all AI Keepers to rebuild visGrid every tick!
                int px = (int) (pc->f16_pos.x >> 12);
                int py = (int) (pc->f16_pos.y >> 12);
                bool nearOurVision = isNearOwnTerritory(cp->world, cp->cplayer->f0_tagId, px, py, 6);
                if (!nearOurVision) {
                    for (dk2::CCreature *ac : safeOwnedCreatures(cp->cplayer)) {
                        if (ac && ac->f3C_health > 0 && isNearTile(ac, (uint16_t) px, (uint16_t) py, 6)) {
                            nearOurVision = true;
                            break;
                        }
                    }
                }
                if (nearOurVision) {
                    possessedIntruders[possessedIntruderCount++] = pc;
                }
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
    bool allowFastHealNow = true;
    bool hornyManaBank = isHornyManaBankingActive(cp, tactics, tick);
    if (tactics->spellCastAttempted && cooldown > 0 && tick >= tactics->lastSpellCastTick
        && (int32_t) (tick - tactics->lastSpellCastTick) < cooldown) {
        int32_t sinceSpell = (int32_t) (tick - tactics->lastSpellCastTick);
        int curManaPct = (cp->cplayer->maxMana > 0)
                         ? (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) : 0;
        // v26.0 (#9/#10 + Wave 4H-A #57/#63): Human-tempo Burst-Heal (10t when mana>=20%, 15t when >=10%) &
        // Double-Thunderbolt VIP focus-burst at sinceSpell>=11 (strictly 1t AFTER Burst-Heal!), disabled while
        // Horny Mana-Banking is active, with >=38% mana gate (relaxed to >=25% for Possessed/HeartDanger)!
        // v28.0 Phase F9 (#47): Stop Burst-Heal mana drain below 20% mana (allow 10% ONLY during heartInDanger!)
        int fastHealMinGap = (curManaPct >= 25) ? 10 : 15;
        bool allowFastHeal = smartHealFirstEconomy()
                             && sinceSpell >= fastHealMinGap
                             && (curManaPct >= 20 || (tactics->situation.heartInDanger && curManaPct >= 10))
                             && cp->cplayer->fun_4BAFA0(kSpellHeal) == 3;
        bool allowFastBolt = smartHealFirstEconomy()
                             && !hornyManaBank
                             && sinceSpell >= 11
                             && (curManaPct >= 25 || (tactics->situation.heartInDanger && curManaPct >= 10))
                             && cp->cplayer->fun_4BAFA0(kSpellThunderbolt) == 3;
        if (!allowFastHeal && !allowFastBolt) {
            return tendancySpeedLeft;
        }
        emergencyHealOnly = true;
        fastVipBoltAllowed = allowFastBolt;
        allowFastHealNow = allowFastHeal;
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

    // v30.0 Wave E15-P1-2 (BUG-S4-01): Hoist getFairVisibilityGrid ABOVE anchorCount==0 & validate all
    // siege/respondToAttack/heart anchors via visGrid enemy presence (prevents stale ghost emergencySpellMode!).
    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    uint16_t siegeAnchorsX[8] = {};
    uint16_t siegeAnchorsY[8] = {};
    int siegeAnchorCount = 0;
    if (anchorCount == 0) {
        if (!emergencySpellMode && possessedIntruderCount == 0) return tendancySpeedLeft;
        if (emergencySpellMode) {
            auto pushSiegeAnchor = [&](uint16_t ax, uint16_t ay, int visRad) {
                if ((ax == 0 && ay == 0) || siegeAnchorCount >= 8) return;
                if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, (int) ax, (int) ay, visRad) <= 0) return;
                for (int si = 0; si < siegeAnchorCount; ++si) {
                    if (siegeAnchorsX[si] == ax && siegeAnchorsY[si] == ay) return;
                }
                siegeAnchorsX[siegeAnchorCount] = ax;
                siegeAnchorsY[siegeAnchorCount] = ay;
                ++siegeAnchorCount;
            };
            if (siegeAlarm) {
                pushSiegeAnchor(tactics->siegeAlarmX, tactics->siegeAlarmY, 10);
            }
            for (int ti = 0; ti < 3; ++ti) {
                if (cp->respondToAttack[ti]._threatLevel > 0) {
                    pushSiegeAnchor(cp->respondToAttack[ti].x, cp->respondToAttack[ti].y, 8);
                }
            }
            if (siegeAlarm || tactics->situation.heartInDanger) {
                dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
                if (heart) pushSiegeAnchor(heart->x, heart->y, 10);
            }
            if (siegeAnchorCount == 0 && possessedIntruderCount == 0) return tendancySpeedLeft;

            int plGuardS2 = 0;
            for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardS2 < 32; ++plGuardS2) {
                dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                if (!other) break;
                uint16_t nextPTag = other->nextIdx;
                if (nextPTag == pTag) break;
                pTag = nextPTag;
                if (other == cp->cplayer || other->status != 0) continue;
                if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
                if (enemyPlayerCount < (int) (sizeof(enemyPlayers) / sizeof(enemyPlayers[0]))) {
                    enemyPlayers[enemyPlayerCount++] = other;
                }
            }
        }
    }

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
    auto isVipHealUnit = [](uint8_t tid) -> bool {
        return (tid == CCreature_typeId_BlackKnight || tid == CCreature_typeId_DarkAngel
                || tid == CCreature_typeId_Vampire || (tid >= 34u && tid <= 45u));
    };
    int healManaPctAll = (cp->cplayer->maxMana > 0)
                         ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana), 0, 100)
                         : 100;
    int curImpsHeal = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
    bool manaStarvedImpsHeal = (curImpsHeal < 6 && cp->cplayer->mana < 10000);
    // v29.0 Stage 0 (#20): Populate healCandidates strictly when Heal is researched & castable,
    // using ONE canonical eligibility predicate across collection, fast-heal, and scoring!
    if (healThreshold > 0 && cp->cplayer->fun_4BAFA0(kSpellHeal) == 3) {
        bool thriftyHeal = (!tactics->situation.heartInDanger
                            && (healManaPctAll < 30 || cp->cplayer->mana < 35000 || hornyManaBank
                                || (healManaPctAll < 35 && isMapGoldExhausted(cp, *tactics, tick))));
        for (dk2::CCreature *ally : safeOwnedCreatures(cp->cplayer)) {
            if (ally->f3C_health <= 0 || !ally->creatureData) continue;
            // v29.0 A15-6 (P0 #22): Never waste 5,000 mana healing an unconscious (0xD8/0xD9) or 0% HP dying unit!
            if (isUnconsciousBody(ally)) continue;
            if (isWorker(ally)) continue;  // Strictly never waste Heal mana on Imps
            // v27.0 Wave 0B: Never try to Heal or raise urgent heal alarms for an invulnerable Horned Reaper!
            if (isCreatureHornedReaper(cp->world, ally)) continue;
            if ((ally->stateFlags & 0x200000) != 0) continue;  // matches 0050342B
            // v26.0 (#2): NEVER waste 5,000 mana healing a Turncoated traitor or a helpless Chicken!
            if (ally->turncoatTimer != 0 || ally->chickenTimer != 0) continue;
            // v24.1: NEVER heal our own captured creatures sitting inside an enemy Prison or TortureRoom!
            if (isHeldCaptiveByEnemy(cp->cplayer, ally)) continue;
            if (isCreatureInCombatPit(ally) && !isRealCombatFighter(cp->cplayer, ally)) continue;
            int hp = creatureHealthPercent(ally);
            if (hp < 1 || hp > healThreshold) continue;
            // v30.0 Wave E8-3 (BIN CCreature.cpp:153): 0x4C (76) drop-stun is !isAttackable in DK2 v1.70;
            // never burn 5,000m or steal the 1/tick Heal slot from active frontline fighters unless critical (<=22% & >=60k)!
            if (ally->cstate.currentStateId == 0x4C && !(hp <= 22 && cp->cplayer->mana >= 60000)) {
                if (tactics->lastDropStunHealSkipLogTick == 0u || tick < tactics->lastDropStunHealSkipLogTick
                    || (tick - tactics->lastDropStunHealSkipLogTick) >= 300u) {
                    tactics->lastDropStunHealSkipLogTick = tick;
                    aiLog("[smart_ai] combat-heal: skip-0x4c player=%d tick=%u tag=%d lvl=%d hp=%d%% mana=%d [e8-0x4c-heal-skip]",
                          (int) cp->cplayer->f0_tagId, tick, (int) ally->f0_tagId, (int) ally->level, hp, cp->cplayer->mana);
                }
                continue;
            }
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
            bool inActiveBattle = (ally->isInBattleFlag != 0) || nearFight;
            int allyRaw1v1 = rawPower1v1(ally->typeId, (int) ally->level);
            int allyEffVal = effectiveUnitValue(ally->typeId, (int) ally->level);
            bool isVipHeal = isVipHealUnit(ally->typeId) || allyRaw1v1 >= 3000 || isHeroBossCreature(ally)
                             || ally->typeId == 34u || ally->typeId == 36u;
            // v29.0 A6-11 + A10-4 + A10-12: Cut low-ROI fodder Heal & Double-Heal <= 25t on same target!
            if (cp->cplayer->mana < 90000 && !tactics->situation.heartInDanger && !isVipHeal && allyEffVal < 450) {
                continue;
            }
            if (cp->cplayer->mana < 120000 && !tactics->situation.heartInDanger && !isVipHeal
                && ally->level <= 2 && (hp >= 40 || (allyEffVal < 900 && hp > 35))) {
                continue;
            }
            // v29.0 A12-4: Hard 16t flight-time block (no duplicate cast while CShot Heal is mid-air!) + 26u (<=25t) window!
            if (wasTagOnCooldown(tactics->combatHealCooldowns, 16, ally->f0_tagId, tick, 16u)) {
                continue;
            }
            if (wasTagOnCooldown(tactics->combatHealCooldowns, 16, ally->f0_tagId, tick, 26u)) {
                bool allowDoubleHeal = (hp <= 22)
                                       || (tactics->situation.heartInDanger && hp <= 38)
                                       || (isVipHeal && hp <= 30);
                if (!allowDoubleHeal) continue;
            }
            bool healCtaActive = ((cp->flags & MCPF_CallToArmsInUse) != 0) || tactics->fairCtaActive;
            // v29.0 A16-18: Escape the 0%-4% mana pit in prolonged non-CTA skirmishes!
            // Below 20k mana without Heart danger or active CTA, save Heal strictly for critical saves
            // (VIP <= 32% HP, regular Lv >= 4 <= 25% HP) so mana climbs to CTA / Turncoat / Inferno / Horny!
            if (cp->cplayer->mana < 20000 && !tactics->situation.heartInDanger && !healCtaActive) {
                if (isVipHeal) {
                    if (hp > 32) continue;
                } else {
                    if (hp > 25 || ally->level < 4) continue;
                }
            }
            if (cp->cplayer->mana < 50000 && !hornyManaBank) {
                if (!inActiveBattle) continue;  // Strictly combat-only Heal under 50k mana!
                int midManaFloor = tactics->situation.heartInDanger ? 8000 : 22000;
                int lowManaFloor = tactics->situation.heartInDanger ? 14000 : 35000;
                if (isVipHeal || allyRaw1v1 >= 3000) {
                    if (hp > (tactics->situation.heartInDanger ? 55 : 48)) continue;
                } else if (allyEffVal >= 900) {
                    if (hp > (tactics->situation.heartInDanger ? 44 : 38) || cp->cplayer->mana < midManaFloor) continue;
                } else {
                    bool usefulCaster = (rangedThreatValue(ally->typeId, (int) ally->level) >= 700);
                    if (!usefulCaster || hp > 38 || cp->cplayer->mana < lowManaFloor) continue;
                }
            }
            if (!tactics->situation.heartInDanger && !isVipHeal) {
                if ((healManaPctAll < 15 || manaStarvedImpsHeal)) {
                    if (allyEffVal < 900 && hp > 20) continue;
                    if (allyEffVal < 1500 && hp > 30) continue;
                }
                if (healManaPctAll < 35 && ally->level <= 1 && allyEffVal < 600) continue;
            }
            if (thriftyHeal) {
                if (hornyManaBank) {
                    if ((!isVipHeal && allyEffVal < 1500) || hp > 30) continue;
                } else if (isVipHeal) {
                    if (ally->level <= 2 && allyRaw1v1 < 1500 && hp > 35) continue;
                } else {
                    if (allyEffVal < 600) continue;
                    if (allyEffVal < 1100 && hp > 28) continue;
                }
            } else if (tactics->situation.heartInDanger && cp->cplayer->mana < 15000
                       && !isVipHeal && allyEffVal < 600) {
                continue;
            }
            if (!nearFight) continue;

            SpellCandidate cand;
            cand.creature = ally;
            cand.hpPercent = hp;
            cand.level = (int) ally->level;
            cand.combatScore = creatureCombatScore(ally);
            cand.role = creatureDropRole(ally);
            cand.priority = (100 - hp) * 10 + cand.combatScore;
            // v29.0 A15-17 + v30.0 Wave E18-5: Populate wall-aware nearbyEnemies & allyCluster for Heal telemetry
            // using O(1) fightWalkField + O(4) straight-line wall check (0 per-pair BFS overhead in 4P!).
            {
                int axH = (int) (ally->f16_pos.x >> 12);
                int ayH = (int) (ally->f16_pos.y >> 12);
                const PlayerTactics::CachedWalkField *healWf =
                    (tactics->fightWalkField.valid && tactics->fightWalkField.sample(axH, ayH) < PlayerTactics::CachedWalkField::kInf)
                    ? &tactics->fightWalkField : nullptr;
                int nearEnH = 0, nearAlH = 0;
                for (int pe = 0; pe < enemyPlayerCount; ++pe) {
                    if (!enemyPlayers[pe]) continue;
                    for (dk2::CCreature *ec : safeOwnedCreatures(enemyPlayers[pe])) {
                        if (!isLivingCombatCreature(ec) || isUnconsciousBody(ec) || isEnemyHiddenOrCaptive(ec)) continue;
                        int exH = (int) (ec->f16_pos.x >> 12), eyH = (int) (ec->f16_pos.y >> 12);
                        if (std::max(std::abs(exH - axH), std::abs(eyH - ayH)) <= 4
                            && isGridCellVisible(visGrid, visW, visH, exH, eyH)) {
                            bool sameSide = healWf ? (healWf->sample(exH, eyH) < PlayerTactics::CachedWalkField::kInf)
                                                   : (!isSolidOrBlockedTile(cp->world, (axH + exH) / 2, (ayH + eyH) / 2));
                            if (sameSide) ++nearEnH;
                        }
                    }
                }
                for (dk2::CCreature *ac : safeOwnedCreatures(cp->cplayer)) {
                    if (ac == ally || !isLivingCombatCreature(ac) || ac->f3C_health <= 0) continue;
                    int ocx = (int) (ac->f16_pos.x >> 12), ocy = (int) (ac->f16_pos.y >> 12);
                    if (std::max(std::abs(ocx - axH), std::abs(ocy - ayH)) <= 4) {
                        if (!healWf || healWf->sample(ocx, ocy) < PlayerTactics::CachedWalkField::kInf) ++nearAlH;
                    }
                }
                cand.nearbyEnemies = nearEnH;
                cand.allyCluster = nearAlH;
            }
            // v30.0 Wave E6-1 + E15-P1-2 (BUG-S4-01): Never burn 5,000 mana healing a creature already safely
            // regenerating in own Lair/Hatchery OR freshly dropped (<45t stale isInBattleFlag!) under woundedRecovery
            // with 0 visible enemies in r<=4; exempt Skeletons and overcap dump (>=90%).
            int healManaPct = (cp->cplayer->maxMana > 0)
                              ? (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) : 100;
            bool safeAtHomeFromBattle = (ally->isInBattleFlag == 0 || ally->lastDroppedCounter < 45u);
            if (cand.nearbyEnemies == 0 && safeAtHomeFromBattle && healManaPct < 90
                && (isCreatureInOwnHealingRoom(cp->world, cp->cplayer->f0_tagId, ally)
                    || (!isSkeletonCreature(ally) && isWoundedRecoveryActive(cp, ally)))) {
                continue;
            }
            // v29.0 A16-30 + v30.0 Wave E15-P2-5 (BUG-S4-02): Hoist E12-5 low-mana non-VIP Heal filter into
            // healCandidates collection BEFORE emergencyHealOnly so non-VIP >35%/40% units never block offensive spells!
            if (!tactics->situation.heartInDanger) {
                if (healManaPct < 50 && !isVipHeal && hp > (((int) ally->level <= 2) ? 35 : 40)) {
                    continue;
                }
                if (cand.nearbyEnemies == 0 && ally->isInBattleFlag == 0
                    && hp > 35 && cp->cplayer->mana < 130000) {
                    continue;
                }
                if (cand.nearbyEnemies == 0 && ally->isInBattleFlag != 0
                    && hp > 45 && !isVipHeal && cp->cplayer->mana < 90000) {
                    continue;
                }
                if (cp->cplayer->mana < 100000 && hp > (isVipHeal ? 55 : 48)) {
                    continue;
                }
                if (cp->cplayer->mana < 35000 && !healCtaActive && hp > (isVipHeal ? 45 : 38)) {
                    continue;
                }
            }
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
    int turncoatX[4] = {}, turncoatY[4] = {};
    // v27.0 Dual-Brain Blackboard O(1) fast-path: skip full enemy player/creature walks when visGrid sees 0 enemies!
    const PlayerTactics::BeliefBlackboard &bbSp = refreshBeliefBlackboard(cp, *tactics);
    if (bbSp.visibleEnemySnapCount > 0) {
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
                || isEnemyHiddenOrCaptive(enemy)
                || enemyPlayer->hasThingInHand(enemy->f0_tagId)
                || isUnconsciousBody(enemy)
                || enemy->cstate.currentStateId == 193) {
                continue;
            }
            // v27.0 Wave 0B: Unified invulnerable Horned Reaper filter — protects all 5 offensive spells
            // (including vip-double-bolt!) and prevents Horny from inflating nearbyEnemies for Inferno/Tremor!
            if (isCreatureHornedReaper(cp->world, enemy)) continue;
            // v15.5 + v29.0 A6-11: Track live turncoated creatures so Inferno NEVER friendly-fires our Turncoat titan!
            if (enemy->turncoatTimer != 0) {
                if (activeTurncoats < 4) {
                    turncoatX[activeTurncoats] = (int) (enemy->f16_pos.x >> 12);
                    turncoatY[activeTurncoats] = (int) (enemy->f16_pos.y >> 12);
                }
                ++activeTurncoats;
                continue;
            }
            if (enemy->chickenTimer != 0) continue;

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
            cand.role = creatureDropRole(enemy);
            cand.isWorkerUnit = isWorker(enemy);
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
        int combatCluster = enemyCandidates[i].isWorkerUnit ? 0 : 1;
        for (size_t j = 0; j < enemyCandidates.size(); ++j) {
            if (i == j) continue;
            if (combatDistSqQ12(enemyCandidates[i].creature, enemyCandidates[j].creature) < kClusterRadiusSqQ12) {
                ++cluster;
                if (!enemyCandidates[j].isWorkerUnit) ++combatCluster;
            }
        }
        enemyCandidates[i].nearbyEnemies = cluster;
        enemyCandidates[i].nearbyCombatEnemies = combatCluster;
        if (valueMode) {
            int allyClust = 0;
            int exC = (int) (enemyCandidates[i].creature->f16_pos.x >> 12);
            int eyC = (int) (enemyCandidates[i].creature->f16_pos.y >> 12);
            const PlayerTactics::CachedWalkField *enWf =
                (tactics->fightWalkField.valid && tactics->fightWalkField.sample(exC, eyC) < PlayerTactics::CachedWalkField::kInf)
                ? &tactics->fightWalkField : nullptr;
            if (anchorCount > 0) {
                for (int a = 0; a < anchorCount; ++a) {
                    if (combatDistSqQ12(enemyCandidates[i].creature, anchors[a]) < kClusterRadiusSqQ12) {
                        int axA = (int) (anchors[a]->f16_pos.x >> 12);
                        int ayA = (int) (anchors[a]->f16_pos.y >> 12);
                        bool sameSide = enWf ? (enWf->sample(axA, ayA) < PlayerTactics::CachedWalkField::kInf)
                                             : (!isSolidOrBlockedTile(cp->world, (exC + axA) / 2, (eyC + ayA) / 2));
                        if (sameSide) {
                            ++allyClust;
                        }
                    }
                    if (anchors[a]->fight.attacking == enemyCandidates[i].creature->f0_tagId) {
                        ++enemyCandidates[i].attackersOnTarget;
                    }
                }
            } else {
                allyClust = countOwnCombatNearTile(cp, exC, eyC, 5, enWf);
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
    // v29.0 A6-11 + A16-29/30/31: Unified integer ECS/1k-Mana ROI Engine for Heal (5k) vs Thunderbolt (6k)!
    constexpr int kBoltDmgEst = 550;  // Empirically verified DK2 v1.70 Thunderbolt net HP drop (~500 Lv1 / ~650 Lv2)
    auto computeHealEcs1k = [&](const SpellCandidate &hc) -> int {
        if (!hc.creature) return 0;
        int effVal = effectiveUnitValue(hc.creature->typeId, hc.level);
        int maxHp = std::max(1, maxHealthFor(hc.creature));
        int missingHp = std::max(0, maxHp - hc.creature->f3C_health);
        bool inBat = (hc.creature->isInBattleFlag != 0);
        int danger100 = 80;
        if (hc.hpPercent <= 22 && (hc.nearbyEnemies >= 1 || inBat)) danger100 = 240;
        else if (hc.hpPercent <= 35 && (hc.nearbyEnemies >= 1 || inBat)) danger100 = 170;
        else if (hc.hpPercent <= 50 && hc.nearbyEnemies >= 1) danger100 = 110;
        else if (hc.nearbyEnemies == 0 && hc.hpPercent > 35) danger100 = 35;
        int tank100 = std::clamp((int) ((int64_t) missingHp * 100 / 2000), 60, 180);
        int64_t rawEcs = (int64_t) effVal * (100 - hc.hpPercent) * danger100 * tank100 / 5000000LL;
        return (int) std::min<int64_t>(2600, rawEcs);
    };
    auto computeBoltEcs1k = [&](const SpellCandidate &ec, bool lavaKill, bool possIntruder, bool capBonus) -> int {
        if (!ec.creature) return 0;
        int effVal = effectiveUnitValue(ec.creature->typeId, ec.level);
        int bRaw = rawPower1v1(ec.creature->typeId, ec.level);
        int bRng = rangedThreatValue(ec.creature->typeId, ec.level);
        bool glassC = (bRng >= 600 && bRaw < 2000 && !isWorker(ec.creature));
        int curHp = ec.creature->f3C_health;
        // Effective kill window = direct Thunderbolt damage (~550) + free ally burst during ~1.8s stun!
        int effBurst = kBoltDmgEst + std::min(ec.allyCluster, 4) * 450;
        int killProb100 = 25;
        if (curHp <= 750 || ec.hpPercent <= 25) killProb100 = 160;
        else if (curHp <= effBurst || (ec.hpPercent <= 45 && ec.allyCluster >= 2)) killProb100 = 105;
        else if (glassC && ec.allyCluster >= 2 && ec.hpPercent <= 70) killProb100 = 65;
        int64_t num = (int64_t) effVal * killProb100 / 100;
        if (lavaKill) num += (int64_t) effVal * 180 / 100;
        if (possIntruder) num += 2500;
        if (capBonus && (curHp <= effBurst || ec.hpPercent <= 45)) num += (int64_t) effVal * 45 / 100;
        return (int) std::min<int64_t>(3000, num / 6);
    };

    int bestHealEcsPre = 0;
    for (const SpellCandidate &hc : healCandidates) {
        bestHealEcsPre = std::max(bestHealEcsPre, computeHealEcs1k(hc));
    }
    RoomInventory spPrisInvPre;
    collectRoomInventory(cp, spPrisInvPre);
    bool spareHeroModePre = (tactics->synergy.captureModeActive && !tactics->situation.heartInDanger
                             && spPrisInvPre.prison.rooms > 0 && spPrisInvPre.prison.used < spPrisInvPre.prison.capacity);
    int bestBoltEcsPre = 0;
    bool hasKeyExecuteTarget = false;
    if (!enemyCandidates.empty() && cp->cplayer->fun_4BAFA0(kSpellThunderbolt) == 3
        && cp->cplayer->sub_4BE390(kSpellThunderbolt) == 0 && cp->cplayer->mana >= 12000) {
        for (const SpellCandidate &ec : enemyCandidates) {
            if (!ec.creature || isWorker(ec.creature) || ec.hpPercent <= 3) continue;
            if (spareHeroModePre && ec.creature->f24_playerId == dk2::g_goodPlayerId && ec.hpPercent < 25) continue;
            bool isPossPre = (ec.isPossessed && !isWorker(ec.creature));
            int curHpPre = ec.creature->f3C_health;
            int effBurstPre = kBoltDmgEst + std::min(ec.allyCluster, 4) * 450;
            bool isOneShotPre = (curHpPre <= 750 || ec.hpPercent <= 25);
            bool isFocusKillPre = (curHpPre <= effBurstPre || (ec.hpPercent <= 40 && ec.allyCluster >= 2));
            if (!isPossPre && !isOneShotPre && !isFocusKillPre) continue;
            if (!isPossPre && effectiveUnitValue(ec.creature->typeId, ec.level) < 1200) continue;
            dk2::Vec3i epos = ec.creature->f16_pos;
            if (cp->cplayer->sub_4BBA40(kSpellThunderbolt, ec.creature->f0_tagId, 0)
                || cp->cplayer->sub_4BB8A0(kSpellThunderbolt, (int) (uintptr_t) &epos, 0)) {
                int bEcs = computeBoltEcs1k(ec, false, isPossPre, false);
                if (bEcs > bestBoltEcsPre) bestBoltEcsPre = bEcs;
                hasKeyExecuteTarget = true;
            }
        }
    }
    bool killBeatsWeakHeal = (hasKeyExecuteTarget && bestBoltEcsPre > bestHealEcsPre && !tactics->situation.heartInDanger);

    if (emergencyHealOnly) {
        // v29.0 Stage 0 (#20) + A5-4 (#4) + A6-11: Use ManaConsumer::EmergencyHeal AND never discard
        // enemyCandidates when killBeatsWeakHeal wants to snipe a key enemy <=30% HP!
        int fastHealResv = smartManaArbitrage()
                           ? computeArbitratedManaReserve(cp, tactics, ManaConsumer::EmergencyHeal, nullptr)
                           : 0;
        if (tactics->situation.heartInDanger) fastHealResv = std::min(fastHealResv, 2000);
        int tmpFastCost = 0;
        const char *tmpFastReason = nullptr;
        bool healCastableNow = allowFastHealNow
                               && canPlayerCastSpellNow(cp, kSpellHeal, fastHealResv, tmpFastCost, tmpFastReason);
        bool hasCriticalFastHeal = false;
        if (healCastableNow) {
            for (const SpellCandidate &hc : healCandidates) {
                if (hornyManaBank) {
                    if (hc.hpPercent <= 35) { hasCriticalFastHeal = true; break; }
                } else if (hc.hpPercent <= 45 || (hc.level >= 4 && hc.hpPercent <= 55)) {
                    hasCriticalFastHeal = true;
                    break;
                }
            }
        }
        if (!hasCriticalFastHeal && !fastVipBoltAllowed) {
            return tendancySpeedLeft;
        }
        if (hasCriticalFastHeal && !(killBeatsWeakHeal && fastVipBoltAllowed)) {
            enemyCandidates.clear();
        } else if (!hasCriticalFastHeal) {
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
                } else if (availReason && strcmp(availReason, "insufficient-mana") == 0 && !hadReserveBlock) {
                    lastSkipReason = "insufficient-mana";
                    lastSkipSpellId = spellId;
                } else if (availReason && !hadReserveBlock && lastSkipSpellId == 0) {
                    lastSkipReason = availReason;
                    lastSkipSpellId = spellId;
                }
                return;
            }
            hadReadySpell = true;
            int manaPen = calcManaPenalty(spellId, cost);
            struct PairItem {
                SpellCandidate c;
                int s = 0;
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
            if (scored.empty()) {
                // v29.0 A15-18 + v30.0 Wave E5-8 (BUG-S4-05): Record real no-valid-target when a ready spell
                // had 0 valid targets, overriding stale not-researched/engine-recharge from earlier spells!
                if (!hadReserveBlock
                    && (std::strcmp(lastSkipReason, "no-ready-spell") == 0
                        || std::strcmp(lastSkipReason, "not-researched") == 0
                        || std::strcmp(lastSkipReason, "engine-recharge") == 0)) {
                    lastSkipReason = "no-valid-target";
                    lastSkipSpellId = spellId;
                }
                return;
            }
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
        // v26.0 Wave 4C (#25) + v27.0 Starving-Mana Heal Brake:
        // 1) At <35% mana: skip Lv1 non-elite Heal (saves 26%-34% wasted combat mana).
        // 2) At <15% mana (OR imps < 6 with mana < 10,000): NEVER burn the last 5k mana trickle healing
        //    Lv1-3 non-critical units (>30% HP) — let mana recover for Create Imp (>=6 imps) & Inferno/Bolt!
        int curImpsSpells = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
        bool manaStarvedForImps = (curImpsSpells < 6 && cp->cplayer->mana < 10000);
        auto isSkipLowManaLv1Heal = [&](const SpellCandidate &sc) -> bool {
            if (tactics->situation.heartInDanger) return false;
            uint8_t tid = sc.creature ? sc.creature->typeId : 0u;
            int effV = sc.creature ? effectiveUnitValue(tid, sc.level) : 0;
            bool isVipUnit = isVipHealUnit(tid) || effV >= 2500 || (sc.creature && isHeroBossCreature(sc.creature));
            // v31.0 Wave E12-5: Below 50% mana outside Heart crisis, cap non-VIP Heal at <= 40% HP (Lv1-2 <= 35%)!
            if (combatManaPct < 50 && !isVipUnit) {
                int nonVipMaxHp = (sc.level <= 2) ? 35 : 40;
                if (sc.hpPercent > nonVipMaxHp) return true;
            }
            if ((combatManaPct < 15 || manaStarvedForImps) && !isVipUnit) {
                if (effV < 900 && sc.hpPercent > 20) return true;
                if (effV < 1500 && sc.hpPercent > 30) return true;
            }
            if (combatManaPct >= 35 || sc.level > 1 || effV >= 600) return false;
            if (isVipUnit) return false;
            return true;
        };
        int healSpellCostChk = 0;
        const char *healSpellReasonChk = nullptr;
        bool healCastableUrgent = !healCandidates.empty()
                                  && canPlayerCastSpellNow(cp, kSpellHeal, healReserve, healSpellCostChk, healSpellReasonChk);
        bool hasUrgentAllyHeal = false;
        bool hasSub40AllyHeal = false;
        bool hasCriticalAllyHeal = false;
        if (healFirstEco && healCastableUrgent) {
            for (const SpellCandidate &hc : healCandidates) {
                if (isSkipLowManaLv1Heal(hc)) continue;
                if (hornyManaBank && hc.hpPercent > 45) continue;
                if ((hc.level >= 3 && hc.hpPercent <= 72) || hc.hpPercent <= 55) {
                    hasUrgentAllyHeal = true;
                }
                if (hc.hpPercent <= 40) {
                    hasSub40AllyHeal = true;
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
                    // v29.0 A16-30/31: Unified ECS/1k-Mana Heal scorer (scaled *75/100 into 250..1900 to harmonize
                    // cleanly with Thunderbolt, Chicken, Turncoat & Inferno without drowning out AOE/Turncoat!).
                    int healEcs = computeHealEcs1k(c);
                    // v31.0 Wave E11-3: JuggernautTide frontline tank Heal priority (+20 on Black Knight / Bile Demon).
                    int juggTankBonus = 0;
                    if (tactics->synergy.juggernautWeight >= 55 && c.creature
                        && (c.creature->typeId == CCreature_typeId_BlackKnight
                            || isBileDemonCreature(c.creature))) {
                        juggTankBonus = 20;
                        if (tactics->lastE11ArchTuneLogTick == 0u || tick < tactics->lastE11ArchTuneLogTick
                            || (tick - tactics->lastE11ArchTuneLogTick) >= 360u) {
                            tactics->lastE11ArchTuneLogTick = tick;
                            aiLog("[smart_ai] [e11-arch-tune] player=%d tick=%u tag=jugg-heal-prio unit=%d(lv%d,hp%d%%) bonus=+%d",
                                  (int) cp->cplayer->f0_tagId, tick, (int) c.creature->typeId,
                                  c.level, c.hpPercent, juggTankBonus);
                        }
                    }
                    int val = std::min(1900, (healEcs * 75) / 100)
                              + (c.hpPercent <= 22 ? 220 : (c.hpPercent <= 35 ? 120 : 0))
                              + (tactics->situation.heartInDanger ? 140 : 0)
                              + (regroupBonus ? 30 : 0) + juggTankBonus - manaPen / 2;
                    if (c.hpPercent <= 35 && (c.nearbyEnemies >= 1 || (c.creature && c.creature->isInBattleFlag != 0))) {
                        val = std::max(val, healLightSyn ? 320 : 220);
                    }
                    return val;
                },
                "save-ally");
        }

        // v28.0 Phase F2 (#17): In SmartHeroFarming CaptureMode (ownHealthy && !heartInDanger && Prison has space),
        // hold lethal spell finishers (<20% HP) on valuable Good Heroes so Imprison knocks them into 0xD8 for Prison!
        RoomInventory spPrisInv;
        collectRoomInventory(cp, spPrisInv);
        bool wantHeroPrisonCapture = (!tactics->situation.heartInDanger
                                      && tactics->situation.avgHpPct >= 60
                                      && spPrisInv.prison.rooms > 0
                                      && spPrisInv.prison.used < spPrisInv.prison.capacity
                                      && evaluateHeroFarmState(cp, *tactics).captureMode);
        // v28.0 Phase F2 (#17) + v29.0 A6-6: Unified <25% HP spare threshold for valuable Good Heroes in CaptureMode!
        auto shouldSpareHeroForPrison = [&](const SpellCandidate &c) -> bool {
            if (!wantHeroPrisonCapture || c.isPossessed || !c.creature) return false;
            if (c.creature->f24_playerId != (int16_t) dk2::g_goodPlayerId) return false;
            if (c.hpPercent >= 25) return false;
            uint8_t tid = c.creature->typeId;
            return (tid == 19u || tid == 16u || tid == 13u || tid == 15u || tid == 20u
                    || tid == 28u || tid == 30u || isHeroBossCreature(c.creature)
                    || ((tid == 17u || tid == 25u) && c.level >= 3));
        };

        int hornyWarchestFloor = 105000;
        bool holdHornyWarchest = isHornyWarchestHeld(cp, tactics, tick, &hornyWarchestFloor);
        if (emergencyHealOnly && fastVipBoltAllowed && !hornyManaBank
            && (!hasCriticalAllyHeal || killBeatsWeakHeal) && !enemyCandidates.empty()) {
            // v26.0 + v29.0 A6-11 + A11-21: Double-Bolt sniper on glass cannons & key executes (respecting hornyWarchestFloor!)
            addSpellOption(
                kSpellThunderbolt, minReserve, enemyCandidates,
                [&](const SpellCandidate &c, int manaPen) -> int {
                    bool possessedIntruder = (c.isPossessed && !isWorker(c.creature));
                    if (holdHornyWarchest && !possessedIntruder && !tactics->situation.heartInDanger
                        && (cp->cplayer->mana - 6000) < hornyWarchestFloor) {
                        return INT32_MIN;
                    }
                    int ecRaw = c.creature ? rawPower1v1(c.creature->typeId, c.level) : 0;
                    int ecRng = c.creature ? rangedThreatValue(c.creature->typeId, c.level) : 0;
                    int curHpVip = c.creature ? c.creature->f3C_health : 99999;
                    int effBurstVip = kBoltDmgEst + std::min(c.allyCluster, 4) * 450;
                    bool isOneShotVip = ((curHpVip <= 750 || c.hpPercent <= 25) && !isWorker(c.creature));
                    bool isFocusKillVip = ((curHpVip <= effBurstVip || (c.hpPercent <= 45 && c.allyCluster >= 2)) && !isWorker(c.creature));
                    bool glassCannonSnipe = (ecRng >= 600 && ecRaw < 2000 && !isWorker(c.creature)
                                             && (isOneShotVip || (c.allyCluster >= 2 && c.hpPercent <= 70)));
                    bool keyExec = ((isOneShotVip || isFocusKillVip) && std::max(ecRaw, ecRng) >= 1200);
                    if (!possessedIntruder && !tactics->situation.heartInDanger && !keyExec && combatManaPct < 30) {
                        return INT32_MIN;
                    }
                    if (!possessedIntruder && !glassCannonSnipe && !keyExec) {
                        return INT32_MIN;
                    }
                    if (!possessedIntruder && cp->cplayer->mana < 20000 && c.hpPercent > 55) {
                        return INT32_MIN;
                    }
                    if (!possessedIntruder && ecRaw > 2500 && c.hpPercent > 48) return INT32_MIN;
                    if (shouldSpareHeroForPrison(c)) return INT32_MIN;
                    int boltEcsVip = computeBoltEcs1k(c, false, possessedIntruder, false);
                    return std::min(2200, (boltEcsVip * 90) / 100) + (isOneShotVip ? 240 : (isFocusKillVip ? 120 : 0))
                           + (possessedIntruder ? 280 : 0) - manaPen;
                },
                "vip-double-bolt");
        }
        bool hasPossessedCandidate = false;
        for (const SpellCandidate &ec : enemyCandidates) {
            if (ec.isPossessed) { hasPossessedCandidate = true; break; }
        }
        // v29.0 A6-13: Last-Stand Mana Dump — NEVER die with 60k..200k mana unspent!
        bool lastStandDump = ((tactics->situation.heartInDanger
                               || (tactics->posture == PlayerTactics::StrategicPosture::SurvivalFortress
                                   && (int) enemyCandidates.size() >= 3))
                              && cp->cplayer->mana >= 60000);
        // v29.0 A6-11: Allow PyroDespot & ArcaneOverlord Inferno override against dense deathballs even during early hornyBank (<85k)!
        bool isPyroOrArcane = (tactics->synergy.pyroWeight >= 55
                               || tactics->archetype == PlayerTactics::KeeperArchetype::PyroDespot
                               || tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord);
        bool pyroOrArcaneInfernoOverride = (isPyroOrArcane && cp->cplayer->fun_4BAFA0(kSpellInferno) == 3
                                            && cp->cplayer->mana >= 55000 && cp->cplayer->mana < 85000
                                            && (int) enemyCandidates.size() >= 3);
        bool minorSkirmishManaSave = (!tactics->situation.heartInDanger && !lastStandDump
                                      && (cp->flags & MCPF_CallToArmsInUse) == 0
                                      && tactics->situation.fightingCount <= 3
                                      && !hasPossessedCandidate);
        int offMinReserve = minReserve;
        if (minorSkirmishManaSave && cp->cplayer->maxMana > 0) {
            offMinReserve = std::max(offMinReserve, (int) ((int64_t) cp->cplayer->maxMana * 45 / 100));
        }
        if (!enemyCandidates.empty() && !emergencyHealOnly
            && (!hornyManaBank || hasPossessedCandidate || pyroOrArcaneInfernoOverride || lastStandDump)) {
            bool infernoUnlocked = (cp->cplayer->fun_4BAFA0(kSpellInferno) == 3);
            int enemyCtaX[4] = {}, enemyCtaY[4] = {};
            int enemyCtaCount = 0;
            if (infernoUnlocked) {
                int plGuardS3 = 0;
                for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && enemyCtaCount < 4 && plGuardS3 < 32; ++plGuardS3) {
                    dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                    if (!other) break;
                    uint16_t nextPTag = other->nextIdx;
                    if (nextPTag == pTag) break;
                    pTag = nextPTag;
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
            uint32_t infCd = lastStandDump ? 45u : (isPyroOrArcane ? 120u : 150u);
            bool infernoSpamBlocked = (!tactics->situation.heartInDanger
                                       && tactics->lastInfernoCastTick != 0u
                                       && tick >= tactics->lastInfernoCastTick
                                       && (tick - tactics->lastInfernoCastTick) < infCd);
            // v29.0 A6-11: Use unified isHornyWarchestHeld + true POST-CAST reserves (15k normal, 5k Pyro/Arcane
            // = 65k / 55k pre-cast; Horny bypass when mana >= hornyWarchestFloor + 50k or lastStandDump/heartInDanger!).
            bool infernoManaAboveHorny = (cp->cplayer->mana >= hornyWarchestFloor + 50000);
            int effInfernoReserve = lastStandDump
                                    ? 2000
                                    : (isPyroOrArcane ? 5000 : ((enemyCtaCount > 0) ? 6000 : 15000));
            if (minorSkirmishManaSave && enemyCtaCount == 0 && !pyroOrArcaneInfernoOverride && cp->cplayer->maxMana > 0) {
                int maxInfCluster = 0;
                for (const SpellCandidate &ec : enemyCandidates) {
                    if (ec.nearbyEnemies > maxInfCluster) maxInfCluster = ec.nearbyEnemies;
                }
                int infPctFloor = (maxInfCluster >= 4) ? 12 : 18;
                int infFloor = (int) ((int64_t) cp->cplayer->maxMana * infPctFloor / 100);
                effInfernoReserve = std::max(effInfernoReserve, infFloor);
            }
            if (holdHornyWarchest && !tactics->situation.heartInDanger && !lastStandDump && !infernoManaAboveHorny) {
                effInfernoReserve = std::max(effInfernoReserve, hornyWarchestFloor);
            }
            bool allowInfernoBank = (!hornyManaBank || lastStandDump || infernoManaAboveHorny || pyroOrArcaneInfernoOverride);
            if (!infernoSpamBlocked && allowInfernoBank) {
                addSpellOption(
                    kSpellInferno, effInfernoReserve, enemyCandidates,
                    [&](const SpellCandidate &c, int manaPen) -> int {
                        // v29.0 A16-60/61: NEVER center Inferno on a worker (Imp/Dwarf — caused 29% Lv1 casts!)
                        // and respect critical Heal reserve (10k post-cast unless lastStandDump)!
                        if (c.isWorkerUnit) return INT32_MIN;
                        if (hasCriticalAllyHeal && !lastStandDump && (cp->cplayer->mana - 50000) < 10000) {
                            return INT32_MIN;
                        }
                        int cx = (int) (c.creature->f16_pos.x >> 12);
                        int cy = (int) (c.creature->f16_pos.y >> 12);
                        // v29.0 A6-11: NEVER Inferno near a live turncoated titan (or 15t projectile flight)!
                        for (int ti = 0; ti < activeTurncoats && ti < 4; ++ti) {
                            if (std::max(std::abs(cx - turncoatX[ti]), std::abs(cy - turncoatY[ti])) <= 4) {
                                return INT32_MIN;
                            }
                        }
                        if (tactics->lastTurncoatTargetTag != 0u && tick >= tactics->lastTurncoatTick
                            && (tick - tactics->lastTurncoatTick) <= 15u
                            && c.creature->f0_tagId == tactics->lastTurncoatTargetTag) {
                            return INT32_MIN;
                        }
                        // v29.0 A16-61: Exact binary-verified DKII.EXE CShot::sub_4AF660 (0x004AF7AB) physics:
                        // Circular R = 4.0 tiles (dx^2+dy^2 <= 16), 100% FULL FRIENDLY FIRE to ALL non-fire-immune
                        // creatures (Salamanders & Furnace are immune -> 0 friendly-fire penalty = Salamander anvil!).
                        constexpr int kInfernoDmgEst = 1250;
                        int enemyFireSwing = 0;
                        int fireEnemyCount = 0;
                        int expectedFireKills = 0;
                        int rangedInBlast = 0;
                        int stunnedDroppedInBlast = 0;
                        for (const SpellCandidate &ec : enemyCandidates) {
                            if (!ec.creature || ec.isWorkerUnit || isCreatureImmuneToInferno(ec.creature)) continue;
                            int dxE = (int) (ec.creature->f16_pos.x >> 12) - cx;
                            int dyE = (int) (ec.creature->f16_pos.y >> 12) - cy;
                            if (dxE * dxE + dyE * dyE <= 16) {
                                ++fireEnemyCount;
                                int eHp = std::max(1, ec.creature->f3C_health);
                                int dmgPct = std::min(100, kInfernoDmgEst * 100 / eHp);
                                enemyFireSwing += effectiveUnitValue(ec.creature->typeId, ec.level) * dmgPct / 100;
                                if (eHp <= kInfernoDmgEst) ++expectedFireKills;
                                if (rangedThreatValue(ec.creature->typeId, ec.level) >= 600) ++rangedInBlast;
                                if (ec.creature->lastDroppedCounter < 35u) ++stunnedDroppedInBlast;
                            }
                        }
                        // v29.0 A16-78 (Drop-Stun Punish Window): Enemy hand-dropped stack (>=3 units immobile in 40t drop-stun!)
                        // cannot dodge Inferno -> +35% effective fire swing & bypass allyCluster==0 anti-Heal hold!
                        bool dropStunPunishInf = (stunnedDroppedInBlast >= 3);
                        if (dropStunPunishInf) {
                            enemyFireSwing = (enemyFireSwing * 135) / 100;
                        }
                        int allyFireLoss = 0;
                        int allyNonFireCnt = 0;
                        for (dk2::CCreature *ac : safeOwnedCreatures(cp->cplayer)) {
                            if (!isLivingCombatCreature(ac) || ac->f3C_health <= 0) continue;
                            if (isCreatureImmuneToInferno(ac)) continue;  // Salamanders tank Inferno for FREE!
                            int dxA = (int) (ac->f16_pos.x >> 12) - cx;
                            int dyA = (int) (ac->f16_pos.y >> 12) - cy;
                            if (dxA * dxA + dyA * dyA <= 16) {
                                ++allyNonFireCnt;
                                int aHp = std::max(1, ac->f3C_health);
                                int aDmgPct = std::min(100, kInfernoDmgEst * 100 / aHp);
                                allyFireLoss += effectiveUnitValue(ac->typeId, (int) ac->level) * aDmgPct / 100;
                            }
                        }
                        // v29.0 A16-61b (Calibrated ECS/1k Inferno): 50k AOE across exact circular R=4.0 with 100% FF.
                        // Realistic breakeven for 4-6 Lv4-6 fighters: netFireSwing >= 3500 (2500 lastStand/CTA),
                        // enemyFireSwing >= 2x allyFireLoss & <= 2 non-fire-immune allies (Salamanders = 0 loss!).
                        int netFireSwing = enemyFireSwing - (allyFireLoss * 135) / 100;
                        if (allyFireLoss * 2 > enemyFireSwing || allyNonFireCnt >= 3) return INT32_MIN;
                        // v29.0 A16-138 (HARD ZERO #35 wasted_aoe == 0): Never burn 50,000 mana Inferno on <= 2 enemies
                        // (M20_Caverns:L6510 & M24_Gonzalez:L16994; 2x Thunderbolt = 20k kills 2 targets for 60% less!).
                        if (fireEnemyCount < 3 || c.nearbyEnemies < 3) return INT32_MIN;
                        if (fireEnemyCount < 4 && rangedInBlast < 3 && expectedFireKills < 2) return INT32_MIN;
                        bool nearEnemyCta = false;
                        for (int fi = 0; fi < enemyCtaCount; ++fi) {
                            if (std::max(std::abs(cx - enemyCtaX[fi]), std::abs(cy - enemyCtaY[fi])) <= 4) {
                                nearEnemyCta = true;
                                break;
                            }
                        }
                        int minFireSwing = (lastStandDump || nearEnemyCta) ? 2500 : 3500;
                        if (netFireSwing < minFireSwing) return INT32_MIN;
                        if (pyroOrArcaneInfernoOverride && hornyManaBank && !lastStandDump && !infernoManaAboveHorny) {
                            if (fireEnemyCount < 4 || netFireSwing < 4500) return INT32_MIN;
                        }
                        // Anti-Heal-trap: when allyCluster == 0, don't burn 50k on full-HP tanks that enemy will Heal for 15k!
                        if (c.allyCluster == 0 && !dropStunPunishInf && expectedFireKills < 2
                            && rangedInBlast < 3 && !nearEnemyCta) {
                            return INT32_MIN;
                        }
                        if (fireEnemyCount <= 2 && shouldSpareHeroForPrison(c)) return INT32_MIN;
                        int effPen = (nearEnemyCta || lastStandDump) ? (manaPen / 4)
                                     : ((fireEnemyCount >= 5 && allyNonFireCnt <= 1) ? (manaPen / 3)
                                        : ((fireEnemyCount >= 4 && allyNonFireCnt <= 1) ? (manaPen / 2) : manaPen));
                        int capPen = (tactics->synergy.captureModeActive && !tactics->situation.heartInDanger
                                      && c.onOwnTile && c.hpPercent <= 45 && c.allyCluster >= 2 && !nearEnemyCta) ? 160 : 0;
                        // Harmonized ECS/1k scale: netFireSwing 4k..16k -> val 450..1800 (aligned with Heal 250..1900!).
                        int infEcs1k = netFireSwing / 8;
                        return std::min(1950, (infEcs1k * 85) / 100)
                               + (nearEnemyCta ? 220 : 0)
                               + (isPyroOrArcane ? 140 : 0)
                               + (c.nearChoke ? 55 : 0)
                               + offenseMod - capPen - effPen;
                    },
                    enemyCtaCount > 0 ? "inferno-cta-punish" : "aoe-cluster");
            }

            // v29.0 A16-3: DK2 v1.70 canon — Tremor (30,000 mana) deals negligible creature damage and exists
            // strictly to turn enemy Reinforced Walls into diggable earth (handled by tickSmartOffensiveCloser
            // in smart_ai_doors.cpp). Never burn 30k combat mana casting Tremor at creatures!

            if (spellAllowTurncoat()) {
                // v15.5 Virtuoso Turncoat (20k mana): protect Heal mana reserve (>= 18k except Heart siege),
                // check real DKII.EXE immunity flags (0x4200), require healthy elite inside an enemy pack (>= 3)
                // so the traitor causes maximum friendly-fire chaos and cannot be picked up by its Keeper!
                int turncoatReserve = (tactics->situation.heartInDanger || lastStandDump)
                                      ? minReserve
                                      : std::max(minReserve, 18000);
                int oppBias = (fairOpponentProfiling()
                               && (tactics->opponentProfile == PlayerTactics::OpponentProfile::HeavySiege
                                   || tactics->opponentProfile == PlayerTactics::OpponentProfile::ArcaneController))
                              ? 45 : 0;
                // v30.0 E2-2 (BUG-S4-03): Never block Turncoat on hasUrgentAllyHeal when mana >= 45k
                // (inner lambda still enforces hornyManaBank & 15k post-cast critical Heal reserve!).
                bool allowTurncoatNow = (!hasUrgentAllyHeal || cp->cplayer->mana >= 45000
                                         || tactics->situation.heartInDanger || lastStandDump)
                                        && (!minorSkirmishManaSave || tactics->situation.heartInDanger || lastStandDump)
                                        && (combatManaPct >= 20 || tactics->situation.heartInDanger || lastStandDump);
                if (allowTurncoatNow) {
                    // v29.0 Stage 2 (#35) + A11-21: Pass lastStandDump cleanly into Turncoat reserve & guards!
                    int tcPostFloor = (tactics->situation.heartInDanger || lastStandDump) ? 5000 : 6000;
                    int tcMinMana = std::max(turncoatReserve, tcPostFloor);
                    int tcArchBonus = (tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord) ? 120 : 35;
                    addSpellOption(
                        kSpellTurncoat, tcMinMana, enemyCandidates,
                        [&](const SpellCandidate &c, int manaPen) -> int {
                            if (c.isWorkerUnit || isCreatureImmuneToTurncoat(c.creature)) return INT32_MIN;
                            bool heartClutch = ((tactics->situation.heartInDanger || lastStandDump) && c.onOwnTile);
                            // v26.0 Wave 4F (#40): Turncoat a Possessed non-worker fighter when surrounded by >=2 allies!
                            bool possessedPack = (c.isPossessed && !c.isWorkerUnit && c.nearbyCombatEnemies >= 2);
                            if (hornyManaBank && !possessedPack && !lastStandDump) return INT32_MIN;
                            if (holdHornyWarchest && !possessedPack && !tactics->situation.heartInDanger && !lastStandDump
                                && (cp->cplayer->mana - 20000) < hornyWarchestFloor) {
                                return INT32_MIN;
                            }
                            // v29.0 A16-63b: Protect critical Heal (<=35% HP) with 15k post-cast reserve & require allyCluster>=1 when mana<40k!
                            if (hasCriticalAllyHeal && !possessedPack && !lastStandDump && (cp->cplayer->mana - 20000) < 15000) {
                                return INT32_MIN;
                            }
                            if (!possessedPack && c.allyCluster == 0 && (!heartClutch || cp->cplayer->mana < 40000)) {
                                return INT32_MIN;
                            }
                            if (!possessedPack && !heartClutch && cp->cplayer->mana < 50000
                                && tactics->lastControlSpellTick > 0u && tick >= tactics->lastControlSpellTick
                                && (tick - tactics->lastControlSpellTick) < 60u
                                && tactics->controlSpellId == kSpellChicken) {
                                return INT32_MIN;
                            }
                            // v29.0 A16-62: Exact mathematical breakeven vs Chicken (10k): Turncoat (20k) beats Chicken
                            // strictly at >= 4 COMBAT enemies (1.0 + 0.35*(n-1) > 1.80) AND >= 1 ally nearby to capitalize!
                            if (!heartClutch && !possessedPack && combatManaPct < 35 && c.allyCluster < 2) {
                                return INT32_MIN;
                            }
                            // v31.0 Wave E12-5: Allow Turncoat(7) at nearbyCombatEnemies >= 3 && tcRawPwr >= 2500
                            // && mana >= 60000 while strictly preserving HARD ZERO #36 (nearby >= 3 && targetLvl >= 3)!
                            bool richTurncoat3 = (cp->cplayer->mana >= 60000 && c.nearbyCombatEnemies >= 3);
                            int minCluster = possessedPack ? 2 : ((heartClutch || richTurncoat3) ? 3 : 4);
                            if (c.hpPercent < 55 || c.nearbyCombatEnemies < minCluster) return INT32_MIN;
                            int tcRawPwr = c.creature ? rawPower1v1(c.creature->typeId, c.level) : 500;
                            int minTcPwr = richTurncoat3 ? 2500 : 3000;
                            // v29.0 A16-138 (HARD ZERO #36 wasted_turncoat == 0): Require level >= 3 for non-possessed Turncoat!
                            if (!possessedPack && (tcRawPwr < minTcPwr || c.level < 3)) return INT32_MIN;
                            dk2::CRoom *torChkTc = nullptr;
                            bool hasTorForCap = (cp->cplayer->findRoomOfType(CRoom_typeId_TortureRoom, &torChkTc) != 0
                                                 && torChkTc && !torChkTc->destroyed);
                            if (wantPrisonCapture && hasTorForCap && c.onOwnTile && c.nearbyCombatEnemies <= 2
                                && c.allyCluster >= c.nearbyCombatEnemies && !heartClutch && !possessedPack) {
                                return INT32_MIN;
                            }
                            int effValTc = c.creature ? effectiveUnitValue(c.creature->typeId, c.level) : tcRawPwr;
                            int kTank100 = (c.role == DropRole::Melee && tcRawPwr >= 3500) ? 125 : 75;
                            int kAlly100 = (c.allyCluster >= 2) ? 100 : (heartClutch ? 85 : 60);
                            int mult100 = 100 + 35 * std::min(std::max(0, c.nearbyCombatEnemies - 1), 5);
                            int tcEcs1k = (int) std::min<int64_t>(
                                2200, (int64_t) effValTc * c.hpPercent * mult100 * kTank100 * kAlly100 / 2000000000LL);
                            // v29.0 A16-78: +20% Turncoat priority on freshly hand-dropped tank (immobile in 40t drop-stun!)
                            if (c.creature && c.creature->lastDroppedCounter < 35u) {
                                tcEcs1k = std::min(2200, (tcEcs1k * 120) / 100);
                            }
                            int stackPen = (activeTurncoats >= 2) ? 240 : (activeTurncoats == 1 ? 90 : 0);
                            int effPen = (c.nearbyCombatEnemies >= 5) ? (manaPen / 2) : manaPen;
                            return std::min(1650, (tcEcs1k * 75) / 100)
                                   + (possessedPack ? 320 : 0) + (heartClutch ? 90 : 0) + (c.nearChoke ? 50 : 0)
                                   + tcArchBonus + offenseMod + oppBias - effPen - stackPen;
                        },
                        "chaos-elite-turncoat");
                }
            }

            {
                // v15.5 + v18.0 + v29.0 A16-62/63 Unified ECS/1k Chicken (10k mana, 60-90s disable):
                int chickenReserve = tactics->situation.heartInDanger
                                     ? minReserve
                                     : std::max(minReserve, 10000);
                int chBias = (fairOpponentProfiling()
                              && (tactics->opponentProfile == PlayerTactics::OpponentProfile::HeavySiege
                                  || tactics->opponentProfile == PlayerTactics::OpponentProfile::ArcaneController))
                             ? 45 : 0;
                int chArchBonus = (tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord
                                   || tactics->synergy.assassinWeight >= 55) ? 90 : 30;
                // v30.0 E2-2 + v31.0 Wave E12-5: Never let 41-55% Heal suppress Chicken(11) — only <= 40%
                // dying-ally Heal holds Chicken below 35k mana!
                bool allowChickenNow = (!hasSub40AllyHeal || cp->cplayer->mana >= 35000
                                        || tactics->situation.heartInDanger || lastStandDump)
                                       && (!minorSkirmishManaSave || tactics->situation.heartInDanger || lastStandDump);
                if (allowChickenNow) {
                    int chPostFloor = tactics->situation.heartInDanger ? 5000 : 10000;
                    int chMinMana = std::max(chickenReserve, chPostFloor);
                    addSpellOption(
                        kSpellChicken, chMinMana, enemyCandidates,
                        [&](const SpellCandidate &c, int manaPen) -> int {
                            if (c.isWorkerUnit || isCreatureImmuneToChicken(c.creature)) return INT32_MIN;
                            bool possessedIntruder = (c.isPossessed && !c.isWorkerUnit);
                            if (hornyManaBank && !possessedIntruder && !lastStandDump) return INT32_MIN;
                            if (holdHornyWarchest && !possessedIntruder && !tactics->situation.heartInDanger && !lastStandDump
                                && (cp->cplayer->mana - 10000) < hornyWarchestFloor) {
                                return INT32_MIN;
                            }
                            // v29.0 A16-63: Protect critical Heal (<=35% HP) & prevent Chicken<->Turncoat cross-spam (<50k mana)!
                            if (hasCriticalAllyHeal && !possessedIntruder && !lastStandDump
                                && (cp->cplayer->mana - 10000) < 10000) {
                                return INT32_MIN;
                            }
                            if (!possessedIntruder && !tactics->situation.heartInDanger && cp->cplayer->mana < 50000
                                && tactics->lastControlSpellTick > 0u && tick >= tactics->lastControlSpellTick
                                && (tick - tactics->lastControlSpellTick) < 60u
                                && tactics->controlSpellId == kSpellTurncoat) {
                                return INT32_MIN;
                            }
                            int chRawPwr = c.creature ? rawPower1v1(c.creature->typeId, c.level) : 0;
                            int chRngPwr = c.creature ? rangedThreatValue(c.creature->typeId, c.level) : 0;
                            bool backlineShut = (c.role == DropRole::RangedOrMagic && chRngPwr >= 1500
                                                 && c.attackersOnTarget == 0);
                            if (!possessedIntruder) {
                                if (std::max(chRawPwr, chRngPwr) < 1500) return INT32_MIN;
                                if (chRawPwr < 3000 && !backlineShut) return INT32_MIN;
                                if (c.hpPercent < 55) return INT32_MIN;
                            }
                            bool heartClutch = (tactics->situation.heartInDanger && c.onOwnTile);
                            // v29.0 A16-62b: Never waste 10k Chicken at allyCluster == 0 unless Possessed (or rich Heart siege >= 30k)!
                            if (c.allyCluster == 0 && !possessedIntruder && (!heartClutch || cp->cplayer->mana < 30000)) {
                                return INT32_MIN;
                            }
                            if (wantPrisonCapture && c.onOwnTile && c.hpPercent <= 50 && !heartClutch && !possessedIntruder) {
                                return INT32_MIN;
                            }
                            int effValCh = std::max(chRawPwr, chRngPwr);
                            int kFocus100 = possessedIntruder ? 150
                                            : ((c.allyCluster >= 2) ? 100
                                               : ((c.allyCluster == 1 || backlineShut) ? 70 : 40));
                            int chEcs1k = (int) std::min<int64_t>(
                                2200, (int64_t) effValCh * c.hpPercent * kFocus100 / 100000LL);
                            int mobPen = (c.nearbyCombatEnemies >= 6 && c.allyCluster <= 1) ? 130 : 0;
                            return std::min(1900, (chEcs1k * 85) / 100)
                                   + (possessedIntruder ? 520 : 0) + (heartClutch ? 110 : 0) + (backlineShut ? 70 : 0)
                                   + chArchBonus + offenseMod + chBias - manaPen - mobPen;
                        },
                        "surgical-chicken-kill");
                }
            }

            addSpellOption(
                kSpellThunderbolt, offMinReserve, enemyCandidates,
                [&](const SpellCandidate &c, int manaPen) -> int {
                    bool possessedIntruder = (c.isPossessed && !isWorker(c.creature));
                    if (hornyManaBank && !possessedIntruder && !lastStandDump) {
                        return INT32_MIN;
                    }
                    if (holdHornyWarchest && !possessedIntruder && !tactics->situation.heartInDanger && !lastStandDump
                        && (cp->cplayer->mana - 6000) < hornyWarchestFloor) {
                        return INT32_MIN;
                    }
                    // v25.0b + v28.0 Phase F2 (#17): Never waste Thunderbolt on a 0-3% dying target OR lethal-kill
                    // a <20% HP valuable Hero in CaptureMode (let Imprison knock them into 0xD8 for Prison!).
                    if (c.hpPercent <= 3 && !possessedIntruder) {
                        return INT32_MIN;
                    }
                    if (shouldSpareHeroForPrison(c)) {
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
                    // v29.0 A6-11 + A16-29/31 (Unified Stun+Burst Thunderbolt ROI Engine):
                    // Kill 80-100% HP solo harass while preserving lethal executes & focused stun-burst kills!
                    int boltRaw = c.creature ? rawPower1v1(c.creature->typeId, c.level) : 0;
                    int boltRng = c.creature ? rangedThreatValue(c.creature->typeId, c.level) : 0;
                    int boltEff = std::max(boltRaw, boltRng);
                    int curHpB = c.creature ? c.creature->f3C_health : 99999;
                    int effBurstB = kBoltDmgEst + std::min(c.allyCluster, 4) * 450;
                    bool isOneShotBolt = ((curHpB <= 750 || c.hpPercent <= 25) && !isWorker(c.creature));
                    bool isFocusKillBolt = ((curHpB <= effBurstB || (c.hpPercent <= 45 && c.allyCluster >= 2)) && !isWorker(c.creature));
                    bool glassCannonBolt = (boltRng >= 600 && boltRaw < 2000 && !isWorker(c.creature));
                    bool eliteExecBolt = ((isOneShotBolt || isFocusKillBolt) && boltEff >= 1200);
                    bool allowRichStandBolt = (lastStandDump && cp->cplayer->mana >= 60000);
                    bool overcapManaBolt = (cp->cplayer->mana >= 140000);
                    // Strict mathematical ROI gates (eliminates 41% full-HP & 78% solo-harass waste!):
                    if (!possessedIntruder && lavaKnockbackBonus == 0 && !allowRichStandBolt && !overcapManaBolt) {
                        if (boltRaw > 2500 && c.hpPercent > 48) {
                            return INT32_MIN;  // Don't tickle healthy titans (>2500 raw) — enemy Heal wins 1:5!
                        }
                        if (!isOneShotBolt && c.allyCluster == 0 && !c.onOwnTile) {
                            return INT32_MIN;  // Never solo-harass a non-lethal enemy with 0 allies nearby!
                        }
                        if (c.hpPercent > 65 && !(glassCannonBolt && c.allyCluster >= 2 && c.hpPercent <= 75)) {
                            return INT32_MIN;  // Never bolt >65% HP except focused glass-cannon <=75% HP!
                        }
                        if (glassCannonBolt && !isOneShotBolt && c.allyCluster < 2 && c.hpPercent > 50) {
                            return INT32_MIN;  // Only snipe >50% HP glass cannons when focused by >=2 allies!
                        }
                    }
                    // HARD ZERO invariant (A16-1): Below 20k mana NEVER bolt >55% HP outside Possessed/Lava!
                    if (!possessedIntruder && lavaKnockbackBonus == 0 && cp->cplayer->mana < 20000) {
                        if (c.hpPercent > 55) return INT32_MIN;
                        if (!eliteExecBolt && !(glassCannonBolt && (isOneShotBolt || c.allyCluster >= 2))) {
                            return INT32_MIN;
                        }
                    }
                    if (!tactics->situation.heartInDanger && !possessedIntruder && lavaKnockbackBonus == 0
                        && !lastStandDump && !overcapManaBolt && !isOneShotBolt) {
                        if (c.level <= 2 && c.hpPercent >= 55) return INT32_MIN;
                        if (boltEff < 450 && (c.hpPercent > 35 || isWorker(c.creature)) && combatManaPct < 75) {
                            return INT32_MIN;
                        }
                    }
                    bool ownCaptureBolt = (wantPrisonCapture && c.onOwnTile && c.level >= 2
                                           && !isWorker(c.creature) && (curHpB <= effBurstB || c.hpPercent <= 45));
                    if (healFirstEco && !tactics->situation.heartInDanger && !possessedIntruder && lavaKnockbackBonus == 0
                        && !lastStandDump && !overcapManaBolt
                        && (combatManaPct < 50 || hasUrgentAllyHeal)) {
                        bool isSniperOk = (glassCannonBolt && !holdHornyWarchest && cp->cplayer->mana >= 45000
                                           && c.allyCluster >= 2 && c.hpPercent <= 70
                                           && (!hasUrgentAllyHeal || killBeatsWeakHeal));
                        if (!eliteExecBolt && !isSniperOk && !ownCaptureBolt) {
                            return INT32_MIN;
                        }
                    }
                    int overkillPen = (c.hpPercent <= 12 && curHpB <= 200 && c.attackersOnTarget >= 2 && c.level <= 4) ? 240 : 0;
                    int boltEcs = computeBoltEcs1k(c, lavaKnockbackBonus > 0, possessedIntruder, ownCaptureBolt);
                    return std::min(2200, (boltEcs * 90) / 100) + (isOneShotBolt ? 240 : (isFocusKillBolt ? 120 : 0))
                           + offenseMod - manaPen - overkillPen;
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
                    if (opt.spellId == kSpellTurncoat && cand.creature) {
                        tactics->lastTurncoatTick = tick;
                        tactics->lastTurncoatTargetTag = cand.creature->f0_tagId;
                    } else if (opt.spellId == kSpellHeal && cand.creature) {
                        tactics->lastCombatHealTick = tick;
                        tactics->lastCombatHealTag = cand.creature->f0_tagId;
                        recordTagCooldown(tactics->combatHealCooldowns, 16,
                                          tactics->combatHealCooldownNext, cand.creature->f0_tagId, tick, true);
                    }
                    aiLog("[smart_ai] spell cast: player=%d tick=%u spell=%d(%s) mode=%s "
                          "targetTag=%d targetHp=%d%% targetLvl=%d nearby=%d allyClust=%d val=%d "
                          "cost=%d mana=%d->%d alts=[%s] reason=%s",
                          cp->cplayer->f0_tagId, tick, opt.spellId, keeperSpellName(opt.spellId), mode,
                          cand.creature->f0_tagId, cand.hpPercent, cand.level, cand.nearbyEnemies,
                          cand.allyCluster, opt.valueScore, opt.cost, playerManaBefore, cp->cplayer->mana,
                          altsBuf, opt.reason);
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

    if ((lastSkipSpellId != 0 || hadReadySpell || hadReserveBlock)
        && (!healCandidates.empty() || !enemyCandidates.empty())
        && shouldLogThrottled(tactics->spellSkipLogged, tactics->lastSpellSkipLogTick, tick, 300u)) {
        const char *reason = hadReadySpell ? lastSkipReason
                             : hadReserveBlock ? "mana-reserve"
                             : (lastSkipSpellId != 0 && lastSkipReason) ? lastSkipReason
                             : "no-ready-spell";
        aiLog("[smart_ai] spell skip: player=%d tick=%u reason=%s spell=%d(%s) "
              "mana=%d reserve=%d alliesWounded=%d enemies=%d",
              cp->cplayer->f0_tagId, tick, reason, lastSkipSpellId,
              keeperSpellName(lastSkipSpellId), cp->cplayer->mana, minReserve,
              (int) healCandidates.size(), (int) enemyCandidates.size());
    }
    return tendancySpeedLeft;
}
// ============================================================================
// v29.0 A16-21: Smart Horned Reaper Auto-Dismiss via Slap (GameAction 62 -> state 0xF2)
// Binary verified (DKII-DX.exe 0x0048B8A0 & 0x004C0F80): one SlapCreature on own Horned Reaper
// immediately transitions him to state 0xF2 (return to Underworld) on ANY tile, stopping mana drain!
// ============================================================================
static char tickSmartReaperDismiss(dk2::MyComputerPlayer *cp, PlayerTactics *tactics,
                                   uint32_t tick, char tendancySpeedLeft) {
    if (!cp || !cp->cplayer || !cp->world || !tactics || tendancySpeedLeft <= 0) return tendancySpeedLeft;
    uint16_t myTag = cp->cplayer->f0_tagId;
    dk2::CCreature *reaper = nullptr;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (c && c->f3C_health > 0 && isCreatureHornedReaper(cp->world, c)) {
            reaper = c;
            break;
        }
    }
    if (!reaper) {
        tactics->reaperIdleSinceTick = 0u;
        return tendancySpeedLeft;
    }
    // Already returning to Underworld (0xF2) or still in summon animation / unslappable
    if (reaper->cstate.currentStateId == 0xF2 || !reaper->sub_4918B0(myTag)) {
        return tendancySpeedLeft;
    }
    // Let Horny finish summon & engage for at least 80 ticks (4 seconds) before considering dismiss
    if (tactics->hornyAttempted && tick >= tactics->lastHornyTick && (tick - tactics->lastHornyTick) < 80u) {
        tactics->reaperIdleSinceTick = 0u;
        return tendancySpeedLeft;
    }
    if (tactics->lastReaperDismissTick != 0u && tick >= tactics->lastReaperDismissTick
        && (tick - tactics->lastReaperDismissTick) < 40u) {
        return tendancySpeedLeft;
    }
    int rx = (int) (reaper->f16_pos.x >> 12);
    int ry = (int) (reaper->f16_pos.y >> 12);
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    if (rx < 1 || ry < 1 || rx >= mapW - 1 || ry >= mapH - 1) return tendancySpeedLeft;

    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    // v30.0 Wave E18-4: Validate visEnemiesNear(10) & visEnemyRoomNear(8) via CachedWalkField (walkDist <= 12)
    // so Horny is immediately dismissed (0xF2) if all visible targets are separated by impenetrable rock!
    const PlayerTactics::CachedWalkField *reaperWf = ensureFightWalkField(cp, *tactics, visGrid, visW, visH, rx, ry);
    int visEnemiesRaw = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, rx, ry, 10, nullptr);
    int visEnemiesNear = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, rx, ry, 10, reaperWf);
    int wallBlockedEn = std::max(0, visEnemiesRaw - visEnemiesNear);
    int wallBlockedRm = 0;
    bool visEnemyDoorNear = hasVisibleEnemyDoorOrTrapInBox(cp, visGrid, visW, visH, rx, ry, 8, false);
    bool visEnemyRoomNear = false;
    bool visEnemyHeartNear = false;
    for (int dy = -8; dy <= 8 && !visEnemyHeartNear; dy += 2) {
        int qy = ry + dy;
        if (qy < 1 || qy >= mapH - 1) continue;
        for (int dx = -8; dx <= 8 && !visEnemyHeartNear; dx += 2) {
            int qx = rx + dx;
            if (qx < 1 || qx >= mapW - 1) continue;
            if (!isGridCellVisible(visGrid, visW, visH, qx, qy)) continue;
            dk2::MyMapElement *me = cp->world->v_getMapElem(qx, qy);
            if (!me) continue;
            uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
            if (rTag == 0u || !isValidRoomTag(rTag)) continue;
            dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rTag];
            if (!rm || rm->destroyed || rm->beingDeleted) continue;
            if (rm->playerId == myTag || !isHostileKeeperId(cp, rm->playerId)) continue;
            if (rm->typeId == CRoom_typeId_WoodenBridge || rm->typeId == CRoom_typeId__StoneBridge) continue;
            if (reaperWf && reaperWf->sample(qx, qy) > 12u) {
                ++wallBlockedRm;
                continue;
            }
            if (rm->typeId == CRoom_typeId_DungeonHeart) {
                visEnemyHeartNear = true;
            } else {
                visEnemyRoomNear = true;
            }
        }
    }

    bool noTargets = (visEnemiesNear == 0 && !visEnemyHeartNear && !visEnemyRoomNear
                      && !visEnemyDoorNear && reaper->isInBattleFlag == 0);
    if (noTargets) {
        if (tactics->reaperIdleSinceTick == 0u || tick < tactics->reaperIdleSinceTick) {
            tactics->reaperIdleSinceTick = tick;
        }
    } else {
        tactics->reaperIdleSinceTick = 0u;
    }

    const char *dismissReason = nullptr;
    bool wallBlockedDismiss = false;
    // v30.0 Wave E15-P2-6 (BUG-S4-03): Fallback to 500u (not 0u) when loaded from save so pre-existing Horny isn't locked!
    uint32_t reaperAge = (tactics->hornyAttempted && tick >= tactics->lastHornyTick)
                         ? (tick - tactics->lastHornyTick) : 500u;
    bool offCtaActive = ((cp->flags & MCPF_CallToArmsInUse) != 0 && !tactics->situation.heartInDanger);
    if (noTargets && (wallBlockedEn > 0 || wallBlockedRm > 0)
        && tactics->reaperIdleSinceTick > 0u && tick >= tactics->reaperIdleSinceTick
        && (tick - tactics->reaperIdleSinceTick) >= 20u) {
        dismissReason = "wall-separated";
        wallBlockedDismiss = true;
    } else if (noTargets && tactics->reaperIdleSinceTick > 0u && tick >= tactics->reaperIdleSinceTick
               && (tick - tactics->reaperIdleSinceTick) >= 50u) {
        dismissReason = "no-targets-idle";
    } else if (cp->cplayer->mana < 12000 && !visEnemyHeartNear && !visEnemyRoomNear && visEnemiesNear < 2
               && !tactics->situation.heartInDanger) {
        // v31.0 Wave E12-4: Prevent premature low-mana-preserve self-dismiss during first 500t (25s)
        // OR while offensive CTA is active with mana >= 6000!
        if (reaperAge < 500u || (offCtaActive && cp->cplayer->mana >= 6000)) {
            if (tactics->lastE12HornyHoldLogTick == 0u || tick < tactics->lastE12HornyHoldLogTick
                || (tick - tactics->lastE12HornyHoldLogTick) >= 120u) {
                tactics->lastE12HornyHoldLogTick = tick;
                aiLog("[smart_ai] [e12-horny-hold] player=%d tick=%u reaperTag=%d age=%ut mana=%d offCta=%d visEn=%d",
                      (int) myTag, tick, (int) reaper->f0_tagId, reaperAge,
                      cp->cplayer->mana, (int) offCtaActive, visEnemiesNear);
            }
            return tendancySpeedLeft;
        }
        dismissReason = "low-mana-preserve";
    }
    if (!dismissReason) return tendancySpeedLeft;

    dk2::GameAction act{};
    act.data1 = reaper->f0_tagId;
    act.data2 = 0;
    act.data3 = 0;
    act.actionKind = 62;  // SlapCreature (0x3E) -> Horned Reaper state 0xF2 despawn!
    act.playerTagId = myTag;
    if (cp->world->callActionHandler(&act) != 0) {
        tactics->lastReaperDismissTick = tick;
        tactics->reaperIdleSinceTick = 0u;
        if (wallBlockedDismiss) {
            aiLog("[smart_ai] horny-dismiss: player=%d tick=%u slapped reaper tag=%d at (%d,%d) "
                  "reason=%s mana=%d visEn=%d room=%d heart=%d wallEn=%d wallRm=%d age=%ut [e18-horny-wall-dismiss]",
                  (int) myTag, tick, (int) reaper->f0_tagId, rx, ry, dismissReason,
                  cp->cplayer->mana, visEnemiesNear, (int) visEnemyRoomNear, (int) visEnemyHeartNear,
                  wallBlockedEn, wallBlockedRm,
                  (tick >= tactics->lastHornyTick) ? (tick - tactics->lastHornyTick) : 0u);
        } else {
            aiLog("[smart_ai] horny-dismiss: player=%d tick=%u slapped reaper tag=%d at (%d,%d) "
                  "reason=%s mana=%d visEn=%d room=%d heart=%d age=%ut",
                  (int) myTag, tick, (int) reaper->f0_tagId, rx, ry, dismissReason,
                  cp->cplayer->mana, visEnemiesNear, (int) visEnemyRoomNear, (int) visEnemyHeartNear,
                  (tick >= tactics->lastHornyTick) ? (tick - tactics->lastHornyTick) : 0u);
        }
        return (char) std::max(0, (int) tendancySpeedLeft - 1);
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
    // v29.0 A16-21: Always monitor live Horned Reaper BEFORE cooldown check so we dismiss him via slap
    // as soon as combat ends / enemy evacuates, saving 20k-80k mana!
    if (playerHasHornedReaper(cp->cplayer)) {
        return tickSmartReaperDismiss(cp, tactics, tick, tendancySpeedLeft);
    }
    tactics->reaperIdleSinceTick = 0u;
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
        int hMaxAlive = 4000;
        bool heartAlive = (cp->cplayer->findRoomOfType(CRoom_typeId_DungeonHeart, &heartRoom) != 0)
                          && heartRoom && !heartRoom->destroyed && !heartRoom->beingDeleted
                          && readDungeonHeartCrystalHealth(heartRoom, hMaxAlive) > 0;
        if (!heartAlive) {
            return tendancySpeedLeft;
        }
    }

    int maxThreat = 0;
    uint16_t anchorX = 0;
    uint16_t anchorY = 0;
    bool hasThreatAnchor = false;
    int hVisW = 0, hVisH = 0;
    const std::vector<uint8_t> &hVis = getFairVisibilityGrid(cp, *tactics, 3, 5, hVisW, hVisH);
    for (int i = 0; i < 3; ++i) {
        if (cp->respondToAttack[i]._threatLevel > maxThreat
            && !hVis.empty()
            && countFairEnemyCombatNearTile(cp, hVis, hVisW, hVisH,
                                            (int) cp->respondToAttack[i].x,
                                            (int) cp->respondToAttack[i].y, 8) > 0) {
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

    // v30.0 Wave E17-5: Find the centroid of the DENSEST visible living enemy cluster (>= 2 in r<=6; >= 1 near Heart
    // during heartInDanger) instead of anchoring on the first stray fighting creature!
    struct VisEnPt { int x; int y; };
    VisEnPt visEnPts[64] = {};
    int visEnPtCnt = 0;
    {
        uint16_t myTagC = cp->cplayer->f0_tagId;
        int plGuardH = 0;
        for (uint16_t pTagH = cp->world->playerList.allocatedList;
             pTagH != 0 && pTagH < 4096u && dk2::sceneObjectsPresent[pTagH] && plGuardH < 32;
             ++plGuardH) {
            auto *opH = (dk2::CPlayer *) getSceneObjectSafe(pTagH);
            if (!opH) break;
            uint16_t nextPH = opH->nextIdx;
            if (opH->f0_tagId != myTagC && opH->status == 0
                && cp->cplayer->fun_4BF390(opH->f0_tagId) != 0) {
                forEachOwnedCreatureSafe(opH, [&](dk2::CCreature *ec) -> bool {
                    if (visEnPtCnt >= 64) return false;
                    if (!isLivingCombatCreature(ec) || isUnconsciousBody(ec) || ec->f3C_health <= 0) return true;
                    if ((ec->stateFlags & 0x00200001u) != 0u || isEnemyHiddenOrCaptive(ec)) return true;
                    int ex = (int) (ec->f16_pos.x >> 12), ey = (int) (ec->f16_pos.y >> 12);
                    if (!isGridCellVisible(hVis, hVisW, hVisH, ex, ey)) return true;
                    visEnPts[visEnPtCnt++] = {ex, ey};
                    return true;
                });
            }
            if (nextPH == pTagH) break;
            pTagH = nextPH;
        }
        int bestClusterCnt = 0;
        int bestClusterCx = -1, bestClusterCy = -1;
        dk2::Pos2us *ownHeartC = cp->cplayer->getDungeonHeartPosition();
        for (int i = 0; i < visEnPtCnt; ++i) {
            int cnt = 0, sx = 0, sy = 0;
            for (int j = 0; j < visEnPtCnt; ++j) {
                if (std::max(std::abs(visEnPts[j].x - visEnPts[i].x), std::abs(visEnPts[j].y - visEnPts[i].y)) <= 6) {
                    ++cnt;
                    sx += visEnPts[j].x;
                    sy += visEnPts[j].y;
                }
            }
            bool nearHeartSoloOk = (tactics->situation.heartInDanger && ownHeartC
                                    && std::max(std::abs(visEnPts[i].x - (int) ownHeartC->x),
                                                std::abs(visEnPts[i].y - (int) ownHeartC->y)) <= 14);
            if (cnt >= 2 || (nearHeartSoloOk && cnt >= 1)) {
                if (cnt > bestClusterCnt) {
                    bestClusterCnt = cnt;
                    bestClusterCx = sx / cnt;
                    bestClusterCy = sy / cnt;
                }
            }
        }
        if (bestClusterCx >= 0 && bestClusterCy >= 0) {
            fightAnchorX = (uint16_t) std::clamp(bestClusterCx, 0, 255);
            fightAnchorY = (uint16_t) std::clamp(bestClusterCy, 0, 255);
            if (!hasThreatAnchor || bestClusterCnt >= 3) {
                anchorX = fightAnchorX;
                anchorY = fightAnchorY;
                hasThreatAnchor = true;
            }
        }
    }

    bool siegeAlarm = siegeDefenseOn && tactics->siegeAlarmActive;
    if (!hasThreatAnchor && siegeAlarm && (tactics->siegeAlarmX != 0 || tactics->siegeAlarmY != 0)) {
        anchorX = tactics->siegeAlarmX;
        anchorY = tactics->siegeAlarmY;
        hasThreatAnchor = true;
    }

    // v14.0 Stage 1 + Wave E16b-6: Offensive Closer CTA + Summon Horny sync (blocked during Peace Truce!)
    bool offensiveCtaSync = false;
    if (!hasThreatAnchor && !isPeaceTruceActive(tick) && smartOffensiveCloser()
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

    // Pass #13: Siege Door-Breach Horny Summon! If enemy turtled behind built Doors with 0-2 guards visible
    // (M08_GoldVault / M40_Frosty_s_Lair / M43_King_Of_The_Hill) and we are dominant (PressAdvantage + army>=18,
    // or stalemateBreakActive + mana>=150k), allow summoning Horny right on our own floor next to a visible
    // openly-reachable enemy Door (bypasses early return 1660, no-visible-enemies 1747, and threat-below-threshold 1770!).
    bool siegeDoorBreachReady = false;
    bool realLockedDoorBreach = false;
    {
        bool siegeCond = ((tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage
                           && countLivingCombatCreatures(cp) >= 18 && tactics->situation.avgHpPct >= 80)
                          || (tactics->stalemateBreakActive && cp->cplayer->mana >= 150000));
        // TPS Optimization: Throttle expensive enemy-door BFS scan to once per 60t (3s), and check cheap
        // hasOwnFloorNear (r<=6) BEFORE calling isTileReachableByOpenGrid (eliminates ~95% redundant BFS!).
        bool scanDue = (tactics->lastSiegeDoorScanTick == 0u || tick < tactics->lastSiegeDoorScanTick
                        || (tick - tactics->lastSiegeDoorScanTick) >= 60u);
        if (!isPeaceTruceActive(tick) && siegeCond && scanDue && !tactics->situation.heartInDanger && cp->cplayer->mana >= summonHornyMinMana()) {
            tactics->lastSiegeDoorScanTick = tick;
            int visWB = 0, visHB = 0;
            const std::vector<uint8_t> &visB = getFairVisibilityGrid(cp, *tactics, 3, 5, visWB, visHB);
            uint16_t myTagB = cp->cplayer->f0_tagId;
            int mapWB = cp->world->v_getCMapWidth_508FA0();
            int mapHB = cp->world->v_getCMapHeight_508FB0();
            int bestDoorX = -1, bestDoorY = -1;
            int pGuardB = 0;
            for (uint16_t pTag = cp->world->playerList.allocatedList;
                 pTag != 0 && pTag < 4096u && pGuardB < 32 && bestDoorX < 0; ++pGuardB) {
                auto *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                if (!other) break;
                pTag = other->nextIdx;
                if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
                uint16_t dTag = (uint16_t) other->ownedDoor_first;
                for (int dg = 0; dg < 64 && dTag > 0 && dTag < 4096u && bestDoorX < 0; ++dg) {
                    auto *dr = (dk2::CDoor *) getSceneObjectSafe(dTag);
                    if (!dr) break;
                    uint16_t nextD = dr->fC_playerNodeY;
                    if (dr->blueprint == 0 && dr->f3C_health > 0) {
                        int drx = (int) (dr->f16_pos.x >> 12);
                        int dry = (int) (dr->f16_pos.y >> 12);
                        if (drx >= 2 && dry >= 2 && drx < mapWB - 2 && dry < mapHB - 2
                            && isGridCellVisible(visB, visWB, visHB, drx, dry)) {
                            // 1) Cheap check FIRST: own claimed floor within r<=6 (required for fun_4BBD30!)
                            bool hasOwnFloorNear = false;
                            for (int oy = -6; oy <= 6 && !hasOwnFloorNear; oy += 2) {
                                for (int ox = -6; ox <= 6; ox += 2) {
                                    int fx = drx + ox, fy = dry + oy;
                                    if (fx < 2 || fy < 2 || fx >= mapWB - 2 || fy >= mapHB - 2) continue;
                                    dk2::MyMapElement *fme = cp->world->v_getMapElem(fx, fy);
                                    if (fme && (fme->_playerIdFFF & 0x0FFFu) == myTagB) {
                                        dk2::MyTerrainDataObj *ftd = cp->world->v_f70_508DD0_getTerrainDataObj(fme->arr6DA4A8_idx);
                                        if (isTerrainWalkableFloor(ftd)) { hasOwnFloorNear = true; break; }
                                    }
                                }
                            }
                            if (hasOwnFloorNear) {
                                // 2) Only run expensive BFS reachability when own floor is actually nearby!
                                bool reachOk = isTileReachableByOpenGrid(cp, visB, visWB, visHB, (uint16_t) drx, (uint16_t) dry);
                                static const int kBD[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                                for (int d = 0; d < 4 && !reachOk; ++d) {
                                    int nx = drx + kBD[d][0], ny = dry + kBD[d][1];
                                    if (nx >= 2 && ny >= 2 && nx < mapWB - 2 && ny < mapHB - 2
                                        && isTileReachableByOpenGrid(cp, visB, visWB, visHB, (uint16_t) nx, (uint16_t) ny)) {
                                        reachOk = true;
                                    }
                                }
                                if (reachOk) {
                                    bestDoorX = drx;
                                    bestDoorY = dry;
                                    realLockedDoorBreach = true;
                                }
                            }
                        }
                    }
                    if (nextD == dTag) break;
                    dTag = nextD;
                }
            }
            int doorlessHornyManaGate = computeEffHornyMinMana(cp->cplayer);
            if (bestDoorX < 0 && (cp->flags & MCPF_CallToArmsInUse) == 0 && cp->cplayer->mana >= doorlessHornyManaGate) {
                // v29.0 A14-18 + A16-22: Doorless Bunker-Breach Horny Summon — strictly ONLY on a visible
                // enemy DungeonHeart OR a contested enemy room with >=3 visible enemies & >=5 own fighters nearby
                // (eliminates 5/5 zero-kill empty-room Horny summons on Alcatraz!).
                int pGuardR = 0;
                for (uint16_t pTag = cp->world->playerList.allocatedList;
                     pTag != 0 && pTag < 4096u && pGuardR < 32 && bestDoorX < 0; ++pGuardR) {
                    auto *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                    if (!other) break;
                    pTag = other->nextIdx;
                    if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
                    uint16_t rTagR = other->roomList;
                    for (int rg = 0; rg < 64 && isValidRoomTag(rTagR) && bestDoorX < 0; ++rg) {
                        auto *rm = (dk2::CRoom *) dk2::sceneObjects[rTagR];
                        uint16_t nextR = rm->playerRoomListNodeY;
                        if (!rm->destroyed && !rm->beingDeleted
                            && rm->typeId != CRoom_typeId_WoodenBridge && rm->typeId != CRoom_typeId__StoneBridge) {
                            // v29.0 A15-23: Check either centrePos OR firstSlab visible (doesn't miss partially visible enemy rooms!)
                            int rx = (int) rm->centrePos.x, ry = (int) rm->centrePos.y;
                            if (!isGridCellVisible(visB, visWB, visHB, rx, ry)
                                && rm->firstSlab.x >= 2 && rm->firstSlab.y >= 2
                                && isGridCellVisible(visB, visWB, visHB, (int) rm->firstSlab.x, (int) rm->firstSlab.y)) {
                                rx = (int) rm->firstSlab.x;
                                ry = (int) rm->firstSlab.y;
                            }
                            if (rx >= 2 && ry >= 2 && rx < mapWB - 2 && ry < mapHB - 2
                                && isGridCellVisible(visB, visWB, visHB, rx, ry)) {
                                bool roomWorthHorny = (rm->typeId == CRoom_typeId_DungeonHeart)
                                                      || (countFairEnemyCombatNearTile(cp, visB, visWB, visHB, rx, ry, 8) >= 3
                                                          && countOwnCombatNearTile(cp, rx, ry, 14) >= 5);
                                if (!roomWorthHorny) {
                                    if (nextR == rTagR) break;
                                    rTagR = nextR;
                                    continue;
                                }
                                bool hasOwnFloorR = false;
                                for (int oy = -6; oy <= 6 && !hasOwnFloorR; oy += 2) {
                                    for (int ox = -6; ox <= 6; ox += 2) {
                                        int fx = rx + ox, fy = ry + oy;
                                        if (fx < 2 || fy < 2 || fx >= mapWB - 2 || fy >= mapHB - 2) continue;
                                        dk2::MyMapElement *fme = cp->world->v_getMapElem(fx, fy);
                                        if (fme && (fme->_playerIdFFF & 0x0FFFu) == myTagB
                                            && isTerrainWalkableFloor(cp->world->v_f70_508DD0_getTerrainDataObj(fme->arr6DA4A8_idx))) {
                                            hasOwnFloorR = true; break;
                                        }
                                    }
                                }
                                if (hasOwnFloorR && isTileReachableByOpenGrid(cp, visB, visWB, visHB, (uint16_t) rx, (uint16_t) ry)) {
                                    bestDoorX = rx;
                                    bestDoorY = ry;
                                }
                            }
                        }
                        if (nextR == rTagR) break;
                        rTagR = nextR;
                    }
                }
            }
            if (bestDoorX > 0) {
                siegeDoorBreachReady = true;
                // Audit Fix: If hasThreatAnchor came only from a minor/stale respondToAttack (maxThreat < minThreat)
                // outside siegeAlarm/offensiveCtaSync, relocate anchor straight onto the reachable enemy Door!
                if (!hasThreatAnchor
                    || (!siegeAlarm && !offensiveCtaSync && maxThreat < summonHornyMinThreat())) {
                    anchorX = (uint16_t) bestDoorX;
                    anchorY = (uint16_t) bestDoorY;
                    hasThreatAnchor = true;
                }
            }
        }
    }

    if (maxThreat <= 0 && (!inFight || fightingCount == 0) && !siegeAlarm && !offensiveCtaSync && !siegeDoorBreachReady) {
        return tendancySpeedLeft;
    }

    uint16_t chkX = hasThreatAnchor ? anchorX : fightAnchorX;
    uint16_t chkY = hasThreatAnchor ? anchorY : fightAnchorY;
    int visEnemiesAtAnchor = 0;
    int visEnemyPowerAtAnchor = 0;
    int visEnemiesAtHeart = 0;
    int visEnemyPowerAtHeart = 0;
    bool hasReachableEnemyRoomNear = false;
    bool hasReachableEnemyHeartNear = false;
    bool relocatedToOwnHeart = false;
    if (siegeDefenseOn) {
        int visW = 0;
        int visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
        auto scanEnemiesAround = [&](int sx, int sy, int rad, int &outCnt, int &outPwr) {
            outCnt = 0;
            outPwr = 0;
            int plGuardS4 = 0;
            for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardS4 < 32; ++plGuardS4) {
                dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                if (!other) break;
                uint16_t nextPTag = other->nextIdx;
                if (nextPTag == pTag) break;
                pTag = nextPTag;
                if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
                for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
                    if (!isLivingCombatCreature(ec) || isUnconsciousBody(ec) || isEnemyHiddenOrCaptive(ec)) continue;
                    int ex = (int) (ec->f16_pos.x >> 12);
                    int ey = (int) (ec->f16_pos.y >> 12);
                    if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) continue;
                    if (std::max(std::abs(ex - sx), std::abs(ey - sy)) <= rad
                        && isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) ex, (uint16_t) ey)) {
                        ++outCnt;
                        outPwr += rawPower1v1(ec->typeId, (int) ec->level);
                    }
                }
            }
        };
        // v26.0 Wave 4F (#44) + v29.0 A6-12: Count strictly openly-reachable visible enemies & rawPower1v1
        // near anchor (r<=8), excluding unconscious bodies!
        scanEnemiesAround((int) chkX, (int) chkY, 8, visEnemiesAtAnchor, visEnemyPowerAtAnchor);
        int plGuardS5 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardS5 < 32; ++plGuardS5) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextPTag = other->nextIdx;
            if (nextPTag == pTag) break;
            pTag = nextPTag;
            if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
            if (!hasReachableEnemyHeartNear || !hasReachableEnemyRoomNear) {
                uint16_t rTagH = other->roomList;
                for (int rg = 0; rg < 96 && isValidRoomTag(rTagH); ++rg) {
                    dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rTagH];
                    uint16_t nextR = rm->playerRoomListNodeY;
                    if (!rm->destroyed && !rm->beingDeleted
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
        if (visEnemiesAtAnchor <= 1 && heart) {
            scanEnemiesAround((int) heart->x, (int) heart->y, 12, visEnemiesAtHeart, visEnemyPowerAtHeart);
            if (visEnemiesAtHeart > visEnemiesAtAnchor) {
                anchorX = heart->x;
                anchorY = heart->y;
                // v30.0 Wave E5-7 (BUG-S4-04): Keep chkX/chkY synced with relocated anchor!
                chkX = anchorX;
                chkY = anchorY;
                hasThreatAnchor = true;
                offensiveCtaSync = false;
                relocatedToOwnHeart = true;
                visEnemiesAtAnchor = visEnemiesAtHeart;
                visEnemyPowerAtAnchor = visEnemyPowerAtHeart;
            } else if ((visEnemiesAtAnchor == 0 ? fightingCount >= 2 : fightingCount >= 5)
                       && fightAnchorX > 0 && fightAnchorY > 0) {
                int newEn = 0, newPwr = 0;
                scanEnemiesAround((int) fightAnchorX, (int) fightAnchorY, 8, newEn, newPwr);
                if (newEn > visEnemiesAtAnchor) {
                    anchorX = fightAnchorX;
                    anchorY = fightAnchorY;
                    chkX = anchorX;
                    chkY = anchorY;
                    hasThreatAnchor = true;
                    visEnemiesAtAnchor = newEn;
                    visEnemyPowerAtAnchor = newPwr;
                }
            }
        }
        if (fightingCount == 0 && visEnemiesAtAnchor == 0 && !hasReachableEnemyRoomNear
            && !hasReachableEnemyHeartNear && !siegeDoorBreachReady) {
            if (shouldLogThrottled(tactics->hornySkipLogged, tactics->lastHornySkipLogTick, tick, 300u)) {
                aiLog("[smart_ai] summon-horny skip: player=%d tick=%u reason=no-visible-enemies "
                      "maxThreat=%d siegeAlarm=%d",
                      cp->cplayer->f0_tagId, tick, maxThreat, (int) siegeAlarm);
            }
            return tendancySpeedLeft;
        }
    }

    int minThreat = summonHornyMinThreat();
    int ownNearHornyAnchor = countOwnCombatNearTile(cp, (int) chkX, (int) chkY, 14);
    bool ownArmyCommitted = (fightingCount >= 3 || ownNearHornyAnchor >= 4);
    // v29.0 A6-12 + A9-6 + A16-22 (Horny Overcap & Anti-Empty-Summon Gate):
    // Require real enemy mass OR direct enemy Heart/locked-door breach, AND local army commitment outside Heart defense!
    bool overcapHornyReady = (cp->cplayer->mana >= 175000
                              && ((visEnemiesAtAnchor >= 2 && ownArmyCommitted)
                                  || hasReachableEnemyHeartNear
                                  || realLockedDoorBreach
                                  || (hasReachableEnemyRoomNear && ownNearHornyAnchor >= 5)));
    bool highValueAnchorClash = overcapHornyReady
                                || (visEnemiesAtAnchor >= 4 && (ownArmyCommitted || tactics->situation.heartInDanger))
                                || (visEnemiesAtAnchor >= 3 && visEnemyPowerAtAnchor >= 4500 && (ownArmyCommitted || tactics->situation.heartInDanger))
                                || (visEnemiesAtAnchor >= 2 && fightingCount >= 3
                                    && visEnemyPowerAtAnchor >= 3500 && maxThreat >= 1200)
                                || hasReachableEnemyHeartNear
                                || siegeDoorBreachReady;
    bool fightSatisfiesThreshold = highValueAnchorClash
                                   || (siegeAlarm && (visEnemiesAtAnchor >= 3
                                                      || std::strcmp(tactics->siegeAlarmReason, "heart-damaged") == 0));
    if (!tactics->situation.heartInDanger && !highValueAnchorClash) {
        fightSatisfiesThreshold = false;
        maxThreat = 0;  // Never waste 100k mana on an empty bridgehead or 1 straggler outside siege!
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
    // v22.9 + v29.0 A16-23: Stepped mana floor so Horny ALWAYS has post-cast work mana!
    // Offensive: spellCost + 30k (130k, clamped by maxMana-5k) | Defense: spellCost + 15k (115k)
    // True Heart Crisis (Heart < 90% HP or >=4 enemies at Heart): spellCost + 5k (105k).
    // v30.0 Wave E16-P0-1: Real Dungeon Heart Crystal HP% SSOT (CObject typeId == 0x0D)!
    int ownHeartHpPctH = computeOwnHeartHpPercent(cp, *tactics);
    // v22.9 + v29.0 A16-23 + v31.0 Wave E12-4: Unified effHornyMin = min(160k, max(115k, maxMana-10k))
    // guarantees 40k-60k post-summon work mana (cutting self-dismiss 40-49% -> <= 10%), while preserving
    // the heartInDanger / trueHeartCrisis emergency exception (>= 105k)!
    bool emergencyHorny = (siegeAlarm || tactics->situation.heartInDanger);
    bool trueHeartCrisis = (ownHeartHpPctH < 90 || visEnemiesAtHeart >= 4
                            || (tactics->situation.heartInDanger && visEnemiesAtAnchor >= 5));
    int effHornyMin = computeEffHornyMinMana(cp->cplayer);
    int maxWorkFloor = std::max(spellCost + 5000, cp->cplayer->maxMana - 5000);
    int requiredMana = trueHeartCrisis
                       ? (spellCost + 5000)
                       : (emergencyHorny
                          ? std::min(spellCost + 15000, maxWorkFloor)
                          : std::min(std::max({effHornyMin,
                                               summonHornyMinMana(),
                                               smartManaArbitrage() ? arbReserve : 0}),
                                     maxWorkFloor));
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
    int bestHornyBfs = 0;

    // v30.0 Wave E17-5: Build 1 bounded local BFS (maxDist = 10) from visible enemy cluster tiles (or door anchor
    // on siegeDoorBreachReady) and HARD-REQUIRE bfsDist(tx, ty -> cluster) <= 6 (<= 8 on heartInDanger/door breach)!
    // Never waste 100,000 mana summoning Horny behind Impenetrable Rock for a 51-tile walk!
    int hornySeedX[24] = {};
    int hornySeedY[24] = {};
    int hornySeedCnt = 0;
    for (int i = 0; i < visEnPtCnt && hornySeedCnt < 20; ++i) {
        if (std::max(std::abs(visEnPts[i].x - (int) anchorX), std::abs(visEnPts[i].y - (int) anchorY)) <= 8) {
            hornySeedX[hornySeedCnt] = visEnPts[i].x;
            hornySeedY[hornySeedCnt] = visEnPts[i].y;
            ++hornySeedCnt;
        }
    }
    if (hornySeedCnt == 0 && (siegeDoorBreachReady || tactics->situation.heartInDanger)) {
        hornySeedX[0] = (int) anchorX;
        hornySeedY[0] = (int) anchorY;
        hornySeedCnt = 1;
    }
    int hornyBfsW = 0, hornyBfsH = 0;
    if (hornySeedCnt > 0) {
        computeFairLocalWalkBfs(cp, *tactics, hVis, hVisW, hVisH,
                                hornySeedX, hornySeedY, hornySeedCnt, 10, hornyBfsW, hornyBfsH);
    }
    const bool haveHornyBfs = (hornySeedCnt > 0 && hornyBfsW > 0 && hornyBfsH > 0
                               && (int) tactics->navCostScratch.size() >= hornyBfsW * hornyBfsH);
    const int maxHornyBfs = (tactics->situation.heartInDanger || siegeDoorBreachReady) ? 8 : 6;

    // v29.0 Stage 1 (#10) + v30.0 Wave E17-5: Prefer open corridor axis / adjacent-to-door tiles over dead-end
    // wall corners AND strictly enforce fair BFS walkDist <= maxHornyBfs (6 normal / 8 Heart or Door breach)!
    auto searchRing = [&](uint16_t cx, uint16_t cy, int minR, int maxR) -> bool {
        if (!haveHornyBfs) return false;
        bool foundLocal = false;
        int bestCandScore = INT32_MIN;
        for (int r = minR; r <= maxR; ++r) {
            for (int dy = -r; dy <= r; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                    int tx = (int) cx + dx;
                    int ty = (int) cy + dy;
                    if (tx < 0 || ty < 0 || tx >= hornyBfsW || ty >= hornyBfsH) continue;
                    uint16_t wd = tactics->navCostScratch[ty * hornyBfsW + tx];
                    if (wd == 0xFFFFu || (int) wd > maxHornyBfs) continue;
                    if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                    dk2::Vec3i candidate = {(tx << 12) + 2048, (ty << 12) + 2048, 0};
                    if (!cp->cplayer->sub_4BB8A0(kSpellSummonHorny, (int) (uintptr_t) &candidate, 0)) continue;
                    int openNbrs = 0;
                    bool adjLockedDoor = false;
                    static const int kH4[4][2] = {{1,0},{-1,0},{0,1},{0,-1}};
                    auto isRealDoorAt = [&](int qx, int qy) -> bool {
                        int plGuardS6 = 0;
                        for (uint16_t pT = cp->world->playerList.allocatedList; pT != 0 && plGuardS6 < 32; ++plGuardS6) {
                            auto *pl = (dk2::CPlayer *) getSceneObjectSafe(pT);
                            if (!pl) break;
                            uint16_t nextPT = pl->nextIdx;
                            if (nextPT == pT) break;
                            pT = nextPT;
                            uint16_t dT = (uint16_t) pl->ownedDoor_first;
                            for (int dg = 0; dg < 64 && dT > 0 && dT < 4096u; ++dg) {
                                auto *dr = (dk2::CDoor *) getSceneObjectSafe(dT);
                                if (!dr) break;
                                uint16_t nextD = dr->fC_playerNodeY;
                                if (dr->blueprint == 0 && !dr->v_f28_hasNoHealth()
                                    && (int) (dr->f16_pos.x >> 12) == qx
                                    && (int) (dr->f16_pos.y >> 12) == qy) {
                                    return true;
                                }
                                if (nextD == dT) break;
                                dT = nextD;
                            }
                        }
                        return false;
                    };
                    for (int d = 0; d < 4; ++d) {
                        int nx = tx + kH4[d][0], ny = ty + kH4[d][1];
                        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) nx, (uint32_t) ny)) continue;
                        dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                        if (!nme) continue;
                        // v29.0 A5-4 (#6): Check genuine CDoor (NEVER treat room beds/bookcases/pools as locked doors!)
                        if (nme->sub_454110()) {
                            if ((nme->_roomIdFFF & 0x0FFFu) == 0u && isRealDoorAt(nx, ny)) {
                                adjLockedDoor = true;
                                ++openNbrs;
                            }
                        } else if (isImpWalkableFloorOrBridge(cp->world, nme)) {
                            ++openNbrs;
                        }
                    }
                    int sc = -((int) wd) * 28 - r * 12 + openNbrs * 18 + (adjLockedDoor ? 40 : 0) - (openNbrs <= 1 ? 80 : 0);
                    if (sc > bestCandScore) {
                        bestCandScore = sc;
                        summonPos = candidate;
                        bestHornyBfs = (int) wd;
                        foundLocal = true;
                    }
                }
            }
            if (foundLocal && bestCandScore >= 0) break;
        }
        return foundLocal;
    };

    // v29.0 Stage 0 (#21) + A16-108: Wider searchRing(0..7) around battle anchor; ONLY fall back to own Heart
    // during emergencyHorny or when battle is already within r<=16 of our Heart (never summon Horny at home
    // for a far-away attack and drop an offensive CTA on our own Heart!).
    foundTile = searchRing(anchorX, anchorY, 0, 7);
    bool summonedAtOwnHeartFallback = false;
    if (!foundTile) {
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (heart) {
            int dxH = (int) anchorX - (int) heart->x;
            int dyH = (int) anchorY - (int) heart->y;
            if (emergencyHorny || (dxH * dxH + dyH * dyH) <= 16 * 16) {
                foundTile = searchRing(heart->x, heart->y, 1, 3);
                if (foundTile) summonedAtOwnHeartFallback = true;
            }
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
        ++tactics->hornyCastCount;
    }
    if (castOk) {
        invalidateTickCaches(cp);
        // v26.0 + v27.0 Wave 2 (Horny Spearhead Breach):
        // If Horny is summoned offensively in front of a visible fortified enemy door/choke, let Horny
        // clear the door/traps FIRST — tickSmartBreachOrchestrator dynamically launches army CTA the moment
        // visGrid confirms the door breaks (or at 200t timeout)! Otherwise sync CTA immediately as in v26.0.
        bool spearheadFortified = false;
        if (!tactics->situation.heartInDanger) {
            int sx = (int) (summonPos.x >> 12);
            int sy = (int) (summonPos.y >> 12);
            int visWSh = 0, visHSh = 0;
            const std::vector<uint8_t> &visSh = getFairVisibilityGrid(cp, *tactics, 3, 5, visWSh, visHSh);
            // P0 #4 + v29.0 A16-24: Hold army CTA for Horny Spearhead STRICTLY when a real built enemy Door/Trap
            // is visibly blocking (NEVER pause 180t on an open room or Heart when enable-doors=false!).
            if (!summonedAtOwnHeartFallback && (cp->flags & MCPF_CallToArmsInUse) == 0
                && (realLockedDoorBreach
                    || hasVisibleEnemyDoorOrTrapInBox(cp, visSh, visWSh, visHSh, sx, sy, 6, false))) {
                spearheadFortified = true;
                recordHornySpearheadSummon(*tactics, (uint16_t) sx, (uint16_t) sy, tick);
            }
        }
        if (!spearheadFortified && !summonedAtOwnHeartFallback && !relocatedToOwnHeart && !isPeaceTruceActive(tick)
            && fairCallToArms() && tendancySpeedLeft > 1
            && !tactics->situation.heartInDanger && (cp->flags & MCPF_CallToArmsInUse) == 0
            && cp->cplayer->fun_4BAFA0(kSpellCallToArms) == 3
            && cp->cplayer->sub_4BE390(kSpellCallToArms) == 0
            && cp->cplayer->mana >= 8000) {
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
                tactics->fairCtaStartKills = tactics->situation.killsTotal;
                tactics->ctaOriginLosses = tactics->totalArmyLosses;
                tactics->ctaOriginKills = tactics->situation.killsTotal;
                tactics->fairCtaTargetEnemyIdx = -1;
                tactics->rollingCtaAdvances = 0;
                tactics->fairCtaTargetX = (uint16_t) (summonPos.x >> 12);
                tactics->fairCtaTargetY = (uint16_t) (summonPos.y >> 12);
                tactics->fairCtaOriginX = tactics->fairCtaTargetX;
                tactics->fairCtaOriginY = tactics->fairCtaTargetY;
                tactics->lastMajorAttackTick = tick;
                --tendancySpeedLeft;
            }
        }
        aiLog("[smart_ai] summon-horny: player=%d tick=%u summoned at %d,%d "
              "(anchor=%d,%d maxThreat=%d fighting=%d bfs=%d cost=%d mana=%d->%d) [e17-horny-bfs]",
              cp->cplayer->f0_tagId, tick,
              summonPos.x >> 12, summonPos.y >> 12,
              (int) anchorX, (int) anchorY, maxThreat, fightingCount, bestHornyBfs,
              spellCost, manaBefore, cp->cplayer->mana);
        return (char) std::max(0, (int) tendancySpeedLeft - 1);
    }

    aiLog("[smart_ai] summon-horny failed: player=%d tick=%u fun_4BBD30 returned 0 at %d,%d (mana=%d)",
          cp->cplayer->f0_tagId, tick, summonPos.x >> 12, summonPos.y >> 12, cp->cplayer->mana);
    return tendancySpeedLeft;
}
