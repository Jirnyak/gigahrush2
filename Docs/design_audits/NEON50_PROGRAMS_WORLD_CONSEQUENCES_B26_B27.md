# NEON-50 — Мост «Терминальные программы → Физический мир и Триггеры» (Б26 + Б27)

- **Ветка:** `marko/core-programs-world-consequences-b26-b27` (от `origin/main` `5d21e439`)
- **Статус:** Реализовано, собрано под MSVC `/W4 /WX`, проверено структурными гейтами и живым скомпилированным SUT (`166 checks, 0 failures`).

---

## 1. Задача и принцип

До этой правки четыре инженерные программы (`relay_logic`, `valve_balance`, `signal_tuner`, `tape_decrypt`) меняли только состояние сессии внутри окна терминала. После закрытия окна мир этажа не менялся.

Новая схема связывает итог программы с реальной физикой движка через ортогональный выход сессии `ProgramOutcome` — без возврата удалённого `SessionProgramHooks` (`ce51737d`), без обратных зависимостей вверх по Лестнице (CANON S33) и без новых писателей столбцов реестра.

1. Модули программ (`src/game/programs/*`) остаются чёрными ящиками: ноль новых `#include`, ноль знаний о `World`, `NetworkField`, `Container` или `Samosbor`. При завершении партии программа записывает 4 байта POD-итога в `SessionBoard` через `session_record_outcome(...)`.
2. `session_claim_outcome(...)` в `src/game/session.cpp` забирает итог ровно один раз (`consequenceApplied = 1u`).
3. Диспетчер `program_apply_session_consequence(...)` в `src/game/trigger.cpp` читает табличную спецификацию `kProgramConsequenceTable[5]` и применяет физические последствия через существующие двери ядра (`network_set_node_enabled`, `write_matter_atom`, `door_open`, `samosbor_wave`, `container_unlock_near`, `noise_publish`, `apply_damage`, `Chronicle::file`, `deed_publish`).

---

## 2. Матрица последствий: 4 программы × Победа / Провал

| Программа (`open`) | Эффект (`ProgramEffectKind`) | Победа (реальная физика мира) | Провал (физический риск, без софтлока) |
|---|---|---|---|
| `relay_logic.cpp` | `PowerGrid` | Переключает ближайший узел электросети (`network_set_node_enabled`, сначала `16 м`, затем весь этаж, затем любой домен). Свет и потребители обновляются через `lamp_levels_step` на следующем кадре. Звук `SoundRow::Door`, запись в `Chronicle` (`kVerbHeal`), XP (`15 + quality/10`). | Короткое замыкание: шум `SoundRow::ElectricArc` в `NoiseField` (с усилением от `severity`), кулдаун терминала `625` тиков (`5 с`). Узел сети не меняется. |
| `valve_balance.cpp` | `PressureVent` | Стравливает реальные атомы газа (`MatPhase::Gas`) из `World` в радиусе `4×4×2` клетки (или ближайшего газового кармана до `12` клеток, бюджет `4096` атомов) через `write_matter_atom(..., kCellAir, ...)`, открывает ближайшую закрытую створку (`door_query_near_closed` + `door_open`) и включает обесточенный узел воды (`NetworkDomain::Water`). Звук `SoundRow::GasHiss`, `Chronicle`, XP (`15 + quality/10`). | Гидроудар: усиленный шум `SoundRow::GasHiss` (`+6 дБ + severity*0.08`) в `NoiseField`, кинетический урон оператору (`apply_damage`, `DamageChannel::Kinetic`, с учётом брони), кулдаун `5 с`. Газ не стравливается. |
| `signal_tuner.cpp` | `SignalIntel` | Вычисляет ближайшее окно Самосбора через `samosbor_wave` и записывает `SamosborForecast` в `ProgramWorldState::forecast`. Прогноз сразу отображается в Журнале (`draw_journal_modal`) и Хрущнете (`make_bloknet_snap`). Звук `SoundRow::DryFire`, `Chronicle`, XP (`20 + quality/10`). | Срыв несущей: громкая помеха `SoundRow::CanClatter` (`+6 дБ + severity*0.08`) в `NoiseField` (притягивает патрули), кулдаун `5 с`. Прогноз не пишется. |
| `tape_decrypt.cpp` | `TapeAccess` | Отпирает ближайший запертый контейнер через `container_unlock_near` (приоритет `targetContainer`, иначе в радиусе `16 м`, иначе ближайший на этаже; снимает замок на `InteractKind::Crate` и публикует `ContainerSupply`). Звук `SoundRow::CrateOpen`, `Chronicle`, XP (`25`/`30 + quality/10`). | Тревога считывателя: шум `SoundRow::LiftBell` в `NoiseField`, кулдаун `5 с`. Замок не снимается. |
| `dice.cpp` | `None` | Игровая ставка в кости — ноль побочных эффектов терминала. | Ноль побочных эффектов терминала. |

Все пользовательские сообщения (`program_format_report_ru`, `program_format_forecast_ru`) выводятся одной живой строкой прямо в окне программы или в Журнале/Хрущнете — без лишних модальных окон и канцелярита:
- `Реле щёлкнуло: щиток #N под напряжением.` / `обесточен.`
- `Клапан стравил N ед. газа, воздух чище.` / `Пневмозатвор шипнул и отпустил створку.`
- `Пеленг пойман: окно Самосбора в Журнале и Хрущнете.`
- `Лента прошла: ближайший замок отщёлкнул.`
- `Коротнуло! Треск дуги разнёсся по сектору.` / `Гидроудар! Трубу рвануло паром и отдачей.` / `Несущая сорвалась: визг помехи выдал точку.` / `Считыватель взвыл: сработал сигнал тревоги.`

---

## 3. Защита от эксплойтов, каскадов и потери состояния при сейве

1. **Идемпотентность одной сессии:** `session_claim_outcome` атомарно выставляет `SessionBoard::consequenceApplied = 1u`. Повторный вызов (в том числе 50× подряд за тик) возвращает `skippedIdempotent = true` и не даёт повторных эффектов, звука, записей в `Chronicle` или XP.
2. **Анти-фарм на терминале и переживание сейва/смены этажа:**
   - Ключ носителя `program_carrier_key(carrier, pos)` кодирует физическую макроклетку терминала (`pack_event_cell | 0x80000000u`), а не эфемерный runtime-идентификатор EnTT.
   - При победе факт решения пишется и в `ProgramWorldState` (`std::is_trivially_copyable_v`), и в `TriggerSystem::mark_fired(program_journal_row_id(floor, key, effect), simTick)`.
   - Поскольку `TriggerSystem::save_journal` / `load_journal` уже сериализуются в сейв забега (`src/app/app_save_bridge.cpp:245,1117` и `src/game/save.cpp:772,883`), решённый терминал сохраняет статус после перезагрузки и возврата с другого этажа без изменения бинарного формата сейва.
3. **Защита от рекурсии и спама провалов на 125 Гц:**
   - `DepthGuard` поверх `ProgramWorldState::activeDepth` отсекает любой рекурсивный каскад (`activeDepth > 0u`).
   - Повторный провал внутри окна `kProgramFailCooldownTicks` (`625` тиков = `5 с`) подавляется без повторного спама шума/урона; по истечении `5 с` оператор может повторить попытку (нет вечного софтлока).
4. **Физика выше скрипта:** программы не вешают «магических вечных замков». Отпереть сейф, стравить газ, открыть створку или переключить щиток можно и через терминал, и обычной физикой движка (разрушение стен, кислота, ручной рубильник, взлом).
5. **Нулевые аллокации в тике и без `try/catch`:** `ProgramWorldState` фиксированного размера (`kProgramRecordMax = 64`), буферы форматирования на стеке.

---

## 4. Классификация изменённых файлов (`open` / `shell` / `core`)

Всего изменено 15 файлов (`+878 / -27` строк):

### `open` (модули программ, свободно для роя)
- `src/game/programs/relay_logic.cpp` (`+7`) — запись `ProgramEffectKind::PowerGrid` в `settle_relay`.
- `src/game/programs/valve_balance.cpp` (`+13`) — запись `ProgramEffectKind::PressureVent` в `settle_valve`.
- `src/game/programs/signal_tuner.cpp` (`+15/-2`) — запись `ProgramEffectKind::SignalIntel` в `settle_tuner`.
- `src/game/programs/tape_decrypt.cpp` (`+17/-2`) — запись `ProgramEffectKind::TapeAccess` в `settle_tape`.

### `shell` (оболочка приложения)
- `src/app/app_ui_dispatch.h` (`+10/-1`) — передача `TriggerSystem&`, `ProgramWorldState&`, `doorDirty`, изменяемых ссылок `nav`/`doors`/`chron` в `GameUiDispatchCtx`.
- `src/app/app_ui_dispatch.cpp` (`+80/-4`) — вызов `settle_program_board_consequence` при завершении окна программы, вывод строки итога в окне программы, показ `SamosborForecast` в Журнале и Хрущнете.
- `src/app/main.cpp` (`+4/-1`) — экземпляр `ProgramWorldState programWorld{}`, проброс `triggers`/`programWorld`/`doorDirty` в `GameUiDispatchCtx`, плюс исправление предсуществующей ошибки сборки из коммита `9a82d838` (лишняя `}` на строке 1840).

### `core` (кандидат ветки `marko/core-*` на ревью владельца ядра)
- `src/game/program_window.h` (`+41`) — POD-типы `ProgramOutcomeKind`, `ProgramEffectKind`, `ProgramOutcome`, 4 POD-байта в `SessionBoard`, inline `session_record_outcome`. Список `#include` не менялся.
- `src/game/session.h` (`+3`), `src/game/session.cpp` (`+44`) — 1 внешняя дверь `session_claim_outcome`.
- `src/game/container.h` (`+4`), `src/game/container.cpp` (`+47`) — 1 внешняя дверь `container_unlock_near`.
- `src/game/samosbor.cpp` (`+12/-1`) — исправление предсуществующего бага линковки: `samosbor_wave`, объявленная в `samosbor.h:196` и вызываемая из `trigger.cpp:147`, ранее лежала внутри безымянного `namespace {}`. `samosbor.h` не трогался.
- `src/game/trigger.h` (`+154/-2`), `src/game/trigger.cpp` (`+437/-4`) — таблица `kProgramConsequenceTable[5]`, POD `ProgramWorldState`, `SamosborForecast`, публичные `TriggerSystem::fired`/`mark_fired`, и 3 внешние двери: `program_apply_session_consequence`, `program_format_forecast_ru`, `program_format_report_ru`.

Итого по ядру: **5 минимальных ортогональных дверей**, **0** возвратов `SessionProgramHooks`, **0** новых `#include` в `src/game/programs/*`, **+0** писателей столбцов реестра.

---

## 5. Доказательства и замеры (`ДО → ПОСЛЕ`)

### 5.1. Доска ядра (`python tools/code_map.py --numbers` и `--core`)
- **ДО (`5d21e439`):** `GIGA_BOARD link=off-nm writers=218`
- **ПОСЛЕ (`marko/core-programs-world-consequences-b26-b27`):** `GIGA_BOARD link=off-nm writers=218` (**+0 писателей**)
- Типов в обращениях к реестру: `80`, пар «тип — модуль с изменяемым доступом»: `298`, избыток над одним хозяином: `218` (без изменений).

### 5.2. Компиляция MSVC (`Windows MSVC /std:c++latest /W4 /WX`)
- Все 10 изменённых TU (`session.cpp`, `relay_logic.cpp`, `valve_balance.cpp`, `signal_tuner.cpp`, `tape_decrypt.cpp`, `samosbor.cpp`, `container.cpp`, `trigger.cpp`, `app_ui_dispatch.cpp`, `main.cpp`) скомпилированы под `cl /nologo /Zs /std:c++latest /EHsc /W4 /WX /wd4100 /wd4244 /utf-8 /D_CRT_SECURE_NO_WARNINGS` — **exit 0 (0 ошибок, 0 предупреждений)**.
- Отдельный сырой прогон `/W4` без `/wd4244` по нашим 8 игровым TU подтвердил **0 предупреждений C4244** в изменённом коде (единственное C4244 в заголовках — предсуществующее `src/game/npc_pool.h:92`).

### 5.3. Структурные гейты
- `cmake -P tools/check_row_law.cmake` → **PASS** (`structs=41 contours=42`).
- `cmake -P tools/check_csv_columns.cmake` → **PASS** (`covered=30/45 columns=285 live=230 gen=45 writeonly=2 dead=8`).
- `cmake -P tools/check_source_rules.cmake` → **PASS** (`files_scanned=568`, `GIGA_CONTENT_WALL ledger=0 names_in_code=0`, `GIGA_MODULE_WORDS headers=47 declared=683 used=67`, `GIGA_COMMENTS lines=2159/2425 tails=1951/2212`).
- `cmake -P tools/check_ladder.cmake` → **+0 новых нарушений** (ровно те же 6 предсуществующих ошибок из `5d21e439`: `npc_pool_wire`, `trigger_table -> trigger`, цикл `demand`/`needs`/`trigger`/`trigger_table`, не относящиеся к нашим правкам).
- `cmake -DGIGA_ROOT=. -P tools/check_core_lock.cmake` → ожидаемые `8` срабатываний строго по правилу `writer marko1olo -> core` на перечисленных 8 файлах ядра (как и положено для ветки `marko/core-*` по `AGENTS.md` §6), ноль нарушений по `open`/`shell`/закрытым таблицам.

### 5.4. Живой скомпилированный SUT (реальные `.obj` ядра, НЕ source-grep)
Собран и выполнен бинарный тест `test_programs_world_b26_b27.exe` поверх скомпилированных `.obj` из этого worktree (`session`, `relay_logic`, `valve_balance`, `signal_tuner`, `tape_decrypt`, `samosbor`, `container`, `trigger`, `network`, `damage`, `room`, `ranged_table`, `item_table`, `interact_table` + `giga_game.lib`/`giga_core.lib`):

```text
NEON50_SUT_RESULT checks=166 failures=0
```

Проверено 6 сценариев:
1. `test_relay_logic_win_fail_and_idempotency` — провал (`ElectricArc` + кулдаун без вечного лока), победа (`network_set_node_enabled` + `network_cell_powered == true` + `Door` + `Chronicle` + `deed_xp_step`), повтор на той же сессии (идемпотентность), повторная победа в новой сессии на том же терминале (анти-фарм).
2. `test_valve_balance_win_and_fail` — провал (`GasHiss` + реальное падение `pool.hp(plr.id)` через `apply_damage`, 512 атомов газа на месте), победа (512 атомов `MatPhase::Gas` стравлены в `kCellAir`, `dirtyCells` непустой, `Chronicle` + XP).
3. `test_signal_tuner_win_and_fail` — провал (`CanClatter`, прогноз пуст), победа (точный `SamosborForecast` сверен с `samosbor_wave`, форматирование `Пеленг (этаж ...)`, `Chronicle` + XP).
4. `test_tape_decrypt_win_fail_and_floor_fallback` — провал (`LiftBell`, сейф остаётся заперт), победа (фолбэк по всему этажу находит сейф в 40 м и снимает замок до `kNoCond`, `CrateOpen` + `Chronicle` + XP), 5 повторных побед подряд дают 0 лишнего XP и 0 дублей в `Chronicle`.
5. `test_dice_has_no_terminal_side_effects` — победа в костях даёт `ProgramEffectKind::None` и ноль побочных эффектов в мире.
6. `test_spam_reentrancy_and_save_roundtrip` — блокировка рекурсии (`activeDepth = 1`), 50× спам одной сессии (0 повторов), 10× спам провалов внутри кулдауна (1 шум), побайтовый POD-раундтрип `ProgramWorldState`, и полный раундтрип `TriggerSystem::save_journal` → `load_journal` с новым EnTT-идентификатором терминала на той же клетке после перезагрузки/возврата на этаж (`alreadySolved == true`, `xpPublished == 0`).
