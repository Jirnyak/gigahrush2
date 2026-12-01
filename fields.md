# Fields — Runtime typed scalar fields

The design pillar: a field is *just* a 128³ array of some POD type, keyed by
name and **created on demand**. "We wanted temperature, so we made a 128³ field"
is literally the API.

- **Code:** [src/world/field.h](src/world/field.h)
- **Architecture:** [ARCHITECTURE.md](ARCHITECTURE.md) §L1

## Model

```cpp
auto& temp = world.fields().get_or_create<float>("temperature", 20.0f);
temp.at(x, y, z) = 21.5f;          // toroidal accessors, mirror the grid
```

- `Field<T>` — dense `kMacroCells` (128³) vector of `T`, with toroidal `at()`
  matching the macro grid so field and cell coordinates always line up.
- `FieldRegistry` — type-erased ownership so fields of different `T` coexist,
  keyed by name. `find<T>` returns `nullptr` if absent **or** if `T` mismatches
  the stored element type — it never reinterprets memory. `get_or_create<T>`
  also checks `type_tag<T>()` (in Release as well as Debug) and aborts loudly on
  a type mismatch rather than corrupting memory.

## No RTTI

The core is built `-fno-rtti`, so type identity uses `type_tag<T>()` (the
address of a per-type `static` byte) instead of `typeid`. Comparing tags is a
pointer compare and catches wrong-`T` access exactly as `typeid` would. Do not
reintroduce `<typeinfo>`.

## Why this exists

No schema, no codegen, no recompile to add a world quantity. Any system —
fluid, temperature, light, pheromones, pressure, ownership — registers its own
field and gets a flat, cache-friendly 128³ array. Fields are the extensible
data plane over the fixed occupancy grid ([voxels.md](voxels.md)).

## Dense is the point — cost & the sparse temptation

A field is deliberately **dense**: every one of the 2 M cells is stored. The
memory is small and the access pattern is ideal. One `128³` field costs:

| Element `T` | Bytes/cell | Field size |
|-------------|-----------|-----------|
| `uint8_t`   | 1 | **2 MB** |
| `float`     | 4 | **8 MB** |
| `float`×4   | 16 | 32 MB |

With ~8 GB of RAM ([performance.md](performance.md)) you can afford *hundreds* of
dense fields. So resist the web-era instinct to store "only the interesting
cells" in a hash map: a dense field is branch-free, cache-friendly,
parallelizable, and serializes with the world verbatim. Use dense by default;
only sparsify if a specific field genuinely blows the RAM budget.

**Dense at macro res only.** Everything above is the *macro* grid (128³, 2 M
cells). A dense field at *sub-voxel* resolution is a different animal: 128³ × 8³ =
1024³ ≈ 1.07 **billion** cells — ~1 GB per byte-field, hundreds of ms per pass.
That is the real budget wall ([performance.md](performance.md) §The compute
split). Fields live on the macro grid; the 8³ sub-voxel layer stays a *sparse*
occupancy mask, never a second dense simulation field.

**The sanctioned exception: `SubField<T>`** (`world/subfield.h`,
[destruct.md](destruct.md)). When a field genuinely needs the 0.25 m atom —
per-sub-voxel *materials* (`"sub_material"`) and *surface stains* (`"stain"`)
are the canonical cases — it goes through the paged sparse registry
`world.subfields()`, never a hand-rolled dense array. Uniform cells cost nothing
beyond an 8 MB page table; a mixed cell costs one 8³ page; and the worst case
degrades *exactly* to the dense bound above (2 GiB for a `uint16` field),
linearly, with flat-vector storage and two-load reads the whole way. `SubField`
also provides `compact()` (used at floor awaken) and valid-empty move semantics
(`revive_empty()`) for zero-copy floor saves. Dense-at-sub-res stays forbidden;
sparse-with-a-dense-ceiling is the engine's shape for it.

**Blood/urine/stains** (`"stain"`, [src/world/stain.h](src/world/stain.h)) use
`SubField<StainRGB>` (3 B/sub-voxel on CPU, repacked to RGBA8 on GPU in
`VoxelMirror`'s `stainPool_` up to `kStainPageCap = 16384` pages = 32 MiB):
nothing is allocated until painted onto solid atoms, carved atoms clear their
stain in `remove_key`, and all-zero pages collapse back to unpaged.

## Where fields run — GPU compute & CPU diffusion

- **Sub-voxel matter (CANON S16, built):** fluids, gases, and loose `rubble_*`
  debris run on the GPU via `GpuMediumPass`
  ([src/render/gpu_medium_pass.h](src/render/gpu_medium_pass.h)) +
  `shaders/medium_sim.comp` (8-phase Margolus blocks in-place over
  `VoxelMirror`'s `pagePool`). Its two-way readback updates `"sub_material"` on
  CPU and recomputes two dense macro aggregate fields in `world.fields()`
  ([src/world/medium.h](src/world/medium.h)): `"medium_level"` (`uint32_t`:
  liquid/gas quanta per cell) and `"medium_mobile"` (`uint8_t`). The old
  `shaders/gas_sim.comp` and CPU `sim/fluid.{h,cpp}` are deleted.
- **Danger scent diffusion:** `"danger"` (`kDangerField`) runs on CPU at a
  coarse 5 Hz cadence via `DiffusionDriver` ([diffusion.md](diffusion.md)),
  with a quiet-floor gate so idle floors pay zero work.
- **Static / baked overlays:** light emitter and visibility structures live as
  dedicated POD bakes in `src/game/` (`RebakeScheduler`).

## Connections

[world/medium.h](src/world/medium.h) maintains the `"medium_level"` and
`"medium_mobile"` aggregate fields read by [physics.md](physics.md) (buoyancy)
and floor waking; [diffusion.md](diffusion.md) maintains `"danger"`.
[RaymarchPass](src/render/raymarch_pass.h) reads `VoxelMirror` directly
([render.md](render.md)). A game adds whatever fields its
[monsters.md](monsters.md) / [macrosim.md](macrosim.md) systems need.
