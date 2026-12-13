# ТОТАЛЬНЫЙ ПЛАН ДЛЯ 5 НЕЗАВИСИМЫХ НЕОНОВ (`GigaHrush 2`, 2026-12-13)

> **Принцип отбора задач:** здесь собраны **ТОЛЬКО** сверхсложные архитектурные, графические (Vulkan/GLSL), топологические и системные задачи, требующие максимального интеллекта (`Neon`). Всё конвейерное (добор оставшихся CC0 `.glb`, мелкие правки CSV-строк, общие скриптовые обёртки, докраска PNG-атласов) сюда **НЕ включено** — это делают `Hydrogen`/`Flash`.
>
> **Границы безопасности (сверены с `tools/core_boundary.txt`, `CMakeLists.txt`, `tools/check_ladder.cmake` и `NEXT_SESSION.md`):**
> - **НЕ ТРОГАТЬ НИКОГДА (`core` / чужие линии):** `src/{core,world,ecs,sim}/`, `src/game/*` (кроме `src/game/floors/`), `tools/`, `tests/`, `CMakeLists.txt`, `src/audio/`, ветки `--action` в `src/app/main.cpp:4592-6100` (Линия Б), `П2/Р18б/Р19 pagePool_` (Линия А), `СТ4-6/М1` (Линия В).
> - **РАБОТАЕТ ИЗ КОРОБКИ БЕЗ ПРАВОК `CMakeLists.txt` И `ladder_rungs.txt`:**
>   * `CMakeLists.txt:587-589` использует `file(GLOB_RECURSE)` для `src/render/*.cpp`, `src/app/*.cpp` и `src/game/`!
>   * `tools/check_ladder.cmake:50-59` и `tools/ladder_rungs.txt:215` автоматически назначают `src/app/` → ступень `S`, `src/render/` → `render` (`5`), `src/game/floors/<id>/` → `M`.
>   * `data/floors.csv` **не** заперт в `tools/core_lock.txt`; `tools/gen_floor_table.py` генерирует `floor_kind.h` и `floor_modules.h` (класс `gen`).

---

## СВОДНАЯ МАТРИЦА 5 НЕЗАВИСИМЫХ НЕОНОВ (`Zero File Overlap`)

| Слот | Кодовое имя | Исключительный File Scope (без единого пересечения!) | Главный инженерный результат |
|---|---|---|---|
| **NEON-1** | `Vulkan HDR & LightGrid Architect` | `src/render/vk_renderer.{h,cpp}`, `src/render/gpu_light_grid.{h,cpp}`, `shaders/light_grid.comp`, `shaders/post_pass.frag` | `hdrImage` → `R11G11B10F` (−50% VRAM/BW), адаптивный `uShadowRayOverride` по `[gpu-timer]`, dual-filter Kawase bloom без мыла |
| **NEON-2** | `Temporal Volumetrics & DDA-Skip Surgeon` | `src/render/raymarch_pass.{h,cpp}`, `shaders/volumetric_fog.glsl`, `shaders/shadow_march.glsl`, `shaders/eye_medium.glsl`, `shaders/raymarch.frag` | Репроекция газа/дыма `21.1 мс → <= 4 мс` + пропуск пустых `8³` бриков `sOcc` в inner DDA |
| **NEON-3** | `VK_EXT_memory_budget & Live Mip Governor` | `src/render/vk_device.{h,cpp}`, `src/render/material_textures.{h,cpp}`, `src/app/settings_ui.cpp` | Реальный бюджет GPU кучи, горячая пересборка `37×3` `.ktx2` mip-пирамиды без перезапуска и нулевые спайки staging |
| **NEON-4** | `Toroidal Floor #7 Boiler Architect` | `src/game/floors/boiler/{boiler.h,boiler_gen.cpp,boiler_module.cpp}`, `data/floors.csv` (1 строка в конец + `gen_floor_table.py`) | Мега-котельная `128³` на 48 словах (`e2`, 0 `StaticPropTag`): каскады 4 сетей, ≤180 мс гена, ≥99% связности `StandField` |
| **NEON-5** | `main.cpp Strangler Surgeon + Core RFCs` | `src/app/main.cpp` (`L194..1397` БЕЗ `--action`!), новые `src/app/app_{floor_io,light_bridge,particle_bridge,prof_stats}.{h,cpp}`, `Docs/CORE_CLOSURE_RFC_DOSSIERS_2026_12_13.md` | Вынос ~1,200 строк `shell` из монолита без коллизий + `/W4` cleanup + 3 математических RFC в ядро (`Coop Phase 0`, `Samosbor Anchor`, `econ_sim`) |

---

## 1. NEON-1 — `Vulkan HDR & LightGrid Architect`

**File Scope:** `src/render/vk_renderer.{h,cpp}`, `src/render/gpu_light_grid.{h,cpp}`, `shaders/light_grid.comp`, `shaders/post_pass.frag`.

### Глубокая постановка задачи
1. **Перевод `hdrImage` с 64 bpp на 32 bpp (`VK_FORMAT_B10G11R11_UFLOAT_PACK32`) без поломки `halfImg_`:**
   - **Координаты (проверены):** `vk_renderer.h:91` (`VkFormat hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT`), `vk_renderer.cpp:104` (`create_render_pass`), `225, 254` (`create_hdr_target`), `260-270` (`hdrSampler` с `VK_FILTER_LINEAR`).
   - Все проходы, пишущие/читающие `hdrImage` (`raymarch_pass.cpp:361-367`, `prop_pass.cpp:285-289`, `verlet_pass.cpp:356-365`, `post_pass.frag`), не используют `DST_ALPHA` и clamp'ят значения `>= 0`.
   - Реализовать runtime-проверку `vkGetPhysicalDeviceFormatProperties` для `VK_FORMAT_B10G11R11_UFLOAT_PACK32` на наличие всех трёх битов (`COLOR_ATTACHMENT_BIT | SAMPLED_IMAGE_BIT | SAMPLED_IMAGE_FILTER_LINEAR_BIT`) в `optimalTilingFeatures` с чистым fallback на `R16G16B16A16_SFLOAT`.
   - **Жёсткий запрет:** NEON-1 не трогает `raymarch_pass.cpp` (`halfImg_[kMaxFramesInFlight][2]` хранит в `.a` знаковый `t < 0` и код грани `1..6` — ему 16F alpha критичен!).
2. **Оптимизация GPU `LightGrid` (`gpu_light_grid.{h,cpp}`, `shaders/light_grid.comp`):**
   - Сейчас `light-grid-ssbo` занимает `64 MiB` (`64×64×64` клеток × `256 B`, `kLightCellSlots = 63`), а динамические огни пересчитываются грубым проходом без разделяемой памяти подгруппы и вызывают `uCellOverflow`.
   - В `light_grid.comp`: использовать shared-memory предфильтрацию света на workgroup + быстрый AABB-vs-toroidal-sphere тест с `wrap_nearest`, приоритизацию самых ярких ламп (`power / dist^2`) при приближении к переполнению `63` слотов, чтобы дальний слабый фонарь никогда не вытеснял ближний свет из клетки.
   - В `gpu_light_grid.cpp` + `vk_renderer.cpp`: замкнуть обратную связь GPU-таймера (`[gpu-timer]`) на `uShadowRayOverride` (`PointLightBuffer` `binding=0`) — мягкий PID-регулятор бюджета теневых лучей на перегруженных кадрах (`> 14 мс` GPU → плавное снижение потолка лучей вместо скачков FPS).
3. **Энергетически-консервативный Dual-Filter Kawase Bloom (`shaders/post_pass.frag`):**
   - Заменить текущий однопроходный `8.5px` фильтр на стабильную порог-функцию с мягким коленом (`Karis average` / luma-firefly clamp до свечения) — гасит единичные субпиксельные «взрывы» спекуляра на рёбрах металла, даёт гладкий аналоговый ореол вокруг `flood_lamp`/`street_lamp` и оставляет CRT HUD / прицел 100% резким.

**DoD:** `run_ninja.bat` 0 варнингов, `ctest` `ladder + source_rules + world_test` PASS, лог `[vk-mem] hdr` показывает вдвое меньший размер, `--prof` сравнение FPS и времени `post_pass`/`light_grid`.

---

## 2. NEON-2 — `Temporal Volumetrics & DDA-Skip Surgeon`

**File Scope:** `src/render/raymarch_pass.{h,cpp}`, `shaders/volumetric_fog.glsl`, `shaders/shadow_march.glsl`, `shaders/eye_medium.glsl`, `shaders/raymarch.frag`. *(Условие координации с NEON-1: не менять public ABI `RaymarchPass::record`, если это ломает `vk_renderer.cpp`; все новые targets/passes инкапсулировать внутри `RaymarchPass`!)*

### Глубокая постановка задачи
1. **Темпоральная репроекция волюметрического тумана и газов (`21.1 мс → <= 4.0 мс`):**
   - В `volumetric_fog.glsl` и `raymarch.frag`: каждый полноэкранный фрагмент при плотном газе/дыме синхронно шагает лучом, вызывая внутри цикла чтение `uGridCells` + `giga_shadow` (причина пика `wall p90 = 21.1 мс` из `performance.md`).
   - Внутри `RaymarchPass`: завести двойной offscreen-таргет половинного/четвертного разрешения (`volImg_[kMaxFramesInFlight]`), рендерить туда волюметрическое рассеяние и плотность среды с **Halton(2,3) + IGN (`ign_jitter`)** смещением шага по глубине.
   - На полноэкранном шаге `raymarch.frag` делать **toroidal-aware репроекцию** (`wrap_nearest` по предыдущей матрице `prevViewProj_`, хранимой в `RaymarchPass`), **neighborhood 3×3 YCoCg/HDR variance clamp** и **bilateral depth/normal upsample** по `halfImg_[f][0].a` + `halfImg_[f][1].a`, чтобы на границах стен, труб и дверей было ровно **0 px** «светящегося ореола».
2. **Иерархический пропуск пустых бриков `8×8×8` в `shadow_march.glsl`:**
   - В `shadow_march.glsl:40-53` УЖЕ привязаны `sOcc` (`sm_brick_non_empty`, `sm_cell_occupied`), но `sm_cell_blocked` / `sm_cell_medium` (`L77-139`) в цикле тратят драгоценные регистры и такты на скалярную дивергенцию 3D DDA (`for (int i = 0; i < 32; ++i)`) даже при входе в разреженные области!
   - Внедрить быстрый 2-уровневый пропуск пустых `8×8×8` макро-бриков и `2×2×2` грубых шагов на длинных лучах `giga_shadow` и `eye_medium_march` без потери точности 1-субвоксельной тени от решёток и проёмов.

**DoD:** `glslc -O` 0 ошибок/варнингов, `source_rules` PASS (0 лишних комментариев), живой прогон `--floor 4 --prof ... --exec "god; sphere methane 5; sphere fire 3; wait 120"` демонстрирует падение времени `raymarch` в `[gpu-timer]` минимум в **2.5×**, плюс `flash` Visual Critic не находит шлейфов гоустинга при резком повороте камеры.

---

## 3. NEON-3 — `VK_EXT_memory_budget & Live Mip Governor`

**File Scope:** `src/render/vk_device.{h,cpp}`, `src/render/material_textures.{h,cpp}`, `src/app/settings_ui.cpp`.

### Глубокая постановка задачи
1. **Честный мониторинг кучи GPU (`VK_KHR_get_physical_device_properties2` + `VK_EXT_memory_budget`):**
   - `src/render/vk_device.{h,cpp}`: аккуратно запросить расширение `VK_EXT_MEMORY_BUDGET_EXTENSION_NAME` на `VkDevice`/`VkPhysicalDevice` с fallback-детектором на случай отсутствия у старых драйверов. Реализовать метод `VkDeviceCtx::query_vram_budget()` возвращающий реальные байты `heapBudget` и `heapUsage` `DEVICE_LOCAL` кучи ОС (а не статический паспортный размер железа!).
2. **Thread-safe горячая перезагрузка `37×3` `.ktx2` mip-пирамиды (`material_textures.{h,cpp}`):**
   - Сейчас `kLowVramBytes = 6656 MiB` фиксирует `mipSkip` намертво при старте. Если на 4–6 ГБ видеокарте пользователь открыл браузер/OBS или переключил настройку в меню, нужно уметь на лету переключать `mipSkip` (`Авто / 2K (0) / 1K (1) / 512 (2)`).
   - Архитектурный вызов: выполнить **безопасную переаллокацию `srgb`/`normal`/`roughness` VkImage + VkImageView + Sampler**, обновление дескрипторов рендер-пасса и строгий баланс `mem_tally` / `mem_untally` строго на безопасной точке синхронизации (`vkDeviceWaitIdle`) без единой гонки, висячей ссылки или падения дескрипторных пулов, и потолочный staging-чанк (убрать гигантские 100+ МиБ одномоментные staging-пики, грузя по 4 слоя за flush!).
3. **Автоматический VRAM Governor & Настройка в CRT-UI (`settings_ui.cpp`):**
   - Порог-гистерезис: при `heapUsage > 0.88 * heapBudget` в режиме «Авто» плавно опускать качество текстур на шаг вниз (`2K → 1K` или `1K → 512`), предотвращая фатальный вылет аллокаций Vulkan в PCIe RAM (падение с 90 до 8 FPS).
   - В `settings_ui.cpp`: добавить честный переключатель качества текстур без тех-жаргона («Качество поверхностей: Авто / Высокое / Среднее / Низкое») и отображение доступной видеопамяти через `ui_shell` паттерны (`settings.ini` I/O со строгой проверкой ошибок без тихих сбоев).

**DoD:** живое переключение качества текстур в `settings_ui` / принудительное снижение по порогу на живом билде, проверка `--prof` что `mem_tally` дельта на переключении exact match (`-148/-37 MiB`), `validation=0`, `source_rules + core_lock + ladder` PASS.

---

## 4. NEON-4 — `Toroidal Floor #7 ("Котельная / Теплоузел") — 128³ Manifold Topology`

**File Scope:** `src/game/floors/boiler/boiler.h`, `src/game/floors/boiler/boiler_gen.cpp`, `src/game/floors/boiler/boiler_module.cpp`, `data/floors.csv` (ровно 1 новая строка в конец + запуск `python tools/gen_floor_table.py`).

### Жёсткие инварианты ядра
- Строго `48` закрытых слов из `tools/module_words.txt` (проверка правилом `(e2)` в `check_source_rules.cmake` — **ЗАПРЕЩЁН `StaticPropTag`**, использовать только `SubVoxelAnchor` + `PropId`).
- `start = 0`, `number = 7` в `data/floors.csv`, материалы `door_steel` и `concrete`, физический расчёт `ride_ms` в колонке `note`.
- Нуль правок ядра вне автогенерируемых `floor_kind.h` / `floor_modules.h` (генерирует `tools/gen_floor_table.py`).

### Глубокая архитектурная задача
1. **Многоуровневая тороидальная геометрия машинного зала (`kDim = 128`, 3 вертикальных яруса с двусветными/трёхсветными котловыми шахтами `14–20 м`):**
   - Вокруг 4 лифтовых шахт `(16/48/80/112)` строятся герметичные посты контроля (`kRoomTagHermetic` со щитами гермозоны и терминалами).
   - Между ними: огромные цилиндровые котлы-резервуары из стали/кирпича/бетона с горячими топками, соединённые 3D-магистралями труб и **подвесными решетчатыми мостками (`tread`, ширина строго `>= 2` клетки = `4 м` без 1-клеточных бутылочных горлышек!)**.
   - Прямые лестничные пролёты/пандусы с шагом `kStep` гарантируют вертикальный переход тела по всем 3 ярусам (никаких вертикальных 3×3 колодцев-ловушек!).
2. **Каскадная физика 4 доменов сетей (`power`, `water`, `gas`, `vent`):**
   - `boiler_module.cpp` регистрирует осмысленные узлы и рёбра всех 4 доменов (`NetworkDomain`) сквозь залы и мостки: от главных коллекторов к насосным секциям и гермопостам — так чтобы подрыв переборки/рубильника физически отсекал ветку освещения/вентиляции крыла!
3. **Алгоритмический скоростной прогон и `StandField`-гарантия:**
   - Сложность генерации + расстановки пропов (`Workbench`, `Lathe`, `WaterValve`, `ElectricalShield`, `FuelBarrel`, `AcidBarrel`, `GasCylinder`, `FloodLamp` и ящиков `boiler_box`) MUST укладываться в **`<= 180 мс`** (пропорционально O(rooms + anchors), без многократного O(N²) перебора всей решётки!).
   - **Математический DoD:** `[zones]` на `--floor 7` даёт `>= 99%` зон в **1 главной связной компоненте**, **0 комнат без места покоя (`4×4×8`)**, **0 парящих тел (`в воздухе 0`)**, `game_test` + `ladder` + `source_rules` + `tables_fresh` зелёные; визуальный критик `flash` подтверждает глубину залов на `--shot --floor 7`.

---

## 5. NEON-5 — `main.cpp Strangler Surgeon + Core-Closure RFC Dossiers`

**File Scope:**
- `src/app/main.cpp` — **СТРОГО верхний диапазон `L194..1397` и его прямые вызовы** (категорически запрещено трогать `--action` `L4592..6100` и `audioSys` / `src/audio/` — это зона Линии Б!).
- Новые чистые модули `src/app/` (подхватываются `GLOB_RECURSE` в `CMakeLists.txt:588` без правки CMake и авто-классом `S` в `ladder`):
  * `src/app/app_prof_stats.{h,cpp}` (`ProfSlot`, `ProfRow`, `FrameMark`, `CarveTiming`, `mask_churn_report`, `regrow_check`, `soak_log` — `main.cpp:194-605`).
  * `src/app/app_light_bridge.{h,cpp}` (`rebuild_static_light_table`, `collect_scene_lights`, `floor_light_rebuild` — `main.cpp:292-409, 618-741, 1057-1077`).
  * `src/app/app_floor_io.{h,cpp}` (`write_floor_file`, `write_floor_file_async`, `apply_floor_file`, `flush_floor_write`, `light_vis_cache_path`, `prune_light_vis_cache` — `main.cpp:792-979`).
  * `src/app/app_particle_bridge.{h,cpp}` (`pack_particles`, `drain_particle_bursts`, `spawn_carve_particles`, `emit_prop_instances`, `merge_ecs_prop_meshes` — `main.cpp:1169-1358`).
- `Docs/CORE_CLOSURE_RFC_DOSSIERS_2026_12_13.md` *(new)*.

### Глубокая постановка задачи
1. **Безопасное распиливание `main.cpp` (минус ~1,100–1,300 строк, `hcycle=0 scycle=0`):**
   - Используя `codebase-memory` (`trace_path`), протрассировать все точки вызова выносимых функций, вынести их с минимальными чистыми структурами-контекстами (без глобальных `extern`-костылей и с полным соблюдением `W`/`hcycle`/`scycle` Лестницы!).
   - В `app_floor_io.cpp`: проаудировать и починить реальные гонки/потерю ошибок в `write_floor_file_async` / `flush_light_vis_store` / `prune_light_vis_cache` (проверка кодов `fclose`, валидация буферов при асинхронном сбросе перед `exit`).
   - Проверить чистоту компиляции новых модулей под жёсткими предупреждениями (`/W4` / отсутствие narrowing casts) и не допустить роста `GIGA_COMMENTS` ни на 1 строку (убирать мёртвые `//`-хвосты при переносе!).
2. **3 глубоких инженерных RFC-досье в ядро (`Docs/CORE_CLOSURE_RFC_DOSSIERS_2026_12_13.md`) по стандарту `AGENTS.md` п.5:**
   - **RFC-A (`Coop Phase 0 CameraTag De-Singletonization`):** полная трассировка `view<CameraTag>` по всему `src/` через `codebase-memory` с точной матрицей перехода на индексированные слоты акторов без слома `M1`/`СТ6`.
   - **RFC-B (`Samosbor Moving-Voxel & Dynamic Destructible Anchor Law`):** математическая формализация переноса `SubVoxelAnchor` при динамической резке/обрушении (`GeomWriter::Samosbor` + обрушения плит) и проверка инвариантов осей.
   - **RFC-C (`econ_sim Finite-Mass & Recipe Arbitrage Proof`):** граф-анализ экономики всех `471` предмета × `77` рецептов крафта × `19` контейнеров на текущих `data/*.csv` с выявлением любых арбитражных петель (если есть — точный список пар + фикс) и математическим доказательством затухания экономики по `NEXT_SESSION.md`!

---

## ПРОТОКОЛ ВЕРИФИКАЦИИ И ПРИЁМКИ ДЛЯ ВСЕХ 5 НЕОНОВ

1. Каждый Неон работает строго по `PROMT_DOLBEZHKI_GH2_COMPACT.md`, использует `codebase-memory` до правки экспорта/диффа и держит свои файлы в жёстком `Disjoint File Scope`.
2. **NEON-1..5 НЕ трогают `build-win/` конкурентно:** правят код → проверяют синтаксис/шейдеры/локальные инварианты → сдают L1 точный список файлов и доказательства.
3. L1 собирает единый `run_ninja.bat` (0 предупреждений), прогоняет **все 11/11 CTest** (`world_test`, `medium_test`, `verlet_test`, `game_test` + 7 гейтов `core_lock`, `ladder`, `tables_fresh`, `csv_columns`, `row_law`, `wired`, `source_rules`), снимает замеры `[gpu-timer]` + `[zones]` для нового этажа `#7` и отправляет кадры слепому `flash` Visual Critic до `PASS`, затем коммитит `--only` в `main`.
