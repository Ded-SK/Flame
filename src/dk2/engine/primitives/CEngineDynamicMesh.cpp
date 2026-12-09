//
// Created by DiaLight on 7/23/2026.
//
#include "dk2_functions.h"
#include "dk2_globals.h"
#include "dk2/engine/primitive/2d/world/CEngineDynamicMesh.h"
#include "dk2/SceneObject2E.h"
#include "dk2/MyCESurfScale.h"
#include "dk2/engine/primitive/resource/CPolyMeshResource.h"
#include "dk2/MyCESurfHandle.h"
#include "dk2/SprsMeshHeader.h"
#include "dk2/MyScaledSurface.h"
#include "dk2/MyMeshResourceHolder.h"
#include "dk2/utils/Uv2f.h"
#include "dk2/utils/Idx3ub.h"
#include "tools/visual_debug.h"
#include "dk2/LightSplatBuffer.h"
#include "dk2/math/vec.h"
#include "dk2/math/color.h"
#include "dk2/MeshVertEx.h"
#include "dk2/Obj571B47.h"
#include "dk2/Obj599A8D.h"
#include "dk2/engine/scene/Vertex_flags.h"
#include "dk2/engine/scene/RenderState_flags.h"
#include "patches/opengl/visual_value.h"
#include "wfto_heart_style.h"
#include "dk2/engine/scene/aaa_lighting.h"


namespace dk2 {

    Uv2f UQ15_to_Uv2f(uint32_t uv_UQ15);

    inline void l_RenderData_addViewProj(uint32_t idx, const Vec3f &vec) {
        g_RenderData_addViewProj(idx, (Vec3f *) &vec);
    }

}


void dk2::CEngineDynamicMesh::_addRenderObj(int a1, SceneObject2E *a2) {
    if (a1 >= 2000) {
        this->_addRenderObj_ge2000(a1 - 2000, a2);
        return;
    }
    if (a1 >= 1000) {
        this->_addRenderObj_lt2000(a1 - 1000, a2);
        return;
    }
    this->_addRenderObj_lt1000(a1, a2);
}


void dk2::CEngineDynamicMesh::_addRenderObj_lt1000(int a2, SceneObject2E *a3) {
    static VisualBool disable("CEngine.DynamicMesh_lt1000::disable");
    if (disable) return;

    CPolyMeshResource *Resource = (CPolyMeshResource *) MyMeshResourceHolder_getResource(this->f34_pMyMeshResourceHolder);
    SprsMeshHeader *pHeader = &Resource->ptr[a2];
    MyScaledSurface *v5_surf = MyEntryBuf_MyScaledSurface_getByIdx(pHeader->MyScaledSurface_idx);
    Color3f baseColor = v5_surf->color21 + this->f38_color38;
    wfto_heart::HeartTransform hx = wfto_heart::computeHeartTransform(
            this->f34_pMyMeshResourceHolder, this->f10_mat10, this->f4_vec4, baseColor);
    __renderFun_setSceneObject2E(
            a3, 1, &hx.mat, &hx.pos,
            this->f44__diffusionAlpha, this->f4C_dflags & 0x10000
    );
    Color3f v50_color = hx.color;

    LightSplatBuffer v75;
    v75.count = 0;

    Vec3f v53_vec;
    hx.mat.multiplyVec(&v53_vec, &Resource->pos);

    if ((a3->renderFlags_x2[0] & RenderState_useLightSplat) != 0) {
        v75.build(this->f58_pObj571B47, this->field_5C, hx.mat, hx.pos + v53_vec);
        aaa_lighting::enhanceLightSplatBuffer(v75);
    }

    const bool doSculpt = (hx.part == wfto_heart::HeartPart::Core || hx.part == wfto_heart::HeartPart::Arches);
    for (int i = 0; i < pHeader->triangleCount_list[this->field_6C]; ++i) {
        Idx3ub tri = pHeader->pvertice_list[this->field_6C][i];

        MeshVertEx *vertI = &pHeader->MeshVertEx_base[tri.i];
        MeshVertEx *vertJ = &pHeader->MeshVertEx_base[tri.j];
        MeshVertEx *vertK = &pHeader->MeshVertEx_base[tri.k];

        Vec3f pI = doSculpt ? wfto_heart::sculptHeartVertex(hx.part, Resource->geom_base[vertI->index]) : Resource->geom_base[vertI->index];
        Vec3f pJ = doSculpt ? wfto_heart::sculptHeartVertex(hx.part, Resource->geom_base[vertJ->index]) : Resource->geom_base[vertJ->index];
        Vec3f pK = doSculpt ? wfto_heart::sculptHeartVertex(hx.part, Resource->geom_base[vertK->index]) : Resource->geom_base[vertK->index];

        if (!g_vertexFlags[tri.i]) g_RenderData_addViewProj(tri.i, &pI);
        if (!g_vertexFlags[tri.j]) g_RenderData_addViewProj(tri.j, &pJ);
        if (!g_vertexFlags[tri.k]) g_RenderData_addViewProj(tri.k, &pK);
        g_RenderData_apply(tri.i, tri.j, tri.k);

        if ((g_vertexFlags[tri.i] & Vertex_unvisitedColorUv) != 0) {
            Color3f a2a = v50_color;
            Vec3f a3a = pI - v53_vec;
            v75.accumulatePreBaked(&a2a, &a3a, &vertI->vec);
            Vec3f wnI = hx.mat * vertI->vec;
            aaa_lighting::applyEntityLighting(a2a, hx.pos, &wnI, pI.z);

            Uv2f uv = UQ15_to_Uv2f(vertI->uv);
            g_Vertex_setColorUv(tri.i, &a2a, &uv);
        }
        if ((g_vertexFlags[tri.j] & Vertex_unvisitedColorUv) != 0) {
            Color3f a2a = v50_color;
            Vec3f v71 = pJ - v53_vec;
            v75.accumulatePreBaked(&a2a, &v71, &vertJ->vec);
            Vec3f wnJ = hx.mat * vertJ->vec;
            aaa_lighting::applyEntityLighting(a2a, hx.pos, &wnJ, pJ.z);

            Uv2f uv = UQ15_to_Uv2f(vertJ->uv);
            g_Vertex_setColorUv(tri.j, &a2a, &uv);

        }
        if ((g_vertexFlags[tri.k] & Vertex_unvisitedColorUv) != 0) {
            Color3f a2a = v50_color;
            Vec3f v59 = pK - v53_vec;
            v75.accumulatePreBaked(&a2a, &v59, &vertK->vec);
            Vec3f wnK = hx.mat * vertK->vec;
            aaa_lighting::applyEntityLighting(a2a, hx.pos, &wnK, pK.z);

            Uv2f uv = UQ15_to_Uv2f(vertK->uv);
            g_Vertex_setColorUv(tri.k, &a2a, &uv);
        }
    }
    applyIndxs_sub_58AC20();
    this->f34_pMyMeshResourceHolder->markUsed();
}

void dk2::CEngineDynamicMesh::_addRenderObj_lt2000(int a2, SceneObject2E *a3) {
    static VisualBool disable("CEngine.DynamicMesh_lt2000::disable");
    if (disable) return;

    CPolyMeshResource *Resource = (CPolyMeshResource *) MyMeshResourceHolder_getResource(this->f34_pMyMeshResourceHolder);
    SprsMeshHeader *pHeader = &Resource->ptr[a2];

    wfto_heart::HeartTransform hx = wfto_heart::computeHeartTransform(
            this->f34_pMyMeshResourceHolder, this->f10_mat10, this->f4_vec4, this->f38_color38);
    __renderFun_setSceneObject2E(a3, 1, &hx.mat, &hx.pos, this->f44__diffusionAlpha, this->f4C_dflags & 0x10000);

    float colorMult = MyEntryBuf_MyScaledSurface_getByIdx(pHeader->MyScaledSurface_idx)->colorMult;

    Color3f color = hx.color;

    LightSplatBuffer v121;
    v121.count = 0;
    Vec3f v77 = hx.mat * Resource->pos;
    if ((this->f4C_dflags & 4) == 0) {
        v121.build(this->f58_pObj571B47, this->field_5C, hx.mat, hx.pos + v77);
        aaa_lighting::enhanceLightSplatBuffer(v121);
    }

    const bool doSculpt = (hx.part == wfto_heart::HeartPart::Core || hx.part == wfto_heart::HeartPart::Arches);
    for (int i = 0; i < pHeader->triangleCount_list[this->field_6C]; ++i) {
        Idx3ub tri = pHeader->pvertice_list[this->field_6C][i];

        MeshVertEx *vertI = &pHeader->MeshVertEx_base[tri.i];
        MeshVertEx *vertJ = &pHeader->MeshVertEx_base[tri.j];
        MeshVertEx *vertK = &pHeader->MeshVertEx_base[tri.k];

        Vec3f pI = doSculpt ? wfto_heart::sculptHeartVertex(hx.part, Resource->geom_base[vertI->index]) : Resource->geom_base[vertI->index];
        Vec3f pJ = doSculpt ? wfto_heart::sculptHeartVertex(hx.part, Resource->geom_base[vertJ->index]) : Resource->geom_base[vertJ->index];
        Vec3f pK = doSculpt ? wfto_heart::sculptHeartVertex(hx.part, Resource->geom_base[vertK->index]) : Resource->geom_base[vertK->index];

        if (!g_vertexFlags[tri.i]) g_RenderData_addViewProj(tri.i, &pI);
        if (!g_vertexFlags[tri.j]) g_RenderData_addViewProj(tri.j, &pJ);
        if (!g_vertexFlags[tri.k]) g_RenderData_addViewProj(tri.k, &pK);

        g_RenderData_apply(tri.i, tri.j, tri.k);
        if ((g_vertexFlags[tri.i] & Vertex_unvisitedColorUv) != 0) {
            Vec3f normVec = norm(g_activeCameraState.viewMat * (hx.mat * pI + hx.pos - g_activeCameraState.v3f));
            Vec3f uvVec1 = hx.mat * vertI->vec * 0.5;

            Vec3f a3a = pI - v77;

            Color3f col = color;
            v121.accumulatePreBaked(&col, &a3a, &vertI->vec);
            col = col * colorMult;

            Uv2f uv;
            uv.u = uvVec1.z * normVec.x - uvVec1.x * normVec.z - -0.5;
            uv.v = uvVec1.z * normVec.y - uvVec1.y * normVec.z - -0.5;
            g_Vertex_setColorUv(tri.i, &col, &uv);
        }
        if ((g_vertexFlags[tri.j] & Vertex_unvisitedColorUv) != 0) {
            Vec3f normVec = norm(g_activeCameraState.viewMat * (hx.mat * pJ + hx.pos - g_activeCameraState.v3f));
            Vec3f uvVec1 = hx.mat * vertJ->vec * 0.5;

            Vec3f v97 = pJ - v77;

            Color3f col = color;
            v121.accumulatePreBaked(&col, &v97, &vertJ->vec);
            col = col * colorMult;

            Uv2f uv;
            uv.u = uvVec1.z * normVec.x - uvVec1.x * normVec.z - -0.5;
            uv.v = uvVec1.z * normVec.y - uvVec1.y * normVec.z - -0.5;
            g_Vertex_setColorUv(tri.j, &col, &uv);
        }
        if ((g_vertexFlags[tri.k] & Vertex_unvisitedColorUv) != 0) {
            Vec3f normVec = norm(g_activeCameraState.viewMat * (hx.mat * pK + hx.pos - g_activeCameraState.v3f));
            Vec3f uvVec1 = hx.mat * vertK->vec * 0.5;

            Vec3f v111 = pK - v77;

            Color3f col = color;
            v121.accumulatePreBaked(&col, &v111, &vertK->vec);
            col = col * colorMult;

            Uv2f uv;
            uv.u = uvVec1.z * normVec.x - uvVec1.x * normVec.z - -0.5;
            uv.v = uvVec1.z * normVec.y - uvVec1.y * normVec.z - -0.5;
            g_Vertex_setColorUv(tri.k, &col, &uv);
        }
    }
    applyIndxs_sub_58AC20();
    this->f34_pMyMeshResourceHolder->markUsed();
}

void dk2::CEngineDynamicMesh::_addRenderObj_ge2000(int a2, SceneObject2E *a3) {
    static VisualBool disable("CEngine.DynamicMesh_ge2000::disable");
    if (disable) return;

    CPolyMeshResource *Resource = (CPolyMeshResource *) MyMeshResourceHolder_getResource(this->f34_pMyMeshResourceHolder);
    Obj599A8D *v10 = this->f58_pObj571B47->pObj599A8D_x12[this->f70_obj58EC70.arrA[a2]];

    Vec3f v19s = this->f10_mat10 * Resource->pos + this->f4_vec4;
    Vec3f v12 = v19s - v10->vec8;
    long double v15 = sqrt(v12.x * v12.x + v12.y * v12.y) * 3.1415927;
    SceneObject2E_addRenderObj(
            a3,
            &v10->vec8,
            v15 * 0.25 * 1.5 / 2.5, v10->_one,
            &v19s,
            Resource->scale * this->field_54,
            &this->f70_obj58EC70
    );
    this->f34_pMyMeshResourceHolder->markUsed();
}


