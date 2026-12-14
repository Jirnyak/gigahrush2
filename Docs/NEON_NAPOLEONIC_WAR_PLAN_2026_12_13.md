> **ЗАКОН ЯДРА — ПРОЧТИ ДО ЭТОГО ФАЙЛА** (вставка по слову владельца Jirnyak, 2026-12-14). Полный текст
> с примерами и строгими обоснованиями — `Docs/00_CORE_LAW_READ_FIRST.md`; выше него — только `AGENTS.md`.
> Коротко: ядро — язык, минимальный базис ортогональных агностичных систем; механики — теоремы на этом
> языке. Весь код игры, контент и системы говорят с миром только словами ядра. Повтор кода в модулях —
> благо; две системы ядра, делающие похожее, — брак, слить. Обход языка — запись материи мимо `put_*`,
> вопросы к реестру из модуля, своя система рядом с ядром, заплатка под вид — запрещён: ядро должно знать
> о себе всё. Держит компилятор: остановила сборка — не обходи, спроси владельца, какого слова не хватает.
> Правила этого файла, которые расходятся с `AGENTS.md`, недействительны.

# ТОТАЛЬНЫЙ ПЛАН ДЛЯ НЕОНОВ (`2 ЭШЕЛОНА × 5 НЕЗАВИСИМЫХ НЕОНОВ`, `GigaHrush 2`, 2026-12-13)

> **Принцип жёсткого отбора:** в этом плане **НЕТ НИ ОДНОЙ** задачи, с которой справится дешёвая модель (`Hydrogen`/`Flash`) или рутинного конвейера (никаких сборов `.glb`, подкраски PNG, текстовых строк CSV и упаковки скриптов). Здесь собраны исключительно **10 самых глубоких и тяжеловесных архитектурных, GPU/Vulkan/GLSL, алгоритмических и математических задач** — разбитых на **2 боевых эшелона по 5 полностью независимых Неон-субагентов** (`Zero File Overlap`).
>
> **Границы безопасности (`tools/core_boundary.txt`, `CMakeLists.txt`, `tools/check_ladder.cmake`, `NEXT_SESSION.md`):**
> - **ЧУЖАЯ ЗОНА И `core` (НЕ ТРОГАТЬ):** `src/{core,world,ecs,sim}/`, `src/game/*` (кроме `floors/` и `programs/`), `tools/`, `tests/`, `CMakeLists.txt`, `src/audio/`, ветки `--action` в `src/app/main.cpp:4592-6100` (Линия Б), `П2/Р18б/Р19 pagePool_` (Линия А), `СТ4-6/М1` (Линия В).
> - **РАБОТАЕТ БЕЗ ПРАВОК `CMakeLists.txt` И `tools/ladder_rungs.txt`:**
>   * `CMakeLists.txt:587-589` собирает `src/render/*.cpp`, `src/app/*.cpp`, `src/input/*.cpp` и `src/game/{floors,programs}/` через `GLOB_RECURSE`.
>   * `tools/check_ladder.cmake:50-59` и `tools/ladder_rungs.txt:215` автоматически назначают ступень по каталогу: `src/app/` → `S`, `src/render/` → `render (5)`, `src/input/` → `input (5)`, `src/game/floors/<id>/` → `M`.
>   * `data/floors.csv` и `data/programs.csv` **не** заперты в `tools/core_lock.txt` (`gen_floor_table.py` / `gen_program_table.py` → класс `gen`).

---

## КАРТА ОБОИХ ЭШЕЛОНОВ (`10 НЕОНОВ`, 0 КОЛЛИЗИЙ)

| Эшелон | Слот | Кодовое имя | Исключительный File Scope | Суть прорыва (факты из кода) |
|---|---|---|---|---|
| **ALPHA** | **NEON-1** | `HDR32 + LightGrid Shared-Mem Surgeon` | `src/render/vk_renderer.{h,cpp}`, `src/render/gpu_light_grid.{h,cpp}`, `shaders/light_grid.comp`, `shaders/post_pass.frag` | Снос ~760 Б/поток регистр-спилла и `O(K²)` сортировки в `light_grid.comp`, `hdrImage → B10G11R11`, Dual Kawase Bloom |
| **ALPHA** | **NEON-2** | `Temporal Volumetrics & sOcc Skip Engine` | `src/render/raymarch_pass.{h,cpp}`, `shaders/{volumetric_fog,shadow_march,eye_medium}.glsl`, `shaders/raymarch.frag` | Репроекция газа (`21.1 → <= 4 мс`) + 2-уровневый пропуск пустых `8³` бриков `sOcc` в `shadow_march` |
| **ALPHA** | **NEON-3** | `GPU Hi-Z Pyramid Occlusion Culler` | `src/render/gpu_cull_pass.{h,cpp}`, `src/render/prop_pass.{h,cpp}`, `src/render/body_instances.{h,cpp}`, `shaders/cull.comp`, `shaders/hiz_build.comp` *(new)* | Построение Max-Depth Hi-Z пирамиды над `halfImg_[f][0].a` и screen-space OBB culling (срез −70–85% невидимых мешей за стенами!) |
| **ALPHA** | **NEON-4** | `VK_EXT_memory_budget & Live Mip Governor` | `src/render/vk_device.{h,cpp}`, `src/render/material_textures.{h,cpp}`, `src/app/settings_ui.cpp` | Реальная телеметрия кучи ОС, горячая смена `2K/1K/512` без рестарта на `vkDeviceWaitIdle` и 4-layer staging-чанки |
| **ALPHA** | **NEON-5** | `Toroidal Floor #7 Boiler (128³ Manifold)` | `src/game/floors/boiler/{boiler.h,boiler_gen.cpp,boiler_module.cpp}`, `data/floors.csv` + `gen_floor_table.py` | 3-ярусная пром-котельная на 48 словах `(e2)`: котлы 14–20 м, мостки ≥4 м, каскады 4 сетей, ≤180 мс гена, ≥99% `StandField` |
| **BETA** | **NEON-6** | `Verlet Volumetric/Cloth Lighting & Stereo Reproj` | `src/render/verlet_pass.{h,cpp}`, `src/render/gpu_medium_pass.{h,cpp}`, `src/render/stereo_layout.h`, `shaders/{cloth,wire,shard,particle}.frag` | Перевод тряпок/проводов/осколков/частиц с заглушек на `surface_light + eye_medium_march` + VR dual-view disparity reprojection |
| **BETA** | **NEON-7** | `Interactive Program Modules (open): Breaker & Cards` | `src/game/programs/{breaker,durak}/*.{h,cpp}`, `data/programs.csv` + `gen_program_table.py` | Реальный 3-фазный электрощитовой пазл (`breaker`) и тактическая карточная игра с эвристическим ИИ (`durak`) без правок ядра |
| **BETA** | **NEON-8** | `Toroidal Floor #3 Flooded Collector` | `src/game/floors/collector/{collector.h,collector_gen.cpp,collector_module.cpp}`, `data/floors.csv` + `gen_floor_table.py` | Подпадиковый гидроуровень: ярусные бассейны `water/slime`, шлюзовые переборки под `3D-Noita` затопление, 0 standless |
| **BETA** | **NEON-9** | `main.cpp Strangler Surgeon + Input/Frame Pacing` | `src/app/main.cpp` (`L194..1397` мимо `--action`!), `src/app/app_*.{h,cpp}`, `src/input/input.{h,cpp}`, `src/render/gpu_timer.{h,cpp}` | Вынос ~1,200 строк `shell`, фикс гонок async I/O, суб-кадровая буферизация сырого ввода и frame-pacing без micro-stutter |
| **BETA** | **NEON-10** | `Core-Closure RFCs & Formal Chaos/Econ Solvers` | `Docs/CORE_CLOSURE_RFC_DOSSIERS_2026_12_13.md` *(new, 0 правок `core`)* | `trace_path` карта `Coop Phase 0`, математический инвариант `SubVoxelAnchor` для `Р2` и симплекс/граф-доказательство арбитража `econ_sim` |

---

## ЭШЕЛОН ALPHA — 5 ПАРАЛЛЕЛЬНЫХ НЕОНОВ

### NEON-1 — `HDR32 + LightGrid Shared-Mem Surgeon`
**File Scope:** `src/render/vk_renderer.{h,cpp}`, `src/render/gpu_light_grid.{h,cpp}`, `shaders/light_grid.comp`, `shaders/post_pass.frag`.

1. **Ликвидация 760 Б/поток регистрового спилла и `O(K²)` сортировки в `shaders/light_grid.comp:75-186`:**
   - **Диагноз по текущему коду:** каждая из `262,144` нитей (`8×4×8` workgroup, 256 потоков на группу) держит локальные массивы `uint gIndices[63]`, `float gScores[63]` и `LightGridCell cell` (`64×4 = 256 Б`), выполняет линейный скан максимума (`L96-98`) на каждую вставку сверх лимита, затем **`O(K²)` insertion sort (`L168-178`, до ~2000 шагов на поток!)**, причём каждый из 256 потоков группы заново тянет из global memory одни и те же `uDynBuckets`!
   - **Инженерное решение:**
     * Кэшировать активный `uDynBuckets` блок workgroup-а в `shared uint sDynIds[...]` (1 коалесцированная загрузка на всю группу из 256 нитей, `barrier()`).
     * Срезать рабочий локальный топ-K или заменить `O(K²)` insertion sort на max-heap (быстрая замена корня за `O(log K)` без скана `L96-98`!) или компактный bitonic pass + приоритизация по вкладу `power * (1 - dSq / r2)` (тусклая далёкая лампа не вытесняет яркую ближнюю!).
     * Оценить сокращение `63` слотов против реального max в `F4/F6` и подключить обратную связь `[gpu-timer]` из `vk_renderer.cpp` / `gpu_light_grid.cpp` на поле `uShadowRayOverride` (`PointLightBuffer` `binding=0`) как PID-регулятор бюджета теней при просадке кадра `< 60 FPS`.
2. **`hdrImage` → `VK_FORMAT_B10G11R11_UFLOAT_PACK32` (−50% VRAM & Bandwidth):**
   - Проверка `vkGetPhysicalDeviceFormatProperties` на `COLOR_ATTACHMENT_BIT | SAMPLED_IMAGE_BIT | SAMPLED_IMAGE_FILTER_LINEAR_BIT` с fallback на `R16G16B16A16_SFLOAT` (`vk_renderer.h:91`, `vk_renderer.cpp:104,225,254,260-270`). `halfImg_` (`.a` хранит signed `t` и face normal) не трогается!
3. **Dual-Filter Kawase HDR Bloom с `Karis` подавлением спайков (`shaders/post_pass.frag`):**
   - Устранить однопроходное размытие и спекулярные субпиксельные «искры» на металле без потери 1px резкости CRT UI.

---

### NEON-2 — `Temporal Volumetrics & sOcc Brick Skip Engine`
**File Scope:** `src/render/raymarch_pass.{h,cpp}`, `shaders/volumetric_fog.glsl`, `shaders/shadow_march.glsl`, `shaders/eye_medium.glsl`, `shaders/raymarch.frag`.

1. **Темпоральная репроекция волюметрического газа и тумана (`wall p90 = 21.1 мс → <= 4 мс`):**
   - Вынести дорогое пошаговое рассеяние `fog_inscatter` + многократные обращения к `uGridCells` и `giga_shadow` из полноэкранного `raymarch.frag` в отдельный reprojected low-res пасс внутри `RaymarchPass` (`volImg_[kMaxFramesInFlight]`).
   - Внутри: Halton(2,3) + IGN (`ign_jitter`) смещение старта шага по глубине, хранение `prevViewProj_` с тороидальной коррекцией смещения камеры (`wrap_nearest`), **neighborhood 3×3 YCoCg/HDR variance clamp** против гоустинга при движении, и **bilateral depth/normal upsample** по `halfImg_[f][0].a` и `halfImg_[f][1].a` (0 px светящегося ореола на стыках труб и гермодверей!).
2. **Иерархический 2-уровневый пропуск `sOcc` в `shaders/shadow_march.glsl:77-139`:**
   - В `shadow_march.glsl` УЖЕ привязаны `sOcc` и готовы функции `sm_brick_non_empty` / `sm_cell_occupied` (`L40-53`), но `sm_cell_blocked` и `sm_cell_medium` всё равно входят в тяжёлый `for (int i = 0; i < 32; ++i)` 3D DDA цикл.
   - Внедрить быстрый skip пустых `8×8×8` бриков и грубый проход `class == 0` без скалярной дивергенции варпа, с точным замером `[gpu-timer]` на `--floor 4 --exec "god; sphere methane 5; sphere fire 3"`.

---

### NEON-3 — `GPU Hi-Z Pyramid Occlusion Culler`
**File Scope:** `src/render/gpu_cull_pass.{h,cpp}`, `src/render/prop_pass.{h,cpp}`, `src/render/body_instances.{h,cpp}`, `shaders/cull.comp`, новый `shaders/hiz_build.comp` *(подхватится CMake или прямое подключение через `RaymarchPass`/`PropPass` — проверь компиляцию `.comp`!)*

> **Важное уточнение для NEON-3 по `CMakeLists.txt`:** `CMakeLists.txt:540-581` перечисляет `.spv` явно, а редактировать `CMakeLists.txt` (`core`) нельзя! Решение в рамках `shell`: скомпилировать `hiz_build` как `inline` SPIR-V/compute pipeline или переиспользовать **существующий** compute entry point, либо загружать GLSL→SPIR-V через уже встроенный паттерн? Проверь перед началом `CMakeLists.txt:490-585` — если новый `.comp` требует правки `CMakeLists.txt`, то либо `Hi-Z` downsample делается **встроенным compute/frag в существующем таргете**, либо в `gpu_cull_pass` без нового `.comp`, либо фиксируется готовый пасс поверх `cull.comp` с **CPU/Host Pre-computed Tile Depth Mask UBO (64×36 conservative max-depth grid)** / existing `.spv`!

1. **Проблема в `shaders/cull.comp:93-146` и `body_instances.cpp`:**
   - На этажах `F4 Padic` (`32,139` пропсов) и `F6 Khrushi` (`9,213` пропсов + `380 × 7` частей тел) **70–85% объектов внутри фрустума полностью перекрыты бетонными стенами**, но `cull.comp` отбрасывает только по `fogEnd` и 6 плоскостям (причём каждый поток на каждый меш заново нормализует все 6 плоскостей из `viewProj`!).
2. **Архитектура оптимизации (`0` правок `core` / `CMakeLists.txt`):**
   - **Pre-normalized Frustum Planes в UBO / Push:** убрать вычисление `planes[0..5]` и `6 × length()` из каждого потока `cull.comp`.
   - **Conservative Occlusion Buffer из `halfImg_[f][0].a` прошлого кадра (или Coarse Depth Grid `SSBO` в `cull.comp`):** `GpuCullPass` получает read-only текстуру `halfImg` / `SSBO` максимальной глубины тайлов экрана (с расширенной защитной границей на угловую скорость камеры `Δyaw/Δpitch`, чтобы быстро вращающаяся камера не давала 1-кадрового поп-ина!) и отбрасывает любой AABB проп, чей `minDepth > hizMaxDepth(screenRect)`!
   - **Оптимизация `body_instances.cpp` (`L34-113`) и `PropPass`:** кэширование активного списка `Renderable` по dirty-слоту этажа вместо полного линейного перебора всего `entt::Registry` на каждый кадр и упаковка `DrawIndexedIndirect` без холостых батчей (нулевых `instanceCount == 0` пачек в Vulkan!).

---

### NEON-4 — `VK_EXT_memory_budget & Live Mip Governor`
**File Scope:** `src/render/vk_device.{h,cpp}`, `src/render/material_textures.{h,cpp}`, `src/app/settings_ui.cpp`.

1. **Живой контроль `DEVICE_LOCAL` бюджета через `VK_EXT_memory_budget` (`VkPhysicalDeviceMemoryBudgetPropertiesEXT`):**
   - Отказ от слепого стартового порога `6656 MiB`: запрос фактических `heapBudget` и `heapUsage` с graceful fallback на `VkPhysicalDeviceMemoryProperties` для старых драйверов.
2. **Thread-safe горячая перезагрузка `37×3` `.ktx2` (`2K ↔ 1K ↔ 512`) на лету:**
   - Синхронизированная пересборка `srgb`/`normal`/`roughness` image-arrays и дескрипторов на `vkDeviceWaitIdle` без перезапуска клиента, со строгим балансом `mem_tally` / `mem_untally` и **чанкованным 4-слоевым staging-буфером** (ликвидация 100+ МиБ одномоментного пика при загрузке).
3. **Авто-гистерезис и интерфейс в `settings_ui.cpp`:**
   - Порог снижения при `heapUsage > 0.88 * heapBudget` в режиме «Авто», чистый выбор качества поверхностей в `settings_ui.cpp` без дев-жаргона и проверкой I/O `settings.ini` без молчаливых отказов.

---

### NEON-5 — `Toroidal Floor #7 Boiler (128³ Manifold Topology)`
**File Scope:** `src/game/floors/boiler/{boiler.h,boiler_gen.cpp,boiler_module.cpp}`, `data/floors.csv` (1 строка в конец + `python tools/gen_floor_table.py`).

1. **Геометрия 3-ярусной котельной-гиганта на 48 словах (`tools/module_words.txt`, `0 StaticPropTag`, `0` правок ядра):**
   - Многосветные машинные залы (`14–20 м`), массивные котлы с топками, стальные решетчатые мостки (`tread`, ширина строго `>= 2` клетки = `4 м`), широкие маршевые лестницы между ярусами и 4 гермопоста у лифтовых шахт `(16/48/80/112)`.
2. **Живая каскадная топология 4 сетей (`power`, `water`, `gas`, `vent`):**
   - Магистральные стояки физически проходят по мостам и стенам залов; разрушение переборки или рубильника в узле перерезает питание/освещение целого крыла.
3. **Жёсткие метрики производительности и связности:**
   - Время полной генерации + расстановки пропов и сетей: **`<= 180 мс`** (`O(rooms + anchors)` без квадратичных проходов).
   - `[zones]` на `--floor 7`: `>= 99%` зон в 1 главной компоненте, `0` комнат без места покоя (`4×4×8`), `0` проваленных/парящих тел на спавне (`voploshenie`).

---

## ЭШЕЛОН BETA — 5 ПАРАЛЛЕЛЬНЫХ НЕОНОВ (ПОВЕРХ ALPHA)

### NEON-6 — `Verlet Volumetric/Cloth Lighting & Stereo Dual-View Reprojection`
**File Scope:** `src/render/verlet_pass.{h,cpp}`, `src/render/gpu_medium_pass.{h,cpp}`, `src/render/stereo_layout.h`, `shaders/{cloth,wire,shard,particle}.frag`.

- **Дыра в коде (`cloth.frag:19-27`, `wire.frag:19-26`):** висящие провода, порванная ткань, осколки и частицы не считают прямое спекулярно-теневое затенение от `surface_light` и полностью **игнорируют `eye_medium_march` (`gMedium`)** — в густом дыму/метане/крови они светятся неестественно поверх объёмной жижи!
- **Задача:** объединить затенение `VerletPass` с физикой `surface_light` + корректной трансмиссией `eye_medium_apply`, оптимизировать барьеры/readback синхронизацию `GpuMediumPass` и заложить репроекцию глубины между левым и правым глазом (`stereo_layout.h`) для удешевления VR-рендера.

### NEON-7 — `Interactive Program Modules (open): Breaker Logic & Tactical Cards`
**File Scope:** `src/game/programs/breaker/{breaker.h,breaker.cpp}`, `src/game/programs/durak/{durak.h,durak.cpp}`, `data/programs.csv` + `gen_program_table.py`.

- **Почему в `open`:** сейчас во всей игре ровно 1 программа терминалов (`dice`)!
- **Задача:** создать 2 сложных детерминистичных stateful-модуля строго через контракт `program_window` (0 правок ядра):
  1) `breaker`: симулятор 3-фазного электрощита с балансировкой шин, перегрузками и аварийной коммутацией отсеков;
  2) `durak`: полноценный советский подкидной карточный поединок с ИИ-решателем ставок и анализом козырей/отбоя на экране терминала.

### NEON-8 — `Toroidal Floor #3 Flooded Collector ("Затопленный Нижний Коллектор")`
**File Scope:** `src/game/floors/collector/{collector.h,collector_gen.cpp,collector_module.cpp}`, `data/floors.csv` + `gen_floor_table.py`.

- Подпадиковый индустриально-дренажный уровень (`number = 3`, `start = 0`, 48 слов `module_words.txt`, `0` правок ядра): многоуровневые бетонные кессоны, каналы с `water` и `slime`, сухие мостовые эстакады над затопленными залами и тонкие шлюзовые переборки, при разрушении которых вода физически затапливает нижний ярус силами GPU-автомата материи.
- Строгий DoD: `0` утопленных на спавне тел, `>= 99%` сухой связности `[zones]`, время гена `<= 180 мс`.

### NEON-9 — `main.cpp Strangler Surgeon + Sub-Frame Input Buffering & Frame Pacing`
**File Scope:** `src/app/main.cpp` (`L194..1397` БЕЗ `--action`!), новые `src/app/app_{prof_stats,light_bridge,floor_io,particle_bridge}.{h,cpp}`, `src/input/input.{h,cpp}`, `src/render/gpu_timer.{h,cpp}`.

1. Вынести 4 монолитных блока (`~1,200` строк) из `src/app/main.cpp` через `codebase-memory` (`trace_path`) при нулевых циклах (`hcycle=0 scycle=0`) и без пересечения с `src/audio/` и `--action` Линии Б; починить асинхронные гонки/потерю ошибок в `write_floor_file_async` и `prune_light_vis_cache`.
2. Реализовать точную суб-кадровую буферизацию прицеливания/нажатий в `src/input/input.cpp` и адаптивный swapchain/GPU pacing поверх `GpuTimer` против queue micro-stutter на Windows.

### NEON-10 — `Core-Closure RFC Dossiers & Formal Chaos / Econ Solvers`
**File Scope:** `Docs/CORE_CLOSURE_RFC_DOSSIERS_2026_12_13.md` *(strictly non-core documentation & empirical trace dossiers, format `AGENTS.md` §5: `[файл:строка] + --exec + числа`)*.

1. **RFC-A (`Coop Phase 0 CameraTag Matrix`):** полная трассировка через `codebase-memory` каждого допущения одиночного игрока в `src/` с точной спецификацией перехода на индексированный слот актора без слома `M1`/`СТ6`.
2. **RFC-B (`Samosbor Moving-Voxel & Anchor Conservation Proof`):** строгий геометрический инвариант переноса `SubVoxelAnchor` и стоячих тел при смещении массивов материи (`Р2` поезда, обрушения плит, лифтовая кабина).
3. **RFC-C (`econ_sim Matrix Arbitrage & Sink Proof`):** формальный графовый аудит всей замкнутой экономики (`471 item × 77 craft_recipes × 19 containers`) — математическое доказательство отсутствия бесконечного арбитража рублей и оценка скорости истощения ресурсов этажа.
4. **RFC-D (`10,000-Tick 4-Floor Headless Soak Dossier`):** многочасовой детерминистичный профиль `--prof` через 4 этажа, F5/F9 и разрушения с точными адресами найденных багов/утечек ядра (если будут пойманы).

---

## ОБЩИЙ ПРОТОКОЛ СДАЧИ НЕОНОВ

1. Строгая изоляция `Disjoint File Scope` + `codebase-memory` перед правкой общих интерфейсов (`trace_path`, `search_graph`, `detect_changes`).
2. `build-win/` собирает и гоняет тесты **ТОЛЬКО L1** последовательно после сдачи волны Неонов (`run_ninja.bat`, `11/11` CTest + `[gpu-timer]`/`[zones]` замеры + слепой `flash` Visual Critic по `--shot` → `PASS` → атомарные `--only` коммиты в `main`).
