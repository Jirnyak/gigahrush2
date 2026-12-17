# NEON-61C: Синхронизация EN-перков, доски Блокнета и TSV-режим линтера

Выполнена 1:1 синхронизация `assets/lore/perks_en.csv` с обновлённым `data/perks.csv` после коммита `7fe0dbc0`, вычищена живая доска `assets/lore/bloknet_board.tsv` в связке с `assets/lore/bloknet_board_en.tsv`, проверена `assets/lore/dialogue_answers_en.csv` и добавлена нативная поддержка `.tsv` и многостолбцовых таблиц в `Docs/scripts/lint_english_slop.py`.

## Сводка ДО → ПОСЛЕ

| Файл | ДО | ПОСЛЕ |
|---|---|---|
| `assets/lore/perks_en.csv` | `SLOP_SCORE=412.0`, `HARD_ERRORS=84` (`struct=80` по `effects`/`requires`, `glossary=1`, `meta=3`), `71` расхождение механики с `data/perks.csv` | `SLOP_SCORE=0.0`, `HARD_ERRORS=0`, `STYLE_ERRORS=0`, `0` расхождений по `id`/`prev`/`effects`/`weight`/`requires` и `0` расхождений по всем числам (`%` и `N+`) на `253/253` перках |
| `assets/lore/bloknet_board.tsv` | `SLOP_SCORE=0.0`, `ne_X_a_Y=12 (5.2%)`, `em_dash=25 (10.7%)`, `3` устаревших «Хрущнета», `2` ошибки предлога («в второй») | `SLOP_SCORE=0.0`, `ne_X_a_Y=0 (0.0%)`, `em_dash=21 (9.0%)`, `0` «Хрущнета» (заменено на «Блокнета»), `0` ошибок предлога |
| `assets/lore/bloknet_board_en.tsv` | `233` строки, паритет 1:1 с RU, не читался нативно `lint_english_slop.py` | `SLOP_SCORE=0.0`, `HARD_ERRORS=0`, `STYLE_ERRORS=0`, нативный прогон `--strict` |
| `assets/lore/bloknet_feed_en.tsv` | Падал на запятых в `lint_english_slop.py` (`struct=217`, `SLOP_SCORE=1132.0`) | `SLOP_SCORE=0.0`, `HARD_ERRORS=0`, `STYLE_ERRORS=0`, нативный прогон `--strict` (`312` строк, паритет 1:1) |
| `assets/lore/dialogue_answers_en.csv` | `345` строк (`270` непустых), `SLOP_SCORE=0.0`, разнобой регистра `Seam gifts` на строке 344 | `345` строк, паритет 1:1 с `data/dialogue_answers.csv`, `SLOP_SCORE=0.0`, `HARD_ERRORS=0`, `STYLE_ERRORS=0` |

## Что сделано по каждому файлу

- `assets/lore/perks_en.csv`: перенесены все `71` правка `effects` и `requires` из `data/perks.csv` (`7fe0dbc0`), включая новые пороги `fast_2/4/6`, `cha_2/4/6`, `vital_4/6`, `willful_6`, `enduring_6`. Переписаны `74` описания и имя `shaft_digger_2` (`Sump Raider` заменено на `Sump Scavenger` из-за бана на `Raider` по глоссарию Part XIX), убраны все `3` вхождения мета-жаргона `loot` (`smuggler_3`, `shaft_digger_2`, `siren_evader_3`). Проверка сверкой регуляркой всех процентов и порогов показала `0` расхождений с RU на всех `253` перках.
- `assets/lore/bloknet_board.tsv` и `assets/lore/bloknet_board_en.tsv`: по поиску в `src/` файл `bloknet_board.tsv` живой, его читает `src/app/bloknet_ui.cpp` (`kBoardTsvFile`, строки 44 и 703). В RU-файле убраны все `12` конструкций `не X, а Y`, заменены `3` старых упоминания «Хрущнета» (`8906`, `8912`, `8953`) на канонический «Блокнета» (в EN уже стоял `Bloknet`), исправлены `2` ошибки предлога «в второй» (`8305`, `8532`), сняты `4` лишних длинных тире. Паритет `233/233` строк между RU и EN сохранён без сдвигов.
- `assets/lore/dialogue_answers_en.csv`: проверены все `345` строк против `data/dialogue_answers.csv` (0 структурных расхождений, 0 слопа, 0 калек), приведён к общему регистру глоссария термин `Seam Gifts` на строке 344 (`ask_cryo_vault`).
- `Docs/scripts/lint_english_slop.py`: добавлено автоматическое определение `.tsv` (`delimiter="\t"`, `quoting=csv.QUOTE_NONE`), поддержка многостолбцовых текстовых полей (`en_text_cols`/`ru_text_cols`) и точных спецификаций в `EXTRA_SPECS` для `perks_en.csv`, `bloknet_feed_en.tsv` и `bloknet_board_en.tsv` с проверкой 1:1 ключей, плейсхолдеров и утечек кириллицы. Запуск без аргументов по-прежнему проверяет три базовых CSV озвучки и диалогов (`speech_lines_en.csv`, `dialogue_nodes_en.csv`, `dialogue_answers_en.csv`).

## Итоги проверок

- `python Docs/scripts/lint_english_slop.py --strict assets/lore/bloknet_feed_en.tsv assets/lore/bloknet_board_en.tsv assets/lore/perks_en.csv assets/lore/dialogue_answers_en.csv`: PASS, `SLOP_SCORE=0.0`, `HARD_ERRORS=0`, `STYLE_ERRORS=0` на всех четырёх файлах.
- `python Docs/scripts/lint_english_slop.py --strict` (три базовых CSV по умолчанию): PASS, `SLOP_SCORE=0.0`, `HARD_ERRORS=0` на всех трёх файлах.
- `python Docs/scripts/lint_russian_slop.py --strict assets/lore/bloknet_board.tsv assets/lore/bloknet_feed.tsv Docs/design_audits/NEON61C_EN_PERKS_BOARD_LINTER_SYNC.md`: PASS, `SLOP_SCORE=0.0`, `HARD_ERRORS=0`.
- `cmake -DGIGA_ROOT=c:/gigahrush2 -P tools/check_core_lock.cmake`: `GIGA_CORE_LOCK=PASS` (`files=1626`, `git=on`).
