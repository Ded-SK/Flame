#include "smart_ai_internal.h"

using namespace patch::smart_ai::detail;

namespace patch::smart_ai::detail {

    void invalidateFairVisibilityCache(PlayerTactics &tactics) {
        tactics.visCache[0].valid = false;
        tactics.visCache[1].valid = false;
        tactics.visCache[2].valid = false;
        tactics.blackboard.markDirty(false, false, true);
    }

    const std::vector<uint8_t> &getFairVisibilityGrid(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                                      int borderRadius, int unitRadius,
                                                      int &outW, int &outH) {
        static const std::vector<uint8_t> kEmptyGrid;
        outW = 0;
        outH = 0;
        if (!cp || !cp->world || !cp->cplayer) return kEmptyGrid;
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if (w <= 0 || h <= 0 || w > 512 || h > 512) return kEmptyGrid;

        uint32_t tick = cp->world->getGameTick();
        int matchIdx = -1;
        for (int i = 0; i < 3; ++i) {
            const PlayerTactics::CachedVisGrid &slot = tactics.visCache[i];
            if (slot.valid && slot.tick == tick
                && slot.borderRadius == borderRadius && slot.unitRadius == unitRadius
                && slot.w == w && slot.h == h) {
                outW = slot.w;
                outH = slot.h;
                return slot.grid;
            }
            if (matchIdx < 0 && slot.borderRadius == borderRadius && slot.unitRadius == unitRadius) {
                matchIdx = i;
            }
        }

        if (matchIdx < 0) {
            matchIdx = (int) (tactics.visCacheNext % 3u);
            tactics.visCacheNext = (tactics.visCacheNext + 1u) % 3u;
        }
        PlayerTactics::CachedVisGrid &slot = tactics.visCache[matchIdx];
        size_t cellCount = (size_t) w * (size_t) h;
        if (slot.grid.size() == cellCount) {
            std::fill(slot.grid.begin(), slot.grid.end(), 0u);
        } else {
            slot.grid.assign(cellCount, 0u);
        }
        slot.tick = tick;
        slot.borderRadius = borderRadius;
        slot.unitRadius = unitRadius;
        slot.w = w;
        slot.h = h;
        slot.valid = true;

        std::vector<uint8_t> &grid = slot.grid;
        if (tactics.revealMapSpecialActive) {
            std::fill(grid.begin(), grid.end(), 1u);
            if (tactics.exploredW != w || tactics.exploredH != h || tactics.exploredGrid.size() != cellCount) {
                tactics.exploredW = w;
                tactics.exploredH = h;
                tactics.exploredGrid.assign(cellCount, 1u);
            } else {
                std::fill(tactics.exploredGrid.begin(), tactics.exploredGrid.end(), 1u);
            }
            outW = w;
            outH = h;
            return grid;
        }
        auto markBox = [&](int cx, int cy, int r) {
            int x0 = std::max(0, cx - r);
            int y0 = std::max(0, cy - r);
            int x1 = std::min(w - 1, cx + r);
            int y1 = std::min(h - 1, cy + r);
            for (int y = y0; y <= y1; ++y) {
                uint8_t *row = &grid[(size_t) y * (size_t) w];
                for (int x = x0; x <= x1; ++x) {
                    row[x] = 1u;
                }
            }
        };

        // v28.0 Phase F8 (#29): 1-pass ownMask + border-only markBox (8-10x fewer writes, 0 extra virtual
        // calls, 100% mathematically identical visibility grid!).
        uint16_t myTag = cp->cplayer->f0_tagId;
        if (tactics.visOwnMask.size() != cellCount) {
            tactics.visOwnMask.assign(cellCount, 0u);
        } else {
            std::fill(tactics.visOwnMask.begin(), tactics.visOwnMask.end(), 0u);
        }
        uint8_t *ownM = tactics.visOwnMask.data();
        for (int y = 0; y < h; ++y) {
            size_t rowOff = (size_t) y * (size_t) w;
            for (int x = 0; x < w; ++x) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                if (me && (me->_playerIdFFF & 0x0FFF) == myTag) {
                    ownM[rowOff + (size_t) x] = 1u;
                    grid[rowOff + (size_t) x] = 1u;
                }
            }
        }
        if (borderRadius > 0) {
            for (int y = 0; y < h; ++y) {
                size_t rowOff = (size_t) y * (size_t) w;
                for (int x = 0; x < w; ++x) {
                    if (!ownM[rowOff + (size_t) x]) continue;
                    bool isInterior = (x > 0 && x < w - 1 && y > 0 && y < h - 1
                                       && ownM[rowOff + (size_t) (x - 1)]
                                       && ownM[rowOff + (size_t) (x + 1)]
                                       && ownM[rowOff - (size_t) w + (size_t) x]
                                       && ownM[rowOff + (size_t) w + (size_t) x]);
                    if (!isInterior) {
                        markBox(x, y, borderRadius);
                    }
                }
            }
        }

        forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
            if (c->f3C_health <= 0 || !c->_belongsTo((int16_t) myTag)) return true;
            int cx = (int) (c->f16_pos.x >> 12);
            int cy = (int) (c->f16_pos.y >> 12);
            markBox(cx, cy, unitRadius);
            return true;
        });

        for (const PlayerTactics::SightReveal &sr : tactics.sightReveals) {
            if (!sr.used || (int32_t) (tick - sr.expireTick) > 0) continue;
            markBox((int) sr.x, (int) sr.y, 6);
        }

        if (tactics.exploredW != w || tactics.exploredH != h || tactics.exploredGrid.size() != cellCount) {
            tactics.exploredGrid.assign(cellCount, 0u);
            tactics.exploredW = w;
            tactics.exploredH = h;
        }
        for (size_t i = 0; i < cellCount; ++i) {
            if (grid[i] != 0) tactics.exploredGrid[i] = 1u;
        }

        outW = w;
        outH = h;
        return slot.grid;
    }

    void buildFairVisibilityGrid(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 int borderRadius, int unitRadius,
                                 std::vector<uint8_t> &grid, int &outW, int &outH) {
        const std::vector<uint8_t> &cached = getFairVisibilityGrid(cp, tactics, borderRadius, unitRadius, outW, outH);
        grid = cached;
    }

    bool isGridCellVisible(const std::vector<uint8_t> &grid, int w, int h, int x, int y) {
        if (x < 0 || y < 0 || x >= w || y >= h) return false;
        size_t idx = (size_t) y * (size_t) w + (size_t) x;
        return idx < grid.size() && grid[idx] != 0;
    }

    bool isTileExplored(const PlayerTactics &tactics, int x, int y) {
        if (x < 0 || y < 0 || x >= tactics.exploredW || y >= tactics.exploredH) return false;
        size_t idx = (size_t) y * (size_t) tactics.exploredW + (size_t) x;
        return idx < tactics.exploredGrid.size() && tactics.exploredGrid[idx] != 0;
    }

    int countUnexploredNear(const PlayerTactics &tactics, int cx, int cy, int radius) {
        if (tactics.revealMapSpecialActive) return 0;
        if (tactics.exploredW <= 0 || tactics.exploredH <= 0 || tactics.exploredGrid.empty()) {
            return (2 * radius + 1) * (2 * radius + 1);
        }
        int x0 = std::max(2, cx - radius);
        int y0 = std::max(2, cy - radius);
        int x1 = std::min(tactics.exploredW - 3, cx + radius);
        int y1 = std::min(tactics.exploredH - 3, cy + radius);
        int unexp = 0;
        for (int y = y0; y <= y1; ++y) {
            const uint8_t *row = &tactics.exploredGrid[(size_t) y * (size_t) tactics.exploredW];
            for (int x = x0; x <= x1; ++x) {
                if (row[x] == 0u) ++unexp;
            }
        }
        return unexp;
    }

    bool isTileRememberedNear(const std::vector<PlayerTactics::DiscoveredTile> &list,
                               int x, int y, int maxRadius) {
        for (const PlayerTactics::DiscoveredTile &dt : list) {
            int dx = std::abs(x - (int) dt.x);
            int dy = std::abs(y - (int) dt.y);
            if (std::max(dx, dy) <= maxRadius) return true;
        }
        return false;
    }

    void rememberTileAnchor(std::vector<PlayerTactics::DiscoveredTile> &list,
                            int x, int y, uint32_t tick, size_t maxCap, int mergeRadius) {
        for (PlayerTactics::DiscoveredTile &dt : list) {
            if (std::max(std::abs(x - (int) dt.x), std::abs(y - (int) dt.y)) <= mergeRadius) {
                dt.lastSeenTick = tick;
                return;
            }
        }
        if (list.size() >= maxCap) {
            list.erase(list.begin());
        }
        PlayerTactics::DiscoveredTile entry;
        entry.x = (uint16_t) x;
        entry.y = (uint16_t) y;
        entry.lastSeenTick = tick;
        list.push_back(entry);
    }

    bool isPoiOnCooldown(const PlayerTactics::StaticPoi &poi, uint32_t tick) {
        return poi.cooldownUntilTick != 0u
               && tick < poi.cooldownUntilTick
               && (poi.cooldownUntilTick - tick) < 100000u;
    }

    uint32_t computePoiBackoffTicks(uint8_t failCount) {
        if (failCount <= 1u) return 1200u;
        if (failCount == 2u) return 3600u;
        return 7200u;
    }

    bool playerCanBuildBridge(dk2::CPlayer *player) {
        if (!player) return false;
        return player->fun_4BAB20(CRoom_typeId_WoodenBridge) == 3
               || player->fun_4BAB20(CRoom_typeId__StoneBridge) == 3;
    }

    bool hasExploredBarrier(dk2::CWorld *world, const PlayerTactics *tactics, int x0, int y0, int x1, int y1) {
        if (!world) return false;
        bool strictFog = patch::smart_ai::fairVisionGold()
                         || patch::smart_ai::fairVisionRooms()
                         || patch::smart_ai::fairVisionAttacks();
        int dx = x1 - x0;
        int dy = y1 - y0;
        int steps = std::min(32, std::max(std::abs(dx), std::abs(dy)));
        if (steps <= 0) return false;
        for (int s = 1; s < steps; ++s) {
            int sx = x0 + (dx * s) / steps;
            int sy = y0 + (dy * s) / steps;
            if (!world->v_testCoordsInBounds_509090((uint32_t) sx, (uint32_t) sy)) continue;
            if (strictFog && tactics && !isTileExplored(*tactics, sx, sy)) continue;
            dk2::MyMapElement *me = world->v_getMapElem(sx, sy);
            if (!me) continue;
            uint8_t idx = me->arr6DA4A8_idx;
            if (idx == kTerrainWater || idx == kTerrainLava || idx == kTerrainImpenetrableRock) {
                return true;
            }
        }
        return false;
    }

    bool hasLiquidOrImpenetrableBarrier(dk2::CWorld *world, int x0, int y0, int x1, int y1) {
        return hasExploredBarrier(world, nullptr, x0, y0, x1, y1);
    }

    bool isStaticBriefingPoiNear(const PlayerTactics &tactics, int x, int y, int radius, uint8_t kindMask) {
        for (const PlayerTactics::StaticPoi &poi : tactics.briefingPois) {
            if ((kindMask & (1u << poi.kind)) == 0) continue;
            if (std::max(std::abs((int) poi.x - x), std::abs((int) poi.y - y)) <= radius) {
                return true;
            }
        }
        return false;
    }

    bool hasTileDigTask(dk2::CPlayer *player, int x, int y) {
        if (!player || !player->taskStack) return false;
        dk2::Pos2us pos{(uint16_t) x, (uint16_t) y};
        return player->taskStack->sub_508290(&pos) != 0;
    }

    bool isTileDiggableForPlayer(dk2::CWorld *world, uint16_t myTag, int x, int y, int w, int h,
                                 bool allowOwnReinforcedWall, bool allowEnemyReinforcedWall) {
        if (!world || x < 2 || y < 2 || x >= w - 2 || y >= h - 2) return false;
        dk2::MyMapElement *me = world->v_getMapElem(x, y);
        if (!me) return false;
        // v26.0 Wave 4A (#15): Indestructible Gems (kTerrainGems = 7) have terrain flag 0x08 (mineable)
        // yet NEVER collapse into walkable floor! Excluding kTerrainGems here prevents infinite corridor
        // & room-expansion deadlocks on Gem-ringed Portals (like BottleneckPlus!), while Gem mining in
        // scanFairGoldDeposits / Gem Seam Treasury Ring / Task 6 checks kTerrainGems directly!
        if (me->arr6DA4A8_idx == kTerrainGems) return false;
        dk2::MyTerrainDataObj *td = world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
        if (!td || (td->_flags & 0x08) == 0) return false;
        uint16_t owner = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
        if (owner == myTag) {
            return allowOwnReinforcedWall && me->arr6DA4A8_idx == kTerrainReinforcedWall;
        }
        if (owner != 0 && owner != dk2::g_neutralPlayerId) {
            // v29.0 A16-99 (BIN DKII-DX.EXE 0x00512DD6): Engine GameActionHandler_N28 (actionKind=40)
            // legally allows Imps to dig enemy ReinforcedWall (idx=9, flag 0x08) with 0 mana / no Tremor!
            // Strictly opt-in (allowEnemyReinforcedWall=false by default for all room/gold builders!).
            return allowEnemyReinforcedWall && me->arr6DA4A8_idx == kTerrainReinforcedWall;
        }
        return true;
    }

    int countGoldTilesNear(dk2::CWorld *world, int gx, int gy, int radius,
                           const PlayerTactics *exploredFilter) {
        if (!world) return 0;
        int w = world->v_getCMapWidth_508FA0();
        int h = world->v_getCMapHeight_508FB0();
        int x0 = std::max(0, gx - radius);
        int y0 = std::max(0, gy - radius);
        int x1 = std::min(w - 1, gx + radius);
        int y1 = std::min(h - 1, gy + radius);
        int count = 0;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                if (exploredFilter && !isTileExplored(*exploredFilter, x, y)) continue;
                dk2::MyTerrainDataObj *td = world->v_sub_509450(x, y);
                dk2::MyMapElement *me = world->v_getMapElem(x, y);
                if ((td && td->f185 > 0) || (me && me->arr6DA4A8_idx == kTerrainGems)) ++count;
            }
        }
        return count;
    }

    bool goldHintHasRemainingGold(dk2::CWorld *world, int gx, int gy, int radius,
                                  const PlayerTactics *exploredFilter) {
        return countGoldTilesNear(world, gx, gy, radius, exploredFilter) > 0;
    }

    // v31.0 Wave N1-4: Unified SSOT HeroPocket breach readiness check.
    // Exact DK2 Rooms.kwd semantics for fun_4BAB20: 0 = unavailable on map, 2 = researching in Library, 3 = buildable.
    // Requires >= 10 combat fighters, not under Heart danger, functional Prison with free slots (when Prison exists
    // on map), and functional TortureRoom (whenever TortureRoom exists on map, incl. status==2 still researching!).
    bool isHeroPocketBreachAllowed(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics) {
        if (!cp || !cp->cplayer) return false;
        if (tactics && tactics->situation.heartInDanger) return false;
        if (countLivingCombatCreatures(cp) < 10) return false;
        RoomInventory inv;
        collectRoomInventory(cp, inv);
        int prisonState = (int) cp->cplayer->fun_4BAB20(CRoom_typeId_Prison);
        if (prisonState != 0 && !isRoomBuildDisabled(cp, CRoom_typeId_Prison)) {
            if (inv.prison.functionalRooms <= 0 || inv.prison.used >= inv.prison.capacity) {
                return false;
            }
        }
        int tortureState = (int) cp->cplayer->fun_4BAB20(CRoom_typeId_TortureRoom);
        if (tortureState != 0 && !isRoomBuildDisabled(cp, CRoom_typeId_TortureRoom)) {
            if (inv.torture.functionalRooms <= 0) {
                return false;
            }
        }
        return true;
    }

    // v31.0 Wave N2-1: Unified Hero Capture Pipeline SSOT (delegates directly to isHeroPocketBreachAllowed,
    // zero duplication! Adds Library + >=3x3 Prison with >=3 free cells for controlled chamber breaches).
    bool isHeroCapturePipelineReady(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                                    const RoomInventory *optInv) {
        if (!isHeroPocketBreachAllowed(cp, tactics)) return false;
        RoomInventory localInv;
        const RoomInventory *invPtr = optInv;
        if (!invPtr) {
            collectRoomInventory(cp, localInv);
            invPtr = &localInv;
        }
        if (!hasLibraryOrUnavailable(cp, *invPtr)) return false;
        int prisonState = (int) cp->cplayer->fun_4BAB20(CRoom_typeId_Prison);
        if (prisonState != 0 && !isRoomBuildDisabled(cp, CRoom_typeId_Prison)) {
            if (invPtr->prison.slabs < 9 || (invPtr->prison.capacity - invPtr->prison.used) < 3) {
                return false;
            }
        }
        return true;
    }

    // v31.0 Wave N2-2: Unified Fair Map-Objective Planner (Short / Mid / Long Horizon arbiter).
    // 100% Fair visGrid-only & briefingPois-only (0 maphack), strict-fog safe, pauses Short/Mid on UnderSiege!
    const PlayerTactics::ActiveObjective &evaluateBestMapObjective(dk2::MyComputerPlayer *cp,
                                                                   PlayerTactics &tactics,
                                                                   uint32_t tick) {
        if (!cp || !cp->world || !cp->cplayer) return tactics.activeObjective;
        if (tactics.situation.heartInDanger || tactics.macroPhase == PlayerTactics::MacroPhase::UnderSiege) {
            if (tactics.activeObjective.horizon == 1u || tactics.activeObjective.horizon == 2u) {
                tactics.activeObjective.horizon = 0u;
                tactics.activeObjective.lockUntilTick = 0u;
            }
            return tactics.activeObjective;
        }
        if (tactics.lastObjectiveEvalTick != 0u && tick >= tactics.lastObjectiveEvalTick
            && (tick - tactics.lastObjectiveEvalTick) < 60u && tactics.activeObjective.horizon != 0u) {
            return tactics.activeObjective;
        }
        tactics.lastObjectiveEvalTick = tick;

        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart) return tactics.activeObjective;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int visW = 0, visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);

        // Count owned portals & evaluate pipeline readiness
        int ownedPortals = 0;
        {
            uint16_t rt = cp->cplayer->roomList;
            for (int g = 0; g < 128 && isValidRoomTag(rt); ++g) {
                dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rt];
                if (!rm) break;
                if (!rm->destroyed && !rm->beingDeleted && rm->typeId == CRoom_typeId_Entrance) ++ownedPortals;
                if (rm->playerRoomListNodeY == rt) break;
                rt = rm->playerRoomListNodeY;
            }
        }
        bool truceNow = isPeaceTruceActive(tick);
        bool heroReady = !truceNow && isHeroCapturePipelineReady(cp, &tactics);
        int maxMana = std::max(1, cp->cplayer->maxMana);
        int manaPct = std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / maxMana), 0, 100);

        auto isObjBackedOff = [&](int ox, int oy) -> bool {
            for (int fi = 0; fi < 8; ++fi) {
                if (tactics.failedNeutralDigUntil[fi] > tick
                    && std::abs((int) tactics.failedNeutralDigX[fi] - ox) <= 3
                    && std::abs((int) tactics.failedNeutralDigY[fi] - oy) <= 3) {
                    return true;
                }
            }
            return false;
        };
        auto isVisiblyCaptured = [&](int ox, int oy, bool isHeroTarget) -> bool {
            if (!isGridCellVisible(visGrid, visW, visH, ox, oy)) return false;
            dk2::MyMapElement *me = cp->world->v_getMapElem(ox, oy);
            if (!me) return false;
            uint16_t ow = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
            if (ow == myTag) return true;
            if (ow != 0u && ow != dk2::g_neutralPlayerId && isHostileKeeperId(cp, ow)) {
                if (isHeroTarget && ow == dk2::g_goodPlayerId) return false;
                return true;
            }
            return false;
        };

        // Pick best candidate across Short (1) > Mid (2) > Long (3) horizons
        PlayerTactics::ActiveObjective best;
        int bestScore = INT32_MIN;
        auto consider = [&](uint16_t ox, uint16_t oy, uint8_t kind, uint8_t horizon, int score,
                            int vHeroPwr = 0, uint8_t vHeroCnt = 0u) {
            if (ox == 0u && oy == 0u) return;
            if (best.horizon == 0u || horizon < best.horizon || (horizon == best.horizon && score > bestScore)) {
                best.x = ox;
                best.y = oy;
                best.kind = kind;
                best.horizon = horizon;
                best.verifiedHeroPwr = vHeroPwr;
                best.verifiedHeroCnt = vHeroCnt;
                bestScore = score;
            }
        };

        // 1) Fairly revealed neutral rooms (works in BOTH briefing=true AND strict-fog!)
        dk2::CPlayer *neutralPl = (dk2::CPlayer *) getSceneObjectSafe(dk2::g_neutralPlayerId);
        if (neutralPl) {
            uint16_t nrt = neutralPl->roomList;
            for (int g = 0; g < 128 && isValidRoomTag(nrt); ++g) {
                dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[nrt];
                if (!rm) break;
                if (!rm->destroyed && !rm->beingDeleted) {
                    int px = (int) rm->centrePos.x, py = (int) rm->centrePos.y;
                    if ((isGridCellVisible(visGrid, visW, visH, px, py) || isTileExplored(tactics, px, py))
                        && !isObjBackedOff(px, py)) {
                        int dSq = (px - (int) heart->x) * (px - (int) heart->x)
                                  + (py - (int) heart->y) * (py - (int) heart->y);
                        if (rm->typeId == CRoom_typeId_Entrance && ownedPortals < 2) {
                            consider((uint16_t) px, (uint16_t) py, PlayerTactics::StaticPoi::kPortal, 1u, 6000 - dSq);
                        } else if (dSq <= 26 * 26
                                   && (rm->typeId == CRoom_typeId_CombatPit || rm->typeId == CRoom_typeId_Library
                                       || rm->typeId == CRoom_typeId_Workshop || rm->typeId == CRoom_typeId_Temple)) {
                            dk2::CRoom *ownR = nullptr;
                            bool missing = (cp->cplayer->findRoomOfType((char) rm->typeId, &ownR) == 0);
                            consider((uint16_t) px, (uint16_t) py, PlayerTactics::StaticPoi::kNeutralRoom, 1u,
                                     (missing ? 5200 : 4200) - dSq);
                        }
                    }
                }
                if (rm->playerRoomListNodeY == nrt) break;
                nrt = rm->playerRoomListNodeY;
            }
        }

        // 2) Discovered unguarded/guarded Magic Special Boxes & Free Neutral Creatures (100% fair!)
        for (size_t si = 0; si < sizeof(tactics.discoveredSpecials) / sizeof(tactics.discoveredSpecials[0]); ++si) {
            const auto &ss = tactics.discoveredSpecials[si];
            if (!ss.used) continue;
            int dSq = ((int) ss.x - (int) heart->x) * ((int) ss.x - (int) heart->x)
                      + ((int) ss.y - (int) heart->y) * ((int) ss.y - (int) heart->y);
            if (ss.guardPower == 0) {
                consider(ss.x, ss.y, 6u, 1u, 5400 - dSq);
            } else if (heroReady) {
                consider(ss.x, ss.y, 6u, 2u, 3800 - dSq);
            }
        }
        for (size_t ni = 0; ni < sizeof(tactics.discoveredNeutrals) / sizeof(tactics.discoveredNeutrals[0]); ++ni) {
            const auto &ns = tactics.discoveredNeutrals[ni];
            if (!ns.used || ns.attempts >= 3u) continue;
            int dSq = ((int) ns.x - (int) heart->x) * ((int) ns.x - (int) heart->x)
                      + ((int) ns.y - (int) heart->y) * ((int) ns.y - (int) heart->y);
            consider(ns.x, ns.y, 7u, 1u, 5000 - dSq);
        }

        // 3) Static map briefing POIs (strictly when fairStaticMapBriefing() is enabled)
        if (patch::smart_ai::fairStaticMapBriefing()) {
            for (const PlayerTactics::StaticPoi &poi : tactics.briefingPois) {
                if (poi.scouted || poi.failCount > 0u || isPoiOnCooldown(poi, tick)
                    || isObjBackedOff((int) poi.x, (int) poi.y)) continue;
                bool isHeroPoi = (poi.kind == PlayerTactics::StaticPoi::kHeroPocket);
                if (isVisiblyCaptured((int) poi.x, (int) poi.y, isHeroPoi)) continue;
                int dx = (int) poi.x - (int) heart->x;
                int dy = (int) poi.y - (int) heart->y;
                int dSq = dx * dx + dy * dy;
                int cheb = std::max(std::abs(dx), std::abs(dy));
                if (poi.kind == PlayerTactics::StaticPoi::kPortal && ownedPortals < 2) {
                    if (poi.ownHalf || ownedPortals == 0) {
                        consider(poi.x, poi.y, poi.kind, 1u, 5800 - dSq);
                    } else if (!truceNow && tick >= 3000u) {
                        consider(poi.x, poi.y, poi.kind, 3u, 3000 - dSq);
                    }
                } else if (poi.kind == PlayerTactics::StaticPoi::kNeutralRoom && dSq <= 26 * 26) {
                    consider(poi.x, poi.y, poi.kind, 1u, 4600 - dSq);
                } else if (poi.kind == PlayerTactics::StaticPoi::kManaVault && manaPct < 75) {
                    if (poi.ownHalf) consider(poi.x, poi.y, poi.kind, 1u, 4500 - dSq);
                    else if (!truceNow && tick >= 4500u) consider(poi.x, poi.y, poi.kind, 3u, 2800 - dSq);
                } else if (poi.kind == PlayerTactics::StaticPoi::kGoldHint && poi.ownHalf && cp->cplayer->money < 4000) {
                    consider(poi.x, poi.y, poi.kind, 1u, 4300 - dSq);
                } else if (isHeroPoi && heroReady && cheb <= 36) {
                    // Strictly 100% visGrid-only verified hero garrison count/power (0 maphack!)
                    int vCnt = 0, vPwr = 0;
                    dk2::CPlayer *goodPl = (dk2::CPlayer *) getSceneObjectSafe(dk2::g_goodPlayerId);
                    if (goodPl) {
                        // FOW-OK: guarded by isGridCellVisible before reading any hero fields!
                        forEachOwnedCreatureSafe(goodPl, [&](dk2::CCreature *hc) -> bool {
                            int hx = (int) (hc->f16_pos.x >> 12), hy = (int) (hc->f16_pos.y >> 12);
                            if (!isGridCellVisible(visGrid, visW, visH, hx, hy)) return true;
                            if (hc->f3C_health <= 0 || !hc->creatureData || isWorker(hc)
                                || isUnconsciousBody(hc) || isEnemyHiddenOrCaptive(hc)) return true;
                            if (std::max(std::abs(hx - (int) poi.x), std::abs(hy - (int) poi.y)) <= 8) {
                                ++vCnt;
                                vPwr += std::max(50, defenceFor(hc));
                            }
                            return true;
                        });
                    }
                    if (poi.verifiedHeroPwr > 0 && poi.verifiedHeroCnt > 0u) {
                        vCnt = std::max(vCnt, (int) poi.verifiedHeroCnt);
                        vPwr = std::max(vPwr, poi.verifiedHeroPwr);
                    }
                    int hpBonus = (tactics.archetype == PlayerTactics::KeeperArchetype::HeroCrusader) ? 600 : 0;
                    consider(poi.x, poi.y, poi.kind, 2u, 4200 + hpBonus - dSq, vPwr, (uint8_t) std::min(vCnt, 255));
                }
            }
        }
        // 4) Live discovered Good Heroes (Mid Horizon — works in BOTH briefing & strict-fog!)
        if (heroReady && tactics.goodHeroesSeen && (tactics.goodHeroX || tactics.goodHeroY)
            && tick >= tactics.goodHeroLastSeenTick && (tick - tactics.goodHeroLastSeenTick) <= 1800u
            && !isObjBackedOff((int) tactics.goodHeroX, (int) tactics.goodHeroY)) {
            int dSq = ((int) tactics.goodHeroX - (int) heart->x) * ((int) tactics.goodHeroX - (int) heart->x)
                      + ((int) tactics.goodHeroY - (int) heart->y) * ((int) tactics.goodHeroY - (int) heart->y);
            consider(tactics.goodHeroX, tactics.goodHeroY, PlayerTactics::StaticPoi::kHeroPocket, 2u,
                     4500 - dSq, tactics.goodHeroPower, (uint8_t) std::min(tactics.goodHeroCount, 255));
        }

        // Hysteresis lock: keep current locked objective unless expired, completed, backed off, or strictly higher horizon!
        auto &cur = tactics.activeObjective;
        bool curIsHero = (cur.kind == PlayerTactics::StaticPoi::kHeroPocket);
        bool curStillValid = (cur.horizon != 0u && tick < cur.lockUntilTick
                              && !isObjBackedOff((int) cur.x, (int) cur.y)
                              && !isVisiblyCaptured((int) cur.x, (int) cur.y, curIsHero));
        if (curStillValid && cur.kind == PlayerTactics::StaticPoi::kPortal && ownedPortals >= 2) {
            curStillValid = false;
        }
        if (curStillValid && curIsHero && !heroReady) {
            curStillValid = false;
        }
        if (curStillValid && patch::smart_ai::fairStaticMapBriefing() && cur.kind >= 1u && cur.kind <= 5u) {
            for (const PlayerTactics::StaticPoi &poi : tactics.briefingPois) {
                if (poi.kind == cur.kind
                    && std::abs((int) poi.x - (int) cur.x) <= 2
                    && std::abs((int) poi.y - (int) cur.y) <= 2) {
                    if (poi.scouted || poi.failCount > 0u || isPoiOnCooldown(poi, tick)) {
                        curStillValid = false;
                    }
                    break;
                }
            }
        }
        bool shouldSwitch = (!curStillValid)
                            || (best.horizon != 0u && best.horizon < cur.horizon);
        if (shouldSwitch) {
            bool sameCluster = (best.kind == cur.kind && best.horizon == cur.horizon
                                && std::max(std::abs((int) best.x - (int) cur.x),
                                            std::abs((int) best.y - (int) cur.y)) <= 8);
            bool changed = (!sameCluster)
                           && (best.x != cur.x || best.y != cur.y || best.kind != cur.kind || best.horizon != cur.horizon);
            cur = best;
            cur.lockUntilTick = (best.horizon != 0u) ? (tick + 480u) : 0u;
            if (changed && cur.horizon != 0u) {
                const char *hName = (cur.horizon == 1u) ? "Short" : ((cur.horizon == 2u) ? "Mid" : "Long");
                aiLog("[smart_ai] map-objective: player=%d tick=%u locked=(%u,%u) kind=%u horizon=%s verHero=(%u,%d) [N2-objective-lock]",
                      (int) myTag, tick, (unsigned) cur.x, (unsigned) cur.y, (unsigned) cur.kind,
                      hName, (unsigned) cur.verifiedHeroCnt, cur.verifiedHeroPwr);
            }
        }
        return tactics.activeObjective;
    }

    int dispatchDigCorridorToward(dk2::MyComputerPlayer *cp, int targetX, int targetY, int maxNewTiles,
                                  int &outStartX, int &outStartY, int &outBestFrontierDistSq,
                                  const std::vector<uint8_t> *seedMask, bool allowEnemyWall,
                                  int maxDeviationFromGoal, bool allowHeroBreach) {
        outStartX = -1;
        outStartY = -1;
        outBestFrontierDistSq = INT32_MAX;
        if (!cp || !cp->world || !cp->cplayer || !cp->cplayer->taskStack) return 0;
        if (cp->cplayer->taskStack->numberOfFreeTasks <= 20) return 0;
        bool canDigEnemyWall = allowEnemyWall && !isPeaceTruceActive(cp->world->getGameTick());

        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if (w <= 4 || h <= 4 || w > 512 || h > 512) return 0;

        static const int kDirs[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
        uint16_t myTag = cp->cplayer->f0_tagId;
        bool canBridge = playerCanBuildBridge(cp->cplayer);
        int cellCount = w * h;

        PlayerTactics *tacticsBuf = findOrCreateTactics(cp);
        if (!tacticsBuf) return 0;
        // v29.0 Stage 2 (#37): Reuse PlayerTactics scratch buffers (zero heap allocations per BFS!).
        std::vector<int32_t> &parent = tacticsBuf->bfsParentScratch;
        std::vector<int16_t> &dist = tacticsBuf->bfsDistScratch;
        parent.assign((size_t) cellCount, -1);
        dist.assign((size_t) cellCount, -1);
        // v28.0 Phase F11 (#63) + v29.0 A12-1: Resolve getHeartConnectedGrid BEFORE touching bfsQueueScratch!
        const std::vector<uint8_t> *effectiveSeed = seedMask;
        if (!effectiveSeed) {
            effectiveSeed = getHeartConnectedGrid(cp);
        }
        bool useSeedMask = (effectiveSeed != nullptr && effectiveSeed->size() == (size_t) cellCount);
        std::vector<int> &dq = tacticsBuf->bfsQueueScratch;
        dq.clear();

        auto seedOwnFloor = [&](bool applyMask) {
            for (int y = 1; y < h - 1; ++y) {
                for (int x = 1; x < w - 1; ++x) {
                    int idx = y * w + x;
                    if (applyMask && (*effectiveSeed)[(size_t) idx] == 0u) continue;
                    dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                    if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag) continue;
                    if (!isImpWalkableFloorOrBridge(cp->world, me)) continue;

                    dist[idx] = 0;
                    dq.push_back(idx);

                    int dxFloor = targetX - x;
                    int dyFloor = targetY - y;
                    int floorDistSq = dxFloor * dxFloor + dyFloor * dyFloor;
                    if (floorDistSq < outBestFrontierDistSq) {
                        outBestFrontierDistSq = floorDistSq;
                    }
                }
            }
        };
        seedOwnFloor(useSeedMask);
        if (dq.empty() && useSeedMask) {
            seedOwnFloor(false);
        }

        if (dq.empty()) return 0;

        PlayerTactics *tactics = findOrCreateTactics(cp);
        int visW = 0;
        int visH = 0;
        static const std::vector<uint8_t> kEmptyVis;
        const std::vector<uint8_t> &visGrid = tactics
                                              ? getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH)
                                              : kEmptyVis;
        bool strictFog = patch::smart_ai::fairVisionGold()
                         || patch::smart_ai::fairVisionRooms()
                         || patch::smart_ai::fairVisionAttacks();
        bool avoidHostileBreach = patch::smart_ai::smartDigLogistics()
                                  && (!tactics || tactics->activeOpPlan != PlayerTactics::OpPlan::PressAdvantage);
        // v17.1 + v31.0 Wave N1-4: Unified SSOT HeroPocket perimeter guard — never breach Good Hero outpost walls
        // (g_goodPlayerId; never affects kPortal / kNeutralRoom / kManaVault!) until Prison+Torture+army>=10 unless allowHeroBreach!
        bool avoidEarlyHeroBreach = !allowHeroBreach && !isHeroPocketBreachAllowed(cp, tactics);
        int firstHeroGuardX = -1, firstHeroGuardY = -1;

        // v29.0 A7-9 + A11-6: Reuse PlayerTactics::digBuckets[32] scratch ring (0 heap allocations/call!)
        std::vector<int> *digBuckets = tacticsBuf->digBuckets;
        for (int bi = 0; bi < 32; ++bi) digBuckets[bi].clear();
        int digBucketCount = 0;
        for (int idx0 : dq) {
            digBuckets[0].push_back(idx0);
            ++digBucketCount;
        }
        dq.clear();
        int curDigCost = 0;

        int bestReachedIdx = -1;
        int bestReachedDistSq = outBestFrontierDistSq;
        int expansions = 0;
        int maxExpansions = cellCount * 2;

        uint32_t digTick = cp->world->getGameTick();
        // v29.0 A12-5: Respect digDangerZones even during PressAdvantage (exempting only explicit breach corridor!)
        bool isBreachCorridorGoal = (tactics != nullptr && tactics->routeOrder.active
                                     && std::max(std::abs(targetX - (int) tactics->routeOrder.breachX),
                                                 std::abs(targetY - (int) tactics->routeOrder.breachY)) <= 6);
        bool respectDigDanger = patch::smart_ai::smartImpDangerUntag()
                                && tactics != nullptr
                                && !isBreachCorridorGoal;
        while (digBucketCount > 0 && expansions < maxExpansions) {
            while (curDigCost < 220 && digBuckets[curDigCost & 31].empty()) ++curDigCost;
            if (curDigCost >= 220) break;
            int curIdx = digBuckets[curDigCost & 31].back();
            digBuckets[curDigCost & 31].pop_back();
            --digBucketCount;
            if ((int) dist[curIdx] != curDigCost) continue;
            ++expansions;

            int cx = curIdx % w;
            int cy = curIdx / w;
            int16_t curDist = dist[curIdx];
            if (curDist >= 220) continue;

            if (cx == targetX && cy == targetY) {
                bestReachedIdx = curIdx;
                bestReachedDistSq = 0;
                break;
            }
            int prevDigIdx = parent[curIdx];
            int prevDx = (prevDigIdx >= 0) ? (cx - (prevDigIdx % w)) : 0;
            int prevDy = (prevDigIdx >= 0) ? (cy - (prevDigIdx / w)) : 0;

            for (int d = 0; d < 4; ++d) {
                int nx = cx + kDirs[d][0];
                int ny = cy + kDirs[d][1];
                if (nx < 1 || ny < 1 || nx >= w - 1 || ny >= h - 1) continue;
                if (respectDigDanger && isTileInDigDangerZone(*tactics, nx, ny, digTick, 7)) {
                    continue;
                }

                int nIdx = ny * w + nx;
                bool known = !strictFog || !tactics
                             || isGridCellVisible(visGrid, visW, visH, nx, ny)
                             || isTileExplored(*tactics, nx, ny);

                int stepCost = -1;
                bool isDiggableTile = false;
                if (!known) {
                    // Under Fog of War, unknown tiles are treated uniformly as unexplored earth
                    // except coordinates where an earlier dig path already collided with
                    // impenetrable rock (remembered honestly after bumping into it).
                    uint32_t packedRock = ((uint32_t) (uint16_t) ny << 16) | (uint16_t) nx;
                    bool knownBlocked = false;
                    if (tactics) {
                        for (uint32_t bc : tactics->blockedRockCoords) {
                            if (bc == packedRock) {
                                knownBlocked = true;
                                break;
                            }
                        }
                    }
                    stepCost = knownBlocked ? -1 : 2;
                } else {
                    dk2::MyMapElement *me = cp->world->v_getMapElem(nx, ny);
                    if (!me) continue;

                    uint16_t owner = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                    uint8_t terrIdx = me->arr6DA4A8_idx;
                    dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(terrIdx);
                    if (!td) continue;

                    bool diggable = isTileDiggableForPlayer(cp->world, myTag, nx, ny, w, h, true, canDigEnemyWall);
                    isDiggableTile = diggable;
                    bool ownWalkable = (owner == myTag && isTerrainWalkableFloor(td));
                    bool isLiquid = (terrIdx == kTerrainWater || terrIdx == kTerrainLava);
                    bool isEnemyOwner = (owner != 0 && owner != myTag && owner != dk2::g_neutralPlayerId
                                         && owner < 4096u && dk2::sceneObjectsPresent[owner]
                                         && cp->cplayer->fun_4BF390(owner) != 0);
                    bool neutralWalkable = (!isEnemyOwner && owner != myTag
                                            && isTerrainPassableOrBridgeable(td, terrIdx, canBridge));

                    if (ownWalkable) {
                        stepCost = 0;
                    } else if (diggable) {
                        bool touchesGoodOutpost = false;
                        if (avoidEarlyHeroBreach && dk2::g_goodPlayerId > 0) {
                            for (int gd = 0; gd < 4; ++gd) {
                                int gx = nx + kDirs[gd][0];
                                int gy = ny + kDirs[gd][1];
                                if (gx < 1 || gy < 1 || gx >= w - 1 || gy >= h - 1) continue;
                                if (strictFog && tactics
                                    && !isGridCellVisible(visGrid, visW, visH, gx, gy)
                                    && !isTileExplored(*tactics, gx, gy)) {
                                    continue;
                                }
                                dk2::MyMapElement *gme = cp->world->v_getMapElem(gx, gy);
                                if (gme && (uint16_t) (gme->_playerIdFFF & 0x0FFFu) == dk2::g_goodPlayerId) {
                                    touchesGoodOutpost = true;
                                    break;
                                }
                            }
                        }
                        if (touchesGoodOutpost) {
                            if (firstHeroGuardX < 0) {
                                firstHeroGuardX = nx;
                                firstHeroGuardY = ny;
                            }
                            stepCost = -1;
                        } else if (isEnemyOwner && terrIdx == kTerrainReinforcedWall) {
                            // v29.0 A16-99: Enemy ReinforcedWall is diggable by Imps (0 mana!), weighted higher (10)
                            // so Imps prefer any nearby dirt flank, but breach straight through when perimeter is sealed!
                            stepCost = hasTileDigTask(cp->cplayer, nx, ny) ? 2 : 10;
                        } else if (owner == myTag && terrIdx == kTerrainReinforcedWall) {
                            stepCost = hasTileDigTask(cp->cplayer, nx, ny) ? 1 : 4;
                            if (isProtectedChokeWall(tactics, nx, ny)) stepCost += 10;
                        } else {
                            stepCost = hasTileDigTask(cp->cplayer, nx, ny) ? 1 : 2;
                        }
                        if (avoidHostileBreach) {
                            for (int bd = 0; bd < 4; ++bd) {
                                int bx = nx + kDirs[bd][0];
                                int by = ny + kDirs[bd][1];
                                if (bx < 0 || by < 0 || bx >= w || by >= h) continue;
                                if (strictFog && tactics
                                    && !isGridCellVisible(visGrid, visW, visH, bx, by)
                                    && !isTileExplored(*tactics, bx, by)) {
                                    continue;
                                }
                                dk2::MyMapElement *bme = cp->world->v_getMapElem(bx, by);
                                if (!bme) continue;
                                uint16_t bOwner = (uint16_t) (bme->_playerIdFFF & 0x0FFFu);
                                if (bOwner != 0 && bOwner != myTag && bOwner != dk2::g_neutralPlayerId
                                    && bOwner < 4096u && dk2::sceneObjectsPresent[bOwner]
                                    && cp->cplayer->fun_4BF390(bOwner) != 0) {
                                    stepCost += 12;
                                    break;
                                }
                            }
                        }
                    } else if (neutralWalkable) {
                        stepCost = isLiquid ? 3 : 1;
                    }
                }
                if (stepCost < 0) continue;
                // v29.0 A7-9 + A11-6: Bend (+2) and parallel beside_own_floor (+3) penalties STRICTLY on diggable tiles!
                if (stepCost > 0) {
                    if (prevDigIdx >= 0 && (kDirs[d][0] != prevDx || kDirs[d][1] != prevDy)) {
                        stepCost += 2;
                    }
                    if (isDiggableTile && (nx != targetX || ny != targetY) && known) {
                        int adjOwnFloor = 0;
                        for (int od = 0; od < 4; ++od) {
                            int ox = nx + kDirs[od][0], oy = ny + kDirs[od][1];
                            if (ox == cx && oy == cy) continue;
                            if (ox < 1 || oy < 1 || ox >= w - 1 || oy >= h - 1) continue;
                            dk2::MyMapElement *ome = cp->world->v_getMapElem(ox, oy);
                            if (ome && (uint16_t) (ome->_playerIdFFF & 0x0FFFu) == myTag) {
                                dk2::MyTerrainDataObj *otd = cp->world->v_f70_508DD0_getTerrainDataObj(ome->arr6DA4A8_idx);
                                if (isTerrainWalkableFloor(otd)) ++adjOwnFloor;
                            }
                        }
                        if (adjOwnFloor >= 2) stepCost += 3;
                    }
                    if (stepCost > 31) stepCost = 31;
                }

                int16_t nextDist = (int16_t) (curDist + stepCost);
                if (nextDist < 220 && (dist[nIdx] < 0 || nextDist < dist[nIdx])) {
                    dist[nIdx] = nextDist;
                    parent[nIdx] = curIdx;
                    digBuckets[nextDist & 31].push_back(nIdx);
                    ++digBucketCount;

                    int dx = targetX - nx;
                    int dy = targetY - ny;
                    int dSq = dx * dx + dy * dy;
                    if (dSq < bestReachedDistSq) {
                        bestReachedDistSq = dSq;
                        bestReachedIdx = nIdx;
                    }
                }
            }
        }

        if (firstHeroGuardX >= 0 && tactics
            && (tactics->lastHeroPocketGuardLogTick == 0u || digTick < tactics->lastHeroPocketGuardLogTick
                || (digTick - tactics->lastHeroPocketGuardLogTick) >= 300u)) {
            tactics->lastHeroPocketGuardLogTick = digTick;
            aiLog("[smart_ai] dig-corridor: player=%d tick=%u guarded HeroPocket wall at (%d,%d) toward (%d,%d) [N1-heropocket-guard]",
                  (int) myTag, digTick, firstHeroGuardX, firstHeroGuardY, targetX, targetY);
        }

        int origFrontierDistSq = outBestFrontierDistSq;
        if (bestReachedIdx < 0 || bestReachedDistSq >= origFrontierDistSq) {
            return 0;
        }

        std::vector<int> path;
        for (int p = bestReachedIdx; p >= 0 && path.size() < 256; p = parent[p]) {
            path.push_back(p);
        }
        std::reverse(path.begin(), path.end());

        // v31.0 Wave N1-1 (Progress & Reachability Gate): Pre-collect taggable prefix tiles along path[] BEFORE
        // dispatching GameAction(40). Reject if (a) start tile exceeds maxDeviationFromGoal, OR (b) path broke on
        // a hard barrier (rock/unbridged liquid/hostile floor) without making net progress vs origFrontierDistSq!
        // Legitimate L-shaped rock detours where Dijkstra routed cleanly around rock (hitHardBarrier==false) pass!
        int tagCap = std::min(32, std::max(0, maxNewTiles));
        int candTagX[32] = {};
        int candTagY[32] = {};
        int candTagCount = 0;
        bool hitHardBarrier = false;
        int bestPrefixDistSq = origFrontierDistSq;
        for (int idx : path) {
            if (candTagCount >= tagCap) break;
            int px = idx % w;
            int py = idx / w;
            dk2::MyMapElement *pme = cp->world->v_getMapElem(px, py);
            dk2::MyTerrainDataObj *ptd = pme ? cp->world->v_f70_508DD0_getTerrainDataObj(pme->arr6DA4A8_idx) : nullptr;
            bool diggable = isTileDiggableForPlayer(cp->world, myTag, px, py, w, h, true, canDigEnemyWall);
            if (!diggable) {
                // Stop if path hits non-diggable solid rock/wall, unbridged Water/Lava, OR hostile Keeper
                // floor so we NEVER jump across impenetrable rock, lava/water, or enemy territory and tag
                // physically unreachable earth tiles behind it!
                if (ptd && isTerrainSolid(ptd)) {
                    if (tactics) {
                        uint32_t packedRock = ((uint32_t) (uint16_t) py << 16) | (uint16_t) px;
                        bool exists = false;
                        for (uint32_t bc : tactics->blockedRockCoords) {
                            if (bc == packedRock) {
                                exists = true;
                                break;
                            }
                        }
                        if (!exists) {
                            tactics->blockedRockCoords[tactics->blockedRockNext & 31u] = packedRock;
                            ++tactics->blockedRockNext;
                        }
                    }
                    hitHardBarrier = true;
                    break;
                }
                if (!pme || !isImpWalkableFloorOrBridge(cp->world, pme)) {
                    hitHardBarrier = true;
                    break;
                }
                uint16_t pOwner = (uint16_t) (pme->_playerIdFFF & 0x0FFFu);
                if (pOwner != 0u && pOwner != myTag && pOwner != dk2::g_neutralPlayerId
                    && isHostileKeeperId(cp, pOwner)) {
                    hitHardBarrier = true;
                    break;
                }
                int dSqStep = (px - targetX) * (px - targetX) + (py - targetY) * (py - targetY);
                if (dSqStep < bestPrefixDistSq) bestPrefixDistSq = dSqStep;
                continue;
            }
            if (hasTileDigTask(cp->cplayer, px, py)) {
                int dSqStep = (px - targetX) * (px - targetX) + (py - targetY) * (py - targetY);
                if (dSqStep < bestPrefixDistSq) bestPrefixDistSq = dSqStep;
                continue;
            }
            if (cp->cplayer->taskStack->numberOfFreeTasks <= 20 + candTagCount) break;

            // Temporary macro-test peace truce (flame:ai:peace-truce-ticks): stop corridor digs before
            // crossing onto another Keeper's half of the map or approaching any hostile Keeper tiles!
            if (isPeaceTruceActive(cp->world->getGameTick())) {
                dk2::Pos2us *ownH = cp->cplayer->getDungeonHeartPosition();
                bool crossesEnemyHalf = false;
                if (ownH) {
                    int dOwnSq = (px - (int) ownH->x) * (px - (int) ownH->x)
                                 + (py - (int) ownH->y) * (py - (int) ownH->y);
                    int pGuardT = 0;
                    for (uint16_t pTagT = cp->world->playerList.allocatedList; pTagT != 0 && pGuardT < 32; ++pGuardT) {
                        dk2::CPlayer *op = (dk2::CPlayer *) getSceneObjectSafe(pTagT);
                        if (!op) break;
                        pTagT = op->nextIdx;
                        if (op->f0_tagId == myTag || !isHostileKeeperId(cp, op->f0_tagId)) continue;
                        if (op->f0_tagId == dk2::g_goodPlayerId || op->f0_tagId == dk2::g_neutralPlayerId) continue;
                        dk2::Pos2us *eh = op->getDungeonHeartPosition();
                        if (!eh || (eh->x == 0 && eh->y == 0)) continue;
                        int dEnSq = (px - (int) eh->x) * (px - (int) eh->x)
                                    + (py - (int) eh->y) * (py - (int) eh->y);
                        // Maintain a ~4-tile neutral buffer along the midpoint between Hearts
                        if (dOwnSq + 80 >= dEnSq) {
                            crossesEnemyHalf = true;
                            break;
                        }
                    }
                }
                if (!crossesEnemyHalf) {
                    for (int dyT = -4; dyT <= 4 && !crossesEnemyHalf; ++dyT) {
                        for (int dxT = -4; dxT <= 4; ++dxT) {
                            int nx = px + dxT, ny = py + dyT;
                            if (nx < 1 || ny < 1 || nx >= w - 1 || ny >= h - 1) continue;
                            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                            if (!nme) continue;
                            uint16_t ow = nme->_playerIdFFF & 0x0FFFu;
                            if (ow != 0u && ow != myTag && ow != dk2::g_goodPlayerId && ow != dk2::g_neutralPlayerId
                                && isHostileKeeperId(cp, ow)) {
                                crossesEnemyHalf = true;
                                break;
                            }
                        }
                    }
                }
                if (crossesEnemyHalf) {
                    hitHardBarrier = true;
                    break;
                }
            }

            // v27.0 Live-Spectator Fix: Skip tagging useless dead-end dirt pockets boxed in on >=3 sides
            // by explored ImpenetrableRock (strictly fair — ignores fogged rock, never leaves dead rock tags!).
            {
                bool isValuable = (pme && (pme->arr6DA4A8_idx == kTerrainGold || pme->arr6DA4A8_idx == kTerrainGems));
                if (!isValuable) {
                    int rockSides = 0;
                    constexpr int kRD[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                    for (int d = 0; d < 4; ++d) {
                        int nx = px + kRD[d][0], ny = py + kRD[d][1];
                        if (nx < 1 || ny < 1 || nx >= w - 1 || ny >= h - 1) {
                            ++rockSides;
                        } else if (!tactics || isTileExplored(*tactics, nx, ny)) {
                            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                            if (nme && nme->arr6DA4A8_idx == kTerrainImpenetrableRock) ++rockSides;
                        }
                    }
                    if (rockSides >= 3) {
                        hitHardBarrier = true;
                        break;
                    }
                }
            }

            candTagX[candTagCount] = px;
            candTagY[candTagCount] = py;
            ++candTagCount;
            int dSqStep = (px - targetX) * (px - targetX) + (py - targetY) * (py - targetY);
            if (dSqStep < bestPrefixDistSq) bestPrefixDistSq = dSqStep;
        }

        if (candTagCount == 0) {
            return 0;
        }
        int firstStartDistSq = (candTagX[0] - targetX) * (candTagX[0] - targetX)
                               + (candTagY[0] - targetY) * (candTagY[0] - targetY);
        bool devRejected = (maxDeviationFromGoal > 0
                            && firstStartDistSq > maxDeviationFromGoal * maxDeviationFromGoal);
        bool barrierNoProgress = (hitHardBarrier && bestPrefixDistSq >= origFrontierDistSq);
        if (devRejected || barrierNoProgress) {
            if (tactics && (tactics->lastProgressRejectLogTick == 0u || digTick < tactics->lastProgressRejectLogTick
                            || (digTick - tactics->lastProgressRejectLogTick) >= 300u)) {
                tactics->lastProgressRejectLogTick = digTick;
                aiLog("[smart_ai] dig-corridor: player=%d tick=%u rejected non-progress dig at (%d,%d) -> (%d,%d) "
                      "reason=%s prefixSq=%d frontierSq=%d [N1-progress-reject]",
                      (int) myTag, digTick, candTagX[0], candTagY[0], targetX, targetY,
                      devRejected ? "max-deviation" : "barrier-no-progress",
                      bestPrefixDistSq, origFrontierDistSq);
            }
            return 0;
        }
        outBestFrontierDistSq = bestReachedDistSq;

        int newlyTagged = 0;
        int enemyWallTagged = 0;
        int firstEnWallX = -1, firstEnWallY = -1;
        for (int ci = 0; ci < candTagCount; ++ci) {
            int px = candTagX[ci];
            int py = candTagY[ci];
            dk2::MyMapElement *pme = cp->world->v_getMapElem(px, py);
            uint32_t packed = ((uint32_t) (uint16_t) py << 16) | (uint16_t) px;
            dk2::GameAction act{};
            act.data1 = packed;
            act.data2 = packed;
            act.data3 = 0;
            act.actionKind = 40;
            act.playerTagId = myTag;
            if (cp->world->callActionHandler(&act) != 0) {
                if (outStartX < 0) {
                    outStartX = px;
                    outStartY = py;
                }
                if (pme && pme->arr6DA4A8_idx == kTerrainReinforcedWall) {
                    uint16_t ewOwn = (uint16_t) (pme->_playerIdFFF & 0x0FFFu);
                    if (ewOwn != 0u && ewOwn != myTag && ewOwn != dk2::g_neutralPlayerId) {
                        if (firstEnWallX < 0) { firstEnWallX = px; firstEnWallY = py; }
                        ++enemyWallTagged;
                    }
                }
                ++newlyTagged;
            } else {
                break;
            }
        }
        if (enemyWallTagged > 0) {
            aiLog("[smart_ai] enemy-wall-breach-dig: player=%d tick=%u tagged %d enemy ReinforcedWall tile(s) first=(%d,%d) -> target=(%d,%d)",
                  (int) myTag, cp->world->getGameTick(), enemyWallTagged, firstEnWallX, firstEnWallY, targetX, targetY);
        }

        return newlyTagged;
    }

    // v28.0 Phase F11 (#63): Lightweight 4-way orthogonal orphan dig collector.
    // Any queued dig/gold task (taskList[1] / taskList[2]) unreachable by a 4-way chain from real
    // reachable floor/bridges (strictly honoring strict-fog on neutral floor & skipping locked hostile doors)
    // is physically undiggable by Imps and immediately untagged via MP-safe GameAction(41)!
    int pruneOrphanedDigTasks(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                              bool isBackground, const std::vector<uint32_t> *excludePackedTasks) {
        if (!cp || !cp->cplayer || !cp->world || !cp->cplayer->taskStack) return 0;
        dk2::MyTaskStack *ts = cp->cplayer->taskStack;
        // O(1) fast exit when no dig/gold tasks are queued!
        if (ts->numberInTaskList[1] == 0u && ts->numberInTaskList[2] == 0u) return 0;
        if (isBackground) {
            if (tactics.lastOrphanDigPruneTick != 0u && tick >= tactics.lastOrphanDigPruneTick
                && (tick - tactics.lastOrphanDigPruneTick) < 180u) {
                return 0;
            }
            // Do not disturb vanilla Task 1 room dig layout while it is actively placing tiles!
            if (getTask(cp) == 1 && cp->taskTimeCounter < 60) return 0;
            tactics.lastOrphanDigPruneTick = tick;
        }
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if (w <= 4 || h <= 4 || w > 512 || h > 512) return 0;
        uint16_t myTag = cp->cplayer->f0_tagId;

        struct TaskTile { uint16_t x; uint16_t y; };
        std::vector<TaskTile> tasks;
        tasks.reserve((size_t) ts->numberInTaskList[1] + (size_t) ts->numberInTaskList[2]);
        std::vector<uint8_t> isTask((size_t) (w * h), 0u);
        for (uint32_t listIdx = 1u; listIdx <= 2u; ++listIdx) {
            if (ts->numberInTaskList[listIdx] == 0u) continue;
            dk2::MyTask task{};
            if (ts->getTaskByListHeadIdx(listIdx, (char *) &task)) {
                for (int guard = 0; guard < 256; ++guard) {
                    int tx = (int) task.positionX;
                    int ty = (int) task.positionY;
                    if (tx >= 1 && ty >= 1 && tx < w - 1 && ty < h - 1) {
                        bool excluded = false;
                        if (excludePackedTasks && !excludePackedTasks->empty()) {
                            uint32_t pk = ((uint32_t) task.positionY << 16) | (uint32_t) task.positionX;
                            for (uint32_t exPk : *excludePackedTasks) {
                                if (exPk == pk) { excluded = true; break; }
                            }
                        }
                        if (!excluded) {
                            size_t idx = (size_t) ty * (size_t) w + (size_t) tx;
                            if (isTask[idx] == 0u) {
                                isTask[idx] = 1u;
                                tasks.push_back({task.positionX, task.positionY});
                            }
                        }
                    }
                    if (!ts->getTaskByIdx(task.id, &task)) break;
                }
            }
        }
        if (tasks.empty()) return 0;

        int visW = 0, visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);
        const std::vector<uint8_t> *heartConn = getHeartConnectedGrid(cp, true);
        std::vector<uint8_t> &reached = tactics.bfsMarkScratch;
        reached.assign((size_t) (w * h), 0u);
        std::vector<int> &q = tactics.bfsQueueScratch;
        q.clear();
        size_t qHead = 0;

        // Seed 1: Heart-connected non-hostile walkable floor / built bridges
        if (heartConn && heartConn->size() == (size_t) (w * h)) {
            for (int y = 1; y < h - 1; ++y) {
                for (int x = 1; x < w - 1; ++x) {
                    size_t idx = (size_t) y * (size_t) w + (size_t) x;
                    if ((*heartConn)[idx] == 0u) continue;
                    dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                    if (!me) continue;
                    uint16_t ow = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                    if (ow != 0u && ow != myTag && ow != dk2::g_neutralPlayerId && isHostileKeeperId(cp, ow)) continue;
                    if (!isImpWalkableFloorOrBridge(cp->world, me)) continue;
                    reached[idx] = 1u;
                    q.push_back((int) idx);
                }
            }
        }
        // Seed 2: Any living Imp's current tile (handles Imps dropped onto an explored island!)
        for (dk2::CCreature *ic : safeOwnedCreatures(cp->cplayer)) {
            if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || isUnconsciousBody(ic)) continue;
            int ix = (int) (ic->f16_pos.x >> 12);
            int iy = (int) (ic->f16_pos.y >> 12);
            if (ix < 1 || iy < 1 || ix >= w - 1 || iy >= h - 1) continue;
            size_t idx = (size_t) iy * (size_t) w + (size_t) ix;
            if (reached[idx] == 0u) {
                reached[idx] = 1u;
                q.push_back((int) idx);
            }
        }
        if (q.empty()) return 0;

        static const int kOD4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        while (qHead < q.size()) {
            int cur = q[qHead++];
            int cx = cur % w;
            int cy = cur / w;
            for (int d = 0; d < 4; ++d) {
                int nx = cx + kOD4[d][0];
                int ny = cy + kOD4[d][1];
                if (nx < 1 || ny < 1 || nx >= w - 1 || ny >= h - 1) continue;
                size_t nIdx = (size_t) ny * (size_t) w + (size_t) nx;
                if (reached[nIdx] != 0u) continue;
                if (isTask[nIdx] != 0u) {
                    // Note: Indestructible Gems (kTerrainGems) can be mined from adjacent floor,
                    // but Imps can NEVER walk THROUGH a Gem tile to reach earth behind it!
                    reached[nIdx] = 1u;
                    dk2::MyMapElement *tme = cp->world->v_getMapElem(nx, ny);
                    if (!tme || tme->arr6DA4A8_idx != kTerrainGems) {
                        q.push_back((int) nIdx);
                    }
                    continue;
                }
                dk2::MyMapElement *me = cp->world->v_getMapElem(nx, ny);
                if (!me) continue;
                uint16_t ow = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                if (ow != 0u && ow != myTag && ow != dk2::g_neutralPlayerId && isHostileKeeperId(cp, ow)) continue;
                if (ow != myTag && !isTileExplored(tactics, nx, ny) && !isGridCellVisible(visGrid, visW, visH, nx, ny)) {
                    continue;
                }
                if (isImpWalkableFloorOrBridge(cp->world, me)) {
                    reached[nIdx] = 1u;
                    q.push_back((int) nIdx);
                }
            }
        }

        int pruned = 0;
        for (const TaskTile &tt : tasks) {
            size_t idx = (size_t) tt.y * (size_t) w + (size_t) tt.x;
            if (reached[idx] != 0u) continue;
            uint32_t packed = ((uint32_t) tt.y << 16) | (uint32_t) tt.x;
            dk2::GameAction act{};
            act.data1 = packed;
            act.data2 = packed;
            act.data3 = 0;
            act.actionKind = 41;
            act.playerTagId = myTag;
            if (cp->world->callActionHandler(&act) != 0) {
                ++pruned;
            }
        }
        if (pruned > 0) {
            tactics.staleDigTasksCleared += pruned;
            aiLog("[smart_ai] orphan-dig-prune: player=%d tick=%u cleared %d unreachable dig/gold task(s) (bg=%d)",
                  (int) myTag, tick, pruned, (int) isBackground);
        }
        return pruned;
    }


    int collectStrictFogSectorTargets(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                      int maxOut, StrictFogTarget *outTargets) {
        if (!cp || !cp->world || !cp->cplayer || !outTargets || maxOut <= 0) return 0;
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart) return 0;

        int visW = 0;
        int visH = 0;
        (void) getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);
        if (visW <= 6 || visH <= 6) return 0;

        bool canBridge = playerCanBuildBridge(cp->cplayer);
        uint32_t tick = cp->world ? cp->world->getGameTick() : 0u;
        // v26.0 + v27.0 Live-Spectator Fix: Scale X and Y prospecting steps independently from visW / visH
        // so rectangular maps (e.g. 96x32 Bottleneck!) cleanly explore uncontested top & bottom gold flanks
        // on our own half of the map instead of clamping straight into border rock!
        int baseStepX = (tick < 1500u) ? std::clamp(visW / 5, 10, 16) : std::clamp(visW / 4, 14, 26);
        int baseStepY = (tick < 1500u) ? std::clamp(visH / 5, 6, 14) : std::clamp(visH / 4, 8, 22);
        const int ringDistsX[4] = {
            baseStepX,
            std::min(visW - 4, baseStepX * 2),
            std::min(visW - 4, baseStepX * 3),
            std::max(baseStepX, visW - 4)
        };
        const int ringDistsY[4] = {
            baseStepY,
            std::min(visH - 4, baseStepY * 2),
            std::min(visH - 4, baseStepY * 3),
            std::max(baseStepY, visH - 4)
        };
        static const char *kRingNames[4] = {"SectorR1", "SectorR2", "SectorR3", "SectorR4"};
        static const int kSec[8][2] = {
            {1, 0}, {1, 1}, {0, 1}, {-1, 1},
            {-1, 0}, {-1, -1}, {0, -1}, {1, -1}
        };

        int baseSec = tactics.fairSightSectorIdx & 7;
        tactics.fairSightSectorIdx = (baseSec + 1) & 7;
        // v26.0 Wave 4G (#49): Force near ring (r=10..16) FIRST during opening while goldMined == 0
        // (fixes Furnace P4 & CrownGambit P5 jumping straight to SectorR3 40 tiles away!).
        int startRing = (tick < 1500u && cp->cplayer->statictics.goldMined == 0)
                        ? 0 : (tactics.strictScoutRing & 3);
        int count = 0;

        auto isDupTarget = [&](int tx, int ty, int minSep) {
            for (int i = 0; i < count; ++i) {
                if (std::max(std::abs(outTargets[i].x - tx), std::abs(outTargets[i].y - ty)) <= minSep) {
                    return true;
                }
            }
            return false;
        };

        for (int rOff = 0; rOff < 4 && count == 0; ++rOff) {
            int ringIdx = (startRing + rOff) & 3;
            int stepDistX = ringDistsX[ringIdx];
            int stepDistY = ringDistsY[ringIdx];
            for (int si = 0; si < 8 && count < maxOut; ++si) {
                int sec = (baseSec + si * 3) & 7;
                if (tactics.scoutSectorCooldownUntil[sec] > tick) continue;
                int sx = std::clamp((int) heart->x + kSec[sec][0] * stepDistX, 2, std::max(3, visW - 3));
                int sy = std::clamp((int) heart->y + kSec[sec][1] * stepDistY, 2, std::max(3, visH - 3));
                if (std::max(std::abs(sx - (int) heart->x), std::abs(sy - (int) heart->y)) < 4) continue;
                if (isPeaceTruceActive(tick)) {
                    int dOwnSq = (sx - (int) heart->x) * (sx - (int) heart->x)
                                 + (sy - (int) heart->y) * (sy - (int) heart->y);
                    bool onEnemyHalf = false;
                    int pGuardS = 0;
                    for (uint16_t pTagS = cp->world->playerList.allocatedList; pTagS != 0 && pGuardS < 32; ++pGuardS) {
                        dk2::CPlayer *op = (dk2::CPlayer *) getSceneObjectSafe(pTagS);
                        if (!op) break;
                        pTagS = op->nextIdx;
                        if (op->f0_tagId == cp->cplayer->f0_tagId || !isHostileKeeperId(cp, op->f0_tagId)) continue;
                        if (op->f0_tagId == dk2::g_goodPlayerId || op->f0_tagId == dk2::g_neutralPlayerId) continue;
                        dk2::Pos2us *eh = op->getDungeonHeartPosition();
                        if (!eh || (eh->x == 0 && eh->y == 0)) continue;
                        int dEnSq = (sx - (int) eh->x) * (sx - (int) eh->x)
                                    + (sy - (int) eh->y) * (sy - (int) eh->y);
                        if (dOwnSq + 80 >= dEnSq) {
                            onEnemyHalf = true;
                            break;
                        }
                    }
                    if (onEnemyHalf) continue;
                }
                if (isTileExplored(tactics, sx, sy)) continue;
                if (!canBridge && hasExploredBarrier(cp->world, &tactics, (int) heart->x, (int) heart->y, sx, sy)) {
                    continue;
                }
                if (isDupTarget(sx, sy, 4)) continue;
                outTargets[count].x = sx;
                outTargets[count].y = sy;
                outTargets[count].kindName = kRingNames[ringIdx];
                outTargets[count].sectorIdx = sec;
                ++count;
            }
            if (count > 0) {
                tactics.strictScoutRing = (uint8_t) ringIdx;
                return count;
            }
        }

        // Fallback: scan exploredGrid for unexplored frontier tiles adjacent to explored territory,
        // favoring deeper map interior directions without reading fogged terrain.
        struct FrontierCand {
            int x = 0;
            int y = 0;
            int score = INT32_MIN;
        };
        FrontierCand fCands[16];
        int fCount = 0;
        int midX = visW / 2;
        int midY = visH / 2;

        for (int y = 3; y < visH - 3; y += 2) {
            for (int x = 3; x < visW - 3; x += 2) {
                if (isTileExplored(tactics, x, y)) continue;
                bool nearExplored = false;
                for (int ny = std::max(0, y - 3); ny <= std::min(visH - 1, y + 3) && !nearExplored; ny += 3) {
                    for (int nx = std::max(0, x - 3); nx <= std::min(visW - 1, x + 3); nx += 3) {
                        if (isTileExplored(tactics, nx, ny)) {
                            nearExplored = true;
                            break;
                        }
                    }
                }
                if (!nearExplored) continue;
                if (!canBridge && hasExploredBarrier(cp->world, &tactics, (int) heart->x, (int) heart->y, x, y)) {
                    continue;
                }
                int heartCheb = std::max(std::abs(x - (int) heart->x), std::abs(y - (int) heart->y));
                int midDist = std::abs(x - midX) + std::abs(y - midY);
                int score = heartCheb * 8 - midDist * 4;

                int ins = std::min(fCount, 15);
                while (ins > 0 && score > fCands[ins - 1].score) {
                    if (ins < 16) fCands[ins] = fCands[ins - 1];
                    --ins;
                }
                if (fCount < 16 || ins < 15) {
                    fCands[ins] = {x, y, score};
                    if (fCount < 16) ++fCount;
                }
            }
        }

        for (int i = 0; i < fCount && count < maxOut; ++i) {
            if (isDupTarget(fCands[i].x, fCands[i].y, 8)) continue;
            outTargets[count].x = fCands[i].x;
            outTargets[count].y = fCands[i].y;
            outTargets[count].kindName = "Frontier";
            ++count;
        }
        return count;
    }

    bool tryDispatchProspectDig(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!cp || !cp->world || !cp->cplayer) return false;
        if (tactics.gemMiningPaused) return false;
        if (tactics.goldProspectAttempted && tick >= tactics.lastGoldProspectTick
            && (int32_t) (tick - tactics.lastGoldProspectTick) < 180) {
            return false;
        }
        tactics.goldProspectAttempted = true;
        tactics.lastGoldProspectTick = tick;

        if (!cp->cplayer->taskStack || cp->cplayer->taskStack->numberOfFreeTasks <= 20) {
            return false;
        }

        runStaticMapBriefing(cp, tactics);
        int pVisW = 0;
        int pVisH = 0;
        (void) getFairVisibilityGrid(cp, tactics, 3, 5, pVisW, pVisH);

        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if (w <= 4 || h <= 4) return false;

        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart) return false;

        uint16_t myTag = cp->cplayer->f0_tagId;
        int ownedPortalsProspect = 0;
        {
            uint16_t prt = cp->cplayer->roomList;
            for (int pg = 0; pg < 128 && isValidRoomTag(prt); ++pg) {
                dk2::CRoom *prm = (dk2::CRoom *) dk2::sceneObjects[prt];
                if (!prm) break;
                if (!prm->destroyed && !prm->beingDeleted && prm->typeId == CRoom_typeId_Entrance) {
                    ++ownedPortalsProspect;
                }
                if (prm->playerRoomListNodeY == prt) break;
                prt = prm->playerRoomListNodeY;
            }
        }
        const auto &activeObjProsp = evaluateBestMapObjective(cp, tactics, tick);

        bool digLogi = patch::smart_ai::smartDigLogistics();
        if (digLogi && !g_aiState.digLogisticsInitLogged) {
            g_aiState.digLogisticsInitLogged = true;
            aiLog("[smart_ai] smart-dig-logistics enabled: breach-aware BFS, gold/mana/neutral POI valuation, stall-switch & hungry loose-gold pickup");
        }

        int maxMana = std::max(1, cp->cplayer->maxMana);
        int manaPct = std::clamp((int) ((int64_t) cp->cplayer->mana * 100 / maxMana), 0, 100);
        int netMana = cp->cplayer->fun_4C1770();
        bool needManaPoi = (manaPct < 75 || netMana < 35);
        bool allowNeutralPoi = (tactics.macroPhase != PlayerTactics::MacroPhase::Opening && !tactics.paydayTight);
        bool hasStalledTarget = digLogi && tactics.lastDigTargetX >= 0 && tactics.lastDigTargetY >= 0
                                && (tactics.outcome.consecutiveDigStalls >= 2 || tactics.digTargetStallCount >= 2);

        struct GuidedCand {
            size_t idx = 0;
            int score = INT32_MIN;
        };
        GuidedCand cands[16];
        int candCount = 0;

        for (size_t i = 0; i < tactics.briefingPois.size(); ++i) {
            PlayerTactics::StaticPoi &poi = tactics.briefingPois[i];
            if (poi.scouted || isPoiOnCooldown(poi, tick)) continue;
            int goldTiles = 6;
            if (poi.kind == 4u) {
                if (!patch::smart_ai::fairVisionGold() || isTileExplored(tactics, (int) poi.x, (int) poi.y)) {
                    goldTiles = countGoldTilesNear(cp->world, (int) poi.x, (int) poi.y, 3,
                                                   patch::smart_ai::fairVisionGold() ? &tactics : nullptr);
                    if (goldTiles <= 0) {
                        poi.scouted = true;
                        continue;
                    }
                }
            } else if (poi.kind == PlayerTactics::StaticPoi::kPortal
                       && (ownedPortalsProspect == 0 || (ownedPortalsProspect == 1 && poi.ownHalf && tick >= 1200u))) {
                // v31.0 Wave N2-3: Allow safe own-half 2nd Portal in tryDispatchProspectDig after opening core rooms!
            } else if (digLogi && poi.kind == PlayerTactics::StaticPoi::kManaVault && needManaPoi) {
                // Neutral Mana Vault eligible when mana reserves or regen are below comfort floor.
            } else if (digLogi && poi.kind == PlayerTactics::StaticPoi::kNeutralRoom && allowNeutralPoi) {
                // Neutral room capture eligible outside Opening when Payday is comfortable.
            } else {
                continue;
            }

            int dx = (int) poi.x - (int) heart->x;
            int dy = (int) poi.y - (int) heart->y;
            int distSq = dx * dx + dy * dy;
            bool barrier = hasExploredBarrier(cp->world, &tactics, (int) heart->x, (int) heart->y,
                                              (int) poi.x, (int) poi.y);
            if (poi.kind != 1u && barrier && !playerCanBuildBridge(cp->cplayer)) {
                continue;
            }
            int weight = 4000;
            if (digLogi) {
                if (poi.kind == 1u) {
                    weight = (ownedPortalsProspect == 0) ? 5200 : 4400;
                } else if (poi.kind == 4u) {
                    weight = 3500 + std::min(12, goldTiles) * 350 + (cp->cplayer->money < 1200 ? 1500 : 0);
                } else if (poi.kind == 3u) {
                    weight = 3800 + (manaPct < 45 ? 1200 : 0);
                } else if (poi.kind == 2u) {
                    weight = 3200;
                }
            } else {
                weight = (poi.kind == 1u) ? 5000 : 4000;
                if (poi.kind == 4u && cp->cplayer->money < 600) {
                    weight = 6000;
                }
            }
            if (activeObjProsp.horizon != 0u && poi.failCount == 0u
                && std::abs((int) poi.x - (int) activeObjProsp.x) <= 3
                && std::abs((int) poi.y - (int) activeObjProsp.y) <= 3) {
                weight += 350;
            }
            int stallPenalty = (hasStalledTarget
                                && std::abs((int) poi.x - tactics.lastDigTargetX) <= 2
                                && std::abs((int) poi.y - tactics.lastDigTargetY) <= 2)
                               ? 8000 : 0;
            int score = weight - distSq - (int) poi.failCount * 400 - (barrier ? 10000 : 0) - stallPenalty;

            int ins = std::min(candCount, 15);
            while (ins > 0 && score > cands[ins - 1].score) {
                if (ins < 16) cands[ins] = cands[ins - 1];
                --ins;
            }
            if (candCount < 16 || ins < 15) {
                cands[ins].idx = i;
                cands[ins].score = score;
                if (candCount < 16) ++candCount;
            }
        }

        for (int ci = 0; ci < candCount && ci < 4; ++ci) {
            PlayerTactics::StaticPoi &poi = tactics.briefingPois[cands[ci].idx];
            int startX = -1;
            int startY = -1;
            int frontierDistSq = INT32_MAX;
            int tagged = dispatchDigCorridorToward(cp, (int) poi.x, (int) poi.y, 4,
                                                   startX, startY, frontierDistSq);
            uint16_t clampedDist = (uint16_t) std::min(frontierDistSq, 0xFFFE);
            if (tagged > 0) {
                bool progressed = (poi.lastBestDistSq == 0xFFFFu || clampedDist < poi.lastBestDistSq);
                if (startX == (int) tactics.lastProspectX && startY == (int) tactics.lastProspectY
                    && !progressed) {
                    if (tactics.sameProspectStreak < 255) ++tactics.sameProspectStreak;
                    if (poi.failCount < 255) ++poi.failCount;
                    if (tactics.sameProspectStreak >= 2 || poi.failCount >= 2) {
                        poi.cooldownUntilTick = tick + computePoiBackoffTicks(poi.failCount);
                        tactics.sameProspectStreak = 0;
                        continue;
                    }
                } else {
                    poi.lastBestDistSq = std::min(poi.lastBestDistSq, clampedDist);
                    poi.failCount = 0;
                    tactics.sameProspectStreak =
                            (startX == (int) tactics.lastProspectX && startY == (int) tactics.lastProspectY)
                            ? (uint8_t) (tactics.sameProspectStreak + 1u)
                            : 1u;
                    tactics.lastProspectX = (uint16_t) startX;
                    tactics.lastProspectY = (uint16_t) startY;
                }

                ++tactics.outcome.digDispatchesWindow;
                const char *poiLabel = (poi.kind == 1u) ? "Portal"
                                       : (poi.kind == 3u) ? "ManaVault"
                                       : (poi.kind == 2u) ? "NeutralRoom"
                                       : "GoldHint";
                if ((int) poi.x == tactics.lastDigTargetX && (int) poi.y == tactics.lastDigTargetY) {
                    if (!progressed && digLogi && tactics.digTargetStallCount < 255) {
                        ++tactics.digTargetStallCount;
                    }
                } else {
                    if (hasStalledTarget && patch::smart_ai::aiTelemetrySnapshots()) {
                        char chosenBuf[64];
                        snprintf(chosenBuf, sizeof(chosenBuf), "%s(%u,%u)",
                                 poiLabel, (unsigned) poi.x, (unsigned) poi.y);
                        char altsBuf[64];
                        snprintf(altsBuf, sizeof(altsBuf), "PrevStalled(%d,%d)",
                                 tactics.lastDigTargetX, tactics.lastDigTargetY);
                        logAiDecision(cp, &tactics, tick, "dig", chosenBuf, altsBuf, "trajectory-switch-on-stall");
                    }
                    tactics.digTargetStallCount = 0;
                    tactics.lastDigTargetX = (int) poi.x;
                    tactics.lastDigTargetY = (int) poi.y;
                }

                if (shouldLogThrottled(tactics.fairGoldLogSet, tactics.lastFairGoldLogTick, tick, 300u)) {
                    aiLog("[smart_ai] fair-vision-gold: player=%d tick=%u guided-prospect %d tile(s) at (%d,%d) toward (%u,%u %s)",
                          (int) myTag, tick, tagged, startX, startY,
                          (unsigned) poi.x, (unsigned) poi.y, poiLabel);
                }
                return true;
            }

            if (poi.lastBestDistSq != 0xFFFFu && clampedDist >= poi.lastBestDistSq) {
                if (poi.failCount < 255) ++poi.failCount;
                if (poi.failCount >= 2) {
                    poi.cooldownUntilTick = tick + computePoiBackoffTicks(poi.failCount);
                }
            } else if (clampedDist < poi.lastBestDistSq) {
                poi.lastBestDistSq = clampedDist;
            }
        }

        bool deepFog = patch::smart_ai::strictFogDeepExploration() && !patch::smart_ai::fairStaticMapBriefing();
        int impCntDig = (int) cp->cplayer->GetNumberOfCreaturesOfType(1u);
        int impScaledDigCap = std::clamp(impCntDig * 2, 8, 22);
        int maxPendingDigTasks = (deepFog && (cp->cplayer->money < 1500 || tactics.paydayTight))
                                 ? std::max(14, impScaledDigCap) : impScaledDigCap;
        if (tick < 900u) maxPendingDigTasks = std::min(maxPendingDigTasks, 10);

        // v26.0 Wave 4E (#37): Enforce maxPendingDigTasks BEFORE continue-tunnel/center-prospect/deep-prospect!
        if (!tactics.impTasksStalled && cp->cplayer->taskStack->numberInTaskList[1] >= maxPendingDigTasks) {
            return false;
        }

        // Check whether Imps are ALREADY actively mining gold (taskList[2] > 0) OR a genuinely reachable,
        // non-blocked gold/gem deposit exists in cp->goldDeposits[0..3] (lava-safe: never locks out prospecting
        // if the only known vein sits across unbridged lava!).
        bool hasActiveOrReachableGold = (cp->cplayer->taskStack->numberInTaskList[2] > 0);
        if (!hasActiveOrReachableGold) {
            bool canBrChk = playerCanBuildBridge(cp->cplayer);
            dk2::Pos2us *depHeart = cp->cplayer->getDungeonHeartPosition();
            for (int di = 0; di < 4; ++di) {
                int dx = (int) cp->goldDeposits[di].x;
                int dy = (int) cp->goldDeposits[di].y;
                if (dx <= 1 || dy <= 1 || dx >= w - 1 || dy >= h - 1) continue;
                uint16_t pTag = (uint16_t) ((dy << 8) | (dx & 0xFF));
                if (wasTagOnCooldown(tactics.goldStallBlockedCoords, 12, pTag, tick, 600u)) continue;
                bool hasGoldNearAnchor = false;
                for (int gy = std::max(1, dy - 1); gy <= std::min(h - 2, dy + 1) && !hasGoldNearAnchor; ++gy) {
                    for (int gx = std::max(1, dx - 1); gx <= std::min(w - 2, dx + 1); ++gx) {
                        dk2::MyMapElement *dme = cp->world->v_getMapElem(gx, gy);
                        if (dme && (dme->arr6DA4A8_idx == kTerrainGold || dme->arr6DA4A8_idx == kTerrainGems)) {
                            hasGoldNearAnchor = true;
                            break;
                        }
                    }
                }
                if (!hasGoldNearAnchor) continue;
                if (depHeart && !canBrChk
                    && hasExploredBarrier(cp->world, &tactics, (int) depHeart->x, (int) depHeart->y, dx, dy)) {
                    continue;
                }
                hasActiveOrReachableGold = true;
                break;
            }
        }

        int prospectStepLen = (tick < 1500u) ? 6 : 10;
        if (candCount == 0 && deepFog && !hasActiveOrReachableGold) {
            // v24.3 Tunnel Commitment: keep digging the CURRENT tunnel target until it is actually
            // explored or blocked/stalled — instead of abandoning every tunnel after 8 tiles to start
            // a star-pattern of half-dug random tunnels!
            if (!hasStalledTarget && tactics.lastDigTargetX > 1 && tactics.lastDigTargetY > 1
                && !isTileExplored(tactics, tactics.lastDigTargetX, tactics.lastDigTargetY)
                && cp->cplayer->taskStack->numberOfFreeTasks > 20) {
                uint16_t packedPrev = (uint16_t) (((tactics.lastDigTargetX & 0xFF) << 8)
                                                  | (tactics.lastDigTargetY & 0xFF));
                if (!wasTagOnCooldown(tactics.failedProspectTargets, 8, packedPrev, tick, 1800u)) {
                    int startX = -1, startY = -1, frontierDistSq = INT32_MAX;
                    int tagged = dispatchDigCorridorToward(cp, tactics.lastDigTargetX, tactics.lastDigTargetY,
                                                           prospectStepLen, startX, startY, frontierDistSq);
                    if (tagged > 0) {
                        ++tactics.outcome.digDispatchesWindow;
                        tactics.lastProspectX = (uint16_t) startX;
                        tactics.lastProspectY = (uint16_t) startY;
                        if (shouldLogThrottled(tactics.fairGoldLogSet, tactics.lastFairGoldLogTick, tick, 300u)) {
                            aiLog("[smart_ai] fair-vision-gold: player=%d tick=%u continue-tunnel %d tile(s) at (%d,%d) toward (%d,%d)",
                                  (int) myTag, tick, tagged, startX, startY,
                                  tactics.lastDigTargetX, tactics.lastDigTargetY);
                        }
                        return true;
                    } else if (packedPrev != 0) {
                        recordTagCooldown(tactics.failedProspectTargets, 8, tactics.failedProspectNext,
                                          packedPrev, tick, true);
                    }
                }
            }
            // v16.2b + v26.0 Wave 4E (#37): On opening (t < 1500), scan the near ring around own Heart FIRST
            // before sending Imps 30 tiles to map center (fixes 3,600t 0-gold opening on Furnace!).
            int midX = w / 2;
            int midY = h / 2;
            if (tick >= 1500u && tactics.goldStallRecoveries <= 2 && !isTileExplored(tactics, midX, midY)
                && cp->cplayer->taskStack->numberOfFreeTasks > 20) {
                int startX = -1, startY = -1, frontierDistSq = INT32_MAX;
                int tagged = dispatchDigCorridorToward(cp, midX, midY, prospectStepLen, startX, startY, frontierDistSq);
                if (tagged > 0) {
                    ++tactics.outcome.digDispatchesWindow;
                    tactics.lastDigTargetX = midX;
                    tactics.lastDigTargetY = midY;
                    if (shouldLogThrottled(tactics.fairGoldLogSet, tactics.lastFairGoldLogTick, tick, 300u)) {
                        aiLog("[smart_ai] fair-vision-gold: player=%d tick=%u center-prospect %d tile(s) at (%d,%d) toward (%d,%d MapCenter)",
                              (int) myTag, tick, tagged, startX, startY, midX, midY);
                    }
                    return true;
                }
            }
            StrictFogTarget targets[4];
            int tCount = collectStrictFogSectorTargets(cp, tactics, 4, targets);
            for (int ti = 0; ti < tCount; ++ti) {
                if (cp->cplayer->taskStack->numberOfFreeTasks <= 20) break;
                // v19.9/v21.1: Skip recently stalled prospect targets (1800t cooldown) unconditionally
                // so ring rotation triggers even when tCount == 1 (kills 15-34x unreachable corner loops)!
                uint16_t packedTgt = (uint16_t) (((targets[ti].x & 0xFF) << 8) | (targets[ti].y & 0xFF));
                if (packedTgt != 0 && wasTagOnCooldown(tactics.failedProspectTargets, 8, packedTgt, tick, 1800u)) {
                    continue;
                }
                int startX = -1;
                int startY = -1;
                int frontierDistSq = INT32_MAX;
                int tagged = dispatchDigCorridorToward(cp, targets[ti].x, targets[ti].y, prospectStepLen,
                                                       startX, startY, frontierDistSq);
                if (tagged > 0) {
                    ++tactics.outcome.digDispatchesWindow;
                    tactics.lastProspectX = (uint16_t) startX;
                    tactics.lastProspectY = (uint16_t) startY;
                    tactics.lastDigTargetX = targets[ti].x;
                    tactics.lastDigTargetY = targets[ti].y;
                    if (shouldLogThrottled(tactics.fairGoldLogSet, tactics.lastFairGoldLogTick, tick, 300u)) {
                        aiLog("[smart_ai] fair-vision-gold: player=%d tick=%u deep-prospect %d tile(s) at (%d,%d) toward (%d,%d %s)",
                              (int) myTag, tick, tagged, startX, startY,
                              targets[ti].x, targets[ti].y, targets[ti].kindName);
                    }
                    return true;
                }
            }
            if (tCount > 0) {
                tactics.strictScoutRing = (uint8_t) ((tactics.strictScoutRing + 1u) & 3u);
            }
        }

        if (hasActiveOrReachableGold) return false;
        // v27.0 Live-Spectator Fix: When Veteran Map Knowledge (briefing) is ON, never dig random blind earth
        // tunnels once all known briefing POIs/gold seams are already reached or queued!
        if (patch::smart_ai::fairStaticMapBriefing()) return false;

        static const int kDirs[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
        bool canBridge = playerCanBuildBridge(cp->cplayer);
        int prospectLen = deepFog ? 6 : 4;
        int midX = w / 2;
        int midY = h / 2;
        for (int attempt = 0; attempt < 4; ++attempt) {
            int dir = (tactics.goldProspectDir + attempt) & 3;
            int dx = kDirs[dir][0];
            int dy = kDirs[dir][1];

            int bestX = -1;
            int bestY = -1;
            int bestScore = INT32_MIN;

            for (int y = 2; y < h - 2; ++y) {
                for (int x = 2; x < w - 2; ++x) {
                    dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                    if (!me || (me->_playerIdFFF & 0x0FFF) != myTag) continue;
                    dk2::MyTerrainDataObj *ownTd = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                    if (!isTerrainWalkableFloor(ownTd)) continue;

                    int nx = x + dx;
                    int ny = y + dy;
                    if (!isTileDiggableForPlayer(cp->world, myTag, nx, ny, w, h, true)) continue;
                    if (hasTileDigTask(cp->cplayer, nx, ny)) continue;
                    if (tactics.sameProspectStreak >= 2
                        && nx == (int) tactics.lastProspectX && ny == (int) tactics.lastProspectY) {
                        continue;
                    }

                    dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                    bool isOwnWall = (nme && (nme->_playerIdFFF & 0x0FFFu) == myTag
                                      && nme->arr6DA4A8_idx == kTerrainReinforcedWall);
                    int beyondX = nx + dx;
                    int beyondY = ny + dy;
                    if (isOwnWall) {
                        if (beyondX < 2 || beyondY < 2 || beyondX >= w - 2 || beyondY >= h - 2) continue;
                        dk2::MyMapElement *bme = cp->world->v_getMapElem(beyondX, beyondY);
                        if (!bme) continue;
                        if ((bme->_playerIdFFF & 0x0FFFu) == myTag) {
                            dk2::MyTerrainDataObj *btd = cp->world->v_f70_508DD0_getTerrainDataObj(bme->arr6DA4A8_idx);
                            if (isTerrainWalkableFloor(btd)) continue;  // never punch internal room partition
                        }
                        if (isTileExplored(tactics, beyondX, beyondY)) {
                            dk2::MyTerrainDataObj *btd = cp->world->v_f70_508DD0_getTerrainDataObj(bme->arr6DA4A8_idx);
                            if (bme->arr6DA4A8_idx == kTerrainGems
                                || (btd && (btd->_flags & 0x08) == 0
                                    && !isTerrainPassableOrBridgeable(btd, bme->arr6DA4A8_idx, canBridge))) {
                                continue;
                            }
                        }
                    }

                    int proj = (nx - (int) heart->x) * dx + (ny - (int) heart->y) * dy;
                    int score = proj * 4;
                    int lookDist = deepFog ? 4 : 2;
                    int lookX = std::clamp(nx + dx * lookDist, 0, std::max(0, w - 1));
                    int lookY = std::clamp(ny + dy * lookDist, 0, std::max(0, h - 1));
                    if (!isTileExplored(tactics, lookX, lookY)) score += deepFog ? 80 : 40;
                    if (deepFog) {
                        int midPull = (midX - nx) * dx + (midY - ny) * dy;
                        score += std::clamp(midPull, -24, 32);
                        int borderDist = std::min({nx, ny, w - 1 - nx, h - 1 - ny});
                        if (borderDist < 6) score -= 36;
                    }
                    if (isOwnWall) {
                        score -= isProtectedChokeWall(&tactics, nx, ny) ? 200 : 12;
                    }
                    if (score > bestScore) {
                        bestScore = score;
                        bestX = nx;
                        bestY = ny;
                    }
                }
            }

            if (bestX >= 0 && bestY >= 0) {
                tactics.goldProspectDir = (dir + 1) & 3;
                int tagged = 0;
                for (int step = 0; step < prospectLen; ++step) {
                    int tx = bestX + dx * step;
                    int ty = bestY + dy * step;
                    if (!isTileDiggableForPlayer(cp->world, myTag, tx, ty, w, h, step == 0)) break;
                    if (hasTileDigTask(cp->cplayer, tx, ty)) continue;
                    uint32_t packed = ((uint32_t) (uint16_t) ty << 16) | (uint16_t) tx;
                    dk2::GameAction act{};
                    act.data1 = packed;
                    act.data2 = packed;
                    act.data3 = 0;
                    act.actionKind = 40;
                    act.playerTagId = myTag;
                    if (cp->world->callActionHandler(&act) != 0) {
                        ++tagged;
                    } else {
                        break;
                    }
                }
                if (tagged > 0) {
                    tactics.sameProspectStreak =
                            (bestX == (int) tactics.lastProspectX && bestY == (int) tactics.lastProspectY)
                            ? (uint8_t) (tactics.sameProspectStreak + 1u)
                            : 1u;
                    tactics.lastProspectX = (uint16_t) bestX;
                    tactics.lastProspectY = (uint16_t) bestY;
                    tactics.lastDigTargetX = bestX;
                    tactics.lastDigTargetY = bestY;
                    if (shouldLogThrottled(tactics.fairGoldLogSet, tactics.lastFairGoldLogTick, tick, 300u)) {
                        aiLog("[smart_ai] fair-vision-gold: player=%d tick=%u prospecting %d tile(s) at (%d,%d) dir=(%d,%d)",
                              (int) myTag, tick, tagged, bestX, bestY, dx, dy);
                    }
                    return true;
                }
            }
        }
        if (shouldLogThrottled(tactics.fairGoldLogSet, tactics.lastFairGoldLogTick, tick, 600u)) {
            aiLog("[smart_ai] fair-vision-gold: player=%d tick=%u prospect-failed "
                  "(freeTasks=%u list1=%u list2=%u area=%d ring=%u cand=%d)",
                  (int) myTag, tick,
                  (unsigned) cp->cplayer->taskStack->numberOfFreeTasks,
                  (unsigned) cp->cplayer->taskStack->numberInTaskList[1],
                  (unsigned) cp->cplayer->taskStack->numberInTaskList[2],
                  cp->cplayer->dungeonArea, (unsigned) tactics.strictScoutRing, candCount);
        }
        return false;
    }

    LocalThreatReport assessLocalThreatTier(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics,
                                            const std::vector<uint8_t> &visGrid, int visW, int visH,
                                            int centerX, int centerY, int radiusTiles,
                                            const PlayerTactics::CachedWalkField *wf) {
        LocalThreatReport rep;
        if (!cp || !cp->world || !cp->cplayer) return rep;
        int effRad = std::max(1, radiusTiles);
        int possRad = std::max(effRad, 10);
        int vanguardRad = std::max(effRad, 16);
        int vanguardEnemyCount = 0;
        const bool useWf = (wf && wf->valid && wf->sample(centerX, centerY) < PlayerTactics::CachedWalkField::kInf);
        const uint8_t maxOwnWd = useWf ? (uint8_t) std::clamp(11, 8, wf->maxSteps) : 255u;
        const uint8_t maxEffWd = useWf ? (uint8_t) std::clamp(effRad + 4, 8, wf->maxSteps) : 255u;
        const uint8_t maxVanWd = useWf ? (uint8_t) std::clamp(vanguardRad + 4, 12, wf->maxSteps) : 255u;
        dk2::Pos2us *ownHeart = cp->cplayer->getDungeonHeartPosition();
        if (ownHeart) {
            rep.distFromHeart = std::max(std::abs(centerX - (int) ownHeart->x),
                                         std::abs(centerY - (int) ownHeart->y));
        }
        // v30.0 Wave E16-P0-1: Real Dungeon Heart Crystal HP% SSOT (CObject typeId == 0x0D)!
        rep.heartHpPct = computeOwnHeartHpPercent(cp, tactics);
        for (dk2::CCreature *ac : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(ac) || isUnconsciousBody(ac)) continue;
            rep.ownArmyPower += std::max(50, defenceFor(ac));
            if (creatureHealthPercent(ac) >= 60
                && ac->typeId != CCreature_typeId_Goblin && ac->typeId != CCreature_typeId_Firefly
                && ac->cstate.currentStateId != 0x4C) {
                int ax = (int) (ac->f16_pos.x >> 12);
                int ay = (int) (ac->f16_pos.y >> 12);
                if (std::max(std::abs(ax - centerX), std::abs(ay - centerY)) <= 7
                    && (!useWf || wf->sample(ax, ay) <= maxOwnWd)) {
                    ++rep.ownHealthyNear;
                }
            }
        }
        uint16_t pTag = cp->world->playerList.allocatedList;
        for (int guard = 0; guard < 32 && pTag > 0u && pTag < 4096u; ++guard) {
            if (!dk2::sceneObjectsPresent[pTag]) break;
            auto *other = (dk2::CPlayer *) dk2::sceneObjects[pTag];
            if (!other) break;
            uint16_t nextP = other->nextIdx;
            if (other != cp->cplayer && other->status == 0
                && cp->cplayer->fun_4BF390(other->f0_tagId)) {
                uint16_t possTag = (other->creaturePossessed > 0u && other->creaturePossessed < 4096u
                                    && dk2::sceneObjectsPresent[other->creaturePossessed])
                                   ? other->creaturePossessed : 0u;
                // FOW-OK: every hostile creature is gated by isGridCellVisible before reading state/power/type!
                forEachOwnedCreatureSafe(other, [&](dk2::CCreature *ec) -> bool {
                    int ex = (int) (ec->f16_pos.x >> 12);
                    int ey = (int) (ec->f16_pos.y >> 12);
                    if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) return true;
                    if (ec->f3C_health <= 0 || !ec->creatureData || isWorker(ec)) return true;
                    if ((ec->stateFlags & 0x00200001u) != 0u) return true;
                    if (isUnconsciousBody(ec) || ec->cstate.currentStateId == 51
                        || ec->cstate.currentStateId == 52 || isEnemyHiddenOrCaptive(ec)) {
                        return true;
                    }
                    int cheb = std::max(std::abs(ex - centerX), std::abs(ey - centerY));
                    uint8_t eWd = useWf ? wf->sample(ex, ey) : 0u;
                    if (cheb <= vanguardRad && (!useWf || eWd <= maxVanWd)) {
                        ++vanguardEnemyCount;
                    }
                    if (cheb <= possRad && (!useWf || eWd <= maxEffWd)) {
                        if (possTag != 0u && ec->f0_tagId == possTag) rep.hasPossessed = true;
                        if (isCreatureHornedReaper(cp->world, ec)) rep.hasReaper = true;
                    }
                    if (cheb <= effRad && (!useWf || eWd <= maxEffWd)) {
                        ++rep.enemyCount;
                        rep.enemyPower += std::max(50, defenceFor(ec));
                        rep.maxEnemyLevel = std::max(rep.maxEnemyLevel, (int) ec->level);
                        if (isHeroBossCreature(ec) || ec->level >= 7) {
                            rep.hasBossOrHighLv = true;
                        }
                    }
                    return true;
                });
            }
            if (nextP == pTag) break;
            pTag = nextP;
        }
        // v30.0 Wave E9-2 (Calibrated Lone-Scout Proportional Threat SSOT):
        // Minor scout tier applies STRICTLY to a TRUE lone weak scout (enemyCount == 1 AND vanguardEnemyCount <= 1
        // within r<=16, maxLv <= 3, enemyPower < max(500, 12% ownPower), distFromHeart > 18, heart == 100%,
        // not Possessed/Reaper/Boss). Any marching vanguard (2+ in r<=16), Lv4+, dHeart<=18, or VIP -> isMajorThreat!
        rep.isMajorThreat = tactics.situation.heartInDanger
                            || tactics.siegeAlarmActive
                            || rep.heartHpPct < 98
                            || rep.distFromHeart <= 18
                            || rep.hasPossessed
                            || rep.hasReaper
                            || rep.hasBossOrHighLv
                            || rep.maxEnemyLevel >= 4
                            || rep.enemyCount >= 2
                            || vanguardEnemyCount >= 2
                            || ((int64_t) rep.enemyPower * 100 >= std::max<int64_t>(50000, (int64_t) rep.ownArmyPower * 12));
        return rep;
    }

    int countFairEnemyCombatNearTile(dk2::MyComputerPlayer *cp,
                                     const std::vector<uint8_t> &visGrid, int visW, int visH,
                                     int centerX, int centerY, int radius,
                                     const PlayerTactics::CachedWalkField *wf) {
        if (!cp || !cp->world || !cp->cplayer) return 0;
        int64_t maxDistSq = (int64_t) radius * (int64_t) radius;
        const bool useWf = (wf && wf->valid && wf->sample(centerX, centerY) < PlayerTactics::CachedWalkField::kInf);
        const uint8_t maxWd = useWf ? (uint8_t) std::clamp(radius + 4, 8, wf->maxSteps) : 255u;
        int visibleEnemies = 0;
        int plGuardN1 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardN1 < 32; ++plGuardN1) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextP = other->nextIdx;
            pTag = (nextP == pTag) ? 0u : nextP;
            if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
            forEachOwnedCreatureSafe(other, [&](dk2::CCreature *ec) -> bool {
                if (ec->f3C_health <= 0) return true;
                if (isWorker(ec)) return true;
                if ((ec->stateFlags & 0x00200001u) != 0) return true;  // CreatureDying | InHand
                if (isUnconsciousBody(ec)
                    || ec->cstate.currentStateId == 51
                    || ec->cstate.currentStateId == 52
                    || isEnemyHiddenOrCaptive(ec)) {
                    return true;
                }
                int ex = (int) (ec->f16_pos.x >> 12);
                int ey = (int) (ec->f16_pos.y >> 12);
                if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) return true;
                int64_t dx = (int64_t) ex - centerX;
                int64_t dy = (int64_t) ey - centerY;
                if (dx * dx + dy * dy <= maxDistSq) {
                    if (useWf && wf->sample(ex, ey) > maxWd) return true;
                    ++visibleEnemies;
                }
                return true;
            });
        }
        return visibleEnemies;
    }

    int countFairEnemyRangedNearTile(dk2::MyComputerPlayer *cp,
                                     const std::vector<uint8_t> &visGrid, int visW, int visH,
                                     int centerX, int centerY, int radius,
                                     const PlayerTactics::CachedWalkField *wf) {
        if (!cp || !cp->world || !cp->cplayer || visGrid.empty() || radius < 0) return 0;
        int64_t maxDistSq = (int64_t) radius * (int64_t) radius;
        const bool useWf = (wf && wf->valid && wf->sample(centerX, centerY) < PlayerTactics::CachedWalkField::kInf);
        const uint8_t maxWd = useWf ? (uint8_t) std::clamp(radius + 4, 8, wf->maxSteps) : 255u;
        int visibleRanged = 0;
        uint16_t pTag = cp->world->playerList.allocatedList;
        for (int guard = 0; guard < 32 && pTag > 0 && pTag < 4096u; ++guard) {
            if (!dk2::sceneObjectsPresent[pTag]) break;
            auto *other = (dk2::CPlayer *) dk2::sceneObjects[pTag];
            if (!other) break;
            pTag = other->nextIdx;
            if (other == cp->cplayer || other->status != 0) continue;
            if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
            forEachOwnedCreatureSafe(other, [&](dk2::CCreature *ec) -> bool {
                if (!isLivingCombatCreature(ec)) return true;
                if (isEnemyHiddenOrCaptive(ec)) return true;
                if (creatureDropRole(ec) != DropRole::RangedOrMagic) return true;
                int ex = (int) (ec->f16_pos.x >> 12);
                int ey = (int) (ec->f16_pos.y >> 12);
                if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) return true;
                int64_t dx = (int64_t) ex - centerX;
                int64_t dy = (int64_t) ey - centerY;
                if (dx * dx + dy * dy <= maxDistSq) {
                    if (useWf && wf->sample(ex, ey) > maxWd) return true;
                    ++visibleRanged;
                }
                return true;
            });
        }
        return visibleRanged;
    }

    int countOwnCombatNearTile(dk2::MyComputerPlayer *cp, int centerX, int centerY, int radius,
                               const PlayerTactics::CachedWalkField *wf) {
        if (!cp || !cp->cplayer) return 0;
        int64_t maxDistSq = (int64_t) radius * (int64_t) radius;
        const bool useWf = (wf && wf->valid && wf->sample(centerX, centerY) < PlayerTactics::CachedWalkField::kInf);
        const uint8_t maxWd = useWf ? (uint8_t) std::clamp(radius + 4, 8, wf->maxSteps) : 255u;
        int count = 0;
        forEachOwnedCreatureSafe(cp->cplayer, [&](dk2::CCreature *c) -> bool {
            if (!isLivingCombatCreature(c)) return true;
            int cx = (int) (c->f16_pos.x >> 12);
            int cy = (int) (c->f16_pos.y >> 12);
            int64_t dx = (int64_t) cx - centerX;
            int64_t dy = (int64_t) cy - centerY;
            if (dx * dx + dy * dy <= maxDistSq) {
                if (useWf && wf->sample(cx, cy) > maxWd) return true;
                ++count;
            }
            return true;
        });
        return count;
    }

    void cancelCallToArmsClean(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->world || !cp->cplayer) return;
        cp->flags &= ~MCPF_CallToArmsInUse;
        uint16_t ctaTag = cp->cplayer->callToArmsTag;
        // v15.0 Phase 3B crash fix (0x00512DD6 addr=0x17B): never dispatch action 0x3F with tag=0 / missing object!
        if (ctaTag > 0u && ctaTag < 4096u && dk2::sceneObjectsPresent[ctaTag]) {
            dk2::GameAction act{};
            act.data1 = ctaTag;
            act.data2 = 0;
            act.data3 = 0;
            act.actionKind = 0x3F;
            act.playerTagId = cp->cplayer->f0_tagId;
            cp->world->callActionHandler(&act);
            // v28.0 Phase A (A6): Open honest low-APM Post-CTA Hand-Redistribute window (90t)
            PlayerTactics *tactics = findTactics(cp);
            uint32_t tick = cp->world->getGameTick();
            if (tactics && tick >= 300u) {
                tactics->postCtaRedistributeUntilTick = tick + 90u;
                tactics->postCtaWasHeartDanger = tactics->situation.heartInDanger;
                // v29.0 A15+-1 + v30.0 Wave E16-P0-1: Strictly fair (visGrid-only via enemyMemory) offensive CTA stall check
                // against real Heart Crystal maxHP (CObject typeId==0x0D, zero maphack!).
                if (!tactics->fairCtaIsDefense && tactics->fairCtaStartTick > 0u
                    && tick >= tactics->fairCtaStartTick && (tick - tactics->fairCtaStartTick) >= 240u) {
                    int defaultMaxHeartHp = (tactics->initialHeartHealth > 0)
                                            ? tactics->initialHeartHealth
                                            : ((dk2::g_pObj6F2550 && dk2::g_pObj6F2550->f3FB > 0) ? dk2::g_pObj6F2550->f3FB : 4000);
                    bool anyEnemyHeartDamaged = false;
                    for (int ei = 0; ei < 16; ++ei) {
                        const auto &mem = tactics->enemyMemory[ei];
                        if (!mem.seen || !mem.hasDiscoveredHeart) continue;
                        int refMaxHeartHp = (mem.lastSeenHeartMaxHealth > 0) ? mem.lastSeenHeartMaxHealth : defaultMaxHeartHp;
                        int hp85Threshold = (int) ((int64_t) std::max(1, refMaxHeartHp) * 85 / 100);
                        if (mem.lastSeenHeartTick > 0u && mem.lastSeenHeartHealth < hp85Threshold) {
                            anyEnemyHeartDamaged = true;
                            break;
                        }
                    }
                    if (anyEnemyHeartDamaged) {
                        tactics->repeatedPushStallCount = 0u;
                    } else if (tactics->repeatedPushStallCount < 4u) {
                        ++tactics->repeatedPushStallCount;
                    }
                }
            }
        }
        cp->cannotAttackCounter = ((uint32_t) cp->waitBeforeAttackingAgain) << 2;
    }

    bool isCtaTargetBlocked(const PlayerTactics &tactics, uint16_t x, uint16_t y, uint32_t tick) {
        for (int i = 0; i < 8; ++i) {
            const PlayerTactics::CtaBlockedTarget &b = tactics.ctaBlockedTargets[i];
            if (!b.used || b.expireTick <= tick) continue;
            if (std::max(std::abs((int) x - (int) b.x), std::abs((int) y - (int) b.y)) <= 5) {
                return true;
            }
        }
        return false;
    }

    uint32_t recordCtaTargetBlocked(PlayerTactics &tactics, uint16_t x, uint16_t y, uint32_t tick,
                                    uint32_t overrideDur) {
        int slot = -1;
        for (int i = 0; i < 8; ++i) {
            const PlayerTactics::CtaBlockedTarget &b = tactics.ctaBlockedTargets[i];
            if (b.used && std::max(std::abs((int) x - (int) b.x), std::abs((int) y - (int) b.y)) <= 5) {
                slot = i;
                break;
            }
        }
        if (slot < 0) {
            slot = (int) (tactics.ctaBlockedNext & 7u);
            tactics.ctaBlockedNext = (tactics.ctaBlockedNext + 1u) & 7u;
            tactics.ctaBlockedTargets[slot] = PlayerTactics::CtaBlockedTarget{};
        }
        PlayerTactics::CtaBlockedTarget &b = tactics.ctaBlockedTargets[slot];
        // v26.0 Wave 4H-A (#62): Keep escalating failCount (600 -> 1200 -> 2400t) if the previous block
        // expired < 1800t ago (fixes G03_Spiral 12x/11x repeated re-blacklist of the exact same dead tile!).
        if (!b.used || (b.expireTick <= tick && (tick - b.expireTick) >= 1800u)) {
            b.failCount = 1;
        } else if (b.failCount < 10) {
            ++b.failCount;
        }
        b.x = x;
        b.y = y;
        b.used = true;
        // v26.0 Wave 4H-A/C (#62 / #11): Escalate dead-tile blacklists 600 -> 1200 -> 2400 -> 3600t!
        uint32_t dur = overrideDur;
        if (dur == 0u) {
            static const uint32_t kBlkScale[4] = {600u, 1200u, 2400u, 3600u};
            uint8_t idx = (b.failCount > 0u) ? (uint8_t) std::min<int>(3, (int) b.failCount - 1) : 0u;
            dur = kBlkScale[idx];
        }
        b.expireTick = tick + dur;
        return dur;
    }

    bool isTileReachableByOpenGrid(dk2::MyComputerPlayer *cp, const std::vector<uint8_t> &visGrid,
                                   int visW, int visH, uint16_t targetX, uint16_t targetY) {
        if (!cp || !cp->world || !cp->cplayer) return false;
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if (w <= 4 || h <= 4 || w > 512 || h > 512) return false;
        if ((int) targetX >= w || (int) targetY >= h) return false;

        uint16_t myTag = cp->cplayer->f0_tagId;
        uint32_t tick = cp->world->getGameTick();
        PlayerTactics *tactics = findTactics(cp);
        auto isElemWalkable = [&](dk2::MyMapElement *me) -> bool {
            if (!me) return false;
            dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
            if (isTerrainWalkableFloor(td)) return true;
            uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
            if (isValidRoomTag(rTag)) {
                const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rTag];
                if (br && !br->destroyed && !br->beingDeleted
                    && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                    return true;
                }
            }
            return false;
        };

        // v26.0 O(1) per-tick cached open-grid reachability (eliminates 10,000+ BFS/tick spikes in Breach Tremor /
        // Frontier Breach CTA, AND includes own Bridges in initial seed loop!).
        std::vector<uint8_t> localGrid;
        const std::vector<uint8_t> *gridPtr = nullptr;
        if (tactics && tactics->cachedOpenGridValid && tactics->cachedOpenGridTick == tick
            && tactics->cachedOpenGridW == w && tactics->cachedOpenGridH == h
            && tactics->cachedOpenGrid.size() == (size_t) (w * h)) {
            gridPtr = &tactics->cachedOpenGrid;
        } else {
            std::vector<uint8_t> &visited = tactics ? tactics->cachedOpenGrid : localGrid;
            visited.assign((size_t) (w * h), 0u);
            std::deque<int> q;

            for (int y = 1; y < h - 1; ++y) {
                for (int x = 1; x < w - 1; ++x) {
                    dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                    if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag) continue;
                    if (!isElemWalkable(me)) continue;  // includes own WoodenBridge & StoneBridge!
                    int idx = y * w + x;
                    visited[(size_t) idx] = 1u;
                    q.push_back(idx);
                }
            }

            static const int kDirs[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
            int expansions = 0;
            while (!q.empty() && expansions < 8192) {
                int cur = q.front();
                q.pop_front();
                ++expansions;
                int cx = cur % w;
                int cy = cur / w;
                for (int d = 0; d < 4; ++d) {
                    int nx = cx + kDirs[d][0];
                    int ny = cy + kDirs[d][1];
                    if (nx < 1 || ny < 1 || nx >= w - 1 || ny >= h - 1) continue;
                    int nIdx = ny * w + nx;
                    if (visited[(size_t) nIdx]) continue;
                    dk2::MyMapElement *me = cp->world->v_getMapElem(nx, ny);
                    if (!me || !isElemWalkable(me)) continue;
                    uint16_t owner = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                    if (owner != myTag && !isGridCellVisible(visGrid, visW, visH, nx, ny)) continue;
                    visited[(size_t) nIdx] = 1u;
                    q.push_back(nIdx);
                }
            }
            if (tactics) {
                tactics->cachedOpenGridW = w;
                tactics->cachedOpenGridH = h;
                tactics->cachedOpenGridTick = tick;
                tactics->cachedOpenGridValid = true;
            }
            gridPtr = &visited;
        }

        // v25.0b (#1): tol=1 (exact tile or immediately adjacent) strictly prevents wall-jumps!
        int tx = (int) targetX;
        int ty = (int) targetY;
        for (int dy = -1; dy <= 1; ++dy) {
            int ny = ty + dy;
            if (ny < 0 || ny >= h) continue;
            for (int dx = -1; dx <= 1; ++dx) {
                int nx = tx + dx;
                if (nx < 0 || nx >= w) continue;
                if ((*gridPtr)[(size_t) ny * (size_t) w + (size_t) nx] != 0u) return true;
            }
        }
        return false;
    }

    // v26.0 Wave 4D Consolidation: Single per-tick cached BFS bitmap strictly from own Dungeon Heart
    // (treating own locked CDoor & bridges as passable, honoring strict fog-of-war on non-owned tiles).
    // v29.0 A4-2 (#60, #63, Mine #6): Ultra-fast O(V) Dial's 32-Bucket WeightedNavGrid on PlayerTactics scratches!
    // 100% strictly respects exploredGrid/visGrid (fog = neutral weight 12, zero X-ray!), respects Killzone Memory,
    // and identifies the EXACT first obstacle (1=Fog, 2=Earth, 3=Liquid, 4=Door) along the shortest fair route!
    void recordKillzoneFailure(PlayerTactics &tactics, int x, int y, uint32_t tick) {
        int freeSlot = 0;
        for (int i = 0; i < 4; ++i) {
            auto &kz = tactics.killzones[i];
            if (kz.untilTick > tick && std::max(std::abs((int) kz.x - x), std::abs((int) kz.y - y)) <= 6) {
                if (kz.fails < 10u) ++kz.fails;
                kz.untilTick = tick + 2400u;
                return;
            }
            if (kz.untilTick <= tick) freeSlot = i;
        }
        tactics.killzones[freeSlot] = {(uint16_t) std::max(0, x), (uint16_t) std::max(0, y), tick + 2400u, 1u};
    }

    bool isTileInFortifiedKillzone(const PlayerTactics &tactics, int x, int y, uint32_t tick) {
        for (int i = 0; i < 4; ++i) {
            const auto &kz = tactics.killzones[i];
            if (kz.fails >= 2u && kz.untilTick > tick
                && std::max(std::abs((int) kz.x - x), std::abs((int) kz.y - y)) <= 6) {
                return true;
            }
        }
        return false;
    }

    bool computeAttackRouteOrder(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 int goalX, int goalY, uint32_t tick) {
        if (!cp || !cp->world || !cp->cplayer) return false;
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if (w <= 6 || h <= 6 || w > 256 || h > 256) return false;
        if (goalX < 2 || goalY < 2 || goalX >= w - 2 || goalY >= h - 2) return false;
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart) return false;
        // v29.0 A4-2 + A5-2 (#5) + A6-7 + A9-1: On true isIslandMap, raise maxCost to 720u (CD 300t for 0% TPS overhead!);
        // on non-island deadlock, keep 520u (CD 240t).
        bool trueIslandMap = (tactics.passport.computed && tactics.passport.isIslandMap);
        bool largeMapNav = (w >= 96 || h >= 96);
        uint32_t noKillRefNav = (tactics.lastKillProgressTick > 0u) ? tactics.lastKillProgressTick : 2400u;
        bool extendedDeadlockNav = largeMapNav
                                   || (tick >= noKillRefNav && (tick - noKillRefNav) >= 3000u);
        // v29.0 A16-95: Throttle 4P island WeightedNavGrid (450u vs 300u) to protect 4P TPS (>=220)!
        uint32_t navCd = trueIslandMap ? ((countLivingHostileKeepers(cp) >= 3) ? 450u : 300u)
                                       : (extendedDeadlockNav ? 240u : 180u);
        if (tactics.lastNavGridTick != 0u && tick >= tactics.lastNavGridTick
            && (tick - tactics.lastNavGridTick) < navCd) {
            bool sameGoal = tactics.routeOrder.active
                            && std::abs((int) tactics.routeOrder.goalX - goalX) <= 3
                            && std::abs((int) tactics.routeOrder.goalY - goalY) <= 3;
            return sameGoal;
        }
        tactics.lastNavGridTick = tick;

        int nCells = w * h;
        std::vector<uint16_t> &cost = tactics.navCostScratch;
        std::vector<int32_t> &parent = tactics.navParentScratch;
        cost.assign((size_t) nCells, 0xFFFFu);
        parent.assign((size_t) nCells, -1);
        for (int b = 0; b < 32; ++b) tactics.navBuckets[b].clear();

        uint16_t myTag = cp->cplayer->f0_tagId;
        bool canWood = (cp->cplayer->fun_4BAB20(CRoom_typeId_WoodenBridge) == 3)
                       && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_WoodenBridge);
        bool canStone = (cp->cplayer->fun_4BAB20(CRoom_typeId__StoneBridge) == 3)
                        && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId__StoneBridge);
        bool stoneBridgeAvailableOnMap = (cp->cplayer->fun_4BAB20(CRoom_typeId__StoneBridge) != 0)
                                         && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId__StoneBridge);
        int hx = std::clamp((int) heart->x, 1, w - 2);
        int hy = std::clamp((int) heart->y, 1, h - 2);
        int startIdx = hy * w + hx;
        int goalIdx = goalY * w + goalX;

        cost[(size_t) startIdx] = 0u;
        tactics.navBuckets[0].push_back(startIdx);
        uint32_t curCost = 0;
        // v29.0 A16-72: Raise maxCost to 1200u on trueIslandMap (Islands archipelago wide straits > 10 tiles!)
        uint32_t maxCost = trueIslandMap ? 1200u : (extendedDeadlockNav ? 520u : 360u);
        static const int kD4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        bool reachedGoal = false;

        int visW = 0, visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);
        bool anyActiveKillzone = false;
        for (int ki = 0; ki < 4; ++ki) {
            if (tactics.killzones[ki].fails >= 2u && tactics.killzones[ki].untilTick > tick) {
                anyActiveKillzone = true;
                break;
            }
        }

        while (curCost <= maxCost) {
            auto &bucket = tactics.navBuckets[curCost & 31u];
            if (bucket.empty()) {
                ++curCost;
                continue;
            }
            int u = bucket.back();
            bucket.pop_back();
            if ((uint32_t) cost[(size_t) u] != curCost) continue;
            if (u == goalIdx) { reachedGoal = true; break; }
            int ux = u % w, uy = u / w;
            for (int d = 0; d < 4; ++d) {
                int nx = ux + kD4[d][0], ny = uy + kD4[d][1];
                if (nx < 2 || ny < 2 || nx >= w - 2 || ny >= h - 2) continue;
                int v = ny * w + nx;
                uint16_t stepW = trueIslandMap ? 8u : 12u;  // Default fog weight (100% fair; 8u on large island maps so 80-tile sea crosses < 960u!)
                bool known = isTileExplored(tactics, nx, ny) || isGridCellVisible(visGrid, visW, visH, nx, ny);
                if (known) {
                    dk2::MyMapElement *me = cp->world->v_getMapElem(nx, ny);
                    if (!me) continue;
                    uint8_t terr = me->arr6DA4A8_idx;
                    uint16_t own = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                    if (terr == kTerrainImpenetrableRock || terr == kTerrainGems) continue;
                    uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                    bool hasBridge = false;
                    if (isValidRoomTag(rTag)) {
                        const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rTag];
                        if (br && !br->destroyed && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                            hasBridge = true;
                        }
                    }
                    dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(terr);
                    if (hasBridge) {
                        stepW = 2u;
                    } else if (terr == kTerrainWater) {
                        if (!canWood && !canStone) continue;
                        stepW = 8u;
                    } else if (terr == kTerrainLava) {
                        // v29.0 A5-2 (#5) + A12-2 + A16-124 + v31.0 Wave N3-3: Allow Lava wood-hop when !stoneBridgeAvailableOnMap
                        // OR on deadlocked trueIslandMap (>=6000t, 2400t no kill progress — INCLUDING 0-kill isolated Keepers!)
                        // OR early gold-starved lava island (>=2700t, minedWin==0, money<15000, !canStone).
                        uint32_t noKillSince = tactics.lastKillProgressTick;
                        bool earlyLavaIslandHopNav = (trueIslandMap && canWood && !canStone && tick >= 2700u
                                                      && tactics.goldMinedWindow == 0 && cp->cplayer->money < 15000);
                        bool islandLavaWoodDeadlock = (trueIslandMap && canWood && tick >= 6000u
                                                       && tick >= noKillSince
                                                       && (tick - noKillSince) >= 2400u)
                                                      || earlyLavaIslandHopNav;
                        if (!canStone && (!canWood || (stoneBridgeAvailableOnMap && !islandLavaWoodDeadlock))) continue;
                        stepW = (canStone || trueIslandMap) ? 10u : 14u;
                    } else if (rTag == 0u && me->sub_454110() && own != myTag && own != 0u) {
                        stepW = 6u;  // Hostile door (doors live outside rooms; ignore beds/bookcases inside enemy rooms!)
                    } else if (isTerrainWalkableFloor(td)) {
                        stepW = (own == myTag) ? 1u : ((own == 0u || own == dk2::g_neutralPlayerId) ? 2u : 3u);
                    } else if (isTileDiggableForPlayer(cp->world, myTag, nx, ny, w, h, true)) {
                        stepW = 5u;
                    } else if (!isPeaceTruceActive(tick)
                               && isTileDiggableForPlayer(cp->world, myTag, nx, ny, w, h, true, true)) {
                        // v29.0 A16-99: Enemy ReinforcedWall is diggable by Imps (0 mana!) at cost 11u
                        // (prefers open floor 1-3, earth 5, doors 6, but breaks sealed enemy bunkers!).
                        stepW = 11u;
                    } else {
                        continue;
                    }
                }
                if (anyActiveKillzone && isTileInFortifiedKillzone(tactics, nx, ny, tick)) {
                    // v29.0 A6-14 (W3): Strong killzone flank detour weight!
                    stepW = (uint16_t) std::min<int>(31, (int) stepW + 25);
                }
                // v29.0 A7-9: O(1) bend (+1) penalty (0 extra v_getMapElem calls!), clamped <= 31 AFTER all penalties!
                if (parent[(size_t) u] >= 0) {
                    int pu = parent[(size_t) u];
                    int pDx = ux - (pu % w), pDy = uy - (pu / w);
                    if ((nx - ux) != pDx || (ny - uy) != pDy) {
                        stepW = (uint16_t) std::min<int>(31, (int) stepW + 1);
                    }
                }
                uint32_t nc = curCost + stepW;
                if (nc <= maxCost && nc < (uint32_t) cost[(size_t) v]) {
                    cost[(size_t) v] = (uint16_t) nc;
                    parent[(size_t) v] = u;
                    tactics.navBuckets[nc & 31u].push_back(v);
                }
            }
        }

        if (!reachedGoal) {
            tactics.clearRouteOrder();
            return false;
        }
        // Backtrack from goal -> heart to locate the FIRST obstacle closest to our own territory!
        // v29.0 A6-14 (W3) + A9-1: Track hasLiquidAhead so shore wall (2u) doesn't hide liquid (3u) behind it!
        uint8_t firstObsKind = 0;
        bool hasLiquidAhead = false;
        int firstObsX = goalX, firstObsY = goalY;
        int pathCells[768];
        int pathLen = 0;
        int cur = goalIdx;
        for (int steps = 0; steps < 768 && cur >= 0 && cur != startIdx; ++steps) {
            if (pathLen < 768) pathCells[pathLen++] = cur;
            int cx = cur % w, cy = cur / w;
            bool known = isTileExplored(tactics, cx, cy) || isGridCellVisible(visGrid, visW, visH, cx, cy);
            uint8_t obsHere = 0;
            if (!known) {
                obsHere = 1u;  // Fog
            } else {
                dk2::MyMapElement *me = cp->world->v_getMapElem(cx, cy);
                if (me) {
                    uint8_t terr = me->arr6DA4A8_idx;
                    uint16_t own = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                    uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                    bool isBr = false;
                    if (isValidRoomTag(rTag)) {
                        const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rTag];
                        if (br && !br->destroyed && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) isBr = true;
                    }
                    if (!isBr && (terr == kTerrainWater || terr == kTerrainLava)) {
                        obsHere = 3u;  // Liquid
                        hasLiquidAhead = true;
                    } else if (rTag == 0u && me->sub_454110() && own != myTag && own != 0u) obsHere = 4u;  // Hostile door
                    else if (!isBr && isTileDiggableForPlayer(cp->world, myTag, cx, cy, w, h, true, !isPeaceTruceActive(tick))) obsHere = 2u;  // Earth or enemy ReinforcedWall
                }
            }
            if (obsHere != 0u) {
                firstObsKind = obsHere;
                firstObsX = cx;
                firstObsY = cy;
            }
            cur = parent[(size_t) cur];
        }
        if (firstObsKind == 0u && pathLen >= 8) {
            int midCell = pathCells[pathLen / 2];
            firstObsX = midCell % w;
            firstObsY = midCell / w;
        }

        bool keepPrevRecon = (tactics.routeOrder.active && tactics.routeOrder.reconDone
                              && std::max(std::abs((int) tactics.routeOrder.breachX - firstObsX),
                                          std::abs((int) tactics.routeOrder.breachY - firstObsY)) <= 3);
        tactics.clearRouteOrder();
        tactics.routeOrder.active = true;
        tactics.routeOrder.reconDone = keepPrevRecon;
        tactics.routeOrder.hasLiquidAhead = hasLiquidAhead;
        tactics.routeOrder.goalX = (uint16_t) goalX;
        tactics.routeOrder.goalY = (uint16_t) goalY;
        tactics.routeOrder.obstacleKind = firstObsKind;
        tactics.routeOrder.breachX = (uint16_t) firstObsX;
        tactics.routeOrder.breachY = (uint16_t) firstObsY;
        tactics.routeOrder.createdTick = tick;
        // v31.0 Wave N3-1: Capture first 1..4 unbridged liquid tiles along the 2D Dijkstra path
        // (walking heart -> goal via pathCells[pathLen-1 .. 0]) so tickSmartBridgeBuilder can lay
        // L-shaped/corner bridges around ImpenetrableRock (fixes M55_Pressure_3P!).
        if (hasLiquidAhead) {
            for (int pi = pathLen - 1; pi >= 0 && tactics.routeOrder.bridgeWaypointCount < 4u; --pi) {
                int pc = pathCells[pi];
                int px = pc % w, py = pc / w;
                if (!isTileExplored(tactics, px, py) && !isGridCellVisible(visGrid, visW, visH, px, py)) continue;
                dk2::MyMapElement *me = cp->world->v_getMapElem(px, py);
                if (!me) continue;
                uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                bool isBr = false;
                if (isValidRoomTag(rTag)) {
                    const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rTag];
                    if (br && !br->destroyed
                        && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                        isBr = true;
                    }
                }
                if (!isBr && (me->arr6DA4A8_idx == kTerrainWater || me->arr6DA4A8_idx == kTerrainLava)) {
                    uint8_t wi = tactics.routeOrder.bridgeWaypointCount++;
                    tactics.routeOrder.bridgeWaypointsX[wi] = (uint16_t) px;
                    tactics.routeOrder.bridgeWaypointsY[wi] = (uint16_t) py;
                }
            }
        }
        return true;
    }

    // Shared cleanly by isTileConnectedToHeart() (Fist-Rally & wave proxy-drop), dig/prune, AND room-anti-isolation!
    // v29.0 Stage 1 (#10): Parameterized by blockHostileDoors (included in cache key!) so Imp dig/prune blocks
    // hostile & Hero (g_goodPlayerId) locked doors while combat/Horny/breach sees past them cleanly!
    const std::vector<uint8_t> *getHeartConnectedGrid(dk2::MyComputerPlayer *cp, bool blockHostileDoors) {
        if (!cp || !cp->world || !cp->cplayer) return nullptr;
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if (w <= 4 || h <= 4 || w > 512 || h > 512) return nullptr;
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart) return nullptr;

        uint32_t tick = cp->world->getGameTick();
        PlayerTactics *tactics = findOrCreateTactics(cp);
        if (!tactics) return nullptr;

        if (tactics->cachedHeartConnValid && tactics->cachedHeartConnTick == tick
            && tactics->cachedHeartConnW == w && tactics->cachedHeartConnH == h
            && tactics->cachedHeartConnBlockDoors == blockHostileDoors
            && tactics->cachedHeartConnGrid.size() == (size_t) (w * h)) {
            return &tactics->cachedHeartConnGrid;
        }

        // v30.0 Wave E16-P0-6: Fetch live fair visGrid so live hostile doors & enemy bridges are NEVER read in dark fog!
        int visWHc = 0, visHHc = 0;
        const std::vector<uint8_t> &visGridHc = getFairVisibilityGrid(cp, *tactics, 3, 5, visWHc, visHHc);
        std::vector<uint8_t> &visited = tactics->cachedHeartConnGrid;
        visited.assign((size_t) (w * h), 0u);
        std::vector<uint8_t> &ownDoorTile = tactics->bfsMarkScratch2;
        ownDoorTile.assign((size_t) (w * h), 0u);
        uint16_t dTag = (uint16_t) cp->cplayer->ownedDoor_first;
        for (int dg = 0; dg < 128 && dTag > 0u && dTag < 4096u; ++dg) {
            dk2::CDoor *dr = (dk2::CDoor *) getSceneObjectSafe(dTag);
            if (!dr) break;
            if (dr->f3C_health > 0) {
                int drx = (int) (dr->f16_pos.x >> 12);
                int dry = (int) (dr->f16_pos.y >> 12);
                if (drx >= 1 && dry >= 1 && drx < w - 1 && dry < h - 1) {
                    ownDoorTile[(size_t) dry * (size_t) w + (size_t) drx] = 1u;
                }
            }
            if (dr->fC_playerNodeY == dTag) break;
            dTag = dr->fC_playerNodeY;
        }
        int hx = std::clamp((int) heart->x, 1, w - 2);
        int hy = std::clamp((int) heart->y, 1, h - 2);
        // v29.0 A12-1: Reuse dedicated heartConnQueueScratch (0 deque allocs & 0 aliasing with bfsQueueScratch!)
        std::vector<int> &q = tactics->heartConnQueueScratch;
        q.clear();
        visited[(size_t) hy * (size_t) w + (size_t) hx] = 1u;
        q.push_back(hy * w + hx);
        static const int kDirs[4][2] = {{1, 0}, {0, 1}, {-1, 0}, {0, -1}};
        size_t qHead = 0;
        while (qHead < q.size()) {
            int cur = q[qHead++];
            int cx = cur % w, cy = cur / w;
            for (int d = 0; d < 4; ++d) {
                int nx = cx + kDirs[d][0], ny = cy + kDirs[d][1];
                if (nx < 1 || ny < 1 || nx >= w - 1 || ny >= h - 1) continue;
                size_t nIdx = (size_t) ny * (size_t) w + (size_t) nx;
                if (visited[nIdx]) continue;
                if (ownDoorTile[nIdx]) {
                    visited[nIdx] = 1u;
                    q.push_back(ny * w + nx);
                    continue;
                }
                dk2::MyMapElement *me = cp->world->v_getMapElem(nx, ny);
                if (!me) continue;
                // Strict fog-of-war (Invariant #1 + Wave E16-P0-6): never step across unexplored non-owned territory
                // and gate live hostile doors & live enemy bridges STRICTLY under isGridCellVisible!
                uint16_t cellOwner = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                if (cellOwner != cp->cplayer->f0_tagId && !isTileExplored(*tactics, nx, ny)) {
                    continue;
                }
                bool cellVisNow = isGridCellVisible(visGridHc, visWHc, visHHc, nx, ny);
                if (blockHostileDoors && cellVisNow && cellOwner != 0u && cellOwner != cp->cplayer->f0_tagId
                    && cellOwner != dk2::g_neutralPlayerId
                    && (cellOwner == dk2::g_goodPlayerId || isHostileKeeperId(cp, cellOwner))
                    && me->sub_454110()) {
                    continue;
                }
                dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                bool passable = isTerrainWalkableFloor(td);
                if (!passable) {
                    uint16_t rt = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                    if (isValidRoomTag(rt)) {
                        const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rt];
                        if (br && !br->destroyed && !br->beingDeleted
                            && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)
                            && (br->playerId == cp->cplayer->f0_tagId || br->playerId == dk2::g_neutralPlayerId || cellVisNow)) {
                            passable = true;
                        }
                    }
                }
                if (!passable) continue;
                visited[nIdx] = 1u;
                q.push_back(ny * w + nx);
            }
        }
        tactics->cachedHeartConnW = w;
        tactics->cachedHeartConnH = h;
        tactics->cachedHeartConnTick = tick;
        tactics->cachedHeartConnBlockDoors = blockHostileDoors;
        tactics->cachedHeartConnValid = true;
        return &visited;
    }

    bool isTileConnectedToHeart(dk2::MyComputerPlayer *cp, uint16_t targetX, uint16_t targetY) {
        const std::vector<uint8_t> *gridPtr = getHeartConnectedGrid(cp, false);
        if (!gridPtr || !cp || !cp->world) return false;
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if ((int) targetX >= w || (int) targetY >= h) return false;
        return (*gridPtr)[(size_t) targetY * (size_t) w + (size_t) targetX] != 0u;
    }

    int findPriorityAttackerTarget(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                   uint16_t &outEnemyTag, uint16_t &outX, uint16_t &outY) {
        if (!cp || !cp->world || !cp->cplayer) return -1;
        uint16_t bestEnemyTag = 0;
        int bestEnemyIdx = -1;
        uint16_t bestX = 0;
        uint16_t bestY = 0;
        int bestScore = INT32_MIN;

        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        // v26.0 Wave 4H-B (#80) + v29.0 A6-0 + v31.0 Wave E13-2: Strictly separate Multi-Keeper FFA
        // (isMultiKeeperFfa: >=2 hostile Keepers & 0 allies) from 2P and 4P 2v2!
        int aliveHostileKeepers = countLivingHostileKeepers(cp);
        bool ffaVultureMode = isMultiKeeperFfa(cp);
        uint32_t tickF = cp->world->getGameTick();
        int visWO = 0, visHO = 0;
        const std::vector<uint8_t> *visOppPtr = nullptr;
        if (aliveHostileKeepers >= 2) {
            visOppPtr = &getFairVisibilityGrid(cp, tactics, 3, 5, visWO, visHO);
        }

        // E13-2: Pre-check whether at least one living discovered hostile Keeper is off targetCooldownUntilTick
        // so anti-headbutt (-4500) switches cleanly to a softer rival instead of penalizing everyone.
        bool hasOtherOffCdCandidate = false;
        int ownPowerFfa = 400;
        if (ffaVultureMode) {
            ownPowerFfa = std::max(400, refreshBeliefBlackboard(cp, tactics).ownCombatPower);
            int plGuardN2 = 0;
            for (uint16_t pTagC = cp->world->playerList.allocatedList; pTagC != 0 && plGuardN2 < 32; ++plGuardN2) {
                dk2::CPlayer *othC = (dk2::CPlayer *) getSceneObjectSafe(pTagC);
                if (!othC) break;
                uint16_t nextP = othC->nextIdx;
                pTagC = (nextP == pTagC) ? 0u : nextP;
                if (othC == cp->cplayer || othC->status != 0
                    || othC->f0_tagId == dk2::g_goodPlayerId || othC->f0_tagId == dk2::g_neutralPlayerId
                    || !cp->cplayer->fun_4BF390(othC->f0_tagId)) continue;
                int cIdx = (int) (othC->playerNumber & 15u);
                if ((cp->playersAttackedFlags & (1u << cIdx)) == 0) continue;
                const auto &cm = tactics.enemyMemory[cIdx];
                bool hasValidSpot = (cm.hasDiscoveredHeart && !isCtaTargetBlocked(tactics, cm.discoveredHeartX, cm.discoveredHeartY, tickF))
                                    || (cm.hasDiscoveredRoom && !isCtaTargetBlocked(tactics, cm.discoveredRoomX, cm.discoveredRoomY, tickF))
                                    || (cm.seen && (cm.lastContactX || cm.lastContactY)
                                        && !isCtaTargetBlocked(tactics, cm.lastContactX, cm.lastContactY, tickF));
                if (hasValidSpot && tickF >= cm.targetCooldownUntilTick) {
                    hasOtherOffCdCandidate = true;
                    break;
                }
            }
        }

        int bestVultureBonus = 0;
        int cdSkipCount = 0;
        bool bestHadWoundedHeart = false;

        int plGuardN3 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardN3 < 32; ++plGuardN3) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextP = other->nextIdx;
            pTag = (nextP == pTag) ? 0u : nextP;
            if (other == cp->cplayer || other->status != 0 || !cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
            int idx = (int) (other->playerNumber & 15u);
            if ((cp->playersAttackedFlags & (1u << idx)) == 0) continue;
            const PlayerTactics::EnemyContactMemory &mem = tactics.enemyMemory[idx];
            uint16_t tx = 0;
            uint16_t ty = 0;
            if (mem.hasDiscoveredHeart && !isCtaTargetBlocked(tactics, mem.discoveredHeartX, mem.discoveredHeartY, tickF)) {
                tx = mem.discoveredHeartX;
                ty = mem.discoveredHeartY;
            } else if (mem.hasDiscoveredRoom && !isCtaTargetBlocked(tactics, mem.discoveredRoomX, mem.discoveredRoomY, tickF)) {
                tx = mem.discoveredRoomX;
                ty = mem.discoveredRoomY;
            } else if (mem.seen && (mem.lastContactX || mem.lastContactY)
                       && !isCtaTargetBlocked(tactics, mem.lastContactX, mem.lastContactY, tickF)) {
                tx = mem.lastContactX;
                ty = mem.lastContactY;
            } else {
                continue;
            }
            int score = 0;
            int vultureBonus = 0;
            bool woundedHeartCand = false;
            if (ffaVultureMode && other->f0_tagId != dk2::g_goodPlayerId) {
                // v31.0 Wave E13b-2 (Normalized Vulture & Anti-Headbutt Target Selector, 100% Fair):
                int baseIntel = mem.hasDiscoveredHeart ? 5000 : (mem.hasDiscoveredRoom ? 2800 : 1000);
                int distCheb = heart ? std::max(std::abs((int) tx - (int) heart->x),
                                                std::abs((int) ty - (int) heart->y)) : 0;
                int distPenalty = std::clamp(distCheb * 45, 0, 2800);
                // 1) Wounded Enemy Heart (<85% -> +2200, <50% -> +3600, real Crystal HP!)
                int refMaxHeartV = (mem.lastSeenHeartMaxHealth > 0)
                                   ? mem.lastSeenHeartMaxHealth
                                   : ((tactics.initialHeartHealth > 0)
                                      ? tactics.initialHeartHealth
                                      : ((dk2::g_pObj6F2550 && dk2::g_pObj6F2550->f3FB > 0) ? dk2::g_pObj6F2550->f3FB : 4000));
                if (mem.hasDiscoveredHeart && mem.lastSeenHeartHealth > 0
                    && (int64_t) mem.lastSeenHeartHealth * 100 < (int64_t) std::max(1, refMaxHeartV) * 85
                    && mem.lastSeenHeartTick > 0u && tickF >= mem.lastSeenHeartTick
                    && (tickF - mem.lastSeenHeartTick) <= 2400u) {
                    vultureBonus += ((int64_t) mem.lastSeenHeartHealth * 100 < (int64_t) std::max(1, refMaxHeartV) * 50)
                                    ? 3600 : 2200;
                    woundedHeartCand = true;
                }
                // 2) Bled-out Army (<=55% of peakObservedPower within 1800t)
                if (mem.peakObservedPower >= 1200
                    && mem.observedPower * 100 <= mem.peakObservedPower * 55
                    && mem.lastContactTick > 0u && tickF >= mem.lastContactTick
                    && (tickF - mem.lastContactTick) <= 1800u) {
                    vultureBonus += 1600;
                }
                // 3) Army Away / Undefended Rear (strictly fair visGrid: 0 visible defenders at room!)
                bool emptyRear = (mem.hasDiscoveredRoom && visOppPtr
                                  && isGridCellVisible(*visOppPtr, visWO, visHO, (int) tx, (int) ty)
                                  && countFairEnemyCombatNearTile(cp, *visOppPtr, visWO, visHO, (int) tx, (int) ty, 10) == 0);
                if (emptyRear) {
                    vultureBonus += 1400;
                }
                // 4) Scaled Enemy Power penalty relative to ownPower (unscouted observedPower==0 gets neutral 800!)
                int powerPen = (mem.observedPower > 0)
                               ? (int) std::min<int64_t>(2200, ((int64_t) mem.observedPower * 100 / ownPowerFfa) * 8)
                               : 800;
                // 5) Per-Enemy Anti-Headbutt Cooldown (-2600 only when another off-CD rival exists,
                //    NEVER penalizing an active elimLock target or a wounded Heart < 85%!)
                bool exemptAntiHeadbutt = (tactics.elimLockEnemyIdx == idx && tickF < tactics.elimLockUntilTick)
                                          || woundedHeartCand;
                int cdPen = 0;
                if (!exemptAntiHeadbutt && aliveHostileKeepers >= 2
                    && tickF < mem.targetCooldownUntilTick && hasOtherOffCdCandidate) {
                    cdPen = 2600;
                    ++cdSkipCount;
                }
                score = baseIntel - distPenalty + vultureBonus - powerPen - cdPen;
            } else {
                // Unchanged 2P and 4P 2v2 scoring!
                score = mem.hasDiscoveredHeart ? 140000 : (mem.hasDiscoveredRoom ? 100000 : 0);
                if (heart) {
                    int dx = (int) tx - (int) heart->x;
                    int dy = (int) ty - (int) heart->y;
                    score -= (dx * dx + dy * dy);
                }
                if (mem.observedPower > 0) {
                    score -= mem.observedPower / 12;
                }
                if (aliveHostileKeepers >= 2 && mem.hasDiscoveredRoom && visOppPtr
                    && isGridCellVisible(*visOppPtr, visWO, visHO, (int) tx, (int) ty)) {
                    int visDef = countFairEnemyCombatNearTile(cp, *visOppPtr, visWO, visHO, (int) tx, (int) ty, 10);
                    if (visDef == 0) {
                        score += 280;
                    }
                }
            }
            if (score > bestScore) {
                bestScore = score;
                bestEnemyTag = other->f0_tagId;
                bestEnemyIdx = idx;
                bestX = tx;
                bestY = ty;
                bestVultureBonus = vultureBonus;
                bestHadWoundedHeart = woundedHeartCand;
            }
        }
        if (bestEnemyIdx >= 0) {
            if (ffaVultureMode) {
                if (bestHadWoundedHeart) {
                    tactics.elimLockEnemyIdx = (int8_t) bestEnemyIdx;
                    tactics.elimLockUntilTick = std::max(tactics.elimLockUntilTick, tickF + 1200u);
                }
                if (tactics.lastMkVultureLogTick == 0u || tickF < tactics.lastMkVultureLogTick
                    || (tickF - tactics.lastMkVultureLogTick) >= 180u) {
                    tactics.lastMkVultureLogTick = tickF;
                    aiLog("[smart_ai] ffa-target-pick: player=%d tick=%u chosen=slot%d score=%d vulture=%d cdSkip=%d [mk-vulture]",
                          (int) cp->cplayer->f0_tagId, tickF, bestEnemyIdx, bestScore, bestVultureBonus, cdSkipCount);
                }
            }
            outEnemyTag = bestEnemyTag;
            outX = bestX;
            outY = bestY;
        }
        return bestEnemyIdx;
    }

    void resetFairCtaState(PlayerTactics &tactics) {
        tactics.fairCtaActive = false;
        tactics.fairCtaIsDefense = false;
        tactics.fairCtaOriginX = 0u;
        tactics.fairCtaOriginY = 0u;
        tactics.fairCtaNoEnemySinceTick = -1;
        tactics.fairCtaSawCombat = false;
        tactics.fairCtaStartTick = -1;
        tactics.fairCtaTotalOriginTick = -1;
        tactics.fairCtaStartLosses = 0;
        tactics.fairCtaStartKills = 0;
        tactics.ctaOriginLosses = 0;
        tactics.ctaOriginKills = 0;
        tactics.fairCtaTargetEnemyIdx = -1;
        tactics.rollingCtaAdvances = 0;
        tactics.lastCtaDoorTag = 0;
        tactics.lastCtaDoorHp = 0;
        tactics.lastRollingCtaX = 0;
        tactics.lastRollingCtaY = 0;
        tactics.dominantRushStuckSinceTick = -1;
        tactics.recentRollingCtaCount = 0;
        tactics.recentRollingCtaNext = 0;
        tactics.bestRollingDistToGoal = INT32_MAX;
        tactics.rollingNoProgressSteps = 0;
        tactics.rollingGoalX = 0;
        tactics.rollingGoalY = 0;
        tactics.ctaPeakEnemyEhp = 0;
        tactics.ctaPeakEnemyEhpTick = 0u;
        tactics.ctaPeakEnemyEhpKills = 0;
        tactics.cachedFrontierTick = 0u;
        tactics.cachedFrontierGoalX = 0u;
        tactics.cachedFrontierGoalY = 0u;
        tactics.cachedFrontierX = -1;
        tactics.cachedFrontierY = -1;
        tactics.cachedFrontierWalkDist = 0xFFFFu;
        for (int mi = 0; mi < 16; ++mi) {
            tactics.ctaMarchTag[mi] = 0u;
            tactics.ctaMarchStartTick[mi] = 0u;
            tactics.ctaMarchOwnTicks[mi] = 0u;
            tactics.ctaMarchLastTick[mi] = 0u;
        }
        tactics.ctaRallyArrived = 0u;
        tactics.ctaRallySumTicks = 0u;
        tactics.ctaRallyMaxTicks = 0u;
        tactics.ctaRallySlow240 = 0u;
        tactics.ctaRallyOwnWasteSum = 0u;
    }

    // v30.0 Wave E20c-3: Track CTA rally march time (ownWaste counts strictly own-floor tiles >8 from stageF!)
    // and post-CTA return-transit time without any static state.
    static void updateCtaRallyTelemetry(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                        uint32_t tick, int ctaX, int ctaY, int range) {
        if (!cp || !cp->cplayer || !cp->world) return;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int stageX = (tactics.cachedFrontierX >= 0) ? tactics.cachedFrontierX : ctaX;
        int stageY = (tactics.cachedFrontierY >= 0) ? tactics.cachedFrontierY : ctaY;
        int arriveRad = range + 2;
        bool seenSlot[16] = {};
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
            if (isUnconsciousBody(c)) continue;
            uint16_t cTag = c->f0_tagId;
            int si = -1;
            for (int k = 0; k < 16; ++k) {
                if (tactics.ctaMarchTag[k] == cTag) { si = k; seenSlot[k] = true; break; }
            }
            int cx = (int) (c->f16_pos.x >> 12);
            int cy = (int) (c->f16_pos.y >> 12);
            int dCta = std::max(std::abs(cx - ctaX), std::abs(cy - ctaY));
            if (dCta <= arriveRad || c->isInBattleFlag != 0) {
                if (si >= 0) {
                    uint32_t dt = (tick >= tactics.ctaMarchStartTick[si]) ? (tick - tactics.ctaMarchStartTick[si]) : 0u;
                    ++tactics.ctaRallyArrived;
                    tactics.ctaRallySumTicks += dt;
                    if (dt > tactics.ctaRallyMaxTicks) tactics.ctaRallyMaxTicks = dt;
                    if (dt >= 240u) ++tactics.ctaRallySlow240;
                    tactics.ctaRallyOwnWasteSum += tactics.ctaMarchOwnTicks[si];
                    tactics.ctaMarchTag[si] = 0u;
                    tactics.ctaMarchStartTick[si] = 0u;
                    tactics.ctaMarchOwnTicks[si] = 0u;
                    tactics.ctaMarchLastTick[si] = 0u;
                }
                continue;
            }
            if (cp->cplayer->hasThingInHand(cTag) || (c->stateFlags & 0x00200001u) != 0u) continue;
            if (isProtectedResearcher(cp, c) || isProtectedWorkshopCrafter(cp, c)) continue;
            if (creatureHealthPercent(c) < 60 || isWoundedRecoveryActive(cp, c)) continue;
            if (si < 0 && dCta >= 10) {
                for (int k = 0; k < 16; ++k) {
                    if (tactics.ctaMarchTag[k] == 0u) {
                        tactics.ctaMarchTag[k] = cTag;
                        tactics.ctaMarchStartTick[k] = tick;
                        tactics.ctaMarchOwnTicks[k] = 0u;
                        tactics.ctaMarchLastTick[k] = tick;
                        seenSlot[k] = true;
                        break;
                    }
                }
            } else if (si >= 0) {
                uint32_t stepDt = (tick >= tactics.ctaMarchLastTick[si])
                                  ? std::min<uint32_t>(tick - tactics.ctaMarchLastTick[si], 30u) : 0u;
                tactics.ctaMarchLastTick[si] = tick;
                int dStage = std::max(std::abs(cx - stageX), std::abs(cy - stageY));
                if (dStage > 8 && cp->world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) {
                    dk2::MyMapElement *me = cp->world->v_getMapElem(cx, cy);
                    if (me && (me->_playerIdFFF & 0x0FFFu) == myTag) {
                        tactics.ctaMarchOwnTicks[si] += stepDt;
                    }
                }
            }
        }
        for (int k = 0; k < 16; ++k) {
            if (tactics.ctaMarchTag[k] != 0u && !seenSlot[k]) {
                tactics.ctaMarchTag[k] = 0u;
                tactics.ctaMarchStartTick[k] = 0u;
                tactics.ctaMarchOwnTicks[k] = 0u;
                tactics.ctaMarchLastTick[k] = 0u;
            }
        }
    }

    static void flushCtaRallyAndSeedReturn(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!cp || !cp->cplayer || !cp->world) return;
        if (tactics.ctaRallyArrived > 0u) {
            uint32_t avgT = tactics.ctaRallySumTicks / tactics.ctaRallyArrived;
            uint32_t ownWasteAvg = tactics.ctaRallyOwnWasteSum / tactics.ctaRallyArrived;
            aiLog("[smart_ai] cta-rally-time: player=%d tick=%u arrived=%u avg=%ut max=%ut slow240=%u ownWaste=%ut",
                  (int) cp->cplayer->f0_tagId, tick, tactics.ctaRallyArrived, avgT,
                  tactics.ctaRallyMaxTicks, tactics.ctaRallySlow240, ownWasteAvg);
            tactics.ctaRallyArrived = 0u;
            tactics.ctaRallySumTicks = 0u;
            tactics.ctaRallyMaxTicks = 0u;
            tactics.ctaRallySlow240 = 0u;
            tactics.ctaRallyOwnWasteSum = 0u;
        }
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (!heart || heart->x == 0 || heart->y == 0) return;
        uint16_t myTag = cp->cplayer->f0_tagId;
        for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
            if (isUnconsciousBody(c) || c->isInBattleFlag != 0) continue;
            int cx = (int) (c->f16_pos.x >> 12);
            int cy = (int) (c->f16_pos.y >> 12);
            int dHeart = std::max(std::abs(cx - (int) heart->x), std::abs(cy - (int) heart->y));
            if (dHeart < 14) continue;
            if (cp->world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(cx, cy);
                if (me && (me->_playerIdFFF & 0x0FFFu) == myTag && (me->_roomIdFFF & 0x0FFFu) != 0u) continue;
            }
            bool dup = false;
            int freeSlot = -1;
            for (int k = 0; k < 16; ++k) {
                if (tactics.retMarchTag[k] == c->f0_tagId) { dup = true; break; }
                if (freeSlot < 0 && tactics.retMarchTag[k] == 0u) freeSlot = k;
            }
            if (!dup && freeSlot >= 0) {
                tactics.retMarchTag[freeSlot] = c->f0_tagId;
                tactics.retMarchStartTick[freeSlot] = tick;
            }
        }
    }

    static void tickReturnTransitTelemetry(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->cplayer || !cp->world) return;
        PlayerTactics *tactics = findTactics(cp);
        if (!tactics) return;
        bool anyRet = false;
        for (int k = 0; k < 16; ++k) {
            if (tactics->retMarchTag[k] != 0u) { anyRet = true; break; }
        }
        if (!anyRet && tactics->retTransitArrived == 0u) return;
        uint32_t tick = cp->world->getGameTick();
        if (tactics->retTransitLastPollTick != 0u && tick >= tactics->retTransitLastPollTick
            && (tick - tactics->retTransitLastPollTick) < 15u) {
            return;
        }
        tactics->retTransitLastPollTick = tick;
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        uint16_t myTag = cp->cplayer->f0_tagId;
        int remaining = 0;
        for (int k = 0; k < 16; ++k) {
            uint16_t rTag = tactics->retMarchTag[k];
            if (rTag == 0u) continue;
            uint32_t stT = tactics->retMarchStartTick[k];
            if (rTag >= 4096u || !dk2::sceneObjectsPresent[rTag] || tick < stT || (tick - stT) > 900u) {
                tactics->retMarchTag[k] = 0u;
                tactics->retMarchStartTick[k] = 0u;
                continue;
            }
            dk2::CCreature *c = (dk2::CCreature *) dk2::sceneObjects[rTag];
            if (!c || !isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)
                || isUnconsciousBody(c) || c->isInBattleFlag != 0) {
                tactics->retMarchTag[k] = 0u;
                tactics->retMarchStartTick[k] = 0u;
                continue;
            }
            int cx = (int) (c->f16_pos.x >> 12);
            int cy = (int) (c->f16_pos.y >> 12);
            bool homeNow = (heart && heart->x > 0 && heart->y > 0
                            && std::max(std::abs(cx - (int) heart->x), std::abs(cy - (int) heart->y)) <= 10);
            if (!homeNow && cp->world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(cx, cy);
                if (me && (me->_playerIdFFF & 0x0FFFu) == myTag && (me->_roomIdFFF & 0x0FFFu) != 0u) {
                    homeNow = true;
                }
            }
            if (homeNow) {
                uint32_t dt = tick - stT;
                ++tactics->retTransitArrived;
                tactics->retTransitSumTicks += dt;
                if (dt > tactics->retTransitMaxTicks) tactics->retTransitMaxTicks = dt;
                if (dt >= 180u) ++tactics->retTransitSlow180;
                tactics->retMarchTag[k] = 0u;
                tactics->retMarchStartTick[k] = 0u;
            } else {
                ++remaining;
            }
        }
        if (tactics->retTransitArrived >= 8u || (remaining == 0 && tactics->retTransitArrived >= 3u)) {
            uint32_t avgR = tactics->retTransitSumTicks / tactics->retTransitArrived;
            aiLog("[smart_ai] return-transit-time: player=%d tick=%u arrived=%u avg=%ut max=%ut slow180=%u",
                  (int) myTag, tick, tactics->retTransitArrived, avgR,
                  tactics->retTransitMaxTicks, tactics->retTransitSlow180);
            tactics->retTransitArrived = 0u;
            tactics->retTransitSumTicks = 0u;
            tactics->retTransitMaxTicks = 0u;
            tactics->retTransitSlow180 = 0u;
        }
    }

    // v31.0 Wave E10a-1 ([V30-06a]): Unified Frontier-Ferry SSOT!
    // Reverse 4-connected BFS from (goalX, goalY) strictly over visGrid-visible walkable tiles (maxSteps <= 72),
    // zero heap allocations (reuses navCostScratch + bfsQueueScratch AFTER warming getHeartConnectedGrid),
    // 15-tick cache with live safety re-validation on hit. Fixes silent clamp(18, 1, 12) cutoff in computeLocalWalkDist!
    bool findFurthestSafeOwnFrontierTileToward(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH,
        int goalX, int goalY, int maxWalkSteps,
        int &outX, int &outY, int &outWalkDist
    ) {
        outX = -1;
        outY = -1;
        outWalkDist = 0xFFFF;
        if (!cp || !cp->world || !cp->cplayer || visGrid.empty()) return false;
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (mapW <= 4 || mapH <= 4 || goalX < 2 || goalY < 2 || goalX >= mapW - 2 || goalY >= mapH - 2) {
            return false;
        }
        int clampedMax = std::clamp(maxWalkSteps, 1, 72);
        uint32_t tick = cp->world->getGameTick();
        uint16_t myTag = cp->cplayer->f0_tagId;

        // 15-tick cache lookup with live safety re-validation (0 stale tile if enemy/Reaper moved in!)
        if (tactics.cachedFrontierTick != 0u
            && tick >= tactics.cachedFrontierTick
            && (tick - tactics.cachedFrontierTick) < 15u
            && (int) tactics.cachedFrontierGoalX == goalX
            && (int) tactics.cachedFrontierGoalY == goalY) {
            if (tactics.cachedFrontierX < 0 || tactics.cachedFrontierY < 0) {
                return false;  // Cached miss within 15t
            }
            if ((int) tactics.cachedFrontierWalkDist <= clampedMax) {
                int cx = (int) tactics.cachedFrontierX;
                int cy = (int) tactics.cachedFrontierY;
                if (cx >= 2 && cy >= 2 && cx < mapW - 2 && cy < mapH - 2) {
                    dk2::MyMapElement *cme = cp->world->v_getMapElem(cx, cy);
                    if (cme && (cme->_playerIdFFF & 0x0FFFu) == myTag && !cme->sub_454110()
                        && !isTileInCombatPitRoom(cp->world, cx, cy)
                        && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, cx, cy, 3) == 0
                        && !isVisibleEnemyReaperNear(cp, visGrid, visW, visH, cx, cy, 8)) {
                        outX = cx;
                        outY = cy;
                        outWalkDist = (int) tactics.cachedFrontierWalkDist;
                        return true;
                    }
                }
            }
        }

        // CRITICAL: Warm getHeartConnectedGrid BEFORE touching tactics.bfsQueueScratch / tactics.navCostScratch!
        const std::vector<uint8_t> *hcGrid = getHeartConnectedGrid(cp, false);
        const int nCells = mapW * mapH;
        if (!hcGrid || (int) hcGrid->size() < nCells) return false;

        // Pre-collect visible hazards (enemy traps & enemy lava bridges) + visible locked/hostile doors on stack (100% visGrid-only!)
        struct FrontierHazard {
            int16_t x = 0;
            int16_t y = 0;
            uint8_t kind = 0;  // 1 = visible enemy trap, 2 = visible enemy lava bridge
        };
        FrontierHazard fHazards[32];
        int fHazardCnt = 0;
        uint16_t fDoorX[64] = {};
        uint16_t fDoorY[64] = {};
        int fDoorCnt = 0;
        int plGuardN4 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardN4 < 32; ++plGuardN4) {
            auto *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextP = other->nextIdx;
            pTag = (nextP == pTag) ? 0u : nextP;
            if (other->status != 0) continue;
            bool isHostile = (other != cp->cplayer && isHostileKeeperId(cp, other->f0_tagId));
            // Locked own doors & visible hostile doors block corridor BFS
            if (fDoorCnt < 64 && (other == cp->cplayer || (other->f0_tagId != dk2::g_neutralPlayerId))) {
                uint16_t dTag = (uint16_t) other->ownedDoor_first;
                for (int dg = 0; dg < 128 && dTag > 0u && dTag < 4096u && fDoorCnt < 64; ++dg) {
                    auto *dr = (dk2::CDoor *) getSceneObjectSafe(dTag);
                    if (!dr) break;
                    uint16_t nextD = dr->fC_playerNodeY;
                    if (dr->blueprint == 0 && dr->f3C_health > 0) {
                        int drX = (int) (dr->f16_pos.x >> 12);
                        int drY = (int) (dr->f16_pos.y >> 12);
                        bool hostileD = (dr->f24_playerId != myTag && dr->f24_playerId != dk2::g_neutralPlayerId);
                        if (std::max(std::abs(drX - goalX), std::abs(drY - goalY)) <= clampedMax
                            && (hostileD ? isGridCellVisible(visGrid, visW, visH, drX, drY)
                                         : (dr->doorLock != 0))) {
                            fDoorX[fDoorCnt] = (uint16_t) drX;
                            fDoorY[fDoorCnt] = (uint16_t) drY;
                            ++fDoorCnt;
                        }
                    }
                    if (nextD == dTag) break;
                    dTag = nextD;
                }
            }
            if (!isHostile || fHazardCnt >= 32) continue;
            uint16_t tTag = (uint16_t) other->ownedTrap_first;
            for (int tg = 0; tg < 128 && tTag > 0u && tTag < 4096u && fHazardCnt < 32; ++tg) {
                auto *trap = (dk2::CTrap *) getSceneObjectSafe(tTag);
                if (!trap) break;
                uint16_t nextT = trap->fC_playerNodeY;
                if (trap->f3C_health > 0) {
                    int tx = (int) (trap->f16_pos.x >> 12);
                    int ty = (int) (trap->f16_pos.y >> 12);
                    if (isGridCellVisible(visGrid, visW, visH, tx, ty)) {
                        uint8_t tt = trap->typeId;
                        bool physVis = (tt == 2 || tt == 3 || tt == 5 || tt == 6 || tt == 7 || tt == 8 || tt == 16);
                        bool triggered = (trap->triggeringCreature != 0 || trap->triggeringTime != 0 || trap->rechargeAtTime > 0);
                        if (physVis || triggered) {
                            fHazards[fHazardCnt++] = {(int16_t) tx, (int16_t) ty, 1u};
                        }
                    }
                }
                if (nextT == tTag) break;
                tTag = nextT;
            }
            uint16_t rTag = other->roomList;
            for (int rg = 0; rg < 128 && isValidRoomTag(rTag) && fHazardCnt < 32; ++rg) {
                auto *rm = (dk2::CRoom *) dk2::sceneObjects[rTag];
                uint16_t nextR = rm->playerRoomListNodeY;
                if (!rm->destroyed && !rm->beingDeleted && rm->playerId != myTag
                    && (rm->typeId == CRoom_typeId_WoodenBridge || rm->typeId == CRoom_typeId__StoneBridge)) {
                    int bx = (int) rm->centrePos.x;
                    int by = (int) rm->centrePos.y;
                    if (bx >= 2 && by >= 2 && bx < mapW - 2 && by < mapH - 2
                        && isGridCellVisible(visGrid, visW, visH, bx, by)) {
                        int adjLava = 0;
                        constexpr int kLD[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                        for (int d = 0; d < 4; ++d) {
                            dk2::MyMapElement *nme = cp->world->v_getMapElem(bx + kLD[d][0], by + kLD[d][1]);
                            if (nme && nme->arr6DA4A8_idx == kTerrainLava) ++adjLava;
                        }
                        if (adjLava >= 2) {
                            fHazards[fHazardCnt++] = {(int16_t) bx, (int16_t) by, 2u};
                        }
                    }
                }
                if (nextR == rTag) break;
                rTag = nextR;
            }
        }

        auto fDoorBlocked = [&](int x, int y) -> bool {
            for (int i = 0; i < fDoorCnt; ++i) {
                if ((int) fDoorX[i] == x && (int) fDoorY[i] == y) return true;
            }
            return false;
        };
        auto fTileHazard = [&](int x, int y) -> int {
            int pen = 0;
            for (int i = 0; i < fHazardCnt; ++i) {
                int d = std::max(std::abs(x - (int) fHazards[i].x), std::abs(y - (int) fHazards[i].y));
                if (fHazards[i].kind == 2u && d <= 1) pen += 200;
                else if (fHazards[i].kind == 1u && d <= 2) pen += 40;
            }
            return pen;
        };
        auto isWalkablePass = [&](int x, int y) -> bool {
            if (x < 2 || y < 2 || x >= mapW - 2 || y >= mapH - 2) return false;
            if (!isGridCellVisible(visGrid, visW, visH, x, y)) return false;
            if (fDoorBlocked(x, y)) return false;
            dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
            if (!me || me->sub_454110()) return false;
            dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
            if (isTerrainWalkableFloor(td)) return true;
            uint16_t rt = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
            if (rt != 0u && isValidRoomTag(rt)) {
                const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rt];
                if (br && !br->destroyed && !br->beingDeleted
                    && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                    return true;
                }
            }
            return false;
        };

        std::vector<uint16_t> &dist = tactics.navCostScratch;
        dist.assign((size_t) nCells, 0xFFFFu);
        std::vector<int> &q = tactics.bfsQueueScratch;
        q.clear();
        if ((int) q.capacity() < std::min(nCells, 4096)) {
            q.reserve((size_t) std::min(nCells, 4096));
        }

        constexpr int kD4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        if (isWalkablePass(goalX, goalY)) {
            int gIdx = goalY * mapW + goalX;
            dist[gIdx] = 0u;
            q.push_back(gIdx);
        } else {
            // Goal is a wall/door/CombatPit: seed reverse BFS from walkable visible 4-neighbors at dist=1
            for (int d = 0; d < 4; ++d) {
                int nx = goalX + kD4[d][0];
                int ny = goalY + kD4[d][1];
                if (isWalkablePass(nx, ny)) {
                    int nIdx = ny * mapW + nx;
                    if (dist[nIdx] == 0xFFFFu) {
                        dist[nIdx] = 1u;
                        q.push_back(nIdx);
                    }
                }
            }
        }

        size_t head = 0;
        while (head < q.size()) {
            int curIdx = q[head++];
            int cx = curIdx % mapW;
            int cy = curIdx / mapW;
            uint16_t cd = dist[curIdx];

            if (cd >= 2u) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(cx, cy);
                if (me && (me->_playerIdFFF & 0x0FFFu) == myTag && !me->sub_454110()
                    && (*hcGrid)[curIdx] != 0
                    && !isTileInCombatPitRoom(cp->world, cx, cy)
                    && fTileHazard(cx, cy) == 0
                    && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, cx, cy, 3) == 0
                    && !isVisibleEnemyReaperNear(cp, visGrid, visW, visH, cx, cy, 8)) {
                    // Reject own 1-tile lava bridge (lava on >= 2 orthogonal sides)
                    bool onLavaBridge = false;
                    uint16_t rt = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                    if (rt != 0u && isValidRoomTag(rt)) {
                        const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rt];
                        if (br && !br->destroyed
                            && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                            int adjL = 0;
                            for (int d = 0; d < 4; ++d) {
                                dk2::MyMapElement *lme = cp->world->v_getMapElem(cx + kD4[d][0], cy + kD4[d][1]);
                                if (lme && lme->arr6DA4A8_idx == kTerrainLava) ++adjL;
                            }
                            if (adjL >= 2) onLavaBridge = true;
                        }
                    }
                    if (!onLavaBridge) {
                        tactics.cachedFrontierTick = tick;
                        tactics.cachedFrontierGoalX = (uint16_t) goalX;
                        tactics.cachedFrontierGoalY = (uint16_t) goalY;
                        tactics.cachedFrontierX = (int16_t) cx;
                        tactics.cachedFrontierY = (int16_t) cy;
                        tactics.cachedFrontierWalkDist = cd;
                        outX = cx;
                        outY = cy;
                        outWalkDist = (int) cd;
                        return true;
                    }
                }
            }

            if ((int) cd >= clampedMax) continue;
            uint16_t nd = (uint16_t) (cd + 1u);
            for (int d = 0; d < 4; ++d) {
                int nx = cx + kD4[d][0];
                int ny = cy + kD4[d][1];
                if (nx < 2 || ny < 2 || nx >= mapW - 2 || ny >= mapH - 2) continue;
                int nIdx = ny * mapW + nx;
                if (dist[nIdx] != 0xFFFFu) continue;
                if (!isWalkablePass(nx, ny)) continue;
                dist[nIdx] = nd;
                q.push_back(nIdx);
            }
        }

        tactics.cachedFrontierTick = tick;
        tactics.cachedFrontierGoalX = (uint16_t) goalX;
        tactics.cachedFrontierGoalY = (uint16_t) goalY;
        tactics.cachedFrontierX = -1;
        tactics.cachedFrontierY = -1;
        tactics.cachedFrontierWalkDist = 0xFFFFu;
        return false;
    }

    // v30.0 Wave E17-4/E17-5/E17-6/E17-7: Zero-alloc bounded BFS over fair visible open walkable tiles
    // (reuses tactics.navCostScratch + tactics.bfsQueueScratch; warm getHeartConnectedGrid BEFORE calling if needed!).
    void computeFairLocalWalkBfs(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH,
        const int *seedX, const int *seedY, int seedCount,
        int maxDist, int &outMapW, int &outMapH) {
        outMapW = 0;
        outMapH = 0;
        if (!cp || !cp->world || !cp->cplayer || !seedX || !seedY || seedCount <= 0) return;
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (mapW <= 4 || mapH <= 4 || mapW > 256 || mapH > 256) return;
        outMapW = mapW;
        outMapH = mapH;
        const int nCells = mapW * mapH;
        const int clampedMax = std::clamp(maxDist, 1, 96);
        const uint16_t myTag = cp->cplayer->f0_tagId;

        auto isPassableFair = [&](int x, int y) -> bool {
            if (x < 1 || y < 1 || x >= mapW - 1 || y >= mapH - 1) return false;
            dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
            if (!me) return false;
            uint16_t own = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
            if (own != myTag && !isGridCellVisible(visGrid, visW, visH, x, y)) return false;
            if (me->sub_454110()) {
                // Allow walking over room props (beds/gold/lair/heart/etc.), block solid closed doors/walls
                uint16_t rt = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                if (rt == 0u) return false;
            }
            dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
            if (isTerrainWalkableFloor(td)) return true;
            uint16_t rt = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
            if (rt != 0u && isValidRoomTag(rt)) {
                const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rt];
                if (br && !br->destroyed && !br->beingDeleted
                    && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                    return true;
                }
            }
            return false;
        };

        std::vector<uint16_t> &dist = tactics.navCostScratch;
        dist.assign((size_t) nCells, 0xFFFFu);
        std::vector<int> &q = tactics.bfsQueueScratch;
        q.clear();
        if ((int) q.capacity() < std::min(nCells, 4096)) {
            q.reserve((size_t) std::min(nCells, 4096));
        }

        constexpr int kD4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (int si = 0; si < seedCount; ++si) {
            int sx = seedX[si];
            int sy = seedY[si];
            if (sx < 1 || sy < 1 || sx >= mapW - 1 || sy >= mapH - 1) continue;
            if (isPassableFair(sx, sy)) {
                int idx = sy * mapW + sx;
                if (dist[idx] != 0u) {
                    dist[idx] = 0u;
                    q.push_back(idx);
                }
            } else {
                for (int d = 0; d < 4; ++d) {
                    int nx = sx + kD4[d][0];
                    int ny = sy + kD4[d][1];
                    if (isPassableFair(nx, ny)) {
                        int nIdx = ny * mapW + nx;
                        if (dist[nIdx] > 1u) {
                            dist[nIdx] = 1u;
                            q.push_back(nIdx);
                        }
                    }
                }
            }
        }

        size_t head = 0;
        while (head < q.size()) {
            int curIdx = q[head++];
            uint16_t cd = dist[curIdx];
            if ((int) cd >= clampedMax) continue;
            int cx = curIdx % mapW;
            int cy = curIdx / mapW;
            uint16_t nd = (uint16_t) (cd + 1u);
            for (int d = 0; d < 4; ++d) {
                int nx = cx + kD4[d][0];
                int ny = cy + kD4[d][1];
                if (nx < 1 || ny < 1 || nx >= mapW - 1 || ny >= mapH - 1) continue;
                int nIdx = ny * mapW + nx;
                if (dist[nIdx] <= nd) continue;
                if (!isPassableFair(nx, ny)) continue;
                dist[nIdx] = nd;
                q.push_back(nIdx);
            }
        }
    }

    // Stack-only 29x29 bounded local BFS (maxDist <= 14) — zero heap alloc, never touches tactics scratch buffers!
    int fairBoundedLocalWalkDist(
        dk2::MyComputerPlayer *cp,
        const std::vector<uint8_t> &visGrid, int visW, int visH,
        int sx, int sy, int gx, int gy, int maxDist) {
        if (!cp || !cp->world || !cp->cplayer) return 0xFFFF;
        const int lim = std::clamp(maxDist, 1, 14);
        int manh = std::abs(gx - sx) + std::abs(gy - sy);
        if (manh == 0) return 0;
        if (manh > lim) return 0xFFFF;
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (mapW <= 4 || mapH <= 4) return 0xFFFF;
        const uint16_t myTag = cp->cplayer->f0_tagId;

        constexpr int kSpan = 29;
        uint8_t dGrid[kSpan * kSpan];
        std::memset(dGrid, 0xFF, sizeof(dGrid));
        int16_t qx[kSpan * kSpan];
        int16_t qy[kSpan * kSpan];
        int qHead = 0, qTail = 0;

        auto isPass = [&](int x, int y) -> bool {
            if (x < 1 || y < 1 || x >= mapW - 1 || y >= mapH - 1) return false;
            dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
            if (!me) return false;
            uint16_t own = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
            if (own != myTag && !isGridCellVisible(visGrid, visW, visH, x, y)) return false;
            if (me->sub_454110() && (me->_roomIdFFF & 0x0FFFu) == 0u) return false;
            dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
            if (isTerrainWalkableFloor(td)) return true;
            uint16_t rt = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
            if (rt != 0u && isValidRoomTag(rt)) {
                const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rt];
                if (br && !br->destroyed && !br->beingDeleted
                    && (br->typeId == CRoom_typeId_WoodenBridge || br->typeId == CRoom_typeId__StoneBridge)) {
                    return true;
                }
            }
            return false;
        };

        const int ox = sx - 14;
        const int oy = sy - 14;
        dGrid[14 * kSpan + 14] = 0u;
        qx[qTail] = (int16_t) sx;
        qy[qTail] = (int16_t) sy;
        ++qTail;

        constexpr int kD4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        while (qHead < qTail) {
            int cx = qx[qHead];
            int cy = qy[qHead];
            ++qHead;
            uint8_t cd = dGrid[(cy - oy) * kSpan + (cx - ox)];
            if ((int) cd >= lim) continue;
            uint8_t nd = (uint8_t) (cd + 1u);
            for (int d = 0; d < 4; ++d) {
                int nx = cx + kD4[d][0];
                int ny = cy + kD4[d][1];
                int lx = nx - ox;
                int ly = ny - oy;
                if (lx < 0 || ly < 0 || lx >= kSpan || ly >= kSpan) continue;
                if (nx == gx && ny == gy) {
                    return (int) nd;
                }
                uint8_t &cell = dGrid[ly * kSpan + lx];
                if (cell <= nd) continue;
                if (!isPass(nx, ny)) continue;
                cell = nd;
                qx[qTail] = (int16_t) nx;
                qy[qTail] = (int16_t) ny;
                ++qTail;
            }
        }
        return 0xFFFF;
    }

    // v30.0 Wave E17-7 (Lair-Ambush-Before-Heart — strictly 100% Fair visGrid-only, 3 hard stop-cranes!):
    // Before pushing an enemy Heart (>=45% HP), ambush a visible reachable enemy Lair holding >=3 (or >=35% power)
    // sleeping/wounded fighters within BFS<=16 & bfsToLair <= bfsToHeart + 6 (never diverting from a winning Heart kill!).
    static bool tryFindFairLairAmbushTarget(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH,
        uint32_t tick, int refX, int refY, int enemyHeartX, int enemyHeartY,
        uint16_t &outLairX, uint16_t &outLairY, int &outSleepers,
        int &outBfsLair, int &outBfsHeart, int &outEnHeartHpPct) {
        outLairX = 0;
        outLairY = 0;
        outSleepers = 0;
        outBfsLair = 999;
        outBfsHeart = 999;
        outEnHeartHpPct = 100;
        if (!cp || !cp->world || !cp->cplayer) return false;
        if (tactics.situation.heartInDanger || isPeaceTruceActive(tick)) return false;
        if (enemyHeartX <= 2 || enemyHeartY <= 2) return false;
        const uint16_t myTag = cp->cplayer->f0_tagId;

        // Identify the visible enemy Keeper owning (enemyHeartX, enemyHeartY) strictly via visGrid / map element
        uint16_t enemyTag = 0u;
        int enemyHeartHpPct = 100;
        if (isGridCellVisible(visGrid, visW, visH, enemyHeartX, enemyHeartY)) {
            dk2::MyMapElement *hme = cp->world->v_getMapElem(enemyHeartX, enemyHeartY);
            if (hme) {
                uint16_t hOwn = (uint16_t) (hme->_playerIdFFF & 0x0FFFu);
                if (hOwn > 0u && hOwn != myTag && isHostileKeeperId(cp, hOwn)) {
                    enemyTag = hOwn;
                }
                uint16_t hrTag = (uint16_t) (hme->_roomIdFFF & 0x0FFFu);
                if (isValidRoomTag(hrTag)) {
                    const dk2::CRoom *hRm = (const dk2::CRoom *) dk2::sceneObjects[hrTag];
                    if (hRm && !hRm->destroyed && !hRm->beingDeleted && hRm->typeId == CRoom_typeId_DungeonHeart) {
                        int hMax = 4000;
                        int hCur = readDungeonHeartCrystalHealth(hRm, hMax);
                        enemyHeartHpPct = (hCur <= 0) ? 0 : std::clamp((int) ((int64_t) hCur * 100 / std::max(1, hMax)), 0, 100);
                    }
                }
            }
        }
        outEnHeartHpPct = enemyHeartHpPct;
        // Stop-Crane (a): NEVER divert from an enemy Heart below 45% HP!
        if (enemyHeartHpPct < 45) {
            if (tactics.lairAmbushRoomTag != 0u) {
                tactics.lairAmbushRoomTag = 0u;
                tactics.lairAmbushUntilTick = 0u;
            }
            return false;
        }

        // Stop-Crane (b): NEVER divert if our force at enemy Heart already has >= 2.2x visible enemy defenders!
        int64_t ownNearHeartPwr = 0;
        for (dk2::CCreature *oc : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(oc) || isUnconsciousBody(oc) || oc->f3C_health <= 0) continue;
            int ox = (int) (oc->f16_pos.x >> 12), oy = (int) (oc->f16_pos.y >> 12);
            if (std::max(std::abs(ox - enemyHeartX), std::abs(oy - enemyHeartY)) <= 10) {
                ownNearHeartPwr += std::max(50, defenceFor(oc));
            }
        }
        int64_t visDefAtHeartPwr = 0;
        int64_t totalVisEnemyPwr = 0;
        int plGuardL = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList;
             pTag != 0 && pTag < 4096u && dk2::sceneObjectsPresent[pTag] && plGuardL < 32;
             ++plGuardL) {
            auto *op = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!op) break;
            uint16_t nextP = op->nextIdx;
            if (op->f0_tagId != myTag && op->status == 0 && isHostileKeeperId(cp, op->f0_tagId)
                && (enemyTag == 0u || op->f0_tagId == enemyTag)) {
                forEachOwnedCreatureSafe(op, [&](dk2::CCreature *ec) -> bool {
                    if (!isLivingCombatCreature(ec) || isUnconsciousBody(ec) || ec->f3C_health <= 0) return true;
                    if ((ec->stateFlags & 0x00200001u) != 0u || isEnemyHiddenOrCaptive(ec)) return true;
                    int ex = (int) (ec->f16_pos.x >> 12), ey = (int) (ec->f16_pos.y >> 12);
                    if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) return true;
                    int64_t ep = std::max(50, defenceFor(ec));
                    totalVisEnemyPwr += ep;
                    if (std::max(std::abs(ex - enemyHeartX), std::abs(ey - enemyHeartY)) <= 10) {
                        visDefAtHeartPwr += ep;
                    }
                    return true;
                });
            }
            if (nextP == pTag) break;
            pTag = nextP;
        }
        if (ownNearHeartPwr > 0 && ownNearHeartPwr * 10 >= visDefAtHeartPwr * 22) {
            return false;
        }

        auto countVisibleLairTargets = [&](const dk2::CRoom *lairRm, int &outTotalLive, int64_t &outTargetPwr) -> int {
            outTotalLive = 0;
            outTargetPwr = 0;
            if (!lairRm || lairRm->destroyed || lairRm->beingDeleted || lairRm->typeId != kRoomLair) return 0;
            auto *ownerPl = (dk2::CPlayer *) getSceneObjectSafe(lairRm->playerId);
            if (!ownerPl || ownerPl->status != 0) return 0;
            int sleepers = 0;
            forEachOwnedCreatureSafe(ownerPl, [&](dk2::CCreature *ec) -> bool {
                if (!isLivingCombatCreature(ec) || isUnconsciousBody(ec) || ec->f3C_health <= 0) return true;
                if ((ec->stateFlags & 0x00200001u) != 0u || isEnemyHiddenOrCaptive(ec)) return true;
                int ex = (int) (ec->f16_pos.x >> 12), ey = (int) (ec->f16_pos.y >> 12);
                if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) return true;
                bool inLair = creatureIsInRoom(cp, ec, lairRm);
                if (!inLair) return true;
                ++outTotalLive;
                int hpPct = creatureHealthPercent(ec);
                int jobSt = ec->cstate.fun_478050();
                if (hpPct < 65 || jobSt == 10 /*Sleep*/ || ec->isInBattleFlag == 0) {
                    ++sleepers;
                    outTargetPwr += std::max(50, defenceFor(ec));
                }
                return true;
            });
            return sleepers;
        };

        // Active hysteresis check (commit 240..360t; early exit once <= 1 live visible enemy remains in Lair!)
        if (tactics.lairAmbushRoomTag != 0u && tick < tactics.lairAmbushUntilTick) {
            if (isValidRoomTag(tactics.lairAmbushRoomTag)) {
                const dk2::CRoom *actRm = (const dk2::CRoom *) dk2::sceneObjects[tactics.lairAmbushRoomTag];
                if (actRm && !actRm->destroyed && !actRm->beingDeleted && actRm->typeId == kRoomLair
                    && isHostileKeeperId(cp, actRm->playerId)
                    && isGridCellVisible(visGrid, visW, visH, (int) actRm->centrePos.x, (int) actRm->centrePos.y)
                    && isTileReachableByOpenGrid(cp, visGrid, visW, visH, actRm->centrePos.x, actRm->centrePos.y)) {
                    int liveInAct = 0;
                    int64_t pwrAct = 0;
                    int slAct = countVisibleLairTargets(actRm, liveInAct, pwrAct);
                    if (liveInAct > 1) {
                        outLairX = actRm->centrePos.x;
                        outLairY = actRm->centrePos.y;
                        outSleepers = std::max(slAct, liveInAct);
                        outBfsLair = 0;
                        outBfsHeart = 0;
                        return true;
                    }
                }
            }
            // Early exit -> clear lock & arm 900u cooldown so Rolling CTA advances straight onto enemy Heart!
            tactics.lairAmbushRoomTag = 0u;
            tactics.lairAmbushUntilTick = 0u;
            tactics.lairAmbushCooldownUntil = std::max(tactics.lairAmbushCooldownUntil, tick + 900u);
            return false;
        }

        if (tick < tactics.lairAmbushCooldownUntil) return false;

        // Warm heart-connected grid before running BFS in navCostScratch
        (void) getHeartConnectedGrid(cp);
        int bfsW = 0, bfsH = 0;
        computeFairLocalWalkBfs(cp, tactics, visGrid, visW, visH, &refX, &refY, 1, 32, bfsW, bfsH);
        if (bfsW <= 0 || bfsH <= 0 || (int) tactics.navCostScratch.size() < bfsW * bfsH) return false;
        uint16_t rawBfsHeart = tactics.navCostScratch[enemyHeartY * bfsW + enemyHeartX];
        int bfsToHeart = (rawBfsHeart == 0xFFFFu) ? 32 : (int) rawBfsHeart;

        const dk2::CRoom *bestLair = nullptr;
        int bestLairScore = INT32_MIN;
        int bestSleepers = 0;
        int bestBfsL = 999;

        int plGuardR = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList;
             pTag != 0 && pTag < 4096u && dk2::sceneObjectsPresent[pTag] && plGuardR < 32;
             ++plGuardR) {
            auto *op = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!op) break;
            uint16_t nextP = op->nextIdx;
            if (op->f0_tagId != myTag && op->status == 0 && isHostileKeeperId(cp, op->f0_tagId)
                && (enemyTag == 0u || op->f0_tagId == enemyTag)) {
                uint16_t rt = op->roomList;
                for (int rg = 0; rg < 128 && isValidRoomTag(rt); ++rg) {
                    const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[rt];
                    if (!rm) break;
                    uint16_t nextRt = rm->playerRoomListNodeY;
                    if (!rm->destroyed && !rm->beingDeleted && rm->typeId == kRoomLair
                        && rm->centrePos.x > 2 && rm->centrePos.y > 2
                        && (int) rm->centrePos.x < bfsW - 2 && (int) rm->centrePos.y < bfsH - 2
                        && isGridCellVisible(visGrid, visW, visH, (int) rm->centrePos.x, (int) rm->centrePos.y)) {
                        uint16_t rawBfsL = tactics.navCostScratch[(int) rm->centrePos.y * bfsW + (int) rm->centrePos.x];
                        // Stop-Crane (c): bfsToLair <= 16 AND bfsToLair <= bfsToHeart + 6!
                        if (rawBfsL != 0xFFFFu && (int) rawBfsL <= 16 && (int) rawBfsL <= bfsToHeart + 6
                            && !isCtaTargetBlocked(tactics, rm->centrePos.x, rm->centrePos.y, tick)
                            && isTileReachableByOpenGrid(cp, visGrid, visW, visH, rm->centrePos.x, rm->centrePos.y)) {
                            int liveL = 0;
                            int64_t pwrL = 0;
                            int sl = countVisibleLairTargets(rm, liveL, pwrL);
                            bool meetsQuota = (sl >= 3) || (sl >= 2 && totalVisEnemyPwr > 0 && pwrL * 100 >= totalVisEnemyPwr * 35);
                            if (meetsQuota) {
                                int sc = sl * 120 + (int) (pwrL / 40) - (int) rawBfsL * 12;
                                if (sc > bestLairScore) {
                                    bestLairScore = sc;
                                    bestLair = rm;
                                    bestSleepers = sl;
                                    bestBfsL = (int) rawBfsL;
                                }
                            }
                        }
                    }
                    if (nextRt == rt) break;
                    rt = nextRt;
                }
            }
            if (nextP == pTag) break;
            pTag = nextP;
        }

        if (!bestLair) return false;
        tactics.lairAmbushRoomTag = bestLair->f0_tagId;
        tactics.lairAmbushUntilTick = tick + 300u;
        tactics.lairAmbushCooldownUntil = tick + 900u;
        outLairX = bestLair->centrePos.x;
        outLairY = bestLair->centrePos.y;
        outSleepers = bestSleepers;
        outBfsLair = bestBfsL;
        outBfsHeart = bfsToHeart;
        aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u lair-ambush roomTag=%u at (%u,%u) "
              "sleepers=%d bfsLair=%d bfsHeart=%d enHeartHp=%d%% [e17-lair-ambush]",
              (int) myTag, tick, (unsigned) bestLair->f0_tagId,
              (unsigned) outLairX, (unsigned) outLairY,
              bestSleepers, bestBfsL, bfsToHeart, enemyHeartHpPct);
        return true;
    }

    void clearBlockedAttackTarget(dk2::MyComputerPlayer *cp, PlayerTactics &tactics) {
        tactics.fairCtaTargetX = 0;
        tactics.fairCtaTargetY = 0;
        if (cp) {
            if (tactics.fairCtaTargetEnemyIdx >= 0 && tactics.fairCtaTargetEnemyIdx < 16) {
                cp->playersAttackedFlags &= (uint16_t) ~(1u << tactics.fairCtaTargetEnemyIdx);
            } else {
                cp->playersAttackedFlags = 0;
            }
        }
        tactics.fairCtaTargetEnemyIdx = -1;
    }

}  // namespace patch::smart_ai::detail

void patch::smart_ai::logMapAiLevelOverrideDisabled(dk2::MyComputerPlayer *cp, int requestedLevel,
                                                    const char *mapName) {
    if (!enabled() || !disableMapAiLevelOverride()) return;
    uint32_t tick = (cp && cp->world) ? cp->world->getGameTick() : 0u;
    aiLog("[smart_ai] disable-map-ai-level-override: tick=%u player=%d keeping requested aiLevel=%d "
          "(bypassed stock table lookup for map='%s')",
          tick,
          (cp && cp->cplayer) ? (int) cp->cplayer->f0_tagId : -1,
          requestedLevel,
          (mapName && mapName[0]) ? mapName : "<unknown>");
}

void patch::smart_ai::noteFairRoomPaymentShortfall(dk2::MyComputerPlayer *cp, int roomType,
                                                   uint32_t cost, uint32_t money) {
    if (!cp || !enabled() || !fairRoomPayment()) return;
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    uint32_t tick = cp->world ? cp->world->getGameTick() : 0;
    if (tactics) {
        ++tactics->fairRoomShortfallCount;
        tactics->fairRoomShortfallRoomType = (uint8_t) (roomType & 0x7Fu);
        tactics->fairRoomShortfallCost = cost;
        if (tactics->fairRoomWaitStartTick < 0) {
            tactics->fairRoomWaitStartTick = (int) tick;
        }
        if (!shouldLogThrottled(tactics->fairRoomShortfallLogged, tactics->lastFairRoomLogTick, tick, 240u)) {
            return;
        }
    }
    aiLog("[smart_ai] fair-room-payment: blocked free tile for player=%d room=%d(%s) "
          "cost=%u money=%u (tick=%u count=%d)",
          cp->cplayer ? (int) cp->cplayer->f0_tagId : -1,
          roomType, friendlyRoomName(roomType & 0x7F),
          cost, money, tick, tactics ? tactics->fairRoomShortfallCount : 1);
}

bool patch::smart_ai::handleFairRoomPaymentWait(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !fairRoomPayment() || !cp || !cp->cplayer || !cp->world) return false;
    int task = getTask(cp);
    if (task != 3 && task != 7) return false;

    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (task == 7 && (!tactics || tactics->fairRoomWaitStartTick < 0)) {
        // Task 7 is also used for dirt/breach tunneling without bridge tiles; only
        // pause/abort Task 7 if fun_4C5B40 actually recorded a bridge payment shortfall.
        return false;
    }

    uint8_t roomType = (uint8_t) (cp->currentRoomToBuild & 0x7Fu);
    dk2::MyRoomDataObj *rdata = cp->world->v_f98_50D0B0_getMyRoomDataObj(roomType);
    uint32_t tileCost = rdata ? (uint32_t) rdata->moneyCost : 0u;
    // v22.1: During Task 7 (tunnel/bridge building), currentRoomToBuild is often 0 or another room
    // while fun_4C5B40 tries to place StoneBridge(17, 500g) — use the actual shortfall cost/room!
    if ((task == 7 || tileCost == 0) && tactics && tactics->fairRoomShortfallCost > 0) {
        roomType = tactics->fairRoomShortfallRoomType;
        tileCost = tactics->fairRoomShortfallCost;
    }
    uint32_t money = (uint32_t) std::max(0, cp->cplayer->money);

    if (tileCost == 0 || money >= tileCost) {
        if (tactics) {
            tactics->fairRoomWaitStartTick = -1;
            tactics->fairRoomShortfallCost = 0;
            tactics->fairRoomShortfallRoomType = 0;
        }
        return false;
    }

    uint32_t tick = cp->world->getGameTick();
    if (tactics && tactics->fairRoomWaitStartTick < 0) {
        tactics->fairRoomWaitStartTick = (int) tick;
    }

    if (cp->cplayer->taskStack && cp->cplayer->taskStack->numberInTaskList[2] == 0) {
        patch::smart_ai::callVanillaGoldDigIfAllowed(cp);
    }

    int waited = tactics ? ((int) tick - tactics->fairRoomWaitStartTick) : cp->taskTimeCounter;
    if (waited >= 240 || cp->taskTimeCounter >= 240) {
        cp->taskTimeCounter = 0;
        cp->flags = (cp->flags & ~MCPF_Task) | task_toFlags(0);
        cp->flags = (cp->flags & ~MCPF_NextTask) | nextTask_toFlags(0);
        if (tactics) {
            tactics->fairRoomWaitStartTick = -1;
            tactics->fairRoomShortfallCost = 0;
            tactics->fairRoomShortfallRoomType = 0;
        }
        if (!tactics || shouldLogThrottled(tactics->fairRoomShortfallLogged, tactics->lastFairRoomLogTick, tick, 240u)) {
            aiLog("[smart_ai] fair-room-payment: player=%d tick=%u aborted Task %d -> Task 0 to gather gold "
                  "(room=%u(%s) cost=%u money=%u waited=%d)",
                  (int) cp->cplayer->f0_tagId, tick, task,
                  (unsigned) roomType, friendlyRoomName((int) roomType),
                  tileCost, money, waited);
        }
        return true;
    }
    return true;
}

bool patch::smart_ai::resolveFairHandDropPos(dk2::CPlayer *player, dk2::CThing *thing,
                                             const dk2::Vec3i &requestedPos, dk2::Vec3i &outPos) {
    outPos = requestedPos;
    if (!player || !thing || !dk2::g_pCWorld) return false;
    if (thing->fE_type != 0) return true;

    int reqX = requestedPos.x >> 12;
    int reqY = requestedPos.y >> 12;
    if (dk2::g_pCWorld->v_testCoordsInBounds_509090((uint32_t) reqX, (uint32_t) reqY)
        && dk2::checkPlayerAllowToDrop(dk2::g_pCWorld, player->f0_tagId, thing, reqX, reqY)) {
        return true;
    }

    dk2::CCreature *creature = (dk2::CCreature *) thing;
    uint16_t foundX = 0;
    uint16_t foundY = 0;
    bool found = false;
    const char *method = "none";

    // 1. If the requested tile belongs to an owned room, search valid slabs in that room.
    if (dk2::g_pCWorld->v_testCoordsInBounds_509090((uint32_t) reqX, (uint32_t) reqY)) {
        dk2::MyMapElement *reqMe = dk2::g_pCWorld->v_getMapElem(reqX, reqY);
        uint16_t reqRoomTag = reqMe ? (uint16_t) (reqMe->_roomIdFFF & 0x0FFFu) : 0u;
        if (reqRoomTag != 0u && isValidRoomTag(reqRoomTag)) {
            dk2::CRoom *room = (dk2::CRoom *) dk2::sceneObjects[reqRoomTag];
            if (room && !room->destroyed && !room->beingDeleted && room->playerId == player->f0_tagId
                && findValidRoomDropTile(dk2::g_pCWorld, player->f0_tagId, creature, room, foundX, foundY)) {
                found = true;
                method = "same-room";
            }
        }
    }

    // 2. Nearby radius around requested position (v28.0 Phase A: prefer same-corridor walkable tile via 25x25
    //    mini-BFS, keeping safe Euclidean fallback if reqX/reqY is isolated so peaceful drops never fly to Heart!).
    if (!found && reqX >= 0 && reqY >= 0 && reqX <= 0xFFFF && reqY <= 0xFFFF) {
        dk2::MyComputerPlayer *cpLocal = isActiveComputerPlayer(player) ? player->pComputerPlayer : nullptr;
        PlayerTactics *tactLocal = cpLocal ? findOrCreateTactics(cpLocal) : nullptr;
        if (cpLocal && tactLocal) {
            const uint8_t *wg = computeLocalWalkDist(cpLocal, *tactLocal, reqX, reqY, 8);
            uint8_t bestWd = 255u;
            int bestDSq = INT32_MAX;
            for (int dy = -3; dy <= 3; ++dy) {
                for (int dx = -3; dx <= 3; ++dx) {
                    int tx = reqX + dx, ty = reqY + dy;
                    if (!dk2::g_pCWorld->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) continue;
                    uint8_t wd = sampleLocalWalkDist(wg, reqX, reqY, tx, ty);
                    if (wd > 8u) continue;
                    if (!dk2::checkPlayerAllowToDrop(dk2::g_pCWorld, player->f0_tagId, thing, tx, ty)) continue;
                    int dSq = dx * dx + dy * dy;
                    if (wd < bestWd || (wd == bestWd && dSq < bestDSq)) {
                        bestWd = wd;
                        bestDSq = dSq;
                        foundX = (uint16_t) tx;
                        foundY = (uint16_t) ty;
                        found = true;
                        method = "near-target-walk";
                    }
                }
            }
        }
        if (!found && findValidDropTileAroundPoint(dk2::g_pCWorld, player->f0_tagId, creature,
                                                   (uint16_t) reqX, (uint16_t) reqY, 3, foundX, foundY)) {
            found = true;
            method = "near-target";
        }
    }

    // 3. Creature's previous ground position or current world coordinates.
    if (!found) {
        int lastX = creature->lastPosition.x >> 12;
        int lastY = creature->lastPosition.y >> 12;
        if (lastX > 0 && lastY > 0 && lastX <= 0xFFFF && lastY <= 0xFFFF
            && findValidDropTileAroundPoint(dk2::g_pCWorld, player->f0_tagId, creature,
                                            (uint16_t) lastX, (uint16_t) lastY, 2, foundX, foundY)) {
            found = true;
            method = "last-pos";
        }
    }
    if (!found) {
        int curX = creature->f16_pos.x >> 12;
        int curY = creature->f16_pos.y >> 12;
        if (curX > 0 && curY > 0 && curX <= 0xFFFF && curY <= 0xFFFF
            && findValidDropTileAroundPoint(dk2::g_pCWorld, player->f0_tagId, creature,
                                            (uint16_t) curX, (uint16_t) curY, 2, foundX, foundY)) {
            found = true;
            method = "creature-pos";
        }
    }

    // 4. Dungeon Heart fallback.
    if (!found) {
        dk2::Pos2us *heart = player->getDungeonHeartPosition();
        if (heart && findValidDropTileAroundPoint(dk2::g_pCWorld, player->f0_tagId, creature,
                                                  heart->x, heart->y, 3, foundX, foundY)) {
            found = true;
            method = "heart";
        }
    }

    dk2::MyComputerPlayer *cp = isActiveComputerPlayer(player) ? player->pComputerPlayer : nullptr;
    PlayerTactics *tactics = cp ? findOrCreateTactics(cp) : nullptr;
    uint32_t tick = dk2::g_pCWorld->getGameTick();

    if (found) {
        outPos.x = ((int) foundX << 12) + 2048;
        outPos.y = ((int) foundY << 12) + 2048;
        outPos.z = requestedPos.z;
        if (tactics) ++tactics->fairDropRedirectCount;
        if (!tactics || shouldLogThrottled(tactics->fairDropLogged, tactics->lastFairDropLogTick, tick, 240u)) {
            aiLog("[smart_ai] fair-hand-drops: player=%d tick=%u tag=%d redirected (%d,%d) -> (%u,%u) via %s (redirects=%d refuses=%d)",
                  (int) player->f0_tagId, tick, (int) thing->f0_tagId, reqX, reqY,
                  (unsigned) foundX, (unsigned) foundY, method,
                  tactics ? tactics->fairDropRedirectCount : 1,
                  tactics ? tactics->fairDropRefuseCount : 0);
        }
        return true;
    }

    if (tactics) ++tactics->fairDropRefuseCount;
    if (!tactics || shouldLogThrottled(tactics->fairDropLogged, tactics->lastFairDropLogTick, tick, 240u)) {
        aiLog("[smart_ai] fair-hand-drops: player=%d tick=%u tag=%d refused illegal drop at (%d,%d) (no valid fallback)",
              (int) player->f0_tagId, tick, (int) thing->f0_tagId, reqX, reqY);
    }
    return false;
}

void patch::smart_ai::restoreCreatureFromHand(dk2::MyComputerPlayer *cp,
                                             dk2::CCreature *creature,
                                             uint16_t origX, uint16_t origY,
                                             const char *reason) {
    if (!cp || !cp->cplayer || !cp->world || !creature) return;
    if (!cp->cplayer->hasThingInHand(creature->f0_tagId)) return;

    uint16_t myTag = cp->cplayer->f0_tagId;
    uint16_t destX = 0;
    uint16_t destY = 0;
    bool dropped = false;

    if (origX > 0 && origY > 0
        && findValidDropTileAroundPoint(cp->world, myTag, creature, origX, origY, 2, destX, destY)) {
        dropped = dropCreatureAt(cp, creature, destX, destY);
    }
    if (!dropped && cp->cplayer->hasThingInHand(creature->f0_tagId)) {
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        if (heart && findValidDropTileAroundPoint(cp->world, myTag, creature, heart->x, heart->y, 4, destX, destY)) {
            dropped = dropCreatureAt(cp, creature, destX, destY);
        }
        if (!dropped && heart && cp->cplayer->hasThingInHand(creature->f0_tagId)) {
            dropped = dropCreatureAt(cp, creature, heart->x, heart->y);
            destX = heart->x;
            destY = heart->y;
        }
    }

    PlayerTactics *tactics = findOrCreateTactics(cp);
    uint32_t tick = cp->world->getGameTick();
    if (tactics) ++tactics->handForcedReleases;
    if (!tactics || shouldLogThrottled(tactics->handWatchLogSet, tactics->lastHandWatchLogTick, tick, 120u)) {
        aiLog("[smart_ai] hand-hold-watchdog: player=%d tick=%u immediate-restore tag=%d reason=%s -> (%u,%u) ok=%d inHand=%u",
              (int) myTag, tick, (int) creature->f0_tagId, reason ? reason : "drop-fail",
              (unsigned) destX, (unsigned) destY, (int) dropped,
              (unsigned) cp->cplayer->thingsInHand_count);
    }
}

void patch::smart_ai::releaseStuckHandThings(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world) return;
    PlayerTactics *tactics = findOrCreateTactics(cp);
    uint32_t tick = cp->world->getGameTick();

    if (cp->cplayer->thingsInHand_count == 0) {
        if (tactics) {
            tactics->handWatchTag = 0;
            tactics->handWatchStartTick = 0;
        }
        return;
    }

    uint16_t topTag = cp->cplayer->thingsInHand[cp->cplayer->thingsInHand_count - 1];
    uint32_t heldTicks = 1u;
    if (tactics) {
        if (tactics->handWatchTag == topTag && tactics->handWatchStartTick > 0u && tick >= tactics->handWatchStartTick) {
            heldTicks = tick - tactics->handWatchStartTick + 1u;
        } else {
            tactics->handWatchTag = topTag;
            tactics->handWatchStartTick = tick;
            heldTicks = 1u;
        }
        if (heldTicks > tactics->handMaxHoldTicks) {
            tactics->handMaxHoldTicks = heldTicks;
        }
    }

    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    if (!heart) return;

    uint16_t myTag = cp->cplayer->f0_tagId;
    int guard = std::min((int) cp->cplayer->thingsInHand_count, 16);
    int released = 0;
    uint16_t lastDropX = heart->x;
    uint16_t lastDropY = heart->y;
    for (int i = 0; i < guard && cp->cplayer->thingsInHand_count > 0; ++i) {
        uint16_t tag = cp->cplayer->thingsInHand[cp->cplayer->thingsInHand_count - 1];
        dk2::CThing *thing = (dk2::CThing *) getSceneObjectSafe(tag);
        uint16_t dropX = heart->x;
        uint16_t dropY = heart->y;
        bool foundTile = false;
        if (thing && thing->fE_type == 0) {
            dk2::CCreature *cr = (dk2::CCreature *) thing;
            int lx = cr->lastPosition.x >> 12;
            int ly = cr->lastPosition.y >> 12;
            if (lx > 0 && ly > 0 && lx <= 0xFFFF && ly <= 0xFFFF
                && findValidDropTileAroundPoint(cp->world, myTag, cr, (uint16_t) lx, (uint16_t) ly, 2, dropX, dropY)) {
                foundTile = true;
            }
            if (!foundTile && findValidDropTileAroundPoint(cp->world, myTag, cr, heart->x, heart->y, 4, dropX, dropY)) {
                foundTile = true;
            }
        }
        dk2::Vec3i dropLoc = {
            ((int) dropX << 12) + 2048,
            ((int) dropY << 12) + 2048,
            0
        };
        uint16_t dir = 0;
        if (!cp->cplayer->dropThingFromHand(&dropLoc, &dir)) {
            if (foundTile && (dropX != heart->x || dropY != heart->y)) {
                dropLoc.x = ((int) heart->x << 12) + 2048;
                dropLoc.y = ((int) heart->y << 12) + 2048;
                if (!cp->cplayer->dropThingFromHand(&dropLoc, &dir)) break;
                dropX = heart->x;
                dropY = heart->y;
            } else {
                break;
            }
        }
        ++released;
        lastDropX = dropX;
        lastDropY = dropY;
    }

    if (released > 0 && tactics) {
        invalidateTickCaches(cp);
        tactics->handForcedReleases += released;
        if (cp->cplayer->thingsInHand_count == 0) {
            tactics->handWatchTag = 0;
            tactics->handWatchStartTick = 0;
        }
        if (shouldLogThrottled(tactics->handWatchLogSet, tactics->lastHandWatchLogTick, tick, 120u)) {
            aiLog("[smart_ai] hand-hold-watchdog: player=%d tick=%u released=%d tag=%u heldTicks=%u -> (%u,%u) "
                  "remInHand=%u totalForced=%d maxHold=%u",
                  (int) myTag, tick, released, (unsigned) topTag, (unsigned) heldTicks,
                  (unsigned) lastDropX, (unsigned) lastDropY,
                  (unsigned) cp->cplayer->thingsInHand_count,
                  tactics->handForcedReleases, (unsigned) tactics->handMaxHoldTicks);
        }
    }
}

bool patch::smart_ai::computeFairImprisonWant(dk2::MyComputerPlayer *cp) {
    if (!cp || !cp->cplayer || !cp->world) return false;
    RoomInventory inv;
    collectRoomInventory(cp, inv);
    if (inv.prison.rooms <= 0) return false;
    int freeSlots = (inv.prison.capacity > 0)
                    ? (inv.prison.capacity - inv.prison.used)
                    : 0;
    if (freeSlots <= 0) {
        // Check if any Prison has small positive room->size capacity when totalCapacity == 0
        dk2::CRoom *rooms = cp->world->rooms.CRoom_arr_p;
        int limit = (int) patch::override_max_room_count::getLimit() * 7;
        bool hasAnySlot = false;
        if (rooms) {
            for (int i = 0; i < limit; ++i) {
                const dk2::CRoom *r = &rooms[i];
                if (r->f0_tagId == 0 || r->typeId != kRoomPrison) continue;
                if (r->playerId != cp->cplayer->f0_tagId || r->destroyed || r->beingDeleted) continue;
                int cap = effectiveRoomCapacity(r);
                if (r->totalCapacity == 0) {
                    cap = std::max(1, (int) r->size);
                }
                if ((int) r->usedCreatureCapacity < cap) {
                    hasAnySlot = true;
                    break;
                }
            }
        }
        if (!hasAnySlot) return false;
    }

    // v22.6: In DK2 1.7, knocking an enemy unconscious (Imprison ON) stops them fighting at 0 HP
    // identically to killing them — NEVER turn Imprison OFF during Heart defense (that was throwing away
    // free converted Heroes/invaders right on our doorstep on FaceOff/HeroCove!). Only disable when Prison is full.
    return true;
}

void patch::smart_ai::tickFairImprisonPolicy(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !fairImprisonToggle() || !cp || !cp->cplayer || !cp->world) return;
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return;

    uint32_t tick = cp->world->getGameTick();
    bool want = computeFairImprisonWant(cp);
    if (smartPrisonerHaul() && tactics->lastFairImprisonState == 1 && !want
        && tactics->lastImprisonStateChangeTick != 0u && tick >= tactics->lastImprisonStateChangeTick
        && (tick - tactics->lastImprisonStateChangeTick) < 180u) {
        RoomInventory pInv;
        collectRoomInventory(cp, pInv);
        if (pInv.prison.rooms > 0 && pInv.prison.used < pInv.prison.capacity) {
            want = true;  // hysteresis: avoid ON->OFF->ON flapping while Prison has free slots
        }
    }
    int newState = want ? 1 : 0;
    bool stateChanged = (tactics->lastFairImprisonState != newState);
    if (stateChanged) {
        tactics->lastImprisonStateChangeTick = tick;
    }
    bool periodicSync = (tick >= tactics->lastFairImprisonSyncTick)
                        && ((tick - tactics->lastFairImprisonSyncTick) >= 120u);
    if (!stateChanged && !periodicSync) return;

    tactics->lastFairImprisonState = newState;
    tactics->lastFairImprisonSyncTick = tick;

    uint8_t playerBit = cp->cplayer->playerNumber > 0 ? (uint8_t) (cp->cplayer->playerNumber - 1) : 0;
    uint16_t bitMask = (uint16_t) (1u << (playerBit & 15u));

    int plGuardN5 = 0;
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardN5 < 32; ++plGuardN5) {
        dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!other) break;
        uint16_t nextP = other->nextIdx;
        pTag = (nextP == pTag) ? 0u : nextP;
        if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
        for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
            if (want) {
                ec->highPriorityBody |= bitMask;
            } else {
                ec->highPriorityBody &= ~bitMask;
            }
        }
    }

    if (stateChanged && shouldLogThrottled(tactics->fairImprisonLogged, tactics->lastFairImprisonLogTick, tick, 60u)) {
        RoomInventory inv;
        collectRoomInventory(cp, inv);
        aiLog("[smart_ai] fair-imprison-toggle: player=%d policy=%s (prisons=%d used=%d cap=%d tick=%u)",
              (int) cp->cplayer->f0_tagId, want ? "ON" : "OFF",
              inv.prison.rooms, inv.prison.used, inv.prison.capacity, tick);
    }
}

void patch::smart_ai::updateFairVisibilityAndMemory(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world) return;
    if (!fairVisionGold() && !fairVisionRooms() && !fairVisionAttacks() && !fairCallToArms() && !fairSightOfEvil()) {
        return;
    }

    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return;

    uint32_t tick = cp->world->getGameTick();
    if (tactics->fairVisibilityUpdated && tick >= tactics->lastFairVisibilityTick
        && (tick - tactics->lastFairVisibilityTick) < 15u) {
        return;
    }
    tactics->fairVisibilityUpdated = true;
    tactics->lastFairVisibilityTick = tick;

    // v31.0 Wave E13-1 (Module 1 — SSOT Mode Split): Capture initialHostileKeepers & emit one-shot [mk-mode]!
    if (tick >= 60u && !tactics->mkModeLogged) {
        int hCntMk = countLivingHostileKeepers(cp);
        int aCntMk = countLivingAlliedKeepers(cp);
        if (tactics->initialHostileKeepers == 0u && hCntMk > 0) {
            tactics->initialHostileKeepers = (uint8_t) std::min(hCntMk, 15);
        }
        const char *modeStrMk = (hCntMk >= 2 && aCntMk == 0) ? "ffa" : ((aCntMk >= 1) ? "team" : "duel");
        tactics->mkModeLogged = true;
        aiLog("[smart_ai] ffa-brain-mode: player=%d hostiles=%d allies=%d mode=%s [mk-mode]",
              (int) cp->cplayer->f0_tagId, hCntMk, aCntMk, modeStrMk);
    }

    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    // Track neutral rooms (including Portals) whose center/bounds enter fair vision.
    if (fairVisionRooms()) {
        dk2::CRoom *rooms = cp->world->rooms.CRoom_arr_p;
        int limit = (int) patch::override_max_room_count::getLimit() * 7;
        uint16_t neutralId = dk2::g_neutralPlayerId;
        if (rooms) {
            for (int i = 0; i < limit; ++i) {
                const dk2::CRoom *r = &rooms[i];
                if (r->f0_tagId == 0 || r->typeId == 0 || r->destroyed || r->beingDeleted) continue;
                if (r->playerId != neutralId) continue;
                int rx = (int) r->centrePos.x;
                int ry = (int) r->centrePos.y;
                if (isGridCellVisible(visGrid, visW, visH, rx, ry)) {
                    rememberTileAnchor(tactics->discoveredNeutralRooms, rx, ry, tick, 32u, 2);
                }
            }
        }
    }

    // Update decayed contact/power & strictly fair-vision opponent composition memory.
    if (fairVisionAttacks() || fairCallToArms() || fairSightOfEvil() || fairOpponentProfiling()) {
        int currentObservedPower[16] = {};
        uint16_t currentContactX[16] = {};
        uint16_t currentContactY[16] = {};
        bool sawContactNow[16] = {};
        int curMelee[16] = {};
        int curRanged[16] = {};
        int curMagic[16] = {};
        int curMaxLvl[16] = {};
        int curDoors[16] = {};
        int curTraps[16] = {};
        int curRooms[16] = {};
        bool sawWork[16] = {};
        bool sawLib[16] = {};
        bool sawPit[16] = {};

        // v15.3: Fair-vision Neutral Creature discovery (g_neutralPlayerId) — zero maphack (visGrid only!).
        // Prune already-claimed/dead neutrals and record any newly seen unclaimed creatures.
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
            }
        }
        dk2::CPlayer *neutralPl = (dk2::CPlayer *) getSceneObjectSafe(dk2::g_neutralPlayerId);
        if (neutralPl) {
            int nGuard = 0;
            for (dk2::CCreature *nc = (dk2::CCreature *) getSceneObjectSafe(neutralPl->ownedCreature_first);
                 nc && nGuard < 256;
                 ++nGuard) {
                uint16_t nextNTag = nc->fC_playerNodeY;
                if (nc->f3C_health > 0 && nc->creatureData && !isWorker(nc)
                    && (nc->stateFlags & 0x00200001u) == 0 && !neutralPl->hasThingInHand(nc->f0_tagId)) {
                    int nx = (int) (nc->f16_pos.x >> 12);
                    int ny = (int) (nc->f16_pos.y >> 12);
                    if (isGridCellVisible(visGrid, visW, visH, nx, ny)) {
                        int slotIdx = -1;
                        for (int ni = 0; ni < 8; ++ni) {
                            if (tactics->discoveredNeutrals[ni].used && tactics->discoveredNeutrals[ni].tag == nc->f0_tagId) {
                                slotIdx = ni;
                                break;
                            }
                            if (slotIdx < 0 && !tactics->discoveredNeutrals[ni].used) {
                                slotIdx = ni;
                            }
                        }
                        if (slotIdx < 0) {
                            slotIdx = (int) (tactics->discoveredNeutralNext & 7u);
                            tactics->discoveredNeutralNext = (tactics->discoveredNeutralNext + 1u) & 7u;
                        }
                        auto &ns = tactics->discoveredNeutrals[slotIdx];
                        if (!ns.used || ns.tag != nc->f0_tagId) {
                            ns.attempts = 0;
                            ns.lastDispatchTick = 0;
                        }
                        ns.tag = nc->f0_tagId;
                        ns.x = (uint16_t) nx;
                        ns.y = (uint16_t) ny;
                        ns.level = (uint8_t) std::clamp((int) nc->level, 1, 10);
                        ns.seenTick = tick;
                        ns.used = true;
                    }
                }
                if (nextNTag == 0 || nextNTag == nc->f0_tagId || nextNTag >= 4096u || !dk2::sceneObjectsPresent[nextNTag]) {
                    break;
                }
                nc = (dk2::CCreature *) dk2::sceneObjects[nextNTag];
            }
        }

        // v15.3: Track visible conscious Good/Hero forces (g_goodPlayerId) separately from own prisoners.
        int curGoodCount = 0;
        int curGoodPower = 0;
        int curGoodMaxLv = 0;
        int bestGoodDistSq = INT32_MAX;
        uint16_t curGoodX = 0;
        uint16_t curGoodY = 0;
        int curNearHeartCombat[16] = {};
        dk2::Pos2us *ownHeartVis = cp->cplayer->getDungeonHeartPosition();
        uint16_t myVisTag = cp->cplayer->f0_tagId;
        tactics->visHostileDeviceCount = 0u;
        bool fzSeenLive[12] = {};
        // v29.0 A11-11: Update deadlock progress tracker here (not buried behind early returns in planFairAttack!)
        {
            uint32_t curProgV = (uint32_t) cp->cplayer->statictics.enemyCreaturesKilled
                                + (uint32_t) cp->cplayer->statictics.creaturesConverted
                                + (uint32_t) tactics->totalArmyLosses;
            int liveArmyV = countLivingCombatCreatures(cp);
            if (liveArmyV < 12 || isPeaceTruceActive(tick) || tactics->lastKillProgressTick == 0u
                || curProgV > tactics->lastKillProgressCount) {
                tactics->lastKillProgressCount = curProgV;
                tactics->lastKillProgressTick = tick;
            }
        }

        int plGuardN6 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardN6 < 32; ++plGuardN6) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextP = other->nextIdx;
            pTag = (nextP == pTag) ? 0u : nextP;
            if (!cp->cplayer->fun_4BF390(other->f0_tagId)) continue;
            int idx = (int) (other->playerNumber & 15u);
            bool isGoodPl = (other->f0_tagId == dk2::g_goodPlayerId);
            // Audit Fix (3.1) + v31.0 Wave E13-4 (Dead-Keeper Spoils & Portal Claim, 100% Fair):
            // When a previously seen enemy Keeper transitions to public status != 0 ("Keeper defeated!"),
            // record lastElimObservedTick & anchor coords BEFORE clearing enemyMemory[idx] (so CTA never attacks
            // dead ruins, while Portal Discovery & BridgeBuilder claim their unlocked Portals within r <= 28!).
            if (!isGoodPl && other->status != 0) {
                auto &emDead = tactics->enemyMemory[idx];
                if (emDead.seen && emDead.lastElimObservedTick == 0u) {
                    int dxD = emDead.hasDiscoveredHeart ? (int) emDead.discoveredHeartX
                              : (emDead.hasDiscoveredRoom ? (int) emDead.discoveredRoomX : (int) emDead.lastContactX);
                    int dyD = emDead.hasDiscoveredHeart ? (int) emDead.discoveredHeartY
                              : (emDead.hasDiscoveredRoom ? (int) emDead.discoveredRoomY : (int) emDead.lastContactY);
                    if (dxD > 0 || dyD > 0) {
                        for (auto &poi : tactics->briefingPois) {
                            if (poi.kind != PlayerTactics::StaticPoi::kPortal) continue;
                            if (std::max(std::abs((int) poi.x - dxD), std::abs((int) poi.y - dyD)) <= 28) {
                                poi.scouted = false;
                                poi.cooldownUntilTick = 0u;
                                for (int bi = 0; bi < 8; ++bi) {
                                    if (std::abs((int) tactics->failedNeutralDigX[bi] - (int) poi.x) <= 3
                                        && std::abs((int) tactics->failedNeutralDigY[bi] - (int) poi.y) <= 3) {
                                        tactics->failedNeutralDigUntil[bi] = 0u;
                                        tactics->failedNeutralDigFails[bi] = 0u;
                                    }
                                }
                            }
                        }
                    }
                    emDead = PlayerTactics::EnemyContactMemory{};
                    emDead.lastElimObservedTick = tick;
                    emDead.discoveredHeartX = (uint16_t) dxD;
                    emDead.discoveredHeartY = (uint16_t) dyD;
                } else if (emDead.lastElimObservedTick == 0u) {
                    emDead = PlayerTactics::EnemyContactMemory{};
                } else {
                    // Already recorded elimination: preserve only spoils anchor while keeping seen/hasDiscovered* false!
                    uint32_t savedElimTick = emDead.lastElimObservedTick;
                    uint16_t savedDx = emDead.discoveredHeartX;
                    uint16_t savedDy = emDead.discoveredHeartY;
                    emDead = PlayerTactics::EnemyContactMemory{};
                    emDead.lastElimObservedTick = savedElimTick;
                    emDead.discoveredHeartX = savedDx;
                    emDead.discoveredHeartY = savedDy;
                }
                continue;
            }
            if (isGoodPl) {
                // Keep Good Heroes strictly in dedicated goodHeroX/Y/Power — NEVER pollute enemyMemory[]!
                tactics->enemyMemory[idx] = PlayerTactics::EnemyContactMemory{};
            }

            for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
                if (ec->f3C_health <= 0 || !ec->creatureData) continue;
                int ex = (int) (ec->f16_pos.x >> 12);
                int ey = (int) (ec->f16_pos.y >> 12);
                if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) continue;
                if (isGoodPl) {
                    if (!isUnconsciousBody(ec)
                        && (ec->stateFlags & 0x00200001u) == 0 && !isEnemyHiddenOrCaptive(ec)) {
                        if (!isWorker(ec)) {
                            ++curGoodCount;
                            curGoodPower += std::max(50, defenceFor(ec));
                            curGoodMaxLv = std::max(curGoodMaxLv, (int) ec->level);
                            int dSq = ownHeartVis
                                      ? ((ex - (int) ownHeartVis->x) * (ex - (int) ownHeartVis->x)
                                         + (ey - (int) ownHeartVis->y) * (ey - (int) ownHeartVis->y))
                                      : 0;
                            if (dSq < bestGoodDistSq) {
                                bestGoodDistSq = dSq;
                                curGoodX = (uint16_t) ex;
                                curGoodY = (uint16_t) ey;
                            }
                        }
                    }
                    continue;
                }
                // INVARIANT: Invisible enemies and captive prisoners in our own Prison must NEVER
                // populate enemyMemory or curNearHeartCombat (causes false SurvivalFort at heart=100%!).
                if ((ec->stateFlags & 0x00200001u) != 0u || isEnemyHiddenOrCaptive(ec)) continue;
                sawContactNow[idx] = true;
                currentContactX[idx] = (uint16_t) ex;
                currentContactY[idx] = (uint16_t) ey;
                // v29.0 A6-12: Exclude Imps/workers from observedPower so Dominant Force compares combat vs combat!
                if (!isWorker(ec) && !isUnconsciousBody(ec)) {
                    currentObservedPower[idx] += std::max(50, defenceFor(ec));
                    // v29.0 A6-13: Track hostile Keeper raiders within r<=18 of own Heart for Anti-Sandwich Turtle!
                    if (ownHeartVis && std::max(std::abs(ex - (int) ownHeartVis->x),
                                                std::abs(ey - (int) ownHeartVis->y)) <= 18) {
                        ++curNearHeartCombat[idx];
                    }
                }
                // v28.0 Phase F6: Track where visible fleeing/wounded enemy creatures run home (100% fair visGrid!)
                if (!isWorker(ec) && (((ec->stateFlags2 & 0x00100000u) != 0u) || creatureHealthPercent(ec) < 55)) {
                    tactics->enemyMemory[idx].lastRetreatX = (uint16_t) ex;
                    tactics->enemyMemory[idx].lastRetreatY = (uint16_t) ey;
                    tactics->enemyMemory[idx].lastRetreatTick = tick;
                }
                if ((ec->creatureData->flags & 1) == 0 && ec->typeId != 1) {
                    curMaxLvl[idx] = std::max(curMaxLvl[idx], (int) ec->level);
                    bool isMag = creatureHasJob(ec, 3u);
                    if (!isMag) {
                        for (int si = 0; si < 3; ++si) {
                            if (ec->timeLastFiredSpell[si] > 0) {
                                isMag = true;
                                break;
                            }
                        }
                    }
                    if (isMag) ++curMagic[idx];
                    else if (creatureDropRole(ec) == DropRole::RangedOrMagic) ++curRanged[idx];
                    else ++curMelee[idx];
                }
            }

            // v29.0 A7-6: Scan visible hostile combat traps & Magic Doors for ALL hostile players (INCLUDING g_goodPlayerId Heroes!)
            // strictly via fair visGrid into O(1) tactics->visHostileDevices[16] + firingZones[12] (with sourceTag)!
            {
                uint16_t dTag = (uint16_t) other->ownedDoor_first;
                for (int guard = 0; guard < 128 && dTag > 0 && dTag < 4096; ++guard) {
                    dk2::CDoor *door = (dk2::CDoor *) getSceneObjectSafe(dTag);
                    if (!door) break;
                    if (door->blueprint == 0 && door->f3C_health > 0) {
                        int dx = (int) (door->f16_pos.x >> 12);
                        int dy = (int) (door->f16_pos.y >> 12);
                        if (isGridCellVisible(visGrid, visW, visH, dx, dy)) {
                            if (!isGoodPl && fairOpponentProfiling()) ++curDoors[idx];
                            if (isHostileShootingDoor(door)) {
                                if (tactics->visHostileDeviceCount < 16u) {
                                    tactics->visHostileDevices[tactics->visHostileDeviceCount++] = {
                                        door->f0_tagId, (int16_t) dx, (int16_t) dy, 2u, door->typeId, 6u
                                    };
                                }
                                bool updatedFZ = false;
                                for (int fi = 0; fi < 12; ++fi) {
                                    if (tactics->firingZones[fi].sourceTag == door->f0_tagId) {
                                        tactics->firingZones[fi] = {door->f0_tagId, (int16_t) dx, (int16_t) dy, 8u, tick + 900u};
                                        fzSeenLive[fi] = true;
                                        updatedFZ = true; break;
                                    }
                                }
                                if (!updatedFZ) {
                                    uint8_t slot = tactics->firingZoneNext % 12u;
                                    tactics->firingZoneNext = (uint8_t) ((tactics->firingZoneNext + 1u) % 12u);
                                    tactics->firingZones[slot] = {door->f0_tagId, (int16_t) dx, (int16_t) dy, 8u, tick + 900u};
                                    fzSeenLive[slot] = true;
                                }
                            }
                        }
                    }
                    if (door->fC_playerNodeY == dTag) break;
                    dTag = door->fC_playerNodeY;
                }
                uint16_t tTag = (uint16_t) other->ownedTrap_first;
                for (int guard = 0; guard < 128 && tTag > 0 && tTag < 4096; ++guard) {
                    dk2::CTrap *trap = (dk2::CTrap *) getSceneObjectSafe(tTag);
                    if (!trap) break;
                    if (trap->f3C_health > 0) {
                        int tx = (int) (trap->f16_pos.x >> 12);
                        int ty = (int) (trap->f16_pos.y >> 12);
                        if (isGridCellVisible(visGrid, visW, visH, tx, ty)) {
                            if (!isGoodPl && fairOpponentProfiling()) ++curTraps[idx];
                            int trRange = 0;
                            bool firesRanged = false;
                            if (isHostileCombatTrap(trap, trRange, firesRanged)) {
                                if (tactics->visHostileDeviceCount < 16u) {
                                    tactics->visHostileDevices[tactics->visHostileDeviceCount++] = {
                                        trap->f0_tagId, (int16_t) tx, (int16_t) ty, 1u, trap->typeId, (uint8_t) trRange
                                    };
                                }
                                if (firesRanged) {
                                    uint8_t rad = (uint8_t) std::min(10, trRange + 2);
                                    bool updatedFZ = false;
                                    for (int fi = 0; fi < 12; ++fi) {
                                        if (tactics->firingZones[fi].sourceTag == trap->f0_tagId) {
                                            tactics->firingZones[fi] = {trap->f0_tagId, (int16_t) tx, (int16_t) ty, rad, tick + 900u};
                                            fzSeenLive[fi] = true;
                                            updatedFZ = true; break;
                                        }
                                    }
                                    if (!updatedFZ) {
                                        uint8_t slot = tactics->firingZoneNext % 12u;
                                        tactics->firingZoneNext = (uint8_t) ((tactics->firingZoneNext + 1u) % 12u);
                                        tactics->firingZones[slot] = {trap->f0_tagId, (int16_t) tx, (int16_t) ty, rad, tick + 900u};
                                        fzSeenLive[slot] = true;
                                    }
                                }
                            }
                        }
                    }
                    if (trap->fC_playerNodeY == tTag) break;
                    tTag = trap->fC_playerNodeY;
                }
            }
        }

        // v29.0 A11-1 (Zero-cast, 100% fair fog purge): Purge visible firingZones whose live turret/door was NOT
        // seen during the typed ownedDoor_first/ownedTrap_first scan above (immune to tag reuse & [16] overflow!).
        for (int fi = 0; fi < 12; ++fi) {
            auto &fz = tactics->firingZones[fi];
            if (fz.untilTick <= tick || fz.sourceTag == 0u) continue;
            if (!fzSeenLive[fi] && isGridCellVisible(visGrid, visW, visH, (int) fz.x, (int) fz.y)) {
                fz.untilTick = 0u;
                fz.sourceTag = 0u;
            }
        }
        // v29.0 A11-16: Always validate/expire elimLockEnemyIdx here BEFORE any early return in planFairAttack!
        if (tactics->elimLockEnemyIdx >= 0) {
            const auto &elMem = tactics->enemyMemory[tactics->elimLockEnemyIdx];
            bool dropLock = (tick >= tactics->elimLockUntilTick || tactics->situation.heartInDanger
                             || tactics->posture == PlayerTactics::StrategicPosture::SurvivalFortress
                             || !elMem.seen || !elMem.hasDiscoveredHeart
                             || isCtaTargetBlocked(*tactics, elMem.discoveredHeartX, elMem.discoveredHeartY, tick));
            if (!dropLock && isMultiKeeperFfa(cp)) {
                int raL = 0;
                for (int ai = 0; ai < 16; ++ai) {
                    if (tactics->recentAttackerTick[ai] > 0u && tick >= tactics->recentAttackerTick[ai]
                        && (tick - tactics->recentAttackerTick[ai]) <= 600u) ++raL;
                }
                if (raL >= 2) dropLock = true;
            }
            if (dropLock) {
                tactics->elimLockEnemyIdx = -1;
                tactics->elimLockUntilTick = 0u;
            }
        }
        // Track observed attack approach octants relative to own Heart.
        dk2::Pos2us *ownHeart = cp->cplayer->getDungeonHeartPosition();
        if (ownHeart) {
            for (int ti = 0; ti < 3; ++ti) {
                if (cp->respondToAttack[ti]._threatLevel > 0) {
                    if (tactics->firstObservedAttackTick == 0u) tactics->firstObservedAttackTick = tick;
                    int adx = (int) cp->respondToAttack[ti].x - (int) ownHeart->x;
                    int ady = (int) cp->respondToAttack[ti].y - (int) ownHeart->y;
                    if (adx != 0 || ady != 0) {
                        int oct = ((adx >= 0) ? 0 : 4) | ((ady >= 0) ? 0 : 2)
                                  | ((std::abs(adx) > std::abs(ady)) ? 0 : 1);
                        tactics->attackSectorMask |= (uint8_t) (1u << (oct & 7));
                    }
                }
            }
        }

        // Visible enemy rooms become known attack targets without reading hidden enemy Heart.
        dk2::CRoom *rooms = cp->world->rooms.CRoom_arr_p;
        int limit = (int) patch::override_max_room_count::getLimit() * 7;
        if (rooms) {
            for (int i = 0; i < limit; ++i) {
                const dk2::CRoom *r = &rooms[i];
                if (r->f0_tagId == 0 || r->typeId == 0 || r->destroyed || r->beingDeleted) continue;
                if (!cp->cplayer->fun_4BF390(r->playerId)) continue;
                dk2::CPlayer *owner = (dk2::CPlayer *) getSceneObjectSafe(r->playerId);
                if (!owner || owner->status != 0 || owner->f0_tagId == dk2::g_goodPlayerId) continue;
                int rx = (int) r->centrePos.x;
                int ry = (int) r->centrePos.y;
                if (!isGridCellVisible(visGrid, visW, visH, rx, ry)) continue;
                int idx = (int) (owner->playerNumber & 15u);
                PlayerTactics::EnemyContactMemory &mem = tactics->enemyMemory[idx];
                mem.seen = true;
                // v29.0 Stage 1 (#8): Deprioritize enemy Prison to lowest CTA target priority (never overwrite
                // a real non-Prison room with Prison, while still targeting Prison if it's the enemy's last room!).
                bool isEnemyPrison = (r->typeId == CRoom_typeId_Prison);
                if (!isEnemyPrison || !mem.hasDiscoveredRoom) {
                    mem.hasDiscoveredRoom = true;
                    mem.discoveredRoomX = (uint16_t) rx;
                    mem.discoveredRoomY = (uint16_t) ry;
                }
                if (r->typeId == CRoom_typeId_DungeonHeart) {
                    int eHeartMax = 4000;
                    int eHeartHp = readDungeonHeartCrystalHealth(r, eHeartMax);
                    mem.hasDiscoveredHeart = true;
                    mem.discoveredHeartX = (uint16_t) rx;
                    mem.discoveredHeartY = (uint16_t) ry;
                    mem.lastSeenHeartHealth = eHeartHp;
                    if (eHeartMax > mem.lastSeenHeartMaxHealth) {
                        mem.lastSeenHeartMaxHealth = eHeartMax;
                    }
                    mem.lastSeenHeartTick = tick;
                }
                ++curRooms[idx];
                if (r->typeId == CRoom_typeId_Workshop) sawWork[idx] = true;
                else if (r->typeId == CRoom_typeId_Library) sawLib[idx] = true;
                else if (r->typeId == CRoom_typeId_CombatPit) sawPit[idx] = true;
                if (!sawContactNow[idx]) {
                    // v30.0 Wave E9-3: Never overwrite lastContactTick with an empty visible room!
                    // Otherwise sinceContact stays 0 forever and observedPower never decays after 1,800t.
                    if (mem.lastContactTick == 0u) {
                        mem.lastContactTick = tick;
                    }
                    if (!mem.lastContactX && !mem.lastContactY) {
                        mem.lastContactX = (uint16_t) rx;
                        mem.lastContactY = (uint16_t) ry;
                    }
                }
            }
        }

        for (int idx = 0; idx < 16; ++idx) {
            PlayerTactics::EnemyContactMemory &mem = tactics->enemyMemory[idx];
            if (curRooms[idx] > 0) {
                mem.obsRoomsCount = std::max(mem.obsRoomsCount, curRooms[idx]);
                if (sawWork[idx]) mem.sawWorkshop = true;
                if (sawLib[idx]) mem.sawLibrary = true;
                if (sawPit[idx]) mem.sawCombatPit = true;
            }
            if (curDoors[idx] > 0) mem.obsDoors = std::max(mem.obsDoors, curDoors[idx]);
            if (curTraps[idx] > 0) mem.obsTraps = std::max(mem.obsTraps, curTraps[idx]);
            if (curNearHeartCombat[idx] >= 2) {
                tactics->recentAttackerTick[idx] = tick;
            }
            if (sawContactNow[idx]) {
                mem.seen = true;
                mem.lastContactTick = tick;
                mem.lastContactX = currentContactX[idx];
                mem.lastContactY = currentContactY[idx];
                // Pass #11 + v29.0 A6-13: Track peakObservedPower for FFA Vulture third-party detection!
                if (currentObservedPower[idx] >= mem.observedPower) {
                    mem.observedPower = currentObservedPower[idx];
                    mem.lastPowerDecayTick = tick;
                } else if (tick >= mem.lastPowerDecayTick && (tick - mem.lastPowerDecayTick) >= 300u) {
                    mem.observedPower = std::max(currentObservedPower[idx], (mem.observedPower * 90) / 100);
                    mem.lastPowerDecayTick = tick;
                }
                if (mem.observedPower > mem.peakObservedPower) {
                    mem.peakObservedPower = mem.observedPower;
                }
                mem.obsMelee = std::max(mem.obsMelee, curMelee[idx]);
                mem.obsRanged = std::max(mem.obsRanged, curRanged[idx]);
                mem.obsMagic = std::max(mem.obsMagic, curMagic[idx]);
                mem.obsMaxLevel = std::max(mem.obsMaxLevel, curMaxLvl[idx]);
            } else if (mem.seen && mem.observedPower > 0) {
                uint32_t sinceContact = (tick >= mem.lastContactTick) ? (tick - mem.lastContactTick) : 0u;
                if (sinceContact >= 1800u) {
                    mem.observedPower = 0;
                    mem.lastPowerDecayTick = tick;
                } else if (tick >= mem.lastPowerDecayTick && (tick - mem.lastPowerDecayTick) >= 150u) {
                    mem.observedPower = (mem.observedPower * 95) / 100;
                    mem.lastPowerDecayTick = tick;
                }
            }
        }

        // v15.3: Update fair-vision Good/Hero tactical memory.
        if (curGoodCount > 0) {
            tactics->goodHeroesSeen = true;
            tactics->goodHeroCount = curGoodCount;
            tactics->goodHeroesSeenCount = std::max<uint8_t>(tactics->goodHeroesSeenCount, (uint8_t) std::min(curGoodCount, 255));
            tactics->goodHeroPower = curGoodPower;
            tactics->goodHeroMaxLevel = curGoodMaxLv;
            tactics->goodHeroX = curGoodX;
            tactics->goodHeroY = curGoodY;
            tactics->goodHeroLastSeenTick = tick;
        } else if (tactics->goodHeroesSeen && tick >= tactics->goodHeroLastSeenTick
                   && (tick - tactics->goodHeroLastSeenTick) > 3600u) {
            tactics->goodHeroesSeen = false;
            tactics->goodHeroCount = 0;
            tactics->goodHeroPower = 0;
            tactics->goodHeroMaxLevel = 0;
            tactics->goodHeroX = 0;
            tactics->goodHeroY = 0;
        }

        // v15.4: Fair-vision Magic Special Box discovery & guard assessment (visGrid ONLY — zero maphack!).
        // 1. Check whether AI already has an owned Magic Special Box sitting on own claimed floor (O(1) flag).
        bool foundOwnedBox = false;
        {
            int16_t objTag = cp->cplayer->ownedObject_first;
            for (int guard = 0; guard < 512 && objTag > 0 && objTag < 4096; ++guard) {
                if (!dk2::sceneObjectsPresent[objTag]) break;
                dk2::CThing *th = (dk2::CThing *) dk2::sceneObjects[objTag];
                if (!th) break;
                int16_t nextObj = (int16_t) th->fC_playerNodeY;
                if (th->fE_type == 2) {
                    const dk2::CObject *obj = (const dk2::CObject *) th;
                    if (isMagicSpecialObject(obj) && (obj->flags & 2u) == 0
                        && !cp->cplayer->hasThingInHand(obj->f0_tagId)) {
                        int ox = (int) (obj->f16_pos.x >> 12);
                        int oy = (int) (obj->f16_pos.y >> 12);
                        if (ox >= 1 && oy >= 1 && cp->world->v_testCoordsInBounds_509090((uint32_t) ox, (uint32_t) oy)) {
                            dk2::MyMapElement *ome = cp->world->v_getMapElem(ox, oy);
                            if (ome && (ome->_playerIdFFF & 0x0FFFu) == myVisTag) {
                                foundOwnedBox = true;
                                break;
                            }
                        }
                    }
                }
                if (nextObj == objTag) break;
                objTag = nextObj;
            }
        }
        tactics->hasOwnedSpecialBox = foundOwnedBox;

        // 2. Prune discoveredSpecials entries that are gone or already claimed on own floor.
        for (int si = 0; si < 16; ++si) {
            auto &ss = tactics->discoveredSpecials[si];
            if (!ss.used) continue;
            if (ss.tag == 0 || ss.tag >= 4096u || !dk2::sceneObjectsPresent[ss.tag]) {
                ss.used = false;
                continue;
            }
            const dk2::CThing *th = (const dk2::CThing *) dk2::sceneObjects[ss.tag];
            if (!th || th->fE_type != 2 || !isMagicSpecialObject((const dk2::CObject *) th)) {
                ss.used = false;
                continue;
            }
            int ox = (int) (th->f16_pos.x >> 12);
            int oy = (int) (th->f16_pos.y >> 12);
            dk2::MyMapElement *ome = (ox >= 1 && oy >= 1 && cp->world->v_testCoordsInBounds_509090((uint32_t) ox, (uint32_t) oy))
                                     ? cp->world->v_getMapElem(ox, oy) : nullptr;
            if (ome && (ome->_playerIdFFF & 0x0FFFu) == myVisTag) {
                tactics->hasOwnedSpecialBox = true;
                ss.used = false;
                continue;
            }
        }

        // 3. Scan unclaimed/neutral/Hero/enemy Magic Boxes visible in fair visGrid and measure local guard power.
        auto computeVisibleGuardPower = [&](int bx, int by) -> int {
            int gPwr = 0;
            int plGuardN7 = 0;
            for (uint16_t hpTag = cp->world->playerList.allocatedList; hpTag != 0 && plGuardN7 < 32; ++plGuardN7) {
                dk2::CPlayer *hp = (dk2::CPlayer *) getSceneObjectSafe(hpTag);
                if (!hp) break;
                uint16_t nextP = hp->nextIdx;
                hpTag = (nextP == hpTag) ? 0u : nextP;
                if (hp == cp->cplayer || !cp->cplayer->fun_4BF390(hp->f0_tagId)) continue;
                int cg = 0;
                for (dk2::CCreature *ec = (dk2::CCreature *) getSceneObjectSafe(hp->ownedCreature_first);
                     ec && cg < 256;
                     ++cg) {
                    uint16_t nextC = ec->fC_playerNodeY;
                    if (ec->f3C_health > 0 && ec->creatureData && !isWorker(ec)
                        && !isUnconsciousBody(ec)
                        && (ec->stateFlags & 0x00200001u) == 0 && !isEnemyHiddenOrCaptive(ec)) {
                        int ex = (int) (ec->f16_pos.x >> 12);
                        int ey = (int) (ec->f16_pos.y >> 12);
                        if (std::max(std::abs(ex - bx), std::abs(ey - by)) <= 6
                            && isGridCellVisible(visGrid, visW, visH, ex, ey)) {
                            gPwr += std::max(50, defenceFor(ec));
                        }
                    }
                    if (nextC == 0 || nextC == ec->f0_tagId || nextC >= 4096u || !dk2::sceneObjectsPresent[nextC]) break;
                    ec = (dk2::CCreature *) dk2::sceneObjects[nextC];
                }
            }
            return gPwr;
        };

        int plGuardN8 = 0;
        for (uint16_t opTag = cp->world->playerList.allocatedList; opTag != 0 && plGuardN8 < 32; ++plGuardN8) {
            dk2::CPlayer *op = (dk2::CPlayer *) getSceneObjectSafe(opTag);
            if (!op) break;
            uint16_t nextP = op->nextIdx;
            opTag = (nextP == opTag) ? 0u : nextP;
            if (op == cp->cplayer) continue;
            int16_t objTag = op->ownedObject_first;
            for (int guard = 0; guard < 512 && objTag > 0 && objTag < 4096; ++guard) {
                if (!dk2::sceneObjectsPresent[objTag]) break;
                dk2::CThing *th = (dk2::CThing *) dk2::sceneObjects[objTag];
                if (!th) break;
                int16_t nextObj = (int16_t) th->fC_playerNodeY;
                if (th->fE_type == 2) {
                    const dk2::CObject *obj = (const dk2::CObject *) th;
                    if (isMagicSpecialObject(obj) && (obj->flags & 2u) == 0) {
                        int bx = (int) (obj->f16_pos.x >> 12);
                        int by = (int) (obj->f16_pos.y >> 12);
                        if (bx >= 1 && by >= 1 && cp->world->v_testCoordsInBounds_509090((uint32_t) bx, (uint32_t) by)
                            && isGridCellVisible(visGrid, visW, visH, bx, by)) {
                            dk2::MyMapElement *bme = cp->world->v_getMapElem(bx, by);
                            if (bme && (bme->_playerIdFFF & 0x0FFFu) == myVisTag) {
                                tactics->hasOwnedSpecialBox = true;
                            } else {
                                int slotIdx = -1;
                                for (int si = 0; si < 16; ++si) {
                                    if (tactics->discoveredSpecials[si].used && tactics->discoveredSpecials[si].tag == obj->f0_tagId) {
                                        slotIdx = si;
                                        break;
                                    }
                                    if (slotIdx < 0 && !tactics->discoveredSpecials[si].used) {
                                        slotIdx = si;
                                    }
                                }
                                if (slotIdx < 0) {
                                    slotIdx = (int) (tactics->discoveredSpecialNext & 15u);
                                    tactics->discoveredSpecialNext = (tactics->discoveredSpecialNext + 1u) & 15u;
                                }
                                auto &ss = tactics->discoveredSpecials[slotIdx];
                                if (!ss.used || ss.tag != obj->f0_tagId) {
                                    ss.attempts = 0;
                                    ss.lastDispatchTick = 0;
                                    ss.bestApproachDist = 9999;
                                }
                                int gPwr = computeVisibleGuardPower(bx, by);
                                ss.tag = obj->f0_tagId;
                                ss.x = (uint16_t) bx;
                                ss.y = (uint16_t) by;
                                ss.typeId = obj->typeId;
                                ss.guarded = (gPwr > 0);
                                ss.guardPower = gPwr;
                                ss.seenTick = tick;
                                ss.used = true;
                            }
                        }
                    }
                }
                if (nextObj == objTag) break;
                objTag = nextObj;
            }
        }
    }
}

void patch::smart_ai::scanFairGoldDeposits(dk2::MyComputerPlayer *cp) {
    if (!cp || !cp->world || !cp->cplayer) return;
    for (int i = 0; i < 4; ++i) {
        cp->goldDeposits[i].x = 0;
        cp->goldDeposits[i].y = 0;
        cp->goldDeposits[i].f4 = 0;
    }

    int w = cp->world->v_getCMapWidth_508FA0();
    int h = cp->world->v_getCMapHeight_508FB0();
    if (w <= 0 || h <= 0 || w > 512 || h > 512) return;

    PlayerTactics *tactics = findOrCreateTactics(cp);
    uint32_t tick = cp->world->getGameTick();

    if (tactics) {
        runStaticMapBriefing(cp, *tactics);
    }

    int visW = 0;
    int visH = 0;
    static const std::vector<uint8_t> kEmptyVis;
    const std::vector<uint8_t> &visGrid = tactics
                                          ? getFairVisibilityGrid(cp, *tactics, 2, 3, visW, visH)
                                          : kEmptyVis;

    std::vector<uint8_t> visited((size_t) w * (size_t) h, 0u);
    std::vector<std::pair<int16_t, int16_t>> stack;
    stack.reserve(256);

    int bestDist[4] = {INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX};
    int foundClusters = 0;

    static const int kDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
    int maxSpiralRadius = std::max(w, h);
    bool filterBlockedGold = tactics && patch::smart_ai::strictFogDeepExploration();
    dk2::Pos2us *scanHeart = cp->cplayer->getDungeonHeartPosition();
    bool scanCanBridge = playerCanBuildBridge(cp->cplayer);

    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            size_t startIdx = (size_t) y * (size_t) w + (size_t) x;
            if (visited[startIdx]) continue;
            dk2::MyTerrainDataObj *td = cp->world->v_sub_509450(x, y);
            dk2::MyMapElement *gme = cp->world->v_getMapElem(x, y);
            bool isGem = (gme && gme->arr6DA4A8_idx == kTerrainGems);
            if (!isGem && (!td || td->f185 <= 0)) continue;

            bool visNow = true;
            if (tactics) {
                visNow = isGridCellVisible(visGrid, visW, visH, x, y);
                bool remembered = isTileRememberedNear(tactics->discoveredGoldAnchors, x, y, 4);
                if (!visNow && !remembered) continue;
            }

            visited[startIdx] = 1u;
            stack.clear();
            stack.push_back({(int16_t) x, (int16_t) y});

            int64_t sumX = x;
            int64_t sumY = y;
            int tileCount = 1;
            int totalGold = isGem ? 12000 : (int) (uint16_t) td->f185;

            while (!stack.empty()) {
                auto cur = stack.back();
                stack.pop_back();
                for (int d = 0; d < 4; ++d) {
                    int nx = (int) cur.first + kDirs[d][0];
                    int ny = (int) cur.second + kDirs[d][1];
                    if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
                    size_t nIdx = (size_t) ny * (size_t) w + (size_t) nx;
                    if (visited[nIdx]) continue;
                    // v29.0 Stage 0 (#34): Never flood-fill gold veins past fair fog-of-war!
                    if (tactics && !isGridCellVisible(visGrid, visW, visH, nx, ny)
                        && !isTileExplored(*tactics, nx, ny)) {
                        continue;
                    }
                    visited[nIdx] = 1u;
                    dk2::MyTerrainDataObj *ntd = cp->world->v_sub_509450(nx, ny);
                    dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                    bool nGem = (nme && nme->arr6DA4A8_idx == kTerrainGems);
                    if (!nGem && (!ntd || ntd->f185 <= 0)) continue;
                    sumX += nx;
                    sumY += ny;
                    ++tileCount;
                    totalGold += nGem ? 12000 : (int) (uint16_t) ntd->f185;
                    stack.push_back({(int16_t) nx, (int16_t) ny});
                }
            }

            if (tactics && visNow) {
                rememberTileAnchor(tactics->discoveredGoldAnchors, x, y, tick, 64u, 3);
            }

            int cx = (int) (sumX / tileCount);
            int cy = (int) (sumY / tileCount);
            int anchorX = x;
            int anchorY = y;
            bool foundPassable = false;

            auto isPassableForApproach = [&](int ax, int ay) {
                if (!cp->world->v_testCoordsInBounds_509090((uint32_t) ax, (uint32_t) ay)) return false;
                if (tactics && !isGridCellVisible(visGrid, visW, visH, ax, ay)
                    && !isTileExplored(*tactics, ax, ay)) {
                    return false;
                }
                dk2::MyMapElement *me = cp->world->v_getMapElem(ax, ay);
                if (!me) return false;
                uint16_t aOwn = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                if (aOwn != 0u && aOwn != cp->cplayer->f0_tagId && isHostileKeeperId(cp, aOwn)) return false;
                dk2::MyTerrainDataObj *atd = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                return isTerrainWalkableFloor(atd);
            };

            if (isPassableForApproach(cx, cy)) {
                anchorX = cx;
                anchorY = cy;
                foundPassable = true;
            } else {
                for (int r = 1; r <= maxSpiralRadius && !foundPassable; ++r) {
                    for (int dy = -r; dy <= r && !foundPassable; ++dy) {
                        for (int dx = -r; dx <= r; ++dx) {
                            if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                            if (isPassableForApproach(cx + dx, cy + dy)) {
                                anchorX = cx + dx;
                                anchorY = cy + dy;
                                foundPassable = true;
                                break;
                            }
                        }
                    }
                }
            }
            if (!foundPassable) continue;
            if (filterBlockedGold) {
                uint16_t packedAnchor = (uint16_t) ((anchorY << 8) | (anchorX & 0xFF));
                if (wasTagOnCooldown(tactics->goldStallBlockedCoords, 12, packedAnchor, tick, 1800u)) {
                    continue;
                }
                if (scanHeart && !scanCanBridge
                    && hasExploredBarrier(cp->world, tactics, (int) scanHeart->x, (int) scanHeart->y,
                                          anchorX, anchorY)) {
                    continue;
                }
            }

            // Distance to AI's nearest owned room (or Dungeon Heart fallback).
            int nearestDistSq = INT32_MAX;
            uint16_t rTag = cp->cplayer->roomList;
            for (int rGuard = 0; rGuard < 256 && isValidRoomTag(rTag); ++rGuard) {
                dk2::CRoom *r = (dk2::CRoom *) dk2::sceneObjects[rTag];
                if (!r) break;
                uint16_t nextR = r->playerRoomListNodeY;
                if (!r->destroyed && !r->beingDeleted) {
                    int dx = anchorX - (int) r->centrePos.x;
                    int dy = anchorY - (int) r->centrePos.y;
                    nearestDistSq = std::min(nearestDistSq, dx * dx + dy * dy);
                }
                if (nextR == rTag) break;
                rTag = nextR;
            }
            if (nearestDistSq == INT32_MAX) {
                dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
                if (heart) {
                    int dx = anchorX - (int) heart->x;
                    int dy = anchorY - (int) heart->y;
                    nearestDistSq = dx * dx + dy * dy;
                }
            }

            // v26.0 Wave 4A (#18) + v29.0 A11-3: Hard-skip veins inside digDangerZones or firingZones
            // (preserving A10-11 safe rear Gems within cheb<=12 of Heart when !inFiringZone && enemies(r=5)==0!).
            int rankDistSq = nearestDistSq;
            bool inFiringZone = (tactics && isTileOrWorkPosInFiringZone(*tactics, anchorX, anchorY, tick));
            bool inDangerZone = (tactics && isTileInDigDangerZone(*tactics, anchorX, anchorY, tick, 6));
            if (inFiringZone) continue;
            if (inDangerZone) {
                dk2::Pos2us *gHeartScan = cp->cplayer->getDungeonHeartPosition();
                bool safeRearGem = (isGem && gHeartScan
                                    && std::max(std::abs(anchorX - (int) gHeartScan->x),
                                                std::abs(anchorY - (int) gHeartScan->y)) <= 12
                                    && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, anchorX, anchorY, 5) == 0);
                if (!safeRearGem) continue;
            }
            if ((isGem || totalGold >= 12000) && nearestDistSq > 14 * 14) {
                // Discount by 30% (still > 14*14 so safe home veins <= 14 tiles ALWAYS win first!)
                rankDistSq = std::max(14 * 14 + 1, nearestDistSq * 70 / 100);
            }

            if (foundClusters < 4 || rankDistSq < bestDist[3]) {
                int insertPos = std::min(foundClusters, 3);
                while (insertPos > 0 && rankDistSq < bestDist[insertPos - 1]) {
                    bestDist[insertPos] = bestDist[insertPos - 1];
                    cp->goldDeposits[insertPos] = cp->goldDeposits[insertPos - 1];
                    --insertPos;
                }
                bestDist[insertPos] = rankDistSq;
                cp->goldDeposits[insertPos].x = (uint16_t) anchorX;
                cp->goldDeposits[insertPos].y = (uint16_t) anchorY;
                cp->goldDeposits[insertPos].f4 = totalGold;
                if (foundClusters < 4) ++foundClusters;
            }
        }
    }

    // Anti-stall: when no visible gold veins are known and money is low, prospect
    // a short perimeter tunnel or cast Create Gold if available (respecting Horny bank, Heart danger & CD!).
    if (foundClusters == 0 && tactics && cp->cplayer->money < (int) cp->tendancyMoney) {
        if (!tryDispatchProspectDig(cp, *tactics, tick)) {
            bool cgSafeHere = !tactics->situation.heartInDanger
                              && !tactics->gemEconomyOnline
                              && !isHornyManaBankingActive(cp, tactics, tick)
                              && (!tactics->emergencyCreateGoldAttempted
                                  || tick < tactics->lastEmergencyCreateGoldTick
                                  || (tick - tactics->lastEmergencyCreateGoldTick) >= 180u);
            if (cgSafeHere && cp->cplayer->fun_4BAFA0(kSpellCreateGold) == 3) {
                int manaCost = 12000;
                int manaThreshold = std::max(manaCost, (cp->cplayer->maxMana * 25) / 100);
                if (cp->cplayer->mana >= manaThreshold) {
                    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
                    if (heart) {
                        dk2::Vec3i vec = {
                            ((int) heart->x << 12) + 2048,
                            ((int) heart->y << 12) + 2048,
                            0
                        };
                        if (cp->cplayer->fun_4BBD30(kSpellCreateGold, &vec, nullptr)) {
                            tactics->emergencyCreateGoldAttempted = true;
                            tactics->lastEmergencyCreateGoldTick = tick;
                            invalidateTickCaches(cp);
                            if (shouldLogThrottled(tactics->fairGoldLogSet, tactics->lastFairGoldLogTick, tick, 300u)) {
                                aiLog("[smart_ai] fair-vision-gold: player=%d tick=%u cast CreateGold fallback at heart (%u,%u)",
                                      (int) cp->cplayer->f0_tagId, tick, (unsigned) heart->x, (unsigned) heart->y);
                            }
                        }
                    }
                }
            }
        }
    }
}

void patch::smart_ai::runFairRoomPlanningCall(dk2::MyComputerPlayer *cp) {
    if (!cp) return;
    if (!enabled() || (!fairVisionRooms() && !smartDoctrinePlanner())) {
        cp->fun_4FC690();
        return;
    }

    syncMapState();
    if (fairVisionRooms()) {
        updateFairVisibilityAndMemory(cp);
    }
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (tactics && fairVisionRooms()) {
        runStaticMapBriefing(cp, *tactics);
    }
    int plannedRoom = ((cp->flags & MCPF_NextRoomToBuildSet) != 0)
                      ? (int) (cp->nextRoomToBuild & 0x7Fu)
                      : (int) (cp->currentRoomToBuild & 0x7Fu);
    // v27.0 + v29.0 A5-3 (#1, #4): Unified isSecondCombatPitAllowed predicate & clean lastSelectedRoomType reset!
    if (cp->cplayer && plannedRoom > 0 && plannedRoom < 32) {
        bool allow2ndPitHere = false;
        if (plannedRoom == CRoom_typeId_CombatPit) {
            RoomInventory pitChkInv;
            collectRoomInventory(cp, pitChkInv);
            bool inSiegePlan = (tactics && (tactics->macroPhase == PlayerTactics::MacroPhase::UnderSiege
                                            || tactics->situation.heartInDanger));
            allow2ndPitHere = isSecondCombatPitAllowed(cp, tactics, pitChkInv, nullptr,
                                                       cp->cplayer->money, inSiegePlan);
        }
        bool allow2ndTortureHere = (plannedRoom == CRoom_typeId_TortureRoom
                                    && tactics && tactics->tortureExpandBlocked
                                    && countRoomsOfType(cp, CRoom_typeId_TortureRoom) < 2);
        bool allow2ndPrisonHere = (plannedRoom == CRoom_typeId_Prison
                                   && tactics && tactics->prisonExpandBlocked
                                   && countRoomsOfType(cp, CRoom_typeId_Prison) < 2);
        bool isSingleInstance = ((plannedRoom == CRoom_typeId_Prison && !allow2ndPrisonHere)
                                 || plannedRoom == CRoom_typeId_Workshop
                                 || (plannedRoom == CRoom_typeId_TortureRoom && !allow2ndTortureHere)
                                 || plannedRoom == CRoom_typeId_Graveyard
                                 || plannedRoom == CRoom_typeId_Temple
                                 || plannedRoom == CRoom_typeId_Casino
                                 || (plannedRoom == CRoom_typeId_Library
                                     && (!tactics || !tactics->libExpandBlocked)
                                     && (cp->world->getGameTick() < 600u
                                         || countLibraryBookcaseTiles(cp->world, cp->cplayer) > 0))
                                 || (plannedRoom == CRoom_typeId_CombatPit && !allow2ndPitHere));
        dk2::CRoom *dupRoom = nullptr;
        if (isSingleInstance && cp->cplayer->findRoomOfType((char) plannedRoom, &dupRoom) != 0
            && dupRoom && !dupRoom->destroyed && !dupRoom->beingDeleted
            && dupRoom->functional != 0 && dupRoom->size >= 6u) {
            cp->flags &= ~MCPF_NextRoomToBuildSet;
            cp->currentRoomToBuild = 0xE5u;
            cp->nextRoomToBuild = 0;
            if (tactics) {
                tactics->lastSelectedRoomType = 0u;
                tactics->lastSelectedRoomCount = 0u;
            }
            return;
        }
    }
    // v27.0 Crash Fix (#14): fun_4FC690 dereferences world->v_getRoomDataObj(currentRoomToBuild & 0x7F)
    // without a null check (crashes at 0x004FC981 when currentRoomToBuild == 0!). Guard before BOTH calls!
    auto ensureValidRoomToBuildFor4FC690 = [&]() {
        if (!cp->world) return;
        if (cp->currentRoomToBuild != 0xE5u) {
            uint8_t curRt = (uint8_t) (cp->currentRoomToBuild & 0x7Fu);
            if (curRt == 0u || !cp->world->v_f98_50D0B0_getMyRoomDataObj(curRt)) {
                cp->currentRoomToBuild = 0xE5u;
            }
        }
    };
    ensureValidRoomToBuildFor4FC690();
    // v29.0 Stage 1 (#12): Build reservation table BEFORE fun_4FC690() so we can intercept vanilla
    // Task 1 placements that encroach on reserved expansion strips / active parallel rooms!
    RoomReservation pre4fcRects[16];
    int pre4fcCount = tactics ? buildRoomReservationTable(cp, *tactics, pre4fcRects) : 0;
    cp->fun_4FC690();
    if (plannedRoom == 0) {
        plannedRoom = (int) (cp->currentRoomToBuild & 0x7Fu);
    }

    uint32_t planTick = cp->world ? cp->world->getGameTick() : 0u;
    auto rejectReservedOverlap = [&](int &curTask) {
        if ((curTask == 1 || curTask == 2 || curTask == 3) && tactics && plannedRoom > 0 && plannedRoom < 32
            && cp->digRoomAtX > 0 && cp->digRoomAtY > 0) {
            int ddx = (cp->digDX < 0) ? -1 : 1;
            int ddy = (cp->digDY < 0) ? -1 : 1;
            int mx = std::clamp((int) std::abs((int) cp->maxX), 3, 6);
            int my = std::clamp((int) std::abs((int) cp->maxY), 3, 6);
            int x1 = (int) cp->digRoomAtX + ddx * (mx - 1);
            int y1 = (int) cp->digRoomAtY + ddy * (my - 1);
            int rx0 = std::min((int) cp->digRoomAtX, x1);
            int ry0 = std::min((int) cp->digRoomAtY, y1);
            int rw = std::abs(x1 - (int) cp->digRoomAtX) + 1;
            int rh = std::abs(y1 - (int) cp->digRoomAtY) + 1;
            bool overlapRej = false;
            if (curTask == 1 && pre4fcCount > 0) {
                bool ignoreExp = (tactics->roomBuildFailCount[plannedRoom] >= 2u);
                overlapRej = doesRectOverlapReservation(pre4fcRects, pre4fcCount, rx0, ry0, rw, rh, 0u, ignoreExp);
            }
            // v30.0 Wave E16-P0-4: Reject unsafe frontline sites right inside runFairRoomPlanningCall BEFORE
            // L4674 resets roomBuildFailCount=0, so task drops to 0 -> direct 3x3 placer / rear carve!
            int mapWP = cp->world ? cp->world->v_getCMapWidth_508FA0() : 0;
            int mapHP = cp->world ? cp->world->v_getCMapHeight_508FB0() : 0;
            bool frontlineRej = false;
            if (!overlapRej && mapWP > 4 && mapHP > 4) {
                int minRxP = std::clamp(rx0, 1, mapWP - 2);
                int maxRxP = std::clamp(rx0 + rw - 1, 1, mapWP - 2);
                int minRyP = std::clamp(ry0, 1, mapHP - 2);
                int maxRyP = std::clamp(ry0 + rh - 1, 1, mapHP - 2);
                int siteCx = (minRxP + maxRxP) / 2;
                int siteCy = (minRyP + maxRyP) / 2;
                if (!isTileSafeForRearRoomBuild(cp, *tactics, siteCx, siteCy, planTick, plannedRoom)) {
                    frontlineRej = true;
                }
            }
            if (overlapRej || frontlineRej) {
                cp->flags = (cp->flags & ~MCPF_Task) | task_toFlags(0);
                cp->flags = (cp->flags & ~MCPF_NextTask) | nextTask_toFlags(0);
                cp->currentRoomToBuild = 0xE5u;
                cp->digRoomAtX = 0;
                cp->digRoomAtY = 0;
                curTask = 0;
            }
        }
    };

    int task = getTask(cp);
    rejectReservedOverlap(task);
    if (task == 0 && tactics && smartDoctrinePlanner()
        && plannedRoom > 0 && plannedRoom < 32
        && isBuildableRoomType(plannedRoom)
        && cp->world && cp->world->v_f98_50D0B0_getMyRoomDataObj((uint8_t) plannedRoom) != nullptr) {
        if (cp->defaultRoomSize > 16) {
            // Step down 5x5 -> 4x4 FIRST (especially for Library & CombatPit!) before ever shrinking to 3x3!
            cp->defaultRoomSize = 16;
            cp->currentRoomToBuild = (uint8_t) plannedRoom;
            cp->nextRoomToBuild = (uint8_t) plannedRoom;
            cp->flags |= MCPF_NextRoomToBuildSet;
            cp->fun_4FC690();
            task = getTask(cp);
            rejectReservedOverlap(task);
        }
        if (task == 0 && cp->defaultRoomSize > 9) {
            cp->defaultRoomSize = 9;
            // Restore plannedRoom before 3x3 retry so fun_4FC690 never sees currentRoomToBuild == 0!
            cp->currentRoomToBuild = (uint8_t) plannedRoom;
            cp->nextRoomToBuild = (uint8_t) plannedRoom;
            cp->flags |= MCPF_NextRoomToBuildSet;
            cp->fun_4FC690();
            task = getTask(cp);
            rejectReservedOverlap(task);
        }
        if (task == 0) {
            // v15.0 Phase 2 (Safety Contract #4): Direct 3x3 Room Placer when vanilla Task 1 fails.
            // Strictly called inside runFairRoomPlanningCall at task == 0 before carving/cooldown.
            if (tryBuildPlannedRoomDirectly(cp, *tactics, plannedRoom, planTick)) {
                tactics->roomBuildFailCount[plannedRoom] = 0;
                tactics->roomBuildCooldownUntil[plannedRoom] = 0;
                tactics->lastSelectedRoomType = 0u;
                tactics->lastSelectedRoomCount = 0u;
                cp->flags &= ~MCPF_NextRoomToBuildSet;
                cp->currentRoomToBuild = 0xE5u;
                return;
            }
            if (tactics->roomBuildFailCount[plannedRoom] < 250u) {
                ++tactics->roomBuildFailCount[plannedRoom];
            }
            // v29.0 A5-3 (#4): Clear lastSelectedRoomType so selectSmartNextRoom never double-counts the same failure!
            tactics->lastSelectedRoomType = 0u;
            tactics->lastSelectedRoomCount = 0u;
            // v16.0 + v18.3 + v29.0 Stage 1 (#42.1): Apply 300t fast-retry cap STRICTLY when functionalRooms == 0;
            // for 2nd+ additional rooms use exponential backoff 450 -> 900 -> 1800 in roomBuildCooldownUntil[]!
            bool isCriticalPlanned = (plannedRoom == kRoomLair || plannedRoom == kRoomHatchery
                                      || plannedRoom == kRoomLibrary || plannedRoom == kRoomCombatPit);
            bool hasFunctionalAlready = false;
            if (isCriticalPlanned) {
                RoomInventory bpInv;
                collectRoomInventory(cp, bpInv);
                if (plannedRoom == kRoomLair) hasFunctionalAlready = (bpInv.lair.functionalRooms > 0);
                else if (plannedRoom == kRoomHatchery) hasFunctionalAlready = (bpInv.hatchery.functionalRooms > 0);
                else if (plannedRoom == kRoomLibrary) hasFunctionalAlready = (bpInv.library.functionalRooms > 0);
                else if (plannedRoom == kRoomCombatPit) hasFunctionalAlready = (bpInv.combatPit.functionalRooms > 0);
            }
            uint32_t roomBackoff = (isCriticalPlanned && !hasFunctionalAlready)
                ? 300u
                : (450u << std::min<uint32_t>(tactics->roomBuildFailCount[plannedRoom] > 0 ? tactics->roomBuildFailCount[plannedRoom] - 1u : 0u, 2u));
            tactics->roomBuildCooldownUntil[plannedRoom] = planTick + roomBackoff;
            cp->flags &= ~MCPF_NextRoomToBuildSet;
            if (smartEndgameEconomy()) {
                cp->currentRoomToBuild = 0xE5u;
            }
            if (!smartEndgameEconomy() || !tryCarveRoomPocketNearBase(cp, *tactics, plannedRoom, planTick)) {
                tryDispatchProspectDig(cp, *tactics, planTick);
            }
            if (shouldLogThrottled(tactics->roomPlanLogSet, tactics->lastRoomPlanLogTick, planTick, 120u)) {
                aiLog("[smart_ai] room-placement-recovery: player=%d tick=%u room=%d(%s) fails=%u -> cooldown=450, cleared selection & dug space",
                      cp->cplayer ? (int) cp->cplayer->f0_tagId : -1, planTick,
                      plannedRoom, friendlyRoomName(plannedRoom),
                      (unsigned) tactics->roomBuildFailCount[plannedRoom]);
            }
            return;
        }
    } else if (task != 0 && tactics && plannedRoom > 0 && plannedRoom < 32) {
        tactics->roomBuildFailCount[plannedRoom] = 0;
        tactics->roomBuildCooldownUntil[plannedRoom] = 0;
    }
    if (!fairVisionRooms() || task != 7 || !tactics) return;

    int tx = (int) cp->digRoomAtX;
    int ty = (int) cp->digRoomAtY;
    int visW = 0;
    int visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    bool discovered = isGridCellVisible(visGrid, visW, visH, tx, ty)
                      || isTileRememberedNear(tactics->discoveredNeutralRooms, tx, ty, 4);
    if (discovered) return;

    uint32_t tick = cp->world ? cp->world->getGameTick() : 0;
    uint8_t rt = (uint8_t) (cp->currentRoomToBuild & 0x7Fu);
    bool isPortalRoom = (rt == CRoom_typeId_Entrance || rt == 25u);
    bool staticBriefingPortal = isPortalRoom && isStaticBriefingPoiNear(*tactics, tx, ty, 6, (1u << 1));
    bool staticBriefingNeutral = !isPortalRoom && isStaticBriefingPoiNear(*tactics, tx, ty, 5, (1u << 2));
    if (staticBriefingPortal || staticBriefingNeutral) {
        if (shouldLogThrottled(tactics->fairRoomAllowLogSet, tactics->lastFairRoomAllowLogTick, tick, 300u)) {
            aiLog("[smart_ai] fair-vision-rooms: player=%d tick=%u allowed static briefing tunnel to (%d,%d) for room=%u(%s)",
                  cp->cplayer ? (int) cp->cplayer->f0_tagId : -1, tick, tx, ty,
                  (unsigned) rt, friendlyRoomName((int) rt));
        }
        return;
    }

    if (shouldLogThrottled(tactics->fairRoomVisionLogSet, tactics->lastFairRoomVisionLogTick, tick, 300u)) {
        aiLog("[smart_ai] fair-vision-rooms: player=%d tick=%u blocked maphack tunnel to undiscovered "
              "neutral room/portal at (%d,%d) for room=%u(%s)",
              cp->cplayer ? (int) cp->cplayer->f0_tagId : -1, tick, tx, ty,
              (unsigned) rt, friendlyRoomName((int) rt));
    }

    cp->taskTimeCounter = 0;
    cp->flags = (cp->flags & ~MCPF_Task) | task_toFlags(0);
    cp->flags = (cp->flags & ~MCPF_NextTask) | nextTask_toFlags(0);

    if (rt == CRoom_typeId_Entrance || rt == 25u) {
        cp->flags &= ~MCPF_NextRoomToBuildSet;
        cp->nextRoomToBuild = CRoom_typeId_Entrance;
        tryDispatchProspectDig(cp, *tactics, tick);
        return;
    }

    // Re-run normal dungeon room placement without neutral-room maphack ranges.
    cp->nextRoomToBuild = cp->currentRoomToBuild;
    cp->flags |= MCPF_NextRoomToBuildSet;
    uint8_t savedRangeHeart = cp->neutralRoomRangeFromHeart;
    uint8_t savedRangeClaimed = cp->neutralRoomRangeFromClaimedArea;
    cp->neutralRoomRangeFromHeart = 0;
    cp->neutralRoomRangeFromClaimedArea = 0;
    cp->fun_4FC690();
    cp->neutralRoomRangeFromHeart = savedRangeHeart;
    cp->neutralRoomRangeFromClaimedArea = savedRangeClaimed;
}

int patch::smart_ai::planFairAttack(dk2::MyComputerPlayer *cp) {
    if (!cp || !cp->cplayer || !cp->world) return 0;
    if ((cp->flags2 & (1u << 30)) != 0) return 0;
    if (cp->cannotAttackCounter != 0) return 0;
    if ((cp->flags & MCPF_CallToArmsInUse) != 0) return 0;
    if (!smartOperationalPlanner() && !cp->fun_4FAB10()) return 0;

    if ((cp->buildFlags & 0x00800000u) != 0 && (cp->flags & 0x20u) == 0) return 0;
    if ((cp->buildFlags & 0x01000000u) != 0) {
        if (countPendingResearch(cp->world, cp->cplayer) > 0) return 0;
    }

    syncMapState();
    updateFairVisibilityAndMemory(cp);
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return 0;

    if (smartMacroStrategy() && tactics->macroPhase == PlayerTactics::MacroPhase::UnderSiege) {
        return 0;
    }
    // v15.1b: finish core Library (when available on map) before committing to offensive attacks.
    RoomInventory atkInv;
    collectRoomInventory(cp, atkInv);
    if (!hasLibraryOrUnavailable(cp, atkInv)) return 0;
    bool prisonBuildableForHeroes = (cp->cplayer->fun_4BAB20(CRoom_typeId_Prison) == 3
                                     && !isRoomBuildDisabled(cp, CRoom_typeId_Prison));
    bool prisonReadyForHeroes = (atkInv.prison.rooms > 0 && atkInv.prison.used < atkInv.prison.capacity);

    uint32_t tick = cp->world->getGameTick();
    if (smartOperationalPlanner()) {
        if (tactics->activeOpPlan == PlayerTactics::OpPlan::EmergencyDefense
            || tactics->activeOpPlan == PlayerTactics::OpPlan::RegroupRecover) {
            return 0;
        }
        bool readyToStrike = (tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage
                              || tactics->activeOpPlan == PlayerTactics::OpPlan::FlankProbe);
        if (!readyToStrike && smartProactiveStrategy()
            && tactics->tempoState != PlayerTactics::TempoState::PowerWindow) {
            return 0;
        }
    } else if (smartProactiveStrategy() && tactics->tempoState != PlayerTactics::TempoState::PowerWindow) {
        if (shouldLogThrottled(tactics->fairAttackLogSet, tactics->lastFairAttackLogTick, tick, 360u)) {
            PlayerEconomyStats pstats = computePlayerEconomyStats(cp->world, cp->cplayer);
            aiLog("[smart_ai] smart-proactive: player=%d tick=%u holding attack (tempo=%s army=%d healthy=%d avgHp=%d%% cashTight=%d)",
                  (int) cp->cplayer->f0_tagId, tick, tempoStateName(tactics->tempoState),
                  pstats.combatCount, pstats.healthyCount, pstats.avgHpPercent, (int) tactics->proactiveCashTight);
        }
        return 0;
    }

    int ownCount = 0;
    int ownPower = 0;
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(c) || c->f3C_health <= 0) continue;
        ++ownCount;
        ownPower += std::max(50, defenceFor(c));
    }
    if (ownCount < (int) cp->iAMinimumCreatures) return 0;

    // v29.0 A6-12: Deadlock Breaker progress tracker (strictly resets when army<12, truce, or real progress!)
    uint32_t curProgress = (uint32_t) cp->cplayer->statictics.enemyCreaturesKilled
                           + (uint32_t) cp->cplayer->statictics.creaturesConverted
                           + (uint32_t) tactics->totalArmyLosses;
    if (ownCount < 12 || isPeaceTruceActive(tick) || tactics->lastKillProgressTick == 0u
        || curProgress > tactics->lastKillProgressCount) {
        tactics->lastKillProgressCount = curProgress;
        tactics->lastKillProgressTick = tick;
    }
    bool deadlockBreakerActive = (ownCount >= 12 && tick >= tactics->lastKillProgressTick
                                  && (tick - tactics->lastKillProgressTick) >= 3000u);
    if (deadlockBreakerActive) {
        tactics->stalemateBreakActive = true;
    }

    // v29.0 A6-13: Anti-Sandwich Turtle — hold offensive attacks while >=2 hostile Keepers raid our Heart!
    if (countLivingHostileKeepers(cp) >= 2) {
        int activeAttackers = 0;
        for (int ai = 0; ai < 16; ++ai) {
            uint32_t rt = tactics->recentAttackerTick[ai];
            if (rt > 0u && tick >= rt && (tick - rt) <= 600u) ++activeAttackers;
        }
        if (activeAttackers >= 2) return 0;
    }
    // v29.0 A6-14 (W3): Capture-Snowball Timing Pivot (hard 480t max pause, 1800t CD, requires functional TortureRoom!)
    if (!tactics->situation.heartInDanger && atkInv.torture.functionalRooms > 0 && atkInv.torture.used >= 2) {
        if (tactics->captureSnowballPauseUntilTick > tick) {
            return 0;
        }
        if (tick >= tactics->captureSnowballCooldownUntilTick) {
            tactics->captureSnowballPauseUntilTick = tick + 480u;
            tactics->captureSnowballCooldownUntilTick = tick + 1800u;
            return 0;
        }
    }

    bool hasHealSupport = smartProactiveStrategy()
                          && (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3)
                          && (cp->cplayer->mana >= proactiveSkirmishManaReserve());

    int bestEnemyIdx = -1;
    uint16_t bestTargetX = 0;
    uint16_t bestTargetY = 0;
    uint16_t unreachBreachX = 0;
    uint16_t unreachBreachY = 0;
    int bestBreachSlot = -1;
    int bestScore = INT32_MIN;

    int attackVisW = 0;
    int attackVisH = 0;
    const std::vector<uint8_t> *attackVisGrid = nullptr;

    int plGuardN9 = 0;
    for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardN9 < 32; ++plGuardN9) {
        dk2::CPlayer *enemy = (dk2::CPlayer *) getSceneObjectSafe(pTag);
        if (!enemy) break;
        uint16_t nextP = enemy->nextIdx;
        pTag = (nextP == pTag) ? 0u : nextP;
        if (!cp->cplayer->fun_4BF390(enemy->f0_tagId)) continue;
        if (enemy->status == 1 || enemy->status == 3) continue;

        int idx = (int) (enemy->playerNumber & 15u);
        bool isGoodHeroPlayer = (enemy->f0_tagId == dk2::g_goodPlayerId);
        bool hasBreach = cp->enemyBreaches[idx].tunnelsLeft > 0;
        const PlayerTactics::EnemyContactMemory &mem = tactics->enemyMemory[idx];
        if (!mem.seen && !hasBreach) continue;

        // v15.3 + v28.0 Phase F2 (#17): Smart Hero Capture Readiness Gate — wait for Prison ONLY in CaptureMode
        // (in KillMode against weak Dwarves / Lv1-2 fodder when ownAvgLv>=4, clear immediately without building Prison!).
        HeroFarmEval heroEval = isGoodHeroPlayer ? evaluateHeroFarmState(cp, *tactics) : HeroFarmEval{};
        if (isGoodHeroPlayer && !heroEval.killMode && prisonBuildableForHeroes && atkInv.prison.rooms == 0
            && !hasBreach && tick < 7200u) {
            continue;
        }

        // v28.0 Phase F2 (#12): Unified AttackReadiness (top6AvgLv + countLv4Plus + honest expectedPowerByTick floor!)
        int oppConfNow = (tactics->opponentConfidence > 0) ? tactics->opponentConfidence : 0;
        AttackReadinessEval atkEval = evaluateAttackReadiness(cp, *tactics, mem.observedPower, oppConfNow, isGoodHeroPlayer);
        int estEnemyPower = atkEval.estEnemyPower;
        if (isGoodHeroPlayer && tactics->goodHeroesSeen && tactics->goodHeroPower > 0) {
            estEnemyPower = std::max(350, tactics->goodHeroPower);
        }
        bool counterPushNow = isPostSkirmishWindowActive(tactics, tick);
        bool clearIntelOvermatch = (oppConfNow >= 55 && mem.observedPower > 0 && ownPower * 10 >= mem.observedPower * 15);
        bool discoveredHeartFinish = (mem.hasDiscoveredHeart && ownCount >= 7
                                      && (ownPower * 10 >= estEnemyPower * 12 || (ownCount >= 10 && mem.observedPower < 1200)));
        if (!isGoodHeroPlayer && !hasBreach && !counterPushNow && !clearIntelOvermatch
            && !discoveredHeartFinish && !atkEval.powerSpikeReady) {
            continue;
        }
        int reqSuperiority = (int) std::max<uint16_t>(100u, cp->iAThreatSuperiority);
        if (isGoodHeroPlayer) {
            if (ownCount < 6) continue;
            reqSuperiority = std::max(reqSuperiority, 130);
        }
        if (smartOperationalPlanner()) {
            if (tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage) {
                reqSuperiority = std::min(reqSuperiority, 105);
            } else if (tactics->activeOpPlan == PlayerTactics::OpPlan::FlankProbe && ownCount >= 6) {
                reqSuperiority = std::min(reqSuperiority, 95);
            }
        } else if (smartMacroStrategy() && tactics->macroPhase == PlayerTactics::MacroPhase::Opening) {
            reqSuperiority = std::max(reqSuperiority + 20, 120);
        } else if (hasHealSupport) {
            reqSuperiority = std::max(100, reqSuperiority - 10);
        }
        if (smartTacticalPatterns()) {
            if (tactics->activePattern == PlayerTactics::TacticalPattern::ActivePressure) {
                reqSuperiority = std::max(100, reqSuperiority - 5);
            } else if ((tactics->activePattern == PlayerTactics::TacticalPattern::RegroupRecover
                        || tactics->activePattern == PlayerTactics::TacticalPattern::ResourcePush)
                       && tactics->activeOpPlan != PlayerTactics::OpPlan::PressAdvantage) {
                if (cp->enemyBreaches[idx].tunnelsLeft == 0) {
                    reqSuperiority = std::max(reqSuperiority, 140);
                }
            }
        }
        if (fairOpponentProfiling()) {
            if (tactics->opponentProfile == PlayerTactics::OpponentProfile::TurtleFortifier) {
                reqSuperiority += 15;
            } else if (tactics->opponentProfile == PlayerTactics::OpponentProfile::EcoBoomer) {
                reqSuperiority = std::max(100, reqSuperiority - 5);
            }
        }
        if (smartOutcomeReflection() && tactics->outcome.confCombat < 0) {
            reqSuperiority += std::min(25, -tactics->outcome.confCombat);
        }
        if (isGoodHeroPlayer) {
            reqSuperiority = std::max(reqSuperiority, 130);
        }
        if (ownPower * 100 < estEnemyPower * reqSuperiority) {
            continue;
        }

        int breachSlot = -1;
        uint16_t tx = 0;
        uint16_t ty = 0;
        if (hasBreach) {
            for (int t = 0; t < 8; ++t) {
                if (cp->enemyBreaches[idx].tunnels[t].startX != 0
                    || cp->enemyBreaches[idx].tunnels[t].endX != 0) {
                    breachSlot = t;
                    tx = (uint16_t) cp->enemyBreaches[idx].tunnels[t].startX;
                    ty = (uint16_t) cp->enemyBreaches[idx].tunnels[t].startY;
                    break;
                }
            }
        }
        if (breachSlot < 0) {
            if (!attackVisGrid) {
                attackVisGrid = &getFairVisibilityGrid(cp, *tactics, 3, 5, attackVisW, attackVisH);
            }
            auto isAttackTargetUsable = [&](uint16_t cx, uint16_t cy) -> bool {
                if (cx == 0 && cy == 0) return false;
                if (isCtaTargetBlocked(*tactics, cx, cy, tick)) return false;
                return isTileReachableByOpenGrid(cp, *attackVisGrid, attackVisW, attackVisH, cx, cy);
            };
            if (isGoodHeroPlayer && tactics->goodHeroesSeen
                && (tactics->goodHeroX || tactics->goodHeroY)
                && isAttackTargetUsable(tactics->goodHeroX, tactics->goodHeroY)) {
                tx = tactics->goodHeroX;
                ty = tactics->goodHeroY;
                // v29.0 A4-2 (#59 Lure & Snap): For Good Heroes in captureMode, anchor battle on our NEAREST
                // own claimed tile within r<=6 of Heroes (inside their 4-8 tile leash!) so knocked-out 0xD8
                // Heroes fall on OUR floor and Imps haul them straight to Prison -> TortureRoom!
                if (heroEval.captureMode && prisonReadyForHeroes) {
                    int bestOwnHeroX = -1, bestOwnHeroY = -1, bestOwnHeroDSq = INT32_MAX;
                    int mapWH = cp->world->v_getCMapWidth_508FA0();
                    int mapHH = cp->world->v_getCMapHeight_508FB0();
                    uint16_t myTagH = cp->cplayer->f0_tagId;
                    for (int dy = -6; dy <= 6; ++dy) {
                        int oy = (int) ty + dy;
                        if (oy < 2 || oy >= mapHH - 2) continue;
                        for (int dx = -6; dx <= 6; ++dx) {
                            int ox = (int) tx + dx;
                            if (ox < 2 || ox >= mapWH - 2) continue;
                            int dSq = dx * dx + dy * dy;
                            if (dSq < 4 || dSq >= bestOwnHeroDSq) continue;
                            dk2::MyMapElement *ome = cp->world->v_getMapElem(ox, oy);
                            if (!ome || (ome->_playerIdFFF & 0x0FFFu) != myTagH) continue;
                            if (!isImpWalkableFloorOrBridge(cp->world, ome)) continue;
                            if (isAttackTargetUsable((uint16_t) ox, (uint16_t) oy)) {
                                bestOwnHeroDSq = dSq;
                                bestOwnHeroX = ox;
                                bestOwnHeroY = oy;
                            }
                        }
                    }
                    if (bestOwnHeroX >= 0) {
                        tx = (uint16_t) bestOwnHeroX;
                        ty = (uint16_t) bestOwnHeroY;
                    }
                }
            } else if (mem.hasDiscoveredHeart && isAttackTargetUsable(mem.discoveredHeartX, mem.discoveredHeartY)) {
                tx = mem.discoveredHeartX;
                ty = mem.discoveredHeartY;
            } else if (mem.hasDiscoveredRoom && isAttackTargetUsable(mem.discoveredRoomX, mem.discoveredRoomY)) {
                tx = mem.discoveredRoomX;
                ty = mem.discoveredRoomY;
            } else if ((mem.lastContactX || mem.lastContactY)
                       && isAttackTargetUsable(mem.lastContactX, mem.lastContactY)) {
                tx = mem.lastContactX;
                ty = mem.lastContactY;
            } else {
                // v16.2: Remember discovered enemy behind earth/walls so we dig a breach shaft toward them!
                if (unreachBreachX == 0 && unreachBreachY == 0) {
                    if (mem.hasDiscoveredHeart && (mem.discoveredHeartX || mem.discoveredHeartY)) {
                        unreachBreachX = mem.discoveredHeartX;
                        unreachBreachY = mem.discoveredHeartY;
                    } else if (mem.hasDiscoveredRoom && (mem.discoveredRoomX || mem.discoveredRoomY)) {
                        unreachBreachX = mem.discoveredRoomX;
                        unreachBreachY = mem.discoveredRoomY;
                    } else if (mem.lastContactX || mem.lastContactY) {
                        unreachBreachX = mem.lastContactX;
                        unreachBreachY = mem.lastContactY;
                    }
                }
                continue;
            }
        }

        int heroHarvestBonus = (isGoodHeroPlayer && prisonReadyForHeroes && tactics->goodHeroesSeen) ? 18000 : 0;
        // v29.0 A4-2 (#64) + A6-13 (Vulture / Third-Party Punish): NEVER reward observedPower == 0 (unscouted)!
        // Require fresh observedPower > 0 (age <= 900u), and give massive Vulture bonus if peakObservedPower dropped >= 35%!
        uint32_t contactAge = (tick >= mem.lastContactTick) ? (tick - mem.lastContactTick) : 0u;
        if (!isGoodHeroPlayer && mem.observedPower > 0 && contactAge <= 900u) {
            if (mem.observedPower * 100 < ownPower * 65) {
                heroHarvestBonus += 9000;
            }
            if (countLivingHostileKeepers(cp) >= 2 && mem.peakObservedPower >= 1000
                && mem.observedPower * 100 <= mem.peakObservedPower * 65) {
                heroHarvestBonus += 14000;
            }
        }
        // v15.4: Guarded Magic Box Assault — if a high-value guarded Magic Special Box lies near
        // this enemy's forces and our army has >= 1.35x power over its guards, prioritize clearing
        // the guards directly at the box to seize the Special!
        int guardedBoxBonus = 0;
        if (breachSlot < 0 && ownCount >= 6) {
            for (int si = 0; si < 16; ++si) {
                const auto &ss = tactics->discoveredSpecials[si];
                if (!ss.used || !ss.guarded || ss.guardPower <= 0) continue;
                if (tick >= ss.seenTick && (tick - ss.seenTick) > 1800u) continue;
                if (ownPower * 100 < ss.guardPower * 135) continue;
                if (!attackVisGrid) {
                    attackVisGrid = &getFairVisibilityGrid(cp, *tactics, 3, 5, attackVisW, attackVisH);
                }
                if (isCtaTargetBlocked(*tactics, ss.x, ss.y, tick)) continue;
                if (!isTileReachableByOpenGrid(cp, *attackVisGrid, attackVisW, attackVisH, ss.x, ss.y)) continue;
                // Confirm this enemy owns guards near the box
                bool enemyGuardsBox = false;
                for (dk2::CCreature *gc : safeOwnedCreatures(enemy)) {
                    if (gc->f3C_health <= 0 || isWorker(gc) || isUnconsciousBody(gc)
                        || (gc->stateFlags & 0x00200001u) != 0u || isEnemyHiddenOrCaptive(gc)) continue;
                    int gx = (int) (gc->f16_pos.x >> 12);
                    int gy = (int) (gc->f16_pos.y >> 12);
                    // FOW-OK: guarded by isGridCellVisible(*attackVisGrid, ...)
                    if (!isGridCellVisible(*attackVisGrid, attackVisW, attackVisH, gx, gy)) continue;
                    if (std::max(std::abs(gx - (int) ss.x), std::abs(gy - (int) ss.y)) <= 6) {
                        enemyGuardsBox = true;
                        break;
                    }
                }
                if (enemyGuardsBox) {
                    int valBonus = 16000 + magicSpecialValue(ss.typeId) * 6;
                    if (valBonus > guardedBoxBonus) {
                        guardedBoxBonus = valBonus;
                        tx = ss.x;
                        ty = ss.y;
                    }
                }
            }
        }
        // v29.0 A9-3 + A11-16 + A16-97 + v31.0 Wave E13-5 (Post-Elimination Closer & Multi-Keeper FFA):
        // Trigger on 1.3x overmatch (ownCount>=12) OR fairly observed damaged enemy Heart (<85% HP, ownCount>=10)!
        bool isFfaPlan = isMultiKeeperFfa(cp);
        int aliveHostilesPlan = countLivingHostileKeepers(cp);
        if (!isGoodHeroPlayer && mem.hasDiscoveredHeart && isFfaPlan
            && ownCount >= 10 && contactAge <= 1200u) {
            int ownAvgLv10 = tactics->attackReadyCacheValid ? tactics->attackReadyTop6LvTenths : 30;
            int refMaxHeartK = (mem.lastSeenHeartMaxHealth > 0)
                               ? mem.lastSeenHeartMaxHealth
                               : ((tactics->initialHeartHealth > 0)
                                  ? tactics->initialHeartHealth
                                  : ((dk2::g_pObj6F2550 && dk2::g_pObj6F2550->f3FB > 0) ? dk2::g_pObj6F2550->f3FB : 4000));
            bool woundedHeartKill = (mem.lastSeenHeartHealth > 0 && mem.lastSeenHeartTick > 0u
                                     && tick >= mem.lastSeenHeartTick && (tick - mem.lastSeenHeartTick) <= 1800u
                                     && (int64_t) mem.lastSeenHeartHealth * 100 < (int64_t) std::max(1, refMaxHeartK) * 85);
            bool clearOvermatch = (ownCount >= 12 && mem.observedPower > 0 && ownPower * 10 >= mem.observedPower * 13)
                                  || (ownCount >= 12 && mem.obsMaxLevel > 0 && ownAvgLv10 >= mem.obsMaxLevel * 10 + 15)
                                  || woundedHeartKill;
            if (clearOvermatch && (tactics->elimLockEnemyIdx < 0 || tactics->elimLockEnemyIdx == idx)) {
                tactics->elimLockEnemyIdx = (int8_t) idx;
                tactics->elimLockUntilTick = tick + 1800u;
            }
        }
        // v31.0 Wave E13-5 + E13b-4 (Post-Elimination Hunt 4->3 / 3->2 with overmatch guard):
        // Once at least one rival Keeper has fallen (aliveHostiles < initialHostileKeepers) and our army is
        // mature (combatCount >= 18 && avgLv >= 4.0), accelerate elimLock on the weakest remaining seen Keeper
        // ONLY when we have at least ~0.9x parity (never force suicide elimLock into a stronger boss!).
        if (!isGoodHeroPlayer && !tactics->situation.heartInDanger
            && tactics->initialHostileKeepers >= 2u
            && aliveHostilesPlan > 0 && aliveHostilesPlan < (int) tactics->initialHostileKeepers
            && ownCount >= 18) {
            PlayerEconomyStats clSt = computePlayerEconomyStats(cp->world, cp->cplayer);
            if (clSt.avgLevelTenths >= 40) {
                int ownPwrCl = std::max(400, refreshBeliefBlackboard(cp, *tactics).ownCombatPower);
                int weakSlot = -1;
                int weakKey = INT32_MAX;
                int weakObsPwr = 0;
                dk2::Pos2us *clHeart = cp->cplayer->getDungeonHeartPosition();
                int plGuardN10 = 0;
                for (uint16_t pT = cp->world->playerList.allocatedList; pT != 0 && plGuardN10 < 32; ++plGuardN10) {
                    auto *opC = (dk2::CPlayer *) getSceneObjectSafe(pT);
                    if (!opC) break;
                    uint16_t nextP = opC->nextIdx;
                    pT = (nextP == pT) ? 0u : nextP;
                    if (opC == cp->cplayer || opC->status != 0
                        || opC->f0_tagId == dk2::g_goodPlayerId || opC->f0_tagId == dk2::g_neutralPlayerId
                        || !cp->cplayer->fun_4BF390(opC->f0_tagId)) continue;
                    int ci = (int) (opC->playerNumber & 15u);
                    const auto &cm = tactics->enemyMemory[ci];
                    if (!cm.seen || !cm.hasDiscoveredHeart) continue;
                    int dCl = clHeart ? std::max(std::abs((int) cm.discoveredHeartX - (int) clHeart->x),
                                                 std::abs((int) cm.discoveredHeartY - (int) clHeart->y)) : 0;
                    int k = (cm.observedPower > 0 ? cm.observedPower * 10 : 50000) + dCl;
                    if (k < weakKey) {
                        weakKey = k;
                        weakSlot = ci;
                        weakObsPwr = cm.observedPower;
                    }
                }
                if (weakSlot == idx && (weakObsPwr == 0 || ownPwrCl * 10 >= weakObsPwr * 9)
                    && (tactics->elimLockEnemyIdx != (int8_t) weakSlot || tick >= tactics->elimLockUntilTick)) {
                    tactics->elimLockEnemyIdx = (int8_t) weakSlot;
                    tactics->elimLockUntilTick = tick + 1800u;
                    if (tactics->lastMkCloserLogTick == 0u || tick < tactics->lastMkCloserLogTick
                        || (tick - tactics->lastMkCloserLogTick) >= 360u) {
                        tactics->lastMkCloserLogTick = tick;
                        aiLog("[smart_ai] ffa-closer-lock: player=%d tick=%u aliveHostiles=%d/%d targetSlot=%d obsPwr=%d [mk-closer]",
                              (int) cp->cplayer->f0_tagId, tick, aliveHostilesPlan,
                              (int) tactics->initialHostileKeepers, weakSlot, weakObsPwr);
                    }
                }
            }
        }
        if (!isGoodHeroPlayer && tactics->elimLockEnemyIdx == idx && mem.hasDiscoveredHeart) {
            heroHarvestBonus += 24000;
        }
        // v31.0 Wave E13b-1 sync: Respect per-enemy anti-headbutt targetCooldownUntilTick in planFairAttack,
        // NEVER penalizing an active elimLock target or a wounded Heart < 85% (and capped at -18000 < breach/elimLock)!
        int ffaHeadbuttPen = 0;
        int refMaxHeartP = (mem.lastSeenHeartMaxHealth > 0)
                           ? mem.lastSeenHeartMaxHealth
                           : ((tactics->initialHeartHealth > 0)
                              ? tactics->initialHeartHealth
                              : ((dk2::g_pObj6F2550 && dk2::g_pObj6F2550->f3FB > 0) ? dk2::g_pObj6F2550->f3FB : 4000));
        bool woundedHeartPlan = (mem.hasDiscoveredHeart && mem.lastSeenHeartHealth > 0
                                 && (int64_t) mem.lastSeenHeartHealth * 100 < (int64_t) std::max(1, refMaxHeartP) * 85
                                 && mem.lastSeenHeartTick > 0u && tick >= mem.lastSeenHeartTick
                                 && (tick - mem.lastSeenHeartTick) <= 2400u);
        bool elimLockPlan = (tactics->elimLockEnemyIdx == idx && tick < tactics->elimLockUntilTick);
        if (!isGoodHeroPlayer && isFfaPlan && !elimLockPlan && !woundedHeartPlan
            && tick < mem.targetCooldownUntilTick) {
            bool hasOtherReady = false;
            int plGuardN11 = 0;
            for (uint16_t pT2 = cp->world->playerList.allocatedList; pT2 != 0 && plGuardN11 < 32; ++plGuardN11) {
                auto *op2 = (dk2::CPlayer *) getSceneObjectSafe(pT2);
                if (!op2) break;
                uint16_t nextP = op2->nextIdx;
                pT2 = (nextP == pT2) ? 0u : nextP;
                if (op2 == cp->cplayer || op2->status != 0
                    || op2->f0_tagId == dk2::g_goodPlayerId || op2->f0_tagId == dk2::g_neutralPlayerId
                    || !cp->cplayer->fun_4BF390(op2->f0_tagId)) continue;
                int oi = (int) (op2->playerNumber & 15u);
                if (oi == idx) continue;
                const auto &om = tactics->enemyMemory[oi];
                if (om.seen && (om.hasDiscoveredHeart || om.hasDiscoveredRoom || om.lastContactX || om.lastContactY)
                    && tick >= om.targetCooldownUntilTick) {
                    hasOtherReady = true;
                    break;
                }
            }
            if (hasOtherReady) {
                ffaHeadbuttPen = 18000;
            }
        }
        int score = (breachSlot >= 0 ? 50000 : 0) + (mem.hasDiscoveredRoom ? 10000 : 0)
                    + heroHarvestBonus + guardedBoxBonus - estEnemyPower - ffaHeadbuttPen;
        if (score > bestScore) {
            bestScore = score;
            bestEnemyIdx = idx;
            bestTargetX = tx;
            bestTargetY = ty;
            bestBreachSlot = breachSlot;
        }
    }

    if (bestEnemyIdx < 0) {
        if (ownCount >= std::max(4, (int) cp->iAMinimumCreatures)) {
            if (unreachBreachX || unreachBreachY) {
                // v29.0 A6-12: Deadlock Breaker explicitly invokes WeightedNavGrid computeAttackRouteOrder!
                if (deadlockBreakerActive) {
                    (void) computeAttackRouteOrder(cp, *tactics, (int) unreachBreachX, (int) unreachBreachY, tick);
                }
                if (tactics->lastFlankDigTick == 0u || tick < tactics->lastFlankDigTick
                    || (tick - tactics->lastFlankDigTick) >= 240u) {
                    int digX = -1, digY = -1, fDistSq = INT32_MAX;
                    int tagged = dispatchDigCorridorToward(cp, (int) unreachBreachX, (int) unreachBreachY,
                                                           6, digX, digY, fDistSq, nullptr, true);
                    if (tagged > 0) {
                        tactics->lastFlankDigTick = tick;
                        aiLog("[smart_ai] fair-vision-attacks: player=%d tick=%u breaching earth toward unreachable enemy (%u,%u) tagged=%d at (%d,%d)",
                              (int) cp->cplayer->f0_tagId, tick, (unsigned) unreachBreachX, (unsigned) unreachBreachY,
                              tagged, digX, digY);
                    }
                }
            } else if (shouldLogThrottled(tactics->fairAttackLogSet, tactics->lastFairAttackLogTick, tick, 360u)) {
                aiLog("[smart_ai] fair-vision-attacks: player=%d tick=%u holding attack (no fairly discovered enemy target; ownArmy=%d)",
                      (int) cp->cplayer->f0_tagId, tick, ownCount);
            }
            if (fairVisionGold() && !unreachBreachX && !unreachBreachY) {
                tryDispatchProspectDig(cp, *tactics, tick);
            }
        }
        return 0;
    }

    if (bestBreachSlot >= 0) {
        const dk2::AABBs &br = cp->enemyBreaches[bestEnemyIdx].tunnels[bestBreachSlot];
        cp->flags = (cp->flags & 0xD1FFFFFDu) | 0x11C00000u;
        cp->taskTimeCounter = 0;
        cp->digRoomAtX = (uint16_t) br.endX;
        cp->digRoomAtY = (uint16_t) br.endY;
        cp->digRoomAtCurrentX = (uint16_t) br.startX;
        cp->digRoomAtCurrentY = (uint16_t) br.startY;
        cp->enemyBreaches[bestEnemyIdx].tunnels[bestBreachSlot].startX = 0;
        cp->enemyBreaches[bestEnemyIdx].tunnels[bestBreachSlot].startY = 0;
        if (cp->enemyBreaches[bestEnemyIdx].tunnelsLeft > 0) {
            --cp->enemyBreaches[bestEnemyIdx].tunnelsLeft;
        }
        cp->cannotAttackCounter = ((uint32_t) cp->waitBeforeAttackingAgain) << 2;
        for (int t = 0; t < 8; ++t) {
            if (cp->enemyBreaches[bestEnemyIdx].tunnels[t].startX != 0) {
                cp->cannotAttackCounter = 0;
                break;
            }
        }
        tactics->fairCtaTargetX = bestTargetX;
        tactics->fairCtaTargetY = bestTargetY;
        tactics->fairCtaTargetEnemyIdx = bestEnemyIdx;
        if (shouldLogThrottled(tactics->fairAttackLogSet, tactics->lastFairAttackLogTick, tick, 120u)) {
            aiLog("[smart_ai] fair-vision-attacks: player=%d tick=%u breaching known tunnel -> enemyIdx=%d at (%u,%u)",
                  (int) cp->cplayer->f0_tagId, tick, bestEnemyIdx,
                  (unsigned) bestTargetX, (unsigned) bestTargetY);
        }
        return 1;
    }

    cp->playersAttackedFlags |= (uint16_t) (1u << bestEnemyIdx);
    cp->firstAttackFlag |= (uint16_t) (1u << bestEnemyIdx);
    tactics->fairCtaTargetX = bestTargetX;
    tactics->fairCtaTargetY = bestTargetY;
    tactics->fairCtaTargetEnemyIdx = bestEnemyIdx;

    if (shouldLogThrottled(tactics->fairAttackLogSet, tactics->lastFairAttackLogTick, tick, 120u)) {
        aiLog("[smart_ai] fair-vision-attacks: player=%d tick=%u attacking discovered enemyIdx=%d target=(%u,%u) ownPower=%d",
              (int) cp->cplayer->f0_tagId, tick, bestEnemyIdx,
              (unsigned) bestTargetX, (unsigned) bestTargetY, ownPower);
    }
    if (aiTelemetrySnapshots()) {
        char chosenBuf[64];
        snprintf(chosenBuf, sizeof(chosenBuf), "AttackEnemy%d(%u,%u)",
                 bestEnemyIdx, (unsigned) bestTargetX, (unsigned) bestTargetY);
        char reasonBuf[96];
        snprintf(reasonBuf, sizeof(reasonBuf), "ownPwr=%d score=%d", ownPower, bestScore);
        logAiDecision(cp, tactics, tick, "attack", chosenBuf, "Hold|Contain", reasonBuf);
    }
    return 1;
}

namespace patch::smart_ai::detail {

    uint32_t computeEmptyContactSightBackoff(uint8_t emptySightStreak) {
        if (emptySightStreak == 0u) return 0u;
        if (emptySightStreak == 1u) return 1200u;
        if (emptySightStreak == 2u) return 2400u;
        return 4800u;
    }

    bool isPointInSightDanger(const PlayerTactics &tactics, int x, int y, uint32_t tick) {
        if (tactics.sightDangerUntilTick == 0u || tick >= tactics.sightDangerUntilTick) return false;
        if (tactics.sightDangerX == 0u && tactics.sightDangerY == 0u) return false;
        return std::max(std::abs((int) tactics.sightDangerX - x),
                        std::abs((int) tactics.sightDangerY - y)) <= 8;
    }

    static uint8_t classifySightKindCode(const char *kindName) {
        if (!kindName) return 5u;
        if (std::strcmp(kindName, "DoorSniper") == 0
            || std::strcmp(kindName, "ActiveCtaBeam") == 0
            || std::strcmp(kindName, "CombatRear") == 0) {
            return 1u;
        }
        if (std::strcmp(kindName, "PreBridgeRecon") == 0
            || std::strcmp(kindName, "RouteRecon") == 0) {
            return 2u;
        }
        if (std::strcmp(kindName, "PreDigSafety") == 0
            || std::strcmp(kindName, "Poi") == 0
            || std::strcmp(kindName, "DebriefCheck") == 0) {
            return 3u;
        }
        if (std::strcmp(kindName, "QuietContact") == 0
            || std::strcmp(kindName, "StaleContact") == 0
            || std::strcmp(kindName, "PreAssault") == 0) {
            return 4u;
        }
        return 5u;
    }

    // v31.0 Wave N4-3/N4-4: Synchronous post-Sight intel harvest (dt = 0t, 13x13 window r=6).
    // 100% Fair visGrid-only (0 maphack): registers Specials immediately, populates HeroPocket verifiedHeroPwr,
    // triggers routeOrder replan on Rock/Lava/Turrets, marks sightDanger for suicide-assault avoidance,
    // and enforces empty-contact exponential backoff (1200 -> 2400 -> 4800t)!
    void harvestPostSightIntel(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                               int targetX, int targetY, const char *kindName,
                               int contactIdx, uint32_t tick) {
        if (!cp || !cp->world || !cp->cplayer) return;
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if (w <= 6 || h <= 6) return;
        uint16_t myTag = cp->cplayer->f0_tagId;
        int visW = 0, visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);

        int sawLiquid = 0;
        int sawLava = 0;
        int sawRock = 0;
        int sawHostileRoom = 0;
        int sawTurrets = 0;
        int y0 = std::max(1, targetY - 6);
        int y1 = std::min(h - 2, targetY + 6);
        int x0 = std::max(1, targetX - 6);
        int x1 = std::min(w - 2, targetX + 6);
        for (int ty = y0; ty <= y1; ++ty) {
            for (int tx = x0; tx <= x1; ++tx) {
                if (!isGridCellVisible(visGrid, visW, visH, tx, ty)) continue;
                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                if (!me) continue;
                uint8_t terr = me->arr6DA4A8_idx;
                if (terr == kTerrainWater) {
                    ++sawLiquid;
                } else if (terr == kTerrainLava) {
                    ++sawLiquid;
                    ++sawLava;
                } else if (terr == kTerrainImpenetrableRock) {
                    ++sawRock;
                }
                uint16_t ow = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                if (ow != 0u && ow != myTag && ow != dk2::g_neutralPlayerId && isHostileKeeperId(cp, ow)) {
                    if (rTag != 0u) ++sawHostileRoom;
                }
                if (isTileOrWorkPosInFiringZone(tactics, tx, ty, tick)) {
                    ++sawTurrets;
                }
            }
        }

        // Scan visible living enemies, Good Heroes, free neutrals & DungeonSpecial boxes strictly under isGridCellVisible!
        int sawEnemies = 0;
        int enemyPower = 0;
        int goodHeroCnt = 0;
        int goodHeroPwr = 0;
        int goodHeroX = 0, goodHeroY = 0;
        int sawNeutrals = 0;
        int sawSpecials = 0;
        int pGuard = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && pGuard < 32; ++pGuard) {
            dk2::CPlayer *op = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!op) break;
            pTag = op->nextIdx;
            if (op->f0_tagId == myTag) continue;
            bool isGood = (op->f0_tagId == dk2::g_goodPlayerId);
            bool isNeutral = (op->f0_tagId == dk2::g_neutralPlayerId);
            bool isHostile = isGood || (!isNeutral && isHostileKeeperId(cp, op->f0_tagId));

            // FOW-OK: guarded by isGridCellVisible before reading any enemy/neutral creature fields!
            forEachOwnedCreatureSafe(op, [&](dk2::CCreature *ec) -> bool {
                int cx = (int) (ec->f16_pos.x >> 12);
                int cy = (int) (ec->f16_pos.y >> 12);
                if (std::max(std::abs(cx - targetX), std::abs(cy - targetY)) > 6) return true;
                if (!isGridCellVisible(visGrid, visW, visH, cx, cy)) return true;
                if (ec->f3C_health <= 0 || !ec->creatureData || isWorker(ec)
                    || isUnconsciousBody(ec) || isEnemyHiddenOrCaptive(ec)) return true;
                int pwr = std::max(50, defenceFor(ec));
                if (isNeutral) {
                    ++sawNeutrals;
                } else if (isHostile) {
                    ++sawEnemies;
                    enemyPower += pwr;
                    if (isGood) {
                        ++goodHeroCnt;
                        goodHeroPwr += pwr;
                        goodHeroX = cx;
                        goodHeroY = cy;
                    }
                }
                return true;
            });

            // 1) Immediately register visible Magic Special Boxes in r<=6 into discoveredSpecials[16] (LRU by seenTick!)
            // FOW-OK: guarded by isGridCellVisible before reading CObject fields!
            int16_t objTag = op->ownedObject_first;
            for (int oGuard = 0; oGuard < 512 && objTag > 0 && objTag < 4096; ++oGuard) {
                if (!dk2::sceneObjectsPresent[objTag]) break;
                dk2::CThing *th = (dk2::CThing *) dk2::sceneObjects[objTag];
                if (!th) break;
                int16_t nextObj = (int16_t) th->fC_playerNodeY;
                if (th->fE_type == 2) {
                    const dk2::CObject *obj = (const dk2::CObject *) th;
                    int bx = (int) (obj->f16_pos.x >> 12);
                    int by = (int) (obj->f16_pos.y >> 12);
                    if (std::max(std::abs(bx - targetX), std::abs(by - targetY)) <= 6
                        && bx >= 1 && by >= 1 && cp->world->v_testCoordsInBounds_509090((uint32_t) bx, (uint32_t) by)
                        && isGridCellVisible(visGrid, visW, visH, bx, by)
                        && isMagicSpecialObject(obj) && (obj->flags & 2u) == 0u) {
                        ++sawSpecials;
                        dk2::MyMapElement *bme = cp->world->v_getMapElem(bx, by);
                        if (bme && (bme->_playerIdFFF & 0x0FFFu) == myTag) {
                            tactics.hasOwnedSpecialBox = true;
                        } else {
                            int slotIdx = -1;
                            int lruIdx = 0;
                            uint32_t lruTick = UINT32_MAX;
                            for (int si = 0; si < 16; ++si) {
                                if (tactics.discoveredSpecials[si].used && tactics.discoveredSpecials[si].tag == obj->f0_tagId) {
                                    slotIdx = si;
                                    break;
                                }
                                if (slotIdx < 0 && !tactics.discoveredSpecials[si].used) {
                                    slotIdx = si;
                                }
                                if (tactics.discoveredSpecials[si].used && tactics.discoveredSpecials[si].seenTick < lruTick) {
                                    lruTick = tactics.discoveredSpecials[si].seenTick;
                                    lruIdx = si;
                                }
                            }
                            if (slotIdx < 0) slotIdx = lruIdx;
                            auto &ss = tactics.discoveredSpecials[slotIdx];
                            if (!ss.used || ss.tag != obj->f0_tagId) {
                                ss.attempts = 0;
                                ss.lastDispatchTick = 0;
                                ss.bestApproachDist = 9999;
                            }
                            ss.tag = obj->f0_tagId;
                            ss.x = (uint16_t) bx;
                            ss.y = (uint16_t) by;
                            ss.typeId = obj->typeId;
                            ss.guarded = (sawEnemies > 0);
                            ss.guardPower = enemyPower;
                            ss.seenTick = tick;
                            ss.used = true;
                        }
                    }
                }
                if (nextObj == objTag) break;
                objTag = nextObj;
            }
        }

        const char *actionStr = "clear";
        uint8_t actionCode = 0u;

        // 2) PreDigSafety -> update StaticPoi & ActiveObjective verifiedHeroPwr/Cnt
        bool isPreDig = (kindName && std::strcmp(kindName, "PreDigSafety") == 0);
        if (isPreDig || goodHeroCnt > 0) {
            for (auto &poi : tactics.briefingPois) {
                if (poi.kind == PlayerTactics::StaticPoi::kHeroPocket
                    && std::max(std::abs((int) poi.x - targetX), std::abs((int) poi.y - targetY)) <= 8) {
                    poi.verifiedHeroCnt = (uint8_t) std::min(goodHeroCnt, 255);
                    poi.verifiedHeroPwr = goodHeroPwr;
                }
            }
            if (tactics.activeObjective.kind == PlayerTactics::StaticPoi::kHeroPocket
                && std::max(std::abs((int) tactics.activeObjective.x - targetX),
                            std::abs((int) tactics.activeObjective.y - targetY)) <= 8) {
                tactics.activeObjective.verifiedHeroCnt = (uint8_t) std::min(goodHeroCnt, 255);
                tactics.activeObjective.verifiedHeroPwr = goodHeroPwr;
            }
            if (goodHeroCnt > 0) {
                tactics.goodHeroesSeen = true;
                tactics.goodHeroX = (uint16_t) goodHeroX;
                tactics.goodHeroY = (uint16_t) goodHeroY;
                tactics.goodHeroCount = goodHeroCnt;
                tactics.goodHeroPower = goodHeroPwr;
                tactics.goodHeroLastSeenTick = tick;
                actionStr = "hero-intel";
                actionCode = 1u;
            }
        }

        // 3) PreBridgeRecon / RouteRecon -> replan 2D Dijkstra route immediately on Rock / Lava(!canStone) / Turrets!
        bool isBridgeRecon = (kindName && (std::strcmp(kindName, "PreBridgeRecon") == 0
                                           || std::strcmp(kindName, "RouteRecon") == 0));
        if (isBridgeRecon && tactics.routeOrder.active) {
            tactics.routeOrder.reconDone = true;
            bool canStoneNow = (cp->cplayer->fun_4BAB20(CRoom_typeId__StoneBridge) == 3)
                               && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId__StoneBridge);
            if (sawRock >= 8 || (sawLava > 0 && !canStoneNow) || sawTurrets >= 2) {
                tactics.lastNavGridTick = 0u;
                actionStr = "replan-route";
                actionCode = 2u;
            }
        }

        // 4) PreAssault / ActiveCtaBeam / CombatRear -> mark sightDanger if enemy force >= 1.6x our army or heavy turrets!
        bool isAssaultSight = (kindName && (std::strcmp(kindName, "PreAssault") == 0
                                            || std::strcmp(kindName, "ActiveCtaBeam") == 0
                                            || std::strcmp(kindName, "CombatRear") == 0));
        if (isAssaultSight && (enemyPower > 0 || sawTurrets >= 2)) {
            int ownArmyPwr = 0;
            for (dk2::CCreature *oc : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(oc) || oc->f3C_health <= 0) continue;
                ownArmyPwr += std::max(50, defenceFor(oc));
            }
            if (enemyPower * 100 >= std::max(400, ownArmyPwr) * 160
                || (sawTurrets >= 2 && enemyPower * 100 >= std::max(400, ownArmyPwr) * 100)) {
                tactics.sightDangerX = (uint16_t) targetX;
                tactics.sightDangerY = (uint16_t) targetY;
                tactics.sightDangerPower = enemyPower;
                tactics.sightDangerUntilTick = tick + 600u;
                actionStr = "danger-mark";
                actionCode = 3u;
            }
        }

        // 5) Wave N4-2: Empty-contact exponential backoff (1200 -> 2400 -> 4800t) on QuietContact / StaleContact!
        bool isContactSight = (kindName && (std::strcmp(kindName, "QuietContact") == 0
                                            || std::strcmp(kindName, "StaleContact") == 0));
        if (isContactSight || (contactIdx >= 0 && contactIdx < 16)) {
            int cIdx = contactIdx;
            if (cIdx < 0 || cIdx >= 16) {
                for (int ci = 0; ci < 16; ++ci) {
                    const auto &cm = tactics.enemyMemory[ci];
                    if (cm.seen && std::max(std::abs((int) cm.lastContactX - targetX),
                                            std::abs((int) cm.lastContactY - targetY)) <= 6) {
                        cIdx = ci;
                        break;
                    }
                }
            }
            if (cIdx >= 0 && cIdx < 16) {
                auto &cm = tactics.enemyMemory[cIdx];
                cm.lastSightScoutTick = tick;
                cm.lastSightCheckedTick = tick;
                if (sawEnemies == 0 && sawHostileRoom == 0) {
                    if (cm.emptySightStreak < 4u) ++cm.emptySightStreak;
                    uint32_t nextCd = computeEmptyContactSightBackoff(cm.emptySightStreak);
                    // Clear stale contact coords if no permanent room/heart sits there (NEVER touch E9-3 lastContactTick!)
                    if (!cm.hasDiscoveredRoom && !cm.hasDiscoveredHeart) {
                        cm.lastContactX = 0u;
                        cm.lastContactY = 0u;
                    }
                    actionStr = "empty-backoff";
                    actionCode = 4u;
                    aiLog("[smart_ai] fair-sight-of-evil: player=%d tick=%u empty-contact idx=%d pos=(%d,%d) streak=%u backoff=%ut [N4-empty-backoff]",
                          (int) myTag, tick, cIdx, targetX, targetY, (unsigned) cm.emptySightStreak, nextCd);
                } else {
                    cm.emptySightStreak = 0u;
                }
            }
        }

        if (actionCode == 0u) {
            if (sawSpecials > 0) { actionStr = "special-found"; actionCode = 5u; }
            else if (sawNeutrals > 0) { actionStr = "neutral-found"; actionCode = 6u; }
            else if (sawEnemies > 0) { actionStr = "enemy-spotted"; actionCode = 7u; }
        }

        // 6) Record into strict LRU SightIntelSlot[16] (evict exact tile match, else empty, else oldest castTick!)
        // v30.0 Wave E15-P1-4 (BUG-S5-03): Exact tile match avoids overwriting neighboring Sight slot & causing stale_sight_dup!
        int sIdx = -1;
        int lruIdx = 0;
        uint32_t lruTick = UINT32_MAX;
        for (int si = 0; si < 16; ++si) {
            const auto &sl = tactics.sightIntel[si];
            if (sl.used && sl.x == (uint16_t) targetX && sl.y == (uint16_t) targetY) {
                sIdx = si;
                break;
            }
            if (sIdx < 0 && !sl.used) {
                sIdx = si;
            }
            if (sl.used && sl.castTick < lruTick) {
                lruTick = sl.castTick;
                lruIdx = si;
            }
        }
        if (sIdx < 0) sIdx = lruIdx;
        auto &slot = tactics.sightIntel[sIdx];
        slot.x = (uint16_t) targetX;
        slot.y = (uint16_t) targetY;
        slot.castTick = tick;
        slot.kind = classifySightKindCode(kindName);
        slot.sawEnemies = (uint8_t) std::min(sawEnemies, 255);
        slot.enemyPower = enemyPower;
        slot.sawNeutrals = (uint8_t) std::min(sawNeutrals, 255);
        slot.sawSpecials = (uint8_t) std::min(sawSpecials, 255);
        slot.sawLiquid = (uint8_t) std::min(sawLiquid, 255);
        slot.sawRock = (uint8_t) std::min(sawRock, 255);
        slot.actionTaken = actionCode;
        slot.used = true;

        // Wave N4-4: Compact closed-loop outcome telemetry
        aiLog("[smart_ai] sight-intel: player=%d tick=%u kind=%s pos=(%d,%d) en=%d pwr=%d neut=%d spec=%d liq=%d rock=%d action=%s",
              (int) myTag, tick, kindName ? kindName : "Unknown", targetX, targetY,
              sawEnemies, enemyPower, sawNeutrals, sawSpecials, sawLiquid, sawRock, actionStr);
    }

    // v31.0 Wave N4-1: Unified Sight of Evil Cast Gate (ALL 3 casters route here!).
    // Enforces revealMapSpecialActive, hornyBank, computeArbitratedManaReserve(SightOfEvil),
    // spatial anti-dup (r<=6: 1200t empty / 360t active-combat / 180t DoorSniper), and dt=0t harvestPostSightIntel!
    bool tryCastFairSightOfEvil(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                int targetX, int targetY, const char *kindName,
                                uint32_t tick, int contactIdx,
                                bool isUrgentCombat, bool bypassHornyBank) {
        if (!cp || !cp->cplayer || !cp->world) return false;
        if ((cp->flags2 & MCPF2_UseSightOfEvil) == 0) return false;
        if (cp->cplayer->fun_4BAFA0(kSpellSightOfEvil) != 3) return false;
        if (tactics.revealMapSpecialActive) return false;
        int w = cp->world->v_getCMapWidth_508FA0();
        int h = cp->world->v_getCMapHeight_508FB0();
        if (targetX < 2 || targetY < 2 || targetX >= w - 2 || targetY >= h - 2) return false;

        int mana = cp->cplayer->mana;
        if (!bypassHornyBank && isHornyManaBankingActive(cp, &tactics, tick) && mana < 120000) {
            return false;
        }
        const char *sightArbReason = nullptr;
        int minMana = isUrgentCombat ? 15000
                      : (smartManaArbitrage()
                         ? std::max(15000, computeArbitratedManaReserve(cp, &tactics, ManaConsumer::SightOfEvil, &sightArbReason))
                         : 15000);
        if (mana < minMana) {
            if (!isUrgentCombat && smartManaArbitrage() && mana >= 10000
                && shouldLogThrottled(tactics.manaArbitrageLogSet, tactics.lastManaArbitrageLogTick, tick, 600u)) {
                aiLog("[smart_ai] mana-arbitrage: player=%d tick=%u consumer=%s held reserve=%d mana=%d cost=0 reason=%s",
                      (int) cp->cplayer->f0_tagId, tick, manaConsumerName(ManaConsumer::SightOfEvil),
                      minMana, mana, sightArbReason ? sightArbReason : "reserve");
            }
            return false;
        }

        // Spatial anti-duplicate check against LRU SightIntelSlot[16] (r <= 6):
        // DoorSniper=180t, active combat (ActiveCtaBeam/CombatRear)=360t, ALL non-combat recon=1260t!
        bool isDoorSniper = (kindName && std::strcmp(kindName, "DoorSniper") == 0);
        for (int si = 0; si < 16; ++si) {
            const auto &sl = tactics.sightIntel[si];
            if (!sl.used || tick < sl.castTick) continue;
            if (std::max(std::abs((int) sl.x - targetX), std::abs((int) sl.y - targetY)) <= 6) {
                uint32_t dedupCd = isDoorSniper ? 180u
                                   : (isUrgentCombat ? 360u : 1260u);
                if ((tick - sl.castTick) < dedupCd) {
                    if (tactics.lastSightDedupLogTick == 0u || tick < tactics.lastSightDedupLogTick
                        || (tick - tactics.lastSightDedupLogTick) >= 300u) {
                        tactics.lastSightDedupLogTick = tick;
                        aiLog("[smart_ai] fair-sight-of-evil: player=%d tick=%u skipped dup (%d,%d) kind=%s prev=(%u,%u dt=%ut cd=%ut) [N4-sight-dedup]",
                              (int) cp->cplayer->f0_tagId, tick, targetX, targetY,
                              kindName ? kindName : "Unknown", (unsigned) sl.x, (unsigned) sl.y,
                              (tick - sl.castTick), dedupCd);
                    }
                    return false;
                }
            }
        }

        dk2::Vec3i svec = {(targetX << 12) + 2048, (targetY << 12) + 2048, 0};
        if (!cp->cplayer->fun_4BBD30(kSpellSightOfEvil, &svec, nullptr)) {
            return false;
        }
        invalidateTickCaches(cp);
        tactics.fairSightAttempted = true;
        tactics.lastFairSightTick = tick;
        recordSightOfEvilReveal(tactics, targetX, targetY, tick);
        updateFairVisibilityAndMemory(cp);
        harvestPostSightIntel(cp, tactics, targetX, targetY, kindName, contactIdx, tick);
        return true;
    }

}  // namespace patch::smart_ai::detail

char patch::smart_ai::castFairSightOfEvil(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (tendancySpeedLeft <= 0 || !cp || !cp->cplayer || !cp->world) return tendancySpeedLeft;

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;

    uint32_t tick = cp->world->getGameTick();
    int w = cp->world->v_getCMapWidth_508FA0();
    int h = cp->world->v_getCMapHeight_508FB0();
    if (w <= 6 || h <= 6) return tendancySpeedLeft;

    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

    // v24.0 + v26.0 Wave 4A (#15): Fair Portal Discovery & Direct Dig — runs INDEPENDENT of SightOfEvil
    // availability/mana/cooldown! If we have < 2 owned Portals and a neutral Portal is fairly revealed, dig
    // around Rock & kTerrainGems straight to it; if ownedPortals == 0 (t=60..1200) and none revealed yet,
    // send ONE short quadrant scout ray at a time (stopping immediately once 1st Portal is revealed/claimed!).
    int ownedPortals = 0;
    {
        uint16_t rt = cp->cplayer->roomList;
        for (int g = 0; g < 128 && isValidRoomTag(rt); ++g) {
            dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rt];
            if (!rm) break;
            if (!rm->destroyed && !rm->beingDeleted && rm->typeId == CRoom_typeId_Entrance) ++ownedPortals;
            if (rm->playerRoomListNodeY == rt) break;
            rt = rm->playerRoomListNodeY;
        }
    }
    uint32_t neutralDigCd = (ownedPortals == 0) ? 90u : 240u;
    if ((tactics->lastPortalDigTick == 0u || tick < tactics->lastPortalDigTick
         || (tick - tactics->lastPortalDigTick) >= neutralDigCd)) {
        dk2::CPlayer *neutralPl = (dk2::CPlayer *) getSceneObjectSafe(dk2::g_neutralPlayerId);
        dk2::Pos2us *pHeart = cp->cplayer->getDungeonHeartPosition();
        if (neutralPl && pHeart) {
            auto recordFailedNeutralDig = [&](int fx, int fy, const char *reasonTag) -> uint32_t {
                int slot = -1;
                for (int fi = 0; fi < 8; ++fi) {
                    if ((tactics->failedNeutralDigX[fi] != 0 || tactics->failedNeutralDigY[fi] != 0)
                        && std::abs((int) tactics->failedNeutralDigX[fi] - fx) <= 3
                        && std::abs((int) tactics->failedNeutralDigY[fi] - fy) <= 3) {
                        slot = fi;
                        break;
                    }
                }
                if (slot < 0) {
                    slot = tactics->failedNeutralDigNext & 7;
                    tactics->failedNeutralDigNext = (slot + 1) & 7;
                    tactics->failedNeutralDigFails[slot] = 0u;
                }
                uint8_t fails = (tactics->failedNeutralDigFails[slot] < 3u)
                                ? (uint8_t) (tactics->failedNeutralDigFails[slot] + 1u)
                                : 3u;
                tactics->failedNeutralDigFails[slot] = fails;
                constexpr uint32_t kNeutralBackoff[3] = {300u, 900u, 1800u};
                uint32_t dur = kNeutralBackoff[fails - 1u];
                tactics->failedNeutralDigX[slot] = (int16_t) fx;
                tactics->failedNeutralDigY[slot] = (int16_t) fy;
                tactics->failedNeutralDigUntil[slot] = tick + dur;
                if (tactics->lastNeutralDedupLogTick == 0u || tick < tactics->lastNeutralDedupLogTick
                    || (tick - tactics->lastNeutralDedupLogTick) >= 300u) {
                    tactics->lastNeutralDedupLogTick = tick;
                    aiLog("[smart_ai] fair-neutral-room-dig: player=%d tick=%u backoff (%d,%d) dur=%ut fails=%u reason=%s [N1-ndig-dedup]",
                          (int) cp->cplayer->f0_tagId, tick, fx, fy, dur, (unsigned) fails, reasonTag);
                }
                return dur;
            };
            auto isNeutralDigOnBackoff = [&](int fx, int fy) -> bool {
                for (int fi = 0; fi < 8; ++fi) {
                    if (tactics->failedNeutralDigUntil[fi] > tick
                        && std::abs((int) tactics->failedNeutralDigX[fi] - fx) <= 3
                        && std::abs((int) tactics->failedNeutralDigY[fi] - fy) <= 3) {
                        return true;
                    }
                }
                return false;
            };
            int bestPX = -1, bestPY = -1, bestPScore = INT32_MAX;
            uint8_t bestPType = 0;
            int bestFallenSlot = -1;
            // v31.0 Wave E13b-4 (Portal Cap Guard): Cap Dead-Keeper Spoils Portal capture at < 3 owned Portals
            // (and !paydayTight for 3rd Portal) to prevent 4-6 Portal Lv1-fodder flood, PaydayTight bankruptcy,
            // and mid-CTA roster-culling storms inflating totalArmyLosses -> false heavy-losses!
            bool spoilsWindowAllowed = (!tactics->situation.heartInDanger
                                        && !(tactics->fairCtaActive && tactics->fairCtaIsDefense)
                                        && ownedPortals < 3
                                        && (ownedPortals < 2 || !tactics->paydayTight));
            const auto &activeObjNdig = evaluateBestMapObjective(cp, *tactics, tick);
            uint16_t nrt = neutralPl->roomList;
            for (int g = 0; g < 128 && isValidRoomTag(nrt); ++g) {
                dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[nrt];
                if (!rm) break;
                if (!rm->destroyed && !rm->beingDeleted) {
                    uint8_t rty = rm->typeId;
                    int px = (int) rm->centrePos.x, py = (int) rm->centrePos.y;
                    int fallenSlotR = (spoilsWindowAllowed && rty == CRoom_typeId_Entrance)
                                      ? findFallenSpoilsSlotNear(*tactics, px, py, tick) : -1;
                    bool isWantPortal = (rty == CRoom_typeId_Entrance && (ownedPortals < 2 || fallenSlotR >= 0));
                    bool isValuableNeutralTech = (rty == CRoom_typeId_CombatPit || rty == CRoom_typeId_Library
                                                  || rty == CRoom_typeId_Workshop || rty == CRoom_typeId_Prison
                                                  || rty == CRoom_typeId_TortureRoom || rty == CRoom_typeId_Temple
                                                  || rty == CRoom_typeId_Graveyard || rty == CRoom_typeId_unk_7
                                                  || rty == CRoom_typeId_Treasury);
                    if (isWantPortal || isValuableNeutralTech) {
                        int fsx = (int) rm->firstSlab.x, fsy = (int) rm->firstSlab.y;
                        // Strictly 100% fair: ONLY dig to neutral rooms already fairly revealed/explored (center or edge slab)!
                        bool roomRevealed = isTileExplored(*tactics, px, py) || isGridCellVisible(visGrid, visW, visH, px, py)
                                            || ((fsx > 0 || fsy > 0)
                                                && (isTileExplored(*tactics, fsx, fsy) || isGridCellVisible(visGrid, visW, visH, fsx, fsy)));
                        if (roomRevealed) {
                            if (isPeaceTruceActive(tick)) {
                                bool closerToEnemy = false;
                                int pgNr = 0;
                                for (uint16_t pTagNr = cp->world->playerList.allocatedList; pTagNr != 0 && pgNr < 32; ++pgNr) {
                                    dk2::CPlayer *op = (dk2::CPlayer *) getSceneObjectSafe(pTagNr);
                                    if (!op) break;
                                    pTagNr = op->nextIdx;
                                    if (op->f0_tagId == cp->cplayer->f0_tagId || !isHostileKeeperId(cp, op->f0_tagId)) continue;
                                    if (dk2::Pos2us *eh = op->getDungeonHeartPosition()) {
                                        int dOwn = (px - (int) pHeart->x) * (px - (int) pHeart->x) + (py - (int) pHeart->y) * (py - (int) pHeart->y);
                                        int dEn  = (px - (int) eh->x) * (px - (int) eh->x) + (py - (int) eh->y) * (py - (int) eh->y);
                                        if (dEn < dOwn) { closerToEnemy = true; break; }
                                    }
                                }
                                if (closerToEnemy) continue;
                            }
                            int dSq = (px - (int) pHeart->x) * (px - (int) pHeart->x)
                                      + (py - (int) pHeart->y) * (py - (int) pHeart->y);
                            if (isWantPortal || dSq <= 26 * 26) {
                                // Audit Fix (3.4) + v31.0 Wave N1-3: 8-slot exponential backoff cooldown!
                                if (isNeutralDigOnBackoff(px, py)) continue;
                                dk2::CRoom *alreadyOwn = nullptr;
                                bool missingThisRoom = (cp->cplayer->findRoomOfType((char) rty, &alreadyOwn) == 0);
                                int sc = dSq;
                                if (fallenSlotR >= 0) sc -= 50000;
                                else if (isWantPortal) sc -= 300;
                                else if (rty == CRoom_typeId_CombatPit && missingThisRoom) sc -= 260;
                                else if (missingThisRoom) sc -= 160;
                                else sc += 120;
                                if (activeObjNdig.horizon != 0u
                                    && std::abs(px - (int) activeObjNdig.x) <= 3
                                    && std::abs(py - (int) activeObjNdig.y) <= 3) {
                                    sc -= 200;
                                }
                                if (sc < bestPScore) {
                                    bestPScore = sc;
                                    bestPX = px;
                                    bestPY = py;
                                    bestPType = rty;
                                    bestFallenSlot = fallenSlotR;
                                }
                            }
                        }
                    }
                }
                if (rm->playerRoomListNodeY == nrt) break;
                nrt = rm->playerRoomListNodeY;
            }
            // v27.0 Live-Spectator Fix + v31.0 Wave E13-4 + v30.0 Wave E16-P1-5:
            // Always allow briefingPois to compete fairly by sc < bestPScore (never starve closer Portal behind a distant NeutralRoom!).
            if (patch::smart_ai::fairStaticMapBriefing()) {
                for (const PlayerTactics::StaticPoi &poi : tactics->briefingPois) {
                    if (poi.scouted || isPoiOnCooldown(poi, tick)) continue;
                    // Audit Fix (#4) + v31.0 Wave N1-3: Respect 8-slot exponential backoff for briefingPois too!
                    if (isNeutralDigOnBackoff((int) poi.x, (int) poi.y)) continue;
                    int fallenSlotB = (spoilsWindowAllowed && poi.kind == PlayerTactics::StaticPoi::kPortal)
                                      ? findFallenSpoilsSlotNear(*tactics, (int) poi.x, (int) poi.y, tick) : -1;
                    bool isBPortal = (poi.kind == PlayerTactics::StaticPoi::kPortal && (ownedPortals < 2 || fallenSlotB >= 0));
                    bool isBNeutralRoom = (poi.kind == PlayerTactics::StaticPoi::kNeutralRoom);
                    if (!isBPortal && !isBNeutralRoom) continue;
                    // v31.0 Wave N1-3 (100% Fair visGrid-only): Skip Portals/NeutralRooms already visibly owned
                    // by us or a hostile Keeper (NEVER reads _playerIdFFF without isGridCellVisible!).
                    if (isGridCellVisible(visGrid, visW, visH, (int) poi.x, (int) poi.y)) {
                        dk2::MyMapElement *pmeV = cp->world->v_getMapElem((int) poi.x, (int) poi.y);
                        if (pmeV) {
                            uint16_t pOwnV = (uint16_t) (pmeV->_playerIdFFF & 0x0FFFu);
                            if (pOwnV == cp->cplayer->f0_tagId
                                || (pOwnV != 0u && pOwnV != dk2::g_neutralPlayerId
                                    && isHostileKeeperId(cp, pOwnV))) {
                                recordFailedNeutralDig((int) poi.x, (int) poi.y, "visibly-owned");
                                continue;
                            }
                        }
                    }
                    int dSq = ((int) poi.x - (int) pHeart->x) * ((int) poi.x - (int) pHeart->x)
                              + ((int) poi.y - (int) pHeart->y) * ((int) poi.y - (int) pHeart->y);
                    if (!isBPortal && dSq > 26 * 26) continue;
                    // v28.0 Phase F8 (#37) + F11 (#64): Never dig an opening tunnel straight across the map to an
                    // enemy Keeper's corner Portal! When ownedPortals >= 1 (< 3000t) skip any enemy-half Portal;
                    // when ownedPortals == 0 (< 2400t) skip clearly enemy corner Portals (dSq > 24*24 && dSq > dEnSq*2,
                    // OR when another non-enemy Portal exists in briefingPois — never bans the lone Portal on asymmetric maps!).
                    if (isBPortal && tick < (ownedPortals >= 1 ? 3000u : 2400u) && !tactics->briefingEnemyStarts.empty()) {
                        bool enemyHalfPortal = false;
                        bool farEnemyCorner = false;
                        for (const auto &es : tactics->briefingEnemyStarts) {
                            int dEnSq = ((int) poi.x - (int) es.heartX) * ((int) poi.x - (int) es.heartX)
                                        + ((int) poi.y - (int) es.heartY) * ((int) poi.y - (int) es.heartY);
                            if (dSq > dEnSq + 100) enemyHalfPortal = true;
                            if (dSq > 24 * 24 && dSq > dEnSq * 2) farEnemyCorner = true;
                        }
                        if (ownedPortals >= 1) {
                            if (enemyHalfPortal) continue;
                        } else if (enemyHalfPortal) {
                            bool hasCloserNonEnemyPortal = farEnemyCorner;
                            if (!hasCloserNonEnemyPortal) {
                                for (const PlayerTactics::StaticPoi &opoi : tactics->briefingPois) {
                                    if (opoi.kind != 1u || (&opoi == &poi)) continue;
                                    int odSq = ((int) opoi.x - (int) pHeart->x) * ((int) opoi.x - (int) pHeart->x)
                                               + ((int) opoi.y - (int) pHeart->y) * ((int) opoi.y - (int) pHeart->y);
                                    bool oIsEn = false;
                                    for (const auto &es : tactics->briefingEnemyStarts) {
                                        int odEnSq = ((int) opoi.x - (int) es.heartX) * ((int) opoi.x - (int) es.heartX)
                                                     + ((int) opoi.y - (int) es.heartY) * ((int) opoi.y - (int) es.heartY);
                                        if (odSq > odEnSq + 100) { oIsEn = true; break; }
                                    }
                                    if (!oIsEn) { hasCloserNonEnemyPortal = true; break; }
                                }
                            }
                            if (hasCloserNonEnemyPortal) continue;
                        }
                    }
                    if (isPeaceTruceActive(tick)) {
                        bool enemyHalfBp = false;
                        int pgBp = 0;
                        for (uint16_t pTagBp = cp->world->playerList.allocatedList; pTagBp != 0 && pgBp < 32; ++pgBp) {
                            dk2::CPlayer *op = (dk2::CPlayer *) getSceneObjectSafe(pTagBp);
                            if (!op) break;
                            pTagBp = op->nextIdx;
                            if (op->f0_tagId == cp->cplayer->f0_tagId || !isHostileKeeperId(cp, op->f0_tagId)) continue;
                            if (op->f0_tagId == dk2::g_goodPlayerId || op->f0_tagId == dk2::g_neutralPlayerId) continue;
                            dk2::Pos2us *eh = op->getDungeonHeartPosition();
                            if (!eh || (eh->x == 0 && eh->y == 0)) continue;
                            int dEnSq = ((int) poi.x - (int) eh->x) * ((int) poi.x - (int) eh->x)
                                        + ((int) poi.y - (int) eh->y) * ((int) poi.y - (int) eh->y);
                            if (dSq + 80 >= dEnSq) {
                                enemyHalfBp = true;
                                break;
                            }
                        }
                        if (enemyHalfBp) continue;
                    }
                    int sc = dSq - (fallenSlotB >= 0 ? 50000 : (isBPortal ? 400 : 120));
                    if (sc < bestPScore) {
                        bestPScore = sc;
                        bestPX = (int) poi.x;
                        bestPY = (int) poi.y;
                        bestPType = isBPortal ? CRoom_typeId_Entrance : 0u;
                        bestFallenSlot = fallenSlotB;
                    }
                }
            }
            bool neutralDigSucceeded = false;
            if (bestPX > 0 && bestPY > 0) {
                int sx = -1, sy = -1, fdSq = INT32_MAX;
                int dug = dispatchDigCorridorToward(cp, bestPX, bestPY, 10, sx, sy, fdSq);
                if (dug > 0) {
                    neutralDigSucceeded = true;
                    tactics->lastPortalDigTick = tick;
                    tactics->lastNeutralInProgStreak = 0u;
                    tactics->lastNeutralInProgTick = 0u;
                    if (bestFallenSlot >= 0) {
                        tactics->lastMkSpoilsLogTick = tick;
                        aiLog("[smart_ai] dead-keeper-spoils: player=%d tick=%u fallenSlot=%d portal=(%d,%d) dug=%d [mk-spoils]",
                              (int) cp->cplayer->f0_tagId, tick, bestFallenSlot, bestPX, bestPY, dug);
                    }
                    aiLog("[smart_ai] fair-neutral-room-dig: player=%d tick=%u digging %d tile(s) at (%d,%d) -> neutral room=%u(%d,%d)",
                          (int) cp->cplayer->f0_tagId, tick, dug, sx, sy, (unsigned) bestPType, bestPX, bestPY);
                } else {
                    // v28.0 Phase F11 (#64) + v31.0 Wave N2-3: Expand Imp ferry from neutral Portal to open
                    // reachable valuable NeutralRooms (CombatPit/Library/Temple/Workshop/Treasury/ManaVault)!
                    // Strict safety guards: !isImpCarryingCargo, lastDroppedCounter>=50u, 0 visGrid enemies r<=6,
                    // protect wall-alcove reinforcing Imps near Library/Workshop, and call rememberImpMove()!
                    bool portalImpClaimed = false;
                    uint16_t myTagP = cp->cplayer->f0_tagId;
                    bool isFerryableNeutralRoom = (bestPType == CRoom_typeId_Entrance
                                                   || bestPType == CRoom_typeId_CombatPit
                                                   || bestPType == CRoom_typeId_Library
                                                   || bestPType == CRoom_typeId_Temple
                                                   || bestPType == CRoom_typeId_Workshop
                                                   || bestPType == CRoom_typeId_Treasury
                                                   || bestPType == 0u);
                    if (isFerryableNeutralRoom && tendancySpeedLeft > 0
                        && !tactics->situation.heartInDanger
                        && isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) bestPX, (uint16_t) bestPY)
                        && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, bestPX, bestPY, 6) == 0) {
                        bool impNearPortal = false;
                        for (dk2::CCreature *ic : safeOwnedCreatures(cp->cplayer)) {
                            if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || isUnconsciousBody(ic)) continue;
                            int ix = (int) (ic->f16_pos.x >> 12), iy = (int) (ic->f16_pos.y >> 12);
                            if (std::max(std::abs(ix - bestPX), std::abs(iy - bestPY)) <= 3) {
                                impNearPortal = true;
                                break;
                            }
                        }
                        if (!impNearPortal) {
                            dk2::CCreature *claimImp = nullptr;
                            int bestImpSc = INT32_MIN;
                            for (dk2::CCreature *ic : safeOwnedCreatures(cp->cplayer)) {
                                if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || !ic->_belongsTo((int16_t) myTagP)) continue;
                                if (cp->cplayer->hasThingInHand(ic->f0_tagId)) continue;
                                if (isImpCarryingCargo(ic)) continue;
                                if (ic->lastDroppedCounter < 50u || ic->cstate.currentStateId == 0x4C) continue;
                                if (isImpOnProtectedTask(*tactics, ic, tick)) continue;
                                if (ic->cstate.currentStateId == 21
                                    && (isCreatureInOwnLibrary(cp->world, myTagP, ic)
                                        || isCreatureInOwnWorkshop(cp->world, myTagP, ic))) {
                                    continue;  // Protect wall-alcove reinforcing Imps in Library/Workshop!
                                }
                                if (creatureHealthPercent(ic) < 60) continue;
                                int sc = (ic->level >= 4 ? 10000 : 0) + (ic->cstate.sub_478A20() == 5 ? 500 : 0)
                                         - std::min(distanceToThreatSq(ic, (uint16_t) bestPX, (uint16_t) bestPY), 4000);
                                if (sc > bestImpSc) { bestImpSc = sc; claimImp = ic; }
                            }
                            if (claimImp) {
                                uint16_t dropX = 0, dropY = 0;
                                bool foundBorder = false, bestIsBorder = false;
                                int bestDistSq = INT32_MAX;
                                constexpr int kPD4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                                for (int dy = -14; dy <= 14; ++dy) {
                                    int ty = bestPY + dy;
                                    if (ty < 1 || ty >= h - 1) continue;
                                    for (int dx = -14; dx <= 14; ++dx) {
                                        int tx = bestPX + dx;
                                        if (tx < 1 || tx >= w - 1) continue;
                                        int dSq = dx * dx + dy * dy;
                                        if (bestIsBorder && dSq >= bestDistSq) continue;
                                        dk2::MyMapElement *dme = cp->world->v_getMapElem(tx, ty);
                                        if (!dme || (dme->_playerIdFFF & 0x0FFFu) != myTagP) continue;
                                        if (!isImpWalkableFloorOrBridge(cp->world, dme)) continue;
                                        if (!dk2::checkPlayerAllowToDrop(cp->world, myTagP, (dk2::CThing *) claimImp, tx, ty)) continue;
                                        if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, tx, ty, 6) > 0) continue;
                                        bool adjUncl = false;
                                        for (int od = 0; od < 4; ++od) {
                                            int ax = tx + kPD4[od][0], ay = ty + kPD4[od][1];
                                            if (ax < 1 || ay < 1 || ax >= w - 1 || ay >= h - 1) continue;
                                            dk2::MyMapElement *ame = cp->world->v_getMapElem(ax, ay);
                                            if (ame && (ame->_playerIdFFF & 0x0FFFu) != myTagP
                                                && isImpWalkableFloorOrBridge(cp->world, ame)) {
                                                adjUncl = true; break;
                                            }
                                        }
                                        if ((adjUncl && (!bestIsBorder || dSq < bestDistSq))
                                            || (!bestIsBorder && dSq < bestDistSq)) {
                                            bestIsBorder = adjUncl;
                                            bestDistSq = dSq;
                                            dropX = (uint16_t) tx;
                                            dropY = (uint16_t) ty;
                                            foundBorder = true;
                                        }
                                    }
                                }
                                if (foundBorder && safeMoveCreatureToTile(cp, claimImp, dropX, dropY, "neutral-portal-claim")) {
                                    portalImpClaimed = true;
                                    neutralDigSucceeded = true;
                                    tactics->lastPortalDigTick = tick;
                                    tactics->lastNeutralInProgStreak = 0u;
                                    tactics->lastNeutralInProgTick = 0u;
                                    rememberImpMove(*tactics, claimImp->f0_tagId, tick, true, 120);
                                    recordTagCooldown(tactics->selfPreserveCooldowns, 32,
                                                      tactics->selfPreserveCooldownNext, claimImp->f0_tagId, tick, true);
                                    if (tendancySpeedLeft > 0) --tendancySpeedLeft;
                                    if (bestPType == CRoom_typeId_Entrance) {
                                        if (bestFallenSlot >= 0) {
                                            tactics->lastMkSpoilsLogTick = tick;
                                            aiLog("[smart_ai] dead-keeper-spoils: player=%d tick=%u fallenSlot=%d portal=(%d,%d) dug=0 [mk-spoils]",
                                                  (int) myTagP, tick, bestFallenSlot, bestPX, bestPY);
                                        }
                                        aiLog("[smart_ai] neutral-portal-claim: player=%d tick=%u dropped imp=%d(lv%d) -> (%u,%u) toward neutral Portal(%d,%d)",
                                              (int) myTagP, tick, (int) claimImp->f0_tagId, (int) claimImp->level,
                                              (unsigned) dropX, (unsigned) dropY, bestPX, bestPY);
                                    } else {
                                        aiLog("[smart_ai] neutral-room-claim: player=%d tick=%u dropped imp=%d(lv%d) -> (%u,%u) toward neutral room=%u(%d,%d) [N2-neutral-room-claim]",
                                              (int) myTagP, tick, (int) claimImp->f0_tagId, (int) claimImp->level,
                                              (unsigned) dropX, (unsigned) dropY, (unsigned) bestPType, bestPX, bestPY);
                                    }
                                    if (tendancySpeedLeft <= 0) return 0;
                                }
                            }
                        } else {
                            // Imp already claiming right beside this open neutral room/Portal — don't ban it!
                            portalImpClaimed = true;
                            neutralDigSucceeded = true;
                            tactics->lastPortalDigTick = tick;
                            tactics->lastNeutralInProgStreak = 0u;
                            tactics->lastNeutralInProgTick = 0u;
                        }
                    }
                    if (!portalImpClaimed) {
                        // v29.0 A16-91 + v31.0 Wave N1-3 (Narrow <=3t Corridor Strip + In-Progress Streak Backoff):
                        // Scan taskList[1] directly (O(tasks), 0 W*H loop!) for tiles strictly within <= 8t of
                        // target OR within a <= 3t perpendicular corridor strip along Heart -> Portal!
                        int activePortalDigTasks = 0;
                        if (bestPType == CRoom_typeId_Entrance && cp->cplayer->taskStack
                            && cp->cplayer->taskStack->numberInTaskList[1] > 0u) {
                            int64_t hxP = (int64_t) pHeart->x;
                            int64_t hyP = (int64_t) pHeart->y;
                            int64_t segDx = (int64_t) bestPX - hxP;
                            int64_t segDy = (int64_t) bestPY - hyP;
                            int64_t segLenSq = segDx * segDx + segDy * segDy;
                            dk2::MyTask pTask{};
                            if (cp->cplayer->taskStack->getTaskByListHeadIdx(1u, (char *) &pTask)) {
                                for (int pg = 0; pg < 256 && activePortalDigTasks < 3; ++pg) {
                                    int64_t txP = (int64_t) pTask.positionX;
                                    int64_t tyP = (int64_t) pTask.positionY;
                                    int chebToGoal = (int) std::max(std::abs(txP - (int64_t) bestPX),
                                                                    std::abs(tyP - (int64_t) bestPY));
                                    bool onNarrowStrip = (chebToGoal <= 8);
                                    if (!onNarrowStrip && segLenSq > 0) {
                                        int64_t relX = txP - hxP;
                                        int64_t relY = tyP - hyP;
                                        int64_t dot = relX * segDx + relY * segDy;
                                        int64_t cross = relX * segDy - relY * segDx;
                                        int64_t dTileSq = (txP - (int64_t) bestPX) * (txP - (int64_t) bestPX)
                                                          + (tyP - (int64_t) bestPY) * (tyP - (int64_t) bestPY);
                                        if (dot >= 0 && dot <= segLenSq && dTileSq < segLenSq
                                            && (cross * cross) <= 9 * segLenSq) {
                                            onNarrowStrip = true;
                                        }
                                    }
                                    if (onNarrowStrip) {
                                        ++activePortalDigTasks;
                                    }
                                    if (!cp->cplayer->taskStack->getTaskByIdx(pTask.id, &pTask)) break;
                                }
                            }
                        }
                        bool repeatInProgStall = false;
                        if (activePortalDigTasks > 0) {
                            bool sameInProg = (std::abs((int) tactics->lastNeutralInProgX - bestPX) <= 3
                                               && std::abs((int) tactics->lastNeutralInProgY - bestPY) <= 3
                                               && tactics->lastNeutralInProgTick > 0u
                                               && tick >= tactics->lastNeutralInProgTick
                                               && (tick - tactics->lastNeutralInProgTick) <= 480u);
                            if (sameInProg) {
                                if (tactics->lastNeutralInProgStreak < 10u) ++tactics->lastNeutralInProgStreak;
                            } else {
                                tactics->lastNeutralInProgX = (int16_t) bestPX;
                                tactics->lastNeutralInProgY = (int16_t) bestPY;
                                tactics->lastNeutralInProgStreak = 1u;
                            }
                            tactics->lastNeutralInProgTick = tick;
                            if (tactics->lastNeutralInProgStreak >= 3u) {
                                repeatInProgStall = true;
                                tactics->lastNeutralInProgStreak = 0u;
                                tactics->lastNeutralInProgTick = 0u;
                            }
                        }
                        if (activePortalDigTasks > 0 && !repeatInProgStall) {
                            neutralDigSucceeded = true;
                            tactics->lastPortalDigTick = tick;
                            aiLog("[smart_ai] fair-neutral-room-dig: player=%d tick=%u in-progress (%d active dig tiles) -> neutral room=%u(%d,%d)",
                                  (int) cp->cplayer->f0_tagId, tick, activePortalDigTasks, (unsigned) bestPType, bestPX, bestPY);
                        } else {
                            // Audit Fix (3.4) + v31.0 Wave N1-3: Exponential 300->900->1800t backoff in 8-slot table!
                            recordFailedNeutralDig(bestPX, bestPY, repeatInProgStall ? "in-progress-stall" : "unreachable");
                        }
                    }
                }
            }
            if (!neutralDigSucceeded && !patch::smart_ai::fairStaticMapBriefing() && ownedPortals == 0 && tick >= 40u && tick <= 1800u
                       && !tactics->situation.heartInDanger
                       && playerActiveImpTaskCount(cp) < 12) {
                // v26.0 + v27.0 Live-Spectator Fix: Fast 90t 0-portal radial search around Dungeon Heart!
                // Fan out inward cardinal rays FIRST (where starter Portals & starter gold veins sit on 95% of maps!),
                // then diagonal/corner rays, so Keepers NEVER stall for 600+ ticks missing a Portal 12 tiles away!
                int inX = ((int) pHeart->x < w / 2) ? 1 : -1;
                int inY = ((int) pHeart->y < h / 2) ? 1 : -1;
                int rayDirs[8][2] = {
                    {0, inY},    {inX, 0},    {inX, inY},   {-inX, inY},
                    {inX, -inY}, {0, -inY},   {-inX, 0},    {-inX, -inY}
                };
                for (int tries = 0; tries < 8; ++tries) {
                    int qi = (int) ((tactics->portalScoutQuadIdx + (uint8_t) tries) & 7u);
                    int qx = std::clamp((int) pHeart->x + rayDirs[qi][0] * 14, 3, w - 4);
                    int qy = std::clamp((int) pHeart->y + rayDirs[qi][1] * 14, 3, h - 4);
                    if (std::max(std::abs(qx - (int) pHeart->x), std::abs(qy - (int) pHeart->y)) < 4) continue;
                    int sx = -1, sy = -1, fdSq = INT32_MAX;
                    int dug = dispatchDigCorridorToward(cp, qx, qy, 10, sx, sy, fdSq);
                    tactics->portalScoutQuadIdx = (uint8_t) ((qi + 1) & 7);
                    if (dug > 0) {
                        tactics->lastPortalDigTick = tick;
                        aiLog("[smart_ai] fair-portal-scout: player=%d tick=%u 0-portal opening ray q=%d dug %d tile(s) at (%d,%d) -> (%d,%d)",
                              (int) cp->cplayer->f0_tagId, tick, qi, dug, sx, sy, qx, qy);
                        break;
                    }
                }
            }
        }
    }

    // Respect mapmaker MCPF2_UseSightOfEvil flag strictly for the actual SightOfEvil spell cast
    // (Portal Discovery above still runs independently so 0-portal maps never deadlock!).
    if ((cp->flags2 & MCPF2_UseSightOfEvil) == 0) return tendancySpeedLeft;
    if (cp->cplayer->fun_4BAFA0(kSpellSightOfEvil) != 3) return tendancySpeedLeft;
    // v15.5b: If RevealMap special is active, the entire map is already revealed — never burn SightOfEvil mana!
    if (tactics->revealMapSpecialActive) return tendancySpeedLeft;

    int mana = cp->cplayer->mana;
    int maxMana = std::max(1, cp->cplayer->maxMana);
    int preManaPct = std::clamp((int) ((int64_t) mana * 100 / maxMana), 0, 100);
    // v29.0 A4-2 (#61 Tier 1 Active-CTA Forward Beam & Tier 2 Route-Gap Recon):
    // Bypass the 240t macro sector cooldown for high-value tactical Sight of Evil during active offensive CTA
    // (7-9 tiles AHEAD of flag, 90t CD, mana >= 25%) or Route-Order Fog/Liquid recon (120t CD)!
    // v29.0 A5-2 (#5): Expire stale routeOrder (>1200t) or already-explored Fog breach (strictly obstacleKind==1u
    // so Liquid/PreBridgeRecon orders remain alive for tickSmartBridgeBuilder!).
    if (tactics->routeOrder.active) {
        bool expiredRo = (tick >= tactics->routeOrder.createdTick && (tick - tactics->routeOrder.createdTick) > 1200u);
        bool exploredFogRo = (tactics->routeOrder.obstacleKind == 1u
                              && isTileExplored(*tactics, (int) tactics->routeOrder.breachX, (int) tactics->routeOrder.breachY));
        if (expiredRo || exploredFogRo) {
            tactics->clearRouteOrder();
        }
    }

    bool fastTacticalSightNow = false;
    int fastSightX = -1, fastSightY = -1;
    const char *fastSightKind = nullptr;
    bool sightSafeBudget = !tactics->situation.heartInDanger && !isHornyManaBankingActive(cp, tactics, tick);
    if (sightSafeBudget && (cp->flags & MCPF_CallToArmsInUse) != 0 && !tactics->fairCtaIsDefense && preManaPct >= 25 && mana >= 15000
        && (tactics->lastCombatSightTick == 0u || tick < tactics->lastCombatSightTick
            || (tick - tactics->lastCombatSightTick) >= 90u)) {
        dk2::Pos2us *cHeart = cp->cplayer->getDungeonHeartPosition();
        int ctaX = cp->callToArmsPos.x >> 12;
        int ctaY = cp->callToArmsPos.y >> 12;
        // v29.0 A16-28: Never steal Heal mana at 8k-25k while enemies are ALREADY visible on the CTA flag!
        int visNearCta = (ctaX > 2 && ctaY > 2)
                         ? countFairEnemyCombatNearTile(cp, visGrid, visW, visH, ctaX, ctaY, 7)
                         : 0;
        bool beamManaOk = (visNearCta == 0) ? (mana >= 15000 && preManaPct >= 25)
                                            : (mana >= 30000 && preManaPct >= 35);
        if (beamManaOk && cHeart && ctaX > 2 && ctaY > 2) {
            int dx = ctaX - (int) cHeart->x;
            int dy = ctaY - (int) cHeart->y;
            if (tactics->fairCtaTargetEnemyIdx >= 0 && tactics->fairCtaTargetEnemyIdx < 16) {
                const auto &emF = tactics->enemyMemory[tactics->fairCtaTargetEnemyIdx];
                if (emF.hasDiscoveredHeart) {
                    dx = (int) emF.discoveredHeartX - ctaX;
                    dy = (int) emF.discoveredHeartY - ctaY;
                }
            }
            int len = std::max(1, std::max(std::abs(dx), std::abs(dy)));
            int sx = std::clamp(ctaX + (dx * 8) / len, 3, w - 4);
            int sy = std::clamp(ctaY + (dy * 8) / len, 3, h - 4);
            if (!isGridCellVisible(visGrid, visW, visH, sx, sy)) {
                fastTacticalSightNow = true;
                fastSightX = sx; fastSightY = sy;
                fastSightKind = "ActiveCtaBeam";
            }
        }
    } else if (sightSafeBudget && tactics->routeOrder.active
               && (tactics->routeOrder.obstacleKind == 1u
                   || (tactics->routeOrder.obstacleKind == 3u && !tactics->routeOrder.reconDone))
               && preManaPct >= 30 && mana >= 10000
               && (!tactics->fairSightAttempted || tick < tactics->lastFairSightTick
                   || (tick - tactics->lastFairSightTick) >= 120u)) {
        int rx = (int) tactics->routeOrder.breachX;
        int ry = (int) tactics->routeOrder.breachY;
        if (rx > 2 && ry > 2 && rx < w - 3 && ry < h - 3) {
            bool needRecon = false;
            if (tactics->routeOrder.obstacleKind == 3u) {
                if (!isTileExplored(*tactics, rx, ry)) {
                    needRecon = true;
                } else {
                    int unexpNear = 0;
                    for (int dy = -2; dy <= 2; ++dy) {
                        for (int dx = -2; dx <= 2; ++dx) {
                            if (!isTileExplored(*tactics, rx + dx, ry + dy)) ++unexpNear;
                        }
                    }
                    if (unexpNear >= 8) needRecon = true;
                    else tactics->routeOrder.reconDone = true;
                }
            } else if (!isGridCellVisible(visGrid, visW, visH, rx, ry)) {
                needRecon = true;
            }
            if (needRecon) {
                fastTacticalSightNow = true;
                fastSightX = rx; fastSightY = ry;
                fastSightKind = (tactics->routeOrder.obstacleKind == 3u) ? "PreBridgeRecon" : "RouteRecon";
            }
        }
    }
    if (fastTacticalSightNow && fastSightX > 2 && fastSightY > 2) {
        bool fastIsUrgent = (fastSightKind && std::strcmp(fastSightKind, "ActiveCtaBeam") == 0);
        if (tryCastFairSightOfEvil(cp, *tactics, fastSightX, fastSightY, fastSightKind, tick, -1, fastIsUrgent, false)) {
            tactics->lastCombatSightTick = tick;
            if (tactics->routeOrder.active && fastSightKind) {
                if (std::strcmp(fastSightKind, "RouteRecon") == 0) {
                    tactics->clearRouteOrder();
                } else if (std::strcmp(fastSightKind, "PreBridgeRecon") == 0) {
                    tactics->routeOrder.reconDone = true;
                }
            }
            aiLog("[smart_ai] fair-sight-of-evil: player=%d tick=%u scouted (%d,%d) kind=%s val=950",
                  (int) cp->cplayer->f0_tagId, tick, fastSightX, fastSightY, fastSightKind);
            return (char) std::max(0, (int) tendancySpeedLeft - 1);
        }
    }
    uint32_t sightCdTicks = (smartTimingPressure() && tick >= 2400u && preManaPct >= 45) ? 180u : 240u;
    if (tactics->fairSightAttempted && tick >= tactics->lastFairSightTick
        && (tick - tactics->lastFairSightTick) < sightCdTicks) {
        return tendancySpeedLeft;
    }
    const char *sightArbReason = nullptr;
    int minSightMana = smartManaArbitrage()
                       ? std::max(15000, computeArbitratedManaReserve(cp, tactics, ManaConsumer::SightOfEvil, &sightArbReason))
                       : (smartProactiveStrategy()
                          ? std::max(15000, proactiveSkirmishManaReserve() + 5000)
                          : 15000);
    if (mana < minSightMana || (int64_t) mana * 100 < (int64_t) maxMana * 25) {
        if (smartManaArbitrage() && mana >= 10000
            && shouldLogThrottled(tactics->manaArbitrageLogSet, tactics->lastManaArbitrageLogTick, tick, 600u)) {
            aiLog("[smart_ai] mana-arbitrage: player=%d tick=%u consumer=%s held reserve=%d mana=%d cost=0 reason=%s",
                  (int) cp->cplayer->f0_tagId, tick, manaConsumerName(ManaConsumer::SightOfEvil),
                  minSightMana, mana, sightArbReason ? sightArbReason : "reserve");
        }
        return tendancySpeedLeft;
    }

    int targetX = -1;
    int targetY = -1;
    const char *sightTargetKind = "Sector";
    int sightValue = 0;
    bool usedCombatAssaultSight = false;

    // Priority 0 (v26.0 Wave 4H-B #77): Combat Sight of Evil (+5 tiles behind offensive CTA flag into
    // foggy enemy rear) so combat spells & sniper-drops immediately see enemy Warlocks/backliners!
    // Strictly gated on offensive CTA, !isHornyManaBankingActive, mana >= 45% & 180t cooldown!
    if ((cp->flags & MCPF_CallToArmsInUse) != 0 && !tactics->fairCtaIsDefense
        && !isHornyManaBankingActive(cp, tactics, tick)
        && preManaPct >= 45
        && (tactics->lastCombatSightTick == 0u || tick < tactics->lastCombatSightTick
            || (tick - tactics->lastCombatSightTick) >= 180u)) {
        dk2::Pos2us *cHeart = cp->cplayer->getDungeonHeartPosition();
        int ctaX = cp->callToArmsPos.x >> 12;
        int ctaY = cp->callToArmsPos.y >> 12;
        if (cHeart && ctaX > 2 && ctaY > 2) {
            int dx = ctaX - (int) cHeart->x;
            int dy = ctaY - (int) cHeart->y;
            double len = std::sqrt((double) (dx * dx + dy * dy));
            if (len >= 4.0) {
                int rx = std::clamp(ctaX + (int) std::lround((double) dx * 5.0 / len), 3, std::max(3, w - 4));
                int ry = std::clamp(ctaY + (int) std::lround((double) dy * 5.0 / len), 3, std::max(3, h - 4));
                if (!isGridCellVisible(visGrid, visW, visH, rx, ry)) {
                    targetX = rx;
                    targetY = ry;
                    sightTargetKind = "CombatRear";
                    sightValue = 160;
                    usedCombatAssaultSight = true;
                }
            }
        }
    }

    // v28.0 Phase C (C2) + Phase D (D6): 4 High-ROI Sight of Evil Scenarios
    // Cooldowns & flags are committed STRICTLY AFTER successful fun_4BBD30(kSpellSightOfEvil) cast!
    int proSightUsedKind = 0;  // 1=DebriefCheck, 2=PreAssault, 3=PreDigSafety, 4=PreBridgeRecon
    uint8_t proSightNextEnemyIdx = tactics->preAssaultEnemyIdx;
    bool canProReconBase = (targetX < 0
                            && !tactics->situation.heartInDanger
                            && !isHornyManaBankingActive(cp, tactics, tick));
    if (canProReconBase) {
        dk2::Pos2us *sHeart = cp->cplayer->getDungeonHeartPosition();
        // v29.0 A9-2 + v31.0 Wave N4-2 (Hunter-Killer Endgame Sweep): Strictly when 0 recent contacts >= 2400t,
        // manaPct >= 75%, 1800t CD (was 300t!), prioritizing briefingEnemyStarts (kills 0-3% ROI sweep spam!).
        int hFloorHK = 105000;
        bool hHeldHK = isHornyWarchestHeld(cp, tactics, tick, &hFloorHK);
        bool hasFreshContact2400 = false;
        for (int ciH = 0; ciH < 16; ++ciH) {
            const auto &cmH = tactics->enemyMemory[ciH];
            if (cmH.seen && tick >= cmH.lastContactTick && (tick - cmH.lastContactTick) < 2400u) {
                hasFreshContact2400 = true;
                break;
            }
        }
        if (targetX < 0 && !hasFreshContact2400 && preManaPct >= 75
            && tick >= 15000u && countLivingCombatCreatures(cp) >= 14
            && cp->cplayer->mana >= 60000
            && (!hHeldHK || cp->cplayer->mana >= hFloorHK + 8000)
            && tactics->lastKillProgressTick > 0u && tick >= tactics->lastKillProgressTick
            && (tick - tactics->lastKillProgressTick) >= 2400u
            && (tactics->lastHunterSightTick == 0u || tick < tactics->lastHunterSightTick
                || (tick - tactics->lastHunterSightTick) >= 1800u)) {
            int stepX = std::max(4, (w - 6) / 12);
            int stepY = std::max(4, (h - 6) / 12);
            int bestHKX = -1, bestHKY = -1, bestHKSc = INT32_MIN;
            for (int cy = 4; cy < h - 4; cy += stepY) {
                for (int cx = 4; cx < w - 4; cx += stepX) {
                    int unexp = 0;
                    for (int dy = -2; dy <= 2; ++dy) {
                        for (int dx = -2; dx <= 2; ++dx) {
                            if (!isTileExplored(*tactics, cx + dx, cy + dy)) ++unexp;
                        }
                    }
                    if (unexp < 8) continue;
                    int dCorner = std::min(cx, w - 1 - cx) + std::min(cy, h - 1 - cy);
                    int dHeartHK = sHeart ? (std::abs(cx - (int) sHeart->x) + std::abs(cy - (int) sHeart->y)) : 20;
                    int sc = unexp * 20 + std::min(dHeartHK, 60) * 3 - dCorner * 2;
                    if (sc > bestHKSc) {
                        bestHKSc = sc;
                        bestHKX = cx;
                        bestHKY = cy;
                    }
                }
            }
            if (bestHKX >= 0) {
                targetX = bestHKX;
                targetY = bestHKY;
                sightTargetKind = "HunterKillerSweep";
                sightValue = 150;
                int dSx = -1, dSy = -1, dFd = INT32_MAX;
                (void) dispatchDigCorridorToward(cp, bestHKX, bestHKY, 8, dSx, dSy, dFd);
                (void) computeAttackRouteOrder(cp, *tactics, bestHKX, bestHKY, tick);
            }
        }
        // C2.1: Opening Debrief Check (t=1800..3600, mana >= 30%, 1x per match, briefing=true)
        if (!tactics->briefingDebriefScanDone && preManaPct >= 30 && fairStaticMapBriefing()
            && !tactics->briefingEnemyStarts.empty() && sHeart
            && tick >= 1800u && tick <= 3600u) {
            const auto &es = tactics->briefingEnemyStarts[0];
            int dx = (int) sHeart->x - (int) es.heartX;
            int dy = (int) sHeart->y - (int) es.heartY;
            double len = std::max(1.0, std::sqrt((double) (dx * dx + dy * dy)));
            int rx = std::clamp((int) es.heartX + (int) std::lround((double) dx * 7.0 / len), 3, std::max(3, w - 4));
            int ry = std::clamp((int) es.heartY + (int) std::lround((double) dy * 7.0 / len), 3, std::max(3, h - 4));
            if (!isGridCellVisible(visGrid, visW, visH, rx, ry)) {
                targetX = rx; targetY = ry;
                sightTargetKind = "DebriefCheck";
                sightValue = 155;
                proSightUsedKind = 1;
            }
        }
        // C2.2 + v29.0 A16-27 + v31.0 Wave N4-2: Pre-Assault Scan — strictly when routeOrder.active && !reconDone && mana >= 45%!
        if (targetX < 0 && preManaPct >= 45 && fairStaticMapBriefing() && !tactics->briefingEnemyStarts.empty() && sHeart
            && tick >= 3000u && countLivingCombatCreatures(cp) >= 12
            && (tactics->lastPreAssaultScanTick == 0u || tick < tactics->lastPreAssaultScanTick
                || (tick - tactics->lastPreAssaultScanTick) >= 1500u)
            && tactics->routeOrder.active && !tactics->routeOrder.reconDone) {
            size_t cnt = tactics->briefingEnemyStarts.size();
            for (size_t k = 0; k < cnt; ++k) {
                size_t idx = (tactics->preAssaultEnemyIdx + k) % cnt;
                const auto &es = tactics->briefingEnemyStarts[idx];
                auto *enPl = (dk2::CPlayer *) getSceneObjectSafe(es.playerTag);
                if (!enPl || enPl->status != 0) continue;
                const auto &enMem = tactics->enemyMemory[enPl->playerNumber & 15u];
                if (enMem.seen && tick >= enMem.lastContactTick && (tick - enMem.lastContactTick) < 600u) {
                    continue;
                }
                int dx = (int) sHeart->x - (int) es.heartX;
                int dy = (int) sHeart->y - (int) es.heartY;
                double len = std::max(1.0, std::sqrt((double) (dx * dx + dy * dy)));
                int rx = std::clamp((int) es.heartX + (int) std::lround((double) dx * 8.0 / len), 3, std::max(3, w - 4));
                int ry = std::clamp((int) es.heartY + (int) std::lround((double) dy * 8.0 / len), 3, std::max(3, h - 4));
                if (!isGridCellVisible(visGrid, visW, visH, rx, ry)) {
                    targetX = rx; targetY = ry;
                    sightTargetKind = "PreAssault";
                    sightValue = 150;
                    proSightUsedKind = 2;
                    proSightNextEnemyIdx = (uint8_t) ((idx + 1u) % cnt);
                    break;
                }
            }
        }
        // C2.3: Pre-Dig Safety Check on unexplored neutral (kind=2) OR Hero (kind=5) pockets (CD 600t)
        if (targetX < 0 && preManaPct >= 45 && fairStaticMapBriefing() && !tactics->briefingPois.empty() && sHeart
            && tick >= 1200u
            && (tactics->lastPreDigScanTick == 0u || tick < tactics->lastPreDigScanTick
                || (tick - tactics->lastPreDigScanTick) >= 600u)) {
            int bestD = INT32_MAX;
            for (const auto &poi : tactics->briefingPois) {
                if (poi.kind != 2u && poi.kind != 5u) continue;
                if (isTileExplored(*tactics, (int) poi.x, (int) poi.y)
                    || isGridCellVisible(visGrid, visW, visH, (int) poi.x, (int) poi.y)) continue;
                int d = std::max(std::abs((int) poi.x - (int) sHeart->x), std::abs((int) poi.y - (int) sHeart->y));
                if (d <= 36 && d < bestD) {
                    bestD = d;
                    targetX = (int) poi.x;
                    targetY = (int) poi.y;
                    sightTargetKind = "PreDigSafety";
                    sightValue = 145;
                    proSightUsedKind = 3;
                }
            }
        }
        // C2.4: Pre-Bridge Recon on water/lava maps (CD 600t) — locate ACTUAL far shore immediately across water/lava!
        if (targetX < 0 && preManaPct >= 45 && fairStaticMapBriefing() && tactics->passport.computed
            && tactics->passport.lavaWaterRatioPct >= 10 && !tactics->briefingEnemyStarts.empty() && sHeart
            && tick >= 1800u
            && (tactics->lastPreBridgeScanTick == 0u || tick < tactics->lastPreBridgeScanTick
                || (tick - tactics->lastPreBridgeScanTick) >= 600u)) {
            const auto &es = tactics->briefingEnemyStarts[0];
            int x0 = (int) sHeart->x, y0 = (int) sHeart->y;
            int x1 = (int) es.heartX, y1 = (int) es.heartY;
            int steps = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
            bool crossedLiquid = false;
            int shoreX = -1, shoreY = -1;
            for (int s = 4; s < steps - 4; ++s) {
                int px = x0 + ((x1 - x0) * s) / std::max(1, steps);
                int py = y0 + ((y1 - y0) * s) / std::max(1, steps);
                dk2::MyMapElement *me = cp->world->v_getMapElem(px, py);
                if (!me) continue;
                bool isLiq = (me->arr6DA4A8_idx == kTerrainWater || me->arr6DA4A8_idx == kTerrainLava);
                if (isLiq) {
                    crossedLiquid = true;
                } else if (crossedLiquid && me->arr6DA4A8_idx != kTerrainImpenetrableRock) {
                    shoreX = std::clamp(px, 3, std::max(3, w - 4));
                    shoreY = std::clamp(py, 3, std::max(3, h - 4));
                    break;
                }
            }
            if (shoreX >= 0) {
                int unexpShore = 0;
                if (!isTileExplored(*tactics, shoreX, shoreY)) {
                    unexpShore = 25;
                } else {
                    for (int dy = -2; dy <= 2; ++dy) {
                        for (int dx = -2; dx <= 2; ++dx) {
                            if (!isTileExplored(*tactics, shoreX + dx, shoreY + dy)) ++unexpShore;
                        }
                    }
                }
                if (unexpShore >= 8 && !isGridCellVisible(visGrid, visW, visH, shoreX, shoreY)) {
                    targetX = shoreX; targetY = shoreY;
                    sightTargetKind = "PreBridgeRecon";
                    sightValue = 140;
                    proSightUsedKind = 4;
                }
            }
        }
        // E5 + v29.0 A16-27: ApproachWatch strictly on mana surplus (>=65%) with 1800t CD (kills 15x Alcatraz spam!)
        if (targetX < 0 && fairStaticMapBriefing() && !tactics->briefingFlankRoutes.empty()
            && !hasRealCombatImpl(cp) && tick >= 3000u
            && preManaPct >= 65
            && (tactics->lastApproachWatchScanTick == 0u || tick < tactics->lastApproachWatchScanTick
                || (tick - tactics->lastApproachWatchScanTick) >= 1800u)) {
            size_t rCnt = tactics->briefingFlankRoutes.size();
            for (size_t k = 0; k < rCnt; ++k) {
                size_t rIdx = (tactics->approachWatchRouteIdx + k) % rCnt;
                const auto &rt = tactics->briefingFlankRoutes[rIdx];
                if (rt.tiles.size() < 12u) continue;
                size_t midIdx = rt.tiles.size() / 2u;
                int wx = std::clamp((int) rt.tiles[midIdx].first, 3, std::max(3, w - 4));
                int wy = std::clamp((int) rt.tiles[midIdx].second, 3, std::max(3, h - 4));
                if (!isGridCellVisible(visGrid, visW, visH, wx, wy)) {
                    targetX = wx; targetY = wy;
                    sightTargetKind = "ApproachWatch";
                    sightValue = 135;
                    proSightUsedKind = 5;
                    tactics->approachWatchRouteIdx = (uint8_t) ((rIdx + 1u) % rCnt);
                    break;
                }
            }
        }
    }

    // Priority 1: re-scout a genuinely dark, quiet enemy contact point where live vision expired
    // (v15.5b: NEVER cast SightOfEvil onto a contact point that is ALREADY visible in visGrid!).
    uint32_t bestAge = 0;
    int scoutedContactIdx = -1;
    for (int i = 0; i < 16 && targetX < 0; ++i) {
        const PlayerTactics::EnemyContactMemory &mem = tactics->enemyMemory[i];
        if (!mem.seen) continue;
        // v31.0 Wave N4-2: Exponential empty-contact backoff (1200 -> 2400 -> 4800t) kills 70-76% StaleContact dupes!
        uint32_t emptyCdS = computeEmptyContactSightBackoff(mem.emptySightStreak);
        if (emptyCdS > 0u && mem.lastSightCheckedTick != 0u && tick >= mem.lastSightCheckedTick
            && (tick - mem.lastSightCheckedTick) < emptyCdS) {
            continue;
        }
        if (mem.lastSightScoutTick != 0u && tick >= mem.lastSightScoutTick
            && (tick - mem.lastSightScoutTick) < 1200u) {
            continue;
        }
        uint32_t age = (tick >= mem.lastContactTick) ? (tick - mem.lastContactTick) : 0u;
        if (age >= 420u && age > bestAge && (mem.lastContactX || mem.lastContactY)) {
            if (isGridCellVisible(visGrid, visW, visH, (int) mem.lastContactX, (int) mem.lastContactY)) {
                continue;  // already seeing this spot live!
            }
            if (tactics->sameSightTargetStreak >= 2u
                && mem.lastContactX == tactics->lastSightTargetX
                && mem.lastContactY == tactics->lastSightTargetY) {
                continue;
            }
            bestAge = age;
            scoutedContactIdx = i;
            targetX = (int) mem.lastContactX;
            targetY = (int) mem.lastContactY;
            sightTargetKind = "StaleContact";
            sightValue = (age >= 600u) ? 130 : 110;
        }
    }

    // Priority 2 (v9 proactive): forward-scout unscouted static briefing POIs
    // (Portal/ManaVault/NeutralRoom) or outer approach ahead of top chokepoint ONLY if genuinely unexplored!
    dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
    bool usedChokeApproach = false;
    if (targetX < 0 && smartProactiveStrategy() && heart) {
        int bestPoiScore = INT32_MIN;
        for (const PlayerTactics::StaticPoi &poi : tactics->briefingPois) {
            if (poi.scouted || poi.kind == PlayerTactics::StaticPoi::kGoldHint
                || poi.kind == PlayerTactics::StaticPoi::kHeroPocket || isPoiOnCooldown(poi, tick)) continue;
            if (isGridCellVisible(visGrid, visW, visH, (int) poi.x, (int) poi.y)) continue;
            if (countUnexploredNear(*tactics, (int) poi.x, (int) poi.y, 4) < 12) continue;
            int dx = (int) poi.x - (int) heart->x;
            int dy = (int) poi.y - (int) heart->y;
            int chebPoi = std::max(std::abs(dx), std::abs(dy));
            // v29.0 A16-26: Below 55% mana, scout ONLY nearby working-zone POIs (<=30 tiles, or seeking 2nd Portal)!
            // Distant enemy-side POIs (>30 tiles) require mana surplus >= 60%!
            bool earlyPortalNeed = (ownedPortals < 2 && poi.kind == PlayerTactics::StaticPoi::kPortal && preManaPct >= 30);
            if (chebPoi > 30 && preManaPct < 60 && !earlyPortalNeed) continue;
            int weight = (poi.kind == PlayerTactics::StaticPoi::kPortal) ? 4000
                         : (poi.kind == PlayerTactics::StaticPoi::kManaVault) ? 3000 : 2000;
            int score = weight - (dx * dx + dy * dy);
            if (score > bestPoiScore) {
                bestPoiScore = score;
                targetX = (int) poi.x;
                targetY = (int) poi.y;
                sightTargetKind = "Poi";
                sightValue = (poi.kind == PlayerTactics::StaticPoi::kPortal
                              || poi.kind == PlayerTactics::StaticPoi::kManaVault) ? 115 : 90;
            }
        }
        bool deepBlindModePre = (tick >= 2400u && preManaPct >= 40
                                 && (countSeenEnemyContacts(*tactics) == 0
                                     || (tactics->fairSightSectorIdx & 1) == 0
                                     || tactics->sameSightTargetStreak >= 1u));
        bool chokeSightReady = (tactics->lastChokeSightTick == 0u || tick < tactics->lastChokeSightTick
                                || (tick - tactics->lastChokeSightTick) >= 1800u);
        if (targetX < 0 && !deepBlindModePre && chokeSightReady && !tactics->chokepoints.empty()) {
            const PlayerTactics::ChokepointTile &topChoke = tactics->chokepoints[0];
            int cdx = (int) topChoke.x - (int) heart->x;
            int cdy = (int) topChoke.y - (int) heart->y;
            int mag = std::max(1, std::max(std::abs(cdx), std::abs(cdy)));
            int candX = std::clamp((int) topChoke.x + (cdx * 8) / mag, 2, std::max(2, w - 3));
            int candY = std::clamp((int) topChoke.y + (cdy * 8) / mag, 2, std::max(2, h - 3));
            // v15.5b: ONLY cast ChokeApproach if the target is NOT currently visible AND uncovers >= 14 dark tiles!
            if (!isGridCellVisible(visGrid, visW, visH, candX, candY)
                && countUnexploredNear(*tactics, candX, candY, 4) >= 14) {
                targetX = candX;
                targetY = candY;
                sightTargetKind = "ChokeApproach";
                sightValue = 95;
                usedChokeApproach = true;
            }
        }
    }

    // Priority 3: project outward from Heart in rotating 8 sectors — STRICTLY targeting genuine unexplored fog!
    // v15.5b: NEVER cast onto already-explored sectors (zero fallback waste once map is revealed!).
    if (targetX < 0 || targetY < 0) {
        if (!heart) return tendancySpeedLeft;
        static const int kSectorDirs[8][2] = {
            {1, 0}, {1, 1}, {0, 1}, {-1, 1},
            {-1, 0}, {-1, -1}, {0, -1}, {1, -1}
        };
        int maxDim = std::max(w, h);
        // v24.0 + v29.0 A16-25: Blind sector scans (DeepSector / Sector) ONLY when genuinely blind
        // (0 enemy contacts seen, OR seeking 2nd Portal early <3600t) AND with mana >= 60% (40% early 2nd Portal)!
        // Removes || !hasRealCombatImpl(cp) that sprayed rock corners (3,9)/(90,3) at 25-40% mana until t=28000!
        int seenContactsNow = countSeenEnemyContacts(*tactics);
        bool deepCdReady = (tactics->lastDeepSectorSightTick == 0u || tick < tactics->lastDeepSectorSightTick
                            || (tick - tactics->lastDeepSectorSightTick) >= 1800u);
        bool needSecondPortalScout = (ownedPortals < 2 && tick >= 900u && tick < 3600u && preManaPct >= 45 && deepCdReady);
        bool blindNoContacts = (seenContactsNow == 0 && tick >= 2400u && preManaPct >= 75 && deepCdReady);
        if (!needSecondPortalScout && !blindNoContacts) {
            return tendancySpeedLeft;
        }
        bool deepBlindMode = needSecondPortalScout || blindNoContacts;
        int insetMinX = std::min(6, std::max(3, w / 6));
        int insetMinY = std::min(6, std::max(3, h / 6));
        int insetMaxX = std::max(insetMinX, w - 1 - insetMinX);
        int insetMaxY = std::max(insetMinY, h - 1 - insetMinY);
        int baseSec = tactics->fairSightSectorIdx & 7;
        tactics->fairSightSectorIdx = (baseSec + 1) & 7;
        if (deepBlindMode) {
            static const int kDeepPct[3] = {20, 42, 68};
            int startRing = tactics->fairSightDeepRingIdx % 3u;
            tactics->fairSightDeepRingIdx = (uint8_t) ((startRing + 1) % 3);
            int bestUnexp = 0;
            for (int ro = 0; ro < 3; ++ro) {
                int rPct = kDeepPct[(startRing + ro) % 3];
                int stepDist = std::clamp((maxDim * rPct) / 100, 12, std::max(12, maxDim - 8));
                for (int si = 0; si < 8; ++si) {
                    int sec = (baseSec + si * 3) & 7;
                    int cx = std::clamp((int) heart->x + kSectorDirs[sec][0] * stepDist, insetMinX, insetMaxX);
                    int cy = std::clamp((int) heart->y + kSectorDirs[sec][1] * stepDist, insetMinY, insetMaxY);
                    if (std::max(std::abs(cx - (int) heart->x), std::abs(cy - (int) heart->y)) < 8) continue;
                    if (isGridCellVisible(visGrid, visW, visH, cx, cy)) continue;
                    int unexp = countUnexploredNear(*tactics, cx, cy, 4);
                    if (unexp >= 16 && unexp > bestUnexp) {
                        bestUnexp = unexp;
                        targetX = cx;
                        targetY = cy;
                        sightTargetKind = (rPct >= 60) ? "DeepSector68" : ((rPct >= 40) ? "DeepSector42" : "DeepSector20");
                        sightValue = 105;
                    }
                }
                if (bestUnexp >= 36) break;
            }
            if (targetX < 0) {
                return tendancySpeedLeft;  // All sectors already explored — save mana!
            }
        } else {
            int stepDist = smartOperationalPlanner()
                           ? std::clamp(maxDim / 5, 12, 26)
                           : 12;
            int bestUnexp = 0;
            for (int si = 0; si < 8; ++si) {
                int sec = (baseSec + si * 3) & 7;
                int cx = std::clamp((int) heart->x + kSectorDirs[sec][0] * stepDist, insetMinX, insetMaxX);
                int cy = std::clamp((int) heart->y + kSectorDirs[sec][1] * stepDist, insetMinY, insetMaxY);
                if (std::max(std::abs(cx - (int) heart->x), std::abs(cy - (int) heart->y)) < 8) continue;
                if (isGridCellVisible(visGrid, visW, visH, cx, cy)) continue;
                int unexp = countUnexploredNear(*tactics, cx, cy, 4);
                if (unexp >= 16 && unexp > bestUnexp) {
                    bestUnexp = unexp;
                    targetX = cx;
                    targetY = cy;
                }
            }
            if (targetX < 0) {
                return tendancySpeedLeft;  // Nothing unexplored in nearby sectors — save mana!
            }
            bool flankReconOrBlind = (seenContactsNow == 0)
                                     || (smartTacticalPatterns()
                                         && tactics->activePattern == PlayerTactics::TacticalPattern::FlankRecon)
                                     || (smartTimingPressure() && tick >= 2400u && preManaPct >= 60);
            sightTargetKind = "Sector";
            sightValue = flankReconOrBlind ? 95 : 70;
        }
    }

    int manaPctSight = std::clamp((int) ((int64_t) mana * 100 / std::max(1, maxMana)), 0, 100);
    if (smartSpellValue() && sightValue < 70 && manaPctSight < 75) {
        return tendancySpeedLeft;
    }

    if (tryCastFairSightOfEvil(cp, *tactics, targetX, targetY, sightTargetKind, tick,
                               scoutedContactIdx, usedCombatAssaultSight, false)) {
        if (usedCombatAssaultSight) {
            tactics->lastCombatSightTick = tick;
        }
        if (proSightUsedKind == 1) {
            tactics->briefingDebriefScanDone = true;
        } else if (proSightUsedKind == 2) {
            tactics->lastPreAssaultScanTick = tick;
            tactics->preAssaultEnemyIdx = proSightNextEnemyIdx;
        } else if (proSightUsedKind == 3) {
            tactics->lastPreDigScanTick = tick;
        } else if (proSightUsedKind == 4) {
            tactics->lastPreBridgeScanTick = tick;
        } else if (proSightUsedKind == 5) {
            tactics->lastApproachWatchScanTick = tick;
        }
        if (sightTargetKind && std::strcmp(sightTargetKind, "HunterKillerSweep") == 0) {
            tactics->lastHunterSightTick = tick;
        }
        if (sightTargetKind && std::strncmp(sightTargetKind, "DeepSector", 10) == 0) {
            tactics->lastDeepSectorSightTick = tick;
        }
        if (scoutedContactIdx >= 0 && scoutedContactIdx < 16) {
            tactics->enemyMemory[scoutedContactIdx].lastSightScoutTick = tick;
        }
        if (usedChokeApproach) {
            tactics->lastChokeSightTick = tick;
        }
        if ((uint16_t) targetX == tactics->lastSightTargetX
            && (uint16_t) targetY == tactics->lastSightTargetY) {
            if (tactics->sameSightTargetStreak < 255u) ++tactics->sameSightTargetStreak;
        } else {
            tactics->lastSightTargetX = (uint16_t) targetX;
            tactics->lastSightTargetY = (uint16_t) targetY;
            tactics->sameSightTargetStreak = 1u;
        }
        aiLog("[smart_ai] fair-sight-of-evil: player=%d tick=%u scouted (%d,%d) kind=%s val=%d",
              (int) cp->cplayer->f0_tagId, tick, targetX, targetY, sightTargetKind, sightValue);
        if (smartSpellValue() && aiTelemetrySnapshots()) {
            char chosenBuf[64];
            snprintf(chosenBuf, sizeof(chosenBuf), "SightOfEvil(%d,%d)", targetX, targetY);
            char rBuf[96];
            snprintf(rBuf, sizeof(rBuf), "kind=%s val=%d mana=%d%%", sightTargetKind, sightValue, manaPctSight);
            logAiDecision(cp, tactics, tick, "spell", chosenBuf, "HoldMana", rBuf);
        }
        return (char) std::max(0, (int) tendancySpeedLeft - 1);
    }
    return tendancySpeedLeft;
}

char patch::smart_ai::tickFairCallToArmsStart(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (tendancySpeedLeft <= 0 || !cp || !cp->cplayer || !cp->world) return tendancySpeedLeft;
    if ((cp->flags & MCPF_CallToArmsInUse) != 0) {
        tickFairCallToArmsMonitor(cp);
        return tendancySpeedLeft;
    }
    tickReturnTransitTelemetry(cp);
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;
    uint32_t tickNow = cp->world->getGameTick();
    bool hasBackstabDef = (tactics->backstabDefenseUntilTick > tickNow
                           && tactics->backstabTargetX > 2u && tactics->backstabTargetY > 2u);
    // v28.0 Phase F10 + v29.0 A11-12: Allow explicit Breach Phase-2 / Horny Spearhead / backstab-defense even if cannotAttackCounter != 0!
    if (cp->cannotAttackCounter != 0 && !tactics->breachCtaDispatching && !hasBackstabDef) return tendancySpeedLeft;

    syncMapState();
    updateFairVisibilityAndMemory(cp);

    uint16_t targetX = 0;
    uint16_t targetY = 0;
    const char *source = nullptr;

    // 1. Active defense / combat report on own dungeon (prioritize threats closest to
    //    Dungeon Heart & validate EVERY respondToAttack slot via fair visGrid so stale phantoms
    //    are skipped instead of choking fair-attack-target!).
    dk2::Pos2us *heartPosCta = cp->cplayer->getDungeonHeartPosition();
    int visWPre = 0, visHPre = 0;
    const std::vector<uint8_t> &visThreatPre = getFairVisibilityGrid(cp, *tactics, 3, 5, visWPre, visHPre);
    int realHeartHpPctCta = computeOwnHeartHpPercent(cp, *tactics);
    int bestThreatDistSq = INT32_MAX;
    bool hasHeartThreat = false;
    for (int i = 0; i < 3; ++i) {
        if (cp->respondToAttack[i]._threatLevel > 0) {
            int dSq = 0;
            if (heartPosCta) {
                int dx = (int) cp->respondToAttack[i].x - (int) heartPosCta->x;
                int dy = (int) cp->respondToAttack[i].y - (int) heartPosCta->y;
                dSq = dx * dx + dy * dy;
            }
            // v30.0 Wave E16-P0-3: Validate each respondToAttack slot against live fair visGrid / real Heart HP!
            int visEnSlot = countFairEnemyCombatNearTile(cp, visThreatPre, visWPre, visHPre,
                                                         (int) cp->respondToAttack[i].x,
                                                         (int) cp->respondToAttack[i].y, 10);
            if (visEnSlot == 0 && realHeartHpPctCta >= 98
                && !(dSq <= 14 * 14 && (tactics->siegeAlarmActive || tactics->situation.heartInDanger))) {
                continue;
            }
            if (heartPosCta && dSq <= 14 * 14) hasHeartThreat = true;
            // v23.4 + v29.0 A12-9: When hasBackstabDef is active, skip distant respondToAttack (dSq > 14*14)
            // so backstab-defense launches cleanly instead of looping back into distant-threat-offense!
            if (dSq > 14 * 14
                && (hasBackstabDef
                    || isCtaTargetBlocked(*tactics, cp->respondToAttack[i].x, cp->respondToAttack[i].y, tickNow))) {
                continue;
            }
            if (!source || dSq < bestThreatDistSq) {
                bestThreatDistSq = dSq;
                targetX = cp->respondToAttack[i].x;
                targetY = cp->respondToAttack[i].y;
                source = "threat";
            }
        }
    }
    if (hasHeartThreat && heartPosCta) {
        int txDx = (int) targetX - (int) heartPosCta->x;
        int txDy = (int) targetY - (int) heartPosCta->y;
        if (txDx * txDx + txDy * txDy > 14 * 14) {
            return tendancySpeedLeft;
        }
    }

    if (!source && hasBackstabDef) {
        targetX = tactics->backstabTargetX;
        targetY = tactics->backstabTargetY;
        source = "backstab-defense";
    }
    // v29.0 Stage 2 (#5) + A11-12 + A14-16: Protect Breach Feint & Horny Spearhead from OTHER attacking CTAs,
    // AND do NOT let our own distant front decoy fight (source=="threat" near feintFrontX/Y, far from Heart)
    // hijack CTA and kill feintActive before Phase-2 Flank CTA fires!
    bool isOwnDecoyFrontFight = false;
    if (tactics->feintActive && source && std::strcmp(source, "threat") == 0 && !hasHeartThreat && !hasBackstabDef) {
        dk2::Pos2us *fHrt = cp->cplayer->getDungeonHeartPosition();
        int dToFront = std::max(std::abs((int) targetX - (int) tactics->feintFrontX),
                                std::abs((int) targetY - (int) tactics->feintFrontY));
        int dToHeart = fHrt ? std::max(std::abs((int) targetX - (int) fHrt->x),
                                       std::abs((int) targetY - (int) fHrt->y)) : 99;
        if (dToFront <= 12 && dToHeart > 16) {
            isOwnDecoyFrontFight = true;
        }
    }
    bool isThreatDefenseSource = (!isOwnDecoyFrontFight
                                  && !(tactics->breachCtaDispatching && !hasHeartThreat && !hasBackstabDef)
                                  && source && (std::strcmp(source, "threat") == 0
                                                || std::strcmp(source, "backstab-defense") == 0))
                                 || hasHeartThreat;
    if (isThreatDefenseSource && tactics->feintActive && !tactics->breachCtaDispatching) {
        tactics->feintActive = false;
    }
    if ((tactics->feintActive || tactics->hornySpearheadActive)
        && !tactics->breachCtaDispatching && !isThreatDefenseSource) {
        return tendancySpeedLeft;
    }
    bool explicitBreachTarget = (tactics->breachCtaDispatching
                                 && !hasHeartThreat
                                 && !hasBackstabDef
                                 && (tactics->fairCtaTargetX || tactics->fairCtaTargetY));
    if (explicitBreachTarget) {
        targetX = tactics->fairCtaTargetX;
        targetY = tactics->fairCtaTargetY;
        source = tactics->feintActive ? "feint-flank" : "horny-spearhead";
    } else if (!source) {
        if (tactics->fairCtaTargetX || tactics->fairCtaTargetY) {
            targetX = tactics->fairCtaTargetX;
            targetY = tactics->fairCtaTargetY;
            source = "fair-attack-target";
        } else {
            uint16_t eTag = 0;
            int eIdx = findPriorityAttackerTarget(cp, *tactics, eTag, targetX, targetY);
            if (eIdx >= 0) {
                tactics->fairCtaTargetEnemyIdx = eIdx;
                source = "enemy-memory";
            }
        }
    }

    if (!source || (!targetX && !targetY)) return tendancySpeedLeft;
    bool isDefense = (std::strcmp(source, "threat") == 0 || std::strcmp(source, "backstab-defense") == 0);
    // v30.0 Wave E17-7: Before launching ANY offensive CTA onto a discovered enemy Heart (fair-attack-target /
    // enemy-memory), check Lair-Ambush-Before-Heart strictly via visGrid with all 3 hard stop-cranes!
    if (!isDefense && !tactics->situation.heartInDanger && !isPeaceTruceActive(tickNow)
        && std::strcmp(source, "lair-ambush") != 0) {
        int visWAmb = 0, visHAmb = 0;
        const std::vector<uint8_t> &visAmb = getFairVisibilityGrid(cp, *tactics, 3, 5, visWAmb, visHAmb);
        for (int eiA = 0; eiA < 16; ++eiA) {
            const auto &emA = tactics->enemyMemory[eiA];
            if (!emA.seen || !emA.hasDiscoveredHeart) continue;
            int dToEnH = std::max(std::abs((int) targetX - (int) emA.discoveredHeartX),
                                  std::abs((int) targetY - (int) emA.discoveredHeartY));
            if (dToEnH <= 18) {
                uint16_t ambX = 0, ambY = 0;
                int ambSl = 0, ambBfsL = 0, ambBfsH = 0, ambEnHp = 100;
                if (tryFindFairLairAmbushTarget(cp, *tactics, visAmb, visWAmb, visHAmb, tickNow,
                                                (int) targetX, (int) targetY,
                                                (int) emA.discoveredHeartX, (int) emA.discoveredHeartY,
                                                ambX, ambY, ambSl, ambBfsL, ambBfsH, ambEnHp)) {
                    targetX = ambX;
                    targetY = ambY;
                    source = "lair-ambush";
                }
                break;
            }
        }
    }
    // v26.0 Wave 4C (#22): Distant respondToAttack tiles (>22 tiles from Heart on non-own-room ground, e.g.
    // a stray Imp slapped 50 tiles away in enemy territory!) are NOT home defense! Only treat threats within
    // <=22 tiles (or <=32 tiles on an actual own room/Portal!) as isDefense; skip distant non-room threats
    // outside PressAdvantage, otherwise handle as a disciplined offensive CTA (isDefense = false)!
    if (isDefense && heartPosCta && cp->world) {
        int dThreatH = std::max(std::abs((int) targetX - (int) heartPosCta->x),
                                std::abs((int) targetY - (int) heartPosCta->y));
        // v26.0 Wave 4E (#35) + v30.0 Wave E9-2 (Anti-Phantom & Lone-Scout Proportional Threat SSOT):
        //  1) For dThreatH > 10 with Heart at 100% and no siegeAlarm/heartInDanger, reject stale phantom
        //     respondToAttack when 0 visible enemies are present (never block d<=10 Heart-ring defense!).
        //  2) For dThreatH > 14 on source=="threat", do NOT call full-army defensive CTA against 1 lone weak
        //     scout (!isMajorThreat: enemyCount==1, maxLv<=4, <15% ownPower, not Possessed/Reaper/Boss).
        if (dThreatH > 10 && !tactics->situation.heartInDanger && !tactics->siegeAlarmActive) {
            int visWT = 0, visHT = 0;
            const std::vector<uint8_t> &visT = getFairVisibilityGrid(cp, *tactics, 3, 5, visWT, visHT);
            LocalThreatReport trCta = assessLocalThreatTier(cp, *tactics, visT, visWT, visHT,
                                                            (int) targetX, (int) targetY, 10);
            if (dThreatH > 18 && std::strcmp(source, "threat") == 0 && !trCta.isMajorThreat) {
                if (tactics->lastMinorCtaHoldLogTick == 0u || tickNow < tactics->lastMinorCtaHoldLogTick
                    || (tickNow - tactics->lastMinorCtaHoldLogTick) >= 240u) {
                    tactics->lastMinorCtaHoldLogTick = tickNow;
                    aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u held minor threat (%u,%u) "
                          "dH=%d visEn=%d enPwr=%d ownPwr=%d [e9-minor-cta-hold]",
                          (int) cp->cplayer->f0_tagId, tickNow, (unsigned) targetX, (unsigned) targetY,
                          dThreatH, trCta.enemyCount, trCta.enemyPower, trCta.ownArmyPower);
                }
                return tendancySpeedLeft;
            }
        }
        if (dThreatH > 22) {
            bool isOwnRoomThreat = false;
            if (dThreatH <= 32) {
                dk2::MyMapElement *tme = cp->world->v_getMapElem((int) targetX, (int) targetY);
                if (tme && (tme->_playerIdFFF & 0x0FFFu) == cp->cplayer->f0_tagId
                    && (tme->_roomIdFFF & 0x0FFFu) != 0) {
                    isOwnRoomThreat = true;
                }
            }
            if (!isOwnRoomThreat) {
                if (!tactics->situation.heartInDanger
                    && tactics->activeOpPlan != PlayerTactics::OpPlan::PressAdvantage) {
                    return tendancySpeedLeft;
                }
                isDefense = false;
                source = "distant-threat-offense";
                // v28.0 Phase F5 + F8 (#24): Push straight onto a discovered enemy Heart ONLY if reachable by open grid!
                int visWHC = 0, visHHC = 0;
                const std::vector<uint8_t> &visHC = getFairVisibilityGrid(cp, *tactics, 3, 5, visWHC, visHHC);
                uint16_t bestHX = 0, bestHY = 0;
                int bestHDSq = INT32_MAX;
                for (int ei = 0; ei < 16; ++ei) {
                    const auto &em = tactics->enemyMemory[ei];
                    if (!em.seen || !em.hasDiscoveredHeart) continue;
                    if (isCtaTargetBlocked(*tactics, em.discoveredHeartX, em.discoveredHeartY, tickNow)) continue;
                    if (!isTileReachableByOpenGrid(cp, visHC, visWHC, visHHC, em.discoveredHeartX, em.discoveredHeartY)) continue;
                    int hdx = (int) em.discoveredHeartX - (int) targetX;
                    int hdy = (int) em.discoveredHeartY - (int) targetY;
                    int dSq = hdx * hdx + hdy * hdy;
                    if (dSq < bestHDSq) {
                        bestHDSq = dSq;
                        bestHX = em.discoveredHeartX;
                        bestHY = em.discoveredHeartY;
                    }
                }
                if (bestHX > 2 && bestHY > 2) {
                    uint16_t ambX = 0, ambY = 0;
                    int ambSl = 0, ambBfsL = 0, ambBfsH = 0, ambEnHp = 100;
                    if (tryFindFairLairAmbushTarget(cp, *tactics, visHC, visWHC, visHHC, tickNow,
                                                    (int) targetX, (int) targetY,
                                                    (int) bestHX, (int) bestHY,
                                                    ambX, ambY, ambSl, ambBfsL, ambBfsH, ambEnHp)) {
                        targetX = ambX;
                        targetY = ambY;
                        source = "lair-ambush";
                    } else {
                        targetX = bestHX;
                        targetY = bestHY;
                        source = "discovered-enemy-heart";
                    }
                }
            }
        }
    }
    // v29.0 A6-13 + v31.0 Wave E13-1/E13-5: Backstab Watch defense lock & FFA-only Anti-Sandwich / Mana-Floor!
    // Strictly gated on isMultiKeeperFfa(cp) so 4P 2v2 teams NEVER misfire FFA brakes!
    if (!isDefense) {
        if (tactics->backstabDefenseUntilTick > tickNow) {
            return tendancySpeedLeft;
        }
        if (isMultiKeeperFfa(cp)) {
            int recentAtk = 0;
            for (int ai = 0; ai < 16; ++ai) {
                uint32_t rt = tactics->recentAttackerTick[ai];
                if (rt > 0u && tickNow >= rt && (tickNow - rt) <= 240u) ++recentAtk;
            }
            if (recentAtk >= 2) {
                bool activeNearHeartAS = tactics->situation.heartInDanger;
                if (!activeNearHeartAS && heartPosCta) {
                    int vWAS = 0, vHAS = 0;
                    const std::vector<uint8_t> &visAS = getFairVisibilityGrid(cp, *tactics, 3, 5, vWAS, vHAS);
                    activeNearHeartAS = (countFairEnemyCombatNearTile(cp, visAS, vWAS, vHAS,
                                                                      (int) heartPosCta->x, (int) heartPosCta->y, 18) > 0);
                }
                if (activeNearHeartAS) {
                    return tendancySpeedLeft;
                }
            }
            // v29.0 A6-13 + v31.0 Wave E13-5: Adaptive 3P/4P FFA Mana-Floor Gate (35% -> 20% under late stalemate
            // tick >= 16000 && lastKillProgressTick + 2400 < tick OR active elimLock!).
            bool targetIsGoodHero = (tactics->goodHeroesSeen
                                     && std::max(std::abs((int) targetX - (int) tactics->goodHeroX),
                                                 std::abs((int) targetY - (int) tactics->goodHeroY)) <= 8);
            int dTgtH3p = heartPosCta ? std::max(std::abs((int) targetX - (int) heartPosCta->x),
                                                 std::abs((int) targetY - (int) heartPosCta->y)) : 30;
            int maxM = std::max(10000, cp->cplayer->maxMana);
            bool exhaustedAllIn3p = (cp->cplayer->money < 2000 && tactics->paydayTight
                                     && countLivingCombatCreatures(cp) >= 14
                                     && isMapGoldExhausted(cp, *tactics, tickNow));
            bool staleFfaOrElimLock = (tickNow >= 20000u && tactics->lastKillProgressTick + 3600u < tickNow)
                                      || (tactics->elimLockEnemyIdx >= 0 && tickNow < tactics->elimLockUntilTick);
            int ffaStartFloor = exhaustedAllIn3p
                                ? std::min(25000, (int) ((int64_t) maxM * 20 / 100))
                                : (staleFfaOrElimLock
                                   ? std::min(35000, (int) ((int64_t) maxM * 28 / 100))
                                   : std::min(45000, (int) ((int64_t) maxM * 35 / 100)));
            if (!explicitBreachTarget && !targetIsGoodHero && dTgtH3p > 22
                && tactics->posture != PlayerTactics::StrategicPosture::SurgicalKillPush
                && tactics->posture != PlayerTactics::StrategicPosture::DesperateTimingAllIn
                && cp->cplayer->mana < ffaStartFloor) {
                return tendancySpeedLeft;
            }
        }
    }
    // v26.0 Wave 4B (#19) + v30.0 Wave E9-5 (Early-Game Offensive CTA Level Discipline):
    // Prevent sending Lv1.5..2.1 novices into distant Keeper territory (d>=18) while CombatPit is ready!
    // Never treat unscouted effObsPwr==0 as hugeAdvantage; exempt Defense, Good Heroes, Breach/Feint,
    // DesperateTimingAllIn, StalemateBreaker, close fights (d<18), and maps without CombatPit/Training.
    bool targetIsGoodHeroPre = (tactics->goodHeroesSeen
                                && std::max(std::abs((int) targetX - (int) tactics->goodHeroX),
                                            std::abs((int) targetY - (int) tactics->goodHeroY)) <= 8);
    if (!isDefense && !explicitBreachTarget && !targetIsGoodHeroPre
        && !tactics->situation.heartInDanger && !tactics->stalemateBreakActive
        && tactics->posture != PlayerTactics::StrategicPosture::DesperateTimingAllIn
        && heartPosCta && tickNow < 7000u) {
        int dTgtH = std::max(std::abs((int) targetX - (int) heartPosCta->x),
                             std::abs((int) targetY - (int) heartPosCta->y));
        if (dTgtH >= 18) {
            dk2::CRoom *pitChk = nullptr, *trnChk = nullptr;
            bool hasFunctionalPit = (cp->cplayer->findRoomOfType(CRoom_typeId_CombatPit, &pitChk) != 0
                                     && pitChk && !pitChk->destroyed && pitChk->functional != 0);
            bool hasTrainFacility = hasFunctionalPit
                                    || (cp->cplayer->findRoomOfType(CRoom_typeId_unk_7, &trnChk) != 0
                                        && trnChk && !trnChk->destroyed && trnChk->functional != 0);
            if (hasTrainFacility) {
                PlayerEconomyStats ctaStats = computePlayerEconomyStats(cp->world, cp->cplayer);
                int ownPwr = ctaStats.combatCount * std::max(10, ctaStats.avgLevelTenths) * 10;
                int maxObsPwr = 0;
                for (int ei = 0; ei < 16; ++ei) {
                    if (tactics->enemyMemory[ei].seen) {
                        maxObsPwr = std::max(maxObsPwr, tactics->enemyMemory[ei].observedPower);
                    }
                }
                int killsAdv = std::max(0, (int) cp->cplayer->statictics.enemyCreaturesKilled - tactics->totalArmyLosses);
                int effObsPwr = std::max(maxObsPwr * 55 / 100, maxObsPwr - killsAdv * 55);
                bool hugeAdvantage = (effObsPwr > 0 && ownPwr * 10 >= effObsPwr * 16);
                bool earlyPitHold = (tickNow < 4200u && hasFunctionalPit
                                     && ctaStats.combatCount <= 10 && ctaStats.avgLevelTenths < 22);
                bool smallArmyHold = (ctaStats.combatCount <= 10 && ctaStats.avgLevelTenths < 22);
                if (!hugeAdvantage && (earlyPitHold || smallArmyHold)) {
                    if (tactics->lastLevelHoldLogTick == 0u || tickNow < tactics->lastLevelHoldLogTick
                        || (tickNow - tactics->lastLevelHoldLogTick) >= 300u) {
                        tactics->lastLevelHoldLogTick = tickNow;
                        aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u held distant offense (%u,%u) "
                              "avgLv=%d.%d army=%d ownPwr=%d effObs=%d [e9-level-hold]",
                              (int) cp->cplayer->f0_tagId, tickNow, (unsigned) targetX, (unsigned) targetY,
                              ctaStats.avgLevelTenths / 10, ctaStats.avgLevelTenths % 10,
                              ctaStats.combatCount, ownPwr, effObsPwr);
                    }
                    return tendancySpeedLeft;
                }
            }
        }
    }
    // v26.0 Wave 4F (#41): Pre-collect visible enemy traps & enemy lava-bridge tiles ONCE on stack
    // (O(1) lookup per candidate tile, zero nested entity walks, 100% fair visGrid — no hidden mines!).
    struct VisHazard {
        int16_t x = 0;
        int16_t y = 0;
        uint8_t kind = 0;  // 1 = visible enemy trap, 2 = enemy bridge over lava
    };
    VisHazard hazards[32];
    int hazardCount = 0;
    {
        int visWH = 0, visHH = 0;
        const std::vector<uint8_t> &visH = getFairVisibilityGrid(cp, *tactics, 3, 5, visWH, visHH);
        uint16_t myTagH = cp->cplayer->f0_tagId;
        int mapWH = cp->world->v_getCMapWidth_508FA0();
        int mapHH = cp->world->v_getCMapHeight_508FB0();
        int plGuardN12 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && hazardCount < 32 && plGuardN12 < 32; ++plGuardN12) {
            dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!other) break;
            uint16_t nextP = other->nextIdx;
            pTag = (nextP == pTag) ? 0u : nextP;
            if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
            uint16_t tTag = (uint16_t) other->ownedTrap_first;
            for (int tg = 0; tg < 128 && tTag > 0 && tTag < 4096 && hazardCount < 32; ++tg) {
                dk2::CTrap *trap = (dk2::CTrap *) getSceneObjectSafe(tTag);
                if (!trap) break;
                uint16_t nextTTag = trap->fC_playerNodeY;
                if (trap->f3C_health > 0) {
                    int tx = (int) (trap->f16_pos.x >> 12);
                    int ty = (int) (trap->f16_pos.y >> 12);
                    if (isGridCellVisible(visH, visWH, visHH, tx, ty)) {
                        // Strictly visible physical trap types (Boulder/Sentry/Fireburst/Lightning/Freeze/Fear/JackInBox)
                        // OR already-triggered/recharging hidden floor traps (Alarm/Spike/Gas) — zero maphack!
                        uint8_t tt = trap->typeId;
                        bool physicallyVisible = (tt == 2 || tt == 3 || tt == 5 || tt == 6 || tt == 7 || tt == 8 || tt == 16);
                        bool triggeredOrActive = (trap->triggeringCreature != 0 || trap->triggeringTime != 0 || trap->rechargeAtTime > 0);
                        if (physicallyVisible || triggeredOrActive) {
                            hazards[hazardCount++] = {(int16_t) tx, (int16_t) ty, 1u};
                        }
                    }
                }
                if (nextTTag == tTag) break;
                tTag = nextTTag;
            }
            uint16_t rTagH = other->roomList;
            for (int rg = 0; rg < 128 && isValidRoomTag(rTagH) && hazardCount < 32; ++rg) {
                dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rTagH];
                uint16_t nextR = rm->playerRoomListNodeY;
                if (!rm->destroyed && !rm->beingDeleted && rm->playerId != myTagH
                    && (rm->typeId == CRoom_typeId_WoodenBridge || rm->typeId == CRoom_typeId__StoneBridge)) {
                    int bx = (int) rm->centrePos.x;
                    int by = (int) rm->centrePos.y;
                    if (bx >= 2 && by >= 2 && bx < mapWH - 2 && by < mapHH - 2
                        && isGridCellVisible(visH, visWH, visHH, bx, by)) {
                        int adjLava = 0;
                        static const int kLD[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                        for (int d = 0; d < 4; ++d) {
                            dk2::MyMapElement *nme = cp->world->v_getMapElem(bx + kLD[d][0], by + kLD[d][1]);
                            if (nme && nme->arr6DA4A8_idx == kTerrainLava) ++adjLava;
                        }
                        if (adjLava >= 2) {
                            hazards[hazardCount++] = {(int16_t) bx, (int16_t) by, 2u};
                        }
                    }
                }
                if (nextR == rTagH) break;
                rTagH = nextR;
            }
        }
    }
    auto tileHazardScore = [&](int x, int y) -> int {
        int pen = 0;
        for (int hi = 0; hi < hazardCount; ++hi) {
            int d = std::max(std::abs(x - (int) hazards[hi].x), std::abs(y - (int) hazards[hi].y));
            if (hazards[hi].kind == 2u && d <= 1) pen += 200;  // enemy lava bridge!
            else if (hazards[hi].kind == 1u && d <= 2) pen += 40;  // visible enemy trap!
        }
        return pen;
    };
    auto isEnemyLavaBridgeTile = [&](int x, int y) -> bool {
        if (!cp->world || !cp->world->v_testCoordsInBounds_509090((uint32_t) x, (uint32_t) y)) return false;
        dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
        if (!me) return false;
        uint16_t rt = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
        if (!isValidRoomTag(rt)) return false;
        const dk2::CRoom *br = (const dk2::CRoom *) dk2::sceneObjects[rt];
        if (!br || br->destroyed || br->beingDeleted) return false;
        if (br->typeId != CRoom_typeId_WoodenBridge && br->typeId != CRoom_typeId__StoneBridge) return false;
        int adjLava = 0;
        static const int kLD[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (int d = 0; d < 4; ++d) {
            int nx = x + kLD[d][0];
            int ny = y + kLD[d][1];
            if (nx < 0 || ny < 0 || !cp->world->v_testCoordsInBounds_509090((uint32_t) nx, (uint32_t) ny)) continue;
            dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
            if (nme && nme->arr6DA4A8_idx == kTerrainLava) ++adjLava;
        }
        // v27.0 Wave 1: Forbid CTA directly on ANY 1-tile lava bridge (enemy OR own!) — lava on >=2 sides!
        return adjLava >= 2;
    };

    if (!isDefense) {
        if (isPeaceTruceActive(tickNow) || (cp->flags2 & MCPF2_NeverAttack) != 0) {
            return tendancySpeedLeft;
        }
        int visW = 0;
        int visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
        // v29.0 A16-86 (P0 CombatPit CTA Ban): CombatPit is a recessed pit in DK2 v1.70 (unwalkable from outside).
        // If target lands inside a CombatPit, shift onto the closest reachable non-CombatPit rim tile (r <= 4)!
        if (isTileInCombatPitRoom(cp->world, (int) targetX, (int) targetY)) {
            int mapWP = cp->world->v_getCMapWidth_508FA0();
            int mapHP = cp->world->v_getCMapHeight_508FB0();
            int bestRimX = -1, bestRimY = -1, bestRimD = INT32_MAX;
            for (int ry = std::max(2, (int) targetY - 4); ry <= std::min(mapHP - 3, (int) targetY + 4); ++ry) {
                for (int rx = std::max(2, (int) targetX - 4); rx <= std::min(mapWP - 3, (int) targetX + 4); ++rx) {
                    if (isTileInCombatPitRoom(cp->world, rx, ry)) continue;
                    if (isSolidOrBlockedTile(cp->world, rx, ry)) continue;
                    if (!isGridCellVisible(visGrid, visW, visH, rx, ry) && !isTileExplored(*tactics, rx, ry)) continue;
                    if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) rx, (uint16_t) ry)) continue;
                    int rd = std::abs(rx - (int) targetX) + std::abs(ry - (int) targetY);
                    if (rd < bestRimD) {
                        bestRimD = rd;
                        bestRimX = rx;
                        bestRimY = ry;
                    }
                }
            }
            if (bestRimX >= 0) {
                targetX = (uint16_t) bestRimX;
                targetY = (uint16_t) bestRimY;
            }
        }
        bool isTargetNearEnemyHeart = false;
        for (int eiH = 0; eiH < 16; ++eiH) {
            const auto &emH = tactics->enemyMemory[eiH];
            if (!emH.seen || !emH.hasDiscoveredHeart) continue;
            if (std::max(std::abs((int) targetX - (int) emH.discoveredHeartX),
                         std::abs((int) targetY - (int) emH.discoveredHeartY)) <= 5) {
                isTargetNearEnemyHeart = true;
                break;
            }
        }
        bool openGridOk = isTileReachableByOpenGrid(cp, visGrid, visW, visH, targetX, targetY);
        bool blockedTarget = isCtaTargetBlocked(*tactics, targetX, targetY, tickNow);
        // v29.0 A16-87 (P0 Open Enemy Heart Unban): Never let a stale >=120t unreachable block lock out a
        // discovered enemy DungeonHeart once isTileReachableByOpenGrid is genuinely OPEN (fixes AI_MireDelta t=5371)!
        if (blockedTarget && isTargetNearEnemyHeart && openGridOk) {
            bool allStale = true;
            for (int bi = 0; bi < 8; ++bi) {
                const auto &b = tactics->ctaBlockedTargets[bi];
                if (!b.used || b.expireTick <= tickNow) continue;
                if (std::max(std::abs((int) targetX - (int) b.x), std::abs((int) targetY - (int) b.y)) <= 5) {
                    if (b.expireTick > tickNow + 480u) {
                        allStale = false;
                        break;
                    }
                }
            }
            if (allStale) {
                for (int bi = 0; bi < 8; ++bi) {
                    auto &b = tactics->ctaBlockedTargets[bi];
                    if (!b.used || b.expireTick <= tickNow) continue;
                    if (std::max(std::abs((int) targetX - (int) b.x), std::abs((int) targetY - (int) b.y)) <= 5) {
                        b.used = false;
                    }
                }
                blockedTarget = false;
            }
        }
        // v31.0 Wave N4-3: SightDanger avoidance — strictly for offensive CTA (NEVER blocks Defense, heartInDanger,
        // backstab-defense, or enemy Heart finisher!). If PreAssault/Beam Sight revealed >=1.6x enemy force or heavy
        // turrets at target, divert via flank/skip instead of marching blindly into a slaughter!
        bool isBackstabSource = (source && std::strcmp(source, "backstab-defense") == 0);
        if (!isDefense && !tactics->situation.heartInDanger && !isTargetNearEnemyHeart && !isBackstabSource
            && isPointInSightDanger(*tactics, (int) targetX, (int) targetY, tickNow)) {
            if (shouldLogThrottled(tactics->fairCtaLogSet, tactics->lastFairCtaLogTick, tickNow, 180u)) {
                aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u held offensive CTA (%u,%u) due to sightDanger(pwr=%d) [N4-danger-hold]",
                      (int) cp->cplayer->f0_tagId, tickNow, (unsigned) targetX, (unsigned) targetY,
                      tactics->sightDangerPower);
            }
            return tendancySpeedLeft;
        }
        bool directlyReachable = !blockedTarget && openGridOk && !isTileInCombatPitRoom(cp->world, (int) targetX, (int) targetY);
        // v29.0 A6-14 (W3): Killzone Flank Switch — if the direct target/corridor intersects an active
        // fortified killzone (fails >= 2), force Dial's WeightedNavGrid routeOrder even when directlyReachable!
        if (directlyReachable && !explicitBreachTarget && heartPosCta) {
            int midX = ((int) heartPosCta->x + (int) targetX) / 2;
            int midY = ((int) heartPosCta->y + (int) targetY) / 2;
            if (isTileInFortifiedKillzone(*tactics, (int) targetX, (int) targetY, tickNow)
                || isTileInFortifiedKillzone(*tactics, midX, midY, tickNow)) {
                if (computeAttackRouteOrder(cp, *tactics, (int) targetX, (int) targetY, tickNow)) {
                    uint8_t rk = tactics->routeOrder.obstacleKind;
                    if (rk == 1u || rk == 2u || rk == 3u) {
                        if (rk == 2u) {
                            if (tactics->lastKillzoneFlankDigTick == 0u || tickNow < tactics->lastKillzoneFlankDigTick
                                || (tickNow - tactics->lastKillzoneFlankDigTick) >= 180u) {
                                tactics->lastKillzoneFlankDigTick = tickNow;
                                int dSx = -1, dSy = -1, dFdSq = INT32_MAX;
                                (void) dispatchDigCorridorToward(cp, (int) tactics->routeOrder.breachX,
                                                                 (int) tactics->routeOrder.breachY, 6, dSx, dSy, dFdSq);
                            }
                        }
                        if (shouldLogThrottled(tactics->fairCtaLogSet, tactics->lastFairCtaLogTick, tickNow, 180u)) {
                            aiLog("[smart_ai] killzone-flank-switch: player=%d tick=%u diverting frontal (%u,%u) -> flank obs=%u at (%u,%u)",
                                  (int) cp->cplayer->f0_tagId, tickNow, (unsigned) targetX, (unsigned) targetY,
                                  (unsigned) rk, (unsigned) tactics->routeOrder.breachX, (unsigned) tactics->routeOrder.breachY);
                        }
                        return tendancySpeedLeft;
                    } else if (rk == 0u
                               && std::max(std::abs((int) tactics->routeOrder.breachX - (int) targetX),
                                           std::abs((int) tactics->routeOrder.breachY - (int) targetY)) >= 6
                               && !isTileInFortifiedKillzone(*tactics, (int) tactics->routeOrder.breachX,
                                                             (int) tactics->routeOrder.breachY, tickNow)
                               && isTileReachableByOpenGrid(cp, visGrid, visW, visH,
                                                            tactics->routeOrder.breachX, tactics->routeOrder.breachY)) {
                        targetX = tactics->routeOrder.breachX;
                        targetY = tactics->routeOrder.breachY;
                        source = "killzone-flank-waypoint";
                    }
                }
            }
        }
        // v26.0 Wave 4F (#41): Never plant the CTA flag directly on an enemy lava-bridge tile (human can sell it!)
        // — shift onto the closest openly reachable solid shore tile within r<=6!
        if (directlyReachable && (isEnemyLavaBridgeTile((int) targetX, (int) targetY) || tileHazardScore((int) targetX, (int) targetY) >= 120)) {
            int mapW = cp->world->v_getCMapWidth_508FA0();
            int mapH = cp->world->v_getCMapHeight_508FB0();
            int bestSX = -1, bestSY = -1, bestSScore = INT32_MAX;
            for (int sy = std::max(2, (int) targetY - 6); sy <= std::min(mapH - 3, (int) targetY + 6); ++sy) {
                for (int sx = std::max(2, (int) targetX - 6); sx <= std::min(mapW - 3, (int) targetX + 6); ++sx) {
                    if (isSolidOrBlockedTile(cp->world, sx, sy)) continue;
                    if (isTileInCombatPitRoom(cp->world, sx, sy)) continue;
                    if (isEnemyLavaBridgeTile(sx, sy)) continue;
                    if (!isGridCellVisible(visGrid, visW, visH, sx, sy)) continue;
                    if (isCtaTargetBlocked(*tactics, (uint16_t) sx, (uint16_t) sy, tickNow)) continue;
                    if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) sx, (uint16_t) sy)) continue;
                    int sc = std::abs(sx - (int) targetX) + std::abs(sy - (int) targetY) + tileHazardScore(sx, sy) / 20;
                    if (sc < bestSScore) {
                        bestSScore = sc;
                        bestSX = sx;
                        bestSY = sy;
                    }
                }
            }
            if (bestSX >= 0) {
                targetX = (uint16_t) bestSX;
                targetY = (uint16_t) bestSY;
            }
        }
        if (!directlyReachable) {
            // v22.2 Frontier Breach CTA + v29.0 A16-86/A16-87: if the discovered enemy room/Heart is behind a
            // locked door or wall, drop CTA on the closest openly reachable non-CombatPit frontier tile (<= 12)
            // ONLY if there is genuinely a visible/explored hostile contact within r<=8 (kills dead-end (35,11) breaches!).
            int mapW = cp->world->v_getCMapWidth_508FA0();
            int mapH = cp->world->v_getCMapHeight_508FB0();
            uint16_t myTagFB = cp->cplayer->f0_tagId;
            auto hasHostileNearFrontier = [&](int fx, int fy) -> bool {
                if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, fx, fy, 8) > 0) return true;
                int hy0 = std::max(2, fy - 8), hy1 = std::min(mapH - 3, fy + 8);
                int hx0 = std::max(2, fx - 8), hx1 = std::min(mapW - 3, fx + 8);
                for (int hy = hy0; hy <= hy1; hy += 2) {
                    for (int hx = hx0; hx <= hx1; hx += 2) {
                        if (!isGridCellVisible(visGrid, visW, visH, hx, hy) && !isTileExplored(*tactics, hx, hy)) continue;
                        dk2::MyMapElement *hme = cp->world->v_getMapElem(hx, hy);
                        if (!hme) continue;
                        uint16_t hOwn = (uint16_t) (hme->_playerIdFFF & 0x0FFFu);
                        if (hOwn == 0u || hOwn == myTagFB || hOwn == dk2::g_neutralPlayerId
                            || hOwn == dk2::g_goodPlayerId) continue;
                        if (hOwn < 4096u && dk2::sceneObjectsPresent[hOwn] && cp->cplayer->fun_4BF390(hOwn) != 0) {
                            return true;
                        }
                    }
                }
                return false;
            };
            int bestFX = -1, bestFY = -1, bestFD = INT32_MAX;
            int minX = std::max(2, (int) targetX - 12), maxX = std::min(mapW - 3, (int) targetX + 12);
            int minY = std::max(2, (int) targetY - 12), maxY = std::min(mapH - 3, (int) targetY + 12);
            for (int y = minY; y <= maxY; ++y) {
                for (int x = minX; x <= maxX; ++x) {
                    int d = std::abs(x - (int) targetX) + std::abs(y - (int) targetY);
                    if (d < 2) continue;
                    if (isEnemyLavaBridgeTile(x, y)) continue;
                    if (isTileInCombatPitRoom(cp->world, x, y)) continue;
                    int effD = d + tileHazardScore(x, y) / 25;
                    if (effD >= bestFD) continue;
                    if (!isGridCellVisible(visGrid, visW, visH, x, y)) continue;
                    if (isCtaTargetBlocked(*tactics, (uint16_t) x, (uint16_t) y, tickNow)) continue;
                    if (isSolidOrBlockedTile(cp->world, x, y)) continue;
                    if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) x, (uint16_t) y)) continue;
                    if (!hasHostileNearFrontier(x, y)) continue;
                    bestFD = effD;
                    bestFX = x;
                    bestFY = y;
                }
            }
            if (bestFX >= 0) {
                targetX = (uint16_t) bestFX;
                targetY = (uint16_t) bestFY;
                source = "frontier-breach";
            } else {
                // v29.0 A4-2 (#60 + #64) + A16-95: NEVER treat failed route search (!routeComputedOk / !active)
                // as an open Heart path (kills 187x Islands 120t unreachable loop & 102 TPS drop!).
                bool routeComputedOk = (!isDefense && computeAttackRouteOrder(cp, *tactics, (int) targetX, (int) targetY, tickNow));
                if (routeComputedOk && tactics->routeOrder.obstacleKind == 2u) {
                    int dSx = -1, dSy = -1, dFdSq = INT32_MAX;
                    (void) dispatchDigCorridorToward(cp, (int) tactics->routeOrder.breachX,
                                                     (int) tactics->routeOrder.breachY, 6, dSx, dSy, dFdSq, nullptr, true);
                }
                bool openHeartRetry = (isTargetNearEnemyHeart && routeComputedOk
                                       && tactics->routeOrder.active && tactics->routeOrder.obstacleKind == 0u);
                // v30.0 Wave E18-2: When enemy Heart is openly reachable via routeOrder (obs=0, act=1) but > 12 tiles
                // past frontier, step onto the closest Reverse-BFS open tile toward the Heart instead of idling 120t!
                if (openHeartRetry) {
                    const PlayerTactics::CachedWalkField *heartApproachWf = ensureCtaWalkField(
                        cp, *tactics, visGrid, visW, visH, (int) targetX, (int) targetY);
                    if (heartApproachWf) {
                        int bestAX = -1, bestAY = -1;
                        uint8_t bestAWd = PlayerTactics::CachedWalkField::kInf;
                        int aMinX = std::max(2, heartApproachWf->minX), aMaxX = std::min(mapW - 3, heartApproachWf->minX + heartApproachWf->spanW - 1);
                        int aMinY = std::max(2, heartApproachWf->minY), aMaxY = std::min(mapH - 3, heartApproachWf->minY + heartApproachWf->spanH - 1);
                        for (int ay = aMinY; ay <= aMaxY; ay += 2) {
                            for (int ax = aMinX; ax <= aMaxX; ax += 2) {
                                uint8_t awd = heartApproachWf->sample(ax, ay);
                                if (awd >= bestAWd || awd == 0u) continue;
                                if (!isGridCellVisible(visGrid, visW, visH, ax, ay) && !isTileExplored(*tactics, ax, ay)) continue;
                                if (isEnemyLavaBridgeTile(ax, ay) || isTileInCombatPitRoom(cp->world, ax, ay)) continue;
                                if (isCtaTargetBlocked(*tactics, (uint16_t) ax, (uint16_t) ay, tickNow)) continue;
                                if (isSolidOrBlockedTile(cp->world, ax, ay)) continue;
                                if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) ax, (uint16_t) ay)) continue;
                                bestAWd = awd;
                                bestAX = ax;
                                bestAY = ay;
                            }
                        }
                        if (bestAX >= 0 && bestAWd < PlayerTactics::CachedWalkField::kInf) {
                            targetX = (uint16_t) bestAX;
                            targetY = (uint16_t) bestAY;
                            source = "bfs-heart-approach";
                            aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u heart-approach (%u,%u) bfsWd=%u [e18-cta-bfs-step]",
                                  (int) cp->cplayer->f0_tagId, tickNow, (unsigned) targetX, (unsigned) targetY, (unsigned) bestAWd);
                        }
                    }
                }
                if (std::strcmp(source, "bfs-heart-approach") != 0) {
                    recordCtaTargetBlocked(*tactics, targetX, targetY, tickNow,
                                           isDefense ? 300u : (openHeartRetry ? 120u : 0u));
                    if (!openHeartRetry) {
                        clearBlockedAttackTarget(cp, *tactics);
                    }
                    if (shouldLogThrottled(tactics->fairCtaLogSet, tactics->lastFairCtaLogTick, tickNow, 180u)) {
                        aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u skipped unreachable/blocked target (%u,%u) source=%s routeObs=%u routeAct=%d",
                              (int) cp->cplayer->f0_tagId, tickNow, (unsigned) targetX, (unsigned) targetY, source,
                              (unsigned) tactics->routeOrder.obstacleKind, (int) (routeComputedOk && tactics->routeOrder.active));
                    }
                    return tendancySpeedLeft;
                }
            }
        }
    }
    if (smartProactiveStrategy() && !isDefense) {
        if (explicitBreachTarget) {
            // Pass #13: Explicit Feint Phase 2 / Horny Spearhead CTA bypasses Recovering gate (needs only >= 4k mana!)
            if (cp->cplayer->mana < 4000) return tendancySpeedLeft;
        } else {
            bool healthyPush = (tactics->situation.avgHpPct >= 72 && tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage);
            // v29.0 A16-16: Break the 10k CTA vs 5k Heal Catch-22 (Bottleneck 4-5 min CTA drought at 0-4% mana!):
            // during PressAdvantage / SurgicalKillPush allow offensive CTA start from 4,000 mana!
            int ctaManaFloor = (tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage
                                || tactics->posture == PlayerTactics::StrategicPosture::SurgicalKillPush)
                               ? std::min(4000, proactiveSkirmishManaReserve() / 2)
                               : (proactiveSkirmishManaReserve() / 2);
            if ((tactics->tempoState == PlayerTactics::TempoState::Recovering && !healthyPush)
                || cp->cplayer->mana < ctaManaFloor) {
                return tendancySpeedLeft;
            }
        }
    }
    if (cp->cplayer->fun_4BAFA0(kSpellCallToArms) != 3) return tendancySpeedLeft;

    // v26.0 (#10c + Stage 1 #5): When planting a defensive CTA near our own trap/door killbox, pick the
    // NEAREST fort/door behind target and run a 2..4-step local mini-BFS strictly from (bestFortX, bestFortY)
    // toward our Heart over own walkable tiles (100% immune to wall-jumping into an adjacent room!).
    if (isDefense && !tactics->situation.heartInDanger && heartPosCta && cp->world) {
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        uint16_t myTag = cp->cplayer->f0_tagId;
        int tgtHdx = (int) targetX - (int) heartPosCta->x;
        int tgtHdy = (int) targetY - (int) heartPosCta->y;
        int tgtHDistSq = tgtHdx * tgtHdx + tgtHdy * tgtHdy;
        int bestFortX = -1, bestFortY = -1;
        int bestFortTgtDistSq = INT32_MAX;
        auto checkFort = [&](int fx, int fy) {
            if (std::max(std::abs(fx - (int) targetX), std::abs(fy - (int) targetY)) > 3) return;
            int fHDistSq = (fx - (int) heartPosCta->x) * (fx - (int) heartPosCta->x)
                           + (fy - (int) heartPosCta->y) * (fy - (int) heartPosCta->y);
            if (fHDistSq < tgtHDistSq) {
                int dTgtSq = (fx - (int) targetX) * (fx - (int) targetX)
                             + (fy - (int) targetY) * (fy - (int) targetY);
                if (dTgtSq < bestFortTgtDistSq) {
                    bestFortTgtDistSq = dTgtSq;
                    bestFortX = fx;
                    bestFortY = fy;
                }
            }
        };
        uint16_t ftTag = (uint16_t) cp->cplayer->ownedTrap_first;
        for (int fg = 0; fg < 64 && ftTag > 0u && ftTag < 4096u; ++fg) {
            dk2::CTrap *tr = (dk2::CTrap *) getSceneObjectSafe(ftTag);
            if (!tr) break;
            if (tr->f3C_health > 0) checkFort((int) (tr->f16_pos.x >> 12), (int) (tr->f16_pos.y >> 12));
            if (tr->fC_playerNodeY == ftTag) break;
            ftTag = tr->fC_playerNodeY;
        }
        uint16_t fdTag = (uint16_t) cp->cplayer->ownedDoor_first;
        for (int fg = 0; fg < 64 && fdTag > 0u && fdTag < 4096u; ++fg) {
            dk2::CDoor *dr = (dk2::CDoor *) getSceneObjectSafe(fdTag);
            if (!dr) break;
            if (dr->f3C_health > 0) checkFort((int) (dr->f16_pos.x >> 12), (int) (dr->f16_pos.y >> 12));
            if (dr->fC_playerNodeY == fdTag) break;
            fdTag = dr->fC_playerNodeY;
        }
        if (bestFortX >= 0 && bestFortY >= 0) {
            int fortHDistSq = (bestFortX - (int) heartPosCta->x) * (bestFortX - (int) heartPosCta->x)
                              + (bestFortY - (int) heartPosCta->y) * (bestFortY - (int) heartPosCta->y);
            constexpr int kLocR = 4;
            constexpr int kLocS = kLocR * 2 + 1;
            uint8_t locVis[kLocS * kLocS] = {};
            struct LocNode { int x, y, d; };
            std::deque<LocNode> lq;
            locVis[kLocR * kLocS + kLocR] = 1u;
            lq.push_back({bestFortX, bestFortY, 0});
            int bestBX = -1, bestBY = -1, bestBHDistSq = fortHDistSq;
            static const int kLD4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            while (!lq.empty()) {
                LocNode cur = lq.front();
                lq.pop_front();
                if (cur.d >= 2 && cur.d <= 4) {
                    int hSq = (cur.x - (int) heartPosCta->x) * (cur.x - (int) heartPosCta->x)
                              + (cur.y - (int) heartPosCta->y) * (cur.y - (int) heartPosCta->y);
                    if (hSq < bestBHDistSq) {
                        bestBHDistSq = hSq;
                        bestBX = cur.x;
                        bestBY = cur.y;
                    }
                }
                if (cur.d >= 4) continue;
                for (int d = 0; d < 4; ++d) {
                    int nx = cur.x + kLD4[d][0];
                    int ny = cur.y + kLD4[d][1];
                    if (nx < 2 || ny < 2 || nx >= mapW - 2 || ny >= mapH - 2) continue;
                    int lx = nx - bestFortX + kLocR;
                    int ly = ny - bestFortY + kLocR;
                    if (lx < 0 || ly < 0 || lx >= kLocS || ly >= kLocS) continue;
                    if (locVis[ly * kLocS + lx]) continue;
                    dk2::MyMapElement *nme = cp->world->v_getMapElem(nx, ny);
                    if (!nme || (nme->_playerIdFFF & 0x0FFFu) != myTag || isSolidOrBlockedTile(cp->world, nx, ny)) continue;
                    locVis[ly * kLocS + lx] = 1u;
                    lq.push_back({nx, ny, cur.d + 1});
                }
            }
            if (bestBX >= 0 && bestBY >= 0) {
                targetX = (uint16_t) bestBX;
                targetY = (uint16_t) bestBY;
            }
        }
    }

    dk2::Vec3i pos = {
        ((int) targetX << 12) + 2048,
        ((int) targetY << 12) + 2048,
        0
    };
    if (!cp->cplayer->fun_4BBD30(kSpellCallToArms, &pos, nullptr)) {
        return tendancySpeedLeft;
    }
    invalidateTickCaches(cp);

    uint32_t tick = cp->world->getGameTick();
    cp->callToArmsPos = pos;
    cp->flags |= MCPF_CallToArmsInUse;
    // v31.0 Wave E13b-3: Never mutate engine cp->removeCallToArmsAfter; trigger longMarch strictly on ctaDist >= 42!
    int ctaInitDur = std::clamp((int) cp->removeCallToArmsAfter, 300, 420);
    if (!isDefense && heartPosCta) {
        int ctaDist = std::max(std::abs((int) targetX - (int) heartPosCta->x),
                               std::abs((int) targetY - (int) heartPosCta->y));
        bool longMarch = (ctaDist >= 42);
        int marchDur = longMarch ? std::clamp(ctaDist * 12, 500, 900)
                                 : std::clamp(ctaDist * 10, 340, 560);
        ctaInitDur = std::max(ctaInitDur, marchDur);
        if (longMarch) {
            aiLog("[smart_ai] ffa-cta-long-march: player=%d tick=%u dist=%d dur=%d [mk-march]",
                  (int) cp->cplayer->f0_tagId, tick, ctaDist, ctaInitDur);
        }
    }
    cp->callToArmsCounter = ctaInitDur;
    tactics->fairCtaActive = true;
    tactics->fairCtaIsDefense = isDefense;
    if (source && std::strcmp(source, "backstab-defense") == 0) {
        tactics->backstabTargetX = 0u;
        tactics->backstabTargetY = 0u;
    }
    if (!isDefense) {
        tactics->clearRouteOrder();
    }
    tactics->fairCtaStartTick = (int) tick;
    tactics->fairCtaTotalOriginTick = (int) tick;
    tactics->fairCtaOriginX = targetX;
    tactics->fairCtaOriginY = targetY;
    tactics->fairCtaNoEnemySinceTick = -1;
    tactics->fairCtaSawCombat = false;
    tactics->fairCtaStartLosses = tactics->totalArmyLosses;
    tactics->fairCtaStartKills = tactics->situation.killsTotal;
    tactics->ctaOriginLosses = tactics->totalArmyLosses;
    tactics->ctaOriginKills = tactics->situation.killsTotal;
    tactics->ctaPeakEnemiesCount = 0u;
    tactics->ctaPeakEnemiesTick = 0u;
    tactics->ctaPeakKillsSnapshot = tactics->situation.killsTotal;
    tactics->rollingCtaAdvances = 0;

    if (shouldLogThrottled(tactics->fairCtaLogSet, tactics->lastFairCtaLogTick, tick, 120u)) {
        aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u placed at (%u,%u) source=%s",
              (int) cp->cplayer->f0_tagId, tick, (unsigned) targetX, (unsigned) targetY, source);
    }

    // v22.5 Fist-Rally Assault (rally-before-push): eliminate single-file `force-depleted` trickle!
    // The instant an offensive CTA is planted, gather up to 4 healthy frontline/elite fighters from far
    // behind and drop them TOGETHER onto the closest safe own-territory staging tile toward the target
    // (100% fair own-tile hand drops, prioritizing slow Bile Demons & heavy tanks FIRST!).
    if (!isDefense && !tactics->situation.heartInDanger && cp->cplayer && cp->world) {
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        uint16_t myTag = cp->cplayer->f0_tagId;
        int visW = 0, visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

        // v22.8 + v31.0 Wave E10a-3 + v30.0 Wave E18-3: Validate Fist-Rally staging tile via ctaWalkField
        // (<= 18 corridor steps!) so we NEVER stage behind a solid rock wall separated from the CTA target!
        const PlayerTactics::CachedWalkField *fistWf = ensureCtaWalkField(
            cp, *tactics, visGrid, visW, visH, (int) targetX, (int) targetY);
        int stageX = -1, stageY = -1, bestStageDist = 19;
        bool usedDeepFrontierFist = false;
        int deepFistStageDist = 0;
        int sMinX = std::max(2, (int) targetX - 16), sMaxX = std::min(mapW - 3, (int) targetX + 16);
        int sMinY = std::max(2, (int) targetY - 16), sMaxY = std::min(mapH - 3, (int) targetY + 16);
        for (int y = sMinY; y <= sMaxY; ++y) {
            for (int x = sMinX; x <= sMaxX; ++x) {
                int d = std::abs(x - (int) targetX) + std::abs(y - (int) targetY);
                if (d < 2) continue;
                uint8_t wd = fistWf ? fistWf->sample(x, y) : PlayerTactics::CachedWalkField::kInf;
                int effD = (fistWf && wd < PlayerTactics::CachedWalkField::kInf) ? (int) wd : d;
                if (fistWf && wd > 18u) continue;
                if (effD >= bestStageDist) continue;
                dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag || me->sub_454110()) continue;
                dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx);
                if (!isTerrainWalkableFloor(td)) continue;
                if (isTileInCombatPitRoom(cp->world, x, y)) continue;
                // v26.0: Check Heart connectivity (not own-tile self-seed!) so Fist-Rally NEVER drops into an isolated pocket!
                if (!isTileConnectedToHeart(cp, (uint16_t) x, (uint16_t) y)) continue;
                // v26.0 Wave 4F (#41): Never stage Fist-Rally on or next to an enemy lava bridge or visible enemy trap!
                if (tileHazardScore(x, y) > 0) continue;
                if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, x, y, 3, fistWf) > 0) continue;
                bestStageDist = effD;
                stageX = x;
                stageY = y;
            }
        }
        if (stageX < 0) {
            int dfX = -1, dfY = -1, dfWd = 0;
            if (findFurthestSafeOwnFrontierTileToward(cp, *tactics, visGrid, visW, visH,
                                                      (int) targetX, (int) targetY, 72,
                                                      dfX, dfY, dfWd)
                && tileHazardScore(dfX, dfY) == 0 && !isEnemyLavaBridgeTile(dfX, dfY)) {
                stageX = dfX;
                stageY = dfY;
                deepFistStageDist = std::max(std::abs(stageX - (int) targetX), std::abs(stageY - (int) targetY));
                usedDeepFrontierFist = true;
            }
        }

        if (stageX >= 0 && isVisibleEnemyReaperNear(cp, visGrid, visW, visH, stageX, stageY, 8)) {
            stageX = -1;  // Anti-Horny: never Fist-Rally fighters straight onto a visible enemy Horned Reaper!
        }
        // P1 #6 (M61_Platform_4P): Never Fist-Rally onto an empty liquid/lava cliff with 0 visible enemies!
        if (stageX >= 0 && std::strcmp(source, "frontier-breach") == 0
            && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, (int) targetX, (int) targetY, 8) == 0) {
            int adjLiq = 0;
            static const int kLd[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
            for (int d = 0; d < 4; ++d) {
                int lx = (int) targetX + kLd[d][0], ly = (int) targetY + kLd[d][1];
                if (lx >= 1 && ly >= 1 && lx < mapW - 1 && ly < mapH - 1) {
                    dk2::MyMapElement *lme = cp->world->v_getMapElem(lx, ly);
                    if (lme && (lme->_roomIdFFF & 0x0FFFu) == 0
                        && (lme->arr6DA4A8_idx == kTerrainWater || lme->arr6DA4A8_idx == kTerrainLava)) {
                        ++adjLiq;
                    }
                }
            }
            if (adjLiq > 0) stageX = -1;
        }
        if (stageX >= 0) {
            struct RallyPick {
                dk2::CCreature *c = nullptr;
                int score = 0;
            };
            std::vector<RallyPick> picks;
            bool warlockHoldHeal = isSpellPendingResearch(cp, kSpellHeal);
            bool wkspQueued = (cp->cplayer->manufactures.numberOfUsedItems > 0);
            int livingArmyRally = countLivingCombatCreatures(cp);
            bool allowPitRally = (!isDefense && livingArmyRally >= 6);
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(c) || !c->_belongsTo((int16_t) myTag)) continue;
                if (cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                if ((c->stateFlags & 0x00200001u) != 0) continue;
                if (isUnconsciousBody(c) || c->cstate.currentStateId == 0x4C
                    || c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52) continue;
                int hp = creatureHealthPercent(c);
                // v29.0 A16-89: Allow picking healthy (>=80% HP, non-stunned, non-fighting) CombatPit trainees
                // during offensive pushes so half the army doesn't walk 55 tiles on foot from the rear Pit!
                if (isCreatureInCombatPit(c)) {
                    if (!allowPitRally || hp < 80 || c->isInBattleFlag != 0 || c->lastDroppedCounter < 40u) continue;
                }
                // v30.0 Wave E15-P0-1: Drop-stun guard, Workshop crafter guard & binary-exact Slap-Drop shield!
                if (c->lastDroppedCounter < 40u) continue;
                if (isProtectedResearcher(cp, c) || isProtectedWorkshopCrafter(cp, c)) continue;
                if (isSlapDropProtected(cp, c, 100)) continue;
                if (warlockHoldHeal && (c->typeId == 5 || c->typeId == 34 || isHeroWizard(c))) continue;
                if (isValidRoomTag(c->roomId)) {
                    const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                    if (rm && rm->typeId == CRoom_typeId_Workshop && wkspQueued
                        && (c->typeId == 10 || c->typeId == 35 || isBileDemonCreature(c))) continue;
                }
                if (hp < 75) continue;
                int cx = (int) (c->f16_pos.x >> 12);
                int cy = (int) (c->f16_pos.y >> 12);
                dk2::MyMapElement *cme = cp->world->v_getMapElem(cx, cy);
                if (!cme || (cme->_playerIdFFF & 0x0FFFu) != myTag) continue;  // strictly fair own-tile pickup!
                int dToStage = std::max(std::abs(cx - stageX), std::abs(cy - stageY));
                if (dToStage < 10) continue;  // already close to staging frontier!
                if (usedDeepFrontierFist) {
                    int curDTarget = std::max(std::abs(cx - (int) targetX), std::abs(cy - (int) targetY));
                    if (curDTarget - deepFistStageDist < 14) continue;  // must genuinely save >= 14 tiles!
                }
                if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, c->f0_tagId, tick, 240u)) continue;
                if (wasRecentlyEvacuated(*tactics, c->f0_tagId, tick)) continue;
                int sc = (int) c->level * 60 + hp + std::min(dToStage, 25) * 3;
                if (isHeroBossCreature(c)) sc += 250;
                else if (isBileDemonCreature(c)) sc += 220;
                else if (c->typeId == 15 /*Giant*/) sc += 210;
                else if (isDarkAngelCreature(c)) sc += 200;
                else if (isHeroMonk(c)) sc += 175;
                else if (c->typeId == 13 /*Knight*/ || c->typeId == 22 /*BlackKnight*/
                         || c->typeId == 43 /*Kaleb*/ || c->typeId == 44 /*Zachariah*/
                         || isMistressCreature(c)) sc += 150;
                else if ((c->typeId >= 34 && c->typeId <= 42) || c->typeId == 45 /*Maiden*/) sc += 135;
                else if (isHeroWizard(c) || c->typeId == 17 /*Elf*/ || c->typeId == 20 /*Fairy*/) sc += 120;
                else if (creatureDropRole(c) == DropRole::Melee) sc += 60;
                picks.push_back({c, sc});
            }
            std::sort(picks.begin(), picks.end(),
                      [](const RallyPick &a, const RallyPick &b) { return a.score > b.score; });

            int staged = 0;
            // v29.0 A16-89: Scale initial hand-drop shock-fist from 4 up to 8 on large armies (spread across
            // distinct tiles in r=0..4 with enR3==0 so enemy Inferno can never wipe a drop-stun clump!).
            int maxRally = std::clamp(livingArmyRally / 3, 4, 8);
            int stagedX[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
            int stagedY[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
            const uint8_t stageFistWd = fistWf ? fistWf->sample(stageX, stageY) : PlayerTactics::CachedWalkField::kInf;
            const uint8_t maxDropFistWd = (stageFistWd < PlayerTactics::CachedWalkField::kInf)
                                          ? (uint8_t) std::min<int>(64, (int) stageFistWd + 6)
                                          : (usedDeepFrontierFist ? 64u : 22u);
            for (const RallyPick &pk : picks) {
                if (staged >= maxRally) break;
                uint16_t dropX = 0, dropY = 0;
                bool foundDistinct = false;
                for (int r = 0; r <= 4 && !foundDistinct; ++r) {
                    for (int oy = -r; oy <= r && !foundDistinct; ++oy) {
                        for (int ox = -r; ox <= r && !foundDistinct; ++ox) {
                            if (std::max(std::abs(ox), std::abs(oy)) != r) continue;
                            int cx = stageX + ox;
                            int cy = stageY + oy;
                            if (cx < 2 || cy < 2 || cx >= mapW - 2 || cy >= mapH - 2) continue;
                            bool usedAlready = false;
                            for (int si = 0; si < staged; ++si) {
                                if (stagedX[si] == cx && stagedY[si] == cy) { usedAlready = true; break; }
                            }
                            if (usedAlready) continue;
                            if (isTileInCombatPitRoom(cp->world, cx, cy)) continue;
                            if (tileHazardScore(cx, cy) > 0 || isEnemyLavaBridgeTile(cx, cy)) continue;
                            if (fistWf && stageFistWd < PlayerTactics::CachedWalkField::kInf
                                && fistWf->sample(cx, cy) > maxDropFistWd) continue;
                            if (countFairEnemyCombatNearTile(cp, visGrid, visW, visH, cx, cy, 3, fistWf) > 0) continue;
                            dk2::MyMapElement *dme = cp->world->v_getMapElem(cx, cy);
                            if (!dme || (dme->_playerIdFFF & 0x0FFFu) != myTag || dme->sub_454110()) continue;
                            if (!dk2::checkPlayerAllowToDrop(cp->world, myTag, (dk2::CThing *) pk.c, cx, cy)) continue;
                            if (!isTileConnectedToHeart(cp, (uint16_t) cx, (uint16_t) cy)) continue;
                            dropX = (uint16_t) cx;
                            dropY = (uint16_t) cy;
                            foundDistinct = true;
                        }
                    }
                }
                if (!foundDistinct && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, stageX, stageY, 3, fistWf) == 0) {
                    uint16_t fbX = 0, fbY = 0;
                    if (findValidDropTileAroundPoint(cp->world, myTag, pk.c,
                                                     (uint16_t) stageX, (uint16_t) stageY, 2, fbX, fbY)
                        && !isTileInCombatPitRoom(cp->world, (int) fbX, (int) fbY)
                        && (!fistWf || stageFistWd >= PlayerTactics::CachedWalkField::kInf
                            || fistWf->sample((int) fbX, (int) fbY) <= maxDropFistWd)) {
                        dropX = fbX;
                        dropY = fbY;
                        foundDistinct = true;
                    }
                }
                if (foundDistinct && safeMoveCreatureToTile(cp, pk.c, dropX, dropY, "fist-rally-assault")) {
                    recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                      tactics->combatMicroCooldownNext, pk.c->f0_tagId, tick, true);
                    recordTagCooldown(tactics->sniperDropImmunity,
                                      tactics->sniperDropImmunityNext, pk.c->f0_tagId, tick, true);
                    stagedX[staged] = (int) dropX;
                    stagedY[staged] = (int) dropY;
                    ++staged;
                }
            }
            if (staged > 0) {
                invalidateTickCaches(cp);
                aiLog("[smart_ai] fist-rally-assault: player=%d tick=%u staged %d fighters at (%d,%d) for CTA (%u,%u) source=%s%s [e18-wall-guard]",
                      (int) myTag, tick, staged, stageX, stageY,
                      (unsigned) targetX, (unsigned) targetY, source,
                      usedDeepFrontierFist ? " [fist-deep-frontier]" : "");
            }
        }
    }

    return (char) (tendancySpeedLeft - 1);
}

int patch::smart_ai::tickFairCallToArmsMonitor(dk2::MyComputerPlayer *cp) {
    if (!cp || !cp->cplayer || !cp->world) return 0;
    if ((cp->flags & MCPF_CallToArmsInUse) == 0) {
        tickReturnTransitTelemetry(cp);
        return 0;
    }

    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (tactics) {
        runStaticMapBriefing(cp, *tactics);
    }
    uint32_t tick = cp->world->getGameTick();

    uint16_t liveCtaTag = cp->cplayer->callToArmsTag;
    bool liveCtaExists = (liveCtaTag > 0u && liveCtaTag < 4096u && dk2::sceneObjectsPresent[liveCtaTag]);

    // v26.0 Wave 4G (#46): Cleanly adopt vanilla-placed CTA flags (full tuple including fairCtaIsDefense,
    // fairCtaSawCombat, rollingCtaAdvances & fairCtaStartLosses!) so totalActiveCtaTicks never stays 0 forever
    // AND a vanilla Heart-defense CTA never gets blacklisted or extended as offensive!
    if (liveCtaExists && tactics && tactics->fairCtaTotalOriginTick <= 0) {
        dk2::Pos2us *adoptH = cp->cplayer->getDungeonHeartPosition();
        int adoptX = cp->callToArmsPos.x >> 12;
        int adoptY = cp->callToArmsPos.y >> 12;
        bool adoptNearHeart = adoptH
                              && std::max(std::abs(adoptX - (int) adoptH->x),
                                          std::abs(adoptY - (int) adoptH->y)) <= 14;
        // v30.0 E2-6b (HYP-S8-01, BIN DKII-DX.EXE 0x00503179):
        // Vanilla def_503060 silently casts CallToArms every 40 ticks (0x28), hijacking 34/35
        // breach-feint-pincer Phase-2 launches! Cancel non-Heart vanilla CTA during breach staging.
        if ((tactics->feintActive || tactics->hornySpearheadActive)
            && !tactics->situation.heartInDanger && !adoptNearHeart) {
            cancelCallToArmsClean(cp);
            aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u cancelled vanilla-hijack-during-breach at (%d,%d) (feint=%d spear=%d)",
                  (int) cp->cplayer->f0_tagId, tick, adoptX, adoptY,
                  (int) tactics->feintActive, (int) tactics->hornySpearheadActive);
            return 0;
        }
        // v30.0 Wave E16b: Reject vanilla def_503060 non-Heart CTA hijack during Peace Truce / Campaign NeverAttack
        // OR when our Heart is ALREADY under real visible threat / damage (kills dur=0t phantom_dur0_heart_cta!).
        if (!adoptNearHeart) {
            if (isPeaceTruceActive(tick) || (cp->flags2 & MCPF2_NeverAttack) != 0) {
                cancelCallToArmsClean(cp);
                aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u cancelled vanilla-hijack-truce-or-passive at (%d,%d)",
                      (int) cp->cplayer->f0_tagId, tick, adoptX, adoptY);
                return 0;
            }
            if (adoptH) {
                int visWA = 0, visHA = 0;
                const std::vector<uint8_t> &visA = getFairVisibilityGrid(cp, *tactics, 3, 5, visWA, visHA);
                int visEnHAdopt = countFairEnemyCombatNearTile(cp, visA, visWA, visHA,
                                                               (int) adoptH->x, (int) adoptH->y, 14);
                int heartHpAdopt = computeOwnHeartHpPercent(cp, *tactics);
                if (visEnHAdopt > 0 || heartHpAdopt < 100 || tactics->situation.heartInDanger) {
                    cancelCallToArmsClean(cp);
                    aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u cancelled vanilla-hijack-under-siege at (%d,%d) (visEnHeart=%d heartHp=%d%%)",
                          (int) cp->cplayer->f0_tagId, tick, adoptX, adoptY, visEnHAdopt, heartHpAdopt);
                    return 0;
                }
            }
        }
        tactics->fairCtaActive = true;
        tactics->fairCtaIsDefense = adoptNearHeart;
        tactics->fairCtaSawCombat = false;
        tactics->rollingCtaAdvances = 0;
        tactics->fairCtaStartTick = (int) tick;
        tactics->fairCtaTotalOriginTick = (int) tick;
        tactics->fairCtaOriginX = (uint16_t) std::max(0, adoptX);
        tactics->fairCtaOriginY = (uint16_t) std::max(0, adoptY);
        tactics->fairCtaStartLosses = tactics->totalArmyLosses;
        tactics->fairCtaStartKills = tactics->situation.killsTotal;
        tactics->ctaOriginLosses = tactics->totalArmyLosses;
        tactics->ctaOriginKills = tactics->situation.killsTotal;
        tactics->ctaPeakEnemiesCount = 0u;
        tactics->ctaPeakEnemiesTick = 0u;
        tactics->ctaPeakKillsSnapshot = tactics->situation.killsTotal;
        tactics->fairCtaNoEnemySinceTick = -1;
    }

    int activeDuration = (tactics && tactics->fairCtaStartTick >= 0)
                         ? ((int) tick - tactics->fairCtaStartTick)
                         : 0;
    int totalActiveCtaTicks = (tactics && tactics->fairCtaTotalOriginTick >= 0)
                              ? ((int) tick - tactics->fairCtaTotalOriginTick)
                              : activeDuration;

    // v15.1 fix (eliminates 117 same-tick CTA self-cancels!):
    // fun_4BBD30 queues a GameAction, so CPlayer::callToArmsTag becomes non-zero only after
    // CWorld processes the action. Verify world flag existence strictly once activeDuration >= 3.
    if (activeDuration >= 3 && !liveCtaExists) {
        cancelCallToArmsClean(cp);
        if (tactics) {
            int dKillsCta = tactics->situation.killsTotal - tactics->ctaOriginKills;
            int dLossCta = tactics->totalArmyLosses - tactics->ctaOriginLosses;
            int durCta = std::max(0, totalActiveCtaTicks);
            flushCtaRallyAndSeedReturn(cp, *tactics, tick);
            resetFairCtaState(*tactics);
            aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u removed (reason=flag-gone-in-world) dur=%dt dKills=%d dLoss=%d",
                  (int) cp->cplayer->f0_tagId, tick, durCta, dKillsCta, dLossCta);
        }
        return 1;
    }

    int ctaX = cp->callToArmsPos.x >> 12;
    int ctaY = cp->callToArmsPos.y >> 12;
    int range = std::max(4, (int) cp->removeCallToArmsWithinRange);
    if (tactics && liveCtaExists) {
        updateCtaRallyTelemetry(cp, *tactics, tick, ctaX, ctaY, range);
    }

    const PlayerTactics::CachedWalkField *ctaMonitorWf = nullptr;
    int ownNear = 0;
    int visibleEnemiesNear = 0;
    // v28.0 Phase F9 (#43): Wide-ring enemy check (max(range+4, 9)) + live fighting count near CTA so we NEVER
    // cancel & blacklist an active battle sitting 5-8 tiles from the flag as stalled-no-contact!
    int wideRange = std::max(range + 4, 9);
    int visibleEnemiesWide = 0;
    int wideEnemyX = -1, wideEnemyY = -1;
    // v29.0 A16-100: Track nearest OPEN-REACHABLE wide-ring enemy separately so an enemy behind a solid
    // wall (d=7) never masks a reachable enemy in the corridor (d=9) or extends a dead-end empty CTA!
    int wideReachX = -1, wideReachY = -1;
    int ownFightingNear = 0;
    for (dk2::CCreature *fc : safeOwnedCreatures(cp->cplayer)) {
        if (!isLivingCombatCreature(fc) || fc->isInBattleFlag == 0) continue;
        int fx = (int) (fc->f16_pos.x >> 12), fy = (int) (fc->f16_pos.y >> 12);
        if (std::max(std::abs(fx - ctaX), std::abs(fy - ctaY)) <= wideRange) {
            ++ownFightingNear;
        }
    }
    if (tactics) {
        int visW = 0;
        int visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
        // v30.0 Wave E18-5: Wall-aware CachedWalkField around CTA so fighters/enemies behind impenetrable rock
        // never distort ownNear, visibleEnemiesNear, or localRatioPct!
        ctaMonitorWf = ensureThreatWalkField(cp, *tactics, visGrid, visW, visH, ctaX, ctaY);
        ownNear = countOwnCombatNearTile(cp, ctaX, ctaY, range, ctaMonitorWf);
        visibleEnemiesNear = countFairEnemyCombatNearTile(cp, visGrid, visW, visH, ctaX, ctaY, range, ctaMonitorWf);
        if (visibleEnemiesNear == 0) {
            int bestWideDSq = INT32_MAX;
            int bestWideReachDSq = INT32_MAX;
            int plGuardN13 = 0;
            for (uint16_t pTagW = cp->world->playerList.allocatedList; pTagW != 0 && plGuardN13 < 32; ++plGuardN13) {
                auto *opW = (dk2::CPlayer *) getSceneObjectSafe(pTagW);
                if (!opW) break;
                uint16_t nextP = opW->nextIdx;
                pTagW = (nextP == pTagW) ? 0u : nextP;
                if (opW == cp->cplayer || opW->status != 0 || !cp->cplayer->fun_4BF390(opW->f0_tagId)) continue;
                for (dk2::CCreature *ecW : safeOwnedCreatures(opW)) {
                    if (!isLivingCombatCreature(ecW) || isUnconsciousBody(ecW)
                        || (ecW->stateFlags & 0x00200001u) != 0
                        || isEnemyHiddenOrCaptive(ecW)) continue;
                    int ex = (int) (ecW->f16_pos.x >> 12), ey = (int) (ecW->f16_pos.y >> 12);
                    if (std::max(std::abs(ex - ctaX), std::abs(ey - ctaY)) > wideRange) continue;
                    if (!isGridCellVisible(visGrid, visW, visH, ex, ey)) continue;
                    ++visibleEnemiesWide;
                    int dSq = (ex - ctaX) * (ex - ctaX) + (ey - ctaY) * (ey - ctaY);
                    if (dSq < bestWideDSq) { bestWideDSq = dSq; wideEnemyX = ex; wideEnemyY = ey; }
                    if (dSq < bestWideReachDSq
                        && isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) ex, (uint16_t) ey)) {
                        bestWideReachDSq = dSq;
                        wideReachX = ex;
                        wideReachY = ey;
                    }
                }
            }
        }
    }

    // v18.0/v19.0 Tactical Mindgames + Killbox Bait Lure during active offensive CTA:
    // 1) Tactical Bait Retreat: if our offensive CTA is clearly outnumbered (enemies >= own + 4) away from Heart,
    //    either re-anchor a defensive lure CTA right behind our own Trap/Door killbox (pulling chasing enemies
    //    into Freeze+Sentry+Lightning!) or cancel the suicidal push cleanly!
    if (tactics && liveCtaExists && !tactics->fairCtaIsDefense && !tactics->situation.heartInDanger
        && activeDuration >= 60 && ownNear >= 2 && visibleEnemiesNear >= ownNear + 4
        && (tactics->synergy.trapKillboxWeight >= 55 || tactics->synergy.casterPreserveWeight >= 60
            || (tactics->synergy.tycoonWeight >= 55 && ownNear < 12)
            || tactics->situation.avgHpPct < 65)) {
        dk2::Pos2us *ownH = cp->cplayer->getDungeonHeartPosition();
        int dH = ownH ? std::max(std::abs(ctaX - (int) ownH->x), std::abs(ctaY - (int) ownH->y)) : 20;
        if (dH > 10) {
            bool luredToKillbox = false;
            if (ownH && tactics->synergy.trapKillboxWeight >= 45 && (enableTraps() || enableDoors())) {
                int bestKX = -1, bestKY = -1, bestKScore = INT32_MIN;
                int mapW = cp->world->v_getCMapWidth_508FA0();
                int mapH = cp->world->v_getCMapHeight_508FB0();
                uint16_t myTag = cp->cplayer->f0_tagId;
                auto evalAnchor = [&](int fx, int fy) {
                    int dFight = std::max(std::abs(fx - ctaX), std::abs(fy - ctaY));
                    int dAnchorH = std::max(std::abs(fx - (int) ownH->x), std::abs(fy - (int) ownH->y));
                    if (dFight < 4 || dFight > 22 || dAnchorH >= dH) return;
                    // Step 2 tiles behind the trap/door toward our Heart so enemies walk THROUGH the killbox!
                    int sx = (fx < (int) ownH->x) ? 1 : (fx > (int) ownH->x ? -1 : 0);
                    int sy = (fy < (int) ownH->y) ? 1 : (fy > (int) ownH->y ? -1 : 0);
                    int lx = std::clamp(fx + sx * 2, 2, std::max(2, mapW - 3));
                    int ly = std::clamp(fy + sy * 2, 2, std::max(2, mapH - 3));
                    dk2::MyMapElement *me = cp->world->v_getMapElem(lx, ly);
                    if (!me || (me->_playerIdFFF & 0x0FFFu) != myTag || isSolidOrBlockedTile(cp->world, lx, ly)) return;
                    int sc = 300 - dFight * 12;
                    if (sc > bestKScore) {
                        bestKScore = sc;
                        bestKX = lx;
                        bestKY = ly;
                    }
                };
                uint16_t tTag = (uint16_t) cp->cplayer->ownedTrap_first;
                for (int guard = 0; guard < 64 && tTag > 0 && tTag < 4096; ++guard) {
                    dk2::CTrap *tr = (dk2::CTrap *) getSceneObjectSafe(tTag);
                    if (!tr) break;
                    if (tr->f3C_health > 0) evalAnchor((int) (tr->f16_pos.x >> 12), (int) (tr->f16_pos.y >> 12));
                    if (tr->fC_playerNodeY == tTag) break;
                    tTag = tr->fC_playerNodeY;
                }
                uint16_t dTag = (uint16_t) cp->cplayer->ownedDoor_first;
                for (int guard = 0; guard < 64 && dTag > 0 && dTag < 4096; ++guard) {
                    dk2::CDoor *dr = (dk2::CDoor *) getSceneObjectSafe(dTag);
                    if (!dr) break;
                    if (dr->f3C_health > 0) evalAnchor((int) (dr->f16_pos.x >> 12), (int) (dr->f16_pos.y >> 12));
                    if (dr->fC_playerNodeY == dTag) break;
                    dTag = dr->fC_playerNodeY;
                }
                if (bestKX >= 0 && bestKY >= 0) {
                    dk2::Vec3i lurePos = {(bestKX << 12) + 2048, (bestKY << 12) + 2048, 0};
                    if (cp->cplayer->fun_4BBD30(kSpellCallToArms, &lurePos, nullptr)) {
                        invalidateTickCaches(cp);
                        cp->callToArmsPos = lurePos;
                        cp->callToArmsCounter = (int) cp->removeCallToArmsAfter;
                        tactics->fairCtaIsDefense = true;
                        tactics->fairCtaStartTick = (int) tick;
                        tactics->fairCtaNoEnemySinceTick = -1;
                        ++tactics->baitRetreatCount;
                        luredToKillbox = true;
                        aiLog("[smart_ai] bait-retreat: player=%d tick=%u lured outnumbered fight (%d,%d) -> killbox(%d,%d) "
                              "(own=%d vs visEnemies=%d avgHp=%d%% total=%d)",
                              (int) cp->cplayer->f0_tagId, tick, ctaX, ctaY, bestKX, bestKY,
                              ownNear, visibleEnemiesNear, tactics->situation.avgHpPct, tactics->baitRetreatCount);
                        return 1;
                    }
                }
            }
            if (!luredToKillbox) {
                cancelCallToArmsClean(cp);
                resetFairCtaState(*tactics);
                ++tactics->baitRetreatCount;
                aiLog("[smart_ai] bait-retreat: player=%d tick=%u pulled back outnumbered offensive CTA at (%d,%d) "
                      "(own=%d vs visEnemies=%d avgHp=%d%% total=%d)",
                      (int) cp->cplayer->f0_tagId, tick, ctaX, ctaY,
                      ownNear, visibleEnemiesNear, tactics->situation.avgHpPct, tactics->baitRetreatCount);
                return 1;
            }
        }
    }

    // 2) Surface Area Breach (Biervampir signature + v19.0/v21.0 flankBreachBias & SiegeBreaker synergy!):
    //    when our army is stronger inside a tight 1-tile funnel, dig 2-3 adjacent earth flank tiles!
    // v29.0 A12-13: Protect SiegeBreaker from premature 3-man suicide breaches (require >=6 own & lead>=1 until army>=14!)
    int liveArmyBreach = countLivingCombatCreatures(cp);
    int minBreachOwn = (tactics && tactics->synergy.siegeWeight >= 55) ? 6
                       : ((tactics && tactics->synergy.flankBreachBias >= 55) ? 4 : 5);
    int minBreachLead = (tactics && ((tactics->synergy.flankBreachBias >= 55 && tactics->synergy.siegeWeight < 55)
                                     || (tactics->synergy.siegeWeight >= 55 && liveArmyBreach >= 14))) ? 0 : 1;
    if (tactics && liveCtaExists && !tactics->fairCtaIsDefense && !tactics->situation.heartInDanger
        && ownNear >= minBreachOwn && visibleEnemiesNear >= 2 && ownNear >= visibleEnemiesNear + minBreachLead
        && (tactics->lastSurfaceBreachTick == 0u || tick < tactics->lastSurfaceBreachTick
            || (tick - tactics->lastSurfaceBreachTick) >= 240u)
        && cp->cplayer->taskStack && cp->cplayer->taskStack->numberOfFreeTasks > 24
        && cp->cplayer->taskStack->numberInTaskList[1] < 24) {
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (ctaX > 2 && ctaY > 2 && ctaX < mapW - 3 && ctaY < mapH - 3) {
            bool sN = isSolidOrBlockedTile(cp->world, ctaX, ctaY - 1);
            bool sS = isSolidOrBlockedTile(cp->world, ctaX, ctaY + 1);
            bool sW = isSolidOrBlockedTile(cp->world, ctaX - 1, ctaY);
            bool sE = isSolidOrBlockedTile(cp->world, ctaX + 1, ctaY);
            bool funnel = (sN && sS && (!sW || !sE)) || (sW && sE && (!sN || !sS));
            if (funnel) {
                int dug = 0;
                uint16_t myTag = cp->cplayer->f0_tagId;
                static const int kSB4[4][2] = {{1,0}, {-1,0}, {0,1}, {0,-1}};
                for (int manh = 1; manh <= 3 && dug < 3; ++manh) {
                    for (int dy = -2; dy <= 2 && dug < 3; ++dy) {
                        for (int dx = -2; dx <= 2 && dug < 3; ++dx) {
                            if (std::abs(dx) + std::abs(dy) != manh) continue;
                            int tx = ctaX + dx, ty = ctaY + dy;
                            if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) continue;
                            if (!isTileDiggableForPlayer(cp->world, myTag, tx, ty, mapW, mapH, false)) continue;
                            if (hasTileDigTask(cp->cplayer, tx, ty)) continue;
                            // v28.0 Phase F11 (#63): Require orthogonal contact with non-hostile walkable floor/bridge
                            // or an already-tagged dig tile so surface-area-breach never tags floating dirt pockets!
                            bool orthoConn = false;
                            for (int od = 0; od < 4; ++od) {
                                int ox = tx + kSB4[od][0], oy = ty + kSB4[od][1];
                                if (hasTileDigTask(cp->cplayer, ox, oy)) { orthoConn = true; break; }
                                dk2::MyMapElement *ome = cp->world->v_getMapElem(ox, oy);
                                if (ome && isImpWalkableFloorOrBridge(cp->world, ome)) {
                                    uint16_t oOwn = (uint16_t) (ome->_playerIdFFF & 0x0FFFu);
                                    if (oOwn == myTag || oOwn == 0u || oOwn == dk2::g_neutralPlayerId) {
                                        orthoConn = true; break;
                                    }
                                }
                            }
                            if (!orthoConn) continue;
                            dk2::GameAction act{};
                            act.data1 = ((uint32_t) (uint16_t) ty << 16) | (uint16_t) tx;
                            act.data2 = act.data1;
                            act.actionKind = 40;
                            act.playerTagId = myTag;
                            if (cp->world->callActionHandler(&act) != 0) ++dug;
                        }
                    }
                }
                if (dug > 0) {
                    tactics->lastSurfaceBreachTick = tick;
                    ++tactics->surfaceBreachCount;
                    aiLog("[smart_ai] surface-area-breach: player=%d tick=%u widened funnel at (%d,%d) dug=%d (own=%d vs visEnemies=%d)",
                          (int) myTag, tick, ctaX, ctaY, dug, ownNear, visibleEnemiesNear);
                }
            }
        }
    }

    // 3) v18.1 "Shadow Tactician" + v30.0 Wave E17-6: Shadow Flank Dig!
    // When an offensive CTA stalls in a prolonged positional grind (>= 220 ticks, enemies holding choke),
    // quietly dig a flanking tunnel 8 tiles perpendicular to the main push toward the enemy flank —
    // EXCEPT when an open BFS path <= 16 already connects our front AND local ratio >= 150% (no wasted tunnels!).
    if (tactics && liveCtaExists && !tactics->fairCtaIsDefense && !tactics->situation.heartInDanger
        && activeDuration >= 220 && ownNear >= 3 && visibleEnemiesNear >= 2
        && (tactics->lastShadowFlankTick == 0u || tick < tactics->lastShadowFlankTick
            || (tick - tactics->lastShadowFlankTick) >= 480u)
        && cp->cplayer->taskStack && cp->cplayer->taskStack->numberOfFreeTasks > 28
        && cp->cplayer->taskStack->numberInTaskList[1] < 24) {
        bool skipShadowFlankE17 = false;
        if (ownNear * 2 >= std::max(1, visibleEnemiesNear) * 3) {
            int frontOwnX = -1, frontOwnY = -1, bestFrontD = INT32_MAX;
            for (dk2::CCreature *oc : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(oc) || isUnconsciousBody(oc) || oc->f3C_health <= 0) continue;
                int ox = (int) (oc->f16_pos.x >> 12), oy = (int) (oc->f16_pos.y >> 12);
                int d = std::max(std::abs(ox - ctaX), std::abs(oy - ctaY));
                if (d < bestFrontD) { bestFrontD = d; frontOwnX = ox; frontOwnY = oy; }
            }
            if (frontOwnX >= 0) {
                uint8_t frontWd = ctaMonitorWf ? ctaMonitorWf->sample(frontOwnX, frontOwnY)
                                               : PlayerTactics::CachedWalkField::kInf;
                if (frontWd <= 16u) {
                    skipShadowFlankE17 = true;
                    if (tactics->lastE17FlankSkipLogTick == 0u || tick < tactics->lastE17FlankSkipLogTick
                        || (tick - tactics->lastE17FlankSkipLogTick) >= 360u) {
                        tactics->lastE17FlankSkipLogTick = tick;
                        aiLog("[smart_ai] shadow-flank-dig: skip player=%d tick=%u openBfs=%u own=%d visEn=%d [e17-flank-skip]",
                              (int) cp->cplayer->f0_tagId, tick,
                              (unsigned) frontWd, ownNear, visibleEnemiesNear);
                    }
                }
            }
        }
        dk2::Pos2us *ownH = skipShadowFlankE17 ? nullptr : cp->cplayer->getDungeonHeartPosition();
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (ownH && mapW > 12 && mapH > 12) {
            int dx = ctaX - (int) ownH->x;
            int dy = ctaY - (int) ownH->y;
            double len = std::max(1.0, std::sqrt((double) (dx * dx + dy * dy)));
            // Perpendicular unit vector (alternating left/right flank!)
            double px = -dy / len;
            double py =  dx / len;
            if ((tactics->flankDigSideToggle & 1u) != 0) { px = -px; py = -py; }
            tactics->flankDigSideToggle ^= 1u;
            // v30.0 Wave E18-6: Never assign shadow-flank-dig into solid Impenetrable Rock (or liquid)!
            auto isFlankRayBlockedByRock = [&](int txF, int tyF) -> bool {
                int rockHits = 0;
                for (int st = 1; st <= 6; ++st) {
                    int rx = ctaX + (txF - ctaX) * st / 6;
                    int ry = ctaY + (tyF - ctaY) * st / 6;
                    if (rx < 2 || ry < 2 || rx >= mapW - 2 || ry >= mapH - 2) { ++rockHits; continue; }
                    dk2::MyMapElement *rme = cp->world->v_getMapElem(rx, ry);
                    if (!rme) { ++rockHits; continue; }
                    uint32_t tid = rme->arr6DA4A8_idx;
                    if (tid == kTerrainImpenetrableRock || tid == kTerrainLava || tid == kTerrainWater) {
                        ++rockHits;
                    }
                }
                return rockHits >= 2;
            };
            int flankX = std::clamp(ctaX + (int) std::lround(px * 8.0 + (dx / len) * 3.0), 3, mapW - 4);
            int flankY = std::clamp(ctaY + (int) std::lround(py * 8.0 + (dy / len) * 3.0), 3, mapH - 4);
            bool flankValid = !isFlankRayBlockedByRock(flankX, flankY);
            if (!flankValid) {
                int altX = std::clamp(ctaX + (int) std::lround(-px * 8.0 + (dx / len) * 3.0), 3, mapW - 4);
                int altY = std::clamp(ctaY + (int) std::lround(-py * 8.0 + (dy / len) * 3.0), 3, mapH - 4);
                if (!isFlankRayBlockedByRock(altX, altY)) {
                    flankX = altX;
                    flankY = altY;
                    flankValid = true;
                }
            }
            if (flankValid) {
                int startX = -1, startY = -1, fDistSq = INT32_MAX;
                int tagged = dispatchDigCorridorToward(cp, flankX, flankY, 6, startX, startY, fDistSq);
                if (tagged > 0) {
                    tactics->lastShadowFlankTick = tick;
                    ++tactics->shadowFlankDigs;
                    aiLog("[smart_ai] shadow-flank-dig: player=%d tick=%u grinding front (%d,%d) -> flanking tunnel (%d,%d)->(%d,%d) dug=%d",
                          (int) cp->cplayer->f0_tagId, tick, ctaX, ctaY, startX, startY, flankX, flankY, tagged);
                }
            }
        }
    }

    // v29.0 A16-88 (P0 Unconditional Enemy Heart Detection + Local EHP Ratio):
    // Compute visible reachable enemy DungeonHeart within r<=8 UNCONDITIONALLY (NEVER gated by
    // visibleEnemiesNear == 0! Fixes AI_MireDelta t=8620 timer-expired right on Red's Heart with own=10 vs 3!),
    // plus unified Local EHP Ratio (ownLocalEhp vs enemyLocalEhp, strictly visGrid-only, int64-safe).
    bool enemyHeartVisibleReachable = false;
    bool hasHostileDoorNearCta = false;
    int64_t ownLocalEhp = 0;
    int64_t enemyLocalEhp = 0;
    int localHpSum = 0;
    int localHpCnt = 0;
    if (ownNear > 0 && cp->world && cp->cplayer && tactics) {
        int visWD = 0, visHD = 0;
        const std::vector<uint8_t> &visD = getFairVisibilityGrid(cp, *tactics, 3, 5, visWD, visHD);
        uint16_t myTagD = cp->cplayer->f0_tagId;
        int ehpRad = range + 2;
        const uint8_t maxEhpWd = (ctaMonitorWf && ctaMonitorWf->valid)
                                 ? (uint8_t) std::clamp(ehpRad + 4, 10, ctaMonitorWf->maxSteps) : 255u;
        for (dk2::CCreature *oc : safeOwnedCreatures(cp->cplayer)) {
            if (!isLivingCombatCreature(oc) || isUnconsciousBody(oc) || oc->f3C_health <= 0) continue;
            int ox = (int) (oc->f16_pos.x >> 12), oy = (int) (oc->f16_pos.y >> 12);
            if (std::max(std::abs(ox - ctaX), std::abs(oy - ctaY)) <= ehpRad
                && (!ctaMonitorWf || ctaMonitorWf->sample(ox, oy) <= maxEhpWd)) {
                int hpP = creatureHealthPercent(oc);
                localHpSum += hpP;
                ++localHpCnt;
                ownLocalEhp += (int64_t) effectiveUnitValue(oc->typeId, (int) oc->level) * hpP / 100;
            }
        }
        for (int eiH = 0; eiH < 16; ++eiH) {
            const auto &emH = tactics->enemyMemory[eiH];
            if (!emH.seen || !emH.hasDiscoveredHeart) continue;
            int ehx = (int) emH.discoveredHeartX, ehy = (int) emH.discoveredHeartY;
            // v29.0 A16-88b (Closed Feedback Loop fix): Tighten Heart-bash freeze radius to <=5 (Heart is 5x5,
            // so <=5 = creatures physically hitting Heart!) so CTA 6..8 tiles away STILL rolls onto the Heart!
            if (std::max(std::abs(ehx - ctaX), std::abs(ehy - ctaY)) <= 5
                && isGridCellVisible(visD, visWD, visHD, ehx, ehy)
                && isTileReachableByOpenGrid(cp, visD, visWD, visHD, (uint16_t) ehx, (uint16_t) ehy)) {
                enemyHeartVisibleReachable = true;
                hasHostileDoorNearCta = true;
                break;
            }
        }
        int pGuardD = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList;
             pTag != 0 && pTag < 4096u && dk2::sceneObjectsPresent[pTag] && pGuardD < 32;
             ++pGuardD) {
            dk2::CPlayer *op = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!op) break;
            pTag = op->nextIdx;
            if (op->f0_tagId == myTagD || op->status != 0 || op->f0_tagId == dk2::g_neutralPlayerId) continue;
            bool hostilePlayer = isHostileKeeperId(cp, op->f0_tagId) || (op->f0_tagId == dk2::g_goodPlayerId);
            if (!hostilePlayer) continue;
            if (visibleEnemiesNear > 0) {
                for (dk2::CCreature *ec : safeOwnedCreatures(op)) {
                    if (!isLivingCombatCreature(ec) || isUnconsciousBody(ec) || ec->f3C_health <= 0
                        || (ec->stateFlags & 0x00200001u) != 0u || isEnemyHiddenOrCaptive(ec)) continue;
                    int ex = (int) (ec->f16_pos.x >> 12), ey = (int) (ec->f16_pos.y >> 12);
                    if (std::max(std::abs(ex - ctaX), std::abs(ey - ctaY)) > ehpRad) continue;
                    if (!isGridCellVisible(visD, visWD, visHD, ex, ey)) continue;
                    if (ctaMonitorWf && ctaMonitorWf->sample(ex, ey) > maxEhpWd) continue;
                    int eHpP = creatureHealthPercent(ec);
                    enemyLocalEhp += (int64_t) effectiveUnitValue(ec->typeId, (int) ec->level) * eHpP / 100;
                }
            }
        }
    }
    // v30.0 Wave E8-4 (100% Fair visGrid-only Enemy EHP Hysteresis): Keep a 45t 75%-decayed peak of
    // our own previously visGrid-observed enemyLocalEhp strictly when visibleEnemiesNear > 0 AND 0 kills
    // happened since peak (distinguishes hand-pickup ambush from enemies we actually killed!).
    // Use localRatioPctLive for winningForce/heartFinisherHold so winning pushes NEVER abort as force-depleted!
    if (tactics && enemyLocalEhp > 0) {
        if (tactics->ctaPeakEnemyEhpTick == 0u || tick < tactics->ctaPeakEnemyEhpTick
            || (tick - tactics->ctaPeakEnemyEhpTick) > 45u
            || tactics->situation.killsTotal != tactics->ctaPeakEnemyEhpKills
            || enemyLocalEhp >= tactics->ctaPeakEnemyEhp) {
            tactics->ctaPeakEnemyEhp = enemyLocalEhp;
            tactics->ctaPeakEnemyEhpTick = tick;
            tactics->ctaPeakEnemyEhpKills = tactics->situation.killsTotal;
        }
    }
    int64_t effectiveEnemyEhp = enemyLocalEhp;
    bool usedEhpPeakHold = false;
    if (tactics && visibleEnemiesNear > 0 && tactics->ctaPeakEnemyEhp > 0
        && tactics->ctaPeakEnemyEhpTick != 0u && tick >= tactics->ctaPeakEnemyEhpTick
        && (tick - tactics->ctaPeakEnemyEhpTick) <= 45u
        && tactics->situation.killsTotal == tactics->ctaPeakEnemyEhpKills) {
        int64_t heldEnemyEhp = (tactics->ctaPeakEnemyEhp * 75) / 100;
        if (heldEnemyEhp > effectiveEnemyEhp) {
            effectiveEnemyEhp = heldEnemyEhp;
            usedEhpPeakHold = true;
        }
    }
    int localRatioPctLive = (enemyLocalEhp > 0)
                            ? (int) std::min<int64_t>(999, ownLocalEhp * 100 / enemyLocalEhp)
                            : 999;
    int localRatioPct = (effectiveEnemyEhp > 0)
                        ? (int) std::min<int64_t>(999, ownLocalEhp * 100 / effectiveEnemyEhp)
                        : 999;
    int ctaLocalAvgHp = (localHpCnt > 0) ? (localHpSum / localHpCnt) : 100;
    bool heartFinisherHold = (enemyHeartVisibleReachable && ownNear >= 3
                              && (enemyLocalEhp == 0 || localRatioPctLive >= 90)
                              && ctaLocalAvgHp >= 40);
    bool dominantHold = (ownNear >= 4 && localRatioPct >= 140 && ctaLocalAvgHp >= 50);
    if (usedEhpPeakHold && tactics
        && (tactics->lastEhpHoldLogTick == 0u || tick < tactics->lastEhpHoldLogTick
            || (tick - tactics->lastEhpHoldLogTick) >= 300u)) {
        tactics->lastEhpHoldLogTick = tick;
        aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u ehp-hold live=%lld eff=%lld own=%lld ratio=%d%% vis=%d [e8-ehp-hold]",
              (int) cp->cplayer->f0_tagId, tick, (long long) enemyLocalEhp, (long long) effectiveEnemyEhp,
              (long long) ownLocalEhp, localRatioPct, visibleEnemiesNear);
    }

    // v25.0 + v26.0 + v27.0 + v28.0 Phase F8 (#24): Check actively-bashed enemy Door within r<=7 when
    // visibleEnemiesNear == 0 (Heart detection above already ran unconditionally!).
    if (!hasHostileDoorNearCta && ownNear > 0 && visibleEnemiesNear == 0 && cp->world && cp->cplayer && tactics) {
        int visWD = 0, visHD = 0;
        const std::vector<uint8_t> &visD = getFairVisibilityGrid(cp, *tactics, 3, 5, visWD, visHD);
        uint16_t myTagD = cp->cplayer->f0_tagId;
        bool trackedDoorSeen = false;
        uint16_t closestDoorTag = 0;
        int closestDoorHp = 0;
        int closestDoorDistSq = INT32_MAX;
        int nudgeDoorAdjX = -1, nudgeDoorAdjY = -1;
        int nudgeDoorDistSq = INT32_MAX;
        int pGuardD = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList;
             pTag != 0 && pTag < 4096u && dk2::sceneObjectsPresent[pTag] && pGuardD < 32;
             ++pGuardD) {
            dk2::CPlayer *op = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!op) break;
            pTag = op->nextIdx;
            if (op->f0_tagId == myTagD || op->status != 0 || !isHostileKeeperId(cp, op->f0_tagId)) continue;
            // 2) Visible reachable built enemy Door within r<=7 (blueprint == 0)
            uint16_t dTag = (uint16_t) op->ownedDoor_first;
            for (int dg = 0; dg < 64 && dTag > 0 && dTag < 4096u && !hasHostileDoorNearCta; ++dg) {
                dk2::CDoor *dr = (dk2::CDoor *) getSceneObjectSafe(dTag);
                if (!dr) break;
                uint16_t nextDTag = dr->fC_playerNodeY;
                if (dr->blueprint == 0 && dr->f3C_health > 0) {
                    int drx = (int) (dr->f16_pos.x >> 12);
                    int dry = (int) (dr->f16_pos.y >> 12);
                    int dx = drx - ctaX;
                    int dy = dry - ctaY;
                    int dSq = dx * dx + dy * dy;
                    if (std::max(std::abs(dx), std::abs(dy)) <= 7
                        && isGridCellVisible(visD, visWD, visHD, drx, dry)) {
                        bool activelyBashed = false;
                        if (tactics->lastCtaDoorTag == dr->f0_tagId) {
                            trackedDoorSeen = true;
                            if (dr->f3C_health < tactics->lastCtaDoorHp) activelyBashed = true;
                            tactics->lastCtaDoorHp = dr->f3C_health;
                        } else if (dSq < closestDoorDistSq) {
                            closestDoorDistSq = dSq;
                            closestDoorTag = dr->f0_tagId;
                            closestDoorHp = dr->f3C_health;
                        }
                        if (!activelyBashed && activeDuration >= 240u) {
                            for (dk2::CCreature *fc : safeOwnedCreatures(cp->cplayer)) {
                                if (!isLivingCombatCreature(fc)) continue;
                                if (fc->cstate.fun_478050() != 22) continue;
                                int fx = (int) (fc->f16_pos.x >> 12);
                                int fy = (int) (fc->f16_pos.y >> 12);
                                if (std::max(std::abs(fx - drx), std::abs(fy - dry)) <= 2) {
                                    activelyBashed = true;
                                    tactics->lastCtaDoorTag = dr->f0_tagId;
                                    tactics->lastCtaDoorHp = dr->f3C_health;
                                    trackedDoorSeen = true;
                                    break;
                                }
                            }
                        }
                        if (activelyBashed || activeDuration < 240u) {
                            int adjReachX = -1, adjReachY = -1;
                            bool doorReachable = isTileReachableByOpenGrid(cp, visD, visWD, visHD, (uint16_t) drx, (uint16_t) dry);
                            if (doorReachable) {
                                adjReachX = drx;
                                adjReachY = dry;
                            }
                            static const int kDD[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                            for (int d = 0; d < 4 && (!doorReachable || dSq > 2 * 2); ++d) {
                                int nx = drx + kDD[d][0], ny = dry + kDD[d][1];
                                dk2::MyMapElement *nme = (nx >= 1 && ny >= 1 && nx < visWD - 1 && ny < visHD - 1)
                                                         ? cp->world->v_getMapElem(nx, ny) : nullptr;
                                if (nme && isImpWalkableFloorOrBridge(cp->world, nme)
                                    && isTileReachableByOpenGrid(cp, visD, visWD, visHD, (uint16_t) nx, (uint16_t) ny)) {
                                    doorReachable = true;
                                    adjReachX = nx;
                                    adjReachY = ny;
                                    break;
                                }
                            }
                            if (doorReachable) {
                                if (dSq > 2 * 2 && adjReachX > 0 && dSq < nudgeDoorDistSq) {
                                    nudgeDoorDistSq = dSq;
                                    nudgeDoorAdjX = adjReachX;
                                    nudgeDoorAdjY = adjReachY;
                                }
                                hasHostileDoorNearCta = true;
                                break;
                            }
                        }
                    }
                }
                if (nextDTag == dTag) break;
                dTag = nextDTag;
            }
            if (hasHostileDoorNearCta) break;
        }
        if (hasHostileDoorNearCta && nudgeDoorAdjX > 0 && nudgeDoorAdjY > 0
            && !tactics->fairCtaIsDefense && activeDuration >= 30u && activeDuration < 220u) {
            dk2::Vec3i doorPos = {(nudgeDoorAdjX << 12) + 2048, (nudgeDoorAdjY << 12) + 2048, 0};
            if (cp->cplayer->fun_4BBD30(kSpellCallToArms, &doorPos, nullptr)) {
                invalidateTickCaches(cp);
                cp->callToArmsPos = doorPos;
                cp->callToArmsCounter = (int) cp->removeCallToArmsAfter;
                tactics->fairCtaNoEnemySinceTick = -1;
            }
        }
        if (!trackedDoorSeen && closestDoorTag != 0) {
            tactics->lastCtaDoorTag = closestDoorTag;
            tactics->lastCtaDoorHp = closestDoorHp;
        }
    }

    // v29.0 A16-104 + A16-104b (Live Assault CTA Recenter — Closed Feedback Loop calibrated):
    // When a large offensive fist (ownNear >= 8) sits near CTA while < half fights (ownFightingNear*2 < ownNear),
    // nudge CTA by 4..6 tiles (NEVER jumping >6 tiles outside ownNear radius!), strictly forward/lateral
    // toward an open visible enemy Heart or >=2-enemy combat centroid, and reset fairCtaStartTick so
    // force-depleted/stalled-no-contact NEVER fires 9 ticks after shifting!
    if (tactics && liveCtaExists && !tactics->fairCtaIsDefense && !tactics->situation.heartInDanger
        && cp->world && cp->cplayer
        && ownNear >= 8 && ownFightingNear > 0 && ownFightingNear * 2 < ownNear
        && activeDuration >= 60
        && (tactics->lastCtaRecenterTick == 0u || tick >= tactics->lastCtaRecenterTick + 120u)) {
        int visWR = 0, visHR = 0;
        const std::vector<uint8_t> &visR = getFairVisibilityGrid(cp, *tactics, 3, 5, visWR, visHR);
        uint16_t myTagR = cp->cplayer->f0_tagId;
        dk2::Pos2us *ownHR = cp->cplayer->getDungeonHeartPosition();
        int oldOwnHD = ownHR ? (std::abs(ctaX - (int) ownHR->x) + std::abs(ctaY - (int) ownHR->y)) : 0;
        int goalRX = -1, goalRY = -1;
        const char *rcSrc = nullptr;

        // Priority 1: Visible reachable enemy DungeonHeart within 4..12 tiles of CTA!
        int bestHeartCheb = 99;
        for (int eiR = 0; eiR < 16; ++eiR) {
            const auto &emR = tactics->enemyMemory[eiR];
            if (!emR.seen || !emR.hasDiscoveredHeart) continue;
            int ehx = (int) emR.discoveredHeartX, ehy = (int) emR.discoveredHeartY;
            int ch = std::max(std::abs(ehx - ctaX), std::abs(ehy - ctaY));
            if (ch >= 4 && ch <= 12 && ch < bestHeartCheb
                && isGridCellVisible(visR, visWR, visHR, ehx, ehy)
                && isTileReachableByOpenGrid(cp, visR, visWR, visHR, (uint16_t) ehx, (uint16_t) ehy)) {
                bestHeartCheb = ch;
                uint16_t ambCX = 0, ambCY = 0;
                int ambSlC = 0, ambBfsLC = 0, ambBfsHC = 0, ambEnHpC = 100;
                if (tryFindFairLairAmbushTarget(cp, *tactics, visR, visWR, visHR, tick,
                                                ctaX, ctaY, ehx, ehy,
                                                ambCX, ambCY, ambSlC, ambBfsLC, ambBfsHC, ambEnHpC)) {
                    goalRX = (int) ambCX;
                    goalRY = (int) ambCY;
                    rcSrc = "lair-ambush";
                } else {
                    goalRX = ehx;
                    goalRY = ehy;
                    rcSrc = "enemy-heart";
                }
            }
        }

        // Priority 2: Centroid of >= 2 visible living hostile fighters within r<=12 (only if 0 enemies within r<=3 of CTA!)
        if (goalRX < 0) {
            int closeR3 = 0;
            int sumEx = 0, sumEy = 0, sumW = 0;
            int candEx[32] = {}, candEy[32] = {};
            int candN = 0;
            int pGuardR = 0;
            for (uint16_t pTagR = cp->world->playerList.allocatedList;
                 pTagR != 0 && pTagR < 4096u && dk2::sceneObjectsPresent[pTagR] && pGuardR < 32;
                 ++pGuardR) {
                dk2::CPlayer *opR = (dk2::CPlayer *) getSceneObjectSafe(pTagR);
                if (!opR) break;
                pTagR = opR->nextIdx;
                if (opR->f0_tagId == myTagR || opR->status != 0 || opR->f0_tagId == dk2::g_neutralPlayerId) continue;
                if (!isHostileKeeperId(cp, opR->f0_tagId) && opR->f0_tagId != dk2::g_goodPlayerId) continue;
                for (dk2::CCreature *ec : safeOwnedCreatures(opR)) {
                    if (!isLivingCombatCreature(ec) || isUnconsciousBody(ec) || ec->f3C_health <= 0
                        || (ec->stateFlags & 0x00200001u) != 0u || isEnemyHiddenOrCaptive(ec)) continue;
                    int ex = (int) (ec->f16_pos.x >> 12), ey = (int) (ec->f16_pos.y >> 12);
                    int ch = std::max(std::abs(ex - ctaX), std::abs(ey - ctaY));
                    if (ch > 12) continue;
                    if (!isGridCellVisible(visR, visWR, visHR, ex, ey)) continue;
                    if (ch <= 3) { ++closeR3; continue; }
                    int w = (ec->isInBattleFlag != 0) ? 3 : 1;
                    sumEx += ex * w;
                    sumEy += ey * w;
                    sumW += w;
                    if (candN < 32) {
                        candEx[candN] = ex;
                        candEy[candN] = ey;
                        ++candN;
                    }
                }
            }
            if (closeR3 == 0 && candN >= 2 && sumW >= 4) {
                int cenX = sumEx / sumW;
                int cenY = sumEy / sumW;
                int bestCD = INT32_MAX;
                for (int ci = 0; ci < candN; ++ci) {
                    int tx = candEx[ci], ty = candEy[ci];
                    int ch = std::max(std::abs(tx - ctaX), std::abs(ty - ctaY));
                    if (ch < 4 || ch > 12) continue;
                    if (ownHR && (std::abs(tx - (int) ownHR->x) + std::abs(ty - (int) ownHR->y)) + 2 < oldOwnHD) continue;
                    if (isTileInCombatPitRoom(cp->world, tx, ty)) continue;
                    if (!isTileReachableByOpenGrid(cp, visR, visWR, visHR, (uint16_t) tx, (uint16_t) ty)) continue;
                    int cd = std::abs(tx - cenX) + std::abs(ty - cenY);
                    if (cd < bestCD) {
                        bestCD = cd;
                        goalRX = tx;
                        goalRY = ty;
                        rcSrc = "combat-centroid";
                    }
                }
            }
        }

        // v30.0 Wave E18-2: Reverse-BFS gradient descent step (4..6 tiles along corridor via ctaWalkField,
        // NEVER linear Euclidean ray-clipping into rock walls!)
        int rcX = -1, rcY = -1;
        bool usedRecenterBfsGrad = false;
        if (goalRX > 2 && goalRY > 2 && rcSrc != nullptr) {
            int gCheb = std::max(std::abs(goalRX - ctaX), std::abs(goalRY - ctaY));
            const PlayerTactics::CachedWalkField *rcGoalWf = ensureCtaWalkField(
                cp, *tactics, visR, visWR, visHR, goalRX, goalRY);
            uint8_t curGoalWd = rcGoalWf ? rcGoalWf->sample(ctaX, ctaY) : PlayerTactics::CachedWalkField::kInf;
            if (gCheb <= 6 && (!ctaMonitorWf || ctaMonitorWf->sample(goalRX, goalRY) <= 10u)) {
                rcX = goalRX;
                rcY = goalRY;
                usedRecenterBfsGrad = (rcGoalWf != nullptr && curGoalWd < PlayerTactics::CachedWalkField::kInf);
            } else {
                int mapWR = cp->world->v_getCMapWidth_508FA0();
                int mapHR = cp->world->v_getCMapHeight_508FB0();
                if (rcGoalWf && curGoalWd < PlayerTactics::CachedWalkField::kInf) {
                    uint8_t bestGoalWd = curGoalWd;
                    int bestStepPen = INT32_MAX;
                    for (int oy = -6; oy <= 6; ++oy) {
                        for (int ox = -6; ox <= 6; ++ox) {
                            int ch = std::max(std::abs(ox), std::abs(oy));
                            if (ch < 4 || ch > 6) continue;
                            int tx = ctaX + ox, ty = ctaY + oy;
                            if (tx < 2 || ty < 2 || tx >= mapWR - 2 || ty >= mapHR - 2) continue;
                            if (ctaMonitorWf && ctaMonitorWf->sample(tx, ty) > 10u) continue;
                            uint8_t gWd = rcGoalWf->sample(tx, ty);
                            if (gWd >= curGoalWd) continue;
                            if (isTileInCombatPitRoom(cp->world, tx, ty)) continue;
                            if (!isTileReachableByOpenGrid(cp, visR, visWR, visHR, (uint16_t) tx, (uint16_t) ty)) continue;
                            int pen = std::abs(ch - 5);
                            if (gWd < bestGoalWd || (gWd == bestGoalWd && pen < bestStepPen)) {
                                bestGoalWd = gWd;
                                bestStepPen = pen;
                                rcX = tx;
                                rcY = ty;
                                usedRecenterBfsGrad = true;
                            }
                        }
                    }
                }
                if (rcX < 0) {
                    int stepX = ctaX + (goalRX - ctaX) * 5 / std::max(1, gCheb);
                    int stepY = ctaY + (goalRY - ctaY) * 5 / std::max(1, gCheb);
                    int bestStepD = INT32_MAX;
                    for (int oy = -2; oy <= 2; ++oy) {
                        for (int ox = -2; ox <= 2; ++ox) {
                            int tx = std::clamp(stepX + ox, 2, mapWR - 3);
                            int ty = std::clamp(stepY + oy, 2, mapHR - 3);
                            int ch = std::max(std::abs(tx - ctaX), std::abs(ty - ctaY));
                            if (ch < 4 || ch > 6) continue;
                            if (ctaMonitorWf && ctaMonitorWf->sample(tx, ty) > 10u) continue;
                            if (isTileInCombatPitRoom(cp->world, tx, ty)) continue;
                            if (!isTileReachableByOpenGrid(cp, visR, visWR, visHR, (uint16_t) tx, (uint16_t) ty)) continue;
                            int dg = std::abs(tx - goalRX) + std::abs(ty - goalRY);
                            if (dg < bestStepD) {
                                bestStepD = dg;
                                rcX = tx;
                                rcY = ty;
                            }
                        }
                    }
                }
            }
        }

        if (rcX > 2 && rcY > 2 && rcSrc != nullptr) {
            dk2::Vec3i recPos = {(rcX << 12) + 2048, (rcY << 12) + 2048, 0};
            if (cp->cplayer->fun_4BBD30(kSpellCallToArms, &recPos, nullptr)) {
                invalidateTickCaches(cp);
                cp->callToArmsPos = recPos;
                cp->callToArmsCounter = std::max<int>(cp->callToArmsCounter, 220);
                tactics->lastCtaRecenterTick = tick;
                tactics->fairCtaStartTick = (int) tick;
                tactics->fairCtaNoEnemySinceTick = -1;
                if (std::max(std::abs(rcX - ctaX), std::abs(rcY - ctaY)) > 6) {
                    tactics->ctaPeakEnemyEhp = 0;
                    tactics->ctaPeakEnemyEhpTick = 0u;
                }
                aiLog("[smart_ai] cta-recenter: player=%d tick=%u shifted (%d,%d) -> (%d,%d) src=%s own=%d fight=%d%s",
                      (int) myTagR, tick, ctaX, ctaY, rcX, rcY, rcSrc, ownNear, ownFightingNear,
                      usedRecenterBfsGrad ? " [e18-cta-bfs-step]" : "");
                return 1;
            }
        }
    }

    // v15.0 Phase 3 / v28.0 F8 (#24) / v29.0 A16-88 (Local EHP Ratio & Heart Finisher) / A16-104:
    // Never abort a winning Heart siege (heartFinisherHold: maxExtendTotal=2400, minExtendMana=1000) or
    // 1.4x+ dominant healthy push (dominantHold: minExtendMana=2000), BUT never extend a frozen empty flag
    // (visEnemies==0 && !heartOrDoor && ownFightingNear==0 && total>=450)!
    int minExtendMana = heartFinisherHold
                        ? 1000
                        : (dominantHold
                           ? 2000
                           : ((hasHostileDoorNearCta || ownNear >= 10)
                              ? 6000
                              : std::max(12000, (int) ((int64_t) std::max(1, cp->cplayer->maxMana) * 15 / 100))));
    int maxExtendTotal = heartFinisherHold ? 2400 : (hasHostileDoorNearCta ? 1500 : 900);
    bool wideEnemyReachable = (wideReachX > 2 && wideReachY > 2);
    bool stalledEmptyExtend = (visibleEnemiesNear == 0 && !hasHostileDoorNearCta
                               && ownFightingNear == 0 && totalActiveCtaTicks >= 450);
    if (tactics && liveCtaExists && !tactics->fairCtaIsDefense && !tactics->situation.heartInDanger
        && !stalledEmptyExtend
        && cp->callToArmsCounter <= 25
        && (ownNear >= 4 || heartFinisherHold)
        && (visibleEnemiesNear > 0 || wideEnemyReachable || ownFightingNear > 0 || hasHostileDoorNearCta)
        && (tactics->situation.avgHpPct >= 55 || heartFinisherHold || dominantHold)
        && totalActiveCtaTicks < maxExtendTotal
        && cp->cplayer->mana >= minExtendMana) {
        cp->callToArmsCounter = std::max<int>(cp->callToArmsCounter, 180);
        aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u extended offensive CTA -> %d (own=%d visEnemies=%d heartOrDoor=%d avgHp=%d%% ratio=%d%% total=%d)",
              (int) cp->cplayer->f0_tagId, tick, (int) cp->callToArmsCounter,
              ownNear, visibleEnemiesNear, (int) hasHostileDoorNearCta, ctaLocalAvgHp, localRatioPct, totalActiveCtaTicks);
    }

    if (cp->callToArmsCounter <= 0) {
        cancelCallToArmsClean(cp);
        bool wasDefense = tactics ? tactics->fairCtaIsDefense : false;
        if (tactics) {
            flushCtaRallyAndSeedReturn(cp, *tactics, tick);
            resetFairCtaState(*tactics);
            // v16.1/v25.0 + F8 (#24) + v29.0 A10-12/A11-16: Blacklist unreachable/empty target (full backoff) OR
            // apply short 240t anti-repeat on timer-expired away from Hearts/doors BEFORE returning!
            dk2::Pos2us *tHeartE = cp->cplayer->getDungeonHeartPosition();
            bool farOwnHeartT = !tHeartE || std::max(std::abs(ctaX - (int) tHeartE->x), std::abs(ctaY - (int) tHeartE->y)) > 14;
            bool nearEnemyHeartT = false;
            for (int eiT = 0; eiT < 16; ++eiT) {
                const auto &emT = tactics->enemyMemory[eiT];
                if (emT.seen && emT.hasDiscoveredHeart
                    && std::max(std::abs(ctaX - (int) emT.discoveredHeartX), std::abs(ctaY - (int) emT.discoveredHeartY)) <= 10) {
                    nearEnemyHeartT = true; break;
                }
            }
            if (!wasDefense && !hasHostileDoorNearCta && (ownNear == 0 || visibleEnemiesNear == 0)) {
                uint32_t blkTicks = recordCtaTargetBlocked(*tactics, (uint16_t) ctaX, (uint16_t) ctaY, tick);
                clearBlockedAttackTarget(cp, *tactics);
                int tagged = 0;
                if (ownNear == 0) {
                    int digX = -1, digY = -1, fDistSq = INT32_MAX;
                    tagged = dispatchDigCorridorToward(cp, ctaX, ctaY, 6, digX, digY, fDistSq);
                }
                aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u blacklisted unreachable/empty target (%d,%d) for %u ticks (timer-expired own=%d visEnemies=%d breachDug=%d)",
                      (int) cp->cplayer->f0_tagId, tick, ctaX, ctaY, blkTicks, ownNear, visibleEnemiesNear, tagged);
            } else if (!wasDefense && farOwnHeartT && !hasHostileDoorNearCta && !nearEnemyHeartT
                       && !tactics->situation.heartInDanger) {
                recordCtaTargetBlocked(*tactics, (uint16_t) ctaX, (uint16_t) ctaY, tick, 240u);
                clearBlockedAttackTarget(cp, *tactics);
            }
            int dKillsCta = tactics->situation.killsTotal - tactics->ctaOriginKills;
            int dLossCta = tactics->totalArmyLosses - tactics->ctaOriginLosses;
            int durCta = std::max(0, totalActiveCtaTicks);
            aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u removed (reason=timer-expired own=%d visEnemies=%d) dur=%dt dKills=%d dLoss=%d",
                  (int) cp->cplayer->f0_tagId, tick, ownNear, visibleEnemiesNear, durCta, dKillsCta, dLossCta);
        }
        return 1;
    }

    const char *cancelReason = nullptr;

    // v29.0 A16-89b + v31.0 Wave E10a-2 + v30.0 Wave E20b-3 ([e20b-fast-ferry]):
    // Two-echelon long-range cta-ferry-drop for BOTH offensive AND defensive CTAs:
    //  - Echelon 1 (activeDuration 30..120, every 30t, curWalk >= 16, dStage >= 8, saved >= 8, batch 4/3)
    //  - Echelon 2 (activeDuration > 120, every 30t, curWalk >= 14, dStage >= 8, saved >= 8, batch 4/3)
    //  - Strictly preserves lastDroppedCounter >= 45u & sniperDropImmunity 45u -> 0 xmod_pp40!
    if (tactics && liveCtaExists && (tactics->fairCtaIsDefense || !tactics->situation.heartInDanger)
        && cp->world && cp->cplayer) {
        bool isEchelon1 = (activeDuration >= 30 && activeDuration <= 120 && (tick % 30u) == 0u);
        bool isEchelon2 = (activeDuration > 120 && (tick % 30u) == 0u);
        if (isEchelon1 || isEchelon2) {
            int liveArmyFerry = countLivingCombatCreatures(cp);
            bool echelonGateOk = (liveArmyFerry >= 6)
                                 && (isEchelon2 || ownNear < std::min(16, (liveArmyFerry * 70) / 100));
            if (echelonGateOk) {
                int mapWF = cp->world->v_getCMapWidth_508FA0();
                int mapHF = cp->world->v_getCMapHeight_508FB0();
                uint16_t myTagF = cp->cplayer->f0_tagId;
                int visWF = 0, visHF = 0;
                const std::vector<uint8_t> &visF = getFairVisibilityGrid(cp, *tactics, 3, 5, visWF, visHF);
                bool defHeartDirectThreat = false;
                if (tactics->fairCtaIsDefense) {
                    dk2::Pos2us *hPosF = cp->cplayer->getDungeonHeartPosition();
                    if (hPosF && hPosF->x > 0 && hPosF->y > 0) {
                        defHeartDirectThreat = (countFairEnemyCombatNearTile(
                            cp, visF, visWF, visHF, (int) hPosF->x, (int) hPosF->y, 3) > 0);
                    }
                }
                int stageFX = -1, stageFY = -1, stageWalkDist = 0;
                bool foundFrontier = findFurthestSafeOwnFrontierTileToward(
                    cp, *tactics, visF, visWF, visHF, ctaX, ctaY, 72,
                    stageFX, stageFY, stageWalkDist);
                if (foundFrontier && stageFX >= 0) {
                    // v30.0 Wave E18-1: O(1) CachedWalkField from CTA (R=64, TTL=25t, 0 navCostScratch clobber!)
                    const PlayerTactics::CachedWalkField *ferryCtaWf = ensureCtaWalkField(
                        cp, *tactics, visF, visWF, visHF, ctaX, ctaY);
                    auto walkToCtaF = [&](int qx, int qy) -> int {
                        if (!ferryCtaWf) return 0xFFFF;
                        uint8_t d = ferryCtaWf->sample(qx, qy);
                        return (d == PlayerTactics::CachedWalkField::kInf) ? 0xFFFF : (int) d;
                    };

                    struct FerryPick { dk2::CCreature *c = nullptr; int sc = 0; int curWalk = 0; bool slow = false; };
                    std::vector<FerryPick> fpicks;
                    bool warlockHoldF = isSpellPendingResearch(cp, kSpellHeal);
                    bool wkspQueuedF = (cp->cplayer->manufactures.numberOfUsedItems > 0);
                    int stageWalkCta = walkToCtaF(stageFX, stageFY);
                    if (stageWalkCta >= 0xFFFF) stageWalkCta = stageWalkDist;
                    // v30.0 Wave E17-4 + E20b-3: Fast ferry (curWalk >= 16/14, dStage >= 8, saved >= 8, batch 4/3,
                    // 30t cadence, 90u combatMicroCooldowns, keeping lastDroppedCounter >= 45u & sniperDropImmunity 45u!)
                    int minCurWalkCta = isEchelon1 ? 16 : 14;
                    if (tactics->fairCtaIsDefense && defHeartDirectThreat) {
                        minCurWalkCta = std::max(minCurWalkCta, 16);
                    }
                    int maxBatchFerry = (ownNear * 2 < liveArmyFerry) ? 4 : 3;
                    for (dk2::CCreature *fc : safeOwnedCreatures(cp->cplayer)) {
                        if (!isLivingCombatCreature(fc) || !fc->_belongsTo((int16_t) myTagF)) continue;
                        if (cp->cplayer->hasThingInHand(fc->f0_tagId)) continue;
                        if ((fc->stateFlags & 0x00200001u) != 0 || fc->isInBattleFlag != 0) continue;
                        if (isUnconsciousBody(fc) || fc->cstate.currentStateId == 0x4C
                            || fc->cstate.currentStateId == 51 || fc->cstate.currentStateId == 52) continue;
                        if (fc->lastDroppedCounter < 45u) continue;
                        if (wasTagOnCooldown(tactics->sniperDropImmunity, fc->f0_tagId, tick, 45u)) continue;
                        int fhp = creatureHealthPercent(fc);
                        if (isCreatureInCombatPit(fc) && fhp < 80) continue;
                        if (fhp < 75) continue;
                        if (isProtectedResearcher(cp, fc) || isProtectedWorkshopCrafter(cp, fc)) continue;
                        if (warlockHoldF && (fc->typeId == 5 || fc->typeId == 34 || isHeroWizard(fc))) continue;
                        if (isValidRoomTag(fc->roomId)) {
                            const dk2::CRoom *frm = (const dk2::CRoom *) dk2::sceneObjects[fc->roomId];
                            if (frm && frm->typeId == CRoom_typeId_Workshop && wkspQueuedF
                                && (fc->typeId == 10 || fc->typeId == 35 || isBileDemonCreature(fc))) continue;
                        }
                        if (wasTagOnCooldown(tactics->combatMicroCooldowns, 64, fc->f0_tagId, tick, 90u)) continue;
                        if (wasRecentlyEvacuated(*tactics, fc->f0_tagId, tick) || isWoundedRecoveryActive(cp, fc)) continue;
                        // v30.0 Wave E15-P0-1: Binary-exact Slap-Drop shield (never blocks Slowed fighters!)
                        if (isSlapDropProtected(cp, fc, 100)) continue;
                        int fcx = (int) (fc->f16_pos.x >> 12), fcy = (int) (fc->f16_pos.y >> 12);
                        dk2::MyMapElement *fcme = cp->world->v_getMapElem(fcx, fcy);
                        if (!fcme || (fcme->_playerIdFFF & 0x0FFFu) != myTagF) continue;
                        bool slowTankF = isBileDemonCreature(fc) || (fc->typeId == 15u /*Giant*/);
                        int minSaveWalk = 8;
                        int dStage = std::max(std::abs(fcx - stageFX), std::abs(fcy - stageFY));
                        int curWalkCta = walkToCtaF(fcx, fcy);
                        if (curWalkCta >= 0xFFFF) {
                            // Far straggler outside 72-step BFS: lower bound is max(73, cheb)
                            curWalkCta = std::max(73, std::max(std::abs(fcx - ctaX), std::abs(fcy - ctaY)));
                        }
                        if (curWalkCta < minCurWalkCta || dStage < 8 || (curWalkCta - stageWalkCta) < minSaveWalk) continue;
                        int fsc = (int) fc->level * 60 + fhp + std::min(curWalkCta, 60) * 3 + (slowTankF ? 120 : 0);
                        fpicks.push_back({fc, fsc, curWalkCta, slowTankF});
                    }
                    std::sort(fpicks.begin(), fpicks.end(),
                              [](const FerryPick &a, const FerryPick &b) { return a.sc > b.sc; });
                    int ferried = 0;
                    int fxUsed[4] = {-1, -1, -1, -1}, fyUsed[4] = {-1, -1, -1, -1};
                    for (const FerryPick &fp : fpicks) {
                        if (ferried >= maxBatchFerry) break;
                        uint16_t dX = 0, dY = 0;
                        bool foundF = false;
                        int minDropSave = 8;
                        for (int r = 0; r <= 3 && !foundF; ++r) {
                            for (int oy = -r; oy <= r && !foundF; ++oy) {
                                for (int ox = -r; ox <= r && !foundF; ++ox) {
                                    if (std::max(std::abs(ox), std::abs(oy)) != r) continue;
                                    int cx = stageFX + ox, cy = stageFY + oy;
                                    if (cx < 2 || cy < 2 || cx >= mapWF - 2 || cy >= mapHF - 2) continue;
                                    bool dupU = false;
                                    for (int fi = 0; fi < ferried; ++fi) {
                                        if (fxUsed[fi] == cx && fyUsed[fi] == cy) { dupU = true; break; }
                                    }
                                    if (dupU) continue;
                                    if (isTileInCombatPitRoom(cp->world, cx, cy)) continue;
                                    if (countFairEnemyCombatNearTile(cp, visF, visWF, visHF, cx, cy, 3) > 0) continue;
                                    if (isVisibleEnemyReaperNear(cp, visF, visWF, visHF, cx, cy, 8)) continue;
                                    // v30.0 Wave E17-4: Strictly verify REAL BFS walkDist savings (rejects dead-end pockets behind rock!)
                                    int dropWalkCta = walkToCtaF(cx, cy);
                                    if (dropWalkCta >= 0xFFFF || (fp.curWalk - dropWalkCta) < minDropSave) continue;
                                    dk2::MyMapElement *dme = cp->world->v_getMapElem(cx, cy);
                                    if (!dme || (dme->_playerIdFFF & 0x0FFFu) != myTagF || dme->sub_454110()) continue;
                                    if (!dk2::checkPlayerAllowToDrop(cp->world, myTagF, (dk2::CThing *) fp.c, cx, cy)) continue;
                                    if (!isTileConnectedToHeart(cp, (uint16_t) cx, (uint16_t) cy)) continue;
                                    dX = (uint16_t) cx;
                                    dY = (uint16_t) cy;
                                    foundF = true;
                                }
                            }
                        }
                        if (foundF && safeMoveCreatureToTile(cp, fp.c, dX, dY, "cta-ferry-drop")) {
                            recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                              tactics->combatMicroCooldownNext, fp.c->f0_tagId, tick, true);
                            recordTagCooldown(tactics->sniperDropImmunity,
                                              tactics->sniperDropImmunityNext, fp.c->f0_tagId, tick, true);
                            fxUsed[ferried] = (int) dX;
                            fyUsed[ferried] = (int) dY;
                            ++ferried;
                        }
                    }
                    if (ferried > 0) {
                        invalidateTickCaches(cp);
                        bool isDeepFrontier = (stageWalkDist > 12 || activeDuration > 120);
                        aiLog("[smart_ai] cta-ferry-drop: player=%d tick=%u ferried %d straggler(s) -> (%d,%d) for CTA (%d,%d) "
                              "ownNear=%d/%d walkDist=%d ech=%d%s%s [e20b-fast-ferry]",
                              (int) myTagF, tick, ferried, stageFX, stageFY, ctaX, ctaY,
                              ownNear, liveArmyFerry, stageWalkDist, isEchelon1 ? 1 : 2,
                              tactics->fairCtaIsDefense ? " [def-ferry]" : "",
                              isDeepFrontier ? " [deep-frontier-ferry]" : "");
                    }
                }
            }
        }
    }

    if (ownNear > 0 && visibleEnemiesNear == 0 && !hasHostileDoorNearCta) {
        if (tactics) {
            int clearWait = (ownNear >= 6) ? 60 : 80;
            if (tactics->fairCtaNoEnemySinceTick < 0) {
                tactics->fairCtaNoEnemySinceTick = (int) tick;
            } else if ((int) tick - tactics->fairCtaNoEnemySinceTick >= clearWait) {
                // v14.1 (Rolling Raid CTA): instead of canceling an offensive push and letting
                // the army scatter (or spamming the same cleared tile), roll the CTA flag forward
                // toward: (1) deeper EnemyContactMemory, (2) any fairly-visible/explored hostile
                // tile deeper than current CTA, or (3) +8 forward along the open corridor away from Heart.
                bool rolledForward = false;
                // v28.0 Phase F6: Dominant Rush CTA — when holding clear superiority (>=1.4x enemy power or
                // >=12 fighters vs <1500 obsPower), keep rolling the flag continuously along REAL walkable corridors
                // (never removing/flickering the flag on area-cleared!) straight down the fleeing-enemy trail to Heart!
                const PlayerTactics::BeliefBlackboard &rbb = refreshBeliefBlackboard(cp, *tactics);
                // v31.0 Wave E13-3 + E13b-5 (Target-Scoped dominantRush without Zero-Intel Bias):
                // Measure against our ACTUAL attack target ONLY when observedPower > 0 (never treat an unscouted
                // observedPower == 0 neighbor as weak 0 -> blind 5%-mana rush into an unseen army!).
                int targetObsPwr = 0;
                if (tactics->fairCtaTargetEnemyIdx >= 0 && tactics->fairCtaTargetEnemyIdx < 16
                    && tactics->enemyMemory[tactics->fairCtaTargetEnemyIdx].seen
                    && tactics->enemyMemory[tactics->fairCtaTargetEnemyIdx].observedPower > 0) {
                    targetObsPwr = tactics->enemyMemory[tactics->fairCtaTargetEnemyIdx].observedPower;
                } else {
                    for (int rei = 0; rei < 16; ++rei) {
                        if (tactics->enemyMemory[rei].seen) {
                            targetObsPwr = std::max(targetObsPwr, tactics->enemyMemory[rei].observedPower);
                        }
                    }
                }
                bool dominantRush = (!tactics->fairCtaIsDefense && !tactics->situation.heartInDanger
                                     && ownNear >= 5 && tactics->situation.avgHpPct >= 58
                                     && (rbb.ownCombatPower * 10 >= std::max(300, targetObsPwr) * 14
                                         || (ownNear >= 12 && targetObsPwr < 1500)));
                int maxRollingSteps = dominantRush ? 40 : ((ownNear >= 10 && tactics->situation.avgHpPct >= 65) ? 24 : 16);
                int maxRollLosses = dominantRush ? 8 : 5;
                int minRollManaPct = dominantRush ? 5 : 10;
                // v29.0 A16-104: Dominant healthy fist (ownNear>=8, avgHp>=65%, localRatio>=150%) is NEVER frozen
                // from rolling forward by stale cumulative losses from earlier clashes!
                bool dominantRollBypass = (dominantRush && ownNear >= 8 && ctaLocalAvgHp >= 65 && localRatioPct >= 150);
                if (smartRollingCta() && !tactics->fairCtaIsDefense
                    && !tactics->situation.heartInDanger
                    && ownNear >= 3
                    && (int) tactics->rollingCtaAdvances < maxRollingSteps
                    && tactics->situation.avgHpPct >= (dominantRush ? 55 : 62)
                    && (dominantRollBypass || (tactics->totalArmyLosses - tactics->fairCtaStartLosses) < maxRollLosses)
                    && cp->cplayer->maxMana > 0
                    && (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) >= minRollManaPct) {
                    int mapW = (int) cp->world->cmap.width;
                    int mapH = (int) cp->world->cmap.height;
                    dk2::Pos2us *ownHeart = cp->cplayer->getDungeonHeartPosition();
                    int ctaHeartDistSq = ownHeart
                        ? ((ctaX - (int) ownHeart->x) * (ctaX - (int) ownHeart->x)
                           + (ctaY - (int) ownHeart->y) * (ctaY - (int) ownHeart->y))
                        : 0;
                    int visW = 0, visH = 0;
                    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);

                    int goalX = -1, goalY = -1;
                    const char *goalSrc = "memory";
                    uint32_t bestAge = UINT32_MAX;
                    bool haveHeartGoal = false;
                    // v28.0 Phase F9 (#43) + v29.0 A16-100: Roll CTA onto nearest OPEN-REACHABLE wide-ring enemy
                    // (NEVER chase enemies sitting behind a solid ReinforcedWall in endless corridor loops!).
                    if (wideReachX > 2 && wideReachY > 2) {
                        goalX = wideReachX;
                        goalY = wideReachY;
                        goalSrc = "wide-contact";
                        bestAge = 0u;
                    }
                    // Audit Fix (2.6) + v29.0 Stage 0 (#19): Pick NEAREST discovered enemy Heart in 3P/4P
                    // (check goalX < 0 ONCE before the loop so all 16 enemy slots are compared cleanly!).
                    int bestHeartDSq = INT32_MAX;
                    int bestRetreatDSq = INT32_MAX;
                    if (goalX < 0)
                    for (int ei = 0; ei < 16; ++ei) {
                        const auto &mem = tactics->enemyMemory[ei];
                        if (!mem.seen) continue;
                        uint32_t age = (tick >= mem.lastContactTick) ? (tick - mem.lastContactTick) : 0u;
                        int tx = mem.hasDiscoveredHeart ? (int) mem.discoveredHeartX
                                 : (mem.hasDiscoveredRoom ? (int) mem.discoveredRoomX : (int) mem.lastContactX);
                        int ty = mem.hasDiscoveredHeart ? (int) mem.discoveredHeartY
                                 : (mem.hasDiscoveredRoom ? (int) mem.discoveredRoomY : (int) mem.lastContactY);
                        int dSq = (tx - ctaX) * (tx - ctaX) + (ty - ctaY) * (ty - ctaY);
                        int memHeartDistSq = ownHeart
                            ? ((tx - (int) ownHeart->x) * (tx - (int) ownHeart->x)
                               + (ty - (int) ownHeart->y) * (ty - (int) ownHeart->y))
                            : dSq;
                        if (dSq < 4 * 4) continue;
                        if (mem.hasDiscoveredHeart) {
                            if (ownHeart && memHeartDistSq < ctaHeartDistSq + 9 && dSq > 24 * 24) continue;
                            if (!haveHeartGoal || dSq < bestHeartDSq) {
                                haveHeartGoal = true;
                                bestHeartDSq = dSq;
                                bestAge = 0u;
                                uint16_t ambRX = 0, ambRY = 0;
                                int ambSlR = 0, ambBfsLR = 0, ambBfsHR = 0, ambEnHpR = 100;
                                if (tryFindFairLairAmbushTarget(cp, *tactics, visGrid, visW, visH, tick,
                                                                ctaX, ctaY, tx, ty,
                                                                ambRX, ambRY, ambSlR, ambBfsLR, ambBfsHR, ambEnHpR)) {
                                    goalX = (int) ambRX;
                                    goalY = (int) ambRY;
                                    goalSrc = "lair-ambush";
                                } else {
                                    goalX = tx;
                                    goalY = ty;
                                    goalSrc = "enemy-heart";
                                }
                            }
                        } else if (!haveHeartGoal) {
                            // v28.0 Phase F6 + F8 (#24): Follow NEAREST fresh fleeing-enemy trail strictly farther
                            // from our own Heart than current CTA (never pull CTA backward or overwrite in 4P!).
                            if (mem.lastRetreatTick > 0u && tick >= mem.lastRetreatTick
                                && (tick - mem.lastRetreatTick) <= 900u
                                && mem.lastRetreatX > 2 && mem.lastRetreatY > 2) {
                                int rtx = (int) mem.lastRetreatX, rty = (int) mem.lastRetreatY;
                                int rdSq = (rtx - ctaX) * (rtx - ctaX) + (rty - ctaY) * (rty - ctaY);
                                int retHeartDistSq = ownHeart
                                    ? ((rtx - (int) ownHeart->x) * (rtx - (int) ownHeart->x)
                                       + (rty - (int) ownHeart->y) * (rty - (int) ownHeart->y))
                                    : rdSq;
                                if (rdSq >= 4 * 4 && (!ownHeart || retHeartDistSq >= ctaHeartDistSq + 9)
                                    && rdSq < bestRetreatDSq) {
                                    bestRetreatDSq = rdSq;
                                    bestAge = 1u;
                                    goalX = rtx;
                                    goalY = rty;
                                    goalSrc = "flee-trail";
                                    continue;
                                }
                            }
                            if (bestRetreatDSq < INT32_MAX) continue;
                            if (ownHeart && memHeartDistSq < ctaHeartDistSq + 9) continue;
                            if (age < bestAge) {
                                bestAge = age;
                                goalX = tx;
                                goalY = ty;
                                goalSrc = "memory";
                            }
                        }
                    }

                    // Tier 2: Scan fairly-visible / explored hostile tiles deeper than current CTA
                    if (goalX < 0 && mapW > 6 && mapH > 6) {
                        int bestHostileScore = INT32_MIN;
                        uint16_t myTag = cp->cplayer->f0_tagId;
                        for (int y = 2; y < mapH - 2; y += 2) {
                            for (int x = 2; x < mapW - 2; x += 2) {
                                if (!isGridCellVisible(visGrid, visW, visH, x, y)
                                    && !isTileExplored(*tactics, x, y)) {
                                    continue;
                                }
                                dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                                if (!me) continue;
                                uint16_t owner = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                                if (owner == 0 || owner == myTag || owner == dk2::g_neutralPlayerId
                                    || owner == dk2::g_goodPlayerId) {
                                    continue;
                                }
                                if (owner >= 4096u || !dk2::sceneObjectsPresent[owner]
                                    || cp->cplayer->fun_4BF390(owner) == 0) {
                                    continue;
                                }
                                // v29.0 A16-86: Never pick a CombatPit tile as rolling-cta goal (unwalkable pit!).
                                if (isTileInCombatPitRoom(cp->world, x, y)) continue;
                                int dCtaSq = (x - ctaX) * (x - ctaX) + (y - ctaY) * (y - ctaY);
                                if (dCtaSq < 4 * 4) continue;
                                int dHeartSq = ownHeart
                                    ? ((x - (int) ownHeart->x) * (x - (int) ownHeart->x)
                                       + (y - (int) ownHeart->y) * (y - (int) ownHeart->y))
                                    : dCtaSq;
                                bool isRoom = ((me->_roomIdFFF & 0x0FFFu) != 0);
                                int sc = (isRoom ? 600 : 250) + (dHeartSq > ctaHeartDistSq ? 200 : 0) - dCtaSq;
                                if (sc > bestHostileScore) {
                                    bestHostileScore = sc;
                                    goalX = x;
                                    goalY = y;
                                    goalSrc = isRoom ? "explored-enemy-room" : "explored-enemy-tile";
                                }
                            }
                        }
                    }

                    // Tier 3 (v25.0b #3 + v30.0 Wave E18-2): O(1) CachedWalkField corridor-turn push (0 std::deque!)
                    if (goalX < 0 && ownHeart && ownNear >= 5 && tactics->situation.avgHpPct >= 72
                        && ctaHeartDistSq >= 10 * 10 && mapW > 6 && mapH > 6 && ctaMonitorWf) {
                        const int kRad = 10;
                        int bestCorridorScore = INT32_MIN;
                        for (int dy = -kRad; dy <= kRad; ++dy) {
                            for (int dx = -kRad; dx <= kRad; ++dx) {
                                int tx = ctaX + dx, ty = ctaY + dy;
                                if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) continue;
                                uint8_t wd = ctaMonitorWf->sample(tx, ty);
                                if (wd < 5u || wd > (uint8_t) kRad) continue;
                                int dHeartSq = (tx - (int) ownHeart->x) * (tx - (int) ownHeart->x)
                                               + (ty - (int) ownHeart->y) * (ty - (int) ownHeart->y);
                                if (dHeartSq > ctaHeartDistSq + 9
                                    && !isCtaTargetBlocked(*tactics, (uint16_t) tx, (uint16_t) ty, tick)) {
                                    int lateralTie = (tactics->gambitInitialized
                                                      && tactics->activeGambit == PlayerTactics::GambitKind::FlankVectorShift)
                                                     ? ((tx - ty) & 3) * 4 : 0;
                                    int sc = dHeartSq + (int) wd * 12 + lateralTie;
                                    if (sc > bestCorridorScore) {
                                        bestCorridorScore = sc;
                                        goalX = tx;
                                        goalY = ty;
                                        goalSrc = "corridor-bfs-turn";
                                    }
                                }
                            }
                        }
                    }

                    if (goalX > 2 && goalY > 2) {
                        // v28.0 Phase F5 + v30.0 Wave E18-2: Reverse-BFS gradient descent along ensureCtaWalkField(goalX, goalY)
                        // (R=64, TTL=25t, 0 std::deque!) — naturally bends around U-corridors, lava pits & pillars!
                        int rollStride = (haveHeartGoal && ownNear >= 8) ? 12
                                         : ((ownNear >= 10 && tactics->situation.avgHpPct >= 65) ? 10 : 8);
                        // v28.0 Phase F9 (#43): 6-step anti-orbit history + 2-step goal-progress tracking
                        int curDistToGoal = std::abs(ctaX - goalX) + std::abs(ctaY - goalY);
                        if ((tactics->rollingGoalX == 0 && tactics->rollingGoalY == 0)
                            || std::max(std::abs(goalX - (int) tactics->rollingGoalX),
                                        std::abs(goalY - (int) tactics->rollingGoalY)) > 8) {
                            tactics->rollingGoalX = (uint16_t) goalX;
                            tactics->rollingGoalY = (uint16_t) goalY;
                            tactics->bestRollingDistToGoal = curDistToGoal;
                            tactics->rollingNoProgressSteps = 0;
                        }
                        auto isRecentlyRolledTile = [&](int rx, int ry) -> bool {
                            if ((tactics->lastRollingCtaX || tactics->lastRollingCtaY)
                                && std::max(std::abs(rx - (int) tactics->lastRollingCtaX),
                                            std::abs(ry - (int) tactics->lastRollingCtaY)) <= 4) {
                                return true;
                            }
                            int cntR = std::min<int>(6, (int) tactics->recentRollingCtaCount);
                            for (int ri = 0; ri < cntR; ++ri) {
                                if (std::max(std::abs(rx - (int) tactics->recentRollingCtaX[ri]),
                                             std::abs(ry - (int) tactics->recentRollingCtaY[ri])) <= 3) {
                                    return true;
                                }
                            }
                            return false;
                        };
                        bool orbitStalled = (tactics->rollingCtaAdvances >= 2u && tactics->rollingNoProgressSteps >= 2u);
                        int nextX = -1, nextY = -1;
                        bool usedBfsGradRoll = false;
                        if (!orbitStalled && mapW > 6 && mapH > 6) {
                            const PlayerTactics::CachedWalkField *goalWf = ensureCtaWalkField(
                                cp, *tactics, visGrid, visW, visH, goalX, goalY);
                            uint8_t curGoalWd = goalWf ? goalWf->sample(ctaX, ctaY)
                                                       : PlayerTactics::CachedWalkField::kInf;
                            // 1) Direct Heart snap if Reverse-BFS confirms open path <= 12 steps!
                            if (haveHeartGoal && curGoalWd <= 12u
                                && !isRecentlyRolledTile(goalX, goalY)
                                && !isTileInCombatPitRoom(cp->world, goalX, goalY)
                                && !isCtaTargetBlocked(*tactics, (uint16_t) goalX, (uint16_t) goalY, tick)
                                && isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) goalX, (uint16_t) goalY)) {
                                nextX = goalX;
                                nextY = goalY;
                                usedBfsGradRoll = true;
                            }
                            // 2) Reverse-BFS gradient descent in reachable corridor window around (ctaX, ctaY)!
                            if (nextX < 0 && goalWf && curGoalWd < PlayerTactics::CachedWalkField::kInf) {
                                int scanW = std::min(16, rollStride + 4);
                                uint8_t bestGoalWd = curGoalWd;
                                int bestStepPen = INT32_MAX;
                                for (int dy = -scanW; dy <= scanW; ++dy) {
                                    for (int dx = -scanW; dx <= scanW; ++dx) {
                                        int px = ctaX + dx, py = ctaY + dy;
                                        if (px < 2 || py < 2 || px >= mapW - 2 || py >= mapH - 2) continue;
                                        uint8_t wdFromCta = ctaMonitorWf ? ctaMonitorWf->sample(px, py)
                                                                         : PlayerTactics::CachedWalkField::kInf;
                                        if (wdFromCta < 4u || wdFromCta > (uint8_t) scanW) continue;
                                        uint8_t wdToGoal = goalWf->sample(px, py);
                                        if (wdToGoal >= curGoalWd) continue;
                                        if (isRecentlyRolledTile(px, py)) continue;
                                        if (isTileInCombatPitRoom(cp->world, px, py)) continue;
                                        if (isCtaTargetBlocked(*tactics, (uint16_t) px, (uint16_t) py, tick)) continue;
                                        if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) px, (uint16_t) py)) continue;
                                        int stepPen = std::abs((int) wdFromCta - rollStride);
                                        if (wdToGoal < bestGoalWd || (wdToGoal == bestGoalWd && stepPen < bestStepPen)) {
                                            bestGoalWd = wdToGoal;
                                            bestStepPen = stepPen;
                                            nextX = px;
                                            nextY = py;
                                            usedBfsGradRoll = true;
                                        }
                                    }
                                }
                            }
                            // 3) Fallback when goal is beyond 76 corridor steps or still behind fog/door:
                            //    walk along ctaMonitorWf (R=16, 0 std::deque!) strictly REDUCING distance to goal
                            //    (prevents backwards/sideways wander into dead-end pockets like SK_CivilWar (36,53)->(34,55)!)
                            if (nextX < 0 && ctaMonitorWf) {
                                constexpr int kR = 16;
                                int bestScoreB = curDistToGoal - 2;  // MUST make >= 2 tiles progress toward goal!
                                for (int dy = -kR; dy <= kR; ++dy) {
                                    for (int dx = -kR; dx <= kR; ++dx) {
                                        int px = ctaX + dx, py = ctaY + dy;
                                        if (px < 2 || py < 2 || px >= mapW - 2 || py >= mapH - 2) continue;
                                        uint8_t wdFromCta = ctaMonitorWf->sample(px, py);
                                        if (wdFromCta < 4u || wdFromCta > (uint8_t) kR) continue;
                                        if (isRecentlyRolledTile(px, py)) continue;
                                        if (isTileInCombatPitRoom(cp->world, px, py)) continue;
                                        if (isCtaTargetBlocked(*tactics, (uint16_t) px, (uint16_t) py, tick)) continue;
                                        if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) px, (uint16_t) py)) continue;
                                        int dGoal = std::abs(px - goalX) + std::abs(py - goalY);
                                        if (dGoal > bestScoreB) continue;
                                        int newHeartDistSq = ownHeart
                                            ? ((px - (int) ownHeart->x) * (px - (int) ownHeart->x)
                                               + (py - (int) ownHeart->y) * (py - (int) ownHeart->y))
                                            : ctaHeartDistSq;
                                        if (dGoal > curDistToGoal + 2 && ownHeart && newHeartDistSq + 9 < ctaHeartDistSq) {
                                            continue;
                                        }
                                        bestScoreB = dGoal - 1;
                                        nextX = px;
                                        nextY = py;
                                    }
                                }
                            }
                        }
                        if (nextX >= 0 && nextY >= 0) {
                            dk2::Vec3i nextPos = {(nextX << 12) + 2048, (nextY << 12) + 2048, 0};
                            if (cp->cplayer->fun_4BBD30(kSpellCallToArms, &nextPos, nullptr)) {
                                invalidateTickCaches(cp);
                                tactics->lastRollingCtaX = (uint16_t) ctaX;
                                tactics->lastRollingCtaY = (uint16_t) ctaY;
                                int rSlot = (int) (tactics->recentRollingCtaNext % 6u);
                                tactics->recentRollingCtaX[rSlot] = (uint16_t) ctaX;
                                tactics->recentRollingCtaY[rSlot] = (uint16_t) ctaY;
                                tactics->recentRollingCtaNext = (uint8_t) ((tactics->recentRollingCtaNext + 1u) % 6u);
                                if (tactics->recentRollingCtaCount < 6u) ++tactics->recentRollingCtaCount;
                                int nextDistToGoal = std::abs(nextX - goalX) + std::abs(nextY - goalY);
                                if (nextDistToGoal + 3 <= tactics->bestRollingDistToGoal) {
                                    tactics->bestRollingDistToGoal = nextDistToGoal;
                                    tactics->rollingNoProgressSteps = 0;
                                } else if (tactics->rollingNoProgressSteps < 10u) {
                                    ++tactics->rollingNoProgressSteps;
                                }
                                cp->callToArmsPos = nextPos;
                                cp->callToArmsCounter = (int) cp->removeCallToArmsAfter;
                                tactics->fairCtaNoEnemySinceTick = -1;
                                tactics->dominantRushStuckSinceTick = -1;
                                tactics->fairCtaStartTick = (int) tick;
                                if (std::max(std::abs(nextX - ctaX), std::abs(nextY - ctaY)) > 6) {
                                    tactics->ctaPeakEnemyEhp = 0;
                                    tactics->ctaPeakEnemyEhpTick = 0u;
                                }
                                // v29.0 A16-104: Reset per-step loss baseline on each successful rolling advance!
                                tactics->fairCtaStartLosses = tactics->totalArmyLosses;
                                ++tactics->rollingCtaAdvances;
                                rolledForward = true;
                                aiLog("[smart_ai] rolling-cta: player=%d tick=%u advanced (%d,%d) -> (%d,%d) goal=(%d,%d %s) ownNear=%d step=%u%s",
                                      (int) cp->cplayer->f0_tagId, tick, ctaX, ctaY, nextX, nextY,
                                      goalX, goalY, goalSrc, ownNear, (unsigned) tactics->rollingCtaAdvances,
                                      usedBfsGradRoll ? " [e18-cta-bfs-step]" : "");
                            }
                        }
                    }
                }
                if (!rolledForward) {
                    // v28.0 Phase F9 (#43) + v30.0 E2-3 (S5-03): Require wideEnemyReachable (NOT raw visibleEnemiesWide!)
                    // so unreachable enemies behind solid rock/water never freeze 30+ units on empty CTA for 1,800t!
                    if ((wideEnemyReachable || ownFightingNear > 0) && totalActiveCtaTicks < 1500
                        && cp->cplayer->mana >= minExtendMana) {
                        cp->callToArmsCounter = std::max<int>((int) cp->callToArmsCounter, 120);
                        tactics->fairCtaNoEnemySinceTick = (int) tick;
                    } else if (dominantRush && ownNear >= 6 && totalActiveCtaTicks < 1800
                        && cp->cplayer->mana >= minExtendMana) {
                        if (tactics->dominantRushStuckSinceTick < 0) {
                            tactics->dominantRushStuckSinceTick = (int) tick;
                        }
                        if ((int) tick - tactics->dominantRushStuckSinceTick <= 240) {
                            cp->callToArmsCounter = std::max<int>((int) cp->callToArmsCounter, 180);
                            tactics->fairCtaNoEnemySinceTick = (int) tick;
                        } else {
                            cancelReason = "area-cleared";
                        }
                    } else if (tactics && !tactics->fairCtaIsDefense
                        && tactics->ctaPeakEnemiesCount >= 5u
                        && tick >= tactics->ctaPeakEnemiesTick
                        && (tick - tactics->ctaPeakEnemiesTick) <= 160u
                        && (tactics->situation.killsTotal - tactics->ctaPeakKillsSnapshot) <= 1
                        && ownNear >= 4 && totalActiveCtaTicks < 1600
                        && cp->cplayer->mana >= minExtendMana) {
                        // v29.0 A16-78 (Vanished-Army Ambush Guard): Enemy picked up >=5 fighters into hand!
                        // Hold CTA tight instead of dispersing on false area-cleared into a hand-drop backstab!
                        cp->callToArmsCounter = std::max<int>((int) cp->callToArmsCounter, 120);
                        tactics->fairCtaNoEnemySinceTick = (int) tick;
                        aiLog("[smart_ai] anti-kite: vanished-army-hold player=%d tick=%u peakEn=%u killsD=%d ownNear=%d at (%d,%d)",
                              (int) cp->cplayer->f0_tagId, tick, (unsigned) tactics->ctaPeakEnemiesCount,
                              tactics->situation.killsTotal - tactics->ctaPeakKillsSnapshot, ownNear, ctaX, ctaY);
                    } else {
                        cancelReason = "area-cleared";
                    }
                }
            }
        }
    } else if (tactics && (visibleEnemiesNear >= 2 || tactics->situation.fightingCount > 0 || hasHostileDoorNearCta)) {
        // v25.0 + v26.0 (#1) + v29.0 A16-78: Track peak visible enemy stack at CTA for Vanished-Army Ambush Guard!
        if (visibleEnemiesNear >= 5
            && ((uint16_t) visibleEnemiesNear >= tactics->ctaPeakEnemiesCount
                || tick >= tactics->ctaPeakEnemiesTick + 80u)) {
            tactics->ctaPeakEnemiesCount = (uint16_t) std::min(65535, visibleEnemiesNear);
            tactics->ctaPeakEnemiesTick = tick;
            tactics->ctaPeakKillsSnapshot = tactics->situation.killsTotal;
        }
        tactics->fairCtaNoEnemySinceTick = -1;
        tactics->dominantRushStuckSinceTick = -1;
        tactics->fairCtaSawCombat = true;
    } else if (tactics && visibleEnemiesNear >= 1) {
        tactics->dominantRushStuckSinceTick = -1;
        tactics->fairCtaSawCombat = true;
    }

    // v16.0 Phase 1: Distance-adaptive CTA march grace so far-away enemy bases (50+ tiles away)
    // are never cancelled as force-depleted & blacklisted while our army is still marching!
    int ctaDistFromHeart = 20;
    if (dk2::Pos2us *ctaHeart = cp->cplayer->getDungeonHeartPosition()) {
        ctaDistFromHeart = std::max(std::abs(ctaX - (int) ctaHeart->x), std::abs(ctaY - (int) ctaHeart->y));
    }
    int forceDepletedGrace = (tactics && tactics->fairCtaIsDefense)
                             ? 160
                             : std::clamp(ctaDistFromHeart * 9, 240, 660);
    int stalledNoContactGrace = (tactics && tactics->fairCtaIsDefense)
                                ? 240
                                : std::max(340, forceDepletedGrace + 80);
    // v25.0b (#2) + v26.0 Wave 4E (#35): Scale force-depleted threshold to actual living army
    // (living * 45 / 100, accounting for protected researchers/crafters — kills 35x 160t defensive CTA metronome!).
    int livingArmyCta = countLivingCombatCreatures(cp);
    int effMinForce = std::min((int) cp->removeCallToArmsOwnCreatures,
                               std::max(2, livingArmyCta * 45 / 100));
    // v29.0 A16-88: Winning local EHP balance (>=115% or Heart Finisher >=3v<=3) is NEVER force-depleted!
    bool winningForce = (ownNear >= 5 && ownNear >= visibleEnemiesNear)
                        || (ownNear >= 3 && (localRatioPctLive >= 115
                                             || (enemyHeartVisibleReachable && ownNear >= visibleEnemiesNear
                                                 && ctaLocalAvgHp >= 40)));
    if (!cancelReason && activeDuration >= forceDepletedGrace
        && ownNear < effMinForce && !winningForce) {
        cancelReason = "force-depleted";
        if (tactics && !tactics->fairCtaIsDefense && tactics->observedEnemyFortCount >= 3
            && (tactics->totalArmyLosses - tactics->fairCtaStartLosses) >= 2) {
            recordKillzoneFailure(*tactics, ctaX, ctaY, tick);
        }
    }
    if (!cancelReason && smartOperationalPlanner()) {
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        bool ctaNearHeart = false;
        if (heart) {
            int ctaHeartDx = ctaX - (int) heart->x;
            int ctaHeartDy = ctaY - (int) heart->y;
            ctaNearHeart = (ctaHeartDx * ctaHeartDx + ctaHeartDy * ctaHeartDy <= 14 * 14);
            // v23.4 + v29.0 A16-77 (Proportional Threat Gate):
            // Never let 1-2 cheap Split-Front harassers near a 100%-HP Heart abort a winning >=6-fighter offensive CTA!
            if (!ctaNearHeart) {
                bool rawHeartThreat = false;
                for (int ti = 0; ti < 3; ++ti) {
                    if (cp->respondToAttack[ti]._threatLevel > 0) {
                        int dx = (int) cp->respondToAttack[ti].x - (int) heart->x;
                        int dy = (int) cp->respondToAttack[ti].y - (int) heart->y;
                        if (dx * dx + dy * dy <= 14 * 14) {
                            rawHeartThreat = true;
                            break;
                        }
                    }
                }
                if (rawHeartThreat) {
                    bool proportionalAbort = true;
                    if (tactics) {
                        // v30.0 Wave E16-P0-1 + P0-3: ALWAYS validate rawHeartThreat against live fair visGrid &
                        // real Heart Crystal HP BEFORE firing heart-in-danger (kills dur=0t phantom aborts!).
                        int visWH = 0, visHH = 0;
                        const std::vector<uint8_t> &visH = getFairVisibilityGrid(cp, *tactics, 3, 5, visWH, visHH);
                        int visEnHeart = countFairEnemyCombatNearTile(cp, visH, visWH, visHH,
                                                                      (int) heart->x, (int) heart->y, 14);
                        int heartHpPctNow = computeOwnHeartHpPercent(cp, *tactics);
                        if (visEnHeart == 0 && heartHpPctNow >= 98) {
                            proportionalAbort = false;
                        } else if (!tactics->fairCtaIsDefense && ownNear >= 6) {
                            int ownHomeDef = countOwnCombatNearTile(cp, (int) heart->x, (int) heart->y, 14);
                            if (visEnHeart < 3 && heartHpPctNow >= 95 && visEnHeart <= ownHomeDef) {
                                proportionalAbort = false;
                            }
                        }
                    }
                    if (proportionalAbort) {
                        cancelReason = "heart-in-danger";
                    }
                }
            }
        }
        // v23.4 + v29.0 A4-3 + v31.0 Wave E13-3 + E13b-5 (Asymmetric Proportional heavy-losses):
        // Abort losing pushes strictly at 3 losses (zero extra feed when dKills < dLoss!); scale lossLimit to
        // max(3, ownNear/4) when trading at least even (dKills >= dLoss) & never abort a 2:1+ slaughter!
        if (!cancelReason && !ctaNearHeart && tactics && activeDuration >= 40
            && ownNear <= std::max(4, visibleEnemiesNear)) {
            int deltaLossesHL = tactics->totalArmyLosses - tactics->fairCtaStartLosses;
            int dKillsThisCtaHL = tactics->situation.killsTotal - tactics->fairCtaStartKills;
            int lossLimit = (dKillsThisCtaHL >= deltaLossesHL) ? std::max(3, ownNear / 4) : 3;
            bool winningTradeHL = (dKillsThisCtaHL >= deltaLossesHL * 2 && ownNear >= 6 && ctaLocalAvgHp >= 50);
            if (deltaLossesHL >= lossLimit && !winningTradeHL) {
                cancelReason = "heavy-losses";
                if (!tactics->fairCtaIsDefense && tactics->observedEnemyFortCount >= 3) {
                    recordKillzoneFailure(*tactics, ctaX, ctaY, tick);
                }
            }
        }
        // v29.0 A6-14 (W2) + A16-88 (Unified Local EHP Ratio Hold vs Tactical Retreat):
        // Never disengage during a winning Heart Finisher (heartFinisherHold), even on low mana;
        // outside Heart Finisher, disengage on real tactical defeat (EHP outgunned <65%, battered <45% + dry mana <10k,
        // collapse <38% HP, outnumberedFeed, or choke-meatgrinder-exit) — NOT blind timer or healthy low-mana!
        bool enemyHeartNearCta = enemyHeartVisibleReachable;
        if (!enemyHeartNearCta && tactics) {
            for (int ei = 0; ei < 16; ++ei) {
                const auto &em = tactics->enemyMemory[ei];
                if (!em.seen || !em.hasDiscoveredHeart) continue;
                if (std::max(std::abs(ctaX - (int) em.discoveredHeartX),
                             std::abs(ctaY - (int) em.discoveredHeartY)) <= 10) {
                    enemyHeartNearCta = true;
                    break;
                }
            }
        }
        if (!cancelReason && tactics && !tactics->fairCtaIsDefense && !ctaNearHeart
            && !heartFinisherHold && activeDuration >= 60
            && visibleEnemiesNear >= 2) {
            bool outnumberedFeed = (ownNear <= 2 && visibleEnemiesNear >= 6);
            bool sightDangerAbort = (!enemyHeartNearCta && !tactics->situation.heartInDanger
                                     && isPointInSightDanger(*tactics, ctaX, ctaY, tick)
                                     && ownNear < visibleEnemiesNear && localRatioPct < 75);
            // v29.0 A16-88c (Closed Feedback Loop calibration): NEVER bail out of a healthy 17v18 decisive clash
            // at 79% HP! Require activeDuration>=100 (wave arrived), real EHP deficit (<55%), AND real HP attrition (<58%)!
            bool ehpOutgunned = (activeDuration >= 100 && visibleEnemiesNear >= 3 && effectiveEnemyEhp > 0
                                 && localRatioPct < 55 && ctaLocalAvgHp < 58);
            bool batteredDryMana = (localHpCnt >= 3 && ctaLocalAvgHp < 45
                                    && cp->cplayer->mana < 10000 && localRatioPct < 115);
            bool batteredCollapse = (localHpCnt >= 3 && ctaLocalAvgHp < 38 && localRatioPct < 105);
            bool batteredPush = (ehpOutgunned || batteredDryMana || batteredCollapse || sightDangerAbort);
            // v29.0 A16-79 (Early Choke-Meatgrinder Step-Back): Don't feed 3 elite deaths into a 1-tile door/choke
            // facing >=4 enemy ranged casters! Exit early at avgHp < 65% with 0 kills & trigger Killzone flank/Tremor!
            bool chokeMeatgrinderExit = false;
            if (!outnumberedFeed && !batteredPush && !enemyHeartNearCta && !hasHostileDoorNearCta
                && localHpCnt >= 3 && ctaLocalAvgHp < 65
                && (tactics->situation.killsTotal - tactics->fairCtaStartKills) == 0
                && visibleEnemiesNear >= 4) {
                int openAdjCta = 0;
                static const int kC4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (int d = 0; d < 4; ++d) {
                    int nx = ctaX + kC4[d][0], ny = ctaY + kC4[d][1];
                    if (cp->world->v_testCoordsInBounds_509090((uint32_t) nx, (uint32_t) ny)) {
                        dk2::MyMapElement *cme = cp->world->v_getMapElem(nx, ny);
                        if (cme && isTerrainWalkableFloor(cp->world->v_f70_508DD0_getTerrainDataObj(cme->arr6DA4A8_idx))) {
                            ++openAdjCta;
                        }
                    }
                }
                if (openAdjCta <= 2) {
                    int visWC = 0, visHC = 0;
                    const std::vector<uint8_t> &visC = getFairVisibilityGrid(cp, *tactics, 3, 5, visWC, visHC);
                    int enRangedCta = countFairEnemyRangedNearTile(cp, visC, visWC, visHC, ctaX, ctaY, range + 3);
                    if (enRangedCta >= 4) {
                        chokeMeatgrinderExit = true;
                        recordKillzoneFailure(*tactics, ctaX, ctaY, tick);
                    }
                }
            }
            if (chokeMeatgrinderExit) {
                cancelReason = "choke-meatgrinder-exit";
                tactics->elasticLowHpSinceTick = 0u;
            } else if (outnumberedFeed || batteredPush) {
                if (tactics->elasticLowHpSinceTick == 0u || tick < tactics->elasticLowHpSinceTick) {
                    tactics->elasticLowHpSinceTick = tick;
                }
                if (outnumberedFeed || (tick - tactics->elasticLowHpSinceTick) >= 30u) {
                    cancelReason = "elastic-disengage";
                    tactics->elasticLowHpSinceTick = 0u;
                }
            } else {
                tactics->elasticLowHpSinceTick = 0u;
            }
        } else if (tactics) {
            tactics->elasticLowHpSinceTick = 0u;
        }
        if (!cancelReason && tactics && !tactics->fairCtaIsDefense && !ctaNearHeart
            && !enemyHeartNearCta && !hasHostileDoorNearCta) {
            // v29.0 A6-13 + v31.0 Wave E13-1: Strictly isMultiKeeperFfa(cp) so 4P 2v2 teams never abort on ffa-mana-floor!
            if (isMultiKeeperFfa(cp) && activeDuration >= 90
                && ownNear <= visibleEnemiesNear
                && tactics->posture != PlayerTactics::StrategicPosture::SurgicalKillPush
                && tactics->posture != PlayerTactics::StrategicPosture::DesperateTimingAllIn) {
                int maxM = std::max(10000, cp->cplayer->maxMana);
                int ffaKeepFloor = std::min(12000, (int) ((int64_t) maxM * 10 / 100));
                if (cp->cplayer->mana < ffaKeepFloor) {
                    cancelReason = "ffa-mana-floor";
                }
            }
            // v29.0 A6-13 + v31.0 Wave E13-3 (Proportional Backstab-Watch):
            //  1) Hard activeDuration >= 75 guard (0 false dur=2..9t backstab-watch cancels before army departs!).
            //  2) Compare bsCount against ownHomeDef at Heart: when Heart >= 92% && bsCount <= ownHomeDef + 1 && !heartInDanger,
            //     hold offensive CTA ([mk-bsw])!
            //  3) When large committed fist (ownNear >= 14, Heart >= 90%, enemyHeartNearCta || rollingCtaAdvances >= 1),
            //     raise bsThreshold to 6 (immediate recall on real breach Heart < 90% or bsCount >= 6!).
            if (!cancelReason && activeDuration >= 75 && heart && cp->world && (tick % 15u) == 0u) {
                int mapWB = cp->world->v_getCMapWidth_508FA0();
                int mapHB = cp->world->v_getCMapHeight_508FB0();
                int backstabR = std::clamp(std::min(mapWB, mapHB) / 4, 14, 20);
                if (ctaDistFromHeart > backstabR + 2) {
                    int visWB = 0, visHB = 0;
                    const std::vector<uint8_t> &visB = getFairVisibilityGrid(cp, *tactics, 3, 5, visWB, visHB);
                    int bsCount = 0;
                    uint16_t bsNearX = 0, bsNearY = 0;
                    int bsBestDSq = INT32_MAX;
                    int pGuardB = 0;
                    for (uint16_t pTagB = cp->world->playerList.allocatedList; pTagB != 0 && pGuardB < 32; ++pGuardB) {
                        dk2::CPlayer *opB = (dk2::CPlayer *) getSceneObjectSafe(pTagB);
                        if (!opB) break;
                        uint16_t nextPB = opB->nextIdx;
                        if (nextPB == pTagB) pTagB = 0; else pTagB = nextPB;
                        if (opB == cp->cplayer || opB->status != 0
                            || opB->f0_tagId == dk2::g_goodPlayerId
                            || !cp->cplayer->fun_4BF390(opB->f0_tagId)) continue;
                        for (dk2::CCreature *ecB : safeOwnedCreatures(opB)) {
                            if (!isLivingCombatCreature(ecB) || isWorker(ecB) || isUnconsciousBody(ecB)
                                || ecB->f3C_health <= 0 || isEnemyHiddenOrCaptive(ecB)) continue;
                            int ex = (int) (ecB->f16_pos.x >> 12), ey = (int) (ecB->f16_pos.y >> 12);
                            if (std::max(std::abs(ex - (int) heart->x), std::abs(ey - (int) heart->y)) > backstabR) continue;
                            if (std::max(std::abs(ex - ctaX), std::abs(ey - ctaY)) <= 10) continue;
                            if (!isGridCellVisible(visB, visWB, visHB, ex, ey)) continue;
                            if (!isTileReachableByOpenGrid(cp, visB, visWB, visHB, (uint16_t) ex, (uint16_t) ey)) continue;
                            ++bsCount;
                            int dSqH = (ex - (int) heart->x) * (ex - (int) heart->x)
                                       + (ey - (int) heart->y) * (ey - (int) heart->y);
                            if (dSqH < bsBestDSq) {
                                bsBestDSq = dSqH;
                                bsNearX = (uint16_t) ex;
                                bsNearY = (uint16_t) ey;
                            }
                        }
                    }
                    // v30.0 Wave E16-P0-1: Real Dungeon Heart Crystal HP% SSOT (CObject typeId == 0x0D)!
                    int ownHeartHpPctBs = computeOwnHeartHpPercent(cp, *tactics);
                    int ownHomeDef = (bsCount >= 3)
                                     ? countOwnCombatNearTile(cp, (int) heart->x, (int) heart->y, backstabR)
                                     : 0;
                    bool homeDefsHoldBs = (bsCount >= 3 && ownHeartHpPctBs >= 92
                                           && ownHomeDef >= 2 && bsCount <= ownHomeDef
                                           && !tactics->situation.heartInDanger);
                    bool deepFinisherPush = (!tactics->situation.heartInDanger && ownHeartHpPctBs >= 85
                                             && (heartFinisherHold || tactics->rollingCtaAdvances >= 1u)
                                             && ownNear >= 6);
                    int bsThreshold = ((tactics->elimLockEnemyIdx >= 0 && tick < tactics->elimLockUntilTick) || deepFinisherPush)
                                      ? 5 : 3;
                    if (ownNear >= 14 && ownHeartHpPctBs >= 90
                        && (enemyHeartNearCta || tactics->rollingCtaAdvances >= 1u)) {
                        bsThreshold = 6;
                    }
                    if (homeDefsHoldBs) {
                        if (tactics->lastMkBswLogTick == 0u || tick < tactics->lastMkBswLogTick
                            || (tick - tactics->lastMkBswLogTick) >= 180u) {
                            tactics->lastMkBswLogTick = tick;
                            aiLog("[smart_ai] backstab-held-home-def: player=%d tick=%u bs=%d homeDef=%d ownNear=%d heart=%d%% [mk-bsw]",
                                  (int) cp->cplayer->f0_tagId, tick, bsCount, ownHomeDef, ownNear, ownHeartHpPctBs);
                        }
                    } else if (bsCount >= bsThreshold && bsNearX > 2u && bsNearY > 2u) {
                        cancelReason = "backstab-watch";
                        tactics->backstabDefenseUntilTick = tick + 180u;
                        tactics->backstabTargetX = bsNearX;
                        tactics->backstabTargetY = bsNearY;
                    } else if (bsCount >= 3 && bsCount < bsThreshold
                               && shouldLogThrottled(tactics->fairCtaLogSet, tactics->lastFairCtaLogTick, tick, 180u)) {
                        aiLog("[smart_ai] backstab-ignored-finisher: player=%d tick=%u bsCount=%d<%d ownNear=%d heartHp=%d%% roll=%u elimLock=%d",
                              (int) cp->cplayer->f0_tagId, tick, bsCount, bsThreshold, ownNear, ownHeartHpPctBs,
                              (unsigned) tactics->rollingCtaAdvances, (int) tactics->elimLockEnemyIdx);
                    }
                }
            }
        }
        if (!cancelReason && activeDuration >= stalledNoContactGrace && visibleEnemiesNear == 0
            && !wideEnemyReachable && ownFightingNear == 0 && !hasHostileDoorNearCta) {
            cancelReason = "stalled-no-contact";
        }
    }

    if (cancelReason) {
        cancelCallToArmsClean(cp);
        if (std::strcmp(cancelReason, "backstab-watch") == 0) {
            // v29.0 A11-12: Immediately clear cannotAttackCounter so backstab-defense CTA launches next tick!
            cp->cannotAttackCounter = 0;
        }
        bool wasDefense = tactics ? tactics->fairCtaIsDefense : false;
        if (tactics) {
            if (std::strcmp(cancelReason, "elastic-disengage") == 0) {
                tactics->recoveryUntilTick = std::max(tactics->recoveryUntilTick, tick + 360u);
                tactics->postCtaRedistributeUntilTick = std::max(tactics->postCtaRedistributeUntilTick, tick + 360u);
                tactics->postCtaWasElasticDisengage = true;
                if (!wasDefense && tactics->observedEnemyFortCount >= 3) {
                    recordKillzoneFailure(*tactics, ctaX, ctaY, tick);
                }
                if (cp->cannotAttackCounter < 300) cp->cannotAttackCounter = 300;
                tactics->feintActive = false;
            } else if (!wasDefense && std::strcmp(cancelReason, "area-cleared") == 0 && ctaDistFromHeart > 20) {
                // v29.0 A7-7: Reuse runPostCtaHandRedistributeImpl (no duplicate postBattleExtract!) strictly inside if (cancelReason)!
                tactics->postCtaRedistributeUntilTick = std::max(tactics->postCtaRedistributeUntilTick, tick + 360u);
                tactics->postCtaWasElasticDisengage = false;
            }
            // v29.0 A9-7 (Post-Skirmish Creeping Drop-Line): Strictly on real CTA cancel (!rolledForward, area-cleared, imps>=7)!
            if (!wasDefense && std::strcmp(cancelReason, "area-cleared") == 0
                && !tactics->situation.heartInDanger
                && (int) cp->cplayer->GetNumberOfCreaturesOfType(1u) >= 7) {
                tactics->creepClaimUntilTick = tick + 120u;
                tactics->creepClaimX = (int16_t) ctaX;
                tactics->creepClaimY = (int16_t) ctaY;
            }
            // v16.2 + v25.0b + v26.0 (#1 + Wave 4H-C #11) + v30.0 Wave E9-1:
            // Capture prevRollingAdvances, prevOriginX/Y & prevTargetEnemyIdx STRICTLY BEFORE resetFairCtaState()!
            bool sawCombatThisCta = tactics->fairCtaSawCombat;
            uint8_t prevRollingAdvances = tactics->rollingCtaAdvances;
            uint16_t prevOriginX = tactics->fairCtaOriginX;
            uint16_t prevOriginY = tactics->fairCtaOriginY;
            int prevTargetEnemyIdx = tactics->fairCtaTargetEnemyIdx;
            int dKillsCtaPre = tactics->situation.killsTotal - tactics->ctaOriginKills;
            int dLossCtaPre = tactics->totalArmyLosses - tactics->ctaOriginLosses;
            // v31.0 Wave E13b-1 (Anti-Headbutt without unfinished-target carousel):
            // Reset pushFailCount/cooldown on ANY successful offensive push; apply cooldown ONLY on >=2 consecutive
            // real failures (max 1200t, never on winning trades)!
            if (!wasDefense && prevTargetEnemyIdx >= 0 && prevTargetEnemyIdx < 16) {
                auto &emFail = tactics->enemyMemory[prevTargetEnemyIdx];
                bool successfulPush = (dKillsCtaPre >= 3 && dKillsCtaPre >= dLossCtaPre)
                                      || (std::strcmp(cancelReason, "area-cleared") == 0 && sawCombatThisCta)
                                      || prevRollingAdvances >= 1u;
                if (successfulPush) {
                    emFail.pushFailCount = 0u;
                    emFail.targetCooldownUntilTick = 0u;
                } else {
                    bool headbuttFail = (std::strcmp(cancelReason, "heavy-losses") == 0 && dKillsCtaPre < dLossCtaPre)
                                        || (std::strcmp(cancelReason, "elastic-disengage") == 0 && dKillsCtaPre <= dLossCtaPre)
                                        || (std::strcmp(cancelReason, "timer-expired") == 0 && dKillsCtaPre <= 1 && prevRollingAdvances == 0u);
                    if (headbuttFail) {
                        if (emFail.pushFailCount < 6u) ++emFail.pushFailCount;
                        if (emFail.pushFailCount >= 2u) {
                            emFail.targetCooldownUntilTick = tick + std::min<uint32_t>(1200u, 450u * (uint32_t) emFail.pushFailCount);
                        }
                    }
                }
            }
            flushCtaRallyAndSeedReturn(cp, *tactics, tick);
            resetFairCtaState(*tactics);
            bool winningAreaClear = (!wasDefense && smartRollingCta() && sawCombatThisCta
                                     && prevRollingAdvances > 0u
                                     && std::strcmp(cancelReason, "area-cleared") == 0 && ownNear >= 5);
            // v26.0 Wave 4C (#22): Also blacklist force-depleted when <=2 stragglers died with 0 combat,
            // AND blacklist empty distant defensive area-cleared (>14 tiles from Heart, !sawCombatThisCta)!
            dk2::Pos2us *endHeart = cp->cplayer->getDungeonHeartPosition();
            bool ctaFarFromHeart = !endHeart
                                   || std::max(std::abs(ctaX - (int) endHeart->x),
                                               std::abs(ctaY - (int) endHeart->y)) > 14;
            bool distantEmptyDefClear = (wasDefense && !sawCombatThisCta && ctaFarFromHeart
                                         && std::strcmp(cancelReason, "area-cleared") == 0);
            bool distantDefForceDepleted = (wasDefense && ctaFarFromHeart
                                            && std::strcmp(cancelReason, "force-depleted") == 0);
            bool emptyForceDepleted = (std::strcmp(cancelReason, "force-depleted") == 0
                                       && (ownNear == 0 || (!wasDefense && !sawCombatThisCta && ownNear <= 2)));
            // v29.0 A10-12: Short 240t anti-repeat blacklist after heavy-losses / timer-expired strictly away
            // from own Heart, enemy Heart, and active hostile doors!
            bool endEnemyHeartNear = false;
            for (int eiE = 0; eiE < 16; ++eiE) {
                const auto &emE = tactics->enemyMemory[eiE];
                if (emE.seen && emE.hasDiscoveredHeart
                    && std::max(std::abs(ctaX - (int) emE.discoveredHeartX),
                                std::abs(ctaY - (int) emE.discoveredHeartY)) <= 10) {
                    endEnemyHeartNear = true;
                    break;
                }
            }
            bool failedPushRepeatBlk = (!wasDefense && ctaFarFromHeart && !hasHostileDoorNearCta
                                        && !endEnemyHeartNear && !tactics->situation.heartInDanger
                                        && (std::strcmp(cancelReason, "heavy-losses") == 0
                                            || std::strcmp(cancelReason, "timer-expired") == 0));
            if (emptyForceDepleted
                || distantDefForceDepleted
                || failedPushRepeatBlk
                || std::strcmp(cancelReason, "stalled-no-contact") == 0
                || distantEmptyDefClear
                || (!wasDefense && smartRollingCta() && std::strcmp(cancelReason, "area-cleared") == 0)) {
                uint32_t forcedDur = winningAreaClear ? 180u
                                     : (failedPushRepeatBlk ? 240u
                                        : (distantDefForceDepleted && !emptyForceDepleted ? 480u : 0u));
                uint32_t blkTicks = recordCtaTargetBlocked(*tactics, (uint16_t) ctaX, (uint16_t) ctaY, tick,
                                                           forcedDur);
                // v30.0 Wave E9-1: Also blacklist the ORIGINAL CTA spawn tile when rolling-cta/cta-recenter
                // shifted > 5 tiles away before stalling (kills BottleneckPlusUltra / Clover / Islands repeat loops!).
                bool originAlsoBlocked = false;
                uint32_t origBlkTicks = 0u;
                bool isStalledOrEmptyEnd = (std::strcmp(cancelReason, "stalled-no-contact") == 0
                                            || emptyForceDepleted || distantEmptyDefClear);
                if (isStalledOrEmptyEnd && (prevOriginX != 0u || prevOriginY != 0u)
                    && std::max(std::abs((int) prevOriginX - ctaX), std::abs((int) prevOriginY - ctaY)) > 5) {
                    origBlkTicks = recordCtaTargetBlocked(*tactics, prevOriginX, prevOriginY, tick, forcedDur);
                    originAlsoBlocked = true;
                }
                // v30.0 Wave E9-1: On zero-contact, zero-kill stalled CTA, immediately purge phantom goodHeroesSeen
                // (instead of waiting 3,600t!) and stale enemyMemory[idx].lastContactX/Y when visibly empty!
                if (std::strcmp(cancelReason, "stalled-no-contact") == 0
                    && !sawCombatThisCta && visibleEnemiesNear == 0 && dKillsCtaPre == 0) {
                    int vwP = 0, vhP = 0;
                    const std::vector<uint8_t> &visP = getFairVisibilityGrid(cp, *tactics, 3, 5, vwP, vhP);
                    if (tactics->goodHeroesSeen && (tactics->goodHeroX != 0u || tactics->goodHeroY != 0u)) {
                        bool origNearHero = (prevOriginX != 0u || prevOriginY != 0u)
                                            && std::max(std::abs((int) prevOriginX - (int) tactics->goodHeroX),
                                                        std::abs((int) prevOriginY - (int) tactics->goodHeroY)) <= 8;
                        bool endNearHero = std::max(std::abs(ctaX - (int) tactics->goodHeroX),
                                                    std::abs(ctaY - (int) tactics->goodHeroY)) <= 8;
                        if ((origNearHero || endNearHero)
                            && countFairEnemyCombatNearTile(cp, visP, vwP, vhP,
                                                            (int) tactics->goodHeroX, (int) tactics->goodHeroY, 8) == 0) {
                            aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u purged stale goodHeroesSeen (%u,%u) "
                                  "[e9-stale-hero-purge]",
                                  (int) cp->cplayer->f0_tagId, tick,
                                  (unsigned) tactics->goodHeroX, (unsigned) tactics->goodHeroY);
                            tactics->goodHeroesSeen = false;
                            tactics->goodHeroCount = 0;
                            tactics->goodHeroPower = 0;
                            tactics->goodHeroMaxLevel = 0;
                            tactics->goodHeroX = 0u;
                            tactics->goodHeroY = 0u;
                        }
                    }
                    if (prevTargetEnemyIdx >= 0 && prevTargetEnemyIdx < 16) {
                        auto &emStale = tactics->enemyMemory[prevTargetEnemyIdx];
                        if (emStale.seen && !emStale.hasDiscoveredHeart && !emStale.hasDiscoveredRoom
                            && (emStale.lastContactX != 0u || emStale.lastContactY != 0u)) {
                            bool origNearMem = (prevOriginX != 0u || prevOriginY != 0u)
                                               && std::max(std::abs((int) prevOriginX - (int) emStale.lastContactX),
                                                           std::abs((int) prevOriginY - (int) emStale.lastContactY)) <= 8;
                            bool endNearMem = std::max(std::abs(ctaX - (int) emStale.lastContactX),
                                                       std::abs(ctaY - (int) emStale.lastContactY)) <= 8;
                            if ((origNearMem || endNearMem)
                                && countFairEnemyCombatNearTile(cp, visP, vwP, vhP,
                                                                (int) emStale.lastContactX, (int) emStale.lastContactY, 8) == 0) {
                                emStale.lastContactX = 0u;
                                emStale.lastContactY = 0u;
                            }
                        }
                    }
                }
                if (!wasDefense) {
                    if (!winningAreaClear) {
                        if (!sawCombatThisCta || ownNear == 0) {
                            clearBlockedAttackTarget(cp, *tactics);
                        } else {
                            // Won a skirmish at a dead-end tile -> keep enemy war flag, just clear this dead coord!
                            tactics->fairCtaTargetX = 0;
                            tactics->fairCtaTargetY = 0;
                        }
                    }
                    if (ownNear == 0 || !sawCombatThisCta) {
                        int digX = -1, digY = -1, fDistSq = INT32_MAX;
                        dispatchDigCorridorToward(cp, ctaX, ctaY, 6, digX, digY, fDistSq);
                    }
                    // v26.0 Wave 4H-A/C (#62 / #11): On repeated zone blacklists (>= 1200t), trigger oblique
                    // flank-dig even if a stray scout triggered sawCombatThisCta!
                    if (!winningAreaClear && blkTicks >= 1200u && endHeart && cp->world) {
                        int mapW = (int) cp->world->cmap.width;
                        int mapH = (int) cp->world->cmap.height;
                        int vx = ctaX - (int) endHeart->x;
                        int vy = ctaY - (int) endHeart->y;
                        int px = (vy >= 0) ? 1 : -1;
                        int py = (vx >= 0) ? -1 : 1;
                        int side = ((tick / 600u) & 1u) ? 1 : -1;
                        int flankX = std::clamp(ctaX + side * px * 7, 2, std::max(2, mapW - 3));
                        int flankY = std::clamp(ctaY + side * py * 7, 2, std::max(2, mapH - 3));
                        int fDigX = -1, fDigY = -1, fDSq = INT32_MAX;
                        dispatchDigCorridorToward(cp, flankX, flankY, 6, fDigX, fDigY, fDSq);
                    }
                } else {
                    tactics->fairCtaTargetX = 0;
                    tactics->fairCtaTargetY = 0;
                    tactics->fairCtaTargetEnemyIdx = -1;
                }
                if (originAlsoBlocked) {
                    aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u blacklisted %s target (%d,%d) for %u ticks "
                          "+ origin (%u,%u) for %u ticks [e9-cta-origin-blk]",
                          (int) cp->cplayer->f0_tagId, tick,
                          winningAreaClear ? "cleared-beachhead" : "unreachable/empty",
                          ctaX, ctaY, blkTicks, (unsigned) prevOriginX, (unsigned) prevOriginY, origBlkTicks);
                } else {
                    aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u blacklisted %s target (%d,%d) for %u ticks",
                          (int) cp->cplayer->f0_tagId, tick,
                          winningAreaClear ? "cleared-beachhead" : "unreachable/empty",
                          ctaX, ctaY, blkTicks);
                }
            }
        }
        int dKillsCta = tactics ? (tactics->situation.killsTotal - tactics->ctaOriginKills) : 0;
        int dLossCta = tactics ? (tactics->totalArmyLosses - tactics->ctaOriginLosses) : 0;
        int durCta = std::max(0, totalActiveCtaTicks);
        aiLog("[smart_ai] fair-call-to-arms: player=%d tick=%u removed (reason=%s own=%d visEnemies=%d) dur=%dt dKills=%d dLoss=%d",
              (int) cp->cplayer->f0_tagId, tick, cancelReason, ownNear, visibleEnemiesNear, durCta, dKillsCta, dLossCta);
        return 1;
    }
    return 0;
}

bool patch::smart_ai::smartScouting() {
    return o_smart_scouting.get();
}

int patch::smart_ai::scoutingIntervalTicks() {
    return std::clamp(o_scouting_interval_ticks.get(), 60, 3600);
}

int patch::smart_ai::scoutingSightCooldownTicks() {
    return std::clamp(o_scouting_sight_cooldown_ticks.get(), 60, 3600);
}

bool patch::smart_ai::smartChokepointDefense() {
    return o_smart_chokepoint_defense.get();
}

bool patch::smart_ai::enableDoors() {
    return o_enable_doors.get();
}

bool patch::smart_ai::enableTraps() {
    return o_enable_traps.get();
}

bool patch::smart_ai::isGemMiningPaused(dk2::MyComputerPlayer *cp) {
    if (!cp) return false;
    PlayerTactics *tactics = findOrCreateTactics(cp);
    return tactics && tactics->gemMiningPaused;
}

void patch::smart_ai::callVanillaGoldDigIfAllowed(dk2::MyComputerPlayer *cp) {
    if (!cp || !cp->cplayer || !cp->world) return;
    // v30.0 Wave E16b-1: Pure Fix (enabled==false) must delegate straight to vanilla gold digger!
    if (!enabled()) {
        cp->fun_4FD590();
        return;
    }
    if (isGemMiningPaused(cp)) return;
    // v29.0 A11-3: Compact cp->goldDeposits[0..3] before fun_4FD590(), purging stale slots in digDangerZones/firingZones!
    if (PlayerTactics *tactics = findOrCreateTactics(cp)) {
        uint32_t tick = cp->world->getGameTick();
        dk2::Pos2us *heart = cp->cplayer->getDungeonHeartPosition();
        int visW = 0, visH = 0;
        const std::vector<uint8_t> *visPtr = nullptr;
        int writeIdx = 0;
        for (int i = 0; i < 4; ++i) {
            auto dep = cp->goldDeposits[i];
            if (dep.x == 0 && dep.y == 0) continue;
            int gx = (int) dep.x, gy = (int) dep.y;
            if (isTileOrWorkPosInFiringZone(*tactics, gx, gy, tick)) continue;
            if (isTileInDigDangerZone(*tactics, gx, gy, tick, 6)) {
                bool safeRearGem = false;
                if (heart && cp->world->v_testCoordsInBounds_509090((uint32_t) gx, (uint32_t) gy)) {
                    dk2::MyMapElement *me = cp->world->v_getMapElem(gx, gy);
                    if (me && me->arr6DA4A8_idx == kTerrainGems
                        && std::max(std::abs(gx - (int) heart->x), std::abs(gy - (int) heart->y)) <= 12) {
                        if (!visPtr) visPtr = &getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
                        if (countFairEnemyCombatNearTile(cp, *visPtr, visW, visH, gx, gy, 5) == 0) {
                            safeRearGem = true;
                        }
                    }
                }
                if (!safeRearGem) continue;
            }
            cp->goldDeposits[writeIdx++] = dep;
        }
        for (int i = writeIdx; i < 4; ++i) {
            cp->goldDeposits[i].x = 0;
            cp->goldDeposits[i].y = 0;
            cp->goldDeposits[i].f4 = 0;
        }
        if (writeIdx == 0) return;
    }
    cp->fun_4FD590();
}

int patch::smart_ai::chokepointIntervalTicks() {
    return std::clamp(o_chokepoint_interval_ticks.get(), 60, 3600);
}

int patch::smart_ai::chokepointMaxDoors() {
    return std::clamp(o_chokepoint_max_doors.get(), 0, 24);
}

int patch::smart_ai::chokepointMaxTraps() {
    return std::clamp(o_chokepoint_max_traps.get(), 0, 40);
}

bool patch::smart_ai::smartMacroStrategy() {
    return o_smart_macro_strategy.get();
}

int patch::smart_ai::paydayBufferMultiplierPercent() {
    return std::clamp(o_payday_buffer_multiplier_percent.get(), 100, 300);
}

int patch::smart_ai::paydayProtectWindowTicks() {
    return std::clamp(o_payday_protect_window_ticks.get(), 120, 6000);
}

bool patch::smart_ai::playerTelemetryEnabled() {
    return !o_player_telemetry_log.get().empty();
}

int patch::smart_ai::playerTelemetryIntervalTicks() {
    return std::clamp(o_player_telemetry_interval_ticks.get(), 30, 3600);
}

bool patch::smart_ai::goldStallWatchdog() {
    return o_gold_stall_watchdog.get();
}

int patch::smart_ai::goldStallTicks() {
    return std::clamp(o_gold_stall_ticks.get(), 90, 3600);
}

int patch::smart_ai::goldStallBelowGold() {
    return std::clamp(o_gold_stall_below_gold.get(), 0, 100000);
}

int patch::smart_ai::libraryReserveGold() {
    return std::clamp(o_library_reserve_gold.get(), 0, 100000);
}

bool patch::smart_ai::shouldHoldGoldForLibrary(dk2::MyComputerPlayer *cp) {
    if (!enabled() || !cp || !cp->cplayer) return false;
    if (isRoomBuildDisabled(cp, CRoom_typeId_Library)) return false;
    if (cp->cplayer->fun_4BAB20(CRoom_typeId_Library) != 3) return false;
    dk2::CRoom *lib = nullptr;
    if (cp->cplayer->findRoomOfType(CRoom_typeId_Library, &lib) != 0) return false;

    int reserve = libraryReserveGold();
    if (smartContextualStrategy()) {
        PlayerTactics *tactics = findOrCreateTactics(cp);
        if (tactics) {
            evaluateContextualRoomStrategy(cp, *tactics);
            reserve = tactics->effectiveLibraryReserve;
        }
    }
    return reserve > 0 && cp->cplayer->money < reserve;
}

bool patch::smart_ai::smartProactiveStrategy() {
    return o_smart_proactive_strategy.get();
}

int patch::smart_ai::proactiveSkirmishManaReserve() {
    return std::clamp(o_proactive_skirmish_mana_reserve.get(), 0, 200000);
}

int patch::smart_ai::proactivePowerWindowMinArmy() {
    return std::clamp(o_proactive_power_window_min_army.get(), 2, 32);
}

int patch::smart_ai::proactivePowerWindowMinAvgHp() {
    return std::clamp(o_proactive_power_window_min_avg_hp.get(), 40, 100);
}

int patch::smart_ai::proactiveChokeGarrisonMax() {
    return std::clamp(o_proactive_choke_garrison_max.get(), 0, 6);
}

int patch::smart_ai::proactiveRecoveryTicks() {
    return std::clamp(o_proactive_recovery_ticks.get(), 120, 3600);
}

