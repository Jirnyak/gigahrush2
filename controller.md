# Controller — intent to velocity

Turns input intent (`Controller::wishDir`, expressed in the camera's local
frame) into world-space velocity. The same system steers whichever entity holds
`CameraTag` **and** `Controller` — the player today, a possessed resident
tomorrow, or a debug free-cam. It is camera-holder-only BY CONSTRUCTION
(`view<Transform, Velocity, Controller, CameraTag>`): an NPC handed a
`Controller` alone is silently skipped, and steered crowd locomotion is written
exclusively by `guide_step` ([src/game/guide.h](src/game/guide.h)), which skips
`Decider::Human` / `Decider::None` for exactly this reason.

- **Code:** [src/sim/controller.h](src/sim/controller.h) /
  [controller.cpp](src/sim/controller.cpp),
  [src/game/player_command.cpp](src/game/player_command.cpp)
- **Architecture:** карта кода `python3 tools/code_map.py` (архив прозы — [history/SKELETON.md](history/SKELETON.md))

## Model

`controller_step(reg, dt, gravity)` iterates `view<Transform, Velocity,
Controller, CameraTag>`:

- Resolves the quantized `GravityFrame` (`tanA`, `tanB`, `upSign`, `axis`) via
  `regime_frame` from `gravity` (`Custom` via `regime_from_vector`; `Zero` or
  `nullptr` defaults to the Z-up frame).
- `wishDir` components: x = forward, y = right, z = up (each in [-1, 1]),
  normalized when length exceeds `kWishMinLen` (`1e-4f`) so diagonals aren't
  faster, and scaled by `Controller::moveSpeed`.
- **Walk** (`fly == false`): replaces the velocity component perpendicular to
  `up` while preserving `up * dot(vel.v, up)` (falling and jumping belong to
  [physics.md](physics.md)). Also writes `Climb::drive = length(desired)` so the
  camera holder climbs steps, ladders, and walls by the exact same S30
  move-against-weight law as any NPC.
- **Fly** (`fly == true`): `fwd = camera_forward(cam.yaw, cam.pitch)` and full
  6DoF across all three axes (`vel.v = desired`); gravity is ignored by leaving
  `GravityAffected` off the entity.

## Gait & `Button::Run` (CANON S7 / S30)

`Controller::moveSpeed` defaults to `0.0f` in core ([src/ecs/components.h](src/ecs/components.h))
— there is no hardcoded player speed (such as the old `6.0` or `7.0`).
`apply_player_command` ([src/game/player_command.cpp](src/game/player_command.cpp))
populates `wishDir` and sets `Controller::run` from `Button::Run` (Shift;
walking is the default). Each sim tick, the app/game layer computes
`Controller::moveSpeed` through the same gait law as NPCs (`guide_step`):

```cpp
const float gait = game::gait_speed(
    ctl->run ? game::kRunSpeedMps : game::kWalkSpeedMps,
    climb ? climb->run : 1.0f);
ctl->moveSpeed = gait * statusMult * (climb ? climb->pace : 1.0f);
```

where `kWalkSpeedMps = 1.35f`, `kRunSpeedMps = 6.0f`, `Climb::run` is the
thirst-scaled sprint share, and `Climb::pace` is `body_pace` (needs ×
encumbrance × agility).

`wishDir` is populated every frame by the input layer ([README.md](README.md)
controls). Yaw convention matches [camera.md](camera.md) so movement and view
agree on "forward".

## Connections

Downstream of [input](README.md), upstream of [physics.md](physics.md). Shares
the yaw/forward convention with [camera.md](camera.md).
