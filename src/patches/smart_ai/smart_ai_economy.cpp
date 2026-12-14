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
            if (libSzInv.library.rooms == 0) {
                desired = szSmall;
            } else {
                desired = (!libFailedOnce && (paydayBudget ? safeBuildGold : money) >= 11000) ? szMed : szSmall;
            }
        } else if (openingCompactCore || roomType == CRoom_typeId_TortureRoom || roomType == CRoom_typeId_Graveyard) {
            desired = szSmall;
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
            // v24.0: Always aim for a functional 4x4 (16-slab) CombatPit (3x3 is too cramped to train!)
            // unless placement failed >= 2 times on a tight map.
            bool pitFailedOnce = (tactics && tactics->roomBuildFailCount[CRoom_typeId_CombatPit] >= 1);
            desired = pitFailedOnce ? szSmall : szMed;
        } else if (roomType == CRoom_typeId_Temple
                   && (patch::smart_ai::smartEndgameEconomy() || patch::smart_ai::smartArenaFirstEconomy())) {
            // v26.0 Wave 4H-C (#10): Build a 4x4 Temple (16 slabs) immediately when money >= 52k (or safeBuildGold
            // covers 4x4) and 0 fails; drop cleanly to 3x3 (9 slabs, 27k) on tight budgets or 1st fail!
            bool templeFailed = (tactics && tactics->roomBuildFailCount[CRoom_typeId_Temple] >= 1);
            bool richFor4x4 = (slabCost > 0 && ((paydayBudget ? safeBuildGold : money) >= szMed * slabCost || money >= 52000));
            desired = (!templeFailed && richFor4x4) ? szMed : szSmall;
        } else if (money < tightGold) {
            desired = szSmall;
        } else if (roomType == CRoom_typeId_Casino) {
            desired = (money >= richGold * 3) ? szMed : szSmall;
        } else if (roomType == CRoom_typeId_Temple) {
            desired = (money >= richGold * 3) ? szMed : szSmall;
        } else if (isCompactSpecialtyRoom(roomType)) {
            desired = szMed;
        } else if ((paydayBudget ? safeBuildGold : money) >= richGold) {
            desired = szLarge;
        } else {
            desired = szMed;
        }

        // v12.2 + v26.0 Wave 4H-C (#10): doctrine-guided adaptive room sizing & instant 1st-fail recovery to 3x3
        if (patch::smart_ai::smartDoctrinePlanner() && tactics) {
            if (roomType > 0 && roomType < 32 && tactics->roomBuildFailCount[roomType] >= 1) {
                desired = szSmall;
            } else if (!openingCompactCore && roomType != CRoom_typeId_Library
                       && roomType != CRoom_typeId_TortureRoom && roomType != CRoom_typeId_Graveyard) {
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
            bool keepTempleFull = (roomType == CRoom_typeId_Temple)
                                  && (patch::smart_ai::smartEndgameEconomy() || patch::smart_ai::smartArenaFirstEconomy())
                                  && (!tactics || tactics->roomBuildFailCount[CRoom_typeId_Temple] < 2);
            bool keepPit4x4 = (roomType == CRoom_typeId_CombatPit)
                              && patch::smart_ai::smartArenaMastery()
                              && money >= 11500
                              && (!tactics || tactics->roomBuildFailCount[CRoom_typeId_CombatPit] < 1);
            int budgetGold = paydayBudget ? safeBuildGold : money;
            if (desired > szMed && desired * slabCost > budgetGold) {
                desired = szMed;
            }
            if (!keepTempleFull && !keepPit4x4 && desired > szSmall && desired * slabCost > budgetGold) {
                desired = szSmall;
            }
        }

        // v23.3: Keep opening builds <= 4x4 (szMed) during the first 2 minutes so rich-start
        // asymmetric maps never blow 7,500g..15,000g on a premature 5x5 Hatchery/Workshop!
        if (cp && cp->world && cp->world->getGameTick() < 2400u && desired > szMed) {
            desired = szMed;
        }

        // If Task 1 failed repeatedly on the current dungeon geometry, shrink
        // down to 3x3 so fun_4FBE00 has the best chance to fit the room.
        if (tactics && tactics->consecutiveTask1Failures >= 2) {
            desired = szSmall;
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

        if ((room->centrePos.x || room->centrePos.y)
            && world->v_testCoordsInBounds_509090((uint32_t) room->centrePos.x,
                                                  (uint32_t) room->centrePos.y)) {
            dk2::MyMapElement *elem = world->v_getMapElem((int) room->centrePos.x,
                                                          (int) room->centrePos.y);
            if (elem && (elem->_roomIdFFF & 0x0FFF) == room->f0_tagId
                && dk2::checkPlayerAllowToDrop(world, playerTagId, (dk2::CThing *) creature,
                                               (int) room->centrePos.x,
                                               (int) room->centrePos.y)) {
                outX = room->centrePos.x;
                outY = room->centrePos.y;
                return true;
            }
        }

        dk2::Pos2ub loc = room->firstSlab;
        for (int steps = 0; steps < 256 && (loc.x || loc.y); ++steps) {
            if (!world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
            dk2::MyMapElement *elem = world->v_getMapElem((int) loc.x, (int) loc.y);
            if (!elem) break;
            dk2::Pos2ub nextLoc = elem->nextSlab;
            if ((elem->_roomIdFFF & 0x0FFF) == room->f0_tagId
                && dk2::checkPlayerAllowToDrop(world, playerTagId, (dk2::CThing *) creature,
                                               (int) loc.x, (int) loc.y)) {
                outX = loc.x;
                outY = loc.y;
                return true;
            }
            if (nextLoc.x == loc.x && nextLoc.y == loc.y) break;
            loc = nextLoc;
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
        for (int i = 0; i < count; ++i) {
            if (!arr[i].used || arr[i].tag != tag) continue;
            arr[i].tick = tick;
            arr[i].success = success;
            return;
        }
        uint32_t cap = (uint32_t) count;
        RecentEvacAttempt &slot = arr[nextIdx % cap];
        nextIdx = (nextIdx + 1u) % cap;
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
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(c)) continue;
            if (!creatureIsInRoom(cp, c, room)) continue;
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

    bool isCreatureEligibleForSmartTraining(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                                            uint32_t tick) {
        if (!cp || !cp->cplayer || !creature || !creature->creatureData) return false;
        if (!isLivingCombatCreature(creature)) return false;
        if ((creature->creatureData->flags & 0x4000) != 0) return false;
        if (!creature->_belongsTo(cp->cplayer->f0_tagId)) return false;
        if (cp->cplayer->hasThingInHand(creature->f0_tagId)) return false;
        if (creature->isInBattleFlag != 0) return false;
        if (tick > 300u && creature->lastDroppedCounter <= 300u) return false;
        if (creature->cstate.droppedToDoJobId != 0) return false;
        if ((creature->stateFlags & 0x00208001u) != 0) return false;  // InHand | CombatPitFighter | CreatureDying
        if (creature->cstate.currentStateId == 0x4C
            || creature->cstate.currentStateId == 51
            || creature->cstate.currentStateId == 52
            || creature->cstate.currentStateId == 193
            || creature->cstate.currentStateId == 0xD8) {
            return false;
        }
        if (creature->fun_48F350()) return false;
        if (creature->fun_4888C0_checkState()) return false;
        if (!creature->fun_45A6D0(0)) return false;
        int job = creature->cstate.fun_478050();
        if (job == 13 || job == 16 || job == 22) return false;
        if (patch::smart_ai::isWoundedRecoveryActive(cp, creature)) return false;
        if (isValidRoomTag(creature->roomId)) {
            const dk2::CRoom *curRoom = (const dk2::CRoom *) dk2::sceneObjects[creature->roomId];
            if (curRoom && (curRoom->typeId == kRoomTraining || curRoom->typeId == kRoomCombatPit)) {
                return false;
            }
            if (patch::smart_ai::smartRoleMicro()) {
                if (curRoom && curRoom->typeId == CRoom_typeId_Library
                    && creatureHasJob(creature, kJobResearch)
                    && playerHasPendingResearch(cp)) {
                    bool allowWarlockPitTrain = patch::smart_ai::arenaWarlockResearchSynergy()
                                                && isWarlockCreature(creature)
                                                && (int) creature->level <= 2
                                                && countActiveResearchers(cp->cplayer) >= 2;
                    if (allowWarlockPitTrain) {
                        dk2::CRoom *pit = nullptr;
                        allowWarlockPitTrain = (cp->cplayer->findRoomOfType((char) kRoomCombatPit, &pit) != 0
                                                && pit && !pit->destroyed && !pit->beingDeleted);
                    }
                    if (!allowWarlockPitTrain) {
                        return false;
                    }
                }
                if (curRoom && curRoom->typeId == CRoom_typeId_Temple
                    && patch::smart_ai::templeManaMicro()
                    && creaturePrayerMana(creature) > 0
                    && isTempleManaRecoveryActive(cp, true)) {
                    return false;
                }
            }
        }
        int effMaxTrainLvl = patch::smart_ai::arenaMaxLevel();
        if (patch::smart_ai::smartArenaMastery()
            && !isSkeletonCreature(creature)
            && creature->typeId != 7 && creature->typeId != 33
            && creature->typeId != 12 && creature->typeId != 32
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
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (heart) {
            // Try the classic Heart offset from fun_4FD590 first, then rings 1..3.
            for (int r = 1; r <= 3; ++r) {
                for (int dy = -r; dy <= r; ++dy) {
                    for (int dx = -r; dx <= r; ++dx) {
                        if (r == 1 && (dx != 1 || dy != 1)) continue;
                        if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                        int tx = (int) heart->x + dx;
                        int ty = (int) heart->y + dy;
                        if (tx < 0 || ty < 0) continue;
                        if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                        dk2::Vec3i cand = {(tx << 12) + 2048, (ty << 12) + 2048, 0};
                        if (cp->cplayer->sub_4BB8A0(kSpellCreateGold, (int) (uintptr_t) &cand, 0)) {
                            outPos = cand;
                            outTileX = (uint16_t) tx;
                            outTileY = (uint16_t) ty;
                            return true;
                        }
                    }
                }
                if (r == 1) {
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            if ((dx == 0 && dy == 0) || (dx == 1 && dy == 1)) continue;
                            int tx = (int) heart->x + dx;
                            int ty = (int) heart->y + dy;
                            if (tx < 0 || ty < 0) continue;
                            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                            dk2::Vec3i cand = {(tx << 12) + 2048, (ty << 12) + 2048, 0};
                            if (cp->cplayer->sub_4BB8A0(kSpellCreateGold, (int) (uintptr_t) &cand, 0)) {
                                outPos = cand;
                                outTileX = (uint16_t) tx;
                                outTileY = (uint16_t) ty;
                                return true;
                            }
                        }
                    }
                }
            }
        }

        uint16_t roomTag = cp->cplayer->roomList;
        for (int guard = 0; guard < 128 && isValidRoomTag(roomTag); ++guard) {
            dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
            uint16_t nextTag = room->playerRoomListNodeY;
            if (!room->destroyed && !room->beingDeleted && room->playerId == cp->cplayer->f0_tagId
                && room->typeId == CRoom_typeId_Treasury) {
                if (cp->world->v_testCoordsInBounds_509090((uint32_t) room->centrePos.x,
                                                           (uint32_t) room->centrePos.y)) {
                    dk2::Vec3i cand = {((int) room->centrePos.x << 12) + 2048,
                                       ((int) room->centrePos.y << 12) + 2048, 0};
                    if (cp->cplayer->sub_4BB8A0(kSpellCreateGold, (int) (uintptr_t) &cand, 0)) {
                        outPos = cand;
                        outTileX = room->centrePos.x;
                        outTileY = room->centrePos.y;
                        return true;
                    }
                }
            }
            if (nextTag == roomTag) break;
            roomTag = nextTag;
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

        // v16.0 Phase 2: Raise safe worker recovery ceiling from <=5 to <8 (even underFire at >=35% mana
        // when not in an imp meatgrinder) to eliminate the 60.7% <=4 imps collapse!
        bool safeWorkerRecovery = patch::smart_ai::smartImpDangerUntag()
                                  && !tactics.situation.heartInDanger
                                  && currentImps < 8
                                  && ((!underFire && manaPct >= 20)
                                      || (underFire && manaPct >= 35 && outLosses300 < 3));

        // v26.0 Wave 4A (#17): Close the imps == 3 meatgrinder bypass during active combat!
        // When fighting & >=3 Imp deaths happened in the last 300t, pause CreateImp (180t for imps==3,
        // 240t for imps>=4), while preserving instant emergency spawn for critical imps <= 2!
        if (underFire && outLosses300 >= 3 && currentImps >= 3 && tactics.lastImpLossTick != 0u
            && tick >= tactics.lastImpLossTick
            && (tick - tactics.lastImpLossTick) <= (currentImps >= 4 ? 240u : 180u)) {
            outReason = "recent-imp-meatgrinder";
            return false;
        }
        if (!safeWorkerRecovery && outLosses300 >= 3 && tactics.lastImpLossTick != 0u
            && tick >= tactics.lastImpLossTick
            && (tick - tactics.lastImpLossTick) <= 240u && currentImps >= 4) {
            outReason = "recent-imp-meatgrinder";
            return false;
        }
        bool safeHighManaLull = (manaPct >= 55 && outLosses300 == 0 && !recentLoss);
        int combatCap = (currentImps < 8 && manaPct >= 35) ? 4 : (safeHighManaLull ? 3 : 2);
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
        static const uint8_t kPreTempleRooms[] = {
            CRoom_typeId_CombatPit,
            CRoom_typeId_Prison,
            CRoom_typeId_TortureRoom,
            CRoom_typeId_Workshop
        };
        for (uint8_t rt : kPreTempleRooms) {
            if (cp->cplayer->fun_4BAB20(rt) != 3) continue;
            if (patch::smart_ai::isRoomBuildDisabled(cp, (int) rt)) continue;
            int owned = 0;
            if (rt == CRoom_typeId_CombatPit) owned = inv.combatPit.rooms;
            else if (rt == CRoom_typeId_Prison) owned = inv.prison.rooms;
            else if (rt == CRoom_typeId_TortureRoom) owned = inv.torture.rooms;
            else if (rt == CRoom_typeId_Workshop) owned = inv.workshop.rooms;
            if (owned == 0) return false;
        }
        return true;
    }

    int scoreRoomCandidateContextually(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics,
                                       int roomType, const RoomInventory &rooms,
                                       const PlayerEconomyStats &stats, int money) {
        int score = 0;
        bool hasLib = (rooms.library.rooms > 0);
        bool hasTrain = (rooms.training.rooms > 0);
        bool libBuildable = (cp && cp->cplayer && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3)
                            && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Library);
        int contacts = countSeenEnemyContacts(tactics);

        switch (roomType) {
        case CRoom_typeId_Treasury:
            if (rooms.treasury.rooms == 0) {
                if (patch::smart_ai::smartForwardTreasury()) {
                    if (money < 10500) {
                        // Dungeon Heart natively holds 16,000g: defer first Treasury until gold >= 10,500
                        // so Lair -> Hatchery -> Library -> CombatPit finish ~1,200 ticks faster.
                        score = 420;
                    } else if (money < 14500 && (rooms.lair.rooms == 0 || rooms.hatchery.rooms == 0
                                                 || (!hasLib && libBuildable))) {
                        // v16.2b: Build first 3x3 Library (5,400g) before first Treasury when Heart has headroom (< 14.5k).
                        score = 780;
                    } else {
                        score = 1120;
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
            if (tactics.needLairOrHatchery) score += 450;
            break;
        case CRoom_typeId_Hatchery:
            score = (rooms.hatchery.rooms == 0) ? 940 : 160;
            if (tactics.needLairOrHatchery) score += 420;
            break;
        case CRoom_typeId_Library:
            if (!hasLib) {
                score = (tactics.roomStrategyMode == PlayerTactics::RoomStrategyMode::TechLibraryFirst) ? 880 : 790;
                if (isSpellPendingResearch(cp, kSpellCreateGold)) score += 80;
                if (cp && cp->cplayer && cp->cplayer->mana >= 15000) score += 50;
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
                bool pitAvail = cp && cp->cplayer && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                                && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit);
                if (pitAvail && patch::smart_ai::smartArenaFirstEconomy()) {
                    // v24.0: CombatPit trains for FREE up to Lv8 — defer suboptimal paid Training Room!
                    score = 320;
                } else if (tactics.roomStrategyMode == PlayerTactics::RoomStrategyMode::EarlyMilitaryDefense) {
                    score = 830;
                } else if (!hasLib && libBuildable) {
                    score = 620;
                } else {
                    score = 720;
                }
            } else {
                score = (!hasLib && libBuildable) ? 50 : 120;
            }
            break;
        case CRoom_typeId_Workshop:
            score = (rooms.workshop.rooms == 0)
                    ? (patch::smart_ai::smartArenaFirstEconomy() ? (hasLib ? 680 : 500) : (hasLib && hasTrain ? 660 : 480))
                    : 140;
            if (rooms.workshop.rooms == 0
                && (patch::smart_ai::smartTacticalDoors() || patch::smart_ai::smartArenaFirstEconomy())
                && hasLib && (rooms.combatPit.rooms > 0 || hasTrain)) {
                score = std::max(score, 835);
            }
            if (contacts > 0 && rooms.workshop.rooms == 0) score += 70;
            if (rooms.workshop.rooms == 0 && hasLib && rooms.combatPit.rooms > 0
                && tactics.archetype == PlayerTactics::KeeperArchetype::Trapmaster) {
                score += 110;
            }
            break;
        case CRoom_typeId_Prison:
            score = (rooms.prison.rooms == 0)
                    ? (patch::smart_ai::smartArenaFirstEconomy() ? ((contacts > 0 || stats.combatCount >= 5) ? 690 : 520)
                                                                 : ((contacts > 0 || stats.combatCount >= 5) ? 640 : 450))
                    : 130;
            if (patch::smart_ai::smartPrisonTorturePriority() && rooms.prison.rooms == 0
                && hasLib && (rooms.combatPit.rooms > 0 || hasTrain)) {
                score += 120;
            }
            if (rooms.prison.rooms == 0 && hasLib && rooms.combatPit.rooms > 0
                && tactics.archetype == PlayerTactics::KeeperArchetype::DarkInquisitor) {
                score += 120;
            }
            // v15.3: when Good/Hero forces are fairly discovered, prioritize Prison early to capture & convert them!
            if (tactics.goodHeroesSeen && rooms.prison.rooms == 0 && hasLib) {
                score += 190;
            }
            break;
        case CRoom_typeId_TortureRoom:
            score = (rooms.torture.rooms == 0)
                    ? (patch::smart_ai::smartArenaFirstEconomy() ? (rooms.prison.rooms > 0 ? 710 : 420)
                                                                 : (rooms.prison.rooms > 0 ? 580 : 380))
                    : 120;
            if (patch::smart_ai::smartEndgameEconomy() && rooms.torture.rooms == 0 && rooms.prison.used > 0) {
                score += 80;
            }
            if (patch::smart_ai::smartPrisonTorturePriority() && rooms.torture.rooms == 0) {
                if (rooms.prison.rooms > 0) {
                    score += 180 + (rooms.prison.used > 0 ? 140 : 0);
                } else {
                    score -= 180;  // always build Prison before TortureRoom
                }
            }
            if (rooms.torture.rooms == 0 && hasLib && rooms.combatPit.rooms > 0) {
                if (tactics.archetype == PlayerTactics::KeeperArchetype::DarkInquisitor && rooms.prison.rooms > 0) {
                    score += 140;
                } else if (tactics.archetype == PlayerTactics::KeeperArchetype::TempoAggressor && rooms.prison.rooms > 0) {
                    score += 65;
                }
            }
            // v15.3: complete TortureRoom rapidly once Prison exists & Good/Hero forces are spotted.
            if (tactics.goodHeroesSeen && rooms.prison.rooms > 0 && rooms.torture.rooms == 0) {
                score += 220;
            }
            break;
        case CRoom_typeId_CombatPit: {
            bool bloodWarlordSecondPit = (rooms.combatPit.rooms == 1 && rooms.workshop.rooms > 0
                                          && tactics.archetype == PlayerTactics::KeeperArchetype::BloodWarlord
                                          && money >= 16000 && stats.avgLevelTenths < 45);
            score = (rooms.combatPit.rooms == 0)
                    ? (patch::smart_ai::smartArenaFirstEconomy() ? (hasLib ? 900 : 560)
                                                                 : (tactics.macroPhase >= PlayerTactics::MacroPhase::Midgame ? 610 : 410))
                    : (bloodWarlordSecondPit ? 720 : 140);
            // v26.0 Wave 4H-C (#12): Include PyroDespot & ArcaneOverlord in early CombatPit priority
            // (previously omitted -> worst avgLv 2.41 / 2.04 and 0/11 & 1/5 KO winrates!).
            if (rooms.combatPit.rooms == 0 && hasLib
                && (tactics.archetype == PlayerTactics::KeeperArchetype::TempoAggressor
                    || tactics.archetype == PlayerTactics::KeeperArchetype::BloodWarlord
                    || tactics.archetype == PlayerTactics::KeeperArchetype::SiegeBreaker
                    || tactics.archetype == PlayerTactics::KeeperArchetype::NecroLord
                    || tactics.archetype == PlayerTactics::KeeperArchetype::DarkInquisitor
                    || tactics.archetype == PlayerTactics::KeeperArchetype::CrimsonAssassin
                    || tactics.archetype == PlayerTactics::KeeperArchetype::Trapmaster
                    || tactics.archetype == PlayerTactics::KeeperArchetype::IronBastion
                    || tactics.archetype == PlayerTactics::KeeperArchetype::PyroDespot
                    || tactics.archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord)) {
                score += (tactics.archetype == PlayerTactics::KeeperArchetype::BloodWarlord) ? 95
                         : ((tactics.archetype == PlayerTactics::KeeperArchetype::SiegeBreaker) ? 120 : 90);
            }
            break;
        }
        case CRoom_typeId_Temple:
            if (rooms.temple.rooms == 0) {
                uint32_t tNow = (cp && cp->world) ? cp->world->getGameTick() : 0u;
                if (patch::smart_ai::smartEndgameEconomy() || patch::smart_ai::smartArenaFirstEconomy()) {
                    if (!hasCoreRoomsBeforeTemple(cp, rooms) && stats.unhappyCount < 3) {
                        score = 100;
                    } else if (money >= 27000 || stats.unhappyCount >= 3 || tNow >= 5500u) {
                        // v22.2 + v26.0: Prioritize midgame Temple (t>=5500 once core rooms are up) to prevent
                        // late-game 0% mana droughts and unlock Warlock prayer, Maidens, Dark Angels & sacrifices!
                        score = (stats.unhappyCount > 0) ? 840
                                : ((tNow >= 5500u && money >= 27000) ? 820
                                   : ((money >= 40000) ? 760 : 680));
                    } else {
                        score = 260;
                    }
                } else {
                    score = (tactics.unhappyCount > 0 ? 740 : 470);
                }
            } else {
                score = 130;
            }
            break;
        case CRoom_typeId_Graveyard:
            score = (rooms.graveyard.rooms == 0) ? 430 : 110;
            if (patch::smart_ai::smartGraveyardVampires() && rooms.graveyard.rooms == 0
                && hasLib && (rooms.workshop.rooms > 0
                              || tactics.archetype == PlayerTactics::KeeperArchetype::BloodWarlord
                              || tactics.archetype == PlayerTactics::KeeperArchetype::NecroLord)
                && (contacts > 0 || tactics.situation.killsTotal >= 2 || tactics.totalArmyLosses >= 2
                    || (tactics.archetype == PlayerTactics::KeeperArchetype::NecroLord && rooms.combatPit.rooms > 0))) {
                score = (money >= 22000 && (tactics.situation.killsTotal + tactics.totalArmyLosses >= 4)) ? 820 : 760;
                if (tactics.archetype == PlayerTactics::KeeperArchetype::NecroLord) {
                    score += 150;
                } else if (rooms.prison.rooms > 0 && rooms.torture.rooms == 0
                           && cp && cp->cplayer && cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) == 3
                           && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom)) {
                    // v25.0: Finish TortureRoom right after Prison before Graveyard (except NecroLord)!
                    score -= 220;
                } else if (tactics.archetype == PlayerTactics::KeeperArchetype::BloodWarlord
                           || tactics.archetype == PlayerTactics::KeeperArchetype::DarkInquisitor) {
                    score += 85;
                }
            }
            break;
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
        if (room->gameTickStartFight > 0 && tick >= (uint32_t) room->gameTickStartFight
            && (tick - (uint32_t) room->gameTickStartFight) <= 240u) {
            return false;
        }
        if (hotCount > 0 && isTileNearAnyHotPoint(room->centrePos.x, room->centrePos.y, hotPoints, hotCount, 5)) {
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
        if (tactics.lastFocusKind != kind || tactics.sameFocusStreak < 3u) return false;
        if (tactics.lastFocusActionTick != 0u && tick >= tactics.lastFocusActionTick
            && (tick - tactics.lastFocusActionTick) > 900u) {
            return false;
        }

        HotPoint hotPoints[16];
        int hotCount = collectHotPoints(cp, hotPoints, (int) (sizeof(hotPoints) / sizeof(hotPoints[0])));
        bool hasSafeFreeLib = false;
        bool hasSafeFreeTemple = false;
        uint16_t roomTag = cp->cplayer->roomList;
        for (int guard = 0; guard < 256 && isValidRoomTag(roomTag); ++guard) {
            dk2::CRoom *r = (dk2::CRoom *) dk2::sceneObjects[roomTag];
            uint16_t nextTag = r->playerRoomListNodeY;
            if (!r->destroyed && !r->beingDeleted && r->playerId == cp->cplayer->f0_tagId
                && roomHasFreeSpot(r) && isRoomSafeForNonCombat(cp, r, hotPoints, hotCount, tick)) {
                if (r->typeId == kRoomLibrary) hasSafeFreeLib = true;
                else if (r->typeId == kRoomTemple) hasSafeFreeTemple = true;
            }
            if (nextTag == roomTag) break;
            roomTag = nextTag;
        }

        if (kind != PlayerTactics::FocusKind::Research && hasSafeFreeLib && playerHasPendingResearch(cp)) {
            outAltReason = "pending-research";
            return true;
        }
        if (tactics.unhappyCount > 0 && hasSafeFreeTemple) {
            outAltReason = "unhappy-mood-care";
            return true;
        }
        uint16_t goldTasks = (cp->cplayer->taskStack) ? cp->cplayer->taskStack->numberInTaskList[2] : 0;
        if (kind != PlayerTactics::FocusKind::Economy && cp->cplayer->money < 4000 && goldTasks == 0) {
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
                if (c->cstate.currentStateId == 0xD8 || cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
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
        }
        (void) tick;
        return cleared;
    }

    void updateStaleTaskAudit(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if ((!patch::smart_ai::smartManaArbitrage() && !patch::smart_ai::smartDigQueueCleanup())
            || !cp || !cp->cplayer || !cp->cplayer->taskStack) {
            return;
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

        int prevPressure = tactics.adaptedPressureLevel;
        int pressure = 0;
        if (attacks2400 >= 2 || recentLosses >= 4 || maxObsPower >= 350) {
            pressure = 2;
        } else if (attacks3000 >= 1 || freshContact) {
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
                  "recentLosses=%d obsPower=%d -> heartGarrison=+%d chokeGarrison=+%d manaReserve=%d",
                  (int) cp->cplayer->f0_tagId, tick, pName, attacks2400, recentLosses, maxObsPower,
                  tactics.adaptedHeartGarrisonBonus, tactics.adaptedChokeGarrisonBonus,
                  tactics.adaptedManaReserve);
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
        if (roomType == CRoom_typeId_TortureRoom && inv.torture.rooms == 0 && inv.prison.rooms > 0 && tortureArch) {
            s += 240 + (inv.prison.used > 0 ? 110 : 0);
        }
        if (roomType == CRoom_typeId_Workshop && inv.workshop.rooms == 0
            && (inv.combatPit.rooms > 0 || inv.training.rooms > 0)
            && (tactics.synergy.trapKillboxWeight >= 60 || tactics.synergy.bastionWeight >= 55 || tactics.synergy.pyroWeight >= 55)) {
            s += 140;
        }
        if (roomType == CRoom_typeId_Temple && inv.temple.rooms == 0 && hasCoreRoomsBeforeTemple(cp, inv)
            && (tactics.synergy.bastionWeight >= 55 || tactics.synergy.tycoonWeight >= 55
                || tactics.synergy.casterPreserveWeight >= 60 || tactics.synergy.pyroWeight >= 55)
            && gold >= 27000) {
            s += 155;
        }
        if (roomType == CRoom_typeId_Graveyard && inv.graveyard.rooms == 0 && inv.combatPit.rooms > 0
            && tactics.synergy.necroWeight >= 55) {
            s += 240;
        }
        if (roomType == CRoom_typeId_Prison && inv.prison.rooms == 0 && inv.combatPit.rooms > 0
            && tactics.synergy.necroWeight >= 55) {
            s += 135;
        }

        // Functional 0-capacity / missing recovery bias
        if (roomType >= 0 && roomType < 32 && tactics.roomBuildFailCount[roomType] > 0) {
            s -= tactics.roomBuildFailCount[roomType] * 35;
        }

        bool deferTemple = (patch::smart_ai::smartEndgameEconomy() || patch::smart_ai::smartArenaFirstEconomy())
                           && !hasCoreRoomsBeforeTemple(cp, inv) && stats.unhappyCount < 3;
        bool arenaFirst = patch::smart_ai::smartArenaFirstEconomy();
        bool libReady = hasLibraryOrUnavailable(cp, inv);

        switch (tactics.activeDoctrine) {
        case PlayerTactics::Doctrine::ArcaneResearch:
            if (roomType == CRoom_typeId_Library && inv.library.rooms == 0) s += 200;
            else if (roomType == CRoom_typeId_CombatPit && inv.combatPit.rooms == 0 && arenaFirst && libReady) s += 160;
            else if (roomType == CRoom_typeId_Temple && inv.temple.rooms == 0 && !deferTemple && gold >= 28000) s += 160;
            else if (roomType == CRoom_typeId_Prison && inv.prison.rooms == 0 && libReady) s += 110;
            else if (roomType == CRoom_typeId_TortureRoom && inv.torture.rooms == 0 && inv.prison.rooms > 0) s += 115;
            else if (roomType == CRoom_typeId_unk_7 && inv.training.rooms == 0) s += 75;
            break;
        case PlayerTactics::Doctrine::FortifiedEngineer:
            // v23.0: Always finish Library -> CombatPit -> Workshop (never delay Heal/CombatPit behind Training/Workshop!)
            if (roomType == CRoom_typeId_Library && inv.library.rooms == 0) s += 190;
            else if (roomType == CRoom_typeId_CombatPit && inv.combatPit.rooms == 0 && libReady) s += 195;
            else if (roomType == CRoom_typeId_Workshop && inv.workshop.rooms == 0) {
                s += (inv.combatPit.rooms > 0 || inv.training.rooms > 0) ? 235 : 95;
            }
            else if (roomType == CRoom_typeId_unk_7 && inv.training.rooms == 0) s += 75;
            break;
        case PlayerTactics::Doctrine::EarlyPressure:
            if (roomType == CRoom_typeId_CombatPit && inv.combatPit.rooms == 0
                && (arenaFirst ? (libReady || inv.training.rooms > 0) : (inv.training.rooms > 0))) {
                s += 170;
            } else if (roomType == CRoom_typeId_unk_7 && inv.training.rooms == 0) s += 205;
            else if (roomType == CRoom_typeId_Prison && inv.prison.rooms == 0 && stats.combatCount >= 5) s += 120;
            else if (roomType == CRoom_typeId_TortureRoom && inv.torture.rooms == 0 && inv.prison.rooms > 0) s += 100;
            else if (roomType == CRoom_typeId_Library && inv.library.rooms == 0) s += 85;
            break;
        case PlayerTactics::Doctrine::EconomyBoom:
            if (roomType == CRoom_typeId_Library && inv.library.rooms == 0) s += 95;
            else if (roomType == CRoom_typeId_unk_7 && inv.training.rooms == 0) s += 70;
            else if (roomType == CRoom_typeId_CombatPit && arenaFirst && inv.combatPit.rooms == 0 && libReady) s += 80;
            else if (roomType == CRoom_typeId_Temple && inv.temple.rooms == 0 && !deferTemple && gold >= 28000) s += 150;
            else if (roomType == CRoom_typeId_Casino || roomType == CRoom_typeId_Graveyard
                     || (roomType == CRoom_typeId_TortureRoom && inv.prison.rooms == 0)) {
                s -= (gold < 8000 || tactics.paydayTight) ? 90 : 25;
            }
            break;
        case PlayerTactics::Doctrine::BalancedTempo:
        default:
            if (roomType == CRoom_typeId_Library && inv.library.rooms == 0) s += 140;
            else if (roomType == CRoom_typeId_CombatPit && inv.combatPit.rooms == 0
                     && (arenaFirst ? libReady : inv.training.rooms > 0)) s += (arenaFirst ? 150 : 95);
            else if (roomType == CRoom_typeId_unk_7 && inv.training.rooms == 0) s += 130;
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
        // 1: ArcaneResearch
        scores[1] = 35;
        if (pendingRes > 0) scores[1] += 25;
        else scores[1] -= 25;
        if (stats.combatCount > 0 && (stats.magicCount * 100) / std::max(1, stats.combatCount) >= 35) scores[1] += 18;
        if (inv.library.rooms == 0 && pendingRes > 0) scores[1] += 12;
        if (manaPct < 55 || netMana < 25) scores[1] += 15;
        // 2: FortifiedEngineer (v26.0 Wave 4H-C #6: Trim inflated choke/pressure base bonuses by -23
        // so non-fort archetypes keep ArcaneResearch/EarlyPressure/EconomyBoom instead of 63-94% FortifiedEngineer!)
        scores[2] = 35;
        if (tactics.adaptedPressureLevel >= 1) scores[2] += 14;
        if (tactics.chokepoints.size() >= 2u) scores[2] += 10;
        else if (!tactics.chokepoints.empty()) scores[2] += 6;
        if (crafterCount >= 2 && inv.workshop.rooms == 0) scores[2] += 16;
        if (stats.doorCount < (int) tactics.chokepoints.size()
            || stats.trapCount < (int) tactics.chokepoints.size() * 2) {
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
            break;
        case PlayerTactics::KeeperArchetype::BloodWarlord:
            scores[0] += 16;
            scores[3] += 16;
            // v26.0 Wave 4H-B (#64): Lift BloodWarlord Tech priority until res >= 6 so it stops fighting spell-starved!
            if (cp->cplayer->statictics.numberOfThingsResearched < 6 && pendingRes > 0) {
                scores[1] += 26;
            }
            break;
        case PlayerTactics::KeeperArchetype::ShadowRaider:
            scores[3] += 14;
            scores[4] += 10;
            break;
        case PlayerTactics::KeeperArchetype::NecroLord:
            scores[0] += 16;
            scores[1] += 12;
            break;
        case PlayerTactics::KeeperArchetype::IronBastion:
            scores[2] += 22;
            scores[4] += 10;
            break;
        case PlayerTactics::KeeperArchetype::CrimsonAssassin:
            scores[3] += 18;
            scores[0] += 12;
            break;
        case PlayerTactics::KeeperArchetype::PyroDespot:
            scores[1] += 20;
            scores[3] += 12;
            break;
        case PlayerTactics::KeeperArchetype::GoldenTycoon:
            scores[4] += (gold < 16000 ? 18 : 6);
            scores[0] += 16;
            break;
        case PlayerTactics::KeeperArchetype::SiegeBreaker:
            scores[3] += 20;
            scores[0] += 10;
            break;
        }
        // v26.0 Wave 4H-B (#16): Stop 70.8% FortifiedEngineer drift — split opponent counter-doctrines
        // cleanly by archetype identity (Arcane/Aggressive Keepers counter HeavySiege/TurtleFortifier with
        // ArcaneResearch/EarlyPressure instead of all collapsing into FortifiedEngineer!).
        bool isFortArch = (tactics.archetype == PlayerTactics::KeeperArchetype::Trapmaster
                           || tactics.archetype == PlayerTactics::KeeperArchetype::IronBastion);
        bool isArcaneArch = (tactics.archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord
                             || tactics.archetype == PlayerTactics::KeeperArchetype::PyroDespot
                             || tactics.archetype == PlayerTactics::KeeperArchetype::NecroLord
                             || tactics.archetype == PlayerTactics::KeeperArchetype::DarkInquisitor);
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

        if (changed || shouldLogThrottled(tactics.doctrineLogSet, tactics.lastDoctrineLogTick, tick, 600u)) {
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
                + (arch == PlayerTactics::KeeperArchetype::NecroLord ? 15 : 0)
                + (inv.prison.rooms > 0 ? 20 : 0)
                + (inv.torture.rooms > 0 ? 15 : 0)
                + (tactics.goodHeroesSeen ? 15 : 0);

            syn.casterPreserveWeight = 20
                + (arch == PlayerTactics::KeeperArchetype::ArcaneOverlord ? 45 : 0)
                + (arch == PlayerTactics::KeeperArchetype::NecroLord ? 20 : 0)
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

            syn.necroWeight = 10
                + (arch == PlayerTactics::KeeperArchetype::NecroLord ? 65 : 0)
                + (inv.graveyard.rooms > 0 ? 15 : 0)
                + (inv.prison.rooms > 0 ? 10 : 0);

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

            const int domVals[12] = {
                syn.trapKillboxWeight, syn.captureWeight, syn.casterPreserveWeight, syn.tempoBlitzWeight,
                syn.veteranSnowballWeight, syn.guerillaRaidWeight, syn.necroWeight, syn.bastionWeight,
                syn.assassinWeight, syn.pyroWeight, syn.tycoonWeight, syn.siegeWeight
            };
            static const char *kDomNames[12] = {
                "TrapKillbox", "InquisitorCapture", "ArcanePreserve", "TempoBlitz",
                "BloodWarlord", "ShadowRaider", "NecroLord", "IronBastion",
                "CrimsonAssassin", "PyroDespot", "GoldenTycoon", "SiegeBreaker"
            };
            int dom = 0, domVal = domVals[0];
            for (int di = 1; di < 12; ++di) {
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
                      "weights=(trap=%d cap=%d(%d) cast=%d blitz=%d vet=%d raid=%d necro=%d bast=%d assn=%d pyro=%d tyc=%d siege=%d)",
                      (int) cp->cplayer->f0_tagId, tick, kDomNames[dom], domVal,
                      syn.trapKillboxWeight, syn.captureWeight, (int) syn.captureModeActive,
                      syn.casterPreserveWeight, syn.tempoBlitzWeight,
                      syn.veteranSnowballWeight, syn.guerillaRaidWeight,
                      syn.necroWeight, syn.bastionWeight, syn.assassinWeight,
                      syn.pyroWeight, syn.tycoonWeight, syn.siegeWeight);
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
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0; ) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            pTag = other->nextIdx;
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
        // v26.0 Wave 4H-B (#64): Restrain ShadowRaider early aggressive push until Heal is unlocked AND
        // army >= 8 combat units (fixes 1/7 winrate from premature early feed!).
        bool shadowRaiderEarlyHold = (tactics.archetype == PlayerTactics::KeeperArchetype::ShadowRaider
                                      && !goldExhausted
                                      && (cp->cplayer->fun_4BAFA0(kSpellHeal) != 3 || stats.combatCount < 8));
        if (!shadowRaiderEarlyHold
            && anyKnownTarget && stats.combatCount >= std::max(4, (int) cp->iAMinimumCreatures)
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
        scores[4] = (heartThreat || tactics.macroPhase == PlayerTactics::MacroPhase::UnderSiege) ? 120 : 10;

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
            bool cooldownOk = (tick < tactics.opPlanChangeTick) || ((tick - tactics.opPlanChangeTick) >= 600u);
            if (emergencyJump || (cooldownOk && scores[bestIdx] >= scores[curIdx] + 18)) {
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

    void evaluateTacticalPattern(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                 const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv) {
        if (!patch::smart_ai::smartTacticalPatterns() || !cp || !cp->cplayer || !cp->world) return;
        if (!g_aiState.tacticalPatternsInitLogged) {
            g_aiState.tacticalPatternsInitLogged = true;
            aiLog("[smart_ai] smart-tactical-patterns enabled: 5 patterns + per-player StyleBias with 240t hysteresis");
        }

        if (!tactics.styleBiasInit) {
            tactics.styleBiasInit = true;
            uint32_t h = (effectiveMatchSeed(cp) ^ ((uint32_t) cp->cplayer->f0_tagId * 2654435761u)) >> 8;
            if ((cp->flags2 & MCPF2_NeverAttack) != 0) {
                tactics.styleBias = ((h & 1u) != 0) ? PlayerTactics::StyleBias::Fortress
                                                     : PlayerTactics::StyleBias::Arcane;
            } else if ((cp->buildFlags & MCPBF_IAOnlyAttackAttackers) != 0) {
                tactics.styleBias = PlayerTactics::StyleBias::Fortress;
            } else {
                tactics.styleBias = (PlayerTactics::StyleBias) (h % 5u);
            }
            tactics.patternBaseLosses = tactics.totalArmyLosses;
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
            if (!poi.scouted && poi.kind != 4u) ++unscoutedPois;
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
            bool cooldownOk = (tick < tactics.patternChangeTick) || ((tick - tactics.patternChangeTick) >= 480u);
            if (urgentRecover || urgentEco || outcomeForced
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

        if (changed || shouldLogThrottled(tactics.patternLogSet, tactics.lastPatternLogTick, tick, 600u)) {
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

        if (strcmp(errTag, "none") != 0
            || shouldLogThrottled(oc.logSet, oc.lastLogTick, tick, 600u)) {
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
                           || oldArch == PlayerTactics::KeeperArchetype::GoldenTycoon
                           || oldArch == PlayerTactics::KeeperArchetype::NecroLord)) {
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
                tactics.archetypePivoted = true;
                aiLog("[smart_ai] midgame-pivot: player=%d tick=%u %s -> %s (reason=%s fort=%d obsPwr=%d ownArmy=%d)",
                      (int) cp->cplayer->f0_tagId, tick, keeperArchetypeName(oldArch), keeperArchetypeName(newArch),
                      pivotReason, totObsDoors + totObsTraps, maxObsPwr, ownArmy);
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
            if ((totObsDoors + totObsTraps) >= 4
                || (anyWorkshop && recentAtk == 0 && tick > 5000u)) {
                considerProf(PlayerTactics::OpponentProfile::TurtleFortifier, 52 + (totObsDoors + totObsTraps) * 7);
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

        if (changed || shouldLogThrottled(tactics.opponentLogSet, tactics.lastOpponentLogTick, tick, 600u)) {
            aiLog("[smart_ai] OPPONENT_PROFILE tick=%u player=%u profile=%s conf=%d counter=%s "
                  "obs=(pwr=%d M=%d R=%d Mag=%d maxLv=%d d=%d t=%d rm=%d sec=%d)",
                  tick, (unsigned) cp->cplayer->f0_tagId,
                  opponentProfileName(tactics.opponentProfile), tactics.opponentConfidence,
                  countermeasureName(tactics.opponentProfile),
                  maxObsPwr, totObsMelee, totObsRanged, totObsMagic, maxObsLvl,
                  totObsDoors, totObsTraps, totObsRooms, sectors);
        }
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

    // v26.0 Wave 4E (#38): 600t cooldown against rebuilding a just-sold stalled 2x2 room while cash-poor (<4500g).
    if (PlayerTactics *sellTac = findTactics(cp)) {
        if (sellTac->lastBrokenRoomSellType != 0u && baseType == (int) sellTac->lastBrokenRoomSellType
            && sellTac->lastBrokenRoomSellTick > 0u && tick >= sellTac->lastBrokenRoomSellTick
            && (tick - sellTac->lastBrokenRoomSellTick) < 600u && money < 4500) {
            cp->flags &= ~MCPF_NextRoomToBuildSet;
            cp->nextRoomToBuild = CRoom_typeId_Entrance;
            return;
        }
    }

    // v26.0 Wave 4G (#51): Protect 1st Library from being overwritten by vanilla Workshop/CombatPit/Training/Prison
    // while money < 11,000g (fixes G05_DwarfMines P4 finishing 19.5k ticks with Lib=0, res=0!).
    if (baseType == CRoom_typeId_Workshop || baseType == CRoom_typeId_CombatPit
        || baseType == CRoom_typeId_unk_7 || baseType == CRoom_typeId_Prison) {
        if (money < 11000 && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3
            && !isRoomBuildDisabled(cp, CRoom_typeId_Library)) {
            RoomInventory libChkInv;
            collectRoomInventory(cp, libChkInv);
            if (libChkInv.library.rooms == 0 && libChkInv.lair.rooms > 0 && libChkInv.hatchery.rooms > 0) {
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
        || baseType == CRoom_typeId_Treasury || baseType == CRoom_typeId_unk_7) {
        RoomInventory capInv;
        collectRoomInventory(cp, capInv);
        PlayerTactics *sanTactics = findTactics(cp);
        if (baseType == CRoom_typeId_unk_2 && capInv.lair.rooms >= 2) {
            PlayerEconomyStats capStats = computePlayerEconomyStats(cp->world, cp->cplayer);
            int lairDemand = std::max(capInv.lair.used, capStats.combatCount);
            if (capInv.lair.capacity >= lairDemand + 8) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                return;
            }
        } else if (baseType == CRoom_typeId_Hatchery && capInv.hatchery.rooms >= 2
                   && capInv.hatchery.slabs >= 18) {
            cp->flags &= ~MCPF_NextRoomToBuildSet;
            cp->nextRoomToBuild = CRoom_typeId_Entrance;
            return;
        } else if (baseType == CRoom_typeId_Treasury) {
            int maxTrsSlabs = (sanTactics && sanTactics->synergy.tycoonWeight >= 55) ? 20 : 16;
            bool missingCoreTech =
                (capInv.library.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_Library))
                || (capInv.combatPit.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit))
                || (capInv.workshop.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_Workshop) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_Workshop))
                || (capInv.prison.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_Prison) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_Prison))
                || (capInv.torture.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom))
                || (capInv.temple.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_Temple) == 3 && !isRoomBuildDisabled(cp, CRoom_typeId_Temple));
            if (capInv.treasury.slabs >= maxTrsSlabs
                || (capInv.treasury.slabs >= 9 && money >= 32000 && missingCoreTech)) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                return;
            }
        } else if (baseType == CRoom_typeId_unk_7 && smartArenaFirstEconomy()
                   && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                   && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit)
                   && cp->cplayer->GetNumberOfCreaturesOfType(9u) == 0
                   && cp->cplayer->GetNumberOfCreaturesOfType(8u) == 0
                   && money < 25000
                   && (capInv.combatPit.rooms == 0 || capInv.workshop.rooms == 0)) {
            cp->flags &= ~MCPF_NextRoomToBuildSet;
            cp->nextRoomToBuild = CRoom_typeId_Entrance;
            return;
        }
    }

    // v13.5: Prevent vanilla msg 0x2A ("Library full") from forcing a duplicate
    // Library (Lib=2) before the AI has built its basic Workshop and Training Room.
    if ((smartRoomPlanning() || smartPaydayRoomBudget() || smartEndgameEconomy())
        && baseType == CRoom_typeId_Library) {
        RoomInventory libInv;
        collectRoomInventory(cp, libInv);
        if (libInv.library.rooms >= 1) {
            bool needWorkshop = (libInv.workshop.rooms == 0
                                 && cp->cplayer->fun_4BAB20(CRoom_typeId_Workshop) == 3
                                 && !isRoomBuildDisabled(cp, CRoom_typeId_Workshop));
            bool needArenaOrTraining = (libInv.combatPit.rooms == 0 && libInv.training.rooms == 0
                                        && ((cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
                                             && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit))
                                            || (cp->cplayer->fun_4BAB20(CRoom_typeId_unk_7) == 3
                                                && !isRoomBuildDisabled(cp, CRoom_typeId_unk_7))));
            if (needWorkshop || needArenaOrTraining) {
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->nextRoomToBuild = CRoom_typeId_Entrance;
                PlayerTactics *tactics = findOrCreateTactics(cp);
                if (!tactics || shouldLogThrottled(tactics->dupLibBlockLogSet,
                                                   tactics->lastDupLibBlockLogTick, tick, 300u)) {
                    aiLog("[smart_ai] smart-room-planning: player=%d tick=%u blocked duplicate Library "
                          "(Lib=%d) until core rooms built (needWorkshop=%d needArenaOrTraining=%d)",
                          (int) cp->cplayer->f0_tagId, tick, libInv.library.rooms,
                          (int) needWorkshop, (int) needArenaOrTraining);
                }
                return;
            }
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
                                             && tactics
                                             && tactics->roomStrategyMode == PlayerTactics::RoomStrategyMode::EarlyMilitaryDefense
                                             && money >= minCost3x3 + 1500);

            if (duplicateTraining || (!allowSingleEarlyTraining && (holdTechFirst || money < minCost3x3 + reserve))) {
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
    if (!isRoomBuildDisabled(cp, baseType)) return false;

    logRoomBuildBlocked(cp, (int) cp->currentRoomToBuild, "task-abort");
    cp->flags = (cp->flags & ~MCPF_Task) | task_toFlags(0);
    cp->flags = (cp->flags & ~MCPF_NextTask) | nextTask_toFlags(0);
    cp->taskTimeCounter = 0;
    cp->currentRoomToBuild = 0;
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
        CRoom_typeId_Graveyard,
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
        CRoom_typeId_Graveyard,
        CRoom_typeId_Casino,
    };
    static const uint8_t kPriorityLategame[] = {
        CRoom_typeId_Treasury,
        CRoom_typeId_unk_2,        // Lair
        CRoom_typeId_Hatchery,
        CRoom_typeId_CombatPit,
        CRoom_typeId_Temple,
        CRoom_typeId_Graveyard,
        CRoom_typeId_TortureRoom,
        CRoom_typeId_Workshop,
        CRoom_typeId_Prison,
        CRoom_typeId_Library,
        CRoom_typeId_GuardPost,
        CRoom_typeId_unk_7,        // Training Room
        CRoom_typeId_Casino,
    };

    static const uint8_t kPriorityOpeningArena[] = {
        CRoom_typeId_Treasury,
        CRoom_typeId_unk_2,        // Lair
        CRoom_typeId_Hatchery,
        CRoom_typeId_Library,
        CRoom_typeId_CombatPit,
        CRoom_typeId_unk_7,        // Training Room
        CRoom_typeId_Prison,
        CRoom_typeId_TortureRoom,
        CRoom_typeId_Workshop,
        CRoom_typeId_Graveyard,
        CRoom_typeId_Temple,
        CRoom_typeId_Casino,
    };
    static const uint8_t kPriorityMidgameArena[] = {
        CRoom_typeId_Treasury,
        CRoom_typeId_unk_2,        // Lair
        CRoom_typeId_Hatchery,
        CRoom_typeId_Library,
        CRoom_typeId_CombatPit,
        CRoom_typeId_Prison,
        CRoom_typeId_TortureRoom,
        CRoom_typeId_Workshop,
        CRoom_typeId_unk_7,        // Training Room
        CRoom_typeId_Graveyard,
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

    if (smartMacroStrategy() && tactics && tactics->needLairOrHatchery) {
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
    // v21.4: Heart holds 16,000g — never burn 1,800g on a premature Treasury when gold < 10,500
    // and Library is missing & buildable (eliminates 0-Heal / tick-5600 Library stalls!).
    bool deferFirstTreasuryNow = smartForwardTreasury()
                                 && preInv.treasury.rooms == 0 && preInv.library.rooms == 0
                                 && cp->cplayer->fun_4BAB20(CRoom_typeId_Library) == 3
                                 && !isRoomBuildDisabled(cp, CRoom_typeId_Library)
                                 && money < 10500;
    // v21.4: Detect immediate stock-DK2 room placement abort (no 3x3 diggable cavity on tight islands/full bases)
    // when selectNextRoomToBuild is called again within <= 180t and the selected room still doesn't exist!
    if (tactics && tactics->lastSelectedRoomType > 0u && tactics->lastSelectedRoomType < 32u
        && tactics->lastSelectedRoomTick > 0u && tick > tactics->lastSelectedRoomTick
        && (tick - tactics->lastSelectedRoomTick) <= 180u
        && (cp->currentRoomToBuild & 0x7F) != tactics->lastSelectedRoomType) {
        dk2::CRoom *chkRoom = nullptr;
        if (cp->cplayer->findRoomOfType((char) tactics->lastSelectedRoomType, &chkRoom) == 0) {
            uint8_t rt = tactics->lastSelectedRoomType;
            if (tactics->roomBuildFailCount[rt] < 6u) {
                ++tactics->roomBuildFailCount[rt];
            }
            uint32_t cd = (tactics->roomBuildFailCount[rt] == 1u) ? 300u
                          : ((tactics->roomBuildFailCount[rt] == 2u) ? 600u
                             : ((tactics->roomBuildFailCount[rt] == 3u) ? 1200u : 2400u));
            tactics->roomBuildCooldownUntil[rt] = tick + cd;
            tactics->lastSelectedRoomType = 0u;
        }
    }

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
        if (hasExisting && paydayBudget && roomTy == CRoom_typeId_unk_2) {
            int lairDemand = std::max(preInv.lair.used, preStats.combatCount);
            bool capTight = (preInv.lair.capacity > 0 && lairDemand + 1 >= preInv.lair.capacity);
            bool boxedRichLair = (preInv.lair.slabs < 20 && tactics && tactics->lairExpandBlocked && money >= 30000);
            allowSecondLair = (preInv.lair.rooms < 2 && preInv.lair.slabs < 25
                               && (boxedRichLair
                                   || (capTight && ((tactics && tactics->lairExpandBlocked) || lairDemand >= preInv.lair.capacity + 1))));
        }
        bool needTortureAfterPrison = (preInv.prison.rooms > 0 && preInv.torture.rooms == 0
                                       && cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom) == 3
                                       && !isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom));
        bool allowSecondPit = false;
        bool bwSecondPitEligible = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::BloodWarlord
                                    && preInv.combatPit.rooms == 1 && preInv.combatPit.slabs <= 25
                                    && preInv.workshop.rooms > 0 && money >= 16000
                                    && preStats.avgLevelTenths < 45);
        if (hasExisting && smartArenaRotation() && roomTy == CRoom_typeId_CombatPit
            && preInv.combatPit.rooms == 1
            && (preInv.combatPit.slabs < 16 || bwSecondPitEligible)
            && (preStats.combatCount >= 12 || bwSecondPitEligible) && hasLibraryOrUnavailable(cp, preInv)
            && !needTortureAfterPrison
            && (preInv.workshop.rooms > 0 || money >= (tactics && tactics->synergy.tycoonWeight >= 55 ? 12000 : 16000))
            && !paydayTight) {
            allowSecondPit = true;
        }
        // v25.0 + v26.0 Wave 4C (#23) + Wave 4E (#39) + Wave 4G (#51): Allow a 2nd Library when our sole Library's
        // physical bookcase shelves have 0 free slots (0x004E0EC0..0x004E10D8) and research is pending!
        // Fallback at t>=6000 & res<=4 & money>=5400 handles busy-Imp dig-expand stalls (G20_BastionFour P6)!
        bool allowSecondLibrary = false;
        if (hasExisting && roomTy == CRoom_typeId_Library
            && preInv.library.rooms == 1 && tick >= 2400u
            && countPendingResearch(cp->world, cp->cplayer) > 0
            && (!paydayTight
                || (tactics && tactics->libExpandBlocked && money >= 6000)
                || (tick >= 6000u && cp->cplayer->statictics.numberOfThingsResearched <= 4 && money >= 5400))) {
            if (!hasFreeLibraryBookcaseSlotCached(cp)) {
                allowSecondLibrary = true;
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
        if (hasExisting && !allowSecondLair && !allowSecondPit && !allowSecondLibrary && !allowSecondTreasury) continue;
        // v25.0b (#11): Defensive archetypes (Trapmaster / IronBastion / SiegeBreaker) optionally build
        // a compact GuardPost once core tech (Library + CombatPit + Workshop + Prison + TortureRoom) is online
        // and gold is abundant (>=12k, never stealing TortureRoom's gold!).
        if (roomTy == CRoom_typeId_GuardPost) {
            bool defArch = tactics && (tactics->archetype == PlayerTactics::KeeperArchetype::Trapmaster
                                       || tactics->archetype == PlayerTactics::KeeperArchetype::IronBastion
                                       || tactics->archetype == PlayerTactics::KeeperArchetype::SiegeBreaker
                                       || tactics->midgameGambit == 3u);
            if (!defArch || preInv.library.rooms == 0 || preInv.combatPit.rooms == 0
                || preInv.workshop.rooms == 0 || preInv.prison.rooms == 0
                || needTortureAfterPrison || paydayTight || money < 12000) {
                continue;
            }
        }
        if (roomTy == (cp->currentRoomToBuild & 0x7F)) continue;
        if (roomTy == CRoom_typeId_Temple && deferTempleNow) continue;
        if (roomTy == CRoom_typeId_Treasury && deferFirstTreasuryNow) continue;
        // v21.2 + v26.0 Wave 4H-C (#12 NecroLord): save 18,000g for Graveyard AFTER Workshop is also built!
        if (tactics && tactics->synergy.necroWeight >= 55
            && preInv.graveyard.rooms == 0 && preInv.combatPit.rooms > 0
            && preInv.library.rooms > 0 && preInv.prison.rooms > 0
            && (preInv.workshop.rooms > 0 || isRoomBuildDisabled(cp, CRoom_typeId_Workshop))
            && cp->cplayer->fun_4BAB20(CRoom_typeId_Graveyard) == 3
            && !isRoomBuildDisabled(cp, CRoom_typeId_Graveyard)
            && money >= 8500 && money < 18500
            && (roomTy == CRoom_typeId_unk_7 || roomTy == CRoom_typeId_Casino || roomTy == CRoom_typeId_Temple)) {
            continue;
        }
        // v21.3/v24.0: Never burn 4500-5400g on Training/Workshop when Library is built & we are saving
        // for a real 4x4 CombatPit (12,000g) instead of a cramped 3x3!
        if (smartArenaFirstEconomy() && preInv.combatPit.rooms == 0 && preInv.library.rooms > 0
            && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
            && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit)
            && money >= 4200 && money < 12200
            && (roomTy == CRoom_typeId_unk_7 || roomTy == CRoom_typeId_Workshop)) {
            continue;
        }
        // v24.0 + v26.0 (#16c + Wave 4H-C #12 PyroDespot): Skip redundant 3x3 Training Room when CombatPit is
        // available (PyroDespot allowed from money >= 14,000 AFTER CombatPit+Workshop+Prison, never early drain!).
        if (smartArenaFirstEconomy() && roomTy == CRoom_typeId_unk_7
            && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
            && !isRoomBuildDisabled(cp, CRoom_typeId_CombatPit)
            && cp->cplayer->GetNumberOfCreaturesOfType(9u) == 0
            && cp->cplayer->GetNumberOfCreaturesOfType(8u) == 0
            && (preInv.combatPit.rooms == 0 || preInv.workshop.rooms == 0
                || (preInv.prison.rooms == 0 && cp->cplayer->fun_4BAB20(CRoom_typeId_Prison) == 3)
                || needTortureAfterPrison
                || (money < 25000 && (!tactics || tactics->archetype != PlayerTactics::KeeperArchetype::PyroDespot || money < 14000)))) {
            continue;
        }
        // v26.0 Wave 4E (#38): Skip rebuilding a just-sold stalled func=0 secondary room for 600t while money < 4500.
        if (tactics && tactics->lastBrokenRoomSellType != 0u && roomTy == (int) tactics->lastBrokenRoomSellType
            && tactics->lastBrokenRoomSellTick > 0u && tick >= tactics->lastBrokenRoomSellTick
            && (tick - tactics->lastBrokenRoomSellTick) < 600u && money < 4500) {
            continue;
        }
        // v21.3/v23.5 + v26.0 Wave 4F (#43): Save up 13,500g for TortureRoom (Dark Mistresses & prisoner conversion!)
        // once Library + CombatPit + Prison are online — especially when live prisoners are ALREADY waiting in Prison!
        if (needTortureAfterPrison && preInv.combatPit.rooms > 0 && preInv.library.rooms > 0) {
            bool highCapPrio = (preInv.prison.used >= 1)
                               || (tactics && (tactics->synergy.captureWeight >= 55 || tactics->synergy.assassinWeight >= 55));
            if (highCapPrio && money >= 6500 && money < 14000
                && (roomTy == CRoom_typeId_unk_7 || roomTy == CRoom_typeId_Workshop
                    || roomTy == CRoom_typeId_Casino || roomTy == CRoom_typeId_Temple)) {
                continue;
            }
            bool isNecroArch = tactics && tactics->synergy.necroWeight >= 55;
            if (!highCapPrio && preInv.workshop.rooms > 0 && money >= 8000 && money < 14000
                && (roomTy == CRoom_typeId_unk_7 || roomTy == CRoom_typeId_Casino
                    || (!isNecroArch && roomTy == CRoom_typeId_Graveyard))) {
                continue;
            }
        }
        // v13.7 smart-prison-torture-priority: never let TortureRoom (13500g) stall
        // room selection before Prison (6750g) is built when Prison is buildable.
        if (smartPrisonTorturePriority() && roomTy == CRoom_typeId_TortureRoom
            && preInv.prison.rooms == 0
            && cp->cplayer->fun_4BAB20(CRoom_typeId_Prison) == 3
            && !isRoomBuildDisabled(cp, CRoom_typeId_Prison)) {
            continue;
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
        // v22.2: Allow affordable 3x3 starter Temple (27k) upfront for Warlock mana prayer;
        // tryExpandTempleForDarkAngels() organically grows it to 16 slabs (4x4) for Dark Angels!
        if (roomTy == CRoom_typeId_Temple && money >= slabCost * 16 + 4000
            && (smartEndgameEconomy() || smartArenaFirstEconomy())
            && (!tactics || tactics->roomBuildFailCount[CRoom_typeId_Temple] < 2)) {
            minSlabs = std::max(16, er.targetSlabs);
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
        if (cooledFallbackCount > 0) {
            return true;
        }
        return false;
    }

    bool contextualActive = smartContextualStrategy() && tactics != nullptr;
    if (contextualActive || doctrineActive) {
        if (contextualActive) {
            evaluateContextualRoomStrategy(cp, *tactics);
        }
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
    int libReserve = (contextualActive && tactics) ? tactics->effectiveLibraryReserve : libraryReserveGold();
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
        int tortureWagePct = (arbRooms.prison.used > 0) ? 15 : 40;
        bool isCoreTechRoom = (eligible[i].typeId == CRoom_typeId_Workshop
                               || eligible[i].typeId == CRoom_typeId_unk_7
                               || eligible[i].typeId == CRoom_typeId_Prison
                               || eligible[i].typeId == CRoom_typeId_CombatPit);
        int wagePct = (eligible[i].typeId == CRoom_typeId_TortureRoom && smartEndgameEconomy())
                      ? tortureWagePct
                      : ((paydayBudget && isCoreTechRoom && preStats.ticksToPayday > 900)
                         ? 35
                         : (smartEndgameEconomy() ? 50 : 60));
        // v25.0: Unblock TortureRoom (with Prison) & Temple (with core rooms) from paydayTight when
        // ticksToPayday > 900 AND 40-50% wage reserve stays intact (previously 50.1% paydayTight froze both!).
        bool allowTortureMidExit = (smartEndgameEconomy() && eligible[i].typeId == CRoom_typeId_TortureRoom
                                    && preInv.prison.rooms > 0 && preInv.torture.rooms == 0
                                    && preStats.ticksToPayday > 900
                                    && money >= eligible[i].minCost + (preStats.totalWage * 40) / 100);
        bool allowTempleMidExit = (smartEndgameEconomy() && eligible[i].typeId == CRoom_typeId_Temple
                                   && !deferTempleNow && preInv.temple.rooms == 0
                                   && preStats.ticksToPayday > 900
                                   && money >= eligible[i].minCost + (preStats.totalWage * 50) / 100);
        bool allowMidPaydayExit = (!tactics || !tactics->paydayTight)
                                  || (paydayBudget && isCoreTechRoom && preStats.ticksToPayday > 900)
                                  || (smartEndgameEconomy() && eligible[i].typeId == CRoom_typeId_TortureRoom && arbRooms.prison.used > 0)
                                  || allowTortureMidExit
                                  || allowTempleMidExit;
        bool livePrisonerTorture = (eligible[i].typeId == CRoom_typeId_TortureRoom
                                    && preInv.prison.rooms > 0 && arbRooms.prison.used > 0);
        // v21.3 DarkInquisitor & CrimsonAssassin: allow signature TortureRoom through midTechExit once Pit+Prison exist!
        bool sigTortureExit = (eligible[i].typeId == CRoom_typeId_TortureRoom
                               && preInv.torture.rooms == 0 && preInv.prison.rooms > 0 && preInv.combatPit.rooms > 0
                               && tactics && (tactics->synergy.captureWeight >= 55 || tactics->synergy.assassinWeight >= 55));
        // v21.1 NecroLord: allow early Graveyard through midTechExit once CombatPit is online so NecroLord actually builds Graveyards!
        bool necroGraveyardExit = (eligible[i].typeId == CRoom_typeId_Graveyard
                                   && preInv.graveyard.rooms == 0 && preInv.combatPit.rooms > 0
                                   && tactics && tactics->synergy.necroWeight >= 55);
        int midTechBuffer = livePrisonerTorture
                            ? 1000
                            : ((necroGraveyardExit || sigTortureExit) ? 1500
                               : std::max((preStats.totalWage * wagePct) / 100,
                                          (paydayBudget && preStats.ticksToPayday <= 900) ? 1500 : 500));
        bool midTechExit = (smartManaArbitrage() || paydayBudget) && tactics && hasLibraryOrUnavailable(cp, preInv)
                           && (allowMidPaydayExit || necroGraveyardExit || sigTortureExit)
                           && preStats.ticksToPayday > (livePrisonerTorture ? 300 : 500)
                           && (livePrisonerTorture || necroGraveyardExit || sigTortureExit || tactics->goldNetPer300Ticks >= 0
                               || (paydayBudget && isCoreTechRoom && preStats.ticksToPayday > 900))
                           && (isCoreTechRoom
                               || necroGraveyardExit
                               || sigTortureExit
                               || (eligible[i].typeId == CRoom_typeId_Temple
                                   && !deferTempleNow
                                   && (tactics->unhappyCount >= 3 || (smartEndgameEconomy() && money >= eligible[i].minCost + (preStats.totalWage * 50) / 100)))
                               || (smartEndgameEconomy()
                                   && eligible[i].typeId == CRoom_typeId_TortureRoom
                                   && preInv.prison.rooms > 0))
                           && money >= eligible[i].minCost + midTechBuffer;
        if (paydayTight && !urgentRoom && !midTechExit) continue;
        int avail = (urgentRoom || midTechExit) ? money : spendableMoney;
        if (holdForLibrary && eligible[i].typeId != CRoom_typeId_Treasury
            && eligible[i].typeId != CRoom_typeId_unk_2
            && eligible[i].typeId != CRoom_typeId_Hatchery
            && eligible[i].typeId != CRoom_typeId_Library) {
            avail = std::max(0, avail - libReserve);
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
        if (!tactics || shouldLogThrottled(tactics->roomPlanLogSet, tactics->lastRoomPlanLogTick, tick, 300u)) {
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
        if (!hasEntrance && hasBriefingPortal) {
            cp->flags |= MCPF_NextRoomToBuildSet;
            cp->nextRoomToBuild = CRoom_typeId_Entrance;
            if (shouldLogThrottled(tactics->lowGoldRoomSkipLogSet, tactics->lastLowGoldRoomSkipLogTick, tick, 600u)) {
                aiLog("[smart_ai] smart-room-planning: player=%d tick=%u gold=%d<%d -> claiming starting Entrance first",
                      (int) cp->cplayer->f0_tagId, tick, money, cheapest->minCost);
            }
            return true;
        }

        if ((cp->flagsFFFF & 2) != 0 && activeGoldTasks == 0) {
            cp->fun_4FD590();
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
            // v21.3: Pass 2 MUST also respect holdForLibrary (never dump 4500g into Training when 73g short of Library!)
            if (holdForLibrary && eligible[i].typeId != CRoom_typeId_Treasury
                && eligible[i].typeId != CRoom_typeId_unk_2
                && eligible[i].typeId != CRoom_typeId_Hatchery
                && eligible[i].typeId != CRoom_typeId_Library) {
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
        bool prefer4x4 = (roomTy == CRoom_typeId_Temple
                          || (preDugMap && (roomTy == CRoom_typeId_Library || roomTy == CRoom_typeId_CombatPit
                                            || roomTy == CRoom_typeId_Workshop)));
        int side = (prefer4x4 && money >= slabCost * 16 + 300) ? 4 : 3;
        int neededSlabs = side * side;
        // v22.8: Require +300g buffer so open-floor-room NEVER stops halfway at 7/9 broken slabs!
        if (slabCost > 0 && money < slabCost * neededSlabs + 300) {
            if (side == 4 && money >= slabCost * 9 + 300) {
                side = 3;
                neededSlabs = 9;
            } else {
                return false;
            }
        }
        if (hasRealCombatImpl(cp) || tactics->situation.heartInDanger) return false;
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart) return false;
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (mapW <= 8 || mapH <= 8) return false;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int hx = (int) heart->x;
        int hy = (int) heart->y;
        int minX = std::max(2, hx - 28);
        int maxX = std::min(mapW - 2 - side, hx + 28);
        int minY = std::max(2, hy - 28);
        int maxY = std::min(mapH - 2 - side, hy + 28);

        int bestX = -1, bestY = -1;
        int bestScore = INT32_MIN;
        for (int y = minY; y <= maxY; ++y) {
            for (int x = minX; x <= maxX; ++x) {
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

                // Ensure at least 2 walkable perimeter exits & reward neat wall/room adjacency
                int exits = 0;
                int neatAdj = 0;
                for (int i = 0; i < side; ++i) {
                    const int px[4] = {x + i, x + i, x - 1, x + side};
                    const int py[4] = {y - 1, y + side, y + i, y + i};
                    for (int s = 0; s < 4; ++s) {
                        dk2::MyMapElement *pme = cp->world->v_getMapElem(px[s], py[s]);
                        if (!pme) continue;
                        dk2::MyTerrainDataObj *ptd = cp->world->v_f70_508DD0_getTerrainDataObj(pme->arr6DA4A8_idx);
                        if ((pme->_playerIdFFF & 0x0FFFu) == myTag && isTerrainWalkableFloor(ptd)) {
                            ++exits;
                            if ((pme->_roomIdFFF & 0x0FFFu) != 0) ++neatAdj;
                        } else if (!isTerrainWalkableFloor(ptd)) {
                            ++neatAdj;
                        }
                    }
                }
                if (exits < 2) continue;

                int cx = x + side / 2;
                int cy = y + side / 2;
                int dHeart = std::max(std::abs(cx - hx), std::abs(cy - hy));
                int sc = 400 - dHeart * 12 + neatAdj * 8 + ((dHeart >= 4 && dHeart <= 14) ? 50 : 0);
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
        bool digCarveStalled = preDugBase
                               || (tactics->roomBuildFailCount[chosen->typeId] >= 2u)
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
    if (tactics) {
        tactics->lastSelectedRoomType = chosen->typeId;
        tactics->lastSelectedRoomTick = tick;
    }

    if (!tactics || shouldLogThrottled(tactics->roomPlanLogSet, tactics->lastRoomPlanLogTick, tick, 300u)) {
        aiLog("[smart_ai] smart-room-planning: player=%d tick=%u selected=%u(%s) pass=%d "
              "gold=%d minCost3x3=%d targetSlabs=%d",
              cp->cplayer->f0_tagId, tick, (unsigned) chosen->typeId,
              friendlyRoomName((int) chosen->typeId), chosenPass,
              money, chosen->minCost, chosen->targetSlabs);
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

    int rt = (int) (cp->currentRoomToBuild & 0x7Fu);
    if (rt == 0 && (cp->flags & MCPF_NextRoomToBuildSet) != 0) {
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

namespace {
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

    uint16_t roomTag = cp->cplayer->roomList;
    for (int guard = 0; guard < 256 && isValidRoomTag(roomTag); ++guard) {
        dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[roomTag];
        uint16_t nextTag = room->playerRoomListNodeY;
        if (!room->destroyed && !room->beingDeleted && room->functional != 0
            && room->playerId == cp->cplayer->f0_tagId
            && isRoomSafeForNonCombat(cp, room, hotPoints, hotCount, tick)) {
            if (room->typeId == kRoomTraining && trainingCount < 16) {
                trainingRooms[trainingCount++] = room;
            } else if (room->typeId == kRoomCombatPit && pitCount < 16) {
                combatPits[pitCount++] = room;
            }
        }
        if (nextTag == roomTag) break;
        roomTag = nextTag;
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
                             c->f0_tagId, tick, 180u)) {
            continue;
        }
        int hp = creatureHealthPercent(c);
        int lvl = (int) c->level;
        bool isSkel = forbidSkels && isSkeletonCreature(c);
        bool isWarlock = isWarlockCreature(c);
        // v26.0 Wave 4B (#19): Unified isProtectedResearcher() — protects needed Library researchers while
        // freeing Almeric & surplus Warlocks to power-level in CombatPit once core spells (Heal+Bolt+Inferno) are unlocked!
        bool fullCoreSpellsNow = (cp->cplayer->fun_4BAFA0(kSpellHeal) != 2
                                  && cp->cplayer->fun_4BAFA0(kSpellThunderbolt) != 2
                                  && cp->cplayer->fun_4BAFA0(kSpellInferno) != 2);
        if (isProtectedResearcher(cp, c)
            || isProtectedWorkshopCrafter(cp, c)
            || (!fullCoreSpellsNow && reserveWarlocksForLib && creatureHasJob(c, kJobResearch))) {
            continue;
        }
        bool isEarlyFiller = (c->typeId == 7 || c->typeId == 33 || c->typeId == 12 || c->typeId == 32);
        if (skipFillersInPit && isEarlyFiller) {
            continue;
        }
        bool isMistress = isMistressCreature(c);
        bool isBile = isBileDemonCreature(c);
        bool isVamp = isVampireCreature(c);
        bool isDarkAngel = isDarkAngelCreature(c);
        // v22.3: Never pull a Bile Demon out of an active Workshop queue, and let an unhappy Mistress
        // finish calming down inside her TortureRoom (while pulling happy idle Mistresses into CombatPit!).
        if (isValidRoomTag(c->roomId)) {
            const dk2::CRoom *curRm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (curRm && isBile && curRm->typeId == CRoom_typeId_Workshop
                && cp->cplayer->manufactures.numberOfUsedItems > 0) {
                continue;
            }
            if (curRm && isMistress && curRm->typeId == CRoom_typeId_TortureRoom
                && (c->cstate.anger.state > 0 || c->paymentAttempts > 0)) {
                continue;
            }
        }
        // v17.1/v22.6 + v26.0: Until Heal (if enabled on this map!) is researched, keep Warlocks & converted Wizards in Library!
        if ((isWarlock || isHeroWizard(c)) && pendingRes && isSpellPendingResearch(cp, kSpellHeal)) {
            continue;
        }
        DropRole role = creatureDropRole(c);
        bool arenaRot = smartArenaRotation();
        if (arenaRot && wasTagOnCooldown(tactics->arenaRotateCooldowns, 12, c->f0_tagId, tick, 360u)) {
            continue;
        }

        bool forPit = false;
        // v22.4 Undead Pit Safety: Skeletons shatter permanently at 0 HP in CombatPit, and Lv1-3 Vampires
        // either die permanently (Lv1) or resurrect losing a level (Lv2-3)! Train them safely in TrainingRoom!
        if (isSkel || (isVamp && lvl < 4)) {
            if (lvl >= trainCap || trainingCount == 0 || hp <= 50) continue;
            forPit = false;
        } else {
            forPit = (lvl >= trainCap);
            bool hasPitHealMana = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3)
                                  && cp->cplayer->maxMana > 0
                                  && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= 30;
            // Lv4+ Vampires only enter CombatPit when healthy (>=88%) AND Heal spell + mana are ready!
            if (isVamp && (!hasPitHealMana || hp < 88)) {
                continue;
            }
            int minPitHp = hasPitHealMana ? 72 : (arenaRot ? 80 : 75);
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
            if (forPit) {
                if (pitCount == 0 || hp <= minPitHp) continue;
            } else {
                // v24.0: When CombatPit is built, NEVER waste gold training regular fighters in TrainingRoom
                // (TrainingRoom is strictly for Skeletons / Lv1-3 Vampires / Lv4 Teleport Imps)!
                if (pitCount > 0 && arenaFirstEco) continue;
                if (trainingCount == 0 || hp <= 50) continue;
            }
        }

        int score = (forPit ? 1000 : 0) + lvl * 50 + hp;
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
                || tactics->paydayTight) {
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
                                   || tactics->archetype == PlayerTactics::KeeperArchetype::GoldenTycoon) ? 3600
                                  : (fastImpArch ? 4200 : 5800);
            int wantTeleportImps = (tactics->archetype == PlayerTactics::KeeperArchetype::ShadowRaider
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

        if (candidates.empty()) {
            tryTrainTeleportImp();
            return tendancySpeedLeft;
        }

    // v13.5 smart-arena-rotation: prevent CombatPit monopolization by a solo high-level
    // veteran when novices (lvl 1..3) are waiting to level up and lift avgLv.
    bool arenaRot = smartArenaRotation();
    if (arenaRot && pitCount > 0) {
        int waitingNovices = 0;
        int waitingRangedNovices = 0;
        int waitingMeleeNovices = 0;
        int waitingHighLvl = 0;
        int waitingByLevel[11] = {};
        for (const TraineeCandidate &c : candidates) {
            if (!c.preferPit) continue;
            if (c.level <= 3) {
                ++waitingNovices;
                if (c.role == DropRole::RangedOrMagic) ++waitingRangedNovices;
                else ++waitingMeleeNovices;
            }
            if (c.level >= 5) ++waitingHighLvl;
            if (c.level >= 1 && c.level <= 10) ++waitingByLevel[c.level];
        }

        // Check if any CombatPit is held hostage by a solo veteran (lvl >= 5, which already
        // exceeds the |Δlvl| <= 3 bound for lvl 1 novices) with no close-level partner, OR
        // by a solo Melee blocker starving >= 3 waiting Ranged/Magic novices on a single pit.
        bool rotateOffCd = (tactics->lastArenaRotateTick == 0u || tick < tactics->lastArenaRotateTick
                            || (tick - tactics->lastArenaRotateTick) >= 240u);
        if (rotateOffCd && waitingNovices >= 2 && tendancySpeedLeft > 0) {
            for (int pi = 0; pi < pitCount; ++pi) {
                dk2::CRoom *pit = combatPits[pi];
                int meleeCnt = 0;
                int rangedCnt = 0;
                int pitMinLvl = 99;
                int pitMaxLvl = 0;
                inspectRoomRoles(cp, pit, meleeCnt, rangedCnt, &pitMinLvl, &pitMaxLvl);
                int totalInPit = meleeCnt + rangedCnt;
                bool hasPartnerWaiting = false;
                for (int lv = std::max(1, pitMaxLvl - 3); lv <= std::min(10, pitMaxLvl + 3); ++lv) {
                    if (waitingByLevel[lv] > 0) {
                        hasPartnerWaiting = true;
                        break;
                    }
                }
                bool soloVetStuck = (totalInPit == 1 && pitMaxLvl >= 5 && !hasPartnerWaiting);
                bool soloRoleBlocker = (pitCount == 1 && pit->size < 16 && separateRoles && totalInPit == 1
                                        && meleeCnt == 1 && rangedCnt == 0
                                        && waitingRangedNovices >= 3 && waitingMeleeNovices == 0);
                if (soloVetStuck || soloRoleBlocker) {
                    dk2::CCreature *soloVet = nullptr;
                    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                        if (!isLivingCombatCreature(c) || !c->_belongsTo(cp->cplayer->f0_tagId)) continue;
                        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                        if ((c->stateFlags & 0x00200001u) != 0) continue;
                        if (c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xD8) continue;
                        if (creatureIsInRoom(cp, c, pit)) {
                            soloVet = c;
                            break;
                        }
                    }
                    if (soloVet) {
                        uint16_t destX = 0;
                        uint16_t destY = 0;
                        const char *destName = nullptr;
                        if (isWarlockCreature(soloVet) && playerHasPendingResearch(cp)) {
                            dk2::CRoom *lib = nullptr;
                            if (cp->cplayer->findRoomOfType(CRoom_typeId_Library, &lib) != 0 && lib
                                && !lib->destroyed && roomHasFreeSpot(lib)
                                && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, soloVet, lib, destX, destY)) {
                                destName = "Library";
                            }
                        }
                        if (!destName) {
                            dk2::CRoom *lair = nullptr;
                            if (cp->cplayer->findRoomOfType(kRoomLair, &lair) != 0 && lair
                                && !lair->destroyed
                                && findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, soloVet, lair, destX, destY)) {
                                destName = "Lair";
                            }
                        }
                        if (!destName) {
                            dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
                            if (heart && findValidDropTileAroundPoint(cp->world, cp->cplayer->f0_tagId, soloVet,
                                                                      heart->x, heart->y, 2, destX, destY)) {
                                destName = "DungeonHeart";
                            }
                        }
                        if (destName && safeMoveCreatureToTile(cp, soloVet, destX, destY, "arena-rotation")) {
                            tactics->lastArenaRotateTick = tick;
                            ++tactics->arenaNoviceRotations;
                            recordTagCooldown(tactics->arenaRotateCooldowns, 12,
                                              tactics->arenaRotateCooldownNext,
                                              soloVet->f0_tagId, tick, true);
                            --tendancySpeedLeft;
                            aiLog("[smart_ai] arena-rotation: player=%d tick=%u rotated solo veteran tag=%d(lvl=%d) "
                                  "out of CombatPit(roomTag=%u,slabs=%u) for %d waiting novices -> %s(%u,%u)",
                                  cp->cplayer->f0_tagId, tick, soloVet->f0_tagId, (int) soloVet->level,
                                  (unsigned) pit->f0_tagId, (unsigned) pit->size,
                                  waitingNovices, destName, (unsigned) destX, (unsigned) destY);
                            break;
                        }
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
                        ? ((cp->cplayer->money >= 25000 || pitCount > 0)
                           ? std::min<int>(2, (int) tendancySpeedLeft)
                           : std::min<int>(1, (int) tendancySpeedLeft))
                        : std::min<int>(2, (int) tendancySpeedLeft));
    int movesDone = 0;
    for (const TraineeCandidate &cand : candidates) {
        if (movesDone >= movesLimit || tendancySpeedLeft <= 0) break;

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
                bool levelMatch = (meleeCnt + rangedCnt == 0)
                                  || (std::abs(cand.level - pitMaxLvl) <= 3 && std::abs(cand.level - pitMinLvl) <= 3);
                if (meleeCnt == 0 && rangedCnt == 0) {
                    if (!emptyPit) emptyPit = pit;
                } else if (cand.role == DropRole::Melee && rangedCnt == 0) {
                    if (levelMatch && !sameRolePit) sameRolePit = pit;
                    else if (!arenaFirstEco && !looseRolePit) looseRolePit = pit;
                } else if (cand.role == DropRole::RangedOrMagic && meleeCnt == 0) {
                    if (levelMatch && !sameRolePit) sameRolePit = pit;
                    else if (!arenaFirstEco && !looseRolePit) looseRolePit = pit;
                }
            }
            if (!sameRolePit && looseRolePit && (!arenaFirstEco || cand.level >= 4)) {
                sameRolePit = looseRolePit;
            }
            if (separateRoles) {
                chosenRoom = sameRolePit ? sameRolePit : emptyPit;
                if (!chosenRoom && smartArenaMastery() && anyFreePit) {
                    // v19.8: Adaptive sparring — when we only have 1 CombatPit, allow mixing within +/-2 levels
                    // up to 4 fighters (instead of <=2) so ranged/magic novices aren't locked out 93x while melee trains!
                    int maxMixCount = (pitCount == 1) ? 4 : 2;
                    for (int i = 0; i < pitCount; ++i) {
                        dk2::CRoom *pit = combatPits[i];
                        if (!roomHasFreeSpot(pit)) continue;
                        int mCnt = 0, rCnt = 0, pMin = 99, pMax = 0;
                        inspectRoomRoles(cp, pit, mCnt, rCnt, &pMin, &pMax);
                        if (mCnt + rCnt > 0 && mCnt + rCnt <= maxMixCount
                            && std::abs(cand.level - pMax) <= 2 && std::abs(cand.level - pMin) <= 2) {
                            chosenRoom = pit;
                            break;
                        }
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

    int interval = arenaCareIntervalTicks();
    if (tactics->arenaCareAttempted && tick >= tactics->lastArenaCareTick
        && (int32_t) (tick - tactics->lastArenaCareTick) < interval) {
        return tendancySpeedLeft;
    }
    tactics->arenaCareAttempted = true;
    tactics->lastArenaCareTick = tick;

    int lowHpThreshold = arenaLowHpPercent();
    bool arenaRotCare = smartArenaRotation();
    int evacCutoff = arenaRotCare ? std::max(25, lowHpThreshold) : lowHpThreshold;
    // v15.0 Phase 3: revive arena-care: heal by raising CombatPit proactive heal window to 50% HP
    // when mana >= 45%, keeping trainees fighting in the Pit up to lvl 6-8 without interrupting XP.
    int careManaPct = (cp->cplayer->maxMana > 0)
                      ? std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana), 0, 100)
                      : 0;
    int proactiveHealCutoff = (careManaPct >= 35)
                              ? std::max(evacCutoff, 50)
                              : (arenaRotCare
                                 ? std::max(evacCutoff, 35)
                                 : (smartArenaFirstEconomy() ? std::max(lowHpThreshold, 40) : lowHpThreshold));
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
    int healCd = arenaHealCooldownTicks();
    bool healOffCooldown = !tactics->arenaHealAttempted || tick < tactics->lastArenaHealTick
                           || (int32_t) (tick - tactics->lastArenaHealTick) >= healCd;
    if (healOffCooldown && !isWorker(bestVictim)) {
        int reserve = (bestVictimHp > evacCutoff) ? effectiveManaReserve(cp) : spellMinMana();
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

    // Action 2: Evacuate low-HP trainee/sparrer to Lair -> Temple -> Dungeon Heart.
    if (wasTagOnCooldown(tactics->arenaCreatureCooldowns,
                         (int) (sizeof(tactics->arenaCreatureCooldowns) / sizeof(tactics->arenaCreatureCooldowns[0])),
                         bestVictim->f0_tagId, tick, 300u)) {
        return tendancySpeedLeft;
    }

    uint16_t destX = 0;
    uint16_t destY = 0;
    const char *destLabel = nullptr;
    const int recoveryTypes[] = {kRoomLair, kRoomTemple};
    for (int roomType : recoveryTypes) {
        dk2::CRoom *recRoom = nullptr;
        if (cp->cplayer->findRoomOfType((char) roomType, &recRoom) != 0 && recRoom
            && !recRoom->destroyed && !recRoom->beingDeleted && roomHasFreeSpot(recRoom)) {
            if (findValidRoomDropTile(cp->world, cp->cplayer->f0_tagId, bestVictim, recRoom, destX, destY)) {
                destLabel = recoveryRoomName(roomType);
                break;
            }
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
    int interval = postSkirmish ? std::max(15, unconsciousRescueIntervalTicks() / 2)
                                : unconsciousRescueIntervalTicks();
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
    int minSafeImpsForCombat = std::max(6, emergencyImpMin());
    bool impPoolHealthy = (totalLivingImps >= minSafeImpsForCombat)
                          && (tactics->impLossWindowCount < 2);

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

    int rescueCd = unconsciousRescueCooldownTicks();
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
        bool nearHot = (hotCount > 0 && isTileNearAnyHotPoint(tx, ty, hotPoints, hotCount, 3));
        int enemiesNear = 0;
        int alliesCovering = 0;
        if (nearHot) {
            if (!combatRescueAllowed || !impPoolHealthy || !visGridPtr) {
                continue;
            }
            // Risk assessment: forbid meatgrinder drops into enemy crowds/AoE.
            int enemiesOnTop = countFairEnemyCombatNearTile(cp, *visGridPtr, visW, visH, (int) tx, (int) ty, 1);
            enemiesNear = countFairEnemyCombatNearTile(cp, *visGridPtr, visW, visH, (int) tx, (int) ty, 3);
            if (enemiesOnTop > 0 || enemiesNear > 1) {
                continue;
            }
            bool onOwnTile = false;
            if (cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) {
                dk2::MyMapElement *me = cp->world->v_getMapElem((int) tx, (int) ty);
                onOwnTile = (me && (me->_playerIdFFF & 0x0FFFu) == myTag);
            }
            for (dk2::CCreature *ally : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(ally) || ally == c) continue;
                if (ally->cstate.currentStateId == 0xD8 || creatureHealthPercent(ally) < 35) continue;
                if (isNearTile(ally, tx, ty, 4)) ++alliesCovering;
            }
            if (!onOwnTile && alliesCovering == 0) {
                continue;
            }
            if (enemiesNear > 0 && alliesCovering == 0) {
                continue;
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
        int bestDistSq = INT32_MAX;
        for (dk2::CCreature *imp : freeImps) {
            if (!imp || imp->f3C_health <= 0 || cp->cplayer->hasThingInHand(imp->f0_tagId)) continue;
            if (wasRecentlyImpMoved(*tactics, imp->f0_tagId, tick, 180)) continue;
            int impRecent = 0;
            for (const RecentImpMove &rm : tactics->rescueImpCooldowns) {
                if (rm.used && rm.tag == imp->f0_tagId && tick >= rm.tick && (tick - rm.tick) < 180u) {
                    impRecent = 1;
                    break;
                }
            }
            if (impRecent) continue;
            if (hotCount > 0 && isNearAnyHotPoint(imp, hotPoints, hotCount, 3)) continue;

            int dSq = distanceToThreatSq(imp, tgt.tileX, tgt.tileY);
            if (dSq < bestDistSq) {
                bestDistSq = dSq;
                bestImp = imp;
            }
        }
        if (!bestImp) continue;

        uint16_t dropX = 0;
        uint16_t dropY = 0;
        // Prefer dropping directly onto the unconscious ally's tile on own territory;
        // fall back to radius-1 adjacent valid drop tile.
        if (cp->world->v_testCoordsInBounds_509090((uint32_t) tgt.tileX, (uint32_t) tgt.tileY)
            && dk2::checkPlayerAllowToDrop(cp->world, cp->cplayer->f0_tagId, (dk2::CThing *) bestImp,
                                           (int) tgt.tileX, (int) tgt.tileY)) {
            dropX = tgt.tileX;
            dropY = tgt.tileY;
        } else if (!findValidDropTileAroundPoint(cp->world, cp->cplayer->f0_tagId, bestImp,
                                                 tgt.tileX, tgt.tileY, 1, dropX, dropY)) {
            continue;
        }

        bool moved = safeMoveCreatureToTile(cp, bestImp, dropX, dropY, "unconscious-rescue");
        recordTagCooldown(tactics->rescueTargetCooldowns,
                          (int) (sizeof(tactics->rescueTargetCooldowns) / sizeof(tactics->rescueTargetCooldowns[0])),
                          tactics->rescueTargetCooldownNext,
                          tgt.creature->f0_tagId, tick, moved);
        for (RecentImpMove &slot : tactics->rescueImpCooldowns) {
            if (!slot.used || slot.tag == bestImp->f0_tagId) {
                slot.tag = bestImp->f0_tagId;
                slot.tick = tick;
                slot.success = moved;
                slot.used = true;
                break;
            }
        }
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
            int combatFloorCap = (emManaPct >= 15 && !recentImpLossNow && !heartInDanger) ? 6 : 4;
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
            int emGoldCd = emergencyCreateGoldCooldownTicks();
            int peaceGoldCd = createGoldCooldownTicks();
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
                                for (int yy = std::max(1, cy - 6); yy <= std::min(mapH - 2, cy + 6) && !keepRoom; ++yy) {
                                    for (int xx = std::max(1, cx - 6); xx <= std::min(mapW - 2, cx + 6); ++xx) {
                                        if (!isTileExplored(*tactics, xx, yy)) continue;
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
    bool proGoldConvert = !heartInDanger && manaPct >= 45 && gold < 20000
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
    // v22.5 Zero-Waste Mana Overflow Engine: never sit capped at 90-100% mana wasting regen while
    // needing gold (< 38k) for CombatPit, Temple, Graveyard, TortureRoom or Workshop traps!
    bool manaOverflowDump = (manaPct >= 90 && gold < 38000 && !tactics->situation.heartInDanger);
    bool needGold = (highMana && goldBelow > 0 && (gold < goldBelow || (manaPct >= 90 && gold < goldBelow * 2)))
                    || (proactiveCashTopUp && gold < tactics->proactiveGoldBuffer + 1000)
                    || (urgentGoldTopUp && gold < goldBelow)
                    || resourcePushGold
                    || endgameSurplusGold
                    || manaOverflowDump;
    if (smartSpellValue() && needGold && !manaOverflowDump) {
        dk2::CRoom *treasuryCheck = nullptr;
        bool hasTreasury = (cp->cplayer->findRoomOfType(CRoom_typeId_Treasury, &treasuryCheck) != 0);
        if (!hasTreasury || (!endgameSurplusGold && gold >= 4000 && tactics->goldNetPer300Ticks >= 2000 && manaPct < 90)) {
            needGold = false;
        }
    }
    if (manaOverflowDump) {
        dk2::CRoom *treasuryCheck = nullptr;
        bool hasTreasury = (cp->cplayer->findRoomOfType(CRoom_typeId_Treasury, &treasuryCheck) != 0);
        if (!hasTreasury && gold >= 14500) {
            needGold = false;  // don't overflow the 16k Heart cap without a Treasury
        }
    }
    bool hornyReadyNow = summonHorny() && (cp->cplayer->fun_4BAFA0(kSpellSummonHorny) == 3)
                         && (anyEnemySeen || tactics->situation.recentAttackCount > 0);
    // v22.9: Never let manaOverflowDump bypass Horny reserve when Horny is unlocked & enemies are active!
    bool peaceRichManaBankruptcy = (gold < 4500 && mana >= 55000)
                                   || (manaPct >= 95 && gold < 15000)
                                   || (manaOverflowDump && !hornyReadyNow);
    int effCreateGoldCd = manaOverflowDump ? std::min(createGoldCd, 90) : createGoldCd;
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
        // v19.7 + v26.0 Wave 4C (#23): Even when losing (4-7 fighters, res <= 4), keep 1 safe rear Warlock
        // researching in an empty Library with free shelves (fixes 6,300t res=2 freeze on KO_AI_LavaFort!).
        int minArmyForMidgameTech = (cp->cplayer->statictics.numberOfThingsResearched <= 4) ? 4 : 8;
        bool needMidgameTech = !tactics->situation.heartInDanger
                               && zeroRes
                               && (cp->flags & MCPF_CallToArmsInUse) == 0
                               && playerHasPendingResearch(cp)
                               && hasFreeLibraryBookcaseSlotCached(cp)
                               && countLivingCombatCreatures(cp) >= minArmyForMidgameTech;
        // v23.3 + v26.0 Wave 4D (#33): Allow 1 safe rear specialist crafter (Troll/BileDemon) into an empty
        // queued Workshop during distant border skirmishes even with 5-7 fighters (fixes 17-snap stalled queue!).
        bool needRearWorkshop = !tactics->situation.heartInDanger
                                && (cp->flags & MCPF_CallToArmsInUse) == 0
                                && cp->cplayer->manufactures.numberOfUsedItems > 0
                                && countActiveCrafters(cp->cplayer) == 0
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
    if ((smartWorkshopBudgetGuard() || smartLibraryGrowth())
        && !tactics->situation.heartInDanger
        && playerHasPendingResearch(cp)
        && activeResearchers < 2) {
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
            && room->playerId == cp->cplayer->f0_tagId
            && isRoomSafeForNonCombat(cp, room, hotPoints, hotCount, tick)) {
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
        if (roomHasFreeSpot(libraries[i])) {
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
                                bool allowDroppedJob = false) -> bool {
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
            || c->cstate.currentStateId == 0xD8) {
            return false;
        }
        if (c->fun_48F350()) return false;
        if (c->fun_4888C0_checkState()) return false;
        if (!c->fun_45A6D0(0)) return false;
        int job = c->cstate.fun_478050();
        if (job == 13 || job == 16 || job == 22) return false;
        if (isWoundedRecoveryActive(cp, c)) return false;
        if (isProtectedResearcher(cp, c)) return false;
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
                                || cp->cplayer->fun_4BAFA0(kSpellSummonHorny) == 2);
    bool fullCoreSpellsRole = (!healPending && !boltPending && !infernoPending && !midSpellsPending);
    int desiredResearchers = (infernoPending || midSpellsPending) ? 3 : 2;
    if (fullCoreSpellsRole) {
        int totalCastersRole = (int) cp->cplayer->GetNumberOfCreaturesOfType(5u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(34u)
                               + (int) cp->cplayer->GetNumberOfCreaturesOfType(16u);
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
                if (!isCommonEligible(c, creatureCd, needLibraryBoost || needUrgentHealRes, allowDroppedRes)) continue;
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

        int maxPrayers = std::max(1, templeMaxPrayers());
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

    if ((cp->flags & MCPF_CallToArmsInUse) != 0) return tendancySpeedLeft;
    if (tactics->situation.heartInDanger) return tendancySpeedLeft;
    bool earlySculpt = smartEarlyRosterSculpt();
    int maxCullTotal = earlySculpt ? 48 : 20;
    int maxCap = std::max(12, (int) cp->cplayer->maxCreatures);
    RoomInventory inv;
    collectRoomInventory(cp, inv);
    bool eliteTechOnline = (inv.combatPit.rooms > 0
                            && (inv.torture.rooms > 0 || inv.workshop.rooms > 0 || inv.temple.rooms > 0));

    // v24.0 Pro Temple Sacrifices (100% fair, verified DK2 1.7 official recipes):
    // 1) 2x Salamander(11) -> Dark Mistress!   2) 2x Rogue(24) -> Salamander!
    // 3) 2x Dark Elf(6)    -> Troll (when Workshop has 0 crafters)!
    // 4) 1x Guard(25) + 1x Dark Mistress(4) -> Black Knight (when >= 2 Mistresses)!
    if (tendancySpeedLeft >= 1 && inv.temple.rooms > 0
        && (tactics->lastTempleSacrificeTick == 0u || tick < tactics->lastTempleSacrificeTick
            || (tick - tactics->lastTempleSacrificeTick) >= 360u)) {
        dk2::CRoom *temple = nullptr;
        if (cp->cplayer->findRoomOfType(CRoom_typeId_Temple, &temple) != 0 && temple
            && !temple->destroyed && !temple->beingDeleted && temple->functional != 0 && temple->size >= 9u) {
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
                if (c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xC5 || c->cstate.currentStateId == 0xD8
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
            int wantMeleePctSac = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::PyroDespot) ? 35
                                  : ((tactics && tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord) ? 30 : 25);
            bool allowSalSac = (!tactics || tactics->archetype != PlayerTactics::KeeperArchetype::PyroDespot)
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
                    tactics->pendingPortalDismissals += ok2 ? 2 : 1;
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

    uint32_t cullCdTicks = (earlySculpt && eliteTechOnline) ? 240u : (earlySculpt ? 280u : 360u);
    if (tactics->rosterCullCount >= maxCullTotal) return tendancySpeedLeft;
    if (tactics->lastRosterCullTick != 0u && tick >= tactics->lastRosterCullTick
        && (tick - tactics->lastRosterCullTick) < cullCdTicks) {
        return tendancySpeedLeft;
    }
    // Only cull once tech rooms exist that actually attract stronger replacements (Warlock/Mistress/etc.).
    if (!hasLibraryOrUnavailable(cp, inv) || (inv.combatPit.rooms <= 0 && inv.training.rooms <= 0)) {
        return tendancySpeedLeft;
    }

    dk2::CRoom *entrance = nullptr;
    if (cp->cplayer->findRoomOfType(CRoom_typeId_Entrance, &entrance) == 0 || !entrance
        || entrance->destroyed || entrance->beingDeleted) {
        return tendancySpeedLeft;
    }

    int livingCombat = 0;
    int meleeCount = 0;
    int fireflyCount = 0;
    int goblinCount = 0;
    int crafterCount = 0;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c)) continue;
        ++livingCombat;
        if (creatureDropRole(c) == DropRole::Melee) ++meleeCount;
        if (c->typeId == 12 || c->typeId == 32) ++fireflyCount;
        if (c->typeId == 7 || c->typeId == 33) ++goblinCount;
        if (c->typeId == 10 || c->typeId == 35 || c->typeId == 3 || c->typeId == 41) ++crafterCount;
    }

    // v15.0/v22.5/v24.0 Pro Roster Sculpting: immediately dump surplus Fireflies (>1) and early Goblins
    // once Library + CombatPit are online so Warlocks, Salamanders, Mistresses, Trolls & Black Knights enter!
    bool readyForDarkAngel = (cp->cplayer->GetNumberOfCreaturesOfType(23u) == 0);
    if (readyForDarkAngel) {
        dk2::CRoom *tChk = nullptr;
        readyForDarkAngel = (cp->cplayer->findRoomOfType(CRoom_typeId_Temple, &tChk) != 0
                             && tChk && !tChk->destroyed && tChk->size >= 15u);
    }
    // v24.6 + v26.0 (#13): Dismiss weak Lv1 Goblins & surplus Fireflies immediately once Library +
    // a 2nd creature-attracting room (or >=4 real non-filler fighters) exist!
    int nonFillerCombat = std::max(0, livingCombat - fireflyCount - goblinCount);
    bool hasSecondAttractTech = (inv.workshop.rooms > 0 || inv.torture.rooms > 0
                                 || inv.temple.rooms > 0 || inv.training.rooms > 0);
    bool extraFireflyCull = (earlySculpt && fireflyCount >= 2 && livingCombat >= 5);
    bool earlyGoblinCull = (earlySculpt && inv.library.rooms > 0 && goblinCount >= 1
                            && ((hasSecondAttractTech && nonFillerCombat >= 4)
                                || (inv.combatPit.rooms > 0 && nonFillerCombat >= 6)));
    bool needWorkshopCrafter = (inv.workshop.rooms > 0 && crafterCount <= 1 && goblinCount >= 1);
    bool needElitePortalSlot = (tactics && tactics->activeElitePattern != 0u && livingCombat >= maxCap);
    int minArmyToCull = needElitePortalSlot
                        ? maxCap
                        : (extraFireflyCull
                           ? 5
                           : (earlyGoblinCull
                              ? 7
                              : (needWorkshopCrafter
                                 ? 8
                                 : (readyForDarkAngel
                                    ? std::max(10, maxCap - 3)
                                    : (earlySculpt ? std::max(11, maxCap - 4) : std::max(14, maxCap - 1))))));
    if (livingCombat < minArmyToCull) {
        return tendancySpeedLeft;
    }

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
    int wantMeleePctCull = (tactics && tactics->archetype == PlayerTactics::KeeperArchetype::PyroDespot) ? 35
                           : ((tactics && tactics->archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord) ? 30 : 25);
    bool protectMeleeQuota = (livingCombat >= 8 && cullMeleeCount * 100 < livingCombat * wantMeleePctCull);

    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
        if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
        if ((c->creatureData->flags & 0x4000) != 0) continue;  // never Reaper/special
        if ((c->stateFlags & 0x00208001u) != 0) continue;
        if (c->isInBattleFlag != 0 || isCreatureInCombatPit(c)) continue;
        if (isConvertedHeroFighter(c)) continue;  // v22.6: never dismiss converted Hero forces!
        if (c->typeId >= 32 && c->typeId <= 45) continue;  // v24.2 + v26.0: NEVER dismiss unique Elites or Maiden of the Nest (45)!
        if (protectMeleeQuota && !needElitePortalSlot && creatureDropRole(c) == DropRole::Melee
            && c->typeId != 7 && c->typeId != 33) {
            continue;
        }
        if (c->cstate.currentStateId == 0x4C || c->cstate.currentStateId == 0xC5 || c->cstate.currentStateId == 0xD8
            || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52
            || c->cstate.currentStateId == 193) {
            continue;
        }
        if (shouldSkipRecentlyMicroMoved(cp, c)) continue;  // v24.5: never yank freshly combat-micro'd units!
        uint8_t tid = c->typeId;
        bool isWeakFiller = (tid == 12 || tid == 32 || tid == 7 || tid == 33);
        int maxCullLevel = ((earlySculpt && isWeakFiller && livingCombat >= maxCap && eliteTechOnline)
                            || (needElitePortalSlot && (isWeakFiller || tid == 10)))
                           ? 3
                           : 2;
        if (c->level > maxCullLevel) continue;  // preserve trained veterans
        if (isValidRoomTag(c->roomId)) {
            const dk2::CRoom *r = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (r && (r->typeId == kRoomLibrary || r->typeId == kRoomWorkshop)) continue;
        }

        int score = INT32_MIN;
        if (tid == 12 || tid == 32) {
            // Firefly: keep 1 early scout before t=3200/3600; cull surplus or late Fireflies.
            uint32_t scoutCutoff = earlySculpt ? 3200u : 3600u;
            if (fireflyCount > 1 || tick >= scoutCutoff) score = 1000 - (int) c->level * 120;
        } else if (tid == 7 || tid == 33) {
            // Goblin: weak early melee filler.
            score = 900 - (int) c->level * 120;
        } else if (tid == 10 || tid == 35) {
            // Troll: preserve crafters for Workshop (keep >= 3 when Workshop exists/is ready);
            // only cull surplus lvl 1-2 Trolls beyond that floor.
            bool workshopActiveOrReady = (inv.workshop.rooms > 0
                                          || cp->cplayer->fun_4BAB20(CRoom_typeId_Workshop) == 3);
            int minCraftersToKeep = workshopActiveOrReady ? 4 : 3;
            if (crafterCount >= minCraftersToKeep) score = 650 - (int) c->level * 120;
        } else if (tid == 11 || tid == 39) {
            // Salamander: cull surplus melee at full cap, or earlier under Choke Caster Doctrine
            // when map geometry is choke-heavy or opponent fields mage-heavy stacks.
            bool chokeCasterActive = false;
            if (smartChokeCasterDoctrine() && inv.library.rooms > 0 && inv.combatPit.rooms > 0) {
                int obsM = 0, obsMag = 0;
                for (int ei = 0; ei < 16; ++ei) {
                    if (tactics->enemyMemory[ei].seen) {
                        obsM += tactics->enemyMemory[ei].obsMelee;
                        obsMag += tactics->enemyMemory[ei].obsMagic + tactics->enemyMemory[ei].obsRanged;
                    }
                }
                chokeCasterActive = (tactics->chokepoints.size() >= 8u)
                                    || (obsMag >= 6 && obsMag >= obsM * 2);
            }
            if ((livingCombat >= maxCap && meleeCount >= 5)
                || (chokeCasterActive && livingCombat >= 12 && meleeCount >= 3 && c->level <= 2)) {
                score = 550 - (int) c->level * 120;
            }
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
        ++tactics->rosterCullCount;
        // Suppress false combat-loss accounting when this creature enters the Portal,
        // and block scout/arena/role-micro from grabbing it back off the Entrance.
        ++tactics->pendingPortalDismissals;
        tactics->pendingPortalDismissalUntilTick = tick + 240u;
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
    if (tactics->dynamicImpAttempted && tick >= tactics->lastDynamicImpTick
        && (int32_t) (tick - tactics->lastDynamicImpTick) < impCheckInterval) {
        return tendancySpeedLeft;
    }

    int currentImps = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
    // v26.0 (#12): Balanced pro Imp ceiling (15 normal, 18 GoldenTycoon) + shared cooldown with emergency-imp!
    int archImpCap = (tactics->synergy.tycoonWeight >= 55) ? 18 : 15;
    int maxImps = std::min((int) cp->maximumImps, archImpCap);
    uint32_t lastAnyImpTick = tactics->impSpawnTicks[(tactics->impSpawnTickNext + 7u) & 7u];
    if (lastAnyImpTick != 0u && tick >= lastAnyImpTick && (tick - lastAnyImpTick) < 30u) {
        return tendancySpeedLeft;
    }
    bool dynFighting = hasRealCombatImpl(cp);
    const char *dynDiscReason = nullptr;
    int dynLosses300 = 0;
    bool dynDiscAllowed = updateAndCheckImpManaDiscipline(cp, *tactics, tick, currentImps, false,
                                                          dynFighting, dynDiscReason, dynLosses300);
    if (currentImps >= maxImps) return tendancySpeedLeft;
    if (!dynDiscAllowed) {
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
    if (smartEndgameEconomy() && activeTasks >= 8 && cp->cplayer->mana >= 45000) {
        int workFloor = std::min(10, floorImps + activeTasks / std::max(1, tasksPerImp));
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
    if (bankruptcyBrake) {
        desiredImps = std::min(desiredImps, safeBrakeCap);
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

    if (currentImps >= floorImps && (netMana - upkeep) < impMinNetManaRegen()) {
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
    if (isHornyManaBankingActive(cp, tactics, tick) && currentImps > 4) {
        return tendancySpeedLeft;
    }
    if (currentImps >= 10 && (dynManaPct < 60 || dynLosses300 > 0)) {
        return tendancySpeedLeft;
    }

    const char *impArbReason = nullptr;
    int reserve = (currentImps < floorImps) ? spellMinMana() : effectiveManaReserve(cp);
    if (currentImps >= floorImps && smartManaArbitrage()) {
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
        if (c->cstate.currentStateId == 0xD8 || c->cstate.currentStateId == 0x4C) return true;
        if (c->cstate.anger.state > 0 || c->paymentAttempts > 0) return true;
        // Already hasted or slapped recently -> skip!
        if (c->speedChangeTimer > 0) return true;
        if (c->lastSlapTick > 0 && (int) tick >= c->lastSlapTick && ((int) tick - c->lastSlapTick) < 240) {
            return true;
        }
        int hpPct = creatureHealthPercent(c);
        bool worker = isWorker(c);
        if (worker) {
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
        } else if (hpPct >= 88 && isValidRoomTag(c->roomId)) {
            const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (!rm || rm->destroyed || rm->playerId != myTag) return true;
            if (rm->typeId == kRoomLibrary && (needHealResearch || tactics->synergy.casterPreserveWeight >= 55)) {
                if (!c->sub_4918B0(myTag)) return true;
                int sc = 220 + (needHealResearch ? 120 : 0) + (int) c->level * 15;
                if (sc > bestScore) {
                    bestScore = sc;
                    bestTarget = c;
                    bestRole = "research";
                }
            } else if (rm->typeId == kRoomWorkshop && mfgQueue > 0) {
                if (!c->sub_4918B0(myTag)) return true;
                int sc = 180 + (tactics->synergy.trapKillboxWeight >= 55 ? 70 : 0) + std::min(mfgQueue, 6) * 15;
                if (sc > bestScore) {
                    bestScore = sc;
                    bestTarget = c;
                    bestRole = "workshop";
                }
            }
        }
        return true;
    });

    if (bestTarget) {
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
        if (c->carryingId != 0 || c->draggingId != 0 || c->isInBattleFlag != 0) return true;
        if ((c->stateFlags & 0x00200001u) != 0) return true;
        if (c->cstate.currentStateId == 51
            || c->cstate.currentStateId == 52
            || c->cstate.currentStateId == 193
            || c->cstate.currentStateId == 0xD8) {
            return true;
        }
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
                if (!isWorker(c) || c->f3C_health <= 0 || c->cstate.currentStateId == 0xD8) return true;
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

