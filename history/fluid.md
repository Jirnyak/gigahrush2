# Fluid & Cellular Medium — GPU sub-voxel automaton (CANON S16)

> **Статус:** старые CPU-солвер `src/sim/fluid.{h,cpp}` (поле `"fluid"`) и
> газовый пасс `src/render/gpu_gas_pass.h` / `shaders/gas_sim.comp` **УДАЛЕНЫ**
> (CANON S16.7, 2026-08-24/25). Их заменил единый GPU-автомат материи над
> субвокселями 1024³.

Liquids, gases, and loose carved/detached `rubble_*` debris share one
deterministic cellular automaton over sub-voxel materials. Movement conserves
mass; step 4 of `medium_sim.comp` applies the TRANSITION table (below) — its
derived `lone` rule erases stray splashes into air, and that loss is counted
(`uCnt[12]`), not conserved.

- **GPU pass:** [src/render/gpu_medium_pass.h](src/render/gpu_medium_pass.h) /
  [gpu_medium_pass.cpp](src/render/gpu_medium_pass.cpp),
  [shaders/medium_sim.comp](shaders/medium_sim.comp)
- **Aggregates & world birth/collapse:**
  [src/world/medium.h](src/world/medium.h),
  [src/world/floor_awaken.h](src/world/floor_awaken.h) /
  [floor_awaken.cpp](src/world/floor_awaken.cpp)
- **Material parameters:** [data/materials.csv](data/materials.csv) →
  `material_is_medium`, `material_phase`, `material_bears_load`
  ([src/world/material_props.h](src/world/material_props.h))
- **Architecture:** [CANON.md](CANON.md) §S16, [SKELETON.md](SKELETON.md)

## Model

1. **One truth (`sub_material`):** water, urine, toxic gas (etc.) are rows in
   `data/materials.csv` with `density`, `flow`, `diffusion`; the loose
   `rubble_*` twins are not CSV rows — `tools/gen_material_table.py` derives one
   per breakable solid row (`"rubble_" + name`). There is no dissipation column: the lone
   fade chance is derived by the codegen (`lone_fade` → a derived `lone` rule of the
   transition table).
1a. **Transitions «материал → материал при условии» (CANON S16, 2026-12-01):**
   [data/transitions.csv](data/transitions.csv) — `from, to, when (always | touch),
   by, time_s`; the codegen derives the per-substep chance
   `p = 1 − exp(−1/(τ·31.25))` and appends every mobile row's `lone → air` rule
   (mass law, same salt and chance as before) → `kTrFirst/kTrCount/kTrKind/kTrTo/
   kTrBy/kTrChance` in `shaders/material_surface.glsl`. Conditions are judged on
   the block BEFORE the step (simultaneous), at most one transition per atom per
   substep. A material with an `always` rule is RESTLESS (`kMatRestless`): its cell
   never falls asleep, or a dying flame in a quiet cell would freeze. First step
   is mobile-only (owner): the generator rejects a rule from or into a solid —
   solid is geometry (mask, nav, anchors, static light). Today: fire burns out to
   smoke, water douses fire, fuel ignites from fire (gate `test_transitions`).
   Movement in `shaders/medium_sim.comp` reads those parameters, never
   branching on `phase` (CANON S16.2).
2. **In-place on `VoxelMirror`:** `GpuMediumPass` runs 8-phase Margolus blocks
   directly inside `VoxelMirror`'s `pagePool` (no second GPU matter grid),
   stepping along `regime_down(world.gravity().regime)` passed via
   `MediumPush::downStep`.
3. **Cadence & budget:** steps every 4th sim tick (`kSimHz / 4 = 31.25 Hz`)
   using activity bitsets and stochastic budget dispatch; resting matter costs
   zero dispatches.
4. **Two-way seam & frontier:**
   - **Frontier:** CPU opens `sub_material` pages ahead of live cells
     (`open_frontier_cube`, `kFrontierRadius = 6`, `floor_open_frontier` at
     floor birth, plus GPU page-request channel `kPageReqCap` and hold grid
     `kHoldGridDim = 16` / `collapse_uniform_cursor_step`), keeping physics
     independent of frame cadence.
   - **Readback (`record_readback` / `apply_readback`):** fenced ring
     (`kRbRegions = kMaxFramesInFlight + 1`, `kRbSlotCap = 8192`) copies changed
     pages slot-for-slot back to CPU `"sub_material"`, updating `SubMask` for
     settled vs. falling rubble (S16.10).

## Macro aggregates (`src/world/medium.h`)

Both `floor_awaken(world)` (at floor entry) and `medium_recount(world, ci, page)`
(on readback) call `medium_digest_page` / `medium_digest_uniform` to maintain
two dense `128³` fields in `world.fields()`:

- `"medium_level"` (`kMediumLevelField`, `uint32_t`): low 16 bits = liquid
  quanta (`0..512`), high 16 bits = gas quanta. Consumed via `liquid_frac_at` /
  `gas_frac_at` (e.g., buoyancy and water drag in [physics.md](physics.md)).
- `"medium_mobile"` (`kMediumMobileField`, `uint8_t`): non-zero if the cell
  contains any atom with `material_is_medium(m)`, used by floor waking.

## Connections

Stored in [fields.md](fields.md) (`SubField<CellType> "sub_material"` +
aggregate `Field`s), reads [gravity.md](gravity.md) (`regime_down`), rendered
directly from `VoxelMirror` by [RaymarchPass](src/render/raymarch_pass.h), and
fed by [destruct.md](destruct.md) (`rubble_*`) and emitters (`needs.cpp`).
