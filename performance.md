# Performance — Resource model & the O(n) contract

> **Сверка:** `gpu_gas_pass` и CPU `fluid.{h,cpp}` УДАЛЕНЫ (CANON S16.7) —
> жидкости, газы и рыхлое (`rubble_*`) идут в едином GPU-автомате
> `GpuMediumPass` (`src/render/gpu_medium_pass.h`, `shaders/medium_sim.comp`);
> CPU-диффузия запаха (`"danger"`, `DiffusionDriver`) остаётся с quiet-gate.
> `parallel_for` используют `zone_nav.cpp` (`bake_zone_dist`), `clearance.cpp`,
> `destruct.cpp` (`collect_mobile_support_cells`), `floor_awaken.cpp` и
> `light_vis_bake.cpp` (`world/nav.cpp` удалён 2026-10-12). §Two regimes:
> вместо `nav::AsyncBake` работает `RebakeScheduler` (`src/game/rebake.h`) —
> O(1) `ClearanceField::patch` + `LightVisPatch` + фоновый ребейк `ZoneNav` со
> свапом без заморозки. Числа §физика (77%) устарели — рычаги 1–3 взяты (см.
> [physics.md](physics.md)).

The single most important framing for every design decision in gigahrush2. It is
a **native C++/Vulkan desktop game** — not a web/wasm build, not a mobile port.
That changes what "optimize" means, and the whole engine leans into it.

- **Architecture:** карта кода `python3 tools/code_map.py` (архив прозы — [history/SKELETON.md](history/SKELETON.md))
- **Rules:** [AGENTS.md](AGENTS.md) §Performance first

## The resource budget

| Resource | Budget | Consequence |
|----------|--------|-------------|
| **Disk / storage** | Effectively unlimited | Persist visited floors cleanly (`floor_<N>.sav` v9 uses delta geometry over deterministic generation + RLE fallback; `run.sav` v31 stores run state + macro pool). |
| **GPU** | Effectively unlimited — **draw *and* compute** | Raymarch the `VoxelMirror`, run lighting/shadows, and run the S16 cellular medium automaton (`GpuMediumPass` + `medium_sim.comp`) in-place over `VoxelMirror::pagePool`. Pool capacity scales on demand via `fit_pool_` (`voxel_mirror.cpp`) within VRAM spill threshold and `maxStorageBufferRange`. |
| **RAM** | ~8 GB soft guideline (16–32 GB hard, [problems.md](problems.md) §89.4) | Generous for dense 128³ macro structures and `ZoneNav` / `SubField`s without cramping systems. |
| **CPU** | **The real bottleneck — spent on _agents_** | Every per-tick cost matters. CPU runs live **agents** (player + embodied NPCs/mobs: `guide_step`, swept-AABB `physics_step`, `rigid_body_step` with F1 presence bubble). The agent tick must stay **O(n)** in live agents. |
| **Load time** | **Unbounded / async-hidden** | Expensive precomputation runs at floor entry or asynchronously in `RebakeScheduler` / `start_prebuild` during elevator travel, not in the sim tick. |

## The compute split — CPU runs agents, GPU runs fields

The active floor runs two engines at once, on the two different processors, and
the split is deliberate:

- **CPU → agents.** The player and the ~16k embodied NPCs/mobs on the live floor.
  Per tick: movement, swept-AABB collision against the sub-voxel masks
  ([physics.md](physics.md)), AI/steering, and the nav lookups baked at load.
  This is **O(n) in live agents** and it is what the **8 ms (125 Hz)** budget is
  spent on — exactly 8 ms, because `kSimHz = 125` makes the step an integer
  number of milliseconds ([src/core/tick.h](src/core/tick.h)). Measured (M2 Pro,
  honest crowd bench — `tests/sim_bench.cpp`): 16k agents wandering with the *real*
  `physics_step` cost **10.5 ms single-thread (131 % of the 8 ms budget → one core
  is not enough)** but **~1.5 ms across 8–12 threads** (6.5×, knee at 8 = the 6
  performance cores) — ~19 % of budget. So the agent tick MUST be threaded; once it
  is, 16k agents/floor is comfortable. **The agent-count headroom figure needs a
  re-run before it is quoted again:** the retired "~86k" was projected against the
  old 8.33 ms budget. The `1.0f / 120.0f` literal is FIXED — `tests/sim_bench.cpp:60`
  is now `constexpr float kDt = kSimDt;` — but the benchmark's results-table header
  still prints `@120Hz @60Hz` over numbers computed at 125 Hz, and its `FAITHFUL`
  verdict compares RUNTIMES, not trajectories ([problems.md] §36), so the multicore
  figure is not yet a number to quote either.

  **The agent tick is still SINGLE-THREADED.** `core/jobs.h`'s `parallel_for` is
  used in load/rebake paths (`zone_nav.cpp`, `clearance.cpp`, `destruct.cpp`
  `collect_mobile_support_cells`, `floor_awaken.cpp`, `light_vis_bake.cpp`),
  while `physics_step`, `rigid_body_step`, `guide_step`, and AI steps run on the
  main thread (with F1 presence bubble `"ragdolls:chains"` keeping distant quiet
  ragdoll chains suspended at zero solver cost, [src/sim/rigid.cpp](src/sim/rigid.cpp)).
- **GPU → cellular medium.** Fluids, gases, and loose `rubble_*` debris run
  on the GPU in `GpuMediumPass` (`shaders/medium_sim.comp`) over `VoxelMirror`'s
  `pagePool`, updating CPU `"sub_material"` and macro aggregates `"medium_level"`
  / `"medium_mobile"` via a fenced two-way readback seam ([fluid.md](fluid.md)).
  CPU `"danger"` scent diffusion runs on a 5 Hz coarse cadence with a quiet-floor
  gate and zero-group skip ([diffusion.md](diffusion.md)).

**Everything is cells.** Fluids, gases, heat, destructibility — all of it is the
same dense macro grid ([voxels.md](voxels.md)) advanced by GPU stencils, not
bespoke systems. One uniform substrate, one code path.

**The dense sub-voxel wall.** Dense fields are cheap *at macro resolution*: 128³
= 2 M cells, 2–8 MB per field, hundreds affordable in 8 GB. They are ruinous *at
sub-voxel resolution*: a 1024³ dense field (128³ × 8³) is ~1.07 **billion** cells
— ~1 GB per byte-field and hundreds of ms per pass. So **fields live on the macro
grid**; the 8³ sub-voxel layer stays a *sparse* occupancy mask / collision
boundary / GPU-resident render detail — never a second dense simulation grid.
This, not N, is the real scaling wall (see §Active-floor sizing).

## Consequences for the data model

**Prefer dense over sparse.** With unlimited disk and an 8 GB RAM budget, the old
web-era instinct to store things sparsely (lazily-allocated per-cell buffers,
hash maps of "only the interesting cells") is the wrong default. A flat, dense,
fully-populated array is simpler, more cache-friendly, branch-free to index, and
trivially serializable. Reach for dense first; only fall back to sparse when a
dense layout genuinely blows the RAM budget.

- A `128³` scalar field is ~2 M cells. One `float` field = **8 MB**; one byte
  field = **2 MB**. You can afford *hundreds* of dense fields in 8 GB. So a new
  world quantity (temperature, fog, light, blood saturation) is just another
  dense `128³` field ([fields.md](fields.md)) — never a sparse side-table.
- **Blood/urine/stains & sub-voxel materials:** dense-at-sub-res (`1024³` ≈ 1 GB
  per byte-field) remains forbidden. Instead, per-sub-voxel materials
  (`"sub_material"`, `uint16_t`) and stains (`"stain"`, `StainRGB`,
  [src/world/stain.h](src/world/stain.h)) use `SubField<T>` ([fields.md](fields.md))
  — dense 8 MB page table at macro resolution, sparse 8³ pages only where
  mixed/painted, mirrored to GPU (`VoxelMirror` sizes `pagePool` on demand via
  `fit_pool_` as a power of two above demand, instead of allocating 2 GiB up
  front on sparse floors like Khrushi/Blame; `stainPool_` is capped at
  `kStainPageCap = 16384` pages = 32 MiB). Uniform/all-zero pages collapse via
  `floor_awaken`, `settle_uniform_pages`, and the background collapse cursor.
- The macro grid itself is already dense SoA ([voxels.md](voxels.md)); keep new
  world state in the same shape.

**Elegance, universality, minimalism.** Data-oriented design is the aesthetic:
one flat array, one uniform rule, no special cases. A dense field that treats
every cell identically beats a sparse structure with allocation, presence
checks, and eviction — even when "most cells are empty". Fewer branches, one code
path, trivially parallelizable.

## Consequences for algorithms — bake at load, tick in O(n)

Load time is free; tick time is sacred. So **move all expensive precomputation
into world load or background worker bakes** and bake the results into flat
memory / tables that the tick reads in O(1):

- **Navigation / BFS.** Never run BFS, A*, or O(W²) pathfinding *during* the
  agent tick. Bake `ZoneNav` (`ZonePartition`, `ZoneGraph`, two-level sectorized
  `ZoneDist`, and per-zone `ZoneFlow` planes, [nav.md](nav.md)) at floor entry
  or asynchronously in `RebakeScheduler` ([src/game/rebake.h](src/game/rebake.h)),
  so `guide_step` reads two tables per tick.
- **Lighting.** Bake light emitter fields (`EmitterField`) and lamp visibility
  (`LightVisBake`, with disk cache and partial `LightVisPatch` on carve);
  dynamic lighting/shadows are a GPU concern ([render.md](render.md)), not a CPU
  tick cost.
- **The tick is O(n).** Each simulation step must be linear in the number of live
  entities and active cells — a single pass over contiguous arrays via EnTT
  views. No per-entity search, no nested scans, no per-frame allocation in hot
  paths. If a feature seems to need worse than O(n) at tick time, push its cost
  into load/rebake or GPU compute instead.

### Two regimes of re-bake — Fresh at entry, background snapshot in play

Baking derived caches (`ZoneNav` / `LightVisBake`) has **two regimes** inside
`RebakeScheduler` ([src/game/rebake.h](src/game/rebake.h)), without ever
freezing the simulation (`doors.frozen` is dead):

1. **Fresh bake — at floor entry (and elevator prebuild).** Runs on all cores
   (with `start_prebuild` preparing the next floor's world half during elevator
   travel, and `lightAsync` optionally baking `LightVisBake` on the worker).
   Swaps `ZoneNav` and `LightVisBake` atomically on the main thread when ready.

2. **Background Rebake & LightPatch — during play, for destructibility.** When
   geometry mutates (`patch_carved_cells`), `ClearanceField::patch` updates in
   O(1) on the main thread and bumps `worldGen_`. A quiet debounce
   (`kLightPatchQuietTicks = 32` for `LightVisPatch`, `kRebakeQuietTicks = 256`
   or deadline `kRebakeDeadlineTicks = 3072` for full `Rebake`) launches a
   worker over value snapshots (`ClearanceField` 4 MiB, `FloorRooms` 4 MiB, and
   resident `shadowGrid_` synced O(1) on dirty cells). The live crowd keeps
   walking on the stale `ZoneNav` with zero stall until `step()` swaps the new
   bake on the main thread. **Eventually-consistent, never a freeze.**

## Active-floor sizing — why N = 128

Only **one** floor is live at a time ([floors.md](floors.md)); depth comes from
the W-stack of many 128³ floors, not from a bigger floor. So the question is what
single N³ the *active* floor should be. **N = 128.** The table (per live floor,
66 B/cell = 2 B `CellType` + 64 B sub-voxel mask):

| N   | cells   | world span | cell RAM | one float field | render surface scan |
|-----|---------|------------|----------|-----------------|---------------------|
| 128 | 2.10 M  | 256 m      | 138 MB   | 8.4 MB          | 2.10 M / frame      |
| 160 | 4.10 M  | 320 m      | 270 MB   | 16 MB           | 4.10 M / frame      |
| 192 | 7.08 M  | 384 m      | 467 MB   | 28 MB           | 7.08 M / frame      |
| 256 | 16.8 M  | 512 m      | 1.11 GB  | 67 MB           | 16.8 M / frame      |

**What breaks first, in order:**

1. **The renderer's O(N³) surface scan** — GONE as of 2026-08-01: the raymarch
   migration deleted the mesher entirely. The world is drawn per pixel from the
   GPU voxel mirror, so render cost scales with resolution and ray length (the
   fog radius), not with N³ per frame; world mutation costs 64 B per dirty cell
   of upload. The N-walls that remain are the ones below.
2. **Sub-voxel mask RAM.** 138 MB → 1.11 GB going 128 → 256. Fine for *one* live
   floor; fatal if several were resident.
3. *(not GPU fields)* — a dense macro field even at 256³ is 67 MB and a few GPU
   passes, so **the GPU does not gate N**. Nor do agents: 16k is a population
   choice, not an N choice (§The compute split).

So N = 128 is the sweet spot: 256 m across, 138 MB, both the render scan and the
RAM comfortable, matching the reference's proven one-floor-live model. Going to
256 is possible *only* behind a chunked renderer, and buys floor *size*, not more
simulation — which we do not need, because depth is the W-stack. The real scaling
wall is the **dense sub-voxel field** (§The compute split), not N.

## Why this matters at scale

The target is a large world (128³ macro cells × 8³ sub-voxels ≈ a billion
sub-cells) with a large NPC population ([macrosim.md](macrosim.md)). Only a dense
data model baked at load and ticked in O(n) holds 60 FPS render + a fast sim tick
on a CPU-bound machine. Every "store it sparse to save memory" or "recompute it
each frame to save load time" shortcut trades the cheap resource (disk/RAM/load)
for the scarce one (CPU tick) — exactly backwards.

## First question when the frame time collapses: WHICH BINARY?

Measured 2026-08-05 on floor 0, identical code and scene, `--shot` slope over
60→360 frames:

| Tree | CPU ms/frame | FPS |
|---|---|---|
| `-DCMAKE_BUILD_TYPE=Debug` (`-g`, no `-O`) | 62.2 | ~16 |
| `-DCMAKE_BUILD_TYPE=Release` (`-O3 -flto=thin`) | 5.9 | ~170 |

**A Debug tree is ~10x slower and looks exactly like a regression in whatever
landed last** — the sim is a mesh of tiny header functions (`wrap_macro`,
`wrapi`, `MacroGrid::mask`, `SubMask::test`), and at `-O0` every one becomes an
out-of-line call. A profile of the Debug binary spends 77% of the main thread in
`physics_step → sweep_axis → voxel_solid`, most of it inside those stubs.

`build/` carries the type in its cache, so it stays whatever it was configured
as until someone reconfigures — a rebuild will not tell you. Hence the app now
prints `[build] optimized` / `[build] DEBUG …` at launch and paints the warning
next to the HUD's FPS counter. When the number looks wrong, read that line
before reading the diff.

**Method note:** measure with the `--shot` SLOPE, never one run — a single run
buries per-frame cost under ~2.5 s (Release) or ~21 s (Debug) of load. Two runs
at different `--frames` and a subtraction give the honest per-frame number.
`/usr/bin/sample <pid>` on a long `--shot` run names the hot function in seconds
and is the cheapest way to tell "my change is slow" from "this build is slow".

**Опорный кадр для проб вида** — `--shot … --frames 8 --step 4 --floor 5 --no-hud --no-sound`.
`--step N` (1…8) даёт каждому кадру ровно N тиков симуляции; без него число тиков берётся с
настенных часов, и кадр под нагрузкой не повторяется (2026-12-18: три прогона — три файла,
59–71 % пикселей). С флагом три прогона побитово равны. Время кадра с `--step` не замеряют: оно
больше не игровое.

## Слоты тика между прогонами НЕ сравниваются, если изменилась загрузка

Замер 2026-11-12, M2 Pro (8 быстрых ядер + 4 энергоэффективных), геометрия
хрущей, `--shot`, звук=0. Лечение сняло с прохода прогулки полмиллисекунды на
тик — и профиль ответил **утроением всех остальных слотов**:

| слот, мс | до лечения | после | принудительно на медленных ядрах |
|---|---|---|---|
| physics | 0.31 | 1.00 | 1.05 |
| acoustics | 0.09 | 0.30 | 0.41 |
| place | 0.08 | 0.21 | 0.25 |
| кадр (медиана) | 9.7 | 11.0 | 10.8 |

Третий столбец снят командой `taskpolicy -c utility build/gigahrush2 …` и
совпадает со вторым: **после лечения главный поток жил на медленных ядрах**.
Сцена ограничена GPU (поток ждёт кадр ~8 мс из 10), работы у него стало
меньше, и планировщик увёз его туда, где миллисекунда стоит три. Код при этом
не стал медленнее ни на строку.

Что из этого следует:

1. **Одинаковое утроение НЕСВЯЗАННЫХ слотов — подпись ядра, а не кода.**
   Физика, восприятие и ходьба по делу не имеют общего кода; если они выросли
   в одно и то же число раз, изменилось то, на чём они исполняются. Проверка
   — прогон под `taskpolicy -c utility`: совпал профиль — причина найдена.
2. **Цену прохода между прогонами сравнивают по СЧЁТЧИКАМ РАБОТЫ** (сколько
   сущностей посещено, сколько маршей сделано, сколько клеток перебрано) или
   на стенде без окна (`sim_bench`, `perceive_bench`), где поток загружен
   целиком и ядро под ним одно. Миллисекунды слота годятся для сравнения
   только внутри одного прогона.
3. **Медиана кадра на GPU-ограниченной сцене не падает от экономии на CPU** —
   и может вырасти, как здесь. Это не довод против экономии: на сцене, где
   тик и есть узкое место (тысячи тел), те же полмиллисекунды вернутся
   полностью.

Приложение с 2026-11-12 заявляет главному потоку интерактивный класс
(`[thread]` первой строкой лога): это возвращает часть разницы (кадр 10.99 →
10.31 мс), но не всю — частоту ядра под малой загрузкой система выбирает сама.

## Слабая видеокарта (Apple M2 Pro): заключение по замерам 2026-12-18

Вопрос: почему на Mac владельца (Apple M2 Pro, 19 ядер GPU, 16 ГБ общей памяти, Vulkan через
MoltenVK) игра идёт рывками на открытых местах и что с этим делать. Ответ — по замерам этого дня;
черновик прошёл двух проверяющих, их поправки внесены.

### Как мерили

- **Игра:** сессия владельца с `--prof`, 8448 кадров, экран 1728×1080, этажи 5, 6 и 12.
- **Контроль:** `--shot`, по 200 кадров, одна и та же точка — двор этажа 6, окно 1280×720
  (настоящее разрешение рендера: окно создаётся без высокой плотности пикселей). 53 прогона.
- Числа проходов видеокарты в `[gpu-shot]` — медианы последних 31 кадра. Им можно верить: время
  кадра по часам процессора совпадает с временем кадра видеокарты в пределах 5 мс во всех прогонах.
- **Шум.** Одна и та же конфигурация даёт то 41–45 мс, то 50–53 мс; причина не найдена (это не
  прогрев: последний прогон серии был самым быстрым). Разницу меньше 10 мс судят только по трём
  прогонам вперемежку с эталоном.

### Что установлено

1. **Кадр упирается в видеокарту, в один проход.** Переключатели стадий шейдера меняют только
   uniform, работа процессора та же, а кадр падает с 57 до 18 мс. В игре у 1566 медленных кадров
   из 1590 время кадра превышает время видеокарты не больше чем на 15 %. Почти всё это время —
   проход `raster`: полноэкранный марш лучей с затенением в полном разрешении.
2. **Цена зависит от того, куда смотрит камера, а не от того, что нарисовано.** Одна точка, одно
   население: взгляд в землю — 14 мс, в небо — 33 мс, вдоль улицы — 41–53 мс. Освещённая комната
   этажа 5 — 7,4 мс, закрытый тёмный этаж 4 — 13,8 мс. В игре при 1728×1080: закрытые помещения
   10–17 мс, двор 90–102 мс.
3. **Не причина:** вертикальная синхронизация (без неё 46 мс при 44–53 мс с ней); симуляция (2,6 мс на тик,
   не больше восьми тиков на кадр — на медленных кадрах её доля мала); тела рядом (житель в двух
   метрах: 42,2 мс с телами и 42,0 без; толпу в кадре не мерили, но тяжёлые кадры есть и на
   малолюдных этажах 5 и 12); пост-обработка и ЭЛТ (без них 45,9 мс).
4. **Сколько дают ручки качества** (двор; разница против эталона той же серии — 48 мс в одной,
   56 мс в другой):

   | Что меняем | Кадр видеокарты | Что с картинкой |
   |---|---|---|
   | теневых лучей на точку 4 → 1 | около −4 мс | точку освещает одна лампа |
   | дальность вдвое меньше (`GIGA_FOGMUL=0.5`) | около −7 мс | туман с 32 м вместо 64 |
   | проход света половинного разрешения выключен | в пределах шума | гаснут лампы после четвёртой |
   | освещение выключено целиком | −14…−20 мс | света нет |
   | субвоксели выключены, клетка — сплошной блок | −27 мс | другая геометрия: 55 % пикселей |
   | выключены все пять стадий | остаётся 17–19 мс | почти чёрный кадр |

   Стадии не складываются: сумма отдельных разниц больше общей. Последняя строка — не «голый марш»:
   в том же проходе остаются тела, пропы и пост-обработка, а шейдер остаётся прежнего размера.
5. **Дефекта, починка которого вернула бы 60 кадров на открытых видах, не найдено.** Лучи
   останавливаются на 128 м, где кончается туман; пустые кирпичи 16 м пропускаются за шаг. Найденные
   правки размером в патч (повторные лучи отсвета к тем же лампам, быстрый путь затенения в клетке
   попадания, таблицы материалов в буфер вместо константных массивов) оценены в единицы миллисекунд
   каждая, вместе 5–12 мс из 42–52; ни одна не замерена.

### Вывод

На этой видеокарте нынешний рендер работает за пределом её производительности: ни патч, ни сочетание
ручек качества, сохраняющее картинку, не даёт 60 кадров на открытых видах. Теневые лучи и дальность
порознь снимают 4 и 7 мс из 48; ближе к цели подводит только отказ от целых стадий — света или
субвоксельной геометрии, то есть другая картинка.

До 60 кадров на такой карте ведут две работы, и обе больше патча:

- **меньше пикселей** — внутреннее разрешение с растяжением; картинка мягче;
- **перестройка полноразмерного прохода** — отдельный проход попадания и отдельный проход затенения,
  второй уровень пропуска пустоты, перенос ламп в половинное разрешение; дни и недели, отдача
  неизвестна до замера, каждое изменение обязано сохранить закон вида (свет только от ламп, тень
  лучом).

Не установлено: упирается ли кадр в класс карты или в то, как большой шейдер полного разрешения
исполняется на этой связке (MoltenVK, тайловая архитектура). Это покажут тот же прогон на дискретной
карте и снимок профилировщика Metal.

### Решение по проекту

- Платформа выпуска — Windows с дискретной видеокартой. macOS остаётся платформой сборки и проверки
  кода.
- До выпуска основной рендер под слабые карты не перестраивается. Ядро не замкнуто, закон вида ещё
  приводится к форме; перестройка общего прохода ради скорости сейчас ставит под удар картинку
  основной версии и заводит второй путь рендера, который надо проверять на каждом срезе.
- Версия для слабых карт, в том числе Mac, — отдельная работа после выпуска: свои алгоритмы и
  более простая картинка, по замерам на целевом железе. Две версии до выпуска не ведём.

### Что из этого следует агентам

- Волн «оптимизация под встроенную графику» до выпуска нет.
- Скрытых регуляторов качества в общем рендере нет. Регулятор теневого бюджета снят (`9407ef1e3`):
  над полноразмерным проходом он был не властен, а в проходе половинного разрешения гасил лампы в
  зависимости от скорости машины и был выключен в `--shot`.
- Закон вида ради скорости не меняется.
- Правка рендера «ради скорости» идёт в `main` только с замером до и после на одной точке, по три
  прогона вперемежку, и с тем же кадром — либо со словом владельца о том, что картинка меняется.

Команда замера (двор этажа 6):
`./build/gigahrush2 --shot out.png --frames 200 --floor 6 --no-hud --no-sound`, строки
`[gpu-shot] raster`, `[gpu-shot] frame`, `[cpu-shot] wall`. Прогон этой же команды на дискретной
карте закрывает последний неустановленный пункт.

### Просьба: прогон на дискретной карте

К тем, у кого сборка на Windows с дискретной видеокартой (marko1olo и его агенты, kodoku3d): нужен
тот же замер на вашей машине — он покажет, во сколько раз дискретная карта быстрее на той же сцене
и том же коммите. Сборка Release от `main` не старше `9407ef1e3`, окно по умолчанию 1280×720,
посторонняя нагрузка на видеокарту снята. Пять прогонов:

```
build-win\gigahrush2.exe --shot a1.png --frames 200 --floor 6 --no-hud --no-sound
build-win\gigahrush2.exe --shot a2.png --frames 200 --floor 6 --no-hud --no-sound
build-win\gigahrush2.exe --shot a3.png --frames 200 --floor 6 --no-hud --no-sound
build-win\gigahrush2.exe --shot down.png --frames 200 --floor 6 --no-hud --no-sound --exec "look 0 -1.5"
build-win\gigahrush2.exe --shot up.png --frames 200 --floor 6 --no-hud --no-sound --exec "look 0 1.5"
```

Из вывода каждого прогона — четыре строки: `[report] GPU:`, `[render] swapchain`,
`[gpu-shot] raster`, `[gpu-shot] frame`. Результат — таблицей в этот раздел или в тело коммита.
Числа Mac для сравнения: вдоль улицы raster 41–53 мс, в землю 14 мс, в небо 33 мс.

## Connections

Shapes [voxels.md](voxels.md) (dense SoA grid), [fields.md](fields.md) (dense
typed fields), [macrosim.md](macrosim.md) / [npcs.md](npcs.md) (baked macro
model, O(n) tick), and the nav/lighting bakes referenced in
[floors.md](floors.md). Governed by [AGENTS.md](AGENTS.md) §Performance first.
