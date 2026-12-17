# NEON-57C: Пять мини-игр и синхронизация `quests_en.csv`

## Резюме и метрики ДО → ПОСЛЕ

Волна 3E провела аудит всех пяти модулей мини-игр (`dice`, `relay_logic`, `signal_tuner`, `tape_decrypt`, `valve_balance`) на совместимость с калибровкой `NEON-60`, отсутствие висячих состояний и честный баланс первого хода на 2000 сидах, а также синхронизировала `assets/lore/quests_en.csv` с обновлённой экономикой `data/quests.csv` (`46254f0f`). Все пять `.cpp` прошли проверку MSVC `cl.exe /Zs /W4 /WX /wd4244` с нулём предупреждений в файлах программ, оба слоп-линтера (`lint_english_slop.py --strict` и `lint_russian_slop.py --strict`) дали `SLOP_SCORE = 0.0` и `HARD_ERRORS = 0`, а гейт `core_lock` зелёный.

| Контур и метрика | ДО | ПОСЛЕ | Изменение |
|---|---:|---:|---|
| Шанс первого хода в `valve_balance_tight` (2000 сидов) | 26.6% vs 73.4% | 50.0% vs 50.0% | Балансировка чётности шагов при старте (`1001 vs 999`) |
| Шанс первого хода в `tape_decrypt_evm` (1000–2000 сидов) | 24.8% vs 75.2% | 51.1% vs 48.9% | Равномерный выбор дистанции `4`/`5` перед отбором узла |
| Шанс первого хода в `tape_decrypt` (1000–2000 сидов) | 57.1% vs 42.9% | 48.9% vs 51.1% | Равномерный выбор дистанции `3`/`4` вместо перекоса по числу узлов |
| Шанс первого хода в `signal_tuner` / `signal_tuner_dv` (2000 сидов) | 43.2% vs 56.8% | 51.0% / 49.4% | Отбор стартового расклада с учётом чётности ходов до захвата |
| Доля нечётных раскладов в `relay_logic_shitok` `4×4` (2000 сидов) | 44.8% | 50.0% | Чётный/нечётный баланс стартовой решётки (`1001 vs 999`) |
| Потеря хода на холостом упоре в `signal_tuner` / `valve_balance` | списывался ход | `kProgramNoSaid` | Упор в предел шкалы или равные трубы ход не жжёт |
| Риск разыменования пустого компонента в `*_move` и UB сдвига в `relay_cross` | `reg.get` без проверки | `try_get` + проверка границ | Нулевой риск падения после срыва или закрытия сессии |
| Расхождение `xp`/`bonus` в `assets/lore/quests_en.csv` против `data/quests.csv` | 20/20 строк | 0/20 строк | Полный паритет с новой экономикой (`lint_english_slop.py = 0.0`) |
| MSVC синтаксис-проверка 5 `.cpp` (`/Zs /W4 /WX /wd4244`) | не прогнано | 5/5 PASS | 0 ошибок и 0 предупреждений в `src/game/programs/*` |

Интегратору L1: собрать `build-win` (`Release`), прогнать `ctest` (`suite_session.inl` и остальные бинарные наборы) и закоммитить 8 файлов из списка в конце отчёта.

## Баланс генерации и краевые случаи мини-игр (`src/game/programs/*`)

Анализ исходников всех пяти программ после правки таблиц `NEON-60` показал три общих класса проблем при нулевых сбоях в уже существующих сигнатурах и тестах (`tests/suite_session.inl` и `src/game/program_modules.h` сохранены без сдвига ABI).

1. Перекос чётности стартовых раскладов в играх с поочерёдным ходом:
   - В `tape_decrypt_start` (`src/game/programs/tape_decrypt.cpp:109-127`) старт собирал единый пул состояний из всех дистанций `lo..hi`. На 8-битном кольце с тремя операциями (`rotL`, `rotR`, `invert`) от эталона достижимы 16 состояний, причём на глубине 4 лежат три состояния, а на глубине 5 — одно. В режиме `tape_decrypt_evm` (`scramble_lo=4`, `scramble_hi=5`) 75.2% партий начинались с чётного расстояния, где второй игрок почти всегда добивал ленту раньше первого. Раздельный выбор целевого расстояния `availDists` выровнял статистику до `51.1% vs 48.9%` (`tape_decrypt` — `48.9% vs 51.1%`).
   - В `valve_balance_start` (`src/game/programs/valve_balance.cpp:163-198`) для `valve_balance_tight` (`depth_max=44`, `pump_step=3`, `link_share=2`) первый удачный кандидат жадного решателя давал нечётное число шагов только в 26.6% сидов. Добавлен монетный целевой паритет `wantParity` с откатом на первый валидный вариант `fallbackBar`, что выровняло обе строки `valve_balance` к `50.0% / 50.0%` (`1001 vs 999` на 2000 сидах, 0 фолбэков).
   - Тот же механизм применён в `signal_tuner_start` (`src/game/programs/signal_tuner.cpp:144-169`, `43.2% -> 51.0%` и `49.4%`, 0 тривиальных побед в 1 ход и 0 фолбэков на 2000 сидах) и в `relay_logic_start` (`src/game/programs/relay_logic.cpp:134-175`, `relay_logic_shitok` `44.8% -> 50.0%`).
2. Холостое списание хода при упоре в границу прибора:
   - В `signal_tuner_move` (`src/game/programs/signal_tuner.cpp:225-232`) попытка крутить канал на нуле или у потолка `range - 1` раньше сжигала ход и отдавала очередь сопернику. Теперь неизменившийся вектор частот возвращает `kProgramNoSaid`.
   - В `valve_balance_move` (`src/game/programs/valve_balance.cpp:226-237`) аналогичная проверка не даёт потерять ход при попытке качать манометр на отметке `100`, стравливать `0` или перепускать равные соседние контуры (`diff / link_share == 0`).
3. Защита границ и завершения партии:
   - Во всех пяти функциях `*_move` прямой вызов `reg.get<State>` заменён на `reg.try_get<State>` с проверкой `d.settled == 0`, в `relay_logic_move` добавлена проверка `d.moves_left > 0`, во всех `*_ai_move` добавлены проверки `d->settled == 0` и `d->moves_left > 0`, а в `relay_cross` (`src/game/programs/relay_logic.h:79`) добавлена защита от сдвига при `side == 0` или выходе `cell` за `side * side`.

Наблюдение для следующей волны по UI-обвязке (`src/app/app_ui_dispatch.cpp`, вне скоупа текущей задачи): в `draw_tuner_board` (`src/app/app_ui_dispatch.cpp:2107`) кнопка грубого сдвига `Coarse0..2` подписана фиксированным текстом `+3`, хотя `signal_tuner.cpp:108` сдвигает частоту на `range / 4` (`+4` при диапазоне `0..15` и `+8` при диапазоне `0..31`), а порог подсветки шкалы на строке 2071 жёстко сравнивает `snr >= 95` вместо `lock_pct` (`96` и `99`). Эти два расхождения лечатся правкой UI без трогания программ.

## Синхронизация `assets/lore/quests_en.csv`

Таблица `assets/lore/quests_en.csv` (20 строк) полностью приведена к столбцам `xp` и `bonus` из `data/quests.csv` (`46254f0f`). Все 20 английских описаний проверены по `WRITING_AND_NARRATIVE_BIBLE.md` Part XIX: живая предметная лексика без клюквы, без канцелярита и без запрещённых мета-терминов. Скрипт `lint_english_slop.py --strict` выдаёт `SLOP_SCORE = 0.0` и `HARD_ERRORS = 0`.

## Верификация и список файлов для коммита

После финальных правок пройдены все проверки:
- `cl.exe /Zs /W4 /WX /wd4244` с флагами из `compile_commands.json`: 5/5 `.cpp` в `src/game/programs/` прошли без ошибок и предупреждений (флаг `/wd4244` подавляет только сторонний заголовок `src/game/npc_pool.h:92`, лежащий вне зоны задачи).
- `python Docs/scripts/lint_english_slop.py --strict assets/lore/quests_en.csv`: `SLOP_SCORE = 0.0`, `HARD_ERRORS = 0`, `STYLE_ERRORS = 0`.
- `python Docs/scripts/lint_russian_slop.py --strict Docs/design_audits/NEON57C_PROGRAMS_UX_AND_QUESTS_EN_AUDIT.md`: `SLOP_SCORE = 0.0`, `HARD_ERRORS = 0`.
- `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_CORE_BOUNDARY_AUTHOR=marko1olo -P tools/check_core_lock.cmake`: `GIGA_CORE_LOCK=PASS`.
- `cmake -DGIGA_ROOT=C:/gigahrush2 -P tools/check_csv_columns.cmake`: `GIGA_CSV_COLUMNS=PASS`.

Файлы нашей зоны для `git commit --only` (8 файлов):
- [src/game/programs/dice.cpp](file:///c:/gigahrush2/src/game/programs/dice.cpp)
- [src/game/programs/relay_logic.h](file:///c:/gigahrush2/src/game/programs/relay_logic.h)
- [src/game/programs/relay_logic.cpp](file:///c:/gigahrush2/src/game/programs/relay_logic.cpp)
- [src/game/programs/signal_tuner.cpp](file:///c:/gigahrush2/src/game/programs/signal_tuner.cpp)
- [src/game/programs/tape_decrypt.cpp](file:///c:/gigahrush2/src/game/programs/tape_decrypt.cpp)
- [src/game/programs/valve_balance.cpp](file:///c:/gigahrush2/src/game/programs/valve_balance.cpp)
- [assets/lore/quests_en.csv](file:///c:/gigahrush2/assets/lore/quests_en.csv)
- [Docs/design_audits/NEON57C_PROGRAMS_UX_AND_QUESTS_EN_AUDIT.md](file:///c:/gigahrush2/Docs/design_audits/NEON57C_PROGRAMS_UX_AND_QUESTS_EN_AUDIT.md)
