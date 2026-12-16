# Слот D4 · волна 1 · quests+materials+misc-data (GH2-0303..0309, GH2-0446..0466), 2026-12-16

Метод: сверка каждого тикета с текущим файлом и историей git (правило «Нет воды и фантомов»).
База вердиктов: `origin/main` `13be0f7`. Гейты на момент отчёта: `core_lock` PASS (files=1463, rules=25),
`source_rules` PASS (files=559), `csv_columns` PASS (30/42, 284 колонки), `ladder` PASS (files=471, из отчёта F6).

## Сводка вердиктов

| Тикет | Вердикт | Доказательство |
|---|---|---|
| GH2-0303..0309 | BLOCKED (Core RFC-2, W2D6) | см. §RFC ниже |
| GH2-0446 | ALREADY_DONE (`66029ad`, закон — `2a0ec68`) | `data/materials.csv:5` water step/impact были вписаны; `gen_sound_table.py` отверг: «подошве не на что встать»; `2a0ec68` вернул жидкостям пустые step/impact |
| GH2-0447 | ALREADY_DONE (`66029ad` → откат `2a0ec68`) | acid/fuel: то же — жидкость не носит step/impact по закону `gen_sound_table.py` |
| GH2-0448 | ALREADY_DONE (`e973077`) | toxic_gas `emissive_e3=105`, methane `emissive_e3=75` — оба в диапазоне 60..110, radius 0, note строк это фиксируют |
| GH2-0449 | ALREADY_DONE (текущее дерево) | Замер: wallpaper 28, plaster 32, wood 40, parquet 48, tin 140, rust 112, brick 224, concrete 256 — лестница без провалов |
| GH2-0450 | ALREADY_DONE (`66029ad`) | Скрипт: 0 solid-материалов с пустым step/impact (89 строк) |
| GH2-0451 | ALREADY_DONE (`e973077`) | door_hermetic→rubble_rust touch acid 15.0 с (медленно, честно); asphalt травится 11.0 с; plastic/rubber/glass стойки (нет строки — химически верно для 37% H2SO4) |
| GH2-0452 | ALREADY_DONE (`e973077`, отклонение числа) | Лестница S2: plaster 1.5, rust 1.8, tin 3.0, wood 3.5, concrete→rubble 5.0; rubble_concrete→air **42.0** (не 6.0 из тикета) — осознанная калибровка, note в строке: «быстрее базовых 60 с, но без мгновенного проедания завала»; расход кислоты: гашение бетоном 10–14 с, водой 8 с — 0 бесконечного прожига |
| GH2-0453 | ALREADY_DONE (`e973077`, `d52a78e`) | methane+fire 0.03, alcohol+fire 0.10, fuel+fire 0.30, blood+acid→toxic_gas 0.7, urine+acid→toxic_gas 1.8, toxic_gas+water→air 2.5, smoke+water→air 1.8, smoke→air 28 — все числа тикета на месте |
| GH2-0454 | ALREADY_DONE (`e973077`) | burlap+fire 1.1, wallpaper+fire 1.2, rubble_wood+fire 2.5; fire+water→smoke 0.05 |
| GH2-0455 | ALREADY_DONE (аудит этого слота) | Скрипт по 174 строкам: 0 дублей `(from,when,by)`, 0 имён вне materials.csv |
| GH2-0456 | ALREADY_DONE (`89df412`) | lift_beacon_cyan 420/800/820 r24000, quartz_uv_lamp 440/680/1000 r14000, emergency_red_plafon 1000/210/150 r11000 — перенасыщения нет |
| GH2-0457 | ALREADY_DONE (`7e5d4ee`) | `data/lights.csv:20-21` candle_warm, cherenkov_blue; существующие 1..18 не тронуты |
| GH2-0458 | ALREADY_DONE (текущее дерево) | `grep безопасн data/floors.csv` — 0 вхождений; note metro/reactor переписаны под текущую геометрию |
| GH2-0459 | ALREADY_DONE (`6955dae`) | 13 ranged-мобов, max min_range_m = 2.8 (CREATOR) ≤ 4.8; xp пинов не касался |
| GH2-0460 | ALREADY_DONE (`6955dae`) | PSEUDOLIFT spawn_weight 0.4 / min_samosbor 2; BETONOED 0.12 / 3; CREATOR 0 / 99; TRASH≥4 — 0, BOSS<3 — 0 |
| GH2-0461 | ALREADY_DONE (аудит этого слота) | Все 68 ссылок `loot` существуют в `loot_profiles.csv` — 0 битых |
| GH2-0462 | ALREADY_DONE (аудит этого слота) | Тиры монотонны: LIGHT 22–38, MEDIUM 28–98, HEAVY 68–175, ELITE 185–320, BOSS 240–420; аномалий 5–10× нет; CREATOR 10000 — сюжетный (spawn_weight 0); 5 пинов suite_rpg не тронуты (TVAR 50, BETONNIK 240, JIRNYAK 400, PANELNIK 10, PAUPSINA 10) |
| GH2-0463 | ALREADY_DONE (`6955dae`) | speed>6.5 — 0; нулевой скорости у не-турелей — 0; все `actions` существуют в `data/actions.csv` |
| GH2-0464 | ALREADY_DONE (аудит этого слота) | 68 name_ru: 0 латинских кодовых тегов, 0 опечаток, UTF-8 LF |
| GH2-0465 | ALREADY_DONE (аудит этого слота) | anomalies 7 строк, networks 4, program_dice 2; ссылки content_mat/route_mat — существующие материалы; генераторы идемпотентны (двойной прогон, sha256 совпал) |
| GH2-0466 | ALREADY_DONE (`bb5fbd3`) | `bloknet_board.tsv:17` тред 8207: «прогнила жестяная переборка», кислотные канистры — ложная «штукатурка» снята |

## §RFC. Квесты GH2-0303..0309 — BLOCKED, действует Core RFC-2 слота W2D6

Мои тикеты 0303..0309 входят в диапазон 0302..0310, уже закрытый RFC-2
(`Docs/swarm_50plus_backlog/reports/wave2_W2D6.md` §Core RFC-2). Своё подтверждение стены:

- `tools/gen_quest_table.py:33` — `SOURCES = {"need": "kQuestFromNeed"}`; любой иной `source` — отказ генерации.
- `tools/gen_quest_table.py:76-79` — вторая строка с тем же `source` умирает («a selector column with its reader comes first»).
- `src/game/desire.cpp:216` — единственный писатель `row.quest = kQuestFromNeed`; исполнение судит `conditions.csv` (`desire.cpp:101`).
- `data/quests.csv` — 1 строка `fetch_need`; её note прямо называет: «для квестов помимо need требуется core-расширение gen_quest_table.py».

Семь тикетов просят `fetch_water_emergency`, `fetch_parts`, `fetch_reagent`, `fetch_patrol_supply`,
`fetch_dossier`, `fetch_rations`, `fetch_seam_relic` — ни один не ложится строкой без второго источника
заполнения (поручение фракции) с колонкой-селектором и своим читателем в `desire.cpp`. Это правка
`tools/` и `src/game/` — класс `core`, рою запрещена. Дверь откроет RFC-2 словом владельца; строки лягут
без конфликтов имён (проверено: `fetch_*` в `dialogue_nodes.csv` отсутствуют).

## Попутные находки этого слота (не тикеты)

1. **Дрейф gen-файлов program-таблиц в HEAD `856e88a`** — в закоммиченных `src/game/program_table.h`
   (22 маркера) и `src/game/program_modules.h` (4 маркера) лежали неразрешённые `<<<<<<< HEAD` /
   `>>>>>>> origin/swarm/programs-all` от merge `7c58da9`; файл не собирался. Исправлен в `main`
   независимо от меня (чистый прогон `gen_program_table.py` из `data/programs.csv`, 10 программ /
   5 модулей, двойной прогон sha256-идентичен) — на моём базовом коммите дефект был, на текущем `13be0f7` снят.
2. **`tables_fresh` на `856e88a` был красный**: `gen_sound_table.py` падал на water step (см. GH2-0446),
   после фикса `2a0ec68` гейт идёт дальше и остаётся красным на **чужом домене** — 6 файлов меш-пайплайна
   пропов отстали от генераторов: `src/ecs/mesh_catalog.h`, `src/game/body_mesh_table.h`,
   `src/game/prop_table.cpp`, `src/render/mesh_pack_data.cpp`, `shaders/body_look.glsl`,
   `data/textures/body_atlas.ktx2`. Это входы `gen_prop_table.py`/`gen_mesh_pack.py` (арт-слот,
   W2A8 props-weapons-staged), к моему скоупу не относятся — передаю владельцам арт-шарда: прогнать
   генераторы и закоммитить выход.
3. **rubble_concrete→air 42.0 с против 6.0 с тикета GH2-0452** — не дефект: число из `e973077` с
   осознанным доводом в note строки. Тикетова цель («лестница сходится, 0 бесконечного прожига»)
   выполняется: кислота гасится бетоном за 10–14 с, водой за 8 с.

## Проверки (команды)

- `cmake -DGIGA_ROOT=. -P tools/check_core_lock.cmake` → PASS files=1463 rules=25
- `cmake -P tools/check_source_rules.cmake` → PASS files_scanned=559
- `cmake -P tools/check_csv_columns.cmake` → PASS covered=30/42 columns=284
- `cmake -DGIGA_ROOT=/home/user/work/gigahrush2 -DGIGA_PYTHON=python3 -DGIGA_TMP=/tmp/gh2_fresh -P tools/check_tables_fresh.cmake` → красный ТОЛЬКО на 6 файлах меш-пайплайна (находка 2), мой скоуп чист
- Скрипты-аудиты: дубли/битые имена transitions (174 строки), loot-ссылки/скорости/xp/actions/name_ru mobs (68 строк), ссылки anomalies/networks, идемпотентность gen_anomaly/gen_network/gen_program (×2 sha256)

Правок CSV этот слот не внёс: все числа уже на месте или в чужой заморозке; вода и фантомы — ноль.
