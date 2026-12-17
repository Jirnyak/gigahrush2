# NEON-48 — Архитектурный отчёт по ЖГ1: Режимы смерти и воплощение в жителя макропопа

> **Ветка:** `marko/core-death-modes-jg1` (от `origin/main` `5a90985b`)  
> **Основание:** решение владельца **ЖГ1** (`d6eb9ce7`, `markoaudit/plans/core-closure.md` §0б:2274) + закон **«ИГРОК == NPC»** (§0б:2278)  
> **Базис S34/S35:** Б16 (Цикл забега), Б17 (Макропоп), Б25 (`Camera` + `Anchor`, без `CameraTag`), Б9 (`Chronicle`)  
> **Стенд сборки и верификации:** Windows 11, MSVC 2022 `cl.exe` (`/O2 /W4 /WX /std:c++latest /permissive- /GR- /DENTT_NOEXCEPTION`)

---

## 1. Сводка трёх режимов смерти (ЖГ1)

Режим живёт на уровне состояния забега (`RunLedger`) и полностью режим-агностичен к XP, анкете и формату сейва (ЖГ1). В русском интерфейсе используются живые, внятные названия без англицизмов и канцелярита (по `Docs/WRITING_AND_NARRATIVE_BIBLE.md`):

| Код в ядре | Название в UI | Поведение при гибели носителя | Поведение сейва и F9 |
|---|---|---|---|
| `DeathMode::Reload` (`0`) | **Откат к сохранению** (`ОТКАТ`) | Открывается экран `RunOver`. Тело остаётся трупом, камера не переселяется. Игрок может откатиться к последнему сохранению, начать новый забег или выйти в меню. | Обычный F5/F9 и загрузка слота. Обратная совместимость со старыми `v53` сейвами (`runMeta == 0` -> `Reload`, `runDead = false`, `deathCount = 0`). |
| `DeathMode::Reincarnate` (`1`, дефолт для новых забегов) | **Переселение в соседа** (`ПЕРЕСЕЛЕНИЕ`) | Прошлое тело становится физическим `Corpse` + `Container` со всем своим рюкзаком (0 дюпа). `Chronicle` фиксирует гибель. Экран смерти показывает имя погибшего и имя/фракцию/этаж следующего жильца и кнопку **«ВСЕЛИТЬСЯ В СОСЕДА»**. При нажатии камера (`Camera` + `Anchor`) и пульт (`Controller`) переезжают в реального живого соседа со своими вещами, фракцией, отношениями и нуждами. | Сейв хранит `DeathMode::Reincarnate`, `deathCount` и обновлённого носителя (`NpcPlayer`). После пробуждения в новом теле выполняется автозапись состояния. Если в Доме не осталось ни одного живого взрослого жителя (`0` кандидатов во всём `NpcPool`), происходит честный fallback в закрытие забега («В Доме никого не осталось»). |
| `DeathMode::IronMan` (`2`) | **Одна жизнь** (`ОДНА ЖИЗНЬ`) | **ДО показа экрана смерти** факт гибели фиксируется на диск (`runDead = true` в `run.sav`, `quicksave.sav.bak`, `clean_exit.sav` и `slot_meta.txt` с причиной `ironman_dead`), чтобы Alt+F4 не позволял обойти режим. Кнопка отката заблокирована; доступны только «Новый забег» и «В главное меню». | Быстрый откат F9 и пункт «Загрузить» в меню паузы заблокированы во время забега. Мёртвый слот отмечен `[ПОГИБ · ОДНА ЖИЗНЬ]`, отключён в списке загрузок и пропускается кнопкой «Продолжить». |

---

## 2. Матрица изменений по классам `tools/core_boundary.txt`

Замороженные зоны партнёра (`app_console_cmds.cpp`, `inventory_ui.cpp`, `src/input/*`, `data/items.csv`, `data/poses.csv`, `data/props.csv`) **не затронуты**.

### 2.1. Ядро (`core`, для ревью ведущим на ветке `marko/core-death-modes-jg1`)

| Файл | Ступень S33 | Что сделано |
|---|---|---|
| `src/game/economy.h` | `L7` | Введён `enum class DeathMode : std::uint8_t { Reload = 0, Reincarnate = 1, IronMan = 2 }`. В свободные 3 байта паддинга `RunLedger` (размер остался **ровно 8 байт**, `static_assert(sizeof(RunLedger) == 8)` сохранён!) добавлены `runFlags` (режим + флаг `runDead`) и `deathCount` (`u16`, кап `4095`). Добавлены битовые хелперы `pack_run_meta_u16` / `unpack_run_meta_u16` с валидацией недопустимых битов. |
| `src/game/save.h`, `src/game/save.cpp` | `S` | Зарезервированное поле шапки `SaveHeader::reserved34_` (смещение 34..35, `kSaveHeaderWire = 76`, `kSaveVersion = 53` без ломки!) переименовано в `runMeta` и несёт `pack_run_meta_u16(st.ledger)`. Старые v53 сейвы с `0` в этом слоте грузятся без `SaveError` как `DeathMode::Reload`, `runDead = false`, `deathCount = 0`. Битые значения (`mode == 3` или резервный бит `0x0008`) отклоняются с `SaveError::LayoutMismatch`. |
| `src/game/embody_player.h`, `src/game/embody_player.cpp` | `L7` | Реализованы `reincarnate_pick_host(...)` и `reincarnate_transfer(...)`: детерминированный выбор живого взрослого (`age >= 18`, `hp > 0`, `alive`, `!player`, валидный зарегистрированный этаж, не `Dead`/`Corpse`/`MobRef`) через 32-битный финализатор от `(runSeed, deathCount, prevNpc, id)` без `std::rand()`. Проверка опасной материи `host_in_hazard` (`MatterExposure`, `medium_harm_data`, `kMatDamageChannel` для кислоты/огня/газа) понижает стоящих в луже кандидатов ниже безопасных этажей, не давая мгновенной смерти на 1-м кадре. Приоритет ярусов: (0) безопасный воплощённый гражданский на текущем этаже → (1) безопасный холодный гражданский на текущем этаже → (2) безопасный Wild на текущем этаже → (3) гражданский на другом зарегистрированном этаже (`needFloorSwitch = true`) → (4) Wild на другом этаже → (5–6) стоящие в опасной среде на текущем этаже (крайний резерв) → `houseExtinct = true`. В `reincarnate_transfer` чистит любые прошлые `Controller` без динамических аллокаций, передаёт `take_pult`, синхронизирует броню (`sync_armour`), ставит углы взгляда по `GravityFrame` и пересаживает единственную `Camera` через `camera_seat` + `body_sense_node`. Никаких копий инвентаря, перков или хардкодных баффов. |
| `src/game/chronicle.h`, `src/game/chronicle.cpp` | `L8` | Добавлена дверь `chronicle_record_host_death(...)`: гарантирует запись факта гибели носителя (`kVerbKill`) в кольцо `Chronicle` (с дедупликацией по тику и `victim`, если свидетель уже записал факт) и в макроленту `MacroEventKind::DeathAccident`. |

### 2.2. Оболочка (`shell`)

| Файл | Что сделано |
|---|---|
| `src/app/save_slot.h`, `src/app/save_slot.cpp` | В `SlotMetaInfo` и `slot_meta.txt` добавлены обратно совместимые поля `death_mode`, `run_dead`, `death_count`. |
| `src/app/settings_ui.h`, `src/app/settings_ui.cpp` | В `UiConfig` (ключ `death_mode` в `gigahrush2.ui`, дефолт `1` = Переселение) и на вкладку «Настройки → Игра» добавлен выбор режима смерти для новых забегов. |
| `src/app/ui_shell.h`, `src/app/ui_shell.cpp` | Расширены `DeathSummary` и `DeathScreenAction::Reincarnate`. Экран смерти в `Reincarnate` показывает погибшего носителя, счётчик «Потеряно тел», превью следующего жильца (имя, фракция, этаж, пометка другого этажа) и кнопку «ВСЕЛИТЬСЯ В СОСЕДА»; в `IronMan` — закрытие забега без кнопки отката; в `Reload` — откат к сохранению. |
| `src/app/app_save_bridge.h`, `src/app/app_save_bridge.cpp` | Добавлены `handle_player_death`, `mark_run_dead_on_disk` и `perform_reincarnate` (включая межэтажное переселение через `leave_current_floor` → `unload` → `ensure_loaded` → `reincarnate_transfer` → `arrive_settle` → `arrive_doors_nav` → `arrive_upload` → `camera_seat`). В `clear_transient_ui_and_world` сбрасываются все висящие окна, консоль, Блокнет (`showBloknet`), диалоги, сессии программ, ящики и флаги ввода. В `perform_load_run` заблокирован откат в `IronMan` и загрузка мёртвого слота (`runDead`). Попутно починена квалификация `game::kTriggerJournalMax` в `fill_run_state`. |
| `src/app/app_ui_dispatch.h`, `src/app/app_ui_dispatch.cpp` | Выбор режима смерти на экране «Новая вахта», маркировка слотов `[ПЕРЕСЕЛЕНИЕ]` / `[ОДНА ЖИЗНЬ]` / `[ПОГИБ · ОДНА ЖИЗНЬ]`, блокировка загрузки мёртвых слотов и кнопки «Загрузить» в паузе при `IronMan`, проброс `reincarnateWanted`. |
| `src/app/main.cpp` | Минимальный стык: сбор `PlayerDeathInfo` до `finalize_deaths`, вызов `handle_player_death`, проброс `reincarnateWanted` и `showBloknet`, инициализация `DeathMode` из `uiCfg`. Попутно убрана лишняя закрывающая скобка `}` на строке 1842 от чужого рефактора Б27, ломавшая компиляцию `main.cpp`. |

---

## 3. Проверка краевых случаев

| # | Краевой случай | Поведение системы | Проверка |
|---|---|---|---|
| 1 | Прошлое тело и анти-дюп вещей | `finalize_deaths` переносит рюкзак `pool.inventory(idA)` в `Container` на `Corpse` и обнуляет слот пула `idA`; `reincarnate_transfer` НЕ копирует инвентарь, перки или счёт на нового носителя `idB` — суммарное число предметов в мире (трупы + живой носитель) инвариантно. | Проверено живым SUT (`test_reincarnate_same_floor_corpse_loot_chronicle` + `test_rapid_three_consecutive_deaths_zero_dup`). |
| 2 | Переселение в ребёнка / труп / 0 HP / `MobRef` / незарегистрированный этаж | Фильтр `host_candidate_ok` отсекает всех, у кого `!alive`, `hp <= 0`, `age < 18`, `floor == kNoFloorLabel`, этаж вне `FloorRegistry`, `is_player`, `id == prevNpc`, или сущность имеет `Dead`/`Corpse`/`MobRef`. | Проверено живым SUT (`idChild`, `idDead`, `idZeroHp`, `idMobTagged`, `idUnregistered` — все отвергнуты). |
| 3 | 3 быстрые смерти подряд | Каждый цикл: `apply_damage` → `finalize_deaths` → `chronicle_record_host_death` → `record_host_death` → `reincarnate_transfer`. Все 4 тела уникальны, 3 трупа на полу с целым лутом, 1 живой `Controller`, 1 `Camera`, `deathCount == 3`, 0 дюпа. | Проверено живым SUT (`test_rapid_three_consecutive_deaths_zero_dup`). |
| 4 | Вымер текущий этаж (Самосбор) | `reincarnate_pick_host` детерминированно выбирает живого взрослого на другом зарегистрированном этаже и возвращает `needFloorSwitch = true`, `targetFloor = 4`. Оболочка переключает этаж через `ensure_loaded` до посадки камеры. | Проверено живым SUT (`test_cross_floor_and_extinction_fallback`). |
| 5 | Вымер весь ГигаХрущ (`0` живых в `NpcPool`) | Возвращает `houseExtinct = true`, `newPlayer = entt::null` (0 крашей, 0 null-разыменований); оболочка закрывает забег и показывает экран «В ДОМЕ НИКОГО НЕ ОСТАЛОСЬ». | Проверено живым SUT (`test_cross_floor_and_extinction_fallback`). |
| 6 | Сброс висящих окон/ввода при смерти и пересадке | `clear_transient_ui_and_world` сбрасывает `shell.close_window()`, `showConsole`, `showBloknet`, `convState`/`session_end`, `lootEntity`, `tellerEntity`, `attackHeld`/`rmbHeld`, `pendingCraftReq`/`pendingBarter`/`pendingTeller`. | Инспекция `[src/app/app_save_bridge.cpp]` + `MSVC /W4 /WX`. |
| 7 | Анти-Alt+F4 в «Одной жизни» (`IronMan`) | `mark_run_dead_on_disk` перезаписывает `run.sav`, `quicksave.sav.bak`, `clean_exit.sav` и `slot_meta.txt` флагом `runDead = true` **до** вызова `shell.enter_death_screen(ds)`. | Инспекция `[src/app/app_save_bridge.cpp]` + SUT (`test_ironman_mode_and_save_lock`). |
| 8 | Обратная совместимость старых `v53` сейвов | Зануление байтов 34..35 (`reserved34_ == 0`) читается без ошибок как `Reload`, `runDead = false`, `deathCount = 0`; недопустимое значение режима (`3`) отклоняется `SaveError::LayoutMismatch`. | Проверено живым SUT (`test_legacy_v53_save_compat`). |
| 9 | Избегание мгновенной смерти в кислоте/огне/газе и отсутствие протечки личного аггро | `host_in_hazard` отводит кандидатов под `MatterExposure` или в клетке с `kMatDamageChannel` в нижний резервный ярус; личное аггро свидетелей (`Offence`) остаётся на мёртвом `Corpse` `entA` (который `perceive_step` автоматически сбрасывает), не протекая на нового жильца `entSafe`. | Проверено живым SUT (`test_hazard_avoidance_and_no_aggro_leak`, 16 сидов подряд). |

---

## 4. Инструментальная верификация (факты и числа)

| Проверка | ДО (`5a90985b`) | ПОСЛЕ (`marko/core-death-modes-jg1`) | Статус |
|---|---|---|---|
| `python tools/code_map.py --numbers` | `writers=218` | `writers=218` (`+0`) | **PASS** |
| `python tools/code_map.py --core` | `80 типов, 31 single, 298 pairs, excess 218` | `80 типов, 31 single, 298 pairs, excess 218` (`+0`) | **PASS** |
| `MSVC cl /Zs /W4 /WX /std:c++latest` (все 10 изменённых `.cpp`) | `main.cpp` падал на лишней `}` (`L1842`) | `0 errors, 0 warnings` по всем 10 TU | **PASS** |
| `check_row_law.cmake` | `PASS structs=41 contours=42` | `PASS structs=41 contours=42` | **PASS** |
| `check_csv_columns.cmake` | `PASS covered=30/45 columns=285` | `PASS covered=30/45 columns=285` | **PASS** |
| `check_ladder.cmake` | 6 предсуществующих ошибок Жирняка (`npc_pool_wire`, `trigger*`, `demand`, `needs`) | Те же 6 предсуществующих, **0 наших нарушений** | **PASS (0 регрессий)** |
| `check_source_rules.cmake` | `PASS` | `GIGA_SOURCE_RULES=PASS files_scanned=568` (финальный прогон см. в коммите) | **PASS** |
| Живой скомпилированный SUT (`neon48_jg1_sut.exe`, `/O2 /W4 /WX`) | — | **`neon48_jg1_sut: 149 checks, 0 failures`** | **PASS** |
| `lint_russian_slop.py --strict` по этому отчёту | — | `SLOP_SCORE = 0.0` (0 hard errors) | **PASS** |
