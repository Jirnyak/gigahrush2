# Rendering — Vulkan backend & raymarched world

> **Актуализировано по коду (HEAD `799597b5`):** единая система мешей S28.8
> (`PropPass` со статическим и динамическим наборами, `collect_body_instances`,
> `PropInstance` 64 Б с кватернионом `rot`, `BodyPass` и `shaders/body.vert`
> снесены), пул страниц `VoxelMirror` по спросу (`fit_pool_`), `MaterialTextures`
> (вместо `CubePass`) с KTX2 albedo/normal/roughness массивами через `libktx`,
> слитый GPU-верлет `VerletPass` (`verlet_sim.comp`), `GpuMediumPass`
> (`medium_sim.comp`), `GpuLightGrid` и полурезный свет `RaymarchPass::record_light`.
> Исторические замеры «717 638 инстансов» в калибровке таймера ниже относятся к
> удалённому мешеру кубов и сохранены как летопись калибровки. Правило «сим не
> зависит от рендера» в силе; уточнение CANON S16: GPU compute (`GpuMediumPass`)
> — часть мира-автомата («headless» = без окна, не без GPU).

A minimal-but-real **Vulkan** backend (MoltenVK on macOS, LunarG on Windows) that
opens an SDL3 window and **raymarches the voxel world per pixel** — a two-level
DDA over the GPU **voxel mirror** of the same sub-voxel masks physics collides
against — lit by the unified DDA light system ([ddalight.md](ddalight.md): world
lights only, no camera-carried light of any kind), with raster passes (bodies,
props, wires/cloth/shards/particles) over the honest `gl_FragDepth` it writes, an
offscreen HDR CRT post-pass, and a sharp Dear ImGui HUD on top. Rendering itself
is L3 — platform side, outside `giga_core`. The old instanced-cube mesher was
deleted 2026-08-01: there is no world mesh instance list, no remesh, and a carve
costs the renderer O(dirtied cells).

## Render is a pure shell — the load-bearing principle

Rendering is a **read-only graphical skin over the sim**, nothing more. It owns
no game state, mutates nothing, and makes no decision the simulation depends on.
The world, physics ([physics.md](history/physics.md)), macro-sim
([macrosim.md](history/macrosim.md)) and every gameplay rule run to completion **whether
or not anything is drawn** — the game is fully "playable" headless; render is
just the window we happen to look through. Consequences to preserve:

- Data flows **sim → render only** for drawing. (`GpuMediumPass` is the S16
  world-automaton compute co-processor whose `apply_readback` feeds matter back
  into the CPU grid; the raster/raymarch draw passes never write game state.)
  Fog, culling, toroidal placement, and colours are all render-local — deleting
  them changes pixels, never outcomes.
- The camera is derived from an ordinary ECS entity ([ecs.md](history/ecs.md)), not a
  render object; the renderer just consumes its matrices.
- Anything gameplay must agree on (line-of-fire, reachability, what an NPC can
  "see") lives in the sim, not in what the GPU happened to rasterize. Never read
  the framebuffer or depth buffer back to answer a gameplay question.

This is why we can lean hard on procedural/shader generation for *look* without
risk: the shader is downstream of truth, never the source of it.

- **Code:** [src/render/](src/render) — `vk_device`, `vk_swapchain`,
  `vk_renderer`, `vk_buffer`, `vk_common`, `vk_texture`, `material_textures`,
  `material_table`, `voxel_mirror`, `raymarch_pass`, `prop_pass`, `prop_mesh`,
  `body_instances`, `gpu_cull_pass`, `gpu_light_grid`, `gpu_medium_pass`,
  `verlet_pass`, `gpu_timer`, `screenshot`, `stereo_layout`, `imgui_layer`,
  `intro_ui`, `inventory_ui`, `conversation_ui`, `render_io`
- **Shaders:** [shaders/raymarch.vert](shaders/raymarch.vert),
  [shaders/raymarch.frag](shaders/raymarch.frag) (world + half-res light pass),
  [shaders/prop.vert](shaders/prop.vert), [shaders/prop.frag](shaders/prop.frag)
  (every mesh: static props & antourage and dynamic bodies — one pipeline since
  `bodies.md` step 2в, 2026-12-01), [shaders/cull.comp](shaders/cull.comp),
  [shaders/light_grid.comp](shaders/light_grid.comp),
  [shaders/medium_sim.comp](shaders/medium_sim.comp),
  [shaders/verlet_sim.comp](shaders/verlet_sim.comp),
  [shaders/wire.vert](shaders/wire.vert)/[wire.frag](shaders/wire.frag),
  [shaders/cloth.vert](shaders/cloth.vert)/[cloth.frag](shaders/cloth.frag),
  [shaders/shard.vert](shaders/shard.vert)/[shard.frag](shaders/shard.frag),
  [shaders/particle.vert](shaders/particle.vert)/[particle.frag](shaders/particle.frag),
  [shaders/post_pass.vert](shaders/post_pass.vert)/[post_pass.frag](shaders/post_pass.frag),
  [shaders/bitmask_stand.comp](shaders/bitmask_stand.comp), and shared `.glsl`
  headers (`volumetric_fog.glsl`, `shadow_march.glsl`, `surface_lib.glsl`,
  `material_surface.glsl`, `flicker.glsl`) → SPIR-V via `glslc` at build time
- **Architecture:** [SKELETON.md](history/SKELETON.md), [CANON.md](CANON.md) S28 / S33

## Modules

| Module | Responsibility |
|--------|----------------|
| `vk_device` | Instance, physical/logical device, queues, device-local VRAM budget / spill threshold, allocation helpers |
| `vk_swapchain` | Swapchain + image views, recreatable on resize, FIFO vsync |
| `vk_renderer` | Two render passes: offscreen HDR scene target (`R16G16B16A16_SFLOAT` + `D32_SFLOAT`, `begin_pass`) and swapchain CRT post-pass (`post_pass.frag` + sharp ImGui overlay on top, `begin_post_pass`), per-frame sync, acquire/submit/present, and `request_capture` |
| `vk_buffer` | Device-local and persistently-mapped host-visible buffers with `mem_tally` tracking |
| `vk_texture` | `VulkanTextureArray`: loads KTX2 UASTC+Zstd and BC7 UNORM 2D mip chains via `libktx`, transcodes to `BC7` or `ASTC_4x4` |
| `material_textures` | Owns the albedo/normal/roughness `VulkanTextureArray`s (layer = row of `kTextureSets`, the catalog `data/textures.csv`) and the shared `VkPipelineLayout` with 112-byte `CubePush` |
| `voxel_mirror` | GPU mirror of the active floor (`masks`, `types`, `pageIdx`, on-demand `pagePool` via `fit_pool_`, `classes`, `occ` 8³ brick bitmask + 16³ summary, `stainIdx`, `stainPool`), incremental `flush()`, elevator-entry chunked upload (`upload_entry_begin`/`step`), `shadow_set()` for raster shadows, `--mirror-verify` |
| `gpu_light_grid` | World-toroidal 64³ light grid (4 m cells, 256 B / 63 slots), `kRootLights = 131072` light buffer, `bakedGrid` visibility mirror, 16³ `dynBuckets` (`light_grid.comp`) |
| `gpu_medium_pass` | CANON S16 cellular-automaton compute pass (`medium_sim.comp`) over `VoxelMirror::pagePool` with CPU live-cell wake/sleep and fenced readback (`kRbRegions = kMaxFramesInFlight + 1`) |
| `raymarch_pass` | Half-res lighting half-pass (`record_light`, `-DGIGA_LIGHT_HALF`) + fullscreen two-level DDA world pass (`raymarch.frag`, `-DGIGA_LIGHT_SAMPLED`, 8³ brick skip, media/glass Beer absorption) writing honest `gl_FragDepth` |
| `prop_mesh` | Procedural flat-shaded mesh catalog (`PropShape`: `Box`, `CylinderX`, `CylinderY`, `CylinderZ`, `Sphere`) and 64 B `PropInstance` (with `quat rot`, `vec3 scale`, `matId`, `flags`, `lightSlot`, `look`) |
| `prop_pass` | Unified mesh pass (`bodies.md` S28.8; `BodyPass` and `body.vert` removed 2026-11-30): one shared instance buffer with two `MeshSet`s — `Static` (props + antourage, `kRootPropInstances = 2^17`, `prop.vert` + `prop.frag`) and `Dynamic` (bodies, `kMaxBodies = std::bit_ceil((4096 + 7168) * 7) = 2^17`), one pipeline (`prop.vert` + `prop.frag`) for both since step 2в, `kMeshRangeCount = 2 × kMeshCount` indirect ranges (mesh catalog `src/ecs/mesh_catalog.h` from `tools/gen_mesh_pack.py`: 5 procedural shapes + model parts, 21 on 2026-12-01) |
| `body_atlas` | Body look atlas (И5в+г, `bodies.md`): `data/textures/body_atlas.ktx2` written by `tools/gen_mesh_pack.py` — outfit and hair layers of one RGBA8 array (mask of palette slots in A), NEAREST, set 3 of the mesh pipeline; `prop.frag` recolours a part when its instance `look` names a layer (palette from the record seed, faction and age — `shaders/look_palette.glsl`) |
| `body_instances` | `collect_body_instances`: per-frame collector filling `PropPass`'s `Dynamic` set from `Transform + AABB + Renderable` (skips `CameraTag` and `StaticPropTag`, expands `BodyParts` with one toroidal shift per body, rotates `RigidBody`, uses `Sphere` when no `ContactForm`) |
| `gpu_cull_pass` | `cull.comp`: GPU frustum (6 planes over rotated per-instance bounds) + fog-radius + toroidal wrap culling across all `kMeshRangeCount` ranges into `VkDrawIndexedIndirectCommand` buffers |
| `verlet_pass` | Unified GPU Verlet pass (`verlet_sim.comp`) replacing old `wire_pass`/`cloth_pass`/`particle_pass`: single SoA point pool (`kRootAntouragePoints = 2^20`, `kRootParticles = 32768`, `kRootShards = 1024`), collides against `VoxelMirror` `masks`/`types`, lit by `GpuLightGrid` set 1; draws `wire`, `cloth`, `shard`, and alpha-blended `particle` pipelines |
| `imgui_layer` + UI | Dear ImGui SDL3 + Vulkan overlay (`intro_ui`, `inventory_ui`, `conversation_ui`), rendered in `postRenderPass` outside CRT distortion |
| `screenshot` | `--shot` swapchain readback to uncompressed PNG (`request_capture` before present) |
| `gpu_timer` | `VK_QUERY_TYPE_TIMESTAMP` brackets (`GpuPass`: `LightGrid`, `VoxelFlush`, `Cull`, `SimPhysics`, `World`, `Bodies`, `Props`, `DrawPhysics`, `Hud`, `Light`, `Raster`) |

Frame lifecycle is double-buffered (`kMaxFramesInFlight = 2`) with
out-of-date/resize handling driving swapchain recreation.

## The raymarched world

Each frame `VoxelMirror::flush()` uploads this frame's dirty cells (64 B masks +
2 B type + 4 B page index + 1 B class + 1 KiB material page when mixed, plus
stain index/page when present, run-merged copies through a 12 MiB `kStagingBytes`
window, updating `occ_` 8³ brick bits; `mark_page_idx_dirty` carries lightweight
4 B/cell Move-I frontier updates). On floor/elevator entry `upload_all()` or
chunked `upload_entry_begin()` / `upload_entry_step()` (`kBulkStagingBytes = 64 MiB`)
sizes `pagePool` on demand via `fit_pool_` (nearest power of two above demand,
capped by `kPageCap = kMacroCells`, `maxStorageBufferRange / kPageBytes`, and the
device-local `spill_threshold`).

Then `RaymarchPass` runs two stages from one source ([shaders/raymarch.frag](shaders/raymarch.frag)):
1. **`record_light`** (`-DGIGA_LIGHT_HALF`): half-resolution primary DDA + full
   `surface_light` shadow marches for the tail of the cell's light list (`k >= kFullResLights`,
   `kFullResLights = 4`), writing diffuse + ray hit distance `t` and specular.
2. **`record`** (`-DGIGA_LIGHT_SAMPLED`): fullscreen triangle primary two-level
   DDA — 8³ brick occupancy (`uOcc`) skips empty regions, 1-byte `uClass` skips
   empty cells and hits uniform full cells at entry without reading masks,
   boundary cells walk their 8³ bits, and class-3 cells evaluate medium matter
   (liquid/gas Beer absorption; since 2026-12-01 media also glow by their own
   `kMatEmissive` column — `gMediaGlow` in `raymarch.frag`) and glass
   (`kAbsorbGlass`). The top-4 dominant
   lights run full-res per pixel; the tail is sampled bilaterally (`sample_half_light`)
   with a depth gate on `t`. Hit material comes from `sub_material` page when
   mixed, else uniform `CellType`, modulated by per-atom `sub_stain` and
   sub-voxel `voxel_ao`. Fog caps the ray at `kWorldExtent/2` (64 cells), and
   `gl_FragDepth` is written from `pc.viewProj` so raster passes occlude cleanly.

**There is no per-frame relationship between world mutation and render cost**:
the old `invalidate()`-and-rescan cycle (28–205 ms per geometry change) is gone.

## Toroidal (minimal-image) placement

The world wraps ([physics.md](history/physics.md) wraps entity positions), so rendering
must wrap too or the far side of the torus shows through as background
clear-colour right where the player is about to walk. The **marcher gets this by
construction**: rays walk camera-relative distance and wrap only the cell INDEX
(power-of-two AND), so every hit is automatically the nearest toroidal image.
The raster passes (`PropPass` static + dynamic sets, `VerletPass`) keep the
explicit `nearest_image` shift in their vertex shaders (`prop.vert`, `cull.comp`,
period `kWorldExtent`). For multi-part bodies (`BodyParts`), `collect_body_instances`
shifts the body's `Transform::pos` once to its nearest toroidal image and shifts
all parts by the same offset so a body straddling a wrap seam never tears across
the torus.

**Golden rule: always draw the world *around the camera*.** Never draw it at
fixed absolute coordinates. Every present/future pass must place geometry via
the same minimal-image rule so the camera sits at the centre of a full,
seamless shell.

## Material surfaces — KTX2 texture arrays + procedural fallback

World surfaces combine **photographic KTX2 PBR packs** (`MaterialTextures` +
`VulkanTextureArray` via `libktx` in `CMakeLists.txt`) with a **procedural
per-material surface generator** (`shaders/material_surface.glsl` +
`shaders/surface_lib.glsl`, generated from `data/materials.csv` by
`tools/gen_material_table.py`).

- **One law of a surface (`shaders/material_look.glsl`, `material_look()`):** the
  world pass and the mesh pass call the same function — mean albedo of the row
  (`kMatAlbedo`, display-referred, linearised once) × detail of mean 1, plus the
  normal and the roughness (`roughness` column ± grain). A material is equally
  bright with or without its photograph.
- **Photographs are detail (`data/textures.csv`):** catalog row k = array layer k
  of `uAlbedo`/`uNormal`/`uRoughness` (`kTextureSets` in
  [src/render/material_table.h](src/render/material_table.h)); a row is three
  maps (2048×2048×12, albedo UASTC+Zstd -> BC7_SRGB or ASTC_4x4_SRGB, normal and
  roughness BC7_UNORM). A material row names its set by `texture_id` (`kMatTex`);
  the photo is divided by its measured linear mean (`kTexMeanLin`) and tiled by
  `tile_scale` (`kTexTile`). The catalog loads whole or not at all; without it the
  world renders the procedural detail at the same mean brightness. Only the world
  pass binds the arrays today (`raymarch_tex.frag`, `set 2`); no prop uses a
  photographed material yet.
- **Procedural detail:** nine families — `generic`, `plaster`, `plank`, `tile`,
  `ribbed`, `tread`, `rust`, `rubble`, `smooth` — `surface()` for colour and
  `surface_height()` for relief over triplanar world UVs (continuous across 2 m
  cell seams), driven by measured `cv` and authored `pitch` / `chroma_sigma` /
  `bump_scale` in `data/materials.csv`; the `kFam*` constants are generated.
- **Bodies & planned PS1 model pipeline:** Today `collect_body_instances` leaves
  `matId = 0` (`air`) on dynamic body instances, shaded via `prop.vert` +
  `prop.frag` like every mesh (material 0: surface ≡ 1, no bump, no emissive). Offline Blender PS1 `.glb`
  parts, outfits/hair atlases, palette masks, and face stamps are already
  committed under `assets/models/` (`looks.csv`, `faces/face_stamps.csv`,
  `src/build_models.py`); wiring them into `PropPass` (unified ACES look step
  2в, runtime glTF/atlas/stamp loader step 3 = И5, and item-as-prop meshes П1–П2)
  is planned in [markoaudit/plans/bodies.md](markoaudit/plans/bodies.md) and
  [markoaudit/plans/items-as-props.md](markoaudit/plans/items-as-props.md).

## Shading model — world lights only, no sun, no headlamp

The floors are **windowless interiors**. There is no sun (`S15`: directional
`fill` and `sunDir` were removed 2026-08-25) and no camera headlamp (`S5`:
removed 2026-08-20). Lighting comes solely from `GpuLightGrid` (`set 1`) plus a
low hemispheric `hemi_ambient(n, pc.fog.w)`:

| Term | What it is | Knob in `CubePush` |
|------|------------|--------------------|
| ~~headlamp~~ | **УБИТ 2026-08-20** ([CANON.md] S5) | `camPos.w` dead (0), `fog.z` is `march_measure_mode()` (0 in play) |
| ~~fill~~ | **УБИТ 2026-08-25** ([CANON.md] S15) | `sunDir` removed; `CubePush` is 112 B (`viewProj`, `camPos`, `fog`, `torus`) |
| **ambient** | low hemispheric term (`hemi_ambient`) | `fog.w` scale |
| **AO / samosbor / time** | direct-light AO share, samosbor pulse, sim/render time | `torus.y`, `torus.z`, `torus.w` (in `raymarch.frag` `MarchUbo::timeParams` carries `timeSec`/`samosborPulse`) |

Values live as `constexpr` in [main.cpp](src/app/main.cpp). Keeping `CubePush`
at **112 bytes** stays under Vulkan's guaranteed 128-byte push-constant floor.

Lighting is computed in **linear** space and encoded to sRGB at the end of the
scene shader (`raymarch.frag` and `prop.frag` apply the one ACES filmic tone map
`aces_filmic@shaders/surface_lib.glsl` + sRGB encode — step 2в of `bodies.md`,
2026-12-01; before it bodies used `cube.frag` and props encoded sRGB with IGN
dither and no tone map). The scene pass renders into an offscreen
`VK_FORMAT_R16G16B16A16_SFLOAT` HDR target; `VulkanRenderer::begin_post_pass()`
then runs `post_pass.frag` (CRT curvature, scanlines, chromatic aberration,
vignette, phosphor wash — disabled in `--no-crt` or `stereo3d`) into the
`VK_FORMAT_B8G8R8A8_UNORM` (`VK_COLOR_SPACE_SRGB_NONLINEAR_KHR`) swapchain, and
ImGui draws sharp on top.

## Distance fog — fades to black

Depth fog is a **render-only** effect (no sim state). Fragment colour is
`lit · (1 − fog)` where `fog` ramps `0→1` (`smoothstep`) between `fog.x`
and `fog.y` (world-space distance from the camera) — `eye_encode` in
`volumetric_fog.glsl`, the only distance law. There is no constant-density air
haze: attenuation and scattering in a volume come only from the medium (matter)
of the cell. Distance is derived **per-fragment** from `vWorldPos`. Current
tuning (in [app_render_frame.cpp](src/app/app_render_frame.cpp)):

| Knob | Value | Why |
|------|-------|-----|
| fog start | `0.25 · kWorldExtent` (64 m = 32 cells, `kFogStartFrac` in [types.h](src/world/types.h)) | detail stays crisp up close |
| fog end / render radius | `0.50 · kWorldExtent` (128 m = **64 cells**) | full black exactly at the minimal-image radius |
| clear colour | black `(0,0,0)` | fogged geometry blends into the void with no visible horizon |
| far plane | `kWorldExtent` ([camera.cpp](src/sim/camera.cpp)) | just covers the ±half window diagonal; tighter = better depth precision |

Keep `fog end ≤ kWorldExtent/2` and the clear colour black so the toroidal wrap
seam stays buried in full-black fog.

## Depth clip range — resolved

`mat4_perspective` ([core/math.h](src/core/math.h)) emits Vulkan-style `[0, 1]`
depth (`m[10] = zf/(zn-zf)`, `m[14] = zn·zf/(zn-zf)`), matching a depth buffer
cleared to `1.0` and compared `LESS`. The camera flips Y for Vulkan's +Y-down
clip space ([camera.md](camera.md)). Nothing to do here; this section exists so
nobody "fixes" it twice.

## Measuring the renderer — per-pass GPU time

**The frame-time counter cannot cost a render change, and must never be used to
try.** The swapchain presents FIFO ([vk_swapchain.cpp](src/render/vk_swapchain.cpp)),
so `x.x FPS (16.6 ms)` is the vsync period whenever the machine keeps up: it is a
*cap*, blind to everything happening below it.

[gpu_timer.h](src/render/gpu_timer.h) brackets each pass with
`VK_QUERY_TYPE_TIMESTAMP` queries (`GpuPass`: `LightGrid`, `VoxelFlush`, `Cull`,
`SimPhysics`, `World`, `Bodies`, `Props`, `DrawPhysics`, `Hud`, `Light`, `Raster`).
On tiled GPUs (Apple/MoltenVK) per-draw brackets inside the render pass (`World`,
`Bodies`, `Props`, `DrawPhysics`) execute together on `vkCmdEndRenderPass` and
are measured honestly by the whole-pass brackets `Light` and `Raster` (with
`GIGA_SKIP` toggles enforced at compile time by `static_assert` in `gpu_timer.h`).

| Decision | What it is | Why |
|---|---|---|
| readback latency | `kMaxFramesInFlight` frames (2) | `acquire_frame` already waits on this slot's fence to recycle its command buffer, so results are complete *and* the read is free |
| stage | `BOTTOM_OF_PIPE` on both marks | completion-to-completion span rather than command-fetch time |
| tick → ms | `limits.timestampPeriod` | ns per tick (varies across NVIDIA/AMD/Intel) |
| counter width | queue family `timestampValidBits`, masked | differences taken modulo 2^bits |
| unsupported | `validBits == 0` → `supported() == false`, HUD reads `n/a` | instrumentation never fails a boot |
| smoothing | **median of 31 frames** (~0.5 s) + window peak | rejects one-sided preemption spikes while `pass_ms_max` catches intermittent hitches |

> **Historical calibration note (pre-raymarch mesher, 2026-08-01):** When
> `gpu_timer` was originally calibrated on an RTX 3060 Laptop (1280×720, floor 0,
> 717,638 meshed world instances, 428 bodies via the old `body_pass`), adding
> +55 / +200 `vnoise` iterations moved `world` 6.77–6.93 → 7.76–7.78 → 10.40–10.52 ms
> and `bodies` 0.001 → 0.10 → 0.24 ms while wall-clock `frame time` stayed pinned
> at 16.78–16.80 ms vsync. Keep comparing Release-to-Release via `gpu_timer` and
> `GIGA_SKIP` deltas, treating deltas under ~0.2 ms as unproven.

## Security / platform note

The window/renderer is local only; there is no network surface. SDL3 is
window + input + timing only — **never** the graphics API.

## Connections

Consumes `CameraMatrices` from [camera.md](camera.md) and reads the grid
([voxels.md](voxels.md)) + sub-material/stain fields ([fields.md](history/fields.md)).
Driven by the app loop (`python3 tools/code_map.py app`). Draws the ECS props of
[props.md](history/props.md), the living/ragdoll bodies of [ecs.md](history/ecs.md), and the
baked dressing of [antourage.md](antourage.md) — draw passes hand over pure
data and mutate no sim state. (`GpuMediumPass` executes S16 medium simulation on
the GPU and feeds settled/moving pages back to `World` via fenced readback.)
