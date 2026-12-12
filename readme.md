# Flame — Fair Smart AI Fork (`v25.0`)

A community fork of **[DiaLight/Flame](https://github.com/DiaLight/Flame)** for **Dungeon Keeper 2 v1.70** (GOG / Steam / Disk), focused on a **100% fair, high-skill Skirmish AI**, a **DK2-themed Flame Launcher**, and **stock engine crash fixes**.

> **Credits & Upstream:** All core engine recompilation, `PATCH.dll` loader infrastructure, and base bug fixes belong to **[@DiaLight](https://github.com/DiaLight/Flame)** (with level editor patches by **@Quuz**). This fork strictly builds on top of upstream Flame and contains **zero EA executables or proprietary game assets**.

---

## What This Fork Adds

### 1. Fair Smart AI (`v15.0`–`v25.0`, 12 Keeper Archetypes)
All AI systems follow strict fair-play rules:
- **True Fog-of-War (`visGrid`-only):** no map-hack (`fair-static-map-briefing = false`), fair `Sight of Evil` scouting (`fair-sight-of-evil = true`), and direct digging only toward neutral Portals/rooms actually revealed in fog.
- **Fair Hand Drops & Room Payment:** own-tile drop validation via `CPlayer::dropThingFromHand`, fair gold deduction, and multiplayer-safe deterministic behavior.
- **12 Distinct Keeper Archetypes:** `TempoAggressor`, `DarkInquisitor`, `Trapmaster`, `ArcaneOverlord`, `BloodWarlord`, `ShadowRaider`, `NecroLord`, `IronBastion`, `CrimsonAssassin`, `PyroDespot`, `GoldenTycoon`, `SiegeBreaker`.
- **Smart Economy & Room Discipline:** clean single-side rectangular room expansion (`3x3 -> 4x4 -> 5x5`), `4x4` Combat Pit & Library sizing, binary-verified Library bookcase capacity tracking (`sub_454110()`), `<= 12`-slab Treasury cap (`16` for `GoldenTycoon`), Torture Room & Temple progression, and fair Workshop trap/door manufacturing.
- **Fair Combat, Spells & Micro:** role-aware drops (melee/ranged/magic), `Heal` / `Thunderbolt` / `Tremor` / `Turncoat` / `Chicken` / `Inferno` / `Summon Horny` targeting (zero wasted casts on unconscious/dragged/captive units), tactical doors with hysteresis, door-aware `Call to Arms`, wounded Lair evacuation, and synchronous `CombatPit` training/evacuation.
- **Advanced DK2 1.7 Mechanics:**
  - **Fair Elite Creatures (`32..44`):** full combat/role recognition + fair `5x5`-corner attraction patterns for **Almeric (34)**, **Knud (35)**, and **Bane (37)** with automatic corner restoration on arrival.
  - **Official Temple Sacrifices:** drops directly into the true inner Temple water pool (`elem->sub_454110()`).
  - **Portal Roster Sculpting:** dismisses surplus early Fireflies/Goblins directly into the Entrance vortex center (`elem->fC == 4`).

### 2. DK2-Themed Flame Launcher
- Redesigned Obsidian & Forged Gold ImGui + Win32 launcher (`src/patches/welcome_window/`) with native DK2 icon, **Quick Setup** visual toggles, **All Options** live search, and a curated **DEFAULTS** preset modal (preserving user hotkeys, audio, and profile).
- Experimental `aaa_lighting` (`F11` toggle) and `EnableBumpMapping` are **disabled by default** for 100% glitch-free stock lighting on all GPUs.

### 3. Stability & Automated AI Sandbox
- Verified across **459+ consecutive crash-free AI-vs-AI Skirmish matches** (`0` crashes, `0` API/hand errors).
- Includes `ai_sandbox` (`src/patches/ai_sandbox.cpp`) for reproducible headless/fast-forward AI-vs-AI testing and JSONL telemetry.

---

## Key Changed / Added Source Files (vs `DiaLight/Flame`)

| Path | Purpose |
|---|---|
| `src/patches/smart_ai.h` & `src/patches/smart_ai/*` | Modular Fair Smart AI (`core`, `economy`, `combat`, `navigation`, `strategy`, `config`, `internal`) |
| `src/patches/ai_sandbox.cpp`, `.h` | Deterministic Skirmish AI-vs-AI benchmark harness (`[flame.sandbox]`) |
| `src/dk2/MyComputerPlayer.cpp`, `CDefaultPlayerInterface.cpp`, `CRoom.cpp`, `entities/CPlayer.cpp` | Fair AI hooks, fair hand drops, defender/recovery guards, crash guards |
| `src/patches/welcome_window/*` | DK2-themed Flame launcher, Quick Setup, live options search, Defaults modal |
| `src/dk2/engine/scene/aaa_lighting.h` | Optional experimental lighting shader (**OFF** by default, toggle with `F11`) |

---

## Build Requirements

- **CMake 3.25+** — https://cmake.org/download/
- **Visual Studio 2022** with **Desktop development with C++** (x86 / Win32 toolset)
- **Python 3** — https://www.python.org/downloads/windows/ (CMake automatically creates `.venv` and installs `requirements.txt`)
- **Dungeon Keeper II v1.70** (GOG / Steam / Disk — required for `DKII-DX.exe` when using `-DDK2_DIR`)

---

## How to Build (Release Win32 — Exact Release Build Steps)

### Option A: Visual Studio 2022 Generator (Recommended / Used for Releases)

Run from **Developer Command Prompt for VS 2022** (or PowerShell with `cmake` in `PATH`):

```cmd
cmake -S . -B build -G "Visual Studio 17 2022" -A Win32 -DDK2_DIR="C:\Path\To\Dungeon Keeper 2"
cmake --build build --config Release --target flame_dev --parallel
```

Built binaries:
- `build\bin\flame\Release\Flame.dll` -> `<DK2_DIR>\flame\Flame.dll` (and `<DK2_DIR>\Flame.dll`)
- `build\bin\flame\Release\DKII.dll` -> `<DK2_DIR>\flame\DKII.dll` (and `<DK2_DIR>\DKII.dll`)
- `build\bin\Release\PATCH.dll` -> `<DK2_DIR>\PATCH.dll`

*(If you want to build without copying directly into your game folder, omit `-DDK2_DIR` and build `--target flame dkii_dll_stub flame_loader`.)*

### Option B: Ninja + `vcvars32.bat` (Upstream Flame Workflow)

Run from **cmd.exe** (not PowerShell):

```cmd
mkdir build && cd build
"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars32.bat"
cmake -DCMAKE_BUILD_TYPE=Release -GNinja -DCMAKE_INSTALL_PREFIX=../install ..
cmake --build .
cmake --install .
copy /Y "..\install\PATCH.dll" "<Dungeon Keeper 2 dir>\PATCH.dll"
xcopy /E /I /Y "..\install\flame" "<Dungeon Keeper 2 dir>\flame"
```

---

## How to Install a Release Package

1. Download the latest `DK2_Flame_SmartAI_v*.zip` release archive.
2. Extract it into your **Dungeon Keeper 2 v1.70** directory (overwriting `PATCH.dll`, `Flame.dll`, `DKII.dll`, and adding `flame/` + custom `AI_*` Skirmish maps & thumbnails).
3. Run `DKII-DX.exe` as usual.

> **Warning (Upstream Flame note):** Saves and network sessions between Flame and non-Flame Dungeon Keeper 2 versions are [incompatible](https://github.com/DiaLight/Flame/issues/57). You can pass `-original-compatible` to disable patches that break compatibility.

---

## Upstream Flame — How It Works

Flame modifies the Dungeon Keeper 2 code to fix bugs found in both single and multiplayer (Disk, Steam, and GOG v1.70).

Flame recompiles selected functions of `DKII.EXE` into `flame/Flame.dll`. Since `DKII-DX.EXE` depends on `PATCH.dll`, Flame replaces `PATCH.dll` with its own loader that loads `flame/Flame.dll` and redirects references from the original functions to the recompiled, patchable implementations.

- Upstream repository: https://github.com/DiaLight/Flame
- Keeper Klan Discord: https://discord.gg/RvrQpCFUZc
