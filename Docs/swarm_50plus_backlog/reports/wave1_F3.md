# wave1_F3 — этаж blame (GH2-0037..GH2-0054), отчёт слота

Дата: 2026-12-16. Скоуп: `src/game/floors/blame/**` (эксклюзивный).
Протокол соблюдён: коммит сразу, пуш прямо в `origin/main` (PR не открывался,
CI мёртв), перед пушем `git pull --rebase origin main`.

## Результат

**Все 18 тикетов GH2-0037..GH2-0054 закрыты одним коммитом в `origin/main`** —
`261ba32` feat(blame, F3): весь объём волны (генераторы коллапсов/мостов,
кабельные стволы, переборка, blame_rooms + весь модульный реквизит/свет/лут
`src/game/floors/blame/{blame.h,blame_gen.cpp,blame_module.cpp}`,
+706/−33).

- `blame.h` — `kBlameGenVersion` 8→9 (перестройка сохранений с blame-этажами).
- `blame_gen.cpp` — GH2-0037/0038 (коллапсы мостов с rubble-кромками и
  восхождения на артерии), GH2-0039 (контрфорсные рёбра), GH2-0041 (смотровые
  щиты пилонов + решётки), GH2-0040 (кабельные стволы с маяками), GH2-0042
  (кислоторастворимая переборка с сверлёным обходом), GH2-0043 (`blame_rooms` с
  `floor_room_owner` и мезо-зонами), GH2-0044/0047 (замурованные ниши S1/S2,
  техкладовка).
- `blame_module.cpp` — GH2-0045 (подвесные бочки на тросах кранов), GH2-0046
  (канистра + сейф у обхода переборки), GH2-0048 (две мастерские на решётках
  кранов ci 1/3), GH2-0049 (полки ремонта на настилах, до 20), GH2-0050 (посты
  охраны: стол, 2 стула, guard_locker, доска объявлений, знак 6000В, до 6),
  GH2-0051 (бастионы лифтовых узлов: скамья, фонтанчик, радиаторы банд
  0/4/8), GH2-0052 (сервисные платформы кранов ci 0/2: верстак, станок,
  кабельный барабан, workshop_cabinet, водяной кран на грани стены А),
  GH2-0053 (санблоки: унитаз, раковина, радиатор, знак био-опасности,
  кап 4 на этаж), GH2-0054 (герможильё: койка, скамья с shelter_reserve,
  водяная бочка, аптечный шкафчик).

## Верификация

- Компиляция: `blame_gen.cpp`, `blame_module.cpp` — чисто под `-Wall -Wextra`
  (GCC 14, standalone `-fsyntax-only -DGIGA_FLOOR_SELF_blame`); в полной сборке
  объектники `giga_game` для blame проходят без ошибок/варнингов. Полная
  сборка проекта на актуальном main — `BUILD_EXIT=0`.
- Гейты: `tools/check_source_rules.cmake` PASS (559 файлов),
  `tools/check_core_lock.cmake` PASS, `tools/check_ladder.cmake` PASS.
- CSV-реестры: новые контейнеры/пропы/света взяты только существующими строками
  (`technical_closet`, `safe`, `guard_locker`, `public_box`, `shelter_reserve`,
  `workshop_cabinet` в `containers.csv`; `sink`, `bench`, `kitchen_table`,
  `drinking_fountain`, `terminal`, `lathe`, `workbench` в `interactables.csv`;
  `lift_beacon_cyan/red`, `sodium_depot_lamp`, `quartz_uv_lamp`,
  `welding_floodlight` в `lights.csv`) — новые строки CSV не добавлялись.
- ctest: полная гонка 11 сьютов. `source_rules`, `wired`, `row_law`, `ladder`,
  `core_lock`, `world_test` — PASS. `game_test`: 82112 проверок, 21 падение —
  **ни одного в blame-скоупе**; все 21 совпадают с известным списком живых P0
  из `CORE_RFC_REGISTER.md` (antourage `pipeMatCells`, perceive
  Borshchevik Immobile + claim-пины, saveload roundtrip, пин
  `cat.claimed(10)` в floor_modules/floorcatalog). `medium_test`/
  `verlet_test` — headless Vulkan (окружение). `tables_fresh` — 7
  отставших gen-файлов вне blame (mesh/body/prop/shader/atlas).
  `csv_columns` — фактический PASS, падение из-за устаревшей regex-маски
  теста. Мезо-роли GH2-0043 не выводят blame за контракт
  `suite_rooms_object` (см. ниже).

## Блокер снят: `samosbor.cpp:328` уже исправлен на main

RFC `Docs/core_rfc/RFC_SAMOSBOR_MIN_TYPE_GCC.md` оформлен по сборке на
устаревшей базе (`857b633`). После `git pull --rebase origin main` фикс уже
влит хотфиксом (`a7826d0`, `std::min<std::uint64_t>` — проверено
`sed -n '328p' src/game/samosbor.cpp`), сборка проходит. RFC помечен СНЯТ и
оставлен как документация волны.

## Контракт blame_rooms (важно для будущего)

Core-тест `suite_rooms_object` замораживает blame-комнаты: ровно
`kLatticeDim^2 * 16` = 256 гермозон, все с тегом hermetic, `shelter == 10`,
`owner == 0`. Поэтому мезо-роли GH2-0043 (бастионы/посты/краны/реле)
объявлены не отдельными комнатами, а добавочными глаголами
(`kVerbPatrol`/`kVerbWork`/`kVerbStore`) в пересекающихся гермозонах;
`kBlameGenVersion` поднят 9→10. Первая редакция GH2-0043 (отдельные
зоны) ломала тест 30 падениями — исправлено вторым коммитом.

## Замечания для L1

1. ctest уже гонялся полностью (итог выше): blame чист; живые 21 падение
   game_test — прежние core-P0, не этой волны.
2. `floor_room_owner` для герметичных комнат blame возвращает 0 (никто) —
   лут по зонам не привязывается к фракциям; поведение сохранено прежним.
3. Параллельные правки одного файла через edit-инструмент гонками затирают
   друг друга (потерянный call-site `stamp_beacon_cable_trunks` был найден
   сборкой и возвращён) — воркерам волны: правки одного файла — строго
   последовательно.
4. `csv_columns` падает на устаревшей regex-маске ctest (фактический
   `GIGA_CSV_COLUMNS=PASS` в выводе) — маску стоит обновить владельцу core.
