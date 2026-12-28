//
// Created by DiaLight on 10/12/2025.
// Redesigned in authentic Dungeon Keeper 2 Obsidian & Forged Gold style.
//

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <lodepng.h>
#include <map>
#include <string>
#include <thread>
#include <tools/flame_config.h>
#include <xutility>
#include "MyTimer.h"
#include "alt_res_section.h"
#include "options_section.h"
#include "patches/smart_ai.h"
#include "patches/welcome_window/resources/resources.h"
#include "tools/bug_hunter/MyVersionInfo.h"
#include "tools/last_error.h"
#include "welcome_window_imgui.h"
#include <shellapi.h>

static ImVec2 operator -(const ImVec2& l, const ImVec2& r) { return {l.x - r.x, l.y - r.y}; }
static ImVec2 operator +(const ImVec2& l, const ImVec2& r) { return {l.x + r.x, l.y + r.y}; }
static ImVec2 operator /(const ImVec2& l, float v) { return {l.x / v, l.y / v}; }
static ImVec2 operator *(const ImVec2& l, float v) { return {l.x * v, l.y * v}; }

// Dungeon Keeper 2 Forged Gold & Crimson Obsidian Palette
namespace dk2_ui {
    constexpr ImU32 kColObsidianDeep  = IM_COL32(10, 7, 6, 255);
    constexpr ImU32 kColGoldBright    = IM_COL32(246, 206, 122, 255);
    constexpr ImU32 kColGoldMid       = IM_COL32(204, 154, 74, 255);
    constexpr ImU32 kColGoldDim       = IM_COL32(126, 90, 40, 220);
    constexpr ImU32 kColBronzeMuted   = IM_COL32(168, 146, 118, 235);
    constexpr ImU32 kColShadow        = IM_COL32(0, 0, 0, 220);
    constexpr ImU32 kColRuby          = IM_COL32(198, 42, 26, 255);

    inline void applyTheme() {
        ImGuiStyle &st = ImGui::GetStyle();
        st.WindowRounding    = 0.0f;
        st.ChildRounding     = 4.0f;
        st.FrameRounding     = 3.0f;
        st.PopupRounding     = 4.0f;
        st.ScrollbarRounding = 4.0f;
        st.GrabRounding      = 3.0f;
        st.TabRounding       = 3.0f;
        st.FrameBorderSize   = 1.0f;
        st.PopupBorderSize   = 1.0f;
        st.TabBarBorderSize  = 1.0f;
        st.WindowPadding     = ImVec2(14.0f, 12.0f);
        st.FramePadding      = ImVec2(9.0f, 5.0f);
        st.ItemSpacing       = ImVec2(8.0f, 7.0f);
        st.ScrollbarSize     = 11.0f;

        ImVec4 *c = st.Colors;
        c[ImGuiCol_Text]                 = ImVec4(0.94f, 0.88f, 0.76f, 1.00f);
        c[ImGuiCol_TextDisabled]         = ImVec4(0.62f, 0.54f, 0.44f, 1.00f);
        c[ImGuiCol_WindowBg]             = ImVec4(0.06f, 0.04f, 0.035f, 0.90f);
        c[ImGuiCol_ChildBg]              = ImVec4(0.09f, 0.065f, 0.055f, 0.72f);
        c[ImGuiCol_PopupBg]              = ImVec4(0.08f, 0.055f, 0.045f, 0.97f);
        c[ImGuiCol_Border]               = ImVec4(0.54f, 0.39f, 0.18f, 0.65f);
        c[ImGuiCol_BorderShadow]         = ImVec4(0.00f, 0.00f, 0.00f, 0.45f);
        c[ImGuiCol_FrameBg]              = ImVec4(0.14f, 0.10f, 0.085f, 0.92f);
        c[ImGuiCol_FrameBgHovered]       = ImVec4(0.22f, 0.15f, 0.11f, 0.96f);
        c[ImGuiCol_FrameBgActive]        = ImVec4(0.29f, 0.18f, 0.11f, 1.00f);
        c[ImGuiCol_TitleBg]              = ImVec4(0.08f, 0.05f, 0.04f, 1.00f);
        c[ImGuiCol_TitleBgActive]        = ImVec4(0.14f, 0.08f, 0.06f, 1.00f);
        c[ImGuiCol_ScrollbarBg]          = ImVec4(0.06f, 0.04f, 0.035f, 0.75f);
        c[ImGuiCol_ScrollbarGrab]        = ImVec4(0.46f, 0.32f, 0.15f, 0.85f);
        c[ImGuiCol_ScrollbarGrabHovered] = ImVec4(0.64f, 0.45f, 0.20f, 0.95f);
        c[ImGuiCol_ScrollbarGrabActive]  = ImVec4(0.82f, 0.58f, 0.24f, 1.00f);
        c[ImGuiCol_CheckMark]            = ImVec4(0.96f, 0.75f, 0.34f, 1.00f);
        c[ImGuiCol_SliderGrab]           = ImVec4(0.76f, 0.54f, 0.22f, 0.95f);
        c[ImGuiCol_SliderGrabActive]     = ImVec4(0.95f, 0.72f, 0.32f, 1.00f);
        c[ImGuiCol_Button]               = ImVec4(0.20f, 0.13f, 0.10f, 0.95f);
        c[ImGuiCol_ButtonHovered]        = ImVec4(0.32f, 0.19f, 0.12f, 1.00f);
        c[ImGuiCol_ButtonActive]         = ImVec4(0.44f, 0.15f, 0.09f, 1.00f);
        c[ImGuiCol_Header]               = ImVec4(0.26f, 0.16f, 0.10f, 0.82f);
        c[ImGuiCol_HeaderHovered]        = ImVec4(0.38f, 0.22f, 0.12f, 0.92f);
        c[ImGuiCol_HeaderActive]         = ImVec4(0.50f, 0.20f, 0.10f, 1.00f);
        c[ImGuiCol_Separator]            = ImVec4(0.56f, 0.40f, 0.18f, 0.55f);
        c[ImGuiCol_SeparatorHovered]     = ImVec4(0.82f, 0.60f, 0.26f, 0.85f);
        c[ImGuiCol_SeparatorActive]      = ImVec4(0.96f, 0.74f, 0.34f, 1.00f);
        c[ImGuiCol_Tab]                  = ImVec4(0.14f, 0.095f, 0.08f, 0.95f);
        c[ImGuiCol_TabHovered]           = ImVec4(0.36f, 0.19f, 0.11f, 0.98f);
        c[ImGuiCol_TabSelected]          = ImVec4(0.46f, 0.16f, 0.09f, 1.00f);
        c[ImGuiCol_TabSelectedOverline]  = ImVec4(0.92f, 0.70f, 0.32f, 1.00f);
        c[ImGuiCol_NavCursor]            = ImVec4(0.92f, 0.70f, 0.32f, 0.90f);
    }

    inline void drawCornerBrackets(ImDrawList *dl, ImVec2 p0, ImVec2 p1, float arm, ImU32 col, float thick = 1.6f) {
        // Top-left
        dl->AddLine({p0.x, p0.y + arm}, p0, col, thick);
        dl->AddLine(p0, {p0.x + arm, p0.y}, col, thick);
        // Top-right
        dl->AddLine({p1.x - arm, p0.y}, {p1.x, p0.y}, col, thick);
        dl->AddLine({p1.x, p0.y}, {p1.x, p0.y + arm}, col, thick);
        // Bottom-left
        dl->AddLine({p0.x, p1.y - arm}, {p0.x, p1.y}, col, thick);
        dl->AddLine({p0.x, p1.y}, {p0.x + arm, p1.y}, col, thick);
        // Bottom-right
        dl->AddLine({p1.x - arm, p1.y}, p1, col, thick);
        dl->AddLine({p1.x, p1.y - arm}, p1, col, thick);
    }

    inline void drawOrnateDivider(ImDrawList *dl, float x0, float x1, float y) {
        float cx = (x0 + x1) * 0.5f;
        dl->AddRectFilledMultiColor({x0, y - 0.5f}, {cx - 9.0f, y + 1.0f},
                                    IM_COL32(190, 140, 62, 0), IM_COL32(226, 178, 94, 210),
                                    IM_COL32(226, 178, 94, 210), IM_COL32(190, 140, 62, 0));
        dl->AddRectFilledMultiColor({cx + 9.0f, y - 0.5f}, {x1, y + 1.0f},
                                    IM_COL32(226, 178, 94, 210), IM_COL32(190, 140, 62, 0),
                                    IM_COL32(190, 140, 62, 0), IM_COL32(226, 178, 94, 210));
        // Central ruby diamond
        ImVec2 pts[4] = {{cx, y - 4.5f}, {cx + 5.5f, y}, {cx, y + 4.5f}, {cx - 5.5f, y}};
        dl->AddConvexPolyFilled(pts, 4, kColRuby);
        dl->AddPolyline(pts, 4, kColGoldBright, ImDrawFlags_Closed, 1.2f);
    }

    inline void drawGearIcon(ImDrawList *dl, ImVec2 center, float r, ImU32 col) {
        constexpr int kTeeth = 8;
        for (int i = 0; i < kTeeth; ++i) {
            float a = (float) i * (6.2831853f / kTeeth);
            ImVec2 p0 = {center.x + std::cos(a) * (r * 0.62f), center.y + std::sin(a) * (r * 0.62f)};
            ImVec2 p1 = {center.x + std::cos(a) * (r * 1.05f), center.y + std::sin(a) * (r * 1.05f)};
            dl->AddLine(p0, p1, col, 2.3f);
        }
        dl->AddCircle(center, r * 0.66f, col, 16, 2.2f);
        dl->AddCircleFilled(center, r * 0.26f, col, 12);
    }

    inline void drawCenteredShadowText(ImDrawList *dl, ImFont *font, float fontSize,
                                       float cx, float y, const char *text, ImU32 col, float shadowOff = 1.8f) {
        ImVec2 sz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, text);
        ImVec2 pos = {std::floor(cx - sz.x * 0.5f), std::floor(y)};
        dl->AddText(font, fontSize, {pos.x + shadowOff, pos.y + shadowOff}, kColShadow, text);
        dl->AddText(font, fontSize, pos, col, text);
    }

    // Forged metal / crimson-gold game button drawn with ImDrawList
    inline bool forgedButton(const char *id, const char *label, ImVec2 size,
                             ImFont *font, float fontSize, bool primary, bool gearIcon, float pulseT) {
        ImVec2 p0 = ImGui::GetCursorScreenPos();
        ImVec2 p1 = {p0.x + size.x, p0.y + size.y};
        bool clicked = ImGui::InvisibleButton(id, size);
        bool hovered = ImGui::IsItemHovered();
        bool held    = ImGui::IsItemActive();
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        ImDrawList *dl = ImGui::GetWindowDrawList();
        float glow = hovered ? (0.85f + 0.15f * std::sin(pulseT * 5.0f)) : 0.0f;

        // Soft outer warm glow for primary PLAY button
        if (primary) {
            float baseGlow = hovered ? (0.42f * glow) : (0.14f + 0.05f * std::sin(pulseT * 2.2f));
            ImU32 glowCol = IM_COL32(235, 92, 24, (int) (baseGlow * 255.0f));
            dl->AddRect({p0.x - 2.0f, p0.y - 2.0f}, {p1.x + 2.0f, p1.y + 2.0f}, glowCol, 5.0f, 0, 3.0f);
            dl->AddRect({p0.x - 4.0f, p0.y - 4.0f}, {p1.x + 4.0f, p1.y + 4.0f},
                        IM_COL32(215, 68, 16, (int) (baseGlow * 120.0f)), 7.0f, 0, 2.0f);
        }

        // Body gradient
        ImU32 topCol, botCol;
        if (primary) {
            if (held) {
                topCol = IM_COL32(118, 22, 14, 245);
                botCol = IM_COL32(62, 10, 8, 250);
            } else if (hovered) {
                topCol = IM_COL32(182, 42, 22, 245);
                botCol = IM_COL32(102, 16, 12, 250);
            } else {
                topCol = IM_COL32(138, 28, 18, 238);
                botCol = IM_COL32(72, 12, 10, 246);
            }
        } else {
            if (held) {
                topCol = IM_COL32(46, 32, 24, 242);
                botCol = IM_COL32(22, 15, 12, 246);
            } else if (hovered) {
                topCol = IM_COL32(66, 44, 30, 242);
                botCol = IM_COL32(34, 22, 16, 246);
            } else {
                topCol = IM_COL32(38, 27, 22, 232);
                botCol = IM_COL32(20, 14, 12, 240);
            }
        }
        dl->AddRectFilledMultiColor(p0, p1, topCol, topCol, botCol, botCol);

        // Subtle metallic upper sheen
        float midY = p0.y + size.y * 0.44f;
        dl->AddRectFilledMultiColor({p0.x + 2.0f, p0.y + 2.0f}, {p1.x - 2.0f, midY},
                                    IM_COL32(255, 226, 168, primary ? 38 : 22),
                                    IM_COL32(255, 226, 168, primary ? 38 : 22),
                                    IM_COL32(255, 226, 168, 0),
                                    IM_COL32(255, 226, 168, 0));

        // Double forged gold/bronze border
        ImU32 outerBrd = hovered ? kColGoldBright : (primary ? kColGoldMid : kColGoldDim);
        ImU32 innerBrd = primary ? IM_COL32(246, 198, 110, hovered ? 120 : 70)
                                 : IM_COL32(180, 136, 70, hovered ? 85 : 42);
        dl->AddRect(p0, p1, outerBrd, 3.0f, 0, primary ? 1.8f : 1.3f);
        dl->AddRect({p0.x + 3.0f, p0.y + 3.0f}, {p1.x - 3.0f, p1.y - 3.0f}, innerBrd, 2.0f, 0, 1.0f);

        // 4 subtle forged corner rivets on primary button
        if (primary) {
            ImU32 riv = hovered ? kColGoldBright : kColGoldMid;
            dl->AddCircleFilled({p0.x + 7.5f, p0.y + 7.5f}, 1.8f, riv);
            dl->AddCircleFilled({p1.x - 7.5f, p0.y + 7.5f}, 1.8f, riv);
            dl->AddCircleFilled({p0.x + 7.5f, p1.y - 7.5f}, 1.8f, riv);
            dl->AddCircleFilled({p1.x - 7.5f, p1.y - 7.5f}, 1.8f, riv);
        }

        // Label (+ optional gear icon)
        ImVec2 txtSz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, label);
        float iconW = gearIcon ? 20.0f : 0.0f;
        float totalW = txtSz.x + iconW;
        float startX = p0.x + (size.x - totalW) * 0.5f;
        float centerY = p0.y + size.y * 0.5f + (held ? 1.0f : 0.0f);
        ImU32 txtCol = hovered ? IM_COL32(255, 236, 184, 255)
                               : (primary ? kColGoldBright : IM_COL32(232, 206, 160, 245));
        if (gearIcon) {
            drawGearIcon(dl, {startX + 7.0f, centerY}, 6.8f, txtCol);
            startX += iconW;
        }
        ImVec2 tPos = {std::floor(startX), std::floor(centerY - txtSz.y * 0.5f)};
        dl->AddText(font, fontSize, {tPos.x + 1.5f, tPos.y + 1.5f}, kColShadow, label);
        dl->AddText(font, fontSize, tPos, txtCol, label);

        return clicked;
    }

    inline void drawSectionHeader(ImFont *titleFont, const char *title) {
        ImGui::Spacing();
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.92f, 0.74f, 0.38f, 1.0f));
        ImGui::PushFont(titleFont, 15.0f);
        ImGui::TextUnformatted(title);
        ImGui::PopFont();
        ImGui::PopStyleColor();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        ImGui::GetWindowDrawList()->AddRectFilledMultiColor(
            {p.x, p.y - 2.0f}, {p.x + w, p.y - 0.5f},
            IM_COL32(204, 154, 74, 190), IM_COL32(204, 154, 74, 15),
            IM_COL32(204, 154, 74, 15), IM_COL32(204, 154, 74, 190));
        ImGui::Dummy({0.0f, 3.0f});
    }
}

struct WelcomeWindow {
    ImGuiIO& io;
    ImVec4 &clear_color;
    bool &done;
    patch::welcome_window::welcome_data_t& _data;

    bool is_settings = false;
    bool confirm_defaults = false;
    bool confirm_clear_logs = false;
    bool options_loaded = false;
    float anim_time = 0.0f;

    struct MatchLogEntry {
        std::string name;
        uint64_t sizeBytes = 0;
        std::filesystem::file_time_type mtime{};
    };
    std::vector<MatchLogEntry> _log_entries;
    uint64_t _log_total_bytes = 0;
    bool _logs_scanned = false;
    std::string _logs_status_msg;

    SIZE _bg_size{};
    ImTextureID _bg = ImTextureID_Invalid;
    OptionsSection _opt;

    std::vector<std::string> _data_modes;
    int _menuRes_current_data_mode = 0;
    int _gameRes_current_data_mode = 0;
    bool DDrawCompat_detected = false;

    AltResSection _altRes;

    ImFont *bodyFont() const {
        return (io.Fonts && io.Fonts->Fonts.Size > 0) ? io.Fonts->Fonts[0] : ImGui::GetFont();
    }
    ImFont *titleFont() const {
        return (io.Fonts && io.Fonts->Fonts.Size > 1) ? io.Fonts->Fonts[1] : bodyFont();
    }

    WelcomeWindow(ImGuiIO& io, ImVec4 &clear_color, bool &done, patch::welcome_window::welcome_data_t& data) :
        io(io), clear_color(clear_color), done(done), _data(data), _altRes(_opt) {
        io.IniFilename = NULL;
        io.LogFilename = NULL;
        dk2_ui::applyTheme();

        HMODULE mod = GetModuleHandle("flame.dll");
        if(mod) {
            HRSRC myResource = ::FindResource(mod, MAKEINTRESOURCE(IDR_WELCOME__MAIN_BACKGROUND), RT_RCDATA);
            if(HGLOBAL myResourceData = ::LoadResource(mod, myResource)) {
                DWORD size = SizeofResource(mod, myResource);
                if(void *buf = ::LockResource(myResourceData)) {
                    _bg = patch::welcome_window::LoadTextureFromBuffer(buf, size, _bg_size);
                    UnlockResource(buf);
                }
                FreeResource(myResourceData);
            }
        }

        if(HMODULE ddraw = GetModuleHandleA("ddraw.dll")) {
            MyVersionInfo ver(ddraw);
            if(ver.open()) {
                auto desc = ver.queryValue("FileDescription");
                DDrawCompat_detected = desc.contains("DDrawCompat");
            }
        }

        // Pre-load options once so the main screen status ribbon reflects live config immediately
        load_options();
    }

    ~WelcomeWindow() {
        if (_bg != ImTextureID_Invalid) {
            patch::welcome_window::ReleaseTexture(_bg);
            _bg = ImTextureID_Invalid;
        }
    }

    void load_options() {
        _opt.load();
        options_loaded = true;
        {
            _data_modes.clear();
            _data_modes.emplace_back("Auto (Default)");
            for(auto& mode : _data.modes) {
                auto& str = _data_modes.emplace_back();
                str.append(std::to_string(mode.width));
                str.append("x");
                str.append(std::to_string(mode.height));
            }

            menuRes_updateDisplayMode();
            if (_opt._options.count(o_menuRes.path))
                _opt._options[o_menuRes.path]->changed = [this] { menuRes_updateDisplayMode(); };

            gameRes_updateDisplayMode();
            if (_opt._options.count(o_gameRes.path))
                _opt._options[o_gameRes.path]->changed = [this] { gameRes_updateDisplayMode(); };
            if (_opt._options.count(op_Screen_Width))
                _opt._options[op_Screen_Width]->changed = [this] { gameRes_updateDisplayMode(); };
            if (_opt._options.count(op_Screen_Height))
                _opt._options[op_Screen_Height]->changed = [this] { gameRes_updateDisplayMode(); };
        }
        {
            _altRes.updateAvailable();
            _altRes.updateItems();
            if (_opt._options.count(o_altResources.path))
                _opt._options[o_altResources.path]->changed = [this] { _altRes.updateItems(); };
        }
    }

    bool getOptBool(const char *path) const {
        auto it = _opt._options.find(path);
        return (it != _opt._options.end() && it->second && it->second->value.ty == flame_config::VT_Boolean)
               ? it->second->value.bool_value : false;
    }

    void quickBoolCheckbox(const char *label, const char *optPath, const char *tip) {
        auto it = _opt._options.find(optPath);
        if (it == _opt._options.end() || !it->second) return;
        if (ImGui::Checkbox(label, &it->second->value.bool_value)) {
            if (it->second->changed) it->second->changed();
            _opt.update_changes();
        }
        if (tip && *tip) {
            ImGui::SameLine();
            HelpMarker(tip);
        }
    }

    void menuRes_updateDisplayMode() {
        _menuRes_current_data_mode = 0;
        auto it = _opt._options.find(o_menuRes.path);
        if (it == _opt._options.end() || !it->second) return;
        auto &menuRes = it->second->value.str_value;
        if(!menuRes.empty()) {
            for (int i = 1; i < (int) _data_modes.size(); ++i) {
                if(_data_modes[i] == menuRes) {
                    _menuRes_current_data_mode = i;
                    break;
                }
            }
        }
    }

    void gameRes_autoConfigureDk2Options(size_t width, size_t height) {
        if (_opt._options.count(op_Res_1024_768_Enabled) && width >= 1024 && height >= 768)
            _opt._options[op_Res_1024_768_Enabled]->value.bool_value = true;
        if (_opt._options.count(op_Res_1280_1024_Enable) && width >= 1280 && height >= 1024)
            _opt._options[op_Res_1280_1024_Enable]->value.bool_value = true;
        if (_opt._options.count(op_Res_1600_1200_Enable) && width >= 1600 && height >= 1200)
            _opt._options[op_Res_1600_1200_Enable]->value.bool_value = true;

        int dk2ScreenMode = 0;
        if(width >= 400 && height >= 300) dk2ScreenMode = 0;
        if(width >= 512 && height >= 384) dk2ScreenMode = 1;
        if(width >= 640 && height >= 480) dk2ScreenMode = 2;
        if(width >= 800 && height >= 600) dk2ScreenMode = 3;
        if(width >= 1024 && height >= 768) dk2ScreenMode = 4;
        if(width >= 1280 && height >= 1024) dk2ScreenMode = 5;
        if(width >= 1600 && height >= 1200) dk2ScreenMode = 6;
        if (_opt._options.count(op_Screen_Mode_Type))
            _opt._options[op_Screen_Mode_Type]->value.int_value = dk2ScreenMode;

        if (_opt._options.count(o_gog_enabled.path)) {
            _opt._options[o_gog_enabled.path]->value.bool_value = false;
            if ((width == 640 && height == 480)
                || (width == 800 && height == 600)
                || (width == 1024 && height == 768)
                || (width == 1280 && height == 1024)
                || (width == 1600 && height == 1200)) {
                _opt._options[o_gog_enabled.path]->value.bool_value = true;
                if (_opt._options.count(o_gog_Video_HighRes.path))
                    _opt._options[o_gog_Video_HighRes.path]->value.bool_value = width > 1024 && height > 768;
            }
            if (_opt._options.count(o_windowed.path) && _opt._options[o_windowed.path]->value.bool_value)
                _opt._options[o_gog_enabled.path]->value.bool_value = false;
        }
    }

    void gameRes_updateDisplayMode() {
        _gameRes_current_data_mode = 0;
        auto itG = _opt._options.find(o_gameRes.path);
        if (itG != _opt._options.end() && itG->second && !itG->second->value.str_value.empty()) {
            const auto &gameRes = itG->second->value.str_value;
            for (int i = 1; i < (int) _data_modes.size(); ++i) {
                if(_data_modes[i] == gameRes) {
                    _gameRes_current_data_mode = i;
                    break;
                }
            }
            return;
        }
        auto itW = _opt._options.find(op_Screen_Width);
        auto itH = _opt._options.find(op_Screen_Height);
        if (itW == _opt._options.end() || itH == _opt._options.end()) return;
        auto width = itW->second->value.int_value;
        auto height = itH->second->value.int_value;
        for (int i = 1; i < (int) _data_modes.size(); ++i) {
            auto& mode = _data.modes[i - 1];
            if((int) mode.width == width && (int) mode.height == height) {
                _gameRes_current_data_mode = i;
                break;
            }
        }
    }

    std::string buildStatusRibbon() const {
        std::string s;
        if (_gameRes_current_data_mode > 0 && _gameRes_current_data_mode < (int) _data_modes.size()) {
            s += _data_modes[_gameRes_current_data_mode];
        } else {
            s += "1024x768";
        }
        if (getOptBool(o_windowed.path)) s += "  \xE2\x80\xA2  Windowed";
        if (getOptBool("dk2:32BitDisplay")) s += "  \xE2\x80\xA2  32-Bit";
        if (getOptBool("dk2:EnableBumpMapping")) s += "  \xE2\x80\xA2  Bump";
        if (getOptBool("gog:video:Anisotropy")) s += "  \xE2\x80\xA2  AF";
        return s;
    }

    void drawEmbers(ImDrawList *dl, ImVec2 vp) {
        // Gentle rising fire embers originating near the Horned Reaper's flame hand (bottom-left center)
        constexpr int kEmbers = 22;
        for (int i = 0; i < kEmbers; ++i) {
            float fi = (float) i;
            float speed = 0.14f + 0.09f * std::fmod(fi * 0.37f, 1.0f);
            float life = std::fmod(anim_time * speed + fi * 0.173f, 1.0f);
            float baseX = vp.x * (0.20f + 0.32f * std::fmod(fi * 0.618f, 1.0f));
            float sway = std::sin(anim_time * (1.2f + 0.3f * std::fmod(fi, 4.0f)) + fi * 1.9f) * (10.0f + 16.0f * life);
            float x = baseX + sway;
            float y = vp.y * (0.82f - 0.64f * life);
            float alpha = std::sin(life * 3.14159f);
            alpha = alpha * alpha * 0.62f;
            float radius = (1.1f + 1.4f * (1.0f - life));
            int aCore = (int) (alpha * 255.0f);
            int aHalo = (int) (alpha * 85.0f);
            dl->AddCircleFilled({x, y}, radius * 2.4f, IM_COL32(245, 108, 22, aHalo), 10);
            dl->AddCircleFilled({x, y}, radius, IM_COL32(255, 214, 118, aCore), 8);
        }
    }

    void simple_settings() {
        dk2_ui::drawSectionHeader(titleFont(), "DISPLAY");
        ImGui::SetNextItemWidth(210);
        if(ImGui::Combo("Menu Resolution", &_menuRes_current_data_mode, [](void *ctx, int idx) -> const char * {
                return ((WelcomeWindow *) ctx)->_data_modes[idx].c_str();
        }, this, (int) _data_modes.size())) {
            auto &menuRes = _opt._options[o_menuRes.path]->value.str_value;
            if(_menuRes_current_data_mode) {
                size_t width = _data.modes[_menuRes_current_data_mode - 1].width;
                size_t height = _data.modes[_menuRes_current_data_mode - 1].height;
                menuRes = std::to_string(width) + "x" + std::to_string(height);
            } else {
                menuRes.clear();
            }
            _opt.update_changes();
        }

        ImGui::SetNextItemWidth(210);
        if(ImGui::Combo("Game Resolution", &_gameRes_current_data_mode, [](void *ctx, int idx) -> const char * {
                return ((WelcomeWindow *) ctx)->_data_modes[idx].c_str();
        }, this, (int) _data_modes.size())) {
            auto &gameRes = _opt._options[o_gameRes.path]->value.str_value;
            if(_gameRes_current_data_mode) {
                gameRes.clear();
                size_t width = _data.modes[_gameRes_current_data_mode - 1].width;
                size_t height = _data.modes[_gameRes_current_data_mode - 1].height;
                _opt._options[op_Screen_Width]->value.int_value = (int) width;
                _opt._options[op_Screen_Height]->value.int_value = (int) height;
                gameRes_autoConfigureDk2Options(width, height);
            } else {
                gameRes.clear();
            }
            _opt.update_changes();
        }

        if (_opt._options.count(o_windowed.path)) {
            if(ImGui::Checkbox("Windowed Mode", &_opt._options[o_windowed.path]->value.bool_value)) {
                if(_gameRes_current_data_mode) {
                    size_t width = _data.modes[_gameRes_current_data_mode - 1].width;
                    size_t height = _data.modes[_gameRes_current_data_mode - 1].height;
                    gameRes_autoConfigureDk2Options(width, height);
                }
                _opt.update_changes();
            }
        }
        bool gogOn = getOptBool(o_gog_enabled.path);
        ImGui::SameLine(225.0f);
        ImGui::TextColored(gogOn ? ImVec4(0.88f, 0.72f, 0.36f, 1.0f) : ImVec4(0.62f, 0.54f, 0.44f, 1.0f),
                           "GOG Patch: %s", gogOn ? "Active" : "Off");

        dk2_ui::drawSectionHeader(titleFont(), "VISUALS & GAMEPLAY");
        quickBoolCheckbox("32-Bit Color Display", "dk2:32BitDisplay",
                          "Richer 32-bit torch lighting and color gradients instead of 16-bit.");
        quickBoolCheckbox("Lava & Water Bump Mapping", "dk2:EnableBumpMapping",
                          "Enables 3D surface bump mapping on lava and water.");
        quickBoolCheckbox("Anisotropic Texture Filtering", "gog:video:Anisotropy",
                          "Sharper dungeon floor and wall textures at oblique angles (Fullscreen).");
        quickBoolCheckbox("Sine-Wave Water Ripples", "registry:configuration:video:Sine_Wave_Water",
                          "Adds animated wave ripples to water tiles.");
        quickBoolCheckbox("Skip Intro Movies", "flame:skip-intro",
                          "Skip Bullfrog / EA intro videos straight to the Main Menu.");

        dk2_ui::drawSectionHeader(titleFont(), "SMART AI & FLAME v30.0");
        // Non-destructive 1-click presets: switches ONLY flame:ai:enabled without touching custom [flame.ai] settings!
        bool aiOn = getOptBool("flame:ai:enabled");
        ImGui::TextDisabled("Active Preset:");
        ImGui::SameLine();
        ImGui::TextColored(aiOn ? ImVec4(0.96f, 0.78f, 0.38f, 1.0f) : ImVec4(0.68f, 0.74f, 0.80f, 1.0f),
                           "%s", aiOn ? "Smart AI v30 (100% Fair)" : "Pure Fix (Vanilla AI)");
        if (ImGui::Button("Preset: Smart AI v30", ImVec2(170, 26))) {
            // v30.0 Wave E16b-3: On a fresh install without config.toml, seed base [flame.ai] flags
            // without touching graphics/sound/user prefs!
            if (!getOptBool("flame:ai:fair-vision-gold") && !getOptBool("flame:ai:smart-spells")) {
                _opt.apply_smart_ai_v30_preset();
            } else {
                auto it = _opt._options.find("flame:ai:enabled");
                if (it != _opt._options.end() && it->second) {
                    it->second->value.bool_value = true;
                }
            }
            _opt.update_changes();
        }
        Tooltip("Enables fair Ded_AI_v30 Skirmish/MP AI (keeps all your [flame.ai] settings).");
        ImGui::SameLine();
        if (ImGui::Button("Preset: Pure Fix", ImVec2(150, 26))) {
            auto it = _opt._options.find("flame:ai:enabled");
            if (it != _opt._options.end() && it->second) {
                it->second->value.bool_value = false;
                _opt.update_changes();
            }
        }
        Tooltip("Disables Smart AI (Vanilla Keepers + all Flame engine fixes). Never resets your [flame.ai] config!");

        // Tremor visual mode selector (smooth / off / vanilla)
        auto itTremor = _opt._options.find("flame:tremor-effect-mode");
        if (itTremor != _opt._options.end() && itTremor->second) {
            static const char *kTremorModes[3] = {"smooth", "off", "vanilla"};
            int tIdx = 0;
            if (itTremor->second->value.str_value == "off") tIdx = 1;
            else if (itTremor->second->value.str_value == "vanilla") tIdx = 2;
            ImGui::SetNextItemWidth(175);
            if (ImGui::Combo("Tremor Effect Mode", &tIdx, kTremorModes, 3)) {
                itTremor->second->value.str_value = kTremorModes[tIdx];
                _opt.update_changes();
            }
            ImGui::SameLine();
            HelpMarker("smooth: pause-safe high-FPS seismic wave (recommended).\noff: no vertex distortion.\nvanilla: 1999 random jitter.");
        }

        quickBoolCheckbox("Veteran Map Knowledge (AI Briefing)", "flame:ai:fair-static-map-briefing",
                          "ON by default: AI knows static neutral map layout (Portals, Gems, Mana Vaults, Neutral Rooms) just like a human sees on the Skirmish preview, while staying 100% blind to enemy fog-of-war. Uncheck for strict blind exploration.");
        quickBoolCheckbox("Living Heroes (Skirmish)", "flame:ai:living-heroes",
                          "ON by default (Skirmish only, disabled in Campaign): Good Heroes organize Garrison Alarms, Counter-Raids, Prison Breaks, and Dwarf Breaches over open corridors.");
        quickBoolCheckbox("Enable Doors (AI)", "flame:ai:enable-doors",
                          "ON by default: Smart AI manufactures and places tactical Doors on base chokepoints. Uncheck for open-corridor Skirmish rules.");
        quickBoolCheckbox("Enable Traps (AI)", "flame:ai:enable-traps",
                          "ON by default: Smart AI manufactures and builds Heart killbox & choke Traps. Uncheck for no-trap Skirmish rules.");
        quickBoolCheckbox("Smart Imp Haul Pathing (Safe Rescue & Specials)", "flame:smart-imp-haul-pathing",
                          "ON by default (Human & AI): Imps carrying/rescuing unconscious units or Dungeon Specials prefer own claimed tiles, avoid enemy territory, and route around water when a dry detour is faster. Uncheck for vanilla straight-line Imp pathing.");
        quickBoolCheckbox("No Fog of War (Player Only, SP)", "flame:player-no-fog-of-war",
                          "Reveals the dungeon & minimap strictly for the human player in Single Player. Auto-disabled in Multiplayer; Smart AI stays 100% blind behind its own fair fog-of-war.");
        quickBoolCheckbox("Spectator Mode (Watch AI vs AI, Free Camera)", "flame:spectator-mode",
                          "Hands Player 1 to Ded_AI_v30 in SP Skirmish, reveals full map for you (AI stays 100% fair), unlocks free camera + F10 Keeper jump, and blocks all interference clicks! Press F9 anytime to toggle Live HUD.");
        quickBoolCheckbox("Show Live HUD on Start [F9]", "flame:live-hud",
                          "Show the Obsidian & Forged Gold FLAME LIVE HUD automatically at match start (DirectDraw / D3D renderer; auto-hidden under OpenGL). Toggle anytime in-game with F9.");

        dk2_ui::drawSectionHeader(titleFont(), _altRes.isChanged() ? "ALTERNATIVE RESOURCES*" : "ALTERNATIVE RESOURCES");
        _altRes.render();
    }

    static std::filesystem::path getMatchLogsDir() {
        return std::filesystem::path(patch::smart_ai::getMatchLogsDirW());
    }

    void refreshMatchLogsList() {
        namespace fs = std::filesystem;
        _log_entries.clear();
        _log_total_bytes = 0;
        _logs_scanned = true;
        std::error_code ec;
        fs::path dir = getMatchLogsDir();
        if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) return;
        for (const auto &entry : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            std::string ext = entry.path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(),
                           [](unsigned char c) { return (char) std::tolower(c); });
            if (ext != ".log") continue;
            MatchLogEntry item;
            item.name = entry.path().filename().string();
            item.sizeBytes = (uint64_t) entry.file_size(ec);
            item.mtime = entry.last_write_time(ec);
            _log_total_bytes += item.sizeBytes;
            _log_entries.push_back(std::move(item));
        }
        std::sort(_log_entries.begin(), _log_entries.end(),
                  [](const MatchLogEntry &a, const MatchLogEntry &b) {
                      if (a.mtime != b.mtime) return a.mtime > b.mtime;
                      return a.name > b.name;
                  });
    }

    void clearAllMatchLogs() {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path dir = getMatchLogsDir();
        int removed = 0;
        if (fs::exists(dir, ec) && fs::is_directory(dir, ec)) {
            for (const auto &entry : fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec)) {
                if (!entry.is_regular_file(ec)) continue;
                std::string fname = entry.path().filename().string();
                std::string ext = entry.path().extension().string();
                std::transform(ext.begin(), ext.end(), ext.begin(),
                               [](unsigned char c) { return (char) std::tolower(c); });
                if (ext == ".log" || fname == ".match_saves.idx") {
                    if (fs::remove(entry.path(), ec) && ext == ".log") {
                        ++removed;
                    }
                }
            }
        }
        refreshMatchLogsList();
        char buf[128];
        std::snprintf(buf, sizeof(buf), "Cleared %d match log file(s).", removed);
        _logs_status_msg = buf;
    }

    void openMatchLogsFolder() {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path dir = getMatchLogsDir();
        fs::create_directories(dir, ec);
        std::wstring dirW = dir.wstring();
        ShellExecuteW(nullptr, L"open", dirW.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }

    static std::string formatBytesSize(uint64_t bytes) {
        char buf[48];
        if (bytes >= 1024ull * 1024ull) {
            std::snprintf(buf, sizeof(buf), "%.2f MB", (double) bytes / (1024.0 * 1024.0));
        } else if (bytes >= 1024ull) {
            std::snprintf(buf, sizeof(buf), "%.1f KB", (double) bytes / 1024.0);
        } else {
            std::snprintf(buf, sizeof(buf), "%llu B", (unsigned long long) bytes);
        }
        return std::string(buf);
    }

    void logs_settings() {
        if (!_logs_scanned) refreshMatchLogsList();

        dk2_ui::drawSectionHeader(titleFont(), "AI MATCH LOGS");

        quickBoolCheckbox("Save Per-Match AI Logs (flame/logs/)", "flame:ai:match-logs",
                          "ON by default: writes a separate Smart AI log file for every match into flame/logs/ "
                          "(automatically continues the same file when you save & reload!). "
                          "Share any .log file for bug reports or AI balance feedback.");

        ImGui::Spacing();
        ImGui::TextColored(ImVec4(0.76f, 0.68f, 0.56f, 0.95f),
                           "Folder: flame\\logs\\   |   Files: %d   |   Total Size: %s",
                           (int) _log_entries.size(), formatBytesSize(_log_total_bytes).c_str());

        ImGui::Spacing();
        float availW = std::max(320.0f, ImGui::GetContentRegionAvail().x);
        float gap = 8.0f;
        float openW = std::floor((availW - gap * 2.0f) * 0.45f);
        float clearW = std::floor((availW - gap * 2.0f) * 0.33f);
        float refW = std::max(72.0f, availW - openW - clearW - gap * 2.0f);
        float btnH = 30.0f;
        if (dk2_ui::forgedButton("##btn_open_logs", "OPEN LOGS FOLDER", {openW, btnH}, titleFont(), 12.5f, true, false, anim_time)) {
            openMatchLogsFolder();
        }
        Tooltip("Open flame\\logs\\ in Windows Explorer to view or send match logs.");

        ImGui::SameLine(0.0f, gap);
        ImGui::BeginDisabled(_log_entries.empty());
        if (dk2_ui::forgedButton("##btn_clear_logs", "CLEAR LOGS", {clearW, btnH}, titleFont(), 12.5f, false, false, anim_time)) {
            confirm_clear_logs = true;
        }
        ImGui::EndDisabled();
        Tooltip("Delete all saved per-match .log files in flame\\logs\\ (asks Yes / No).");

        ImGui::SameLine(0.0f, gap);
        if (dk2_ui::forgedButton("##btn_refresh_logs", "REFRESH", {refW, btnH}, titleFont(), 12.0f, false, false, anim_time)) {
            _logs_status_msg.clear();
            refreshMatchLogsList();
        }

        if (!_logs_status_msg.empty()) {
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.42f, 1.0f), "%s", _logs_status_msg.c_str());
        }

        dk2_ui::drawSectionHeader(titleFont(), "RECENT MATCH LOGS");
        ImGui::BeginChild("logs_list_box", {0.0f, 0.0f}, ImGuiChildFlags_Borders);
        if (_log_entries.empty()) {
            ImGui::TextColored(ImVec4(0.65f, 0.57f, 0.46f, 0.9f),
                               "No match logs saved yet. Start any Skirmish or Campaign match and your log will appear here.");
        } else {
            for (const auto &item : _log_entries) {
                ImGui::TextColored(ImVec4(0.94f, 0.88f, 0.76f, 1.0f), "%s", item.name.c_str());
                ImGui::SameLine(std::max(260.0f, ImGui::GetContentRegionAvail().x - 80.0f));
                ImGui::TextColored(ImVec4(0.72f, 0.62f, 0.48f, 0.95f), "%s", formatBytesSize(item.sizeBytes).c_str());
            }
        }
        ImGui::EndChild();
    }

    void settings_tick() {
        // Engraved header bar
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.78f, 0.42f, 1.0f));
        ImGui::PushFont(titleFont(), 20.0f);
        ImGui::TextUnformatted("KEEPER SETTINGS");
        ImGui::PopFont();
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + 5.0f);
        ImGui::TextColored(ImVec4(0.68f, 0.58f, 0.46f, 0.9f), "  |  Flame \xE2\x80\xA2 Smart AI v30.0");
        ImGui::Spacing();

        if (ImGui::BeginTabBar("Settings", ImGuiTabBarFlags_None)) {
            if (ImGui::BeginTabItem("Quick Setup")) {
                ImGui::BeginChild("quick_scroll", {0, 0}, ImGuiChildFlags_None);
                simple_settings();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Logs")) {
                ImGui::BeginChild("logs_scroll", {0, 0}, ImGuiChildFlags_None);
                logs_settings();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem(_opt.isChanged() ? "All Options*###all_changes" : "All Options###all_changes")) {
                ImGui::BeginChild("all_scroll", {0, 0}, ImGuiChildFlags_None);
                _opt.render();
                ImGui::EndChild();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
    }

    void settings_bottom_tick() {
        ImVec2 avail = ImGui::GetContentRegionAvail();
        float btnH = 34.0f;
        float yOff = std::max(0.0f, (avail.y - btnH) * 0.5f);
        ImGui::SetCursorPosY(ImGui::GetCursorPosY() + yOff);

        const char *okLabel = _opt.isChanged() ? "SAVE & BACK*" : "SAVE & BACK";
        if (dk2_ui::forgedButton("##btn_save", okLabel, {150.0f, btnH}, titleFont(), 14.5f, true, false, anim_time)) {
            _opt.save();
            is_settings = false;
        }
        ImGui::SameLine(0.0f, 10.0f);
        if (dk2_ui::forgedButton("##btn_cancel", "CANCEL", {110.0f, btnH}, titleFont(), 14.5f, false, false, anim_time)) {
            load_options();  // revert unsaved changes cleanly
            is_settings = false;
        }
        ImGui::SameLine(avail.x - 102.0f + ImGui::GetStyle().WindowPadding.x);
        if (dk2_ui::forgedButton("##btn_def", "DEFAULTS", {102.0f, btnH}, titleFont(), 13.0f, false, false, anim_time)) {
            confirm_defaults = true;
        }
        Tooltip("Restore our recommended Flame & Smart AI v30.0 default setup (asks Yes / No).");
    }

    void drawConfirmDefaultsModal() {
        ImVec2 vp = io.DisplaySize;
        ImGui::SetNextWindowPos({0.0f, 0.0f}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(vp, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        if (ImGui::Begin("confirm_defaults_overlay", NULL,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar)) {
            ImDrawList *dl = ImGui::GetWindowDrawList();
            // Darken entire background behind modal
            dl->AddRectFilled({0.0f, 0.0f}, vp, IM_COL32(6, 4, 3, 200));

            float boxW = std::min(372.0f, vp.x - 36.0f);
            float boxH = 238.0f;
            ImVec2 p0 = {std::floor((vp.x - boxW) * 0.5f), std::floor((vp.y - boxH) * 0.5f)};
            ImVec2 p1 = {p0.x + boxW, p0.y + boxH};

            // Forged obsidian modal card with warm drop shadow & golden double border
            dl->AddRectFilled({p0.x + 4.0f, p0.y + 6.0f}, {p1.x + 4.0f, p1.y + 6.0f}, IM_COL32(0, 0, 0, 170), 5.0f);
            dl->AddRectFilledMultiColor(p0, p1,
                                        IM_COL32(28, 19, 15, 252), IM_COL32(28, 19, 15, 252),
                                        IM_COL32(14, 9, 8, 254),   IM_COL32(14, 9, 8, 254));
            dl->AddRect(p0, p1, dk2_ui::kColGoldMid, 4.0f, 0, 1.8f);
            dl->AddRect({p0.x + 4.0f, p0.y + 4.0f}, {p1.x - 4.0f, p1.y - 4.0f},
                        IM_COL32(180, 134, 62, 80), 3.0f, 0, 1.0f);
            dk2_ui::drawCornerBrackets(dl, p0, p1, 16.0f, dk2_ui::kColGoldBright, 1.8f);

            dk2_ui::drawCenteredShadowText(dl, titleFont(), 17.5f, vp.x * 0.5f, p0.y + 18.0f,
                                           "RESTORE DEFAULT SETUP?", dk2_ui::kColGoldBright, 1.6f);
            dk2_ui::drawOrnateDivider(dl, p0.x + 26.0f, p1.x - 26.0f, p0.y + 46.0f);

            ImGui::SetCursorPos({p0.x + 22.0f, p0.y + 58.0f});
            ImGui::BeginGroup();
            ImGui::PushTextWrapPos(p1.x - 22.0f);
            ImGui::TextColored(ImVec4(0.92f, 0.85f, 0.74f, 1.0f),
                               "Reset graphics, Flame and Smart AI settings back to our curated v30.0 setup (1024x768, 32-Bit, AF, Sine-Wave Water)?");
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.68f, 0.60f, 0.48f, 1.0f),
                               "Your hotkeys, audio volume and player name will remain intact.");
            ImGui::PopTextWrapPos();
            ImGui::EndGroup();

            float btnW = (boxW - 56.0f) * 0.5f;
            float btnH = 38.0f;
            float btnY = p1.y - btnH - 18.0f;

            ImGui::SetCursorPos({p0.x + 22.0f, btnY});
            if (dk2_ui::forgedButton("##confirm_yes", "YES", {btnW, btnH}, titleFont(), 16.0f, true, false, anim_time)) {
                _opt.reset_to_keeper_defaults();
                _opt.update_changes();
                gameRes_updateDisplayMode();
                menuRes_updateDisplayMode();
                _altRes.updateItems();
                confirm_defaults = false;
            }
            ImGui::SetCursorPos({p0.x + 22.0f + btnW + 12.0f, btnY});
            if (dk2_ui::forgedButton("##confirm_no", "NO", {btnW, btnH}, titleFont(), 16.0f, false, false, anim_time)
                || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                confirm_defaults = false;
            }
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }

    void drawConfirmClearLogsModal() {
        ImVec2 vp = io.DisplaySize;
        ImGui::SetNextWindowPos({0.0f, 0.0f}, ImGuiCond_Always);
        ImGui::SetNextWindowSize(vp, ImGuiCond_Always);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        if (ImGui::Begin("confirm_clear_logs_overlay", NULL,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar)) {
            ImDrawList *dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled({0.0f, 0.0f}, vp, IM_COL32(6, 4, 3, 200));

            float boxW = std::min(372.0f, vp.x - 36.0f);
            float boxH = 224.0f;
            ImVec2 p0 = {std::floor((vp.x - boxW) * 0.5f), std::floor((vp.y - boxH) * 0.5f)};
            ImVec2 p1 = {p0.x + boxW, p0.y + boxH};

            dl->AddRectFilled({p0.x + 4.0f, p0.y + 6.0f}, {p1.x + 4.0f, p1.y + 6.0f}, IM_COL32(0, 0, 0, 170), 5.0f);
            dl->AddRectFilledMultiColor(p0, p1,
                                        IM_COL32(28, 19, 15, 252), IM_COL32(28, 19, 15, 252),
                                        IM_COL32(14, 9, 8, 254),   IM_COL32(14, 9, 8, 254));
            dl->AddRect(p0, p1, dk2_ui::kColGoldMid, 4.0f, 0, 1.8f);
            dl->AddRect({p0.x + 4.0f, p0.y + 4.0f}, {p1.x - 4.0f, p1.y - 4.0f},
                        IM_COL32(180, 134, 62, 80), 3.0f, 0, 1.0f);
            dk2_ui::drawCornerBrackets(dl, p0, p1, 16.0f, dk2_ui::kColGoldBright, 1.8f);

            dk2_ui::drawCenteredShadowText(dl, titleFont(), 17.5f, vp.x * 0.5f, p0.y + 18.0f,
                                           "CLEAR ALL AI LOGS?", dk2_ui::kColGoldBright, 1.6f);
            dk2_ui::drawOrnateDivider(dl, p0.x + 26.0f, p1.x - 26.0f, p0.y + 46.0f);

            ImGui::SetCursorPos({p0.x + 22.0f, p0.y + 58.0f});
            ImGui::BeginGroup();
            ImGui::PushTextWrapPos(p1.x - 22.0f);
            ImGui::TextColored(ImVec4(0.92f, 0.85f, 0.74f, 1.0f),
                               "Are you sure you want to permanently delete all %d match log file(s) (%s) from flame\\logs\\?",
                               (int) _log_entries.size(), formatBytesSize(_log_total_bytes).c_str());
            ImGui::Spacing();
            ImGui::TextColored(ImVec4(0.68f, 0.60f, 0.48f, 1.0f),
                               "Your game saves and Flame settings will not be affected.");
            ImGui::PopTextWrapPos();
            ImGui::EndGroup();

            float btnW = (boxW - 56.0f) * 0.5f;
            float btnH = 38.0f;
            float btnY = p1.y - btnH - 18.0f;

            ImGui::SetCursorPos({p0.x + 22.0f, btnY});
            if (dk2_ui::forgedButton("##clear_logs_yes", "YES", {btnW, btnH}, titleFont(), 16.0f, true, false, anim_time)) {
                clearAllMatchLogs();
                confirm_clear_logs = false;
            }
            ImGui::SetCursorPos({p0.x + 22.0f + btnW + 12.0f, btnY});
            if (dk2_ui::forgedButton("##clear_logs_no", "NO", {btnW, btnH}, titleFont(), 16.0f, false, false, anim_time)
                || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                confirm_clear_logs = false;
            }
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }

    void main_tick() {
        ImVec2 vp = ImGui::GetWindowSize();
        ImDrawList *dl = ImGui::GetWindowDrawList();

        // Background artwork (full cover, preserving clean proportions)
        if (_bg != ImTextureID_Invalid) {
            dl->AddImage(_bg, {0.0f, 0.0f}, vp);
        }

        // Subtle atmospheric embers rising from the Reaper's flame
        drawEmbers(dl, vp);

        // Top cinematic vignette for crisp engraved title
        dl->AddRectFilledMultiColor(
            {0.0f, 0.0f}, {vp.x, vp.y * 0.24f},
            IM_COL32(8, 5, 4, 225), IM_COL32(8, 5, 4, 225),
            IM_COL32(8, 5, 4, 0),   IM_COL32(8, 5, 4, 0));

        // Bottom cinematic vignette for crisp button contrast (keeps Reaper face & flame untouched!)
        dl->AddRectFilledMultiColor(
            {0.0f, vp.y * 0.64f}, vp,
            IM_COL32(8, 5, 4, 0),   IM_COL32(8, 5, 4, 0),
            IM_COL32(10, 6, 5, 245), IM_COL32(10, 6, 5, 245));

        // Subtle dark side vignettes
        dl->AddRectFilledMultiColor(
            {0.0f, 0.0f}, {vp.x * 0.09f, vp.y},
            IM_COL32(6, 4, 3, 130), IM_COL32(6, 4, 3, 0),
            IM_COL32(6, 4, 3, 0),   IM_COL32(6, 4, 3, 130));
        dl->AddRectFilledMultiColor(
            {vp.x * 0.91f, 0.0f}, vp,
            IM_COL32(6, 4, 3, 0),   IM_COL32(6, 4, 3, 130),
            IM_COL32(6, 4, 3, 130), IM_COL32(6, 4, 3, 0));

        // Forged inner border + gothic corner brackets
        dl->AddRect({8.0f, 8.0f}, {vp.x - 8.0f, vp.y - 8.0f}, IM_COL32(168, 122, 56, 105), 0.0f, 0, 1.0f);
        dk2_ui::drawCornerBrackets(dl, {8.0f, 8.0f}, {vp.x - 8.0f, vp.y - 8.0f}, 20.0f, dk2_ui::kColGoldMid, 1.8f);

        // Engraved top logo plaque
        dk2_ui::drawCenteredShadowText(dl, titleFont(), 25.5f, vp.x * 0.5f, 20.0f,
                                       "DUNGEON KEEPER 2", dk2_ui::kColGoldBright, 2.2f);
        dk2_ui::drawOrnateDivider(dl, vp.x * 0.14f, vp.x * 0.86f, 54.0f);
        dk2_ui::drawCenteredShadowText(dl, titleFont(), 12.5f, vp.x * 0.5f, 62.0f,
                                       "FLAME EDITION   \xE2\x80\xA2   SMART AI v30.0", dk2_ui::kColBronzeMuted, 1.4f);

        // Bottom forged control cluster
        float panelW = vp.x - 48.0f;
        float leftX = 24.0f;
        float playH = 52.0f;
        float subH  = 36.0f;
        float bottomPad = 36.0f;
        float subY  = vp.y - bottomPad - subH;
        float playY = subY - 10.0f - playH;

        // Primary PLAY button
        ImGui::SetCursorPos({leftX, playY});
        if (dk2_ui::forgedButton("##btn_play", "ENTER THE DUNGEON", {panelW, playH},
                                 titleFont(), 20.0f, true, false, anim_time)) {
            _data.play = true;
            done = true;
        }

        // Secondary row: SETTINGS (with forged gear icon) + EXIT
        float gap = 10.0f;
        float setW = panelW * 0.64f;
        float exitW = panelW - setW - gap;
        ImGui::SetCursorPos({leftX, subY});
        if (dk2_ui::forgedButton("##btn_settings", "SETTINGS", {setW, subH},
                                 titleFont(), 15.0f, false, true, anim_time)) {
            load_options();
            _logs_scanned = false;
            _logs_status_msg.clear();
            is_settings = true;
        }
        ImGui::SetCursorPos({leftX + setW + gap, subY});
        if (dk2_ui::forgedButton("##btn_exit", "EXIT", {exitW, subH},
                                 titleFont(), 15.0f, false, false, anim_time)) {
            _data.play = false;
            done = true;
        }

        // Clean bottom status ribbon showing active config
        std::string ribbon = buildStatusRibbon();
        dk2_ui::drawCenteredShadowText(dl, bodyFont(), 12.0f, vp.x * 0.5f, vp.y - 26.0f,
                                       ribbon.c_str(), IM_COL32(182, 158, 126, 210), 1.0f);
    }

    void draw() {
        if(is_settings) {
            // Subtle darkened Reaper artwork behind frosted obsidian settings panel
            if(_bg != ImTextureID_Invalid) {
                ImGui::SetNextWindowPos({0.0f, 0.0f}, ImGuiCond_Always);
                ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
                if (ImGui::Begin("bg", NULL, ImGuiWindowFlags_NoDecoration |
                                     ImGuiWindowFlags_NoMove |
                                     ImGuiWindowFlags_NoBringToFrontOnFocus |
                                     ImGuiWindowFlags_NoInputs)) {
                    ImDrawList *dl = ImGui::GetWindowDrawList();
                    dl->AddImage(_bg, {0.0f, 0.0f}, io.DisplaySize);
                    dl->AddRectFilled({0.0f, 0.0f}, io.DisplaySize, IM_COL32(11, 7, 6, 224));
                }
                ImGui::End();
                ImGui::PopStyleVar();
            }

            float bt_h = 52.0f;
            ImGui::SetNextWindowPos({0.0f, 0.0f});
            ImGui::SetNextWindowSize({io.DisplaySize.x, io.DisplaySize.y - bt_h});
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
            bool anyModal = confirm_defaults || confirm_clear_logs;
            if(ImGui::Begin("settings_win", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove)) {
                ImGui::BeginDisabled(anyModal);
                settings_tick();
                ImGui::EndDisabled();
            }
            ImGui::End();
            ImGui::PopStyleColor();

            ImGui::SetNextWindowPos({0.0f, io.DisplaySize.y - bt_h});
            ImGui::SetNextWindowSize({io.DisplaySize.x, bt_h});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {14.0f, 8.0f});
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.07f, 0.045f, 0.038f, 0.96f));
            if(ImGui::Begin("bottom_win", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove)) {
                ImDrawList *dl = ImGui::GetWindowDrawList();
                dl->AddLine({0.0f, io.DisplaySize.y - bt_h}, {io.DisplaySize.x, io.DisplaySize.y - bt_h},
                            dk2_ui::kColGoldDim, 1.5f);
                ImGui::BeginDisabled(anyModal);
                settings_bottom_tick();
                ImGui::EndDisabled();
            }
            ImGui::End();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();

            if (confirm_defaults) {
                drawConfirmDefaultsModal();
            } else if (confirm_clear_logs) {
                drawConfirmClearLogsModal();
            }
        } else {
            ImGui::SetNextWindowPos({0.0f, 0.0f}, ImGuiCond_Always);
            ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0.0f, 0.0f});
            ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.05f, 0.035f, 0.03f, 1.0f));
            if(ImGui::Begin("main_win", NULL, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar)) {
                main_tick();
            }
            ImGui::End();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar(2);
        }
    }

    MyTimer timer;
    time_t lastTime = 0;

    void tick() {
        time_t tick_start = timer.now_ms();
        if(lastTime) {
            float dt = (float) (tick_start - lastTime) * 0.001f;
            if (dt > 0.0f && dt < 0.25f) anim_time += dt;
            int fps = 60;
            int mspf = 1000 / fps;
            time_t delta = mspf - (tick_start - lastTime);
            if (delta > 0) timer.sleep(delta);
        }
        lastTime = timer.now_ms();
        draw();
    }
};

void *patch::welcome_window::create(ImGuiIO& io, ImVec4 &clear_color, bool &done, welcome_data_t& data) {
    return new WelcomeWindow(io, clear_color, done, data);
}
void patch::welcome_window::tick(void *ptr) {
    ((WelcomeWindow *) ptr)->tick();
}
void patch::welcome_window::destroy(void *ptr) {
    delete (WelcomeWindow *) ptr;
}
