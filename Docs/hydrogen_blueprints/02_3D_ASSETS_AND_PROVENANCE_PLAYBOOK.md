> **ЗАКОН ЯДРА — ПРОЧТИ ДО ЭТОГО ФАЙЛА** (вставка по слову владельца Jirnyak, 2026-12-14). Полный текст
> с примерами и строгими обоснованиями — `Docs/00_CORE_LAW_READ_FIRST.md`; выше него — только `AGENTS.md`.
> Коротко: ядро — язык, минимальный базис ортогональных агностичных систем; механики — теоремы на этом
> языке. Весь код игры, контент и системы говорят с миром только словами ядра. Повтор кода в модулях —
> благо; две системы ядра, делающие похожее, — брак, слить. Обход языка — запись материи мимо `put_*`,
> вопросы к реестру из модуля, своя система рядом с ядром, заплатка под вид — запрещён: ядро должно знать
> о себе всё. Держит компилятор: остановила сборка — не обходи, спроси владельца, какого слова не хватает.
> Правила этого файла, которые расходятся с `AGENTS.md`, недействительны.

# 02. ПЛЕЙБУК ГИДРОГЕНА: 3D-АССЕТЫ, `ingest_prop_glb.py` И `PROVENANCE.csv` (GigaHrush 2)

> **Аудитория:** агент-исполнитель («Гидроген»), выполняющий импорт, переприём, апгрейд и верификацию 3D-моделей пропов (`assets/models/props/*.glb`, `*_atlas.png`, `PROVENANCE.csv`).
> **База верификации:** исходно `main` (`f52c470e`); **актуализация `2026-12-16` (`d0d4758d`):** контракт сокетов `muzzle`/`grip2`/`lamp` **СНЯТ** владельцем (`NEXT_SESSION.md` + `marko-wave-2026-12-15.md` §3.1 — `--socket` в новых моделях НЕ использовать!), а `data/props.csv` (кроме хвоста) заморожен на `П3 → П4а`. Примитивы в коде разрешены только для физ-стендов (`wood_ball`, `heavy_box`).

---

## 1. УСТРОЙСТВО ПОЧИНЕННОГО КОНВЕЙЕРА `assets/models/src/ingest_prop_glb.py`

Движок **НЕ читает** произвольные `.glb`/`.blend` в рантайме (`CANON S28.5`). Единственная дверь импорта CC0-моделей — `assets/models/src/ingest_prop_glb.py`, который подготавливает пару `<id>.glb` + `<id>_atlas.png` и регистрирует её в `assets/models/props/PROVENANCE.csv`.

### 1.1. Оси координат и контракты формата
- **Перевод осей (`write_glb`, `ingest_one`):**
  - Движок: `(X_fwd, Y_left, Z_up)` — в метрах.
  - glTF 2.0: `(X = Y_left, Y = Z_up, Z = X_fwd)`.
  - Все аргументы CLI (`--fit-box EX,EY,EZ`, `--pivot-frac FX,FY,FZ`, `--socket NAME=EX,EY,EZ`) задаются **в системе координат движка**, а скрипт сам переводит их в glTF!
- **Атлас `<id>_atlas.png`:** строго `256×256`, 8-bit non-interlaced RGBA (`png_ctype=6`), **альфа-канал `A = 0` в каждом пикселе** (слот 0 палитры «как нарисовано» — `gen_mesh_pack.py` пакует его в `data/textures/body_atlas.ktx2`).
- **Центр стоячих пропов vs хват ручных предметов:**
  - Любой стоячий/настенный проп (не входящий в `GRIP_PROPS`) обязан иметь `center == (0, 0, 0)` с точностью `1e-5` (`--origin center` по умолчанию), иначе `--verify` падает с `standing prop center not zeroed`.
  - Ручные предметы (`GRIP_PROPS = {ak47, makarov, flashlight, knife, crowbar, axe, hammer, wrench, rebar}`) имеют начало координат в точке **хвата руки** (через `--pivot-frac FX,FY,FZ`), рабочий конец вдоль `+X_fwd` движка (`+Z` glTF).
- **Обязательные сокеты (`PROP_POINTS = ("muzzle", "grip2", "lamp")`):**
  - `ak47`: **`muzzle`** и **`grip2`** (обязательны в `REQUIRED_SOCKETS`);
  - `makarov`: **`muzzle`** (обязателен);
  - `flashlight`: **`lamp`** (обязателен).
- **Контракт `data/props.csv`:**
  - Шапка заперта гейтом `tools/check_source_rules.cmake:530` (SHA-256 `bc252488c5409d71f3ab8f0c30fdce90d85ee8076e907cdb9a71b60abc077461`):
    `id,name,shape,fall_mode,mat,mass_g,size_x_m,size_y_m,size_z_m,fill_mat,fill_kg`
  - У любой строки с `shape=Model` ячейки `size_x_m,size_y_m,size_z_m` **ОБЯЗАНЫ быть пустыми** — габарит в миллиметрах выводит `tools/gen_prop_table.py` прямо из `.glb`! При переводе примитива (`Box`/`CylinderZ`/`Sphere`) на `Model` эти три ячейки нужно очистить.

### 1.2. Как работает починенный QEM-дециматор (почему больше нет «висящего дульного тормоза» и «ствола-шипа»)
В `_qem_pass()` (`ingest_prop_glb.py:416-721`) внедрены **4 математические защиты**, которые Гидрогену нельзя ломать:
1. **Условие Хоппе (Hoppe Link Condition, стр. 540–550):** перед схлопыванием ребра `(s1, s2)` проверяется `N(s1) ∩ N(s2) == opp_set`. Запрещает пережимать узкие трубчатые перешейки (ствол АК-47 → дульный тормоз, затвор ПМ) в оторванные островки. Дополнительно (стр. 538) запрещено схлопывать внутреннее ребро, соединяющее две открытые границы (укорачивание/отрыв открытых труб).
2. **Регуляризация Тихонова (Tikhonov-regularized quadric solve, стр. 586–599):** вместо наивного `det(A) == 0 -> p_mid`, схлопывающего цилиндрические стволы внутрь, решается система `(A + I * tr(A) * 1e-5) * dp = -(A * p_mid + b)` — цилиндрические квадрики ранга 2 сохраняют честный диаметр ствола.
3. **Защита торцов и острых кромок `>= 75°` (стр. 517–521):** при `dot(n1, n2) < 0.25` вес плоскости складки `Kc` умножается на `4.0`, удерживая ступеньки стволов и рамок без обкрадывания гладких участков.
4. **Двухпроходный шовный дециматор (`decimate_qem`, стр. 716–721):** сначала `strict_seams=True` (не трогает UV-швы), и только если бюджет `--max-tris` не достигнут — мягкий проход `strict_seams=False`.

### 1.3. Справочник всех ключевых флагов `ingest_prop_glb.py`

| Флаг | Назначение | Когда применять |
|---|---|---|
| `--input <path>` | Входной CC0 `.glb` или `.gltf` | Всегда при импорте (сырьё хранить локально, **НЕ коммитить** в git!) |
| `--prop-id <id>` | ID строки в `data/props.csv` (`[a-z0-9_]+`) | Всегда при импорте |
| `--rx` / `--ry` / `--rz <deg>` | Поворот до подгонки габарита | Выравнивание фронта/ствола по осям движка |
| `--fit-box EX,EY,EZ` | Вписать AABB в габарит движка (м) | Всегда, чтобы проп совпадал с физикой мира |
| `--uniform-fit` | Сохранять пропорции при `--fit-box` | Оружие, бочки, лампы, инструмент (не плющит цилиндры) |
| `--pivot-frac FX,FY,FZ` | Точка опоры в долях AABB движка | Для `GRIP_PROPS` (хват рукояти) |
| `--origin center\|bottom\|keep` | Сдвиг центра (по умолчанию `center`) | Для стоячих пропов всегда `center` |
| `--max-tris <N>` | Потолок треугольников (по умолч. `1500`) | Мелочь `500–700`, мебель/бочки `650–950`, FPS-стволы `1300–1450` |
| `--include-node <name>` | Фильтр узлов glTF (повторяемый) | Когда в исходнике лежат лишние патроны/тени/сцены (пример: `makarov`) |
| `--socket NAME=EX,EY,EZ` | Пустышка-сокет (`muzzle`, `grip2`, `lamp`) | Обязательно для `ak47`, `makarov`, `flashlight` |
| `--atlas-gamma <g>` | Степенная коррекция яркости RGB (`<1` осветляет) | Тёмные Poly Haven текстуры (`bare_bulb` `0.68`, `sofa` `0.58`) |
| `--simplify-wire-slab` | Замена сверхплотных (`>15k` тр.) тонких сетчатых плит на чистый стальной дек 12 тр. до QEM | Металлические сетки/койки (`bed_cot` с `old_bed_frame`) |
| `--detail-atlas <preset>` | Советское старение/детализация атласа | 10 пресетов: `medicine_cabinet`, `makarov`, `acid_barrel`, `bed_cot` *(in-place)*; `sink`, `toilet_pan`, `grenade`, `foam_grenade_6p10`, `water_valve`, `ak47` *(clustered UV)* |
| `--source/--asset-id/--url/--license/--author` | Поля лицензии `PROVENANCE.csv` | Всегда заполнять (`CC0-1.0`!) или класть рядом `source_meta.json` |
| `--verify` | Полная проверка всех 43 моделей, SHA-256, PNG, UV, нормалей, сокетов и `props.csv` | **ОБЯЗАТЕЛЬНО** после любого импорта |

> **Запись `ingest_args`:** скрипт **автоматически** собирает все переданные флаги в последнюю колонку `ingest_args` файла `assets/models/props/PROVENANCE.csv` (`ingest_prop_glb.py:1488-1532`). Никогда не правь `glb_sha256`, `atlas_sha256` или `tris` в `PROVENANCE.csv` руками!

---

## 2. ПОЛНЫЙ АУДИТ ВСЕХ 51 ПРОПА `data/props.csv` (43 `Model` + 8 ПРИМИТИВОВ)

### 2.1. Сводка живого состояния (из `--verify` и `data/props.csv`)
- **Всего строк в `data/props.csv`:** **51**
- **`shape = Model` (загружены в `gen_mesh_pack`):** **43** (`40` CC0 в `PROVENANCE.csv` + **`3` legacy-procedural** без `PROVENANCE.csv`)
- **Примитивы (`Box` / `CylinderZ` / `Sphere`, без `.glb`):** **8**
- **Заполненность `ingest_args` в `PROVENANCE.csv`:** заполнено **9 / 40** (`acid_barrel`, `ak47`, `bare_bulb`, `bed_cot`, `lab_bench`, `makarov`, `medicine_cabinet`, `sofa`, `water_barrel`), пусто у **31 / 40** (технический долг воспроизводимости).

### 2.2. Полная таблица всех 43 `shape=Model` пропов

| № | `id` | `mat` / `fill` | `mass_g` | `tris` | `size_m` (`X, Y, Z`) | Источник / Статус | Сокеты / `center` | Вердикт для Гидрогена |
|---|---|---|---:|---:|---|---|---|---|
| 1 | `acid_barrel` | `plastic` / `acid 256` | 276000 | 750 | `0.485, 0.481, 0.880` | CC0 `Barrel_02` (`ingest_args` OK) | `center=0` | OK (пресет `acid_barrel`) |
| 2 | `acid_canister` | `plastic` / `acid 25.6` | 27000 | 650 | `0.300, 0.220, 0.396` | CC0 `plastic_jerrycan` *(нет `ingest_args`)* | `center=0` | Дописать `ingest_args` при ре-ингесте |
| 3 | `ak47` | `pipe_metal` | 4300 | 1349 | `0.889, 0.083, 0.330` | CC0 `xrJfQgAuDL` (`ingest_args` OK) | `center=(0.1511,0,-0.0165)`, `grip2=(0.33,0,0.06)`, `muzzle=(0.596,0,0.075)` | OK (перепринят Хоппе+Тихонов) |
| 4 | `axe` | `pipe_metal` | 1200 | 550 | `0.500, 0.036, 0.169` | CC0 `wooden_axe` *(нет `ingest_args`)* | `center=(0.16,0,-0.0084)` | OK, дописать `ingest_args` |
| 5 | `bare_bulb` | `glass` | 300 | 549 | `0.118, 0.119, 0.201` | CC0 `lightbulb_01` (`ingest_args` OK) | `center=0` | OK (`--atlas-gamma 0.68`) |
| 6 | `bed_cot` | `tin` | 40000 | 950 | `1.898, 0.860, 0.905` | CC0 `old_bed_frame` (`ingest_args` OK) | `center=0` | OK (`--simplify-wire-slab` + `bed_cot`) |
| 7 | `bench` | `wood` | 32000 | 630 | `1.500, 0.520, 0.850` | CC0 `painted_wooden_bench` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 8 | `bundle` | `fabric` | 1000 | **124** | `0.250, 0.140, 0.120` | CC0 Kenney `bedroll-packed` *(нет `ingest_args`)* | `center=0` | **АПГРЕЙД P2:** слабый силуэт (124 тр., общий меш мелочи!) |
| 9 | `concrete_breaker_grenade` | `pipe_metal` / `tnt 0.07` | 700 | 550 | `0.068, 0.068, 0.320` | CC0 `stick_grenade` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 10 | `crowbar` | `pipe_metal` | 2500 | 500 | `0.720, 0.052, 0.165` | CC0 `crowbar_01` *(нет `ingest_args`)* | `center=(0.1728,0,0)` | OK, дописать `ingest_args` |
| 11 | `electrical_shield` | `tin` | 25000 | 749 | `0.577, 0.279, 0.918` | CC0 `utility_box_01` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 12 | `flashlight` | `tin` | 350 | 580 | `0.189, 0.083, 0.045` | CC0 `small_plastic_torch` *(нет `ingest_args`)* | `center=0`, `lamp=(0.095,0,0)` | OK, дописать `ingest_args` |
| 13 | `flood_lamp` | `tin` | 6000 | 650 | `0.500, 0.217, 0.249` | CC0 `industrial_wall_lamp` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 14 | `foam_grenade_6p10` | `tin` / `tnt 0.012` | 500 | 600 | `0.077, 0.063, 0.160` | CC0 Kenney `grenadeSmoke` *(нет `ingest_args`)* | `center=0` | OK (пресет `foam_grenade_6p10`), дописать `ingest_args` |
| 15 | `fuel_barrel` | `tin` / `fuel 160` | 170000 | 749 | `0.564, 0.563, 0.879` | CC0 `Barrel_01` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 16 | `fuel_canister` | `tin` / `fuel 16` | 20000 | 649 | `0.350, 0.171, 0.455` | CC0 `metal_jerrycan` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 17 | `gas_cylinder` | `pipe_metal` / `methane 5` | 60000 | 899 | `0.309, 0.319, 0.799` | CC0 `propane_tank` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 18 | `grenade` | `pipe_metal` / `tnt 0.06` | 600 | 548 | `0.079, 0.070, 0.120` | CC0 Kenney `grenade` *(нет `ingest_args`)* | `center=0` | OK (пресет `grenade`), дописать `ingest_args` |
| 19 | `hammer` | `pipe_metal` | 900 | 500 | `0.340, 0.027, 0.112` | CC0 `cross_pein_hammer` *(нет `ingest_args`)* | `center=(0.0849,0,0.0045)` | OK, дописать `ingest_args` |
| 20 | `kitchen_stove` | `tin` | 80000 | 847 | `0.699, 0.597, 0.899` | CC0 `electric_stove` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 21 | `kitchen_table` | `wood` | 25000 | **196** | `1.134, 0.706, 0.800` | CC0 `wooden_table_02` *(нет `ingest_args`)* | `center=0` | **АПГРЕЙД P3:** простая сетка (196 тр.), можно сменить на более фактурный советский стол |
| 22 | `knife` | `pipe_metal` | 250 | 499 | `0.290, 0.021, 0.039` | CC0 `fish_knife` *(нет `ingest_args`)* | `center=(0.0812,0,0)` | OK, дописать `ingest_args` |
| 23 | `lab_bench` | `wood` | 90000 | 952 | `1.600, 0.750, 0.880` | CC0 `WoodenTable_01` (`ingest_args` OK) | `center=0` | OK (советское дерево, совпадает с `mat=wood`) |
| 24 | `lift_button` | `plastic` | 800 | **18** | `0.180, 0.060, 0.260` | CC0 Kenney `wall-switch` *(нет `ingest_args`)* | `center=0` | **АПГРЕЙД P2:** 18 тр. примитивная коробка на всех лифтах! |
| 25 | `lift_panel` | `tin` | 2500 | **86** | `0.340, 0.140, 0.450` | CC0 Kenney `display-wall` *(нет `ingest_args`)* | `center=0` | **АПГРЕЙД P2:** 86 тр. плоская панель внутри кабины лифта |
| 26 | `makarov` | `pipe_metal` | 730 | 1449 | `0.183, 0.031, 0.109` | CC0 `service_pistol` (`ingest_args` OK) | `center=(0.053,0,0.0174)`, `muzzle=(0.144,0,0.06)` | OK (перепринят Хоппе+Тихонов, 4 узла + `makarov`) |
| 27 | `medicine_cabinet` | `tin` | 18000 | 700 | `0.550, 0.159, 0.449` | CC0 `medical_box` (`ingest_args` OK) | `center=0` | OK (кириллица `АПТЕЧКА` + красный крест) |
| 28 | `napalm_canister` | `tin` / `napalm 18` | 22000 | 649 | `0.341, 0.162, 0.473` | CC0 `metal_jerrycan_green` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 29 | `notice_board` | `wood` | 15000 | 700 | `1.200, 0.080, 0.850` | CC0 `hanging_picture_frame_02` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 30 | `padic_stair_bulb` | `glass` | 300 | 850 | `0.120, 0.120, 0.180` | CC0 `pull_chain_light_socket` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 31 | **`rebar`** | `rust` | 2000 | **80** | `0.900, 0.090, 0.079` | **LEGACY-PROCEDURAL** (`ctype=2`, нет в `PROVENANCE`) | `center=(0.32,-0.0039,0.0076)` | **АПГРЕЙД P1:** процедурный стержень (80 тр., `rebar.blend`) → CC0 арматура с рёбрами! |
| 32 | `sink` | `ceramic` | 20000 | **316** | `0.550, 0.450, 0.850` | CC0 Kenney `bathroomSink` *(нет `ingest_args`)* | `center=0` | **АПГРЕЙД P2:** угловатый Kenney-силуэт → советская фаянсовая раковина CC0 |
| 33 | `sofa` | `fabric` | 60000 | 850 | `1.811, 0.818, 0.712` | CC0 `sofa_02` (`ingest_args` OK) | `center=0` | OK (`--atlas-gamma 0.58`) |
| 34 | `street_lamp` | `tin` | 2000 | 650 | `0.260, 0.205, 0.350` | CC0 `security_light` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 35 | **`supply_crate`** | `wood` | 30000 | **636** | `1.080, 1.080, 0.880` | **LEGACY-PROCEDURAL** (`ctype=2`, нет в `PROVENANCE`) | `center=0` | **АПГРЕЙД P1:** нет в `PROVENANCE.csv`, `ctype=2` → CC0 армейский/складской ящик! |
| 36 | **`terminal`** | `plastic` | 45000 | **610** | `0.880, 0.480, 1.380` | **LEGACY-PROCEDURAL** (`ctype=2`, нет в `PROVENANCE`) | `center=0` | **АПГРЕЙД P1:** нет в `PROVENANCE.csv`, `ctype=2` → CC0 ретро-терминал ЭВМ! |
| 37 | `toilet_pan` | `ceramic` | 35000 | **230** | `0.400, 0.520, 0.720` | CC0 Kenney `toilet` *(нет `ingest_args`)* | `center=0` | **АПГРЕЙД P2:** угловатый Kenney-силуэт → советский унитаз CC0 |
| 38 | `toxic_canister` | `pipe_metal` / `toxic_gas 1.5` | 12000 | 750 | `0.273, 0.270, 0.650` | CC0 `small_lpg_tank` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 39 | `water_barrel` | `tin` / `water 200` | 210000 | 798 | `0.593, 0.582, 0.867` | CC0 `barrel_03` (`ingest_args` OK) | `center=0` | OK (металл, разведена с `acid_barrel`) |
| 40 | `water_valve` | `pipe_metal` | 8000 | 456 | `0.177, 0.177, 0.180` | CC0 Kenney `pipe-large-valve` *(нет `ingest_args`)* | `center=0` | **АПГРЕЙД P3:** можно заменить на высокодетальный чугунный вентиль CC0 |
| 41 | `wood_box` | `wood` | 25000 | 750 | `0.838, 0.381, 0.333` | CC0 `wooden_crate_02` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 42 | `workbench` | `wood` | 120000 | 849 | `1.526, 0.662, 0.955` | CC0 `WoodenTable_03` *(нет `ingest_args`)* | `center=0` | OK, дописать `ingest_args` |
| 43 | `wrench` | `pipe_metal` | 1100 | 500 | `0.279, 0.018, 0.047` | CC0 `combination_wrench` *(нет `ingest_args`)* | `center=(0.0363,0,0)` | OK, дописать `ingest_args` |

### 2.3. Полная таблица всех 8 примитивных пропов (`shape != Model` в `data/props.csv`)

| № | `id` | `name` | Текущая `shape` | `mat` / `fill` | `mass_g` | Габарит `size_x/y/z_m` | Приоритет апгрейда на CC0 `Model` |
|---|---|---|---|---|---:|---|---|
| 44 | **`lathe`** | Станок | `Box` | `pipe_metal` | 300000 | `1.4, 0.8, 1.3` | **P1 (#1):** токарный/фрезерный станок в цехах — сейчас голый серый куб! |
| 45 | **`radiator`** | Батарея отопления | `Box` | `pipe_metal` / `water 10` | 65000 | `1.0, 0.16, 0.6` | **P1 (#2):** чугунная секционная батарея — стоит в каждом жилом/тех-блоке! |
| 46 | **`drinking_fountain`** | Питьевой фонтанчик | `Box` | `tin` / `water 8` | 45000 | `0.45, 0.45, 1.0` | **P1 (#3):** питьевой фонтанчик в холлах и цехах — сейчас куб! |
| 47 | `breach_charge` | Пробивной заряд | `Box` | `tin` / `tnt 0.087` | 2000 | `0.18, 0.12, 0.06` | **P2:** подрывной заряд с детонатором CC0 |
| 48 | `chest_failsafe_charge` | Фугасный нагрудный заряд | `Box` | `pipe_metal` / `tnt 0.117` | 1500 | `0.16, 0.14, 0.07` | **P2:** сапёрная коробка заряда CC0 |
| 49 | `blood_blob` | Кровавый сгусток | `CylinderZ` | `flesh` / `blood 30` | 40000 | `0.5, 0.5, 0.45` | P3 (органический меш или оставить `CylinderZ`) |
| 50 | `steel_ball` | Стальной шар | `Sphere` | `pipe_metal` | 96000 | `0.7, 0.7, 0.7` | **НЕ ТРОГАТЬ** (идеальный шар) |
| 51 | `psi_clot` | Сгусток | `Sphere` | `flesh` | 100 | `0.12, 0.12, 0.12` | **НЕ ТРОГАТЬ** (снаряд-сфера) |

---

## 3. ПОШАГОВЫЙ ПЛАН АПГРЕЙДА НА CC0 (ОЧЕРЁДНОСТЬ И ГОТОВЫЕ КОМАНДЫ)

### Очередь P1 — Закрыть 3 процедурных `Model` и 3 ключевых `Box`-примитива (6 пропов)

1. **`terminal`** (`mat=plastic`, `0.88,0.48,1.38`):
   - Искать на Poly Haven / Poly Pizza (строго **CC0-1.0**!): ретро-компьютер/CRT-терминал на стойке (пример: Poly Haven `vintage_computer` / `crt_monitor` + тумба).
   - Команда:
     ```powershell
     python assets/models/src/ingest_prop_glb.py --input "<raw.glb>" --prop-id terminal --fit-box 0.88,0.48,1.38 --max-tris 900 --source polyhaven --asset-id "<id>" --url "<url>" --license CC0-1.0 --author "<author>"
     ```
2. **`supply_crate`** (`mat=wood`, `1.08,1.08,0.88`):
   - Искать CC0 крупный складской/армейский деревянный ящик (отличный по пропорциям от прямоугольного `wood_box` `0.838×0.381×0.333`, например Poly Haven `wooden_crate_01` / `shipping_crate`).
   - Команда:
     ```powershell
     python assets/models/src/ingest_prop_glb.py --input "<raw.glb>" --prop-id supply_crate --fit-box 1.08,1.08,0.88 --uniform-fit --max-tris 800 --source polyhaven --asset-id "<id>" --url "<url>" --license CC0-1.0 --author "<author>"
     ```
3. **`rebar`** (`mat=rust`, `0.90,0.09,0.079`, **`GRIP_PROPS`!**):
   - Искать CC0 рифлёный стальной прут / ржавую арматуру с обмотанной рукоятью.
   - Сохранить ручной хват (ориентир прежнего `center=(0.32, -0.0039, 0.0076)` → `--pivot-frac 0.14,0.5,0.5`):
     ```powershell
     python assets/models/src/ingest_prop_glb.py --input "<raw.glb>" --prop-id rebar --fit-box 0.90,0.09,0.079 --uniform-fit --pivot-frac 0.14,0.5,0.5 --max-tris 550 --source "<src>" --asset-id "<id>" --url "<url>" --license CC0-1.0 --author "<author>"
     ```
4. **`lathe`** (`Box` → `Model`, `mat=pipe_metal`, `1.40,0.80,1.30`):
   - После `ingest_prop_glb.py` **обязательно** в `data/props.csv` поменять `Box` → `Model` и **очистить** `1.4,0.8,1.3` (оставить `,,,`)!
   - Команда: `--fit-box 1.4,0.8,1.3 --max-tris 1100` (советский станок 1К62 / промышленный верстак-станок, материал `pipe_metal` — НЕ деревянный!).
5. **`radiator`** (`Box` → `Model`, `mat=pipe_metal`, `1.00,0.16,0.60`):
   - Секционная чугунная батарея МС-140 (CC0). Проверить, что глубина по `Y` ровно `0.16 м` (иначе утонет в стене в `dp_place_wall_fixture`!), `center == 0`. В `data/props.csv`: `Box` → `Model`, очистить `1.0,0.16,0.6`.
6. **`drinking_fountain`** (`Box` → `Model`, `mat=tin`, `0.45,0.45,1.00`):
   - Металлический питьевой фонтанчик / кулер-колонка CC0. В `data/props.csv`: `Box` → `Model`, очистить `0.45,0.45,1.0`.

### Очередь P2 — Замена 6 слабых Kenney-силуэтов (`< 320` тр.) и закрытие `ingest_args`
1. `lift_button` (`18 тр.` → `350–500 тр.`, `0.18,0.06,0.26`, `plastic`): советская лифтовая вызывная коробка с выпуклой кнопкой.
2. `lift_panel` (`86 тр.` → `450–650 тр.`, `0.34,0.14,0.45`, `tin`): металлическая кабина-панель с рядом кнопок и индикатором.
3. `bundle` (`124 тр.` → `400–550 тр.`, `0.25,0.14,0.12`, `fabric`): брезентовый свёрток/вещмешок (перевязанный верёвкой, читаемый на полу).
4. `toilet_pan` (`230 тр.` → `650–850 тр.`, `0.40,0.52,0.72`, `ceramic`): гладкий фаянсовый унитаз с бачком + `--detail-atlas toilet_pan`.
5. `sink` (`316 тр.` → `650–850 тр.`, `0.55,0.45,0.85`, `ceramic`): фаянсовая раковина с сифоном + `--detail-atlas sink`.
6. `breach_charge` (`0.18,0.12,0.06`, `tin`) + `chest_failsafe_charge` (`0.16,0.14,0.07`, `pipe_metal`): перевести с `Box` на `Model`.
7. Заполнить `ingest_args` у оставшихся 31 строки `PROVENANCE.csv` при плановом ре-ингесте из кэша сырья.

---

## 4. ЧЕКЛИСТ ПРИЁМКИ 3D-АССЕТА (0 ОТКАТОВ ОТ ЖИРНЯКА)

1. **Лицензия строго `CC0-1.0`** (Poly Haven, Kenney, Poly Pizza CC0). Никаких CC-BY, Sketchfab Non-Commercial или неясного происхождения.
2. **Соответствие материалу `data/props.csv`:** дерево (`wood`) выглядит как дерево, металл (`tin`/`pipe_metal`) как металл, пластик (`plastic`) как пластик, фаянс (`ceramic`) как фаянс; на советских ассетах **0 английских надписей** (`"FIRST AID"`, `"DANGER"`, `"EXIT"`).
3. **Строгая проверка конвейера:**
   ```powershell
   python assets/models/src/ingest_prop_glb.py --verify
   python tools/gen_mesh_pack.py
   python tools/gen_prop_table.py
   cmake -DGIGA_ROOT=. -P tools/check_core_lock.cmake
   cmake -DGIGA_ROOT=. -P tools/check_source_rules.cmake
   ```
4. **Проверка в отчёте L1:** приложить вывод `--verify` (`OK <id> | tris=... | size_m=... | png_ctype=6 | CC0:...`), подтвердить сохранение сокетов (`muzzle`/`grip2`/`lamp`) и `center == 0` для стоячих пропов. Для визуальной приёмки L1 снимает живой `--shot` с новым пропом в кадре и прогоняет через `flash`-критика.
