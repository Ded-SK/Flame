#include "smart_ai_internal.h"
#include <filesystem>

namespace patch::smart_ai::detail {

    flame_config::define_flame_option<bool> o_enabled(
        "flame:ai:enabled", flame_config::OG_Config,
        "Enable smart AI overlay\n"
        "Improves threat response, retreat and room selection of computer players\n"
        "Disabled by default, original behavior is preserved\n",
        false
    );
    flame_config::define_flame_option<int> o_profile(
        "flame:ai:profile", flame_config::OG_Config,
        "Smart AI preset: 0 = custom, 1 = economy, 2 = aggressive\n"
        "Preset values are added to the individual options below\n",
        0
    );
    flame_config::define_flame_option<int> o_speed_bonus(
        "flame:ai:speed-bonus", flame_config::OG_Config,
        "Adds N to the AI actions-per-tick counter (tendancySpeed)\n",
        0
    );
    flame_config::define_flame_option<int> o_imp_bonus(
        "flame:ai:imp-bonus", flame_config::OG_Config,
        "Adds N to the AI imp limit (maximumImps)\n",
        0
    );
    flame_config::define_flame_option<int> o_imp_area_divisor(
        "flame:ai:imp-area-divisor", flame_config::OG_Config,
        "Overrides tilesPerImpRatio (dungeonArea / ratio = allowed imps)\n"
        "0 keeps the personality value. Lower value = more imps\n",
        0
    );
    flame_config::define_flame_option<int> o_creature_skill(
        "flame:ai:creature-skill", flame_config::OG_Config,
        "Overrides MCPBF_IACreatureSkillLevel, 1..15\n"
        "0 keeps the personality value\n",
        0
    );
    flame_config::define_flame_option<int> o_keeper_spells(
        "flame:ai:keeper-spells", flame_config::OG_Config,
        "Overrides MCPF2_UseKeeperSpells, 0..7\n"
        "-1 keeps the personality value\n",
        -1
    );
    flame_config::define_flame_option<bool> o_threat_nearest(
        "flame:ai:threat-nearest", flame_config::OG_Config,
        "Send the nearest suitable creature to a threat instead of the first one\n",
        true
    );
    flame_config::define_flame_option<int> o_threat_max_distance(
        "flame:ai:threat-max-distance", flame_config::OG_Config,
        "Do not send creatures farther than N tiles from the threat\n"
        "Falls back to the nearest creature when nobody is close enough\n"
        "0 disables the limit\n",
        0
    );
    flame_config::define_flame_option<int> o_heart_garrison(
        "flame:ai:heart-garrison", flame_config::OG_Config,
        "Keep at least N creatures near the dungeon heart when a threat is far away\n"
        "0 disables the garrison\n",
        0
    );
    flame_config::define_flame_option<int> o_heart_radius(
        "flame:ai:heart-radius", flame_config::OG_Config,
        "Garrison radius around the dungeon heart in tiles\n",
        8
    );
    flame_config::define_flame_option<bool> o_count_only_on_success(
        "flame:ai:count-only-on-success", flame_config::OG_Config,
        "Reduce/restore the threat counter only when the creature was actually moved\n"
        "Prevents the AI from reporting a defense it never performed\n",
        true
    );
    flame_config::define_flame_option<int> o_retreat_radius(
        "flame:ai:retreat-radius", flame_config::OG_Config,
        "Radius in tiles used to collect creatures before retreating to the heart\n",
        5
    );
    flame_config::define_flame_option<int> o_wounded_retreat_threshold(
        "flame:ai:wounded-retreat-threshold", flame_config::OG_Config,
        "Evacuate creatures at or below this health percentage first\n"
        "Inside the group the most wounded creature is chosen, then the highest level\n"
        "0 disables wounded-first evacuation\n",
        0
    );
    flame_config::define_flame_option<int> o_defender_quality_band(
        "flame:ai:defender-quality-band", flame_config::OG_Config,
        "When several defenders are within N tiles of the closest one,\n"
        "prefer the one with the best combat score (health, level, defence, range)\n"
        "0 keeps the strictly nearest-first v1 selection\n",
        0
    );
    flame_config::define_flame_option<bool> o_imp_evacuate_on_threat(
        "flame:ai:imp-evacuate-on-threat", flame_config::OG_Config,
        "Move workers/imps that stand near an active threat or combat zone\n"
        "back to the dungeon heart so they do not die in the crossfire\n",
        false
    );
    flame_config::define_flame_option<int> o_imp_evacuate_radius(
        "flame:ai:imp-evacuate-radius", flame_config::OG_Config,
        "Radius in tiles around a threat or combat zone used to find workers to evacuate\n",
        10
    );
    flame_config::define_flame_option<int> o_imp_evacuate_max_moves(
        "flame:ai:imp-evacuate-max-moves", flame_config::OG_Config,
        "Maximum number of workers evacuated per evacuation attempt\n",
        2
    );
    flame_config::define_flame_option<int> o_imp_evacuate_interval(
        "flame:ai:imp-evacuate-interval-ticks", flame_config::OG_Config,
        "Minimum number of game ticks between imp evacuation attempts\n",
        30
    );
    flame_config::define_flame_option<int> o_imp_evacuate_heart_safe_radius(
        "flame:ai:imp-evacuate-heart-safe-radius", flame_config::OG_Config,
        "Workers already within this many tiles of the dungeon heart are not evacuated\n"
        "0 only skips a worker standing exactly on the heart tile\n",
        3
    );
    flame_config::define_flame_option<int> o_imp_evacuate_heart_danger_radius(
        "flame:ai:imp-evacuate-heart-danger-radius", flame_config::OG_Config,
        "Skip imp evacuation when an active threat or combat zone is this close to the dungeon heart\n"
        "Moving a worker into the heart would not make it safer in that case\n",
        3
    );
    flame_config::define_flame_option<int> o_imp_evacuate_worker_cooldown(
        "flame:ai:imp-evacuate-worker-cooldown-ticks", flame_config::OG_Config,
        "Per-worker cooldown before the same worker may be evacuated again\n"
        "0 disables the per-worker cooldown\n",
        600
    );
    flame_config::define_flame_option<bool> o_counterattack_after_defense(
        "flame:ai:counterattack-after-defense", flame_config::OG_Config,
        "After a successful defense temporarily relax NeverAttack and\n"
        "IAOnlyAttackAttackers so the surviving army strikes back\n",
        false
    );
    flame_config::define_flame_option<int> o_counterattack_window_ticks(
        "flame:ai:counterattack-window-ticks", flame_config::OG_Config,
        "Length of the counterattack aggression window in game ticks\n",
        600
    );
    flame_config::define_flame_option<int> o_counterattack_min_creatures(
        "flame:ai:counterattack-min-creatures", flame_config::OG_Config,
        "Minimum living non-worker creatures required to start a counterattack\n",
        1
    );
    flame_config::define_flame_option<int> o_counterattack_min_army_percent(
        "flame:ai:counterattack-min-army-percent", flame_config::OG_Config,
        "End the counterattack window when the living combat army drops below\n"
        "this percentage of the army size captured at window start\n"
        "0 disables the army-loss guard\n",
        60
    );
    flame_config::define_flame_option<bool> o_idle_army_drill(
        "flame:ai:idle-army-drill", flame_config::OG_Config,
        "When no threat is active and gold is above the keeper threshold,\n"
        "send idle combat creatures to training rooms or the combat pit more often\n",
        false
    );
    flame_config::define_flame_option<int> o_idle_army_drill_interval(
        "flame:ai:idle-army-drill-interval-ticks", flame_config::OG_Config,
        "Minimum number of game ticks between idle army drill attempts\n",
        300
    );
    flame_config::define_flame_option<int> o_idle_army_drill_moves(
        "flame:ai:idle-army-drill-moves", flame_config::OG_Config,
        "Maximum number of idle creatures sent to training per drill attempt\n",
        1
    );
    flame_config::define_flame_option<bool> o_idle_army_drill_require_room(
        "flame:ai:idle-army-drill-require-room", flame_config::OG_Config,
        "Only attempt the idle drill when a Training Room or Combat Pit exists\n"
        "Prevents useless calls when there is nowhere to send the army\n",
        true
    );
    flame_config::define_flame_option<bool> o_smart_target_scoring(
        "flame:ai:smart-target-scoring", flame_config::OG_Config,
        "Weigh health and level together with distance when choosing a defender\n"
        "Critically wounded creatures and weak novices are deprioritized, but\n"
        "the nearest raw candidate is still used as a fallback\n",
        false
    );
    flame_config::define_flame_option<int> o_scoring_health_weight(
        "flame:ai:scoring-health-weight", flame_config::OG_Config,
        "Distance penalty added for every missing health percent in target scoring\n",
        2
    );
    flame_config::define_flame_option<int> o_scoring_critical_health_percent(
        "flame:ai:scoring-critical-health-percent", flame_config::OG_Config,
        "Creatures at or below this health percentage receive the critical penalty\n",
        30
    );
    flame_config::define_flame_option<int> o_scoring_critical_penalty(
        "flame:ai:scoring-critical-penalty", flame_config::OG_Config,
        "Extra distance penalty for critically wounded defenders\n",
        250
    );
    flame_config::define_flame_option<int> o_scoring_novice_penalty(
        "flame:ai:scoring-novice-penalty", flame_config::OG_Config,
        "Extra distance penalty for level 1 defenders\n",
        75
    );
    flame_config::define_flame_option<int> o_scoring_level2_penalty(
        "flame:ai:scoring-level2-penalty", flame_config::OG_Config,
        "Extra distance penalty for level 2 defenders\n",
        25
    );
    flame_config::define_flame_option<bool> o_role_aware_drop(
        "flame:ai:role-aware-drop", flame_config::OG_Config,
        "Drop ranged/magic defenders slightly back or aside from the threat\n"
        "Melee defenders keep the original tile. The offset is only used when\n"
        "the destination passes the original drop-condition check\n",
        false
    );
    flame_config::define_flame_option<bool> o_wounded_evac_to_lair(
        "flame:ai:wounded-evac-to-lair", flame_config::OG_Config,
        "Route low-health creatures that retreat to a free Lair or Temple\n"
        "Falls back to the dungeon heart when no recovery room is available\n",
        false
    );
    flame_config::define_flame_option<int> o_wounded_hp_percent(
        "flame:ai:wounded-hp-percent", flame_config::OG_Config,
        "Health percentage at or below which wounded-evac-to-lair considers\n"
        "a creature wounded. 0 disables the routing\n",
        35
    );
    flame_config::define_flame_option<int> o_wounded_recovery_grace_ticks(
        "flame:ai:wounded-recovery-grace-ticks", flame_config::OG_Config,
        "After a successful low-health evacuation keep the creature out of battle\n"
        "and do not evacuate it again for this many game ticks\n"
        "The defender scanner still commits it as a last resort when no other\n"
        "creature is available. 0 disables new grace recordings\n",
        600
    );
    flame_config::define_flame_option<int> o_reserve_min_creatures(
        "flame:ai:reserve-min-creatures", flame_config::OG_Config,
        "Living combat army threshold for the low-army reserve guard\n"
        "When the living army is at or below this value the AI is more careful\n"
        "with the remaining creatures. 0 disables the guard\n",
        0
    );
    flame_config::define_flame_option<bool> o_reserve_preserve_on_low_army(
        "flame:ai:reserve-preserve-on-low-army", flame_config::OG_Config,
        "Enable the low-army reserve guard: no counterattack window is opened or\n"
        "extended, and combat creatures near the dungeon heart are kept back\n"
        "while the living army is at or below reserve-min-creatures\n"
        "The closest reservist is still committed when no other defender exists\n",
        false
    );
    flame_config::define_flame_option<int> o_no_defender_log_cooldown(
        "flame:ai:no-defender-log-cooldown-ticks", flame_config::OG_Config,
        "Minimum number of game ticks between two no-suitable-defender lines\n"
        "for the same threat tile. Repeated lines are suppressed and counted\n"
        "0 disables the suppression\n",
        300
    );
    flame_config::define_flame_option<bool> o_room_index_fix(
        "flame:ai:room-index-fix", flame_config::OG_Config,
        "Fix the off-by-one roomList index in the upgrade/sell room selection loop\n",
        true
    );
    flame_config::define_flame_option<bool> o_disable_casino(
        "flame:ai:disable-casino", flame_config::OG_Config,
        "Prevent computer players from selecting or building the Casino (room type 15)\n"
        "The AI skips the Casino during room selection and the build entry point\n"
        "rejects it as a safety net. Human players are not affected\n"
        "false preserves the original behavior\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_spells(
        "flame:ai:smart-spells", flame_config::OG_Config,
        "Replace def_503060 combat spell selection with mana/cooldown/target-aware\n"
        "keeper spell casting (Heal, Inferno, Turncoat, Chicken, Tremor, Thunderbolt).\n"
        "Fixes the inverted MCPF2_UseKeeperSpells check in the original binary.\n"
        "Disabled by default, original behavior is preserved\n",
        false
    );
    flame_config::define_flame_option<int> o_spell_cooldown_ticks(
        "flame:ai:spell-cooldown-ticks", flame_config::OG_Config,
        "Minimum game ticks between combat keeper spell casts per AI player\n",
        60
    );
    flame_config::define_flame_option<int> o_spell_min_mana(
        "flame:ai:spell-min-mana", flame_config::OG_Config,
        "Minimum mana kept in reserve after casting a combat keeper spell\n"
        "(except emergency Heal). 0 disables the reserve check\n",
        15000
    );
    flame_config::define_flame_option<int> o_spell_heal_hp_percent(
        "flame:ai:spell-heal-hp-percent", flame_config::OG_Config,
        "Health percentage at or below which fighting allies are prioritized for Heal\n"
        "0 disables smart Heal targeting\n",
        50
    );
    flame_config::define_flame_option<bool> o_spell_allow_turncoat(
        "flame:ai:spell-allow-turncoat", flame_config::OG_Config,
        "Allow AI players with smart-spells to cast Turncoat (spell ID 7)\n"
        "Turncoat has flags 0x00 in KeeperSpells.kwd and is never cast by original AI\n",
        false
    );
    flame_config::define_flame_option<bool> o_living_heroes(
        "flame:ai:living-heroes", flame_config::OG_Config,
        "Skirmish-only Living Good Heroes AI (Garrison Alarm, Hero Counter-Raid, Prison Break, Dwarf Breach).\n"
        "Strictly disabled in Campaign (playMode != 2) and enabled by default in Skirmish.\n",
        true
    );
    flame_config::define_flame_option<bool> o_spell_allow_tremor(
        "flame:ai:spell-allow-tremor", flame_config::OG_Config,
        "Allow AI players with smart-spells to cast Tremor (spell ID 8)\n"
        "Tremor has flags 0x14 in KeeperSpells.kwd and is skipped by original AI\n",
        false
    );
    flame_config::define_flame_option<bool> o_summon_horny(
        "flame:ai:summon-horny", flame_config::OG_Config,
        "Allow AI players to summon the Horned Reaper (spell ID 5) during active\n"
        "threats or combat when researched, affordable, and no Reaper is already owned.\n"
        "Original MyComputerPlayer never casts Summon Horny. Disabled by default\n",
        false
    );
    flame_config::define_flame_option<int> o_summon_horny_min_mana(
        "flame:ai:summon-horny-min-mana", flame_config::OG_Config,
        "Minimum mana required before attempting Summon Horny (base spell cost is 100000)\n",
        105000
    );
    flame_config::define_flame_option<int> o_summon_horny_cooldown_ticks(
        "flame:ai:summon-horny-cooldown-ticks", flame_config::OG_Config,
        "Minimum game ticks between Summon Horny attempts per AI player\n",
        1800
    );
    flame_config::define_flame_option<int> o_summon_horny_min_threat(
        "flame:ai:summon-horny-min-threat", flame_config::OG_Config,
        "Minimum respondToAttack threat level before Summon Horny triggers\n"
        "(active combat can also satisfy threshold 1). 0 allows summoning whenever\n"
        "an active threat or fight is present\n",
        1
    );
    flame_config::define_flame_option<bool> o_prison_torture_pipeline(
        "flame:ai:prison-torture-pipeline", flame_config::OG_Config,
        "Move eligible enemy prisoners from Prison rooms into free Torture Chamber\n"
        "slabs (prioritizing strong prisoners) instead of the original 5% roll.\n"
        "Disabled by default, original behavior is preserved\n",
        false
    );
    flame_config::define_flame_option<int> o_prison_torture_cooldown_ticks(
        "flame:ai:prison-torture-cooldown-ticks", flame_config::OG_Config,
        "Minimum game ticks between Prison -> Torture Chamber transfers per AI player\n",
        120
    );
    flame_config::define_flame_option<bool> o_torture_heal_once(
        "flame:ai:torture-heal-once", flame_config::OG_Config,
        "Cast Heal (spell ID 10) at most once per tortured enemy prisoner inside\n"
        "this AI player's Torture Chamber when mana is above reserve and no combat is active.\n"
        "Disabled by default\n",
        false
    );
    flame_config::define_flame_option<int> o_torture_heal_hp_percent(
        "flame:ai:torture-heal-hp-percent", flame_config::OG_Config,
        "Health percentage at or below which a tortured prisoner becomes eligible for\n"
        "one-time Heal\n",
        35
    );
    flame_config::define_flame_option<int> o_torture_heal_min_mana(
        "flame:ai:torture-heal-min-mana", flame_config::OG_Config,
        "Minimum mana kept in reserve after casting one-time Heal on a tortured prisoner\n",
        25000
    );
    flame_config::define_flame_option<int> o_torture_heal_cooldown_ticks(
        "flame:ai:torture-heal-cooldown-ticks", flame_config::OG_Config,
        "Minimum game ticks between torture-chamber Heal casts per AI player\n",
        120
    );
    flame_config::define_flame_option<bool> o_sell_contested_rooms(
        "flame:ai:sell-contested-rooms", flame_config::OG_Config,
        "Allow AI players to sell captured or distant contested rooms via\n"
        "CPlayer::destroyRoom so they do not waste armies fighting forever over remote tiles.\n"
        "Disabled by default\n",
        false
    );
    flame_config::define_flame_option<bool> o_sell_room_captured_only(
        "flame:ai:sell-room-captured-only", flame_config::OG_Config,
        "Only sell rooms whose ownership was captured from another player\n",
        true
    );
    flame_config::define_flame_option<bool> o_sell_room_require_threat(
        "flame:ai:sell-room-require-threat", flame_config::OG_Config,
        "Only sell candidate rooms that currently have an active threat or recent fight\n",
        true
    );
    flame_config::define_flame_option<int> o_sell_room_min_heart_distance(
        "flame:ai:sell-room-min-heart-distance", flame_config::OG_Config,
        "Minimum tile distance from the AI Dungeon Heart required before a room may be sold\n",
        14
    );
    flame_config::define_flame_option<int> o_sell_room_interval_ticks(
        "flame:ai:sell-room-interval-ticks", flame_config::OG_Config,
        "Minimum game ticks between room sales per AI player\n",
        600
    );
    flame_config::define_flame_option<int> o_sell_room_max_per_match(
        "flame:ai:sell-room-max-per-match", flame_config::OG_Config,
        "Maximum number of rooms an AI player may sell in a single match\n",
        3
    );
    flame_config::define_flame_option<std::string> o_disable_rooms(
        "flame:ai:disable-rooms", flame_config::OG_Config,
        "Comma-separated list of room type IDs (e.g. \"15,13\") that AI players\n"
        "will never select or build (combined with disable-casino)\n"
        "Dungeon Heart (5) and Entrance (3) can never be disabled. Empty disables none\n",
        ""
    );
    flame_config::define_flame_option<bool> o_smart_room_planning(
        "flame:ai:smart-room-planning", flame_config::OG_Config,
        "Enable strategic, gold-aware room priority selection and adaptive room sizing\n"
        "Prevents expensive optional rooms from blocking core economy/training rooms\n"
        "and scales room size with gold reserves and cramped-map failures\n"
        "Disabled by default, original behavior is preserved\n",
        false
    );
    flame_config::define_flame_option<int> o_room_size_small(
        "flame:ai:room-size-small", flame_config::OG_Config,
        "Target slab count for compact rooms (9 = 3x3) when gold is tight or dungeon is cramped\n",
        9
    );
    flame_config::define_flame_option<int> o_room_size_medium(
        "flame:ai:room-size-medium", flame_config::OG_Config,
        "Target slab count for standard rooms (16 = 4x4) at normal gold levels\n",
        16
    );
    flame_config::define_flame_option<int> o_room_size_large(
        "flame:ai:room-size-large", flame_config::OG_Config,
        "Target slab count for large core rooms (25 = 5x5) when gold is rich\n",
        25
    );
    flame_config::define_flame_option<int> o_room_rich_gold(
        "flame:ai:room-rich-gold", flame_config::OG_Config,
        "Gold threshold at or above which core rooms may expand to room-size-large\n",
        20000
    );
    flame_config::define_flame_option<int> o_room_tight_gold(
        "flame:ai:room-tight-gold", flame_config::OG_Config,
        "Gold threshold below which AI restricts new rooms to room-size-small (3x3)\n",
        6000
    );
    flame_config::define_flame_option<bool> o_smart_arena_tactics(
        "flame:ai:smart-arena-tactics", flame_config::OG_Config,
        "Replace vanilla Training/Combat Pit dispatch with role/level/health-aware\n"
        "arena tactics, including role separation and low-HP Heal or Lair evacuation\n"
        "Disabled by default, original behavior is preserved\n",
        false
    );
    flame_config::define_flame_option<int> o_arena_max_level(
        "flame:ai:arena-max-level", flame_config::OG_Config,
        "Maximum creature level sent to Training Room or Combat Pit (creatures at or\n"
        "above this level are left for combat/library/guards)\n",
        8
    );
    flame_config::define_flame_option<bool> o_arena_separate_roles(
        "flame:ai:arena-separate-roles", flame_config::OG_Config,
        "Keep melee and ranged/magic fighters separated inside Combat Pits\n"
        "(and prefer matching/empty Training Rooms when available)\n",
        true
    );
    flame_config::define_flame_option<int> o_arena_low_hp_percent(
        "flame:ai:arena-low-hp-percent", flame_config::OG_Config,
        "Health percentage at or below which creatures in Combat Pit or Training Room\n"
        "are evacuated by hand to a Lair/Temple/Heart if Heal did not fire. 0 disables arena low-HP care\n",
        15
    );
    flame_config::define_flame_option<int> o_arena_care_interval_ticks(
        "flame:ai:arena-care-interval-ticks", flame_config::OG_Config,
        "Minimum game ticks between low-HP arena checks per AI player\n",
        30
    );
    flame_config::define_flame_option<int> o_arena_heal_cooldown_ticks(
        "flame:ai:arena-heal-cooldown-ticks", flame_config::OG_Config,
        "Minimum game ticks between Heal casts triggered for low-HP arena creatures\n",
        120
    );
    flame_config::define_flame_option<bool> o_unconscious_rescue(
        "flame:ai:unconscious-rescue", flame_config::OG_Config,
        "Prioritize dispatching a free healthy Imp onto a valid drop tile near\n"
        "unconscious allied creatures (state 0xD8) so Imps drag them to Lair\n"
        "Disabled by default, original behavior is preserved\n",
        false
    );
    flame_config::define_flame_option<int> o_unconscious_rescue_interval_ticks(
        "flame:ai:unconscious-rescue-interval-ticks", flame_config::OG_Config,
        "Minimum game ticks between unconscious ally rescue scans per AI player\n",
        30
    );
    flame_config::define_flame_option<int> o_unconscious_rescue_max_moves(
        "flame:ai:unconscious-rescue-max-moves", flame_config::OG_Config,
        "Maximum unconscious ally Imp dispatches per rescue scan\n",
        2
    );
    flame_config::define_flame_option<int> o_unconscious_rescue_cooldown_ticks(
        "flame:ai:unconscious-rescue-cooldown-ticks", flame_config::OG_Config,
        "Per-creature cooldown in game ticks between unconscious rescue dispatches\n",
        240
    );
    flame_config::define_flame_option<bool> o_smart_resource_management(
        "flame:ai:smart-resource-management", flame_config::OG_Config,
        "Coordinate mana reserves, peacetime Heal / Create Gold spending on surplus mana,\n"
        "and a minimum gold floor before sending creatures to paid training\n"
        "Disabled by default, original behavior is preserved\n",
        false
    );
    flame_config::define_flame_option<int> o_mana_high_percent(
        "flame:ai:mana-high-percent", flame_config::OG_Config,
        "Percentage of CPlayer::maxMana above which surplus mana is spent in peacetime\n",
        50
    );
    flame_config::define_flame_option<int> o_mana_reserve_percent(
        "flame:ai:mana-reserve-percent", flame_config::OG_Config,
        "Minimum percentage of CPlayer::maxMana kept in reserve after peacetime/arena casts\n",
        10
    );
    flame_config::define_flame_option<int> o_resource_interval_ticks(
        "flame:ai:resource-interval-ticks", flame_config::OG_Config,
        "Minimum game ticks between surplus mana spending checks per AI player\n",
        90
    );
    flame_config::define_flame_option<int> o_peace_heal_hp_percent(
        "flame:ai:peace-heal-hp-percent", flame_config::OG_Config,
        "Health percentage at or below which idle allies are healed with surplus mana\n"
        "during peacetime. 0 disables peacetime Heal\n",
        70
    );
    flame_config::define_flame_option<int> o_create_gold_below_gold(
        "flame:ai:create-gold-below-gold", flame_config::OG_Config,
        "Cast Create Gold (spell ID 13) near the Dungeon Heart using surplus mana\n"
        "when gold drops below this threshold (or < 2x when mana >= 90%). 0 disables it\n",
        12000
    );
    flame_config::define_flame_option<int> o_create_gold_cooldown_ticks(
        "flame:ai:create-gold-cooldown-ticks", flame_config::OG_Config,
        "Minimum game ticks between Create Gold casts per AI player\n",
        240
    );
    flame_config::define_flame_option<int> o_gold_training_min_gold(
        "flame:ai:gold-training-min-gold", flame_config::OG_Config,
        "Minimum gold required before smart-arena-tactics / idle-army-drill sends\n"
        "creatures into training when smart-resource-management is enabled\n",
        3000
    );
    flame_config::define_flame_option<int> o_emergency_imp_min(
        "flame:ai:emergency-imp-min", flame_config::OG_Config,
        "Minimum worker/imp count to maintain via Create Imp (spell ID 4) even\n"
        "during prolonged combat when smart-resource-management is enabled,\n"
        "capped by maximumImps. 0 disables emergency imp replenishment\n",
        6
    );
    flame_config::define_flame_option<int> o_emergency_imp_cooldown_ticks(
        "flame:ai:emergency-imp-cooldown-ticks", flame_config::OG_Config,
        "Minimum game ticks between emergency Create Imp casts per AI player\n",
        180
    );
    flame_config::define_flame_option<int> o_emergency_create_gold_below(
        "flame:ai:emergency-create-gold-below", flame_config::OG_Config,
        "Cast emergency Create Gold (spell ID 13) when gold falls below this\n"
        "threshold without waiting for mana-high-percent (keeps spell-min-mana\n"
        "reserve). 0 disables emergency Create Gold\n",
        1500
    );
    flame_config::define_flame_option<int> o_emergency_create_gold_cooldown_ticks(
        "flame:ai:emergency-create-gold-cooldown-ticks", flame_config::OG_Config,
        "Minimum game ticks between emergency Create Gold casts per AI player\n",
        360
    );
    flame_config::define_flame_option<bool> o_smart_role_micro(
        "flame:ai:smart-role-micro", flame_config::OG_Config,
        "Enable dynamic creature role micromanagement between Library, Temple and Training\n"
        "Disabled by default, original behavior is preserved\n",
        false
    );
    flame_config::define_flame_option<int> o_role_micro_interval_ticks(
        "flame:ai:role-micro-interval-ticks", flame_config::OG_Config,
        "Minimum game ticks between creature role micromanagement checks per AI player\n",
        90
    );
    flame_config::define_flame_option<int> o_role_micro_max_moves(
        "flame:ai:role-micro-max-moves", flame_config::OG_Config,
        "Maximum creatures reassigned per smart-role-micro check (also capped by action budget)\n",
        1
    );
    flame_config::define_flame_option<int> o_role_micro_creature_cooldown_ticks(
        "flame:ai:role-micro-creature-cooldown-ticks", flame_config::OG_Config,
        "Per-creature cooldown in game ticks before smart-role-micro moves it again\n",
        450
    );
    flame_config::define_flame_option<bool> o_temple_mana_micro(
        "flame:ai:temple-mana-micro", flame_config::OG_Config,
        "When smart-role-micro is enabled, send mana-generating creatures to pray in the Temple\n"
        "when mana or net mana regeneration is low\n",
        true
    );
    flame_config::define_flame_option<int> o_temple_mana_below_percent(
        "flame:ai:temple-mana-below-percent", flame_config::OG_Config,
        "Mana percentage threshold below which smart-role-micro staffs the Temple for prayer\n",
        45
    );
    flame_config::define_flame_option<int> o_temple_max_prayers(
        "flame:ai:temple-max-prayers", flame_config::OG_Config,
        "Maximum creatures kept praying in the Temple for mana regeneration\n",
        3
    );
    flame_config::define_flame_option<bool> o_dynamic_imp_control(
        "flame:ai:dynamic-imp-control", flame_config::OG_Config,
        "Enable dynamic Create Imp scaling based on task workload, dungeon area and net mana regen\n"
        "Disabled by default, original behavior is preserved\n",
        false
    );
    flame_config::define_flame_option<int> o_imp_min_net_mana_regen(
        "flame:ai:imp-min-net-mana-regen", flame_config::OG_Config,
        "Minimum projected net mana regen per second required before creating extra Imps above floor\n",
        40
    );
    flame_config::define_flame_option<int> o_imp_idle_cap(
        "flame:ai:imp-idle-cap", flame_config::OG_Config,
        "Maximum Imps maintained when the Imp task queue is completely idle\n",
        8
    );
    flame_config::define_flame_option<int> o_imp_workload_tasks_per_imp(
        "flame:ai:imp-workload-tasks-per-imp", flame_config::OG_Config,
        "Queued dig/claim tasks per additional worker when scaling Imp demand dynamically\n",
        3
    );
    flame_config::define_flame_option<bool> o_mana_tile_focus(
        "flame:ai:mana-tile-focus", flame_config::OG_Config,
        "Enable safe dispatching of idle Imps to claim nearby neutral Mana Vaults when army is ready\n"
        "Disabled by default, original behavior is preserved\n",
        false
    );
    flame_config::define_flame_option<int> o_mana_tile_interval_ticks(
        "flame:ai:mana-tile-interval-ticks", flame_config::OG_Config,
        "Minimum game ticks between neutral Mana Vault scan/dispatch checks per AI player\n",
        240
    );
    flame_config::define_flame_option<int> o_mana_tile_scan_radius(
        "flame:ai:mana-tile-scan-radius", flame_config::OG_Config,
        "Tile radius around the Dungeon Heart scanned for reachable neutral Mana Vaults\n",
        24
    );
    flame_config::define_flame_option<int> o_mana_tile_min_army(
        "flame:ai:mana-tile-min-army", flame_config::OG_Config,
        "Minimum living combat creatures required before sending Imps to claim Mana Vaults\n",
        4
    );
    flame_config::define_flame_option<bool> o_fair_room_payment(
        "flame:ai:fair-room-payment", flame_config::OG_Config,
        "Prevent CPlayer::fun_4C5B40 from granting free room tiles to computer players\n"
        "when gold is below tile cost, with anti-stall wait/dig recovery\n",
        false
    );
    flame_config::define_flame_option<bool> o_fair_hand_drops(
        "flame:ai:fair-hand-drops", flame_config::OG_Config,
        "Validate computer player drops in CPlayer::dropThingFromHand against\n"
        "checkPlayerAllowToDrop with safe fallback tiles so AI cannot teleport past\n"
        "drop restrictions or get creatures stuck in hand\n",
        false
    );
    flame_config::define_flame_option<bool> o_disable_map_ai_level_override(
        "flame:ai:disable-map-ai-level-override", flame_config::OG_Config,
        "Prevent MyComputerPlayer::setAiLevel from overriding the requested AI level\n"
        "via the stock campaign/skirmish map-name table (0x006A30A0)\n",
        false
    );
    flame_config::define_flame_option<bool> o_fair_imprison_toggle(
        "flame:ai:fair-imprison-toggle", flame_config::OG_Config,
        "Replace per-enemy random highPriorityBody bit flipping with a uniform\n"
        "player-level imprison switch driven solely by owned Prison capacity and\n"
        "Dungeon Heart safety\n",
        false
    );
    flame_config::define_flame_option<bool> o_fair_vision_gold(
        "flame:ai:fair-vision-gold", flame_config::OG_Config,
        "Restrict AI gold-deposit discovery (fun_501C10) to fairly visible or\n"
        "remembered tiles, using frontier prospecting and Create Gold when idle\n",
        false
    );
    flame_config::define_flame_option<bool> o_fair_vision_rooms(
        "flame:ai:fair-vision-rooms", flame_config::OG_Config,
        "Prevent fun_4FC690 from tunneling through Fog of War to undiscovered\n"
        "neutral rooms or portals\n",
        false
    );
    flame_config::define_flame_option<bool> o_fair_vision_attacks(
        "flame:ai:fair-vision-attacks", flame_config::OG_Config,
        "Replace fun_4FAEF0 hidden enemy inspection with decayed combat/contact\n"
        "memory and discovered breach/room targets\n",
        false
    );
    flame_config::define_flame_option<bool> o_fair_sight_of_evil(
        "flame:ai:fair-sight-of-evil", flame_config::OG_Config,
        "Replace fun_5003A0 tile-owner peeking with honest frontier Sight of Evil\n"
        "scouting\n",
        false
    );
    flame_config::define_flame_option<bool> o_fair_call_to_arms(
        "flame:ai:fair-call-to-arms", flame_config::OG_Config,
        "Replace fun_4FECE0 / fun_4FEFC0 hidden enemy Heart targeting and full-map\n"
        "enemy counting with fairly discovered targets and visible-unit monitoring\n",
        false
    );
    flame_config::define_flame_option<bool> o_fair_static_map_briefing(
        "flame:ai:fair-static-map-briefing", flame_config::OG_Config,
        "Allow one-time static neutral map preview hints (portals, neutral rooms, mana vaults, gold/gem clusters)\n"
        "matching what a human player sees on the Skirmish map preview before match start.\n"
        "Zero enemy positions, zero live enemy rooms/armies — live fog-of-war (visGrid) remains 100% fair.\n"
        "Enabled by default; set to false for strict blind-map exploration.\n",
        true
    );
    flame_config::define_flame_option<bool> o_smart_scouting(
        "flame:ai:smart-scouting", flame_config::OG_Config,
        "Actively scout portals, Mana Vaults, neutral rooms, gold hints and quiet fronts\n"
        "using honest Sight of Evil and free fast/worker scouts without maphack\n",
        false
    );
    flame_config::define_flame_option<int> o_scouting_interval_ticks(
        "flame:ai:scouting-interval-ticks", flame_config::OG_Config,
        "Minimum game ticks between scouting dispatches per AI player\n",
        240
    );
    flame_config::define_flame_option<int> o_scouting_sight_cooldown_ticks(
        "flame:ai:scouting-sight-cooldown-ticks", flame_config::OG_Config,
        "Minimum game ticks between smart-scouting Sight of Evil casts\n",
        300
    );
    flame_config::define_flame_option<bool> o_smart_chokepoint_defense(
        "flame:ai:smart-chokepoint-defense", flame_config::OG_Config,
        "Detect 1-2 tile chokepoints, place doors and traps within Workshop/Payday\n"
        "budgets, and reinforce doors when they come under attack\n",
        false
    );
    flame_config::define_flame_option<int> o_chokepoint_interval_ticks(
        "flame:ai:chokepoint-interval-ticks", flame_config::OG_Config,
        "Minimum game ticks between chokepoint door/trap placement attempts\n",
        180
    );
    flame_config::define_flame_option<int> o_chokepoint_max_doors(
        "flame:ai:chokepoint-max-doors", flame_config::OG_Config,
        "Maximum owned doors maintained by smart-chokepoint-defense\n",
        6
    );
    flame_config::define_flame_option<int> o_chokepoint_max_traps(
        "flame:ai:chokepoint-max-traps", flame_config::OG_Config,
        "Maximum owned traps maintained by smart-chokepoint-defense\n",
        10
    );
    flame_config::define_flame_option<bool> o_smart_macro_strategy(
        "flame:ai:smart-macro-strategy", flame_config::OG_Config,
        "Enable Payday gold buffering, creature mood/capacity care, and dynamic\n"
        "Opening / Midgame / Lategame / UnderSiege priority switching\n",
        false
    );
    flame_config::define_flame_option<int> o_payday_buffer_multiplier_percent(
        "flame:ai:payday-buffer-multiplier-percent", flame_config::OG_Config,
        "Percentage of total army wage reserved inside payday-protect-window-ticks\n",
        130
    );
    flame_config::define_flame_option<int> o_payday_protect_window_ticks(
        "flame:ai:payday-protect-window-ticks", flame_config::OG_Config,
        "Ticks before Payday during which AI protects its full Payday buffer\n",
        1200
    );
    flame_config::define_flame_option<std::string> o_player_telemetry_log(
        "flame:ai:player-telemetry-log", flame_config::OG_Config,
        "Append human player macro snapshots and key events to this file (empty disables)\n",
        ""
    );
    flame_config::define_flame_option<int> o_player_telemetry_interval_ticks(
        "flame:ai:player-telemetry-interval-ticks", flame_config::OG_Config,
        "Game ticks between periodic human player telemetry snapshots\n",
        300
    );
    flame_config::define_flame_option<bool> o_gold_stall_watchdog(
        "flame:ai:gold-stall-watchdog", flame_config::OG_Config,
        "Clear stalled/unreachable gold-dig tasks and rescan/prospect new gold seams\n"
        "when gold stays low without increasing for gold-stall-ticks\n",
        false
    );
    flame_config::define_flame_option<int> o_gold_stall_ticks(
        "flame:ai:gold-stall-ticks", flame_config::OG_Config,
        "Ticks without gold increase before gold-stall-watchdog clears stuck dig tasks\n",
        300
    );
    flame_config::define_flame_option<int> o_gold_stall_below_gold(
        "flame:ai:gold-stall-below-gold", flame_config::OG_Config,
        "Gold threshold below which gold-stall-watchdog monitors stalled gold income\n",
        1500
    );
    flame_config::define_flame_option<int> o_library_reserve_gold(
        "flame:ai:library-reserve-gold", flame_config::OG_Config,
        "Hold this much gold before training/luxury rooms until first Library is built\n",
        6000
    );
    flame_config::define_flame_option<bool> o_smart_proactive_strategy(
        "flame:ai:smart-proactive-strategy", flame_config::OG_Config,
        "Enable proactive cash/mana reserves, forward recon & chokepoint garrisons,\n"
        "and army PowerWindow / Recovering strike timing\n",
        false
    );
    flame_config::define_flame_option<int> o_proactive_skirmish_mana_reserve(
        "flame:ai:proactive-skirmish-mana-reserve", flame_config::OG_Config,
        "Minimum mana reserve preserved for Heal / combat support before surplus spending\n",
        20000
    );
    flame_config::define_flame_option<int> o_proactive_power_window_min_army(
        "flame:ai:proactive-power-window-min-army", flame_config::OG_Config,
        "Minimum living combat creatures required for a proactive PowerWindow strike\n",
        6
    );
    flame_config::define_flame_option<int> o_proactive_power_window_min_avg_hp(
        "flame:ai:proactive-power-window-min-avg-hp", flame_config::OG_Config,
        "Minimum average army health percent required for a proactive PowerWindow strike\n",
        75
    );
    flame_config::define_flame_option<int> o_proactive_choke_garrison_max(
        "flame:ai:proactive-choke-garrison-max", flame_config::OG_Config,
        "Maximum idle defenders stationed proactively near the top chokepoint during peacetime\n",
        2
    );
    flame_config::define_flame_option<int> o_proactive_recovery_ticks(
        "flame:ai:proactive-recovery-ticks", flame_config::OG_Config,
        "Ticks to stay in Recovering tempo after heavy army losses or low average HP\n",
        600
    );
    flame_config::define_flame_option<bool> o_smart_straggler_punish(
        "flame:ai:smart-straggler-punish", flame_config::OG_Config,
        "Finish isolated/wounded visible enemies near AI territory with target spells\n"
        "and dispatch free imps to drag unconscious (0xD8) stragglers to Prison\n",
        false
    );
    flame_config::define_flame_option<int> o_straggler_punish_interval_ticks(
        "flame:ai:straggler-punish-interval-ticks", flame_config::OG_Config,
        "Minimum ticks between straggler punish scans per AI player\n",
        90
    );
    flame_config::define_flame_option<int> o_straggler_punish_hp_percent(
        "flame:ai:straggler-punish-hp-percent", flame_config::OG_Config,
        "Maximum HP percent to prioritize zapping detached enemy stragglers\n",
        65
    );
    flame_config::define_flame_option<int> o_straggler_punish_max_group(
        "flame:ai:straggler-punish-max-group", flame_config::OG_Config,
        "Maximum visible nearby enemy group size considered a straggler target\n",
        2
    );
    flame_config::define_flame_option<int> o_straggler_punish_mana_reserve(
        "flame:ai:straggler-punish-mana-reserve", flame_config::OG_Config,
        "Minimum mana reserve preserved before casting straggler finisher spells\n",
        20000
    );
    flame_config::define_flame_option<bool> o_straggler_self_preserve(
        "flame:ai:straggler-self-preserve", flame_config::OG_Config,
        "Recall isolated/outnumbered AI creatures and imps wandering off-base\n"
        "before they feed easy kills or prisoners\n",
        false
    );
    flame_config::define_flame_option<int> o_straggler_preserve_interval_ticks(
        "flame:ai:straggler-preserve-interval-ticks", flame_config::OG_Config,
        "Minimum ticks between straggler self-preserve checks per AI player\n",
        60
    );
    flame_config::define_flame_option<int> o_straggler_preserve_max_dist(
        "flame:ai:straggler-preserve-max-dist", flame_config::OG_Config,
        "Distance in tiles from Dungeon Heart beyond which lone creatures are treated as detached\n",
        16
    );
    flame_config::define_flame_option<int> o_straggler_preserve_hp_percent(
        "flame:ai:straggler-preserve-hp-percent", flame_config::OG_Config,
        "HP percent threshold for recalling detached stragglers back to safety\n",
        75
    );
    flame_config::define_flame_option<int> o_straggler_preserve_cooldown_ticks(
        "flame:ai:straggler-preserve-cooldown-ticks", flame_config::OG_Config,
        "Cooldown in ticks between self-preserve recalls per creature\n",
        300
    );
    flame_config::define_flame_option<bool> o_smart_loose_gold_pickup(
        "flame:ai:smart-loose-gold-pickup", flame_config::OG_Config,
        "Move loose visible gold piles on/near AI territory into Treasury or Heart\n"
        "via legal hand transfer or idle imp dispatch\n",
        false
    );
    flame_config::define_flame_option<int> o_loose_gold_interval_ticks(
        "flame:ai:loose-gold-interval-ticks", flame_config::OG_Config,
        "Minimum ticks between loose gold pickup scans per AI player\n",
        120
    );
    flame_config::define_flame_option<int> o_loose_gold_min_amount(
        "flame:ai:loose-gold-min-amount", flame_config::OG_Config,
        "Minimum gold amount in a loose pile before AI picks it up or sends an imp\n",
        100
    );
    flame_config::define_flame_option<int> o_loose_gold_max_moves(
        "flame:ai:loose-gold-max-moves", flame_config::OG_Config,
        "Maximum loose gold piles handled per pickup cycle\n",
        2
    );
    flame_config::define_flame_option<bool> o_smart_contextual_strategy(
        "flame:ai:smart-contextual-strategy", flame_config::OG_Config,
        "Use multi-factor contextual strategy for room priorities, first Library\n"
        "protection (including handlePlayerMessages), and controlled seed variance\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_room_geometry_fix(
        "flame:ai:smart-room-geometry-fix", flame_config::OG_Config,
        "Prevent, detect and repair crooked/undersized (1xN/2xN) 3x3-core rooms\n"
        "via adjacent build expansion, dirt digging or safe sale of useless strips\n",
        false
    );
    flame_config::define_flame_option<int> o_room_geometry_interval_ticks(
        "flame:ai:room-geometry-interval-ticks", flame_config::OG_Config,
        "Minimum ticks between room geometry checks per AI player\n",
        240
    );
    flame_config::define_flame_option<bool> o_prevent_friendly_slap(
        "flame:ai:prevent-friendly-slap", flame_config::OG_Config,
        "Block MyComputerPlayer::fun_502F00 (GameAction 0x3E) so AI does not\n"
        "slap its own creatures\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_mana_arbitrage(
        "flame:ai:smart-mana-arbitrage", flame_config::OG_Config,
        "Audit stalled imp tasks, arbitrate mana reserves across spells/imps/Horny,\n"
        "and allow smooth exit from Building/cashTight into mid-game tech rooms\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_anti_stagnation(
        "flame:ai:smart-anti-stagnation", flame_config::OG_Config,
        "Skip unsafe/hotpoint/non-functional rooms for non-combat dispatch and\n"
        "rotate focus when training or scouting streaks block higher-need tasks\n",
        false
    );
    flame_config::define_flame_option<bool> o_post_skirmish_recovery(
        "flame:ai:post-skirmish-recovery", flame_config::OG_Config,
        "Prioritize unconscious ally rescue, healing and loose gold pickup in a\n"
        "short recovery window after skirmishes while pausing low-priority scouting\n",
        false
    );
    flame_config::define_flame_option<int> o_post_skirmish_window_ticks(
        "flame:ai:post-skirmish-window-ticks", flame_config::OG_Config,
        "Duration in game ticks of the post-skirmish recovery priority window\n",
        300
    );
    flame_config::define_flame_option<bool> o_fair_combat_adaptation(
        "flame:ai:fair-combat-adaptation", flame_config::OG_Config,
        "Adapt Heart/chokepoint garrison and mana reserve strictly from honestly\n"
        "observed attacks, losses and visible enemy contact power (zero maphack)\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_situation_model(
        "flame:ai:smart-situation-model", flame_config::OG_Config,
        "Compute unified honest SituationAssessment indices (economy, base, combat,\n"
        "Payday risk) once per tick and classify macro phase from real progress\n",
        false
    );
    flame_config::define_flame_option<bool> o_ai_telemetry_snapshots(
        "flame:ai:ai-telemetry-snapshots", flame_config::OG_Config,
        "Emit periodic AI_SNAPSHOT and structured DECISION entries to smart_ai.log\n"
        "in a schema symmetric with player_telemetry.log\n",
        false
    );
    flame_config::define_flame_option<int> o_ai_telemetry_interval_ticks(
        "flame:ai:ai-telemetry-interval-ticks", flame_config::OG_Config,
        "Game ticks between periodic AI_SNAPSHOT entries per AI player\n",
        300
    );
    flame_config::define_flame_option<bool> o_smart_doctrine_planner(
        "flame:ai:smart-doctrine-planner", flame_config::OG_Config,
        "Enable dynamic AI strategic doctrine planner (ArcaneResearch/FortifiedEngineer/"
        "EarlyPressure/EconomyBoom/BalancedTempo) with hysteresis, adaptive room scoring/"
        "sizing, Workshop staffing and late-game mana/gold utilization\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_tick_budget(
        "flame:ai:smart-tick-budget", flame_config::OG_Config,
        "Coordinate tendancySpeed action budget between smart AI modules and vanilla "
        "MyComputerPlayer RNG routines so micro never starves macro room/attack logic\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_operational_planner(
        "flame:ai:smart-operational-planner", flame_config::OG_Config,
        "Enable operational attack/CTA/recon planner (PressAdvantage/ContainChokes/"
        "FlankProbe/RegroupRecover/EmergencyDefense), unlock fair attack readiness, "
        "early CTA cancel on threat/losses/no-contact, and map-scaled scan radii\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_tactical_patterns(
        "flame:ai:smart-tactical-patterns", flame_config::OG_Config,
        "Enable multi-variant tactical patterns (ChokeControl/ActivePressure/FlankRecon/"
        "RegroupRecover/ResourcePush) with deterministic per-player style biases and hysteresis\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_spell_value(
        "flame:ai:smart-spell-value", flame_config::OG_Config,
        "Enable context-value scoring for keeper spells (cluster vs friendly-fire, anti-overkill, "
        "Payday/mana opportunity cost for CreateGold/SightOfEvil/StragglerPunish)\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_topology_fortify(
        "flame:ai:smart-topology-fortify", flame_config::OG_Config,
        "Classify chokepoint topology roles (MainHeartApproach/CriticalRoomGuard/"
        "NarrowBottleneck/FlankPath), select role-matched doors/traps, respect Workshop "
        "queue discipline and react to triggered/disarmed traps\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_context_logging(
        "flame:ai:smart-context-logging", flame_config::OG_Config,
        "Per-domain DECISION throttling, context-change markers (THREAT_SPIKE/PAYDAY_RISK/"
        "GOLD_COLLAPSE/FOCUS_SHIFT), and enriched pattern/style/trap/door telemetry\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_outcome_reflection(
        "flame:ai:smart-outcome-reflection", flame_config::OG_Config,
        "Self-audit AI decisions over 300-tick rolling windows (gold/area/research/craft/trades/"
        "spells/builds/fortify) and dynamically adjust pattern, spell floor, and dig trajectory on stall\n",
        false
    );
    flame_config::define_flame_option<bool> o_fair_opponent_profiling(
        "flame:ai:fair-opponent-profiling", flame_config::OG_Config,
        "Classify opponent style strictly from fair-vision observations (visible army/rooms/"
        "doors/traps and attack vectors) and apply non-cheating countermeasures\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_dig_logistics(
        "flame:ai:smart-dig-logistics", flame_config::OG_Config,
        "Risk-aware 0-1 BFS corridor digging, rich Gold/ManaVault/NeutralRoom POI valuation, "
        "stall-triggered trajectory switch, and boosted gold pickup in tight cash windows\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_siege_defense(
        "flame:ai:smart-siege-defense", flame_config::OG_Config,
        "Detect room/Heart siege damage even with fight=0 and reserve combat spell / "
        "SummonHorny / fortify / resource budget against event-task starvation\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_endgame_economy(
        "flame:ai:smart-endgame-economy", flame_config::OG_Config,
        "Keep Library research & Workshop manufacturing staffed, unblock alternative "
        "TortureRoom/Temple sizing, reinforce overworked Imps and clear stalled dig/gold tasks\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_arena_first_economy(
        "flame:ai:smart-arena-first-economy", flame_config::OG_Config,
        "Prefer free Combat Pit training (including Warlocks/Mistresses and ranged/magic units) "
        "earlier, bypass Payday/cash holds for Combat Pit, defer Temple until 4x4/5x5 after core "
        "rooms, and maintain Workshop staffing & proactive Arena Heal\n",
        false
    );
    flame_config::define_flame_option<bool> o_arena_forbid_skeletons(
        "flame:ai:arena-forbid-skeletons", flame_config::OG_Config,
        "Forbid sending Skeletons into Combat Pit so they only train in Training Room\n",
        false
    );
    flame_config::define_flame_option<bool> o_arena_warlock_research_synergy(
        "flame:ai:arena-warlock-research-synergy", flame_config::OG_Config,
        "Fast-track Warlocks through Combat Pit to speed up Library research while keeping "
        "high-level Warlocks focused on pending Library research\n",
        false
    );
    flame_config::define_flame_option<bool> o_imp_mana_discipline(
        "flame:ai:imp-mana-discipline", flame_config::OG_Config,
        "Limit repeated Create Imp spawns under enemy fire or recent imp losses and preserve mana "
        "for combat Heal, Thunderbolt and Summon Horny\n",
        false
    );
    flame_config::define_flame_option<int> o_imp_discipline_min_mana_percent(
        "flame:ai:imp-discipline-min-mana-percent", flame_config::OG_Config,
        "Minimum mana percentage required to summon extra Imps above emergency floor when "
        "imp-mana-discipline is active\n",
        30
    );
    flame_config::define_flame_option<bool> o_smart_payday_room_budget(
        "flame:ai:smart-payday-room-budget", flame_config::OG_Config,
        "Protect a Payday and creature upkeep cushion during adaptive room sizing and room "
        "selection, and expand Lair capacity proactively as army grows\n",
        false
    );
    flame_config::define_flame_option<bool> o_strict_fog_deep_exploration(
        "flame:ai:strict-fog-deep-exploration", flame_config::OG_Config,
        "Expand strict-fog scouting and gold-stall prospecting across progressive map rings "
        "and unexplored frontier sectors without maphack\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_dig_queue_cleanup(
        "flame:ai:smart-dig-queue-cleanup", flame_config::OG_Config,
        "Monitor real territory/mining progress (not Create Gold) and prune stale/unreachable "
        "ordinary dig tasks from taskList[1] while preserving active imp work\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_arena_rotation(
        "flame:ai:smart-arena-rotation", flame_config::OG_Config,
        "Rotate solo high-level CombatPit veterans out when novices wait to pair up, and "
        "enforce hybrid >80% entry / <=25% Heal-or-Lair exit with pit-size awareness\n",
        false
    );
    flame_config::define_flame_option<int> o_create_gold_min_mana_percent(
        "flame:ai:create-gold-min-mana-percent", flame_config::OG_Config,
        "Minimum post-cast mana percentage required to cast Create Gold when army wages "
        "are high, preserving mana for Imps, combat spells and Summon Horny. 0 disables\n",
        0
    );
    flame_config::define_flame_option<bool> o_unconscious_rescue_in_combat(
        "flame:ai:unconscious-rescue-in-combat", flame_config::OG_Config,
        "Allow risk-assessed Imp rescue of unconscious (0xD8) allies during combat windows "
        "only when imp count is healthy, recent losses are low and no enemy crowd guards them\n",
        false
    );
    flame_config::define_flame_option<bool> o_mana_expansion_focus(
        "flame:ai:mana-expansion-focus", flame_config::OG_Config,
        "Encourage steady contiguous tile claiming/digging toward the 500 mana/s regen cap "
        "when net mana regeneration is still below maxManaGainPerSecond\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_heal_lightning_synergy(
        "flame:ai:smart-heal-lightning-synergy", flame_config::OG_Config,
        "Prioritize Heal on combat units (never Imps) with <25% HP Lair fallback, and use "
        "Thunderbolt purposefully to finish weak foes or weaken on-territory targets for Prison capture\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_trap_chains(
        "flame:ai:smart-trap-chains", flame_config::OG_Config,
        "Build preventive multi-trap chains in series along chokepoints and dedicate a "
        "fortification/trap ring around the Dungeon Heart while respecting gold/mana budgets\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_tactical_drop(
        "flame:ai:smart-tactical-drop", flame_config::OG_Config,
        "Avoid dropping defenders directly onto enemy-occupied tiles (get-up stun damage) "
        "and prefer safe approach, corridor-blocking or pincer flank tiles around fights\n",
        false
    );
    flame_config::define_flame_option<bool> o_match_analytics_summary(
        "flame:ai:match-analytics-summary", flame_config::OG_Config,
        "Emit periodic honest MATCH_ANALYTICS summaries diagnosing AI bottlenecks "
        "(avgLv lag, mana-cap gap, dig stalls, Create Gold burn, hand holds, fortification)\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_roster_culling(
        "flame:ai:smart-roster-culling", flame_config::OG_Config,
        "In peacetime at Portal cap with core tech rooms built, legally dismiss weak lvl 1-2 "
        "early fillers (Firefly/Goblin/excess Troll) into own Entrance to attract stronger units\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_breach_detection(
        "flame:ai:smart-breach-detection", flame_config::OG_Config,
        "Detect wide 3-4 tile perimeter breaches in addition to 1-2 tile corridors, scale "
        "preventive trap capacity for multi-approach bases and prioritize breach defense\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_wave_defense(
        "flame:ai:smart-wave-defense", flame_config::OG_Config,
        "Snap external/wall threat drops to nearest safe own border tile, rally defenders "
        "against large enemy groups instead of trickle-feeding, and separate siege spell vs care budgets\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_timing_pressure(
        "flame:ai:smart-timing-pressure", flame_config::OG_Config,
        "Launch calculated mid/late timing pressure when AI has strong avgLv/mana against "
        "unfortified opponents and boost honest mid/late SightOfEvil scouting\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_elite_pullout(
        "flame:ai:smart-elite-pullout", flame_config::OG_Config,
        "Pull trained veteran combat units (lvl >= 4) out of combat to Lair at <= 32% HP "
        "when Heal is unavailable (except during direct Dungeon Heart siege)\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_prison_torture_priority(
        "flame:ai:smart-prison-torture-priority", flame_config::OG_Config,
        "Prioritize building the Prison -> TortureRoom conversion pipeline in midgame and "
        "prevent TortureRoom from blocking Prison before Prison exists\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_library_growth(
        "flame:ai:smart-library-growth", flame_config::OG_Config,
        "Expand Library up to 20-25 slabs while research is pending and return idle "
        "Warlocks to Library faster when active researchers drop to 0\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_burst_wave_drop(
        "flame:ai:smart-burst-wave-drop", flame_config::OG_Config,
        "Deploy a coordinated 4-unit tactical burst formation (melee screen + ranged/magic "
        "backline) against major enemy pushes (>= 3 visible enemies or Heart threat)\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_offensive_closer(
        "flame:ai:smart-offensive-closer", flame_config::OG_Config,
        "Dig fair flanking approaches toward discovered enemy bases, rally fighters onto "
        "the frontier when placing offensive CallToArms and synchronize Summon Horny pushes\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_tactical_doors(
        "flame:ai:smart-tactical-doors", flame_config::OG_Config,
        "Lock contested/secondary doors via CDoor::sub_4A6800 to delay flanks and stop "
        "stragglers wandering out, unlock on safe/counterattack windows, and protect early Workshop\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_graveyard_vampires(
        "flame:ai:smart-graveyard-vampires", flame_config::OG_Config,
        "Prioritize Graveyard in mid/late combat matches and dispatch free idle Imps to "
        "fair-visible corpses (CDeadBody) on/near AI territory to raise Vampires\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_opening_imp_ramp(
        "flame:ai:smart-opening-imp-ramp", flame_config::OG_Config,
        "Relax CreateImp mana discipline during peaceful contact-free Opening so AI ramps "
        "rapidly to 10-12 Imps instead of hoarding 30% idle mana\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_imp_danger_untag(
        "flame:ai:smart-imp-danger-untag", flame_config::OG_Config,
        "Record dig danger zones when Imps are evacuated from hot fronts, immediately untag "
        "nearby dig tasks (actionKind=41) and steer new dig paths to safe rear gold veins\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_workshop_budget_guard(
        "flame:ai:smart-workshop-budget-guard", flame_config::OG_Config,
        "Pause non-critical room expansions (Treasury/Library/excess Lair) until the first "
        "Workshop 3x3 is built, and accelerate Library researcher recovery in combat lulls\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_early_roster_sculpt(
        "flame:ai:smart-early-roster-sculpt", flame_config::OG_Config,
        "Start Portal dismissal of weak Goblin/Firefly fillers earlier (army>=10, cd=240t) "
        "and keep Goblins/Fireflies out of CombatPit when elite fighters are available\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_forward_treasury(
        "flame:ai:smart-forward-treasury", flame_config::OG_Config,
        "Defer first Treasury until gold>=10500 (faster Library+CombatPit opening) and build "
        "compact 2x2 forward Treasury depots beside safe fair-visible distant gold veins\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_heal_first_economy(
        "flame:ai:smart-heal-first-economy", flame_config::OG_Config,
        "Reserve combat mana for Heal over low-value Thunderbolt pokes and boost AoE "
        "Inferno/Tremor priority against dense enemy caster stacks\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_arena_mastery(
        "flame:ai:smart-arena-mastery", flame_config::OG_Config,
        "Build larger CombatPit (16->25 slabs), allow safe same-tier sparring when a pit "
        "would sit idle under role-separation, and train elite fighters up to lvl 7\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_rolling_cta(
        "flame:ai:smart-rolling-cta", flame_config::OG_Config,
        "Advance offensive CallToArms deeper toward discovered enemy targets instead of "
        "canceling on area-cleared while the army is healthy and ready to press\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_prisoner_haul(
        "flame:ai:smart-prisoner-haul", flame_config::OG_Config,
        "Stabilize Imprison toggle hysteresis and dispatch free idle Imps to haul fair-visible "
        "unconscious enemies (state 0xD8) into Prison for TortureRoom conversions\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_choke_caster_doctrine(
        "flame:ai:smart-choke-caster-doctrine", flame_config::OG_Config,
        "Adapt Portal culling toward ranged/magic firepower on choke-heavy maps or against "
        "observed mage-heavy opponents while preserving Workshop crafters\n",
        false
    );
    flame_config::define_flame_option<bool> o_smart_bridge_builder(
        "flame:ai:smart-bridge-builder", flame_config::OG_Config,
        "Proactively plan and build fair WoodenBridge/StoneBridge spans across explored Water "
        "and Lava barriers (StoneBridge only on Lava) toward gold, Mana Vaults, flanks and enemies\n",
        false
    );
    flame_config::define_flame_option<bool> o_enable_doors(
        "flame:ai:enable-doors", flame_config::OG_Config,
        "Allow Smart AI to manufacture and place doors/barricades (false = no doors/barricades)\n",
        false
    );
    flame_config::define_flame_option<bool> o_enable_traps(
        "flame:ai:enable-traps", flame_config::OG_Config,
        "Allow Smart AI to manufacture and place chokepoint traps (false = save gold/crafters for doors & Bile Demons)\n",
        false
    );
    flame_config::define_flame_option<bool> o_multiplayer(
        "flame:ai:multiplayer", flame_config::OG_Config,
        "Allow the smart AI overlay in multiplayer games\n"
        "May change the AI behavior in a way other clients do not expect\n",
        false
    );
    flame_config::define_flame_option<int> o_peace_truce_ticks(
        "flame:ai:peace-truce-ticks", flame_config::OG_Config,
        "Optional macro-observation truce: Keepers avoid digging/attacking into hostile Keepers for N ticks (18000 = 15 min, 0 = off)\n",
        0
    );
    flame_config::define_flame_option<std::string> o_log_file(
        "flame:ai:log-file", flame_config::OG_Config,
        "Append smart AI decisions to this file (relative to the game directory)\n"
        "Empty disables file logging\n",
        ""
    );
    flame_config::define_flame_option<bool> o_match_logs(
        "flame:ai:match-logs", flame_config::OG_Config,
        "Save a separate Smart AI log file for every match into flame/logs/ (continues the same match file across saves & reloads)\n",
        true
    );


    namespace {
        FILE *g_aiLogFp = nullptr;
        std::wstring g_aiLogPathW;
        std::wstring g_activeMatchLogPathW;
        bool g_aiLogAtExitRegistered = false;
        uint32_t g_aiLogLinesSinceFlush = 0;

        std::filesystem::path resolveMatchLogsDirFs() {
            namespace fs = std::filesystem;
            wchar_t exeBuf[MAX_PATH * 4]{};
            DWORD len = GetModuleFileNameW(nullptr, exeBuf, (DWORD) (sizeof(exeBuf) / sizeof(exeBuf[0])));
            std::error_code ec;
            if (len > 0 && len < (DWORD) (sizeof(exeBuf) / sizeof(exeBuf[0]))) {
                return fs::path(exeBuf).parent_path() / L"flame" / L"logs";
            }
            return fs::current_path(ec) / L"flame" / L"logs";
        }

        std::filesystem::path getMatchSaveIndexFs() {
            return resolveMatchLogsDirFs() / L".match_saves.idx";
        }

        void __cdecl closeAiLogFile() {
            if (g_aiLogFp) {
                std::fflush(g_aiLogFp);
                std::fclose(g_aiLogFp);
                g_aiLogFp = nullptr;
            }
            g_aiLogPathW.clear();
            g_aiLogLinesSinceFlush = 0;
        }

        void ensureMatchLogDir() {
            namespace fs = std::filesystem;
            std::error_code ec;
            fs::create_directories(resolveMatchLogsDirFs(), ec);
        }

        bool fileExistsW(const std::filesystem::path &path) {
            if (path.empty()) return false;
            DWORD attr = GetFileAttributesW(path.c_str());
            return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
        }

        std::wstring utf8OrAnsiToWide(const std::string &s) {
            if (s.empty()) return std::wstring();
            int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int) s.size(), nullptr, 0);
            UINT cp = CP_UTF8;
            DWORD flags = MB_ERR_INVALID_CHARS;
            if (n <= 0) {
                cp = CP_ACP;
                flags = 0;
                n = MultiByteToWideChar(cp, flags, s.data(), (int) s.size(), nullptr, 0);
            }
            if (n <= 0) return std::wstring();
            std::wstring out((size_t) n, L'\0');
            MultiByteToWideChar(cp, flags, s.data(), (int) s.size(), out.data(), n);
            return out;
        }

        std::string wideToUtf8(const std::wstring &w) {
            if (w.empty()) return std::string();
            int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int) w.size(), nullptr, 0, nullptr, nullptr);
            if (n <= 0) return std::string();
            std::string out((size_t) n, '\0');
            WideCharToMultiByte(CP_UTF8, 0, w.data(), (int) w.size(), out.data(), n, nullptr, nullptr);
            return out;
        }

        std::string sanitizeFileToken(const std::string &raw, const char *fallback, size_t maxLen = 40) {
            std::string out;
            out.reserve(std::min(raw.size(), maxLen));
            for (unsigned char c : raw) {
                if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
                    || (c >= '0' && c <= '9') || c == '_' || c == '-') {
                    out.push_back((char) c);
                } else if (c == ' ' || c == '.') {
                    if (!out.empty() && out.back() != '_') out.push_back('_');
                }
                if (out.size() >= maxLen) break;
            }
            while (!out.empty() && out.back() == '_') out.pop_back();
            return out.empty() ? std::string(fallback) : out;
        }

        std::string sanitizeMapTag(const std::wstring &mapName) {
            std::string narrow;
            narrow.reserve(mapName.size());
            for (wchar_t wc : mapName) {
                if (wc >= 32 && wc < 127) narrow.push_back((char) wc);
                else narrow.push_back('_');
            }
            return sanitizeFileToken(narrow, "match", 40);
        }

        std::string normalizeSaveKey(const char *savePath) {
            if (!savePath || !savePath[0]) return std::string();
            std::string s(savePath);
            size_t slash = s.find_last_of("\\/");
            if (slash != std::string::npos) s = s.substr(slash + 1);
            // Strip .sav / .nsav extension case-insensitively
            auto stripExt = [&](const char *ext) {
                size_t elen = std::strlen(ext);
                if (s.size() > elen) {
                    bool match = true;
                    for (size_t i = 0; i < elen; ++i) {
                        char a = s[s.size() - elen + i];
                        char b = ext[i];
                        if (a >= 'A' && a <= 'Z') a = (char) (a - 'A' + 'a');
                        if (a != b) { match = false; break; }
                    }
                    if (match) s.resize(s.size() - elen);
                }
            };
            stripExt(".nsav");
            stripExt(".sav");
            std::string key;
            key.reserve(s.size());
            for (unsigned char c : s) {
                if (c >= 'A' && c <= 'Z') c = (unsigned char) (c - 'A' + 'a');
                if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
                    || c == '_' || c == '-' || c == '(' || c == ')' || c == ' ') {
                    key.push_back((char) c);
                }
            }
            return key;
        }

        std::vector<std::pair<std::string, std::string>> readSaveLogIndex() {
            std::vector<std::pair<std::string, std::string>> rows;
            std::filesystem::path idxPath = getMatchSaveIndexFs();
            FILE *fp = _wfopen(idxPath.c_str(), L"r");
            if (!fp) return rows;
            char buf[512];
            while (std::fgets(buf, sizeof(buf), fp)) {
                size_t len = std::strlen(buf);
                while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) buf[--len] = '\0';
                char *eq = std::strchr(buf, '=');
                if (!eq || eq == buf) continue;
                *eq = '\0';
                std::string k(buf);
                std::string v(eq + 1);
                if (!k.empty() && !v.empty()) {
                    rows.emplace_back(std::move(k), std::move(v));
                }
            }
            std::fclose(fp);
            return rows;
        }

        void writeSaveLogIndex(const std::vector<std::pair<std::string, std::string>> &rows) {
            ensureMatchLogDir();
            std::filesystem::path idxPath = getMatchSaveIndexFs();
            FILE *fp = _wfopen(idxPath.c_str(), L"w");
            if (!fp) return;
            // Keep at most the most recent 128 save->log links
            size_t start = (rows.size() > 128u) ? (rows.size() - 128u) : 0u;
            for (size_t i = start; i < rows.size(); ++i) {
                std::fprintf(fp, "%s=%s\n", rows[i].first.c_str(), rows[i].second.c_str());
            }
            std::fclose(fp);
        }

        std::wstring lookupSaveLogW(const std::string &saveKey) {
            if (saveKey.empty()) return std::wstring();
            auto rows = readSaveLogIndex();
            for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
                if (it->first == saveKey) {
                    std::filesystem::path entry = utf8OrAnsiToWide(it->second);
                    if (entry.is_relative()) {
                        // Support both bare filename (new) and legacy "flame\\logs\\..." entries
                        entry = resolveMatchLogsDirFs() / entry.filename();
                    }
                    return entry.wstring();
                }
            }
            return std::wstring();
        }

        void linkSaveToLog(const std::string &saveKey, const std::wstring &logPathW) {
            if (saveKey.empty() || logPathW.empty()) return;
            // Store just the filename so moving/renaming the game folder still preserves save->log links!
            std::string fileNameUtf8 = wideToUtf8(std::filesystem::path(logPathW).filename().wstring());
            if (fileNameUtf8.empty()) return;
            auto rows = readSaveLogIndex();
            rows.erase(std::remove_if(rows.begin(), rows.end(),
                                      [&](const auto &p) { return p.first == saveKey; }),
                       rows.end());
            rows.emplace_back(saveKey, std::move(fileNameUtf8));
            writeSaveLogIndex(rows);
        }

        std::wstring makeUniqueMatchLogPathW(const std::wstring &mapName, const std::string &loadSaveKey) {
            ensureMatchLogDir();
            std::filesystem::path dir = resolveMatchLogsDirFs();
            SYSTEMTIME st{};
            GetLocalTime(&st);
            std::string mapTag = sanitizeMapTag(mapName);
            char baseBuf[256];
            if (!loadSaveKey.empty()) {
                std::string saveTag = sanitizeFileToken(loadSaveKey, "save", 24);
                std::snprintf(baseBuf, sizeof(baseBuf), "%04u-%02u-%02u_%02u-%02u-%02u_%s_load_%s",
                              (unsigned) st.wYear, (unsigned) st.wMonth, (unsigned) st.wDay,
                              (unsigned) st.wHour, (unsigned) st.wMinute, (unsigned) st.wSecond,
                              mapTag.c_str(), saveTag.c_str());
            } else {
                std::snprintf(baseBuf, sizeof(baseBuf), "%04u-%02u-%02u_%02u-%02u-%02u_%s",
                              (unsigned) st.wYear, (unsigned) st.wMonth, (unsigned) st.wDay,
                              (unsigned) st.wHour, (unsigned) st.wMinute, (unsigned) st.wSecond,
                              mapTag.c_str());
            }
            std::filesystem::path candidate = dir / utf8OrAnsiToWide(std::string(baseBuf) + ".log");
            for (int n = 2; fileExistsW(candidate) && n <= 99; ++n) {
                candidate = dir / utf8OrAnsiToWide(std::string(baseBuf) + "_" + std::to_string(n) + ".log");
            }
            return candidate.wstring();
        }

        std::wstring resolveActiveAiLogPathW() {
            // Automated sandbox / tournament runs with explicit log-file keep exact control
            if (patch::ai_sandbox::enabled() && !o_log_file.get().empty()) {
                return utf8OrAnsiToWide(o_log_file.get());
            }
            if (o_match_logs.get()) {
                return g_activeMatchLogPathW;  // empty during main menu -> zero junk menu log
            }
            return utf8OrAnsiToWide(o_log_file.get());
        }
    }  // namespace

    void beginMatchLogFile(const std::wstring &mapName, bool isLoadedSave, const char *savePath) {
        if (!o_match_logs.get()) {
            g_activeMatchLogPathW.clear();
            return;
        }
        if (patch::ai_sandbox::enabled() && !o_log_file.get().empty()) {
            return;
        }
        if (!isLoadedSave && (mapName.empty() || mapName == L"FrontEnd3DLevel")) {
            endMatchLogFile();
            return;
        }
        std::wstring effectiveMap = (mapName.empty() || mapName == L"FrontEnd3DLevel")
                                        ? std::wstring(L"saved_match")
                                        : mapName;
        closeAiLogFile();
        if (isLoadedSave) {
            std::string saveKey = normalizeSaveKey(savePath);
            std::wstring existing = lookupSaveLogW(saveKey);
            if (!existing.empty() && fileExistsW(existing)) {
                g_activeMatchLogPathW = existing;
            } else {
                g_activeMatchLogPathW = makeUniqueMatchLogPathW(effectiveMap, saveKey);
                if (!saveKey.empty()) {
                    linkSaveToLog(saveKey, g_activeMatchLogPathW);
                }
            }
        } else {
            g_activeMatchLogPathW = makeUniqueMatchLogPathW(effectiveMap, std::string());
        }
    }

    void noteMatchLogSaved(const char *savePath, const std::wstring &mapName, uint32_t tick) {
        if (!o_match_logs.get()) return;
        if (patch::ai_sandbox::enabled() && !o_log_file.get().empty()) return;
        std::string saveKey = normalizeSaveKey(savePath);
        if (saveKey.empty()) return;
        if (g_activeMatchLogPathW.empty() && !mapName.empty() && mapName != L"FrontEnd3DLevel") {
            g_activeMatchLogPathW = makeUniqueMatchLogPathW(mapName, std::string());
        }
        if (!g_activeMatchLogPathW.empty()) {
            linkSaveToLog(saveKey, g_activeMatchLogPathW);
            std::string fname = wideToUtf8(std::filesystem::path(g_activeMatchLogPathW).filename().wstring());
            aiLog("[smart_ai] === GAME SAVED: save=%s map=%ls tick=%u log=%s ===",
                  saveKey.c_str(), mapName.c_str(), tick, fname.c_str());
            flushAiLogs();
        }
    }

    void endMatchLogFile() {
        closeAiLogFile();
        g_activeMatchLogPathW.clear();
    }

    void flushAiLogs() {
        if (g_aiLogFp) {
            std::fflush(g_aiLogFp);
            g_aiLogLinesSinceFlush = 0;
        }
    }

    void aiLog(const char *format, ...) {
        char msg[2048];
        va_list args;
        va_start(args, format);
        vsnprintf(msg, sizeof(msg), format, args);
        va_end(args);
        patch::log::dbg("%s", msg);
        std::wstring pathW = resolveActiveAiLogPathW();
        if (pathW.empty()) return;
        // v16.0 Phase 4: Persistent 8KB buffered FILE* replaces 233k CreateFile/CloseHandle syscalls!
        if (!g_aiLogFp || g_aiLogPathW != pathW) {
            closeAiLogFile();
            g_aiLogFp = _wfopen(pathW.c_str(), L"a");
            if (!g_aiLogFp) return;
            std::setvbuf(g_aiLogFp, nullptr, _IOFBF, 8192);
            g_aiLogPathW = pathW;
            if (!g_aiLogAtExitRegistered) {
                g_aiLogAtExitRegistered = true;
                std::atexit(closeAiLogFile);
            }
        }
        std::fputs(msg, g_aiLogFp);
        std::fputc('\n', g_aiLogFp);
        if (++g_aiLogLinesSinceFlush >= 256u) {
            std::fflush(g_aiLogFp);
            g_aiLogLinesSinceFlush = 0;
        }
    }

    uint8_t clampUnsignedByte(int value, int minValue) {
        return (uint8_t) std::clamp(value, minValue, 255);
    }

    bool isNearTile(const dk2::CCreature *creature, uint16_t tileX, uint16_t tileY, int radius) {
        if (!creature) return false;
        int64_t centerX = ((int64_t) tileX << 12) + 2048;
        int64_t centerY = ((int64_t) tileY << 12) + 2048;
        int64_t deltaX = (int64_t) creature->f16_pos.x - centerX;
        int64_t deltaY = (int64_t) creature->f16_pos.y - centerY;
        int64_t distanceSq = ((deltaX * deltaX) >> 24) + ((deltaY * deltaY) >> 24);
        return distanceSq <= (int64_t) radius * radius;
    }

    // v29.0 A5-1 (#3): Real Obj6F2550 Lv 2..10 tables live at +0xE5 (HP) and +0x109 (threat).
    int maxHealthFor(const dk2::CCreature *creature) {
        if (!creature || !creature->creatureData) return 1;
        int base = (int) creature->creatureData->health;
        if (base <= 0) base = 1;
        int lvl = (int) creature->level;
        if (lvl > 1 && dk2::g_pObj6F2550) {
            int64_t scaled = (int64_t) base
                             * readObj6F2550LevelMult(dk2::g_pObj6F2550, 0xE5u, lvl) / 100;
            if (scaled > 0) base = (int) std::min<int64_t>(scaled, INT32_MAX);
        }
        return std::max(1, base);
    }

    int defenceFor(const dk2::CCreature *creature) {
        if (!creature || !creature->creatureData) return 0;
        int base = (int) creature->creatureData->_threatLevel;
        int lvl = (int) creature->level;
        if (lvl > 1 && dk2::g_pObj6F2550) {
            base = (int) (((int64_t) base
                           * readObj6F2550LevelMult(dk2::g_pObj6F2550, 0x109u, lvl)) / 100);
        }
        return std::max(0, base);
    }

    /**
     * Original values are kept per computer player. Every apply() derives
     * the final bytes from these values, so repeated setAiLevel calls and
     * runtime option changes cannot stack the bonuses.
     */
}  // namespace patch::smart_ai::detail

std::wstring patch::smart_ai::getMatchLogsDirW() {
    return detail::resolveMatchLogsDirFs().wstring();
}

void patch::smart_ai::appendExternalAiLogLine(const char *line) {
    if (!line || !line[0]) return;
    detail::aiLog("%s", line);
}

void patch::smart_ai::logExternal(const char *msg) {
    if (!msg || !msg[0]) return;
    if (enabled()) {
        detail::aiLog("%s", msg);
    } else {
        patch::log::dbg("%s", msg);
    }
}

bool patch::smart_ai::isTileFairlyKnownForPlayer(dk2::CPlayer *player, int x, int y) {
    if (!player || !player->pComputerPlayer || player->computerPlayerOn == 0u) return false;
    detail::PlayerTactics *tactics = detail::findTactics(player->pComputerPlayer);
    if (!tactics) return false;
    if (tactics->revealMapSpecialActive) return true;
    if (detail::isTileExplored(*tactics, x, y)) return true;
    for (int i = 0; i < 3; ++i) {
        const auto &slot = tactics->visCache[i];
        if (slot.valid && detail::isGridCellVisible(slot.grid, slot.w, slot.h, x, y)) {
            return true;
        }
    }
    return false;
}

