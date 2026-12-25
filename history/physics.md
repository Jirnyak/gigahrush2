# Physics — Vector gravity, jump, swept-AABB collision & rigid bodies

> **Сверка:** рычаги №1–№3 из профиля 2026-08-05 ВЗЯТЫ (`aabb_overlaps_solid` в
> `physics.cpp` поднимает клетку, скипает `mask.empty()` и проверяет `rowBits`/`xyMask`);
> `sweep_axis` субсэмплирует ход по `kVoxelSize`. Закон хода против веса (CANON
> S30, `Climb`) и плавучесть/вязкость из агрегата сред (CANON S16.4, `liquid_frac_at`)
> встроены в `physics_step`. Рядом живёт импульсный твердотел пропов и рагдоллов
> — `rigid_body_step` ([src/sim/rigid.h](src/sim/rigid.h) / [rigid.cpp](src/sim/rigid.cpp)).

Integrates entities against the world they live on and resolves collisions
**one axis at a time** (Quake-style sweep) against sub-voxel masks, so entities
slide along walls and land flush on sub-voxel surfaces.

- **Code:** [src/sim/physics.h](src/sim/physics.h) /
  [physics.cpp](src/sim/physics.cpp),
  [src/sim/rigid.h](src/sim/rigid.h) / [rigid.cpp](src/sim/rigid.cpp)
- **Test:** `tests/world_test.cpp` (`test_physics_lands_on_floor`)
- **Architecture:** карта кода `python3 tools/code_map.py` (архив прозы — [history/SKELETON.md](history/SKELETON.md))

## Model

`physics_step(reg, stack, dt, params)` iterates
`view<Transform, Velocity>(entt::exclude<SelfIntegrating>)` — anything that
integrates its own motion (projectiles, `RigidBody` props/ragdolls) carries
that tag and must NOT be moved twice; until the exclusion existed projectiles
ran at double speed and double gravity:

1. **NoClip:** entities with `NoClip` integrate `tr.pos += vel.v * h`, clear
   `GravityAffected::grounded`, wrap toroidally, and skip gravity/jump/sweep.
2. **Substep** `dt` (up to `maxSubsteps = 4`, capped at `maxStep = kSimDt`) so
   fast movers don't tunnel through thin sub-voxel walls.
3. **Gravity, buoyancy & jump** (only if `GravityAffected`):
   - `vel += accel * h` where `accel = w.gravity().at(tr.pos) * g->scale`;
     "up" = `normalize(-accel)` (with dominant axis `upComp`/`upSign`), so
     jumping and ground detection work under any gravity direction.
   - **Buoyancy + water drag (CANON S16.4):** reads `liquid_frac_at(w, ...)`
     from `"medium_level"` ([world/medium.h](src/world/medium.h)); applies
     upward buoyancy `-accel * (frac * kBuoyancy * h)` (`kBuoyancy = 1000/985`)
     and linear water damping (`kWaterDrag = 4.9f`).
   - **Jump:** if `Jump::wants_jump && g->grounded`, applies `vel.v += up * j->impulse`.
4. **Move against weight — `Climb` (CANON S30):** after gravity,
   bodies carrying `Climb` climb when `hasGravity && climb->drive > 0`:
   - *Legs* (`Climb::legs`): any tangential collision (`climb->hit`) with a
     ledge height `climb->ledge <= kStepAtoms` (`1` sub-voxel = `0.25 m`, measured
     up to `2` body heights `4 * upHalf` by `ledge_atoms` at the impact front).
   - *Grip* (`Climb::grip`): taller ledges when `climb->pressed` (the world ate
     more than half the intended tangential move: `dot(movedTan, movedTan) <
     0.25f * dot(wishTan, wishTan)`, so sliding along a wall does not climb),
     OR when nav requests a vertical step (`climb->up`) while
     `touching_tangential`.
   - Upward velocity along `up` becomes `climb->rate = climb->drive * min(1,
     force / (kg * gMag))` (0 force = no climb, no separate branch). When rising
     stops, residual upward velocity is zeroed (no ballistic launch off ledges).
   - `climb->drive` and `climb->up` are cleared on the last substep so
     knockback/explosions without intent never climb.
6. **Sweep** each axis independently (`sweep_axis_walk`), subsampling by
   `kVoxelSize` and binary-searching back to the last non-overlapping position on
   collision. **No instant step-up under `Climb` (CANON S30 §3):** automatic
   1-atom `kStepRise` (`kVoxelSize + kContactSkin`) only runs for grounded
   entities *without* `Climb` (`canStep = g && g->grounded && climb == nullptr`);
   bodies with `Climb` pay weight via `Climb::legs` even for a 1-atom step.
7. **Impact report & velocity zeroing:** before zeroing collided axes, if the
   killed speed exceeds `4.0f` m/s, records max `Impact::speed` for the game
   layer's damage law (`E = m*v^2/2`).
8. **Ground check:** a collision on `upComp` while moving downward (`dot(vel.v,
   up) <= 0` after climb) sets `GravityAffected::grounded`.
9. **Toroidal wrap:** after integration, the entity's position is wrapped back
   into `[0, kWorldExtent)` on **all three axes** (`wrapf`, [core/wrap.h](src/core/wrap.h)).
   This is what makes the torus real for the *agent*, not just for collision
   queries — walk or fall off any face and you seamlessly re-enter from the
   opposite one (top↔bottom, left↔right, front↔back). Isotropy by construction.

Collision and world-support queries in [src/sim/physics.h](src/sim/physics.h):
- `aabb_overlaps_solid(world|grid, pos, half)` — tests `rowBits`/`xyMask` per z
  word across macro cells, skipping `mask.empty()`.
- `stand_probe(world, centre, half)` — returns `StandProbe{fits, supported}` in
  the live gravity regime (`regime_down`), testing a 1-sub-voxel foot slab.
- `stand_centre(world, foot, half)` — places the sole flush above `foot` by
  `half_along_axis + kContactSkin` (`kContactSkin = 0.01f`).
- `support_gap_sub(...)` — counts air sub-voxel layers under the sole along
  `down` (or `kNoSupportSub = -1`).

## Rigid-body solver (`rigid_body_step`)

CPU props and multi-part ragdolls (`RigidBody + Transform + Velocity +
SelfIntegrating`, [src/sim/rigid.h](src/sim/rigid.h) / [rigid.cpp](src/sim/rigid.cpp))
run in `rigid_body_step` (substeps ≤ `0.004f` s):
- Sequential-impulse sphere / multi-sphere (`ContactForm`, up to 14 spheres for
  boxes via `form_from_box`) vs. sub-voxels (`sphere_deepest_contact` reads the
  struck atom's material via `sub_material_at`), body-pair, and agent-capsule
  contacts with Coulomb friction, rolling resistance (`kRollCrr`), and
  material-pair restitution/friction.
- `JointLink` constraints (hinges with `restLen = 0` or ropes, `kJointIters = 8`,
  `kJointBias = 0.2f`).
- **No chain self-collision:** union-find over `JointLink` assigns each connected
  component a `RigidBody::chain` id once per tick; `resolve_pair` skips pairs
  with the same non-zero `chain`, eliminating contact-vs-joint jitter so
  ragdoll piles actually reach sleep (`asleep`).
- **F1 presence bubble ([src/sim/presence.h](src/sim/presence.h)):** registers
  `"ragdolls:chains"` (`PresenceLevel::kFull` = 64 m, `PresenceClass::kFreeze`,
  2.0 ms budget / 17.9 µs per chain → N=111) over `CellBins` of chain roots.
  Quiet chains outside the bubble (`quietTicks >= kSuspendQuietTicks ==
  kSleepAfter == 32`, without needing ground contact) set `RigidBody::suspended`
  and drop out of integration/links/pairs while preserving pose and entities;
  they wake on bubble re-entry, external velocity writes (`rigid_wake_body`),
  contacts, or dirty world cells (`rigid_wake_dirty_cells`). Single bodies
  (`chain == 0`) are not suspended by F1.

## Сопротивления воздуха нет

Снято владельцем 2026-12-21: «это плохо, что есть сопротивление воздуха, но оно не работает и у него
какая-то своя масса — просто снести нафиг». Оно сечение брало с бокса вида, а массу — по умолчанию
70 кг, поэтому пулю не тормозило, а честная масса пули превращала её в «улитку». Следствие сноса: у
живого тела нет терминальной скорости — падение в сквозной шахте тора разгоняет его без предела; у
твёрдого тела потолок — `kMaxLinSpeed`.

Пока не построено (одобрено, отложено владельцем 2026-08-17): **сгорание** —
урон от нагрева выше пороговой скорости через Mass/Impact-шов (E = m·v²/2),
вторая константа-ручка рядом с `kAirDragCoef`.

## Scale

`kCellSize = 2.0` ([voxels.md](voxels.md)), so gravity, jump impulse, and move
speed are in real m/s² / m/s over a 256 m torus (`kWorldExtent`). The wrap period
is `kWorldExtent = kMacroDim · kCellSize`; keep any world-space distance math on
the torus going through `wrap_delta` so it respects the seam.

## Where the tick actually goes (measured 2026-08-05)

Profiled on floor 0 with ~270 bodies (`/usr/bin/sample` on a long `--shot`):
**`physics_step` is 77% of the main thread**, and effectively all of it is
`sweep_axis → aabb_overlaps_solid → voxel_solid`. The arithmetic explains it —
`aabb_overlaps_solid` tests **every sub-voxel** the box covers (a 0.6×0.6×1.8 m
walker ≈ 3×3×8 = 72), and a blocked `sweep_axis` then re-tests the whole box **12
more times** in its binary search: up to ~950 voxel probes per axis, ×3 axes ×270
bodies ×125 Hz ≈ 10⁸ probes/s, each doing three `wrapi`, three div/mod and a mask
lookup. It stays inside the frame budget in Release and is nowhere near it in
Debug (see [performance.md](performance.md)).

Levers 1–3 below are **already implemented** in `aabb_overlaps_solid`
([src/sim/physics.cpp](src/sim/physics.cpp)); levers 4–5 remain unimplemented:

1. **Hoist the cell (DONE).** `aabb_overlaps_solid` resolves each macro cell
   once per cell-run instead of per voxel.
2. **Test a ROW, not a voxel (DONE).** Builds `rowBits` and `xyMask` and tests
   `mask.words[sz] & xyMask` per z-layer.
3. **Skip empty cells whole (DONE).** `if (mask.empty()) continue;` skips air
   cells with no inner loop.
4. **Drop the binary search (TODO).** A swept DDA marching voxel planes would
   find the contact directly instead of 12 binary-search re-tests per hit axis.
5. **Test only the leading slab (TODO).** A step shorter than a sub-voxel can
   only newly touch the face it moved into, not the whole box.

## Tunables

All on components, nothing baked into the solver: `AABB::half`, `Mass::kg`,
`Jump::impulse`, `GravityAffected::scale`, `Climb::{legs, grip, pace, run}`.
Solver knobs (`maxSubsteps`, `maxStep`) live in `PhysicsParams`.

## Connections

Reads [gravity.md](gravity.md), sub-voxel masks ([voxels.md](voxels.md)), and
`"medium_level"` liquid fraction ([fluid.md](fluid.md), `world/medium.h`).
Vertical axis and `Climb` against weight are owned here; tangential velocity
and `Climb::drive` / `Climb::up` come from [controller.md](controller.md) and
`guide_step` ([nav.md](nav.md)). Operates per-layer via
[world.md](world.md)/`LevelStack`.
