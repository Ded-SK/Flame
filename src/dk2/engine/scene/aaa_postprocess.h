//
// Native Fullscreen ENB + ReShade Post-Processor for DK2 3D Viewport (post-EndScene, pre-2D-HUD).
// - Dual-Scale Separable Gaussian HDR Bloom (tight glowing torch/magic halo + wide atmospheric light bleed)
// - ReShade Local Clarity (zero-cost unsharp micro-contrast from quarter-res luminance)
// - Adaptive Vibrance (lifts muted stone/bronze/ruby tones without over-saturating bright lights)
// - Soft Cinematic Filmic Vignette (8.5% edge falloff, bright crisp center, Fog-of-War strictly protected)
// Zero per-frame heap allocations; supports both 32-bit BGRA and 16-bit RGB565 surfaces cleanly.
//
#ifndef FLAME_AAA_POSTPROCESS_H
#define FLAME_AAA_POSTPROCESS_H

#include <ddraw.h>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <algorithm>
#include <vector>
#include "aaa_lighting.h"

namespace dk2::aaa_postprocess {

    struct RgbF {
        float r, g, b;
    };

    struct PostBuffers {
        int bw = 0;
        int bh = 0;
        int bw2 = 0;
        int bh2 = 0;
        std::vector<RgbF> brightQ;   // W/4 x H/4 bright-pass & tight bloom
        std::vector<RgbF> tempQ;     // W/4 x H/4 separable scratch
        std::vector<RgbF> wideE;     // W/8 x H/8 wide atmospheric bloom
        std::vector<RgbF> tempE;     // W/8 x H/8 separable scratch
        std::vector<float> lumQ;     // W/4 x H/4 local average luminance for ReShade Clarity
        std::vector<float> lumTmpQ;

        void ensureSize(int w, int h) {
            int nw = std::max(8, w >> 2);
            int nh = std::max(8, h >> 2);
            if (nw == bw && nh == bh) return;
            bw = nw;
            bh = nh;
            bw2 = std::max(4, bw >> 1);
            bh2 = std::max(4, bh >> 1);
            brightQ.assign((size_t) bw * bh, RgbF{0, 0, 0});
            tempQ.assign((size_t) bw * bh, RgbF{0, 0, 0});
            wideE.assign((size_t) bw2 * bh2, RgbF{0, 0, 0});
            tempE.assign((size_t) bw2 * bh2, RgbF{0, 0, 0});
            lumQ.assign((size_t) bw * bh, 0.0f);
            lumTmpQ.assign((size_t) bw * bh, 0.0f);
        }
    };

    inline PostBuffers &buffers() {
        static PostBuffers b;
        return b;
    }

    // 7-tap separable Gaussian blur on RgbF buffer (weights sum = 1.0)
    inline void blurRgb7(std::vector<RgbF> &buf, std::vector<RgbF> &tmp, int w, int h) {
        static constexpr float kW[4] = {0.265f, 0.215f, 0.112f, 0.0405f};
        // Horizontal
        for (int y = 0; y < h; ++y) {
            const RgbF *src = &buf[(size_t) y * w];
            RgbF *dst = &tmp[(size_t) y * w];
            for (int x = 0; x < w; ++x) {
                float r = src[x].r * kW[0];
                float g = src[x].g * kW[0];
                float b = src[x].b * kW[0];
                for (int d = 1; d <= 3; ++d) {
                    int xl = (x - d >= 0) ? (x - d) : 0;
                    int xr = (x + d < w) ? (x + d) : (w - 1);
                    r += (src[xl].r + src[xr].r) * kW[d];
                    g += (src[xl].g + src[xr].g) * kW[d];
                    b += (src[xl].b + src[xr].b) * kW[d];
                }
                dst[x] = RgbF{r, g, b};
            }
        }
        // Vertical
        for (int y = 0; y < h; ++y) {
            RgbF *dst = &buf[(size_t) y * w];
            int y0 = y;
            int ym1 = (y > 0) ? y - 1 : 0, yp1 = (y + 1 < h) ? y + 1 : h - 1;
            int ym2 = (y > 1) ? y - 2 : 0, yp2 = (y + 2 < h) ? y + 2 : h - 1;
            int ym3 = (y > 2) ? y - 3 : 0, yp3 = (y + 3 < h) ? y + 3 : h - 1;
            const RgbF *r0 = &tmp[(size_t) y0 * w];
            const RgbF *rm1 = &tmp[(size_t) ym1 * w], *rp1 = &tmp[(size_t) yp1 * w];
            const RgbF *rm2 = &tmp[(size_t) ym2 * w], *rp2 = &tmp[(size_t) yp2 * w];
            const RgbF *rm3 = &tmp[(size_t) ym3 * w], *rp3 = &tmp[(size_t) yp3 * w];
            for (int x = 0; x < w; ++x) {
                dst[x].r = r0[x].r * kW[0]
                         + (rm1[x].r + rp1[x].r) * kW[1]
                         + (rm2[x].r + rp2[x].r) * kW[2]
                         + (rm3[x].r + rp3[x].r) * kW[3];
                dst[x].g = r0[x].g * kW[0]
                         + (rm1[x].g + rp1[x].g) * kW[1]
                         + (rm2[x].g + rp2[x].g) * kW[2]
                         + (rm3[x].g + rp3[x].g) * kW[3];
                dst[x].b = r0[x].b * kW[0]
                         + (rm1[x].b + rp1[x].b) * kW[1]
                         + (rm2[x].b + rp2[x].b) * kW[2]
                         + (rm3[x].b + rp3[x].b) * kW[3];
            }
        }
    }

    // 5-tap separable Gaussian blur on scalar luminance (for ReShade Clarity local average)
    inline void blurFloat5(std::vector<float> &buf, std::vector<float> &tmp, int w, int h) {
        static constexpr float kW[3] = {0.36f, 0.24f, 0.08f};
        for (int y = 0; y < h; ++y) {
            const float *src = &buf[(size_t) y * w];
            float *dst = &tmp[(size_t) y * w];
            for (int x = 0; x < w; ++x) {
                int xl1 = (x > 0) ? x - 1 : 0, xr1 = (x + 1 < w) ? x + 1 : w - 1;
                int xl2 = (x > 1) ? x - 2 : 0, xr2 = (x + 2 < w) ? x + 2 : w - 1;
                dst[x] = src[x] * kW[0] + (src[xl1] + src[xr1]) * kW[1] + (src[xl2] + src[xr2]) * kW[2];
            }
        }
        for (int y = 0; y < h; ++y) {
            float *dst = &buf[(size_t) y * w];
            int ym1 = (y > 0) ? y - 1 : 0, yp1 = (y + 1 < h) ? y + 1 : h - 1;
            int ym2 = (y > 1) ? y - 2 : 0, yp2 = (y + 2 < h) ? y + 2 : h - 1;
            const float *r0 = &tmp[(size_t) y * w];
            const float *rm1 = &tmp[(size_t) ym1 * w], *rp1 = &tmp[(size_t) yp1 * w];
            const float *rm2 = &tmp[(size_t) ym2 * w], *rp2 = &tmp[(size_t) yp2 * w];
            for (int x = 0; x < w; ++x) {
                dst[x] = r0[x] * kW[0] + (rm1[x] + rp1[x]) * kW[1] + (rm2[x] + rp2[x]) * kW[2];
            }
        }
    }

    inline uint8_t clampByte(float v) {
        int iv = (int) (v + 0.5f);
        return (uint8_t) (iv < 0 ? 0 : (iv > 255 ? 255 : iv));
    }

    inline void processBgra32(uint8_t *basePtr, int pitch, int w, int h) {
        PostBuffers &pb = buffers();
        pb.ensureSize(w, h);
        const int bw = pb.bw;
        const int bh = pb.bh;
        const int bw2 = pb.bw2;
        const int bh2 = pb.bh2;

        // 1. Quarter-Res Downsample + Soft-Knee Bright-Pass Extraction (torches, lava, Heart, spells, gold)
        // Soft knee threshold at lum ~ 0.56 with color preservation (avoids harsh white glare)
        constexpr float kThresh = 0.54f;
        constexpr float kKnee   = 0.24f;
        for (int by = 0; by < bh; ++by) {
            int sy0 = std::min(h - 1, by * 4 + 1);
            int sy1 = std::min(h - 1, by * 4 + 3);
            const uint8_t *row0 = basePtr + (size_t) sy0 * pitch;
            const uint8_t *row1 = basePtr + (size_t) sy1 * pitch;
            RgbF *bOut = &pb.brightQ[(size_t) by * bw];
            float *lOut = &pb.lumQ[(size_t) by * bw];

            for (int bx = 0; bx < bw; ++bx) {
                int sx0 = std::min(w - 1, bx * 4 + 1) * 4;
                int sx1 = std::min(w - 1, bx * 4 + 3) * 4;
                // Average 2x2 sub-samples inside each 4x4 block (fast & anti-aliased!)
                float b = ((float) row0[sx0] + row0[sx1] + row1[sx0] + row1[sx1]) * (0.25f / 255.0f);
                float g = ((float) row0[sx0 + 1] + row0[sx1 + 1] + row1[sx0 + 1] + row1[sx1 + 1]) * (0.25f / 255.0f);
                float r = ((float) row0[sx0 + 2] + row0[sx1 + 2] + row1[sx0 + 2] + row1[sx1 + 2]) * (0.25f / 255.0f);

                float lum = 0.299f * r + 0.587f * g + 0.114f * b;
                lOut[bx] = lum;

                // Soft-knee bright pass: responds to both high luminance AND rich saturated fire/magic
                float peak = std::max(lum, 0.78f * std::max(r, std::max(g, b)));
                float soft = std::clamp(peak - kThresh + kKnee, 0.0f, 2.0f * kKnee);
                float contrib = (soft * soft) / (4.0f * kKnee + 1e-5f);
                float excess = std::max(peak - kThresh, contrib);
                if (excess > 0.002f) {
                    float gain = (excess / (peak + 1e-4f)) * 1.15f;
                    bOut[bx] = RgbF{r * gain, g * gain, b * gain};
                } else {
                    bOut[bx] = RgbF{0.0f, 0.0f, 0.0f};
                }
            }
        }

        // 2. Build Wide Eighth-Res Bloom from Quarter-Res before tight blur
        for (int y2 = 0; y2 < bh2; ++y2) {
            int y0 = std::min(bh - 1, y2 * 2);
            int y1 = std::min(bh - 1, y2 * 2 + 1);
            const RgbF *r0 = &pb.brightQ[(size_t) y0 * bw];
            const RgbF *r1 = &pb.brightQ[(size_t) y1 * bw];
            RgbF *dst = &pb.wideE[(size_t) y2 * bw2];
            for (int x2 = 0; x2 < bw2; ++x2) {
                int x0 = std::min(bw - 1, x2 * 2);
                int x1 = std::min(bw - 1, x2 * 2 + 1);
                dst[x2].r = 0.25f * (r0[x0].r + r0[x1].r + r1[x0].r + r1[x1].r);
                dst[x2].g = 0.25f * (r0[x0].g + r0[x1].g + r1[x0].g + r1[x1].g);
                dst[x2].b = 0.25f * (r0[x0].b + r0[x1].b + r1[x0].b + r1[x1].b);
            }
        }

        // 3. Dual-Scale Separable Gaussian Blur:
        //    - Tight halo on W/4 (1 pass)
        //    - Wide atmospheric glow on W/8 (2 passes)
        //    - Local average luminance on W/4 (1 pass for ReShade Clarity)
        blurRgb7(pb.brightQ, pb.tempQ, bw, bh);
        blurRgb7(pb.wideE, pb.tempE, bw2, bh2);
        blurRgb7(pb.wideE, pb.tempE, bw2, bh2);
        blurFloat5(pb.lumQ, pb.lumTmpQ, bw, bh);

        // Combine Tight + Wide bloom into pb.brightQ (zero extra lookup in full-res composite!)
        for (int by = 0; by < bh; ++by) {
            int y2 = std::min(bh2 - 1, by >> 1);
            const RgbF *wRow = &pb.wideE[(size_t) y2 * bw2];
            RgbF *qRow = &pb.brightQ[(size_t) by * bw];
            for (int bx = 0; bx < bw; ++bx) {
                int x2 = std::min(bw2 - 1, bx >> 1);
                // Balanced ENB bloom weights: crisp inner glow + velvety atmospheric light spill
                qRow[bx].r = std::min(0.85f, qRow[bx].r * 0.34f + wRow[x2].r * 0.38f);
                qRow[bx].g = std::min(0.85f, qRow[bx].g * 0.34f + wRow[x2].g * 0.38f);
                qRow[bx].b = std::min(0.85f, qRow[bx].b * 0.34f + wRow[x2].b * 0.38f);
            }
        }

        // 4. Full-Resolution Composite: Screen-Blend Bloom + ReShade Clarity + Adaptive Vibrance + Soft Vignette
        const float invW = 1.0f / (float) w;
        const float invH = 1.0f / (float) h;
        const float scaleX = (float) (bw - 1) * invW;
        const float scaleY = (float) (bh - 1) * invH;

        for (int y = 0; y < h; ++y) {
            uint8_t *px = basePtr + (size_t) y * pitch;
            float fy = (float) y * scaleY;
            int iy0 = (int) fy;
            int iy1 = (iy0 + 1 < bh) ? (iy0 + 1) : (bh - 1);
            float wy1 = fy - (float) iy0;
            float wy0 = 1.0f - wy1;

            const RgbF *bRow0 = &pb.brightQ[(size_t) iy0 * bw];
            const RgbF *bRow1 = &pb.brightQ[(size_t) iy1 * bw];
            const float *lRow0 = &pb.lumQ[(size_t) iy0 * bw];
            const float *lRow1 = &pb.lumQ[(size_t) iy1 * bw];

            // Precompute vertical vignette component once per scanline
            float ny = ((float) y * invH - 0.5f) * 2.0f;
            float ny2 = ny * ny;

            for (int x = 0; x < w; ++x) {
                uint8_t ub = px[0];
                uint8_t ug = px[1];
                uint8_t ur = px[2];

                // Fast-path Fog-of-War & pure-black border protection (never grays out unexplored tiles!)
                uint8_t maxU = (ur > ug) ? ((ur > ub) ? ur : ub) : ((ug > ub) ? ug : ub);
                if (maxU <= 4u) {
                    // Still allow very soft atmospheric bloom bleed from adjacent torches onto near edges
                    float fx = (float) x * scaleX;
                    int ix0 = (int) fx;
                    int ix1 = (ix0 + 1 < bw) ? (ix0 + 1) : (bw - 1);
                    float wx1 = fx - (float) ix0;
                    float wx0 = 1.0f - wx1;
                    float br = (bRow0[ix0].r * wx0 + bRow0[ix1].r * wx1) * wy0
                             + (bRow1[ix0].r * wx0 + bRow1[ix1].r * wx1) * wy1;
                    float bg = (bRow0[ix0].g * wx0 + bRow0[ix1].g * wx1) * wy0
                             + (bRow1[ix0].g * wx0 + bRow1[ix1].g * wx1) * wy1;
                    float bb = (bRow0[ix0].b * wx0 + bRow0[ix1].b * wx1) * wy0
                             + (bRow1[ix0].b * wx0 + bRow1[ix1].b * wx1) * wy1;
                    if (br + bg + bb > 0.04f) {
                        px[0] = clampByte((float) ub + bb * 110.0f);
                        px[1] = clampByte((float) ug + bg * 110.0f);
                        px[2] = clampByte((float) ur + br * 110.0f);
                    }
                    px += 4;
                    continue;
                }

                float b = (float) ub * (1.0f / 255.0f);
                float g = (float) ug * (1.0f / 255.0f);
                float r = (float) ur * (1.0f / 255.0f);

                // Bilinear sample from combined dual-scale bloom + local luminance
                float fx = (float) x * scaleX;
                int ix0 = (int) fx;
                int ix1 = (ix0 + 1 < bw) ? (ix0 + 1) : (bw - 1);
                float wx1 = fx - (float) ix0;
                float wx0 = 1.0f - wx1;

                float w00 = wx0 * wy0, w10 = wx1 * wy0;
                float w01 = wx0 * wy1, w11 = wx1 * wy1;

                float bloomR = bRow0[ix0].r * w00 + bRow0[ix1].r * w10 + bRow1[ix0].r * w01 + bRow1[ix1].r * w11;
                float bloomG = bRow0[ix0].g * w00 + bRow0[ix1].g * w10 + bRow1[ix0].g * w01 + bRow1[ix1].g * w11;
                float bloomB = bRow0[ix0].b * w00 + bRow0[ix1].b * w10 + bRow1[ix0].b * w01 + bRow1[ix1].b * w11;
                float avgLum = lRow0[ix0]   * w00 + lRow0[ix1]   * w10 + lRow1[ix0]   * w01 + lRow1[ix1]   * w11;

                // A. ReShade Local Clarity (tactile stone/armor micro-contrast, gated gently in deep shadows)
                float lum = 0.299f * r + 0.587f * g + 0.114f * b;
                float detail = std::clamp(lum - avgLum, -0.22f, 0.22f);
                float clarityAmt = 0.15f * std::clamp(lum * 3.0f, 0.0f, 1.0f);
                r = std::max(0.0f, r + detail * clarityAmt);
                g = std::max(0.0f, g + detail * clarityAmt);
                b = std::max(0.0f, b + detail * clarityAmt);

                // B. Physical Screen-Blend HDR Bloom (velvety ENB glow, never harshly clips highlights!)
                r = r + bloomR * (1.0f - r * 0.72f);
                g = g + bloomG * (1.0f - g * 0.72f);
                b = b + bloomB * (1.0f - b * 0.72f);

                // C. ReShade Adaptive Vibrance (+13% on muted tones, 0% on already saturated tones)
                float mx = std::max(r, std::max(g, b));
                float mn = std::min(r, std::min(g, b));
                float sat = mx - mn;
                float vib = 0.13f * (1.0f - std::min(sat * 1.4f, 1.0f));
                float nl = 0.299f * r + 0.587f * g + 0.114f * b;
                r = r + (r - nl) * vib;
                g = g + (g - nl) * vib;
                b = b + (b - nl) * vib;

                // D. Soft Cinematic Vignette (~8.5% at extreme corners, 100% clear center!)
                float nx = ((float) x * invW - 0.5f) * 2.0f;
                float r2 = nx * nx + ny2;  // 0 at center, 2 at corners
                float vig = 1.0f - 0.044f * r2;
                r *= vig;
                g *= vig;
                b *= vig;

                px[0] = clampByte(b * 255.0f);
                px[1] = clampByte(g * 255.0f);
                px[2] = clampByte(r * 255.0f);
                px += 4;
            }
        }
    }

    inline void applyEnbPostProcess(LPDIRECTDRAWSURFACE4 offScreen, int sceneW, int sceneH) {
        if (!aaa_lighting::isPostProcessEnabled()) return;
        if (!offScreen || sceneW < 64 || sceneH < 64) return;

        DDSURFACEDESC2 desc;
        std::memset(&desc, 0, sizeof(desc));
        desc.dwSize = sizeof(DDSURFACEDESC2);
        if (FAILED(offScreen->Lock(nullptr, &desc, DDLOCK_WAIT, nullptr))) {
            return;
        }
        int w = (desc.dwWidth > 0) ? std::min(sceneW, (int) desc.dwWidth) : sceneW;
        int h = (desc.dwHeight > 0) ? std::min(sceneH, (int) desc.dwHeight) : sceneH;
        if (desc.lpSurface && desc.lPitch > 0 && w >= 64 && h >= 64) {
            if (desc.ddpfPixelFormat.dwRGBBitCount == 32) {
                processBgra32((uint8_t *) desc.lpSurface, (int) desc.lPitch, w, h);
            } else if (desc.ddpfPixelFormat.dwRGBBitCount == 16) {
                // Fallback for 16-bit RGB565/RGB555 surfaces: unpack to persistent 32-bit scratch, run full ENB, repack cleanly
                static std::vector<uint8_t> s_scratch32;
                const int p32 = w * 4;
                const size_t need = (size_t) p32 * h;
                if (s_scratch32.size() < need) s_scratch32.resize(need);
                const bool is565 = (desc.ddpfPixelFormat.dwGBitMask == 0x07E0u);
                const uint8_t *srcBase = (const uint8_t *) desc.lpSurface;
                for (int y = 0; y < h; ++y) {
                    const uint16_t *sr = (const uint16_t *) (srcBase + (size_t) y * desc.lPitch);
                    uint8_t *dr = s_scratch32.data() + (size_t) y * p32;
                    if (is565) {
                        for (int x = 0; x < w; ++x) {
                            uint16_t v = sr[x];
                            dr[0] = (uint8_t) ((v & 0x1Fu) << 3);
                            dr[1] = (uint8_t) (((v >> 5) & 0x3Fu) << 2);
                            dr[2] = (uint8_t) (((v >> 11) & 0x1Fu) << 3);
                            dr[3] = 255;
                            dr += 4;
                        }
                    } else {
                        for (int x = 0; x < w; ++x) {
                            uint16_t v = sr[x];
                            dr[0] = (uint8_t) ((v & 0x1Fu) << 3);
                            dr[1] = (uint8_t) (((v >> 5) & 0x1Fu) << 3);
                            dr[2] = (uint8_t) (((v >> 10) & 0x1Fu) << 3);
                            dr[3] = 255;
                            dr += 4;
                        }
                    }
                }
                processBgra32(s_scratch32.data(), p32, w, h);
                uint8_t *dstBase = (uint8_t *) desc.lpSurface;
                for (int y = 0; y < h; ++y) {
                    const uint8_t *sr = s_scratch32.data() + (size_t) y * p32;
                    uint16_t *dr = (uint16_t *) (dstBase + (size_t) y * desc.lPitch);
                    if (is565) {
                        for (int x = 0; x < w; ++x) {
                            dr[x] = (uint16_t) (((sr[2] >> 3) << 11) | ((sr[1] >> 2) << 5) | (sr[0] >> 3));
                            sr += 4;
                        }
                    } else {
                        for (int x = 0; x < w; ++x) {
                            dr[x] = (uint16_t) (((sr[2] >> 3) << 10) | ((sr[1] >> 3) << 5) | (sr[0] >> 3));
                            sr += 4;
                        }
                    }
                }
            }
        }
        offScreen->Unlock(nullptr);
    }

}  // namespace dk2::aaa_postprocess

#endif // FLAME_AAA_POSTPROCESS_H
