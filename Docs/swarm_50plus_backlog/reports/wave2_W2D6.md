# ВОЛНА 2 · ОТЧЁТ СЛОТА W2D6 — data-misc-quests-materials-sounds

База: `origin/main` на `a81d596` (перед работой). Слот: W2D6, тир T2-MED.
Скоуп: `data/quests.csv` (GH2-0310), `data/materials.csv` (GH2-0707..0709), `data/sounds.csv` (GH2-0748, READ-ONLY).

| TICKET | FILES | VERIFIED | NOTES |
|---|---|---|---|
| GH2-0707 | `data/materials.csv` | `gen_material_table.py` ×2 sha256 идентичен (`dc3c8fc1…`, `8b278232…`, `6f9b0f65…`, `12131f1b…`); `gen_sound_table.py` ×2 — снова пишет 42 звука; `core_lock` PASS files=1463; `csv_columns` PASS 30/42; `source_rules` PASS files=559; `tables_fresh` PASS (exit 0) | Требуемая тикетом связка `water: step=step_water, impact=water_splash` уже стояла в git (`66029ad`, GH2-0446) — но она ЗАПРЕЩЕНА стеной ядра, см. Core RFC-1 ниже. Привёл строку к закону: у `liquid` пустые `step` и `impact`. Вердикт: TICKET_CONFLICTS_CORE_WALL (не ALREADY_DONE: связка из `66029ad` держать нельзя — она красила базу). |
| GH2-0708 | `data/materials.csv` | те же прогоны | Аналогично: `acid: step=acid_sizzle, impact=water_splash` стояла с `66029ad` и запрещена валидатором (`gen_sound_table.py:266-271`). Очищено. |
| GH2-0709 | `data/materials.csv` | те же прогоны; после правки у всех `phase=liquid` пустые `step`/`impact` (обратно тикету «0 пустых impact у liquid» — см. RFC-1) | `urine` 22, `blood` 25, `fuel` 27, `alcohol` 35, `napalm` 36 — та же связка из `66029ad`, та же стена. `fuel` сохранил `blast_sound=blast` (обязателен при `blast_g_per_kg=0.94`, `gen_sound_table.py:255-263`). |
| GH2-0310 | — (правок нет) | `grep fetch_\|contraband data/dialogue_nodes.csv` — 0 вхождений: конфликтов `id` нет; `data/quests.csv` на `a81d596` содержит единственную строку `fetch_need` | **BLOCKED, Core RFC-2.** Строку `fetch_contraband` добавить некуда: генератор принимает единственный `source=need` и запрещает вторую строку с ним. Обход запрещён (`tools/` — класс core). |
| GH2-0748 | — (READ-ONLY, правок нет) | скрипт-аудит `data/sounds.csv` (42 строки): цепочка тикета `soil 52 < lino 54 < concrete 58 < tread 66 < glass 73 < shot 125 < blast 158` монотонна; выстрелы 125/133/136/134/137 растут с массой заряда; все `life_ms` > 0; `level_db` ∈ (0; 194]; `ref_j` только у 4 строк (`blast` 460240, `body_fall` 690, `water_splash` 690, `can_clatter` 5), все > 0; ссылок `file` 222, все 222 WAV на диске в `data/sounds/`, сирот 0, пустых/битых ссылок 0 | Аномалий параметров нет. Отдельное замечание: note строки `step_water` — «жидкость ждёт бинда в materials.csv» — противоречит закону генератора (RFC-1); строку note предлагаю снять хозяину звуков (sounds.csv в этом слоте read-only). |

## Core RFC-1: дверь «шаг/плеск в текучем» (блокирует GH2-0707..0709 и красил базу)

- **Стена:** `tools/gen_sound_table.py:49-50` — «У каждого твёрдого вещества [step] обязан быть, у текучего — пуст (подошве не на что встать)»; `tools/gen_sound_table.py:52-53` — «[impact] у твёрдого обязателен, у текучего пуст (сквозь текучее тело не бьётся)»; проверка — `tools/gen_sound_table.py:266-271` (обе смерти на не-solid).
- **Замер:** на `a81d596` `python3 tools/gen_sound_table.py` умирает: `materials.csv water: phase liquid names step 'step_water' — подошве не на что встать` (exit 1) — гейт `tables_fresh` на `main` красный с коммита `66029ad` (2026-12-16, тронут только CSV, таблица не перегенерировалась). После очистки `step`/`impact` у 7 жидкостей — все гейты PASS.
- **Суть:** желаемый эффект («шаги в лужах», «всплеск падения тела/бочки») не выражается словом `step`/`impact` — по закону это звук входа тела В текучее, а не шага ПО веществу. Кандидат в форму: шум из физики погружения (пересечение тела с текучим → шумовое поле, ЗВ1/`noise`), колонок у текучего не нужно. Строки `sounds.csv:step_water` и `water_splash` остаются контентом вперёд использования.

## Core RFC-2: квесты сверх `source=need` (блокирует GH2-0302..0310)

- **Стена:** `tools/gen_quest_table.py:33` — `SOURCES = {"need": "kQuestFromNeed"}` (любой иной `source` — смерть); `tools/gen_quest_table.py:76-79` — вторая строка с тем же `source` умирает («a selector column with its reader comes first»).
- **Читатель:** `src/game/desire.cpp:216` — `row.quest = kQuestFromNeed;` — единственный писатель квеста, источник `need` (десира заказчика), исполнение судит `conditions.csv` (`desire.cpp:101`).
- **Суть:** `fetch_contraband` (и весь ряд GH2-0302..0309) не ложится строкой без core-расширения: нужен второй источник заполнения (поручение фракции/контрабандный канал `Wild`) с колонкой-селектором и своим читателем. Конфликтов `id` с `dialogue_nodes.csv` нет — когда дверь откроют, строка ляжет без конфликтов.
