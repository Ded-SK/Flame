//
// Created by DiaLight on 10/9/2025.
//

#include "dk2/MyCESurfHandle.h"
#include "dk2/MyStringHashMap_MyCESurfHandle_entry.h"
#include "dk2/MyStringHashMap_entry.h"
#include "dk2/CEngineSurface.h"
#include "dk2/CEngineCompressedSurface.h"
#include "dk2/CEngineSurfaceScaler.h"
#include "dk2_functions.h"
#include "dk2_globals.h"
#include "tools/png_support.h"
#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>

namespace {

    dk2::CEngineSurface *createBgraSurf(uint32_t width, uint32_t height) {
        auto *surf = (dk2::CEngineSurface *) dk2::MyHeap_alloc(sizeof(dk2::CEngineSurface));
        if (!surf) return nullptr;
        *(void **) surf = dk2::CEngineSurface::vftable;
        surf->width = width;
        surf->height = height;
        surf->pitch = width * dk2::MyCEngineSurfDesc_bgra32_instance.bytesPerPixel;
        surf->pixels = dk2::MyHeap_alloc(surf->pitch * height);
        if (!surf->pixels) {
            dk2::MyHeap_free(surf);
            return nullptr;
        }
        surf->fC_desc = &dk2::MyCEngineSurfDesc_bgra32_instance;
        return surf;
    }

    // v16.0 Phase 4: One-time case-insensitive directory cache for flame/hd_textures/
    // (0 per-texture GetFileAttributesA syscalls during gameplay + 100% Wine/Proton/Linux safe!).
    struct HdTextureIndex {
        bool initialized = false;
        bool dumpFlagEnabled = false;
        std::unordered_map<std::string, std::string> pngByLowerStem;

        static std::string toLowerAscii(const char *s) {
            std::string out;
            if (!s) return out;
            out.reserve(std::strlen(s));
            for (const unsigned char *p = (const unsigned char *) s; *p; ++p) {
                out.push_back((char) std::tolower(*p));
            }
            return out;
        }

        void ensureInit() {
            if (initialized) return;
            initialized = true;
            DWORD dumpAttr = GetFileAttributesA("flame/hd_textures/_dump_heart.flag");
            dumpFlagEnabled = (dumpAttr != INVALID_FILE_ATTRIBUTES && (dumpAttr & FILE_ATTRIBUTE_DIRECTORY) == 0);
            WIN32_FIND_DATAA fd{};
            HANDLE hFind = FindFirstFileA("flame/hd_textures/*.png", &fd);
            if (hFind == INVALID_HANDLE_VALUE) return;
            do {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) continue;
                std::string fname(fd.cFileName);
                if (fname.size() > 4) {
                    std::string stem = fname.substr(0, fname.size() - 4);
                    pngByLowerStem[toLowerAscii(stem.c_str())] = "flame/hd_textures/" + fname;
                }
            } while (FindNextFileA(hFind, &fd));
            FindClose(hFind);
        }
    };

    HdTextureIndex &getHdTextureIndex() {
        static HdTextureIndex idx;
        idx.ensureInit();
        return idx;
    }

    // v15.1 + v16.0 HD texture override helper: loads 32-bit uncompressed PNG from flame/hd_textures/<name>.png
    // with automatic clean box-filter downsampling for mipmap levels (MM1..MM3).
    dk2::CEngineSurface *tryLoadHdOverrideSurface(const char *baseName, int mipLevel) {
        if (!baseName || !baseName[0]) return nullptr;
        HdTextureIndex &idx = getHdTextureIndex();
        if (idx.pngByLowerStem.empty()) return nullptr;
        auto it = idx.pngByLowerStem.find(HdTextureIndex::toLowerAscii(baseName));
        if (it == idx.pngByLowerStem.end()) return nullptr;
        dk2::CEngineSurface *surf = png_support::load(it->second.c_str());
        if (!surf) return nullptr;
        if (mipLevel <= 0) return surf;

        // Downsample cleanly by 2^mipLevel for mipmaps (min 16x16)
        int dstW = surf->width;
        int dstH = surf->height;
        for (int m = 0; m < mipLevel && dstW > 16 && dstH > 16; ++m) {
            dstW >>= 1;
            dstH >>= 1;
        }
        if (dstW == surf->width && dstH == surf->height) return surf;

        dk2::CEngineSurface *mip = createBgraSurf((uint32_t) dstW, (uint32_t) dstH);
        if (!mip) return surf;
        uint8_t *srcPx = (uint8_t *) surf->pixels;
        uint8_t *dstPx = (uint8_t *) mip->pixels;
        int scaleX = std::max(1, (int) surf->width / dstW);
        int scaleY = std::max(1, (int) surf->height / dstH);
        int area = scaleX * scaleY;
        for (int y = 0; y < dstH; ++y) {
            for (int x = 0; x < dstW; ++x) {
                int c0 = 0, c1 = 0, c2 = 0, c3 = 0;
                for (int sy = 0; sy < scaleY; ++sy) {
                    uint8_t *row = srcPx + (y * scaleY + sy) * surf->pitch;
                    for (int sx = 0; sx < scaleX; ++sx) {
                        uint8_t *p = row + (x * scaleX + sx) * 4;
                        c0 += p[0]; c1 += p[1]; c2 += p[2]; c3 += p[3];
                    }
                }
                uint8_t *dp = dstPx + y * mip->pitch + x * 4;
                dp[0] = (uint8_t) (c0 / area);
                dp[1] = (uint8_t) (c1 / area);
                dp[2] = (uint8_t) (c2 / area);
                dp[3] = (uint8_t) (c3 / area);
            }
        }
        surf->v_scalar_destructor(1);
        return mip;
    }

    void maybeDumpOriginalHeartTexture(const char *baseName, int mipLevel, dk2::CEngineSurface *loaded) {
        if (!baseName || !loaded) return;
        if (!getHdTextureIndex().dumpFlagEnabled) return;
        if (strstr(baseName, "\\") || strstr(baseName, "/")) return;  // skip GUI subpaths
        if (!strstr(baseName, "Heart") && !strstr(baseName, "heart")
            && !strstr(baseName, "Sparkle") && !strstr(baseName, "sparkle")
            && !strstr(baseName, "Glow") && !strstr(baseName, "glow")
            && !strstr(baseName, "Flame") && !strstr(baseName, "flame")
            && !strstr(baseName, "Smoke") && !strstr(baseName, "smoke")
            && !strstr(baseName, "Star") && !strstr(baseName, "star")
            && !strstr(baseName, "Orb") && !strstr(baseName, "orb")
            && !strstr(baseName, "Mana") && !strstr(baseName, "mana")) {
            return;
        }
        CreateDirectoryA("flame\\hd_textures\\_orig", nullptr);
        char outPath[MAX_PATH];
        snprintf(outPath, sizeof(outPath), "flame\\hd_textures\\_orig\\%s_MM%d.png", baseName, mipLevel);
        if (GetFileAttributesA(outPath) != INVALID_FILE_ATTRIBUTES) return;

        dk2::CEngineSurface *tmp = createBgraSurf(loaded->width, loaded->height);
        if (!tmp) return;
        memset(tmp->pixels, 0, tmp->pitch * tmp->height);
        loaded->v_copySurf(tmp, 0, 0);
        png_support::save_bgra32(tmp->pixels, tmp->width, tmp->height, tmp->pitch, outPath);
        tmp->v_scalar_destructor(1);
    }

    // One-shot batch extractor for original Mistress textures when flame/hd_textures/_dump_mistress.flag exists
    void maybeDumpMistressOriginalsOnce() {
        static bool s_done = false;
        if (s_done) return;
        s_done = true;
        DWORD attr = GetFileAttributesA("flame/hd_textures/_dump_mistress.flag");
        if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) != 0) return;

        CreateDirectoryA("flame\\hd_textures\\_orig", nullptr);
        static const char *kNames[] = {
                "mistress1",
                "Unique_mistress1",
                "mistressbak",
                "Unique_mistressbak",
                "MistressEnvMap",
                "#ADD#Mistress-Slash",
                "Creature Bed_Mistress1",
                "Unique_Creature Bed_Mistress1",
        };
        for (const char *base : kNames) {
            char cacheName[128];
            char outPath[MAX_PATH];
            snprintf(cacheName, sizeof(cacheName), "%sMM0", base);
            snprintf(outPath, sizeof(outPath), "flame\\hd_textures\\_orig\\%s_MM0.png", base);
            if (GetFileAttributesA(outPath) != INVALID_FILE_ATTRIBUTES) continue;
            auto *loaded = (dk2::CEngineSurface *) dk2::MyTextures_instance.loadCompressed(cacheName);
            if (!loaded) continue;
            dk2::CEngineSurface *tmp = createBgraSurf(loaded->width, loaded->height);
            if (tmp) {
                memset(tmp->pixels, 0, tmp->pitch * tmp->height);
                loaded->v_copySurf(tmp, 0, 0);
                png_support::save_bgra32(tmp->pixels, tmp->width, tmp->height, tmp->pitch, outPath);
                tmp->v_scalar_destructor(1);
            }
            loaded->v_scalar_destructor(1);
        }
    }

}  // namespace


void dk2::MyCESurfHandle::resolveSurface() {
    maybeDumpMistressOriginalsOnce();
    if (this->cesurf != nullptr) return;
    if ((this->reductionLevel_andFlags & 0x80) != 0) {
        this->create();
        return;
    }
    char *f0_name = MyStringHashMap_MyCESurfHandle_instance.entries.buf[this->mapIdx].name;
    int mipLevel = this->reductionLevel_andFlags & 7;

    // v15.1 HD texture override from flame/hd_textures/<name>.png (32-bit uncompressed RGBA, zero WAD edits!)
    if (CEngineSurface *hd = tryLoadHdOverrideSurface(f0_name, mipLevel)) {
        if (!this->surfWidth8) {
            this->surfWidth8 = (uint8_t) std::min(128, hd->width);
            this->surfHeight8 = (uint8_t) std::min(128, hd->height);
            this->createReduction();
        }
        this->cesurf = hd;
        return;
    }

    char texName[256];
    sprintf(texName, "%sMM%d", f0_name, mipLevel);
    int f24_reductionLevel = MyDirectDraw_instance_devTexture.reductionLevel;
    if (this->surfWidth8) {
        if (MyDirectDraw_instance_devTexture.reductionLevel <= mipLevel || !this->nextByReduction) {
            this->cesurf = (CEngineSurface*) MyTextures_instance.loadCompressed(texName);
            maybeDumpOriginalHeartTexture(f0_name, mipLevel, this->cesurf);
            if (!this->cesurf) {
                int EntryIdx = ((MyStringHashMap *)&MyStringHashMap_MyCESurfHandle_instance)->getEntryIdx(f0_name);
                MyStringHashMap_MyCESurfHandle_instance.entries.buf[EntryIdx].value->loadPrescaled();
            }
        }
        return;
    }
    int v5 = MyTextures_instance.texNameToFileOffsetMap.getEntryIdx(texName);
    if ( v5 < 0 ) {
        this->loadPrescaled();
        return;
    }
    dk2::_fseek(
        MyTextures_instance.fileHandle,
        (int) MyTextures_instance.texNameToFileOffsetMap.entries.buf[v5].value,
        0);
    int width = -1;
    int height = -1;
    readFromFile(&width, 4u, 1u, MyTextures_instance.fileHandle);
    readFromFile(&height, 4u, 1u, MyTextures_instance.fileHandle);

    BOOL needsRescale = width < 16;
    unsigned __int8 height_ = height;
    if ( height < 16 ) needsRescale = 1;
    if ( width > 128 ) needsRescale = 1;
    if ( height > 128 ) needsRescale = 1;
    if ( needsRescale ) {
        this->loadPrescaled();
        return;
    }
    this->surfWidth8 = width;
    this->surfHeight8 = height_;
    this->createReduction();
    if (!f24_reductionLevel || !this->nextByReduction) {
        this->cesurf = (CEngineSurface*) MyTextures_instance.loadCompressed(texName);
        maybeDumpOriginalHeartTexture(f0_name, mipLevel, this->cesurf);
    }
}


void dk2::MyCESurfHandle::loadPrescaled() {
    char surfName[2048];
    sprintf(surfName, MyStringHashMap_MyCESurfHandle_instance.entries.buf[this->mapIdx].name);
    char isPrescaled = 0;
    char *prescaledPos = strstr(surfName, "PRESCALED_TO");
    if (prescaledPos) {
        *prescaledPos = 0;
        isPrescaled = 1;
    }
    if (isPrescaled) {
        MyCESurfHandle *f4_value = MyStringHashMap_MyCESurfHandle_instance.entries.buf[
                ((MyStringHashMap *) &MyStringHashMap_MyCESurfHandle_instance)->getEntryIdx(surfName)
        ].value;

        f4_value->reductionLevel_andFlags |= 0x200u;
        CEngineSurface *f0_cesurf = f4_value->cesurf;
        if (f4_value->cesurf == NULL) {
            f4_value->resolveSurface();
            for (f0_cesurf = f4_value->cesurf; !f4_value->cesurf; f0_cesurf = f4_value->cesurf) {
                f4_value->reductionLevel_andFlags &= ~0x200;
                f4_value = f4_value->nextByReduction;
                f0_cesurf = f4_value->cesurf;
                f4_value->reductionLevel_andFlags |= 0x200u;
                if (f4_value->cesurf != NULL) break;
                f4_value->resolveSurface();
            }
        }
        CEngineSurfaceScaler_instance.prescaleWigth = f0_cesurf->width;
        CEngineSurfaceScaler_instance.prescaleHeight = f0_cesurf->height;
        ((CEngineSurfaceBase *) CEngineSurfaceScaler_instance.orig_128x128_8a8r8g8b)->paintSurf(f0_cesurf, 0, 0);
        CEngineSurfaceScaler_instance.isScaled = 0;
        f4_value->reductionLevel_andFlags &= ~0x200u;
    } else {
        MySurface *Png = static_CBridge_loadPng(surfName);
        CEngineSurfaceScaler_instance.convertCopyFrom(Png);
        this->surfWidth8 = Png->size.w;
        this->surfHeight8 = Png->size.h;
        this->createReduction();
    }

    int f24_reductionLevel = MyDirectDraw_instance_devTexture.reductionLevel;
    char surfType;
    if ((this->flags & 8) != 0) {
        if (!g_isSupports_16bit) return;
        surfType = 2;
    } else {
        surfType = (this->reductionLevel_andFlags & 0x80) == 0;
    }

    if (this->surfWidth8 != CEngineSurfaceScaler_instance.prescaleWigth
        || this->surfHeight8 != CEngineSurfaceScaler_instance.prescaleHeight) {
        scaleImg(
                CEngineSurfaceScaler_instance.orig_128x128_8a8r8g8b->v_lockBuf(), CEngineSurfaceScaler_instance.prescaleWigth, CEngineSurfaceScaler_instance.prescaleHeight, 128,
                CEngineSurfaceScaler_instance.scaled_128x128_8a8r8g8b->v_lockBuf(), this->surfWidth8, this->surfHeight8, 128
        );
        CEngineSurfaceScaler_instance.isScaled = 1;
    }
    this->cesurf = (CEngineSurface *) CEngineSurfaceScaler_instance.copyScaledWithType(
            surfType, this->surfWidth8, this->surfHeight8);
    char v32[1024];
    sprintf(
            v32,
            "%sMM%d",
            MyStringHashMap_MyCESurfHandle_instance.entries.buf[this->mapIdx].name,
            this->reductionLevel_andFlags & 7);
    if (f24_reductionLevel > 0) {
        if (this->nextByReduction) {
            if (this->cesurf) this->cesurf->v_scalar_destructor(1u);
            this->cesurf = NULL;
        }
    }

    int dstWidth = this->surfWidth8 >> 1;
    int dstHeight = this->surfHeight8 >> 1;
    int v17_reductionLevel = f24_reductionLevel - 1;
    for (MyCESurfHandle *f18_nextByReduction = this->nextByReduction; f18_nextByReduction; f18_nextByReduction = f18_nextByReduction->nextByReduction) {
        if (dstWidth != CEngineSurfaceScaler_instance.prescaleWigth
            || dstHeight != CEngineSurfaceScaler_instance.prescaleHeight) {
            void *dstBuf = CEngineSurfaceScaler_instance.scaled_128x128_8a8r8g8b->v_lockBuf();
            int srcHeight = CEngineSurfaceScaler_instance.prescaleHeight;
            int srcWidth = CEngineSurfaceScaler_instance.prescaleWigth;
            void *srcBuf = CEngineSurfaceScaler_instance.orig_128x128_8a8r8g8b->v_lockBuf();
            scaleImg(srcBuf, srcWidth, srcHeight, 128, dstBuf, dstWidth, dstHeight, 128);
            CEngineSurfaceScaler_instance.isScaled = 1;
        }
        CEngineSurfaceBase *v21 = CEngineSurfaceScaler_instance.copyScaledWithType(surfType, dstWidth, dstHeight);
        unsigned int v22 = f18_nextByReduction->reductionLevel_andFlags;
        f18_nextByReduction->cesurf = (CEngineSurface *) v21;
        sprintf(
                v32,
                "%sMM%d",
                MyStringHashMap_MyCESurfHandle_instance.entries.buf[f18_nextByReduction->mapIdx].name,
                v22 & 7);
        if (v17_reductionLevel > 0) {
            if (f18_nextByReduction->nextByReduction) {
                if (f18_nextByReduction->cesurf) f18_nextByReduction->cesurf->v_scalar_destructor(1u);
                f18_nextByReduction->cesurf = NULL;
            }
        }
        --v17_reductionLevel;
        dstWidth >>= 1;
        dstHeight >>= 1;
    }
}

