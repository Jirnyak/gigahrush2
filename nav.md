# Navigation — Граф зон (`zone_nav`) и единое ведение (`guide`)

> **История (2026-10-12):** старая решётчатая навигация ходьбы (`CoarseGraph`,
> `FineNav`, `bake_coarse` / `bake_fine`, `route_step`, `coarse_next`, поле
> ближайшего узла и фиктивный `nav_cache.h`) **СНЕСЕНА** (§88/F.2 шаг 3).
> Решётка 4×4×4 осталась только как каркас лифтов и быстрого перемещения
> (`src/world/lattice.h`, `src/game/fast_travel.h`). Подробности сноса: поля
> потока печены над «тело влезает в клетку» без понятия опоры (85% ответов
> вели по воздуху), а якорей было 64 на этаж.

Навигация остаётся **запечённой на загрузке/допекании и O(1) на тик**
([performance.md](performance.md)). В основе — граф **зон** (`ZoneNav`) и
единый проход ведения (`guide_step`).

- **Примитивы ядра (`src/world/`):**
  - [src/world/nav.h](src/world/nav.h) — единый словарь шести шагов `kNavDir`
    (`-x,+x,-y,+y,-z,+z`, `reverse(d) == d ^ 1`) и мост к граням якоря
    `nav_dir_to_anchor_face` / `anchor_face_to_nav_dir` (S20.7: чётность
    инвертирована относительно `anchor_face_pack`).
  - [src/world/clearance.h](src/world/clearance.h) /
    [clearance.cpp](src/world/clearance.cpp) — `ClearanceField` (4 МиБ, 3 нибла
    на клетку): гранный клиренс `face_clearance` (макс. квадрат `s×s` в AND
    4-слойных полупроекций), `touching` (хоть одна грань `< size` — запрет
    полёта) и `supported` (нижняя грань в `GravityRegime` `< size`, под
    `Zero`/`Custom` всегда истинно).
  - [src/world/surface.h](src/world/surface.h) /
    [surface.cpp](src/world/surface.cpp) — запрос экспонированных граней
    `surface_face_at` (S10) и `floor_standable(const World&, x, y, z)`
    (перенесена из `game/floor_gen.h` в срезе 9 лестницы S33: воздух с опорой
    `>= 16` колонок по живому `world.gravity().regime`).
  - [src/world/lattice.h](src/world/lattice.h) — 4×4×4 решётка
    (`kLatticeCount = 64`) как геометрия; 2×2 лифтовая сетка (`kLiftGridDim = 2`,
    `kFastHubsPerFloor = 4`, центры `{16, 80}²`) в
    [src/game/fast_travel.h](src/game/fast_travel.h).
- **Игровой нав и ведение (`src/game/`):**
  - [src/game/zone_nav.h](src/game/zone_nav.h) /
    [zone_nav.cpp](src/game/zone_nav.cpp)
  - [src/game/guide.h](src/game/guide.h) / [guide.cpp](src/game/guide.cpp)
  - [src/game/rebake.h](src/game/rebake.h) (`RebakeScheduler`)

## Граф зон (`ZoneNav`, [src/game/zone_nav.h](src/game/zone_nav.h))

Четыре структуры печутся и свапаются вместе:

1. **`ZonePartition` (`bake_zone_partition`):** многоисточниковый BFS по
   `oracle.at >= size` и `oracle.touching` раздувает объявленные зоны
   `FloorRooms::roomAt` в проходимое пространство (`kNoRoom` для толщи и
   большого воздуха). Изотропно по всем трём осям, с тороидальным wrap.
2. **`ZoneGraph` (`bake_zone_graph`):** CSR-граф смежности зон (`offset`,
   `nbr`). Ребро между зонами `a` и `b` ставится тогда и только тогда, когда
   существует пара соседних клеток с `oracle.at >= size` (проходимая грань, не
   глухое касание).
3. **Двухуровневая таблица расстояний (`ZoneDist`, `bake_zone_dist`):**
   - `partition_zone_graph` делит граф на `S` связных сбалансированных секторов
     (целевое число `S = floor((Z_conn^2 / 2)^(1/3))`), изолированные мелкие
     компоненты не занимают места в межсекторной матрице.
   - Внутри сектора: точные матрицы расстояний `intraDist` (CSR, сумма `Z_s^2`,
     параллельно по секторам через `parallel_for`).
   - Между секторами со связными выходами (`D <= S`): матрица `sectorDist`
     (`D × D`), расстояния до границы `borderDist` и канонические порталы
     `sectorPortal`.
   - `ZoneDist::at(from, to)` возвращает точное `intraDist` внутри одного
     сектора либо `borderDist[from] + sector_dist(sA, sB) + borderDist[to]`
     (или `kZoneUnreachable = 0xFFFF`).
   - `zone_next(graph, dist, from, to)` выбирает следующую соседку к цели (или к
     порталу сектора); `zone_nbr_slot(graph, zone, nbr)` даёт индекс плоскости.
4. **Поля внутри зоны (`ZoneFlow`, `bake_zone_flow`):** для каждой пары
   `(зона, её соседка)` печётся 0-1 BFS от всей границы с этой соседкой,
   обрезанный клетками своей зоны (`part.at[ni] == mine`).
   - Цена шага: `1` на опёртой клетке (`oracle.supported`), `1 + W` без опоры
     (`W = 193 > 3*64 = 192`, диаметр тора) — лексикографически сначала минимум
     лазания, затем минимум длины.
   - Примечание по `ZoneFlow`: канон и [problems.md](problems.md) §89.4 приняли
     бескаповую схему `planes = maxDegree` (отклонив кап 16 и overflow через
     `lower_bound`), однако в текущем `src/game/zone_nav.h/.cpp` константа
     `kZoneFlowMaxPlanes = 16u` и `overflowDir` ещё присутствуют в коде до
     среза.
5. **Рантайм-запрос и транзит ступеней (`zone_walk_dir`):** два чтения
   (`zone_next` + `zone_nbr_slot` → `ZoneFlow::at`) возвращают шаг `0..5` или
   `kZoneFlowNone`. Если шаг идёт вдоль `gravityAxis`, `zone_walk_dir` смотрит
   вперёд до `kSubDim` (8) клеток по вертикали — включая **транзитный переход
   через смену зоны** (`steppedZone != curZone`) на лестницах — чтобы отдать
   первый горизонтальный шаг следующей зоны (или вертикальный шаг, если выход
   действительно вверх).
6. **Хелперы:** `zone_of_body` (учитывает 6 соседей для дырок клиренса),
   `zone_pick_near` (O(`legZones`) случайное блуждание по графу), `zone_span_m`
   и `zone_hops_for_metres` (перевод бюджета в метрах в прыжки по графу для
   модулей разного масштаба зон — [FloorKind](src/game/floor_spec.h): `Padic`,
   `Blame`, `Khrushi`).

## Единое ведение (`guide_step`, [src/game/guide.h](src/game/guide.h))

`guide_step` — единственный писатель горизонтальной `Velocity` агентов
(пропускает `Decider::Human` и `Decider::None`, отбирая заявки по рангу
`SteerRank`: `None < Walk < Noise < Chase < Errand < Patrol < Fight < Flee` со
срок-тиком в `Steer`):

- **`steer_to_zone`:** единая дверь шага к зоне — зовёт `zone_walk_dir`,
  различает подъём для лазающих (`steer_climbs` → `SteerStep::up`) и отказ
  `SteerFail::StepUp`, проецирует на плоскость ходьбы (`steer_tangent` от
  `GravityFrame`), целится в центр следующей клетки и проверяет край.
- **Пеленг (`steer_pursue`, `steer_exit_toward`, CANON S30 §5):** решает зона, а
  не взгляд — если цель в другой зоне, `steer_pursue` ведёт через `steer_to_zone`;
  в своей зоне — по тангенциальному пеленгу `Dir` (или `Hold` ближе
  `kProgressMetres = 0.5 * kCellSize`). При упоре `steer_exit_toward` ищет
  соседнюю зону для выхода по направлению бегства.
- **Сторож края (`steer_ground_of`, `steer_off_edge`):** проверяет просвет под
  следом (`support_gap_sub`) на расстоянии ширины тела + `kEdgeReachM`
  (`kRunSpeedMps * kSimDt`) против безвредной высоты падения `v^2 / (2g)` из
  `kImpactFreeSpeed`; опасный шаг отдаётся как `SteerFail::Edge` и останавливает
  тело (`steer_stop`).
- **Дозор хода (`SteerProgress`):** `steer_stalled` / `steer_quit` сбрасывают
  неисполнимую цель; отказ пеленга держится по паре `(rank, quitZone)` и
  снимается только сменой зоны.
- **Походка и темп:** `gait_speed(wanted, run)` интерполирует скорость сверх
  шага `kWalkSpeedMps` (1.35 м/с) до `wanted` (бег `kRunSpeedMps = 6.0f`) по
  доле `Climb::run` (запас воды) и умножает на `Climb::pace` (темп тела).

## Фоновое допекание (`RebakeScheduler`, [src/game/rebake.h](src/game/rebake.h))

`RebakeScheduler` работает без заморозки мира: на старте `Fresh` или `Rebake`
воркер получает копии по значению `ClearanceField` (4 МиБ) и `FloorRooms`
(4 МиБ) и резидентную теневую сетку для света, а `patch_carved_cells` в O(1)
патчит живой `ClearanceField` и поднимает поколение `worldGen_` на каждую
мутацию геометрии. Готовый `ZoneNav` свапается на главном потоке в `step()`.

## Torus rules (do not break these)

1. **Never a spanning tree over the torus** — `ZoneGraph` and `ZoneDist`
   preserve cycles; all BFS passes wrap all three axes.
2. **Never re-bake structure per tick** — bake at floor entry and asynchronously
   via `RebakeScheduler`; runtime lookups stay O(1) / O(degree).
3. **The toroidal `wrap_delta` heuristic is local only** — long-range routing
   relies on `ZoneDist` / `ZoneFlow`, not straight-line vectors.
