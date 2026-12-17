# NEON-57D: Интерфейс пяти мини-игр и полевая сборка из подручного хлама

## Резюме и главные изменения ДО → ПОСЛЕ

Волна 5 закрыла расхождения между пятью модулями мини-игр и их окнами в `src/app/app_ui_dispatch.cpp`, а также расширила набор полевых рецептов выживания в `data/craft_recipes.csv` для загнанного игрока на любом этаже. Теперь все пять досок читают параметры напрямую из `program_table.h`, блокируют холостые кнопки при упоре в границы и не позволяют случайно проиграть партию одним неверным нажатием `Enter`. Оба изменённых `.cpp` прошли проверку MSVC `cl.exe /Zs /W4 /WX`, двойная генерация `gen_craft_table.py` дала 2/2 совпадений SHA-256, гейты `core_lock` и `csv_columns` зелёные, а `lint_russian_slop.py --strict` показал `SLOP_SCORE = 0.0` и `HARD_ERRORS = 0`.

| Контур и метрика | ДО | ПОСЛЕ | Что почувствует игрок |
|---|---:|---:|---|
| Визуальная доска для `dice` / `dice_31` (`draw_dice_board`) | отсутствовала | добавлена | Видно цель `21/31`, запас до перебора, броски, ставку и статус соперника |
| Подсветка битов `0` с ошибкой в `draw_tape_bits` | серые (сливались с нормой) | красная рамка и цифра | Каждый неверный бит (`0` и `1`) сразу бьёт в глаза |
| Кнопки `ВВОД` / `ЗАХВАТ` до готовности (`tape` / `tuner`) | кликабельны -> мгновенный проигрыш | отключены до совпадения, зелёные при готовности | Нельзя случайно слить ставку нажатием `Enter` раньше срока |
| Превью креста в `draw_relay_board` (`3×3` и `4×4`) | только одна клетка | клетка + 4 соседа по кресту | Правило переключения читается за секунду без справки |
| Холостые кнопки на границах (`tuner`, `valve`, `dice`) | кликались впустую (`kProgramNoSaid`) | отключены через `BeginDisabled` | Ноль мёртвых кнопок на пределе шкалы или равных трубах |
| Показ шага, порога и нормы (`tuner` / `valve`) | эвристика `range > 16`, голые `+/-` | прямое чтение `program_table.h` | Видно точный порог `96%/99%`, норму `45..55`/`48..52`, шаг `±6`/`±3` и перепуск `1/3`/`1/2` |
| Строка исхода партии (`draw_program_verdict`) | «ПРОВАЛ. ВЫПЛАТА: X» / «ПРЕРВАН» на ничьей | «ПОБЕДА: +X ₽», «ПРОИГРЫШ: -X ₽», «НИЧЬЯ» | Понятно с первого взгляда, кто забрал ставку и почему |
| Статус очереди и чистый выход (`draw_program_status_row`) | не отображались на доске | «ВАШ ХОД» / «ХОД СОПЕРНИКА» + «СДАТЬСЯ» | Быстрый выход из партии без потери темпа |
| Стартовые рецепты `default_survival_basics` | 8 слотов | 9 слотов (+`filter_layer`) | Вкладыш фильтра доступен с первой минуты без нарушения пинов `suite_craft.inl` |
| Источники полевой сборки из хлама (`craft_recipes.csv`) | 179 (1308 рецептов) | 185 (1357 рецептов, +6 источников) | Из тряпок, осколков, зажигалки, бутылок, резины и желемыша открываются рецепты выживания |
| Эксплойты цены и разборки по 484 предметам | 0 | 0 | Проверено точной формулой `craft.cpp` (`cost_rub >= value_rub`, `dis <= cost`) |

Интегратору L1: собрать `build-win` (`Release`), прогнать последовательно 4 бинарных `ctest` (`suite_session.inl` и `suite_craft.inl`) и 7 структурных гейтов, после чего закоммитить 5 файлов из списка в конце отчёта.

## Аудит пяти досок мини-игр (`src/app/app_ui_dispatch.cpp`)

Проверка `src/app/app_ui_dispatch.cpp` показала, что логика программ в `src/game/programs/*.cpp` и их отображение на экране разошлись в шести местах:

1. `draw_dice_board` (модуль `0u`, `dice` и `dice_31`): визуальной доски не было вовсе, а `#include "game/programs/dice.h"` отсутствовал. Добавлено окно, читающее `kProgramDiceRows` напрямую (`target`, `dice`, `faces`, `guard`). Показывает очки игрока и соперника, запас до перебора, последний бросок `A + B`, статус соперника («вскрылся» или «в игре») и две кнопки `БРОСИТЬ` (`Space`/`R`) и `ВСКРЫТЬ` (`Enter`/`H`). Кнопка `ВСКРЫТЬ` отключена до первого броска (`myRolls == 0`), что совпадает с проверкой `d.rolls[seat] == 0` в `dice_move`.
2. `draw_tape_board` (модуль `1u`, `ЕС-1045`):
   - `draw_tape_bits` раньше рисовал биты через `ImGui::Button`, создавая ложные кнопки, и красил несовпадающий ноль (`!bit && !same`) серым цветом, как норму. Ячейки переведены на `ImDrawList` + `ImGui::Dummy`, а любой ошибочный бит (`0` или `1`) выделен красной рамкой и цифрой.
   - Кнопки сдвига и инверсии отключаются после полного совпадения `cur == target`, чтобы игрок не сбил готовое решение, а кнопка `ВВОД` отключена до `cur == target` и загорается зелёным (`ВВОД · ОК`), убирая случайный проигрыш по `Enter`/`Space`.
3. `draw_relay_board` (модуль `2u`, `ЩИТОК 6 кВ`):
   - Добавлена блокировка сетки при `!myTurn || moves <= 0`, защита от деления на ноль `safeSide`, точный счётчик `ЗАМКНУТО: X/N` и синхронизация курсора `sel` с наведением мыши.
   - Подсвечивается не только выбранная клетка, но и её четыре соседа по кресту `game::relay_cross(sel, safeSide)`, поэтому правило креста считывается мгновенно.
4. `draw_tuner_board` (модуль `3u`, `КВ-ПЕЛЕНГАТОР`):
   - Эвристика `range > 16 ? 99 : 96` заменена прямым чтением `row.lock_pct` из `kProgramSignalTunerRows`, а на осциллограф добавлена линия порога захвата.
   - Кнопка `-` отключается при `freq[ch] <= 0`, кнопки `+` и `+%d` отключаются при `freq[ch] >= range - 1` (ноль пустых кликов с `kProgramNoSaid`), а `ЗАХВАТ` открывается и загорается зелёным при `snr >= lockPct`.
5. `draw_valve_board` (модуль `4u`, `КОНТУР ДАВЛЕНИЯ`):
   - Прямое чтение `row.pump_step` и `row.link_share` из `kProgramValveBalanceRows`: на кнопках сразу видны реальные шаги (`+6`/`-6` и `+3`/`-3`), в заголовке выведена норма `lo..hi` и счётчик `inNormCount/4`.
   - Кнопка `+` отключается на `100`, кнопка `-` на `0`, а `=` при `diff / linkShare == 0` (когда перепуск ничего не меняет), с подсказкой пары при наведении (`Перепуск М-i <-> М-j`).
6. Общие `draw_program_verdict` и `draw_program_status_row`: убрана сбивающая строка «ПРОВАЛ. ВЫПЛАТА: X» (заменена на «ПРОИГРЫШ: -X ₽», «СДАЧА: -X ₽», «ВРЕМЯ ВЫШЛО: -X ₽»), добавлен честный вердикт «НИЧЬЯ · СТАВКА ПРИ СВОИХ» при `winner == kNoSeat && reason == Normal`, а во время партии показана очередь хода и кнопка «СДАТЬСЯ».

## Полевая сборка выживания (`data/craft_recipes.csv`)

В `data/items.csv` (заморожен вне зоны задачи) 24 предмета имеют пустой `craft_station` и собираются голыми руками на любом этаже без верстака (`bread`, `water`, `wet_rag_bundle`, `boiler_water`, `filtered_water`, `tea`, `kompot`, `soup_cube`, `kasha`, `pearl_barley`, `grey_briquette`, `army_rusk_pack`, `zhelemish_raw` и другие). До правки загнанный игрок без доступа к редким документам знал руками только `bread`, `water` и `wet_rag_bundle`.

Проведены две точные правки с соблюдением всех пяти пинов `only_item` и `consuming_source()` в `tests/suite_craft.inl`:
- В свободный 9-й слот `default_survival_basics` добавлен `filter_layer` (`MISC`, цена `16 ₽`, себестоимость `19 ₽`, не пересекается с `item_blueprint_t1_folder` и не ломает уникальность `Weapon`/`Medicine`/`Ammo`/`Tool`/`Drink`).
- Добавлены 6 источников из повсеместного мусора (`spawn_w_milli = 1000..1500`), ранее не занятых как `unlock_item`:
  - `field_rag_improvisation` (`wet_rag_bundle`, `consume=0`): `tourniquet`, `sterile_bandage`, `filtered_water`, `boiler_water`, `used_gasmask_filter`, `gasmask_filter`, `noise_can`, `smoke_candle_check`.
  - `field_scrap_shiv_notes` (`glass_shard`, `consume=1`): `sharpened_file`, `rebar`, `brass_knuckles`, `rubber_club`, `crowbar`, `noise_can`, `bottle_empty`, `lighter`.
  - `field_lighter_survival` (`lighter`, `consume=0`): `boiler_water`, `filtered_water`, `smoke_candle_check`, `flashlight`, `istotit_candle`, `tea`, `kompot`, `soup_cube`.
  - `field_bottle_cache` (`bottle_empty`, `consume=1`): `filtered_water`, `boiler_water`, `noise_can`, `alcohol_bottle`, `acid_bottle`, `smoke_candle_check`, `napalm_mix`, `tea`.
  - `field_rubber_lockpick_rig` (`rubber_strip`, `consume=1`): `rubber_door_wedge`, `key`, `borrowed_kitchen_key`, `duct_tape`, `hermetic_tape`, `ozk_patch`, `tourniquet`, `filter_layer`.
  - `field_forage_cooking` (`zhelemish_raw`, `consume=0`): `zhelemish_dried`, `zhelemish_boiled`, `boiler_water`, `soup_cube`, `kasha`, `pearl_barley`, `grey_briquette`, `army_rusk_pack`.

Архитектурная заметка на будущую волну по `data/items.csv`: сейчас `tourniquet`, `bandage`, `filter_layer`, `sharpened_file` и `rubber_door_wedge` привязаны к `lab_bench`/`workbench`/`lathe`. Когда `data/items.csv` откроется из заморозки, стоит обнулить `craft_station` у `bandage`, `filter_layer`, `rubber_door_wedge` и `sharpened_file`, чтобы эти экстренные предметы можно было скрутить руками прямо в коридоре без станка.

## Верификация и список файлов для коммита

После финальных правок выполнены все проверки:
- Двойная генерация `tools/gen_craft_table.py` ×2 (идемпотентность SHA-256 2/2):
  - `src/game/craft_table.cpp`: `07e5f16d78d66e95e368735de43f61d511401947614bc9f5246a5796d45ea39c`
  - `src/game/craft_count.h`: `13ff3c762f193bfcbb51183fa10a158ed1ae0dbe875f564b41f3ee5e8e3ca124`
- Проверка инвариантов `tests/suite_craft.inl`: все 5 `only_item` уникальны (`knife`, `bandage`, `ammo_9mm`, `chalk`, `water`), пересечение `default_survival_basics` с `item_blueprint_t1_folder` равно нулю, число эксплойтов цены и разборки равно `0/484`.
- MSVC `cl.exe /Zs /W4 /WX` с флагами `compile_commands.json`: `src/app/app_ui_dispatch.cpp` (с `/wd4244` для стороннего заголовка `npc_pool.h:92`) — `PASS`, `src/game/craft_table.cpp` — `PASS`.
- `python Docs/scripts/lint_russian_slop.py --strict data/craft_recipes.csv Docs/design_audits/NEON57D_MINIGAME_UI_AND_FIELD_CRAFT_AUDIT.md`: `SLOP_SCORE = 0.0`, `HARD_ERRORS = 0`.
- `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_CORE_BOUNDARY_AUTHOR=marko1olo -P tools/check_core_lock.cmake`: `GIGA_CORE_LOCK=PASS`.
- `cmake -DGIGA_ROOT=C:/gigahrush2 -P tools/check_csv_columns.cmake`: `GIGA_CSV_COLUMNS=PASS`.

Файлы нашей зоны для `git commit --only` (5 файлов):
- [src/app/app_ui_dispatch.cpp](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp)
- [data/craft_recipes.csv](file:///c:/gigahrush2/data/craft_recipes.csv)
- [src/game/craft_table.cpp](file:///c:/gigahrush2/src/game/craft_table.cpp)
- [src/game/craft_count.h](file:///c:/gigahrush2/src/game/craft_count.h)
- [Docs/design_audits/NEON57D_MINIGAME_UI_AND_FIELD_CRAFT_AUDIT.md](file:///c:/gigahrush2/Docs/design_audits/NEON57D_MINIGAME_UI_AND_FIELD_CRAFT_AUDIT.md)
