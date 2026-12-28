//
// Created by DiaLight on 11/29/2025.
//

#include "options_section.h"
#include "imgui.h"
#include <cstring>


void Tooltip(const char* desc) {
    if (ImGui::BeginItemTooltip()) {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 25.0f);
        ImGui::TextUnformatted(desc);
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }
}
// Helper to display a little (?) mark which shows a tooltip when hovered.
// In your own code you may want to display an actual icon if you are using a merged icon fonts (see docs/FONTS.md)
void HelpMarker(const char* desc) {
    ImGui::TextDisabled("(?)");
    Tooltip(desc);
}

void OptionsSection::load() {
    _roots.clear();
    _options.clear();
    struct root_idx_t {
        int idx;
        std::map<std::string, int> byCategories;
    };
    std::map<std::string, root_idx_t> byRoots;
    flame_config::iterateDefinedOptions([&](flame_config::defined_flame_option& opt) {
        if(opt.group == flame_config::OG_HiddenState) return;
        if(opt.group == flame_config::OG_GameProgress) return;
        std::string path(opt.path);

        root_idx_t *pRoot = nullptr;
        {
            auto pos = path.find(':');
            std::string root;
            if(pos != std::string::npos) {
                root = path.substr(0, pos);
                path = path.substr(pos + 1);
            }
            auto root_it = byRoots.find(root);
            if(root_it == byRoots.end()) {
                auto &r = _roots.emplace_back();
                r.name = root;
                auto it2 = byRoots.insert(std::make_pair(
                    root,
                    root_idx_t {(int) _roots.size() - 1}
                    ));
                root_it = it2.first;
            }
            pRoot = &root_it->second;
        }
        auto& categories = _roots[pRoot->idx].categories;

        int categoryIdx = -1;
        {
            std::string category;
            auto pos = path.rfind(':');
            if(pos != std::string::npos) {
                category = path.substr(0, pos);
                path = path.substr(pos + 1);
            }

            auto it = pRoot->byCategories.find(category);
            if(it == pRoot->byCategories.end()) {
                auto &cat = categories.emplace_back();
                cat.name = category;
                auto it2 = pRoot->byCategories.insert(std::make_pair(category, categories.size() - 1));
                it = it2.first;
            }
            categoryIdx = it->second;
        }
        auto& options = categories[categoryIdx].options;
        options.emplace_back(path, &opt, opt.value);
    });
    for(auto& root : _roots) {
        for(auto& cat : root.categories) {
            for(auto& o : cat.options) {
                _options.insert(std::make_pair(o.opt->path, &o));
            }
        }
    }
}

void OptionsSection::save() {
    for(auto& root : _roots) {
        if(!root.isChanged) continue;
        for(auto& cat : root.categories) {
            for(auto& o : cat.options) {
                if(o.value == o.opt->value) continue;
                flame_config::set_option(o.opt->path, o.value);
            }
        }
    }
    if(flame_config::changed()) flame_config::save();
}

static char *formatStrId(const std::string &name, bool isChanged) {
    static char str_id[256];
    str_id[0] = '\0';
    char *p = str_id;
    p = strcat(p, name.c_str());
    if(isChanged) p = strcat(p, "*");
    strcat(p, "###");
    p = strcat(p, name.c_str());
    return str_id;
}

static bool icontains(const std::string &haystack, const char *needle) {
    if (!needle || !*needle) return true;
    size_t nlen = std::strlen(needle);
    if (nlen > haystack.size()) return false;
    for (size_t i = 0; i + nlen <= haystack.size(); ++i) {
        size_t j = 0;
        for (; j < nlen; ++j) {
            char a = haystack[i + j];
            char b = needle[j];
            if (a >= 'A' && a <= 'Z') a = (char) (a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char) (b - 'A' + 'a');
            if (a != b) break;
        }
        if (j == nlen) return true;
    }
    return false;
}

void OptionsSection::render() {
    ImGui::SetNextItemWidth(-1.0f);
    ImGui::InputTextWithHint("##opt_search", "Search options (e.g. bump, 32bit, autosave, ai)...", _filter, sizeof(_filter));
    ImGui::Spacing();
    bool hasFilter = (_filter[0] != '\0');
    if (ImGui::BeginTabBar("AllOptions", ImGuiTabBarFlags_FittingPolicyScroll)) {
        for(auto &root : _roots) {
            if (ImGui::BeginTabItem(formatStrId(root.name, root.isChanged))) {
                root.isChanged = false;
                for(auto &cat : root.categories) {
                    if (hasFilter) {
                        bool anyMatch = false;
                        for (auto &o : cat.options) {
                            if (icontains(o.name, _filter) || icontains(cat.name, _filter)
                                || (o.opt->help && icontains(o.opt->help, _filter))) {
                                anyMatch = true;
                                break;
                            }
                        }
                        if (!anyMatch) continue;
                    }
                    bool open = true;
                    if(!cat.name.empty()) {
                        ImGui::SetNextItemOpen(true, hasFilter ? ImGuiCond_Always : ImGuiCond_Once);
                        open = ImGui::TreeNode(cat.name.c_str());
                    }
                    if (open) {
                        int i = 0;
                        for(auto &o : cat.options) {
                            if (hasFilter && !icontains(o.name, _filter) && !icontains(cat.name, _filter)
                                && !(o.opt->help && icontains(o.opt->help, _filter))) {
                                ++i;
                                continue;
                            }
                            ImGui::PushID(i++);
                            auto& opt = *o.opt;
                            bool isDefault = o.value == opt.defaultValue;
                            bool isUnchanged = o.value == opt.value;
                            int pushedColors = 0;
                            if(!isUnchanged) {
                                // Unsaved edit: warm amber-gold highlight
                                ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.38f, 0.23f, 0.08f, 0.85f));
                                ++pushedColors;
                            } else if(!isDefault) {
                                // Custom saved (non-default): subtle dark crimson-bronze tint
                                ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.24f, 0.14f, 0.10f, 0.85f));
                                ++pushedColors;
                            }
                            switch (o.value.ty) {
                            case flame_config::VT_None: break;
                            case flame_config::VT_String: {
                                ImGui::SetNextItemWidth(175);
                                if(ImGui::InputText(o.name.c_str(), o.value.str_value.data(), o.value.str_value.capacity() + 1, ImGuiInputTextFlags_CallbackResize, [](ImGuiInputTextCallbackData* data) -> int {
                                        auto& str = *(std::string *)data->UserData;
                                        if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
                                            IM_ASSERT(data->Buf == str.c_str());
                                            str.resize(data->BufTextLen);
                                            data->Buf = (char*) str.c_str();
                                        }
                                        return 0;
                                    }, &o.value.str_value)) {
                                    if(o.changed) o.changed();
                                }
                                if(opt.help && *opt.help) {ImGui::SameLine(); HelpMarker(opt.help);}
                                break;
                            }
                            case flame_config::VT_Boolean: {
                                ImGui::SetNextItemWidth(175);
                                if(ImGui::Checkbox(o.name.c_str(), &o.value.bool_value)) {
                                    if(o.changed) o.changed();
                                }
                                if(opt.help && *opt.help) {ImGui::SameLine(); HelpMarker(opt.help);}
                                break;
                            }
                            case flame_config::VT_Int: {
                                ImGui::SetNextItemWidth(175);
                                if(ImGui::DragInt(o.name.c_str(), &o.value.int_value, 1)) {
                                    if(o.changed) o.changed();
                                }
                                if(opt.help && *opt.help) {ImGui::SameLine(); HelpMarker(opt.help);}
                                break;
                            }
                            case flame_config::VT_Float: {
                                ImGui::SetNextItemWidth(175);
                                if(ImGui::DragFloat(o.name.c_str(), &o.value.float_value, 0.1f)) {
                                    if(o.changed) o.changed();
                                }
                                if(opt.help && *opt.help) {ImGui::SameLine(); HelpMarker(opt.help);}
                                break;
                            }
                            }
                            if(pushedColors > 0) ImGui::PopStyleColor(pushedColors);

                            if(!isUnchanged) {
                                root.isChanged = true;
                                ImGui::SameLine(0, 4);
                                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.32f, 0.18f, 0.06f, 0.75f));
                                if (ImGui::SmallButton("*")) {
                                    o.value = opt.value;
                                }
                                ImGui::PopStyleColor(1);
                                Tooltip("Unsaved change - click to revert");
                            }
                            if(!isDefault) {
                                ImGui::SameLine(0, 4);
                                if (ImGui::SmallButton("D")) {
                                    o.value = opt.defaultValue;
                                }
                                Tooltip("Click to reset this option to default");
                            }
                            ImGui::PopID();
                        }
                        if(!cat.name.empty()) ImGui::TreePop();
                    }
                }
                ImGui::EndTabItem();
            }
        }
        ImGui::EndTabBar();
    }
}
void OptionsSection::update_changes() {
    for(auto &root : _roots) {
        root.isChanged = false;
        for(auto &cat : root.categories) {
            for(auto &o : cat.options) {
                auto& opt = *o.opt;
                //                    bool isDefault = o.value == opt.defaultValue;
                bool isChanged = o.value == opt.value;
                if(!isChanged) {
                    root.isChanged = true;
                    break;
                }
            }
            if(root.isChanged) break;
        }
    }
}
bool OptionsSection::isChanged() {
    for(auto &root : _roots) {
        if(!root.isChanged) continue;
        return true;
    }
    return false;
}
void OptionsSection::reset_defaults() {
    for(auto& root : _roots) {
        for(auto& cat : root.categories) {
            for(auto& o : cat.options) {
                if(o.value == o.opt->defaultValue) continue;
                o.value = o.opt->defaultValue;
            }
        }
    }
}

void OptionsSection::reset_to_keeper_defaults() {
    // 1. Reset gameplay/graphics/AI/Flame options to baseline while preserving user hardware,
    //    audio preferences, keybindings and player identity.
    for (auto &root : _roots) {
        for (auto &cat : root.categories) {
            for (auto &o : cat.options) {
                const char *p = o.opt->path;
                if (std::strncmp(p, "registry:configuration:sound:", 29) == 0) continue;
                if (std::strcmp(p, "registry:configuration:player:Key_Table") == 0
                    || std::strcmp(p, "registry:configuration:player:Multiplayer_Name") == 0
                    || std::strcmp(p, "registry:configuration:player:Mouse_Sensitivity") == 0
                    || std::strcmp(p, "registry:configuration:game:GameSpeed") == 0
                    || std::strcmp(p, "registry:configuration:video:D3D_Device_Guid") == 0
                    || std::strcmp(p, "registry:configuration:video:GUID_Index") == 0
                    || std::strcmp(p, "registry:configuration:video:GUID_Index_Is_Default") == 0
                    || std::strcmp(p, "registry:configuration:video:GUID_Index_Verified_Working") == 0) {
                    continue;
                }
                o.value = o.opt->defaultValue;
            }
        }
    }

    auto setB = [&](const char *path, bool v) {
        auto it = _options.find(path);
        if (it != _options.end() && it->second && it->second->value.ty == flame_config::VT_Boolean) {
            it->second->value.bool_value = v;
        }
    };
    auto setI = [&](const char *path, int v) {
        auto it = _options.find(path);
        if (it != _options.end() && it->second && it->second->value.ty == flame_config::VT_Int) {
            it->second->value.int_value = v;
        }
    };
    auto setS = [&](const char *path, const char *v) {
        auto it = _options.find(path);
        if (it != _options.end() && it->second && it->second->value.ty == flame_config::VT_String) {
            it->second->value.str_value = v;
        }
    };

    // 2. Verified Flame Visuals & Comfort Setup (1024x768, 32-Bit Color, Anisotropy, Sine-Wave Water; Bump off by default for GPU compat)
    setB("dk2:32BitDisplay", true);
    setB("dk2:EnableBumpMapping", false);
    setB("gog:enabled", true);
    setB("gog:video:Anisotropy", true);
    setB("gog:video:Bumpmap", false);
    setB("flame:skip-intro", true);
    setB("flame:single-core", true);
    setB("flame:windowed", false);
    setI("flame:autosave", 5);
    setI("flame:limit-tps", 60);
    setI("flame:experimental:rooms-limit", 255);
    setB("flame:sandbox:enabled", false);
    setB("registry:configuration:video:Sine_Wave_Water", true);
    setI("registry:configuration:video:Screen_Width", 1024);
    setI("registry:configuration:video:Screen_Height", 768);
    setI("registry:configuration:video:Screen_Mode_Type", 4);
    setB("registry:configuration:video:Res_1024_768_Enabled", true);

    // 3. Verified Fair Smart AI v30.0 Master Setup (delegated to shared SSOT)
    setS("flame:alt-resources", "");
    apply_smart_ai_v30_preset();
}

void OptionsSection::apply_smart_ai_v30_preset() {
    auto setB = [&](const char *path, bool v) {
        auto it = _options.find(path);
        if (it != _options.end() && it->second && it->second->value.ty == flame_config::VT_Boolean) {
            it->second->value.bool_value = v;
        }
    };
    auto setI = [&](const char *path, int v) {
        auto it = _options.find(path);
        if (it != _options.end() && it->second && it->second->value.ty == flame_config::VT_Int) {
            it->second->value.int_value = v;
        }
    };
    auto setS = [&](const char *path, const char *v) {
        auto it = _options.find(path);
        if (it != _options.end() && it->second && it->second->value.ty == flame_config::VT_String) {
            it->second->value.str_value = v;
        }
    };

    static const char *const kSmartAiTrueFlags[] = {
        "flame:ai:enabled",
        "flame:ai:ai-telemetry-snapshots",
        "flame:ai:arena-forbid-skeletons",
        "flame:ai:arena-warlock-research-synergy",
        "flame:ai:counterattack-after-defense",
        "flame:ai:disable-casino",
        "flame:ai:disable-map-ai-level-override",
        "flame:ai:dynamic-imp-control",
        "flame:ai:fair-call-to-arms",
        "flame:ai:fair-combat-adaptation",
        "flame:ai:fair-hand-drops",
        "flame:ai:fair-imprison-toggle",
        "flame:ai:fair-opponent-profiling",
        "flame:ai:fair-room-payment",
        "flame:ai:fair-sight-of-evil",
        "flame:ai:fair-vision-attacks",
        "flame:ai:fair-vision-gold",
        "flame:ai:fair-vision-rooms",
        "flame:ai:gold-stall-watchdog",
        "flame:ai:idle-army-drill",
        "flame:ai:imp-evacuate-on-threat",
        "flame:ai:imp-mana-discipline",
        "flame:ai:mana-expansion-focus",
        "flame:ai:mana-tile-focus",
        "flame:ai:match-analytics-summary",
        "flame:ai:match-logs",
        "flame:ai:post-skirmish-recovery",
        "flame:ai:prevent-friendly-slap",
        "flame:ai:prison-torture-pipeline",
        "flame:ai:reserve-preserve-on-low-army",
        "flame:ai:role-aware-drop",
        "flame:ai:sell-contested-rooms",
        "flame:ai:smart-anti-stagnation",
        "flame:ai:smart-arena-first-economy",
        "flame:ai:smart-arena-mastery",
        "flame:ai:smart-arena-rotation",
        "flame:ai:smart-arena-tactics",
        "flame:ai:smart-breach-detection",
        "flame:ai:smart-bridge-builder",
        "flame:ai:smart-burst-wave-drop",
        "flame:ai:smart-choke-caster-doctrine",
        "flame:ai:smart-chokepoint-defense",
        "flame:ai:smart-context-logging",
        "flame:ai:smart-contextual-strategy",
        "flame:ai:smart-dig-logistics",
        "flame:ai:smart-dig-queue-cleanup",
        "flame:ai:smart-doctrine-planner",
        "flame:ai:smart-early-roster-sculpt",
        "flame:ai:smart-elite-pullout",
        "flame:ai:smart-endgame-economy",
        "flame:ai:smart-forward-treasury",
        "flame:ai:smart-graveyard-vampires",
        "flame:ai:smart-heal-first-economy",
        "flame:ai:smart-heal-lightning-synergy",
        "flame:ai:smart-imp-danger-untag",
        "flame:ai:smart-library-growth",
        "flame:ai:smart-loose-gold-pickup",
        "flame:ai:smart-macro-strategy",
        "flame:ai:smart-mana-arbitrage",
        "flame:ai:smart-offensive-closer",
        "flame:ai:smart-opening-imp-ramp",
        "flame:ai:smart-operational-planner",
        "flame:ai:smart-outcome-reflection",
        "flame:ai:smart-payday-room-budget",
        "flame:ai:living-heroes",
        "flame:ai:smart-prison-torture-priority",
        "flame:ai:smart-prisoner-haul",
        "flame:ai:smart-proactive-strategy",
        "flame:ai:smart-resource-management",
        "flame:ai:smart-role-micro",
        "flame:ai:smart-rolling-cta",
        "flame:ai:smart-room-geometry-fix",
        "flame:ai:smart-room-planning",
        "flame:ai:smart-roster-culling",
        "flame:ai:smart-scouting",
        "flame:ai:smart-siege-defense",
        "flame:ai:smart-situation-model",
        "flame:ai:smart-spell-value",
        "flame:ai:smart-spells",
        "flame:ai:smart-straggler-punish",
        "flame:ai:smart-tactical-doors",
        "flame:ai:smart-tactical-drop",
        "flame:ai:smart-tactical-patterns",
        "flame:ai:smart-target-scoring",
        "flame:ai:smart-tick-budget",
        "flame:ai:smart-timing-pressure",
        "flame:ai:smart-topology-fortify",
        "flame:ai:smart-trap-chains",
        "flame:ai:smart-wave-defense",
        "flame:ai:smart-workshop-budget-guard",
        "flame:ai:spell-allow-tremor",
        "flame:ai:spell-allow-turncoat",
        "flame:ai:straggler-self-preserve",
        "flame:ai:strict-fog-deep-exploration",
        "flame:ai:summon-horny",
        "flame:ai:torture-heal-once",
        "flame:ai:unconscious-rescue",
        "flame:ai:unconscious-rescue-in-combat",
        "flame:ai:wounded-evac-to-lair",
    };
    for (const char *f : kSmartAiTrueFlags) setB(f, true);
    setB("flame:ai:arena-separate-roles", false);
    setB("flame:smart-imp-haul-pathing", true);

    setI("flame:ai:profile", 2);
    setI("flame:ai:summon-horny-min-mana", 120000);
    setI("flame:ai:arena-heal-cooldown-ticks", 60);
    setI("flame:ai:chokepoint-interval-ticks", 90);
    setI("flame:ai:create-gold-min-mana-percent", 45);
    setI("flame:ai:defender-quality-band", 4);
    setI("flame:ai:heart-garrison", 2);
    setI("flame:ai:heart-radius", 6);
    setI("flame:ai:imp-evacuate-worker-cooldown-ticks", 240);
    setI("flame:ai:reserve-min-creatures", 4);
    setI("flame:ai:retreat-radius", 8);
    setI("flame:ai:room-geometry-interval-ticks", 150);
    setI("flame:ai:spell-cooldown-ticks", 35);
    setI("flame:ai:spell-min-mana", 2000);
    setI("flame:ai:threat-max-distance", 20);
    setI("flame:ai:wounded-recovery-grace-ticks", 600);
    setI("flame:ai:wounded-retreat-threshold", 50);
    setS("flame:ai:log-file", "flame/smart_ai.log");
    setS("flame:ai:player-telemetry-log", "flame/player_telemetry.log");
}
