//
// Created by DiaLight on 21.08.2024.
//
#include "dk2/MyComputerPlayer.h"

#include <algorithm>
#include <vector>

#include <patches/logging.h>

#include "MyComputerPlayer_drop_condition.h"
#include "computer_player_flags.h"
#include "dk2/CWorld.h"
#include "dk2/entities/CCreature.h"
#include "dk2/entities/CCreatureExtended.h"
#include "dk2/entities/CPlayer.h"
#include "dk2/entities/CRoom.h"
#include "dk2/entities/data/MyCreatureDataObj.h"
#include "dk2/entities/data/MyTerrainDataObj.h"
#include "dk2/entities/player/MyTask.h"
#include "dk2/entities/player/MyTaskStack.h"
#include "dk2/utils/Pos2us.h"
#include "dk2/world/map/MyMapElement.h"
#include "dk2/world/nav/MyNavigationSystem.h"
#include "dk2_functions.h"
#include "dk2_globals.h"
#include "patches/micro_patches.h"
#include "patches/ai_sandbox.h"
#include "patches/smart_ai.h"
#include "room_type.h"

int abs32(int v) {
    return v < 0 ? -v : v;
}

namespace dk2 {

    void updateFlags_finishTask(dk2::MyComputerPlayer *cp) {
        uint32_t flags = cp->flags;

        {  // increment current task
            int cet = currentEventTask_fromFlags(flags);
            cet = (cet + 1) % 3;
            flags = currentEventTask_toFlags(cet) | flags & ~MCPF_CurrentEventTask;
        }

        {  // decrement num tasks
            int noet = numberOfEventTasks_fromFlags(flags);
            noet = noet - 1;
            flags = numberOfEventTasks_toFlags(noet) | flags & ~MCPF_NumberOfEventTasks;
        }

        cp->flags = flags;
    }

    // v29.0 A5-1 (#3): Real Obj6F2550 Lv 2..10 multiplier tables start at +0xE5 (HP), +0x109 (threat), +0x12D (money)
    // (MSVC folded base[level-2] into (base-4)[level] at +0xE1 / +0x105 / +0x129 in DKII-DX.EXE v1.70).
    static_assert(offsetof(dk2::Obj6F2550, healthMultiplier_byLevel) == 0xE1);
    inline int readObj6F2550LevelMult(const dk2::Obj6F2550 *obj, size_t baseOff, int level) {
        if (!obj || level <= 1) return 100;
        const auto *tbl = reinterpret_cast<const int16_t *>(
            reinterpret_cast<const uint8_t *>(obj) + baseOff);
        return (int) tbl[std::clamp(level, 2, 10) - 2];
    }

    uint32_t getMaxHealth(CCreature *i_creature) {
        if (!i_creature || !i_creature->creatureData) return 1u;
        int lvl = (int) i_creature->level;
        uint32_t maxHealth = (lvl <= 1 || !g_pObj6F2550)
                ? i_creature->creatureData->health
                : (uint32_t) ((int64_t) i_creature->creatureData->health
                * readObj6F2550LevelMult(g_pObj6F2550, 0xE5u, lvl)
                / 100);
        return maxHealth > 0u ? maxHealth : 1u;
    }

    uint32_t getDefenceLevel(CCreature *i_creature) {
        if (!i_creature || !i_creature->creatureData) return 0u;
        int lvl = (int) i_creature->level;
        int defenceLevel = (lvl <= 1 || !g_pObj6F2550)
                ? (int) i_creature->creatureData->_threatLevel
                : (int) ((int64_t) i_creature->creatureData->_threatLevel
                * readObj6F2550LevelMult(g_pObj6F2550, 0x109u, lvl)
                / 100);
        return (uint32_t) std::max(0, defenceLevel);
    }

    /**
     * Same tile conditions that drop_condition() uses, but checked for one
     * concrete tile. This lets the role-aware offset reject unsafe tiles
     * without running the original expanding search a second time.
     */
    bool dropTileSafe(dk2::MyComputerPlayer *cp, uint16_t tileX, uint16_t tileY) {
        if (!cp || !cp->world || !cp->cplayer) return false;
        if (!cp->world->v_testCoordsInBounds_509090(tileX, tileY)) return false;
        CWorld *world = cp->world;
        MyMapElement *mapElem = &world->cmap.mapElements[tileX + tileY * world->cmap.width];
        if ((world->cmap.pNavigationSystem->map.mapBuf[
                     tileY * world->cmap.pNavigationSystem->map.width + tileX] & 8) != 0) return false;
        if (mapElem->sub_454110()) return false;
        return (mapElem->_playerIdFFF & 0xFFF) == cp->cplayer->f0_tagId;
    }

    char moveCreaturesToThreat(dk2::MyComputerPlayer *cp, char a2_tendancySpeed) {
        const char origBudget = a2_tendancySpeed;
        if (a2_tendancySpeed > 0 && patch::smart_ai::enabled() && patch::smart_ai::smartBurstWaveDrop()) {
            uint16_t initThreatX = cp->respondToAttack[getCurrentEventTask(cp)].x;
            uint16_t initThreatY = cp->respondToAttack[getCurrentEventTask(cp)].y;
            bool initHeartThreat = patch::smart_ai::isThreatNearHeart(cp, initThreatX, initThreatY);
            int burstBonus = patch::smart_ai::computeBurstDefenseBonus(cp, initThreatX, initThreatY, initHeartThreat);
            if (burstBonus > 0) {
                a2_tendancySpeed = (char) std::min<int>(6, (int) a2_tendancySpeed + burstBonus);
            }
        }
        std::vector<CCreature *> attempted;
        while (a2_tendancySpeed) {
            // v29.0 A15-7 (P0 #4): Early exit BEFORE picking/dropping a defender if threat already reached <= 0!
            if (cp->respondToAttack[getCurrentEventTask(cp)]._threatLevel <= 0) {
                updateFlags_finishTask(cp);
                return std::min(origBudget, a2_tendancySpeed);
            }
            int totalNumberOfOwnedCreatures = cp->cplayer->totalNumberOfOwnedThings[0];
            if (!totalNumberOfOwnedCreatures) {
                updateFlags_finishTask(cp);
                return 0;
            }
            CCreature *i_creature = nullptr;
            bool nearest = patch::smart_ai::enabled() && patch::smart_ai::threatNearest();
            CCreature *bestCreature = nullptr;
            int bestDistanceSq = 0x7FFFFFFF;
            int bestCost = 0x7FFFFFFF;
            int bestQuality = -1;
            CCreature *fallbackCreature = nullptr;
            int fallbackDistanceSq = 0x7FFFFFFF;
            CCreature *lastResortCreature = nullptr;
            int lastResortDistanceSq = 0x7FFFFFFF;
            CCreature *recoveryResortCreature = nullptr;
            int recoveryResortDistanceSq = 0x7FFFFFFF;
            uint16_t threatTileX = cp->respondToAttack[getCurrentEventTask(cp)].x;
            uint16_t threatTileY = cp->respondToAttack[getCurrentEventTask(cp)].y;
            int threatMaxDistance = patch::smart_ai::threatMaxDistance();
            int qualityBand = patch::smart_ai::enabled() ? patch::smart_ai::defenderQualityBand() : 0;
            bool smartScoring = patch::smart_ai::enabled() && patch::smart_ai::smartTargetScoring();
            bool countOnlyOnSuccess = patch::smart_ai::enabled() && patch::smart_ai::countOnlyOnSuccess();
            patch::smart_ai::ThreatScanInfo scan;
            scan.maxDistance = threatMaxDistance;
            scan.qualityBand = qualityBand;
            scan.smartScoring = smartScoring;
            scan.reserveGuard = patch::smart_ai::reservePreserveActive(cp);
            struct DefenderCandidate {
                CCreature *creature;
                int distanceSq;
                int quality;
                int cost;
            };
            std::vector<DefenderCandidate> qualityCandidates;
            bool heartUnderAttack = patch::smart_ai::enabled()
                                    && patch::smart_ai::isThreatNearHeart(cp, threatTileX, threatTileY);
            // v29.0 Stage 0 (#14): Short 50t tile suppression around visible enemy Horned Reaper
            // outside Heart defense so respondToAttack does not churn create -> dismiss every tick!
            if (patch::smart_ai::enabled() && !heartUnderAttack
                && patch::smart_ai::isReaperThreatSuppressed(cp, (int) threatTileX, (int) threatTileY)) {
                int cet = getCurrentEventTask(cp);
                MyRespondToAttack *mrtaSup = &cp->respondToAttack[cet];
                mrtaSup->_threatLevel = 0;
                patch::smart_ai::clearSuppressedThreatSlot(cp, cet);
                updateFlags_finishTask(cp);
                return std::min(origBudget, a2_tendancySpeed);
            }
            int heartHpPctDef = heartUnderAttack ? patch::smart_ai::getDungeonHeartHpPercent(cp) : 100;
            bool criticalDefense = patch::smart_ai::enabled()
                                   && (patch::smart_ai::isSiegeCombatAlarmActive(cp) || heartUnderAttack);
            // v28.0 Phase F9 (#49b): Narrow recoveryResortCreature strictly to near-Heart base defense
            // (heartUnderAttack or <=16 tiles from Heart, NOT global siegeAlarmActive at 26 tiles!).
            dk2::Pos2us *heartPtrDef = (cp && cp->cplayer) ? cp->cplayer->getDungeonHeartPosition() : nullptr;
            int dThreatHeartSq = heartPtrDef
                ? (((int) threatTileX - (int) heartPtrDef->x) * ((int) threatTileX - (int) heartPtrDef->x)
                   + ((int) threatTileY - (int) heartPtrDef->y) * ((int) threatTileY - (int) heartPtrDef->y))
                : INT32_MAX;
            bool nearHeartBaseDefense = heartUnderAttack || (heartPtrDef && dThreatHeartSq <= 16 * 16);
            // v26.0 Wave 4H-A (#72): Expand defender pickup radius from 20 -> 36 during critical base/Heart
            // defense so healthy defenders across the dungeon aren't rejected as tooFar!
            if (criticalDefense && threatMaxDistance > 0 && threatMaxDistance < 36) {
                threatMaxDistance = 36;
                scan.maxDistance = 36;
            }
            bool allowPitPull = patch::smart_ai::enabled()
                                && (patch::smart_ai::smartArenaTactics() || heartUnderAttack);
            bool hasPrimaryTanksDef = patch::smart_ai::enabled()
                                      && patch::smart_ai::hasHealthyPrimaryMeleeTank(cp);
            for(
                    i_creature = (CCreature *) sceneObjects[cp->cplayer->ownedCreature_first];
                    i_creature;
                    i_creature = (CCreature *) sceneObjects[i_creature->fC_playerNodeY]) {
                if (countOnlyOnSuccess
                    && std::find(attempted.begin(), attempted.end(), i_creature) != attempted.end()) continue;
                uint32_t dataFlags = i_creature->creatureData->flags;
                if ((dataFlags & 1) != 0) continue;
                if ((dataFlags & 0x4000) != 0) continue;
                if (i_creature->fun_4888C0_checkState()) continue;
                if (!i_creature->fun_45A6D0(0)) continue;
                int hardHpDiv = heartUnderAttack ? 8 : 4;
                if (i_creature->f3C_health <= (int) (getMaxHealth(i_creature) / hardHpDiv)) continue;
                bool inPit = allowPitPull && patch::smart_ai::isCreatureInCombatPit(i_creature)
                             && i_creature->_belongsTo(cp->cplayer->f0_tagId);
                char v25 = g_stateEntries[i_creature->cstate.currentStateId].f16;
                if (!inPit && (v25 == 7 || v25 == 3)) continue;
                // v30.0 Wave E14-2c + E16d-2: Calibrated defender HP floor (13% at Heart<35%, 50% on critical/Heart defense,
                // 55% normal) — keeps 15-20% margin above pull-out <=35% while eliminating defender starvation!
                if (patch::smart_ai::enabled()) {
                    int minDefHpPct = (heartUnderAttack && heartHpPctDef < 35) ? 13
                                      : ((criticalDefense || heartUnderAttack) ? 50 : 55);
                    if ((int64_t) i_creature->f3C_health * 100 <= (int64_t) getMaxHealth(i_creature) * minDefHpPct) continue;
                } else {
                    int hpFloorDiv = heartUnderAttack ? 8 : (criticalDefense ? 3 : 2);
                    if (i_creature->f3C_health <= (int) (getMaxHealth(i_creature) / hpFloorDiv)) continue;
                }
                if (!inPit && i_creature->cstate.fun_478050() == 22) continue;
                if (cp->cplayer->hasThingInHand(i_creature->f0_tagId)) continue;
                if (i_creature->cstate.currentStateId == 76) continue;
                if (i_creature->fun_48F350()) continue;
                if ((i_creature->creatureData->flags & 1) != 0) continue;  // IsWorker
                if(patch::blocking_response_to_threat_fix::enabled) {
//                    if ((i_creature->creatureData->flags & 2) == 0) continue;  // !CanBePickedUp
#if UseExtendedCreature
                    if(((dk2ex::CCreatureExtended *) i_creature)->decrementDropSelectPenalty(totalNumberOfOwnedCreatures)) continue;
#endif
                }
                if (nearest) {
                    ++scan.considered;
                    int distanceSq = patch::smart_ai::distanceToThreatSq(i_creature, threatTileX, threatTileY);
                    // v29.0 A15-1 (P0 #20): Never self-stun fighters already on the frontline (walk-aware for walls!).
                    if (patch::smart_ai::isAlreadyOnThreatFrontline(cp, i_creature, threatTileX, threatTileY, distanceSq)) {
                        continue;
                    }
                    // Full mobilization on Dungeon Heart attack: never withhold reserves,
                    // garrison, recovery units or distant fighters while the Heart is threatened.
                    if (!heartUnderAttack && patch::smart_ai::shouldHoldReserve(cp, i_creature, threatTileX, threatTileY)) {
                        ++scan.reserveHeld;
                        if (distanceSq < lastResortDistanceSq) {
                            lastResortDistanceSq = distanceSq;
                            lastResortCreature = i_creature;
                        }
                        continue;
                    }
                    // v28.0 Phase F8 (#30) + v29.0 A4-1 + v30.0 Wave E14-1/E14-3d/E14-4c:
                    // Always respect unified Slap-Drop shield (bypassed <35% Heart HP or <=22% HP).
                    // Outside Heart attack respect full micro/arena(45u)/researcher guard;
                    // DURING Heart attack respect fresh 45t combatMicroCooldowns globally while Heart >= 35%
                    // (protects fresh kite-back beyond dHeart<=7!), narrowing to dHeart<=7 only under <35% collapse!
                    if (patch::smart_ai::isSlapDropProtected(cp, i_creature, heartHpPctDef)) {
                        continue;
                    }
                    if (!heartUnderAttack) {
                        if (patch::smart_ai::shouldSkipRecentlyMicroMoved(cp, i_creature)) {
                            continue;
                        }
                    } else if (patch::smart_ai::isFreshCombatMicroDropLock(cp, i_creature, 45u)) {
                        if (heartHpPctDef >= 35) {
                            continue;
                        }
                        Pos2us *hPosLock = cp->cplayer ? cp->cplayer->getDungeonHeartPosition() : nullptr;
                        if (hPosLock) {
                            int cxL = (int) (i_creature->f16_pos.x >> 12);
                            int cyL = (int) (i_creature->f16_pos.y >> 12);
                            if (std::max(std::abs(cxL - (int) hPosLock->x), std::abs(cyL - (int) hPosLock->y)) <= 7) {
                                continue;
                            }
                        }
                    }
                    // v28.0 Phase F11 (#54) + v29.0 A15-3 (P0 #1): While Heart HP >= 35%, NEVER throw half-dead
                    // (<=30% HP) or freshly pulled-out <=35% HP fighters straight back into drop-stun death via
                    // lastResortCreature (kills 6-35t pull-out -> held-back fallback suicide loop!).
                    if (heartUnderAttack && heartHpPctDef >= 35) {
                        int curHpPctDef = patch::smart_ai::creatureHealthPercent(i_creature);
                        if (curHpPctDef <= 30
                            || (curHpPctDef <= 35 && patch::smart_ai::isRecentlyPulledOutWounded(cp, i_creature))) {
                            ++scan.recoveryHeld;
                            continue;
                        }
                    }
                    if (!heartUnderAttack && patch::smart_ai::shouldHoldWoundedRecovery(cp, i_creature)) {
                        ++scan.recoveryHeld;
                        // v23.4 + F8 (#30): Only collect recoveryResortCreature during critical base/Heart defense
                        // (never bounce anti-bait-pulled fighters back onto distant skirmishes!).
                        if (nearHeartBaseDefense && patch::smart_ai::creatureHealthPercent(i_creature) > 65
                            && distanceSq < recoveryResortDistanceSq) {
                            recoveryResortDistanceSq = distanceSq;
                            recoveryResortCreature = i_creature;
                        }
                        continue;
                    }
                    bool garrisonSkip = !heartUnderAttack
                                        && patch::smart_ai::shouldGarrisonSkip(cp, i_creature, threatTileX, threatTileY);
                    if (garrisonSkip) {
                        ++scan.garrisonReserved;
                        // Explicit last resort: keep the closest reservist in case
                        // nobody else can be sent to the threat at all.
                        if (distanceSq < lastResortDistanceSq) {
                            lastResortDistanceSq = distanceSq;
                            lastResortCreature = i_creature;
                        }
                        continue;
                    }
                    // v30.0 Wave E14-6 + E15-P1-1 (BUG-S1-01): Protect fragile Lv1-3 Dark Mistress (typeId == 4)
                    // STRICTLY BEFORE fallbackCreature so rejected 67-79% Lv1 Mistresses never overwrite fallback!
                    if (hasPrimaryTanksDef && i_creature->typeId == 4u && i_creature->level <= 3
                        && (!heartUnderAttack || heartHpPctDef >= 35)
                        && patch::smart_ai::creatureHealthPercent(i_creature) < 80) {
                        patch::smart_ai::noteE14MistressGuard(cp, i_creature, "defender-hp80");
                        continue;
                    }
                    // the distance fallback still respects the garrison reserve
                    if (distanceSq < fallbackDistanceSq) {
                        fallbackDistanceSq = distanceSq;
                        fallbackCreature = i_creature;
                    }
                    if (!heartUnderAttack && threatMaxDistance > 0 && distanceSq > threatMaxDistance * threatMaxDistance) {
                        ++scan.tooFar;
                        continue;
                    }
                    int quality = patch::smart_ai::creatureCombatScore(i_creature);
                    int cost = smartScoring
                               ? patch::smart_ai::targetScoringCost(i_creature, distanceSq)
                               : distanceSq;
                    DefenderCandidate candidate = {i_creature, distanceSq, quality, cost};
                    qualityCandidates.push_back(candidate);
                    if (smartScoring) {
                        if (cost < bestCost
                            || (cost == bestCost
                                && (quality > bestQuality
                                    || (quality == bestQuality && distanceSq < bestDistanceSq)))) {
                            bestCost = cost;
                            bestDistanceSq = distanceSq;
                            bestQuality = quality;
                            bestCreature = i_creature;
                        }
                    } else if (distanceSq < bestDistanceSq
                               || (qualityBand > 0 && distanceSq == bestDistanceSq && quality > bestQuality)) {
                        bestDistanceSq = distanceSq;
                        bestQuality = quality;
                        bestCreature = i_creature;
                    }
                    continue;
                }
                break;  // creature to drop found
            }
            bool lastResort = false;
            bool distanceFallback = false;
            bool recoveryFallback = false;
            bool qualityBandUsed = false;
            if (nearest) {
                i_creature = bestCreature;
                if (i_creature && qualityBand > 0 && !qualityCandidates.empty()) {
                    int closest = smartScoring ? qualityCandidates[0].cost
                                               : qualityCandidates[0].distanceSq;
                    for (const DefenderCandidate &candidate : qualityCandidates) {
                        int metric = smartScoring ? candidate.cost : candidate.distanceSq;
                        if (metric < closest) closest = metric;
                    }
                    int bandSq = qualityBand * qualityBand;
                    int bestMetric = smartScoring ? bestCost : bestDistanceSq;
                    bestQuality = -1;
                    for (const DefenderCandidate &candidate : qualityCandidates) {
                        int metric = smartScoring ? candidate.cost : candidate.distanceSq;
                        if (metric - closest > bandSq) continue;
                        if (candidate.quality > bestQuality
                            || (candidate.quality == bestQuality
                                && metric < bestMetric)) {
                            bestQuality = candidate.quality;
                            bestMetric = metric;
                            bestDistanceSq = candidate.distanceSq;
                            i_creature = candidate.creature;
                            qualityBandUsed = true;
                        }
                    }
                    if (smartScoring) bestCost = bestMetric;
                }
                if (!i_creature) {
                    i_creature = fallbackCreature;
                    bestDistanceSq = fallbackDistanceSq;
                    distanceFallback = i_creature && threatMaxDistance > 0;
                }
                if (!i_creature) {
                    i_creature = lastResortCreature;
                    bestDistanceSq = lastResortDistanceSq;
                    lastResort = i_creature != nullptr;
                }
                if (!i_creature && nearHeartBaseDefense) {
                    i_creature = recoveryResortCreature;
                    bestDistanceSq = recoveryResortDistanceSq;
                    recoveryFallback = (i_creature != nullptr);
                }
                patch::smart_ai::logReserveHold(cp, scan);
                if (i_creature) {
                    scan.qualityBandUsed = qualityBandUsed;
                    if (qualityBandUsed) {
                        patch::log::dbg("[smart_ai] quality band %d selected creature tag %d",
                                        qualityBand, i_creature->f0_tagId);
                    }
                    patch::smart_ai::logThreatChoice(cp, i_creature, bestDistanceSq, scan,
                                                     distanceFallback, lastResort,
                                                     recoveryFallback);
                } else {
                    patch::smart_ai::logNoSuitableDefender(cp, threatTileX, threatTileY, scan);
                }
            }
            --a2_tendancySpeed;
            if (!i_creature) {
                MyRespondToAttack *mrta = &cp->respondToAttack[getCurrentEventTask(cp)];
                // patch::log::dbg("nothing to drop thr=%d", mrta->_threatLevel);
                updateFlags_finishTask(cp);
                return 0;
            }
            if (i_creature->_belongsTo(cp->cplayer->f0_tagId)) {
                dk2::Vec3i dropLoc = {0, 0, 0};
                {
                    MyRespondToAttack *mrta = &cp->respondToAttack[getCurrentEventTask(cp)];
                    dropLoc.x = (mrta->x << 12) + 2048;
                    dropLoc.y = (mrta->y << 12) + 2048;
                    dropLoc.z = 0;
                }

                bool doMove = false;
                bool moved = false;
                uint16_t playerTagId = cp->world->v_getMapElem_2(&dropLoc)->_playerIdFFF & 0xFFF;

                if(patch::response_to_threat_fix::enabled) {
                    // I think it is dk2 devs mistake due to carelessness
                    // v1.5.1 does not have it
                    if (playerTagId == cp->cplayer->f0_tagId) {
                        doMove = drop_condition(cp, dropLoc);
                    } else if (patch::smart_ai::enabled() && patch::smart_ai::smartWaveDefense()) {
                        // v13.6: If the threat marker lies just outside AI territory (e.g., an enemy
                        // attacking a border wall or door), snap to the nearest legal owned drop tile.
                        uint16_t snapX = 0, snapY = 0;
                        if (patch::smart_ai::findNearestSafeOwnDropTile(
                                cp, i_creature, threatTileX, threatTileY, 3, snapX, snapY)) {
                            dropLoc.x = ((int) snapX << 12) + 2048;
                            dropLoc.y = ((int) snapY << 12) + 2048;
                            dropLoc.z = 0;
                            doMove = true;
                        }
                    }
                } else {
                    if (playerTagId != cp->cplayer->f0_tagId) {
                        doMove = drop_condition(cp, dropLoc);
                    }
                }
                if (doMove) {
                    // drop_condition() already resolved a safe tile and may
                    // have moved the threat marker to a neighbouring tile.
                    dk2::Vec3i safeDropLoc = dropLoc;
                    uint16_t roleBaseX = (uint16_t) (safeDropLoc.x >> 12);
                    uint16_t roleBaseY = (uint16_t) (safeDropLoc.y >> 12);
                    uint16_t roleDropX = roleBaseX;
                    uint16_t roleDropY = roleBaseY;
                    bool roleAdjusted = false;
                    bool roleFallback = false;

                    if (patch::smart_ai::enabled()
                        && (patch::smart_ai::smartTacticalDrop() || patch::smart_ai::roleAwareDrop())) {
                        patch::smart_ai::DropPosition roleCandidates[6];
                        int roleCount = patch::smart_ai::smartTacticalDrop()
                                        ? patch::smart_ai::computeTacticalDropPositions(
                                                cp, i_creature, roleBaseX, roleBaseY, roleCandidates, 6)
                                        : patch::smart_ai::computeRoleDropPositions(
                                                i_creature, roleBaseX, roleBaseY, roleCandidates, 3);
                        for (int roleIdx = 0; roleIdx < roleCount; ++roleIdx) {
                            if (!dropTileSafe(cp, roleCandidates[roleIdx].x, roleCandidates[roleIdx].y)) continue;
                            dropLoc.x = ((int) roleCandidates[roleIdx].x << 12) + 2048;
                            dropLoc.y = ((int) roleCandidates[roleIdx].y << 12) + 2048;
                            dropLoc.z = 0;
                            roleDropX = roleCandidates[roleIdx].x;
                            roleDropY = roleCandidates[roleIdx].y;
                            roleAdjusted = (roleDropX != roleBaseX || roleDropY != roleBaseY);
                            break;
                        }
                        // No safe offset tile: keep the original safe tile.
                        if (!roleAdjusted && roleCount > 0 && (roleDropX == roleBaseX && roleDropY == roleBaseY)) {
                            roleFallback = true;
                        }
                    }

                    // v28.0 Phase F11 (#55) + v29.0 Stage 0 (#14) + v30.0 Wave E14-3b (SSOT Reaper radius r = 4):
                    // Never drop lone defenders within r <= 4 of a visible invulnerable Horned Reaper outside Heart
                    // defense (matches reaperDanger radius in smart_ai_micro.cpp -> kills defender->reaper-evac!).
                    if (patch::smart_ai::enabled() && !heartUnderAttack
                        && patch::smart_ai::isVisibleEnemyReaperNearTile(cp, (int) roleDropX, (int) roleDropY, 4)) {
                        int cet = getCurrentEventTask(cp);
                        patch::smart_ai::noteReaperThreatSuppressed(cp, (int) threatTileX, (int) threatTileY, cet);
                        MyRespondToAttack *mrtaReap = &cp->respondToAttack[cet];
                        mrtaReap->_threatLevel = 0;
                        updateFlags_finishTask(cp);
                        return std::min(origBudget, (char) (a2_tendancySpeed + 1));
                    }

                    uint16_t origCreatureX = (uint16_t) (i_creature->f16_pos.x >> 12);
                    uint16_t origCreatureY = (uint16_t) (i_creature->f16_pos.y >> 12);
                    cp->cplayer->fun_4BFBD0(i_creature);
                    cp->cplayer->takeThingInHand(i_creature->f0_tagId);
                    if (cp->cplayer->hasThingInHand(i_creature->f0_tagId)) {
                        dropLoc.x += 256;
                        dropLoc.y += 256;
                        uint16_t v74_direction = 0;
                        cp->cplayer->dropThingFromHand(&dropLoc, &v74_direction);
                        moved = !cp->cplayer->hasThingInHand(i_creature->f0_tagId);
                        if (!moved && roleAdjusted) {
                            // The offset tile became invalid at drop time:
                            // retry the tile that drop_condition() approved.
                            dropLoc = safeDropLoc;
                            dropLoc.x += 256;
                            dropLoc.y += 256;
                            uint16_t fallbackDirection = 0;
                            cp->cplayer->dropThingFromHand(&dropLoc, &fallbackDirection);
                            moved = !cp->cplayer->hasThingInHand(i_creature->f0_tagId);
                            if (moved) {
                                roleFallback = true;
                                roleDropX = roleBaseX;
                                roleDropY = roleBaseY;
                            } else {
                                // Both the offset and the original tile
                                // failed; surface it as a fallback failure.
                                roleFallback = true;
                            }
                        }
                        if (!moved && cp->cplayer->hasThingInHand(i_creature->f0_tagId)) {
                            patch::smart_ai::restoreCreatureFromHand(
                                    cp, i_creature, origCreatureX, origCreatureY, "threat-drop-fail");
                        }
                    }
                    patch::smart_ai::logRoleDrop(cp, i_creature, roleBaseX, roleBaseY,
                                                 roleDropX, roleDropY,
                                                 roleAdjusted && moved && !roleFallback,
                                                 roleFallback);
                }
                MyRespondToAttack *mrta = &cp->respondToAttack[getCurrentEventTask(cp)];
                // patch::log::dbg("drop id=%d thr=%d def=%d dfl=%08X at %d,%d", i_creature->f0_tagId,
                //        mrta->_threatLevel,
                //        getDefenceLevel(i_creature),
                //        i_creature->creatureData->flags,
                //        i_creature->f16_pos.x >> 12,
                //        i_creature->f16_pos.y >> 12
                // );
                if (!countOnlyOnSuccess || moved) {
                    if (moved) {
                        patch::smart_ai::noteDefenderDropped(cp, i_creature);
                    }
                    int threatBefore = mrta->_threatLevel;
                    mrta->_threatLevel -= getDefenceLevel(i_creature);
                    if (countOnlyOnSuccess) {
                        patch::smart_ai::logDefenderMoved(i_creature, true,
                                                          threatBefore, mrta->_threatLevel);
                    }
                } else {
                    // do not retry the same creature during this tick
                    patch::smart_ai::logDefenderMoved(i_creature, false,
                                                      mrta->_threatLevel, mrta->_threatLevel);
                    attempted.push_back(i_creature);
                }
            } else {
                if(patch::blocking_response_to_threat_fix::enabled) {
#if UseExtendedCreature
                    ((dk2ex::CCreatureExtended *) i_creature)->setDropSelectPenalty(totalNumberOfOwnedCreatures);
#endif
                }
                MyRespondToAttack *mrta = &cp->respondToAttack[getCurrentEventTask(cp)];
                // patch::log::dbg("!drop id=%d thr=%d def=%d dfl=%08X at %d,%d tnooc=%d", i_creature->f0_tagId,
                //        mrta->_threatLevel,
                //        getDefenceLevel(i_creature),
                //        i_creature->creatureData->flags,
                //        i_creature->f16_pos.x >> 12,
                //        i_creature->f16_pos.y >> 12,
                //        totalNumberOfOwnedCreatures
                // );
            }
            MyRespondToAttack *mrta = &cp->respondToAttack[getCurrentEventTask(cp)];
            if (mrta->_threatLevel <= 0) {
                mrta->_threatLevel = 0;
                updateFlags_finishTask(cp);
                return 0;
            }
        }
        return 0;
    }
    void moveCreaturesBack(dk2::MyComputerPlayer *cp, char a2_tendancySpeed) {
        bool countOnlyOnSuccess = patch::smart_ai::enabled() && patch::smart_ai::countOnlyOnSuccess();
        int radius = patch::smart_ai::enabled() ? patch::smart_ai::retreatRadius() : 5;
        int woundedThreshold = patch::smart_ai::enabled() ? patch::smart_ai::woundedRetreatThreshold() : 0;
        int woundedEvacHp = patch::smart_ai::enabled() && patch::smart_ai::woundedEvacToLair()
                            ? patch::smart_ai::woundedHpPercent() : 0;
        int effectiveWoundedThreshold = std::max(woundedThreshold, woundedEvacHp);
        std::vector<CCreature *> attempted;
        while (a2_tendancySpeed) {
            if (!cp->cplayer->totalNumberOfOwnedThings[0]) {
                updateFlags_finishTask(cp);
                return;
            }
            CCreature *i_creature = nullptr;
            CCreature *firstEligible = nullptr;
            CCreature *woundedBest = nullptr;
            int woundedBestHp = 101;
            int woundedBestLevel = -1;
            int inRadiusCount = 0;
            for (i_creature = (CCreature *) sceneObjects[cp->cplayer->ownedCreature_first];
                 i_creature;
                 i_creature = (CCreature *) sceneObjects[i_creature->fC_playerNodeY]) {
                if (countOnlyOnSuccess
                    && std::find(attempted.begin(), attempted.end(), i_creature) != attempted.end()) {
                    continue;
                }
                MyRespondToAttack *mrta = &cp->respondToAttack[getCurrentEventTask(cp)];
                int locY = (mrta->y << 12) + 2048;
                int locX = (mrta->x << 12) + 2048;

                int deltaX = abs32(i_creature->f16_pos.x - locX);
                int deltaY = abs32(i_creature->f16_pos.y - locY);

                int sqrX = (uint64_t) (deltaX * (__int64) deltaX) >> 12;
                int sqrY = (uint64_t) (deltaY * (__int64) deltaY) >> 12;
                // original binary compares against (radius * radius) << 12, see 004FE166
                int sqrR = (radius * radius) << 12;
                bool inRadius = (sqrY + sqrX) < sqrR;

                uint32_t dataFlags = i_creature->creatureData->flags;
                if(!inRadius) continue;
                ++inRadiusCount;
                if((dataFlags & 0x4000) != 0) continue;
                // v30.0 E3-1 (BUG-S1-01): Never evacuate Imps/workers (IsWorker bit 0) to Lair!
                if(patch::smart_ai::enabled() && (dataFlags & 1u) != 0u) continue;
                if(i_creature->fun_4888C0_checkState()) continue;
                if(!(i_creature->lastDroppedCounter > 300u || cp->world->getGameTick() <= 300)) continue;
                if(cp->cplayer->hasThingInHand(i_creature->f0_tagId)) continue;
                if (i_creature->cstate.currentStateId == 76) continue;
                // Skip creatures that cannot be picked up by this player (e.g.
                // dying or standing on enemy/neutral territory) while smart_ai
                // is enabled, so an unpickable wounded creature cannot stall
                // retreating other creatures in radius and spam logRetreatChoice.
                if (patch::smart_ai::enabled() && !i_creature->_belongsTo(cp->cplayer->f0_tagId)) {
                    continue;
                }
                // A creature that is already inside a Lair/Temple is already
                // recovering; leave it alone instead of bouncing it to the heart.
                if (patch::smart_ai::enabled() && patch::smart_ai::woundedEvacToLair()
                    && patch::smart_ai::creatureIsRecovering(i_creature)) {
                    continue;
                }
                // Post-evacuation grace: do not drag the creature back into
                // the retreat/evacuation loop while it is supposed to rest.
                if (patch::smart_ai::enabled()
                    && patch::smart_ai::shouldHoldWoundedRecovery(cp, i_creature)) {
                    continue;
                }

                if (!firstEligible) firstEligible = i_creature;
                if (effectiveWoundedThreshold > 0) {
                    int healthPercent = patch::smart_ai::creatureHealthPercent(i_creature);
                    if (healthPercent <= effectiveWoundedThreshold) {
                        int level = (int) i_creature->level;
                        if (!woundedBest
                            || healthPercent < woundedBestHp
                            || (healthPercent == woundedBestHp && level > woundedBestLevel)) {
                            woundedBest = i_creature;
                            woundedBestHp = healthPercent;
                            woundedBestLevel = level;
                        }
                    }
                    continue;  // scan the full radius to find the most wounded creature
                }
                break;  // found creature to drop
            }
            bool woundedPriority = woundedBest != nullptr;
            if (woundedPriority) {
                i_creature = woundedBest;
            } else if (patch::smart_ai::enabled() && effectiveWoundedThreshold > 0) {
                // v29.0 A16-88 (P0 Healthy-Unit Retreat Vacuum Fix): moveCreaturesBack is ONLY invoked when
                // mrta->_threatLevel < 0 (meaning we already outnumber threats at mrta->x,y!). Never pick up
                // healthy 60-100% HP fighters off enemy territory / enemy Heart (13x full-HP evacuation bug on
                // AI_MireDelta t=8631!) — only evacuate genuinely wounded units, then cleanly zero _threatLevel!
                i_creature = nullptr;
            } else {
                i_creature = firstEligible;
            }
            --a2_tendancySpeed;
            if (!i_creature) {
                MyRespondToAttack *mrta = &cp->respondToAttack[getCurrentEventTask(cp)];
                patch::smart_ai::logRetreatNone(cp, mrta->x, mrta->y, radius, inRadiusCount);
                if (patch::smart_ai::enabled() && effectiveWoundedThreshold > 0 && mrta->_threatLevel < 0) {
                    mrta->_threatLevel = 0;
                }
                updateFlags_finishTask(cp);
                return;
            }
            patch::smart_ai::logRetreatChoice(cp, i_creature, radius, woundedPriority);
            if (i_creature->_belongsTo(cp->cplayer->f0_tagId)) {
                bool moved = false;
                if (patch::smart_ai::shouldEvacuateWounded(cp, i_creature)) {
                    // Try a free Lair/Temple first and let the helper fall
                    // back to the dungeon heart when no recovery room exists
                    // or the room drop fails.
                    patch::smart_ai::WoundedMoveResult evacResult;
                    moved = patch::smart_ai::moveWoundedToRecovery(cp, i_creature, evacResult);
                } else {
                    uint16_t origRetreatX = (uint16_t) (i_creature->f16_pos.x >> 12);
                    uint16_t origRetreatY = (uint16_t) (i_creature->f16_pos.y >> 12);
                    cp->cplayer->fun_4BFBD0(i_creature);
                    cp->cplayer->takeThingInHand(i_creature->f0_tagId);
                    if (cp->cplayer->hasThingInHand(i_creature->f0_tagId)) {
                        Vec3i dropLoc = {0, 0, 0};
                        {
                            Pos2us *dungeonHeartPosition = cp->cplayer->getDungeonHeartPosition();
                            uint16_t snapX = dungeonHeartPosition->x;
                            uint16_t snapY = dungeonHeartPosition->y;
                            // v29.0 A15+-8: Drop onto valid safe floor tile around Heart (kills fair-hand-drops redirects!)
                            if (patch::smart_ai::enabled()) {
                                patch::smart_ai::findNearestSafeOwnDropTile(
                                        cp, i_creature, dungeonHeartPosition->x, dungeonHeartPosition->y, 3, snapX, snapY);
                            }
                            dropLoc.x = (snapX << 12) + 2048;
                            dropLoc.y = (snapY << 12) + 2048;
                            dropLoc.z = 0;
                        }
                        dropLoc.x += 256;
                        dropLoc.y += 256;
                        uint16_t v74_direction = 0;
                        cp->cplayer->dropThingFromHand(&dropLoc, &v74_direction);
                        moved = !cp->cplayer->hasThingInHand(i_creature->f0_tagId);
                        if (!moved && cp->cplayer->hasThingInHand(i_creature->f0_tagId)) {
                            patch::smart_ai::restoreCreatureFromHand(
                                    cp, i_creature, origRetreatX, origRetreatY, "retreat-drop-fail");
                        }
                    }
                }
                MyRespondToAttack *mrta = &cp->respondToAttack[getCurrentEventTask(cp)];
                if (!countOnlyOnSuccess || moved) {
                    int threatBefore = mrta->_threatLevel;
                    mrta->_threatLevel += getDefenceLevel(i_creature);
                    if (countOnlyOnSuccess) {
                        patch::smart_ai::logCreatureRetreated(i_creature, true, threatBefore,
                                                             mrta->_threatLevel, woundedPriority);
                    }
                } else {
                    patch::smart_ai::logCreatureRetreated(i_creature, false, mrta->_threatLevel,
                                                          mrta->_threatLevel, woundedPriority);
                    // Skip this creature for the rest of this tick and try the
                    // next one instead of spending the whole tick on the same
                    // unsuccessful pickup.
                    attempted.push_back(i_creature);
                    continue;
                }
            } else {
                MyRespondToAttack *mrta = &cp->respondToAttack[getCurrentEventTask(cp)];
                // patch::log::dbg("!save thr=%d def=%d", mrta->_threatLevel, getDefenceLevel(i_creature));
            }
            MyRespondToAttack *mrta = &cp->respondToAttack[getCurrentEventTask(cp)];
            if (mrta->_threatLevel >= 0) {
                mrta->_threatLevel = 0;
                updateFlags_finishTask(cp);
                return;
            }
        }
    }
}
char dk2::MyComputerPlayer::tickRespondToAttack(char a2_tendancySpeed) {
#ifndef FLAME_LEGACY_BRAIN_DLL
    if (patch::ai_sandbox::isLegacyBrainPlayer(this->cplayer)) {
        return patch::ai_sandbox::tickLegacyRespondToAttack(this, a2_tendancySpeed);
    }
#endif
    if (this->respondToAttack[getCurrentEventTask(this)]._threatLevel >= 0) {
        if (!a2_tendancySpeed) return 0;
        return moveCreaturesToThreat(this, a2_tendancySpeed);
    }
    moveCreaturesBack(this, a2_tendancySpeed);
    return 0;
}

int dk2::MyComputerPlayer::tick() {
    if (this->cplayer->status == 1 || this->cplayer->status == 3) return 0;
#ifndef FLAME_LEGACY_BRAIN_DLL
    if (patch::ai_sandbox::isLegacyBrainPlayer(this->cplayer)) {
        return patch::ai_sandbox::tickLegacyBrain(this);
    }
#endif
    patch::ai_sandbox::ScopedPlayerEval sandboxEval(this->cplayer);
    patch::smart_ai::TickScope aiTactics(this);
    uint8_t tendancySpeedLeft = this->tendancySpeed;
    this->taskTimeCounter++;
    int taskTimeoutLimit = 1680;
    if (patch::smart_ai::enabled()) {
        int curTask = getTask(this);
        int curRt = (int) (this->currentRoomToBuild & 0x7Fu);
        if ((curTask == 1 || curTask == 2 || curTask == 3)
            && (curRt == CRoom_typeId_unk_2 || curRt == CRoom_typeId_Hatchery
                || curRt == CRoom_typeId_Library || curRt == CRoom_typeId_CombatPit)) {
            taskTimeoutLimit = 720;  // v18.2: Never stall 1,680 ticks building critical Lair/Hatchery/Library/CombatPit!
        }
    }
    if (((this->flags & MCPF_TimesOut) != 0) && this->taskTimeCounter > taskTimeoutLimit) {
        int timedOutTask = getTask(this);
        patch::smart_ai::noteTaskTimeout(this, timedOutTask);
        this->taskTimeCounter = 0;
        this->flags = this->flags & ~MCPF_Task | task_toFlags(0);
        this->flags = this->flags & ~MCPF_NextTask | nextTask_toFlags(0);
    }
    if (this->untagGoldCounter) {
        this->untagGoldCounter--;
        if (this->untagGoldCounter == 0) {
            dk2::MyTask task;
            if (this->cplayer->taskStack->getTaskByListHeadIdx(2u, (char *)&task) ) {
                do {
                    GameAction action;
                    action.data1 = *(DWORD *)&task.positionX;
                    action.data2 = *(DWORD *)&task.positionX;
                    action.data3 = 0;
                    action.actionKind = 41;
                    action.playerTagId = this->cplayer->f0_tagId;
                    CWorld *fA_world = this->world;
                    int tryLevel = 0;
                    int handlerResult = fA_world->callActionHandler(&action);
                    tryLevel = -1;
                    if (handlerResult == 0)
                        this->untagGoldCounter = 1;
                } while (this->cplayer->taskStack->getTaskByIdx(task.id, &task));
            }
        }
    }
    if (this->cannotAttackCounter) this->cannotAttackCounter--;
    if (this->callToArmsCounter) this->callToArmsCounter--;
    {
        uint8_t savedImprisonPct = this->imprisonPercentage;
        bool fairImprison = patch::smart_ai::enabled() && patch::smart_ai::fairImprisonToggle();
        if (fairImprison) {
            this->imprisonPercentage = patch::smart_ai::computeFairImprisonWant(this) ? 100 : 0;
        }
        this->handlePlayerMessages_4FA400();
        if (fairImprison) {
            this->imprisonPercentage = savedImprisonPct;
        }
    }
    patch::smart_ai::sanitizeNextRoomToBuild(this);

    int numberOfEventTasks = getNumberOfEventTasks(this);
    bool ranDefenseEvent = (numberOfEventTasks != 0);
    if (numberOfEventTasks != 0) {
        while (tendancySpeedLeft && getNumberOfEventTasks(this) != 0) {
            int cet = getCurrentEventTask(this);
            uint32_t taskId = this->eventTasks[cet];
            if (taskId != 1) {
                tendancySpeedLeft = 0;
                break;
            }
            tendancySpeedLeft = this->tickRespondToAttack(tendancySpeedLeft);
        }
    }
    if (ranDefenseEvent && tendancySpeedLeft == 0
        && patch::smart_ai::enabled() && patch::smart_ai::smartSiegeDefense()) {
        if (patch::smart_ai::fairCallToArms() && (this->flags & MCPF_CallToArmsInUse) != 0) {
            patch::smart_ai::tickFairCallToArmsMonitor(this);
        }
        if ((this->flagsFFFF & 0x10) != 0) {
            if (patch::smart_ai::smartWaveDefense()) {
                // v13.6: Separate siege combat-magic budget from arena/fortify care budget so
                // emergency Heal or Summon Horny never loses its tick to CombatPit evacuation.
                char spellBudget = 1;
                // v29.0 A4-1 (Tech #1): When Horny is ready & mana >= 100k, run trySummonHorny BEFORE
                // castSmartCombatSpells so Tremor/Inferno never burn the 100k warchest first!
                bool hornyFirstDef = (this->cplayer && this->cplayer->mana >= 100000
                                      && this->cplayer->fun_4BAFA0(5u) == 3
                                      && patch::smart_ai::summonHorny());
                if (hornyFirstDef) {
                    spellBudget = (char) patch::smart_ai::trySummonHorny(this, spellBudget);
                }
                if (spellBudget > 0 && patch::smart_ai::smartSpells()
                    && (patch::smart_ai::hasRealCombat(this)
                        || patch::smart_ai::isSiegeCombatAlarmActive(this))) {
                    spellBudget = (char) patch::smart_ai::castSmartCombatSpells(this, spellBudget);
                }
                if (!hornyFirstDef && spellBudget > 0 && patch::smart_ai::summonHorny()) {
                    spellBudget = (char) patch::smart_ai::trySummonHorny(this, spellBudget);
                }
                char careBudget = 1;
                // v28.0 Phase F3/F5: Guarantee dedicated rescue + prisoner-haul + low-imp combat refill BEFORE
                // tickProCombatUnitMicro eats careBudget=1 -> 0! (All O(1)/interval-gated no-ops when idle.)
                if (patch::smart_ai::unconsciousRescue()) {
                    char rescueSlot = 1;
                    (void) patch::smart_ai::tickUnconsciousRescue(this, rescueSlot);
                }
                if (patch::smart_ai::smartPrisonerHaul()) {
                    char haulSlot = 1;
                    (void) patch::smart_ai::tickSmartPrisonerHaul(this, haulSlot);
                }
                if (patch::smart_ai::dynamicImpControl() && this->cplayer) {
                    uint32_t curImpCntD = this->cplayer->GetNumberOfCreaturesOfType(1u);
                    if ((curImpCntD < 5u && this->cplayer->mana >= 5000)
                        || (curImpCntD < 7u && this->cplayer->mana >= 12000)) {
                        char impSlot = 1;
                        (void) patch::smart_ai::tickDynamicImpControl(this, impSlot);
                    }
                }
                // v29.0 A10-9: Dedicated rear Library scholar slot in protracted 3P/4P combat (90t CD, !heartInDanger)!
                if (patch::smart_ai::smartRoleMicro()) {
                    char libSlotD = 1;
                    (void) patch::smart_ai::tickRearLibraryDuringDistantCombat(this, libSlotD);
                }
                // v28.0 Phase F9 (#48): Active Breach Phase-2 / Horny Spearhead follow-through in defense combat branch
                // (O(1) no-op when !feintActive && !hornySpearheadActive; never starts a new Phase-1 here!).
                {
                    char breachSlotD = 1;
                    (void) patch::smart_ai::tickActiveBreachFollowThrough(this, breachSlotD);
                }
                if (careBudget > 0 && (patch::smart_ai::hasRealCombat(this)
                                       || patch::smart_ai::isSiegeCombatAlarmActive(this))) {
                    careBudget = (char) patch::smart_ai::tickProCombatUnitMicro(this, careBudget);
                }
                if (careBudget > 0 && patch::smart_ai::smartArenaTactics()) {
                    careBudget = (char) patch::smart_ai::tickArenaCare(this, careBudget);
                }
                if (careBudget > 0 && patch::smart_ai::smartRoleMicro()) {
                    careBudget = (char) patch::smart_ai::tickPostCtaHeartEmergencyRecall(this, careBudget);
                }
                if (careBudget > 0 && patch::smart_ai::smartChokepointDefense()) {
                    careBudget = (char) patch::smart_ai::tickFortificationAlerts(this, careBudget);
                }
                if (careBudget > 0 && patch::smart_ai::smartTacticalDoors()) {
                    careBudget = (char) patch::smart_ai::tickSmartTacticalDoors(this, careBudget);
                }
                if (careBudget > 0 && patch::smart_ai::smartEndgameEconomy()
                    && patch::smart_ai::smartResourceManagement()) {
                    careBudget = (char) patch::smart_ai::tickSmartResourceManagement(this, careBudget);
                }
                if (careBudget > 0 && patch::smart_ai::smartRoomPlanning()) {
                    careBudget = (char) patch::smart_ai::tickRearBuildDuringDistantCombat(this, careBudget);
                }
            } else {
                char siegeBudget = 1;
                bool hornyFirstS = (this->cplayer && this->cplayer->mana >= 100000
                                    && this->cplayer->fun_4BAFA0(5u) == 3
                                    && patch::smart_ai::summonHorny());
                if (hornyFirstS) {
                    siegeBudget = (char) patch::smart_ai::trySummonHorny(this, siegeBudget);
                }
                if (siegeBudget > 0 && patch::smart_ai::smartSpells()
                    && (patch::smart_ai::hasRealCombat(this)
                        || patch::smart_ai::isSiegeCombatAlarmActive(this))) {
                    siegeBudget = (char) patch::smart_ai::castSmartCombatSpells(this, siegeBudget);
                }
                if (!hornyFirstS && siegeBudget > 0 && patch::smart_ai::summonHorny()) {
                    siegeBudget = (char) patch::smart_ai::trySummonHorny(this, siegeBudget);
                }
                if (siegeBudget > 0 && patch::smart_ai::smartArenaTactics()) {
                    siegeBudget = (char) patch::smart_ai::tickArenaCare(this, siegeBudget);
                }
                if (siegeBudget > 0 && patch::smart_ai::unconsciousRescue()) {
                    siegeBudget = (char) patch::smart_ai::tickUnconsciousRescue(this, siegeBudget);
                }
                if (siegeBudget > 0 && patch::smart_ai::smartPrisonerHaul()) {
                    siegeBudget = (char) patch::smart_ai::tickSmartPrisonerHaul(this, siegeBudget);
                }
                if (siegeBudget > 0 && patch::smart_ai::smartChokepointDefense()) {
                    siegeBudget = (char) patch::smart_ai::tickFortificationAlerts(this, siegeBudget);
                }
                if (siegeBudget > 0 && patch::smart_ai::smartEndgameEconomy()
                    && patch::smart_ai::smartResourceManagement()) {
                    siegeBudget = (char) patch::smart_ai::tickSmartResourceManagement(this, siegeBudget);
                }
            }
        }
    }
    // v30.0 E2-5 (BUG-S1-02): Top-level O(1)-gated Special activation right after siege block so
    // heart-siege-heal (urg=1000) & heart-siege-mana-refill (urg=920) fire even when ranDefenseEvent
    // exhausted tendancySpeedLeft == 0 or (flagsFFFF & 0x10) == 0, without stealing Horny's slot!
    if (patch::smart_ai::enabled()) {
        char spSlot = (tendancySpeedLeft > 0) ? (char) tendancySpeedLeft : 1;
        char spAfter = (char) patch::smart_ai::tickSmartSpecialActivation(this, spSlot);
        if (tendancySpeedLeft > 0 && spAfter < spSlot) {
            bool preserveHornySlot = (this->cplayer && this->cplayer->mana >= 100000
                                      && this->cplayer->fun_4BAFA0(5u) == 3
                                      && patch::smart_ai::summonHorny());
            int minLeft = preserveHornySlot ? 1 : 0;
            tendancySpeedLeft = (uint8_t) std::max<int>(
                minLeft, (int) tendancySpeedLeft - ((int) spSlot - (int) spAfter));
        }
    }
    if (tendancySpeedLeft) {
        bool fairCta = patch::smart_ai::enabled() && patch::smart_ai::fairCallToArms();
        if (fairCta) {
            // v28.0 Phase F9 (#48) + v29.0 A15-23: Give Breach Orchestrator (Feint/Split-Push/Horny Spearhead)
            // a clean window BEFORE regular tickFairCallToArmsStart consumes the CTA slot!
            {
                char breachSlotO = (char) std::min<int>(3, (int) tendancySpeedLeft);
                char afterBreach = patch::smart_ai::tickSmartBreachOrchestrator(this, breachSlotO);
                int spentB = (int) breachSlotO - (int) afterBreach;
                if (spentB > 0) {
                    tendancySpeedLeft = (uint8_t) std::max(0, (int) tendancySpeedLeft - spentB);
                }
            }
            if (this->playersAttackedFlags || (this->flags & MCPF_CallToArmsInUse) != 0) {
                tendancySpeedLeft = (uint8_t) patch::smart_ai::tickFairCallToArmsStart(
                        this, (char) tendancySpeedLeft);
            }
            if (tendancySpeedLeft) {
                if ((this->flags & MCPF_CallToArmsInUse) != 0) {
                    patch::smart_ai::tickFairCallToArmsMonitor(this);
                }
                tendancySpeedLeft = this->fun_4FF260(tendancySpeedLeft);
            }
        } else {
            if (this->playersAttackedFlags) {
                tendancySpeedLeft = this->fun_4FECE0(tendancySpeedLeft);
            }
            if (tendancySpeedLeft) {
                if ((this->flags & MCPF_CallToArmsInUse) != 0)
                    this->fun_4FEFC0();
                tendancySpeedLeft = this->fun_4FF260(tendancySpeedLeft);
            }
        }
    }

    // v29.0 A16-103 (BIN 0x00500520): Vanilla fun_500520() blindly fires ALL Specials (8, 117..126, 128, 129)
    // the exact tick an Imp drops them in Library, bypassing tickSmartSpecialActivation! Disable when smart_ai is on.
    if (!patch::smart_ai::enabled()) {
        this->fun_500520();
    }
    uint32_t rand64 = randomInt(
            0x64u, &this->world->gameSeed,
            "D:\\Dev\\DK2\\Projects\\Source\\Game\\ComputerPlayer.cpp", 5751);
    if (tendancySpeedLeft) {
        // v29.0 A7-1: Bypass 50% RNG skip in peace for smartArenaTactics (guarded internally by 12t lastArenaScanTick!)
        bool smartArenaPeaceRun = (patch::smart_ai::enabled() && patch::smart_ai::smartArenaTactics()
                                   && !patch::smart_ai::hasRealCombat(this));
        if (rand64 < 0x32 || smartArenaPeaceRun) {
            if (patch::smart_ai::enabled() && patch::smart_ai::smartArenaTactics()) {
                // v30.0 Wave E7-3: For tendancySpeed == 2 in peace (100% of Skirmish AI!), pass full 2 slots into
                // dispatchSmartArenaTraining so its internal softReserveOneSlot allows 0->2 atomic-pair & <4 fast-fill
                // while still keeping 1 macro slot on all other ticks (and on pitCount == 0 / occ >= 4)!
                bool holdOneSlot = patch::smart_ai::smartTickBudget()
                                   && this->tendancySpeed >= 3
                                   && !patch::smart_ai::hasRealCombat(this);
                if (holdOneSlot) {
                    if (tendancySpeedLeft > 1) {
                        char arenaLeft = (char) patch::smart_ai::dispatchSmartArenaTraining(
                                this, (char) (tendancySpeedLeft - 1));
                        tendancySpeedLeft = (uint8_t) std::max(1, (int) arenaLeft + 1);
                    }
                } else {
                    tendancySpeedLeft = (uint8_t) patch::smart_ai::dispatchSmartArenaTraining(
                            this, (char) tendancySpeedLeft);
                }
            } else if (!this->fun_4FAB10()) {
                bool holdTrainForLib = patch::smart_ai::enabled()
                                       && ((patch::smart_ai::smartRoomPlanning() || patch::smart_ai::smartContextualStrategy())
                                           && patch::smart_ai::shouldHoldGoldForLibrary(this)
                                           || patch::smart_ai::isPrePaydayTrainingFreeze(this));
                if (!holdTrainForLib) {
                    tendancySpeedLeft = this->fun_4FF5C0_drop1_1(tendancySpeedLeft);
                }
            }
        }

        uint32_t rand64 = randomInt(
                0x64u, &this->world->gameSeed,
                "D:\\Dev\\DK2\\Projects\\Source\\Game\\ComputerPlayer.cpp", 5759);
        if (rand64 < 0xA && !patch::smart_ai::shouldSuppressVanillaAction(this, 1)) {
            tendancySpeedLeft = this->def_5000A0(tendancySpeedLeft);
        }
        if (tendancySpeedLeft && (this->flagsFFFF & 0x10) != 0) {
            // v29.0 A5-1 (#5): Run trySummonHorny BEFORE combat spells & dynamic imps in offensive/main branch too
            // when Horny is unlocked & mana >= 100k so spells/imps never eat the Horny warchest!
            bool hornyFirstOff = (patch::smart_ai::enabled() && patch::smart_ai::summonHorny()
                                  && this->cplayer && this->cplayer->mana >= 100000
                                  && this->cplayer->fun_4BAFA0(5u) == 3);
            if (hornyFirstOff) {
                tendancySpeedLeft = (uint8_t) patch::smart_ai::trySummonHorny(
                        this, (char) tendancySpeedLeft);
            }
            bool realCombatNow = patch::smart_ai::enabled()
                                 ? patch::smart_ai::hasRealCombat(this)
                                 : ((this->flags & MCPF_FightGoingOn) != 0);
            if (tendancySpeedLeft && realCombatNow) {
                if (patch::smart_ai::enabled() && patch::smart_ai::smartSpells()) {
                    // def_503060 skips its original combat spell selection whenever
                    // randomInt(4) < (flags2 & 7) (0050323F). Force those 3 bits to 7
                    // temporarily so MCPF_FightGoingOn and combat Call-to-Arms still
                    // run natively, then execute our smart combat spell logic.
                    uint32_t savedFlags2 = this->flags2;
                    this->flags2 = (savedFlags2 & ~MCPF2_UseKeeperSpells) | MCPF2_UseKeeperSpells;
                    tendancySpeedLeft = this->def_503060(tendancySpeedLeft);
                    this->flags2 = (this->flags2 & ~MCPF2_UseKeeperSpells)
                                   | (savedFlags2 & MCPF2_UseKeeperSpells);
                    if (tendancySpeedLeft && patch::smart_ai::hasRealCombat(this)) {
                        tendancySpeedLeft = (uint8_t) patch::smart_ai::castSmartCombatSpells(
                                this, (char) tendancySpeedLeft);
                    }
                } else {
                    tendancySpeedLeft = this->def_503060(tendancySpeedLeft);
                }
            } else if (tendancySpeedLeft && patch::smart_ai::enabled() && patch::smart_ai::smartSpells()
                       && patch::smart_ai::smartSiegeDefense()
                       && patch::smart_ai::isSiegeCombatAlarmActive(this)) {
                tendancySpeedLeft = (uint8_t) patch::smart_ai::castSmartCombatSpells(
                        this, (char) tendancySpeedLeft);
            } else if (tendancySpeedLeft && (!patch::smart_ai::enabled() || !patch::smart_ai::dynamicImpControl())) {
                int v15_numberOfImps = this->cplayer->GetNumberOfCreaturesOfType(1u);
                if ( v15_numberOfImps < this->maximumImps ) {
                    if ( this->cplayer->dungeonArea / this->tilesPerImpRatio > v15_numberOfImps ) {
                        bool randBool1 = randomInt(
                                2u, &this->world->gameSeed,
                                "D:\\Dev\\DK2\\Projects\\Source\\Game\\ComputerPlayer.cpp", 5779) != 0;
                        bool randBool2 = randomInt(
                                2u, &this->world->gameSeed,
                                "D:\\Dev\\DK2\\Projects\\Source\\Game\\ComputerPlayer.cpp", 5780) != 0;
                        Pos2us *dhPos = this->cplayer->getDungeonHeartPosition();
                        Vec3i vec = {0, 0, 0};
                        vec.x = ((dhPos->x + (randBool1 ? -2 : 2)) << 12) + 2048;
                        vec.y = ((dhPos->y + (randBool2 ? -2 : 2)) << 12) + 2048;
                        vec.z = 0;
                        if (this->cplayer->fun_4BAFA0(4u) == 3 && this->cplayer->fun_4BBD30(4, &vec, NULL)) {
                            --tendancySpeedLeft;
                        }
                    }
                }
            }
            // v18.5: Run tickDynamicImpControl independently of ongoing distant skirmishes
            // (its internal imp-mana-discipline + mana-arbitrage already guard combat Heal mana;
            // previously being in the `else if` branch starved keepers at 4/22 imps for 15,000+ ticks!).
            if (tendancySpeedLeft && patch::smart_ai::enabled() && patch::smart_ai::dynamicImpControl()) {
                tendancySpeedLeft = (uint8_t) patch::smart_ai::tickDynamicImpControl(
                        this, (char) tendancySpeedLeft);
            }
            if (!hornyFirstOff && tendancySpeedLeft && patch::smart_ai::enabled() && patch::smart_ai::summonHorny()) {
                tendancySpeedLeft = (uint8_t) patch::smart_ai::trySummonHorny(
                        this, (char) tendancySpeedLeft);
            }
            if (tendancySpeedLeft && patch::smart_ai::enabled()) {
                tendancySpeedLeft = (uint8_t) patch::smart_ai::tickSmartBridgeTrap(
                        this, (char) tendancySpeedLeft);
            }
            // v28.0 Phase F6: Guarantee 0xD8 rescue + prisoner-haul + low-imp combat refill in OFFENSIVE
            // combat too (BEFORE tickProCombatUnitMicro eats tendancySpeedLeft -> 0)!
            if (patch::smart_ai::enabled() && patch::smart_ai::unconsciousRescue()) {
                char rescueSlotO = 1;
                (void) patch::smart_ai::tickUnconsciousRescue(this, rescueSlotO);
            }
            if (patch::smart_ai::enabled() && patch::smart_ai::smartPrisonerHaul()) {
                char haulSlotO = 1;
                (void) patch::smart_ai::tickSmartPrisonerHaul(this, haulSlotO);
            }
            if (patch::smart_ai::enabled() && patch::smart_ai::dynamicImpControl() && this->cplayer) {
                uint32_t curImpCntO = this->cplayer->GetNumberOfCreaturesOfType(1u);
                if ((curImpCntO < 5u && this->cplayer->mana >= 5000)
                    || (curImpCntO < 7u && this->cplayer->mana >= 12000)) {
                    char impSlotO = 1;
                    (void) patch::smart_ai::tickDynamicImpControl(this, impSlotO);
                }
            }
            // v29.0 A10-9: Dedicated rear Library scholar slot in offensive/CTA combat too (fixes 90.4% rsch==0)!
            if (patch::smart_ai::enabled() && patch::smart_ai::smartRoleMicro()) {
                char libSlotO = 1;
                (void) patch::smart_ai::tickRearLibraryDuringDistantCombat(this, libSlotO);
            }
            if (tendancySpeedLeft && patch::smart_ai::enabled()
                && (patch::smart_ai::hasRealCombat(this)
                    || patch::smart_ai::isSiegeCombatAlarmActive(this)
                    || (this->flags & MCPF_CallToArmsInUse) != 0)) {
                tendancySpeedLeft = (uint8_t) patch::smart_ai::tickProCombatUnitMicro(
                        this, (char) tendancySpeedLeft);
            }
        }
    }

    if (tendancySpeedLeft && patch::smart_ai::enabled() && patch::smart_ai::stragglerSelfPreserve()) {
        tendancySpeedLeft = (uint8_t) patch::smart_ai::tickStragglerSelfPreserve(
                this, (char) tendancySpeedLeft);
    }
    if (tendancySpeedLeft && patch::smart_ai::enabled() && patch::smart_ai::smartStragglerPunish()) {
        tendancySpeedLeft = (uint8_t) patch::smart_ai::tickStragglerPunish(
                this, (char) tendancySpeedLeft);
    }
    if (tendancySpeedLeft && patch::smart_ai::enabled() && patch::smart_ai::unconsciousRescue()) {
        tendancySpeedLeft = (uint8_t) patch::smart_ai::tickUnconsciousRescue(
                this, (char) tendancySpeedLeft);
    }
    if (tendancySpeedLeft && patch::smart_ai::enabled() && patch::smart_ai::smartPrisonerHaul()) {
        tendancySpeedLeft = (uint8_t) patch::smart_ai::tickSmartPrisonerHaul(
                this, (char) tendancySpeedLeft);
    }
    if (tendancySpeedLeft && patch::smart_ai::enabled()) {
        tendancySpeedLeft = (uint8_t) patch::smart_ai::tickFrontlineImpClaim(
                this, (char) tendancySpeedLeft);
    }
    if (tendancySpeedLeft && patch::smart_ai::enabled() && patch::smart_ai::smartChokepointDefense()) {
        tendancySpeedLeft = (uint8_t) patch::smart_ai::tickFortificationAlerts(
                this, (char) tendancySpeedLeft);
    }
    if (tendancySpeedLeft && patch::smart_ai::enabled() && patch::smart_ai::smartTacticalDoors()) {
        tendancySpeedLeft = (uint8_t) patch::smart_ai::tickSmartTacticalDoors(
                this, (char) tendancySpeedLeft);
    }
    int macroReserve = (patch::smart_ai::enabled() && patch::smart_ai::smartTickBudget()
                        && this->tendancySpeed >= 2 && !patch::smart_ai::hasRealCombat(this)) ? 1 : 0;
    if ((int) tendancySpeedLeft > macroReserve) {
        char budgetLeft = (char) ((int) tendancySpeedLeft - macroReserve);
        if (budgetLeft && patch::smart_ai::enabled()) {
            budgetLeft = (char) patch::smart_ai::dispatchPeacefulUtilityBus(this, budgetLeft);
        }

        if (budgetLeft) {
            int drillUsed = aiTactics.drillIdleArmy((int) budgetLeft);
            if (drillUsed > 0) {
                budgetLeft = (char) std::max(0, (int) budgetLeft - drillUsed);
            }
        }
        tendancySpeedLeft = (uint8_t) std::max(0, (int) budgetLeft + macroReserve);
    }

    uint32_t rand3 = randomInt(3u, &this->world->gameSeed, "D:\\Dev\\DK2\\Projects\\Source\\Game\\ComputerPlayer.cpp", 5795);
    if(tendancySpeedLeft) {
        if (rand3 >= getProbabilityOfMovingCreatureForResearch(this) && (this->flagsFFFF & 4) != 0 ) {
            if (patch::smart_ai::enabled()) {
                if (patch::smart_ai::hasPendingResearch(this)) {
                    CRoom *ignore;
                    if (this->cplayer->findRoomOfType(6, &ignore))
                        this->fun_4FA8D0();
                }
            } else {
                int v24_availableSpellCount = this->world->v_getAvailableSpellCount();
                for (int i = 1; i <= v24_availableSpellCount; ++i) {
                    if (this->cplayer->fun_4BAFA0(i) != 2) continue;
                    CRoom *ignore;
                    if ( this->cplayer->findRoomOfType(6, &ignore) )
                        this->fun_4FA8D0();
                    break;
                }
            }
            if ( (getNumberOfEventTasks(this) != 0 && this->eventTasks[getCurrentEventTask(this)] != 1
                  || getNumberOfEventTasks(this) == 0)
                 && !patch::smart_ai::shouldSuppressVanillaAction(this, 2) ) {
                tendancySpeedLeft = this->fun_503690(tendancySpeedLeft);
            }
        }
    }
    if (!tendancySpeedLeft) return 1;

    if ((this->flagsFFFF & 0x20) != 0) {
        if (patch::smart_ai::enabled() && patch::smart_ai::preventFriendlySlap()) {
            patch::smart_ai::logFriendlySlapBlocked(this);
            if (tendancySpeedLeft) {
                tendancySpeedLeft = (uint8_t) patch::smart_ai::tickProWorkSlap(
                        this, (char) tendancySpeedLeft);
            }
        } else {
            tendancySpeedLeft = this->fun_502F00(tendancySpeedLeft);
        }
    }
    if (!tendancySpeedLeft) return 1;

    if (patch::smart_ai::enabled()
        && (patch::smart_ai::prisonTorturePipeline() || patch::smart_ai::tortureHealOnce())) {
        tendancySpeedLeft = (uint8_t) patch::smart_ai::tickPrisonTorturePipeline(
                this, (char) tendancySpeedLeft);
    }
    if (!tendancySpeedLeft) return 1;

    if (!patch::smart_ai::shouldSuppressVanillaAction(this, 3)) {
        tendancySpeedLeft = this->fun_5006D0(tendancySpeedLeft);
        if (!tendancySpeedLeft) return 1;
    }

    if (patch::smart_ai::enabled() && patch::smart_ai::sellContestedRooms()) {
        tendancySpeedLeft = (uint8_t) patch::smart_ai::tickSellContestedRooms(
                this, (char) tendancySpeedLeft);
    }
    if (!tendancySpeedLeft) return 1;

    if (patch::smart_ai::enabled() && patch::smart_ai::smartRoomGeometryFix()) {
        tendancySpeedLeft = (uint8_t) patch::smart_ai::tickRoomGeometryRepair(
                this, (char) tendancySpeedLeft);
    }
    if (!tendancySpeedLeft) return 1;

    if (patch::smart_ai::enabled() && patch::smart_ai::fairSightOfEvil()) {
        tendancySpeedLeft = (uint8_t) patch::smart_ai::castFairSightOfEvil(
                this, (char) tendancySpeedLeft);
    } else if ((this->flags2 & MCPF2_UseSightOfEvil) != 0) {
        tendancySpeedLeft = this->fun_5003A0(tendancySpeedLeft);
    }
    for (int taskLoopGuard = 0; tendancySpeedLeft && taskLoopGuard < 16; ++taskLoopGuard) {
        int prevRoomTask = getTask(this);
        switch (prevRoomTask) {
            case 0: {
                --tendancySpeedLeft;
                int attackStarted = (patch::smart_ai::enabled() && patch::smart_ai::fairVisionAttacks())
                                    ? patch::smart_ai::planFairAttack(this)
                                    : this->fun_4FAEF0();
                // v15.1b fix: if planFairAttack only flagged playersAttackedFlags (leaving task==0)
                // without starting a breach dig (task==7), never starve room planning/construction!
                if ((!attackStarted || (patch::smart_ai::enabled() && getTask(this) == 0))
                    && (this->flagsFFFF & 1) != 0) {
                    patch::smart_ai::prepareRoomBuildSize(this);
                    patch::smart_ai::runFairRoomPlanningCall(this);
                }
                if (getTask(this) == 0 && (this->flagsFFFF & 2) != 0) {
                    CPlayer *v28 = this->cplayer;
                    if (v28->money < (unsigned int) this->tendancyMoney && !v28->taskStack->numberInTaskList[2]) {
                        patch::smart_ai::callVanillaGoldDigIfAllowed(this);
                    }
                }
                break;
            }
            case 1:
                if (patch::smart_ai::sanitizeActiveBuildTask(this)) {
                    --tendancySpeedLeft;
                    break;
                }
                tendancySpeedLeft = this->fun_4FCE70(tendancySpeedLeft);
                break;
            case 2:
                if (patch::smart_ai::sanitizeActiveBuildTask(this)) {
                    --tendancySpeedLeft;
                    break;
                }
                tendancySpeedLeft = this->fun_4FD030(tendancySpeedLeft);
                break;
            case 3:
                if (patch::smart_ai::sanitizeActiveBuildTask(this)) {
                    --tendancySpeedLeft;
                    break;
                }
                if (patch::smart_ai::handleFairRoomPaymentWait(this)) {
                    if (tendancySpeedLeft) --tendancySpeedLeft;
                    break;
                }
                tendancySpeedLeft = this->fun_4FD2B0(tendancySpeedLeft);
                break;
            case 4:
                --tendancySpeedLeft;
                if ((this->flagsFFFF & 2) != 0) {
                    CPlayer *v29 = this->cplayer;
                    if (v29->money < (unsigned int) this->tendancyMoney && !v29->taskStack->numberInTaskList[2]) {
                        patch::smart_ai::callVanillaGoldDigIfAllowed(this);
                    }
                }
                if (getTask(this) == 4) {
                    this->taskTimeCounter = 0;
                    this->flags = this->flags & ~MCPF_Task | task_toFlags(0);
                }
                break;
            case 5:
                tendancySpeedLeft = this->fun_4FD660(tendancySpeedLeft);
                break;
            case 6:
                tendancySpeedLeft = this->fun_4FD750(tendancySpeedLeft);
                break;
            case 7:
                if (patch::smart_ai::handleFairRoomPaymentWait(this)) {
                    if (tendancySpeedLeft) --tendancySpeedLeft;
                    break;
                }
                tendancySpeedLeft = this->fun_4FDC50(tendancySpeedLeft);
                break;
            case 8:
                tendancySpeedLeft = 0;
                break;
            default:
                this->taskTimeCounter = 0;
                this->flags = this->flags & ~MCPF_Task | task_toFlags(4);
                tendancySpeedLeft = 0;
                break;
        }  // switch
        patch::smart_ai::noteRoomTaskTransition(this, prevRoomTask, getTask(this));
    }  // while
    return 1;
}


namespace dk2 {
    bool RoomType_unkFilter(CRoom_typeId roomTy) {
        return roomTy != CRoom_typeId_WoodenBridge
               && roomTy != CRoom_typeId__StoneBridge
               && roomTy != CRoom_typeId_unk_22
               && roomTy != CRoom_typeId_DungeonHeart
               && roomTy != CRoom_typeId_GuardPost
               && roomTy != CRoom_typeId_Entrance;
    }
}

int __thiscall dk2::MyComputerPlayer::fun_4F93B0() {
#ifndef FLAME_LEGACY_BRAIN_DLL
    if (patch::ai_sandbox::isLegacyBrainPlayer(this->cplayer)) {
        return patch::ai_sandbox::selectLegacyNextRoom(this);
    }
#endif
    if ((this->flags & 0x10) != 0) return 0;

    if (patch::smart_ai::enabled() && patch::smart_ai::smartRoomPlanning()) {
        if (patch::smart_ai::selectSmartNextRoom(this)) {
            return 1;
        }
    }

    for (uint8_t v3_i = 1; v3_i <= 26u; ++v3_i) {
        uint8_t roomTy = v3_i <= 15u ? this->roomList[v3_i - 1] : v3_i;
        if (roomTy == 0) continue;
        if (this->cplayer->fun_4BAB20(roomTy) != 3) continue;
        CRoom *v12PCRoom;
        if (this->cplayer->findRoomOfType(roomTy, &v12PCRoom)) continue;
        if (!RoomType_unkFilter((CRoom_typeId) roomTy)) continue;
        if (roomTy == (this->currentRoomToBuild & 0x7F)) continue;
        // disable-casino: never hand the Casino to the build routine. Skipping
        // it here lets the selection continue with the next preferred room
        // instead of retrying a build that would be rejected anyway.
        if (patch::smart_ai::isRoomBuildDisabled(this, (int) roomTy)) {
            patch::smart_ai::logRoomBuildBlocked(this, (int) roomTy, "selection");
            continue;
        }
        this->flags |= 0x10;
        this->nextRoomToBuild = roomTy;
        break;
    }

    // if room not found
    if ((this->flags & 0x10) == 0) {
        for(uint8_t v6_j = 1; v6_j <= 26u; ++v6_j) {
            bool fixIndex = patch::smart_ai::enabled() && patch::smart_ai::roomIndexFix();
            uint8_t originalRoomTy;
            uint8_t roomTy;
            if (v6_j <= 15u) {
                // The original second loop reads roomList[1..15]. Index 15 is
                // past the array and reads specialFindChance instead, while
                // roomList[0] is never considered. Make the original read
                // explicit and use the fixed roomList[0..14] window.
                originalRoomTy = v6_j < 15u ? this->roomList[v6_j] : this->specialFindChance;
                roomTy = fixIndex ? this->roomList[v6_j - 1] : originalRoomTy;
            } else {
                originalRoomTy = v6_j;
                roomTy = v6_j;
            }
            if (!roomTy) continue;
            if (this->cplayer->fun_4BAB20(roomTy) != 2) continue;
            CRoom *v12_pCRoom;
            if (this->cplayer->findRoomOfType(roomTy, &v12_pCRoom) != 0) continue;
            if (!RoomType_unkFilter((CRoom_typeId) roomTy)) continue;
            if (roomTy == (this->currentRoomToBuild & 0x7F)) continue;
            if (patch::smart_ai::isRoomBuildDisabled(this, (int) roomTy)) {
                patch::smart_ai::logRoomBuildBlocked(this, (int) roomTy, "selection");
                continue;
            }
            if (fixIndex) {
                patch::smart_ai::logRoomIndexFix(this, (int) v6_j, (int) roomTy, (int) originalRoomTy);
            }
            this->flags |= 0x10;
            this->nextRoomToBuild = 229;
            break;
        }
    }

    // still not found
    if ((this->flags & 0x10) == 0) {
        this->flags |= 0x30;
        this->nextRoomToBuild = CRoom_typeId_Entrance;
        return 0;
    }
    return 1;
}

void dk2::MyComputerPlayer::fun_501C10() {
#ifndef FLAME_LEGACY_BRAIN_DLL
    if (patch::ai_sandbox::isLegacyBrainPlayer(this->cplayer)) {
        patch::ai_sandbox::scanLegacyGold(this);
        return;
    }
#endif
    if (patch::smart_ai::enabled() && patch::smart_ai::fairVisionGold()) {
        patch::smart_ai::scanFairGoldDeposits(this);
        return;
    }

    for (int i = 0; i < 4; ++i) {
        this->goldDeposits[i].x = 0;
        this->goldDeposits[i].y = 0;
        this->goldDeposits[i].f4 = 0;
    }
    if (!this->world || !this->cplayer) return;

    int w = this->world->v_getCMapWidth_508FA0();
    int h = this->world->v_getCMapHeight_508FB0();
    if (w <= 0 || h <= 0) return;

    struct TileXY { uint16_t x; uint16_t y; };
    std::vector<TileXY> stack;
    stack.reserve(256);
    std::vector<uint8_t> visited((size_t) w * (size_t) h, 0u);
    int bestDist[4] = {0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF};
    int foundClusters = 0;
    static const int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int maxSteps = std::max(w, h);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t sIdx = (size_t) y * (size_t) w + (size_t) x;
            if (visited[sIdx]) continue;
            MyTerrainDataObj *td = this->world->v_sub_509450(x, y);
            if (!td || td->f185 == 0) continue;

            visited[sIdx] = 1u;
            stack.clear();
            stack.push_back({(uint16_t) x, (uint16_t) y});
            int sumX = x;
            int sumY = y;
            int cnt = 1;
            int totalGold = (int) (uint16_t) td->f185;

            while (!stack.empty()) {
                TileXY cur = stack.back();
                stack.pop_back();
                for (int d = 0; d < 4; ++d) {
                    int nx = (int) cur.x + kDirs[d][0];
                    int ny = (int) cur.y + kDirs[d][1];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    size_t nIdx = (size_t) ny * (size_t) w + (size_t) nx;
                    if (visited[nIdx]) continue;
                    visited[nIdx] = 1u;
                    MyTerrainDataObj *ntd = this->world->v_sub_509450(nx, ny);
                    if (!ntd || ntd->f185 == 0) continue;
                    sumX += nx;
                    sumY += ny;
                    ++cnt;
                    totalGold += (int) (uint16_t) ntd->f185;
                    stack.push_back({(uint16_t) nx, (uint16_t) ny});
                }
            }

            int cx = sumX / cnt;
            int cy = sumY / cnt;
            int anchorX = x;
            int anchorY = y;
            bool ok = false;

            auto isPassable = [&](int px, int py) {
                if (!this->world->v_testCoordsInBounds_509090((uint32_t) px, (uint32_t) py)) return false;
                MyMapElement *me = this->world->v_getMapElem(px, py);
                if (!me) return false;
                MyTerrainDataObj *ptd = this->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                return ptd && (ptd->_flags & 0x03) == 0;
            };

            if (isPassable(cx, cy)) {
                anchorX = cx;
                anchorY = cy;
                ok = true;
            } else {
                for (int r = 1; r <= maxSteps && !ok; ++r) {
                    for (int dy = -r; dy <= r && !ok; ++dy) {
                        for (int dx = -r; dx <= r; ++dx) {
                            if (std::max(abs32(dx), abs32(dy)) != r) continue;
                            if (isPassable(cx + dx, cy + dy)) {
                                anchorX = cx + dx;
                                anchorY = cy + dy;
                                ok = true;
                                break;
                            }
                        }
                    }
                }
            }
            if (!ok) continue;

            int minRoomDistSq = 0x7FFFFFFF;
            int rGuard = 0;
            for (uint16_t rTag = this->cplayer->roomList;
                 rTag != 0 && rTag < 4096u && sceneObjectsPresent[rTag] && rGuard < 256;
                 ++rGuard) {
                CRoom *r = (CRoom *) sceneObjects[rTag];
                if (!r) break;
                int dx = anchorX - (int) r->centrePos.x;
                int dy = anchorY - (int) r->centrePos.y;
                int dSq = dx * dx + dy * dy;
                if (dSq < minRoomDistSq) minRoomDistSq = dSq;
                if (r->playerRoomListNodeY == rTag) break;
                rTag = r->playerRoomListNodeY;
            }

            if (foundClusters < 4 || minRoomDistSq < bestDist[3]) {
                int ins = std::min(foundClusters, 3);
                while (ins > 0 && minRoomDistSq < bestDist[ins - 1]) {
                    bestDist[ins] = bestDist[ins - 1];
                    this->goldDeposits[ins] = this->goldDeposits[ins - 1];
                    --ins;
                }
                bestDist[ins] = minRoomDistSq;
                this->goldDeposits[ins].x = (uint16_t) anchorX;
                this->goldDeposits[ins].y = (uint16_t) anchorY;
                this->goldDeposits[ins].f4 = totalGold;
                if (foundClusters < 4) ++foundClusters;
            }
        }
    }
}
