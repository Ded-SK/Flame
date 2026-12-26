#ifndef FLAME_AI_SANDBOX_H
#define FLAME_AI_SANDBOX_H

#include <cstdint>

namespace dk2 {
    struct CFrontEndComponent;
    struct CPlayer;
    struct CThing;
    struct CWorld;
    struct MyComputerPlayer;
    struct Vec3i;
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
     * Dual-Brain A/B Arena host router (0 overhead when legacy-brain-dll == "").
     * Priority: vanilla-player-mask > legacy-player-mask > current Smart AI.
     */
    bool isLegacyBrainLoaded();
    bool isLegacyBrainPlayer(const dk2::CPlayer *player);
    void onLegacyReset();
    void onLegacyMatchStart(dk2::CWorld *world, bool isLoadedSave, const char *savePath = nullptr);
    int tickLegacyBrain(dk2::MyComputerPlayer *cp);
    char tickLegacyRespondToAttack(dk2::MyComputerPlayer *cp, char tendancySpeed);
    void scanLegacyGold(dk2::MyComputerPlayer *cp);
    bool isLegacyRoomBuildDisabled(dk2::MyComputerPlayer *cp, int roomTypeId);
    void noteLegacyRoomPaymentShortfall(dk2::CPlayer *player, int roomTypeId, int x, int y);
    bool resolveLegacyFairHandDrop(dk2::CPlayer *player, dk2::CThing *thing,
                                   const dk2::Vec3i &inPos, dk2::Vec3i &outPos);
    int selectLegacyNextRoom(dk2::MyComputerPlayer *cp);
    int setLegacyAiLevel(dk2::CPlayer *player, int level);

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
