# NEON-7 · Аудит и Интеграция 3D-Пропов, Снос Сокета `lamp`, Синхронизация Людей (`0d810281`) и Верификация Мобов (`A1_MOB_PACK`)

- **Слот:** `NEON-7` (`Gemini 4 Neon`, 3D Art Architect)
- **Дата:** 2026-12-16
- **База репо:** `6621f9e8` (`origin/main` `2d1e18eb` + `0d810281` + `marko/main` `57e40f42` + `NEON-19` `b81f8399`)
- **Статус гейтов:**
  - `python assets/models/src/ingest_prop_glb.py --verify`: **`ALL CHECKS PASSED (0 errors)`** — **131/131** пропов, **0 запрещённых сокетов** (`muzzle`/`grip2`/`lamp`), **100% `RGBA A=0` (`ctype=6`, `256×256`)**
  - Слепой визуальный QA (`Blind Flash Art Critic`): **`16/16 PASS, 0/16 DEFECT`** (интегрированные CC0 + пересобранные пропы) + **`8/8 PASS, 0/8 DEFECT`** (8 индустриальных hero-пропов) = **`24/24 PASS`**
  - `gen_mesh_pack.judge_hands` (4 выпрямленные руки `0d810281`): **`PASS`** (`resident_m` зазор `0.317 м`, `resident_f` зазор `0.329 м`, `box_off=None`, торец `-0.640 м`)
  - `integrate_mobs.py --verify --repo C:\gigahrush2` (`Q7 RFC-22`): **`PASS`** (`10` мобов, `68` GLB, `10` слоёв атласа, `21,649` трисов)
  - Бюджет слоёв `body_atlas.ktx2`: `59` human look layers (с учётом `NEON-19`) + `131` prop models = **`190 / 255`** (запас **65 слоёв**; с `+10` мобами A1 = `200 / 255`)
- **Изоляция скоупа:** изменены ТОЛЬКО файлы внутри `assets/models/props/**`, `assets/models/src/**` и настоящий отчёт. `data/props.csv`, `data/items.csv`, `data/poses.csv`, `tools/`, `tests/`, `CMakeLists.txt`, `body_atlas.ktx2`, `mesh_pack_data.cpp` и 4 руки `0d810281` **НЕ ТРОНУТЫ**. `git add/commit/push/stash` не выполнялись.

---

## 1. Снос пустышки `lamp` из `assets/models/props/flashlight.glb` (`NEXT_SESSION.md:194-196`)

| Параметр | ДО | ПОСЛЕ |
|---|---|---|
| Узлы GLB | `flashlight` (`mesh: 0`, `children: [1]`), `lamp` (empty, `translation: [0, 0, 0.095]`) | **1 чистый узел** `flashlight` (`mesh: 0`, 0 children, 0 transform) |
| Геометрия | `580 tris`, `640 verts`, `origin = grip` | `580 tris`, `640 verts`, `origin = grip` (без изменений) |
| `glb_sha256` | `61301a1dc310499c65d5174d61da42503581c21393b2169f995879fcd35ceabf` | `bcd5350d4dbc1ef5aff5f06747026dffd48a769d86a357987ad046c8cdbad55b` |
| Носители `PROP_POINTS` во всём `assets/models/props/` | 1 (`flashlight`) | **0 / 131** |

Дополнительно укреплён `assets/models/src/ingest_prop_glb.py`:
- `--socket` теперь жёстко запрещён (`RuntimeError` со ссылкой на `NEXT_SESSION.md:194-196`);
- `--verify` теперь **краснеет** на любом `.glb` с непустым словарём дочерних сокетов (`muzzle`/`grip2`/`lamp`).

---

## 2. Беспощадный форензик-аудит 41 staged-пропа (`Docs/staged/props_3d/`, коммит `17c4ea6b`)

При проверке `Docs/staged/props_3d/` (слот A1, тикеты `GH2-0570..0610`) вскрыты **критические дефекты**, делающие прямой перенос в прод невозможным:

1. **Полное отсутствие всех 41 атласов (`0 PNG` в коммите `17c4ea6b`):** несмотря на сообщение коммита `"(41 GLB + atlases + provenance)"`, в `Docs/staged/props_3d/` не закоммичено ни одного `*_atlas.png` (и `0` встроенных изображений в GLB).
2. **33 из 41 пропа (`_pipeline/build_sources.py`) — голые процедурные примитивы без UV и AO:** `UV = (0.5, 0.5)`, заливка плоским `baseColorFactor`, фейковые/несуществующие URL в `PROVENANCE.csv` (`https://polyhaven.com/a/hessian_230`, `https://polyhaven.com/a/bandage_roll_authored`), 7 моделей с вырожденными треугольниками (`bucket` 28, `gas_analyzer` 40, `iv_stand` 20, `jar` 24, `meat_lump` 32, `surgical_lamp` 24, `vial` 20), 2 с вывернутыми нормалями (`ecm_rack` 36, `key_small` 6), коробки на 48–84 триса (`ammo_pack` 48, `butcher_block` 60, `armor_vest` 72, `book_block` 72, `fridge_zil` 72, `paper_sheet` 72, `medkit` 84, `military_locker_prop` 84).
3. **8 из 41 CC0 Poly Haven моделей сломаны масштабом, каскадной децимацией и плейсхолдер-атласами:**
   - У 4 из 8 (`air_compressor`, `archive_shelf`, `hand_truck`, `welding_unit`) стоял один и тот же `atlas_sha256` (`f7e032e5...`) и `src_sha256 == glb_sha256`;
   - `--uniform-fit` без `--ry 90` сжал `office_desk` до кукольных `0.36×0.75×0.30 м`, `archive_shelf` до `0.30×0.45×0.94 м`, `hand_truck` до `0.33×0.55×0.41 м`, `device_box` до `0.06×0.07×0.09 м`;
   - Для `exhaust_fan` был взят комнатный потолочный вентилятор `ceiling_fan` (`0.35×0.35×0.11 м`);
   - Повторный QEM (`cascade.py`) вывернул `36–113` нормалей (`air_compressor` 113, `welding_unit` 103, `hand_truck` 56, `device_box` 54, `archive_shelf` 36).

### 2.1. Что СПАСЕНО, ПЕРЕСОБРАНО и ИНТЕГРИРОВАНО в `assets/models/props/` (`24/24 PASS`)

Вместо таскания брака в прод мы:
1. **Пересобрали/переингестили 7 новых CC0/Blender пропов из `GH2-0587..0610`** (`+7` слоёв атласа) с правильной ориентацией, реальными 1K Poly Haven PBR текстурами + 3D BVH AO и строгими `256×256 RGBA A=0` атласами;
2. **Уничтожили ВСЕ 9 12-треугольных кубов-заглушек**, уже лежавших в `assets/models/props/` (`+0` слоёв атласа!);
3. **Интегрировали 5 апгрейдов существующих индустриальных hero-пропов (`+0` слоёв, оси выровнены под репо!) + 3 новых hero-пропа (`+3` слоя)** из проверенного NEON-7 пака (`8/8 PASS, 0/8 DEFECT`).

| № | ID | Класс | Действие | Источник / Лицензия | Трисы | Габарит движка `(X,Y,Z)` м | Слепой QA |
|---|---|---|---|---|---:|---|---|
| 1 | `office_desk` | Новый (`GH2-0590`) | CC0 re-ingest (`--ry 90`, Blender UV-decimate) | Poly Haven `metal_office_desk` (`CC0-1.0`, Ulan Cabanilla) | 819 | `1.50 × 0.78 × 0.78` | **PASS** (v2/v3) |
| 2 | `filing_cabinet` | Новый (`GH2-0591`) | CC0 re-ingest (`--ry 90`, Blender UV-decimate) | Poly Haven `drawer_cabinet` (`CC0-1.0`, Ulan Cabanilla) | 720 | `0.88 × 0.38 × 1.45` | **PASS** (v2/v3) |
| 3 | `archive_shelf` | Новый (`GH2-0592`) | CC0 re-ingest (`--ry 90`, Blender UV-decimate) | Poly Haven `worn_metal_rack` (`CC0-1.0`, Luca B) | 900 | `0.96 × 0.63 × 2.00` | **PASS** (v2/v3) |
| 4 | `welding_unit` | Новый (`GH2-0596`) | CC0 re-ingest (Blender UV-decimate) | Poly Haven `portable_welding_cart` (`CC0-1.0`, Georgii Gorbunov) | 849 | `0.55 × 0.70 × 1.32` | **PASS** (v2/v3) |
| 5 | `air_compressor` | Новый (`GH2-0610`) | Пересобран в Blender (СО-7Б: ресивер, 2 цил., мотор, колёса, ручка; 0 шрапнели) | Blender + Poly Haven `green_metal_rust` PBR + AO (`CC0-1.0+Orig`) | 1124 | `1.20 × 0.54 × 0.90` | **PASS** (v3) |
| 6 | `hand_truck` | Новый (`GH2-0595`) | Пересобран в Blender (2-колёсная тележка-рохля, лопата, 4 перекладины, колёса) | Blender + Poly Haven `blue_metal_plate` PBR + AO (`CC0-1.0+Orig`) | 584 | `0.61 × 0.56 × 1.12` | **PASS** (v3) |
| 7 | `exhaust_fan` | Новый (`GH2-0587`) | Пересобран в Blender (вытяжка ВО-06-300: кожух, 6 лопастей, мотор, решётка) | Blender + Poly Haven `metal_plate_02` PBR + AO (`CC0-1.0+Orig`) | 480 | `0.36 × 0.93 × 0.93` | **PASS** (v3) |
| 8 | `device_box` | Замена **12-tri куба** (`GH2-0580`) | CC0 re-ingest (`retro_multimeter` LOD0 без кабелей) | Poly Haven `retro_multimeter` (`CC0-1.0`, elli moeller) | 600 | `0.05 × 0.09 × 0.18` | **PASS** (v2/v3) |
| 9 | `armor_vest` | Замена **12-tri куба** (`GH2-0578`) | Пересобран в Blender (6Б2/6Б3: горловина, проймы, лямки, 4 подсумка, плиты) | Blender + Poly Haven `hessian_230` PBR + AO (`CC0-1.0+Orig`) | 528 | `0.23 × 0.36 × 0.50` | **PASS** (v3) |
| 10 | `book_block` | Замена **12-tri куба** (`GH2-0576`) | Пересобран в Blender (советский ГОСТ справочник: корешок с бинтами, блок страниц) | Blender + Poly Haven `hessian_230` PBR + AO (`CC0-1.0+Orig`) | 240 | `0.19 × 0.16 × 0.04` | **PASS** (v3) |
| 11 | `ammo_pack` | Замена **12-tri куба** (`GH2-0574`) | Пересобран в Blender (приоткрытая пачка 5.45×39, латунные патроны, бечёвка) | Blender + Poly Haven `hessian_230` PBR + AO (`CC0-1.0+Orig`) | 340 | `0.08 × 0.05 × 0.04` | **PASS** (v2/v3) |
| 12 | `medkit` | Замена **12-tri куба** (`GH2-0573`) | Пересобран в Blender (советская оранжевая аптечка с крестом, ручкой, защёлками) | Blender + Poly Haven `metal_plate_02` PBR + AO (`CC0-1.0+Orig`) | 132 | `0.20 × 0.13 × 0.06` | **PASS** (v2/v3) |
| 13 | `key_small` | Замена **12-tri куба** (`GH2-0577`) | Пересобран в Blender (кольцо, 2 ключа, латунная бирка) | Blender + Poly Haven `metal_plate_02` PBR + AO (`CC0-1.0+Orig`) | 248 | `0.08 × 0.04 × 0.01` | **PASS** (v2/v3) |
| 14 | `paper_sheet` | Замена **12-tri куба** (`GH2-0575`) | Пересобран в Blender (стопка ГОСТ листов, скрепка, красная печать) | Blender + Poly Haven `hessian_230` PBR + AO (`CC0-1.0+Orig`) | 60 | `0.15 × 0.11 × 0.02` | **PASS** (v2/v3) |
| 15 | `pill_pack` | Замена **12-tri куба** (`GH2-0571`) | Пересобран в Blender (блистер 2×5 с 10 объёмными 3D-капсулами) | Blender + Poly Haven `metal_plate_02` PBR + AO (`CC0-1.0+Orig`) | 668 | `0.09 × 0.06 × 0.01` | **PASS** (v2/v3) |
| 16 | `briquette` | Замена **12-tri куба** | Пересобран в Blender (брикет в крафт-обёртке с перевязкой крест-накрест) | Blender + Poly Haven `hessian_230` PBR + AO (`CC0-1.0+Orig`) | 108 | `0.14 × 0.09 × 0.04` | **PASS** (v2/v3) |
| 17 | `power_transformer` | Апгрейд Hero (`#13`) | Изоляторы с 5 юбками, рёбра радиатора, шильда ТМ-100/6 (Nano Banana), `--ry 90` | Poly Haven + Nano Banana + Blender AO (`CC0-1.0+Orig`) | 3492 | `1.60 × 1.07 × 1.97` | **PASS** (Hero v4) |
| 18 | `hospital_gurney` | Апгрейд Hero (`#12`) | Трубчатая рама, колёса, стойка капельницы, клеёнчатый матрас, `--ry 90` | Poly Haven + Nano Banana + Blender AO (`CC0-1.0+Orig`) | 1328 | `1.91 × 0.89 × 1.65` | **PASS** (Hero v4) |
| 19 | `autoclave` | Апгрейд Hero (`#12`) | Паровой барабан, штурвал-паук, латунные манометры, трубы | Poly Haven + Nano Banana + Blender AO (`CC0-1.0+Orig`) | 2256 | `1.06 × 1.01 × 1.46` | **PASS** (Hero v4) |
| 20 | `cable_drum` | Апгрейд Hero (`#2,#5,#13`) | Дощатые щёки, намотка кабеля, чёткий незеркальный трафарет `ГОСТ 5151 / КАБЕЛЬ 6кВ` | Poly Haven + Nano Banana + Blender AO (`CC0-1.0+Orig`) | 1964 | `1.56 × 0.85 × 1.13` | **PASS** (Hero v4) |
| 21 | `mine_cart` | Апгрейд Hero (`#2,#14`) | Клёпаный кузов, полые 6-спицевые рельсовые колёса, буферы, `--ry 90` | Poly Haven + Nano Banana + Blender AO (`CC0-1.0+Orig`) | 2972 | `1.84 × 0.97 × 1.17` | **PASS** (Hero v4) |
| 22 | `boiler_control_cabinet` | Новый Hero (`#7`) | Шкаф КИПиА с красными маховиками и панелью `МПа / ПАР` (Nano Banana) | Poly Haven + Nano Banana + Blender AO (`CC0-1.0+Orig`) | 2440 | `0.64 × 1.31 × 1.89` | **PASS** (Hero v4) |
| 23 | `airlock_console` | Новый Hero (`#-2,#1`) | Гермошлюзовая консоль БЩУ с ЭЛТ и панелью `АЗ-5 / ГЕРМОШЛЮЗ` (Nano Banana) | Poly Haven + Nano Banana + Blender AO (`CC0-1.0+Orig`) | 1500 | `0.93 × 1.64 × 1.49` | **PASS** (Hero v4) |
| 24 | `diesel_generator` | Новый Hero (`#7,#-1,#6`) | 6-цилиндровый дизель-генератор с рамой, глушителем и щитом | Poly Haven + Nano Banana + Blender AO (`CC0-1.0+Orig`) | 1656 | `0.95 × 1.86 × 1.51` | **PASS** (Hero v4) |

> **Замечание по 7 оставшимся в `assets/models/props/` процедурным моделям (`bandage_roll`, `bucket`, `cash_register`, `ecm_rack`, `jar`, `meat_lump`, `military_locker_prop`, `vial`):** они уже находятся в `assets/models/props/` (с рабочими `RGBA A=0` атласами в репо), а версии в `Docs/staged/props_3d/` либо хуже по полигонажу/качеству (`military_locker_prop` 84 vs 132, `bucket` 28 deg, `jar` 24 deg, `meat_lump` 32 deg, `vial` 20 deg, `ecm_rack` 36 flipped), либо без атласов — оставлены рабочие репо-версии.

### 2.2. Отбракованные 18 новых процедурных коробок из `Docs/staged/props_3d/` (НЕ перенесены в прод)

| ID | Тикет | Трисы | Причины жёсткой отбраковки |
|---|---|---:|---|
| `butcher_block` | GH2-0602 | 60 | Отсутствует `*_atlas.png`; 5 плоских кубов (`UV=0.5`), 0 AO, фейк URL `hessian_230` |
| `fridge_zil` | GH2-0589 | 72 | Отсутствует `*_atlas.png`; 6 плоских кубов без скругления легендарного ЗИЛ-Москва |
| `station_booth` | GH2-0606 | 112 | Отсутствует `*_atlas.png`; примитивный ящик без текстур/приборов/AO |
| `metro_turnstile` | GH2-0605 | 116 | Отсутствует `*_atlas.png`; плоские кубы вместо корпуса АКП-73 с оптикой и монетоприёмником |
| `market_stall` | GH2-0593 | 144 | Отсутствует `*_atlas.png`; плоская коробка-прилавок, `UV=0.5`, 0 AO |
| `rail_buffer` | GH2-0604 | 168 | Отсутствует `*_atlas.png`; примитивные параллелепипеды без текстур/AO |
| `iv_stand` | GH2-0600 | 204 | Отсутствует `*_atlas.png`; 20 вырожденных трисов (`deg=20`), `UV=0.5`, 0 AO |
| `hanging_scale` | GH2-0603 | 236 | Отсутствует `*_atlas.png`; нет текстуры шкалы, `UV=0.5`, 0 AO |
| `gas_analyzer` | GH2-0597 | 256 | Отсутствует `*_atlas.png`; 40 вырожденных трисов (`deg=40`), `UV=0.5`, 0 AO |
| `hydro_rack` | GH2-0609 | 256 | Отсутствует `*_atlas.png`; плоские полки без фитоламп/лотков/AO |
| `market_scale` | GH2-0594 | 264 | Отсутствует `*_atlas.png`; нет циферблата советских весов «Тюмень», `UV=0.5` |
| `surgical_lamp` | GH2-0599 | 284 | Отсутствует `*_atlas.png`; 24 вырожденных триса (`deg=24`), `UV=0.5`, 0 AO |
| `sump_pump` | GH2-0608 | 312 | Отсутствует `*_atlas.png`; примитивные цилиндры, `UV=0.5`, 0 AO |
| `tape_drive` | GH2-0586 | 372 | Отсутствует `*_atlas.png`; нет бобин/панели ЕС-5017, `UV=0.5`, 0 AO |
| `decon_shower` | GH2-0598 | 412 | Отсутствует `*_atlas.png`; голые цилиндры без ржавчины/лейки/AO |
| `hv_busbar` | GH2-0588 | 492 | Отсутствует `*_atlas.png`; плоские цилиндры без ребристых изоляторов/шин |
| `gauge_column` | GH2-0607 | 500 | Отсутствует `*_atlas.png`; заменяется нашим hero-пропом `boiler_control_cabinet` (PASS) |
| `meat_hook_rack` | GH2-0601 | 544 | Отсутствует `*_atlas.png`; `UV=0.5`, 0 AO, фейк URL `hessian_230` |

### 2.3. Валидированный фрагмент патча `data/props.csv` (применить L1 ПОСЛЕ снятия заморозки `П3 Ш3а`)

Сам `data/props.csv` **НЕ тронут**. После снятия заморозки `П3 Ш3а` L1 может применить ровно эти строки (обязательно с пустыми `size_x_m,size_y_m,size_z_m`, габарит возьмёт `gen_prop_table.py` из `.glb`):

```csv
# 1) Перевод 9 обновлённых пропов (12-tri кубы -> AAA модели) с Box/CylinderZ на Model:
ammo_pack,Патроны,Model,RagdollRoll,plastic,300,,,,
armor_vest,Бронежилет,Model,RagdollRoll,cloth,4200,,,,
book_block,Справочник,Model,RagdollRoll,paper,600,,,,
briquette,Брикет,Model,RagdollRoll,paper,350,,,,
device_box,Прибор,Model,RagdollRoll,plastic,450,,,,
key_small,Ключи,Model,RagdollRoll,steel,50,,,,
medkit,Аптечка,Model,RagdollRoll,plastic,180,,,,
paper_sheet,Лист,Model,RagdollRoll,paper,5,,,,
pill_pack,Пачка,Model,RagdollRoll,plastic,120,,,,

# 2) Хвостовое добавление 10 новых проверенных пропов (7 спасённых A1 + 3 hero NEON-7):
office_desk,Стол канцелярский,Model,SimpleFall,steel,54000,,,,
filing_cabinet,Картотека,Model,SimpleFall,steel,48000,,,,
archive_shelf,Стеллаж архива,Model,SimpleFall,steel,61000,,,,
hand_truck,Рохля,Model,SimpleFall,steel,29000,,,,
welding_unit,Сварочник ТДМ,Model,SimpleFall,steel,47000,,,,
exhaust_fan,Вытяжка,Model,SimpleFall,steel,5200,,,,
air_compressor,Компрессор СО-7Б,Model,SimpleFall,steel,78000,,,,
boiler_control_cabinet,Шкаф КИПиА,Model,SimpleFall,steel,92000,,,,
airlock_console,Пульт БЩУ,Model,SimpleFall,steel,145000,,,,
diesel_generator,Дизель-генератор,Model,SimpleFall,steel,320000,,,,
```

---

## 3. 3D-Люди (`0d810281`), Головные Уборы и Силуэты Мобов (`A1_MOB_PACK` / `Q7 RFC-22`)

### 3.1. Проверка актуальных 3D-людей в `assets/models/resident_{m,f}/` (фикс рук `0d810281` СОХРАНЁН!)
- Все 4 выпрямленные руки из коммита Жирняка `0d810281` (`resident_m/arm_{l,r}.glb`, `resident_f/arm_{l,r}.glb`) **НЕ перетёрты и полностью валидны**:
  - `resident_m/arm_l`: `min=[-0.099, -0.640, -0.071]`, `hand_ctr=[0.0358, 0.1581, -0.0587]`, `box_off=None`
  - `resident_m/arm_r`: `min=[-0.054, -0.640, -0.073]`, `hand_ctr=[0.0223, -0.1584, -0.0580]`, `box_off=None`
  - `resident_f/arm_l`: `min=[-0.099, -0.640, -0.065]`, `hand_ctr=[0.0258, 0.1655, -0.0596]`, `box_off=None`
  - `resident_f/arm_r`: `min=[-0.054, -0.640, -0.064]`, `hand_ctr=[0.0213, -0.1635, -0.0581]`, `box_off=None`
  - **`gen_mesh_pack.judge_hands`:** `кисть у гнезда — частей с гнездом 4; resident_f зазор пары 0.329 м; resident_m зазор пары 0.317 м` (строго внутри `[0.10, 0.40]`, зеркальность `<= 0.01 м`).
- **Синхронизация `assets/models/src/ingest_body_glb.py`:** в `0d810281` в `pose_makehuman` были выпрямлены `splay=0.0` и `l_tgt=(0,0,-1)`, но при экспорте не было нормировки длины кисти до `-0.640`. Добавлена детерминированная нормировка `arm_l`/`arm_r` до торца `-0.640 м` при экспорте, чтобы любая будущая перегенерация людей не ломала стену `judge_hands`.

### 3.2. Головные уборы и staged-ремастер людей NEON-7
- В текущем дереве `assets/models/resident_{m,f}/` стоят 3D-уборы: `head_ushanka` (`660 tris`), `head_gasmask` (`510 tris`), `head_cap` (`620 tris`), `head_bun` (`690 tris`), `head_platok` (`678 tris`), `head_kerchief` (`678 tris`).
- В отдельном staging-паке **`C:\Users\Admin\AppData\Local\Temp\gh2_neon7_3d_hero_staged\humans\`** готов высокодетальный ремастер людей + **новый стальной шлем СШ-68 (`head_helmet` / `m_helmet`)** + ИП-4 с гофрошлангом + 3D-сапоги Poly Haven CC0 (`rubber_boots`) + пояс с пряжкой:
  - По слепому QA v8: **`9/9` голов PASS** (`head_m`, `head_round`, `head_ushanka`, `head_gasmask`, `head_helmet`, `head_cap`, `head_f`, `head_bun`, `head_platok`) + **`Тело` PASS** (`10/11 PASS`; единственное замечание — залом правого плеча при экстремальном шаге `±42°` в `joints_stress` ф.1, плюс перед влитием в репо руки staging-пака должны пройти ту же нормировку `-0.640` под `0d810281` — поэтому в текущем проходе staging-люди в `assets/models/resident_*` **НЕ вливались**, чтобы не сломать `0d810281` и `looks.csv`).

### 3.3. Верификация 3D-силуэтов мобов (`A1_MOB_PACK` / закрытие Windows-пробела `Q7 RFC-22`)
В `wave1_Q7_rfc_22_mob_3d_silhouettes_integration.md` слот Q7 (на Linux) не смог верифицировать Windows staging-пак `%TEMP%\gh2_mob_silhouettes_staged\`. **Проверка выполнена нами на Windows:**
```
python C:\Users\Admin\AppData\Local\Temp\gh2_mob_silhouettes_staged\integrate_mobs.py --verify --repo C:\gigahrush2
→ [integrate_mobs --verify] PASS: 10 mobs, 68 GLBs, 10 atlas layers (256x256 slot=0), 21649 tris, 28004 verts | engine body layers 45 -> 55 (<=255 headroom OK)
```
**Чеклист интеграции мобов (ждёт слова владельца на 4 правки `core`):**
1. `integrate_mobs.py --apply --repo C:\gigahrush2` (`68` GLB, `10` атласов `256×256`, `PROVENANCE_MOBS.csv`);
2. 4 правки ядра (`core`): колонка `silhouette` в `mobs.csv` + `gen_mob_table.py`, значения `FormId` (`Hunched, Quadruped, Crawler, Eye, Automaton, Hulk`), переключение `mob_spawn.cpp:171-172` с `FormId::Humanoid` на `MobDef::silhouette`;
3. Двойной прогон `gen_prop_form_table.py` ×2 и `gen_mesh_pack.py` ×2 на побайтную идентичность + `11/11 ctest` (включая `suite_props_game.inl` 8 golden-записей). С учётом `NEON-19` и наших `+10` новых пропов общий бюджет атласа составит `190 + 10 = 200 / 255` (**55 слоёв запаса**).

---

## 4. Команда для единого прохода L1 после приёмки (`gen_mesh_pack.py`)

Все 131 проп в `assets/models/props/` прошли `python assets/models/src/ingest_prop_glb.py --verify` (`0 errors, 0 forbidden sockets`).
После приёмки слотов `NEON-7` и `NEON-19` L1 запускает единый реген:
```powershell
python assets/models/src/ingest_prop_glb.py --verify
python tools/gen_mesh_pack.py
python tools/gen_prop_table.py
```
(и при снятии заморозки `П3 Ш3а` применяет фрагмент патча §2.3 к `data/props.csv`).
