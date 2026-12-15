# Camera — its own entity on an anchor

The camera is **not a component of a body**: it is a separate entity with
`Camera{fovY}` + `Transform` and, usually, an `Anchor` (Б25 Я2, 2026-12-15;
`CameraTag` is gone). Bodies do not know whether a camera hangs on them.

- **Code:** [src/sim/camera.h](src/sim/camera.h) /
  [camera.cpp](src/sim/camera.cpp); the anchor pass — [src/sim/anchor.h](src/sim/anchor.h)
- **Test:** `tests/world_test.cpp` (`test_camera_component_is_movable`)
- **Plan:** `markoaudit/plans/core-closure.md` Р17 (camera = view, not body) and Б25 (frame,
  anchor, driver, pose)

## Model

- `camera_entity(reg)` — the first `view<Transform, Camera>` entity (one camera today;
  choosing among several is the shell's job, Р17 п.6а — not built).
- `camera_seat(reg, to, node)` — anchor the camera to node `node` of entity `to` (node 0 —
  the carrier itself, otherwise a part of its `BodyParts`); creates the camera if there is
  none. `camera_release(reg)` — drop the anchor, the camera stays where it was (no caller
  yet: free flight is Р17 п.5).
- `anchor_step` writes the camera `Transform` from the anchored node's frame, **rotation
  included**: the view nods where a pose tilts the head.
- `compute_camera(reg, aspect)` — `eye = Transform.pos`, `forward = q·(1,0,0)`,
  `up = q·(0,0,1)`; `view = lookAt(eye, eye + forward, up)`; `proj = perspective(fovY,
  aspect, 0.05f, kWorldExtent)` with **Y flipped** for Vulkan's +Y-down clip space.
  `valid = false` when no camera entity exists.
- The shell (`src/app/main.cpp`) seats the camera every frame on the head node
  (`body_sense_node`) of the body with the input pult `Controller`; after death the
  anchor moves to the corpse's head segment (`spawn_form_segments`: «узел стал телом»).
- The render does not draw the node the camera sits on (`collect_body_instances` reads the
  camera's `Anchor`): own body, hands and held things are drawn like anyone else's.
- The camera holds no orientation of its own input: the pult `Controller{yaw, pitch}` is
  turned into the body's `Look` by `look_step` with the shared `camera_forward`; the head
  follows `Look`, the camera follows the head.
- `compute_stereo_camera(reg, eyeAspect, ipd)` — parallel-axis left/right eyes from the same
  camera frame (`kDefaultIpd = 0.064f`, range `[kMinIpd, kMaxIpd]`); wired via `--vr`/`--sbs`
  or the settings toggle. The owner declared VR/stereo LEGACY on 2026-12-01: do not fix or
  extend it; if it gets in the way, delete it.
- Angle helpers `camera_forward` / `camera_angles` / `camera_right` / `camera_basis` work in
  a `GravityFrame` and are shared with the pult, `look_step` and placement code.

## Clip-space note

**Resolved — do not "fix" this again.** `mat4_perspective` in
[core/math.h](src/core/math.h) emits **Vulkan `[0, 1]` depth**:
`m[10] = zf / (zn - zf)`, `m[14] = (zn * zf) / (zn - zf)`, so the near plane maps
to `z_ndc = 0` and the far plane to `1.0` — matching a depth buffer cleared to
`1.0` with `VK_COMPARE_OP_LESS`. The caller flips Y once (`proj.m[5] = -proj.m[5]`)
for Vulkan's +Y-down clip space, so world +Z renders up.

This paragraph used to say the projection "currently emits GL-style `[-1, 1]`
depth" and asked the next reader to convert it. That was stale, and the ask was
the dangerous half: converting an already-correct matrix inverts the depth test.

## Connections

Reads `Camera`/`Anchor`/`Transform` ([ecs.md](ecs.md)); shares the angle basis with
[controller.md](controller.md); output feeds the [renderer](render.md) each frame.
