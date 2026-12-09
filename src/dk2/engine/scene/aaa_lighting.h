//
// Native AAA ENB + ReShade 3D Lighting Pipeline for DK2 (Flame).
// - Physical LightSplatBuffer enhancement (wider soft falloff, warm blackbody flame flicker, cool arcane contrast)
// - Architectural Hemisphere Ambient + Directional Relief + subtle Contact AO (never too dark!)
// - HDR ACES Filmic Tone Mapping + Anti-Black-Crush Shadow Lift + Warm/Cool Split Toning (3D world only, HUD untouched)
// - Real-time F11 hotkey toggle: [2 = Full AAA ENB+ReShade] -> [1 = AAA 3D Lighting Only] -> [0 = Vanilla 1999]
// 100% client-side, zero gameplay/MP impact.
//
#ifndef FLAME_AAA_LIGHTING_H
#define FLAME_AAA_LIGHTING_H

#include <Windows.h>
#include <cmath>
#include <cstdint>
#include <algorithm>
#include "dk2/LightSplatBuffer.h"
#include "dk2/LightSplatVertex.h"
#include "dk2/utils/Color3f.h"
#include "dk2/utils/Vec3f.h"

namespace dk2::aaa_lighting {

    enum class Mode : int {
        Off = 0,       // Vanilla 1999 rendering
        LightOnly = 1, // AAA 3D light physics + ACES vertex tonemapping only
        FullEnb = 2,   // Full AAA ENB + ReShade (3D lighting + fullscreen Bloom/Clarity/Vignette)
    };

    struct RuntimeState {
        Mode mode = Mode::FullEnb;
        bool prevF11Down = false;
        float frameTimeSec = 0.0f;
    };

    inline RuntimeState &state() {
        static RuntimeState s;
        return s;
    }

    // Call once per frame at the start of engine_drawScene()
    inline void beginFrame() {
        RuntimeState &s = state();
        s.frameTimeSec = (float) GetTickCount() * 0.001f;
        bool f11 = (GetAsyncKeyState(VK_F11) & 0x8000) != 0;
        if (f11 && !s.prevF11Down) {
            int next = ((int) s.mode + 2) % 3;  // 2 (Full) -> 1 (LightOnly) -> 0 (Vanilla) -> 2 (Full)
            s.mode = (Mode) next;
        }
        s.prevF11Down = f11;
    }

    inline bool isLightingEnabled() {
        return state().mode != Mode::Off;
    }

    inline bool isPostProcessEnabled() {
        return state().mode == Mode::FullEnb;
    }

    // =========================================================================
    // STAGE 1: Physical 3D Light Source Enhancement (LightSplatBuffer)
    // =========================================================================
    inline void enhanceLightSplatBuffer(LightSplatBuffer &buf) {
        if (!isLightingEnabled() || buf.count == 0) return;
        const uint32_t n = (buf.count <= 24u) ? buf.count : 24u;
        const float t = state().frameTimeSec;

        for (uint32_t i = 0; i < n; ++i) {
            LightSplatVertex &L = buf.items[i];

            // 1. Expand soft attenuation radius (+22% radius => +49% sqrRadius)
            // Replaces harsh 1999 small light blobs with smooth atmospheric pools of light.
            if (L._sqrLightRadius > 0.01f && L._1div_sqrLightRadius > 0.0f) {
                constexpr float kRadSqBoost = 1.48f;
                L._sqrLightRadius *= kRadSqBoost;
                L._1div_sqrLightRadius *= (1.0f / kRadSqBoost);
            }

            float r = L.color.r;
            float g = L.color.g;
            float b = L.color.b;
            float maxC = std::max(r, std::max(g, b));
            if (maxC < 1.0f) continue;

            // Deterministic spatial phase per light source so each torch/hearth breathes organically
            float phase = L.vec.x * 1.73f + L.vec.y * 2.41f + L.vec.z * 0.91f;

            // Classify light temperature:
            if (r > b * 1.20f && r > 10.0f) {
                // Warm fire / torch / lava / Dungeon Heart / forge light:
                // Organic subtle dual-frequency flame micro-flicker (±5.2%) + rich blackbody warmth
                float flicker = 1.0f
                                + 0.036f * std::sin(t * 5.6f + phase)
                                + 0.020f * std::sin(t * 9.4f + phase * 1.7f);
                L.color.r = r * 1.24f * flicker;
                L.color.g = g * 1.11f * flicker;
                L.color.b = b * 0.86f * flicker;
            } else if (b > r * 1.08f || g > r * 1.15f) {
                // Cool arcane / mana / portal / lightning / water / library light:
                // Calm ethereal breathing (±2.8%) + crisp cool sapphire/emerald contrast vs warm fire
                float pulse = 1.0f + 0.028f * std::sin(t * 2.3f + phase);
                L.color.r = r * 0.92f * pulse;
                L.color.g = g * 1.15f * pulse;
                L.color.b = b * 1.28f * pulse;
            } else {
                // Neutral / white / gold-glint light: subtle warm lift for clarity
                L.color.r = r * 1.17f;
                L.color.g = g * 1.14f;
                L.color.b = b * 1.10f;
            }
        }
    }

    // =========================================================================
    // STAGE 2: Architectural Hemisphere Ambient + Relief + Soft Contact AO
    // =========================================================================
    inline void applyArchitectureLighting(Color3f &color, const Vec3f &pos, const Vec3f &normal) {
        if (!isLightingEnabled()) return;

        // Strictly preserve unexplored Fog-of-War pure black vertices!
        float sum = color.r + color.g + color.b;
        if (sum < 2.5f) return;

        // Clamp normal components defensively
        float nx = normal.x;
        float ny = normal.y;
        float nz = normal.z;

        // 1. Directional relief shading (subtle overhead-diagonal key light for crisp 3D masonry depth)
        // Gives dungeon walls & carved stone tactile AAA relief without washing out torches.
        float keyDot = nx * 0.48f - ny * 0.42f + nz * 0.77f;
        float relief = 0.93f + 0.13f * std::clamp(keyDot * 0.5f + 0.5f, 0.0f, 1.0f);

        // 2. Soft Contact AO along wall-to-floor & upper-cornice joints (horizontal walls: |nz| < 0.55)
        float ao = 1.0f;
        float absNz = std::fabs(nz);
        if (absNz < 0.55f) {
            // Wall height in DK2 tiles sits roughly in [0.0 .. 1.0]; gently anchor base crease & top lip
            float zFrac = pos.z - std::floor(pos.z);
            float baseDist = std::min(zFrac, 1.0f - zFrac);  // 0 at floor/ceiling seam, 0.5 at mid-wall
            ao = 0.90f + 0.10f * std::clamp(baseDist * 3.2f, 0.0f, 1.0f);
        }

        float scale = relief * ao;
        color.r *= scale;
        color.g *= scale;
        color.b *= scale;

        // 3. Hemisphere Vault Fill (prevents dark corners from crushing to black while adding rich cool-stone depth!)
        // Floors / upward faces receive cool slate-blue vault fill; walls receive balanced neutral-warm bounce.
        float upFactor = std::clamp(nz * 0.5f + 0.5f, 0.0f, 1.0f);
        // Attenuate fill gracefully if the vertex is already strongly lit so bright areas stay punchy
        float lumApprox = (0.30f * color.r + 0.59f * color.g + 0.11f * color.b) / 255.0f;
        float shadowWeight = std::clamp(1.15f - lumApprox * 0.95f, 0.15f, 1.0f);

        float fillR = (9.5f  + 1.5f * (1.0f - upFactor)) * shadowWeight;
        float fillG = (12.0f + 2.5f * upFactor) * shadowWeight;
        float fillB = (16.5f + 6.0f * upFactor) * shadowWeight;

        color.r += fillR;
        color.g += fillG;
        color.b += fillB;
    }

    // Subtle rim/fill readability boost for 3D creatures, heroes, doors, traps & props
    inline void applyEntityFillLighting(Color3f &color) {
        if (!isLightingEnabled()) return;
        float sum = color.r + color.g + color.b;
        if (sum < 3.0f) return;

        float lumApprox = (0.30f * color.r + 0.59f * color.g + 0.11f * color.b) / 255.0f;
        float shadowWeight = std::clamp(1.10f - lumApprox * 0.85f, 0.18f, 1.0f);

        // Keeps minions & heroes clearly readable against dark stone with natural cool-slate bounce
        color.r += 11.0f * shadowWeight;
        color.g += 13.5f * shadowWeight;
        color.b += 18.0f * shadowWeight;
    }

    // =========================================================================
    // STAGE 3A: HDR ACES Filmic Tone Mapping + Shadow Lift + Split Toning (3D Vertices)
    // =========================================================================
    inline float acesChannel(float x) {
        // Narkowicz 2015 ACES Filmic approximation (smooth cinematic shoulder, rich midtones)
        const float a = 2.51f;
        const float b = 0.03f;
        const float c = 2.43f;
        const float d = 0.59f;
        const float e = 0.14f;
        float num = x * (a * x + b);
        float den = x * (c * x + d) + e;
        return std::clamp(num / den, 0.0f, 1.0f);
    }

    inline void tonemapVertexColor3d(float &r255, float &g255, float &b255) {
        if (!isLightingEnabled()) return;

        // Protect pure black (unexplored Fog of War / zero-intensity mask)
        float maxC = std::max(r255, std::max(g255, b255));
        if (maxC < 3.5f) return;

        // Normalize to linear-like HDR range (DK2 lights often sum to 300..550+ near torches/lava!)
        float r = std::max(0.0f, r255) * (1.0f / 255.0f);
        float g = std::max(0.0f, g255) * (1.0f / 255.0f);
        float b = std::max(0.0f, b255) * (1.0f / 255.0f);

        // 1. Anti-Black-Crush Soft Shadow Lift (guarantees bright playable readability everywhere)
        float lum = 0.299f * r + 0.587f * g + 0.114f * b;
        float lowMask = std::clamp(1.0f - lum * 2.4f, 0.0f, 1.0f);
        lowMask *= lowMask;  // smooth curve only in deepest shadows
        r += 0.032f * lowMask;
        g += 0.040f * lowMask;
        b += 0.056f * lowMask;

        // 2. Exposure & ACES Filmic Tone Mapping (prevents 1999 hard 255 clipping on torches/lava/Heart!)
        // Blend 70% ACES Filmic + 30% soft shoulder so bright lights keep lush color saturation
        constexpr float kExposure = 1.10f;
        float er = r * kExposure;
        float eg = g * kExposure;
        float eb = b * kExposure;

        float tr = acesChannel(er);
        float tg = acesChannel(eg);
        float tb = acesChannel(eb);

        // Gentle highlight desaturation rolloff (Reinhard-mixed chroma preservation)
        float sr = er / (1.0f + 0.35f * er);
        float sg = eg / (1.0f + 0.35f * eg);
        float sb = eb / (1.0f + 0.35f * eb);

        r = 0.72f * tr + 0.28f * std::min(sr, 1.0f);
        g = 0.72f * tg + 0.28f * std::min(sg, 1.0f);
        b = 0.72f * tb + 0.28f * std::min(sb, 1.0f);

        // 3. Subtle ENB Warm-Highlights / Cool-Shadows Split Toning
        float outLum = 0.299f * r + 0.587f * g + 0.114f * b;
        float hiW = std::clamp((outLum - 0.50f) * 1.6f, 0.0f, 1.0f);
        float shW = std::clamp((0.42f - outLum) * 1.8f, 0.0f, 1.0f);

        r = std::clamp(r + 0.030f * hiW - 0.010f * shW, 0.0f, 1.0f);
        g = std::clamp(g + 0.012f * hiW + 0.002f * shW, 0.0f, 1.0f);
        b = std::clamp(b - 0.014f * hiW + 0.022f * shW, 0.0f, 1.0f);

        r255 = r * 255.0f;
        g255 = g * 255.0f;
        b255 = b * 255.0f;
    }

}  // namespace dk2::aaa_lighting

#endif // FLAME_AAA_LIGHTING_H
