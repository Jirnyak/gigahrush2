# GIGAHRUSH 2 — МАСТЕР-ПЛАН БЭКЕНДА, ЯДРА И СИСТЕМ СИМУЛЯЦИИ

> **Статус документа и иерархия авторитетов (§89.1 п.11):**  
> Единственной конституцией замысла остаётся [CANON.md](../CANON.md) (S1–S33), единственной верифицированной картой реального кода — [SKELETON.md](../SKELETON.md), а политикой выпуска — [AGENTS.md](../AGENTS.md) и [problems.md](../problems.md) §90. Настоящий документ **не является** второй конституцией над каноном: это комплексный инженерный и системный мастер-план доведения ядра, симуляции, боя, ИИ и архитектуры GigaHrush 2 до релиза раннего доступа (и далее на 100+ часов эмерджентной игры), снятый с реального дерева на **2026-12-01, HEAD `a68a2492`**.
>
> **Конвенции обозначений (Закон №0 / Ноль галлюцинаций):**
> - Существующие символы и файлы указаны в форме `symbol@path` и проверены по реальному дереву `a68a2492`.
> - Любые проектируемые новые файлы, структуры, функции и колонки явно помечены маркером **`[NEW]`**.
> - Любые изменяемые существующие файлы, структуры и функции явно помечены маркером **`[MODIFY]`**.
> - Все инженерные контракты строго соблюдают законы движка: **C++23**, **`-fno-exceptions -fno-rtti`**, **0 `virtual`**, **0 аллокаций в тике 125 Гц**, **POD-строки с `GIGA_ROW` / `GIGA_ROW_BYTES`**, **капы степеней двойки `GIGA_PO2`**, **изотропный тор `wrap_macro`/`wrap_delta3` + `GravityFrame`**, **ацикличность Лестницы S33**.

---

## ОГЛАВЛЕНИЕ

1. [Хирургический аудит глобальных косяков на 2026-12-01 (HEAD `a68a2492`)](#1-хирургический-аудит-глобальных-косяков-на-2026-12-01-head-a68a2492)
2. [Замыкание Лестницы S33 (от `up=9, cycle=30, faction=14` к `0/0/0`)](#2-замыкание-лестницы-s33-от-up9-cycle30-faction14-к-000)
3. [Эпик S32 «Вещь и навес» (П0 → П4 → П1 → П2 → П2б → П2в) и бартер частичных стопок](#3-эпик-s32-вещь-и-навес-п0--п4--п1--п2--п2б--п2в-и-бартер-частичных-стопок)
4. [Эпик S29 «Действие → Эффект», Шутер (Ш3, Ш2б, Ш5, Ш6) и Фракция игрока (S19)](#4-эпик-s29-действие--эффект-шутер-ш3-ш2б-ш5-ш6-и-фракция-игрока-s19)
5. [Живой ИИ, эмерджентный социум (S13 / S19 / S21 / S30) и Холодный миллион (S6)](#5-живой-ии-эмерджентный-социум-s13--s19--s21--s30-и-холодный-миллион-s6)
6. [Лифт-лимб 2×2 (`CabinManifest`), физика трупов (§64), порог разрушения (`carve_roll`), GPU-аллокатор страниц (S16.9) и Самосбор-директор](#6-лифт-лимб-22-cabinmanifest-физика-трупов-64-порог-разрушения-carve_roll-gpu-аллокатор-страниц-s169-и-самосбор-директор)
7. [Психологические хуки геймплея через системы (как механики рождают эмоции и 100+ часов игры)](#7-психологические-хуки-геймплея-через-системы-как-механики-рождают-эмоции-и-100-часов-игры)
8. [Декомпозиция `main.cpp` (12 825 строк) и пошаговый мастер-план нарядов (40 атомарных тикетов)](#8-декомпозиция-maincpp-12-825-строк-и-пошаговый-мастер-план-нарядов-40-атомарных-тикетов)

---

## 1. ХИРУРГИЧЕСКИЙ АУДИТ ГЛОБАЛЬНЫХ КОСЯКОВ НА 2026-12-01 (HEAD `a68a2492`)

### 1.1. Базовая точка отсчёта и честная ревизия: ЧТО УЖЕ ПОБЕЖДЕНО

Предыдущие попытки аудита (`45abda50`, разобранный в `problems.md` §89.5) страдали от хронического дефекта — переписывания устаревших диагнозов начала ноября без сверки с живым кодом. На **HEAD `a68a2492` (2026-12-01)** дерево находится в радикально более зрелом состоянии (**ctest 13/13**, `game_test` **252 060** проверок, `world_test` **16 223**, `medium_test` **3 033**, `verlet_test` **125**, `audit_findings` **1 461**, `e2e_test` **1 496**, `row_law` **35/35**, `csv_columns` **5/17 (`columns=102`)**, `wired` **`deferred=3`**, `ladder` **PASS**, `doc_refs` **PASS**).

Ниже — **подтверждённые закрытые победы** (которые НЕ нужно «чинить заново» и нельзя ломать при новых правках):

| Подсистема | Что уже решено в коде (HEAD `a68a2492`) | Ключевые коммиты / адреса |
|---|---|---|
| **Лестница S33 — стена и первые 12 срезов** | Внедрён 13-й ctest `ladder` (`tools/check_ladder.cmake`), манифест 111 модулей (`tools/ladder_rungs.txt`) и тающая ведомость (`tools/ladder_ledger.txt`). Стена каталогов `core < world < ecs < sim < game < {audio,input,render} < app` = **0 нарушений** на 316 файлах. Срезаны `up` **31 → 9**, `cycle` **42 → 30** (вынесены `deed`, `charge`, `damage_channel`, `prey`, `ranged_pick`, `prop_verb`, `door_crowd`, `floor_standable` в `world/surface.h`, проёмы в `room.h`/`fast_travel.h`). | `6b9bc876`..`ada18dea`, `tools/check_ladder.cmake` |
| **Вещь и навес S32 — старт П0 + П4 шаг 0** | Посажен живой прибор `[вещь]` (`thing_census@src/game/loot.h`, 1250 тиков); общие сеялки постановки (`seed_wall_interactables`, `seed_floor_standing_devices`, `seed_ceiling_lights`) вынесены из `prop_system` (L4) в модуль сборщика `floor_dress` (M). | `2b8abfc7`, `87a08197`, `src/game/floor_dress.{h,cpp}` |
| **Анкета записи, Опыт О1/О2/О4а/О5, Мир-актор** | `RpgStats` стал LIVE-колонкой пула (`rpg_@src/game/npc_pool.h`), здоровье рождается по листу (`give_sheet`), `embody`/`fold_back` и сейв **v31** везут лист у всех тел. Опыт приходит данными из `mobs.csv`/`verbs.csv` через единого читателя `deed_xp_step@src/game/xp.h`. `kWorldActor@src/game/combat.h` снял абсурд «житель убил сам себя при падении». Богатство (`record_wealth@src/game/loot_roll.h`) стало отдельной осью, `[rank]` (`rank_census@src/game/xp.h`) работает. | `25d91d66`, `c01ae2b0`, `src/game/xp.h`, `src/game/loot_roll.h` |
| **Походка S30 и темп `Climb::pace`** | Шаг `kWalkSpeedMps = 1.35` и бег `kRunSpeedMps = 6.0` едины для всех людей; Shift расходует воду (`kRunWaterPerSec = 0.24/с`), три хардкода особой скорости игрока снесены. `body_pace@src/game/encumbrance.h` (нужды × ноша × ловкость) пишет `Climb::pace` КАЖДОМУ телу. Сторож края имеет запас `kEdgeReachM`. | `733cfff6`, `src/game/encumbrance.h`, `src/game/guide.h` |
| **Шутер — Ш2 + Л1** | Единая дверь стрельбы `ranged_step@src/game/combat.h` + `HandTrigger` (тик полем) и честный расход патронов для любого тела; генератор снаряжения `loot_roll` + `data/loadouts.csv` (дикие 26/60 и ликвидаторы 8/47 уже ходят со стволами и магазинами). | `ae3fc767`, `27aecff5`, `data/loadouts.csv` |
| **Порог карва S16.5 (усталость)** | **Уже исполнено 2026-11-29:** `carve_roll@src/world/destruct.cpp` имеет предел выносливости 1/4 (`kCarveEnduranceInv`): сила у атома ниже 1/4 его твёрдости не снимает ничего. Отдельная колонка `contact_area_cm2` отклонена владельцем ради универсальности. | `CANON.md` S16.5, `problems.md` §89.5, `src/world/destruct.cpp` |
| **Физика трупов §64а/б + Пузырь F1** | Самостолкновение сегментов одной суставной цепи вылечено (`RigidBody::chain`, 256/256 тел спят при шаге ≥1.0 м); спящие линки пропускаются (`linksSolved == 0`, ×17 ускорение); пузырь F1 (`min(N=128, R=64 м)`) вынимает дальние трупы из солвера без конверсии в проп. | `problems.md` §64а/§64б, `src/sim/presence.h`, `src/sim/rigid.cpp` |
| **Пул зеркала по спросу (§89.5 п.4)** | Статичный 2 ГиБ кусок VRAM заменён на `fit_pool_@src/render/voxel_mirror.cpp` (степень двойки по спросу, рост ×2 с GPU-копией, 64 МиБ на хрущах, 1024 МиБ на падике). | `problems.md` §89.5, `src/render/voxel_mirror.cpp` |
| **Единый проход мешей тел и пропов (S28.8)** | `BodyPass`/`body.vert` снесены (`52afa10b`), тела (7 частей) и пропы идут через один `PropPass` + `GpuCullPass`. | `SKELETON.md` I.3, `src/render/prop_pass.h` |
| **Двухуровневая таблица зон `ZoneDist`** | Квадратичная 414.5 МиБ матрица заменена секторной `ZoneDist` (`<= 2.0 MiB`, весь `ZoneNav <= 48.0 MiB`). | `src/game/zone_nav.h`, `tests/suite_budgets.inl` |

---

### 1.2. Матрица 15 ГЛОБАЛЬНЫХ системных тромбов (живых на HEAD `a68a2492`)

Ниже перечислены **все реальные системные блокеры**, отделяющие текущий `a68a2492` от живой, пугающей, непредсказуемой 100-часовой системной песочницы-хоррора и готового раннего доступа в Steam.

| # | Тромб (Системный дефект) | Точные адреса в коде (`a68a2492`) | Симптом в игре и масштаб ущерба | Канон / План | Приоритет |
|---|---|---|---|---|---|
| **T1** | **Остаток Лестницы S33: `up=9, cycle=30, faction=14`** | `tools/ladder_ledger.txt` (9 `up`, 30 `cycle`, 14 `faction`) | 25 модулей L4–L8 и 5 модулей сборщика скованы в 2 гигантских SCC-клубка. Любая правка боя, восприятия или пропов тянет перекомпиляцию трети `giga_game` и плодит обходы слоёв. Порядок генерации этажа нарушает S33 п.10 (тела ставятся раньше пропов). | CANON S33, `ladder.md` | **P0 (Фундамент)** |
| **T2** | **Нестреляющие жители (Ш3) и слепой прицел (Ш2б)** | `src/game/ai.cpp`, `src/game/combat.cpp`, `src/game/look.h`, `src/game/faction_relations.cpp` | У 26/60 диких и 8/47 ликвидаторов уже есть стволы и магазины, но **никто из ИИ не жмёт спуск** (`HandTrigger` пишет только игрок). За 130 с живого прогона жители набирают **0 XP**. Нет заявки прицела `Aim` с вертикалью, нет одного глаза (`eyeOffset` vs `kEyeLiftM`), нет боя как суммы S13.2. | CANON S25.11, `shooter.md` | **P0 (Геймплей)** |
| **T3** | **Кулак проходит сквозь жителя (Ш6) + особые пути игрока (S7)** | `player_melee_step@src/game/combat.cpp`, `player_throw_step@src/game/combat.cpp`, `main.cpp` | Ближний удар итерирует только `view<MobRef>`: кулак/лом бьёт стену СКВОЗЬ стоящего перед игроком жителя и не публикует деяние `strike`! Ещё 10+ мест особого игрока (приоритет игрока в пуле и аггро мобов, `playerStatus` только у камеры, отсутствие позы игрока, прижатие толпы к 50% HP во вражде). | CANON S7, S27.17 п.7, `shooter.md` Ш6 | **P0 (Геймплей)** |
| **T4** | **Одиночный флаг `is_player` вместо фракции игрока (S19)** | `rel_row@src/game/faction_relations.cpp`, `src/game/faction.h`, `src/game/perceive.cpp` | В `Faction` 5 обществ, а 6-я строка матрицы прибита флагом `is_player`: **невозможно иметь ни одного союзника, наёмника или члена своей фракции**. Строка `kMobVsFaction[5]` недостижима, `reset_player_row_col` мёртв. | CANON S19 (2026-12-01), S33 | **P0 (Социум/Бой)** |
| **T5** | **Нет единой системы «Действие → Эффект» (S29)** | `src/game/status.{h,cpp}`, `data/status.csv`, `playerStatus@src/app/main.cpp`, `use_best_heal@src/game/loot.h` | Статусы (`StatusSet` / `Slowed` / кап паутины) существуют **ТОЛЬКО у носителя камеры** — житель не получает замедления от паутины, отравления, кровотечения, контузии или стимуляторов. Аптечка (`use_best_heal`) мгновенна мимо `Acting`/`serve_start`. В коде 10 разрозненных путей влияния на актора. | CANON S29, S22.8, `effects.md` | **P0 (Выживание/RPG)** |
| **T6** | **Недозавершённая «Вещь и навес» (S32 П1–П4) и мёртвый бартер стопок** | `spawn_pickup@src/game/loot.cpp`, `prop_system.cpp`, `props.csv`, `barter_commit@src/game/barter.h` | Предмет на полу — золотой куб мимо `PropPass` и физики (`Pickup` без твердотела); брошенный предмет имеет другую сущность (`thrownPropId`); вещь в руке не рисуется в `grasp`; `props.csv` мешает модель со смыслом мебели/света/заряда; **бартер (`u64` маска)** двигает стопку 100 патронов только целиком — нельзя отдать 10 штук! | CANON S32, `items-as-props.md`, `NEXT_SESSION.md` | **P0 (Мир/Экономика)** |
| **T7** | **Раздвоенный ИИ, 9 мёртвых полей `Perception` и паралич разнообразия** | `score_intents@src/game/ai.cpp` (13 полиномов), `place_pick@src/game/place.cpp`, `serve.cpp` | Два решателя над одними входами: 13 рукописных полиномов (`Intent*`) против суммы `place_interest` (`verbs.csv`). 9 из 27 полей `Perception` без писателя (`cornered`, `inShelter`, `fire`, `fog`, `factionAssaultTarget` и др.). Жители не лечатся аптечками, не торгуют/не крафтят, не баррикадируют двери, 3 из 6 слагаемых предложения комнаты (СРЕДА/ФОРМА/НАРОД) отсутствуют, `RoomRecord::rep` — колонка-сирота без читателя. Нет ИИ-модулей профессий (S27.8). | CANON S13, S13bis, S27.8, `01_ALIFE_AND_UTILITY_AI.md` | **P1 (Живой мир)** |
| **T8** | **Одиночный перенос в лифте (нет `CabinManifest`) + 3-я копия прибытия** | `ride_elevator@src/game/elevator.cpp`, `unload@src/game/floor_stream.cpp`, `shotRide@src/app/main.cpp` | В лифте едет ТОЛЬКО тело с камерой! Попутчик-житель сворачивается в покинутый этаж, ворвавшийся монстр стирается метлой слоя, брошенный в кабине ящик/труп/граната уезжают в дамп старого этажа. Нарушает S9/S27.12. Нет «псевдолифта»/аварийных остановок. `shotRide` в `main.cpp` дублирует `arrive_after_ride`. | CANON S9, S27.12, S27.17 п.5, `16_ELEVATORS_AND_FLOOR_STREAMING.md` | **P1 (Атмосфера/Ядро)** |
| **T9** | **Инфляция страниц пула сред — аллокатор страниц всё ещё на CPU (S16.9 / §76)** | `open_frontier@src/render/gpu_medium_pass.cpp`, `SubField::ensure_page@src/world/subfield.h` | Хотя `fit_pool_` убрал стартовые 2 ГиБ VRAM, фронтир `R=6` продолжает монотонно раскрывать **~1000 пустых страниц/с (~1 МБ/с)** и никогда их не схлопывает на лету (до следующего входа на этаж). Окно ридбека `kRbSlotCap = 8192` переполняется при обвалах (§76.6), рождая «зависший рабл» и замедляя входы до 1.5–4 с. | CANON S16.9, `problems.md` §76, `next-session-prompt.md` | **P1 (Перф/Долгоживучесть)** |
| **T10** | **Незамкнутый Самосбор-директор, `playerSheltered = false` и мёртвый `PowerGridState`** | `src/game/samosbor.{h,cpp}`, `src/app/main.cpp`, `src/game/prop_system.h` | Самосбор работает как таймер-давление без волн перестройки геометрии (S27.10), без модулей-архетипов, без честного flood-fill проверки герметичности комнаты (`playerSheltered = false` зашито!) и без щитка как полноценного дерева нагрузки/аварий (`powergrid.md`). Печать не бьёт всех тел одинаково без спец-веток. | CANON S15.4, S16.5, S27.9, S27.10, `06_SAMOSBOR_AND_CRISIS.md` | **P1 (Кульминация)** |
| **T11** | **Сломанный календарь Макросима (`daysPerTick=7`) и разрыв с Холодным миллионом** | `src/game/macro_sim.{h,cpp}`, `src/core/watch.h`, `src/app/main.cpp` | `kMacroPeriodTicks = 250` (не `2^n`), `daysPerTick = 7` (год пролетает за 104 с игры!). `simTick` не сохраняется в сейв (`watch` сбрасывается при загрузке!). Мобы не живут числами в макропопе (S27.6), нет О3 (фонового опыта и переездов), нет О4б (уровень рождения данными вместо `1 + r%10`). | CANON S6, S15, S27.6, S27.14, S27.18 | **P1 (Мир/Масштаб)** |
| **T12** | **Остаток физики §64: хвост плотной кучи, нет статики (§64в) и расхождение `ZoneFlow` капа** | `src/sim/rigid.cpp`, `src/game/zone_nav.h` | (а) При плотном навале (шаг 0.7 м) 64 из 256 сегментов трупов не засыпают из-за жёсткого дистанционного сустава; (б) статического трения нет (§64в: ящик на 25° едет с одинаковой скоростью на щебне и бетоне); (в) в `zone_nav.h:317` остался отвергнутый §89.4 кап `kZoneFlowMaxPlanes = 16u` + `std::lower_bound`; (г) `kMaxBodyParts = 8` вместо канонических 32 (S28.7) и нет поатомного попадания S31. | CANON S28.7, S31, `problems.md` §64в, §89.4 | **P2 (Физика/Точность)** |
| **T13** | **Монолит `src/app/main.cpp` — 12 825 строк** | `src/app/main.cpp` (вырос с 7 992 в сентябре до **12 825 строк**!) | Весь цикл игры, лифт-машина (в 3 копиях!), консоль, HUD-верстка, ввод, пауза, F5/F9, оркестрация тиков, аудио-мост и рендер-координация свалены в один `.cpp`. Инкрементальная пересборка ~10–15 с на любую правку, невозможно тестировать лифт-машину и цикл входа в `ctest`, конфликты при параллельной работе. | `Docs/specs/07_MAINCPP_DECOMPOSITION.md` | **P2 (Поддерживаемость)** |
| **T14** | **Два рассинхрона ядра: неиспользуемый `EventBus` (5/9 типов), `actor` шума, усечение `room_at_pos` и локализация S27.4** | `src/game/event_bus.h`, `src/game/noise.h`, `src/game/room.h`, `src/game/save.cpp` | `NoiseField` мешает `NpcId` и `entt::entity` в одном `u32 actor` (моб глух к топоту совпавшего ID!); `room_at_pos` усекает отрицательные метры к нулю (вещи у шва тора улетают в неверную комнату); нет единой двери локализации ru/en (S27.4); генератор оставляет 186 216 неподвижных атомов без бита маски, которые стирает сейв (S16.10). | CANON S16.10, S23, S27.4, `SKELETON.md` IX.4 | **P2 (Чистота)** |
| **T15** | **Задания-предикаты (О6) и незамкнутые производители опыта О2** | `src/game/xp.h`, `src/game/chronicle.h`, `data/verbs.csv` | `deed_xp_step` работает, но цена XP ненулевая только у `kill`. Подбор, бартер, крафт, лечение, вскрытие не публикуют деяний с XP. Снесённые старые квесты (`quest.h`) ещё не заменены каноническим О6: «задание = предикат над летописью `Chronicle` + оплата сделкой S14.2». | CANON S21, `verbs-xp.md` О2/О6 | **P2 (Прогрессия/100ч)** |

> **Примечание о `carve_roll` (проверка факта против ложного диагноза):**  
> В отличие от старых списков долгов, **порог карва (`kCarveEnduranceInv = 1/4`) уже реализован 2026-11-29** (CANON S16.5). Что реально осталось сделать в разрушаемости (см. Раздел 6.4): (1) честный расчёт передаваемой энергии от ударов/взрывов/снарядов через физический импульс и контактную площадь (производную от радиуса/габарита снаряда или оружия БЕЗ введения новой «хардкодной» колонки в `items.csv`, чтобы соблюсти запрет S16.5), и (2) масштабируемое структурное обрушение плит + починка 186 216 немаскированных атомов генератора.

---

## 2. ЗАМЫКАНИЕ ЛЕСТНИЦЫ S33 (ОТ `up=9, cycle=30, faction=14` К `0/0/0`)

### 2.1. Топология закона и текущие метрики (`tools/check_ladder.cmake`)

Закон S33 (`CANON.md:4111-4195`) делит весь `src/game` (111 модулей в `tools/ladder_rungs.txt` + модули `floors/*`) на строгий ациклический граф:

```mermaid
flowchart BT
    L0["L0 КАРКАС (floor_registry, fast_travel)"]
    L1["L1 МАТЕРИЯ (geom_writer)"]
    L2["L2 ПОЛЯ + ОБЪЯВЛЕНИЕ ЗОН (room, light_bake, light_vis_bake, flicker)"]
    L3["L3 ЯКОРЬ И ФИЗИКА (particles + src/sim)"]
    L4["L4 ПРОПЫ (prop_system, antourage)"]
    L5["L5 НАВЕСЫ (container, charge, door, focus, craft, craft_table)"]
    L6["L6 ЗОНЫ: ЖИЗНЬ (room_supply, zone_nav)"]
    L7["L7 ТЕЛА (40 модулей: разум, ход, бой, нужды, поза)"]
    L8["L8 ФРАКЦИИ (faction_relations, witness, chronicle, rumour)"]
    
    T["T ТАБЛИЦЫ (18 модулей) — нейтрально"]
    B["B ШИНА (event_bus, noise, deed) — нейтрально"]
    K["K АНКЕТА (inventory, rpg) — нейтрально"]
    P["P МАКРОПОП (npc_pool, macro_sim, population, loot_roll)"]
    M["M СБОРЩИК (floor_gen, floor_dress, floor_stream, rebake, floors/*)"]
    S["S ОБОЛОЧКА (save, console, keybind, gamepad, mask_churn + src/app)"]

    L0 --> L1 --> L2 --> L3 --> L4 --> L5 --> L6 --> L7 --> L8
    L7 -.->|"канал записи"| P
    L8 -.->|"канал записи"| P
    L8 --> M --> S
```

Текущее состояние гейта `ctest -R ladder` на `a68a2492`:
```text
GIGA_LADDER=PASS files=316 modules=111 wall=0 up=9 cycle=30 faction=14
```

**Главный архитектурный рычаг:** если резать не хаотично, а строго по швам ниже, то **устранение 9 строк `up` автоматически выбивает из `cycle` 4 модуля (`prop_system`, `container`, `room_supply`, `faction_relations`), а 1 срез в сборщике выбивает сразу 5 модулей (`floor_gen`, `floor_window`, `blame`, `khrushi`, `padic`)**, снижая `cycle` с 30 до **21** ещё до разборки внутреннего узла `L7`!

---

### 2.2. Построчный план среза ВСЕХ 9 оставшихся `up` (от `up=9` к `up=0`)

Каждая строка `tools/ladder_ledger.txt` разбирается до конкретного файла, причины, шва и коммита-убийцы:

| # | Строка в `tools/ladder_ledger.txt` | Переход | Что именно тянет включение | Точный хирургический разрез | Эффект на счётчики |
|---|---|---|---|---|---|
| **U1** | `up src/game/container.cpp room_supply` | `L5 → L6` | Вызов `supply_item_at` при добавлении/изъятии предмета из контейнера (`container_take_slot`, `container_put_one`). | **[MODIFY]** Добавить в нейтральную шину `EventType` (`src/game/event_bus.h`, класс `B`) или явный факт `ItemTransferred` (он УЖЕ существует в `EventType` и имеет 4 писателя / 0 читателей!) поля `{layer, cell_packed, item_id, delta_count}`. `container.cpp` публикует `ItemTransferred` в `EventBus&` (класс `B`), а `room_supply_drain_step@src/game/room_supply.h` (класс `L6`) дренирует `EventBus` и инкрементирует `FloorRooms::supplies`! Вызов `supply_item_at` из `container.cpp` удаляется. **Оговорка same-tick:** `room_supply_drain_step` запускается ДО `place_pick` и `serve_step` (и вызывается синхронно в тестах/при интерактивном обыске F/E), сохраняя инвариант «запас == полный пересчёт». | `up: 9→8`, `container` теряет ребро к `room_supply` |
| **U2** | `up src/game/prop_system.cpp room_supply` | `L4 → L6` | Вызов `supply_prop_at` при постановке/отрыве пропа (`PropDetached` уже публикуется!). | **[MODIFY]** Добавить нейтральный факт `PropSupplyChanged` (или использовать парные `PropAttached` / `PropDetached` в `EventBus`, класс `B`: `a = propKind`, `b = macro_index`, `c = layer`, `d = +1/-1`). `prop_system.cpp` больше не включает `room_supply.h`; `room_supply_drain_step` (L6) обрабатывает оба события единым проходом. *(Альтернатива ещё чище после П4: когда смысл мебели уйдёт с пропа на навес `Interactable`, запас мебели вообще переезжает в `L5/L6`, и `L4` проп про запас не знает в принципе!)* | `up: 8→7`, `prop_system` и `container` готовы к выходу из SCC! |
| **U3** | `up src/game/prop_system.cpp body_pose` | `L4 → L7` | В `prop_system.cpp` (L4) лежат чужие функции ступени тел (L7): `BodySegment`, `spawn_form_segments`, `carry_nearest_body`, `drop_carried`, которые включают `body_pose.h`. | **[NEW/MODIFY]** Перенести сборку рагдолл-сегментов тела и переноску тел из `prop_system.{h,cpp}` в `src/game/body_pose.{h,cpp}` (или отдельный модуль `src/game/body_ragdoll.{h,cpp}` на ступени `L7b`). `prop_system` (L4) остаётся чистой фабрикой и валидатором пропов (`RigidBody` + `PropTag` + `SubVoxelAnchor`). Все вызывающие в `combat.cpp`, `embody.cpp`, `main.cpp` переключаются на заголовок L7. | `up: 7→6`, `prop_system` (L4) **ВЫХОДИТ из цикла** (`cycle -1`) |
| **U4** | `up src/game/prop_system.cpp charge` | `L4 → L5` | При спавне пропа `prop_system.cpp` читает взрывные колонки из `props.csv` и сам вешает компонент `Charge` (`src/game/charge.h`, L5). | **[MODIFY]** Срезается **эпиком S32 (шаг П4а/П4б)**: `props.csv` лишается колонок заряда/света/интерактора, а пару «проп (L4) + навес `Charge`/`PropLight`/`Interactable` (L5)» вешает сборщик (`floor_dress.cpp`, модули этажей, `M`) либо фабрика активации тела (`L7` при броске/установке заряда). `prop_system.cpp` никогда не включает `charge.h`. | `up: 6→5` (чистый L4 без примесей L5!) |
| **U5** | `up src/game/room_supply.cpp loot` | `L6 → L7` | `room_supply.cpp` при полном пересчёте запаса комнаты сканирует `view<Pickup, Transform>`, а компонент `Pickup` объявлен в `src/game/loot.h` (L7). | **[MODIFY]** Срезается **эпиком S32 (шаг П1)**: лежащая вещь становится пропом с навесом `ItemDrop` / `Pickup` на ступени **L5** (`src/game/item_drop.h` `[NEW]`, класс `L5` в `tools/ladder_rungs.txt`), без знания тел `L7`. `room_supply` (L6) законно включает `item_drop.h` (L5). `loot.h` (L7) включает `item_drop.h` для двери `pickup_take`. | `up: 5→4`, `container` (L5) и `room_supply` (L6) **ВЫХОДЯТ из цикла** (`cycle -2`) |
| **U6** | `up src/game/sight_probe.h faction_relations` | `L7 → L8` | Прибор `sight_probe.h` включает `faction_relations.h` ради константы радиуса драки `kFeudRadius` (и проверки вражды). | **[MODIFY]** Разрезаем смешанный модуль `faction_relations` (L8): матрица и её политика остаются в `faction_relations` (L8), а механика боя тел (`faction_feud_step`, `kFeudRadius`, `kFeudSpeed`) либо сносится целиком с приходом **Ш3** (единая боёвка в `ai`/`combat`), либо переезжает в `src/game/feud.{h,cpp}` на ступени `L7`. `sight_probe.h` перестаёт включать L8. | `up: 4→3` |
| **U7** | `up src/game/perceive.cpp faction_relations` | `L7 → L8` | `perceive.cpp` (L7) вызывает `bodies_hostile` — прямое чтение матрицы `FactionRelations` (L8) и держит 6 строк `faction`. | **[MODIFY]** Решение владельца (S33, `ladder.md` §0 п.3): **срезается с Ш3**. В `NpcPool` (P) / компоненте `FactionHostilityMask` (`[NEW]`, u8/u16 битовая маска враждебных фракций на строке записи / на теле, по закону S33 п.5 «число, записанное верхом в носитель низа, — свойство низа») ступень **L8** (`faction_relations_sync_masks` при каждом `add_mutual` или изменении матрицы) записывает готовую битовую маску `hostileMask` (6–8 бит). Тело на ступени **L7** (`perceive.cpp`) проверяет `(a.hostileMask & (1u << b.faction)) != 0` за **1 инструкцию CPU** без включения `faction_relations.h`! | `up: 3→2`, `faction: 14→8`, `faction_relations` (L8) **ВЫХОДИТ из цикла** (`cycle -1`) |
| **U8** | `up src/game/macro_sim.cpp faction_relations` | `P → L8` | `macro_sim.cpp` (P) содержит спящую (`socialFormRatePerYear = 0`) функцию `faction_affinity`, читающую матрицу фракций (8 строк `faction`). | **[MODIFY]** Передать в `macro_sim_step` неизменяемую POD-таблицу коэффициентов аффинности `uint8_t hostileMask[kMaxFactions]` (или `int8_t affinity[kMaxFactions][kMaxFactions]` плоским массивом-параметром / буфером в `MacroContext`), заполняемую сверху оболочкой/сборщиком из L8. `macro_sim.{h,cpp}` больше не включает `faction_relations.h` и не упоминает её типов. | `up: 2→1`, `faction: 8→0` (**ПОЛНЫЙ НОЛЬ `faction=0`!**) |
| **U9** | `up src/game/population.cpp floor_gen` | `P → M` | `population.cpp` (P) включает `floor_gen.h` (M) ради `floor_ground_z` / знания плана этажа при посеве. | **[MODIFY]** Вынести чистую формулу стартового уровня/параметров посева из `floor_gen.h` либо передавать высоту/объём параметром в `seed_floor_from_spec` со стороны сборщика (`floor_stream.cpp` / `floor_gen.cpp`, класс `M`). `population.cpp` (P) знает только `P, K, T, B, L0` (`floor_spec.h` — класс `T`!). | `up: 1→0` (**ПОЛНЫЙ НОЛЬ `up=0`!**) |

---

### 2.3. Полный разбор `faction=14` → `faction=0`

Гейт `tools/check_ladder.cmake:355` отслеживает 8 токенов состояния фракций в любых файлах ниже `L8/M/S`:
`FactionRelations`, `bodies_hostile`, `hostile_pair`, `rel_row`, `nearest_faction_foe`, `faction_affinity`, `add_mutual`, `reset_player_row_col`.

| Файл в ведомости | Строк сейчас | Причина | Лечение (честный закон S33 п.5) |
|---|---:|---|---|
| `src/game/perceive.h` | 2 | Параметр `const FactionRelations*` в `perceive_step`. | Удалить параметр `FactionRelations*`; `perceive_step` читает битовую маску `hostileMask` из тела/пула (записанную L8) + личный слот обидчика `PersonalGrudge` (S27.17 п.4). |
| `src/game/perceive.cpp` | 4 | Вызовы `bodies_hostile` в проверке враждебности. | Заменить на `hostile_by_mask(aFaction, aMask, bFaction, bMask)` — чистая побитовая операция над числами низа. |
| `src/game/macro_sim.h` | 2 | Сигнатура с `const FactionRelations*`. | Заменить на POD-снимок матрицы скаляров `MacroFactionMatrix` (массив `int8_t rel[8][8]`, тип из `faction.h` класса `T` или `macro_sim.h` класса `P`), наполняемый из L8 оболочкой перед шагом. |
| `src/game/macro_sim.cpp` | 6 | Вызовы `faction_affinity` по `FactionRelations`. | Читать скаляры из переданного `MacroFactionMatrix`. |

**Итог:** `faction: 14 → 0`. Ноль обходов детектора, ноль конвертов — строго «число верха в носителе низа» (S33 п.5).

---

### 2.4. Разрыв ВСЕХ 30 модулей в циклах (`cycle=30` → `cycle=0`)

По замерам графа включений на `a68a2492`, 30 циклических модулей распадаются на **две независимые сильносвязные компоненты (SCC)**:

#### А. SCC #2 — Сборщик (`5` модулей, `7` рёбер) → `0` за 1 коммит

**Члены:** `floor_gen`, `floor_window`, `floors/blame/blame`, `floors/khrushi/khrushi`, `floors/padic/padic`.  
**Цикл:** `floor_gen.cpp` включает заголовки всех трёх модулей этажей для таблиц диспетчеризации (`kContentPlacers`, `kGenerators` и др.) → каждый модуль этажа включает `floor_window.h` (окно агностичных примитивов, которое модуль вправе вызывать) → `floor_window.h` включает `floor_gen.h` ради структур контекста (`FloorPlaceCtx`, `FloorGenResult`, `FloorSpec`).

**Хирургический срез (1 коммит, `cycle: 30 → 25`):**
1. `[NEW]` Вынести чистые POD-структуры контекста генерации (`FloorPlaceCtx`, `FloorLaws`, `FloorDoorwayList`, `FloorGenParams`) из `src/game/floor_gen.h` в `src/game/floor_window.h` (или `src/game/floor_ctx.h`, класс `M`).
2. `floor_window.h` перестаёт включать `floor_gen.h`; `floor_gen.h` включает `floor_window.h`.
3. Направление становится строго однонаправленным: `floor_window (контекст + примитивы) ← floors/* ← floor_gen (диспетчер)`.
4. **Результат:** все 5 модулей SCC #2 вычеркиваются из `tools/ladder_ledger.txt` одним коммитом!

#### Б. SCC #1 — Ядро `L4..L8` (`25` модулей, `110` рёбер) → разложение по внутренним подступеням `L7a..L7e`

После срезов **U1–U7** из 25 модулей SCC #1 **автоматически выходят 4 модуля разных ступеней**: `prop_system` (L4), `container` (L5), `room_supply` (L6), `faction_relations` (L8). Остаётся **21 модуль, и ВСЕ 21 принадлежат одной ступени `L7` (ТЕЛА)**!

Почему внутри `L7` держится клубок из ~90 рёбер? Наш замер графа показал точную причину:
- `combat.h` является **главной «свалкой типов»**: его включают **15** других модулей `L7`, и он сам включает **15** модулей `L7`! Большинство из 15 входящих включений тянут `combat.h` не ради логики стрельбы, а ради трёх 4-байтных тегов (`Dead`, `Corpse`, `Health`, `kWorldActor`) и функции `apply_damage`!
- `embody.h` — второй центр тяжести (**14** входящих рёбер), который включают ради 8-байтного `NpcRef` и `embody_cell_centre`, при этом сам `embody.cpp` включает `combat.h`, `body_pose.h`, `guide.h`.
- `mob_spawn.h` (**8** входящих рёбер) включают ради `MobRef`, при этом `mob_spawn.cpp` включает `combat.h`, `body_pose.h`, `samosbor.h`, `wander.h`.
- Две взаимные пары: `place ↔ serve`, `samosbor ↔ mob_spawn`, `monster_traits ↔ combat`, `guide ↔ ai`, `guide ↔ impact`.

**Предлагаемый внутренний ациклический порядок ступени тел `L7` (на одобрение владельцу перед резкой по `ladder.md` §3 п.16):**

```
L7a [Тождество и теги тела]       body_id [NEW]: NpcRef, MobRef, Dead, Corpse, Health, kWorldActor, DamageEvent
  ↓
L7b [Физиология, позы, снаряга]   monster_traits, needs, status/effects [NEW], equip, ranged_pick, encumbrance,
                                  body_pose, look, impact_math [NEW] (kImpactFreeSpeed)
  ↓
L7c [Ведение и спавн/воплощение]  guide, settle, embody, mob_spawn, mob_behaviour, door_crowd, elevator
  ↓
L7d [Восприятие и тактика]        sight_probe, perceive, investigate, patrol, hunt, prey, place, serve,
                                  loot, barter, conversation, dice, speech, economy
  ↓
L7e [Решатель, бой, мир-актор]    wander, ai, combat, impact, samosbor, xp, player_command
```

**Конкретные 8 швов, обнуляющих остаток цикла `21 → 0` (после срезов U1–U7 и SCC #2):**

1. **Шов C1 (`body_id.h` `[NEW]`, L7):** вынести `NpcRef` (из `embody.h`), `MobRef` (из `mob_spawn.h`), `Dead`, `Corpse`, `Health`, `kWorldActor`, `PersonalGrudge` (из `combat.h`) в чистый заголовок-словарь компонентов `src/game/body_id.h` (0 включений других `L7`). Сразу обрывает 10+ обратных рёбер к `combat.h`, `embody.h`, `mob_spawn.h`!
2. **Шов C2 (`damage_door` в `health.h` `[NEW]` или `effects.h`, L7):** перенести чистую дверь `apply_damage` / `apply_heal` из `combat.cpp` в отдельный нижний модуль `L7b` (`src/game/health.{h,cpp}` или `src/game/effects.{h,cpp}` вместе с эпиком S29!), публикующий факт `ActorDamaged` / `ActorDied` в `EventBus`. Тогда `needs`, `impact`, `encumbrance`, `samosbor`, `serve` включают только `effects.h`, а НЕ `combat.h`! `combat` остаётся чистой реализацией стрельбы/удара/взрыва (`L7e`).
3. **Шов C3 (`kImpactFreeSpeed`):** перенести 1 константу `kImpactFreeSpeed` из `impact.h` в `body_id.h` или `guide.h` (либо вывести из `src/sim/physics.h`). Разрывает кольцо `impact → embody → guide → impact`.
4. **Шов C4 (`guide` без `ai.h`):** `guide.cpp` включает `ai.h` ради `decider_of` и `AiBrain`. Перенести 15-строчный предикат `Decider` / `decider_of` (который судит по `NpcRef`/`MobRef`/`CameraTag`/`Dead`/`Corpse` — чистым тегам `L7a`!) в `body_id.h`. `guide` больше не знает `ai`!
5. **Шов C5 (`monster_traits` без `combat.h`):** `monster_traits.cpp` включает `combat.h` ради `apply_damage`/`Dead`/`Health`. После C1+C2 `monster_traits` включает только `body_id.h` и `effects.h` → **выходит из цикла**!
6. **Шов C6 (`samosbor` без `mob_spawn.h` или наоборот):** `mob_spawn.cpp` включает `samosbor.h` ради уровня/фазы самосбора при спавне, а `samosbor.cpp` зовёт `spawn_mob_at`. Разрез: передавать `float samosborIntensity` скаляром в `mob_spawn` сверху (или `samosbor` вызывает `mob_spawn`, а `mob_spawn` НЕ включает `samosbor`). Кольцо `samosbor ↔ mob_spawn` мертво!
7. **Шов C7 (`place` и `serve`):** `serve.cpp` включает `place.h` ради `demand_from_needs`/`place_points`, а `place.cpp` включает `serve.h` ради проверки «занят ли деянием» (`serve_active`). Разрез: проверка занятости — вопрос к `Acting` (`action.h`, который ниже обоих!), а общие функции спроса (`demand_from_needs`) живут в `needs.h` (ниже обоих). `serve` включает `place` (или наоборот — одна стрелка), взаимное включение исчезает!
8. **Шов C8 (`combat` без `ai`/`place`/`wander`/`patrol`/`look`):** проверить, зачем `combat.cpp` тянет 5 модулей ИИ:
   - `combat.cpp` сбрасывает планы/тревожит ИИ при уроне/смерти (в `finalize_deaths` и `apply_damage`) напрямую, минуя шину.
   - Разрез: `finalize_deaths` ставит `Dead` и публикует `EventType::NpcDied` / `EventType::Deed` в `EventBus`. Проходы `ai`, `wander`, `patrol`, `place` и так фильтруют `!any_of<Dead, Corpse>` (через `decider_of`) или читают `EventBus`! Вызовы `ai`/`wander`/`place` из `combat.cpp` вырезаются полностью.

**Итоговая траектория счётчиков гейта `ctest -R ladder`:**

| Этап | `wall` | `up` | `cycle` | `faction` |
|---|---:|---:|---:|---:|
| **Сейчас (`a68a2492`)** | **0** | **9** | **30** | **14** |
| После SCC #2 (`floor_window` срез) | 0 | 9 | **25** | 14 |
| После U1–U5 (шина запаса + П1 + П4 + вынос рагдолла из `prop_system`) | 0 | **4** | **22** | 14 |
| После U6–U7 (Ш3: маска врагов L8→L7 + срез `faction_feud`) | 0 | **2** | **21** | **8** |
| После U8–U9 (макросим + посев) | 0 | **0** | **21** | **0** |
| После C1–C8 (внутренний порядок `L7a..L7e`) | **0** | **0** | **0** | **0** |

> **Закон приёмки (S33 п.12):** Каждый шаг среза коммитится ОТДЕЛЬНО с одновременным вычёркиванием строк из `tools/ladder_ledger.txt` и фиксацией новой строки `GIGA_LADDER=PASS ...` в сообщении коммита. Когда `up=0, cycle=0, faction=0`, `tools/ladder_ledger.txt` пустеет и превращается в **вечную стену на нуле** (как `wall=0`).

---

## 3. ЭПИК S32 «ВЕЩЬ И НАВЕС» (П0 → П4 → П1 → П2 → П2б → П2в) И БАРТЕР ЧАСТИЧНЫХ СТОПОК

> **Канон и чертёж:** `CANON.md` S32, `markoaudit/plans/items-as-props.md` (восемь решений владельца 2026-11-30/12-01).  
> **Прогресс на HEAD `a68a2492`:** **П0** (`2b8abfc7`: прибор `[вещь]`, `thing_census@src/game/loot.h`) и **П4 шаг 0** (`87a08197`: вынос общих сеялок постановки в `src/game/floor_dress.{h,cpp}`, класс `M`) **уже посажены**. Впереди: **П4а–П4г → П1 → П2 → П2б → П2в** + реформа бартера частичных стопок.

### 3.1. Архитектурный инвариант S32: «Предмет = смысл, Проп = модель, Навес = компонент»

Корень хаоса вещей в дереве на `a68a2492`:
1. Лежащий предмет — не проп, а золотой куб 0.32 м с `Velocity + GravityAffected` мимо `RigidBody` и `PropPass` (`spawn_pickup@src/game/loot.cpp`, `kPickupHalf`, `kPickupColor`).
2. Брошенная граната — проп `grenade` (`RagdollRoll` + `Charge` + `ChargeArmed` через `thrownPropId@src/game/ranged_table.h`), а выроненная — золотой куб.
3. Точка руки существует в **трёх несвязанных местах**: индекс слота `Equipped{handL, handR}` (не рисуется), `CarriedBy::offset` «перед собой» (`carry_nearest_body@src/game/prop_system.cpp`), и литералы фонарика `0.28/0.30/0.10 м` от камеры в `src/app/main.cpp` (только у носителя камеры).
4. `data/props.csv` смешивает модель (`shape`, `size_*_m`, `mat_id`, `color_*`, `fall_mode`, `mass_g`, `emissive`) со **смыслом четырёх чужих систем** (`interact`, `verbs`, `craft_station`, `light_*`, `explosive_g`, `charge_trigger`), из-за чего `prop_system` (L4) держит нарушения Лестницы S33 `up` к L5/L6/L7.

**Закон S32 закрывает все четыре разрыва без единой новой системы:**
- **Одна правда о вещи:** вещь либо **запись `ItemSlot`** в контейнере (`Inventory`, 64 слота, S14), либо **тело-проп** (`RigidBody` + `PropModel` + навес `Pickup`/`ItemDrop`) в мире. Никогда оба сразу.
- **Один каталог моделей (`data/props.csv`):** только геометрия, материал, цвет, свечение поверхности (`emissive`), физика S3 (`fall_mode`), базовая масса (`mass_g`) и ссылка на меш (`mesh_id` / примитив-фолбэк). Ни одной колонки смысла!
- **Навес — композитный примитив ступени `L5` на носителе с якорем `S20.3`:** носитель может иметь модель (проп) или быть **голым якорем** к субвокселю (интерактор в стене, скрытый тайник в кирпичной кладке, свет без плафона). Умер носитель / выкарвили опору → навесы умирают с ним (или тело срывается в `RigidBody` по S20.2).

---

### 3.2. Пошаговая спецификация П4 (Очистка `props.csv` и перенос смыслов в навесы L5)

П4 обязан идти **ДО П1**, иначе брошенная граната и лежащие вещи в П1 продолжат читать заряд/свет из таблицы моделей.

#### Шаг П4а: Таблицы света (`data/lights.csv` `[NEW]`) и зарядов (`data/charges.csv` `[NEW]`)

1. **`data/lights.csv` `[NEW]`** → генератор `tools/gen_light_table.py` `[NEW]` → `src/game/light_table.{h,cpp}` `[NEW]` (ступень `T` в `tools/ladder_rungs.txt`):
   ```csv
   id,radius_mm,intensity_e3,cone_deg,flicker,color_r_e3,color_g_e3,color_b_e3,note
   none,0,0,0,none,0,0,0,отсутствие источника (ординал 0)
   crt_terminal,3000,400,0,crt,350,950,400,зеленоватое свечение ЭЛТ-терминала
   bare_bulb,12000,1800,0,mains,1000,780,450,лампочка Ильича 220В
   flood_lamp,24000,3000,0,mains,1000,780,450,промышленный прожектор
   padic_bulb,12000,1800,0,mains,1000,950,700,подъездный плафон
   street_lamp,16000,2600,0,mains,1000,760,380,уличный фонарь хрущей
   flashlight_hand,18000,2400,42,none,980,950,820,ручной фонарик (конус 42 град)
   flare_red,14000,2800,0,crt,1000,220,180,сигнальная шашка (аварийный красный)
   ```
   ```cpp
   // [NEW] src/game/light_table.h (ступень T)
   namespace giga::game {
   using LightDefId = std::uint16_t;
   inline constexpr LightDefId kNoLightDef = 0;

   struct LightDef {
       std::uint32_t radiusMm;     //  0
       std::uint16_t intensityE3;  //  4
       std::uint16_t coneDeg;      //  6
       std::uint16_t colorR_e3;    //  8
       std::uint16_t colorG_e3;    // 10
       std::uint16_t colorB_e3;    // 12
       std::uint8_t  flicker;      // 14 FlickerKind (game/flicker.h)
       std::uint8_t  pad_ = 0;     // 15
   };
   GIGA_ROW_BYTES(giga::game::LightDef, 16);
   }
   ```
   - Из `data/items.csv` сносятся дублирующие колонки `light_radius_mm`, `light_intensity_e3`, `light_cone_deg` → заменяются одной колонкой `light_id` (`LightDefId`). Система освещения (`GpuLightGrid`, `PropLight`, DDA, `light_vis_bake`) **НЕ меняется** (прямой запрет владельца в `items-as-props.md` §6).

2. **`data/charges.csv` `[NEW]`** → генератор `tools/gen_charge_table.py` `[NEW]` → `src/game/charge_table.{h,cpp}` `[NEW]` (ступень `T`):
   ```csv
   id,explosive_g,trigger,channel,fuse_ms,note
   none,0,none,kinetic,0,не взрывается (ординал 0)
   grenade_f1,60,fuse,kinetic,3000,Ф-1 (60 г ТНТ → 90 ур., R=5.0 м по charge.h)
   fuel_barrel,150,damage,thermal,0,бочка с горючим (150 г → 225 ур., R=7.9 м)
   c4_charge,400,remote,kinetic,5000,подрывной пакет (пробитие бетона/плит)
   ```
   ```cpp
   // [NEW] src/game/charge_table.h (ступень T)
   namespace giga::game {
   using ChargeDefId = std::uint16_t;
   inline constexpr ChargeDefId kNoChargeDef = 0;

   struct ChargeDef {
       std::uint16_t explosiveG;  // 0  масса ВВ (граммы; урон и радиус выводит charge.h)
       std::uint16_t fuseMs;      // 2  время фитиля для броска/таймера
       std::uint8_t  trigger;     // 4  ChargeTrigger (none/damage/fuse/remote)
       std::uint8_t  channel;     // 5  DamageChannel (game/damage_channel.h)
       std::uint16_t pad_ = 0;    // 6
   };
   GIGA_ROW_BYTES(giga::game::ChargeDef, 8);
   }
   ```
   - `data/items.csv` получает колонку `charge_id` (`ChargeDefId`) — граната Ф-1, динамит, мины ссылаются сюда, а не в `props.csv` и не в `weapons_ranged.csv`.

#### Шаг П4б: Разделение `InteractKind` (вид поведения) и `InteractDef` (смысл-навес)

Снимается противоречие из `items-as-props.md` §6: сейчас `data/interactables.csv` держит 13 ординалов поведения (`InteractKind`), а один `Serve` обслуживает плиту, стол, унитаз, койку, диван и раковину с разными глаголами.

- **`[MODIFY]` `data/interactables.csv`** расширяется (сохраняя append-only ординалы `InteractKind` 0..12 для обратной совместимости в коде, добавляя смысловые строки с колонкой `behavior`, `verbs`, `craft_station`, `pose_node`):
  ```csv
  id,behavior,prompt,verbs,craft_station,pose_node,note
  terminal,Terminal,СЕТЕВОЙ ТЕРМИНАЛ,work:15|craft:2,net_terminal,,терминал сети
  electrical_shield,ElectricalShield,САБОТАЖ ЭЛЕКТРОЩИТА,work:6,,,узел электросети
  ...
  serve_stove,Serve,ПРИГОТОВИТЬ / ПОЕСТЬ,eat:12,,,плита
  serve_table,Serve,ЗА СТОЛ,eat:4|social:3,,seat,кухонный стол
  serve_toilet,Serve,ОБЛЕГЧИТЬСЯ,toilet:19,,seat,унитаз
  serve_bed,Serve,ЛЕЧЬ СПАТЬ,sleep:17,,bed,койка
  serve_sofa,Serve,ПРИЛЕЧЬ,sleep:10|social:8,,seat,диван
  serve_sink,Serve,ПОПИТЬ ВОДЫ,drink:10,,,раковина
  crate_supply,Crate,ОБЫСКАТЬ ЯЩИК,store:20,,,ящик-контейнер
  ```
- Компонент `Interactable` (`src/ecs/components.h` `[MODIFY]`) несёт `InteractId defId` (`u16`, индекс смысловой строки) + кэш `InteractKind behavior` (или читает `interact_def(defId).behavior`).
- **Перенос запаса комнаты (срезает U2!):** `room_supply` (L6) больше не читает `kPropVerbs` с пропа — он читает `kInteractVerbs[inter.defId]` с навеса `Interactable` (L5) через события `EventBus`!

#### Шаг П4в–П4г: Две агностичные двери рождения + чистка `props.csv` + гейт заголовка

1. **Две чистые двери ядра (замена монолитной `spawn_prop_from_id`):**
   - **L4 (`src/game/prop_system.h` `[MODIFY]`):** `spawn_carrier(Registry&, LayerId, PropId model, const Anchor& anchor, const vec3& pos, const quat& rot)` — рождает сущность-носитель на якоре (если `model == kNoProp`, рождается **голый якорь** без модели и твердотела; если `model != kNoProp`, вешает `PropOf{model}`, `Renderable{meshId}`, `AABB`, `RigidBody`/`PropFallMode` из `props.csv`). **Ноль навесов внутри L4!**
   - **L5 (`src/game/attachments.h` `[NEW]`, ступень `L5`):** свободные композитные функции-навесы на любой носитель:
     - `attach_interactable(Registry&, EventBus&, Entity carrier, InteractId id)`
     - `attach_light(Registry&, Entity carrier, LightDefId id, const ShieldProgram* prog)`
     - `attach_charge(Registry&, Entity carrier, ChargeDefId id)`
     - `attach_container(Registry&, EventBus&, Entity carrier, ContainerKind kind)`
     - `attach_item_drop(Registry&, EventBus&, Entity carrier, ItemId item, std::uint16_t count, std::uint8_t condition)` *(переносит `Pickup` с L7 на L5, срезая U5!)*
2. **Сборка пар в `M` (`src/game/floor_dress.cpp`, `floors/*/*_module.cpp`):** модули этажей и общие сеялки `floor_dress` ставят пары явно (`Entity e = spawn_carrier(...); attach_interactable(...); attach_light(...);`).
3. **Зачистка `data/props.csv` и сейва:** из `props.csv` удаляются колонки `interact`, `light_radius_mm`, `light_intensity_e3`, `light_cone_deg`, `flicker`, `explosive_g`, `charge_trigger`, `verbs`, `craft_station`. В `tools/check_csv_columns.cmake` добавляется **жёсткий гейт заголовка `props.csv`**: допускаются ТОЛЬКО колонки модели (`id,name,shape,mesh,fall_mode,emissive,mat_id,color_r_e3,color_g_e3,color_b_e3,mass_g,size_x_m,size_y_m,size_z_m`). В `PropRecord` сейва этажа (`save.h`) добавляются `InteractId interactId`, `LightDefId lightId`, `ChargeDefId chargeId` (бамп `kFloorFileVersion` 8 → 9).

---

### 3.3. Пошаговая спецификация П1, П2, П2б, П2в (Предметы в мире и в руках)

#### Шаг П1: Лежащая вещь = проп своей строки (`spawn_pickup` без золотого куба)

1. **`data/items.csv` `[MODIFY]`:** добавляется колонка `prop` (строковый ID из `data/props.csv`, разрешается `tools/gen_item_table.py` в `PropId ItemDef::propId`; пустое значение → `PropId::GenericLootBox`, не ветка кода!). Много предметов → один `PropId` (все ключи → `key_small`, все патроны → `ammo_box`, все консервы → `tin_can`).
2. **Закон чтения (S32.1):**
   - **Модель, габарит, `meshId`, `fall_mode`, материал поверхности** → из `prop_def(item_def(id).propId)`.
   - **Масса твердотела (`RigidBody::invMass`)** → `1.0f / max(0.05f, item_def(id).massG * count * 0.001f)` (масса пропа НЕ читается — пачка из 30 патронов тяжелее 1 патрона, ящик тушёнки тяжелее одной банки).
   - **Смысл** → `attach_item_drop(reg, bus, e, id, count, condition)` + `attach_interactable(reg, bus, e, kInteractLoot)` + если `item.lightId != 0`, `attach_light(...)`; если `item.chargeId != 0`, `attach_charge(...)`.
3. **Убийство `thrownPropId` и золотого куба:**
   - Сносятся `kPickupHalf`, `kPickupColor` (`src/game/loot.cpp`), колонка `thrown_prop` / `thrownPropId` (`data/weapons_ranged.csv`, `ranged_table.h`) и мёртвая копия `drop_mob_loot` (вместе с Л2).
   - Бросок гранаты вызывает **ту же** `spawn_pickup` (рождая твердотело-проп строки `grenade`) + вешает `ChargeArmed{atTick, source}` + задаёт начальную скорость броска. Выроненная граната и брошенная граната — **физически одна и та же сущность**, отличающаяся только компонентом `ChargeArmed`!
4. **Мост меша в рендере (поправка владельца 2026-12-01 из `bodies.md` решение 2а):**
   - В `Renderable` (`src/ecs/components.h` `[MODIFY]`) добавляется `std::uint16_t meshId = 0;` (заполняет `spawn_carrier` из `PropDef::meshId`). Сборщик `PropPass` рисует указанный меш из каталога `assets/models/`; при `meshId == 0` — фолбэк по `ContactForm` (бокс/цилиндр/сфера).
5. **Миграция сейва этажа (`PickupRecord@src/game/save.h`):** добавить кватернион ориентации `float qx, qy, qz, qw` (или сжатый `int16_t q[4]`, 8 Б), чтобы лежащий на полу АК сохранял положение между заходами.

#### Шаг П2: Гнездо руки (`grasp`) — одна точка на всю игру

1. **`data/prop_forms.csv` `[MODIFY]`:** для сегментов с водителем `grasp` добавляется колонка `socket` (`0` = левая рука, `1` = правая рука, `255` = не гнездо) и локальный оффсет кисти `grip_x/y/z` + ориентация хвата.
2. **Единая точка гнезда (`src/game/body_pose.h` `[MODIFY]`):**
   - `body_pose_step` (L7) после вычисления кинематической позы 7 базовых сегментов (`BodyParts`) проверяет `Equipped` у ЛЮБОГО тела с планом.
   - Для каждой непустой руки `socket ∈ {0, 1}` (`ItemId id = equipped_hand(inv, eq, socket != 0)`): в `BodyParts` дописывается **дополнительная часть** (части 7 и 8; `kMaxBodyParts` в `src/ecs/components.h` поднимается с 8 до **32** по канону S28.7, либо на промежуточном шаге до 16; в `PropPass` расчёт капа `kMaxBodies = 2^17` уже вмещает `4096×9 + 7168×7 = 87 040` с запасом 44 032 под пропы!).
   - `BodyPart::sphere` заменяется на `std::uint16_t meshId` (из `prop_def(item_def(id).propId).meshId`), плюс флаг флага-сегмента. **Рендер (`body_instances.cpp`) `Equipped` НЕ читает** (поправка владельца 2026-12-01, решение 2б: рендер читает только ядро `BodyParts`!).
3. **Унификация света фонарика и переноски ящиков:**
   - Вычисляется чистая функция `vec3 body_socket_world_pos(const BodyParts& parts, std::uint8_t socket)` и `quat body_socket_world_rot(...)` в `src/game/body_pose.h`.
   - **Фонарик (S5):** проход сборки динамического света читает `hand_lit` у **любого** живого тела (`view<Transform, BodyParts, NpcRef, Equipped>`) и ставит конусный `GpuLight` в `body_socket_world_pos` по направлению `Look` (или оси кисти)! Литералы `0.28/0.30/0.10 м` от камеры в `src/app/main.cpp` **сносятся полностью**. Житель с фонариком в тёмном подъезде реально освещает себе путь!
   - **Переноска пропа (`CarriedBy`):** `carry_nearest_body` (после выноса в L7) привязывает переносимый ящик/бочку/труп к `body_socket_world_pos` вместо литерала «перед собой на радиус тела».

#### Шаг П2б: Носитель камеры рисуется теми же руками (S28.6)

- В `collect_body_instances@src/render/body_instances.cpp` `[MODIFY]` снимается глобальный пропуск `if (reg.all_of<CameraTag>(e)) continue;`.
- Вместо него пропускаются ТОЛЬКО сегменты с водителем `Driver::Sense` (голова, внутри которой сидит глаз камеры).
- Торс (если посмотреть вниз), ноги, обе руки и зажатые в них АК-47 / фонарь / бинт рисуются **той же системой `BodyParts → PropPass`**, без второго viewmodel-рендера.

#### Шаг П2в: Смерть и расчленение роняют вещь из гнезда (S28.4)

- В `finalize_deaths@src/game/combat.cpp` `[MODIFY]`: перед сбросом `Inventory` в `Container` трупа проходим по `socket ∈ {0, 1}`:
  - Если `equipped_hand(inv, eq, socket != 0)` валиден → изымаем **1 предмет** (или текущий слот) из сумки, вызываем `spawn_pickup(reg, layer, socketWorldPos, id, 1, slot.condition)` и передаём новому телу линейную скорость кисти (`bodyVel + cross(angVel, r)`)!
  - **Бонус к Л3 (`shooter.md`):** патроны, оставшиеся в заряженном магазине `GunHand::magCount`, возвращаются в сумку (или остаются внутри ствола) при смерти — сейчас они сгорают бесследно!
  - В лог/счётчик: `droppedFromHands == deathsWithArmedHand`.

---

### 3.4. Реформа бартера: частичные стопки (закрытие жалобы владельца `NEXT_SESSION.md:287`)

**Проблема сегодня (`src/game/barter.h:78-94`):**  
Оффер сделки представлен двумя 64-битными масками `uint64_t ownMarks, uint64_t theirMarks` (по 1 биту на слот `0..63`). Если у игрока в слоте 12 лежит 120 патронов 7.62×39 или 15 банок тушёнки, отметить можно только **весь слот целиком**. «Непонятно, что делать, когда у тебя стак» (владелец, 2026-11-30).

**Каноническая POD-структура оффера `[NEW]` (0 аллокаций, 128 Б на сторону, строго S14.2):**

```cpp
// [MODIFY] src/game/barter.h (ступень L7)
namespace giga::game {

// Количество единиц, предложенных к обмену из каждого из 64 слотов инвентаря.
// 0 = слот не участвует в сделке; >0 = ровно min(qty[k], inv.slots[k].count) штук.
// POD, 128 байт — кладётся на стек или в UI-состояние, 0 heap-аллокаций.
struct BarterOffer {
    std::uint16_t qty[kInvSlots] = {};  // 64 * 2 Б = 128 Б

    void clear() { for (auto& q : qty) q = 0; }
    bool any() const {
        for (auto q : qty) if (q > 0) return true;
        return false;
    }
    // Удобная конверсия из старой битовой маски (для тестов и «взять всю стопку» Shift+клик):
    static BarterOffer from_mask(const Inventory& inv, std::uint64_t mask) {
        BarterOffer o;
        for (int i = 0; i < kInvSlots; ++i) {
            if ((mask & (std::uint64_t{1} << i)) && inv.slots[i].count > 0)
                o.qty[i] = inv.slots[i].count;
        }
        return o;
    }
};
GIGA_ROW_BYTES(giga::game::BarterOffer, 128);

// Расширение S14.2 (сторона = НАБОР контейнеров, не один):
// Для торговца с комнатой-складом (владелец комнаты S14.3) можно передать до 4
// контейнеров на сторону (рюкзак + до 3 ящиков его комнаты), оставаясь в POD.
inline constexpr std::size_t kMaxDealContainers = 4;
struct DealSide {
    Inventory*    bags[kMaxDealContainers]   = {};
    BarterOffer*  offers[kMaxDealContainers] = {};
    const Equipped* equipped = nullptr;       // запрещает продать надетое в bags[0]
    std::uint8_t  count = 0;
};
```

**Атомарный протокол `barter_preview` / `barter_commit` (`[MODIFY]` `src/game/barter.cpp`):**
1. **Валидация (общая для preview и commit):**
   - Для каждого слота `i ∈ [0..63]` при `offer.qty[i] > 0`:
     - Проверка на экипировку: если слот в `Equipped` (рука или броня) и `offer.qty[i] >= slot.count` → `equippedBlocked = true` (если отдаётся *часть* стопки гранат, а ≥1 остаётся в руке — сделка РАЗРЕШЕНА!).
     - Кламп количества: `q = min(offer.qty[i], inv.slots[i].count)`.
     - Стоимость единицы с учётом износа (`wear_price_scale(def.valueRub, slot.condition)` — чтобы сломанный в 0% АК не продавался по цене нового!): рубль идёт по номиналу (без маржи `chargeMultE3`/`payMultE3`), товар — `int64_t(unitVal) * q * multE3 / 1000`.
2. **Расчёт сдачи (`cash = takeCost - givePay`):**
   - Считаем **незамаркированные** рубли должника: в слоте `i` с `kItemRuble` доступно `slot.count - min(offer.qty[i], slot.count)` рублей! (Если игрок сам отметил 50 из 200 рублей в оффере, оставшиеся 150 всё равно могут пойти на сдачу.)
3. **Атомарное исполнение на копиях (`Inventory tmpOwn = own, tmpTheir = their`):**
   - Сначала списываем `q` единиц из слотов отправителя (`slot.count -= q; if (slot.count == 0) slot = ItemSlot{};`), **сохраняя `slot.condition`**.
   - Затем вызываем `inventory_give(dst, itemId, q, cond)` — если `remainder > 0` (рюкзак получателя переполнен 64/64) → немедленный откат (оригиналы не тронуты, `ok = false`).
   - Затем переносим `|cash|` рублей от должника к кредитору через `inventory_take_item(debtor, kItemRuble, |cash|)` → `inventory_give(creditor, kItemRuble, |cash|, 255)`.
   - Публикуем в `EventBus`: `ItemTransferred` (для `room_supply`, если торговец брал со склада комнаты!) + `Deed(actor, kVerbTrade, partner, pos, xpFromGain)` (с защитой от фарма: XP/отношение начисляются только если сделка дала реальный ненулевой оборот товаров, не пустой перегон рублей туда-сюда!).
4. **UX в `src/render/inventory_ui.h` `[MODIFY]`:**
   - ЛКМ по слоту в режиме бартера: для одиночного предмета (`count == 1`) — toggle `0 ↔ 1`; для стопки (`count > 1`) — `+1` (или Shift+ЛКМ — вся стопка `count`, ПКМ — `-1`, Ctrl+ЛКМ — половина `max(1, count/2)`, колёсико мыши над слотом — `±1` / `±10`). Никаких всплывающих модалок «введите число» поверх окна бартера!

---

## 4. ЭПИК S29 «ДЕЙСТВИЕ → ЭФФЕКТ», ШУТЕР (Ш3, Ш2б, Ш5, Ш6) И ФРАКЦИЯ ИГРОКА (S19)

> **Канон и планы:** `CANON.md` S19, S22, S25.11, S29, S30; `markoaudit/plans/effects.md`, `markoaudit/plans/shooter.md`.  
> **Зачем делать в связке:** сейчас в бою зияют четыре взаимосвязанных разрыва — (1) жители не стреляют (Ш3), (2) кулак игнорирует жителя (Ш6), (3) статусы/лечение/замедление работают только на игроке (S29), (4) фракция игрока заперта в одиночном флаге `is_player` (S19). Замыкание этой связки превращает «бродячих манекенов» в **живой тактический шутер-выживач**.

---

### 4.1. Эпик S29: Полная спецификация единой системы «Действие → Эффект»

#### А. Закон S29 и карта сноса старых систем
Все 10 параллельных систем влияния (`effects.md`) сводятся в три понятия с одной дверью на каждое:
1. **Словарь величин актора (`ActorStat` `[NEW]`):** закрытый `enum class` адресов, на которые может влиять эффект (либо `TargetPoint` для точки мира S29.5 — субвоксель `macro_index*512 + sub_bit`, например мелок → `StainField`).
2. **Таблица эффектов (`data/effects.csv` `[NEW]` → `tools/gen_effect_table.py` `[NEW]` → `src/game/effect_table.{h,cpp}` `[NEW]`, ступень `T`).**
3. **Носитель слотов на ЛЮБОМ теле (`ActorEffects` `[NEW]`, ступень `L7b` в `src/game/effects.h`) + 3 двери:**
   - `apply_damage(...)` (существует, переезжает/открывается в `L7b` для разрыва цикла `combat`)
   - `apply_heal(Registry&, NpcPool&, EventBus&, Entity target, std::int16_t raw, Entity source, std::uint64_t tick)` `[NEW]` — единственная дверь HP вверх!
   - `apply_effect(Registry&, NpcPool&, EventBus&, Entity target, EffectId id, EffectSource src, std::uint64_t tick, bool useAlt = false)` `[NEW]` — единственная дверь наложения мгновенных, потоковых и множительных эффектов!
   - `effects_step(Registry&, NpcPool&, EventBus&, LayerId layer, std::uint64_t tick)` `[NEW]` — единственный проход доставки потоковых квантов и проверки истечения (`tick - startTick < durTicks`, **0 декрементов**, по закону S22.7/S29.2!).

**Что СНОСИТСЯ целиком на шагах Ш1–Ш2:**
- `src/game/status.h`, `src/game/status.cpp`, `src/game/status_table.cpp`, `data/status.csv`, `tools/gen_status_table.py` (все 6 строк переносятся в `data/effects.csv` с сохранением балансных чисел 1:1!).
- `StatusSet playerStatus` (локальная переменная `main.cpp`!).
- `Slowed` (`src/game/combat.h:327`) и `slow_step` / `slow_scale` (множитель скорости из `ActorEffects` идёт напрямую в `body_pace` → `Climb::pace` КАЖДОГО тела!).
- `use_best_heal` и `use_heal_item` (`src/game/loot.h:156-162`) — аптечка и бинт переходят на `serve_start` + строку `heal` в `data/actions.csv`!
- Хардкодные ветки аур мобов и регена моба в воде в `src/app/main.cpp` (`0.13` литерал, ветки `ZhelemishSkin`/`SporeHaze`).

#### Б. Полная таблица `data/effects.csv` `[NEW]` (28 готовых строк контента)

Формат: все числа целочисленные (E3 = ×1000, миллисекунды, единицы баров), чтобы детерминизм между Clang/macOS и MSVC/Windows был бит-в-бит!

Колонки `data/effects.csv`:
- `id`: уникальный slug
- `name_ru`: отображаемое имя (ключ локализации S27.4)
- `stat`: адрес величины (`hp`, `psi`, `food`, `water`, `sleep`, `pee`, `poo`, `move_mult`, `aim_mult`, `melee_mult`, `heal_mult`, `climb_mult`, `damage_taken_mult`, `shelter_flag`, `root_flag`, `bleed_stack`)
- `op`: операция (`instant` — разово в бар, `flow` — поток квантов в бар/с, `mult` — мультипликативный модификатор E3, `flag` — булев флаг состояния)
- `val`: знаковое `int32_t` (для `instant` — дельта бара; для `flow` — дельта ×1000 в секунду; для `mult` — E3, где 1000 = 1.0×, 540 = 0.54×, 1650 = 1.65×; для `flag` — битовая маска)
- `alt_val`: значение при срабатывании защитного предмета (`gate_item`) или альтернативного условия (обработанная еда / противогаз ИП-4)
- `dur_ms`: длительность в мс (`0` = мгновенный эффект; `0xFFFFFFFF` = «пока держит зона/поле», обновляется каждые N тиков без декремента)
- `alt_dur_ms`: длительность под `gate_item`
- `channel`: `DamageChannel` (`kinetic`/`thermal`/`chemical`/`bio`/`psi`/`none`) — используется если `stat == hp && val < 0` (проходит через `apply_damage` и броню!)
- `gate_item`: `ItemId` slug из `data/items.csv` (проверяется на генерации!) или пусто
- `stack_mode`: `refresh` (обновить срок, взять большее оставшееся время), `stack` (копить интенсивность до `max_stacks`), `strongest` (оставить сильнейший)
- `max_stacks`: 1..5
- `capability_verb`: глагол из `verbs.csv` (опц.), для которого этот эффект влияет на `capability(actor, verb)` (S29.3 п.3)

```csv
id,name_ru,stat,op,val,alt_val,dur_ms,alt_dur_ms,channel,gate_item,stack_mode,max_stacks,capability_verb
zhelemish_slow,Кожа желемиша (вязкость),move_mult,mult,820,820,180000,150000,none,,refresh,1,
zhelemish_weak,Кожа желемиша (слабость),melee_mult,mult,700,700,180000,150000,none,,refresh,1,
zhelemish_dry,Кожа желемиша (сухость),water,flow,-45,-45,180000,150000,none,,refresh,1,
paupsina_root,Паутина (скованность),root_flag,flag,1,1,650,650,none,,refresh,1,
paupsina_web,Паутина паупсины,move_mult,mult,540,220,4200,4200,none,,strongest,1,
spore_haze,Споровая мгла,aim_mult,mult,1650,1180,4800,2200,bio,ip4_gasmask,refresh,1,
govnyak_relief,Облегчение говняка,melee_mult,mult,1150,1150,70000,70000,none,,stack,3,
govnyak_cough,Кашель говняка,aim_mult,mult,1350,1350,210000,210000,chemical,ip4_gasmask,stack,3,
govnyak_debt,Ломка говняка,move_mult,mult,780,780,480000,480000,none,,stack,3,
bleed_light,Кровотечение (лёгкое),hp,flow,-800,-800,20000,20000,bio,,stack,3,
bleed_heavy,Кровотечение (артериальное),hp,flow,-2500,-2500,30000,30000,bio,,refresh,1,
fracture_leg,Перелом ноги,move_mult,mult,450,450,180000,180000,kinetic,,refresh,1,
concussion,Контузия,aim_mult,mult,2200,1600,12000,12000,kinetic,,refresh,1,
shock_pain,Болевой шок,move_mult,mult,650,650,6000,6000,none,,refresh,1,
rad_sickness,Лучевая болезнь,hp,flow,-600,-150,120000,60000,psi,ozk_suit,stack,5,
toxin_gas,Отравление хлором,hp,flow,-3000,-400,2000,2000,chemical,ip4_gasmask,refresh,1,
samosbor_spores,Споры Самосбора,psi,flow,-4000,-1000,3000,3000,psi,ip4_gasmask,refresh,1,
thermal_burn,Ожог,hp,flow,-1800,-900,8000,8000,thermal,,stack,2,
hypothermia,Переохлаждение,move_mult,mult,800,920,60000,60000,thermal,,refresh,1,
wet_soaked,Промок,move_mult,mult,900,900,45000,45000,none,,refresh,1,
drowning,Утопление,hp,flow,-8000,-8000,1500,1500,bio,,refresh,1,
adrenaline_rush,Адреналин,move_mult,mult,1280,1280,35000,35000,none,,refresh,1,
adrenaline_drain,Отходняк стимулятора,water,flow,-350,-350,40000,40000,none,,refresh,1,
bandage_patch,Перевязка (остановка крови),bleed_stack,instant,-3,-3,0,0,none,,refresh,1,heal
medkit_flow,Аптечка (лечение),hp,flow,5000,5000,6000,6000,none,,refresh,1,heal
antidote_cleanse,Антидот (нейтрализация),heal_mult,mult,1300,1300,30000,30000,none,,refresh,1,heal
hermetic_shelter,В гермоукрытии,shelter_flag,flag,1,1,1000,1000,none,,refresh,1,shelter
mob_water_regen,Водная регенерация,hp,flow,1300,1300,1000,1000,none,,refresh,1,
```

> **Ключевой системный выигрыш:**
> - **Кровотечение (`bleed_light` / `bleed_heavy`)** — при попадании пули с высоким уроном наносится не просто `-25 HP`, а шанс наложить `bleed_light` (и капать кровью пятнами `StainField`!). Перевязка (`bandage_patch`) снимает слоты со `stat == bleed_stack` / `id == bleed_*`.
> - **Укрытие от Самосбора (`hermetic_shelter`)** — зона с тегом `kRoomTagHermetic` + закрытая гермодверь (проверенная flood-fill, Раздел 6.5) вешает эффект `hermetic_shelter` на ЛЮБОЕ тело внутри. Литерал `playerSheltered = false` в `main.cpp` **умирает навсегда**!
> - **Поля среды (Ш4):** агрегат клетки (`kMediumLevelField`, `kMediumMobileField`) мапится через новую колонку `effect_id` в `data/materials.csv`: стоящий в хлоре получает `toxin_gas` (противогаз ИП-4 включает `alt_val`: `-400` вместо `-3000`!), погружённый с головой в воду — `drowning`, а водный монстр — `mob_water_regen` (убирает захардкоженный `0.13` из `main.cpp`!).

#### В. Точные POD-структуры C++23 (`[NEW]` `src/game/effects.h`)

```cpp
// [NEW] src/game/effects.h (ступень L7b — ниже combat/ai/guide, выше body_id/needs)
#pragma once
#include <cstdint>
#include "core/row_law.h"
#include "game/effect_table.h"  // [NEW] EffectId, EffectDef, ActorStat, EffectOp (T)

namespace giga::game {

enum class EffectSourceKind : std::uint8_t {
    World = 0,     // падение, газ, вода, самосбор (kWorldActor)
    Actor,         // другой актор (выстрел, удар, аура моба, медик)
    Item,          // еда, аптечка, стимулятор, перевязка
    Interactable,  // терминал, койка, станция
    Zone,          // комната/гермозона
};

// Один активный слот эффекта на теле. 24 Б, POD, без указателей, без декрементов!
// Срок проверяется строго вопросом: `tick - startTick < durTicks` (CANON S22.7, S29.2).
// Поток доставляется квантово через курсор `deliveredTicks` (как ActWindow::applyTicks).
struct EffectSlot {
    std::uint64_t startTick = 0;       //  0: сим-тик начала (или последнего refresh)
    std::uint32_t durTicks = 0;        //  8: длина окна в тиках; 0 = слот пуст
    std::uint32_t deliveredTicks = 0;  // 12: курсор доставленных тиков потока (для op==flow)
    std::int32_t  fracAccumE3 = 0;     // 16: дробный остаток квантов ×1000 (целочисленно, бит-точно!)
    EffectId      effectId = 0;        // 20: индекс в kEffectTable (u16)
    std::uint8_t  stacks = 0;          // 22: 1..max_stacks; 0 = слот неактивен
    std::uint8_t  flags = 0;           // 23: бит 0 = useAlt, биты 1..3 = EffectSourceKind
};

// Максимум одновременных эффектов на одном теле = 16 (степень двойки, GIGA_PO2).
// Вывод: 6 бывших статусов + 2 кровотечения + 2 травмы + 2 среды + 2 стимулятора + укрытие + запас = 16.
// 16 × 24 Б = 384 Б на тело (ровно ширина Inventory!). Крепится ЛЕНИВО —
// тело без единого эффекта занимает 0 байт в EnTT!
inline constexpr std::size_t kMaxActorEffects = 16;

struct ActorEffects {
    EffectSlot slots[kMaxActorEffects] = {};
    // Битовая маска занятых слотов (O(1) пропуск пустых через std::countr_zero).
    std::uint16_t activeMask = 0;
    // Кэшированные свернутые множители E3 (пересчитываются ТОЛЬКО при apply/expire,
    // чтение в encumbrance_step/combat стоит O(1) — одно чтение u16 без цикла!).
    std::uint16_t moveMultE3 = 1000;
    std::uint16_t aimMultE3  = 1000;
    std::uint16_t meleeMultE3 = 1000;
    std::uint16_t healMultE3 = 1000;
    std::uint16_t climbMultE3 = 1000;
    std::uint8_t  stateFlags = 0;      // бит 0 = rooted, бит 1 = sheltered
    std::uint8_t  pad_ = 0;
};

// Снимок для сейва v32: хранит ОСТАТОК (как ActingSnap в action.h), не абсолютный tick!
struct EffectSlotSnap {
    std::uint32_t durTicks = 0;
    std::uint32_t remainTicks = 0;
    EffectId      effectId = 0;
    std::uint8_t  stacks = 0;
    std::uint8_t  flags = 0;
}; // 12 Б/слот; сериализуются ТОЛЬКО активные слоты (count u8 + count × 12 Б)!

// Шов capability(actor, verb) — CANON S29.3 п.3 (единая дверь с множителями эффектов).
// Возвращает множитель E3 (1000 = норма, 0 = действие невозможно из-за травмы/эффекта).
std::uint16_t actor_capability_e3(const Registry& reg, Entity e, VerbId verb);

} // namespace giga::game

GIGA_ROW_BYTES(giga::game::EffectSlot, 24);
GIGA_ROW_BYTES(giga::game::ActorEffects, 400);
GIGA_ROW_BYTES(giga::game::EffectSlotSnap, 12);
```

#### Г. Алгоритмы `apply_effect`, `effects_step`, `apply_heal` и интеграция с `body_pace`

```cpp
// Псевдокод ключевых алгоритмов (без аллокаций, без float в накоплении):

// 1. apply_effect(reg, pool, bus, target, id, srcKind, srcEntity, tick, useAlt):
//    - Проверка gate_item: если def.gateItem != 0 и у target есть Inventory/Equipped с этим
//      предметом (в броне/руке/сумке по правилу), выставить useAlt = true.
//    - Если def.op == EffectOp::Instant:
//        * stat == hp && val < 0 -> apply_damage(reg, pool, bus, target, -val, def.channel, srcEntity)
//        * stat == hp && val > 0 -> apply_heal(reg, pool, bus, target, val, srcEntity, tick)
//        * stat == bleed_stack && val < 0 -> снять до |val| слотов bleed_light/bleed_heavy, пересчитать кэш
//        * stat == food/water/sleep/pee/poo -> needs_satisfy / прямое изменение бара с клампом
//        * return (слот не занимается!)
//    - Для длительных (flow / mult / flag):
//        * Найти слот с тем же effectId (слияние по паре адрес+эффект):
//          - refresh: newEnd = max(oldEnd, tick + durTicks); startTick = tick; durTicks = newEnd - tick;
//          - stack: stacks = min(def.maxStacks, stacks + 1); обновить срок;
//          - strongest: заменить, если новый |val - 1000| сильнее.
//        * Если нет — взять первый нулевой бит в ~activeMask (std::countr_one).
//          Если все 16 заняты — вытеснить слот с минимальным оставшимся временем (и напечатать предупреждение).
//        * Вызвать effects_recompute_cache(ae) -> обновляет moveMultE3, aimMultE3, stateFlags за O(popcount).

// 2. effects_step(reg, pool, bus, layer, tick):
//    - Итерировать reg.view<ActorEffects, Transform>() (только живые на layer, без Dead/Corpse).
//    - Проходить по битам mask = ae.activeMask (while (mask) { int i = countr_zero(mask); mask &= mask-1; }):
//        * due = min(tick - slot.startTick, slot.durTicks)
//        * Если def.op == EffectOp::Flow и due > slot.deliveredTicks:
//            dtTicks = due - slot.deliveredTicks; slot.deliveredTicks = due;
//            // Целочисленное квантование: rateE3 (в сек) * stacks * dtTicks / kSimHz (125)
//            // fracAccumE3 += rateE3 * stacks * dtTicks;
//            // int32_t whole = fracAccumE3 / (1000 * kSimHz);
//            // fracAccumE3 -= whole * (1000 * kSimHz);
//            // Применить whole через apply_damage / apply_heal / needs_delta (для HP<0 — через apply_damage!)
//        * Если tick - slot.startTick >= slot.durTicks:
//            сбросить бит i в ae.activeMask, slot.durTicks = 0, slot.stacks = 0, dirtyCache = true;
//    - Если dirtyCache: вызвать effects_recompute_cache(ae).

// 3. Интеграция с одной дверью темпа (S30 п.7 + S29.4):
//    В body_pace@src/game/encumbrance.h [MODIFY]:
//      float pace = baseNeedsPace * loadPace * agiPace;
//      if (const auto* ae = reg.try_get<ActorEffects>(e)) {
//          if (ae->stateFlags & kEffectFlagRooted) pace = 0.0f;
//          else pace *= (ae->moveMultE3 * 0.001f);
//      }
//    Результат: паутина, перелом, адреналин, шок и ломка работают на ЛЮБОМ теле (игрок, житель, моб)
//    одной строкой в body_pace, БЕЗ спец-веток для CameraTag!
```

#### Д. Спецификация `tools/gen_effect_table.py` `[NEW]` и миграция сейва `v31 → v32`
- Генератор парсит `data/effects.csv`, сверяет `gate_item` по `data/items.csv`, `capability_verb` по `data/verbs.csv`, `channel` по `DamageChannel` (любая опечатка = ошибка сборки!), генерирует `src/game/effect_table.h` (enum `EffectId`, `kEffectCount`, `EffectDef` POD) и `src/game/effect_table.cpp` (`kEffectTable`). Подключается к гейтам `tables_fresh` и `csv_columns`!
- **Миграция сейва `v31 → v32` (`src/game/save.{h,cpp}`):**
  - В `SaveState` (`run.sav`) удаляется старый блок `StatusSet` (только игрока).
  - Добавляется секция `EFFS` (для каждого воплощённого тела на активном этаже с `activeMask != 0`: `{NpcId id, u8 count, EffectSlotSnap[count]}` — 0 байт для здоровых тел!).
  - По `§89.1 п.8` совместимость с v31 не тянется: `kSaveVersion = 32`, старые v31 отклоняются чисто.

---

### 4.2. Шутер-система: Ш2б → Ш5 → Ш3 → Ш6 (от немых кукол к тактической перестрелке)

#### Шаг Ш2б: Заявка прицела `Aim`, один глаз и приоритет боя (`SteerRank`)
1. **Один глаз (`body_eye_pos@src/game/perceive.h` `[NEW]`):**
   - Сегодня в дереве две формулы глаза: `eyeOffset` (у камеры) и `pos.z + kEyeLiftM` (с буквой Z!).
   - Заменяется одной изотропной функцией: `vec3 body_eye_pos(const Transform& tr, const GravityFrame& gf, float heightM) { return tr.pos + gf.up * (heightM * 0.43f); }`. Читают `perceive`, `ranged_step`, `camera`, `sight_probe`.
2. **Заявка прицела `Aim` (`src/game/look.h` `[MODIFY]`):**
   ```cpp
   // [NEW] в src/game/look.h (ступень L7b)
   struct Aim {
       vec3 targetPos{0, 0, 0};     // куда навести ствол (включая вертикаль!)
       std::uint32_t tick = 0;      // штамп тика (как у Steer и HandTrigger — без сброса)
       float maxTurnRadSec = 5.5f;  // VIEW_MAXCHANGE (Q3): угловая скорость наведения из AGI!
   };
   GIGA_ROW_BYTES(giga::game::Aim, 20);
   ```
   - `look_step` (`src/game/look.cpp` `[MODIFY]`): для не-камерных тел если `Aim.tick == tick`, вращает 3D-вектор `Look` (yaw + pitch относительно `GravityFrame`, без зашитого Z!) к `wrap_delta3(eyePos, aim.targetPos)` со скоростью не быстрее `maxTurnRadSec * dt` (выводится из `RpgStats::agi`: `4.0f + agi * 0.35f` рад/с). Иначе поворачивает `Look` по направлению скорости (как сейчас).
3. **Приоритет боя в `SteerRank` (`src/game/guide.h` `[MODIFY]`):**
   - Было: `None < Walk < Chase < Feud < Errand < Patrol < Flee` (бой ниже дела и наряда — вооружённый житель шёл за чаем, игнорируя врага!).
   - Становится (CANON S25.11 п.2): `None < Walk < Errand < Patrol < Chase < Combat < Flee`. Угроза и бой старше быта и патруля, но уступают паническому бегству!

#### Шаг Ш3: Жители реально вступают в бой, целятся, стреляют, перезаряжаются и качают XP!

**Архитектура Ш3 (100% по S13, S25.11, S33 — никаких вторых реализаций выстрела!):**
1. **Восприятие (`perceive_step@src/game/perceive.cpp` `[MODIFY]`):**
   - Читает **битовую маску враждебности** `hostileMask` (записана L8, срезает U7 и 6 строк `faction`!) + личный слот обидчика `PersonalGrudge` (S27.17 п.4: «ударил меня → мой враг до смены этажа»).
   - **Накопитель обнаружения (`Senses::detect01`, Ш4-задел прямо в `Senses`):** растёт пропорционально `dt * lightAtTarget * distFactor * angleFactor`; порог `>= 1.0f` = «обнаружен». Убывает вне конуса. Это даёт естественное время реакции ~0.3–1.2 с (и стелс в темноте после саботажа щитка!).
   - Запоминает `Senses::lastSeenPos` и `Senses::lastSeenTick` (память UT99: при потере LOS враг не забывается мгновенно 6 секунд!).
   - Когда в `Senses` появился новый враг → сбрасывает таймер стаггера `AiBrain::stateTimer = 0` для немедленного перерешения суммы.
2. **Тактическое решение боя (`ai_combat_step@src/game/ai.cpp` `[MODIFY]`):**
   - Работает для ЛЮБОГО тела с `Decider::Resident` (не носителя камеры).
   - Условие входа: сумма S13 выбрала бой (агрессия + наличие ствола с патронами или ближнего оружия + HP выше порога паники + видимый или недавно виденный враг `Senses.foe`), **И** проверка исполнимости:
     - **Дальний бой:** в руке ствол (`equipped_hand`), в магазине или сумке есть патроны `def.ammo` (исправляет Л3: `ai_equip_step` не берёт пустой ствол, а берёт гранату/ближний бой если патроны вышли!), и луч `sub_march(eyePos, foeCenter)` чист (`losClear`) + не пересекает союзника на линии огня (проверка по конусу `dot > 0.96` среди видимых союзников ближе врага — урок Q3 `ai_dmq3.c`).
     - **Заявка прицела и баллистическая поправка:** подаёт `Aim{foeCenter + leadOffset + gravityComp}` в `look_step`.
     - **Спуск через единую дверь (`HandTrigger`):** как только угол между текущим `Look` и направлением на врага меньше `kAiFireConeRad` (выводится из разброса + дистанции, ~8°) → вызывает `hand_trigger(reg, e, tick, handBit)`!
     - **Вскидка (телеграф S22):** колонка `windup_ms` в `weapons_ranged.csv` (для игрока 0 мс, для тяжёлых пулемётов/гранатомётов 150–400 мс, либо телеграфный замах ИИ `kAiAimHoldTicks`) даёт игроку честный момент увидеть вскинутый ствол и нырнуть за угол!
     - **Перезарядка и гранаты:** `ranged_step` автоматически запускает `kActReload` при пустом магазине; если враг спрятался за углом (`!losClear`, но `tick - lastSeenTick < 3*kSimHz`) и в руке/сумке есть граната (`ranged_is_thrown`), житель бросает её в `lastSeenPos` через `HandTrigger`!
     - **Укрытие и движение в бою (S30 п.5):**
       - Если есть линия огня на удобной дистанции (6..24 м) — заявляет `SteerRank::Combat` `target_hold()` (или шаг вбок к ближайшей стене-укрытию в своей зоне).
       - Если нет линии огня (враг скрылся) — `steer_pursue` к `lastSeenPos` (через граф зон, если в другой зоне!).
       - Если кончились патроны и нет ближнего оружия → `p.armed = false` → сумма S13 естественно роняет `Combat` и поднимает `Flee`!
3. **Снос мусора (Ш3 cleanup):**
   - Вырезаются `kFeudShare`, `kHuntShare`, `kFeudRadius`, `kHuntRadius`, `kFeudMinHpPct` (пол урона 50% — костыль против отсутствия лечения; теперь у жителей есть аптечки Ш2!), `faction_feud_step` (весь функционал вражды переехал в `ai_combat_step` + `perceive_step` — срезает **U6**!).
   - В `projectile_step` удаляется аллокация `std::vector<Hit>` в горячем пути (заменить на стековый/членный буфер фиксированного капа).

#### Шаг Ш5: Контент Блейма (живые стрелки у кромки бездны)
- В `src/game/floors/blame/blame_gen.cpp` `[MODIFY]`: объявить 3D-зоны `FloorRooms` на карнизах, мостах и пастях у пропасти (не только в лобби лифта!) с глаголами `patrol`/`work`/`wander` → доселение S26 автоматически расставит там вооружённых Диких из `loadouts.csv`.
- **Прямая проверка сцены владельца:** игрок выходит на карниз Блейма → Дикий с АК на противоположной стороне пропасти (куда пешком 200 м обхода, но прямая `sub_march` 22 м чиста!) замечает игрока накопителем обнаружения, разворачивает `BodyParts` и АК в руках, вскидывает, и открывает огонь трассерами через бездну с рикошетами и карвом бетона вокруг игрока!

#### Шаг Ш6: Ближний бой (`melee_step`) и бросок (`throw_step`) для ЛЮБОГО тела + снос приоритета камеры
1. **Лечение бага владельца «кулак сквозь жителя» (`src/game/combat.cpp` `[MODIFY]`):**
   - `player_melee_step` переименовывается в **`melee_step`** и перестаёт искать `CameraTag`.
   - Работает для ЛЮБОГО тела с `HandTrigger` на руке, где `hand_verb(item) == HandVerb::Swing`.
   - **Выбор цели единым проходом:** проверяет **ВСЕ живые тела** (`NpcRef` И `MobRef`, кроме `self`, без `Dead`/`Corpse`) в конусе `kMeleeFacingDot` и дистанции `weaponReach + kMeleeReachSlack` (через `CellBins` O(1), не перебор всего мира!), плюс проверку `sub_march` (не бьёт сквозь стену!), и берёт **ближайшую** цель.
   - **Канал урона из таблицы:** берёт `melee_def(item).channel` вместо хардкода `DamageChannel::Kinetic` (чинит §2а спеки 09!).
   - **Публикация деяния `strike`:** при попадании по живому человеку (`NpcRef`) вызывает `deed_publish(bus, actor, kVerbStrike, victim, pos, tick)` и вешает на жертву `PersonalGrudge{actor}`! Свидетель видит драку, портит репутацию комнаты и гнёт матрицу фракций; ударенный житель сразу отвечает огнём или кулаками!
   - Если в конусе нет живых тел — бьёт субвоксели по `sub_march` (с порогом выносливости `kCarveEnduranceInv = 1/4` из S16.5).
2. **Бросок и мобы в ту же дверь:**
   - `player_throw_step` → `throw_step`, читает `HandTrigger` у любого тела (игрок и ИИ бросают гранаты одной функцией).
   - Мобы с дальнобойной атакой (`mobs.csv` получает ссылку `ranged_id` в `weapons_ranged.csv`) идут через ту же `ranged_step` с честной проверкой `sub_march` (больше не стреляют сквозь стены!).
   - **Снос приоритета камеры:** в `projectile_step` и `nearest_prey` удаляются ветки «проверить `CameraTag` первым» — пуля бьёт ближайшее тело на отрезке (а с S31 — первый атом тела в сетке).

---

### 4.3. Фракция игрока (CANON S19, поправка владельца 2026-12-01)

**Дефект сегодня (`src/game/faction.h`, `src/game/faction_relations.cpp`):**
- `enum class Faction` имеет 5 значений (`Citizens=0..Wild=4`).
- 6-я строка матрицы (`kFactionPlayerRow = 5`) назначается **не полем `pool.faction(id)`**, а флагом `NpcPlayer` внутри `rel_row(pool, id)`.
- Следствие: **физически невозможно, чтобы второй NPC принадлежал к фракции игрока** — ни напарник, ни наёмник, ни спасённый союзник, ни своя база! А `kMobVsFaction[5]` (-100) вообще недостижима, потому что `body_row` читает `pool.faction(id)` ∈ 0..4!

**Каноническая реформа (совместно с Ш3 и срезом U7):**
1. **`[MODIFY]` `src/game/faction.h` (ступень `T`):**
   - Добавить 6-е значение в `enum class Faction : std::uint8_t`:
     ```cpp
     enum class Faction : std::uint8_t {
         Citizens = 0,
         Liquidators,
         Cultists,
         Scientists,
         Wild,
         Player,      // [NEW] Фракция игрока (в начале он один, затем может нанимать/вербовать!)
         Count
     };
     inline constexpr std::size_t kFactionCount = static_cast<std::size_t>(Faction::Count); // 6
     inline constexpr std::size_t kRelFactionCount = kFactionCount; // 6 — больше нет "+ 1"!
     ```
   - Цвет `Faction::Player` в `faction_color`: стальной/янтарно-оливковый (`{0.82f, 0.86f, 0.42f}`, не красный — красный зарезервирован за Самосбором!). Имя: `"Отряд игрока"` / `"Одиночка"`.
   - **`kMobVsFaction[6]`** становится полностью достижимым: `body_row == rel_row == static_cast<uint8_t>(pool.faction(id))`! Два разных индексатора (`rel_row` vs `body_row`) **сливаются в одно число `pool.faction(id)`**.
2. **Битовая маска врагов (срезает U7 и 6 строк `faction` в `perceive`):**
   - В `NpcPool` (или в компоненте тела `FactionHostility { uint8_t mask; }` `[NEW]` на ступени L7a) / глобальном массиве-снимке `uint8_t kHostileRowMask[6]` ступень **L8** (`faction_relations.cpp`) при каждом `reset()` и `add_mutual()` пересчитывает 6-байтовую таблицу масок: бит `b` в `rowMask[a]` выставлен ⟺ `rel.hostile(a, b)`.
   - `faction_relations_sync_step` (L8) копирует `rowMask[pool.faction(id)]` в поле `hostileMask` воплощённых тел (или `NpcPool::hostileMask_`).
   - `perceive_step` (L7) проверяет враждебность **без включения `faction_relations.h`**: `(aMask & (1u << bFaction)) != 0 || grudge.attacker == bEntity`!
3. **Дипломатия, найм и предательство (геймплейный выхлоп на 100+ часов):**
   - На старте игры запись игрока получает `pool.set_faction(playerId, Faction::Player)` (он один в своей фракции; к Гражданам/Учёным/Ликвидаторам стартует в `+50`, к Диким `-50`, к Культистам `0`).
   - **Найм напарника через существующую систему разговора (`conversation.h`) + бартер (`barter.h`):** заплатил жителю сумму (выведенную из его уровня `RpgStats::level` и стоимости его сумки) или вылечил его при свидетельстве (`kVerbHeal`) → `pool.set_faction(allyId, Faction::Player)`!
   - **Ноль нового кода для поведения напарника:** напарник автоматически наследует `hostileMask` фракции `Player`, НЕ попадает в дружественный огонь ИИ (проверка союзника на линии огня в Ш3!), прикрывает игрока огнём в перестрелке на Блейме, и его убийство врагом гнёт матрицу фракций через свидетеля S19!
   - **Предательство:** если игрок сам бьёт/грабит члена своей фракции (или союзников при свидетелях) → свидетель понижает отношение или `PersonalGrudge` выгоняет напарника обратно в исходную фракцию (`pool.set_faction(id, prevFaction)`), и тот открывает огонь по игроку!

---
## 5. ЖИВОЙ ИИ, ЭМЕРДЖЕНТНЫЙ СОЦИУМ (S13 / S19 / S21 / S30) И ХОЛОДНЫЙ МИЛЛИОН (S6)

### 5.1. Схлопывание «двух мозгов»: Единый решатель S13bis на всех 20 глаголах

На HEAD `a68a2492` у агента де-факто работают **две несогласованные оценочные машины**:
1. **Таблица 20 глаголов + выбор места (`data/verbs.csv`, `place_interest@src/game/place.h`, `agent_pick_goal@src/game/place.cpp`)** — честный скалярный функционал $\sum_{v} d_v \cdot \text{offer}_v(r) - \text{cost}(r)$ по комнатам `FloorRooms`.
2. **13 рукописных полиномов в `score_intents@src/game/ai.cpp` (`AiIntent`: Idle/Wander/Forage/Drink/Sleep/SeekShelter/Flee/Attack/Socialize/Guard/Work/Barter/Loot)** — параллельная иерархия, которая выбирает намерение отдельно от вектора предложения комнат и затем пытается склеить его с `place_interest`. В итоге житель может получить `AiIntent::Forage` из `score_intents`, не найти ближайшего ресурса по ручному поиску и залипнуть в `Wander`, хотя в соседнем бине `FloorRooms` лежит контейнер с глаголом `eat`.

**Закон S13bis:** решатель ровно **один** — единый вектор спроса `Demand[kVerbCount]` (размер = `kVerbCount = 20` из `data/verbs.csv`, **0 захардкоженных размеров**) + локальные тактические оверрайды боя/угрозы на верхних рангах `SteerRank`.

#### 5.1.1. Точная математика спроса по всем 20 глаголам (`data/verbs.csv`)

Вся функция `compute_agent_demand` `[NEW]` (`src/game/agent_demand.h`, ступень **L7b**, чистая функция без мутаций мира, 0 аллокаций) заполняет массив `int16_t demand[kVerbCount]` (диапазон `0..1000`, масштаб `×1000` для целочисленной детерминированности) из POD-компонентов тела (`Needs`, `Health`, `ActorEffects`, `RpgStats`, `PersonalInventory`, `Senses`, `ActorMemory`, `SamosborPhase`, `NpcPool` traits/profession/experience/wealth):

| № | Глагол (`verbs.csv`) | Формула спроса $d_v \in [0, 1000]$ | Главный эмерджентный драйвер и порог |
|---|---|---|---|
| 0 | `eat` | $\text{clamp}(1000 \cdot (1 - \text{hunger}/1000)^{1.8}, 0, 1000) \cdot (1 + 0.3 \cdot [\text{bagFood} == 0])$ | Нелинейный рост (кривая $x^{1.8}$): при сытости >75% спрос <80 (житель занимается делом), ниже 25% взлетает >600 и перебивает работу. |
| 1 | `drink` | $\text{clamp}(1100 \cdot (1 - \text{thirst}/1000)^{2.0}, 0, 1000)$ | Круче голода ($x^{2.0}$): **бег (`Climb::pace = Run`) тратит воду (S30)** — сбежавший из перестрелки житель реально бежит искать воду! |
| 2 | `sleep` | $\text{clamp}(950 \cdot (1 - \text{rest}/1000)^{1.6}, 0, 1000) \cdot \text{nightBonus}$ | $\text{nightBonus} = 1.35$ в тёмную фазу светоцикла ($2^{19}$ тиков, S27.14), $0.75$ в светлую. В критической усталости (<10%) перебивает всё кроме боя и Самосбора. |
| 3 | `relief` | $\text{clamp}(1000 \cdot (1 - \text{bladder}/1000)^{2.5}, 0, 1000)$ | Резкий пик в конце: до 80% почти ноль, при <15% пробивает 750 — житель бросает пост и бежит искать туалет (или позорится на месте при свидетелях S19!). |
| 4 | `heal` | $\text{clamp}(1000 \cdot (1 - \text{hp}/\text{maxHp}) + 250 \cdot [\text{bleed}] + 200 \cdot [\text{fracture}] + 150 \cdot [\text{rad/toxin}], 0, 1000)$ | Срабатывает от S29 `ActorEffects`! Без S29 житель ждал падения HP; теперь при кровотечении он сразу ищет бинт/медика до смерти. |
| 5 | `shelter` | $\text{samosborPhase} \in \{\text{Warning}, \text{Active}\} \text{ ? } 1000 : \text{clamp}(600 \cdot \text{panic01}, 0, 700)$ | При `SamosborPhase::Warning` (30 с до удара) **абсолютный приоритет 1000** — вся толпа этажа срывается на бег (`Run`) в ближайшие комнаты с `kRoomTagHermetic`! |
| 6 | `hide` | $\text{clamp}(900 \cdot \text{fear01} \cdot (1 - \text{bravery01}) \cdot [\text{hp} < 0.45 \cdot \text{maxHp} \lor \text{ammo} == 0], 0, 950)$ | Прятаться в тёмных/закрытых комнатах, когда ранен, без патронов или трусливый (`trait.courage`). |
| 7 | `light` | $\text{clamp}(450 \cdot [\text{inDarkRoom}] \cdot (1 - \text{hasFlashlight}) + 300 \cdot [\text{powerCut}], 0, 650)$ | Если игрок расстрелял электрощиток (`PowerGridState`), жители со страхом темноты тянутся к оставшимся освещённым зонам или факелам/фонарям! |
| 8 | `trade` | $\text{clamp}(350 \cdot \text{surplus01} + 250 \cdot \text{needUnmetByBag} + 300 \cdot [\text{prof} == \text{Trader}], 0, 800)$ | Возникает, когда у жителя есть лишний лут (`surplus01 > 0.3`) ИЛИ нужный предмет отсутствует в сумке, а в кошельке (`wealth`) есть деньги. |
| 9 | `work` | $\text{clamp}((220 + 280 \cdot \text{industrious01}) \cdot \text{shiftWorkBonus} \cdot (1 - \text{wealthSat01}), 0, 650)$ | Днём («смена», S27.14) рабочие/учёные тянутся к станкам/терминалам; богатые (`wealthSat01 → 1`) работают меньше, бедные — отчаяннее. |
| 10 | `craft` | $\text{clamp}(400 \cdot [\text{hasRecipeMaterials}] \cdot (1 + 0.5 \cdot \text{xpCraft01}), 0, 700)$ | Опыт в `craft` (`verbs-xp.md`) усиливает склонность к ремеслу (петля специализации: кто умеет — тот и делает!). |
| 11 | `guard` | $\text{clamp}((300 + 400 \cdot [\text{prof} == \text{Guard/Liquidator}]) \cdot (1 + 0.4 \cdot \text{floorDanger01}), 0, 850)$ | Ликвидаторы и охранники патрулируют комнаты своей фракции, особенно при росте опасности этажа и после недавней стрельбы (`NoiseField`). |
| 12 | `pray` | $\text{clamp}((150 + 550 \cdot [\text{faction} == \text{Cultists}]) \cdot (1 + 0.5 \cdot \text{psiStress01}), 0, 850)$ | Культисты регулярно собираются у алтарей/реликвий; при падении PSI (после Самосбора) даже гражданские начинают искать утешение. |
| 13 | `talk` | $\text{clamp}(320 \cdot (1 - \text{social}/1000) \cdot (1 - \text{panic01}), 0, 600)$ | Подпитывает обмен слухами (`rumour.h`) и знакомства (`Relationship`) в живом социуме. |
| 14 | `loot` | $\text{clamp}((180 + 450 \cdot [\text{prof} == \text{Looter/Wild}]) \cdot (1 - \text{encumbrance01}) \cdot (1 + 0.5 \cdot [\text{nearbyCorpse}]), 0, 820)$ | Мародёры и голодные жители бросаются оббирать свежие трупы и контейнеры (и могут быть застуканы свидетелем S19!). |
| 15 | `hunt` | $\text{clamp}((250 + 500 \cdot [\text{isMob} \lor \text{prof} == \text{Hunter}]) \cdot \text{armed01} \cdot \text{hp01}, 0, 900)$ | Идёт в паре с Ш3: вооружённый боец или хищный моб ищет добычу в комнатах с высокой активностью (`НАРОД`). |
| 16 | `nest` | $\text{clamp}(700 \cdot [\text{isMob}] \cdot (1 - \text{alert01}) \cdot [\text{inLight}], 0, 850)$ | Мобы вне охоты тянутся к тёмным комнатам (`kRoomTagNest` + `СРЕДА` темнота от обесточки!). |
| 17 | `strike` | **Боевой глагол (Ш6):** в `demand` не тянет в комнату — используется для учёта опыта ближнего боя (`verbs-xp.md`) и деяний в `Chronicle`. |
| 18 | `shoot` | **Боевой глагол (Ш3):** учитывает опыт стрельбы (О1–О5) и тактическое преимущество комнат с укрытием/обзором. |
| 19 | `live` / `travel` | **Фоновый/мета-глагол (О3):** накапливается в макросиме и при поездках лифтом; `travel` > 500 у мигранта направляет жителя в ближайший лифт `2×2` (`fast_hub_cell`), чтобы физически уехать с этажа! |

> [!IMPORTANT]
> **Точное количество и индексы глаголов берутся ТОЛЬКО из сгенерированного `kVerbCount` и констант `kVerbEat`, `kVerbDrink`, ..., `kVerbStrike`, `kVerbShoot` (`src/game/verb_table.h` из `data/verbs.csv`).** Перед кодингом `compute_agent_demand` рабочий агент обязан проверить точные slug-имена в `data/verbs.csv` и при необходимости добавить недостающие строки (`hide`, `nest`, `travel`) в CSV + перегенерировать `tools/gen_verb_table.py`, сохраняя `ctest source_rules` зелёным!

#### 5.1.2. Снос `score_intents` без потери управляемости

Порядок замены (строго аддитивно за 2 тикета):
1. `compute_agent_demand` заполняет `Demand[kVerbCount]`, а `agent_pick_goal@src/game/place.cpp` выбирает целевую комнату `RoomId` и доминирующий глагол `dominantVerb` (тот $v$, чей вклад $d_v \cdot \text{offer}_v(r^*)$ максимален в победившей комнате $r^*$).
2. Сопоставление `dominantVerb` → тактическое действие на месте (`serve_step@src/game/serve.cpp`):
   - `eat`/`drink`/`heal` → съесть из сумки (если есть) ИЛИ взять из контейнера/трупа/пропа в комнате `r*` и употребить через S29 `apply_effect` / `apply_action`.
   - `sleep` → лечь у пропа с глаголом `sleep` (койка/матрас) → эффект `resting` (восстановление `rest`, поза `Pose::Prone` / `Sleep`).
   - `relief` → подойти к проп-унитазу (`relief`) → сброс `bladder`; если `bladder == 0` и туалета нет → инцидент на месте (`kVerbRelief` в шину → свидетель S19 вешает штраф к `RoomRecord::rep` и репутации).
   - `shelter` → добежать до `kRoomTagHermetic`, закрыть ближайшую гермодверь (`door_close`) за 5–10 с до `SamosborPhase::Active`!
   - `trade` → подойти к торговцу в комнате → выполнить атомарную сделку `barter_execute` (с учётом новых частичных стопок из Раздела 3.4).
   - `loot` → открыть ближайший труп/незапертый контейнер → переложить самые ценные предметы (по `value/weight`) в `PersonalInventory`.
3. После проверки в живом `--shot` (метрика `[ai]` распределение глаголов: минимум 6 разных ненулевых глаголов за 60 с на Хрущах, 0 залипаний в `Idle`), `score_intents` и 13 полиномов в `ai.cpp` удаляются целиком (`git diff` отрицательный!).

---

### 5.2. Интеграция опыта/богатства (`verbs-xp.md` О1–О6) и походки S30

Сейчас (`a68a2492`) инфраструктура `verbs-xp.md` (О1–О5) **уже сидит в коде** (`xp.h`, `wealth`, `[rank]` в HUD, сейв v31), но часть производителей деяний пуста и квесты (О6) не посажены:

1. **Недостающие производители деяний (чтобы О1–О5 реально качались в игре):**
   - `kVerbStrike`: публикуется в `melee_step` (Ш6, Раздел 4.2) при попадании любого тела.
   - `kVerbShoot`: публикуется в `projectile_step` при попадании выстрела (для игрока и для стреляющего жителя Ш3!).
   - `kVerbHeal`: публикуется в `apply_action` / `apply_effect` (S29), когда актёр лечит себя или другого (`beneficiary != actor` даёт ×2 XP и `WitnessEvent::Helped`!).
   - `kVerbTrade`: публикуется в `barter_execute` обеим сторонам сделки (величина = $\max(1, \text{dealValue} / 50)$).
   - `kVerbCraft`: публикуется в `craft_execute` при сборке рецепта.
   - `kVerbLoot`: публикуется в `container_take` при взятии предмета из трупа/тайника (не из своего кармана).
   - `kVerbLive` / `kVerbTravel`: начисляются в `MacroSim::step` (О3) ПОСЛЕ исправления календаря S27.14 (раздел 5.6).
2. **Данные рождения О4б (`data/loadouts.csv`):**
   - В `population.cpp` при заселении мира каждому холодному жителю с возрастом `age` и профессией начисляется стартовый профиль опыта пропорционально возрасту ($\text{xp}[v] \propto \max(0, \text{age} - 16) \cdot w_{\text{prof}}[v]$) и стартовый кошелёк `wealth`. Старый ветеран-ликвидатор на -36 этаже сразу рождается 6–8 уровня с высоким `shoot`/`guard` и дорогим стволом, а 19-летний новобранец на 0 этаже — 1 уровня с ломом.
3. **Квесты О6 = чистые предикаты над `Chronicle` + оплата сделкой S14.2 (`[NEW] src/game/quest.h`, ступень L7d):**
   - **Никаких заскриптованных квестовых графов и диалоговых деревьев!** Квест — это 32-байтный POD-контракт, который житель-заказчик выдаёт в `conversation.h` на основе своего НЕУДОВЛЕТВОРЁННОГО спроса:
     ```cpp
     // [NEW] src/game/quest.h (ступень L7d)
     enum class QuestKind : std::uint8_t {
         DeliverItem = 0, // принести ItemId × count (вытекает из дефицита комнаты/сумки заказчика)
         KillTarget,      // убить конкретного моба/врага (NpcHandle или MobKind на этаже)
         ClearRoom,       // снизить число врагов в RoomId до 0
         RepairOrCut,     // восстановить/перебить щиток PowerGrid в зоне
         EscortToLift,    // довести заказчика живым в кабину 2×2
         Count
     };
     struct QuestContract {
         NpcHandle giver = kInvalidHandle;   // 4 Б (кто выдал — проверено поколением!)
         std::uint32_t targetId = 0;         // 4 Б (ItemId / NpcHandle / RoomId / cellKey)
         std::uint64_t issuedTick = 0;       // 8 Б (граница в Chronicle!)
         std::uint32_t rewardWealth = 0;     // 4 Б (обещанная сумма из кошелька заказчика)
         std::uint16_t rewardItem = 0xFFFFu; // 2 Б (или предмет-награда)
         std::uint16_t neededCount = 1;      // 2 Б
         std::int16_t  floorZ = 0;           // 2 Б
         QuestKind     kind = QuestKind::DeliverItem; // 1 Б
         std::uint8_t  status = 0;           // 1 Б (0=Active, 1=Ready, 2=Done, 3=Failed)
         std::uint8_t  pad_[4] = {};         // 4 Б
     };
     static_assert(sizeof(QuestContract) == 32);
     static_assert(std::is_trivially_copyable_v<QuestContract>);
     ```
   - Проверка выполнения — **один проход по `Chronicle` с `entry.tick >= q.issuedTick`** (или проверка наличия предмета в сделке `BarterOffer`). Оплата идёт реальным переводом `wealth` / предметов из инвентаря заказчика (если заказчик умер до сдачи — `pool.handle_valid(giver) == false` → квест честно провален, можешь пойти и забрать награду с его трупа!).
4. **Походка S30 и спираль «Бег → Жажда → Истощение»:**
   - Все тела (игрок, жители, гуманоидные мобы) используют единую формулу `body_pace@src/game/encumbrance.h` с двумя режимами `Climb::pace` (`Walk = 1.35 м/с`, `Run = 6.0 м/с`).
   - Правило выбора темпа у ИИ (`ai_choose_pace` `[NEW]`):
     - `Run`: фаза `SamosborPhase::Warning`/`Active` (до укрытия), активный бой (`ai_combat_step` при смене укрытия/преследовании), бегство (`fear01 > 0.65`), экстренная нужда (`bladder < 100`).
     - `Walk`: патруль, торговля, прогулка, работа, перегруз > 85%, эффект `fracture` или `exhaustion` (S29 запрещает `Run` через флаг `kEffNoSprint`!).
   - **Инвариант замера (S30):** прогон 120 с на Хрущах без Самосбора обязан показывать >85% времени жителей в спокойной походке `Walk` (1.35 м/с — живой квартал, а не бегающий муравейник!), и мгновенный взлёт >70% в `Run` в момент сирены `SamosborPhase::Warning`!

---

### 5.3. Профессии как AI-модули (S27.8 / S27.17 п.1) и часы этажа (S15.4)

По канону S27.8 / S27.17 п.1, профессия — **НЕ** второй ИИ и не дерево `if/else`, а **модификатор спроса + поставщик услуг/товаров**, втыкаемый в единый решатель:

| Профессия (`Profession`) | Модификатор `Demand[]` | Производимый вклад в комнату/социум | Эмерджентный эффект при исчезновении (смерти всех представителей этажа) |
|---|---|---|---|
| **Медик (`Medic`)** | `+heal` (для союзников), `+craft` (бинты/антидоты), `+work` в медпункте | Лечит раненых союзников в радиусе 4 м (`apply_action` с `beneficiary = wounded`), продаёт медикаменты через бартер. | Раненые в стычках жители перестают получать помощь и вымирают от S29 кровотечений — этаж пустеет. |
| **Ликвидатор / Охрана (`Liquidator` / `Guard`)** | `+guard`, `+shoot`, `+hunt` (при `NoiseField` > порог) | Реагирует на звуки выстрелов и крики свидетелей S19, задерживает/стреляет в преступников, защищает блокпосты. | В квартале начинается разгул мародёров и диких; торговые точки теряют защиту. |
| **Торговец (`Trader`)** | `+trade`, `+light`, пониженный `+travel` (держит лавку) | Стоит в комнате со своим контейнером-прилавком (`owner = trader`), принимает сделки `BarterOffer`, скупает трофеи. | Игроку и жителям негде обменять хабар на патроны/еду — растёт локальный голод. |
| **Мародёр (`Looter`)** | `+loot`, `+hide`, повышенная толерантность к отрицательной `RoomRecord::rep` | Первым прибегает на шум боя спустя 5–10 с после затихания, раздевает трупы, вскрывает бесхозные ящики. | Прямой конкурент игрока за лут с только что убитого босса или перестрелки фракций! |
| **Культист (`Cultist`)** | `+pray`, низкий `+shelter` при `SamosborVariant::Meat/Istotit` | Собирается в святилищах, может **саботировать гермодвери** в начале Самосбора («впустить Сбор» — страшнейший хоррор-сюжет!). | Меньше диверсий, но пропадает источник редких артефактов/стимуляторов культа. |
| **Техник / Рабочий (`Worker`)** | `+work`, `+craft`, `+light` | Чинит выбитые щитки `PowerGridState` (спустя 120 с после саботажа, если жив и есть инструмент!), крафтит расходники. | Обесточенный игроком квартал остаётся тёмным навсегда → в него заселяются мобы (`nest`). |

**Часы модуля этажа (S15.4):** каждый модуль читает единый мировой тик `simTick` через `world_time(simTick)` (`shiftPhase01 = (simTick & ((1<<18)-1)) / 262144.0f`, `isNight = (simTick & (1<<18)) != 0`). Жители сами сдвигают спрос `work` (светлая смена) ↔ `sleep`/`talk` (тёмная смена) без жёстких скриптов расписания.

---

### 5.4. Замыкание 6 слагаемых комнаты (S12.4), репутация места, паника и баррикады

В `src/game/room_supply.h` сейчас живы только 3 из 6 слагаемых предложения комнаты: `ОБЪЯВЛЕНО` (`declaredArchetypes`), `ОСНАЩЕНИЕ` (`kPropVerbs`) и `ЗАПАС` (`kItemVerbs`). Оставшиеся 3 слагаемых (`СРЕДА`, `ФОРМА`, `НАРОД`) и `RoomRecord::rep` замыкаются в **O(1) per room** без скана мира в тике:

```cpp
// [NEW] Расширение RoomRecord (src/game/room.h, ступень L2 — растёт с 8 Б до 16 Б, плотный POD)
struct RoomRecord {
    std::int16_t  rep = 0;         // 0..2:  репутация комнаты (witness_step: +лечили / -убивали)
    std::uint16_t owner = 0;       // 2..4:  текущий владелец (0=ничья, 1..6=фракция)
    std::uint16_t supplyIdx = 0;   // 4..6:  слот в FloorRooms::supplies
    std::uint16_t occupants = 0;   // 6..8:  живых тел внутри + идущих сюда (НАРОД)
    std::uint8_t  light01 = 128;   // 8..9:  СРЕДА: освещённость 0..255 (обновляется при power_cut/лампах)
    std::uint8_t  hazard01 = 0;    // 9..10: СРЕДА: опасность (Самосбор/газ/радиация, 0..255)
    std::uint8_t  intact01 = 255;  // 10..11: ФОРМА: целостность стен/гермоконтура (255=цела, <200=пролом)
    std::uint8_t  panic01 = 0;     // 11..12: НАРОД: локальная паника 0..255 (затухает каждый тик)
    std::uint8_t  hostileMask = 0; // 12..13: НАРОД: битовая маска фракций, чьи бойцы сейчас внутри
    std::uint8_t  doorCount = 0;   // 13..14: ФОРМА: сколько дверей на периметре комнаты
    std::uint8_t  doorClosed = 0;  // 14..15: ФОРМА: сколько из них закрыто
    std::uint8_t  pad_ = 0;        // 15..16
};
static_assert(sizeof(RoomRecord) == 16);
static_assert(std::is_trivially_copyable_v<RoomRecord>);
```

**Как эти поля работают в `place_interest` и `place_cost` (`src/game/place.cpp`):**
1. **`СРЕДА` (`light01`, `hazard01`):**
   - Вклад в глагол `light`: `+light01 * 2` (погасил щиток → `light01` упал до 0 → люди уходят, мобы получают бонус `+(255 - light01) * 2` к глаголу `nest`!).
   - Вклад `hazard01`: прибавляет к `place_cost` штраф `+hazard01 * 4` для всех не-культистов/не-мобов.
2. **`ФОРМА` (`intact01`, `doorClosed`):**
   - Вклад в `shelter`: комната даёт предложение `shelter` **ТОЛЬКО если** `(tags & kRoomTagHermetic) != 0 && intact01 >= 240`. Пробил взрывом дыру в стене бункера → `intact01` падает на 60 → жители в ужасе видят, что бункер больше НЕ укрытие, и бегут искать другой!
   - **Баррикадирование в `SamosborPhase::Warning`:** первый житель, забежавший в `kRoomTagHermetic` за `< 10 с` до `Active` (или последний, когда `occupants >= room_capacity / 2`), вызывает `door_close` на незакрытой двери комнаты (`doorClosed < doorCount`)! Если игрок опоздал — дверь захлопнется прямо у него перед носом, и придётся её взламывать или бежать в другое крыло!
3. **`НАРОД` (`occupants`, `panic01`, `hostileMask`) и `RoomRecord::rep`:**
   - Перенаселение (`occupants >= room_capacity`): мягкий штраф в `place_cost`, кроме `shelter` (в Самосбор набиваются как сельди!).
   - **`RoomRecord::rep` наконец обретает читателя:** для мирных (`prof != Looter && faction != Wild`), отрицательная `rep < 0` добавляет к `place_cost` величину `(-rep) * 3` — после резни в столовой жители часами обходят её стороной (а мародёры, наоборот, получают бонус `+min(200, -rep)` к глаголу `loot`!).
   - **Анти-лавинное демпфирование паники (`ai_panic_publish_step`):** раньше заражение паникой могло самовозбуждаться (`A` пугает `B`, `B` пугает `A` бесконечно). **Жёсткое правило:**
     - Источник первичной паники = только физическое событие (выстрел/взрыв в `NoiseField`, видимый труп, враг в `Senses`, `SamosborPhase::Warning`).
     - Заражение от соседа в комнате (`RoomRecord::panic01`) затухает с коэффициентом передачи $\alpha = 0.65$ (`panic_in = 0.65 * room.panic01`) и экспоненциальным спадом $\tau = 8\text{ с}$ (`panic *= exp(-dt / 8)`). Так как $\alpha < 1$, самовозбуждающаяся петля математически невозможна (спектральный радиус $< 1$), а волна паники по коридору честно затухает через 2–3 комнаты.

---

### 5.5. Живые социальные петли S19, слухи и фикс коллизии `NoiseField`

1. **Закрытие всех 6 социальных инцидентов S19 в `witness.cpp`:**
   - **Убийство / нападение (`kVerbStrike` / `kVerbShoot` / `NpcDied`):** свидетель понижает матрицу `FactionRelations` (если жертва — союзник свидетеля) и поднимает `PersonalGrudge` (если свидетель — друг жертвы по `Relationship` > +30!).
   - **Воровство (`kVerbLoot` из контейнера с `owner != 0 && owner != actorFaction`):** свидетель кричит (`NoiseSource::Alarm`), сбивает `FactionRelations` на `-15` и вешает `PersonalGrudge` владельца/охраны.
   - **Вандализм / саботаж (`carve` стены в комнате с `owner != 0` или уничтожение щитка `PowerGridState`):** при свидетеле — штраф репутации `-10` и срабатывание реакции `Guard`!
   - **Публичное унижение (`relief` вне туалета на глазах свидетелей):** штраф `RoomRecord::rep -= 15`, мгновенная генерация слуха `RumourKind::Scandal` (жители в разговорах вспоминают, кто обоссался в столовой!), снижение `Relationship` у свидетелей.
   - **Спасение (`kVerbHeal` на другом актёре):** `+20` в `Relationship` + `+5` к фракции + рост `RoomRecord::rep += 10` + слух о спасителе!
2. **Слухи (`src/game/rumour.h`, `rumour_text`):**
   - Добавить `vendor_kind_for(ItemId)` и перевести `rumour_text` на полные 6-аргументные шаблоны (кто, где/этаж, что сделал, при каком Самосборе, какой товар в дефиците у какого торговца), чтобы разговоры в толпе несли **реальную разведывательную ценность для игрока** («На -14 этаже после Мокрого Сбора у медика кончились бинты, скупает втридорога!»).
3. **Фикс коллизии ID актёра в `src/game/noise.h` (`Noise::actor`):**
   - Сейчас `Noise::actor` — голый `uint32_t`, куда одни места пишут `NpcId` (`0..1048575`), а другие — `static_cast<uint32_t>(entt::entity)` (`0..4095`). При пересечении числовых значений свидетель/моб путает источник звука с чужим жителем!
   - **Лечение:** унифицировать `Noise::actor` в единый тегированный `ActorKey` `[NEW]` (`src/game/actor_key.h`, класс `T` таблиц, 4 Б POD: верхние 2 бита = род `00=World, 01=NpcId, 10=MobEntity, 11=PropEntity`, нижние 30 бит = ID). Снимает класс багов «выстрел моба повесили на жителя #12».

---

### 5.6. Холодный Миллион (S6 / `macro_sim.cpp`) и единый календарь (S27.14 / S27.18)

#### 5.6.1. Исправление календаря и сохранение `simTick`

На `a68a2492` в `main.cpp:9818` стоит `kMacroPeriodTicks = 250`, а в `macro_sim.h` — `daysPerTick = 7`: за 2 реальные секунды проходит 7 игровых дней (~1000× ускорение, 1 год за 104 секунды реальной игры!). Кроме того, `simTick` не сохраняется в `run.sav` (`save.h:253`).

**Канонический календарь (CANON S27.14 / S27.18, все периоды — степени двойки, битовые маски вместо делений):**

| Единица времени | Тиков (125 Гц) | Реальное время | Смысл в симуляции |
|---|---|---|---|
| **Макрошаг (`kMacroStepTicks`)** | $2^8 = 256$ | 2.048 с | Один вызов `MacroSim::step` (`(simTick & 0xFFu) == 0`). Заменяет `kMacroPeriodTicks = 250`. |
| **Смена (`kShiftTicks`)** | $2^{18} = 262\,144$ | 34.95 мин | 1 рабочая/сонная смена (1024 макрошага). 1 цикл сна жителя. |
| **Светоцикл (`kDayCycleTicks`)** | $2^{19} = 524\,288$ | 69.9 мин | 2 смены: светлая + тёмная (расписание щитов освещения и сна). |
| **Цикл / Год (`kYearCycleTicks`)** | $2^{22} = 4\,194\,304$ | 9.32 ч | 16 смен = 8 светоциклов = 1 календарный год старения в Хрущёвке (`16 384` макрошагов). |

- **`daysPerTick` заменяется на точный дробный шаг:** 1 макрошаг = $\frac{2^8}{2^{22}} = \frac{1}{16384}$ года!
- **`simTick` сохраняется в `SaveState` (`save.h` v32, 8 Б `uint64_t`)** — уходит костыль перебазирования `Chronicle` при загрузке (`save.h:253`), а светоцикл и возраст макросима не сбрасываются после F9!

#### 5.6.2. Бюджетная $O(\text{budget})$ демография на 1 000 000 записей (убийство линейного скана)

Сейчас `MacroSim::step` (`macro_sim.cpp:280-345`) в КАЖДЫЙ макрошаг (раз в 2 с) проходит **все `pool.count()` записей целиком** — при 1 000 000 холодных жителей это гарантированный хитч 15–40 мс каждые 2 секунды!

**Инженерное решение — ленивое доначисление по курсору `demographyCursor_` + `lastVisitStep_` (2 Б на строку):**
1. Заменяем `std::vector<std::uint16_t> ageDays_` (2 Б/строку) на две плотные колонки:
   - `std::vector<std::uint16_t> ageSubYear_` (2 Б/строку, $0..16383$ макрошагов внутри года — **ровно $2^{14}$**, переполнение `>= 16384` означает `+1` год возраста!).
   - `std::vector<std::uint16_t> lastVisitStep_` (2 Б/строку, младшие 16 бит `tick_`, дельта $\Delta = \text{uint16\_t}(\text{tick\_} - \text{lastVisitStep\_}[id])$ выдерживает до 65 535 макрошагов = 4 полных цикла-года между визитами!).
2. За один макрошаг `MacroSim::step` обрабатывает строго `budget = params.demoRecordsPerTick` записей (по умолчанию `4096` записей → **< 0.08 мс/шаг независимо от 10k или 1M населения!**; полный круг по 1M записей = 244 макрошага = ~8.3 минуты, т.е. $\Delta = 244 \ll 65535$).
3. При визите записи `id`:
   - Вычисляем точное прошедшее число макрошагов $\Delta = (\text{tick\_} - \text{lastVisitStep\_}[id]) \bmod 65536$, `yearFrac = float(Δ) / 16384.0f`.
   - Доначисляем возраст `ageSubYear_[id] += Δ`, прокручиваем годы, проверяем смертность по `1 - (1 - yp)^yearFrac` (точная формула независимости от шага визита — **скорость старения и смертности математически не зависит от размера населения!**).
   - **О3 фоновый опыт (`verbs-xp.md`):** если житель пережил $\Delta$ макрошагов, добавляем фоновый опыт `live` (и `travel`, если он завершил `Journey`) прямо в его холодный `NpcPool` лист!
4. **При воплощении жителя на этаже (`embody_crowd`):** если `lastVisitStep_[id]` отстал от `tick_`, делаем мгновенный catch-up для этой одной записи (O(1)) до текущего `tick_` — игрок никогда не увидит «отставшего по возрасту» жителя.

#### 5.6.3. Шов «Холодный Миллион ↔ Активный Этаж» и популяция мобов этажей (S27.6)

1. **Живые мигранты на резидентном этаже:**
   - Сейчас в `macro_sim.cpp:483` приземление `Journey` вызывает `pool.set_floor(j.id, j.toFloor)`, и если `j.toFloor == currentFloor`, прибывший житель молча остаётся холодным до перезагрузки этажа.
   - **Решение:** `MacroSim::step` возвращает компактный список `std::vector<NpcId> arrivedOnActiveFloor` (передаём `int activeFloor` в `step`, обычно 0..2 записей за тик).
   - На главном потоке после макрошага (если игрок НЕ в лифте и кабина свободна) прибывший мигрант **воплощается прямо в одном из 4 лифтов `2×2` (`fast_hub_cell`)** — двери лифта шипят, открываются, и из кабины выходит настоящий новый житель с багажом и новостями с другого этажа!
   - Обратный путь: житель, у которого глагол `travel` победил в решателе, доходит до кабины лифта, закрывает дверь, **сворачивается в холодный пул (`fold_back`)** и запускает `Journey` в `MacroSim`!
2. **Макро-популяции мобов этажей (CANON S27.6):**
   - Добавляем в `MacroSim` лёгкую плотную таблицу `FloorMobEco` (`[NEW]`, 32 Б × 255 слотов этажей = **8 КиБ на весь небоскрёб!**): для каждого этажа хранит `uint16_t biomass`, `uint16_t killsRecent`, `uint8_t nestCount`, `uint8_t dominantMobKind[4]`, `uint8_t danger01`, `uint32_t lastSamosborTick`.
   - Если игрок устроил геноцид мобов на этаже `-26`, `biomass` и `danger01` падают — на следующее посещение (или через макрошаги) на этом этаже реально меньше мобов, а в соседних этажах растёт миграция людей сюда! И наоборот: заброшенный этаж без людей постепенно зарастает биомассой мобов после Самосборов!

---

## 6. ЛИФТ-ЛИМБ 2×2 (`CabinManifest`), ФИЗИКА ТРУПОВ (§64), РАЗРУШЕНИЕ (`carve_roll`), GPU-АЛЛОКАТОР СТРАНИЦ (S16.9) И РЕЖИССЁР САМОСБОРА

### 6.1. Лифт-лимб 2×2 и `CabinManifest`: бесшовная поездка с попутчиками и грузом (S9 / S27.12 / S27.17 п.5)

На HEAD `a68a2492` лифтовая машина в `main.cpp:4137-4257, 5497-5603` уже умеет асинхронно собирать мир в `Prebuilding`, разносить шаги посадки по кадрам (`SwapRefresh → SwapDoorsNav → SwapUpload → WaitFresh`) и открывать створки по уровню `nav.ready() && !mediumPass.wakes_pending() && !voxelMirror.entry_upload_pending()`.

**Но остаются 4 критических системных дыры:**
1. **Одиночный перенос (`ride_elevator@src/game/elevator.cpp`):** переносится ТОЛЬКО один `Entity player`! Если ты зашёл в кабину с наёмным напарником (S19), бросил на пол кабины ящик с хабаром, затащил раненого друга или туда забежал хрущ-монстр / залетела горящая граната — в момент `unload` старого этажа `floor_stream.cpp:614-622` **безжалостно уничтожит или свернёт всё, кроме носителя `CameraTag`**!
2. **Дублирование входа (`shotRide` vs `arrive_after_ride`):** дев/скриншотный проезд `shotRide` в `main.cpp` идёт отдельной веткой мимо штатной лифтовой машины.
3. **Устаревшее имя параметра `dir` в `ride_elevator`** (на деле принимает знаковый `delta = toFloor - fromFloor`, что путает читателей).
4. **Нет лифтовых кризисов (`PSEUDOLIFT` / аварийная остановка между этажами / перегрузка кабины).**

#### 6.1.1. POD-спецификация `CabinManifest` (`[NEW] src/game/cabin_manifest.h`, ступень L7c)

Объём кабины на узле `hub ∈ [0..3]` жёстко задан инвариантом столба (`fast_travel.h`): центр макроклетки `(hubCx, hubCy) = fast_hub_cell(hub)`, радиус шахты `kFastShaftR = 1` (внутренность кабины: `3×3` клетки минус стены = точный 3D-бокс `[cx-1..cx+1] × [cy-1..cy+1] × [h..h+2]` относительно входного яруса `LiftEntrance::h`, обёрнутый тороидально `wrap_delta`!).

```cpp
// [NEW] src/game/cabin_manifest.h (ступень L7c)
inline constexpr std::size_t kCabinMaxPassengers = 64u;
inline constexpr std::size_t kCabinMaxLooseCells = 27u; // 3×3×3 макроклеток кабины

struct CabinPassenger {
    Entity       e = entt::null;    // 4 Б: живая сущность (NpcRef / MobRef / RigidBody / Projectile / PropOf)
    vec3         localOffset{};     // 12 Б: точное смещение от опорного центра пола кабины (в метрах!)
    vec3         vel{};             // 12 Б: сохраняем скорость (брошенная граната летит дальше!)
    NpcId        npcId = kInvalidNpc; // 4 Б: если житель — нужно pool.set_floor(id, dstFloor)!
    std::uint8_t kind = 0;          // 1 Б: 0=Player, 1=Npc, 2=Mob, 3=RigidProp/Item, 4=Projectile
    std::uint8_t pad_[3] = {};      // 3 Б
};
static_assert(sizeof(CabinPassenger) == 36);
static_assert(std::is_trivially_copyable_v<CabinPassenger>);

// Субвоксельный снимок сыпучих/жидких сред внутри 3×3×3 макроклеток кабины (вода, кровь, щебень на полу кабины!)
struct CabinCellMedia {
    std::int8_t  dx = 0, dy = 0, dz = 0; // смещение от центра кабины (-1..+1, 0..+2)
    std::uint8_t hasMobile = 0;
    std::uint8_t subMat[512] = {};       // только не-статические атомы (статика кабины штампуется новым этажом)
};

struct CabinManifest {
    int           hub = -1;
    int           srcFloor = 0;
    int           dstFloor = 0;
    vec3          srcOrigin{};      // мировой центр пола кабины отправления
    vec3          dstOrigin{};      // мировой центр пола кабины прибытия
    std::uint32_t count = 0;
    CabinPassenger passengers[kCabinMaxPassengers] = {};
    // Идентификаторы цепей рагдоллов (RigidBody::chain), чья хотя бы одна часть внутри кабины —
    // чтобы труп не разрезало пополам при переносе, тянем всю связную цепь!
    std::uint32_t carriedChains[16] = {};
    std::uint8_t  chainCount = 0;
};
```

#### 6.1.2. Алгоритм бесшовного переноса (ноль заморозки симуляции в кабине!)

1. **Захват (`cabin_capture` в момент `take_prebuilt`, сразу ПОСЛЕ `leave_current_floor` save-снимка и ДО `unload`):**
   - Проходим по `reg.view<Transform>()` на `srcLayer`. Сущность попадает в `CabinManifest`, если:
     - `wrap_delta` от `srcOrigin` лежит в полугабаритах внутренней кабины `(|dx| <= 2.6f, |dy| <= 2.6f, -0.2f <= dz <= 5.6f)`, И НЕ является статической дверью/якорным пропом шахты (`!reg.all_of<DoorPartTag, WallAnchorTag>(e)`).
     - Если сущность имеет `RigidBody::chain != 0` — запоминаем `chain` в `carriedChains[]` и вторым проходом включаем все звенья этой цепи (чтобы не порвать `JointLink` на полпути!).
   - **Важный нюанс сохранения старого этажа (`leave_current_floor`):** пропы/трупы/мобы, попавшие в `CabinManifest`, помечаются тегом `InLiftTransitTag` `[NEW]` ДО записи `floor_N.sav`, чтобы `save_floor` НЕ сохранил их копию на старом этаже (иначе при возврате обратно возникает дюп предметов и клонирование трупов!).
2. **Транзит (`cabin_transfer` в `ride_elevator_manifest`, заменяя одиночный `ride_elevator`):**
   - Переводит **всех** `passengers[0..count)` одним проходом на `dstLayer`:
     - `tr.layer = dstLayer;`
     - `tr.pos = wrap3(dstOrigin + p.localOffset, kWorldExtent);` (сохраняя точное положение внутри кабины до миллиметра — **камера вообще не дёргается при свапе этажа!**).
     - Для каждого `NpcRef`: `pool.set_floor(p.npcId, dstFloor)` и добавление `p.e` в `modules_[dstModule].bodies` (чтобы последующий `unload(dstFloor)` знал о попутчиках!).
     - Для каждого `MobRef` и `RigidBody`: `rigid_wake_body(reg, p.e)` и переиндексация `PropOf` в `dstLayer` (с инкрементальным `supply_prop_at` при выходе из кабины).
   - Убирает `InLiftTransitTag`.
   - `FloorStreamer::unload(srcFloor)` (строка `floor_stream.cpp:585`) уже пропускает сущности с `tr.layer != srcLayer`, поэтому все пассажиры кабины **автоматически выживают без единого костыля в `unload`!**
3. **Защита от вращения и ориентации входа (`LiftEntrance::side`):**
   - Если у этажа отправления проём кабины смотрел на `+x` (`side=0`), а у этажа прибытия — на `-y` (`side=3`), `cabin_transfer` **НЕ поворачивает игрока насильно** (чтобы не ломать вестибулярку и не рвать бесшовность), а открывает соответствующую створку нового этажа (`doors.lift[hub]` уже знает свой `side`!) — игрок сам слышит, с какой стороны заскрипела и разъехалась стена!
4. **Аварийные события лифта (`PSEUDOLIFT` / застревание):**
   - При старте поездки на глубоком этаже (`|dstFloor| >= 20` или при активном Самосборе) с малой вероятностью (или от саботажа `PowerGridState` на узле лифта) лифт входит в фазу `LiftRide::Stalled` `[NEW]` на 4–8 секунд: гаснет лампа кабины (аварийный красный свет), скрежет металла, а в редких случаях `SamosborVariant::Maronary` перенаправляет `liftDst` на случайный незаблокированный этаж («лифт увёз не туда»)!
5. **Чистка долгов лифта:**
   - Переименовать параметр `int dir` → `int floorDelta` в `ride_elevator@src/game/elevator.h`.
   - Унифицировать `shotRide` в `main.cpp` через единую функцию `start_lift_ride` / `arrive_after_ride` (убираем дублирующий путь прибытия).

---

### 6.2. GPU-аллокатор страниц (S16.9 / §76.6): Смерть `open_frontier` R=6 и кольцевой банк слотов

#### 6.2.1. Честный статус на 2026-12-01 (не повторяем уже решённое!)

Из прямого чтения `src/render/gpu_medium_pass.h`, `src/render/voxel_mirror.cpp` и `problems.md §76 / §89.5`:
- **УЖЕ СДЕЛАНО:** динамический размер пула VRAM (`fit_pool_@voxel_mirror.cpp`: 64 МиБ Хрущи / 1024 МиБ Падик), двухэтажный DMA readback (`*Dev_` → `*Back_`), Ход A (директория нагрузки `applyCarried_`), Ход B (держ-решётка `holdGrid_` 16³ + `collapseCursor_`), Ход D (`occPatchBuf_`), Ход E (канал запроса страниц `pageReqDev_`/`pageReqBack_`), Ход I (`fillBuf_`), стохастический бюджет `kBudgetDefault = 131072u`, детектор застревания колонн (`colEdge_`/`colStill_`).
- **ЧТО ЖЁСТКО ЗАПРЕЩЕНО ВЛАДЕЛЬЦЕМ (`problems.md §89.5`, `markoaudit/plans/INDEX.md:328-342`):**
  - ❌ **ЗАПРЕЩЁН** GPU-управляемый free-list (разрывает 1:1 идентичность слотов между CPU `SubField`, сейвом и GPU!).
  - ❌ **ЗАПРЕЩЁН** искусственный VRAM-cap ниже `kMacroCells` (потолок пула выводится из числа макроклеток `kMacroCells`, не из константы мегабайт).
- **ЧТО РЕАЛЬНО ОСТАЛОСЬ БОЛЕТЬ:**
  1. **`open_frontier` R=6 (`gpu_medium_pass.h:147, 335-341`):** на CPU превентивно сканирует `13×13×13 = 2197` соседей вокруг каждой живой клетки и выделяет ~1000 пустых однородных air-страниц/сек (~1 МБ/с инфляции пула за сессию!), чтобы материя не упёрлась в нестраничную клетку.
  2. **Потолок `kRbSlotCap = 8192` (`gpu_medium_pass.h:69`):** при обрушении/крупном потопе на Падике живое множество > 8192 клеток переполняет окно обратного шва (`rbWindowWarned_`), задерживая доставку изменений на CPU.
  3. **186 216 немаскированных статических атомов (CANON S16.10):** часть генераторов этажей оставляет субвоксельные материалы без установленного бита в `SubMask`, из-за чего `floor_awaken` и автомат тратят лишние страницы и работу.

#### 6.2.2. Каноническая архитектура S16.9: CPU-банк свободных слотов (`freeSlotRing_`) + GPU `atomicAdd`

Схема 100% следует трём закрытым развилкам владельца от 2026-09-30:

1. **Единственный владелец номеров слотов = CPU `SubField`:**
   - В начале кадра (в `GpuMediumPass::refill_free_bank`, до `record_substeps`) CPU гарантирует, что в GPU-буфере `freeBankBuf_` лежит минимум `kFreeBankTarget = 4096` свободных `slotId` (зарезервированных в `SubField::free_list_` и занулённых в VRAM пачкой `kModeFill` / `vkCmdFillBuffer`, без привязки к какой-либо макроклетке!).
   - В `counters_` добавляется пара слотов: `kCntFreeHead` (текущий курсор выдачи на GPU) и `kCntFreeCap` (сколько слотов доступно в банке на этот кадр).
   - В дополнение к банку заводится компактный журнал выдач `allocLogDev_` / `allocLogBack_` (`struct PageAllocEntry { uint32_t cellIdx; uint32_t slotId; };`, 8 Б × 4096 = 32 КиБ).
2. **Мгновенное выделение страницы прямо в `medium_sim.comp` (ноль `open_frontier` R=6!):**
   - Когда в фазе `move` (Margolus-блок) атом хочет шагнуть в соседнюю макроклетку `nbrCi`, у которой `pageIndex[nbrCi] == kUniformSlot`:
     - Вместо провала и записи в `pageReqDev_` (с латентностью 1–2 кадра!), шейдер делает атомарный захват слота:
       ```glsl
       // Атомарно занять клетку (защита от гонки 2 соседних блоков на одну nbrCi)
       uint prev = atomicCompSwap(pageIndex[nbrCi], kUniformSlot, kAllocatingSentinel);
       if (prev == kUniformSlot) {
           uint idx = atomicAdd(uCnt[kCntFreeHead], 1u);
           if (idx < uCnt[kCntFreeCap]) {
               uint slot = freeBank[idx];
               // Распаковать однородный материал клетки (воздух/вода/...) в pagePool[slot] — 64 uint64
               fill_uniform_page(slot, cellUniformMat[nbrCi]);
               memoryBarrierBuffer();
               pageIndex[nbrCi] = slot;
               allocLog[idx] = uvec2(nbrCi, slot);
           } else {
               // Банк исчерпан за кадр (катастрофа >4096 новых клеток за 16 мс) —
               // откатываем сентинел и падаем на существующий Ход E (pageReqDev_).
               pageIndex[nbrCi] = kUniformSlot;
               push_page_request(nbrCi);
           }
       }
       ```
3. **Синхронизация с CPU на следующем кадре (`apply_readback`):**
   - CPU читает `allocLogBack_` (ровно `min(freeHead, freeCap)` пар `(cellIdx, slotId)` — обычно 0..50 штук, **< 0.01 мс!**) и регистрирует `SubField::bind_preallocated_slot(cellIdx, slotId)`. **1:1 идентичность `slotId` между CPU, GPU и сейвом сохраняется абсолютно!**
   - **`open_frontier` R=6 и 256 КиБ `frontierDone_` удаляются целиком!** Экономия: **-4..8 мс на входе и -1 МБ/с утечки пула страниц!**
4. **Схлопывание однородных страниц через 8 тихих подтиков (один полный цикл Margolus):**
   - По решению владельца 2026-09-30: порог схлопывания = **8 тихих подтиков** (`kCollapseQuietSubsteps = 8u`, отличается от `kSleepSubsteps = 16u`!).
   - Когда `collapseCursor_` (Ход B) видит страницу, у которой все 512 атомов одного материала (`uniform`) и `quiet >= 8` (и нет активной маски `holdGrid_` в этой области), CPU освобождает `slotId` обратно в `SubField::free_list_` (откуда он на следующем кадре пополнит `freeBankBuf_`!) и пишет `kUniformSlot` в `pageIndex`.
   - **Результат:** пул страниц выходит на **стационарное плато** (даже за 10-часовой прогон с тысячами разрушений количество занятых страниц не растёт бесконечно!).
5. **Чистка 186 216 немаскированных статических атомов (S16.10):**
   - Добавить в `floor_awaken@src/world/floor_awaken.cpp` инвариант-проверку (и гейт в `world_test`): для каждой макроклетки после `generate_floor` любой атом, чей `sub_material != kMatAir` и чей материал статичен (`flow == 0`), обязан иметь бит `1` в `SubMask`. Найти 2–3 генератора (обычно стыки лестниц/дверей/окон в `khrushi`/`padic`), которые пишут материал без маски, и запереть регрессию `ctest`.

---

### 6.3. Физика трупов (§64), статическое трение (§64в), `ZoneFlow` (§89.4) и тело из 32 частей (S28.7 / S31)

#### 6.3.1. Честный статус `src/sim/rigid.cpp` на 2026-12-01

Код `rigid.cpp` уже далеко впереди сентябрьских диагнозов:
- ✅ Самостолкновение цепи (`rbA.chain == rbB.chain`) выключено (§64а).
- ✅ Пузырь присутствия F1 (`suspended` + `quietTicks`) и ранний пропуск мёртвых связей `liveLinks` (1.467 → 0.088 мс на 1000 трупах) работают (§64б).
- ✅ Разделённый импульс шарнира `project_point_joint`, контактное проецирование `contact_project`, демпфирование кручения `damp_point_joint`, совмещённый цикл `chainContacts` и передача опоры по суставу (`touchedTick`) уже внедрены (2026-11-25, И1б).
- ✅ Мусорные хаки `kStictionRate` и `kJointSlop` снесены владельцем 2026-09-30.

**Что реально нужно довести в физике и навигации:**

1. **Хвост сверхплотной кучи (64+ трупа в 0.7 м яме):**
   - В сверхплотной вклиненной куче, где 2 соприкасающиеся цепи взаимно зажаты между полом и чужими звеньями, позиционная проекция `contact_project` и `project_point_joint` могут осциллировать с амплитудой ~2–4 мм, не давая `quietTicks` дойти до 32.
   - **Инженерное лечение (без люфта и без хаков!):**
     - Ввести **цепочечное усыпление по кинетической энергии цепи** (`chain_sleep_step` `[NEW]` в конце `rigid_body_step`): если для всех звеньев одной `chain` средняя энергия $\frac{1}{N}\sum (\|v_i\|^2 + \|\omega_i\|^2 r_i^2) < kSleepV^2$ и хотя бы одно звено имеет `touchedTick` на протяжении `kSleepAfter = 32` тиков → вся цепь засыпает синхронно (обнуляя микрошум всех 7–32 звеньев разом, без пинг-понга будильников между головой и тазом!).
     - Добавить **угловые пределы сустава (cone limit)** в `JointLink` (`float maxConeRad = 3.14159f`, 4 Б, default $\pi$ = без ограничения для верёвок; для шеи/локтей/коленей — реальные анатомические конусы 0.7..1.8 рад) через ту же позиционную проекцию `quat_integrate` — трупы перестанут выворачивать колени и шеи наизнанку и будут ложиться естественнее и устойчивее!
2. **Статическое трение как физический закон (§64в — строго двухфазно по правилу замера!):**
   - **Проблема:** ящик съезжает с наклона 25° одинаково на бетоне ($\mu = 0.671$, угол покоя $\arctan(0.671) = 33.9^\circ$) и на щебне ($\mu = 0.735$, угол $36.3^\circ$), потому что без накопленного тангенциального импульса (warm-starting) каждый подшаг начинается с $j_t = 0$.
   - **Фаза 1 (Обязательный бенчмарк-суррогат ДО написания солвера):** замерить в стенде `world_test` цену открытой хеш-таблицы контактного кэша (`ContactCache`, фиксированный массив 4096 слотов, 0 аллокаций, ключ `uint64_t = mix(entityA, entityB, sphereIdxA, sphereIdxB)`) на 512 бодрых телах. Гейт принятия: оверхед `< 0.08 мс/тик`.
   - **Фаза 2 (Warm-starting + конус покоя Кулона):** хранить накопленные `(jnAccum, jtAccumVec3)` на контактный ключ (TTL = 2 тика), применять warm-start с множителем `0.85f` в начале итераций, и зажимать суммарный тангенциальный импульс в конус $\|J_t\| \le \mu_{\text{static}} J_n$ ($\mu_{\text{static}} = 1.15 \cdot \mu_{\text{pair}}$ из `material_hardness`).
   - **Приёмочный тест (физический оракул, не мутационный фейк):** ящик на наклонной плите 25° из бетона ($\mu = 0.671$) **стоит** (`dx < 0.005 м` за 5 с), а на 38° — **скользит**; на льду/масле ($\mu = 0.15$) скользит уже при 12°!
3. **Снос отклонённого капа `kZoneFlowMaxPlanes = 16u` (`problems.md §89.4`):**
   - В `src/game/zone_nav.h:317-362` всё ещё живёт `kZoneFlowMaxPlanes = 16u` и 7 векторов `overflow*` с бинарным поиском `std::lower_bound` в `ZoneFlow::at()`!
   - **Тикет чистки:** убрать `kZoneFlowMaxPlanes` и все 7 `overflow*` векторов; `ZoneFlow::planes = g.maxDegree`, `ZoneFlow::at(slot, cell)` становится **одним плоским чтением массива $O(1)$** без ветвлений и бинарного поиска (`dir[slot * kMacroCells + cell]`). При RAM 8 ГБ и «dense over sparse» (`AGENTS.md`) лишние 10–20 МБ на хаб-этаже бесплатны, а горячий шаг ИИ становится чисто $O(1)$!
4. **Дорожная карта тела из 32 частей (S28.7) и поатомного попадания (S31):**
   - Поднять `kMaxBodyParts` с `8` до `32` (подготовка к полному скелету: голова, шея, грудь, живот, таз, 2 плеча, 2 предплечья, 2 кисти, 2 бедра, 2 голени, 2 стопы + **2 слота-сокета рук `handR`/`handL` для S32 П2** + 4 слота навесного снаряжения/рюкзака/каски!).
   - Для **S31 (поатомное попадание в часть тела):** при попадании пули (`projectile_step`) проверять не один общий AABB тела, а пересечение луча с локальными OBB частей `BodyParts` (в мировых осях через `part.q`) — попадание в голову даёт `×2.5` урона и S29 `concussion`, попадание в ногу вешает `fracture` (`kEffNoSprint`), попадание в руку может выбить оружие из слота `handR` (роняя настоящий проп на пол по S32 П2!).

---

### 6.4. Разрушение (`carve_roll`), удельная энергия удара и структурное обрушение плит

#### 6.4.1. Честный статус `carve_roll` (CANON S16.5 / `problems.md §89.5`)

`src/world/destruct.cpp:739-749` **уже реализует порог усталостной прочности:**
```cpp
// УЖЕ В КОДЕ (destruct.cpp:739-749):
// kCarveEnduranceInv = 4 -> если power * 4 < hardness, урон строго 0!
```
И владелец **явно запретил** добавлять колонку `contact_area_cm2` в `data/items.csv` («Один закон для всех материалов, без новой колонки; ролл слеп к форме удара»).

**Чего НЕ хватает прямо сейчас:**
Вызывающие стороны (`combat.cpp` ближний бой, `projectile_step`, `impact.cpp` падающие пропы) передают в `CarveOp::power` грубые константы, а не **физическую плотность энергии в точке удара**!

**Закон расчёта `CarveOp::power` ДО входа в `carve_roll` (ноль новых колонок CSV!):**
Для любого удара (пуля, кулак, кувалда, брошенный кирпич, взрыв) вызывающий вычисляет удельную энергию из уже существующих физических параметров (`mass_g`, `size_*_m` из `items.csv` / `props.csv`, скорость $v$):
$$A_{\text{contact}} = \max\Big(A_{\min},\ \text{minFaceArea}(\text{half})\Big), \qquad E_{\text{density}} = \frac{\frac{1}{2} m v^2}{A_{\text{contact}} \cdot k_{\text{norm}}}$$
- **Кулак** ($m_{\text{eff}} = 3\text{ кг}$, $v = 8\text{ м/с}$, $A \approx 60\text{ см}^2$): $E_{\text{density}} \approx 16$ → против бетона (`hardness = 120`, порог `120 / 4 = 30`) `16 < 30` → **0 урона по бетону!** Против гнилой доски/стекла (`hardness = 25..40`) `16 > 6..10` → **ломает с 2–3 ударов!**
- **Кувалда / лом** ($m = 5\text{ кг}$, $v = 12\text{ м/с}$, узкая кромка $A \approx 8\text{ см}^2$): $E_{\text{density}} \approx 450$ → крошит кирпич и бетон!
- **Винтовочная пуля** ($m = 0.01\text{ кг}$, $v = 800\text{ м/с}$, калибр $A \approx 0.5\text{ см}^2$): $E_{\text{density}} \approx 6400$ → выбивает субвоксельные воронки в бетоне и пробивает тонкие перегородки!
- **Тот же закон работает для падающих пропов (`Impact` в `rigid.cpp`)** — тяжёлый сейф, упавший с 10 метров, реально проламывает гнилой деревянный пол этажа ниже!

#### 6.4.2. Изотропное структурное обрушение плит (`detach_judge_cells` → `CarveProposalQueue`)

Сейчас `detach_judge_cells@src/world/destruct.h` уже умеет находить оторванные островки статики после карва, но:
1. Не учитывает **опорную несущую нагрузку** (перекрытие, держащееся на одном-единственном угловом субвокселе над 12-метровым пролётом, висит вечно!).
2. При обрушении больших масс может мгновенно завалить `kRbSlotCap` и создать лавину в 1 кадр.

**Инженерный план усиления (`src/world/structural_stress.h` `[NEW]`, ступень L1 ядра `world/`):**
- **Локальный BFS-оракул опоры по грязному региону (режим 2, строго `regime_down(world.gravity())` — 100% изотропно по S1!):**
  - Запускается ТОЛЬКО на клетках, где карв удалил статические атомы (0 работы в спокойные тики!).
  - В окне $9 \times 9 \times 9$ макроклеток вокруг удалённого атома проверяется расстояние по связной статике до ближайшей «несущей опоры» (клетки, подпёртой в направлении `regime_down` сплошной колонной или защищённым каркасом `kProtectLift`).
  - Если у перекрытия из материала с прочностью на растяжение `tensileSpanCells = clamp(hardness / 20, 1, 6)` расстояние до опоры превысило `tensileSpanCells` (например, игрок выбил 2 несущие колонны в комнате Хрущей!) → перекрытие ставится в **`CarveProposalQueue`** с фазовым треском:
    - **0.0–0.8 с (телеграф):** звук треска бетона (`NoiseSource::Crack`), сыплются мелкие частицы пыли (`VerletPass` particles), падает `RoomRecord::intact01`.
    - **0.8 с (обвал):** волновая конверсия висячих статических атомов в подвижный щебень (`kMatRubble` с порцией $\le 256$ макроклеток/тик, чтобы не забить `freeBankBuf_`!) + пробуждение `rigid_wake_dirty_cells` → **потолок реально рушится на головы мобов или врагов, давя их физическим `Impact` уроном и засыпая коридор щебнем!**

---

### 6.5. Режиссёр Самосбора, честная 3D-герметичность (`playerSheltered`) и живой `PowerGridState`

#### 6.5.1. Честная 3D-герметичность укрытия (`[NEW] src/game/shelter.h`, ступень L6)

Убираем стыдную заглушку `bool playerSheltered = false;` (`src/app/main.cpp:6916`)!
Закон герметичности вытекает напрямую из геометрии мира и дверей (никакого фейкового «если стоит в зоне, значит спасён» — **если ты не закрыл гермодверь или в стене пролом, Самосбор прольётся внутрь!**):

1. **Функция `room_check_hermetic(const World& w, const FloorRooms& fr, RoomId rid)`** (запускается событийно при `door_open`/`door_close`/`carve` в клетках комнаты или её периметра, а также один раз в момент `tr_.sealed` для комнат с живыми телами — **0 работы в обычном тике!**):
   - Если `(fr.room_tags(rid) & kRoomTagHermetic) == 0` → `false` (обычная комната без гермоконтура не держит давление Сбора, хотя снижает урон вдвое, если закрыта).
   - Запускается ограниченный 3D-залив по субвокселям воздуха (`SubMask` бит == 0) от точки внутри `rid` с жёстким лимитом `kMaxHermeticVoxels = 32768` (объём ~512 м³, выполняется за `< 0.15 мс` с плоским `static thread_local` кольцевым буфером без аллокаций!):
     - Если залив доходит до любой клетки вне `rid` (через открытую дверь, проломленную стену или выбитую вентиляцию) → **утечка обнаружена!** Записываем `fr.records[rid-1].intact01 = 120` (или `0`), герметичность = **`false`**!
     - Если залив замкнулся целиком внутри боксов `rid` (все двери закрыты плотными субвоксельными полотнами `Doorway::leaf`, все стены целы) → герметичность = **`true`**!
2. **Применение на всех телах (игрок не особенный!):**
   - На тике `tr_.sealed` цикл проходит по **всем** живым `NpcRef` и `MobRef` на слое (не только по `player`!):
     - Читаем `RoomId rid = room_at_pos(fr, tr.pos)`.
     - Кэшируем результат `room_check_hermetic` на этот тик (максимум 5–15 занятых комнат → < 2 мс раз за весь цикл Самосбора!).
     - Если не укрыт → вешаем S29 эффект `samosbor_spores` (или вариант-специфичный эффект!) + разовый удар `hpDamage`/`psiDamage` от `kWorldActor`.
     - Если укрыт → вешаем на 5 с S29 бафф `hermetic_shelter` (резко снимает панику, восстанавливает PSI, HUD показывает `ГЕРМОКОНТУР: ЦЕЛ`).

#### 6.5.2. Активация пула PSI и реальные эффекты всех 7 вариантов `SamosborVariant`

Сейчас `rpg->psi` уже списывается в `main.cpp:6931`, но достижение `psi == 0` **не делает ничего**, а 7 вариантов Самосбора (`Classic`, `Wet`, `Electric`, `Meat`, `Maronary`, `Istotit`, `Veretar`) различаются только тремя множителями!

**1. Механика PSI (через S29 `ActorEffects`, 0 новых систем!):**
- `psi` в `RpgStats` восстанавливается в освещённых безопасных/герметичных комнатах и во сне (`+2/мин`), падает от: Самосбора без укрытия, тёмных помещений без света, близости пси-мобов, наблюдения жестоких смертей.
- Пороги PSI автоматически вешают эффекты S29:
  - `psi < 40%`: эффект `psi_unease` (лёгкие помехи CRT-шейдера, ложные тихие шаги в `NoiseField` локально для носителя камеры, жители чаще тянутся к `pray`/`talk`).
  - `psi < 15%`: эффект `psi_panic` (сильная раскачка прицела, паника ИИ, риск непроизвольного выстрела у нервных жителей).
  - `psi == 0`: эффект `psi_shock` (ступор 3 с, потеря 15% скорости, критический урон по воле; у жителей возможна смена поведения на безумное бегство/агрессию).

**2. Уникальный системный почерк всех 7 вариантов Самосбора (`[NEW] src/game/samosbor_director.h`, ступень L7d):**
Каждый вариант при `tr_.activeBegan` / `tr_.sealed` / `tr_.activeEnded` дёргает **уже существующие механизмы ядра** (ноль хардкодных костылей!):

| Вариант (`SamosborVariant`) | Реальный системный эффект в мире (через ядро!) |
|---|---|
| **0. `Classic` (Типовой ГОСТ-С)** | Фиолетовый туман + штатный спавн `samosbor_fog_tick` + `samosbor_spores` (S29) всем вне гермоконтура. |
| **1. `Wet` (Мокрый)** | Через `GpuMediumPass::wake_cells` впрыскивает `kMatWater` / `kMatSlime` из потолочных швов и затопляет нижние ярусы коридоров (гасит костры, затрудняет бег, смывает следы). |
| **2. `Electric` (Озоновый пробой)** | Случайно вырубает 30–60% щитков этажа через `PowerGridState::destroy_shield` + вешает на открытые металлические решётки разряд (`materials.csv` электро-урон при `!is_power_cut`) + разряжает фонари (`Charge` -30%). |
| **3. `Meat` (Красный биологический)** | Штампует в незащищённых коридорах (вне `kProtectLift` и закрытых гермокомнат!) наросты `kMatMeatWall` через `CarveProposalQueue` + повышает спавн био-мобов; после окончания наросты остаются как живой мясной лут/преграда, которую нужно прорубать! |
| **4. `Maronary` (Маронарий — редкий 3.3%)** | Перемешивает содержимое незапертых контейнеров в коридорах, может подменить лифт-назначение (`PSEUDOLIFT`), наносит повышенный урон PSI и временно искажает `RoomRecord::rep`. |
| **5. `Istotit` (Истотит — редкий 2.5%)** | Помечает 2–3 случайные комнаты зелёным маяком («ограниченное укрытие»): внутри них S29 `apply_heal` лечит всех (и игрока, и мобов!), но на выходе вешает социальный долг / притягивает толпу в одну точку — клаустрофобическая ловушка с врагами в одном убежище! |
| **6. `Veretar` (Веретар — редкий 3.3%)** | Разъедает слабые перегородки (`hardness < 50`, деревянные двери, хлипкие пропы) через `carve_roll`, оставляя белый осадок (`kMatAsh` / `kMatPowder`) и вскрывая ранее закрытые тайники и комнаты! |

**3. Починка спящего LOS-гейта в `samosbor_census` (`src/game/samosbor.h:879-884`):**
- В `samosbor_census` (вызывается всего **раз в 2 секунды**, `kFogSpawnPeriodTicks = 250`!) для тех мобов, которые уже прошли фильтр `withinOuter` (обычно 2–10 голов!), выполняем один быстрый макро-DDA луч (`raycast_subvoxel` до `kThreatOuterRadiusM = 40 м`).
- Цена: `10 лучей × ~3 мкс = 0.03 мс раз в 2 секунды` (**0.0015% бюджета тика!**).
- Выгода: `ThreatCensus::withLos` и гейт `kThreatBackoffLos = 3` (`samosbor.h:790`) **оживают впервые за всю историю проекта** — игра перестаёт спавнить четвёртого монстра прямо в открытом коридоре на линии огня игрока, но продолжает нагнетать давление из-за углов и соседних комнат!

#### 6.5.3. Оживление `PowerGridState` и возврат опасных сред через `materials.csv` + S29

1. **Дерево щитков и связь с комнатами:**
   - При уничтожении щитка (`PowerGridState::destroy_shield`) в `power_grid_sync_rooms` обновляется `RoomRecord::light01` для всех комнат в радиусе `kPowerCutRadius`, а также выключаются привязанные к сети электродвери (переходят в ручной режим / открываются с усилием) и сирены тревоги.
   - Житель-техник (`Worker`) с инструментом может **починить щиток** (добавить `PowerGridState::repair_shield(cx, cy, cz)` + пересчёт `cutBits`), возвращая свет в квартал!
2. **Возврат опасных поверхностей строго по `combat.h:210-213` (0 `switch`-костылей!):**
   - В `data/materials.csv` добавляются 3 целочисленные колонки: `contact_effect_id` (индекс в `data/effects.csv`, `0xFF` = нет), `contact_effect_stacks`, `requires_power` (`0` или `1`).
   - В `effects_env_step` (раз в 16 тиков = 128 мс, по опорному субвокселю под ногами каждого живого тела):
     - Берём материал контактного субвокселя `mat = sub_material_at(...)`.
     - Если `kMatTable[mat].contactEffectId != 0xFF`:
       - Если `kMatTable[mat].requiresPower && powerGrid.is_power_cut(pos)` → **безопасно! Ток вырублен!**
       - Иначе → `apply_effect(reg, actor, effectId, ...)`.
   - **Эмерджентность из данных:** прострелил электрощиток в соседней комнате → обесточил электризованную решётку в коридоре → прошёл без урона (или, наоборот, заманил наёмников на лужу под напряжением и включил рубильник!).

---
## 7. ПСИХОЛОГИЧЕСКИЕ КРЮЧКИ ГЕЙМПЛЕЯ ЧЕРЕЗ СИСТЕМЫ (100+ ЧАСОВ ЭМЕРДЖЕНТНОЙ ДРАМАТУРГИИ)

Главная ошибка 90% песочниц — пытаться создавать эмоции катсценами и заскриптованными событиями. В GigaHrush 2 **эмоция рождается из трения двух честных систем ядра**. Ни один крючок ниже не требует «квестового режиссёра скриптов» — каждый вытекает напрямую из контрактов Разделов 2–6:

### 7.1. Крючок №1: Жадность против Веса и Спираль «Бег → Жажда → Истощение»
- **Механика ядра:** `PersonalInventory` (масса `mass_g`) + `body_pace@encumbrance.h` (S30: бег `6.0 м/с` пьёт `Needs::thirst`, перегруз режет скорость) + S29 `ActorEffects` (`bleeding`, `fracture`, `overencumbered`, `dehydrated`) + S32 П2 (тяжёлый предмет виден в руке и мешает быстро достать ствол).
- **Драматургия:** ты набил рюкзак редким хабаром с трупа на `-26` этаже, загрузка 92%. Внезапно завывает сирена **30-секундного предупреждения Самосбора** (`SamosborPhase::Warning`). До ближайшей гермодвери 110 метров — пешком (`1.35 м/с`) ты не дойдёшь, а на беге перегруз сжирает остаток воды за 12 секунд! Перед игроком **секундное моральное решение без паузы**: сбросить дорогой ящик патронов/трофей прямо в коридоре (где его через 2 минуты подберёт житель-мародёр с глаголом `loot`!) или рискнуть остаться снаружи без укрытия и словить `samosbor_spores` + удар PSI!

### 7.2. Крючок №2: Клаустрофобия Гермоконтура и Предательство Дверей
- **Механика ядра:** честный 3D-залив `room_check_hermetic@shelter.h` + баррикадирование ИИ (`door_close` за 10 с до `Active`) + `SamosborVariant::Meat/Veretar/Electric` + `PowerGridState`.
- **Драматургия:**
  - Ты бежишь к знакомому бункеру на Хрущах, а местные жители уже набились туда (`occupants >= cap/2`) и **захлопывают гермодверь у тебя перед носом**!
  - Или ты уже внутри, дверь закрыта, CRT-экран показывает `ГЕРМОКОНТУР: ЦЕЛ`, но снаружи в `Electric`-Самосбор выбивает щиток — лампы гаснут в абсолютную черноту, твой фонарь в слоте `handL` (S32 П2б) садится (`Charge < 10%`), а в другом конце бункера оказывается загнанный вместе с вами голодный моб или враждебный культист (в `Istotit`-Самосбор укрытие одно на всех — и все тянутся туда!).
  - Взрыв гранаты в соседней квартире пробивает в бетоне 2 субвокселя (`carve_roll`) → `room_check_hermetic` мгновенно фиксирует утечку → жители внутри в панике бросаются наружу прямо в фиолетовый туман!

### 7.3. Крючок №3: Необратимость Смерти, Смена Тела и Встреча со Своим Трупом
- **Механика ядра:** `CameraTag` навешивается на любое тело (`AGENTS.md`), `possess_nearest_survivor@main.cpp`, смерть роняет предметы из рук настоящими пропами (S32 П2в), труп навсегда остаётся 7/32-частным рагдоллом (§64 F1 bubble, без рипера!), а твоя анкета и ранг (`[rank]`) привязаны к `NpcId`.
- **Драматургия:** в гига-хрущёвке смерть — это не бездушный экран `Game Over -> Load Checkpoint`. Если камера перешла в нового выжившего (или ты сам нажал `P` добровольной проекции), **твоё прошлое тело никуда не исчезает**: оно лежит в том самом тёмном коридоре со сломанной ногой, с твоим навороченным автоматом рядом на полу и полным рюкзаком! Но туда уже сбежались мародёры (`kVerbLoot`) и слепой хищник на запах крови (`NoiseField` + `ActorEffects::bleeding`). Возвращение за собственным трупом — готовый триллер без единой строчки сценария.

### 7.4. Крючок №4: Экономика Акустики, Саботажа и Разрушения Стен
- **Механика ядра:** `NoiseField` (с честным тегированным `ActorKey`), `PowerGridState::destroy_shield` → `RoomRecord::light01` + `materials.csv` (`requires_power`), `carve_roll` (удельная энергия) + `structural_stress.h` (обрушение перекрытий).
- **Драматургия:**
  - Выстрелить из дробовика в жилом квартале = собрать со всех сторон Ликвидаторов (`guard`), Мародёров (`loot`) и хищных мобов (`hunt`) на звук `NoiseSource::Gunshot`! А убить цель тихо в спину ломом в обесточенной комнате (предварительно выбив щиток!) — никто не слышит, свидетелей S19 нет, фракция не враждебна.
  - Засада через разрушаемость: ты не лезешь в лоб на блокпост вооружённых бойцов (Ш3 — они теперь **реально стреляют, целятся и кидают гранаты!**). Ты заходишь этажом выше, кувалдой/взрывчаткой выбиваешь опору перекрытия (`structural_stress`) — потолок с треском проваливается на врагов, ослепляя их пылью и засыпая проход щебнем (`kMatRubble` в GPU-автомате!).

### 7.5. Крючок №5: Хрупкое Товарищество, Фракция Игрока (S19) и Предательство
- **Механика ядра:** `Faction::Player` (6-я строка матрицы `FactionRelations`), найм через `conversation.h` + частичный бартер `BarterOffer`, дружественный огонь Ш3, `PersonalGrudge` и `WitnessEvent`.
- **Драматургия:** ты вылечил раненого Ликвидатора бинтом (`kVerbHeal`) или заплатил опытному бойцу 6-го ранга (`wealth`), и он перешёл в твою фракцию `Faction::Player`. Вы вместе заходите в 2×2 лифт (`CabinManifest` везёт его рядом с тобой в тесной кабине!) и едете на `-36` этаж. На этаже начинается бой: он прикрывает твой фланг, расходует свои патроны, ловит кровотечение S29 и просит бинт. Если ты бросишь его умирать — он умрёт навсегда в `NpcPool`, а его друзья по `Relationship` узнают об этом через слухи! Если ты случайно или жадно выстрелишь в него ради его винтовки — `PersonalGrudge` выкинет его из твоей фракции прямо в лифте, и напарник в упор откроет огонь!

### 7.6. Крючок №6: Физиология, Унижение и Живые Слухи (Социальный Сюрреализм)
- **Механика ядра:** `Needs::bladder`/`hunger`/`thirst`/`rest` + S19 `WitnessEvent` + `RoomRecord::rep` + 6-аргументные слухи `rumour.h` + двойная ось `xp`/`wealth` (`[rank]`).
- **Драматургия:** ты — грозный ветеран 9-го ранга в броне, но во время долгого сидения в засаде забыл про нужды (`bladder == 0`) или словил ломку от стимулятора «Говняк» (S29 `govnyak_withdrawal`). Инцидент происходит в холле на глазах гражданских → падает `RoomRecord::rep`, в квартале мгновенно расходится `RumourKind::Scandal`, торговцы поднимают цены, а спустя 20 минут на другом этаже случайный прохожий в разговоре пересказывает твой позор! Именно это превращает стерильный шутер в **настоящий советский пост-апокалиптический сюрреализм Гигахруща**.

### 7.7. Крючок №7: Лотерея 2×2 Лифт-Лимба (`CabinManifest` + `PSEUDOLIFT`)
- **Механика ядра:** `CabinManifest` (переносит всё живое и физическое внутри 3×3×3 кабины) + `LiftRide::Stalled` + `SamosborVariant::Maronary` + вращение `LiftEntrance::side`.
- **Драматургия:** кабина лифта перестаёт быть безопасным меню загрузки. В закрывающуюся створку в последнюю долю секунды может влететь ползучий моб или горящая граната — и **вы едете с ней между этажами в темноте 2×2 кабины!** На глубоком этаже гаснет свет (`LiftRide::Stalled`), створка открывается **за твоей спиной** (другой `LiftEntrance::side`), а за ней вместо тихого этажа `-8` оказывается залитый красной плотью коридор в разгаре `Meat`-Самосбора!

---

## 8. ДЕКОМПОЗИЦИЯ `src/app/main.cpp` (12 825 СТРОК) И МАСТЕР-ОЧЕРЕДЬ 40 АТОМАРНЫХ ТИКЕТОВ

### 8.1. Хирургическая декомпозиция `src/app/main.cpp` (12 825 → < 1 200 строк)

На HEAD `a68a2492` файл `src/app/main.cpp` разросся до **12 825 строк** (`int main()` начинается на строке `2279` и длится **10 546 строк** с **70+ локальными `static`-переменными**!). Правки в `main.cpp` сегодня — главный источник регрессий, скрытого порядка инициализации и мёртвых веток.

#### 8.1.1. Классификация всех 70+ `static`-переменных `main()` по 4 чистым кластерам

| Кластер | Примеры реальных `static` из `main.cpp` (строки verified) | Куда переезжает (0 глобальных `static`!) |
|---|---|---|
| **A. Горячие scratch-буферы тика/кадра** | `arrivalDirt` (L5558), `wet` (L6010), `mobileCells` (L6044), `judgeScratch`/`judgeResult` (L6056), `mediumMaskChanged` (L6078), `bigDirty` (L6208), `paintDetach` (L8652), `dripTmp` (L9414), `wireAliveFrame`/`clothAliveFrame` (L11686), `pushBodies` (L11963) | Поля структуры `FrameScratch` `[NEW]` (`src/app/app_state.h`), создаётся один раз в `AppState`, передаётся по ссылке — **ноль скрытых `static` между перезапусками/F9!** |
| **B. Сессионное и кадровое состояние** | `prevAtk`/`prevRmb` (L9276), `wireFall`/`clothFall` (L11707), `fallingWasActive` (L11873), `lastAudioPos`/`Yaw`/`Pitch` (L12367), `busDroppedSeen` (L5463), `introBlink` (L11334), локалы `liftRide`/`liftDst`/`liftHub`/`powerGrid`/`samosbor`/`fastTravel` | Явные поля `AppState` + `LiftMachine` + `AudioListenerState` (`src/app/app_state.h`). **Полный сброс на «Новая игра» и F9 = одна функция `reset_session_state(AppState&)`** (убивает весь класс багов «забыли сбросить локальную переменную при F9»!). |
| **C. Профайлер, Soak-лог и детекторы** | `wallRing`/`wallHead` (L4774), `profWall`/`profSim`... (L4935), `soakT0`/`soakFrame` (L5111), `stuckLastPos`/`stuckSince` (L5144), `kFocusDbg` (L5663), `kMediumDbg` (L12111), `kPresenceDbg` (L11851), `kPassName[]` (L12614) | Выносится в `src/app/telemetry.h/.cpp` (`TelemetryState` POD + `soak_log` + `prof_report` + `mask_churn_report`). |
| **D. Одноразовые дев-харнесы и стенды** | `rpgcmbtSheet` (L7018), `magForced`/`magGun` (L7055), `grenForced`/`grenThrown` (L7147), `corpAtkLog` (L7270), `wallLog` (L7290), `utolStage` (L7558), `kPourEnv` (L8330), `kCarveProbeEnv`/`probeP` (L8732), `particlePinInjected` (L9466) | Выносится в `src/app/dev_harnesses.h/.cpp` — вызывается одной строкой `dev_harnesses_tick(app)` только если выставлен соответствующий `GIGA_*` флаг! |

#### 8.1.2. Целевая карта разрезки `src/app/` (8 модулей, GLOB подхватит автоматически!)

| Файл `[NEW]` / `[MODIFY]` | Ответственность и переносимые куски из `main.cpp` | Целевой размер |
|---|---|---|
| `src/app/app_state.h` `[NEW]` | `AppState` (мир, стек, реестр, пул, макросим, `SamosborState`, `PowerGridState`, `FastTravelState`, `LiftMachine`, `FrameIntents`, `FrameScratch`, ссылки на GPU-пассы). | ~350 строк |
| `src/app/frame_intents.h` `[NEW]` | Чистый POD `FrameIntents`: все одноразовые команды от UI/ввода к симу (`doorWanted`, `interactWanted`, `possessWanted`, `throwWanted`, `useItemSlot`, `barterOffer`, `liftTargetFloor`, `saveSlotWanted`, `loadSlotWanted`). **Запрещает UI напрямую мутировать `Registry`/`NpcPool`!** | ~120 строк |
| `src/app/save_io.h/.cpp` `[NEW]` | Строки L1239–1570 (`slot_dir_path`, `write_run`, `read_run`, `write_floor_file_async`, `flush_floor_write`, `apply_floor_file`, `light_vis_cache_path`, `take_pending_restore`). | ~450 строк |
| `src/app/light_scene.h/.cpp` `[NEW]` | Строки L217–570, L814–1180, L1698–1728 (`rebuild_static_light_table`, `collect_scene_lights`, `mark_diffusion_dirty`, `floor_light_rebuild`). | ~950 строк |
| `src/app/lift_machine.h/.cpp` `[NEW]` | Строки L3960–4260, L5480–5610 (`LiftRide`, `CabinManifest` захват/транзит, `start_lift_ride`, `lift_machine_step`, `arrive_head/refresh/doors_nav/upload`, единый путь для `shotRide` и `do_ride`). | ~650 строк |
| `src/app/sim_tick.h/.cpp` `[NEW]` | Весь фиксированный шаг 125 Гц (`sim_tick_step(AppState&, float dt)`): вход → `samosbor_step` → `samosbor_fog_tick` → `effects_step` → `ai` / `place` / `serve` → `physics` / `rigid` → `combat` / `melee` / `projectile` → `witness` → `macro_sim` → `finalize_deaths`. | ~1 400 строк |
| `src/app/render_frame.h/.cpp` `[NEW]` | Запись Vulkan-кадра (`merge_ecs_prop_meshes`, `upload_wires`, `upload_cloths`, `drain_particle_bursts`, `VoxelMirror` flush/chunked upload, `GpuMediumPass`, `body_pass`, `prop_pass`, `audio_frame_step`). | ~1 300 строк |
| `src/app/ui_screens.h/.cpp` `[NEW]` | Весь ImGui CRT/VHS интерфейс (главное меню, инвентарь, бартер частичных стопок, диалог, анкета `[rank]`, настройки `settings_ui`, консоль, HUD Самосбора/эффектов). Пишет ТОЛЬКО в `FrameIntents`. | ~1 800 строк |
| `src/app/telemetry.h/.cpp` + `dev_harnesses.h/.cpp` `[NEW]` | Профайлинг, `soak_log`, `light_log`, `mask_churn_report`, `regrow_check`, все `GIGA_POUR`/`GIGA_CARVE_PROBE`/`utolStage` харнесы. | ~900 строк |
| `src/app/main.cpp` `[MODIFY]` | Тонкий корень: парсинг CLI, инициализация SDL3/Vulkan/World/Streamer, главный цикл `poll_events → lift_machine_step → while (simAccum) sim_tick_step → render_frame → ui_draw`, корректный shutdown. | **< 1 100 строк** |

- **Механический храповик (`[NEW] tools/check_main_lines.cmake`, добавить в `ctest`):** фиксирует потолок строк `src/app/main.cpp` и **снижает его в том же коммите каждого среза**: `12825 → 9500 → 7000 → 4500 → 2500 → 1200`. Рост `main.cpp` поверх текущего потолка немедленно валит `ctest`!

---

### 8.2. Мастер-очередь 40 атомарных тикетов (`T-01` .. `T-40`)

> [!IMPORTANT]
> **Протокол для агентов-кодеров (закон проекта):**
> 1. Один тикет = **один чистый коммит прямо в `main`** (`AGENTS.md`).
> 2. Никаких новых исключений в `tools/ladder_ledger.txt` — ведомость **только тает** (`ctest ladder` зелёный на каждом коммите!).
> 3. Любая правка CSV (`data/*.csv`) требует перегенерации `tools/gen_*.py` в том же коммите (`ctest source_rules` зелёный!).
> 4. Тест агента — **не финальный довод** (`problems.md §90`): каждый геймплейный/перф-тикет закрывается парой **«зелёный `ctest` (с двусторонней мутационной проверкой) + живой прогон `--shot` с печатью числа в `stderr`»**.

---

#### ВОЛНА 0: ЗАМЫКАНИЕ ЛЕСТНИЦЫ S33 (`up=9, cycle=30, faction=14` → `0 / 0 / 0`)

##### `T-01` — Разрыв цикла сборщиков SCC #2 (5 модулей `M`: `floor_gen ↔ floors/* ↔ floor_window`)
- **Depends:** — (старт прямо от HEAD `a68a2492`)
- **Цель:** Срезать цикл SCC #2 целиком за 1 чистый коммит, вынеся общие примитивы генерации из `floor_gen.h` в нейтральный лист.
- **Файлы:** `[NEW] src/game/floor_gen_common.h`, `[MODIFY] src/game/floor_gen.h`, `src/game/floor_window.cpp`, `src/game/floors/blame_module.cpp`, `src/game/floors/khrushi_module.cpp`, `src/game/floors/padic_module.cpp`, `[MODIFY] tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Точные POD / Сигнатуры:** Перенести из `floor_gen.h` в `floor_gen_common.h` типы и хелперы `FloorGenRng`, `fill_sub_box`, `carve_opening`, `stamp_lift_shaft_stub` (без включения `floors/*.h` и без включения `floor_window.h`). `floors/*.cpp` и `floor_window.cpp` включают только `floor_gen_common.h`; `floor_gen.cpp` (диспетчер) включает `floors/*.h`.
- **Ступень S33 и Дельта Ведомости:** `floor_gen_common` → `T` (или `L2` утилита). Ведомость: `cycle: 30 → 25` (-5 модулей SCC #2!).
- **Ловушки:** Не сломать детерминизм сидов генерации этажей! Побитовая геометрия `generate_floor` для Хрущей/Падика/Блейма обязана остаться идентичной.
- **Живой пруф (`--shot`):** `--shot` на этажах `0`, `-8`, `-26`: `[floor]` время генерации и `[voploshenie]` счётчики совпадают 1:1 с HEAD `a68a2492`.
- **`ctest` Гейт + Мутация:** `ctest ladder` показывает `cycle=25`, все 13/13 сюитов зелёные (`game_test` pin не падает). Мутация: вернуть `#include "game/floor_gen.h"` в `khrushi_module.cpp` → `ctest ladder` немедленно краснеет.

##### `T-02` — Вынос `ActorKey` + разрез 4 из 9 `up`-включений (U1, U2, U3, U4: `interact`/`door`/`prop_system`)
- **Depends:** `T-01`
- **Цель:** Убрать включения вверх из нижних ступеней (`L4 prop_system`, `L5 door`, `L5 container`, `L5 interact`) и закрыть коллизию ID актёра в `NoiseField`.
- **Файлы:** `[NEW] src/game/actor_key.h`, `[NEW] src/game/prop_supply_events.h`, `[MODIFY] src/game/noise.h`, `src/game/prop_system.cpp`, `src/game/door.cpp`, `src/game/container.cpp`, `src/game/interact.cpp`, `tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Точные POD / Сигнатуры:** `struct ActorKey { std::uint32_t raw; }` (2 старших бита род `World/Npc/Mob/Prop`, 30 бит ID, `static_assert(sizeof == 4)`). Вместо прямого вызова `supply_prop_at` (L6) из `prop_system` (L4) и `container` (L5) — публикация события `EventKind::PropChanged` / `EventKind::ContainerChanged` в нейтральную шину `EventBus` (`N`), а `room_supply_drain_bus(FloorRooms&, EventBus&)` (L6) применяет их инкрементально!
- **Ступень S33 и Дельта Ведомости:** `actor_key` → `T`, `prop_supply_events` → `N`. Ведомость: `up: 9 → 5` (вычеркнуты U1–U4), `prop_system` и `container` готовы к выходу из SCC #1 (`cycle: 25 → 22`).
- **Ловушки:** `rooms_supply_rebuild` (оракул в `suite_rooms_object`) обязан побитово совпадать с инкрементальным путём через шину! События шины должны дренироваться ДО `place_interest` в том же тике.
- **Живой пруф (`--shot`):** `--shot` вход на Хрущи + подбор/выброс предмета: `[supply]` инкрементальный вектор == оракул (0 расхождений).
- **`ctest` Гейт + Мутация:** `ctest ladder` (`up=5`), `suite_rooms_object` зелёный. Мутация: отключить `room_supply_drain_bus` → тест инкрементального оракула в `suite_rooms_object` падает.

##### `T-03` — Разрез оставшихся 5 `up`-включений (U5–U9) и обнуление `faction` (`14 → 0`)
- **Depends:** `T-02`
- **Цель:** Довести `up` до `0` и `faction` до `0` через битовую маску враждебности, публикуемую ступенью `L8` (`faction_relations`) вниз через POD-компонент/колонку.
- **Файлы:** `[NEW] src/game/hostility_mask.h`, `[MODIFY] src/game/faction_relations.h/.cpp`, `src/game/perceive.cpp`, `src/game/combat.cpp`, `src/game/ai.cpp`, `src/game/macro_sim.cpp`, `src/game/npc_pool.h`, `tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Точные POD / Сигнатуры:** `struct HostilityTable { std::uint8_t rowMask[8] = {}; };` (`sizeof == 8`, класс `T`, хранится в `reg.ctx()` и `NpcPool`, обновляется ТОЛЬКО из `faction_relations.cpp` L8!). Реализация `is_hostile(const HostilityTable& ht, uint8_t a, uint8_t b)` — один бит-тест без включения `faction_relations.h`.
- **Ступень S33 и Дельта Ведомости:** `hostility_mask` → `T`. Ведомость: **`up: 5 → 0`, `faction: 14 → 0`**, `faction_relations` выходит из SCC #1!
- **Ловушки:** Не забыть обновлять `HostilityTable` в `reg.ctx()` при каждом `add_mutual()` / `reset()` / `load_run()`! В `macro_sim.cpp` базовый аффинити соц-рёбер брать из переданного POD-среза матрицы (`const int8_t* baseMatrix36`) без включения `faction_relations.h`.
- **Живой пруф (`--shot`):** Атака жителя на Хрущах → мгновенная смена отношения фракции и ответная агрессия соседей в том же тике.
- **`ctest` Гейт + Мутация:** `ctest ladder` показывает **`wall=0 up=0 faction=0`**. Мутация: пропустить вызов `hostility_table_sync` после `add_mutual` → `suite_factions` падает.

##### `T-04` — Распил ядра SCC #1 (21 модуль L7 → ациклические подступени `L7a..L7e`, `cycle → 0`)
- **Depends:** `T-03`
- **Цель:** Окончательно обнулить последний цикл Лестницы S33 (`cycle: 21 → 0`), разложив 21 модуль L7 на строгий ациклический порядок `L7a (данные/тело) → L7b (восприятие/нужды/место) → L7c (движение/поза/нагрузка) → L7d (действие/бой/служба) → L7e (решатель/мозг)` через 8 чистых швов `C1..C8` из Раздела 2.3.
- **Файлы:** `[MODIFY] src/game/{ai,body_pose,combat,embody,encumbrance,guide,hunt,impact,look,loot,mob_behaviour,mob_spawn,monster_traits,needs,patrol,perceive,place,samosbor,serve,settle,wander}.{h,cpp}`, `[NEW] src/game/body_state.h` (общие POD-компоненты L7a), `[MODIFY] tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Точные POD / Сигнатуры:** Вынесение общих POD (`Dead`, `Health`, `BodyPose`, `PersonalGrudge`, `SteerIntent`) в лист `body_state.h` (L7a); замена обратных вызовов `combat ↔ loot`, `ai ↔ serve`, `wander ↔ place`, `encumbrance ↔ needs` на однонаправленные вызовы строго сверху вниз + шину `EventBus`.
- **Ступень S33 и Дельта Ведомости:** **`wall=0 up=0 cycle=0 faction=0`** — **ЛЕСТНИЦА S33 ПОЛНОСТЬЮ ЗАМКНУТА! `tools/ladder_ledger.txt` ПУСТ!**
- **Ловушки:** Делать серией проверяемых инкрементов внутри одного PR/тикета (или разбить на 2 подкоммита `T-04a` швы `C1..C4` и `T-04b` швы `C5..C8`), прогоняя `ctest` после каждого шва! Не менять порядок систем в тике `main.cpp`.
- **Живой пруф (`--shot`):** 60-секундный `--shot` на Хрущах и Блейме: стабильный FPS, 0 падений, `[voploshenie]` 0 тел в воздухе, `[ai]` живые переходы.
- **`ctest` Гейт + Мутация:** `GIGA_LADDER=PASS wall=0 up=0 cycle=0 faction=0`, все 13/13 тестов зелёные. Мутация: добавить любое обратное `#include` из `L7b` в `L7d` → `ctest ladder` падает.

---

#### ВОЛНА 1: ЭПИК S32 «ВЕЩЬ И НАВЕС» (П4 → П1 → П2 → П2б → П2в) + БАРТЕР ЧАСТИЧНЫХ СТОПОК

##### `T-05` — S32 П4а+П4б: Вынос таблиц света (`data/lights.csv`) и заряда (`data/charges.csv`) из `props.csv`
- **Depends:** `T-04`
- **Цель:** Очистить `data/props.csv` от не-геометрических колонок (свет, заряд) и вынести их в собственные таблицы данных, чтобы навесы L5 питались из своих таблиц.
- **Файлы:** `[NEW] data/lights.csv`, `[NEW] data/charges.csv`, `[NEW] tools/gen_light_table.py`, `[NEW] tools/gen_charge_table.py`, `[NEW] src/game/light_table.h/.cpp`, `[NEW] src/game/charge_table.h/.cpp`, `[MODIFY] data/props.csv`, `tools/gen_prop_table.py`, `src/game/prop_table.h/.cpp`, `tools/check_source_rules.cmake`.
- **Точные POD / Сигнатуры:** `struct LightDef { uint16_t id; float radiusM; float intensity; uint8_t r, g, b, flickerMode; };` (`GIGA_ROW_BYTES`); `struct ChargeDef { uint16_t id; uint32_t maxUnits; uint16_t drainPerSecE2; uint8_t kind; uint8_t pad; };`. Регистрация обоих CSV в `check_source_rules.cmake` против дрейфа!
- **Ступень S33 и Дельта Ведомости:** `light_table`, `charge_table` → `T`. Дельта: `0/0/0/0`.
- **Ловушки:** `prop_table.cpp` генерируется скриптом — не править вручную! Все существующие лампы и фонари обязаны сохранить прежние радиусы/цвета побитово.
- **Живой пруф (`--shot`):** `--shot` Хрущи + Падик: визуальная проверка света (`read_file` PNG), `[light]` число эмиттеров == до правки.
- **`ctest` Гейт + Мутация:** `ctest source_rules` + `game_test` зелёные. Мутация: добавить строку в `data/lights.csv` без запуска генератора → `ctest source_rules` падает.

##### `T-06` — S32 П4в+П4г: Развод `InteractId` vs `InteractKind` и единый реестр навесов L5 (`attachments.h`)
- **Depends:** `T-05`
- **Цель:** Ввести чистый слой навесов L5 (интерактор, свет, заряд, контейнер, дверь), вешаемых на любую сущность с якорем (`WorldAnchor`/`Transform`), и окончательно освободить `PropDef` от ролей-навесов.
- **Файлы:** `[NEW] src/game/attachments.h`, `[NEW] src/game/attachments.cpp`, `[MODIFY] data/interactables.csv`, `src/game/interact_table.h`, `src/game/prop_system.cpp`, `src/game/floor_dress.cpp`, `tools/ladder_rungs.txt`.
- **Точные POD / Сигнатуры:** `attach_light(reg, e, LightId)`, `attach_charge(reg, e, ChargeId)`, `attach_interact(reg, e, InteractId)`, `attach_container(reg, e, ContainerSpec)`, `attach_door_leaf(reg, e, DoorId)`. Разделение `InteractId` (конкретная запись `interactables.csv`) и `InteractKind` (механика обработчика: `OpenDoor`, `UseTerminal`, `TakeThing`, `ToggleLight`, `SitSleep`, `UseToilet`, `BarterTalk`).
- **Ступень S33 и Дельта Ведомости:** `attachments` → `L5`. Дельта: `0/0/0/0`.
- **Ловушки:** Интерактор НЕ должен зависеть от `PropOf` — он обязан работать и на голой субвоксельной кнопке/двери, и на брошенном предмете-пропе!
- **Живой пруф (`--shot`):** Нажатие `E` на двери, контейнере, терминале и фонаре работает без регрессий; `[вещь]` перепись чистая.
- **`ctest` Гейт + Мутация:** Новый блок `suite_attachments` в `game_test`. Мутация: снять навес `Interactable` у терминала → луч `interact` честно возвращает `None`.

##### `T-07` — S32 П1: Смерть золотого куба (`spawn_pickup`) — каждый предмет в мире = настоящий проп с `ItemStack`
- **Depends:** `T-06`
- **Цель:** Удалить старый `Pickup`/`spawn_pickup` («золотой куб»); выброшенный или выпавший с моба/трупа предмет спавнится реальным физическим пропом по своему `ItemDef::propId` с навесами `ItemOnGround` + `InteractKind::TakeThing` + `RigidBody`.
- **Файлы:** `[MODIFY] data/items.csv` (проставить `prop_id` всем строкам, fallback `kPropParcel`), `tools/gen_item_table.py`, `src/game/loot.h/.cpp`, `src/game/combat.cpp`, `src/game/interact.cpp`, `src/game/save.h/.cpp` (сериализация `ItemOnGround` в `FloorEntityState`), `[DELETE]` ветки рисования золотого куба в `src/app/main.cpp`.
- **Точные POD / Сигнатуры:** `struct ItemOnGround { std::uint16_t itemId; std::uint16_t count; std::uint16_t durability; std::uint16_t charge; };` (`sizeof == 8`, POD, L5). `Entity spawn_world_item(Registry&, const World&, LayerId, vec3 pos, ItemOnGround, vec3 vel)`.
- **Ступень S33 и Дельта Ведомости:** `loot` остаётся `L7d`, `ItemOnGround` в `attachments.h` (`L5`). Дельта: `0/0/0/0`.
- **Ловушки:** При подборе (`E`) предмет обязан удалить проп, начислить инкрементальный `-supply_item_at` комнате, и НЕ оставить осиротевший `RigidBody`/`PropOf` в `propPass`! Сохранить `thing_census` (П0) с 0 потерь при цикле «выбросил → F5 → F9 → подобрал».
- **Живой пруф (`--shot`):** Выбросить автомат, бинт и банку тушёнки на пол Хрущей → на скриншоте лежат настоящие 3D-пропы (0 золотых кубов!), их можно пнуть физикой и подобрать по `E`.
- **`ctest` Гейт + Мутация:** `suite_loot` + `suite_saveload` (roundtrip `ItemOnGround`). Мутация: сломать удаление пропа при подборе → `thing_census` ловит дубль сущности и падает.

##### `T-08` — S32 П2 + П2б + П2в: Сокеты рук (`grasp`), фонарь из руки, рендер рук камеры и выпадение при смерти
- **Depends:** `T-07`
- **Цель:** Убить костыль `thrownPropId` и невидимый фонарь из слота `Tool`: всё, что держит любое тело (игрок или житель), привязано к сокетам `handR`/`handL` (`BodyParts`), рендерится в мире (в т.ч. перед камерой!), светит из реального сокета (П2б) и физически выпадает из рук на пол при смерти (П2в).
- **Файлы:** `[NEW] src/game/hand_socket.h/.cpp`, `[MODIFY] src/game/body_pose.h/.cpp`, `src/game/equip.h/.cpp`, `src/game/combat.cpp`, `src/game/loot.cpp`, `src/app/main.cpp` (удалить `thrownPropId`, перевести фонарь `collect_scene_lights` на `HandGrasp` + `PropLight`, рендер в руке камеры).
- **Точные POD / Сигнатуры:** `struct HandGrasp { Entity heldProp[2] = {entt::null, entt::null}; std::uint8_t activeSlot[2] = {0xFF, 0xFF}; std::uint8_t pad_[6] = {}; };` (`sizeof == 16`, L7a). `void hand_sync_pose(Registry&, LayerId)` ставит `Transform`/`q` удерживаемого пропа (`CarriedBy`) в мировой сокет кисти. При `finalize_deaths`: снимается `CarriedBy`, проп получает импульс скорости тела + `ItemOnGround` и падает в мир!
- **Ступень S33 и Дельта Ведомости:** `hand_socket` → `L7c`. Дельта: `0/0/0/0`.
- **Ловушки:** Не допускать двойного учёта веса/предмета: пока предмет в руке (`heldProp[i]`), он **НЕ** дублируется как второй экземпляр в `PersonalInventory`, а ссылается на слот экипировки (`activeSlot[i]`) — `thing_census` проверяет 1:1 инвариант! Фонарь в руке жителя-NPC теперь тоже реально светит в темноте!
- **Живой пруф (`--shot`):** Скриншот с включённым фонарём в руке + скриншот убитого вооружённого жителя: оружие выпало на пол физическим пропом, его можно подобрать и выстрелить.
- **`ctest` Гейт + Мутация:** Тест `hand_drop_on_death` в `game_test` + `thing_census` conservation check. Мутация: пропустить снятие `CarriedBy` при смерти → выпавший автомат зависает в воздухе и тест падает.

##### `T-09` — Реформа бартера: частичные стопки (`BarterOffer` 128 Б POD + `DealSide` мульти-контейнер S14.2)
- **Depends:** `T-07`
- **Цель:** Заменить битовую маску `uint64_t` (не позволявшую обменять 3 патрона из пачки в 30!) на полноценный оффер с точным количеством каждого слота и поддержкой сделки из нескольких контейнеров (S14.2: карман + прилавок).
- **Файлы:** `[MODIFY] src/game/barter.h`, `src/game/barter.cpp`, `src/app/main.cpp` (UI ползунок/кнопки `-1 / +1 / Half / All` в окне бартера), `[MODIFY] tests/suite_barter.inl`.
- **Точные POD / Сигнатуры:** `struct BarterLine { std::uint16_t slot; std::uint16_t count; std::uint8_t containerIdx; std::uint8_t pad[3]; };` (`8 Б`), `struct BarterOffer { BarterLine lines[12]; std::uint32_t wealthOffer; std::uint8_t lineCount; std::uint8_t pad[27]; };` (`static_assert(sizeof == 128)`), `BarterResult barter_execute_partial(Registry&, NpcPool&, DealSide a, DealSide b, const BarterOffer& offerA, const BarterOffer& offerB, EventBus&)`.
- **Ступень S33 и Дельта Ведомости:** `barter` остаётся `L7d`. Дельта: `0/0/0/0`.
- **Ловушки:** Атомарность сделки! Перед мутацией обоих инвентарей проверить: (1) нет дублей `(containerIdx, slot)` в оффере, (2) везде `count <= slot.count`, (3) у обеих сторон хватит свободных слотов/вместимости для приёма, (4) `wealthOffer <= pool.wealth(id)`. Иначе — чистый отказ с `BarterErr` и **0 мутаций**!
- **Живой пруф (`--shot`):** Обмен ровно 5 патронов из стопки 30 на 1 бинт у торговца: в сумке осталось 25 патронов + 1 бинт, `[вещь]` сумма атомарно сошлась, начислен `kVerbTrade` XP.
- **`ctest` Гейт + Мутация:** `suite_barter` (частичные стопки, переполнение слотов, дубль-строка оффера, отмена без потерь). Мутация: убрать проверку дубля слота в `BarterOffer` → эксплойт-тест дюпа немедленно падает.

---

#### ВОЛНА 2: ЕДИНАЯ СИСТЕМА ЭФФЕКТОВ S29 + ШУТЕР (Ш2б, Ш5, Ш3, Ш6) + ФРАКЦИЯ ИГРОКА (S19)

##### `T-10` — S29 Фаза 1: Таблица `data/effects.csv` (28 строк) + генератор `tools/gen_effect_table.py`
- **Depends:** `T-04`
- **Цель:** Создать каноническую data-driven таблицу всех 28 эффектов игры (кровотечение, перелом, контузия, радиация, токсин, споры Самосбора, ожог, электрошок, переохлаждение, перегрузка, шок, перевязка, антидот, обезбол, стимулятор «Говняк» и ломка, `hermetic_shelter`, `psi_unease/panic/shock`, `resting` и др.) и сгенерировать POD-таблицу с гейтом дрейфа.
- **Файлы:** `[NEW] data/effects.csv`, `[NEW] tools/gen_effect_table.py`, `[NEW] src/game/effect_table.h`, `[NEW] src/game/effect_table.cpp`, `[MODIFY] tools/check_source_rules.cmake`, `tools/ladder_rungs.txt`.
- **Точные POD / Сигнатуры:** `struct EffectDef` (32 Б POD с `GIGA_ROW_BYTES`: `id`, `flags` (`kEffNoSprint`/`kEffRoot`/`kEffStackable`/`kEffBlocksHeal`), `durationMs`, `tickPeriodMs`, `hpDelta`, `psiDelta`, `moveMultE3`, `aimSwayE3`, `hungerDelta`, `thirstDelta`, `curesMask`, `withdrawEffectId`). `static_assert(kEffectCount == 28)`.
- **Ступень S33 и Дельта Ведомости:** `effect_table` → `T`. Дельта: `0/0/0/0`.
- **Ловушки:** Фиксированная точка `×1000` (`E3`) вместо `float` в таблице, кириллические display-имена в параллельном `kEffectNamesRu[]` (как в `mob_table`/`samosbor.h`), чтобы `EffectDef` остался pointer-free POD!
- **Живой пруф (`--shot`):** Старт бинаря печатает `[effects] loaded 28 defs (896 B)`.
- **`ctest` Гейт + Мутация:** `ctest source_rules` проверяет равенство строк CSV и `kEffectCount`. Мутация: удалить строку в `effects.csv` без регенерации → `source_rules` падает.

##### `T-11` — S29 Фаза 2: Компонент `ActorEffects` (400 Б POD), `effects_step`, `apply_effect`/`apply_heal` и сейв v31→v32
- **Depends:** `T-10`
- **Цель:** Внедрить единый рантайм эффектов для ЛЮБОГО тела (игрок, житель, моб!), перевести `data/actions.csv` на выдачу/снятие `EffectId`, подключить множители к `body_pace` (S30) и поднять формат сейва до v32 (включая `simTick`!).
- **Файлы:** `[NEW] src/game/effects.h`, `[NEW] src/game/effects.cpp`, `[MODIFY] data/actions.csv`, `tools/gen_action_table.py`, `src/game/encumbrance.h/.cpp`, `src/game/combat.cpp`, `src/game/save.h/.cpp` (`kSaveVersion = 32u`: `ActorEffects` + `simTick`), `src/app/main.cpp`, `tools/ladder_rungs.txt`.
- **Точные POD / Сигнатуры:** `struct EffectSlot { uint16_t effectId; uint16_t stacks; uint32_t remainMs; uint32_t tickAccumMs; uint32_t sourceActor; uint16_t magnitudeE3; uint8_t flags; uint8_t pad[5]; };` (`24 Б`), `struct ActorEffects { EffectSlot slots[16]; uint8_t count; uint8_t pad[15]; };` (`400 Б`, L7a). Целочисленное квантование `dtMs = 8` (ноль float-дрейфа!).
- **Ступень S33 и Дельта Ведомости:** `effects` → `L7b`. Дельта: `0/0/0/0`.
- **Ловушки:** Эффект с `withdrawEffectId != 0xFF` (например, «Говняк») при истечении срока `remainMs == 0` обязан автоматически применить эффект ломки! При смерти (`Dead`) эффекты очищаются, но не вызывают рекурсивный `apply_damage`.
- **Живой пруф (`--shot`):** Принять бинт при кровотечении (`bleeding` снят!), принять «Говняк» → ускорение, затем по таймеру наступает `govnyak_withdrawal`; F5/F9 сохраняет остаток `remainMs` и `simTick`.
- **`ctest` Гейт + Мутация:** Новый `suite_effects` + обновление `suite_saveload` на v32. Мутация: сломать `curesMask` в `apply_effect` → тест «бинт снимает кровотечение» падает.

##### `T-12` — S29 Фаза 3: Полный снос легаси `StatusSet`, `Slowed`, `data/status.csv` и `use_best_heal`
- **Depends:** `T-11`
- **Цель:** Убить второй словарь статусов (который жил только у игрока!), окончательно оставив S29 `ActorEffects` единственным законом состояний во всём дереве.
- **Файлы:** `[DELETE] src/game/status.h`, `src/game/status.cpp`, `data/status.csv`, `[MODIFY] src/game/combat.h/.cpp`, `src/game/ai.cpp`, `src/game/mob_behaviour.cpp`, `src/game/save.h/.cpp`, `src/app/main.cpp`, `tools/ladder_rungs.txt`, `tools/check_source_rules.cmake`.
- **Точные POD / Сигнатуры:** Замена всех вызовов `status_apply`/`status_step`/`status_move_mult_e3`/`Slowed` на `effects_apply`/`effects_step`/`effects_move_mult_e3` и `effects_is_rooted`. Удаление хардкодного `use_best_heal` в пользу таблицы `actions.csv`.
- **Ступень S33 и Дельта Ведомости:** Удаление `status` из `ladder_rungs.txt`. Дельта: `0/0/0/0`. Отрицательный `git diff`!
- **Ловушки:** Проверить грепом по всему `src/` и `tests/`, что не осталось ни одного упоминания `StatusSet`, `playerStatus`, `Slowed`, `status.csv`.
- **Живой пруф (`--shot`):** Скриншот HUD эффектов (кровотечение/перелом/паутина-рут от Паупсины работают через единый `ActorEffects`).
- **`ctest` Гейт + Мутация:** Все 13/13 сюитов зелёные; `source_rules` не требует удалённый `status.csv`. Мутация: отключить флаг `kEffRoot` в `effects_move_mult_e3` → тест Паупсины падает.

##### `T-13` — Шутер Ш2б: Компонент `Aim` (20 Б POD), `body_eye_pos` и порядок рангов `SteerRank`
- **Depends:** `T-08`, `T-11`
- **Цель:** Дать ЛЮБОМУ телу честное направление прицеливания (`Aim`) и точку глаз (`body_eye_pos` из геометрии тела + `GravityFrame`), отвязав стрельбу от `CameraTag`.
- **Файлы:** `[NEW] src/game/aim.h`, `[MODIFY] src/game/look.h/.cpp`, `src/game/guide.h/.cpp` (поднять боевой ранг `SteerRank::Combat` выше `Wander/Serve`), `src/game/combat.cpp`, `src/app/main.cpp` (камера пишет `Aim`, а не передаёт `camFwd` прямо в выстрел!), `tools/ladder_rungs.txt`.
- **Точные POD / Сигнатуры:** `struct Aim { vec3 dir{1,0,0}; float spreadRad = 0.02f; std::uint8_t firing = 0; std::uint8_t reloading = 0; std::uint8_t wantThrow = 0; std::uint8_t pad_ = 0; };` (`sizeof == 20`, L7a). `vec3 body_eye_pos(const Transform&, const AABB&, const GravityFrame&, Pose)`.
- **Ступень S33 и Дельта Ведомости:** `aim` → `L7a`. Дельта: `0/0/0/0`.
- **Ловушки:** Изотропия S1! Глаза смещаются вдоль `-regime_down(world.gravity())`, а НЕ по `+Z`! При приседании/лёжа (`Pose::Crouch`/`Prone`) высота глаз честно опускается.
- **Живой пруф (`--shot`):** Выстрел игрока идёт строго из `body_eye_pos` по `Aim::dir` (в т.ч. на потолочной гравитации!).
- **`ctest` Гейт + Мутация:** Тест `aim_isotropic_eye` в `game_test`. Мутация: заменить `regime_down` на `{0,0,-1}` → тест на перевёрнутой гравитации падает.

##### `T-14` — Шутер Ш5: Зоны и укрытия модуля Блейма (`blame_module.cpp`) для тактического боя
- **Depends:** `T-01`, `T-13`
- **Цель:** Объявить честные зоны (`FloorRooms`) на карнизах и переходах Блейма, чтобы жители и бойцы видели укрытия, маршруты и позиции стрельбы через `ZoneNav`, а не падали в пропасть.
- **Файлы:** `[MODIFY] src/game/floors/blame_module.cpp`, `src/game/rooms.cpp`, `src/game/room_anchors.cpp`.
- **Точные POD / Сигнатуры:** Объявление `RoomBox` для галерей/балконов/мостиков Блейма с флагами укрытия и корректными `RoomTargetAnchor` (только на клетках с субвоксельной опорой!).
- **Ступень S33 и Дельта Ведомости:** `blame_module` (`M`), `0/0/0/0`.
- **Ловушки:** `FloorRooms::overlapCells` и `refused` обязаны остаться строго `0`, а `[voploshenie]` на Блейме — `0` тел в пустоте!
- **Живой пруф (`--shot`):** `--shot` на Блейме (`-26` / `blame`): `[voploshenie] в воздухе 0`, бойцы свободно переходят по галереям без падений.
- **`ctest` Гейт + Мутация:** `suite_rooms_object` + `suite_settle` на Блейме. Мутация: сдвинуть `RoomBox` на 1 клетку в пропасть → `settle` ловит потерю опоры.

##### `T-15` — Шутер Ш3: Жители реально целятся, стреляют, перезаряжаются, бросают гранаты и качают `kVerbShoot`
- **Depends:** `T-08`, `T-13`, `T-14`
- **Цель:** Включить полноценную боевую систему `ai_combat_step` для всех вооружённых `NpcRef`: обнаружение врага (`Senses::detect01` + `lastSeenPos`), проверка дружественного огня на линии огня, прицеливание (`Aim`), стрельба через тот же `fire_weapon` что у игрока, перезарядка из сумки, бросок гранаты при укрытой цели и публикация `kVerbShoot` в `Chronicle`!
- **Файлы:** `[NEW] src/game/ai_combat.h`, `[NEW] src/game/ai_combat.cpp`, `[MODIFY] src/game/perceive.h/.cpp` (`Senses::detect01`, `lastSeenPos`, `lastSeenTick`), `src/game/combat.cpp` (единая дверь `fire_weapon_step` по `Aim::firing` без проверки `CameraTag`!), `src/app/main.cpp`, `tools/ladder_rungs.txt`.
- **Точные POD / Сигнатуры:** `void ai_combat_step(Registry&, const World&, const NpcPool&, const HostilityTable&, LayerId, std::uint64_t simTick, float dt)`. Проверка союзника в конусе выстрела (`dot(toAlly, aimDir) > 0.96 && distAlly < distTarget`) → смещение стрейфом вместо выстрела в спину другу!
- **Ступень S33 и Дельта Ведомости:** `ai_combat` → `L7e`. Дельта: `0/0/0/0`.
- **Ловушки:** Житель обязан тратить РЕАЛЬНЫЕ патроны из `PersonalInventory` (никаких бесконечных магазинов!) — когда патроны кончились, он автоматически переключается на ближний бой (Ш6) или бежит в укрытие (`hide`)! Разброс стрельбы падает с ростом опыта `xp[kVerbShoot]`!
- **Живой пруф (`--shot`):** `--shot` боевого стенда на Блейме/Хрущах (Дикие против Ликвидаторов): `[combat]` реальные выстрелы от `NpcRef`, гильзы/трассеры, перезарядки, реальные попадания, трупы с выпавшим оружием и рост `[xp]` стрельбы у выживших!
- **`ctest` Гейт + Мутация:** Новый `suite_shooter_ai` (выстрел, расход патронов, дружественный огонь заблокирован, переход в бегство при пустой обойме). Мутация: занулить `Aim::firing` → тест перестрелки падает.

##### `T-16` — Шутер Ш6: Ближний бой (`melee_step`) и бросок (`throw_step`) для ЛЮБОГО тела + попадание по `NpcRef` и `MobRef`
- **Depends:** `T-13`, `T-15`
- **Цель:** Убрать асимметрию «кулак игрока проходит сквозь жителя и бьёт только моба»: единые `melee_step` и `throw_step` для любого тела с проверкой попадания по **всем** живым телам (`NpcRef` + `MobRef`), публикацией деяния `kVerbStrike` и расчётом `CarveOp::power` по удельной энергии!
- **Файлы:** `[MODIFY] src/game/combat.h`, `src/game/combat.cpp`, `src/app/main.cpp` (убрать `player_melee_step`/`player_throw_step` как спец-ветки игрока).
- **Точные POD / Сигнатуры:** `void melee_step(Registry&, NpcPool&, World&, LayerId, std::uint64_t simTick, EventBus&, NoiseField&)`. Использует `Aim::dir` и `body_eye_pos`, проверяет луч против OBB/AABB всех живых сущностей на слое (кроме себя), затем против вокселей (`carve_roll` с $E_{\text{density}}$).
- **Ступень S33 и Дельта Ведомости:** `combat` (`L7d`). Дельта: `0/0/0/0`.
- **Ловушки:** Удар кулаком в жителя ОБЯЗАН поднять `PersonalGrudge` и `WitnessEvent::Assault`, иначе жители будут молча терпеть избиение!
- **Живой пруф (`--shot`):** Удар кулаком/ломом по жителю в коридоре: у жителя падает HP, он вскрикивает (`NoiseField`), вешает `PersonalGrudge` и отвечает ударом или выстрелом; у игрока растёт `kVerbStrike` XP!
- **`ctest` Гейт + Мутация:** Тест `melee_hits_npc_and_mob` в `game_test`. Мутация: вернуть фильтр `all_of<MobRef>` в `melee_step` → тест удара по `NpcRef` падает.

##### `T-17` — Фракция игрока (`Faction::Player` S19): 6-я строка, найм напарника и предательство
- **Depends:** `T-03`, `T-09`, `T-15`, `T-16`
- **Цель:** Заменить костыль «игрок = отдельная строка `kPlayerRow` при теле чужой фракции» на честную 6-ю фракцию `Faction::Player`, в которую можно нанимать/вербовать союзников через диалог/бартер/лечение и терять их при предательстве.
- **Файлы:** `[MODIFY] src/game/faction.h/.cpp`, `src/game/faction_relations.h/.cpp`, `src/game/mob_table.h`, `src/game/conversation.h/.cpp`, `src/game/witness.cpp`, `src/game/save.h/.cpp`, `src/app/main.cpp`.
- **Точные POD / Сигнатуры:** `Faction::Player = 5`, `kFactionCount = 6`, `kRelFactionCount = 6`. Слияние `rel_row` и `body_row` в единый `static_cast<uint8_t>(pool.faction(id))`. В `conversation.h`: действие `Recruit` (стоимость = `150 + level * 100 + bagValue / 2`, скидка 50% при `Relationship > +40` или после `kVerbHeal`) → `pool.set_faction(allyId, Faction::Player)`. При ударе/воровстве по своему → `PersonalGrudge` возвращает напарника в его базовую фракцию и включает враждебность!
- **Ступень S33 и Дельта Ведомости:** `faction` (`T`), `faction_relations` (`L8`). Дельта: `0/0/0/0`.
- **Ловушки:** При `possess_nearest_survivor` (переселение камеры в новое тело после смерти) старая фракция нового тела либо вливается в `Faction::Player`, либо игрок наследует дипломатическую строку нового тела — зафиксировать явно: носитель камеры при старте новой игры становится `Faction::Player`, при `possess` в жителя его запись переводится в `Faction::Player` (сохраняя прежнюю матрицу отношений!).
- **Живой пруф (`--shot`):** Нанять жителя на Хрущах → напарник не атакует игрока, стреляет по врагам игрока (Ш3), а после выстрела игрока в спину напарнику — напарник предаёт и стреляет в ответ!
- **`ctest` Гейт + Мутация:** `suite_factions` (6×6 симметрия, найм, предательство). Мутация: оставить `kRelFactionCount = kFactionCount + 1` → `static_assert` валит сборку.

##### `T-18` — Недостающие производители XP (`verbs-xp.md` О1–О5) и О4б стартовый опыт рождения (`data/loadouts.csv`)
- **Depends:** `T-09`, `T-11`, `T-15`, `T-16`
- **Цель:** Подключить все оставшиеся источники деяний в `Chronicle`/`xp.h` (`heal`, `trade`, `craft`, `loot`, `strike`, `shoot`) и засеять возрастной опыт/богатство при рождении холодных жителей, чтобы ранг `[rank]` и уровень отражали реальную жизнь каждого NPC.
- **Файлы:** `[MODIFY] data/loadouts.csv` (если есть, или `src/game/population.cpp`), `src/game/xp.h/.cpp`, `src/game/barter.cpp`, `src/game/craft.cpp`, `src/game/effects.cpp`, `src/game/loot.cpp`.
- **Точные POD / Сигнатуры:** `void seed_birth_xp_and_wealth(NpcPool&, NpcId, uint8_t age, Profession, uint32_t seed)` — детерминированный профиль опыта пропорционально `max(0, age - 16)`.
- **Ступень S33 и Дельта Ведомости:** `xp` (`L7b`), `population` (`M`). Дельта: `0/0/0/0`.
- **Ловушки:** Защита от накрутки «бесконечного XP»: `kVerbLoot` не начисляется при перекладывании своего же предмета из пола в сумку (только из чужого контейнера/трупа, штампуем `lootedBit`!), `kVerbTrade` требует `dealValue >= 10`.
- **Живой пруф (`--shot`):** Перепись `[rank]` на этаже: 50-летний ликвидатор имеет ранг 5–8, 20-летний гражданский — ранг 1–2; лечение/торговля/выстрел в живом прогоне инкрементируют соответствующие счётчики в анкете!
- **`ctest` Гейт + Мутация:** `suite_xp` (все 6 новых производителей + анти-эксплойт на повторный лут своего предмета). Мутация: убрать `publish_deed(kVerbHeal)` → тест прокачки медика падает.
