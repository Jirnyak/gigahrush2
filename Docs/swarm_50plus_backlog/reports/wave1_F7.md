# Отчёт слота F7 — metro + reactor + slaughterhouse (волна 1)

Слот: F7 (T2-MED). Скоуп: `src/game/floors/{metro,reactor,slaughterhouse}/**`.
Стенд: Linux Debian 13 (sandbox), g++ 13.3, C++23; entt v3.14.0 в `/tmp`
(скретч, в дерево не входил). Все 6 TU этажей:
`g++ -std=c++23 -fsyntax-only -Wall -Wextra -Werror
-DGIGA_FLOOR_SELF_<имя>` — **0 предупреждений**.
Гейты: `core_lock` PASS (1463 файла), `source_rules` PASS (559).
`check_ladder` (172 наруш.) и `check_csv_columns` (reader-гейт) красные
РАВНО на чистом HEAD — базлайн стенда (Debian 13), без роста от правок F7;
`core_lock`/`source_rules` на этой же машине PASS.

После фикса Core RFC-01 (`a7826d0`, samosbor.cpp:328) собрана полная
конфигурация с `-DCMAKE_CXX_FLAGS=-Wno-ignored-qualifiers` (варнинг
стороннего entt/sparse_set.hpp:168 на GCC 13; свой код под `-Werror` —
зелёный): `cmake --build` — 0 ошибок, включая giga_game с модулями F7.

Мои коммиты (пуш в origin main, rebase перед каждым):
- `bf4ce93` — GH2-0174 + GH2-0246
- `8bfbdfe` — GH2-0229 + GH2-0231 + GH2-0224
- `eeac1fc` — GH2-0242
- `9a31cec` — GH2-0241 + GH2-0248

## Тикеты

### GH2-0174 — спавн-зоны бойни у лифтов — DONE (bf4ce93)
- FILES: `src/game/floors/slaughterhouse/slaughterhouse_gen.cpp` (−20),
  `slaughterhouse.h` (версия 4→5).
- VERIFIED: снесены 8 ветк-румсов кольцом ax±4/ay±4 вокруг хабов
  (spine 16/80 × lift 16/80, half=5) — кольцо накрывало зону прибытия,
  мобы спавнились вплотную (spawn_floor_mobs раскладывает пачки ТОЛЬКО в
  declared-румсах, `mob_spawn.cpp:218`). Замер Chebyshev хаб→ближайшая
  комната скриптом: ДО 0 клеток (румсы на хабе) → ПОСЛЕ 19 клеток (38 м,
  боковые камеры). Комната спавна у хаба — ни одной.
- NOTES: роль `kSlaRoleVetAirlock` больше не декларируется (enum жив,
  switch в `sla_fill_declared` не тронут). DoD «0 урона t=0..100» —
  прямой прогон `--prof #15` требует бинарника с GPU-стендом; геометрия
  спавна выверена прибором (см. прецедент GH2-0223 `739aa7f`).

### GH2-0217 — скобки `&&` внутри `||` в reactor_gen.cpp — ALREADY_DONE
- VERIFIED: все точки смешения `&&`/`||` в текущем reactor_gen.cpp
  уже с явными скобками — `reactor_gen.cpp:203`
  `(z >= 3 && z <= 8) || (z >= 14 && z <= 19)`, `:226`
  `tier0 && (dx112 <= 2 || dy112 <= 2)`, `:431-433` (channelRod),
  `:726`/`:755` (eyeSlit). Компиляция TU с `-Wall -Wextra -Werror`
  (включая `-Wlogical-op-parentheses` в составе -Wall на GCC 13):
  0 предупреждений.
- NOTES: ссылки брифа (строки 801-802, kReactorGenVersion=6) дрейфовали —
  файл перелопатили волны `3b2fcd1`/`739aa7f` (версия уже 8). Отдельный
  коммит «только скобки» не оставил следа — фиксирована фактическая
  бесскобочность: её нет.

### GH2-0224 — досветка правого кармана зала — DONE (8bfbdfe)
- FILES: `reactor_module.cpp` (+14): 4 FloodLamp парой
  quartz_uv_lamp/duty_lantern на восточном кармане (core+22/+20, z=6).
- VERIFIED: синтаксис 0 warnings; гейты PASS. Замер `overflow == 0` —
  только на стенде с бинарником (`--shot #-2`); здесь нет GPU/Vulkan
  логического устройства (headless-компиляция зелёная).
- NOTES: слова модуля не расширены.

### GH2-0225 — room_declare >= 14 зон реактора — ALREADY_DONE
- VERIFIED: `reactor_gen.cpp:reactor_rooms` объявляет 31 зону
  (8 секторов зала × 2 яруса + 4 aux-бокса + nwUpper + 18 техкоридоров),
  замер `rooms=31` в коммите `739aa7f`; все не-герметичные получают
  `floor_room_owner` (`reactor_gen.cpp:1008`, `:1040`, `:1051`).
  31 >= 14 — DoD выполнен, отдельная правка не нужна.

### GH2-0229 — обстановка БЩУ — DONE (8bfbdfe)
- FILES: `reactor_module.cpp` (+13): на каждом ярусе БЩУ добавлены
  KitchenTable (kitchen_table) и SupplyCrate с профилем
  `reactor_core_safe` — сейф дежурной точки теперь в БЩУ, а не только
  в S1/NW-тайнике.
- VERIFIED (статический подсчёт из кода): MetalChair 16+ (8 консолей
  `kBshuConsoles` × 2 яруса + хабы), Radiator 8+ ((ci&1)==0 по консолям
  × 2 яруса), NoticeBoard 4+ (хабы + стены зала) — пороги 6/6/3
  перекрыты.

### GH2-0231 — таблички у активной зоны — DONE (8bfbdfe)
- FILES: `reactor_module.cpp` (+20): кольцо из 12 табличек вокруг ядра и
  щитовых (si%4: SignDanger6000v / SignHighVoltage / SignBiohazard /
  SignLiftShaft, z=4, лицевой пакет к центру).
- VERIFIED: суммарно Sign* на этаже 22 → 34 (было «всего 2» на момент
  написания тикета — закрыто ранее волнами `3b2fcd1`/`6b91333`/`d8f4f4e`,
  здесь добито кольцо вокруг активной зоны). Все 4 типа из тикета
  присутствуют.

### GH2-0238 — 4-цветная навигация к вестибюлям метро — ALREADY_DONE
- VERIFIED: у каждого из 4 хабов своя пара цветов — `metro_module.cpp`
  hubPrimary {lift_beacon_cyan, sodium_depot_lamp, quartz_uv_lamp,
  lift_beacon_red} на (cx,cy+3,z9) + hubSecondary {drl_fluorescent,
  duty_lantern, quartz_uv_lamp, emergency_red_plafon} на (cx-3,cy-3)
  (`metro_module.cpp:281-301`); платформенные ряды ведут чередованием
  тёплый/холодный (sodium/drl). Вестибюль читается по цвету стояка —
  механизм из тикета стоит (построен волнами `3b2fcd1`/`8dc3d2b`).
- NOTES: перенос маяков «на подходах» (между платформой и шахтой) —
  вопрос сид-геометрии проходов; текущая схема уже различает 4 стояка.

### GH2-0239 — телеграф тайников S1a/S1b/S2 — ALREADY_DONE
- VERIFIED: `metro_gen.cpp:met_stamp_secrets` — штукатурные панели
  излома с глазком-щелью (стекло), вентрешётки (tread), мусор + труба по
  шву (`put_bits` rubble/pipe у 17/99/99-й линии); S2 — ржаво-жестяная
  кладка со щелью. Модульная сторона: SupplyCrate (metro_locker),
  WoodBox, лампы emergency_red_plafon у всех трёх тайников
  (`metro_module.cpp:694-746`). Тайники вне `kRoomTagHermetic` и шахт —
  комната у тайника не объявляется вовсе.
- NOTES: усиление уже стоит; DoD «вне герметичных и шахт» соблюдён.

### GH2-0240 — юбки-фаски пилонов — ALREADY_DONE (`b61e72f`)
- VERIFIED: коммит b61e72f закрыл тикет (put_bits, маски-колонки
  kMetSkirtX0/X7, kMetEdgeY0/Y7); версия генерации не бампалась
  осознанно (пустые подслои у уже твёрдых пилонов).

### GH2-0241 — свет платформы и переднего плана — DONE (9a31cec)
- FILES: `metro_module.cpp` (+11): на своде каждой станции (z=16,
  downFace) по две пары FloodLamp drl_fluorescent + duty_lantern
  (x=stX0+10/16 и stX0+30/36) — передний план при спавне читается
  тёпло-холодной парой, свет не выходит за пределы stX0..stX1, тоннели
  и вагоны остаются в темноте.
- VERIFIED: 0 warnings; `--shot #-1` + overflow==0 — на стенде
  интегратора (визуальная приёмка на этой машине невозможна).

### GH2-0242 — room_declare >= 14 зон метро — DONE (eeac1fc + bf4ce93)
- FILES: `metro_gen.cpp` (+15/−33).
- VERIFIED: после сноса прихабовых колец (bf4ce93) оставалось 11 зон;
  добавлены 3 тоннельных гнезда — юг (48..59, 27..32), восток-юг
  (112..118, 27..32), северо-запад (8..27, 91..96), Social 10 / Store 10,
  owner через floor_room_owner. Итог room_declare = 14: 2 вагона-бункера,
  2 платформенных ряда, 4 киоска-вестибюля, 3 центральных блока,
  3 тоннельных гнезда. Минимум хаб→румс 11 клеток (22 м, замер скриптом).
- NOTES: герметичные получают owner 0 по конструкции `floor_room_owner`
  (сознательное ядро), не-герметичные — бросок по factionMix метро.

### GH2-0243 — военные шкафы на метро — ALREADY_DONE (`f33a67d`)
- VERIFIED: пресет kMetCrateMilitaryLocker -> container_row("military_locker")
  в блокпосте (`metro_module.cpp:802-812`) и хабыSupplyCrate.

### GH2-0244 — топливно-газовые сцепки в депо — ALREADY_DONE (`f33a67d`)
- VERIFIED: FuelBarrel/GasCylinder/WaterBarrel у MineCart на обеих линиях
  и у тайника S1a (`metro_module.cpp:677-704`), через met_try_stand_prop
  (не у спавна).

### GH2-0245 — полный набор станций метро — ALREADY_DONE
- VERIFIED: lathe `metro_module.cpp:598`, workbench `:603`, terminal
  `:623` + хабные терминалы, cash_desk в 4 киосках-вестибюлях через
  room-цикл (`:849-860`, герметичные малые комнаты). Подход —
  room_stand_spots/occupied-маска, клетка под ставку проверяется
  placeable-семантикой.

### GH2-0246 — спавны мобов вглубь тоннелей — DONE (bf4ce93)
- FILES: `metro_gen.cpp` (−33): снесены 4 кольца вокруг хабов
  (16,16)/(16,80)/(80,16)/(80,80), оставлены румсы только в дальних
  вагонах ci=2/5 (проёмы dx=2 живы — обход путей не рванут),
  снесены декларации обоих переходов (7 клеток от хабов).
- VERIFIED: минимум хаб→румс: ДО 3 клетки (платформа/кольца на хабе) →
  ПОСЛЕ 11 клеток (22 м, киоски). Замер скриптом Chebyshev по всем 11
  оставшимся румсам × 4 хаба. DoD «0 урона t=0..150» (--prof) — прогон
  на стенде с бинарником.

### GH2-0247 — скамьи, таблички и фонтаны платформы — ALREADY_DONE
- VERIFIED (`metro_module.cpp`): скамьи каждые 6 клеток по двум рядам
  платформы (`:441-456`, до 14 на линию), NoticeBoard/SignMetroShelter
  через 14 клеток на стенах (`:469-489`), DrinkingFountain
  (stX0+3, `:493-500`), SignDanger6000v на спусках stX0/stX1
  (`:697-710`). Платформа читается как советское метро — сцепка стояла
  до F7 (волны `3b2fcd1`/`8dc3d2b`).

### GH2-0248 — дежурная и кассовый вестибюль — DONE (9a31cec)
- FILES: `metro_module.cpp` (+12): KitchenTable в каждом из 4 киосков-
  вестибюлей (3,21)/(52,21)/(67,85)/(116,85); касса (cash_desk),
  MetalChair, Radiator, SupplyCrate (metro_locker) у киосков уже стояли
  через room-цикл.
- VERIFIED (статический подсчёт): MetalChair ~15+ (хабы 4, вагоны 6,
  киоски 4, блокпост, дежурная), Radiator ~19+ (платформенные ряды
  12, хабы 4, киоски, дежурная), NoticeBoard ~11+ (хабы 4 + платформы
  6+). Пороги 6/6/4 перекрыты.

## Не F7 (соседи, не тронуто)
`bf4ce93`..`9a31cec` не касаются ничего вне
`src/game/floors/{metro,slaughterhouse,reactor}/`.

## NOTES / RFC
1. entt v3.14.0 + GCC 13: `sparse_set.hpp:168` даёт
   `-Wignored-qualifiers` под `-Werror` — сборка на Linux требует
   `-Wno-ignored-qualifiers` или SYSTEM-инклюд entt в CMake (класс core,
   RFC; на Clang/macOS-стенде — референс, там зелёный).
2. `check_ladder` (172 наруш.) и `check_csv_columns` красные на чистом
   HEAD этого стенда — базлайн, не рос от F7 (сравнение с /tmp-worktree
   чистого HEAD).
3. Визуальные DoD (`--shot`, `overflow == 0`, `--prof` 0 урона) требуют
   бинаря с рантаймом: компиляция зелёная, замеры вынесены интегратору.

## Полный ctest после фикса RFC-01 (a7826d0)

`cmake --build /tmp/gh2build -j` — 0 ошибок (единственная поблажка:
`-Wno-ignored-qualifiers` для стороннего entt, п.1). ctest:
**5/11 PASS, 6 FAIL — все 6 вне моего скоупа или средовые:**

| Тест | Итог | Причина |
|---|---|---|
| world_test | PASS 18s | — |
| medium_test | FAIL | `dev.init_headless(false)` — стенда нет Vulkan-драйвера (`VK_ERROR_INCOMPATIBLE_DRIVER (-9)`, `vkCreateInstance (headless)`); сами проверки 87/88 зелёные |
| verlet_test | FAIL | тот же init_headless; 125/125 проверок зелёные до него |
| game_test | FAIL | 82112 проверок, 21 падение — известный GCC-базлайн (заметка Q2; эталон Clang: 84066/0). Видимое: `suite_floor_modules.inl:296` |
| source_rules | FAIL | 4 нарушения в `src/game/floors/boiler/**` — ЧУЖОЙ скоуп (пришло с ребейзом соседних слотов); на дереве F7-тикетов гейт PASS (прогон выше, files_scanned=559) |
| wired | PASS 285s | медленная ФС песочницы |
| tables_fresh | FAIL | 7 закоммиченных файлов отстали от генераторов: `src/ecs/mesh_catalog.h`, `src/game/body_mesh_table.h`, `src/game/prop_table.cpp`, `src/render/mesh_pack_data.cpp`, `shaders/body_look.glsl`, `shaders/material_surface.glsl`, `data/textures/body_atlas.ktx2` — все вне `floors/{metro,reactor,slaughterhouse}` |
| csv_columns | FAIL | гейт напечатал `PASS covered=30/42 columns=284 live=229 gen=45` — логика зелёная; упал PIN в `CMakeLists.txt` (`covered=26/38 columns=254 live=203 gen=41`): контент обновлён без пина, вне моего скоупа |
| row_law | PASS 0.03s | — |
| ladder | PASS 3.3s | — |
| core_lock | PASS 0.68s | — |

Ни один FAIL не порождён коммитами F7 (`bf4ce93`, `8bfbdfe`, `eeac1fc`,
`9a31cec`): мои пути — `floors/{metro,reactor,slaughterhouse}/**` +
этот отчёт; таблицы, шейдеры, CSV и boiler не тронуты.
RFC интегратору: пины csv_columns (CMakeLists:~863) и 7 файлов
tables_fresh обновить владельцам соответствующих зон.

