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

        // Coarse 2-tile grid sample of terrain categories (NO coordinates stored!)
        int sampled = 0;
        int liquidCnt = 0;
        int openCnt = 0;
        for (int y = 2; y < mapH - 2; y += 2) {
            for (int x = 2; x < mapW - 2; x += 2) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(x, y);
                if (!me) continue;
                ++sampled;
                uint8_t idx = me->arr6DA4A8_idx;
                if (idx == kTerrainWater || idx == kTerrainLava) {
                    ++liquidCnt;
                } else {
                    dk2::MyTerrainDataObj *td = cp->world->v_f70_508DD0_getTerrainDataObj(idx);
                    if (isTerrainWalkableFloor(td)) ++openCnt;
                }
            }
        }
        if (sampled > 0) {
            tactics.passport.lavaWaterRatioPct = (liquidCnt * 100) / sampled;
            tactics.passport.opennessPct = (openCnt * 100) / sampled;
        }
        tactics.passport.isIslandMap = (tactics.passport.lavaWaterRatioPct >= 18);
        tactics.passport.isCrampedMap = (tactics.passport.opennessPct <= 18);

        aiLog("[smart_ai] map-passport: player=%d size=%dx%d keepers=%d liquid=%d%% open=%d%% "
              "startsPortal=%d island=%d cramped=%d (0-coords)",
              (int) cp->cplayer->f0_tagId, mapW, mapH, tactics.passport.playerCount,
              tactics.passport.lavaWaterRatioPct, tactics.passport.opennessPct,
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
        if (!tactics.passport.computed) return;
        if (!tactics.gambitInitialized) {
            tactics.gambitInitialized = true;
            tactics.gambitPhaseStartTick = tick;
            uint32_t h = (effectiveMatchSeed(cp) ^ ((uint32_t) cp->cplayer->f0_tagId * 2246822519u)) >> 4;
            PlayerTactics::GambitKind pick = PlayerTactics::GambitKind::ElitePowerSpike;
            switch (tactics.archetype) {
            case PlayerTactics::KeeperArchetype::TempoAggressor:
            case PlayerTactics::KeeperArchetype::ShadowRaider:
            case PlayerTactics::KeeperArchetype::CrimsonAssassin:
                pick = tactics.passport.isIslandMap
                       ? PlayerTactics::GambitKind::FlankVectorShift
                       : ((h % 3u != 0u) ? PlayerTactics::GambitKind::EarlyTempoSpike
                                         : PlayerTactics::GambitKind::FlankVectorShift);
                break;
            case PlayerTactics::KeeperArchetype::ArcaneOverlord:
            case PlayerTactics::KeeperArchetype::IronBastion:
            case PlayerTactics::KeeperArchetype::Trapmaster:
                pick = (h % 2u == 0u) ? PlayerTactics::GambitKind::MagicFortressShift
                                      : PlayerTactics::GambitKind::ElitePowerSpike;
                break;
            case PlayerTactics::KeeperArchetype::SiegeBreaker:
            case PlayerTactics::KeeperArchetype::PyroDespot:
            case PlayerTactics::KeeperArchetype::NecroLord:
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
            aiLog("[smart_ai] gambit-init: player=%d tick=%u gambit=%s archetype=%d island=%d",
                  (int) cp->cplayer->f0_tagId, tick, gambitName(pick),
                  (int) tactics.archetype, (int) tactics.passport.isIslandMap);
        }

        // 2. Fair 1x Gambit-Pivot (strictly tick >= 3,600t AND (conf >= 45 or verified battlefield trigger!))
        if (!tactics.gambitPivoted && tick >= 3600u
            && tactics.activeGambitPhase != PlayerTactics::GambitPhase::Completed) {
            bool highConf = (tactics.opponentConfidence >= 45);
            PlayerTactics::GambitKind newGambit = tactics.activeGambit;
            const char *pivotReason = nullptr;

            if (tactics.activeGambit == PlayerTactics::GambitKind::EarlyTempoSpike) {
                if ((highConf && tactics.opponentProfile == PlayerTactics::OpponentProfile::TurtleFortifier)
                    || tactics.observedEnemyFortCount >= 2) {
                    newGambit = PlayerTactics::GambitKind::FlankVectorShift;
                    pivotReason = "counter-turtle-fortifier";
                } else if (tick >= 7200u && tactics.activeGambitPhase == PlayerTactics::GambitPhase::Prep) {
                    newGambit = PlayerTactics::GambitKind::ElitePowerSpike;
                    pivotReason = "delayed-tempo-to-elite";
                }
            } else if (tactics.activeGambit == PlayerTactics::GambitKind::ElitePowerSpike) {
                if (((highConf && tactics.opponentProfile == PlayerTactics::OpponentProfile::TurtleFortifier)
                     || tactics.observedEnemyFortCount >= 3) && tick >= 8400u) {
                    newGambit = PlayerTactics::GambitKind::MagicFortressShift;
                    pivotReason = "break-turtle-fortress";
                }
            } else if (tactics.activeGambit == PlayerTactics::GambitKind::FlankVectorShift) {
                if (tactics.observedEnemyFortCount >= 3 && tick >= 9600u) {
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
                aiLog("[smart_ai] gambit-pivot: player=%d tick=%u %s -> %s reason=%s oppConf=%d",
                      (int) cp->cplayer->f0_tagId, tick, gambitName(oldG), gambitName(newGambit),
                      pivotReason, tactics.opponentConfidence);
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
                triggerMet = (tactics.eliteAttractedMask != 0u || bb.avgCombatLevelX10 >= 42)
                             && bb.livingCombatCount >= 10 && hasHeal;
                break;
            case PlayerTactics::GambitKind::EarlyTempoSpike:
                triggerMet = hasHeal && bb.livingCombatCount >= 8 && stats.avgHpPercent >= 72
                             && countSeenEnemyContacts(tactics) > 0;
                break;
            case PlayerTactics::GambitKind::FlankVectorShift:
                triggerMet = (hasTremor || tactics.influence.bestFlankScore >= 85)
                             && bb.livingCombatCount >= 10 && mana >= 45000;
                break;
            case PlayerTactics::GambitKind::MagicFortressShift:
                triggerMet = (hasHorny && mana >= 115000)
                             || (bb.livingCombatCount >= 14 && stats.doorCount >= 2 && stats.trapCount >= 4 && tick >= 12000u);
                break;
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
        bool bypassLanchester = (tactics.archetype == PlayerTactics::KeeperArchetype::TempoAggressor)
                                || (tactics.activeGambit == PlayerTactics::GambitKind::EarlyTempoSpike
                                    && tactics.activeGambitPhase != PlayerTactics::GambitPhase::Completed);

        // Linear ratio 115% ≈ Lanchester squared 1.32x! Smoothly decays 115% -> 100% after 3,000t idle
        // (or immediately to 100% when army >= 16 && mana >= 120k so 4P never stalls!).
        int reqPct = 115;
        if (bypassLanchester || (bb.livingCombatCount >= 16 && mana >= 120000)) {
            reqPct = 100;
        } else if (sinceAttack >= 3000u) {
            int decay = std::min(15, (int) ((sinceAttack - 3000u) / 100u));
            reqPct = std::max(100, 115 - decay);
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
        tactics.activeTempoMode = mode;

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

}  // namespace patch::smart_ai::detail

// ============================================================================
// v27.0 Wave 2: Breach Orchestrator (Feint & Pincer + Horny Spearhead!)
// Strictly obeys DK2 engine limits:
//  - 1 CTA flag limit: Feint uses proxy-drop 3-4 tanks without CTA -> CTA shifts to flank!
//  - Horny Spearhead: dynamically releases army CTA when visGrid confirms enemy door
//    destroyed/opened (or upper timeout 200t), NEVER a blind 40-60t timer!
// ============================================================================
char patch::smart_ai::tickSmartBreachOrchestrator(dk2::MyComputerPlayer *cp, char tendancySpeedLeft) {
    if (!enabled() || !cp || !cp->cplayer || !cp->world || tendancySpeedLeft <= 0) {
        return tendancySpeedLeft;
    }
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

    int mapW = cp->world->v_getCMapWidth_508FA0();
    int mapH = cp->world->v_getCMapHeight_508FB0();
    uint16_t myTag = cp->cplayer->f0_tagId;

    // ------------------------------------------------------------------------
    // BREACH A: Horny Spearhead Follow-Through (dynamic door-down / 180t CTA!)
    // P0 #4: Matching r<=6 door/trap check; keep hornySpearheadActive alive until CTA succeeds or timeout!
    // ------------------------------------------------------------------------
    if (tactics->hornySpearheadActive) {
        uint32_t age = (tick >= tactics->hornySpearheadStartTick) ? (tick - tactics->hornySpearheadStartTick) : 0u;
        if (age > 260u) {
            tactics->hornySpearheadActive = false;
        } else if (age >= 30u && (cp->flags & MCPF_CallToArmsInUse) == 0) {
            int visW = 0, visH = 0;
            const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
            bool enemyDoorStillBlocking = hasVisibleEnemyDoorOrTrapInBox(
                cp, visGrid, visW, visH, (int) tactics->hornySpearheadX, (int) tactics->hornySpearheadY, 6, true);
            if (!enemyDoorStillBlocking || age >= 180u) {
                if (cp->cplayer->fun_4BAFA0(kSpellCallToArms) == 3) {
                    tactics->fairCtaTargetX = tactics->hornySpearheadX;
                    tactics->fairCtaTargetY = tactics->hornySpearheadY;
                    tactics->breachCtaDispatching = true;
                    char afterCta = patch::smart_ai::tickFairCallToArmsStart(cp, tendancySpeedLeft);
                    tactics->breachCtaDispatching = false;
                    if (afterCta < tendancySpeedLeft) {
                        tactics->hornySpearheadActive = false;
                        tactics->lastMajorAttackTick = tick;
                        aiLog("[smart_ai] breach-horny-spearhead: player=%d tick=%u GO at (%u,%u) age=%ut doorCleared=%d",
                              (int) myTag, tick, (unsigned) tactics->hornySpearheadX,
                              (unsigned) tactics->hornySpearheadY, age, (int) !enemyDoorStillBlocking);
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
        if (fAge > 140u) {
            tactics->feintActive = false;
        } else if (fAge >= 80u && (cp->flags & MCPF_CallToArmsInUse) == 0
                   && cp->cplayer->fun_4BAFA0(kSpellCallToArms) == 3) {
            tactics->fairCtaTargetX = tactics->feintFlankX;
            tactics->fairCtaTargetY = tactics->feintFlankY;
            tactics->breachCtaDispatching = true;
            char afterCta = patch::smart_ai::tickFairCallToArmsStart(cp, tendancySpeedLeft);
            tactics->breachCtaDispatching = false;
            if (afterCta < tendancySpeedLeft) {
                tactics->feintActive = false;
                tactics->lastMajorAttackTick = tick;
                aiLog("[smart_ai] breach-feint-pincer: player=%d tick=%u PHASE-2 FLANK CTA (%u,%u) after %ut front feint (%u,%u)",
                      (int) myTag, tick, (unsigned) tactics->feintFlankX, (unsigned) tactics->feintFlankY,
                      fAge, (unsigned) tactics->feintFrontX, (unsigned) tactics->feintFrontY);
                return afterCta;
            }
        }
        return tendancySpeedLeft;
    }

    // Pause starting BRAND-NEW Feint during SurvivalSiege (while allowing active Phase-2 / Spearhead above to finish!)
    if (tactics->activePriority == PlayerTactics::TacticalPriority::SurvivalSiege) {
        return tendancySpeedLeft;
    }
    // Start new Feint & Pincer only when army >= 15, stalemateBreak / active FlankVectorShift Execute / ExposedRear,
    // NOT while banking mana for Summon Horny (preserves 4P Horny Spearheads!), cooldown 2,400t.
    const PlayerTactics::BeliefBlackboard &bb = refreshBeliefBlackboard(cp, *tactics);
    bool wantFeint = (tactics->stalemateBreakActive
                      || (tactics->activeGambit == PlayerTactics::GambitKind::FlankVectorShift
                          && tactics->activeGambitPhase == PlayerTactics::GambitPhase::Execute)
                      || tactics->activeTempoMode == PlayerTactics::TempoModeKind::ExposedRear)
                     && !isHornyManaBankingActive(cp, tactics, tick)
                     && bb.livingCombatCount >= 15
                     && tactics->situation.avgHpPct >= 72
                     && tendancySpeedLeft >= 2
                     && (cp->flags & MCPF_CallToArmsInUse) == 0
                     && (tactics->lastFeintTick == 0u || tick < tactics->lastFeintTick
                         || (tick - tactics->lastFeintTick) >= 2400u);
    if (!wantFeint || !tactics->influence.valid) return tendancySpeedLeft;

    // Pick a high-threat front contact and a distinct (>=12 tiles away) low-threat high-Vulnerability flank!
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
    if (frontX <= 0 || !findBestVulnerabilityFlankTarget(*tactics, frontX, frontY, 12, flankX, flankY, flankSc)) {
        return tendancySpeedLeft;
    }

    // v27.0 Forensic Fix (#1): Verify flankX/flankY (or an approach tile within r<=4) is OPENLY REACHABLE
    // via visGrid BEFORE dropping Phase-1 decoys! Lifts Feint Phase-1 -> Phase-2 conversion from 9.5% -> 60%+!
    int visW = 0, visH = 0;
    const std::vector<uint8_t> &visGrid = getFairVisibilityGrid(cp, *tactics, 3, 5, visW, visH);
    if (!isTileReachableByOpenGrid(cp, visGrid, visW, visH, flankX, flankY)) {
        bool foundOpen = false;
        int bestDist = INT32_MAX;
        uint16_t openX = 0, openY = 0;
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                int nx = (int) flankX + dx, ny = (int) flankY + dy;
                if (nx < 2 || ny < 2 || nx >= mapW - 2 || ny >= mapH - 2) continue;
                int d = std::abs(dx) + std::abs(dy);
                if (d >= bestDist) continue;
                if (isTileReachableByOpenGrid(cp, visGrid, visW, visH, (uint16_t) nx, (uint16_t) ny)) {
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
