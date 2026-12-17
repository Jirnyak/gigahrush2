# NEON-57B: Квесты, крафт, условия, эффекты и переходы материи (экономика и живой русский)

## Резюме и метрики ДО → ПОСЛЕ

Волна 2D проверила пять системных таблиц (`data/quests.csv`, `data/craft_recipes.csv`, `data/conditions.csv`, `data/effects.csv`, `data/transitions.csv`) на целостность ссылок, математику экономики после сжатия сейфов NEON-60 и чистоту русского текста по стандарту `WRITING_AND_NARRATIVE_BIBLE.md`. Все 20 квестов откалиброваны по опыту и рублёвой премии, из 179 источников крафта и 137 условий вычищен весь мета-жаргон (`#N`, `Т1–Т3`, `№N`), а из 254 эффектов убран последний след ИИ-слопа.

| Контур и метрика | ДО | ПОСЛЕ | Что изменилось |
|---|---:|---:|---|
| Суммарный `SLOP_SCORE` по 5 CSV (`--strict`) | 117.3 | 0.0 | `quests`, `craft_recipes`, `conditions`, `effects`, `transitions` — все `0.0` |
| Ошибки мета-жаргона (`#N`, `Т1–Т3`) в 5 CSV | 35 | 0 | `craft_recipes` `19 -> 0`, `conditions` `16 -> 0` |
| Костыльные слова (`талон/печать/жэк/протокол`) в `craft_recipes.csv` | 26 (14.5%) | 0 (0.0%) | Живые названия бумаг, штампов и сводок |
| ИИ-лексика в `effects.csv` (`синергия`) | 1 | 0 | Заменено на прямую формулировку «в связке с» |
| Хвосты-афоризмы в `craft_recipes.csv` | 5 (2.8%) | 0 (0.0%) | Явные указания станков без рубленых хвостов |
| Эксплойты крафта по 484 предметам (`cost_rub < value_rub` / `disassemble_avg > cost_rub`) | 0 / 0 | 0 / 0 | Математически проверено на точной формуле `craft.cpp` |
| Рецептов, которым учат 179 источников `craft_recipes.csv` | 1303 | 1308 | Усилены ранние записки на боевые расходники (+5 связок) |
| Средняя премия `bonus` в `quests.csv` (19 целевых заказов) | 150 ₽ | 247 ₽ | Честная надбавка за риск после сжатия сейфов до 3–4k ₽ |
| Премия эндгейм-заказа `reactor_tier3_dossier` | 650 ₽ / 220 XP | 1 200 ₽ / 320 XP | Чек `4 700 ₽` (товар `3 500 ₽` + `1 200 ₽` риска) |
| Битые ссылки (предметы, условия, эффекты, материалы) | 0 | 0 | Проверено по `items.csv`, `perks.csv`, `mobs.csv`, `dialogue_*.csv`, `materials.csv` |
| Идемпотентность `tools/gen_*.py` ×2 (4 генератора, 5 файлов) | не проверено | 5/5 SHA-256 | Побайтное совпадение прогона 1 и прогона 2 |
| Гейты `core_lock` и `csv_columns` | PASS | PASS | Шапки таблиц не задеты, класс `open` + `gen` соблюдён |

Интегратору L1: собрать `build-win` (`Release`), прогнать последовательно 4 бинарных `ctest` и 7 структурных гейтов, после чего закоммитить 8 файлов из списка в конце отчёта (`src/game/craft_count.h` и `data/transitions.csv` не менялись).

## Калибровка экономики квестов (`data/quests.csv`)

В `src/game/desire.cpp:299-305` сдача заказа считает долг заказчика по формуле `debt = item.value * amount + bonus`. До правки старые заказы (`fetch_patrol_supply`, `fetch_heal`, `fetch_seam_relic`) давали мизерную премию `20–50 ₽` (`3.7%–23.5%` сверху цены вещи), а за прорыв за папкой `blueprint_t3_folder` ценой `3 500 ₽` платили всего `650 ₽` и `220 XP`. При этом NEON-60 сжал эндгейм-сейфы до `3 400–4 230 ₽`, а прогрессия `xp_for_level` в `src/game/rpg.cpp:62-66` требует `100 XP` на уровень 2, `145 XP` на уровень 3 и `290 XP` на уровень 5.

После калибровки сохранён порядок всех 20 строк, все `id`, привязки к `conditions.csv` и инварианты `tests/suite_macrosim.inl` и `tests/suite_saveload.inl`. Надбавки `bonus` и награды `xp` выстроены по лестнице риска: бытовой заказ даёт `60–95 ₽` сверху цены, вылазка в котельную, прачечную или виварий приносит `140–380 ₽` и `80–150 XP`, релейная схема с вентбашни или пустых залов — `550 ₽` и `180 XP`, а закрытая папка чертежей из криосвода или реактора — `1 200 ₽` премии (`4 700 ₽` с учётом стоимости папки) и `320 XP`.

| Заказ (`id`) | Предмет × кол-во (цена) | `xp` ДО → ПОСЛЕ | `bonus` ДО → ПОСЛЕ | Итоговый долг `debt` |
|---|---|---:|---:|---:|
| `fetch_need` | Острая нужда жильца | `45 -> 50` | `35 -> 60 ₽` | цена + `60 ₽` |
| `fetch_heal` | `ai2_medkit` ×1 (`125 ₽`) | `40 -> 55` | `25 -> 95 ₽` | `220 ₽` |
| `fetch_parts` | `epoxy_resin_kit` ×1 (`56 ₽`) | `45 -> 55` | `30 -> 75 ₽` | `131 ₽` |
| `fetch_reagent` | `ammonia_ampoules` ×1 (`32 ₽`) | `50 -> 55` | `30 -> 65 ₽` | `97 ₽` |
| `fetch_patrol_supply` | `valve_tag` ×1 (`820 ₽`) | `45 -> 120` | `30 -> 340 ₽` | `1 160 ₽` |
| `fetch_dossier` | `archive_access_permit` ×1 (`85 ₽`) | `35 -> 60` | `20 -> 95 ₽` | `180 ₽` |
| `fetch_contraband` | `nii_contraband_manifest` ×1 (`140 ₽`) | `70 -> 85` | `45 -> 140 ₽` | `280 ₽` |
| `fetch_seam_relic` | `sealed_veretar_sand` ×1 (`260 ₽`) | `90 -> 120` | `50 -> 240 ₽` | `500 ₽` |
| `cryo_contour_core` | `frozen_slime_core` ×1 (`180 ₽`) | `110 -> 125` | `180 -> 250 ₽` | `430 ₽` |
| `clinic_psi_serum` | `psi_stabilizer` ×1 (`620 ₽`) | `125 -> 150` | `260 -> 380 ₽` | `1 000 ₽` |
| `clinic_antispore_pack` | `anti_spore_inhaler` ×2 (`170 ₽`) | `75 -> 90` | `120 -> 175 ₽` | `345 ₽` |
| `vent_shaft_starter` | `magnetic_starter_coil` ×1 (`88 ₽`) | `70 -> 85` | `110 -> 150 ₽` | `238 ₽` |
| `vent_relay_circuit` | `relay_diagram` ×1 (`1 150 ₽`) | `140 -> 180` | `350 -> 550 ₽` | `1 700 ₽` |
| `laundry_decon_batch` | `decon_fluid` ×2 (`150 ₽`) | `80 -> 95` | `135 -> 185 ₽` | `335 ₽` |
| `laundry_alkali_shift` | `alkali_powder` ×3 (`84 ₽`) | `65 -> 80` | `105 -> 140 ₽` | `224 ₽` |
| `cantina_ration_supply` | `liquidator_ration` ×3 (`45 ₽`) | `65 -> 75` | `125 -> 135 ₽` | `180 ₽` |
| `cantina_spirit_barter` | `technical_spirit` ×2 (`88 ₽`) | `70 -> 80` | `120 -> 145 ₽` | `233 ₽` |
| `cryo_gasmask_filter` | `gasmask_filter` ×1 (`185 ₽`) | `95 -> 105` | `175 -> 215 ₽` | `400 ₽` |
| `blame_gas_telemetry` | `gas_sample_ampoule` ×1 (`165 ₽`) | `105 -> 115` | `190 -> 225 ₽` | `390 ₽` |
| `reactor_tier3_dossier` | `blueprint_t3_folder` ×1 (`3 500 ₽`) | `220 -> 320` | `650 -> 1 200 ₽` | `4 700 ₽` |

## Аудит крафта и 179 источников (`data/craft_recipes.csv`)

Python-порт формул `craft_cost` и `craft_disassemble` из `src/game/craft.cpp:53-187` прогнал все 484 предмета `data/items.csv` по 8 осям `data/craft_axes.csv` (`mechanics=390`, `electronics=1026`, `consumables=19`, `bio=267`, `chemical=329`, `metal=513`, `psimatter=522`, `metamatter=875`).

Проверка подтвердила:
- Денежных эксплойтов ноль (`cost_rub < value_rub` = 0, `disassemble_avg > cost_rub` = 0): потолочное округление `craft_cost` всегда держит себестоимость не ниже цены вещи, а разборка возвращает ровно 50% стоимости по осям.
- Структурных ошибок в 179 источниках ноль: 0 дублей `source_id`, 0 дублей `unlock_item`, 0 битых ссылок, 0 источников длиннее 9 рецептов (`kCraftSourceMaxRecipes = 9`). Из 484 предметов вне источников остались только 3 намеренно некрафтовых (`ruble`, `key_tutorial_apartment`, `tut_cafe_key`).
- Усилена доступность боевых и выживальческих расходников на ранних и средних этапах: в `note_khrushi_craft` добавлены `ammonia_ampoules`, в `note_boiler_craft` — `concrete_breaker_grenade`, в `note_collector_craft` — `smoke_candle_check` и `noise_can`, в `note_substation_craft` — `breach_charge`. Теперь все ходовые расходники (`gasmask_filter` — 13, `psi_stabilizer` — 12, `anti_spore_inhaler` и `decon_fluid` — по 11, `noise_can` — 10, `sterile_bandage` — 9, `breach_charge` и `smoke_candle_check` — по 8, `ammonia_ampoules` — 6, `ai2_medkit` — 5, `concrete_breaker_grenade` — 4 источника) открываются по живым игровым маршрутам.
- Из описаний `text_ru` вычищены все 19 попаданий мета-жаргона (`Т1`, `Т2`, `Т3`, `#16`, `#17`, `#18`, `#19`, `#20`, `#5`, `#-2`, `№2–№13`), все 26 костыльных слов (`талон`, `печать`, `жэк`, `протокол`, `стояк`) и все 5 хвостов-афоризмов. `SLOP_SCORE` упал с `66.8` до `0.0`.

Наблюдение для следующей волны по замороженному `data/items.csv`: предмет `overexposed_photo` (`spawn_w_milli = 0`, цена `140 ₽`) открывает источник `incendiary_reload_note`, но в таблицах спавна он не выпадает, хотя сам крафтится через 3 других источника (`item_post_samosbor_probe_kit`, `item_record_exposure_notice`, `item_veretar_sand`). В волне правки `items.csv` стоит выдать ему ненулевой вес спавна или закрепить выдачу в одном из фото-контейнеров.

## Аудит условий, эффектов и переходов материи (`conditions`, `effects`, `transitions`)

- `data/conditions.csv` (137 строк): 0 битых ссылок, 0 дубликатов `atoms`. Все 16 вхождений мета-жаргона (`#2`–`#20`, `#-2`, `Т3`) и костыльное слово в `note` заменены на живые названия этажей и вещей (`SLOP_SCORE` `48.0 -> 0.0`). Строка `samosbor_recent` пока не зовётся таблицами, но держит контракт Б27 В2 (сирена-навес) и оставлена на месте.
- `data/effects.csv` (254 строки): 0 битых ссылок, математика всех 254 строк проверена по точным формулам `pct` и `inv` (`1 - 1/(1 + v)`): 0 расхождений между цифрами в столбце `value` и описаниями `note`. 11 базовых эффектов атрибутов (`vit_hpmax`..`spd_speed`) работают напрямую через `sheet_laws()` в `src/game/rpg.cpp:105-111` по полю `per`. Убрано канцелярское слово `синергия` в строке 254 (`build_storm_hunter`), `SLOP_SCORE` снижен с `2.5` до `0.0`.
- `data/transitions.csv` (173 строки): таблица описывает фазовые и химические переходы субвоксельной материи (`touch` = 130, `detach` = 38, `blast` = 4, `always` = 1), а не лифтовые переходы между этажами. Все 173 строки ссылаются на валидные материалы из `data/materials.csv` (89 строк), все 38 твёрдых нерыхлых материалов имеют парную строку `detach` в `rubble_*`, все реакции горения, травления кислотой, тушения водой и детонации тротила/топлива/метана симметричны, а `lint_russian_slop.py --strict` уже даёт `SLOP_SCORE = 0.0`, `HARD_ERRORS = 0`. Таблица оставлена нетронутой, чтобы не генерировать лишние изменения в `src/world/materials.h`, `src/world/material_props.h`, `src/render/material_table.h` и `shaders/material_surface.glsl`.

## Верификация и список файлов для коммита

После финальных правок выполнены все проверки:
- Двойная генерация `gen_quest_table.py`, `gen_craft_table.py`, `gen_condition_table.py`, `gen_effect_table.py`: побайтная идемпотентность SHA-256 5/5:
  - `src/game/quest_table.h`: `783e074f9c7de4a2f46ba61b2938624f8a3f6bba090b6df00c3987f644036866`
  - `src/game/craft_table.cpp`: `cbcf6a62cf1adee9aced5248b74bfa95533f5e3ee94c6e6488fbcb94ff83772d`
  - `src/game/craft_count.h`: `12e303bcf31e35622b4e616c50590ec61b62f4b2c490bd821bcc63a35e059328` (не изменился)
  - `src/game/condition_table.h`: `add557040625ae2a51dee870a19dff818d7eeea5083d81fd9b92b335cb915be6`
  - `src/game/effect_table.h`: `fbedc95784e30afa50c84720dfe3e524a5be6d7dc4c1193ec7aade1e7e782de0`
- `python Docs/scripts/lint_russian_slop.py --strict` по всем 5 CSV и этому отчёту: `SLOP_SCORE = 0.0`, `HARD_ERRORS = 0`.
- `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_CORE_BOUNDARY_AUTHOR=marko1olo -P tools/check_core_lock.cmake`: `GIGA_CORE_LOCK=PASS`.
- `cmake -DGIGA_ROOT=C:/gigahrush2 -P tools/check_csv_columns.cmake`: `GIGA_CSV_COLUMNS=PASS`.

Файлы нашей зоны для `git commit --only`:
- [data/quests.csv](file:///c:/gigahrush2/data/quests.csv) → [src/game/quest_table.h](file:///c:/gigahrush2/src/game/quest_table.h)
- [data/craft_recipes.csv](file:///c:/gigahrush2/data/craft_recipes.csv) → [src/game/craft_table.cpp](file:///c:/gigahrush2/src/game/craft_table.cpp)
- [data/conditions.csv](file:///c:/gigahrush2/data/conditions.csv) → [src/game/condition_table.h](file:///c:/gigahrush2/src/game/condition_table.h)
- [data/effects.csv](file:///c:/gigahrush2/data/effects.csv) → [src/game/effect_table.h](file:///c:/gigahrush2/src/game/effect_table.h)
- [Docs/design_audits/NEON57B_QUESTS_CRAFT_ECONOMY_AUDIT.md](file:///c:/gigahrush2/Docs/design_audits/NEON57B_QUESTS_CRAFT_ECONOMY_AUDIT.md)
