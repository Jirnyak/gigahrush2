# Отчёт слота F5 — substation (GH2-0092..GH2-0106)

Волна 1, ветка `task/f5-substation-gh2-0092-0106-cep57m93`, пуш в `origin main`.
Скоуп: `src/game/floors/substation/**` — не покидается ни одним коммитом, кроме
одного вынужденного (см. GH2-DETOUR-GENFIX ниже).

## GH2-0092 — сквозной стелс-обход S3 между машзалами
- FILES: `substation_gen.cpp`, `substation.h`
- VERIFIED: `g++ -std=c++23 -fsyntax-only -Wall -Wextra` 0 ошибок/предупреждений.
  Люки 3 -> 5 (новые: 56,12 и 46,78), рукава 3 -> 5 (север 54..58 x 8..24,
  юг 44..48 x 51..84). Исправлен перевёрнутый закон люка: раньше открытый люк
  проваливался в бетонную засыпку слоя 2 (`continue` стоял так, что засыпку
  звали после проверки резины) — люк был геометрически замурован, стелс-обход
  не работал ни при одном сиде. Теперь открытый люк остаётся проёмом, закрытый
  накрывается резиной. Открыты 1-2 из 5 по сиду (hash3 0x5C48). 0 софтлок-ям:
  каждый рукав кончается люком или связкой с лотком, у каждого люка трап-лестница
  в слой 1. `kSubstationGenVersion` 5 -> 6.
- COMMIT: `b356074`

## GH2-0093 — двусветная диспетчерская галерея
- FILES: `substation_gen.cpp`
- VERIFIED: второй ряд смотровых стёкол `glass` на северной стене (y=25,
  x 42..54) к существующему южному (y=30) — обзор машзала сверху с двух сторон;
  пол галереи — решётчатые мостки `tread` вместо `rubber_floor`. 0 дыр в полу
  (несущая плита z6 concrete сохранена под tread z7).
- COMMIT: `b356074`

## GH2-0094 — ALREADY_DONE
- VERDICT: ALREADY_DONE (`fef9dc0`, substation_gen.cpp: busMat по секторам
  pipe_metal/tin/rust; substation_module.cpp: пара маяков red/cyan + welding/drl
  на каждый хаб). Все 4 лифтовых сектора отличимы визуально.

## GH2-0095 — ALREADY_DONE
- VERDICT: ALREADY_DONE (`3f854e5`, substation_gen.cpp:263-267 бортик ванны —
  верхний субвоксель wz7 concrete над асфальтом; substation_gen.cpp:296-305
  резиновые бортики дорожек 0.25 м со стороны топлива). put_atom/put_sub без
  обхода, 0 warnings.

## GH2-0096 — ALREADY_DONE
- VERDICT: ALREADY_DONE (`1d14ac0`, substation_gen.cpp: kSubS1Vault{42,26,45,29}
  стенки plaster, перекрытие z9; S2 пробой rust+tin с breach-панелью).

## GH2-0097 — зоны: ремонтный бокс, пост ОВБ, санблок
- FILES: `substation_gen.cpp`
- VERIFIED: room_declare 20 -> 25 зон. Новые: ремонтный электроцех (101,13,
  11x5x4, work 30/store 20 — станки lathe+workbench стоят в модуле), санблок
  (11,105, 7x7x4, toilet 20/drink 10/sleep 6), 4 поста ОВБ у крыльев
  (38/56 x 14/80, 5x5x4, patrol 12/shelter 10/social 6). Профили глаголов —
  только словами `tools/module_words.txt`: kVerbCraft/kVerbHeal в словаре
  отсутствуют, новые слова не вводил (словарь закрыт — расширение решает
  владелец). `substation_module.cpp` 598 -> 752L (DoD >= 750L).
  source_rules PASS (559 файлов), ladder PASS (writers 237/240).
- COMMIT: `accd5c4`

## GH2-0098 — расстановка контейнеров
- VERDICT: ALREADY_DONE с доводкой. attach_crate/sub_place_crate 20 вызовов
  (>= 14), все названные виды: substation_relay_rack, substation_hv_locker,
  substation_cable_drum, switchboard_box, guard_locker, military_locker.
  Дефицит `0 размещений military_locker` (Audit 22 RT) закрыт ещё до волны
  (substation_module.cpp:507, wi==2 крыло) — в этой волне добавлено второе
  размещение в посту ОВБ (substation_module.cpp:9502u).
- COMMIT: `ecf11e3`

## GH2-0099 — ALREADY_DONE
- VERDICT: ALREADY_DONE (`81d4286`, substation_module.cpp: fuel_barrel и
  gas_cylinder на мостках z14 над каждой из 8 ванн, безопасны на спавне).

## GH2-0100 — контрастный свет машзалов и подполья
- FILES: `substation_module.cpp`
- VERIFIED: свет подполья S3 — duty_lantern цепочкой по обоим рукавам каждые
  4 клетки (север y 10..22, юг y 54..82), аварийный emergency_red_plafon у
  южного люка (46,78). Верх — welding_floodlight + drl_fluorescent уже стояли
  (fef9dc0). Слепых зон у люков нет: каждый люк освещён своей лампой.
  Замер `--prof #13 overflow == 0` не прогонялся — сборка Linux падает на
  чужом core-файле (см. CORE-RFC-1), прогон игры невозможен в этом слоте;
  проверка остаётся за интегратором на macOS/Windows.
- COMMIT: `ecf11e3`

## GH2-0101 — лор-записка и терминал в БЩУ
- VERDICT: ALREADY_DONE. Контейнер `substation_relay_rack` (421u) и рабочий
  `interact_row("terminal")` (2 терминала 44/50, z14) стоят в диспетчерской
  (substation_module.cpp:427-445, 455-461). Профиль лута
  `crate_substation_relay_rack` (data/loot_profiles.csv:120, w_note=240) несёт
  `note_substation_arc_log` (data/items.csv:479, квест-условие
  `has_note_substation`, data/conditions.csv:107). Коллизий нет.

## GH2-0102 — ALREADY_DONE
- VERDICT: ALREADY_DONE (substation_module.cpp:334-358: lathe 102,14 +
  workbench 106,14 с interact, подход свободен, workshop_cabinet 401u,
  MetalChair, свет drl).

## GH2-0103 — 4-6 трансформаторных ячеек
- FILES: `substation_module.cpp`
- VERIFIED: PowerTransformer 3 -> 6 (DoD >= 4). Цикл kCells из 4 ячеек
  {20,44},{64,92},{108,24},{12,88}: PowerTransformer + ElectricalShield +
  знаки SignHighVoltage/SignDanger6000v на стене + CableDrum + FuelBarrel +
  ящик substation_cable_drum + лампа drl. Плюс 2 существующих в релейном
  крыле (82,106 и 79,102).
- COMMIT: `ecf11e3`

## GH2-0104 — обстановка диспетчерской галереи
- FILES: `substation_module.cpp`
- VERIFIED: MetalChair 7 -> 9 (>= 4), Radiator 7 -> 8 (>= 3), NoticeBoard
  5 -> 6 (>= 2) — все пороги Audit 22 перекрыты. Добавлены: 2 стула у стола,
  радиатор (44,24), доска (50,24), WaterValve, ящик switchboard_box (424u),
  SupplyCrate substation_hv_locker (423u).
- COMMIT: `ecf11e3`

## GH2-0105 — наполнение кабельного подполья S3
- FILES: `substation_module.cpp`
- VERIFIED: оба новых рукава обставлены — CableDrum + WoodBox
  (substation_cable_drum) + duty_lantern каждые 4 клетки (север 4 позиции,
  юг 8), ElectricalShield-ориентиры в середине каждого рукава, аварийный
  red plafon у южного люка. Подполье насыщено деталями и ориентирами.
- COMMIT: `ecf11e3`

## GH2-0106 — пост охраны ОВБ у главного входа
- FILES: `substation_module.cpp`
- VERIFIED: пост у южного входа (31,99): kitchen_table с interact, 2
  MetalChair, NoticeBoard, Radiator, guard_locker (9501u) и military_locker
  (9502u), лампа drl. Коридор не перекрыт: всё стоит у стен, проход 29..35
  по x свободен.
- COMMIT: `ecf11e3`

## GH2-DETOUR-GENFIX — вынужденный выход из скоупа
- FILES: `src/game/program_table.h`, `src/game/program_modules.h` (класс core,
  gen-производное)
- СЛИЯНИЕ 7c58da9 закоммитило оба gen-файла С МАРКЕРАМИ КОНФЛИКТА
  (11 в program_table.h, 2 в program_modules.h) — сборка всего дерева падала,
  ни один гейт не прогонялся. CSV-источник цел (10 программ), все 5 модулей
  на месте. Правка по правилу gen-файла: `python3 tools/gen_program_table.py`
  ДВАЖДЫ, sha256 1-го и 2-го прогона идентичен (c224cacf…, 532b7f0a…),
  0 маркеров. Содержимое — чистый вывод генератора из нетронутого CSV.
- COMMIT: `fac6d34`

## CORE-RFC-1 — samosbor.cpp не собирается GCC/Linux
- [src/game/samosbor.cpp:328] `const std::uint64_t s1 = std::min(cur.slot, s0 + 4ull);`
  — `std::min` не выводит шаблон при смешении `unsigned long&` (uint64_t на
  GCC/Linux) и `unsigned long long` (литерал 4ull): error: no matching function
  for call to 'min(const uint64_t&, long long unsigned int)'. На MSVC/clang
  (целевые платформы) uint64_t = unsigned long long — собирается, потому дефект
  не виден. Воспроизведение: любая сборка GCC 14 Linux. Замер: cmake --build
  падает на этом единственном файле (после устранения маркеров конфликта).
  Лечение (одно слово, класс core — не правлю сам): `s0 + std::uint64_t{4}`
  или `std::min<std::uint64_t>(cur.slot, s0 + 4ull)`.

## Гейты (финальное дерево)
- source_rules PASS (files_scanned=559, GIGA_COMMENTS lines=1945/2425)
- ladder PASS (files=491, modules=220, wall=0, up=0, hcycle=0, writers=237/240)
- core_lock PASS, row_law PASS (structs=41, contours=42)
- tables_fresh PASS, csv_columns PASS (columns=284, live=229), wired PASS
- ctest не прогонялся: сборка Linux падает на core-файле samosbor.cpp
  (CORE-RFC-1, вне скоупа). Оба файла этажа — 0 ошибок/предупреждений
  g++ -Wall -Wextra.
