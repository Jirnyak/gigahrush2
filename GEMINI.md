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
