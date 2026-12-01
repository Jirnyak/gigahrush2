# ECS — Entities, components, systems

> **Сверка с кодом на `799597b5`:** таблица универсальных компонентов и порядок
> тика синхронизированы с [src/ecs/components.h](src/ecs/components.h) (22
> `GIGA_ROW` POD-компонента), [src/app/main.cpp](src/app/main.cpp) и
> архитектурой лестницы S33 ([CANON.md](CANON.md)).

The engine uses **EnTT** directly, aliased to `giga::Registry` / `giga::Entity`
so call sites don't leak the third-party type. Built with `ENTT_NOEXCEPTION` to
match the core's `-fno-exceptions` (on MSVC `/EHsc` is used for STL compatibility,
while `source_rules` enforces no exceptions across both hosts). All core
components are POD structs registered via `GIGA_ROW` (no virtuals, no heap
pointers).

- **Code:** [src/ecs/registry.h](src/ecs/registry.h),
  [src/ecs/components.h](src/ecs/components.h)
- **Systems:** [src/sim/](src/sim), [src/game/](src/game)
- **Architecture:** [SKELETON.md](SKELETON.md), [CANON.md](CANON.md) S33

## Universal components (`src/ecs/components.h`)

These are the *engine-core* POD components (`GIGA_ROW`, 22 types total) — the
minimum to move bodies, attach joints/parts, anchor sub-voxel props, and render.
Game modules (`src/game/`) layer gameplay components (`BodyPlan`, `Gait`,
`PropOf`, `PropMesh`, `PropLight`, `Interactable`, `PropFallMode`, `ShieldProgram`,
`Charge`, `ChargeArmed`, `SubVoxelAnchor`, `Health`, `Faction`, `Inventory`, etc.)
alongside them per the S33 ladder.

| Component | Purpose |
|-----------|---------|
| `Transform` | `pos` (world units) + `layer` (`LayerId`, storage slot W) |
| `Velocity` | linear velocity |
| `AABB` | half-extents for swept-AABB collision & culling |
| `Mass` | kg — physical context (`E = mv²/2`, `p = mv`) |
| `Impact` | speed killed by collision this step; game layer consumes and removes |
| `GravityAffected` | opt-in to layer gravity; `grounded` set by physics |
| `Jump` | jump impulse + `wants_jump` request |
| `Climb` | ladder/surface climb state (`active`, `wasOnWall`, wall normal `nx`/`ny`/`nz`) |
| `CameraTag` | `yaw`/`pitch`/`fovY`/`eyeOffset`/`recoilPitch` — marks the view entity |
| `Controller` | move speed, `wishDir` intent, `fly` toggle |
| `SelfIntegrating` | tag: excluded from `physics_step` (projectiles, `rigid_body_step` bodies) |
| `NoClip` | tag: integrate + wrap, no gravity, no jump, no sweep (debug) |
| `Renderable` | base RGB colour for `PropPass` / `collect_body_instances`; sim never reads it |
| `RigidBody` | 60 B (`static_assert`): `quat q`, angular velocity `w`, `invInertia`, `restitution`, `friction`, `sleepTicks`, `sleeping` — integrated by `rigid_body_step` |
| `ContactForm` | sphere cluster (`kMaxContactSpheres = 14` of `Sphere` offset + radius) for rigid-body world collision |
| `CarriedBy` | parent `carrier` entity + local `offset` + `hand` (`uint8_t`, `-1` unbound, `0`/`1` left/right) |
| `JointLink` | parent entity + local `anchor` + `halfExtents` + `qLocal` (`attach_joint`, `attachment_reaper_step`) |
| `BodyPart` | single part entry (`halfExtents`, `localOffset`, `qLocal`, `color`, `shape`) |
| `BodyParts` | up to `kMaxBodyParts = 8` `BodyPart` entries (e.g. 7-part humanoid body) expanded by `collect_body_instances` |
| `StaticPropTag` / `DynamicBodyTag` / `PropMeshTag` | `PropPass` / `collect_body_instances` render-path tags |

*(Historical note: `AngularVelocity` and `Rotation` were removed in 2026-08-21 and
replaced by `RigidBody` + `ContactForm` + `JointLink` + `CarriedBy`, and later
`BodyPart` / `BodyParts` for multi-part body instancing.)*

## The player is not special

There is no player class. The "player" is whichever entity currently holds a
`CameraTag` + `Controller` (+ physics components). Attach them to a bird, a
bullet, or a debug free-cam and it just works. `input` writes intent onto that
entity; `camera` reads the view off it; `controller` and `physics` move it.

## System conventions

- Free functions, `*_step(Registry&, …, float dt)`, over EnTT views
  (`reg.view<A, B>()`). No hidden state.
- **Per-tick sim order (`src/app/main.cpp`, `kSimHz = 125`):**
  1. `input.apply` (when active controller exists)
  2. AI, status & controller: `ai_panic_publish_step` → `perceive_step` →
     `ai_step` → `ai_equip_step` → `controller_step` → `samosbor_step` →
     `status_step` → `ai_patrol_step` → `serve_step` → `place_errand_step` →
     `wander_step` → `faction_feud_step` → `guide_step` → `look_step` →
     `door_crowd_step`
  3. Physics, bodies & impacts: `slow_step` → `physics_step` → `gait_step` →
     `rigid_body_step` → `attachment_reaper_step` → `impact_damage_step`
  4. Combat, actions, charges & world mutations: `ranged_step` →
     `hand_switch_step` → `player_throw_step` → `player_melee_step` →
     `mob_attack_step` → `projectile_step` → `charge_step` (on carve settle:
     `anchor_validate_step` → `antourage_carve_step` → `patch_emitter_field`)
  5. Economy/deaths/macrosim: `encumbrance_step` → `needs_step` →
     `loot_dead_mobs` → `finalize_deaths` → `macroSim.step` (every
     `kMacroPeriodTicks = 250`)
- **Once per render frame (`src/app/main.cpp`):** `body_parts_step` (builds
  7-part `BodyParts` poses via `form_gait_pose` / `form_rest_pose` /
  `form_part_joint`) → `compute_camera` → GPU passes (`VoxelMirror::flush`,
  `GpuMediumPass::record_substeps`, `VerletPass::record_sim`, `GpuLightGrid`,
  `GpuCullPass`, `RaymarchPass::record_light`/`record`, `PropPass::record`
  `Dynamic` + `Static`, `VerletPass` draws). Cellular fluid (`fluid_step` on CPU)
  is retired in favour of `GpuMediumPass`.
- Spawn via factory functions; never construct entities ad-hoc across the
  codebase.
- Data-less tags use `view<Tag>`.

## Connections

Components consumed by core systems in [physics.md](physics.md),
[controller.md](controller.md), [camera.md](camera.md), and rendered via
[render.md](render.md). Game systems ([monsters.md](monsters.md),
[npcs.md](npcs.md), [props.md](props.md)) layer their components alongside.
