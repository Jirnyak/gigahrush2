# NEON-38 — Sound Pack Wiring Audit (`marko/core-sound-pack-wiring`)

**Branch:** `marko/core-sound-pack-wiring` (rebased onto `origin/main` `5a90985b`, integrating merged `sound-hooks`, `sense-gas`, `hermetic-doors`, `u16-ids`, `npcpool`, `NEON-40`, `NEON-43`)  
**Scope:** Connect all 20 CC0 sound groups (65 PCM-16 mono 48 kHz WAVs) from `Docs/staged/audio_wav/data_sounds_draft.csv` into `data/sounds.csv` + `data/sound_cues.csv` + `data/materials.csv` and wire physical `NoiseField` publications across live gameplay systems with **0 new core doors**, **+0 ECS writers**, and **0 double-firing**.

---

## 1. Sound Table & Asset Verification

| Metric | Before (`5a90985b`) | After (`marko/core-sound-pack-wiring`) |
|---|---|---|
| `data/sounds.csv` rows (`kSoundCount`) | `42` | `62` (`<< 254`, `u8` safe) |
| Total WAVs referenced / missing on disk | `222` / `0` | `287` / `0` (`missing=0`) |
| New WAVs added (16-bit PCM mono 48 kHz) | `0` | `65` (`new_bad_fmt=0`, `47.3 s`, `4.33 MB`) |
| `data/sound_cues.csv` rows (`kSoundCueCount`) | `21` | `38` (`+17` action cues) |
| `gen_sound_table.py` ×2 SHA256 | — | `3998c173ad144678e202edfeb664445ef31337178d94f68518c5c42f0455d57d` (match) |
| `gen_sound_cue_table.py` ×2 SHA256 | — | `06ebc1b5220c9d4c9701b958ec1ff15ae9149aecac94648d1f484ae647968c07` (match) |

---

## 2. All 20 Wired Sound Groups, Stealth/AI Radii (`kInvestigateDb = 60 dB`), & Anti-Spam

Free-field mob investigation radius: $r_{\text{inv}} = 10^{(\text{dB} - 60)/20}$ m (`src/game/investigate.h:15`).

| # | `SoundRow` (`id`) | WAVs | `level_db` | $r_{\text{inv}}$ | Event / Physical Origin | Anti-Spam / Edge Law |
|---|---|---:|---:|---:|---|---|
| 1 | `StepFlesh` (`step_flesh`) | 6 | 60 | 1.0 m | `data/materials.csv` (`flesh`, `skin`, `rubble_flesh`, `rubble_skin`) → `sole_step` | Physical stride accumulation (`Gait::stepAtMetres`) |
| 2 | `Eat` (`eat`) | 2 | 50 | 0 m | `data/sound_cues.csv` (`meal,,eat,start,0`) → `sound_cue_step` | Single rising-edge tick on `ActWindow` start |
| 3 | `Drink` (`drink`) | 2 | 52 | 0 m | `data/sound_cues.csv` (`sip,,drink,start,0`) → `sound_cue_step` | Single rising-edge tick on `ActWindow` start |
| 4 | `MedBandage` (`med_bandage`) | 3 | 46 | 0 m | `data/sound_cues.csv` (`heal,,med_bandage,start,0`) → `sound_cue_step` | Single rising-edge tick on `ActWindow` start |
| 5 | `GasCough` (`gas_cough`) | 3 | 78 | **7.9 m** | `src/game/combat.cpp` (`material_damage_step`, `DamageChannel::Chemistry && h.gas`, gated by `armour_keep(..., FormRole::Sense)`) | `kGasCoughCdS = 2.5f` per-body cooldown + `kMaxCoughsPerTick = 2u` crowd cap with deterministic `hash_u32` backoff (`0.35..1.25 s`) |
| 6 | `BreakerSwitch` (`breaker_switch`) | 3 | 70 | **3.2 m** | `src/game/network.cpp` (`network_set_node_enabled`) via `rebake.cpp` & `app_console_cmds.cpp` | Rising edge (`nd.enabled != next`); replaces placeholder `SoundRow::Door` |
| 7 | `LatheCraft` (`lathe_craft`) | 3 | 82 | **12.6 m** | `src/game/craft.cpp` (`craft_item` / `craft_disassemble` / `craft_repair_item` when `InteractKind::Lathe`) | Once per batch craft request (`sounded` guard) or disassemble/repair |
| 8 | `WorkbenchCraft` (`workbench_craft`) | 3 | 72 | **4.0 m** | `src/game/craft.cpp` (`Workbench` / `LabBench` / hands) | Chamber craft (2–5 m); once per batch craft request |
| 9 | `MeleeConcrete` (`melee_concrete`) | 3 | 84 | **15.8 m** | `src/game/combat.cpp` (`swing_step` wall strike on concrete/brick/stone/asphalt/rubble; `best == entt::null`) | Gated by `swingCd`, kinetic energy scaled via `sound_noise_energy` (`ref_j = 50 J`) |
| 10 | `MeleeMetal` (`melee_metal`) | 3 | 86 | **20.0 m** | `src/game/combat.cpp` (`swing_step` wall strike on `StepTread` / density ≥ 2800 kg/m³) | Gated by `swingCd`, kinetic energy scaled via `sound_noise_energy` (`ref_j = 50 J`) |
| 11 | `WoodBreak` (`wood_break`) | 3 | 84 | **15.8 m** | `src/game/combat.cpp` (`swing_step` wood hit + `projectile_step` wooden prop destruction) | Gated by `swingCd` or single prop destruction event (`ref_j = 80 J`) |
| 12 | `HermeticSlam` (`hermetic_slam`) | 3 | 88 | **25.1 m** | `src/game/door.cpp` (`door_toggle_at` / `door_close` on `door_has_hermetic_trait(g)` leaf) | Only when `stamp_group` mutates voxels (`anyWrote == true`) |
| 13 | `SteelDoorCreak` (`steel_door_creak`) | 3 | 72 | **4.0 m** | `src/game/door.cpp` (`door_toggle_at` / `door_open` on hermetic/steel leaf, incl. `door_crowd.cpp` & `LiftCall`) | Only when `clear_group` mutates voxels (`anyWrote == true`) |
| 14 | `TerminalKey` (`terminal_key`) | 4 | 52 | **0 m** | `src/game/craft.cpp` (`InteractKind::Terminal`), `src/game/session.cpp` (`session_act`/`session_move`), `src/app/app_console_cmds.cpp` (Terminal/Teller/LiftPanel) | Chamber (<60 dB, never pulls patrols); single rising edge per accepted move / open |
| 15 | `PumpRack` (`pump_rack`) | 3 | 74 | **5.0 m** | `data/sound_cues.csv` (`shoot`/`reload` on `chizh3_shotgun`) | Single tick inside `ActWindow` (`start+220 ms`, `reload end`) |
| 16 | `Casing` (`casing`) | 4 | 62 | **1.3 m** | `data/sound_cues.csv` (`shoot` cues on 9 firearms) | Single tick per shot (`end,0` / `start+340..600 ms`) |
| 17–20 | `GeigerClick`, `RadioStatic`, `SteamVent`, `WaterDrip` | 14 | 56/66/80/48 | 0/2/10/0 m | Registered in `data/sounds.csv` / `SoundRow` with modal synthesis fallback + CC0 takes | Zero synthetic 125 Hz spam |

---

## 3. Zero Double-Firing Audit (Post-Rebase with `sound-hooks`, `sense-gas`, `hermetic-doors`)

- `src/game/door.cpp`: single `noise_publish` (`door_emit_sound`, line 408) gated strictly by `anyWrote` (`stamp_group`/`clear_group` return).
- `src/game/door_crowd.cpp`: 0 `noise_publish` calls (forwards `noise` into `door_open`/`door_close`).
- `src/app/app_console_cmds.cpp`: 0 `Door`/`BreakerSwitch`/`Craft` `noise_publish` calls (only mutually-exclusive `!handled` `CorpseSearch`, `CrateOpen`, and `TerminalKey` on Terminal/Teller/LiftPanel open; batch craft passes `i == 0 ? &ctx.noiseField : nullptr`).
- `src/game/combat.cpp`: body melee hits route through `origin/main`'s `act_land(..., noise)` (`best != entt::null`); wall hits route through `surface_strike_sound(mat)` (`best == entt::null`); `GasCough` fires in `material_damage_step` only when `DamageChannel::Chemistry && h.gas && !r.lethal && exp.coughCd <= 0.0f` (`armour_keep(..., FormRole::Sense)` suppresses both damage and cough when wearing gas mask).
- `src/game/network.cpp`: single `BreakerSwitch` on `nd.enabled != next`.
- `src/game/craft.cpp` / `src/game/session.cpp`: single helper per craft/session action.

---

## 4. Core Board & Gate Verification (`BEFORE → AFTER` on `5a90985b`)

| Gate / Instrument | Before (`5a90985b`) | After (`marko/core-sound-pack-wiring`) |
|---|---|---|
| `python tools/code_map.py --numbers` | `writers=218` | `writers=218` (**+0 writers, +0 new doors**) |
| `cmake -P tools/check_row_law.cmake` | `PASS` | `GIGA_ROW_LAW=PASS structs=41 contours=42` |
| `cmake -P tools/check_csv_columns.cmake` | `PASS` | `GIGA_CSV_COLUMNS=PASS covered=30/45 columns=285 live=230 gen=45 writeonly=2 dead=8` |
| `cmake -P tools/check_source_rules.cmake` | `PASS` | `GIGA_SOURCE_RULES=PASS files_scanned=568` (`GIGA_CONTENT_WALL ledger=0 names_in_code=0`, `GIGA_COMMENTS 2159/2425`, `GIGA_TEST_COMMENTS 2607/2674`) |
| `cmake -P tools/check_ladder.cmake` | 6 pre-existing errors (`npc_pool_wire`/trigger/demand/needs) | **0 NEON-38 violations** (exact same 6 pre-existing errors, `writers=218`) |
| `MSVC cl /nologo /Zs /W4` (modified `src/` TUs + `tests/game_test.cpp`) | Pre-existing `npc_pool.h(92)` C4244 & `main.cpp` `simNow`/`guard` | **0 errors, 0 warnings in all NEON-38 code** (`combat`, `craft`, `door`, `door_crowd`, `network`, `rebake`, `session`, `app_console_cmds`, `tests/suite_noise.inl`) |
| Live compiled `suite_noise_live.exe` (linked against `5a90985b`) | — | `test_sound_field_all`: **182/182 (0 fails)**; `test_sound_hooks`: **18/18 (0 fails)**; `test_sound_pack_wiring`: **25/25 (0 fails)** (`CMakeLists.txt` pin `84167 → 84192`, `+25`); pre-existing `origin/main` `test_noise_decoy_throw_distracts` had 2 pre-existing fails (`suite_noise.inl:1435-1436`, untouched by NEON-38) |
| `check_core_lock.cmake` | — | Expected `writer marko1olo` on 15 `core` files per `AGENTS.md` §6 (`marko/core-*` review branch) |
