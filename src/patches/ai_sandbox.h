#ifndef FLAME_AI_SANDBOX_H
#define FLAME_AI_SANDBOX_H

#include <cstdint>

namespace dk2 {
    struct CFrontEndComponent;
    struct CPlayer;
    struct CWorld;
}

namespace patch::ai_sandbox {

    bool enabled();
    bool isHiddenWindow();
    void setHiddenWindow(bool hidden);
    bool skipIntro();
    bool fairPaymentAll();
    int fastForwardTicks();
    int maxMatchTicks();
    int seedOverride();

    void reset();

    /**
     * Triggered when the main menu opens (main_gui.cpp case 12).
     * If sandbox mode is enabled, automatically selects the map via
     * flame:preselected-map, populates AI opponents and launches Skirmish.
     */
    bool onFrontEndMain(dk2::CFrontEndComponent *front);

    /**
     * Called once per simulation tick inside MyGameSession::tick().
     * Initializes player 1 as an AI Keeper on tick 1, applies optional
     * seed override, tracks eliminations, and writes a JSONL match summary
     * + exits cleanly when <= 1 Keeper remains or maxMatchTicks is reached.
     */
    void onWorldTick(dk2::CWorld *world);
    void onSessionStopped(dk2::CWorld *world);

    /**
     * Per-player A/B evaluation helper: returns true while executing a player
     * whose slot bit is present in flame:sandbox:vanilla-player-mask.
     */
    bool isCurrentPlayerForcedVanilla();

    class ScopedPlayerEval {
    public:
        explicit ScopedPlayerEval(const dk2::CPlayer *player);
        ~ScopedPlayerEval();
    private:
        bool prevForcedVanilla_ = false;
    };

}  // namespace patch::ai_sandbox

#endif  // FLAME_AI_SANDBOX_H
