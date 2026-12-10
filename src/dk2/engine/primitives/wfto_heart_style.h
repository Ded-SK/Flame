//
// WFTO-inspired (War for the Overworld) visual mesh & animation styling for DK2 Dungeon Heart.
// 100% client-side, non-destructive (never mutates cached mesh/object state), MP-safe.
//
#ifndef FLAME_WFTO_HEART_STYLE_H
#define FLAME_WFTO_HEART_STYLE_H

#include <Windows.h>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include "dk2_globals.h"
#include "dk2/MyMeshResourceHolder.h"
#include "dk2/MyStringHashMap_MyMeshResourceHolder_entry.h"
#include "dk2/math/mat.h"
#include "dk2/math/vec.h"
#include "dk2/math/color.h"
#include "dk2/engine/scene/aaa_lighting.h"

namespace dk2::wfto_heart {

    enum class HeartPart : uint8_t {
        None = 0,
        Core,    // Dungeon centre / DUNGEON0..3 / DungeonCentre_DECAY
        Arches,  // DHeart Arches
        Steps,   // DHeart BigSteps
        Plug,    // DHeartPlug*
        Portal,  // Portal Crystal / Portal Gem (emits cool ice-sapphire 3D light!)
    };

    inline bool containsIcase(const char *hay, const char *needle) {
        if (!hay || !needle || !needle[0]) return false;
        size_t nlen = std::strlen(needle);
        for (const char *p = hay; *p; ++p) {
            size_t i = 0;
            while (i < nlen && p[i]) {
                char a = p[i];
                char b = needle[i];
                if (a >= 'A' && a <= 'Z') a = (char) (a + ('a' - 'A'));
                if (b >= 'A' && b <= 'Z') b = (char) (b + ('a' - 'A'));
                if (a != b) break;
                ++i;
            }
            if (i == nlen) return true;
        }
        return false;
    }

    inline HeartPart classifyMesh(MyMeshResourceHolder *holder) {
        if (!holder) return HeartPart::None;
        const auto &entries = MyStringHashMap_MyMeshResourceHolder_instance.entries;
        uint32_t idx = holder->mapIdx;
        if (!entries.buf || idx >= entries.maxCount) return HeartPart::None;
        const char *name = entries.buf[idx].name;

        struct CachedPart {
            const char *namePtr = nullptr;
            HeartPart part = HeartPart::None;
        };
        static const void *s_lastBuf = nullptr;
        static std::unordered_map<uint32_t, CachedPart> s_cache;
        if (s_lastBuf != (const void *) entries.buf) {
            s_cache.clear();
            s_lastBuf = (const void *) entries.buf;
        }
        auto it = s_cache.find(idx);
        if (it != s_cache.end() && it->second.namePtr == name) return it->second.part;

        HeartPart part = HeartPart::None;
        if (name && name[0]) {
            if (containsIcase(name, "DHeart Arches")) {
                part = HeartPart::Arches;
            } else if (containsIcase(name, "DHeart BigSteps")) {
                part = HeartPart::Steps;
            } else if (containsIcase(name, "DHeartPlug")) {
                part = HeartPart::Plug;
            } else if (containsIcase(name, "Dungeon centre")
                       || containsIcase(name, "DungeonCentre")
                       || containsIcase(name, "DUNGEON0")
                       || containsIcase(name, "DUNGEON1")
                       || containsIcase(name, "DUNGEON2")
                       || containsIcase(name, "DUNGEON3")) {
                part = HeartPart::Core;
            } else if (containsIcase(name, "Portal")) {
                part = HeartPart::Portal;
            }
        }
        s_cache[idx] = CachedPart{name, part};
        return part;
    }

    struct HeartTransform {
        Mat3x3f mat;
        Vec3f pos;
        Color3f color;
        HeartPart part;
        float beat;
    };

    // Smooth WFTO lub-dub heartbeat waveform in [0..1] (period = 1.65s)
    inline float computeLubDubBeat(float tSec) {
        const float period = 1.65f;
        float phase = std::fmod(tSec, period) / period;
        float d1 = (phase - 0.14f) / 0.070f;
        float d2 = (phase - 0.31f) / 0.062f;
        float b1 = std::exp(-d1 * d1);
        float b2 = 0.56f * std::exp(-d2 * d2);
        return (b1 + b2 > 1.0f) ? 1.0f : (b1 + b2);
    }

    inline HeartTransform computeHeartTransform(
            MyMeshResourceHolder *holder,
            const Mat3x3f &baseMat,
            const Vec3f &basePos,
            const Color3f &baseColor) {
        HeartTransform out{baseMat, basePos, baseColor, HeartPart::None, 0.0f};
        HeartPart part = classifyMesh(holder);
        out.part = part;
        if (part == HeartPart::None) return out;

        float tSec = (float) GetTickCount() * 0.001f;
        float beat = computeLubDubBeat(tSec);
        out.beat = beat;

        if (part == HeartPart::Portal) {
            aaa_lighting::registerPortalLight(basePos);
            return out;
        }
        if (part == HeartPart::Core) {
            aaa_lighting::registerHeartLight(basePos, beat);
            // WFTO Underlord Core: tall slender crystal-obelisk silhouette, majestic slow Z rotation,
            // subtle hover bobbing, organic lub-dub scale pulse & restrained deep ruby inner glow.
            float angle = tSec * 0.24f;
            float c = std::cos(angle);
            float s = std::sin(angle);
            float pulseXY = 0.91f * (1.0f + 0.055f * beat);
            float pulseZ  = 1.24f * (1.0f + 0.045f * beat);
            Mat3x3f localXform{.m = {
                    { c * pulseXY, -s * pulseXY, 0.0f   },
                    { s * pulseXY,  c * pulseXY, 0.0f   },
                    { 0.0f,         0.0f,        pulseZ },
            }};
            out.mat = baseMat * localXform;
            out.pos.z += 0.038f * std::sin(tSec * 1.45f);
            // Deep obsidian-crimson pulse (eye-friendly, never blown-out)
            out.color.r = out.color.r * 0.96f + 0.15f * beat;
            out.color.g = out.color.g * 0.80f + 0.024f * beat;
            out.color.b = out.color.b * 0.84f + 0.018f * beat;
        } else if (part == HeartPart::Arches) {
            // WFTO Gothic Obsidian Cage: taller, sharper arches with cool dark steel-slate grading
            // and a whisper of warm crimson bounce light on each heartbeat.
            Mat3x3f archScale{.m = {
                    { 0.97f, 0.0f,  0.0f  },
                    { 0.0f,  0.97f, 0.0f  },
                    { 0.0f,  0.0f,  1.13f },
            }};
            out.mat = baseMat * archScale;
            out.color.r = out.color.r * 0.82f + 0.045f * beat;
            out.color.g = out.color.g * 0.86f + 0.010f * beat;
            out.color.b = out.color.b * 0.96f;
        } else if (part == HeartPart::Steps || part == HeartPart::Plug) {
            // Cool dark WFTO basalt tone for the stairs/base plug
            out.color.r = out.color.r * 0.86f + 0.025f * beat;
            out.color.g = out.color.g * 0.88f;
            out.color.b = out.color.b * 0.95f;
        }
        return out;
    }

    // Subtle procedural WFTO crystalline-spire vertex sculpting for Core & Gothic taper for Arches
    inline Vec3f sculptHeartVertex(HeartPart part, const Vec3f &v) {
        if (part == HeartPart::Core) {
            // Gently taper upper half into a sharper WFTO monolithic crystal apex & crisp 8-facet silhouette
            float r = std::sqrt(v.x * v.x + v.y * v.y);
            if (r > 0.001f) {
                float theta = std::atan2(v.y, v.x);
                float facet = 1.0f + 0.055f * std::cos(theta * 6.0f);
                float taper = (v.z > 0.0f) ? (1.0f - 0.14f * std::fmin(v.z, 1.2f)) : 1.0f;
                return Vec3f{v.x * facet * taper, v.y * facet * taper, v.z};
            }
        } else if (part == HeartPart::Arches) {
            // Slightly pinch upper Gothic arch crown inward for a predatory WFTO silhouette
            if (v.z > 0.35f) {
                float t = std::fmin((v.z - 0.35f) * 0.16f, 0.12f);
                return Vec3f{v.x * (1.0f - t), v.y * (1.0f - t), v.z};
            }
        }
        return v;
    }

}  // namespace dk2::wfto_heart

#endif // FLAME_WFTO_HEART_STYLE_H
