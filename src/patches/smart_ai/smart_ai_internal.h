#ifndef FLAME_SMART_AI_INTERNAL_H
#define FLAME_SMART_AI_INTERNAL_H

//
// Created by DiaLight on 02.12.2026.
//

#include "patches/smart_ai.h"
#include "patches/ai_sandbox.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <queue>
#include <string>
#include <utility>
#include <vector>

#include <dk2/GameAction.h>
#include <dk2/MyAnger.h>
#include <dk2/MyComputerPlayer.h>
#include <dk2/MyEnemyBreache.h>
#include <dk2/MyGoldDeposits.h>
#include <dk2/MyRespondToAttack.h>
#include <dk2/Obj6F2550.h>
#include <dk2/PlayerList.h>
#include <dk2/CWorld.h>
#include <dk2/MyRooms.h>
#include <dk2/entities/CCreature.h>
#include <dk2/entities/CDeadBody.h>
#include <dk2/entities/CDoor.h>
#include <dk2/entities/CObject.h>
#include <dk2/entities/CPlayer.h>
#include <dk2/entities/CRoom.h>
#include <dk2/entities/CThing.h>
#include <dk2/entities/CTrap.h>
#include <dk2/entities/data/MyCreatureDataObj.h>
#include <dk2/entities/data/MyDoorDataObj.h>
#include <dk2/entities/data/MyKeeperSpellDataObj.h>
#include <dk2/entities/data/MyObjectDataObj.h>
#include <dk2/entities/data/MyRoomDataObj.h>
#include <dk2/entities/data/MyTerrainDataObj.h>
#include <dk2/entities/data/MyTrapDataObj.h>
#include <dk2/entities/player/MyTask.h>
#include <dk2/entities/player/MyTaskStack.h>
#include <dk2/room_type.h>
#include <dk2/utils/AABBs.h>
#include <dk2/utils/Pos2ub.h>
#include <dk2/utils/Pos2us.h>
#include <dk2/world/map/MyMapElement.h>
#include <dk2/world/nav/MyNavigationSystem.h>
#include <dk2_globals.h>
#include <tools/flame_config.h>

#include <dk2/computer_player_flags.h>
#include "patches/original_compatible.h"
#include "patches/micro_patches.h"
#include "patches/logging.h"

namespace dk2 {
    bool checkPlayerAllowToDrop(CWorld *world, uint16_t playerTagId, CThing *thingInHand, int a4_x, int a5_y);
}


namespace patch::smart_ai::detail {

    // ---- Safe reusable entity iterators (v15.0 Phase 1) ----
    template <typename Fn>
    inline void forEachOwnedCreature(const dk2::CPlayer *player, Fn &&fn) {
        if (!player) return;
        uint16_t cTag = (uint16_t) player->ownedCreature_first;
        for (int guard = 0; guard < 512 && cTag > 0 && cTag < 4096u; ++guard) {
            if (!dk2::sceneObjectsPresent[cTag]) break;
            dk2::CCreature *c = (dk2::CCreature *) dk2::sceneObjects[cTag];
            if (!c) break;
            uint16_t nextTag = c->fC_playerNodeY;
            fn(c);
            if (nextTag == cTag) break;
            cTag = nextTag;
        }
    }

    // v19.8: Range-for safe iterator for all CPlayer::ownedCreature_first traversals
    // (validates tag bounds, sceneObjectsPresent, self-cycle and 512-step guard while preserving break/return).
    struct SafeOwnedCreatureRange {
        const dk2::CPlayer *player = nullptr;
        struct Iter {
            dk2::CCreature *cur = nullptr;
            int guard = 0;
            dk2::CCreature *operator*() const { return cur; }
            bool operator!=(const Iter &o) const { return cur != o.cur; }
            Iter &operator++() {
                if (!cur || ++guard >= 512) {
                    cur = nullptr;
                    return *this;
                }
                uint16_t nextTag = (uint16_t) cur->fC_playerNodeY;
                if (nextTag == 0 || nextTag == cur->f0_tagId
                    || nextTag >= 4096u || !dk2::sceneObjectsPresent[nextTag]) {
                    cur = nullptr;
                } else {
                    cur = (dk2::CCreature *) dk2::sceneObjects[nextTag];
                }
                return *this;
            }
        };
        Iter begin() const {
            if (!player) return {nullptr, 0};
            uint16_t tag = (uint16_t) player->ownedCreature_first;
            if (tag == 0 || tag >= 4096u || !dk2::sceneObjectsPresent[tag]) return {nullptr, 0};
            return {(dk2::CCreature *) dk2::sceneObjects[tag], 0};
        }
        Iter end() const { return {nullptr, 512}; }
    };

    inline SafeOwnedCreatureRange safeOwnedCreatures(const dk2::CPlayer *player) {
        return {player};
    }

    template <typename Fn>
    inline void forEachOwnRoom(const dk2::CPlayer *player, Fn &&fn) {
        if (!player) return;
        uint16_t myTag = player->f0_tagId;
        uint16_t rTag = player->roomList;
        for (int guard = 0; guard < 256 && rTag > 0 && rTag < 4096u; ++guard) {
            if (!dk2::sceneObjectsPresent[rTag]) break;
            dk2::CRoom *r = (dk2::CRoom *) dk2::sceneObjects[rTag];
            if (!r) break;
            uint16_t nextTag = r->playerRoomListNodeY;
            if (!r->destroyed && !r->beingDeleted && r->playerId == myTag) fn(r);
            if (nextTag == rTag) break;
            rTag = nextTag;
        }
    }

    // ---- Extern option declarations (defined in smart_ai_config.cpp) ----
    extern flame_config::define_flame_option<bool> o_enabled;
    extern flame_config::define_flame_option<int> o_profile;
    extern flame_config::define_flame_option<int> o_speed_bonus;
    extern flame_config::define_flame_option<int> o_imp_bonus;
    extern flame_config::define_flame_option<int> o_imp_area_divisor;
    extern flame_config::define_flame_option<int> o_creature_skill;
    extern flame_config::define_flame_option<int> o_keeper_spells;
    extern flame_config::define_flame_option<bool> o_threat_nearest;
    extern flame_config::define_flame_option<int> o_threat_max_distance;
    extern flame_config::define_flame_option<int> o_heart_garrison;
    extern flame_config::define_flame_option<int> o_heart_radius;
    extern flame_config::define_flame_option<bool> o_count_only_on_success;
    extern flame_config::define_flame_option<int> o_retreat_radius;
    extern flame_config::define_flame_option<int> o_wounded_retreat_threshold;
    extern flame_config::define_flame_option<int> o_defender_quality_band;
    extern flame_config::define_flame_option<bool> o_imp_evacuate_on_threat;
    extern flame_config::define_flame_option<int> o_imp_evacuate_radius;
    extern flame_config::define_flame_option<int> o_imp_evacuate_max_moves;
    extern flame_config::define_flame_option<int> o_imp_evacuate_interval;
    extern flame_config::define_flame_option<int> o_imp_evacuate_heart_safe_radius;
    extern flame_config::define_flame_option<int> o_imp_evacuate_heart_danger_radius;
    extern flame_config::define_flame_option<int> o_imp_evacuate_worker_cooldown;
    extern flame_config::define_flame_option<bool> o_counterattack_after_defense;
    extern flame_config::define_flame_option<int> o_counterattack_window_ticks;
    extern flame_config::define_flame_option<int> o_counterattack_min_creatures;
    extern flame_config::define_flame_option<int> o_counterattack_min_army_percent;
    extern flame_config::define_flame_option<bool> o_idle_army_drill;
    extern flame_config::define_flame_option<int> o_idle_army_drill_interval;
    extern flame_config::define_flame_option<int> o_idle_army_drill_moves;
    extern flame_config::define_flame_option<bool> o_idle_army_drill_require_room;
    extern flame_config::define_flame_option<bool> o_smart_target_scoring;
    extern flame_config::define_flame_option<int> o_scoring_health_weight;
    extern flame_config::define_flame_option<int> o_scoring_critical_health_percent;
    extern flame_config::define_flame_option<int> o_scoring_critical_penalty;
    extern flame_config::define_flame_option<int> o_scoring_novice_penalty;
    extern flame_config::define_flame_option<int> o_scoring_level2_penalty;
    extern flame_config::define_flame_option<bool> o_role_aware_drop;
    extern flame_config::define_flame_option<bool> o_wounded_evac_to_lair;
    extern flame_config::define_flame_option<int> o_wounded_hp_percent;
    extern flame_config::define_flame_option<int> o_wounded_recovery_grace_ticks;
    extern flame_config::define_flame_option<int> o_reserve_min_creatures;
    extern flame_config::define_flame_option<bool> o_reserve_preserve_on_low_army;
    extern flame_config::define_flame_option<int> o_no_defender_log_cooldown;
    extern flame_config::define_flame_option<bool> o_room_index_fix;
    extern flame_config::define_flame_option<bool> o_disable_casino;
    extern flame_config::define_flame_option<bool> o_smart_spells;
    extern flame_config::define_flame_option<int> o_spell_cooldown_ticks;
    extern flame_config::define_flame_option<int> o_spell_min_mana;
    extern flame_config::define_flame_option<int> o_spell_heal_hp_percent;
    extern flame_config::define_flame_option<bool> o_spell_allow_turncoat;
    extern flame_config::define_flame_option<bool> o_living_heroes;
    extern flame_config::define_flame_option<bool> o_spell_allow_tremor;
    extern flame_config::define_flame_option<bool> o_summon_horny;
    extern flame_config::define_flame_option<int> o_summon_horny_min_mana;
    extern flame_config::define_flame_option<int> o_summon_horny_cooldown_ticks;
    extern flame_config::define_flame_option<int> o_summon_horny_min_threat;
    extern flame_config::define_flame_option<bool> o_prison_torture_pipeline;
    extern flame_config::define_flame_option<int> o_prison_torture_cooldown_ticks;
    extern flame_config::define_flame_option<bool> o_torture_heal_once;
    extern flame_config::define_flame_option<int> o_torture_heal_hp_percent;
    extern flame_config::define_flame_option<int> o_torture_heal_min_mana;
    extern flame_config::define_flame_option<int> o_torture_heal_cooldown_ticks;
    extern flame_config::define_flame_option<bool> o_sell_contested_rooms;
    extern flame_config::define_flame_option<bool> o_sell_room_captured_only;
    extern flame_config::define_flame_option<bool> o_sell_room_require_threat;
    extern flame_config::define_flame_option<int> o_sell_room_min_heart_distance;
    extern flame_config::define_flame_option<int> o_sell_room_interval_ticks;
    extern flame_config::define_flame_option<int> o_sell_room_max_per_match;
    extern flame_config::define_flame_option<std::string> o_disable_rooms;
    extern flame_config::define_flame_option<bool> o_smart_room_planning;
    extern flame_config::define_flame_option<int> o_room_size_small;
    extern flame_config::define_flame_option<int> o_room_size_medium;
    extern flame_config::define_flame_option<int> o_room_size_large;
    extern flame_config::define_flame_option<int> o_room_rich_gold;
    extern flame_config::define_flame_option<int> o_room_tight_gold;
    extern flame_config::define_flame_option<bool> o_smart_arena_tactics;
    extern flame_config::define_flame_option<int> o_arena_max_level;
    extern flame_config::define_flame_option<bool> o_arena_separate_roles;
    extern flame_config::define_flame_option<int> o_arena_low_hp_percent;
    extern flame_config::define_flame_option<int> o_arena_care_interval_ticks;
    extern flame_config::define_flame_option<int> o_arena_heal_cooldown_ticks;
    extern flame_config::define_flame_option<bool> o_unconscious_rescue;
    extern flame_config::define_flame_option<int> o_unconscious_rescue_interval_ticks;
    extern flame_config::define_flame_option<int> o_unconscious_rescue_max_moves;
    extern flame_config::define_flame_option<int> o_unconscious_rescue_cooldown_ticks;
    extern flame_config::define_flame_option<bool> o_smart_resource_management;
    extern flame_config::define_flame_option<int> o_mana_high_percent;
    extern flame_config::define_flame_option<int> o_mana_reserve_percent;
    extern flame_config::define_flame_option<int> o_resource_interval_ticks;
    extern flame_config::define_flame_option<int> o_peace_heal_hp_percent;
    extern flame_config::define_flame_option<int> o_create_gold_below_gold;
    extern flame_config::define_flame_option<int> o_create_gold_cooldown_ticks;
    extern flame_config::define_flame_option<int> o_gold_training_min_gold;
    extern flame_config::define_flame_option<int> o_emergency_imp_min;
    extern flame_config::define_flame_option<int> o_emergency_imp_cooldown_ticks;
    extern flame_config::define_flame_option<int> o_emergency_create_gold_below;
    extern flame_config::define_flame_option<int> o_emergency_create_gold_cooldown_ticks;
    extern flame_config::define_flame_option<bool> o_smart_role_micro;
    extern flame_config::define_flame_option<int> o_role_micro_interval_ticks;
    extern flame_config::define_flame_option<int> o_role_micro_max_moves;
    extern flame_config::define_flame_option<int> o_role_micro_creature_cooldown_ticks;
    extern flame_config::define_flame_option<bool> o_temple_mana_micro;
    extern flame_config::define_flame_option<int> o_temple_mana_below_percent;
    extern flame_config::define_flame_option<int> o_temple_max_prayers;
    extern flame_config::define_flame_option<bool> o_dynamic_imp_control;
    extern flame_config::define_flame_option<int> o_imp_min_net_mana_regen;
    extern flame_config::define_flame_option<int> o_imp_idle_cap;
    extern flame_config::define_flame_option<int> o_imp_workload_tasks_per_imp;
    extern flame_config::define_flame_option<bool> o_mana_tile_focus;
    extern flame_config::define_flame_option<int> o_mana_tile_interval_ticks;
    extern flame_config::define_flame_option<int> o_mana_tile_scan_radius;
    extern flame_config::define_flame_option<int> o_mana_tile_min_army;
    extern flame_config::define_flame_option<bool> o_fair_room_payment;
    extern flame_config::define_flame_option<bool> o_fair_hand_drops;
    extern flame_config::define_flame_option<bool> o_disable_map_ai_level_override;
    extern flame_config::define_flame_option<bool> o_fair_imprison_toggle;
    extern flame_config::define_flame_option<bool> o_fair_vision_gold;
    extern flame_config::define_flame_option<bool> o_fair_vision_rooms;
    extern flame_config::define_flame_option<bool> o_fair_vision_attacks;
    extern flame_config::define_flame_option<bool> o_fair_sight_of_evil;
    extern flame_config::define_flame_option<bool> o_fair_call_to_arms;
    extern flame_config::define_flame_option<bool> o_fair_static_map_briefing;
    extern flame_config::define_flame_option<bool> o_smart_scouting;
    extern flame_config::define_flame_option<int> o_scouting_interval_ticks;
    extern flame_config::define_flame_option<int> o_scouting_sight_cooldown_ticks;
    extern flame_config::define_flame_option<bool> o_smart_chokepoint_defense;
    extern flame_config::define_flame_option<bool> o_enable_doors;
    extern flame_config::define_flame_option<bool> o_enable_traps;
    extern flame_config::define_flame_option<int> o_chokepoint_interval_ticks;
    extern flame_config::define_flame_option<int> o_chokepoint_max_doors;
    extern flame_config::define_flame_option<int> o_chokepoint_max_traps;
    extern flame_config::define_flame_option<bool> o_smart_macro_strategy;
    extern flame_config::define_flame_option<int> o_payday_buffer_multiplier_percent;
    extern flame_config::define_flame_option<int> o_payday_protect_window_ticks;
    extern flame_config::define_flame_option<std::string> o_player_telemetry_log;
    extern flame_config::define_flame_option<int> o_player_telemetry_interval_ticks;
    extern flame_config::define_flame_option<bool> o_gold_stall_watchdog;
    extern flame_config::define_flame_option<int> o_gold_stall_ticks;
    extern flame_config::define_flame_option<int> o_gold_stall_below_gold;
    extern flame_config::define_flame_option<int> o_library_reserve_gold;
    extern flame_config::define_flame_option<bool> o_smart_proactive_strategy;
    extern flame_config::define_flame_option<int> o_proactive_skirmish_mana_reserve;
    extern flame_config::define_flame_option<int> o_proactive_power_window_min_army;
    extern flame_config::define_flame_option<int> o_proactive_power_window_min_avg_hp;
    extern flame_config::define_flame_option<int> o_proactive_choke_garrison_max;
    extern flame_config::define_flame_option<int> o_proactive_recovery_ticks;
    extern flame_config::define_flame_option<bool> o_smart_straggler_punish;
    extern flame_config::define_flame_option<int> o_straggler_punish_interval_ticks;
    extern flame_config::define_flame_option<int> o_straggler_punish_hp_percent;
    extern flame_config::define_flame_option<int> o_straggler_punish_max_group;
    extern flame_config::define_flame_option<int> o_straggler_punish_mana_reserve;
    extern flame_config::define_flame_option<bool> o_straggler_self_preserve;
    extern flame_config::define_flame_option<int> o_straggler_preserve_interval_ticks;
    extern flame_config::define_flame_option<int> o_straggler_preserve_max_dist;
    extern flame_config::define_flame_option<int> o_straggler_preserve_hp_percent;
    extern flame_config::define_flame_option<int> o_straggler_preserve_cooldown_ticks;
    extern flame_config::define_flame_option<bool> o_smart_loose_gold_pickup;
    extern flame_config::define_flame_option<int> o_loose_gold_interval_ticks;
    extern flame_config::define_flame_option<int> o_loose_gold_min_amount;
    extern flame_config::define_flame_option<int> o_loose_gold_max_moves;
    extern flame_config::define_flame_option<bool> o_smart_contextual_strategy;
    extern flame_config::define_flame_option<bool> o_smart_room_geometry_fix;
    extern flame_config::define_flame_option<int> o_room_geometry_interval_ticks;
    extern flame_config::define_flame_option<bool> o_prevent_friendly_slap;
    extern flame_config::define_flame_option<bool> o_smart_mana_arbitrage;
    extern flame_config::define_flame_option<bool> o_smart_anti_stagnation;
    extern flame_config::define_flame_option<bool> o_post_skirmish_recovery;
    extern flame_config::define_flame_option<int> o_post_skirmish_window_ticks;
    extern flame_config::define_flame_option<bool> o_fair_combat_adaptation;
    extern flame_config::define_flame_option<bool> o_smart_situation_model;
    extern flame_config::define_flame_option<bool> o_ai_telemetry_snapshots;
    extern flame_config::define_flame_option<int> o_ai_telemetry_interval_ticks;
    extern flame_config::define_flame_option<bool> o_smart_doctrine_planner;
    extern flame_config::define_flame_option<bool> o_smart_tick_budget;
    extern flame_config::define_flame_option<bool> o_smart_operational_planner;
    extern flame_config::define_flame_option<bool> o_smart_tactical_patterns;
    extern flame_config::define_flame_option<bool> o_smart_spell_value;
    extern flame_config::define_flame_option<bool> o_smart_topology_fortify;
    extern flame_config::define_flame_option<bool> o_smart_context_logging;
    extern flame_config::define_flame_option<bool> o_smart_outcome_reflection;
    extern flame_config::define_flame_option<bool> o_fair_opponent_profiling;
    extern flame_config::define_flame_option<bool> o_smart_dig_logistics;
    extern flame_config::define_flame_option<bool> o_smart_siege_defense;
    extern flame_config::define_flame_option<bool> o_smart_endgame_economy;
    extern flame_config::define_flame_option<bool> o_smart_arena_first_economy;
    extern flame_config::define_flame_option<bool> o_arena_forbid_skeletons;
    extern flame_config::define_flame_option<bool> o_arena_warlock_research_synergy;
    extern flame_config::define_flame_option<bool> o_imp_mana_discipline;
    extern flame_config::define_flame_option<int> o_imp_discipline_min_mana_percent;
    extern flame_config::define_flame_option<bool> o_smart_payday_room_budget;
    extern flame_config::define_flame_option<bool> o_strict_fog_deep_exploration;
    extern flame_config::define_flame_option<bool> o_smart_dig_queue_cleanup;
    extern flame_config::define_flame_option<bool> o_smart_arena_rotation;
    extern flame_config::define_flame_option<int> o_create_gold_min_mana_percent;
    extern flame_config::define_flame_option<bool> o_unconscious_rescue_in_combat;
    extern flame_config::define_flame_option<bool> o_mana_expansion_focus;
    extern flame_config::define_flame_option<bool> o_smart_heal_lightning_synergy;
    extern flame_config::define_flame_option<bool> o_smart_trap_chains;
    extern flame_config::define_flame_option<bool> o_smart_tactical_drop;
    extern flame_config::define_flame_option<bool> o_match_analytics_summary;
    extern flame_config::define_flame_option<bool> o_smart_roster_culling;
    extern flame_config::define_flame_option<bool> o_smart_breach_detection;
    extern flame_config::define_flame_option<bool> o_smart_wave_defense;
    extern flame_config::define_flame_option<bool> o_smart_timing_pressure;
    extern flame_config::define_flame_option<bool> o_smart_elite_pullout;
    extern flame_config::define_flame_option<bool> o_smart_prison_torture_priority;
    extern flame_config::define_flame_option<bool> o_smart_library_growth;
    extern flame_config::define_flame_option<bool> o_smart_burst_wave_drop;
    extern flame_config::define_flame_option<bool> o_smart_offensive_closer;
    extern flame_config::define_flame_option<bool> o_smart_tactical_doors;
    extern flame_config::define_flame_option<bool> o_smart_graveyard_vampires;
    extern flame_config::define_flame_option<bool> o_smart_opening_imp_ramp;
    extern flame_config::define_flame_option<bool> o_smart_imp_danger_untag;
    extern flame_config::define_flame_option<bool> o_smart_workshop_budget_guard;
    extern flame_config::define_flame_option<bool> o_smart_early_roster_sculpt;
    extern flame_config::define_flame_option<bool> o_smart_forward_treasury;
    extern flame_config::define_flame_option<bool> o_smart_heal_first_economy;
    extern flame_config::define_flame_option<bool> o_smart_arena_mastery;
    extern flame_config::define_flame_option<bool> o_smart_rolling_cta;
    extern flame_config::define_flame_option<bool> o_smart_prisoner_haul;
    extern flame_config::define_flame_option<bool> o_smart_choke_caster_doctrine;
    extern flame_config::define_flame_option<bool> o_smart_bridge_builder;
    extern flame_config::define_flame_option<bool> o_multiplayer;
    extern flame_config::define_flame_option<int> o_peace_truce_ticks;
    extern flame_config::define_flame_option<std::string> o_log_file;
    extern flame_config::define_flame_option<bool> o_match_logs;

    inline bool isPeaceTruceActive(uint32_t tick) {
        int truceTicks = o_peace_truce_ticks.get();
        return truceTicks > 0 && tick < (uint32_t) truceTicks;
    }

    // ---- Shared constants & data structures ----
    constexpr int kRoomTreasury = CRoom_typeId_Treasury;   // 1
    constexpr int kRoomLair = CRoom_typeId_unk_2;          // 2 (creature lair)
    constexpr int kRoomHatchery = CRoom_typeId_Hatchery;   // 4
    constexpr int kRoomLibrary = CRoom_typeId_Library;     // 6
    constexpr int kRoomTraining = CRoom_typeId_unk_7;      // 7 (Training Room)
    constexpr int kRoomWorkshop = CRoom_typeId_Workshop;   // 10
    constexpr int kRoomPrison = CRoom_typeId_Prison;       // 11
    constexpr int kRoomTorture = CRoom_typeId_TortureRoom; // 12
    constexpr int kRoomTemple = CRoom_typeId_Temple;       // 13
    constexpr int kRoomGraveyard = CRoom_typeId_Graveyard; // 14
    constexpr int kRoomCombatPit = CRoom_typeId_CombatPit; // 16

    constexpr int kSpellSightOfEvil = 1;
    constexpr int kSpellPossession = 2;
    constexpr int kSpellCallToArms = 3;
    constexpr int kSpellCreateImp = 4;
    constexpr int kSpellSummonHorny = 5;
    constexpr int kSpellThunderbolt = 6;
    constexpr int kSpellTurncoat = 7;
    constexpr int kSpellTremor = 8;
    constexpr int kSpellInferno = 9;
    constexpr int kSpellHeal = 10;
    constexpr int kSpellChicken = 11;
    constexpr int kSpellCreateGold = 13;
    constexpr int kSpellOneShotReaper = 14;

    constexpr uint8_t kJobResearch = 3;
    constexpr uint8_t kJobManufacture = 5;
    // Verified 1-based MyMapElement::arr6DA4A8_idx values (matches BottleneckMap.kld,
    // Terrain.kwd 1-based table and CWorld.cpp:116 HeroGate2x2 == 33).
    constexpr uint8_t kTerrainImpenetrableRock = 1;  // 1-based Terrain.kwd #1 (Impenetrable Rock)
    constexpr uint8_t kTerrainWater = 4;             // 1-based Terrain.kwd #4 (Water)
    constexpr uint8_t kTerrainLava = 5;              // 1-based Terrain.kwd #5 (Lava)
    constexpr uint8_t kTerrainGold = 6;              // 1-based Terrain.kwd #6 (Gold)
    constexpr uint8_t kTerrainGems = 7;              // 1-based Terrain.kwd #7 (Gems)
    constexpr uint8_t kTerrainReinforcedWall = 9;    // 1-based Terrain.kwd #9 (Reinforced Wall)
    constexpr uint8_t kTerrainNeutralManaVault = 31; // 1-based Terrain.kwd #31 (Mana Vault -> #32 Claimed Vault)
    // BIN(DKII_EXE_v170.espmap): Imp enRoute (6..9), reinforcingWalls (21/22), idle_77 (77);
    // impJobData_lastTaskType (+0x98): 0=Idle(00463DD2), 3=Claim(00465E33), 6=Reinforce(0046B62A), 16=RepairWall(0046B544)
    constexpr uint32_t kImpStateEnRouteMin = 6u;
    constexpr uint32_t kImpStateEnRouteMax = 9u;
    constexpr uint32_t kImpStateReinforce1 = 21u;
    constexpr uint32_t kImpStateReinforce2 = 22u;
    constexpr uint32_t kImpStateIdle77     = 77u;
    constexpr uint8_t  kImpTaskIdle        = 0u;
    constexpr uint8_t  kImpTaskClaim       = 3u;
    constexpr uint8_t  kImpTaskReinforce   = 6u;
    constexpr uint8_t  kImpTaskRepairWall  = 16u;

    enum class ManaConsumer {
        EmergencyHeal = 0,
        CombatSpell = 1,
        CreateGold = 2,
        CreateImp = 3,
        PeaceHeal = 4,
        SightOfEvil = 5,
        StragglerPunish = 6,
        SummonHorny = 7,
    };

    struct HotPoint {
        uint16_t x;
        uint16_t y;
    };

    struct SpellCandidate {
        dk2::CCreature *creature = nullptr;
        int hpPercent = 100;
        int level = 1;
        int combatScore = 0;
        int nearbyEnemies = 0;
        int nearbyCombatEnemies = 0;
        int allyCluster = 0;
        int attackersOnTarget = 0;
        bool nearChoke = false;
        bool onOwnTile = false;
        bool isPossessed = false;
        bool isWorkerUnit = false;
        patch::smart_ai::DropRole role = patch::smart_ai::DropRole::Melee;
        int priority = 0;
    };

    struct StrictFogTarget {
        int x = 0;
        int y = 0;
        const char *kindName = "Sector";
        int sectorIdx = -1;
    };

    struct TunedPlayer {
        dk2::MyComputerPlayer *cp = nullptr;
        uint8_t tendancySpeed = 0;
        uint8_t maximumImps = 0;
        uint8_t tilesPerImpRatio = 0;
        uint8_t defaultRoomSize = 0;
        uint32_t buildFlags = 0;
        uint32_t flags2 = 0;
    };

    struct RetreatNoneKey {
        dk2::MyComputerPlayer *cp = nullptr;
        uint16_t x = 0;
        uint16_t y = 0;
        int tick = -1000000;
    };

    /**
     * Per-player tactical state for the v2 features. It never owns game
     * objects; entries are dropped on a new map or when reset() is called.
     */
    struct RecentEvacAttempt {
        uint16_t tag = 0;
        uint32_t tick = 0;
        bool success = false;
        bool used = false;
    };

    struct RecentRoleLog {
        uint16_t tag = 0;
        uint32_t tick = 0;
        bool used = false;
    };

    struct RecentImpMove {
        uint16_t tag = 0;
        uint32_t tick = 0;
        bool success = false;
        bool used = false;
    };

    /**
     * Post-evacuation recovery grace for a single creature tag. The window is
     * always stored as a game-tick interval: a tick reset is detected on
     * access and the stale record is dropped.
     */
    struct WoundedRecovery {
        uint16_t tag = 0;
        uint32_t startTick = 0;
        uint32_t endTick = 0;
        bool used = false;
    };

    struct RecentRecoveryLog {
        uint16_t tag = 0;
        uint32_t tick = 0;
        bool used = false;
    };

    struct NoDefenderLog {
        uint16_t x = 0;
        uint16_t y = 0;
        uint32_t tick = 0;
        int suppressed = 0;
        bool used = false;
    };

    struct RoomGroupInfo {
        int rooms = 0;
        int used = 0;
        int capacity = 0;
        int slabs = 0;
        int functionalRooms = 0;
        int crookedRooms = 0;
    };

    struct RoomInventory {
        RoomGroupInfo treasury;
        RoomGroupInfo training;
        RoomGroupInfo combatPit;
        RoomGroupInfo lair;
        RoomGroupInfo library;
        RoomGroupInfo workshop;
        RoomGroupInfo prison;
        RoomGroupInfo torture;
        RoomGroupInfo graveyard;
        RoomGroupInfo temple;
        RoomGroupInfo hatchery;
        int totalRooms = 0;
        int totalSlabs = 0;
        int functional3x3Rooms = 0;
        int crooked3x3Rooms = 0;
        int stoneBridges = 0;
    };

    // INVARIANT: Never treat 0x4C drop-stun or free raiders standing inside an enemy Prison/TortureRoom
    // as captives (blocks combat Heal on freshly dropped defenders!). Check true DK2 captivity states only.
    inline bool isHeldCaptiveByEnemy(const dk2::CPlayer *owner, dk2::CCreature *c) {
        if (!owner || !c) return false;
        uint16_t myTag = owner->f0_tagId;
        if (c->prisonOwner != 0 && c->prisonOwner != myTag) return true;
        if (c->cstate.currentStateId == 51 || c->cstate.currentStateId == 52) return true;
        // BIN(DKII-DX.EXE 0x00485210): fun_485210() == being tortured; stateFlags2 & 0x4000u == voluntary torture.
        if (c->fun_485210() && (c->stateFlags2 & 0x4000u) == 0u) {
            bool inOwnTorture = false;
            if (c->roomId != 0 && c->roomId < 4096u
                && dk2::sceneObjectsPresent[c->roomId] && dk2::sceneObjects[c->roomId]) {
                const dk2::CRoom *r = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
                if (r && r->playerId == myTag && r->typeId == CRoom_typeId_TortureRoom) {
                    inOwnTorture = true;
                }
            }
            if (!inOwnTorture) return true;
        }
        return false;
    }

    inline bool hasLibraryOrUnavailable(dk2::MyComputerPlayer *cp, const RoomInventory &inv) {
        if (inv.library.functionalRooms > 0) return true;
        if (!cp || !cp->cplayer) return false;
        return cp->cplayer->fun_4BAB20(CRoom_typeId_Library) != 3
               || patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_Library);
    }

    // v29.0 Stage 1 (#12): Flat L1 room footprint reservation entry (<=16 entries, zero heap allocs).
    struct RoomReservation {
        int16_t x0 = 0;
        int16_t y0 = 0;
        int8_t w = 0;
        int8_t h = 0;
        uint16_t ownerRoomTag = 0;
        uint8_t roomType = 0;
        bool isExpansionReserve = false;
    };

    struct ExpansionReserveSlot {
        uint16_t roomTag = 0;
        uint8_t roomType = 0;
        int16_t x0 = 0;
        int16_t y0 = 0;
        int8_t w = 0;
        int8_t h = 0;
        uint32_t updatedTick = 0;
    };

    inline bool isTileReservedForRoomFootprint(const RoomReservation *rects, int count,
                                               int tx, int ty,
                                               uint16_t ignoreRoomTag = 0u,
                                               bool ignoreExpansionReserves = false) {
        for (int i = 0; i < count; ++i) {
            const RoomReservation &r = rects[i];
            if (r.w <= 0 || r.h <= 0) continue;
            if (ignoreRoomTag != 0u && r.ownerRoomTag == ignoreRoomTag) continue;
            if (ignoreExpansionReserves && r.isExpansionReserve) continue;
            if (tx >= r.x0 && tx < r.x0 + r.w && ty >= r.y0 && ty < r.y0 + r.h) {
                return true;
            }
        }
        return false;
    }

    inline bool doesRectOverlapReservation(const RoomReservation *rects, int count,
                                           int rx0, int ry0, int rw, int rh,
                                           uint16_t ignoreRoomTag = 0u,
                                           bool ignoreExpansionReserves = false) {
        int rx1 = rx0 + rw;
        int ry1 = ry0 + rh;
        for (int i = 0; i < count; ++i) {
            const RoomReservation &r = rects[i];
            if (r.w <= 0 || r.h <= 0) continue;
            if (ignoreRoomTag != 0u && r.ownerRoomTag == ignoreRoomTag) continue;
            if (ignoreExpansionReserves && r.isExpansionReserve) continue;
            if (rx0 < r.x0 + r.w && rx1 > r.x0 && ry0 < r.y0 + r.h && ry1 > r.y0) {
                return true;
            }
        }
        return false;
    }

    // v15.4: Magic Special Box helpers (object->typeObj->flags & 0x04, typeId 117..128)
    inline bool isMagicSpecialObject(const dk2::CObject *obj) {
        if (!obj || obj->fE_type != 2 || !obj->typeObj) return false;
        if ((obj->typeObj->flags & 0x04) == 0) return false;
        if (obj->f3C_health <= 0) return false;
        // 117..128 = all 12 Skirmish Specials; skip 129 (Locate Hidden Land, campaign-only)
        return (obj->typeId >= 117u && obj->typeId <= 128u);
    }

    inline const char *magicSpecialName(uint8_t typeId) {
        switch (typeId) {
        case 117u: return "IncreaseLevel";
        case 118u: return "RevealMap";
        case 119u: return "MakeSafe";
        case 120u: return "WeakenWalls";
        case 121u: return "IncreaseGold";
        case 122u: return "ManaBoost";
        case 123u: return "StunImps";
        case 124u: return "ReceiveImps";
        case 125u: return "MakeHappy";
        case 126u: return "MakeUnhappy";
        case 127u: return "KillCreatures";
        case 128u: return "HealAll";
        default: return "Special";
        }
    }

    inline int magicSpecialValue(uint8_t typeId) {
        switch (typeId) {
        case 117u: return 1000;  // IncreaseLevel (+1 lvl entire army!)
        case 128u: return 950;   // HealAll (full army combat heal)
        case 127u: return 920;   // KillCreatures (insta-snipe strongest enemy!)
        case 118u: return 860;   // RevealMap (legal full-map reveal)
        case 121u: return 840;   // IncreaseGold
        case 122u: return 820;   // ManaBoost
        case 119u: return 800;   // MakeSafe
        case 124u: return 760;   // ReceiveImps
        case 125u: return 740;   // MakeHappy
        case 120u: return 720;   // WeakenWalls
        case 123u: return 700;   // StunImps
        case 126u: return 680;   // MakeUnhappy
        default: return 500;
        }
    }

    // v15.5: Verified DKII.EXE immunity checks for Chicken (CShot::sub_4AE2A0 + sub_517AB0)
    // and Turncoat (CShot::sub_4AE550 + CCreature::sub_48B8A0).
    inline bool isCreatureImmuneToChicken(const dk2::CCreature *c) {
        if (!c || !c->creatureData) return true;
        if ((c->creatureData->flags & 0x00024008u) != 0) return true;
        return (c->chickenTimer != 0 || c->turncoatTimer != 0);
    }

    inline bool isCreatureImmuneToTurncoat(const dk2::CCreature *c) {
        if (!c || !c->creatureData) return true;
        if ((c->creatureData->flags & 0x00004200u) != 0) return true;
        return (c->turncoatTimer != 0 || c->chickenTimer != 0);
    }

    // v29.0 A16-61: Binary-verified DKII.EXE CShot::sub_4AF660 (0x004AF7C2):
    // Inferno skips creatures with (flags & 0x0020) != 0 && (flags & 0x2000) == 0 (fire/lava immune: Salamander/Furnace)
    // and deals 100% FULL FRIENDLY FIRE to ALL other creatures (no playerId check!) within R = 4.0 tiles!
    inline bool isCreatureImmuneToInferno(const dk2::CCreature *c) {
        if (!c || !c->creatureData) return true;
        uint32_t fl = c->creatureData->flags;
        return ((fl & 0x00000020u) != 0u && (fl & 0x00002000u) == 0u);
    }

    // v16.0 Phase 1: Cycle-safe & bounds-safe owned-creature iterator (eliminates hang/0xC0000005 vectors).
    template <typename Fn>
    inline void forEachOwnedCreatureSafe(const dk2::CPlayer *player, Fn &&fn) {
        if (!player) return;
        uint16_t tag = (uint16_t) player->ownedCreature_first;
        for (int guard = 0; guard < 512 && tag > 0 && tag < 4096u; ++guard) {
            if (!dk2::sceneObjectsPresent[tag]) break;
            dk2::CCreature *c = (dk2::CCreature *) dk2::sceneObjects[tag];
            if (!c) break;
            uint16_t nextTag = c->fC_playerNodeY;
            if (!fn(c)) break;
            if (nextTag == tag) break;
            tag = nextTag;
        }
    }

    struct PlayerEconomyStats {
        int totalWage = 0;
        int ticksToPayday = 0;
        int impCount = 0;
        int combatCount = 0;
        int meleeCount = 0;
        int rangedCount = 0;
        int rangedOnlyCount = 0;
        int magicCount = 0;
        int healthyCount = 0;
        int hpPercentSum = 0;
        int avgHpPercent = 100;
        int levelSum = 0;
        int avgLevelTenths = 0;
        int maxLevel = 0;
        int unhappyCount = 0;
        int unconsciousCount = 0;
        int idleCombatCount = 0;
        int fightingCount = 0;
        int researchingCount = 0;
        int manufacturingCount = 0;
        int trainingCount = 0;
        int dungeonArea = 0;
        int doorCount = 0;
        int trapCount = 0;
    };

    struct SituationAssessment {
        bool valid = false;
        uint32_t tick = 0;

        // Economic & resource index
        int gold = 0;
        int goldNetPer300 = 0;
        int goldMinedWindow = 0;
        int moneySpentWindow = 0;
        int goldMinedTotal = 0;
        int moneySpentTotal = 0;
        int ticksToPayday = 0;
        int totalWage = 0;
        int paydayCoveragePct = 100;
        int paydayRiskIndex = 0;
        int mana = 0;
        int maxMana = 0;
        int manaPct = 0;
        int netManaPerSec = 0;
        int manaReserve = 0;
        int economyIndex = 50;

        // Base, capacity & logistics index
        int dungeonArea = 0;
        int totalRooms = 0;
        int totalSlabs = 0;
        int functional3x3Rooms = 0;
        int crooked3x3Rooms = 0;
        int lairUsed = 0;
        int lairCap = 0;
        int prisonUsed = 0;
        int prisonCap = 0;
        int researchedTotal = 0;
        int pendingResearchCount = 0;
        int activeResearchers = 0;
        int manufacturedTotal = 0;
        int manufactureQueue = 0;
        int activeManufacturers = 0;
        int chokepointCount = 0;
        int knownGoldDeposits = 0;
        bool goldReachable = false;
        int activeDigTasks = 0;
        int activeGoldTasks = 0;
        bool impTasksStalled = false;
        bool libraryUnavailable = false;
        int baseIndex = 50;

        // Combat & operational index
        int impCount = 0;
        int combatCount = 0;
        int meleeCount = 0;
        int rangedOnlyCount = 0;
        int magicCount = 0;
        int avgLevelTenths = 0;
        int maxLevel = 0;
        int avgHpPct = 100;
        int idleCombatCount = 0;
        int unhappyCount = 0;
        int unconsciousCount = 0;
        int fightingCount = 0;
        int recentLosses = 0;
        int killsTotal = 0;
        int convertedTotal = 0;
        int observedEnemyContacts = 0;
        int maxObservedEnemyPower = 0;
        int recentAttackCount = 0;
        bool heartInDanger = false;
        bool fightActive = false;
        bool postSkirmishActive = false;
        int pressureLevel = 0;
        int combatIndex = 50;
    };

    struct PlayerTactics {
        dk2::MyComputerPlayer *cp = nullptr;

        bool threatSeen[3] = {false, false, false};
        int lastThreatLevel[3] = {0, 0, 0};

        bool counterattackActive = false;
        uint32_t counterattackStartTick = 0;
        uint32_t counterattackEndTick = 0;
        int counterattackStartLiving = 0;

        bool impEvacAttempted = false;
        uint32_t lastImpEvacTick = 0;
        bool impEvacLogged = false;
        uint32_t lastImpEvacLogTick = 0;
        bool impEvacSkipLogged = false;
        uint32_t lastImpEvacSkipLogTick = 0;
        RecentImpMove impMoves[32];
        uint32_t impMoveNext = 0;

        bool drillAttempted = false;
        uint32_t lastDrillTick = 0;

        RecentEvacAttempt evacAttempts[8];
        uint32_t evacAttemptNext = 0;

        RecentRoleLog roleLogs[8];
        uint32_t roleLogNext = 0;

        WoundedRecovery recoveries[32];
        uint32_t recoveryNext = 0;
        RecentRecoveryLog recoveryLogs[8];
        uint32_t recoveryLogNext = 0;

        bool reserveHoldLogged = false;
        uint32_t lastReserveHoldLogTick = 0;

        int lastThreatConsidered = 0;
        uint16_t lastThreatX = 0;
        uint16_t lastThreatY = 0;
        uint32_t lastThreatTick = 0;
        bool lastThreatUsed = false;

        NoDefenderLog noDefenderLog;

        bool casinoBlockLogged = false;
        uint32_t lastCasinoBlockLogTick = 0;
        int casinoBlockCount = 0;

        bool spellCastAttempted = false;
        uint32_t lastSpellCastTick = 0;
        bool spellSkipLogged = false;
        uint32_t lastSpellSkipLogTick = 0;

        bool hornyAttempted = false;
        uint32_t lastHornyTick = 0;
        bool hornyRetryBackoffSet = false;
        uint32_t lastHornyRetryTick = 0;
        bool hornySkipLogged = false;
        uint32_t lastHornySkipLogTick = 0;
        uint32_t lastSiegeDoorScanTick = 0;
        bool hornyUnavailableLogged = false;
        int hornyCastCount = 0;
        uint32_t reaperIdleSinceTick = 0;
        uint32_t lastReaperDismissTick = 0;

        bool prisonTransferAttempted = false;
        uint32_t lastPrisonTransferTick = 0;
        bool prisonSkipLogged = false;
        uint32_t lastPrisonSkipLogTick = 0;

        bool tortureHealAttempted = false;
        uint32_t lastTortureHealTick = 0;
        bool tortureHealSkipLogged = false;
        uint32_t lastTortureHealSkipLogTick = 0;
        uint16_t tortureHealedTags[64] = {};
        uint8_t tortureHealCounts[64] = {};
        int tortureHealedCount = 0;

        bool sellRoomAttempted = false;
        uint32_t lastSellRoomTick = 0;
        uint32_t sellRoomBackoffUntilTick = 0;
        int roomsSoldCount = 0;
        bool sellRoomSkipLogged = false;
        uint32_t lastSellRoomSkipLogTick = 0;

        int consecutiveTask1Failures = 0;
        bool roomPlanLogSet = false;
        uint32_t lastRoomPlanLogTick = 0;
        bool roomSizeLogSet = false;
        uint32_t lastRoomSizeLogTick = 0;
        uint8_t lastPlannedSize = 0;
        uint8_t lastPlannedRoomType = 0;

        bool arenaCareAttempted = false;
        uint32_t lastArenaCareTick = 0;
        bool arenaHealAttempted = false;
        uint32_t lastArenaHealTick = 0;
        bool arenaLogSet = false;
        uint32_t lastArenaLogTick = 0;
        RecentEvacAttempt arenaCreatureCooldowns[16];
        uint32_t arenaCreatureCooldownNext = 0;

        bool rescueAttempted = false;
        uint32_t lastRescueTick = 0;
        bool rescueSkipLogged = false;
        uint32_t lastRescueSkipLogTick = 0;
        RecentEvacAttempt rescueTargetCooldowns[16];
        uint32_t rescueTargetCooldownNext = 0;
        RecentImpMove rescueImpCooldowns[16];

        bool resourceAttempted = false;
        uint32_t lastResourceTick = 0;
        bool createGoldAttempted = false;
        uint32_t lastCreateGoldTick = 0;
        bool peaceHealAttempted = false;
        uint32_t lastPeaceHealTick = 0;

        bool emergencyImpAttempted = false;
        uint32_t lastEmergencyImpTick = 0;
        bool emergencyCreateGoldAttempted = false;
        uint32_t lastEmergencyCreateGoldTick = 0;
        bool emergencyResourceSkipLogged = false;
        uint32_t lastEmergencyResourceSkipLogTick = 0;

        bool roleMicroAttempted = false;
        uint32_t lastRoleMicroTick = 0;
        RecentEvacAttempt roleMicroCooldowns[32];
        uint32_t roleMicroCooldownNext = 0;

        bool dynamicImpAttempted = false;
        uint32_t lastDynamicImpTick = 0;
        bool dynamicImpSkipLogged = false;
        uint32_t lastDynamicImpSkipLogTick = 0;

        bool manaTileAttempted = false;
        uint32_t lastManaTileTick = 0;
        RecentImpMove manaTileImpCooldowns[16];
        uint32_t manaTileImpCooldownNext = 0;

        // v7 fair-play & anti-maphack state (cleared automatically per map)
        struct SightReveal {
            uint16_t x = 0;
            uint16_t y = 0;
            uint32_t expireTick = 0;
            bool used = false;
        };
        struct DiscoveredTile {
            uint16_t x = 0;
            uint16_t y = 0;
            uint32_t lastSeenTick = 0;
            bool isGem = false;
            bool stillPresent = true;
        };
        struct EnemyContactMemory {
            bool seen = false;
            uint32_t lastContactTick = 0;
            uint16_t lastContactX = 0;
            uint16_t lastContactY = 0;
            int observedPower = 0;
            int peakObservedPower = 0;
            uint32_t lastPowerDecayTick = 0;
            uint16_t discoveredRoomX = 0;
            uint16_t discoveredRoomY = 0;
            bool hasDiscoveredRoom = false;
            // v27.0 Killer Instinct: Dedicated Enemy Dungeon Heart memory (never overwritten by Temple/Lair!)
            uint16_t discoveredHeartX = 0;
            uint16_t discoveredHeartY = 0;
            bool hasDiscoveredHeart = false;
            int lastSeenHeartHealth = 0;
            int lastSeenHeartMaxHealth = 0;
            uint32_t lastSeenHeartTick = 0;
            // v28.0 Phase F6: Honest Fleeing-Enemy Trail (where wounded/fleeing visible enemies run home -> enemy base!)
            uint16_t lastRetreatX = 0;
            uint16_t lastRetreatY = 0;
            uint32_t lastRetreatTick = 0;
            // v12.4 strictly fair-vision observed enemy features
            int obsMelee = 0;
            int obsRanged = 0;
            int obsMagic = 0;
            int obsMaxLevel = 0;
            int obsDoors = 0;
            int obsTraps = 0;
            int obsRoomsCount = 0;
            bool sawWorkshop = false;
            bool sawLibrary = false;
            bool sawCombatPit = false;
            uint32_t lastSightScoutTick = 0;
            // v31.0 Wave N4-2: Empty-contact Sight backoff (1200 -> 2400 -> 4800t; preserves E9-3 lastContactTick!)
            uint32_t lastSightCheckedTick = 0u;
            uint8_t emptySightStreak = 0u;
            // v31.0 Wave E13-2/4: Multi-Keeper FFA Vulture, Anti-Headbutt & Dead-Keeper Spoils
            uint8_t pushFailCount = 0u;
            uint32_t targetCooldownUntilTick = 0u;
            uint32_t lastElimObservedTick = 0u;
        };

        bool fairRoomShortfallLogged = false;
        uint32_t lastFairRoomLogTick = 0;
        int fairRoomShortfallCount = 0;
        int fairRoomWaitStartTick = -1;
        uint8_t fairRoomShortfallRoomType = 0;
        uint32_t fairRoomShortfallCost = 0;

        bool fairDropLogged = false;
        uint32_t lastFairDropLogTick = 0;
        int fairDropRedirectCount = 0;
        int fairDropRefuseCount = 0;

        int lastFairImprisonState = -1;
        bool fairImprisonLogged = false;
        uint32_t lastFairImprisonLogTick = 0;
        uint32_t lastFairImprisonSyncTick = 0;

        bool fairVisibilityUpdated = false;
        uint32_t lastFairVisibilityTick = 0;

        bool fairSightAttempted = false;
        uint32_t lastFairSightTick = 0;
        uint32_t lastChokeSightTick = 0;
        int fairSightSectorIdx = 0;
        uint8_t strictScoutRing = 0;
        uint8_t strictScoutRingStalls = 0;
        SightReveal sightReveals[8];
        uint32_t sightRevealNext = 0;

        struct CachedVisGrid {
            uint32_t tick = 0;
            int borderRadius = -1;
            int unitRadius = -1;
            int w = 0;
            int h = 0;
            bool valid = false;
            std::vector<uint8_t> grid;
        };
        CachedVisGrid visCache[3];
        uint32_t visCacheNext = 0;
        std::vector<uint8_t> visOwnMask;
        std::vector<uint8_t> exploredGrid;
        int exploredW = 0;
        int exploredH = 0;

        std::vector<DiscoveredTile> discoveredGoldAnchors;
        std::vector<DiscoveredTile> discoveredNeutralRooms;
        struct NeutralCreatureSight {
            uint16_t tag = 0;
            uint16_t x = 0;
            uint16_t y = 0;
            uint8_t level = 1;
            uint8_t attempts = 0;
            uint32_t seenTick = 0;
            uint32_t lastDispatchTick = 0;
            bool used = false;
        };
        NeutralCreatureSight discoveredNeutrals[8];
        uint32_t discoveredNeutralNext = 0;
        bool goodHeroesSeen = false;
        uint8_t goodHeroesSeenCount = 0;
        int goodHeroCount = 0;
        int goodHeroPower = 0;
        int goodHeroMaxLevel = 0;
        uint16_t goodHeroX = 0;
        uint16_t goodHeroY = 0;
        uint16_t lastHeroBreachX = 0;
        uint16_t lastHeroBreachY = 0;
        uint8_t goodHeroBreachAttempts = 0;
        uint32_t goodHeroLastSeenTick = 0;
        uint32_t lastNeutralRecruitTick = 0;
        uint32_t lastHeroHarvestTick = 0;
        int neutralRecruitDispatches = 0;
        int heroHarvestDispatches = 0;
        struct SpecialBoxSight {
            uint16_t tag = 0;
            uint16_t x = 0;
            uint16_t y = 0;
            uint8_t typeId = 0;
            uint8_t attempts = 0;
            int16_t bestApproachDist = 9999;
            bool guarded = false;
            int guardPower = 0;
            uint32_t seenTick = 0;
            uint32_t lastDispatchTick = 0;
            bool used = false;
        };
        SpecialBoxSight discoveredSpecials[16];
        uint32_t discoveredSpecialNext = 0;
        RecentEvacAttempt specialTagCooldowns[16];
        uint32_t specialTagCooldownNext = 0;
        uint32_t lastSpecialTypeTick[16] = {};
        uint16_t lastKillSpecialTargetTag = 0;
        uint32_t lastKillSpecialTargetTick = 0;
        bool hasOwnedSpecialBox = false;
        bool revealMapSpecialActive = false;
        uint32_t lastSpecialManageTick = 0;
        uint32_t lastSpecialUseTick = 0;
        uint32_t lastSpecialHoldLogTick = 0;
        bool specialHoldLogged = false;
        int specialCollectDispatches = 0;
        int specialActivatedCount = 0;
        uint32_t lastBridgeTrapSellTick = 0;
        int bridgeTrapCount = 0;
        int gemTreasuryRingSlabs = 0;
        bool goldProspectAttempted = false;
        uint32_t lastGoldProspectTick = 0;
        int goldProspectDir = 0;
        bool fairGoldLogSet = false;
        uint32_t lastFairGoldLogTick = 0;
        bool fairRoomVisionLogSet = false;
        uint32_t lastFairRoomVisionLogTick = 0;

        EnemyContactMemory enemyMemory[16];
        uint16_t fairCtaTargetX = 0;
        uint16_t fairCtaTargetY = 0;
        uint16_t fairCtaOriginX = 0u;
        uint16_t fairCtaOriginY = 0u;
        int fairCtaTargetEnemyIdx = -1;
        bool fairCtaActive = false;
        int fairCtaStartTick = -1;
        int fairCtaTotalOriginTick = -1;
        uint8_t fairSightDeepRingIdx = 0;
        int fairCtaNoEnemySinceTick = -1;
        bool fairCtaSawCombat = false;
        int64_t ctaPeakEnemyEhp = 0;
        uint32_t ctaPeakEnemyEhpTick = 0u;
        int ctaPeakEnemyEhpKills = 0;
        uint32_t lastEhpHoldLogTick = 0u;
        uint32_t lastMinorCtaHoldLogTick = 0u;
        uint32_t lastMinorProxyCapLogTick = 0u;
        uint32_t lastLevelHoldLogTick = 0u;
        uint32_t lastPrayYieldPitLogTick = 0u;
        bool fairAttackLogSet = false;
        uint32_t lastFairAttackLogTick = 0;
        bool fairCtaLogSet = false;
        uint32_t lastFairCtaLogTick = 0;

        // v8 symmetric strategy state (static briefing, scouting, chokepoints, macro phases)
        struct StaticPoi {
            // INVARIANT: Canonical 1-based POI kind enum (0 is NEVER valid!). Always use these named constants!
            enum Kind : uint8_t {
                kPortal = 1u,
                kNeutralRoom = 2u,
                kManaVault = 3u,
                kGoldHint = 4u,
                kHeroPocket = 5u,
            };
            uint16_t x = 0;
            uint16_t y = 0;
            uint8_t kind = 0;  // 1=Portal, 2=NeutralRoom, 3=ManaVault, 4=GoldHint, 5=HeroPocket
            bool scouted = false;
            bool ownHalf = true;
            uint8_t failCount = 0;
            uint32_t cooldownUntilTick = 0;
            uint16_t lastBestDistSq = 0xFFFFu;
            // v31.0 Wave N4-3: Synchronously harvested verified Hero garrison from PreDigSafety Sight (100% visGrid!)
            int verifiedHeroPwr = 0;
            uint8_t verifiedHeroCnt = 0u;
        };
        struct ChokepointTile {
            uint16_t x = 0;
            uint16_t y = 0;
            int8_t axisX = 0;
            int8_t axisY = 0;
            int score = 0;
            uint8_t role = 0;         // 0=FlankPath, 1=MainHeartApproach, 2=CriticalRoomGuard, 3=NarrowBottleneck
            uint8_t width = 1;        // 1 or 2 tile opening
            uint8_t corridorRun = 0;  // walkable straight length along axis
        };
        enum class MacroPhase {
            Opening = 0,
            Midgame = 1,
            Lategame = 2,
            UnderSiege = 3,
        };

        struct BriefingEnemyStart {
            uint16_t playerTag = 0;
            uint16_t heartX = 0;
            uint16_t heartY = 0;
        };
        struct BriefingFlankRoute {
            uint16_t targetPlayerTag = 0;
            std::vector<std::pair<uint16_t, uint16_t>> tiles;
            uint16_t progressIdx = 0;
            uint8_t blockedStrikes = 0;
        };

        bool mapBriefingDone = false;
        std::vector<StaticPoi> briefingPois;
        std::vector<BriefingEnemyStart> briefingEnemyStarts;
        std::vector<BriefingFlankRoute> briefingFlankRoutes;
        uint8_t briefingDijkstraStage = 0;  // 0=init/main, 1=flank1, 2=flank2, 3=done
        std::vector<int> briefingDijkstraPen;
        int briefingMainPathLen = 0;
        uint8_t activeBriefingFlankIdx = 0;
        uint32_t lastBriefingFlankDigTick = 0;
        uint32_t briefingFlankDigCount = 0;
        bool briefingDebriefScanDone = false;
        uint32_t lastPreAssaultScanTick = 0;
        uint8_t preAssaultEnemyIdx = 0;
        uint32_t lastPreDigScanTick = 0;
        uint32_t lastPreBridgeScanTick = 0;
        uint32_t lastApproachWatchScanTick = 0;
        uint8_t approachWatchRouteIdx = 0;
        uint32_t lastAntiImpHarassTick = 0;
        uint32_t lastAntiImpHarassScanTick = 0;
        uint32_t lastTempoModeLogTick = 0;
        uint32_t tempoModeLockUntilTick = 0;

        bool scoutingAttempted = false;
        uint32_t lastScoutingTick = 0;
        RecentEvacAttempt scoutCooldowns[8];
        uint32_t scoutCooldownNext = 0;
        uint16_t lastScoutDropX = 0;
        uint16_t lastScoutDropY = 0;
        uint16_t lastScoutTargetX = 0;
        uint16_t lastScoutTargetY = 0;
        uint8_t sameScoutDropStreak = 0;
        uint32_t scoutSectorCooldownUntil[8] = {};
        uint8_t lastScoutSectorIdx = 255u;
        uint8_t sameSectorZeroAreaStreak = 0;
        int lastScoutSectorArea = -1;

        uint16_t lastProspectX = 0;
        uint16_t lastProspectY = 0;
        uint8_t sameProspectStreak = 0;
        bool lowGoldRoomSkipLogSet = false;
        uint32_t lastLowGoldRoomSkipLogTick = 0;
        bool fairRoomAllowLogSet = false;
        uint32_t lastFairRoomAllowLogTick = 0;

        std::vector<ChokepointTile> chokepoints;
        uint32_t lastChokepointScanTick = 0;
        int lastChokeRefreshArea = 0;
        bool chokeAttempted = false;
        uint32_t lastChokeTick = 0;
        bool chokeLogSet = false;
        uint32_t lastChokeLogTick = 0;
        struct TrackedDoorHealth {
            uint16_t tag = 0;
            int health = 0;
        };
        TrackedDoorHealth trackedDoors[64] = {};
        int trackedDoorCount = 0;
        uint32_t lastDoorAlertTick = 0;
        int nextTrapCategory = 0;

        MacroPhase macroPhase = MacroPhase::Opening;
        int paydayProtectedBuffer = 0;
        int totalArmyWage = 0;
        int ticksToPayday = 0;
        bool paydayTight = false;
        int unhappyCount = 0;
        bool needLairOrHatchery = false;
        bool macroLogSet = false;
        uint32_t lastMacroLogTick = 0;
        uint32_t lastMoodCareTick = 0;
        RecentEvacAttempt moodCareCooldowns[16];
        uint32_t moodCareCooldownNext = 0;

        // v8.2 gold-stall-watchdog tracking
        bool goldWatchInitialized = false;
        int goldWatchLastMoney = 0;
        int goldWatchLastMined = 0;
        uint32_t goldWatchLastIncreaseTick = 0;
        uint32_t lastGoldStallRecoveryTick = 0;
        int goldStallRecoveries = 0;
        uint8_t consecutiveGoldStalls = 0;

        // v9 proactive strategy state (preemptive cash/mana, tempo, recon, milestones)
        enum class TempoState {
            Building = 0,
            PowerWindow = 1,
            Recovering = 2,
        };
        TempoState tempoState = TempoState::Building;
        bool proactiveCashTight = false;
        int proactiveGoldBuffer = 0;
        bool goldFlowInit = false;
        int goldFlowSampleMoney = 0;
        uint32_t goldFlowSampleTick = 0;
        int goldNetPer300Ticks = 0;
        int prevCombatCount = -1;
        int totalArmyLosses = 0;
        int rollingArmyPeak = 0;
        uint32_t rollingArmyPeakTick = 0;
        uint32_t recoveryUntilTick = 0;
        bool proactiveLogSet = false;
        uint32_t lastProactiveLogTick = 0;
        uint32_t lastChokeGarrisonTick = 0;
        uint16_t loggedRoomMilestonesMask = 0;

        // v10 straggler punish, self-preserve & loose gold pickup state
        bool stragglerPunishAttempted = false;
        uint32_t lastStragglerPunishTick = 0;
        uint32_t lastStragglerSpellTick = 0;
        RecentEvacAttempt stragglerPunishCooldowns[16];
        uint32_t stragglerPunishCooldownNext = 0;
        RecentImpMove stragglerImpCooldowns[8];

        bool selfPreserveAttempted = false;
        uint32_t lastSelfPreserveTick = 0;
        RecentEvacAttempt selfPreserveCooldowns[32];
        uint32_t selfPreserveCooldownNext = 0;

        bool looseGoldAttempted = false;
        uint32_t lastLooseGoldTick = 0;
        RecentEvacAttempt looseGoldCooldowns[16];
        uint32_t looseGoldCooldownNext = 0;
        RecentImpMove looseGoldImpCooldowns[8];

        // v11.1 contextual strategy, gold-stall BFS progress, room geometry & slap guard state
        enum class RoomStrategyMode {
            TechLibraryFirst = 0,
            EarlyMilitaryDefense = 1,
            GoldRecoveryMode = 2,
            BalancedExpansion = 3,
        };
        RoomStrategyMode roomStrategyMode = RoomStrategyMode::TechLibraryFirst;
        int effectiveLibraryReserve = 0;
        bool contextualStrategyLogSet = false;
        uint32_t lastContextualStrategyLogTick = 0;
        bool createGoldResearchLogSet = false;
        uint32_t lastCreateGoldResearchLogTick = 0;
        bool impBankruptcyBrakeLogSet = false;
        uint32_t lastImpBankruptcyBrakeLogTick = 0;

        uint16_t goldStallTargetX = 0;
        uint16_t goldStallTargetY = 0;
        int goldStallBestDistSq = INT32_MAX;
        RecentEvacAttempt goldStallBlockedCoords[12];
        uint32_t goldStallBlockedNext = 0;

        bool roomGeoAttempted = false;
        uint32_t lastRoomGeoTick = 0;
        RecentEvacAttempt roomGeoCooldowns[16];
        uint32_t roomGeoCooldownNext = 0;
        bool lairExpandBlocked = false;
        bool hatchExpandBlocked = false;
        bool libExpandBlocked = false;
        bool pitExpandBlocked = false;
        bool templeExpandBlocked = false;
        bool tortureExpandBlocked = false;
        bool prisonExpandBlocked = false;
        uint8_t parallelRoomType = 0;
        uint8_t parallelRoomSide = 0;
        int16_t parallelRoomX0 = 0;
        int16_t parallelRoomY0 = 0;
        uint32_t parallelRoomStartTick = 0;
        uint32_t lastParallelBuildTick = 0;
        int initialHeartHealth = 0;
        int16_t heartCannonX = 0;
        int16_t heartCannonY = 0;
        uint32_t lastHeartCannonFlipTick = 0;
        uint32_t lastImpDecoyTick = 0;
        uint16_t lastImpDecoyTag = 0;
        uint32_t lastImpDecoyProtectUntil = 0;
        int16_t reaperSuppressX = -1;
        int16_t reaperSuppressY = -1;
        uint32_t reaperSuppressUntilTick = 0;
        bool gemEconomyOnline = false;
        int16_t gemSeamX = 0;
        int16_t gemSeamY = 0;
        uint32_t lastLibDigImpTick = 0;
        uint8_t lastBrokenRoomSellType = 0;
        uint32_t lastBrokenRoomSellTick = 0;

        bool slapBlockLogSet = false;
        uint32_t lastSlapBlockLogTick = 0;
        int slapBlockedCount = 0;

        // v11.2 task audit, mana arbitrage, anti-stagnation, post-skirmish & combat adaptation
        int taskAuditLastArea = -1;
        int taskAuditLastMoney = -1;
        uint32_t taskAuditLastProgressTick = 0;
        bool impTasksStalled = false;
        bool taskAuditLogSet = false;
        uint32_t lastTaskAuditLogTick = 0;

        bool manaArbitrageLogSet = false;
        uint32_t lastManaArbitrageLogTick = 0;

        enum class FocusKind {
            None = 0,
            Train = 1,
            Research = 2,
            Scout = 3,
            Economy = 4,
            Defense = 5,
        };
        FocusKind lastFocusKind = FocusKind::None;
        uint8_t sameFocusStreak = 0;
        uint32_t lastFocusActionTick = 0;
        bool antiStagLogSet = false;
        uint32_t lastAntiStagLogTick = 0;
        bool safeRoomLogSet = false;
        uint32_t lastSafeRoomLogTick = 0;

        bool prevSkirmishActive = false;
        uint32_t postSkirmishUntilTick = 0;
        bool postSkirmishLogSet = false;
        uint32_t lastPostSkirmishLogTick = 0;

        // v28.0 Phase A + D2: Cached 25x25 local walkable-distance BFS (prevents dropping through walls!)
        struct LocalWalkDistCache {
            bool valid = false;
            uint32_t tick = 0;
            uint16_t originX = 0;
            uint16_t originY = 0;
            uint8_t maxSteps = 0;
            uint8_t dist[25 * 25] = {};
        };
        LocalWalkDistCache localWalkCache[4];
        uint8_t localWalkCacheNext = 0;

        // v28.0 Phase A: Rear room stamping during distant combat + honest Post-CTA hand redistribution
        uint32_t lastRearCombatBuildTick = 0;
        int rearCombatBuildCount = 0;
        uint32_t postCtaRedistributeUntilTick = 0;
        uint32_t lastPostCtaRedistTick = 0;
        bool postCtaWasHeartDanger = false;
        bool postCtaWasElasticDisengage = false;
        int postCtaRedistMoves = 0;

        uint32_t observedAttackTicks[8] = {};
        uint32_t observedAttackNext = 0;
        uint32_t lastObservedAttackRecordedTick = 0;
        int lossWindowBaseLosses = 0;
        uint32_t lossWindowBaseTick = 0;
        int adaptedPressureLevel = 0;
        int adaptedHeartGarrisonBonus = 0;
        int adaptedChokeGarrisonBonus = 0;
        int adaptedManaReserve = 0;
        bool combatAdaptLogSet = false;
        uint32_t lastCombatAdaptLogTick = 0;

        // v12.1 Stage 1: unified SituationAssessment & AI telemetry
        SituationAssessment situation;
        bool statWindowInit = false;
        uint32_t statWindowTick = 0;
        int statWindowBaseMined = 0;
        int statWindowBaseSpent = 0;
        int goldMinedWindow = 0;
        int moneySpentWindow = 0;
        bool aiSnapshotLogged = false;
        uint32_t lastAiSnapshotTick = 0;
        bool decisionLogSet = false;
        uint32_t lastDecisionLogTick = 0;
        uint32_t lastDecisionSig = 0;

        // v12.2 Stage 2: Doctrine planner, operational planner, build recovery & log throttling
        enum class Doctrine : uint8_t {
            BalancedTempo = 0,
            ArcaneResearch = 1,
            FortifiedEngineer = 2,
            EarlyPressure = 3,
            EconomyBoom = 4
        };
        Doctrine activeDoctrine = Doctrine::BalancedTempo;
        uint32_t doctrineChangeTick = 0;
        bool doctrineLogged = false;

        enum class OpPlan : uint8_t {
            ContainChokes = 0,
            PressAdvantage = 1,
            FlankProbe = 2,
            RegroupRecover = 3,
            EmergencyDefense = 4
        };
        OpPlan activeOpPlan = OpPlan::ContainChokes;
        uint32_t opPlanChangeTick = 0;
        bool opPlanLogged = false;
        bool opPlanLogSet = false;
        uint32_t lastOpPlanLogTick = 0;

        uint8_t roomBuildFailCount[32] = {};
        uint32_t roomBuildCooldownUntil[32] = {};
        uint8_t lastSelectedRoomType = 0;
        uint8_t lastSelectedRoomCount = 0;
        uint32_t lastSelectedRoomTick = 0;
        // v29.0 Stage 1 (#12 + #45) + A16-125: Up to 4 active directional room-expansion reserves
        // (Library, CombatPit, Temple, Workshop/Torture — lazily refreshed, 100% Save/Load & MP deterministic!).
        ExpansionReserveSlot expansionReserves[4] = {};
        // v29.0 A14-9 / A14-14: Unified short-TTL pocket/revision footprint reserve
        struct PocketReserve {
            uint16_t x0 = 0;
            uint16_t y0 = 0;
            uint8_t w = 0;
            uint8_t h = 0;
            uint8_t roomType = 0;
            uint32_t expireTick = 0;
        } pocketReserve;
        // v29.0 A14-13: Per-room anti-isolation retry backoff (stops lava-gap dig loops)
        uint16_t isoFailRoomTag[4] = {};
        uint8_t isoFailCount[4] = {};
        uint32_t isoCooldownUntil[4] = {};
        // v29.0 A14-14: Starter base budget revision (sell/trim unneeded/excess starter rooms)
        uint32_t starterSoldMask = 0u;
        uint8_t starterRevisionsDone = 0u;
        uint32_t lastStarterRevisionTick = 0u;
        // v29.0 A14-3: Active POI dig-mark wait tracker (prevents false 3600t ManaVault ban)
        uint32_t poiDigWaitStartTick = 0u;
        uint16_t poiDigWaitX = 0u;
        uint16_t poiDigWaitY = 0u;
        // v29.0 A14-15: Safe Split-Push mini-raid squad without CTA
        uint32_t lastSplitPushTick = 0u;
        uint16_t splitRaidTags[3] = {};
        uint32_t splitRaidUntilTick = 0u;
        uint16_t splitTargetX = 0u;
        uint16_t splitTargetY = 0u;
        // v29.0 A14-17: Anti-bunker economic strangle state
        uint8_t repeatedPushStallCount = 0u;
        bool chokeStrangleActive = false;
        uint32_t chokeStrangleUntilTick = 0u;
        uint32_t chokeStrangleCooldownUntil = 0u;

        uint32_t threatLogTick = 0;
        uint16_t threatLogX = 0;
        uint16_t threatLogY = 0;
        uint16_t threatLogCreatureTag = 0;
        int threatLogSuppressed = 0;
        bool threatLogUsed = false;

        uint32_t defenderLogTick = 0;
        int defenderLogSuppressed = 0;
        bool defenderLogUsed = false;
        int fairCtaStartLosses = 0;
        int fairCtaStartKills = 0;
        // v29.0 A16-113: Immutable CTA origin kills/losses for honest CTA Combat Black-Box (not reset on rolling-cta)
        int ctaOriginLosses = 0;
        int ctaOriginKills = 0;
        // v30.0 Wave E20c-3: CTA Rally & Return-Transit tempo telemetry (0 static, reset in resetFairCtaState/syncMapState)
        uint16_t ctaMarchTag[16] = {};
        uint32_t ctaMarchStartTick[16] = {};
        uint32_t ctaMarchOwnTicks[16] = {};
        uint32_t ctaMarchLastTick[16] = {};
        uint32_t ctaRallyArrived = 0u;
        uint32_t ctaRallySumTicks = 0u;
        uint32_t ctaRallyMaxTicks = 0u;
        uint32_t ctaRallySlow240 = 0u;
        uint32_t ctaRallyOwnWasteSum = 0u;
        uint16_t retMarchTag[16] = {};
        uint32_t retMarchStartTick[16] = {};
        uint32_t retTransitLastPollTick = 0u;
        uint32_t retTransitArrived = 0u;
        uint32_t retTransitSumTicks = 0u;
        uint32_t retTransitMaxTicks = 0u;
        uint32_t retTransitSlow180 = 0u;
        // v29.0 A16-114 & A16-116: One-shot Heart HP milestones (75/50/25/10/0%) & safe match-end summary snapshot
        uint8_t heartMilestoneMask = 0;
        uint16_t summaryPlayerTag = 0;
        int lastSummaryHeartHpPct = 100;
        int lastSummaryArmy = 0;
        int lastSummaryAvgLv10 = 0;
        int lastSummaryKills = 0;
        int lastSummaryConv = 0;
        uint32_t ctaPeakEnemiesTick = 0;
        uint16_t ctaPeakEnemiesCount = 0;
        int ctaPeakKillsSnapshot = 0;

        // v12.3: Tactical patterns/style bias, trap alerts & rich context logging
        enum class StyleBias : uint8_t {
            Measured = 0,
            Aggressive = 1,
            Fortress = 2,
            Arcane = 3,
            Opportunist = 4
        };
        enum class TacticalPattern : uint8_t {
            ChokeControl = 0,
            ActivePressure = 1,
            FlankRecon = 2,
            RegroupRecover = 3,
            ResourcePush = 4
        };
        StyleBias styleBias = StyleBias::Measured;
        bool styleBiasInit = false;
        TacticalPattern activePattern = TacticalPattern::ChokeControl;
        uint32_t patternChangeTick = 0;
        bool patternLogged = false;
        int patternBaseLosses = 0;
        uint32_t lastE11ArchTuneLogTick = 0;
        uint32_t lastE12NonHeroTortDeferLogTick = 0;
        uint32_t lastE12TrollLeanLogTick = 0;
        uint32_t lastE12HornyHoldLogTick = 0;
        uint32_t lastE12MoodSkipLogTick = 0;
        // v31.0 Wave E13: 3P/4P Multi-Keeper FFA Brain state (0 static, auto-reset in syncMapState)
        bool mkModeLogged = false;
        uint8_t initialHostileKeepers = 0u;
        uint32_t lastMkVultureLogTick = 0u;
        uint32_t lastMkBswLogTick = 0u;
        uint32_t lastMkSpoilsLogTick = 0u;
        uint32_t lastMkCloserLogTick = 0u;

        uint32_t lastTrapAlertTick = 0;

        struct DecisionDomainSlot {
            uint32_t domainHash = 0;
            uint32_t lastTick = 0;
            uint32_t lastSig = 0;
            bool used = false;
        };
        DecisionDomainSlot decisionSlots[8] = {};

        int prevContextThreat = 0;
        uint32_t lastThreatSpikeTick = 0;
        bool prevContextPaydayRisk = false;
        uint32_t lastPaydayEventTick = 0;
        bool prevContextGoldLow = false;
        uint32_t lastGoldEventTick = 0;
        FocusKind prevLoggedFocus = FocusKind::None;
        uint32_t lastFocusShiftTick = 0;

        // v12.4: OutcomeTracker (self-reflection), FairOpponentProfiling & Dig Logistics
        struct OutcomeTracker {
            bool init = false;
            uint32_t windowStartTick = 0;
            int baseGoldMined = 0;
            int baseArea = 0;
            int baseResearched = 0;
            int baseManufactured = 0;
            int baseKills = 0;
            int baseLosses = 0;
            int baseRooms = 0;
            int spellsCastWindow = 0;
            int digDispatchesWindow = 0;
            int buildTimeoutsWindow = 0;
            int fortifyPlacedWindow = 0;
            int confEconomy = 0;
            int confDig = 0;
            int confBuild = 0;
            int confCombat = 0;
            int confSpell = 0;
            int confFortify = 0;
            uint8_t consecutiveDigStalls = 0;
            uint8_t consecutiveBadTrades = 0;
            uint8_t consecutiveBuildFails = 0;
            bool forcePatternReeval = false;
            const char *lastErrorTag = "none";
        } outcome;

        enum class OpponentProfile : uint8_t {
            Unknown = 0,
            Balanced = 1,
            EarlyRaider = 2,
            FlankTunneler = 3,
            TurtleFortifier = 4,
            ArcaneController = 5,
            HeavySiege = 6,
            EcoBoomer = 7
        };
        OpponentProfile opponentProfile = OpponentProfile::Unknown;
        int opponentConfidence = 0;
        uint32_t opponentChangeTick = 0;
        bool opponentLogged = false;
        uint8_t attackSectorMask = 0;
        uint32_t firstObservedAttackTick = 0;

        int lastDigTargetX = -1;
        int lastDigTargetY = -1;
        int digTargetStallCount = 0;

        // v12.5: CTA target blacklist, siege damage alarm, contextual hysteresis & threat log throttle
        struct CtaBlockedTarget {
            uint16_t x = 0;
            uint16_t y = 0;
            uint32_t expireTick = 0;
            uint8_t failCount = 0;
            bool used = false;
        };
        CtaBlockedTarget ctaBlockedTargets[8] = {};
        uint32_t ctaBlockedNext = 0;
        bool fairCtaIsDefense = false;

        int prevHeartHealth = 0;
        uint64_t prevRoomHealthSum = 0;
        int prevTrackedRooms = 0;
        int prevTrackedRoomSlabs = 0;
        struct TrackedRoomHealth {
            uint16_t tag = 0;
            int health = 0;
            uint16_t cx = 0;
            uint16_t cy = 0;
        };
        TrackedRoomHealth prevRoomHealth[64] = {};
        int prevRoomHealthCount = 0;
        bool siegeAlarmActive = false;
        uint32_t siegeAlarmUntilTick = 0;
        uint16_t siegeAlarmX = 0;
        uint16_t siegeAlarmY = 0;
        const char *siegeAlarmReason = "none";
        bool siegeAlarmLogSet = false;
        uint32_t lastSiegeAlarmLogTick = 0;

        // v13.1 Stage 1 state
        uint32_t lastArenaCombatEvacTick = 0;
        uint32_t arenaCombatEvacUntilTick = 0;
        bool lastRoleMicroWasLibrary = false;
        int prevImpCount = -1;
        uint32_t impLossWindowStartTick = 0;
        int impLossWindowCount = 0;
        uint32_t lastImpLossTick = 0;
        uint32_t impSpawnTicks[8] = {};
        uint32_t impSpawnTickNext = 0;
        bool impDisciplineSkipLogged = false;
        uint32_t lastImpDisciplineLogTick = 0;
        uint32_t lastRoomPocketCarveTick = 0;

        bool contextualModeInit = false;
        uint32_t lastContextualModeChangeTick = 0;
        bool threatLogLastFallback = false;
        uint32_t lastStalledTaskClearTick = 0;
        uint32_t lastAiRoomSaleTick = 0;

        // v13.5 state: real mining progress tracking, arena rotation, hand-hold watchdog,
        // Create Gold analytics, mana-cap expansion and periodic honest match analytics
        int taskAuditLastGoldMined = 0;
        uint32_t lastArenaRotateTick = 0;
        // v29.0 A16-132: Dedicated batch-swap timer (NEVER overwritten by solo-evac / warlocks-lv4-to-lib / grad-lv8!)
        uint32_t lastBatchSwapTick = 0;
        // v29.0 A16-136: Short 72t melee-entry lock during batch-for-warlocks so remaining 0x4C melee never
        // lets Black Knights refill the Pit before the Warlock pair enters (Bottleneck P3 L436->441, L625->631)!
        uint32_t warlockBatchLockUntilTick = 0;
        uint32_t pitSoloSinceTick[4] = {};
        uint16_t pitSoloRoomTag[4] = {};
        RecentEvacAttempt arenaRotateCooldowns[12];
        uint32_t arenaRotateCooldownNext = 0;
        uint32_t lastLowHpEvacTick = 0;
        RecentEvacAttempt lowHpEvacCooldowns[12];
        uint32_t lowHpEvacCooldownNext = 0;
        uint32_t lastManaExpandDigTick = 0;
        bool dupLibBlockLogSet = false;
        uint32_t lastDupLibBlockLogTick = 0;

        uint16_t handWatchTag = 0;
        uint32_t handWatchStartTick = 0;
        uint32_t handMaxHoldTicks = 0;
        int handForcedReleases = 0;
        bool handWatchLogSet = false;
        uint32_t lastHandWatchLogTick = 0;

        int createGoldCastCount = 0;
        int createGoldManaSpent = 0;
        int staleDigTasksCleared = 0;
        uint32_t lastOrphanDigPruneTick = 0;
        int arenaNoviceRotations = 0;
        uint32_t lastMatchAnalyticsTick = 0;
        bool matchAnalyticsLogged = false;

        // v13.6 state: impenetrable-rock BFS memory, Portal roster culling & wide breach tracking
        uint32_t blockedRockCoords[32] = {};
        uint32_t blockedRockNext = 0;
        uint32_t lastRosterCullTick = 0;
        int rosterCullCount = 0;
        uint32_t lastTempleSacrificeTick = 0;
        int templeSacrificeCount = 0;
        uint32_t lastPortalDigTick = 0;
        // v31.0 Wave N1-3: 8-slot exponential backoff (300 -> 900 -> 1800t) + in-progress streak tracker.
        int16_t failedNeutralDigX[8] = {};
        int16_t failedNeutralDigY[8] = {};
        uint32_t failedNeutralDigUntil[8] = {};
        uint8_t failedNeutralDigFails[8] = {};
        int failedNeutralDigNext = 0;
        int16_t lastNeutralInProgX = 0;
        int16_t lastNeutralInProgY = 0;
        uint32_t lastNeutralInProgTick = 0u;
        uint8_t lastNeutralInProgStreak = 0u;
        uint32_t lastProgressRejectLogTick = 0u;
        uint32_t lastHeroPocketGuardLogTick = 0u;
        uint32_t lastNeutralDedupLogTick = 0u;
        // v31.0 Wave N2-2: Unified Fair Map-Objective Planner (Short/Mid/Long Horizon arbiter, 0 maphack).
        struct ActiveObjective {
            uint16_t x = 0u;
            uint16_t y = 0u;
            uint8_t kind = 0u;      // StaticPoi::Kind (1..5), 6=SpecialBox, 7=NeutralCreature
            uint8_t horizon = 0u;   // 0=None, 1=Short, 2=Mid, 3=Long
            uint32_t lockUntilTick = 0u;
            uint8_t failCount = 0u;
            int verifiedHeroPwr = 0;
            uint8_t verifiedHeroCnt = 0u;
        };
        ActiveObjective activeObjective;
        uint32_t lastObjectiveEvalTick = 0u;
        uint32_t lastHeroPipelineGateLogTick = 0u;
        // v31.0 Wave N4-1/N4-3: Closed-Loop Sight of Evil LRU Intel Cache (16 slots, strict LRU by castTick, 0 nextIdx%)
        // + SightDanger offensive CTA avoidance zone (never blocks heartInDanger/backstab-defense/heartFinisherHold!).
        struct SightIntelSlot {
            uint16_t x = 0u;
            uint16_t y = 0u;
            uint32_t castTick = 0u;
            uint8_t kind = 0u;       // 1=Combat/Beam/DoorSniper, 2=PreBridge/Route, 3=PreDig/Poi, 4=Contact, 5=Sweep/Sector
            uint8_t sawEnemies = 0u;
            int enemyPower = 0;
            uint8_t sawNeutrals = 0u;
            uint8_t sawSpecials = 0u;
            uint8_t sawLiquid = 0u;
            uint8_t sawRock = 0u;
            uint8_t actionTaken = 0u;
            bool used = false;
        };
        SightIntelSlot sightIntel[16] = {};
        uint16_t sightDangerX = 0u;
        uint16_t sightDangerY = 0u;
        int sightDangerPower = 0;
        uint32_t sightDangerUntilTick = 0u;
        uint32_t lastSightDedupLogTick = 0u;
        uint32_t lastDeepSectorSightTick = 0u;
        // v24.2 + v26.0 Elite Creature Pattern State (bits 0..8: Almeric, Knud, Bane, Furnace, Gervaise, Dominique, Kaleb, Zachariah, Bloz)
        uint16_t eliteAttractedMask = 0;
        uint8_t activeElitePattern = 0;      // 0=none, 1..5=5x5+4corners, 6=Dominique, 7=Kaleb, 8=Zachariah, 9=Bloz
        uint8_t eliteBaseRoomType = 0;
        uint8_t eliteCornerRoomType = 0;
        uint16_t eliteBaseRoomTag = 0;
        uint32_t elitePatternStartTick = 0;
        uint32_t eliteFlagDetectedTick = 0;
        uint32_t eliteTeardownStartTick = 0;
        uint8_t eliteTileCount = 0;
        bool eliteRestoreToBase = true;
        uint8_t eliteCornerX[24] = {};
        uint8_t eliteCornerY[24] = {};
        uint8_t portalScoutQuadIdx = 0;
        int wideBreachCount = 0;
        int observedEnemyFortCount = 0;
        bool rosterCullInitLogged = false;
        int pendingPortalDismissals = 0;
        uint32_t pendingPortalDismissalUntilTick = 0;

        // v13.7 state: SightOfEvil stale-contact rotation
        uint16_t lastSightTargetX = 0;
        uint16_t lastSightTargetY = 0;
        uint8_t sameSightTargetStreak = 0;

        // v14.0 Stage 1 state: burst-wave drop, offensive closer, tactical doors & graveyard corpses
        uint32_t lastBurstDropTick = 0;
        bool burstDropLogSet = false;
        uint32_t lastBurstDropLogTick = 0;
        uint32_t lastCadExtLogTick = 0;
        uint32_t lastCadEndTick = 0;
        uint32_t lastRoleDropLogTick = 0;
        uint16_t lastCtaDoorTag = 0;
        int lastCtaDoorHp = 0;
        uint32_t hornyBankStartTick = 0;
        int hornyBankStartMana = 0;
        uint32_t hornyBankCooldownUntilTick = 0;
        uint32_t lastCombatSightTick = 0;
        uint32_t lastKiteBackTick = 0;
        uint32_t lastPeelDropTick = 0;
        uint16_t lastRollingCtaX = 0;
        uint16_t lastRollingCtaY = 0;
        int burstDropCount = 0;
        uint32_t lastFlankDigTick = 0;
        uint32_t lastKillzoneFlankDigTick = 0;
        uint8_t flankDigSideToggle = 0;
        int16_t flankCommitX = -1;
        int16_t flankCommitY = -1;
        int flankDigCount = 0;
        uint32_t lastTacticalDoorTick = 0;
        int doorLockActions = 0;
        RecentEvacAttempt tacticalDoorCooldowns[16];
        uint32_t tacticalDoorCooldownNext = 0;
        uint32_t lastGraveyardSweepTick = 0;
        RecentEvacAttempt corpseCooldowns[12];
        uint32_t corpseCooldownNext = 0;
        RecentImpMove corpseImpCooldowns[8];
        int corpseDispatches = 0;

        // v14.0 Stage 2 state: dig danger-zone memory to prevent Imp meatgrinder loops
        struct DigDangerZone {
            uint16_t x = 0;
            uint16_t y = 0;
            uint32_t untilTick = 0;
        };
        DigDangerZone digDangerZones[8];
        uint8_t digDangerNext = 0;
        int digDangerUntagged = 0;
        struct RecentUntagSpot {
            int16_t x = 0;
            int16_t y = 0;
            uint32_t tick = 0;
        } lastUntagSpots[4];
        uint8_t lastUntagSpotNext = 0;

        // v14.0 Stage 3 state: forward Treasury, rolling CTA & active prisoner hauling
        uint32_t lastForwardTreasuryTick = 0;
        int forwardTreasuryBuilt = 0;
        uint8_t rollingCtaAdvances = 0;
        uint32_t lastPrisonerHaulTick = 0;
        RecentEvacAttempt prisonerHaulCooldowns[12];
        uint32_t prisonerHaulCooldownNext = 0;
        RecentImpMove prisonerImpCooldowns[16];
        int prisonerHaulDispatches = 0;
        uint32_t lastImprisonStateChangeTick = 0;

        // v14.1 state: proactive fair bridge building
        uint32_t lastBridgeBuildTick = 0;
        uint32_t lastNewBridgeStartTick = 0;
        uint32_t lastShorePierceTick = 0;
        uint8_t shorePiercesBuilt = 0;
        // v31.0 Wave N3-2: Sectoral shore-dock cap (max 1 dock per 10x10 coastal sector — kills 24x Clover spam!)
        uint16_t shoreDockCoordsX[8] = {};
        uint16_t shoreDockCoordsY[8] = {};
        uint8_t shoreDockCount = 0u;
        int bridgesBuiltSlabs = 0;
        int islandBridgeBuiltSlabs = 0;

        // v17.0 state: Pro PvP combat unit micro (pull-out, ranged kiting, tank sniper-drop, proxy-drop, re-engage)
        uint32_t lastCombatMicroTick = 0;
        uint32_t lastDefensiveMicroTick = 0;
        uint32_t taskAuditLastGoldTick = 0;
        RecentEvacAttempt combatMicroCooldowns[64];
        uint32_t combatMicroCooldownNext = 0;
        // v30.0 Wave E14-1: Unified Slap-Drop shield LRU ring + throttled E14 telemetry ticks (0 static)
        RecentEvacAttempt slapProtectCooldowns[16] = {};
        uint32_t slapProtectCooldownNext = 0u;
        uint32_t lastE14SlapShieldLogTick = 0u;
        uint32_t lastE14AntiTrickleLogTick = 0u;
        uint32_t lastE14RecovHoldLogTick = 0u;
        uint32_t lastE14LockSyncLogTick = 0u;
        uint32_t lastE14XmodSyncLogTick = 0u;
        uint32_t lastE14HaulShieldLogTick = 0u;
        uint32_t lastE14MistressGuardLogTick = 0u;
        uint32_t lastE14CannonSafeLogTick = 0u;
        uint32_t lastE14CascadeSplitLogTick = 0u;
        int combatMicroPullOuts = 0;
        int combatMicroKites = 0;
        int combatMicroDrops = 0;

        // v18.0/v21.0 "Twelve Keepers": 12 deterministic pro-viable strategic archetypes
        enum class KeeperArchetype : uint8_t {
            TempoAggressor = 0,  // Early 2nd Portal, fast CombatPit, wave proxy-drops, surface-area breach
            DarkInquisitor = 1,  // Fast Prison -> TortureRoom, heals starving prisoners, own-tile capture fights
            Trapmaster = 2,      // Early Workshop, Freeze+Lightning+Sentry killboxes, Killbox Bait Lure CTA
            ArcaneOverlord = 3,  // Heavy Library + Lv4 teleport imps, Chicken/Turncoat/Inferno + caster preserve
            BloodWarlord = 4,    // CombatPit + Graveyard veteran snowball, Lv4+ elite preservation, PowerWindow push
            ShadowRaider = 5,    // Multi-prong guerilla: flank digs, imp room raids, VIP execute picks
            Deprecated_Unused6 = 6, // Removed in v29.0 A14-0b (formerly NecroLord) - slot preserved for enum stability
            IronBastion = 7,     // Fortified Steel/Magic doors + Temple mana + tactical-door cutoffs + Horny push
            CrimsonAssassin = 8, // TortureRoom Mistresses, surgical VIP sniper-drops, Chicken+Bolt executes, Proxy Hatchery
            PyroDespot = 9,      // Inferno AoE wipes, Fireburst trap batteries, StoneBridge lava pushes & bridge-lava-drop
            GoldenTycoon = 10,   // Macro economy boom: 14+ imps, fast work-slaps, 2x CombatPit, Temple & rich army swarm
            SiegeBreaker = 11,   // Anti-bunker multi-prong: Shadow Flank Dig + Surface Area Breach + Tremor + Imp raids
            // v29.0 Block A8 "Sixteen Keepers (4x4)": 4 new pro-viable archetypes
            JuggernautTide = 12, // Heavy melee steamroller: Black Knight + Bile Demon + Portal culling + 2x Pit + Heal ROI
            DarkTemplar = 13,    // Early 5x5 Temple + Dark Angels + Prayer Mana Engine + Horny push
            HeroCrusader = 14,   // Early Prison+Torture Hero farmer: Monks/Wizards/Knights + Prison-Heal + Capture Snowball
            RiftTactician = 15,  // Mobility/Island master: bridges + 4-5 Lv4 Teleport Imps + Portals + Flank/Vulture raids
        };
        KeeperArchetype archetype = KeeperArchetype::TempoAggressor;
        uint8_t midgameGambit = 0;   // 0=Balanced, 1=EarlyTempoSpike, 2=FlankVectorShift, 3=MagicFortressShift
        bool archetypeInitialized = false;
        bool archetypePivoted = false;
        // v29.0 Stage 3 (Block B #1 Flagship): Two-Stage Budget-Tiered Archetypes (0% dupes!) + Portal Species Math
        enum class OpeningBranch : uint8_t {
            LibToPit = 0,
            PitToLib = 1,
            LibToTrainWksp = 2,
        };
        enum class EconomyTier : uint8_t {
            Poor = 0,
            Mid = 1,
            Rich = 2,
        };
        OpeningBranch openingBranch = OpeningBranch::LibToPit;
        EconomyTier economyTier = EconomyTier::Mid;
        bool phase2Specialized = false;
        bool strictFogTierUpgraded = false;
        uint32_t archSeedSaved = 0;
        uint8_t archPlayerSlot = 0;
        uint32_t lastSpecEvalTick = 0;
        uint32_t lastImpTrainTick = 0;
        uint32_t lastSurfaceBreachTick = 0;
        uint32_t lastProxyHatcheryTick = 0;
        uint32_t lastImpRaidTick = 0;
        uint32_t lastShadowFlankTick = 0;
        int impLv4TrainDispatches = 0;
        int surfaceBreachCount = 0;
        int baitRetreatCount = 0;
        int proxyHatcheriesBuilt = 0;
        int impRoomRaids = 0;
        int shadowFlankDigs = 0;
        // v22.2: Grandmaster Tempo, Anti-Spam Inferno/Tremor, Wall-Breach Tremor & Two-Stage Dark Angel Temple
        uint32_t lastInfernoCastTick = 0;
        uint32_t lastTremorCastTick = 0;
        uint32_t lastBreachTremorTick = 0;
        bool lastBreachDugZero = false;
        int16_t lastBreachWallX = -1;
        int16_t lastBreachWallY = -1;
        int16_t pendingBreachDigX = -1;
        int16_t pendingBreachDigY = -1;
        uint32_t pendingBreachDigTick = 0;
        uint32_t lastProactiveCtaTick = 0;
        uint32_t lastCtaRecenterTick = 0;
        int breachTremorCount = 0;
        int proactiveCtaCount = 0;

        // v19.0/v21.0 Unified Tactical Synergy Engine: single cohesive strategic->tactical->micro
        // profile recomputed from already-cached state (0 extra map scans, 100% fair visGrid).
        struct SynergyProfile {
            int trapKillboxWeight = 0;      // 0..100: Trapmaster / IronBastion / FortifiedEngineer / vs EarlyRaider
            int captureWeight = 0;          // 0..100: DarkInquisitor / active Prison+Torture conversion engine
            int casterPreserveWeight = 0;   // 0..100: ArcaneOverlord / ArcaneResearch / caster-heavy roster
            int tempoBlitzWeight = 0;       // 0..100: TempoAggressor / EarlyPressure / PowerWindow / vs EcoBoomer
            int veteranSnowballWeight = 0;  // 0..100: BloodWarlord / high-level elite snowball & preservation
            int guerillaRaidWeight = 0;     // 0..100: ShadowRaider / SiegeBreaker / multi-prong raids & flanks
            int necroWeight = 0;            // 0..100: NecroLord / Graveyard Vampires + Skeleton attrition
            int bastionWeight = 0;          // 0..100: IronBastion / layered doors + Temple + Horny endgame
            int assassinWeight = 0;         // 0..100: CrimsonAssassin / surgical VIP sniper-drops & Chicken+Bolt
            int pyroWeight = 0;             // 0..100: PyroDespot / Inferno AoE + Fireburst traps + lava bridges
            int tycoonWeight = 0;           // 0..100: GoldenTycoon / macro imp boom + 2x Pit + Temple swarm
            int siegeWeight = 0;            // 0..100: SiegeBreaker / anti-bunker multi-angle breach + Tremor
            int juggernautWeight = 0;       // 0..100: JuggernautTide / BlackKnight+BileDemon heavy melee steamroller
            int templarWeight = 0;          // 0..100: DarkTemplar / early Temple + Dark Angels + Horny prayer engine
            int crusaderWeight = 0;         // 0..100: HeroCrusader / early Prison+Torture Hero conversion snowball
            int riftWeight = 0;             // 0..100: RiftTactician / bridges + Teleport Imps + multi-portal flanks
            int antiCasterFocus = 0;        // 0..100: Counter vs ArcaneController backline
            int flankBreachBias = 0;        // 0..100: Multi-angle pressure vs TurtleFortifier / Tempo / Raider / Siege
            bool captureModeActive = false; // True when Prison has free capacity & capture synergy is active
        };
        SynergyProfile synergy;
        // Control-Spell -> Punish-Drop 90-tick micro burst window (Turncoat / Chicken / Tremor)
        uint32_t lastControlSpellTick = 0;
        int16_t controlSpellX = 0;
        int16_t controlSpellY = 0;
        uint8_t controlSpellId = 0;
        uint32_t lastSynergyLogTick = 0;
        bool synergyLogged = false;
        int lastDominantSynergy = -1;
        // v19.5 Pro Work-Slap Haste & Post-Skirmish Frontline Imp Claim state
        uint32_t lastWorkSlapTick = 0;
        uint32_t lastImpRallyTick = 0;
        uint32_t lastNearbyGoldMineTick = 0;
        int workSlapCount = 0;
        uint32_t lastFrontlineClaimTick = 0;
        int frontlineClaimCount = 0;
        uint32_t lastFightAnchorTick = 0;
        int16_t lastFightAnchorX = 0;
        int16_t lastFightAnchorY = 0;
        // v21.1: 8-slot prospect-target cooldown (eliminates 15-34x A<->B unreachable corner dig loops!)
        RecentEvacAttempt failedProspectTargets[8];
        uint32_t failedProspectNext = 0;

        // v15.0 Phase 1 + v26.0: per-tick caches (explicitly invalidated on any world mutation)
        RoomInventory cachedRoomInv;
        uint32_t cachedRoomInvTick = 0;
        bool cachedRoomInvValid = false;
        PlayerEconomyStats cachedEcoStats;
        uint32_t cachedEcoStatsTick = 0;
        bool cachedEcoStatsValid = false;
        std::vector<uint8_t> cachedOpenGrid;
        int cachedOpenGridW = 0;
        int cachedOpenGridH = 0;
        uint32_t cachedOpenGridTick = 0;
        bool cachedOpenGridValid = false;
        std::vector<uint8_t> cachedHeartConnGrid;
        int cachedHeartConnW = 0;
        int cachedHeartConnH = 0;
        uint32_t cachedHeartConnTick = 0;
        bool cachedHeartConnValid = false;
        bool cachedHeartConnBlockDoors = true;
        // v29.0 Stage 2 (#37): Reusable BFS scratch buffers (eliminates per-call heap churn & deque allocs!).
        std::vector<int32_t> bfsParentScratch;
        std::vector<int16_t> bfsDistScratch;
        std::vector<uint8_t> bfsMarkScratch;
        std::vector<uint8_t> bfsMarkScratch2;
        std::vector<int> bfsQueueScratch;
        std::vector<int> heartConnQueueScratch;
        // v30.0 Wave E18-1: Unified flat uint8_t CachedWalkField SSOT (0 heap allocs per tick after init, 0 static)
        struct CachedWalkField {
            static constexpr uint8_t kInf = 255u;
            std::vector<uint8_t> dist;
            int originX = -1;
            int originY = -1;
            int minX = 0;
            int minY = 0;
            int spanW = 0;
            int spanH = 0;
            int maxSteps = 24;
            uint32_t builtTick = 0u;
            uint32_t ttlTicks = 20u;
            bool valid = false;

            inline void invalidate() {
                valid = false;
            }
            inline bool isFresh(int ox, int oy, uint32_t tick, int maxOriginShift = 2) const {
                if (!valid || dist.empty() || spanW <= 0 || spanH <= 0) return false;
                if (tick < builtTick || (tick - builtTick) >= ttlTicks) return false;
                return std::max(std::abs(ox - originX), std::abs(oy - originY)) <= maxOriginShift;
            }
            inline uint8_t sample(int tx, int ty) const {
                if (!valid) return kInf;
                int lx = tx - minX;
                int ly = ty - minY;
                if (lx < 0 || ly < 0 || lx >= spanW || ly >= spanH) return kInf;
                return dist[(size_t) ly * (size_t) spanW + (size_t) lx];
            }
        };
        CachedWalkField fightWalkField;
        CachedWalkField threatWalkField;
        CachedWalkField ctaWalkField;
        CachedWalkField heartWalkField;
        std::vector<int> walkFieldQueueScratch;
        uint32_t cachedLibStatusTick = 0;
        bool cachedLibStatusValid = false;
        bool cachedHasFreeBookSlot = false;
        int cachedPendingResearch = 0;
        // v29.0 A4-1 (Tech #6): Per-player per-tick caches moved out of global statics for 100% MP/SaveLoad safety!
        uint32_t cachedResPitTick = 0xFFFFFFFFu;
        bool cachedResUsablePit = false;
        int cachedResTotalWarlocks = 0;
        uint32_t cachedReserveActiveTick = 0xFFFFFFFFu;
        bool cachedReserveActiveVal = false;
        // v29.0 A4-1 (#46, #49, #50, #55): Anti-drop-stun, pull-out throttle, Deathball detector & pitEvac CD
        bool enemyDeathballDetected = false;
        uint32_t enemyDeathballSeenTick = 0;
        uint32_t lastPullOutTick = 0;
        uint32_t lastArenaEvacBurstTick = 0;
        uint32_t lastDropStunHealSkipLogTick = 0u;
        // v31.0 Wave E10a-1 ([V30-06a]): 15-tick cache for findFurthestSafeOwnFrontierTileToward() SSOT
        uint32_t cachedFrontierTick = 0u;
        uint16_t cachedFrontierGoalX = 0u;
        uint16_t cachedFrontierGoalY = 0u;
        int16_t cachedFrontierX = -1;
        int16_t cachedFrontierY = -1;
        uint16_t cachedFrontierWalkDist = 0xFFFFu;
        RecentEvacAttempt sniperDropImmunity[32];
        uint32_t sniperDropImmunityNext = 0;
        uint32_t lastLastStandCtaTick = 0;
        // v29.0 A4-2 (#60, #61, #63) + A9-1: Unified ActiveAttackRouteOrder + Dial's 32-Bucket WeightedNavGrid scratches
        struct AttackRouteOrder {
            bool active = false;
            bool reconDone = false;
            bool hasLiquidAhead = false;
            uint16_t goalX = 0;
            uint16_t goalY = 0;
            uint8_t obstacleKind = 0;  // 0=None, 1=Fog, 2=Earth, 3=Liquid, 4=Door
            uint16_t breachX = 0;
            uint16_t breachY = 0;
            uint32_t createdTick = 0;
            // v31.0 Wave N3-1: First 1..4 liquid tiles along Dijkstra 2D path (from own shore toward goal)
            uint16_t bridgeWaypointsX[4] = {};
            uint16_t bridgeWaypointsY[4] = {};
            uint8_t bridgeWaypointCount = 0u;
        } routeOrder;
        void clearRouteOrder() {
            routeOrder = AttackRouteOrder{};
        }
        std::vector<uint16_t> navCostScratch;
        std::vector<int32_t> navParentScratch;
        std::vector<int> navBuckets[32];
        std::vector<int> digBuckets[32];
        uint32_t lastNavGridTick = 0;
        // v29.0 A4-3 (#67): In-Match Killzone Memory (up to 4 fortified choke killzones) + Unified StrategicPosture
        struct FortifiedKillzone {
            uint16_t x = 0;
            uint16_t y = 0;
            uint32_t untilTick = 0;
            uint8_t fails = 0;
        } killzones[4];
        enum class StrategicPosture : uint8_t {
            AttritionStrangle = 0,
            GreedScaleBoom = 1,
            DesperateTimingAllIn = 2,
            SurgicalKillPush = 3,
            AsymmetricGuerrilla = 4,
            SurvivalFortress = 5,
        };
        StrategicPosture posture = StrategicPosture::AttritionStrangle;
        uint32_t lastPostureEvalTick = 0;
        uint32_t lastPostureChangeTick = 0;

        // v27.0 Wave 1: CAD low-HP debounce + Pre-Payday Training unload throttle + BeliefBlackboard
        uint32_t cadLowHpSinceTick = 0;
        uint32_t lastPrePaydayUnloadTick = 0;
        // v29.0 Block A6 state (strictly per-player in PlayerTactics — 0 global static caches!)
        int assaultBridgeBuiltSlabs = 0;
        uint32_t lastDigFerryTick = 0;
        uint32_t lastImpClaimFerryTick = 0u;
        uint32_t lastVolleyDropTick = 0;
        uint32_t lastTurncoatTick = 0;
        uint16_t lastTurncoatTargetTag = 0;
        uint32_t lastKillProgressTick = 0;
        uint32_t lastKillProgressCount = 0;
        uint32_t recentAttackerTick[16] = {};
        uint32_t backstabDefenseUntilTick = 0;
        uint16_t backstabTargetX = 0;
        uint16_t backstabTargetY = 0;
        // v30.0 Wave E17: Lair-Ambush-Before-Heart, Treasury idle evict & flank-skip throttles (all reset on clearAllAiState!)
        uint32_t lairAmbushUntilTick = 0u;
        uint32_t lairAmbushCooldownUntil = 0u;
        uint16_t lairAmbushRoomTag = 0u;
        uint32_t lastTreasuryEvictTick = 0u;
        uint32_t lastE17FlankSkipLogTick = 0u;
        uint32_t captureSnowballPauseUntilTick = 0;
        uint32_t captureSnowballCooldownUntilTick = 0;
        uint32_t elasticLowHpSinceTick = 0;

        // v29.0 Block A7 + A9 + A10 state (strictly per-player in PlayerTactics — 0 global static caches!)
        uint32_t lastArenaScanTick = 0;
        uint32_t lastSpectatorHealTick = 0;
        uint16_t arenaReadyReturnTags[16] = {};
        uint32_t arenaReadyReturnTick[16] = {};
        uint8_t arenaReadyReturnNext = 0;
        RecentEvacAttempt spectatorHealPending[8];
        uint32_t spectatorHealPendingNext = 0;
        RecentEvacAttempt needyHoldSince[16];
        uint32_t needyHoldSinceNext = 0;
        struct ImpStuckTrack {
            uint16_t tag = 0;
            int16_t x = 0;
            int16_t y = 0;
            uint32_t sinceTick = 0;
        } impStuck[8];
        uint32_t lastStuckImpCheckTick = 0;
        struct DamagedRoomSnap {
            uint16_t roomTag = 0;
            uint8_t roomType = 0;
            int16_t minX = 0;
            int16_t minY = 0;
            int16_t maxX = 0;
            int16_t maxY = 0;
            uint16_t peakSlabs = 0;
            uint32_t lastDamagedTick = 0;
        } damagedRooms[8];
        struct VisibleHostileDevice {
            uint16_t tag = 0;
            int16_t x = 0;
            int16_t y = 0;
            uint8_t kind = 0;    // 1=CTrap, 2=MagicDoor
            uint8_t typeId = 0;
            uint8_t range = 0;
        } visHostileDevices[16];
        uint8_t visHostileDeviceCount = 0;
        struct FiringDangerZone {
            uint16_t sourceTag = 0;
            int16_t x = 0;
            int16_t y = 0;
            uint8_t radius = 0;
            uint32_t untilTick = 0;
        } firingZones[12];
        uint8_t firingZoneNext = 0;
        struct BodyRetryTrack {
            uint16_t tag = 0;
            uint8_t attempts = 0;
            uint32_t lastTick = 0;
        } bodyRetries[16];
        uint8_t bodyRetryNext = 0;
        uint32_t lastTurretAssaultTick = 0;
        uint32_t nextTurretAssaultTick = 0;
        struct TurretAssaultTrack {
            uint16_t tag = 0;
            uint8_t attempts = 0;
            uint32_t lastTick = 0;
        } turretAssaults[8];
        uint8_t turretAssaultNext = 0;
        uint32_t lastDynImpUntagTick = 0;
        uint32_t lastHeroSnapDropTick = 0;
        uint32_t lastCombatHealTick = 0;
        uint16_t lastCombatHealTag = 0;
        RecentEvacAttempt combatHealCooldowns[16];
        uint32_t combatHealCooldownNext = 0;
        uint32_t brokeDroughtSinceTick = 0;
        uint32_t lastRearLibTick = 0;
        int capturedRoomsSoldCount = 0;
        int8_t elimLockEnemyIdx = -1;
        uint32_t elimLockUntilTick = 0;
        uint32_t creepClaimUntilTick = 0;
        int16_t creepClaimX = 0;
        int16_t creepClaimY = 0;
        uint32_t lastCreepClaimImpTick = 0;
        uint32_t lastHunterSightTick = 0;

        struct VisibleEnemySnap {
            uint16_t tag = 0;
            uint16_t ownerTag = 0;
            uint16_t x = 0;
            uint16_t y = 0;
            uint8_t level = 0;
            uint8_t hpPct = 100;
            uint8_t typeId = 0;
            uint8_t flags = 0;  // bit 0=worker, bit 1=reaper
            int power = 0;
        };

        struct BeliefBlackboard {
            uint32_t tick = 0;
            bool dirtyUnits = true;
            bool dirtyRooms = true;
            bool dirtyVis = true;
            int livingCombatCount = 0;
            int ownCombatPower = 0;
            int avgCombatLevelX10 = 10;
            int visibleEnemyCount = 0;
            int visibleEnemyPower = 0;
            int nearestEnemyHeartDistSq = INT32_MAX;
            uint16_t nearestEnemyX = 0;
            uint16_t nearestEnemyY = 0;
            int visibleEnemySnapCount = 0;
            VisibleEnemySnap visibleEnemies[48];

            void markDirty(bool units = true, bool rooms = true, bool vis = false) {
                if (units) dirtyUnits = true;
                if (rooms) dirtyRooms = true;
                if (vis) dirtyVis = true;
            }
        } blackboard;

        // v27.0 Wave 2: Coordinate-free Map Passport (0 POI coordinates! Strictly Skirmish preview traits)
        struct MapPassport {
            bool computed = false;
            int mapW = 0;
            int mapH = 0;
            int playerCount = 2;
            int lavaWaterRatioPct = 0;
            int opennessPct = 0;
            bool hasLava = false;
            bool startsWithPortal = false;
            bool isIslandMap = false;
            bool isCrampedMap = false;
        } passport;

        // v28.0 Phase F2 (#11, #12, #13): SafeEconomyBudget + SmartGemCap + AttackReadiness cache
        struct BriefingGoldVein {
            uint16_t x = 0;
            uint16_t y = 0;
            bool isGem = false;
            bool ownHalf = false;
            int initGold = 4000;
        };
        std::vector<BriefingGoldVein> briefingGoldVeins;
        bool safeEcoComputed = false;
        bool hasSafeGem = false;
        bool safeEcoDeficitMode = false;
        int safeGoldRemaining = 0;
        int contestedGoldRemaining = 0;
        int safePaydayRunwayTenths = 60;  // 6.0 Payday default before first scan
        uint32_t lastSafeEcoTick = 0;

        int gemStopCap = 65000;
        int gemResumeFloor = 42000;
        bool gemMiningPaused = false;

        uint32_t attackReadyCacheTick = 0;
        bool attackReadyCacheValid = false;
        int attackReadyTop6LvTenths = 10;
        int attackReadyLv4Plus = 0;
        int attackReadyTargetTenths = 40;
        bool attackReadyPowerSpike = false;
        bool attackReady80Pct = false;
        bool attackReadyHasHeal = false;

        // v28.0 Phase F8: HeroFarmEval per-tick cache, opening Library hold tracker & dominantRush stuck guard
        uint32_t heroFarmCacheTick = 0;
        bool heroFarmCacheValid = false;
        bool heroFarmCacheSeen = false;
        bool heroFarmCacheCapture = false;
        bool heroFarmCacheKill = false;
        bool heroFarmCacheHardRush = false;
        int heroFarmCacheMelee = 0;
        int heroFarmCacheRanged = 0;
        uint32_t openLibHoldStartTick = 0;
        int openLibHoldStartMoney = 0;
        bool openLibHoldExpired = false;
        int dominantRushStuckSinceTick = -1;
        // v28.0 Phase F9 (#43 & #51): 6-step rolling-cta anti-orbit history + per-player log throttling
        uint16_t recentRollingCtaX[6] = {};
        uint16_t recentRollingCtaY[6] = {};
        uint8_t recentRollingCtaCount = 0;
        uint8_t recentRollingCtaNext = 0;
        int bestRollingDistToGoal = INT32_MAX;
        uint8_t rollingNoProgressSteps = 0;
        uint16_t rollingGoalX = 0;
        uint16_t rollingGoalY = 0;
        uint32_t roomBlockLoggedMask = 0u;
        uint32_t lastRetreatNoneLogTick = 0u;

        // v27.0 Wave 2 + Audit Fixes (2.1-2.4): Fair 2x2-block integer Influence Maps
        // Separate rawVuln (persistent 2100t memory) vs net vulnerability (rawVuln - 0.65*threat) so Pass 3 never erases memory!
        struct InfluenceMaps {
            static constexpr int kMaxDim = 64;
            static constexpr int kMaxCells = kMaxDim * kMaxDim;
            bool valid = false;
            int gridW = 0;
            int gridH = 0;
            uint32_t lastUpdateTick = 0;
            int16_t threat[kMaxCells] = {};
            int16_t rawVuln[kMaxCells] = {};
            int16_t vulnerability[kMaxCells] = {};
            uint32_t lastThreatTick[kMaxCells] = {};
            uint32_t lastSeenTick[kMaxCells] = {};
            uint8_t memoryKind[kMaxCells] = {};  // bit0=unit threat (720t), bit1=struct defense (2100t), bit2=room vuln (2100t)
            uint16_t bestFlankX = 0;
            uint16_t bestFlankY = 0;
            int bestFlankScore = 0;
        } influence;

        // v27.0 Wave 2: Unified Veto Hierarchy (Survival > Gambit > TempoMode > Archetype),
        // 3-Phase Midgame Gambits + 1x Gambit-Pivot + Lanchester Anti-Stalemate + Breach Orchestrator
        enum class TacticalPriority : uint8_t {
            ArchetypeBias = 0,
            TempoMode = 1,
            GambitExecution = 2,
            SurvivalSiege = 3
        };
        enum class TempoModeKind : uint8_t {
            Balanced = 0,
            StrangleMapControl = 1,
            TimingPush = 2,
            AsymmetricRisk = 3,
            ExposedRear = 4
        };
        enum class GambitKind : uint8_t {
            ElitePowerSpike = 0,
            EarlyTempoSpike = 1,
            FlankVectorShift = 2,
            MagicFortressShift = 3
        };
        enum class GambitPhase : uint8_t {
            Prep = 0,
            Trigger = 1,
            Execute = 2,
            Completed = 3
        };

        TacticalPriority activePriority = TacticalPriority::ArchetypeBias;
        TempoModeKind activeTempoMode = TempoModeKind::Balanced;
        bool gambitInitialized = false;
        GambitKind activeGambit = GambitKind::ElitePowerSpike;
        GambitPhase activeGambitPhase = GambitPhase::Prep;
        bool gambitPivoted = false;
        uint32_t gambitPhaseStartTick = 0;
        uint32_t lastMajorAttackTick = 0;
        bool lanchesterHoldActive = false;
        bool stalemateBreakActive = false;

        // Feint & Pincer Breach state (strictly 1-CTA safe, requires army >= 15)
        bool feintActive = false;
        bool breachCtaDispatching = false;
        uint32_t feintStartTick = 0;
        uint32_t lastFeintTick = 0;
        uint16_t feintFrontX = 0;
        uint16_t feintFrontY = 0;
        uint16_t feintFlankX = 0;
        uint16_t feintFlankY = 0;

        // Horny Spearhead Breach state (own-tile summon -> dynamic door-down/200t CTA launch)
        bool hornySpearheadActive = false;
        uint32_t hornySpearheadStartTick = 0;
        uint16_t hornySpearheadX = 0;
        uint16_t hornySpearheadY = 0;
    };

    struct HumanTelemetryState {
        bool snapshotLogged = false;
        uint32_t lastSnapshotTick = 0;
        int prevArmyCount = -1;
        int totalLosses = 0;
        bool prevFighting = false;
        int prevPhase = -1;

        bool pendingRoom = false;
        bool pendingIsSell = false;
        int pendingRoomType = 0;
        int pendingSlabs = 0;
        int pendingX = 0;
        int pendingY = 0;
        uint32_t pendingLastTick = 0;

        bool pendingDig = false;
        bool pendingDigIsUntag = false;
        int pendingDigCount = 0;
        int pendingDigX = 0;
        int pendingDigY = 0;
        uint32_t pendingDigLastTick = 0;

        bool goldFlowInit = false;
        int goldFlowSampleMoney = 0;
        uint32_t goldFlowSampleTick = 0;
        int goldNetPer300Ticks = 0;
        uint16_t loggedRoomMilestonesMask = 0;

        // v12.1 Stage 1: native progression & action telemetry
        int prevResearched = -1;
        int prevManufactured = -1;
        int prevPayDayTime = -1;
        int prevKills = -1;
        int prevConverted = -1;
        bool prevCtaActive = false;
        uint16_t prevPossessed = 0;

        bool statWindowInit = false;
        uint32_t statWindowTick = 0;
        int statWindowBaseMined = 0;
        int statWindowBaseSpent = 0;
        int goldMinedWindow = 0;
        int moneySpentWindow = 0;

        int handPickups = 0;
        int handDrops = 0;
        int slapCount = 0;
        uint32_t lastHandLogTick = 0;
        uint32_t lastSlapLogTick = 0;
        uint32_t lastDropActionTick = 0;
        int sameTickDropIndex = 0;

        // v12.3: Context transitions for player_telemetry
        bool prevGoldLow = false;
        uint32_t lastGoldEventTick = 0;
        bool prevPaydayRisk = false;
        uint32_t lastPaydayRiskTick = 0;
        bool prevHpLow = false;
        uint32_t lastHpDropTick = 0;
        bool prevManaSurplus = false;
        uint32_t lastManaSurplusTick = 0;

        // v12.4: Interval deltas, room-targeted drops & fortification sales
        bool prevSnapDeltaInit = false;
        int prevSnapGold = 0;
        int prevSnapArea = 0;
        int prevSnapKills = 0;
        int prevSnapLosses = 0;
        int dropsToTrain = 0;
        int dropsToResearch = 0;
        int dropsToWorkshop = 0;
        int dropsToTorture = 0;
        int doorsSold = 0;
        int trapsSold = 0;
    };

    struct RoomOwnerRecord {
        uint16_t roomTagId = 0;
        uint8_t typeId = 0;
        uint16_t initialOwnerId = 0;
        uint16_t lastOwnerId = 0;
        bool captured = false;
        uint32_t capturedAtTick = 0;
        bool seenInScan = false;
    };

    struct AiState {
        std::wstring mapName;
        std::vector<TunedPlayer> tuned;
        std::vector<PlayerTactics> tactics;
        RetreatNoneKey lastRetreatNone;
        bool impEvacEnabledLogged = false;
        bool smartSpellsInitLogged = false;
        bool summonHornyInitLogged = false;
        bool prisonTortureInitLogged = false;
        bool sellRoomsInitLogged = false;
        bool roomPlanningInitLogged = false;
        bool rosterCullInitLogged = false;
        bool arenaTacticsInitLogged = false;
        bool unconsciousRescueInitLogged = false;
        bool resourceMgmtInitLogged = false;
        bool roleMicroInitLogged = false;
        bool dynamicImpInitLogged = false;
        bool manaTileInitLogged = false;
        bool scoutingInitLogged = false;
        bool chokepointInitLogged = false;
        bool macroStrategyInitLogged = false;
        bool humanTelemetryInitLogged = false;
        bool goldStallInitLogged = false;
        bool proactiveInitLogged = false;
        bool stragglerPunishInitLogged = false;
        bool selfPreserveInitLogged = false;
        bool looseGoldInitLogged = false;
        bool contextualStrategyInitLogged = false;
        bool roomGeoInitLogged = false;
        bool preventSlapInitLogged = false;
        bool manaArbitrageInitLogged = false;
        bool antiStagnationInitLogged = false;
        bool postSkirmishInitLogged = false;
        bool combatAdaptInitLogged = false;
        bool situationModelInitLogged = false;
        bool aiTelemetryInitLogged = false;
        bool doctrinePlannerInitLogged = false;
        bool tickBudgetInitLogged = false;
        bool operationalPlannerInitLogged = false;
        bool tacticalPatternsInitLogged = false;
        bool spellValueInitLogged = false;
        bool topologyFortifyInitLogged = false;
        bool contextLoggingInitLogged = false;
        bool outcomeReflectionInitLogged = false;
        bool opponentProfilingInitLogged = false;
        bool digLogisticsInitLogged = false;
        bool siegeDefenseInitLogged = false;
        bool endgameEconomyInitLogged = false;
        bool arenaFirstEcoInitLogged = false;
        bool impDisciplineInitLogged = false;
        bool matchStarted = false;
        bool matchEndSummaryLogged = false;
        dk2::CWorld *lastWorldPtr = nullptr;
        uint32_t lastObservedWorldTick = 0;
        // v20.3: Fresh single-player Skirmish entropy on every new match (even via Main Menu without restart!)
        // Remains 0 in Multiplayer (useFe_playMode == 3) and Sandbox benchmarks for 100% determinism.
        uint32_t matchEntropy = 0;
        // v29.0 A16-83: Freeze CWorld::gameSeed once on match start so live Skirmish PRNG ticks between
        // P3/P4/P5/P6 never cause duplicate initialArch rolls (0% dupes in live Skirmish & MP!).
        uint32_t initialWorldSeed = 0;
        bool initialWorldSeedSet = false;
        // v29.0 A16-128: SP-only cross-match anti-repeat shift (moved from file-scope static into AiState!)
        uint32_t spLastMatchSeed = 0;
        uint32_t spLastMatchShift = 0;
        int8_t spLastSlot0Arch = -1;
        HumanTelemetryState humanTelemetry;
        std::vector<RoomOwnerRecord> roomOwners;
        bool roomOwnersScanned = false;
        uint32_t lastRoomOwnerScanTick = 0;
        // v29.0 A16-73..75: Optional Skirmish-only Living Good Heroes AI state (zero global statics, reset in syncMapState!)
        struct GoodHeroState {
            uint32_t lastTick = 0;
            uint32_t lastRunTick = 0;
            uint32_t lastAlarmTick = 0;
            uint32_t lastRaidTick = 0;
            uint32_t lastRaidScanTick = 0;
            uint32_t lastDwarfTick = 0;
            uint16_t lastAttackerKeeper = 0;
            uint32_t lastAttackTick = 0;
            int alarmCount = 0;
            int raidCount = 0;
            int prisonBreakCount = 0;
            int dwarfBreachCount = 0;
            bool initLogged = false;
            bool lastOpenPathToKeeper = false;
            RecentEvacAttempt heroOrderCds[32];
            uint32_t heroOrderNext = 0;
        } goodHeroes;
    };
    extern AiState g_aiState;

    // ---- Internal cross-module function declarations ----
    void aiLog(const char *format, ...);
    void flushAiLogs();
    void beginMatchLogFile(const std::wstring &mapName, bool isLoadedSave, const char *savePath);
    void noteMatchLogSaved(const char *savePath, const std::wstring &mapName, uint32_t tick);
    void endMatchLogFile();
    uint8_t clampUnsignedByte(int value, int minValue);
    bool isNearTile(const dk2::CCreature *creature, uint16_t tileX, uint16_t tileY, int radius);
    int levelIndex(const dk2::CCreature *creature);
    // v29.0 A5-1 (#3): Real Obj6F2550 Lv 2..10 multiplier tables lie at +0xE5 (HP), +0x109 (threat), +0x12D (money)
    static_assert(offsetof(dk2::Obj6F2550, healthMultiplier_byLevel) == 0xE1);
    inline int readObj6F2550LevelMult(const dk2::Obj6F2550 *obj, size_t baseOff, int level) {
        if (!obj || level <= 1) return 100;
        const auto *tbl = reinterpret_cast<const int16_t *>(
            reinterpret_cast<const uint8_t *>(obj) + baseOff);
        return (int) tbl[std::clamp(level, 2, 10) - 2];
    }

    int maxHealthFor(const dk2::CCreature *creature);
    int defenceFor(const dk2::CCreature *creature);
    void clearRetreatNoneKey();
    void clearAllAiState(const std::wstring &newMapName);
    void syncMapState();
    uint32_t effectiveMatchSeed(const dk2::MyComputerPlayer *cp);
    PlayerTactics *findTactics(dk2::MyComputerPlayer *cp);
    PlayerTactics *findOrCreateTactics(dk2::MyComputerPlayer *cp);
    bool wasRecentlyEvacuated(PlayerTactics &tactics, uint16_t tag, uint32_t tick);
    void *getSceneObjectSafe(uint16_t tag);
    void rememberEvacAttempt(PlayerTactics &tactics, uint16_t tag, uint32_t tick, bool success);
    WoundedRecovery *findWoundedRecovery(PlayerTactics &tactics, uint16_t tag, uint32_t tick);
    void rememberWoundedRecovery(PlayerTactics &tactics, uint16_t tag, uint32_t tick,
                                 int graceTicks);
    bool shouldLogRecovery(PlayerTactics &tactics, uint16_t tag, uint32_t tick);
    bool wasRecentlyImpMoved(PlayerTactics &tactics, uint16_t tag, uint32_t tick, int cooldown);
    void rememberImpMove(PlayerTactics &tactics, uint16_t tag, uint32_t tick, bool success, int cooldown);
    bool shouldLogImpEvacSkip(PlayerTactics &tactics, uint32_t tick);
    void rememberThreatScan(dk2::MyComputerPlayer *cp, uint16_t threatX, uint16_t threatY,
                            const patch::smart_ai::ThreatScanInfo &scan);
    bool shouldLogRole(PlayerTactics &tactics, uint16_t tag, uint32_t tick);
    const char *recoveryRoomName(int roomType);
    const char *friendlyRoomName(int roomType);
    bool isRecoveryRoomType(int roomType);
    int effectiveRoomCapacity(const dk2::CRoom *room);
    int countCombatPitInteriorSlabs(dk2::CWorld *world, const dk2::CRoom *pit);
    int effectiveCombatPitFighterCap(dk2::CWorld *world, const dk2::CRoom *pit);
    bool roomHasFreeSpot(const dk2::CRoom *room);
    void invalidateTickCaches(dk2::MyComputerPlayer *cp);
    int computePaydayCushion(int totalWage, int ticksToPayday, int paydayProtectedBuffer,
                             int proactiveGoldBuffer, bool useProactive, bool minFloorMode = false);
    void addRoomToGroup(RoomGroupInfo &group, const dk2::CRoom *room);
    void collectPlayerRoomInventory(dk2::CWorld *world, dk2::CPlayer *player, RoomInventory &inventory);
    void collectRoomInventory(dk2::MyComputerPlayer *cp, RoomInventory &inventory);
    bool isRealCombatFighter(const dk2::CPlayer *owner, dk2::CCreature *creature);
    PlayerEconomyStats computePlayerEconomyStats(dk2::CWorld *world, dk2::CPlayer *player);
    const char *tempoStateName(PlayerTactics::TempoState s);
    const char *keeperArchetypeName(PlayerTactics::KeeperArchetype a);
    void checkAndLogRoomMilestones(bool isHuman, uint16_t playerTag, uint32_t tick,
                                   const RoomInventory &inv, uint16_t &mask);
    bool creatureAlreadyInRecoveryRoom(const dk2::CCreature *creature);
    bool pickUpCreature(dk2::MyComputerPlayer *cp, dk2::CCreature *creature);
    bool dropCreatureAt(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                        uint16_t tileX, uint16_t tileY);
    bool isWorker(const dk2::CCreature *creature);
    bool isLivingCombatCreature(const dk2::CCreature *creature);
    int countLivingCombatCreatures(dk2::MyComputerPlayer *cp);
    bool hasActiveThreat(dk2::MyComputerPlayer *cp);
    bool hasRealCombatImpl(dk2::MyComputerPlayer *cp);
    bool isIdleCombatCreature(dk2::MyComputerPlayer *cp, dk2::CCreature *creature);
    int countIdleCombatCreatures(dk2::MyComputerPlayer *cp);
    int collectHotPoints(dk2::MyComputerPlayer *cp, HotPoint *points, int capacity);
    bool isNearAnyHotPoint(const dk2::CCreature *creature, const HotPoint *points, int count,
                           int radius);
    inline bool isWallBonusRoom(int roomType) {
        // DK2 v1.70 canon: rooms that spawn extra props/workstations along perimeter walls
        // (bookcases, workshop anvils, torture racks, prison bars, training dummies).
        return roomType == CRoom_typeId_Library
               || roomType == CRoom_typeId_Workshop
               || roomType == CRoom_typeId_TortureRoom
               || roomType == CRoom_typeId_Prison
               || roomType == CRoom_typeId_unk_7;
    }

    bool isTileSafeForRearRoomBuild(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                    int cx, int cy, uint32_t tick, int roomTy,
                                    const HotPoint *preHot = nullptr, int preHotCount = -1);
    bool isTileNearAnyHotPoint(uint16_t tileX, uint16_t tileY, const HotPoint *points, int count,
                               int radius);
    bool moveCreatureToTile(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                            uint16_t tileX, uint16_t tileY, const char *reason);
    void updateCounterattack(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    void recordDigDangerZone(PlayerTactics &tactics, int x, int y, uint32_t tick, uint32_t duration);
    bool isTileInDigDangerZone(const PlayerTactics &tactics, int x, int y, uint32_t tick, int radius);
    int untagDigTasksNearPoint(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                               int cx, int cy, int radius, uint32_t tick);
    void evacuateImps(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    bool isRoomTypeInDisableList(int baseRoomType);
    const char *keeperSpellName(int spellId);
    const char *doorTypeName(int doorType);
    const char *trapTypeName(int trapType);
    const char *chokeRoleName(uint8_t role);
    const char *styleBiasName(PlayerTactics::StyleBias b);
    PlayerTactics::StyleBias styleBiasForArchetype(const dk2::MyComputerPlayer *cp,
                                                   PlayerTactics::KeeperArchetype arch);
    const char *tacticalPatternName(PlayerTactics::TacticalPattern p);
    bool shouldLogThrottled(bool &loggedFlag, uint32_t &lastTick, uint32_t tick, uint32_t cooldown);
    bool isValidCreatureTag(uint16_t tag);
    int combatDistSqQ12(const dk2::CCreature *a, const dk2::CCreature *b);
    bool playerHasHornedReaper(dk2::CPlayer *player);
    dk2::MyKeeperSpellDataObj *getKeeperSpellData(dk2::CWorld *world, int spellId);
    bool canPlayerCastSpellNow(dk2::MyComputerPlayer *cp, int spellId, int minReserve,
                               int &outCost, const char *&outFailReason);
    bool invokeThingTargetSpell(dk2::MyComputerPlayer *cp, int spellId, uint16_t targetTagId);
    bool castSpellAtTargetCreature(dk2::MyComputerPlayer *cp, int spellId,
                                   const dk2::CCreature *target,
                                   const char *&outMode, const char *&outFailReason);
    bool isValidRoomTag(uint16_t tag);
    bool hasTortureHealedTag(const PlayerTactics &tactics, uint16_t tag);
    int getTortureHealCount(const PlayerTactics &tactics, uint16_t tag, bool isPrison = false);
    void markTortureHealedTag(PlayerTactics &tactics, uint16_t tag, bool isPrison = false);
    bool findFreeTortureSlab(dk2::CWorld *world, dk2::CRoom *tortureRoom,
                             dk2::Vec3i &outPos, uint8_t &outTileX, uint8_t &outTileY);
    void updateRoomOwners(dk2::CWorld *world, uint32_t tick);
    bool isRoomCapturedByPlayer(uint16_t roomTagId, uint16_t playerTagId);
    uint32_t getRoomCapturedAtTick(uint16_t roomTagId, uint16_t playerTagId);
    char tickReleaseTrappedImps(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    char tickActiveTurretAssault(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    bool isProtectedRoomType(uint8_t typeId);
    bool isImpOnRecentArray(const RecentImpMove *arr, int count, uint16_t impTag,
                            uint32_t tick, uint32_t cooldownTicks);
    void recordImpOnRecentArray(RecentImpMove *arr, int count, uint16_t impTag,
                                uint32_t tick, bool success);
    bool isHostileKeeperId(dk2::MyComputerPlayer *cp, uint16_t playerId);
    bool isNearOwnTerritory(dk2::CWorld *world, uint16_t myTag, int tx, int ty, int radius);
    void collectFreeIdleImps(dk2::MyComputerPlayer *cp, const HotPoint *hotPoints, int hotCount,
                             std::vector<dk2::CCreature *> &outImps);
    dk2::CCreature *pickNearestIdleImp(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                       const std::vector<dk2::CCreature *> &imps,
                                       const RecentImpMove *localCooldowns, int localCooldownCount,
                                       uint16_t targetX, uint16_t targetY, uint32_t tick);
    bool isInsideFriendlyCallToArms(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics, int tx, int ty);
    bool isGoldObjectAlreadyStored(dk2::CWorld *world, uint16_t myTag, const dk2::CObject *obj);
    bool findClosestValidRoomSlabForThing(dk2::CWorld *world, uint16_t playerTagId,
                                          dk2::CThing *thing, int targetRoomType,
                                          int srcX, int srcY,
                                          uint16_t &outX, uint16_t &outY);
    bool findLooseGoldDropTile(dk2::MyComputerPlayer *cp, dk2::CObject *obj,
                               uint16_t &outX, uint16_t &outY, const char *&outDestName);
    bool dropObjectSafeAt(dk2::CPlayer *player, dk2::CObject *obj, uint16_t destX, uint16_t destY);
    bool safeMoveGoldObjectToTile(dk2::MyComputerPlayer *cp, dk2::CObject *obj,
                                  uint16_t destX, uint16_t destY);
    TunedPlayer *findTuned(dk2::MyComputerPlayer *cp);
    bool isBuildableRoomType(int roomType);
    int roomSlabCost(dk2::CWorld *world, int roomType);
    bool isTier1EconomyRoom(int roomType);
    bool isRoomRequiring3x3Core(int roomType);
    bool isCompactSpecialtyRoom(int roomType);
    int computeAdaptiveRoomSize(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                                int roomType, uint8_t baseDefaultSize);
    bool findValidRoomDropTile(dk2::CWorld *world, uint16_t playerTagId,
                               dk2::CCreature *creature, dk2::CRoom *room,
                               uint16_t &outX, uint16_t &outY);
    bool findValidDropTileAroundPoint(dk2::CWorld *world, uint16_t playerTagId,
                                      dk2::CCreature *creature,
                                      uint16_t centerX, uint16_t centerY,
                                      int maxRadius,
                                      uint16_t &outX, uint16_t &outY);
    bool safeMoveCreatureToTile(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                                uint16_t destX, uint16_t destY, const char *reason);
    bool wasTagOnCooldown(const RecentEvacAttempt *arr, int count, uint16_t tag,
                          uint32_t tick, uint32_t cooldownTicks);
    void recordTagCooldown(RecentEvacAttempt *arr, int count, uint32_t &nextIdx,
                           uint16_t tag, uint32_t tick, bool success);
    // Compile-time bounds-safe overloads (makes OOB hardcoded array-count bugs impossible!).
    template <size_t N>
    inline bool wasTagOnCooldown(const RecentEvacAttempt (&arr)[N], uint16_t tag,
                                 uint32_t tick, uint32_t cooldownTicks) {
        return wasTagOnCooldown(arr, (int) N, tag, tick, cooldownTicks);
    }
    template <size_t N>
    inline void recordTagCooldown(RecentEvacAttempt (&arr)[N], uint32_t &nextIdx,
                                  uint16_t tag, uint32_t tick, bool success) {
        recordTagCooldown(arr, (int) N, nextIdx, tag, tick, success);
    }
    int nativeTrainingRoomMaxLevel();
    bool creatureIsInRoom(const dk2::MyComputerPlayer *cp, const dk2::CCreature *creature,
                          const dk2::CRoom *room);
    // v29.0 A16-119 (Engine-State Reality SSOT): True when creature is physically inside CombatPit AND is either
    // actively fighting (0x8000 / isInBattleFlag) OR freshly hand-dropped into the Pit (0x4C drop-stun /
    // lastDroppedCounter < 75u covering 40t stun + 35t stand-up/acquire). Still ignores walking rim spectators!
    inline bool isActiveOrFreshPitOccupant(const dk2::MyComputerPlayer *cp, const dk2::CCreature *c,
                                           const dk2::CRoom *pit) {
        if (!c || !pit || !isLivingCombatCreature(c)) return false;
        if (!creatureIsInRoom(cp, c, pit)) return false;
        return ((c->stateFlags & 0x00008000u /*StateFlags1_CombatPitFighter*/) != 0u
                || c->isInBattleFlag != 0
                || c->cstate.currentStateId == 0x4C
                || c->lastDroppedCounter < 75u);
    }
    void inspectRoomRoles(dk2::MyComputerPlayer *cp, dk2::CRoom *room,
                          int &outMeleeCount, int &outRangedCount,
                          int *outMinLvl = nullptr, int *outMaxLvl = nullptr);
    bool isTerrainSolid(const dk2::MyTerrainDataObj *td);
    bool isTerrainWalkableFloor(const dk2::MyTerrainDataObj *td);
    bool isImpWalkableFloorOrBridge(dk2::CWorld *world, const dk2::MyMapElement *me);
    bool isTerrainPassableOrBridgeable(const dk2::MyTerrainDataObj *td, uint8_t terrIdx, bool canBridge);
    int pruneOrphanedDigTasks(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                              bool isBackground, const std::vector<uint32_t> *excludePackedTasks = nullptr);
    bool isProtectedChokeWall(const PlayerTactics *tactics, int x, int y);
    bool isSkeletonCreature(const dk2::CCreature *c);
    bool isWarlockCreature(const dk2::CCreature *c);
    bool isMistressCreature(const dk2::CCreature *c);
    bool isBileDemonCreature(const dk2::CCreature *c);
    bool isVampireCreature(const dk2::CCreature *c);
    bool isDarkAngelCreature(const dk2::CCreature *c);
    bool isHeroBossCreature(const dk2::CCreature *c);
    bool isHeroEliteTank(const dk2::CCreature *c);
    bool isHeroWizard(const dk2::CCreature *c);
    bool isHeroMonk(const dk2::CCreature *c);
    bool isConvertedHeroFighter(const dk2::CCreature *c);
    int heroConversionTier(uint8_t typeId);
    bool isWorkshopSpecialist(const dk2::CCreature *c);
    bool creatureHasJob(const dk2::CCreature *creature, uint8_t jobId);
    int creaturePrayerMana(const dk2::CCreature *creature);
    bool playerHasPendingResearch(dk2::MyComputerPlayer *cp);
    int playerNetManaPerSecond(dk2::MyComputerPlayer *cp);
    int impUpkeepPerSecond(dk2::MyComputerPlayer *cp);
    int playerActiveImpTaskCount(dk2::MyComputerPlayer *cp);
    bool isTempleManaRecoveryActive(dk2::MyComputerPlayer *cp, bool hysteresisHold);
    bool isCreatureAllowedToPrayNow(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                                    dk2::CCreature *c, bool hysteresisHold, bool freePitExists);
    char tickStarterBaseBudgetRevision(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);
    bool isCreatureEligibleForSmartTraining(dk2::MyComputerPlayer *cp, dk2::CCreature *creature,
                                            uint32_t tick);
    // v29.0 A14-0c: Single source of truth for whether CombatPit is available on this map.
    // When true, Smart AI skips building vanilla Training Room (focusing on CombatPit/Library/etc.).
    inline bool isCombatPitAvailableOnMap(dk2::MyComputerPlayer *cp) {
        return cp && cp->cplayer
               && cp->cplayer->fun_4BAB20(CRoom_typeId_CombatPit) == 3
               && !patch::smart_ai::isRoomBuildDisabled(cp, CRoom_typeId_CombatPit);
    }
    int effectiveManaReserve(dk2::MyComputerPlayer *cp);
    bool findCreateGoldTile(dk2::MyComputerPlayer *cp, dk2::Vec3i &outPos,
                            uint16_t &outTileX, uint16_t &outTileY);
    bool findCreateImpTile(dk2::MyComputerPlayer *cp, dk2::Vec3i &outPos,
                           uint16_t &outTileX, uint16_t &outTileY);
    void recordImpSpawnTick(PlayerTactics &tactics, uint32_t tick);
    bool updateAndCheckImpManaDiscipline(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                         uint32_t tick, int currentImps, bool isEmergency,
                                         bool fighting, const char *&outReason, int &outLosses300);
    const char *contextualStrategyModeName(PlayerTactics::RoomStrategyMode mode);
    int countSeenEnemyContacts(const PlayerTactics &tactics);
    void evaluateContextualRoomStrategy(dk2::MyComputerPlayer *cp, PlayerTactics &tactics);
    bool hasCoreRoomsBeforeTemple(dk2::MyComputerPlayer *cp, const RoomInventory &inv);
    int scoreRoomCandidateContextually(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics,
                                       int roomType, const RoomInventory &rooms,
                                       const PlayerEconomyStats &stats, int money);
    int getAdaptedHeartGarrison(dk2::MyComputerPlayer *cp);
    bool isPostSkirmishWindowActive(const PlayerTactics *tactics, uint32_t tick);
    const char *manaConsumerName(ManaConsumer consumer);
    int computeArbitratedManaReserve(dk2::MyComputerPlayer *cp, PlayerTactics *tactics,
                                     ManaConsumer consumer, const char **outReason);
    bool isRoomSafeForNonCombat(dk2::MyComputerPlayer *cp, const dk2::CRoom *room,
                                const HotPoint *hotPoints, int hotCount, uint32_t tick);
    bool shouldYieldFocusForRotation(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                     PlayerTactics::FocusKind kind, uint32_t tick,
                                     const char *&outAltReason);
    void recordFocusAction(PlayerTactics &tactics, PlayerTactics::FocusKind kind, uint32_t tick);
    int pruneStaleDigTasksList1(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                uint32_t tick, bool keepActiveNearImps);
    void updateStaleTaskAudit(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    void updatePostSkirmishState(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 const PlayerEconomyStats &stats, uint32_t tick);
    void updateFairCombatAdaptation(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    const char *doctrineName(PlayerTactics::Doctrine d);
    const char *opPlanName(PlayerTactics::OpPlan p);
    int computeScaledBaseScanRadius(dk2::CWorld *world, dk2::CPlayer *player);
    int scoreRoomForDoctrine(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics, int roomType,
                             const RoomInventory &inv, const PlayerEconomyStats &stats, int gold);
    void evaluateDoctrinePlanner(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                 const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv);
    void evaluateOperationalPlan(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                 const PlayerEconomyStats *cachedStats);
    void evaluateTacticalPattern(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                 const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv);
    const char *opponentProfileName(PlayerTactics::OpponentProfile p);
    const char *countermeasureName(PlayerTactics::OpponentProfile p);
    void updateOutcomeReflection(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv,
                                 uint32_t tick);
    void updateFairOpponentProfile(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    void invalidateFairVisibilityCache(PlayerTactics &tactics);
    const std::vector<uint8_t> &getFairVisibilityGrid(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                                      int borderRadius, int unitRadius,
                                                      int &outW, int &outH);
    void buildFairVisibilityGrid(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 int borderRadius, int unitRadius,
                                 std::vector<uint8_t> &grid, int &outW, int &outH);
    bool isGridCellVisible(const std::vector<uint8_t> &grid, int w, int h, int x, int y);
    bool isTileExplored(const PlayerTactics &tactics, int x, int y);
    int countUnexploredNear(const PlayerTactics &tactics, int cx, int cy, int radius);
    bool isTileRememberedNear(const std::vector<PlayerTactics::DiscoveredTile> &list,
                               int x, int y, int maxRadius);
    void rememberTileAnchor(std::vector<PlayerTactics::DiscoveredTile> &list,
                            int x, int y, uint32_t tick, size_t maxCap, int mergeRadius);
    bool isPoiOnCooldown(const PlayerTactics::StaticPoi &poi, uint32_t tick);
    uint32_t computePoiBackoffTicks(uint8_t failCount);
    bool playerCanBuildBridge(dk2::CPlayer *player);
    bool hasExploredBarrier(dk2::CWorld *world, const PlayerTactics *tactics, int x0, int y0, int x1, int y1);
    bool hasLiquidOrImpenetrableBarrier(dk2::CWorld *world, int x0, int y0, int x1, int y1);
    bool isStaticBriefingPoiNear(const PlayerTactics &tactics, int x, int y, int radius, uint8_t kindMask);
    bool hasTileDigTask(dk2::CPlayer *player, int x, int y);
    bool isTileDiggableForPlayer(dk2::CWorld *world, uint16_t myTag, int x, int y, int w, int h,
                                 bool allowOwnReinforcedWall, bool allowEnemyReinforcedWall = false);
    int countGoldTilesNear(dk2::CWorld *world, int gx, int gy, int radius,
                           const PlayerTactics *exploredFilter = nullptr);
    // v29.0 Stage 0 (#34): Unified 100% fair filter for invisible enemies and genuinely captive prisoners
    // (NEVER treats free enemy raiders standing inside our Prison/TortureRoom as invisible!).
    inline bool isEnemyHiddenOrCaptive(const dk2::CCreature *ec) {
        if (!ec) return true;
        if (ec->invisibleTimer != 0u) return true;
        if (ec->prisonOwner != 0u) return true;
        if (const_cast<dk2::CCreature *>(ec)->fun_485210() != 0
            && (ec->stateFlags2 & 0x4000u) == 0u) {
            return true;
        }
        return false;
    }

    bool goldHintHasRemainingGold(dk2::CWorld *world, int gx, int gy, int radius,
                                  const PlayerTactics *exploredFilter = nullptr);
    bool isHeroPocketBreachAllowed(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics);
    bool isHeroCapturePipelineReady(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                                    const RoomInventory *optInv = nullptr);
    const PlayerTactics::ActiveObjective &evaluateBestMapObjective(dk2::MyComputerPlayer *cp,
                                                                   PlayerTactics &tactics,
                                                                   uint32_t tick);
    int dispatchDigCorridorToward(dk2::MyComputerPlayer *cp, int targetX, int targetY, int maxNewTiles,
                                  int &outStartX, int &outStartY, int &outBestFrontierDistSq,
                                  const std::vector<uint8_t> *seedMask = nullptr,
                                  bool allowEnemyWall = false,
                                  int maxDeviationFromGoal = -1,
                                  bool allowHeroBreach = false);
    int collectStrictFogSectorTargets(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                      int maxOut, StrictFogTarget *outTargets);
    bool tryDispatchProspectDig(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    // v30.0 Wave E9-2: Unified 100% Fair visGrid-only Proportional Threat Escalation SSOT.
    struct LocalThreatReport {
        int enemyCount = 0;
        int enemyPower = 0;
        int ownArmyPower = 0;
        int ownHealthyNear = 0;
        int maxEnemyLevel = 0;
        int distFromHeart = 999;
        int heartHpPct = 100;
        bool hasPossessed = false;
        bool hasReaper = false;
        bool hasBossOrHighLv = false;
        bool isMajorThreat = false;
    };
    LocalThreatReport assessLocalThreatTier(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics,
                                            const std::vector<uint8_t> &visGrid, int visW, int visH,
                                            int centerX, int centerY, int radiusTiles = 9,
                                            const PlayerTactics::CachedWalkField *wf = nullptr);
    int countFairEnemyCombatNearTile(dk2::MyComputerPlayer *cp,
                                     const std::vector<uint8_t> &visGrid, int visW, int visH,
                                     int centerX, int centerY, int radius,
                                     const PlayerTactics::CachedWalkField *wf = nullptr);
    int countFairEnemyRangedNearTile(dk2::MyComputerPlayer *cp,
                                     const std::vector<uint8_t> &visGrid, int visW, int visH,
                                     int centerX, int centerY, int radius,
                                     const PlayerTactics::CachedWalkField *wf = nullptr);
    int countOwnCombatNearTile(dk2::MyComputerPlayer *cp, int centerX, int centerY, int radius,
                               const PlayerTactics::CachedWalkField *wf = nullptr);
    void cancelCallToArmsClean(dk2::MyComputerPlayer *cp);
    bool isCtaTargetBlocked(const PlayerTactics &tactics, uint16_t x, uint16_t y, uint32_t tick);
    uint32_t recordCtaTargetBlocked(PlayerTactics &tactics, uint16_t x, uint16_t y, uint32_t tick, uint32_t overrideDur = 0u);
    bool isTileReachableByOpenGrid(dk2::MyComputerPlayer *cp, const std::vector<uint8_t> &visGrid,
                                   int visW, int visH, uint16_t targetX, uint16_t targetY);
    // v28.0 Phase A: Fast cached 25x25 stack mini-BFS (open own/neutral doors & bridges passable, locked doors
    // & walls blocked, strictly respects isTileExplored || isGridCellVisible even with briefing=true!).
    const uint8_t *computeLocalWalkDist(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                        int originX, int originY, int maxSteps = 12);
    inline uint8_t sampleLocalWalkDist(const uint8_t *grid, int originX, int originY, int tx, int ty) {
        if (!grid) return 255u;
        int lx = tx - originX + 12;
        int ly = ty - originY + 12;
        if (lx < 0 || ly < 0 || lx >= 25 || ly >= 25) return 255u;
        return grid[ly * 25 + lx];
    }
    // v30.0 Wave E18-1: Shared CachedWalkField builders (100% Fair visGrid/exploredGrid + 1x door pre-collect)
    const PlayerTactics::CachedWalkField *ensureCachedWalkField(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        PlayerTactics::CachedWalkField &field,
        const std::vector<uint8_t> &visGrid, int visW, int visH,
        int originX, int originY, int maxSteps, uint32_t ttlTicks, int maxOriginShift = 2);
    const PlayerTactics::CachedWalkField *ensureFightWalkField(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH, int fx, int fy);
    const PlayerTactics::CachedWalkField *ensureThreatWalkField(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH, int tx, int ty);
    const PlayerTactics::CachedWalkField *ensureCtaWalkField(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH, int gx, int gy);
    const PlayerTactics::CachedWalkField *ensureHeartWalkField(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH);
    int findPriorityAttackerTarget(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                   uint16_t &outEnemyTag, uint16_t &outX, uint16_t &outY);
    void resetFairCtaState(PlayerTactics &tactics);
    void clearBlockedAttackTarget(dk2::MyComputerPlayer *cp, PlayerTactics &tactics);
    void telemetryLog(const char *format, ...);
    const char *macroPhaseName(PlayerTactics::MacroPhase phase);
    const char *focusKindName(PlayerTactics::FocusKind kind);
    int countPendingResearch(dk2::CWorld *world, dk2::CPlayer *player);
    int countActiveResearchers(dk2::CPlayer *player);
    // v29.0 A16-84 (P0 Warlock Re-Drop Fix): Single Source of Truth checking BOTH c->roomId AND the
    // actual tile under the creature's feet (MyMapElement::_roomIdFFF), because in DK2 v1.70 a researching
    // Warlock standing/reading inside Library often has c->roomId == 0 -> caused 929x re-drops in quick5!
    inline bool isCreatureInOwnLibrary(dk2::CWorld *world, uint16_t myTag, const dk2::CCreature *c) {
        if (!c) return false;
        if (isValidRoomTag(c->roomId)) {
            const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (rm && !rm->destroyed && !rm->beingDeleted
                && rm->typeId == CRoom_typeId_Library && rm->playerId == myTag) {
                return true;
            }
        }
        if (world) {
            int cx = (int) (c->f16_pos.x >> 12);
            int cy = (int) (c->f16_pos.y >> 12);
            if (world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) {
                dk2::MyMapElement *me = world->v_getMapElem(cx, cy);
                if (me) {
                    uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                    if (rTag != 0u && isValidRoomTag(rTag)) {
                        const dk2::CRoom *trm = (const dk2::CRoom *) dk2::sceneObjects[rTag];
                        if (trm && !trm->destroyed && !trm->beingDeleted
                            && trm->typeId == CRoom_typeId_Library && trm->playerId == myTag) {
                            return true;
                        }
                    }
                }
            }
        }
        return false;
    }
    // v30.0 Wave E4a-6 (BUG-S2-03): Symmetric SSOT for own Workshop (checks BOTH c->roomId AND tile under feet,
    // mirroring isCreatureInOwnLibrary so crafting Trolls/BileDemons with c->roomId == 0 are protected & counted!).
    inline bool isCreatureInOwnWorkshop(dk2::CWorld *world, uint16_t myTag, const dk2::CCreature *c) {
        if (!c) return false;
        if (isValidRoomTag(c->roomId)) {
            const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
            if (rm && !rm->destroyed && !rm->beingDeleted
                && rm->typeId == CRoom_typeId_Workshop && rm->playerId == myTag) {
                return true;
            }
        }
        if (world) {
            int cx = (int) (c->f16_pos.x >> 12);
            int cy = (int) (c->f16_pos.y >> 12);
            if (world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) {
                dk2::MyMapElement *me = world->v_getMapElem(cx, cy);
                if (me) {
                    uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                    if (rTag != 0u && isValidRoomTag(rTag)) {
                        const dk2::CRoom *trm = (const dk2::CRoom *) dk2::sceneObjects[rTag];
                        if (trm && !trm->destroyed && !trm->beingDeleted
                            && trm->typeId == CRoom_typeId_Workshop && trm->playerId == myTag) {
                            return true;
                        }
                    }
                }
            }
        }
        return false;
    }
    // v30.0 Wave E6-1 (Model M1): Dedicated SSOT for rooms that actually regenerate HP for FREE in DK2 v1.70.
    // Checks BOTH c->roomId AND tile _roomIdFFF (handles roomId==0 at dt=0..60t after pull-out).
    // NEVER includes Temple (0 HP regen in DK2), NEVER treats Skeleton in Lair/Hatchery or Vampire in Hatchery
    // as healing! Keeps creatureAlreadyInRecoveryRoom() untouched (0 blast-radius on ai.inRecovery micro!).
    inline bool isCreatureInOwnHealingRoom(dk2::CWorld *world, uint16_t myTag, const dk2::CCreature *c) {
        if (!c || isSkeletonCreature(c)) return false;
        auto isFreeHealRoom = [&](const dk2::CRoom *rm) -> bool {
            if (!rm || rm->destroyed || rm->beingDeleted || rm->playerId != myTag) return false;
            if (rm->typeId == kRoomLair) return true;
            if (rm->typeId == kRoomHatchery && !isVampireCreature(c)) return true;
            return false;
        };
        if (isValidRoomTag(c->roomId)) {
            if (isFreeHealRoom((const dk2::CRoom *) dk2::sceneObjects[c->roomId])) return true;
        }
        if (world) {
            int cx = (int) (c->f16_pos.x >> 12);
            int cy = (int) (c->f16_pos.y >> 12);
            if (world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) {
                dk2::MyMapElement *me = world->v_getMapElem(cx, cy);
                if (me) {
                    uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
                    if (rTag != 0u && isValidRoomTag(rTag)) {
                        if (isFreeHealRoom((const dk2::CRoom *) dk2::sceneObjects[rTag])) return true;
                    }
                }
            }
        }
        return false;
    }
    // v29.0 A16-86 (P0 CombatPit CTA Ban): Single Source of Truth checking whether tile (x, y) belongs to an
    // active CombatPit (which is recessed behind a rim in DK2 v1.70 and unwalkable from outside floors!).
    inline bool isTileInCombatPitRoom(dk2::CWorld *world, int x, int y) {
        if (!world || !world->v_testCoordsInBounds_509090((uint32_t) x, (uint32_t) y)) return false;
        dk2::MyMapElement *me = world->v_getMapElem(x, y);
        if (!me) return false;
        uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
        if (rTag == 0u || !isValidRoomTag(rTag)) return false;
        const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[rTag];
        return (rm && !rm->destroyed && !rm->beingDeleted && rm->typeId == CRoom_typeId_CombatPit);
    }
    // v30.0 Wave E7-5: Physical tile SSOT checking whether creature stands on our own active CombatPit slab
    // (closes roomId == 0 blind spot during drop-stun/level-up/sparring without modifying public ABI).
    inline bool isCreatureOnOwnCombatPitTile(dk2::CWorld *world, uint16_t myTag, const dk2::CCreature *c) {
        if (!world || !c) return false;
        int cx = (int) (c->f16_pos.x >> 12);
        int cy = (int) (c->f16_pos.y >> 12);
        if (!world->v_testCoordsInBounds_509090((uint32_t) cx, (uint32_t) cy)) return false;
        dk2::MyMapElement *me = world->v_getMapElem(cx, cy);
        if (!me) return false;
        uint16_t rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
        if (rTag == 0u || !isValidRoomTag(rTag)) return false;
        const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[rTag];
        return (rm && !rm->destroyed && !rm->beingDeleted
                && rm->typeId == CRoom_typeId_CombatPit && rm->playerId == myTag);
    }
    bool isProtectedResearcher(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature);
    // v29.0 A16-43: Single Source of Truth for Warlock Library vs CombatPit parity quota (Tier 1/2/3)!
    int computeDesiredLibraryResearchers(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics);
    // v29.0 A16-35: Binary-verified (PayState 0x004723E8) gold currently stored in a Treasury / DungeonHeart!
    inline uint32_t getRoomStoredGold(const dk2::CRoom *rm) {
        if (!rm || rm->destroyed || rm->beingDeleted) return 0u;
        if (rm->typeId != CRoom_typeId_Treasury && rm->typeId != CRoom_typeId_DungeonHeart) return 0u;
        uint32_t g = 0u;
        std::memcpy(&g, rm->field_49_union_start, sizeof(g));
        return g;
    }
    // v28.0 Phase F2 helpers (strict dependency layers: State -> Decisions -> Building/Economy)
    void updateSafeEconomyBudget(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    void updateSmartGemCap(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    struct AttackReadinessEval {
        int top6LvTenths = 10;
        int lv4Plus = 0;
        int targetLvTenths = 40;
        int estEnemyPower = 400;
        bool powerSpikeReady = false;
        bool ready80Pct = false;
        bool hasHeal = false;
    };
    AttackReadinessEval evaluateAttackReadiness(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                                int observedEnemyPower, int oppConf, bool isGoodHero);
    struct HeroFarmEval {
        bool seen = false;
        bool captureMode = false;
        bool killMode = false;
        bool hardRushRanged = false;
        int meleeCount = 0;
        int rangedCount = 0;
    };
    HeroFarmEval evaluateHeroFarmState(dk2::MyComputerPlayer *cp, PlayerTactics &tactics);
    dk2::CRoom *findBestSafeOwnRoom(dk2::MyComputerPlayer *cp, int roomType, bool preferFreeSpot,
                                    bool allowFullFallback, const HotPoint *hotPoints, int hotCount,
                                    uint32_t tick, uint16_t excludeRoomTag = 0);
    bool isImpOnProtectedTask(const PlayerTactics &tactics, const dk2::CCreature *ic, uint32_t tick);
    bool isPrisonWantedNow(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, const RoomInventory &inv, int money);
    bool isTrainingRoomWantedNow(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics, const RoomInventory &inv, int money);
    int countActiveCrafters(dk2::CPlayer *player);
    bool isProtectedWorkshopCrafter(dk2::MyComputerPlayer *cp, const dk2::CCreature *creature);
    bool isMapGoldExhausted(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics, uint32_t tick);
    bool isVisibleEnemyReaperNear(dk2::MyComputerPlayer *cp, const std::vector<uint8_t> &visGrid,
                                  int visW, int visH, int x, int y, int radius);
    // v29.0 Block A6-0: Unified unconscious check (0xD8 knockout + 0xD9 post-interruption unconscious on floor!)
    inline bool isUnconsciousBody(const dk2::CCreature *c) {
        return c && (c->cstate.currentStateId == 0xD8 || c->cstate.currentStateId == 0xD9);
    }

    // v29.0 Block A6-0 / A6-11: Exact unclipped 1v1 Creature Power table from DK2 v1.70 (gid=1060792042)
    // Preserves true exponential Lv8->Lv9 (2.25x) & Lv8->Lv10 (4.0x) power spikes without 10,000 cap!
    inline int rawPower1v1(uint8_t tid, int level) {
        static constexpr int kRaw[48][10] = {
            /* 0 None         */ {  100,  156,  224,  305,  398,  504,  622,  896,  2016,  3583 },
            /* 1 Imp          */ {    1,    2,    2,    2,    3,    3,    3,    4,     6,     8 },
            /* 2 PrinceTrist  */ { 1039, 1623, 2337, 3180, 4154, 5257, 6491, 9347, 21030, 37386 },
            /* 3 BileDemon    */ {  679, 1062, 1529, 2081, 2718, 3440, 4247, 6115, 13759, 24461 },
            /* 4 DarkMistress */ {  381,  596,  858, 1168, 1525, 1930, 2383, 3431,  7720, 13725 },
            /* 5 Warlock      */ {   60,   75,   90,  105,  120,  135,  150,  360,   540,   720 },
            /* 6 DarkElf      */ {   85,  106,  128,  245,  280,  315,  350,  420,   630,   840 },
            /* 7 Goblin       */ {  100,  156,  224,  305,  398,  504,  622,  896,  2016,  3583 },
            /* 8 Vampire      */ {  503,  786, 1132, 1541, 2013, 2548, 3146, 4530, 10192, 18120 },
            /* 9 Skeleton     */ {  128,  200,  288,  393,  513,  649,  801, 1154,  2596,  4615 },
            /*10 Troll        */ {   74,  115,  166,  225,  294,  372,  460,  662,  1490,  2649 },
            /*11 Salamander   */ {  169,  263,  379,  516,  674,  853, 1053, 1517,  3413,  6067 },
            /*12 Firefly      */ {   59,   92,  133,  181,  236,  299,  369,  531,  1194,  2123 },
            /*13 Knight       */ {  574,  896, 1291, 1757, 2295, 2904, 3586, 5163, 11617, 20653 },
            /*14 Dwarf        */ {   64,  100,  145,  197,  257,  325,  401,  578,  1301,  2312 },
            /*15 Giant        */ {  446,  696, 1002, 1364, 1782, 2256, 2785, 4010,  9022, 16040 },
            /*16 Wizard       */ {   90,  113,  135,  158,  360,  405,  450,  540,   810,  1080 },
            /*17 Elf          */ {  113,  141,  169,  263,  300,  338,  375,  525,   788,  1050 },
            /*18 Thief        */ {  135,  211,  303,  413,  539,  682,  842, 1213,  2729,  4852 },
            /*19 Monk         */ {  186,  291,  419,  570,  745,  943, 1164, 1676,  3770,  6703 },
            /*20 Fairy        */ {   92,  144,  207,  282,  369,  467,  576,  830,  1867,  3318 },
            /*21 KingReginald */ { 1836, 2868, 4130, 5621, 7342, 9292,11472,16520, 37169, 66079 },
            /*22 BlackKnight  */ {  800, 1249, 1799, 2449, 3198, 4048, 4998, 7196, 16192, 28786 },
            /*23 DarkAngel    */ {  972, 1519, 2187, 2976, 3887, 4920, 6074, 8747, 19680, 34987 },
            /*24 Rogue        */ {  218,  340,  489,  666,  870, 1101, 1360, 1958,  4405,  7831 },
            /*25 Guard        */ {  431,  673,  969, 1319, 1723, 2181, 2692, 3877,  8722, 15506 },
            /*26 PrinceFelix  */ { 1039, 1623, 2337, 3180, 4154, 5257, 6491, 9347, 21030, 37386 },
            /*27 HornedReaper */ { 2097, 3276, 4718, 6422, 8387,10615,13105,18872, 42461, 75487 },
            /*28 StoneKnight  */ {  574,  897, 1292, 1759, 2297, 2907, 3589, 5169, 11630, 20675 },
            /*29 LordOfLand   */ { 1039, 1623, 2337, 3180, 4154, 5257, 6491, 9347, 21030, 37386 },
            /*30 RoyalGuard   */ { 1103, 1724, 2482, 3379, 4413, 5585, 6895, 9929, 22341, 39718 },
            /*31 PrinceBalder */ { 1039, 1623, 2337, 3180, 4154, 5257, 6491, 9347, 21030, 37386 },
            /*32 EliteFly     */ {  114,  178,  257,  350,  457,  578,  714, 1028,  2312,  4111 },
            /*33 EliteGoblin  */ {  169,  265,  381,  519,  678,  858, 1059, 1525,  3431,  6099 },
            /*34 Almeric      */ {   60,   75,   90,  105,  120,  135,  150,  360,   540,   720 },
            /*35 Knud         */ {  135,  211,  304,  414,  540,  684,  844, 1216,  2735,  4862 },
            /*36 Zenobia      */ {   85,  106,  128,  245,  280,  315,  350,  420,   630,   840 },
            /*37 Bane         */ {  155,  242,  348,  474,  620,  784,  968, 1394,  3136,  5575 },
            /*38 Dominique    */ {  621,  970, 1397, 1901, 2483, 3143, 3880, 5587, 12571, 22349 },
            /*39 Furnace      */ {  308,  481,  693,  944, 1232, 1560, 1926, 2773,  6240, 11092 },
            /*40 Gervaise     */ {  394,  615,  886, 1205, 1574, 1992, 2460, 3542,  7970, 14169 },
            /*41 Bloz         */ {  681, 1064, 1532, 2086, 2724, 3448, 4257, 6130, 13792, 24519 },
            /*42 Kessler      */ { 1011, 1580, 2275, 3097, 4045, 5119, 6320, 9101, 20477, 36404 },
            /*43 Kaleb        */ { 1210, 1890, 2722, 3705, 4839, 6124, 7560,10887, 24496, 43548 },
            /*44 Zachariah    */ { 2981, 4657, 6706, 9128,11923,15089,18629,26826, 60358,107303 },
            /*45 Maiden       */ {  473,  740, 1065, 1450, 1894, 2397, 2959, 4261,  9588, 17045 },
            /*46 JackInBox    */ {  100,  156,  224,  305,  398,  504,  622,  896,  2016,  3583 },
            /*47 Unused       */ {  100,  156,  224,  305,  398,  504,  622,  896,  2016,  3583 },
        };
        int lvIdx = std::clamp(level, 1, 10) - 1;
        return (tid < 48u) ? kRaw[tid][lvIdx] : 300;
    }

    // v29.0 Block A6-0 / A6-11: Team ranged/caster threat value (protects glass cannons in Heal & prioritizes
    // them for sniper Thunderbolt/Inferno at their exact spell-unlock breakpoints: Warlock Lv4/8, DarkElf Lv4/8,
    // Wizard Lv5/9, ElvenArcher Lv4/8, Fairy Lv4+, Monk army-heal!).
    inline int rangedThreatValue(uint8_t tid, int level) {
        int lv = std::clamp(level, 1, 10);
        if (tid == 5u /*Warlock*/ || tid == 34u /*Almeric*/) {
            int base = (lv >= 8) ? (1900 + (lv - 8) * 650) : ((lv >= 4) ? (750 + (lv - 4) * 260) : (260 + lv * 95));
            return (tid == 34u) ? (base + 500) : base;
        }
        if (tid == 16u /*Wizard*/) {
            return (lv >= 5) ? (1250 + (lv - 5) * 420) : (320 + lv * 120);
        }
        if (tid == 6u /*DarkElf*/ || tid == 36u /*Zenobia*/) {
            int base = (lv >= 8) ? (1700 + (lv - 8) * 550) : ((lv >= 4) ? (820 + (lv - 4) * 210) : (250 + lv * 90));
            return (tid == 36u) ? (base + 300) : base;
        }
        if (tid == 17u /*Elf*/) {
            return (lv >= 8) ? (1750 + (lv - 8) * 550) : ((lv >= 4) ? (860 + (lv - 4) * 220) : (280 + lv * 100));
        }
        if (tid == 20u /*Fairy*/) {
            return (lv >= 4) ? (900 + (lv - 4) * 360) : (340 + lv * 130);
        }
        if (tid == 19u /*Monk*/) {
            return 750 + lv * 340;  // Army Heal + anti-Undead!
        }
        return 0;
    }

    inline int effectiveUnitValue(uint8_t tid, int level) {
        return std::max(rawPower1v1(tid, level), rangedThreatValue(tid, level));
    }

    int countLivingHostileKeepers(dk2::MyComputerPlayer *cp);
    int countLivingAlliedKeepers(dk2::MyComputerPlayer *cp);
    bool isMultiKeeperFfa(dk2::MyComputerPlayer *cp);
    bool isTeamKeeperMode(dk2::MyComputerPlayer *cp);
    int findFallenSpoilsSlotNear(const PlayerTactics &tactics, int x, int y, uint32_t tick);
    bool isHornyWarchestHeld(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                             uint32_t tick, int *outFloor = nullptr);
    bool canSkeletonEnterCombatPit(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                                   const dk2::CCreature *c);
    char tickSmartImpDigFerry(dk2::MyComputerPlayer *cp, char tendancySpeedLeft);

    // v28.0 Phase E (E4): Condensed DK2 v1.70 Creature Power Tier table (48 types x 10 levels, ~960B,
    // by @coolkid696969) for equal-power Combat Pit Buddy System pairing (hard ceiling <= 2.2x ratio!).
    inline uint16_t creaturePowerTier(uint8_t tid, int level) {
        static constexpr uint16_t kPower[48][10] = {
            /* 0 None         */ { 250, 250, 250, 250, 250, 250, 250, 250, 250, 250 },
            /* 1 Imp          */ { 250, 250, 250, 250, 250, 250, 250, 250, 250, 250 },
            /* 2 PrinceTrist  */ {2000,2000,3000,4000,6000,6000,8000,10000,10000,10000},
            /* 3 BileDemon    */ { 750,2000,2000,3000,3000,4000,6000,8000,10000,10000},
            /* 4 DarkMistress */ { 500, 750,1000,2000,2000,2000,3000,4000,8000,10000},
            /* 5 Warlock      */ { 250, 250, 250, 250, 250, 250, 250, 500, 750, 750 },
            /* 6 DarkElf      */ { 250, 250, 250, 250, 500, 500, 500, 500, 750,1000 },
            /* 7 Goblin       */ { 250, 250, 250, 500, 500, 750, 750,1000,3000,4000 },
            /* 8 Vampire      */ { 750,1000,2000,2000,3000,3000,4000,6000,10000,10000},
            /* 9 Skeleton     */ { 250, 250, 500, 500, 750, 750,1000,2000,3000,6000 },
            /*10 Troll        */ { 250, 250, 250, 250, 500, 500, 500, 750,2000,3000 },
            /*11 Salamander   */ { 250, 500, 500, 750, 750,1000,2000,2000,4000,8000 },
            /*12 Firefly      */ { 250, 250, 250, 250, 250, 500, 500, 750,2000,3000 },
            /*13 Knight       */ { 750,1000,2000,2000,3000,3000,4000,6000,10000,10000},
            /*14 Dwarf        */ { 250, 250, 250, 250, 500, 500, 500, 750,2000,3000 },
            /*15 Giant        */ { 500, 750,2000,2000,2000,3000,3000,6000,10000,10000},
            /*16 Wizard       */ { 250, 250, 250, 250, 500, 500, 500, 750,1000,2000 },
            /*17 Elf          */ { 250, 250, 250, 500, 500, 500, 500, 750,1000,2000 },
            /*18 Thief        */ { 250, 250, 500, 500, 750, 750,1000,2000,3000,6000 },
            /*19 Monk         */ { 250, 500, 500, 750, 750,1000,2000,2000,4000,8000 },
            /*20 Fairy        */ { 250, 250, 250, 500, 500, 500, 750,1000,2000,4000 },
            /*21 KingReginald */ {2000,3000,6000,6000,8000,10000,10000,10000,10000,10000},
            /*22 BlackKnight  */ {1000,2000,2000,3000,4000,6000,6000,8000,10000,10000},
            /*23 DarkAngel    */ {1000,2000,3000,3000,4000,6000,8000,10000,10000,10000},
            /*24 Rogue        */ { 250, 500, 500, 750,1000,2000,2000,2000,6000,8000 },
            /*25 Guard        */ { 500, 750,1000,2000,2000,3000,3000,4000,10000,10000},
            /*26 PrinceFelix  */ {2000,2000,3000,4000,6000,6000,8000,10000,10000,10000},
            /*27 HornedReaper */ {3000,4000,6000,8000,10000,10000,10000,10000,10000,10000},
            /*28 StoneKnight  */ { 750,1000,2000,2000,3000,3000,4000,6000,10000,10000},
            /*29 LordOfLand   */ {2000,2000,3000,4000,6000,6000,8000,10000,10000,10000},
            /*30 RoyalGuard   */ {2000,2000,3000,4000,6000,6000,8000,10000,10000,10000},
            /*31 PrinceBalder */ {2000,2000,3000,4000,6000,6000,8000,10000,10000,10000},
            /*32 EliteFly     */ { 250, 250, 500, 500, 500, 750, 750,2000,3000,6000 },
            /*33 EliteGoblin  */ { 250, 500, 500, 750, 750,1000,2000,2000,4000,8000 },
            /*34 Almeric      */ { 250, 250, 250, 250, 250, 250, 250, 500, 750, 750 },
            /*35 Knud         */ { 250, 250, 500, 500, 750, 750,1000,2000,3000,6000 },
            /*36 Zenobia      */ { 250, 250, 250, 250, 500, 500, 500, 500, 750,1000 },
            /*37 Bane         */ { 250, 250, 500, 500, 750,1000,1000,2000,4000,6000 },
            /*38 Dominique    */ { 750,1000,2000,2000,3000,4000,4000,6000,10000,10000},
            /*39 Furnace      */ { 500, 500, 750,1000,2000,2000,2000,3000,8000,10000},
            /*40 Gervaise     */ { 500, 750,1000,2000,2000,2000,3000,4000,8000,10000},
            /*41 Bloz         */ { 750,2000,2000,3000,3000,4000,6000,8000,10000,10000},
            /*42 Kessler      */ {2000,2000,3000,4000,6000,6000,8000,10000,10000,10000},
            /*43 Kaleb        */ {2000,2000,3000,4000,6000,8000,8000,10000,10000,10000},
            /*44 Zachariah    */ {3000,6000,8000,10000,10000,10000,10000,10000,10000,10000},
            /*45 Maiden       */ { 500, 750,2000,2000,2000,3000,3000,6000,10000,10000},
            /*46 JackInBox    */ { 250, 250, 250, 250, 250, 250, 250, 250, 250, 250 },
            /*47 Unused       */ { 250, 250, 250, 250, 250, 250, 250, 250, 250, 250 },
        };
        int lvIdx = std::clamp(level, 1, 10) - 1;
        return (tid < 48u) ? kPower[tid][lvIdx] : 500u;
    }

    // v29.0 A4-1 (#66): Team combat power combining accurate 1v1 creaturePowerTier (250..10,000) scaled by HP%
    // PLUS ranged/caster support value when protected by a frontline melee screen (so glass cannons keep team value!).
    inline int effectiveTeamCombatPower(const dk2::CCreature *c, bool hasTankScreen = true) {
        if (!c || c->f3C_health <= 0) return 0;
        int lv = std::clamp((int) c->level, 1, 10);
        int base1v1 = (int) creaturePowerTier(c->typeId, lv);
        int hpPct = std::clamp(patch::smart_ai::creatureHealthPercent(c), 10, 100);
        int supportBonus = 0;
        if (hasTankScreen) {
            uint8_t tid = c->typeId;
            if (tid == 5u /*Warlock*/ || tid == 34u /*Almeric*/ || tid == 16u /*Wizard*/) {
                supportBonus = (lv >= 4) ? (600 + (lv - 4) * 280) : (lv * 140);
            } else if (tid == 19u /*Monk*/) {
                supportBonus = 500 + lv * 220;  // Army Heal + anti-Undead!
            } else if (tid == 6u /*DarkElf*/ || tid == 36u /*Zenobia*/
                       || tid == 17u /*Elf*/ || tid == 20u /*Fairy*/) {
                supportBonus = 250 + lv * 180;
            }
        }
        return ((base1v1 + supportBonus) * (40 + hpPct * 60 / 100)) / 100;
    }

    // v29.0 A16-101 (Mathematical CombatPit Matchmaking SSOT):
    // Lv1-3 fragile casters/ranged (450 HP Warlock/DarkElf/Wizard/Fairy) drop 100%->15% in 3.5s against Melee
    // (12.7% duty cycle = 213 XP/min vs 730-775 XP/min = 3.4x faster against Ranged/Magic peers!).
    inline bool isRangedOrMagicTypeId(uint8_t tid) {
        return tid == 5u /*Warlock*/ || tid == 6u /*DarkElf*/ || tid == 16u /*Wizard*/
               || tid == 17u /*Elf*/ || tid == 20u /*Fairy*/ || tid == 34u /*Almeric*/
               || tid == 36u /*Zenobia*/;
    }

    inline bool isFragileNoviceCaster(uint8_t tid, int lv) {
        if (lv > 3) return false;
        return tid == 5u /*Warlock*/ || tid == 6u /*DarkElf*/ || tid == 16u /*Wizard*/
               || tid == 17u /*Elf*/ || tid == 20u /*Fairy*/ || tid == 34u /*Almeric*/
               || tid == 36u /*Zenobia*/;
    }

    // Hard Buddy System safety invariant: maxPower <= 2.2x minPower (or <= 2.8x when allow28x for Lv<=4 / Heal ready,
    // unblocking BlackKnight Lv2 + Mistress/Salamander while still preventing Lv8 veterans oneshotting Lv1 novices!),
    // PLUS v29.0 A16-101: NEVER pair Lv1-3 fragile casters (Warlock/DarkElf/Wizard/Fairy) against Melee!
    inline bool areCombatPitBuddiesCompatible(uint8_t tidA, int lvA, uint8_t tidB, int lvB, bool allow28x = false) {
        if ((isFragileNoviceCaster(tidA, lvA) && !isRangedOrMagicTypeId(tidB))
            || (isFragileNoviceCaster(tidB, lvB) && !isRangedOrMagicTypeId(tidA))) {
            return false;
        }
        int pA = (int) creaturePowerTier(tidA, lvA);
        int pB = (int) creaturePowerTier(tidB, lvB);
        int lo = std::min(pA, pB);
        int hi = std::max(pA, pB);
        int maxRatio10 = allow28x ? 28 : 22;
        return hi * 10 <= lo * maxRatio10;
    }

    // v29.0 A16-130 + v30.0 Wave E7-1 (Binary-Exact CombatPit Matchmaking SSOT):
    // Keeps 100% hard shield protecting Lv1-3 fragile casters from Melee & Skeleton shatter guard (2.8x/3.5x),
    // while stepping maxRatio10 by level gap under DK2's 25/128 (19.53%) CombatPit damage multiplier (0x004B2ECE)
    // and 6x Lv1 HP spread (Creatures.kwd +0xF0C: BileDemon 6000 vs Troll 1000)!
    inline bool areCombatPitBuddiesCompatible(const dk2::CCreature *a, const dk2::CCreature *b, bool allow28x = false) {
        if (!a || !b) return false;
        int lvA = std::clamp((int) a->level, 1, 10);
        int lvB = std::clamp((int) b->level, 1, 10);
        if ((isFragileNoviceCaster(a->typeId, lvA) && !isRangedOrMagicTypeId(b->typeId))
            || (isFragileNoviceCaster(b->typeId, lvB) && !isRangedOrMagicTypeId(a->typeId))) {
            return false;
        }
        if (std::abs(lvA - lvB) > 4) return false;
        int lvGap = std::abs(lvA - lvB);
        int hpA = std::max(100, maxHealthFor(a));
        int hpB = std::max(100, maxHealthFor(b));
        int lo = std::min(hpA, hpB);
        int hi = std::max(hpA, hpB);
        int maxRatio10 = 32;
        if (isSkeletonCreature(a) || isSkeletonCreature(b)) {
            maxRatio10 = allow28x ? 35 : 28;
        } else if (lvGap <= 1) {
            // v30.0 Wave E8-2: Cap LvGap<=1 ratio at 4.5x/3.8x (down from 6.5x) to stop extreme Pit HP burn!
            maxRatio10 = allow28x ? 45 : 38;
        } else if (lvGap == 2) {
            maxRatio10 = allow28x ? 40 : 34;
        } else {
            maxRatio10 = allow28x ? 35 : 28;
        }
        return hi * 10 <= lo * maxRatio10;
    }

    // Unified check: spell is genuinely pending research (status == 2), NOT disabled on map (0/4) or unlocked (3)!
    inline bool isSpellPendingResearch(const dk2::MyComputerPlayer *cp, int spellId) {
        return cp && cp->cplayer && cp->cplayer->fun_4BAFA0(spellId) == 2;
    }
    struct PortalSpeciesBudget {
        int portalCap = 15;
        int ownedPortals = 1;
        int blackKnightCap = 0;   // CombatPit isCenterTile count (3x3=1, 4x3=2, 4x4=4, 5x5=9)
        int darkAngelCap = 0;     // 2 per 5x5 Temple
        int warlockCap = 0;       // Library totalCapacity
        int mistressCap = 0;      // TortureRoom totalCapacity
        int bileTrollCap = 0;     // Workshop/Hatchery totalCapacity
        int otherCap = 2;         // Goblin(1) + Firefly(1) + Training/GuardPost/Casino
        int speciesCapTotal = 2;
        int speciesDeficit = 0;   // max(0, portalCap - speciesCapTotal)
    };
    PortalSpeciesBudget computePortalSpeciesBudget(dk2::MyComputerPlayer *cp, const RoomInventory &inv);
    void evaluateTwoStageArchetypeSpecialization(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                                 const RoomInventory &inv, uint32_t tick);
    const char *strategicPostureName(PlayerTactics::StrategicPosture p);
    void updateUnifiedStrategicPosture(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                       const PlayerEconomyStats *stats, const RoomInventory *inv, uint32_t tick);
    bool computeAttackRouteOrder(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 int goalX, int goalY, uint32_t tick);
    void recordKillzoneFailure(PlayerTactics &tactics, int x, int y, uint32_t tick);
    bool isTileInFortifiedKillzone(const PlayerTactics &tactics, int x, int y, uint32_t tick);
    const std::vector<uint8_t> *getHeartConnectedGrid(dk2::MyComputerPlayer *cp, bool blockHostileDoors = true);
    int buildRoomReservationTable(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, RoomReservation outRects[16]);
    bool isSecondCombatPitAllowed(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics,
                                  const RoomInventory &inv, const PlayerEconomyStats *stats,
                                  int money, bool inSiege);
    // v29.0 A16-115: Unified Single Source of Truth for effective Portal creature cap!
    // On Skirmish maps DK2 sets CPlayer::maxCreatures == 0; derive honest cap from owned Entrance count (15 per Portal).
    inline int computeEffectivePortalCap(dk2::MyComputerPlayer *cp) {
        if (!cp || !cp->cplayer) return 15;
        int rawCap = (int) cp->cplayer->maxCreatures;
        if (rawCap > 0) return rawCap;
        int ownedPortals = 0;
        uint16_t rt = cp->cplayer->roomList;
        for (int g = 0; g < 128 && isValidRoomTag(rt); ++g) {
            const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[rt];
            if (!rm) break;
            if (!rm->destroyed && !rm->beingDeleted && rm->typeId == CRoom_typeId_Entrance) {
                ++ownedPortals;
            }
            if (rm->playerRoomListNodeY == rt) break;
            rt = rm->playerRoomListNodeY;
        }
        return std::max(15, std::max(1, ownedPortals) * 15);
    }

    // v30.0 Wave E16-P0-1 (Binary-Verified DKII-DX.EXE 0x004D9A88..0x004D9AC5):
    // CRoom::health (250,000) is the indestructible floor slab HP (always 100% until instant death 0%).
    // Real Dungeon Heart HP lives on the auto-placed Crystal CObject (typeId == 0x0D) in
    // heartRm->autoPlacedObjectList (+0x0E), linked via obj->autoPlacedObjectNode.y (+0x12A),
    // with current HP in obj->f3C_health (+0x40) and max HP in dk2::g_pObj6F2550->f3FB (+0x3FB).
    inline int readDungeonHeartCrystalHealth(const dk2::CRoom *heartRm, int &outMaxHp) {
        int cfgMax = (dk2::g_pObj6F2550 && dk2::g_pObj6F2550->f3FB > 0)
                     ? dk2::g_pObj6F2550->f3FB : 4000;
        outMaxHp = cfgMax;
        if (!heartRm || heartRm->destroyed || heartRm->beingDeleted) {
            return 0;
        }
        uint16_t oTag = heartRm->autoPlacedObjectList;
        for (int guard = 0; guard < 64 && oTag > 0u && oTag < 4096u; ++guard) {
            if (!dk2::sceneObjectsPresent[oTag]) break;
            auto *th = (dk2::CThing *) dk2::sceneObjects[oTag];
            if (!th || th->fE_type != 2u) break;
            auto *obj = (dk2::CObject *) th;
            uint16_t nextTag = obj->autoPlacedObjectNode.y;
            if (obj->typeId == 0x0Du) {
                int hp = std::max(0, obj->f3C_health);
                if (hp > outMaxHp) outMaxHp = hp;
                return hp;
            }
            if (nextTag == oTag) break;
            oTag = nextTag;
        }
        return 0;
    }

    // v29.0 A16-111/114 + v30.0 Wave E16-P0-1: Unified read-only own DungeonHeart Crystal HP% SSOT (zero maphack)
    inline int computeOwnHeartHpPercent(dk2::MyComputerPlayer *cp, PlayerTactics &tactics) {
        if (!cp || !cp->cplayer) return 0;
        dk2::CRoom *ownHeartRm = nullptr;
        if (cp->cplayer->findRoomOfType(CRoom_typeId_DungeonHeart, &ownHeartRm) == 0
            || !ownHeartRm || ownHeartRm->destroyed || ownHeartRm->beingDeleted) {
            return 0;
        }
        int maxH = 4000;
        int curH = readDungeonHeartCrystalHealth(ownHeartRm, maxH);
        if (curH <= 0) return 0;
        if (maxH > tactics.initialHeartHealth) {
            tactics.initialHeartHealth = maxH;
        }
        int refMaxH = std::max(1, std::max(tactics.initialHeartHealth, maxH));
        return std::clamp((int) ((int64_t) curH * 100LL / refMaxH), 0, 100);
    }

    inline int computeOwnHeartHpPercent(dk2::MyComputerPlayer *cp, const PlayerTactics &tactics) {
        if (!cp || !cp->cplayer) return 0;
        dk2::CRoom *ownHeartRm = nullptr;
        if (cp->cplayer->findRoomOfType(CRoom_typeId_DungeonHeart, &ownHeartRm) == 0
            || !ownHeartRm || ownHeartRm->destroyed || ownHeartRm->beingDeleted) {
            return 0;
        }
        int maxH = 4000;
        int curH = readDungeonHeartCrystalHealth(ownHeartRm, maxH);
        if (curH <= 0) return 0;
        int refMaxH = std::max(1, std::max(tactics.initialHeartHealth, maxH));
        return std::clamp((int) ((int64_t) curH * 100LL / refMaxH), 0, 100);
    }

    // v29.0 A16-121 (Binary-Verified DKII-DX.EXE 0x00463488 setEatJob, 0x0046F4A4 setSleepJob):
    // Unified SSOT protecting creatures that are eating, sleeping, making a home, collecting Payday,
    // or physically inside Hatchery / Lair (recovering/sleeping) / Treasury (getting paid) so role-micro
    // NEVER yanks hungry Warlocks/Trolls off Hatchery into an endless 120t loop!
    inline bool isCreatureSatisfyingBasicNeed(const dk2::MyComputerPlayer *cp, dk2::CCreature *c) {
        if (!cp || !cp->cplayer || !c) return false;
        int job = c->cstate.fun_478050();
        if (job == 13 /*FindFood*/ || job == 16 /*Sleep*/ || job == 22 /*GetPaid*/) return true;
        uint32_t st = c->cstate.currentStateId;
        uint32_t ust = (uint32_t) c->cstate.utilityNewState;
        auto isNeedState = [](uint32_t s) -> bool {
            // BIN(DKII-DX.EXE): Eat 0x5B..0x5E (0x00463488..0x004639E0), Home/Sleep 0x50..0x54 (0x0046F4A4),
            // Payday 0xAD..0xAF, 0xBB, 0xBD (0x00471E9B..0x0047272F)
            return (s >= 0x5Bu && s <= 0x5Eu)
                   || (s >= 80u && s <= 84u)
                   || (s >= 0xADu && s <= 0xAFu)
                   || s == 0xBBu || s == 0xBDu;
        };
        // BIN(DKII-DX.EXE): CState_setCurrentState_476D30 NEVER clears fDF_utilityNewState (+0xDF)!
        // fDF_utilityNewState is ONLY live during utility transit states st=6(gotoLoc)/7(gotoRoom)/8(gotoObj)/9!
        if (isNeedState(st) || (st >= 6u && st <= 9u && isNeedState(ust))) return true;
        // BIN(DKII-DX.EXE 0x00487514 & 0x004BE20F): NEVER check c->getPaid (+0x3E2) — it is skipFirstPayday
        // (initialized to 1 on freshly spawned Portal creatures for 3000-5000t, NOT "currently getting paid"!)
        if (c->paymentNeeded > 0 && cp->cplayer->money >= (int) c->paymentNeeded) return true;
        // Room-based protection (uses tile roomId fallback so roomId==0 inside Hatchery/Lair is never missed!)
        uint16_t rTag = c->roomId;
        if (!isValidRoomTag(rTag) && cp->world) {
            int tx = c->f16_pos.x >> 12;
            int ty = c->f16_pos.y >> 12;
            if (cp->world->v_testCoordsInBounds_509090((uint32_t) tx, (uint32_t) ty)) {
                dk2::MyMapElement *me = cp->world->v_getMapElem(tx, ty);
                if (me) rTag = (uint16_t) (me->_roomIdFFF & 0x0FFFu);
            }
        }
        if (isValidRoomTag(rTag)) {
            const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[rTag];
            if (rm && !rm->destroyed && !rm->beingDeleted && rm->playerId == cp->cplayer->f0_tagId) {
                if (rm->typeId == kRoomHatchery && c->typeId != 9u && c->typeId != 37u
                    && c->typeId != 8u && c->typeId != 42u) {
                    return true;  // Never yank a living feeder out of own Hatchery before finishing its chicken!
                }
                if (rm->typeId == kRoomLair
                    && (c->lairId == 0u || c->cstate.anger.state > 0
                        || patch::smart_ai::creatureHealthPercent(c) < 82)) {
                    return true;  // Hold homeless/angry-calming/wounded in Lair; active sleep caught by job==16 & st 80..84!
                }
                if ((rm->typeId == CRoom_typeId_Temple || rm->typeId == CRoom_typeId_Casino)
                    && c->cstate.anger.state > 0) {
                    return true;  // Never yank angry creature calming in Temple/Casino back to Library/Workshop!
                }
                if (rm->typeId == CRoom_typeId_Treasury && c->paymentNeeded > 0) {
                    return true;
                }
            }
        }
        return false;
    }

    // v29.0 A16-122 (Binary-Verified CCreature.h + CState.h):
    // Unified SSOT detecting an Imp carrying/dragging ANY cargo (Special box, trap/door crate, gold,
    // corpse, prisoner) so tickProWorkSlap NEVER slaps carrying Imps and knocks cargo off their hands!
    inline bool isImpCarryingCargo(const dk2::CCreature *imp) {
        if (!imp) return false;
        if (imp->carryingId != 0u || imp->draggingId != 0u) return true;
        if (imp->goldHeld > 0 || imp->cstate.data_carriedGold > 0) return true;
        uint32_t st = imp->cstate.currentStateId;
        if (st == 27u /*collectingGold*/ || st == 28u || st == 29u /*takingGoldToTreasury*/) return true;
        uint8_t lt = imp->cstate.impJobData_lastTaskType;
        return (lt == 7u || lt == 8u || lt == 9u || lt == 10u || lt == 12u || lt == 13u);
    }

    int countHomeHatcherySlabs(dk2::MyComputerPlayer *cp, int maxHeartDist = 18);
    // v29.0 A16-105: Unified SSOT home Hatchery slab target (~1.25 slabs per living fighter, clamped 20..38)
    inline int desiredHomeHatcherySlabs(int livingCombat) {
        return std::clamp(std::max(20, (livingCombat * 5 + 3) / 4), 20, 38);
    }
    int countRoomsOfType(dk2::MyComputerPlayer *cp, int roomType);
    bool isTileConnectedToHeart(dk2::MyComputerPlayer *cp, uint16_t targetX, uint16_t targetY);
    bool findFurthestSafeOwnFrontierTileToward(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH,
        int goalX, int goalY, int maxWalkSteps,
        int &outX, int &outY, int &outWalkDist);
    // v30.0 Wave E17-4/E17-5/E17-6/E17-7: Zero-alloc fair visible open-passability BFS helpers
    void computeFairLocalWalkBfs(
        dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
        const std::vector<uint8_t> &visGrid, int visW, int visH,
        const int *seedX, const int *seedY, int seedCount,
        int maxDist, int &outMapW, int &outMapH);
    int fairBoundedLocalWalkDist(
        dk2::MyComputerPlayer *cp,
        const std::vector<uint8_t> &visGrid, int visW, int visH,
        int sx, int sy, int gx, int gy, int maxDist);
    int countLibraryBookcaseTiles(dk2::CWorld *world, dk2::CPlayer *player);
    bool roomHasFreeBookcaseSlot(dk2::CWorld *world, const dk2::CRoom *r);
    bool hasFreeLibraryBookcaseSlot(dk2::CWorld *world, dk2::CPlayer *player);
    bool hasFreeLibraryBookcaseSlotCached(dk2::MyComputerPlayer *cp);
    int computeEffHornyMinMana(const dk2::CPlayer *pl);
    bool shouldDeferNonHeroTorture(const PlayerTactics *tactics, const RoomInventory &inv, int money);
    bool isHornyManaBankingActive(dk2::MyComputerPlayer *cp, PlayerTactics *tactics, uint32_t tick);
    bool isCreatureHornedReaper(const dk2::CWorld *world, const dk2::CCreature *c);
    void recordSightOfEvilReveal(PlayerTactics &tactics, int x, int y, uint32_t tick);
    uint32_t computeEmptyContactSightBackoff(uint8_t emptySightStreak);
    bool isPointInSightDanger(const PlayerTactics &tactics, int x, int y, uint32_t tick);
    bool tryCastFairSightOfEvil(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                int targetX, int targetY, const char *kindName,
                                uint32_t tick, int contactIdx = -1,
                                bool isUrgentCombat = false, bool bypassHornyBank = false);
    void updateGoldFlowSample(int curMoney, uint32_t tick, bool &init, int &sampleMoney,
                              uint32_t &sampleTick, int &netPer300Ticks);
    void updateRollingStatWindow(int curMined, int curSpent, uint32_t tick, bool &init,
                                 uint32_t &windowTick, int &baseMined, int &baseSpent,
                                 int &outMinedWindow, int &outSpentWindow);
    PlayerTactics::MacroPhase classifyMacroPhase(uint32_t tick, const PlayerEconomyStats &stats,
                                                   const RoomInventory &inv, bool underSiege,
                                                   const SituationAssessment *sit,
                                                   int researchedTotal, int goldMinedWindow);
    void computeSituationAssessment(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                                    PlayerEconomyStats &outStats, RoomInventory &outInv);
    uint32_t hashDecisionStrings(const char *a, const char *b, const char *c);
    void logAiDecision(dk2::MyComputerPlayer *cp, PlayerTactics *tactics, uint32_t tick,
                       const char *domain, const char *chosen, const char *alts, const char *reason);
    void tickContextTelemetryEvents(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                    const PlayerEconomyStats &stats, const RoomInventory &inv,
                                    uint32_t tick);
    void emitAiTelemetrySnapshot(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                 const PlayerEconomyStats &stats, const RoomInventory &inv, uint32_t tick);
    void emitMatchAnalyticsSummary(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                   const PlayerEconomyStats &stats, const RoomInventory &inv, uint32_t tick);
    bool isFastScoutCreature(const dk2::CCreature *c);
    bool isSolidOrBlockedTile(dk2::CWorld *world, int x, int y);
    void refreshChokepoints(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    bool tryBuildPlannedRoomDirectly(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                     int roomType, uint32_t tick);
    bool tryCarveRoomPocketNearBase(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                     int roomType, uint32_t tick);
    void runStaticMapBriefing(dk2::MyComputerPlayer *cp, PlayerTactics &tactics);
    void tickBriefingFlankPlanner(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    void updateMacroStrategy(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                             const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv);
    void updateProactiveState(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick,
                              const PlayerEconomyStats *cachedStats, const RoomInventory *cachedInv);
    void tickGoldStallWatchdog(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    void tickMacroMoodCare(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    void flushPendingHumanRoom(uint32_t tick);
    void flushPendingHumanDig(uint32_t tick);

    // ---- v27.0 Audit Fix (2.5): 100% VERIFIED directly from Data/editor/Creatures.kwd (DK2 v1.70) ----
    constexpr uint8_t CCreature_typeId_Imp            = 1u;
    constexpr uint8_t CCreature_typeId_PrinceTristran = 2u;
    constexpr uint8_t CCreature_typeId_BileDemon      = 3u;
    constexpr uint8_t CCreature_typeId_DarkMistress   = 4u;
    constexpr uint8_t CCreature_typeId_Warlock        = 5u;
    constexpr uint8_t CCreature_typeId_DarkElf        = 6u;
    constexpr uint8_t CCreature_typeId_Goblin         = 7u;
    constexpr uint8_t CCreature_typeId_Vampire        = 8u;
    constexpr uint8_t CCreature_typeId_Skeleton       = 9u;
    constexpr uint8_t CCreature_typeId_Troll          = 10u;
    constexpr uint8_t CCreature_typeId_Salamander     = 11u;
    constexpr uint8_t CCreature_typeId_Firefly        = 12u;
    constexpr uint8_t CCreature_typeId_HeroKnight     = 13u;
    constexpr uint8_t CCreature_typeId_Dwarf          = 14u;
    constexpr uint8_t CCreature_typeId_Giant          = 15u;
    constexpr uint8_t CCreature_typeId_Wizard         = 16u;
    constexpr uint8_t CCreature_typeId_ElvenArcher    = 17u;
    constexpr uint8_t CCreature_typeId_Thief          = 18u;
    constexpr uint8_t CCreature_typeId_Monk           = 19u;
    constexpr uint8_t CCreature_typeId_Fairy          = 20u;
    constexpr uint8_t CCreature_typeId_KingReginald   = 21u;
    constexpr uint8_t CCreature_typeId_BlackKnight    = 22u;
    constexpr uint8_t CCreature_typeId_DarkAngel      = 23u;
    constexpr uint8_t CCreature_typeId_Rogue          = 24u;
    constexpr uint8_t CCreature_typeId_Guard          = 25u;
    constexpr uint8_t CCreature_typeId_PrinceFelix    = 26u;
    constexpr uint8_t CCreature_typeId_HornedReaper   = 27u;
    constexpr uint8_t CCreature_typeId_StoneKnight    = 28u;
    constexpr uint8_t CCreature_typeId_LordOfTheLand  = 29u;
    constexpr uint8_t CCreature_typeId_RoyalGuard     = 30u;
    constexpr uint8_t CCreature_typeId_PrinceBalder   = 31u;
    constexpr uint8_t CCreature_typeId_EliteFirefly   = 32u;
    constexpr uint8_t CCreature_typeId_EliteGoblin    = 33u;
    constexpr uint8_t CCreature_typeId_EliteAlmeric   = 34u;  // Unique Warlock
    constexpr uint8_t CCreature_typeId_EliteKnud      = 35u;  // Unique Troll
    constexpr uint8_t CCreature_typeId_EliteZenobia   = 36u;  // Unique Dark Elf
    constexpr uint8_t CCreature_typeId_EliteBane      = 37u;  // Unique Skeleton
    constexpr uint8_t CCreature_typeId_EliteDominique = 38u;  // Unique Mistress
    constexpr uint8_t CCreature_typeId_EliteFurnace   = 39u;  // Unique Salamander
    constexpr uint8_t CCreature_typeId_EliteGervaise  = 40u;  // Unique Rogue
    constexpr uint8_t CCreature_typeId_EliteBloz      = 41u;  // Unique Bile Demon
    constexpr uint8_t CCreature_typeId_EliteKessler   = 42u;  // Unique Vampire
    constexpr uint8_t CCreature_typeId_EliteKaleb     = 43u;  // Unique Black Knight
    constexpr uint8_t CCreature_typeId_EliteZachariah = 44u;  // Unique Dark Angel
    constexpr uint8_t CCreature_typeId_Maiden         = 45u;
    constexpr uint8_t CCreature_typeId_Jack           = 46u;

    inline bool isPrimaryMeleeTankType(uint8_t tid) {
        return tid == CCreature_typeId_BlackKnight || tid == CCreature_typeId_EliteKaleb
               || tid == CCreature_typeId_BileDemon || tid == CCreature_typeId_EliteBloz
               || tid == CCreature_typeId_HeroKnight || tid == CCreature_typeId_Giant
               || tid == CCreature_typeId_Troll || tid == CCreature_typeId_EliteKnud;
    }

    bool isArenaCombatEmergency(dk2::MyComputerPlayer *cp, const PlayerTactics *tactics);
    const PlayerTactics::BeliefBlackboard &refreshBeliefBlackboard(dk2::MyComputerPlayer *cp,
                                                                   PlayerTactics &tactics);

    // ---- v27.0 Wave 2: Tactical Engine (MapPassport, InfluenceMaps, Gambits, TempoMode, Breaches) ----
    const char *gambitName(PlayerTactics::GambitKind g);
    const char *gambitPhaseName(PlayerTactics::GambitPhase p);
    const char *tempoModeName(PlayerTactics::TempoModeKind m);
    void computeMapPassport(dk2::MyComputerPlayer *cp, PlayerTactics &tactics);
    void updateInfluenceMaps(dk2::MyComputerPlayer *cp, PlayerTactics &tactics, uint32_t tick);
    int sampleInfluenceThreat(const PlayerTactics &tactics, int tileX, int tileY);
    int sampleInfluenceVulnerability(const PlayerTactics &tactics, int tileX, int tileY);
    bool findBestVulnerabilityFlankTarget(const PlayerTactics &tactics, int excludeX, int excludeY,
                                          int minSep, uint16_t &outX, uint16_t &outY, int &outScore);
    bool hasVisibleEnemyDoorOrTrapInBox(dk2::MyComputerPlayer *cp, const std::vector<uint8_t> &visGrid,
                                        int visW, int visH, int cx, int cy, int radius, bool doorsOnly);
    void updateWave2GambitAndTempo(dk2::MyComputerPlayer *cp, PlayerTactics &tactics,
                                   const PlayerEconomyStats &stats, const RoomInventory &inv, uint32_t tick);
    void recordHornySpearheadSummon(PlayerTactics &tactics, uint16_t targetX, uint16_t targetY, uint32_t tick);

    inline bool isRoomInActiveElitePattern(const PlayerTactics *tactics, uint16_t roomTag, uint8_t roomType) {
        if (!tactics || tactics->activeElitePattern == 0u) return false;
        if (tactics->eliteBaseRoomTag != 0u && tactics->eliteBaseRoomTag == roomTag) return true;
        if (tactics->eliteCornerRoomType != 0u && tactics->eliteCornerRoomType == roomType) return true;
        return false;
    }

    inline bool hasPlayerAttractedElite(const PlayerTactics *tactics, uint8_t patternIdx) {
        if (!tactics || patternIdx == 0u || patternIdx > 9u) return false;
        return (tactics->eliteAttractedMask & (uint16_t) (1u << (patternIdx - 1u))) != 0u;
    }

    inline int sellRoomSlabsSafe(dk2::MyComputerPlayer *cp, dk2::CRoom *room) {
        if (!cp || !cp->cplayer || !cp->world || !room) return 0;
        std::vector<dk2::Pos2ub> slabs;
        slabs.reserve(32);
        dk2::Pos2ub loc = room->firstSlab;
        uint16_t roomTag = room->f0_tagId;
        for (int guard = 0; guard < 128 && (loc.x != 0 || loc.y != 0); ++guard) {
            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) loc.x, (uint32_t) loc.y)) break;
            dk2::MyMapElement *mapElem = cp->world->v_getMapElem(loc.x, loc.y);
            if (!mapElem) break;
            dk2::Pos2ub nextLoc = mapElem->nextSlab;
            if ((mapElem->_roomIdFFF & 0x0FFF) == roomTag) {
                slabs.push_back(loc);
            }
            if (nextLoc.x == loc.x && nextLoc.y == loc.y) break;
            loc = nextLoc;
        }
        int soldSlabs = 0;
        for (const dk2::Pos2ub &slab : slabs) {
            int sx = (int) slab.x;
            int sy = (int) slab.y;
            if (!cp->world->v_testCoordsInBounds_509090((uint32_t) sx, (uint32_t) sy)) continue;
            if (!cp->world->fun_5092B0(sx, sy, (int16_t) cp->cplayer->f0_tagId)) continue;
            cp->world->rooms.sub_4F0840(sx, sy, sx, sy);
            int ok = cp->cplayer->destroyRoom(sx, sy, 1);
            cp->world->rooms.sub_4F09B0((uint32_t) sx, (uint32_t) sy, (uint32_t) sx, (uint32_t) sy);
            if (ok) ++soldSlabs;
        }
        if (soldSlabs > 0) {
            if (PlayerTactics *st = findTactics(cp)) {
                st->lastAiRoomSaleTick = cp->world->getGameTick();
            }
        }
        if (soldSlabs > 0) invalidateTickCaches(cp);
        return soldSlabs;
    }

    // ---- v29.0 Block A7-0 + A10 verified helpers (exact DK2 IDs, 0 magic typos!) ----
    inline bool isCreatureFearless(const dk2::CWorld *world, const dk2::CCreature *c, uint32_t tick) {
        if (!c) return false;
        return isSkeletonCreature(c) || isVampireCreature(c) || isDarkAngelCreature(c)
               || isCreatureHornedReaper(world, c)
               || ((c->stateFlags2 & 0x00002000u /*StateFlags2_CasinoGamblingFearless*/) != 0u)
               || (c->fearlessUntil > (int) tick);
    }

    // v29.0 A16-110: Binary-verified Fear Trap (Traps.kwd[8]: fear=600) resistance predicate!
    // Uses exact DK2 v1.70 GlobalVariables.kwd tid=2 (Obj6F2550+0xF3) fearThresholdMultiplier[1..10]:
    //   [100, 125, 150, 175, 200, 225, 250, 300, 400, 500]% * MyCreatureDataObj::fearThreshold (+0x696).
    // Passes Skeleton/Vampire/DarkAngel/Horny, BlackKnight Lv2+ (533*1.25=666>600), BileDemon Lv6+ (675), Mistress Lv6+ (601)!
    inline bool isCreatureResistantToFearTrap(const dk2::CWorld *world, const dk2::CCreature *c, uint32_t tick) {
        if (isCreatureFearless(world, c, tick)) return true;
        if (!c || !c->creatureData) return false;
        static constexpr int kFearMultPct[11] = {100, 100, 125, 150, 175, 200, 225, 250, 300, 400, 500};
        int lv = std::clamp((int) c->level, 1, 10);
        int effFearThreshold = ((int) c->creatureData->fearThreshold * kFearMultPct[lv]) / 100;
        return effFearThreshold > 600;
    }

    inline bool isHostileShootingDoor(const dk2::CDoor *d) {
        return d && d->typeId == 4u /*Magic Door*/ && d->blueprint == 0 && d->f3C_health > 0;
    }

    inline bool isHostileCombatTrap(dk2::CTrap *t, int &outRange, bool &outFiresRanged) {
        outRange = 0;
        outFiresRanged = false;
        if (!t || t->f3C_health <= 0 || t->v_f28_hasNoHealth()) return false;
        switch (t->typeId) {
        case 3u:  outRange = 7; outFiresRanged = true; return true;  // Sentry
        case 6u:  outRange = 6; outFiresRanged = true; return true;  // Lightning
        case 7u:  outRange = 5; outFiresRanged = true; return true;  // Freeze
        case 8u:  outRange = 5; outFiresRanged = true; return true;  // Fear
        case 5u:  outRange = 4; outFiresRanged = true; return true;  // Fireburst
        case 2u:  outRange = 3; outFiresRanged = true; return true;  // Boulder
        case 16u: outRange = 3; outFiresRanged = false; return true; // JackInBox
        default: return false;
        }
    }

    inline bool isCreatureSpectatingPit(const dk2::CCreature *c) {
        if (!c || c->f3C_health <= 0 || c->isInBattleFlag != 0) return false;
        if ((c->stateFlags & 0x00008000u /*StateFlags1_CombatPitFighter*/) != 0u) return false;
        if (!isValidRoomTag(c->roomId)) return false;
        const dk2::CRoom *rm = (const dk2::CRoom *) dk2::sceneObjects[c->roomId];
        return rm && !rm->destroyed && rm->typeId == kRoomCombatPit;
    }

    inline bool isTileInFiringZone(const PlayerTactics &tactics, int x, int y, uint32_t tick) {
        for (int i = 0; i < 12; ++i) {
            const auto &z = tactics.firingZones[i];
            if (z.untilTick <= tick || z.radius == 0u) continue;
            if (std::max(std::abs(x - (int) z.x), std::abs(y - (int) z.y)) <= (int) z.radius) {
                return true;
            }
        }
        return false;
    }

    inline bool isTileOrWorkPosInFiringZone(const PlayerTactics &tactics, int x, int y, uint32_t tick) {
        if (isTileInFiringZone(tactics, x, y, tick)) return true;
        static const int kO4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
        for (int d = 0; d < 4; ++d) {
            if (isTileInFiringZone(tactics, x + kO4[d][0], y + kO4[d][1], tick)) return true;
        }
        return false;
    }

    inline uint32_t getBodyRetryCooldownTicks(const PlayerTactics &tactics, uint16_t bodyTag, uint32_t tick) {
        for (int i = 0; i < 16; ++i) {
            const auto &b = tactics.bodyRetries[i];
            if (b.tag == bodyTag && b.lastTick > 0u && tick >= b.lastTick && (tick - b.lastTick) < 600u) {
                if (b.attempts >= 3u) return 240u;
                if (b.attempts == 2u) return 140u;
                return 90u;
            }
        }
        return 90u;
    }

    inline void recordBodyRetryAttempt(PlayerTactics &tactics, uint16_t bodyTag, uint32_t tick) {
        for (int i = 0; i < 16; ++i) {
            auto &b = tactics.bodyRetries[i];
            if (b.tag == bodyTag) {
                if (tick < b.lastTick || (tick - b.lastTick) >= 600u) b.attempts = 1u;
                else if (b.attempts < 10u) ++b.attempts;
                b.lastTick = tick;
                return;
            }
        }
        auto &slot = tactics.bodyRetries[tactics.bodyRetryNext & 15u];
        tactics.bodyRetryNext = (uint8_t) ((tactics.bodyRetryNext + 1u) & 15u);
        slot.tag = bodyTag;
        slot.attempts = 1u;
        slot.lastTick = tick;
    }

}  // namespace patch::smart_ai::detail

#endif  // FLAME_SMART_AI_INTERNAL_H
