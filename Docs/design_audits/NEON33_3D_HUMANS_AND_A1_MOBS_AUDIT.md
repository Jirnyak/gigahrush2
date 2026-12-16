# NEON-33: Паспорт интеграции 3D-головных уборов, `kMaxCandidates=32`, фикса `#1622` и 10 силуэтов мобов A1

Рабочее дерево (`share`):
`C:\Users\Admin\.gemini\antigravity\worktrees\cbf4d2aa-6e16-4f77-825f-bf3990fc28af\subagent-NEON-33-3D-Humans-Headgear--kMaxCandidates-32---A1-10-Mob-Silhouettes-Architect-self-c60eccee`

Базовый коммит обеих независимых веток `marko/core-*`: `6c72ea9ceba89db5e7603d9596b2864687f918b6`.
Обе ветки локальные, в `origin` не пушились, `main` не тронут.

---

## 1. Ветка 1: `marko/core-appearance-32-and-headgear`

### 1.1. Состав изменений (`[файл:строка]`)
- `src/game/appearance.cpp:16`: `kMaxCandidates` поднят с `16` до `32` (+0 байт в сейве, 0 новых дверей и писателей столбцов). Разблокированы 4 мужских костюма (`m_ozk`, `m_depot`, `m_metro`, `m_rags`) в `data/look_rules.csv` (20/32 кандидатов `outfit/resident_m`, 12/32 `outfit/resident_f`).
- `assets/models/resident_{m,f}/` + `assets/models/PROVENANCE_HUMANS.csv`: интегрированы 6 отполированных в Blender 5.2 3D-головных уборов:
  - `resident_m`: `head_helmet.glb` (СШ-68), `head_ushanka.glb`, `head_gasmask.glb` (ГП-5), `head_cap.glb`;
  - `resident_f`: `head_platok.glb`, `head_kerchief.glb`;
  - у каждого убора проверен origin в суставе шеи по `data/prop_forms.csv`, закрыта шея (0 дыр при наклоне ±70° и рэгдолле), нет перекрытия камеры `FormRole::Sense` изнутри, атласы `256×256` откалиброваны под `prop.frag` (`sRGB mean 0.36..0.58`, ремни/линзы/зрачки в `slot=0`).
- **Руки `0d810281` не тронуты:** `assets/models/resident_{m,f}/arm_{l,r}.glb` сохранены побайтно (`gen_mesh_pack.judge_hands PASS: resident_f 0.329 м; resident_m 0.317 м`).
- **Корень бага «карлика» `#1622` (`wild`, ~1 м без шеи и с обрубками рук):**
  - Причина: `src/game/embody.cpp:30-32` (`body_half_of`) и `src/game/embody_player.cpp:31-32` (`embody_settled`) жёстко возвращали взрослую полуширину `kBodyHalfWidth = 0.40 м` (`W = 0.80 м`) при детском росте `height_mm = 500..1150` (`population.cpp:121-139`). В `src/game/body_pose.cpp:137-142, 215-238` сферы (`head`) масштабируются по `H` (55%), а боксы (`torso`, `arm_l/r`, `leg_l/r`): по `W` в X/Y (100% взрослой ширины) и по `H` в Z (55% высоты), из-за чего торс расплющивался в бочку, а шея пропадала.
  - Исправление: `body_half_of(height_mm)` масштабирует полуширину пропорционально `resolved_height_mm(height_mm) / kDefaultHeightMm`, а `embody_settled` вызывает `body_half_of(pool.height_mm(id))`.
  - Математическая проверка (12 ростов `0, 500..2200 мм`): аспект `W/H == 4/9 = 0.4444` точен для всех возрастов; при `1800 мм` полугабарит побайтно равен `{0.4, 0.4, 0.9}`; на максимуме `2200 мм` ширина `0.978 м < 1.00 м` (`kBodyClearanceSub = 4`).
- **Анти-`BUG-01`:** после добавления `head_helmet.glb` (`157 -> 158` мешей) дважды прогнан `tools/gen_prop_table.py`, `src/game/prop_table.{h,cpp}` синхронизирован с `src/ecs/mesh_catalog.h`.

### 1.2. Проверки Ветки 1 (ДО → ПОСЛЕ)
| Проверка | Результат |
|---|---|
| `kAtlasLayers` (`body_atlas.ktx2`) | `190/255 → 191/255` (60 видов + 131 вещь; запас 64) |
| Меши (`gen_mesh_pack.py`) | `157 → 158` мешей, 141 026 вершин, 311 895 индексов, 8 вариантов |
| `judge_hands` (`0d810281`) | **PASS** (`resident_f 0.329 м`, `resident_m 0.317 м`) |
| `gen_look_table` + `gen_mesh_pack` + `gen_prop_table` ×2 | **PASS** (`0 diffs`, побайтно идемпотентно) |
| `test_appearance_matches_generator` (`verify_branch1.py`) | **8/8 GOLDEN PASS**, **3/3 STAT CHECKS PASS**, **12 000 сидов / 6 фракций: 0 нулевых слоёв** |
| Слепой визуальный QA (`flash`, 3 ракурса) | **6/6 PASS, 0/6 DEFECT** (`headgear_6_polished_v8_3view.png`) |
| `check_ladder` / `code_map --numbers` | **PASS** (`wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 writers=237/240`, рост +0) |
| `check_row_law` / `check_csv_columns` | **PASS** (`structs=41 contours=42`; `covered=30/42`) |
| `check_source_rules` | **PASS** |
| `check_core_lock` | Ожидаемо 3 файла `core` для `marko1olo`: `appearance.cpp`, `embody.cpp`, `embody_player.cpp` |
| `MSVC cl /Zs /W4 /WX` (6 TU) | **PASS** (0 warnings, 0 errors) |

---

## 2. Ветка 2: `marko/core-a1-mob-silhouettes` (`3c07ff858d5b18720f9e9e5bc7536e68e9319857`)

### 2.1. Состав изменений (`[файл:строка]`)
- `data/prop_forms.csv` + `src/game/prop_form_table.h`: добавлены 7 негуманоидных форм (`hunched`, `stalker`, `quadruped`, `crawler`, `eye`, `automaton`, `hulk`; +47 сегментов, всего 8 форм / 54 сегмента; `kMaxFormSegs = 7 == kPartsPerBody`, у всех форм `sum(mass_frac) == 1.0`, `|o|+s <= 0.50`).
- `assets/models/mob_*/` (68 GLB, 10 атласов `256×256`, 10 масок `slot=0`) + `assets/models/PROVENANCE_MOBS.csv`: 10 силуэтов A1 (`mob_sborka`, `mob_zombie`, `mob_tvar`, `mob_green_dog`, `mob_eye`, `mob_lampovy`, `mob_robot`, `mob_pechateed`, `mob_pomoyny_roy`, `mob_betonnik`), перемоделированных в Blender 5.2 за 10 итераций до 100% слепого QA:
  - 0 висящих деталей и дыр в суставах, цельная глубина в профиль, опора лап/ступней на пол;
  - атласы откалиброваны под полутьму `prop.frag` (`gamma 2.2`, `floorTint=0.036`): `sRGB_mean 0.38..0.42`, `lin_mean 0.128..0.171` (в одном диапазоне с `resident_m 0.34..0.40`), контрастные акценты `slot=0` (склера/зрачок, клыки, вольфрамовые лампы, кости, арматура) читаются с 3 м и 25 м без провала в чёрное пятно.
- `data/silhouettes.csv`, `assets/models/looks.csv`, `data/mobs.csv`: подключены все 10 силуэтов и слоёв.
- `src/game/mob_table.h` + `tools/gen_mob_table.py`: поле `std::uint8_t silhouette` в свободном 1-байтовом паддинге по смещению 33 (`sizeof(MobDef) == 44`, `offsetof(massG) == 36`, `offsetof(lootProfile) == 40` не изменились; `kMobNoSilhouette = 0xFF`).
- `src/game/mob_spawn.cpp:173-189`: при спавне моба с силуэтом выставляются `BodyPlan{sd.planForm}` и `Appearance{def.silhouette, 0, 0, 0, headHash, mobLayer, mobLayer, kMeshNone}` (оба `outfitLayer` и `hairLayer = mobLayer`, чтобы сегмент `sense/head` рендерился текстурой моба по `body_look.h:26`).
- **Анти-`BUG-01`:** перегенерированы и сверены ×2 все производные, включая `src/game/prop_table.{h,cpp}`.

### 2.2. Проверки Ветки 2 (ДО → ПОСЛЕ)
| Проверка | Результат |
|---|---|
| `kAtlasLayers` (`body_atlas.ktx2`) | `190/255 → 200/255` (69 видов + 131 вещь; запас 55) |
| Меши (`gen_mesh_pack.py`) | `157 → 225` мешей, 177 890 вершин, 384 756 индексов, 12 силуэтов |
| `judge_hands` (`0d810281`) | **PASS** (`resident_f 0.329 м`, `resident_m 0.317 м`) |
| 4 генератора ×2 (`prop_form`, `mesh_pack`, `prop_table`, `mob_table`) | **PASS** (`0 diffs`, побайтно идемпотентно) |
| Слепой визуальный QA (`flash`, Front / 3/4 / Side) | **10/10 UNANIMOUS PASS** (`mobs_v10_3view_sheet_{1,2}.png`) |
| `check_ladder` / `code_map --numbers` | **PASS** (`wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 writers=238/240`) |
| `check_row_law` / `check_csv_columns` | **PASS** (`structs=41 contours=42`; `covered=30/42`) |
| `check_source_rules` | **PASS** (`files_scanned=562`, `content_wall=0`, `actions=0/0`) |
| `check_core_lock` | Ожидаемо 3 файла `core` для `marko1olo`: `mob_spawn.cpp`, `mob_table.h`, `tools/gen_mob_table.py` |
| `MSVC cl /Zs /W4 /WX` (6 TU) | **PASS** (0 warnings, 0 errors) |

---

## 3. Визуальные доказательства (`%TEMP%`)
- Головные уборы (6/6 PASS): `C:\Users\Admin\AppData\Local\Temp\gh2_neon33_qa\headgear_6_polished_v8_3view.png`
- Мобы A1, лист 1 (5/5 PASS): `C:\Users\Admin\AppData\Local\Temp\gh2_neon33_qa\mobs_v10_3view_sheet_1.png`
- Мобы A1, лист 2 (5/5 PASS): `C:\Users\Admin\AppData\Local\Temp\gh2_neon33_qa\mobs_v10_3view_sheet_2.png`
