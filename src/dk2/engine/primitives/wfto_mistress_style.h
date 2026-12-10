//
// WFTO-style (War for the Overworld) AAA 3D Mesh Sculpting, Fluid Animation & Lighting
// for the Dark Mistress (Succubus aesthetic).
// 100% client-side, non-destructive, MP-safe.
//
#ifndef FLAME_WFTO_MISTRESS_STYLE_H
#define FLAME_WFTO_MISTRESS_STYLE_H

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

namespace dk2::wfto_mistress {

    enum class MistressAnim : uint8_t {
        None = 0,
        Idle,     // Mis-Idle*, Mistress-Pray*, Mistress-Research*, Mis-Happy, MIS-dance, Mis_Eat, Mis_Drink
        Move,     // Mis_Walk*, Mis-Run*, MIS_WalkBack*
        Combat,   // Mis-Melee*, Mistress_Slash, Mistress_Swing, Mis_whip, Mis-Angry
        Magic,    // MIS_Magic*, mis-elec, g_MIS-elec
        Other,    // Other Mistress poses (torture, die, stunned, etc.)
    };

    inline bool containsIcase(const char *hay, const char *needle) {
        if (!hay || !needle || !needle[0]) return false;
        size_t nlen = std::strlen(needle);
        for (const char *p = hay; *p; ++p) {
            size_t i = 0;
            while (i < nlen && p[i]) {
                char a = (p[i] >= 'A' && p[i] <= 'Z') ? (char) (p[i] + 32) : p[i];
                char b = (needle[i] >= 'A' && needle[i] <= 'Z') ? (char) (needle[i] + 32) : needle[i];
                if (a != b) break;
                ++i;
            }
            if (i == nlen) return true;
        }
        return false;
    }

    inline bool startsWithIcase(const char *s, const char *pref) {
        if (!s || !pref) return false;
        for (; *pref; ++s, ++pref) {
            if (!*s) return false;
            char a = (*s >= 'A' && *s <= 'Z') ? (char) (*s + 32) : *s;
            char b = (*pref >= 'A' && *pref <= 'Z') ? (char) (*pref + 32) : *pref;
            if (a != b) return false;
        }
        return true;
    }

    inline MistressAnim classifyMistressMesh(MyMeshResourceHolder *holder) {
        if (!holder) return MistressAnim::None;
        const auto &entries = MyStringHashMap_MyMeshResourceHolder_instance.entries;
        uint32_t idx = holder->mapIdx;
        if (!entries.buf || idx >= entries.maxCount) return MistressAnim::None;
        const char *name = entries.buf[idx].name;

        struct CachedMistress {
            const char *namePtr = nullptr;
            MistressAnim anim = MistressAnim::None;
        };
        static const void *s_lastBuf = nullptr;
        static std::unordered_map<uint32_t, CachedMistress> s_cache;
        if (s_lastBuf != (const void *) entries.buf) {
            s_cache.clear();
            s_lastBuf = (const void *) entries.buf;
        }
        auto it = s_cache.find(idx);
        if (it != s_cache.end() && it->second.namePtr == name) return it->second.anim;

        MistressAnim kind = MistressAnim::None;
        if (name && name[0]) {
            bool isMis = startsWithIcase(name, "Mis-")
                      || startsWithIcase(name, "Mis_")
                      || startsWithIcase(name, "Mistress")
                      || startsWithIcase(name, "G_Mis-")
                      || startsWithIcase(name, "G_Mis_");
            if (isMis && !containsIcase(name, "BED")) {
                if (containsIcase(name, "Magic") || containsIcase(name, "elec")) {
                    kind = MistressAnim::Magic;
                } else if (containsIcase(name, "Melee") || containsIcase(name, "Slash")
                           || containsIcase(name, "Swing") || containsIcase(name, "whip")
                           || containsIcase(name, "Angry")) {
                    kind = MistressAnim::Combat;
                } else if (containsIcase(name, "Walk") || containsIcase(name, "Run")) {
                    kind = MistressAnim::Move;
                } else if (containsIcase(name, "Idle") || containsIcase(name, "Pray")
                           || containsIcase(name, "Research") || containsIcase(name, "dance")
                           || containsIcase(name, "Happy") || containsIcase(name, "Entrance")) {
                    kind = MistressAnim::Idle;
                } else {
                    kind = MistressAnim::Other;
                }
            }
        }
        s_cache[idx] = CachedMistress{name, kind};
        return kind;
    }

    struct MistressTransform {
        Mat3x3f mat;
        Vec3f pos;
        Color3f color;
        MistressAnim anim;
        float tSec;
        float phase;
    };

    inline MistressTransform computeMistressTransform(
            MyMeshResourceHolder *holder,
            const Mat3x3f &baseMat,
            const Vec3f &basePos,
            const Color3f &baseColor) {
        MistressTransform out{baseMat, basePos, baseColor, MistressAnim::None, 0.0f, 0.0f};
        MistressAnim anim = classifyMistressMesh(holder);
        out.anim = anim;
        if (anim == MistressAnim::None) return out;

        float tSec = (float) GetTickCount() * 0.001f;
        float phase = basePos.x * 1.17f + basePos.y * 1.93f;
        out.tSec = tSec;
        out.phase = phase;

        // WFTO Succubus / High-Fashion Dark Fantasy proportions:
        // Tall, slender, regal posture (xy * 0.94, z * 1.11) + living animation micro-dynamics!
        float sx = 0.94f;
        float sy = 0.94f;
        float sz = 1.11f;
        float tiltRoll = 0.0f;

        if (anim == MistressAnim::Idle) {
            // Subtle sensuous breathing & poised regal sway
            float breath = std::sin(tSec * 2.25f + phase);
            sz *= (1.0f + 0.016f * breath);
            sx *= (1.0f - 0.008f * breath);
            sy *= (1.0f - 0.008f * breath);
            tiltRoll = 0.025f * std::sin(tSec * 1.35f + phase);
        } else if (anim == MistressAnim::Move) {
            // Predatory graceful hip/stride roll in sync with walk/run cycle
            float stride = std::sin(tSec * 6.8f + phase);
            tiltRoll = 0.048f * stride;
            sz *= (1.0f + 0.018f * std::fabs(stride));
        } else if (anim == MistressAnim::Combat) {
            // Sharp predatory lunge energy + deep crimson blade glint
            float strike = 0.5f + 0.5f * std::sin(tSec * 11.0f + phase);
            sz *= (1.0f + 0.025f * strike);
            out.color.r = out.color.r * 1.06f + 18.0f * strike;
            out.color.g = out.color.g * 0.94f + 4.0f * strike;
            out.color.b = out.color.b * 1.02f + 12.0f * strike;
        } else if (anim == MistressAnim::Magic) {
            // Arcane lightning/spell charge: slight levitation poise + vivid amethyst-crimson aura + real 3D light emission!
            float surge = 0.55f + 0.45f * std::sin(tSec * 9.5f + phase);
            out.pos.z += 0.04f * surge;
            sz *= (1.0f + 0.03f * surge);
            out.color.r = out.color.r * 1.08f + 26.0f * surge;
            out.color.g = out.color.g * 0.92f + 8.0f * surge;
            out.color.b = out.color.b * 1.15f + 34.0f * surge;
            aaa_lighting::registerMistressSpellLight(out.pos, surge);
        }

        float cr = std::cos(tiltRoll);
        float sr = std::sin(tiltRoll);
        // Scale + subtle lateral roll around local Y axis
        Mat3x3f localXform{.m = {
                { sx * cr, 0.0f, sx * sr },
                { 0.0f,    sy,   0.0f    },
                { -sz * sr, 0.0f, sz * cr },
        }};
        out.mat = baseMat * localXform;

        // Subtle WFTO obsidian-crimson luxury sheen grading (rich dark armor, luminous porcelain skin)
        out.color.r = out.color.r * 1.03f;
        out.color.g = out.color.g * 0.97f;
        out.color.b = out.color.b * 1.04f;
        return out;
    }

    // Procedural WFTO anatomical silhouette refinement (zero seam cracks, UV-safe):
    // Gently refines waistline poise and upper-body elegance + living breathing contour.
    inline Vec3f sculptMistressVertex(const MistressTransform &mx, const Vec3f &v) {
        if (mx.anim == MistressAnim::None) return v;

        // Normalize height across typical DK2 humanoid mesh (~0.0 feet to ~0.75 head)
        float h = v.z;
        // Subtle hourglass waist refinement around mid-torso (h ~ 0.34..0.52)
        float waistDist = (h - 0.43f) / 0.11f;
        float waistCurve = std::exp(-waistDist * waistDist);
        float xyScale = 1.0f - 0.075f * waistCurve;

        // Subtle upper-torso breathing expansion (chest/shoulders h ~ 0.54..0.68)
        if (mx.anim == MistressAnim::Idle || mx.anim == MistressAnim::Magic) {
            float chestDist = (h - 0.59f) / 0.10f;
            float chestCurve = std::exp(-chestDist * chestDist);
            float breath = std::sin(mx.tSec * 2.25f + mx.phase);
            xyScale += 0.024f * chestCurve * breath;
        }
        return Vec3f{v.x * xyScale, v.y * xyScale, v.z};
    }

}  // namespace dk2::wfto_mistress

#endif // FLAME_WFTO_MISTRESS_STYLE_H
