# Diffusion — Danger / scent fields

A scalar `float` field (default `"danger"`) that **spreads and fades** over the
macro grid: a deterministic, double-buffered diffusion step relaxes each cell
toward its open neighbours (the discrete heat equation) while a fraction
evaporates every step. A source — spilled blood, a gunshot's noise, a fear
pheromone — bleeds outward through the walkable void and dies away, giving agents
a **gradient to flee up or seek down** with *no pathfinding*.

- **Code:** [src/sim/diffusion.h](src/sim/diffusion.h) /
  [.cpp](src/sim/diffusion.cpp)
- **Tests:** [tests/world_test.cpp](tests/world_test.cpp) (`test_diffusion`),
  [tests/suite_diffusion.inl](tests/suite_diffusion.inl) (`test_diffusion_all`)
- **Architecture:** карта кода `python3 tools/code_map.py` (архив прозы — [history/SKELETON.md](history/SKELETON.md))

While liquids, gases, and loose rubble moved to the GPU cellular medium
automaton ([fluid.md](fluid.md), CANON S16), `"danger"` scent diffusion keeps
the deterministic double-buffered CPU solver over a macro `Field<float>`.

## Model

`diffusion_step(world, params)` advances the named field one step:

1. Read the whole field from one buffer, write the next into a second — so the
   result is **independent of iteration order** (reproducible across runs and
   platforms, `master_prompt.md` §11). Buffers swap at the end.
2. Два вопроса вместо одного клеточного (эпик occupancy 2026-08-26, §60):
   **ёмкость** — клетка ДЕРЖИТ поле, если в маске есть воздух (`!full()`);
   **поток** — каждый из 6 членов Лапласиана гейтится ГРАННЫМ битом:
   `face_clearance >= 1` («газу хватает атома» — сквозная воздушная колонка
   через полуокна обеих клеток, закон один на дерево —
   [src/world/clearance.h]). `acc += Σ (neighbour − c)` по открытым граням,
   затем `next = (c + rate·acc) · (1 − decay)`.
3. Глухая грань не пропускает ничего — **no-flux (Neumann) boundary** на
   уровне ГРАНИ: запах не течёт и сквозь ЛЕПЛЕНУЮ стену в частичной клетке
   (прежний клеточный предикат её не видел), pools in rooms and leaks
   through doorways. Полностью твёрдая клетка по-прежнему держится в 0.
4. Values below `minLevel` clamp to 0, keeping the field tidy (no infinite
   residue tail).

All three axes **wrap** — the field is periodic on the torus like everything else
([world.md](world.md)).

## Stability

Explicit 6-neighbour diffusion is stable only while `rate · 6 ≤ 1`, so keep
`rate ≤ ~1/6 (0.166)`. The default **`0.15`** leaves headroom against the
checkerboard mode (worst-case per-step update factor 0.8 < 1), so the field can
never blow up. `test_diffusion` asserts monotone non-increasing total mass over 50
steps as the guardrail.

## Tunables (`DiffusionParams`)

| Field | Default | Meaning |
|-------|---------|---------|
| `field` | `"danger"` | which `float` field to diffuse (run several by name) |
| `rate` | `0.15` | diffusion coefficient per step — larger spreads faster; keep ≤ ~1/6 |
| `decay` | `0.02` | fraction that evaporates per step (the scent fades) |
| `minLevel` | `1e-4` | clamp residues below this to 0 |

## The gradient — how agents use it

```cpp
vec3 g = diffusion_gradient(field, grid, x, y, z);
// danger rises along +g  →  an agent FLEES along −g
```

A wrapped central difference over **open** neighbours per axis (using
`DiffusionScratch` face bitsets for crowd ticks, or `MacroGrid` directly for
one-off calls), falling back to a one-sided difference when one side is walled
(that side carries no flux) and to 0 when both sides are walls. Cheap and
allocation-free — safe to call per agent on the tick.
`DiffusionDriver` ([src/sim/diffusion.h](src/sim/diffusion.h)) owns the
scratch (`back` 8 MiB, `open` 256 KiB capacity bitset, `faceX`/`faceY`/`faceZ`
3 × 256 KiB flux bitsets, and `hotGroups` 4 KiB per-64-cell skip bitset) and
the quiet-floor gate (`driver.hot`). In [src/app/main.cpp](src/app/main.cpp),
`ai_panic_publish_step` writes panic through `DiffusionDriver`,
`diffusion_tick` advances `"danger"`, and `ai_step`
([src/game/ai.cpp](src/game/ai.cpp)) reads `diffusion_gradient` so fleeing
bodies steer via `guide_step` ([nav.md](nav.md)). Geometry mutations notify it
via `GeomWriter` / `diffusion_mark_cell` (and `diffusion_mark_geometry_dirty`
for full bitset rebuild).

## What it is *not*

Three distinct notions of "danger" must not be conflated:

- **This diffusion field** — a *dynamic, spatial, runtime* scalar that spreads and
  fades. The flee/seek gradient.
- **Baked zone navigation** ([nav.md](nav.md)) — *static/rebaked* zone-graph
  and per-zone flow planes. Diffusion is emphatically **not** pathfinding; it
  has no goal and no route.
- **The authored per-floor hostility *rating*** (`FloorSpec::hostility`,
  [floors.md](floors.md)) — a *designer constant* that scales mob spawn count/tier.
  Nothing to do with the field.

## Where it runs

`diffusion_tick` runs `diffusion_step` on a coarse cadence derived FROM the sim
tick, not per tick: `kDiffusionSweepTicks = 25` at `kSimHz = 125` is exactly
**5 sweeps/s** ([src/sim/diffusion.h](src/sim/diffusion.h)). The reference's
`danger_field.ts` runs ~2×/s, but 125 has only the divisors 1, 5, 25 and 125, so
5/s is the nearest cadence that stays integral and keeps every decay figure
exact. Not per frame; on quiet floors (`driver.hot == false`) `diffusion_tick`
skips the sweep altogether, and PASS 1 (`hotGroups`) skips zero 64-cell runs.
The CPU agent tick never pays for the diffusion sweep.

## Connections

Stored as a [fields.md](fields.md) `float` field; blocked by [voxels.md](voxels.md)
masks via [world/clearance.h](src/world/clearance.h) (`face_clearance_at >= 1`,
no-flux walls); periodic on the [world.md](world.md) torus; the gradient feeds
live utility-AI (`ai_step` / `guide_step`) alongside [nav.md](nav.md).
