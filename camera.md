# Camera — view derived from the ECS

The camera is **not a singleton object**; it is read off whichever entity holds
a `CameraTag` each frame. Move the tag to another entity and the view follows.

- **Code:** [src/sim/camera.h](src/sim/camera.h) /
  [camera.cpp](src/sim/camera.cpp)
- **Test:** `tests/world_test.cpp` (`test_camera_component_is_movable`)
- **Architecture:** [ARCHITECTURE.md](ARCHITECTURE.md) §L2

## Model

`compute_camera(reg, aspect, up = {0, 0, 1})` finds the first
`view<Transform, CameraTag>` entity and returns `CameraMatrices { view, proj,
eye, forward, valid }`:

- `eye = Transform::pos + CameraTag::eyeOffset`. For an embodied character the
  `eyeOffset.z` is derived from the record's `height_mm` at embodiment
  (`body_eye_height` in [src/game/embody.cpp](src/game/embody.cpp), [npcs.md](npcs.md)),
  so the view sits at that body's stature — switching into a shorter or taller
  character (or respawning into a new body) immediately looks from the new eye
  height.
- `forward` = the anchored body's gaze `Look.dir` ([src/ecs/components.h](src/ecs/components.h)).
  The camera holds no orientation of its own (Р17, 2026-12-11): the input pult
  `Controller{yaw, pitch}` is turned into `Look` by `look_step` with the shared
  `camera_forward`, so mouselook, movement, gaze and rendering agree; a body
  without `Look` is viewed along the frame's forward.
- `view = lookAt(eye, eye + forward, up)`; `proj = perspective(fovY, aspect,
  0.05f, kWorldExtent)` with **Y flipped** (`proj.m[5] = -proj.m[5]`) for
  Vulkan's +Y-down clip space.
- `valid = false` when no camera entity exists (renderer falls back gracefully).

Additional entry points in [src/sim/camera.h](src/sim/camera.h):
- `camera_eyes(reg, out, cap)` — collects up to `cap` `Transform::pos +
  CameraTag::eyeOffset` eye positions without requiring swapchain `aspect`;
  consumed by [src/sim/presence.h](src/sim/presence.h) to centre the presence
  bubble on the sim side (multi-centre ready up to `kMaxPresenceCenters = 8`).
- `compute_stereo_camera(reg, eyeAspect, ipd = kDefaultIpd, up)` — parallel-axis
  left/right eye matrices (`kDefaultIpd = 0.064f`, clamped design range
  `[kMinIpd = 0.050f, kMaxIpd = 0.078f]`); wired: `--vr`/`--sbs` or the
  settings-menu toggle switch it on, and the frame renders side-by-side
  (`renderer.stereo3d`, src/app/main.cpp). The owner declared VR/stereo
  LEGACY on 2026-12-01: do not fix or extend it; if it gets in the way, delete it.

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

Reads `CameraTag`/`Transform` ([ecs.md](ecs.md)); shares the forward basis with
[controller.md](controller.md); output feeds the [renderer](render.md) each
frame.
