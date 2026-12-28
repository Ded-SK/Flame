//
// Created by DiaLight on 02.12.2026.
//

#ifndef FLAME_PATCH_SMART_AI_H
#define FLAME_PATCH_SMART_AI_H

#include <cstdint>
#include <string>

namespace dk2 {
    struct MyComputerPlayer;
    struct CCreature;
    struct CPlayer;
    struct CThing;
    struct CWorld;
    struct GameAction;
    struct Vec3i;
}

namespace patch::smart_ai {

    struct ThreatScanInfo;

    /**
     * Overlay is active only when flame:ai:enabled is true.
     * Multiplayer games are skipped unless flame:ai:multiplayer is true,
     * and the overlay is always skipped while original_compatible is enabled.
     */
    bool enabled();
    bool multiplayerEnabled();

    /**
     * Active AI check distinguishing real AI / active Computer Assistant
     * from a human-controlled player. Every Keeper allocates pComputerPlayer
     * for the optional Computer Assistant, so computerPlayerOn (!= 0) must
     * be checked alongside pComputerPlayer.
     */
    bool isActiveComputerPlayer(const dk2::CPlayer *player);
    bool isHumanControlledPlayer(const dk2::CPlayer *player);

    /**
     * Forget every tuned player. Called when a new game/map is started so
     * that bonuses cannot be applied twice to a restarted dungeon keeper.
     */
    void reset();
    void emitMatchEndSummary(uint32_t deadPlayerTagMask = 0u);
    void onMatchStart(dk2::CWorld *world, bool isLoadedSave, const char *savePath = nullptr);
    void onSaveGame(dk2::CWorld *world, const char *savePath);
    void onLoadGame(dk2::CWorld *world, const char *savePath);
    std::wstring getMatchLogsDirW();
    void logExternal(const char *msg);
    bool isTileFairlyKnownForPlayer(dk2::CPlayer *player, int x, int y);

    /**
     * Applies one-time tuning to a freshly initialized computer player.
     * Called right after MyComputerPlayer::setAiLevel. Repeated calls for
     * the same player are safe: values are always derived from the original
     * fields captured on the first call for the current map.
     */
    void apply(dk2::MyComputerPlayer *cp);

    bool threatNearest();
    int threatMaxDistance();
    int heartGarrison();
    int heartRadius();
    bool countOnlyOnSuccess();
    int retreatRadius();
    bool roomIndexFix();

    /**
     * When true, a computer player never selects or builds the Casino
     * (room type 15). The room-selection hook skips it and the build entry
     * point rejects it as a safety net. Human players are not affected, and
     * enabled() still gates the whole overlay. false preserves the original
     * behavior.
     */
    bool disableCasino();

    /**
     * True when the given room type is disabled for this computer player and
     * must be skipped during build selection. Gated by enabled() and
     * disableCasino().
     */
    bool isRoomBuildDisabled(dk2::MyComputerPlayer *cp, int roomType);

    /**
     * Throttled debug line for a skipped or rejected disabled room. At most
     * one line per player per 300 game ticks. The counter and the last log
     * tick live in the per-player tactical state, which is dropped when the
     * map changes, so a new map starts with a clean block counter.
     */
    void logRoomBuildBlocked(dk2::MyComputerPlayer *cp, int roomType, const char *stage);

    /**
     * Creatures at or below this health percentage are evacuated first in
     * moveCreaturesBack. 0 disables wounded-first evacuation.
     */
    int woundedRetreatThreshold();

    /**
     * When positive, all defenders within this many tiles of the closest one
     * are compared by combat score instead of taking the strictly closest one.
     * 0 keeps the v1 nearest-first behavior.
     */
    int defenderQualityBand();

    /**
     * v2 tactics. All of them are off by default and are only active while
     * enabled() is true, so original_compatible and (by default) multiplayer
     * games keep the original behavior.
     */
    bool impEvacuateOnThreat();
    int impEvacuateRadius();
    int impEvacuateMaxMoves();
    int impEvacuateInterval();

    /**
     * Workers that are already this close to the dungeon heart are considered
     * safe and are never picked up. 0 only skips a worker standing exactly on
     * the heart tile.
     */
    int impEvacuateHeartSafeRadius();

    /**
     * When an active threat or combat zone is this close to the dungeon heart,
     * imp evacuation is skipped for the current attempt: moving a worker into
     * the heart would not make it safer.
     */
    int impEvacuateHeartDangerRadius();

    /**
     * Per-worker cooldown in game ticks. It prevents the same worker from being
     * picked up again on every evacuation interval, including after a failed
     * drop. 0 disables the per-worker cooldown.
     */
    int impEvacuateWorkerCooldown();

    bool counterattackAfterDefense();
    int counterattackWindowTicks();
    int counterattackMinCreatures();

    /**
     * Optional army-loss guard for the counterattack window. When positive,
     * the window ends as soon as the living combat army drops below this
     * percentage of the army size captured at window start. 0 disables the
     * guard.
     */
    int counterattackMinArmyPercent();

    bool idleArmyDrill();
    int idleArmyDrillInterval();
    int idleArmyDrillMoves();

    /**
     * When true, the idle drill is not attempted unless the player owns at
     * least one Training Room or Combat Pit. This avoids spending AI actions
     * on a routine that cannot send anybody anywhere.
     */
    bool idleArmyDrillRequireRoom();

    /**
     * v2 squad. Every option is off by default and is only active while
     * enabled() is true. The features deliberately keep the original
     * fallback paths: a wounded or weak creature is only deprioritized, never
     * removed from the pool, and every role/recovery offset has a safe
     * fallback to the original tile or the dungeon heart.
     */
    bool smartTargetScoring();
    bool roleAwareDrop();
    bool woundedEvacToLair();
    int woundedHpPercent();

    /**
     * Tuning for targetScoringPenalty(). The defaults reproduce the values
     * that were verified in battle, so changing an option is never required.
     * All values are clamped by their getters.
     */
    int scoringHealthWeight();
    int scoringCriticalHealthPercent();
    int scoringCriticalPenalty();
    int scoringNovicePenalty();
    int scoringLevel2Penalty();

    /**
     * Minimum number of game ticks between two "no suitable defender" lines
     * for the same threat tile. Repeated lines are suppressed and counted;
     * the next emitted line reports how many were hidden. 0 disables
     * suppression.
     */
    int noDefenderLogCooldown();

    /**
     * v2 survival. Every option is off by default and only works while
     * enabled() is true, so the original behavior is preserved.
     *
     * After a successful low-health evacuation the creature is kept out of
     * battle and is not evacuated again for this many game ticks. The state is
     * stored per creature tag in the per-player tactical state, so it is
     * dropped together with the other tactical data when the map changes.
     * 0 disables the recovery grace.
     */
    int woundedRecoveryGraceTicks();

    /**
     * Living combat army threshold for the low-army reserve guard. While the
     * living army is at or below this value the AI is more careful with the
     * remaining creatures. 0 disables the guard.
     */
    int reserveMinCreatures();

    /**
     * Master switch for the low-army reserve guard. When it is false the
     * threshold above has no effect.
     */
    bool reservePreserveOnLowArmy();

    /**
     * True while the creature is inside its post-evacuation recovery grace.
     * Expired records and records left over from a game-tick reset are
     * discarded on access.
     */
    bool isWoundedRecoveryActive(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature);

    /**
     * Battle hold for the wounded recovery grace. Returns true when the
     * creature should stay out of the current threat response. The defender
     * scanner keeps it as a last resort, so a critical threat with no other
     * defender still gets an answer.
     */
    bool shouldHoldWoundedRecovery(dk2::MyComputerPlayer *cp, dk2::CCreature *creature);
    bool shouldSkipRecentlyMicroMoved(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature);
    bool isFreshCombatMicroDropLock(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature, uint32_t lockTicks = 45u);
    bool isSlapDropProtected(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature, int heartHpPct = 100);
    bool isFreshArenaDropLock(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature, uint32_t lockTicks = 45u);
    bool hasHealthyPrimaryMeleeTank(dk2::MyComputerPlayer *cp);
    void noteE14MistressGuard(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature, const char *stage);
    void noteDefenderDropped(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature);
    bool isRecentlyPulledOutWounded(dk2::MyComputerPlayer *cp, dk2::CCreature *creature);
    int getDungeonHeartHpPercent(dk2::MyComputerPlayer *cp);
    bool isVisibleEnemyReaperNearTile(dk2::MyComputerPlayer *cp, int tx, int ty, int radius);
    void noteReaperThreatSuppressed(dk2::MyComputerPlayer *cp, int tx, int ty, int eventSlot);
    void clearSuppressedThreatSlot(dk2::MyComputerPlayer *cp, int eventSlot);
    bool isReaperThreatSuppressed(dk2::MyComputerPlayer *cp, int tx, int ty);

    /**
     * True when the low-army reserve guard is currently active, i.e. the
     * guard is enabled and the living combat army is at or below
     * reserve-min-creatures.
     */
    bool reservePreserveActive(dk2::MyComputerPlayer *cp);

    /**
     * Low-army reserve hold. Returns true when the creature should stay near
     * the dungeon heart while the reserve guard is active. The caller keeps
     * the closest held creature as a last resort, so the last fighter is
     * still committed when nobody else is available.
     */
    bool shouldHoldReserve(dk2::MyComputerPlayer *cp, const dk2::CCreature *candidate,
                           uint16_t threatX, uint16_t threatY);

    /**
     * Emits a throttled summary when the reserve guard actually held one or
     * more creatures back during the last threat scan.
     */
    void logReserveHold(dk2::MyComputerPlayer *cp, const ThreatScanInfo &scan);

    /**
     * Approximate combat role used for the drop offset. The game does not
     * expose a reliable melee/ranged flag, so the first available signal is
     * used: a positive squared attack range, or a spell that was already
     * fired by this creature. Everything else is treated as melee.
     */
    enum class DropRole { Melee, RangedOrMagic };
    DropRole creatureDropRole(const dk2::CCreature *creature);
    const char *dropRoleName(DropRole role);

    /**
     * Distance penalty added to the raw squared distance while
     * smart-target-scoring is enabled. Critically wounded creatures and weak
     * novices get a larger penalty, but the nearest raw candidate is still
     * used as a fallback when nobody else is available.
     */
    int targetScoringPenalty(const dk2::CCreature *creature);
    int targetScoringCost(const dk2::CCreature *creature, int distanceSq);

    struct DropPosition {
        uint16_t x = 0;
        uint16_t y = 0;
        DropRole role = DropRole::Melee;
    };

    /**
     * Fills up to capacity preferred tiles for a ranged/magic defender,
     * ordered back, aside and back+aside from the base (threat) tile.
     * Returns 0 for melee creatures, which keeps the original tile.
     */
    int computeRoleDropPositions(const dk2::CCreature *creature,
                                 uint16_t baseX, uint16_t baseY,
                                 DropPosition *out, int capacity);

    void logRoleDrop(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature,
                     uint16_t baseX, uint16_t baseY,
                     uint16_t dropX, uint16_t dropY,
                     bool adjusted, bool fallback);

    /**
     * True when the creature is a valid low-health evacuation candidate for
     * wounded-evac-to-lair. Recovery rooms already occupied by the creature
     * are handled by moveWoundedToRecovery and are never re-targeted.
     */
    bool shouldEvacuateWounded(dk2::MyComputerPlayer *cp, dk2::CCreature *creature);

    /**
     * True when the creature currently sits inside a Lair or Temple. Used to
     * avoid moving a creature that is already recovering in circles.
     */
    bool creatureIsRecovering(const dk2::CCreature *creature);

    struct WoundedMoveResult {
        bool moved = false;
        bool usedRoom = false;
        bool usedHeart = false;
        bool fallback = false;
        int roomType = 0;
        uint16_t tileX = 0;
        uint16_t tileY = 0;
    };

    /**
     * Moves a wounded creature to a free Lair, then a Temple, and finally to
     * the dungeon heart. The creature is picked up once and the original safe
     * heart tile is used if the room drop fails. Repeated attempts for the
     * same creature are suppressed with a per-player cooldown.
     */
    bool moveWoundedToRecovery(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                               WoundedMoveResult &result);

    /**
     * One live instance per MyComputerPlayer::tick() call.
     *
     * The constructor tracks respondToAttack state, opens/expires the
     * counterattack window and evacuates workers that stand inside an active
     * threat or combat zone. The destructor restores the two aggression bits
     * that were temporarily relaxed, so no persistent state is left behind if
     * the tick returns early or the map changes.
     */
    class TickScope {
    public:
        explicit TickScope(dk2::MyComputerPlayer *cp);
        ~TickScope();
        TickScope(const TickScope &) = delete;
        TickScope &operator=(const TickScope &) = delete;

        /**
         * Runs the optional idle-army training drill with the remaining
         * actions of the current tick. Returns how many actions were used.
         */
        int drillIdleArmy(int budget);

    private:
        dk2::MyComputerPlayer *cp = nullptr;
        bool modifiedFlags = false;
        uint32_t savedFlags2 = 0;
        uint32_t savedBuildFlags = 0;
    };

    /**
     * Rough combat usefulness derived only from already mapped fields:
     * health percentage, level, defence threat level and the current attack
     * range (if the creature has one). Used for debug logs and for the
     * optional quality-band defender selection.
     */
    int creatureHealthPercent(const dk2::CCreature *creature);
    int creatureCombatScore(const dk2::CCreature *creature);

    /**
     * Squared distance from a creature to the center of a threat tile,
     * measured in tiles (1 tile == 1).
     */
    int distanceToThreatSq(const dk2::CCreature *creature, uint16_t threatX, uint16_t threatY);
    bool isAlreadyOnThreatFrontline(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature,
                                    uint16_t threatX, uint16_t threatY, int distanceSq);

    /**
     * True when the candidate belongs to the reserve kept near the dungeon
     * heart. Threats inside heart-radius are never treated as a reserve.
     */
    bool isGarrisonReserve(dk2::MyComputerPlayer *cp, const dk2::CCreature *candidate,
                           uint16_t threatX, uint16_t threatY);

    /**
     * True when the candidate should stay at the dungeon heart because the
     * requested garrison has not been reached yet.
     */
    bool shouldGarrisonSkip(dk2::MyComputerPlayer *cp, const dk2::CCreature *candidate,
                            uint16_t threatX, uint16_t threatY);

    /**
     * Counters collected while scanning candidates for one threat response.
     * They make garrison/distance fallbacks visible in the log file.
     */
    struct ThreatScanInfo {
        int maxDistance = 0;
        int considered = 0;
        int tooFar = 0;
        int garrisonReserved = 0;
        int reserveHeld = 0;
        int recoveryHeld = 0;
        bool reserveGuard = false;
        int qualityBand = 0;
        bool qualityBandUsed = false;
        bool smartScoring = false;
    };

    void logThreatChoice(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature,
                         int distanceSq, const ThreatScanInfo &scan,
                         bool distanceFallback, bool heldFallback, bool recoveryFallback);

    void logNoSuitableDefender(dk2::MyComputerPlayer *cp, uint16_t threatX, uint16_t threatY,
                               const ThreatScanInfo &scan);

    void logRetreatChoice(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature,
                          int radius, bool woundedPriority);

    void logRetreatNone(dk2::MyComputerPlayer *cp, uint16_t threatX, uint16_t threatY,
                        int radius, int inRadius);

    void logDefenderMoved(const dk2::CCreature *creature, bool moved,
                          int threatBefore, int threatAfter);

    void logCreatureRetreated(const dk2::CCreature *creature, bool moved,
                              int threatBefore, int threatAfter, bool woundedPriority);

    void logRoomIndexFix(dk2::MyComputerPlayer *cp, int loopIndex,
                         int fixedRoomType, int originalRoomType);

    /**
     * v3 keeper spells and Horned Reaper summon. All options are off by default
     * and gated by enabled() (so original_compatible and default multiplayer
     * preserve original behavior).
     */
    bool smartSpells();
    int spellCooldownTicks();
    int spellMinMana();
    int spellHealHpPercent();
    bool spellAllowTurncoat();
    bool spellAllowTremor();

    bool summonHorny();
    int summonHornyMinMana();
    int summonHornyCooldownTicks();
    int summonHornyMinThreat();

    /**
     * Replaces the original def_503060 combat spell selection when
     * smart-spells is enabled (def_503060 is still run with MCPF2_UseKeeperSpells=7
     * so MCPF_FightGoingOn and combat Call-to-Arms stay intact).
     * Returns updated tendancySpeedLeft.
     */
    char castSmartCombatSpells(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * v17.0 Pro PvP Combat Unit Micro (100% strict-fog & fair hand rules):
     * 1) Immediate low-HP pull-out to Hatchery/Lair (anti-skeleton / anti-prisoner)
     * 2) Backline ranged/magic kiting away from enemy melee behind friendly tanks
     * 3) Tank sniper-drop onto exposed enemy backline / breach intercept
     * 4) Frontline proxy hand-drop for straggling healthy attackers
     * 5) Fast re-engage for healed veterans (>= 86% HP) sitting in Lair/Hatchery
     */
    char tickProCombatUnitMicro(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * Attempts to summon the Horned Reaper (keeper spell ID 5) using
     * CPlayer::sub_4BB8A0 + CPlayer::fun_4BBD30 during active threats/combat
     * when summon-horny is enabled. Returns updated tendancySpeedLeft.
     */
    char trySummonHorny(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * v4 prisoner pipeline (Prison -> Torture Chamber + one-time Heal).
     * All options are off by default and gated by enabled().
     */
    bool prisonTorturePipeline();
    int prisonTortureCooldownTicks();
    bool tortureHealOnce();
    int tortureHealHpPercent();
    int tortureHealMinMana();
    int tortureHealCooldownTicks();

    char tickPrisonTorturePipeline(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * v4 captured/contested room selling. All options are off by default
     * and gated by enabled().
     */
    bool sellContestedRooms();
    bool sellRoomCapturedOnly();
    bool sellRoomRequireThreat();
    int sellRoomMinHeartDistance();
    int sellRoomIntervalTicks();
    int sellRoomMaxPerMatch();

    char tickSellContestedRooms(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * v5 room-building safety fixes & adaptive room planning
     * (smart-room-planning, disable-rooms). All options are off/safe by
     * default and gated by enabled().
     */
    bool smartRoomPlanning();
    int roomSizeSmall();
    int roomSizeMedium();
    int roomSizeLarge();
    int roomRichGold();
    int roomTightGold();

    /**
     * Clears nextRoomToBuild (including ty | 0x80) immediately after message
     * processing if the target room type is disabled by AI policy.
     */
    void sanitizeNextRoomToBuild(dk2::MyComputerPlayer *cp);

    /**
     * Aborts an active room-building task in Task 1..3 if currentRoomToBuild
     * (masked with 0x7F) is disabled by AI policy, preventing idle blocked=550
     * retry churn. Returns true when a disabled task was cleared.
     */
    bool sanitizeActiveBuildTask(dk2::MyComputerPlayer *cp);

    /**
     * Adaptive strategic + gold-aware room selection called from fun_4F93B0().
     * Returns true when a buildable room was chosen and nextRoomToBuild was
     * set (caller returns 1); returns false to fall through to vanilla
     * research-wait / all-rooms-built handling.
     */
    bool selectSmartNextRoom(dk2::MyComputerPlayer *cp);

    /**
     * Adjusts cp->defaultRoomSize before fun_4FC690() according to current
     * gold, room utility/cost, and consecutive Task 1 placement failures.
     */
    void prepareRoomBuildSize(dk2::MyComputerPlayer *cp);

    /**
     * Tracks Task 1 -> Task 0 failures vs Task 1 -> Task 2/3 placement success
     * so repeated failures in cramped dungeons fall back to compact rooms.
     */
    void noteRoomTaskTransition(dk2::MyComputerPlayer *cp, int prevTask, int newTask);

    /**
     * v5 smart arena/training tactics and unconscious ally rescue.
     * All options are off by default and gated by enabled().
     */
    bool smartArenaTactics();
    int arenaMaxLevel();
    bool arenaSeparateRoles();
    int arenaLowHpPercent();
    int arenaCareIntervalTicks();
    int arenaHealCooldownTicks();

    char dispatchSmartArenaTraining(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickArenaCare(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    bool isPrePaydayTrainingFreeze(dk2::MyComputerPlayer *cp);
    char tickSmartBreachOrchestrator(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickActiveBreachFollowThrough(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickRearBuildDuringDistantCombat(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickRearLibraryDuringDistantCombat(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickPostCtaHandRedistribute(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickPostCtaHeartEmergencyRecall(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    bool getKeeperLiveBrief(uint16_t playerTagId, const char *&outArchetype,
                            const char *&outGambit, const char *&outPhase, const char *&outTempo);

    bool unconsciousRescue();
    int unconsciousRescueIntervalTicks();
    int unconsciousRescueMaxMoves();
    int unconsciousRescueCooldownTicks();

    char tickUnconsciousRescue(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * v5 smart mana & gold resource management (smart-resource-management).
     * All options are off by default and gated by enabled().
     */
    bool smartResourceManagement();
    int manaHighPercent();
    int manaReservePercent();
    int resourceIntervalTicks();
    int peaceHealHpPercent();
    int createGoldBelowGold();
    int createGoldCooldownTicks();
    int goldTrainingMinGold();
    int emergencyImpMin();
    int emergencyImpCooldownTicks();
    int emergencyCreateGoldBelow();
    int emergencyCreateGoldCooldownTicks();

    char tickSmartResourceManagement(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * v6 unified economy, mana, imp and creature-role micromanagement
     * (smart-role-micro, dynamic-imp-control, mana-tile-focus).
     * All master options are off by default and gated by enabled().
     */
    bool smartRoleMicro();
    int roleMicroIntervalTicks();
    int roleMicroMaxMoves();
    int roleMicroCreatureCooldownTicks();
    bool templeManaMicro();
    int templeManaBelowPercent();
    int templeMaxPrayers();

    char tickSmartRoleMicro(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    bool dynamicImpControl();
    int impMinNetManaRegen();
    int impIdleCap();
    int impWorkloadTasksPerImp();

    char tickDynamicImpControl(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    bool manaTileFocus();
    int manaTileIntervalTicks();
    int manaTileScanRadius();
    int manaTileMinArmy();

    char tickManaTileFocus(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * v7 fair-play & anti-maphack options (all off by default and gated by
     * enabled(), so original_compatible and default multiplayer preserve
     * original behavior).
     */
    bool fairRoomPayment();
    bool fairHandDrops();
    bool disableMapAiLevelOverride();
    bool fairImprisonToggle();
    bool fairVisionGold();
    bool fairVisionRooms();
    bool fairVisionAttacks();
    bool fairSightOfEvil();
    bool fairCallToArms();

    /**
     * Logging helper for disable-map-ai-level-override when CPlayer::setAiLevel
     * bypasses DKII.EXE's stock map-name table (0x006A30A0).
     */
    void logMapAiLevelOverrideDisabled(dk2::MyComputerPlayer *cp, int requestedLevel, const char *mapName);

    /**
     * Records & logs a blocked free-tile construction attempt in
     * CPlayer::fun_4C5B40 and arms the Task 3/7 payment wait guard.
     */
    void noteFairRoomPaymentShortfall(dk2::MyComputerPlayer *cp, int roomType, uint32_t cost, uint32_t money);

    /**
     * Anti-stall wait/abort handler called in MyComputerPlayer::tick() for
     * Task 3 and Task 7 when fair-room-payment is enabled. Triggers gold
     * digging when affordable veins/tasks are idle and aborts back to Task 0
     * once the payment wait times out. Returns true if the caller should skip
     * vanilla Task 3/7 execution this tick.
     */
    bool handleFairRoomPaymentWait(dk2::MyComputerPlayer *cp);

    /**
     * Validates an AI hand drop via checkPlayerAllowToDrop and resolves a
     * legal nearby / same-room / creature-position / Dungeon Heart fallback
     * tile when requestedPos is illegal. Returns false only if no legal drop
     * tile exists anywhere.
     */
    bool resolveFairHandDropPos(dk2::CPlayer *player, dk2::CThing *thing,
                                const dk2::Vec3i &requestedPos, dk2::Vec3i &outPos);

    /**
     * Drops any things still lingering in the AI player's hand at the start of
     * a tick so transient drop refusals cannot leave units stuck in hand.
     */
    void releaseStuckHandThings(dk2::MyComputerPlayer *cp);

    /**
     * Honest player-level imprison policy derived solely from AI's own Prison
     * capacity and Dungeon Heart health (zero enemy inspection).
     */
    bool computeFairImprisonWant(dk2::MyComputerPlayer *cp);

    /**
     * Applies uniform player-level imprison state across enemy/visible units
     * and logs policy transitions.
     */
    void tickFairImprisonPolicy(dk2::MyComputerPlayer *cp);

    /**
     * Updates per-player honest visibility & decayed combat-contact memory
     * (bordering tiles, own creatures/imps, and active Sight of Evil reveals).
     */
    void updateFairVisibilityAndMemory(dk2::MyComputerPlayer *cp);

    /**
     * Fair replacement for MyComputerPlayer::fun_501C10: discovers only gold
     * veins on fairly visible or previously remembered tiles, plus frontier
     * prospecting / Create Gold anti-stall fallbacks.
     */
    void scanFairGoldDeposits(dk2::MyComputerPlayer *cp);

    /**
     * Wraps fun_4FC690 when fair-vision-rooms is enabled so the AI does not
     * tunnel to undiscovered neutral rooms/portals under Fog of War.
     */
    void runFairRoomPlanningCall(dk2::MyComputerPlayer *cp);

    /**
     * Fair replacement for MyComputerPlayer::fun_4FAEF0: evaluates only
     * fairly discovered enemies & decayed contact power instead of peeking at
     * hidden enemy Heart positions and full enemy creature lists.
     */
    int planFairAttack(dk2::MyComputerPlayer *cp);

    /**
     * Fair replacement for MyComputerPlayer::fun_5003A0: casts Sight of Evil
     * on unexplored frontiers / quiet enemy contact sectors without peeking at
     * hidden tile ownership.
     */
    char castFairSightOfEvil(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * Fair replacement for MyComputerPlayer::fun_4FECE0 / fun_4FEFC0: places
     * Call to Arms on active threats or fairly discovered enemy rooms/sectors
     * and monitors only own units, fairly visible enemies, and timer.
     */
    char tickFairCallToArmsStart(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    int tickFairCallToArmsMonitor(dk2::MyComputerPlayer *cp);

    /**
     * v8 symmetric fair-play strategy modules: active scouting, chokepoint
     * doors/traps & door-defense, macro Payday/mood/phase strategy, and
     * human player telemetry logging. All options default to false / "" and
     * are gated cleanly.
     */
    bool smartScouting();
    int scoutingIntervalTicks();
    int scoutingSightCooldownTicks();
    char tickSmartScouting(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    bool smartChokepointDefense();
    bool enableDoors();
    bool enableTraps();
    bool isGemMiningPaused(dk2::MyComputerPlayer *cp);
    void callVanillaGoldDigIfAllowed(dk2::MyComputerPlayer *cp);
    int chokepointIntervalTicks();
    int chokepointMaxDoors();
    int chokepointMaxTraps();
    char tickSmartChokepointDefense(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    bool smartMacroStrategy();
    int paydayBufferMultiplierPercent();
    int paydayProtectWindowTicks();

    bool playerTelemetryEnabled();
    int playerTelemetryIntervalTicks();
    void noteHumanGameAction(dk2::CWorld *world, const dk2::GameAction &action);
    void noteHumanRoomAction(dk2::CPlayer *player, int roomType, int x, int y, bool isSell);
    void tickHumanPlayerTelemetry(dk2::CWorld *world);

    /**
     * v8.2 economy & anti-stall fixes: gold-stall watchdog and early Library
     * gold reserve so training/luxury spending never starves spells/CreateGold.
     */
    bool goldStallWatchdog();
    int goldStallTicks();
    int goldStallBelowGold();
    int libraryReserveGold();
    bool shouldHoldGoldForLibrary(dk2::MyComputerPlayer *cp);

    /**
     * v9 proactive strategy layer: preemptive cash/mana reserves, forward recon
     * & chokepoint garrisoning, and PowerWindow / Recovering strike tempo.
     */
    bool smartProactiveStrategy();
    int proactiveSkirmishManaReserve();
    int proactivePowerWindowMinArmy();
    int proactivePowerWindowMinAvgHp();
    int proactiveChokeGarrisonMax();
    int proactiveRecoveryTicks();

    /**
     * v10 straggler punish, self-preserve recall, and loose gold pickup.
     * All switches default to false in code and strictly obey fair visibility
     * and fair-hand-drops.
     */
    bool smartStragglerPunish();
    int stragglerPunishIntervalTicks();
    int stragglerPunishHpPercent();
    int stragglerPunishMaxGroup();
    int stragglerPunishManaReserve();
    char tickStragglerPunish(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    bool stragglerSelfPreserve();
    int stragglerPreserveIntervalTicks();
    int stragglerPreserveMaxDist();
    int stragglerPreserveHpPercent();
    int stragglerPreserveCooldownTicks();
    char tickStragglerSelfPreserve(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    bool smartLooseGoldPickup();
    int looseGoldIntervalTicks();
    int looseGoldMinAmount();
    int looseGoldMaxMoves();
    char tickLooseGoldPickup(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * v11.1 Stage 1: contextual room/Library strategy, crooked room geometry
     * detection & repair, and friendly-slap prevention (fun_502F00 / 0x3E).
     * All switches default to false in code and obey enabled().
     */
    bool smartContextualStrategy();

    bool smartRoomGeometryFix();
    int roomGeometryIntervalTicks();
    char tickRoomGeometryRepair(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickParallelRoomBuilder(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    bool preventFriendlySlap();
    void logFriendlySlapBlocked(dk2::MyComputerPlayer *cp);
    char tickProWorkSlap(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickFrontlineImpClaim(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * v11.2 Stage 2: stale-task audit & unified mana arbitrage, unsafe-room
     * filtering & focus rotation, post-skirmish recovery window, and honest
     * observation-driven combat adaptation. All switches default to false.
     */
    bool smartManaArbitrage();
    bool smartAntiStagnation();
    bool postSkirmishRecovery();
    int postSkirmishWindowTicks();
    bool fairCombatAdaptation();

    /**
     * v12.1 Stage 1: unified honest SituationAssessment model and symmetric
     * structured AI/human telemetry snapshots & decision logs.
     */
    bool smartSituationModel();
    bool aiTelemetrySnapshots();
    int aiTelemetryIntervalTicks();

    // v12.2 Stage 2: Doctrine planner, tick action budget & operational planner
    bool smartDoctrinePlanner();
    bool smartTickBudget();
    bool smartOperationalPlanner();
    bool shouldSuppressVanillaAction(dk2::MyComputerPlayer *cp, int vanillaKind);

    // v12.3: Tactical patterns/style biases, context-value spells, topology fortify & rich context logging
    bool smartTacticalPatterns();
    bool smartSpellValue();
    bool smartTopologyFortify();
    bool smartContextLogging();
    char tickFortificationAlerts(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    // v12.4: Outcome self-reflection, fair opponent profiling, dig logistics & task timeout hook
    bool smartOutcomeReflection();
    bool fairOpponentProfiling();
    bool smartDigLogistics();
    void noteTaskTimeout(dk2::MyComputerPlayer *cp, int prevTask);

    // v12.5: Siege defense (fight=0 room/heart alarm, siege spell/Horny budget) & endgame economy
    bool smartSiegeDefense();
    bool smartEndgameEconomy();
    bool isSiegeCombatAlarmActive(dk2::MyComputerPlayer *cp);

    // v13.1 Stage 1: Arena-first economy, Skeleton protection, Warlock research synergy,
    // CombatPit emergency evacuation & imp mana discipline
    bool smartArenaFirstEconomy();
    bool arenaForbidSkeletons();
    bool arenaWarlockResearchSynergy();
    bool impManaDiscipline();
    int impDisciplineMinManaPercent();
    bool isCreatureInCombatPit(const dk2::CCreature *creature);
    bool isThreatNearHeart(dk2::MyComputerPlayer *cp, uint16_t threatX, uint16_t threatY);

    // v13.2 Stage 1/2: Fair static briefing switch & recearchOrder-aware research check
    bool fairStaticMapBriefing();
    bool hasPendingResearch(dk2::MyComputerPlayer *cp);

    // v13.4: Real-combat filter (excludes CombatPit sparring), Payday room budget & Lair growth,
    // and strict-fog multi-ring deep exploration
    bool hasRealCombat(dk2::MyComputerPlayer *cp);
    bool smartPaydayRoomBudget();
    bool strictFogDeepExploration();

    // v13.5: Dig queue cleanup (taskList[1]), hybrid CombatPit rotation, Create Gold mana discipline,
    // combat-aware unconscious rescue, mana-cap territory expansion, Heal vs Lightning + Prison capture
    // synergy, preventive trap chains + Heart ring, tactical anti-on-enemy drop & pincer positioning,
    // strict hand-hold watchdog and periodic honest match analytics
    bool smartDigQueueCleanup();
    bool smartArenaRotation();
    int createGoldMinManaPercent();
    bool unconsciousRescueInCombat();
    bool manaExpansionFocus();
    bool smartHealLightningSynergy();
    bool smartTrapChains();
    bool smartTacticalDrop();
    bool matchAnalyticsSummary();

    // v13.6: Peacetime Portal roster culling, wide breach detection, wave defense & border snap,
    // calculated mid/late timing pressure & proactive SightOfEvil recon
    bool smartRosterCulling();
    bool smartBreachDetection();
    bool smartWaveDefense();
    bool smartTimingPressure();

    // v13.7: Elite <=32% HP combat pull-out, Prison->TortureRoom priority, Library growth
    // (16-25 slabs), high-mana Imp scaling, interleaved Door/Trap crafting & SightOfEvil rotation
    bool smartElitePullout();
    bool smartPrisonTorturePriority();
    bool smartLibraryGrowth();

    // v14.0 Stage 1: Burst-wave hand drop, offensive closer (flank dig + CTA rally + Horny sync),
    // tactical CDoor lock/unlock (CDoor::sub_4A6800) & Graveyard->Vampire corpse harvesting
    bool smartBurstWaveDrop();
    bool smartOffensiveCloser();
    bool smartTacticalDoors();
    bool smartGraveyardVampires();

    // v14.0 Stage 2: Blind-spot closure (Opening imp ramp, dig danger-zone untag,
    // first-Workshop upgrade budget guard & early Portal roster sculpting)
    bool smartOpeningImpRamp();
    bool smartImpDangerUntag();
    bool smartWorkshopBudgetGuard();
    bool smartEarlyRosterSculpt();

    // v14.0 Stage 3: Grandmaster systems (deferred/forward Treasury, Heal-first mana law,
    // big adaptive CombatPit to lvl 7, rolling offensive CTA, active Prisoner haul &
    // choke-adapted caster composition)
    bool smartForwardTreasury();
    bool smartHealFirstEconomy();
    bool smartArenaMastery();
    bool smartRollingCta();
    bool smartPrisonerHaul();
    bool smartChokeCasterDoctrine();
    bool smartBridgeBuilder();

    /**
     * Builds a compact 2x2 forward Treasury depot right next to a safe, fair-visible
     * distant gold vein (>= 13 tiles from Heart) using native fair room building.
     */
    char tickSmartForwardTreasury(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * Dispatches free idle Imps to fair-visible unconscious enemy creatures (state 0xD8)
     * on/near safe AI territory whenever Prison has free capacity -> feeds TortureRoom conversions.
     */
    char tickSmartPrisonerHaul(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * Honest bridge planner & builder: spans fair-visible Water (Wooden/StoneBridge)
     * and Lava (StoneBridge only) gaps of 1..9 tiles toward gold veins, neutral rooms,
     * enemy territory or unexplored land across liquid barriers.
     */
    char tickSmartBridgeBuilder(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickNeutralAndHeroHarvest(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickSmartSpecialBoxManager(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickSmartSpecialActivation(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickSmartBridgeTrap(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * Evaluates whether moveCreaturesToThreat() should unleash a coordinated
     * 4-unit burst formation against a major visible enemy push (>= 3 enemies
     * or direct Dungeon Heart threat). Returns extra burst slots (0 or 2).
     */
    int computeBurstDefenseBonus(dk2::MyComputerPlayer *cp,
                                 uint16_t threatX, uint16_t threatY,
                                 bool heartUnderAttack);

    /**
     * Offensive closer: digs fair flanking approaches toward honestly discovered
     * enemy bases when AI holds a strong army and coordinates push momentum.
     */
    char tickSmartOffensiveCloser(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * Tactical door control via verified CDoor::sub_4A6800(lockState): locks
     * secondary/contested doors to buy time and stop stragglers wandering into
     * enemy crowds, and unlocks them cleanly when safe or during counterattacks.
     */
    char tickSmartTacticalDoors(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * Graveyard -> Vampire pipeline: dispatches free idle imps to fair-visible
     * corpses (CDeadBody) on/near safe AI territory so imps haul them into
     * Graveyard and raise Vampires beyond the Portal cap.
     */
    char tickSmartGraveyardVampires(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * v15.0 Phase 4 (Utility Action Bus, Safety Contract #6):
     * Evaluates O(1) urgency (0..1000) for all 12 peaceful subsystems using per-tick
     * caches and cooldowns, sorts descending, and executes with fallback while budgetLeft > 0
     * so lower subsystems (Graveyard, Bridges, ForwardTreasury, Closer, Scouting) never starve.
     */
    char dispatchPeacefulUtilityBus(dk2::MyComputerPlayer *cp, char budgetLeft);

    /**
     * Peacetime roster quality sculpting: when at/near Portal creature cap with
     * core tech rooms online, legally dismisses 1 weak early filler (lvl 1-2
     * Firefly/Goblin/excess Troll) into own Entrance so Portal slots refill with
     * stronger creatures and casters.
     */
    char tickSmartRosterCulling(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    /**
     * Finds the nearest legal owned drop tile within maxRadius of an external/wall
     * threat tile so moveCreaturesToThreat() can still deploy defenders when the
     * threat marker sits just outside AI territory.
     */
    bool findNearestSafeOwnDropTile(dk2::MyComputerPlayer *cp,
                                    const dk2::CCreature *creature,
                                    uint16_t threatX, uint16_t threatY,
                                    int maxRadius,
                                    uint16_t &outX, uint16_t &outY);

    /**
     * Computes tactical defender drop tiles for both Melee and Ranged/Magic units:
     * never drops directly on top of a visible enemy-occupied tile (avoiding get-up
     * stun damage), prefers safe approach tiles between enemy and Heart or flanking/
     * pincer tiles in corridors when allies are already engaging from the other side.
     */
    int computeTacticalDropPositions(dk2::MyComputerPlayer *cp,
                                     const dk2::CCreature *creature,
                                     uint16_t baseX, uint16_t baseY,
                                     DropPosition *out, int capacity);

    /**
     * Immediately drops a creature still held in the computer player's hand back onto
     * its original tile or a valid tile near the Dungeon Heart so a failed drop never
     * leaves creatures dangling in the AI hand across ticks.
     */
    void restoreCreatureFromHand(dk2::MyComputerPlayer *cp,
                                 dk2::CCreature *creature,
                                 uint16_t origX, uint16_t origY,
                                 const char *reason);

    /**
     * Thread-safe helper used by Dual-Brain A/B Arena host to append lines emitted
     * by an external LegacyAI guest DLL into the unified match log file.
     */
    void appendExternalAiLogLine(const char *line);
}

#endif //FLAME_PATCH_SMART_AI_H
