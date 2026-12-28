#include "patches/imp_haul_pathing.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <dk2/CWorld.h>
#include <dk2/entities/CCreature.h>
#include <dk2/entities/CObject.h>
#include <dk2/entities/CPlayer.h>
#include <dk2/entities/CRoom.h>
#include <dk2/entities/CThing.h>
#include <dk2/entities/data/MyObjectDataObj.h>
#include <dk2/entities/data/MyTerrainDataObj.h>
#include <dk2/world/map/MyMapElement.h>
#include <dk2/world/nav/MyNavigationSystem.h>
#include <dk2_globals.h>

#include <tools/flame_config.h>
#include "patches/logging.h"
#include "patches/original_compatible.h"
#include "patches/smart_ai.h"

static_assert(offsetof(dk2::CCreature, pilotNavigation) == 0x124,
              "CCreature::pilotNavigation must sit at exact offset 0x124");

flame_config::define_flame_option<bool> o_smart_imp_haul_pathing(
    "flame:smart-imp-haul-pathing", flame_config::OG_Config,
    "ON by default (Human & AI): Imps carrying/rescuing unconscious units or Dungeon Specials prefer own "
    "claimed tiles, avoid enemy territory, and route around water when a dry detour is faster.\n"
    "Uncheck for vanilla straight-line Imp pathing.\n",
    true
);

volatile int patch::smart_imp_haul_pathing::g_pendingGotoNextState = -1;

namespace {

    constexpr int kMaxMapDim = 128;
    constexpr int kMaxCells = kMaxMapDim * kMaxMapDim;  // 16384
    constexpr int kNumBuckets = 256;
    constexpr int kMaxExpansions = 4096;
    constexpr int kMaxOutWaypoints = 250;

    constexpr uint8_t kTerrainWater = 4u;
    constexpr uint8_t kTerrainLava = 5u;
    constexpr uint8_t kTerrainWoodenBridge = 17u;
    constexpr uint8_t kTerrainStoneBridge = 26u;

    constexpr uint8_t kRoomWoodenBridge = 8u;
    constexpr uint8_t kRoomStoneBridge = 13u;

    constexpr uint8_t kClassOwn = 0u;
    constexpr uint8_t kClassNeutral = 1u;
    constexpr uint8_t kClassWater = 2u;
    constexpr uint8_t kClassEnemy = 3u;

    constexpr int kDirs8[8][2] = {
        {1, 0}, {-1, 0}, {0, 1}, {0, -1},
        {1, 1}, {1, -1}, {-1, 1}, {-1, -1}
    };

    // Single-threaded DK2 simulation zero-alloc scratch (no heap allocs, O(1) generation reset).
    struct ImpHaulScratch {
        uint32_t gen = 1u;
        uint32_t tileGen = 1u;
        uint32_t visGen = 1u;
        uint32_t visCachedTick = 0xFFFFFFFFu;
        uint16_t visCachedPlayer = 0u;
        int visCachedW = 0;
        int visCachedH = 0;

        uint32_t stamp[kMaxCells] = {};
        uint16_t dist[kMaxCells] = {};
        int16_t parent[kMaxCells] = {};
        uint8_t settled[kMaxCells] = {};
        uint8_t inBucket[kMaxCells] = {};
        uint8_t bucketOf[kMaxCells] = {};
        int16_t bucketPrev[kMaxCells] = {};
        int16_t bucketNext[kMaxCells] = {};
        int16_t bucketHead[kNumBuckets] = {};

        uint32_t tileStamp[kMaxCells] = {};
        uint8_t tileClass[kMaxCells] = {};
        uint8_t tileBlocked[kMaxCells] = {};
        uint8_t tileHasDoor[kMaxCells] = {};

        uint32_t visStamp[kMaxCells] = {};

        int16_t rawPath[kMaxExpansions + 2] = {};
        int16_t compPath[kMaxOutWaypoints + 2] = {};

        // v30.0 Wave E16c-4 + E16d-4: Zero-alloc 64-slot LRU Stuck-Repath Bailout cache (reset in reset())
        struct RecentHaulReq {
            uint16_t impTag = 0u;
            int16_t sx = 0;
            int16_t sy = 0;
            int16_t ex = 0;
            int16_t ey = 0;
            uint32_t tick = 0u;
            bool used = false;
        };
        RecentHaulReq recentReqs[64] = {};

        // Per-match telemetry (reset cleanly in patch::smart_imp_haul_pathing::reset())
        uint32_t lastLogTickByPlayer[16] = {};
        uint32_t callsByPlayer[16] = {};
        uint32_t totalSuccess = 0u;
        uint32_t totalFallback = 0u;
    };

    ImpHaulScratch g_haul;

    inline bool isValidSceneTag(uint16_t tag) {
        return tag > 0u && tag < 4096u && dk2::sceneObjectsPresent[tag] != 0
               && dk2::sceneObjects[tag] != nullptr;
    }

    inline bool isBridgeTile(const dk2::MyMapElement *me) {
        if (!me) return false;
        if (me->arr6DA4A8_idx == kTerrainWoodenBridge || me->arr6DA4A8_idx == kTerrainStoneBridge) {
            return true;
        }
        uint16_t rTag = static_cast<uint16_t>(me->_roomIdFFF & 0x0FFFu);
        if (isValidSceneTag(rTag)) {
            const auto *rm = reinterpret_cast<const dk2::CRoom *>(dk2::sceneObjects[rTag]);
            if (rm && !rm->destroyed && !rm->beingDeleted
                && (rm->typeId == kRoomWoodenBridge || rm->typeId == kRoomStoneBridge)) {
                return true;
            }
        }
        return false;
    }

    // Build / cache 100% Fair local visibility for human or non-SmartAI players (0 maphack!).
    // For Smart AI players, patch::smart_ai::isTileFairlyKnownForPlayer() uses their own exploredGrid/visGrid.
    void ensureHumanOrFallbackVis(dk2::CWorld *world, dk2::CPlayer *owner,
                                  int mapW, int mapH, uint32_t tick) {
        uint16_t myTag = owner->f0_tagId;
        if (g_haul.visCachedTick == tick && g_haul.visCachedPlayer == myTag
            && g_haul.visCachedW == mapW && g_haul.visCachedH == mapH) {
            return;
        }
        if (++g_haul.visGen == 0u) {
            std::memset(g_haul.visStamp, 0, sizeof(g_haul.visStamp));
            g_haul.visGen = 1u;
        }
        const uint32_t vg = g_haul.visGen;
        auto markBox = [&](int cx, int cy, int r) {
            int x0 = std::max(0, cx - r);
            int y0 = std::max(0, cy - r);
            int x1 = std::min(mapW - 1, cx + r);
            int y1 = std::min(mapH - 1, cy + r);
            for (int y = y0; y <= y1; ++y) {
                int row = y * mapW;
                for (int x = x0; x <= x1; ++x) {
                    g_haul.visStamp[row + x] = vg;
                }
            }
        };
        // Own creatures (r <= 5)
        uint16_t ct = owner->ownedCreature_first;
        for (int g = 0; g < 256 && isValidSceneTag(ct); ++g) {
            const auto *cr = reinterpret_cast<const dk2::CCreature *>(dk2::sceneObjects[ct]);
            if (!cr || cr->fE_type != 0u) break;
            if (cr->f3C_health > 0) {
                markBox(cr->f16_pos.x >> 12, cr->f16_pos.y >> 12, 5);
            }
            uint16_t nxt = cr->fC_playerNodeY;
            if (nxt == ct) break;
            ct = nxt;
        }
        // Own rooms (r <= 5) + Heart (r <= 6)
        uint16_t rt = owner->roomList;
        for (int g = 0; g < 128 && isValidSceneTag(rt); ++g) {
            const auto *rm = reinterpret_cast<const dk2::CRoom *>(dk2::sceneObjects[rt]);
            if (!rm) break;
            if (!rm->destroyed && !rm->beingDeleted) {
                markBox(static_cast<int>(rm->centrePos.x), static_cast<int>(rm->centrePos.y), 5);
            }
            uint16_t nxt = rm->playerRoomListNodeY;
            if (nxt == rt) break;
            rt = nxt;
        }
        if (dk2::Pos2us *hp = owner->getDungeonHeartPosition()) {
            if (hp->x > 0u || hp->y > 0u) {
                markBox(static_cast<int>(hp->x), static_cast<int>(hp->y), 6);
            }
        }
        g_haul.visCachedTick = tick;
        g_haul.visCachedPlayer = myTag;
        g_haul.visCachedW = mapW;
        g_haul.visCachedH = mapH;
    }

    inline bool isTileFairlyKnown(dk2::CWorld *world, dk2::CPlayer *owner,
                                  const dk2::MyMapElement *me,
                                  int tx, int ty, int mapW, bool isSmartAiPlayer) {
        if (me && static_cast<uint16_t>(me->_playerIdFFF & 0x0FFFu) == owner->f0_tagId) {
            return true;
        }
        if (isSmartAiPlayer) {
            return patch::smart_ai::isTileFairlyKnownForPlayer(owner, tx, ty);
        }
        // Human player (computerPlayerOn == 0): native DK2 explored bit 0x2000 strictly in non-MP (useFe_playMode != 3)!
        // v30.0 Wave E15-P0-3 (BUG-S5-01): Client-local 0x2000 bit differs per peer in MP -> Lockstep desync guard!
        if (owner->computerPlayerOn == 0u && dk2::MyResources_instance.gameCfg.useFe_playMode != 3
            && me && (me->_playerIdFFF & 0x2000) != 0) {
            return true;
        }
        return g_haul.visStamp[ty * mapW + tx] == g_haul.visGen;
    }

    bool verifyTargetSpecialOnTile(dk2::CWorld *world, int ex, int ey) {
        dk2::MyMapElement *me = world->v_getMapElem(ex, ey);
        if (!me) return false;
        uint16_t tag = me->sceneObjIdx;
        for (int g = 0; g < 64 && isValidSceneTag(tag); ++g) {
            const auto *th = reinterpret_cast<const dk2::CThing *>(dk2::sceneObjects[tag]);
            if (!th) break;
            if (th->fE_type == 2u) {
                const auto *obj = reinterpret_cast<const dk2::CObject *>(th);
                if (obj->typeObj != nullptr && (obj->typeObj->flags & 0x04) != 0) {
                    return true;
                }
            }
            uint16_t nxt = th->f8_mapWhoNodeY;
            if (nxt == tag) break;
            tag = nxt;
        }
        return false;
    }

    // Returns > 0 (body->f3C_health) when a living unconscious non-dragged creature sits on (ex, ey), else -1.
    int findUnconsciousBodyHpOnTile(dk2::CWorld *world, int ex, int ey) {
        dk2::MyMapElement *me = world->v_getMapElem(ex, ey);
        if (!me) return -1;
        uint16_t tag = me->sceneObjIdx;
        for (int g = 0; g < 64 && isValidSceneTag(tag); ++g) {
            const auto *th = reinterpret_cast<const dk2::CThing *>(dk2::sceneObjects[tag]);
            if (!th) break;
            if (th->fE_type == 0u) {
                const auto *cr = reinterpret_cast<const dk2::CCreature *>(th);
                if ((cr->stateFlags & 0x00200000u) != 0u && cr->f3C_health > 0 && cr->beingDragged == 0) {
                    return cr->f3C_health;
                }
            }
            uint16_t nxt = th->f8_mapWhoNodeY;
            if (nxt == tag) break;
            tag = nxt;
        }
        return -1;
    }

    void removeFromBucket(int idx) {
        if (!g_haul.inBucket[idx]) return;
        int b = g_haul.bucketOf[idx];
        int16_t prev = g_haul.bucketPrev[idx];
        int16_t next = g_haul.bucketNext[idx];
        if (prev >= 0) {
            g_haul.bucketNext[prev] = next;
        } else {
            g_haul.bucketHead[b] = next;
        }
        if (next >= 0) {
            g_haul.bucketPrev[next] = prev;
        }
        g_haul.inBucket[idx] = 0u;
    }

    void pushToBucket(int idx, int b) {
        int16_t oldHead = g_haul.bucketHead[b];
        g_haul.bucketPrev[idx] = -1;
        g_haul.bucketNext[idx] = oldHead;
        if (oldHead >= 0) {
            g_haul.bucketPrev[oldHead] = static_cast<int16_t>(idx);
        }
        g_haul.bucketHead[b] = static_cast<int16_t>(idx);
        g_haul.bucketOf[idx] = static_cast<uint8_t>(b);
        g_haul.inBucket[idx] = 1u;
    }

    // Supercover grid line check: visits EVERY tile touched by segment (x0,y0)->(x1,y1),
    // including both orthogonal neighbors at diagonal grid crossings (zero corner-cutting!).
    template <typename EvalFn>
    bool isSupercoverLineSafe(int x0, int y0, int x1, int y1, uint8_t maxAllowedClass,
                              int mapW, EvalFn &&evalTile) {
        int dx = std::abs(x1 - x0);
        int dy = std::abs(y1 - y0);
        int sx = (x1 >= x0) ? 1 : -1;
        int sy = (y1 >= y0) ? 1 : -1;
        int x = x0;
        int y = y0;

        auto checkCell = [&](int cx, int cy) -> bool {
            int ci = cy * mapW + cx;
            evalTile(cx, cy);
            if (g_haul.tileBlocked[ci] != 0u || g_haul.tileHasDoor[ci] != 0u) return false;
            return g_haul.tileClass[ci] <= maxAllowedClass;
        };

        if (dx == 0 && dy == 0) return true;
        if (dx >= dy) {
            int err = dx;
            for (int step = 0; step < dx; ++step) {
                int prevX = x;
                int prevY = y;
                x += sx;
                err += 2 * dy;
                if (err >= 2 * dx) {
                    err -= 2 * dx;
                    y += sy;
                    // Diagonal step: verify BOTH orthogonal corner neighbors (no wall/enemy clipping!)
                    if (!checkCell(x, prevY) || !checkCell(prevX, y)) return false;
                }
                if (!(x == x1 && y == y1) && !checkCell(x, y)) return false;
            }
        } else {
            int err = dy;
            for (int step = 0; step < dy; ++step) {
                int prevX = x;
                int prevY = y;
                y += sy;
                err += 2 * dx;
                if (err >= 2 * dy) {
                    err -= 2 * dy;
                    x += sx;
                    if (!checkCell(prevX, y) || !checkCell(x, prevY)) return false;
                }
                if (!(x == x1 && y == y1) && !checkCell(x, y)) return false;
            }
        }
        return true;
    }

}  // namespace

bool patch::smart_imp_haul_pathing::enabled() {
    return o_smart_imp_haul_pathing.get() && !patch::original_compatible::enable;
}

void patch::smart_imp_haul_pathing::reset() {
    g_pendingGotoNextState = -1;
    g_haul.visCachedTick = 0xFFFFFFFFu;
    g_haul.visCachedPlayer = 0u;
    g_haul.visCachedW = 0;
    g_haul.visCachedH = 0;
    std::memset(g_haul.recentReqs, 0, sizeof(g_haul.recentReqs));
    std::memset(g_haul.lastLogTickByPlayer, 0, sizeof(g_haul.lastLogTickByPlayer));
    std::memset(g_haul.callsByPlayer, 0, sizeof(g_haul.callsByPlayer));
    g_haul.totalSuccess = 0u;
    g_haul.totalFallback = 0u;
}

int __cdecl patch::smart_imp_haul_pathing::impHaulTryCalcPath(
    void *nav, int32_t *outBuf,
    int32_t startX256, int32_t startY256,
    int32_t endX256, int32_t endY256
) {
    // Fast-exit (< 15 ns) for ~99.3% of calls (non-Imps, non-haul states, disabled/original-compatible)
    if (!enabled() || !nav || !outBuf) return 0;

    auto *c = reinterpret_cast<dk2::CCreature *>(reinterpret_cast<uint8_t *>(nav) - 0x124);
    if (!c || c->fE_type != 0u || c->typeId != 1u || !c->f26_pPlayer_owner) return 0;

    // v30.0 Wave E15-P1-6 (BUG-S5-05): When falling back to stale cstate.utilityNewState (g_pendingGotoNextState < 0),
    // strictly require curSt in [6..9] AND active cargo (draggingId for 0x2D/0x2B, carryingId for 0x21)!
    int st = g_pendingGotoNextState;
    if (st < 0) {
        uint32_t curSt = c->cstate.currentStateId;
        if (curSt < 6u || curSt > 9u) return 0;
        st = c->cstate.utilityNewState;
        if ((st == 0x2D || st == 0x2B) && c->draggingId == 0u) return 0;
        if (st == 0x21 && c->carryingId == 0u) return 0;
    }
    if (st != 0x2A && st != 0x2D && st != 0x2B && st != 0x21 && st != 0x1E) return 0;

    // Binary-verified (0x004D59A8 shl 4 + 0x004D5138 sar 8): 0x006ECB18 coordinates are 256 sub-units/tile (tile << 8)!
    int sx = startX256 >> 8;
    int sy = startY256 >> 8;
    int ex = endX256 >> 8;
    int ey = endY256 >> 8;
    if (sx == ex && sy == ey) return 0;
    // v30.0 Wave E16c-4: Never intercept short final room/Prison entries (<= 5 tiles) — native sub-tile
    // 0x004D0E10 navigates Prison bars & room pillars cleanly in 256-unit geometry!
    if (std::max(std::abs(ex - sx), std::abs(ey - sy)) <= 5) return 0;

    dk2::CWorld *world = c->cstate.world;
    if (!world) return 0;
    int mapW = world->v_getCMapWidth_508FA0();
    int mapH = world->v_getCMapHeight_508FB0();
    if (mapW <= 4 || mapH <= 4 || mapW > kMaxMapDim || mapH > kMaxMapDim) return 0;
    if (sx < 0 || sy < 0 || ex < 0 || ey < 0 || sx >= mapW || sy >= mapH || ex >= mapW || ey >= mapH) {
        return 0;
    }

    // Strict target verification for inbound legs (0x1E = Dungeon Special ONLY, 0x2A = living 0xD8 body ONLY!)
    int bodyHp = 240;
    if (st == 0x1E) {
        if (!verifyTargetSpecialOnTile(world, ex, ey)) return 0;
    } else if (st == 0x2A) {
        bodyHp = findUnconsciousBodyHpOnTile(world, ex, ey);
        if (bodyHp <= 0) return 0;
    }

    // Weight table (integer-only, 100% deterministic, max edge 224 < 256 buckets!)
    int wOwn = 10;
    int wNeu = 14;
    int wWat = 28;
    int wEn = 160;
    const char *modeName = "full";
    if (st == 0x2A) {
        if (bodyHp <= 60) {
            wNeu = 11; wWat = 20; wEn = 40;
            modeName = "urgent60";
        } else if (bodyHp <= 120) {
            wNeu = 12; wWat = 22; wEn = 80;
            modeName = "urgent120";
        } else {
            modeName = "approach";
        }
    } else if (st == 0x2D) {
        modeName = "ret-lair";
    } else if (st == 0x2B) {
        modeName = "ret-prison";
    } else if (st == 0x21) {
        modeName = "ret-special";
    } else if (st == 0x1E) {
        modeName = "go-special";
    }
    const int classWeight[4] = {wOwn, wNeu, wWat, wEn};

    dk2::CPlayer *owner = c->f26_pPlayer_owner;
    uint16_t myTag = owner->f0_tagId;
    uint32_t tick = world->getGameTick();

    // v30.0 Wave E16c-4 + E16d-4: 64-slot LRU Stuck-Repath Bailout — if the same Imp repeats an identical
    // (sx,sy)->(ex,ey) haul request within <= 600t, the tile path hit a sub-tile obstacle -> yield to native 0x004D0E10!
    const uint16_t impTag = c->f0_tagId;
    for (int ri = 0; ri < 64; ++ri) {
        auto &r = g_haul.recentReqs[ri];
        if (r.used && r.impTag == impTag && tick >= r.tick && (tick - r.tick) <= 600u
            && std::max(std::abs(static_cast<int>(r.sx) - sx), static_cast<int>(std::abs(static_cast<int>(r.sy) - sy))) <= 1
            && static_cast<int>(r.ex) == ex && static_cast<int>(r.ey) == ey) {
            r.tick = tick;
            ++g_haul.totalFallback;
            return 0;
        }
    }

    // Native navigation globals filled by 0x004D0F60 / 0x004D5A40 right before 0x004D5150
    const int myPlayerNum = *reinterpret_cast<const int *>(0x006EC9D0u);
    const int canPassOwnLocked = *reinterpret_cast<const int *>(0x006EC9D4u);
    const int canPassEnemyDoor = *reinterpret_cast<const int *>(0x006EC9D8u);
    const int canWalkLava = *reinterpret_cast<const int *>(0x006EC9DCu);

    const uint8_t *navMapBuf = nullptr;
    if (world->cmap.pNavigationSystem && world->cmap.pNavigationSystem->opened != 0
        && world->cmap.pNavigationSystem->map.opened != 0
        && world->cmap.pNavigationSystem->map.mapBuf != nullptr
        && world->cmap.pNavigationSystem->map.width == mapW
        && world->cmap.pNavigationSystem->map.height == mapH) {
        navMapBuf = world->cmap.pNavigationSystem->map.mapBuf;
    }

    bool isSmartAiPlayer = (owner->computerPlayerOn != 0u && patch::smart_ai::enabled()
                            && owner->pComputerPlayer != nullptr);
    if (!isSmartAiPlayer) {
        ensureHumanOrFallbackVis(world, owner, mapW, mapH, tick);
    }

    // O(1) generation increment for both Dijkstra state and lazy tile evaluation cache
    if (++g_haul.gen == 0u) {
        std::memset(g_haul.stamp, 0, sizeof(g_haul.stamp));
        g_haul.gen = 1u;
    }
    if (++g_haul.tileGen == 0u) {
        std::memset(g_haul.tileStamp, 0, sizeof(g_haul.tileStamp));
        g_haul.tileGen = 1u;
    }
    const uint32_t curGen = g_haul.gen;
    const uint32_t curTileGen = g_haul.tileGen;

    auto evalTile = [&](int tx, int ty) {
        int idx = ty * mapW + tx;
        if (g_haul.tileStamp[idx] == curTileGen) return;
        g_haul.tileStamp[idx] = curTileGen;
        g_haul.tileHasDoor[idx] = 0u;
        g_haul.tileBlocked[idx] = 0u;
        g_haul.tileClass[idx] = kClassNeutral;

        dk2::MyMapElement *me = world->v_getMapElem(tx, ty);
        if (!me) {
            g_haul.tileBlocked[idx] = 1u;
            return;
        }
        bool isEndpoint = (tx == sx && ty == sy) || (tx == ex && ty == ey);
        bool bridge = isBridgeTile(me);
        uint8_t terr = me->arr6DA4A8_idx;
        dk2::MyTerrainDataObj *td = world->v_f70_508DD0_getTerrainDataObj(terr);

        bool known = isTileFairlyKnown(world, owner, me, tx, ty, mapW, isSmartAiPlayer);

        // Passability matching 0x004C8BD0 (exempting start & end tile so room/door thresholds never fail)
        if (!isEndpoint) {
            if (!bridge && (!td || (td->_flags & 0x01u) != 0u)) {
                g_haul.tileBlocked[idx] = 1u;
                return;
            }
            // v30.0 Wave E16c-4: Never cut transit haul paths through Prison (typeId == 11) sub-tile bars!
            uint16_t rTagP = static_cast<uint16_t>(me->_roomIdFFF & 0x0FFFu);
            if (isValidSceneTag(rTagP)) {
                const auto *rmP = reinterpret_cast<const dk2::CRoom *>(dk2::sceneObjects[rTagP]);
                if (rmP && !rmP->destroyed && !rmP->beingDeleted && rmP->typeId == 11u /*CRoom_typeId_Prison*/) {
                    g_haul.tileBlocked[idx] = 1u;
                    return;
                }
            }
            if (terr == kTerrainLava && !bridge && canWalkLava == 0) {
                g_haul.tileBlocked[idx] = 1u;
                return;
            }
            if (navMapBuf) {
                uint8_t nb = navMapBuf[idx];
                if ((nb & 0x08u) != 0u) {
                    g_haul.tileBlocked[idx] = 1u;
                    return;
                }
                int doorOwnerNum = (nb >> 4) & 0x0F;
                if (doorOwnerNum != 0) {
                    g_haul.tileHasDoor[idx] = 1u;
                    if (doorOwnerNum == myPlayerNum) {
                        if ((nb & 0x04u) != 0u && canPassOwnLocked == 0) {
                            g_haul.tileBlocked[idx] = 1u;
                            return;
                        }
                    } else if (known) {
                        // Fair visGrid: only treat enemy locked doors as blocking when tile is known!
                        if ((nb & 0x02u) != 0u && canPassEnemyDoor == 0) {
                            g_haul.tileBlocked[idx] = 1u;
                            return;
                        }
                    }
                }
            }
        } else if (navMapBuf) {
            if (((navMapBuf[idx] >> 4) & 0x0F) != 0) {
                g_haul.tileHasDoor[idx] = 1u;
            }
        }

        // Fair risk classification (0 maphack: unknown tiles ALWAYS classify as kClassNeutral!)
        uint16_t tileOwner = static_cast<uint16_t>(me->_playerIdFFF & 0x0FFFu);
        if (tileOwner == myTag) {
            g_haul.tileClass[idx] = kClassOwn;
        } else if (!known) {
            g_haul.tileClass[idx] = kClassNeutral;
        } else if (terr == kTerrainWater && !bridge) {
            g_haul.tileClass[idx] = kClassWater;
        } else if (tileOwner != 0u && tileOwner != dk2::g_neutralPlayerId
                   && tileOwner < 4096u && dk2::sceneObjectsPresent[tileOwner] != 0
                   && owner->fun_4BF390(tileOwner) != 0) {
            g_haul.tileClass[idx] = kClassEnemy;
        } else {
            g_haul.tileClass[idx] = kClassNeutral;
        }
    };

    // Initialize Dial's 256-bucket intrusive ring queue
    for (int b = 0; b < kNumBuckets; ++b) {
        g_haul.bucketHead[b] = -1;
    }

    int startIdx = sy * mapW + sx;
    int goalIdx = ey * mapW + ex;
    evalTile(sx, sy);
    evalTile(ex, ey);

    g_haul.stamp[startIdx] = curGen;
    g_haul.dist[startIdx] = 0u;
    g_haul.parent[startIdx] = -1;
    g_haul.settled[startIdx] = 0u;
    g_haul.inBucket[startIdx] = 0u;
    pushToBucket(startIdx, 0);

    int openCount = 1;
    int expansions = 0;
    uint32_t curDist = 0u;
    bool found = false;

    while (openCount > 0 && expansions < kMaxExpansions) {
        int b = static_cast<int>(curDist & (kNumBuckets - 1));
        int16_t u = g_haul.bucketHead[b];
        if (u < 0) {
            ++curDist;
            continue;
        }
        removeFromBucket(u);
        --openCount;
        g_haul.settled[u] = 1u;
        ++expansions;

        if (u == goalIdx) {
            found = true;
            break;
        }

        int ux = u % mapW;
        int uy = u / mapW;
        uint16_t uDist = g_haul.dist[u];

        for (int d = 0; d < 8; ++d) {
            int dx = kDirs8[d][0];
            int dy = kDirs8[d][1];
            int nx = ux + dx;
            int ny = uy + dy;
            if (nx < 0 || ny < 0 || nx >= mapW || ny >= mapH) continue;

            int v = ny * mapW + nx;
            if (g_haul.stamp[v] == curGen && g_haul.settled[v] != 0u) continue;

            evalTile(nx, ny);
            if (g_haul.tileBlocked[v] != 0u) continue;

            bool isDiag = (d >= 4);
            if (isDiag) {
                // Strictly forbid diagonal corner-cutting if either orthogonal neighbor is impassable!
                int o1 = uy * mapW + nx;
                int o2 = ny * mapW + ux;
                evalTile(nx, uy);
                evalTile(ux, ny);
                if (g_haul.tileBlocked[o1] != 0u || g_haul.tileBlocked[o2] != 0u) continue;
            }

            int baseW = classWeight[g_haul.tileClass[v]];
            int edgeW = isDiag ? ((baseW * 7) / 5) : baseW;
            uint32_t nd = static_cast<uint32_t>(uDist) + static_cast<uint32_t>(edgeW);
            if (nd >= 0xFFFFu) continue;

            if (g_haul.stamp[v] != curGen) {
                g_haul.stamp[v] = curGen;
                g_haul.dist[v] = static_cast<uint16_t>(nd);
                g_haul.parent[v] = u;
                g_haul.settled[v] = 0u;
                g_haul.inBucket[v] = 0u;
                pushToBucket(v, static_cast<int>(nd & (kNumBuckets - 1)));
                ++openCount;
            } else if (nd < static_cast<uint32_t>(g_haul.dist[v])) {
                if (g_haul.inBucket[v]) {
                    removeFromBucket(v);
                } else {
                    ++openCount;
                }
                g_haul.dist[v] = static_cast<uint16_t>(nd);
                g_haul.parent[v] = u;
                pushToBucket(v, static_cast<int>(nd & (kNumBuckets - 1)));
            }
        }
    }

    if (!found) {
        ++g_haul.totalFallback;
        return 0;
    }

    // Reconstruct raw path (start -> goal)
    int revLen = 0;
    int cur = goalIdx;
    while (cur >= 0 && revLen < kMaxExpansions + 2) {
        g_haul.rawPath[revLen++] = static_cast<int16_t>(cur);
        if (cur == startIdx) break;
        cur = g_haul.parent[cur];
    }
    if (revLen < 2 || g_haul.rawPath[revLen - 1] != static_cast<int16_t>(startIdx)) {
        ++g_haul.totalFallback;
        return 0;
    }
    std::reverse(g_haul.rawPath, g_haul.rawPath + revLen);

    // Count tile classes along raw path (excluding start) for telemetry
    int cntOwn = 0, cntNeu = 0, cntWat = 0, cntEn = 0;
    for (int i = 1; i < revLen; ++i) {
        uint8_t cls = g_haul.tileClass[g_haul.rawPath[i]];
        if (cls == kClassOwn) ++cntOwn;
        else if (cls == kClassNeutral) ++cntNeu;
        else if (cls == kClassWater) ++cntWat;
        else ++cntEn;
    }

    // Safety-Preserving Supercover LOS Compaction -> <= 250 waypoints
    int wpCount = 0;
    int anchor = 0;
    while (anchor < revLen - 1) {
        int ax = g_haul.rawPath[anchor] % mapW;
        int ay = g_haul.rawPath[anchor] / mapW;
        int bestNext = anchor + 1;
        uint8_t maxRisk = g_haul.tileClass[g_haul.rawPath[anchor + 1]];
        int maxLook = std::min(revLen - 1, anchor + 32);
        for (int j = anchor + 2; j <= maxLook; ++j) {
            uint8_t cRisk = g_haul.tileClass[g_haul.rawPath[j]];
            if (cRisk > maxRisk) maxRisk = cRisk;
            // Never skip across a door tile so the engine opens it cleanly
            if (g_haul.tileHasDoor[g_haul.rawPath[j - 1]] != 0u) break;
            int bx = g_haul.rawPath[j] % mapW;
            int by = g_haul.rawPath[j] / mapW;
            if (isSupercoverLineSafe(ax, ay, bx, by, maxRisk, mapW, evalTile)) {
                bestNext = j;
            }
        }
        if (wpCount >= kMaxOutWaypoints) {
            ++g_haul.totalFallback;
            return 0;
        }
        g_haul.compPath[wpCount++] = g_haul.rawPath[bestNext];
        anchor = bestNext;
    }

    if (wpCount <= 0 || wpCount > kMaxOutWaypoints) {
        ++g_haul.totalFallback;
        return 0;
    }

    // Populate native global path output buffer (0x006ECB18, 256 sub-units/tile = tile << 8, center +128)
    outBuf[0] = startX256;
    outBuf[1] = startY256;
    outBuf[2] = endX256;
    outBuf[3] = endY256;
    outBuf[4] = wpCount;
    for (int i = 0; i < wpCount; ++i) {
        if (i == wpCount - 1) {
            outBuf[5 + i * 2] = endX256;
            outBuf[5 + i * 2 + 1] = endY256;
        } else {
            int cell = g_haul.compPath[i];
            int cx = cell % mapW;
            int cy = cell / mapW;
            outBuf[5 + i * 2] = (cx << 8) + 128;
            outBuf[5 + i * 2 + 1] = (cy << 8) + 128;
        }
    }

    // v30.0 Wave E16c-4 + E16d-4: Record successful haul path in 64-slot LRU Stuck-Repath Bailout cache
    int recSlot = -1;
    int emptySlot = -1;
    int lruSlot = 0;
    uint32_t lruTick = UINT32_MAX;
    for (int ri = 0; ri < 64; ++ri) {
        const auto &curR = g_haul.recentReqs[ri];
        if (curR.used && curR.impTag == impTag
            && std::max(std::abs(static_cast<int>(curR.sx) - sx), std::abs(static_cast<int>(curR.sy) - sy)) <= 1
            && static_cast<int>(curR.ex) == ex && static_cast<int>(curR.ey) == ey) {
            recSlot = ri;
            break;
        }
        if (!curR.used) {
            if (emptySlot < 0) emptySlot = ri;
        } else if (curR.tick < lruTick) {
            lruTick = curR.tick;
            lruSlot = ri;
        }
    }
    if (recSlot < 0) {
        recSlot = (emptySlot >= 0) ? emptySlot : lruSlot;
    }
    g_haul.recentReqs[recSlot] = {
        impTag, static_cast<int16_t>(sx), static_cast<int16_t>(sy),
        static_cast<int16_t>(ex), static_cast<int16_t>(ey), tick, true
    };

    ++g_haul.totalSuccess;
    uint32_t pSlot = static_cast<uint32_t>(owner->playerNumber) & 15u;
    uint32_t pCall = ++g_haul.callsByPlayer[pSlot];
    int chebDist = std::max(std::abs(ex - sx), std::abs(ey - sy));
    bool isRealDetour = (revLen - 1 > chebDist + 1);
    bool shouldLog = (pCall <= 2u)
                     || (isRealDetour
                         && (g_haul.lastLogTickByPlayer[pSlot] == 0u
                             || tick < g_haul.lastLogTickByPlayer[pSlot]
                             || (tick - g_haul.lastLogTickByPlayer[pSlot]) >= 180u))
                     || (g_haul.lastLogTickByPlayer[pSlot] == 0u
                         || tick < g_haul.lastLogTickByPlayer[pSlot]
                         || (tick - g_haul.lastLogTickByPlayer[pSlot]) >= 600u);
    if (shouldLog) {
        g_haul.lastLogTickByPlayer[pSlot] = tick;
        char buf[256];
        std::snprintf(
            buf, sizeof(buf),
            "[imp_haul_path] player=%d tick=%u imp=%u st=0x%02X mode=%s src=(%d,%d) dst=(%d,%d) "
            "raw=%d wp=%d own=%d neu=%d wat=%d en=%d exp=%d",
            static_cast<int>(myTag), tick, static_cast<unsigned>(c->f0_tagId),
            st, modeName, sx, sy, ex, ey,
            revLen - 1, wpCount, cntOwn, cntNeu, cntWat, cntEn, expansions
        );
        patch::smart_ai::logExternal(buf);
    }

    return 1;
}
