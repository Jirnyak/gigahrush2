# GIGAHRUSH 2 — МАСТЕР-ПЛАН БЭКЕНДА, ЯДРА И СИСТЕМ СИМУЛЯЦИИ

> **Статус документа и иерархия авторитетов (§89.1 п.11, §90):**  
> Единственной конституцией замысла остаётся [CANON.md](../CANON.md) (S1–S33), единственной верифицированной картой реального кода — [SKELETON.md](../SKELETON.md), операционной эстафетой — [NEXT_SESSION.md](../NEXT_SESSION.md), а политикой Этапа Выпуска — [AGENTS.md](../AGENTS.md) и [problems.md](../problems.md) §90. Настоящий документ **не является** второй конституцией над каноном: это сверенный с кодом инженерный и системный мастер-план доведения ядра, симуляции, боя, ИИ, материи и архитектуры GigaHrush 2 до релиза раннего доступа (и далее на 100+ часов эмерджентной игры).
>
> **Актуализация по результатам Opus-аудита (`markoaudit/master-plans-audit-2026-12-01.md`):**  
> Снято и выверено по живому дереву **2026-12-02, HEAD `2e74f407`** (после 9 ночных коммитов `bcdd6493..2e74f407`: `data/lights.csv` + `prop_light` П4а, `interactables.csv` П4б–г, 6-й канал `Chemistry`, урон от материи `materials.csv`, эпик «ВСЁ — МАТЕРИЯ» `d46af32e`, `data/transitions.csv` огонь/топливо, пропуск динамики в `room_supply` `2e74f407`). Все ~60 устаревших/неверных ссылок и 22 расхождения с решениями владельца из первой редакции (`a68a2492`) полностью вычищены.
>
> **Конвенции обозначений (Закон №0 / Ноль галлюцинаций):**
> - Существующие символы и файлы указаны в форме `symbol@path` и проверены на HEAD `2e74f407`.
> - Любые проектируемые новые файлы, структуры, функции и колонки явно помечены маркером **`[NEW]`**.
> - Любые изменяемые существующие файлы, структуры и функции явно помечены маркером **`[MODIFY]`**.
> - Уже выполненные вехи помечены **`[DONE на HEAD 2e74f407]`**.
> - Все инженерные контракты строго соблюдают законы движка: **C++23**, **`-fno-exceptions -fno-rtti`**, **0 `virtual`**, **0 аллокаций в тике 125 Гц**, **POD-строки с `GIGA_ROW` / `GIGA_ROW_BYTES`**, **капы степеней двойки `GIGA_PO2`**, **изотропный тор `wrap_macro`/`wrap_delta3` + `GravityFrame`**, **ацикличность Лестницы S33**, **«каждая версия игры — новые сейвы» (§89.1 п.8)**, и **DoD = живой прогон с приборным числом + `ctest` (§90.1)**.

---

## ОГЛАВЛЕНИЕ

1. [Хирургический аудит состояния ядра на 2026-12-02 (HEAD `2e74f407`)](#1-хирургический-аудит-состояния-ядра-на-2026-12-02-head-2e74f407)
2. [Замыкание Лестницы S33 (от `up=8, cycle=25, faction=14` к `0/0/0`)](#2-замыкание-лестницы-s33-от-up8-cycle25-faction14-к-000)
3. [Эпик S32 «Вещь и навес» + «Всё — материя» (П1 → П2 → П2б → П2в) и бартер частичных стопок](#3-эпик-s32-вещь-и-навес--всё--материя-п1--п2--п2б--п2в-и-бартер-частичных-стопок)
4. [Эпик S29 «Действие → Эффект», Шутер (Ш2б, Ш5, Ш1+Ш3, Ш6) и Фракция игрока (S19)](#4-эпик-s29-действие--эффект-шутер-ш2б-ш5-ш1ш3-ш6-и-фракция-игрока-s19)
5. [Живой ИИ, эмерджентный социум (S13 / S19 / S21 / S30) и Холодный миллион (S6)](#5-живой-ии-эмерджентный-социум-s13--s19--s21--s30-и-холодный-миллион-s6)
6. [Лифт-лимб 2×2 (`CabinManifest`), физика (§64в / S31), GPU-аллокатор страниц (S16.9), горячие точки CPU и Самосбор-директор](#6-лифт-лимб-22-cabinmanifest-физика-64в--s31-gpu-аллокатор-страниц-s169-горячие-точки-cpu-и-самосбор-директор)
7. [Психологические крючки геймплея через честные системы ядра](#7-психологические-крючки-геймплея-через-честные-системы-ядра)
8. [Мастер-очередь 42 атомарных тикетов (`T-01` .. `T-42`) в порядке Этапа Выпуска](#8-мастер-очередь-42-атомарных-тикетов-t-01--t-42-в-порядке-этапа-выпуска)
9. [Протокол Живого Плана и Правило Двух Линий (Линия А / Линия Б)](#9-протокол-живого-плана-и-правило-двух-линий-линия-а--линия-б)

---

## 1. ХИРУРГИЧЕСКИЙ АУДИТ СОСТОЯНИЯ ЯДРА НА 2026-12-02 (HEAD `2e74f407`)

### 1.1. Базовая точка отсчёта и честная ревизия: ЧТО УЖЕ ПОБЕЖДЕНО НА HEAD `2e74f407`

Замеряемое состояние дерева на **HEAD `2e74f407`** (**ctest 13/13**):
- `game_test`: **252 166 checks, 0 failures** (`CMakeLists.txt:3075`)
- `world_test`: **16 223/16 223 checks passed** (`CMakeLists.txt:1121`)
- `medium_test`: **3 126/3 126 checks passed** (`CMakeLists.txt:852`)
- `verlet_test`: **125/125 checks passed** (`CMakeLists.txt:893`)
- `audit_findings`: **1 461 checks, 0 failures** (`CMakeLists.txt:1203`)
- `e2e_test`: **1 496 checks, 0 failures** (`CMakeLists.txt:3164`)
- `row_law`: **PASS structs=35 contours=35** (`CMakeLists.txt:3399`)
- `ladder`: **`GIGA_LADDER=PASS files=324 modules=115 wall=0 up=8 cycle=25 faction=14`** (живой прогон `cmake -P tools/check_ladder.cmake`)
- Форматы: `kSaveVersion = 31u`, `kFloorFileVersion = 11u` (`src/game/save.h:275,728`; старая ветка чтения v7 снесена в `94b579e4`).
- Материалы: **`kMatCount = 45`** (`src/world/materials.h:68`): 29 строк `data/materials.csv` (`0..28`, включая `acid=23, smoke=24, blood=25, fire=26, fuel=27, tnt=28`) + 16 выведенных рыхлых двойников (`29..44`: `rubble_concrete..rubble_tnt`). **Предупреждение:** никогда не определять рыхлое диапазоном `id >= 23` (там кислота и огонь!) — только `kMatRubbleOf` / `material_is_medium@src/world/material_props.h`!

Ниже — **подтверждённые закрытые победы** (которые НЕ нужно проектировать повторно и нельзя ломать):

| Подсистема | Что уже исполнено в коде (HEAD `2e74f407`) | Коммиты / точные адреса |
|---|---|---|
| **Лестница S33 — стена + срезы 1–9, 12, 17–19 + SCC #2** | 13-й ctest `ladder` (`tools/check_ladder.cmake`), 115 модулей (`tools/ladder_rungs.txt`). Стена каталогов = **0**. Срезаны `up` **31 → 8**, `cycle` **42 → 25** (цикл сборщиков SCC #2 уже закрыт; оставшиеся 25 модулей — один узел ступени тел и его 3 хвоста L4/L5/L6/L8; `prop_system → charge` уже ушёл с `d46af32e`!). | `6b9bc876`..`d46af32e`, `tools/ladder_ledger.txt` |
| **S32 П0 + П4(а–г) целиком `[DONE]`** | Прибор `[вещь]` (`thing_census@src/game/loot.h`); сеялки в `floor_dress` (M); **`data/lights.csv` + `prop_light` (L5) + `attach_prop_light` + `DeviceBand::light` без умолчания + прибор `[свет]`**; **смысл мебели вынесен из `props.csv` в `data/interactables.csv` (`kind`, `verbs`, `craft_station`, `pose_node`) + `interactor` (L5) + `attach_prop_interact` + прибор `[место]/[запас]`**; `rooms_supply_rebuild` пропускает сорванные `DynamicBodyTag` пропы (`2e74f407`). | `2b8abfc7`, `87a08197`, `19d43b24`, `64df6459`, `f1ad3f19`, `2e74f407` |
| **Эпик «ВСЁ — МАТЕРИЯ» + 6-й канал `Chemistry` + `transitions.csv` `[DONE]`** | Проп = форма из материалов (`fill_mat_id`, `fill_atoms` в `data/props.csv`). Единая дверь уничтожения пропа `destroy_prop@src/game/prop_system.h:453` (`pour_matter` + черепки + взрыв по колонке `blast_eq_g` материала). `Charge` растворён в материалах (`ChargeArmed` — только фитиль). Добавлен 6-й канал `DamageChannel::Chemistry` (`src/game/damage_channel.h`), урон от опасной материи колонками `materials.csv` (`dmg_channel`, `dmg_hps`, `material_damage_step@src/game/combat.h:1149`), и таблица переходов `data/transitions.csv` (`fire`↔`smoke`↔`water`, `fuel`+`fire`→`fire`). Сняты все 3 заслонки фазы света жидкости/газа (`acid`/`fire` светят на ходу!). | `94b579e4`, `2569a77f`, `1580c00d`, `3194da57`, `5aa7790a`, `d46af32e` |
| **Анкета записи, Опыт О1/О2/О4а/О5, Мир-актор** | `RpgStats` в колонке `NpcPool`, здоровье рождается по листу (`give_sheet`), `embody`/`fold_back` и сейв **v31** везут лист. Цены опыта в `mobs.csv`/`verbs.csv`, читатель `deed_xp_step@src/game/xp.h`. `kWorldActor@src/game/combat.h:243` снял самообвинение при падении. Богатство `record_wealth@src/game/loot_roll.h`, перепись `[rank]` (`rank_census@src/game/xp.h`, чисто информационная, эффектов нет!). | `25d91d66`, `c01ae2b0`, `src/game/xp.h` |
| **Походка S30 и темп `Climb::pace`** | Шаг `1.35 м/с` / бег `6.0 м/с` едины для всех тел, Shift расходует воду (`Needs::water`), `body_pace@src/game/encumbrance.h` пишет `Climb::pace` каждому телу, прибор `[темп]`. | `733cfff6`, `src/game/encumbrance.h` |
| **Шутер Ш2 + Л1** | Единая дверь стрельбы `ranged_step@src/game/combat.h` + `HandTrigger` и честный расход патронов для любого тела; `loot_roll` + `data/loadouts.csv` (жители уже носят стволы и магазины). | `ae3fc767`, `27aecff5`, `data/loadouts.csv` |
| **Порог карва S16.5** | `carve_roll@src/world/destruct.cpp:739-749` имеет предел выносливости 1/4 (`kCarveEnduranceInv = 4`). Новая колонка `contact_area_cm2` отклонена владельцем. | `CANON.md` S16.5, `problems.md` §89.5 |
| **Физика трупов §64а/б + И1б + Пузырь F1** | Выключено самостолкновение цепи (`rbA.chain == rbB.chain`), пропущены спящие связи `liveLinks` (×17), внедрены `project_point_joint`, `contact_project`, `damp_point_joint`, `chainContacts`, передача опоры по суставу и пузырь F1 (`suspended`/`quietTicks`); `kStictionRate`/`kJointSlop` снесены владельцем. | `src/sim/rigid.cpp`, `src/sim/presence.h` |
| **GPU-автомат Ходы A/B/D/E/I + `fit_pool_` VRAM** | Динамический пул VRAM (`fit_pool_@voxel_mirror.cpp`), DMA-ридбек, директория нагрузки (Ход A), держ-решётка 16³ + курсор схлопывания однородных страниц (Ход B), `occPatchBuf_` (Ход D), канал запроса страниц `pageReqDev_` (Ход E), `fillBuf_` (Ход I), бюджет `131072u`, детектор застревания колонн. | `src/render/gpu_medium_pass.h`, `src/render/voxel_mirror.cpp` |
| **Единый проход мешей (S28.8) + `ZoneDist` + `comp_grow` + `vendor_kind_for`** | `PropPass` рисует и тела (7 частей), и пропы; `ZoneDist <= 2 MiB`; бит-параллельный залив субмаски уже есть (`comp_grow`); `vendor_kind_for@src/game/vendor.h:57` уже в дереве; `FastTravelState` уже сохраняется (32 Б с v10); `PowerGridState` уже работает (с `cutBits` §59.1 и сейвом). | `src/render/prop_pass.h`, `src/game/zone_nav.h`, `src/game/vendor.h` |

---

### 1.2. Матрица 14 ГЛОБАЛЬНЫХ системных тромбов (живых на HEAD `2e74f407`)

Ниже перечислены **только реально открытые на `2e74f407` системные блокеры**, очищенные от уже решённых задач и подтверждённые кодом + Opus-аудитом:

| # | Тромб (Системный дефект) | Точные адреса в коде (`2e74f407`) | Симптом в игре и масштаб ущерба | Канон / План | Линия / Приоритет |
|---|---|---|---|---|---|
| **T1** | **Остаток Лестницы S33: `up=8, cycle=25, faction=14`** | `tools/ladder_ledger.txt` (8 `up`, 25 `cycle`, 14 `faction`) | 8 включений вверх (`perceive`/`sight_probe`→`faction_relations`, `container`/`prop_system`→`room_supply`, `prop_system`→`body_pose`, `room_supply`→`loot`, `macro_sim`→`faction_relations`, `population`→`floor_gen`) держат 25 модулей в одном SCC-клубке. Форма внутреннего порядка `L7` ждёт решения владельца (`ladder.md` §3 п.16). | CANON S33, `ladder.md` | **А+Б / P0** |
| **T2** | **Нестреляющие жители (Ш3) и слепой прицел (Ш2б)** | `src/game/ai.cpp`, `src/game/combat.cpp`, `src/game/look.h`, `src/game/faction_relations.cpp` | Вооружённые жители не жмут `HandTrigger` — за 130 с живого прогона NPC набирают **0 XP**. Нет заявки прицела `Aim` с вертикалью, нет одного глаза тела, нет вступления в бой по сумме S13.2. | CANON S25.11, `shooter.md` | **Линия Б / P0** |
| **T3** | **Кулак проходит сквозь жителя (Ш6) + особые пути игрока (S7)** | `player_melee_step@src/game/combat.cpp`, `player_throw_step@src/game/combat.cpp`, `main.cpp` | Ближний удар итерирует только `view<MobRef>`: удар проходит сквозь жителя и карвит стену за ним, деяние `kVerbStrike` не публикуется. Статусы `playerStatus` и быстрая аптечка `use_best_heal` — только у носителя камеры. | CANON S7, S27.17 п.7, `shooter.md` Ш6 | **Линия Б / P0** |
| **T4** | **Одиночный флаг `is_player` вместо фракции игрока (S19)** | `rel_row@src/game/faction_relations.cpp:88`, `src/game/faction.h`, `src/game/perceive.cpp` | В `Faction` 5 обществ (`Citizens..Wild`), а 6-я строка матрицы привязана к биту `NpcPlayer` (`is_player`): **невозможно иметь союзника/напарника в своей фракции**, `kMobVsFaction[5]` недостижима. Вопрос формы к владельцу до Ш3! | CANON S19 (2026-12-01), S33 | **Линия Б / P0** |
| **T5** | **Нет единой системы «Действие → Эффект» (S29)** | `src/game/status.{h,cpp}`, `data/status.csv`, `playerStatus@src/app/main.cpp`, `Slowed@combat.h`, `use_best_heal@loot.h` | Статусы (`StatusSet`/`Slowed`) действуют **ТОЛЬКО на носителя камеры**; нет кровотечения, перелома, контузии, стимуляторов/ломки, эффектов PSI для всех тел через единую дверь и `Climb::pace`. | CANON S29, S22.8, `effects.md` | **Линия Б / P0** |
| **T6** | **S32 П1 → П2 → П2б → П2в + бартер частичных стопок** | `spawn_pickup@src/game/loot.cpp`, `thrownPropId@ranged_table.h`, `barter_commit@src/game/barter.h` | П4 завершён, но предмет на полу всё ещё золотой куб (`kPickupHalf`/`kPickupColor`, без `RigidBody`); брошенный предмет и выроненный — разные сущности; вещь в руке не рисуется мешем в `BodyParts` (гнездо `grasp`, решение 1 S32: показ записи сумки, НЕ отдельная проп-сущность!), фонарик от литералов камеры; **бартер (`u64` маска)** двигает стопку целиком! | CANON S32, `items-as-props.md`, `NEXT_SESSION.md` | **Линия А+Б / P0** |
| **T7** | **Выход теряет прогресс + перегенерация baseline на F5 + 3 горячие точки CPU** | `src/app/main.cpp` (выход без `save_run_now`), `src/game/save.cpp` (baseline World), `door_crowd_step@door_crowd.cpp` (**28% сэмплера §87.8**!), `zone_nav.h:317` (`kZoneFlowMaxPlanes = 16u`), `zone_nav.cpp:1041` (потеря `cancel`) | (а) Выход из игры теряет прогресс и в меню паузы нет «В главное меню» (S27.17 п.2); (б) каждое сохранение этажа заново генерирует базовый `World` (хитч на F5 + пик RSS); (в) `door_crowd_step` делает 2 линейных прохода по всем дверям на тело (**28% CPU**!); (г) в `zone_nav.h` висят отвергнутый §89.4 кап `16u` и 7 векторов `overflow*`; (д) `bake_zone_nav` не передаёт `cancel` в `bake_zone_dist`. | `master-plans-audit-2026-12-01.md` §ЦЕННОЕ, §87.8, §89.4, S27.17 п.2 | **Линия А / P0–P1** |
| **T8** | **Два решателя ИИ (`score_intents` vs `place_pick`), 3 слагаемых комнаты, `RoomRecord::rep`, модули профессий** | `score_intents@src/game/ai.cpp`, `place_pick@src/game/place.cpp`, `src/game/room.h`, `src/game/serve.cpp` | 13 полиномов `score_intents` конкурируют с единой суммой S13.2 (`place_pick`, 20 глаголов `data/verbs.csv`). 3 из 6 слагаемых комнаты (`СРЕДА`/`ФОРМА`/`НАРОД`) отсутствуют, `RoomRecord::rep` никто не читает, нет ИИ-модулей профессий (источников спроса S27.8 / S27.17 п.1), `Noise::actor` мешает `NpcId` и `entt::entity`. | CANON S12.4, S13, S13bis, S27.8, S27.17 п.1 | **Линия Б / P1** |
| **T9** | **Одиночный перенос в лифте (`CabinManifest`) + `shotRide` копия + лифт-кризисы** | `ride_elevator@src/game/elevator.cpp`, `unload@src/game/floor_stream.cpp`, `shotRide@src/app/main.cpp` | Лифт переносит ТОЛЬКО носителя `CameraTag`: попутчик сворачивается в покинутый этаж, моб/ящик/труп/граната в кабине уничтожаются при `unload`. `dir` в `ride_elevator` на деле дельта; `shotRide` дублирует прибытие. | CANON S9, S27.12, S27.17 п.5 | **Линия А / P1** |
| **T10** | **Самосбор-директор, гермоукрытие (`ProtectMask` S27.9), спящий LOS-гейт и пул PSI** | `src/game/samosbor.{h,cpp}`, `playerSheltered = false@main.cpp:6916`, `samosbor_census@samosbor.h:879` | (а) `playerSheltered = false` зашито — гермокомнаты не защищают НИКОГО (ни игрока, ни жителей!), хотя по S27.9 гермокомната лежит под `ProtectMask` и закрытая гермодверь даёт честное укрытие всем внутри; (б) `samosbor_census` оставляет `withLos = 0` (будится через `sub_march@world/los.h`!); (в) 7 вариантов Самосбора (`Classic..Veretar`) не меняют клетки/материю мира (S27.10); (г) падение `rpg->psi` до 0 не имеет последствий. | CANON S27.9, S27.10, `samosbor.h` | **Линия А+Б / P1** |
| **T11** | **GPU-автомат S16.9: CPU `open_frontier` R=6 + 186 216 немаскированных атомов S16.10 + `kMatCount <= 64` щит** | `open_frontier@src/render/gpu_medium_pass.cpp`, `floor_awaken@src/world/floor_awaken.cpp`, UBO `albedo[64]` | `open_frontier` R=6 на CPU тратит 4–8 мс и раскрывает ~1000 пустых страниц/с; при катастрофах переполняется окно `kRbSlotCap = 8192`; генераторы этажей оставляют 186 216 немаскированных статических атомов (S16.10); при росте `kMatCount` (уже 45 из 64!) нет `static_assert(kMatCount <= 64)` на шве с UBO рендера! | CANON S16.9, S16.10, `problems.md` §76, §89.5 | **Линия А / P1** |
| **T12** | **Поатомное попадание (S31), тело 32 части (S28.7) и физика §64в (статическое трение)** | `src/sim/rigid.cpp`, `src/game/combat.cpp`, `src/ecs/components.h` | Бой всё ещё судит тела сферой 0.75 м мимо `BodyParts` (против S31: сегменты/пропы обязаны штамповаться в разреженный субвоксельный слой тела этажа!). В `rigid.cpp` нет статического трения как закона (§64в) и цепочечного усыпления сверхплотной кучи. | CANON S28.7, S31, `problems.md` §64в | **Линия Б / P2** |
| **T13** | **Сломанный календарь Макросима (`daysPerTick=7`), линейный скан 1M и отложенный О3 / S27.6** | `src/game/macro_sim.{h,cpp}`, `src/app/main.cpp:9818` (`kMacroPeriodTicks=250`), `save.h` (нет `simTick`) | Макросим — не фокус первого спринта (`NEXT_SESSION.md:179`), но перед релизом календарь обязан перейти на канон S27.14/S27.18 (`2^8` тиков, смена `2^18`, год `2^22`), `simTick` — в сейв, а демография — с $O(N)$ скана на курсор $O(\text{budget})$, чтобы на 1M населения не было хитчей. | CANON S6, S15, S27.6, S27.14, S27.18 | **Линия А / P2** |
| **T14** | **Незамкнутые производители XP (О2/О4б), единая локализация (S27.4), аудит `material_damage_step` и дизайн О6** | `src/game/xp.h`, `src/game/population.cpp`, `src/game/combat.cpp` (`5aa7790a`), `src/game/chronicle.h` | Цена опыта в `verbs.csv` ненулевая только у `kill`; `population.cpp` роллит уровень литералом `1 + r%10` (О4б); урон от материи (`5aa7790a`) ещё не сверен прибором с каноном; русские/английские строки перемешаны в C++ (S27.4); О6 («задание = предикат над `Chronicle` + сделка S14.2») требует отдельного чертежа на одобрение владельца ДО кода! | CANON S21.4–S21.7, S27.4, `verbs-xp.md` О4б/О6 | **Линия А+Б / P2** |

> **Зафиксированное ограничение Этапа Выпуска (§90.1):**  
> Масштабный рефакторинг `src/app/main.cpp` (12 825 строк) на 8 модулей с храповиком **СНЯТ с очереди Этапа Выпуска** по прямому правилу владельца («никаких рефакторов чужого», `master-plans-audit-2026-12-01.md:62`). В `main.cpp` делаются только точечные хирургические правки, непосредственно нужные живым фичам (выход-сейв `save_run_now`, подключение `CabinManifest`, вынос `playerSheltered` в честный предикат S27.9, удаление `playerStatus` при S29).

---

## 2. ЗАМЫКАНИЕ ЛЕСТНИЦЫ S33 (ОТ `up=8, cycle=25, faction=14` К `0/0/0`)

### 2.1. Топология закона и живые метрики на HEAD `2e74f407`

Закон S33 (`CANON.md:4111-4195`) делит весь `src/game` (**115 модулей** в `tools/ladder_rungs.txt` + модули `floors/*`) на строгий ациклический граф:

```mermaid
flowchart BT
    L0["L0 КАРКАС (floor_registry, fast_travel)"]
    L1["L1 МАТЕРИЯ (geom_writer)"]
    L2["L2 ПОЛЯ + ОБЪЯВЛЕНИЕ ЗОН (room, light_bake, light_vis_bake, flicker)"]
    L3["L3 ЯКОРЬ И ФИЗИКА (particles + src/sim)"]
    L4["L4 ПРОПЫ (prop_system, antourage)"]
    L5["L5 НАВЕСЫ (container, charge, door, focus, craft, craft_table, prop_light, interactor)"]
    L6["L6 ЗОНЫ: ЖИЗНЬ (room_supply, zone_nav)"]
    L7["L7 ТЕЛА (41 модуль: разум, ход, бой, нужды, поза)"]
    L8["L8 ФРАКЦИИ (faction_relations, witness, chronicle, rumour)"]
    
    T["T ТАБЛИЦЫ (19 модулей, вкл. light_table) — нейтрально"]
    B["B ШИНА (event_bus, noise, deed) — нейтрально"]
    K["K АНКЕТА (inventory, rpg) — нейтрально"]
    P["P МАКРОПОП (npc_pool, macro_sim, population, loot_roll)"]
    M["M СБОРЩИК (floor_gen, floor_catalog, floor_seam, floor_dress, floor_window, floor_stream, rebake, floors/*)"]
    S["S ОБОЛОЧКА (save, console, keybind, gamepad, mask_churn + src/app)"]

    L0 --> L1 --> L2 --> L3 --> L4 --> L5 --> L6 --> L7 --> L8
    L7 -.->|"канал записи"| P
    L8 -.->|"канал записи"| P
    L8 --> M --> S
```

Живой вывод `cmake -P tools/check_ladder.cmake` на HEAD `2e74f407`:
```text
GIGA_LADDER=PASS files=324 modules=115 wall=0 up=8 cycle=25 faction=14
```

**Что уже срезано после `a68a2492`:**
- ✅ **SCC #2 (5 модулей сборщика `floor_gen`/`floor_window`/`floors/*`) — СНЯТ** (контракт `floor_seam` выведен, `cycle: 30 → 25`).
- ✅ **`up src/game/prop_system.cpp charge` — СНЯТ** коммитом `d46af32e` («всё — материя»: проп больше не знает `charge.h`, `up: 9 → 8`).
- ✅ **Модули навесов L5 `prop_light` и `interactor` + таблица `light_table` (T) добавлены с нулём нарушений!**

---

### 2.2. Построчный план среза ВСЕХ 8 оставшихся `up` (от `up=8` к `up=0`)

Каждая живая строка `tools/ladder_ledger.txt` (строки 22–37) на HEAD `2e74f407`:

| # | Живая строка в `tools/ladder_ledger.txt` | Переход | Что именно тянет включение | Точный хирургический разрез | Эффект на счётчики |
|---|---|---|---|---|---|
| **U1** | `up src/game/container.cpp room_supply` | `L5 → L6` | Вызов `supply_item_at` при добавлении/изъятии предмета из контейнера (`container_take_slot`, `container_put_one`). | **[MODIFY]** Публиковать в нейтральную шину `EventBus` (`B`) уже существующий `EventType::ItemTransferred` (с полями `{layer, macro_index, item_id, delta_count}`) вместо прямого вызова `supply_item_at`. Ступень `L6` (`room_supply_drain_step@src/game/room_supply.h` `[NEW]`) дренирует шину ДО `place_pick`/`serve_step` (и синхронно в тестах), сохраняя бит-в-бит равенство с `rooms_supply_rebuild`. | `up: 8→7`, `container` теряет ребро вверх |
| **U2** | `up src/game/prop_system.cpp room_supply` | `L4 → L6` | Вызов `supply_prop_at` при постановке/отрыве/уничтожении пропа (`PropDetached` уже публикуется в шину!). | **[MODIFY]** Заменить вызовы `supply_prop_at` в `prop_system.cpp` публикацией `EventType::PropDetached` / `PropSupplyChanged` в `EventBus` (`B`), которые дренирует `room_supply_drain_step` (L6). Тем более после `f1ad3f19` (П4б–г) глаголы места уже лежат на навесе `Interactable` (L5), а не на модели пропа (L4)! | `up: 7→6` |
| **U3** | `up src/game/prop_system.cpp body_pose` | `L4 → L7` | В `prop_system.cpp` (L4) лежат чужие функции ступени тел (L7): `spawn_form_segments`, `carry_nearest_body`, `drop_carried`, `destroy_body_segments`, которые включают `body_pose.h`. | **[MODIFY]** Перенести сборку рагдолл-сегментов тела и переноску тел из `prop_system.{h,cpp}` в `src/game/body_pose.{h,cpp}` (или отдельный модуль `src/game/body_ragdoll.{h,cpp}` на ступени `L7`). `prop_system` (L4) остаётся чистой моделью пропа + единой дверью `destroy_prop`. | `up: 6→5`, `prop_system` (L4) **ВЫХОДИТ из цикла** (`cycle: 25→24`) |
| **U4** | `up src/game/room_supply.cpp loot` | `L6 → L7` | `room_supply.cpp` при полном пересчёте запаса сканирует `view<Pickup, Transform>`, а компонент `Pickup` объявлен в `src/game/loot.h` (L7). | **[MODIFY]** Срезается **эпиком S32 (шаг П1)**: лежащая вещь получает навес `ItemDrop` / `Pickup` на ступени **L5** (`src/game/item_drop.h` `[NEW]`, класс `L5` в `tools/ladder_rungs.txt`). `room_supply` (L6) законно включает L5; `loot.h` (L7) включает L5 для `pickup_take`. | `up: 5→4`, `container` (L5) и `room_supply` (L6) **ВЫХОДЯТ из цикла** (`cycle: 24→22`) |
| **U5** | `up src/game/sight_probe.h faction_relations` | `L7 → L8` | Прибор `sight_probe.h` включает `faction_relations.h` ради константы радиуса драки `kFeudRadius`. | **[MODIFY]** При посадке **Ш3** (единая боёвка в `ai`/`combat`) либо вынести механику боя тел (`faction_feud_step`, `kFeudRadius`) из `faction_relations` (L8) на ступень `L7`, либо снести её вместе с заменой на Ш3. `sight_probe.h` перестаёт включать L8. | `up: 4→3` |
| **U6** | `up src/game/perceive.cpp faction_relations` | `L7 → L8` | `perceive.cpp` (L7) вызывает `bodies_hostile` (прямое чтение матрицы `FactionRelations` L8; 6 строк `faction`). | **[MODIFY]** По закону S33 п.5 («число верха в носителе низа» — согласовать форму с владельцем ДО кода Ш3!): ступень **L8** (`faction_relations.cpp`) при каждом изменении матрицы публикует 6-байтную битовую маску враждебности `HostilityMask` `[NEW]` (`uint8_t rowMask[8]` в нейтральном классе `T` / `reg.ctx()` или колонке `NpcPool`). `perceive.cpp` (L7) проверяет `(mask[fA] & (1u << fB)) != 0` за 1 инструкцию без включения L8! | `up: 3→2`, `faction: 14→8`, `faction_relations` (L8) **ВЫХОДИТ из цикла** (`cycle: 22→21`) |
| **U7** | `up src/game/macro_sim.cpp faction_relations` | `P → L8` | `macro_sim.cpp` (P) содержит спящую (`socialFormRatePerYear = 0`) функцию `faction_affinity`, читающую матрицу (8 строк `faction`). | **[MODIFY]** Передавать в `MacroSim::step` плоский POD-срез матрицы аффинности `const MacroFactionMatrix*` (`int8_t cell[8][8]` в `macro_sim.h` или `faction.h` класса `T`), заполняемый оболочкой из `FactionRelations` (L8). `macro_sim.{h,cpp}` больше не включает `faction_relations.h`. | `up: 2→1`, `faction: 8→0` (**ПОЛНЫЙ НОЛЬ `faction=0`!**) |
| **U8** | `up src/game/population.cpp floor_gen` | `P → M` | `population.cpp` (P) включает `floor_gen.h` (M) ради `floor_ground_z` при посеве. | **[MODIFY]** Передавать базовую высоту `groundZ` параметром со стороны сборщика (`floor_stream.cpp` / `floor_gen.cpp`, класс `M`) или брать из `FloorSpec` (`floor_spec.h`, класс `T`). `population.cpp` (P) не включает `M`. | `up: 1→0` (**ПОЛНЫЙ НОЛЬ `up=0`!**) |

---

### 2.3. Полный разбор `faction=14` → `faction=0`

Гейт `tools/check_ladder.cmake` отслеживает 8 токенов состояния фракций ниже `L8/M/S`: `FactionRelations`, `bodies_hostile`, `hostile_pair`, `rel_row`, `nearest_faction_foe`, `faction_affinity`, `add_mutual`, `reset_player_row_col`.

| Файл в ведомости (`tools/ladder_ledger.txt:67-70`) | Строк сейчас | Причина | Лечение (честный закон S33 п.5) |
|---|---:|---|---|
| `src/game/perceive.h` | 2 | Параметр `const FactionRelations*` в `perceive_step`. | Заменить на `const HostilityMask*` (`[NEW]`, класс `T`, записывается L8) + личный слот обидчика `LastAttacker` (`[NEW]`, CANON S27.17 п.4). |
| `src/game/perceive.cpp` | 4 | Вызовы `bodies_hostile` по `FactionRelations`. | Чистая битовая проверка по `HostilityMask` + `LastAttacker`. |
| `src/game/macro_sim.h` | 2 | Сигнатура с `const FactionRelations*`. | Заменить на POD-снимок скаляров `const MacroFactionMatrix*` (класс `P`/`T`). |
| `src/game/macro_sim.cpp` | 6 | Вызовы `faction_affinity` по `FactionRelations`. | Чтение скаляров из `MacroFactionMatrix`. |

---

### 2.4. Разрыв оставшегося цикла `cycle=25` → `cycle=0`

На HEAD `2e74f407` в `tools/ladder_ledger.txt:40-64` ровно **25 модулей** в одном цикле:
- **4 модуля других ступеней** (`prop_system` L4, `container` L5, `room_supply` L6, `faction_relations` L8) — **выходят из цикла автоматически** после срезов **U1–U6** (`cycle: 25 → 21`).
- **21 модуль ступени тел `L7`** (`ai`, `body_pose`, `combat`, `embody`, `encumbrance`, `guide`, `hunt`, `impact`, `look`, `loot`, `mob_behaviour`, `mob_spawn`, `monster_traits`, `needs`, `patrol`, `perceive`, `place`, `samosbor`, `serve`, `settle`, `wander`).

> [!IMPORTANT]
> **Обязательный гейт согласования (`NEXT_SESSION.md:92, 140`, `ladder.md` §3 п.16):**  
> Выделение внутренних подступеней внутри `L7` (`L7a..L7e`) — **вопрос формы, который утверждается с владельцем ДО резки!** Ниже приведён конкретный инженерный проект 8 швов, готовый к утверждению:

**Предлагаемый внутренний ациклический порядок `L7` (кандидат на одобрение владельцу):**
- **`L7a` (Тождество и базовые теги тела):** `body_id` `[NEW]` (`NpcRef` из `embody.h`, `MobRef` из `mob_spawn.h`, `Dead`, `Corpse`, `kWorldActor` из `combat.h`, `LastAttacker` `[NEW]` по S27.17 п.4, `Decider`/`decider_of` из `ai.h`). *(Примечание: компонента `Health` в движке НЕТ — HP живёт в `NpcPool::hp` и `MobRef::hp`, чтение через `entity_health@combat.h:1132`!)*
- **`L7b` (Физиология, эффекты S29, снаряга, поза):** `effects` `[NEW]` (вместе с `apply_damage`/`apply_heal` — разрывает главное кольцо на `combat.h`!), `monster_traits`, `needs`, `equip`, `ranged_pick`, `encumbrance`, `body_pose`, `look`, `aim` `[NEW]`.
- **`L7c` (Ведение, спавн и воплощение):** `guide`, `settle`, `embody`, `mob_spawn`, `mob_behaviour`, `door_crowd`, `elevator`.
- **`L7d` (Восприятие, тактика, экономика):** `sight_probe`, `perceive`, `investigate`, `patrol`, `hunt`, `prey`, `place`, `serve`, `loot`, `barter`, `conversation`, `dice`, `speech`, `economy`.
- **`L7e` (Решатель, бой, мир-актор):** `wander`, `ai`, `combat`, `impact`, `samosbor`, `xp`, `player_command`.

**8 хирургических швов `C1..C8` для обнуления `cycle: 21 → 0`:**
1. **C1 (`body_id.h` `[NEW]`):** вынести `NpcRef`, `MobRef`, `Dead`, `Corpse`, `kWorldActor`, `entity_health`, `Decider`/`decider_of` в чистый лист `L7a` (0 включений других `L7`). Сразу обрывает 15+ обратных рёбер к `combat.h`, `embody.h`, `mob_spawn.h`, `ai.h`.
2. **C2 (`damage_door` в `effects.h` `[NEW]`):** перенести чистую дверь `apply_damage` / `apply_heal` из `combat.cpp` в `effects.{h,cpp}` (`L7b`, в связке с S29!). Тогда `needs`, `impact`, `monster_traits`, `samosbor`, `serve` перестают включать `combat.h`.
3. **C3 (`kImpactFreeSpeed`):** перенести константу из `impact.h` в `body_id.h` (или вывести из `sim/physics.h`), разрывая `impact → embody → guide → impact`.
4. **C4 (`guide` без `ai.h`):** `decider_of` уже перенесён в C1 (`body_id.h`) — `guide.cpp` отвязывается от `ai.h`.
5. **C5 (`monster_traits` без `combat.h`):** после C1+C2 `monster_traits` зависит только от `body_id.h` и `effects.h`.
6. **C6 (`mob_spawn` ↔ `samosbor`):** `samosbor` (`L7e`) зовёт `mob_spawn` (`L7c`) или передаёт фазу/параметры скаляром в `samosbor_fog_tick` — взаимное включение исчезает.
7. **C7 (`place` ↔ `serve`):** проверка занятости идёт напрямую через `Acting@src/game/action.h` (ниже обоих), а общие расчёты спроса от `Needs` живут в `needs.h` (ниже обоих) → одна стрелка `place → serve` (или `serve → place`).
8. **C8 (`combat` без `ai`/`wander`/`patrol`/`place`):** `finalize_deaths` вешает `Dead` и публикует `NpcDied`/`Deed` в `EventBus`; проходы ИИ фильтруют `!any_of<Dead, Corpse>` через `decider_of` и не вызываются из `combat.cpp`.

**Итоговая траектория счётчиков `ctest -R ladder`:**

| Этап | `wall` | `up` | `cycle` | `faction` |
|---|---:|---:|---:|---:|
| **Сейчас (HEAD `2e74f407`)** | **0** | **8** | **25** | **14** |
| После U1–U4 (шина запаса + П1 навес вещи + вынос рагдолла из `prop_system`) | 0 | **4** | **22** | 14 |
| После U5–U6 (Ш3: маска врагов L8→L7 + срез `faction_feud`) | 0 | **2** | **21** | **8** |
| После U7–U8 (макросим + посев) | 0 | **0** | **21** | **0** |
| После C1–C8 (внутренний порядок `L7a..L7e` после одобрения владельца) | **0** | **0** | **0** | **0** |

---
## 3. ЭПИК S32 «ВЕЩЬ И НАВЕС» + «ВСЁ — МАТЕРИЯ» (П1 → П2 → П2б → П2в) И БАРТЕР ЧАСТИЧНЫХ СТОПОК

> **Канон и чертёж:** `CANON.md` S32, `markoaudit/plans/items-as-props.md` (включая §6 П4 и §7 «ВСЁ — МАТЕРИЯ»).  
> **Прогресс на HEAD `2e74f407` — ЧТО УЖЕ ЗАКРЫТО `[DONE]`:**
> - **П0 `[DONE]`** (`2b8abfc7`): живой прибор `[вещь]` (`thing_census@src/game/loot.h`).
> - **П4 шаг 0 `[DONE]`** (`87a08197`): сеялки вынесены в `src/game/floor_dress.{h,cpp}` (`M`).
> - **П4(а) `[DONE]`** (`19d43b24`, `64df6459`): `data/lights.csv` + `light_table.h` (`T`), модуль навеса `prop_light` (`L5`, `attach_prop_light@src/game/prop_light.h`), `DeviceBand::light` без умолчания, прибор `[свет]` (`light_census`), `items.csv` переведён на колонку `light`, `PropRecord.lightId` (файл этажа v10).
> - **П4(б–г) `[DONE]`** (`f1ad3f19`, `2e74f407`): смысл мебели вынесен из `data/props.csv` в `data/interactables.csv` (`kind`, `verbs`, `craft_station`, `pose_node`), модуль `interactor` (`L5`) + `attach_prop_interact@src/game/prop_system.h` + `interactor_census@src/game/interactor.h` + файл этажа **v11**; `rooms_supply_rebuild@src/game/room_supply.cpp:65` пропускает сорванные `DynamicBodyTag` пропы (`2e74f407`).
> - **«ВСЁ — МАТЕРИЯ» `[DONE]`** (`94b579e4`, `2569a77f`, `1580c00d`, `5aa7790a`, `d46af32e`): колонки `explosive_g`/`charge_trigger` удалены из `data/props.csv` и заменены на **наполнение модели материалом (`fill_mat_id`, `fill_atoms`)**; `data/materials.csv` получил `acid=23`, `smoke=24`, `blood=25`, `fire=26`, `fuel=27`, `tnt=28` + колонку энергии `blast_eq_g` + колонки урона `dmg_channel`/`dmg_hps` (`material_damage_step@combat.h:1149`) + `data/transitions.csv`; посажена единая дверь уничтожения пропа **`destroy_prop@src/game/prop_system.h:453`** (`pour_matter` + черепки + взрыв по `fillAtoms * material_blast_eq_g(fillMatId)`). **`Charge` растворён в материалах — никаких `charges.csv` и `attach_charge` НЕ заводим!** `ChargeArmed@src/game/charge.h:45` остался лишь таймером фитиля, зовущим `destroy_prop`.

### 3.1. Архитектурный инвариант оставшихся шагов S32 (П1 → П2 → П2б → П2в)

После закрытия П4 и «Всё — материя» в коде остались **три конкретных костыля вещей**:
1. Лежащий предмет на полу — всё ещё золотой куб (`kPickupHalf`, `kPickupColor`, `spawn_pickup@src/game/loot.cpp` без `RigidBody` и `PropPass`).
2. Брошенная граната создаёт проп `grenade` через `thrownPropId@src/game/ranged_table.h`, а выроненная — золотой куб.
3. Вещь в руке (`Equipped`) не рисуется в гнезде `grasp` сегмента `BodyParts`; фонарик светит из литералов `0.28/0.30/0.10 м` от камеры в `src/app/main.cpp` (только у носителя камеры), а `carry_nearest_body` держит груз «перед собой».

> [!IMPORTANT]
> **Жёсткие решения владельца по S32 (не нарушать!):**
> 1. **У вещи ОДНА правда (S32.2):** вещь либо **запись `ItemSlot`** в контейнере (`Inventory`, S14), либо **тело-проп** (`RigidBody` + `PropOf` + навес `ItemDrop`) в мире — **никогда обе одновременно!**
> 2. **Вещь в руке — показ записи, НЕ отдельная проп-сущность (S32.3, решение 1):** никакого компонента `HandGrasp` с дочерним `Entity heldProp` в руке! В руке лежит **индекс слота `Equipped`**, а `body_pose_step` дописывает сегмент меша вещи прямо в `BodyParts` в гнездо `grasp`. Рендер (`body_instances.cpp`) читает **только `BodyParts`**, `Equipped` он не видит!
> 3. **Свет фонарика — из таблицы `data/lights.csv`**, без литералов эмиссива и без изменения системы света (`GpuLightGrid`/DDA).

---

### 3.2. Пошаговая спецификация П1, П2, П2б, П2в

#### Шаг П1: Лежащая вещь = проп своей строки (`spawn_pickup` без золотого куба, срезает `U4`)

1. **`src/game/item_drop.h` `[NEW]` (ступень `L5` в `tools/ladder_rungs.txt`):**
   - Выносит компонент лежащей вещи с `L7` (`loot.h`) на ступень навесов **`L5`**, что **сразу срезает `U4` (`room_supply → loot`)** и выводит `container` + `room_supply` из цикла!
   ```cpp
   // [NEW] src/game/item_drop.h (ступень L5)
   namespace giga::game {
   struct ItemDrop {
       std::uint16_t itemId    = 0;   // 0: индекс в kItemTable (data/items.csv)
       std::uint16_t count     = 1;   // 2: размер стопки
       std::uint8_t  condition = 255; // 4: износ 0..255
       std::uint8_t  pad_[3]   = {};  // 5
   };
   } // namespace giga::game
   GIGA_ROW_BYTES(giga::game::ItemDrop, 8);
   ```
2. **`data/items.csv` `[MODIFY]`:** добавить колонку `prop` (строковый ID из `data/props.csv` → `PropId ItemDef::propId` в `tools/gen_item_table.py`; пустое значение → базовый проп-свёрток, много предметов на один `PropId` — фича!).
3. **Закон рождения `spawn_pickup@src/game/loot.cpp` `[MODIFY]`:**
   - **Модель, форма, материал, габарит, `fill_mat_id`/`fill_atoms`** → из `prop_def(item_def(id).propId)` через `spawn_prop_from_id` (`L4`, без автоматических навесов смысла).
   - **Масса твердотела (`RigidBody::invMass`)** → перекрывается реальной массой предмета: `1.0f / std::max(0.05f, item_def(id).massG * count * 0.001f)`.
   - **Навесы (`L5`):** вешает `ItemDrop{id, count, cond}`, `attach_prop_interact(..., kInteractPickup)` и (если `item_def(id).lightId != kNoLightId` и предмет включён) `attach_prop_light(...)`.
   - **Убийство золотого куба и `thrownPropId`:** сносятся `kPickupHalf`, `kPickupColor`, `thrown_prop` / `thrownPropId@src/game/ranged_table.h`, и рисование золотого куба в `main.cpp`. Бросок гранаты вызывает **ту же** `spawn_pickup` + вешает `ChargeArmed` (таймер фитиля → `destroy_prop` → взрыв из `fill_mat_id=kMatTnt`!).
4. **Разделение по Двум Линиям (`NEXT_SESSION.md:56-57`):**
   - **Сим-часть П1 (Линия А):** проп-тело + `ItemDrop` + `RigidBody` + `destroy_prop` + сериализация кватерниона `q` лежащей вещи в файле этажа (**v12**, без миграции старых файлов по §89.1 п.8!).
   - **Рисующая часть П1 (после моста `Renderable::meshId` из `И5` Линии Б):** `PropPass` рисует меш `PropDef::meshId` из `assets/models/`, до того — примитив-форму из `props.csv`.

#### Шаг П2: Гнездо руки (`grasp`) — одна точка на всю игру (показ записи сумки, БЕЗ `HandGrasp`!)

1. **`data/prop_forms.csv` `[MODIFY]`:** для сегментов рук с водителем `grasp` задаётся локальный оффсет кисти (`grip_x/y/z`) и индекс гнезда (`socket`: 0/1, без зашитых имён «левая/правая» в коде — S28.7!).
2. **`body_pose_step@src/game/body_pose.cpp` `[MODIFY]`:**
   - `kMaxBodyParts` в `src/ecs/components.h` поднимается с `8` до `32` (подготовка к S28.7).
   - После расчёта кинематических сегментов `BodyParts` проход читает `Equipped` + `Inventory` тела (любого — жителя или носителя камеры!) и для занятого гнезда дописывает **визуальную часть-сегмент** прямо в `BodyParts` с `meshId` (или формой из `props.csv` по `item_def(id).propId`), цветом и позой в мировой точке гнезда `grasp`!
   - **Никаких дочерних ECS-сущностей в руках!** Вещь остаётся строго записью `ItemSlot` в `Inventory` (инвариант S32.2 и `[вещь]` `thing_census` соблюдён 1:1!).
3. **Единая функция `body_socket_world(const BodyParts&, uint8_t socket)` `[NEW]` в `src/game/body_pose.h`:**
   - **Фонарик (S5):** `collect_scene_lights` читает `hand_lit` у **любого** живого тела и ставит конусный свет (`data/lights.csv` `kLightFlashlight`, без литералов эмиссива!) в `body_socket_world` по направлению взгляда/прицела (`Aim`/`Look`). Литералы `0.28/0.30/0.10 м` от камеры в `main.cpp` **сносятся полностью**.
   - **Переноска тела/пропа (`CarriedBy`):** после выноса `carry_nearest_body` из `prop_system` (U3) привязывает переносимое тело к `body_socket_world`.

#### Шаг П2б: Носитель камеры рисуется теми же руками (S28.6)

- В `collect_body_instances@src/render/body_instances.cpp` `[MODIFY]` снимается глобальный пропуск `if (reg.all_of<CameraTag>(e)) continue;` и заменяется пропуском **ТОЛЬКО сегментов `Driver::Sense` (головы)**.
- **Запрет S28.6 (из аудита):** предплечье и кисть ориентируются **по `Aim::dir` / `Look` тела** (общий компонент для всех тел!), а НЕ по `CameraTag::pitch`!

#### Шаг П2в: Смерть роняет вещь из гнезда на пол (S28.4)

- В `finalize_deaths@src/game/combat.cpp` `[MODIFY]`: перед переносом `Inventory` в `Container` трупа проверяем оба гнезда `Equipped` — для непустого слота изымаем предмет из `Inventory` и вызываем `spawn_pickup` в `body_socket_world` со скоростью кисти (`vel + cross(w, r)`).
- **Попутный фикс Л3 (`shooter.md`):** остаток патронов в заряженном магазине `GunHand::magCount` при смерти сохраняется (кладётся в сумку/ствол, не сгорает в ноль!).

---

### 3.3. Реформа бартера: частичные стопки (`BarterOffer` 128 Б POD, `NEXT_SESSION.md:406-410`)

> **Примечание по процессу:** владелец попросил показать чертёж формы («маска клеток → клетка + число») ДО кода (`NEXT_SESSION.md:409`). Ниже — готовый POD-контракт на утверждение.

**Проблема сегодня (`src/game/barter.h:78-94`):** оффер — две 64-битные маски `ownMarks`/`theirMarks`, двигающие стопку целиком.

```cpp
// [MODIFY] src/game/barter.h (ступень L7d)
namespace giga::game {

// Количество единиц, предложенных к обмену из каждого из 64 слотов Inventory.
// 0 = слот не участвует; >0 = ровно min(qty[i], inv.slots[i].count) штук.
struct BarterOffer {
    std::uint16_t qty[kInvSlots] = {};  // 64 * 2 Б = 128 Б

    void clear() { for (auto& q : qty) q = 0; }
    bool any() const {
        for (auto q : qty) if (q > 0) return true;
        return false;
    }
    static BarterOffer from_mask(const Inventory& inv, std::uint64_t mask) {
        BarterOffer o;
        for (int i = 0; i < kInvSlots; ++i)
            if ((mask & (std::uint64_t{1} << i)) && inv.slots[i].count > 0)
                o.qty[i] = inv.slots[i].count;
        return o;
    }
};
GIGA_ROW_BYTES(giga::game::BarterOffer, 128);

// S14.2: сторона сделки = набор контейнеров (рюкзак + до 3 ящиков владельца комнаты).
inline constexpr std::size_t kMaxDealContainers = 4;
struct DealSide {
    Inventory*      bags[kMaxDealContainers]   = {};
    BarterOffer*    offers[kMaxDealContainers] = {};
    const Equipped* equipped = nullptr;
    std::uint8_t    count = 0;
};
} // namespace giga::game
```

**Атомарный протокол `barter_preview` / `barter_commit` (`src/game/barter.cpp` `[MODIFY]`):**
1. **Защита от продажи надетого:** если слот в `Equipped` и `offer.qty[i] >= slot.count` → `equippedBlocked = true`; продажа части стопки при остатке `>= 1` разрешена.
2. **Учёт износа (`slot.condition`) и рубля:** рубль (`kItemRuble`) идёт 1:1; незамаркированные рубли (`slot.count - min(offer.qty[i], slot.count)`) доступны для сдачи.
3. **Атомарность на копиях:** списание `q` с сохранением `condition` → `inventory_give` в получателя (при переполнении 64/64 полный откат, `ok = false`) → перевод сдачи → публикация `ItemTransferred` в `EventBus` (для `room_supply` L6) и `Deed(actor, kVerbTrade, ...)` (только при ненулевом товарном обороте, защита от фарма XP!).
4. **UX в `src/render/inventory_ui.h` `[MODIFY]`:** ЛКМ = `+1` (toggle `0↔1` для одиночного), ПКМ = `-1`, Shift+ЛКМ = вся стопка, Ctrl+ЛКМ = половина, колесо мыши = `±1` / `±10`. Без вложенных модалок!

---

## 4. ЭПИК S29 «ДЕЙСТВИЕ → ЭФФЕКТ», ШУТЕР (Ш2б, Ш5, Ш1+Ш3, Ш6) И ФРАКЦИЯ ИГРОКА (S19)

> **Канон и чертежи:** `CANON.md` S19, S22, S25.11, S27.17 п.4, S29, S30; `markoaudit/plans/effects.md`, `markoaudit/plans/shooter.md`.

### 4.1. Эпик S29: Единая система «Действие → Эффект» (выверено по реальным словарям HEAD `2e74f407`)

#### А. Связка с уже сделанным `material_damage_step` (`5aa7790a`) и список сноса

На HEAD `2e74f407` в дереве **уже работают** 6 каналов урона (`DamageChannel@src/game/damage_channel.h`: **`Kinetic=0, Buckshot=1, Energy=2, Fire=3, Psi=4, Chemistry=5`**) и мгновенный контактный урон от опасной материи (`material_damage_step@src/game/combat.h:1149`, читает `dmg_channel`/`dmg_hps` из `data/materials.csv`: `toxic_gas → Chemistry 8`, `acid → Chemistry 20`, `fire → Fire 24`).

Эпик S29 закрывает **то, чего нет на `2e74f407`**: единый носитель длительных/потоковых/множительных состояний `ActorEffects` на **ЛЮБОМ теле** (`NpcRef`, `MobRef`, носитель камеры — снос особого пути игрока `playerStatus`!).

**Что СНОСИТСЯ целиком при посадке S29:**
- `src/game/status.{h,cpp}`, `src/game/status_table.cpp`, `data/status.csv`, `tools/gen_status_table.py` (6 существующих строк переносятся в `data/effects.csv` 1:1 по балансу).
- `StatusSet playerStatus` в `src/app/main.cpp`.
- `Slowed@src/game/combat.h:327` и `slow_step` / `slow_scale` (множитель скорости из `ActorEffects` идёт прямо в `body_pace@encumbrance.h` → `Climb::pace` КАЖДОГО тела!).
- `use_best_heal` / `use_heal_item@src/game/loot.h` (лечение переходит на `serve_start` + `actions.csv` → `apply_effect`).
- Хардкодные ветки аур мобов и регена в воде в `src/app/main.cpp` (`0.13` литерал).

#### Б. Таблица `data/effects.csv` `[NEW]` (28 строк, строго по реальным `DamageChannel`, `Needs` и `data/verbs.csv`!)

- **`stat` (адреса реальных величин актора):** `hp` (`NpcPool::hp`/`MobRef::hp`), `psi` (`RpgStats::psi`), **`food`, `water`, `sleep`, `pee`, `poo`** (точные поля `Needs@src/game/npc_pool.h:180`, шкала `0..100`!), `move_mult`, `aim_mult`, `melee_mult`, `heal_mult`, `climb_mult`, `shelter_flag`, `root_flag`, `no_sprint_flag`, `bleed_stack`.
- **`channel` (строго 6 реальных каналов `DamageChannel` + `none`):** `Kinetic`, `Buckshot`, `Energy`, `Fire`, `Psi`, `Chemistry`, `none`.
- **`capability_verb` (строго реальные slug из `data/verbs.csv`):** `sleep`, `eat`, `drink`, `toilet`, `work`, `heal`, `trade`, `store`, `social`, `shelter`, `patrol`, `wander`, `nest`, `hunt`, `haul`, `profit`, `strike`, `kill`, `rob`, `craft`.

```csv
id,name_ru,stat,op,val,alt_val,dur_ms,alt_dur_ms,channel,gate_item,stack_mode,max_stacks,capability_verb
zhelemish_slow,Кожа желемиша (вязкость),move_mult,mult,820,820,180000,150000,none,,refresh,1,
zhelemish_weak,Кожа желемиша (слабость),melee_mult,mult,700,700,180000,150000,none,,refresh,1,
zhelemish_dry,Кожа желемиша (сухость),water,flow,-45,-45,180000,150000,none,,refresh,1,
paupsina_root,Паутина (скованность),root_flag,flag,1,1,650,650,none,,refresh,1,
paupsina_web,Паутина паупсины,move_mult,mult,540,220,4200,4200,none,,strongest,1,
spore_haze,Споровая мгла,aim_mult,mult,1650,1180,4800,2200,Chemistry,ip4_gasmask,refresh,1,
govnyak_boost,Подъём говняка,melee_mult,mult,1150,1150,70000,70000,none,,stack,3,
govnyak_cough,Кашель говняка,aim_mult,mult,1350,1350,210000,210000,Chemistry,ip4_gasmask,stack,3,
govnyak_debt,Ломка говняка,move_mult,mult,780,780,480000,480000,none,,stack,3,
bleed_light,Кровотечение (лёгкое),hp,flow,-800,-800,20000,20000,Kinetic,,stack,3,
bleed_heavy,Кровотечение (артериальное),hp,flow,-2500,-2500,30000,30000,Kinetic,,refresh,1,
fracture_leg,Перелом ноги,move_mult,mult,450,450,180000,180000,Kinetic,,refresh,1,
fracture_nosprint,Перелом (запрет бега),no_sprint_flag,flag,1,1,180000,180000,none,,refresh,1,
concussion,Контузия,aim_mult,mult,2200,1600,12000,12000,Kinetic,,refresh,1,
shock_pain,Болевой шок,move_mult,mult,650,650,6000,6000,none,,refresh,1,
rad_sickness,Лучевая болезнь,hp,flow,-600,-150,120000,60000,Psi,ozk_suit,stack,5,
chem_burn,Химожог,hp,flow,-1800,-350,10000,6000,Chemistry,ip4_gasmask,refresh,1,
samosbor_spores,Споры Самосбора,psi,flow,-4000,-1000,3000,3000,Psi,ip4_gasmask,refresh,1,
fire_burn,Ожог,hp,flow,-1800,-900,8000,8000,Fire,,stack,2,
wet_soaked,Промок,move_mult,mult,900,900,45000,45000,none,,refresh,1,
drowning,Утопление,hp,flow,-8000,-8000,1500,1500,Chemistry,,refresh,1,
psi_unease,Тревога (низкий PSI),aim_mult,mult,1200,1200,4000,4000,Psi,,refresh,1,
psi_panic,Пси-паника,aim_mult,mult,1750,1750,4000,4000,Psi,,refresh,1,
psi_shock,Пси-ступор,move_mult,mult,500,500,3000,3000,Psi,,refresh,1,
bandage_patch,Перевязка,bleed_stack,instant,-3,-3,0,0,none,,refresh,1,heal
medkit_flow,Аптечка (лечение),hp,flow,5000,5000,6000,6000,none,,refresh,1,heal
hermetic_shelter,В гермоукрытии,shelter_flag,flag,1,1,1000,1000,none,,refresh,1,shelter
mob_water_regen,Водная регенерация,hp,flow,1300,1300,1000,1000,none,,refresh,1,
```

> **Примечание о `bleed_*` и «одной системе протечек» (`data/materials.csv:27`):** на тике активного `bleed_heavy` тело периодически проливает 1 атом `kMatBlood` (id 25) или ставит пятно `StainField` через `pour_matter` — реальный кровавый след в коридоре, по которому хищники и игрок выслеживают подранка!

#### В. POD-структуры `ActorEffects` (`[NEW] src/game/effects.h`, ступень `L7b`)

```cpp
// [NEW] src/game/effects.h (ступень L7b)
#pragma once
#include <cstdint>
#include "core/row_law.h"
#include "game/effect_table.h" // [NEW] EffectId, EffectDef, ActorStat, EffectOp (T)

namespace giga::game {

enum class EffectSourceKind : std::uint8_t { World = 0, Actor, Item, Interactable, Zone };

// Срок — строго сравнением `tick - startTick < durTicks` (CANON S22.7/S29.2, 0 декрементов).
struct EffectSlot {
    std::uint64_t startTick      = 0;  //  0: сим-тик начала/refresh
    std::uint32_t durTicks       = 0;  //  8: длина окна в тиках; 0 = пуст
    std::uint32_t deliveredTicks = 0;  // 12: курсор доставленных тиков потока
    std::int32_t  fracAccumE3    = 0;  // 16: целочисленный остаток ×1000 (бит-точно!)
    EffectId      effectId       = 0;  // 20: индекс в kEffectTable (u16)
    std::uint8_t  stacks         = 0;  // 22: 1..max_stacks; 0 = неактивен
    std::uint8_t  flags          = 0;  // 23: бит 0 = useAlt, биты 1..3 = EffectSourceKind
};

inline constexpr std::size_t kMaxActorEffects = 16; // GIGA_PO2; крепится лениво!

struct ActorEffects {
    EffectSlot    slots[kMaxActorEffects] = {};
    std::uint16_t activeMask  = 0;    // O(1) обход через std::countr_zero
    std::uint16_t moveMultE3  = 1000; // кэш: пересчёт только на apply/expire
    std::uint16_t aimMultE3   = 1000;
    std::uint16_t meleeMultE3 = 1000;
    std::uint16_t healMultE3  = 1000;
    std::uint16_t climbMultE3 = 1000;
    std::uint8_t  stateFlags  = 0;    // бит 0 = rooted, бит 1 = sheltered, бит 2 = noSprint
    std::uint8_t  pad_        = 0;
};

struct EffectSlotSnap {
    std::uint32_t durTicks    = 0;
    std::uint32_t remainTicks = 0;
    EffectId      effectId    = 0;
    std::uint8_t  stacks      = 0;
    std::uint8_t  flags       = 0;
};

std::uint16_t actor_capability_e3(const Registry& reg, Entity e, VerbId verb);

} // namespace giga::game
GIGA_ROW_BYTES(giga::game::EffectSlot, 24);
GIGA_ROW_BYTES(giga::game::ActorEffects, 400);
GIGA_ROW_BYTES(giga::game::EffectSlotSnap, 12);
```

- **Интеграция с `body_pace@src/game/encumbrance.h`:** `body_pace` умножает темп тела на `effects_move_mult_e3(reg, e) / 1000.0f` (и обнуляет при `stateFlags & kEffRoot`, либо запрещает `Run` при `stateFlags & kEffNoSprint`). Работает одинаково для игрока, жителя и моба!
- **Сейв (`kSaveVersion`: `31u → 32u`):** сериализуем только активные слоты `EffectSlotSnap` (и `simTick`!) — **никаких миграций старых v31 сейвов** («каждая версия игры — новые сейвы», §89.1 п.8, `SaveError::BadVersion`).

---

### 4.2. Шутер-система: Ш2б → Ш5 → Ш1+Ш3 → Ш6 (`markoaudit/plans/shooter.md` §5б)

Точный порядок реализации Линии Б:

1. **Ш2б — Заявка прицела `Aim` (`[NEW] src/game/aim.h`, L7a) + единый глаз тела:**
   ```cpp
   // [NEW] src/game/aim.h (ступень L7a)
   struct Aim {
       vec3         dir{1.0f, 0.0f, 0.0f}; // 0: нормализованный вектор прицела 3D
       float        spreadRad = 0.02f;     // 12: разброс (зависит от оружия, опыта и ActorEffects::aimMultE3)
       std::uint8_t rank      = 0;         // 16: SteerRank заявителя (выше побеждает, живёт 1 тик!)
       std::uint8_t firing    = 0;         // 17: запрос спуска (заменяет/кормит HandTrigger)
       std::uint8_t reloading = 0;         // 18: запрос перезарядки
       std::uint8_t pad_      = 0;         // 19
   };
   GIGA_ROW_BYTES(giga::game::Aim, 20);
   ```
   - `body_eye_pos(const Transform&, const AABB&, GravityRegime)` выводит точку глаз **изотропно вдоль `-regime_down(g)`** — и для носителя камеры, и для любого жителя (убивает расхождение `eyeOffset` vs `kEyeLiftM`!).
   - Пересмотр рангов `SteerRank@src/game/guide.h`: боевое позиционирование (`Combat`) выше `Place`/`Wander`, но ниже `Flee` при критическом HP/пустом магазине!

2. **Ш5 — Тела у кромки Блейма (`src/game/floors/blame/blame_module.cpp`):**
   - Объявление безопасных зон карнизов/мостиков и опорных `RoomTargetAnchor`, чтобы стреляющие бойцы на Блейме не сваливались в пропасть при стрейфе и укрытии. Гейт: `[voploshenie]` на Блейме — `0` тел в воздухе, `overlapCells == 0`.

3. **Ш1 + Ш3 — Жители реально стреляют и наживают опыт (О1–О5 оживают!):**
   - Новый модуль **`src/game/ai_combat.{h,cpp}` `[NEW]`** (ступень `L7e`):
     - Читает `PerceivedFoe` из `perceive.h` (враг определяется по `HostilityMask` L8→L7 ИЛИ по личному слоту **`LastAttacker`** `[NEW]`, CANON S27.17 п.4 — 1 слот на теле «кто меня ударил», пишется `apply_damage`, гаснет со сменой этажа, свидетели НЕ заражаются!).
     - Проверяет видимость через **`sub_march@src/world/los.h`** (только для активных бойцов в окне обзора, стаггер 4–8 тиков — не на каждый тик для всей толпы!).
     - **Проверка дружественного огня:** если союзник в конусе перед стволом (`dot(toAlly, aimDir) > 0.96 && distAlly < distFoe`) → не стрелять, заявить боковой стрейф в `guide`!
     - Если цель на линии огня и есть ствол с патронами → пишет `Aim{dir, firing=1}` → существующая `ranged_step@src/game/combat.cpp` делает честный выстрел (те же пули, гильзы, трассеры, шум `NoiseField`, отдача, расход патронов из `Inventory`!).
     - При пустом магазине → ищет патроны в `Inventory` (перезарядка), если патроны кончились совсем → переход на ближний бой (Ш6) или бегство (`Flee`).
     - **Живой пруф Ш3:** на прогоне `--shot` на Хрущах и Блейме счётчики `[rpg] нажили опыт K > 0` у жителей (до Ш3 было `0`!).

4. **Ш6 — Ближний удар и бросок для ЛЮБОГО тела (`melee_step` / `throw_step`):**
   - `player_melee_step@src/game/combat.cpp` и `player_throw_step` переименовываются/обобщаются в `melee_step` и `throw_step` без фильтра `CameraTag`.
   - Попадание ближнего удара судит **и `NpcRef`, и `MobRef`**, а при промахе по телам проверяет стену через `sub_march` + `carve_roll` (кулак больше НЕ проходит сквозь жителя!).
   - При попадании по живому телу публикует деяние **`kVerbStrike`** через `deed_publish@src/game/deed.h` (`B`) — свидетель S19 и `LastAttacker` (S27.17 п.4) срабатывают мгновенно!

---

### 4.3. Фракция игрока (CANON S19 — вопрос формы владельцу ДО Ш3!)

> **Точная проверка базовой матрицы `kBaseFactionMatrix@src/game/faction_relations.cpp`:**  
> `Citizens=0, Liquidators=1, Cultists=2, Scientists=3, Wild=4`, строка игрока `P=5`. **Диагональ ВСЕХ фракций равна `+100` (включая `Wild ↔ Wild = +100`, а НЕ `-50`!)** — это выправлено после аудита!

**Корень проблемы на HEAD `2e74f407`:** `rel_row@src/game/faction_relations.cpp:88` проверяет бит `pool.is_player(id)` → в строке игрока может быть **строго 1 запись** (нельзя нанять напарника в свою фракцию), а `body_row` в `prey.h` не совпадает с `rel_row`.

**Предлагаемое решение (на утверждение владельцу ДО кода Ш3, `NEXT_SESSION.md:77-79`):**
1. Добавить **`Faction::Player = 5`** прямо в `enum class Faction@src/game/faction.h` (`kFactionCount = 6`, `kRelFactionCount = 6` — убирается `+ 1`!).
2. `rel_row` и `body_row` сливаются в одно число `static_cast<uint8_t>(pool.faction(id))`; `kMobVsFaction[6]` становится полностью достижимым.
3. При каждом изменении матрицы ступень `L8` (`faction_relations.cpp`) обновляет 8-байтный POD **`HostilityMask`** `[NEW]` (`uint8_t rowMask[8]`, класс `T`, хранится в `reg.ctx()`), чем **одновременно срезает `U6` (`perceive → faction_relations`) и 6 строк `faction`**!
4. **Найм и предательство (чисто через существующие системы, 0 хаков матрицы!):**
   - На старте новой игры запись игрока получает `Faction::Player` (в начале он один).
   - Через `conversation.h` + честную сделку `BarterOffer` (или после того, как игрок спас жителя лечением `kVerbHeal` при свидетельстве) житель может перейти в `Faction::Player` (`pool.set_faction(allyId, Faction::Player)`).
   - Никаких прямых наград «фракция +8» мимо свидетеля — матрица гнётся **ТОЛЬКО через `witness_step` (S19)**!
   - Если игрок ударил своего напарника → `LastAttacker` (S27.17 п.4) + разрыв союза возвращают напарника в его исходную фракцию, и тот открывает огонь!

---
## 5. ЖИВОЙ ИИ, ЭМЕРДЖЕНТНЫЙ СОЦИУМ (S13 / S19 / S21 / S30) И ХОЛОДНЫЙ МИЛЛИОН (S6)

### 5.1. Схлопывание «двух мозгов»: Единый решатель S13bis на всех 20 глаголах `data/verbs.csv`

На HEAD `2e74f407` в ИИ живут **две параллельные системы оценки**:
1. **Единая сумма S13.2 (`place_pick@src/game/place.cpp`, `data/verbs.csv`)** — скалярный функционал $\sum_v d_v \cdot \text{offer}_v(r) - \text{cost}(r)$ по 20 глаголам `VerbId` (`kVerbCount = 20`).
2. **13 рукописных полиномов (`score_intents@src/game/ai.cpp`, `kIntentCount = 13`)** — исторический порт `npc_utility.ts`, в котором только `IntentFlee` реально владеет движением в `ai.cpp`, а 9 полей `Perception@src/game/ai.h:841` остаются заглушками.

**Закон S13bis:** решатель ровно **один** — единый вектор спроса `demand[kVerbCount]` по реальной таблице **`data/verbs.csv` (`src/game/verb_table.h`, ровно 20 глаголов 0..19)** + тактические оверрайды боя/бегства (`ai_combat` / `Flee`) на верхних рангах `SteerRank@src/game/guide.h`.

#### 5.1.1. Точная математика спроса для ВСЕХ 20 реальных глаголов (`src/game/verb_table.h`)

Вся функция `compute_agent_demand` `[NEW]` (`src/game/agent_demand.h`, ступень `L7b`, 0 аллокаций) заполняет `int16_t demand[kVerbCount]` (`0..1000`) строго из реальных полей `Needs@src/game/npc_pool.h:180` (`food`, `water`, `sleep` — убывают `100 → 0`; `pee`, `poo` — растут `0 → 100`), `entity_health`, `ActorEffects`, `SamosborPhase`, `RpgStats` и модулей профессий:

| Id | Реальный глагол (`verb_table.h`) | Формула спроса $d_v \in [0, 1000]$ | Эмерджентный драйвер |
|---:|---|---|---|
| 0 | `kVerbSleep` (`sleep`) | $\text{clamp}(950 \cdot (1 - \text{sleep}/100)^{1.6} \cdot \text{nightBonus}, 0, 1000)$ | `nightBonus = 1.35` в тёмную фазу щитка (`watch_light_phase@core/watch.h`), `0.75` в светлую. |
| 1 | `kVerbEat` (`eat`) | $\text{clamp}(1000 \cdot (1 - \text{food}/100)^{1.8} \cdot (1 + 0.3[\text{noBagFood}]), 0, 1000)$ | При `food > 75` спрос < 85 (житель работает), при `food < 25` взлетает > 600. |
| 2 | `kVerbDrink` (`drink`) | $\text{clamp}(1100 \cdot (1 - \text{water}/100)^{2.0}, 0, 1000)$ | Круче еды (`kWaterDrainPerSec = 0.12 > 0.08`): **бег S30 расходует `Needs::water`** — сбежавший из боя житель идёт пить! |
| 3 | `kVerbToilet` (`toilet`) | $\text{clamp}(1000 \cdot (\max(\text{pee}, \text{poo})/100)^{2.5}, 0, 1000)$ | До 75% почти ноль; выше 85% пробивает 650 — житель бросает дело и ищет `toilet_pan`, иначе проливает `kMatUrine` на месте (цена S19: `rel=-5, rep=-8`!). |
| 4 | `kVerbWork` (`work`) | $\text{clamp}((220 + 280 \cdot \text{workTrait}) \cdot \text{dayBonus}, 0, 650)$ | В светлую фазу `watch_light_phase` рабочие/учёные тянутся к терминалам/станкам. |
| 5 | `kVerbHeal` (`heal`) | $\text{clamp}(1000 \cdot (1 - \text{hp}/\text{maxHp}) + 250[\text{bleed}] + 200[\text{fracture}] + 150[\text{chem/rad}], 0, 1000)$ | Питается от S29 `ActorEffects`: при `bleed_heavy` житель ищет бинт/медика ДО смерти! |
| 6 | `kVerbTrade` (`trade`) | $\text{clamp}(300 \cdot \text{surplus01} + 250[\text{unmetNeedWithRubles}] + 300[\text{Trader}], 0, 800)$ | Оживляет бартер с торговцами и оборот предметов. |
| 7 | `kVerbStore` (`store`) | $\text{clamp}(500 \cdot \text{encumbrance01}^2 \cdot [\text{hasHomeContainer}], 0, 700)$ | Перегруженный житель сносит лишний лут в ящик своей фракции/комнаты (`Container`). |
| 8 | `kVerbSocial` (`social`) | $\text{clamp}(300 \cdot (1 - \text{panic01}) \cdot \text{eveningBonus}, 0, 550)$ | Подпитывает обмен слухами (`rumour.h`) и знакомства в живых комнатах. |
| 9 | `kVerbShelter` (`shelter`) | $\text{samosborPhase} \in \{\text{Warning}, \text{Active}\} \text{ ? } 1000 : \text{clamp}(600 \cdot \text{panic01}, 0, 700)$ | `patience = 0` (`verb_table.h:57`): при сирене Самосбора вся толпа срывается в `Run` к ближайшей `kRoomTagHermetic`! |
| 10 | `kVerbPatrol` (`patrol`) | $\text{clamp}((280 + 420[\text{Liquidator/Guard}]) \cdot (1 + 0.4 \cdot \text{danger01}), 0, 850)$ | Охрана/ликвидаторы обходят владения своей фракции и стягиваются к `NoiseField`. |
| 11 | `kVerbWander` (`wander`) | `60` (`demand_floor_e3 = 60` из `verbs.csv:13`) | Базовый пол: никогда не срочно и никогда не ноль. |
| 12 | `kVerbNest` (`nest`) | $\text{clamp}(700[\text{MobRef}] \cdot (1 - \text{alert01}) \cdot (1 - \text{roomDark01}), 0, 850)$ | Мобы вне охоты тянутся к тёмным комнатам и зонам `kRoomTagNest` (усиливается при выбитых щитках `PowerGridState`!). |
| 13 | `kVerbHunt` (`hunt`) | $\text{clamp}((250 + 500[\text{MobRef}]) \cdot \text{hp01}, 0, 900)$ | Хищный поиск добычи в комнатах с высокой активностью (`НАРОД`). |
| 14 | `kVerbHaul` (`haul`) | $\text{clamp}(550[\text{carryingLoot/Corpse}], 0, 750)$ | Донести добычу важнее прогулки, но уступает угрозе. |
| 15 | `kVerbProfit` (`profit`) | $\text{clamp}((180 + 420[\text{Looter/Wild}]) \cdot (1 - \text{encumbrance01}) \cdot (1 + 0.5[\text{nearbyCorpse}]), 0, 820)$ | Мародёры/дикие идут к ценным контейнерам и свежим трупам (замена выдуманного `loot`!). |
| 16 | `kVerbStrike` (`strike`) | Деяние S19 (не спрос комнаты) | Публикуется `melee_step` (Ш6); `rel=-2, rep=-5`, `hear_m=10`. |
| 17 | `kVerbKill` (`kill`) | Деяние S19 (не спрос комнаты) | Публикуется `finalize_deaths`; `rel=-10, rep=-30, xp=10` (у мобов `MobDef::killXp`). |
| 18 | `kVerbRob` (`rob`) | Деяние S19 (не спрос комнаты) | Публикуется при краже из чужого контейнера (S14.2/S14.3); `rel=-5, rep=-12`. |
| 19 | `kVerbCraft` (`craft`) | $\text{clamp}(400[\text{hasCraftMaterials}] \cdot (1 + 0.3[\text{Worker/Medic}]), 0, 700)$ | Жители реально подходят к верстакам (`craft_station` из `interactables.csv`) и собирают расходники! |

*(Новые глаголы в `data/verbs.csv` добавляются ТОЛЬКО в конец файла и только при появлении реального потребителя в том же коммите — например, `live`/`travel` для О3 при эпике макросима!)*

**Порядок снятия `score_intents` (аддитивно, с замером):**
1. Запитать `place_pick` от `compute_agent_demand` по всем 20 глаголам + подключить `serve_step` к лечению (`kVerbHeal`), торговле (`kVerbTrade`), крафту (`kVerbCraft`), сбросу лута (`kVerbStore`/`kVerbProfit`) и закрытию гермодвери (`kVerbShelter`).
2. Прогнать живой `--shot` (минимум 60 с на Хрущах): проверить по `[ai]` и `[темп]`, что толпа переходит между 6+ разными глаголами, в норме >85% времени идёт шагом (`1.35 м/с`), а на `SamosborPhase::Warning` >70% срывается на бег (`6.0 м/с`) к гермокомнатам.
3. После подтверждения замером — вырезать мёртвые 13 полиномов `score_intents` (отрицательный дифф!).

---

### 5.2. Профессии как AI-модули (S27.8 / S27.17 п.1), опыт О1–О5 и запрет на «Квесты 2.0» (О6)

1. **Профессия — ИСТОЧНИК спроса/предложения, НЕ второй решатель (CANON S27.17 п.1):**
   - Таблица модулей ролей/профессий по ординалу под `static_assert`, жёсткая стена сигнатурой («своя строка + мир только на чтение → дельты в `demand[kVerbCount]` и действия у цели»).
   - **6 базовых профилей ролей:**
     - **Медик:** `+kVerbHeal` (для раненых союзников рядом — `apply_effect` с `beneficiary != actor` → `kVerbHeal` в шину → свидетель S19 поднимает отношение!), `+kVerbCraft` (бинты), торговля медициной.
     - **Ликвидатор / Охрана:** `+kVerbPatrol`, реакция на `NoiseField` (выстрелы/тревога) и `kVerbRob`/`kVerbKill`.
     - **Торговец:** `+kVerbTrade`, удержание своей комнаты-лавки (покупает/продаёт через `BarterOffer`, использует `vendor_kind_for@src/game/vendor.h:57`!).
     - **Мародёр / Дикий:** `+kVerbProfit`, сниженный штраф к отрицательной `RoomRecord::rep`, обыск свежих трупов после боя.
     - **Культист:** `+kVerbSocial` у святилищ, пониженный приоритет `kVerbShelter` (может оставлять гермодверь открытой!).
     - **Техник / Рабочий:** `+kVerbWork`, `+kVerbCraft`, ремонт выбитого щитка `PowerGridState::repair_shield` `[NEW]` спустя 120 с при наличии инструмента.
2. **Ранг `[rank]` и Опыт (`verbs-xp.md`):**
   - **`[rank]` (`rank_census@src/game/xp.h`) — строго перепись (`xp_total + стоимость сумки`), ЭФФЕКТОВ НА ГЕЙМПЛЕЙ НЕТ** (`NEXT_SESSION.md:348`).
   - **О4б (`data/loadouts.csv` / `population.cpp`):** заменить литерал уровня рождения `1 + r % 10` в `population.cpp` данными по модулю/фракции/возрасту (как ветеран на глубоком этаже рождается крепче и с опытом).
   - **Производители XP (О2):** задать ненулевые `xp` в `data/verbs.csv` для `heal`, `trade`, `craft`, `strike`, `rob` (после Ш3/Ш6 и частичного бартера, с анти-фарм защитой: не начислять XP на пустой перегон рублей и перекладывание своего лута!).
3. **Задания О6 — СТРОГО по CANON S21.4–S21.7 (БЕЗ «Квестов 2.0»!):**
   - **Запрещено:** `QuestContract` со стадиями/статусом в записке, самосвидетельство, предикаты с произвольным фильтром этажа/цели, прямые награды «фракция +8» мимо `witness_step`!
   - **Каноническая форма О6 (требует отдельного чертежа на одобрение владельца ДО первого коммита кода!):** `Chronicle` держит **ровно 3 запроса S21.4** (`рядом`, `недавно`, `рядом этого рода`), наполняется **ТОЛЬКО через `witness_step` (S21.5 — всеведущей летописи нет!)**, а задание О6 — **чистый бессостояний предикат над этими 3 запросами в момент разговора + оплата честной сделкой S14.2** (предметами/рублями из реального инвентаря заказчика).

---

### 5.3. Замыкание 6 слагаемых комнаты (S12.4), `RoomRecord::rep`, слухи и `ActorKey` шума

1. **Расширение `RoomRecord@src/game/room.h:111` (8 Б → 16 Б `[MODIFY]`, плотный POD, ступень `L2`):**
   ```cpp
   // [MODIFY] src/game/room.h (ступень L2 — закрывает СРЕДА / ФОРМА / НАРОД по CANON S12.4)
   struct RoomRecord {
       std::int16_t  rep         = 0;   //  0: репутация комнаты (witness_step: +лечили / -убивали)
       std::uint16_t owner       = 0;   //  2: текущий владелец (0=ничья, 1..6=фракция)
       std::uint16_t supplyIdx   = 0;   //  4: слот в FloorRooms::supplies
       std::uint16_t occupants   = 0;   //  6: НАРОД — живых тел внутри + в пути
       std::uint8_t  light01     = 128; //  8: СРЕДА — освещённость 0..255 (обновляет PowerGridState/щитки)
       std::uint8_t  hazard01    = 0;   //  9: СРЕДА — опасность материи/Самосбора (0..255)
       std::uint8_t  panic01     = 0;   // 10: НАРОД — локальная паника (экспоненциальный спад τ=8 с, α=0.65 < 1!)
       std::uint8_t  hostileMask = 0;   // 11: НАРОД — битовая маска фракций, чьи бойцы внутри
       std::uint8_t  doorCount   = 0;   // 12: ФОРМА — число дверей на периметре комнаты
       std::uint8_t  doorClosed  = 0;   // 13: ФОРМА — число закрытых дверей (укрытие S27.9!)
       std::uint16_t pad_        = 0;   // 14
   };
   GIGA_ROW_BYTES(giga::game::RoomRecord, 16);
   ```
   - **`RoomRecord::rep` обретает читателя в `place_cost`:** мирные жители избегают комнат с отрицательной `rep < 0` (место резни/позора: штраф `(-rep) * 3`), а мародёры (`kVerbProfit`) получают бонус!
   - **`СРЕДА` (`light01`, `hazard01`):** выбитый щиток (`PowerGridState`) гасит `light01` → мирные уходят, мобы получают бонус `+(255 - light01) * 2` к `kVerbNest`!
   - **`ФОРМА` (`doorCount`, `doorClosed`):** во время `SamosborPhase::Warning` житель в комнате `kRoomTagHermetic`, увидев `doorClosed < doorCount` за `< 10 с` до `Active`, закрывает гермодверь через `door_close`!
   - **Анти-лавинное демпфирование паники:** коэффициент передачи паники между соседями $\alpha = 0.65 < 1$ + распад $\tau = 8\text{ с}$ исключают самовозбуждающуюся петлю (спектральный радиус $< 1$).
2. **Слухи (`src/game/rumour.h:168`):** подключить **уже существующую** `vendor_kind_for@src/game/vendor.h:57` на входе на этаж, чтобы слухи называли реальный дефицит конкретного торговца и живые события из `Chronicle`.
3. **Фикс коллизии `Noise::actor@src/game/noise.h:117` и усечения `room_at_pos`:**
   - Ввести 4-байтный тегированный **`ActorKey` `[NEW]`** (`src/game/actor_key.h`, класс `T`: 2 старших бита род `World/NpcId/MobEntity/PropEntity`, 30 бит ID) — убирает коллизию `NpcId` vs `entt::entity` в `NoiseField`.
   - В `room_at_pos@src/game/room_supply.cpp` заменить целочисленное усечение `(int)(pos / kCellSize)` на `std::floor` + `wrap_macro` (вещи у шва тора `0 / 256 м` перестают попадать в неверную комнату!).

---

### 5.4. Холодный Миллион (S6 / `macro_sim.cpp`) и единый календарь (S27.14 / S27.18)

> **Приоритет владельца (`NEXT_SESSION.md:179`):** Макросим — **волна P2** («сейчас не фокус»; сначала S32 П1–П2, Ш3/Ш6, S29 и хотфиксы релиза). Ниже — точный инженерный план, когда очередь дойдёт до него:

1. **Канонический календарь S27.14 / S27.18 (все периоды — степени двойки, битовые маски):**
   - Макрошаг `kMacroStepTicks` = **$2^8 = 256$** тиков (`2.048 с`, заменяет `kMacroPeriodTicks = 250` в `main.cpp:9818`).
   - Смена = **$2^{18} = 262\,144$** тиков (`~35 мин`), светоцикл = **$2^{19}$** (`~70 мин`), цикл-год = **$2^{22} = 4\,194\,304$** тиков (`~9.32 ч = 16 384` макрошага).
   - `daysPerTick = 7` удаляется; 1 макрошаг = $\frac{1}{16384}$ года. **`simTick` сохраняется в `SaveState`** (`kSaveVersion` бамп без миграции!), убирая перебазирование `Chronicle` на F9.
2. **Бюджетная $O(\text{budget})$ демография на 1 000 000 записей:**
   - В `macro_sim.cpp:280-345` сейчас стоит полный скан `for (NpcId id = 0; id < pool.count(); ++id)` каждые 2 секунды.
   - Заменяем `ageDays_` на пару колонок по 2 Б/строку: `ageSubYear_` ($0..16383$) + `lastVisitStep_` (младшие 16 бит `tick_`) + курсор `demographyCursor_`, бюджет **`4096` записей за макрошаг** (`< 0.08 мс` на 1 000 000 записей!). При визите доначисляем $\Delta = (\text{tick\_} - \text{lastVisitStep\_}[id]) \bmod 65536$, точная смертность $1 - (1 - y_p)^{\Delta / 16384}$ (не зависит от размера населения!) + catch-up при `embody_crowd`.
3. **О3 фоновый опыт, живые мигранты и макро-экология мобов (S27.6):**
   - После починки календаря начисляем О3 фоновый опыт прожитых смен/переездов (`verbs-xp.md` О3).
   - `MacroSim::step` отдаёт список `arrivedOnActiveFloor` — прибывшие на текущий этаж мигранты воплощаются в свободной кабине лифта 2×2.
   - Таблица `FloorMobEco` `[NEW]` (`32 Б × 255` этажей = `8 КиБ`) отслеживает популяцию/биомассу мобов по этажам (S27.6).

---

## 6. ЛИФТ-ЛИМБ 2×2 (`CabinManifest`), ФИЗИКА (§64в / S31), GPU-АЛЛОКАТОР СТРАНИЦ (S16.9), ГОРЯЧИЕ ТОЧКИ CPU И САМОСБОР-ДИРЕКТОР

### 6.1. Лифт-лимб 2×2 и `CabinManifest`: бесшовная поездка с попутчиками и грузом (S9 / S27.12 / S27.17 п.5)

На HEAD `2e74f407` асинхронная лифт-машина в `main.cpp:4137-4257, 5497-5603` работает гладко для одиночного игрока, но `ride_elevator@src/game/elevator.cpp` переносит **только носителя `CameraTag`**, а `FloorStreamer::unload@floor_stream.cpp:614-622` стирает/сворачивает всех попутчиков, мобов, трупы, брошенные ящики и гранаты в кабине!

```cpp
// [NEW] src/game/cabin_manifest.h (ступень L7c)
namespace giga::game {
inline constexpr std::size_t kCabinMaxPassengers = 64u;

struct CabinPassenger {
    Entity       e = entt::null;      //  0: NpcRef / MobRef / RigidBody / Projectile / ItemDrop
    vec3         localOffset{};       //  4: точное смещение от центра пола кабины (м)
    vec3         vel{};               // 16: сохранение скорости (летящая граната не замирает!)
    NpcId        npcId = kInvalidNpc; // 28: если житель -> pool.set_floor(npcId, dstFloor)
    std::uint8_t kind = 0;            // 32: 0=Player, 1=Npc, 2=Mob, 3=RigidProp/Item, 4=Projectile
    std::uint8_t pad_[3] = {};        // 33
};
struct CabinManifest {
    int            hub = -1, srcFloor = 0, dstFloor = 0;
    vec3           srcOrigin{}, dstOrigin{};
    std::uint32_t  count = 0;
    CabinPassenger passengers[kCabinMaxPassengers] = {};
    std::uint32_t  carriedChains[16] = {}; // целые цепи RigidBody::chain, чтобы не резать трупы!
    std::uint8_t   chainCount = 0;
};
} // namespace giga::game
GIGA_ROW_BYTES(giga::game::CabinPassenger, 36);
```

**Протокол бесшовного переноса (без заморозки симуляции в кабине!):**
1. **Захват ДО `leave_current_floor`:** находим все не-якорные сущности в объёме кабины `hub` (`3×3×3` макроклеток от `LiftEntrance::h`, тороидально через `wrap_delta3`) + добираем все звенья затронутых цепей `RigidBody::chain`. Помечаем их тегом `InLiftTransitTag` `[NEW]`, чтобы `save_floor` покидаемого этажа **НЕ сохранил их дубликат**!
2. **Транзит (`ride_elevator_manifest`):** переносит `tr.layer = dstLayer`, `tr.pos = wrap3(dstOrigin + localOffset)`, делает `pool.set_floor(p.npcId, dstFloor)` и добавляет попутчиков в `modules_[dstModule].bodies`, будит `rigid_wake_body`, снимает `InLiftTransitTag`. Существующий `floor_stream.cpp:585` (`if (t->layer != layer) continue;`) автоматически сохраняет всех пассажиров!
3. **Ориентация створок (`LiftEntrance::side`):** камеру насильно НЕ вращаем — открывается реальная створка `doors.lift[hub]` нового этажа (может оказаться с другой стороны кабины!).
4. **Аварийная остановка / `Maronary`:** на глубоких этажах (`|z| >= 20`) или при саботаже сети щитка лифт может кратковременно зависнуть (`LiftRide::Stalled` `[NEW]`, аварийный свет), а `SamosborVariant::Maronary` — увезти на случайный открытый этаж.
5. **Чистка долгов лифта:** переименовать параметр `int dir` → `int floorDelta` в `ride_elevator@src/game/elevator.h` и унифицировать `shotRide` в `main.cpp` через единый путь `start_lift_ride` / `arrive_after_ride`.

---

### 6.2. Подтверждённые аудитом хотфиксы релиза и горячие точки CPU (`master-plans-audit-2026-12-01.md` §ЦЕННОЕ)

Эти 6 пунктов **100% подтверждены живым кодом на HEAD `2e74f407`** и дают максимальный практический выигрыш на Этапе Выпуска без рефакторинга чужого:

1. **Выход из игры теряет прогресс (`S27.17 п.2`):**
   - В `src/app/main.cpp` при выходе по крестику окна / Quit не вызывается `save_run_now` (и `flush_floor_write()`), а в меню паузы нет пункта «В главное меню».
   - **Фикс (хирургический):** вызывать `save_run_now` + `flush_floor_write()` на чистом выходе и при переходе в «Главное меню» (а также при смерти по умолчанию S27.2/S27.17 п.2 — меню с «Продолжить с последнего автосейва»!).
2. **`door_crowd_step@src/game/door_crowd.cpp` (28% сэмплера CPU в §87.8!):**
   - На строках `door_crowd.cpp:25-28` на КАЖДОГО живого жителя (1/16 стаггер) вызывается `door_query_near(doors, t.pos)` (**линейный скан всех дверей этажа!**), а затем для закрытой двери — `door_toggle_near(...)` (**ВТОРОЙ линейный скан всех дверей этажа!**).
   - **Фикс:**
     1. Добавить `door_toggle_at(World&, Doors&, uint32_t doorId, const Registry&, LayerId, dirty)` (убирает повторный линейный скан сразу!).
     2. Добавить в `Doors@src/game/door.h` компактный пространственный индекс макроклеток **`DoorBins`** (строится один раз при `door_declare`, O(1) поиск по 27 соседним клеткам вместо скана тысяч дверей!) → **падение `kProfDoors` с ~28% до < 1% сэмплера!**
3. **Удаление отвергнутого капа `kZoneFlowMaxPlanes = 16u` и 7 векторов `overflow*` (`src/game/zone_nav.h:317-362`, §89.4):**
   - `ZoneFlow::planes = g.maxDegree`, `ZoneFlow::at(slot, cell)` становится одним плоским O(1)-чтением `dir[slot * kMacroCells + cell]` без `std::lower_bound` и 7 лишних векторов!
4. **Проброс `cancel` в `bake_zone_dist` (`src/game/zone_nav.cpp:1036-1043`):**
   - `bake_zone_dist` уже принимает `const std::atomic<bool>* cancel`, но `bake_zone_nav` его не пробрасывает! Добавить опциональный `const std::atomic<bool>* cancel = nullptr` в `bake_zone_nav` и пробросить в `bake_zone_dist` / `bake_zone_partition` / `bake_zone_flow` из `RebakeScheduler`.
5. **Устранение перегенерации baseline `World` при каждом сохранении этажа (`src/game/save.cpp`):**
   - Сейчас на каждом F5 и при покидании этажа `floor_file_write` заново строит чистый базовый `World` с нуля для вычисления дельты (главный хитч F5 + пик RSS). Передавать переиспользуемый scratch/baseline либо вынести генерацию baseline на тот же фоновый поток `write_floor_file_async` (с 1 переиспользуемым `World`-буфером воркера, 0 повторных аллокаций!).
6. **Щит потолка материалов в UBO + 4 недостижимых голоса аудио:**
   - На HEAD `2e74f407` уже `kMatCount = 45` при 64-слотовом `vec4 albedo[64]` в UBO рендера! Поставить жёсткий `static_assert(kMatCount <= 64)` на шве рендера (а при росте >64 перевести таблицу материалов в SSBO).
   - Подключить 4 недостижимых голоса аудио (`MonsterGrowl`, `ElectricSpark`, `ItemPickup`, `MeleeHit`), `set_grid_intensity` и предикат гермоукрытия для приглушения наружного шума Самосбора.

---

### 6.3. GPU-аллокатор страниц (S16.9 / §76.6): Смерть CPU `open_frontier` R=6 и 186 216 атомов S16.10

**Честный статус на HEAD `2e74f407`:** Ход B (`holdGrid_` 16³ + кольцевой курсор схлопывания однородных страниц `collapseCursor_`), Ход A (директория нагрузки), Ход D (`occPatchBuf_`), Ход E (`pageReqDev_`), Ход I (`fillBuf_`) и динамический пул `fit_pool_` **уже построены и работают**.

**Жёсткие запреты владельца (§89.5, `INDEX.md:328-342`):**
- ❌ **НЕТ** GPU free-list (только CPU `SubField` владеет номерами слотов!).
- ❌ **НЕТ** искусственного VRAM-cap ниже `kMacroCells`.
- ❌ **НЕТ** сжатия пула страниц посреди сессии (`master-plans-audit-2026-12-01.md:59`: исполнено «без сжатия за сессию» — только переработка освобождённых слотов через `SubField::free_list_`!).

**Что остаётся закрыть в S16.9 / S16.10:**
1. **Замена CPU `open_frontier` R=6 на CPU-банк свободных слотов (`freeBankBuf_`) + GPU `atomicAdd`:**
   - В начале кадра CPU пополняет `freeBankBuf_` до `kFreeBankTarget = 4096` свободными индексами из `SubField::free_list_` (занулёнными через `kModeFill`).
   - В `medium_sim.comp` при шаге материи в однородную клетку (`pageIndex[nbrCi] == kUniformSlot`) шейдер атомарно (`atomicCompSwap` + `atomicAdd(uCnt[kCntFreeHead], 1)`) забирает готовый `slotId` из `freeBankBuf_`, распаковывает в него `cellUniformMat[nbrCi]` и пишет пару `(nbrCi, slotId)` в `allocLogDev_`. При исчерпании банка за кадр (>4096 новых клеток за 16 мс) срабатывает существующий fallback Хода E (`pageReqDev_`).
   - В следующем `apply_readback` CPU регистрирует `SubField::bind_preallocated_slot(nbrCi, slotId)` (1:1 идентичность с CPU/сейвом сохранена абсолютно!), а CPU-скан `open_frontier` R=6 (2197 проб на клетку, 4–8 мс и ~1 МБ/с спекулятивных пустых air-страниц!) и 256 КиБ `frontierDone_` **удаляются целиком!**
   - Ход B (`collapseCursor_`) при возврате однородной тихой страницы (8 тихих подтиков — полный цикл Margolus) возвращает `slotId` в `SubField::free_list_` → пул выходит на стационарное плато без сжатия буфера VRAM!
2. **Закрытие 186 216 немаскированных статических атомов (CANON S16.10):**
   - Добавить инвариант в `floor_awaken@src/world/floor_awaken.cpp` и гейт в `world_test`: каждый статический (`!material_is_medium`) невоздушный атом после `generate_floor` обязан иметь бит `1` в `SubMask`. Найти и вычистить оставшиеся 2–3 места в генераторах этажей.

---

### 6.4. Поатомное попадание (CANON S31), физика §64в и удельная энергия `carve_roll`

1. **Поатомный слой тел (STRICTLY CANON S31 — НИКАКИХ OBB/AABB-частей!):**
   - Вместо костылей проверки луча по OBB/AABB частей тела реализуется прямой канон S31: **`[NEW] src/world/body_atom_layer.h`** (ступень `L1`/`L3`, разреженные страницы 8³ по макроклеткам, как `StainField`!).
   - Каждая ячейка субвокселя хранит `uint32_t ownerTag` (20 бит индекс сущности/слота, 5 бит индекс сегмента `BodyParts` `0..31`, 7 бит поколение/род `Living/Corpse/Prop`).
   - Одна функция растра формы (`rasterize_segment_atoms`) каждый тик штампует все бодрые/видимые сегменты `BodyParts`, рагдоллов (`RigidBody`) и пропов (`PropOf`) в слой этажа (спящие/застывшие штампуются один раз при засыпании и не трогаются до пробуждения!).
   - **`sub_march@src/world/los.h`** проверяет мир И `BodyAtomLayer` в **одном марше**:
     - Пуля попадает в **первый реальный субвоксель** (голова → крит + `concussion`, нога → `fracture_leg` + `fracture_nosprint`, рука → шанс уронить вещь; труп честно ловит пулю своими реальными атомами, проп — своими!).
     - Ближний удар (Ш6), взрыв (`detonate`), проверка двери «тело в проёме» и **«тело в тверди» (S27.13 / S27.17 п.3: урон завала, никакого выталкивания наружу!)** получают ответ из того же единого слоя!
2. **Физика трупов §64в (статическое трение — строго через бенчмарк-суррогат!) и цепочечное усыпление:**
   - **Цепочечное усыпление (`chain_sleep_step` `[NEW]` в `src/sim/rigid.cpp`):** если у всех звеньев одной `RigidBody::chain` средняя энергия $\frac{1}{N}\sum(\|v_i\|^2 + \|\omega_i\|^2 r_i^2) < kSleepV^2$ и есть опора на протяжении `kSleepAfter = 32` тиков — вся цепь засыпает синхронно (добивает хвост плотной 0.7 м кучи без люфта!).
   - **Статическое трение §64в (двухфазно):**
     - *Фаза 1 (бенчмарк-суррогат в `world_test`):* замер открытой хеш-таблицы `ContactCache` (4096 слотов, 0 аллокаций) на 512 бодрых телах. Порог допуска: `< 0.08 мс/тик`.
     - *Фаза 2 (солвер):* warm-start накопленных $(J_n, \vec{J}_t)$ с коэффициентом `0.85f` + кулоновский конус покоя $\|\vec{J}_t\| \le \mu_{\text{static}} J_n$ от `material_hardness`. Физический оракул: ящик стоит на 25° бетона ($\mu = 0.671$) и съезжает на 38°.
3. **`carve_roll` (S16.5) и структурное обрушение перекрытий:**
   - `kCarveEnduranceInv = 4` уже работает в `src/world/destruct.cpp:739-749`.
   - Вызывающие стороны (ближний удар Ш6, пули, взрыв, падение тяжёлого пропа `Impact`) вычисляют `CarveOp::power` из физической плотности энергии $E_{\text{density}} = \frac{\frac{1}{2}mv^2}{A_{\text{contact}} \cdot k_{\text{norm}}}$ по уже существующим `mass_g` и `size_*_m` (**ноль новых колонок CSV!**) — кулак не берёт бетон (`hardness=256`), но ломает штукатурку (`32`) и стекло (`96`).
   - **`structural_stress` (`[NEW] src/world/structural_stress.h`, ступень `L1`):** запускается только по грязным клеткам карва, проверяет расстояние по связной статике до опоры вдоль `regime_down` (100% изотропно S1!) и `ProtectMask`; при превышении пролёта ставит перекрытие на обвал через `CarveProposalQueue` (0.8 с телеграф треска/пыли → порционная конверсия в `kMatRubbleOf[mat]` по $\le 256$ клеток/тик).

---

### 6.5. Режиссёр Самосбора (S27.10), честная гермокомната (`ProtectMask` S27.9), живой LOS-гейт и `PowerGridState`

1. **Честная гермокомната для ВСЕХ тел (STRICTLY CANON S27.9 — снос `playerSheltered = false`!):**
   - По решению владельца S27.9: **гермокомната (`kRoomTagHermetic`) штампуется в то же поле `ProtectMask` (`src/world/protect.h`), что и шахты лифтов!** Её стены и гермополотно (`kMatDoorHermetic`, `hardness=65535`) **не карвятся и не разрушаются Самосбором по построению** (никаких «пробоев гермостены»!).
   - **`room_is_sheltered(const World&, const FloorRooms&, const Doors&, RoomId)` (`[NEW] src/game/shelter.h`, ступень `L6`):** возвращает `true` ⟺ `(tags & kRoomTagHermetic) != 0` И **все двери этой комнаты закрыты** (`doorClosed == doorCount`, проверено по реальному состоянию `door_closed` субвоксельного полотна!).
   - В тик `tr_.sealed` (и раз в секунду во время `Active`) проход обновляет S29 эффект `hermetic_shelter` для **ЛЮБОГО живого тела** (`NpcRef`, `MobRef`, носитель камеры — игрок не особенный!). На печати `tr_.sealed` урон `sp.hpDamage`/`sp.psiDamage` от `kWorldActor` и эффект `samosbor_spores` получают все тела без `hermetic_shelter`! Заглушка `bool playerSheltered = false;` (`main.cpp:6916`) удаляется.
2. **Пробуждение спящего LOS-гейта в `samosbor_census` (`src/game/samosbor.h:879-884`):**
   - В `samosbor_census` (вызывается всего раз в 2 с!) для мобов, прошедших фильтр `withinOuter` (обычно 2–10 голов), выполняем `sub_march@src/world/los.h` от глаз цели до моба (~0.03 мс раз в 2 с!). `ThreatCensus::withLos` и гейт `kThreatBackoffLos = 3` оживают!
3. **Активация пула PSI (`RpgStats::psi`) и модули-режиссёры 7 вариантов Самосбора (`[NEW] src/game/samosbor_director.h`, L7e, S27.10):**
   - Пороги `RpgStats::psi` (`< 40%` → `psi_unease`, `< 15%` → `psi_panic`, `== 0` → `psi_shock` через S29 `ActorEffects`); восстановление в светлых/герметичных комнатах и во сне.
   - Каждый из 7 вариантов `SamosborVariant` действует агностично через уже существующие двери ядра (`pour_matter`, `carve_roll`, `PowerGridState`, `ActorEffects`, `samosbor_fog_tick`), никогда не трогая `ProtectMask`:
     - **`Classic`:** фиолетовый туман + штатный `samosbor_fog_tick` + `samosbor_spores`.
     - **`Wet`:** потолочный пролив `kMatWater` (`id=3`) и локальных луж `kMatAcid` (`id=23`) через `pour_matter` + `GpuMediumPass::wake_cells`.
     - **`Electric`:** `PowerGridState::destroy_shield` на 30–60% щитков этажа + падение `RoomRecord::light01`.
     - **`Meat`:** пролив `kMatBlood` (`id=25`) и усиленный био-спавн; после добавления контентной строки `[NEW CSV row]` `meat_wall` в `data/materials.csv` (при `kMatCount <= 64`) — штамповка биологических наростов в незащищённых коридорах.
     - **`Maronary`:** перетасовка содержимого незапертых контейнеров в коридорах + повышенный урон по `RpgStats::psi` + сдвиг `RoomRecord::rep` + риск ложной остановки лифта.
     - **`Istotit`:** отмечает 2–3 комнаты и вешает S29 `medkit_flow` на всех живых внутри (и врагов, и игрока — притягивая всех в одно убежище!).
     - **`Veretar`:** разъедает слабые незащищённые перегородки (`!ProtectMask`, `hardness < 50`, двери `kMatDoorSteel`) через `carve_roll`, вскрывая тайники и перекраивая маршруты этажа!
4. **Оживление связей `PowerGridState`:**
   - `PowerGridState::destroy_shield` обновляет `RoomRecord::light01` для комнат в радиусе `kPowerCutRadius`, а `PowerGridState::repair_shield` `[NEW]` позволяет технику вернуть свет и пересобрать `cutBits`.
   - При добавлении электризованных материалов в `data/materials.csv` (`requires_power` `[NEW CSV col]`) уже существующий `material_damage_step` (`5aa7790a`) спрашивает `powerGrid.is_power_cut(pos)` — «выбил щиток → прошёл ток» работает даром из данных!

---

## 7. ПСИХОЛОГИЧЕСКИЕ КРЮЧКИ ГЕЙМПЛЕЯ ЧЕРЕЗ ЧЕСТНЫЕ СИСТЕМЫ ЯДРА

В GigaHrush 2 эмоции и 100+ часов историй рождаются **не из скриптов, а из столкновения честных систем ядра**:

1. **Жадность против Веса и Спираль «Бег → Вода → Истощение» (S30 + S29):** рюкзак набит трофеями (перегруз 90%), воет 30-секундная сирена `SamosborPhase::Warning`. Бег `6.0 м/с` выжигает остаток `Needs::water`, а пешком `1.35 м/с` до гермодвери не добежать. Секундный выбор: сбросить ящик прямо в коридор (где его физическим пропом П1 тут же заберёт мародёр с `kVerbProfit`!) или принять удар Самосбора снаружи.
2. **Клаустрофобия Гермоконтура и Предательство Дверей (S27.9 + `PowerGridState`):** гермостены нерушимы (`ProtectMask`), но **дверь закрывают сами жители** (`door_close` за 10 с до `Active`) — опоздал на 2 секунды, и створка захлопнулась перед носом! А внутри в `Electric`-Самосбор гаснут лампы от пробитых щитков, и единственным источником света остаётся твой фонарь в гнезде `grasp` (П2), высвечивающий в углу бункера враждебного культиста, который тянется к кнопке открытия двери!
3. **Реальная цена вылазки и риск потери (S27.2 / S27.17 п.2):** по умолчанию смерть возвращает в меню к последнему автосейву — потеря 20 минут глубокой вылазки на `-36` этаж делает каждую перестрелку Ш3 и каждую открытую гермодверь по-настоящему напряжённой. В опциональном режиме вселения (`Possess Mode`) или при добровольной проекции твоё прежнее тело остаётся лежать 7/32-частным рагдоллом с выпавшим из рук по П2в оружием, за которым уже идут мародёры.
4. **Акустика, Саботаж и «Всё — материя» (`d46af32e` + `transitions.csv`):** выстрел из дробовика в квартале стягивает через `NoiseField` (с честным `ActorKey`) Ликвидаторов (`kVerbPatrol`), Мародёров (`kVerbProfit`) и хищников (`kVerbHunt`). Тихий удар ломом в темноте (после выбитого щитка `PowerGridState`) не оставляет свидетелей S19. Простреленная бочка топлива (`fuel_barrel`, `fill_mat_id=kMatFuel`) разливает горящую лужу (`transitions.csv`: `fuel + fire → fire`, `fire + water → smoke`), а бочка кислоты заливает проход светящейся лужей `kMatAcid` (`Chemistry` урон `material_damage_step`)!
5. **Хрупкое Товарищество, Фракция Игрока (S19) и Предательство:** нанятый боец или спасённый `kVerbHeal` житель переходит в `Faction::Player`, едет рядом в тесной 2×2 кабине (`CabinManifest`), прикрывает огнём (Ш3), ловит `bleed_heavy` (S29, капая реальной кровью `kMatBlood`!) и просит бинт. Дружественный удар вешает `LastAttacker` (S27.17 п.4) и превращает союзника во врага в упор!
6. **Физиология, Позор и Живые Слухи:** игнорирование `Needs::pee`/`poo` или ломка `govnyak_debt` на глазах свидетелей роняет `RoomRecord::rep`, проливает `kMatUrine` в автомат и запускает слух `rumour.h` — чистый советский сюрреализм Гигахруща без единой строки ручного сценария.
7. **Лотерея 2×2 Лифт-Лимба (`CabinManifest`):** в закрывающуюся створку успевает впрыгнуть моб или залететь взведённая граната (`ChargeArmed`) — и вы едете вместе между этажами; створка нового этажа открывается с неожиданной стороны (`LiftEntrance::side`), прямо в разгар `Veretar`- или `Wet`-Самосбора!

---
## 8. МАСТЕР-ОЧЕРЕДЬ 42 АТОМАРНЫХ ТИКЕТОВ (`T-01` .. `T-42`) В ПОРЯДКЕ ЭТАПА ВЫПУСКА

> [!IMPORTANT]
> **Обязательные правила исполнения каждого тикета (`AGENTS.md`, `problems.md` §90, `NEXT_SESSION.md`):**
> 1. **Один тикет = один чистый коммит прямо в `main`** (после `git fetch` + `rebase origin/main` + локальная сборка + прогон).
> 2. **Лестница S33 — ведомость только тает:** новый модуль `src/game` обязан получить строку в `tools/ladder_rungs.txt`; `ctest ladder` зелёный на каждом коммите.
> 3. **CSV = источник правды:** любая правка `data/*.csv` сопровождается регенерацией `tools/gen_*.py` в том же коммите (`ctest source_rules`, `tables_fresh`, `csv_columns` зелёные).
> 4. **Никаких миграций сейвов (§89.1 п.8):** меняется бинарный формат → поднимается `kSaveVersion` или `kFloorFileVersion` (только Линия А поднимает `kFloorFileVersion`!), старые файлы честно отвергаются `SaveError::BadVersion`.
> 5. **Честный DoD (§90.1):** **тест агента сам по себе НЕ довод!** Каждый геймплейный или перф-тикет закрывается **живым прогоном игры (`--shot` или интерактивный стенд) с измеренным приборным числом в `stderr`**, а `ctest` + двусторонняя мутационная проверка служат регрессионным щитом.

---

### ВОЛНА 0: РЕЛИЗНЫЕ ХОТФИКСЫ, ГОРЯЧИЕ ТОЧКИ CPU И АУДИТ-ЦЕННОСТИ (Линия А)

##### `T-01` — Выход из игры сохраняет прогресс + «В главное меню» + смерть по умолчанию (S27.2 / S27.17 п.2)
- **Линия:** А | **Depends:** — (от HEAD `2e74f407`)
- **Цель:** Закрыть потерю прогресса при выходе из игры и привести смерть по умолчанию к канону S27.2 / S27.17 п.2 (выход в меню → «Продолжить с последнего автосейва»; вселение остаётся опциональным режимом).
- **Файлы:** `[MODIFY] src/app/main.cpp` (точечные правки в обработчике закрытия окна, меню паузы и ветке смерти).
- **Точные сигнатуры / контракты:** При закрытии окна (`SDL_EVENT_QUIT`) и при нажатии «В главное меню» звать `save_run_now` + `flush_floor_write()`. При гибели тела носителя камеры в режиме по умолчанию — открывать экран смерти с кнопкой «В меню / Продолжить с автосейва» (не пересаживать камеру молча).
- **Лестница S33:** `src/app` (`S`), дельта `0/0/0/0`.
- **Ловушки:** Не вызывать `save_run_now` на экране смерти поверх мёртвого тела (иначе затрёт последний живой автосейв!); сохранять только при живом выходе / паузе!
- **Живой пруф (`--shot` / стенд):** Пройти 30 м, подобрать предмет, выйти через «В главное меню» / закрыть окно → повторный запуск «Продолжить» восстанавливает позицию и предмет; смерть откатывает к последнему автосейву.
- **`ctest` + Мутация:** `ctest` 13/13 зелёные; тест в `suite_saveload` на сохранение перед выходом.

##### `T-02` — Оптимизация `door_crowd_step` (28% сэмплера CPU в §87.8): `door_toggle_at` + пространственные бины дверей
- **Линия:** А | **Depends:** —
- **Цель:** Убрать двойной линейный скан всех дверей на каждого живого жителя в `door_crowd_step@src/game/door_crowd.cpp` (`door_query_near` + повторный `door_toggle_near`), сбив `kProfDoors` с ~28% CPU до < 1%.
- **Файлы:** `[MODIFY] src/game/door.h`, `src/game/door.cpp`, `src/game/door_crowd.cpp`.
- **Точные POD / Сигнатуры:** Добавить `bool door_toggle_at(World& w, Doors& doors, std::uint32_t doorId, const Registry& reg, LayerId layer, std::vector<std::uint32_t>& dirty)` `[NEW]` и компактный плоский пространственный индекс **`DoorBins`** `[NEW]` в `Doors` (ключ = `(cx>>2, cy>>2, cz>>2)` на 32³ грубых корзин, строится 1 раз при `door_declare`, 0 аллокаций в тике!). `door_query_near` проверяет только 27 соседних корзин.
- **Лестница S33:** `door` (`L5`), `door_crowd` (`L7`), дельта `0/0/0/0`.
- **Ловушки:** Тороидальный wrap координат корзин (`& 31`) на шве 0/127! Открытие двери игроком по `E` обязано давать бит-в-бит ту же ближайшую дверь.
- **Живой пруф (`--shot`):** `--shot --frames 400` на этажах 4 и 6: `[prof] doors` падает более чем в 10×, число открытых толпой дверей совпадает с базой до правки.
- **`ctest` + Мутация:** `suite_doors` (сверка оракулом `door_query_near_linear` против `DoorBins` на 500 случайных точках вкл. шов тора). Мутация: убрать wrap корзин → тест у границы `cx=0/127` падает.

##### `T-03` — Снос отвергнутого капа `kZoneFlowMaxPlanes = 16u` и 7 векторов `overflow*` (`problems.md §89.4`)
- **Линия:** А | **Depends:** —
- **Цель:** Убрать отклонённый владельцем потолок `kZoneFlowMaxPlanes` и `std::lower_bound` из `ZoneFlow@src/game/zone_nav.h:317-362`, вернув плоское $O(1)$ чтение массива.
- **Файлы:** `[MODIFY] src/game/zone_nav.h`, `src/game/zone_nav.cpp`, `tests/suite_budgets.inl` (обновить проверку памяти `ZoneFlow` при необходимости).
- **Точные сигнатуры:** `ZoneFlow::planes = g.maxDegree`; удалить все 7 `overflow*` векторов; `ZoneFlow::at(slot, cell)` = `dir[uslot * kMacroCells + cell]` (1 чтение без бинарного поиска).
- **Лестница S33:** `zone_nav` (`L6`), дельта `0/0/0/0`.
- **Ловушки:** Проверить бюджет `ZoneNav::bytes()` на этажах 4/5/6 в живом прогоне (`[nav]` строка в `stderr`).
- **Живой пруф (`--shot`):** `--shot` этажей 4/5/6: `[nav]` печать `planes == maxDegree`, время `bake_zone_flow` и ОЗУ в бюджете, `0` недостижимых зон.
- **`ctest` + Мутация:** `suite_zone_nav` + `suite_budgets` зелёные; `git diff` строго отрицательный. Мутация: вернуть неполное число плоскостей `planes - 1` → тест хаб-зоны со степенью > 16 падает.

##### `T-04` — Проброс `cancel` из `bake_zone_nav` в `bake_zone_dist` (`src/game/zone_nav.cpp:1041`)
- **Линия:** А | **Depends:** `T-03`
- **Цель:** Передать токен отмены `const std::atomic<bool>* cancel` через `bake_zone_nav` внутрь `bake_zone_dist`, `bake_zone_partition` и `bake_zone_flow`, чтобы смена этажа мгновенно прерывала устаревший фоновый бейк.
- **Файлы:** `[MODIFY] src/game/zone_nav.h`, `src/game/zone_nav.cpp`, `src/game/rebake.cpp`.
- **Точные сигнатуры:** `void bake_zone_nav(const FloorRooms&, const ClearanceField&, int size, GravityRegime, ZoneNav& out, int threads = 0, const std::atomic<bool>* cancel = nullptr);`.
- **Лестница S33:** `zone_nav` (`L6`), `rebake` (`M`), дельта `0/0/0/0`.
- **Ловушки:** При `cancel == true` гарантировать `out = ZoneNav{}` (`!out.built()`), чтобы `RebakeScheduler` никогда не свапнул полузапечённый граф!
- **Живой пруф (`--shot`):** Серия быстрых переездов лифтом `0 → 4 → 6 → 0`: `[nav]` время остановки воркера при смене этажа `< 10 мс`.
- **`ctest` + Мутация:** Тест `zone_nav_cancel_aborts_cleanly` в `game_test` (`cancel = true` → `!out.built()`). Мутация: убрать проброс `cancel` в `bake_zone_dist` → тест падает.

##### `T-05` — Устранение повторной генерации baseline `World` на каждом сохранении этажа (`save.cpp`)
- **Линия:** А | **Depends:** —
- **Цель:** Убрать хитч главного потока на F5 и пик RSS при записи файла этажа за счёт переиспользуемого буфера baseline в фоновом воркере записи (`write_floor_file_async`).
- **Файлы:** `[MODIFY] src/game/save.h`, `src/game/save.cpp`, `src/app/main.cpp`.
- **Точные сигнатуры:** Добавить опциональный параметр `World* baselineScratch = nullptr` в `floor_file_write` (`save.h`), передавая переиспользуемый `World` фонового потока-писателя (вместо выделения нового 60+ МиБ `World` на каждое сохранение!).
- **Лестница S33:** `save` (`S`), дельта `0/0/0/0`.
- **Ловушки:** Очищать `baselineScratch` через `generate_floor` строго детерминированно (те же законы + `floor_apply_rules`), побитовая идентичность файла этажа v11 до и после правки!
- **Живой пруф (`--shot`):** Серия 5× F5 подряд на Хрущах: `[save]` время главного потока и пик RSS заметно ниже, размер и SHA-256 файла этажа идентичны!
- **`ctest` + Мутация:** `suite_persist` + `suite_saveload` (побитовое равенство с/без `baselineScratch`). Мутация: пропустить сброс `baselineScratch` перед вторым сохранением другого этажа → тест round-trip двух этажей падает.

##### `T-06` — Щит потолка `kMatCount <= 64` на шве UBO + аудит `material_damage_step` (`5aa7790a`) прибором
- **Линия:** А | **Depends:** —
- **Цель:** Запереть молчаливый потолок 64 слотов в UBO материалов (`static_assert`, при текущем `kMatCount = 45`) и сверить коммит `5aa7790a` (`material_damage_step`) с каноном S16 и живым прибором (`NEXT_SESSION.md:52`).
- **Файлы:** `[MODIFY] src/render/material_table.h` (генератор `tools/gen_material_table.py`), `src/game/combat.cpp`, `src/game/room_supply.cpp` (попутный фикс `std::floor` в `room_at_pos` у шва тора!).
- **Точные сигнатуры:** `static_assert(kMatCount <= 64, "albedo[64] UBO cap exceeded — migrate materials UBO to SSBO");`. Проверка `material_damage_step`: урон бьёт и `NpcRef`, и `MobRef`, и носителя камеры через `apply_damage(..., ch, kWorldActor)` с учётом брони `resist[6]` (`Chemistry`/`Fire`), печатает диагностический счётчик `[matter-dmg]` в логе при уроне.
- **Лестница S33:** `combat` (`L7`), дельта `0/0/0/0`.
- **Ловушки:** Проверить, что `room_at_pos` корректно оборачивает отрицательные координаты `std::floor(pos / kCellSize)` до `wrap_macro`.
- **Живой пруф (`--shot`):** `GIGA_POUR=2` (кислота/огонь на этаже 6): `[matter-dmg]` фиксирует честный урон и по игроку, и по жителю/мобу, броня с `resist_chemistry` реально режет урон!
- **`ctest` + Мутация:** Тест `material_damage_respects_chemistry_resist` + `room_at_pos_negative_wrap` в `game_test`. Мутация: сломать индекс канала `Chemistry` → тест резиста падает.

##### `T-07` — Мост аудио-событий: 4 недостижимых голоса + `set_grid_intensity` + предикат укрытия для звука
- **Линия:** А | **Depends:** —
- **Цель:** Оживить 4 существующих, но невызываемых голоса аудио (`MonsterGrowl`, `ElectricSpark`, `ItemPickup`, `MeleeHit`), подключить `set_grid_intensity` к `PowerGridState` и приглушение наружного шума Самосбора в укрытии (закрывая пункт 9 `master-plans-audit-2026-12-01.md` §ЦЕННОЕ).
- **Файлы:** `[MODIFY] src/app/main.cpp` (аудио-мост из `EventBus`/`NoiseField`/`PowerGridState`), `src/audio/audio_system.cpp` (чтение `refDist`/`maxDist`/`rolloff` вместо хардкодных 48 м!).
- **Точные сигнатуры:** Чтение существующих полей `refDist`/`maxDist`/`rolloff` при микшировании; публикация `NoiseSource` / событий для `MonsterGrowl` (из `mob_behaviour`), `ElectricSpark` (при срабатывании/саботаже щитка), `ItemPickup` (при `pickup_take`), `MeleeHit` (при попадании ближнего удара).
- **Лестница S33:** Стена `game → audio` остаётся строго **0** (всё через `EventBus`/`NoiseField` в `app`)!
- **Ловушки:** Строго соблюдать закон «звук — производная ФИЗИКИ мира, никогда не ввода» (`AGENTS.md`)!
- **Живой пруф (`--shot` / ручной прогон):** Прослушивание + лог `[audio]`: все 4 голоса реально проигрываются, тихий шаг затихает раньше выстрела (не 48 м у всех!).
- **`ctest` + Мутация:** `ctest` 13/13 + тест дистанционного затухания по `refDist/maxDist` в `game_test`/`audit_test`.

---

### ВОЛНА 1: ЗАМЫКАНИЕ ЛЕСТНИЦЫ S33 (`up=8→0, faction=14→0, cycle=25→0`)

##### `T-08` — Срез `U1` + `U2`: Вынос `ActorKey` и перевод `container` + `prop_system` → `room_supply` на `EventBus`
- **Линия:** А | **Depends:** `T-06`
- **Цель:** Убрать включения вверх `container.cpp → room_supply` (`U1`) и `prop_system.cpp → room_supply` (`U2`) через публикацию фактов в нейтральную шину `EventBus` (`B`), плюс закрыть коллизию `Noise::actor` через `ActorKey`.
- **Файлы:** `[NEW] src/game/actor_key.h`, `[MODIFY] src/game/event_bus.h`, `src/game/noise.h`, `src/game/container.cpp`, `src/game/prop_system.cpp`, `src/game/room_supply.h/.cpp`, `src/app/main.cpp`, `tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Точные POD / Сигнатуры:** `struct ActorKey { std::uint32_t raw; }` (`GIGA_ROW_BYTES(..., 4)`, класс `T`). `void room_supply_drain_step(FloorRooms&, EventBus&, LayerId)` (`L6`) обрабатывает `ItemTransferred` и `PropDetached`/`PropAttached` ДО `place_pick`.
- **Лестница S33:** `actor_key` → `T`. Ведомость: **`up: 8 → 6`**.
- **Ловушки:** В `suite_rooms_object` вызывать `room_supply_drain_step` после мутаций — отпечаток `[запас]` обязан бит-в-бит совпадать с эталоном этажей 4/5/6!
- **Живой пруф (`--shot`):** `--shot` этажей 4/5/6: отпечаток `[запас]` равен эталону (`1470d11295730548` / `40caecd4a8fa822b` / `a8fe6ae3c325097f`), 0 расхождений с оракулом `rooms_supply_rebuild`.
- **`ctest` + Мутация:** `ctest ladder` (`up=6`) + `suite_rooms_object`. Мутация: пропустить `room_supply_drain_step` → тест оракула запаса падает.

##### `T-09` — Срез `U3`: Вынос сборки рагдолла и переноски тел из `prop_system` (L4) в ступень тел (L7)
- **Линия:** А+Б | **Depends:** `T-08`
- **Цель:** Вырезать примесь ступени тел (`spawn_form_segments`, `carry_nearest_body`, `drop_carried`, `destroy_body_segments`) из `prop_system.cpp` (`L4`) в `body_pose` (`L7`), выведя `prop_system` из цикла!
- **Файлы:** `[MODIFY] src/game/prop_system.h/.cpp`, `src/game/body_pose.h/.cpp`, `src/game/combat.cpp`, `src/game/embody.cpp`, `src/app/main.cpp`, `tools/ladder_ledger.txt`.
- **Точные сигнатуры:** Перенос функций целиком без изменения поведения; `prop_system.cpp` больше не включает `body_pose.h`.
- **Лестница S33:** Ведомость: **`up: 6 → 5`, `cycle: 25 → 24`** (`prop_system` вышел из цикла!).
- **Ловушки:** Проверить все вызывающие переноски тела (`carry_nearest_body`) и уничтожения сегментов трупов при выгрузке этажа.
- **Живой пруф (`--shot`):** Убийство жителя/моба и переноска трупа работают идентично до правки; `[prof] rigid` без изменений.
- **`ctest` + Мутация:** `ctest ladder` (`up=5, cycle=24`), все 13/13 тестов зелёные. Мутация: вернуть `#include "game/body_pose.h"` в `prop_system.cpp` → `ctest ladder` падает.

##### `T-10` — Срез `U7` + `U8`: Развязка столбца Макропопа (`macro_sim` и `population`) от `L8` и `M`
- **Линия:** А | **Depends:** `T-09`
- **Цель:** Убрать последние включения наружу из столбца `P` (`macro_sim.cpp → faction_relations` и `population.cpp → floor_gen`), обнулив 8 из 14 строк `faction`!
- **Файлы:** `[MODIFY] src/game/macro_sim.h/.cpp`, `src/game/population.h/.cpp`, `src/game/floor_stream.cpp`, `src/app/main.cpp`, `tools/ladder_ledger.txt`.
- **Точные POD / Сигнатуры:** `struct MacroFactionMatrix { std::int8_t cell[8][8] = {}; std::uint8_t count = 0; std::uint8_t pad_[7] = {}; };` (`GIGA_ROW_BYTES(..., 72)`, в `macro_sim.h` класса `P`), заполняется из `FactionRelations` в `app`; `seed_floor_from_spec` получает `groundZ` параметром из `floor_stream.cpp` (`M`) вместо `#include "game/floor_gen.h"`.
- **Лестница S33:** Ведомость: **`up: 5 → 3`, `faction: 14 → 6`** (остаются только `U4` в П1 и `U5/U6` в Ш3!).
- **Ловушки:** Сохранить бит-в-бит детерминизм `MacroSim::step` и `seed_floor_from_spec` (не менять порядок хешей!).
- **Живой пруф (`--shot`):** `--shot` этажа 6: `[voploshenie]` и `[macro]` идентичны базе до правки.
- **`ctest` + Мутация:** `ctest ladder` (`up=3, faction=6`), `suite_macrosim` зелёный. Мутация: передать нулевую матрицу вместо `kBaseFactionMatrix` → тест аффинити соц-рёбер падает.

##### `T-11` — `[СОГЛАСОВАТЬ С ВЛАДЕЛЬЦЕМ ДО КОДА]` Распил внутреннего цикла `L7` (`C1..C4`: `body_id.h` L7a + `guide`/`monster_traits`)
- **Линия:** Б (после одобрения формы `ladder.md` §3 п.16) | **Depends:** `T-10`, `T-14` (П1), `T-25` (Ш3 + U5/U6 → `up=0, faction=0, cycle=21`)
- **Цель:** Вынести общие POD-теги тождества тела (`NpcRef`, `MobRef`, `Dead`, `Corpse`, `kWorldActor`, `entity_health`, `Decider`/`decider_of`, `kImpactFreeSpeed`, `LastAttacker`) в чистый лист `body_id.h` (`L7a`), разорвав первую половину рёбер цикла тел.
- **Файлы:** `[NEW] src/game/body_id.h`, `[MODIFY] src/game/{combat,embody,mob_spawn,ai,guide,impact,monster_traits}.{h,cpp}`, `tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Лестница S33:** `body_id` → `L7` (или подступень `L7a` по решению владельца). Ведомость: `cycle: 21 → ~12`.
- **Ловушки:** Делать без изменения игровой логики (чистый перенос объявлений + `#include`).
- **Живой пруф (`--shot`):** `--shot` Хрущи + Блейм: все счётчики `[rpg]`, `[темп]`, `[вещь]` совпадают с базой.
- **`ctest` + Мутация:** `ctest ladder` фиксирует спад `cycle`, 13/13 зелёные.

##### `T-12` — Распил внутреннего цикла `L7` (`C5..C8`: `effects` L7b, `samosbor`, `place`/`serve`, `combat`) → `cycle = 0`!
- **Линия:** Б | **Depends:** `T-11`, `T-21` (S29 `effects.h`)
- **Цель:** Перенести `apply_damage`/`apply_heal` в `effects.{h,cpp}`, развязать пары `mob_spawn ↔ samosbor`, `place ↔ serve` (через `Acting`) и вырезать обратные вызовы ИИ из `combat.cpp` — **полное обнуление `tools/ladder_ledger.txt` (`0/0/0/0`)!**
- **Файлы:** `[MODIFY] src/game/{effects,combat,samosbor,mob_spawn,place,serve,ai,wander,patrol,hunt,look,needs,encumbrance,perceive,settle,loot}.{h,cpp}`, `tools/ladder_ledger.txt`.
- **Лестница S33:** **`GIGA_LADDER=PASS wall=0 up=0 cycle=0 faction=0`** — ведомость пуста и становится вечной стеной!
- **Ловушки:** Порядок вызова систем в сим-тике `main.cpp` обязан остаться прежним, `finalize_deaths` не пропускает очистку целей мёртвых тел.
- **Живой пруф (`--shot`):** 60-секундный `--shot` Хрущи + Блейм: `[rpg]`, `[темп]`, `[smert]` без регрессий.
- **`ctest` + Мутация:** `ctest ladder` = `0/0/0/0`; мутация: добавить любое обратное `#include` из `place.h` в `needs.h` → `ctest ladder` немедленно краснеет.

##### `T-13` — Проверка порядка рождения этажа по S33 п.10 (пропы и навесы раньше тел)
- **Линия:** А | **Depends:** `T-09`
- **Цель:** Убедиться и закрепить, что при входе на этаж пропы (`L4`), навесы (`L5`) и зоны/запас (`L6`) полностью рождаются ДО воплощения тел (`L7` `embody_crowd`), чтобы тела не спавнились сквозь мебель.
- **Файлы:** `[MODIFY] src/app/main.cpp` (порядок `arrive_refresh` / `floor_entity_half`), `src/game/settle.cpp`.
- **Лестница S33:** `settle` (`L7`), дельта `0/0/0/0`.
- **Ловушки:** Не сломать фоновую ветку `prebuild_finish` и `restore` с диска (`FloorEntityState`).
- **Живой пруф (`--shot`):** `--shot` этажей 4/5/6: `[voploshenie]` 0 тел в воздухе и 0 застрявших в койках/столах, отпечатки `[свет]`/`[место]`/`[запас]` бит-в-бит.
- **`ctest` + Мутация:** `suite_settle` + `suite_persist` зелёные.

---

### ВОЛНА 2: S32 «ВЕЩЬ И НАВЕС» (П1 → П2 → П2б → П2в) + БАРТЕР ЧАСТИЧНЫХ СТОПОК

##### `T-14` — S32 П1 (сим-часть, срезает `U4`): `ItemDrop` (L5), проп своей строки вместо золотого куба, снос `thrownPropId`
- **Линия:** А | **Depends:** `T-08`, `T-09`
- **Цель:** Заменить золотой куб (`kPickupHalf`/`kPickupColor`) на настоящий физический проп из `data/props.csv` по новой колонке `prop` в `data/items.csv` с навесом `ItemDrop` (`L5`), массой `mass_g * count`, и снести `thrownPropId` (брошенная граната = `spawn_pickup` + `ChargeArmed`!).
- **Файлы:** `[NEW] src/game/item_drop.h`, `[MODIFY] data/items.csv`, `tools/gen_item_table.py`, `data/weapons_ranged.csv`, `tools/gen_ranged_table.py`, `src/game/ranged_table.h`, `src/game/loot.h/.cpp`, `src/game/room_supply.cpp`, `src/game/combat.cpp`, `src/game/save.h/.cpp` (`kFloorFileVersion` `11u → 12u`: кватернион лежащей вещи), `src/app/main.cpp`, `tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Точные POD / Сигнатуры:** `ItemDrop` (`8 Б`, `GIGA_ROW_BYTES`, `L5`). `Entity spawn_pickup(...)` вызывает `spawn_prop_from_id` + перекрывает `RigidBody::invMass` от `item.massG * count` + вешает `ItemDrop` + `attach_prop_interact`.
- **Лестница S33:** `item_drop` → `L5`. Ведомость: **`up: -1` (срезан `U4` `room_supply → loot`!), `cycle: -2` (`container` и `room_supply` выходят из цикла!)**.
- **Ловушки:** `thing_census` (`[вещь]`) обязан сохранять закон сохранения вещей при цикле «выбросил → пнул физикой → F5 → F9 → подобрал»! При `destroy_prop` по `ItemDrop` вещь честно уничтожается (граната взрывается через `fill_mat_id=kMatTnt`!).
- **Живой пруф (`--shot`):** Выбросить автомат, бинт и гранату на Хрущах: на скриншоте лежат 3D-пропы (0 золотых кубов!), их можно пнуть и подобрать по `E`, брошенная граната катится и взрывается одной дверью `destroy_prop`.
- **`ctest` + Мутация:** `suite_loot` + `suite_persist` (round-trip v12). Мутация: вернуть `kPickupHalf` мимо `RigidBody` → тест падения и сохранения ориентации вещи падает.

##### `T-15` — S32 П1 (рисующая часть) + стыковка с `И5`: `Renderable::meshId` для лежащих вещей
- **Линия:** А (после `И5` Линии Б: мост `Renderable::meshId`) | **Depends:** `T-14`
- **Цель:** Пробросить номер меша `PropDef::meshId` в поле `Renderable` лежащих вещей, чтобы на полу лежали реальные 3D-модели (оружие, аптечки, консервы, ключи) через единый `PropPass`.
- **Файлы:** `[MODIFY] src/game/prop_system.cpp`, `src/game/loot.cpp`, `src/render/prop_pass.cpp`.
- **Лестница S33:** Без изменений (`0/0/0/0`).
- **Ловушки:** Вещи без авторского `.glb` обязаны чисто падать на примитив-форму из `props.csv` без пустых/невидимых инстансов!
- **Живой пруф (`--shot`):** Скриншот комнаты с 5 разными предметами на полу — каждый виден своим мешем, освещён тем же `PropPass` (шаг 2в), `read_file` PNG чист.
- **`ctest` + Мутация:** Тест `pickup_carries_prop_mesh_id` в `game_test`.

##### `T-16` — S32 П2: Гнездо руки (`grasp`) в `BodyParts` (показ записи сумки, БЕЗ `HandGrasp`!) + свет фонаря из руки
- **Линия:** Б | **Depends:** `T-14`, `T-22` (`Aim`)
- **Цель:** Рисовать вещь в руке ЛЮБОГО тела как сегмент `BodyParts` в гнезде `grasp` (подняв `kMaxBodyParts` 8 → 32 по S28.7, без отдельной ECS-сущности в руке!), перевести свет фонаря (`data/lights.csv`) и переноску груза `CarriedBy` в `body_socket_world` и снести литералы камеры `0.28/0.30/0.10`.
- **Файлы:** `[MODIFY] src/ecs/components.h` (`kMaxBodyParts = 32`), `data/prop_forms.csv`, `src/game/body_pose.h/.cpp`, `src/render/body_instances.cpp`, `src/app/main.cpp` (удалить литералы фонарика камеры, включить фонарь у любого живого тела!).
- **Точные сигнатуры:** `bool body_socket_world(const BodyParts&, std::uint8_t socket, vec3& outPos, quat& outRot)` (`L7`). `body_pose_step` читает `Equipped` + `Inventory` и дописывает сегмент вещи в `BodyParts`; `collect_body_instances` читает **ТОЛЬКО `BodyParts`** (не `Equipped`!).
- **Лестница S33:** `body_pose` (`L7`), стена `render → Equipped` = 0.
- **Ловушки:** Никаких литералов эмиссива фонаря и никаких хардкодных имён «левая/правая» в коде (S28.7)! Проверить кап `PropPass` (`kMaxBodies = 2^17`) на 4096 телах × 9 сегментов.
- **Живой пруф (`--shot`):** Скриншот жителя с автоматом и жителя с включённым фонарём в тёмном подъезде — свет реально идёт из точки кисти!
- **`ctest` + Мутация:** Тест `body_pose_emits_equipped_mesh_and_socket` в `game_test`. Мутация: сломать чтение `Equipped` в `body_pose_step` → тест падает.

##### `T-17` — S32 П2б: Носитель камеры рисуется теми же руками (S28.6)
- **Линия:** Б | **Depends:** `T-16`
- **Цель:** Снять в `collect_body_instances@src/render/body_instances.cpp` пропуск `CameraTag`, скрывая только сегменты `Driver::Sense` (голову), чтобы игрок видел свои руки, ноги и зажатый предмет той же системой `BodyParts → PropPass`.
- **Файлы:** `[MODIFY] src/render/body_instances.cpp`, `src/game/body_pose.cpp`.
- **Ловушки:** **Прямой запрет S28.6:** предплечье ориентируется по общему компоненту `Aim::dir` / `Look` тела, а НЕ по `CameraTag::pitch`! Проверить ближнюю плоскость отсечения камеры (`zNear`), чтобы плечо/торс не клиппили экран.
- **Живой пруф (`--shot`):** Скриншоты от 1-го лица с фонарём, ломом и автоматом (включая взгляд вниз на ноги) — `read_file` PNG без клиппинга камеры и с честной тенью/светом.
- **`ctest` + Мутация:** Тест `camera_body_hides_only_sense_segments` (голова скрыта, руки и предмет присутствуют в инстансах).

##### `T-18` — S32 П2в: Смерть роняет вещь из гнезда `grasp` на пол + сохранение патронов в магазине (Л3)
- **Линия:** А+Б | **Depends:** `T-14`, `T-16`
- **Цель:** При смерти любого тела (`finalize_deaths`) предмет из активного гнезда `Equipped` выпадает настоящим пропом (`spawn_pickup`) из точки `body_socket_world` с импульсом скорости кисти, а патроны `GunHand::magCount` не сгорают бесследно.
- **Файлы:** `[MODIFY] src/game/combat.cpp`, `src/game/loot.cpp`.
- **Лестница S33:** `combat` (`L7`), `0/0/0/0`.
- **Ловушки:** Удалять предмет из `Inventory` ПЕРЕД копированием сумки в `Container` трупа (иначе автомат окажется И на полу, И в трупе — дюп поймает `thing_census`!).
- **Живой пруф (`--shot`):** Убить вооружённого жителя на Хрущах: автомат падает рядом на пол пропом, патроны в магазине целы, `[вещь]` сумма до и после смерти сохранена 1:1.
- **`ctest` + Мутация:** `suite_loot` (`hand_drop_on_death` + `mag_preserved_on_death` + `thing_census`). Мутация: не удалить слот из `Inventory` → тест закона сохранения вещей немедленно падает.

##### `T-19` — `[СОГЛАСОВАТЬ ФОРМУ С ВЛАДЕЛЬЦЕМ ДО КОДА]` Бартер частичных стопок (`BarterOffer` 128 Б POD + `DealSide` S14.2)
- **Линия:** А | **Depends:** `T-08`, `T-14`
- **Цель:** Заменить битовую маску `uint64_t` в бартере на точное количество `uint16_t qty[kInvSlots]` (`BarterOffer`, 128 Б POD) и мульти-контейнерную сторону `DealSide` (S14.2), плюс удобный UX `±1 / Half / All` в `inventory_ui.h`.
- **Файлы:** `[MODIFY] src/game/barter.h/.cpp`, `src/render/inventory_ui.h`, `src/app/main.cpp`, `tests/suite_barter.inl`.
- **Точные POD / Сигнатуры:** `BarterOffer` (`GIGA_ROW_BYTES(..., 128)`), `DealSide` (`kMaxDealContainers = 4`), `barter_preview` / `barter_commit` атомарно на копиях.
- **Лестница S33:** `barter` (`L7`), `0/0/0/0`.
- **Ловушки:** Защита от продажи последней надетой единицы, сохранение `slot.condition`, сдача из незамаркированных рублей, откат при переполнении 64/64 слотов, `ItemTransferred` в `EventBus` при торговле со склада.
- **Живой пруф (`--shot` / ручной стенд):** Продать ровно 5 из 30 патронов торговцу → осталось 25, деньги/сдача точны, `[вещь]` 1:1.
- **`ctest` + Мутация:** `suite_barter` (частичные стопки, износ, переполнение, откат). Мутация: убрать проверку `qty > slot.count` → тест эксплойта дюпа падает.

---

### ВОЛНА 3: ЭПИК S29 «ДЕЙСТВИЕ → ЭФФЕКТ» + ШУТЕР (Ш2б, Ш5, Ш1+Ш3, Ш6) + ФРАКЦИЯ ИГРОКА (S19)

##### `T-20` — S29 Фаза 1: Таблица `data/effects.csv` (28 строк) + генератор `tools/gen_effect_table.py`
- **Линия:** Б | **Depends:** `T-06`
- **Цель:** Создать data-driven таблицу всех 28 эффектов строго на реальных словарях `DamageChannel` (6 каналов), `Needs` (`food/water/sleep/pee/poo`) и `data/verbs.csv` (20 глаголов).
- **Файлы:** `[NEW] data/effects.csv`, `[NEW] tools/gen_effect_table.py`, `[NEW] src/game/effect_table.h/.cpp`, `[MODIFY] tools/check_source_rules.cmake`, `tools/check_csv_columns.cmake`, `tools/ladder_rungs.txt`.
- **Точные POD / Сигнатуры:** `EffectDef` (`GIGA_ROW_BYTES`, целочисленный E3/мс), параллельный `kEffectNamesRu[]` для UI без указателей в POD.
- **Лестница S33:** `effect_table` → `T`. Дельта: `0/0/0/0`.
- **Ловушки:** Генератор обязан валидировать ссылки `gate_item` по `data/items.csv`, `channel` по 6 реальным каналам `DamageChannel`, `capability_verb` по `data/verbs.csv` на этапе сборки!
- **Живой пруф (`--shot`):** Старт бинаря печатает `[effects] loaded 28 defs`.
- **`ctest` + Мутация:** `ctest source_rules` + `tables_fresh` + `csv_columns`. Мутация: вписать несуществующий глагол в `effects.csv` → генератор падает с ошибкой.

##### `T-21` — S29 Фаза 2: `ActorEffects` (400 Б POD), `effects_step`, `apply_heal`/`apply_effect`, интеграция в `body_pace` и сейв v32
- **Линия:** Б (сейв-версия согласуется с Линией А) | **Depends:** `T-20`
- **Цель:** Посадить единый носитель эффектов `ActorEffects` на ЛЮБОЕ тело (`NpcRef`, `MobRef`, носитель камеры), перевести `actions.csv` на эффекты, завести множители в `body_pace` (`Climb::pace`), и поднять `kSaveVersion` `31u → 32u` (с `EffectSlotSnap` + `simTick`, без миграции v31!).
- **Файлы:** `[NEW] src/game/effects.h/.cpp`, `[MODIFY] data/actions.csv`, `tools/gen_action_table.py`, `src/game/encumbrance.h/.cpp`, `src/game/combat.cpp`, `src/game/save.h/.cpp`, `src/app/main.cpp`, `tools/ladder_rungs.txt`.
- **Точные POD / Сигнатуры:** `EffectSlot` (24 Б), `ActorEffects` (400 Б, крепится лениво!), `EffectSlotSnap` (12 Б) — все под `GIGA_ROW_BYTES`; окно проверяется `tick - startTick < durTicks` (0 декрементов!). При `bleed_heavy` пролив 1 атома `kMatBlood` через `pour_matter` / пятно `StainField`.
- **Лестница S33:** `effects` → `L7`.
- **Ловушки:** При `Dead` снимать эффекты без рекурсивного `apply_damage`; `govnyak_boost` по окончании вешает `govnyak_debt`; `bandage_patch` снимает слоты `bleed_*`.
- **Живой пруф (`--shot`):** В живом прогоне паутина Паупсины реально замедляет и жителя, и игрока (`[темп]`); бинт снимает кровотечение; F5/F9 сохраняет остаток эффектов и `simTick`.
- **`ctest` + Мутация:** Новый `suite_effects` + обновлённый `suite_saveload` v32. Мутация: сломать `body_pace` множитель от `ActorEffects` → тест замедления жителя падает.

##### `T-22` — S29 Фаза 3: Полный снос легаси `StatusSet`, `Slowed`, `data/status.csv` и `use_best_heal`
- **Линия:** Б | **Depends:** `T-21`
- **Цель:** Вырезать второй словарь статусов игрока целиком, оставив `ActorEffects` единственным законом состояний во всём дереве.
- **Файлы:** `[DELETE] src/game/status.{h,cpp}`, `src/game/status_table.cpp`, `data/status.csv`, `tools/gen_status_table.py`, `[MODIFY] src/game/combat.{h,cpp}`, `src/game/loot.{h,cpp}`, `src/game/save.{h,cpp}`, `src/app/main.cpp`, `tools/ladder_rungs.txt`, `tools/check_source_rules.cmake`.
- **Лестница S33:** Удаление `status`/`status_table` из `ladder_rungs.txt`; отрицательный `git diff`!
- **Ловушки:** Проверить грепом по всему `src/` и `tests/`, что не осталось ни одного следа `StatusSet`, `playerStatus`, `Slowed`, `use_best_heal`.
- **Живой пруф (`--shot`):** Скриншот HUD эффектов на игроке (кровотечение/паутина/аптечка через `serve_start`), 0 регрессий на Хрущах.
- **`ctest` + Мутация:** Все 13/13 сюитов зелёные (`source_rules` и `tables_fresh` чисты).

##### `T-23` — Шутер Ш2б: Заявка прицела `Aim` (20 Б POD) + единый изотропный `body_eye_pos` + ранги `SteerRank`
- **Линия:** Б | **Depends:** `T-21`
- **Цель:** Дать любому телу честный 3D-прицел `Aim` и единую точку глаз `body_eye_pos` вдоль `-regime_down`, отвязав стрельбу и ориентацию рук от `CameraTag`.
- **Файлы:** `[NEW] src/game/aim.h`, `[MODIFY] src/game/look.{h,cpp}`, `src/game/guide.{h,cpp}`, `src/game/combat.cpp`, `src/app/main.cpp`, `tools/ladder_rungs.txt`.
- **Точные POD / Сигнатуры:** `Aim` (`GIGA_ROW_BYTES(..., 20)`), `vec3 body_eye_pos(const Transform&, const AABB&, GravityRegime)`.
- **Лестница S33:** `aim` → `L7`.
- **Ловушки:** Никакого `+Z` хардкода — строго `-regime_down(world.gravity())`! При `GravityRegime::PosZ` (потолочная гравитация) глаза смещаются к `-Z`.
- **Живой пруф (`--shot`):** Выстрелы игрока на обычной и перевёрнутой гравитации летят строго из `body_eye_pos` по `Aim::dir`.
- **`ctest` + Мутация:** Тест `aim_eye_isotropic_all_regimes` в `game_test`. Мутация: зашить `{0,0,1}` → тест на `PosZ`/`PosX` падает.

##### `T-24` — Шутер Ш5: Зоны и опорные укрытия модуля Блейма (`blame_module.cpp`)
- **Линия:** Б (координация с Линией А по `floors/blame/`) | **Depends:** `T-23`
- **Цель:** Объявить зоны `FloorRooms` и опорные якоря `RoomTargetAnchor` на карнизах/галереях Блейма, чтобы стрелки маневрировали и держали укрытия без падений в пропасть.
- **Файлы:** `[MODIFY] src/game/floors/blame/blame_module.cpp`, `src/game/room_anchors.cpp`.
- **Лестница S33:** `floors/blame` (`M`), `0/0/0/0`.
- **Ловушки:** `FloorRooms::overlapCells == 0`, `refused == 0`, `[voploshenie]` на Блейме — `0` тел в воздухе!
- **Живой пруф (`--shot`):** `--shot` этажа Блейма: `[voploshenie] в воздухе 0`, жители свободно ходят между галереями без падений.
- **`ctest` + Мутация:** `suite_rooms_object` + `suite_settle` на Блейме. Мутация: сдвинуть `RoomBox` в пустоту → тест опоры падает.

##### `T-25` — `[СОГЛАСОВАТЬ С ВЛАДЕЛЬЦЕМ ДО КОДА]` Фракция игрока (`Faction::Player`, S19) + срез `U5`/`U6` (`HostilityMask`, `faction → 0`!)
- **Линия:** Б | **Depends:** `T-10`, `T-23`
- **Цель:** Решить вопрос формы с владельцем (`NEXT_SESSION.md:77-79`), заменить одиночный флаг `is_player` на 6-ю фракцию `Faction::Player`, ввести слот `LastAttacker` (S27.17 п.4) и спустить из `L8` вниз битовую маску врагов `HostilityMask`, **обнулив `U5`, `U6` и все оставшиеся строки `faction` (`14 → 0`)!**
- **Файлы:** `[NEW] src/game/hostility_mask.h`, `[MODIFY] src/game/faction.{h,cpp}`, `src/game/faction_relations.{h,cpp}`, `src/game/perceive.{h,cpp}`, `src/game/sight_probe.h`, `src/game/prey.h`, `src/game/conversation.{h,cpp}`, `src/game/save.{h,cpp}`, `src/app/main.cpp`, `tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Точные POD / Сигнатуры:** `Faction::Player = 5` (`kFactionCount = 6`, `kRelFactionCount = 6`; проверить, что `kBaseFactionMatrix` держит диагональ `+100` у всех включая `Wild ↔ Wild = +100`!). `struct HostilityMask { std::uint8_t rowMask[8] = {}; };` (`GIGA_ROW_BYTES(..., 8)`, класс `T`). `struct LastAttacker { Entity who = entt::null; std::uint64_t tick = 0; };` (`L7`, S27.17 п.4: гаснет со сменой этажа, свидетели не заражаются!). Найм напарника через диалог + сделку `BarterOffer` → `pool.set_faction(ally, Faction::Player)` (без прямых правок матрицы мимо свидетеля!).
- **Лестница S33:** `hostility_mask` → `T`. Ведомость: **`up: -2` (срезаны U5/U6 → `up=0` после T-14!), `faction: 6 → 0`, `cycle: -1` (`faction_relations` выходит из цикла!)**.
- **Ловушки:** Синхронизировать `HostilityMask` при КАЖДОМ `add_mutual`, `reset` и `load_run`!
- **Живой пруф (`--shot`):** Наёмный житель на Хрущах числится в `Faction::Player`, не атакует игрока, атакует врагов игрока; при ударе игрока по нему — `LastAttacker` + выход из фракции и ответная атака.
- **`ctest` + Мутация:** `ctest ladder` (`faction=0`), `suite_factions` (6×6 матрица, найм, предательство). Мутация: пропустить синхронизацию `HostilityMask` → тест вражды в `perceive` падает.

##### `T-26` — Шутер Ш1 + Ш3: Жители реально целятся, стреляют, перезаряжаются и наживают опыт (О1–О5 оживают!)
- **Линия:** Б | **Depends:** `T-23`, `T-24`, `T-25`
- **Цель:** Включить `ai_combat_step` для вооружённых жителей: обнаружение по `HostilityMask` + `LastAttacker`, проверка LOS через `sub_march@world/los.h`, защита от дружественного огня (стрейф при союзнике в конусе), стрельба через общую `ranged_step`, честная перезарядка из `Inventory`, бегство при пустом БК.
- **Файлы:** `[NEW] src/game/ai_combat.{h,cpp}`, `[MODIFY] src/game/perceive.{h,cpp}`, `src/game/combat.cpp`, `src/app/main.cpp`, `tools/ladder_rungs.txt`.
- **Точные сигнатуры:** `void ai_combat_step(Registry&, const World&, const NpcPool&, const HostilityMask&, LayerId, std::uint64_t simTick, float dt)`.
- **Лестница S33:** `ai_combat` → `L7`.
- **Ловушки:** Стаггер `sub_march` (4–8 тиков) только для тел, уже имеющих кандидата-врага в радиусе! Житель тратит РЕАЛЬНЫЕ патроны из `Inventory` (никаких бесконечных магазинов!).
- **Живой пруф (`--shot`):** 60-секундный `--shot` на Хрущах и Блейме: в логе реальные выстрелы от `NpcRef`, падение патронов в сумках, реальные убийства и **`[rpg] нажили опыт K > 0`** у жителей (впервые в истории дерева!).
- **`ctest` + Мутация:** Новый `suite_shooter_ai` (стрельба, расход патронов, блокировка дружественного огня, бегство без патронов). Мутация: занулить `Aim::firing` → тест перестрелки падает.

##### `T-27` — Шутер Ш6: Ближний бой (`melee_step`) и бросок (`throw_step`) для ЛЮБОГО тела + `kVerbStrike`
- **Линия:** Б | **Depends:** `T-23`, `T-26`
- **Цель:** Снять ограничение «кулак игрока бьёт только `MobRef` и проходит сквозь жителя»: обобщить `melee_step` и `throw_step` на любое тело, проверять попадание по `NpcRef` + `MobRef` + стене (`sub_march`), публиковать `kVerbStrike` через `deed_publish` и писать `LastAttacker`!
- **Файлы:** `[MODIFY] src/game/combat.{h,cpp}`, `src/app/main.cpp`.
- **Точные сигнатуры:** `void melee_step(...)`, `void throw_step(...)` без `CameraTag` фильтра; при попадании в жителя — урон + `LastAttacker` + `deed_publish(..., kVerbStrike, ...)`.
- **Лестница S33:** `combat` (`L7`), `0/0/0/0`.
- **Ловушки:** Проверка стены `sub_march` обязана идти ДО или в сравнении дистанции с телом — нельзя бить жителя сквозь закрытую дверь или бетонную стену!
- **Живой пруф (`--shot` / стенд):** Удар кулаком/ломом по жителю на Хрущах снижает его HP (не карвит стену за ним!), житель отвечает ударом или выстрелом, свидетель фиксирует `kVerbStrike`.
- **`ctest` + Мутация:** Тест `melee_hits_npc_and_respects_wall` в `game_test`. Мутация: вернуть `view<MobRef>` → тест удара по жителю падает.
