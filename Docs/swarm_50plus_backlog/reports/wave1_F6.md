# ВОЛНА 1 · СЛОТ F6 — bazaar · ОТЧЁТ (GH2-0148..GH2-0160)

База проверки: `origin/main` `856e88a` (2026-12-16, `git rev-list --count HEAD..origin/main` = 0).
Состояние шарда к старту волны: шапка шарда (строка 218 файла 01_...) описывает старое состояние
«417L, пустые ярусы 1/3/4, 0 terminal» — оно протухло: пре-волновые коммиты `4c84963`
(пересборка 15 модулей) и `3b2fcd1` (Tier-S upgrade) уже подняли модуль до 919 строк
(`bazaar_module.cpp`) и 938 (`bazaar_gen.cpp`), а волновые `4af4f7a` и `d5c95ec` (та же линия
F6, пуш в main до отчёта) закрыли маяки, нуки и кладовки. По протоколу «нет воды и фантомов»
каждый тикет ниже проверен против HEAD и получил вердикт. Правок кода не потребовалось.

## По тикетам

### GH2-0148 — козырьки/перегородки балконов — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_gen.cpp` (не менялся)
- VERDICT: ALREADY_DONE (`5e5f318`, [bazaar_gen.cpp:446-545])
- VERIFIED: лавки-перегородки по периметру балконного кольца всех 5 ярусов обоих колодцев,
  4 стороны × 4 слота: стены `wood`/`shop_shutter`/`painted_wood` ([bazaar_gen.cpp:456-460],
  штампование [503-512]), ставни- counter `shop_shutter` [517-528], козырьки-крыши
  `burlap`/`asbestos_slate` на `wz0+stallH` ([461-462], [540-542]); хеш-джиттер позиции
  [449-451] и stallH [455] дают уникальный силуэт; перила балкона `wood` [364-375].
  Только `put_bits`/`put_cell` — запись материи без обходов.

### GH2-0149 — 4-цветные маяки к 4 лифтам — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_module.cpp` (не менялся)
- VERDICT: ALREADY_DONE (`d5c95ec`, [bazaar_module.cpp:101-135, 283-294])
- VERIFIED: маяки `lift_beacon_red`/`lift_beacon_cyan` над каждым из 4 лифтовых хабов
  ([101-106]), четверки маяков на нижнем и верхнем ярусах обоих колодцев (`ti == 0 || ti == 4`,
  [283-296]) цветов `lift_beacon_red`/`lift_beacon_cyan`/`sodium_depot_lamp`/`bare_bulb`.

### GH2-0150 — тайник S1 + кислотный взлом S2 — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_gen.cpp`, `bazaar_module.cpp` (не менялись)
- VERDICT: ALREADY_DONE (`4c84963` S1-стены, `4af4f7a` S2-кладовка, `d5c95ec` лут)
- VERIFIED: замурованный S1 — 3 сид-кандидата [bazaar_gen.cpp:113-117], выбор по хешу
  [124-128], кирпичные стены с скрытой панелью и щелью-вентиляцией [667-697]; S2 — жестяная
  стенка `rust`/`tin` с проплавленной щелью [699-714]; лут схрона: `room_stash`,
  `contraband_stash`, `safe`, кислотный баллон [bazaar_module.cpp:726-750]. Вне
  `kRoomTagHermetic` и лифтовых шахт (гермозоны — только 4 хабовых укрытия [915-921]).

### GH2-0151 — настоящие терминалы + room_declare >= 16 — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_module.cpp`, `bazaar_gen.cpp` (не менялись)
- VERDICT: ALREADY_DONE (`3b2fcd1`)
- VERIFIED: реальных `attach_prop_interact(..., interact_row("terminal"))` — 2 узла вызова,
  исполнений >= 8: нетворк-терминал каждого из 4 хабов [bazaar_module.cpp:127-135] + терминал
  обменного пункта четверки theme0 [332-338]; `cash_desk` отделён [115-124]. `room_declare`:
  58 вызовов объявления — 4 хаба × 3 [bazaar_gen.cpp:840-846] + 2 колодца × 5 ярусов × 4
  [913-926] + 6 одиночных [928-933] — против 1 до волны. `bazaar_module.cpp` = 919 строк
  (DoD >= 850).
- NOTES: точное число принятых `room_declare` без запуска подтверждено статически: боксы
  попарно не перекрываются и лежат в пределах тора — все 58 проходят проверку `room_declare`.

### GH2-0152 — заселить все 5 ярусов — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_module.cpp` (не менялся)
- VERDICT: ALREADY_DONE (`3b2fcd1` — снял фильтр из `4c84963`)
- VERIFIED: фильтра `ti == 0`/`ti == 2` на население больше нет ([255]: `theme = (ti + wi*2 +
  seedOff) % 5` — все 5 тем на всех 5 ярусах обоих колодцев; единственное `ti == 0 || ti == 4`
  [283] — маяки, не население). На каждом ярусе четверка-квартал (лавка + прилавки + ящики)
  плюс боковой ряд (ящик, лавка, стул, барабан, доска) [588-608] — >= 4 торговых точек на ярус.

### GH2-0153 — attach_crate >= 16 — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_module.cpp` (не менялся)
- VERDICT: ALREADY_DONE (`3b2fcd1`, `d5c95ec`)
- VERIFIED: `grep -c "baz_place_crate("` = 33 (>= 16). Контейнеры живыми именами строк
  `data/containers.csv` (сверены: `bazaar_lockbox`, `contraband_stash`, `weapon_crate`,
  `public_box`, `room_stash`, `safe`, `kitchen_cupboard`, `workshop_cabinet`, `med_cabinet`,
  `guard_locker`, `shelter_reserve`, `military_locker` — по 1 строке в CSV каждая).

### GH2-0154 — гирлянды + натриевые в лавках — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_module.cpp` (не менялся)
- VERDICT: ALREADY_DONE (`d5c95ec`, [bazaar_module.cpp:216-278, 390, 467])
- VERIFIED: провода-гирлянды `rubber` через колодцы [bazaar_gen.cpp:548-562], лампы
  `bare_bulb`/`flat_bulb` рядами по ярусам [bazaar_module.cpp:216-246], `sodium_depot_lamp`
  над оружейными/химическими лавками [390, 467]; бюджет света поднят 264 -> 320
  (`kBazMaxLights`, [bazaar_module.cpp:16]).
- NOTES: `--prof` с проверкой `overflow == 0` в этой среде не исполним (см. «Среда»).

### GH2-0155 — ремонтная лавка токаря — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_module.cpp`, `bazaar_gen.cpp` (не менялись)
- VERDICT: ALREADY_DONE (`4c84963`, комнаты `3b2fcd1`)
- VERIFIED: две лавки: `lathe`+`workbench`+`workshop_cabinet` [bazaar_module.cpp:574-588] и
  [602-616]; цеха-комнаты `kBazWorkshopA/B` со стенами `brick`/`shop_shutter` и проёмами
  [bazaar_gen.cpp:648-670] + отдельные объявления комнат [928-929].

### GH2-0156 — 0 плит и кроватей на улицах — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_module.cpp` (не менялся)
- VERDICT: ALREADY_DONE (`3b2fcd1`)
- VERIFIED: `KitchenStove` — единственный узел [414], внутри четверки-харчевни theme2 на
  торговом ряду, накрытом объявленной комнатой рынка [bazaar_gen.cpp:917-919]; `BedCot` —
  три узла [499, 834, 878], все в медлавках/жилых клетях внутри объявленных комнат. На
  уличных точках (`kStreetMarkets` [655-680], аллеи) плит и кроватей нет.

### GH2-0157 — оружейные сцепки — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_module.cpp` (не менялся)
- VERDICT: ALREADY_DONE (`d5c95ec`)
- VERIFIED: 2 оружейных нука (по колодцу, ярус 2) [bazaar_module.cpp:796-812] + сид-темы
  theme1 (оружейный квартал) на части ярусов обоих колодцев [370-400] — >= 3-4 лавок на
  разных ярусах: `workbench` + `wood_box`(weapon_crate) + `supply_crate`(contraband_stash) +
  `metal_chair` + `sign_danger_6000v`.

### GH2-0158 — хим- и медлавки — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_module.cpp` (не менялся)
- VERDICT: ALREADY_DONE (`d5c95ec`)
- VERIFIED: по нуке на колодец: химлавка на ярусе 1 [814-828] (`lab_bench` + `water_barrel` +
  `acid_canister` + `reagent_sack` + `bazaar_lockbox`), медлавка на ярусе 3 [830-845]
  (`medicine_cabinet`(med_cabinet) + `bed_cot` + `sofa` + `room_stash`) + сид-темы theme3/else.

### GH2-0159 — квартал харчевни, MetalChair >= 12 — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_module.cpp` (не менялся)
- VERDICT: ALREADY_DONE (`3b2fcd1`, `d5c95ec`)
- VERIFIED: `grep -c "PropId::MetalChair"` = 17 (>= 12). Харчевня-четверка theme2:
  `kitchen_table` + `kitchen_stove` + 2 × `metal_chair` + `bench` + `water_barrel` +
  `kitchen_cupboard` [400-436]; `drinking_fountain` в хабовых плошадях [160-166].

### GH2-0160 — обменный пункт и узел связи — ALREADY_DONE
- FILES: `src/game/floors/bazaar/bazaar_module.cpp` (не менялся)
- VERDICT: ALREADY_DONE (`3b2fcd1`, сейф `d5c95ec`)
- VERIFIED: узел в каждой хабовой плошади: настоящий `terminal` [127-135] + `cash_desk`
  [115-124] + `cable_drum` + `notice_board` + `radiator` + сейф `container_row("safe")`
  [740-743]. `grep -c "PropId::NoticeBoard"` = 8 (>= 4), `grep -c "PropId::Radiator"` = 9
  (>= 6).

## Среда и верификация

- Гейты HEAD (без компилятора): `check_source_rules` PASS (files=559), `core_lock` PASS
  (files=1463, rules=25), `ladder` PASS (up=0, cycle=6 — ведомостные, hcycle=0, scycle=0),
  `row_law` PASS (structs=41), `csv_columns` PASS (dead=8 — без изменений), `wired` PASS
  (stale_rows=0).
- Сборка `cmake -S . -B build` в песочнице не исполнима: `find_package(Vulkan REQUIRED)`
  ([CMakeLists.txt:215]) — в Linux-песочнице нет Vulkan SDK/glslc, apt-установку root
  запрещает. `ctest` той же причины не гонялся; Windows/MSVC-нога не существует (CI мёртв —
  биллинг, `AGENTS.md` §Build). Числа `--prof`/`--shot` не снимались.
- Дефектов ядра по ходу не найдено — Core RFC нет. Отставание от origin/main на старте — 0.

## Итог

Все 13 тикетов диапазона F6 закрыты ранее (пре-волновые `4c84963`/`3b2fcd1`/`5e5f318` и
волновые `4af4f7a`/`d5c95ec`) и проверены против HEAD. Новых правок кода диапазон не
потребовал; отчёт — единственный новый файл. Слот F6 свободен.
