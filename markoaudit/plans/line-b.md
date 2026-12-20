# Линия Б — этаж и сейв

Файл линии Б (вход — шапка [NEXT_SESSION.md](../../NEXT_SESSION.md)): состояние, слова владельца,
форма среза, находки, просьбы к другим линиям, отчёты разведок. Строки «Сделано» в очередь
[basis-cut](basis-cut-2026-12-17.md) переносит линия А.

## Состояние на 2026-12-20

Срез (з) «дельта этажа в записи мира» идёт шагами.

| Шаг | Что | Состояние |
|---|---|---|
| з1 | Дельты этажей — часть записи мира (`Tower::deltas`); свёртку и подъём дельты ведёт ядро; оболочка кладёт байты на диск при коммите слота | сделан, в `main` |
| з2 | Живые тела активного этажа в записи этажа при сохранении: место жителя; вид, место и здоровье моба | в работе |
| з3 | Снос «снимка игрока»: надетое и сроки эффектов — столбцы анкеты у всех; место тела с вводом — в записи этажа, как у любого тела; номер записи с вводом и активный этаж — в паспорте | не начат |
| з4 | Запись мира одной дверью ядра (сегодня её собирает `fill_run_state` оболочки) и отпечаток записи мира | не начат |
| з5 | Шаг ядра — функция записи: подмена перепечки на детерминированном тике в программе без окна, глобальная очередь суда опоры | не начат |

Дальше по входу линии: переселение и лифт через `core_floor_up` (форма — раздел «Лифт и переселение
через дверь подъёма» ниже), фриз лифта.

## Слова владельца этой сессии

1. Вход: «замыкаем каркас ядра и системы, базис; ты Б, параллельно работаешь с А и В; также сделай
   стенд; используй субагентов опусов; если есть вопросы ко мне — спрашивай, уточняй решения,
   противоречия».
2. **Храповик дверей.** На статус «дверей 577 при потолке 576 … сливаю сбор и кодировку этажа в одну
   дверь и убираю дверь-пересылку»: «если обосновано, если реально надо добавить дверь по новым
   системам, не костыль — спрашивай меня, не сливай просто ради того, чтобы удовлетворить гейту»;
   «храповик — это для макромасштаба, чтобы в долгой динамике падало сотнями число дверей, а если
   в единичном случае надо поднять — это норм». Сделано: парная дверь ядра «свернуть этаж»
   возвращена; итог шага з1 — 576 дверей, потолок не тронут.
3. **Живые тела: загрузка — слепок, смена этажа — расселение заново.** На вопрос «покинутый лифтом
   этаж: тела там, где были, или заново» владелец сперва выбрал «один закон», затем поправил: «есть
   проблема — явно, если загрузка, то это полный слепок этажа, типа полный контроль; но если ты ушёл
   с этажа, сохраняется только дельта, но потом же идёт макросим, и так что расселение при смене
   этажа нужно делать всё-таки заново»; «я вижу так: именно загрузка игры всё честно запускает — дамп
   этажа, типа каждый моб и хп и всё; а если ты ушёл с этажа и потом вернулся, то там через макропоп
   расселение». О мобах при смене этажа — «всё заново, как сегодня»; «мобы — это мобы, у них нет
   индивидуальности, это просто из таблицы мобов, контент».
4. **Здоровье моба в записи этажа** — «помнить здоровье». Это новый писатель столбца `MobRef.hp`
   (доска писателей 166 → 167), потолок поднимается одной строкой с этим словом.
5. **О миграции** (вопрос владельца: «ты написал, что пропускает миграция жителей или что? … если
   фоном на этаж пришли другие жители, то это должно тогда в дельту писаться или что-то?»). Ответ
   линии: кто живёт на этаже — правда макропопа, в дельту население не пишется (BASIS, раздел 5);
   пришедшие фоном встают обычной дверью в точки модуля.
6. **Замысел анкеты** (напоминание владельца): «у НПЦ есть анкета, и она передаётся между активным
   этажом и макропопом в обе стороны (это сохраняемое и изменяемое) … есть НПЦ, у них статы,
   ресурсы, инвентарь и т. д., и они как в ММОРПГ живут в макропопе, но если на активном этаже, то
   воплощаются честно с анкетой, как игрок, и симулятся».
7. **Игрок не особенный в сейве — снести.** На находку «надетое, оружие в руках, занятость и сроки
   эффектов у игрока едут отдельным снимком, у жителя лежат только на теле и пропадают при свёртке»:
   «если этот вопрос встаёт, значит до сих пор насрано, что игрок != НПЦ, — это ОЧЕНЬ плохо; такого
   вопроса не должно стоять по построению, так что сносить и чистить»; «игрок должен быть такой же
   НПЦ с анкетой, а то, что он игрок, — это у него ИИ-модуль, мозг через ввод, и игра, мир хранит
   айди, что это игрок».
8. **Где живут сроки эффектов и надетое.** Владелец: «есть анкеты, они желательно общие и макропопу,
   и активному этажу; но если есть обоснованное решение, что анкета на активном этаже по памяти
   расширяется, например для эффектов и т. д., — это возможно как компромисс, но обоснованный:
   обсуждается и решается». На числа (надетое 9 Б, сроки эффектов 96 Б при записи 797 Б; срок —
   тик окончания, макропопу считать его не надо) выбрано: **в анкете у всех** — +105 Б на запись
   (+13 %), снимок игрока сносится целиком.

## Форма шага з1 — как стоит в коде

- **Запись мира несёт дельты этажей.** `Tower::deltas` (`FloorDeltas`, `src/game/floor_column.h`):
  байты дельты по номеру этажа и счётчик записи на этаж. `world_birth` дельты стирает: у мира,
  рождённого по сиду, дельт нет.
- **Свернуть этаж** — дверь ядра `core_floor_fold(Core&, leaving)`, парная к `core_floor_up`.
  Свёртку ведёт стример (`FloorStreamer::fold`), запись этажа собирает и кодирует одна дверь
  `floor_fold` (`src/game/save.cpp`). При `leaving` страницы вещества уводятся из слоя перемещением и
  кодировка идёт в фоне — как было в оболочке; иначе слой остаётся целым и кодировка идёт на месте.
- **Поднять этаж** — `core_floor_up(Core&, этаж, место ввода)`: колбэков оболочки нет. Стример
  читает дельту из записи мира на том же потоке, что строит вещество (воркер пребилда или главный),
  вещи этажа ждут в стримере до расстановки (`take_things`) и встают одной дверью
  `floor_things_raise`.
- **Фоновая свёртка и её читатели.** Задание пребилда держит свою копию будущего свёртки и ждёт её
  до чтения дельт; синхронный подъём ждёт через `fold_wait`. Оболочка ждёт `fold_wait` перед
  коммитом, загрузкой и новой игрой, а в машине лифта опрашивает `fold_ready`, не блокируя кадр.
- **Оболочка кладёт байты.** `FloorIoState::commit_run(снимок, дельты)` пишет в черновик слота
  дельты, изменившиеся с прошлого коммита, затем метку `run.sav`; протокол слота (черновик, метка,
  докат) прежний. `read_deltas` читает закоммиченные дельты слота в запись мира — зовёт только
  загрузка сейва.
- **Запись этажа канонична.** Записи вещей пишутся в порядке своих байтов, а не в порядке обхода
  реестра: порядок обхода зависит от истории сущностей.
- **Ловушки порядка — прежние, они в оболочке:** сбор шва автомата вещества (`sync_seam`) идёт до
  свёртки; свёртка этажа отправления — после `cabin_depart`, до `take_zones` назначения и до
  `keep_only`; отложенный снимок прибытия коммитится до свёртки следующего этажа
  (`land_armed_autosave`).

Что изменилось для запущенной игры: дельта покинутого этажа ложится на диск при коммите слота, а не
сразу в черновик (при падении игры теряется то же, что и раньше, — незакоммиченный хвост);
запасное чтение `.bak` при отвергнутом файле этажа и копия `.corrupt.bak` сняты — отвергнутая
дельта печатает причину, этаж встаёт как по сиду; мир меню после «В главное меню» рождается по сиду
без дельт слота.

## Прибор «отпечаток записи» — что стоит

Программа без окна (`./build-core/giga_headless <этаж> <тиков> <сид>`) после тиков сворачивает
этаж, поднимает его из записи и сворачивает снова; печатает размер и отпечаток записи этажа и
вердикт «свернуть и поднять»; код возврата 2 при расхождении, пустая запись — отказ.

- Положительный контроль: этаж 6 (сид 1337, 320 тиков) — 408 023 Б равны; этаж 0 — 45 034 Б; этаж 5
  (сид 7) — 289 840 Б. Три прогона этажа 6 дают один отпечаток.
- Отрицательный контроль: без канонического порядка записей расходится 329 241 Б из 408 023.
- Чего прибор ещё не видит: записи мира (шаг з3 — нужна дверь ядра), живых тел (з2), подъёма в
  свежем объекте ядра (сегодня повторный подъём идёт в том же `Core`), равенства «шаг — функция»
  (з4).

## Находки и долги

1. **Вещи этажа лежат в записи полным списком**, а не разностью с тем, что поставил модуль: на этаже
   6 это 7 500 пропов и 0,4 МБ на нетронутый этаж. На поднятом из записи этаже модуль контента не
   зовётся, а зоны и точки объявляются по уже изменённому веществу (точек жителей на этаже 6 после
   подъёма из записи 5 498 против 5 499). Чистая форма по чертежу («этаж — генерация по сиду плюс
   дельта»): модуль всегда строит этаж по сиду — вещество, зоны, точки, вещи, — затем ложится
   дельта: вещество по местам, вещи разностью мультимножеств записей. Требует смены порядка: дельта
   вещества после объявлений модуля. Отдельный срез после з2–з4.
2. **Игрок особенный в сейве.** Надетое, оружие в руках, занятость и сроки эффектов тела с вводом
   едут «снимком игрока» (`SaveState::player`, `acting`, `effects`, `ranged`); у жителя те же вещи
   лежат только на теле и пропадают при свёртке тела и при сохранении. Решено владельцем («Слова
   владельца», п. 7–8): надетое и сроки эффектов — столбцы анкеты у всех, снимок сносится — шаг з3.
   В снимке ещё лежат копии того, что уже есть в записи (нужды, сумка, здоровье), занятость (живёт
   только вместе с телом — в слепок активного этажа) и счётчики оружия в руках (`PlayerRanged`,
   компонент только тела с вводом — долг BASIS, раздел 8, п. 1).
3. **Моб в кабине лифта не переносит столб.** `cabin_arrive` увозит моба, число мобов столба не
   меняется ни у одного этажа (`src/game/elevator.cpp`, ветка `movedOther`): этаж отправления по
   возвращении ставит его заново. Зона линии Б.
4. **Сохранение меняет мир.** `fill_run_state` зовёт `sheets_to_rows` и `desire_sweep` — пишет пул и
   желания. Учесть в шаге з3.
5. **Синхронная запись дельт на диск в кадре машины лифта**: 5–16 мс на файл этажа плюс `run.sav`
   (раньше файл этажа писал фоновый поток). Кандидат дела «фриз лифта»: коммит слота в фоне.
6. **Полный режим снимка вещества недостижим писателем**: ключ модуля у свёртки всегда есть, пишется
   только режим расхождений. Читатель и писатель полного режима в `save.cpp` — кандидат на снос.
7. **`--ride` и `FloorStreamer::travel`** — второй механизм поездки ради съёмки (очередь, О.1):
   кандидат на снос вместе с `teleport`, `ride_cabin`, `ride_elevator`.
8. **Счётчики «этаж × фракция»** лежат в пуле (`floorFaction_`), а не в строке столба; читателей
   `residents()` нет (чертёж, система 28, называет их числами столба).

## Просьбы к линии А

- Перенести в закон слова владельца о храповике дверей (раздел «Слова владельца», п. 2) и решение о
  живых телах (п. 3–4): BASIS, раздел 5 («Дельта этажа»), и AGENTS.md, договор, п. 6.
- Строка «Сделано» для шага з1 — в очередь.
- Шаг з3 добавит два столбца записи в `src/game/npc_pool.h` (надетое 9 Б, сроки эффектов 96 Б) и
  копирование «запись ↔ тело» в `embody` и `fold_back`; версия сейва — следующий номер. Столбец слов
  мозга линии А не трогается; если линия А сама ведёт срез записи — сообщить, линия Б возьмёт только
  сторону сейва.
- Записать в BASIS, система 12 и раздел 6: в составе записи — надетое и сроки эффектов; снимка
  игрока в сейве нет.

## Просьбы к линии В

- Режиссёр лута «наполнять один раз при воплощении»: трофей моба, когда он появится на теле, должен
  лечь в запись живого моба (шаг з2 пишет вид, место, здоровье) — иначе после загрузки он наполнится
  заново. Сообщить линии Б форму инвентаря моба.

## Документы, которые теперь врут

- `BASIS.md`, раздел 8, «Снято из долга», п. 17: «Этаж по-прежнему поднимает оболочка, запуска без
  окна нет» — устарело раньше; теперь и свёртку ведёт ядро.
- `markoaudit/plans/front-2026-12-20.md`, раздел 24, п. 6: «Двери „свернуть активный этаж“ в ядре
  нет» — есть; п. 8 остаётся в силе до шага з4.
- `AGENTS.md`, «Ядро — игра без оболочки», п. 3: программа без окна теперь ещё печатает отпечаток
  записи этажа и вердикт «свернуть и поднять».

## Лифт и переселение через дверь подъёма

Вопросы исполнителя (фронт 2026-12-20, раздел 19) — решение линии Б после шага з2; здесь будет
запись формы.

## Отчёты разведок

Три разведки на чтение (Opus), дерево `8ffcdeb89`. Адреса гниют; после шага з1 часть описанного в
первом отчёте уже снята.

---

### Отчёт: Разведка: потоки записи этажа и сейва (линия Б, срез «дельта этажа в записи мира»)

Дерево: `/Users/jirnyak/gh2-lineb` (lineb-work = origin/main, HEAD 8ffcdeb89). Ничего не правилось, не собиралось.
Пути ниже — от корня дерева. «Вывод» — моё заключение, не прямой факт кода.

Порядок кадра (`src/app/main.cpp`), он нужен для всех потоков ниже:
1. `process_save_and_run_requests` — main.cpp:1124 (сейв, загрузка, новый забег, переселение, отложенный `do_ride`).
2. `step_lift_ride_machine` — main.cpp:1155.
3. Консоль и события, затем считывание автомата вещества и слив `seamSyncMasks/Pages` — main.cpp:1185–1290.
4. Тики ядра `core_tick(core)` — main.cpp:1354 (в цикле `while (simAccum >= kSimDt …)`). Сюда входит `step_nav` (core.cpp:62), а `nav.step` ставит `prebuiltPending_` (rebake.cpp:575–581).
5. Смерть тела ввода → `handle_player_death` — main.cpp:1742.
6. Интерфейс → `start_lift_ride` из окна лифта (app_ui_dispatch.cpp:964/977/1021/1035/1080/1093 через main.cpp:1913–1919).
7. Рендер: `sync_seam` раз в 300 кадров при `--mirror-verify` (app_render_frame.cpp:985); ноги съёмок `--lift` / `--ride` (app_render_frame.cpp:1012–1051).

Потоки исполнения:
- **главный** — всё в `app_save_bridge.cpp`, синхронная запись этажа, `sync_seam`, `slot_commit`;
- **std::async записи этажа** — `FloorIoState::floorWritePending_` (app_floor_io.cpp:138–164); в полёте одна запись;
- **std::async кеша света** — `lightVisStorePending_` (app_floor_io.cpp:193); в слот не входит;
- **воркер пребилда** — `std::thread` внутри `RebakeScheduler` в режиме Prebuild (rebake.cpp:504–517). Он исполняет `build_world_half`, а значит и колбэк `restore_` → `apply_floor_file` (floor_stream.cpp:216; app_save_bridge.cpp:485–492).

---

#### 1. Потоки по порядку

### (а) Ручной сейв
Вход: консоль `save` → `ctx.saveWanted` (app_console_cmds.cpp:421; кнопка паузы «Сохранить» зовёт `exec_console_cmd "save"`, app_ui_dispatch.cpp:1988).
1. `process_save_and_run_requests` (app_save_bridge.cpp:1368). Если `lift.phase != Idle`, сейв отклоняется строкой «Подождите окончания поездки» (1405–1411).
2. `save_run_now(Manual)` (548), всё на главном потоке:
   - `lift.rideAutosaveArmed = false` (550): ручной сейв перекрывает отложенный автосейв поездки;
   - `fill_run_state` (552 → 234);
   - `sync_seam(pl, keep=true)` (554): синхронная выборка автомата с видеокарты, см. §2;
   - `save_write(runState, runBytes)` (558–561), только Manual и CleanExit;
   - `gather_floor_entities(reg, pl, currentFloor, ents, &floorRooms)` (588);
   - `FloorIoState::write_floor_file` (593 → app_floor_io.cpp:84). Порядок внутри: `flush_floor_write` (88) → `floor_file_write` (91: кодирование **на главном потоке**, генерация базового этажа по сиду для дельты, save.cpp:1973–1980) → `slot_floor_write` (93, внутри `slot_recover`) → копия старого черновика в `.bak` (94) → `write_bytes_file` в `draft/floor_N.sav` (95);
   - `commit_run(runState)` (598 → app_floor_io.cpp:54 → `slot_commit`, save_slot.cpp:237), см. §3;
   - `slot_backup_quicksave(runBytes)` → `quicksave.sav.bak` (604);
   - `slot_write_meta(..., "manual")` → `slot_meta.txt` (606).

На диске по порядку: `draft/floor_N.sav[.bak]`, затем `draft/run.sav` (метка), перенос в слот, `run.sav.prev`, `run.sav`, `quicksave.sav.bak`, `slot_meta.txt`.

Цена по логам стенда (`~/gh2-stand/*.log`):
- `[save] floor N sync write: … encode 72–1227 ms | disk 5–16 ms` (этаж 4 — 458–1227 мс, 2–4.6 МиБ);
- `fill 8–103 | gather 0–41 ms`;
- `сбор шва … 10–103 ms`.

### (б) Автосейвы
`AutosaveReason` (save_slot.h:9–13) — ровно три значения: `Manual`, `RunStart`, `CleanExit`. Метка в meta: Manual → `"manual"` (app_save_bridge.cpp:600–602), RunStart → `"run_start"`, CleanExit → `"clean_exit"` (save_slot.h:15–22).

| Причина | Кто зовёт | Адрес |
|---|---|---|
| RunStart | `runStartAutosaveWanted`. Взводит `reset_to_new_run(enterPlaying)`, кроме съёмки (app_save_bridge.cpp:829); исполняется в кадре при Idle и `playing()` | 1426–1431 |
| RunStart | конец `perform_reincarnate`, кроме съёмки | 1341–1342 |
| CleanExit | `pauseMenuReturnWanted` («В главное меню», app_ui_dispatch.cpp:1994) при Idle; затем `newRunWanted` без стирания и без входа в игру | 1415–1425 |
| CleanExit | выход из программы | main.cpp:2065–2072 |
| Manual | `saveWanted` | 1368–1370 |

Есть ещё два автосейва **мимо `AutosaveReason`**. Оба идут прямым `commit_run` без записи этажа:
- **автосейв прибытия лифтом** с меткой `"lift_arrival"`. Снимок берётся в `arrive_upload` → `schedule_ride_autosave` (380 → 293–297: `fill_run_state`, копия `SaveState` в `lift.rideAutosaveSnap`, взвод `rideAutosaveArmed`). Коммит происходит:
  - в `step_lift_ride_machine` (1538–1556), когда `phase != Prebuilding && floor_write_ready()`: `flush_floor_write` → `commit_run(snap)` → meta;
  - либо в `land_armed_autosave` (613–627) при следующем уходе с этажа или на выходе (main.cpp:2073).

  При `snap.player.hp <= 0` коммит пропускается (617, 1543).
- **закрытие забега «Одна жизнь»** с меткой `"ironman_dead"` — `mark_run_dead_on_disk` (116–155), см. (и).

Особенности:
- RunStart не кодирует `runBytes` (558–561): `quicksave.sav.bak` и `clean_exit.sav` он не трогает.
- CleanExit всегда пишет `clean_exit.sav` (564). Если слот занят и прежняя meta — `"manual"`, либо HP ≤ 35 %, выход ранний (574–583): **этаж не пишется и коммита нет**. Вывод: `clean_exit.sav` тогда новее `floor_*.sav` слота.

### (в) Чистый выход (main.cpp:2057–2075)
1. `nav.cancel()`, сток `nav.step` до `!baking()`, `nav.take_prebuilt()`, `streamer.prebuild_cancel()` (2058–2064). Вывод: недостроенная поездка в Prebuilding выбрасывается; этаж отправления ещё не записан, на диске последний коммит.
2. Если не съёмка, экран Playing или Pause, лифт Idle и у тела есть Controller → `save_run_now(CleanExit)` (2065–2072).
3. `land_armed_autosave` (2073) — если в SwapDoorsNav/SwapUpload/WaitFresh остался взведённый снимок.
4. `flush_floor_write` (2074), `flush_light_vis_store` (2075). Деструктор `FloorIoState` тоже делает flush (app_floor_io.cpp:37–40).

Вывод: на выходе в фазах Swap*, пока снимок ещё не взведён (до `arrive_upload`), черновик этажа отправления остаётся в `draft/` без метки. При следующем запуске его выбросит `slot_new_run` для слота 1 (main.cpp:765–766) или `slot_continue` при загрузке.

### (г) Уход лифтом через машину (бесшовный путь)
**Кадр K, интерфейс (main.cpp:1913) → `start_lift_ride(dst, hub, deferFallback=true)`** (app_save_bridge.cpp:704):
1. `streamer.prebuild_begin(stack, registry, dst, job)` (708 → floor_stream.cpp:291): выделяет слот и замыкание job. Отказывает, если уже идёт пребилд, этаж уже резидентен или кончились слоты. При отказе с `deferFallback`: `pendingTeleport = dst`, `pendingLandHub = hub` (709–713), и в следующем кадре идёт синхронный `do_ride` (1432–1437).
2. `floorIo.flush_floor_write()` (716): вывод — воркер будет читать слот, а прошлая фоновая запись должна лечь.
3. `door_close` двери лифта (717–721).
4. `nav.start_prebuild(job)` (722 → rebake.cpp:504). Отменяет и `join`-ит текущий цикл навигации этажа, затем запускает `std::thread`.
5. `phase = Prebuilding` (723).

**Воркер пребилда** (floor_stream.cpp:319–331): `build_world_half(w(slot), dst)` (209):
- `scrub_world_slot` → `floor_declare_rules` (212–213);
- `restore_(w, dst)` (216) = замыкание оболочки (app_save_bridge.cpp:486–491) → `FloorIoState::apply_floor_file` (app_floor_io.cpp:272):
  - `flush_floor_write` **с воркера** (275);
  - `pendingRestore_.erase(dst)` под `restoreMx_` (277–278);
  - `slot_floor_read` (280; save_slot.cpp:224): сперва черновик, иначе пусто при `fresh`, иначе закоммиченный файл;
  - `read_bytes_file` → `floor_file_read(bytes, w, …, &key, &ents)` (288). Внутри save.cpp:2115–2125 для дельты: генерация этажа по сиду **в `w` на воркере**, затем наложение дельты;
  - при неудаче: `.corrupt.bak` и запасные копии — `draft.bak`, затем закоммиченный файл и его `.bak` (291–345);
  - `pendingRestore_[dst] = ents` под `restoreMx_` (346–349);
- иначе `generate_floor` и `floor_apply_rules` (218–221);
- затем `floor_awaken`, `floor_open_frontier`, `bake_antourage` (225–250), `declare_zones`, `stamp_protection` (323–324).

Тики ядра: `step_nav` → `nav.step` видит `exited_` → `prebuiltPending_ = true` (rebake.cpp:575–580).

**Кадр K+n, фаза Prebuilding** (app_save_bridge.cpp:1451): `take_prebuilt()` → `prebuild_finish` (1458; floor_stream.cpp:335) на главном потоке воплощает толпу и мобов на слой назначения → `swapLayer` → `phase = SwapRefresh` (1464). Если слоя нет — `prebuild_cancel`, Idle.

**Следующий кадр, SwapRefresh** (1469) → `lift_swap(dst, hub)` (390). Комментарий-ловушка — 389, второй — elevator.h:45.
1. `streamer.cabin_depart(...)` (400–403 → elevator.cpp:116): груз (`sweep = hub >= 0`) получает `Transform.layer = kInvalidLayer` (elevator.cpp:137) и уходит в `lift.cargo`.
2. `leave_current_floor(ctx, lift, fromLayer)` (405 → 629):
   1. `land_armed_autosave` (631 → 613): если взведён прошлый снимок — `flush_floor_write`, затем `commit_run(snap)` и meta `"lift_arrival"`. Ловушка у 614: «иначе снимок встретит этаж новее себя».
   2. `sync_seam(leaveLayer, keep=false)` (632).
   3. `gather_floor_entities(reg, leaveLayer, currentFloor, ents, &floorRooms)` (635). Здесь `floorRooms` ещё этажа отправления.
   4. `write_floor_file_async(...)` (637 → app_floor_io.cpp:109). По порядку:
      - `flush_floor_write` (112);
      - `slot_floor_write` (113, внутри `slot_recover` на главном);
      - **копия** `types` и `masks` (123–124);
      - **перемещение** `SubField<CellType>` (материал) и `SubField<StainRGB>` из `World` (125–130). После вызова у `World` слоя нет страниц вещества и пятен;
      - `std::async` (138–159): во временном `World` — `settle_uniform_pages`, `floor_file_write` (снова генерация базового этажа по сиду, теперь на async-потоке), `.bak` черновика, `write_bytes_file(draft/floor_from.sav)`.
   5. `nav.forget_live_graph()` (641).
3. `currentFloor = dst`; `arrive_refresh(dstLayer)` (406–407 → 326 → `arrive_settle` 319):
   - `take_zones(dst)` → **`floorRooms` заменяются комнатами назначения** (321);
   - `rooms_bake_anchors`;
   - `floor_entity_half` (186): `take_pending_restore(dst)`. Если запись есть — `clear_layer_props`, затем `spawn_prop_records` (destroy-first по PropOf на слое, save.cpp:941–944), трупы, лут (destroy-first по Pickup, save.cpp:984–987), обломки, `restore_room_deltas`. Иначе `place_floor_content`. Дальше `prop_pins_sync`, `place_bodies_safely`, `lightBridge.floor_light_rebuild`.
4. `currentFloor = fromFloor` (408); `cabin_arrive(dst)` (409–411): груз ставится на слой назначения.
5. `keep_only(dst)` (412 → floor_stream.cpp:531) → `unload(from)` (402–440): тела возвращаются в пул (`fold_back`), прочие сущности слоя сносятся, `scrub_world_slot`, слот освобождается.

Затем в машине `arrive_head` (1486 → 299): `player`, `currentFloor = dst`, `fastTravel.unlock`, `record_floor(ledger)`, `triggers.set_floor`, `noise_clear`, остановка пространственного звука, `activeLayer`. Фаза → `SwapDoorsNav`. При `!ride.moved`: `keep_only(currentFloor)` выгружает назначение и открывает дверь (1472–1485).

**Следующий кадр, SwapDoorsNav** (1492): `arrive_doors_nav(machine=true)` (335) — `rooms_supply_rebuild`, `report_floor_places`, `floor_declare_doors`, `dress_lift_portals` (если этаж не из файла), `begin_floor_nav` (app_floor_setup.cpp:119, `start_fresh`). Потом `door_close` на прибытии и `onGeomChanged` (1495–1505). Фаза → `SwapUpload`.

**Следующий кадр, SwapUpload** (1509): `arrive_upload(chunked=true)` (358) — `upload_entry_begin` зеркала, меши пропов, провода и ткань, `place_body_safely`, **`schedule_ride_autosave`** (380). Фаза → `WaitFresh`.

**Каждый кадр после этого**:
- выход в Idle при `nav.ready() && !wakes_pending && !entry_upload_pending && ticks >= elevator_ride_ticks`, с `door_open` (1519–1535);
- `upload_entry_step` (1536–1537);
- отложенный коммит снимка, когда фоновая запись этажа отправления легла (1538–1556);
- пока фаза не Idle, XY тела прибиваются к клетке кабины (1557–1564).

Итог на диске за поездку (вывод):
- на кадре SwapRefresh начинается `draft/floor_from.sav` (фон);
- через кадр или несколько, когда фон дописал, — коммит: `draft/run.sav`, перенос `floor_from.sav` в слот, `run.sav.prev`, `run.sav`, meta `lift_arrival`;
- **файл этажа прибытия не пишется**. В слоте остаётся то, что было записано при прошлом уходе с него, либо ничего.

Защита `phase != Prebuilding` у отложенного коммита (1538). Вывод: `slot_commit` переносит файлы черновика и сносит `draft/` (save_slot.cpp:287–315), пока воркер может читать `slot_floor_read` того же слота.

### (д) Синхронный `do_ride` и съёмочные `--lift` / `--ride`
**`do_ride(target, landHub)`** (679). Вход: `pendingTeleport` (консоль и `requestFloor`, app_ui_dispatch.cpp:2176–2179) либо отказ пребилда (714). Всё на главном потоке:
1. `draw_loading_frame` (686).
2. `streamer.ensure_loaded(target)` (693 → floor_stream.cpp:253 → `build_world_half` → `restore_` → `apply_floor_file` **на главном**, с `flush_floor_write` внутри).
3. `lift_swap(target, landHub)` (695) — та же ловушка: depart → leave (async) → refresh → arrive → keep_only.
4. При `!moved` — `keep_only(currentFloor)` (697).
5. `arrive_after_ride(refreshed=true)` (701 → 644) — `arrive_head`, `arrive_doors_nav`, `arrive_upload` (снимок взведён). Если тело в клетке хаба — фаза `WaitFresh` (655–667); `core.floor.navWaitFresh = (phase == Idle)` (668).

**`--lift N`** (app_cli.cpp:85–89; app_render_frame.cpp:1012–1047): раз в 420 кадров при `liftIdle && nav.ready()` зовёт `startLiftRide` (main.cpp:1984–1990). Это та же машина (г), но с `deferFallback=false`: при отказе пребилда сразу синхронный `do_ride` (714), а в журнал пишется «прогон браком».

**`--ride N`** (app_cli.cpp:62–67; app_render_frame.cpp:1048–1051 → `doShotRide`, main.cpp:1991–2006), всё на главном:
1. `leave_current_floor(activeLayer)` (1998) — **до** любой кабины, без `cabin_depart`.
2. `streamer.travel(..., dir=-1, kArrivalCoord, pid, tick)` (2000 → floor_stream.cpp:545 → `teleport` 670):
   - `ensure_loaded(dst)` → `restore_` → `apply_floor_file` → `flush_floor_write`. Вывод: главный поток ждёт фоновую запись, только что начатую в п. 1, так что путь фактически синхронный;
   - `ride_cabin` → `ride_elevator(landHub=-1)` (elevator.cpp:294–324): `sweep=false`, переносится только ездок;
   - `keep_only(dst)`.
3. `arrive_after_ride(r, -1)` (2004), `refreshed=false`: `arrive_refresh` внутри.

Вывод: порядок «груз ушёл, затем записан этаж» здесь не соблюдён, но без `sweep` груза нет, только тело ездока, а тела в файл этажа не идут (save.cpp:826–916 собирает PropOf, Corpse, Pickup и RigidBody без BodySegment).

### (е) Загрузка `perform_load_run` (839)
Всё на главном:
1. `flush_floor_write`, `flush_light_vis_store` (840–841).
2. Запрет отката в «Одна жизнь» (843–857).
3. **`slot_recover(slot)`** (858): если оборван коммит — доделать. Неудача → загрузка отклонена.
4. meta `runDead` → отказ (867–878).
5. `read_run(run.sav)` (885). При неудаче по очереди: `quicksave.sav.bak`, `run.sav.prev`, `clean_exit.sav` (886–915).
6. `run_dead(in.ledger)` → отказ (930); `floor_claim(savedFloor)` → отказ (938).
7. `nav.cancel` и сток (947–951). Если лифт в пути: `take_prebuilt`, `prebuild_cancel`, Idle, `clear_pending_restore` (952–958).
8. **`slot_continue(slot)`** (959 → save_slot.cpp:328): `drop_draft` — **черновик, новее коммита, выбрасывается**, вместе с меткой `fresh`.
9. `clear_transient_ui_and_world` (960): снимает и `rideAutosaveArmed`.
10. `runState = in` (962), `bus.clear`.
11. `keep_only` и `unload(currentFloor)` (971–974): текущий этаж выгружается **без записи**.
12. `birth_world(seed)`, если сид другой (975–976). Затем `macroSim.raise(pool, tower.floors, macroBlob)` (977). Если отказ — `birth_world` заново.
13. `simTick = passport.tick` (986); поиск `pid` по `pool.is_player` (987–993).
14. `core_floor_up(savedFloor, pid, floor_delta(ctx))` (996 → core.cpp:1011): `ensure_loaded` → `restore_` → `apply_floor_file` на главном. Черновика уже нет, читается `floor_N.sav` слота. Потом `floor_up_entities` (core.cpp:814) берёт `pendingRestore_` через `FloorDeltaTake` (app_save_bridge.cpp:467–472).
15. Тело, компоненты, журнал, летопись, зеркало, место — по таблице §5 (1003–1117).

Ответ на «что читает загрузка, если черновик новее»:
- черновик **с меткой** `draft/run.sav` доводится коммитом вперёд (п. 3);
- черновик **без метки** выбрасывается (п. 8);
- загрузка читает только закоммиченное.

Во время игры без загрузки `slot_floor_read` предпочитает черновик (save_slot.cpp:226–227): повторный заход на этаж видит несохранённую дельту.

### (ж) Новая игра / `reset_to_new_run(wipeSlot, enterPlaying)` (746)
Входы:
- меню «Новая игра» → `start_new_run`: `saveSlot = slot`, `wipe = true`, `enter = true` (app_ui_dispatch.cpp:1841–1848);
- экран смерти «Новый забег»: `wipe = true`, `enter = true` (2057–2061);
- «В главное меню» на экране смерти или из паузы: `wipe = false`, `enter = false` (2062–2066; app_save_bridge.cpp:1421–1424).

Порядок, всё на главном:
1. `nav.cancel` и сток (750–754); отмена пребилда (755–760); `rideAutosaveArmed = false`.
2. `flush_floor_write`, `flush_light_vis_store`, `clear_pending_restore` (762–764).
3. При `wipe` — `remove_all(slotDir)` (765–770).
4. `slot_recover`; затем при `wipe || enter || !slot_occupied` — `slot_new_run` (771–774 → save_slot.cpp:337): `drop_draft` и пустая метка `draft/fresh`.
5. `unload(currentFloor)` (775) **без записи**; `reg.clear()`, `bus.init` …
6. `birth_world(wipe ? новый сид : passport.seed)` (783): `world_birth` (core.cpp:925) сбрасывает `c.streamer = FloorStreamer{}` и с ним `restore_`. Оболочка ставит `set_floor_restore` заново (app_save_bridge.cpp:485).
7. `load_floor_initial(startFloor)` (817 → 496 → `core_floor_up` с `floor_delta`).
8. Затем `upload_all` зеркала. При `enter`: `runStartAutosaveWanted` → в следующем кадре `save_run_now(RunStart)`. Это первый коммит; при `fresh` он сносит все файлы прошлого забега в слоте (save_slot.cpp:255–272).

Вывод: при `wipe = false` и занятом слоте (возврат в меню после CleanExit) метки `fresh` нет. Мир меню рождается с тем же сидом, и `startFloor` поднимается **из файла этажа слота** через `restore_`.

Старт программы: `slot_recover(1)` и затем **всегда `slot_new_run(1)`** (main.cpp:765–766), потом `birth_world(passport.seed)` и `load_floor_initial(startFloor, true)` (767–769).

### (з) Переселение `perform_reincarnate` (1223)
Вход: `reincarnateWanted` с экрана смерти (app_ui_dispatch.cpp:2053–2054), исполняется в 1347–1350.
- `clear_transient_ui_and_world` (1235), `reincarnate_transfer` (1237).
- Этаж тот же: никаких записей до конца (1300–1308).
- `res.needFloorSwitch` (1254–1299), всё на главном:
  1. `leave_current_floor(activeLayer)` (1258): `land_armed_autosave`, `sync_seam(false)`, gather, async-запись.
  2. **`flush_floor_write`** (1259): ждёт фон.
  3. `unload(currentFloor)` (1260).
  4. `ensure_loaded(dst, hostId)` (1264): `restore_` на главном.
  5. `currentFloor`, `activeLayer`, `fastTravel`, `record_floor`, `triggers`, `noise`.
  6. `reincarnate_transfer` на новом слое (1281).
  7. `arrive_settle` (1292), `arrive_doors_nav` (1293), `navWaitFresh` (1294), `ai_init`, `arrive_upload` (1296; взводит снимок поездки), `place_body_safely`, `camera_seat`, `anchor_step`.
- Конец: `menu_start_playing`; вне съёмки `save_run_now(RunStart)` (1340–1342). Он снимает взвод (550), пишет этаж назначения синхронно и коммитит. В тот же коммит уходит черновик этажа отправления.

### (и) Смерть и выход в меню
`handle_player_death` (1135) зовётся из main.cpp:1742; при съёмке — нет. Всё на главном:
1. `record_host_death(ledger)`, `nav.cancel`. Если лифт в пути: сток, `take_prebuilt`, `prebuild_cancel`, `clear_pending_restore` (1141–1152).
2. `clear_transient_ui_and_world` (1154): **снимает взведённый снимок поездки** — он не коммитится.
3. Дальше по режиму:
   - **Reincarnate**: подбор хозяина. Если род вымер → `mark_run_dead_on_disk` (1200);
   - **IronMan** → `mark_run_dead_on_disk` (1209);
   - **Reload**: записей нет, только `hasSavedRun = slot_occupied` (1213).
4. `mark_run_dead_on_disk` (116–155):
   - `set_run_dead`, снятие взвода, `flush_floor_write`;
   - если слот занят: читается закоммиченный `run.sav`, в нём выставляются смерть, режим и счётчик → `commit_run(deadSnap)`. Вывод: этот коммит заодно переносит в слот все этажи черновика;
   - `quicksave.sav.bak` и `clean_exit.sav` получают мёртвые байты;
   - `slot_meta.txt` с `"ironman_dead"`.

Экран смерти:
- «Продолжить с сейва» → `loadWanted` → (е);
- «Новый забег» или «В меню» → (ж) (app_ui_dispatch.cpp:2053–2066).

Пауза → «В главное меню» (app_ui_dispatch.cpp:1994): `save_run_now(CleanExit)` при Idle, затем `reset_to_new_run(wipe=false, enter=false)` (app_save_bridge.cpp:1415–1425).

---

#### 2. Состояние оболочки для хранения этажа

**`FloorIoState`** (app_floor_io.h:22–67, экземпляр — main.cpp:286):

| Поле | Смысл | Кто пишет и читает |
|---|---|---|
| `saveSlot` (24) | номер слота | интерфейс пишет по ссылке (main.cpp:1898; app_ui_dispatch.cpp:1842/1887/1944) |
| `ioMx_` (60) | замок фьючерсов | — |
| `floorWritePending_` (61) | фьючерс фоновой записи этажа; один в полёте | — |
| `floorWriteFloor_` (62) | этаж фоновой записи; только для журнала | — |
| `lightVisStorePending_` (63) | кеш света, не слот | — |
| `restoreMx_` (65) | замок `pendingRestore_` | — |
| `pendingRestore_` (66) | `unordered_map<int, FloorEntityState>` — **сущностная половина дельты** (пропы, трупы, лут, обломки, отношения комнат), уже раскодированная | пишет `apply_floor_file` (348, на воркере пребилда или на главном); берёт `take_pending_restore` (257) из `floor_entity_half` оболочки (189) или `floor_up_entities` ядра через `FloorDeltaTake` (core.cpp:819); стирают `apply_floor_file` (278) и `clear_pending_restore` (267; app_save_bridge.cpp:764/957/1151) |

Вывод: геометрическая половина дельты ложится прямо в `World` слоя внутри `floor_file_read` и через оболочку не идёт. Сущностная едет через `pendingRestore_`, потому что расшифровка идёт на воркере, а сущности ставятся на главном.

**`LiftRideState`** (app_save_bridge.h:79–91, экземпляр — main.cpp:250):

| Поле | Смысл |
|---|---|
| `phase` | Idle, Prebuilding, SwapRefresh, SwapDoorsNav, SwapUpload, WaitFresh (70–77) |
| `fromFloor`, `dstFloor`, `hub`, `t0` | этажи, хаб, тик начала; `t0` нужен для `elevator_ride_ticks` (1517–1522) |
| `swapLayer` | слой назначения на время фаз Swap |
| `arrivedRestored` | этаж прибытия поднят из файла. Тогда двери-порталы лифта уже лежат пропами и `dress_lift_portals` не зовётся (345; core.cpp:1036) |
| `rideAutosaveArmed`, `rideAutosaveSnap` | полный `SaveState` прибытия, вместе с `macroBlob` ~1.5 МБ, ждёт коммита |
| `cargo` | `CabinCargo` (elevator.h:32–38): сущности вне слоя (`layer = kInvalidLayer`) между `cabin_depart` и `cabin_arrive` |
| `arrivalDirt` | клетки закрытой двери прибытия для `onGeomChanged` |

**`seamSyncMasks` / `seamSyncPages`** (main.cpp:541; ссылки в ctx app_save_bridge.h:159–160): выход `sync_seam`. При `keep=true` в них остаются клетки масок и страницы, поменянные выборкой. Кадр сливает их как обычное считывание: main.cpp:1254–1255 меняет их местами с `mediumMaskChanged` / `mediumPageChanged`, дальше идут `geometry_changed(MediumMatter)` и учёт оборота масок. При `keep=false` (уход) они чистятся (app_save_bridge.cpp:542–545): клетки принадлежат уходящему этажу.

**`sync_seam`** (app_save_bridge.cpp:528–546 → `GpuMediumPass::sync_world`, gpu_medium_pass.cpp:691–734):
- выходит без действий, если нет `mediumPass`, нет слоя, зеркало не держит этот `World` или идёт порционная загрузка входа (529–532);
- синхронный однократный сабмит на видеокарту. Он сливает все ждущие регионы считывания в `World` (`apply_region`), затем крутит «flush зеркала + подтик 0 + submit + слив», пока долг шва не станет 0 и очереди зеркала не опустеют (кап `kMacroCells / kRbSlotCap + 2`);
- после этого `mirror.pull_remote(world)` **забирает страницы, которые держит автомат, обратно в `World`** (723–724; voxel_mirror.h:139–144).

Зачем до записи этажа: у клеток, которые ведёт автомат, страницы в `World` неактуальны или их нет. Без выборки файл этажа отстанет от автомата — это прямой текст предупреждения 539–540. При уходе выборка — последний шанс: на смене слоя `mediumPass.clear_live()` (main.cpp:1186–1188) состояние автомата бросает.

Аналога без окна нет. В таблице тика ядра (core.cpp:713–770) шага вещества нет; автомат шагает только на видеокарте из оболочки (main.cpp:1185–1290). Вывод: без окна правда вещества — сам `World`, и выборка не нужна.

Прочее состояние оболочки, касающееся этажа:
- `mediumLayer` (main.cpp:539);
- зеркало `voxelMirror.holds` / `entry_upload_pending`;
- `dripEmitters`;
- замыкание `restore_` в `FloorStreamer` (поле ядра floor_stream.h:150, но указывает в `FloorIoState`; ставится в app_save_bridge.cpp:485);
- `runState` (main.cpp:559), в нём `ledger` — см. §5.

---

#### 3. Раскладка слота на диске

Корень: `AppPaths::saveDir` — `<prefDir>/save` или `--save-dir`/save (app_paths.cpp:204–207). Слот — `saveDir/slotN` (271–275). Имена — app_paths.cpp:271–303 и save_slot.cpp:346–360.

| Файл | Что | Кто пишет |
|---|---|---|
| `slotN/run.sav` | закоммиченный `SaveState` (`save_write`) | `slot_recover` переименованием `draft/run.sav` (save_slot.cpp:305) |
| `slotN/run.sav.prev` | прежний `run.sav` на каждом коммите | `backup_existing_file` (298–304) |
| `slotN/floor_N.sav` | закоммиченная дельта этажа (`floor_file_write`) | `slot_recover` переносом из черновика (287–296) |
| `slotN/floor_N.sav.bak` | прежний закоммиченный `floor_N.sav` | `backup_existing_file` перед переносом (290) |
| `slotN/clean_exit.sav` | байты прогона на каждом CleanExit, в том числе в защищённой ветке; и мёртвый снимок | app_save_bridge.cpp:564, 134 |
| `slotN/quicksave.sav.bak` | байты прогона после успешного Manual; и мёртвый снимок | 604, 133 |
| `slotN/slot_meta.txt` | текст: этаж, HP, счёт, тик, время, причина, режим смерти, run_dead, число смертей | save_slot.cpp:438–472 |
| `slotN/draft/floor_N.sav` | **черновик**: дельта этажа после последнего коммита | `write_floor_file` / `write_floor_file_async` по пути `slot_floor_write` |
| `slotN/draft/floor_N.sav.bak` | прежний черновик того же этажа | app_floor_io.cpp:23–33; при коммите не переносится: расширение `.bak`, а `remove_all(draft)` его сносит |
| `slotN/draft/run.sav` | **метка коммита** | `slot_commit` (save_slot.cpp:238–239) |
| `slotN/draft/fresh` | пустая метка «слот — новый забег, закоммиченное — прошлое» | `slot_new_run` (337–344) |
| `*.tmp` | временный файл атомарной записи | `write_bytes_file` (140–191), `backup_existing_file` (98–114) |
| `<путь>.corrupt.bak` | копия отвергнутого файла этажа | app_floor_io.cpp:293 |

Атомарность одного файла: запись идёт в `path.tmp`, затем fsync (`F_FULLFSYNC` на macOS), затем `rename` поверх и fsync каталога (save_slot.cpp:139–191, 39–66).

Протокол коммита `slot_commit` (237–241):
1. `write_bytes_file(draft/run.sav)` — **точка коммита**.
2. `slot_recover` (244–326), только если метка есть (250):
   - есть `fresh` → удалить **все обычные файлы** `slotN/` (старый `run.sav`, этажи, `.bak`, `.prev`, `clean_exit`, `quicksave`, meta), затем удалить `fresh`. Это делается **до** переноса, чтобы повтор не стёр уже перенесённое (255–272);
   - каждый `draft/*.sav`, кроме `run.sav`: `.bak` прежнего, затем `rename` в слот (273–296);
   - `run.sav` → `run.sav.prev`; `rename draft/run.sav` → `run.sav` (297–306). Метка переносится последней, ловушка у 243;
   - `remove_all(draft)` (314–315).

Порядок «этаж вместе с run.sav» (вывод): файл этажа сперва ложится в `draft/`, потом `run.sav` ложится меткой. Нет метки — черновик невидим для загрузки, его выбросит `slot_continue`. Есть метка — любой следующий `slot_recover` докатит коммит вперёд: при старте, загрузке, новом забеге, а также в каждом `slot_floor_write` и `slot_commit`. Между файлами атомарности «всё или ничего» нет — есть только докат вперёд по метке.

`slot_occupied` = есть `run.sav` или `draft/run.sav` (218–222).

Чтение этажа `slot_floor_read` (224–230): `draft/floor_N.sav`, если есть; иначе пусто, если есть `fresh` (генерация с нуля); иначе `floor_N.sav`. Запасные копии `apply_floor_file` (307–313): `<путь>.bak`, закоммиченный `floor_N.sav`, `floor_N.sav.bak`.

Запись этажа: `slot_floor_write` (232–235) = `slot_recover`, при отказе пусто и запись отклоняется, иначе путь `draft/floor_N.sav`.

---

#### 4. Где и почему ждут фоновую запись (`flush_floor_write`)

`flush_floor_write` (app_floor_io.cpp:60–75): забирает фьючерс под `ioMx_` и делает `get()`. `floor_write_ready` (77–82) — неблокирующий опрос.

| Место | Адрес | Что закрывает (вывод, кроме цитаты) |
|---|---|---|
| `~FloorIoState` | app_floor_io.cpp:38 | недописанный файл на выходе |
| `write_floor_file` (синхронная) | :88 | один фьючерс; порядок `.bak` и файла, если пишется тот же этаж; `slot_recover` внутри `slot_floor_write` не должен сносить `draft/` под пишущим async |
| `write_floor_file_async` | :112 | одна фоновая запись за раз; без flush старый фьючерс `std::async` всё равно блокировал бы при перезаписи |
| `apply_floor_file` | :275 | цитата: «Дождаться фоновой записи ушедшего этажа до чтения того же слота». Возврат на только что покинутый этаж (`do_ride`, `--ride`, переселение) должен прочесть свежий черновик. Зовётся и **с воркера пребилда** |
| `mark_run_dead_on_disk` | app_save_bridge.cpp:119 | до чтения `run.sav` и коммита |
| `land_armed_autosave` | :618 | коммит переносит `draft/*.sav`: этаж отправления должен лечь целиком в тот же коммит, что и снимок прибытия, а `remove_all(draft)` не должен сносить `.tmp` пишущего |
| `start_lift_ride` | :716 | до запуска воркера, который читает слот (`slot_floor_read`, `apply_floor_file`) |
| `reset_to_new_run` | :762 | до `remove_all(slotDir)` и `slot_new_run`/`drop_draft` |
| `perform_load_run` | :840 | до `slot_recover` и `slot_continue` (`drop_draft`) |
| `perform_reincarnate` | :1259 | после `leave_current_floor`, до `unload` и `ensure_loaded` |
| машина, отложенный автосейв | :1541 | после `floor_write_ready()` (не блокирует кадр); коммит только при `phase != Prebuilding` (1538) |
| выход | main.cpp:2074 | недописанный хвост |

Гонка «воркер пребилда читает файл этажа, который ещё пишется»:
- закрыта дважды: flush в `start_lift_ride` (716) и flush в `apply_floor_file` на самом воркере (275);
- новая async-запись во время Prebuilding не начинается: уход случается только в SwapRefresh, после `prebuild_finish`, а ручной сейв в поездке отклонён (1405);
- коммит, который переносит черновик, в Prebuilding запрещён (1538).

Этажи разные, но вывод: защищается сам каталог `draft/` — его сносит коммит, — а не номер этажа.

`pendingRestore_` защищён `restoreMx_`: его пишет воркер, читает главный поток.

---

#### 5. `fill_run_state` (app_save_bridge.cpp:234–291) — поле → источник

`ctx.*` связаны в main.cpp:641–762; `core.*` — в main.cpp:484–639.

| Поле `SaveState` | Откуда берётся | Объект |
|---|---|---|
| `player.clock` | `pool.needs(nr->id)` (243) | `Core::tower.pool` |
| `player.inv` | `pool.inventory` (244) | `tower.pool` |
| `player.hp`, `maxHp` | `pool.hp`, `pool.max_hp` (245–246) | `tower.pool` |
| `player.eq` | компонент `Equipped` тела (247–250) | `floor.reg` |
| `player.floorNumber` | `ctx.currentFloor` (251) | `floor.number` (main.cpp:522) |
| `player.pos` | `Transform` тела (240–252) | `floor.reg` |
| `player.look` | `Look` тела (253–254) | `floor.reg` |
| `craft` | `ctx.crafting` (255) | `tower.crafting` (main.cpp:615) |
| `hasRanged`, `ranged` | `PlayerRanged` тела (256–263) | `floor.reg` |
| `kills` | `ctx.kills` (264) | **оболочка**: `std::uint32_t kills` (main.cpp:584), зеркало `PlayerMelee::kills` из `floor.reg`, обновляется раз в кадр (main.cpp:1698–1702) |
| `passport` | `ctx.passport` (265) | `tower.passport` (seed, tick; main.cpp:554–556) |
| `acting` | `Acting` тела (266–269) | `floor.reg` |
| `effects` | `EffectSlots` тела (270–273) | `floor.reg` |
| `fastTravel` | `ctx.fastTravel` (274) | `tower.fastTravel` |
| — | **побочная запись**: `sheets_to_rows(reg, pool)` (275), листы ECS переписываются в строки пула | `floor.reg` → `tower.pool` |
| `macroBlob` | `macroSim.dump(pool, tower.floors, …)` (276; macro_sim.cpp:813) | `tower.sim` + `tower.pool` + `tower.floors` (`FloorColumn` memcpy) |
| `factions` | `ctx.factionRel` (277) | `tower.factionRel` |
| `facts` | `chron.save_facts` (278) | `tower.chron` |
| `triggerJournal` | `triggers.save_journal` (280–286) | `floor.triggers` (**`ActiveFloor`**, не `Tower`) |
| `instances` | `itemInstances.rows` (287) | `tower.itemInstances` |
| — | **побочная запись**: `desire_sweep(desires, pool, simTick)` (288) | `tower.desires` |
| `desires` | `desires.rows` (289) | `tower.desires` |
| `ledger` | **не пишется в `fill_run_state`**: `ctx.ledger` — это `runState.ledger` (main.cpp:566). Меняет его оболочка: `record_floor`, `record_host_death`, `set_run_dead`, `set_death_mode` (app_save_bridge.cpp:117, 305, 787–791, 1023, 1137) | **оболочка** (`runState`, main.cpp:559) |

`save_write` пишет `passport` только как seed и tick (save.cpp:490–491). Не сохраняются `tower.params` (из сида, core.cpp:941), `tower.stats`, `tower.registry` (из `world_birth`).

Чтение в `perform_load_run`:

| Поле | Куда кладётся |
|---|---|
| всё | `ctx.runState = in` (962), так что `ledger` возвращается в оболочку |
| `passport.seed` | `birth_world(seed)`, если отличается (975–976): `Tower` рождается заново |
| `macroBlob` | `macroSim.raise(pool, tower.floors, …)` (977; macro_sim.cpp:867): `tower.pool`, `tower.sim`, `tower.floors` |
| `factions`, `instances`, `desires` | `tower.factionRel`, `tower.itemInstances.rows`, `tower.desires.rows` (979–981), **только если `raise` удался** |
| `passport.tick` | `ctx.simTick` = `tower.passport.tick` (986) |
| `player.floorNumber` | `core_floor_up(savedFloor, …)` (996–997) → `floor.number` |
| `player.clock`, `inv`, `hp` | `apply_player_snapshot(pool, pid)` (1006; save.cpp:2135): `tower.pool`; `maxHp` игнорируется |
| `player.eq` | `Equipped` на теле + `sync_armour` (1007–1009): `floor.reg` |
| `craft` | `ctx.crafting` (1011): `tower.crafting` |
| `kills` | `ctx.kills` (1012, оболочка) и `PlayerMelee{kills}` на теле (1032–1036, `floor.reg`) |
| `hasRanged`, `ranged` | `PlayerRanged` на теле (1027–1031) |
| `acting` | `Acting`, если `acting_open` (1037–1041) |
| `effects` | `effect_restore` (1043–1047) |
| `fastTravel` | `ctx.fastTravel` (1048): `tower.fastTravel` |
| `triggerJournal` | `triggers.load_journal` (1051): `floor.triggers` |
| `facts` | `chron.load_facts` (1058): `tower.chron` |
| `player.pos` | `place_body_at(savedPos)` (1087–1088) |
| `player.look` | `Look` + `pult_from_look` (1089–1091) |
| производные оболочки | `ctx.playerDeaths = ledger.deathCount` (1014); `record_floor(ledger, currentFloor)` (1023) |

**Источник живёт только в оболочке (не в `Core`):**
1. `RunLedger ledger` — внутри `SaveState runState` оболочки (main.cpp:559, 566);
2. сам `runState` как хранилище между сейвами (и `rideAutosaveSnap` в `LiftRideState`);
3. `kills` — зеркало оболочки; правда в `PlayerMelee` (`floor.reg`), отставание до кадра;
4. номер слота `FloorIoState::saveSlot`;
5. `pendingRestore_` — сущностная половина дельты между воркером и подъёмом.

Всё остальное — `Core::tower.*` либо `Core::floor.*` (компоненты тела в `floor.reg`, `floor.number`, `floor.triggers`).

---

#### 6. Опасности при дельтах в `Tower` (байты в памяти ядра, оболочка пишет при сейве)

1. **Сохранность между поездками при падении.**
   - Сегодня каждая поездка — это запись `draft/floor_from.sav` в фоне (app_save_bridge.cpp:637) и коммит вместе с `run.sav` прибытия (1538–1556, либо `land_armed_autosave` 613–627).
   - Если дельта живёт только в `Tower`, автосейв прибытия обязан класть на диск дельты всех изменённых этажей, иначе падение теряет всё с прошлого ручного сейва. Сегодня падение теряет только незакоммиченный хвост, не больше одной поездки.
   - Вывод: шаг «снимок прибытия» должен уносить пару «снимок + дельты на момент снимка». Сегодня это обеспечивает порядок `land_armed_autosave` → запись нового этажа (ловушка 614).
2. **Смысл черновика.**
   - Сегодня `draft/` хранит дельты, написанные после коммита, и во время игры **читается первым** (save_slot.cpp:226–227); загрузка его **выбрасывает** (959).
   - С дельтами в `Tower` эту роль берёт память ядра. Тогда загрузка обязана заменить **все** дельты `Tower` закоммиченными с диска: либо читать все `floor_N.sav` при загрузке, либо уметь подтянуть их по номеру этажа при подъёме — а это чтение диска изнутри ядра.
   - `fresh` (255–272, 228) — механизм «закоммиченное принадлежит старому забегу»: его нужно повторить сбросом дельт в `world_birth`.
   - Старт программы делает `slot_new_run(1)` безусловно (main.cpp:765–766).
3. **Память.** Файлы стенда — от 84 КБ (этаж 0) до 4–6 МБ (этаж 4); `run.sav` ≈ 1.57 МБ; см. §7. Число этажей ограничено `kFloorSlots`. `rideAutosaveSnap` уже держит полную копию `SaveState` с `macroBlob`. Если хранить расшифрованный `FloorEntityState`, он больше байтов (`PropRecord` с `Container`).
4. **Фоновая кодировка.**
   - Кодирование — это генерация базового этажа по сиду плюс сравнение (save.cpp:1973–1980). По логам: синхронно 72–1227 мс на главном (этаж 4 — до 1.2 с), в фоне — копия 11–50 мс.
   - Бесшовность лифта держится на том, что `write_floor_file_async` **уводит страницы перемещением** из `World` (app_floor_io.cpp:121–130) и кодирует на `std::async`.
   - Синхронная дверь ядра «свернуть этаж» в SwapRefresh даст хитч сотни мс — секунду.
   - Увод должен случиться **до** `keep_only` / `unload` (floor_stream.cpp:437 `scrub_world_slot`) и до переиспользования слота следующим пребилдом.
   - Результат фона (байты) нужно отдать в `Tower` под замком: прибытие на тот же этаж (`do_ride` назад) читает его, сегодня через `flush` в `apply_floor_file`. Воркер пребилда читает дельты другого этажа, тоже нужен замок на контейнер.
5. **Порядок ловушки `lift_swap`** (app_save_bridge.cpp:389; elevator.h:45). Свёртка этажа отправления строго:
   - **после** `cabin_depart`: груз с `layer = kInvalidLayer`, `gather` его не видит;
   - **до** `arrive_refresh` / `take_zones(dst)`: `gather` читает `core.floor.rooms` для дельт комнат, а `take_zones` их перезаписывает комнатами назначения (321);
   - **до** `keep_only` (unload).

   Подъём сущностей назначения (`floor_entity_half`: destroy-first по PropOf и Pickup на слое, save.cpp:941–944, 984–987) — **до** `cabin_arrive`, иначе груз-пропы и лут будут снесены.
6. **`sync_seam` — дело оболочки, видеокарта.** Должен идти **перед** свёрткой (632 перед 635/637; 554 перед 588/593). Дверь ядра его позвать не может. Значит, порядок «оболочка: шов → ядро: свернуть» остаётся контрактом оболочки.
7. **Дельта отложенного снимка.** Снимок прибытия берётся в `arrive_upload` (380), а коммит случается позже (1538–1556). Если коммит будет писать дельты `Tower` на момент коммита, он может унести этаж новее снимка — ровно то, от чего ловушка 614. Нужна версия дельт на момент снимка или коммит сразу.
8. **Две копии сущностной половины прибытия.**
   - Ядро: `floor_up_entities` (core.cpp:814–866). Свет — `rebuild_emitter_field` + `bake_material_lights` + `lamp_table_rebuild`; наполнение — `floor_place_content` с `row.kind`.
   - Оболочка: `floor_entity_half` (app_save_bridge.cpp:186–232). Свет — `lightBridge.floor_light_rebuild`; наполнение — `place_floor_content` через `floor_claim`.
   - Хвост подъёма тоже продублирован: `core_floor_up` (core.cpp:1033–1049) и `arrive_doors_nav` (app_save_bridge.cpp:335–356).
   - Лифт и переселение идут копией оболочки, старт и загрузка — ядром.
9. **`restore_` сбрасывается ядром.** `world_birth` делает `c.streamer = FloorStreamer{}` (core.cpp:928), оболочка ставит колбэк заново (app_save_bridge.cpp:485). Без окна `restore_` пуст, и `giga_headless` передаёт `{}` вместо `FloorDeltaTake` (tools/giga_headless.cpp:26). Сегодня ядро без оболочки дельт не знает вовсе.
10. **Синхронная и фоновая кодировки различаются.** Фон делает `settle_uniform_pages` на копии (app_floor_io.cpp:149); синхронная `write_floor_file` — нет (84–107). Вывод: байты одного состояния могут разойтись. Не проверено.
11. **Пути со своим порядком.**
    - `--ride` (main.cpp:1991–2006): уход до `travel`, без `cabin_depart`.
    - Переселение (1254–1299): уход, flush, unload, `ensure_loaded`.
    - `do_ride`: `ensure_loaded` до `lift_swap`.
    - Смерть «Одна жизнь»: коммит переносит черновик (130).

    Каждый зовёт `leave_current_floor` или его части. Дверь ядра должна покрыть все, либо `--ride` сносится.
12. **Побочные записи сейва в мир.** `sheets_to_rows` и `desire_sweep` внутри `fill_run_state` (275, 288). Сейв меняет пул и желания; при переносе «дамп записи мира» это нужно учесть.

---

#### 7. Размеры на диске (`~/gh2-stand/*/save/slot1/`, только смотрел)

- `run.sav`: 1 567 763 – 1 573 658 Б (~1.5 МиБ) во всех стендах; `run.sav.prev` и `clean_exit.sav` того же порядка.
- `floor_N.sav`:

| Этаж | Размер | Стенды |
|---|---|---|
| 0 | 84 136 – 85 821 Б | s8, v3 |
| 5 | 311 457 – 351 249 Б | s1, t2b, v1, v2 |
| 6 | 403 421 – 625 047 Б | c3, c4, m1, s1, s2, s7, t1, t3, v1 |
| 7 | 284 334 Б | c4 |
| 4 | 4 157 327 – 5 949 273 Б (`.bak` 2.0–2.1 МБ) | s1, s3, s6, t2a |

- `slot_meta.txt`: 143–151 Б.
- Каталогов `draft/` в стендах нет: все сессии кончились коммитом.
- Журналы стендов: `снимок зафиксирован, этажей из черновика 1` — 34 раза; `ride autosave: run.sav written` — 5 раз; `[lift] leave N: copy 11–50 ms`; `[lift] prebuild N: world 64–518 ms`; `сбор шва … 10.5–102.9 ms`.

---

#### 8. Чего не проверил

- Ничего не собирал и не запускал. Порядок потоков прочитан из кода, на живой игре не проверен.
- `VoxelMirror::pull_remote` и учёт `remote_*` целиком; не проверял, может ли `sync_world` вернуть ложь в штатной игре (кап проходов).
- Идемпотентность `slot_recover` во всех точках падения, в том числе между удалением `fresh` и переносом, а также при частично перенесённых этажах. Поведение `MoveFileExW` на Windows.
- Побайтовое равенство синхронной и фоновой кодировок (`settle_uniform_pages`, §6 п. 10).
- Тела `reincarnate_transfer`, `cabin_arrive`, `fold_back`; что именно `unload` делает с телами груза.
- Идут ли тики ядра (`core_tick`) между фазами машины при `sim_frozen` / паузе; влияет ли это на `t0` и `elevator_ride_ticks`.
- Кто ещё вызывает `draw_loading_frame` и не обрабатывает ли он события SDL посреди `do_ride` / загрузки.
- Клавиши быстрого сейва и загрузки (F5/F9) — искал только консольные `save`/`load` (console.cpp:364–365).
- Кеш видимости света (`saveDir/lightvis`, main.cpp:509–520) в разборе слота не участвует, его жизнь не проверял.
- Поведение при смене `saveSlot` интерфейсом во время полёта фоновой записи: путь захвачен до async (app_floor_io.cpp:113), но цепочку смена слота → flush → чтение по шагам не прошёл.
- Утверждение «на старте слот 1 всегда получает `fresh`» прочитано из main.cpp:765–766, на диске не наблюдалось: черновиков в стендах нет.

---

### Отчёт: Разведка: живые тела активного этажа в дельте этажа — карта дверей

Дерево: `/Users/jirnyak/gh2-lineb` (HEAD `8ffcdeb89`). Только чтение, ничего не собиралось и не запускалось.
Все адреса — `файл:строка` в этом дереве. «Вывод» — моё заключение, не прочитанный факт.

---

#### 1. API постановки тела в точку

##### 1.1 Место (`Place`)
- `struct Place { std::uint32_t key; }` — `src/world/types.h:71-73`. Ключ = `клетка << 9 | атом`
  (`kPlaceAtomBits = log2(512) = 9`, `types.h:67`; `place_of_index` `types.h:75-78`).
- Конструкторы: `place_of(cx,cy,cz,sx,sy,sz)` `types.h:80-83`; `place_of_atoms(ax,ay,az)` `types.h:89-91`;
  `place_at_metres(x,y,z)` `types.h:93-95`. Разбор: `place_cell` `types.h:97`, `place_atom` `types.h:98-100`.
- Точность — атом 0,25 м (`kVoxelSize = kCellSize / kSubDim` `types.h:20`).

##### 1.2 `SpawnPoint` / `SpawnPoints` — `src/game/room.h`
- `enum class SpawnWho : u8 { Mob, MobRow, Resident, ResidentCond }` — `room.h:200-205`.
- `struct SpawnPoint { Place at; u16 row = 0; SpawnWho who = Mob; u8 pad_ = 0; }` — `room.h:207-212`,
  ширина закреплена `GIGA_ROW_BYTES(SpawnPoint, 8)` `room.h:282`.
  Смысл `row` по роду (по коду `mob_spawn.cpp`):
  - `Mob`: габарит точки `spawn_fit(w,h)` = `(h<<8)|w` в атомах (`room.h:223-227`); `0` — без предела
    (`mob_spawn.cpp:265-270`).
  - `MobRow`: номер строки мобов, `static_cast<MobKind>(pt.row)` (`mob_spawn.cpp:263-264`).
  - `ResidentCond`: номер строки условия, собирается `consteval spawn_cond("id")` (`room.h:231-251`); строка
    обязана быть условием записи (`cond_atom_of_record`, роль Self) — иначе ошибка компиляции
    (`condition_needs_body`, `room.h:241-245`).
  - `Resident`: не читается.
- `struct SpawnPoints { std::array<SpawnPoint, kSpawnPointCap> at; u32 count; u32 refused; }` — `room.h:217-221`,
  `kSpawnPointCap = 1<<14` (128 КиБ на этаж) `room.h:215`.
- `inline bool spawn_point(SpawnPoints&, Place at, SpawnWho who, u16 row = 0)` — `room.h:253-261`: дописывает
  в хвост; при `count >= cap` — `++refused`, `false`. Других действий нет.

##### 1.3 `EmbodyOrder` / `EmbodyCensus` — `src/game/mob_spawn.h`
- `EmbodyOrder` (`mob_spawn.h:32-40`): `u32 mobs` (сколько мобов поставить), `u32 seed`, `u8 tier` (тир этажа),
  `const NpcId* residents`, `u32 residentCount`, `NpcId seated` (запись, чьё тело уже сделано),
  `Entity seatedBody` (это тело).
- `EmbodyCensus` (`mob_spawn.h:42-55`): `mobPoints, mobs, unfit, residentPoints, residents, ownLand, neutralLand,
  otherLand, noPoint, condPoints, condFilled` (u32), `bool seatedPlaced`.
- `kEmbodiedCap = 1<<14` — `mob_spawn.h:30` (кап живых записей-тел этажа, читает только `cap_bodies`).

##### 1.4 `embody_points` — `src/game/mob_spawn.cpp:157-283`
Сигнатура (`mob_spawn.h:57-61`):
`EmbodyCensus embody_points(Registry&, NpcPool* pool, const FloorRooms* rooms, const World&, LayerId,
const SpawnPoints& pts, u32 first, u32 last, const EmbodyOrder&, u64 tick, std::vector<Entity>& bodies)`.
Работает только на диапазоне `[first, last)` точек; каждое поставленное тело дописывается в `bodies`.

Жители (только если `pool != nullptr && residentCount != 0`, `mob_spawn.cpp:165`):
1. `stand(id, pt, seated)` (`166-176`): `embody(reg, pool, id, layer)` (или `order.seatedBody`), затем
   `Transform.pos = wrap_pos(stand_centre(world, place_foot(world, pt.at), body_half_of(height)))`.
   **Проверки габарита нет, сдвига нет, отказа нет** — тело ставится как есть.
2. Проход по `ResidentCond` (`179-203`): на каждую такую точку — не больше одной записи; перебор записей
   с `hash2(seed ^ 'cond', i) % residentCount`; первая не занятая, не `seated`, для которой
   `cond_holds_body(view, pt.row, CondWho{null, handle})`, встаёт; помечается `claimed`.
3. Проход по `Resident` (`204-243`): точки раскладываются по хозяину земли `rooms->room_owner(room_at(клетка))`
   (0, если `rooms == nullptr` или хозяин вне обществ) плюс общий список `kAnyLand`. Каждая незанятая запись:
   своя земля (`faction+1`) → ничья (0) → любая (`224-225`); точка =
   `land[li][(hash2(seed^'resi', li) % n + taken[li]·stride(n)) % n]` (`231-235`). Записей больше точек —
   несколько тел в одну точку.
4. Мобов `cap` не режет; жителей режет вызывающий (`cap_bodies`, разд. 4).

Мобы (`246-282`):
- Точки мобов — `Mob` и `MobRow` диапазона; `n == 0` → возврат, все `order.mobs` молча не встают (`252`).
- Моб `k` (0…`order.mobs-1`) → точка `(hash(seed^'mobs') % n + k·stride) % n` (`257-259`); `stride` взаимно
  прост с `n` (`point_stride`, `83-88`) ⇒ при `order.mobs == n` это перестановка: каждая точка получает ровно
  одного моба (вывод).
- Вид (`262-270`): `MobRow` → ровно строка `pt.row`; `Mob` с `row == 0` → закон тира без габарита;
  `Mob` с габаритом → закон тира среди строк, влезающих в `w×h` атомов (`mob_row_by_tier`, `54-73`: вес
  `tier_match(def.tier, floorTier)`, ширина ≤ `w`, рост + `kContactSkin` ≤ `h`).
- Не влезло ни одна строка / номер строки вне таблицы → `++unfit`, тела нет, сдвига нет (`271-274`).
- `emplace_mob(... head = hash2(seed^'mobs', k), packId = 0, tick)` (`279`); `head` даёт цвет-дрожь, `Appearance.seed`
  и такт первого удара (`107-153`).

Точность места: `place_foot` (`mob_spawn.cpp:90-104`) — центр атома по двум касательным осям, грань атома
со стороны «вниз» по оси тяжести; `stand_centre` (`src/sim/physics.cpp:139-146`) поднимает на полгабарита
+ `kContactSkin = 0.01` (`physics.h:36`); в невесомости — сама нога. **Точный `Transform.pos` не сохраняется:**
постановка кладёт тело «стоящим на дне атома», 0,25 м по касательным.

##### 1.5 Как назвать точную строку моба
- `SpawnPoint{place, static_cast<u16>(kind), SpawnWho::MobRow}` — так делает консоль `spawn`
  (`src/game/console.cpp:233-242`) и зовёт `FloorStreamer::embody_live` (`console.cpp:243-245`).
- `embody_live` (`src/game/floor_stream.cpp:455-484`): дописывает точки в хвост `points_[m]`, зовёт
  `embody_points(ecs, nullptr, nullptr, …, first, pts.count, EmbodyOrder{declared, hash2(row.seed, tick), row.tier})`,
  откатывает `pts.count = first` («объявить, воплотить, убрать»), **пишет столб `row->mobs += c.mobs`** (`477`).
  `pool = nullptr` ⇒ жителей эта дверь не ставит. `declared` считает точки всех родов (`470`).
- Аномалии: `anomaly_spawn` кладёт `SpawnPoint{at, fit, SpawnWho::Mob}` (`src/game/anomalies/anomaly_window.h:77-85`,
  бюджет 4 на тик, `:22`), ядро зовёт `embody_live` (`src/game/core.cpp:228-230`).

##### 1.6 Как поставить ОПРЕДЕЛЁННУЮ запись жителя
- Условие «кого сюда» — только строка `conditions.csv`. Атом `Persona` сравнивает номер записи с аргументом
  строки: `out = rec == a.arg` (`src/game/condition_body.cpp:123-126`); анкеты — записи `0…kPersonaCount-1`
  (`core.cpp:961-964`, `abort`, если номер не совпал). Пример строки: `is_olga` (`src/game/condition_table.h:222`).
  ⇒ условием можно назвать **только дизайнерскую анкету**, а не запись, родившуюся в игре (вывод).
- `seated`/`seatedBody` — заранее сделанное тело встаёт в точку жителей по обычному правилу земли
  (`mob_spawn.cpp:236-242`); места оно не выбирает.
- Существующим входом поставить запись N в место P можно так: `residents = {N}`, `residentCount = 1`, диапазон
  ровно из одной точки `Resident` в P. В `land[kAnyLand]` эта точка всегда есть (`215`, `223-225`), `n = 1`,
  `start = 0` ⇒ запись встаёт в P при любой фракции и любом хозяине (вывод по коду, не прогонялось).

##### 1.7 Пути постановки тела мимо `embody_points` (уже есть в коде)
Чертёж: «Другого пути поставить моба или жителя нет» (`BASIS.md:116-117`). По коду есть ещё:
- `core_floor_up`: `embody_as_player(seat)` + `add_body` (`src/game/core.cpp:1018-1021`) — место из клетки пула,
  затем при загрузке `place_body_at(savedPos)` (`src/app/app_save_bridge.cpp:1087-1088`).
- переселение: `embody_as_player` (`src/game/embody_player.cpp:247-249`), потом `place_body_safely`
  (`app_save_bridge.cpp:1297`, `1304-1305`).
- консоль `npc`: `embody` + `place_body_at_cell(…, 3)` (`src/game/console.cpp:1911-1929`).
Новый путь для дельты класть рядом с ними нельзя; эти три — уже долг (BASIS, раздел 8, п. 11, `BASIS.md:368-374`).

---

#### 2. Состав живого тела

##### 2.1 Житель — фабрика `embody` (`src/game/embody.cpp:65-99`)
| Компонент | Адрес | Откуда |
|---|---|---|
| `NpcRef{id, gen}` | `:69` | запись пула |
| `Transform{pos = центр клетки пула, layer}` | `:71-74` | клетка пула; `embody_points` перезаписывает |
| `Velocity` | `:75` | ноль |
| `AABB`, `Mass`, `Climb` | `:78-85` | рост записи, лист (`Quantity::Force`) |
| `GravityAffected`, `Jump` | `:80-81` | постоянные |
| `RpgStats` (копия листа) | `:87` | пул; пока тело живо, правда — в теле (назад его пишут `sheets_to_rows`/`fold_back`) |
| `Renderable`, `BodyPlan{Humanoid}`, `Appearance` | `:89-92` | фракция, пол, возраст, `look` записи |
| `Interactable{Npc}` | `:94-95` | постоянное |
| флаг пула `embodied` | `:97` | |
Тело ввода дополнительно: `Controller`, `PlayerMelee`, `Equipped{}` (`embody_player.cpp:134-142`).

##### 2.2 Моб — фабрика `emplace_mob` (`src/game/mob_spawn.cpp:107-153`)
`Transform`, `Velocity`, `AABB` (габарит строки), `GravityAffected` + `WanderTarget{kNoRoom,0,pack}` (если не
`Immobile`, `:120-123`), `Renderable` (цвет тира + дрожь от `head`, `:124`), `BodyPlan` + `Appearance{силуэт,…,seed=head,
слой}` (`:125-141`), `Mass` (строка), `MobRef{kind, pack=0, hp=def.hp, maxHp=def.hp}` (`:145-147`),
`Acting` (замах с тактом `head % attackCd`, `:148-151`). Мозга у моба нет: решатель `Monster` (`src/game/ai.h:57-63`).

##### 2.3 Здоровье
- Житель: столбец пула `hp_` (`src/game/npc_pool.h:249-250`), максимум выводится из листа (`:252-255`); урон пишет
  в пул (`src/game/damage.cpp:90`, `:254-255`). Сохраняется дампом макропопа.
- Моб: `MobRef.hp / maxHp` (`src/game/mob_ref.h:10-15`). Нигде, кроме тела, не живёт.

##### 2.4 Что докладывают системы потом (адрес первого `emplace`) и судьба при «месте и виде»
Выводится заново (из записи, строки или каждым тиком):
`WanderTarget` (`wander.cpp:81`, при свежем навe `core.cpp:77`), `AiBrain` (`ai.cpp:303`, `core.cpp:78`, `core.cpp:1049`),
`Equipped` жителя (`ai.cpp:647` — решатель по сумке пула), `Armour` (`damage.cpp:302`, `sync_armour`), `Look`
(`look_step.h:71`, взгляд рождения), `Senses`/`Aim` (`perceive.cpp:368`, `:479-525`; цель восприятие пересчитывает),
`Gait` (`body_pose_step.cpp:41`, `encumbrance.cpp:196`), `PoseDrive` (`body_pose_step.cpp:469`), `BodyParts`
(`body_pose_step.cpp:389`), `Exertion` (`encumbrance.cpp:190`), `CarriedVelocity` (`sim/physics.cpp:373`).
Пропадёт, если сохранить только место и вид:
- точная позиция (квант атома), `Velocity`, направление `Look`;
- `MobRef.hp` — моб встанет с полным здоровьем; `MobRef.pack` всегда 0 из точки; цвет-дрожь,
  `Appearance.seed` и такт удара — от нового `head`;
- `Acting` (`combat.cpp:1559`, `:1680`, `:1777`; у моба — `mob_spawn.cpp:151`), `EffectSlots` — сроки эффектов
  на теле (`effect.cpp:63`, `:75`), `MatterExposure` (`combat.cpp:2049`), `Offence` (`damage.cpp:189`, окно обиды);
- слова и состояние мозга: `AiBrain` (текущий глагол, таймеры, `lastHp`, `ai.h:38-47`), `BrainWordState`
  (`ai.cpp:485`, `:817`), `ErrandPlan` (`place.cpp:385`), `PatrolPlan` (`ai.cpp:550`), `Steer`/`SteerProgress`
  (`guide.h:194`, `guide_step.cpp:34`);
- ноша в руках: вещь висит на теле через `Anchor` (`body_pose.cpp:592` → `sim/anchor.cpp:32`); сейв пишет её
  отдельно пропом или обломком без связи с телом (`save.cpp:826-858`, `:895-916`) — связь «в руке» пропадёт
  уже сегодня.
Не пропадёт у жителя (лежит в пуле и едет в дампе): здоровье, нужды, сумка, лист (после `sheets_to_rows`),
отношения, фракция, мозг-профиль.

---

#### 3. Свёртка тела

- `fold_back(reg, pool, ref, e)` — `src/game/embody.cpp:110-128`: если ссылка жива — клетка пула
  `cx/cy/cz = cell_of_body(Transform.pos)` (клетка **центра** тела, `embody.h:19-21`), `pool.rpg = RpgStats` тела,
  `hp` зажимается к максимуму; снимает флаги `embodied` и `player`; тело уничтожается.
  Зовётся только из `FloorStreamer::unload` (`src/game/floor_stream.cpp:415`, `:432`). При сохранении не зовётся.
- `sheets_to_rows(reg, pool)` — `embody.cpp:101-108`: только лист `RpgStats` тела → пул, клетку не пишет.
  Зовётся в `fill_run_state` (`src/app/app_save_bridge.cpp:275`) перед дампом макропопа (`:276`).
- Дамп `MacroSim::dump` (`src/game/macro_sim.cpp:813-865`) снимает `NpcEmbodied` у всех строк (`:856-859`) и
  пишет столбцы пула как есть, включая `cx/cy/cz`.
- Кто пишет клетку пула: `birth_record` (`src/game/population.cpp:145-147`; у `seed_floor` клетка не задаётся —
  `RecordBirth` по умолчанию `0,0,0`, `population.h:14`), дети наследуют клетку родителя (`macro_sim.cpp:500-502`),
  `fold_back` (`embody.cpp:116-118`), `cabin_arrive` (`elevator.cpp:266-268`), консоль `npc` (`console.cpp:1913-1915`,
  `:1926-1928`). ⇒ у воплощённых, но ни разу не свёрнутых записей в сейве `(0,0,0)` — подтверждается.
- Кто читает клетку пула: `embody` (`embody.cpp:72`, через `embody_cell_centre` `embody.h:22-26`) — у точек её тут же
  перезаписывает `stand` (`mob_spawn.cpp:169-172`); значит, реально клетку читают только `embody_as_player`
  (сиденье `core.cpp:1019`, переселение `embody_player.cpp:248`) и консоль `npc`.
  Вывод: тело переселения на другой этаж встаёт от клетки пула; у записи, ни разу не свёрнутой, это `(0,0,0)`,
  дальше `place_body_safely` ищет клетку в радиусе 8 (`app_save_bridge.cpp:1297`). Запуском не проверял.

Что теряется у жителя при свёртке: всё из п. 2.4 «пропадёт», плюс позиция до клетки (2 м).

---

#### 4. Правда о числе мобов (`FloorRow.mobs`)

`FloorRow` — `src/game/floor_column.h:12-19` (`kind, tier, pad, seed, candidate, mobs`); столб едет в дампе
макропопа целиком (`macro_sim.cpp:861`, `:890`).

Писатели:
- рождение мира: `row.mobs = claim->mobs` — `src/game/core.cpp:954`;
- добавление на живом этаже: `row->mobs += c.mobs` (только вставшие) — `floor_stream.cpp:477` (консоль `spawn`,
  аномалии);
- гибель: шаг `deaths` (`core.cpp:763`), `step_deaths` (`core.cpp:606-626`): по `view<Dead, MobRef, Transform>`
  всех слоёв, модуль по слою, `if (row.mobs != 0) --row.mobs` (`:622`); в том же шаге `finalize_deaths` снимает
  `Dead` и `MobRef` (`src/game/combat.cpp:479-481`) ⇒ каждая смерть вычитается один раз.
- Воплощение при подъёме (`embody_mobs`, `floor_stream.cpp:183-207`) столб только читает.

Сходится ли живое со столбом каждый тик — нет, есть расхождения:
1. При подъёме живых ≤ столба: не влезло в габарит (`unfit`) и «нет точки» в столб не возвращаются
   (печать разницы — `floor_stream.cpp:191-197`). По закону (столб — правда, тела — проекция) это норма.
2. **Лифт:** кабина увозит мобов, стоящих в ней (разд. 6), но столб не трогает ни у одного этажа
   (`elevator.cpp:274-276`, ветка `movedOther`); умрёт такой моб на этаже назначения — вычтется там
   (`core.cpp:618-622`). Этаж отправления по-прежнему считает его и после перезагрузки поставит заново. Такой
   моб не попадает в `bodies_[dst]` (`floor_stream.cpp:661-666` — только тела с `NpcRef`) и при выгрузке
   сносится вторым проходом `unload` (`:424-434`).
3. Выгрузка сносит мобов, столб не трогает (`floor_stream.cpp:416`, `:433`) — норма закона.

`cap_bodies` (`floor_stream.cpp:30-37`): режет **только список жителей** `take` до `kEmbodiedCap − standing`
(`standing` — уже воплощённые записи этого этажа), печатает остаток. Зовут `embody_crowd` (`:140`) и
`embody_arrivals` (`:505`). Мобов не режет.

---

#### 5. Счётчики жителей «этаж × фракция»

- В `FloorRow` их нет (`floor_column.h:12-19`). Есть в пуле: `floorFaction_[kFloorSlots][kFactionCount]` u16
  (`src/game/npc_pool.h:389`), чтение `residents(label, faction)` (`npc_pool.h:241-245`).
- Пишет `tally(id, ±1)` (`npc_pool.h:343-348`; пропускает мёртвых и фракции вне `kFactionCount`), его зовут
  `set_faction` (`npc_pool.h:235-240`), `set_floor` (`src/game/npc_pool.cpp:162`, `:177`), `kill` (`npc_pool.cpp:143`),
  полный пересчёт `rebuild_derived` (`npc_pool.h:326-340`) после `MacroSim::raise` (`macro_sim.cpp:902`).
  Обнуляется в `init` (`npc_pool.cpp:42`). `birth_record` проходит через `set_floor` и `set_faction`
  (`population.cpp:144`, `:152`) — счёт сходится.
- В дамп не входит (`for_each_record_column`, `npc_pool.h:297-320`) — производное, пересобирается при подъёме.
- **Читателей `residents()` в `src/`, `tools/`, `tests/` нет** (греп: единственное вхождение — объявление).
  Чертёж: «у этажа счётчики жителей по фракциям … счётчик пишет каждая дверь» (`BASIS.md:226`) — писатели есть,
  читателя нет, и лежит счётчик в пуле, а не в строке столба.

---

#### 6. Груз кабины

- `CabinCargo` — `src/game/elevator.h:32-38`: `vector<Entity> e`, `vector<u8> clampToCabin`, `CabinCell from`,
  `GravityFrame frame`, `Entity rider`.
- `cabin_depart` — `src/game/elevator.cpp:116-195` (обёртка стримера `floor_stream.cpp:626-637`, `sweep = hub >= 0`):
  берёт ездока и, при `sweep`, **всё не закреплённое** (`StaticPropTag` — нет, `Anchor`/`BodySegment` — отдельно)
  с `Transform` на слое, чья клетка — клетка кабины (`:142-147`, `in_cabin` `:80-84`): жителей, мобов, подбираемое,
  сорванные пропы, обломки. Затем — что висит на увезённом (`Anchor`, `:167-180`) и сегменты увезённых тел
  (`:182-190`). Всем ставит `layer = kInvalidLayer` (`:137`) — поэтому запись этажа отправления их не видит
  (`leave_current_floor` после `cabin_depart`, `app_save_bridge.cpp:400-405`).
  Без хаба (`hub < 0`) едет только ездок.
- `cabin_arrive` — `elevator.cpp:197-286`: та же сущность, не пересоздаётся. Позиция — от центра кабины, корни
  зажаты в кабину; при смене оси тяжести — поворот `q`, `AABB`, `BodyParts`; `Velocity = 0`, `RigidBody` будится,
  `grounded = false`, `Impact` снят (`:228-262`). Для `NpcRef` с живой ссылкой — клетка пула и `set_floor(dst)`
  (`:264-273`), тело в `movedBodies`; остальное (мобы тоже) — `movedOther`. Остальные компоненты (мозг, планы,
  `Acting`, эффекты, `MobRef.hp`) переживают поездку как есть.
- Стример дописывает в `bodies_[dst]` только тела с `NpcRef` (буфер 64) и ездока (`floor_stream.cpp:660-666`;
  переполнение — `:604-620`).
- Ответ: да, жители и мобы в клетке кабины едут с игроком при поездке через хаб. Записи жителей меняют этаж;
  число мобов в столбе не меняется (разд. 4, п. 2).
- Сейв во время поездки не пишется: сохранение только при `lift.phase == Idle` (`app_save_bridge.cpp:1368`,
  `:1415`, `:1426`).

---

#### 7. Порядок подъёма этажа

##### 7.1 `core_floor_up` (`core.cpp:1011-1052`) — холодный старт (`load_floor_initial`, `app_save_bridge.cpp:496-500`) и загрузка (`perform_load_run`, `:996-997`)
1. `ensure_loaded` (`floor_stream.cpp:253-289`):
   `build_world_half` (`:209-251`: зачистка слота, законы, `restore_(w, n)` `:216` **или** генерация, пробуждение,
   антураж) → `set_resident` → `declare_zones` (точки модуля в `points_[m]`, `:279-281`) → `stamp_protection`
   → **`embody_crowd`** (`:283-284`) → **`embody_mobs`** (`:285-286`).
   `restore_` — колбэк оболочки (`app_save_bridge.cpp:485-492`) → `FloorIoState::apply_floor_file`
   (`src/app/app_floor_io.cpp:272-349`): разбирает файл этажа и **уже здесь** кладёт `FloorEntityState` в
   `pendingRestore_[floor]` (`:346-349`). Стример получает от колбэка только `bool`.
2. Сиденье: `embody_as_player(seat)` (`core.cpp:1018-1021`).
3. `take_zones` → `f.rooms`, `rooms_bake_anchors` (`:1030-1031`).
4. `floor_up_entities` (`core.cpp:814-866`): `delta(floor, ents)` — забирает `pendingRestore_` (`:819`,
   `app_save_bridge.cpp:467-472`) → `clear_layer_props` (только статика с якорем, `src/game/prop_system.cpp:783-793`;
   тел не трогает) → при `restored`: `spawn_prop_records` / `spawn_corpse_records` / `spawn_pickup_records` /
   `spawn_debris_records` / `restore_room_deltas` (`:822-828`; каждая сперва сносит своё на слое, живых тел не
   задевает), иначе `floor_place_content` (`:836-837`) → `prop_pins_sync` (`:839`) → **`place_bodies_safely`**
   (`:840`) → свет.
5. `rooms_supply_rebuild`, двери, нав, `ai_init` (`:1033-1049`). Затем у загрузки — снимок игрока и
   `place_body_at(savedPos)` (`app_save_bridge.cpp:1005-1010`, `:1085-1089`).

##### 7.2 Лифт и переселение — тот же порядок, другая сборка
- `prebuild_begin` (воркер: `build_world_half` с `restore_`, `declare_zones`, `stamp_protection`,
  `floor_stream.cpp:319-331`) → `prebuild_finish` (главный поток: `embody_crowd` + `embody_mobs`, `:369-372`)
  → `lift_swap` (`app_save_bridge.cpp:390-420`): `cabin_depart` → `leave_current_floor` (сбор и запись этажа
  отправления, `:629-642`) → `arrive_refresh` → `floor_entity_half` (`:186-232`) → `cabin_arrive` → `keep_only`.
  `do_ride`: `ensure_loaded` + `lift_swap` (`:693-695`). Переселение: `ensure_loaded` + `arrive_settle` (`:1264-1292`).
- `floor_entity_half` (`app_save_bridge.cpp:186-232`) — **копия** `floor_up_entities` в оболочке: та же
  последовательность `take_pending_restore` → `clear_layer_props` → `spawn_*` → `prop_pins_sync` →
  `place_bodies_safely`. Правка одной без другой даст два поведения.

##### 7.3 `place_bodies_safely` (`src/game/save.cpp:1200-1220`)
По `view<Transform, AABB, BodyPlan>` без `RigidBody`, `NoClip` на слое: если тело пересекает твердь мира
(`aabb_overlaps_solid`), сперва `solid_exit` вверх против тяжести, иначе `place_body_safely` — центр ближайшей
стоячей клетки в радиусе 8 (`:1176-1184`, поиск `find_standable_cell` `:1063-1141`). Пропы задевают только через
атомы, вписанные `prop_pins_sync` (вывод по печати `core.cpp:841-846`).

##### 7.4 Вывод: где ставить тела из дельты
- Сегодня тела встают в стримере (`embody_crowd`/`embody_mobs`) **после** восстановления вещества и объявления
  точек, **до** пропов; из тверди их выводит `place_bodies_safely` уже после пропов. Список дельты на этот момент
  уже разобран (`restore_` → `pendingRestore_`), но стример его не видит.
- Естественная точка — там же, где встают тела сейчас: в `ensure_loaded` и `prebuild_finish` между
  `stamp_protection` и `embody_crowd` (`floor_stream.cpp:282-283`, `:368-369`). Тогда порядок не меняется: вещество →
  точки → тела → пропы → выход из тверди. Для этого стримеру нужен список до `embody_*`; при `restored` бросок тира
  в `embody_mobs` заменяется списком.
- Ставить список в `floor_up_entities` (после `spawn_*_records`, до `place_bodies_safely`) хуже: к этому моменту
  `embody_mobs` уже бросил тир (мобы встанут дважды), а `embody_crowd` уже раздал всех жителей по точкам — пришлось
  бы двигать готовые тела, а это второй путь постановки. И правку пришлось бы делать в двух копиях (7.2).

---

#### 8. Предложение (моё, не факт): минимальная запись и двери

##### 8.1 Запись
- Моб — это и есть `SpawnPoint{Place at; u16 row = MobKind; who = MobRow}` (8 Б, ширина уже закреплена
  `room.h:282`). На проводе: `place u32 + kind u16` = 6 Б. Отпечаток таблицы мобов уже входит в шапку файла этажа
  (`save.cpp:430-439`, `:2001`, `:2023`) — номер строки в файле законен, как `CorpseRecord.mobKind` (`save.h:154`).
- Житель — `{NpcHandle h (u32: id 20 бит + поколение 12); Place at (u32)}` = 8 Б. Ручка, а не голый id: поколение
  ловит смерть и переработку слота (`npc_pool.h:199-219`).
- Секции — в `FloorEntityState` (`save.h:197-203`) рядом с трупами; сбор — в `gather_floor_entities`
  (`save.cpp:819-934`): `view<NpcRef, Transform>` без `Dead/Corpse/Controller`, с живой ссылкой и не `is_player`
  (тело ввода едет снимком игрока, сиденье ставит `core.cpp:1018-1021`); `view<MobRef, Transform>` без `Dead`.
  Груз кабины в сбор не попадёт сам (`layer = kInvalidLayer`). `kFloorFileVersion 27 → 28` (`save.h:219`),
  ограничение `kMaxFloorRecords` (`save.h:115`).
- Место тела при сборе — атом под ногой: `place_at_metres(pos − up·half_вдоль_тяжести)` (выше пола на
  `kContactSkin`, внутри нужного атома); в невесомости — атом `pos`. Это обратная к `place_foot∘stand_centre`
  (вывод; проверить на теле в воздухе — встанет «на дно атома» и упадёт).

##### 8.2 «Моб строки K в место P» — существующими дверями
- Дверь есть: точки `MobRow` + `embody_points` с `order.mobs = n точек` ⇒ каждая точка получает ровно своего моба
  (перестановка, разд. 1.4). Это в точности тело `embody_live` (`floor_stream.cpp:466-476`).
- **Не хватает одного входа:** `embody_live` всегда пишет столб `row->mobs += c.mobs` (`:477`), а при подъёме
  этажа воплощение столб не меняет (`BASIS.md:229`). Нужен вход «столб не писать» у `embody_live` — или вынести
  запись столба к двум вызывающим (консоль `console.cpp:243`, аномалии `core.cpp:229`) — или путь «список вместо
  броска тира» в `embody_mobs` (`floor_stream.cpp:183-190`) поверх тех же `embody_points`.
- Цена: `MobRef.hp` полный, `pack = 0`, новый `head` (цвет-дрожь, `Appearance.seed`, такт удара).
  Здоровье моба — вопрос владельцу (он назвал «место и вид»), не добавлять самому.
- Столб при этом не трогается; живых может быть меньше столба (как сегодня).

##### 8.3 «Запись жителя N в место P»
- Существующим входом: по одной точке `Resident` на запись, `EmbodyOrder.residents = {N}`, диапазон из одной точки
  (разд. 1.6). Звать до `embody_crowd`: тот увидит `pool.embodied` и не тронет записи списка (`floor_stream.cpp:136-139`),
  остальных записей этажа поставит как сегодня. Но `embody_points` берёт `const SpawnPoints&` и диапазон, а
  `points_[m]` закрыт в стримере, и `embody_live` жителей не ставит (`pool = nullptr`, `floor_stream.cpp:471-472`).
  **Не хватает входа:** записей жителей у `embody_live` (или у его подъёмного двойника).
- Чище — поточечное сопоставление («запись k → точка first+k») как вход `EmbodyOrder`. Но это новая форма
  «кого сюда»: ручка записи, рождённой в игре, вместо строки условия. Вопрос владельцу, сам не вводить.
- Проверки при подъёме: `handle_valid(h)`, `pool.floor(id) == этаж` (запись могла уйти с этажа, пока он был холоден, —
  дельта пишется при уходе `app_save_bridge.cpp:629-640`, а макропоп идёт дальше), `!embodied`, `!is_player`.
- **Ловушка — назначение игрока:** при холодном старте без сиденья `embody_crowd` делает игроком
  `row.candidate`, только если он ещё не воплощён (`floor_stream.cpp:118-121`). Если запись из списка встанет раньше
  и окажется кандидатом, игрока не будет и `load_floor_initial` выйдет без тела (`app_save_bridge.cpp:501`).
  Такой подъём с восстановленным этажом есть: `reset_to_new_run` без стирания слота (`:765-774`, `:817`).

##### 8.4 Канал данных
Список нужен стримеру до `embody_*`, а он лежит в `FloorEntityState`, который забирают позже (`core.cpp:819`,
`app_save_bridge.cpp:189`). Минимум (вывод): колбэк `restore_` (`floor_stream.h:36-38`) отдаёт и список живых тел,
или стример хранит флаг `restored` и список до своего шага воплощения. Решать ведущему: шов ядро ↔ оболочка.

---

#### 9. Чего не проверил

- Ничего не собирал и не запускал; поведение «запись встаёт в P при диапазоне из одной точки» и перестановка
  мобов при `order.mobs == n` выведены из кода, не замерены.
- Не читал целиком `perceive.cpp`, `ai.cpp`, `place.cpp`, `guide*.cpp`, `body_pose_step.cpp`: список компонентов
  из п. 2.4 собран грепом `emplace/emplace_or_replace/get_or_emplace` по `src/game` и `src/sim`. Компоненты,
  добавленные иначе (например через `storage<T>().emplace`), могли выпасть.
- Не проверял, все ли пути смерти моба идут через `Dead` (других `destroy` у сущностей с `MobRef` грепом не нашёл,
  кроме выгрузки этажа).
- Не проверял, как ноша в руках (`Anchor` к телу) ведёт себя при сейве: видел только, что сбор пишет её отдельно
  пропом или обломком без `Anchor`.
- Не проверял, ссылаются ли `ErrandPlan`/`Steer` тела, приехавшего в лифте, на комнаты старого этажа.
- Не проверял на запуске, что тело переселения встаёт от клетки пула `(0,0,0)` (разд. 3, вывод).
- Модульные `FloorPointsFunc` (`floor_modules.h:45`) читают мир. На восстановленном этаже точки объявляются по
  разрушенному веществу (`declare_zones` после `restore_`, `floor_stream.cpp:275-281`), поэтому набор точек после
  загрузки может отличаться от первоначального. Насколько — не мерил.

---

### Отчёт: Разведка: детерминизм и байты записи — для прибора «отпечаток записи» (линия Б)

Дерево: `/Users/jirnyak/gh2-lineb`, HEAD `8ffcdeb89` (= origin/main). Только чтение; не собирал, не запускал.
EnTT в дереве сборки: 3.14.0 (`build-core/_deps/entt-src/src/entt/config/version.h`).
Пометка «вывод» — заключение по чтению кода, прогоном не проверено.

---

#### 1. Пункты раздела 24.8 фронта по сегодняшнему коду

| № 24.8 | Что | Адрес сегодня | Цитата | Вердикт |
|---|---|---|---|---|
| 1 | Воркер перепечки | `src/game/rebake.cpp:400` (цикл/свежая), `:513` (предсборка лифта) | `worker_ = std::thread([this, threads]() {` | **меняет состояние симуляции** (разбор — §2) |
| 1 | Подмена по `doneMask_` | `rebake.cpp:583–587` | `if (mode_ == Mode::Cycle) swap_sections(doneMask_.load(std::memory_order_acquire), simTick);` | **меняет**: тик подмены = настенное время |
| 1 | Ожидание только при подъёме | `src/game/core.cpp:66–73` (было 65–73) | `while (!fresh && !f.nav.ready() && f.nav.baking()) { std::this_thread::sleep_for(...1 ms); fresh = f.nav.step(now); }` | свежий бейк в программе без окна ждётся → детерминирован; циклы — нет |
| 1 | Перепечка после карва | `core.cpp:900–901` (не сдвинулось) | `if ((debt & kDebtRebake) != 0) f.nav.patch_carved_cells(w.grid(), cells.data(), cells.size(), tick);` | синхронная часть детерминирована, она же заводит асинхронный цикл |
| 2 | Бюджеты суда из окружения | `src/world/destruct.cpp:1112–1119` | `const char* e = std::getenv("GIGA_BIGJUDGE_NODES"); return e ? ... : 4096u;` / `"GIGA_BIGJUDGE_CONVERT"` → `512u` | **меняет симуляцию, если переменная задана**: тик вердикта и конверсии (`:1308`, `:1404`) |
| 2 | Очередь большого суда | `destruct.cpp:1153` `BigCourt g_bigCourt;` (структура `:1121–1152`) | — | **меняет**: дела, фаза, кэш оправданий живут между тиками и этажами вне `Core` и вне записи. Ядро её не сбрасывает: `big_judge_reset()` зовёт только оболочка (`src/app/app_save_bridge.cpp:462`, `src/app/main.cpp:1189`) |
| 2 | Поколение опоры | `destruct.cpp:57` `std::uint64_t g_supportGen = 0;` (инкременты `:82`, `:501`, `:639`, `:762`, `:1442`) | — | **меняет** (эпоха кэша оправданий `:1201–1203`, `:1256`, `:1292`, грязь дела `:1372`). Сравнения только на равенство → абсолютное значение не важно; `big_judge_reset` его не обнуляет, но ставит `acqEpoch = ~0ull` (`:1278`) |
| 2 | Счётчик отсечек | `destruct.cpp:354`, рост `:451`, печать `:452–456` | `if (g_detachCapEvents == 1 \|\| (g_detachCapEvents & 1023u) == 0) std::fprintf(...)` | **только печать** |
| 3 | Центры пузыря | `src/sim/presence.cpp:25–26` (`g_centers`, `g_centerCount`), потребители `:22–23`; ставит оболочка `src/app/main.cpp:1307` | `giga::presence_set_centers(&bubble.eye, bubble.valid ? 1u : 0u);` | **меняет исход между окном и без окна**: `src/sim/rigid.cpp:898` `if (presence_center_count() == 0) { ...rb.suspended = false;` — без окна ничто не замерзает; `:1070` — только счётчик статистики. Внутри программы без окна постоянно 0 → детерминировано |
| 4 | `hardware_concurrency` | `src/core/jobs.h:14`, `src/game/light_vis_bake.cpp:461`, `:859`, `src/world/stand.cpp:349`, `src/game/rebake.cpp:341` (+ оболочка `src/render/voxel_mirror.cpp:757`, `src/render/material_textures.cpp:908`) | — | **байты бейков от числа потоков не зависят (вывод, §3)**; число ядер меняет только время бейка → косвенно тик подмены (п. 1) |
| 5 | `static thread_local` в rigid | `rigid.cpp:496, 843, 867, 922, 938–939, 1000, 1022–1023, 1090–1091, 1128, 1130, 1171–1173, 1597, 1741` — те же 16 мест | — | все — скретч, чистятся/перезаписываются до чтения (сверено поштучно, ниже) → **не состояние** |
| 5 | прочие `thread_local` | `src/sim/anchor.cpp:62`, `src/game/loot.cpp:71` — и ещё 27 мест, которых в 24.8 не было (ниже) | — | скретч, кроме **`src/game/perceive.cpp:127` — кэш, переживает тики** |
| 6 | `static bool said` | `destruct.cpp:1260` | `if (!said) { said = true; std::fprintf(...` | **только печать** |
| 6 | `static int rpgcmbtLog` | `src/game/combat.cpp:1895` | `if ((rpgcmbtLog++ % 30) == 0) std::fprintf(stderr, "[rpgcmbt] melee ...` | **только печать** |
| 6 | `static char scratch` | `src/game/console.cpp:339`, `:564` | `static char scratch[kFloorSlots][8];` | консоль (дополнение ввода), не тик |
| 7 | Настенное время | `rigid.cpp:895,1077,1088,1233,1236,1534`; `src/game/sound_field.cpp:1569,1771–1774,1841,1854,1906`; `src/world/floor_awaken.cpp:154,372,517,548,605`; `src/game/light_bake.cpp:217,240,294,474`; `light_vis_bake.cpp:439,587,810,853,900`; `src/game/floor_gen.cpp:401–404`; `src/game/floor_stream.cpp:211–223,320–326,340,375`; `core.cpp:500–504,518–521,847,864,883–889`; `rebake.cpp` (замеры секций) | — | **только печать/статистика** (сравнений «мс > порога» в решениях нет — грепом). Исключение одно, косвенное: срок подмены перепечки (§2). `RigidStats` с мс кладётся в `reg.ctx()` (`rigid.cpp:1084`), читателей вне rigid нет |
| 8 | Чисто | — | — | подтверждаю: `rand`/`random_device`/`mt19937`/`std::uniform`/`time(` в `src/{world,sim,ecs,game,core}` нет; `unordered_map` (`src/world/field.h:106`, `src/world/subfield.h:277`) только `find/emplace/count` (`field.h:53–95`, `subfield.h:235–266`); `combat.h:19` `#include <unordered_set>` — употреблений нет |

### Сверка 16 мест rigid.cpp (чистка до чтения)
`496` → `.clear()` в начале каждого подшага `1304`, наполнение только внутри подшага (`575` в `resolve_pair`, зовётся `1455/1463`; `1388`); `843→844`; `867→868`; `922→923`; `938` → `resize(outCap)` `943`, читается только `[0, got)` `951`; `939→950`; `1000→1001`; `1022` → `resize` `1027`; `1023→1033`; `1090→1092`; `1091→1093`; `1128→1131`; `1130` → `.clear()` `1477` внутри подшага, после цикла читается `1540` (последний подшаг этого вызова); `1171–1173→1175–1177`; `1597→1598`; `1741` → `assign` `1742`. Всё — скретч.

### Полный список изменяемого состояния вне `Core` (греп по `src/world src/sim src/ecs src/game src/core`)
**Глобальные области имён** (только два файла):
- `destruct.cpp:57` `g_supportGen`; `:354` `g_detachCapEvents`; `:1112` `g_bigFloodBudget` (getenv); `:1116` `g_bigConvertBudget` (getenv); `:1153` `g_bigCourt`.
- `presence.cpp:22` `g_consumers[16]`; `:23` `g_consumerCount`; `:25` `g_centers[8]`; `:26` `g_centerCount`.

**Статики функций, не const:** `destruct.cpp:1260` (печать); `combat.cpp:1895` (печать); `console.cpp:339`, `:564` (консоль).

**`static const`, вычисляемые при первом вызове (побочный эффект один раз):** `destruct.cpp:551` `kDbg = getenv("GIGA_DETACH_DBG")` — только печать (`:526–529`); `rebake.cpp:167` `kPin = getenv("GIGA_LIGHT_VIS_PIN")` — только печать; `rigid.cpp:909`, `:989` — `presence_register(...)` пишет `g_consumers` (номер потребителя зависит от порядка регистрации в процессе; на исход влияет только через бюджет N, он — константа); `sound_field.cpp:405` — чистая функция константы.

**`thread_local`, вне rigid** — все чистятся до употребления, кроме отмеченных:
`anchor.cpp:62→63`; `loot.cpp:71→72, 73→74`; `impact.cpp:150→151`; `combat.cpp:428→429, 662→663, 957–958→959–960, 1048→1049, 1086→1087, 1197→1198, 1200` (чистится в лямбде `1203`, флаг построения — локальный `1201`), `1518→1519, 2013–2014→2015–2016`; `encumbrance.cpp:121→122`; `body_pose.cpp:343→344, 598→599, 623→624`; `prop_system.cpp:368` (`assign`), `374→375`, `415→416`, `784→785`; `perceive.cpp:320` (чистит `census_bodies`, `perceive.cpp:201`), `323–326` (корзины: `bucketHead` восстанавливается в `:550–551` после прохода; `bucketInit` — однократно).
- **`perceive.cpp:127` `static thread_local LightCacheSlot cache[4096]` — кэш света между тиками.** Ключ (`:132–135`): адреса `&reg`, `&lightVis`, `&grid`, `period = tick / kPerceivePeriod` (`:310`), `lampsHash` (`:314`), id сущности, позиция ×4. Поколения запечённой видимости в ключе нет: после подмены `light_vis_` (тот же адрес члена) внутри того же периода возвращается старый множитель. Вывод: детерминирован при одной истории; канал, по которому время подмены (§2) доходит до восприятия; в одном процессе ключ по адресам может совпасть у нового `Core`/слота мира.

**`mutable` члены:** `src/game/sound_field.h:139` `cache` (мемо распространения и стен), `:140` `stats`. Мемо стен (`sound_field.cpp:443–457`) ключуется парой КЛЕТОК (`cell_at(srcPos)`, `cell_at(listenerPos)`) и эпохой графа → результат зависит от того, какая позиция в паре клеток спросила первой. Вывод: детерминирован при одной истории; сбрасывается вместе с подменой звукового поля (кэш едет внутри `SoundField`, `rebake.cpp:303–305`) → ещё один канал времени подмены.

**Потоки/время:** `std::thread` — `rebake.h:193`/`rebake.cpp:400, 513`, `jobs.h:25`; `std::async` — нет; `std::this_thread` — `core.cpp:70`; атомики — `rebake.h:194–197`.

---

#### 2. Перепечка навигации, света и звука

### Механизм
- Строка таблицы тика №1 — `{"nav", step_nav}` (`core.cpp:714`), `step_nav` `core.cpp:62–86` зовёт `f.nav.step(now)` каждый тик.
- Свежий бейк при подъёме: `core_floor_up` → `f.nav.start_fresh(..., /*lightAsync*/ false, &f.doors)` (`core.cpp:1043–1044`), `f.navWaitFresh = true` (`:1045`). В `start_fresh` свет печётся синхронно на главном потоке (`rebake.cpp:489–496`, `bake_light(*this, 0)` → потоков = hw), зоны и звук — воркером `start_worker(0)` (`:501`).
- Мутация геометрии: `core_geometry_changed` (`core.cpp:870–920`) для писателей с `kDebtRebake` зовёт `patch_carved_cells` (`:900–901`). Писатели с этим долгом (`src/game/geom_writer.h:60–84`): `Carve`, `Door`, `Brush`, `Medium`, `Anomaly` (`mask=true`) и `Pin` (`bodySolid`). В тике это `step_door_crowd` (`core.cpp:362–377`), `step_prop_pins` (`:379–386`), `step_combat_carve` (`:506–546`), `step_anomalies` (`:158–177`).
- `patch_carved_cells` (`rebake.cpp:639–688`): синхронно правит живые `navClear_`, `zones_.stand` и `soundField_` (`:663–664` → `patch_zones` `:278–288`, `patch_sound` `:307–320`); клетки, разошедшиеся с теневой сеткой, — в долг `carvedSinceLight_` и `++worldGen_` (`:666–687`). `set_light_table` тоже `++worldGen_` (`:364`; зовётся из `core.cpp:896` при смене излучателей).
- Расписание в `step` (`rebake.cpp:620–636`): полный цикл всех трёх секций, когда тихо `kRebakeQuietTicks = 256` тиков или просрочено (`kRebakeDeadlineTicks`), и `simTick - lastStartTick_ >= lastRebakeDurTicks_` (`:626–627`); иначе, если есть карвы и тихо 32 тика, — цикл одного света-заплаты (`:629–631`). `start_cycle` (`:519–552`) копирует тень и запускает воркер с `rebakeThreads_` потоками (`:551`).
- Подмена: в режиме `Cycle` — посекционно, как только воркер выставил бит в `doneMask_` (`:583–584`, `swap_sections` `:415–426`, с повтором заплат `carvedSinceLight_` поверх новой секции `:420–422`); по выходу воркера — остальное (`:585–587`). Пока `running_`, новые циклы и заплаты света не стартуют (`:565–618`).

### Почему момент подмены зависит от настенного времени
`doneMask_`/`exited_` выставляет воркер (`rebake.cpp:409`, `:411`), главный поток лишь опрашивает их раз в тик. Сколько тиков пройдёт между стартом и подменой = время бейка / время тика. В программе без окна тики идут без паузы, так что это число зависит от нагрузки машины, числа ядер (`rebakeThreads_ = max(2, hw/2)`, `rebake.cpp:341–343`) и планировщика ОС. Второй канал: `lastRebakeDurTicks_ = simTick - lastStartTick_` (`:599`) входит в условие следующего полного цикла (`:627`) — расписание будущих циклов тоже зависит от времени.

### Кто в тике видит разницу
- `zones()`: `core.cpp:286` (perceive), `:298` (ai), `:317` (ai_fight), `:322` (patrol), `:339` (place), `:346` (wander), `:352` (guide). Между заплатой и подменой граф зон (порталы, секторы) старый; синхронно правится только `stand`.
- `sound_field()`: `core.cpp:100` (witness), `:286` (perceive).
- `light_vis()`: `core.cpp:101` (witness), `:287` (perceive); указатель в `condView.body` (`core.h:228–230`) → условия строк (`step_triggers` через `tctx.view`, `core.cpp:117`).
- `light_table_baked_tag()`: `core.cpp:894–895` → `lamp_table_rebuild` переиспользует мёртвые слоты ламп только если `slotDeadGen[i] < bakedTag` (`src/game/prop_light.cpp:123`). Раскладка слотов `PropLight::slot` и таблицы ламп зависит от того, подменился ли уже свет.
- Вторично: кэш света восприятия (`perceive.cpp:127`) и мемо стен звука (`sound_field.cpp:443–457`), §1.
- Возврат `fresh == true` (только свежий бейк, `rebake.cpp:617`) → `wander_init`/`ai_init` (`core.cpp:77–78`) вешают компоненты телам.

### Что делает `step_nav` с `navWaitFresh`
`core.cpp:66–73`: флаг сбрасывается в первом же тике; если нет предсборки лифта (`c.streamer.prebuild_floor() == FloorRegistry::kNoFloor`, `floor_stream.h:89`), главный поток спит по 1 мс и зовёт `step(now)` с тем же `now`, пока свежий бейк не подменится. Флаг ставит `core_floor_up` (`core.cpp:1045`) и оболочка (`app_save_bridge.cpp:668`, `:1294`). Циклы после карва флаг не ждёт никогда.

В программе без окна свежий бейк поэтому детерминирован. Первый цикл возникает только после того, как геометрия разошлась с тенью. Порталы лифта, одетые при подъёме, уже лежат в тени: `floor_dress_lift_portals` (`core.cpp:1038`) идёт до `start_fresh` (`:1043`), см. `rebake.cpp:665`. Значит, первый цикл приходит с первой дверью, которую откроет толпа, первым карвом, аномалией или сдвигом закрепления; через 32 тика стартует заплата света, через 256 — полный цикл. Без дверей и боя прогон детерминирован, с ними — нет (вывод).

### Существующие двери и варианты детерминированной подмены без изменения игры с окном (только перечень)
1. `RebakeScheduler::baking()` (`rebake.h:86`) + `step(simTick)` (`rebake.h:77`) — цикл «пока печётся — `step`» в самой программе без окна после `core_tick`. Тот же приём уже в оболочке, но с `cancel()` перед ним: `app_save_bridge.cpp:749–753`, `:947–951`, `:1141–1146`, `main.cpp:2058–2062`. Без `cancel` цикл дожидается конца бейка и подменяет между тиками.
2. Флаг в `ActiveFloor` по образцу `navWaitFresh` (`core.h:186`), который `step_nav` (`core.cpp:66–73`) ждёт и для циклов; окно его не ставит. Это новое поле — слово владельца.
3. Синхронный бейк есть только у света свежего бейка (`lightAsync=false`, `rebake.cpp:489–496`); для циклов синхронной ветки нет.
4. `cancel()` (`rebake.h:68`) перед каждым тиком — циклы гасятся. Тик становится детерминирован, но граф не обновляется никогда: смысл другой.
5. `set_rebake_threads(int)` (`rebake.h:84`) — меняет только длительность бейка, не детерминирует.
6. `join_worker()` (`rebake.h:145`) — закрытая, снаружи не позвать.
Двери вида `wait()`/`fresh()`/`busy()` нет; есть `ready()` (`rebake.h:87`, это `zones_.built()`) и `take_prebuilt()` (`rebake.h:71`).

---

#### 3. Генерация этажа и число ядер

- Цепочка: `ensure_loaded` (`floor_stream.cpp:253–289`) → `build_world_half` (`:209–251`): `scrub_world_slot`, `floor_declare_rules`, `restore_` **или** `generate_floor` + `floor_apply_rules` (`:216–221`), `floor_awaken` (`:225`), `floor_open_frontier` (`:226`), `bake_antourage`/`floor_antourage_extra`/`antourage_index_anchors` (`:247–249`, все берут `const World&`: `antourage.h:74,77`, `floor_gen.h:56`); затем `declare_zones`, `stamp_protection`, `embody_crowd`, `embody_mobs`. Потоков в этой цепочке нет; в модулях этажей, антураже, аномалиях и программах `parallel_for`/`std::thread`/`hardware_concurrency` грепом не найдено.
- Параллель есть только через `parallel_for` (`jobs.h:10–37`, закон в шапке `:9`: «body … пишет лишь память своего i»):
  - `floor_awaken.cpp:192` — по срезам z; счётчики в массивах по z (`:185–187`), битсеты выровнены по слову (`static_assert`, `:176`); суммы целые.
  - `destruct.cpp:1052` — по z, битсет выровнен (`static_assert` выше `:1045`).
  - `light_bake.cpp:225`, `:491` — по z, пишут `mat[i]` своей клетки; список ячеек собирается потом последовательно (`:232–238`).
  - `clearance.cpp:98` — по z, своя клетка.
  - `stand.cpp:353–363` — чанки по 4 среза z с шагом `t`; `write_summaries` пишет только внутренние клетки блока (`stand.cpp:311–320`).
  - `zone_nav.cpp:771`, `:880` — по сектору / по источнику, каждая задача пишет свою строку матрицы; целые `uint16`.
  - `light_vis_bake.cpp:474–490` (полный): лампы режутся сплошными кусками по порядку, попадания складываются по воркерам в порядке ламп, в ячейке — сортировка по `(score, id)`, полный порядок (`:529–560`); статистики — целые атомики (`:528–575`), средние считаются после из целых.
  - `light_vis_bake.cpp:868–883` (заплата): сплошные куски `affected` по порядку, затем `std::sort` по `(cell, lamp)`.
- Вывод: байты генерации и бейков от числа потоков не зависят, сумм float по разбиениям нет. Число ядер влияет на исход только через время бейка → тик подмены (§2).
- Подъём этажа в ядре (`core_floor_up`, `core.cpp:1011–1052`) зовёт `floor_place_content` с `tick_of(c)` (`core.cpp:836–837`; `FloorPlaceCtx::tick`, `src/game/floor_seam.h:27`). Ни один модуль `ctx.tick` не читает (греп по `src/game/floors`) → контент от тика не зависит. `embody_points` берёт тик для старта `Acting` мобов (`mob_spawn.cpp:150`, `:279`).
- Для (в): `floor_file_write` без ключа и без базы пишет полный снимок (`save.cpp:1981–1983`), `snapshot_floor` — `static` (`save.cpp:1603`), наружу не выставлен.

---

#### 4. Байты записи

### `MacroSim::dump` (`src/game/macro_sim.cpp:813–865`)
- Шапка `DumpHead h{}` (`:819`), явное поле `pad` (`:780`), `static_assert(std::has_unique_object_representations_v<DumpHead>)` (`:793`).
- Столбцы пула (`NpcPool::for_each_record_column`, `src/game/npc_pool.h:298–320`: flags…needs, gen, nextFree; без `slotInBucket_`) и `MacroSim` (`macro_sim.h:176–181`) копируются `memcpy` по `count_` строк (`:851–855`, `:860`). Каждый тип под `static_assert(has_unique_object_representations_v<T>)` (`:802`), `FloorColumn` и `Journey` — тоже (`:798–799`). Этот признак ложен для типов с float и с неявным паддингом, значит в этих блоках нет ни float, ни дыр. В `Needs` паддинг явный: `pad_[3] = {}` (`npc_pool.h:122`).
- Хвосты: блок столбцов — `calloc` (`npc_pool.cpp:20`), при повторном `init` обнуляются строки до прежнего `count_` (`:29`); в дамп идут только строки `[0, count_)`. `FloorColumn` обнуляется `t.floors = FloorColumn{}` (`core.cpp:944`).
- Маскирование производного: бит `NpcEmbodied` снимается всегда, `NpcPlayer` — у мёртвых (`:856–859`).
- Порядок `journeys_` — история (вектор, `:863–864`); порядок байт — хоста.
- Вывод: при равном состоянии байты равны, адреса не участвуют.

### `save_write` (`src/game/save.cpp:483–560`)
- `Writer` пишет поле за полем LE (`:42–84`); float — копией битов (`:76–80`), поэтому `-0.0`/`+0.0` и полезная нагрузка NaN различимы в байтах.
- `memcpy` структур нет. Вставки сырых байт: `macroBlob` (`:505`, см. выше), `craft_write` поле за полем (`src/game/craft.cpp:273–281`), `fastTravel.raw()` — массив `bits_` (`src/game/fast_travel.h:115–120`).
- `Equipped` — побайтно `at[]` и `off` (`save.cpp:244–245`); `Inventory` — по ячейке (`:224–230`); `Acting` (`:256–265`); `EffectSlots` (`:268–270`).
- Шапка: отпечатки таблиц — чистые функции (`:406–439`), `crc32` тела (`:553`).

### `floor_file_write` (`save.cpp:1914–2003`) и `snapshot_floor` (`:1603–1767`)
- Записи сущностей — `visit_*` поле за полем (`:301–373`); `PropRecord.box` — только `kind`, `opened`, `inv` (`:356–360`); `memcpy` нет.
- Геометрия: обход клеток в порядке индекса (`:1621–1680`, `:1696–1763`), пятна — в порядке индекса, нулевые однородные страницы пропускаются (`:1377–1381`).
- С ключом модуля и без базы (так пишет оболочка, `app_floor_io.cpp:91`) база **перегенерируется** в стековом `World` (`:1973–1980`: `floor_declare_rules`, `generate_floor`, `floor_apply_rules`, `settle_uniform_pages`) — отпечаток этажа стоит одной генерации.
- Дельта-режим нечувствителен к наличию «неявных» страниц (`page_equals_implicit`, `:1716–1738`), полный — чувствителен (`:1668–1680`). Вывод.

### Порядок записей в `gather_floor_entities` (`save.cpp:819–934`)
- Секции — обходы видов EnTT: пропы `view<const PropOf, const Transform>` (`:826`), трупы `view<const Corpse, const Transform>` (`:859`), подбираемое `view<const Pickup, const Transform>` (`:883`), обломки `view<const RigidBody, const Transform>` (`:895`); дельты комнат — по номеру комнаты (`:917–931`).
- EnTT 3.14: вид идёт по самому короткому хранилищу (`view.hpp:237–246`, `unchecked_refresh`), начиная с `end() - offset()` (`view.hpp:343–345`); итератор `sparse_set` разыменовывает `packed[offset-1]` и идёт к началу (`sparse_set.hpp:68–69`, `:612–614`) — **обратный порядок упакованного массива**. Удаление — swap-and-pop: политики `in_place_delete` в `src/` нет, `.sort<>` на хранилищах нет (греп). Id сущностей — из списка свободных реестра.
- Вывод: порядок — функция истории создания и удаления (и того, какое хранилище короче), не адресов памяти. Для (а) детерминирован.
- **Следствие для (б), вывод:** подъём создаёт сущности в порядке записей (`spawn_prop_records` `:948–978`, `spawn_corpse_records` `:780–815`, `spawn_pickup_records` `:991–996`, `spawn_debris_records` `:747–763`), а следующая свёртка обходит их задом наперёд. Секции файла этажа переворачиваются при каждом «свернуть∘поднять» (период 2). Побайтное равенство файла этажа не выполнится; равенство мультимножеств записей этот пункт не ломает.

---

#### 5. Состояние активного этажа: что в записи, что выводится, что теряется

`ActiveFloor` (`src/game/core.h:162–219`):

| Поле | Судьба |
|---|---|
| `stack` (`:163`) | мир активного слота → файл этажа: типы, маски, страницы материала, пятна. Не пишутся и **выводятся** при подъёме: поля среды (`floor_awaken`), поле аномалий (переписывается каждый тик, `core.cpp:138–151`), тяга (правила), щиты/группы масок (`stamp_protection`, `floor_declare_doors`), закрепления пропов `pins_` (`macro_grid.h:130–149`, отдельно от масок; `prop_pins_sync`, `core.cpp:839`) |
| `reg` (`:164`) | пропы/трупы/подбираемое/обломки → записи этажа; RPG-листы тел → пул (`sheets_to_rows`, `src/game/embody.cpp:101–108`); игрок → `SaveState.player/acting/effects/ranged` (оболочка). **Теряются:** живые мобы (в столбце только число `FloorRow.mobs`), позиции и скорости встроенных жителей (`cx/cy/cz` пишет только `fold_back`, `embody.cpp:110–127`, — не сейв), `Acting`/компоненты мозга у жителей, заряды в полёте (`save.cpp:828`, `:900`), связи и сегменты тел (пересобираются) |
| `bus` (`:165`) | теряется (чистится каждый тик, `core.cpp:125`) |
| `rooms` (`:166`) | `rep/owner` → `RoomDelta` (`save.cpp:917–931`); остальное выводится (`take_zones`, `rooms_supply_rebuild`); `supplyIdx/occupants` (`room.h:52–53`) и запасы — теряются/выводятся |
| `triggers` (`:167`) | журнал → `SaveState.triggerJournal` (оболочка, `app_save_bridge.cpp:280–286`); `floorZ_`, `lastDrainTick_` (`trigger.h:99–100`) — теряются |
| `programWorld` (`:168`) | **теряется** (в `save.cpp` нет) |
| `noise` (`:169`) | теряется (`noise_clear` при входе, `app_save_bridge.cpp:309`, `:1066`) |
| `nav` (`:170`) | выводится (свежий бейк) |
| `doors` (`:171`) | выводится (`floor_declare_doors`, `core.cpp:1035`); положение створок — в веществе мира |
| `aiCfg` (`:172`) | константа |
| `lights` (`:173`) | выводится (`core.cpp:847–860`); слоты ламп, надгробия и `tableGen` — **теряются** (раскладка новая) |
| `number`, `layer` (`:175–176`) | выводятся; слот может стать другим |
| `anomalyClaims/Cells/Layer/Floor/Geometry/Matter` (`:177–182`) | скретч тика, выводятся из летописи |
| `player` (`:183`) | выводится (воплощение) |
| `seat` (`:184`) | ввод; `prevButtons` теряется |
| `witnessHold`, `navWaitFresh` (`:185–186`) | флаги оболочки / подъёма |
| `doorDirty*`, `stainDirty`, `excretedCells`, `combatCarves`, `judgeDirty`, `pinCells` (`:188–199`) | долги тика, гасятся в том же тике; `doorDirtyBuilt` при подъёме без файла наполняет `floor_dress_lift_portals` (`core.cpp:1037–1039`) |
| `antourageFalling` (`:193`) | **теряется**; антураж перепекается из мира |
| `particleBursts`, `carveScratch`, `carveResult` (`:195–197`) | скретч / оболочке |
| `geomEcho*`, `carveEcho*` (`:202–206`) | слушатель-оболочка |
| `anchorsLost`, `geomStats`, `tally` (`:207–210`) | счётчики |

Вне `ActiveFloor`, но в `Core`: `streamer` (антураж, тела, точки, зоны, слоты — выводятся), `condView` (указатели). В `Tower` не попадают в `SaveState`: `params` (`params.seed` выводится из `passport.seed`, `core.cpp:941`), `stats`, `registry`. В `SaveState` есть поля, которых нет в `Tower`: `ledger` (`main.cpp:566`), `kills` (`main.cpp:584`) — оболочка. Вне `Core` и вне записи — `g_bigCourt` (§1).

### Что сломает (б) «свернуть∘поднять = тождество на записи» без тиков между
1. **Обратный порядок секций файла этажа** (§4) — ломает побайтно на каждом цикле (вывод, уверенно).
2. **Масса обломков**: свёртка пишет `massKg = 1/invMass` (`save.cpp:911`), подъём ставит `invMass = 1/m` (`rigid.cpp:1676`, тот же путь у ящика `:1692–`). `1/(1/m)` во float не всегда равно `m` → дрейф битов (вывод, IEEE).
3. **Статичный проп с мёртвым якорем** при подъёме отрывается (`save.cpp:975–977`, `!anchor_alive(...)`) → у записи появляется флаг `kPropRecDetached` (вывод; если за тики до свёртки якорь уже судился, случай пустой).
4. **Игрок, путь оболочки:** подъём ставит `Acting` только если окно открыто, `EffectSlots` — только если действует хоть один эффект (`app_save_bridge.cpp:1037–1046`). Свёртка пишет компонент как есть, а при отсутствии — значение по умолчанию (`:266–273`). `Acting` у игрока снимается лишь в `combat.cpp:480`, поэтому закрытые окна и истёкшие `until[]` живут в компоненте и попадают в R, а в R' будут нули (вывод).
5. **Подъём без сиденья** (`core_floor_up(..., kInvalidNpc, ...)`, так зовёт `giga_headless.cpp:26`) назначает тело ввода и пишет в пул: `set_faction(kFactionOwn)`, `brain = kBrainOwn`, `needs_new_trip` (`floor_stream.cpp:122–127`, `:155`; `needs.cpp:106–109`) → `macroBlob` другой. Оболочка передаёт найденного игрока (`app_save_bridge.cpp:987–997`).
6. **Позиция игрока:** `place_body_at` ставит позицию точно, кроме случая «в тверди» (`save.cpp:1203–1213`); ядро при подъёме ещё зовёт `place_bodies_safely` (`core.cpp:840`) — двигает тела в тверди (вывод: в обычном случае тождество).
7. **Мутации внутри свёртки:** `desire_sweep` (`app_save_bridge.cpp:288`) и `sheets_to_rows` (`:275`) меняют `Tower` при свёртке. Идемпотентность на том же тике не проверял.
8. Не ломают (вывод): `macroBlob` (масками производного, `memcpy` без дыр), летопись (`save_facts`/`load_facts` сохраняют порядок, `chronicle.cpp:84–112`; при пустом кольце теряется только `next_`, в байтах его нет), дельты комнат, геометрия в дельта-режиме, пятна.

---

#### 6. `giga_headless` сегодня (`tools/giga_headless.cpp`, 51 строка)

- Аргументы: `этаж` (`atoi argv[1]`, по умолчанию 0), `тиков` (`atoll argv[2]`, 1280), `сид` (`strtoul argv[3]`, `kDefaultWorldSeed = 1337`, `world_passport.h:7`) — `:13–17`.
- Шаги: `make_unique<Core>` (`:21`) → `world_birth(core, seed)` (`:24`) → `core_floor_up(core, floor, kInvalidNpc, {})` с замером (`:25–29`; пустая `FloorDeltaTake` → этаж генерируется) → выход 1, если тела ввода нет (`:30–33`) → `ticks` раз `core_tick(core); f.particleBursts.clear();` (`:39–42`) → печать.
- Печать (stderr): `[headless] этаж …, тиков …, сид мира …`, `… поднят за … ms, слой …`, `тик …, тики … ms (… ms на тик)`; плюс всё, что печатают системы. Отпечатка, свёртки и подъёма нет.
- Расхождение с `AGENTS.md`: там сказано «перепечку навигации и долг дверей порталов она пока опрашивает и платит сама». В коде программа этого не делает: перепечка — строка `nav` таблицы (`core.cpp:714`), долг порталов платит `step_door_crowd` (`core.cpp:371–376`). Запись в `AGENTS.md` устарела (вывод).
- Чего не хватает для отпечатка:
  - **Свёртка `Tower` → `SaveState`** живёт только в оболочке: `fill_run_state` (`src/app/app_save_bridge.cpp:234–291`). Она читает ECS игрока (`Equipped`, `PlayerRanged`, `Acting`, `EffectSlots`, `Look`, `Transform`) и состояние оболочки (`ledger`, `kills`), зовёт `sheets_to_rows`, `MacroSim::dump`, `save_facts`, `save_journal`, `desire_sweep`. Двери ядра «свернуть мир» нет. Составные части публичны в `giga_game`: `MacroSim::dump` (`macro_sim.h:144`), `Chronicle::save_facts`, `TriggerSystem::save_journal` (`trigger.h:68`), `sheets_to_rows` (`embody.h:64`), `desire_sweep` (`desire.h:86`), `save_write` (`save.h`).
  - **Свёртка активного этажа:** `gather_floor_entities` (`save.h:271`) и `floor_file_write` (`save.h:223`) публичны. Ключ модуля собирает оболочка: `module_key_for` (`app_save_bridge.cpp:178–184`) через `kind_for_floor` (`src/app/app_floor_setup.cpp:32`); в ядре есть `FloorRow.kind/seed` (`core.cpp:952–953`) и `module_gen_version` (`floor_gen.h:32`). Двери ядра «дельта этажа» нет.
  - **Подъём `Tower` из `SaveState`** — только оболочка: `perform_load_run` (`app_save_bridge.cpp:839–1133`): `keep_only`/`unload`, `MacroSim::raise`, фракции/экземпляры/желания, тик, поиск игрока, `core_floor_up(seat, delta)`, `apply_player_snapshot` (`save.h:325`), `Equipped`, крафт, `kills`, ranged/melee, `Acting`, эффекты, быстрые поездки, журнал триггеров, летопись, `triggers.set_floor`, `place_body_at`, `Look`.
  - **Подъём этажа из файла:** у ядра есть хук сущностей `FloorDeltaTake` (`core.h:241`, `core.cpp:819`) и хук мира `FloorStreamer::set_floor_restore` (`floor_stream.h:36–37`). Сегодня его наполняет оболочка `FloorIoState::apply_floor_file` (`app_save_bridge.cpp:485–492`); `floor_file_read` публичен (`save.h`).
  - **Сброс суда:** `big_judge_reset()` (`destruct.h:144`) при свёртке/подъёме в ядре не зовётся (§1).
  - **Детерминированная подмена перепечки** — §2.

---

#### 7. Чего не проверил

- Ничего не собирал и не запускал: ни одного прогона «два раза один сид», ни свёртки-подъёма. Все «вывод» — по чтению.
- Обратный порядок секций (§4) выведен из исходников EnTT 3.14 и `save.cpp`; не проверял, не переставляет ли кто-то хранилища `PropOf/Corpse/Pickup/RigidBody` между подъёмом и свёрткой (сигналы `on_construct/on_destroy`, например `prop_system.cpp:545–546`).
- Идемпотентность `desire_sweep` и `record_floor` на том же тике; тождество подъёма трупа (`spawn_form_segments` может трогать корень), подбираемого (`spawn_pickup`) и `put_prop` (ставит ли проп ровно в `rec.pos/q`).
- `1/(1/m)` — что дрейф реально случается на массах из таблиц, не считал.
- Неопределённое поведение и чтение неинициализированной памяти в системах тика — не искал (санитайзеры не гонял).
- Глобалы, объявленные одной строкой со скобками (`T g(...)`), ловил двумя грепами разной формы; полноты не гарантирую. Статики классов, определённые в `.cpp` как `T C::m`, грепом не нашлись.
- `SoundSpreadCache` (`sound_field.cpp:89–130`): разобрал только мемо стен; ключи распространения по `noiseSlots/pointSlots` не разбирал.
- Перечень потребителей `BodyView` с указателем на свет (условия строк) поимённо не собирал.
- Гонок данных между воркером и главным потоком не нашёл (воркер читает копии: тень, `snapRooms_`, `snapClear_`, `doorsSnap_`, `lampsSnap_`), но доказательства нет.
- `kind_for_floor(n)` против `FloorRow.kind` — равенство не сверял.
- Сбрасывает ли `scrub_world_slot` (`floor_stream.cpp:24–28`) закрепления `pins_` сетки при переиспользовании слота — не смотрел.
