//
// Created by DiaLight on 7/23/2026.
//
#include "dk2_functions.h"
#include "dk2_globals.h"
#include "dk2/engine/primitive/2d/world/CEngineAnimMesh.h"
#include "dk2/SceneObject2E.h"
#include "dk2/MyCESurfScale.h"
#include "dk2/engine/primitive/resource/CAnimMeshResource.h"
#include "dk2/MyCESurfHandle.h"
#include "dk2/MyScaledSurface.h"
#include "dk2/MyMeshResourceHolder.h"
#include "dk2/utils/Uv2f.h"
#include "tools/visual_debug.h"
#include "dk2/LightSplatBuffer.h"
#include "dk2/math/vec.h"
#include "dk2/math/color.h"
#include "dk2/MeshVertEx.h"
#include "dk2/Obj571B47.h"
#include "dk2/Obj599A8D.h"
#include "dk2/SprsAnimHeader.h"
#include "dk2/AnimVertEx.h"
#include "dk2/utils/Idx3ub.h"
#include "dk2/engine/scene/Vertex_flags.h"
#include "dk2/engine/scene/RenderState_flags.h"
#include "patches/opengl/visual_value.h"
#include "wfto_heart_style.h"
#include "wfto_mistress_style.h"
#include "dk2/engine/scene/aaa_lighting.h"


namespace dk2 {

    Uv2f UQ15_to_Uv2f(uint32_t uv_UQ15);

}

void dk2::CEngineAnimMesh::_addRenderObj(int a1, SceneObject2E *a2) {
    if (a1 >= 2000) {
        this->addRenderObj_ge2000(a1 - 2000, a2);
        return;
    }
    if (a1 >= 1000) {
        this->addRenderObj_lt2000(a1 - 1000, a2);
        return;
    }
    this->addRenderObj_lt1000(a1, a2);
}

void dk2::CEngineAnimMesh::addRenderObj_lt1000(int a2, SceneObject2E *a3) {
    static VisualBool disable("CEngine.AnimMesh_lt1000::disable");
    if (disable) return;

    CAnimMeshResource *Resource = (CAnimMeshResource *) MyMeshResourceHolder_getResource(this->f50_pMeshHolder);

    SprsAnimHeader *pHeader = &Resource->buf[a2];
    MyScaledSurface *v5 = MyEntryBuf_MyScaledSurface_getByIdx(pHeader->MyScaledSurface_idx);
    Color3f baseColor = v5->color21 + this->f3C_color3C;
    wfto_heart::HeartTransform hx = wfto_heart::computeHeartTransform(
            this->f50_pMeshHolder, this->f10_matrix, this->f4_vec4, baseColor);
    wfto_mistress::MistressTransform mx = wfto_mistress::computeMistressTransform(
            this->f50_pMeshHolder, hx.mat, hx.pos, hx.color);
    const Mat3x3f &useMat = (mx.anim != wfto_mistress::MistressAnim::None) ? mx.mat : hx.mat;
    const Vec3f   &usePos = (mx.anim != wfto_mistress::MistressAnim::None) ? mx.pos : hx.pos;
    const Color3f &useCol = (mx.anim != wfto_mistress::MistressAnim::None) ? mx.color : hx.color;
    __renderFun_setSceneObject2E(
            a3,
            1,
            (Mat3x3f *) &useMat,
            (Vec3f *) &usePos,
            this->f38__diffusionAlpha,
            this->f48_flags & 0x10000);

    LightSplatBuffer v63;
    v63.count = 0;

    Color3f color = useCol;

    Vec3f v45;
    ((Mat3x3f &) useMat).multiplyVec(&v45, &Resource->pos);
    if ((a3->renderFlags_x2[0] & RenderState_useLightSplat) != 0) {
        v63.build(
                this->f58_pObj571B47,
                this->field_68,
                useMat,
                usePos + v45);
        aaa_lighting::enhanceLightSplatBuffer(v63);
    }
    auto evalHeartVert = [&](uint8_t vidx) {
        float useTime = (mx.anim != wfto_mistress::MistressAnim::None)
                        ? wfto_mistress::smoothAnimTime(this->field_60, this->field_64)
                        : this->field_60;
        Resource->sub_57E5B0(a2, useTime, (__int64) (double) this->field_64, vidx, &g_vec_766A78[vidx]);
        if (hx.part == wfto_heart::HeartPart::Core || hx.part == wfto_heart::HeartPart::Arches) {
            g_vec_766A78[vidx] = wfto_heart::sculptHeartVertex(hx.part, g_vec_766A78[vidx]);
        } else if (mx.anim != wfto_mistress::MistressAnim::None) {
            g_vec_766A78[vidx] = wfto_mistress::sculptMistressVertex(mx, g_vec_766A78[vidx]);
        }
    };

    // v20.2 Option B: Real-time 4x Curved PN-Triangles Subdivision (shared vertices, single flush, Forced LOD 0)!
    if (mx.anim != wfto_mistress::MistressAnim::None && pHeader->lod_list[0] > 0) {
        int triCount = (int) pHeader->lod_list[0];
        const Idx3ub *tris = pHeader->plod_list[0];
        Vec3f basePos[256];
        Vec3f baseNorm[256];
        float baseU[256];
        float baseV[256];
        int16_t vertMap[256];
        std::fill_n(vertMap, 256, (int16_t) -1);

        Vec3f subP[256];
        Vec3f subN[256];
        float subU[256];
        float subV[256];
        int subCount = 0;

        auto mapOrigVert = [&](uint8_t idx) -> int {
            if (vertMap[idx] >= 0) return (int) vertMap[idx];
            evalHeartVert(idx);
            basePos[idx] = g_vec_766A78[idx];
            AnimVertEx *av = &pHeader->AnimVertEx_base[idx];
            baseNorm[idx] = wfto_mistress::safeNormalize(av->vec);
            Uv2f uv = UQ15_to_Uv2f(av->uv);
            baseU[idx] = uv.u;
            baseV[idx] = uv.v;
            if (subCount >= 255) return -1;
            int slot = subCount++;
            vertMap[idx] = (int16_t) slot;
            subP[slot] = basePos[idx];
            subN[slot] = baseNorm[idx];
            subU[slot] = baseU[idx];
            subV[slot] = baseV[idx];
            return slot;
        };

        // Tiny open-addressed edge table (512 slots) to share PN edge midpoints cleanly (max <= 255 total verts!)
        uint32_t edgeKey[512] = {};
        uint8_t edgeSlot[512] = {};
        auto mapEdgeMid = [&](uint8_t a, uint8_t b) -> int {
            uint8_t lo = (a < b) ? a : b;
            uint8_t hi = (a < b) ? b : a;
            uint32_t key = (((uint32_t) lo + 1u) << 16) | ((uint32_t) hi + 1u);
            uint32_t h = ((uint32_t) lo * 2654435761u ^ (uint32_t) hi * 40503u) & 511u;
            for (int step = 0; step < 512; ++step) {
                uint32_t idx = (h + (uint32_t) step) & 511u;
                if (edgeKey[idx] == key) return (int) edgeSlot[idx];
                if (edgeKey[idx] == 0u) {
                    if (subCount >= 255) return -1;
                    int slot = subCount++;
                    edgeKey[idx] = key;
                    edgeSlot[idx] = (uint8_t) slot;
                    subP[slot] = wfto_mistress::pnCurvedMidpoint(basePos[lo], baseNorm[lo], basePos[hi], baseNorm[hi]);
                    subN[slot] = wfto_mistress::safeNormalize(baseNorm[lo] + baseNorm[hi]);
                    subU[slot] = 0.5f * (baseU[lo] + baseU[hi]);
                    subV[slot] = 0.5f * (baseV[lo] + baseV[hi]);
                    return slot;
                }
            }
            return -1;
        };

        uint8_t outI[480], outJ[480], outK[480];
        int outTris = 0;
        for (int i = 0; i < triCount && outTris + 4 <= 480; ++i) {
            uint8_t ia = tris[i].i, ib = tris[i].j, ic = tris[i].k;
            int sa = mapOrigVert(ia);
            int sb = mapOrigVert(ib);
            int sc = mapOrigVert(ic);
            if (sa < 0 || sb < 0 || sc < 0) break;
            int mab = mapEdgeMid(ia, ib);
            int mbc = mapEdgeMid(ib, ic);
            int mca = mapEdgeMid(ic, ia);
            if (mab >= 0 && mbc >= 0 && mca >= 0) {
                outI[outTris] = (uint8_t) sa;  outJ[outTris] = (uint8_t) mab; outK[outTris] = (uint8_t) mca; ++outTris;
                outI[outTris] = (uint8_t) mab; outJ[outTris] = (uint8_t) sb;  outK[outTris] = (uint8_t) mbc; ++outTris;
                outI[outTris] = (uint8_t) mca; outJ[outTris] = (uint8_t) mbc; outK[outTris] = (uint8_t) sc;  ++outTris;
                outI[outTris] = (uint8_t) mab; outJ[outTris] = (uint8_t) mbc; outK[outTris] = (uint8_t) mca; ++outTris;
            } else {
                outI[outTris] = (uint8_t) sa;  outJ[outTris] = (uint8_t) sb;  outK[outTris] = (uint8_t) sc;  ++outTris;
            }
        }

        if (outTris > 0 && subCount > 0) {
            int savedArrCount = g_RenderData_arr_count;
            if (savedArrCount < subCount) {
                memset(g_vertexFlags + savedArrCount, 0, (size_t) (subCount - savedArrCount));
                for (int zi = savedArrCount; zi < subCount; ++zi) g_RenderData_instance_arr[zi].vtxIdx = -1;
            }
            for (int s = 0; s < subCount; ++s) {
                g_vec_766A78[s] = subP[s];
                g_RenderData_addViewProj((uint8_t) s, &g_vec_766A78[s]);
            }
            for (int t = 0; t < outTris; ++t) {
                g_RenderData_apply(outI[t], outJ[t], outK[t]);
            }
            for (int s = 0; s < subCount; ++s) {
                if ((g_vertexFlags[s] & Vertex_unvisitedColorUv) != 0) {
                    Vec3f rel = subP[s] - v45;
                    Color3f cOut = color;
                    Vec3f nLocal = subN[s];
                    v63.accumulatePreBaked(&cOut, &rel, &nLocal);
                    Vec3f wn = useMat * nLocal;
                    aaa_lighting::applyEntityLighting(cOut, usePos, &wn, subP[s].z);
                    Uv2f uv{subU[s], subV[s]};
                    g_Vertex_setColorUv((uint8_t) s, &cOut, &uv);
                }
            }
            g_RenderData_arr_count = subCount;
            applyIndxs_sub_58AC20();
            g_RenderData_arr_count = savedArrCount;
            this->f50_pMeshHolder->markUsed();
            return;
        }
    }
    for (int i = 0; i < pHeader->lod_list[this->field_78]; ++i) {
        Idx3ub tri = pHeader->plod_list[this->field_78][i];

        if (!g_vertexFlags[tri.i]) {
            evalHeartVert(tri.i);
            g_RenderData_addViewProj(tri.i, &g_vec_766A78[tri.i]);
        }
        if (!g_vertexFlags[tri.j]) {
            evalHeartVert(tri.j);
            g_RenderData_addViewProj(tri.j, &g_vec_766A78[tri.j]);
        }
        if (!g_vertexFlags[tri.k]) {
            evalHeartVert(tri.k);
            g_RenderData_addViewProj(tri.k, &g_vec_766A78[tri.k]);
        }
        g_RenderData_apply(tri.i, tri.j, tri.k);

        if ((g_vertexFlags[tri.i] & Vertex_unvisitedColorUv) != 0) {
            AnimVertEx *v24 = &pHeader->AnimVertEx_base[tri.i];
            if (g_vertexFlags[tri.i]) evalHeartVert(tri.i);

            Vec3f a3a = g_vec_766A78[tri.i] - v45;
            Color3f a2a = color;
            v63.accumulatePreBaked(&a2a, &a3a, &v24->vec);
            Vec3f wnI = useMat * v24->vec;
            aaa_lighting::applyEntityLighting(a2a, usePos, &wnI, g_vec_766A78[tri.i].z);

            Uv2f uv = UQ15_to_Uv2f(v24->uv);
            g_Vertex_setColorUv(tri.i, &a2a, &uv);
        }
        if ((g_vertexFlags[tri.j] & Vertex_unvisitedColorUv) != 0) {
            AnimVertEx *v28 = &pHeader->AnimVertEx_base[tri.j];
            if (g_vertexFlags[tri.j]) evalHeartVert(tri.j);

            Vec3f v62 = g_vec_766A78[tri.j] - v45;
            Color3f a2a = color;
            v63.accumulatePreBaked(&a2a, &v62, &v28->vec);
            Vec3f wnJ = useMat * v28->vec;
            aaa_lighting::applyEntityLighting(a2a, usePos, &wnJ, g_vec_766A78[tri.j].z);

            Uv2f uv = UQ15_to_Uv2f(v28->uv);
            g_Vertex_setColorUv(tri.j, &a2a, &uv);
        }
        if ((g_vertexFlags[tri.k] & Vertex_unvisitedColorUv) != 0) {
            AnimVertEx *v31 = &pHeader->AnimVertEx_base[tri.k];
            if (g_vertexFlags[tri.k]) evalHeartVert(tri.k);

            Vec3f v50 = g_vec_766A78[tri.k] - v45;
            Color3f a2a = color;
            v63.accumulatePreBaked(&a2a, &v50, &v31->vec);
            Vec3f wnK = useMat * v31->vec;
            aaa_lighting::applyEntityLighting(a2a, usePos, &wnK, g_vec_766A78[tri.k].z);

            Uv2f uv = UQ15_to_Uv2f(v31->uv);
            g_Vertex_setColorUv(tri.k, &a2a, &uv);
        }
    }
    applyIndxs_sub_58AC20();
    this->f50_pMeshHolder->markUsed();
}

void dk2::CEngineAnimMesh::addRenderObj_lt2000(int a2, SceneObject2E *a3) {
    static VisualBool disable("CEngine.AnimMesh_lt2000::disable");
    if (disable) return;

    CAnimMeshResource *Resource = (CAnimMeshResource *) MyMeshResourceHolder_getResource(this->f50_pMeshHolder);
    int v6 = this->f48_flags & 0x10000;
    SprsAnimHeader *pHeader = &Resource->buf[a2];

    float f38__diffusionAlpha = this->f38__diffusionAlpha;
    wfto_heart::HeartTransform hx = wfto_heart::computeHeartTransform(
            this->f50_pMeshHolder, this->f10_matrix, this->f4_vec4, this->f3C_color3C);
    wfto_mistress::MistressTransform mx = wfto_mistress::computeMistressTransform(
            this->f50_pMeshHolder, hx.mat, hx.pos, hx.color);
    Mat3x3f &p_f10_matrix = (mx.anim != wfto_mistress::MistressAnim::None) ? mx.mat : hx.mat;
    Vec3f   &usePos2      = (mx.anim != wfto_mistress::MistressAnim::None) ? mx.pos : hx.pos;
    __renderFun_setSceneObject2E(a3, 1, &p_f10_matrix, &usePos2, f38__diffusionAlpha, v6);
    float f1D_colorMult = MyEntryBuf_MyScaledSurface_getByIdx(pHeader->MyScaledSurface_idx)->colorMult;

    LightSplatBuffer v118;
    v118.count = 0;
    Color3f color = (mx.anim != wfto_mistress::MistressAnim::None) ? mx.color : hx.color;

    Vec3f v74 = p_f10_matrix * Resource->pos;
    if ((this->f48_flags & 4) == 0) {
        v118.build(this->f58_pObj571B47, this->field_68, p_f10_matrix, usePos2 + v74);
        aaa_lighting::enhanceLightSplatBuffer(v118);
    }

    auto evalHeartVert2 = [&](uint8_t vidx) {
        float useTime = (mx.anim != wfto_mistress::MistressAnim::None)
                        ? wfto_mistress::smoothAnimTime(this->field_60, this->field_64)
                        : this->field_60;
        Resource->sub_57E5B0(a2, useTime, (__int64) (double) this->field_64, vidx, &g_vec_766A78[vidx]);
        if (hx.part == wfto_heart::HeartPart::Core || hx.part == wfto_heart::HeartPart::Arches) {
            g_vec_766A78[vidx] = wfto_heart::sculptHeartVertex(hx.part, g_vec_766A78[vidx]);
        } else if (mx.anim != wfto_mistress::MistressAnim::None) {
            g_vec_766A78[vidx] = wfto_mistress::sculptMistressVertex(mx, g_vec_766A78[vidx]);
        }
    };

    // v20.2 Option B: Real-time 4x Curved PN-Triangles EnvMap sheen (shared vertices, single flush, Forced LOD 0 + Vertex-K fix)!
    if (mx.anim != wfto_mistress::MistressAnim::None && pHeader->lod_list[0] > 0) {
        int triCount = (int) pHeader->lod_list[0];
        const Idx3ub *tris = pHeader->plod_list[0];
        Vec3f basePos[256];
        Vec3f baseNorm[256];
        int16_t vertMap[256];
        std::fill_n(vertMap, 256, (int16_t) -1);

        Vec3f subP[256];
        Vec3f subN[256];
        int subCount = 0;

        auto mapOrigVert2 = [&](uint8_t idx) -> int {
            if (vertMap[idx] >= 0) return (int) vertMap[idx];
            evalHeartVert2(idx);
            basePos[idx] = g_vec_766A78[idx];
            baseNorm[idx] = wfto_mistress::safeNormalize(pHeader->AnimVertEx_base[idx].vec);
            if (subCount >= 255) return -1;
            int slot = subCount++;
            vertMap[idx] = (int16_t) slot;
            subP[slot] = basePos[idx];
            subN[slot] = baseNorm[idx];
            return slot;
        };

        uint32_t edgeKey[512] = {};
        uint8_t edgeSlot[512] = {};
        auto mapEdgeMid2 = [&](uint8_t a, uint8_t b) -> int {
            uint8_t lo = (a < b) ? a : b;
            uint8_t hi = (a < b) ? b : a;
            uint32_t key = (((uint32_t) lo + 1u) << 16) | ((uint32_t) hi + 1u);
            uint32_t h = ((uint32_t) lo * 2654435761u ^ (uint32_t) hi * 40503u) & 511u;
            for (int step = 0; step < 512; ++step) {
                uint32_t idx = (h + (uint32_t) step) & 511u;
                if (edgeKey[idx] == key) return (int) edgeSlot[idx];
                if (edgeKey[idx] == 0u) {
                    if (subCount >= 255) return -1;
                    int slot = subCount++;
                    edgeKey[idx] = key;
                    edgeSlot[idx] = (uint8_t) slot;
                    subP[slot] = wfto_mistress::pnCurvedMidpoint(basePos[lo], baseNorm[lo], basePos[hi], baseNorm[hi]);
                    subN[slot] = wfto_mistress::safeNormalize(baseNorm[lo] + baseNorm[hi]);
                    return slot;
                }
            }
            return -1;
        };

        uint8_t outI[480], outJ[480], outK[480];
        int outTris = 0;
        for (int i = 0; i < triCount && outTris + 4 <= 480; ++i) {
            uint8_t ia = tris[i].i, ib = tris[i].j, ic = tris[i].k;
            int sa = mapOrigVert2(ia);
            int sb = mapOrigVert2(ib);
            int sc = mapOrigVert2(ic);
            if (sa < 0 || sb < 0 || sc < 0) break;
            int mab = mapEdgeMid2(ia, ib);
            int mbc = mapEdgeMid2(ib, ic);
            int mca = mapEdgeMid2(ic, ia);
            if (mab >= 0 && mbc >= 0 && mca >= 0) {
                outI[outTris] = (uint8_t) sa;  outJ[outTris] = (uint8_t) mab; outK[outTris] = (uint8_t) mca; ++outTris;
                outI[outTris] = (uint8_t) mab; outJ[outTris] = (uint8_t) sb;  outK[outTris] = (uint8_t) mbc; ++outTris;
                outI[outTris] = (uint8_t) mca; outJ[outTris] = (uint8_t) mbc; outK[outTris] = (uint8_t) sc;  ++outTris;
                outI[outTris] = (uint8_t) mab; outJ[outTris] = (uint8_t) mbc; outK[outTris] = (uint8_t) mca; ++outTris;
            } else {
                outI[outTris] = (uint8_t) sa;  outJ[outTris] = (uint8_t) sb;  outK[outTris] = (uint8_t) sc;  ++outTris;
            }
        }

        if (outTris > 0 && subCount > 0) {
            int savedArrCount = g_RenderData_arr_count;
            if (savedArrCount < subCount) {
                memset(g_vertexFlags + savedArrCount, 0, (size_t) (subCount - savedArrCount));
                for (int zi = savedArrCount; zi < subCount; ++zi) g_RenderData_instance_arr[zi].vtxIdx = -1;
            }
            for (int s = 0; s < subCount; ++s) {
                g_vec_766A78[s] = subP[s];
                g_RenderData_addViewProj((uint8_t) s, &g_vec_766A78[s]);
            }
            for (int t = 0; t < outTris; ++t) {
                g_RenderData_apply(outI[t], outJ[t], outK[t]);
            }
            for (int s = 0; s < subCount; ++s) {
                if ((g_vertexFlags[s] & Vertex_unvisitedColorUv) != 0) {
                    Vec3f viewDir = norm(g_activeCameraState.viewMat * (p_f10_matrix * subP[s] + usePos2 - g_activeCameraState.v3f));
                    Vec3f wnHalf = p_f10_matrix * subN[s] * 0.5f;
                    Vec3f rel = subP[s] - v74;
                    Color3f cOut = color;
                    Vec3f nLocal = subN[s];
                    v118.accumulatePreBaked(&cOut, &rel, &nLocal);
                    Vec3f wn = p_f10_matrix * nLocal;
                    aaa_lighting::applyEntityLighting(cOut, usePos2, &wn, subP[s].z);
                    cOut = cOut * f1D_colorMult;
                    Uv2f envUv;
                    envUv.u = wnHalf.z * viewDir.x - wnHalf.x * viewDir.z + 0.5f;
                    envUv.v = wnHalf.z * viewDir.y - wnHalf.y * viewDir.z + 0.5f;
                    g_Vertex_setColorUv((uint8_t) s, &cOut, &envUv);
                }
            }
            g_RenderData_arr_count = subCount;
            applyIndxs_sub_58AC20();
            g_RenderData_arr_count = savedArrCount;
            this->f50_pMeshHolder->markUsed();
            return;
        }
    }
    for (int i = 0; i < pHeader->lod_list[this->field_78]; ++i) {
        Idx3ub tri = pHeader->plod_list[this->field_78][i];

        if (!g_vertexFlags[tri.i]) {
            evalHeartVert2(tri.i);
            g_RenderData_addViewProj(tri.i, &g_vec_766A78[tri.i]);
        }
        if (!g_vertexFlags[tri.j]) {
            evalHeartVert2(tri.j);
            g_RenderData_addViewProj(tri.j, &g_vec_766A78[tri.j]);
        }
        if (!g_vertexFlags[tri.k]) {
            evalHeartVert2(tri.k);
            g_RenderData_addViewProj(tri.k, &g_vec_766A78[tri.k]);
        }
        g_RenderData_apply(tri.i, tri.j, tri.k);
        if ((g_vertexFlags[tri.i] & Vertex_unvisitedColorUv) != 0) {
            Vec3f *a3a = &pHeader->AnimVertEx_base[tri.i].vec;
            if (g_vertexFlags[tri.i]) evalHeartVert2(tri.i);

            Vec3f v72 = norm(g_activeCameraState.viewMat * (p_f10_matrix * g_vec_766A78[tri.i] + usePos2 - g_activeCameraState.v3f));

            Vec3f v82 = p_f10_matrix * *a3a * 0.5;

            Vec3f v99 = g_vec_766A78[tri.i] - v74;
            Color3f v63 = color;
            v118.accumulatePreBaked(&v63, &v99, a3a);
            Vec3f wnI = p_f10_matrix * *a3a;
            aaa_lighting::applyEntityLighting(v63, usePos2, &wnI, g_vec_766A78[tri.i].z);
            v63 = v63 * f1D_colorMult;

            Uv2f v93;
            v93.u = v82.z * v72.x - v82.x * v72.z - -0.5;
            v93.v = v82.z * v72.y - v82.y * v72.z - -0.5;
            g_Vertex_setColorUv(tri.i, &v63, &v93);
        }
        if ((g_vertexFlags[tri.j] & Vertex_unvisitedColorUv) != 0) {
            Vec3f *a3a = &pHeader->AnimVertEx_base[tri.j].vec;
            if (g_vertexFlags[tri.j]) evalHeartVert2(tri.j);

            Vec3f v73 = norm(g_activeCameraState.viewMat * (p_f10_matrix * g_vec_766A78[tri.j] + usePos2 - g_activeCameraState.v3f));

            Vec3f v85 = p_f10_matrix * *a3a * 0.5;

            Vec3f v96 = g_vec_766A78[tri.j] - v74;
            Color3f v63 = color;
            v118.accumulatePreBaked(&v63, &v96, a3a);
            Vec3f wnJ = p_f10_matrix * *a3a;
            aaa_lighting::applyEntityLighting(v63, usePos2, &wnJ, g_vec_766A78[tri.j].z);
            v63.r = v63.r * f1D_colorMult;
            v63.g = v63.g * f1D_colorMult;
            v63.b = v63.b * f1D_colorMult;

            Uv2f v95;
            v95.u = v85.z * v73.x - v85.x * v73.z - -0.5;
            v95.v = v85.z * v73.y - v85.y * v73.z - -0.5;
            g_Vertex_setColorUv(tri.j, &v63, &v95);
        }
        if ((g_vertexFlags[tri.k] & Vertex_unvisitedColorUv) != 0) {
            Vec3f *p_f0_vec = &pHeader->AnimVertEx_base[tri.k].vec;
            if (g_vertexFlags[tri.k]) evalHeartVert2(tri.k);

            Vec3f v71 = norm(g_activeCameraState.viewMat * (p_f10_matrix * g_vec_766A78[tri.k] + usePos2 - v74 - g_activeCameraState.v3f));

            Vec3f v88 = p_f10_matrix * *p_f0_vec * 0.5;

            Color3f v63 = color;
            v118.accumulatePreBaked(&v63, &g_vec_766A78[tri.k], p_f0_vec);
            Vec3f wnK = p_f10_matrix * *p_f0_vec;
            aaa_lighting::applyEntityLighting(v63, usePos2, &wnK, g_vec_766A78[tri.k].z);
            v63 = v63 * f1D_colorMult;

            Uv2f v94;
            v94.u = v88.z * v71.x - v88.x * v71.z - -0.5;
            v94.v = v88.z * v71.y - v88.y * v71.z - -0.5;
            g_Vertex_setColorUv(tri.k, &v63, &v94);
        }
    }
    applyIndxs_sub_58AC20();
    this->f50_pMeshHolder->markUsed();
}

void dk2::CEngineAnimMesh::addRenderObj_ge2000(int a2, SceneObject2E *a3) {
    static VisualBool disable("CEngine.AnimMesh_ge2000::disable");
    if (disable) return;

    CAnimMeshResource *Resource = (CAnimMeshResource *) MyMeshResourceHolder_getResource(this->f50_pMeshHolder);
    Obj599A8D *v10 = this->f58_pObj571B47->pObj599A8D_x12[this->f7C_obj58EC70.arrA[a2]];

    Vec3f v18 = this->f10_matrix * Resource->pos + this->f4_vec4;
    Vec3f v12 = v18 - v10->vec8;
    long double v15 = sqrt(v12.x * v12.x + v12.y * v12.y) * 3.1415927;
    SceneObject2E_addRenderObj(
            a3, &v10->vec8,
            v15 * 0.25 * 1.5 / 2.5,
            v10->_one, &v18,
            Resource->cubeScale * this->field_5C,
            &this->f7C_obj58EC70
    );
    this->f50_pMeshHolder->markUsed();
}


