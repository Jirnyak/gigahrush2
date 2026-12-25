# Voxels — Macro grid & sub-voxel masks

The single source of truth for world occupancy: a flat **128³ macro grid** of
typed cells, each subdivided into an **8³ sub-voxel** blocker mask.

- **Code:** [src/world/macro_grid.h](src/world/macro_grid.h) /
  [macro_grid.cpp](src/world/macro_grid.cpp),
  [src/world/types.h](src/world/types.h)
- **Renderer:** [src/render/raymarch_pass.h](src/render/raymarch_pass.h) /
  [voxel_mirror.h](src/render/voxel_mirror.h)
- **Architecture:** карта кода `python3 tools/code_map.py` (архив прозы — [history/SKELETON.md](history/SKELETON.md))

## Model

- **Macro cell** carries a `CellType` (game-defined `uint16_t`: 0 = air) and a
  `SubMask` (occupancy). Stored **structure-of-arrays**: `types_` and `masks_`
  in separate contiguous vectors, so a system that only cares about occupancy
  never touches type memory.
- **SubMask** = `kSubVoxels` (512) bits packed into `kSubMaskWords` (8) ×
  `uint64_t`. `test/set/clear` are bit ops; `intersects` is the collision fast
  path (bitwise-AND the two masks). A fully solid cell and a half-carved one
  cost the same to query.
- **Toroidal.** Every accessor runs coordinates through `wrap_macro`
  ([core/wrap.h](src/core/wrap.h)); there are no edges. Global voxel space is
  `kMacroDim × kSubDim = 1024` voxels per axis, also wrapping.

## Tunables

Three knobs, all in [types.h](src/world/types.h): `kMacroDim` (128), `kSubDim`
(8), and `kCellSize` (**2.0** — one macro cell is ~2 m, matching the reference
game's block scale, so a sub-voxel is 0.25 m). `kCellSize` ties grid space to ECS
`Transform` space 1:1, and `kWorldExtent = kMacroDim · kCellSize` (256 m) is the
torus period entity positions wrap against ([physics.md](history/physics.md)). Flipping
`kSubDim` to 16 grows the mask automatically via `kSubMaskWords`. **⚠ NOT a one-line
change in practice:** `destruct.cpp` hardcodes the sub-voxel key packing for 8³ (shift 9,
mask 511, `>>3 & 7`), and a `static_assert(kSubDim == 8)` pins this in the source so the
mismatch is a compile error rather than a silent wrong answer. A real change to `kSubDim`
requires updating `pack_key`/`unpack_key`/`key_at` in `destruct.cpp` as well. **Why 128 and
not 256:** 128³ is the deliberate active-floor size — one floor is live at a time
and depth comes from the W-stack, so a bigger N buys floor *size*, not more
simulation, while the renderer's O(N³) surface scan and sub-voxel RAM (138 MB →
1.11 GB at 256) break first. See [performance.md](performance.md) §Active-floor
sizing.

## Dense, not sparse

The grid is fully dense SoA — every one of the 2 M cells is stored, whether solid
or air. That is deliberate: it is branch-free to index, cache-friendly to scan,
and trivially serializable (save the whole world verbatim). With disk unlimited
and 8 GB RAM, there is no reason to sparsify. New world state (fields, stains)
follows the same dense shape — **at macro resolution**. The 8³ sub-voxel layer is
the exception: it stays a *sparse* per-cell blocker mask, never a second dense
1024³ simulation grid (≈ 1 GB/field — the wall in
[performance.md](performance.md) §The compute split). Macro = dense; sub-voxel =
sparse mask. See [performance.md](performance.md).

## Rendering

The world is drawn by the **raymarch pass** ([render.md](render.md),
[src/render/raymarch_pass.h](src/render/raymarch_pass.h)): a fullscreen
two-level DDA over the GPU **voxel mirror**
([src/render/voxel_mirror.h](src/render/voxel_mirror.h), with 8³ brick
occupancy `occ_` and on-demand `pagePool` sizing via `fit_pool_` in
[src/render/voxel_mirror.cpp](src/render/voxel_mirror.cpp)) — the same masks
physics collides against, synced two-way with the GPU medium automaton (S16.3).
Per pixel: macro DDA skips empty cells by a 1-byte class, fully-solid cells hit
at the entry face with no mask read, and only boundary/medium cells pay the 8³
bit DDA or `pagePool` read. Every sub-voxel renders honestly at 0.25 m — there
is no meshing, no instance list, and **no rebuild**: a carve costs the renderer
64 B (+ 2 B type / 4 B pageIdx / 1 KiB page if mixed) per dirty cell of PCIe
traffic. The old greedy meshers (sub_mesh.h, cube_merge.h) and their
pathological cases (the padic checkerboard's 32 boxes/cell) are gone — a
checkerboard costs the DDA the same as a solid wall.

## Data-driven extension

Add a cell type → add one row to [data/materials.csv](data/materials.csv) and
re-run `tools/gen_material_table.py`, which emits `world/materials.h`,
`render/material_table.h` and the GLSL sibling. Hand-editing material tables is
guarded by the `source_rules` / `tables_fresh` ctests. No engine branch. Carving
detail = clearing/setting sub-voxel bits; physics picks it up for free because
collision reads the same masks.

## Destruction

Carving is no longer hypothetical: [destruct.md](history/destruct.md) is the ONE
universal way sub-voxels leave the grid at runtime — probabilistic
hardness-vs-power rolls per material ([world/material_props.h]) with endurance
threshold `kCarveEnduranceInv` ([world/destruct.h]), layered per-sub-voxel
materials via the sparse `SubField` registry ([world/subfield.h]), and a
bounded hierarchical connectivity sweep (`kDetachNodeBudget = 512`, escalating
larger components to incremental `big_judge_step`) that converts unsupported
components **in place** to loose `rubble_*` materials (`material_rubble_of`) so
they fall via the GPU medium automaton while `CarveResult::detached` feeds
cosmetic particle bursts. Physics picks every hole up for free (collision reads
the same masks); derived caches are paid via `GeomWriter::Carve`
([game/geom_writer.h]) and `CarveResult::dirtyCells`. The raymarcher draws the
holes and `sub_material` pages directly per pixel (§Rendering above;
[history/destruct.md] §Рендер).

## Connections

Consumed by [physics.md](history/physics.md) (swept-AABB vs. masks), the GPU cellular
medium automaton ([fluid.md](history/fluid.md), [world/medium.h](src/world/medium.h)),
[nav.md](history/nav.md) (`ClearanceField` / `surface_face_at`), and the renderer.
Overlaid by runtime [fields.md](history/fields.md). Mutated at runtime through
[destruct.md](history/destruct.md), doors ([game/door.h]), and the medium automaton's
readback seam (all tracked via [game/geom_writer.h]).
