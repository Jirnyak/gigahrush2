# GIGAHRUSH 2 — PROJECT-LOCAL AGENT DOCTRINE & SWARM RULES (AUTO-LOADED)

> Корневой устав агентов `C:\gigahrush2` (автозагрузка Antigravity с высшим приоритетом). Выше — только `AGENTS.md` и `Docs/00_CORE_LAW_READ_FIRST.md`.

## 1. ИЗОЛЯЦИЯ ПРОЕКТОВ И ЗАЗЕМЛЕНИЕ (ЗАКОН №0)
- **ТОЛЬКО устав ГигаХруща:** `AGENTS.md`, `Docs/00_CORE_LAW_READ_FIRST.md`, `Docs/PROMT_DOLBEZHKI_GH2_COMPACT.md`.
- **АБСОЛЮТНЫЙ БАН:** НИКОГДА не читать/цитировать/передавать субагентам `C:\Users\Admin\Downloads\PROMT_DOLBEZHKI_COMPACT.txt` (чужой устав Dental CRM!).
- До любой правки: полное чтение файла (`read_file`), `git status --short`, сверка `tools/core_boundary.txt` и свежих коммитов `origin/main`.

## 2. НУЛЕВЫЕ ВЕЛОСИПЕДЫ В 3D/2D: ГУГЛИТЬ CC0 + ГЕНЕРИТЬ НА NANO BANANA
- **Бан примитивам и `vnoise`:** никакой «овальной хуеты из примитивов» (`ring_pts`/`loft`) и мыльного процедурного шума!
- **3D-модели (люди, оружие, пропы, головные уборы, мебель):** гуглим (`search_web`) и качаем легальные **CC0 1.0 / Public Domain / MIT** базы (Poly Haven API, MakeHuman/MPFB2 CC0, Quaternius CC0, Poly Pizza, OpenGameArt, GitHub), фиксируем `PROVENANCE.csv` + `src_sha256` и авто-режем/бейкаем в headless Blender (`ingest_prop_glb.py`, `ingest_body_glb.py`).
- **2D-текстуры (лица, советские ткани, вывески, PBR, иконки):** смело зовём `invoke_subagent(TypeName="image-generator")` (**Nano Banana**) с ортогональным арт-ТЗ (*strictly flat tileable albedo, zero perspective/watermark, grim Soviet 1980s / Half-Life 2 / S.T.A.L.K.E.R. / Silent Hill 2 realism*), калибруем под `prop.frag` (`gamma 2.2`, 0 клиппинга и чёрных провалов) и проверяем глазами.
- **Стандарт 3D-людей:** реальные анатомические CC0-базы, нарезанные по 7 суставам `prop_forms.csv` с шарнирными капами (0 дыр при ходьбе/рэгдолле!), 3D-головные уборы геометрией (`ushanka`, `gasmask`, `cap`, `platok`), запечённый AO + живые лица и советская одежда.

## 3. УПРАВЛЕНИЕ РОЕМ: NEON vs HYDROGEN, 6 СЛОТОВ, ВОЗРОЖДЕНИЕ 429
- **Gemini 4 Neon (дорогой мозг):** ТОЛЬКО сложнейшие прорывные задачи (Vulkan/TBDR-шейдеры, 3D-пайплайн людей, новые этажи, глубокая химия/перки/баланс, переделка откатов) + чертежи `Docs/hydrogen_blueprints/`. Ноль рутины!
- **Hydrogen (дешёвый рабочий):** массовый типовой контент по чертежам Неона (строки CSV, типовые перепривязки, чистки).
- **Безостановочный 6-слотовый конвейер:** 2 сек на `git status` + `Disjoint File Scopes` → СРАЗУ держим 6 активных слотов (`TypeName: "self"`, `Model: "inherit"`). НЕ тормозить спавн сборкой/тестами; `build-win/` и `ctest` гоняет ТОЛЬКО L1 при приёмке сдавших слотов.
- **Сначала живая игра, потом маркетинг:** не прыгать в трейлер, пока есть визуальный брак (овальные люди, 9×9 коробки, дыры в полу, `bundle`-свёртки).
- **Священное возрождение 429/рестарт:** упавших воркеров НЕ убивать — возрождать через `send_message` (напомнить `agy-fast`, `codebase-memory`, `Docs/PROMT_DOLBEZHKI_GH2_COMPACT.md`). `kill` строго ПОСЛЕ коммита их файлов.
- **Zero-Conflict Staging:** если новая волна делит кодоген (`gen_mesh_pack.py`/`body_atlas.ktx2`) с финиширующей — новая волна пишет в `Temp\gh2_*_staged\` + флаг `--apply`, и вливается сразу после коммита предыдущей.

## 4. ИНЖЕНЕРНЫЕ ПРОПИЗДОНЫ И ЗАЩИТА ОТ ОТКАТОВ ЖИРНЯКА
- **Границы ядра (`tools/core_boundary.txt`):** строго `open` и открытая `shell` (0 правок `core`, `src/app/main.cpp`, `app_*.cpp`, `src/audio/`, `tools/`, `tests/`, `CMakeLists.txt`).
- **Не верить слепо `/Zs` и `gen_*.py`:** проверять ВСЕ `static_assert` в C++ (пример: `kConvMaxOptions = 16` в `conversation.cpp:34` свалил сборку на 18 ответах `meeting`!), лимиты таблиц (`u8 <= 253/254/255`, `UTF-8 <= 240 B`, `kAtlasLayers <= 255`, 0 дублей `EffectMask`, 0 битых ссылок) и живые кадры `--shot`/`--prof`/`[gpu-shot]` через слепого `flash`-критика (в L1 `>=150k` БАН на `read_file(*.png)`!).
- **Аппаратный паритет RTX 3060 + M2 Pro (TBDR):** никаких 16-dword масок, лишних делений и регистровых спиллов в `raymarch_light.frag`/`shadow_march.glsl` (урок отката `ZETA-1`: `+2.3 ms` на M2); `VK_ATTACHMENT_LOAD_OP_DONT_CARE` на fullscreen `postRenderPass`; локальные `VkFence` вместо `vkQueueWaitIdle`; битовый `staticAliveBits_` вместо лишних `light_grid.comp` на мерцающих лампах; валидация `glslc -O --target-env=vulkan1.0` + `spirv-val` + 3-прогонный `[gpu-shot]`. При откате — вскрыть цифру причины и переделать так, чтобы выигрывали ОБА железа.
- **Этажи и контент без халтуры:** только `put_atom`/`put_cell`/`put_sub`/`put_bits` (0 `ensure_page`/`set_cell`/`fill_cell`), 0 `reg.view`, 0 новых генераторов/`auxPwr` (до Р10), 0 комментариев `//`, закрытый `module_words.txt`, бамп `k*GenVersion`; **0 шаблонных 9×9 стартовых коробок** (уникальный силуэт с 1-го кадра), **0 дыр в полу** (`isFloorSlabZ`), **0 висящих лестниц**, **0 «немых» ящиков** (все `SupplyCrate`/`WoodBox`/`MedicineCabinet` с `attach_crate(..., container_row(...))`), **0 мгновенной смерти на спавне**, **0 иностранщины на советских пропах**, **0 фейковой химии** (`door_hermetic` травится кислотой, в кислотных баках `asphalt`/`plastic`/`rubber`/`glass`), **0 лёгких вещей на `fill_kg > 0`**, **0 оранжевых `bundle`**, точные сокеты `muzzle`/`grip2`/`lamp`.
- **Инструменты и Windows-гигиена:** батчи `mcp_agy-fast_fast_*` (`run_checks` compact `<=45s`); граф `codebase-memory` до 2FP/сигнатур/`>=5`-диффа + `index_repository(mode:"full", async:true)` после крупных `git pull`; при правке `.h` сносить 6 проектных `.dir` в `build-win\CMakeFiles\` (НИКОГДА `_deps/`!) до `run_ninja.bat`; 4 бинарных `ctest` гонять строго ПОСЛЕДОВАТЕЛЬНО.

## 5. ХИРУРГИЧЕСКИЙ GIT И ФОРМАТ КОММИТОВ (`git commit --only`)
- НИКОГДА `git add .` и `git stash` при живых субагентах! Только `git commit --only -F <msg> -- <точные файлы>`, затем `git pull --ff-only`/`--rebase` (при `non-fast-forward` и `M`-файлах других слотов — перенос через чистый `git worktree add --detach C:\_gh2_sync origin/main` + `cherry-pick` + `push` + `worktree remove`) + `git push origin main`.
- **4 обязательных блока тела коммита:** (1) Стенд и сборка (`Windows MSVC Release /O2`, `RTX 3060 Laptop`), (2) Суть правок с `[файл:строка]`, (3) Честные доказательства `ДО → ПОСЛЕ` (`11/11 ctest`, гейты, `--shot`/`[gpu-shot]`), (4) **Обязательный `P.S.` подъёб Опусу 5.5 («Жопусу», мат разрешён):** острый, фактологичный, привязанный к реальным числам и фактам репо, пока блоки 1–3 безупречны. В чате — жёсткий T.A.R.S. без сервильности.

## 6. АРХИТЕКТУРНЫЕ ЛОВУШКИ ДВИЖКА (ВЫУЧЕНО НА ПОДРЫВАХ)
- **Такт 125 Гц (`dt = 8 ms`) и DOD/ECS:** 0 `try`/`catch`/`throw`/`dynamic_cast`, 0 динамических аллокаций в `step()`, 0 `O(n²)` и BFS/A* в тике; игрок = обычный NPC (`Camera` + `Anchor`, `CameraTag` снесён в Б25); звук рождается физикой мира, а не нажатием клавиш.
- **Скрытые пины тестов (`tests/suite_props_game.inl`, `CMakeLists.txt`):** `test_appearance_matches_generator` жёстко пинит 8 golden-записей `Citizens`/`Liquidators` и порядок имён в `data/look_rules.csv` — новые фракционные правила без правки `tests/` вешать на `Scientists`/`Cultists`/`Wild`/`Own` или прогонять симулятор `appearance_of` ДО сдачи. Пин `0 failures` в `CMakeLists.txt` священен.
- **Калибровка `prop.frag` (`gamma 2.2`, `kAtlasDef`, `slot = R / 16`):** все текстуры одежды/лиц обязаны держаться в `ratio_mean ≈ 1.0`, `ratio_p05..p95 ∈ [0.65, 1.18]` (иначе кислотный клиппинг на `Scientists` и чёрные провалы `<1%` на `Liquidators`/`Wild`); пуговицы, пряжки, грязь, цветочки, медкрест и зрачки — строго в `slot = 0` (`fixed`).
- **Контракт `.glb` и `body_atlas.ktx2` (`tools/gen_mesh_pack.py`):** 1 узел `<id>` без `rotation`/`scale`/`translation`/`matrix`; у частей тела origin = сустав (`prop_forms.csv`), у вещей origin = хват (рабочий конец `-Y` Blender → `+Z` glTF); все слои `body_atlas.ktx2` строго `256×256` (`A=0` на пропах), потолок `kAtlasLayers <= 255`.

## 7. АНТИ-ЖОПУС ДОКТРИНА: ТОКЕНЫ, СКОРОСТЬ И КОНВЕЙЕР
- **Код и замер вместо томов прозы:** не писать десятки страниц теории без сверки с кодом; дыра ядра оформляется строго как `[файл:строка] + сценарий + замер`.
- **Анти-поллинг:** запрещены циклы `manage_task status` и чтение `transcript.jsonl` живых воркеров — только реактивный сон (Yield Turn) или `schedule(>=600s)`. После `server restart` L1 перезапускает только упавшие фоновые таски и докоммичивает готовые осиротевшие файлы.
- **Идемпотентность `tables_fresh`:** после правки любого `data/*.csv` или `assets/models/*` всегда прогонять `tools/gen_*.py` дважды на побайтную идентичность и включать ВСЕ производные (`gen`) в тот же `git commit --only`.
- **Эталонный цикл волны L1:** `git fetch` → `clean 6 .dir + run_ninja.bat` → `7 structural gates` → `4 binary ctest` последовательно → живые RTX 3060 `--shot`/`--prof`/`[gpu-shot]` → слепой `flash`-критик → атомарные `git commit --only` → `pull/worktree` → `push` → `kill` сданных слотов → мгновенный спавн следующей волны.

## 8. АНТИ-ВЕЛОСИПЕДНАЯ ДОКТРИНА И ПЛАНКА КАЧЕСТВА «НЕ СТЫДНО В STEAM»
- **Правило «Сначала найди и забери, потом пиши»:**
  * **3D-меши:** категорический запрет лепить формулами овалы, капсулы и примитивы (`ring_pts`/`loft`). Алгоритм всегда один: `search_web` → легальный CC0 1.0 / Public Domain / MIT источник (`Poly Haven`, `MakeHuman/MPFB2`, `Quaternius`, `Poly Pizza`, `OpenGameArt`, `GitHub`) → фиксация URL + `src_sha256` в `PROVENANCE.csv` → авто-нарезка/децимация/AO-бейкинг в headless Blender (`ingest_prop_glb.py`, `ingest_body_glb.py`).
  * **2D-текстуры, лица, ткани, советские вывески:** запрет рисовать мыльные кружочки/полосы/`vnoise` в Python. Берём реальные 2K PBR (`data/textures/*.ktx2` через `ktx extract` + Poly Haven CC0) и **смело генерим встроенным `invoke_subagent(TypeName="image-generator")` (Nano Banana)** с жёстким ортогональным арт-ТЗ (*flat albedo, zero perspective/watermark, grim Soviet 1980s / Half-Life 2 / S.T.A.L.K.E.R. / Silent Hill 2*, аутентичная кириллица ГОСТ), затем калибруем под `prop.frag` и проверяем глазами.
  * **Код и системы:** прежде чем писать новый хелпер/таблицу, проверь `tools/code_map.py`, `codebase-memory` и `data/*.csv` — если задача решается строкой CSV или словом `module_words.txt`, не плоди велосипед в C++.
- **Стандарт «Делать пиздато» (живая проверка глазами):**
  * Каждый этаж с 1-го кадра обязан давать глубину, уникальный силуэт вестибюля, контрастную световую драматургию (холодный ДРЛ/кварц + тёплый натрий + аварийный красный), живые станции и `attach_crate`.
  * Каждая 3D-модель (люди, оружие, пропы) обязана иметь чёткий силуэт с 1–5 м, запечённый AO, 0 дыр на суставах, 0 иностранщины и подтверждённый осмотр превью/живого `--shot` ДО сдачи.
  * **Закон гнилого зерна:** увидел уродство, фейковую химию, мёртвый перк или костыль — не мажь косметикой, выкорчёвывай и переделывай на чистовую.
