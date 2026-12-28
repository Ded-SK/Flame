#include "smart_ai_internal.h"

using namespace patch::smart_ai::detail;

namespace patch::smart_ai::detail {

    const char *gambitName(PlayerTactics::GambitKind g) {
        switch (g) {
        case PlayerTactics::GambitKind::ElitePowerSpike:    return "ElitePowerSpike";
        case PlayerTactics::GambitKind::EarlyTempoSpike:    return "EarlyTempoSpike";
        case PlayerTactics::GambitKind::FlankVectorShift:   return "FlankVectorShift";
        case PlayerTactics::GambitKind::MagicFortressShift: return "MagicFortressShift";
        default:                                            return "ElitePowerSpike";
        }
    }

    const char *gambitPhaseName(PlayerTactics::GambitPhase p) {
        switch (p) {
        case PlayerTactics::GambitPhase::Prep:      return "Prep";
        case PlayerTactics::GambitPhase::Trigger:   return "Trigger";
        case PlayerTactics::GambitPhase::Execute:   return "Execute";
        case PlayerTactics::GambitPhase::Completed: return "Completed";
        default:                                    return "Prep";
        }
    }

    const char *tempoModeName(PlayerTactics::TempoModeKind m) {
        switch (m) {
        case PlayerTactics::TempoModeKind::StrangleMapControl: return "StrangleMapControl";
        case PlayerTactics::TempoModeKind::TimingPush:         return "TimingPush";
        case PlayerTactics::TempoModeKind::AsymmetricRisk:     return "AsymmetricRisk";
        case PlayerTactics::TempoModeKind::ExposedRear:        return "ExposedRear";
        default:                                               return "Balanced";
        }
    }

    // ========================================================================
    // v27.0 Wave 2: Coordinate-Free "Map Passport" (0 POI coordinates!)
    // Computes ONLY high-level macro map traits visible on the 144x144 Skirmish
    // preview thumbnail: size, player count, lava/water ratio, openness, portal.
    // ========================================================================
    void computeMapPassport(dk2::MyComputerPlayer *cp, PlayerTactics &tactics) {
        if (tactics.passport.computed || !cp || !cp->world || !cp->cplayer) return;
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (mapW <= 20 || mapH <= 20) return;  // Ignore tiny 7x14 main-menu diorama!
        tactics.passport.computed = true;
        tactics.passport.mapW = mapW;
        tactics.passport.mapH = mapH;

        int activeKeepers = 0;
        int pGuard = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && pGuard < 32; ++pGuard) {
            dk2::CPlayer *pl = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!pl) break;
            pTag = pl->nextIdx;
            if (pl->f0_tagId != dk2::g_neutralPlayerId && pl->f0_tagId != dk2::g_goodPlayerId
                && pl->status == 0) {
                ++activeKeepers;
            }
        }
        tactics.passport.playerCount = std::clamp(activeKeepers, 2, 4);

        // Check whether this keeper starts owning a Portal (own rooms only — 100% fair)
        bool hasPortal = false;
        forEachOwnRoom(cp->cplayer, [&](dk2::CRoom *r) {
            if (r && r->typeId == CRoom_typeId_Entrance) hasPortal = true;
        });
        tactics.passport.startsWithPortal = hasPortal;

        // Coarse 2-tile grid sample of terrain categories (NO coordinates stored!).
        // v28.0 Phase F8 (#40): In strict-fog (!fairStaticMapBriefing), sample strictly on exploredGrid so
        // strict-fog has 0% map-wide peek on tick 1 (updated incrementally on safeEco refreshes!).
        bool strictFogPassport = !patch::smart_ai::fairStaticMapBriefing();
        int sampled = 0;
        int liquidCnt = 0;
        int lavaCnt = 0;
        int openCnt = 0;
        for (int y = 2; y < mapH - 2; y += 2) {
            for (int x = 2; x < mapW - 2; x += 2) {
                if (strictFogPassport && !isTileExplored(tactics, x, y)) continue;
                dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                if (!me) continue;
                ++sampled;
                uint8_t idx = me->arr6DA4A8_idx;
                if (idx == kTerrainLava) {
                    ++liquidCnt;
                    ++lavaCnt;
                } else if (idx == kTerrainWater) {
                    ++liquidCnt;
                } else {
                    dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(idx);
                    if (isTerrainWalkableFloor(td)) ++openCnt;
                }
            }
        }
        int lavaPct = (sampled > 0) ? (lavaCnt * 100) / sampled : 0;
        if (sampled > 0) {
            tactics.passport.lavaWaterRatioPct = (liquidCnt * 100) / sampled;
            tactics.passport.opennessPct = (openCnt * 100) / sampled;
        }
        // v29.0 hotfix: Require genuine lava presence (>=32 step-2 samples ~128 tiles AND >=2% of map)
        // so decorative 2x2 lava pockets (e.g. SK_FloodedGorge 8 tiles) never trigger false Lava-map rules!
        tactics.passport.hasLava = (lavaCnt >= 32 && lavaPct >= 2);
        tactics.passport.isIslandMap = (tactics.passport.lavaWaterRatioPct >= 18);
        tactics.passport.isCrampedMap = (tactics.passport.opennessPct <= 18);

        aiLog("[smart_ai] map-passport: player=%d size=%dx%d keepers=%d liquid=%d%% lava=%d open=%d%% "
              "startsPortal=%d island=%d cramped=%d (0-coords)",
              (int) cp->cplayer->f0_tagId, mapW, mapH, tactics.passport.playerCount,
              tactics.passport.lavaWaterRatioPct, (int) tactics.passport.hasLava, tactics.passport.opennessPct,
              (int) tactics.passport.startsWithPortal,
              (int) tactics.passport.isIslandMap,
              (int) tactics.passport.isCrampedMap);
    }

    // ========================================================================
    // v27.0 Wave 2: Fair 2x2-Block Integer Influence Maps (100% MP-Deterministic)
    // - ThreatMap / ControlMap / VulnerabilityMap updated every 60t (<0.05 ms)
    // - Strictly populated from live visGrid + BeliefBlackboard
    // - Mandatory memory decay outside live visGrid:
    //     mobile units (kind=1): half-life 720t
    //     structures/doors/traps (kind=2): half-life 2,100t
    //     live visGrid cell: instant reset + fresh measurement!
    // ========================================================================
    void updateInfluenceMaps(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!cp || !cp->world || !cp->cplayer) return;
        auto &im = tactics.influence;
        if (im.valid && tick >= im.lastUpdateTick && (tick - im.lastUpdateTick) < 60u) {
            return;
        }
        int mapW = cp->world->v_getCMapWidth_508FA0();
        int mapH = cp->world->v_getCMapHeight_508FB0();
        if (mapW <= 4 || mapH <= 4) return;

        int gw = std::clamp((mapW + 1) / 2, 1, PlayerTactics::InfluenceMaps::kMaxDim);
        int gh = std::clamp((mapH + 1) / 2, 1, PlayerTactics::InfluenceMaps::kMaxDim);
        if (!im.valid || im.gridW != gw || im.gridH != gh) {
            std::memset(im.threat, 0, sizeof(im.threat));
            std::memset(im.rawVuln, 0, sizeof(im.rawVuln));
            std::memset(im.vulnerability, 0, sizeof(im.vulnerability));
            std::memset(im.lastThreatTick, 0, sizeof(im.lastThreatTick));
            std::memset(im.lastSeenTick, 0, sizeof(im.lastSeenTick));
            std::memset(im.memoryKind, 0, sizeof(im.memoryKind));
            im.gridW = gw;
            im.gridH = gh;
            im.valid = true;
        }
        im.lastUpdateTick = tick;

        int visW = 0, visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);
        if (visGrid.empty()) return;

        uint16_t myTag = cp->cplayer->f0_tagId;

        // Track which 2x2 cells are live on visGrid this tick (prevents Pass 2 fog-border phantom stacking!)
        uint8_t cellLiveMask[PlayerTactics::InfluenceMaps::kMaxCells] = {};

        // Pass 1: Decay stale cells outside live visGrid; reset & re-measure live visGrid cells!
        // Audit Fix (2.1/2.2/2.4): Do NOT use me->sub_454110() (matches bookcases/lairs/etc.!) and
        // do NOT mark neutral Gems/ManaVault as enemy flank vulnerability!
        for (int gy = 0; gy < gh; ++gy) {
            int baseY = gy * 2;
            for (int gx = 0; gx < gw; ++gx) {
                int baseX = gx * 2;
                int idx = gy * gw + gx;
                bool cellLive = false;
                int roomVulnVal = 0;

                for (int oy = 0; oy < 2; ++oy) {
                    int ty = baseY + oy;
                    if (ty >= mapH) continue;
                    for (int ox = 0; ox < 2; ++ox) {
                        int tx = baseX + ox;
                        if (tx >= mapW) continue;
                        if (!isGridCellVisible(visGrid, visW, visH, tx, ty)) continue;
                        cellLive = true;
                        dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                        if (!me) continue;
                        uint16_t owner = (uint16_t) (me->_playerIdFFF & 0x0FFFu);
                        // Audit Fix (#6b): Exclude Good Heroes (g_goodPlayerId) & eliminated Keepers (status != 0)
                        // from Keeper-vs-Keeper VulnerabilityMap / Feint / ExposedRear!
                        bool isLivingHostileKeeper = false;
                        if (owner != dk2::g_goodPlayerId && isHostileKeeperId(cp, owner)) {
                            auto *ownerPl = (const dk2::CPlayer *) getSceneObjectSafe(owner);
                            if (ownerPl && ownerPl->status == 0) isLivingHostileKeeper = true;
                        }
                        if (isLivingHostileKeeper) {
                            uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                            if (isValidRoomTag(rTag)) {
                                const dk2::CRoom *er = (const dk2::CRoom *) dk2::sceneObjects[rTag];
                                if (er && !er->destroyed && !er->beingDeleted && er->playerId == owner) {
                                    if (er->typeId == CRoom_typeId_DungeonHeart) roomVulnVal = std::max(roomVulnVal, 260);
                                    else if (er->typeId == CRoom_typeId_Library || er->typeId == CRoom_typeId_CombatPit
                                             || er->typeId == CRoom_typeId_Treasury) {
                                        roomVulnVal = std::max(roomVulnVal, 175);
                                    } else if (er->typeId == CRoom_typeId_Workshop || er->typeId == CRoom_typeId_Temple
                                               || er->typeId == CRoom_typeId_TortureRoom) {
                                        roomVulnVal = std::max(roomVulnVal, 145);
                                    } else {
                                        roomVulnVal = std::max(roomVulnVal, 95);
                                    }
                                }
                            } else {
                                roomVulnVal = std::max(roomVulnVal, 45);
                            }
                        }
                    }
                }

                if (cellLive) {
                    cellLiveMask[idx] = 1u;
                    // Instant reset on live visGrid re-observation!
                    im.threat[idx] = 0;
                    im.rawVuln[idx] = (int16_t) std::clamp(roomVulnVal, 0, 1000);
                    im.lastThreatTick[idx] = tick;
                    im.lastSeenTick[idx] = tick;
                    im.memoryKind[idx] = (roomVulnVal >= 95) ? 4u : 0u;
                } else {
                    // Audit Fix (3.3): Separate decay clocks — unit threat decays at 720t (only real doors/traps
                    // with bit1 stay at 2100t), while room rawVuln ALWAYS decays at 2100t!
                    if (im.threat[idx] > 0 && im.lastThreatTick[idx] != 0u && tick > im.lastThreatTick[idx]) {
                        uint32_t tAge = tick - im.lastThreatTick[idx];
                        uint32_t tHalf = ((im.memoryKind[idx] & 2u) != 0u) ? 2100u : 720u;
                        if (tAge >= tHalf) {
                            uint32_t shifts = std::min<uint32_t>(tAge / tHalf, 6u);
                            im.threat[idx] = (int16_t) (im.threat[idx] >> shifts);
                            im.lastThreatTick[idx] = tick;
                            if (im.threat[idx] <= 2) {
                                im.threat[idx] = 0;
                                im.memoryKind[idx] &= ~3u;
                            }
                        }
                    }
                    if (im.rawVuln[idx] > 0 && im.lastSeenTick[idx] != 0u && tick > im.lastSeenTick[idx]) {
                        uint32_t vAge = tick - im.lastSeenTick[idx];
                        uint32_t vHalf = ((im.memoryKind[idx] & 4u) != 0u) ? 2100u : 720u;
                        if (vAge >= vHalf) {
                            uint32_t shifts = std::min<uint32_t>(vAge / vHalf, 6u);
                            im.rawVuln[idx] = (int16_t) (im.rawVuln[idx] >> shifts);
                            im.lastSeenTick[idx] = tick;
                            if (im.rawVuln[idx] <= 2) {
                                im.rawVuln[idx] = 0;
                                im.memoryKind[idx] &= ~4u;
                            }
                        }
                    }
                }
            }
        }

        // Pass 1B (Audit Fix 2.1 + 3.2): Stamp REAL BUILT visible enemy Doors (+80) and Traps (+55) (blueprint == 0!)
        int pGuardD = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && pGuardD < 32; ++pGuardD) {
            if (pTag >= 4096u || !dk2::sceneObjectsPresent[pTag]) break;
            auto *other = (dk2::CPlayer *) dk2::sceneObjects[pTag];
            if (!other) break;
            pTag = other->nextIdx;
            if (other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;

            uint16_t dTag = (uint16_t) other->ownedDoor_first;
            for (int g = 0; g < 128 && dTag > 0 && dTag < 4096u; ++g) {
                auto *door = (dk2::CDoor *) getSceneObjectSafe(dTag);
                if (!door) break;
                uint16_t nextD = (uint16_t) door->fC_playerNodeY;
                if (door->blueprint == 0 && door->f3C_health > 0) {
                    int dx = (int) (door->f16_pos.x >> 12);
                    int dy = (int) (door->f16_pos.y >> 12);
                    if (isGridCellVisible(visGrid, visW, visH, dx, dy)) {
                        int gx = std::clamp(dx / 2, 0, gw - 1);
                        int gy = std::clamp(dy / 2, 0, gh - 1);
                        int idx = gy * gw + gx;
                        im.threat[idx] = (int16_t) std::clamp((int) im.threat[idx] + 80, 0, 1000);
                        im.lastThreatTick[idx] = tick;
                        im.memoryKind[idx] |= 2u;
                    }
                }
                if (nextD == dTag) break;
                dTag = nextD;
            }

            uint16_t tTag = (uint16_t) other->ownedTrap_first;
            for (int g = 0; g < 128 && tTag > 0 && tTag < 4096u; ++g) {
                auto *trap = (dk2::CTrap *) getSceneObjectSafe(tTag);
                if (!trap) break;
                uint16_t nextT = (uint16_t) trap->fC_playerNodeY;
                if (trap->f3C_health > 0 && !trap->v_f28_hasNoHealth()) {
                    int tx = (int) (trap->f16_pos.x >> 12);
                    int ty = (int) (trap->f16_pos.y >> 12);
                    if (isGridCellVisible(visGrid, visW, visH, tx, ty)) {
                        int gx = std::clamp(tx / 2, 0, gw - 1);
                        int gy = std::clamp(ty / 2, 0, gh - 1);
                        int idx = gy * gw + gx;
                        im.threat[idx] = (int16_t) std::clamp((int) im.threat[idx] + 55, 0, 1000);
                        im.lastThreatTick[idx] = tick;
                        im.memoryKind[idx] |= 2u;
                    }
                }
                if (nextT == tTag) break;
                tTag = nextT;
            }
        }

        // Pass 2: Stamp live BeliefBlackboard visible enemies onto 2x2 grid (3x3 splash; non-live neighbors use max, never stacking to 1000!)
        const PlayerTactics::BeliefBlackboard &bb = refreshBeliefBlackboard(cp, tactics);
        for (int i = 0; i < bb.visibleEnemySnapCount; ++i) {
            const auto &e = bb.visibleEnemies[i];
            if ((e.flags & 1u) != 0) continue;  // skip Imps
            int gx = std::clamp((int) e.x / 2, 0, gw - 1);
            int gy = std::clamp((int) e.y / 2, 0, gh - 1);
            int addThr = std::clamp(e.power / 10 + (int) e.level * 6, 15, 220);
            for (int dy = -1; dy <= 1; ++dy) {
                int ny = gy + dy;
                if (ny < 0 || ny >= gh) continue;
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = gx + dx;
                    if (nx < 0 || nx >= gw) continue;
                    int idx = ny * gw + nx;
                    int w = (dx == 0 && dy == 0) ? addThr : (addThr / 2);
                    if (cellLiveMask[idx]) {
                        im.threat[idx] = (int16_t) std::clamp((int) im.threat[idx] + w, 0, 1000);
                        im.lastThreatTick[idx] = tick;
                    } else {
                        // Fogged border cell: cap via max() without endlessly inflating or resetting structure memory!
                        im.threat[idx] = (int16_t) std::max<int>((int) im.threat[idx], std::min(w, 250));
                        if (im.lastThreatTick[idx] == 0u) im.lastThreatTick[idx] = tick;
                    }
                    im.memoryKind[idx] |= 1u;
                }
            }
        }

        // Pass 3 (Audit Fix 2.2): Compute net vulnerability from persistent rawVuln[] without overwriting rawVuln[]!
        im.bestFlankX = 0;
        im.bestFlankY = 0;
        im.bestFlankScore = 0;
        for (int gy = 1; gy < gh - 1; ++gy) {
            for (int gx = 1; gx < gw - 1; ++gx) {
                int idx = gy * gw + gx;
                int baseV = (int) im.rawVuln[idx];
                if (baseV <= 20) {
                    im.vulnerability[idx] = 0;
                    continue;
                }
                int localThr = (int) im.threat[idx];
                localThr = std::max(localThr, ((int) im.threat[idx - 1] + (int) im.threat[idx + 1]
                                               + (int) im.threat[idx - gw] + (int) im.threat[idx + gw]) / 4);
                int netV = std::clamp(baseV - (localThr * 65) / 100, 0, 1000);
                im.vulnerability[idx] = (int16_t) netV;
                if (netV > im.bestFlankScore && baseV >= 90) {
                    im.bestFlankScore = netV;
                    im.bestFlankX = (uint16_t) std::clamp(gx * 2 + 1, 2, mapW - 3);
                    im.bestFlankY = (uint16_t) std::clamp(gy * 2 + 1, 2, mapH - 3);
                }
            }
        }
    }

    // v27.0 Audit Fix (2.1): True visGrid check for real enemy Doors (and optionally Traps), never room interior props!
    bool hasVisibleEnemyDoorOrTrapInBox(dk2::MyComputerPlayer *cp, const std::vector<uint8_t> &visGrid,
                                        int visW, int visH, int cx, int cy, int radius, bool doorsOnly) {
        if (!cp || !cp->world || visGrid.empty()) return false;
        int pGuard = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && pGuard < 32; ++pGuard) {
            if (pTag >= 4096u || !dk2::sceneObjectsPresent[pTag]) break;
            auto *other = (dk2::CPlayer *) dk2::sceneObjects[pTag];
            if (!other) break;
            pTag = other->nextIdx;
            if (!isHostileKeeperId(cp, other->f0_tagId)) continue;

            uint16_t dTag = (uint16_t) other->ownedDoor_first;
            for (int g = 0; g < 128 && dTag > 0 && dTag < 4096u; ++g) {
                auto *door = (dk2::CDoor *) getSceneObjectSafe(dTag);
                if (!door) break;
                uint16_t nextD = (uint16_t) door->fC_playerNodeY;
                if (door->blueprint == 0 && door->f3C_health > 0) {
                    int dx = (int) (door->f16_pos.x >> 12);
                    int dy = (int) (door->f16_pos.y >> 12);
                    if (std::abs(dx - cx) <= radius && std::abs(dy - cy) <= radius
                        && isGridCellVisible(visGrid, visW, visH, dx, dy)) {
                        return true;
                    }
                }
                if (nextD == dTag) break;
                dTag = nextD;
            }
            if (!doorsOnly) {
                uint16_t tTag = (uint16_t) other->ownedTrap_first;
                for (int g = 0; g < 128 && tTag > 0 && tTag < 4096u; ++g) {
                    auto *trap = (dk2::CTrap *) getSceneObjectSafe(tTag);
                    if (!trap) break;
                    uint16_t nextT = (uint16_t) trap->fC_playerNodeY;
                    if (trap->f3C_health > 0 && !trap->v_f28_hasNoHealth()) {
                        int tx = (int) (trap->f16_pos.x >> 12);
                        int ty = (int) (trap->f16_pos.y >> 12);
                        if (std::abs(tx - cx) <= radius && std::abs(ty - cy) <= radius
                            && isGridCellVisible(visGrid, visW, visH, tx, ty)) {
                            return true;
                        }
                    }
                    if (nextT == tTag) break;
                    tTag = nextT;
                }
            }
        }
        return false;
    }

    int sampleInfluenceThreat(const PlayerTactics &tactics, int tileX, int tileY) {
        const auto &im = tactics.influence;
        if (!im.valid || im.gridW <= 0 || im.gridH <= 0) return 0;
        int gx = std::clamp(tileX / 2, 0, im.gridW - 1);
        int gy = std::clamp(tileY / 2, 0, im.gridH - 1);
        return (int) im.threat[gy * im.gridW + gx];
    }

    int sampleInfluenceVulnerability(const PlayerTactics &tactics, int tileX, int tileY) {
        const auto &im = tactics.influence;
        if (!im.valid || im.gridW <= 0 || im.gridH <= 0) return 0;
        int gx = std::clamp(tileX / 2, 0, im.gridW - 1);
        int gy = std::clamp(tileY / 2, 0, im.gridH - 1);
        return (int) im.vulnerability[gy * im.gridW + gx];
    }

    bool findBestVulnerabilityFlankTarget(const PlayerTactics &tactics, int excludeX, int excludeY,
                                          int minSep, uint16_t &outX, uint16_t &outY, int &outScore) {
        const auto &im = tactics.influence;
        outX = 0;
        outY = 0;
        outScore = 0;
        if (!im.valid || im.gridW <= 2 || im.gridH <= 2) return false;
        int bestSc = 0;
        int bestX = 0, bestY = 0;
        for (int gy = 1; gy < im.gridH - 1; ++gy) {
            for (int gx = 1; gx < im.gridW - 1; ++gx) {
                int idx = gy * im.gridW + gx;
                int v = (int) im.vulnerability[idx];
                if (v < 65) continue;
                int tx = gx * 2 + 1;
                int ty = gy * 2 + 1;
                if (minSep > 0 && excludeX > 0 && excludeY > 0) {
                    int sep = std::max(std::abs(tx - excludeX), std::abs(ty - excludeY));
                    if (sep < minSep) continue;
                }
                if (v > bestSc) {
                    bestSc = v;
                    bestX = tx;
                    bestY = ty;
                }
            }
        }
        if (bestSc > 0) {
            outX = (uint16_t) bestX;
            outY = (uint16_t) bestY;
            outScore = bestSc;
            return true;
        }
        return false;
    }

    // ========================================================================
    // v27.0 Wave 2: Unified Veto Hierarchy, 4 3-Phase Gambits + 1x Gambit-Pivot,
    // 4 TempoModes & Lanchester 1.3x Fist with Mandatory Anti-Stalemate Timer!
    // Hierarchy: Survival/Heart Siege > Active Gambit > TempoMode > Archetype Bias
    // ========================================================================
    void updateWave2GambitAndTempo(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                   const PlayerEconomyStats &stats, const RoomInventory &inv, uint32_t tick) {
        if (!cp || !cp->cplayer || !cp->world) return;
        computeMapPassport(cp, tactics);
        updateInfluenceMaps(cp, tactics, tick);

        // 1. Deterministic initial gambit selection (seed + archetype + coordinate-free MapPassport)
        // v31.0 Wave E11-1: Never initialize gambit before archetypeInitialized (fixes 76.7% archetype=0 bug!).
        if (!tactics.passport.computed || !tactics.archetypeInitialized) return;
        if (!tactics.gambitInitialized) {
            tactics.gambitInitialized = true;
            tactics.gambitPhaseStartTick = tick;
            uint32_t h = (effectiveMatchSeed(cp) ^ ((uint32_t) cp->cplayer->f0_tagId * 2246822519u)) >> 4;
            PlayerTactics::GambitKind pick = PlayerTactics::GambitKind::ElitePowerSpike;
            switch (tactics.archetype) {
            case PlayerTactics::KeeperArchetype::TempoAggressor:
            case PlayerTactics::KeeperArchetype::ShadowRaider:
            case PlayerTactics::KeeperArchetype::CrimsonAssassin:
            case PlayerTactics::KeeperArchetype::RiftTactician:
                pick = (tactics.passport.isIslandMap || tactics.archetype == PlayerTactics::KeeperArchetype::RiftTactician)
                       ? PlayerTactics::GambitKind::FlankVectorShift
                       : ((h % 3u != 0u) ? PlayerTactics::GambitKind::EarlyTempoSpike
                                         : PlayerTactics::GambitKind::FlankVectorShift);
                break;
            case PlayerTactics::KeeperArchetype::ArcaneOverlord:
            case PlayerTactics::KeeperArchetype::IronBastion:
            case PlayerTactics::KeeperArchetype::Trapmaster:
            case PlayerTactics::KeeperArchetype::DarkTemplar:
                pick = (h % 2u == 0u || tactics.archetype == PlayerTactics::KeeperArchetype::DarkTemplar)
                       ? PlayerTactics::GambitKind::MagicFortressShift
                       : PlayerTactics::GambitKind::ElitePowerSpike;
                break;
            case PlayerTactics::KeeperArchetype::JuggernautTide:
            case PlayerTactics::KeeperArchetype::HeroCrusader:
                pick = PlayerTactics::GambitKind::ElitePowerSpike;
                break;
            case PlayerTactics::KeeperArchetype::SiegeBreaker:
            case PlayerTactics::KeeperArchetype::PyroDespot:
                pick = (h % 2u == 0u) ? PlayerTactics::GambitKind::FlankVectorShift
                                      : PlayerTactics::GambitKind::MagicFortressShift;
                break;
            default:
                pick = (h % 3u == 0u) ? PlayerTactics::GambitKind::FlankVectorShift
                                      : PlayerTactics::GambitKind::ElitePowerSpike;
                break;
            }
            tactics.activeGambit = pick;
            tactics.activeGambitPhase = PlayerTactics::GambitPhase::Prep;
            aiLog("[smart_ai] gambit-init: player=%d tick=%u gambit=%s archetype=%d island=%d archName=%s [e11-gambit-fix]",
                  (int) cp->cplayer->f0_tagId, tick, gambitName(pick),
                  (int) tactics.archetype, (int) tactics.passport.isIslandMap,
                  keeperArchetypeName(tactics.archetype));
        }

        // 2. Fair 1x Gambit-Pivot (strictly tick >= 3,600t AND (conf >= 45 or verified battlefield trigger!))
        // v31.0 Wave E11-1: Require genuine fortification (observedEnemyFortCount >= 6/7 OR doors >= 2 with >= 4/5)
        // so base Heart Killbox turrets (4-5 traps, 0 doors) don't collapse 64% of Keepers into FlankVectorShift!
        if (!tactics.gambitPivoted && tick >= 3600u
            && tactics.activeGambitPhase != PlayerTactics::GambitPhase::Completed) {
            bool highConf = (tactics.opponentConfidence >= 45);
            int totObsDoors = 0;
            for (int mi = 0; mi < 16; ++mi) {
                if (tactics.enemyMemory[mi].seen) totObsDoors += tactics.enemyMemory[mi].obsDoors;
            }
            bool realFortEarly = (tactics.observedEnemyFortCount >= 6)
                                 || (totObsDoors >= 2 && tactics.observedEnemyFortCount >= 4);
            bool realFortHeavy = (tactics.observedEnemyFortCount >= 7)
                                 || (totObsDoors >= 2 && tactics.observedEnemyFortCount >= 5);
            PlayerTactics::GambitKind newGambit = tactics.activeGambit;
            const char *pivotReason = nullptr;

            if (tactics.activeGambit == PlayerTactics::GambitKind::EarlyTempoSpike) {
                if ((highConf && tactics.opponentProfile == PlayerTactics::OpponentProfile::TurtleFortifier && realFortEarly)
                    || realFortEarly) {
                    newGambit = PlayerTactics::GambitKind::FlankVectorShift;
                    pivotReason = "counter-turtle-fortifier";
                } else if (tick >= 7200u && tactics.activeGambitPhase == PlayerTactics::GambitPhase::Prep) {
                    newGambit = PlayerTactics::GambitKind::ElitePowerSpike;
                    pivotReason = "delayed-tempo-to-elite";
                }
            } else if (tactics.activeGambit == PlayerTactics::GambitKind::ElitePowerSpike) {
                if (((highConf && tactics.opponentProfile == PlayerTactics::OpponentProfile::TurtleFortifier && realFortHeavy)
                     || realFortHeavy) && tick >= 8400u) {
                    newGambit = PlayerTactics::GambitKind::MagicFortressShift;
                    pivotReason = "break-turtle-fortress";
                }
            } else if (tactics.activeGambit == PlayerTactics::GambitKind::FlankVectorShift) {
                if (realFortHeavy && tick >= 9600u) {
                    newGambit = PlayerTactics::GambitKind::MagicFortressShift;
                    pivotReason = "fortress-spearhead-pivot";
                }
            } else if (tactics.activeGambit == PlayerTactics::GambitKind::MagicFortressShift) {
                if (highConf && tactics.opponentProfile == PlayerTactics::OpponentProfile::EcoBoomer
                    && stats.combatCount >= 10 && tick < 12000u) {
                    newGambit = PlayerTactics::GambitKind::EarlyTempoSpike;
                    pivotReason = "punish-eco-boomer";
                }
            }

            if (pivotReason && newGambit != tactics.activeGambit) {
                PlayerTactics::GambitKind oldG = tactics.activeGambit;
                tactics.activeGambit = newGambit;
                tactics.activeGambitPhase = PlayerTactics::GambitPhase::Prep;
                tactics.gambitPhaseStartTick = tick;
                tactics.gambitPivoted = true;
                aiLog("[smart_ai] gambit-pivot: player=%d tick=%u %s -> %s reason=%s oppConf=%d fort=%d doors=%d [e11-gambit-fix]",
                      (int) cp->cplayer->f0_tagId, tick, gambitName(oldG), gambitName(newGambit),
                      pivotReason, tactics.opponentConfidence, tactics.observedEnemyFortCount, totObsDoors);
            }
        }

        // 3. Advance 3-Phase Gambit State Machine (Prep -> Trigger -> Execute -> Completed)
        const PlayerTactics::BeliefBlackboard &bb = refreshBeliefBlackboard(cp, tactics);
        bool hasHeal = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3);
        bool hasTremor = (cp->cplayer->fun_4BAFA0(kSpellTremor) == 3);
        bool hasHorny = (cp->cplayer->fun_4BAFA0(kSpellSummonHorny) == 3);
        int mana = cp->cplayer->mana;

        if (tactics.activeGambitPhase == PlayerTactics::GambitPhase::Prep) {
            bool triggerMet = false;
            switch (tactics.activeGambit) {
            case PlayerTactics::GambitKind::ElitePowerSpike:
                // v31.0 Wave E11-1: Lower avgLv 4.2 -> 3.6 (or attackReadyLv4Plus >= 3, or eliteAttractedMask with avgLv >= 2.6)
                // so ElitePowerSpike executes reliably at t~3800-4600 (65-80%+ Execute) without misfiring on Lv1 armies!
                triggerMet = ((tactics.eliteAttractedMask != 0u && bb.avgCombatLevelX10 >= 26)
                              || bb.avgCombatLevelX10 >= 36
                              || tactics.attackReadyLv4Plus >= 3)
                             && bb.livingCombatCount >= 10 && hasHeal;
                break;
            case PlayerTactics::GambitKind::EarlyTempoSpike: {
                // v29.0 A6-10: Sync EarlyTempoSpike with avgLv>=2.2 (unless no training facility, broke, or t>=6000!)
                dk2::CRoom *pitG = nullptr, *trnG = nullptr;
                bool hasTrainFac = (cp->cplayer->findRoomOfType(CRoom_typeId_CombatPit, &pitG) != 0 && pitG && !pitG->destroyed)
                                   || (cp->cplayer->findRoomOfType(CRoom_typeId_unk_7, &trnG) != 0 && trnG && !trnG->destroyed);
                bool tempoLvOk = (bb.avgCombatLevelX10 >= 22) || !hasTrainFac || tactics.safeEcoDeficitMode || tick >= 6000u;
                triggerMet = hasHeal && bb.livingCombatCount >= 8 && tempoLvOk && stats.avgHpPercent >= 72
                             && countSeenEnemyContacts(tactics) > 0;
                break;
            }
            case PlayerTactics::GambitKind::FlankVectorShift:
                // v31.0 Wave E11-1: Require hasHeal & avgLv >= 2.3 (or t>=5400) + avgHp >= 72% so FlankVectorShift
                // never throws untrained Lv1.1-1.7 armies without Heal into premature suicide pushes!
                triggerMet = (hasTremor || tactics.influence.bestFlankScore >= 85)
                             && hasHeal && (bb.avgCombatLevelX10 >= 23 || tick >= 5400u)
                             && stats.avgHpPercent >= 72
                             && bb.livingCombatCount >= 10 && mana >= 40000;
                break;
            case PlayerTactics::GambitKind::MagicFortressShift: {
                dk2::CRoom *wkChkG = nullptr;
                bool hasWkspG = (cp->cplayer->findRoomOfType(CRoom_typeId_Workshop, &wkChkG) != 0
                                 && wkChkG && !wkChkG->destroyed && !wkChkG->beingDeleted);
                bool fortReady = (patch::smart_ai::enableTraps() && hasWkspG)
                                 ? ((!patch::smart_ai::enableDoors() || stats.doorCount >= 2) && stats.trapCount >= 4)
                                 : (bb.avgCombatLevelX10 >= 32);
                // v31.0 Wave E11-1: Trigger MagicFortressShift from t>=4500 with healed midgame army (not dead until 12k!)
                triggerMet = (hasHorny && mana >= 115000)
                             || (bb.livingCombatCount >= 12 && hasHeal
                                 && (fortReady || bb.avgCombatLevelX10 >= 32) && tick >= 4500u);
                break;
            }
            }
            if (triggerMet) {
                tactics.activeGambitPhase = PlayerTactics::GambitPhase::Trigger;
                tactics.gambitPhaseStartTick = tick;
                aiLog("[smart_ai] gambit-phase: player=%d tick=%u gambit=%s phase=Trigger army=%d avgLv=%.1f mana=%d",
                      (int) cp->cplayer->f0_tagId, tick, gambitName(tactics.activeGambit),
                      bb.livingCombatCount, bb.avgCombatLevelX10 / 10.0, mana);
            }
        } else if (tactics.activeGambitPhase == PlayerTactics::GambitPhase::Trigger) {
            // Audit Fix (2.5): Keep Trigger staging phase alive >= 120t (or instant if already in CTA)
            // instead of collapsing Trigger->Execute in 1 tick!
            uint32_t trigAge = (tick >= tactics.gambitPhaseStartTick) ? (tick - tactics.gambitPhaseStartTick) : 0u;
            bool ctaRunning = ((cp->flags & MCPF_CallToArmsInUse) != 0);
            if ((trigAge >= 120u || ctaRunning) && countSeenEnemyContacts(tactics) > 0
                && stats.avgHpPercent >= 70 && !tactics.situation.heartInDanger) {
                tactics.activeGambitPhase = PlayerTactics::GambitPhase::Execute;
                tactics.gambitPhaseStartTick = tick;
                aiLog("[smart_ai] gambit-phase: player=%d tick=%u gambit=%s phase=Execute army=%d",
                      (int) cp->cplayer->f0_tagId, tick, gambitName(tactics.activeGambit), bb.livingCombatCount);
            }
        } else if (tactics.activeGambitPhase == PlayerTactics::GambitPhase::Execute) {
            if (tick >= tactics.gambitPhaseStartTick && (tick - tactics.gambitPhaseStartTick) >= 4800u) {
                tactics.activeGambitPhase = PlayerTactics::GambitPhase::Completed;
                tactics.gambitPhaseStartTick = tick;
            }
        }

        // 4. Lanchester 1.3x Fist + MANDATORY ANTI-STALEMATE DECAY TIMER
        if ((cp->flags & MCPF_CallToArmsInUse) != 0 || tactics.counterattackActive) {
            tactics.lastMajorAttackTick = tick;
        }
        int minObsPwr = INT32_MAX;
        int maxObsPwr = 0;
        int seenContacts = 0;
        for (int i = 0; i < 16; ++i) {
            const auto &mem = tactics.enemyMemory[i];
            if (!mem.seen) continue;
            ++seenContacts;
            if (mem.observedPower > 0) {
                minObsPwr = std::min(minObsPwr, mem.observedPower);
                maxObsPwr = std::max(maxObsPwr, mem.observedPower);
            }
        }
        int refEnemyPwr = (seenContacts >= 2 && minObsPwr < INT32_MAX) ? minObsPwr : std::max(300, maxObsPwr);
        int ownPwr = bb.ownCombatPower;

        uint32_t sinceAttack = (tick >= tactics.lastMajorAttackTick) ? (tick - tactics.lastMajorAttackTick) : 0u;
        bool ironBastionSteamroller = (tactics.archetype == PlayerTactics::KeeperArchetype::IronBastion
                                       && bb.avgCombatLevelX10 >= 50 && bb.livingCombatCount >= 16);
        // v31.0 Wave E11-1: Prevent lanchesterHoldActive from paralyzing non-EarlyTempoSpike Keepers (82% of roster!)
        // once their Gambit reaches Trigger/Execute or they hold a healed 14+ army with >= 60k mana!
        bool bypassLanchester = (tactics.archetype == PlayerTactics::KeeperArchetype::TempoAggressor)
                                || ironBastionSteamroller
                                || (tactics.activeGambitPhase == PlayerTactics::GambitPhase::Trigger
                                    || tactics.activeGambitPhase == PlayerTactics::GambitPhase::Execute)
                                || (bb.livingCombatCount >= 14 && hasHeal && mana >= 60000)
                                || (tactics.activeGambit == PlayerTactics::GambitKind::EarlyTempoSpike
                                    && tactics.activeGambitPhase != PlayerTactics::GambitPhase::Completed);

        // Balanced Lanchester threshold 105% (was 115% hidden by the 77% arch=0 EarlyTempoSpike bug),
        // smoothly decaying to 100% after 3,000t idle.
        int reqPct = 105;
        if (bypassLanchester || (bb.livingCombatCount >= 16 && mana >= 120000)) {
            reqPct = 100;
        } else if (sinceAttack >= 3000u) {
            int decay = std::min(5, (int) ((sinceAttack - 3000u) / 200u));
            reqPct = std::max(100, 105 - decay);
        }
        tactics.lanchesterHoldActive = (!bypassLanchester && seenContacts > 0
                                        && ownPwr * 100 < refEnemyPwr * reqPct
                                        && bb.livingCombatCount < 20);
        tactics.stalemateBreakActive = (seenContacts > 0 && sinceAttack >= 3200u
                                        && bb.livingCombatCount >= 14 && stats.avgHpPercent >= 70
                                        && !tactics.situation.heartInDanger);

        // 5. Evaluate 4 Tempo Modes (StrangleMapControl / TimingPush / AsymmetricRisk / ExposedRear)
        PlayerTactics::TempoModeKind mode = PlayerTactics::TempoModeKind::Balanced;
        if (seenContacts > 0) {
            // Check ExposedRear: enemy visible army is sighted far (>=18 tiles) from a known enemy room
            bool exposedRear = false;
            if (bb.visibleEnemyCount >= 4 && tactics.influence.bestFlankScore >= 110) {
                int sep = std::max(std::abs((int) bb.nearestEnemyX - (int) tactics.influence.bestFlankX),
                                   std::abs((int) bb.nearestEnemyY - (int) tactics.influence.bestFlankY));
                if (sep >= 18) exposedRear = true;
            }
            if (exposedRear && bb.livingCombatCount >= 10) {
                mode = PlayerTactics::TempoModeKind::ExposedRear;
            } else if (ownPwr * 100 >= refEnemyPwr * 125 && bb.livingCombatCount >= 12) {
                mode = PlayerTactics::TempoModeKind::StrangleMapControl;
            } else if (tactics.observedEnemyFortCount <= 1 && bb.livingCombatCount >= 10
                       && stats.avgHpPercent >= 72 && hasHeal) {
                mode = PlayerTactics::TempoModeKind::TimingPush;
            } else if (ownPwr * 100 < refEnemyPwr * 78) {
                mode = PlayerTactics::TempoModeKind::AsymmetricRisk;
            }
        }
        // v28.0 Phase D2 (D2.3): Real 210t hysteresis on activeTempoMode + fix Heart-siege & Balanced ping-pong!
        // During heartInDanger SurvivalSiege owns priority anyway -> clamp mode to Balanced instead of thrashing.
        if (tactics.situation.heartInDanger) {
            mode = PlayerTactics::TempoModeKind::Balanced;
        }
        PlayerTactics::TempoModeKind prevTempoMode = tactics.activeTempoMode;
        bool allowModeSwitch = (mode == prevTempoMode)
                               || tactics.situation.heartInDanger
                               || (tick >= tactics.tempoModeLockUntilTick);
        if (!allowModeSwitch) {
            mode = prevTempoMode;
        } else if (mode != prevTempoMode) {
            tactics.activeTempoMode = mode;
            tactics.tempoModeLockUntilTick = (mode != PlayerTactics::TempoModeKind::Balanced)
                                             ? (tick + 210u)
                                             : (tick + 100u);
            if (tactics.lastTempoModeLogTick == 0u || tick < tactics.lastTempoModeLogTick
                || (tick - tactics.lastTempoModeLogTick) >= 60u) {
                tactics.lastTempoModeLogTick = tick;
                aiLog("[smart_ai] tempo-mode: player=%d tick=%u %s -> %s (ownPwr=%d refEnPwr=%d army=%d fort=%d)",
                      (int) cp->cplayer->f0_tagId, tick, tempoModeName(prevTempoMode), tempoModeName(mode),
                      ownPwr, refEnemyPwr, bb.livingCombatCount, tactics.observedEnemyFortCount);
            }
        }

        // 6. Set Single Canonical Veto Priority Level
        // Audit Fix (#2): Don't trigger SurvivalSiege on distant siegeAlarmActive when a dominant leader
        // (>=1.8x army & Heart safe) should stay on offense instead of resetting OpPlan to EmergencyDefense!
        bool dominantLeaderSafeHeart = (!tactics.situation.heartInDanger && bb.livingCombatCount >= 16
                                        && refEnemyPwr > 0 && ownPwr * 10 >= refEnemyPwr * 18);
        if (tactics.situation.heartInDanger || (tactics.siegeAlarmActive && !dominantLeaderSafeHeart)) {
            tactics.activePriority = PlayerTactics::TacticalPriority::SurvivalSiege;
        } else if (tactics.activeGambitPhase == PlayerTactics::GambitPhase::Execute) {
            tactics.activePriority = PlayerTactics::TacticalPriority::GambitExecution;
        } else if (mode != PlayerTactics::TempoModeKind::Balanced) {
            tactics.activePriority = PlayerTactics::TacticalPriority::TempoMode;
        } else {
            tactics.activePriority = PlayerTactics::TacticalPriority::ArchetypeBias;
        }
    }

    void recordHornySpearheadSummon(PlayerTactics &tactics, uint16_t targetX, uint16_t targetY, uint32_t tick) {
        tactics.hornySpearheadActive = true;
        tactics.hornySpearheadStartTick = tick;
        tactics.hornySpearheadX = targetX;
        tactics.hornySpearheadY = targetY;
    }

    // ========================================================================
    // v28.0 Phase F2 (#13): SafeEconomyBudget — O(100) staggered every 240t!
    // Strictly fair: subtracts mined briefing veins ONLY on isTileExplored || visGrid,
    // and in strict-fog NEVER triggers deficit mode before tick>=3000 && goldStallRecoveries>0!
    // ========================================================================
    void updateSafeEconomyBudget(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!cp || !cp->world || !cp->cplayer) return;
        uint16_t myTag = cp->cplayer->f0_tagId;
        uint32_t stagger = (uint32_t) (myTag * 53u) % 240u;
        // v28.0 Phase F8 (#21): Real per-player staggering (fixes unreachable dead stagger line!)
        if (tactics.safeEcoComputed && tick >= tactics.lastSafeEcoTick) {
            uint32_t elapsed = tick - tactics.lastSafeEcoTick;
            if (elapsed < 240u) return;
            if (((tick + stagger) % 240u) >= 60u && elapsed < 300u) return;
        }
        tactics.lastSafeEcoTick = tick;
        tactics.safeEcoComputed = true;

        int visW = 0, visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 2, 3, visW, visH);
        bool hasSafeGem = false;
        int safeGold = 0;
        int contestedGold = 0;

        if (patch::smart_ai::fairStaticMapBriefing() && !tactics.briefingGoldVeins.empty()) {
            for (const auto &gv : tactics.briefingGoldVeins) {
                bool knownLive = isTileExplored(tactics, (int) gv.x, (int) gv.y)
                                 || isGridCellVisible(visGrid, visW, visH, (int) gv.x, (int) gv.y);
                bool stillPresent = true;
                if (knownLive) {
                    dk2::MyMapElement *me = cp->world->v_getMapElem((int) gv.x, (int) gv.y);
                    stillPresent = me && (me->arr6DA4A8_idx == kTerrainGold || me->arr6DA4A8_idx == kTerrainGems);
                }
                if (!stillPresent) continue;
                bool dangerous = isTileInDigDangerZone(tactics, (int) gv.x, (int) gv.y, tick, 6)
                                 || (knownLive && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, (int) gv.x, (int) gv.y, 8) > 0);
                if (gv.ownHalf && !dangerous) {
                    if (gv.isGem) hasSafeGem = true;
                    else safeGold += gv.initGold;
                } else {
                    contestedGold += gv.isGem ? 50000 : gv.initGold;
                }
            }
        } else {
            // Strict-fog mode: scan strictly tactics.discoveredGoldAnchors (<= 64 entries).
            // v28.0 Phase F8 (#21): Refresh live tile terrain ONLY when isGridCellVisible (0% fog X-Ray!);
            // in dark fog, rely strictly on cached stillPresent / isGem from last visible observation!
            for (auto &da : tactics.discoveredGoldAnchors) {
                if (!cp->world->v_testCoordsInBounds_509090((uint32_t) da.x, (uint32_t) da.y)) continue;
                bool visNow = isGridCellVisible(visGrid, visW, visH, (int) da.x, (int) da.y);
                if (visNow) {
                    dk2::MyMapElement *me = cp->world->v_getMapElem((int) da.x, (int) da.y);
                    da.stillPresent = (me && (me->arr6DA4A8_idx == kTerrainGold || me->arr6DA4A8_idx == kTerrainGems));
                    da.isGem = (me && me->arr6DA4A8_idx == kTerrainGems);
                }
                if (!da.stillPresent) continue;
                bool dangerous = isTileInDigDangerZone(tactics, (int) da.x, (int) da.y, tick, 6)
                                 || (visNow && countFairEnemyCombatNearTile(cp, visGrid, visW, visH, (int) da.x, (int) da.y, 8) > 0);
                if (!dangerous) {
                    if (da.isGem) hasSafeGem = true;
                    else safeGold += 12000;
                } else {
                    contestedGold += da.isGem ? 50000 : 12000;
                }
            }
            // Also incrementally refresh strict-fog MapPassport hasLava / liquid ratio strictly on exploredGrid
            if (tactics.passport.computed && tactics.passport.mapW > 4 && tactics.passport.mapH > 4) {
                int sL = 0, liqL = 0, lavL = 0;
                for (int yy = 2; yy < tactics.passport.mapH - 2; yy += 4) {
                    for (int xx = 2; xx < tactics.passport.mapW - 2; xx += 4) {
                        if (!isTileExplored(tactics, xx, yy)) continue;
                        dk2::MyMapElement *meL = cp->world->v_getMapElem(xx, yy);
                        if (!meL) continue;
                        ++sL;
                        if (meL->arr6DA4A8_idx == kTerrainLava) { ++liqL; ++lavL; }
                        else if (meL->arr6DA4A8_idx == kTerrainWater) { ++liqL; }
                    }
                }
                if (sL >= 16) {
                    int lavPctL = (lavL * 100) / sL;
                    tactics.passport.lavaWaterRatioPct = (liqL * 100) / sL;
                    tactics.passport.hasLava = (lavL >= 8 && lavPctL >= 2);
                    tactics.passport.isIslandMap = (tactics.passport.lavaWaterRatioPct >= 18);
                }
            }
        }
        if (tactics.gemEconomyOnline) hasSafeGem = true;

        PlayerEconomyStats st = computePlayerEconomyStats(cp->world, cp->cplayer);
        int effWage = std::max(2000, st.totalWage);
        int64_t safeLiq = (int64_t) cp->cplayer->money + (int64_t) (hasSafeGem ? 500000 : safeGold);
        int runwayTenths = (int) std::min<int64_t>(999, (safeLiq * 10) / effWage);

        tactics.hasSafeGem = hasSafeGem;
        tactics.safeGoldRemaining = safeGold;
        tactics.contestedGoldRemaining = contestedGold;
        tactics.safePaydayRunwayTenths = runwayTenths;

        bool strictFogGuard = !patch::smart_ai::fairStaticMapBriefing()
                              && (tick < 3000u || tactics.goldStallRecoveries == 0);
        tactics.safeEcoDeficitMode = (!hasSafeGem && !strictFogGuard && runwayTenths < 25);
    }

    // ========================================================================
    // v28.0 Phase F2 (#11): SmartGemCap — dynamic hysteresis cap + MP-safe GameAction(41) untag!
    // ========================================================================
    void updateSmartGemCap(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick) {
        if (!cp || !cp->world || !cp->cplayer) return;
        RoomInventory inv;
        collectRoomInventory(cp, inv);
        PlayerEconomyStats st = computePlayerEconomyStats(cp->world, cp->cplayer);

        int paydayReserve = std::max(12000, st.totalWage * 2);
        int pendingBuild = 0;
        auto addIfNeeded = [&](uint8_t rt, int ownedRooms, int cost) {
            if (ownedRooms > 0) return;
            if (cp->cplayer->fun_4BAB20(rt) != 3) return;
            if (patch::smart_ai::isRoomBuildDisabled(cp, (int) rt)) return;
            if (tactics.roomBuildFailCount[rt] >= 2u) return;
            pendingBuild += cost;
        };
        addIfNeeded(CRoom_typeId_Library,     inv.library.rooms,    9600);
        addIfNeeded(CRoom_typeId_CombatPit,   inv.combatPit.rooms, 12000);
        addIfNeeded(CRoom_typeId_Workshop,    inv.workshop.rooms,   5400);
        // v28.0 Phase F8 (#33): True DK2 3x3 prices (Prison 6750, TortureRoom 13500), drop bloated +8000
        // Workshop 5x5 & perpetual +48000 Temple 5x5 that pinned stopCap to 95k so SmartGemCap actually fires!
        addIfNeeded(CRoom_typeId_Prison,      inv.prison.rooms,     6750);
        addIfNeeded(CRoom_typeId_TortureRoom, inv.torture.rooms,   13500);
        // v31.0 Wave E12-1: Graveyard auto-build removed (0 ROI in random30) -> no +18000 pendingBuild bloat!
        if (inv.combatPit.rooms > 0 && inv.combatPit.slabs < 25 && !tactics.pitExpandBlocked) pendingBuild += 8000;
        if (inv.library.rooms > 0 && inv.library.slabs < 25 && !tactics.libExpandBlocked) pendingBuild += 6000;
        bool templeAvailGem = (cp->cplayer->fun_4BAB20(CRoom_typeId_Temple) == 3
                               && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Temple)
                               && tactics.roomBuildFailCount[CRoom_typeId_Temple] < 2u);
        bool temple5x5Arch = (tactics.archetype == PlayerTactics::KeeperArchetype::DarkTemplar
                              || tactics.archetype == PlayerTactics::KeeperArchetype::ArcaneOverlord
                              || tactics.archetype == PlayerTactics::KeeperArchetype::GoldenTycoon);
        bool needs5x5Temple = false;
        if (templeAvailGem) {
            if (inv.temple.rooms == 0) {
                pendingBuild += 27000;
            } else if (inv.temple.slabs < 25 && temple5x5Arch && inv.combatPit.slabs >= 25
                       && st.combatCount >= 14 && st.avgLevelTenths >= 38) {
                pendingBuild += (25 - inv.temple.slabs) * 3000;
                needs5x5Temple = true;
            }
        }

        // v29.0 A11-19 + A12-12: Raise SmartGemCap to 82k ONLY for Temple-5x5 archetypes with finished Pit5x5 & Lv>=3.8!
        int maxGemCap = needs5x5Temple ? 82000 : 58000;
        int stopCap = std::clamp(paydayReserve + pendingBuild + 10000, 28000, maxGemCap);
        int resumeFloor = (stopCap * 65) / 100;
        tactics.gemStopCap = stopCap;
        tactics.gemResumeFloor = resumeFloor;

        int curMoney = cp->cplayer->money;
        int vaultGoldCap = inv.treasury.slabs * 3000 + 16000;
        bool vaultAlmostFull = (inv.treasury.rooms > 0 && curMoney >= (vaultGoldCap * 95) / 100);
        bool prevPaused = tactics.gemMiningPaused;
        if (tactics.paydayTight || curMoney <= resumeFloor) {
            tactics.gemMiningPaused = false;
        } else if (tactics.gemEconomyOnline && (curMoney >= stopCap || vaultAlmostFull)) {
            tactics.gemMiningPaused = true;
        }

        // v29.0 A11-19 (remark_gems): On transition true -> false, immediately re-tag safe adjacent Gems near gemSeam!
        if (!tactics.gemMiningPaused && prevPaused && cp->cplayer->taskStack
            && cp->cplayer->taskStack->numberOfFreeTasks > 16u
            && tactics.gemSeamX > 1 && tactics.gemSeamY > 1) {
            int mapWG = cp->world->v_getCMapWidth_508FA0();
            int mapHG = cp->world->v_getCMapHeight_508FB0();
            uint16_t myTagG = cp->cplayer->f0_tagId;
            int remarked = 0;
            for (int dy = -3; dy <= 3 && remarked < 6; ++dy) {
                for (int dx = -3; dx <= 3 && remarked < 6; ++dx) {
                    int gx = (int) tactics.gemSeamX + dx;
                    int gy = (int) tactics.gemSeamY + dy;
                    if (gx < 2 || gy < 2 || gx >= mapWG - 2 || gy >= mapHG - 2) continue;
                    dk2::MyMapElement *me = cp->world->v_getMapElem(gx, gy);
                    if (!me || me->arr6DA4A8_idx != kTerrainGems) continue;
                    if (hasTileDigTask(cp->cplayer, gx, gy)) continue;
                    if (isTileOrWorkPosInFiringZone(tactics, gx, gy, tick)) continue;
                    dk2::GameAction act{};
                    act.data1 = ((uint32_t) (uint16_t) gy << 16) | (uint16_t) gx;
                    act.data2 = act.data1;
                    act.actionKind = 40;
                    act.playerTagId = myTagG;
                    if (cp->world->callActionHandler(&act) != 0) ++remarked;
                }
            }
            if (remarked > 0) {
                aiLog("[smart_ai] smart-gem-cap: player=%d tick=%u RESUMED gem mining (remarked=%d gold=%d resume=%d)",
                      (int) myTagG, tick, remarked, curMoney, resumeFloor);
            }
        }

        // On transition false -> true, untag ONLY kTerrainGems in taskList[2] via MP-safe GameAction { actionKind = 41 }!
        if (tactics.gemMiningPaused && !prevPaused && cp->cplayer->taskStack) {
            std::vector<std::pair<uint16_t, uint16_t>> gemMarks;
            dk2::MyTask task{};
            if (cp->cplayer->taskStack->getTaskByListHeadIdx(2u, (char *) &task)) {
                int guard = 0;
                do {
                    if (cp->world->v_testCoordsInBounds_509090((uint32_t) task.positionX, (uint32_t) task.positionY)) {
                        dk2::MyMapElement *me = cp->world->v_getMapElem((int) task.positionX, (int) task.positionY);
                        if (me && me->arr6DA4A8_idx == kTerrainGems) {
                            gemMarks.push_back({task.positionX, task.positionY});
                        }
                    }
                } while (++guard < 128 && cp->cplayer->taskStack->getTaskByIdx(task.id, &task));
            }
            int untagged = 0;
            for (const auto &pt : gemMarks) {
                dk2::GameAction act{};
                act.data1 = ((uint32_t) pt.second << 16) | pt.first;
                act.data2 = act.data1;
                act.actionKind = 41;
                act.playerTagId = cp->cplayer->f0_tagId;
                if (cp->world->callActionHandler(&act) != 0) ++untagged;
            }
            if (untagged > 0) {
                aiLog("[smart_ai] smart-gem-cap: player=%d tick=%u PAUSED gem mining (untagged=%d gold=%d cap=%d resume=%d wage=%d)",
                      (int) cp->cplayer->f0_tagId, tick, untagged, curMoney, stopCap, resumeFloor, st.totalWage);
            }
        }
    }

    // ========================================================================
    // v28.0 Phase F2 (#12): AttackReadiness — top6AvgLv + countLv4Plus + expectedPowerByTick!
    // Zero heap allocs (int top6[6] on stack), cached per tick, shared by planFairAttack & tickSmartOffensiveCloser!
    // ========================================================================
    AttackReadinessEval evaluateAttackReadiness(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                                int observedEnemyPower, int oppConf, bool isGoodHero) {
        AttackReadinessEval ev;
        if (!cp || !cp->world || !cp->cplayer) return ev;
        uint32_t tick = cp->world->getGameTick();

        if (!tactics.attackReadyCacheValid || tactics.attackReadyCacheTick != tick) {
            int top6[6] = {0, 0, 0, 0, 0, 0};
            int nTop = 0;
            int lv4Plus = 0;
            int totalHp = 0;
            int combatCnt = 0;
            bool hasDarkAngelOrHorny = false;
            for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                if (!isLivingCombatCreature(c)) continue;
                ++combatCnt;
                totalHp += creatureHealthPercent(c);
                int lv = (int) c->level;
                if (lv >= 4) ++lv4Plus;
                if (c->typeId == 23u || c->typeId == 44u || isCreatureHornedReaper(cp->world, c)) {
                    hasDarkAngelOrHorny = true;
                }
                if (nTop < 6) {
                    top6[nTop++] = lv;
                } else {
                    int minI = 0;
                    for (int i = 1; i < 6; ++i) {
                        if (top6[i] < top6[minI]) minI = i;
                    }
                    if (lv > top6[minI]) top6[minI] = lv;
                }
            }
            int sumTop = 0;
            for (int i = 0; i < nTop; ++i) sumTop += top6[i];
            // v28.0 Phase F8 (#40): Pad missing top-6 slots with Lv1 (divide by 6, never nTop!) so 1 Lv4 fighter
            // never reports a fake 4.0 army average!
            int paddedTop6 = sumTop + std::max(0, 6 - nTop);
            int top6Tenths = (paddedTop6 * 10) / 6;
            int avgHp = (combatCnt > 0) ? (totalHp / combatCnt) : 100;

            bool healAvailOnMap = (cp->cplayer->fun_4BAFA0(kSpellHeal) == 2 || cp->cplayer->fun_4BAFA0(kSpellHeal) == 3);
            bool hasHeal = !healAvailOnMap || (cp->cplayer->fun_4BAFA0(kSpellHeal) == 3);
            int manaPct = (cp->cplayer->maxMana > 0)
                          ? (int) ((int64_t) cp->cplayer->mana * 100 / cp->cplayer->maxMana) : 0;

            auto arch = tactics.archetype;
            bool aggroArch = (arch == PlayerTactics::KeeperArchetype::TempoAggressor
                              || arch == PlayerTactics::KeeperArchetype::CrimsonAssassin
                              || arch == PlayerTactics::KeeperArchetype::ShadowRaider
                              || arch == PlayerTactics::KeeperArchetype::RiftTactician);
            bool lateArch = (arch == PlayerTactics::KeeperArchetype::GoldenTycoon
                             || arch == PlayerTactics::KeeperArchetype::ArcaneOverlord
                             || arch == PlayerTactics::KeeperArchetype::IronBastion
                             || arch == PlayerTactics::KeeperArchetype::DarkTemplar
                             || arch == PlayerTactics::KeeperArchetype::JuggernautTide);
            bool smallMap = (tactics.passport.computed && std::max(tactics.passport.mapW, tactics.passport.mapH) <= 58);

            // v28.0 Phase F9 (#50b) + v31.0 Wave E11-3: Keep lateArch scaling identity (40/4 vs Mid 38/4, Aggro 31/3)
            // without locking Rich archetypes passive at 44+4=48 while rivals strike at t=3600!
            int targetTenths = (aggroArch || smallMap) ? 31 : (lateArch ? 40 : 38);
            int reqLv4 = (aggroArch || smallMap) ? 3 : 4;

            // SafeEconomyBudget modifier: rich/gem maps push slightly higher spike; poor/depleted push earlier!
            if (tactics.hasSafeGem || tactics.safePaydayRunwayTenths >= 50) {
                targetTenths += 4;
            } else if (tactics.safeEcoDeficitMode || tactics.safePaydayRunwayTenths < 22) {
                targetTenths -= 8;
                reqLv4 = std::max(2, reqLv4 - 2);
            }

            // Smooth anti-passivity decay starting at t=3600 (fully lifted at stalemateBreak or t>=8400)
            if (tactics.stalemateBreakActive || tick >= 8400u) {
                targetTenths = 10;
                reqLv4 = 0;
            } else if (tick > 3600u) {
                int decay = (int) ((tick - 3600u) / 200u);
                targetTenths = std::max(18, targetTenths - decay);
                reqLv4 = std::max(1, reqLv4 - (decay / 5));
            }

            RoomInventory arInv;
            collectRoomInventory(cp, arInv);
            bool pitDisabled = (cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) != 3
                                || patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_CombatPit));
            bool ironBastionSteamroller = (arch == PlayerTactics::KeeperArchetype::IronBastion
                                           && top6Tenths >= 50 && combatCnt >= 16);
            bool levelSpikeOk = pitDisabled || hasDarkAngelOrHorny || ironBastionSteamroller
                                || (top6Tenths >= targetTenths && lv4Plus >= reqLv4);
            bool powerSpike = levelSpikeOk && (hasHeal || tick >= 6000u)
                              && manaPct >= 35 && avgHp >= 75;
            bool ready80 = pitDisabled || hasDarkAngelOrHorny
                           || (top6Tenths * 10 >= targetTenths * 8 && lv4Plus >= std::max(1, reqLv4 - 1));

            tactics.attackReadyCacheTick = tick;
            tactics.attackReadyCacheValid = true;
            tactics.attackReadyTop6LvTenths = top6Tenths;
            tactics.attackReadyLv4Plus = lv4Plus;
            tactics.attackReadyTargetTenths = targetTenths;
            tactics.attackReadyPowerSpike = powerSpike;
            tactics.attackReady80Pct = ready80;
            tactics.attackReadyHasHeal = hasHeal;
        }

        ev.top6LvTenths = tactics.attackReadyTop6LvTenths;
        ev.lv4Plus = tactics.attackReadyLv4Plus;
        ev.targetLvTenths = tactics.attackReadyTargetTenths;
        ev.powerSpikeReady = tactics.attackReadyPowerSpike;
        ev.ready80Pct = tactics.attackReady80Pct;
        ev.hasHeal = tactics.attackReadyHasHeal;

        // Honest lower floor for unseen enemy keeper army (calibrated in defenceFor() scale; NEVER overrides Good Heroes!)
        if (isGoodHero) {
            ev.estEnemyPower = std::max(350, observedEnemyPower);
        } else {
            int expectedByTick = 400 + (int) std::min<uint32_t>(tick / 3u, 1800u);
            if (oppConf < 55 || observedEnemyPower < 400) {
                ev.estEnemyPower = std::max(observedEnemyPower, expectedByTick);
            } else {
                ev.estEnemyPower = std::max(400, observedEnemyPower);
            }
        }
        return ev;
    }

    // ========================================================================
    // v28.0 Phase F2 (#17): SmartHeroFarming — CaptureMode vs KillMode + Hard Rush vs Ranged!
    // ========================================================================
    HeroFarmEval evaluateHeroFarmState(dk2::MyComputerPlayer *cp, PlayerTactics &tactics) {
        HeroFarmEval hf;
        if (!cp || !cp->world || !cp->cplayer) return hf;
        // v28.0 Phase F8 (#22): Per-tick cache (eliminates 12x redundant scans!) + filter 0xD8/0x4C/beingDragged
        // so imprisoned/unconscious Heroes in our Prison NEVER permanently lock captureMode/hardRushRanged!
        uint32_t tick = cp->world->getGameTick();
        if (tactics.heroFarmCacheValid && tactics.heroFarmCacheTick == tick) {
            hf.seen = tactics.heroFarmCacheSeen;
            hf.captureMode = tactics.heroFarmCacheCapture;
            hf.killMode = tactics.heroFarmCacheKill;
            hf.hardRushRanged = tactics.heroFarmCacheHardRush;
            hf.meleeCount = tactics.heroFarmCacheMelee;
            hf.rangedCount = tactics.heroFarmCacheRanged;
            return hf;
        }
        int visW = 0, visH = 0;
        const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, tactics, 3, 5, visW, visH);

        PlayerEconomyStats st = computePlayerEconomyStats(cp->world, cp->cplayer);
        int ownAvgLv = std::max(1, st.avgLevelTenths / 10);

        int sTierValuable = 0;
        int aTierValuable = 0;
        int totalVisibleHeroes = 0;
        int plGuardT1 = 0;
        for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardT1 < 32; ++plGuardT1) {
            auto *pl = (dk2::CPlayer *) getSceneObjectSafe(pTag);
            if (!pl) break;
            uint16_t nextP = pl->nextIdx;
            pTag = (nextP == pTag) ? 0u : nextP;
            if (pl->f0_tagId != dk2::g_goodPlayerId) continue;
            forEachOwnedCreatureSafe(pl, [&](dk2::CCreature *hc) -> bool {
                if (!hc || !hc->creatureData || hc->f3C_health <= 0) return true;
                if (isUnconsciousBody(hc) || hc->cstate.currentStateId == 0x4C) return true;
                if (hc->beingDragged != 0 || (hc->stateFlags & 0x00200001u) != 0u) return true;
                if (isEnemyHiddenOrCaptive(hc)) return true;
                int hx = (int) (hc->f16_pos.x >> 12);
                int hy = (int) (hc->f16_pos.y >> 12);
                if (!isGridCellVisible(visGrid, visW, visH, hx, hy)) return true;
                ++totalVisibleHeroes;
                uint8_t tid = hc->typeId;
                int lv = (int) hc->level;
                if (creatureDropRole(hc) == DropRole::RangedOrMagic) ++hf.rangedCount;
                else ++hf.meleeCount;

                bool isSTier = (tid == 19u /*Monk*/ || tid == 16u /*Wizard*/ || tid == 13u /*Knight*/
                                || tid == 15u /*Giant*/ || tid == 20u /*Fairy*/ || tid == 28u /*StoneKnight*/
                                || tid == 30u /*RoyalGuard*/ || isHeroBossCreature(hc));
                bool isATier = (tid == 17u /*Elf*/ || tid == 25u /*Guard*/ || tid == 18u /*Thief*/);
                if (isSTier && lv >= std::max(1, ownAvgLv - 2)) {
                    ++sTierValuable;
                } else if (isATier && lv >= std::max(1, ownAvgLv - 1)) {
                    ++aTierValuable;
                }
                return true;
            });
        }
        hf.seen = (totalVisibleHeroes > 0) || tactics.goodHeroesSeen;
        if (totalVisibleHeroes > 0) {
            hf.captureMode = (sTierValuable >= 1 || aTierValuable >= 2);
            hf.killMode = !hf.captureMode && (ownAvgLv >= 4);
            hf.hardRushRanged = (hf.rangedCount > 0 && (hf.meleeCount == 0 || hf.rangedCount >= hf.meleeCount * 2));
        } else if (tactics.goodHeroesSeen) {
            hf.captureMode = true;  // Default conservative capture if Good Heroes seen in memory
        }
        tactics.heroFarmCacheTick = tick;
        tactics.heroFarmCacheValid = true;
        tactics.heroFarmCacheSeen = hf.seen;
        tactics.heroFarmCacheCapture = hf.captureMode;
        tactics.heroFarmCacheKill = hf.killMode;
        tactics.heroFarmCacheHardRush = hf.hardRushRanged;
        tactics.heroFarmCacheMelee = hf.meleeCount;
        tactics.heroFarmCacheRanged = hf.rangedCount;
        return hf;
    }

    // ========================================================================
    // v28.0 Phase F2 (#15 & #16): Unified Room Gates (shared across all 3 builders!)
    // ========================================================================
    bool isPrisonWantedNow(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, const RoomInventory &inv, int money) {
        if (!cp || !cp->cplayer) return false;
        if (cp->cplayer->fun_4BAB20(CRoom_typeId_Prison) != 3
            || patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Prison)) {
            return false;
        }
        if (inv.prison.rooms > 0) return true;
        bool hasLibOk = hasLibraryOrUnavailable(cp, inv);
        bool hasTrainCore = (inv.combatPit.rooms > 0 || (!isCombatPitAvailableOnMap(cp) && inv.training.rooms > 0));
        // v29.0 A8-3 + Wave E16b-7: HeroCrusader wants early Prison once Library (or unavailable) + Pit/Training are up!
        if (tactics.archetype == PlayerTactics::KeeperArchetype::HeroCrusader
            && hasLibOk && hasTrainCore) {
            return true;
        }
        // 1. Live combat / open enemy contact / Siege
        if (hasRealCombatImpl(cp) || tactics.situation.heartInDanger || countSeenEnemyContacts(tactics) > 0) {
            return true;
        }
        // 2. Valuable Good Heroes discovered (CaptureMode!)
        HeroFarmEval hf = evaluateHeroFarmState(cp, tactics);
        if (hf.captureMode) return true;
        // 3. Pre-build Prison at ~80% AttackReadiness so it finishes (~400t) right before the first big fight!
        AttackReadinessEval ar = evaluateAttackReadiness(cp, tactics, 0, 0, false);
        if (ar.ready80Pct && hasLibOk && (inv.combatPit.rooms > 0 || inv.training.rooms > 0)) {
            return true;
        }
        // 4. Gold abundance once combat core (Library + Pit/Training + Workshop + Torture) is built
        bool coreBuilt = (hasLibOk && hasTrainCore
                          && inv.workshop.rooms > 0 && inv.torture.rooms > 0);
        if (coreBuilt && (money >= 25000 || tactics.hasSafeGem)) return true;
        return false;
    }

    bool isTrainingRoomWantedNow(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics, const RoomInventory &inv, int money) {
        (void) tactics;
        if (!cp || !cp->cplayer) return false;
        if (cp->cplayer->fun_4BAB20(CRoom_typeId_unk_7) != 3
            || patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_unk_7)) {
            return false;
        }
        // v29.0 A14-0c + Wave E16b-7: Pure vanilla DK2 Training Room is NEVER built by Smart AI when CombatPit is
        // available on the map (CombatPit is free, faster, and levels to Lv8!). Keep a clean fallback
        // ONLY for custom/campaign maps where CombatPit is disabled (and work even on No-Library maps!).
        if (isCombatPitAvailableOnMap(cp)) return false;
        return (hasLibraryOrUnavailable(cp, inv) && money >= 6000);
    }

}  // namespace patch::smart_ai::detail

// ============================================================================
// v27.0 Wave 2: Breach Orchestrator (Feint & Pincer + Horny Spearhead!)
// Strictly obeys DK2 engine limits:
//  - 1 CTA flag limit: Feint uses proxy-drop 3-4 tanks without CTA -> CTA shifts to flank!
//  - Horny Spearhead: dynamically releases army CTA when visGrid confirms enemy door
//    destroyed/opened (or upper timeout 200t), NEVER a blind 40-60t timer!
// ============================================================================
char patch::smart_ai::tickActiveBreachFollowThrough(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    syncMapState();
    PlayerTactics *tactics = findTactics(cp);
    if (!tactics || (!tactics->hornySpearheadActive && !tactics->feintActive)) {
        return tendancySpeedLeft;
    }
    uint32_t tick = cp->world->getGameTick();
    if (isPeaceTruceActive(tick)) return tendancySpeedLeft;
    if (tactics->situation.heartInDanger || tactics->backstabDefenseUntilTick > tick) {
        tactics->feintActive = false;
        tactics->hornySpearheadActive = false;
        return tendancySpeedLeft;
    }

    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    uint16_t myTag = cp->cplayer->f0_tagId;

    // ------------------------------------------------------------------------
    // BREACH A: Horny Spearhead Follow-Through (dynamic door-down / 70t CTA — v29.0 A16-24!)
    // P0 #4: Matching r<=6 door/trap check; keep hornySpearheadActive alive until CTA succeeds or timeout!
    // ------------------------------------------------------------------------
    if (tactics->hornySpearheadActive) {
        uint32_t age = (tick >= tactics->hornySpearheadStartTick) ? (tick - tactics->hornySpearheadStartTick) : 0u;
        if (age > 130u) {
            tactics->hornySpearheadActive = false;
        } else if (age >= 25u && (cp->flags & MCPF_CallToArmsInUse) == 0) {
            int visW = 0, visH = 0;
            const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
            bool enemyDoorStillBlocking = hasVisibleEnemyDoorOrTrapInBox(
                cp, visGrid, visW, visH, (int) tactics->hornySpearheadX, (int) tactics->hornySpearheadY, 6, true);
            if (!enemyDoorStillBlocking || age >= 70u) {
                if (cp->cplayer->fun_4BAFA0(kSpellCallToArms) == 3) {
                    tactics->fairCtaTargetX = tactics->hornySpearheadX;
                    tactics->fairCtaTargetY = tactics->hornySpearheadY;
                    tactics->breachCtaDispatching = true;
                    char afterCta = patch::smart_ai::tickFairCallToArmsStart(cp, tendancySpeedLeft);
                    tactics->breachCtaDispatching = false;
                    if (afterCta < tendancySpeedLeft) {
                        tactics->hornySpearheadActive = false;
                        if (!tactics->fairCtaIsDefense) {
                            tactics->lastMajorAttackTick = tick;
                            aiLog("[smart_ai] breach-horny-spearhead: player=%d tick=%u GO at (%u,%u) age=%ut doorCleared=%d",
                                  (int) myTag, tick, (unsigned) tactics->hornySpearheadX,
                                  (unsigned) tactics->hornySpearheadY, age, (int) !enemyDoorStillBlocking);
                        }
                        return afterCta;
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // BREACH B: Feint & Pincer Breach (1-CTA safe! Strictly army >= 15)
    // P0 #3: 80t staging window, NEVER clear feintActive before CTA actually fires!
    // ------------------------------------------------------------------------
    if (tactics->feintActive) {
        uint32_t fAge = (tick >= tactics->feintStartTick) ? (tick - tactics->feintStartTick) : 0u;
        if (fAge > 120u) {
            tactics->feintActive = false;
            aiLog("[smart_ai] breach-feint-pincer: player=%d tick=%u expired without Phase-2 CTA (flank=(%u,%u) mana=%d ctaInUse=%d)",
                  (int) myTag, tick, (unsigned) tactics->feintFlankX, (unsigned) tactics->feintFlankY,
                  cp->cplayer->mana, (int) ((cp->flags & MCPF_CallToArmsInUse) != 0));
        } else if (fAge >= 45u && (cp->flags & MCPF_CallToArmsInUse) == 0
                   && cp->cplayer->fun_4BAFA0(kSpellCallToArms) == 3) {
            tactics->fairCtaTargetX = tactics->feintFlankX;
            tactics->fairCtaTargetY = tactics->feintFlankY;
            tactics->breachCtaDispatching = true;
            char afterCta = patch::smart_ai::tickFairCallToArmsStart(cp, tendancySpeedLeft);
            tactics->breachCtaDispatching = false;
            if (afterCta < tendancySpeedLeft) {
                tactics->feintActive = false;
                if (!tactics->fairCtaIsDefense) {
                    tactics->lastMajorAttackTick = tick;
                    aiLog("[smart_ai] breach-feint-pincer: player=%d tick=%u PHASE-2 FLANK CTA (%u,%u) after %ut front feint (%u,%u)",
                          (int) myTag, tick, (unsigned) tactics->feintFlankX, (unsigned) tactics->feintFlankY,
                          fAge, (unsigned) tactics->feintFrontX, (unsigned) tactics->feintFrontY);
                }
                return afterCta;
            }
            // v28.0 Phase F11 (#56) + A14-16: Fallback CTA attempt on front vector at fAge >= 90t
            if (fAge >= 90u && tactics->feintFrontX > 2u && tactics->feintFrontY > 2u
                && !isCtaTargetBlocked(*tactics, tactics->feintFrontX, tactics->feintFrontY, tick)) {
                tactics->fairCtaTargetX = tactics->feintFrontX;
                tactics->fairCtaTargetY = tactics->feintFrontY;
                tactics->breachCtaDispatching = true;
                char afterFront = patch::smart_ai::tickFairCallToArmsStart(cp, tendancySpeedLeft);
                tactics->breachCtaDispatching = false;
                if (afterFront < tendancySpeedLeft) {
                    tactics->feintActive = false;
                    if (!tactics->fairCtaIsDefense) {
                        tactics->lastMajorAttackTick = tick;
                        aiLog("[smart_ai] breach-feint-pincer: player=%d tick=%u PHASE-2 FRONT-FALLBACK CTA (%u,%u) after %ut",
                              (int) myTag, tick, (unsigned) tactics->feintFrontX, (unsigned) tactics->feintFrontY, fAge);
                    }
                    return afterFront;
                }
            }
        }
        return tendancySpeedLeft;
    }
    return tendancySpeedLeft;
}

char patch::smart_ai::tickSmartBreachOrchestrator(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
    if ((cp->flags2 & MCPF2_NeverAttack) != 0) return tendancySpeedLeft;
    syncMapState();
    PlayerTactics *tactics = findOrCreateTactics(cp);
    if (!tactics) return tendancySpeedLeft;
    uint32_t tick = cp->world->getGameTick();
    if (isPeaceTruceActive(tick)) return tendancySpeedLeft;
    if (tactics->situation.heartInDanger) {
        tactics->feintActive = false;
        tactics->hornySpearheadActive = false;
        return tendancySpeedLeft;
    }
    // v29.0 Stage 0 (#22): Unconditionally return active Breach follow-through (never fall through to BREACH C),
    // and guard BRAND-NEW Feints during SurvivalSiege right before BREACH C!
    if (tactics->hornySpearheadActive || tactics->feintActive) {
        return tickActiveBreachFollowThrough(cp, tendancySpeedLeft);
    }
    if (tactics->activePriority == PlayerTactics::TacticalPriority::SurvivalSiege) {
        return tendancySpeedLeft;
    }
    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    uint16_t myTag = cp->cplayer->f0_tagId;

    // ------------------------------------------------------------------------
    // v29.0 A14-17 + A15+-1 + v30.0 Wave E16-P0-1: Strictly fair (visGrid-only via enemyMemory!) Anti-Bunker
    // Economic Strangle comparing real Crystal HP (CObject typeId==0x0D) against real refMaxHeartHp (85%)!
    const PlayerTactics::BeliefBlackboard &bb = refreshBeliefBlackboard(cp, *tactics);
    {
        int defaultMaxHeartHp = (tactics->initialHeartHealth > 0)
                                ? tactics->initialHeartHealth
                                : ((dk2::g_pObj6F2550 && dk2::g_pObj6F2550->f3FB > 0) ? dk2::g_pObj6F2550->f3FB : 4000);
        bool anyEnemyHeartHealthy = false;
        int bestEnemyArmy = 0, bestEnemyMaxLv = 1;
        for (int i = 0; i < 16; ++i) {
            const auto &mem = tactics->enemyMemory[i];
            if (!mem.seen) continue;
            int memObsCombat = mem.obsMelee + mem.obsRanged + mem.obsMagic;
            if (memObsCombat > bestEnemyArmy) bestEnemyArmy = memObsCombat;
            if (mem.obsMaxLevel > bestEnemyMaxLv) bestEnemyMaxLv = mem.obsMaxLevel;
            if (mem.hasDiscoveredHeart) {
                int refMaxHeartHp = (mem.lastSeenHeartMaxHealth > 0) ? mem.lastSeenHeartMaxHealth : defaultMaxHeartHp;
                int hp85Threshold = (int) ((int64_t) std::max(1, refMaxHeartHp) * 85 / 100);
                if (mem.lastSeenHeartTick == 0u || mem.lastSeenHeartHealth >= hp85Threshold) {
                    anyEnemyHeartHealthy = true;
                }
            }
        }
        int estEnemyAvgLv10 = std::max(10, bestEnemyMaxLv * 7);
        bool decisiveOvermatch = (bb.livingCombatCount >= std::max(14, bestEnemyArmy * 14 / 10)
                                  && bb.avgCombatLevelX10 >= estEnemyAvgLv10 + 12);
        bool hasUncapturedPoi = false;
        if (tactics->repeatedPushStallCount >= 2u && anyEnemyHeartHealthy && !decisiveOvermatch) {
            int visWSt = 0, visHSt = 0;
            const std::vector<uint8_t> &visSt = getFairVisibilityGrid(cp, *tactics, 3, 5, visWSt, visHSt);
            for (const auto &poi : tactics->briefingPois) {
                if (poi.kind == PlayerTactics::StaticPoi::kPortal
                    || poi.kind == PlayerTactics::StaticPoi::kNeutralRoom
                    || poi.kind == PlayerTactics::StaticPoi::kManaVault) {
                    if (!isTileExplored(*tactics, poi.x, poi.y)) {
                        hasUncapturedPoi = true;
                        break;
                    }
                    if (isGridCellVisible(visSt, visWSt, visHSt, poi.x, poi.y)) {
                        dk2::MyMapElement *pme = cp->world->v_getMapElem(poi.x, poi.y);
                        if (pme && (pme->_playerIdFFF & 0x0FFFu) != myTag) {
                            hasUncapturedPoi = true;
                            break;
                        }
                    }
                }
            }
        }
        if (tactics->chokeStrangleActive) {
            if (tick >= tactics->chokeStrangleUntilTick || decisiveOvermatch || !anyEnemyHeartHealthy) {
                tactics->chokeStrangleActive = false;
                tactics->repeatedPushStallCount = 0u;
            }
        } else if (tactics->repeatedPushStallCount >= 2u && anyEnemyHeartHealthy && hasUncapturedPoi
                   && !decisiveOvermatch && tick >= tactics->chokeStrangleCooldownUntil) {
            tactics->chokeStrangleActive = true;
            tactics->chokeStrangleUntilTick = tick + 1200u;
            tactics->chokeStrangleCooldownUntil = tick + 1800u;
            aiLog("[smart_ai] anti-bunker-strangle: player=%d tick=%u ACTIVATED (1200t, stalls=%u army=%d avgLv=%.1f)",
                  (int) myTag, tick, (unsigned) tactics->repeatedPushStallCount,
                  bb.livingCombatCount, bb.avgCombatLevelX10 * 0.1f);
        }
    }

    // ------------------------------------------------------------------------
    // v29.0 A14-15 + A15+-2: Strictly fair (visGrid-only!), walk-verified Split-Push Mini-Raid without CTA!
    // Cooldown 900t (600t during chokeStrangle), army >= 14, single computeLocalWalkDist(rx,ry,12) per room!
    uint32_t splitCd = tactics->chokeStrangleActive ? 600u : 900u;
    bool mainClashActive = ((cp->flags & MCPF_CallToArmsInUse) != 0)
                           || (tactics->lastFightAnchorTick > 0u && tick >= tactics->lastFightAnchorTick
                               && (tick - tactics->lastFightAnchorTick) <= 180u);
    if (tick >= 3600u && mainClashActive && bb.livingCombatCount >= 14 && tendancySpeedLeft >= 2
        && (tactics->lastSplitPushTick == 0u || tick < tactics->lastSplitPushTick
            || (tick - tactics->lastSplitPushTick) >= splitCd)) {
        int mainX = ((cp->flags & MCPF_CallToArmsInUse) != 0) ? (cp->callToArmsPos.x >> 12) : (int) tactics->lastFightAnchorX;
        int mainY = ((cp->flags & MCPF_CallToArmsInUse) != 0) ? (cp->callToArmsPos.y >> 12) : (int) tactics->lastFightAnchorY;
        if (mainX > 2 && mainY > 2) {
            int visWS = 0, visHS = 0;
            const std::vector<uint8_t> &visS = getFairVisibilityGrid(cp, *tactics, 3, 5, visWS, visHS);
            uint16_t tgtX = 0u, tgtY = 0u;
            uint16_t dropBaseX = 0u, dropBaseY = 0u;
            int bestRaidSc = INT32_MIN;
            int plGuardT2 = 0;
            for (uint16_t pTag = cp->world->playerList.allocatedList; pTag != 0 && plGuardT2 < 32; ++plGuardT2) {
                dk2::CPlayer *other = (dk2::CPlayer *) getSceneObjectSafe(pTag);
                if (!other) break;
                uint16_t nextP = other->nextIdx;
                pTag = (nextP == pTag) ? 0u : nextP;
                if (other == cp->cplayer || other->status != 0 || !isHostileKeeperId(cp, other->f0_tagId)) continue;
                uint16_t rTag = other->roomList;
                for (int rg = 0; rg < 96 && isValidRoomTag(rTag); ++rg) {
                    dk2::CRoom *rm = (dk2::CRoom *) dk2::sceneObjects[rTag];
                    uint16_t nextR = rm->playerRoomListNodeY;
                    if (!rm->destroyed && !rm->beingDeleted && rm->size >= 4u
                        && rm->typeId != CRoom_typeId_DungeonHeart
                        && rm->typeId != CRoom_typeId_WoodenBridge && rm->typeId != CRoom_typeId__StoneBridge) {
                        int rx = (int) rm->centrePos.x, ry = (int) rm->centrePos.y;
                        // Strictly live visGrid visibility (centrePos or firstSlab) — ZERO fog-of-war leaks!
                        bool fairlyVisibleRoom = isGridCellVisible(visS, visWS, visHS, rx, ry);
                        if (!fairlyVisibleRoom && rm->firstSlab.x >= 2 && rm->firstSlab.y >= 2
                            && isGridCellVisible(visS, visWS, visHS, (int) rm->firstSlab.x, (int) rm->firstSlab.y)) {
                            rx = (int) rm->firstSlab.x;
                            ry = (int) rm->firstSlab.y;
                            fairlyVisibleRoom = true;
                        }
                        int distMain = std::max(std::abs(rx - mainX), std::abs(ry - mainY));
                        if (distMain >= 12 && fairlyVisibleRoom) {
                            // Require <= 2 visible hostile combat creatures within r<=10!
                            int nearEn = 0;
                            for (dk2::CCreature *ec : safeOwnedCreatures(other)) {
                                if (!isLivingCombatCreature(ec) || isUnconsciousBody(ec) || isEnemyHiddenOrCaptive(ec)) continue;
                                int ex = (int) (ec->f16_pos.x >> 12), ey = (int) (ec->f16_pos.y >> 12);
                                if (std::max(std::abs(ex - rx), std::abs(ey - ry)) <= 10
                                    && isGridCellVisible(visS, visWS, visHS, ex, ey)) {
                                    ++nearEn;
                                }
                            }
                            if (nearEn <= 2) {
                                // Compute local walk distance ONCE per candidate room (verifies real open path
                                // from drop tile (tx,ty) to target (rx,ry) without walls, lava, or locked doors!)
                                const uint8_t *raidWalk = computeLocalWalkDist(cp, *tactics, rx, ry, 12);
                                uint16_t fx = 0u, fy = 0u;
                                int bestDropD = 999;
                                for (int dy = -9; dy <= 9; ++dy) {
                                    for (int dx = -9; dx <= 9; ++dx) {
                                        int tx = rx + dx, ty = ry + dy;
                                        if (tx < 2 || ty < 2 || tx >= mapW - 2 || ty >= mapH - 2) continue;
                                        uint8_t wd = sampleLocalWalkDist(raidWalk, rx, ry, tx, ty);
                                        if (wd > 12u || (int) wd >= bestDropD) continue;
                                        dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                                        if (me && (me->_playerIdFFF & 0x0FFFu) == myTag
                                            && isTerrainWalkableFloor(cp->world->v_f70_508DD0_getTerrainDataObj(me->arr6DA4A8_idx))
                                            && countFairEnemyCombatNearTile(cp, visS, visWS, visHS, tx, ty, 4) == 0) {
                                            bestDropD = (int) wd;
                                            fx = (uint16_t) tx; fy = (uint16_t) ty;
                                        }
                                    }
                                }
                                if (bestDropD < 999) {
                                    int sc = (rm->typeId == CRoom_typeId_Entrance ? 300
                                              : (rm->typeId == CRoom_typeId_Library ? 260
                                                 : (rm->typeId == CRoom_typeId_Treasury ? 240 : 180)))
                                             - nearEn * 80 + std::min(distMain, 35) * 4;
                                    if (sc > bestRaidSc) {
                                        bestRaidSc = sc;
                                        tgtX = (uint16_t) rx; tgtY = (uint16_t) ry;
                                        dropBaseX = fx; dropBaseY = fy;
                                    }
                                }
                            }
                        }
                    }
                    if (nextR == rTag) break;
                    rTag = nextR;
                }
            }
            if (tgtX > 0u) {
                dk2::CCreature *raiders[3] = {};
                int rCnt = 0;
                int maxRaiders = std::min<int>(3, (int) tendancySpeedLeft);
                for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
                    if (rCnt >= maxRaiders) break;
                    if (!isLivingCombatCreature(c) || isWorker(c) || isCreatureHornedReaper(cp->world, c)) continue;
                    if (c->level < 4 || creatureHealthPercent(c) < 85 || c->isInBattleFlag != 0) continue;
                    // v30.0 Wave E15-P1-10 (BUG-S8-02): Full state/drop-stun/recovery guards in split-push-raid!
                    if (isUnconsciousBody(c) || isHeldCaptiveByEnemy(cp->cplayer, c)
                        || (c->stateFlags & 0x00200001u) != 0 || c->cstate.currentStateId == 0x4C
                        || c->lastDroppedCounter < 50u
                        || wasTagOnCooldown(tactics->combatMicroCooldowns, 64, c->f0_tagId, tick, 45u)
                        || isWoundedRecoveryActive(cp, c)) continue;
                    if (!c->_belongsTo((int16_t) myTag) || cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
                    if (isProtectedResearcher(cp, c) || isProtectedWorkshopCrafter(cp, c)) continue;
                    // Correct DK2 creature typeIds: Mistress=4, DarkElf=6, Vampire=8, Salamander=11, BlackKnight=22, Rogue=24!
                    bool fastRaider = (c->typeId == 4u || c->typeId == 6u || c->typeId == 8u
                                       || c->typeId == 11u || c->typeId == 22u || c->typeId == 24u);
                    if (!fastRaider) continue;
                    raiders[rCnt++] = c;
                }
                if (rCnt >= 2) {
                    int droppedR = 0;
                    tactics->splitRaidTags[0] = tactics->splitRaidTags[1] = tactics->splitRaidTags[2] = 0u;
                    for (int ri = 0; ri < rCnt && tendancySpeedLeft > 0; ++ri) {
                        uint16_t dx = 0u, dy = 0u;
                        if (findValidDropTileAroundPoint(cp->world, myTag, raiders[ri], dropBaseX, dropBaseY, 3, dx, dy)
                            && safeMoveCreatureToTile(cp, raiders[ri], dx, dy, "split-push-raider")) {
                            recordTagCooldown(tactics->combatMicroCooldowns, 64,
                                              tactics->combatMicroCooldownNext, raiders[ri]->f0_tagId, tick, true);
                            recordTagCooldown(tactics->sniperDropImmunity,
                                              tactics->sniperDropImmunityNext, raiders[ri]->f0_tagId, tick, true);
                            tactics->splitRaidTags[droppedR++] = raiders[ri]->f0_tagId;
                            --tendancySpeedLeft;
                        }
                    }
                    if (droppedR >= 2) {
                        // Also drop 1 free Imp right beside raiders to capture the enemy room immediately (if budget remains)!
                        for (dk2::CCreature *ic : safeOwnedCreatures(cp->cplayer)) {
                            if (tendancySpeedLeft <= 0) break;
                            if (!ic || !isWorker(ic) || ic->f3C_health <= 0 || ic->isInBattleFlag != 0) continue;
                            if (ic->carryingId != 0 || ic->draggingId != 0 || cp->cplayer->hasThingInHand(ic->f0_tagId)) continue;
                            uint16_t idx = 0u, idy = 0u;
                            if (findValidDropTileAroundPoint(cp->world, myTag, ic, dropBaseX, dropBaseY, 3, idx, idy)
                                && safeMoveCreatureToTile(cp, ic, idx, idy, "split-push-imp")) {
                                rememberImpMove(*tactics, ic->f0_tagId, tick, true, 120);
                                --tendancySpeedLeft;
                                break;
                            }
                        }
                        tactics->lastSplitPushTick = tick;
                        tactics->splitRaidUntilTick = tick + 360u;
                        tactics->splitTargetX = tgtX;
                        tactics->splitTargetY = tgtY;
                        aiLog("[smart_ai] split-push-raid: player=%d tick=%u dropped=%d fast Lv4+ raiders at (%u,%u) targeting (%u,%u) while main=(%d,%d)",
                              (int) myTag, tick, droppedR, (unsigned) dropBaseX, (unsigned) dropBaseY,
                              (unsigned) tgtX, (unsigned) tgtY, mainX, mainY);
                        return tendancySpeedLeft;
                    }
                }
            }
        }
    }

    // ------------------------------------------------------------------------
    // BREACH C: Initiate Feint & Pincer (v29.0 A14-16: mana>=20k, army>=10, flank>=9 or fresh flank dig, CD 1500t!)
    bool hasFreshFlankDig = (tactics->flankCommitX > 2 && tactics->flankCommitY > 2);
    bool hornyImminent = (isHornyManaBankingActive(cp, tactics, tick) && cp->cplayer->mana >= 80000);
    bool wantFeint = (tactics->stalemateBreakActive
                      || tactics->chokeStrangleActive
                      || hasFreshFlankDig
                      || tactics->activeOpPlan == PlayerTactics::OpPlan::FlankProbe
                      || tactics->activeOpPlan == PlayerTactics::OpPlan::PressAdvantage
                      || (tactics->activeGambit == PlayerTactics::GambitKind::FlankVectorShift
                          && tactics->activeGambitPhase == PlayerTactics::GambitPhase::Execute)
                      || tactics->activeTempoMode == PlayerTactics::TempoModeKind::ExposedRear)
                     && !hornyImminent
                     && cp->cplayer->fun_4BAFA0(kSpellCallToArms) == 3
                     && tactics->backstabDefenseUntilTick <= tick
                     && cp->cplayer->mana >= 20000
                     && bb.livingCombatCount >= 10
                     && tactics->situation.avgHpPct >= 72
                     && tendancySpeedLeft >= 2
                     && (cp->flags & MCPF_CallToArmsInUse) == 0
                     && cp->cannotAttackCounter == 0
                     && (tactics->lastFeintTick == 0u || tick < tactics->lastFeintTick
                         || (tick - tactics->lastFeintTick) >= 1500u);
    if (!wantFeint || !tactics->influence.valid) return tendancySpeedLeft;

    // Pick a high-threat front contact and a distinct (>=9 tiles away, angle>=55deg or fresh flank dig) flank!
    int frontX = 0, frontY = 0;
    int maxFrontThr = 0;
    for (int i = 0; i < 16; ++i) {
        const auto &mem = tactics->enemyMemory[i];
        if (!mem.seen) continue;
        int ex = mem.hasDiscoveredHeart ? (int) mem.discoveredHeartX
                 : (mem.hasDiscoveredRoom ? (int) mem.discoveredRoomX : (int) mem.lastContactX);
        int ey = mem.hasDiscoveredHeart ? (int) mem.discoveredHeartY
                 : (mem.hasDiscoveredRoom ? (int) mem.discoveredRoomY : (int) mem.lastContactY);
        int thr = sampleInfluenceThreat(*tactics, ex, ey);
        if (thr >= maxFrontThr && ex > 2 && ey > 2) {
            maxFrontThr = thr;
            frontX = ex;
            frontY = ey;
        }
    }
    uint16_t flankX = 0, flankY = 0;
    int flankSc = 0;
    bool gotFlank = (frontX > 0 && findBestVulnerabilityFlankTarget(*tactics, frontX, frontY, 9, flankX, flankY, flankSc));
    if (!gotFlank && frontX > 0 && hasFreshFlankDig) {
        int df = std::max(std::abs((int) tactics->flankCommitX - frontX), std::abs((int) tactics->flankCommitY - frontY));
        if (df >= 9) {
            flankX = (uint16_t) tactics->flankCommitX;
            flankY = (uint16_t) tactics->flankCommitY;
            flankSc = 200;
            gotFlank = true;
        }
    }
    if (!gotFlank) {
        return tendancySpeedLeft;
    }

    // v27.0 Forensic Fix (#1): Verify flankX/flankY (or an approach tile within r<=4) is OPENLY REACHABLE
    // via visGrid BEFORE dropping Phase-1 decoys! Lifts Feint Phase-1 -> Phase-2 conversion from 9.5% -> 60%+!
    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, flankX, flankY)
        || isCtaTargetBlocked(*tactics, flankX, flankY, tick)) {
        bool foundOpen = false;
        int bestDist = INT32_MAX;
        uint16_t openX = 0, openY = 0;
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                int nx = (int) flankX + dx, ny = (int) flankY + dy;
                if (nx < 2 || ny < 2 || nx >= mapW - 2 || ny >= mapH - 2) continue;
                int d = std::abs(dx) + std::abs(dy);
                if (d >= bestDist) continue;
                if (!isCtaTargetBlocked(*tactics, (uint16_t) nx, (uint16_t) ny, tick)
                    && isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) nx, (uint16_t) ny)) {
                    bestDist = d;
                    openX = (uint16_t) nx;
                    openY = (uint16_t) ny;
                    foundOpen = true;
                }
            }
        }
        if (!foundOpen) return tendancySpeedLeft;
        flankX = openX;
        flankY = openY;
    }

    // Audit Fix (3.5): Pre-collect decoy tanks FIRST and drop ONLY if >= 2 ready tanks exist (zero 1-tank suicide!)
    dk2::CCreature *decoys[3] = {};
    uint16_t decoyX[3] = {};
    uint16_t decoyY[3] = {};
    int decoyCount = 0;
    int maxDrop = std::min<int>(3, (int) tendancySpeedLeft);
    for (dk2::CCreature *c : safeOwnedCreatures(cp->cplayer)) {
        if (decoyCount >= maxDrop) break;
        if (!isLivingCombatCreature(c) || isWorker(c) || isCreatureHornedReaper(cp->world, c)) continue;
        if (creatureDropRole(c) != DropRole::Melee) continue;
        if (creatureHealthPercent(c) < 82) continue;
        // v30.0 Wave E15-P1-10 (BUG-S8-02): Full state/drop-stun/recovery guards in feint-front-decoy!
        if (c->isInBattleFlag != 0 || isUnconsciousBody(c) || isHeldCaptiveByEnemy(cp->cplayer, c)
            || (c->stateFlags & 0x00200001u) != 0 || c->cstate.currentStateId == 0x4C
            || c->lastDroppedCounter < 50u
            || wasTagOnCooldown(tactics->combatMicroCooldowns, 64, c->f0_tagId, tick, 45u)
            || isWoundedRecoveryActive(cp, c)) continue;
        if (!c->_belongsTo((int16_t) myTag) || cp->cplayer->hasThingInHand(c->f0_tagId)) continue;
        if (isProtectedResearcher(cp, c) || isProtectedWorkshopCrafter(cp, c)) continue;
        uint16_t dx = 0, dy = 0;
        if (findValidDropTileAroundPoint(cp->world, myTag, c, (uint16_t) frontX, (uint16_t) frontY, 7, dx, dy)) {
            decoys[decoyCount] = c;
            decoyX[decoyCount] = dx;
            decoyY[decoyCount] = dy;
            ++decoyCount;
        }
    }
    if (decoyCount < 2) return tendancySpeedLeft;
    // P0 #3: Verify actual decoy drop tile is genuinely separated (>=10 tiles) from the flank target!
    if (std::max(std::abs((int) decoyX[0] - (int) flankX), std::abs((int) decoyY[0] - (int) flankY)) < 10) {
        uint16_t altFX = 0, altFY = 0;
        int altSc = 0;
        if (findBestVulnerabilityFlankTarget(*tactics, (int) decoyX[0], (int) decoyY[0], 10, altFX, altFY, altSc)
            && isTileReachableByOpenGrid(cp, visGrid, visW, visH, altFX, altFY)) {
            flankX = altFX;
            flankY = altFY;
            flankSc = altSc;
        } else {
            return tendancySpeedLeft;
        }
    }

    uint16_t dropX = decoyX[0], dropY = decoyY[0];
    int dropped = 0;
    for (int di = 0; di < decoyCount && tendancySpeedLeft > 0; ++di) {
        if (safeMoveCreatureToTile(cp, decoys[di], decoyX[di], decoyY[di], "feint-front-decoy")) {
            recordTagCooldown(tactics->combatMicroCooldowns, 64,
                              tactics->combatMicroCooldownNext, decoys[di]->f0_tagId, tick, true);
            recordTagCooldown(tactics->sniperDropImmunity,
                              tactics->sniperDropImmunityNext, decoys[di]->f0_tagId, tick, true);
            dropX = decoyX[di];
            dropY = decoyY[di];
            ++dropped;
            --tendancySpeedLeft;
        }
    }
    if (dropped >= 1) {
        tactics->lastFeintTick = tick;
    }
    if (dropped >= 2) {
        tactics->feintActive = true;
        tactics->feintStartTick = tick;
        tactics->feintFrontX = dropX;
        tactics->feintFrontY = dropY;
        tactics->feintFlankX = flankX;
        tactics->feintFlankY = flankY;
        aiLog("[smart_ai] breach-feint-pincer: player=%d tick=%u PHASE-1 FRONT DECOY dropped=%d at (%u,%u) -> flank=(%u,%u) vuln=%d",
              (int) myTag, tick, dropped, (unsigned) dropX, (unsigned) dropY,
              (unsigned) flankX, (unsigned) flankY, flankSc);
    }
    return tendancySpeedLeft;
}

bool patch::smart_ai::getKeeperLiveBrief(uint16_t playerTagId, const char *&outArchetype,
                                        const char *&outGambit, const char *&outPhase, const char *&outTempo) {
    for (const PlayerTactics &t : g_aiState.tactics) {
        if (!t.cp || !t.cp->cplayer) continue;
        if (t.cp->cplayer->f0_tagId == playerTagId) {
            outArchetype = keeperArchetypeName(t.archetype);
            outGambit = t.gambitInitialized ? gambitName(t.activeGambit) : "-";
            outPhase = t.gambitInitialized ? gambitPhaseName(t.activeGambitPhase) : "-";
            outTempo = tempoModeName(t.activeTempoMode);
            return true;
        }
    }
    return false;
}
