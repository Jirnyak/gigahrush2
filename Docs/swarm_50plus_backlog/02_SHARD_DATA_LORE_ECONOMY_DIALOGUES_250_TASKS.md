> **ЗАКОН ЯДРА:** [`Docs/00_CORE_LAW_READ_FIRST.md`](../00_CORE_LAW_READ_FIRST.md) · **ПРАВИЛА РОЯ:** [`00_SWARM_50PLUS_ONBOARDING_AND_LOCK_RULES.md`](00_SWARM_50PLUS_ONBOARDING_AND_LOCK_RULES.md)

# ШАРД 02: ТАБЛИЦЫ `data/*.csv`, ЛОР `assets/lore/*.tsv`, ЭКОНОМИКА И ДИАЛОГИ — 250 АТОМАРНЫХ ЗАДАЧ (`GH2-0301 .. GH2-0550`)

> **Класс:** `open` (`data/*.csv`, `assets/lore/*.tsv`).
> **Правило Zero-Conflict:** 1 файл CSV/TSV = максимум 1 активный слот (либо патчи в `%TEMP%\gh2_patch_<ID>.csv` со слиянием L1).
> **Критичные инварианты и факты `HEAD e9a245e6` (`Audit 22`):**
> 1. **ЗАПЕРТЫЕ ШАПКИ (`tools/core_lock.txt`):** НИКОГДА не менять 1-ю строку `#header` в `conditions.csv`, `containers.csv`, `craft_axes.csv`, `craft_recipes.csv`, `dialogue_answers.csv`, `dialogue_entries.csv`, `lights.csv`, `loot_profiles.csv`, `quests.csv`, `speech_lines.csv`, `transitions.csv`.
> 2. **ЖЁСТКИЕ ПОТОЛКИ:** `effects.csv` = **`254/254`** (**0 свободных слотов**, новые строки НЕ добавлять — только аудит/перековка неиспользуемых вне C++ дублей на месте!); `perks.csv` = **`253/254`** (только перековка слабых на месте!); `dialogue_answers.csv` — `<= 16` опций на ЛЮБОЙ узел (`ask_block=16/16`, `ask_floors=16/16` ЗАБИТЫ!); `dialogue_nodes.csv` `ru <= 240 B UTF-8`; `speech_lines.csv` `text_ru <= 140 B UTF-8`, без «я сейчас на этаже X» и без цифр урона.
> 3. **ЗОЛОТЫЕ ПИНЫ ТЕСТОВ:** `tests/suite_craft.inl:265` (ровно 1 `DRINK` в `default_known` с `nz == 1` — `water`, НЕ трогать!); `tests/suite_rpg.inl:96-112` (НЕ менять `xp` у `PAUPSINA`, `PANELNIK`, `BETONNIK`, `TVAR`, `JIRNYAK`!).
> 4. **АКТИВНАЯ ЗАМОРОЗКА `П3 → П4а`:** ВСЕ задачи по `data/items.csv` и `weapons_ranged.csv:proj_g` вынесены в **Часть Б (`POST-P4A`, `GH2-0491 .. GH2-0550`)** — брать их СТРОГО после пуша Жирняка `П4а`!
> 5. **ИДЕМПОТЕНТНОСТЬ (`tables_fresh`):** после любой правки `data/*.csv` прогнать профильный `python tools/gen_*.py` **ДВАЖДЫ** (SHA-256 1-го и 2-го прогона идентичен) и сдать L1 и CSV, и все обновлённые `gen`-файлы.

---

## ЧАСТЬ А. ОТКРЫТО СЕЙЧАС (`OPEN`: `GH2-0301 .. GH2-0490` — 190 задач)

### §1. `data/quests.csv` — Расширение квестов сверх единственного `fetch_need` (`GH2-0301 .. GH2-0310`)

| ID | Tier | Lock/Gate | Scope (точный файл/папка) | Конкретная задача (реальные ID из репо) | DoD / Проверка |
|---|---|---|---|---|---|
| GH2-0301 | T2-MED | OPEN | `data/quests.csv` | Проверить схему `quests.csv` (`id,source,success,xp,bonus,note` — шапку НЕ менять!) и генератор `gen_quest_table.py`, составить список валидных значений `source`/`success`/`bonus` на `HEAD`. | Чеклист валидных ключей сдан в L1; `check_core_lock` PASS. |
| GH2-0302 | T2-MED | OPEN | `data/quests.csv` | Добавить квест доставки медпакета/бинта жителям (`fetch_heal`: проверка совместимости `source`/`success` с текущим оценщиком `quests.csv`), сбалансировать `xp` и `bonus`. | `gen_quest_table.py` ×2 идентичен; `csv_columns` PASS. |
| GH2-0303 | T2-MED | OPEN | `data/quests.csv` | Добавить квест снабжения водой/фильтром для блока (`fetch_water_emergency`: повышенная награда при дефиците), без изменения `#header`. | `gen_quest_table.py` ×2; 0 битых ссылок. |
| GH2-0304 | T2-MED | OPEN | `data/quests.csv` | Добавить квест поиска техдеталей/ЗИП для мастеров и электриков (`fetch_parts`), привязанный к рабочим `source`/`success` из оценщика ядра. | `gen_quest_table.py` ×2; `tables_fresh` PASS. |
| GH2-0305 | T2-MED | OPEN | `data/quests.csv` | Добавить квест сбора химреагентов/образцов для `Scientists` (`fetch_reagent`), сбалансированный по `xp`/`bonus` для средних ярусов. | `gen_quest_table.py` ×2; `core_lock` PASS. |
| GH2-0306 | T2-MED | OPEN | `data/quests.csv` | Добавить квест снабжения патронами/снаряжением поста `Liquidators` (`fetch_patrol_supply`) без новых колонок и костылей ядра. | `gen_quest_table.py` ×2; `csv_columns` PASS. |
| GH2-0307 | T2-MED | OPEN | `data/quests.csv` | Добавить квест сбора бумажных улик/досье (`fetch_dossier`) для поднятия ценности записок и папок (`BS-03`). | `gen_quest_table.py` ×2; 0 битых ссылок. |
| GH2-0308 | T2-MED | OPEN | `data/quests.csv` | Добавить квест продовольственной помощи (`fetch_rations`) с мягкой наградой репутацией/рублями для стартового цикла `#6/#4`. | `gen_quest_table.py` ×2; `tables_fresh` PASS. |
| GH2-0309 | T2-MED | OPEN | `data/quests.csv` | Добавить квест добычи светящегося/пси-артефакта для `Cultists` (`fetch_seam_relic`) с повышенным `xp`. | `gen_quest_table.py` ×2; `core_lock` PASS. |
| GH2-0310 | T2-MED | OPEN | `data/quests.csv` | Добавить квест контрабандного поручения `Wild` (`fetch_contraband`) и проверить отсутствие конфликтов `id` со всеми квестовыми узлами `dialogue_nodes.csv`. | `gen_quest_table.py` ×2; 0 дублей ID. |

---

### §2. `data/dialogue_nodes.csv` и `data/dialogue_answers.csv` — Ветки, подменю и оживление 11 условий (`GH2-0311 .. GH2-0345`)

> **Внимание (`Audit 22`):** В `dialogue_answers.csv` узлы `ask_block` (`16/16`) и `ask_floors` (`16/16`) ЗАБИТЫ под потолок `kConvMaxOptions = 16` (`ask_survival = 15/16`). Все новые темы вешать через **новые подменю-узлы** (или `meeting`, где `9/16`)! Каждый `ru <= 240 B UTF-8`.

| ID | Tier | Lock/Gate | Scope (точный файл/папка) | Конкретная задача (реальные ID из репо) | DoD / Проверка |
|---|---|---|---|---|---|
| GH2-0311 | T1-EASY | OPEN | `data/dialogue_nodes.csv` | Вычистить враньё лора (`Audit 19 §2.4C`): в `dialogue_nodes.csv:610-615` заменить фразу про «шесть горизонтов» на честный рассказ о 15 ярусах, глубинах `#-1`/`#-2` и обвалах. | `len(ru.encode('utf-8')) <= 240`; `gen_dialogue_table.py` ×2. |
| GH2-0312 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Создать подменю-узел `ask_deep_floors` (подключив 1 кнопкой из `ask_deep`, где 13/16) для ветвления рассказов про `#-1 Метро`, `#-2 Реактор` и `#1 Ствол`, не трогая забитый `ask_floors` (`16/16`). | Каждый узел `<= 16` опций; 0 недостижимых узлов. |
| GH2-0313 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Наполнить ветку `ask_metro` (через `ask_deep_floors`): 5 фракционных реплик о мраморной станции `#-1`, вагонах-бункерах и завалах тоннелей (`<= 240 B`). | 5 фракций покрыты; `gen_dialogue_table.py` ×2. |
| GH2-0314 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Наполнить ветку `ask_reactor` (через `ask_deep_floors`): 5 фракционных реплик о `#-2 Реакторе`, БЩУ, кольцевом рве кислоты и дозиметрии (`<= 240 B`). | 5 фракций покрыты; 0 битых `cond`. |
| GH2-0315 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Создать подменю `ask_upper_floors` (через `ask_routes`, где 12/16) для веток про `#12 Санчасть`, `#13 Подстанцию`, `#14 Базар`, `#15 Скотобойню`. | Все узлы `<= 16` опций; 0 недостижимых узлов. |
| GH2-0316 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Наполнить ветку `ask_infirmary` (5 фракций): карантинные изоляторы `#12`, бокс №2 (`note_infirmary_box2`), спиртовая автоклавная и медсклад за ржавчиной. | `<= 240 B UTF-8`; `gen_dialogue_table.py` ×2. |
| GH2-0317 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Наполнить ветку `ask_substation` (5 фракций): масляные ванны `#13`, кабельное подполье `S3` и честная наводка на `rust + tin` с кислотой (без вранья про штукатурку!). | Синхронно с `substation_gen.cpp:473-478`. |
| GH2-0318 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Наполнить ветку `ask_bazaar` (5 фракций): 5-ярусный «шанхай» `#14`, оружейные/химлавки, ремонт у токаря и контрабанда верхних ярусов. | 5 фракций; `gen_dialogue_table.py` ×2. |
| GH2-0319 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Наполнить ветку `ask_slaughterhouse` (5 фракций): желоба крови `#15`, предупреждение про `blood + acid -> toxic_gas` и спасительные бочки с водой (`BS-10`). | Диегетическое обучение химии без тех-жаргона. |
| GH2-0320 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Создать подменю `ask_chemistry` (из `ask_infra`, 11/16): 6 ответов о честных 3D-Noita правилах (`plaster` ломом, `acid` по `rust`/`rubble`, `methane + fire`, `fuel` по воде, `toxic_gas + water`, `alcohol`). | Все 6 веток `<= 240 B`; 0 цифр урона/мета-жаргона. |
| GH2-0321 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Создать подменю `ask_seam_gifts` (из `ask_deep`, 13/16): слухи о 3 «Дарах Шва» (`seam_heart_clamp`, `veretar_lens`, `copper_anchor_belt`) — их сила и жёсткая цена для рассудка/скорости. | 4 узла + ответы `<= 240 B`; `gen_dialogue_table.py` ×2. |
| GH2-0322 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Добавить в `ask_survival` (15->16, последний слот!) переход в подменю `ask_threats`, разгружая корневое меню под рассказы о `PSEUDOLIFT`, `BETONNIK`, `SCULPTURE`, `BETONOED`. | `ask_survival == 16/16`; `ask_threats` валиден. |
| GH2-0323 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Наполнить ветку `ask_pseudolift` (внутри `ask_threats`): диегетические приметы мимика-лифта (пришёл без вызова, озон, красная щель, сбитое табло, `BS-10`). | 5 фракционных реакций `<= 240 B`. |
| GH2-0324 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Наполнить ветку `ask_samosbor_kinds` (внутри `ask_threats`): предупреждения жителей о разных проявлениях Самосбора и правилах засова в гермоотсеке (`BS-02`). | 5 фракций; `gen_dialogue_table.py` ×2. |
| GH2-0325 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Оживить мёртвые условия `partner_citizen` и `partner_liquidator` (`Audit 22 §2.3`!) — добавить уникальные приветственные/ситуативные ответы в `chat` и `ask_standing`. | Оба `cond` реально используются в `dialogue_answers.csv`. |
| GH2-0326 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Оживить мёртвые условия `partner_cultist`, `partner_scientist`, `partner_wild` (`Audit 22 §2.3`!) — добавить фракционные реплики-исповеди в `chat`/`relation_fork`. | Все 3 `cond` реально используются и валидны. |
| GH2-0327 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Оживить мёртвые условия `wearing_cultist_robe` и `wearing_heavy_armor` (`Audit 22 §2.3`!) — добавить реакции собеседников на рясу Шва и тяжёлую броню в `ask_status`. | Оба `cond` задействованы; `ask_status <= 16`. |
| GH2-0328 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Оживить мёртвые условия `holding_bunker_lantern` и `holding_soldering_iron` (`Audit 22 §2.3`!) — реплики про ФОС-фонарь и паяльник/инструмент в `chat`/`ask_infra`. | Оба `cond` задействованы; `<= 16` опций на узел. |
| GH2-0329 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Оживить мёртвые условия `in_kitchen` и `own_item` (`Audit 22 §2.3`!) — бытовые кухонные реплики в `chat` и реакция на предмет в руках. | 0 из 11 мёртвых `conditions.csv` не остаётся неиспользуемым. |
| GH2-0330 | T1-EASY | OPEN | `data/dialogue_nodes.csv` | Расширить реакции в ветке `dice` (`play`/`dice` в `dialogue_answers.csv`): добавить по 2 характерные фразы проигрыша/выигрыша в кости для всех 5 фракций (`BS-02`). | Все строки `<= 240 B`; `gen_dialogue_table.py` ×2. |
| GH2-0331 | T1-EASY | OPEN | `data/dialogue_nodes.csv` | Добавить блок диалогов «Внутри гермы во время Самосбора» (на существующем условии `in_hermetic` / тревоги): паника, исповедь, спор об открытии засова (`BS-02`). | Узлы достижимы, `<= 240 B`. |
| GH2-0332 | T1-EASY | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Добавить диалоговые наводки на записки `note_khrushi_stair_stash` и `note_padic_cult_chalk` в существующие узлы `ask_khrushi`/`ask_padic` (или `ask_routes`). | Наводки соответствуют реальным тайникам `#6`/`#4`. |
| GH2-0333 | T1-EASY | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Добавить диалоговые наводки на записки `note_boiler_valve_sabotage` и `note_collector_acid_bypass` в узлы `ask_boiler` (7/16) и `ask_collector` (6/16). | `ask_boiler <= 16`, `ask_collector <= 16`. |
| GH2-0334 | T1-EASY | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Добавить диалоговые наводки на `note_archive_missing_shift` и `note_depot_dead_drop` в узлы `ask_archive` (7/16) и `ask_depot` (6/16). | `ask_archive <= 16`, `ask_depot <= 16`. |
| GH2-0335 | T1-EASY | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Добавить диалоговые наводки на `note_hydro_quarantine_order` и `note_blame_relay_cipher` в узлы `ask_hydroponics` (6/16) и `ask_conduit` (5/16). | `ask_hydroponics <= 16`, `ask_conduit <= 16`. |
| GH2-0336 | T1-EASY | OPEN | `data/dialogue_nodes.csv` | Провести стилистическую вычистку узлов `meeting`, `q_nowork`, `q_broke`, `q_ask_*`: убрать канцелярит и повторы, усилить живую советскую интонацию 5 фракций. | 0 строк `> 240 B`; `gen_dialogue_table.py` ×2. |
| GH2-0337 | T1-EASY | OPEN | `data/dialogue_nodes.csv` | Добавить в узлы `deed_fork` (5/16) и `relation_fork` (4/16) диалоговые отклики на поступки игрока из летописи (помощь раненым, убийство, диверсия). | Все `cond` валидны по `conditions.csv`. |
| GH2-0338 | T1-EASY | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Добавить в ветку `ask_routes` (12/16) короткую памятку о 4-цветной кодировке лифтовых стояков тора (`BS-04`) и шуме трансформаторов/котлов как звуковом компасе. | `ask_routes <= 16`; `<= 240 B`. |
| GH2-0339 | T1-EASY | OPEN | `data/dialogue_nodes.csv` | Добавить ветку реплик торговцев-сталкеров о ценности бумажных схем/улик (`track_diagram_scrap`, `relay_diagram`, `valve_tag`, `BS-03`). | `gen_dialogue_table.py` ×2; 0 недостижимых узлов. |
| GH2-0340 | T1-EASY | OPEN | `data/dialogue_nodes.csv` | Добавить ветку диалога о ношении мела (`chalk`) и сигнальных шашек (`flare`) как меток в лабиринте `128³` тора (`BS-04`). | `<= 240 B`; 0 мета-терминов («128³», «тор» -> «стояк/кольцо»). |
| GH2-0341 | T1-EASY | OPEN | `data/dialogue_nodes.csv` | Проверить все 1053+ строки `dialogue_nodes.csv` скриптом на: отсутствие `TODO`/`FIXME`, отсутствие битых кавычек, отсутствие непечатных `\r`, длину `<= 240 B UTF-8`. | Скрипт выдаёт `0` нарушений. |
| GH2-0342 | T1-EASY | OPEN | `data/dialogue_answers.csv` | Проверить все 226+ строк `dialogue_answers.csv` скриптом на: `max_options_per_node <= 16`, `0` битых ссылок `node`/`move`/`cond`, валидность `door`/`on`. | Скрипт выдаёт `0` нарушений; `core_lock` PASS. |
| GH2-0343 | T2-MED | OPEN | `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` | Добавить ветку разговоров про квесты `GH2-0302..0310` в узел `quest` (сейчас 12/16 — максимум +4 ответа или подменю `quest_more`). | `quest <= 16`; 0 недостижимых узлов. |
| GH2-0344 | T1-EASY | OPEN | `data/dialogue_nodes.csv` | Написать 10 коротких фракционных реплик-отказов при низком отношении (грубые, без вежливых шаблонов «Извините, я занят»). | Все `<= 240 B`; `gen_dialogue_table.py` ×2. |
| GH2-0345 | T1-EASY | OPEN | `data/dialogue_nodes.csv` | Проверить достижимость графа диалогов (BFS от `dialogue_entries.csv` -> `meeting`) после всех правок Шарда 02 §2: 0 сиротских узлов. | BFS-скрипт подтверждает `0` недостижимых узлов. |

---

### §3. `data/speech_lines.csv` — Живые голоса ГигаХруща (`GH2-0346 .. GH2-0370`)

> **Жёсткие правила:** шапка `situation,faction,text_ru` ЗАПЕРТА (`core_lock.txt`). Длина `text_ru <= 140 B UTF-8`. **0 упоминаний «я сейчас в котельной/базаре»**, **0 цифр урона/HP/мета-жаргона**, **0 дубликатов**.

| ID | Tier | Lock/Gate | Scope (точный файл/папка) | Конкретная задача (реальные ID из репо) | DoD / Проверка |
|---|---|---|---|---|---|
| GH2-0346 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 12 реплик `COMBAT` для `citizens` (паника, крики о помощи, оборона ломом/трубой) `<= 140 B UTF-8`. | `gen_speech_table.py` ×2; 0 дублей; `<= 140 B`. |
| GH2-0347 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 12 реплик `COMBAT` для `liquidators` (команды наряда, проверка пропуска, прикрытие сектора) `<= 140 B`. | `gen_speech_table.py` ×2; `core_lock` PASS. |
| GH2-0348 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 12 реплик `COMBAT` для `cultists` (фанатичные формулы Шва и бетона, без голливудского пафоса) `<= 140 B`. | `gen_speech_table.py` ×2; 0 дублей. |
| GH2-0349 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 12 реплик `COMBAT` для `scientists` (вызов охраны, спасение приборов, оценка угрозы) `<= 140 B`. | `gen_speech_table.py` ×2; 0 цифр урона. |
| GH2-0350 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 12 реплик `COMBAT` для `wild` (мародёрские выкрики, угрозы за фильтры и сапоги) `<= 140 B`. | `gen_speech_table.py` ×2; `<= 140 B`. |
| GH2-0351 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `FOG` (по 3 на фракцию) — реакция на первые секунды Сирены Самосбора, запах йода/озона и бег в герму (`BS-01`). | Все 5 фракций; `<= 140 B`; `gen_speech_table.py` ×2. |
| GH2-0352 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `HIDE` (по 3 на фракцию) — напряжение внутри закрытой гермодвери, скрежет снаружи, спор о засове (`BS-02`). | Все 5 фракций; `<= 140 B`. |
| GH2-0353 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `FEAR` (по 3 на фракцию) — мигающий свет, шаги в пустом коридоре, гул снизу и давление Шва. | Все 5 фракций; `<= 140 B`. |
| GH2-0354 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `AFTER` (по 3 на фракцию) — реакция на свежий труп, ожог хлором, снятие жетона, опись наряда. | Все 5 фракций; `<= 140 B`. |
| GH2-0355 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `AMBIENT` — диегетические подсказки про тайники `S1` (свежая штукатурка, глухой стук ломом, щель под потолком, `BS-10`). | 0 упоминаний «на этом этаже»; `<= 140 B`. |
| GH2-0356 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `AMBIENT` — диегетические подсказки про химию `S2`/`S3` (кислота ест ржавчину и щебень, хлор осаждается водой, метан под сводом). | 0 тех-терминов; `<= 140 B`. |
| GH2-0357 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `AMBIENT` — слухи про `PSEUDOLIFT` (лифт без вызова, озон, пустое табло) и `SCULPTURE` (`BS-10`). | Все 5 фракций; `<= 140 B`. |
| GH2-0358 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `AMBIENT` — слухи про глубокие этажи (`#-1` рельсы, `#-2` турбины) и 4-цветные магистрали лифтовых стояков (`BS-04`). | Безопасно звучит на любом этаже; `<= 140 B`. |
| GH2-0359 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `AMBIENT` — шёпоты и слухи про «Дары Шва» (`Сердечный Зажим`, `Глазница Веретара`, `Медный Якорь`). | Все 5 фракций; `<= 140 B`. |
| GH2-0360 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `SOCIAL` для `citizens` и `wild` — живые бытовые просьбы про воду, спирт, фильтры, обмен, новости Блокнета. | `gen_speech_table.py` ×2; 0 дублей. |
| GH2-0361 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `SOCIAL` для `liquidators`, `scientists`, `cultists` — короткие профессиональные/сектантские реплики при встрече. | `<= 140 B`; 0 канцелярита. |
| GH2-0362 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 15 реплик `WORK` (по 3 на фракцию) — дежурство, обход труб, снятие показаний дозиметра, разборка хлама, перепись паёк. | Все 5 фракций; `<= 140 B`. |
| GH2-0363 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 10 реплик `AMBIENT` про экономику бумажных схем и записок (`BS-03`: «карта вентилей дороже калаша»). | `<= 140 B`; 0 цифр цены. |
| GH2-0364 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 10 реплик `HIDE` про игру в кости в гермоотсеке под вой сирены (`BS-02`). | `<= 140 B`; 0 дублей. |
| GH2-0365 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 10 реплик `AMBIENT` про износ фильтров ИП-4 и тяжесть перегруза на бегу к герме (`BS-05`). | `<= 140 B`. |
| GH2-0366 | T1-EASY | OPEN | `data/speech_lines.csv` | Добавить 10 реплик `FEAR` про ПСИ-искажения и чужие посты «от собственного имени» в Блокнете. | `<= 140 B`. |
| GH2-0367 | T1-EASY | OPEN | `data/speech_lines.csv` | Провести полный скрипт-аудит всех строк `speech_lines.csv`: найти и укоротить любые строки `> 140 B UTF-8` (если есть в старой базе). | `max_bytes <= 140` (или `<= 240` с фиксацией в отчёте). |
| GH2-0368 | T1-EASY | OPEN | `data/speech_lines.csv` | Провести скрипт-аудит `speech_lines.csv` на наличие точных и близких дубликатов (`text_ru`), очистив копии. | `0` дубликатов; `gen_speech_table.py` ×2. |
| GH2-0369 | T1-EASY | OPEN | `data/speech_lines.csv` | Провести скрипт-аудит `speech_lines.csv` на запрещённые привязки «я здесь в котельной/оранжерее/базаре» и мета-цифры (`HP`, `XP`, `FPS`). | `0` нарушений локации/мета-жаргона. |
| GH2-0370 | T1-EASY | OPEN | `data/speech_lines.csv` | Выровнять матрицу покрытия `situation × faction` (минимум 12 уникальных строк в каждой из `8 × 5 = 40` ячеек). | Отчёт матрицы `8×5`: `min_cell >= 12`; `tables_fresh` PASS. |

---

### §4. `data/loot_profiles.csv` — Закрытие 30 недостающих `faction_<module>` (`Audit 22 RT-15`) и бюджеты сейфов (`GH2-0371 .. GH2-0405`)

> **Критичный факт `Audit 22 RT-15`:** Отсутствуют ровно **30 из 75** профилей `faction_<module>` для 6 этажей (`bazaar`, `infirmary`, `metro`, `reactor`, `slaughterhouse`, `substation`), из-за чего `population.cpp:82` откатывает всех жителей этих этажей на пустой шаблон с `w_wear=0`! Шапка `loot_profiles.csv#header` ЗАПЕРТА.

| ID | Tier | Lock/Gate | Scope (точный файл/папка) | Конкретная задача (реальные ID из репо) | DoD / Проверка |
|---|---|---|---|---|---|
| GH2-0371 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `citizens_bazaar` (торговцы-обыватели `#14`: деньги, еда, мелкий ЗИП, `w_wear > 0`) по точной схеме существующих `citizens_*`. | `gen_loot_table.py` ×2; `core_lock` PASS. |
| GH2-0372 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `liquidators_bazaar` (патруль ОВБ на `#14`: патроны, бинты, рации, жилет). | `gen_loot_table.py` ×2; `csv_columns` PASS. |
| GH2-0373 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `cultists_bazaar` (подпольные торговцы реликвиями Шва на `#14`: свечи, руны, травы). | `gen_loot_table.py` ×2. |
| GH2-0374 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `scientists_bazaar` (скупщики деталей и реагентов НИИ на `#14`). | `gen_loot_table.py` ×2. |
| GH2-0375 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `wild_bazaar` (карманники и контрабандисты `#14`: отмычки, ножи, патроны, спирт). | `gen_loot_table.py` ×2. |
| GH2-0376 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `citizens_infirmary` (пациенты и санитары `#12`: бинты, таблетки, вода, градусник). | `gen_loot_table.py` ×2. |
| GH2-0377 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `liquidators_infirmary` (карантинный кордон `#12`: фильтры, аптечки, патроны). | `gen_loot_table.py` ×2. |
| GH2-0378 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `cultists_infirmary` (паломники карантина `#12`: пси-расходники, бинты). | `gen_loot_table.py` ×2. |
| GH2-0379 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `scientists_infirmary` (врачи и микробиологи `#12`: стимуляторы, ампулы, спирт, медприборы). | `gen_loot_table.py` ×2. |
| GH2-0380 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `wild_infirmary` (мародёры аптечного блока `#12`: обезболивающие, ножи, краденые аптечки). | `gen_loot_table.py` ×2. |
| GH2-0381 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `citizens_metro` (беженцы станции `#-1`: консервы, фонари, тёплые вещи, вода). | `gen_loot_table.py` ×2. |
| GH2-0382 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `liquidators_metro` (гарнизон блокпоста `#-1`: боеприпасы `7.62`/дробь, гранаты, аптечки). | `gen_loot_table.py` ×2. |
| GH2-0383 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `cultists_metro` (тоннельные отшельники `#-1`: свечи, мел, пси-таблетки). | `gen_loot_table.py` ×2. |
| GH2-0384 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `scientists_metro` (геодезисты и картографы тоннелей `#-1`: дозиметры, схемы, батареи). | `gen_loot_table.py` ×2. |
| GH2-0385 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `wild_metro` (рельсовые сталкеры `#-1`: ломы, канистры, трофейные патроны). | `gen_loot_table.py` ×2. |
| GH2-0386 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `citizens_reactor` (техники-вахтовики `#-2`: инструменты, дозиметры, антирады, сухпаи). | `gen_loot_table.py` ×2. |
| GH2-0387 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `liquidators_reactor` (элитный расчёт БЩУ `#-2`: тяжёлый БК, фильтры ИП-4, медкиты). | `gen_loot_table.py` ×2. |
| GH2-0388 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `cultists_reactor` (служители активной зоны `#-2`: редкие пси-предметы, химстойкие расходники). | `gen_loot_table.py` ×2. |
| GH2-0389 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `scientists_reactor` (инженеры-физики БЩУ `#-2`: платы, энергоячейки, стимуляторы, чертежи). | `gen_loot_table.py` ×2. |
| GH2-0390 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `wild_reactor` (глубинные сталкеры-смертники `#-2`: взрывчатка, спецпатроны, антирады). | `gen_loot_table.py` ×2. |
| GH2-0391 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `citizens_slaughterhouse` (рабочие цеха `#15`: ножи, фартуки/тряпки, соль, бинты). | `gen_loot_table.py` ×2. |
| GH2-0392 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `liquidators_slaughterhouse` (санитарный патруль `#15`: дробовики/картечь, фильтры, химия). | `gen_loot_table.py` ×2. |
| GH2-0393 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `cultists_slaughterhouse` (мясные сектанты `#15`: руны плоти, тесаки, пси-настои). | `gen_loot_table.py` ×2. |
| GH2-0394 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `scientists_slaughterhouse` (биохимики `#15`: пробы, реагенты, антидоты, спирт). | `gen_loot_table.py` ×2. |
| GH2-0395 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `wild_slaughterhouse` (потрошители и сборщики `#15`: топоры, самодельные патроны, мясо). | `gen_loot_table.py` ×2. |
| GH2-0396 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `citizens_substation` (монтёры `#13`: изолента, гаечные ключи, паяльники, термосы). | `gen_loot_table.py` ×2. |
| GH2-0397 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `liquidators_substation` (охрана 6000В `#13`: автоматные патроны, резиновые перчатки/аптечки). | `gen_loot_table.py` ×2. |
| GH2-0398 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `cultists_substation` (почитатели дуги `#13`: катушки, батареи, пси-порошок). | `gen_loot_table.py` ×2. |
| GH2-0399 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `scientists_substation` (релейщики НИИ `#13`: микросхемы, приборы, энергоячейки). | `gen_loot_table.py` ×2. |
| GH2-0400 | T1-EASY | OPEN | `data/loot_profiles.csv` | Добавить профиль `wild_substation` (охотники за медью `#13`: кусачки, кабели, самопалы, гранаты). | Все `75/75` `faction_<module>` на месте! `gen_loot_table.py` ×2. |
| GH2-0401 | T2-MED | OPEN | `data/loot_profiles.csv` | Временный `open`-фикс `Audit 22 RT-04`: поднять `budget_pct` у `crate_reactor_core_safe` (`920 -> 2900%`, max `5220 ₽` даже в `Band 0`!), чтобы Дары Шва и `blueprint_t3_folder` физически выпадали на `#-2`. | Симуляция `loot_roll` на `#-2`: шанс Даров Шва > 0%. |
| GH2-0402 | T2-MED | OPEN | `data/loot_profiles.csv` | Поднять `budget_pct` у `crate_conduit_airlock_cache` (`-> 1500%`) и `crate_conduit_caisson_stash` (`-> 1100%`), чтобы глубокий `#1 Ствол` награждал выше `#6 Хрущей` даже до `BS-07`. | `gen_loot_table.py` ×2; 0 переполнений полей. |
| GH2-0403 | T2-MED | OPEN | `data/loot_profiles.csv` | Поднять `budget_pct` и веса `NOTE`/`TOOL` у `crate_depot_freight_car`, `crate_collector_acid_locker`, `crate_blame_relay_pod`, `crate_archive_sysop_desk` для гарантированного дропа этажных записок. | `gen_loot_table.py` ×2; симуляция дропа > 0%. |
| GH2-0404 | T2-MED | OPEN | `data/loot_profiles.csv` | Откалибровать `crate_military` (под `military_locker` из `GH2-0098/0206/0226/0243/0261`): сбалансированные веса `WEAPON`/`AMMO`/`ARMOR`/`MEDICINE` без мусора. | `gen_loot_table.py` ×2; `tables_fresh` PASS. |
| GH2-0405 | T1-EASY | OPEN | `data/loot_profiles.csv` | Проверить все `155` профилей `loot_profiles.csv` скриптом: `items_min <= items_max`, `budget_pct > 0`, сумма весов > 0, валидность всех `faction` и `module`. | Скрипт выдаёт `0` ошибок; `core_lock` PASS. |

---

### §5. `data/containers.csv` и `data/craft_recipes.csv` (`GH2-0406 .. GH2-0420`)

> **ЗОЛОТОЙ ПИН (`tests/suite_craft.inl:265`):** НЕ трогать рецепт `water` и НЕ вешать `nz == 1` на другие `DRINK` в `default_known`! Шапки обеих таблиц ЗАПЕРТЫ (`core_lock.txt`).

| ID | Tier | Lock/Gate | Scope (точный файл/папка) | Конкретная задача (реальные ID из репо) | DoD / Проверка |
|---|---|---|---|---|---|
| GH2-0406 | T1-EASY | OPEN | `data/containers.csv` | Провести ревизию всех 38 строк `containers.csv`: проверить `title_ru` (убрать англицизмы/опечатки, выровнять регистр под советские инвентарные бирки) и валидность `profile`. | `gen_container_table.py` ×2; `core_lock` PASS. |
| GH2-0407 | T1-EASY | OPEN | `data/containers.csv` | Добавить 4 новых профильных контейнера в хвост `containers.csv` (под этажи/тайники): `bazaar_contraband_crate`, `metro_armory_box`, `slaughter_cold_locker`, `reactor_decon_case`, связав с `loot_profiles.csv`. | `gen_container_table.py` ×2; 0 битых профилей. |
| GH2-0408 | T1-EASY | OPEN | `data/containers.csv` | Проверить привязку `interact` во всех 38+ строках `containers.csv` (валидность по `interactables.csv`: `crate`, `safe`, `medicine_cabinet`, `locked_locker`). | `0` битых `interact` ссылок. |
| GH2-0409 | T2-MED | OPEN | `data/craft_recipes.csv` | Проверить все 145 строк `craft_recipes.csv` скриптом: каждый `source_id`, `unlock_item` и элемент `recipe_items` реально существует в `data/items.csv`; `water` остаётся единственным `DRINK` с `nz == 1` в `default_known`. | `suite_craft.inl:265` инвариант зелёный; `0` битых ID. |
| GH2-0410 | T2-MED | OPEN | `data/craft_recipes.csv` | Проверить все 18 `unlock_item` рецептов (`Audit 19` + `Audit 22`): убедиться, что каждый чертёж открывает непустой полезный рецепт, а `text_ru` точно называет станцию (`workbench`/`lathe`/`lab_bench`/`terminal`). | 0 расхождений между `text_ru` и реальной станцией. |
| GH2-0411 | T2-MED | OPEN | `data/craft_recipes.csv` | Добавить 3 полевых рецепта выживания (повязки/антисептик из спирта и тряпок, очистка воды через фильтр/уголь — строго `nz >= 2` или не `default_known`, чтобы не трогать пин `water`!) без изменения `#header`. | `gen_craft_table.py` ×2; пин `water` (`nz==1`) не задет. |
| GH2-0412 | T2-MED | OPEN | `data/craft_recipes.csv` | Добавить 3 рецепта боевой химии на `lab_bench` (самодельная кислота/зажигательная смесь/дымовой пакет из реальных ID `items.csv`). | `gen_craft_table.py` ×2; 0 битых ID. |
| GH2-0413 | T2-MED | OPEN | `data/craft_recipes.csv` | Добавить 3 рецепта релоада спецпатронов на `lathe`/`workbench` (`ammo_12g_slug`, `ammo_12g_incendiary`, `ammo_762` из гильз/пороха/скрапа, реальные ID). | `gen_craft_table.py` ×2; баланс без дюпа стоимости. |
| GH2-0414 | T2-MED | OPEN | `data/craft_recipes.csv` | Добавить 2 рецепта ремонта/усиления инструментов и ломов на `lathe` (по существующим `items.csv` ID, `consume` корректен). | `gen_craft_table.py` ×2; 0 бесконечной прибыли. |
| GH2-0415 | T2-MED | OPEN | `data/craft_recipes.csv` | Проверить рецепты крафта топ-стволов (`gravity_beam_emitter`, `bau69`, `ato41_atomic_flamer` — `Audit 22 RT-14`): выверить `text_ru` и `unlock_item`, зафиксировать в примечании зависимость от `POST-P4A` уценки `items.csv`. | `0` ошибок `gen_craft_table.py`. |
| GH2-0416 | T1-EASY | OPEN | `data/craft_recipes.csv` | Вычистить дубли и тех-жаргон из `text_ru` всех 145+ строк `craft_recipes.csv` (живой советский производственный стиль). | `gen_craft_table.py` ×2; `core_lock` PASS. |
| GH2-0417 | T2-MED | OPEN | `data/craft_recipes.csv` | Проверить скриптом отсутствие дюп-циклов «скрафтил дешевле -> разобрал за 50% дороже» (сравнить `value_rub` выхода против суммы `recipe_items` и осей `craft_axes.csv`). | Отчёт аудита: `0` дюпов прибыли. |
| GH2-0418 | T2-MED | OPEN | `data/craft_recipes.csv` | Добавить 2 рецепта химзащиты/ПСИ-поддержки на `lab_bench` (успокоительный отвар/свеча Истотита из реальных ID `items.csv`, не ломая `DRINK`/`nz==1`). | `gen_craft_table.py` ×2; `tables_fresh` PASS. |
| GH2-0419 | T2-MED | OPEN | `data/craft_recipes.csv` | Добавить 2 рецепта ловушек/взрывчатки на `workbench` (связка гранат/пробойный заряд по `unlock_item` из `items.csv`). | `gen_craft_table.py` ×2. |
| GH2-0420 | T1-EASY | OPEN | `data/craft_recipes.csv` | Проверить кодировку (UTF-8 без BOM, LF), 0 пустых строк, 0 `#`-комментариев в `containers.csv` и `craft_recipes.csv`. | `csv_columns` + `core_lock` + `tables_fresh` PASS. |

---

### §6. `data/perks.csv` (`253/254`), `data/effects.csv` (`254/254`) и `data/conditions.csv` (`109`) (`GH2-0421 .. GH2-0445`)

> **ЖЁСТКИЙ ПОТОЛОК (`Audit 22 RT-13`):** `effects.csv` = **`254/254`** (`0` свободных слотов!), `perks.csv` = **`253/254`** (`1` слот). **ЗАПРЕЩЕНО добавлять новые строки в `effects.csv` и `>1` строки в `perks.csv`!** Работаем строго через перековку слабых/мёртвых строк **НА МЕСТЕ** (сохраняя `id`, на которые ссылается C++ или тесты!).

| ID | Tier | Lock/Gate | Scope (точный файл/папка) | Конкретная задача (реальные ID из репо) | DoD / Проверка |
|---|---|---|---|---|---|
| GH2-0421 | T2-MED | OPEN | `data/effects.csv` | Провести полный аудит 31 несвязанного в CSV эффекта (`Audit 22 RT-13`): прогнать `batch_search` по всему `src/` и `tests/`, разделив их на «вызывается из C++ (НЕ ТРОГАТЬ!)» и «100% мёртвый дубль (можно перековать)». | Точный список `[effect_id -> C++ refs / DEAD]` сдан в L1. |
| GH2-0422 | T2-MED | OPEN | `data/effects.csv` | Перековать до 4 подтверждённых 100% мёртвых строк `effects.csv` (из `GH2-0421`, НЕ меняя общее число `<= 254`!) под сильные билдовые эффекты с компромиссом (напр., тяжёлый хват `+30% melee / -12% speed`). | `rows == 254`; `gen_effect_table.py` ×2; 0 сломанных ссылок. |
| GH2-0423 | T2-MED | OPEN | `data/effects.csv` | Перековать ещё до 4 подтверждённых мёртвых строк `effects.csv` под эффекты ночной/глубинной адаптации и стресса Самосбора (строго `<= 254` строк!). | `rows <= 254`; `gen_effect_table.py` ×2. |
| GH2-0424 | T1-EASY | OPEN | `data/effects.csv` | Проверить все 254 строки `effects.csv` на корректность `op` (`Add`/`Mul`/`Inv`) и читаемые русские `name` (0 англицизмов и тех-мусора в названиях эффектов HUD). | `gen_effect_table.py` ×2; `csv_columns` PASS. |
| GH2-0425 | T2-MED | OPEN | `data/perks.csv` | Составить полный рейтинг 253 строк `perks.csv`, выделив 40 самых слабых/дублирующих `+4..6%` перков (с проверкой через `batch_search`, что их `id` не запинены в `tests/`). | Список 40 кандидатов на перековку НА МЕСТЕ. |
| GH2-0426 | T2-MED | OPEN | `data/perks.csv` | Перековать НА МЕСТЕ пачку №1 (5 слабых перков ближнего боя из `GH2-0425`) в выразительные билдовые перки (`+20..35%` с компромиссом, 0 новых строк, `rows == 253`). | `rows <= 254`; `gen_perk_table.py` ×2. |
| GH2-0427 | T2-MED | OPEN | `data/perks.csv` | Перековать НА МЕСТЕ пачку №2 (5 слабых стрелковых перков) — специализации под дробь/автоматы/снайпинг с честными компромиссами отдачи/веса. | `rows <= 254`; `gen_perk_table.py` ×2. |
| GH2-0428 | T2-MED | OPEN | `data/perks.csv` | Перековать НА МЕСТЕ пачку №3 (5 слабых перков выживания/медицины) — полевая хирургия, экономия воды, стойкость к кровотечению. | `rows <= 254`; все `effects` валидны. |
| GH2-0429 | T2-MED | OPEN | `data/perks.csv` | Перековать НА МЕСТЕ пачку №4 (5 слабых перков логистики и веса) — носильщик тяжёлого лома/брони vs лёгкий бегун-разведчик (`BS-05`). | `rows <= 254`; `gen_perk_table.py` ×2. |
| GH2-0430 | T2-MED | OPEN | `data/perks.csv` | Перековать НА МЕСТЕ пачку №5 (5 слабых перков ПСИ и Самосбора) — устойчивость рассудка в темноте, риск-награда при низком ПСИ. | `rows <= 254`; `gen_perk_table.py` ×2. |
| GH2-0431 | T2-MED | OPEN | `data/perks.csv` | Перековать НА МЕСТЕ пачку №6 (5 слабых перков крафта/разбора и скрап-инженерии) — специализации на ремонт, электронику и химлабу. | `rows <= 254`; `gen_perk_table.py` ×2. |
| GH2-0432 | T2-MED | OPEN | `data/perks.csv` | Перековать НА МЕСТЕ пачку №7 (5 слабых перков торговли и репутации) — перекупщик-барыга, знаток схем и улик (`BS-03`), переговорщик фракций. | `rows <= 254`; `gen_perk_table.py` ×2. |
| GH2-0433 | T2-MED | OPEN | `data/perks.csv` | Перековать НА МЕСТЕ пачку №8 (5 слабых перков взлома/разрушения) — ломатель штукатурки/дерева `S1`, сапёр-химик `S2`, скрытный обходчик. | `rows <= 254`; `gen_perk_table.py` ×2. |
| GH2-0434 | T1-EASY | OPEN | `data/perks.csv` | Проверить граф `prev` и `requires` всех 253 перков скриптом: 0 циклов, 0 битых ссылок на несуществующие `prev`/`effects`, 0 дублей `EffectMask` в одной строке. | Скрипт выдаёт `0` ошибок; `gen_perk_table.py` ×2. |
| GH2-0435 | T1-EASY | OPEN | `data/perks.csv` | Проверить русскую типографику `name` во всех 253 перках (живой советский язык, без англицизмов и сухих `Бонус +5%`). | `tables_fresh` PASS. |
| GH2-0436 | T2-MED | OPEN | `data/conditions.csv` | Проверить все 109 строк `conditions.csv` (шапка ЗАПЕРТА!) на синтаксис `atoms`, валидность каждого атома и отсутствие дублей логики. | `gen_condition_table.py` ×2; `core_lock` PASS. |
| GH2-0437 | T2-MED | OPEN | `data/conditions.csv` | Добавить условие `in_samosbor_active` (проверив поддерживаемые атомы оценщика `conditions.cpp`!) для использования в диалогах убежищ (`BS-02`). | `gen_condition_table.py` ×2; 0 неизвестных атомов. |
| GH2-0438 | T2-MED | OPEN | `data/conditions.csv` | Добавить условие `low_psi_distress` (рассудок < 45% на существующих атомах оценщика) для ПСИ-диалогов и квестов `Cultists`/`Scientists`. | `gen_condition_table.py` ×2. |
| GH2-0439 | T2-MED | OPEN | `data/conditions.csv` | Добавить условие `heavy_encumbrance` (перегруз) для реплик-подсказок NPC о логистике веса перед Самосбором (`BS-05`). | `gen_condition_table.py` ×2. |
| GH2-0440 | T2-MED | OPEN | `data/conditions.csv` | Добавить условие `has_note_evidence` (игрок несёт улику/записку) для веток экономики информации (`BS-03`). | `gen_condition_table.py` ×2. |
| GH2-0441 | T2-MED | OPEN | `data/conditions.csv` | Добавить условие `holding_crowbar_or_axe` для диегетических реплик NPC про тайники за штукатуркой `S1` (`BS-10`). | `gen_condition_table.py` ×2. |
| GH2-0442 | T2-MED | OPEN | `data/conditions.csv` | Добавить условие `wearing_gasmask_sense` (проверка экипировки СИЗ, синхронно с `FormRole::Sense`) для реплик патруля про газовые этажи. | `gen_condition_table.py` ×2. |
| GH2-0443 | T2-MED | OPEN | `data/conditions.csv` | Добавить условие `high_reputation_ally` (высокое отношение фракции) для редких слухов и скидок в герме (`BS-02`). | `gen_condition_table.py` ×2. |
| GH2-0444 | T2-MED | OPEN | `data/conditions.csv` | Добавить условие `has_seam_gift` (экипирован один из 3 Даров Шва) для тревожных реакций `Cultists`/`Scientists`/`Liquidators`. | `gen_condition_table.py` ×2. |
| GH2-0445 | T1-EASY | OPEN | `data/conditions.csv` | Свести таблицу покрытия всех строк `conditions.csv` против `dialogue_answers.csv`/`quests.csv`: подтвердить, что число неиспользуемых условий сведено к `0`. | Скрипт покрытия: `unused == 0`; `core_lock` PASS. |

---

### §7. `data/materials.csv`, `data/transitions.csv`, `data/lights.csv`, `data/floors.csv` и `data/mobs.csv` (вне XP-пинов!) (`GH2-0446 .. GH2-0465`)

> **ЗОЛОТОЙ ПИН (`tests/suite_rpg.inl:96-112`):** в `data/mobs.csv` **ЗАПРЕЩЕНО менять `xp`** у `PAUPSINA`, `PANELNIK`, `BETONNIK`, `TVAR`, `JIRNYAK`! В `data/floors.csv` **НЕ менять** номера этажей и модули — только тексты `note` (и НЕ добавлять колонки до `Core RFC BS-07`).

| ID | Tier | Lock/Gate | Scope (точный файл/папка) | Конкретная задача (реальные ID из репо) | DoD / Проверка |
|---|---|---|---|---|---|
| GH2-0446 | T1-EASY | OPEN | `data/materials.csv` | Фикс `Audit 22 RT-06`: в строке `3:water` (`materials.csv:5`) прописать `step = step_water` и `impact = water_splash` (сейчас пустые -> `SoundRow::Count`!). | `gen_material_table.py` ×2; `sound_table.h` ссылается на реальные ID. |
| GH2-0447 | T1-EASY | OPEN | `data/materials.csv` | Фикс `Audit 22 §2.3`: в строках `23:acid` (`materials.csv:25`) и `27:fuel` (`materials.csv:29`) прописать корректные `step`/`impact` (`acid_sizzle`, `water_splash`). | `gen_material_table.py` ×2; `tables_fresh` PASS. |
| GH2-0448 | T1-EASY | OPEN | `data/materials.csv` | Проверить все 89 строк `materials.csv`: выставить аккуратные `emissive_e3`/`light_radius_mm` для `18:toxic_gas` и `34:methane` (`60..110`), чтобы газовые облака читались в темноте без HUD (`Audit 19 OP-01`). | `gen_material_table.py` ×2; 0 пересвета. |
| GH2-0449 | T1-EASY | OPEN | `data/materials.csv` | Проверить `hardness` ключевой лестницы `3D-Noita` (`Audit 20 BS-06`): `wallpaper=28`, `plaster=32`, `wood=40`, `parquet=48`, `tin/rust`, `brick=224`, `concrete=256` — 0 случайных провалов или бетонных обоев. | Отчёт верификации лестницы твёрдости. |
| GH2-0450 | T1-EASY | OPEN | `data/materials.csv` | Проверить звуковые привязки `step`/`impact` у всех `rubble_*` (`51..88`) и `glass`/`tread`/`lino`/`soil`, чтобы ни один твёрдый материал не был немым. | `0` немых ходовых материалов; `gen_material_table.py` ×2. |
| GH2-0451 | T2-MED | OPEN | `data/transitions.csv` | Проверить честную химию гермодверей (`AGENTS.md`/`00_CORE_LAW` §4): убедиться, что `door_hermetic` (`21`) имеет честную (медленную, не мгновенную!) реакцию травления с `acid`, а `asphalt`/`plastic`/`rubber`/`glass` стойки в кислотных баках. | `gen_material_table.py` ×2; `core_lock` PASS (`#header` не тронут!). |
| GH2-0452 | T2-MED | OPEN | `data/transitions.csv` | Проверить и довести цепочку кислотного пробоя `S2` (`Audit 20`): `plaster 1.5s`, `rust 1.8s`, `tin 3.0s`, `wood 3.5s`, `concrete->rubble_concrete 5.0s`, `rubble_concrete->air 6.0s` + расход самой кислоты `12..14s`. | Вся лестница `S2` сходится, 0 бесконечного прожига этажа. |
| GH2-0453 | T2-MED | OPEN | `data/transitions.csv` | Проверить газовые и жидкостные комбо `S3`: `methane+fire 0.03s`, `alcohol+fire 0.10s`, `fuel+fire 0.30s`, `blood+acid->toxic_gas 0.70s`, `urine+acid->toxic_gas 1.8s`, `toxic_gas+water->air 2.5s`, `smoke+water->air 1.8s`, `smoke->air 28s`. | `gen_material_table.py` ×2; 0 конфликтов переходов. |
| GH2-0454 | T2-MED | OPEN | `data/transitions.csv` | Добавить реалистичные переходы горения/тления для `burlap`/`wallpaper`/`rubble_wood` при контакте с `fire` и гашение `fire + water -> smoke` без разрушения инвариантов `TR_LONE`. | `gen_material_table.py` ×2; `core_lock` PASS. |
| GH2-0455 | T1-EASY | OPEN | `data/transitions.csv` | Аудит всех 173+ строк `transitions.csv` на недостижимые дубли (`(from, when, by)` повторяется с противоречивым `to`) и битые имена материалов. | `0` дублей и битых материалов. |
| GH2-0456 | T1-EASY | OPEN | `data/lights.csv` | Откалибровать все 18 строк `lights.csv` (шапка ЗАПЕРТА!) на отсутствие кислотного перенасыщения (`lift_beacon_cyan`, `quartz_uv_lamp`, `emergency_red_plafon`) и честный `radius_mm` для `light-grid`. | `gen_light_table.py` ×2; `core_lock` PASS. |
| GH2-0457 | T1-EASY | OPEN | `data/lights.csv` | Добавить 2 новых атмосферных пресета света в хвост `lights.csv` (для будущих этажей/подполий): `candle_warm` (культистская свеча) и `cherenkov_blue` (активная зона `#-2`), не меняя существующие 1..18. | `gen_light_table.py` ×2; `tables_fresh` PASS. |
| GH2-0458 | T1-EASY | OPEN | `data/floors.csv` | Проверить все 15 строк `data/floors.csv` (`note`): убедиться, что у `#-1 metro` и `#-2 reactor` полностью вычищены ложные пометки `"(безопасный сектор)"` и описания соответствуют реальной геометрии после Волны 4. | `gen_floor_table.py` ×2; 0 ложных пометок. |
| GH2-0459 | T2-MED | OPEN | `data/mobs.csv` | Аудит `min_range_m` у всех 68 мобов (НЕ трогая `xp` у `PAUPSINA`/`PANELNIK`/`BETONNIK`/`TVAR`/`JIRNYAK`!): убедиться, что ни у одного `is_ranged == 1` `min_range_m > 4.8 м` (узкие коридоры Хрущей!). | `max(min_range_m) <= 4.8`; `gen_mob_table.py` ×2. |
| GH2-0460 | T2-MED | OPEN | `data/mobs.csv` | Аудит `spawn_weight` и `min_samosbor` всех 68 мобов: проверить `PSEUDOLIFT` (`spawn_weight > 0`, `min_samosbor >= 2`), `BETONOED` (`min_samosbor >= 3`), `CREATOR` (`spawn_weight == 0`, `min_samosbor == 99` не трогать!). | 0 случайных `TRASH` с `min_samosbor >= 4` и `BOSS` с `< 3`. |
| GH2-0461 | T2-MED | OPEN | `data/mobs.csv` | Аудит колонки `loot` у всех 68 мобов: сопоставить специализированных мобов архива/спор/культистов/техников/ликвидаторов с профильными строками `mob_*` в `loot_profiles.csv` (0 битых профилей!). | Все 68 `loot` существуют в `loot_profiles.csv`. |
| GH2-0462 | T2-MED | OPEN | `data/mobs.csv` | Проверить `xp` у остальных 63 мобов (СТРОГО НЕ ТРОГАЯ 5 пинов `suite_rpg.inl`: `PAUPSINA`, `PANELNIK`, `BETONNIK`, `TVAR`, `JIRNYAK`!) — выровнять явные аномалии 5–10× вверх/вниз по тирам `TRASH..BOSS`. | 5 пинов не тронуты; `gen_mob_table.py` ×2. |
| GH2-0463 | T2-MED | OPEN | `data/mobs.csv` | Проверить `speed_mps` и `attack_cd_s` всех 68 мобов: убрать неестественных «телепортов» (`> 6.5 м/с` вне прыгунов) и нулевых по скорости не-турелей; сверить `actions` с `data/actions.csv`. | 0 битых `actions`; `gen_mob_table.py` ×2. |
| GH2-0464 | T1-EASY | OPEN | `data/mobs.csv` | Проверить русские `name_ru` и `note` у всех 68 мобов: 0 опечаток, 0 англицизмов/кодовых тегов в `name_ru`, чистая кодировка UTF-8 LF. | `gen_mob_table.py` ×2; `csv_columns` PASS. |
| GH2-0465 | T1-EASY | OPEN | `data/anomalies.csv`, `data/networks.csv`, `data/program_dice.csv` | Санитарный аудит малых открытых таблиц (`anomalies.csv` 7 строк, `networks.csv` 4 строки, `program_dice.csv` 2 строки): проверить валидность ссылок материалов и отсутствие дрейфа генераторов. | `tables_fresh` PASS; отчёт сдан в L1. |

---

### §8. `assets/lore/bloknet_board.tsv` и `assets/lore/bloknet_feed.tsv` — Блокнет без вранья и дефицита этажей (`GH2-0466 .. GH2-0490`)

> **Критичные факты `Audit 22 RT-09`:**
> - Тред `8207` (`ПОДСТ-13`) **лжёт** про «тонкую штукатурку» на `#13 Подстанции` (в `substation_gen.cpp:473-478` там `rust + tin` + `AcidBarrel`!).
> - Дефицитные этажи: **`#1` (1 тред), `#14` (2), `#-2` (2), `#-1` (3), `#2` (3), `#15` (3)**.
> - Переспамленные из-за случайных `#N` в ответах: `#4` (11), `#6` (10), `#8` (9).

| ID | Tier | Lock/Gate | Scope (точный файл/папка) | Конкретная задача (реальные ID из репо) | DoD / Проверка |
|---|---|---|---|---|---|
| GH2-0466 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | ФИКС ЛЖИ (`Audit 22 RT-09`): переписать тред `8207` (`ПОДСТ-13`) — заменить ложную «штукатурку» на честную наводку про ржавую переборку/жесть (`rust + tin`) и кислотные канистры у масляных ванн. | Синхронно с `substation_gen.cpp:473-478`; валидный TSV. |
| GH2-0467 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Вычистить противоречия лора `BL-01..BL-06` (`Audit 19`): убрать упоминания «ПОДВАЛ» как отдельного этажа, «кв. 412» на `#9 Оранжерее` и жилых квартир на `#5 Блейме`. | 0 ложных адресов в `bloknet_board.tsv`. |
| GH2-0468 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Вычистить случайные кросс-ссылки `#4`/`#6`/`#8` из ответов чужих тредов (чтобы `thread_matches_floor` не спамил `#4` одиннадцатью чужими ветками!). | Симуляция `thread_matches_floor`: у `#4` 4–6 профильных тредов. |
| GH2-0469 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Закрыть дефицит `#1 Ствола` (сейчас всего 1 тред `8560`!): дописать 3 атмосферных треда с ответами (газовые аквариумы за стеклом, низкие трубы, кислотный обход `S2`, наводка на кессонный схрон). | У `#1` >= 4 профильных тредов; валидный TSV. |
| GH2-0470 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Закрыть дефицит `#14 Базара` (сейчас 2 треда!): дописать 3 треда (торговые ярусы 0..4, лавка токаря, контрабандный тайник `S1`, обмен бумажных схем `BS-03`). | У `#14` >= 5 тредов; 0 лжи про станции. |
| GH2-0471 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Закрыть дефицит `#-2 Реактора` (сейчас 2 треда!): дописать 3 треда (БЩУ и сейф `reactor_core_safe`, кольцевой ров кислоты, элитный расчёт ликвидаторов, слухи о Дарах Шва). | У `#-2` >= 5 тредов; без упоминания «безопасный сектор». |
| GH2-0472 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Закрыть дефицит `#-1 Метро` (сейчас 3 треда!): дописать 2 треда (вагоны-бункеры, путевые ниши `S1a/S1b`, завалы тоннелей и блокпост станции). | У `#-1` >= 5 тредов; валидный TSV. |
| GH2-0473 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Закрыть дефицит `#2 Депо` (сейчас 3 треда!): дописать 2 треда (плёнка солярки по воде в смотровых канавах, кран-балки `S4`, наводка на `note_depot_dead_drop`). | У `#2` >= 5 тредов. |
| GH2-0474 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Закрыть дефицит `#15 Скотобойни` (сейчас 3 треда!): дописать 2 треда (предупреждение `blood + acid -> toxic_gas`, спасительные бочки воды, холодильные камеры). | У `#15` >= 5 тредов. |
| GH2-0475 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Добавить 2 треда для `#12 Санчасти` с чёткими наводками на `S1`/`S2` (аптечный склад за ржавчиной, бокс №2 `note_infirmary_box2`, вспышка спирта в автоклавной). | Синхронно с реальной геометрией `#12`. |
| GH2-0476 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Добавить 2 треда для `#13 Подстанции` (кабельное подполье `S3` с люками, диспетчерская галерея, лог дуги `note_substation_arc_log`). | 0 упоминаний ложной штукатурки на `#13`. |
| GH2-0477 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Добавить тред с наводкой на `note_khrushi_stair_stash` (`#6`) и диегетическим советом стучать ломом по свежей штукатурке `S1` (`BS-01`). | Синхронно с `#6` и `items.csv`. |
| GH2-0478 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Добавить тред с наводкой на `note_boiler_valve_sabotage` (`#7 Котельная`) и предупреждением про облака метана под сводами. | Синхронно с `#7`. |
| GH2-0479 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Добавить тред с наводкой на `note_archive_missing_shift` (`#8 Архив`) и про пожарную опасность деревянных стеллажных каньонов + подполье `S3`. | Синхронно с `#8`. |
| GH2-0480 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Добавить тред с наводкой на `note_collector_acid_bypass` (`#3 Коллектор`) и про подвесные кислотные отстойники над патрулями (`S4`). | Синхронно с `#3`. |
| GH2-0481 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Добавить тред с наводкой на `note_hydro_quarantine_order` (`#9 Гидропоника`) и про 3 разных купола НИИ. | Синхронно с `#9`. |
| GH2-0482 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Добавить треды с наводками на `note_padic_cult_chalk` (`#4 Падик`) и `note_blame_relay_cipher` (`#5 Блейм`) + приметы `PSEUDOLIFT`. | Все 10 `note_*` имеют наводки в Блокнете! |
| GH2-0483 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Добавить тред-обсуждение «Даров Шва» (`seam_heart_clamp`, `veretar_lens`, `copper_anchor_belt`) — живой спор сталкеров, стоит ли рассудок такой силы. | Валидный TSV, колонки без сдвига табов. |
| GH2-0484 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv` | Добавить тред «Памятка по 4-цветным магистралям лифтов и игре в кости в герме» (`BS-02` + `BS-04`) без мета-жаргона. | Валидный TSV, UTF-8 LF. |
| GH2-0485 | T1-EASY | OPEN | `assets/lore/bloknet_feed.tsv` | Вычистить противоречия и опечатки в `bloknet_feed.tsv` (127 строк), проверить точное число таб-колонок в каждой строке. | Скрипт TSV-валидации: `0` битых строк. |
| GH2-0486 | T1-EASY | OPEN | `assets/lore/bloknet_feed.tsv` | Дописать 15 коротких сводок «Вести сектора / ЖЭК / ГУСЛ» для `#1`, `#12`, `#13`, `#14`, `#15`, `#-1`, `#-2` (про аварии, карантины, торги и смену караулов). | +15 валидных строк в `bloknet_feed.tsv`. |
| GH2-0487 | T1-EASY | OPEN | `assets/lore/bloknet_feed.tsv` | Дописать 10 коротких объявлений чёрного рынка и барахолки (скупка бумажных схем `track_diagram_scrap`/`relay_diagram`, обмен фильтров ИП-4 и спирта, `BS-03`). | +10 валидных строк; 0 противоречий ценам. |
| GH2-0488 | T1-EASY | OPEN | `assets/lore/bloknet_feed.tsv` | Дописать 10 тревожных сводок о Самосборе, некрологов пропавших обходчиков и предупреждений о `PSEUDOLIFT` (`BS-09`/`BS-10`). | +10 валидных строк в `bloknet_feed.tsv`. |
| GH2-0489 | T1-EASY | OPEN | `assets/lore/bloknet_feed.tsv` | Дописать 10 «странных / ПСИ-помех» сообщений в ленту Блокнета (отголоски Шва, сбитые даты календаря, обрывки радиоперехвата с `#-2`). | +10 валидных строк; живой советский хоррор. |
| GH2-0490 | T1-EASY | OPEN | `assets/lore/bloknet_board.tsv`, `assets/lore/bloknet_feed.tsv` | Финальный python-аудит обоих TSV: ровно N колонок в каждой строке, уникальные ID тредов, 0 `\r`, баланс тредов по всем 15 этажам (`min >= 4`). | Отчёт распределения по 15 этажам сдан в L1. |

---

## ЧАСТЬ Б. POST-`П4а` ОЧЕРЕДЬ (`POST-P4A`: `GH2-0491 .. GH2-0550` — 60 задач)

> **🔴 ЗАМОРОЗКА ЖИРНЯКА (`П3 → П4а`, `marko-wave-2026-12-15.md:74-77`):**
> **НЕ БРАТЬ НИ ОДНУ ЗАДАЧУ НИЖЕ (`GH2-0491 .. GH2-0550`), ПОКА ЖИРНЯК НЕ ВОЛЬЁТ `П3 → П4а` В `origin/main`!**
> После разморозки `data/items.csv`, `data/props.csv` и `data/weapons_ranged.csv` (появление `proj_g`) эти 60 задач отдаются волне Hydrogen + Neon и закрывают `H-1`, `H-3` и критичные `Audit 22 RT-01 / RT-05 / RT-14`.

### §9. `data/items.csv` — Фиксы `Audit 22` (ИП-4 на `sense`, уценка 10 записок и 12 чертежей) (`GH2-0491 .. GH2-0510`)

| ID | Tier | Lock/Gate | Scope (точный файл/папка) | Конкретная задача (реальные ID из репо) | DoD / Проверка |
|---|---|---|---|---|---|
| GH2-0491 | T2-MED | POST-P4A | `data/items.csv` | ФИКС `Audit 22 RT-01` (P0!): в `ip4_gasmask` (`items.csv:197`) перенести `equip_slot` с `grasp` на **`sense`** (слот ГОЛОВА `FormRole::Sense`) и выставить `resist_chemistry = 70`. | `gen_item_table.py` ×2; ИП-4 садится в слот `ГОЛОВА` без ошибки генератора. |
| GH2-0492 | T2-MED | POST-P4A | `data/items.csv` | Проверить все остальные головные СИЗ, каски, респираторы и очки в `data/items.csv`: перевести на `equip_slot = sense` (НЕ `head`!) с адекватным `resist_chemistry`/`resist_kinetic`. | `gen_item_table.py` ×2; 0 значений `head`/`arm`/`torso`. |
| GH2-0493 | T1-EASY | POST-P4A | `data/items.csv` | ФИКС `Audit 22 RT-05` (P0!): уценить `note_depot_dead_drop` (`900 -> 45 ₽`) и `note_collector_acid_bypass` (`1050 -> 50 ₽`), чтобы они физически выпадали в `Band 0` на `#2` и `#3`. | `value_rub <= 65`; симуляция `loot_roll` > 0% на `#2/#3`. |
| GH2-0494 | T1-EASY | POST-P4A | `data/items.csv` | ФИКС `Audit 22 RT-05` (P0!): уценить `note_blame_relay_cipher` (`2650 -> 60 ₽`) и `note_archive_missing_shift` (`1950 -> 55 ₽`), чтобы бумага не стоила дороже Даров Шва и падала на `#5/#8`. | `value_rub <= 65`; `gen_item_table.py` ×2. |
| GH2-0495 | T1-EASY | POST-P4A | `data/items.csv` | ФИКС `Audit 22 RT-05`: проверить и выровнять `value_rub` остальных 6 записок (`note_khrushi_stair_stash`, `note_boiler_valve_sabotage`, `note_hydro_quarantine_order`, `note_infirmary_box2`, `note_substation_arc_log`, `note_padic_cult_chalk`) в вилке `25–65 ₽` при `mass_g = 20`. | Все 10 `note_*` стоят `25..65 ₽` и весят `15..25 г`. |
| GH2-0496 | T1-EASY | POST-P4A | `data/items.csv` | ФИКС `Audit 22 §2.3 / RT-14`: уценить дорогие `unlock_item` чертежи №1 (`blueprint_t2_folder` `1450->420 ₽`, `blueprint_t3_folder` `3500->950 ₽`, `weapon_blueprint_t2` `1950->520 ₽`), чтобы они падали в профильных ящиках и сейфах. | `gen_item_table.py` ×2; 0 битых ссылок крафта. |
| GH2-0497 | T1-EASY | POST-P4A | `data/items.csv` | Уценить дорогие `unlock_item` №2 (`chernobog_cell_map` `2200->620 ₽`, `chernobog_redacted_central_note` `3200->850 ₽`, `void_archive_warrant` `2800->760 ₽`). | `gen_item_table.py` ×2; симуляция дропа > 0%. |
| GH2-0498 | T1-EASY | POST-P4A | `data/items.csv` | Уценить дорогие `unlock_item` №3 (`gusl_index_page` `1850->480 ₽`, `track_diagram_scrap` `1650->360 ₽`, `lift_scheme` `1450->340 ₽`). | `gen_item_table.py` ×2. |
| GH2-0499 | T1-EASY | POST-P4A | `data/items.csv` | Уценить дорогие `unlock_item` №4 (`relay_diagram` `1150->290 ₽`, `valve_tag` `820->220 ₽`, `strange_clot` `500->180 ₽`). | Все 12 `unlock_item` досягаемы без софтлока экономики. |
| GH2-0500 | T1-EASY | POST-P4A | `data/items.csv` | Проверить 3 «Дара Шва» (`seam_heart_clamp`, `veretar_lens`, `copper_anchor_belt` — `items.csv:483-485`): подтвердить `equip_slot` (`core`/`sense`/`core`), `mass_g`, `value_rub` и `spawn_w_milli > 0`. | `gen_item_table.py` ×2; 0 регрессий слотов `FormRole`. |
| GH2-0501 | T1-EASY | POST-P4A | `data/items.csv` | Фикс `marko-wave-2026-12-15.md:46-47`: исправить `carry` позу у `shmk_disposable` (с двуручной `ready` на одноручный пакетный/медицинский хват `med_hold` или `tool_hold`). | `shmk_disposable` держится одной рукой. |
| GH2-0502 | T1-EASY | POST-P4A | `data/items.csv` | Фикс `marko-wave-2026-12-15.md:47`: исправить `carry` позу у `bread` (и смежной еды на `bottle_hold`) на корректную позу еды/буханки. | `gen_item_table.py` ×2; визуально корректный хват. |
| GH2-0503 | T1-EASY | POST-P4A | `data/items.csv` | Фикс `marko-wave-2026-12-15.md:48-49` и `H-1.3`: выставить `ruble` `mass_g = 0` (было `1 г` -> 65.5 кг за стек 65535!), сохранив `stack_declared == stack_max`. | `ruble.mass_g == 0`; `gen_item_table.py` ×2. |
| GH2-0504 | T1-EASY | POST-P4A | `data/items.csv` | Фикс `H-1.3`: выставить `psi_dust` `mass_g = 35` и прогнать скрипт по всем 484 строкам — 0 физических `MISC`/`MEDICINE`/`FOOD`/`TOOL`/`NOTE` с `mass_g == 0` (0 разрешено только `ruble` и `psi_*` умениям). | Скрипт проверки `mass_g`: `0` аномалий. |
| GH2-0505 | T1-EASY | POST-P4A | `data/items.csv` | Фикс мёртвой медицины (`Audit 19 §2.4C`): проверить и выставить живые `mass_g > 0` и `effects` для `psi_stabilizer`, `calm_brew`, `antidep`, `painkiller_pack`, `antiemetic`, `istotit_candle`. | Все 6 медпредметов реально лечат/снимают симптомы; 0 новых строк `effects.csv`. |
| GH2-0506 | T1-EASY | POST-P4A | `data/items.csv` | Сократить рутинное `use_ms` еды и питья примерно в 2× (не трогая `craft_*` у `DRINK` и не ломая пин `water` в `suite_craft.inl:265`!). | `suite_craft.inl:265` PASS; приём пищи без унылого ожидания. |
| GH2-0507 | T1-EASY | POST-P4A | `data/items.csv` | Фикс `H-1.3`: проверить `value_rub == 0` по всем 484 строкам (разрешено только квестовым ключам `key_tutorial_apartment`/`tut_cafe_key` и `bleached_document`/`sand_spoiled_ration`). | `0` случайных бесплатных предметов. |
| GH2-0508 | T1-EASY | POST-P4A | `data/items.csv` | Вычистить ложные подсказки клавиш `[E]` / `[R]` из `desc_ru` всех 484 предметов (в игре взаимодействие `[F]`, реальные бинды показывает UI). | `batch_search` по `items.csv`: `0` ложных `[E]`/`[R]`. |
| GH2-0509 | T1-EASY | POST-P4A | `data/items.csv` | Проверить `stack_declared == stack_max` (где `stack_declared` не пуст) и отсутствие пустых/нулевых `prop` ссылок на всех 484 строках `items.csv`. | `gen_item_table.py` ×2 без ошибок. |
| GH2-0510 | T1-EASY | POST-P4A | `data/items.csv` | Перепривязать оставшиеся предметы с оранжевым `bundle` на реальные 3D-модели `props.csv` (`food_can`, `ration_pack`, `medkit_box`, `dossier_folder`, `paper_doc`, `reagent_sack`, `oil_tin`, `sealed_package`). | Число ссылок на `bundle` сокращено до минимума. |

---

### §10. `data/items.csv` — Поток `H-1` (Ребаланс цен 19 патронов, топ-оружия и брони) (`GH2-0511 .. GH2-0530`)

| ID | Tier | Lock/Gate | Scope (точный файл/папка) | Конкретная задача (реальные ID из репо) | DoD / Проверка |
|---|---|---|---|---|---|
| GH2-0511 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.1`: снизить цену `ammo_belt` (`140 -> 22 ₽`) и `ammo_energy` (`300 -> 75 ₽`), убрав банкротство за 3 секунды стрельбы (`Q-X9-60`). | `ammo_belt == 22`, `ammo_energy == 75`; `gen_item_table.py` ×2. |
| GH2-0512 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.1`: выровнять спецбоеприпасы `ammo_foam_6p10` (`190 -> 85 ₽`) и `ammo_vog_25` (`140 -> 90 ₽`). | Точные значения в `items.csv`; `gen_item_table.py` ×2. |
| GH2-0513 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.1`: снизить `napalm_mix` (`120 -> 55 ₽`) и `ammo_fuel` (`70 -> 35 ₽`), чтобы огнемёт не сжигал экономику этажа. | Точные значения; `gen_item_table.py` ×2. |
| GH2-0514 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.1`: снизить `ammo_12g_chemical` (`90 -> 42 ₽`), `rifle_bolt_pack` (`85 -> 38 ₽`), `ammo_harpoon` (`60 -> 28 ₽`). | Точные значения; `gen_item_table.py` ×2. |
| GH2-0515 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.1`: сверить остальные 10 калибров `AMMO` (`ammo_9mm=3`, `ammo_762tt=10`, `ammo_nagant=12`, `ammo_shells=12`, `ammo_762=18`, `ammo_12g_slug=28`, `ammo_12g_incendiary=40`) по формуле `Q-X9-60`. | Все 19 `AMMO` укладываются в формулу без выбросов. |
| GH2-0516 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.2` + `Audit 22 RT-14`: сжать цену `gravity_beam_emitter` (`500000 -> 48000 ₽`) и `granit4u_belt_shotgun` (`220000 -> 28000 ₽`), делая крафт T3 реальным. | Точные значения; `gen_item_table.py` + `gen_craft_table.py` ×2. |
| GH2-0517 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.2`: сжать `bau69` (`180000 -> 26000 ₽`), `ato41_atomic_flamer` (`150000 -> 24000 ₽`), `grn420_gravizhernov` (`140000 -> 22000 ₽`). | Точные значения; `gen_item_table.py` ×2. |
| GH2-0518 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.2`: сжать `ptrs_liquidator` (`70000 -> 18000 ₽`), `gauss` (`60000 -> 17500 ₽`), `tanev_svt40` (`60000 -> 14500 ₽`). | Точные значения; `gen_item_table.py` ×2. |
| GH2-0519 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.2`: сжать `plasma` (`45000 -> 13500 ₽`) и `losyash_rifle` (`45000 -> 12500 ₽`). | Точные значения; `gen_item_table.py` ×2. |
| GH2-0520 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.2`: линейно сжать цены всех `psi_*` умений (`26000..76000 -> 9000..24000 ₽`), сохранив `mass_g = 0` до закрытия Д1б. | Все `psi_*` в вилке `9000..24000 ₽`. |
| GH2-0521 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.2`: поднять цены брони `armor_light` (`500 -> 900 ₽`), `armor_medium` (`1200 -> 2400 ₽`), `armor_cultist` (`2000 -> 3400 ₽`). | Броня отражает свой защитный тир. |
| GH2-0522 | T1-EASY | POST-P4A | `data/items.csv` | `H-1.2`: поднять цены топ-брони `armor_heavy` (`3000 -> 6800 ₽`) и `armor_liquidator` (`4500 -> 9800 ₽`) — строго дороже базового `ak47` (`5500 ₽`). | `armor_heavy > ak47`, `armor_liquidator >= 1.75 * ak47`. |
| GH2-0523 | T1-EASY | POST-P4A | `data/items.csv` | Проверить ценовую лестницу всего холодного оружия (`MELEE`): от `knife`/`rebar` к `crowbar`/`axe`/`sledgehammer`/`chainsaw` (без инверсии цены/урона). | Монотонная лестница цен `MELEE`. |
| GH2-0524 | T1-EASY | POST-P4A | `data/items.csv` | Проверить ценовую лестницу еды, воды и медицины (`FOOD`/`DRINK`/`MEDICINE`): фильтр ИП-4 и медкит дороже консервов, 0 бесплатных супер-лечилок. | Отчёт вилки цен; `gen_item_table.py` ×2. |
| GH2-0525 | T1-EASY | POST-P4A | `data/items.csv` | Проверить `value_rub / mass_g` у всех 484 предметов на отсутствие эксплойта «лёгкий мусор стоит как автомат» (кроме реальных артефактов/схем). | Топ-20 по `₽/кг` осмыслен и проверен. |
| GH2-0526 | T1-EASY | POST-P4A | `data/items.csv` | Проверить `spawn_w_milli > 0` у всех 10 `note_*`, всех 18 `unlock_item` крафта и всех 3 «Даров Шва» после ребаланса цен. | `0` предметов прогрессии с `spawn_w_milli == 0`. |
| GH2-0527 | T2-MED | POST-P4A | `data/items.csv` | Прогнать симуляцию `craft_cost` после уценки топ-стволов (`GH2-0516..0519`): убедиться, что `gravity_beam_emitter` и `bau69` требуют адекватного, а не миллионного скрапа (`RT-14`). | `craft_cost <= 2.5 * value_rub`, 0 дюпов разбора. |
| GH2-0528 | T1-EASY | POST-P4A | `data/props.csv` | Фикс `marko-wave-2026-12-15.md:48-49` (под `П3` Ш3а физику масс!): проверить `mass_g` всех 120 строк `data/props.csv` — убрать нули/миллиграммы у тяжёлых шкафов, станков, бочек, батарей, мебели. | Реалистичная физическая масса `mass_g` у всех 120 пропов; `gen_prop_table.py` ×2. |
| GH2-0529 | T2-MED | POST-P4A | `data/weapons_ranged.csv` | Задача Жирняка (`marko-wave-2026-12-15.md:67-68`): после появления колонки `proj_g` (масса пули в граммах) в `П3` Ш3а — заполнить реалистичные баллистические `proj_g` для всех 44 стволов (`9×18 = 6г`, `7.62×39 = 8г`, `12g = 32г`, `14.5 = 64г` и т.д.). | Все 44 `proj_g > 0` и физически точны; `gen_ranged_table.py` ×2. |
| GH2-0530 | T1-EASY | POST-P4A | `data/weapons_melee.csv` | Проверить `knockback`, `range_m`, `cooldown_s` всех 26 строк `weapons_melee.csv` после внедрения `impulse_at` в `П3` Ш3а (тяжёлая `sledgehammer` > `crowbar` > `knife`). | `gen_weapon_table.py` ×2; монотонная физика отдачи. |

---

### §11. `data/items.csv` — Поток `H-3` (Чистка `name_en`, синхронизация цифр урона в `desc_ru`, полировка текстов) (`GH2-0531 .. GH2-0550`)

| ID | Tier | Lock/Gate | Scope (точный файл/папка) | Конкретная задача (реальные ID из репо) | DoD / Проверка |
|---|---|---|---|---|---|
| GH2-0531 | T1-EASY | POST-P4A | `data/items.csv` | `H-3`: исправить `pushkin_shotgun` (`items.csv:310`) `name_en`: `Gun "Pushkin"` -> `Pushkin Shotgun` (убрать кавычки и корявое `Gun`). | `gen_item_table.py` ×2. |
| GH2-0532 | T1-EASY | POST-P4A | `data/items.csv` | `H-3`: прогнать скрипт по всем 484 `name_en` на не-ASCII символы (кириллица, «ёлочки», длинные тире) и вычистить 100% находок. | `0` не-ASCII символов во всех 484 `name_en`. |
| GH2-0533 | T1-EASY | POST-P4A | `data/items.csv` | `H-3`: вычистить лишние вложенные кавычки `""...""` и шаблоны `Gun "..."` / `Rifle "..."` в `name_en` всего оружия (`WEAPON`). | Чистые английские названия оружия для Steam. |
| GH2-0534 | T1-EASY | POST-P4A | `data/items.csv` | `H-3`: заменить прямые кальки/русизмы в `name_en` (`Fraction`, `Prikaz`, `Talon`, `Zhek`, `Hrush`, `Khrush`, `Kasha`, `Samogon`) на идиоматичный английский (`Faction`, `Order`, `Ration Coupon`, `Housing Office`, `Porridge`, `Moonshine`). | 0 русизмов-калек в `name_en`. |
| GH2-0535 | T1-EASY | POST-P4A | `data/items.csv` | `H-3`: проверить все `name_en` короче 3 символов или пустые — дописать полноценные названия. | `min(len(name_en)) >= 3` по всем 484 строкам. |
| GH2-0536 | T1-EASY | POST-P4A | `data/items.csv` | `H-3`: сверить ВСЕ числовые упоминания урона (`"Урон N"`, `"NxM"`) в `desc_ru` огнестрела (строки 1..240 `items.csv`) с реальными `dmg`/`pellets` из `data/weapons_ranged.csv`. | `0` расхождений `desc_ru` против `weapons_ranged.csv`. |
| GH2-0537 | T1-EASY | POST-P4A | `data/items.csv` | `H-3`: сверить ВСЕ числовые упоминания урона в `desc_ru` огнестрела (строки 241..484 `items.csv`, включая `harpoon_gun`, `pushkin_shotgun`, `tanev_svt40`) с `data/weapons_ranged.csv`. | `0` расхождений `desc_ru` против `weapons_ranged.csv`. |
| GH2-0538 | T1-EASY | POST-P4A | `data/items.csv` | `H-3`: сверить ВСЕ числовые упоминания урона/прочности в `desc_ru` холодного оружия с `data/weapons_melee.csv`. | `0` расхождений `desc_ru` против `weapons_melee.csv`. |
| GH2-0539 | T1-EASY | POST-P4A | `data/items.csv` | Сверить описания защиты в `desc_ru` всей брони (`ARMOR`) и СИЗ с реальными колонками `resist_*` в `items.csv` (включая `ip4_gasmask` и `copper_anchor_belt`). | `0` ложных обещаний защиты в описаниях. |
| GH2-0540 | T1-EASY | POST-P4A | `data/items.csv` | Сверить описания 3 «Даров Шва» (`seam_heart_clamp`, `veretar_lens`, `copper_anchor_belt`) с их реальными эффектами `effects.csv` (чтобы игрок видел и бонус, и точную цену). | 100% соответствие текста и эффектов. |
| GH2-0541 | T1-EASY | POST-P4A | `data/items.csv` | Улучшить `desc_ru` всех 10 записок `note_*` — сделать тексты короткими, атмосферными и содержащими реальный ключ-подсказку к этажу (`BS-03`). | Все 10 `note_*` информативны и правдивы. |
| GH2-0542 | T1-EASY | POST-P4A | `data/items.csv` | Улучшить `desc_ru` всех 18 `unlock_item` чертежей — явно указать в живом стиле, что открывает схема и на каком станке собирается. | Все 18 описаний синхронны с `craft_recipes.csv`. |
| GH2-0543 | T1-EASY | POST-P4A | `data/items.csv` | Проверить `desc_ru` всех `MEDICINE` и `FOOD`/`DRINK` (строки 1..484) на соответствие реальным `effects`/`use_a` (убрать пустые или неверные обещания «лечит ПСИ» там, где `effects` пуст). | `0` ложных медицинских описаний. |
| GH2-0544 | T1-EASY | POST-P4A | `data/items.csv` | Проверить `desc_ru` всех `AMMO`: явно указать совместимые калибры/типы оружия в живом стиле, чтобы игрок не гадал, какие патроны идут в `ak47`/`ptrs_liquidator`/`granit4u`. | Все 19 `AMMO` имеют точный калибр в `desc_ru`. |
| GH2-0545 | T1-EASY | POST-P4A | `data/items.csv` | Проверить `name_ru` всех 484 предметов на опечатки, смешение регистра и случайные англицизмы (советский ГОСТ/бытовой стиль 1980-х). | `0` опечаток и мусорных тегов. |
| GH2-0546 | T1-EASY | POST-P4A | `data/items.csv` | Проверить отсутствие буквальных `\r\n` внутри ячеек, оборванных кавычек, `TODO`/`FIXME`/`TBD` и UTF-8 BOM по всем 484 строкам `items.csv`. | Скрипт выдаёт `0` дефектов формата. |
| GH2-0547 | T1-EASY | POST-P4A | `data/items.csv` | Проверить все `effects` ссылки в `items.csv` против `data/effects.csv` (особенно после перековок Шарда 02 §6!). | `0` битых `effects` ID. |
| GH2-0548 | T1-EASY | POST-P4A | `data/items.csv` | Проверить все `action` и `equip_slot` ссылки в `items.csv` против `data/actions.csv` и `FormRole::{grasp,rigid,sense,core}`. | `0` невалидных `action`/`equip_slot`. |
| GH2-0549 | T1-EASY | POST-P4A | `data/items.csv` | Двойной прогон всех связанных генераторов (`gen_item_table.py`, `gen_craft_table.py`, `gen_weapon_table.py`, `gen_ranged_table.py`, `gen_sound_cue_table.py`) с проверкой побайтного SHA-256 паритета. | 2 прогона = 0 байт дрейфа. |
| GH2-0550 | T2-MED | POST-P4A | `data/items.csv` | Итоговый приёмочный скрипт-аудит всей волны `POST-P4A` (`H-1 + H-3 + Audit 22`): проверка всех инвариантов (`ammo_belt==22`, `ammo_energy==75`, `gravity_beam_emitter==48000`, `armor_liquidator==9800`, `ip4_gasmask==sense`, `ruble.mass_g==0`, `note_* <= 65`, `water` пин) + 5 CMake-гейтов. | Все 5 гейтов (`core_lock`, `ladder`, `csv_columns`, `source_rules`, `tables_fresh`) PASS! |
