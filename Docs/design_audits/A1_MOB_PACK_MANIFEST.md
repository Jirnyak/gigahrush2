# A1 Top-10 Mob Pack — RFC Manifest (`CR-A1` Remediation)

> **Status:** STAGED & READY FOR ONE-SHOT `--apply` (Zero writes made to `C:\gigahrush2\` during Wave-2/THETA sync).
> **Staging Roots (identical verified mirror):**
> - `C:\Users\Admin\AppData\Local\Temp\gh2_wave3_mobs_staged\`
> - `C:\Users\Admin\AppData\Local\Temp\gh2_mob_silhouettes_staged\`
> **Blind Visual QA Verdict:** **`10/10 PASS, 0/10 DEFECT`** (`Blind Visual Mob Critic v4`, `flash`, 4 studio sheets inspected pixel-by-pixel).
> **Contract Verification Verdict:** **`PASS (0 errors)`** — `10 mobs`, `68 GLB parts`, `10 atlas layers (256x256 RGB, slot=0)`, `21,649 tris`, `28,004 verts`.

---

## 1. Per-Mob Geometry, Scale & Atlas Telemetry

| # | Mob (`mobs.csv`) | `silhouette` | `FormId` | Tier (`W x H m`) | Segs | Tris | Verts | Atlas Luma `mean [p05..p95]` | Blind Critic |
|---:|---|---|---|---:|---:|---:|---:|---|---|
| 1 | `SBORKA` | `mob_sborka` | `crawler` | `TRASH` (`0.60 x 0.70`) | 7 | 1,776 | 2,315 | `0.431 [0.188..0.632]` | **PASS** |
| 2 | `ZOMBIE` | `mob_zombie` | `hunched` | `MEDIUM` (`0.84 x 1.60`) | 7 | 1,930 | 2,555 | `0.286 [0.145..0.413]` | **PASS** |
| 3 | `TVAR` | `mob_tvar` | `hunched` | `MEDIUM` (`0.84 x 1.60`) | 7 | 2,314 | 2,919 | `0.348 [0.149..0.599]` | **PASS** |
| 4 | `GREEN_DOG` | `mob_green_dog` | `quadruped` | `MEDIUM` (`0.84 x 1.60`) | 7 | 1,700 | 2,116 | `0.355 [0.216..0.517]` | **PASS** |
| 5 | `EYE` | `mob_eye` | `eye` | `LIGHT` (`0.70 x 1.10`) | 5 | 1,276 | 1,293 | `0.408 [0.182..0.651]` | **PASS** |
| 6 | `LAMPOVY` | `mob_lampovy` | `hunched` | `MEDIUM` (`0.84 x 1.60`) | 7 | 3,391 | 4,877 | `0.276 [0.106..0.783]` | **PASS** |
| 7 | `ROBOT` | `mob_robot` | `automaton` | `HEAVY` (`1.10 x 2.00`) | 7 | 1,459 | 2,131 | `0.313 [0.220..0.427]` | **PASS** |
| 8 | `PECHATEED` | `mob_pechateed` | `hunched` | `MEDIUM` (`0.84 x 1.60`) | 7 | 2,465 | 3,416 | `0.257 [0.109..0.457]` | **PASS** |
| 9 | `POMOYNY_ROY` | `mob_pomoyny_roy` | `hunched` | `MEDIUM` (`0.84 x 1.60`) | 7 | 2,510 | 3,182 | `0.294 [0.149..0.493]` | **PASS** |
| 10 | `BETONNIK` | `mob_betonnik` | `hulk` | `BOSS` (`1.80 x 3.40`) | 7 | 2,828 | 3,200 | `0.374 [0.252..0.508]` | **PASS** |
| **Total** | **10 Mobs** | **10 Silhouettes** | **6 New Forms** | `TRASH..BOSS` | **68** | **21,649** | **28,004** | `p05>=0.106, p95<=0.783` | **10/10 PASS** |

---

## 2. Engine Limit & Contract Compliance

1. **Form Segment Limit (`kMaxFormSegs = 7u`, `kMaxBodyParts = 32`):**
   - `crawler`, `hunched`, `quadruped`, `automaton`, `hulk` = **7 segments** (`pelvis, torso, head, arm_l, arm_r, leg_l, leg_r`) + `2` sockets (`arm.0`, `arm.1`).
   - `eye` = **5 segments** (`pelvis, torso, head, arm_l, arm_r`) + `2` sockets.
   - `prop_forms_additions.csv`: all 40 rows pass `|ox|+sx <= 0.50`, `|oy|+sy <= 0.50`, `|oz|+sz <= 0.50`, `mass_frac` sum `= 1.000`, and `gen_mesh_pack.py:to_unit()` vertex containment `<= 0.505`.
2. **Texture Array Budget (`kAtlasLayers <= 255`):**
   - Current repo (`assets/models/looks.csv` observed by `--verify`): `41` body rows (`+10` mob layers = `51` body rows; well within `kAtlasLayers <= 255` limit).
   - Because each mob defines only `layout=body` (`kind=outfit`, `hairSeg = 0xFF` in `body_look.h:26`), **all 10 mobs cost only +10 layers total**.
3. **`prop.frag` Calibration (`gamma 2.2`, `slot = 0` fixed):**
   - Every `body_default_mask.png` has `R = 0` (`slot = 0`), disabling citizen faction tinting (`prop.frag:111`).
   - Every `body_default_atlas.png` is `256x256` RGB PNG (`p05 >= 0.106`, `p95 <= 0.783`), eliminating dark-corridor crushed blacks and white clipping under `pow(rgb, 2.2)`.
4. **Citizen Golden Test Safety (`tests/suite_props_game.inl:462-468`):**
   - All 10 mob rows in `silhouettes_additions.csv` set `sex = ""` and append *after* `resident_m` / `resident_f`, preserving `silhouette_for_sex('m'/'f')` and all 8 golden citizen/liquidator test expectations.

---

## 3. Provenance & Licensing Summary (CC0 1.0 + Project-Original)

Full per-GLB SHA-256 hashes (68 rows) are recorded in `PROVENANCE_mobs.csv`. Source catalog:

- **Quaternius (CC0 1.0 Public Domain, `quaternius.com`):**
  - `animals_pack/Wolf.glb` (`GREEN_DOG`)
  - `modular_dungeon_1/Skull.glb` (`SBORKA`, `TVAR`, `POMOYNY_ROY`)
  - `modular_dungeon_pack/Bones.glb`, `Bones2.glb` (`SBORKA`)
  - `easy_enemies_pack/Spider.glb` (`SBORKA`)
  - `cyberpunk_pack/Cable_Thick.glb` (`EYE`)
  - `modular_dungeon_pack/Book_Open.glb` (`PECHATEED`)
  - `mech_pack/Stan.glb` (`ROBOT` chassis reference)
- **Poly Haven (CC0 1.0 Public Domain, `polyhaven.com`):**
  - Models: `industrial_caged_sconce`, `modular_electric_cables` (`LAMPOVY`), `Camera_01`, `can_rusted` (`ROBOT`), `binder_notebook` (`PECHATEED`), `trashbag`, `old_tyre` (`POMOYNY_ROY`), `concrete_road_barrier_02`, `boulder_01` (`BETONNIK`)
  - 1K PBR Diffuse Textures (`ph_textures/`): `cracked_concrete_wall`, `rust_coarse_01`, `green_metal_rust`, `bark_brown_02`, `brown_mud_leaves_01`, `metal_plate`, `white_plaster_02`, `painted_metal_shutter`
- **MakeHuman / MPFB2 (CC0 1.0, `github.com/makehumancommunity/mpfb2`):**
  - `base.obj` + morph targets (`caucasian-male-old`, `caucasian-male-young`, `universal-male-old`, `head-age-incr`) for `ZOMBIE`, `TVAR`, `LAMPOVY`, `PECHATEED`, `POMOYNY_ROY`
- **Nano Banana (`image-generator`, Project-Original):**
  - `mob_bio_flesh_2x2.jpg` (`zombie_skin`, `tvar_flesh`, `green_dog_fur`, `pechateed_paper`)
  - `mob_eye_anatomy_2x2.jpg` (`eye_sclera`, `eye_iris`, `eye_nerve`, `skull_bone`)

---

## 4. Iterative Visual QA Audit Trail

1. **v1 (`ee63998b`, `flash`):** `1/10 PASS` (`EYE`), `9/10 DEFECT` — caught Quaternius armature 0.01x scale bug (`GREEN_DOG`), exploded `industrial_caged_sconce`, unpartitioned MakeHuman caps, and tight closeup framing.
2. **v2 (`fdaf1d62`, `flash`):** `1/10 PASS` (`EYE`), `9/10 DEFECT` — caught `import_glb_meshes` premature armature deletion (`GREEN_DOG` 90° pitch, `Stan` void), `skip_head=True` zero-tie dict bug (`arm_l` stolen by head on `TVAR`/`LAMPOVY`/`POMOYNY_ROY`), flat `clothe` thickness, and `ortho_scale=6.7` clipped feet.
3. **v3 (`b912e512`, `flash`):** **`7/10 PASS`** (`ZOMBIE`, `TVAR`, `EYE`, `LAMPOVY`, `ROBOT`, `POMOYNY_ROY`, `BETONNIK` passed!), `3/10 DEFECT` (`SBORKA` detached outer leg joints, `GREEN_DOG` wire miter spikes & dark muzzle contrast, `PECHATEED` wire miter spike + forehead ink blot + shoulder strap clip).
4. **v4 (`e7e302a8`, `flash`):** **`10/10 PASS, 0/10 DEFECT`** across all 4 studio contact sheets (`mob_pack_lineup_real_scale.png`, `mob_pack_closeups_1_5.png`, `mob_pack_closeups_6_10.png`, `mob_pack_back_and_wire.png`).

---

## 5. One-Shot Integration Checklist (When `A1` Core Unlocks)

1. Verify staged package:
   ```powershell
   python C:\Users\Admin\AppData\Local\Temp\gh2_mob_silhouettes_staged\integrate_mobs.py --verify
   ```
2. Apply staged GLBs, 256×256 atlases, CSV additions, `PROVENANCE_MOBS.csv`, and regenerate tables (`gen_prop_form_table.py` + `gen_mesh_pack.py` ×2):
   ```powershell
   python C:\Users\Admin\AppData\Local\Temp\gh2_mob_silhouettes_staged\integrate_mobs.py --apply --repo C:\gigahrush2
   ```
3. Wire `A1` in `core` (when core opens):
   - `data/mobs.csv` + `tools/gen_mob_table.py`: add optional `silhouette` column mapping these 10 mobs (`SBORKA -> mob_sborka`, ..., `BETONNIK -> mob_betonnik`; empty -> fallback `resident_m` or tier silhouette).
   - `src/game/prop_form_table.h` / `gen_prop_form_table.py`: add `FormId` enum entries (`Hunched`, `Quadruped`, `Crawler`, `Eye`, `Automaton`, `Hulk`).
   - `src/game/mob_spawn.cpp` + `src/game/appearance.cpp`: assign `BodyPlan{form}` and `BodyLook` from `MobDef::silhouette` (instead of hardcoded `FormId::Humanoid` / red `Renderable` boxes).
   - Rebuild & run `ctest --no-tests=error` + live `--shot` check on a populated floor!
