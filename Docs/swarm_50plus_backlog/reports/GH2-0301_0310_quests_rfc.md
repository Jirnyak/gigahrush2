# RFC: data/quests.csv — слот data/quests.csv, GH2-0301..GH2-0310

База: `origin/main` `b28087b`, ветка `swarm/data-quests-csv`. Дата: 2026-12-16.

## Итог по тикетам

- **GH2-0301 — DONE** (чеклист ниже, сдан в L1 этим файлом).
- **GH2-0302..0310 — BLOCKED(core)**: любая новая строка `data/quests.csv` роняет
  генератор и не имеет читателя. Ядро не правил — стена `core_lock`. RFC ниже.

## Почему блокировано — точные места

1. `tools/gen_quest_table.py:31` — `SOURCES = {"need": "kQuestFromNeed"}`: любой
   другой `source` — отказ на `gen_quest_table.py:66-67` («a row nobody fills is
   born by nobody»).
2. `tools/gen_quest_table.py:68-70` — вторая строка с `source=need` тоже отказ:
   «a selector column with its reader comes first».
3. Читатель один и пришит к единственной строке: `src/game/desire.cpp:216`
   (`row.quest = kQuestFromNeed`), награды читаются из `kQuestTable`
   (`src/game/desire.cpp:222,229,258`), сдача судит `success` через
   `cond_eval` (`src/game/desire.cpp:101`).
4. Гейт столбцов пинит состав колонок за кодом:
   `tools/check_csv_columns.cmake:281-286` (`quests.csv:id:LIVE:kQuestIds`,
   `source:LIVE:kQuestFromNeed`).

Итог: 9 тикетов §1 шарда 02 не выражаются текущим словарём `quests.csv`.
Слово не хватает — вопрос владельцу, не обход (закон ядра §5).

## GH2-0301 — чеклист валидных ключей на HEAD

Схема: `id,source,success,xp,bonus,note` (шапка заперта, не менять).
Судья — `cond_rows.check(..., HAND_OVER)`: роли ⊆ {Self}, читатель даёт `@item`
и `@n`. Строк на HEAD — 1 (`fetch_need`, success `has_wanted`, xp 45, bonus 35).

- **source**: валиден ровно один — `need`; одна строка на source (выборка
  `data/quests.csv`, генератор `gen_quest_table.py:65-71`).
- **success** — валидны 99 из 109 id `data/conditions.csv`, в том числе:
  `has_wanted`, `own_item`, `has_dice`, `has_ai2_medkit`, `has_ammonia`,
  `has_epoxy_kit`, `has_radio`, `has_fog_detector`, `has_samosbor_schedule`,
  `has_rail_pass`, `has_rail_switch`, `has_spore_print`, `has_substrate`,
  `has_starter_coil`, `has_veretar_sand`, `has_manometer`, `has_circuit_board`,
  `has_pump_impeller`, `has_archive_permit`, `has_valve_tag`, `has_diver_tag`,
  `has_note_*` (9 шт.), `wearing_*` (6), `holding_*` (7), `in_*` (13), `deed_*`
  (5), `perk_*` (5), `veteran_lv5/lv10`, `samosbor_active/warning/aftermath`,
  `attr`-пороги (`agile_*`, `strong_*`, `smart_*`, `enduring_*`, `vital_*`,
  `willful_*`, `cha_2`, `int_wil_3`, `end_vit_3`, `str_*_2/3/4`, `agi_int_*`,
  `no_gasmask`, `no_chem_gear`, `in_hermetic`, `in_hermetic_samosbor`,
  `in_nest_room`, `in_work_room`, `in_workshop`, `in_medbay`, `in_kitchen`,
  `in_storage`). Невалидны 10: `partner_has_dice`, `partner_broke`,
  `partner_citizen`, `partner_liquidator`, `partner_cultist`,
  `partner_scientist`, `partner_wild`, `partner_friendly`, `partner_trusted`,
  `partner_hostile` — просят роль `partner`, у сдачи такого тела нет.
- **xp / bonus**: целые 0..65535 (u16; `gen_quest_table.py:74-88`). Смысл:
  `xp` — цена деяния `fulfil`; `bonus` — надбавка к долгу заказчика сверх
  стоимости принесённого (`value_rub × @n`, `desire.cpp:256-258`).

## RFC ядру (для GH2-0302..0310) — что расширить

Форма уже подсказана генератором (`gen_quest_table.py:69`): селекторная колонка
со своим читателем. Минимальный срез:

1. `tools/gen_quest_table.py:31` — расширить `SOURCES` (или ввести селекторную
   колонку), снять запрет второй строки на source.
2. `src/game/desire.cpp` — читатель, выбирающий строку квеста по типу нужды
   (`desire_need` уже различает heal/food/dryGun/broken — `desire.cpp:92-130`,
   `NeedAsk.need`), вместо литеры `kQuestFromNeed` на `desire.cpp:216`.
3. Гейт: `tools/check_csv_columns.cmake:282` — пин `source:LIVE:kQuestFromNeed`
   пересматривается тем же шагом.

### Готовые строки (после расширения ядра — упасть в хвост CSV)

id: snake_case, уникальны (проверено `gen_quest_table.py:57-63` — дублей нет);
конфликтов `fetch_*` с `dialogue_nodes/answers/entries` нет (grep 0/0/0).
success у всех доставочных — `has_wanted` (цель называет нужда заказчика,
@item/@n); `xp`/`bonus` — по ярусам: рядовая доставка 30/20, дефицит/опасность
×1.5, артефакт/контрабанда ×2.

| id | source | success | xp | bonus |
|---|---|---|---|---|
| fetch_heal | need | has_wanted | 40 | 25 |
| fetch_water_emergency | need | has_wanted | 60 | 40 |
| fetch_parts | need | has_wanted | 45 | 30 |
| fetch_reagent | need | has_wanted | 50 | 30 |
| fetch_patrol_supply | need | has_wanted | 45 | 30 |
| fetch_dossier | need | has_wanted | 35 | 20 |
| fetch_rations | need | has_wanted | 30 | 20 |
| fetch_seam_relic | need | has_wanted | 90 | 50 |
| fetch_contraband | need | has_wanted | 70 | 45 |

Прим.: все строки пока `source=need` — при одном читателе селектор обязателен
(см. отказ `gen_quest_table.py:68-70`); раскладку по типам нужды ведёт читатель,
таблица — носитель правил.

## Верификация на чистом дереве (без правок)

- `python3 tools/gen_quest_table.py` ×2 — sha256 `5fce011a…a7680` совпал.
- `check_core_lock` PASS (files=1399, locked=17).
- `check_source_rules` PASS (files_scanned=539).
- `check_csv_columns` PASS (covered=26/38, columns=254, live=203).
- `check_ladder` PASS (up=0, cycle=6 — фоновые числа HEAD).
- Windows-специфика (MSVC /W4, `--shot` на GPU) — BLOCKED(hw), проверит
  интегратор.
