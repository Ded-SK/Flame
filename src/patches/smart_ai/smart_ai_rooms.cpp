#include "smart_ai_internal.h"

using namespace patch::smart_ai::detail;

namespace patch::smart_ai::detail {

    TunedPlayer *findTuned(dk2::MyComputerPlayer *cp) {
        if (!cp) return nullptr;
        for (TunedPlayer &entry : g_aiState.tuned) {
            if (entry.cp == cp) return &entry;
        }
        return nullptr;
    }

    bool isBuildableRoomType(int roomType) {
        return roomType > 0
               && roomType != CRoom_typeId_WoodenBridge
               && roomType != CRoom_typeId__StoneBridge
               && roomType != CRoom_typeId_unk_22
               && roomType != CRoom_typeId_DungeonHeart
               && roomType != CRoom_typeId_Entrance;
    }

    int roomSlabCost(dk2::CWorld *world, int roomType) {
        if (!world || roomType <= 0) return 0;
        dk2::MyRoomDataObj *roomData = world->v_f98_50D0B0_getMyRoomDataObj((uint8_t) roomType);
        if (!roomData) return 0;
        return (int) roomData->moneyCost;
    }

    bool isTier1EconomyRoom(int roomType) {
        return roomType == CRoom_typeId_Treasury
               || roomType == CRoom_typeId_unk_2
               || roomType == CRoom_typeId_Hatchery;
    }

    bool isRoomRequiring3x3Core(int roomType) {
        return roomType == CRoom_typeId_Library
               || roomType == CRoom_typeId_unk_7        // Training Room
               || roomType == CRoom_typeId_Workshop
               || roomType == CRoom_typeId_Prison
               || roomType == CRoom_typeId_TortureRoom
               || roomType == CRoom_typeId_Temple
               || roomType == CRoom_typeId_Graveyard
               || roomType == CRoom_typeId_CombatPit;
    }

    bool isCompactSpecialtyRoom(int roomType) {
        return roomType == CRoom_typeId_Treasury
               || roomType == CRoom_typeId_Workshop
               || roomType == CRoom_typeId_Prison
               || roomType == CRoom_typeId_TortureRoom
               || roomType == CRoom_typeId_Graveyard
               || roomType == CRoom_typeId_Temple
               || roomType == CRoom_typeId_Casino;
    }

    int computeAdaptiveRoomSize(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                                int roomType, uint8_t baseDefaultSize) {
        int szSmall = patch::smart_ai::roomSizeSmall();
        int szMed = std::max(szSmall, patch::smart_ai::roomSizeMedium());
        int szLarge = std::max(szMed, patch::smart_ai::roomSizeLarge());
        int tightGold = patch::smart_ai::roomTightGold();
        int richGold = std::max(tightGold, patch::smart_ai::roomRichGold());
        int maxAllowed = std::clamp(std::max<int>(szLarge, (int) baseDefaultSize), szSmall, 64);

        int money = (cp && cp->cplayer) ? cp->cplayer->money : 0;
        int slabCost = cp ? roomSlabCost(cp->world, roomType) : 0;
        bool paydayBudget = patch::smart_ai::smartPaydayRoomBudget();
        int cushion = 0;
        if (paydayBudget && tactics) {
            cushion = computePaydayCushion(tactics->totalArmyWage, tactics->ticksToPayday,
                                           tactics->paydayProtectedBuffer, tactics->proactiveGoldBuffer,
                                           patch::smart_ai::smartProactiveStrategy(), false);
        }
        int safeBuildGold = std::max(0, money - cushion);

        int desired = szMed;
        // v19.6/v22.7 Loser-Autopsy Fix: Keep opening Lair & Hatchery (and roomType==0 before first room set!)
        // to a fast, symmetric 3x3 (9 slabs = 2,700g) until core Library + CombatPit/Training are built
        // (fixes P4 building a 4,800g 4x4 Lair on tick 1 while P3 built a 2,700g 3x3 Lair!).
        bool openingCompactCore = false;
        if ((roomType == 0 || roomType == CRoom_typeId_unk_2 || roomType == CRoom_typeId_Hatchery)
            && cp && cp->cplayer && money < 18000) {
            RoomInventory curInv;
            collectRoomInventory(cp, curInv);
            bool needLib = (curInv.library.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3
                            && !isRoomBuildDisabled(cp, CRoom_typeId_Library));
            bool needArena = (curInv.combatPit.rooms == 0 && curInv.training.rooms == 0
                              && ((cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit))
                                  || (cp->cplayer->fun_4BAB20(CRoom_typeId_unk_7) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_unk_7))));
            openingCompactCore = (needLib || needArena);
        }
        // v16.1/v24.5 + v26.0 Wave 4H-A (#58): ALWAYS build the 1st Library as a fast, compact 3x3 (szSmall = 5,400g)
        // for instant Heal unlock (fixes G15 P4 dying at t=3933 trying to carve a 16-slab 9,600g 1st Library!),
        // then let atomic room-geometry-fix + lib-dig-imp expand it cleanly 3x3 -> 4x3 -> 4x4!
        if (roomType == CRoom_typeId_Library) {
            RoomInventory libSzInv;
            if (cp && cp->cplayer) collectRoomInventory(cp, libSzInv);
            bool libFailedOnce = (tactics && tactics->roomBuildFailCount[CRoom_typeId_Library] >= 1);
            // v27.0 Live-Spectator Fix: Build Library 4x4 (16 slabs) from 6,500g+, and 5x5 (25 slabs) when rich
            // (>= 30,000g, 0 fails) so a 44k-gold Keeper NEVER builds a cramped 3x3 Library!
            int libGold = paydayBudget ? safeBuildGold : money;
            if (libSzInv.library.rooms == 0) {
                // v28.0 Phase F2 (#14) + v29.0 A16-5: Build 4x4 (16 slabs = 9,600g -> 6-8 bookcases!) starter Library
                // as soon as gold >= 10,500g so Warlocks never idle on a cramped 2-bookcase 3x3 Library!
                if ((libSzInv.lair.rooms == 0 || libSzInv.hatchery.rooms == 0) && libGold < 10500) {
                    desired = szSmall;
                } else {
                    desired = (!libFailedOnce && libGold >= 30000) ? szLarge
                              : ((!libFailedOnce && libGold >= 6500) ? szMed : szSmall);
                }
            } else {
                desired = (!libFailedOnce && libGold >= 35000) ? szLarge
                          : ((!libFailedOnce && libGold >= 11000) ? szMed : szSmall);
            }
        } else if (openingCompactCore || roomType == CRoom_typeId_Graveyard || roomType == CRoom_typeId_GuardPost) {
            desired = szSmall;
        } else if (roomType == CRoom_typeId_unk_7) {
            // v29.0 A14-0c: TrainingRoom fallback (maps without CombatPit) stays compact 3x3!
            desired = szSmall;
        } else if (roomType == CRoom_typeId_TortureRoom) {
            // v29.0 A8-3 + A16-107: Build 4x4 (szMed = 4 torture racks!) for ALL archetypes when budget is rich
            // (>= 24k & !paydayTight), plus HeroCrusader from 14k (never clamp 33k-64k Keepers to 1-rack 3x3!).
            bool tortFailed = (tactics && tactics->roomBuildFailCount[CRoom_typeId_TortureRoom] >= 1u);
            bool tortPayTight = (tactics && tactics->paydayTight);
            bool richTort4x4 = (!tortFailed && !tortPayTight && (paydayBudget ? safeBuildGold : money) >= 28000);
            bool heroCrus4x4 = (!tortFailed && tactics
                                && tactics->archetype == PlayerTactics::KeeperArchetype::HeroCrusader
                                && money >= 14000);
            desired = (richTort4x4 || heroCrus4x4) ? szMed : szSmall;
        } else if (roomType == CRoom_typeId_unk_2 && paydayBudget && tactics && tactics->needLairOrHatchery) {
            int lairCost = std::max(1, slabCost);
            if (money >= szLarge * lairCost + cushion / 2 && money >= richGold) {
                desired = szLarge;
            } else if (money >= szMed * lairCost + cushion / 2) {
                desired = szMed;
            } else {
                desired = szSmall;
            }
        } else if (roomType == CRoom_typeId_CombatPit && patch::smart_ai::smartArenaMastery()) {
            // v24.0 + v27.0 + v29.0 A15++: NEVER downgrade CombatPit below 4x4 (szMed = 16 slabs)!
            // A 3x3 CombatPit has only 1 interior slab and cannot spar in DK2 v1.70!
            bool pitFailedOnce = (tactics && tactics->roomBuildFailCount[CRoom_typeId_CombatPit] >= 1);
            desired = (!pitFailedOnce && money >= 18000) ? szLarge : szMed;
        } else if (roomType == CRoom_typeId_Temple
                   && (patch::smart_ai::smartEndgameEconomy() || patch::smart_ai::smartArenaFirstEconomy())) {
            // v28.0 Phase E (E2): Temple is STRICTLY 3x3 (9 slabs = 27k, unlocks sacrifices/prayer/Maiden)
            // OR full 5x5 (25 slabs = 75k, unlocks Dark Angel!) — never waste 48k on a useless 4x4 Temple!
            bool templeFailed = (tactics && tactics->roomBuildFailCount[CRoom_typeId_Temple] >= 1);
            bool richFor5x5 = (slabCost > 0 && (paydayBudget ? safeBuildGold : money) >= szLarge * slabCost + 3000
                               && money >= 78000);
            desired = (!templeFailed && richFor5x5) ? szLarge : szSmall;
        } else if (money < tightGold) {
            desired = szSmall;
        } else if (roomType == CRoom_typeId_Casino) {
            desired = (money >= richGold * 3) ? szMed : szSmall;
        } else if (roomType == CRoom_typeId_Temple) {
            desired = (money >= 78000) ? szLarge : szSmall;
        } else if (roomType == CRoom_typeId_Workshop) {
            // v27.0 Live-Spectator Fix: Base Workshop is ALWAYS compact 3x3 (szSmall = 9 slabs, 5,400g)
            // so AI saves gold for core rooms (5x5 CombatPit, Library, Prison, TortureRoom, Graveyard, Temple)!
            desired = szSmall;
        } else if (isCompactSpecialtyRoom(roomType)) {
            desired = szMed;
        } else if ((paydayBudget ? safeBuildGold : money) >= richGold) {
            desired = szLarge;
        } else {
            desired = szMed;
        }

        // v12.2 + v26.0 + v29.0 A15++: doctrine-guided adaptive room sizing & 1st-fail recovery
        // (NEVER drop CombatPit below 4x4 = szMed!)
        if (patch::smart_ai::smartDoctrinePlanner() && tactics) {
            if (roomType > 0 && roomType < 32 && tactics->roomBuildFailCount[roomType] >= 1) {
                desired = (roomType == CRoom_typeId_CombatPit) ? std::max(szMed, 16) : szSmall;
            } else if (!openingCompactCore && roomType != CRoom_typeId_Library
                       && roomType != CRoom_typeId_TortureRoom && roomType != CRoom_typeId_Graveyard
                       && roomType != CRoom_typeId_GuardPost) {
                switch (tactics->activeDoctrine) {
                case PlayerTactics::Doctrine::EconomyBoom:
                    if (isTier1EconomyRoom(roomType) && money >= tightGold * 2) {
                        desired = std::max(desired, szLarge);
                    }
                    break;
                case PlayerTactics::Doctrine::ArcaneResearch:
                    if (roomType == CRoom_typeId_Temple && money >= 78000
                        && tactics->roomBuildFailCount[CRoom_typeId_Temple] == 0) {
                        desired = std::max(desired, szLarge);
                    }
                    break;
                case PlayerTactics::Doctrine::FortifiedEngineer:
                    if ((roomType == CRoom_typeId_Workshop || roomType == CRoom_typeId_unk_7)
                        && money >= tightGold * 3) {
                        desired = std::max(desired, szMed);
                    }
                    break;
                case PlayerTactics::Doctrine::EarlyPressure:
                    if (!isTier1EconomyRoom(roomType) && money < richGold * 2) {
                        desired = std::min(desired, szMed);
                    }
                    break;
                default:
                    break;
                }
            }
            if (tactics->goldNetPer300Ticks < 0 && money < richGold && desired > szMed) {
                desired = szMed;
            }
        }

        // Scale non-Tier-1 rooms down when slab cost exceeds available gold (or Payday-protected gold)
        // so expensive rooms do not wipe out the Payday cushion or stall expansion in mid-game.
        // For Temple with v13.1/endgame economy, keep 4x4 minimum until at least 2 placement failures.
        if (slabCost > 0 && !isTier1EconomyRoom(roomType)) {
            bool keepPit4x4 = (roomType == CRoom_typeId_CombatPit);
            int budgetGold = paydayBudget ? safeBuildGold : money;
            if (roomType == CRoom_typeId_Temple) {
                if (desired > szSmall && desired * slabCost > budgetGold) {
                    desired = szSmall;  // v28.0 Phase E (E2): Never step Temple down to 4x4 — go straight 5x5 -> 3x3!
                }
            } else {
                if (desired > szMed && desired * slabCost > budgetGold) {
                    desired = szMed;
                }
                if (!keepPit4x4 && desired > szSmall && desired * slabCost > budgetGold) {
                    desired = szSmall;
                }
            }
        }

        // v23.3 + v27.0: Keep non-CombatPit opening builds <= 4x4 (szMed) during the first 2 minutes so rich-start
        // asymmetric maps never blow 7,500g..15,000g on a premature 5x5 Hatchery/Workshop (CombatPit allowed 5x5!).
        if (cp && cp->world && cp->world->getGameTick() < 2400u
            && roomType != CRoom_typeId_CombatPit && desired > szMed) {
            desired = szMed;
        }

        // If Task 1 failed repeatedly on the current dungeon geometry, shrink
        // down to 3x3 so fun_4FBE00 has the best chance to fit the room —
        // EXCEPT CombatPit, which requires >= 4x4 (16 slabs) to function in DK2! (v30.0 Wave E4b-3 / S7-03)
        if (tactics && tactics->consecutiveTask1Failures >= 2) {
            desired = (roomType == CRoom_typeId_CombatPit) ? std::max(szMed, 16) : szSmall;
        }

        if (patch::smart_ai::smartRoomGeometryFix() && isRoomRequiring3x3Core(roomType)) {
            desired = std::max(desired, 9);
        }

        return std::clamp(desired, szSmall, maxAllowed);
    }

    bool findValidRoomDropTile(dk2::CWorld *world, uint16_t playerTagId,
                               dk2::CCreature *creature, dk2::CRoom *room,
                               uint16_t &outX, uint16_t &outY) {
        if (!world || !creature || !room || room->destroyed || room->beingDeleted) return false;

        const bool avoidTemplePool = (room->typeId == CRoom_typeId_Temple);
        const bool preferInterior = (room->typeId == CRoom_typeId_CombatPit);
        const bool spreadTreasury = (room->typeId == CRoom_typeId_Treasury);
        // v28.0 Phase F4 + v30.0 Wave E16c-2: For CombatPit & Treasury, NEVER exit early on room->centrePos
        // (CombatPit must land strictly in the inner bowl; Treasury spreads Payday drops across distinct slabs!).
        if (!preferInterior && !spreadTreasury && (room->centrePos.x || room->centrePos.y)
            && world->v_testCoordsInBounds_509090((uint32_t) room->centrePos.x,
                                                  (uint32_t) room->centrePos.y)) {
            dk2::MyMapElement *elem = world->v_getMapElem((int) room->centrePos.x,
                                                          (int) room->centrePos.y);
            if (elem && (elem->_roomIdFFF & 0x0FFF) == room->f0_tagId
                && (!avoidTemplePool || elem->sub_454110() == 0)
                && dk2::checkPlayerAllowToDrop(world, playerTagId, (dk2::CThing *) creature,
                                               (int) room->centrePos.x,
                                               (int) room->centrePos.y)) {
                outX = room->centrePos.x;
                outY = room->centrePos.y;
                return true;
            }
        }

        dk2::Pos2ub loc = room->firstSlab;
        uint16_t interiorX[32] = {};
        uint16_t interiorY[32] = {};
        int interiorCount = 0;
        uint16_t treasX[32] = {};
        uint16_t treasY[32] = {};
        int treasCount = 0;
        uint16_t treasGoldX[32] = {};
        uint16_t treasGoldY[32] = {};
        int treasGoldCount = 0;
        for (int steps = 0; steps < 256 && (loc.x || loc.y); ++steps) {
            if (!world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
            dk2::MyMapElement *elem = world->v_getMapElem((int) loc.x, (int) loc.y);
            if (!elem) break;
            dk2::Pos2ub nextLoc = elem->nextSlab;
            if ((elem->_roomIdFFF & 0x0FFF) == room->f0_tagId
                && (!avoidTemplePool || elem->sub_454110() == 0)
                && dk2::checkPlayerAllowToDrop(world, playerTagId, (dk2::CThing *) creature,
                                               (int) loc.x, (int) loc.y)) {
                if (preferInterior) {
                    // v27.0 + v28.0 Phase F4 + v30.0 Wave E16c-1: Collect ONLY strictly interior CombatPit
                    // arena bowl tiles (all 4 cardinal neighbors inside the CombatPit) — NEVER fall back to outer rim!
                    bool isInterior = true;
                    static const int kD4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                    for (int d = 0; d < 4; ++d) {
                        int nx = (int) loc.x + kD4[d][0], ny = (int) loc.y + kD4[d][1];
                        if (!world->v_testCoordsInBounds_509090((uint32_t) nx, (uint32_t) ny)) { isInterior = false; break; }
                        dk2::MyMapElement *nme = world->v_getMapElem(nx, ny);
                        if (!nme || (nme->_roomIdFFF & 0x0FFF) != room->f0_tagId) { isInterior = false; break; }
                    }
                    if (isInterior && interiorCount < 32) {
                        interiorX[interiorCount] = loc.x;
                        interiorY[interiorCount] = loc.y;
                        ++interiorCount;
                    }
                } else if (spreadTreasury) {
                    if (treasCount < 32) {
                        treasX[treasCount] = loc.x;
                        treasY[treasCount] = loc.y;
                        ++treasCount;
                    }
                    if (elem->sub_454110() != 0 && treasGoldCount < 32) {
                        treasGoldX[treasGoldCount] = loc.x;
                        treasGoldY[treasGoldCount] = loc.y;
                        ++treasGoldCount;
                    }
                } else {
                    outX = loc.x;
                    outY = loc.y;
                    return true;
                }
            }
            if (nextLoc.x == loc.x && nextLoc.y == loc.y) break;
            loc = nextLoc;
        }
        if (spreadTreasury) {
            if (treasGoldCount > 0) {
                int pick = (int) ((uint32_t) creature->f0_tagId % (uint32_t) treasGoldCount);
                outX = treasGoldX[pick];
                outY = treasGoldY[pick];
                return true;
            }
            // v30.0 Wave E17-1: When dropping a creature specifically for Payday (paymentNeeded > 0),
            // NEVER drop onto an empty Treasury slab with 0 gold pile if no gold stacks were found!
            if (creature->paymentNeeded > 0 && getRoomStoredGold(room) == 0u) {
                return false;
            }
            if (treasCount > 0) {
                int pick = (int) ((uint32_t) creature->f0_tagId % (uint32_t) treasCount);
                outX = treasX[pick];
                outY = treasY[pick];
                return true;
            }
            return false;
        }
        if (interiorCount > 0) {
            // v29.0 A16-8: Sort interior CombatPit bowl tiles by diagonal (x + y) so Melee fighters drop into
            // the top-left corner and Ranged/Magic fighters drop into the opposite bottom-right corner!
            if (interiorCount >= 2) {
                for (int si = 1; si < interiorCount; ++si) {
                    uint16_t kx = interiorX[si], ky = interiorY[si];
                    int kd = (int) kx + (int) ky;
                    int sj = si - 1;
                    while (sj >= 0 && ((int) interiorX[sj] + (int) interiorY[sj]) > kd) {
                        interiorX[sj + 1] = interiorX[sj];
                        interiorY[sj + 1] = interiorY[sj];
                        --sj;
                    }
                    interiorX[sj + 1] = kx;
                    interiorY[sj + 1] = ky;
                }
                int half = interiorCount / 2;
                bool isRangedDrop = (patch::smart_ai::creatureDropRole(creature)
                                     == patch::smart_ai::DropRole::RangedOrMagic);
                int lo = isRangedDrop ? half : 0;
                int span = isRangedDrop ? (interiorCount - half) : half;
                int pick = lo + (int) ((uint32_t) creature->f0_tagId % (uint32_t) std::max(1, span));
                outX = interiorX[pick];
                outY = interiorY[pick];
                return true;
            }
            outX = interiorX[0];
            outY = interiorY[0];
            return true;
        }
        return false;
    }

    bool findValidDropTileAroundPoint(dk2::CWorld *world, uint16_t playerTagId,
                                      dk2::CCreature *creature,
                                      uint16_t centerX, uint16_t centerY,
                                      int maxRadius,
                                      uint16_t &outX, uint16_t &outY) {
        if (!world || !creature) return false;
        for (int r = 0; r <= maxRadius; ++r) {
            for (int dy = -r; dy <= r; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                    int tx = (int) centerX + dx;
                    int ty = (int) centerY + dy;
                    if (tx < 0 || ty < 0) continue;
                    if (!world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                    if (dk2::checkPlayerAllowToDrop(world, playerTagId, (dk2::CThing *) creature, tx, ty)) {
                        outX = (uint16_t) tx;
                        outY = (uint16_t) ty;
                        return true;
                    }
                }
            }
        }
        return false;
    }

    bool safeMoveCreatureToTile(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                                uint16_t destX, uint16_t destY, const char *reason) {
        if (!cp || !cp->cplayer || !creature) return false;
        uint16_t origX = (uint16_t) (creature->f16_pos.x >> 12);
        uint16_t origY = (uint16_t) (creature->f16_pos.y >> 12);
        if (!pickUpCreature(cp, creature)) return false;
        if (dropCreatureAt(cp, creature, destX, destY)) {
            invalidateTickCaches(cp);
            return true;
        }

        // Destination drop failed; restore creature safely so it never stays stuck in hand.
        // v26.0 Wave 4H-B (#17 Defense-in-Depth): Check checkPlayerAllowToDrop before restoring to origX,origY;
        // if original tile was enemy/unowned, drop straight onto our Dungeon Heart!
        if (cp->cplayer->hasThingInHand(creature->f0_tagId)) {
            bool origAllowed = (cp->world
                                && dk2::checkPlayerAllowToDrop(cp->world, cp->cplayer->f0_tagId,
                                                               (dk2::CThing *) creature,
                                                               (int) origX, (int) origY));
            if (!origAllowed || !dropCreatureAt(cp, creature, origX, origY)) {
                dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
                if (heart) {
                    dropCreatureAt(cp, creature, heart->x, heart->y);
                }
            }
        }
        uint32_t tick = cp->world ? cp->world->getGameTick() : 0u;
        aiLog("[smart_ai] %s: player=%d tick=%u creature tag %d could not be dropped at %u,%u (restored)",
              reason ? reason : "move", (int) cp->cplayer->f0_tagId, tick, creature->f0_tagId,
              (unsigned) destX, (unsigned) destY);
        return false;
    }

    bool wasTagOnCooldown(const RecentEvacAttempt *arr, int count, uint16_t tag,
                          uint32_t tick, uint32_t cooldownTicks) {
        if (!tag || cooldownTicks == 0) return false;
        for (int i = 0; i < count; ++i) {
            if (!arr[i].used || arr[i].tag != tag) continue;
            if (tick < arr[i].tick) continue;
            if (tick - arr[i].tick < cooldownTicks) return true;
        }
        return false;
    }

    void recordTagCooldown(RecentEvacAttempt *arr, int count, uint32_t &nextIdx,
                           uint16_t tag, uint32_t tick, bool success) {
        if (!tag || count <= 0) return;
        // v30.0 Wave E5 (LRU Eviction Fix): Always evict an unused slot or the genuinely oldest-tick slot,
        // NEVER evict a freshly refreshed tag sitting at nextIdx % count (closed Holdout M03 L11333->L11344->L11345!).
        int emptyIdx = -1;
        int oldestIdx = 0;
        uint32_t oldestTick = UINT32_MAX;
        for (int i = 0; i < count; ++i) {
            if (arr[i].used && arr[i].tag == tag) {
                arr[i].tick = tick;
                arr[i].success = success;
                return;
            }
            if (!arr[i].used) {
                if (emptyIdx < 0) emptyIdx = i;
            } else if (arr[i].tick < oldestTick) {
                oldestTick = arr[i].tick;
                oldestIdx = i;
            }
        }
        int dstIdx = (emptyIdx >= 0) ? emptyIdx : oldestIdx;
        nextIdx = (uint32_t) ((dstIdx + 1) % count);
        RecentEvacAttempt &slot = arr[dstIdx];
        slot.tag = tag;
        slot.tick = tick;
        slot.success = success;
        slot.used = true;
    }

    int nativeTrainingRoomMaxLevel() {
        if (dk2::g_pObj6F2550) {
            int val = (int) (uint8_t) dk2::g_pObj6F2550->f3AC;
            if (val > 0 && val <= 10) return val;
        }
        return 4;
    }

    bool creatureIsInRoom(const dk2::MyComputerPlayer *cp, const dk2::CCreature *creature,
                          const dk2::CRoom *room) {
        if (!cp || !cp->world || !creature || !room) return false;
        if (creature->roomId == room->f0_tagId) return true;
        int tx = creature->f16_pos.x >> 12;
        int ty = creature->f16_pos.y >> 12;
        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) return false;
        dk2::MyMapElement *elem = cp->world->v_getMapElem(tx, ty);
        return elem && (elem->_roomIdFFF & 0x0FFF) == room->f0_tagId;
    }

    void inspectRoomRoles(dk2::MyComputerPlayer *cp, dk2::CRoom *room,
                          int &outMeleeCount, int &outRangedCount,
                          int *outMinLvl, int *outMaxLvl) {
        outMeleeCount = 0;
        outRangedCount = 0;
        if (outMinLvl) *outMinLvl = 99;
        if (outMaxLvl) *outMaxLvl = 0;
        if (!cp || !cp->cplayer || !room) return;
        bool isPitRoom = (room->typeId == CRoom_typeId_CombatPit);
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(c)) continue;
            // v28.0 Phase F3 + v29.0 A16-119: For CombatPit, use unified isActiveOrFreshPitOccupant SSOT so
            // walking rim spectators are ignored, while freshly dropped fighters (0x4C / <75u) AND fighters with
            // roomId==0 are ALWAYS counted (closes 12t drop-stun blind spot!).
            if (isPitRoom) {
                if (!isActiveOrFreshPitOccupant(cp, c, room)) continue;
            } else {
                if (!creatureIsInRoom(cp, c, room)) continue;
            }
            int lvl = (int) c->level;
            if (outMinLvl && lvl < *outMinLvl) *outMinLvl = lvl;
            if (outMaxLvl && lvl > *outMaxLvl) *outMaxLvl = lvl;
            if (patch::smart_ai::creatureDropRole(c) == patch::smart_ai::DropRole::RangedOrMagic) {
                ++outRangedCount;
            } else {
                ++outMeleeCount;
            }
        }
    }


    bool isTileSafeForRearRoomBuild(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                    int cx, int cy, uint32_t tick, int roomTy,
                                    const HotPoint *preHot, int preHotCount) {
        if (!cp || !cp->cplayer || !cp->world) return false;
        // Forward-allowed room types (gold/gem depots, guard posts, bridges) are exempt!
        if (roomTy == CRoom_typeId_Treasury || roomTy == CRoom_typeId_GuardPost
            || roomTy == CRoom_typeId_WoodenBridge || roomTy == CRoom_typeId__StoneBridge) {
            return true;
        }
        // Rear radius from our own Dungeon Heart: max 20 tiles (or 24 tiles if strictly further from enemy than Heart!)
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        int dHeart = 0;
        bool safeRearOfHeart = false;
        if (heart && heart->x > 0 && heart->y > 0) {
            dHeart = std::max(std::abs(cx - (int) heart->x), std::abs(cy - (int) heart->y));
            if (dHeart > 20) {
                if (dHeart > 24) return false;
                for (int ei = 0; ei < 16; ++ei) {
                    const auto &mem = tactics.enemyMemory[ei];
                    if (!mem.seen) continue;
                    int ex = mem.hasDiscoveredHeart ? (int) mem.discoveredHeartX
                             : (mem.hasDiscoveredRoom ? (int) mem.discoveredRoomX : (int) mem.lastContactX);
                    int ey = mem.hasDiscoveredHeart ? (int) mem.discoveredHeartY
                             : (mem.hasDiscoveredRoom ? (int) mem.discoveredRoomY : (int) mem.lastContactY);
                    if (ex <= 2 || ey <= 2) continue;
                    int dTileEn = std::abs(cx - ex) + std::abs(cy - ey);
                    int dHeartEn = std::abs((int) heart->x - ex) + std::abs((int) heart->y - ey);
                    if (dTileEn < dHeartEn) return false;
                }
            }
            if (dHeart <= 14) {
                // Tile is right next to/behind our Heart: check if it is on the rear side away from active fight!
                safeRearOfHeart = true;
                if (tactics.lastFightAnchorTick > 0u && tick >= tactics.lastFightAnchorTick
                    && (tick - tactics.lastFightAnchorTick) <= 600u
                    && tactics.lastFightAnchorX > 2u && tactics.lastFightAnchorY > 2u) {
                    int dTileF = std::abs(cx - (int) tactics.lastFightAnchorX) + std::abs(cy - (int) tactics.lastFightAnchorY);
                    int dHeartF = std::abs((int) heart->x - (int) tactics.lastFightAnchorX)
                                  + std::abs((int) heart->y - (int) tactics.lastFightAnchorY);
                    if (dTileF + 2 < dHeartF) safeRearOfHeart = false;  // Exposed on the frontline side!
                }
            }
        }
        // Strictly fair visGrid visibility check: tight r<=6 right behind Heart, strict r<=14 on exposed/forward side!
        int visW = 0, visH = 0;
        const std::vector<uint8_t> &vis = getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);
        int enRad = safeRearOfHeart ? 6 : 14;
        if (countFairEnemyCombatNearTile(cp, vis, visW, visH, cx, cy, enRad) > 0) {
            return false;
        }
        // Reject active combat HotPoints (r<=5 behind Heart, strict r<=12 on forward/exposed side)!
        HotPoint localHot[16];
        const HotPoint *hpPtr = preHot;
        int hpCnt = preHotCount;
        if (!hpPtr || hpCnt < 0) {
            hpCnt = collectHotPoints(cp, localHot, 16);
            hpPtr = localHot;
        }
        int hotRad = safeRearOfHeart ? 5 : 12;
        for (int i = 0; i < hpCnt; ++i) {
            if (std::max(std::abs(cx - (int) hpPtr[i].x), std::abs(cy - (int) hpPtr[i].y)) <= hotRad) {
                return false;
            }
        }
        // Reject tiles near recent active frontline fight anchor (< 600t ago)!
        if (tactics.lastFightAnchorTick > 0u && tick >= tactics.lastFightAnchorTick
            && (tick - tactics.lastFightAnchorTick) <= 600u
            && tactics.lastFightAnchorX > 2u && tactics.lastFightAnchorY > 2u) {
            if (std::max(std::abs(cx - (int) tactics.lastFightAnchorX),
                         std::abs(cy - (int) tactics.lastFightAnchorY)) <= hotRad) {
                return false;
            }
        }
        // Reject active dig-danger / firing zones!
        if (isTileInDigDangerZone(tactics, cx, cy, tick, safeRearOfHeart ? 4 : 8)
            || isTileOrWorkPosInFiringZone(tactics, cx, cy, tick)) {
            return false;
        }
        // Reject tiles right next to fairly discovered enemy rooms / Hearts (enemyMemory[] only, zero maphack!)
        for (int ei = 0; ei < 16; ++ei) {
            const auto &mem = tactics.enemyMemory[ei];
            if (!mem.seen) continue;
            if (mem.hasDiscoveredRoom
                && std::max(std::abs(cx - (int) mem.discoveredRoomX),
                            std::abs(cy - (int) mem.discoveredRoomY)) <= 10) {
                return false;
            }
            if (mem.hasDiscoveredHeart
                && std::max(std::abs(cx - (int) mem.discoveredHeartX),
                            std::abs(cy - (int) mem.discoveredHeartY)) <= 12) {
                return false;
            }
        }
        return true;
    }

    // Verified against Data/editor/Terrain.kwd (MyTerrainDataObj::_flags at +0x17B):
    // bit 0 (0x01) = solid wall/rock/gold/gems/reinforced wall
    // bit 1 (0x02) = water/lava/impenetrable/gems barrier
    // bit 3 (0x08) = diggable
    bool isTerrainSolid(const dk2::MyTerrainDataObj *td) {
        return td == nullptr || (td->_flags & 0x01) != 0;
    }

    bool isTerrainWalkableFloor(const dk2::MyTerrainDataObj *td) {
        return td != nullptr && (td->_flags & 0x03) == 0;
    }

    bool isImpWalkableFloorOrBridge(dk2::CWorld *world, const dk2::MyMapElement *me) {
        if (!world || !me) return false;
        dk2::MyTerrainDataObj *td = world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
        if (isTerrainWalkableFloor(td)) return true;
        uint16_t rt = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
        if (isValidRoomTag(rt)) {
            const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rt];
            if (br && !br->destroyed && !br->beingDeleted
                && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                return true;
            }
        }
        return false;
    }

    bool isTerrainPassableOrBridgeable(const dk2::MyTerrainDataObj *td, uint8_t terrIdx, bool canBridge) {
        if (!td || (td->_flags & 0x01) != 0) return false;
        if ((td->_flags & 0x02) != 0) {
            return canBridge && (terrIdx == kTerrainWater || terrIdx == kTerrainLava);
        }
        return true;
    }

    bool isProtectedChokeWall(const PlayerTactics *tactics, int x, int y) {
        if (!tactics) return false;
        for (const PlayerTactics::ChokepointTile &cpTile : tactics->chokepoints) {
            if (cpTile.role != 1 && cpTile.role != 2) continue;
            if (std::max(std::abs((int) cpTile.x - x), std::abs((int) cpTile.y - y)) <= 1) {
                return true;
            }
        }
        return false;
    }

    bool isSkeletonCreature(const dk2::CCreature *c) {
        return c && (c->typeId == 9 || c->typeId == 37);
    }

    bool isWarlockCreature(const dk2::CCreature *c) {
        return c && (c->typeId == 5 || c->typeId == 34);
    }

    bool isMistressCreature(const dk2::CCreature *c) {
        return c && (c->typeId == 4 || c->typeId == 38);
    }

    bool isBileDemonCreature(const dk2::CCreature *c) {
        return c && (c->typeId == 3 || c->typeId == 41);
    }

    bool isVampireCreature(const dk2::CCreature *c) {
        return c && (c->typeId == 8 || c->typeId == 42);
    }

    bool isDarkAngelCreature(const dk2::CCreature *c) {
        return c && (c->typeId == 23 || c->typeId == 44);
    }

    // v22.6: Verified DK2 1.7 Good/Hero creature classifications from Data/editor/Creatures.kwd
    bool isHeroBossCreature(const dk2::CCreature *c) {
        if (!c) return false;
        uint8_t t = c->typeId;
        return t == 2 /*PrinceTristran*/ || t == 21 /*KingReginald*/ || t == 26 /*PrinceFelix*/
               || t == 28 /*StoneKnight*/ || t == 29 /*LordOfTheLand*/ || t == 30 /*RoyalGuard*/
               || t == 31 /*PrinceBalder*/;
    }

    bool isHeroEliteTank(const dk2::CCreature *c) {
        if (!c) return false;
        uint8_t t = c->typeId;
        return t == 13 /*Knight*/ || t == 15 /*Giant*/ || t == 25 /*Guard*/ || isHeroBossCreature(c);
    }

    bool isHeroWizard(const dk2::CCreature *c) {
        return c && c->typeId == 16;
    }

    bool isHeroMonk(const dk2::CCreature *c) {
        return c && c->typeId == 19;
    }

    bool isConvertedHeroFighter(const dk2::CCreature *c) {
        if (!c) return false;
        uint8_t t = c->typeId;
        return t == 2 || t == 13 || t == 15 || t == 16 || t == 17 || t == 18 || t == 19 || t == 20
               || t == 21 || t == 25 || t == 26 || t == 28 || t == 29 || t == 30 || t == 31;
    }

    int heroConversionTier(uint8_t t) {
        if (t == 2 || t == 21 || t == 26 || t == 28 || t == 29 || t == 30 || t == 31) return 8;
        if (t == 13 || t == 15 || t == 16 || t == 19) return 5;
        if (t == 17 || t == 20 || t == 25) return 3;
        if (t == 18) return 1;
        return 0;
    }

    bool isWorkshopSpecialist(const dk2::CCreature *c) {
        return c && (c->typeId == 10 || c->typeId == 35 || c->typeId == 3 || c->typeId == 41);
    }

    bool creatureHasJob(const dk2::CCreature *creature, uint8_t jobId) {
        if (!creature || !creature->creatureData) return false;
        uint8_t count = std::min<uint8_t>(creature->creatureData->f78B, 3u);
        for (uint8_t i = 0; i < count; ++i) {
            if (creature->creatureData->mcd4_1[i * 6 + 5] == jobId) return true;
        }
        return false;
    }

    int creaturePrayerMana(const dk2::CCreature *creature) {
        if (!creature || !creature->creatureData) return 0;
        return (int) creature->creatureData->f6A2;
    }

    bool playerHasPendingResearch(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->cplayer || !cp->world) return false;
        return countPendingResearch(cp->world, cp->cplayer) > 0;
    }

    int playerNetManaPerSecond(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->cplayer) return 0;
        return cp->cplayer->fun_4C1770();
    }

    int impUpkeepPerSecond(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->world) return 0;
        dk2::MyKeeperSpellDataObj *data = getKeeperSpellData(cp->world, kSpellCreateImp);
        return data ? std::max(0, (int) (uint16_t) data->f5C) : 0;
    }

    int playerActiveImpTaskCount(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->cplayer || !cp->cplayer->taskStack) return 0;
        const dk2::MyTaskStack *ts = cp->cplayer->taskStack;
        if (!ts->opened) return 0;
        if (patch::smart_ai::smartManaArbitrage()) {
            PlayerTactics *tactics = findTactics(cp);
            if (tactics && tactics->impTasksStalled) return 0;
        }
        int total = 0;
        for (int i = 0; i < 17; ++i) {
            total += (int) ts->numberInTaskList[i];
        }
        return std::max(0, total);
    }

    bool isTempleManaRecoveryActive(dk2::MyComputerPlayer *cp, bool hysteresisHold) {
        if (!cp || !cp->cplayer) return false;
        int maxMana = cp->cplayer->maxMana;
        int manaPct = (maxMana > 0)
                      ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / maxMana), 0, 100)
                      : 100;
        int threshold = patch::smart_ai::templeManaBelowPercent();
        if (hysteresisHold) threshold = std::min(95, threshold + 20);
        int netMana = playerNetManaPerSecond(cp);
        int lowRegenMark = hysteresisHold ? 110 : 80;
        return (maxMana > 0 && manaPct < threshold) || (netMana < lowRegenMark && manaPct < 85);
    }

    // v29.0 A14-5: Single shared Temple prayer predicate with 15% hysteresis (used by BOTH
    // smart_ai_workers.cpp sending to Temple AND smart_ai_rooms.cpp holding against CombatPit pull -> 0 ping-pong!).
    bool isCreatureAllowedToPrayNow(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                                    dk2::CCreature *c, bool hysteresisHold, bool freePitExists) {
        if (!cp || !cp->cplayer || !c || !c->creatureData) return false;
        if (c->cstate.anger.state > 0) return true;  // Always allow angry minions to calm down in Temple!
        int prayMana = creaturePrayerMana(c);
        if (prayMana <= 0) return false;
        int pitMaxLvl = std::min(8, patch::smart_ai::arenaMaxLevel());
        bool isSpecialistPrayer = ((int) c->level >= pitMaxLvl)
                                  || isHeroMonk(c)
                                  || isDarkAngelCreature(c)
                                  || (isWarlockCreature(c) && !playerHasPendingResearch(cp));
        if (isSpecialistPrayer || !freePitExists) {
            return isTempleManaRecoveryActive(cp, hysteresisHold);
        }
        // Under-leveled fighter (Lv < 8) while a free CombatPit exists: ONLY pray under genuine mana deficit,
        // and NEVER steal the last sparring pair (<= 2 available trainees) from an empty CombatPit!
        if (freePitExists && !isSpecialistPrayer) {
            int freeTrainees = 0;
            uint16_t myTagP = cp->cplayer->f0_tagId;
            for (dk2::CCreature *fc : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(fc) || !fc->_belongsTo((int16_t) myTagP)) continue;
                if ((int) fc->level >= pitMaxLvl) continue;
                if (isProtectedResearcher(cp, fc) || isProtectedWorkshopCrafter(cp, fc)) continue;
                if (fc->typeId == 7u || fc->typeId == 12u) continue;
                if (isValidRoomTag(fc->roomId)) {
                    const dk2::CRoom *frm = (const dk2::CRoom *) dk2::sceneObjects[fc->roomId];
                    if (frm && frm->typeId == CRoom_typeId_Temple && fc != c) continue;
                }
                ++freeTrainees;
            }
            if (freeTrainees <= 2) {
                PlayerTactics *mutTacP = findTactics(cp);
                uint32_t tkP = cp->world ? cp->world->getGameTick() : 0u;
                if (mutTacP && (mutTacP->lastPrayYieldPitLogTick == 0u || tkP < mutTacP->lastPrayYieldPitLogTick
                                || (tkP - mutTacP->lastPrayYieldPitLogTick) >= 300u)) {
                    mutTacP->lastPrayYieldPitLogTick = tkP;
                    aiLog("[smart_ai] role-micro: player=%d tick=%u tag=%d(lv=%d) yielded temple-pray to CombatPit "
                          "(freeTrainees=%d<=2) [e9-pray-yield-pit]",
                          (int) myTagP, tkP, (int) c->f0_tagId, (int) c->level, freeTrainees);
                }
                return false;
            }
        }
        int maxMana = cp->cplayer->maxMana;
        int manaPct = (maxMana > 0)
                      ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / maxMana), 0, 100)
                      : 100;
        int netMana = playerNetManaPerSecond(cp);
        bool isDarkTemplar = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::DarkTemplar);
        int pctGate = hysteresisHold ? 40 : 25;
        int netGate = hysteresisHold ? 320 : 250;
        if (manaPct < pctGate || (netMana < netGate && manaPct < (hysteresisHold ? 65 : 50))) {
            return true;
        }
        if (isDarkTemplar && cp->cplayer->mana < (hysteresisHold ? 115000 : 105000)
            && manaPct < (hysteresisHold ? 65 : 55)) {
            return true;
        }
        return false;
    }

    bool isCreatureEligibleForSmartTraining(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                                            uint32_t tick) {
        if (!cp || !cp->cplayer || !creature || !creature->creatureData) return false;
        if (!isLivingCombatCreature(creature)) return false;
        if ((creature->creatureData->flags & 0x4000) != 0) return false;
        if (!creature->_belongsTo(cp->cplayer->f0_tagId)) return false;
        if (cp->cplayer->hasThingInHand(creature->f0_tagId)) return false;
        if (creature->isInBattleFlag != 0) return false;
        // v29.0 Stage 1 (#7): Never send Lv 8+ (or >= config arenaMaxLevel) veterans back into CombatPit/Training!
        int pitMaxLvl = std::min(8, patch::smart_ai::arenaMaxLevel());
        if (pitMaxLvl > 0 && (int) creature->level >= pitMaxLvl) return false;
        // v29.0 hotfix + A13-1: Detect living fighters inside TrainingRoom BEFORE the
        // droppedToDoJobId / 90t drop-lockout checks!
        //  - Under rebalanced Training (1.5x Pit Lv1-4) + healthy gold: keep non-filler Lv1-3 training safely
        //    to Lv4, then IMMEDIATELY promote Lv4 graduates into CombatPit (Lv4->8)!
        //  - Under vanilla Training (or tight gold, or Goblin/Firefly fillers): immediately promote to CombatPit!
        bool inTrainingRoom = false;
        bool inGuardPostPeace = false;
        if (isValidRoomTag(creature->roomId)) {
            const dk2::CRoom *curRmPre = (const dk2::CRoom *) dk2::sceneObjects[creature->roomId];
            if (curRmPre && curRmPre->typeId == kRoomTraining) {
                PlayerTactics *tTrPre = findTactics(cp);
                bool stayInTraining = (isSkeletonCreature(creature)
                                       && !canSkeletonEnterCombatPit(cp, tTrPre, creature))
                                      || (isVampireCreature(creature) && (int) creature->level < 4);
                if (stayInTraining) return false;
                inTrainingRoom = true;
            } else if (curRmPre && curRmPre->typeId == CRoom_typeId_GuardPost) {
                // v29.0 A16-7: Anyone wandering/standing on GuardPost in peacetime goes to CombatPit!
                // (Only keep Lv4+ Dark Elf on post when an enemy has already been contacted!)
                PlayerTactics *tGpPre = findTactics(cp);
                bool keepVeteranElf = (creature->typeId == 6u && (int) creature->level >= 4
                                       && tGpPre && tGpPre->situation.observedEnemyContacts > 0);
                if (!keepVeteranElf && (!tGpPre || !tGpPre->situation.heartInDanger) && !hasRealCombatImpl(cp)) {
                    inGuardPostPeace = true;
                }
            }
        }
        bool canPromoteFromTraining = false;
        if (inTrainingRoom || inGuardPostPeace) {
            dk2::CRoom *pitChk = nullptr;
            if (cp->cplayer->findRoomOfType((char) kRoomCombatPit, &pitChk) != 0
                && pitChk && !pitChk->destroyed && !pitChk->beingDeleted
                && pitChk->functional != 0 && pitChk->size >= 12u) {
                canPromoteFromTraining = true;
            }
        }
        // v29.0 A16-120: Evaluate surplus Lv1-3 Warlock (from Library) and BileDemon (from Workshop)
        // CombatPit promotions BEFORE L882 droppedToDoJobId != 0! Otherwise AI-seated Warlocks keep
        // droppedToDoJobId == kJobResearch forever and NEVER enter CombatPit until first CTA!
        bool canPromoteWarlockFromLib = false;
        bool canPromoteBileFromWksp = false;
        if ((int) creature->level <= 3 && isValidRoomTag(creature->roomId)) {
            const dk2::CRoom *curRmJob = (const dk2::CRoom *) dk2::sceneObjects[creature->roomId];
            if (curRmJob && !curRmJob->destroyed && !curRmJob->beingDeleted) {
                if (curRmJob->typeId == CRoom_typeId_Library
                    && patch::smart_ai::arenaWarlockResearchSynergy()
                    && (isWarlockCreature(creature) || isHeroWizard(creature))) {
                    PlayerTactics *tLibPre = findTactics(cp);
                    int minKeepPre = playerHasPendingResearch(cp)
                                     ? computeDesiredLibraryResearchers(cp, tLibPre) : 0;
                    if (countActiveResearchers(cp->cplayer) > minKeepPre) {
                        dk2::CRoom *pitW = nullptr;
                        if (cp->cplayer->findRoomOfType((char) kRoomCombatPit, &pitW) != 0
                            && pitW && !pitW->destroyed && !pitW->beingDeleted
                            && pitW->functional != 0 && pitW->size >= 12u) {
                            canPromoteWarlockFromLib = true;
                        }
                    }
                } else if (curRmJob->typeId == CRoom_typeId_Workshop && isBileDemonCreature(creature)) {
                    int totCraftPre = (int) cp->cplayer->GetNumberOfCreaturesOfType(10u)
                                      + (int) cp->cplayer->GetNumberOfCreaturesOfType(35u)
                                      + (int) cp->cplayer->GetNumberOfCreaturesOfType(3u)
                                      + (int) cp->cplayer->GetNumberOfCreaturesOfType(41u);
                    if (totCraftPre >= 2) {
                        dk2::CRoom *pitB = nullptr;
                        if (cp->cplayer->findRoomOfType((char) kRoomCombatPit, &pitB) != 0
                            && pitB && !pitB->destroyed && !pitB->beingDeleted
                            && pitB->functional != 0 && pitB->size >= 12u) {
                            canPromoteBileFromWksp = true;
                        }
                    }
                }
            }
        }
        // v29.0 A16-42 (Portal -> Arena Express with strict Lair free-bed guarantee!):
        // Detect brand-new Portal arrivals (in Entrance or making-home utilityNewState==80, never dropped yet)
        // when BOTH a working CombatPit (>=12) AND a functional Lair with >=1 free bed exist!
        bool isFreshPortalExpress = false;
        if (creature->cstate.currentStateId != 0x4C && (int) creature->level <= 2
            && creature->typeId != 7u && creature->typeId != 12u
            && !isSkeletonCreature(creature)) {
            uint32_t stP = creature->cstate.currentStateId;
            // v29.0 A16-134 (BIN 0x00476D30): utilityNewState (+0xDF) is ONLY live during transit states st=6..9!
            bool atEntranceOrMakingHome = (stP >= 6u && stP <= 9u && creature->cstate.utilityNewState == 80);
            if (!atEntranceOrMakingHome && isValidRoomTag(creature->roomId)) {
                const dk2::CRoom *curRmP = (const dk2::CRoom *) dk2::sceneObjects[creature->roomId];
                if (curRmP && curRmP->typeId == CRoom_typeId_Entrance) {
                    atEntranceOrMakingHome = true;
                }
            }
            if (!atEntranceOrMakingHome && creature->lairId == 0u && creature->lastDroppedCounter == 0u) {
                atEntranceOrMakingHome = true;
            }
            if (atEntranceOrMakingHome) {
                bool pitOkP = false;
                bool lairFreeP = false;
                forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *rm) {
                    if (!rm || rm->destroyed || rm->beingDeleted || rm->functional == 0) return;
                    if (rm->typeId == CRoom_typeId_CombatPit && rm->size >= 12u) pitOkP = true;
                    if (rm->typeId == CRoom_typeId_unk_2 && rm->usedCapacity < rm->totalCapacity) lairFreeP = true;
                });
                if (pitOkP && lairFreeP) {
                    isFreshPortalExpress = true;
                }
            }
        }
        // v29.0 A16-134: Respect droppedToDoJobId != 0 ONLY when the creature is actually inside an active
        // productive job room (Library w/ pending research, Workshop w/ queue, or Temple), NEVER let stale
        // droppedToDoJobId lock out an idle fighter standing in Lair/Heart/Corridor/empty Workshop!
        bool inActiveJobRoom = false;
        if (creature->cstate.droppedToDoJobId != 0 && isValidRoomTag(creature->roomId)) {
            const dk2::CRoom *curRmD = (const dk2::CRoom *) dk2::sceneObjects[creature->roomId];
            if (curRmD && !curRmD->destroyed && !curRmD->beingDeleted) {
                if ((curRmD->typeId == CRoom_typeId_Library && playerHasPendingResearch(cp))
                    || (curRmD->typeId == CRoom_typeId_Workshop && cp->cplayer->manufactures.numberOfUsedItems > 0)
                    || curRmD->typeId == CRoom_typeId_Temple) {
                    inActiveJobRoom = true;
                }
            }
        }
        // v30.0 Wave E7-6: Fast 50t re-entry (>40t drop-stun!) strictly for truly Idle fighters outside
        // Library/Workshop/active-job/moodCareCooldowns when a functional >=4x4 CombatPit exists!
        bool fastIdlePitReentry = false;
        if (!canPromoteFromTraining && !inActiveJobRoom && creature->cstate.sub_478A20() == 5) {
            uint16_t myTagElig = cp->cplayer->f0_tagId;
            if (!isCreatureInOwnLibrary(cp->world, myTagElig, creature)
                && !isCreatureInOwnWorkshop(cp->world, myTagElig, creature)) {
                PlayerTactics *tElig = findTactics(cp);
                bool onMoodCd = (tElig != nullptr
                                 && wasTagOnCooldown(tElig->moodCareCooldowns, 16, creature->f0_tagId, tick, 240u));
                bool quietPeaceElig = (!tElig || tElig->adaptedPressureLevel < 1);
                if (!onMoodCd && quietPeaceElig) {
                    dk2::CRoom *pitElig = nullptr;
                    if (cp->cplayer->findRoomOfType((char) kRoomCombatPit, &pitElig) != 0
                        && pitElig && !pitElig->destroyed && !pitElig->beingDeleted
                        && pitElig->functional != 0 && pitElig->size >= 16u) {
                        fastIdlePitReentry = true;
                    }
                }
            }
        }
        // v27.0 + v29.0 A16-7 + A16-42 + v30.0 Wave E7-6: Drop lockout 90t (50t idle Pit re-entry;
        // 40t for Training/GuardPost; 0t for never-dropped Portal Express!).
        uint32_t minDropAgeTicks = (isFreshPortalExpress && creature->lastDroppedCounter == 0u)
                                   ? 0u
                                   : (canPromoteFromTraining ? 40u : (fastIdlePitReentry ? 50u : 90u));
        if (minDropAgeTicks > 0u && tick > minDropAgeTicks && creature->lastDroppedCounter <= minDropAgeTicks) return false;
        if (!canPromoteFromTraining && !canPromoteWarlockFromLib && !canPromoteBileFromWksp
            && !isFreshPortalExpress && inActiveJobRoom) {
            return false;
        }
        if ((creature->stateFlags & 0x00208001u) != 0) return false;  // InHand | CombatPitFighter | CreatureDying
        if (creature->cstate.currentStateId == 0x4C
            || creature->cstate.currentStateId == 51
            || creature->cstate.currentStateId == 52
            || creature->cstate.currentStateId == 193
            || isUnconsciousBody(creature)) {
            return false;
        }
        if (creature->fun_48F350()) return false;  // leaving / rebelling
        if (creature->cstate.anger.state >= 2 || creature->paymentAttempts >= 2) return false;
        if (creature->fun_4888C0_checkState()) return false;
        if (!creature->fun_45A6D0(0)) return false;
        // v29.0 A16-121: Unified basic-need protection (eat/Hatchery, sleep/Lair, Payday/Treasury)
        if (isCreatureSatisfyingBasicNeed(cp, creature)) return false;
        if (patch::smart_ai::isWoundedRecoveryActive(cp, creature)) return false;
        if (isValidRoomTag(creature->roomId)) {
            const dk2::CRoom *curRoom = (const dk2::CRoom *) dk2::sceneObjects[creature->roomId];
            // v28.0 Phase F3: For CombatPit, skip ONLY active pit fighters (0x8000 or inBattle) —
            // allow idle rim spectators standing on the CombatPit edge to be dropped straight into the Pit!
            if (curRoom && curRoom->typeId == kRoomCombatPit
                && ((creature->stateFlags & 0x00008000u) != 0u || creature->isInBattleFlag != 0)) {
                return false;
            }
            if (patch::smart_ai::smartRoleMicro()) {
                if (curRoom && curRoom->typeId == CRoom_typeId_Library
                    && creatureHasJob(creature, kJobResearch)
                    && playerHasPendingResearch(cp)) {
                    // v29.0 A16-43/44 + A16-120: Reuse unified canPromoteWarlockFromLib SSOT!
                    if (!canPromoteWarlockFromLib) {
                        return false;
                    }
                }
                if (curRoom && curRoom->typeId == CRoom_typeId_Temple
                    && patch::smart_ai::templeManaMicro()) {
                    PlayerTactics *tPrayChk = findTactics(cp);
                    dk2::CRoom *pitFreeChk = nullptr;
                    bool hasFreePitPray = (cp->cplayer->findRoomOfType((char) kRoomCombatPit, &pitFreeChk) != 0
                                           && pitFreeChk && !pitFreeChk->destroyed && !pitFreeChk->beingDeleted
                                           && pitFreeChk->functional != 0 && pitFreeChk->size >= 12u
                                           && roomHasFreeSpot(pitFreeChk));
                    if (isCreatureAllowedToPrayNow(cp, tPrayChk, creature, true, hasFreePitPray)) {
                        return false;
                    }
                }
            }
        }
        int effMaxTrainLvl = patch::smart_ai::arenaMaxLevel();
        // v28.0 Phase E (E4): Exclude Elites (32/33) from filler cap — only normal Goblin(7)/Firefly(12)!
        if (patch::smart_ai::smartArenaMastery()
            && !isSkeletonCreature(creature)
            && creature->typeId != 7
            && creature->typeId != 12
            && cp->cplayer->maxMana > 0
            && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 40) {
            effMaxTrainLvl = std::max(effMaxTrainLvl, 7);
        }
        if ((int) creature->level >= effMaxTrainLvl) return false;
        return true;
    }

    int effectiveManaReserve(dk2::MyComputerPlayer *cp) {
        int reserve = patch::smart_ai::spellMinMana();
        if (patch::smart_ai::smartResourceManagement() && cp && cp->cplayer && cp->cplayer->maxMana > 0) {
            int pctReserve = (int) ((int64_t) cp->cplayer->maxMana
                                    * patch::smart_ai::manaReservePercent() / 100);
            reserve = std::max(reserve, pctReserve);
        }
        return reserve;
    }

    bool findCreateGoldTile(dk2::MyComputerPlayer *cp, dk2::Vec3i &outPos,
                            uint16_t &outTileX, uint16_t &outTileY) {
        if (!cp || !cp->cplayer || !cp->world) return false;
        uint16_t myTag = cp->cplayer->f0_tagId;
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        auto tryTile = [&](int tx, int ty, bool requireCleanFloor) -> bool {
            if (tx < 1 || ty < 1) return false;
            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) return false;
            if (requireCleanFloor) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag || me->sub_454110()) return false;
                uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                if (rTag != 0u && isValidRoomTag(rTag)) {
                    const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[rTag];
                    if (rm && rm->typeId != CRoom_typeId_Treasury && rm->typeId != CRoom_typeId_DungeonHeart) return false;
                }
                dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                if (!isTerrainWalkableFloor(td)) return false;
            }
            dk2::Vec3i cand = {(tx << 12) + 2048, (ty << 12) + 2048, 0};
            if (cp->cplayer->sub_4BB8A0(kSpellCreateGold, (int) (uintptr_t) &cand, 0)) {
                outPos = cand;
                outTileX = (uint16_t) tx;
                outTileY = (uint16_t) ty;
                return true;
            }
            return false;
        };

        auto goldOnTile = [&](int tx, int ty, dk2::CRoom *rm) -> int {
            if (!rm) return 0;
            int sum = 0;
            uint16_t oTag = rm->objectList;
            for (int g = 0; g < 96 && oTag > 0u && oTag < 4096u && dk2::sceneObjectsPresent[oTag]; ++g) {
                dk2::CThing *th = (dk2::CThing *) dk2::sceneObjects[oTag];
                if (!th || th->fE_type != 2) break;
                dk2::CObject *obj = (dk2::CObject *) th;
                uint16_t nextO = obj->roomNode.y;
                if (obj->typeObj && (obj->typeObj->flags & 0x40) != 0
                    && (int) (obj->f16_pos.x >> 12) == tx && (int) (obj->f16_pos.y >> 12) == ty) {
                    sum += std::max(0, obj->unionData.l40_gold.goldHeld);
                }
                if (nextO == oTag) break;
                oTag = nextO;
            }
            return sum;
        };

        // v28.0 Phase F7: PRIORITY 1 — Owned Treasury slab with free gold capacity (< 2000g on slab)
        // so Create Gold credits cp->cplayer->money INSTANTLY (never sitting uncounted on plain floor!).
        dk2::CRoom *heartRoom = nullptr;
        int totalTreasurySlabs = 0;
        int bestTrsX = -1, bestTrsY = -1, bestTrsGold = INT32_MAX;
        int partialTrsX = -1, partialTrsY = -1, partialTrsGold = INT32_MAX;
        uint16_t roomTag = cp->cplayer->roomList;
        for (int guard = 0; guard < 128 && isValidRoomTag(roomTag); ++guard) {
            dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
            uint16_t nextTag = room->playerRoomListNodeY;
            if (!room->destroyed && !room->beingDeleted && room->playerId == myTag) {
                if (room->typeId == CRoom_typeId_DungeonHeart) {
                    heartRoom = room;
                } else if (room->typeId == CRoom_typeId_Treasury) {
                    totalTreasurySlabs += (int) room->size;
                    dk2::Pos2ub loc = room->firstSlab;
                    for (int s = 0; s < 64 && (loc.x || loc.y); ++s) {
                        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                        dk2::MyMapElement *me = cp->world->v_getMapElem((int) loc.x, (int) loc.y);
                        if (!me) break;
                        if ((me->_roomIdFFF & 0x0FFFu) == room->f0_tagId) {
                            int gHere = goldOnTile((int) loc.x, (int) loc.y, room);
                            // v28.0 Phase F8 (#36): <= 2000g fits full +1000g cleanly; keep < 3000g fallback
                            // so no dead zone exists between 2000*slabs+15k and 3000*slabs+16k!
                            if (gHere <= 2000 && gHere < bestTrsGold) {
                                dk2::Vec3i probe = {((int) loc.x << 12) + 2048, ((int) loc.y << 12) + 2048, 0};
                                if (cp->cplayer->sub_4BB8A0(kSpellCreateGold, (int) (uintptr_t) &probe, 0)) {
                                    bestTrsGold = gHere;
                                    bestTrsX = (int) loc.x;
                                    bestTrsY = (int) loc.y;
                                    if (gHere == 0) break;
                                }
                            } else if (gHere > 2000 && gHere < 3000 && gHere < partialTrsGold) {
                                dk2::Vec3i probe = {((int) loc.x << 12) + 2048, ((int) loc.y << 12) + 2048, 0};
                                if (cp->cplayer->sub_4BB8A0(kSpellCreateGold, (int) (uintptr_t) &probe, 0)) {
                                    partialTrsGold = gHere;
                                    partialTrsX = (int) loc.x;
                                    partialTrsY = (int) loc.y;
                                }
                            }
                        }
                        if (me->nextSlab.x == loc.x && me->nextSlab.y == loc.y) break;
                        loc = me->nextSlab;
                    }
                }
            }
            if (nextTag == roomTag) break;
            roomTag = nextTag;
        }
        if (bestTrsX > 0 && bestTrsY > 0 && tryTile(bestTrsX, bestTrsY, false)) {
            return true;
        }
        if (partialTrsX > 0 && partialTrsY > 0 && tryTile(partialTrsX, partialTrsY, false)) {
            return true;
        }

        // PRIORITY 2 — Dungeon Heart room slab (holds up to 16,000g directly in cp->cplayer->money!)
        if (heartRoom && !heartRoom->destroyed) {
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
            if (heartGold <= 15000) {
                dk2::Pos2ub loc = heartRoom->firstSlab;
                for (int s = 0; s < 16 && (loc.x || loc.y); ++s) {
                    if (!cp->world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
                    dk2::MyMapElement *me = cp->world->v_getMapElem((int) loc.x, (int) loc.y);
                    if (!me) break;
                    if ((me->_roomIdFFF & 0x0FFFu) == heartRoom->f0_tagId
                        && tryTile((int) loc.x, (int) loc.y, false)) {
                        return true;
                    }
                    if (me->nextSlab.x == loc.x && me->nextSlab.y == loc.y) break;
                    loc = me->nextSlab;
                }
            }
        }

        // PRIORITY 3 (ONLY when both Treasury & Heart are FULL!): clean floor stash in ring r=2..3 around Heart!
        int vaultCap = totalTreasurySlabs * 3000 + 16000;
        if (heart && cp->cplayer->money + 1000 >= vaultCap) {
            for (int r = 2; r <= 3; ++r) {
                for (int dy = -r; dy <= r; ++dy) {
                    for (int dx = -r; dx <= r; ++dx) {
                        if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                        if (tryTile((int) heart->x + dx, (int) heart->y + dy, true)) return true;
                    }
                }
            }
        }
        return false;
    }

    bool findCreateImpTile(dk2::MyComputerPlayer *cp, dk2::Vec3i &outPos,
                           uint16_t &outTileX, uint16_t &outTileY) {
        if (!cp || !cp->cplayer || !cp->world) return false;
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart) return false;
        HotPoint hotPoints[16];
        int hotCount = patch::smart_ai::impManaDiscipline()
                       ? collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])))
                       : 0;
        // v18.3/v22.9: Search up to r=10 around Heart strictly away from hotPoints (6 tiles),
        // then if imps <= 6 fallback to r=1..6 with tight hotRadius=2 so dynamic-imp NEVER fails no-valid-tile!
        for (int pass = 0; pass < 2; ++pass) {
            if (pass == 1 && cp->cplayer->GetNumberOfCreaturesOfType(1u) > 6u) break;
            int maxR = (pass == 0) ? 10 : 6;
            int hotR = (pass == 0) ? 6 : 2;
            for (int r = 1; r <= maxR; ++r) {
                for (int dy = -r; dy <= r; ++dy) {
                    for (int dx = -r; dx <= r; ++dx) {
                        if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                        int tx = (int) heart->x + dx;
                        int ty = (int) heart->y + dy;
                        if (tx < 1 || ty < 1) continue;
                        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                        if (hotCount > 0
                            && isTileNearAnyHotPoint((uint16_t) tx, (uint16_t) ty, hotPoints, hotCount, hotR)) {
                            continue;
                        }
                        dk2::Vec3i cand = {(tx << 12) + 2048, (ty << 12) + 2048, 0};
                        if (cp->cplayer->sub_4BB8A0(kSpellCreateImp, (int) (uintptr_t) &cand, 0)) {
                            outPos = cand;
                            outTileX = (uint16_t) tx;
                            outTileY = (uint16_t) ty;
                            return true;
                        }
                    }
                }
            }
        }
        return false;
    }

    void recordImpSpawnTick(PlayerTactics &tactics, uint32_t tick) {
        tactics.impSpawnTicks[tactics.impSpawnTickNext & 7u] = tick;
        tactics.impSpawnTickNext = (tactics.impSpawnTickNext + 1u) & 7u;
    }

    bool updateAndCheckImpManaDiscipline(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                         uint32_t tick, int currentImps, bool isEmergency,
                                         bool fighting, const char *&outReason, int &outLosses300) {
        outReason = nullptr;
        outLosses300 = 0;
        if (!patch::smart_ai::impManaDiscipline() || !cp || !cp->cplayer) return true;
        if (!g_aiState.impDisciplineInitLogged) {
            g_aiState.impDisciplineInitLogged = true;
            aiLog("[smart_ai] imp-mana-discipline enabled: minManaPct=%d%%",
                  patch::smart_ai::impDisciplineMinManaPercent());
        }

        if (tactics.prevImpCount >= 0 && currentImps < tactics.prevImpCount) {
            if (tactics.impLossWindowStartTick == 0u || tick < tactics.impLossWindowStartTick
                || (tick - tactics.impLossWindowStartTick) > 300u) {
                tactics.impLossWindowStartTick = tick;
                tactics.impLossWindowCount = 0;
            }
            tactics.impLossWindowCount += (tactics.prevImpCount - currentImps);
            tactics.lastImpLossTick = tick;
        }
        tactics.prevImpCount = currentImps;

        bool lossWindowRecent = (tactics.impLossWindowStartTick != 0u && tick >= tactics.impLossWindowStartTick
                                 && (tick - tactics.impLossWindowStartTick) <= 300u);
        outLosses300 = lossWindowRecent ? tactics.impLossWindowCount : 0;

        // Allow emergency recovery only from total worker wipeout (< 3 imps).
        if (currentImps < 3) return true;

        int recentSpawns = 0;
        for (uint32_t st : tactics.impSpawnTicks) {
            if (st != 0u && tick >= st && (tick - st) <= 300u) {
                ++recentSpawns;
            }
        }

        int maxMana = cp->cplayer->maxMana;
        int manaPct = (maxMana > 0)
                      ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / maxMana), 0, 100)
                      : 100;
        int minManaPct = patch::smart_ai::impDisciplineMinManaPercent();
        bool recentLoss = (tactics.lastImpLossTick != 0u && tick >= tactics.lastImpLossTick
                           && (tick - tactics.lastImpLossTick) <= 180u);
        bool underFire = fighting || patch::smart_ai::isSiegeCombatAlarmActive(cp) || recentLoss;

        // v14.0 Stage 2: Peaceful contact-free Opening Imp ramp (blind spot #1):
        // do not hoard 30% (60k) idle mana before reaching 10-12 Imps when no enemy exists yet.
        bool openingImpRampActive = patch::smart_ai::smartOpeningImpRamp()
                                    && tick < 3200u
                                    && !underFire
                                    && !tactics.situation.heartInDanger
                                    && countSeenEnemyContacts(tactics) == 0
                                    && currentImps < 12;
        if (openingImpRampActive) {
            minManaPct = std::min(minManaPct, 5);
        }

        // v16.0 Phase 2 + v28.0 Phase F8 (#34) + F9 (#42) + F11 (#57): Sync safe worker recovery & kill 4-Imp starvation!
        // Bypass 90t meatgrinder completely when currentImps < 5 && mana >= 12k && outLosses300 < 5 (combatCap = 4/300t
        // still throttles spawn cadence cleanly), and lower 6th Imp mana floor to 16,000 across all 5 call sites!
        bool urgentSub5ImpRelief = (outLosses300 < 5 && !tactics.situation.heartInDanger
                                    && currentImps < 5 && cp->cplayer->mana >= 12000);
        bool lowImpCombatRelief = (outLosses300 < 5 && !tactics.situation.heartInDanger
                                   && (urgentSub5ImpRelief
                                       || (currentImps < 6 && cp->cplayer->mana >= 16000)));
        bool safeWorkerRecovery = patch::smart_ai::smartImpDangerUntag()
                                  && !tactics.situation.heartInDanger
                                  && (lowImpCombatRelief
                                      || (currentImps < 8
                                          && ((!underFire && manaPct >= 20)
                                              || (underFire && manaPct >= 35 && outLosses300 < 3))));

        // v26.0 Wave 4A (#17) + F9 (#42) + F11 (#57): Keep meatgrinder brake for high Imp losses, while bypassing
        // the 90t timer completely for urgentSub5ImpRelief (<5 Imps, mana>=12k, outLosses300<5)!
        if (!urgentSub5ImpRelief && underFire && outLosses300 >= 3 && currentImps >= 3 && tactics.lastImpLossTick != 0u
            && tick >= tactics.lastImpLossTick) {
            uint32_t mgPause = lowImpCombatRelief ? 90u : (currentImps >= 4 ? 240u : 180u);
            if ((tick - tactics.lastImpLossTick) <= mgPause) {
                outReason = "recent-imp-meatgrinder";
                return false;
            }
        }
        if (!safeWorkerRecovery && outLosses300 >= 3 && tactics.lastImpLossTick != 0u
            && tick >= tactics.lastImpLossTick
            && (tick - tactics.lastImpLossTick) <= 240u && currentImps >= 4) {
            outReason = "recent-imp-meatgrinder";
            return false;
        }
        bool safeHighManaLull = (manaPct >= 55 && outLosses300 == 0 && !recentLoss);
        int combatCap = ((!tactics.situation.heartInDanger
                          && ((currentImps < 8 && manaPct >= 35)
                              || (currentImps < 6 && cp->cplayer->mana >= 16000)))
                         ? 4 : (safeHighManaLull ? 3 : 2));
        if (underFire && recentSpawns >= combatCap) {
            outReason = "combat-spawn-rate-cap";
            return false;
        }
        if (!underFire && recentSpawns >= (openingImpRampActive ? 6 : 4)) {
            outReason = "peace-spawn-rate-cap";
            return false;
        }
        if (underFire && !safeWorkerRecovery && currentImps >= 8 && manaPct < minManaPct) {
            outReason = "combat-low-mana";
            return false;
        }
        if (!isEmergency && !safeWorkerRecovery && currentImps >= 8 && manaPct < minManaPct) {
            outReason = "low-mana-preserve";
            return false;
        }
        return true;
    }

    const char *contextualStrategyModeName(PlayerTactics::RoomStrategyMode mode) {
        switch (mode) {
        case PlayerTactics::RoomStrategyMode::TechLibraryFirst: return "TechLibraryFirst";
        case PlayerTactics::RoomStrategyMode::EarlyMilitaryDefense: return "EarlyMilitaryDefense";
        case PlayerTactics::RoomStrategyMode::GoldRecoveryMode: return "GoldRecoveryMode";
        case PlayerTactics::RoomStrategyMode::BalancedExpansion: return "BalancedExpansion";
        }
        return "Unknown";
    }

    int countSeenEnemyContacts(const PlayerTactics &tactics) {
        int count = 0;
        for (int i = 0; i < 16; ++i) {
            if (tactics.enemyMemory[i].seen) ++count;
        }
        return count;
    }

    void evaluateContextualRoomStrategy(dk2::MyComputerPlayer *cp, PlayerTactics &tactics) {
        if (!cp || !cp->cplayer || !cp->world) return;
        uint32_t tick = cp->world->getGameTick();
        int money = cp->cplayer->money;
        int goldFlow = tactics.goldNetPer300Ticks;
        bool paydayTight = (patch::smart_ai::smartMacroStrategy() && tactics.paydayTight)
                           || (patch::smart_ai::smartProactiveStrategy() && tactics.proactiveCashTight);

        RoomInventory rooms;
        collectRoomInventory(cp, rooms);
        PlayerEconomyStats stats = computePlayerEconomyStats(cp->world, cp->cplayer);

        bool hasLair = (rooms.lair.rooms > 0);
        bool hasHatchery = (rooms.hatchery.rooms > 0);
        bool hasLibrary = (rooms.library.rooms > 0);
        bool hasTraining = (rooms.training.rooms > 0);
        bool hasWorkshop = (rooms.workshop.rooms > 0);
        bool hasPrison = (rooms.prison.rooms > 0);
        bool libResearchable = (cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3)
                               && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Library);
        bool hasCreateGold = (cp->cplayer->fun_4BAFA0(kSpellCreateGold) == 3);
        int contacts = countSeenEnemyContacts(tactics);
        bool threatNow = hasRealCombatImpl(cp);

        int libSlabCost = roomSlabCost(cp->world, CRoom_typeId_Library);
        int trainSlabCost = roomSlabCost(cp->world, CRoom_typeId_unk_7);
        int libCost3x3 = libSlabCost * 9;
        int trainCost3x3 = trainSlabCost * 9;

        uint32_t seedHash = ((effectiveMatchSeed(cp) ^ ((uint32_t) cp->cplayer->f0_tagId * 2654435761u)) >> 4) & 31u;
        int varTech = (int) (seedHash % 15u) - 7;
        int varMil = (int) (((seedHash >> 1) ^ 5u) % 15u) - 7;
        int varBal = (int) (((seedHash >> 2) ^ 11u) % 15u) - 7;

        int wTech = (hasLibrary || !libResearchable) ? -500 : 80;
        if (!hasLibrary && libResearchable) {
            if (hasLair && hasHatchery) wTech += 30;
            if (!hasCreateGold) wTech += 35;
            if (cp->cplayer->mana >= 15000) wTech += 25;
            if (contacts == 0) wTech += 20;
            if (threatNow) wTech -= 30;
            wTech += varTech;
        }

        int wMil = 20 + varMil;
        if (contacts > 0 || threatNow) wMil += 65;
        if (stats.combatCount < 4 && !hasTraining) wMil += 35;
        if (money >= libCost3x3 + trainCost3x3) wMil += 20;
        if (hasTraining && !hasLibrary && libResearchable) wMil -= 80;
        if (!hasLibrary && money < 6000) wMil -= 50;

        int wGold = -10;
        if (money < 2500 && goldFlow <= 0) wGold += 95;
        if (paydayTight) wGold += 60;
        if (rooms.treasury.rooms == 0 && money >= 500) wGold += 40;
        if (money >= 10000) wGold -= 30;

        int wBal = 15 + varBal;
        if (hasLibrary && hasTraining) wBal += 55;
        if (money >= 8000 && !paydayTight) wBal += 25;
        if (!hasWorkshop || !hasPrison) wBal += 20;

        PlayerTactics::RoomStrategyMode prevMode = tactics.roomStrategyMode;
        PlayerTactics::RoomStrategyMode bestMode = PlayerTactics::RoomStrategyMode::TechLibraryFirst;
        int bestW = wTech;
        const char *deferReason = "none";

        if (wGold > bestW) {
            bestW = wGold;
            bestMode = PlayerTactics::RoomStrategyMode::GoldRecoveryMode;
        }
        if (wMil > bestW) {
            bestW = wMil;
            bestMode = PlayerTactics::RoomStrategyMode::EarlyMilitaryDefense;
        }
        if (wBal > bestW) {
            bestW = wBal;
            bestMode = PlayerTactics::RoomStrategyMode::BalancedExpansion;
        }

        int curW = wTech;
        if (prevMode == PlayerTactics::RoomStrategyMode::GoldRecoveryMode) curW = wGold;
        else if (prevMode == PlayerTactics::RoomStrategyMode::EarlyMilitaryDefense) curW = wMil;
        else if (prevMode == PlayerTactics::RoomStrategyMode::BalancedExpansion) curW = wBal;

        PlayerTactics::RoomStrategyMode chosen = prevMode;
        if (!tactics.contextualModeInit) {
            tactics.contextualModeInit = true;
            tactics.lastContextualModeChangeTick = tick;
            chosen = bestMode;
        } else if (bestMode != prevMode) {
            // v26.0 Wave 4H-C (#9): Anti-flicker hysteresis on GoldRecoveryMode (entry >= 60t, exit >= 2500g or goldFlow > 0)
            bool antiFlicker60 = (tick < tactics.lastContextualModeChangeTick)
                                 || ((tick - tactics.lastContextualModeChangeTick) >= 60u);
            bool urgentGold = (bestMode == PlayerTactics::RoomStrategyMode::GoldRecoveryMode
                               && money < 1500 && goldFlow <= 0 && antiFlicker60);
            bool cooldownOk = (tick < tactics.lastContextualModeChangeTick)
                              || ((tick - tactics.lastContextualModeChangeTick) >= 180u);
            bool allowGoldExit = (prevMode != PlayerTactics::RoomStrategyMode::GoldRecoveryMode)
                                 || (money >= 2500 || goldFlow > 0);
            if (urgentGold || (cooldownOk && allowGoldExit && bestW >= curW + 15)) {
                chosen = bestMode;
                tactics.lastContextualModeChangeTick = tick;
            }
        }
        tactics.roomStrategyMode = chosen;

        int baseReserve = patch::smart_ai::libraryReserveGold();
        int effReserve = 0;
        if (!hasLibrary && libResearchable) {
            if (chosen == PlayerTactics::RoomStrategyMode::TechLibraryFirst) {
                effReserve = std::max(baseReserve, libCost3x3);
            } else if (chosen == PlayerTactics::RoomStrategyMode::EarlyMilitaryDefense) {
                if (!hasTraining && money >= trainCost3x3 + 1500) {
                    effReserve = libCost3x3;
                    deferReason = "early-contact-1st-training";
                } else {
                    effReserve = std::max(baseReserve, libCost3x3);
                    deferReason = "hold-for-library-over-2nd-training";
                }
            } else if (chosen == PlayerTactics::RoomStrategyMode::GoldRecoveryMode) {
                effReserve = std::max(baseReserve, libCost3x3);
                deferReason = "gold-recovery-hold";
            } else {
                effReserve = baseReserve;
            }
        }
        tactics.effectiveLibraryReserve = std::max(0, effReserve);

        if (chosen != prevMode
            || shouldLogThrottled(tactics.contextualStrategyLogSet,
                                  tactics.lastContextualStrategyLogTick, tick, 600u)) {
            aiLog("[smart_ai] contextual-strategy: player=%d tick=%u mode=%s "
                  "weights=(tech=%d mil=%d gold=%d bal=%d var=%u) libReserve=%d "
                  "hasLib=%d hasTrain=%d gold=%d flow=%d contacts=%d deferReason=%s",
                  (int) cp->cplayer->f0_tagId, tick, contextualStrategyModeName(chosen),
                  wTech, wMil, wGold, wBal, (unsigned) seedHash,
                  tactics.effectiveLibraryReserve, (int) hasLibrary, (int) hasTraining,
                  money, goldFlow, contacts, deferReason);
            if (patch::smart_ai::aiTelemetrySnapshots()) {
                char altBuf[160];
                snprintf(altBuf, sizeof(altBuf), "Tech=%d Mil=%d Gold=%d Bal=%d", wTech, wMil, wGold, wBal);
                const char *ctxDom = patch::smart_ai::smartDoctrinePlanner() ? "room-context" : "doctrine";
                logAiDecision(cp, &tactics, tick, ctxDom, contextualStrategyModeName(chosen),
                              altBuf, deferReason);
            }
        }
    }

    bool hasCoreRoomsBeforeTemple(dk2::MyComputerPlayer *cp, const RoomInventory &inv) {
        if (!cp || !cp->cplayer) return true;
        PlayerTactics *tactics = findTactics(cp);
        // v29.0 A8-2 + A11-15 + v31.0 Wave E11-3: DarkTemplar builds early Temple strictly AFTER CombatPit 5x5 (>=25 slabs)
        // + Library + Workshop + >= 32k+wage (prevents Pit 4x4 stall / PitT regression while delivering strong Dark Angels!).
        bool wkspReadyDT = (inv.workshop.rooms > 0 || cp->cplayer->fun_4BAB20(CRoom_typeId_Workshop) != 3
                            || patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Workshop));
        if (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::DarkTemplar
            && inv.library.functionalRooms > 0 && inv.combatPit.slabs >= 25 && wkspReadyDT
            && cp->cplayer->money >= 32000 + tactics->totalArmyWage) {
            return true;
        }
        static const uint8_t kPreTempleRooms[] = {
            CRoom_typeId_Library,
            CRoom_typeId_CombatPit,
            CRoom_typeId_Prison,
            CRoom_typeId_TortureRoom,
            CRoom_typeId_Workshop
        };
        for (uint8_t rt : kPreTempleRooms) {
            if (cp->cplayer->fun_4BAB20(rt) != 3) continue;
            if (patch::smart_ai::isRoomBuildDisabled(cp, (int) rt)) continue;
            if (rt == CRoom_typeId_Prison && tactics
                && !isPrisonWantedNow(cp, *tactics, inv, cp->cplayer->money)) {
                continue;
            }
            int ownedFunc = 0;
            if (rt == CRoom_typeId_Library) ownedFunc = inv.library.functionalRooms;
            else if (rt == CRoom_typeId_CombatPit) ownedFunc = inv.combatPit.functionalRooms;
            else if (rt == CRoom_typeId_Prison) ownedFunc = inv.prison.functionalRooms;
            else if (rt == CRoom_typeId_TortureRoom) ownedFunc = inv.torture.functionalRooms;
            else if (rt == CRoom_typeId_Workshop) ownedFunc = inv.workshop.functionalRooms;
            if (ownedFunc == 0) return false;
        }
        // v29.0 Stage 1 (#45): Smart Temple(27k) gate with deadlock-proof exceptions — don't burn 27k on
        // Temple while Library or CombatPit are still tiny expandable 3x3s (unless expand-blocked or unavailable)!
        if (cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3
            && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Library)
            && inv.library.slabs < 16 && (!tactics || !tactics->libExpandBlocked)) {
            return false;
        }
        if (cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
            && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_CombatPit)
            && inv.combatPit.slabs < 16 && (!tactics || !tactics->pitExpandBlocked)) {
            return false;
        }
        return true;
    }

    int scoreRoomCandidateContextually(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics,
                                       int roomType, const RoomInventory &rooms,
                                       const PlayerEconomyStats &stats, int money) {
        int score = 0;
        bool hasLib = (rooms.library.functionalRooms > 0);
        bool hasTrain = (rooms.training.functionalRooms > 0);
        bool libBuildable = (cp && cp->cplayer && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3)
                            && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Library);
        int contacts = countSeenEnemyContacts(tactics);
        // v29.0 Stage 3 (Block B #1): Exact DK2 Portal Species Cap deficit math (0x004DC150 + 0x004DCE70)!
        PortalSpeciesBudget spBudget = computePortalSpeciesBudget(cp, rooms);
        bool speciesDeficitNow = (spBudget.speciesDeficit > 0);

        switch (roomType) {
        case CRoom_typeId_Treasury:
            if (rooms.treasury.rooms == 0) {
                if (patch::smart_ai::smartForwardTreasury()) {
                    if (money < 5500) {
                        score = 420;
                    } else if (money < 13500 && (rooms.lair.rooms == 0 || rooms.hatchery.rooms == 0)) {
                        score = 780;
                    } else {
                        score = 960;
                    }
                } else {
                    score = 1050;
                }
            } else {
                score = 120;
            }
            if (money >= 15000 && rooms.treasury.slabs < 16) score += 200;
            break;
        case CRoom_typeId_unk_2:  // Lair
            score = (rooms.lair.rooms == 0) ? 980 : 180;
            // v28.0 Phase F9 (#41): Don't let needLairOrHatchery (+450) crush opening Library 3x3 on 10k maps!
            if (tactics.needLairOrHatchery) {
                bool deferForOpenLib = (!hasLib && cp && cp->world && cp->cplayer
                                        && cp->world->getGameTick() < 900u
                                        && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3
                                        && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Library)
                                        && tactics.roomBuildFailCount[CRoom_typeId_Library] == 0);
                if (!deferForOpenLib) score += 450;
            }
            break;
        case CRoom_typeId_Hatchery:
            score = (rooms.hatchery.rooms == 0) ? 940 : 160;
            if (tactics.needLairOrHatchery) {
                bool deferForOpenLibH = (!hasLib && cp && cp->world && cp->cplayer
                                         && cp->world->getGameTick() < 900u
                                         && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3
                                         && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Library)
                                         && tactics.roomBuildFailCount[CRoom_typeId_Library] == 0);
                if (!deferForOpenLibH) score += 420;
            }
            break;
        case CRoom_typeId_Library:
            if (!hasLib) {
                // v28.0 Phase F9 (#41): Guarantee Library #1 on opening (1060 > Lair 980) when buildable & 0 fails!
                bool libCleanStart = (cp && cp->cplayer
                                      && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3
                                      && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Library)
                                      && tactics.roomBuildFailCount[CRoom_typeId_Library] == 0);
                score = libCleanStart ? 1060 : 945;
                if (isSpellPendingResearch(cp, kSpellCreateGold)) score += 60;
                if (cp && cp->cplayer && cp->cplayer->mana >= 15000) score += 40;
                if (tactics.archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord) score += 45;
            } else if (rooms.library.rooms == 1 && cp && cp->world && cp->cplayer
                       && countPendingResearch(cp->world, cp->cplayer) > 0
                       && ((rooms.library.capacity > 0 && rooms.library.used >= rooms.library.capacity)
                           || !hasFreeLibraryBookcaseSlotCached(cp))) {
                // v24.5/v25.0 + v26.0 Wave 4C (#23): Physical Library bookcases 100% full (DK2 0x004E10D4)!
                // When stuck at low tech (res <= 4 or Heal still pending), outscore TortureRoom(13.5k)/Prison/Temple!
                int resDone = cp->cplayer->statictics.numberOfThingsResearched;
                bool urgentSecondLib = (resDone <= 4 || isSpellPendingResearch(cp, kSpellHeal));
                score = urgentSecondLib ? 920 : 560;
            } else {
                score = 150;
            }
            break;
        case CRoom_typeId_unk_7:  // Training Room
            if (!hasTrain) {
                if (isCombatPitAvailableOnMap(cp)) {
                    // v29.0 A14-0c: Never build vanilla Training Room when CombatPit is available!
                    score = -500;
                } else if (!hasLib && libBuildable) {
                    score = 620;
                } else {
                    score = (contacts > 0) ? 800 : 720;
                }
            } else {
                score = (!hasLib && libBuildable) ? 50 : 120;
            }
            break;
        case CRoom_typeId_Workshop: {
            bool libReadyW = hasLib || !libBuildable;
            bool pitOrTrainAvail = (cp && cp->cplayer
                                    && ((cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                                         && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit))
                                        || (cp->cplayer->fun_4BAB20(CRoom_typeId_unk_7) == 3
                                            && !isRoomBuildDisabled(cp, CRoom_typeId_unk_7))));
            bool arenaReadyW = (rooms.combatPit.rooms > 0 || hasTrain || !pitOrTrainAvail);
            score = (rooms.workshop.rooms == 0)
                    ? (patch::smart_ai::smartArenaFirstEconomy() ? (libReadyW ? 680 : 500) : (libReadyW && arenaReadyW ? 660 : 480))
                    : 140;
            if (rooms.workshop.rooms == 0
                && (patch::smart_ai::smartTacticalDoors() || patch::smart_ai::smartArenaFirstEconomy())
                && libReadyW && arenaReadyW) {
                score = std::max(score, 835);
            }
            if (contacts > 0 && rooms.workshop.rooms == 0) score += 70;
            if (rooms.workshop.rooms == 0 && stats.rangedCount >= 8 && stats.meleeCount < 4) score += 180;
            if (rooms.workshop.rooms == 0 && libReadyW && arenaReadyW
                && tactics.archetype == PlayerTactics::KeeperArchetype::Trapmaster) {
                score += 110;
            }
            break;
        }
        case CRoom_typeId_Prison: {
            bool pitPendingBeforePrison = (rooms.combatPit.rooms == 0
                                           && cp && cp->cplayer
                                           && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                                           && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_CombatPit)
                                           && tactics.roomBuildFailCount[CRoom_typeId_CombatPit] == 0);
            score = (rooms.prison.rooms == 0)
                    ? (pitPendingBeforePrison ? 260
                       : (patch::smart_ai::smartArenaFirstEconomy() ? ((contacts > 0 || stats.combatCount >= 5) ? 690 : 520)
                                                                    : ((contacts > 0 || stats.combatCount >= 5) ? 640 : 450)))
                    : 130;
            if (!pitPendingBeforePrison) {
                if (patch::smart_ai::smartPrisonTorturePriority() && rooms.prison.rooms == 0
                    && hasLib && (rooms.combatPit.rooms > 0 || hasTrain)) {
                    score += 120;
                }
                bool hasPitOrFallbackTrain = (rooms.combatPit.rooms > 0 || (!isCombatPitAvailableOnMap(cp) && rooms.training.rooms > 0));
                if (rooms.prison.rooms == 0 && hasLib && hasPitOrFallbackTrain
                    && tactics.archetype == PlayerTactics::KeeperArchetype::DarkInquisitor) {
                    score += 120;
                }
                // v15.3: when Good/Hero forces are fairly discovered, prioritize Prison to capture & convert them!
                if (tactics.goodHeroesSeen && rooms.prison.rooms == 0 && hasLib) {
                    score += 190;
                }
            }
            break;
        }
        case CRoom_typeId_TortureRoom: {
            // v28.0 Phase E (E2): Custom-map safe hasRoomOrUnavailable(Prison) + allow CrimsonAssassin early Mistresses
            // without breaking early Prison->Skeleton capture for all other archetypes!
            bool prisonAvail = (cp && cp->cplayer
                                && cp->cplayer->fun_4BAB20(CRoom_typeId_Prison) == 3
                                && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Prison));
            bool prisonOkForTorture = (rooms.prison.rooms > 0 || !prisonAvail
                                       || tactics.archetype == PlayerTactics::KeeperArchetype::CrimsonAssassin);
            score = (rooms.torture.rooms == 0)
                    ? (patch::smart_ai::smartArenaFirstEconomy() ? (prisonOkForTorture ? 710 : 420)
                                                                 : (prisonOkForTorture ? 580 : 380))
                    : 120;
            if (patch::smart_ai::smartEndgameEconomy() && rooms.torture.rooms == 0 && rooms.prison.used > 0) {
                score += 80;
            }
            if (patch::smart_ai::smartPrisonTorturePriority() && rooms.torture.rooms == 0) {
                if (prisonOkForTorture) {
                    score += 180 + (rooms.prison.used > 0 ? 140 : 0);
                } else {
                    score -= 180;  // build Prison before TortureRoom when Prison is enabled on map
                }
            }
            bool hasPitOrFallbackTrainT = (rooms.combatPit.rooms > 0 || (!isCombatPitAvailableOnMap(cp) && rooms.training.rooms > 0));
            if (rooms.torture.rooms == 0 && (hasLib || !libBuildable) && hasPitOrFallbackTrainT) {
                if (tactics.archetype == PlayerTactics::KeeperArchetype::DarkInquisitor && prisonOkForTorture) {
                    score += 140;
                } else if (tactics.archetype == PlayerTactics::KeeperArchetype::CrimsonAssassin) {
                    score += 140;
                } else if (tactics.archetype == PlayerTactics::KeeperArchetype::TempoAggressor && rooms.prison.rooms > 0) {
                    score += 65;
                }
            }
            // v15.3: complete TortureRoom rapidly once Prison exists & Good/Hero forces are spotted.
            if (tactics.goodHeroesSeen && rooms.prison.rooms > 0 && rooms.torture.rooms == 0) {
                score += 220;
            }
            bool hasFuncPitOrTrain = (rooms.combatPit.functionalRooms > 0
                                      || (!isCombatPitAvailableOnMap(cp) && rooms.training.functionalRooms > 0));
            if (speciesDeficitNow && rooms.torture.functionalRooms == 0 && hasFuncPitOrTrain) {
                score += 95;  // #2 Elite Portal Species Cap priority (Dark Mistresses!)
            }
            break;
        }
        case CRoom_typeId_CombatPit: {
            bool allow2ndPitScore = isSecondCombatPitAllowed(cp, &tactics, rooms, &stats, money, false);
            // v27.0 Opening Priority: Strictly #2 tech room right after Library (beats Workshop/Prison/Training/etc.!)
            score = (rooms.combatPit.rooms == 0)
                    ? (patch::smart_ai::smartArenaFirstEconomy() ? (hasLib ? 930 : 620)
                                                                 : (hasLib ? 890 : 480))
                    : (allow2ndPitScore ? 740 : 140);
            // v26.0 Wave 4H-C (#12) + v31.0 Wave E11-3: Include ALL 15 live archetypes (restoring ShadowRaider &
            // GoldenTycoon!) in early CombatPit priority after Library.
            if (rooms.combatPit.functionalRooms == 0 && hasLib
                && (tactics.archetype == PlayerTactics::KeeperArchetype::TempoAggressor
                    || tactics.archetype == PlayerTactics::KeeperArchetype::BloodWarlord
                    || tactics.archetype == PlayerTactics::KeeperArchetype::SiegeBreaker
                    || tactics.archetype == PlayerTactics::KeeperArchetype::DarkInquisitor
                    || tactics.archetype == PlayerTactics::KeeperArchetype::CrimsonAssassin
                    || tactics.archetype == PlayerTactics::KeeperArchetype::ShadowRaider
                    || tactics.archetype == PlayerTactics::KeeperArchetype::Trapmaster
                    || tactics.archetype == PlayerTactics::KeeperArchetype::IronBastion
                    || tactics.archetype == PlayerTactics::KeeperArchetype::PyroDespot
                    || tactics.archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord
                    || tactics.archetype == PlayerTactics::KeeperArchetype::GoldenTycoon
                    || tactics.archetype == PlayerTactics::KeeperArchetype::JuggernautTide
                    || tactics.archetype == PlayerTactics::KeeperArchetype::DarkTemplar
                    || tactics.archetype == PlayerTactics::KeeperArchetype::HeroCrusader
                    || tactics.archetype == PlayerTactics::KeeperArchetype::RiftTactician)) {
                score += (tactics.archetype == PlayerTactics::KeeperArchetype::BloodWarlord
                          || tactics.archetype == PlayerTactics::KeeperArchetype::JuggernautTide) ? 95
                         : ((tactics.archetype == PlayerTactics::KeeperArchetype::SiegeBreaker) ? 120 : 90);
            }
            // v31.0 Wave E11-2: Require money >= 12000 (full 4x4 CombatPit cost) so Pit->Lib never freezes Library!
            if (rooms.combatPit.functionalRooms == 0 && !hasLib
                && tactics.openingBranch == PlayerTactics::OpeningBranch::PitToLib
                && !tactics.phase2Specialized && money >= 12000) {
                score = 1075;  // Phase 1 Pit->Lib opening branch (rich starts only)!
            }
            if (speciesDeficitNow && rooms.combatPit.functionalRooms == 0) {
                score += 110;  // #1 Elite Portal Species Cap priority (Black Knights: 1->4->9!)
            }
            break;
        }
        case CRoom_typeId_Temple:
            if (rooms.temple.rooms == 0) {
                uint32_t tNow = (cp && cp->world) ? cp->world->getGameTick() : 0u;
                if (patch::smart_ai::smartEndgameEconomy() || patch::smart_ai::smartArenaFirstEconomy()) {
                    if (!hasCoreRoomsBeforeTemple(cp, rooms) && stats.unhappyCount < 3) {
                        score = 100;
                    } else if (money >= 16000 || stats.unhappyCount >= 2 || tNow >= 4800u) {
                        // v22.2 + v26.0 + v27.0 Wave 1 Polish + v31.0 Wave E11-3: Lift Temple adoption once core rooms
                        // are up; GoldenTycoon waits for full 3x3 Temple cost (27k) + wage cushion!
                        score = (stats.unhappyCount >= 2) ? 920
                                : ((tactics.archetype == PlayerTactics::KeeperArchetype::GoldenTycoon
                                    && money >= 27000 + tactics.totalArmyWage) ? 910
                                   : ((tNow >= 4800u && money >= 20000) ? 890
                                      : ((money >= 16000) ? 820 : 720)));
                    } else {
                        score = 320;
                    }
                } else {
                    score = (tactics.unhappyCount > 0 ? 740 : 470);
                }
            } else {
                score = 130;
            }
            if (speciesDeficitNow && rooms.temple.functionalRooms == 0 && hasCoreRoomsBeforeTemple(cp, rooms)) {
                score += 85;  // #3 Elite Portal Species Cap priority (Dark Angels = 2 per 5x5 Temple!)
            }
            break;
        case CRoom_typeId_Graveyard: {
            // v31.0 Wave E12-1: Graveyard auto-build removed (77.3k/Vampire negative ROI; tickSmartGraveyardVampires
            // remains active for pre-placed map Graveyards!).
            score = 0;
            break;
        }
        default:
            score = 100;
            break;
        }

        if (cp && cp->world && cp->cplayer) {
            uint32_t h = (effectiveMatchSeed(cp) ^ ((uint32_t) cp->cplayer->f0_tagId * 2654435761u)
                          ^ ((uint32_t) roomType * 40503u)) >> 5;
            score += (int) (h % 21u) - 10;
        }
        return score;
    }

    int getAdaptedHeartGarrison(dk2::MyComputerPlayer *cp) {
        int base = patch::smart_ai::heartGarrison();
        if (!patch::smart_ai::fairCombatAdaptation() || !cp || !cp->cplayer) return base;
        PlayerTactics *tactics = findTactics(cp);
        if (!tactics || tactics->adaptedHeartGarrisonBonus <= 0) return base;
        int living = countLivingCombatCreatures(cp);
        int cap = std::max(base, living / 3);
        return std::min(base + tactics->adaptedHeartGarrisonBonus, cap);
    }

    bool isPostSkirmishWindowActive(const PlayerTactics *tactics, uint32_t tick) {
        if (!patch::smart_ai::postSkirmishRecovery() || !tactics) return false;
        return tactics->postSkirmishUntilTick != 0u
               && tick < tactics->postSkirmishUntilTick
               && (tactics->postSkirmishUntilTick - tick) < 100000u;
    }

    const char *manaConsumerName(ManaConsumer consumer) {
        switch (consumer) {
        case ManaConsumer::EmergencyHeal: return "EmergencyHeal";
        case ManaConsumer::CombatSpell: return "CombatSpell";
        case ManaConsumer::CreateGold: return "CreateGold";
        case ManaConsumer::CreateImp: return "CreateImp";
        case ManaConsumer::PeaceHeal: return "PeaceHeal";
        case ManaConsumer::SightOfEvil: return "SightOfEvil";
        case ManaConsumer::StragglerPunish: return "StragglerPunish";
        case ManaConsumer::SummonHorny: return "SummonHorny";
        }
        return "Unknown";
    }

    int computeArbitratedManaReserve(dk2::MyComputerPlayer *cp, PlayerTactics *tactics,
                                     ManaConsumer consumer, const char **outReason) {
        if (outReason) *outReason = "base-reserve";
        int base = effectiveManaReserve(cp);
        if (!patch::smart_ai::smartManaArbitrage() || !cp || !cp->cplayer) {
            return base;
        }
        if (cp->world && !g_aiState.manaArbitrageInitLogged) {
            g_aiState.manaArbitrageInitLogged = true;
            aiLog("[smart_ai] smart-mana-arbitrage enabled: unified mana prioritization & "
                  "stalled-task audit active");
        }

        if (consumer == ManaConsumer::EmergencyHeal) {
            if (outReason) *outReason = "emergency-heal-unrestricted";
            return 0;
        }
        int minSpell = patch::smart_ai::spellMinMana();
        if (consumer == ManaConsumer::CombatSpell) {
            if (outReason) *outReason = "combat-spell-floor";
            return minSpell;
        }
        if (consumer == ManaConsumer::CreateGold) {
            if (cp->cplayer->money < 3000) {
                if (outReason) *outReason = "urgent-gold-topup";
                return minSpell;
            }
            if (outReason) *outReason = "balanced-gold-topup";
            return std::max(minSpell, base / 2);
        }

        int adaptFloor = 0;
        if (patch::smart_ai::fairCombatAdaptation() && tactics) {
            adaptFloor = tactics->adaptedManaReserve;
        } else if (patch::smart_ai::smartProactiveStrategy()) {
            adaptFloor = patch::smart_ai::proactiveSkirmishManaReserve();
        }
        int reserve = std::max(base, adaptFloor);

        if (cp->cplayer->money < 3000 && cp->cplayer->fun_4BAFA0(kSpellCreateGold) == 3) {
            int cgCost = cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(kSpellCreateGold);
            if (cgCost > 0 && reserve < cgCost + minSpell) {
                reserve = cgCost + minSpell;
                if (outReason) *outReason = "protect-create-gold";
            }
        }

        uint32_t tick = cp->world ? cp->world->getGameTick() : 0u;
        if (consumer == ManaConsumer::PeaceHeal) {
            bool recover = (tactics && tactics->tempoState == PlayerTactics::TempoState::Recovering)
                           || isPostSkirmishWindowActive(tactics, tick);
            if (recover) {
                if (outReason) *outReason = "recovery-heal-priority";
                return std::min(reserve, minSpell);
            }
        } else if (consumer == ManaConsumer::SightOfEvil) {
            bool highPressure = (tactics && tactics->adaptedPressureLevel >= 2)
                                || hasRealCombatImpl(cp);
            if (highPressure) {
                reserve += 10000;
                if (outReason) *outReason = "high-pressure-combat-reserve";
            }
        } else if (consumer == ManaConsumer::CreateImp) {
            if (patch::smart_ai::smartOpeningImpRamp() && tactics
                && tick < 3200u
                && !hasRealCombatImpl(cp)
                && !tactics->situation.heartInDanger
                && countSeenEnemyContacts(*tactics) == 0
                && (int) cp->cplayer->GetNumberOfCreaturesOfType(1u) < 12) {
                if (outReason) *outReason = "opening-imp-ramp";
                return 2000;
            }
        } else if (consumer == ManaConsumer::SummonHorny) {
            int hornyCost = cp->cplayer->GetNumberOfCreaturesOfType_SpellShot(kSpellSummonHorny);
            int minKeep = std::max(minSpell, patch::smart_ai::summonHornyMinMana() - std::max(0, hornyCost));
            reserve = std::max(reserve, minKeep);
            if (outReason) *outReason = "preserve-combat-heal-pool";
        }
        return reserve;
    }

    bool isRoomSafeForNonCombat(dk2::MyComputerPlayer *cp, const dk2::CRoom *room,
                                const HotPoint *hotPoints, int hotCount, uint32_t tick) {
        if (!room || room->destroyed || room->beingDeleted) return false;
        if (!patch::smart_ai::smartAntiStagnation()) return true;

        if (!g_aiState.antiStagnationInitLogged) {
            g_aiState.antiStagnationInitLogged = true;
            aiLog("[smart_ai] smart-anti-stagnation enabled: safe-room filter + focus rotation active");
        }
        if (isRoomRequiring3x3Core((int) room->typeId)
            && room->functional == 0 && room->totalCapacity == 0) {
            return false;
        }
        bool recentFight240 = (room->gameTickStartFight > 0 && tick >= (uint32_t) room->gameTickStartFight
                               && (tick - (uint32_t) room->gameTickStartFight) <= 240u);
        bool nearHot5 = (hotCount > 0 && isTileNearAnyHotPoint(room->centrePos.x, room->centrePos.y, hotPoints, hotCount, 5));
        // v30.0 Wave E7-5: For CombatPit, BOTH recentFight240 (sparring sets gameTickStartFight!) AND nearHot5
        // are validated strictly via 100% Fair visGrid-only countFairEnemyCombatNearTile(..., 6) > 0 so friendly
        // sparring never triggers 1800t false unsafe bans while a real enemy within r<=6 blocks immediately!
        if (room->typeId == kRoomCombatPit && (recentFight240 || nearHot5)) {
            PlayerTactics *tactics = cp ? findTactics(cp) : nullptr;
            int enemiesNearPit = 1;  // fail-safe if cp/tactics unavailable
            if (cp && tactics) {
                int vwP = 0, vhP = 0;
                const std::vector<uint8_t> &visP = getFairVisibilityGrid(cp, *tactics, 3, 5, vwP, vhP);
                if (vwP > 0 && vhP > 0) {
                    enemiesNearPit = countFairEnemyCombatNearTile(
                            cp, visP, vwP, vhP, (int) room->centrePos.x, (int) room->centrePos.y, 6);
                }
            }
            if (enemiesNearPit > 0) {
                if (nearHot5 && cp && cp->cplayer) {
                    if (!tactics || shouldLogThrottled(tactics->safeRoomLogSet,
                                                         tactics->lastSafeRoomLogTick, tick, 480u)) {
                        aiLog("[smart_ai] anti-stagnation: player=%d tick=%u skipped unsafe roomTag=%u type=%u(%s) "
                              "at (%u,%u) near active combat",
                              (int) cp->cplayer->f0_tagId, tick, (unsigned) room->f0_tagId,
                              (unsigned) room->typeId, friendlyRoomName((int) room->typeId),
                              (unsigned) room->centrePos.x, (unsigned) room->centrePos.y);
                    }
                }
                return false;
            }
            if (nearHot5 && cp && cp->cplayer && tactics
                && shouldLogThrottled(tactics->safeRoomLogSet, tactics->lastSafeRoomLogTick, tick, 600u)) {
                aiLog("[smart_ai] anti-stagnation: player=%d tick=%u roomTag=%u CombatPit safe "
                      "(0 visible enemies r<=6) [e7-pit-safe]",
                      (int) cp->cplayer->f0_tagId, tick, (unsigned) room->f0_tagId);
            }
            return true;
        }
        if (recentFight240) {
            return false;
        }
        if (nearHot5) {
            if (cp && cp->cplayer) {
                PlayerTactics *tactics = findTactics(cp);
                if (!tactics || shouldLogThrottled(tactics->safeRoomLogSet,
                                                     tactics->lastSafeRoomLogTick, tick, 480u)) {
                    aiLog("[smart_ai] anti-stagnation: player=%d tick=%u skipped unsafe roomTag=%u type=%u(%s) "
                          "at (%u,%u) near active combat",
                          (int) cp->cplayer->f0_tagId, tick, (unsigned) room->f0_tagId,
                          (unsigned) room->typeId, friendlyRoomName((int) room->typeId),
                          (unsigned) room->centrePos.x, (unsigned) room->centrePos.y);
                }
            }
            return false;
        }
        return true;
    }

    bool shouldYieldFocusForRotation(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                     PlayerTactics::FocusKind kind, uint32_t tick,
                                     const char *&outAltReason) {
        outAltReason = nullptr;
        if (!patch::smart_ai::smartAntiStagnation() || !cp || !cp->cplayer || !cp->world) return false;
        // v30.0 Wave E7-4: Allow CombatPit fill up to 6 consecutive dispatches (4-6 fighters!) before rotating,
        // while keeping streak=3 whenever Library has 0 active researchers with pending research (0 EarlyDeadLib% risk!).
        bool pendResNow = playerHasPendingResearch(cp);
        int activeResCount = countActiveResearchers(cp->cplayer);
        const uint32_t minStreakRequired =
            (kind == PlayerTactics::FocusKind::Train && !(pendResNow && activeResCount == 0))
            ? 6u : 3u;
        if (tactics.lastFocusKind != kind || tactics.sameFocusStreak < minStreakRequired) return false;
        if (tactics.lastFocusActionTick != 0u && tick >= tactics.lastFocusActionTick
            && (tick - tactics.lastFocusActionTick) > 900u) {
            return false;
        }

        HotPoint hotPoints[16];
        int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));
        bool hasSafeFreeLib = false;
        bool hasSafeFreeTemple = false;
        bool hasSafeFreePit = false;
        uint16_t roomTag = cp->cplayer->roomList;
        for (int guard = 0; guard < 256 && isValidRoomTag(roomTag); ++guard) {
            dk2::CRoom *r = (dk2::CRoom *) dk2::sceneObjects[roomTag];
            uint16_t nextTag = r->playerRoomListNodeY;
            if (!r->destroyed && !r->beingDeleted && r->playerId == cp->cplayer->f0_tagId
                && roomHasFreeSpot(r) && isRoomSafeForNonCombat(cp, r, hotPoints, hotCount, tick)) {
                if (r->typeId == kRoomLibrary) hasSafeFreeLib = true;
                else if (r->typeId == kRoomTemple) hasSafeFreeTemple = true;
                else if (r->typeId == kRoomCombatPit && r->functional != 0 && r->size >= 16u) hasSafeFreePit = true;
            }
            if (nextTag == roomTag) break;
            roomTag = nextTag;
        }

        // v29.0 A15++b-3 + v30.0 Wave E7-4: Use SSOT computeDesiredLibraryResearchers + isCreatureInOwnLibrary +
        // isCreatureOnOwnCombatPitTile + roleMicroCooldowns/basicNeed so busy/sleeping Warlocks never abort Pit fill!
        int desiredResQuota = pendResNow ? computeDesiredLibraryResearchers(cp, &tactics) : 0;
        if (kind != PlayerTactics::FocusKind::Research && hasSafeFreeLib && pendResNow
            && activeResCount < desiredResQuota) {
            uint16_t myTagRot = cp->cplayer->f0_tagId;
            bool hasFreeResearcher = false;
            for (dk2::CCreature *rc : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(rc) || isUnconsciousBody(rc)) continue;
                if (!(isWarlockCreature(rc) || isHeroWizard(rc))) continue;
                if (isCreatureInOwnLibrary(cp->world, myTagRot, rc)) continue;
                if ((int) rc->level < 4
                    && (patch::smart_ai::isCreatureInCombatPit(rc)
                        || isCreatureOnOwnCombatPitTile(cp->world, myTagRot, rc))) {
                    continue;
                }
                if (wasTagOnCooldown(tactics.roleMicroCooldowns, rc->f0_tagId, tick, 240u)) continue;
                if (isCreatureSatisfyingBasicNeed(cp, rc)) continue;
                hasFreeResearcher = true;
                break;
            }
            if (hasFreeResearcher) {
                outAltReason = "pending-research";
                return true;
            }
        }
        if (tactics.unhappyCount > 0 && hasSafeFreeTemple) {
            outAltReason = "unhappy-mood-care";
            return true;
        }
        uint16_t goldTasks = (cp->cplayer->taskStack) ? cp->cplayer->taskStack->numberInTaskList[2] : 0;
        if (kind != PlayerTactics::FocusKind::Economy
            && !(kind == PlayerTactics::FocusKind::Train && hasSafeFreePit)
            && cp->cplayer->money < 4000 && goldTasks == 0) {
            outAltReason = "low-gold-recovery";
            return true;
        }
        return false;
    }

    void recordFocusAction(PlayerTactics &tactics, PlayerTactics::FocusKind kind, uint32_t tick) {
        if (tactics.lastFocusKind == kind) {
            if (tactics.sameFocusStreak < 255u) ++tactics.sameFocusStreak;
        } else {
            tactics.lastFocusKind = kind;
            tactics.sameFocusStreak = 1u;
        }
        tactics.lastFocusActionTick = tick;
    }

    int pruneStaleDigTasksList1(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                uint32_t tick, bool keepActiveNearImps) {
        if (!cp || !cp->cplayer || !cp->world || !cp->cplayer->taskStack) return 0;
        dk2::MyTaskStack *ts = cp->cplayer->taskStack;
        uint16_t list1Count = ts->numberInTaskList[1];
        if (list1Count == 0) return 0;

        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        uint16_t myTag = cp->cplayer->f0_tagId;

        struct ActiveImpPos {
            int x = 0;
            int y = 0;
        };
        std::vector<ActiveImpPos> activeImps;
        if (keepActiveNearImps) {
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (!isWorker(c) || c->f3C_health <= 0 || c->isInBattleFlag != 0) continue;
                if (isUnconsciousBody(c) || cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                activeImps.push_back({(int) (c->f16_pos.x >> 12), (int) (c->f16_pos.y >> 12)});
            }
        }

        std::vector<uint32_t> staleCoords;
        staleCoords.reserve(std::min<size_t>((size_t) list1Count, 128u));
        dk2::MyTask task{};
        if (ts->getTaskByListHeadIdx(1u, (char *) &task)) {
            for (int guard = 0; guard < 256; ++guard) {
                int tx = (int) task.positionX;
                int ty = (int) task.positionY;
                bool keepTask = false;
                if (keepActiveNearImps && tx >= 1 && ty >= 1 && tx < w - 1 && ty < h - 1) {
                    dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                    dk2::MyTerrainDataObj *td = me ? cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx) : nullptr;
                    bool stillDiggable = (td && (td->_flags & 0x08) != 0);
                    if (stillDiggable) {
                        for (const ActiveImpPos &imp : activeImps) {
                            if (std::max(std::abs(imp.x - tx), std::abs(imp.y - ty)) <= 2) {
                                keepTask = true;
                                break;
                            }
                        }
                    }
                }
                if (!keepTask) {
                    uint32_t packed = ((uint32_t) task.positionY << 16) | (uint32_t) task.positionX;
                    staleCoords.push_back(packed);
                }
                if (!ts->getTaskByIdx(task.id, &task)) break;
            }
        }

        int cleared = 0;
        for (uint32_t packed : staleCoords) {
            dk2::GameAction act{};
            act.data1 = packed;
            act.data2 = packed;
            act.data3 = 0;
            act.actionKind = 41;
            act.playerTagId = myTag;
            if (cp->world->callActionHandler(&act) != 0) {
                ++cleared;
            }
        }
        if (cleared > 0) {
            tactics.staleDigTasksCleared += cleared;
            pruneOrphanedDigTasks(cp, tactics, tick, false);
        }
        return cleared;
    }

    void updateStaleTaskAudit(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if ((!patch::smart_ai::smartManaArbitrage() && !patch::smart_ai::smartDigQueueCleanup())
            || !cp || !cp->cplayer || !cp->cplayer->taskStack) {
            return;
        }
        // v28.0 Phase F11 (#63): Clean physically unreachable / orphaned dig marks every 180t
        // even while other Imps are busy mining/claiming elsewhere on the map!
        if (cp->world) {
            pruneOrphanedDigTasks(cp, tactics, tick, true);
        }
        const dk2::MyTaskStack *ts = cp->cplayer->taskStack;
        int curArea = (int) cp->cplayer->dungeonArea;
        int curMoney = cp->cplayer->money;
        int curGoldMined = std::max(0, cp->cplayer->statictics.goldMined);
        int activeDigGold = (int) ts->numberInTaskList[1] + (int) ts->numberInTaskList[2];

        // v13.5: when smart-dig-queue-cleanup is enabled, track real digging/mining
        // progress (dungeonArea and statictics.goldMined) rather than raw money so
        // Create Gold casts cannot mask a 3000-tick frozen dig queue.
        bool digCleanup = patch::smart_ai::smartDigQueueCleanup();
        bool goldProgressed = (curGoldMined > tactics.taskAuditLastGoldMined);
        if (tactics.taskAuditLastGoldTick == 0u || tick < tactics.taskAuditLastGoldTick || goldProgressed) {
            tactics.taskAuditLastGoldTick = tick;
        }
        // v17.4 Self-Play Audit Fix: Do NOT let single floor-claim ticks mask a 540-tick zero-mining stall!
        // Proactively clear stale dig clutter & prospect the 2nd/3rd gold vein BEFORE gold hits 0.
        uint32_t zeroMineElapsed = (tick >= tactics.taskAuditLastGoldTick) ? (tick - tactics.taskAuditLastGoldTick) : 0u;
        bool proactiveGoldStall = (tick >= 900u && curMoney < 10000 && zeroMineElapsed >= 540u
                                   && !tactics.situation.heartInDanger
                                   && (tactics.lastStalledTaskClearTick == 0u || tick < tactics.lastStalledTaskClearTick
                                       || (tick - tactics.lastStalledTaskClearTick) >= 360u));

        bool progressed = digCleanup
                          ? (curArea > tactics.taskAuditLastArea || goldProgressed)
                          : (curArea > tactics.taskAuditLastArea || curMoney > tactics.taskAuditLastMoney);

        if (proactiveGoldStall) {
            tactics.lastStalledTaskClearTick = tick;
            tactics.taskAuditLastGoldTick = tick;
            if (digCleanup && ts->numberInTaskList[1] >= 12u) {
                pruneStaleDigTasksList1(cp, tactics, tick, true);
            }
            tactics.goldProspectAttempted = false;
            tryDispatchProspectDig(cp, tactics, tick);
        }

        if (tactics.taskAuditLastProgressTick == 0u || tick < tactics.taskAuditLastProgressTick
            || progressed || activeDigGold == 0) {
            tactics.taskAuditLastArea = curArea;
            tactics.taskAuditLastMoney = curMoney;
            tactics.taskAuditLastGoldMined = curGoldMined;
            tactics.taskAuditLastProgressTick = tick;
            tactics.impTasksStalled = false;
            return;
        }

        tactics.taskAuditLastArea = curArea;
        tactics.taskAuditLastMoney = curMoney;
        tactics.taskAuditLastGoldMined = curGoldMined;
        if (tick < tactics.taskAuditLastProgressTick) {
            tactics.taskAuditLastProgressTick = tick;
            return;
        }
        uint32_t stallElapsed = tick - tactics.taskAuditLastProgressTick;
        if (stallElapsed >= 300u) {
            tactics.impTasksStalled = true;
            uint32_t clearThreshold = (digCleanup && ts->numberInTaskList[1] >= 10u) ? 300u : 450u;
            if ((digCleanup || patch::smart_ai::smartEndgameEconomy() || patch::smart_ai::smartDigLogistics())
                && stallElapsed >= clearThreshold
                && activeDigGold > 0
                && !tactics.situation.heartInDanger
                && (tactics.lastStalledTaskClearTick == 0u || tick < tactics.lastStalledTaskClearTick
                    || (tick - tactics.lastStalledTaskClearTick) >= 300u)) {
                tactics.lastStalledTaskClearTick = tick;
                tactics.taskAuditLastProgressTick = tick;
                int clearedList1 = 0;
                int clearedList2 = 0;
                uint16_t beforeList1 = ts->numberInTaskList[1];
                uint16_t beforeList2 = ts->numberInTaskList[2];

                if (digCleanup) {
                    // Preserve fresh/actively worked dig tiles near healthy imps first;
                    // if nothing could be pruned on an extended stall (>= 900t), force full prune.
                    bool keepNear = (stallElapsed < 900u);
                    clearedList1 = pruneStaleDigTasksList1(cp, tactics, tick, keepNear);
                    if (clearedList1 == 0 && beforeList1 > 0 && stallElapsed >= 600u) {
                        clearedList1 = pruneStaleDigTasksList1(cp, tactics, tick, false);
                    }
                    if (beforeList2 > 0) {
                        std::vector<uint32_t> stalledGold;
                        stalledGold.reserve(std::min<size_t>((size_t) beforeList2, 128u));
                        dk2::MyTask task{};
                        if (cp->cplayer->taskStack->getTaskByListHeadIdx(2u, (char *) &task)) {
                            for (int guard = 0; guard < 128; ++guard) {
                                uint32_t packed = ((uint32_t) task.positionY << 16) | (uint32_t) task.positionX;
                                stalledGold.push_back(packed);
                                if (!cp->cplayer->taskStack->getTaskByIdx(task.id, &task)) break;
                            }
                        }
                        for (uint32_t packed : stalledGold) {
                            dk2::GameAction act{};
                            act.data1 = packed;
                            act.data2 = packed;
                            act.data3 = 0;
                            act.actionKind = 41;
                            act.playerTagId = cp->cplayer->f0_tagId;
                            if (cp->world->callActionHandler(&act) != 0) {
                                ++clearedList2;
                            }
                        }
                    }
                } else {
                    std::vector<uint32_t> stalledCoords;
                    stalledCoords.reserve(std::min<size_t>((size_t) activeDigGold, 128u));
                    for (uint16_t listIdx = 1u; listIdx <= 2u; ++listIdx) {
                        dk2::MyTask task{};
                        if (cp->cplayer->taskStack->getTaskByListHeadIdx(listIdx, (char *) &task)) {
                            for (int guard = 0; guard < 128; ++guard) {
                                uint32_t packed = ((uint32_t) task.positionY << 16) | (uint32_t) task.positionX;
                                stalledCoords.push_back(packed);
                                if (!cp->cplayer->taskStack->getTaskByIdx(task.id, &task)) break;
                            }
                        }
                    }
                    for (uint32_t packed : stalledCoords) {
                        dk2::GameAction act{};
                        act.data1 = packed;
                        act.data2 = packed;
                        act.data3 = 0;
                        act.actionKind = 41;
                        act.playerTagId = cp->cplayer->f0_tagId;
                        if (cp->world->callActionHandler(&act) != 0) {
                            ++clearedList1;
                        }
                    }
                }
                int clearedStalled = clearedList1 + clearedList2;
                tactics.digTargetStallCount = std::max(tactics.digTargetStallCount + 1, 2);
                tactics.goldProspectAttempted = false;
                tryDispatchProspectDig(cp, tactics, tick);
                aiLog("[smart_ai] task-audit: player=%d tick=%u cleared %d stalled dig/gold tasks "
                      "(list1=%u->%u list2=%u->%u area=%d minedTot=%d gold=%d stallTicks=%u) -> re-dispatched prospect",
                      (int) cp->cplayer->f0_tagId, tick, clearedStalled,
                      (unsigned) beforeList1, (unsigned) ts->numberInTaskList[1],
                      (unsigned) beforeList2, (unsigned) ts->numberInTaskList[2],
                      curArea, curGoldMined, curMoney, (unsigned) stallElapsed);
            } else if (shouldLogThrottled(tactics.taskAuditLogSet, tactics.lastTaskAuditLogTick, tick, 600u)) {
                aiLog("[smart_ai] task-audit: player=%d tick=%u stalled imp tasks detected "
                      "(list1=%u list2=%u area=%d minedTot=%d gold=%d stallTicks=%u)",
                      (int) cp->cplayer->f0_tagId, tick,
                      (unsigned) ts->numberInTaskList[1], (unsigned) ts->numberInTaskList[2],
                      curArea, curGoldMined, curMoney, (unsigned) stallElapsed);
            }
        }
    }

    void updatePostSkirmishState(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 const PlayerEconomyStats &stats, uint32_t tick) {
        if (!patch::smart_ai::postSkirmishRecovery() || !cp || !cp->cplayer) return;
        if (!g_aiState.postSkirmishInitLogged) {
            g_aiState.postSkirmishInitLogged = true;
            aiLog("[smart_ai] post-skirmish-recovery enabled: window=%d ticks",
                  patch::smart_ai::postSkirmishWindowTicks());
        }
        bool fightNow = hasRealCombatImpl(cp) || stats.fightingCount > 0;
        if (tactics.prevSkirmishActive && !fightNow) {
            int winTicks = patch::smart_ai::postSkirmishWindowTicks();
            tactics.postSkirmishUntilTick = tick + (uint32_t) winTicks;
            if (shouldLogThrottled(tactics.postSkirmishLogSet, tactics.lastPostSkirmishLogTick, tick, 120u)) {
                aiLog("[smart_ai] post-skirmish-recovery: player=%d tick=%u window opened for %d ticks",
                      (int) cp->cplayer->f0_tagId, tick, winTicks);
            }
            if (patch::smart_ai::aiTelemetrySnapshots()) {
                logAiDecision(cp, &tactics, tick, "post-skirmish", "RecoverWindow",
                              "Scouting=paused", "skirmish-ended");
            }
        }
        tactics.prevSkirmishActive = fightNow;
    }

    void updateFairCombatAdaptation(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!patch::smart_ai::fairCombatAdaptation() || !cp || !cp->cplayer) return;
        if (!g_aiState.combatAdaptInitLogged) {
            g_aiState.combatAdaptInitLogged = true;
            aiLog("[smart_ai] fair-combat-adaptation enabled: strictly based on visible contacts, "
                  "attacks and losses (zero maphack)");
        }

        int maxObsPower = 0;
        bool freshContact = false;
        for (int i = 0; i < 16; ++i) {
            const PlayerTactics::EnemyContactMemory &mem = tactics.enemyMemory[i];
            if (!mem.seen) continue;
            maxObsPower = std::max(maxObsPower, mem.observedPower);
            if (tick >= mem.lastContactTick && (tick - mem.lastContactTick) <= 1200u) {
                freshContact = true;
            }
        }

        if (hasRealCombatImpl(cp)
            && (tactics.lastObservedAttackRecordedTick == 0u
                || tick < tactics.lastObservedAttackRecordedTick
                || (tick - tactics.lastObservedAttackRecordedTick) >= 240u)) {
            tactics.observedAttackTicks[tactics.observedAttackNext & 7u] = tick;
            tactics.observedAttackNext = (tactics.observedAttackNext + 1u) & 7u;
            tactics.lastObservedAttackRecordedTick = tick;
        }

        int attacks2400 = 0;
        int attacks3000 = 0;
        for (uint32_t t : tactics.observedAttackTicks) {
            if (t == 0u || tick < t) continue;
            uint32_t age = tick - t;
            if (age <= 2400u) ++attacks2400;
            if (age <= 3000u) ++attacks3000;
        }

        if (tactics.lossWindowBaseTick == 0u || tick < tactics.lossWindowBaseTick
            || (tick - tactics.lossWindowBaseTick) >= 1800u) {
            tactics.lossWindowBaseLosses = tactics.totalArmyLosses;
            tactics.lossWindowBaseTick = tick;
        }
        int recentLosses = std::max(0, tactics.totalArmyLosses - tactics.lossWindowBaseLosses);

        int prevPressure = tactics.adaptedPressureLevel;
        // v30.0 Wave E9-3 (Calibrated Fair Pressure): Never lock HighPressure on a single Lv1 scout
        // (obsPower=350..638) or stale empty enemy room (fixed at smart_ai_navigation.cpp:3090!),
        // while reacting immediately to real armies (freshContact && maxObsPower >= 700, or >=2 attacks, or >=4 losses)!
        int highObsThresh = (prevPressure == 2) ? 550 : 700;
        int pressure = 0;
        if (tactics.situation.heartInDanger
            || tactics.siegeAlarmActive
            || attacks2400 >= 2
            || recentLosses >= 4
            || (freshContact && maxObsPower >= highObsThresh)) {
            pressure = 2;
        } else if (attacks3000 >= 1 || (freshContact && maxObsPower >= 350)) {
            pressure = 1;
        }
        tactics.adaptedPressureLevel = pressure;
        tactics.adaptedHeartGarrisonBonus = (pressure == 2) ? 2 : ((pressure == 1) ? 1 : 0);
        tactics.adaptedChokeGarrisonBonus = (pressure >= 1) ? 1 : 0;

        int baseMana = effectiveManaReserve(cp);
        int skirmishMana = patch::smart_ai::proactiveSkirmishManaReserve();
        tactics.adaptedManaReserve = (pressure == 2)
                                     ? std::max({baseMana, skirmishMana, 28000})
                                     : ((pressure == 1) ? std::max(baseMana, skirmishMana) : baseMana);

        if (pressure != prevPressure
            || shouldLogThrottled(tactics.combatAdaptLogSet, tactics.lastCombatAdaptLogTick, tick, 600u)) {
            const char *pName = (pressure == 2) ? "HighPressure" : ((pressure == 1) ? "Contested" : "Quiet");
            aiLog("[smart_ai] fair-combat-adaptation: player=%d tick=%u pressure=%s attacks2400=%d "
                  "recentLosses=%d obsPower=%d -> heartGarrison=+%d chokeGarrison=+%d manaReserve=%d%s",
                  (int) cp->cplayer->f0_tagId, tick, pName, attacks2400, recentLosses, maxObsPower,
                  tactics.adaptedHeartGarrisonBonus, tactics.adaptedChokeGarrisonBonus,
                  tactics.adaptedManaReserve,
                  (pressure != prevPressure) ? " [e9-press-cal]" : "");
            if (patch::smart_ai::aiTelemetrySnapshots() && pressure != prevPressure) {
                char reasonBuf[128];
                snprintf(reasonBuf, sizeof(reasonBuf), "atk2400=%d loss=%d obsPwr=%d",
                         attacks2400, recentLosses, maxObsPower);
                logAiDecision(cp, &tactics, tick, "pressure", pName,
                              pressure == 2 ? "Quiet|Contested" : (pressure == 1 ? "Quiet|High" : "Contested|High"),
                              reasonBuf);
            }
        }
    }

    const char *doctrineName(PlayerTactics::Doctrine d) {
        switch (d) {
        case PlayerTactics::Doctrine::ArcaneResearch: return "ArcaneResearch";
        case PlayerTactics::Doctrine::FortifiedEngineer: return "FortifiedEngineer";
        case PlayerTactics::Doctrine::EarlyPressure: return "EarlyPressure";
        case PlayerTactics::Doctrine::EconomyBoom: return "EconomyBoom";
        case PlayerTactics::Doctrine::BalancedTempo:
        default: return "BalancedTempo";
        }
    }

    const char *opPlanName(PlayerTactics::OpPlan p) {
        switch (p) {
        case PlayerTactics::OpPlan::PressAdvantage: return "PressAdvantage";
        case PlayerTactics::OpPlan::FlankProbe: return "FlankProbe";
        case PlayerTactics::OpPlan::RegroupRecover: return "RegroupRecover";
        case PlayerTactics::OpPlan::EmergencyDefense: return "EmergencyDefense";
        case PlayerTactics::OpPlan::ContainChokes:
        default: return "ContainChokes";
        }
    }

    int computeScaledBaseScanRadius(dk2::CWorld *world, dk2::CPlayer *player) {
        if (!world) return 24;
        int w = world->v_getCMapWidth_508FA0();
        int h = world->v_getCMapHeight_508FB0();
        int mapSpan = std::max(w, h);
        int area = player ? std::max(1, player->dungeonArea) : 64;
        int areaSpan = (int) std::sqrt((double) area);
        int maxCap = std::max(24, std::min(48, mapSpan / 2 + 8));
        return std::clamp(std::max(mapSpan / 3, areaSpan + 14), 24, maxCap);
    }

    int scoreRoomForDoctrine(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics, int roomType,
                             const RoomInventory &inv, const PlayerEconomyStats &stats, int gold) {
        int s = 0;
        // Core existential rooms
        bool deferFirstTreasury = patch::smart_ai::smartForwardTreasury()
                                  && inv.treasury.rooms == 0 && gold < 10500;
        if (roomType == CRoom_typeId_Treasury && !deferFirstTreasury
            && (inv.treasury.rooms == 0 || (gold > 12000 && inv.treasury.rooms < 2))) {
            s += (inv.treasury.rooms == 0) ? 160 : 75;
        }
        int lairDemand = std::max(inv.lair.used, stats.combatCount);
        if (roomType == CRoom_typeId_unk_2 && (inv.lair.rooms == 0 || lairDemand + 2 >= inv.lair.capacity)) {
            s += (inv.lair.rooms == 0) ? 150 : 85;
        }
        if (roomType == CRoom_typeId_Hatchery && inv.hatchery.rooms == 0) {
            s += 140;
        }

        // v19.0/v21.3 Unified Tactical Synergy: align room priorities with active synergy chains
        // so DarkInquisitor & CrimsonAssassin reliably complete Library->CombatPit->Prison->TortureRoom!
        bool tortureArch = (tactics.synergy.captureWeight >= 55 || tactics.synergy.assassinWeight >= 55);
        if (roomType == CRoom_typeId_Library && inv.library.rooms == 0
            && (tactics.synergy.casterPreserveWeight >= 60 || tactics.synergy.pyroWeight >= 55 || tortureArch)) {
            s += tortureArch ? 135 : 110;
        }
        // v24.5/v25.0 + v26.0 Wave 4C (#23): Physical Library bookcase shelves 100% full (DK2 0x004E10D4)!
        // v28.0 Phase F2 (#14): Safe Pro Opening — decisive bonus for 1st Library (3x3 = 5.4k) before Lair/Hatchery
        // so Warlocks arrive first & hasNonTrashTechRoom is online from room #1!
        if (roomType == CRoom_typeId_Library && inv.library.rooms == 0
            && cp && cp->cplayer && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3
            && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Library)
            && tactics.roomBuildFailCount[CRoom_typeId_Library] == 0) {
            s += 320;
        }
        if (roomType == CRoom_typeId_Library && inv.library.rooms == 1
            && countPendingResearch(cp->world, cp->cplayer) > 0
            && ((inv.library.capacity > 0 && inv.library.used >= inv.library.capacity)
                || !hasFreeLibraryBookcaseSlotCached(cp))) {
            s += 240;
        }
        if (roomType == CRoom_typeId_CombatPit && inv.combatPit.rooms == 0 && inv.library.rooms > 0 && tortureArch) {
            s += 115;
        }
        if (roomType == CRoom_typeId_Prison && inv.prison.rooms == 0 && inv.combatPit.rooms > 0 && tortureArch) {
            s += 165;
        }
        // v28.0 Phase F2 (#15): Untie TortureRoom (attracts Dark Mistresses!) from Prison requirement;
        // keep inv.prison.used > 0 as an extra urgency bonus when live prisoners are waiting!
        if (roomType == CRoom_typeId_TortureRoom && inv.torture.rooms == 0 && inv.combatPit.rooms > 0 && tortureArch) {
            s += 220 + (inv.prison.used > 0 ? 130 : 0);
        }
        if (roomType == CRoom_typeId_Workshop && inv.workshop.rooms == 0
            && (inv.combatPit.rooms > 0 || inv.training.rooms > 0)
            && (tactics.synergy.trapKillboxWeight >= 60 || tactics.synergy.bastionWeight >= 55 || tactics.synergy.pyroWeight >= 55)) {
            s += 140;
        }
        // v29.0 A9-4 (Mandatory Midgame Temple): Real 3x3 Temple costs 27,000g (3000*9)! Boost priority at t>=9000
        // or unhappyCount>=2 strictly when gold covers real 3x3 cost + wage cushion (never stall build queue when broke!).
        uint32_t roomScoreTick = cp->world ? cp->world->getGameTick() : 0u;
        int temple3x3RealCost = std::max(1, roomSlabCost(cp->world, CRoom_typeId_Temple)) * 9;
        bool midgameMandatoryTemple = (roomType == CRoom_typeId_Temple && inv.temple.rooms == 0
                                       && hasCoreRoomsBeforeTemple(cp, inv)
                                       && (roomScoreTick >= 9000u || stats.unhappyCount >= 2)
                                       && gold >= temple3x3RealCost + std::min(tactics.totalArmyWage, 6000));
        if (midgameMandatoryTemple) {
            s += (stats.unhappyCount >= 3) ? 260 : 190;
        } else if (roomType == CRoom_typeId_Temple && inv.temple.rooms == 0 && hasCoreRoomsBeforeTemple(cp, inv)
            && !tactics.safeEcoDeficitMode
            && (tactics.synergy.bastionWeight >= 55 || tactics.synergy.tycoonWeight >= 55
                || tactics.synergy.casterPreserveWeight >= 60 || tactics.synergy.pyroWeight >= 55)
            && gold >= 27000) {
            s += 155;
        }
        // v31.0 Wave E12-1: Dead necroWeight >= 55 Graveyard/Prison room boosts removed (NecroLord retired).
        // v29.0 A11-15 + v31.0 Wave E11-3: Archetype-specific room scoring (strictly synced with 2nd-Pit & Pit 5x5 gates!).
        if (tactics.synergy.juggernautWeight >= 55) {
            if (roomType == CRoom_typeId_CombatPit
                && (inv.combatPit.rooms == 0
                    || isSecondCombatPitAllowed(cp, &tactics, inv, &stats, gold, false))) {
                s += 160;
            } else if (roomType == CRoom_typeId_Workshop && inv.workshop.rooms == 0) {
                s += 110;
            } else if (roomType == CRoom_typeId_GuardPost) {
                s -= 250;
            }
        }
        if (tactics.synergy.templarWeight >= 55) {
            if (roomType == CRoom_typeId_Temple && inv.temple.rooms == 0 && hasCoreRoomsBeforeTemple(cp, inv)
                && inv.combatPit.slabs >= 25 && gold >= 32000 + tactics.totalArmyWage) s += 240;
            else if (roomType == CRoom_typeId_Library && inv.library.rooms == 0) s += 120;
        }
        if (tactics.synergy.crusaderWeight >= 55) {
            if (roomType == CRoom_typeId_Prison && inv.prison.rooms == 0 && inv.combatPit.rooms > 0) s += 210;
            else if (roomType == CRoom_typeId_TortureRoom && inv.torture.rooms == 0 && inv.prison.rooms > 0) s += 230;
        }
        if (tactics.synergy.riftWeight >= 55) {
            if (roomType == CRoom_typeId_TortureRoom && inv.torture.rooms == 0
                && inv.combatPit.slabs >= 16 && inv.workshop.rooms > 0) s += 130;
        }

        // Functional 0-capacity / missing recovery bias
        if (roomType >= 0 && roomType < 32 && tactics.roomBuildFailCount[roomType] > 0) {
            s -= tactics.roomBuildFailCount[roomType] * 35;
        }

        bool deferTemple = ((patch::smart_ai::smartEndgameEconomy() || patch::smart_ai::smartArenaFirstEconomy())
                            && !hasCoreRoomsBeforeTemple(cp, inv) && stats.unhappyCount < 3)
                           || (tactics.safeEcoDeficitMode && stats.unhappyCount < 3);
        bool arenaFirst = patch::smart_ai::smartArenaFirstEconomy();
        bool libReady = hasLibraryOrUnavailable(cp, inv);
        bool pitAvailDoc = isCombatPitAvailableOnMap(cp);

        switch (tactics.activeDoctrine) {
        case PlayerTactics::Doctrine::ArcaneResearch:
            if (roomType == CRoom_typeId_Library && inv.library.rooms == 0) s += 200;
            else if (roomType == CRoom_typeId_CombatPit && inv.combatPit.rooms == 0 && arenaFirst && libReady) s += 160;
            else if (roomType == CRoom_typeId_Temple && inv.temple.rooms == 0 && !deferTemple && gold >= 28000) s += 160;
            else if (roomType == CRoom_typeId_Prison && inv.prison.rooms == 0 && libReady) s += 110;
            else if (roomType == CRoom_typeId_TortureRoom && inv.torture.rooms == 0 && inv.combatPit.rooms > 0) s += 115;
            else if (!pitAvailDoc && roomType == CRoom_typeId_unk_7 && inv.training.rooms == 0) s += 75;
            break;
        case PlayerTactics::Doctrine::FortifiedEngineer:
            // v23.0: Always finish Library -> CombatPit -> Workshop (never delay Heal/CombatPit behind Training/Workshop!)
            if (roomType == CRoom_typeId_Library && inv.library.rooms == 0) s += 190;
            else if (roomType == CRoom_typeId_CombatPit && inv.combatPit.rooms == 0 && libReady) s += 195;
            else if (roomType == CRoom_typeId_Workshop && inv.workshop.rooms == 0) {
                s += (inv.combatPit.rooms > 0 || inv.training.rooms > 0) ? 235 : 95;
            }
            else if (!pitAvailDoc && roomType == CRoom_typeId_unk_7 && inv.training.rooms == 0) s += 75;
            break;
        case PlayerTactics::Doctrine::EarlyPressure:
            if (roomType == CRoom_typeId_CombatPit && inv.combatPit.rooms == 0
                && (arenaFirst ? (libReady || inv.training.rooms > 0) : (inv.training.rooms > 0))) {
                s += 170;
            } else if (!pitAvailDoc && roomType == CRoom_typeId_unk_7 && inv.training.rooms == 0) s += 205;
            else if (roomType == CRoom_typeId_Prison && inv.prison.rooms == 0 && stats.combatCount >= 5) s += 120;
            else if (roomType == CRoom_typeId_TortureRoom && inv.torture.rooms == 0 && inv.combatPit.rooms > 0) s += 100;
            else if (roomType == CRoom_typeId_Library && inv.library.rooms == 0) s += 85;
            break;
        case PlayerTactics::Doctrine::EconomyBoom:
            if (roomType == CRoom_typeId_Library && inv.library.rooms == 0) s += 95;
            else if (!pitAvailDoc && roomType == CRoom_typeId_unk_7 && inv.training.rooms == 0) s += 70;
            else if (roomType == CRoom_typeId_CombatPit && arenaFirst && inv.combatPit.rooms == 0 && libReady) s += 80;
            else if (roomType == CRoom_typeId_Temple && inv.temple.rooms == 0 && !deferTemple && gold >= 28000) s += 150;
            else if (roomType == CRoom_typeId_Casino || roomType == CRoom_typeId_Graveyard) {
                s -= (gold < 8000 || tactics.paydayTight) ? 90 : 25;
            }
            break;
        case PlayerTactics::Doctrine::BalancedTempo:
        default:
            if (roomType == CRoom_typeId_Library && inv.library.rooms == 0) s += 140;
            else if (roomType == CRoom_typeId_CombatPit && inv.combatPit.rooms == 0
                     && (arenaFirst ? libReady : inv.training.rooms > 0)) s += (arenaFirst ? 150 : 95);
            else if (!pitAvailDoc && roomType == CRoom_typeId_unk_7 && inv.training.rooms == 0) s += 130;
            else if (roomType == CRoom_typeId_Workshop && inv.workshop.rooms == 0) s += 115;
            else if (roomType == CRoom_typeId_Temple && inv.temple.rooms == 0 && !deferTemple
                     && (gold >= 28000 || stats.unhappyCount >= 3)) s += 145;
            else if (roomType == CRoom_typeId_Prison && inv.prison.rooms == 0 && (inv.training.rooms > 0 || arenaFirst)) s += 95;
            break;
        }
        // v19.6 Loser-Autopsy Fix: No archetype should skip CombatPit once Library is online
        // (no-CombatPit was a root cause in 15/20 losers; keeping CombatPit >= +185 closes the avgLv gap
        // for ArcaneOverlord/DarkInquisitor/Trapmaster without erasing their distinct tech identity!).
        if (roomType == CRoom_typeId_CombatPit && inv.combatPit.rooms == 0 && libReady) {
            s += 185;
        }
        if (patch::smart_ai::smartEndgameEconomy()) {
            if (roomType == CRoom_typeId_TortureRoom && inv.torture.rooms == 0
                && inv.prison.rooms > 0 && (inv.prison.used > 0 || gold >= 13500 || tactics.goodHeroesSeen)) {
                s += (inv.prison.used > 0 ? 380 : (tactics.goodHeroesSeen ? 240 : 180));
            } else if (roomType == CRoom_typeId_Prison && inv.prison.rooms == 0
                       && tactics.goodHeroesSeen && libReady) {
                s += 210;
            } else if (roomType == CRoom_typeId_Temple && inv.temple.rooms == 0 && !deferTemple
                       && (gold >= 28000 || stats.unhappyCount >= 3)) {
                s += 155;
            }
        }
        if (patch::smart_ai::smartTacticalPatterns()) {
            switch (tactics.activePattern) {
            case PlayerTactics::TacticalPattern::ResourcePush:
                if ((roomType == CRoom_typeId_Treasury && !deferFirstTreasury)
                    || roomType == CRoom_typeId_unk_2 || roomType == CRoom_typeId_Hatchery) {
                    s += 80;
                } else if (roomType == CRoom_typeId_Casino || roomType == CRoom_typeId_Graveyard
                           || (roomType == CRoom_typeId_CombatPit
                               && !(patch::smart_ai::smartArenaMastery() && inv.combatPit.rooms == 0 && libReady))) {
                    s -= 50;
                }
                break;
            case PlayerTactics::TacticalPattern::ChokeControl:
                if (roomType == CRoom_typeId_Workshop && inv.workshop.rooms == 0) s += 85;
                break;
            case PlayerTactics::TacticalPattern::ActivePressure:
                if ((roomType == CRoom_typeId_unk_7 || roomType == CRoom_typeId_CombatPit || roomType == CRoom_typeId_Prison)) {
                    s += 75;
                }
                break;
            case PlayerTactics::TacticalPattern::RegroupRecover:
                if (roomType == CRoom_typeId_unk_2 || roomType == CRoom_typeId_Temple || roomType == CRoom_typeId_Hatchery) {
                    s += 75;
                }
                break;
            default:
                break;
            }
        }
        (void) cp;
        return s;
    }

    void evaluateDoctrinePlanner(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                 const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv) {
        if (!patch::smart_ai::smartDoctrinePlanner() || !cp || !cp->cplayer || !cp->world) return;
        if (!g_aiState.doctrinePlannerInitLogged) {
            g_aiState.doctrinePlannerInitLogged = true;
            aiLog("[smart_ai] smart-doctrine-planner enabled: 5 doctrines with 600-tick hysteresis");
        }

        PlayerEconomyStats localStats;
        RoomInventory localInv;
        const PlayerEconomyStats &stats = cachedStats ? *cachedStats
                                                      : (localStats = computePlayerEconomyStats(cp->world, cp->cplayer));
        const RoomInventory &inv = cachedInv ? *cachedInv
                                             : (collectRoomInventory(cp, localInv), localInv);

        int pendingRes = tactics.situation.valid ? tactics.situation.pendingResearchCount
                                                 : countPendingResearch(cp->world, cp->cplayer);
        int netMana = tactics.situation.valid ? tactics.situation.netManaPerSec
                                              : cp->cplayer->fun_4C1770();
        int maxMana = std::max(1, cp->cplayer->maxMana);
        int manaPct = std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / maxMana), 0, 100);
        int gold = cp->cplayer->money;

        int ownPower = 0;
        int crafterCount = 0;
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(c) || c->f3C_health <= 0) continue;
            ownPower += std::max(50, defenceFor(c));
            if (creatureHasJob(c, kJobManufacture)) ++crafterCount;
        }
        int maxObsPower = 0;
        int obsContacts = 0;
        for (int i = 0; i < 16; ++i) {
            if (!tactics.enemyMemory[i].seen) continue;
            ++obsContacts;
            maxObsPower = std::max(maxObsPower, tactics.enemyMemory[i].observedPower);
        }

        int scores[5] = {};
        // 0: BalancedTempo
        scores[0] = 52;
        if (stats.combatCount >= 5 && stats.meleeCount >= 2 && (stats.rangedOnlyCount + stats.magicCount) >= 2) {
            scores[0] += 12;
        }
        // 1: ArcaneResearch (v28.0 Phase F11 #61: Trim constant manaPct<55 bonus +15 -> +6 strictly while
        // pendingRes > 0 so ArcaneResearch stops hogging 57% of snapshots!)
        scores[1] = 35;
        if (pendingRes > 0) scores[1] += 25;
        else scores[1] -= 25;
        if (stats.combatCount > 0 && (stats.magicCount * 100) / std::max(1, stats.combatCount) >= 35) scores[1] += 18;
        if (inv.library.rooms == 0 && pendingRes > 0) scores[1] += 12;
        if (pendingRes > 0 && (manaPct < 55 || netMana < 25)) scores[1] += 6;
        // 2: FortifiedEngineer (v26.0 Wave 4H-C #6: Trim inflated choke/pressure base bonuses by -23
        // so non-fort archetypes keep ArcaneResearch/EarlyPressure/EconomyBoom instead of 63-94% FortifiedEngineer!)
        scores[2] = 35;
        if (tactics.adaptedPressureLevel >= 1) scores[2] += 14;
        if (tactics.chokepoints.size() >= 2u) scores[2] += 10;
        else if (!tactics.chokepoints.empty()) scores[2] += 6;
        if (crafterCount >= 2 && inv.workshop.rooms == 0) scores[2] += 16;
        if ((patch::smart_ai::enableDoors() && stats.doorCount < (int) tactics.chokepoints.size())
            || (patch::smart_ai::enableTraps() && stats.trapCount < (int) tactics.chokepoints.size() * 2)) {
            scores[2] += 8;
        }
        // 3: EarlyPressure
        scores[3] = 30;
        if (obsContacts > 0 && stats.combatCount >= std::max(4, (int) cp->iAMinimumCreatures)) scores[3] += 25;
        if (maxObsPower > 0 && ownPower >= maxObsPower) scores[3] += 22;
        if (tactics.macroPhase != PlayerTactics::MacroPhase::UnderSiege
            && stats.avgHpPercent >= 70 && stats.unhappyCount == 0) {
            scores[3] += 16;
        }
        if (stats.combatCount < 4 || stats.avgHpPercent < 55
            || tactics.paydayTight || tactics.macroPhase == PlayerTactics::MacroPhase::UnderSiege) {
            scores[3] -= 35;
        }
        // 4: EconomyBoom
        scores[4] = 35;
        if (gold < 4000 || tactics.paydayTight || tactics.goldNetPer300Ticks < 0) scores[4] += 26;
        int docLairDemand = std::max(inv.lair.used, stats.combatCount);
        if (inv.treasury.rooms == 0 || docLairDemand >= inv.lair.capacity || inv.hatchery.rooms == 0) scores[4] += 20;
        if (stats.impCount < 6 && stats.dungeonArea < 120) scores[4] += 14;
        if (gold >= 18000 && inv.treasury.rooms > 0 && !tactics.paydayTight) scores[4] -= 25;

        // v19.0 Unified Tactical Synergy: keep Doctrine aligned with KeeperArchetype & fair OpponentProfile
        // (gentle nudges so survival/economy always win in crisis while every keeper plays a coherent identity).
        bool healPendingDoc = isSpellPendingResearch(cp, kSpellHeal);
        switch (tactics.archetype) {
        case PlayerTactics::KeeperArchetype::ArcaneOverlord:
            scores[1] += 22;
            break;
        case PlayerTactics::KeeperArchetype::Trapmaster:
            scores[2] += 24;
            break;
        case PlayerTactics::KeeperArchetype::TempoAggressor:
            scores[3] += 20;
            break;
        case PlayerTactics::KeeperArchetype::DarkInquisitor:
            scores[0] += 14;
            scores[3] += 10;
            // P1 #7 + F11 (#61): Lift early Tech priority only while Heal is still pending!
            if (healPendingDoc && cp->cplayer->statictics.numberOfThingsResearched < 6 && pendingRes > 0) {
                scores[1] += 28;
            }
            break;
        case PlayerTactics::KeeperArchetype::BloodWarlord:
            scores[0] += 16;
            scores[3] += 16;
            if (healPendingDoc && cp->cplayer->statictics.numberOfThingsResearched < 6 && pendingRes > 0) {
                scores[1] += 26;
            }
            break;
        case PlayerTactics::KeeperArchetype::ShadowRaider:
            scores[3] += 14;
            scores[4] += 10;
            if (healPendingDoc && cp->cplayer->statictics.numberOfThingsResearched < 6 && pendingRes > 0) {
                scores[1] += 26;
            }
            break;
        case PlayerTactics::KeeperArchetype::Deprecated_Unused6:
            break;
        case PlayerTactics::KeeperArchetype::IronBastion:
            scores[2] += 22;
            scores[4] += 10;
            break;
        case PlayerTactics::KeeperArchetype::CrimsonAssassin:
            scores[3] += 18;
            scores[0] += 12;
            if (healPendingDoc && cp->cplayer->statictics.numberOfThingsResearched < 6 && pendingRes > 0) {
                scores[1] += 28;
            }
            break;
        case PlayerTactics::KeeperArchetype::PyroDespot:
            scores[1] += 20;
            scores[3] += 12;
            if (healPendingDoc && cp->cplayer->statictics.numberOfThingsResearched < 6 && pendingRes > 0) {
                scores[1] += 26;
            }
            break;
        case PlayerTactics::KeeperArchetype::GoldenTycoon:
            scores[4] += (gold < 16000 ? 18 : 6);
            scores[0] += 16;
            break;
        case PlayerTactics::KeeperArchetype::SiegeBreaker:
            scores[3] += 20;
            scores[0] += 10;
            break;
        case PlayerTactics::KeeperArchetype::JuggernautTide:
            scores[0] += 24;
            scores[3] += 12;
            break;
        case PlayerTactics::KeeperArchetype::DarkTemplar:
            scores[1] += 22;
            scores[0] += 14;
            break;
        case PlayerTactics::KeeperArchetype::HeroCrusader:
            scores[0] += 16;
            scores[3] += 14;
            if (healPendingDoc && cp->cplayer->statictics.numberOfThingsResearched < 6 && pendingRes > 0) {
                scores[1] += 28;
            }
            break;
        case PlayerTactics::KeeperArchetype::RiftTactician:
            scores[3] += 18;
            scores[4] += 12;
            break;
        }
        // v26.0 Wave 4H-B (#16): Stop 70.8% FortifiedEngineer drift — split opponent counter-doctrines
        // cleanly by archetype identity (Arcane/Aggressive Keepers counter HeavySiege/TurtleFortifier with
        // ArcaneResearch/EarlyPressure instead of all collapsing into FortifiedEngineer!).
        bool isFortArch = (tactics.archetype == PlayerTactics::KeeperArchetype::Trapmaster
                           || tactics.archetype == PlayerTactics::KeeperArchetype::IronBastion);
        bool isArcaneArch = (tactics.archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord
                             || tactics.archetype == PlayerTactics::KeeperArchetype::PyroDespot
                             || tactics.archetype == PlayerTactics::KeeperArchetype::DarkInquisitor
                             || tactics.archetype == PlayerTactics::KeeperArchetype::DarkTemplar);
        if (patch::smart_ai::fairOpponentProfiling() && tactics.opponentConfidence >= 55) {
            switch (tactics.opponentProfile) {
            case PlayerTactics::OpponentProfile::EarlyRaider:
            case PlayerTactics::OpponentProfile::FlankTunneler:
                if (isFortArch) scores[2] += 14;
                else if (isArcaneArch) { scores[1] += 10; scores[2] += 6; }
                else { scores[3] += 10; scores[2] += 6; }
                break;
            case PlayerTactics::OpponentProfile::TurtleFortifier:
                scores[1] += 16;
                if (!isFortArch) scores[3] += 12;
                break;
            case PlayerTactics::OpponentProfile::EcoBoomer:
                scores[3] += 18;
                break;
            case PlayerTactics::OpponentProfile::HeavySiege:
                if (isFortArch) scores[2] += 12;
                else if (isArcaneArch) scores[1] += 16;
                else scores[3] += 14;
                break;
            default:
                break;
            }
        }

        int bestIdx = 0;
        for (int i = 1; i < 5; ++i) {
            if (scores[i] > scores[bestIdx]) bestIdx = i;
        }
        int curIdx = std::clamp((int) tactics.activeDoctrine, 0, 4);
        PlayerTactics::Doctrine bestDoc = (PlayerTactics::Doctrine) bestIdx;
        bool changed = false;

        if (!tactics.doctrineLogged) {
            tactics.activeDoctrine = bestDoc;
            tactics.doctrineChangeTick = tick;
            tactics.doctrineLogged = true;
            changed = true;
        } else if (bestIdx != curIdx) {
            bool cooldownOk = (tick < tactics.doctrineChangeTick) || ((tick - tactics.doctrineChangeTick) >= 600u);
            if (cooldownOk && scores[bestIdx] >= scores[curIdx] + 15) {
                PlayerTactics::Doctrine prevDoc = tactics.activeDoctrine;
                tactics.activeDoctrine = bestDoc;
                tactics.doctrineChangeTick = tick;
                changed = true;
                if (patch::smart_ai::aiTelemetrySnapshots()) {
                    char reasonBuf[128];
                    snprintf(reasonBuf, sizeof(reasonBuf), "score=%d>cur=%d gold=%d mana=%d%% pend=%d",
                             scores[bestIdx], scores[curIdx], gold, manaPct, pendingRes);
                    logAiDecision(cp, &tactics, tick, "doctrine", doctrineName(bestDoc), doctrineName(prevDoc), reasonBuf);
                }
            }
        }

        // v29.0 A16-117: Change-only doctrine logging (periodic state already in AI_SNAPSHOT!)
        if (changed) {
            aiLog("[smart_ai] smart-doctrine: player=%d tick=%u doctrine=%s score=%d (Bal=%d Arc=%d Fort=%d Pres=%d Eco=%d)",
                  (int) cp->cplayer->f0_tagId, tick, doctrineName(tactics.activeDoctrine),
                  scores[(int) tactics.activeDoctrine], scores[0], scores[1], scores[2], scores[3], scores[4]);
        }

        // v19.0 Unified Tactical Synergy Profile: fuse Archetype + Doctrine + fair OpponentProfile +
        // MacroPhase/Tempo + actual built base into cohesive weights consumed by Tactics & Combat Micro.
        {
            PlayerTactics::SynergyProfile syn{};
            const auto arch = tactics.archetype;
            const auto opp = (patch::smart_ai::fairOpponentProfiling() && tactics.opponentConfidence >= 50)
                             ? tactics.opponentProfile
                             : PlayerTactics::OpponentProfile::Unknown;
            int casterPct = (stats.combatCount > 0) ? (stats.magicCount * 100 / stats.combatCount) : 0;
            bool prisonHasRoom = (inv.prison.rooms > 0 && inv.prison.used < std::max(1, inv.prison.capacity));

            // v31.0 Wave E12-3 (Variant C Adaptive Traps Without Doors): Heart Killbox (5 slots) + up to 3 narrow-choke
            // traps are always active even when !enableDoors(), so keep Trapmaster's trapKillboxWeight >= 65 intact!
            syn.trapKillboxWeight = 20
                + (arch == PlayerTactics::KeeperArchetype::Trapmaster ? 45 : 0)
                + (arch == PlayerTactics::KeeperArchetype::IronBastion ? 25 : 0)
                + (tactics.activeDoctrine == PlayerTactics::Doctrine::FortifiedEngineer ? 25 : 0)
                + (stats.trapCount + stats.doorCount >= 2 ? 15 : (inv.workshop.rooms > 0 ? 10 : 0))
                + ((opp == PlayerTactics::OpponentProfile::EarlyRaider
                    || opp == PlayerTactics::OpponentProfile::HeavySiege
                    || opp == PlayerTactics::OpponentProfile::FlankTunneler) ? 15 : 0);

            syn.captureWeight = 15
                + (arch == PlayerTactics::KeeperArchetype::DarkInquisitor ? 50 : 0)
                + (inv.prison.rooms > 0 ? 20 : 0)
                + (inv.torture.rooms > 0 ? 15 : 0)
                + (tactics.goodHeroesSeen ? 15 : 0);

            syn.casterPreserveWeight = 20
                + (arch == PlayerTactics::KeeperArchetype::ArcaneOverlord ? 45 : 0)
                + (tactics.activeDoctrine == PlayerTactics::Doctrine::ArcaneResearch ? 20 : 0)
                + (casterPct >= 35 ? 20 : (casterPct >= 20 ? 10 : 0))
                + (tactics.tempoState == PlayerTactics::TempoState::Recovering ? 15 : 0)
                + (opp == PlayerTactics::OpponentProfile::HeavySiege ? 10 : 0);

            syn.tempoBlitzWeight = 20
                + (arch == PlayerTactics::KeeperArchetype::TempoAggressor ? 45 : 0)
                + (arch == PlayerTactics::KeeperArchetype::SiegeBreaker ? 25 : 0)
                + (arch == PlayerTactics::KeeperArchetype::BloodWarlord
                   && (tactics.tempoState == PlayerTactics::TempoState::PowerWindow
                       || (stats.combatCount >= 10 && stats.avgLevelTenths >= 32)) ? 25 : 0)
                + (tactics.activeDoctrine == PlayerTactics::Doctrine::EarlyPressure ? 20 : 0)
                + (tactics.tempoState == PlayerTactics::TempoState::PowerWindow ? 20 : 0)
                + (tactics.activeOpPlan == PlayerTactics::OpPlan::PressAdvantage ? 15 : 0)
                + (opp == PlayerTactics::OpponentProfile::EcoBoomer ? 15 : 0)
                - (tactics.macroPhase == PlayerTactics::MacroPhase::UnderSiege ? 25 : 0);

            // v19.5/v21.0 Twelve Keepers specialized synergy weights
            syn.veteranSnowballWeight = 15
                + (arch == PlayerTactics::KeeperArchetype::BloodWarlord ? 55 : 0)
                + (arch == PlayerTactics::KeeperArchetype::SiegeBreaker ? 20 : 0)
                + (arch == PlayerTactics::KeeperArchetype::GoldenTycoon && inv.combatPit.rooms >= 2 ? 25 : 0)
                + (inv.combatPit.rooms > 0 ? 15 : 0)
                + (stats.maxLevel >= 5 ? 15 : 0)
                + (inv.graveyard.rooms > 0 ? 10 : 0);

            syn.guerillaRaidWeight = 15
                + (arch == PlayerTactics::KeeperArchetype::ShadowRaider ? 55 : 0)
                + (arch == PlayerTactics::KeeperArchetype::SiegeBreaker ? 30 : 0)
                + (arch == PlayerTactics::KeeperArchetype::CrimsonAssassin ? 20 : 0)
                + (arch == PlayerTactics::KeeperArchetype::TempoAggressor ? 15 : 0)
                + (opp == PlayerTactics::OpponentProfile::TurtleFortifier ? 20 : 0)
                + (opp == PlayerTactics::OpponentProfile::ArcaneController ? 15 : 0)
                + (tactics.activeOpPlan == PlayerTactics::OpPlan::FlankProbe ? 15 : 0);

            syn.necroWeight = 0;  // v29.0 A14-0b: NecroLord removed

            syn.bastionWeight = 10
                + (arch == PlayerTactics::KeeperArchetype::IronBastion ? 65 : 0)
                + (inv.workshop.rooms > 0 ? 10 : 0)
                + (inv.temple.rooms > 0 ? 15 : 0)
                + ((opp == PlayerTactics::OpponentProfile::EarlyRaider
                    || opp == PlayerTactics::OpponentProfile::HeavySiege) ? 10 : 0);

            syn.assassinWeight = 10
                + (arch == PlayerTactics::KeeperArchetype::CrimsonAssassin ? 65 : 0)
                + (inv.torture.rooms > 0 ? 15 : 0)
                + (opp == PlayerTactics::OpponentProfile::ArcaneController ? 15 : 0);

            syn.pyroWeight = 10
                + (arch == PlayerTactics::KeeperArchetype::PyroDespot ? 65 : 0)
                + (cp->cplayer->fun_4BAFA0(kSpellInferno) == 3 ? 15 : 0)
                + ((opp == PlayerTactics::OpponentProfile::HeavySiege
                    || opp == PlayerTactics::OpponentProfile::TurtleFortifier) ? 10 : 0);

            syn.tycoonWeight = 10
                + (arch == PlayerTactics::KeeperArchetype::GoldenTycoon ? 65 : 0)
                + (gold >= 16000 ? 15 : 0)
                + (inv.combatPit.rooms >= 2 ? 15 : 0);

            syn.siegeWeight = 10
                + (arch == PlayerTactics::KeeperArchetype::SiegeBreaker ? 65 : 0)
                + (opp == PlayerTactics::OpponentProfile::TurtleFortifier ? 25 : 0)
                + (tactics.observedEnemyFortCount >= 2 ? 15 : 0);

            syn.antiCasterFocus = 15
                + (opp == PlayerTactics::OpponentProfile::ArcaneController ? 55 : 0)
                + (arch == PlayerTactics::KeeperArchetype::CrimsonAssassin ? 45 : 0)
                + (arch == PlayerTactics::KeeperArchetype::ShadowRaider ? 25 : 0)
                + (arch == PlayerTactics::KeeperArchetype::TempoAggressor ? 15 : 0);

            syn.flankBreachBias = 20
                + (arch == PlayerTactics::KeeperArchetype::SiegeBreaker ? 45 : 0)
                + (arch == PlayerTactics::KeeperArchetype::ShadowRaider ? 40 : 0)
                + (arch == PlayerTactics::KeeperArchetype::TempoAggressor ? 35 : 0)
                + (opp == PlayerTactics::OpponentProfile::TurtleFortifier ? 40 : 0)
                + (tactics.activeOpPlan == PlayerTactics::OpPlan::FlankProbe ? 20 : 0);

            // v29.0 A6-10: When !enableTraps(), KEEP trapKillboxWeight intact (Bile Demons/Workshop/ChokeControl!),
            // and boost Trapmaster's veteranSnowball/siege/casterPreserve so Trapmaster thrives without traps!
            if (!patch::smart_ai::enableTraps() && arch == PlayerTactics::KeeperArchetype::Trapmaster) {
                syn.veteranSnowballWeight += 25;
                syn.siegeWeight += 25;
                syn.casterPreserveWeight += 20;
            }
            syn.juggernautWeight = 10
                + (arch == PlayerTactics::KeeperArchetype::JuggernautTide ? 65 : 0)
                + (inv.combatPit.rooms >= 2 ? 15 : 0)
                + (stats.meleeCount >= 8 ? 10 : 0);
            syn.templarWeight = 10
                + (arch == PlayerTactics::KeeperArchetype::DarkTemplar ? 65 : 0)
                + (inv.temple.rooms > 0 ? 15 : 0)
                + (cp->cplayer->GetNumberOfCreaturesOfType(23u) > 0u ? 10 : 0);
            syn.crusaderWeight = 10
                + (arch == PlayerTactics::KeeperArchetype::HeroCrusader ? 65 : 0)
                + (inv.prison.rooms > 0 ? 10 : 0)
                + (inv.torture.rooms > 0 ? 15 : 0);
            syn.riftWeight = 10
                + (arch == PlayerTactics::KeeperArchetype::RiftTactician ? 65 : 0)
                + (tactics.passport.isIslandMap ? 15 : 0)
                + (countRoomsOfType(cp, CRoom_typeId_Entrance) >= 2 ? 10 : 0);
            // Cross-synergy boosts for the 4 new archetypes so all existing subsystems reinforce them!
            if (arch == PlayerTactics::KeeperArchetype::JuggernautTide) {
                syn.veteranSnowballWeight += 35;
            } else if (arch == PlayerTactics::KeeperArchetype::DarkTemplar) {
                syn.casterPreserveWeight += 25;
                syn.bastionWeight += 25;
            } else if (arch == PlayerTactics::KeeperArchetype::HeroCrusader) {
                syn.captureWeight += 55;
            } else if (arch == PlayerTactics::KeeperArchetype::RiftTactician) {
                syn.guerillaRaidWeight += 40;
                syn.flankBreachBias += 40;
            }
            syn.juggernautWeight = std::clamp(syn.juggernautWeight, 0, 100);
            syn.templarWeight = std::clamp(syn.templarWeight, 0, 100);
            syn.crusaderWeight = std::clamp(syn.crusaderWeight, 0, 100);
            syn.riftWeight = std::clamp(syn.riftWeight, 0, 100);
            syn.trapKillboxWeight = std::clamp(syn.trapKillboxWeight, 0, 100);
            syn.captureWeight = std::clamp(syn.captureWeight, 0, 100);
            syn.casterPreserveWeight = std::clamp(syn.casterPreserveWeight, 0, 100);
            syn.tempoBlitzWeight = std::clamp(syn.tempoBlitzWeight, 0, 100);
            syn.veteranSnowballWeight = std::clamp(syn.veteranSnowballWeight, 0, 100);
            syn.guerillaRaidWeight = std::clamp(syn.guerillaRaidWeight, 0, 100);
            syn.necroWeight = std::clamp(syn.necroWeight, 0, 100);
            syn.bastionWeight = std::clamp(syn.bastionWeight, 0, 100);
            syn.assassinWeight = std::clamp(syn.assassinWeight, 0, 100);
            syn.pyroWeight = std::clamp(syn.pyroWeight, 0, 100);
            syn.tycoonWeight = std::clamp(syn.tycoonWeight, 0, 100);
            syn.siegeWeight = std::clamp(syn.siegeWeight, 0, 100);
            syn.antiCasterFocus = std::clamp(syn.antiCasterFocus, 0, 100);
            syn.flankBreachBias = std::clamp(syn.flankBreachBias, 0, 100);
            syn.captureModeActive = (syn.captureWeight >= 45 && prisonHasRoom && syn.necroWeight < 65);
            tactics.synergy = syn;

            const int domVals[16] = {
                syn.trapKillboxWeight, syn.captureWeight, syn.casterPreserveWeight, syn.tempoBlitzWeight,
                syn.veteranSnowballWeight, syn.guerillaRaidWeight, syn.necroWeight, syn.bastionWeight,
                syn.assassinWeight, syn.pyroWeight, syn.tycoonWeight, syn.siegeWeight,
                syn.juggernautWeight, syn.templarWeight, syn.crusaderWeight, syn.riftWeight
            };
            static const char *kDomNames[16] = {
                "TrapKillbox", "InquisitorCapture", "ArcanePreserve", "TempoBlitz",
                "BloodWarlord", "ShadowRaider", "Deprecated", "IronBastion",
                "CrimsonAssassin", "PyroDespot", "GoldenTycoon", "SiegeBreaker",
                "JuggernautTide", "DarkTemplar", "HeroCrusader", "RiftTactician"
            };
            int dom = 0, domVal = domVals[0];
            for (int di = 1; di < 16; ++di) {
                if (domVals[di] > domVal) { dom = di; domVal = domVals[di]; }
            }
            bool logDue = !tactics.synergyLogged
                          || (dom != tactics.lastDominantSynergy
                              && (tick < tactics.lastSynergyLogTick || (tick - tactics.lastSynergyLogTick) >= 300u))
                          || (tick >= tactics.lastSynergyLogTick && (tick - tactics.lastSynergyLogTick) >= 1800u);
            if (logDue) {
                tactics.synergyLogged = true;
                tactics.lastSynergyLogTick = tick;
                tactics.lastDominantSynergy = dom;
                aiLog("[smart_ai] tactical-synergy: player=%d tick=%u focus=%s(w=%d) "
                      "weights=(trap=%d cap=%d(%d) cast=%d blitz=%d vet=%d raid=%d necro=%d bast=%d assn=%d pyro=%d tyc=%d siege=%d jugg=%d temp=%d crus=%d rift=%d)",
                      (int) cp->cplayer->f0_tagId, tick, kDomNames[dom], domVal,
                      syn.trapKillboxWeight, syn.captureWeight, (int) syn.captureModeActive,
                      syn.casterPreserveWeight, syn.tempoBlitzWeight,
                      syn.veteranSnowballWeight, syn.guerillaRaidWeight,
                      syn.necroWeight, syn.bastionWeight, syn.assassinWeight,
                      syn.pyroWeight, syn.tycoonWeight, syn.siegeWeight,
                      syn.juggernautWeight, syn.templarWeight, syn.crusaderWeight, syn.riftWeight);
            }
        }
    }

    void evaluateOperationalPlan(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                 const PlayerEconomyStats *cachedStats) {
        if (!patch::smart_ai::smartOperationalPlanner() || !cp || !cp->cplayer || !cp->world) return;
        if (!g_aiState.operationalPlannerInitLogged) {
            g_aiState.operationalPlannerInitLogged = true;
            aiLog("[smart_ai] smart-operational-planner enabled: 5 operational plans & dynamic scan scaling");
        }

        PlayerEconomyStats localStats;
        const PlayerEconomyStats &stats = cachedStats ? *cachedStats
                                                      : (localStats = computePlayerEconomyStats(cp->world, cp->cplayer));

        // v16.2 fix: Use exact fair-vision heartInDanger (same as updateTacticalPattern),
        // eliminating 10,000-tick false EmergencyDefense locks on stale respondToAttack slots (FaceOff!).
        bool heartThreat = tactics.situation.valid ? tactics.situation.heartInDanger
                                                   : (tactics.macroPhase == PlayerTactics::MacroPhase::UnderSiege);

        int ownPower = 0;
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(c) || c->f3C_health <= 0) continue;
            ownPower += std::max(50, defenceFor(c));
        }

        int maxObsPower = 0;
        int minAliveObsPower = INT32_MAX;
        int aliveKnownKeepers = 0;
        bool anyKnownTarget = false;
        // v26.0 Wave 4G (#47): Track minAliveObsPower strictly across LIVE hostile Keepers (excluding
        // eliminated players, g_goodPlayerId Heroes & g_neutralPlayerId!). Identical to maxObsPower in 1v1,
        // and breaks 3P/4P FFA ContainChokes deadlocks where 3 players hid behind a distant leader's maxObsPower!
        int plGuardRm1 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardRm1 < 32; ++plGuardRm1) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextP = other->nextIdx;
            pTag = (nextP == pTag) ? 0u : nextP;
            if (other == cp->cplayer || other->status != 0) continue;
            if (other->f0_tagId == dk2::g_goodPlayerId || other->f0_tagId == dk2::g_neutralPlayerId) continue;
            if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
            int idx = (int) (other->playerNumber & 15u);
            bool hasBr = cp->enemyBreaches[idx].tunnelsLeft > 0;
            const PlayerTactics::EnemyContactMemory &mem = tactics.enemyMemory[idx];
            if (mem.seen || hasBr) {
                bool hasCoord = (hasBr || mem.hasDiscoveredRoom || mem.lastContactX || mem.lastContactY);
                if (hasCoord) anyKnownTarget = true;
                maxObsPower = std::max(maxObsPower, mem.observedPower);
                if (hasCoord && mem.observedPower > 0) {
                    ++aliveKnownKeepers;
                    minAliveObsPower = std::min(minAliveObsPower, mem.observedPower);
                }
            }
        }
        // Fallback for non-Keeper hostile contacts (e.g. Hero-only maps with 0 enemy Keepers)
        if (!anyKnownTarget) {
            for (int i = 0; i < 16; ++i) {
                bool hasBr = cp->enemyBreaches[i].tunnelsLeft > 0;
                const PlayerTactics::EnemyContactMemory &mem = tactics.enemyMemory[i];
                if (mem.seen || hasBr) {
                    if (hasBr || mem.hasDiscoveredRoom || mem.lastContactX || mem.lastContactY) {
                        anyKnownTarget = true;
                    }
                    maxObsPower = std::max(maxObsPower, mem.observedPower);
                }
            }
        }
        int targetObsPower = (aliveKnownKeepers >= 2 && minAliveObsPower < INT32_MAX && minAliveObsPower > 0)
                             ? minAliveObsPower : maxObsPower;

        int scores[5] = {};
        // 0: ContainChokes
        scores[0] = 60 + (!tactics.chokepoints.empty() ? 15 : 0) + (tactics.adaptedPressureLevel >= 1 ? 10 : 0);
        // 1: PressAdvantage
        scores[1] = 20;
        int opManaPct = (cp->cplayer->maxMana > 0)
                        ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana), 0, 100)
                        : 0;
        // v26.0 (#6a + Wave 4G #47): Discount stale peak obsPwr proportionally to kill advantage & use targetObsPower
        // across ALL 5 PressAdvantage/FlankProbe branches so 3P/4P armies cleanly break the +18 hysteresis (103)!
        int killsAdv = std::max(0, (int) cp->cplayer->statictics.enemyCreaturesKilled - tactics.totalArmyLosses);
        int effObsPower = std::max(targetObsPower * 55 / 100, targetObsPower - killsAdv * 55);
        bool goldExhausted = isMapGoldExhausted(cp, tactics, tick);
        // v31.0 Wave E11-3: Removed contradictory shadowRaiderEarlyHold so ShadowRaider preserves its tempo identity!
        if (anyKnownTarget && stats.combatCount >= std::max(4, (int) cp->iAMinimumCreatures)
            && stats.avgHpPercent >= 68 && (!tactics.paydayTight || goldExhausted)
            && ownPower * 100 >= std::max(300, effObsPower) * 110) {
            scores[1] = 88;
        }
        // v26.0 Wave 4D (#29): On an exhausted-gold map, waiting for gold that no longer exists guarantees
        // infinite ContainChokes/RegroupRecover stalemates! Break hysteresis (+18) cleanly & press!
        if (goldExhausted && anyKnownTarget && !heartThreat && stats.combatCount >= 8
            && stats.avgHpPercent >= 68
            && ownPower * 100 >= std::max(300, effObsPower) * 100) {
            scores[1] = std::max(scores[1], 106);
        }
        // v13.6 smart-timing-pressure: launch a calculated timing push when AI hits strong
        // army/level/mana tempo and fair vision shows an unfortified/greedy opponent.
        if (patch::smart_ai::smartTimingPressure() && anyKnownTarget && !tactics.paydayTight
            && stats.combatCount >= 12 && stats.avgLevelTenths >= 32
            && stats.avgHpPercent >= 72 && opManaPct >= 45
            && tactics.observedEnemyFortCount == 0
            && ownPower * 100 >= std::max(300, targetObsPower) * 105) {
            scores[1] = std::max(scores[1], 96);
        }
        // v15.0/v22.2 Kill-Switch Dominance & Post-Skirmish Counter-Push:
        // when our army clearly dominates OR just won a skirmish healthy, seize tempo & press!
        int killsTotalDom = std::max(0, (int) cp->cplayer->statictics.enemyCreaturesKilled);
        bool winningCounterPush = anyKnownTarget && !heartThreat && stats.combatCount >= 8
                                  && stats.avgHpPercent >= 72
                                  && isPostSkirmishWindowActive(&tactics, tick)
                                  && ownPower * 100 >= std::max(300, targetObsPower) * 100;
        if (winningCounterPush) {
            scores[1] = std::max(scores[1], 116);
        }
        if (anyKnownTarget && !heartThreat && stats.combatCount >= 11 && stats.avgHpPercent >= 72
            && (killsTotalDom >= tactics.totalArmyLosses + 8
                || ownPower * 100 >= std::max(300, targetObsPower) * 135)) {
            scores[1] = std::max(scores[1], 114);
        }
        // v27.0 Wave 2: Unified Veto Hierarchy (Gambit Execution / Anti-Stalemate Decay / TimingPush / ExposedRear)
        // Breaks 4P ContainChokes + TurtleFortifier deadlocks once anti-stalemate timer fires!
        if (anyKnownTarget && !heartThreat && stats.avgHpPercent >= 70) {
            if (tactics.stalemateBreakActive) {
                scores[1] = std::max(scores[1], 122);
            } else if (tactics.activeGambitPhase == PlayerTactics::GambitPhase::Execute
                       && stats.combatCount >= 10) {
                scores[1] = std::max(scores[1], 118);
            } else if ((tactics.activeTempoMode == PlayerTactics::TempoModeKind::TimingPush
                        || tactics.activeTempoMode == PlayerTactics::TempoModeKind::ExposedRear)
                       && stats.combatCount >= 10) {
                scores[1] = std::max(scores[1], 112);
            }
            if (tactics.lanchesterHoldActive && !tactics.stalemateBreakActive && !winningCounterPush) {
                scores[1] = std::min(scores[1], 72);
            }
        }
        // 2: FlankProbe
        scores[2] = 20;
        if (stats.combatCount >= 5 && stats.avgHpPercent >= 70 && !tactics.paydayTight) {
            if (!anyKnownTarget && !tactics.briefingPois.empty()) scores[2] = 78;
            else if (anyKnownTarget && ownPower * 100 >= std::max(300, targetObsPower) * 85) scores[2] = 74;
        }
        // 3: RegroupRecover (v22.2 + v26.0 #29: never hijack a healthy winning army OR an exhausted-gold
        // army just because creatures are unhappy from zero map gold!)
        scores[3] = 25;
        bool trulyHurt = (stats.avgHpPercent < 62 || stats.unconsciousCount >= 2
                          || (!goldExhausted && stats.unhappyCount >= 5));
        bool recoveringLow = (tactics.tempoState == PlayerTactics::TempoState::Recovering && stats.avgHpPercent < 72);
        bool postSkirmishNeedHeal = (isPostSkirmishWindowActive(&tactics, tick) && !winningCounterPush);
        if (trulyHurt || recoveringLow || postSkirmishNeedHeal) {
            scores[3] = 96;
        }
        // 4: EmergencyDefense
        // P1 #6: Don't lock a dominant 4P leader (>=1.8x army & Heart NOT directly threatened) into passive EmergencyDefense!
        bool dominantLeaderSafeHeart = (!heartThreat && stats.combatCount >= 16
                                        && maxObsPower > 0 && ownPower * 10 >= maxObsPower * 18);
        scores[4] = heartThreat ? 120
                    : ((tactics.macroPhase == PlayerTactics::MacroPhase::UnderSiege && !dominantLeaderSafeHeart) ? 115 : 10);

        int bestIdx = 0;
        for (int i = 1; i < 5; ++i) {
            if (scores[i] > scores[bestIdx]) bestIdx = i;
        }
        int curIdx = std::clamp((int) tactics.activeOpPlan, 0, 4);
        PlayerTactics::OpPlan bestPlan = (PlayerTactics::OpPlan) bestIdx;
        bool changed = false;

        if (!tactics.opPlanLogged) {
            tactics.activeOpPlan = bestPlan;
            tactics.opPlanChangeTick = tick;
            tactics.opPlanLogged = true;
            changed = true;
        } else if (bestIdx != curIdx) {
            bool emergencyJump = (bestPlan == PlayerTactics::OpPlan::EmergencyDefense && heartThreat);
            // Pass #11 + v28.0 Gate Fix: Instant exit from stale EmergencyDefense when Heart is safe,
            // EXCEPT when SurvivalSiege veto (smart_ai_core.cpp) would immediately force EmergencyDefense back
            // on the same tick (fixes 33k-line/match synchronous disk-log ping-pong on 3P/4P maps!).
            bool staleEmergencyExit = (tactics.activeOpPlan == PlayerTactics::OpPlan::EmergencyDefense
                                       && tactics.activePriority != PlayerTactics::TacticalPriority::SurvivalSiege
                                       && !heartThreat && scores[4] <= 20 && scores[bestIdx] >= 80);
            bool cooldownOk = (tick < tactics.opPlanChangeTick) || ((tick - tactics.opPlanChangeTick) >= 600u);
            if (emergencyJump || staleEmergencyExit || (cooldownOk && scores[bestIdx] >= scores[curIdx] + 18)) {
                PlayerTactics::OpPlan prevPlan = tactics.activeOpPlan;
                tactics.activeOpPlan = bestPlan;
                tactics.opPlanChangeTick = tick;
                changed = true;
                if (patch::smart_ai::aiTelemetrySnapshots()) {
                    char reasonBuf[128];
                    snprintf(reasonBuf, sizeof(reasonBuf), "ownPwr=%d tgtObs=%d maxObs=%d avgHp=%d%% heartThreat=%d",
                             ownPower, targetObsPower, maxObsPower, stats.avgHpPercent, (int) heartThreat);
                    logAiDecision(cp, &tactics, tick, "opPlan", opPlanName(bestPlan), opPlanName(prevPlan), reasonBuf);
                }
            }
        }

        if (changed || shouldLogThrottled(tactics.opPlanLogSet, tactics.lastOpPlanLogTick, tick, 600u)) {
            aiLog("[smart_ai] smart-op-plan: player=%d tick=%u plan=%s score=%d ownPwr=%d tgtObs=%d maxObs=%d avgHp=%d%% knownTarget=%d",
                  (int) cp->cplayer->f0_tagId, tick, opPlanName(tactics.activeOpPlan),
                  scores[(int) tactics.activeOpPlan], ownPower, targetObsPower, maxObsPower, stats.avgHpPercent, (int) anyKnownTarget);
        }
    }

    // v31.0 Wave E11-5: Deterministic archetype -> StyleBias mapping (replaces random h%5u that cost -20 p.p. WR!).
    PlayerTactics::StyleBias styleBiasForArchetype(const dk2::MyComputerPlayer *cp,
                                                   PlayerTactics::KeeperArchetype arch) {
        if (cp && (((cp->flags2 & MCPF2_NeverAttack) != 0)
                   || ((cp->buildFlags & MCPBF_IAOnlyAttackAttackers) != 0))) {
            return PlayerTactics::StyleBias::Fortress;
        }
        switch (arch) {
        case PlayerTactics::KeeperArchetype::TempoAggressor:
        case PlayerTactics::KeeperArchetype::ShadowRaider:
        case PlayerTactics::KeeperArchetype::CrimsonAssassin:
        case PlayerTactics::KeeperArchetype::SiegeBreaker:
            return PlayerTactics::StyleBias::Aggressive;
        case PlayerTactics::KeeperArchetype::IronBastion:
        case PlayerTactics::KeeperArchetype::Trapmaster:
            return PlayerTactics::StyleBias::Fortress;
        case PlayerTactics::KeeperArchetype::ArcaneOverlord:
        case PlayerTactics::KeeperArchetype::PyroDespot:
        case PlayerTactics::KeeperArchetype::DarkTemplar:
            return PlayerTactics::StyleBias::Arcane;
        case PlayerTactics::KeeperArchetype::GoldenTycoon:
        case PlayerTactics::KeeperArchetype::RiftTactician:
        case PlayerTactics::KeeperArchetype::DarkInquisitor:
            return PlayerTactics::StyleBias::Opportunist;
        case PlayerTactics::KeeperArchetype::BloodWarlord:
        case PlayerTactics::KeeperArchetype::JuggernautTide:
        case PlayerTactics::KeeperArchetype::HeroCrusader:
        default:
            return PlayerTactics::StyleBias::Measured;
        }
    }

    void evaluateTacticalPattern(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                 const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv) {
        if (!patch::smart_ai::smartTacticalPatterns() || !cp || !cp->cplayer || !cp->world) return;
        if (!g_aiState.tacticalPatternsInitLogged) {
            g_aiState.tacticalPatternsInitLogged = true;
            aiLog("[smart_ai] smart-tactical-patterns enabled: 5 patterns + archetype-locked StyleBias with 720t hysteresis");
        }

        // Always keep StyleBias deterministically locked to current archetype (+ map defensive flags)!
        PlayerTactics::StyleBias expectedStyle = styleBiasForArchetype(cp, tactics.archetype);
        if (!tactics.styleBiasInit) {
            tactics.styleBiasInit = true;
            tactics.styleBias = expectedStyle;
            tactics.patternBaseLosses = tactics.totalArmyLosses;
        } else if (tactics.archetypeInitialized && tactics.styleBias != expectedStyle) {
            tactics.styleBias = expectedStyle;
        }

        PlayerEconomyStats localStats;
        RoomInventory localInv;
        const PlayerEconomyStats &stats = cachedStats ? *cachedStats
                                                      : (localStats = computePlayerEconomyStats(cp->world, cp->cplayer));
        const RoomInventory &inv = cachedInv ? *cachedInv
                                             : (collectRoomInventory(cp, localInv), localInv);

        int gold = cp->cplayer->money;
        int flow = tactics.goldNetPer300Ticks;
        int payRisk = tactics.situation.valid ? tactics.situation.paydayRiskIndex
                                              : (tactics.paydayTight ? 75 : 0);
        int manaPct = tactics.situation.valid ? tactics.situation.manaPct
                                              : std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / std::max(1, cp->cplayer->maxMana)), 0, 100);
        int obsContacts = 0;
        int maxObsPwr = 0;
        for (int i = 0; i < 16; ++i) {
            if (tactics.enemyMemory[i].seen) {
                ++obsContacts;
                maxObsPwr = std::max(maxObsPwr, tactics.enemyMemory[i].observedPower);
            }
        }
        int ownPower = 0;
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(c) || c->f3C_health <= 0) continue;
            ownPower += std::max(50, defenceFor(c));
        }

        bool heartThreat = tactics.situation.valid ? tactics.situation.heartInDanger
                                                   : (tactics.macroPhase == PlayerTactics::MacroPhase::UnderSiege);
        bool fighting = hasRealCombatImpl(cp);
        int recentPatLosses = std::max(0, tactics.totalArmyLosses - tactics.patternBaseLosses);
        int pendingRes = tactics.situation.valid ? tactics.situation.pendingResearchCount
                                                 : countPendingResearch(cp->world, cp->cplayer);
        int unscoutedPois = 0;
        for (const PlayerTactics::StaticPoi &poi : tactics.briefingPois) {
            if (!poi.scouted && poi.kind != 4u && poi.kind != 5u) ++unscoutedPois;
        }

        int scores[5] = {};
        // 0: ChokeControl
        scores[0] = 52 + (!tactics.chokepoints.empty() ? 14 : 0)
                    + (tactics.adaptedPressureLevel >= 1 ? 12 : 0)
                    + (inv.workshop.rooms > 0 ? 10 : 0)
                    + (tactics.activeDoctrine == PlayerTactics::Doctrine::FortifiedEngineer ? 14 : 0);
        // 1: ActivePressure
        scores[1] = 35;
        if (obsContacts > 0 && stats.combatCount >= std::max(4, (int) cp->iAMinimumCreatures)
            && stats.avgHpPercent >= 68 && !tactics.paydayTight && !heartThreat) {
            scores[1] += 38;
            if (ownPower * 100 >= std::max(300, maxObsPwr) * 110) scores[1] += 22;
        }
        if (tactics.activeOpPlan == PlayerTactics::OpPlan::PressAdvantage) scores[1] += 18;
        if (tactics.activeDoctrine == PlayerTactics::Doctrine::EarlyPressure) scores[1] += 12;
        if (stats.avgHpPercent < 58 || tactics.paydayTight || heartThreat) scores[1] -= 45;

        // 2: FlankRecon
        scores[2] = 36 + (unscoutedPois > 0 ? 20 : 0) + (obsContacts == 0 ? 18 : 0)
                    + (stats.combatCount >= 4 ? 10 : -15)
                    + (tactics.activeOpPlan == PlayerTactics::OpPlan::FlankProbe ? 18 : 0);
        if (heartThreat || payRisk >= 70) scores[2] -= 30;

        // 3: RegroupRecover
        scores[3] = 28;
        if (heartThreat || tactics.macroPhase == PlayerTactics::MacroPhase::UnderSiege) scores[3] += 80;
        if (stats.avgHpPercent < 62) scores[3] += 48;
        if (recentPatLosses >= 3 || stats.unconsciousCount >= 2 || stats.unhappyCount >= 2) scores[3] += 36;
        if (tactics.tempoState == PlayerTactics::TempoState::Recovering
            || isPostSkirmishWindowActive(&tactics, tick)) scores[3] += 26;

        // 4: ResourcePush
        scores[4] = 32;
        if (gold < 2500 || tactics.paydayTight || payRisk >= 60) scores[4] += 55;
        if (gold < 1200 && !heartThreat) scores[4] += 40;
        if (flow < 0) scores[4] += 22;
        int patLairDemand = std::max(inv.lair.used, stats.combatCount);
        if (inv.treasury.rooms == 0 || patLairDemand >= inv.lair.capacity || inv.hatchery.rooms == 0) scores[4] += 30;
        if (tactics.activeDoctrine == PlayerTactics::Doctrine::EconomyBoom) scores[4] += 14;
        if (gold >= 16000 && !tactics.paydayTight && payRisk < 20) scores[4] -= 35;

        // v19.0/v21.1 Unified Tactical Synergy nudges for TacticalPattern coherence
        if (tactics.synergy.trapKillboxWeight >= 60) scores[0] += 14;
        if (tactics.synergy.captureModeActive) scores[0] += 10;
        if (tactics.synergy.bastionWeight >= 55 && !heartThreat && stats.combatCount >= 12 && stats.avgLevelTenths >= 25) {
            // IronBastion endgame steamroller: push out with fortified rich army once leveled!
            scores[1] += 24;
        }
        if (tactics.synergy.tempoBlitzWeight >= 60 && !heartThreat && stats.avgHpPercent >= 65) {
            scores[1] += 14;
            scores[2] += 8;
        }
        if (tactics.synergy.casterPreserveWeight >= 60) {
            scores[0] += 8;
            if (stats.avgHpPercent < 75) scores[3] += 10;
        }
        if (tactics.synergy.flankBreachBias >= 60 && !heartThreat) {
            scores[2] += 12;
        }

        // StyleBias modifiers: shape flavor cleanly without overriding survival
        switch (tactics.styleBias) {
        case PlayerTactics::StyleBias::Aggressive:
            scores[1] += 16;
            scores[2] += 10;
            scores[0] -= 6;
            break;
        case PlayerTactics::StyleBias::Fortress:
            scores[0] += 18;
            scores[3] += 8;
            scores[1] -= 6;
            break;
        case PlayerTactics::StyleBias::Arcane:
            scores[2] += (pendingRes > 0 || manaPct >= 50) ? 14 : 4;
            scores[0] += 10;
            break;
        case PlayerTactics::StyleBias::Opportunist:
            scores[2] += 14;
            scores[4] += 12;
            scores[1] += 8;
            break;
        case PlayerTactics::StyleBias::Measured:
        default:
            scores[0] += 8;
            scores[4] += 6;
            break;
        }

        // Self-reflection outcome signals
        if (patch::smart_ai::smartOutcomeReflection()) {
            if (tactics.outcome.confCombat < 0) {
                scores[3] += std::min(30, -tactics.outcome.confCombat * 2);
                scores[1] -= std::min(25, -tactics.outcome.confCombat);
            }
            if (tactics.outcome.confEconomy < 0) {
                scores[4] += std::min(30, -tactics.outcome.confEconomy * 2);
            }
        }

        // Fair observed opponent countermeasures
        if (patch::smart_ai::fairOpponentProfiling()) {
            switch (tactics.opponentProfile) {
            case PlayerTactics::OpponentProfile::EarlyRaider:
            case PlayerTactics::OpponentProfile::FlankTunneler:
                scores[0] += 18;
                scores[3] += 10;
                break;
            case PlayerTactics::OpponentProfile::TurtleFortifier:
                scores[2] += 18;
                scores[4] += 12;
                scores[1] -= 15;
                break;
            case PlayerTactics::OpponentProfile::EcoBoomer:
                scores[1] += 20;
                break;
            case PlayerTactics::OpponentProfile::HeavySiege:
                scores[0] += 16;
                break;
            default:
                break;
            }
        }

        int bestIdx = 0;
        int secondIdx = 1;
        if (scores[1] > scores[0]) {
            bestIdx = 1;
            secondIdx = 0;
        }
        for (int i = 2; i < 5; ++i) {
            if (scores[i] > scores[bestIdx]) {
                secondIdx = bestIdx;
                bestIdx = i;
            } else if (scores[i] > scores[secondIdx]) {
                secondIdx = i;
            }
        }

        int curIdx = std::clamp((int) tactics.activePattern, 0, 4);
        PlayerTactics::TacticalPattern bestPat = (PlayerTactics::TacticalPattern) bestIdx;
        bool changed = false;

        if (!tactics.patternLogged) {
            tactics.activePattern = bestPat;
            tactics.patternChangeTick = tick;
            tactics.patternLogged = true;
            changed = true;
        } else if (bestIdx != curIdx) {
            bool urgentRecover = (bestPat == PlayerTactics::TacticalPattern::RegroupRecover)
                                 && (heartThreat || stats.avgHpPercent < 50);
            bool urgentEco = (bestPat == PlayerTactics::TacticalPattern::ResourcePush)
                             && (!heartThreat && !fighting && gold < 1200);
            bool outcomeForced = patch::smart_ai::smartOutcomeReflection() && tactics.outcome.forcePatternReeval;
            // v31.0 Wave E11-5: Raise hysteresis 480t -> 720t while adding staleEcoExit so rich Keepers
            // (>=16k gold, !paydayTight) NEVER stay locked in ResourcePush after GreedScaleBoom!
            bool staleEcoExit = (tactics.activePattern == PlayerTactics::TacticalPattern::ResourcePush
                                 && gold >= 16000 && !tactics.paydayTight && payRisk < 20 && scores[bestIdx] >= 65);
            bool cooldownOk = (tick < tactics.patternChangeTick) || ((tick - tactics.patternChangeTick) >= 720u);
            if (urgentRecover || urgentEco || staleEcoExit || outcomeForced
                || (cooldownOk && scores[bestIdx] >= scores[curIdx] + 20)) {
                PlayerTactics::TacticalPattern prevPat = tactics.activePattern;
                tactics.activePattern = bestPat;
                tactics.patternChangeTick = tick;
                tactics.patternBaseLosses = tactics.totalArmyLosses;
                changed = true;
                if (patch::smart_ai::aiTelemetrySnapshots()) {
                    int alt2Idx = secondIdx;
                    if (alt2Idx == curIdx || alt2Idx == bestIdx) {
                        int bestRem = INT32_MIN;
                        for (int i = 0; i < 5; ++i) {
                            if (i == bestIdx || i == curIdx) continue;
                            if (scores[i] > bestRem) {
                                bestRem = scores[i];
                                alt2Idx = i;
                            }
                        }
                    }
                    char altsBuf[96];
                    snprintf(altsBuf, sizeof(altsBuf), "%s:%d|%s:%d",
                             tacticalPatternName(prevPat), scores[curIdx],
                             tacticalPatternName((PlayerTactics::TacticalPattern) alt2Idx), scores[alt2Idx]);
                    char reasonBuf[128];
                    snprintf(reasonBuf, sizeof(reasonBuf), "style=%s sc=%d%s gold=%d avgHp=%d%% payRisk=%d",
                             styleBiasName(tactics.styleBias), scores[bestIdx],
                             outcomeForced ? "(reflect)" : "", gold, stats.avgHpPercent, payRisk);
                    logAiDecision(cp, &tactics, tick, "pattern", tacticalPatternName(bestPat), altsBuf, reasonBuf);
                }
            }
        }
        tactics.outcome.forcePatternReeval = false;

        // v29.0 A16-117: Change-only pattern logging (periodic state already in AI_SNAPSHOT!)
        if (changed) {
            aiLog("[smart_ai] smart-pattern: player=%d tick=%u pattern=%s style=%s sc=%d "
                  "(Chk=%d Prs=%d Flk=%d Rec=%d Res=%d)",
                  (int) cp->cplayer->f0_tagId, tick, tacticalPatternName(tactics.activePattern),
                  styleBiasName(tactics.styleBias), scores[(int) tactics.activePattern],
                  scores[0], scores[1], scores[2], scores[3], scores[4]);
        }
    }

    const char *opponentProfileName(PlayerTactics::OpponentProfile p) {
        switch (p) {
        case PlayerTactics::OpponentProfile::Balanced: return "Balanced";
        case PlayerTactics::OpponentProfile::EarlyRaider: return "EarlyRaider";
        case PlayerTactics::OpponentProfile::FlankTunneler: return "FlankTunneler";
        case PlayerTactics::OpponentProfile::TurtleFortifier: return "TurtleFortifier";
        case PlayerTactics::OpponentProfile::ArcaneController: return "ArcaneController";
        case PlayerTactics::OpponentProfile::HeavySiege: return "HeavySiege";
        case PlayerTactics::OpponentProfile::EcoBoomer: return "EcoBoomer";
        case PlayerTactics::OpponentProfile::Unknown:
        default: return "Unknown";
        }
    }

    const char *countermeasureName(PlayerTactics::OpponentProfile p) {
        switch (p) {
        case PlayerTactics::OpponentProfile::EarlyRaider: return "EarlyGarrison+TrapChoke";
        case PlayerTactics::OpponentProfile::FlankTunneler: return "FlankFortify+Patrol";
        case PlayerTactics::OpponentProfile::TurtleFortifier: return "ProbeFlank+OutEco";
        case PlayerTactics::OpponentProfile::ArcaneController: return "ManaCounter+FocusCasters";
        case PlayerTactics::OpponentProfile::HeavySiege: return "LayeredChoke+DebuffElites";
        case PlayerTactics::OpponentProfile::EcoBoomer: return "TempoStrike+Disrupt";
        case PlayerTactics::OpponentProfile::Balanced: return "AdaptiveTempo";
        case PlayerTactics::OpponentProfile::Unknown:
        default: return "Scout";
        }
    }

    void updateOutcomeReflection(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv,
                                 uint32_t tick) {
        if (!patch::smart_ai::smartOutcomeReflection() || !cp || !cp->cplayer || !cp->world) return;
        if (!g_aiState.outcomeReflectionInitLogged) {
            g_aiState.outcomeReflectionInitLogged = true;
            aiLog("[smart_ai] smart-outcome-reflection enabled: 8-contour self-audit & live course correction active");
        }

        PlayerTactics::OutcomeTracker &oc = tactics.outcome;
        int curGoldMined = std::max(0, cp->cplayer->statictics.goldMined);
        int curArea = std::max(0, cp->cplayer->dungeonArea);
        int curRes = std::max(0, cp->cplayer->statictics.numberOfThingsResearched);
        int curMfg = std::max(0, cp->cplayer->statictics.itemsManufactured);
        int curKills = std::max(0, cp->cplayer->statictics.enemyCreaturesKilled);
        int curLosses = tactics.totalArmyLosses;
        int curRooms = cachedInv ? cachedInv->totalRooms
                                 : (tactics.situation.valid ? tactics.situation.totalRooms : 0);
        if (!cachedInv && !tactics.situation.valid) {
            RoomInventory localInv;
            collectRoomInventory(cp, localInv);
            curRooms = localInv.totalRooms;
        }
        (void) cachedStats;

        if (!oc.init || tick < oc.windowStartTick) {
            oc.init = true;
            oc.windowStartTick = tick;
            oc.baseGoldMined = curGoldMined;
            oc.baseArea = curArea;
            oc.baseResearched = curRes;
            oc.baseManufactured = curMfg;
            oc.baseKills = curKills;
            oc.baseLosses = curLosses;
            oc.baseRooms = curRooms;
            oc.spellsCastWindow = 0;
            oc.digDispatchesWindow = 0;
            oc.buildTimeoutsWindow = 0;
            oc.fortifyPlacedWindow = 0;
            return;
        }

        if (tick < oc.windowStartTick) {
            oc.windowStartTick = tick;
            return;
        }
        if ((tick - oc.windowStartTick) < 300u) return;

        int dGoldMined = std::max(0, curGoldMined - oc.baseGoldMined);
        int dArea = curArea - oc.baseArea;
        int dRes = std::max(0, curRes - oc.baseResearched);
        int dMfg = std::max(0, curMfg - oc.baseManufactured);
        int dKills = std::max(0, curKills - oc.baseKills);
        int dLosses = std::max(0, curLosses - oc.baseLosses);
        int dRooms = curRooms - oc.baseRooms;

        const char *errTag = "none";
        const char *corrAction = nullptr;

        if (oc.digDispatchesWindow >= 2 && dArea <= 1) {
            if (oc.consecutiveDigStalls < 250u) ++oc.consecutiveDigStalls;
            oc.confDig -= 8;
            if (tactics.digTargetStallCount < 250) ++tactics.digTargetStallCount;
            errTag = "dig-zero-progress";
            corrAction = "RotateDigTrajectory";
        } else if (dArea >= 6) {
            oc.consecutiveDigStalls = 0;
            tactics.digTargetStallCount = 0;
            oc.confDig += 5;
        }

        if (dLosses >= 2 && dKills < dLosses) {
            if (oc.consecutiveBadTrades < 250u) ++oc.consecutiveBadTrades;
            oc.confCombat -= 10;
            oc.forcePatternReeval = true;
            errTag = "bad-combat-trade";
            corrAction = "ShiftRecoverOrChoke";
        } else if (dKills > dLosses && dKills >= 2) {
            oc.consecutiveBadTrades = 0;
            oc.confCombat += 6;
        } else if (dLosses == 0) {
            if (oc.consecutiveBadTrades > 0u) --oc.consecutiveBadTrades;
            if (oc.confCombat < 0) oc.confCombat = std::min(0, oc.confCombat + 2);
        }

        if (oc.spellsCastWindow >= 2 && dKills == 0 && dLosses >= 1) {
            oc.confSpell -= 8;
            if (strcmp(errTag, "none") == 0) {
                errTag = "spell-low-impact";
                corrAction = "RaiseSpellValueFloor";
            }
        } else if (oc.spellsCastWindow >= 1 && dKills >= 1 && dLosses == 0) {
            oc.confSpell += 5;
        } else if (dLosses == 0 && oc.confSpell < 0) {
            oc.confSpell = std::min(0, oc.confSpell + 2);
        }

        if (oc.buildTimeoutsWindow >= 1) {
            if (oc.consecutiveBuildFails < 250u) ++oc.consecutiveBuildFails;
            oc.confBuild -= 8;
            if (strcmp(errTag, "none") == 0) {
                errTag = "room-build-timeout";
                corrAction = "CooldownAndProspect";
            }
        } else if (dRooms > 0) {
            oc.consecutiveBuildFails = 0;
            oc.confBuild += 6;
        }

        // v26.0 Wave 4G (#54) + Wave 4H-A (#70): Never fire false eco-zero-mining on opening (t < 900 && dArea >= 20,
        // while carving starter rooms!) OR on genuinely gold-exhausted maps!
        if (dGoldMined == 0 && cp->cplayer->money < 3000
            && !(tick < 900u && dArea >= 20)
            && !isMapGoldExhausted(cp, tactics, tick)) {
            oc.confEconomy -= 8;
            oc.forcePatternReeval = true;
            if (strcmp(errTag, "none") == 0) {
                errTag = "eco-zero-mining";
                corrAction = "ForceResourcePush";
            }
        } else if (dGoldMined >= 2000) {
            oc.confEconomy += 5;
        }

        if (dRes > 0) oc.confSpell += 2;
        if (dMfg > 0 || oc.fortifyPlacedWindow > 0) oc.confFortify += 3;

        // v13.6 self-calibration diagnostics aligned with MATCH_ANALYTICS:
        // detect mana-cap lag, novice training lag, Create Gold burn, and zero fortifications.
        int maxManaCap = (int) cp->cplayer->maxManaGainPerSecond;
        int curNetMana = cp->cplayer->fun_4C1770();
        int manaCapGap = (maxManaCap > 0) ? std::max(0, maxManaCap - curNetMana) : 0;
        if (tick >= 4200u && manaCapGap >= 120 && dArea <= 2) {
            oc.confDig -= 4;
            if (strcmp(errTag, "none") == 0) {
                errTag = "mana-cap-lag";
                corrAction = "ExpandManaArea";
            }
        }
        if (cachedStats && tick >= 4500u && cachedStats->combatCount >= 10
            && cachedStats->avgLevelTenths < 25) {
            if (strcmp(errTag, "none") == 0) {
                errTag = "novice-training-lag";
                corrAction = "RotateCombatPit";
            }
        }
        if (cachedInv && cachedStats && tick >= 5400u && cachedInv->workshop.rooms > 0
            && (cachedStats->doorCount + cachedStats->trapCount) == 0) {
            oc.confFortify -= 4;
            if (strcmp(errTag, "none") == 0) {
                errTag = "zero-fortifications";
                corrAction = "BuildTrapChains";
            }
        }
        if (tactics.createGoldManaSpent >= 90000 && tactics.situation.valid && tactics.situation.manaPct < 35) {
            oc.confEconomy -= 4;
            if (strcmp(errTag, "none") == 0) {
                errTag = "create-gold-burn";
                corrAction = "HoldManaFloor";
            }
        }

        oc.confEconomy = std::clamp(oc.confEconomy, -25, 25);
        oc.confDig = std::clamp(oc.confDig, -25, 25);
        oc.confBuild = std::clamp(oc.confBuild, -25, 25);
        oc.confCombat = std::clamp(oc.confCombat, -25, 25);
        oc.confSpell = std::clamp(oc.confSpell, -25, 25);
        oc.confFortify = std::clamp(oc.confFortify, -25, 25);
        oc.lastErrorTag = errTag;

        // v29.0 A16-117: Log OUTCOME_REFLECT strictly on actual errors (normal conf already in AI_SNAPSHOT!)
        if (strcmp(errTag, "none") != 0) {
            aiLog("[smart_ai] OUTCOME_REFLECT tick=%u player=%u err=%s d=(gold=%d area=%d res=%d mfg=%d k=%d l=%d rm=%d) "
                  "conf=(eco=%d dig=%d bld=%d cbt=%d spl=%d fort=%d)",
                  tick, (unsigned) cp->cplayer->f0_tagId, errTag,
                  dGoldMined, dArea, dRes, dMfg, dKills, dLosses, dRooms,
                  oc.confEconomy, oc.confDig, oc.confBuild, oc.confCombat, oc.confSpell, oc.confFortify);
            if (corrAction && patch::smart_ai::aiTelemetrySnapshots()) {
                char reasonBuf[96];
                snprintf(reasonBuf, sizeof(reasonBuf), "err=%s k=%d l=%d area=%d gold=%d",
                         errTag, dKills, dLosses, dArea, dGoldMined);
                logAiDecision(cp, &tactics, tick, "outcome", corrAction, "StayCourse", reasonBuf);
            }
        }

        oc.windowStartTick = tick;
        oc.baseGoldMined = curGoldMined;
        oc.baseArea = curArea;
        oc.baseResearched = curRes;
        oc.baseManufactured = curMfg;
        oc.baseKills = curKills;
        oc.baseLosses = curLosses;
        oc.baseRooms = curRooms;
        oc.spellsCastWindow = 0;
        oc.digDispatchesWindow = 0;
        oc.buildTimeoutsWindow = 0;
        oc.fortifyPlacedWindow = 0;
    }

    void updateFairOpponentProfile(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!patch::smart_ai::fairOpponentProfiling() || !cp || !cp->cplayer || !cp->world) return;
        if (!g_aiState.opponentProfilingInitLogged) {
            g_aiState.opponentProfilingInitLogged = true;
            aiLog("[smart_ai] fair-opponent-profiling enabled: strictly honest visGrid-only intel & countermeasures");
        }

        int maxObsPwr = 0;
        int totObsMelee = 0;
        int totObsRanged = 0;
        int totObsMagic = 0;
        int maxObsLvl = 0;
        int totObsDoors = 0;
        int totObsTraps = 0;
        int totObsRooms = 0;
        bool anySeen = false;
        bool anyWorkshop = false;

        for (int i = 0; i < 16; ++i) {
            const PlayerTactics::EnemyContactMemory &m = tactics.enemyMemory[i];
            if (!m.seen) continue;
            anySeen = true;
            maxObsPwr = std::max(maxObsPwr, m.observedPower);
            totObsMelee += m.obsMelee;
            totObsRanged += m.obsRanged;
            totObsMagic += m.obsMagic;
            maxObsLvl = std::max(maxObsLvl, m.obsMaxLevel);
            totObsDoors += m.obsDoors;
            totObsTraps += m.obsTraps;
            totObsRooms += m.obsRoomsCount;
            if (m.sawWorkshop) anyWorkshop = true;
        }

        int recentAtk = 0;
        for (uint32_t t : tactics.observedAttackTicks) {
            if (t > 0u && tick >= t && (tick - t) <= 2400u) ++recentAtk;
        }
        int sectors = 0;
        for (int b = 0; b < 8; ++b) {
            if ((tactics.attackSectorMask & (uint8_t) (1u << b)) != 0) ++sectors;
        }
        int totObsCombat = totObsMelee + totObsRanged + totObsMagic;
        tactics.observedEnemyFortCount = totObsDoors + totObsTraps;

        // v18.1/v21.2 "Twelve Keepers": Living Midgame Pivot based on real scouted opponent behavior!
        // Minimum tick 5400 so every keeper completes its own signature opening + midgame tech first!
        if (tactics.archetypeInitialized && !tactics.archetypePivoted
            && tick >= 5400u && tick <= 14000u && (anySeen || recentAtk >= 2)) {
            PlayerTactics::KeeperArchetype oldArch = tactics.archetype;
            PlayerTactics::KeeperArchetype newArch = oldArch;
            const char *pivotReason = nullptr;
            int ownArmy = countLivingCombatCreatures(cp);
            if ((totObsDoors + totObsTraps >= 6 && maxObsPwr >= 1200)
                && (oldArch == PlayerTactics::KeeperArchetype::TempoAggressor
                    || oldArch == PlayerTactics::KeeperArchetype::DarkInquisitor
                    || oldArch == PlayerTactics::KeeperArchetype::BloodWarlord
                    || oldArch == PlayerTactics::KeeperArchetype::CrimsonAssassin)) {
                newArch = (oldArch == PlayerTactics::KeeperArchetype::TempoAggressor
                           || oldArch == PlayerTactics::KeeperArchetype::BloodWarlord)
                          ? PlayerTactics::KeeperArchetype::SiegeBreaker
                          : PlayerTactics::KeeperArchetype::PyroDespot;
                pivotReason = "enemy-bunker";
            } else if (tactics.firstObservedAttackTick > 0 && tactics.firstObservedAttackTick < 5400u
                       && recentAtk >= 3 && maxObsPwr >= 1100
                       && (tactics.situation.heartInDanger || (tactics.totalArmyLosses >= 8 && ownArmy <= 7))
                       && (oldArch == PlayerTactics::KeeperArchetype::ArcaneOverlord
                           || oldArch == PlayerTactics::KeeperArchetype::ShadowRaider
                           || oldArch == PlayerTactics::KeeperArchetype::GoldenTycoon)) {
                newArch = (oldArch == PlayerTactics::KeeperArchetype::GoldenTycoon)
                          ? PlayerTactics::KeeperArchetype::IronBastion
                          : PlayerTactics::KeeperArchetype::Trapmaster;
                pivotReason = "counter-rush";
            } else if (totObsMagic >= 7 && totObsMagic * 2 >= std::max(1, totObsCombat) && maxObsPwr >= 1500
                       && (oldArch == PlayerTactics::KeeperArchetype::BloodWarlord
                           || oldArch == PlayerTactics::KeeperArchetype::PyroDespot)) {
                newArch = (oldArch == PlayerTactics::KeeperArchetype::BloodWarlord)
                          ? PlayerTactics::KeeperArchetype::CrimsonAssassin
                          : PlayerTactics::KeeperArchetype::ShadowRaider;
                pivotReason = "counter-arcane";
            } else if (ownArmy >= 12 && recentAtk == 0 && (totObsCombat == 0 || ownArmy >= totObsCombat + 5)
                       && (oldArch == PlayerTactics::KeeperArchetype::Trapmaster
                           || oldArch == PlayerTactics::KeeperArchetype::DarkInquisitor
                           || oldArch == PlayerTactics::KeeperArchetype::IronBastion
                           || oldArch == PlayerTactics::KeeperArchetype::GoldenTycoon)) {
                newArch = (oldArch == PlayerTactics::KeeperArchetype::Trapmaster
                           || oldArch == PlayerTactics::KeeperArchetype::IronBastion)
                          ? PlayerTactics::KeeperArchetype::BloodWarlord
                          : PlayerTactics::KeeperArchetype::TempoAggressor;
                pivotReason = "punish-greed";
            }
            if (newArch != oldArch && pivotReason) {
                tactics.archetype = newArch;
                tactics.styleBias = styleBiasForArchetype(cp, newArch);
                tactics.styleBiasInit = true;
                tactics.archetypePivoted = true;
                aiLog("[smart_ai] midgame-pivot: player=%d tick=%u %s -> %s (reason=%s style=%s fort=%d obsPwr=%d ownArmy=%d)",
                      (int) cp->cplayer->f0_tagId, tick, keeperArchetypeName(oldArch), keeperArchetypeName(newArch),
                      pivotReason, styleBiasName(tactics.styleBias), totObsDoors + totObsTraps, maxObsPwr, ownArmy);
            }
        }

        PlayerTactics::OpponentProfile cand = PlayerTactics::OpponentProfile::Unknown;
        int conf = 0;
        if (anySeen || recentAtk > 0) {
            // v26.0 Wave 4H-A (#61): Competitive scoring across ALL 6 opponent profiles instead of
            // FlankTunneler short-circuiting first forever (fixes 99.1% FlankTunneler(95) -> FortifiedEngineer collapse!).
            cand = PlayerTactics::OpponentProfile::Balanced;
            conf = 45;
            auto considerProf = [&](PlayerTactics::OpponentProfile p, int sc) {
                sc = std::clamp(sc, 0, 95);
                if (sc > conf) {
                    cand = p;
                    conf = sc;
                }
            };
            if (tactics.firstObservedAttackTick > 0 && tactics.firstObservedAttackTick < 4800u
                && recentAtk >= 2 && tick < 12000u) {
                considerProf(PlayerTactics::OpponentProfile::EarlyRaider, 60 + recentAtk * 10);
            }
            // v31.0 Wave E11-1: Require genuine fortification (>=6 total OR >=2 doors with >=4 total) so normal
            // Workshop + 4-5 Heart Killbox turrets never misclassify 64% of opponents as TurtleFortifier!
            bool realEnemyFort = ((totObsDoors + totObsTraps) >= 6)
                                 || (totObsDoors >= 2 && (totObsDoors + totObsTraps) >= 4);
            if (realEnemyFort) {
                considerProf(PlayerTactics::OpponentProfile::TurtleFortifier, 52 + (totObsDoors + totObsTraps) * 6);
            }
            if (totObsCombat >= 3 && (totObsMagic * 100) / totObsCombat >= 40) {
                considerProf(PlayerTactics::OpponentProfile::ArcaneController,
                             50 + (totObsMagic * 42) / std::max(1, totObsCombat));
            }
            if (maxObsLvl >= 5 || maxObsPwr >= 550) {
                considerProf(PlayerTactics::OpponentProfile::HeavySiege, 54 + maxObsLvl * 5);
            }
            if (totObsRooms >= 4 && recentAtk == 0 && tick > 3600u) {
                considerProf(PlayerTactics::OpponentProfile::EcoBoomer, 50 + totObsRooms * 6);
            }
            // FlankTunneler requires genuine multi-angle pressure (>=4 attack octants + >=3 recent attacks,
            // NOT just normal AI-vs-AI scouting!) so doctrines stay diverse!
            if (sectors >= 4 && recentAtk >= 3 && (totObsDoors + totObsTraps) < 6) {
                considerProf(PlayerTactics::OpponentProfile::FlankTunneler, 54 + sectors * 7 + recentAtk * 3);
            }
        }

        bool changed = false;
        if (!tactics.opponentLogged) {
            tactics.opponentProfile = cand;
            tactics.opponentConfidence = conf;
            tactics.opponentChangeTick = tick;
            tactics.opponentLogged = true;
            changed = true;
        } else if (cand != tactics.opponentProfile) {
            bool cooldownOk = (tick < tactics.opponentChangeTick) || ((tick - tactics.opponentChangeTick) >= 450u);
            if (tactics.opponentProfile == PlayerTactics::OpponentProfile::Unknown || cooldownOk) {
                PlayerTactics::OpponentProfile prev = tactics.opponentProfile;
                tactics.opponentProfile = cand;
                tactics.opponentConfidence = conf;
                tactics.opponentChangeTick = tick;
                changed = true;
                if (patch::smart_ai::aiTelemetrySnapshots()) {
                    char rBuf[96];
                    snprintf(rBuf, sizeof(rBuf), "counter=%s conf=%d sec=%d dt=%d+%d",
                             countermeasureName(cand), conf, sectors, totObsDoors, totObsTraps);
                    logAiDecision(cp, &tactics, tick, "opponent", opponentProfileName(cand),
                                  opponentProfileName(prev), rBuf);
                }
            }
        } else {
            tactics.opponentConfidence = conf;
        }

        // v29.0 A16-117: Change-only opponent profile logging (periodic state already in AI_SNAPSHOT!)
        if (changed) {
            aiLog("[smart_ai] OPPONENT_PROFILE tick=%u player=%u profile=%s conf=%d counter=%s "
                  "obs=(pwr=%d M=%d R=%d Mag=%d maxLv=%d d=%d t=%d rm=%d sec=%d)",
                  tick, (unsigned) cp->cplayer->f0_tagId,
                  opponentProfileName(tactics.opponentProfile), tactics.opponentConfidence,
                  countermeasureName(tactics.opponentProfile),
                  maxObsPwr, totObsMelee, totObsRanged, totObsMagic, maxObsLvl,
                  totObsDoors, totObsTraps, totObsRooms, sectors);
        }
    }

    // v29.0 A5-3 (#1): Single unified predicate for 2nd CombatPit across runFairRoomPlanningCall,
    // sanitizeNextRoomToBuild, and selectSmartNextRoom (fixes 11/12 archetypes + BloodWarlord early 2nd Pit!).
    bool isSecondCombatPitAllowed(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                                  const RoomInventory &inv, const PlayerEconomyStats *stats,
                                  int money, bool inSiege) {
        if (!cp || !cp->cplayer || !cp->world || inSiege) return false;
        if (inv.combatPit.rooms != 1) return false;
        if (inv.combatPit.functionalRooms == 0 && tactics && tactics->pitExpandBlocked) {
            return true;  // allowDupPit replacement for blocked non-functional 1st Pit
        }
        // v30.0 Wave E16c-1: If our sole 4x4 CombatPit (<25 slabs) is physically boxed in (pitExpandBlocked),
        // allow a 2nd 5x5 CombatPit on open ground once army >= 10, !paydayTight & money >= 15000!
        if (inv.combatPit.slabs < 25 && tactics && tactics->pitExpandBlocked
            && !tactics->paydayTight && countLivingCombatCreatures(cp) >= 10 && money >= 15000) {
            return true;
        }
        // v31.0 Wave E11-3: Strictly forbid 2nd CombatPit until 1st Pit is full 5x5 (>=25 slabs), army >= 14,
        // and gold >= 28000 (kills JuggernautTide/BloodWarlord two-half-empty-Pit self-sabotage & Temple delay!).
        PlayerEconomyStats localStats;
        const PlayerEconomyStats &st = stats ? *stats : (localStats = computePlayerEconomyStats(cp->world, cp->cplayer));
        if (inv.combatPit.slabs < 25 || st.combatCount < 14 || money < 28000) {
            if (tactics && inv.combatPit.slabs >= 20 && inv.workshop.rooms > 0 && money >= 16000
                && (tactics->archetype == PlayerTactics::KeeperArchetype::BloodWarlord
                    || tactics->archetype == PlayerTactics::KeeperArchetype::JuggernautTide)) {
                PlayerTactics *mutTac = findTactics(cp);
                uint32_t gTick = cp->world->getGameTick();
                if (mutTac && (mutTac->lastE11ArchTuneLogTick == 0u || gTick < mutTac->lastE11ArchTuneLogTick
                               || (gTick - mutTac->lastE11ArchTuneLogTick) >= 360u)) {
                    mutTac->lastE11ArchTuneLogTick = gTick;
                    aiLog("[smart_ai] [e11-arch-tune] player=%d tick=%u tag=2nd-pit-gate arch=%s slabs=%d army=%d gold=%d",
                          (int) cp->cplayer->f0_tagId, gTick, keeperArchetypeName(tactics->archetype),
                          inv.combatPit.slabs, st.combatCount, money);
                }
            }
            return false;
        }
        bool bwSecondPitEligible = (tactics
                                    && (tactics->archetype == PlayerTactics::KeeperArchetype::BloodWarlord
                                        || tactics->archetype == PlayerTactics::KeeperArchetype::JuggernautTide)
                                    && inv.workshop.rooms > 0
                                    && money >= 28000
                                    && st.avgLevelTenths < 50);
        bool surplus2ndPitEligible = (inv.workshop.functionalRooms > 0 && money >= 38000
                                      && st.combatCount >= 14 && st.avgLevelTenths < 55
                                      && st.meleeCount >= 4 && st.rangedCount >= 3
                                      && (!tactics || (!tactics->passport.isCrampedMap
                                                       && tactics->roomBuildFailCount[CRoom_typeId_CombatPit] < 2u)));
        return bwSecondPitEligible || surplus2ndPitEligible;
    }

}  // namespace patch::smart_ai::detail

bool patch::smart_ai::smartRoomPlanning() {
    return o_smart_room_planning.get();
}

int patch::smart_ai::roomSizeSmall() {
    return std::clamp(o_room_size_small.get(), 9, 36);
}

int patch::smart_ai::roomSizeMedium() {
    return std::clamp(o_room_size_medium.get(), 9, 49);
}

int patch::smart_ai::roomSizeLarge() {
    return std::clamp(o_room_size_large.get(), 9, 64);
}

int patch::smart_ai::roomRichGold() {
    return std::clamp(o_room_rich_gold.get(), 1000, 500000);
}

int patch::smart_ai::roomTightGold() {
    return std::clamp(o_room_tight_gold.get(), 0, 500000);
}

void patch::smart_ai::sanitizeNextRoomToBuild(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !cp || !cp->cplayer) return;
    if ((cp->flags & MCPF_NextRoomToBuildSet) == 0) return;
    if (cp->nextRoomToBuild == 229u) return;

    int baseType = (int) (cp->nextRoomToBuild & 0x7F);
    if (baseType == 0 || baseType == CRoom_typeId_Entrance) return;
    if (isRoomBuildDisabled(cp, baseType)) {
        logRoomBuildBlocked(cp, (int) cp->nextRoomToBuild, "message");
        cp->flags &= ~MCPF_NextRoomToBuildSet;
        cp->nextRoomToBuild = CRoom_typeId_Entrance;
        return;
    }

    uint32_t tick = cp->world ? cp->world->getGameTick() : 0;
    int money = cp->cplayer->money;
    int slabCost = roomSlabCost(cp->world, baseType);

    // Prevent message-driven 1-tile/2-tile crooked starts of 3x3-core rooms when
    // fair-room-payment is active without full 9-slab startup gold.
    if (fairRoomPayment() && smartRoomGeometryFix() && isRoomRequiring3x3Core(baseType)
        && slabCost > 0 && money < slabCost * 9) {
        cp->flags &= ~MCPF_NextRoomToBuildSet;
        cp->nextRoomToBuild = CRoom_typeId_Entrance;
        return;
    }

    // v26.0 Wave 4E (#38) + v30.0 Wave E4b-2 (S7-02): 600t cooldown against rebuilding a just-sold stalled 2x2 room
    // while cash-poor (<4500g) AND block vanilla Task 3 from duplicating an active parallelRoomType!
    if (PlayerTactics *sellTac = findTactics(cp)) {
        if (sellTac->parallelRoomType != 0u && baseType == (int) sellTac->parallelRoomType) {
            cp->flags &= ~MCPF_NextRoomToBuildSet;
            cp->nextRoomToBuild = CRoom_typeId_Entrance;
            return;
        }
        if (sellTac->lastBrokenRoomSellType != 0u && baseType == (int) sellTac->lastBrokenRoomSellType
            && sellTac->lastBrokenRoomSellTick > 0u && tick >= sellTac->lastBrokenRoomSellTick
            && (tick - sellTac->lastBrokenRoomSellTick) < 600u && money < 4500) {
            cp->flags &= ~MCPF_NextRoomToBuildSet;
            cp->nextRoomToBuild = CRoom_typeId_Entrance;
            return;
        }
    }

    // v26.0 Wave 4G (#51) + v29.0 A5-3 (#3): Protect 1st Library from being overwritten, EXCEPT
    // when OpeningBranch::PitToLib explicitly wants the 1st CombatPit before Library!
    if (baseType == CRoom_typeId_Workshop || baseType == CRoom_typeId_CombatPit
        || baseType == CRoom_typeId_unk_7 || baseType == CRoom_typeId_Prison) {
        PlayerTactics *libGateTac = findTactics(cp);
        if (money < 11000 && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3
            && !isRoomBuildDisabled(cp, CRoom_typeId_Library)) {
            RoomInventory libChkInv;
            collectRoomInventory(cp, libChkInv);
            bool allowPitToLibOpening = (baseType == CRoom_typeId_CombatPit
                                         && libGateTac
                                         && libGateTac->openingBranch == PlayerTactics::OpeningBranch::PitToLib
                                         && !libGateTac->phase2Specialized
                                         && libChkInv.combatPit.functionalRooms == 0
                                         && money >= 12000);
            if (!allowPitToLibOpening && libChkInv.library.rooms == 0
                && libChkInv.lair.rooms > 0 && libChkInv.hatchery.rooms > 0) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                return;
            }
        }
    }

    // v25.0b (#8) + v26.0 Wave 4A (#16): Block vanilla fallback from:
    //  1) building redundant 3rd/4th Lair or Hatchery,
    //  2) bloating Treasury to 46 slabs on Gem maps (cap at 16 / 20 GoldenTycoon, or while core tech is missing!),
    //  3) ordering redundant Training Room before CombatPit + Workshop (when no Undead & gold < 25k).
    if (baseType == CRoom_typeId_unk_2 || baseType == CRoom_typeId_Hatchery
        || baseType == CRoom_typeId_Treasury || baseType == CRoom_typeId_unk_7
        || baseType == CRoom_typeId_GuardPost || baseType == CRoom_typeId_CombatPit
        || baseType == CRoom_typeId_Temple || baseType == CRoom_typeId_Casino) {
        RoomInventory capInv;
        collectRoomInventory(cp, capInv);
        PlayerTactics *sanTactics = findTactics(cp);
        bool inSiege = (sanTactics && (sanTactics->macroPhase == PlayerTactics::MacroPhase::UnderSiege
                                       || sanTactics->situation.heartInDanger));
        if (sanTactics && baseType > 0 && baseType < 32
            && (baseType == CRoom_typeId_Casino || baseType == CRoom_typeId_unk_7 || baseType == CRoom_typeId_GuardPost)
            && (sanTactics->starterSoldMask & (1u << (uint32_t) baseType)) != 0u) {
            cp->flags &= ~MCPF_NextRoomToBuildSet;
            cp->nextRoomToBuild = CRoom_typeId_Entrance;
            return;
        }
        if (baseType == CRoom_typeId_GuardPost) {
            dk2::CRoom *gpChk = nullptr;
            bool hasGp = (cp->cplayer->findRoomOfType(CRoom_typeId_GuardPost, &gpChk) != 0 && gpChk && !gpChk->destroyed);
            int curArmyGp = countLivingCombatCreatures(cp);
            if (hasGp || inSiege || curArmyGp < 10) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                return;
            }
        } else if (baseType == CRoom_typeId_CombatPit) {
            bool allow2ndPit = isSecondCombatPitAllowed(cp, sanTactics, capInv, nullptr, money, inSiege);
            if (inSiege || (capInv.combatPit.rooms >= 1 && !allow2ndPit)) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                return;
            }
        } else if (baseType == CRoom_typeId_unk_2 && capInv.lair.rooms >= 2) {
            PlayerEconomyStats capStats = computePlayerEconomyStats(cp->world, cp->cplayer);
            int lairDemand = std::max(capInv.lair.used, capStats.combatCount);
            if (capInv.lair.capacity >= lairDemand + 8) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                return;
            }
        } else if (baseType == CRoom_typeId_Hatchery) {
            // v29.0 Stage 1 (#38) + A5-3 (#14): Count home Hatcheries with dynamic cap, allow 25-slab 2nd Hatchery
            // for Bile Demon attraction when blocked, and enforce upper cap (<=3 rooms / <=42 total slabs) on distant Hatcheries!
            int livingCombatH = countLivingCombatCreatures(cp);
            int dynHomeHatchCap = desiredHomeHatcherySlabs(livingCombatH);
            int homeHatchSlabs = countHomeHatcherySlabs(cp, 18);
            bool needBile25Hatch = (capInv.hatchery.rooms < 2 && capInv.hatchery.slabs < 25
                                    && capInv.workshop.functionalRooms > 0
                                    && sanTactics && sanTactics->hatchExpandBlocked);
            bool tooManyTotalHatch = (capInv.hatchery.rooms >= 3 || capInv.hatchery.slabs >= 42);
            if (tooManyTotalHatch || (homeHatchSlabs >= dynHomeHatchCap && !needBile25Hatch)) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                return;
            }
        } else if (baseType == CRoom_typeId_Treasury) {
            int maxTrsSlabs = (sanTactics && sanTactics->synergy.tycoonWeight >= 55) ? 20 : 16;
            bool missingCoreTech =
                (capInv.library.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_Library))
                || (capInv.combatPit.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit))
                || (capInv.workshop.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_Workshop) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_Workshop))
                || (capInv.prison.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_Prison) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_Prison))
                || (capInv.torture.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom))
                || (capInv.temple.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_Temple) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_Temple));
            // v28.0 Phase F11 (#65): Never let a vanilla "Treasury full!" message override starter Lair/Hatchery
            // when a starter Treasury already exists (room-geometry-fix expands the 4-slab Treasury cleanly!).
            if (capInv.treasury.slabs >= maxTrsSlabs
                || (capInv.treasury.rooms >= 1 && (capInv.lair.rooms == 0 || capInv.hatchery.rooms == 0))
                || (capInv.treasury.slabs >= 9 && money >= 32000 && missingCoreTech)) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                return;
            }
        } else if (baseType == CRoom_typeId_unk_7
                   && (isCombatPitAvailableOnMap(cp)
                       || (smartArenaFirstEconomy() && sanTactics && !isTrainingRoomWantedNow(cp, *sanTactics, capInv, money)))) {
            cp->flags &= ~MCPF_NextRoomToBuildSet;
            cp->nextRoomToBuild = CRoom_typeId_Entrance;
            return;
        } else if (baseType == CRoom_typeId_Temple) {
            // v29.0 A14-10 + v30.0 Wave E17-2: Never stamp 1x1/3x1 Temple stubs when gold < 27k+min(wage,5k)
            // OR when a repairable Temple (>=4 slabs) already exists — EXCEPT strictly capped 2nd 5x5 Temple
            // fallback when templeExpandBlocked && maxTempleSlabs < 25 && gold >= 45k && core rooms ready!
            bool hasRepairableTemple = false;
            int templeCntSan = 0;
            int maxTempleSlabsSan = 0;
            forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *tr) {
                if (tr && !tr->destroyed && !tr->beingDeleted && tr->typeId == CRoom_typeId_Temple) {
                    ++templeCntSan;
                    if ((int) tr->size > maxTempleSlabsSan) maxTempleSlabsSan = (int) tr->size;
                    if (tr->size >= 4u) hasRepairableTemple = true;
                }
            });
            int tWage = sanTactics ? std::min(sanTactics->totalArmyWage, 5000) : 0;
            bool tPayTight = sanTactics && sanTactics->paydayTight;
            bool allow2ndTempleSan = (templeCntSan == 1 && maxTempleSlabsSan < 25
                                      && sanTactics && sanTactics->templeExpandBlocked
                                      && !tPayTight && money >= 45000
                                      && capInv.lair.rooms > 0 && capInv.hatchery.rooms > 0
                                      && hasLibraryOrUnavailable(cp, capInv)
                                      && (capInv.combatPit.rooms > 0 || (!isCombatPitAvailableOnMap(cp) && capInv.training.rooms > 0)));
            if ((!allow2ndTempleSan && hasRepairableTemple) || tPayTight || money < 27000 + tWage) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                return;
            }
        }
    }

    // v13.5: Prevent vanilla msg 0x2A ("Library full") from forcing a duplicate
    // Library (Lib=2) before the AI has built its basic Workshop and Training Room.
    if ((smartRoomPlanning() || smartPaydayRoomBudget() || smartEndgameEconomy())
        && baseType == CRoom_typeId_Library) {
        RoomInventory libInv;
        collectRoomInventory(cp, libInv);
        if (libInv.library.rooms >= 1) {
            PlayerTactics *tactics = findOrCreateTactics(cp);
            // v28.0 Phase F1 (#6) + F9 (#41): NEVER block a replacement Library if existing Library has 0 physical
            // bookcases (dead crooked Library -> res=0 for 45,000t!)!
            bool deadLibrary = (tick >= 600u
                                && (libInv.library.functionalRooms == 0
                                    || countLibraryBookcaseTiles(cp->world, cp->cplayer) == 0));
            // v29.0 A16-13: Hard cap <= 2 functional Libraries (never build Lib #3!), and keep 1 Library
            // whenever any existing Library can still expand!
            if (!deadLibrary && (libInv.library.functionalRooms >= 2 || !tactics || !tactics->libExpandBlocked)) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                if (!tactics || shouldLogThrottled(tactics->dupLibBlockLogSet,
                                                   tactics->lastDupLibBlockLogTick, tick, 300u)) {
                    aiLog("[smart_ai] smart-room-planning: player=%d tick=%u blocked duplicate Library "
                          "(Lib=%d) in favor of expanding existing Library",
                          (int) cp->cplayer->f0_tagId, tick, libInv.library.rooms);
                }
                return;
            }
        }
    }

    // v29.0 A16-82 (Clean Portal Opening: Library -> [CombatPit 4x4] -> Lair + Hatchery):
    // Binary-verified DKII.EXE 0x004C6DD0 + 0x004DC810 + Creatures.kwd +0xDB0:
    // Defer starter Lair until Library is built (tick < 450) and optionally CombatPit (tick < 700 && money >= 11k),
    // so 1st Portal spawn is ALWAYS 100% Warlock (0% Goblin/Firefly waste!) and Black Knight enters pool immediately!
    if (baseType == CRoom_typeId_unk_2 && cp->world && cp->cplayer) {
        RoomInventory clInv;
        collectRoomInventory(cp, clInv);
        if (clInv.lair.rooms == 0) {
            bool libUp = hasLibraryOrUnavailable(cp, clInv);
            bool pitAvailCl = (cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                               && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit));
            if ((!libUp && tick < 450u)
                || (libUp && pitAvailCl && clInv.combatPit.rooms == 0 && tick < 700u && money >= 11000)) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                return;
            }
        }
    }

    // v31.0 Wave E12-1: Hard-disable Graveyard auto-build (never let vanilla DK2 schedule Graveyard!).
    if (baseType == CRoom_typeId_Graveyard) {
        cp->flags &= ~MCPF_NextRoomToBuildSet;
        cp->nextRoomToBuild = CRoom_typeId_Entrance;
        return;
    }
    // v31.0 Wave E12-1: Defer TortureRoom on pure non-Hero maps when money < 22000 || paydayTight.
    if (baseType == CRoom_typeId_TortureRoom && cp->world && cp->cplayer) {
        RoomInventory tortInv;
        collectRoomInventory(cp, tortInv);
        PlayerTactics *tortTac = findOrCreateTactics(cp);
        if (shouldDeferNonHeroTorture(tortTac, tortInv, money)) {
            cp->flags &= ~MCPF_NextRoomToBuildSet;
            cp->nextRoomToBuild = CRoom_typeId_Entrance;
            if (tortTac && (tortTac->lastE12NonHeroTortDeferLogTick == 0u || tick < tortTac->lastE12NonHeroTortDeferLogTick
                            || (tick - tortTac->lastE12NonHeroTortDeferLogTick) >= 600u)) {
                tortTac->lastE12NonHeroTortDeferLogTick = tick;
                aiLog("[smart_ai] [e12-nonhero-tort-defer] player=%d tick=%u src=sanitize gold=%d paydayTight=%d",
                      (int) cp->cplayer->f0_tagId, tick, money, (int) tortTac->paydayTight);
            }
            return;
        }
    }

    if ((smartContextualStrategy() || smartRoomPlanning()) && !isTier1EconomyRoom(baseType)
        && baseType != CRoom_typeId_Library) {
        bool libResearchable = (cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3)
                               && !isRoomBuildDisabled(cp, CRoom_typeId_Library);
        dk2::CRoom *existingLib = nullptr;
        bool hasLibrary = (cp->cplayer->findRoomOfType(CRoom_typeId_Library, &existingLib) != 0);
        if (!hasLibrary && libResearchable) {
            PlayerTactics *tactics = findOrCreateTactics(cp);
            if (smartContextualStrategy() && tactics) {
                evaluateContextualRoomStrategy(cp, *tactics);
            }
            RoomInventory rooms;
            collectRoomInventory(cp, rooms);
            int trainCount = rooms.training.rooms;
            int minCost3x3 = slabCost * 9;
            int reserve = (smartContextualStrategy() && tactics)
                          ? tactics->effectiveLibraryReserve
                          : libraryReserveGold();

            bool duplicateTraining = (baseType == CRoom_typeId_unk_7 && trainCount >= 1);
            bool holdTechFirst = !tactics
                                 || tactics->roomStrategyMode == PlayerTactics::RoomStrategyMode::TechLibraryFirst
                                 || tactics->roomStrategyMode == PlayerTactics::RoomStrategyMode::GoldRecoveryMode;
            bool allowSingleEarlyTraining = (baseType == CRoom_typeId_unk_7 && trainCount == 0
                                             && !isCombatPitAvailableOnMap(cp)
                                             && tactics
                                             && tactics->roomStrategyMode == PlayerTactics::RoomStrategyMode::EarlyMilitaryDefense
                                             && money >= minCost3x3 + 1500);
            bool allowPitToLibGate2 = (baseType == CRoom_typeId_CombatPit
                                       && tactics
                                       && tactics->openingBranch == PlayerTactics::OpeningBranch::PitToLib
                                       && !tactics->phase2Specialized
                                       && rooms.combatPit.functionalRooms == 0
                                       && money >= 12000);

            if (duplicateTraining || (!allowSingleEarlyTraining && !allowPitToLibGate2 && (holdTechFirst || money < minCost3x3 + reserve))) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                if (!tactics || shouldLogThrottled(tactics->contextualStrategyLogSet,
                                                      tactics->lastContextualStrategyLogTick, tick, 300u)) {
                    aiLog("[smart_ai] contextual-strategy: player=%d tick=%u intercepted message room=%d(%s) "
                          "-> deferring for Library (mode=%s gold=%d reserve=%d trainRooms=%d)",
                          (int) cp->cplayer->f0_tagId, tick, baseType, friendlyRoomName(baseType),
                          tactics ? contextualStrategyModeName(tactics->roomStrategyMode) : "Default",
                          money, reserve, trainCount);
                }
            }
        }
    }
}

bool patch::smart_ai::sanitizeActiveBuildTask(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !cp) return false;
    if (cp->currentRoomToBuild == 229u) return false;

    int baseType = (int) (cp->currentRoomToBuild & 0x7F);
    if (baseType == 0 || baseType == CRoom_typeId_Entrance) return false;

    // v28.0 Phase F1 (#8) + F7 + v29.0 A15++:
    //  1) Abort vanilla Task 1/2/3 if vanilla tries to build a tiny < 4x4 CombatPit (unusable 3x3 in DK2 v1.70!);
    //  2) Abort vanilla Task 1/2/3 if vanilla picked an unsafe frontline site near active combat / enemy base
    //     for a rear room (Lair, Library, CombatPit, etc.) — kills Bottleneck frontline Lair(36,13)/Library(30,11)!
    //  3) Abort Task 1 if it overlapped an indestructible Gem seam.
    int curTaskId = getTask(cp);
    if ((curTaskId == 1 || curTaskId == 2 || curTaskId == 3)
        && (curTaskId > 1 || cp->taskTimeCounter >= 20) && cp->world && cp->cplayer
        && cp->digRoomAtX > 0 && cp->digRoomAtY > 0) {
        PlayerTactics *tactics = findOrCreateTactics(cp);
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (tactics && mapW > 4 && mapH > 4) {
            uint32_t tick = cp->world->getGameTick();
            int x0 = (int) cp->digRoomAtX;
            int y0 = (int) cp->digRoomAtY;
            int ddx = (cp->digDX < 0) ? -1 : 1;
            int ddy = (cp->digDY < 0) ? -1 : 1;
            int mx = std::clamp((int) std::abs((int) cp->maxX), 1, 6);
            int my = std::clamp((int) std::abs((int) cp->maxY), 1, 6);
            int x1 = x0 + ddx * (mx - 1);
            int y1 = y0 + ddy * (my - 1);
            int minRx = std::clamp(std::min(x0, x1), 1, mapW - 2);
            int maxRx = std::clamp(std::max(x0, x1), 1, mapW - 2);
            int minRy = std::clamp(std::min(y0, y1), 1, mapH - 2);
            int maxRy = std::clamp(std::max(y0, y1), 1, mapH - 2);
            int siteCx = (minRx + maxRx) / 2;
            int siteCy = (minRy + maxRy) / 2;

            bool tinyPitAbort = (baseType == CRoom_typeId_CombatPit && (mx < 4 || my < 4));
            // v29.0 A16-71: Also abort vanilla tiny < 3x3 rectangles for ANY isRoomRequiring3x3Core room
            // AND abort underfunded vanilla Task 3 BEFORE placing the 1st slab (kills 27x Temple / 13x Prison / 6x Pit func=0 stubs!).
            bool tinyCoreAbort = (!tinyPitAbort && isRoomRequiring3x3Core(baseType) && (mx < 3 || my < 3));
            bool underfundedStampAbort = false;
            if (!tinyPitAbort && !tinyCoreAbort && curTaskId == 3 && isRoomRequiring3x3Core(baseType)) {
                int alreadyInRect = 0;
                for (int ry = minRy; ry <= maxRy && alreadyInRect == 0; ++ry) {
                    for (int rx = minRx; rx <= maxRx && alreadyInRect == 0; ++rx) {
                        dk2::MyMapElement *meChk = cp->world->v_getMapElem(rx, ry);
                        if (!meChk) continue;
                        uint16_t rIdChk = (uint16_t) (meChk->_roomIdFFF & 0x0FFFu);
                        if (rIdChk != 0u && isValidRoomTag(rIdChk)) {
                            const dk2::CRoom *rmChk = (const dk2::CRoom *) dk2::sceneObjects[rIdChk];
                            if (rmChk && !rmChk->destroyed && rmChk->playerId == cp->cplayer->f0_tagId
                                && (int) rmChk->typeId == baseType) {
                                ++alreadyInRect;
                            }
                        }
                    }
                }
                int minFuncSlabs = (baseType == CRoom_typeId_CombatPit) ? 16 : 9;
                int minFuncCost = roomSlabCost(cp->world, baseType) * minFuncSlabs;
                if (alreadyInRect == 0 && cp->cplayer->money < minFuncCost) {
                    underfundedStampAbort = true;
                }
            }
            bool frontlineUnsafeAbort = !tinyPitAbort && !tinyCoreAbort && !underfundedStampAbort
                                        && !isTileSafeForRearRoomBuild(cp, *tactics, siteCx, siteCy, tick, baseType);
            if (tinyPitAbort || tinyCoreAbort || underfundedStampAbort || frontlineUnsafeAbort) {
                cp->flags = (cp->flags & ~MCPF_Task) | task_toFlags(0);
                cp->flags = (cp->flags & ~MCPF_NextTask) | nextTask_toFlags(0);
                cp->taskTimeCounter = 0;
                cp->digRoomAtX = 0;
                cp->digRoomAtY = 0;
                cp->currentRoomToBuild = 0xE5u;
                if (baseType > 0 && baseType < 32) {
                    if (!underfundedStampAbort && tactics->roomBuildFailCount[baseType] < 250u) {
                        ++tactics->roomBuildFailCount[baseType];
                    }
                    if (frontlineUnsafeAbort && tactics->roomBuildFailCount[baseType] < 2u) {
                        tactics->roomBuildFailCount[baseType] = 2u;  // Trigger safe rear direct-room-placer!
                    }
                    // v29.0 A16-2 + A16-71: Never punish Pit/underfunded room with long cooldown!
                    if (tinyPitAbort || underfundedStampAbort) {
                        tactics->roomBuildCooldownUntil[baseType] = 0u;
                    } else {
                        tactics->roomBuildCooldownUntil[baseType] = tick + 120u;
                    }
                }
                aiLog("[smart_ai] %s: player=%d tick=%u task=%d aborted room=%d(%s) rect=(%d,%d)-(%d,%d) %dx%d",
                      tinyPitAbort ? "task-tiny-pit-abort"
                                   : (tinyCoreAbort ? "task-tiny-core-abort"
                                                    : (underfundedStampAbort ? "task-underfunded-abort" : "task-frontline-abort")),
                      (int) cp->cplayer->f0_tagId, tick, curTaskId, baseType, friendlyRoomName(baseType),
                      minRx, minRy, maxRx, maxRy, mx, my);
                return true;
            }
            if (curTaskId == 1) {
            int visW = 0, visH = 0;
            const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 2, 3, visW, visH);

            bool blockedByGemOrRock = false;
            int gemX = -1, gemY = -1;
            auto checkTile = [&](int tx, int ty) {
                if (tx < 1 || ty < 1 || tx >= mapW - 1 || ty >= mapH - 1) return;
                if (!isTileExplored(*tactics, tx, ty) && !isGridCellVisible(visGrid, visW, visH, tx, ty)) return;
                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                if (!me) return;
                uint8_t idx = (uint8_t) me->arr6DA4A8_idx;
                if (idx == kTerrainGems) {
                    blockedByGemOrRock = true;
                    if (gemX < 0) { gemX = tx; gemY = ty; }
                }
            };
            if ((int) cp->digRoomAtCurrentX >= minRx && (int) cp->digRoomAtCurrentX <= maxRx
                && (int) cp->digRoomAtCurrentY >= minRy && (int) cp->digRoomAtCurrentY <= maxRy) {
                checkTile((int) cp->digRoomAtCurrentX, (int) cp->digRoomAtCurrentY);
            }
            for (int ry = minRy; ry <= maxRy && !blockedByGemOrRock; ++ry) {
                for (int rx = minRx; rx <= maxRx && !blockedByGemOrRock; ++rx) {
                    checkTile(rx, ry);
                }
            }
            if (blockedByGemOrRock) {
                uint32_t tick = cp->world->getGameTick();
                // Untag any gem tile inside the aborted room rect via MP-safe GameAction(41) if gold is plentiful
                if (gemX > 0 && cp->cplayer->money >= 20000 && cp->cplayer->taskStack) {
                    dk2::MyTask task{};
                    if (cp->cplayer->taskStack->getTaskByListHeadIdx(2u, (char *) &task)) {
                        int guard = 0;
                        do {
                            int gx = (int) task.positionX, gy = (int) task.positionY;
                            if (gx >= minRx && gx <= maxRx && gy >= minRy && gy <= maxRy) {
                                dk2::MyMapElement *gme = cp->world->v_getMapElem(gx, gy);
                                if (gme && gme->arr6DA4A8_idx == kTerrainGems) {
                                    dk2::GameAction act{};
                                    act.data1 = ((uint32_t) (uint16_t) gy << 16) | (uint16_t) gx;
                                    act.data2 = act.data1;
                                    act.actionKind = 41;
                                    act.playerTagId = cp->cplayer->f0_tagId;
                                    cp->world->callActionHandler(&act);
                                }
                            }
                        } while (++guard < 128 && cp->cplayer->taskStack->getTaskByIdx(task.id, &task));
                    }
                }
                cp->flags = (cp->flags & ~MCPF_Task) | task_toFlags(0);
                cp->flags = (cp->flags & ~MCPF_NextTask) | nextTask_toFlags(0);
                cp->taskTimeCounter = 0;
                cp->digRoomAtX = 0;
                cp->digRoomAtY = 0;
                cp->currentRoomToBuild = 0xE5u;
                if (baseType > 0 && baseType < 32) {
                    if (tactics->roomBuildFailCount[baseType] < 250u) ++tactics->roomBuildFailCount[baseType];
                    tactics->roomBuildCooldownUntil[baseType] = tick + 300u;
                }
                aiLog("[smart_ai] task1-gem-abort: player=%d tick=%u aborted room=%d(%s) blocked at (%d,%d) rect=(%d,%d)-(%d,%d)",
                      (int) cp->cplayer->f0_tagId, tick, baseType, friendlyRoomName(baseType),
                      gemX >= 0 ? gemX : (int) cp->digRoomAtCurrentX,
                      gemY >= 0 ? gemY : (int) cp->digRoomAtCurrentY,
                      minRx, minRy, maxRx, maxRy);
                return true;
            }
            }
        }
    }

    if (!isRoomBuildDisabled(cp, baseType)) return false;

    logRoomBuildBlocked(cp, (int) cp->currentRoomToBuild, "task-abort");
    cp->flags = (cp->flags & ~MCPF_Task) | task_toFlags(0);
    cp->flags = (cp->flags & ~MCPF_NextTask) | nextTask_toFlags(0);
    cp->taskTimeCounter = 0;
    cp->currentRoomToBuild = 0xE5u;
    if ((cp->flags & MCPF_NextRoomToBuildSet) != 0
        && (int) (cp->nextRoomToBuild & 0x7F) == baseType) {
        cp->flags &= ~MCPF_NextRoomToBuildSet;
        cp->nextRoomToBuild = CRoom_typeId_Entrance;
    }
    return true;
}

bool patch::smart_ai::selectSmartNextRoom(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !smartRoomPlanning() || !cp || !cp->cplayer || !cp->world) return false;
    if ((cp->flags & MCPF_NextRoomToBuildSet) != 0) return false;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (tactics) {
        runStaticMapBriefing(cp, *tactics);
    }
    uint32_t tick = cp->world->getGameTick();

    if (!g_aiState.roomPlanningInitLogged) {
        g_aiState.roomPlanningInitLogged = true;
        aiLog("[smart_ai] smart-room-planning enabled: small=%d medium=%d large=%d tightGold=%d richGold=%d",
              roomSizeSmall(), roomSizeMedium(), roomSizeLarge(), roomTightGold(), roomRichGold());
    }

    static const uint8_t kPriorityOpening[] = {
        CRoom_typeId_Treasury,
        CRoom_typeId_unk_2,        // Lair
        CRoom_typeId_Hatchery,
        CRoom_typeId_Library,
        CRoom_typeId_unk_7,        // Training Room
        CRoom_typeId_Workshop,
        CRoom_typeId_Prison,
        CRoom_typeId_CombatPit,
        CRoom_typeId_TortureRoom,
        CRoom_typeId_Temple,
        CRoom_typeId_Casino,
    };
    static const uint8_t kPriorityMidgame[] = {
        CRoom_typeId_Treasury,
        CRoom_typeId_unk_2,        // Lair
        CRoom_typeId_Hatchery,
        CRoom_typeId_Library,
        CRoom_typeId_unk_7,        // Training Room
        CRoom_typeId_Workshop,
        CRoom_typeId_Prison,
        CRoom_typeId_TortureRoom,
        CRoom_typeId_CombatPit,
        CRoom_typeId_Temple,
        CRoom_typeId_Casino,
    };
    static const uint8_t kPriorityLategame[] = {
        CRoom_typeId_Treasury,
        CRoom_typeId_unk_2,        // Lair
        CRoom_typeId_Hatchery,
        CRoom_typeId_CombatPit,
        CRoom_typeId_Temple,
        CRoom_typeId_TortureRoom,
        CRoom_typeId_Workshop,
        CRoom_typeId_Prison,
        CRoom_typeId_Library,
        CRoom_typeId_GuardPost,
        CRoom_typeId_unk_7,        // Training Room
        CRoom_typeId_Casino,
    };

    static const uint8_t kPriorityOpeningArena[] = {
        CRoom_typeId_Library,      // v28.0 Phase F2 (#14): Library 3x3 FIRST -> Warlocks + instant trash cull!
        CRoom_typeId_Treasury,
        CRoom_typeId_unk_2,        // Lair
        CRoom_typeId_Hatchery,
        CRoom_typeId_CombatPit,
        CRoom_typeId_Workshop,
        CRoom_typeId_TortureRoom,  // v28.0 Phase F2 (#15): Untied from Prison -> early Dark Mistresses!
        CRoom_typeId_Prison,
        CRoom_typeId_unk_7,        // Training Room (soft mid/late via isTrainingRoomWantedNow)
        CRoom_typeId_Temple,
        CRoom_typeId_Casino,
    };
    static const uint8_t kPriorityMidgameArena[] = {
        CRoom_typeId_Library,
        CRoom_typeId_Treasury,
        CRoom_typeId_unk_2,        // Lair
        CRoom_typeId_Hatchery,
        CRoom_typeId_CombatPit,
        CRoom_typeId_Workshop,
        CRoom_typeId_TortureRoom,
        CRoom_typeId_Prison,
        CRoom_typeId_unk_7,        // Training Room
        CRoom_typeId_Temple,
        CRoom_typeId_Casino,
    };

    const uint8_t *priorityTable = smartArenaFirstEconomy() ? kPriorityOpeningArena : kPriorityOpening;
    size_t priorityCount = smartArenaFirstEconomy()
                           ? sizeof(kPriorityOpeningArena) / sizeof(kPriorityOpeningArena[0])
                           : sizeof(kPriorityOpening) / sizeof(kPriorityOpening[0]);
    if (smartMacroStrategy() && tactics) {
        if (tactics->macroPhase == PlayerTactics::MacroPhase::Lategame) {
            priorityTable = kPriorityLategame;
            priorityCount = sizeof(kPriorityLategame) / sizeof(kPriorityLategame[0]);
        } else if (tactics->macroPhase == PlayerTactics::MacroPhase::Midgame) {
            priorityTable = smartArenaFirstEconomy() ? kPriorityMidgameArena : kPriorityMidgame;
            priorityCount = smartArenaFirstEconomy()
                            ? sizeof(kPriorityMidgameArena) / sizeof(kPriorityMidgameArena[0])
                            : sizeof(kPriorityMidgame) / sizeof(kPriorityMidgame[0]);
        }
    }

    uint8_t orderedCandidates[48] = {};
    int candidateCount = 0;
    auto pushUnique = [&](uint8_t roomTy) {
        if (roomTy == 0 || !isBuildableRoomType((int) roomTy)) return;
        for (int i = 0; i < candidateCount; ++i) {
            if (orderedCandidates[i] == roomTy) return;
        }
        if (candidateCount < (int) (sizeof(orderedCandidates) / sizeof(orderedCandidates[0]))) {
            orderedCandidates[candidateCount++] = roomTy;
        }
    };

    RoomInventory preChkInv;
    collectRoomInventory(cp, preChkInv);
    bool libDoneOrSkippedForOpen = (hasLibraryOrUnavailable(cp, preChkInv)
                                    || (tactics && tactics->roomBuildFailCount[CRoom_typeId_Library] >= 1));
    if (smartMacroStrategy() && tactics && tactics->needLairOrHatchery && libDoneOrSkippedForOpen) {
        pushUnique(CRoom_typeId_unk_2);
        pushUnique(CRoom_typeId_Hatchery);
    }
    for (size_t i = 0; i < priorityCount; ++i) {
        pushUnique(priorityTable[i]);
    }
    for (int i = 0; i < 15; ++i) {
        pushUnique(cp->roomList[i]);
    }
    for (uint8_t i = 16; i <= 26u; ++i) {
        pushUnique(i);
    }

    TunedPlayer *tuned = findTuned(cp);
    uint8_t baseDefaultSize = tuned ? tuned->defaultRoomSize : cp->defaultRoomSize;
    int money = cp->cplayer->money;
    int protectedReserve = (smartMacroStrategy() && tactics)
                           ? std::max(tactics->paydayProtectedBuffer, smartProactiveStrategy() ? tactics->proactiveGoldBuffer : 0)
                           : ((smartProactiveStrategy() && tactics) ? tactics->proactiveGoldBuffer : 0);
    int spendableMoney = (protectedReserve > 0) ? std::max(0, money - protectedReserve) : money;
    bool paydayTight = (smartMacroStrategy() && tactics && tactics->paydayTight)
                       || (smartProactiveStrategy() && tactics && tactics->proactiveCashTight);

    struct EligibleRoom {
        uint8_t typeId = 0;
        int candidateIdx = 0;
        int minCost = 0;
        int targetSlabs = 9;
        bool tier1 = false;
    };
    EligibleRoom eligible[48];
    int eligibleCount = 0;
    EligibleRoom cooledFallback[48];
    int cooledFallbackCount = 0;
    int firstDisabledIdx = -1;
    uint8_t firstDisabledRoom = 0;
    bool doctrineActive = smartDoctrinePlanner() && tactics != nullptr;

    RoomInventory preInv;
    collectRoomInventory(cp, preInv);
    PlayerEconomyStats preStats = computePlayerEconomyStats(cp->world, cp->cplayer);
    bool paydayBudget = smartPaydayRoomBudget();
    int paydayWin = paydayProtectWindowTicks();
    if (paydayBudget && tactics) {
        protectedReserve = computePaydayCushion(preStats.totalWage, preStats.ticksToPayday,
                                                protectedReserve, 0, false, false);
        spendableMoney = (protectedReserve > 0) ? std::max(0, money - protectedReserve) : money;
    }
    bool deferTempleNow = (smartEndgameEconomy() || smartArenaFirstEconomy())
                          && !hasCoreRoomsBeforeTemple(cp, preInv)
                          && preStats.unhappyCount < 3;
    // v21.4 + v27.0 Live-Spectator Fix: Lower Treasury deferral from 10,500g -> 5,500g so a 3x3 Treasury
    // is built well BEFORE Heart's 16,000g cap overflows onto the floor near the Portal!
    bool deferFirstTreasuryNow = smartForwardTreasury()
                                 && preInv.treasury.rooms == 0 && preInv.library.rooms == 0
                                 && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3
                                 && !isRoomBuildDisabled(cp, CRoom_typeId_Library)
                                 && money < 5500 && cp->cplayer->statictics.goldMined < 6000;
    // v21.4 + v29.0 Stage 1 (#42.2): Detect immediate room placement abort for BOTH 1st and 2nd+ rooms
    // by comparing live room count against lastSelectedRoomCount (previously findRoomOfType == 0 NEVER fired
    // when a 1st Library already existed, causing 35x Library(9) selection spam!).
    if (tactics && tactics->lastSelectedRoomType > 0u && tactics->lastSelectedRoomType < 32u
        && tactics->lastSelectedRoomTick > 0u && tick > tactics->lastSelectedRoomTick
        && (tick - tactics->lastSelectedRoomTick) <= 180u
        && (cp->currentRoomToBuild & 0x7F) != tactics->lastSelectedRoomType) {
        uint8_t rt = tactics->lastSelectedRoomType;
        if (countRoomsOfType(cp, (int) rt) <= (int) tactics->lastSelectedRoomCount) {
            if (tactics->roomBuildFailCount[rt] < 6u) {
                ++tactics->roomBuildFailCount[rt];
            }
            uint32_t cd = (tactics->roomBuildFailCount[rt] == 1u) ? 300u
                          : ((tactics->roomBuildFailCount[rt] == 2u) ? 600u
                             : ((tactics->roomBuildFailCount[rt] == 3u) ? 1200u : 2400u));
            tactics->roomBuildCooldownUntil[rt] = tick + cd;
            tactics->lastSelectedRoomType = 0u;
            tactics->lastSelectedRoomCount = 0u;
        }
    }

    // v28.0 Phase F8 (#22): Compute prisonWanted ONCE before the candidate room loop (not 12x inside!)
    bool prisonWanted = (!tactics || isPrisonWantedNow(cp, *tactics, preInv, money));
    int heldForPit5x5Count = 0;
    for (int i = 0; i < candidateCount; ++i) {
        uint8_t roomTy = orderedCandidates[i];
        // v16.0 Phase 2: Never select unbuildable special rooms (fixes HeroPortal=25 selected 61x!).
        if (roomTy == 0 || roomTy > 16u || roomTy == CRoom_typeId_Entrance
            || roomTy == CRoom_typeId_DungeonHeart || roomTy == CRoom_typeId_WoodenBridge) {
            continue;
        }
        if (cp->cplayer->fun_4BAB20(roomTy) != 3) continue;
        dk2::CRoom *existing = nullptr;
        bool hasExisting = (cp->cplayer->findRoomOfType((char) roomTy, &existing) != 0);
        bool allowSecondLair = false;
        if (hasExisting && roomTy == CRoom_typeId_unk_2) {
            int lairDemand = std::max(preInv.lair.used, preStats.combatCount);
            bool capTight = (preInv.lair.capacity > 0 && lairDemand + 1 >= preInv.lair.capacity);
            bool boxedRichLair = (preInv.lair.slabs < 20 && tactics && tactics->lairExpandBlocked && money >= 30000);
            // v28.0 Phase A (A5): Trigger 2nd Lair reliably on genuine lair-bed-cap (lairDemand >= cap && money>=3k)
            // so Pass 1 does not fall through into an 18k Graveyard pause while creatures have no beds!
            bool urgentBedCap = (preInv.lair.capacity > 0 && lairDemand >= preInv.lair.capacity && money >= 3000);
            allowSecondLair = (preInv.lair.rooms < 2 && preInv.lair.slabs < 25
                               && (urgentBedCap
                                   || (paydayBudget && (boxedRichLair
                                                        || (capTight && ((tactics && tactics->lairExpandBlocked)
                                                                         || lairDemand >= preInv.lair.capacity + 1))))));
        }
        bool deferNonHeroTortureNow = shouldDeferNonHeroTorture(tactics, preInv, money);
        bool needTortureAfterPrison = (preInv.prison.rooms > 0 && preInv.torture.rooms == 0
                                       && !deferNonHeroTortureNow
                                       && cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) == 3
                                       && !isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom));
        bool allowSecondPit = false;
        if (hasExisting && smartArenaRotation() && roomTy == CRoom_typeId_CombatPit
            && isSecondCombatPitAllowed(cp, tactics, preInv, &preStats, money, false)
            && hasLibraryOrUnavailable(cp, preInv)
            && !needTortureAfterPrison
            && !paydayTight) {
            allowSecondPit = true;
        }
        // v28.0 Phase F4 + F9 (#41): Strictly expand a working Library in-place, BUT if the sole Library is
        // dead (functionalRooms == 0 OR 0 physical bookcases at tick >= 600u!), immediately allow a clean 3x3
        // replacement Library (strictly capped at rooms == 1 && failCount < 3 to prevent 3-4x spam!).
        bool allowSecondLibrary = false;
        if (hasExisting && roomTy == CRoom_typeId_Library && preInv.library.rooms == 1) {
            bool deadLibrary = (tick >= 600u
                                && (preInv.library.functionalRooms == 0
                                    || countLibraryBookcaseTiles(cp->world, cp->cplayer) == 0)
                                && (!tactics || tactics->roomBuildFailCount[CRoom_typeId_Library] < 3u));
            if (deadLibrary && money >= 5400) {
                allowSecondLibrary = true;
            } else if (preInv.library.slabs < 16 && tick >= 3600u
                       && countPendingResearch(cp->world, cp->cplayer) > 0
                       && tactics && tactics->libExpandBlocked && money >= 6000) {
                if (!hasFreeLibraryBookcaseSlotCached(cp)) {
                    allowSecondLibrary = true;
                }
            }
        }
        // v26.0 (#7): Allow a proper home Treasury ONLY when we have <2 Treasuries AND either only a tiny
        // <=6-slab forward depot exists OR real gold vault capacity (slabs*3000 + 16000 Heart) is nearly full!
        // NOTE: DK2 CRoom::totalCapacity for Treasury is in SLABS (1 slab = 3,000g), NOT gold!
        bool allowSecondTreasury = false;
        if (hasExisting && roomTy == CRoom_typeId_Treasury && preInv.treasury.rooms < 2) {
            int vaultGoldCap = preInv.treasury.slabs * 3000 + 16000;
            int desiredVaultCap = std::max(34000, preStats.totalWage * 2);
            if (preInv.treasury.slabs <= 6
                || (vaultGoldCap < desiredVaultCap && money >= vaultGoldCap - 4000)) {
                allowSecondTreasury = true;
            }
        }
        // v29.0 A4-1 (#50) + A16-105: Unified desiredHomeHatcherySlabs SSOT & failCount < 4u so 1 frontline-abort
        // (which sets failCount=2u to trigger safe rear direct-room-placer) does NOT kill allowSecondHatchery!
        int dynHomeHatchCapSel = desiredHomeHatcherySlabs(preStats.combatCount);
        int homeHatchSlabsSel = (roomTy == CRoom_typeId_Hatchery) ? countHomeHatcherySlabs(cp, 18) : 0;
        bool allowSecondHatchery = (hasExisting && roomTy == CRoom_typeId_Hatchery
                                    && preInv.hatchery.rooms < 2
                                    && (!tactics || tactics->roomBuildFailCount[CRoom_typeId_Hatchery] < 4u)
                                    && !paydayTight && money >= 5000
                                    && ((homeHatchSlabsSel < dynHomeHatchCapSel
                                         && ((tactics && tactics->hatchExpandBlocked) || homeHatchSlabsSel < 9))
                                        || (preInv.hatchery.slabs < 25
                                            && preInv.workshop.functionalRooms > 0
                                            && tactics && tactics->hatchExpandBlocked)));
        // v29.0 A16-107: Allow strictly capped 2nd rear TortureRoom / Prison (rooms < 2) on gold surplus when
        // 1st room is boxed/frontline-unsafe (<16 slabs) and prisoners are backing up!
        bool allowSecondTorture = (hasExisting && roomTy == CRoom_typeId_TortureRoom
                                   && preInv.torture.rooms < 2
                                   && (!tactics || tactics->roomBuildFailCount[CRoom_typeId_TortureRoom] < 4u)
                                   && !paydayTight && money >= 22000
                                   && (preInv.prison.used >= 1 || preInv.torture.functionalRooms == 0)
                                   && preInv.torture.slabs < 16
                                   && tactics && (tactics->tortureExpandBlocked || preInv.torture.functionalRooms == 0));
        bool allowSecondPrison = (hasExisting && roomTy == CRoom_typeId_Prison
                                  && preInv.prison.rooms < 2
                                  && (!tactics || tactics->roomBuildFailCount[CRoom_typeId_Prison] < 4u)
                                  && !paydayTight && money >= 18000
                                  && preInv.prison.capacity > 0
                                  && preInv.prison.used + 2 >= preInv.prison.capacity
                                  && tactics && tactics->prisonExpandBlocked);
        // v30.0 Wave E17-2 + E20c-2: Strictly capped 2nd Temple fallback when 1st Temple (<25 slabs) is boxed in
        // (templeExpandBlocked), core rooms exist, gold >= 45k, AND a rear 5x5 expandable dirt/floor footprint exists!
        int maxTempleSlabsSel = 0;
        bool hasRear5x5TempleSpace = false;
        if (hasExisting && roomTy == CRoom_typeId_Temple) {
            forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *tr) {
                if (tr && !tr->destroyed && !tr->beingDeleted && tr->typeId == CRoom_typeId_Temple
                    && (int) tr->size > maxTempleSlabsSel) {
                    maxTempleSlabsSel = (int) tr->size;
                }
            });
            if (maxTempleSlabsSel < 25 && tactics && tactics->templeExpandBlocked && money >= 45000) {
                dk2::Pos2us *hPosT = cp->cplayer->getDungeonHeartPosition();
                int mapWT = cp->world->v_getCMapWidth_508FA0();
                int mapHT = cp->world->v_getCMapHeight_508FB0();
                uint16_t myTagT = cp->cplayer->f0_tagId;
                if (hPosT && hPosT->x > 0 && hPosT->y > 0) {
                    int xLo = std::max(2, (int) hPosT->x - 18);
                    int xHi = std::min(mapWT - 7, (int) hPosT->x + 14);
                    int yLo = std::max(2, (int) hPosT->y - 18);
                    int yHi = std::min(mapHT - 7, (int) hPosT->y + 14);
                    for (int by = yLo; by <= yHi && !hasRear5x5TempleSpace; by += 2) {
                        for (int bx = xLo; bx <= xHi && !hasRear5x5TempleSpace; bx += 2) {
                            bool fit5 = true;
                            for (int dy = 0; dy < 5 && fit5; ++dy) {
                                for (int dx = 0; dx < 5; ++dx) {
                                    dk2::MyMapElement *meT = cp->world->v_getMapElem(bx + dx, by + dy);
                                    if (!meT || (meT->_roomIdFFF & 0x0FFFu) != 0u) { fit5 = false; break; }
                                    uint8_t ttT = meT->arr6DA4A8_idx;
                                    if (ttT == kTerrainImpenetrableRock || ttT == kTerrainWater
                                        || ttT == kTerrainLava || ttT == kTerrainGems
                                        || ttT == kTerrainNeutralManaVault || ttT == 32u) {
                                        fit5 = false; break;
                                    }
                                    uint16_t ownT = (uint16_t) (meT->_playerIdFFF & 0x0FFFu);
                                    if (ttT == kTerrainReinforcedWall && ownT != myTagT) { fit5 = false; break; }
                                    if (ownT != 0u && ownT != myTagT && ownT != 1u) { fit5 = false; break; }
                                }
                            }
                            if (fit5) hasRear5x5TempleSpace = true;
                        }
                    }
                }
            }
        }
        bool allowSecondTemple = (hasExisting && roomTy == CRoom_typeId_Temple
                                  && preInv.temple.rooms == 1 && maxTempleSlabsSel < 25
                                  && (!tactics || tactics->roomBuildFailCount[CRoom_typeId_Temple] < 3u)
                                  && !paydayTight && money >= 45000
                                  && hasRear5x5TempleSpace
                                  && preInv.lair.rooms > 0 && preInv.hatchery.rooms > 0
                                  && hasLibraryOrUnavailable(cp, preInv)
                                  && (preInv.combatPit.rooms > 0 || (!isCombatPitAvailableOnMap(cp) && preInv.training.rooms > 0))
                                  && tactics && tactics->templeExpandBlocked);
        if (hasExisting && !allowSecondLair && !allowSecondPit && !allowSecondLibrary
            && !allowSecondTreasury && !allowSecondHatchery
            && !allowSecondTorture && !allowSecondPrison && !allowSecondTemple) continue;
        // v28.0 Phase F2 (#15): Defer empty Prison until confrontation / 80% AttackReadiness / CaptureMode Heroes / gold surplus!
        if (roomTy == CRoom_typeId_Prison && preInv.prison.rooms == 0 && !prisonWanted) {
            continue;
        }
        // v25.0b (#11) + F2 (#15) + F8 (#35): GuardPost strictly <= 1 compact 3x3, never under siege or army < 10!
        if (roomTy == CRoom_typeId_GuardPost) {
            bool defArch = tactics && (tactics->archetype == PlayerTactics::KeeperArchetype::Trapmaster
                                       || tactics->archetype == PlayerTactics::KeeperArchetype::IronBastion
                                       || tactics->archetype == PlayerTactics::KeeperArchetype::SiegeBreaker
                                       || (tactics->gambitInitialized
                                           && tactics->activeGambit == PlayerTactics::GambitKind::MagicFortressShift));
            bool gpUnderSiege = (tactics && (tactics->macroPhase == PlayerTactics::MacroPhase::UnderSiege
                                             || tactics->situation.heartInDanger));
            if (!defArch || gpUnderSiege || preStats.combatCount < 10
                || hasExisting
                || preInv.library.rooms == 0 || preInv.combatPit.slabs < 16
                || preInv.workshop.rooms == 0 || (prisonWanted && preInv.prison.rooms == 0)
                || needTortureAfterPrison || paydayTight || money < 18000) {
                continue;
            }
        }
        if (roomTy == (cp->currentRoomToBuild & 0x7F)) continue;
        if (tactics && tactics->parallelRoomType != 0u && roomTy == tactics->parallelRoomType) continue;
        // v27.0 Live-Spectator Fix: Never queue a duplicate Workshop / single-instance room while the 1st one
        // is ALREADY queued in nextRoomToBuild OR still having its cavity dug/claimed/placed (fixes Red building
        // 2 Workshops back-to-back at t=1520 & t=2340 while Workshop #1 placed its first slab at t=2345!).
        if ((cp->flags & MCPF_NextRoomToBuildSet) != 0 && roomTy == (cp->nextRoomToBuild & 0x7F)) continue;
        if (!hasExisting && !allowSecondLair && !allowSecondPit && !allowSecondLibrary
            && !allowSecondTreasury && !allowSecondHatchery
            && tactics && tactics->lastSelectedRoomType == roomTy
            && tactics->lastSelectedRoomTick > 0u && tick >= tactics->lastSelectedRoomTick
            && (tick - tactics->lastSelectedRoomTick) < 2400u) {
            uint16_t activeDigs = (cp->cplayer->taskStack) ? cp->cplayer->taskStack->numberInTaskList[1] : 0u;
            if (getTask(cp) != 0 || activeDigs >= 3u || cp->digRoomAtX != 0) continue;
        }
        bool wkspReadySelDT = (preInv.workshop.rooms > 0 || cp->cplayer->fun_4BAB20(CRoom_typeId_Workshop) != 3
                               || isRoomBuildDisabled(cp, CRoom_typeId_Workshop));
        // v31.0 Wave E11-3: DarkTemplar finishes CombatPit 5x5 (>=25 slabs) & >= 32k+wage before early Temple!
        bool darkTemplarEarlyTemple = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::DarkTemplar
                                       && preInv.library.functionalRooms > 0 && preInv.combatPit.slabs >= 25
                                       && wkspReadySelDT
                                       && money >= 32000 + tactics->totalArmyWage);
        if (roomTy == CRoom_typeId_Temple && !darkTemplarEarlyTemple
            && tactics && tactics->archetype == PlayerTactics::KeeperArchetype::DarkTemplar
            && preInv.library.functionalRooms > 0 && preInv.combatPit.slabs >= 16 && preInv.combatPit.slabs < 25
            && wkspReadySelDT && money >= 27000 + tactics->totalArmyWage
            && (tactics->lastE11ArchTuneLogTick == 0u || tick < tactics->lastE11ArchTuneLogTick
                || (tick - tactics->lastE11ArchTuneLogTick) >= 360u)) {
            tactics->lastE11ArchTuneLogTick = tick;
            aiLog("[smart_ai] [e11-arch-tune] player=%d tick=%u tag=templar-pit-first pitSlabs=%d gold=%d",
                  (int) cp->cplayer->f0_tagId, tick, preInv.combatPit.slabs, money);
        }
        if (roomTy == CRoom_typeId_Temple && !darkTemplarEarlyTemple
            && (deferTempleNow || (tactics && tactics->safeEcoDeficitMode && preStats.unhappyCount < 3))) continue;
        // v27.0 + v28.0 Phase F2 (#15) + v29.0 A8-2: DarkTemplar bypasses Prison/Workshop gates for early Temple!
        if (roomTy == CRoom_typeId_Temple && !darkTemplarEarlyTemple && preInv.temple.rooms == 0 && money < 48000) {
            bool needPrisBeforeTemple = (prisonWanted && preInv.prison.rooms == 0
                                         && cp->cplayer->fun_4BAB20(CRoom_typeId_Prison) == 3
                                         && !isRoomBuildDisabled(cp, CRoom_typeId_Prison)
                                         && (!tactics || tactics->roomBuildFailCount[CRoom_typeId_Prison] < 2));
            bool needWkspBeforeTemple = (preInv.workshop.rooms == 0
                                         && cp->cplayer->fun_4BAB20(CRoom_typeId_Workshop) == 3
                                         && !isRoomBuildDisabled(cp, CRoom_typeId_Workshop)
                                         && (!tactics || tactics->roomBuildFailCount[CRoom_typeId_Workshop] < 2));
            if (needPrisBeforeTemple || needWkspBeforeTemple) continue;
        }
        if (roomTy == CRoom_typeId_Treasury && deferFirstTreasuryNow) continue;
        // v29.0 A16-82 (Clean Portal Opening): Build Library before starter Lair (tick < 450) so 1st Portal
        // spawn is 100% Warlock (0 Goblins/Fireflies!), and on rich starts (>=11k, tick < 700) build CombatPit 4x4
        // before Lair too; hard safety cap tick >= 700 / money < 11k ensures 1st Warlock ALWAYS gets bed & food!
        if (roomTy == CRoom_typeId_unk_2 && preInv.lair.rooms == 0) {
            bool libUpSel = hasLibraryOrUnavailable(cp, preInv);
            bool pitAvailSel = (cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                                && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit));
            if ((!libUpSel && tick < 450u)
                || (libUpSel && pitAvailSel && preInv.combatPit.rooms == 0 && tick < 700u && money >= 11000)) {
                continue;
            }
        }
        // v31.0 Wave E12-1: Hard-disable Graveyard auto-build (tickSmartGraveyardVampires kept for pre-placed maps!).
        if (roomTy == CRoom_typeId_Graveyard) {
            continue;
        }
        // v31.0 Wave E12-1: Defer TortureRoom on pure non-Hero maps when money < 22000 || paydayTight.
        if (roomTy == CRoom_typeId_TortureRoom && preInv.torture.rooms == 0 && deferNonHeroTortureNow) {
            if (tactics && (tactics->lastE12NonHeroTortDeferLogTick == 0u || tick < tactics->lastE12NonHeroTortDeferLogTick
                            || (tick - tactics->lastE12NonHeroTortDeferLogTick) >= 600u)) {
                tactics->lastE12NonHeroTortDeferLogTick = tick;
                aiLog("[smart_ai] [e12-nonhero-tort-defer] player=%d tick=%u src=select gold=%d paydayTight=%d",
                      (int) cp->cplayer->f0_tagId, tick, money, (int) tactics->paydayTight);
            }
            continue;
        }
        // v27.0 Coordinated Build Order + v29.0 Stage 1 (#36 deadlock break):
        // Finish CombatPit to 4x4 (16) / 5x5 (25) BEFORE secondary rooms, while NEVER deadlocking TortureRoom
        // when prisoners are already waiting in Prison and Pit is >= 12 slabs!
        bool pitAvailable = (cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                             && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit));
        bool pitUnblocked = (!tactics || (!tactics->pitExpandBlocked
                                          && tactics->roomBuildFailCount[CRoom_typeId_CombatPit] < 2));
        bool pitStillFinishing5x5 = (pitAvailable && pitUnblocked
                                     && (preInv.combatPit.slabs < 16
                                         || (preInv.combatPit.slabs < 25 && money >= 5000)));
        bool allowUrgentTortureOverPit = (roomTy == CRoom_typeId_TortureRoom
                                          && preInv.prison.used >= 1 && preInv.torture.functionalRooms == 0
                                          && preInv.combatPit.slabs >= 12);
        bool allowArchCoreOverPit5x5 = (tactics
                                        && ((preInv.combatPit.slabs >= 16
                                             && tactics->archetype == PlayerTactics::KeeperArchetype::HeroCrusader
                                             && (roomTy == CRoom_typeId_Prison || roomTy == CRoom_typeId_TortureRoom))
                                            || (darkTemplarEarlyTemple && roomTy == CRoom_typeId_Temple)));
        // v29.0 A16-21 (P0 Bottleneck Fix): Block secondary rooms (TortureRoom/Workshop/Prison/Temple/Graveyard)
        // whenever CombatPit is still unbuilt (<16 slabs) EVEN WHILE Library is still digging in parallel —
        // stops CrimsonAssassin from burning 13.5k on TortureRoom at t=810 and starving CombatPit!
        if (smartArenaFirstEconomy() && (hasLibraryOrUnavailable(cp, preInv) || preInv.combatPit.slabs < 16)
            && pitStillFinishing5x5
            && !allowUrgentTortureOverPit && !allowArchCoreOverPit5x5
            && (roomTy == CRoom_typeId_Prison || roomTy == CRoom_typeId_unk_7
                || roomTy == CRoom_typeId_Workshop || roomTy == CRoom_typeId_TortureRoom
                || roomTy == CRoom_typeId_Graveyard || roomTy == CRoom_typeId_Temple
                || roomTy == CRoom_typeId_Casino || roomTy == CRoom_typeId_GuardPost)) {
            ++heldForPit5x5Count;
            continue;
        }
        // v24.0 + v27.0 Esports Dead-Gold Dump & Gem-Boom Training:
        // Allow Training Room immediately when Gem-Boom is online (money >= 14k) OR money >= 20,000g
        // v28.0 Phase F2 (#16): Unified soft Training Room gate (preserves Lv4+ Teleport Imps & Undead leveling
        // in mid/late game, allows immediately on Lava maps or if CombatPit is disabled!).
        if (smartArenaFirstEconomy() && roomTy == CRoom_typeId_unk_7
            && tactics && !isTrainingRoomWantedNow(cp, *tactics, preInv, money)) {
            continue;
        }
        // v29.0 A14-10 + v30.0 Wave E17-2: Keep selectSmartNextRoom synced with sanitizeNextRoomToBuild on Temple!
        if (roomTy == CRoom_typeId_Temple) {
            int tWageSel = tactics ? std::min(tactics->totalArmyWage, 5000) : 0;
            bool tPaySel = tactics && tactics->paydayTight;
            bool hasRepTemple = false;
            forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *tr) {
                if (tr && !tr->destroyed && !tr->beingDeleted && tr->typeId == CRoom_typeId_Temple && tr->size >= 4u) {
                    hasRepTemple = true;
                }
            });
            if ((!allowSecondTemple && hasRepTemple) || tPaySel || money < 27000 + tWageSel) {
                continue;
            }
        }
        // v26.0 Wave 4E (#38): Skip rebuilding a just-sold stalled func=0 secondary room for 600t while money < 4500.
        if (tactics && tactics->lastBrokenRoomSellType != 0u && roomTy == (int) tactics->lastBrokenRoomSellType
            && tactics->lastBrokenRoomSellTick > 0u && tick >= tactics->lastBrokenRoomSellTick
            && (tick - tactics->lastBrokenRoomSellTick) < 600u && money < 4500) {
            continue;
        }
        // v21.3/v23.5 + v29.0 A6-2 + Wave E16b-7: Urgent TortureRoom priority (also works on No-CombatPit / No-Library maps!)
        bool hasPrePitOrTrain = (preInv.combatPit.rooms > 0 || (!isCombatPitAvailableOnMap(cp) && preInv.training.rooms > 0));
        if (needTortureAfterPrison && hasPrePitOrTrain && hasLibraryOrUnavailable(cp, preInv)) {
            bool hasVipPris = false;
            if (preInv.prison.used > 0) {
                forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *prm) {
                    if (hasVipPris || !prm || prm->destroyed || prm->beingDeleted || prm->typeId != CRoom_typeId_Prison) return;
                    uint16_t ct = prm->creatureList;
                    for (int g = 0; g < 64 && isValidCreatureTag(ct); ++g) {
                        auto *pc = (dk2::CCreature *) dk2::sceneObjects[ct];
                        uint16_t nxt = pc->roomNodeY;
                        if (pc->f3C_health > 0 && cp->cplayer->fun_4BF390(pc->f24_playerId) != 0
                            && (pc->level >= 4 || heroConversionTier(pc->typeId) >= 4 || rawPower1v1(pc->typeId, (int) pc->level) >= 1500)) {
                            hasVipPris = true;
                            break;
                        }
                        if (nxt == ct) break;
                        ct = nxt;
                    }
                });
            }
            bool highCapPrio = (preInv.prison.used >= 1) || hasVipPris
                               || (tactics && (tactics->synergy.captureWeight >= 55 || tactics->synergy.assassinWeight >= 55));
            if (highCapPrio && money >= 6500 && money < (hasVipPris ? 28000 : 16000)
                && (roomTy == CRoom_typeId_unk_7 || roomTy == CRoom_typeId_Workshop
                    || roomTy == CRoom_typeId_Casino || roomTy == CRoom_typeId_Temple
                    || roomTy == CRoom_typeId_Graveyard
                    || (hasVipPris && roomTy == CRoom_typeId_CombatPit))) {
                continue;
            }
            if (!highCapPrio && preInv.workshop.rooms > 0 && money >= 8000 && money < 16000
                && (roomTy == CRoom_typeId_unk_7 || roomTy == CRoom_typeId_Casino)) {
                continue;
            }
        }
        if (isRoomBuildDisabled(cp, (int) roomTy)) {
            if (firstDisabledIdx < 0) {
                firstDisabledIdx = i;
                firstDisabledRoom = roomTy;
            }
            continue;
        }

        EligibleRoom er;
        er.typeId = roomTy;
        er.candidateIdx = i;
        er.targetSlabs = computeAdaptiveRoomSize(cp, tactics, (int) roomTy, baseDefaultSize);
        int slabCost = roomSlabCost(cp->world, (int) roomTy);
        int minSlabs = std::min(9, er.targetSlabs);
        // v27.0 + v29.0 A15++: ALWAYS require full 4x4 (16 slabs = 12,000g) for CombatPit so AI NEVER
        // starts a CombatPit with 7.7k gold and builds an unusable 3x3 (9-slab) pit!
        if (roomTy == CRoom_typeId_CombatPit) {
            er.targetSlabs = std::max(16, er.targetSlabs);
            minSlabs = 16;
        }
        // v28.0 Phase E (E2) + v30.0 Wave E20c-2: Start 2nd Temple fallback at 3x3 (9 slabs = 27,000g) on a
        // verified 5x5 expandable site so AI never stalls at 74,200/75,000g; room-geometry-fix grows 9->25!
        if (roomTy == CRoom_typeId_Temple && allowSecondTemple) {
            er.targetSlabs = 9;
            minSlabs = 9;
        } else if (roomTy == CRoom_typeId_Temple && er.targetSlabs > 9 && money < slabCost * 25 + 3000) {
            er.targetSlabs = 9;
            minSlabs = 9;
        }
        er.minCost = slabCost * minSlabs;
        er.tier1 = isTier1EconomyRoom((int) roomTy);
        if (doctrineActive && roomTy < 32u && tactics->roomBuildCooldownUntil[roomTy] > tick) {
            cooledFallback[cooledFallbackCount++] = er;
        } else {
            eligible[eligibleCount++] = er;
        }
    }

    if (eligibleCount == 0 && cooledFallbackCount > 0) {
        for (int i = 0; i < cooledFallbackCount; ++i) {
            uint8_t cRt = cooledFallback[i].typeId;
            if (smartEndgameEconomy() && doctrineActive && cRt < 32u
                && tactics->roomBuildFailCount[cRt] >= 1
                && tactics->roomBuildCooldownUntil[cRt] > tick) {
                continue;
            }
            eligible[eligibleCount++] = cooledFallback[i];
        }
    }

    if (eligibleCount == 0) {
        if (firstDisabledIdx >= 0) {
            logRoomBuildBlocked(cp, (int) firstDisabledRoom, "selection");
        }
        // v25.0b: If all remaining rooms are intentionally cooling down after placement fails,
        // return true (handled/paused) so fun_4F93B0 does NOT fall through into the vanilla loop
        // and spam Temple/Graveyard placement 250x/sec!
        // v27.0: Also return true when intentionally holding secondary rooms for CombatPit 5x5 so stock
        // MyComputerPlayer NEVER bypasses our priority queue to build Training/Workshop from roomList[]!
        if (cooledFallbackCount > 0 || heldForPit5x5Count > 0) {
            return true;
        }
        return false;
    }

    // v31.0 Wave E11-5: Detached dead RoomStrategyMode evaluation from selectSmartNextRoom (kept compiling for config/reserve).
    bool contextualActive = smartContextualStrategy() && tactics != nullptr;
    if (contextualActive || doctrineActive) {
        RoomInventory ctxRooms;
        collectRoomInventory(cp, ctxRooms);
        PlayerEconomyStats ctxStats = computePlayerEconomyStats(cp->world, cp->cplayer);
        std::stable_sort(eligible, eligible + eligibleCount,
                         [&](const EligibleRoom &a, const EligibleRoom &b) {
                             int sa = (contextualActive
                                       ? scoreRoomCandidateContextually(
                                               cp, *tactics, (int) a.typeId, ctxRooms, ctxStats, money)
                                       : 0)
                                      + (doctrineActive
                                         ? scoreRoomForDoctrine(
                                                 cp, *tactics, (int) a.typeId, ctxRooms, ctxStats, money)
                                         : 0);
                             int sb = (contextualActive
                                       ? scoreRoomCandidateContextually(
                                               cp, *tactics, (int) b.typeId, ctxRooms, ctxStats, money)
                                       : 0)
                                      + (doctrineActive
                                         ? scoreRoomForDoctrine(
                                                 cp, *tactics, (int) b.typeId, ctxRooms, ctxStats, money)
                                         : 0);
                             if (sa != sb) return sa > sb;
                             return a.candidateIdx < b.candidateIdx;
                         });
    }

    const EligibleRoom *chosen = nullptr;
    int chosenPass = 1;

    // Pass 1: select the highest-priority room that is affordable as a minimal
    // 3x3 build right now (Treasury is allowed with >= 1 slab when fairPay is
    // enabled so the AI can always establish initial gold storage).
    bool fairPay = fairRoomPayment();
    bool holdForLibrary = shouldHoldGoldForLibrary(cp);
    int libReserve = libraryReserveGold();
    // v28.0 Phase F8 (#38) + F9 (#41): Hold for opening Library 3x3 until openLibHoldExpired (240t stagnation)
    // WITHOUT dropping prematurely at tick==120 when Imps haven't delivered the first gold yet!
    int vaultFreeLib = (preInv.treasury.slabs * 3000 + 16000) - money;
    bool strictOpenLibHold = false;
    if (holdForLibrary && preInv.library.rooms == 0 && tick < 900u && money >= 2000
        && (!tactics || !tactics->openLibHoldExpired)) {
        if (tactics) {
            if (tactics->openLibHoldStartTick == 0u || tick < tactics->openLibHoldStartTick) {
                tactics->openLibHoldStartTick = tick;
                tactics->openLibHoldStartMoney = money;
            } else if (money > tactics->openLibHoldStartMoney + 300) {
                tactics->openLibHoldStartTick = tick;
                tactics->openLibHoldStartMoney = money;
            } else if ((tick - tactics->openLibHoldStartTick) >= 240u) {
                tactics->openLibHoldExpired = true;
            }
        }
        strictOpenLibHold = (!tactics || !tactics->openLibHoldExpired);
    }
    RoomInventory arbRooms;
    PlayerEconomyStats arbStats;
    if (smartManaArbitrage()) {
        collectRoomInventory(cp, arbRooms);
        arbStats = computePlayerEconomyStats(cp->world, cp->cplayer);
    }
    for (int i = 0; i < eligibleCount; ++i) {
        int oneSlabCost = roomSlabCost(cp->world, (int) eligible[i].typeId);
        if (fairPay && oneSlabCost > 0 && money < oneSlabCost) continue;
        bool urgentRoom = eligible[i].tier1 || eligible[i].typeId == CRoom_typeId_unk_2
                          || eligible[i].typeId == CRoom_typeId_Hatchery
                          || eligible[i].typeId == CRoom_typeId_Library;
        int tortureWagePct = (preInv.prison.used > 0) ? 15 : 40;
        bool isCoreTechRoom = (eligible[i].typeId == CRoom_typeId_Workshop
                               || eligible[i].typeId == CRoom_typeId_unk_7
                               || eligible[i].typeId == CRoom_typeId_Prison
                               || eligible[i].typeId == CRoom_typeId_CombatPit);
        int wagePct = (eligible[i].typeId == CRoom_typeId_TortureRoom && smartEndgameEconomy())
                      ? tortureWagePct
                      : ((paydayBudget && isCoreTechRoom && preStats.ticksToPayday > 900)
                         ? 35
                         : (smartEndgameEconomy() ? 50 : 60));
        // v25.0 + v28.0 Phase F2 (#15): Unblock TortureRoom (Dark Mistresses, untied from deferred Prison!) & Temple!
        bool allowTortureMidExit = (smartEndgameEconomy() && eligible[i].typeId == CRoom_typeId_TortureRoom
                                    && preInv.combatPit.rooms > 0 && preInv.torture.rooms == 0
                                    && preStats.ticksToPayday > 900
                                    && money >= eligible[i].minCost + (preStats.totalWage * 40) / 100);
        bool allowTempleMidExit = (smartEndgameEconomy() && eligible[i].typeId == CRoom_typeId_Temple
                                   && !deferTempleNow && preInv.temple.rooms == 0
                                   && preStats.ticksToPayday > 900
                                   && money >= eligible[i].minCost + (preStats.totalWage * 50) / 100);
        bool allowMidPaydayExit = (!tactics || !tactics->paydayTight)
                                  || (paydayBudget && isCoreTechRoom && preStats.ticksToPayday > 900)
                                  || (smartEndgameEconomy() && eligible[i].typeId == CRoom_typeId_TortureRoom && preInv.prison.used > 0)
                                  || allowTortureMidExit
                                  || allowTempleMidExit;
        bool livePrisonerTorture = (eligible[i].typeId == CRoom_typeId_TortureRoom
                                    && preInv.prison.rooms > 0 && preInv.prison.used > 0);
        bool sigTortureExit = (eligible[i].typeId == CRoom_typeId_TortureRoom
                               && preInv.torture.rooms == 0 && preInv.combatPit.rooms > 0
                               && !shouldDeferNonHeroTorture(tactics, preInv, money)
                               && tactics && (tactics->synergy.captureWeight >= 55 || tactics->synergy.assassinWeight >= 55));
        int midTechBuffer = livePrisonerTorture
                            ? 1000
                            : (sigTortureExit ? 1500
                               : std::max((preStats.totalWage * wagePct) / 100,
                                          (paydayBudget && preStats.ticksToPayday <= 900) ? 1500 : 500));
        bool midTechExit = (smartManaArbitrage() || paydayBudget) && tactics && hasLibraryOrUnavailable(cp, preInv)
                           && (allowMidPaydayExit || sigTortureExit)
                           && preStats.ticksToPayday > (livePrisonerTorture ? 300 : 500)
                           && (livePrisonerTorture || sigTortureExit || tactics->goldNetPer300Ticks >= 0
                               || (paydayBudget && isCoreTechRoom && preStats.ticksToPayday > 900))
                           && (isCoreTechRoom
                               || sigTortureExit
                               || (eligible[i].typeId == CRoom_typeId_Temple
                                   && !deferTempleNow
                                   && (tactics->unhappyCount >= 3
                                       || (preInv.temple.rooms == 0
                                           && (preInv.combatPit.rooms > 0 || preInv.training.rooms > 0)
                                           && money >= eligible[i].minCost + 3000)
                                       || (smartEndgameEconomy() && money >= eligible[i].minCost + (preStats.totalWage * 50) / 100)))
                               || (smartEndgameEconomy()
                                   && eligible[i].typeId == CRoom_typeId_TortureRoom
                                   && preInv.combatPit.rooms > 0))
                           && money >= eligible[i].minCost + midTechBuffer;
        if (paydayTight && !urgentRoom && !midTechExit) continue;
        int avail = (urgentRoom || midTechExit) ? money : spendableMoney;
        if (holdForLibrary && eligible[i].typeId != CRoom_typeId_Library
            && !(eligible[i].typeId == CRoom_typeId_Treasury && (!strictOpenLibHold || vaultFreeLib < 2000))
            && (!strictOpenLibHold
                ? (eligible[i].typeId != CRoom_typeId_unk_2 && eligible[i].typeId != CRoom_typeId_Hatchery)
                : true)) {
            avail = std::max(0, avail - libReserve);
        }
        // v27.0 Opening Priority: Right after Lair + Hatchery + Library, protect 12,000g for a full 4x4 CombatPit
        // against Workshop/Prison/Training/Torture/Temple (auto-releases if CombatPit is disabled or fails once!).
        bool holdForCombatPit = (!holdForLibrary
                                 && preInv.library.rooms > 0 && preInv.combatPit.rooms == 0
                                 && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                                 && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit)
                                 && (!tactics || tactics->roomBuildFailCount[CRoom_typeId_CombatPit] == 0)
                                 && (money >= 6000 || (cp->cplayer->taskStack && cp->cplayer->taskStack->numberInTaskList[2] > 0u)));
        if (holdForCombatPit && eligible[i].typeId != CRoom_typeId_Treasury
            && eligible[i].typeId != CRoom_typeId_unk_2
            && eligible[i].typeId != CRoom_typeId_Hatchery
            && eligible[i].typeId != CRoom_typeId_Library
            && eligible[i].typeId != CRoom_typeId_CombatPit) {
            avail = std::max(0, avail - 12000);
        }
        uint16_t curGoldTasks = (cp->cplayer->taskStack)
                                ? cp->cplayer->taskStack->numberInTaskList[2]
                                : 0;
        bool canEmergencyTreasury = (eligible[i].typeId == CRoom_typeId_Treasury)
                                    && (oneSlabCost <= 0
                                        || money >= oneSlabCost * 3
                                        || (money >= oneSlabCost && curGoldTasks > 0));
        bool legacyTier1 = !fairPay && eligible[i].tier1;
        if (canEmergencyTreasury || legacyTier1
            || eligible[i].minCost <= 0 || eligible[i].minCost <= avail) {
            chosen = &eligible[i];
            break;
        }
    }

    if (!chosen && paydayTight) {
        if (!tactics || shouldLogThrottled(tactics->roomPlanLogSet, tactics->lastRoomPlanLogTick, tick, 900u)) {
            aiLog("[smart_ai] smart-macro-strategy: player=%d tick=%u paused luxury room build to protect Payday "
                  "(gold=%d wage=%d buffer=%d paydayIn=%d)",
                  (int) cp->cplayer->f0_tagId, tick, money,
                  tactics ? tactics->totalArmyWage : 0,
                  tactics ? tactics->paydayProtectedBuffer : 0,
                  tactics ? tactics->ticksToPayday : 0);
        }
        return true;
    }

    const EligibleRoom *cheapest = &eligible[0];
    for (int i = 1; i < eligibleCount; ++i) {
        if (eligible[i].minCost < cheapest->minCost) {
            cheapest = &eligible[i];
        }
    }
    uint16_t activeGoldTasks = (cp->cplayer->taskStack)
                               ? cp->cplayer->taskStack->numberInTaskList[2]
                               : 0;
    if (!chosen && cheapest && cheapest->minCost > 0 && money < cheapest->minCost
        && (fairPay || activeGoldTasks == 0)) {
        dk2::CRoom *existingEntrance = nullptr;
        bool hasEntrance = (cp->cplayer->findRoomOfType(CRoom_typeId_Entrance, &existingEntrance) != 0);
        bool hasBriefingPortal = false;
        if (!hasEntrance && tactics) {
            for (const PlayerTactics::StaticPoi &poi : tactics->briefingPois) {
                if (poi.kind == 1u) {
                    hasBriefingPortal = true;
                    break;
                }
            }
        }
        // v29.0 A15-15 (P1 #12): Only prioritize claiming starting Entrance in opening (tick < 2400) & peacetime!
        if (!hasEntrance && hasBriefingPortal && tick < 2400u
            && (!tactics || !tactics->situation.heartInDanger)) {
            cp->flags |= MCPF_NextRoomToBuildSet;
            cp->nextRoomToBuild = CRoom_typeId_Entrance;
            if (shouldLogThrottled(tactics->lowGoldRoomSkipLogSet, tactics->lastLowGoldRoomSkipLogTick, tick, 600u)) {
                aiLog("[smart_ai] smart-room-planning: player=%d tick=%u gold=%d<%d -> claiming starting Entrance first",
                      (int) cp->cplayer->f0_tagId, tick, money, cheapest->minCost);
            }
            return true;
        }

        if ((cp->flagsFFFF & 2) != 0 && activeGoldTasks == 0) {
            patch::smart_ai::callVanillaGoldDigIfAllowed(cp);
        }
        uint16_t afterGoldTasks = (cp->cplayer->taskStack)
                                  ? cp->cplayer->taskStack->numberInTaskList[2]
                                  : 0;
        if (fairVisionGold() && afterGoldTasks == 0 && tactics) {
            tryDispatchProspectDig(cp, *tactics, tick);
        }
        if (!tactics || shouldLogThrottled(tactics->lowGoldRoomSkipLogSet, tactics->lastLowGoldRoomSkipLogTick, tick, 600u)) {
            aiLog("[smart_ai] smart-room-planning: player=%d tick=%u paused room selection to recover gold "
                  "(gold=%d cheapest3x3=%d next=%u(%s) goldTasks=%u)",
                  (int) cp->cplayer->f0_tagId, tick, money, cheapest->minCost,
                  (unsigned) cheapest->typeId, friendlyRoomName((int) cheapest->typeId),
                  (unsigned) afterGoldTasks);
        }
        return true;
    }

    // Pass 2: fallback cheapest room when not paused by fair-room-payment / low-gold / Payday cushion.
    if (!chosen && fairPay) {
        chosenPass = 2;
        bool geoFix = smartRoomGeometryFix();
        for (int i = 0; i < eligibleCount; ++i) {
            int oneSlabCost = roomSlabCost(cp->world, (int) eligible[i].typeId);
            int pass2Avail = (paydayBudget && !eligible[i].tier1) ? spendableMoney : money;
            // v21.3 + v28.0 Phase F8 (#38): Pass 2 MUST match Pass 1 strictOpenLibHold!
            if (holdForLibrary && eligible[i].typeId != CRoom_typeId_Library
                && !(eligible[i].typeId == CRoom_typeId_Treasury && (!strictOpenLibHold || vaultFreeLib < 2000))
                && (!strictOpenLibHold
                    ? (eligible[i].typeId != CRoom_typeId_unk_2 && eligible[i].typeId != CRoom_typeId_Hatchery)
                    : true)) {
                pass2Avail = std::max(0, pass2Avail - libReserve);
            }
            if (oneSlabCost > 0 && pass2Avail < oneSlabCost) continue;
            if (geoFix && isRoomRequiring3x3Core((int) eligible[i].typeId)
                && eligible[i].minCost > 0 && pass2Avail < eligible[i].minCost) {
                continue;
            }
            if (paydayBudget && eligible[i].minCost > 0 && pass2Avail < eligible[i].minCost) {
                continue;
            }
            if (!chosen || eligible[i].minCost < chosen->minCost) {
                chosen = &eligible[i];
            }
        }
        if (!chosen) {
            // v28.0 Phase F8 (#38): When holding for opening Library 3x3 at money=3000 with 0 gold tasks,
            // explicitly trigger gold mining right now (L4330 was skipped because money >= Lair(2700)!).
            if (strictOpenLibHold && activeGoldTasks == 0) {
                if ((cp->flagsFFFF & 2) != 0) {
                    patch::smart_ai::callVanillaGoldDigIfAllowed(cp);
                }
                uint16_t afterHoldTasks = (cp->cplayer->taskStack) ? cp->cplayer->taskStack->numberInTaskList[2] : 0u;
                if (fairVisionGold() && afterHoldTasks == 0 && tactics) {
                    tryDispatchProspectDig(cp, *tactics, tick);
                }
            }
            if (paydayBudget && (!tactics || shouldLogThrottled(tactics->roomPlanLogSet, tactics->lastRoomPlanLogTick, tick, 300u))) {
                aiLog("[smart_ai] smart-payday-room-budget: player=%d tick=%u paused room selection (gold=%d reserve=%d spendable=%d)",
                      (int) cp->cplayer->f0_tagId, tick, money, protectedReserve, spendableMoney);
            }
            return true;
        }
    }
    if (!chosen) {
        if (paydayBudget) {
            if (!tactics || shouldLogThrottled(tactics->roomPlanLogSet, tactics->lastRoomPlanLogTick, tick, 300u)) {
                aiLog("[smart_ai] smart-payday-room-budget: player=%d tick=%u deferred room selection (gold=%d reserve=%d)",
                      (int) cp->cplayer->f0_tagId, tick, money, protectedReserve);
            }
            return true;
        }
        chosenPass = 2;
        chosen = cheapest;
    }

    auto tryBuildRoomOnOpenFloor = [&](uint8_t roomTy, bool preDugMap) -> bool {
        if (!cp || !cp->cplayer || !cp->world || !tactics) return false;
        if (roomTy == 0 || roomTy > 16u || roomTy == CRoom_typeId_Entrance
            || roomTy == CRoom_typeId_DungeonHeart || roomTy == CRoom_typeId_WoodenBridge) {
            return false;
        }
        if (cp->cplayer->fun_4BAB20(roomTy) != 3) return false;
        int slabCost = roomSlabCost(cp->world, (int) roomTy);
        bool prefer4x4 = (roomTy == CRoom_typeId_CombatPit)
                         || (preDugMap && (roomTy == CRoom_typeId_Library || roomTy == CRoom_typeId_Workshop));
        int side = (roomTy == CRoom_typeId_CombatPit) ? 4
                   : ((prefer4x4 && money >= slabCost * 16 + 300) ? 4 : 3);
        int neededSlabs = side * side;
        // v22.8 + v29.0 A15++: Require +300g buffer, and NEVER step CombatPit down to 3x3 (unusable)!
        if (slabCost > 0 && money < slabCost * neededSlabs + 300) {
            if (side == 4 && roomTy != CRoom_typeId_CombatPit && money >= slabCost * 9 + 300) {
                side = 3;
                neededSlabs = 9;
            } else {
                return false;
            }
        }
        if (tactics->situation.heartInDanger) return false;
        // v28.0 Phase A (A5): Allow rear open-floor room stamping during distant offensive/frontline fights
        // when rich (>=12k) or urgent Lair bed-cap (>=3.5k), throttled to >=150t so combat micro is untouched!
        if (hasRealCombatImpl(cp)) {
            bool rearCdOk = (tactics->lastRearCombatBuildTick == 0u || tick < tactics->lastRearCombatBuildTick
                             || (tick - tactics->lastRearCombatBuildTick) >= 150u);
            if (!rearCdOk || (money < 12000 && !(roomTy == CRoom_typeId_unk_2 && money >= 3500))) {
                return false;
            }
        }
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart) return false;
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (mapW <= 8 || mapH <= 8) return false;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int hx = (int) heart->x;
        int hy = (int) heart->y;
        // v27.0 Live-Spectator Fix: Keep home rooms inside home base (r <= 18 from Heart, NEVER exposed in
        // the middle of the map like TortureRoom at (53,12) 28 tiles from Heart!).
        int homeRoomR = (roomTy == CRoom_typeId_Treasury) ? 24 : 18;
        int minX = std::max(2, hx - homeRoomR);
        int maxX = std::min(mapW - 2 - side, hx + homeRoomR);
        int minY = std::max(2, hy - homeRoomR);
        int maxY = std::min(mapH - 2 - side, hy + homeRoomR);

        HotPoint openFloorHot[16];
        int openFloorHotCnt = collectHotPoints(cp, openFloorHot, 16);
        int bestX = -1, bestY = -1;
        int bestScore = INT32_MIN;
        for (int y = minY; y <= maxY; ++y) {
            for (int x = minX; x <= maxX; ++x) {
                if (!isTileSafeForRearRoomBuild(cp, *tactics, x + side / 2, y + side / 2, tick, (int) roomTy,
                                                openFloorHot, openFloorHotCnt)) {
                    continue;
                }
                bool ok = true;
                for (int dy = 0; dy < side && ok; ++dy) {
                    for (int dx = 0; dx < side; ++dx) {
                        int tx = x + dx, ty = y + dy;
                        dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                        if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag
                            || (me->_roomIdFFF & 0x0FFFu) != 0
                            || me->sub_454110()
                            || me->arr6DA4A8_idx == kTerrainWater
                            || me->arr6DA4A8_idx == kTerrainLava
                            || me->arr6DA4A8_idx == kTerrainNeutralManaVault) {
                            ok = false;
                            break;
                        }
                        dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                        int pAndR = (int) myTag | ((int) roomTy << 16);
                        if (!isTerrainWalkableFloor(td)
                            || !cp->world->v_sub_509280(tx, ty, pAndR, (int) roomTy)) {
                            ok = false;
                            break;
                        }
                    }
                }
                if (!ok) continue;

                // v29.0 A16-4 + A16-14: For wall-bonus rooms (Library/Workshop/Torture/Prison/Training), allow a neat
                // 1-tile corner entrance (exits >= 1) and count fullAlcoveWalls (sides with >= 3 contiguous solid
                // wall tiles — DK2 v1.70 spawns +1 bookcase/workstation alcove per 3+ contiguous ReinforcedWall side!).
                int exits = 0;
                int neatAdj = 0;
                int solidWallSides = 0;
                int fullAlcoveWalls = 0;
                bool wallBonusOpen = isWallBonusRoom((int) roomTy);
                for (int s = 0; s < 4; ++s) {
                    int contig = 0, maxContig = 0;
                    for (int i = 0; i < side; ++i) {
                        int px = (s == 0 || s == 1) ? (x + i) : ((s == 2) ? (x - 1) : (x + side));
                        int py = (s == 0) ? (y - 1) : ((s == 1) ? (y + side) : (y + i));
                        dk2::MyMapElement *pme = cp->world->v_getMapElem(px, py);
                        if (!pme) { contig = 0; continue; }
                        dk2::MyTerrainDataObj *ptd = cp->world->v_f70_508DD0_getTerrainDataObj(pme->arr6DA4A8_idx);
                        if ((pme->_playerIdFFF & 0x0FFFu) == myTag && isTerrainWalkableFloor(ptd)) {
                            ++exits;
                            if ((pme->_roomIdFFF & 0x0FFFu) != 0) ++neatAdj;
                            contig = 0;
                        } else if (!isTerrainWalkableFloor(ptd)) {
                            ++neatAdj;
                            if (ptd && (ptd->_flags & 0x01) != 0) {
                                ++solidWallSides;
                                if (++contig > maxContig) maxContig = contig;
                            } else {
                                contig = 0;
                            }
                        } else {
                            contig = 0;
                        }
                    }
                    if (maxContig >= 3) ++fullAlcoveWalls;
                }
                if (exits < (wallBonusOpen ? 1 : 2)) continue;

                int cx = x + side / 2;
                int cy = y + side / 2;
                int dHeart = std::max(std::abs(cx - hx), std::abs(cy - hy));
                int sc = 400 - dHeart * 12 + neatAdj * 8 + ((dHeart >= 4 && dHeart <= 14) ? 50 : 0);
                if (wallBonusOpen) {
                    sc += solidWallSides * 28 + fullAlcoveWalls * 90;
                    if (exits > 2) sc -= (exits - 2) * 18;
                }
                // v28.0 Phase B (B2): Keep home Hatchery away from map edge/impenetrable rock so it can expand to 5x5!
                if (roomTy == CRoom_typeId_Hatchery) {
                    if (x >= 4 && y >= 4 && x + side <= mapW - 4 && y + side <= mapH - 4) {
                        sc += 90;
                    } else {
                        sc -= 140;
                    }
                    int rockRing = 0;
                    for (int ry = std::max(1, y - 2); ry <= std::min(mapH - 2, y + side + 1); ++ry) {
                        for (int rx = std::max(1, x - 2); rx <= std::min(mapW - 2, x + side + 1); ++rx) {
                            if (tactics && !isTileExplored(*tactics, rx, ry)) continue;
                            dk2::MyMapElement *rme = cp->world->v_getMapElem(rx, ry);
                            if (rme && (rme->arr6DA4A8_idx == kTerrainImpenetrableRock || rme->arr6DA4A8_idx == 30u)) {
                                ++rockRing;
                            }
                        }
                    }
                    sc -= rockRing * 18;
                }
                if (sc > bestScore) {
                    bestScore = sc;
                    bestX = x;
                    bestY = y;
                }
            }
        }
        if (bestX < 0) return false;

        int built = 0;
        for (int dy = 0; dy < side; ++dy) {
            for (int dx = 0; dx < side; ++dx) {
                if (cp->cplayer->fun_4C5B40((uint32_t) (bestX + dx), (uint32_t) (bestY + dy),
                                            roomTy, 0, 0)) {
                    ++built;
                }
            }
        }
        if (built <= 0) return false;
        if (hasRealCombatImpl(cp)) {
            tactics->lastRearCombatBuildTick = tick;
            ++tactics->rearCombatBuildCount;
        }

        uint8_t prevFails = tactics->roomBuildFailCount[roomTy];
        tactics->roomBuildFailCount[roomTy] = 0u;
        tactics->roomBuildCooldownUntil[roomTy] = 0u;
        tactics->consecutiveTask1Failures = 0;
        tactics->lastSelectedRoomType = 0u;
        cp->flags &= ~MCPF_NextRoomToBuildSet;
        invalidateTickCaches(cp);
        aiLog("[smart_ai] open-floor-room: player=%d tick=%u built %dx%d %s (%d/%d slabs) at (%d,%d) %s (fails=%u gold=%d)",
              (int) myTag, tick, side, side, friendlyRoomName((int) roomTy),
              built, neededSlabs, bestX, bestY, preDugMap ? "pre-dug-mp" : "dig-fallback",
              (unsigned) prevFails, cp->cplayer->money);
        return true;
    };

    // v22.0 + v25.0b (#9) Fair Open-Floor Room Builder: on truly pre-dug MP maps (Biervampir's MP Map Pack:
    // >=110 empty claimed floor tiles around Heart AND <=40 diggable dirt tiles) AND mined-out / island maps
    // where stock earth-carving fun_4FC690 fails, place rooms directly on claimed empty floor paying 100% gold!
    if (tactics && chosen->typeId < 32u) {
        bool preDugBase = false;
        if (dk2::Pos2us *hh = cp->cplayer->getDungeonHeartPosition()) {
            int mw = cp->world->v_getCMapWidth_508FA0();
            int mh = cp->world->v_getCMapHeight_508FB0();
            int emptyFloor = 0;
            int diggableEarth = 0;
            uint16_t myT = cp->cplayer->f0_tagId;
            for (int yy = std::max(2, (int) hh->y - 14); yy <= std::min(mh - 3, (int) hh->y + 14); ++yy) {
                for (int xx = std::max(2, (int) hh->x - 14); xx <= std::min(mw - 3, (int) hh->x + 14); ++xx) {
                    if (!isTileExplored(*tactics, xx, yy)) continue;
                    dk2::MyMapElement *me = cp->world->v_getMapElem(xx, yy);
                    if (!me) continue;
                    if (me->arr6DA4A8_idx == 2u) {
                        ++diggableEarth;
                        continue;
                    }
                    if ((me->_playerIdFFF & 0x0FFFu) != myT || (me->_roomIdFFF & 0x0FFFu) != 0) continue;
                    dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                    if (isTerrainWalkableFloor(td)) ++emptyFloor;
                }
            }
            preDugBase = (emptyFloor >= 110 && diggableEarth <= 40);
        }
        bool critRoom = (chosen->typeId == CRoom_typeId_unk_2 || chosen->typeId == CRoom_typeId_Hatchery
                         || chosen->typeId == CRoom_typeId_Library || chosen->typeId == CRoom_typeId_Treasury
                         || chosen->typeId == CRoom_typeId_CombatPit || chosen->typeId == CRoom_typeId_Workshop
                         || chosen->typeId == CRoom_typeId_Prison || chosen->typeId == CRoom_typeId_TortureRoom);
        bool lairHomelessNow = (chosen->typeId == CRoom_typeId_unk_2 && preInv.lair.capacity > 0
                                && preStats.combatCount + 1 > preInv.lair.capacity);
        bool digCarveStalled = preDugBase
                               || (tactics->roomBuildFailCount[chosen->typeId] >= 2u)
                               || (lairHomelessNow && tactics->roomBuildFailCount[chosen->typeId] >= 1u)
                               || (critRoom && tactics->consecutiveTask1Failures >= 2);
        if (digCarveStalled && tryBuildRoomOnOpenFloor(chosen->typeId, preDugBase)) {
            return true;
        }
    }

    if (firstDisabledIdx >= 0 && firstDisabledIdx < chosen->candidateIdx) {
        logRoomBuildBlocked(cp, (int) firstDisabledRoom, "selection");
    }

    cp->flags |= MCPF_NextRoomToBuildSet;
    cp->nextRoomToBuild = chosen->typeId;
    // v30.0 Wave E4b-3 (S7-03): Immediately sync defaultRoomSize to chosen->targetSlabs (min 16 for CombatPit!)
    // so Task 1 never launches with stale 9-slab defaultRoomSize from the previous room.
    cp->defaultRoomSize = (uint8_t) std::clamp(chosen->targetSlabs,
                                               (chosen->typeId == CRoom_typeId_CombatPit ? 16 : 9), 64);
    if (tactics) {
        tactics->lastSelectedRoomType = chosen->typeId;
        tactics->lastSelectedRoomCount = (uint8_t) std::min(255, countRoomsOfType(cp, (int) chosen->typeId));
        tactics->lastSelectedRoomTick = tick;
    }

    if (!tactics || shouldLogThrottled(tactics->roomPlanLogSet, tactics->lastRoomPlanLogTick, tick, 300u)) {
        aiLog("[smart_ai] smart-room-planning: player=%d tick=%u selected=%u(%s) pass=%d "
              "gold=%d minCost3x3=%d targetSlabs=%d",
              cp->cplayer->f0_tagId, tick, (unsigned) chosen->typeId,
              friendlyRoomName((int) chosen->typeId), chosenPass,
              money, chosen->minCost, chosen->targetSlabs);
        if (chosen->typeId == CRoom_typeId_Temple && preInv.temple.rooms >= 1) {
            aiLog("[smart_ai] smart-room-planning: player=%d tick=%u 2nd 3x3->5x5 Temple fallback selected (gold=%d minCost=%d) [e17-temple-fallback] [e20c-temple-3x3]",
                  cp->cplayer->f0_tagId, tick, money, chosen->minCost);
        }
    }
    if (tactics && aiTelemetrySnapshots()) {
        char chosenBuf[64];
        snprintf(chosenBuf, sizeof(chosenBuf), "%s(%d)",
                 friendlyRoomName((int) chosen->typeId), chosen->targetSlabs);
        char altsBuf[128] = "none";
        int altWritten = 0;
        for (int i = 0, added = 0; i < eligibleCount && added < 2; ++i) {
            if (&eligible[i] == chosen) continue;
            int n = snprintf(altsBuf + altWritten, sizeof(altsBuf) - (size_t) altWritten,
                             "%s%s(cost=%d)", added > 0 ? "," : "",
                             friendlyRoomName((int) eligible[i].typeId), eligible[i].minCost);
            if (n > 0) altWritten += std::min(n, (int) sizeof(altsBuf) - altWritten - 1);
            ++added;
        }
        char reasonBuf[96];
        snprintf(reasonBuf, sizeof(reasonBuf), "pass=%d gold=%d cost=%d", chosenPass, money, chosen->minCost);
        logAiDecision(cp, tactics, tick, "room-select", chosenBuf, altsBuf, reasonBuf);
    }
    return true;
}

void patch::smart_ai::prepareRoomBuildSize(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !smartRoomPlanning() || !cp || !cp->cplayer || !cp->world) return;
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    TunedPlayer *tuned = findTuned(cp);
    uint8_t baseDefaultSize = tuned ? tuned->defaultRoomSize : cp->defaultRoomSize;

    int roomType = 0;
    if ((cp->flags & MCPF_NextRoomToBuildSet) != 0
        && cp->nextRoomToBuild != 229u
        && (cp->nextRoomToBuild & 0x7F) != CRoom_typeId_Entrance) {
        roomType = (int) (cp->nextRoomToBuild & 0x7F);
    }

    uint8_t desired = (uint8_t) computeAdaptiveRoomSize(cp, tactics, roomType, baseDefaultSize);
    uint8_t previous = cp->defaultRoomSize;
    cp->defaultRoomSize = desired;

    if (tactics && (tactics->lastPlannedSize != desired || tactics->lastPlannedRoomType != (uint8_t) roomType)) {
        uint32_t tick = cp->world->getGameTick();
        if (shouldLogThrottled(tactics->roomSizeLogSet, tactics->lastRoomSizeLogTick, tick, 120u)) {
            tactics->lastPlannedSize = desired;
            tactics->lastPlannedRoomType = (uint8_t) roomType;
            aiLog("[smart_ai] room-size: player=%d tick=%u room=%d(%s) gold=%d size %u->%u task1Fails=%d",
                  cp->cplayer->f0_tagId, tick, roomType,
                  roomType > 0 ? friendlyRoomName(roomType) : "any",
                  cp->cplayer->money, (unsigned) previous, (unsigned) desired,
                  tactics->consecutiveTask1Failures);
        }
    }
}

void patch::smart_ai::noteRoomTaskTransition(dk2::MyComputerPlayer *cp, int prevTask, int newTask) {
    if (!enabled() || !smartRoomPlanning() || !cp) return;
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return;

    int rt = (cp->currentRoomToBuild == 0xE5u) ? 0 : (int) (cp->currentRoomToBuild & 0x7Fu);
    if ((rt == 0 || rt >= 32) && (cp->flags & MCPF_NextRoomToBuildSet) != 0) {
        rt = (int) (cp->nextRoomToBuild & 0x7Fu);
    }

    if (prevTask == 1 && newTask == 0) {
        if (tactics->consecutiveTask1Failures < 10) {
            ++tactics->consecutiveTask1Failures;
        }
        if (smartDoctrinePlanner() && rt > 0 && rt < 32 && cp->world) {
            if (tactics->roomBuildFailCount[rt] < 250u) {
                ++tactics->roomBuildFailCount[rt];
            }
            if (tactics->roomBuildFailCount[rt] >= 2) {
                tactics->roomBuildCooldownUntil[rt] = cp->world->getGameTick() + 450u;
            }
        }
    } else if (newTask == 2 || newTask == 3) {
        tactics->consecutiveTask1Failures = 0;
        if (rt > 0 && rt < 32 && cp->cplayer) {
            dk2::CRoom *chkR = nullptr;
            if (cp->cplayer->findRoomOfType((char) rt, &chkR) != 0) {
                tactics->roomBuildFailCount[rt] = 0;
                tactics->roomBuildCooldownUntil[rt] = 0;
            }
        }
    }
}

// ============================================================================
// v27.0 Esports Parallel Room Builder (100% fair native actions!)
// Bypasses stock DK2 MyComputerPlayer's 1-room-at-a-time bottleneck:
// while Task 1-3 is busy digging/claiming Room #1, when gold >= 18,000g we
// simultaneously carve & build Room #2 (Prison / TortureRoom / Training /
// CombatPit / Library / Workshop / Graveyard / Temple) using standard dig
// (actionKind=40) + Imp drops + fun_4C5B40 room placement!
// ============================================================================
char patch::smart_ai::tickParallelRoomBuilder(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartRoomPlanning() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;
    if (tactics->situation.heartInDanger) return tendancySpeedLeft;
    uint32_t tick = cp->world->getGameTick();
    bool inDistantCombat = hasRealCombatImpl(cp);
    bool rearCombatCdOk = (tactics->lastRearCombatBuildTick == 0u || tick < tactics->lastRearCombatBuildTick
                           || (tick - tactics->lastRearCombatBuildTick) >= 150u);
    // Allow Phase 1 (stamping an already-dug rear room), urgent TortureRoom (when live prisoners wait in
    // Prison & gold >= 10,000g!), AND v28.0 Phase A (A5) distant-combat rear building (>= 12,000g, 150t CD)!
    bool urgentPrisonerTorture = false;
    if (inDistantCombat && tactics->parallelRoomType == 0u && cp->cplayer->money >= 10000) {
        RoomInventory tqInv;
        collectRoomInventory(cp, tqInv);
        urgentPrisonerTorture = (tqInv.prison.used >= 1 && tqInv.torture.rooms == 0
                                 && cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) == 3
                                 && !isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom));
    }
    bool allowRichRearCombatBuild = (inDistantCombat && cp->cplayer->money >= 12000 && rearCombatCdOk);
    if (inDistantCombat && tactics->parallelRoomType == 0u && !urgentPrisonerTorture && !allowRichRearCombatBuild) {
        return tendancySpeedLeft;
    }

    if (tactics->lastParallelBuildTick != 0u && tick >= tactics->lastParallelBuildTick
        && (tick - tactics->lastParallelBuildTick) < 45u) {
        return tendancySpeedLeft;
    }
    tactics->lastParallelBuildTick = tick;

    uint16_t myTag = cp->cplayer->f0_tagId;
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    if (mapW <= 8 || mapH <= 8) return tendancySpeedLeft;

    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return tendancySpeedLeft;

    auto dropSpareImpsNear = [&](int targetX, int targetY, int maxDrops) -> int {
        int dropped = 0;
        for (int pass = 0; pass < maxDrops && tendancySpeedLeft > 0; ++pass) {
            dk2::CCreature *bestImp = nullptr;
            int bestDistSq = INT32_MAX;
            int nearbyImps = 0;
            for (dk2::CCreature *ic : safeOwnedCreatures(cp->cplayer)) {
                if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || !ic->_belongsTo((int16_t) myTag)) continue;
                if (ic->isInBattleFlag != 0 || ic->draggingId != 0 || ic->carryingId != 0) continue;
                if (cp->cplayer->hasThingInHand(ic->f0_tagId)) continue;
                if ((ic->stateFlags & 0x00200001u) != 0
                    || isUnconsciousBody(ic) || ic->cstate.currentStateId == 0x4C
                    || ic->cstate.currentStateId == 51 || ic->cstate.currentStateId == 52) continue;
                if (creatureHealthPercent(ic) < 55) continue;
                int ix = (int) (ic->f16_pos.x >> 12);
                int iy = (int) (ic->f16_pos.y >> 12);
                int dSq = (ix - targetX) * (ix - targetX) + (iy - targetY) * (iy - targetY);
                if (dSq <= 4 * 4) {
                    ++nearbyImps;
                    continue;
                }
                if (dSq < bestDistSq) {
                    bestDistSq = dSq;
                    bestImp = ic;
                }
            }
            if (nearbyImps >= 2 || !bestImp) break;
            uint16_t dx = 0, dy = 0;
            if (findValidDropTileAroundPoint(cp->world, myTag, bestImp,
                                             (uint16_t) targetX, (uint16_t) targetY, 3, dx, dy)
                && safeMoveCreatureToTile(cp, bestImp, dx, dy, "parallel-room-imp")) {
                rememberImpMove(*tactics, bestImp->f0_tagId, tick, true, 90);
                ++dropped;
                --tendancySpeedLeft;
            } else {
                break;
            }
        }
        return dropped;
    };

    // ------------------------------------------------------------------------
    // PHASE 1: Complete or continue an active parallel room cavity
    // ------------------------------------------------------------------------
    if (tactics->parallelRoomType != 0u) {
        uint8_t rty = tactics->parallelRoomType;
        int side = (int) tactics->parallelRoomSide;
        int x0 = (int) tactics->parallelRoomX0;
        int y0 = (int) tactics->parallelRoomY0;
        dk2::CRoom *dupChk = nullptr;
        bool timedOut = (tick >= tactics->parallelRoomStartTick && (tick - tactics->parallelRoomStartTick) > 1200u);
        // Audit Fix (2.1) + v29.0 A5-3 (#2): An existing external room of type rty is ONLY a duplicate if it
        // passes the EXACT SAME functionality check `isF` as Phase 2 (stops infinite dig -> 45t cancel loops!).
        bool hasExternalDup = false;
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *exR) {
            if (hasExternalDup || !exR || exR->destroyed || exR->beingDeleted || exR->typeId != rty) return;
            int dcx = (int) exR->centrePos.x, dcy = (int) exR->centrePos.y;
            bool insideOurBox = (dcx >= x0 - 1 && dcx <= x0 + side && dcy >= y0 - 1 && dcy <= y0 + side);
            if (insideOurBox) return;
            // v30.0 Wave E15-P1-8 (BUG-S7-02): Exact 1-to-1 sync of Phase 1 `isF` with Phase 2 (L6262: CombatPit>=12, Temple>=4)!
            bool isF = isRoomRequiring3x3Core((int) rty)
                       ? ((exR->functional != 0 && exR->size >= (rty == CRoom_typeId_CombatPit ? 12u : 9u))
                          || (rty == CRoom_typeId_Temple && exR->size >= 4u))
                       : (exR->size >= (rty == CRoom_typeId_Treasury ? 1u : 4u) || exR->totalCapacity > 0u);
            if (isF) hasExternalDup = true;
        });
        // v29.0 A6-3: Safely untag ONLY taskList[1] (regular earth, NEVER Gold/Gems or vanilla Task 1!)
        // on BOTH cancellation paths (L5077 invalid/timedOut AND L5137 blockedOther/stalledNoProgress)!
        auto untagParallelRoomDigTasksList1 = [&](int bx0, int by0, int bSide) {
            if (!cp->cplayer->taskStack || bSide < 3 || bSide > 5
                || bx0 < 2 || by0 < 2 || bx0 + bSide > mapW - 2 || by0 + bSide > mapH - 2) {
                return;
            }
            int vTask = getTask(cp);
            int vX0 = 9999, vY0 = 9999, vX1 = -1, vY1 = -1;
            if (vTask >= 1 && vTask <= 3 && cp->digRoomAtX > 0 && cp->digRoomAtY > 0) {
                int ddx = (cp->digDX < 0) ? -1 : 1;
                int ddy = (cp->digDY < 0) ? -1 : 1;
                int mx = std::clamp((int) std::abs((int) cp->maxX), 3, 6);
                int my = std::clamp((int) std::abs((int) cp->maxY), 3, 6);
                int vxEnd = (int) cp->digRoomAtX + ddx * (mx - 1);
                int vyEnd = (int) cp->digRoomAtY + ddy * (my - 1);
                vX0 = std::min((int) cp->digRoomAtX, vxEnd);
                vY0 = std::min((int) cp->digRoomAtY, vyEnd);
                vX1 = std::max((int) cp->digRoomAtX, vxEnd);
                vY1 = std::max((int) cp->digRoomAtY, vyEnd);
            }
            std::vector<std::pair<int, int>> toUntag;
            toUntag.reserve(25);
            dk2::MyTask task{};
            if (cp->cplayer->taskStack->numberInTaskList[1] > 0
                && cp->cplayer->taskStack->getTaskByListHeadIdx(1u, (char *) &task)) {
                int guard = 0;
                do {
                    int tx = (int) task.positionX;
                    int ty = (int) task.positionY;
                    if (tx >= bx0 && tx < bx0 + bSide && ty >= by0 && ty < by0 + bSide) {
                        bool insideVanilla = (tx >= vX0 && tx <= vX1 && ty >= vY0 && ty <= vY1);
                        dk2::MyMapElement *meU = cp->world->v_getMapElem(tx, ty);
                        if (!insideVanilla && meU
                            && meU->arr6DA4A8_idx != kTerrainGold
                            && meU->arr6DA4A8_idx != kTerrainGems) {
                            toUntag.emplace_back(tx, ty);
                        }
                    }
                } while (++guard < 128 && cp->cplayer->taskStack->getTaskByIdx(task.id, &task));
            }
            for (const auto &pt : toUntag) {
                uint32_t packed = ((uint32_t) (uint16_t) pt.second << 16) | (uint16_t) pt.first;
                dk2::GameAction act{};
                act.actionKind = 41;  // Untag tile
                act.playerTagId = myTag;
                act.data1 = packed;
                act.data2 = packed;
                cp->world->callActionHandler(&act);
            }
        };
        bool invalid = (side < 3 || side > 5 || x0 < 2 || y0 < 2 || x0 + side > mapW - 2 || y0 + side > mapH - 2
                        || cp->cplayer->fun_4BAB20(rty) != 3 || isRoomBuildDisabled(cp, rty)
                        || hasExternalDup);
        if (invalid || timedOut) {
            if (!hasExternalDup) untagParallelRoomDigTasksList1(x0, y0, side);
            tactics->parallelRoomType = 0u;
            return tendancySpeedLeft;
        }

        int readyOwnFloor = 0;
        int alreadyOwnRoomSlabs = 0;
        int diggableEarth = 0;
        int unknownPending = 0;
        int blockedOther = 0;
        int totalTiles = side * side;
        int pAndR = (int) myTag | ((int) rty << 16);
        int p1VisW = 0, p1VisH = 0;
        const std::vector<uint8_t> &p1VisGrid = getFairVisibilityGrid(cp, *tactics, 2, 3, p1VisW, p1VisH);
        for (int dy = 0; dy < side; ++dy) {
            for (int dx = 0; dx < side; ++dx) {
                int tx = x0 + dx, ty = y0 + dy;
                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                if (!me) { ++blockedOther; continue; }
                // Audit Fix (#3): Never X-ray still-fogged tiles inside Phase 1! Keep them as unknownPending
                // until Imps actually dig up to them and reveal rock/lava/room fairly on visGrid!
                bool tileKnown1 = isTileExplored(*tactics, tx, ty)
                                  || isGridCellVisible(p1VisGrid, p1VisW, p1VisH, tx, ty);
                if (!tileKnown1) {
                    ++unknownPending;
                    continue;
                }
                uint16_t rIdHere = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                if (rIdHere != 0u && isValidRoomTag(rIdHere)) {
                    const dk2::CRoom *rmHere = (const dk2::CRoom *) dk2::sceneObjects[rIdHere];
                    if (rmHere && !rmHere->destroyed && !rmHere->beingDeleted
                        && rmHere->playerId == myTag && rmHere->typeId == rty) {
                        ++alreadyOwnRoomSlabs;
                        continue;
                    }
                    ++blockedOther;
                    continue;
                }
                dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                if ((me->_playerIdFFF & 0x0FFFu) == myTag && rIdHere == 0u
                    && !me->sub_454110() && isTerrainWalkableFloor(td)
                    && cp->world->v_sub_509280(tx, ty, pAndR, (int) rty)) {
                    ++readyOwnFloor;
                } else if (isTileDiggableForPlayer(cp->world, myTag, tx, ty, mapW, mapH, true)) {
                    ++diggableEarth;
                } else if (rIdHere == 0u && isTerrainWalkableFloor(td)
                           && ((me->_playerIdFFF & 0x0FFFu) == 0u
                               || (me->_playerIdFFF & 0x0FFFu) == dk2::g_neutralPlayerId
                               || (me->_playerIdFFF & 0x0FFFu) == myTag)) {
                    // Unclaimed newly-dug floor (g_neutralPlayerId!) or temporarily occupied own floor — keep cavity!
                } else {
                    ++blockedOther;
                }
            }
        }
        (void) unknownPending;
        // v29.0 Stage 1 (#45) + A14-8: Honest 600t no-progress abort, or 900t when >= 40% cavity is already dug!
        uint32_t stallLimit = ((readyOwnFloor + alreadyOwnRoomSlabs) * 100 >= totalTiles * 40) ? 900u : 600u;
        bool stalledNoProgress = (tick >= tactics->parallelRoomStartTick
                                  && (tick - tactics->parallelRoomStartTick) >= stallLimit
                                  && readyOwnFloor == 0 && alreadyOwnRoomSlabs == 0);
        if (blockedOther > 0 || alreadyOwnRoomSlabs >= totalTiles || stalledNoProgress) {
            if (alreadyOwnRoomSlabs < totalTiles) {
                untagParallelRoomDigTasksList1(x0, y0, side);
            }
            tactics->parallelRoomType = 0u;
            return tendancySpeedLeft;
        }
        int slabCost = roomSlabCost(cp->world, (int) rty);
        // v29.0 Stage 1 (#45): "Reserve-Full, Stamp-3x3 First, Batch-Expand"!
        // Check if the inner 3x3 core [x0..x0+2, y0..y0+2] is ready even while outer 4x4/5x5 rows are still digging!
        int coreReadyOwnFloor = 0;
        int coreAlreadyOwnSlabs = 0;
        if (side > 3 && alreadyOwnRoomSlabs < 9) {
            for (int dy = 0; dy < 3; ++dy) {
                for (int dx = 0; dx < 3; ++dx) {
                    int tx = x0 + dx, ty = y0 + dy;
                    dk2::MyMapElement *cme = cp->world->v_getMapElem(tx, ty);
                    if (!cme) continue;
                    uint16_t crId = (uint16_t) (cme->_roomIdFFF & 0x0FFFu);
                    if (crId != 0u && isValidRoomTag(crId)) {
                        const dk2::CRoom *crm = (const dk2::CRoom *) dk2::sceneObjects[crId];
                        if (crm && !crm->destroyed && !crm->beingDeleted && crm->playerId == myTag && crm->typeId == rty) {
                            ++coreAlreadyOwnSlabs;
                        }
                    } else if ((cme->_playerIdFFF & 0x0FFFu) == myTag && crId == 0u && !cme->sub_454110()
                               && isTerrainWalkableFloor(cp->world->v_f70_508DD0_getTerrainDataObj(cme->arr6DA4A8_idx))
                               && cp->world->v_sub_509280(tx, ty, pAndR, (int) rty)) {
                        ++coreReadyOwnFloor;
                    }
                }
            }
        }
        int core4ReadyOwnFloor = 0;
        int core4AlreadyOwnSlabs = 0;
        if (rty == CRoom_typeId_CombatPit && side >= 5 && alreadyOwnRoomSlabs < 16) {
            for (int dy = 0; dy < 4; ++dy) {
                for (int dx = 0; dx < 4; ++dx) {
                    int tx = x0 + dx, ty = y0 + dy;
                    dk2::MyMapElement *cme = cp->world->v_getMapElem(tx, ty);
                    if (!cme) continue;
                    uint16_t crId = (uint16_t) (cme->_roomIdFFF & 0x0FFFu);
                    if (crId != 0u && isValidRoomTag(crId)) {
                        const dk2::CRoom *crm = (const dk2::CRoom *) dk2::sceneObjects[crId];
                        if (crm && !crm->destroyed && !crm->beingDeleted && crm->playerId == myTag && crm->typeId == rty) {
                            ++core4AlreadyOwnSlabs;
                        }
                    } else if ((cme->_playerIdFFF & 0x0FFFu) == myTag && crId == 0u && !cme->sub_454110()
                               && isTerrainWalkableFloor(cp->world->v_f70_508DD0_getTerrainDataObj(cme->arr6DA4A8_idx))
                               && cp->world->v_sub_509280(tx, ty, pAndR, (int) rty)) {
                        ++core4ReadyOwnFloor;
                    }
                }
            }
        }
        bool fullReady = (readyOwnFloor + alreadyOwnRoomSlabs == totalTiles && readyOwnFloor > 0);
        // v29.0 A15++ + A16-67 + A16-21 (P0 Bottleneck Fix):
        //  - NEVER stamp a 3x3 core for CombatPit (3x3 cannot spar!),
        //  - ALWAYS allow stamping a fully functional 4x4 core (16 slabs = 12k!) inside a Reserve-Full 5x5 CombatPit
        //    when outer row is still digging OR gold < full 5x5 (18.75k + buffer), then hand 5x5 over to expansionReserves[]!
        //  - Same for Reserve-Full 5x5 Temple (stamp 3x3 at 27k, expand to 5x5).
        bool pitCore4x4Ready = (rty == CRoom_typeId_CombatPit && side >= 5
                                && core4ReadyOwnFloor + core4AlreadyOwnSlabs == 16 && core4ReadyOwnFloor > 0
                                && (!fullReady
                                    || cp->cplayer->money < slabCost * readyOwnFloor + tactics->paydayProtectedBuffer + 500));
        bool templeCoreFirst = (rty == CRoom_typeId_Temple && side > 3
                                && cp->cplayer->money < slabCost * totalTiles + 3000
                                && coreReadyOwnFloor + coreAlreadyOwnSlabs == 9 && coreReadyOwnFloor > 0);
        bool core3x3Ready = templeCoreFirst
                            || (!fullReady && side > 3 && rty != CRoom_typeId_CombatPit
                                && coreReadyOwnFloor + coreAlreadyOwnSlabs == 9 && coreReadyOwnFloor > 0);
        if (fullReady || pitCore4x4Ready || core3x3Ready) {
            RoomInventory pInv;
            collectRoomInventory(cp, pInv);
            bool pitGoodEnough = (pInv.combatPit.slabs >= 16);
            bool hasVipPrisP1 = (rty == CRoom_typeId_TortureRoom && pInv.prison.used > 0 && pInv.torture.rooms == 0);
            bool crusaderEarlyP1 = (tactics->archetype == PlayerTactics::KeeperArchetype::HeroCrusader
                                    && pInv.combatPit.slabs >= 16
                                    && (rty == CRoom_typeId_Prison || rty == CRoom_typeId_TortureRoom));
            bool pitNeededFirst = (!hasVipPrisP1 && !crusaderEarlyP1
                                   && rty != CRoom_typeId_Library && rty != CRoom_typeId_CombatPit
                                   && rty != CRoom_typeId_Hatchery && rty != CRoom_typeId_unk_2
                                   && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                                   && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit)
                                   && !pitGoodEnough
                                   && !tactics->pitExpandBlocked
                                   && tactics->roomBuildFailCount[CRoom_typeId_CombatPit] < 2);
            uint8_t curRt1Pre = (uint8_t) (cp->currentRoomToBuild & 0x7Fu);
            int room1ResPre = (getTask(cp) >= 1 && getTask(cp) <= 3 && curRt1Pre > 0 && curRt1Pre < 32 && curRt1Pre != rty)
                              ? (roomSlabCost(cp->world, (int) curRt1Pre) * 9) : 0;
            bool richPitEarlyOk = (rty == CRoom_typeId_CombatPit
                                   && cp->cplayer->money >= 18000 + room1ResPre + tactics->paydayProtectedBuffer);
            bool libNeededFirst = (rty != CRoom_typeId_Library && rty != CRoom_typeId_unk_2
                                   && !richPitEarlyOk
                                   && !hasLibraryOrUnavailable(cp, pInv));
            if (pitNeededFirst || libNeededFirst) {
                return tendancySpeedLeft;
            }
            uint8_t curRt1 = (uint8_t) (cp->currentRoomToBuild & 0x7Fu);
            bool isFirstPitUrgent = (rty == CRoom_typeId_CombatPit && pInv.combatPit.rooms == 0);
            int room1ReserveNow = (!isFirstPitUrgent && getTask(cp) >= 1 && getTask(cp) <= 3
                                   && curRt1 > 0 && curRt1 < 32 && curRt1 != rty)
                                  ? (roomSlabCost(cp->world, (int) curRt1) * 9) : 0;
            int stampSide = pitCore4x4Ready ? 4 : (core3x3Ready ? 3 : side);
            int stampSlabs = pitCore4x4Ready ? core4ReadyOwnFloor : (core3x3Ready ? coreReadyOwnFloor : readyOwnFloor);
            int fullCost = slabCost * stampSlabs;
            int effPayBuf = (isFirstPitUrgent && (tactics->ticksToPayday <= 0 || tactics->ticksToPayday > 300))
                            ? std::min(tactics->paydayProtectedBuffer, 1500)
                            : tactics->paydayProtectedBuffer;
            int neededGold = fullCost + room1ReserveNow + effPayBuf + 500;
            if (cp->cplayer->money >= neededGold) {
                int built = 0;
                int alreadyRoomSlabs = 0;
                for (int dy = 0; dy < stampSide; ++dy) {
                    for (int dx = 0; dx < stampSide; ++dx) {
                        int tx = x0 + dx, ty = y0 + dy;
                        dk2::MyMapElement *sme = cp->world->v_getMapElem(tx, ty);
                        if (sme && (sme->_roomIdFFF & 0x0FFFu) != 0) {
                            ++alreadyRoomSlabs;
                            continue;
                        }
                        if (cp->cplayer->fun_4C5B40((uint32_t) tx, (uint32_t) ty, (int) rty, 0, 0)) {
                            ++built;
                            ++alreadyRoomSlabs;
                        }
                    }
                }
                if (built > 0) {
                    invalidateTickCaches(cp);
                    tactics->roomBuildFailCount[rty] = 0;
                    tactics->roomBuildCooldownUntil[rty] = 0;
                    if (inDistantCombat) {
                        tactics->lastRearCombatBuildTick = tick;
                        ++tactics->rearCombatBuildCount;
                    }
                    // Register directional full footprint in expansionReserves[] when stamping 3x3/4x4 core of 4x4/5x5!
                    if ((core3x3Ready || pitCore4x4Ready)
                        && (rty == CRoom_typeId_Library || rty == CRoom_typeId_CombatPit || rty == CRoom_typeId_Temple)) {
                        dk2::MyMapElement *rme = cp->world->v_getMapElem(x0, y0);
                        uint16_t newRTag = rme ? (uint16_t) (rme->_roomIdFFF & 0x0FFFu) : 0u;
                        if (newRTag != 0u) {
                            int slotIdx = -1;
                            for (int s = 0; s < 4; ++s) {
                                if (tactics->expansionReserves[s].roomTag == newRTag || tactics->expansionReserves[s].roomTag == 0u) {
                                    slotIdx = s;
                                    break;
                                }
                            }
                            if (slotIdx >= 0) {
                                tactics->expansionReserves[slotIdx] = {newRTag, rty, (int16_t) x0, (int16_t) y0,
                                                                       (int8_t) side, (int8_t) side, tick};
                            }
                        }
                    }
                    aiLog("[smart_ai] parallel-room-build: player=%d tick=%u BUILT %dx%d %s (%d/%d slabs%s) at (%d,%d) gold=%d",
                          (int) myTag, tick, stampSide, stampSide, friendlyRoomName((int) rty),
                          alreadyRoomSlabs, totalTiles,
                          pitCore4x4Ready ? " core4x4-first" : (core3x3Ready ? " core3x3-first" : ""),
                          x0, y0, cp->cplayer->money);
                    --tendancySpeedLeft;
                }
                if ((pitCore4x4Ready && alreadyRoomSlabs >= 16) || (core3x3Ready && alreadyRoomSlabs >= 9)) {
                    // Functional 4x4/3x3 core stamped -> hand over reserved full footprint cleanly to Batch-Expand!
                    tactics->parallelRoomType = 0u;
                } else if (alreadyRoomSlabs >= totalTiles || (built == 0 && alreadyRoomSlabs == 0)) {
                    tactics->parallelRoomType = 0u;
                }
            }
            return tendancySpeedLeft;
        }
        // Still digging/claiming: ensure all remaining explored earth tiles stay tagged and 1 Imp is working nearby
        for (int dy = 0; dy < side; ++dy) {
            for (int dx = 0; dx < side; ++dx) {
                int tx = x0 + dx, ty = y0 + dy;
                if (!isTileExplored(*tactics, tx, ty)) continue;
                if (isTileDiggableForPlayer(cp->world, myTag, tx, ty, mapW, mapH, true)
                    && !hasTileDigTask(cp->cplayer, tx, ty)
                    && cp->cplayer->taskStack && cp->cplayer->taskStack->numberOfFreeTasks > 20u) {
                    uint32_t packed = ((uint32_t) (uint16_t) ty << 16) | (uint16_t) tx;
                    dk2::GameAction act{};
                    act.data1 = packed; act.data2 = packed; act.actionKind = 40; act.playerTagId = myTag;
                    cp->world->callActionHandler(&act);
                }
            }
        }
        // v28.0 Phase D (D3): NEVER pull Imps away from 0xD8 rescue/hauling during active combat!
        if (!inDistantCombat) {
            dropSpareImpsNear(x0 + side / 2, y0 + side / 2, 1);
        }
        return tendancySpeedLeft;
    }

    // ------------------------------------------------------------------------
    // PHASE 2: Pre-dig the next room cavity in parallel whenever Imps have spare digging capacity!
    // Keeps Imps busy proportional to impCount without spending gold out of priority order!
    // ------------------------------------------------------------------------
    int money = cp->cplayer->money;
    int impCount = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
    int activeDigGold = cp->cplayer->taskStack
                        ? ((int) cp->cplayer->taskStack->numberInTaskList[1] + (int) cp->cplayer->taskStack->numberInTaskList[2])
                        : 0;
    bool impsHaveSpareDig = (impCount >= 5 && activeDigGold < impCount);
    RoomInventory inv;
    collectRoomInventory(cp, inv);
    uint8_t curBuildRt = (uint8_t) (cp->currentRoomToBuild & 0x7Fu);
    uint8_t nextBuildRt = ((cp->flags & MCPF_NextRoomToBuildSet) != 0) ? (uint8_t) (cp->nextRoomToBuild & 0x7Fu) : 0u;
    // v29.0 Stage 1 (#44 + #36) + A16-82 (Clean Portal Opening: Library -> [CombatPit 4x4] -> Lair + Hatchery):
    // Build Library FIRST (5.4k) before Lair so 1st Portal spawn is 100% Warlock (0 Goblin/Firefly waste!),
    // then CombatPit (4x4 = 12k) before Lair when rich (>=11k, tick<700), with hard safety fallback to Lair+Hatchery
    // at tick>=700 or money<11k so 1st Warlock NEVER gets angry without bed/food!
    bool hasLibReady = hasLibraryOrUnavailable(cp, inv);
    bool pitAvailPar = (cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                        && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit));
    bool wantPitBeforeLair = (hasLibReady && inv.combatPit.rooms == 0 && pitAvailPar
                              && tick < 700u && (money >= 11000 || curBuildRt == CRoom_typeId_CombatPit));
    bool openParallelLib = (!hasLibReady && curBuildRt != CRoom_typeId_Library
                            && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3
                            && !isRoomBuildDisabled(cp, CRoom_typeId_Library)
                            && money >= 5400);
    bool openParallelPit = (wantPitBeforeLair && curBuildRt != CRoom_typeId_CombatPit && money >= 11000);
    bool openParallelLair = (inv.lair.functionalRooms == 0 && curBuildRt != CRoom_typeId_unk_2 && money >= 2700
                             && (hasLibReady || tick >= 450u) && !wantPitBeforeLair);
    bool openParallelHatch = (hasLibReady && inv.hatchery.functionalRooms == 0 && !wantPitBeforeLair
                              && (curBuildRt == CRoom_typeId_unk_2 || inv.lair.functionalRooms > 0) && money >= 2700);
    bool openParallelCore = openParallelLib || openParallelPit || openParallelLair || openParallelHatch;
    if (!openParallelCore) {
        if (money < 6000 && !impsHaveSpareDig) return tendancySpeedLeft;
        if (money < 4000) return tendancySpeedLeft;
    }
    bool paydayTight = (smartMacroStrategy() && tactics->paydayTight)
                       || (smartProactiveStrategy() && tactics->proactiveCashTight);
    if (paydayTight && money < 12000 && !openParallelLib && !openParallelPit) return tendancySpeedLeft;

    if (!openParallelCore && (inv.lair.functionalRooms == 0 || inv.hatchery.functionalRooms == 0)) return tendancySpeedLeft;

    bool vipPrisonerNeedsTorture = (inv.prison.used > 0 && inv.torture.rooms == 0
                                    && cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) == 3
                                    && !isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom));
    bool heroCrusaderOrder = (tactics->archetype == PlayerTactics::KeeperArchetype::HeroCrusader);
    bool darkTemplarOrder = (tactics->archetype == PlayerTactics::KeeperArchetype::DarkTemplar);
    const uint8_t kParallelOrder[] = {
        CRoom_typeId_Library,      // v29.0 A16-82: #1 before Lair -> 100% Warlock 1st spawn!
        CRoom_typeId_CombatPit,    // v29.0 A16-82: #2 before Lair when rich (>=11k, tick<700) -> Black Knight!
        CRoom_typeId_unk_2,        // parallel starter Lair
        CRoom_typeId_Hatchery,     // parallel starter Hatchery
        (vipPrisonerNeedsTorture) ? (uint8_t) CRoom_typeId_TortureRoom
            : (heroCrusaderOrder ? (uint8_t) CRoom_typeId_Prison : (uint8_t) CRoom_typeId_Workshop),
        (vipPrisonerNeedsTorture) ? (uint8_t) CRoom_typeId_Workshop
            : (heroCrusaderOrder ? (uint8_t) CRoom_typeId_TortureRoom
               : (darkTemplarOrder ? (uint8_t) CRoom_typeId_Temple : (uint8_t) CRoom_typeId_TortureRoom)),
        CRoom_typeId_TortureRoom,
        CRoom_typeId_Prison,
        CRoom_typeId_Temple,
        CRoom_typeId_unk_7         // Training Room (strictly fallback when CombatPit is disabled on map!)
    };
    uint8_t chosenRt = 0;
    int chosenSide = 3;
    for (uint8_t rt : kParallelOrder) {
        if (rt == curBuildRt || rt == nextBuildRt) continue;
        if (cp->cplayer->fun_4BAB20(rt) != 3 || isRoomBuildDisabled(cp, rt)) continue;
        if (tactics->roomBuildCooldownUntil[rt] > tick) continue;
        // Skip only if a functional room of this type already exists (or a repairable >=4-slab Temple!)
        int funcOfRt = 0;
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *exR) {
            if (!exR || exR->destroyed || exR->beingDeleted || exR->typeId != rt) return;
            bool isF = isRoomRequiring3x3Core((int) rt)
                       ? ((exR->functional != 0 && exR->size >= (rt == CRoom_typeId_CombatPit ? 12u : 9u))
                          || (rt == CRoom_typeId_Temple && exR->size >= 4u))
                       : (exR->size >= (rt == CRoom_typeId_Treasury ? 1u : 4u) || exR->totalCapacity > 0u);
            if (isF) ++funcOfRt;
        });
        if (funcOfRt > 0) continue;
        if (rt == CRoom_typeId_unk_2 && !openParallelLair) continue;
        if (rt == CRoom_typeId_Hatchery && !openParallelHatch) continue;
        if (rt != CRoom_typeId_Library && rt != CRoom_typeId_unk_2
            && !hasLibReady && curBuildRt != CRoom_typeId_Library) continue;
        if (rt == CRoom_typeId_Prison) {
            if (!isPrisonWantedNow(cp, *tactics, inv, money)) continue;
            if (money < roomSlabCost(cp->world, (int) rt) * 16 && !impsHaveSpareDig) continue;
        }
        if (rt == CRoom_typeId_TortureRoom && shouldDeferNonHeroTorture(tactics, inv, money)) {
            if (tactics->lastE12NonHeroTortDeferLogTick == 0u || tick < tactics->lastE12NonHeroTortDeferLogTick
                || (tick - tactics->lastE12NonHeroTortDeferLogTick) >= 600u) {
                tactics->lastE12NonHeroTortDeferLogTick = tick;
                aiLog("[smart_ai] [e12-nonhero-tort-defer] player=%d tick=%u src=parallel gold=%d paydayTight=%d",
                      (int) myTag, tick, money, (int) tactics->paydayTight);
            }
            continue;
        }
        if (rt == CRoom_typeId_Temple) {
            int templeGoldGate = 27000 + std::min(tactics->totalArmyWage, 5000);
            if (!hasCoreRoomsBeforeTemple(cp, inv) || paydayTight || money < templeGoldGate) continue;
            if (tactics->safeEcoDeficitMode && !(darkTemplarOrder && money >= templeGoldGate)) continue;
        }
        if (rt == CRoom_typeId_unk_7 && !isTrainingRoomWantedNow(cp, *tactics, inv, money)) continue;

        // v29.0 Stage 1 (#45) + A16-67: Reserve-Full 5x5 for CombatPit, Hatchery AND Temple (stamps 3x3 at 27k
        // and reserves full 5x5 footprint in expansionReserves[] so Temple cleanly grows to 25 slabs -> 2x Dark Angel!).
        int side = (rt == CRoom_typeId_CombatPit || rt == CRoom_typeId_Hatchery || rt == CRoom_typeId_Temple) ? 5
                   : ((rt == CRoom_typeId_Library || rt == CRoom_typeId_unk_2
                       || rt == CRoom_typeId_TortureRoom || rt == CRoom_typeId_Workshop
                       || rt == CRoom_typeId_Prison) ? 4 : 3);
        chosenRt = rt;
        chosenSide = side;
        break;
    }
    if (chosenRt == 0u) return tendancySpeedLeft;

    RoomReservation parResRects[16];
    int parResCount = buildRoomReservationTable(cp, *tactics, parResRects);
    bool parIgnoreExpRes = (tactics->roomBuildFailCount[chosenRt] >= 2u);

    int hx = (int) heart->x, hy = (int) heart->y;
    int r1x = (int) cp->digRoomAtX, r1y = (int) cp->digRoomAtY;
    int pAndR = (int) myTag | ((int) chosenRt << 16);

    int bestX0 = -1, bestY0 = -1, bestSc = INT32_MIN;
    bool bestAllReady = false;
    int pVisW = 0, pVisH = 0;
    const std::vector<uint8_t> &pVisGrid = getFairVisibilityGrid(cp, *tactics, 2, 3, pVisW, pVisH);

    HotPoint parHot[16];
    int parHotCnt = collectHotPoints(cp, parHot, 16);
    // Try full reserved size first; step down (5 -> 4 -> 3) cleanly on cramped maps,
    // EXCEPT CombatPit which STRICTLY requires >= 4x4 (3x3 CombatPit cannot spar in DK2 v1.70!).
    int minTrySide = (chosenRt == CRoom_typeId_CombatPit) ? 4 : 3;
    for (int trySide = chosenSide; trySide >= minTrySide && bestX0 < 0; --trySide) {
        int minX = std::max(3, hx - 18);
        int maxX = std::min(mapW - 3 - trySide, hx + 18);
        int minY = std::max(3, hy - 18);
        int maxY = std::min(mapH - 3 - trySide, hy + 18);
        for (int y0 = minY; y0 <= maxY; ++y0) {
            for (int x0 = minX; x0 <= maxX; ++x0) {
                int cx = x0 + trySide / 2, cy = y0 + trySide / 2;
                if (r1x > 0 && r1y > 0 && std::max(std::abs(cx - r1x), std::abs(cy - r1y)) < 6) continue;
                if (std::max(std::abs(cx - hx), std::abs(cy - hy)) < 4) continue;
                if (!isTileSafeForRearRoomBuild(cp, *tactics, cx, cy, tick, (int) chosenRt, parHot, parHotCnt)) continue;
                if (doesRectOverlapReservation(parResRects, parResCount, x0, y0, trySide, trySide, 0u, parIgnoreExpRes)) {
                    continue;
                }

                bool ok = true;
                int ownFloorCnt = 0;
                int digCnt = 0;
                bool touchesOwnFloor = false;
                for (int dy = 0; dy < trySide && ok; ++dy) {
                    for (int dx = 0; dx < trySide; ++dx) {
                        int tx = x0 + dx, ty = y0 + dy;
                        dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                        if (!me) { ok = false; break; }
                        bool tileKnownFair = isTileExplored(*tactics, tx, ty)
                                             || isGridCellVisible(pVisGrid, pVisW, pVisH, tx, ty);
                        if (!tileKnownFair) {
                            ++digCnt;
                            continue;
                        }
                        if ((me->_roomIdFFF & 0x0FFFu) != 0) { ok = false; break; }
                        if (me->arr6DA4A8_idx == kTerrainGold || me->arr6DA4A8_idx == kTerrainGems
                            || me->arr6DA4A8_idx == kTerrainWater || me->arr6DA4A8_idx == kTerrainLava
                            || me->arr6DA4A8_idx == kTerrainImpenetrableRock) {
                            ok = false; break;
                        }
                        for (const PlayerTactics::ChokepointTile &ct : tactics->chokepoints) {
                            if (std::abs((int) ct.x - tx) <= 1 && std::abs((int) ct.y - ty) <= 1) {
                                ok = false; break;
                            }
                        }
                        if (!ok) break;
                        dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                        if ((me->_playerIdFFF & 0x0FFFu) == myTag && !me->sub_454110()
                            && isTerrainWalkableFloor(td) && cp->world->v_sub_509280(tx, ty, pAndR, (int) chosenRt)) {
                            ++ownFloorCnt;
                            touchesOwnFloor = true;
                        } else if (isTileDiggableForPlayer(cp->world, myTag, tx, ty, mapW, mapH, false)) {
                            ++digCnt;
                        } else {
                            ok = false; break;
                        }
                    }
                }
                if (!ok) continue;
                for (int i = 0; i < trySide && !touchesOwnFloor; ++i) {
                    const int px[4] = {x0 + i, x0 + i, x0 - 1, x0 + trySide};
                    const int py[4] = {y0 - 1, y0 + trySide, y0 + i, y0 + i};
                    for (int s = 0; s < 4; ++s) {
                        dk2::MyMapElement *pme = cp->world->v_getMapElem(px[s], py[s]);
                        if (!pme || (pme->_playerIdFFF & 0x0FFFu) != myTag) continue;
                        dk2::MyTerrainDataObj *ptd = cp->world->v_f70_508DD0_getTerrainDataObj(pme->arr6DA4A8_idx);
                        if (isTerrainWalkableFloor(ptd)) { touchesOwnFloor = true; break; }
                    }
                }
                if (!touchesOwnFloor) continue;

                int dH = std::abs(cx - hx) + std::abs(cy - hy);
                // v29.0 A16-4: For wall-bonus rooms (Library/Workshop/Torture/Prison/Training), strongly favor
                // square pockets carved inside our own earth (3-4 solid walls + narrow 1-2 tile entrance)
                // so DK2 spawns maximum bookcases/anvils/racks/bars instead of open-air rooms!
                bool wallBonusPar = isWallBonusRoom((int) chosenRt);
                int sc = (ownFloorCnt * (wallBonusPar ? 10 : 35)) - (digCnt * 6) - dH * 14;
                if (wallBonusPar) {
                    int solidPerimeter = 0;
                    int openExitsPar = 0;
                    int fullAlcoveWallsPar = 0;
                    for (int s = 0; s < 4; ++s) {
                        int contig = 0, maxContig = 0;
                        for (int pi = 0; pi < trySide; ++pi) {
                            int spx = (s == 0 || s == 1) ? (x0 + pi) : ((s == 2) ? (x0 - 1) : (x0 + trySide));
                            int spy = (s == 0) ? (y0 - 1) : ((s == 1) ? (y0 + trySide) : (y0 + pi));
                            dk2::MyMapElement *sme = cp->world->v_getMapElem(spx, spy);
                            if (!sme) { contig = 0; continue; }
                            dk2::MyTerrainDataObj *std0 = cp->world->v_f70_508DD0_getTerrainDataObj(sme->arr6DA4A8_idx);
                            if (std0 && (std0->_flags & 0x01) != 0) {
                                ++solidPerimeter;
                                if (++contig > maxContig) maxContig = contig;
                            } else {
                                contig = 0;
                                if (isTerrainWalkableFloor(std0)) ++openExitsPar;
                            }
                        }
                        if (maxContig >= 3) ++fullAlcoveWallsPar;
                    }
                    sc += solidPerimeter * 36 + fullAlcoveWallsPar * 90;
                    if (openExitsPar > 2) sc -= (openExitsPar - 2) * 24;
                }
                if (sc > bestSc) {
                    bestSc = sc;
                    bestX0 = x0;
                    bestY0 = y0;
                    bestAllReady = (ownFloorCnt == trySide * trySide);
                    chosenSide = trySide;
                }
            }
        }
    }
    if (bestX0 < 0) return tendancySpeedLeft;

    if (bestAllReady) {
        // Only stamp immediately if priority order & gold reserve allow; otherwise register the pre-cleared
        // site in parallelRoomType so Phase 1 stamps it the millisecond CombatPit 5x5 finishes!
        bool urgentVipTortureNow = (chosenRt == CRoom_typeId_TortureRoom && vipPrisonerNeedsTorture);
        bool crusaderEarlyNow = (tactics->archetype == PlayerTactics::KeeperArchetype::HeroCrusader
                                 && inv.combatPit.slabs >= 16
                                 && (chosenRt == CRoom_typeId_Prison || chosenRt == CRoom_typeId_TortureRoom));
        bool pitNeededFirstNow = (!urgentVipTortureNow && !crusaderEarlyNow
                                  && chosenRt != CRoom_typeId_Library && chosenRt != CRoom_typeId_CombatPit
                                  && chosenRt != CRoom_typeId_Hatchery && chosenRt != CRoom_typeId_unk_2
                                  && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                                  && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit)
                                  && inv.combatPit.slabs < 16
                                  && !tactics->pitExpandBlocked
                                  && tactics->roomBuildFailCount[CRoom_typeId_CombatPit] < 2);
        int scNow = roomSlabCost(cp->world, (int) chosenRt);
        int r1Res = (getTask(cp) >= 1 && getTask(cp) <= 3 && curBuildRt > 0 && curBuildRt < 32)
                    ? (roomSlabCost(cp->world, (int) curBuildRt) * 9) : 0;
        // v29.0 A6-2 + A16-67 + A16-21: Stamp 4x4 core first for Reserve-Full 5x5 CombatPit (12k vs 18.75k+buf)
        // OR 3x3 core first for urgent TortureRoom (13.5k) / Reserve-Full 5x5 Temple (27k vs 75k)!
        bool isFirstPitNow = (chosenRt == CRoom_typeId_CombatPit && inv.combatPit.rooms == 0);
        int effPayNow = (isFirstPitNow && (tactics->ticksToPayday <= 0 || tactics->ticksToPayday > 300))
                        ? std::min(tactics->paydayProtectedBuffer, 1500)
                        : tactics->paydayProtectedBuffer;
        bool pitCoreInstant = (chosenRt == CRoom_typeId_CombatPit && chosenSide >= 5
                               && money >= scNow * 16 + effPayNow + 500
                               && money < scNow * chosenSide * chosenSide + (isFirstPitNow ? 0 : r1Res) + effPayNow + 500);
        bool templeCoreInstant = (chosenRt == CRoom_typeId_Temple && chosenSide > 3
                                  && money >= scNow * 9 + tactics->paydayProtectedBuffer + 500
                                  && money < scNow * chosenSide * chosenSide + r1Res + tactics->paydayProtectedBuffer + 500);
        int stampSideNow = pitCoreInstant
                           ? 4
                           : (((urgentVipTortureNow || templeCoreInstant) && chosenSide > 3
                               && money >= scNow * 9 + tactics->paydayProtectedBuffer + 500
                               && money < scNow * chosenSide * chosenSide + r1Res + tactics->paydayProtectedBuffer + 500)
                              ? 3 : chosenSide);
        int needGoldNow = pitCoreInstant
                          ? (scNow * 16 + effPayNow + 500)
                          : ((urgentVipTortureNow || templeCoreInstant)
                             ? (scNow * stampSideNow * stampSideNow + tactics->paydayProtectedBuffer + 500)
                             : (scNow * chosenSide * chosenSide + (isFirstPitNow ? 0 : r1Res) + effPayNow + 500));
        if (pitNeededFirstNow || money < needGoldNow) {
            tactics->parallelRoomType = chosenRt;
            tactics->parallelRoomSide = (uint8_t) chosenSide;
            tactics->parallelRoomX0 = (int16_t) bestX0;
            tactics->parallelRoomY0 = (int16_t) bestY0;
            tactics->parallelRoomStartTick = tick;
            return tendancySpeedLeft;
        }
        int built = 0;
        for (int dy = 0; dy < stampSideNow; ++dy) {
            for (int dx = 0; dx < stampSideNow; ++dx) {
                if (cp->cplayer->fun_4C5B40((uint32_t) (bestX0 + dx), (uint32_t) (bestY0 + dy), (int) chosenRt, 0, 0)) {
                    ++built;
                }
            }
        }
        if (built > 0) {
            invalidateTickCaches(cp);
            --tendancySpeedLeft;
            // Audit Fix (#2): If a unit stepped on a slab during Phase-2 instant stamp, register the slot
            // so Phase 1 cleanly finishes the remaining slab(s) on the very next tick!
            if (built < stampSideNow * stampSideNow) {
                tactics->parallelRoomType = chosenRt;
                tactics->parallelRoomSide = (uint8_t) stampSideNow;
                tactics->parallelRoomX0 = (int16_t) bestX0;
                tactics->parallelRoomY0 = (int16_t) bestY0;
                tactics->parallelRoomStartTick = tick;
            } else if ((templeCoreInstant || pitCoreInstant) && chosenSide > 3) {
                // v29.0 A16-67: Register full 5x5 Temple footprint in expansionReserves[] so it expands cleanly to 25 slabs!
                dk2::MyMapElement *trMe = cp->world->v_getMapElem(bestX0, bestY0);
                uint16_t trTag = trMe ? (uint16_t) (trMe->_roomIdFFF & 0x0FFFu) : 0u;
                if (trTag != 0u) {
                    int slotIdx = -1;
                    for (int s = 0; s < 4; ++s) {
                        if (tactics->expansionReserves[s].roomTag == trTag || tactics->expansionReserves[s].roomTag == 0u) {
                            slotIdx = s;
                            break;
                        }
                    }
                    if (slotIdx >= 0) {
                        tactics->expansionReserves[slotIdx] = {trTag, chosenRt, (int16_t) bestX0, (int16_t) bestY0,
                                                               (int8_t) chosenSide, (int8_t) chosenSide, tick};
                    }
                }
            }
            if (inDistantCombat) {
                tactics->lastRearCombatBuildTick = tick;
                ++tactics->rearCombatBuildCount;
            }
            aiLog("[smart_ai] parallel-room-build: player=%d tick=%u INSTANT %dx%d %s (%d/%d slabs) at (%d,%d) while room1=%u gold=%d",
                  (int) myTag, tick, chosenSide, chosenSide, friendlyRoomName((int) chosenRt),
                  built, chosenSide * chosenSide, bestX0, bestY0, (unsigned) curBuildRt, cp->cplayer->money);
        }
        return tendancySpeedLeft;
    }

    int tagged = 0;
    for (int dy = 0; dy < chosenSide; ++dy) {
        for (int dx = 0; dx < chosenSide; ++dx) {
            int tx = bestX0 + dx, ty = bestY0 + dy;
            if (!isTileExplored(*tactics, tx, ty)) continue;
            if (isTileDiggableForPlayer(cp->world, myTag, tx, ty, mapW, mapH, false)
                && !hasTileDigTask(cp->cplayer, tx, ty)
                && cp->cplayer->taskStack && cp->cplayer->taskStack->numberOfFreeTasks > 20u) {
                uint32_t packed = ((uint32_t) (uint16_t) ty << 16) | (uint16_t) tx;
                dk2::GameAction act{};
                act.data1 = packed; act.data2 = packed; act.actionKind = 40; act.playerTagId = myTag;
                if (cp->world->callActionHandler(&act) != 0) ++tagged;
            }
        }
    }
    if (tagged > 0) {
        tactics->parallelRoomType = chosenRt;
        tactics->parallelRoomSide = (uint8_t) chosenSide;
        tactics->parallelRoomX0 = (int16_t) bestX0;
        tactics->parallelRoomY0 = (int16_t) bestY0;
        tactics->parallelRoomStartTick = tick;
        if (inDistantCombat) {
            tactics->lastRearCombatBuildTick = tick;
            ++tactics->rearCombatBuildCount;
        }
        // Never pull Imps away from 0xD8 rescue/hauling during active combat!
        int impsSent = inDistantCombat ? 0 : dropSpareImpsNear(bestX0 + chosenSide / 2, bestY0 + chosenSide / 2, 2);
        aiLog("[smart_ai] parallel-room-build: player=%d tick=%u DIGGING %dx%d %s (%d tiles) at (%d,%d) imps=%d while room1=%u gold=%d",
              (int) myTag, tick, chosenSide, chosenSide, friendlyRoomName((int) chosenRt),
              tagged, bestX0, bestY0, impsSent, (unsigned) curBuildRt, money);
    }
    return tendancySpeedLeft;
}

// ============================================================================
// v28.0 Phase A (A5): Rear Building During Distant Combat (Tail of careBudget!)
// Runs strictly AFTER all combat spells, pro combat micro, arena evac, 0xD8 rescue,
// prisoner haul, fortification & resource care, ONLY when !heartInDanger,
// money >= 12,000 (or urgent Lair bed-cap >= 3,500), and CD >= 150t!
// ============================================================================
char patch::smart_ai::tickRearBuildDuringDistantCombat(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !smartRoomPlanning() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics || tactics->situation.heartInDanger) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    if (tactics->lastRearCombatBuildTick != 0u && tick >= tactics->lastRearCombatBuildTick
        && (tick - tactics->lastRearCombatBuildTick) < 150u) {
        return tendancySpeedLeft;
    }

    int money = cp->cplayer->money;
    RoomInventory inv;
    collectRoomInventory(cp, inv);
    int combatCnt = countLivingCombatCreatures(cp);
    int lairDemand = std::max(inv.lair.used, combatCnt);
    // v28.0 Phase D (D3): Strictly respect paydayTight & paydayProtectedBuffer so rear combat builds NEVER drain Payday!
    int paydayPad = std::max(0, tactics->paydayProtectedBuffer);
    bool urgentLairCap = (!tactics->paydayTight
                          && inv.lair.capacity > 0 && lairDemand >= inv.lair.capacity
                          && inv.lair.rooms < 2
                          && money >= 2700 + paydayPad
                          && cp->cplayer->fun_4BAB20(CRoom_typeId_unk_2) == 3
                          && !isRoomBuildDisabled(cp, CRoom_typeId_unk_2));
    bool richRearBudget = (!tactics->paydayTight && money >= std::max(12000, paydayPad + 4500));
    if (!urgentLairCap && !richRearBudget) return tendancySpeedLeft;

    // 1) Urgent 3x3 Lair open-floor stamp when creatures have no beds (requires exits >= 2, zero Imp disruption!)
    if (urgentLairCap) {
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        uint16_t myTag = cp->cplayer->f0_tagId;
        if (heart && mapW > 8 && mapH > 8) {
            int hx = (int) heart->x, hy = (int) heart->y;
            int minX = std::max(2, hx - 16), maxX = std::min(mapW - 5, hx + 16);
            int minY = std::max(2, hy - 16), maxY = std::min(mapH - 5, hy + 16);
            // v30.0 Wave E4b-4 (S7-04): Collect HotPoints & 5x5 RoomReservations before scanning open floor!
            HotPoint rearHot[16];
            int rearHotCount = collectHotPoints(cp, rearHot, (int) (sizeof(rearHot) / sizeof(rearHot[0])));
            RoomReservation rearRes[16];
            int rearResCount = buildRoomReservationTable(cp, *tactics, rearRes);
            int bestX = -1, bestY = -1, bestD = INT32_MAX;
            for (int y = minY; y <= maxY; ++y) {
                for (int x = minX; x <= maxX; ++x) {
                    if (!isTileSafeForRearRoomBuild(cp, *tactics, x + 1, y + 1, tick,
                                                    CRoom_typeId_unk_2, rearHot, rearHotCount)) {
                        continue;
                    }
                    if (doesRectOverlapReservation(rearRes, rearResCount, x, y, 3, 3, 0u, false)) {
                        continue;
                    }
                    bool ok = true;
                    for (int dy = 0; dy < 3 && ok; ++dy) {
                        for (int dx = 0; dx < 3; ++dx) {
                            dk2::MyMapElement *me = cp->world->v_getMapElem(x + dx, y + dy);
                            if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag
                                || (me->_roomIdFFF & 0x0FFFu) != 0 || me->sub_454110()
                                || me->arr6DA4A8_idx == kTerrainWater || me->arr6DA4A8_idx == kTerrainLava
                                || me->arr6DA4A8_idx == kTerrainNeutralManaVault) {
                                ok = false; break;
                            }
                            dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                            int pAndR = (int) myTag | ((int) CRoom_typeId_unk_2 << 16);
                            if (!isTerrainWalkableFloor(td)
                                || !cp->world->v_sub_509280(x + dx, y + dy, pAndR, CRoom_typeId_unk_2)) {
                                ok = false; break;
                            }
                        }
                    }
                    if (!ok) continue;
                    // Verify >= 2 distinct walkable perimeter exits so 3x3 Lair NEVER plugs a corridor!
                    int exits = 0;
                    for (int px = x; px < x + 3; ++px) {
                        if (!isSolidOrBlockedTile(cp->world, px, y - 1)) ++exits;
                        if (!isSolidOrBlockedTile(cp->world, px, y + 3)) ++exits;
                    }
                    for (int py = y; py < y + 3; ++py) {
                        if (!isSolidOrBlockedTile(cp->world, x - 1, py)) ++exits;
                        if (!isSolidOrBlockedTile(cp->world, x + 3, py)) ++exits;
                    }
                    if (exits < 2) continue;
                    int d = std::abs(x + 1 - hx) + std::abs(y + 1 - hy);
                    if (d < bestD) { bestD = d; bestX = x; bestY = y; }
                }
            }
            if (bestX >= 0) {
                int built = 0;
                for (int dy = 0; dy < 3; ++dy) {
                    for (int dx = 0; dx < 3; ++dx) {
                        if (cp->cplayer->fun_4C5B40((uint32_t) (bestX + dx), (uint32_t) (bestY + dy),
                                                    CRoom_typeId_unk_2, 0, 0) != 0) {
                            ++built;
                        }
                    }
                }
                if (built > 0) {
                    invalidateTickCaches(cp);
                    tactics->lastRearCombatBuildTick = tick;
                    ++tactics->rearCombatBuildCount;
                    aiLog("[smart_ai] rear-combat-build: player=%d tick=%u INSTANT 3x3 Lair (%d/9 slabs) at (%d,%d) bedCap=%d/%d gold=%d buf=%d",
                          (int) myTag, tick, built, bestX, bestY, lairDemand, inv.lair.capacity,
                          cp->cplayer->money, paydayPad);
                    return (char) (tendancySpeedLeft - 1);
                }
            }
        }
    }

    // 2) Rich rear build: finish dug parallel room or stamp next needed rear room via tickParallelRoomBuilder
    if (richRearBudget) {
        int beforeCount = tactics->rearCombatBuildCount;
        char after = tickParallelRoomBuilder(cp, tendancySpeedLeft);
        if (tactics->rearCombatBuildCount != beforeCount) {
            tactics->lastRearCombatBuildTick = tick;
            return (after < tendancySpeedLeft) ? after : (char) (tendancySpeedLeft - 1);
        }
    }
    return tendancySpeedLeft;
}

