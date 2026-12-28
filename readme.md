# Flame — Fair Smart AI Fork (`v30.0` / `Ded_AI_v30`)

A community fork of **[DiaLight/Flame](https://github.com/DiaLight/Flame)** for **Dungeon Keeper 2 v1.70** (GOG / Steam / Disk), delivering a **100% fair, high-skill Skirmish AI (`Ded_AI_v30`)**, **Smart Imp Haul Pathing** (for both Human and AI), **Living Good Heroes**, **Spectator Mode + Live HUD `[F9]`**, **46 curated Skirmish maps**, and **21+ stock engine crash & performance fixes** (including high-res 1080p/4K ESC-menu FPS fix).

> **Credits & Upstream:** All core engine recompilation, `PATCH.dll` loader infrastructure, and base bug fixes belong to **[@DiaLight](https://github.com/DiaLight/Flame)** (with level editor patches by **@Quuz**). This fork strictly builds on top of upstream Flame and contains **zero EA executables or proprietary game assets**.

---

## What `v30.0` Adds

### 1. 100% Fair Smart AI (`Ded_AI_v30` — 15 Balanced Archetypes across 3 Economy Tiers)
Every AI subsystem obeys strict fair-play rules — zero map-hack, zero hidden gold/mana bonuses, and deterministic multiplayer/save-load behavior:
- **True Fog-of-War (`visGrid`-only):** all scouting, combat micro, spells, doors, traps, bridges, and objective decisions rely strictly on tiles/units fairly visible to that Keeper. Closed-loop `Sight of Evil` scouting (`LRU` intel memory, spatial anti-dup, post-Sight action loops) replaces blind digging.
- **15 Balanced Keeper Archetypes across 3 Economy Tiers (`Poor` / `Mid` / `Rich`, 0% duplicate picks per match):**
  `TempoAggressor`, `DarkInquisitor`, `Trapmaster`, `ArcaneOverlord`, `BloodWarlord`, `ShadowRaider`, `IronBastion`, `CrimsonAssassin`, `PyroDespot`, `GoldenTycoon`, `SiegeBreaker`, `JuggernautTide`, `DarkTemplar`, `HeroCrusader`, `RiftTactician`.
- **3P/4P Multi-Keeper FFA & 2v2 Team Brain:** clean SSOT separation between `duel`, `team` (2v2), and `ffa` (3P/4P), fair Vulture & Anti-Headbutt target selection, proportional Backstab-Watch, long-march CTA scaling, Dead-Keeper Spoils Portal claiming, and post-elimination closer logic.
- **Grandmaster Combat Micro & Hand Purity:** unified LRU `Slap-Drop` shield, Anti-Trickle & wounded-recovery guards, synchronized `defender <-> micro <-> post-cta-redist` drop-stun locks, Horned Reaper avoidance, fragile `Lv1–3` Mistress guard, safe Corner-Cannon & Heart-siege pull-out calibration, Deep Frontier-Ferry & Mistress March-Slap, plus full 5-class Anti-Kite defense.
- **Smart Navigation, Economy & Traps:** 2D route-guided Water & Lava bridges (with L-shaped rock detours and mixed Wood/Stone slabs), clean corridor digging with async tail-pruning, paired `Lv4` Warlock CombatPit acceleration, adaptive 5-slot Heart Killbox + choke traps (`Variant C`), disciplined `Summon Horny` mana banking, and official Temple sacrifices / Elite attraction (`32..44`).
- **Living Good Heroes:** optional roaming Hero squads and controlled Prison/Torture capture pipelines.

### 2. Smart Imp Haul Pathing (Human & AI, ON by default)
- Paired binary pathfinding hooks (`0x004718BB` / `0x004D5150`, disabled cleanly under `-original-compatible`) running zero-allocation 2D Dijkstra + supercover LOS: Imps rescuing unconscious units, hauling prisoners, or carrying Dungeon Specials avoid enemy territory and route around water when a dry detour is faster. Toggleable in the Flame Launcher (`flame:smart-imp-haul-pathing`).

### 3. DK2-Themed Flame Launcher, Pure Fix, Spectator Mode & Live HUD (`F9`)
- **Obsidian & Forged Gold ImGui Launcher** (`src/patches/welcome_window/`) with 1-click **Preset: Smart AI v30** vs **Preset: Pure Fix (Vanilla AI)**, live search across all options, and curated **DEFAULTS** reset (preserving user hotkeys, audio, and profile).
- **Spectator Mode & Live HUD (`F9` / `F10`):** watch AI-vs-AI Skirmish with free camera, F10 Keeper jump, and real-time Keeper economy/army/archetype overlay.
- **46 Curated Skirmish Maps (`AI_*` / `SK_*`)** with thumbnails, balanced across 2P, 3P, and 4P layouts.

### 4. Stability, Performance & Dual-Brain Elo Arena
- **21+ Engine & Crash Fixes:** including `0x00502230` infinite room-perimeter loop guard, `sub_4D0084` division guard, `0x00512E60` / `0x00512CA6` null guards, and **ESC-Menu high-res (1080p/4K) FPS fix** (deferred `CDefaultPlayerInterface` redraw + per-tile dirty diff).
- **Dual-Brain A/B Elo Arena:** optional C-ABI guest DLL harness (`ai_sandbox` + `ab_arena.py`) for mirrored head-to-head benchmarking (`v30.0` vs `v29.0` across 2P duels and 4P 2v2 teams with zero crashes).

---

## Key Changed / Added Source Files (vs `DiaLight/Flame`)

| Path | Purpose |
|---|---|
| `src/patches/smart_ai.h` & `src/patches/smart_ai/*` | Modular Fair Smart AI (`core`, `economy`, `workers`, `rooms`, `elites`, `micro`, `spells`, `doors`, `navigation`, `strategy`, `tactics`, `config`, `internal`) |
| `src/patches/imp_haul_pathing.cpp`, `.h` | Smart Imp Haul Pathing (2D Dijkstra + supercover LOS for Human & AI) |
| `src/patches/live_hud.cpp`, `.h` | In-game Obsidian & Forged Gold Live HUD (`F9`) & Spectator Mode (`F10`) |
| `src/patches/ai_sandbox.cpp`, `.h` | Deterministic Skirmish AI-vs-AI benchmark & Dual-Brain A/B harness |
| `src/dk2/MyComputerPlayer.cpp`, `CDefaultPlayerInterface.cpp`, `CRoom.cpp`, `button/button_functions.cpp`, `entities/CPlayer.cpp` | Fair AI hooks, `Ded_AI_v30`, ESC-menu FPS fix, fair hand drops, crash guards |
| `src/patches/welcome_window/*` | DK2-themed Flame launcher, Smart AI v30 / Pure Fix presets, Defaults modal |

---

## How to Install a Release Package (Windows)

1. Download the latest `DK2_Flame_SmartAI_v30.0.zip` release archive.
2. Extract it into your **Dungeon Keeper 2 v1.70** directory (overwriting `PATCH.dll`, `Flame.dll`, `DKII.dll`, and adding `flame/` + custom `AI_*` / `SK_*` Skirmish maps & thumbnails).
3. Run `DKII-DX.exe` as usual.

### Linux / Wine / Proton / Steam Deck

No external `.exe` launcher is required — Flame loads directly through `DKII-DX.exe` via `PATCH.dll`:
1. Install runtime dependencies into your Wine/Proton prefix:
   ```bash
   winetricks vcrun2022 d3dx9_43
   ```
2. Launch `DKII-DX.exe` with the native DLL override (or set it in Steam Launch Options):
   ```bash
   WINEDLLOVERRIDES="patch=n,b" %command%
   ```

> **Warning (Upstream Flame note):** Saves and network sessions between Flame and non-Flame Dungeon Keeper 2 versions are [incompatible](https://github.com/DiaLight/Flame/issues/57). You can pass `-original-compatible` to disable patches that break compatibility.

---

## Build Requirements & Release Build (Win32)

- **CMake 3.25+**, **Visual Studio 2022** (Desktop development with C++, x86 / Win32 toolset), **Python 3**, and **Dungeon Keeper II v1.70** (`DKII-DX.exe`).

```cmd
cmake -S . -B build -G "Visual Studio 17 2022" -A Win32 -DDK2_DIR="C:\Path\To\Dungeon Keeper 2"
cmake --build build --config Release --target flame_dev --parallel
```

Built binaries:
- `build\bin\flame\Release\Flame.dll` -> `<DK2_DIR>\flame\Flame.dll` (and `<DK2_DIR>\Flame.dll`)
- `build\bin\flame\Release\DKII.dll` -> `<DK2_DIR>\flame\DKII.dll` (and `<DK2_DIR>\DKII.dll`)
- `build\bin\Release\PATCH.dll` -> `<DK2_DIR>\PATCH.dll`

---

## Upstream Flame

- Upstream repository: https://github.com/DiaLight/Flame
- Keeper Klan Discord: https://discord.gg/RvrQpCFUZc
