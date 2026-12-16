# GH2-0490 — Финальный аудит TSV Блокнета (распределение по 15 этажам)

Слот: `swarm/assets-lore-bloknet_board-tsv` (GH2-0466..GH2-0490, шард 02 §8)
Ветка: `swarm/assets-lore-bloknet_board-tsv`, коммиты `bb5fbd3` (board), `98c613c` (feed)

## 1. Формат

| Проверка | bloknet_board.tsv | bloknet_feed.tsv |
|---|---|---|
| Колонок в каждой строке | 7 (шапка `board\thread_id\parent_id\floor_tag\author_tag\title\body`) | 9 (шапка `id\parent_id\category\condition_tag\min_severity\floor_tag\author\title_ru\body_ru`) |
| Битых строк | 0 | 0 |
| `\r` / BOM / пустых строк | 0 / нет / 0 | 0 / нет / 0 |
| ID уникальны | да (кроме штатных дублей 7001/7002 в feed — см. п.4) | — |
| parent_id существуют | да | да |
| Пересечения ID board∩feed | нет | нет |
| Кодировка | UTF-8, LF | UTF-8, LF |

## 2. Движок чтения

- board: `parse_board_tsv` (src/app/bloknet_ui.cpp:449) — ровно 7 колонок, `unescape_body`, `\n` в теле как `\\n`.
- feed: `parse_feed_tsv` (bloknet_ui.cpp:477) — 9 колонок; `lore`/`fallback` → архивные посты, остальные теги — живые шаблоны.
- Симуляция фильтра: `thread_matches_floor` (bloknet_ui.cpp:353) + `parse_floor_tag` (:302, алиасы КОТЛ/КОЛЛ/ХРУЩИ/ПАДИК/БЛЕЙМ) + `text_mentions_floor` (:337, `#N` не за числом).

## 3. Баланс тредов по этажам (ОП-уровень, python-симуляция)

ДО (было):  -2:3  -1:3  1:3  2:3  3:6  4:5  5:2  7:3  8:5  9:2  12:3  13:3  14:4  15:1 — дефицит <4 на 10 этажах.
ПОСЛЕ:      -2:4  -1:5  1:5  2:5  3:7  4:6  5:5  6:7  7:4  8:6  9:4  12:5  13:6  14:5  15:4
min по всем 15 этажам: **4** (DoD GH2-0490 «min >= 4» выполнен).
ОП-тредов: 71; строк board: 170 (55 добавлено), feed: 172 (45 добавлено).
Утекающие заголовки: 6 ОП (8540, 8549, 8552, 8554, 8555, 8560) — штатные кросс-посты «два этажа в заголовке», каждый честно ведёт на свой этаж; спам-утечек из ответов нет (вычищены b28087b + правка фильтра).

## 4. Примечание про дубли 7001/7002 в feed

Строки 7001/7002 повторяются 6 раз попарно — это пул samosbor-шаблонов (active/warning/aftermath × alarm/default), у каждой пары свой `condition_tag`. `emit_live_kind` (bloknet_ui.cpp:637-648) за инстанцирование берёт шаблон по kind и дедуплицирует по ID — конфликтов в рантайме нет. Переименование не производилось (вне скоупа правки кода генерации).

## 5. Гейты

- `check_core_lock` PASS (files=1399, rules=25)
- `check_source_rules` PASS (files_scanned=539)
- `check_csv_columns` PASS (covered=26/38, columns=254)
- `check_ladder` PASS (files=471, wall=0, cycle=6 — как на базе)
- Кодогенераторы `tools/gen_*.py` на TSV Блокнета не действуют (файлы читаются загрузчиком напрямую), двойной прогон не требуется.
- BLOCKED(hw): MSVC /W4 и `--shot` на GPU — вне Linux-песочницы, на интеграторе.
