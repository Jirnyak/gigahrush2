# data/textures — PBR Material Texture Catalog (KTX2)

> **Single source of truth:** [`../textures.csv`](../textures.csv) (37 texture sets,
> 111 `.ktx2` files) and [`../materials.csv`](../materials.csv) (51 CSV material rows,
> 89 runtime IDs including derived `rubble_*` twins). The `source_rules` gate enforces
> a strict 1:1 match between `data/textures.csv` + `body_atlas.ktx2` and every `.ktx2`
> file on disk, and requires non-empty `provider`, `license`, and `source` on every row.

## Provenance & Licence Summary

This directory holds **112 `.ktx2` files** on disk:
- **111 catalog PBR maps** (`37` sets × `3` maps: `<id>.ktx2` albedo, `<id>_normal.ktx2`,
  `<id>_roughness.ktx2`) totalling **589,742,072 B (562.42 MiB)** on disk;
- **1 generated character look & prop atlas** (`body_atlas.ktx2`, **19,136,720 B / 18.25 MiB**,
  `73` layers: `30` character looks + `43` prop models), built by `tools/gen_mesh_pack.py`
  from `assets/models/`.

Every one of the **37 catalog texture sets** falls into one of two provenance groups:

| Group | Sets | Files (`.ktx2`) | Provider | Licence / Rights | Albedo Encoding |
|---|---:|---:|---|---|---|
| **Poly Haven CC0** (original 6 + expanded 18) | **24** | 72 | [Poly Haven](https://polyhaven.com) | **CC0 1.0** (public domain dedication; no attribution required) | 11 × UASTC+zstd (`VK_FORMAT_UNDEFINED`, `sc=2`) + 13 × BC7 sRGB (`VK_FORMAT_BC7_SRGB_BLOCK`) |
| **Studio AI-Generated** (`2e662d68` + 2026-12-10) | **13** | 39 | **Google Gemini Imagen** (Antigravity `image-generator` / Nano Banana) | **AI-Generated Studio Asset** (commercial game use; Steam Pre-Generated AI Disclosure) | 13 × UASTC+zstd (`VK_FORMAT_UNDEFINED`, `sc=2`) |
| **Total catalog** | **37** | **111** | — | 24 CC0 + 13 AI-Generated | 24 UASTC+zstd + 13 BC7 sRGB (all 37 normal & roughness maps are linear BC7 UNORM) |

### Steam AI Content Disclosure (Pre-Generated AI Assets)

For Valve's Steam AI Content Disclosure questionnaire, **13 of the 37** material texture
sets in `data/textures.csv` (layers `6..15`, `29..30`, `33`) are **Pre-Generated AI Content**:

- **Sets (2026-12-09, `2e662d68`):** `concrete_panel_soviet`, `plaster_peeling_soviet`,
  `tile_turquoise_soviet`, `floorboards_ochre_soviet`, `brick_soviet_red`,
  `glass_wired_grimy`, `door_hermetic_bunker`, `cloth_vatnik_quilted`,
  `flesh_samosbor_meat`, `human_skin_pale`.
- **Sets (2026-12-10):** `porcelain_soviet_cracked`, `plastic_bakelite_soviet`,
  `tnt_wax_paper_block`.
- **Service / Model:** Google Gemini Imagen accessed via Antigravity `image-generator`
  (Nano Banana).
- **Author & Generation Dates:** `marko1olo`, `2026-12-09` (`2e662d68`) and `2026-12-10`.
- **Post-processing & Packing:** Processed offline with `tools/pack_pbr_texture.py`
  (seamless tiling, Scharr tangent-space normal derivation, linear roughness derivation,
  linear-light 12-level mip chain, UASTC+zstd / BC7 KTX2 encoding).
- **Rights & Disclosure:** Studio-authored pre-generated assets used under the service's
  commercial-use terms; **not** third-party CC0 and **not** live/runtime AI generation.
  All 13 rows carry explicit provenance in `data/textures.csv` (`provider`, `license`,
  `source`).

The remaining **24** catalog sets (layers `0..5`, `16..28`, `31..32`, `34..36`) are **100% photographic
CC0 1.0** assets from [Poly Haven](https://polyhaven.com), with direct per-asset URLs in
the `source` column of `data/textures.csv`.

---

## Runtime Engine Integration & VRAM (`tex_mip_skip`)

The Vulkan KTX2 loader and material texture arrays are live in the engine:
- `CMakeLists.txt` links `libktx` (KTX-Software `v4.4.0`, static transcoder-only).
- [`src/render/vk_texture.h`](../../src/render/vk_texture.h) (`VulkanTextureArray`) loads
  both UASTC+zstd maps (inflated & transcoded to BC7/ASTC once at startup) and pre-encoded
  BC7 maps (uploaded directly with 16-byte aligned staging offsets).
- [`src/render/material_textures.h`](../../src/render/material_textures.h)
  (`MaterialTextures`) uploads the three `sampler2DArray` textures (`albedo_`, `normal_`,
  `roughness_`) of `37` layers (`kTextureSetCount = 37`, `2048×2048`, `12` mips;
  `111` catalog `.ktx2` layers total) and binds them to `shaders/material_look.glsl`
  (`#ifdef GIGA_ALBEDO_ARRAY`), while `BodyAtlas` uploads `body_atlas.ktx2` (`73` layers).
- **Systemic albedo rule:** `material_look()` divides each sampled albedo texel by the
  set's measured linear mean (`kTexMeanLin[t]` from `lin_r/lin_g/lin_b` in
  `data/textures.csv`) and multiplies by the material row's own linearised albedo, so a
  material keeps its systemic mean brightness with or without photographs.

### VRAM Footprint & `tex_mip_skip`

Each 2K BC7 mip chain (`2048×2048` → `1×1`, 12 levels) occupies **5,592,432 B (~5.33 MiB)**
in VRAM per layer. Across `37` sets × `3` maps (`111` `.ktx2` layers; plus `body_atlas.ktx2`
with `73` layers):

| Quality / `tex_mip_skip` | Base resolution | Approx. VRAM (37 × 3 arrays) | How selected |
|---|---|---:|---|
| `0` (Full 2K) | `2048×2048` (12 mips) | **~592.3 MiB** | Default on GPUs with `> 6.5 GiB` device-local VRAM |
| `1` (1K — Low-VRAM) | `1024×1024` (11 mips) | **~148.0 MiB** | Automatic on GPUs with `<= 6.5 GiB` VRAM, OOM fallback, `tex_mip_skip 1` in `ui.cfg`, or `GIGA_TEX_MIP_SKIP=1` |
| `2` (512) | `512×512` (10 mips) | **~37.0 MiB** | `tex_mip_skip 2` in `ui.cfg` or `GIGA_TEX_MIP_SKIP=2` |

See `choose_mip_skip()` and `load_material_textures()` in
[`src/render/material_textures.cpp`](../../src/render/material_textures.cpp) for the
budget check and automatic `mipSkip=0 -> mipSkip=1` retry path.

---

## Catalog, Provenance & Material Bindings (37/37 Bound, 0 Orphans)

Every row in `data/textures.csv` maps 1:1 to a physically matching material row in
`data/materials.csv` (37 CSV rows + 36 derived `rubble_*` twins = **73 textured IDs**
out of `kMatCount = 89`; `14 rubble` already has `flow = 1.0` so it has no rubble twin).
All non-textured rows (`air`, fluids/gases, `hub_pad`, `neon_tube`, and their
rubble twins where solid) render procedurally through `material_look()`.

| Layer | `textures.csv` id | Provenance | Albedo Format | Albedo B | Normal B (BC7) | Roughness B (BC7) | Bound `materials.csv` row |
|---:|---|---|---|---:|---:|---:|---|
| 0 | `factory_wall` | [Poly Haven](https://polyhaven.com/a/factory_wall) (CC0) | UASTC+zstd | 4,559,562 | 5,592,928 | 5,592,928 | `11` (`factory_wall`) |
| 1 | `metal_grate_rusty` | [Poly Haven](https://polyhaven.com/a/metal_grate_rusty) (CC0) | UASTC+zstd | 4,986,272 | 5,592,928 | 5,592,928 | `12` (`tread`) |
| 2 | `painted_metal_shutter` | [Poly Haven](https://polyhaven.com/a/painted_metal_shutter) (CC0) | UASTC+zstd | 4,175,988 | 5,592,928 | 5,592,928 | `9` (`shop_shutter`) |
| 3 | `rubber_tiles` | [Poly Haven](https://polyhaven.com/a/rubber_tiles) (CC0) | UASTC+zstd | 3,093,493 | 5,592,928 | 5,592,928 | `47` (`rubber_floor`) |
| 4 | `rusty_corrugated_iron` | [Poly Haven](https://polyhaven.com/a/rusty_corrugated_iron) (CC0) | UASTC+zstd | 4,595,391 | 5,592,928 | 5,592,928 | `14` (`rubble`) |
| 5 | `rusty_metal_03` | [Poly Haven](https://polyhaven.com/a/rusty_metal_03) (CC0) | UASTC+zstd | 4,866,747 | 5,592,928 | 5,592,928 | `13` (`rust`) |
| 6 | `concrete_panel_soviet` | AI — Google Gemini Imagen (`2026-12-09`, `2e662d68`) | UASTC+zstd | 3,944,853 | 5,592,928 | 5,592,928 | `1` (`concrete`) |
| 7 | `plaster_peeling_soviet` | AI — Google Gemini Imagen (`2026-12-09`, `2e662d68`) | UASTC+zstd | 4,652,642 | 5,592,928 | 5,592,928 | `7` (`plaster`) |
| 8 | `tile_turquoise_soviet` | AI — Google Gemini Imagen (`2026-12-09`, `2e662d68`) | UASTC+zstd | 4,301,481 | 5,592,928 | 5,592,928 | `43` (`ceramic_tile`) |
| 9 | `floorboards_ochre_soviet` | AI — Google Gemini Imagen (`2026-12-09`, `2e662d68`) | UASTC+zstd | 3,722,504 | 5,592,928 | 5,592,928 | `8` (`parquet`) |
| 10 | `brick_soviet_red` | AI — Google Gemini Imagen (`2026-12-09`, `2e662d68`) | UASTC+zstd | 4,489,736 | 5,592,928 | 5,592,928 | `40` (`brick`) |
| 11 | `glass_wired_grimy` | AI — Google Gemini Imagen (`2026-12-09`, `2e662d68`) | UASTC+zstd | 4,319,112 | 5,592,928 | 5,592,928 | `17` (`glass`) |
| 12 | `door_hermetic_bunker` | AI — Google Gemini Imagen (`2026-12-09`, `2e662d68`) | UASTC+zstd | 3,760,641 | 5,592,928 | 5,592,928 | `21` (`door_hermetic`) |
| 13 | `cloth_vatnik_quilted` | AI — Google Gemini Imagen (`2026-12-09`, `2e662d68`) | UASTC+zstd | 3,993,998 | 5,592,928 | 5,592,928 | `30` (`fabric`) |
| 14 | `flesh_samosbor_meat` | AI — Google Gemini Imagen (`2026-12-09`, `2e662d68`) | UASTC+zstd | 4,891,254 | 5,592,928 | 5,592,928 | `37` (`flesh`) |
| 15 | `human_skin_pale` | AI — Google Gemini Imagen (`2026-12-09`, `2e662d68`) | UASTC+zstd | 4,184,851 | 5,592,928 | 5,592,928 | `39` (`skin`) |
| 16 | `asphalt_02` | [Poly Haven](https://polyhaven.com/a/asphalt_02) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `19` (`asphalt`) |
| 17 | `brown_mud_02` | [Poly Haven](https://polyhaven.com/a/brown_mud_02) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `2` (`soil`) |
| 18 | `concrete_floor_worn_001` | [Poly Haven](https://polyhaven.com/a/concrete_floor_worn_001) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `4` (`slab_tan`) |
| 19 | `wood_table_worn` | [Poly Haven](https://polyhaven.com/a/wood_table_worn) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `29` (`wood`) |
| 20 | `green_metal_rust` | [Poly Haven](https://polyhaven.com/a/green_metal_rust) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `15` (`pipe_metal`) |
| 21 | `blue_metal_plate` | [Poly Haven](https://polyhaven.com/a/blue_metal_plate) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `20` (`door_steel`) |
| 22 | `wood_peeling_paint_weathered` | [Poly Haven](https://polyhaven.com/a/wood_peeling_paint_weathered) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `46` (`painted_wood`) |
| 23 | `painted_concrete_02` | [Poly Haven](https://polyhaven.com/a/painted_concrete_02) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `45` (`painted_concrete`) |
| 24 | `metal_plate_02` | [Poly Haven](https://polyhaven.com/a/metal_plate_02) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `33` (`tin`) |
| 25 | `rubberized_track` | [Poly Haven](https://polyhaven.com/a/rubberized_track) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `38` (`rubber`) |
| 26 | `hessian_230` | [Poly Haven](https://polyhaven.com/a/hessian_230) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `44` (`burlap`) |
| 27 | `terrazzo_tiles` | [Poly Haven](https://polyhaven.com/a/terrazzo_tiles) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `41` (`terrazzo`) |
| 28 | `dirty_concrete` | [Poly Haven](https://polyhaven.com/a/dirty_concrete) (CC0) | BC7 sRGB | 5,592,928 | 5,592,928 | 5,592,928 | `42` (`dirty_concrete`) |
| 29 | `porcelain_soviet_cracked` | AI — Google Gemini Imagen (`2026-12-10`) | UASTC+zstd | 3,860,331 | 5,592,928 | 5,592,928 | `31` (`ceramic`) |
| 30 | `plastic_bakelite_soviet` | AI — Google Gemini Imagen (`2026-12-10`) | UASTC+zstd | 4,291,022 | 5,592,928 | 5,592,928 | `32` (`plastic`) |
| 31 | `rusty_metal_sheet` | [Poly Haven](https://polyhaven.com/a/rusty_metal_sheet) (CC0) | UASTC+zstd | 4,573,759 | 5,592,928 | 5,592,928 | `5` (`door`) |
| 32 | `old_linoleum_flooring_01` | [Poly Haven](https://polyhaven.com/a/old_linoleum_flooring_01) (CC0) | UASTC+zstd | 4,572,249 | 5,592,928 | 5,592,928 | `10` (`lino`) |
| 33 | `tnt_wax_paper_block` | AI — Google Gemini Imagen (`2026-12-10`) | UASTC+zstd | 4,227,480 | 5,592,928 | 5,592,928 | `28` (`tnt`) |
| 34 | `asbestos_sheet_02` | [Poly Haven](https://polyhaven.com/a/asbestos_sheet_02) (CC0) | UASTC+zstd | 4,212,802 | 5,592,928 | 5,592,928 | `48` (`asbestos_slate`) |
| 35 | `long_white_tiles` | [Poly Haven](https://polyhaven.com/a/long_white_tiles) (CC0) | UASTC+zstd | 4,288,385 | 5,592,928 | 5,592,928 | `49` (`white_ceramic_tile`) |
| 36 | `decrepit_wallpaper` | [Poly Haven](https://polyhaven.com/a/decrepit_wallpaper) (CC0) | UASTC+zstd | 4,592,783 | 5,592,928 | 5,592,928 | `50` (`wallpaper`) |
| **Total** | **37 sets (111 files)** | **24 Poly Haven CC0 + 13 AI** | 24 UASTC + 13 BC7 | **175,865,400** | **206,938,336** | **206,938,336** | **37 CSV rows (+36 `rubble_*`)** |

---

## Format Contract

Every catalog map is a `2048×2048` 12-level mip chain (`2048` down to `1×1`,
`KTXorientation = rd`, 4×4 blocks, 16 bytes/block, `5,592,432` B uncompressed payload).

| Map type | Files | `vkFormat` | `supercompressionScheme` | Colour space / DFD |
|---|---|---|---|---|
| **Albedo (UASTC+zstd)** | 24 files (layers `0..15`, `29..36`) | `VK_FORMAT_UNDEFINED` (`0`) — transcoded at load via `libktx` to `VK_FORMAT_BC7_SRGB_BLOCK` (desktop) or ASTC 4×4 (mobile/Apple) | `2` (`KTX_SS_ZSTD`) | `KHR_DF_MODEL_UASTC` (166), BT.709, **sRGB** (`transferFunction = 2`) |
| **Albedo (BC7 sRGB)** | 13 files (layers `16..28`) | `VK_FORMAT_BC7_SRGB_BLOCK` (`146`) | `0` (`KTX_SS_NONE`) | `KHR_DF_MODEL_BC7` (134), BT.709, **sRGB** (`transferFunction = 2`), `5,592,928` B |
| **Normal (`*_normal.ktx2`)** | 37 files (all layers) | `VK_FORMAT_BC7_UNORM_BLOCK` (`145`) | `0` (`KTX_SS_NONE`) | Tangent-space OpenGL (`+Y` up), **linear** (`transferFunction = 1`), `5,592,928` B |
| **Roughness (`*_roughness.ktx2`)** | 37 files (all layers) | `VK_FORMAT_BC7_UNORM_BLOCK` (`145`) | `0` (`KTX_SS_NONE`) | Single-channel roughness replicated in RGB, **linear** (`transferFunction = 1`), `5,592,928` B |

### Colour-Space & Mip Rules

1. **Hardware sRGB linearisation:** Albedo maps are sampled through `_SRGB` image views so
   the GPU linearises before filtering. Shaders must **not** apply a second `pow(col, 2.2)`
   to sampled albedo (`pow` is only for sRGB-authored constants in `materials.csv`).
2. **Linear-light mip filtering:** Mip levels `1..11` are 2×2 box-filtered in linear light
   before encoding (by `tools/fetch_textures.py` and `tools/pack_pbr_texture.py`) rather
   than using encoder sRGB mip generators, preserving mean linear luminance across the full
   12-level chain.
3. **16-byte staging alignment:** UASTC+zstd level offsets inside the file are tightly packed
   and unaligned; `VulkanTextureArray` inflates/transcodes via `libktx` and repacks every
   mip level to 16-byte aligned staging offsets before `vkCmdCopyBufferToImage`.

---

## Tools & Regeneration

- **Regenerate C++ & GLSL material/texture tables** after editing `data/textures.csv` or
  `data/materials.csv`:
  ```sh
  python tools/gen_material_table.py
  ```
  Outputs (checked by `tables_fresh` and `source_rules`):
  `src/world/materials.h`, `src/world/material_props.h`, `src/render/material_table.h`,
  `shaders/material_surface.glsl`.
- **Fetch / rebuild Poly Haven CC0 packs:**
  ```sh
  python tools/fetch_textures.py --map all
  ```
- **Pack studio / AI-generated PBR sheets into KTX2:**
  ```sh
  python tools/pack_pbr_texture.py --list-tools
  ```
- **External encoders (only needed to encode new packs, not to build or run the game):**
  - [KTX-Software](https://github.com/KhronosGroup/KTX-Software/releases) `ktx` 4.4.2+
    (UASTC+zstd encoding and `ktx validate`)
  - [AMD Compressonator CLI](https://github.com/GPUOpen-Tools/compressonator/releases) 4.5.52+
    (raw BC7 block encoding)
