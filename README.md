<div align="center">

# GIGAH|RUSH 2 — Architectural Manifesto & Next-Gen Voxel Engine

[![C++23](https://img.shields.io/badge/Standard-C%2B%2B23-blue?style=for-the-badge)]()
[![Vulkan](https://img.shields.io/badge/Render-Vulkan%20(MoltenVK)-red?style=for-the-badge)]()
[![Source rules](https://github.com/Jirnyak/gigahrush2/actions/workflows/source-rules.yml/badge.svg)](https://github.com/Jirnyak/gigahrush2/actions/workflows/source-rules.yml)
[![Audit](https://img.shields.io/badge/Audit-100%25%20Verified-purple?style=for-the-badge)]()
[![Zero Alloc](https://img.shields.io/badge/Runtime-Zero%20Allocation-00ff88?style=for-the-badge)]()

> **Universal 3D Voxel Core Engine & Emerging Society Simulation Engine**
> Authored by **Graf Irnyak (Klaus Schwab)** & **Adolf Petushkov** (2026).

[🌐 Live Showcase](https://Jirnyak.github.io/gigahrush2/) &nbsp;·&nbsp; [🦴 Карта кода (`python3 tools/code_map.py`)](tools/code_map.py) &nbsp;·&nbsp; [📜 Agent Mandates](AGENTS.md)

</div>

---

## 🏛️ Architectural Manifesto (Klaus Schwab / Graf Irnyak Directives)

### Core Operational Principles
1. Regular pull-push-commit on `main`. Never stage `shaders/**` without explicit reason.
2. **Feature not based on any fundamental core system = DECLINED.** Every mechanic must be an emergent layer over core engines (voxel, physics, ECS, macropopulation, attributes).
3. **All Content is Data-Driven.** Attributes, item drops, loot tables, mob traits, floor modules are loaded from CSV/tables (`data/items.csv`, `data/mobs.csv`), never hardcoded `if`-chains in C++.
4. **Ruthless Purge Policy ("Нещадная чистка"):** Cut and delete legacy meshing hacks, multi-colored striping, hardcoded keybindings, and random isolated mechanics. Core simplicity outranks secondary fluff.
5. **Retro-Pixel / VHS / CRT UI Mandate ("Интерфейс це важно"):** All HUD and canvas overlays must follow the Soviet-punk service-equipment ("служебная аппаратура") CRT aesthetic from GigaHrush 1 (`taste.md`). No sterile modern flat chrome, zero rounding (0.0f), phosphor green on near-black CRT alpha background.

---

## 🌐 Fundamental Engine Invariants

```
+-------------------------------------------------------------------------+
|                         GIGAHRUSH 2 WORLD STACK                        |
+-------------------------------------------------------------------------+
|  MACROPOPULATION (Source of Truth)                                      |
|  - Up to 1,000,000 cold NPCs across the Gigahrush tower                |
|  - Society sim: migration, economy, relationships, persistent stats     |
+-------------------------------------------------------------------------+
                                    | Embodiment / Sync (up to 16k NPCs)
                                    v
+-------------------------------------------------------------------------+
|  ACTIVE FLOOR (128x128x128 Cells / 1024x1024x1024 Sub-Voxel Atoms)     |
|  - Toroidal 3D wrapping on X/Y/Z axes                                   |
|  - Destructible materials & 147 transitions (burn, acid, detach/rubble) |
|  - 4 live engineering domains (power / water / gas / vent via networks) |
|  - Samosbor waves, StandField/ZoneNav baking & 4 elevator shafts (2x2)  |
|  - 6 floor modules under src/game/floors/ (collector #3, padic #4,      |
|    blame #5, khrushi #6, boiler #7, archive #8): the core hands a module |
|    a bare torus with 2x2 lifts; the module writes everything else in    |
|    core words (tools/module_words.txt, 54 words)                        |
+-------------------------------------------------------------------------+
                                    | EnTT ECS Views / Zero-Alloc Ticks
                                    v
+-------------------------------------------------------------------------+
|  SYMMETRICAL ENTITY & BODY-CENTRIC PARADIGM                             |
|  - "Nothing waits for the player" — NPCs & player share the same laws   |
|  - Camera = own entity on an Anchor (or free); Controller = 1 brain     |
|  - Symmetrical ballistics, SoundField dB/bands, body-segment equipment  |
+-------------------------------------------------------------------------+
```

### 1. Active Floor Topology & Torus
- **128³ Cell Grid:** Active floor is a $128 \times 128 \times 128$ toroidal world. `kMacroDim = 128` cells at `kCellSize = 2.0` m, so **`kWorldExtent = 256` m** — the wrap period is the METRE extent, never the cell count. (Writing 128 here is the half-period mistake `problems.md` §7 cost a month to find.)
- **1024³ Sub-Voxel Atoms:** Each cell contains $8 \times 8 \times 8$ sub-voxel material atoms ($1024^3$ total sub-voxels per floor), backed by 89 materials (`data/materials.csv`, including honest `rubble_*` variants) and 147 transitions (`data/transitions.csv`).
- **Engineering networks:** removed 2026-12-20 (route-and-node graph, lamp power, breakers). The form will be decided after the core frame is closed; visible pipes are antourage.
- **Toroidal Wrapping:** X, Y, and Z axes wrap seamlessly (`wrap_macro` / `wrap_delta`). Falling off any face re-enters from the opposite side. Level stack (W axis) does not wrap.

### 2. Macropopulation — Cold Society Simulation (Single Source of Truth)
- **Up to 1,000,000 ($2^{20}$) Cold Society NPCs:** Tracks the population of the Gigahrush tower (names, `RpgStats` sheet with `Str`/`Agi`/`Int` + `level`/`xp`/`psi` + perk mask, inventory, 6-faction matrix `FactionRelations`, home floor, calendar `WorldCalendar`).
- **Embodiment Sync:** When a floor loads, active floor NPCs are embodied into ECS entities (`BodyParts` / `Appearance` silhouettes) and synced back on save/elevator transition (`kSaveVersion = 50`, `kFloorFileVersion = 26`).

### 3. Samosbor Dynamics & Real-Time Reconfiguration
- **Alarm & Crimson/Purple Fog:** `data/anomalies.csv` drives 7 deterministic Samosbor wave kinds keyed by seed, floor, and `simTick`; sealed rooms are judged symmetrically for all bodies.
- **StandField & ZoneNav Re-Bake:** Asynchronous `RebakeScheduler` updates voxel mirrors, light visibility, `SoundField` room tails (`absorb_e3`), `StandField`, and `ZoneNav::stand` after geometry/furniture pinning and destruction.

### 4. Symmetrical Entity & Camera Anchor Paradigm
- **Camera Is Pure View, Not a Special Body (`R17`):** the camera is its own entity — `Camera{fovY}` + `Transform` + `Anchor` ([src/ecs/components.h](src/ecs/components.h), [src/sim/camera.h](src/sim/camera.h)); the shell seats it on the head node of the body with the input pult, and after death it rides the corpse's head (Б25 Я2, 2026-12-15; `CameraTag` removed). Free flight without an anchor is R17 step 5, not built yet. Physics, combat, sound hearing, needs, and movement treat the player body identically to any NPC; `Controller` submits `Steer` velocity requests just like AI brains.

### 5. RPG & 8-Attribute System ($2^3$ Power-of-Two Storage)
- **Baseline (Level 0):** 8 attribute points, 1 perk point. Base HP = 100, Base Psi = 100 (`kBaseHp`/`kBasePsi`, [src/game/rpg.h](src/game/rpg.h) — the pool is symmetric with HP).
- **Leveling:** Each level grants +1 Attribute Point. Every 2nd level grants +1 Perk Point.
- **8 Attributes** — built 2026-12-05: `enum class Attr { Str, Agi, Int, Cha, Wil, End, Vit, Spd }`, `RpgStats.attr[8]` (one u64 word; the sheet is 64 B with a 384-bit perk mask, both held by `GIGA_PO2` in [src/game/rpg.h](src/game/rpg.h)), stored in `NpcPool::rpg_`; console `attr [name]`. Laws are rows of [data/effects.csv](data/effects.csv) with a `per` attribute (×(1 + v·points) or ×1/(1 + v·points)), folded by `sheet_laws` in [src/game/rpg.cpp](src/game/rpg.cpp); a body reads every quantity as laws × its effects through one door `body_quantity` ([src/game/effect.cpp](src/game/effect.cpp)), each effect once; the `[законы]` log line prints them per attribute:
  1. **Strength (Сила):** melee damage +1%, heavy-weapon speed, body force (legs/grip, 1 + str/16), carry weight +4 kg.
  2. **Agility (Ловкость):** attack cooldown, ranged spread.
  3. **Intelligence (Интеллект):** XP gain +8%; psi damage when psi damage exists.
  4. **Charisma (Харизма):** trading, relationships, stakes — no reader yet (first: dice stake).
  5. **Willpower (Сила воли):** max psi +1%.
  6. **Endurance (Выносливость):** food and water spending (rest and running) ÷(1 + 1%).
  7. **Vitality (Живучесть):** max HP +1%.
  8. **Speed (Скорость):** movement pace +3%.
- **Needs & Survival:** HP, Psi (mana), Food, Water, Sleep, Pee, Poo — one resource system ([markoaudit/plans/resources.md](markoaudit/plans/resources.md)): spent water fills the bladder, spent food the bowel; no passive HP regen.

### 6. Ballistics, Voxel Destruction & Armor
- **Honest 3D Ballistics:** Projectiles/bullets move along real 3D trajectories with universal friendly fire. Grenades bounce off voxels with explosive shrapnel radius.
- **Damage Types:** Piercing, Bludgeoning, Psi, Fire, Energy.
- **Probabilistic Voxel Erosion:** Material table maps damage types to destruction probability (zero-alloc, no per-voxel HP). Auto bursts on walls chip sub-voxel paint.

### 7. Inventory Grid, Craft & Body-Segment Equipment
- **Grid & 8-Axis Craft:** Fixed $8 \times 8$ inventory grid over 471 items (`data/items.csv`), 107 craft recipes (`data/craft_recipes.csv`), 8 Qud-style material axes (`data/craft_axes.csv`), and carry weight — **64 kg + 4 kg per point of Strength** ([rpg.cpp](src/game/rpg.cpp) `carry_capacity_g`, row `str_carry` of `data/effects.csv`). Every item carries `mass_g` in whole grams, the same unit and column name props and mobs use. Overload costs pace, sleep and stealth — and, because the load joins the body's `Mass`, it also makes falls hurt and knockback shift you less ([items.md](items.md), [encumbrance.h](src/game/encumbrance.h)).
- **Body-Segment Slots:** Equipment slots map directly to body segments in `data/prop_forms.csv` (`arm_l` / `arm_r` / `torso` … in [src/game/equip.h](src/game/equip.h); `off` bitmask toggles active items on any equipped segment such as hand lamps).
- **Death Drops:** Dead NPCs drop inventory into floor cell containers ($128^3$) with zero item respawn.

### 8. Render, 3D Assets, Acoustics & Visual QA
- **Vulkan / MoltenVK Renderer & PBR Materials:** 37 2K PBR material sets (`data/textures.csv`, `tex_mip_skip` support for 2K/1K/512 VRAM profiles), 43 `.glb` prop/weapon models (CC0, `assets/models/props/PROVENANCE.csv`) + modular humanoid segment `.glb` meshes (`assets/models/`), Soviet CRT UI (`src/render/crt_style.h`, `assets/fonts/JetBrainsMono-Regular.ttf`), and in-world terminal network **ХРУЩНЕТ // БЛОК-БОРДА** (`assets/lore/bloknet_board.tsv`).
- **Acoustics (`SoundField` & Data-Driven Cues):** 158 audio assets (`data/sounds/` — 138 WAV world cues + 20 OGG soundscapes) routed through `data/sounds.csv`, `data/sound_cues.csv`, per-material footsteps/impacts (`materials.csv`), speed-of-sound delay, wall/corner dB attenuation, and `absorb_e3` acoustic node decay.
- **Automated Visual QA:** Multi-scene Vulkan showcase & telemetry harness (`tools/capture_showcase.py`, see [Docs/VISUAL_QA_SHOWCASE_PROTOCOL.md](Docs/VISUAL_QA_SHOWCASE_PROTOCOL.md)).

---

## 📚 Documentation Map

`AGENTS.md` states that this README orchestrates the per-system docs.

**Authority, in order.** [AGENTS.md](AGENTS.md) (hard rules, working method) →
[CANON.md](CANON.md) (**эталон замысла, S1–S35** — всё судится относительно него, включая **S33 Лестница**: ациклический граф ступеней ядра и `src/game/` от каркаса `L0` к фракциям `L8` под гейтом `ctest ladder`, **S34 Базис**, **S35 Замок**)
→ the live code map `python3 tools/code_map.py` (code as it IS, derived from the include graph, never stored) →
[markoaudit/plans/basis-cut-2026-12-17.md](markoaudit/plans/basis-cut-2026-12-17.md) (the single live core queue; the old `core-closure.md` is archived in `history/`), [NEXT_SESSION.md](NEXT_SESSION.md), [markoaudit/plans/INDEX.md](markoaudit/plans/INDEX.md), and [CONTINUE.md](CONTINUE.md).
[problems.md](problems.md) is the defect registry (§1–§90; §90 is the 2026-11-29 release-stage baseline).

**Team & Roles (equal revenue-share partners, 33/33/33):**
- **Jirnyak** — **Game Director & Lead Architect** (vision, world design, `BASIS.md`/`GAME.md`, core engine architecture, final call on core design).
- **marko1olo** — **Content & Production Lead** (data-driven content, 3D assets/props/textures, floor modules, voiceover pipeline, Windows build, QA, Steam release).
- **kodoku3d** — **Audio Lead / Sound Designer & Composer** (`src/audio/`, sound design, acoustics, music).

**Floor modules (`src/game/floors/`):** 6 modules — `collector` (floor #3), `padic` (floor #4, stairwell / подъезд — NOT p-adic geometry), `blame` (floor #5), `khrushi` (floor #6, start floor), `boiler` (floor #7), `archive` (floor #8). Each compiles behind its own `#if !defined(GIGA_FLOOR_SELF_<name>) && !defined(GIGA_FLOOR_SEAM)` wall and may name only the words of `tools/module_words.txt` (`source_rules` gate `е2`). The core seeds nothing: lamps, stations, crates and networks are the module's own output (CANON S34 p.10).

**Historical design snapshot (`2026-08-09`, ARCHIVED — DO NOT treat as current code):**
These 20 early August files predate S33–S35, `save v50`, `networks.csv`, `StandField`, `SoundField`, and removal of `possess` — always verify claims against `src/`, `data/*.csv`, `tools/code_map.py`, and `markoaudit/plans/basis-cut-2026-12-17.md`:

| Document | Scope |
|---|---|
| [Docs/specs/01_ALIFE_AND_UTILITY_AI.md](Docs/specs/01_ALIFE_AND_UTILITY_AI.md) | Social roles, affordance rows, panic, section hierarchy |
| [Docs/specs/02_VOXEL_PHYSICS_AND_FLUIDS.md](Docs/specs/02_VOXEL_PHYSICS_AND_FLUIDS.md) | Carving gates, GPU fields, structural stress, gas/fire/smoke |
| [Docs/specs/03_ECONOMY_MASS_AND_CRAFTING.md](Docs/specs/03_ECONOMY_MASS_AND_CRAFTING.md) | Wear/jamming/fouling, equip slots, junk crafting |
| [Docs/specs/04_RENDER_AND_ACOUSTICS.md](Docs/specs/04_RENDER_AND_ACOUSTICS.md) | Post-process target, CRT toggle, acoustics from zero |
| [Docs/specs/05_TESTING_AND_PERF_BUDGETS.md](Docs/specs/05_TESTING_AND_PERF_BUDGETS.md) | Isotropy gate, budget assertions, class-closing gates |
| [Docs/specs/06_SAMOSBOR_AND_CRISIS.md](Docs/specs/06_SAMOSBOR_AND_CRISIS.md) | Fog field, hermetic zones, geometry-rewriting wave, PSI pool |
| [Docs/specs/07_MAINCPP_DECOMPOSITION.md](Docs/specs/07_MAINCPP_DECOMPOSITION.md) | 5927-line main.cpp split: 8 extractable regions, AppState |
| [Docs/specs/08_WORLD_FLOORS_AND_ROOMS.md](Docs/specs/08_WORLD_FLOORS_AND_ROOMS.md) | Single floor predicate chain, 11 room fields, anomalies |
| [Docs/specs/09_COMBAT_BALLISTICS_AND_RPG.md](Docs/specs/09_COMBAT_BALLISTICS_AND_RPG.md) | Honest friendly fire, psi pool, INT attribute, status producers |
| [Docs/specs/10_SAVE_AND_PERSISTENCE.md](Docs/specs/10_SAVE_AND_PERSISTENCE.md) | Save v10: samosbor clock, NPC memory, no-migration contract |
| [Docs/specs/11_SOCIAL_SYSTEMS.md](Docs/specs/11_SOCIAL_SYSTEMS.md) | Speech, rumour, vendor, quests; the severed faction→price link |
| [Docs/specs/12_MACRO_SIM_AND_NPC_POOL.md](Docs/specs/12_MACRO_SIM_AND_NPC_POOL.md) | 2^20 pool, embodiment round trip, the unbudgeted demography sweep |
| [Docs/specs/13_BESTIARY_TRAITS_AND_SPAWN.md](Docs/specs/13_BESTIARY_TRAITS_AND_SPAWN.md) | 68 kinds, trait dispatch, spawn weighting, hunt throttle |
| [Docs/specs/14_NEEDS_AND_SURVIVAL.md](Docs/specs/14_NEEDS_AND_SURVIVAL.md) | Five needs, digestion loop, encumbrance, cold-NPC gap |
| [Docs/specs/15_BAKED_NAVIGATION.md](Docs/specs/15_BAKED_NAVIGATION.md) | 130 MiB/floor (peak 260), flight-field vs walk-field, 9 nav.md divergences |
| [Docs/specs/16_ELEVATORS_AND_FLOOR_STREAMING.md](Docs/specs/16_ELEVATORS_AND_FLOOR_STREAMING.md) | 16 shafts not 32, 6.4s revisit vs 130ms first visit, no floor stash |
| [Docs/specs/17_ITEM_DATA_AND_CONTAINERS.md](Docs/specs/17_ITEM_DATA_AND_CONTAINERS.md) | 442 items (not 446), 14 dead CSV columns, nowhere to store anything |
| [Docs/specs/18_BUILD_GATES_AND_CI.md](Docs/specs/18_BUILD_GATES_AND_CI.md) | CI cannot configure (no Vulkan SDK step), 5 platform asymmetries, no -Werror |
| [Docs/specs/19_ECS_COMPONENTS_AND_ORDER.md](Docs/specs/19_ECS_COMPONENTS_AND_ORDER.md) | 39 components, 6 Velocity writers, Corpse loot lost on save |
| [Docs/specs/21_RUMOURS_AND_INFORMATION.md](Docs/specs/21_RUMOURS_AND_INFORMATION.md) | A truth generator with no NPC listener; 4 of 9 kinds unreachable behind a one-line shim |

Each spec opens with **what is already built** so no session re-specifies working
code, and every claim carries a `file:line`.

Specs 20 and 21 additionally carry a dated **what changed while this was being
written** section: both subsystems were wired by a parallel session within the
hour, so the "current state" half of a spec is perishable and is kept separable
from the reasoning half on purpose.

**Per-system contracts** — what the engine does today:

| Layer | Documents |
|---|---|
| World / voxels | [world.md](world.md) · [voxels.md](voxels.md) · [fields.md](fields.md) · [gravity.md](gravity.md) · [destruct.md](destruct.md) · [doors.md](doors.md) · [ddalight.md](ddalight.md) |
| Simulation | [physics.md](physics.md) · [controller.md](controller.md) · [camera.md](camera.md) · [fluid.md](fluid.md) · [nav.md](nav.md) |
| Game layer | [floors.md](floors.md) · [elevators.md](elevators.md) · [npcs.md](npcs.md) · [ai.md](ai.md) · [macrosim.md](macrosim.md) · [monsters.md](monsters.md) · [items.md](items.md) · [props.md](props.md) · [antourage.md](antourage.md) · [inventory.md](inventory.md) · [loadout.md](loadout.md) · [conversation.md](conversation.md) · [production.md](production.md) |
| Platform / UI / Audio | [render.md](render.md) · [audio.md](audio.md) · [hud.md](hud.md) · [menu.md](menu.md) · [ecs.md](ecs.md) · [events.md](events.md) · [netcode.md](netcode.md) |
| Cross-cutting / QA | [performance.md](performance.md) · [bugs.md](bugs.md) · [jirnyak.md](jirnyak.md) · [worldgen.md](worldgen.md) (tombstone) |

---

## 🔧 Build & Execution

### Prerequisites
- C++23 compliant compiler (Clang 16+, GCC 13+, MSVC 2022+)
- CMake 3.21+
- Vulkan drivers + loader (MoltenVK on macOS; LunarG Vulkan SDK on Windows); `glslc` from `shaderc`
- SDL3, EnTT, KTX-Software, Dear ImGui (EnTT, ImGui, KTX-Software, and SDL3 fallback are fetched automatically by CMake via `FetchContent`)

#### Install Dependencies — macOS (Homebrew)
```bash
brew install cmake molten-vk vulkan-headers vulkan-loader shaderc sdl3 entt
```

#### Install Dependencies — Windows (WinGet)
```bat
winget install Microsoft.VisualStudio.2022.BuildTools
winget install Microsoft.WindowsSDK.10.0.26100
winget install KhronosGroup.VulkanSDK
winget install Kitware.CMake
winget install Ninja-build.Ninja
```
Make sure Visual Studio Build Tools includes the **Desktop development with C++** (`Microsoft.VisualStudio.Workload.VCTools`) workload — see [tools/win/README.md](tools/win/README.md) and use `tools\win\build.bat` as the Windows build entry point.

### Building Locally
```bash
# Configure & build headless tests + main binary.
# RELEASE, always. A Debug tree is ~10x slower on the sim (measured: 62.2 ms/frame
# at -O0 against 5.9 ms at -O3, identical code) and reads exactly like a regression
# in whatever landed last — see AGENTS.md §Build.
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j

# Run headless verification suite
ctest --test-dir build --output-on-failure

# Stage an install directory (binary + shaders/*.spv + data/textures/*.ktx2).
# NOT self-contained on macOS: dylibs are bundled only by the CI Package step.
cmake --install build --prefix dist/gigahrush2
```

> Run from the repo root (or from the staged install directory with `shaders/` and
> `data/textures/` beside the binary): `data/textures` is resolved relative to the
> working directory or `GIGA_TEXTURE_DIR` ([problems.md](problems.md) §31).

---

## 📜 License

Distributed under the **True People's License v2.0** — Authors: **Jirnyak (Klaus Schwab)** & **Adolf Petushkov** (2026). Free for all maintainers, developers, and AI research. Zero paywalls.
