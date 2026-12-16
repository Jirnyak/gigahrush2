# NEON-39 — Visual Atmosphere, Light Priority, Shader Craft & Vulkan Render Stability Audit

**Scope:** Exclusive `shell`-only lighting bridge, visual shaders, Vulkan render passes, and debug telemetry (`tools/core_boundary.txt` 100% clean; 0 `core`, 0 `*.comp`, 0 codegen shader edits).  
**Hardware Parity Target:** NVIDIA RTX 3060 Laptop + Apple M2 Pro (TBDR) — zero extra texture fetches, zero extra loop iterations, net reduction in `OpFDiv` in hot march/lighting paths.

---

## 1. Executive Summary of Root Causes Fixed

| # | Defect (Observed / Audited) | Root Cause `[file:line]` | Fix Applied |
|---|---|---|---|
| **1** | **Flashlight / muzzle flash eviction & top-4/top-8 light popping**; `[light-grid] dyn bucket capped` dropped **646** insertions on `#-2 Реактор` and **61** on `#16 clinic_lab` (live RTX 3060 telemetry from NEON-32) | 1. `app_light_bridge.cpp:199-282` submitted `lampTable.hands` (player flashlight) **dead last** after projectiles, dynamic props, and all mobile emitters; in `light_grid.comp:66-68`, `dSq == 0` ties break by lower `id`, so the flashlight lost every tie in the player's cell.<br>2. `gpu_light_grid.cpp:719-730` scored dynamic buckets with `(dSq / r2) / max(w, 0.05f)` — every light inside a `16 m` bucket has `dSq == 0.0f` -> `score == 0.0f`, so 15 dim `0.2` embers blocked `2.8` muzzle flashes and `3.1` flashlights (`0.0 < 0.0` is false).<br>3. `collect_mobile_emitter_lights` clusters on a `4 m` grid (`64` clusters per `16 m` bucket) -> reactor/clinic acid lakes flooded buckets. | 1. **Tiered priority + 12% top-8 hysteresis** in `app_light_bridge.{h,cpp}` (zero per-frame heap allocs): Tier 0 directional hand spotlights -> Tier 1 omni hand lamps & projectiles -> Tier 2 dynamic `PropLight` -> Tier 3 mobile emitters, with deterministic key tie-breaks (`safeNoFlicker` preserved 100%).<br>2. **Allocation-free `8 m` super-cell coalescer** in `app_light_bridge.cpp` when `mobileLightsScratch_.size() > 12`: folds same-color glowing pools (`<= 8` clusters per `16 m` bucket instead of `64`, preserving `dynGeomChanged == false` dispatch skipping).<br>3. **Non-zero interior bucket score + spotlight priority** in `gpu_light_grid.cpp:729`: `((dSq / r2) + 0.04f) / max(w, 0.05f)` with `×0.25f` for spotlights (`dirCone.w > -1.5f`). |
| **2** | **Blown-out white `scientists` lab coats & NPC faces in flashlight beam at `< 2 m`** (NEON-32 live RTX 3060 critique) | At `d = 1.0 m`, `flashlight` (`intensity=3.1`, `radius=24 m`) delivered `2.85` direct + `1.22` bounce front-leak (`mix(..., 0.35)` in `volumetric_fog.glsl:209-210`) + unclamped skin SSS (`prop.frag:204`), pushing white lab coat (`albedo 0.85`) to `3.75` linear (`250/255` clipped flat white). | 1. Physical near-field spotlight roll-off (`mix(0.58, 1.0, smoothstep(0.35, 2.4, d))`) in `volumetric_fog.glsl` `surface_light` — **100% identical at `d >= 2.4 m`**, smooth anti-glare at `< 2.4 m`.<br>2. Reduced spotlight bounce front-leak from `0.35` to `0.20` in `volumetric_fog.glsl` `bounce_light`.<br>3. Clamped skin SSS driver `min(directDiffuse, vec3(1.2))` in `prop.frag`. |
| **3** | **Visible checkerboard/grid dithering in flashlight volumetric beam** (NEON-32 live RTX 3060 critique) | `volumetric_inscatter` (`volumetric_fog.glsl:342-371`) used `kScatterSteps = 5` linear steps over up to `48 m` (`stepSize = 4.8–9.6 m`) with raw `ign_jitter` and no near-lens attenuation, causing violent adjacent-pixel brightness swings at `i = 0`. | Replaced linear stepping with **unbiased quadratic importance sampling** (`u = (i + jitter) / 5`, `sampleDist = d * u * u`, exact Jacobian `stepWeight = 2 * u * d / 5`) + smooth near-lens ramp `smoothstep(0.20, 1.6, sampleDist)` and refined `coneScale` (`0.062 -> 0.048`). Same 5 iterations, 3–5× finer near-camera sampling, zero extra texture fetches. |
| **4** | **Black cutouts on static atlas props (Soviet signs, furniture, crates, lockers, terminals) & distant NPCs (`> 24 m`)** | 1. `prop.frag:205` guarded dark-corner silhouette separation with `if (pc.fog.z > 0.5 \|\| !hasAtlas)`, **excluding every static atlas-textured prop**, while `raymarch.frag:898` always applied grazing rim to voxel walls behind them.<br>2. `nearFade = 1.0 - smoothstep(10.0, 24.0, d)` dropped to `0.0` at `24 m`.<br>3. `raymarch.frag:898` rim ignored `fog_biome_tint(pc.fog.w)` and `kSkipRmLit`. | 1. Unified dark-corner grazing separation in `prop.frag` for **all** static atlas props, procedural props, and dynamic bodies (`rimK = 0.11` dynamic / `0.065` static, scaled by `ao` and `fog_biome_tint`, `distFade = mix(1.0, 0.35, smoothstep(12.0, 36.0, d))`), preserving `gamma 2.2` and `slot = 0` calibration 100%.<br>2. Biome-tinted and `kSkipRmLit`-gated voxel wall rim in `raymarch.frag` so walls, props, and NPCs share one unified ambient air response. |
| **5** | **8-bit color banding & crushed concrete shadow micro-contrast (`15–60/255`) in dark corridors** | 1. `post_pass.frag:229-240` disabled all dithering whenever `crtOn == false`, `shotClean == true`, `safeNoFlicker == true`, or `userGrain == 0`, quantizing smooth dark corridor gradients straight to 8-bit `B8G8R8A8_UNORM`.<br>2. `filmic_scurve` (`v*(v+0.026)/(v+0.040)*1.12`) had toe slope `0.728` at `v -> 0`, crushing `27%` of linear shadow detail. | 1. Added **static triangular-PDF IGN 8-bit dither** (`(d0 - d1) / 255.0`, masked off pure-black `0.0` borders) in `post_pass.frag` — 0 temporal flicker (`safeNoFlicker` & `--shot` safe), 0 extra texture fetches.<br>2. Tuned `filmic_scurve` toe to `v * (v + 0.032) / (v + 0.040) * 1.10` (toe slope `0.880`, identical midtones and highlight roll-off). |
| **6** | **Hot-loop shader `OpFDiv` & redundant work** | 1. `raymarch.frag:377,540` and `shadow_march.glsl:189,253` performed 3-component float division `/ tDelta` inside every empty-brick skip.<br>2. `volumetric_fog.glsl:147-153` ran `inversesqrt`, normalize, and `d / radius` before rejecting back-facing lights (`dot(N, L) <= 0`).<br>3. `eye_transmit` evaluated `ign_jitter(fragCoord)` twice per pixel. | 1. Replaced `/ tDelta` with `* (abs(rd) * kInvCell)` / `* (abs(rd) * kSmInvCell)` (uses live `rd` register, 0 extra persistent regs).<br>2. Early-out on `lt.colorIntensity.w <= 0.0` and `dot(N, toL) <= 0.0` before `inversesqrt`, reusing `ndotl = min(ndotlRaw * invD, 1.0)`.<br>3. Computed `ign_jitter` once in `eye_transmit` via `march_volumetric_fog_jittered`. |
| **7** | **Vulkan stability, VRAM governor race, and incomplete debug telemetry** | 1. `prop_pass.cpp:549-566` left `indirectCmdBase_` uninitialized after `vkMapMemory`, and `upload_instances()` read `indirectCmdMapped_` even when `useGpuCulling_ == false`.<br>2. `material_textures.cpp:1329-1385` accessed `governorPendingSkip_` outside `reloadMutex_` and failed to reset governor timestamps/pending state in `destroy()`.<br>3. `app_debug_overlay.cpp:123-137` omitted own tallied VRAM / pressure coloring and hid `light-grid` static+dyn split, peak cell overflow, dynamic bucket peak occupancy, adaptive shadow budget, and dispatch skips; tick subtractions lacked underflow guard. | 1. Zero-initialized `indirectCmdBase_` in `PropPass::init` and guarded `upload_instances()` read with `if (useGpuCulling_)`.<br>2. Moved all `governorPendingSkip_` reads/writes under `reloadMutex_` and reset governor fields in `MaterialTextures::destroy()`.<br>3. Upgraded `app_debug_overlay.cpp` VRAM + `light-grid` diagnostics and guarded `simTick >= saveLineAt/elevDiagAt`. |

---

## 2. Modified Files (11 Code/Shader Files + This Report — 100% Disjoint Scope)

- `src/app/app_light_bridge.h`
- `src/app/app_light_bridge.cpp`
- `src/app/app_debug_overlay.cpp`
- `src/render/gpu_light_grid.cpp`
- `src/render/prop_pass.cpp`
- `src/render/material_textures.cpp`
- `shaders/volumetric_fog.glsl`
- `shaders/prop.frag`
- `shaders/post_pass.frag`
- `shaders/raymarch.frag`
- `shaders/shadow_march.glsl`
- `Docs/design_audits/NEON39_VISUAL_ATMOSPHERE_AND_SHADER_CRAFT.md`

*(Checked & verified clean without needing changes: `src/render/vk_renderer.cpp` — `VK_ATTACHMENT_LOAD_OP_DONT_CARE` on `postRenderPass` and barriers already TBDR-clean; `src/render/vk_swapchain.cpp` — clean; `src/render/body_atlas.cpp`, `src/render/screenshot.cpp`, `src/render/vk_buffer.cpp`, `src/render/gpu_cull_pass.cpp` — `[ПРОВЕРЕНО: ЧИСТО, ДЕФЕКТОВ НЕТ]`.)*

---

## 3. Ironclad Verification Proofs (`HEAD -> NEW`)

### 3.1 SPIR-V Compilation (`glslc -O --target-env=vulkan1.0`), `spirv-val`, and Instruction/Division/Texture Diff

Compiled with exact `build-win/build.ninja` defines (`-DGIGA_GAMMA=2.2`, `-DGIGA_MACRO_DIM=128`, `-DGIGA_SUB_DIM=8`, `-DGIGA_CELL_SIZE=2.0`, `-DGIGA_LIGHT_GRID_DIM=64`, `-DGIGA_LIGHT_GRID_CELL=4.0`, `-DGIGA_LIGHT_CELL_BYTES=256`, `-DGIGA_LAMP_DILATED_BIT=0x80000000u`, `-DGIGA_LIGHT_FULLRES_K=4u`, `-DGIGA_FLICKER_CRT=4u`):

| Shader Variant | HEAD (B) | NEW (B) | Delta (B) | SPIR-V Ops (`H -> N`) | SSA Bound (`H -> N`) | `OpFDiv` (`H -> N`) | Tex Fetches (`H -> N`) | `spirv-val` |
|---|---:|---:|---:|---:|---:|---:|---:|:---:|
| `post_pass.frag.spv` | 20,452 | 21,024 | +572 | `1199 -> 1225` | `2124 -> 2179` | `12 -> 12` | `5 -> 5` | **PASS** |
| `prop.frag.spv` | 129,204 | 129,936 | +732 | `6195 -> 6238` | `18080 -> 18211` | **`21 -> 19` (-2)** | `1 -> 1` | **PASS** |
| `prop_tex.frag.spv` | 145,840 | 146,572 | +732 | `7055 -> 7098` | `20335 -> 20466` | **`28 -> 26` (-2)** | `5 -> 5` | **PASS** |
| `raymarch.frag.spv` | 227,544 | 229,400 | +1,856 | `12064 -> 12188` | `35305 -> 35618` | **`76 -> 73` (-3)** | `2 -> 2` | **PASS** |
| `raymarch_light.frag.spv` | 38,304 | 38,800 | +496 | `2191 -> 2218` | `8852 -> 8921` | **`9 -> 7` (-2)** | `0 -> 0` | **PASS** |
| `raymarch_tex.frag.spv` | 244,148 | 246,004 | +1,856 | `12962 -> 13086` | `37849 -> 38163` | **`85 -> 82` (-3)** | `10 -> 10` | **PASS** |
| `cloth.frag.spv` | 15,416 | 15,640 | +224 | `848 -> 865` | `2496 -> 2547` | `8 -> 8` | `0 -> 0` | **PASS** |
| `wire.frag.spv` | 15,312 | 15,536 | +224 | `843 -> 860` | `2492 -> 2543` | `8 -> 8` | `0 -> 0` | **PASS** |
| `shard.frag.spv` | 17,280 | 17,584 | +304 | `959 -> 982` | `2974 -> 3038` | `11 -> 11` | `0 -> 0` | **PASS** |
| `particle.frag.spv` | 16,024 | 16,248 | +224 | `885 -> 902` | `2580 -> 2632` | `9 -> 9` | `0 -> 0` | **PASS** |

**TBDR Parity Assessment:**
- **0 new texture fetches** across all 10 shader variants.
- **0 new loops or loop iterations** (`kScatterSteps = 5`, `kNumSteps = 12` unchanged).
- **Net `-2` to `-3` `OpFDiv` eliminated** in `raymarch`, `raymarch_tex`, `raymarch_light`, `prop`, `prop_tex`, plus runtime skipping of `inversesqrt`+`d/r` on ~50% back-facing lights in `surface_light` and `-1` redundant `ign_jitter` per pixel in `eye_transmit`.
- Register-neutral (SSA bound delta `+0.7%..+1.0%` solely from inlined quadratic step & spotlight near-rolloff scalars; zero new arrays or spills).

### 3.2 MSVC Strict Syntax/Warning Check (`cl.exe /nologo /Zs /W4 /WX /std:c++latest`)

- `src/app/app_light_bridge.cpp` — **PASS (0 errors, 0 warnings)**
- `src/app/app_debug_overlay.cpp` — **PASS (0 errors, 0 warnings)**
- `src/render/gpu_light_grid.cpp` — **PASS (0 errors, 0 warnings)**
- `src/render/prop_pass.cpp` — **PASS (0 errors, 0 warnings)**
- `src/render/material_textures.cpp` — **PASS (0 errors, 0 warnings)**

### 3.3 Structural & Policy Gates

- `cmake -DGIGA_ROOT=C:/gigahrush2 -P tools/check_core_lock.cmake` -> **`GIGA_CORE_LOCK=PASS`** (`files=1594 core=407 open=1008 shell=132 gen=47`)
- `cmake -DGIGA_ROOT=C:/gigahrush2 -P tools/check_ladder.cmake` -> **`GIGA_LADDER=PASS`** (`wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 writers=237/240`)
- Per-file source rules verification across all 11 touched files: **0 BOMs, 0 banned C++ keywords, 0 banned GLSL grid literals, `GIGA_COMMENTS` delta = `-1` line / `-1` tail (strictly downward)**.

---

## 4. Handoff Notes for L1 Integrator

1. **Header touched:** `src/app/app_light_bridge.h` was updated (added private scratch members to `LightBridgeState`), so per Windows hygiene clean the 6 project `.dir` folders in `build-win\CMakeFiles\` (never `_deps/`) before running `run_ninja.bat`.
2. **Live RTX 3060 verification checklist for L1 after build:**
   - Run `--shot` on `#-2 Реактор` and `#16 clinic_lab`: confirm `[light-grid] dyn bucket capped` drops from `646 / 61` to `~0`, and verify flashlight + muzzle flash remain locked in top-4 full-res & volumetric fog.
   - Visually verify on `#6`, `#16`, `#-2`: (a) scientist white coat & NPC face in flashlight at `1 m` retain fold/facial shading without clipping, (b) flashlight volumetric cone has smooth silky dust with 0 checkerboard dithering, (c) static Soviet signs/furniture/crates in dark corners have subtle grazing separation matching walls (0 black cutouts), (d) dark concrete corridors show 0 8-bit contour banding.
   - Run 3-pass `[gpu-shot]` to confirm neutral-or-improved `World` / `Props` / `Bodies` GPU ms.
