#include "smart_ai_internal.h"

using namespace patch::smart_ai::detail;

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
    // v27.0 Esports Turbo Expansion: When CombatPit < 25 or Library < 16 (or gold >= 18,000g!),
    // run room-geometry-fix every 45t (2.25s) instead of 150-300t so 4x4 -> 5x5 finishes in ~10s, not 60s!
    {
        dk2::CRoom *chkPit = nullptr;
        dk2::CRoom *chkLib = nullptr;
        bool fastPit = (cp->cplayer->findRoomOfType(CRoom_typeId_CombatPit, &chkPit) != 0
                        && chkPit && !chkPit->destroyed && chkPit->size < 25u && !tactics->pitExpandBlocked);
        bool fastLib = (cp->cplayer->findRoomOfType(CRoom_typeId_Library, &chkLib) != 0
                        && chkLib && !chkLib->destroyed && chkLib->size < 16u && !tactics->libExpandBlocked);
        if (fastPit || fastLib || cp->cplayer->money >= 18000) {
            interval = std::min(interval, 45);
        }
    }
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
        bool pitReadyForWkspHold = (geoInv.combatPit.slabs >= 25
                                    || cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) != 3
                                    || isRoomBuildDisabled(cp, CRoom_typeId_CombatPit));
        if (wkspBudgetGuard && hasLibraryOrUnavailable(cp, geoInv) && geoInv.workshop.rooms == 0
            && pitReadyForWkspHold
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
                // v28.0 Phase E (E5): Never treat Elite Firefly(32) / Elite Goblin(33) as disposable cull fodder!
                if (ec->level <= 3 && (etid == 12 || etid == 7 || etid == 10)) {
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

    // v28.0 Phase F3 + F7: Prioritize room-geometry-fix order: Homeless Lair (urgent!) & CombatPit (#1)
    // -> Hatchery & Library (#2) -> others (#3) so homeless creatures NEVER wait behind CombatPit/Library!
    bool lairHomelessUrgent = (curLairCap > 0 && lairDemand >= curLairCap && cp->cplayer->money >= 900);
    uint16_t orderedTags[128] = {};
    int orderedCount = 0;
    for (int tier = 0; tier < 3; ++tier) {
        uint16_t scanTag = cp->cplayer->roomList;
        for (int g = 0; g < 256 && isValidRoomTag(scanTag); ++g) {
            dk2::CRoom *sr = (dk2::CRoom *) dk2::sceneObjects[scanTag];
            uint16_t nextT = sr->playerRoomListNodeY;
            int rTier = ((lairHomelessUrgent && sr->typeId == CRoom_typeId_unk_2)
                         || sr->typeId == CRoom_typeId_CombatPit) ? 0
                        : ((sr->typeId == CRoom_typeId_Hatchery || sr->typeId == CRoom_typeId_Library) ? 1 : 2);
            if (rTier == tier && orderedCount < 128) {
                orderedTags[orderedCount++] = scanTag;
            }
            if (nextT == scanTag) break;
            scanTag = nextT;
        }
    }

    for (int rIdx = 0; rIdx < orderedCount; ++rIdx) {
        uint16_t roomTag = orderedTags[rIdx];
        if (!isValidRoomTag(roomTag)) continue;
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
                continue;
            }
        }

        bool wantLairExpand = (lairHomelessUrgent || (paydayBudget && !paydayTight))
                              && room->typeId == CRoom_typeId_unk_2
                              && (curLairSlabs < 9 || (curLairCap > 0 && lairDemand + 1 >= curLairCap));
        // Lair and Treasury give full capacity from any contiguous layout (no strict square needed).
        int curTrsGoldCap = curTreasurySlabs * 3000 + 16000;
        bool wantTreasuryExpand = paydayBudget && room->typeId == CRoom_typeId_Treasury
                                  && curTreasurySlabs < maxTreasurySlabs
                                  && (curTreasurySlabs < desiredTreasurySlabs
                                      || (cp->cplayer->money >= curTrsGoldCap - 3500));
        if (!room->destroyed && !room->beingDeleted && room->playerId == myTag
            && (isRoomRequiring3x3Core((int) room->typeId) || room->typeId == CRoom_typeId_Hatchery
                || wantLairExpand || wantTreasuryExpand)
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

                // v28.0 Phase F11 (#65c): Do not spend gold expanding far captured broken (func==0) ruins
                // when we already have a functional room of that type OR it's > 28 tiles from Heart!
                if (room->functional == 0) {
                    dk2::Pos2us *geoHeart = cp->cplayer->getDungeonHeartPosition();
                    if (geoHeart) {
                        int rdxH = (int) room->centrePos.x - (int) geoHeart->x;
                        int rdyH = (int) room->centrePos.y - (int) geoHeart->y;
                        int rDistHeartSq = rdxH * rdxH + rdyH * rdyH;
                        if (rDistHeartSq > 22 * 22) {
                            bool hasOtherFunc = false;
                            forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *orRm) {
                                if (orRm && orRm != room && !orRm->destroyed && !orRm->beingDeleted
                                    && orRm->typeId == room->typeId && orRm->functional != 0) {
                                    hasOtherFunc = true;
                                }
                            });
                            if (hasOtherFunc || rDistHeartSq > 28 * 28) {
                                continue;
                            }
                        }
                    }
                }
                int libBookTilesCheck = (room->typeId == CRoom_typeId_Library)
                                        ? countLibraryBookcaseTiles(cp->world, cp->cplayer) : 1;
                bool crooked = isRoomRequiring3x3Core((int) room->typeId)
                               && ((core3x3Count == 0
                                    && (bbW < 3 || bbH < 3 || slabCount < 9
                                        || (room->functional == 0 && room->totalCapacity == 0)))
                                   || (room->typeId == CRoom_typeId_Library && libBookTilesCheck == 0));
                // v28.0 Phase E (E2): Expand 3x3 Temple ONLY directly toward 5x5 (25 slabs for Dark Angel!),
                // never wasting 21k expanding a functional 3x3 Temple to a useless 4x4!
                bool wantTemple5x5 = (cp->cplayer->money >= 36000
                                      && (tactics->synergy.casterPreserveWeight >= 60
                                          || tactics->synergy.bastionWeight >= 55
                                          || tactics->synergy.tycoonWeight >= 55))
                                     || cp->cplayer->money >= 48000;
                bool undersizedTemple = !crooked
                                        && wantTemple5x5
                                        && (smartEndgameEconomy() || smartArenaFirstEconomy())
                                        && room->typeId == CRoom_typeId_Temple
                                        && slabCount < 25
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
                // v28.0 Phase F3: Priority CombatPit expansion scaled to army size (25 -> up to 30 slabs when
                // army >= 16), expanding cleanly along EITHER axis (lengthwise or widthwise, e.g. 6x4 / 7x4 / 6x5)!
                int desiredPitSlabs = (lairDemand >= 16 && cp->cplayer->money >= 6000) ? 30 : 25;
                bool tinyUnusablePit = (!crooked && room->typeId == CRoom_typeId_CombatPit && slabCount < 12);
                bool undersizedPit = tinyUnusablePit
                                     || (!crooked
                                         && (smartArenaRotation() || smartArenaMastery())
                                         && room->typeId == CRoom_typeId_CombatPit
                                         && slabCount < desiredPitSlabs
                                         && (slabCount < 16 || cp->cplayer->money >= 1500)
                                         && !paydayTight);
                int desiredLibSlabs = wantLib5x5 ? 25 : 16;
                int libBookTiles = (room->typeId == CRoom_typeId_Library)
                                   ? countLibraryBookcaseTiles(cp->world, cp->cplayer) : 0;
                // v28.0 Phase F1 (#6): Allow expanding the SINGLE Library past 5x5 up to 6x6 (36 slabs) when
                // bookcases are full instead of wasting 9 slabs on a tiny 1-bookcase 2nd 3x3 Library!
                bool libBookcaseFull = (room->typeId == CRoom_typeId_Library
                                        && playerHasPendingResearch(cp)
                                        && !hasFreeLibraryBookcaseSlotCached(cp)
                                        && slabCount < 36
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
                                      && (lairHomelessUrgent || (paydayBudget && !paydayTight))
                                      && room->typeId == CRoom_typeId_unk_2
                                      && (curLairSlabs < 9 || (curLairCap > 0 && lairDemand + 1 >= curLairCap));
                // v28.0 Phase F1 (#4): Verified DK2 Creatures.kwd (+0xdb0): Bile Demon (id=3) strictly requires
                // Workshop (3x3 ok) + Hatchery 5x5 (25 slabs)! Compute hasCoreFor5x5 OUTSIDE room->typeId check
                // (fixes dead wantHatch5x5 code on Workshop L855!) and lower Hatchery 5x5 gold gates (4500/3500)!
                bool hasCoreFor5x5 = false;
                {
                    dk2::CRoom *wChk = nullptr, *lChk = nullptr, *pChk = nullptr, *tChk = nullptr;
                    hasCoreFor5x5 = (cp->cplayer->findRoomOfType(CRoom_typeId_Workshop, &wChk) != 0 && wChk && !wChk->destroyed)
                                    && (cp->cplayer->findRoomOfType(CRoom_typeId_Library, &lChk) != 0 && lChk && !lChk->destroyed)
                                    && ((cp->cplayer->findRoomOfType(CRoom_typeId_CombatPit, &pChk) != 0 && pChk && !pChk->destroyed)
                                        || (cp->cplayer->findRoomOfType(CRoom_typeId_unk_7, &tChk) != 0 && tChk && !tChk->destroyed));
                }
                bool wantHatch5x5 = (room->typeId == CRoom_typeId_Hatchery && hasCoreFor5x5 && cp->cplayer->money >= 4500);
                int desiredHatchSlabs = wantHatch5x5 ? 25 : 16;
                bool undersizedHatchery = !crooked && !paydayTight
                                          && room->typeId == CRoom_typeId_Hatchery
                                          && slabCount < desiredHatchSlabs
                                          && (wantHatch5x5 || lairDemand >= 14)
                                          && cp->cplayer->money >= 3500;
                if (undersizedHatchery) {
                    dk2::Pos2us *geoHeartH = cp->cplayer->getDungeonHeartPosition();
                    if (geoHeartH) {
                        // v28.0 Phase F8 (#25): Cap forward Proxy Hatchery regardless of slabCount (fixes 5x5 bloat!)
                        // ONLY when player has >= 2 Hatcheries AND this is NOT the closest Hatchery to Heart
                        // (preserves 5x5 Bile Demon Hatchery on maps with a single remote home Hatchery!).
                        int hatchCnt = 0;
                        uint16_t closestHatchTag = 0;
                        int closestHatchDSq = INT32_MAX;
                        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *hr) {
                            if (!hr || hr->destroyed || hr->beingDeleted || hr->typeId != CRoom_typeId_Hatchery) return;
                            ++hatchCnt;
                            int dxH = (int) hr->centrePos.x - (int) geoHeartH->x;
                            int dyH = (int) hr->centrePos.y - (int) geoHeartH->y;
                            int dSqH = dxH * dxH + dyH * dyH;
                            if (dSqH < closestHatchDSq) { closestHatchDSq = dSqH; closestHatchTag = hr->f0_tagId; }
                        });
                        int hdx = (int) room->centrePos.x - (int) geoHeartH->x;
                        int hdy = (int) room->centrePos.y - (int) geoHeartH->y;
                        int maxProxyHatchSlabs = (lairDemand >= 10) ? 9 : 6;
                        if (hatchCnt >= 2 && room->f0_tagId != closestHatchTag
                            && hdx * hdx + hdy * hdy >= 14 * 14 && slabCount >= maxProxyHatchSlabs) {
                            undersizedHatchery = false;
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
                // v28.0 Phase F1 (#4): Fixed dead wantHatch5x5 check -> use hasCoreFor5x5 for Workshop 5x5 (Knud/craft)!
                int bileDemonsNow = (int) cp->cplayer->GetNumberOfCreaturesOfType(3u);
                bool wantBileWksp5x5 = (wantWksp5x5 || (bileDemonsNow < 2 && hasCoreFor5x5 && cp->cplayer->money >= 15000));
                int desiredWkspSlabs = wantBileWksp5x5 ? 25 : 9;
                bool undersizedWorkshop = !crooked && !paydayTight
                                          && room->typeId == CRoom_typeId_Workshop
                                          && wantBileWksp5x5 && slabCount < desiredWkspSlabs
                                          && cp->cplayer->money >= 15000;
                bool undersizedTreasury = !crooked && wantTreasuryExpand;
                if (undersizedTreasury && smartForwardTreasury()) {
                    dk2::Pos2us *geoHeart = cp->cplayer->getDungeonHeartPosition();
                    if (geoHeart) {
                        // v28.0 Phase F8 (#25): Same proxy cap for forward Treasuries (regardless of slabCount!),
                        // strictly when player has >= 2 Treasuries AND this is NOT the closest Treasury to Heart!
                        int trsCnt = 0;
                        uint16_t closestTrsTag = 0;
                        int closestTrsDSq = INT32_MAX;
                        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *tr) {
                            if (!tr || tr->destroyed || tr->beingDeleted || tr->typeId != CRoom_typeId_Treasury) return;
                            ++trsCnt;
                            int dxT = (int) tr->centrePos.x - (int) geoHeart->x;
                            int dyT = (int) tr->centrePos.y - (int) geoHeart->y;
                            int dSqT = dxT * dxT + dyT * dyT;
                            if (dSqT < closestTrsDSq) { closestTrsDSq = dSqT; closestTrsTag = tr->f0_tagId; }
                        });
                        int fdx = (int) room->centrePos.x - (int) geoHeart->x;
                        int fdy = (int) room->centrePos.y - (int) geoHeart->y;
                        if (trsCnt >= 2 && room->f0_tagId != closestTrsTag
                            && fdx * fdx + fdy * fdy >= 11 * 11 && slabCount >= 9) {
                            undersizedTreasury = false;  // Keep forward depots & Gem Treasury rings compact (<= 3x3)!
                        }
                    }
                }
                // v14.0 Stage 2: While waiting for the first Workshop 3x3 (5,400g), hold
                // non-critical room expansions so AI does not spend its gold upgrading
                // Treasury/Library/excess Lair before Workshop is built.
                if (holdForFirstWorkshop && !crooked) {
                    undersizedTemple = false;
                    if (!tinyUnusablePit) undersizedPit = false;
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
                    if (cp->cplayer->money < 6000) undersizedHatchery = false;
                    undersizedWorkshop = false;
                    if (slabCount >= 12) undersizedPit = false;
                    if (!libBookcaseFull) undersizedLibrary = false;
                    if (curPrisonCap > 2) undersizedPrison = false;
                }
                if (holdForFirstGraveyard && !crooked) {
                    undersizedTemple = false;
                    // v28.0 Phase F1 (#4): Never block cheap Hatchery 5x5 (2.7k, unlocks Bile Demon!) for 18k Graveyard!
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
                    bool hasPendingSideDig = false;
                    bool hasUnclaimedSideFloor = false;
                    static const int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                    int playerAndRoom = (int) myTag | ((int) room->typeId << 16);

                    auto hasCand = [](const std::vector<AdjCand> &vec, int x, int y) {
                        for (const AdjCand &c : vec) {
                            if (c.x == x && c.y == y) return true;
                        }
                        return false;
                    };

                    int targetSide = (undersizedLibrary && libBookcaseFull && slabCount >= 25 && slabCount < 36)
                                     ? ((bbW >= 6 || bbH >= 6) ? 7 : 6)
                                     : (undersizedPit
                                        ? ((slabCount < desiredPitSlabs && (bbW >= 5 || bbH >= 5)) ? 7 : 5)
                                        : (((undersizedLibrary && desiredLibSlabs >= 25)
                                            || (undersizedWorkshop && desiredWkspSlabs >= 25)
                                            || undersizedTemple
                                            || (undersizedHatchery && desiredHatchSlabs >= 25)) ? 5
                                           : (wantCanonical4x4 ? 4
                                              : (undersizedLair ? (desiredLairSlabs >= 25 ? 5 : 4) : 3))));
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
                                } else {
                                    uint16_t tOwn = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                                    dk2::MyTerrainDataObj *ttd = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                                    if ((tOwn == 0u || tOwn == dk2::g_neutralPlayerId) && isTerrainWalkableFloor(ttd)) {
                                        // v28.0 Phase F4: Freshly dug neutral floor awaiting Imp claim is valid expansion space!
                                        ++diggable;
                                    } else if (isTileDiggableForPlayer(cp->world, myTag, tx, ty, mapW, mapH, true)
                                               && !isProtectedChokeWall(tactics, tx, ty)) {
                                        ++diggable;
                                    }
                                }
                            }
                            // v26.0: STRICT full-side requirement — never start expanding a side that cannot finish cleanly!
                            if (buildable + diggable < len) return;
                            int sc = buildable * 40 + diggable * 12 + ((buildable == len) ? 200 : 0);
                            // v28.0 Phase F8 (#35): Strongly prefer squaring CombatPit to 5x5 BEFORE elongating
                            // to 4x6/4x7, while preserving 4x6/4x7 fallback if the short axis is rock-blocked!
                            if (undersizedPit && ((sideIdx <= 1) ? (bbW < 5) : (bbH < 5))) {
                                sc += 500;
                            }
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
                                uint16_t aOwn = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                                dk2::MyTerrainDataObj *atd = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                                if ((aOwn == 0u || aOwn == dk2::g_neutralPlayerId) && isTerrainWalkableFloor(atd)) {
                                    hasUnclaimedSideFloor = true;
                                }
                                bool digOk = isTileDiggableForPlayer(cp->world, myTag, ax, ay, mapW, mapH, false);
                                if (!digOk && (flexCapacityRoom || wantCanonical4x4 || crooked)
                                    && !isProtectedChokeWall(tactics, ax, ay)
                                    && isTileDiggableForPlayer(cp->world, myTag, ax, ay, mapW, mapH, true)) {
                                    int bx = ax + kDirs[d][0];
                                    int by = ay + kDirs[d][1];
                                    if (bx >= 2 && by >= 2 && bx < mapW - 2 && by < mapH - 2) {
                                        // v27.0 Live-Spectator Fix (100% fair!): If tile beyond our own wall is
                                        // unexplored, allow expanding into it just like a human player digging back
                                        // a Library/CombatPit wall; if explored, verify it's safe solid (no lava/enemy)!
                                        if (!isTileExplored(*tactics, bx, by)) {
                                            digOk = true;
                                        } else {
                                            dk2::MyMapElement *bme = cp->world->v_getMapElem(bx, by);
                                            if (bme) {
                                                uint16_t bOwn = (uint16_t) (bme->_playerIdFFF & 0x0FFFu);
                                                uint16_t bRoom = (uint16_t) (bme->_roomIdFFF & 0x0FFFu);
                                                bool hazardousBeyond = (bme->arr6DA4A8_idx == kTerrainImpenetrableRock
                                                                        || bme->arr6DA4A8_idx == kTerrainWater
                                                                        || bme->arr6DA4A8_idx == kTerrainLava
                                                                        || bme->arr6DA4A8_idx == kTerrainGems);
                                                bool ownSafeFloorBeyond = (bOwn == myTag && bRoom == 0u && !hazardousBeyond
                                                                           && isTerrainWalkableFloor(cp->world->v_f70_508DD0_getTerrainDataObj(bme->arr6DA4A8_idx)));
                                                bool safeSolid = (bOwn == 0u || bOwn == myTag)
                                                                 && !isTerrainWalkableFloor(cp->world->v_f70_508DD0_getTerrainDataObj(bme->arr6DA4A8_idx))
                                                                 && !hazardousBeyond;
                                                // v28.0 Phase F3: Allow expanding Library/Hatchery/Pit/etc. toward our OWN
                                                // safe empty corridor too (fixes false libExpandBlocked when corridor sits above/below!).
                                                if (flexCapacityRoom ? !ownSafeFloorBeyond : (safeSolid || ownSafeFloorBeyond)) digOk = true;
                                            }
                                        }
                                    }
                                }
                                if (digOk) {
                                    if (hasTileDigTask(cp->cplayer, ax, ay)) {
                                        hasPendingSideDig = true;
                                    } else if (!hasCand(digCands, ax, ay)) {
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

                    // v28.0 Phase F3/F4: NEVER mark *ExpandBlocked = true while Imps are digging OR claiming the side!
                    bool trulyBlocked = (buildCands.empty() && digCands.empty() && !hasPendingSideDig && !hasUnclaimedSideFloor);
                    if (undersizedLair) {
                        tactics->lairExpandBlocked = trulyBlocked;
                    }
                    if (undersizedHatchery) {
                        tactics->hatchExpandBlocked = trulyBlocked;
                    } else if (room->typeId == CRoom_typeId_Hatchery && slabCount >= 25) {
                        tactics->hatchExpandBlocked = false;
                    }
                    if (undersizedLibrary && libBookcaseFull) {
                        tactics->libExpandBlocked = trulyBlocked;
                    }
                    if (undersizedPit) {
                        tactics->pitExpandBlocked = trulyBlocked;
                    } else if (room->typeId == CRoom_typeId_CombatPit && slabCount >= 25) {
                        tactics->pitExpandBlocked = false;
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
                        // v28.0 Phase F1 (#4): Dig the full chosen side (up to 6 tiles) so 4x4->5x5 Hatchery/Workshop/
                        // Temple & 5x5->6x5 Library complete in 1 pass instead of 1500t of 3-tile trickle!
                        int digCap = (bestSide >= 0 && bestSideLen > 0)
                                     ? std::min(6, bestSideLen)
                                     : ((undersizedLibrary || undersizedPit) ? 5 : 3);
                        for (size_t di = 0; di < digCands.size() && dug < digCap; ++di) {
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
                            // v26.0 + v27.0 Live-Spectator Fix: Drop 1 nearest free healthy Imp beside digCands[0]
                            // for BOTH undersized Library AND undersized CombatPit so 3x3->4x4->5x5 expands fast!
                            int libDigImpTag = 0;
                            if (((undersizedLibrary && libBookcaseFull) || undersizedPit) && tendancySpeedLeft > 0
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
                    // v28.0 Phase F9 (#41): Allow demolishing a completely empty, bookcase-less dead Library
                    // (0 bookcases, 0 objects/spells, stuck >= 600t, trulyBlocked) so Keeper recovers 50% gold
                    // and builds a real 3x3 Library instead of staying res=0 for 45,000 ticks!
                    bool emptyDeadLib = (rType == CRoom_typeId_Library && libBookTiles == 0
                                         && room->objectList == 0 && roomBrokenAge >= 600u && trulyBlocked);
                    bool allowStripSell = emptyDeadLib
                                          || (!protectSoleLibrary
                                              && (stalledBrokenSecondary
                                                  || (deadCrookedStrip && !protectNearComplete
                                                      && ((!undersizedTemple && !undersizedLair && !undersizedTreasury && !isProtectedRoomType(rType))
                                                          || rType == CRoom_typeId_Library
                                                          || rType == CRoom_typeId_Workshop
                                                          || rType == CRoom_typeId_CombatPit))));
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

        (void) nextRoomTag;
    }

    return tendancySpeedLeft;
}

