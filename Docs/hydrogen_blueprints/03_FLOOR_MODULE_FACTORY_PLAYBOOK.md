> **ЗАКОН ЯДРА — ПРОЧТИ ДО ЭТОГО ФАЙЛА** (вставка по слову владельца Jirnyak, 2026-12-14). Полный текст
> с примерами и строгими обоснованиями — `Docs/00_CORE_LAW_READ_FIRST.md`; выше него — только `AGENTS.md`.
> Коротко: ядро — язык, минимальный базис ортогональных агностичных систем; механики — теоремы на этом
> языке. Весь код игры, контент и системы говорят с миром только словами ядра. Повтор кода в модулях —
> благо; две системы ядра, делающие похожее, — брак, слить. Обход языка — запись материи мимо `put_*`,
> вопросы к реестру из модуля, своя система рядом с ядром, заплатка под вид — запрещён: ядро должно знать
> о себе всё. Держит компилятор: остановила сборка — не обходи, спроси владельца, какого слова не хватает.
> Правила этого файла, которые расходятся с `AGENTS.md`, недействительны.

# 03. ПЛЕЙБУК ГИДРОГЕНА: КОНВЕЙЕР МОДУЛЕЙ ЭТАЖЕЙ `src/game/floors/*` (GigaHrush 2)

> **Аудитория:** агент-исполнитель («Гидроген»), создающий новые играбельные этажи в открытом контуре `src/game/floors/<module>/` + `data/floors.csv`.
> **База верификации:** живое дерево `C:\gigahrush2` (`main`, пост-`37b07a60` снос сеялок ядра и пост-`f52c470e`), эталоны — свежие модули `src/game/floors/depot/`, `src/game/floors/hydroponics/`, `src/game/floors/conduit/`. Сейчас в `data/floors.csv` зарегистрированы **9 этажей** (`#1 conduit`, `#2 depot`, `#3 collector`, `#4 padic`, `#5 blame`, `#6 khrushi` `[start=1]`, `#7 boiler`, `#8 archive`, `#9 hydroponics`).

---

## 1. АРХИТЕКТУРА КОНВЕЙЕРА ПОСЛЕ СНОСА СЕЯЛОК ЯДРА (`37b07a60`)

1. **Ядро больше НЕ сеет свет, мебель и ящики!** После коммита `37b07a60` (снос `floor_dress.*` и `spawn_floor_containers`) ядро даёт модулю только голый тор `128×128×128` макроклеток (`kMacroDim = 128`, клетка `kCellSize = 2.0 м`, субвоксель `kVoxelSize = 0.25 м`, `kSubDim = 8`, мир `kWorldExtent = 256.0 м`) и 4 лифтовые шахты.
2. **НИКАКИХ скрабберов:** скрабберы посева мертвы (`7c12511b`) и сносили кнопки лифта. Модуль сам на чистых клетках расставляет всё: геометрию, двери, комнаты, свет, станции, мебель, настенные приборы, ящики и 4 инженерные сети.
3. **Авто-подключение БЕЗ правок `core`-файлов:**
   - `CMakeLists.txt:318` автоматически подхватывает каждую папку `src/game/floors/<m>/` (`GLOB CONFIGURE_DEPENDS`) и сам выставляет `-DGIGA_FLOOR_SELF_<m>` её `.cpp`-файлам.
   - `tools/ladder_rungs.txt:213` автоматически относит `floors/<m>/...` к ступени `M` (Сборщик) по пути.
   - **Гидрогену НЕ нужно трогать `CMakeLists.txt` и `tools/ladder_rungs.txt`!** Новый этаж = 3 файла в `src/game/floors/<m>/` + 1 новая строка в конце `data/floors.csv` + прогон `python tools/gen_floor_table.py` (генерирует `src/game/floor_kind.h` и `src/game/floor_modules.h`).

---

## 2. ЗАКРЫТЫЙ СЛОВАРЬ ОКНА МОДУЛЯ — ВСЕ 54 СЛОВА (`tools/module_words.txt`, ГЕЙТ `source_rules (е2)`)

Модуль в `src/game/floors/<m>/*` имеет право включать **ТОЛЬКО** свой манифест `"game/floors/<m>/<m>.h"` (внутри которого `#include "game/floor_window.h"`) и заголовки субстрата (`core/*`, `world/*`, `ecs/*`, `sim/*`). Использование **любого** имени игрового слоя (`src/game/`) вне списка 54 слов ниже немедленно роняет `ctest source_rules` ошибкой `НОВОЕ СЛОВО ЯЗЫКА МОДУЛЯ`!

| Заголовок окна | Разрешённые слова (ровно **54** слова из живого `tools/module_words.txt`) |
|---|---|
| `game/antourage/antourage.h` (3) | `AntourageBake`, `WireChain`, `kWirePoints` |
| `game/fast_travel.h` (5) | `fast_hub_cell`, `fast_hub_near`, `kFastHubsPerFloor`, `kFastLobbyR`, `kFastShaftR` |
| `game/floor_seam.h` (2) | `FloorPlaceCtx`, `floor_room_owner` |
| `game/floor_spec.h` (3) | `FloorKind`, `FloorSpec`, `floor_mob_tier` |
| `game/interact_table.h` (2) | `interact_row`, `kNoInteract` |
| `game/light_table.h` (2) | `kNoLight`, `light_row` |
| `game/mob_kind.h` (1) | `MobKind` |
| `game/mob_spawn.h` (1) | `spawn_mob_at` |
| `game/network.h` (7) | `NetworkTopology`, `kNoNetworkNode`, `network_add_consumer`, `network_add_route_cell`, `network_add_source`, `network_add_switch`, `network_set_source_phases` |
| `game/network_table.h` (1) | `NetworkDomain` |
| `game/prop_light.h` (2) | `PropLight`, `attach_prop_light` |
| `game/prop_system.h` (9) | `StandSpot`, `anchor_from_surface`, `attach_prop_interact`, `interact_fits_room`, `kMaxStandSpots`, `place_prop_hanging`, `place_prop_standing`, `room_stand_spots`, `spawn_prop_from_id` |
| `game/prop_table.h` (1) | `PropId` |
| `game/room.h` (7) | `Doorway`, `FloorRooms`, `RoomBox`, `RoomId`, `kNoRoom`, `kRoomTagHermetic`, `room_declare` |
| `game/verb_table.h` (8) | `kVerbCount`, `kVerbDrink`, `kVerbEat`, `kVerbShelter`, `kVerbSleep`, `kVerbSocial`, `kVerbStore`, `kVerbToilet` |

> **Подсказка по материалам:** `material_row("concrete")` объявлен в `world/materials.h` (субстрат!), поэтому **не ограничен** `module_words.txt` и доступен свободно. Ошибка в имени строки `data/materials.csv` ловится на этапе компиляции (`consteval`).

---

## 3. 7 ЖЕЛЕЗНЫХ ЗАКОНОВ МОДУЛЯ ЭТАЖА (0 БРАКА И 0 ОТКАТОВ)

1. **НОЛЬ КОММЕНТАРИЕВ `//` и `/* */` В НОВЫХ ФАЙЛАХ (`GIGA_COMMENTS`):**
   - В `tools/check_source_rules.cmake:1996-1997` потолки комментариев `GIGA_COMMENT_LINES_CEILING = 2425` и `GIGA_COMMENT_TAILS_CEILING = 2212` затянуты впритык. Любая новая строка с `//` в новом модуле этажа валит `ctest source_rules`!
   - Образцы `depot`, `hydroponics`, `conduit` написаны с **0 комментариями** — пиши говорящие имена функций и констант, комментарии не ставь вообще.
2. **Обязательный контракт манифеста `src/game/floors/<m>/<m>.h` (`tools/gen_floor_table.py:48-53`):**
   - Первые строки — стена включения:
     ```cpp
     #pragma once
     #if !defined(GIGA_FLOOR_SELF_<m>) && !defined(GIGA_FLOOR_SEAM)
     #error "<m>.h: module header included outside its folder and registration seam"
     #endif
     ```
   - Манифест обязан объявить все **10 имён** (где `<M>` — имя с заглавной буквы, например `Infirmary`):
     `k<M>Gravity`, `k<M>GroundCoord`, `k<M>Rules` (`FloorSpec`), `k<M>GenVersion`, `generate_<m>_floor`, `<m>_declare_rules`, `<m>_apply_rules`, `<m>_rooms`, `<m>_doorways`, `<m>_place` (плюс опционально `<m>_bake_antourage`).
   - Порядок полей `FloorSpec` (`src/game/floor_spec.h:15-23`):
     `{ FloorKind::<M>, "<M>", population, {Citizens, Liquidators, Cultists, Scientists, Wild}, hostility, minAge, maxAge }`.
3. **Закон стены за спиной для `place_prop_standing` (`src/game/prop_system.cpp:972-1022`):**
   - `place_prop_standing(reg, world, layer, floorCx, floorCy, floorCz, floorFace, backFace, pid)` **требует ОБЕ опоры:**
     1. Твёрдый пол в `(floorCx, floorCy, floorCz)` с экспонированной гранью `floorFace` (`columns > 0`; в модулях проверяй `sff.columns >= 48 && sff.layer == kSubDim - 1` и чистую голову `z+1` без вокселей);
     2. **Твёрдую стену за спиной** в клетке `wc = seed_step(at, backAxis, -backDir)` с экспонированной гранью `backFace` (`sfw.columns > 0`)!
   - Если за спиной пропа нет стены (открытый зал), `place_prop_standing` молча вернёт `entt::null`! Внутри комнат используй `room_stand_spots(world, rooms, rIdx, salt, spots, kMaxStandSpots)` (он сам находит пары пол+стена); в открытых цехах ставь пропы строго вплотную к колоннам/стенкам с верным `backFace`.
   - Для настенных приборов (`ElectricalShield`, `NoticeBoard`, `MedicineCabinet`, `WaterValve`, `Radiator`) используй локальный хелпер `place_wall_fixture` через `spawn_prop_from_id` + `anchor_from_surface(sf)` (как `dp_place_wall_fixture` в `src/game/floors/depot/depot_module.cpp:121-152`) с точными глубинами `depthM`:
     `ElectricalShield = 0.279f`, `NoticeBoard = 0.080f`, `MedicineCabinet = 0.159f`, `WaterValve = 0.177f`, `Radiator = 0.160f`.
   - **Никаких `StaticPropTag` руками** — его выставляет ядро внутри `spawn_prop_from_id`.
4. **Проверка химии среды по `kMatPhase` и `data/transitions.csv`:**
   - **Кислота (`acid`, `CHEMISTRY 20 hps`):** 28 из 38 неподвижных твёрдых материалов (`concrete`, `dirty_concrete`, `slab_tan`, `brick`, `ceramic_tile`, `white_ceramic_tile`, `tin`, `pipe_metal`, `tread`, `door_steel`, `wood`, `plaster` и др.) **РАЗЪЕДАЮТСЯ** кислотой в `rubble_*` за 1.5–9.0 с! Любые лотки, поддоны и шлюзы, касающиеся `acid`, обязаны быть выложены ТОЛЬКО из **10 кислотостойких твёрдых материалов**:
     `door_hermetic`, `glass`, `plastic`, `rubber`, `asphalt`, `lino`, `hub_pad`, `door`, `neon_tube` *(и `tnt`, не для стен)*.
   - **Газы (`methane` 0.66 кг/м³ всплывает вверх, `toxic_gas` 3.0 кг/м³ тонет вниз):** наливать их в `<m>_apply_rules` (ПОСЛЕ генерации геометрии!) строго внутрь герметично замкнутых камер на все 6 граней (`concrete` + `door_hermetic` + смотровое `glass`), без единой дыры в 1 клетку — иначе газ зальёт лифты на 1-й секунде.
   - **Жидкости (`water`, `fuel`, `blood`, `alcohol`, `napalm`):** наливать в `<m>_apply_rules` внутрь водонепроницаемых корыт (`z` борта выше уровня жидкости минимум на 2 субвокселя); не класть `fire` рядом с `fuel`/`methane`/`wood`/`fabric` без огнеупорной перегородки (`brick`/`concrete`/`tin`), иначе сгорит весь этаж при загрузке.
5. **4-сторонние лифтовые башни и `RoomBox ring[4]`:**
   - Решётка башен: `kLatticeDim = 4` (`lattice_coord(0..3)` = шаги по 32 клетки). Лифтовые башни — ровно 4 узла `((nx & 1) == 0) && ((ny & 1) == 0)`.
   - Центр лифтовой башни `[cx-1..cx+1] × [cy-1..cy+1]` — шахта ядра (не застраивать проёмы вызова!). Вокруг шахты — кольцевой тамбур шириной 2 клетки (`kTowerHalf = 4`, внутренний радиус `kTowerIn = 3`), объявляемый **четырьмя `RoomBox` без перекрытия с шахтой** (см. `depot_gen.cpp:1183-1188`):
     - `[cx-3, cy-3, z0, 7, 2, kRoomH]`
     - `[cx-3, cy+2, z0, 7, 2, kRoomH]`
     - `[cx-3, cy-1, z0, 2, 3, kRoomH]`
     - `[cx+2, cy-1, z0, 2, 3, kRoomH]`
   - На КАЖДОЙ башне на каждом игровом ярусе — **4 кардинальных проёма** (`cx±kTowerHalf, cy` и `cx, cy±kTowerHalf`, высота `2u`, `leafX`/`leafY`), выходящие на главные X/Y-артерии этажа.
6. **1-компонентная сухая связность (`[zones] components = 1`) и бюджет генерации `< 40 мс`:**
   - Все 16 башен, все 16 пролётов (bays) и все ярусы (например `z = 3` и `z = 13`) обязаны связываться сухими проходами (высота в чистоте `>= 2` макроклетки = 4 м) и пологими лестницами (подъём `<= 2` субвокселя = `0.5 м` на шаг, ширина `>= 2` клетки).
   - Ни один проход между лифтами не должен заставлять игрока/NPC наступать в `acid` или `fire`.
   - Предвыделяй `sm.reserve_pages(240000);` в начале `generate_<m>_floor` — генерация уложится в `20–35 мс`.
7. **4 инженерные сети (`NetworkDomain::Power`, `Water`, `Gas`, `Vent`):**
   - Строятся в `<m>_place` через паттерн `NetBuilder` (эталон: `DpNetBuilder` в `src/game/floors/depot/depot_module.cpp:1004-1566`):
     - `network_add_source` (1 источник на домен на каждый лифтовый квадрант или центральный узел, у `Power` выставить 4 фазы через `network_set_source_phases`),
     - `network_add_switch` (рубильник/вентиль у выхода из источника),
     - `network_add_route_cell` (магистрали строго по твёрдым клеткам стен/перекрытий с учётом `max_hops` из `data/networks.csv`: `Power 256`, `Water 128`, `Gas 128`, `Vent 96`!),
     - `network_add_consumer` (каждая поставленная лампа/терминал/станок → `Power`, каждая раковина/унитаз/фонтанчик/радиатор → `Water`, каждая плита/горелка → `Gas`, каждая гермокомната/шлюз → `Vent`).
   - В `data/floors.csv` дописать строку строго **в конец файла**: `door` — любой `solid` из `data/materials.csv` (`door_steel` или `door_hermetic`), `shaft` — неподвижный `solid` (`concrete`), `start = 0`, `ride_ms` — вывести физически (`256 м / v_лифта`) и записать вывод в `note`!

---

## 4. ГОТОВЫЕ ИНЖЕНЕРНЫЕ ТЗ НА СЛЕДУЮЩИЕ 5 ЭТАЖЕЙ (`#10` – `#14`)

> Все перечисленные ниже материалы проверены в `data/materials.csv`, свет — в `data/lights.csv`, станции — в `data/interactables.csv`, пропы — в `data/props.csv`.

### Этаж `#10` — Санчасть / Изолятор (`infirmary`)
- **Строка `data/floors.csv`:** `10,infirmary,0,3400,door_hermetic,concrete,"санчасть и карантинный изолятор: 2-ярусные больничные корпуса, стеклянные боксы-изоляторы, дезшлюзы с кварцевыми лампами и медсклады; лифт 3400 мс (256 м при ~75.3 м/с: скоростной санитарный подъёмник)"`
- **`FloorSpec kInfirmaryRules`:** `{FloorKind::Infirmary, "Infirmary", 78, {3, 2, 1, 4, 1}, 0.34f, 18, 66}`, `GravityRegime::NegZ`, `kInfirmaryGroundCoord = 3`.
- **Геометрия `128³` и ярусы:**
  - Ярус 1 (`z = 3`, высота `kRoomH = 3`, потолок свода `z = 26`): 16 башен (`kTowerHalf = 4`), лифтовые башни с санпропускником (`kRoomTagHermetic`).
  - Ярус 2 (`z = 13`): обходные наблюдательные галереи со стеклянными стенами (`glass`) над изоляторами, соединённые 2-пролётными лестницами в нечётных пролётах.
  - Пролёты (bays, 2 типа по детерминированному хешу): (а) **Палатный корпус** (4 стеклянных бокса-изолятора с обходным коридором шириной 3 клетки, центральный пост медсестры); (б) **Дезинфекционный шлюз и морг** (двухуровневый санблок с дренажным лотком `water` и гермокамерой с запечатанным пятном `blood` в стеклянном боксе).
- **Материалы (`data/materials.csv`):** полы — `lino`, `terrazzo`, `white_ceramic_tile`; стены — `white_ceramic_tile` (нижний пояс), `plaster` (верх), `ceramic_tile` (процедурные), `glass` (перегородки изоляторов), `concrete` (несущие колонны/свод), `door_hermetic` (шлюзы); жидкости — `water` (дезлотки), `blood` (в изолированных кюветах процедурных — с бортом из `white_ceramic_tile`, не смешивать с `acid`!).
- **Свет (`data/lights.csv`):** коридоры — `drl_fluorescent` (`PropId::FloodLamp`), изоляторы и шлюзы — `quartz_uv_lamp` (`PropId::FloodLamp` / `PropId::BareBulb`), посты — `duty_lantern` (`PropId::PadicStairBulb`), аварийные гермовходы — `emergency_red_plafon` (`PropId::BareBulb`), терминалы — `terminal`.
- **Станции и пропы (`data/interactables.csv` + `data/props.csv`):**
  - В каждой палате: `BedCot` (`bed_cot`), `Sink` (`sink`), `ToiletPan` (`toilet_pan`), на стене `MedicineCabinet` (`medicine_cabinet` — контейнер/аптечка!) и `Radiator`.
  - На посту/процедурной: `LabBench` (`lab_bench`), `Terminal` (`terminal`), `KitchenTable` (`kitchen_table`), `Bench` (`bench`), у лифтов — `DrinkingFountain` (`drinking_fountain`), `CashDesk` (`cash_desk` на `Terminal`), `SupplyCrate` (`crate`).
- **Сети:** `Power` (4-фазное питание ДРЛ, кварца и терминалов), `Water` (плотная разводка к раковинам, унитазам, фонтанчикам и дездушам), `Gas` (подача на пищеблок санчасти), `Vent` (обязательная вытяжка в каждом гермоизоляторе `kRoomTagHermetic`).

---

### Этаж `#11` — Подстанция / Трансформаторная (`substation`)
- **Строка `data/floors.csv`:** `11,substation,0,4300,door_steel,concrete,"главная подстанция и трансформаторный ярус: 2-ярусные залы силовых трансформаторов, кабельные тоннели под решётками tread, шинопроводы и диэлектрические галереи; лифт 4300 мс (256 м при ~59.5 м/с)"`
- **`FloorSpec kSubstationRules`:** `{FloorKind::Substation, "Substation", 66, {2, 5, 1, 2, 1}, 0.44f, 22, 60}`, `GravityRegime::NegZ`, `kSubstationGroundCoord = 3`.
- **Геометрия `128³` и ярусы:**
  - Ярус 1 (`z = 3`): бетонные кабельные каналы (глубина 1 клетка, перекрыты решётками `tread`), 16 башен диспетчерских/щитовых (`kRoomTagHermetic` в щитовых).
  - Ярус 2 (`z = 13`): стальные обслуживающие мостки (`tread` + перила `pipe_metal`) вокруг 10-метровых баков трансформаторов (`factory_wall` + рёбра охлаждения `pipe_metal` + изоляторы `ceramic` + светящиеся шины `neon_tube`).
  - Пролёты (2 типа): (а) **Трансформаторный зал** (два массивных кожуха `factory_wall`/`tin` с масляными поддонами `fuel`, отделёнными бортами `concrete` от пешеходных мостков); (б) **Кабельный коллектор и распределительный щит** (двухъярусная галерея релейных шкафов + сухая лестница между `z=3` и `z=13`).
- **Материалы (`data/materials.csv`):** полы — `rubber_floor` (диэлектрические ковры!), `tread`, `concrete`; стены — `factory_wall`, `painted_concrete`, `brick`, `asbestos_slate` (дугогасящие перегородки), `pipe_metal` (шины), `ceramic` (изоляторы), `neon_tube` (индикаторные полосы шинопровода), `glass` (смотровые щитовой); жидкости — `fuel` (трансформаторное масло в изолированных маслоприёмниках, **без огня рядом!**).
- **Свет (`data/lights.csv`):** залы — `welding_floodlight` и `drl_fluorescent` (`PropId::FloodLamp`), кабельные каналы — `bunker_cage_lamp` (`PropId::PadicStairBulb`), щитовые — `duty_lantern` + `terminal`, высоковольтные проходы — `emergency_red_plafon`.
- **Станции и пропы:** `Terminal` (`terminal` — пульты РЗА), `Workbench` (`workbench`), `Lathe` (`lathe`), `ElectricalShield` (массово на стенах щитовых!), `SupplyCrate` / `WoodBox`, `DrinkingFountain`, `Bench`, `BedCot` (комната дежурной смены), `Sink`, `ToiletPan`, `KitchenStove` (дежурка).
- **Сети:** **`Power` — доминирующая сеть** (4 независимых источника с разными фазами + двойные шины рубильников, покрытие всех ламп/щитков/терминалов), `Vent` (охлаждение трансформаторных), `Water` (пожарные стояки + санузлы дежурки), `Gas` (только в бытовке смены).

---

### Этаж `#12` — Барахолка / Торговый Ярус (`bazaar`)
- **Строка `data/floors.csv`:** `12,bazaar,0,3200,door_steel,concrete,"барахолка и торговый ярус: открытый 2-ярусный атриум рядов, прилавки из досок и шифера, склады-клетушки с рольставнями, обменные кассы и столовая; лифт 3200 мс (256 м при 80.0 м/с: пассажирский грузолифт рынка)"`
- **`FloorSpec kBazaarRules`:** `{FloorKind::Bazaar, "Bazaar", 96, {5, 2, 1, 1, 2}, 0.26f, 18, 68}`, `GravityRegime::NegZ`, `kBazaarGroundCoord = 3`.
- **Геометрия `128³` и ярусы:**
  - Ярус 1 (`z = 3`): широкие торговые аллеи шириной 4 клетки по X и Y, окружённые павильонами-ларьками с рольставнями (`shop_shutter`) и деревянными прилавками (`wood`/`painted_wood`).
  - Ярус 2 (`z = 11`, пониженный балконный шаг 8 клеток!): торговые балконы по периметру атриумов с деревянными/стальными ограждениями, навесы из `burlap` и `asbestos_slate`, 4 широкие лестницы в каждом квартале.
  - Пролёты (2 типа): (а) **Крытый торговый пассаж** (ряды ларьков `shop_shutter` + центральная площадь с фонтанчиком и досками объявлений); (б) **Складской двор и харчевня** (складские клетушки с `kVerbStore`, открытая кухня и ряды столов/скамеек).
- **Материалы (`data/materials.csv`):** полы — `asphalt` (главная аллея), `terrazzo`, `parquet`, `lino`; стены — `shop_shutter`, `painted_wood`, `wood`, `brick`, `wallpaper` (жилые каморки торговцев), `burlap` (тенты), `asbestos_slate` (козырьки), `neon_tube` (вывески рядов над входами). **Без кислоты и газа** (жилой/торговый биом, только `water` в хозяйственных баках).
- **Свет (`data/lights.csv`):** аллеи — `street_lamp` (`PropId::StreetLamp`) и `sodium_depot_lamp`, ларьки — `bare_bulb` (`PropId::BareBulb`), прилавки — `duty_lantern`, столовая — `drl_fluorescent`, кассы — `terminal`.
- **Станции и пропы:** массово `CashDesk` (`cash_desk` на `Terminal`), `KitchenTable` (`kitchen_table`), `KitchenStove` (`kitchen_stove`), `Bench` (`bench`), `Sofa` (`sofa`), `Workbench` (`workbench` в мастерской починки), `SupplyCrate` и `WoodBox` (ряды складов), `NoticeBoard` (на каждой площади), `DrinkingFountain`, `Sink`, `ToiletPan`.
- **Сети:** `Power` (освещение рядов, вывесок и касс), `Water` (харчевня, санузлы, питьевые фонтанчики), `Gas` (плиты харчевни), `Vent` (вытяжка кухни и гермоубежищ-башен при Самосборе).

---

### Этаж `#13` — Мясоцех / Очаг Самосбора (`slaughterhouse`)
- **Строка `data/floors.csv`:** `13,slaughterhouse,0,5200,door_hermetic,concrete,"мясоцех и очаг Самосбора: бетонные обвалочные залы в кафеле, сточные желоба с кровью и кислотой в кислотостойких лотках, подвесные монорельсы и заросшие плотью гермокамеры; лифт 5200 мс (256 м при ~49.2 м/с)"`
- **`FloorSpec kSlaughterhouseRules`:** `{FloorKind::Slaughterhouse, "Slaughterhouse", 62, {1, 3, 4, 1, 2}, 0.72f, 20, 58}`, `GravityRegime::NegZ`, `kSlaughterhouseGroundCoord = 3`.
- **Геометрия `128³` и ярусы:**
  - Ярус 1 (`z = 3`): обвалочные цеха с утопленными сточными желобами (ширина 2 клетки, глубина 1 клетка, перекидные сухие мостки `tread` каждые 8 клеток!), герметичные холодильные камеры (`kRoomTagHermetic`).
  - Ярус 2 (`z = 13`): подвесные тельферные галереи (`tread` + монорельсы `pipe_metal` под потолком `z = 22`) над чанами с `blood` и `acid`.
  - Пролёты (2 типа): (а) **Обвалочный цех** (сточные желоба `blood`, разделочные столы, наросты `flesh` в углах); (б) **Камера утилизации и химмойки** (ванны `acid` **СТРОГО в кислотостойкой облицовке `rubber` + `plastic` + `asphalt`**, герметичный смотровой коридор за `glass`).
- **Материалы (`data/materials.csv`):** полы — `dirty_concrete`, `asphalt`, `tread`; стены — `ceramic_tile`, `white_ceramic_tile`, `dirty_concrete`, `flesh` (наросты очага — **НИКОГДА не касаться `acid` напрямую**, иначе превратится в `toxic_gas` за 1.2 с!), `rust`, `door_hermetic`, `glass`; **лотки кислоты строго из `rubber` / `plastic` / `asphalt`!** Жидкости — `blood` (в желобах из `ceramic_tile`/`dirty_concrete`), `acid` (в изолированных чанах из `rubber`/`plastic`), `toxic_gas` (в запечатанной камере утилизации).
- **Свет (`data/lights.csv`):** залы — `emergency_red_plafon` (`PropId::BareBulb`) и `bunker_cage_lamp`, химмойка — `quartz_uv_lamp` (`PropId::FloodLamp`), тельферы — `sodium_depot_lamp`, шлюзы — `duty_lantern`.
- **Станции и пропы:** `LabBench` (`lab_bench` — обвалочные/анализ), `Workbench` (`workbench`), `Sink` (`sink`), `ToiletPan` (`toilet_pan`), `BedCot` (комната отдыха смены), `KitchenStove`, `SupplyCrate`, `WoodBox`, `MedicineCabinet`, `WaterValve` (вдоль сточных магистралей), `ElectricalShield`.
- **Сети:** `Power` (холодильные шлюзы, красный свет, терминалы), `Water` (магистрали промывки цехов), `Gas` (утилизационные печи), `Vent` (критическая вытяжка над обвалочными залами и гермокамерами).

---

### Этаж `#14` — Техническая Кровля / Переходы (`overpass`)
- **Строка `data/floors.csv`:** `14,overpass,0,3800,door_steel,concrete,"техническая кровля и межблочные переходы: открытые пролёты-мосты над бездной, вентиляционные башни-градирни, шиферные надстройки и смотровые будки связи; лифт 3800 мс (256 м при ~67.4 м/с: верхний подъёмник на техническую кровлю)"`
- **`FloorSpec kOverpassRules`:** `{FloorKind::Overpass, "Overpass", 70, {2, 4, 1, 2, 2}, 0.52f, 20, 62}`, `GravityRegime::NegZ`, `kOverpassGroundCoord = 3`.
- **Геометрия `128³` и ярусы:**
  - Ярус 1 (`z = 3`): сплошная нижняя плита техкровли (`asphalt` + `concrete` + парапеты), прорезанная глубокими вентшахтами-колодцами (`z = 0..2` с защитными перилами `pipe_metal` — без провалов на сквозных путях!).
  - Ярус 2 (`z = 14`, открытые надземные переходы): **широкие мосты-эстакады** шириной 4 клетки (`tread` + `concrete` балки + стеклянные ветрозащитные щиты `glass`) между всеми 16 башнями-оголовками вентиляции, под открытым высоким сводом (`kVaultCeilZ = 34`)!
  - Пролёты (2 типа): (а) **Открытый пролёт-эстакада с градирнями** (4 квадратные вентбашни из `asbestos_slate` и `factory_wall` с крытыми переходами и пандусами); (б) **Узел связи и метеопост** (застеклённая рубка `glass` + `tin` на `z = 14`, спутниковые/антенные мачты `pipe_metal` вверх до `z = 30`, широкая наружная лестница с `z = 3` на `z = 14`).
- **Материалы (`data/materials.csv`):** покрытия — `asphalt`, `concrete`, `tread`, `slab_tan`; надстройки — `asbestos_slate`, `factory_wall`, `brick`, `tin`, `rust`, `pipe_metal`, `glass`, `neon_tube` (габаритные маяки на мачтах и мостах), `painted_concrete`. Жидкости — `water` (мелкие дождевые/конденсатные лотки в градирнях).
- **Свет (`data/lights.csv`):** мосты и кровля — `street_lamp` (`PropId::StreetLamp`) и `welding_floodlight` (`PropId::FloodLamp`), рубки связи — `drl_fluorescent` + `terminal`, сигнальные маяки мачт — `emergency_red_plafon`, лестницы — `duty_lantern`.
- **Станции и пропы:** `Terminal` (`terminal` в рубках связи), `Workbench` (`workbench`), `Bench` (`bench` на переходах), `BedCot` + `Sofa` (в будках дежурных), `KitchenStove`, `KitchenTable`, `Sink`, `ToiletPan`, `DrinkingFountain`, `SupplyCrate`, `WoodBox`, `ElectricalShield`, `NoticeBoard`, `WaterValve`.
- **Сети:** `Power` (4-фазное питание мачтовых маяков, уличных прожекторов и узлов связи), `Vent` (**главная сеть этажа** — стволы-оголовки в каждой башне, связанные со шлюзами), `Water` (градирни + бытовки), `Gas` (обогрев будок).

---

## 5. ПОШАГОВЫЙ ЧЕКЛИСТ ГИДРОГЕНА ПРИ СДАЧЕ НОВОГО ЭТАЖА

1. **Создать папку** `src/game/floors/<m>/` и 3 файла: `<m>.h`, `<m>_gen.cpp`, `<m>_module.cpp` (копировать каркас из `src/game/floors/depot/` или `hydroponics/`).
2. **Проверить 0 комментариев:** `rg "//|/\*" src/game/floors/<m>/` обязан вернуть **0 совпадений**!
3. **Проверить 0 кириллицы в C++** (все названия/тексты — только в `data/floors.csv` и `data/*.csv`).
4. **Дописать 1 строку в конец `data/floors.csv`** (с выводом `ride_ms` в `note`, `door` = `solid`, `shaft` = неподвижный `solid`, `start = 0`).
5. **Запустить генератор этажей:**
   ```powershell
   python tools/gen_floor_table.py
   ```
   Он обновит `src/game/floor_kind.h` и `src/game/floor_modules.h` (оба — `gen`).
6. **Прогнать быстрые CMake-гейты (без сборки `build-win/`):**
   ```powershell
   cmake -DGIGA_ROOT=. -P tools/check_core_lock.cmake
   cmake -DGIGA_ROOT=. -P tools/check_source_rules.cmake
   cmake -DGIGA_ROOT=. -P tools/check_ladder.cmake
   ```
   Убедиться, что:
   - `GIGA_CORE_LOCK=PASS`
   - `GIGA_MODULE_WORDS` не выдал `НОВОЕ СЛОВО ЯЗЫКА`
   - `GIGA_COMMENTS` не превысил потолок (`2425` / `2212`)
   - `ladder` зелёный (папка `floors/<m>/` = `M` автоматически).
7. **Сдать L1 для компиляции, `ctest 11/11` и живого `--shot`:**
   - L1 собирает `build-win/`, гоняет `ctest`, снимает `--floor <N> --shot`, проверяет в логе `[zones]` **`components = 1`** (сухая связность), время генерации **`< 40 мс`**, 0 `standless` пропов, 0 утечек газа/проедания кислотой и отдаёт скриншоты на проверку `flash`-критику.
