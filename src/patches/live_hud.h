#ifndef FLAME_LIVE_HUD_H
#define FLAME_LIVE_HUD_H

#include <Windows.h>
#include <dinput.h>

namespace dk2 {
    struct CWorld;
    struct MyDdSurfaceEx;
    struct GameActionCtx;
}

namespace patch::live_hud {

    // Match start hook: applies Player-Only No Fog of War and/or Interactive Spectator Mode (SP-only!)
    void onMatchStart(dk2::CWorld *world, bool isLoadedSave = false);

    // True when Interactive Spectator Mode is currently active in a live Single Player match
    bool isSpectatorModeActive();

    // Strips world-mutating local-player GameActions in Spectator Mode (100% read-only; camera/pause/menu unaffected!)
    void filterSpectatorActions(dk2::CWorld *world, dk2::GameActionCtx &actions);

    // Hotkeys: F9 toggles FLAME LIVE HUD, F10 cycles focused Keeper & jumps camera in Spectator Mode
    void onKeyboard(DIDEVICEOBJECTDATA *data);
    void window_proc(HWND hWnd, UINT Msg, WPARAM wParam, LPARAM lParam);

    // Render click-through Obsidian & Forged Gold HUD directly onto final offscreen surface (100% client-side)
    void render(dk2::MyDdSurfaceEx *offScreenSurf);

}  // namespace patch::live_hud

#endif  // FLAME_LIVE_HUD_H
