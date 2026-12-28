// Dear ImGui: standalone example application for DirectX 9

// Learn about Dear ImGui:
// - FAQ                  https://dearimgui.com/faq
// - Getting Started      https://dearimgui.com/getting-started
// - Documentation        https://dearimgui.com/docs (same as your local docs/ folder).
// - Introduction, links and more at the top of imgui.cpp

#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"
#include <Windows.h>
#include <shellapi.h>
#include <cstdio>
#include <set>
#include <d3d9.h>
#include <direct.h>
#include <tchar.h>
#include "../welcome_window_imgui.h"
#include "imgui_main_dx9.h"

// Data
namespace patch::welcome_window {
    LPDIRECT3D9 g_pD3D = nullptr;
    LPDIRECT3DDEVICE9 g_pd3dDevice = nullptr;
    bool g_DeviceLost = false;
    UINT g_ResizeWidth = 0, g_ResizeHeight = 0;
    D3DPRESENT_PARAMETERS g_d3dpp = {};

    inline bool operator<(const DisplayMode_t& lhs, const DisplayMode_t& rhs) {
        return (lhs.width != rhs.width) ? (lhs.width < rhs.width) : (lhs.height < rhs.height);
    }
}
using namespace patch::welcome_window;

// Forward declarations of helper functions
bool CreateDeviceD3D(HWND hWnd);
void CleanupDeviceD3D();
void ResetDevice();
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// Main code
bool patch::welcome_window::imgui_main(welcome_data_t& data) {
    // Make process DPI aware and obtain main monitor scale
    ImGui_ImplWin32_EnableDpiAwareness();
    float main_scale = ImGui_ImplWin32_GetDpiScaleForMonitor(::MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));

    SIZE size = data.win32_size;
    int winW = (int) (size.cx * main_scale);
    int winH = (int) (size.cy * main_scale);
    RECT rect;
    GetClientRect(GetDesktopWindow(), &rect);
    rect.left = (rect.right - winW) / 2;
    rect.top = (rect.bottom - winH) / 2;

    // Load native Dungeon Keeper 2 icon from the running executable for title bar & taskbar
    HICON hAppIcon = nullptr;
    HICON hAppIconSm = nullptr;
    {
        wchar_t exePath[MAX_PATH] = {};
        if (::GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
            ::ExtractIconExW(exePath, 0, &hAppIcon, &hAppIconSm, 1);
        }
    }

    // Create application window
    WNDCLASSEXW wc = {
        sizeof(wc), CS_CLASSDC, WndProc, 0L, 0L,
        GetModuleHandle(nullptr), hAppIcon, nullptr, nullptr,
        nullptr, data.win32_class_name, hAppIconSm};
    ::RegisterClassExW(&wc);
    DWORD dwStyle = (WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU);  // WS_OVERLAPPEDWINDOW
    HWND hwnd = ::CreateWindowW(
        wc.lpszClassName, data.win32_title, dwStyle,
        rect.left, rect.top, winW, winH,
        nullptr, nullptr, wc.hInstance, nullptr);

    // Enable Windows 10/11 immersive dark title bar dynamically (safe on all Windows versions)
    if (HMODULE dwm = ::LoadLibraryA("dwmapi.dll")) {
        using DwmSetWindowAttributeFn = HRESULT (WINAPI *)(HWND, DWORD, LPCVOID, DWORD);
        if (auto fn = (DwmSetWindowAttributeFn) ::GetProcAddress(dwm, "DwmSetWindowAttribute")) {
            BOOL darkMode = TRUE;
            if (FAILED(fn(hwnd, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &darkMode, sizeof(darkMode)))) {
                fn(hwnd, 19 /*pre-20H1*/, &darkMode, sizeof(darkMode));
            }
            COLORREF capColor = RGB(18, 12, 10);
            fn(hwnd, 35 /*DWMWA_CAPTION_COLOR*/, &capColor, sizeof(capColor));
            COLORREF txtColor = RGB(232, 194, 118);
            fn(hwnd, 36 /*DWMWA_TEXT_COLOR*/, &txtColor, sizeof(txtColor));
            COLORREF brdColor = RGB(140, 102, 46);
            fn(hwnd, 34 /*DWMWA_BORDER_COLOR*/, &brdColor, sizeof(brdColor));
        }
        ::FreeLibrary(dwm);
    }

    // Initialize Direct3D
    if (!CreateDeviceD3D(hwnd)) {
        CleanupDeviceD3D();
        ::DestroyWindow(hwnd);
        ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
        if (hAppIcon) ::DestroyIcon(hAppIcon);
        if (hAppIconSm) ::DestroyIcon(hAppIconSm);
        return false;
    }

    {
        HRESULT hr;
        std::set<DisplayMode_t> modes;
        UINT numModes = g_pD3D->GetAdapterModeCount(D3DADAPTER_DEFAULT, D3DFMT_X8R8G8B8);
        for (UINT i = 0; i < numModes; ++i) {
            D3DDISPLAYMODE mode;
            if(SUCCEEDED(hr = g_pD3D->EnumAdapterModes(
                D3DADAPTER_DEFAULT, D3DFMT_X8R8G8B8,
                i, &mode
            ))) {
//                printf("- %dx%d %d\n", mode.Width, mode.Height, mode.Format);
                modes.emplace(mode.Width, mode.Height);
            }
        }
        for(auto &mode : modes) {
//            printf("- %dx%d\n", mode.width, mode.height);
            data.modes.push_back(mode);
        }
    }

    // Show the window
    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);

    // Setup Dear ImGui context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    (void) io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard; // Enable Keyboard Controls
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad; // Enable Gamepad Controls

    // Setup Dear ImGui style
    ImGui::StyleColorsDark();
    // ImGui::StyleColorsLight();

    // Setup scaling
    ImGuiStyle& style = ImGui::GetStyle();
    style.ScaleAllSizes(main_scale); // Bake a fixed style scale. (until we have a solution for dynamic style scaling, changing this requires resetting Style + calling this again)
    style.FontScaleDpi = main_scale; // Set initial font scale. (using io.ConfigDpiScaleFonts=true makes this unnecessary. We leave both here for documentation purpose)

    // Setup Platform/Renderer backends
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX9_Init(g_pd3dDevice);

    // Load classic gothic-serif fonts matching Dungeon Keeper 2 typography (safe fallbacks!)
    auto loadFirstFont = [&](std::initializer_list<const char *> paths, float px) -> ImFont * {
        for (const char *p : paths) {
            DWORD attrs = ::GetFileAttributesA(p);
            if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
                if (ImFont *f = io.Fonts->AddFontFromFileTTF(p, px)) return f;
            }
        }
        return nullptr;
    };
    ImFont *bodyFont = loadFirstFont({
        "C:\\Windows\\Fonts\\georgia.ttf",
        "C:\\Windows\\Fonts\\segoeui.ttf",
        "C:\\Windows\\Fonts\\times.ttf"
    }, 15.5f);
    if (!bodyFont) {
        io.Fonts->AddFontDefault();
    }
    (void) loadFirstFont({
        "C:\\Windows\\Fonts\\palab.ttf",
        "C:\\Windows\\Fonts\\georgiab.ttf",
        "C:\\Windows\\Fonts\\timesbd.ttf"
    }, 22.0f);

    // Deep obsidian clear color matching DK2 stone aesthetic
    ImVec4 clear_color = ImVec4(0.055f, 0.038f, 0.032f, 1.00f);

    // Main loop
    bool done = false;
    void *window = patch::welcome_window::create(io, clear_color, done, data);
    while (!done) {
        // Poll and handle messages (inputs, window resize, etc.)
        // See the WndProc() function below for our to dispatch events to the Win32 backend.
        MSG msg;
        while (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            if (msg.message == WM_QUIT)
                done = true;
        }
        if (done)
            break;

        if (::IsIconic(hwnd)) {
            ::Sleep(10);
            continue;
        }

        // Handle lost D3D9 device
        if (g_DeviceLost) {
            HRESULT hr = g_pd3dDevice->TestCooperativeLevel();
            if (hr == D3DERR_DEVICELOST) {
                ::Sleep(10);
                continue;
            }
            if (hr == D3DERR_DEVICENOTRESET)
                ResetDevice();
            g_DeviceLost = false;
        }

        // Handle window resize (we don't resize directly in the WM_SIZE handler)
        if (g_ResizeWidth != 0 && g_ResizeHeight != 0) {
            g_d3dpp.BackBufferWidth = g_ResizeWidth;
            g_d3dpp.BackBufferHeight = g_ResizeHeight;
            g_ResizeWidth = g_ResizeHeight = 0;
            ResetDevice();
        }

        // Start the Dear ImGui frame
        ImGui_ImplDX9_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        patch::welcome_window::tick(window);

        // Rendering
        ImGui::EndFrame();
        g_pd3dDevice->SetRenderState(D3DRS_ZENABLE, FALSE);
        g_pd3dDevice->SetRenderState(D3DRS_ALPHABLENDENABLE, FALSE);
        g_pd3dDevice->SetRenderState(D3DRS_SCISSORTESTENABLE, FALSE);
        D3DCOLOR clear_col_dx = D3DCOLOR_RGBA((int) (clear_color.x * clear_color.w * 255.0f), (int) (clear_color.y * clear_color.w * 255.0f), (int) (clear_color.z * clear_color.w * 255.0f), (int) (clear_color.w * 255.0f));
        g_pd3dDevice->Clear(0, nullptr, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER, clear_col_dx, 1.0f, 0);
        if (g_pd3dDevice->BeginScene() >= 0) {
            ImGui::Render();
            ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
            g_pd3dDevice->EndScene();
        }
        HRESULT result = g_pd3dDevice->Present(nullptr, nullptr, nullptr, nullptr);
        if (result == D3DERR_DEVICELOST)
            g_DeviceLost = true;
    }

    // Cleanup
    patch::welcome_window::destroy(window);
    ImGui_ImplDX9_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    ::DestroyWindow(hwnd);
    ::UnregisterClassW(wc.lpszClassName, wc.hInstance);
    if (hAppIcon) ::DestroyIcon(hAppIcon);
    if (hAppIconSm) ::DestroyIcon(hAppIconSm);

    return true;
}

// Helper functions

bool CreateDeviceD3D(HWND hWnd) {
    if ((g_pD3D = Direct3DCreate9(D3D_SDK_VERSION)) == nullptr)
        return false;

    // Create the D3DDevice
    ZeroMemory(&g_d3dpp, sizeof(g_d3dpp));
    g_d3dpp.Windowed = TRUE;
    g_d3dpp.SwapEffect = D3DSWAPEFFECT_DISCARD;
    g_d3dpp.BackBufferFormat = D3DFMT_UNKNOWN; // Need to use an explicit format with alpha if needing per-pixel alpha composition.
    g_d3dpp.EnableAutoDepthStencil = TRUE;
    g_d3dpp.AutoDepthStencilFormat = D3DFMT_D16;
    g_d3dpp.PresentationInterval = D3DPRESENT_INTERVAL_ONE; // Present with vsync
    // g_d3dpp.PresentationInterval = D3DPRESENT_INTERVAL_IMMEDIATE;   // Present without vsync, maximum unthrottled framerate
    if (g_pD3D->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hWnd, D3DCREATE_HARDWARE_VERTEXPROCESSING, &g_d3dpp, &g_pd3dDevice) < 0) {
        if (g_pD3D->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, hWnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &g_d3dpp, &g_pd3dDevice) < 0)
            return false;
    }

    return true;
}

void CleanupDeviceD3D() {
    if (g_pd3dDevice) { g_pd3dDevice->Release(); g_pd3dDevice = nullptr; }
    if (g_pD3D) { g_pD3D->Release(); g_pD3D = nullptr; }
}

void ResetDevice() {
    ImGui_ImplDX9_InvalidateDeviceObjects();
    HRESULT hr = g_pd3dDevice->Reset(&g_d3dpp);
    if (hr == D3DERR_INVALIDCALL)
        IM_ASSERT(0);
    ImGui_ImplDX9_CreateDeviceObjects();
}

// Forward declare message handler from imgui_impl_win32.cpp
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

// Win32 message handler
// You can read the io.WantCaptureMouse, io.WantCaptureKeyboard flags to tell if dear imgui wants to use your inputs.
// - When io.WantCaptureMouse is true, do not dispatch mouse input data to your main application, or clear/overwrite your copy of the mouse data.
// - When io.WantCaptureKeyboard is true, do not dispatch keyboard input data to your main application, or clear/overwrite your copy of the keyboard data.
// Generally you may always pass all inputs to dear imgui, and hide them from your application based on those two flags.
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg) {
    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED)
            return 0;
        g_ResizeWidth = (UINT)LOWORD(lParam); // Queue resize
        g_ResizeHeight = (UINT)HIWORD(lParam);
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU) // Disable ALT application menu
            return 0;
        break;
    case WM_DESTROY:
        ::PostQuitMessage(0);
        return 0;
    }
    return ::DefWindowProcW(hWnd, msg, wParam, lParam);
}
