# Worldgen — DELETED (2026-08-02)

> **Сверка 2026-12-01 (HEAD `799597b5`):** геометрических модулей ТРИ — `padic`
> (этаж 4), `blame` (этаж 5) и `khrushi` (этаж 6, старт `start_floor_number()`).
> Засев воды в `padic_apply_rules` идёт через материю автомата (`kMatWater`
> субвоксели через `materialize_sub_page` + `medium_recount`, прежнее поле
> `kFluidField` / `fluid_step` удалены). Позиционных режимов `maze`/`floors` нет;
> [src/app/main.cpp](src/app/main.cpp) принимает только флаги (`--shot`,
> `--frames`, `--ride`, `--floor`, `--lift`, `--no-hud`, `--no-crt`, `--vr`/`--sbs`,
> `--sound`/`--no-sound`, `--window-front`, `--prof`, `--pos`, `--yaw`, `--pitch`,
> `--orbit`, `--action`, `--mirror-verify`, `--save-dir`). Как надгробие старого
> worldgen — док годен.

**This system no longer exists.** `src/app/worldgen.{cpp,h}` were removed with the
legacy meshers, and the two launch modes this file used to document —
`gigahrush2 maze` and `gigahrush2 floors` — are gone with them:
[src/app/main.cpp](src/app/main.cpp) parses only flags and has no positional
world-mode argument at all.

The document is kept as a tombstone rather than deleted because
[ARCHITECTURE.md](ARCHITECTURE.md) and older commit messages link to it, and a
dangling link reads as "the doc was lost" rather than "the system was cut".

## What replaced it

Geometry is a **floor module**: a folder under `src/game/floors/<name>/` claimed
by the floor catalog (`FloorCatalog`). See [floors.md](floors.md) for the module
contract and [src/game/floor_gen.h](src/game/floor_gen.h) for the dispatch seam.
There are three registered floor modules today:
- **padic** ([src/game/floors/padic](src/game/floors/padic), floor 4) — dormitory
  tower of 3-cell storeys on a two-slab sandwich, BSP apartments, stair shafts.
- **blame** ([src/game/floors/blame](src/game/floors/blame), floor 5) — sculpted
  megastructure void with chasms, bridges, and serpentine stairs.
- **khrushi** ([src/game/floors/khrushi](src/game/floors/khrushi), floor 6,
  `start_floor_number()`) — open microdistrict with street slab and 10-storey blocks.

## What survived the deletion, and where it lives now

- **Cell scale** — one macro cell is ~2 m (`kCellSize = 2.0`,
  [src/world/types.h](src/world/types.h)), so a sub-voxel is 0.25 m and the
  128-cell torus is **256 m** across (`kWorldExtent`). Unchanged.
- **Determinism** — the ONE-FLOOR-ONE-SEED law. A floor's geometry is a pure
  function of `(seed, floor number, FloorSpec)`, which is what lets a
  streamed-out floor be regenerated bit-for-bit on return instead of persisted.
  See [floors.md](floors.md).
- **The maze's purpose** — proving isotropy and the torus visually — is now
  served by the isotropy tests (`test_antourage_isotropy`, `test_gravity_frames`)
  rather than by a launchable world.

## What survived — water & the medium automaton

The old FloorStack mode seeded a transient `fluid` field near spawn. Today the
separate `fluid_step` / `kFluidField` pipeline is gone: `padic_apply_rules`
seeds standing water directly as `kMatWater` sub-voxels (`materialize_sub_page`
+ `medium_recount` in [src/world/medium.h](src/world/medium.h)) inside lattice
pits (skipping lift shafts) and stair sumps, simulated by the cellular medium
automaton. See [problems.md](problems.md) §13 for the historical context.
