# Отчёт слота P1 (programs-minigames, T3-HARD) — волна 1

Тикеты GH2-0856..GH2-0879 (24). Скоуп: `src/game/programs/**` + `data/programs.csv`.
Статус: все 21 кодовых/CSV-тикета — ALREADY_DONE в main (ветка `swarm/programs-all`, merge `7c58da9`, до/после revert `de02660`); 3 UI-тикета — вне эксклюзивного скоупа волны (см. BLOCKED). Слот проверил каждую сдачу по коду и гейтам и починил найденный дефект слияния в gen-файлах.

## Сводка гейтов (дерево HEAD `856e88a` + правки слота, Debian 13, clang)

| Гейт / проверка | Результат |
|---|---|
| `cmake -P tools/check_source_rules.cmake` | PASS files_scanned=559 (GIGA_COMMENTS lines=1945/2425, tails=1912/2212 — только вниз) |
| `cmake -DGIGA_ROOT=. -P tools/check_core_lock.cmake` | PASS files=1463 rules=25 core=407 open=877 shell=132 gen=47 locked=17 |
| `cmake -P tools/check_csv_columns.cmake` | PASS covered=30/42 columns=284 live=229 gen=45 |
| `cmake -P tools/check_row_law.cmake` | PASS structs=41 contours=42 |
| `cmake -P tools/check_ladder.cmake` | PASS files=491 modules=220 wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 writers=237/240 |
| `python tools/gen_program_table.py` ×2 | sha256 совпал на 2-м прогоне: `program_table.h` `c224cac…`, `program_modules.h` `532b7f0…` (идемпотентно, 10 программ / 5 модулей) |
| clang++ `-fsyntax-only` всех 5 модулей программ точными флагами giga_game (`-std=c++23 -Wall -Wextra -fno-rtti -fno-exceptions`) | 0 ошибок, 0 предупреждений: dice, tape_decrypt, relay_logic, signal_tuner, valve_balance |
| ctest | world_test PASS; medium_test/verlet_test FAIL — только по среде: `[vk] vkCreateInstance (headless) failed: VK_ERROR_INCOMPATIBLE_DRIVER (-9)` — в песочнице нет Vulkan-драйвера; game_test не собирается из-за чужого дефекта `vent_tower` (см. RFC-1) |

## Вердикты по тикетам

### Подблок 4.3.1 `tape_decrypt` — Дешифратор перфолент ЕС-1045

| TICKET | FILES | VERDICT / VERIFIED | NOTES |
|---|---|---|---|
| GH2-0856 | `src/game/programs/tape_decrypt.h` | ALREADY_DONE (`7c58da9`, [tape_decrypt.h:12 enum TapeDecryptMove; :41 static_assert(std::is_trivially_copyable_v\<TapeDecryptState\>)]) | POD без динамических аллокаций, kProgramSeats из program_window.h |
| GH2-0857 | `src/game/programs/tape_decrypt.cpp` | ALREADY_DONE (`7c58da9`, [tape_decrypt.cpp:114 tape_decrypt_start]) | генерация ключа и решаемой маски из seed сессии |
| GH2-0858 | `src/game/programs/tape_decrypt.cpp` | ALREADY_DONE (`7c58da9`, [tape_decrypt.cpp:159 tape_decrypt_move]) | ShiftL/ShiftR/Invert/Commit/Leave, списание попыток, исход Win/Lose |
| GH2-0859 | `src/game/programs/tape_decrypt.cpp` | ALREADY_DONE (`7c58da9`, [tape_decrypt.cpp:235 tape_decrypt_slot]) | слоты TapeWager..TapeBits ([tape_decrypt.h:19-27]) |
| GH2-0860 | `src/game/programs/tape_decrypt.cpp` | ALREADY_DONE (`7c58da9`, [tape_decrypt.cpp:209 tape_decrypt_ai_move]) | жадный выбор через tape_dist, без рекурсии/аллокаций |
| GH2-0861 | `data/programs.csv` | ALREADY_DONE (`7c58da9`, [data/programs.csv:4-5 — tape_decrypt + вариант tape_decrypt_evm, UPGRADED]) | gen-таблицы перегенерированы ×2, sha256 совпал; строк в programs.csv 10, модулей 5 |
| GH2-0862 | `src/app/app_ui_dispatch.cpp` | BLOCKED (вне скоупа) | Эксклюзивный скоуп волны — `src/game/programs/** + data/programs.csv`; `app_ui_dispatch.cpp` в него не входит (и не лежит в заморозке П3–П4а). Диегетический UI ленты в dispatch НЕ реализован: `grep tape_decrypt|relay|signal|valve src/app/app_ui_dispatch.cpp` — 0 вхождений. Передать слоту shell/UI. |
| GH2-0863 | `src/game/programs/tape_decrypt.{h,cpp}` | ALREADY_DONE (`7c58da9`) — аудит выполнен слотом | `} // namespace` — единственные `//` (стиль эталонного dice.cpp, гейт GIGA_COMMENTS PASS); включения только program_window.h и ниже; clang -fsyntax-only 0 предупреждений |

### Подблок 4.3.2 `relay_logic` — Релейный коммутатор 6 кВ

| TICKET | FILES | VERDICT / VERIFIED | NOTES |
|---|---|---|---|
| GH2-0864 | `src/game/programs/relay_logic.h` | ALREADY_DONE (`7c58da9`, [relay_logic.h:74 static_assert trivially_copyable RelayLogicState]) | битовая матрица 4×4, movesLeft/stake/paid/winner |
| GH2-0865 | `src/game/programs/relay_logic.cpp` | ALREADY_DONE (`7c58da9`, [relay_logic.cpp:154 relay_logic_start]) | генерация обратными ходами от целевого состояния |
| GH2-0866 | `src/game/programs/relay_logic.cpp` | ALREADY_DONE (`7c58da9`, [relay_logic.cpp:201 relay_logic_move; :256 relay_logic_slot]) | крест реле (x,y)+соседи, победа при grid==0xFFFF, досрочный выход |
| GH2-0867 | `src/game/programs/relay_logic.cpp` | ALREADY_DONE (`7c58da9`, [relay_logic.cpp:233 relay_logic_ai_move]) | детерминированный ход электрика, O(1) |
| GH2-0868 | `data/programs.csv` | ALREADY_DONE (`7c58da9`, [data/programs.csv:6-7 — relay_logic + relay_logic_shitok, UPGRADED]) | CSV LF UTF-8, гейт csv_columns PASS |
| GH2-0869 | `src/app/app_ui_dispatch.cpp` | BLOCKED (вне скоупа) | Аналогично GH2-0862: пульт 4×4 — работа слота shell/UI |

### Подблок 4.3.3 `signal_tuner` — Пеленгатор КВ-несущей Хрущнета

| TICKET | FILES | VERDICT / VERIFIED | NOTES |
|---|---|---|---|
| GH2-0870 | `src/game/programs/signal_tuner.h` | ALREADY_DONE (`7c58da9`, [signal_tuner.h:66 static_assert trivially_copyable SignalTunerState]) | freq[3]/target[3], диапазоны, snrPct, ставка — целочисленно |
| GH2-0871 | `src/game/programs/signal_tuner.cpp` | ALREADY_DONE (`7c58da9`, [signal_tuner.cpp:125 signal_tuner_start; :164 signal_tuner_move]) | подстройка ±1/±3, захват при snrPct>=95, целочисленная математика |
| GH2-0872 | `src/game/programs/signal_tuner.cpp` | ALREADY_DONE (`7c58da9`, [signal_tuner.cpp:236 signal_tuner_slot]) | полный экспорт слотов Freq/Snr/Moves/Stake/Paid |
| GH2-0873 | `src/game/programs/signal_tuner.cpp` | ALREADY_DONE (`7c58da9`, [signal_tuner.cpp:196 signal_tuner_ai_move]) | градиентный пошаговый поиск, O(1) на тик |
| GH2-0874 | `data/programs.csv` | ALREADY_DONE (`7c58da9`, [data/programs.csv:8-9 — signal_tuner + signal_tuner_dv, UPGRADED]) | csv_columns PASS |
| GH2-0875 | `src/app/app_ui_dispatch.cpp` | BLOCKED (вне скоупа) | Аналогично GH2-0862: осциллограф/пеленгатор — слот shell/UI |

### Подблок 4.3.4 `valve_balance` — Балансировка контура давления

| TICKET | FILES | VERDICT / VERIFIED | NOTES |
|---|---|---|---|
| GH2-0876 | `src/game/programs/valve_balance.h` | ALREADY_DONE (`7c58da9`, [valve_balance.h:67 static_assert trivially_copyable ValveBalanceState]) | bar[4] 0..100, коридор 45..55, прорыв >=95 |
| GH2-0877 | `src/game/programs/valve_balance.cpp` | ALREADY_DONE (`7c58da9`, [valve_balance.cpp:125 valve_balance_start; :169 valve_balance_move]) | подкачка/стравливание/перепуск, стабилизация всех 4 магистралей |
| GH2-0878 | `src/game/programs/valve_balance.cpp` | ALREADY_DONE (`7c58da9`, [valve_balance.cpp:196 valve_balance_ai_move; :237 valve_balance_slot]) | 4 манометра, детерминированный слесарь, O(1) |
| GH2-0879 | `data/programs.csv` | ALREADY_DONE (`7c58da9`, [data/programs.csv:10-11 — valve_balance + valve_balance_tight, UPGRADED]) | csv_columns PASS |

## Правки слота в этом отчёте

1. `src/game/program_table.h`, `src/game/program_modules.h` (класс gen, оба с 1-й строкой `GENERATED by tools/gen_`) — в main после merge `7c58da9` лежали файлы с НЕРАЗРЕШЁННЫМИ маркерами конфликта слияния (`<<<<<<< HEAD` / `=======` / `>>>>>>> origin/swarm/programs-all` в 8 блоках: kProgramCount 2 против 10, kProgramModuleCount 1 против 5, списки id/модулей). Такой заголовок не собирается — main был красным по компиляции. Правка рукам запрещена — перегенерированы по правилу: CSV не менялся, `python tools/gen_program_table.py` ×2, sha256 2-го прогона совпал (`c224cac…`, `532b7f0…`), маркеры ушли, 10 программ / 5 модулей. При пуше тот же фикс уже стоял в main как `857b633` (независимая перегенерация детерминирована, байтово совпала) — дубль коммита слота снят rebase как cherry-pick, в main вошёл `857b633`.

## Core/defect RFC (вне моего скоупа — не обходить стену, передать хозяевам)

- **RFC-1 (этажи, красная сборка):** `src/game/floors/vent_tower/vent_tower_gen.cpp:68` `kRoomH`, `vent_tower_module.cpp:27` `kVtShaftR`, `:31` `kVtMachWestY`, `:32` `kVtBaseZ` — `inline constexpr int`, не употреблённые нигде. Clang (Debian 13, clang 19): `-Werror,-Wunused-const-variable` → `giga_game` не собирается, `game_test` и все зависимые тесты заблокированы. Воспроизведение: `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j8` → `Error 2` на `CMakeFiles/giga_game.dir/src/game/floors/vent_tower/*`. Замер: до — gmake Error 2 (4 файла-ошибки), после сноса 4 строк — ожидается сборка (не проверял: вне скоупа). По потолку онбординга §3 «0 unused const» — дефект именно этого рода.
- **RFC-2 (vendored EnTT против нового GCC):** `build/_deps/entt-src/src/entt/entity/sparse_set.hpp:168` — `-Werror=ignored-qualifiers` на GCC (Debian 13, gcc 15). macOS clang и MSVC /W4 не задевает — среда песочницы; владельцу при обновлении субмодуля EnTT.
- **Замечание среды:** в песочнице нет Vulkan-драйвера — `medium_test`/`verlet_test` роняются на `vkCreateInstance` (`VK_ERROR_INCOMPATIBLE_DRIVER`); это не дефект кода, живой прогон GPU-тестов требует машины с Vulkan.

## Итог

- 21/24 тикета закрыты в main (ALREADY_DONE, merge `7c58da9`), проверены построчно по коду и гейтам.
- 3/24 (GH2-0862, 0869, 0875 — диегетический UI в `src/app/app_ui_dispatch.cpp`) — вне эксклюзивного скоупа волны; открытые, передать shell/UI-слоту.
- Починен сломанный слиянием gen-слой программ; язык ядра модулями соблюдён (слова окна, 0 записей мимо `put_*` не обнаружено — программы мира не пишут, только сессии/ставки).

## RFC-1 снят (2026-12-16)

- **RFC-1 закрыт.** Снесены все 4 неиспользуемые const: `vent_tower_gen.cpp` `kRoomH` (б. строка 68), `vent_tower_module.cpp` `kVtShaftR` (б. 27), `kVtMachWestY` (б. 31), `kVtBaseZ` (б. 32). Диф — ровно 4 удалённые строки, логика не тронута (комментарий вместо сноса невозможен: гейт `GIGA_COMMENTS` — 0 `//` в модулях). Перед сносом проверено: каждое имя встречается в `src/`+`tests/` ровно 1 раз (только объявление); повтор в `collector`/`boiler`/`depot` — их собственные употреблённые `kRoomH`, модули — чёрные ящики, не задеты.
- **VERIFIED:** `g++ -fsyntax-only -Wall -Wextra -std=c++20 -DGIGA_FLOOR_SELF_vent_tower -I src -isystem <entt-3.14.0>/src` на оба файла — EXIT 0, 0 предупреждений от кода игры. EnTT в песочнице не было — подтянут во временный каталог (`/tmp/entt`, shallow clone тега `v3.14.0` — тот же пин, что `CMakeLists.txt:153`); без `-isystem` единственное предупреждение — vendored `entt/entity/sparse_set.hpp:168` (`-Wignored-qualifiers`), это RFC-2, не код игры. Полная сборка `giga_game`/`game_test` в этой песочнице не гонялась (нет Vulkan-драйвера и build-дерева; правка — снос мёртвых объявлений, на употреблённые имена не влияет).
- **STATUS:** RFC-1 снят; `game_test` разблокирован для машины с рабочей сборкой.
