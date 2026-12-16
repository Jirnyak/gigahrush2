# Core RFC: Подключение второй программы сеансов `tape_decrypt` (`X5-OPEN-4`)

> **СТАТУС: СНЯТ (ALREADY_DONE, 2026-12-16).** Все 4 программы (`tape_decrypt`, `relay_logic`, `signal_tuner`, `valve_balance`) уже влиты в `src/game/programs/`, зарегистрированы в `data/programs.csv` (строки 4–11), `tools/ladder_rungs.txt` (строки 89–92) и `tools/check_csv_columns.cmake` (`b51bc83`). Копия в `Docs/core_rfc/tape_decrypt/` устарела (отличается от живых `src/game/programs/tape_decrypt.{h,cpp}` и `data/program_tape_decrypt.csv`) и помечена на `git rm`.
>
> **Реальный незакрытый остаток (см. `Docs/design_audits/NEON20_AUDIO_STAGED_AND_B26_ARCHITECTURE.md` §4):** 4 программы не имеют входов из `data/dialogue_answers.csv` / `data/dialogue_entries.csv`, зашиты на 2-местную денежную дуэль (`seats=2`, `money_move`) и не пишут факт победы в `Chronicle`/`EventBus`, поэтому их системное подключение к терминалам/щиткам/вентилям идёт через **Б26 (единый граф взаимодействия: 3-компонентный вход `(деяние, носитель, окно/зона)`) + Б27 (триггеры)**!

## 1. Почему код вынесен в `Docs/core_rfc/tape_decrypt/` (не ломая `ctest`)
Генератор `tools/gen_program_table.py` уже полностью агностичен и сам генерирует `src/game/program_table.h` + `src/game/program_modules.h` по `data/programs.csv` и `src/game/programs/<module>.h`.

Однако два гейта класса `core` (`tools/core_boundary.txt`) блокируют добавление нового модуля программы из `open`-слота без правки `tools/`:
1. `tools/ladder_law.cmake:81-83`: автоклассифицирует только `floors/* -> M`, тогда как `programs/*` требует явной строки в `tools/ladder_rungs.txt` (иначе `ctest ladder` падает: `МОДУЛЬ БЕЗ СТУПЕНИ 'programs/tape_decrypt'`, и `tools/ladder_wall.cmake` отказывает в конфигурации CMake).
2. `tools/check_csv_columns.cmake:164-165`: закрытый реестр CSV требует вписать `program_tape_decrypt.csv` и его колонки (иначе `ctest csv_columns` падает на новом файле в `data/`).

## 2. Готовые проверенные файлы (прошли `gen_program_table.py` + `cl /Zs /W4`)
Скопировать в рабочее дерево:
- `Docs/core_rfc/tape_decrypt/tape_decrypt.h` -> `src/game/programs/tape_decrypt.h`
- `Docs/core_rfc/tape_decrypt/tape_decrypt.cpp` -> `src/game/programs/tape_decrypt.cpp`
- `Docs/core_rfc/tape_decrypt/program_tape_decrypt.csv` -> `data/program_tape_decrypt.csv`

## 3. Точный минимальный diff в `core` + `data/programs.csv` (10 строк)

### 3.1. `tools/ladder_law.cmake` (или строка `programs/tape_decrypt L7` в `tools/ladder_rungs.txt`)
Рекомендуемый системный вариант (открывает все будущие программы `src/game/programs/*` по аналогии с `floors/*`, 2 строки):
```cmake
--- a/tools/ladder_law.cmake
+++ b/tools/ladder_law.cmake
@@ -80,6 +80,8 @@ function(ladder_game_class mod out)
     string(MAKE_C_IDENTIFIER "${mod}" _k)
     if(mod MATCHES "^floors/")
         set(${out} "M" PARENT_SCOPE)
+    elseif(mod MATCHES "^programs/")
+        set(${out} "L7" PARENT_SCOPE)
     elseif(DEFINED _rung_${_k})
         set(${out} "${_rung_${_k}}" PARENT_SCOPE)
     else()
```
*(Если использовать автоклассификацию `programs/ -> L7`, убрать явную строку `programs/dice L7` из `tools/ladder_rungs.txt` — или оставить `ladder_law.cmake` нетронутым и просто добавить 1 строку `programs/tape_decrypt L7` в `tools/ladder_rungs.txt`.)*

### 3.2. `tools/check_csv_columns.cmake`
```cmake
--- a/tools/check_csv_columns.cmake
+++ b/tools/check_csv_columns.cmake
@@ -163,6 +163,7 @@ set(GIGA_CSV_COVERED
     "dialogue_entries.csv"
     "programs.csv"
     "program_dice.csv"
+    "program_tape_decrypt.csv"
     "floors.csv"
@@ -329,6 +330,13 @@ set(GIGA_CSV_COLUMNS
     "program_dice.csv:guard:LIVE:.guard"
     "program_dice.csv:stake_div:LIVE:.stake_div"
     "program_dice.csv:note:GEN:довод строки — остаётся в таблице"
+    "program_tape_decrypt.csv:id:LIVE:kProgramRow"
+    "program_tape_decrypt.csv:len:LIVE:.len"
+    "program_tape_decrypt.csv:shifts:LIVE:.shifts"
+    "program_tape_decrypt.csv:turns:LIVE:.turns"
+    "program_tape_decrypt.csv:stake_div:LIVE:.stake_div"
+    "program_tape_decrypt.csv:note:GEN:довод строки — остаётся в таблице"
```

### 3.3. `data/programs.csv` + генерация
```csv
tape_decrypt,tape_decrypt,2,"дешифратор перфоленты ЭВМ ЕС-1045: 4 дорожки, 6 попыток подбора сдвига против соперника"
tape_decrypt_deep,tape_decrypt,2,"глубинная криптолента спецархива #8: 4 дорожки по 6 сдвигов, 7 попыток"
```
Затем прогнать:
```bat
python tools/gen_program_table.py
python tools/gen_dialogue_table.py
```

## 4. Архитектурные свойства модуля
- 0 `try`/`catch`/`throw`/`dynamic_cast`, 0 аллокаций в тике, POD-состояние `TapeDecryptState`.
- Уникальные слоты (`td_stake`, `td_code`, `td_exact`, `td_near`, `td_turns_left`, `td_best`, `td_their_best`, `td_paid`) — 0 коллизий со слотами `dice`.
- Полная поддержка `SessionProgramHooks` (`ai_move`, `forfeit`, `abort`, `outcome_for`) и честный расчёт ставок через `money_move`.
- Включает только `"game/programs/tape_decrypt.h"` (через `"game/program_window.h"`) и `"core/rng.h"` — проходит правило `(е-п)` `check_source_rules.cmake`.
