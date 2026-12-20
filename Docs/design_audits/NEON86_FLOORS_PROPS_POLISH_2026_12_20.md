# Отчёт NEON-86: модули этажей, котельная, точки воплощения и калибровка `data/props.csv` (2026-12-20)

Работа выполнена по дорожке К (пункты К2, К3, К4) и хвостам из `NEXT_SESSION.md` (строки 207, 263-266). Код ядра, оболочки, рендера, звука и чужих слотов не тронут.

## 1. Повороты пропов в Хабе и Хрущах

Канон лица модели в движке (коммит `0ae76467`): локальный вектор `-Y` (`(0, -1, 0)`). Поворот `quat_about_z(yaw)` переводит его в `(sin(yaw), -cos(yaw), 0)`:
- грань `X+` (`axis == 0, dir > 0`): `yaw = +pi/2`, лицо смотрит в `+X`;
- грань `X-` (`axis == 0, dir < 0`): `yaw = -pi/2`, лицо смотрит в `-X`;
- грань `Y+` (`axis == 1, dir > 0`): `yaw = pi`, лицо смотрит в `+Y`;
- грань `Y-` (`axis == 1, dir < 0`): `yaw = 0`, лицо смотрит в `-Y`.

Исправления:
1. `src/game/floors/hub_zero/hub_zero_module.cpp:270-277` (`hz_place_wall_prop`): раньше ставился фиксированный `yaw = (axis == 0) ? 1.5707963f : 0.0f` без учёта знака `dir`, из-за чего настенные пропы на гранях `X-` и `Y+` стояли лицом в стену. Теперь угол учитывает `dir` по всем 4 граням. Недостижимая ветка `axis == 2` удалена.
2. `src/game/floors/hub_zero/hub_zero_module.cpp:221-222` (`hz_place_stand`, запасной путь): исправлен обратный знак угла по оси `Y` (`bdir > 0 ? kPi : 0.0f`).
3. `src/game/floors/khrushi/khrushi_module.cpp:594-596` (`kh_find_room_wall_spots`): исправлен обратный знак по оси `Y` (`wdir > 0 ? kKhPi : 0.0f`).
4. `src/game/floors/khrushi/khrushi_module.cpp:693, 699-701` (`kh_place_compact_room`): для мебели `idx == 0` при `perpAx == 1` угол изменён с `0.0f` на `kKhPi`, для `idx == 1` по оси `Y` исправлен знак (`doorDir > 0 ? kKhPi : 0.0f`).
5. `src/game/floors/khrushi/khrushi_module.cpp:1446, 1491-1493, 1514`: убран перевёрнутый угол двусторонней таблички `SignLiftShaft`, жёсткие глубины `0.080f / 0.279f` заменены чтением `prop_def(...).sizeYMm * 0.001f`.

## 2. Чистка модулей этажей (К3)

По замечаниям разбора `markoaudit/plans/marko-wave-2026-12-19.md:109-115`:
1. Захардкоженные `switch (id)` с копиями `halfDepth` (`0.139 / 0.079 / 0.080 / 0.096 / 0.040 / 0.021`) в 8 модулях (`archive`, `bazaar`, `clinic_lab`, `conduit`, `hydroponics`, `infirmary`, `laundry`, `substation`) заменены на прямое чтение таблицы пропов `static_cast<float>(prop_def(id).sizeYMm) * 0.0005f` (слово `prop_def` уже входит в `tools/module_words.txt`).
2. Избыточный список `frontPosY` из 6 двусторонних табличек удалён из всех 18 модулей (`archive`, `bazaar`, `blame`, `boiler`, `cantina`, `clinic_lab`, `collector`, `conduit`, `cryo_vault`, `depot`, `hydroponics`, `infirmary`, `laundry`, `metro`, `reactor`, `slaughterhouse`, `substation`, `vent_tower`).
3. Недостижимая ветка `axis == 2` (`ax == 2` и `else pos.z += ...`) удалена из настенных функций размещения всех 19 модулей (вызовов настенных функций с гранью по `Z` в дереве 0).
4. Сокращение объёма: `-128` строк по 8 модулям группы A и `-80` строк по 10 модулям группы B (`-208` строк дублей).

## 3. Котельная: мост и герметичность барабана котла (К4)

Файл: `src/game/floors/boiler/boiler_gen.cpp`.
1. **Обломки под мостом (`stamp_spiral_ramp`, строки 545-554 до правки):** куча мусора `3x3` из `rubble` и `rust` на `z = 3` под решётчатым пролётом моста `brokenBridge` удалена. Провал заменён решёткой ранее в `a0494bc2`, теперь пространство под целым мостом свободно для прохода.
2. **Герметичность водного барабана (`stamp_cylinder_boiler`, строки 324-358):**
   - Проверка по субвокселям всех трёх котлов (`MAIN rBot=56`, `SAT_E rBot=38`, `SAT_N rBot=38`) выявила 20 сквозных дыр вниз на границе `z = 6 -> z = 5` (12 в главном котле и по 4 в спутниках): полость топок `in_firebox` вырезает воздух на `z = 3..5`, а вода наливалась начиная с `z = 6` прямо над вырезом топок.
   - Нижняя граница `waterBand` поднята с `z = 6` на `z = 7`: слой `z = 6` стал сплошным дном барабана над сводом топок. Итого по субвоксельной проверке: `MAIN 1140` клеток воды, `SAT_E 342`, `SAT_N 342` (всего `1824`), утечек вниз `0`, утечек сбоку `0`.
   - Смотровые стеклянные люки `z = 7..9` (`glassAxis`) выведены также в наружный частичный обод цилиндра (`rimMat = glassAxis ? mats().glass : mat`), поэтому стекло больше не перекрыто кирпичом снаружи и остаётся твёрдой стенкой с нулевой утечкой.

## 4. Точки воплощения первых 6 модулей

По замечанию `NEXT_SESSION.md:207` в 6 модулей добавлена проверка чистого воздуха `sub_material_at(world, cx, cy, cz, sx, sy, sz) == kCellAir` в атоме ступни (отсекает воду, кислоту, топливо, дым, огонь, метан и ядовитый газ по образцу `bazaar_gen.cpp` и `clinic_lab_gen.cpp`):
1. `src/game/floors/hub_zero/hub_zero_module.cpp`: `hz_mob_point` и `hz_pt_stands` (`#include "world/destruct.h"`).
2. `src/game/floors/khrushi/khrushi_module.cpp`: `kh_pt_stands` и цикл точек мобов на крышах в `khrushi_points` (`#include "world/destruct.h"`, удалён лишний комментарий у `kRoofMobPoints`).
3. `src/game/floors/padic/padic_gen.cpp`: `pd_pt_footing` (покрывает и жителей, и мобов).
4. `src/game/floors/cantina/cantina_gen.cpp`: `ca_foot` (покрывает и жителей, и мобов).
5. `src/game/floors/boiler/boiler_gen.cpp`: `bo_foot` (покрывает и жителей, и мобов).
6. `src/game/floors/vent_tower/vent_tower_module.cpp`: `vt_foot` (покрывает и жителей, и мобов; `#include "world/destruct.h"`).

## 5. Калибровка `data/props.csv` под закон скола вещества (К2, `bbf5aad4`)

В `src/world/destruct.cpp:685-695` и `src/game/combat.h:239-244` закон скола задан формулой `power = min(512, 32 + dmg * 4)` и порогом `power * 4 < hardness -> 0%`, иначе `P = min(1, power / hardness)`.
Порог кулака при `dmg = 3..5` (`power = 44..52`) равен `176..208`:
- `glass` (`hardness = 96`): кулак 46-54%, ПМ (`dmg = 22, power = 120`) 100%, звук разбития `GlassShatter`;
- `pipe_metal` (`hardness = 180`): слабый кулак (`dmg = 3`) 0%, сильный (`dmg = 5`) 29%, ПМ 67%, АК (`dmg = 30, power = 152`) 84%;
- `factory_wall` (`hardness = 256`): кулак (`dmg = 3..5`) 0%, ПМ 47%, АК 59%, лом (`dmg = 40, power = 192`) 75%;
- `door_steel` (`hardness = 384`): кулак и нож (`dmg = 12, power = 80`) 0%, ППШ (`dmg = 11, power = 76`) 0%, ПМ 31%, АК 40%, лом 50%, кувалда (`dmg = 76, power = 336`) 88%.

Правки в `data/props.csv` (шапка, порядок строк, `fill_mat` и `fill_kg` не менялись):
- Стеклянные светильники (`tin -> glass`): `flood_lamp`, `street_lamp` (теперь бьются пулей 100%, рукой ~50%, со звоном стекла).
- Тяжёлые стальные агрегаты и сейф (`tin/pipe_metal -> door_steel`): `lathe`, `steel_ball`, `boiler_unit`, `power_transformer`, `autoclave`, `military_locker_prop`, `ecm_rack` (0% кулаком и ножом).
- Стальные пропы среднего класса (`tin/rust/plastic -> factory_wall`): `terminal`, `electrical_shield`, `kitchen_stove`, `bed_cot`, `lift_panel`, `drinking_fountain`, `medicine_cabinet`, `mine_cart`, `hospital_gurney`, `cash_register` (0% кулаком).
- Стальные бочки, кнопка лифта и арматура (`tin/plastic/rust -> pipe_metal`): `fuel_barrel`, `water_barrel`, `lift_button`, `rebar`.
- Бумажные предметы (`wood/fabric -> wallpaper`): `dossier_folder`, `paper_doc`.
- Исправлена масса: `stone_idol` `200 -> 3500` г (габарит `146x149x174` мм, плотность бетона 2400 кг/м3).

Генератор `python tools/gen_prop_table.py` прогнан дважды; контрольные суммы SHA-256 совпали побайтно:
- `src/game/prop_table.h`: `de6b60b5a26b9fef825903470aef933ab8a4aec8b4cadbebfd0189249ed4fe26` (без изменений)
- `src/game/prop_table.cpp`: `1a3cbe592094d51a9e125619fd73bcff73368acc202e0ad8ee7d5264bc44499b`

## 6. Бамп `k*GenVersion` и структурные гейты

`k*GenVersion` увеличен на `+1` во всех 21 затронутых заголовках `src/game/floors/*/*.h`.

Результаты структурных проверок:
- `source_rules`: `PASS` (`files_scanned=512`, `GIGA_MODULE_WORDS used=50`, `GIGA_COMMENTS lines=1693/1694 tails=1634/1634` — на 1 ниже потолка)
- `core_lock`: `PASS` (`locked=17 ratchets=9 writers=0`)
- `wired`: `PASS` (`entry_points=52 deferred=0 stale_rows=0`)
- `csv_columns`: `PASS` (`covered=33/48 columns=304 live=241 gen=52 writeonly=3 dead=8`)
- `row_law`: `PASS` (`structs=41 contours=42`)
- `ladder`: `PASS` (`wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 writers=169/169`)
- `ladder_acyclic`: `PASS` (`rungs=15 edges=21`)
- `code_map.py --numbers`: `writers=169` (без роста)

## 7. Проверка в запущенной игре (после сборки L1)

- Запусти этаж 0 (`--floor 0`): настенные аптечки, щитки и таблички на западных стенах (`X-`) кварталов и проспектов повернуты лицом в комнату.
- Запусти этаж 6 (`--floor 6`): мебель у северных и южных стен (`Y+/Y-`) квартир и компактных комнат стоит спиной к стене и лицом внутрь комнаты.
- Запусти этаж 7 (`--floor 7`): под решётчатым мостом нет кучи обломков, в трёх котлах на `z = 7..18` стоит вода за видимыми стеклянными люками `z = 7..9` и не вытекает в топки.
- Ударь кулаком в плиту, электрощиток или станок: проп звенит металлом и не ломается. Выстрели из ПМ в прожектор, уличный фонарь или бутылку: стекло колется с первого попадания.
