> **ЗАКОН ЯДРА — ПРОЧТИ ДО ЭТОГО ФАЙЛА** (вставка по слову владельца Jirnyak, 2026-12-14). Полный текст
> с примерами и строгими обоснованиями — `Docs/00_CORE_LAW_READ_FIRST.md`; выше него — только `AGENTS.md`.
> Коротко: ядро — язык, минимальный базис ортогональных агностичных систем; механики — теоремы на этом
> языке. Весь код игры, контент и системы говорят с миром только словами ядра. Повтор кода в модулях —
> благо; две системы ядра, делающие похожее, — брак, слить. Обход языка — запись материи мимо `put_*`,
> вопросы к реестру из модуля, своя система рядом с ядром, заплатка под вид — запрещён: ядро должно знать
> о себе всё. Держит компилятор: остановила сборка — не обходи, спроси владельца, какого слова не хватает.
> Правила этого файла, которые расходятся с `AGENTS.md`, недействительны.

# 3D Asset CC0 & GLB Ingest Pipeline (GigaHrush 2)

Reproducible pipeline to source real CC0 3D models via official REST APIs (Poly Haven) and convert them into GigaHrush 2's prop format without Blender or third-party glTF wrappers.

## 1. Engine Contract (`tools/gen_mesh_pack.py` & `tools/gen_prop_table.py`)

Every prop with `shape=Model` in `data/props.csv` requires:

1. **Model file:** `assets/models/props/<id>.glb`, where `<id>` matches the `id` column of `data/props.csv` (`[a-z0-9_]+`).
2. **Scene graph (`gen_mesh_pack.py:prop_model`):**
   - Exactly one node named `"<id>"` with `"mesh"`.
   - Zero transform on that root node: no `"rotation"`, `"scale"`, `"matrix"`, and no `"translation"` with `abs(x) > 1e-6`. All centering, rotation, and scaling must be baked into vertex `POSITION` and `NORMAL`.
   - Optional child nodes are empty sockets only (`"muzzle"`, `"grip2"`, `"lamp"`).
3. **Coordinates & pivot:**
   - glTF axes `(x, y, z)` map via `item_frame(p) = (p[2], p[0], p[1])` to engine `(X_fwd, Y_left, Z_up)`.
   - World/standing props (`supply_crate`, `terminal`, barrels, furniture) must have vertices centered at `(0, 0, 0)` so `PropModelDef::center` is `{0, 0, 0}` and `AABB{half}` matches `PropMesh`.
4. **Primitive attributes:**
   - `"mode": 4` (triangles), `POSITION` (`VEC3` FLOAT), `NORMAL` (`VEC3` FLOAT, unit length, finite), `TEXCOORD_0` (`VEC2` FLOAT in `[0, 1]`), and `indices` (`UNSIGNED_SHORT` or `UNSIGNED_INT`).
   - Recommended triangle budget: `450-700` tris for small handheld props/canisters (`< 0.5m`), `700-1000` tris for large furniture/barrels (`mesh_pack_data.cpp` embeds vertices directly as C++ source).
5. **Atlas texture:** `assets/models/props/<id>_atlas.png`:
   - Strictly `256x256` 8-bit non-interlaced RGBA PNG (`ctype=6`), with `A = 0` across all pixels (palette slot `0` "as drawn"; `body_atlas.cpp` samples with `VK_FILTER_NEAREST` and `VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE`).
6. **`data/props.csv` row:**
   - Set `shape` to `Model` and leave `size_x_m`, `size_y_m`, `size_z_m` empty (dimensions in millimetres are derived automatically from the `.glb` AABB by `tools/gen_prop_table.py`).
   - Never modify row 1 (CSV header).

## 2. Step-by-Step Workflow

### Step 1: Search & Fetch CC0 Source (`assets/models/src/fetch_cc0_models.py`)

Only download raw sources to a temporary scratch folder outside the repository tree (never commit raw `.gltf`/`.bin`/1k `.jpg` sources).

```powershell
# Search Poly Haven CC0 catalog (official REST API)
python assets/models/src/fetch_cc0_models.py --search "barrel" --limit 20

# Download glTF + bin + baseColor texture(s) + source_meta.json into scratch
python assets/models/src/fetch_cc0_models.py --out C:\temp\gh2_raw --asset Barrel_01 --res 1k
```

### Step 2: Convert & Normalize (`assets/models/src/ingest_prop_glb.py`)

```powershell
python assets/models/src/ingest_prop_glb.py `
  --input C:\temp\gh2_raw\Barrel_01\Barrel_01_1k.gltf `
  --prop-id fuel_barrel `
  --max-tris 1200
```

Useful orientation/scale flags:
- `--rx / --ry / --rz <deg>`: pre-rotate raw glTF axes before axis mapping (`--ry 90` swaps glTF X and Z so long objects align with engine `X_fwd`).
- `--scale <float>`: uniform metric multiplier (e.g. `--scale 0.72`).
- `--fit-box X,Y,Z [--uniform-fit]`: fit AABB to engine `(X, Y, Z)` metres.
- `--origin center|bottom|keep`: default `center` for world props.
- `--pivot-frac FX,FY,FZ`: place origin `(0,0,0)` at an AABB fraction in engine frame (for handheld grip props like weapons and tools).
- `--include-node <name>`: repeatable glTF node filter (e.g. isolate a single pistol from multi-variant scenes).
- `--socket NAME=X,Y,Z`: attach empty child socket (`muzzle`, `grip2`, `lamp`) in engine `(X_fwd, Y_left, Z_up)` metres.
- `--max-tris <N>`: balanced two-pass QEM edge-collapse decimation (`0` disables).
- `--detail-atlas <preset>`: unwrap flat/monochrome clusters and bake 3D-aware Soviet material & wear details (`sink`, `toilet_pan`, `grenade`, `foam_grenade_6p10`, `water_valve`, `ak47`).

Each run writes:
- `assets/models/props/<id>.glb`
- `assets/models/props/<id>_atlas.png` (`256x256` RGBA, `A=0`)
- Updates `assets/models/props/PROVENANCE.csv` with license (`CC0-1.0`), author, upstream URL, triangle count, and SHA256 hashes.

### Step 3: Update `data/props.csv`

Change `shape` from `Box`/`CylinderZ` to `Model` and clear `size_x_m,size_y_m,size_z_m`:
```csv
fuel_barrel,Бочка с горючим,Model,RagdollRoll,tin,170000,,,,fuel,160
```

### Step 4: Verify Without Modifying `src/`

```powershell
python assets/models/src/ingest_prop_glb.py --verify
```

Checks `gen_mesh_pack.read_prop_models()`, `prop_model()`, `read_png()`, finite unit normals, UV bounds in `[0, 1]`, `256x256` RGBA `A=0` PNG format, `PROVENANCE.csv` SHA256 integrity, and `data/props.csv` `Model` row rules.

### Step 5: L1 Integration & Build Regeneration

Before committing to `main`, the L1 integrator regenerates the C++ tables/KTX2 pack and verifies CMake/CTest:

```powershell
python tools/gen_mesh_pack.py
python tools/gen_prop_table.py
cmake --build build-win --config Release
ctest --test-dir build-win -C Release --output-on-failure
```
