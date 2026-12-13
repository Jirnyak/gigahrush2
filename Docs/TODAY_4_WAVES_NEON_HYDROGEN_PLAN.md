# 🚀 БОЕВОЙ ПЛАН НА СЕГОДНЯ: 4 ВОЛНЫ (`2× HYDROGEN` + `2× NEON`) + ГОТОВЫЙ 3D-ПАЙПЛАЙН (`.glb` НЕ РУКАМИ!)

> **Дата:** `2026-12-13` · **База:** `HEAD 422b5e92` (`main`) · **Устав роя:** [`Docs/PROMT_DOLBEZHKI_GH2_COMPACT.md`](PROMT_DOLBEZHKI_GH2_COMPACT.md) (читать чанками `0` + `ByteOffset=46080` до конца!).
> **Главная цель дня:** максимально приблизить **90-секундный Steam-трейлер** (приоритет №1 на 1–2 недели!), сделать реальный прорыв по 3D-пропам, планировкам этажей, контенту ожившего `Б8` и чистоте оболочки — **строго в разрешённых классах `open` + `shell` (`tools/core_boundary.txt`), с НУЛЕВЫМ конфликтом с линиями А/Б/В (`СТ4/СТ6`, `П2`, `ЗВ-Н`, `GIGA_ACTIONS`)**!

---

## 0. ЖЁСТКИЕ ГРАНИЦЫ СЕГОДНЯШНЕЙ СМЕНЫ (ЧТОБЫ НИ ОДНУ СТРОКУ НЕ ОТКАТИЛИ)

1. **НЕ ТРОГАЕМ `core`** (`src/core/`, `src/world/`, `src/ecs/`, `src/sim/`, `src/game/` вне `floors/`, `CMakeLists.txt`, `tools/check_*.cmake`, `data/{verbs,actions,particles,craft_axes}.csv`).
2. **НЕ ВЛЕЗАЕМ в `src/app/main.cpp` параллельно с линиями А/Б/В** без необходимости (линия Б сейчас пилит там 31 ветку `--action` по храповику `GIGA_ACTIONS`). Для `bloknet_ui` — выносим максимум логики в `src/app/bloknet_ui.{h,cpp}`, а в `main.cpp` делаем 1 минимальный чистый срез отдельным слотом с мгновенным `rebase`.
3. **НЕ ТРОГАЕМ закон света `Р18` в шейдерах** (`raymarch.frag`, `surface_lib.glsl`, `post_pass.frag`) — линия А только что откатила ручной свет и ведёт системный `Р18б`.
4. **Свободно и безлимитно наши (приветствуются ядром!):**
   - `assets/models/props/*.glb` + `*_atlas.png` + `data/props.csv` (`shape=Model`, `size_*` пустые!) + генераторы `gen_mesh_pack.py` / `gen_prop_table.py`;
   - `assets/textures/`, `data/textures.csv`, новые строки в конец `data/materials.csv`;
   - `src/game/floors/{khrushi,padic,blame}/` и новые модули этажей строго в 48 словах `tools/module_words.txt`;
   - `data/{perks,effects,conditions,quests,dialogue_nodes,dialogue_answers,speech_lines,loot_profiles,containers,craft_recipes,items,mobs}.csv` (строки строго в КОНЕЦ таблиц, `id` ASCII, тексты в `ru`!);
   - `src/app/bloknet_ui.{h,cpp}`, `tools/capture_showcase.py`, `tools/ingest_prop_glb.py`, `tools/win/`, `Docs/`.
5. **Правило промпта-долбёжки:**
   - В работе `4–6` параллельных слотов с `Disjoint File Scopes`;
   - **НЕ тормозим спавн тестами** — сборку `build-win/` и `ctest` гоняет только L1 при приёмке кодовых/CSV срезов;
   - **Возрождение при HTTP 429 / рестарте:** только `send_message("<id>")`, никогда не убивать недоделавшего слота;
   - **Сдача визуала/этажей/моделей:** обязательный прогон `tools/capture_showcase.py` + слепой осмотр 2 свежими критиками!

---

## 1. ГОТОВЫЙ 3D-ПАЙПЛАЙН (КАК ДЕЛАТЬ ПИЗДАТЫЕ `.glb` БЕЗ УБОГОЙ РУЧНОЙ ГЕНЕРАЦИИ В PYTHON)

### 1.1. Точный контракт движка (проверено по `tools/gen_mesh_pack.py:177-252` и `tools/gen_prop_table.py:192-199`)
- Файл кладётся в `assets/models/props/<id>.glb`, где `<id>` — точная строка `data/props.csv` (`[a-z0-9_]`).
- Текстурный атлас кладётся рядом: `assets/models/props/<id>_atlas.png` — строго **`256×256` RGB 8-bit PNG** (размер массива `body_atlas.ktx2`, проверяется жёстко в `gen_mesh_pack.py:528`).
- Внутри `.glb` обязан быть **ровно 1 узел** с `name == <id>` и `mesh`, **БЕЗ** `translation`/`rotation`/`scale`/`matrix` на узле (все трансформации запечены в вершины!).
- Все примитивы: треугольники (`mode = 4`), обязательные атрибуты `POSITION`, `NORMAL`, `TEXCOORD_0` + `indices`.
- Оси glTF: `+X` лево, `+Y` верх, `+Z` перёд (конвертер сам переводит в кадр вещи `(z, x, y)`).
- Опциональные дочерние узлы-пустышки (без меша): `muzzle`, `grip2`, `lamp` (`PROP_POINTS`).
- В `data/props.csv` ставится `shape = Model`, а колонки `size_x_m, size_y_m, size_z_m` **оставляются пустыми** (габарит автоматически вычисляется из `.glb`!).
- Перегенерация 2 командами: `python tools/gen_mesh_pack.py; python tools/gen_prop_table.py` (гейт `tables_fresh` зелёный!).

### 1.2. Три источника нормальных 3D-моделей (0 ручных «кубиков на массивах»!)

| Канал | Откуда берём / чем генерим | Когда использовать | Лицензия / Steam |
|---|---|---|---|
| **Канал 1 (ГЛАВНЫЙ — CC0 Библиотеки из сети)** | **Poly Haven API** (`api.polyhaven.com/assets?t=models` — промышленные бочки, канистры, столы, шкафы, лампы, ящики, раковины, стулья) + **Quaternius / Kenney** (low-poly мебель, инвентарь, оружие) + **Sketchfab API** (строго фильтр `downloadable=true`, `license=cc0`) + **OpenGameArt CC0** | 80% всех пропов: мебель (`bed_cot`, `kitchen_table`, `sofa`, `bench`, `workbench`, `sink`, `toilet_pan`, `kitchen_stove`), бочки/канистры (`fuel_barrel`, `acid_barrel`, `water_barrel`, `gas_cylinder`, `*_canister`), гранаты, лампы | **100% CC0** — бесплатно, коммерчески чисто, `0` AI Disclosure! |
| **Канал 2 (Image-to-3D для уникальной советской хтони)** | Встроенный `image-generator` (Nano Banana) рисует чистый референс на белом фоне → прогон через **Hunyuan3D-2 / TRELLIS / TripoSR** (бесплатные HuggingFace Spaces / локальный GPU / CLI) → готовый `.glb` с UV и текстурой | Уникальные советские объекты, которых нет в CC0: чугунная батарея МС-140 (`radiator`), советский щиток ЩРН (`electrical_shield`), банка тушёнки ГОСТ, аптечка АИ-2 (`medicine_cabinet`), питьевой фонтанчик (`drinking_fountain`), доска объявлений (`notice_board`), `breach_charge` | Помечается в `PROVENANCE.csv` как AI-assisted (прозрачно для Steam) |
| **Канал 3 (Blender Headless + GitHub Skills/MCP)** | Установка `winget install BlenderFoundation.Blender` + скилл/MCP **`ahujasid/blender-mcp`** (или **`dorialn68/blender-mcp-enhanced`**) + `pip install trimesh pygltflib` + наш автоконвертер **`tools/ingest_prop_glb.py`** | Автоматическая подгонка ЛЮБОГО скачанного/сгенерённого `.glb` под жёсткий контракт `gen_mesh_pack.py`: объединение мешей → применение матриц → масштабирование в реальные метры `props.csv` → `Decimate` до `350–900` треугольников → `Smart UV / Bake` в `256×256` RGB PNG → расстановка пустышек `muzzle`/`grip2`/`lamp` → проверка! | Единая машина качества: любой сырой `.glb` за 3 сек становится валидным ассетом движка! |

**Что нужно поставить 1 раз на ПК для полного разгона 3D-пайплайна (2 минуты):**
```powershell
winget install BlenderFoundation.Blender
pip install trimesh pygltflib requests pillow numpy
```
*(Пока Blender ставится, Python `trimesh + pygltflib + PIL` уже позволяет скрипту `tools/ingest_prop_glb.py` автоматически нормализовать, объединять, масштабировать, центрировать и пережимать атлас в `256×256` у любых CC0 `.glb` из Poly Haven / Quaternius / Sketchfab без единого клика мышкой!)*

---

## 2. РАСКЛАД 4 БОЕВЫХ ВОЛН НА СЕГОДНЯ (`2× HYDROGEN` + `2× NEON`)

Принцип разделения интеллекта:
- **HYDROGEN (Волны H1 и H2)** — тяжёлая системная инженерия, точная диагностика C++/Python/Blender, работа с геометрией этажей (`СТ3` разблокировка мебели!), аккуратная хирургия `bloknet_ui` + `main.cpp`, создание 3D-инжест-конвейера и аудит дыр ядра `[файл:строка]`.
- **NEON (Волны N1 и N2)** — быстрый, массовый, параллельный контент-конвейер: скачивание/инжест 20+ 3D `.glb` пропов через готовый `ingest_prop_glb.py`, наполнение открытых таблиц `data/*.csv` под оживший `Б8`, 1 новый пром-этаж в словаре `module_words.txt`, сценарии `--exec` для 90с трейлера и жёсткий слепой Visual QA!

---

### 🔷 ВОЛНА H1 (HYDROGEN · 4 слота параллельно) — «3D-КОНВЕЙЕР, РАЗБЛОКИРОВКА МЕБЕЛИ F6/F5 И ЧИСТКА ОБОЛОЧКИ»

*Зачем идёт первой:* создаёт инструменты и чинит узкие места, чтобы следующие волны Neon не плодили костыли и не застревали!

| Слот | Роль (Hydrogen) | Точный Disjoint File Scope | Конкретная задача и DoD |
|---|---|---|---|
| **H1-1** | **Architect / Tooling** (`3D-Pipeline Builder`) | `tools/ingest_prop_glb.py` *(new)*, `tools/fetch_cc0_models.py` *(new)*, `assets/models/props/PROVENANCE.csv` *(new)*, `Docs/3D_ASSET_PIPELINE_SKILL.md` *(new)* | Построить **боевой 3D-пайплайн**: 1) `fetch_cc0_models.py` — поиск и загрузка CC0 `.glb` с Poly Haven API / Quaternius / Sketchfab CC0; 2) `ingest_prop_glb.py` — авто-нормализация любого `.glb` под жёсткий контракт `gen_mesh_pack.py` (1 узел `<id>`, 0 матриц/поворотов, `mode=4`, масштаб в метры `props.csv`, `Decimate <= 900 tris` через Blender CLI или `trimesh`, авто-извлечение/бейк `256×256` RGB PNG `<id>_atlas.png`, валидатор `gen_mesh_pack.py`); 3) `PROVENANCE.csv` (лицензия/источник каждой модели); 4) краткий SKILL-гайд для субагентов Neon. **Тест:** прогнать 2 реальные CC0-модели (`fuel_barrel`, `kitchen_table`) до зелёного `gen_mesh_pack.py`! |
| **H1-2** | **Fixer** (`Floor Layout Surgeon — F6/F5`) | `src/game/floors/khrushi/khrushi_gen.cpp`, `src/game/floors/khrushi/khrushi_module.cpp`, `src/game/floors/blame/blame_gen.cpp` | **Прямой ответ на диагноз `СТ3` (13 дек):** в `khrushi` мебель запирала **43% комнат (82% санузлов, 80% кухонь!)**, а в `blame` лобби были островами. Прочитать `khrushi_gen.cpp` целиком → убрать коллизии пропов с дверными проёмами, раздвинуть расстановку мебели в санузлах/кухнях так, чтобы в каждой комнате оставалось чистое место покоя `StandField` `(4×4×8 атомов)` + проход `>= 1.0 м` от двери! В `blame_gen.cpp` связать изолированные лобби проходимыми мостками/лестницами (строго в словаре `tools/module_words.txt`!). **DoD:** `ctest 11/11`, замер `[zones]` и `[hod]` до → после! |
| **H1-3** | **Fixer / Верстальщик** (`Bloknet Decoupler`) | `src/app/bloknet_ui.h`, `src/app/bloknet_ui.cpp`, `data/bloknet_posts.csv` *(или `assets/lore/bloknet_board.tsv` → `data/`)*, минимальный срез в `src/app/main.cpp` | **Прямой запрос Жирняка (`marko-waves-2026-12-09.md:132-134`):** вынести `+120` строк сборки снэпшота и логики Хрущнета из закрытого `main.cpp` в `bloknet_ui.{h,cpp}` (в `main.cpp` остаётся 1-строчный вызов!), а хардкодные русские строки из `bloknet_ui.cpp` (строки `212–402`) вынести в табличные строки с колонкой `ru` (`CANON S27.4`). **DoD:** `main.cpp` стал на ~100 строк короче, 0 русских литералов постов в C++, окно Хрущнета живо и красиво! |
| **H1-4** | **Red Team · Инквизитор** (`Core Bug & Perf Hunter`) | Read-only аудит `src/` + `markoaudit/plans/risk-register-2026-12-13.md` *(new)* | **Канал #2 от Opus 5.5:** найти 3–5 **настоящих, воспроизводимых** багов/тормозов на `HEAD 422b5e92` (например: аудит `F4` пула страниц, проверка `prop_wall_yaw` всех 51 пропа, проверка `light_vis_bake` на `1040 ms` в воркере, проверка обрыва сетей `networks.csv` на границе тора, утечки `mem_tally`) и оформить по формату владельца: строго `[файл:строка]` + готовый `--exec` сценарий воспроизведения + число замера (0 фантазий!). |

---

### 🟠 ВОЛНА N1 (NEON · 4–6 слотов параллельно) — «МАССОВЫЙ 3D-АПГРЕЙД ПРОПОВ (24 МОДЕЛИ) И КОНТЕНТ ПОД ОЖИВШИЙ `Б8`»

*Зачем:* как только H1-1 сдал `tools/ingest_prop_glb.py` + `fetch_cc0_models.py`, Neon на полной скорости наполняет мир живыми 3D-моделями и контентом открытых таблиц!

| Слот | Роль (Neon) | Точный Disjoint File Scope | Конкретная задача и DoD |
|---|---|---|---|
| **N1-1** | **Content-Builder 3D** (`Furniture Pack — Квартира`) | `assets/models/props/{bed_cot,kitchen_table,kitchen_stove,sofa,bench,toilet_pan,sink,radiator}.{glb,_atlas.png}` | Вытянуть CC0-модели (Poly Haven / Quaternius / Sketchfab CC0; `radiator` через Nano Banana → Image-to-3D) → прогнать через `tools/ingest_prop_glb.py` → получить **8 готовых советских 3D-моделей квартиры** + `256×256` атласы + записи в `PROVENANCE.csv`. Убить последние `Box`/`CylinderZ` в квартирах `F6` и `F4`! |
| **N1-2** | **Content-Builder 3D** (`Industrial & Hazard Pack`) | `assets/models/props/{fuel_barrel,acid_barrel,water_barrel,gas_cylinder,fuel_canister,acid_canister,electrical_shield,water_valve,workbench,lathe}.{glb,_atlas.png}` | Вытянуть/прогнать через `ingest_prop_glb.py` **10 ключевых промышленных и 3D-Noita пропов** (бочки с трафаретами ГОСТ, баллоны, канистры, щиток, вентиль, верстак, станок) — каждый с `256×256` атласом и точными метрами! |
| **N1-3** | **Content-Builder 3D** (`Trailer Weapons & Props for П2`) | `assets/models/props/{grenade,breach_charge,concrete_breaker_grenade,notice_board,medicine_cabinet,drinking_fountain,street_lamp,flood_lamp}.{glb,_atlas.png}` + опционально `shotgun`/`ppsh`/`canned` | Подготовить **8+ моделей оружия/взрывчатки/ламп/досок** с точными пустышками `muzzle`/`grip2`/`lamp` под скорый выход **`П2` (вещь в руке — блокер трейлера!)**, чтобы в трейлере граната, заряд, фонари и доска объявлений были шикарными 3D-моделями! *(L1 интегрирует все 26 моделей в `data/props.csv` + `gen_mesh_pack.py` + `gen_prop_table.py` одним зелёным коммитом!)* |
| **N1-4** | **Content-Builder CSV** (`Perks & Effects Б8 Expansion`) | `data/perks.csv`, `data/effects.csv`, `data/conditions.csv` (строки строго В КОНЕЦ!) | После **`Б8` (`c3b2ddb8`)** ожили все величины (`Hpmax`, `Psimax`, `Melee`, `Cooldown`, `Heavycooldown`, `Force`, `Carry`, `Speed`, `Spread`, `Upkeep`, `Xp`) и расширена маска до **384 бит**! Добавить +30–40 осмысленных сбалансированных перков и эффектов с честным выводом чисел в `note` (4 архетипа: Ликвидатор / Инженер / Сталкер / Торговец) — 0 мёртвых колонок, 100% зелёный `csv_columns`! |
| **N1-5** | **Content-Builder CSV** (`Quests, Dialogues & Speech`) | `data/quests.csv`, `data/dialogue_nodes.csv`, `data/dialogue_answers.csv`, `data/speech_lines.csv` (строки строго В КОНЕЦ!) | Добавить +10 новых живых желаний в `quests.csv` (сейчас там всего 1 строка!), расширить ветки ответов для всех 6 фракций и добавить +120 атмосферных реплик в `speech_lines.csv` (реакции на стрельбу, пробой трубы, Самосбор, торг, темноту) — чтобы мир в трейлере и игре звучал и говорил живо! |
| **N1-6** | **Content-Builder Audio/Loot** (`Loot, Items & Sound Cues`) | `data/loot_profiles.csv`, `data/craft_recipes.csv` (расширить с 42 до ~75 осмысленных рецептов на 8 осях!) | Расширить крафт (сейчас всего 42 рецепта!) за счёт реально существующих предметов `items.csv` и 8 осей `craft_axes.csv` (фильтры, бинты, патроны, факелы, гранаты, ремкомплекты), плюс сбалансировать `loot_profiles.csv` под 3 этажа (с проверкой, что нет бесконечного фарма денег!). |

---

### 🔷 ВОЛНА H2 (HYDROGEN · 3–4 слота параллельно) — «НОВЫЙ ПРОМ-ЭТАЖ ДЛЯ ТРЕЙЛЕРА + PACKING/LOW-SPEC VRAM + БАГФИКС ВИЗУАЛА»

*Зачем:* сложная архитектурная и платформенная работа, где нужна предельная точность и дисциплина `module_words.txt` / Vulkan / Windows packaging!

| Слот | Роль (Hydrogen) | Точный Disjoint File Scope | Конкретная задача и DoD |
|---|---|---|---|
| **H2-1** | **Architect / Floor-Builder** (`New Floor: Техблок / Котельная`) | `src/game/floors/boiler/` *(new)*, `data/floors.csv` (новая строка в конец), минимальная регистрация в сборщике этажей | Построить **новый 4-й открытый этаж-модуль «ТЕХБЛОК / КОТЕЛЬНАЯ»** строго на 48 закрытых словах `tools/module_words.txt` (0 новых слов, 0 правок ядра!): просторный машинный зал с высокими потолками и мостками (то, о чём просил анон в треде ГХ1 из чата Жирняка!), 4 живые сети `networks.csv` (`power/water/gas/vent`), бочки/баллоны, проходные комнаты с чистым `StandField` и гермоблок. Обалденный контраст к `khrushi`/`padic`/`blame` для середины трейлера! |
| **H2-2** | **Fixer / Perf** (`VRAM Shield & Low-Spec Shell`) | `src/render/material_textures.{h,cpp}`, `src/render/vk_device.{h,cpp}`, `src/app/ui_shell.{h,cpp}` (только shell!) | Добавить честный **авто-выбор `tex_mip_skip` по `VK_EXT_memory_budget`** при старте (`>= 5.2 ГБ` → `2K`, `2.4–5.2 ГБ` → `1K` `-444 MiB`, `< 2.4 ГБ` → `512` `-555 MiB`), plus проверку и чистку `GIGA_TEX_MIP_SKIP` из меню настроек, чтобы игра гарантированно запускалась на 4 ГБ видеокартах и Steam Deck без вылета OOM! |
| **H2-3** | **Fixer / Release** (`Win/Steam Packaging Polish`) | `tools/win/*`, `cmake/GigaPackaging.cmake`, `assets/icon/*` | Довести самодостаточную упаковку Windows Release: подсистема `WIN32` (без чёрного окна консоли в дистрибутиве), иконка `.ico`, `PerMonitorV2` DPI-манифест, проверка запуска из кириллического пути Read-Only (`SDL_GetPrefPath`), полный комплект `assets/models` + `data/sounds` (158 файлов Kodoku!) + `assets/lore` в `dist/gigahrush2`! |
| **H2-4** | **Fixer / Floor Polish** (`Padic #4 Dressing & StandField Check`) | `src/game/floors/padic/padic_gen.cpp`, `src/game/floors/padic/padic_module.cpp` | Проверить и довести `F4 Padic` под новые 3D-модели пропов (радиаторы, щитки, лампы, ящики, кровати) + убедиться, что `padic` имеет чистую геометрию (минимум лишних субвоксельных страниц до прихода `Р19` от линии А!) и 0 заблокированных мебелью проходов. |

---

### 🟠 ВОЛНА N2 (NEON · 4 слота параллельно) — «СЦЕНЫ ТРЕЙЛЕРА `--exec`, 12-КАДРОВЫЙ VISUAL QA И СЛЕПЫЕ КРИТИКИ»

*Зачем:* закрыть главный приоритет недели (ТРЕЙЛЕР через 1–2 недели!) и жёстко проверить глазами всё, что сделали волны H1 + N1 + H2!

| Слот | Роль (Neon) | Точный Disjoint File Scope | Конкретная задача и DoD |
|---|---|---|---|
| **N2-1** | **Режиссёр Трейлера** (`Trailer --exec Scenarios`) | `tools/trailer_scenes/` *(new: 8 готовых `--exec` сценариев + скрипт запуска)*, `Docs/TRAILER_SHOTLIST_90S.md` *(new)* | Написать **8 воспроизводимых `--exec` сценариев** ровно под ТЗ Жирняка для Kodoku (из переписки 13 дек 05:56!): 1–2) мрачное нагнетание (ночной двор `F6` + тесный подъезд `F4` с мигающей лампой и новыми 3D-пропами); 3–5) взрывная середина (перестрелка с АК-47/дробовиком, пробой трубы `water`/`gas`, подрыв бочки и зачистка тварей в `Котельной` / `F6`); 6–8) масштабный финал (циклопические пропасти `F5 Blame` с контрастными пятнами света и тревогой Самосбора). Каждый сценарий проверен под `--shot`! |
| **N2-2** | **QA Harness Engineer** (`12-Shot Showcase Upgrade`) | `tools/capture_showcase.py` | Расширить `capture_showcase.py` с 9 до **12 ракурсов** (добавить крупные планы новых 3D-пропов в квартире `F6`, бочек/щитков, 4-го этажа `boiler`, и паритет `1K`/`512` + вывод метрик `[zones]`/`[stoyanie]` + `[report]` VRAM). Прогнать полный захват на свежей Release-сборке! |
| **N2-3** | **Blind Visual Critic Alpha** (Свежий критик, read-only) | Read-only осмотр PNG из `_tmp_qa/` (строго свежий контекст `< 150k`!) | Слепой разнос всех 12 скриншотов по 8 жёстким осям (`1..10`): свет `Р18`, читаемость 26 новых 3D `.glb` моделей (0 протыканий стен, 0 парения, 0 мыльных атласов), CRT UI / Хрущнет, атмосфера для Steam-трейлера. Выдать жёсткий вердикт `PASS / FAIL` + список `Sev-1/Sev-2`! |
| **N2-4** | **Blind Visual Critic Beta + Steam Kit** | Read-only осмотр PNG + `Docs/STEAM_STORE_ASSETS_CHECKLIST.md` | Второй независимый слепой критик + отбор 5 лучших моментов под 4-сек GIF-лупы и 10 витринных скриншотов для обновлённой страницы Steam (`app/5663800/GIGAHRUSH_2/`). При любом `Sev-1/Sev-2` L1 тут же кидает фикс-слот и переснимает до честного `PASS >= 8/10`! |

---

## 3. ПОРЯДОК ЗАПУСКА И СИНХРОНИЗАЦИИ С ЖИРНЯКОМ СЕГОДНЯ

1. **Старт смены:** `git pull --rebase origin main` → **мгновенно спавним 4 слота Волны H1 (Hydrogen)** без задержки на тесты.
2. Как только сдал **H1-1** (`ingest_prop_glb.py`) — сразу коммитим `--only` и **мгновенно запускаем Волну N1 (Neon, слоты N1-1..N1-6)**, не дожидаясь остальных слотов H1!
3. При сдаче каждого кодового/CSV слота: L1 единолично собирает `build-win/` (`cmake --build build-win --config Release`), гоняет `python tools/gen_mesh_pack.py` / `gen_prop_table.py` (если трогались модели/пропы), проверяет `ctest --test-dir build-win -C Release --output-on-failure` (100% PASS!), коммитит `--only`, пушит в `origin/main`.
4. Как только `N1` залила 3D-модели и контент → запускаем **Волну H2 (Hydrogen)**, а за ней **Волну N2 (Neon)** со съёмкой всех 12 витринных кадров и 8 трейлерных `--exec` сцен!
5. В конце дня — скидываем Жирняку и Кодоку в чат: (а) ссылку на `Docs/TRAILER_ONE_PAGE_PLAN.md`; (б) готовые 8 `--exec` сцен и лучшие скриншоты с 26 новыми 3D-моделями; (в) чистые баг-репорты от `H1-4` в формате `[файл:строка] + --exec + замер`.
