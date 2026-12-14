> **ЗАКОН ЯДРА — ПРОЧТИ ДО ЭТОГО ФАЙЛА** (вставка по слову владельца Jirnyak, 2026-12-14). Полный текст
> с примерами и строгими обоснованиями — `Docs/00_CORE_LAW_READ_FIRST.md`; выше него — только `AGENTS.md`.
> Коротко: ядро — язык, минимальный базис ортогональных агностичных систем; механики — теоремы на этом
> языке. Весь код игры, контент и системы говорят с миром только словами ядра. Повтор кода в модулях —
> благо; две системы ядра, делающие похожее, — брак, слить. Обход языка — запись материи мимо `put_*`,
> вопросы к реестру из модуля, своя система рядом с ядром, заплатка под вид — запрещён: ядро должно знать
> о себе всё. Держит компилятор: остановила сборка — не обходи, спроси владельца, какого слова не хватает.
> Правила этого файла, которые расходятся с `AGENTS.md`, недействительны.

# MASTER PLAN: ИИ-МОДУЛИ, СПУТНИКИ «СВОИ», БЕСТИАРИЙ 68 МОБОВ И ЗАВЕРШЕНИЕ БОЯ (`Б19` + `Д2г–Д6` + `S13bis/S19/S29/S30/S33`)

> **Статус документа:** Архитектурная библия и инженерный план для кодеров ядра, Линии Б и контент-команды.
> **Точка сверки (SSOT):** `HEAD 22bcd6cd` (2026-12-05, ветка `main`).
> **Связь с базисом ядра (`CANON S34`, `core-closure.md`):** закрывает элемент **`Б19` (ИИ-модуль: профессия, соц. роль, спутник, тип моба)**, боевую линию **`Б7` (`actions.csv` Д2г–Д6)**, системных спутников **`CANON S19` (2026-12-04)**, миграцию бестиария **`data/mobs.csv` (68 видов)** на таблицу способностей и ИИ-модули, а также выжигание мёртвого груза из `markoaudit/plans/code-revision.md` (Р2 №8–14, Р3 №19–24, Р6 №37–40).
> **Правило трекера:** Живой статус шагов живёт только в `markoaudit/plans/core-closure.md` §1 и `NEXT_SESSION.md` (правило `master-plans-audit-2026-12-04.md`). Этот документ — исчерпывающий чертёж структур C++23, контрактов Лестницы S33, CSV-схем, геймдизайна ощущений и атомарных тикетов `AI-01..AI-30`.

---

## ОГЛАВЛЕНИЕ

1. [ХИРУРГИЧЕСКИЙ ДИАГНОЗ ИИ, БОЯ И ЖИВОЙ ЭКОЛОГИИ НА `HEAD 22bcd6cd`](#1-хирургический-диагноз-ии-боя-и-живой-экологии-на-head-22bcd6cd)
2. [КАНОНИЧЕСКАЯ АРХИТЕКТУРА `Б19` — РЕЕСТР ИИ-МОДУЛЕЙ (`src/game/ai_module.h`) И СМЕРТЬ 13-ИНТЕНТНОГО СЛОВАРЯ](#2-каноническая-архитектура-б19--реестр-ии-модулей-srcgameai_moduleh-и-смерть-13-интентного-словаря)
3. [АРХЕТИПЫ МОЗГОВ ЖИТЕЛЕЙ: 10 ПРОФЕССИЙ КАК ИИ-МОДУЛИ, ОЖИВЛЯЮЩИЕ ДОМ](#3-архетипы-мозгов-жителей-10-профессий-как-ии-модули-оживляющие-дом)
4. [ИИ-МОДУЛЬ «СПУТНИК» (`ai_companion`) — СИСТЕМНЫЕ «СВОИ» ПО `CANON S19`](#4-ии-модуль-спутник-ai_companion--системные-свои-по-canon-s19)
5. [БЕСТИАРИЙ 68 МОБОВ БЕЗ ХАРДКОДА: 12 ИИ-МОДУЛЕЙ ХИЩНИКОВ + ТАБЛИЦА СПОСОБНОСТЕЙ `actions.csv` (`Д5`)](#5-бестиарий-68-мобов-без-хардкода-12-ии-модулей-хищников--таблица-способностей-actionscsv-д5)
6. [ЗАВЕРШЕНИЕ БОЕВОЙ ЛИНИИ `Д2г–Д6`: ТАКТИКА, БЛИЖНИЙ БОЙ, ГРАНАТЫ, БЫТ И УКРЫТИЯ](#6-завершение-боевой-линии-д2гд6-тактика-ближний-бой-гранаты-быт-и-укрытия)
7. [28 АТОМАРНЫХ ТИКЕТОВ (`AI-01..AI-28`) И ПРОТОКОЛ ЖИВОГО ПРИБОРНОГО ПОДТВЕРЖДЕНИЯ](#7-28-атомарных-тикетов-ai-01ai-28-и-протокол-живого-приборного-подтверждения)

---

## 0. КАНОНИЧЕСКИЕ ОГРАНИЧЕНИЯ (НЕ ОБСУЖДАЮТСЯ, СТЕРЕГУТСЯ ГЕЙТАМИ)

Любая строка кода и любая колонка CSV в этом документе подчиняется шести железным стенам `HEAD 22bcd6cd`:

1. **Язык и компилятор:** C++23, `-fno-exceptions -fno-rtti` (`source_rules` запрещает `throw`/`try`/`catch`/`dynamic_cast`/`typeid`), 0 аллокаций в горячем тике `125 Гц` (`kSimHz`), никаких `std::vector`/heap-членов в компонентах, `GIGA_ROW` / `GIGA_ROW_BYTES` (`src/core/row_law.h`), `GIGA_TABLE_BY_ENUM` (`src/core/table_guard.h`), стена `virtual` на нуле.
2. **Геометрия и изотропия:** Тор `128³` (`kWorldExtent = 256.0f`, `kCellSize = 2.0f`, `wrap_delta_f` / `wrap_dist2` / `wrap_macro`), гравитация — живой вектор `GravityFrame` (0 литералов оси `Z` в походке, взгляде, отбросе и падении).
3. **Лестница зависимостей (`CANON S33`, `tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`):**
   - Новый модуль в `src/game/` обязан получить строку в `tools/ladder_rungs.txt`.
   - **`up = 7` (тает), `cycle = 25` (тает), `faction = 14` (тает), циклов заголовков во всём `src/` = 0, циклов модулей вне `src/game/` = 0.**
   - Ступень `L7` (тела) НЕ ИМЕЕТ ПРАВА включать `L8` (`faction_relations`, `condition`, `desire`, `chronicle`, `witness`, `conversation`, `growth`). Наверх — только факт в шину (`B`: `event_bus`, `noise`, `deed`); вниз — дверями или через нейтральные числа в записи/компоненте (S33 п.5).
4. **Стена контента (`GIGA_CONTENT_WALL`, `tools/content_ledger.txt`):** Код не имеет права называть строки контента (`MobKind::*`, `ItemId` литералами). Сейчас в ведомости осталось 5 строк в `src/app/main.cpp` (`Lampovy`, `Lampoglaz`, `SporeCarpet`, `TonkayaTen`, `GlubinnayaTen`). Этот план сводит её к **0**.
5. **Храповики комментариев и тестов (`GIGA_COMMENTS`, `GIGA_TESTS`):**
   - В коде разрешены только 3 вида однострочных комментариев: (1) вывод числа у константы, (2) причина ширины/знака типа, (3) ловушка «почему так, иначе сломается». Никаких шапок файлов, дат, номеров шагов, хвостов `#include`, пересказа кода.
   - Список `add_test` закрыт (`10 add_test`). Новые тесты не заводятся без слова владельца; законы формы держит `static_assert` в коде самой игры, а живое поведение доказывают приборы прогона (`--shot`, `[boi]`, `[smert]`, `[темп]`, `[needs]`, `[zrenie]`, `--action vedenie`).
6. **Ссылки между таблицами — только по имени строки (`AGENTS.md`):** Генератор (`tools/gen_*.py`) разрешает имена в индексы и отказывает в сборке на опечатке.

---

## 1. ХИРУРГИЧЕСКИЙ ДИАГНОЗ ИИ, БОЯ И ЖИВОЙ ЭКОЛОГИИ НА `HEAD 22bcd6cd`

### 1.1. Почему сейчас прорыв уже случился, но ИИ всё ещё ощущается «немым и туповатым»

К 4 декабря 2026 года в `main` собран скелет настоящего 3D-симулятора живого мира — это больше не «толпа болванчиков на `wander`»:

- **Окно действия унифицировано (`Д1а`, `128ca07b`):** `act_start@src/game/action.h` (72-байтовый POD `Acting` с тремя слотами `HandL`, `HandR`, `Body`, `ActCarrier` и запретом записи полей мимо двери в `source_rules`). Все 7 прежних стартёров сведены в одну дверь.
- **Жители реально стреляют честными пулями (`Д2а–Д2в`, `48e9a6ff`):**
  - `body_eye@src/game/embody.h` дал один глаз на весь движок с учётом `GravityFrame`;
  - `perceive_step@src/game/perceive.cpp` сканирует конусом зрения (`kGazeCosHalfAngle = 0.7071`, `kWitnessSightM = 25 м`), отсекает стены через `sub_march` и ставит заявку прицела `Aim` с вертикалью на ближайшего врага `Senses.foe`;
  - `ai_fight_step@src/game/ai.cpp:838-870` проверяет `IntentCombat`, живой `Senses.foe`, свежий `Aim`, заряженный ствол (`gun_loaded`), заявляет `SteerRank::Fight` (`target_hold()`) и жмёт `hand_trigger`;
  - `ranged_step@src/game/combat.cpp` выпускает честные снаряды с магазином, разбросом по ловкости (`body_quantity`), шумом в `NoiseField` и карвом субвокселей;
  - прибор `[boi]` на свежем мире (3200 кадров) зафиксировал первые честные перестрелки: этаж 6 — 23 выстрела, 21 попадание, 2 убитых жителя; этаж 4 — 4 выстрела, 4 попадания, **впервые житель застрелил монстра**.
- **Ранг боя поднят выше быта:** в `src/game/guide.h:126-136` порядок рангов `None < Walk < Noise < Chase < Errand < Patrol < Fight < Flee` закреплён `static_assert`.
- **Единый темп и эффекты на любом теле (`S30`, `S29`/`З4`, `Б8`/`З5–З6`):**
  - `body_pace@src/game/encumbrance.h` (нужды × ноша × ловкость) + `body_quantity@src/game/effect.h` (`effects.csv`, `EffectSlots` на любом теле, `status.*` и `Slowed` снесены);
  - `Faction::Own = 5` («Свои») стала 6-й строкой `Faction` (`src/game/faction.h:16`), без спец-костыля `is_player` в матрице вражды;
  - `perks.csv` + `RpgStats::perks` (128 бит) + `growth_step@src/game/growth.h` реально тратят очки атрибутов и перков у жителей на лету;
  - `Desires@src/game/desire.h` + `quests.csv` (`З7а–в`) и `cond_eval@src/game/condition.h` (`З6`) замкнули каркас условий и желаний.

**Так почему же, зайдя на этаж 6 или 4 прямо сейчас, игрок всё равно видит «полусонный муравейник», а не живой Дом со сложной экологией?**

Потому что между **мотором** (физика, ведение, восприятие, стрельба) и **миром** (зоны, фракции, 68 мобов, предметы) прямо сейчас зияет **мозговая пустота**: в `src/game/` до сих пор живут одновременно **ДВА старых мозга** (13-интентный порт из ГХ1 в `ai.cpp` и сумма глаголов в `place.cpp`), а у жителей **нет ни одной профессии**, у спутников **нет мозга**, а у 68 мобов **45 одноразовых поведений** размазаны между `mob_behaviour.cpp`, `wander.cpp`, `combat.cpp` и 5 хардкод-ветками в `main.cpp`!

---

### 1.2. Полная опись дефектов, костылей и мёртвого груза (сверено по коду `HEAD 22bcd6cd`)

Ниже — каждый конкретный разрыв с точным адресом в коде, диагнозом «почему это портит игру» и способом сноса.

| # | Класс | Точный адрес в коде `HEAD 22bcd6cd` | Что сломано / мёртвый груз сейчас | Как это ощущает игрок | Лечение в этом плане |
|---|---|---|---|---|---|
| **D1** | **Шизофрения двух решателей** | `IntentId@src/game/ai.h:29-44`, `score_intents@src/game/ai.cpp:121-224` vs `place_pick_impl@src/game/place.cpp` | `score_intents` судит 13 старых интентов (с `IntentFactionAssault`, 10+ занулённых полей `Perception`: `orderedCombat`, `cornered`, `inShelter`, `isTraveler`, `fire`, `fog`, `grudge`), а `place_errand_step` в том же тике заново считает сумму S13bis по 21 глаголу `verbs.csv` и **не читает `currentIntent`**! Более того: на этаже 4 `score_intents` выдал `IntentCombat` 6 жителям из 9 при **0 видимых врагов** (потому что `p.armed (+18) + tr.risk*22 + tr.duty*10` перебивают `IntentWander` вообще без врага в поле зрения!). | Житель «решил бой» в пустой комнате, а на деле его ведёт `place.cpp` по делам или `wander`; толпа не знает, зачем она живёт. | Полный снос `IntentId` и `score_intents` → единая сумма S13bis + реестр ИИ-модулей `Б19` (Раздел 2). |
| **D2** | **Мёртвый груз `AiBrain` и 6 из 8 видов памяти** | `AiBrain::decisions/switches@src/game/ai.h:65-66`; `Perception::grudge@src/game/ai.cpp:399`; `MemoryRecall::foe@src/game/ai.cpp:353`; `kSiteIntents@src/game/ai.cpp:74-80`; `AiMemory::forget@src/game/ai.cpp:312` | Из 8 видов `MemoryKind` реально пишутся только `MemDanger` и `MemHurt` (`ai.cpp:488, 572`). `MemFoe`, `MemFood`, `MemWater`, `MemRest`, `MemToilet`, `MemAlly` имеют **0 производителей**. `forget()` не вызывается при смерти (слот-труп сохраняет чужую память!). `ai_step` на стр. `626-629` проверяет `IntentFlee \|\| IntentSafety`, хотя `owned` ставится только внутри `if (brain.currentIntent == IntentFlee)` (стр. 581). | Впустую жжётся память (64 Б/строку, до 64 МиБ на пул) и CPU-циклы на обход 8 мёртвых слотов, а реальной боевой памяти «где я видел врага 4 секунды назад» (`LastSeenPos`) НЕТ — стоит игроку зайти за угол, стрелок мгновенно «забывает» его на следующем тике восприятия! | Снос мёртвых полей `AiBrain`/`MemoryKind` (Р2 №8–14), замена на лёгкий POD-блок боевой памяти `CombatMemory` (`LastSeenPos`, `LastAttacker`, накопитель обнаружения) на теле. |
| **D3** | **Нулевые профессии (`FactionTraits`-заглушка)** | `kFactionTraits@src/game/ai.h:125-132`; `ai.cpp:183, 193` (`/* 0: no occupations */`) | Все 380 жителей этажа 6 отличаются лишь 6 числами фракции (`duty`, `sociability`, `risk`, `panic`, `patrolDrive`, `workDrive`). `Own` («Свои») просто скопирован с `Citizens`. У торговца, санитара, ликвидатора, техника и культиста **один и тот же мозг**. | Все жители ведут себя одинаково: либо бессмысленно бродят, либо идут пить/спать. Ни патрулей ОГЛ в парах, ни врачей, лечащих раненых, ни паникующих лавочников, ни мародёров. | Реестр 10 ИИ-модулей профессий `Б19` (Раздел 3) + колонка `aiModule` (`u8`) в `NpcPool`. |
| **D4** | **Ловушка `Д2г`: ближний бой всё ещё в костыле `faction_feud_step`** | `faction_feud_step@src/game/faction_relations.cpp:127-244`; `player_melee_step@src/game/combat.cpp:1881-2022` | Жители в ближнем бою дерутся через хеш-лицензию `1/64` (`npc_seeks_fight`), слепой шар `kFeudRadius = 8 м` (сквозь стены!), сырой `apply_damage` мимо `act_start`, с костылём «пол 50 % HP» (`kFeudMinHpPct`) и зашитым списком фракций `isFatalFeud`. А `player_melee_step` бьёт только `MobRef` и только от `CameraTag`! При этом **ловушка ревью Д2в**: любой заявитель ближнего боя рангом `Fight` обязан заявлять **КАЖДЫЙ тик** и стоять **ДО `serve_step`**, иначе фазовая заявка раз в 8 тиков рвёт трапезу и каждый раз сжигает еду из сумки! | Безоружный или с ножом житель при встрече с врагом игнорирует его 19 из 20 раз, а игрок не может ударить ломом враждебного Дикого или бандита! | Перевод замаха в общую дверь `melee_step` (для любого тела, по любому живому телу/атому S31) + ветка ближнего боя внутри `ai_fight_step` (каждый тик до `serve_step`) + полный снос `faction_feud_step` (Раздел 6). |
| **D5** | **Нарушение Лестницы `L7 → L8` (`up=2`, `faction=6`)** | `perceive.cpp:10, 73` (`#include "faction_relations.h"`, `bodies_hostile`); `sight_probe.h`; `tools/ladder_ledger.txt:22-23, 68-69` | Восприятие (`L7`) напрямую включает `faction_relations` (`L8`) и читает матрицу 6×6 на каждую пару тел в `perceive_step`. Также `faction_relations` сидит в `cycle` из-за `ai.h` и `combat.h`. | Блокирует чистоту Лестницы S33 и мешает системным личным обидам (`LastAttacker`, S27.17 п.4). | Шаг `Д2д`: проход L8 раз в тик (при изменении матрицы) раскладывает 6-битную `hostileMask` (`u8`) в строку пула/таблицу `FactionHostility` — `L7` читает только байт-число (S33 п.5) + свой слот `LastAttacker`. Вычёркиваем `up perceive.cpp`, `faction perceive.*`, `cycle faction_relations`. |
| **D6** | **Скрытый баг слуха: `NpcId` против `entt::entity`** | `encumbrance.cpp:~182` (публикует `NpcId`) vs `perceive.cpp:252` (`entt::to_integral(e)`) и `sight_probe.h:~347` | Топот и боевые шумы кладут разные типы идентификаторов в поле `source` кольца `NoiseField` — слушатель сравнивает `NpcId` с `entt`-индексом. Скрыто только потому, что тяжесть топота `1 < kInvestigateMinSeverity (2)`. Как только появится крадущийся/бегущий шум порога ≥ 2, NPC начнёт расследовать **собственные шаги**! | При первом же включении слышимости бега/ближнего боя (`NoiseSource::Melee`) толпа сойдёт с ума, оборачиваясь на себя. | Единый ключ источника шума (`std::uint32_t entt::to_integral(e)` для всех воплощённых тел, `0` для мира) во всех публикаторах (`encumbrance.cpp`, `combat.cpp`, `door_crowd.cpp`). |
| **D7** | **Огневой брак: дульный вынос 1.7 м сквозь стены, нет проверки союзников, нет `ActLock`, нет `LastSeenPos`** | `kMuzzleForward = 1.7f@combat.h:190`; `ai_fight_step@ai.cpp:838-870`; `ranged_step@combat.cpp:1625` | 1) Пуля рождается в 1.7 м перед глазом без проверки `sub_march(eye, muzzle)` — вплотную к тонкой стене/двери стрелок стреляет **сквозь стену**. 2) Стрелок не проверяет луч на своих — расстреливает спину союзника/игрока, что через свидетеля (`Strike −2`) грозит **каскадом вражды нейтральных фракций** (риск ревью Д2в: ~25 дробин превращают `Cit–Cul` во врагов). 3) `ranged_step` не проверяет `ActLock` (оглушённый/взглядо-запертый продолжает стрелять). 4) `ai_fight_step` не имеет гранат (хотя `ai_equip_step` уже честно кладёт гранату в ПКМ-руку — `ai.cpp:812-832`!) и не помнит точку цели при заслонении. | В узком коридоре спутник или союзник-ликвидатор с дробовиком гарантированно пристрелит игрока в затылок; враг, зайдя за колонну на 0.2 сек, обрывает бой. | Марш `eye → muzzle`, проверка союзного луча до спуска курка, проверка `ActLock`, боевой слот `LastSeenPos` + подавление/фланг, бросок гранаты ПКМ-рукой (`Д4`) (Разделы 4 и 6). |
| **D8** | **68 мобов: зоопарк из 46 `MobBehaviour`, 5 хардкодов `GIGA_CONTENT_WALL` и «мгновенные» ступеньки** | `MobBehaviour@mob_table.h:44-57` (46 значений: 19 живых, 21 мёртвое, 5 в `main.cpp` по `tools/content_ledger.txt`); `mob_attack_step@combat.cpp:474-667`; `code-revision.md` Р6 №37–38 | 1) 5 видов мобов зашиты в `main.cpp` (`Lampovy`, `Lampoglaz`, `SporeCarpet`, `TonkayaTen`, `GlubinnayaTen`), ауры бьют только игрока. 2) Выстрел моба (`mob_attack_step`) — вторая реализация стрельбы без патронов, разброса, шума и **линии огня** (стреляет сквозь стены!). 3) У мобов нет `Climb` — они телепортируются на ступеньку в атом, а нав не судит обрывы и вертикаль временем (`S30` п.6). 4) 21 значение `MobBehaviour` вообще никто не читает. 5) Реген лоточника в воде в `main.cpp` даёт `0 HP` и объявлен владельцем **легаси — снести**. | Большинство из 68 мобов ощущаются одинаковыми «бегущими хитбоксами»; дальнобойные твари простреливают углы; а культовые твари (Скульптура, Блоб, Псевдолифт, Паупсина, Сквозняк) либо обрезаны, либо держатся на костылях `main.cpp`. | Декомпозиция всех 68 мобов на **12 переиспользуемых ИИ-модулей** + перенос всех спецмеханик в строки `data/actions.csv` (`Д4–Д5`) + `Climb` мобам из колонок `mobs.csv` + снос 21 мёртвого `MobBehaviour` и 5 строк `content_ledger.txt` (Раздел 5). |
| **D9** | **Хромая комната и безымянный быт** | `room_supply.h` (нет СРЕДА/ФОРМА/НАРОД, Р3 №24); `kVerbPoses@body_pose.cpp` (20 строк при 21 глаголе `fulfil`, Р1 №4); `ai_patrol_step` (нога не закрывается, Р3 №23); нет строк `heal`/`sit`/`work` в `actions.csv` (`Д6`) | Комната не умеет предлагать «темнота = логово» (СРЕДА), «тупик = засада» (ФОРМА), «толпа = общение» (НАРОД). Житель хочет лечиться (`heal`), но строки действия нет — умирает с аптечкой в сумке. Наряд `ai_patrol_step` дёргается и висит на `IntentPatrol`. | Экология комнат (разбил лампу → приползли твари, открыл лавку → пришли покупатели) и бытовые сцены (санитар бинтует, техник чинит щиток, жильцы сидят на скамье) пока выключены. | Досборка `room_supply` (СРЕДА/ФОРМА/НАРОД), `GIGA_TABLE_BY_ENUM` на `kVerbPoses`, строки `heal`/`sit`/`work`/`use_psi` в `actions.csv` (`Д6`), перенос патруля в ИИ-модуль (Разделы 2, 3, 6). |

---

### 1.3. Главный архитектурный вывод диагноза

У нас **УЖЕ ЕСТЬ** почти всё тяжёлое железо ядра: тор, субвоксели, гравифрейм, граф зон `ZoneNav`, единый писатель скорости `guide_step` с 8 рангами, восприятие `perceive_step` с `sub_march`, прицел `Aim`, единая дверь окон `act_start`, единая свёртка величин `body_quantity` + `effects.csv`, перки `perks.csv`, условия `conditions.csv`, желания `Desires` и 6-я фракция `Faction::Own`.

Нам **НЕ НУЖНО** изобретать громоздкий GOAP, Behavior Tree на куче указателей или второй решатель поверх `place.cpp`. Чтобы GigaHrush 2 взорвался живыми перестрелками, напарниками и по-настоящему страшным бестиарием из 68 тварей, нужно сделать **ровно четыре чистых, ортогональных инженерных шага**:

1. **Похоронить 13-интентный словарь `IntentId`** и сделать **`Б19` (реестр ИИ-модулей)** единым источником слагаемых суммы S13bis, боевых заявок и выбора способностей `actions.csv`.
2. **Насадить 10 профессий-модулей жителей + системный модуль `ai_companion` («Свои»)** поверх готовых `Faction::Own`, `dialogues.csv` (`З8`) и `cond_eval` (`З6`).
3. **Свернуть 68 мобов в 12 ИИ-модулей хищников + строки способностей `actions.csv` (`Д4–Д5`)**, выжигая все 5 строк `GIGA_CONTENT_WALL` в `main.cpp` и переводя мобий выстрел и ближний бой в одну дверь со стрельбой и ударом жителей.
4. **Довести тактику боя (`Д2г–Д6`)**: `LastSeenPos`, проверка дружественного огня, укрытия/перебежки, гранаты ПКМ-рукой, ближний бой любого тела, бытовые действия с позами (`heal`, `sit`, `work`).

---
## 2. КАНОНИЧЕСКАЯ АРХИТЕКТУРА `Б19` — РЕЕСТР ИИ-МОДУЛЕЙ (`src/game/ai_module.h`) И СМЕРТЬ 13-ИНТЕНТНОГО СЛОВАРЯ

### 2.1. Главный принцип `CANON S27.8` + `S27.17 п.1` + `core-closure.md §Б19`

> *«Профессия по смыслу — ИИ-модуль, мозги актора на этаже (та же форма, что модуль этажа!)»* — владелец, 2026-12-02 / 2026-12-04.
> *«ИИ-модуль — ИСТОЧНИК спроса и предложения, а не второй решатель. Цель выбирает ОДНА сумма `S13bis`.»* — `CANON S27.17 п.1`.

Почему почти во всех «умных» инди-играх ИИ-модули превращаются в спагетти? Потому что авторы делают из каждого модуля *самостоятельный конечный автомат*, который начинает сам двигать тело, сам крутить голову, сам лезть в инвентарь и драться с системой нужд за контроль над `Velocity`. У нас в GigaHrush 2 эта ошибка уже пережита и выжжена кровью (`S13bis`, `S25`, `S33`).

Поэтому **ИИ-модуль `Б19` — это НЕ второй решатель и НЕ иерархия классов с `virtual`.** Это **строка в плоской таблице чистых C-совместимых функторов (`GIGA_TABLE_BY_ENUM`)**, которая подключается ровно в **четыре законных шва существующего конвейера**:

```
┌─────────────────────────────────────────────────────────────────────────┐
│                    ОДИН ТИК 125 Гц ДЛЯ ЛЮБОГО ТЕЛА                      │
├─────────────────────────────────────────────────────────────────────────┤
│ 1. ВОСПРИЯТИЕ (perceive_step, 1/8 стаггер, L7)                          │
│    Конус зрения + sub_march + слух NoiseField + накопитель обнаружения  │
│    → обновляет Senses + CombatMemory (lastSeenPos, detectE3) + Aim      │
│                                                                         │
│ 2. ТАКТИКА И БОЙ (ai_tactic_step, КАЖДЫЙ тик, ДО serve_step! L7)        │
│    [ШОВ 2: module.tactic(AiTacticCtx&)]                                 │
│    Если есть живая угроза / приказ спутника / способность моба:         │
│      → заявляет SteerRank::Fight / Flee / Companion в guide_step        │
│      → кладёт Aim + hand_trigger / body_act_request (actions.csv)       │
│    (Заявка КАЖДЫЙ тик рвёт serve_step мгновенно — ловушка Д2в закрыта!) │
│                                                                         │
│ 3. БЫТ И ДЕЯНИЯ (serve_step → place_errand_step, L7)                    │
│    [ШОВ 1: module.demand(AiDemandCtx&, DemandE3 out[kVerbCount])]       │
│    Суммирует базовые нужды + здоровье + слагаемые ИИ-модуля + якоря     │
│    → ОДНА СУММА place_pick_impl выбирает (RoomId, VerbId)               │
│    → заявляет SteerRank::Errand / Patrol; по прибытии serve_start       │
│                                                                         │
│ 4. ЭКИПИРОВКА (ai_equip_step, 1/250 стаггер, L7)                        │
│    [ШОВ 3: module.equip_score(AiEquipCtx&, ItemId) → float]             │
│    Медик ценит аптечку/бинт, ликвидатор — автомат+броню, техник — лом   │
│                                                                         │
│ 5. ПРОГУЛКА (wander_step, 1/8 стаггер) → ЕДИНЫЙ ПИСАТЕЛЬ guide_step     │
│ 6. ИСПОЛНЕНИЕ ОКОН (ranged_step, melee_step, ability_step → act_start)  │
└─────────────────────────────────────────────────────────────────────────┘
```

И **четвёртый (статический) шов** — **Паспорт модуля** (данные, читаемые генератором населения, сборщиком этажа `Б14` и экономикой `Б18`):
- `defaultLootProfile`: имя профиля в `data/loot_profiles.csv` (ключ `фракция × модуль`);
- `senseSightMult`, `senseHearMult`, `fovCos`: поправки зрения/слуха (например, снайпер-ликвидатор видит дальше, слепой Слепоглаз — `fovCos > 1.0f`);
- `baseAbilities[4]`: индексы врождённых способностей из `data/actions.csv` (`ActionId`, до 4 штук);
- `flags`: битовая маска свойств мозга (`kAiModCanPatrol`, `kAiModIgnoreSamosborPanic`, `kAiModCompanion`, `kAiModMonster`, `kAiModCallAlliesOnHit`, `kAiModBreaksWalls`).

---

### 2.2. Точная C++23 форма реестра и место на Лестнице `S33`

Чтобы не породить **ни одного нового ребра `up` и ни одного нового члена `cycle`** в `tools/ladder_ledger.txt`, разделяем **словарь идентификаторов (`T`)** и **реестр реализации (`L7`)** точно по образцу `damage_channel` (`T`) + `combat` (`L7`) и `faction` (`T`) + `faction_relations` (`L8`):

1. **`src/game/ai_module_id.h` — ступень `T` (ТАБЛИЦА, 0 включений ступеней выше `core`).**
   Его свободно включают `npc_pool.h` (`P`), `mob_table.h` (`T`), `floor_spec.h` (`T`), `dialogues` (`T`/`L8`), `save.h` (`S`) и весь `L7`.
2. **`src/game/ai_module.h` + `src/game/ai_module.cpp` — ступень `L7` (ТЕЛА).**
   Реализует плоскую таблицу функторов `kAiModules[kAiModuleCount]`, зовёт только `L7` и ниже (`guide`, `place`, `combat`, `perceive`, `action`, `effect`, `noise`, `room`). **Ни одного включения `L8`!**
3. **Подмодули по доменам** (внутри `src/game/ai_modules/` — компилируются `GLOB` в `giga_game` автоматически, без правки `CMakeLists.txt`):
   - `src/game/ai_modules/residents.cpp` — 10 модулей профессий жителей;
   - `src/game/ai_modules/companion.cpp` — системный модуль спутника `AiMod::Companion`;
   - `src/game/ai_modules/bestiary.cpp` — 12 модулей бестиария (покрывают все 68 видов `data/mobs.csv`).

#### Заголовок `src/game/ai_module_id.h` (ступень `T`, Pure POD, 1 байт)

```cpp
#pragma once

#include <cstddef>
#include <cstdint>

#include "core/table_guard.h"

namespace giga::game {

enum class AiModuleId : std::uint8_t {
    // --- Жители (профессии и соц. роли, 0..15) ---
    CitizenBase = 0,       // обыватель — быт, самооборона, паника в герму
    LiquidatorGuard,       // патруль ОГЛ — пары, подавление, зачистка мобов
    TraderKeeper,          // лавочник/бармен — охрана точки, зов охраны
    MedicSanitar,          // санитар — приоритет heal союзникам и себе
    ZhekTechnician,        // техник ЖЭК — щитки, трубы, ремонт, двери
    ScavengerBreaker,      // артельщик-ломатель — лут, трупы, отход с грузом
    CultistSeam,           // культист Шва — тяга к Самосбору и аномалиям
    RaiderWild,            // дикий мародёр — засады по шуму, гранаты, отжим
    ScientistResearcher,   // научный — сбор проб, терминалы, кайтинг
    BureaucratClerk,       // клерк/начальник — кабинет, протоколы, зов ОГЛ

    // --- Системный спутник (10) ---
    Companion,             // «Свои» (CANON S19) — следование, прикрытие, лифт

    // --- Бестиарий 68 мобов (12 переиспользуемых архетипов, 11..22) ---
    MobSwarmPack,          // стайный фланкер/окружитель (Сборка, Рой, Собаки, Крысоножка)
    MobBruiserWall,        // стенной боец/тяж (Тварь, Панельник, Косторез, Сейфгард)
    MobBreacherJuggernaut, // стенолом/танк (Бетоноед, Бетонник, Ползун, Закалённая Арматура)
    MobStalkerShadow,      // засадник темноты/эха/спины (Теневик, Безэхий, Тонкая/Глубинная Тень)
    MobWeepingSculpture,   // квантовый замиратель на взгляде (Скульптура)
    MobAmbushMimic,        // мимик/мебель/лифт/ложный патруль (Псевдолифт, Ковёр, Арматура, Нелюдь, Чёрный Ликвидатор)
    MobSpitterControl,     // дальнобойный контролёр/стрелок (Паупсина, Глаз, Робот, Трубный Автомат, Параграф, Лампоглаз)
    MobTurretRooted,       // стационарная турель/улей (Идол, Канц. Идол, Борщевик, Кровавое Растение, Слепоглаз)
    MobBlobOozeWater,      // слизь/вода/кислотный след (Слизневик, Жижевая, Лоточник, Водяной Кошмар, Чернослиз)
    MobSprinterBurst,      // рывковый спринтер и фазер (Трескотник, Дух, Ложный Дух, Туманник, Туманная Акула)
    MobHiveSpawner,        // матка-спавнер и паразит-командир (Матка, Хоровая Матка, Мухожук, Головной Слизень, Собранный)
    MobBossHerald,         // босс-командир/вещатель (Жирняк, Вестник, Творец, Червие, Протокольник, Олгой)

    Count
};

inline constexpr std::size_t kAiModuleCount =
    static_cast<std::size_t>(AiModuleId::Count);
static_assert(kAiModuleCount <= 64, "u8 ID с запасом под моды и новые роли");

struct AiModuleNameRow {
    AiModuleId id;
    const char* token;   // стабильный ASCII-ключ для CSV (mobs.csv, dialogues.csv, loot_profiles.csv)
    const char* nameRu;  // строка HUD / прибора
};

extern const AiModuleNameRow kAiModuleNames[kAiModuleCount];
AiModuleId ai_module_from_token(const char* token) noexcept;

} // namespace giga::game
```

#### Хранение в `NpcPool` (`src/game/npc_pool.h`, ступень `P`) и в `MobDef` (`src/game/mob_table.h`, ступень `T`)

- **В `NpcPool`:** добавляется ровно одна плотная колонка `std::vector<std::uint8_t> aiModule_;` (LIVE-колонка, как `age_`/`sex_`: `1 Б` на запись = `1 МиБ` на миллион записей; 0 хипа в тике). Аксессоры `AiModuleId ai_module(NpcId id) const` и `void set_ai_module(NpcId id, AiModuleId m)`. Едет в `NpcPool::save_rows` / `load_rows` (бамп `kSaveVersion` — сейвы не щадим, `AGENTS.md`).
- **В `data/mobs.csv` и `MobDef`:** колонка `ai_module` (строка-имя из `kAiModuleNames`, проверяется `tools/gen_mob_table.py` — опечатка ломает сборку!) заменяет устаревшую колонку `behaviour` (`46` одноразовых значений `MobBehaviour` сносятся после завершения миграции Д5). В `MobDef` (`44 Б`) байт `behaviour` (смещение 26) просто становится `std::uint8_t aiModule;` — **размер `MobDef` остаётся ровно 44 байта!**

#### Боевая память и якоря тела (`src/game/ai_module.h`, ступень `L7`, Pure POD)

Вместо 64-байтового `MemoryRow` с 6 мёртвыми слотами из 8 и 16-байтового `AiBrain` с `IntentId`/`decisions`/`switches` тело получает **два крошечных, живых, 100% читаемых POD-компонента**:

```cpp
// Якоря комнаты на теле (CANON S13.6: 4..8 RoomId) — 8 байт POD
struct RoomAnchors {
    RoomId home = kNoRoom;      // своя жилая комната / логово моба
    RoomId work = kNoRoom;      // рабочее место / пост КПП / лавка
    RoomId favourite = kNoRoom; // бар / святилище / гнездо
    RoomId avoided = kNoRoom;   // комната, где получил тяжёлую рану
};
GIGA_ROW(giga::game::RoomAnchors);
GIGA_ROW_BYTES(giga::game::RoomAnchors, 8);

// Боевая оперативная память живого тела (UT99 LastSeenPos + X-Ray detect + S27.17 п.4)
// Живёт ТОЛЬКО на воплощённом теле, гаснет при развоплощении/смене этажа (S27.17 п.4).
struct CombatMemory {
    vec3 lastSeenPos{0.0f, 0.0f, 0.0f};   // 12 Б: где последний раз видел врага
    vec3 coverPos{0.0f, 0.0f, 0.0f};      // 12 Б: выбранная точка укрытия/фланга
    Entity foe = entt::null;              //  4 Б: текущий приоритетный враг
    Entity lastAttacker = entt::null;     //  4 Б: S27.17 п.4 «кто меня ударил» (личная обида)
    std::uint32_t lastSeenTick = 0;       //  4 Б: тик последнего визуального контакта
    std::uint32_t lastHitTick = 0;        //  4 Б: тик последнего полученного урона
    std::uint16_t detectE3 = 0;           //  2 Б: накопитель обнаружения 0..1000 (X-Ray)
    std::uint8_t tacticState = 0;         //  1 Б: 0=Idle, 1=Engage, 2=Suppress, 3=Flank, 4=Retreat, 5=Cover
    std::uint8_t flags = 0;               //  1 Б: бит0=alertedByAlly, бит1=coverValid, бит2=inSightNow
};
GIGA_ROW(giga::game::CombatMemory);
GIGA_ROW_BYTES(giga::game::CombatMemory, 40);

// Контракт функторов ИИ-модуля (0 virtual, плоская таблица kAiModules[])
struct AiDemandCtx {
    const Registry& reg;
    const NpcPool& pool;
    const FloorRooms& rooms;
    const Field<float>* danger;
    Entity self;
    NpcId npcId;               // kInvalidNpc для моба
    const MobDef* mob;         // nullptr для жителя
    int cx, cy, cz;
    std::uint64_t tick;
};

struct AiTacticCtx {
    Registry& reg;
    const NpcPool& pool;
    const MacroGrid& grid;
    const ZoneNav* zones;
    const FloorRooms& rooms;
    const GravityFrame& gf;
    const SteerGround& ground;
    NoiseField* noise;
    Entity self;
    NpcId npcId;
    const MobDef* mob;
    const Transform& tr;
    const Senses* senses;
    CombatMemory& mem;
    std::uint64_t tick;
    bool samosborActive;       // читается из поля/сирены, не глобал-костыль
};

using AiDemandFn = void (*)(const AiDemandCtx&, DemandE3 out[kVerbCount]);
using AiTacticFn = bool (*)(AiTacticCtx&);  // true = модуль заявил ход/бой в этот тик
using AiEquipFn  = float (*)(const ItemDef&, const RangedDef*, const MeleeDef*);

struct AiModuleDef {
    AiModuleId id;
    const char* lootProfile;       // строка data/loot_profiles.csv
    float sightMult;               // множитель дальности зрения (1.0 базово)
    float hearMult;                // множитель слуха
    float panicFactor;             // вклад в поле danger при бегстве (замена FactionTraits::panic)
    float courageFactor;           // порог соотношения сил для боя vs бегства
    std::uint32_t modFlags;        // kAiMod*
    AiDemandFn add_demand;         // добавляет слагаемые к DemandE3[kVerbCount] (не затирает нужды!)
    AiTacticFn run_tactic;         // тактика боя/способностей/следования (каждый тик до serve_step)
    AiEquipFn  score_item;         // nullptr = стандартный скорер оружия/брони
};

extern const AiModuleDef kAiModules[kAiModuleCount];
GIGA_TABLE_BY_ENUM(kAiModules, &AiModuleDef::id, kAiModuleCount);
```

**Почему это архитектурный шедевр под наши жёсткие ограничения:**
1. **0 виртуальных вызовов и 0 аллокаций:** один прямой вызов по индексу `kAiModules[modIdx].run_tactic(ctx)` в плоском массиве.
2. **Полная совместимость с S13bis:** `add_demand` *прибавляет* (clamp до `kDemandFull = 1000`) слагаемые модуля к базовому спросу `demand_from_needs` + `demand_add_health`. Если у ликвидатора лопнул мочевой или HP < 25%, нелинейная кривая `verb_pressure` из `verbs.csv` честно перебьёт его тягу к `patrol`/`work` — без единого `if` и без «аварийных интентов»!
3. **100% соблюдение Лестницы `S33`:** `ai_module.h` не включает `faction_relations.h`, `condition.h`, `desire.h` или `conversation.h`. Диалог (`L8`) вызывает дверь `pool.set_ai_module(id, AiModuleId::Companion)` и `faction_set(pool, id, Faction::Own)` вниз на `P`/`L7`.
4. **Единый закон для жителей И мобов:** у жителя `modId = pool.ai_module(nr->id)`, у моба `modId = static_cast<AiModuleId>(mob_def(kind).aiModule)`. Одна диспетчеризация, одна шина, одна дверь окон `act_start`.

---

### 2.3. План хирургической ликвидации 13-интентного словаря `IntentId` и мёртвого груза `code-revision.md`

Чтобы снос `IntentId` (`code-revision.md` Р2 №8–14, Р6 №40) прошёл **без единого сломанного читателя и с зелёным `ctest`**, вот полная карта замены всех нынешних потребителей `IntentId` и `AiBrain`:

| Нынешний символ (под снос) | Где читается сегодня | Чем заменяется в новой системе `Б19` |
|---|---|---|
| `IntentId` (13 шт.), `kIntentName`, `kIntentScoreChannel`, `score_intents`, `select_intent`, `select_intent_raw` | `ai.h`, `ai.cpp`, `suite_utilai.inl` | **СНОС.** Решение быта = `ErrandPlan::verb` (`VerbId` из `verbs.csv`); решение боя/бегства = `CombatMemory::tacticState` + `Steer::rank`. |
| `AiBrain` (`currentIntent`, `decisions`, `switches`, `lastHp`, `stateTimer`, `nextDecisionAt`) | `ai.h:62-72`, `ai.cpp` | Заменяется на `CombatMemory` (боевое состояние) + `ErrandPlan` (бытовая цель и её `verb`). `decisions`/`switches` сносятся целиком (0 читателей). |
| `Perception` (22 поля, 12 заглушек, `grudge` без читателя) | `ai.h:339-375`, `ai.cpp:502-549` | **СНОС.** Тактика читает `Senses` + `CombatMemory` + `Needs` напрямую; `place.cpp` читает `DemandE3[kVerbCount]`. |
| `AiMemory`, `MemoryKind` (6 из 8 без производителя), `kSiteIntents`, `MemoryRecall::foe` | `ai.h:140-337`, `ai.cpp:243-422` | **СНОС** 64 МиБ мёртвой таблицы. Память об опасной клетке/комнате живёт в двух канонических местах: `RoomAnchors::avoided` (8 Б на теле) + `room_rep` на комнате (S13.6) + `CombatMemory::lastSeenPos` (40 Б на теле). |
| `kFactionTraits` (`ai.h:117-138`) | `ai.cpp` (`score_intents`, `ai_panic_publish_step`) | Переносится в поля `AiModuleDef` (`panicFactor`, `courageFactor`) + слагаемые конкретных модулей профессий. |
| `ai_panic_publish_step` (`brain.currentIntent == IntentFlee`) | `ai.cpp:731-753` | Проверяет `Steer::rank == SteerRank::Flee && steer_claim_live(steer, tick)` — источник паники в поле `danger` теперь совпадает с реальным бегством на 100%! |
| `ai_patrol_step` (`brain.currentIntent == IntentPatrol`) | `ai.cpp:637-729` | Переносится в `place_errand_step` (через глагол `kVerbPatrol` и якоря зон + бонус «давно не был» S13.2) и тактический патруль модуля `LiquidatorGuard`. Заодно закрывается баг Р3 №23 («нога наряда не закрывается»). |
| `ai_fight_step` (`brain.currentIntent == IntentCombat`) | `ai.cpp:838-870` | Становится диспетчером `ai_tactic_step`: решение «бить/стрелять или бежать» принимает сам модуль (по `Senses.foe`, `CombatMemory`, `courageFactor` и реальному соотношению сил `allyPower` vs `hostilePower` — прощай баг «решил бой без врага»!). |
| `speech.cpp` (выбор ситуации реплики по `IntentId`) | `src/game/speech.cpp` | Маппинг по `Steer::rank` (бой/бегство) → `Acting` (ест/пьёт/лечится) → `ErrandPlan::verb` (`kVerbWork`/`kVerbSocial`/`kVerbPatrol`/`kVerbTrade`) → `CombatMemory::tacticState`. |
| `hud_ui.cpp` / отладочная панель F1 | `src/app/hud_ui.cpp`, `main.cpp` | Показывает имя ИИ-модуля (`kAiModuleNames[mod].nameRu`), активный глагол (`kVerbName[plan.verb]`) и боевой статус (`tacticState`). |
| `needs_step` неиспользуемые `mem`, `now` | `src/game/needs.h` (Р2 №13) | Параметры снимаются при сносе `AiMemory`. |

> **Критическая поправка для прибора `[boi]` (`ai.cpp:872-899`):** после сноса `IntentCombat` счётчик `BoiCensus::fight` считает тела, у которых `CombatMemory::tacticState` ∈ `{Engage, Suppress, Flank}` (т. е. реально вступившие в бой с живым врагом, а не фантомные 6 из 9 на пустом этаже 4!).

---

## 3. АРХЕТИПЫ МОЗГОВ ЖИТЕЛЕЙ: 10 ПРОФЕССИЙ КАК ИИ-МОДУЛИ, ОЖИВЛЯЮЩИЕ ДОМ

Главная болезнь «плоского ИИ» — когда мир меняется от действий игрока, а люди вокруг ведут себя как одинаковые статисты. Ниже — **10 ИИ-модулей профессий** (`AiModuleId::CitizenBase .. BureaucratClerk`), которые превращают каждый этаж Гигахруща в живую экосистему, где сразу считывается, **кто перед тобой**, ещё до того, как ты навёл на него прицел.

### 3.1. Сводная матрица 10 модулей профессий

| # | `AiModuleId` | Фракции-носители | Профиль лута (`loot_profiles.csv`) | `courage` / `panic` | Главные глаголы спроса (`add_demand`) | Ключевая фишка тактики (`run_tactic`) |
|---|---|---|---|---|---|---|
| 1 | `CitizenBase` | Citizens | `citizen_base` | `0.30 / 0.65` | `eat`, `drink`, `sleep`, `social`, `shelter` | Паникует и бежит в `kRoomTagHermetic` при Самосборе/стрельбе; если загнан в угол и есть ствол/нож — отчаянно отстреливается. |
| 2 | `LiquidatorGuard` | Liquidators | `liq_guard` | `0.85 / 0.15` | `patrol (+650)`, `work (+300)`, `shelter (+150)` | **Работа в парах**, огонь на подавление по `lastSeenPos`, сбегается на выстрелы (`NoiseSource::Gunshot`), приоритетно зачищает мобов и убийц на глазах (S19). |
| 3 | `TraderKeeper` | Citizens, Cultists, Scientists | `trader_keeper` | `0.45 / 0.40` | `trade (+800)`, `store (+500)` (якорь `work`) | Держит свою комнату-лавку; при нападении **кричит в `NoiseField`** (тревога созывает `LiquidatorGuard`), стреляет из подприлавочного дробовика/ПМ, отказывает в торге обидчику (`lastAttacker`). |
| 4 | `MedicSanitar` | Citizens, Liquidators, Scientists | `medic_sanitar` | `0.40 / 0.35` | `heal (+750)`, `work (+400)`, `store (+250)` | Видит раненых союзников (`HP < 70%`) в радиусе зрения → бежит к ним и применяет действие `heal_other` (`actions.csv` Д6) с бинтом/аптечкой! Подбирает медикаменты с пола. |
| 5 | `ZhekTechnician` | Citizens, Liquidators | `zhek_tech` | `0.50 / 0.30` | `work (+700)`, `craft (+550)`, `patrol (+250)` | Обходит комнаты с навесами щитков/станков/труб (`kRoomTagUtility`), запускает поток `work` у щитка, чинит выбитые двери (закрывает/включает), носит лом/гаечный ключ. |
| 6 | `ScavengerBreaker` | Citizens, Wild | `scavenger` | `0.55 / 0.35` | `profit (+750)`, `haul (+650)`, `wander (+300)` | Обыскивает свежие трупы и открытые ящики (кроме запертых сейфов!), берёт самое дорогое по `value_rub`; при перегрузе `>70%` не вступает в драку, а уносит добычу в свой `home` или к `trade`. |
| 7 | `CultistSeam` | Cultists | `cultist_seam` | `0.70 / 0.05` | `social (+500)` (святилище), `wander (+400)`, **инверсия `shelter`!** | **Не боится Самосбора и мобов** (`kMobVsFaction[Cultists] = +50`!): в фазу тревоги идёт в открытые коридоры, а при `danger` рядом может **открыть закрытую гермодверь**, впуская ужас внутрь! |
| 8 | `RaiderWild` | Wild | `raider_wild` | `0.78 / 0.20` | `hunt (+600)`, `profit (+550)`, `patrol (+350)` | Охотится на слабых/одиноких по шуму шагов и стрельбы; **кидает гранату из ПКМ-руки (`Д4`)** по группе/укрытию за углом; при HP < 35% резко рвёт дистанцию и отступает через соседнюю зону. |
| 9 | `ScientistResearcher` | Scientists | `scientist` | `0.35 / 0.45` | `work (+750)`, `craft (+600)`, `shelter (+400)` | Тянется к терминалам/лабстолам (`kVerbCraft`/`kVerbWork`) и аномальным комнатам; в бою держит максимальную дистанцию, использует пси-предметы (`Д6`) или пистолет, быстро отступает за спины `LiquidatorGuard`. |
| 10 | `BureaucratClerk` | Citizens, Liquidators | `clerk_office` | `0.20 / 0.75` | `work (+750)` (кабинет), `social (+350)`, `shelter (+600)` | Живёт между кабинетом (`sit` у стола — `Д6`) и столовой; при виде оружия в бою или преступления S19 **поднимает тревогу криком** и бежит в ближайшую комнату с `LiquidatorGuard` или гермодверью. |

---

### 3.2. Детальный разбор механики, ощущений и C++23 логики каждого модуля

#### 1. `CitizenBase` — Обыватель Дома (базовый модуль, ~45–55% мирных жителей)
- **Ощущение в игре:** Это «плоть» Хрущёвки. Они толпятся на кухнях, сидят на диванах, стоят в очередях у сортира, переговариваются в коридорах. Когда за стеной гремит выстрел или воет сирена Самосбора — толпа не стоит столбом: кто-то роняет дела, орёт и ломится к гермодвери, а отчаявшийся жилец с ржавым ПМ из кармана вжимается в угол и отстреливается от Твари, пока не кончатся патроны.
- **Слагаемые `add_demand`:** базовые нужды (`eat`/`drink`/`sleep`/`toilet`/`heal`) × `1.0`; `social += 220` (если нет угрозы); `shelter += 850` при активной тревоге/высоком поле `danger > 0.25f` (выбирает комнату с `kRoomTagHermetic` или высокой защитой!).
- **Тактика `run_tactic`:**
  - Если `senses->foe != null`: считает `selfPow = npc_combat_power(...)`, `foePow = foe_combat_power(...)`.
  - Если `selfPow >= foePow * 1.15f` (есть заряженный ствол или враг смертельно ранен) ИЛИ `cornered` (выход из зоны заблокирован / `steer_quit(Flee)`): вступает в бой (`SteerRank::Fight`, стрельба/замах).
  - Иначе: `SteerRank::Flee` — сперва ищет ближайшую комнату с `kRoomTagHermetic` / высокой безопасностью, если нет — бежит по `-grad(danger)` и `steer_exit_toward`.

#### 2. `LiquidatorGuard` — Патрульный ОГЛ (главный тактический противник и союзник)
- **Ощущение в игре:** Вот тут перестрелки перестают быть цирком и начинают вызывать **мурашки**. Ликвидатор не бродит хаотично и не умирает в одиночку:
  - **Сцепка пары (без координатора-монстра!):** если рядом (`< 12 м`) есть живой союзник-Ликвидатор с меньшим `NpcId` и он ведёт бой или патрулирует, второй получает слагаемое притяжения к его зоне/флангу (`~2.5–4 м` сбоку, не в одной точке, чтобы не слипаться в один хитбокс!).
  - **Расследование тревоги:** слышит выстрел (`NoiseSource::Gunshot`) или крик мирного (`NoiseSource::Alarm`) в пределах слуха → немедленно разворачивает `Aim` на портал звука и идёт с оружием наизготовку (скорость шага `kWalkSpeedMps`, не слепой бег в засаду).
  - **Огонь на подавление (`LastSeenPos`):** враг нырнул за угол → ликвидатор **не забывает его на следующем тике!** 2.5 секунды он держит ствол на угле (`Aim = mem.lastSeenPos`), делает 1–2 сдерживающих выстрела по точке укрытия (если в магазине > 40% патронов), затем идёт во фланг/приближение через `steer_pursue` к зоне `lastSeenPos`.
  - **Отношение к игроку:** пока `Faction::Own` дружественна/нейтральна к `Liquidators` (`rel >= 0`), ликвидаторы прикрывают игрока от мобов и Диких. Но стоит игроку на глазах свидетеля (`S19`) выстрелить в жильца или ликвидатора — матрица падает ниже `kHostileRelation (-50)`, и вся смена ОГЛ на этаже открывает по игроку скоординированный огонь.
- **Слагаемые `add_demand`:** `patrol += 650` (с бонусом «давно не был» по `zone_pick_near` — обходит КПП, лифтовые холлы, коридоры), `work += 300` (удержание комнаты-поста `anchors.work`), `heal += 200` при HP < 75%.
- **Тактика `run_tactic`:**
  - `courageFactor = 0.85f`: отступает только при HP < 20% без патронов.
  - Проверяет союзный луч (`friendly_in_line_of_fire`) до спуска курка; если союзник на линии — делает **боковой шаг-стрейф** (`target_dir(perp, kWalkSpeedMps)`) на `0.6 с`, чтобы открыть сектор огня!
  - Если у цели > 2 союзников рядом или цель за укрытием, а в ПКМ-руке есть граната (`Д4`) — метает гранату с криком-предупреждением (`NoiseSource::Alarm`).

#### 3. `TraderKeeper` — Лавочник / Бармен
- **Ощущение в игре:** Привязан к своей комнате-лавке (`anchors.work`). Пока всё спокойно — стоит за прилавком/ящиками, болтает с приходящими (`social`), перебирает вещи. Как только начинается бой в его комнате или его бьют:
  - Мгновенно публикует громкий крик в `NoiseField` (`NoiseSource::Alarm`, радиус 24 м) — сбегаются ближайшие `LiquidatorGuard`.
  - Если в сумке есть заряженный короткоствол/обрез — даёт отпор с дистанции прилавка (`Hold` + стрельба).
  - Слот `CombatMemory::lastAttacker`: если игрок попытался его обворовать (`rob` при свидетеле) или ударил — лавочник становится лично враждебным к нему до смены этажа (`S27.17 п.4`) и диалог-узел торговли возвращает отказ.
- **Слагаемые `add_demand`:** `trade += 800`, `store += 500` (привязка к `anchors.work` с весом +400, чтобы не уходил далеко, пока не припрёт `toilet`/`sleep`).

#### 4. `MedicSanitar` — Санитар / Врач Медпункта
- **Ощущение в игре:** Живое чудо системности! Вы видите в коридоре раненого ликвидатора после стычки с Панелником — через 5 секунд к нему подбегает санитар в белой гамме, приседает (поза `heal` — `Д6`) и перевязывает его на глазах, тратя реальный бинт из своей сумки! И это же публикует деяние `kVerbHeal` (`S19`: `+10` к отношению, `+6` репутации комнаты).
- **Слагаемые `add_demand`:** `heal += 750` (и для себя, и тяга к медкабинету/ящикам с медициной), `work += 400`, `shelter += 500` при тревоге.
- **Тактика `run_tactic`:**
  - До атаки врага проверяет живых дружественных тел в радиусе 14 м: если есть раненый (`hp * 100 < maxHp * 70`) и у санитара в сумке есть предмет с действием `heal`, а прямой угрозы в 5 м нет — бежит к раненому (`SteerRank::Errand`/`Fight`), на дистанции `<= 1.8 м` запускает `act_start(kActHealOther)` (`Д6`, окно 3.5 с, тратит бинт, лечит цель единой дверью лечения `S29 Ш2` + публикует `deed_publish(kVerbHeal)`).
  - В открытой перестрелке держится во второй линии (отступает на 8–10 м от врага, прикрываясь союзниками).

#### 5. `ZhekTechnician` — Техник ЖЭК / Электрик
- **Ощущение в игре:** Хрущёвка скрипит, моргает, течёт — а техник её чинит. Он ходит с ломом/ключом между электрощитками, верстаками и трубами, останавливается у них с рабочей позой (`kActWorkFlow`, `Д6`), закрывает распахнутые двери (в том числе гермодвери при сирене Самосбора — в отличие от Культиста!).
- **Слагаемые `add_demand`:** `work += 700`, `craft += 550` (комнаты со станками и щитками), `patrol += 250`.
- **Тактика `run_tactic`:** при сирене Самосбора сначала стремится к ближайшей открытой гермодвери на границе гермозоны и захлопывает её (`door_crowd` с приоритетом «закрыть при тревоге»), затем сам прячется внутри. В ближнем бою дерётся ломом (высокий урон + сбивает слабые замки/двери).

#### 6. `ScavengerBreaker` — Артельщик-ломатель / Мародёр-одиночка
- **Ощущение в игре:** Прагматичный сталкер Хруща. Как только где-то стихла перестрелка и упал труп (человек или моб), артельщик не лезет в лоб на пулемёт — он выжидает 4–5 секунд, подбегает к трупу, сгребает ценные патроны/ствол/артефакты (через общую дверь переноса `inventory_move`, `S14`!), и если рюкзак забит > 65% веса — сваливает к `TraderKeeper` или в свой `home`.
- **Слагаемые `add_demand`:** `profit += 750` (комната с высоким суммарным `value_rub` лежащего лута/трупов — оживляет мёртвый глагол `profit` из Р2 №17!), `haul += 650` (когда сумка полна — тяга в `home`/`trade`), `wander += 300`.
- **Тактика `run_tactic`:** если в зоне видимости есть труп (`Corpse` с непустым контейнером) и нет живого врага ближе 10 м — подходит и забирает лучший по `value_rub / weight` предмет (действие `loot` 1.2 с, прерываемое уроном). В бою стреляет на отходе, бросает бой, если враг сильнее.

#### 7. `CultistSeam` — Культист Шва (носитель ужаса и саботажа)
- **Ощущение в игре:** Самый жуткий человеческий архетип. Мобы его не трогают (`kMobVsFaction[Cultists] = +50`, `src/game/faction.h:69`), поэтому он спокойно гуляет среди Тварей и Кошмарищ, как пастух среди волков. Во время Самосбора его `panicFactor = 0.05` — он НЕ бежит в герму. Хуже того: если рядом закрытая гермодверь с испуганными жильцами внутри, а тревога в разгаре — Культист подходит снаружи и **пытается открыть её** (если не заблокирована замком/рубильником), устраивая эмерджентную драму без единого скрипта!
- **Слагаемые `add_demand`:** `social += 500` (святилища/тёмные комнаты), `wander += 400`, `shelter = 0` (полное отключение тяги к гермоукрытию — инверсия для Самосбора!).
- **Тактика `run_tactic`:** в бою с Ликвидаторами фанатичен (`courageFactor = 0.70`), любит ближний бой ножом/арматурой или пси-предметы (`Д6`), часто идёт на сближение, используя мобов как живой щит.

#### 8. `RaiderWild` — Дикий Мародёр (агрессор этажей 4, 5, Блейма)
- **Ощущение в игре:** Идеально ложится на сцену владельца на Блейме (*«на той стороне бездны NPC враждебной фракции с калашом видит тебя и открывает огонь»*). Дикие агрессивно реагируют на шум (`NoiseSource::Gunshot`, `Footstep` громче порога), работают как засадники и охотники:
  - Увидев врага на средней дистанции с заряженным стволом — открывают шквальный огонь, но если враг спрятался за углом/колонной и `lastSeenPos` в пределах `6..16 м` — **достают гранату из ПКМ-руки (`Д4`) и выкуривают его взрывом!**
  - В ближнем бою (без патронов) налетают толпой с заточками/трубами (`Д2г`).
  - При падении HP < 35% и численном перевесе врага не умирают тупо в лоб — резко откатываются в соседнюю зону (`SteerRank::Flee`), чтобы перегруппироваться или сбежать с награбленным.
- **Слагаемые `add_demand`:** `hunt += 600` (тяга к комнатам с чужой активностью/добычей — оживляет глагол `hunt` Р2 №17!), `profit += 550`, `patrol += 350`.

#### 9. `ScientistResearcher` — Научный сотрудник НИИ
- **Ощущение в игре:** Ходит по лабораториям и техническим отсекам, работает за терминалами и лабстолами (`kVerbCraft`/`kVerbWork`), собирает странные пробы. В бою не геройствует: держится на дистанции, активно использует пси-инструменты и детекторы, при появлении монстра зовёт охрану и отступает к ближайшему `LiquidatorGuard` или гермодвери.
- **Слагаемые `add_demand`:** `work += 750`, `craft += 600`, `shelter += 400`, `heal += 300`.

#### 10. `BureaucratClerk` — Клерк / Управдом / Секретарь
- **Ощущение в игре:** Опора советско-панковской сатиры Гигахруща. Сидит в конторе за столом (`kActSit`, `Д6`), ходит с бумажками, в диалогах выдаёт квесты-желания на документы/припасы (`Desires`). При виде любого преступления (`S19`) немедленно орёт (`NoiseSource::Alarm`) и несётся в сторону ближайшего поста ОГЛ, наводя ликвидаторов на нарушителя.
- **Слагаемые `add_demand`:** `work += 750` (якорь `anchors.work` — кабинет), `social += 350`, `shelter += 600`.

---

### 3.3. Назначение профессий при генерации и в слотах этажа (`Б14`)

Никакого хардкода в `population.cpp`! Профессия раздаётся **двумя чистыми, согласованными путями**:

1. **Фоновое распределение по фракции (таблица весов в `data/ai_module_weights.csv` или секция `loot_profiles.csv`):**
   При рождении записи в `NpcPool` (`population.cpp`) по `hash3(seed, npcId, kModSalt)` выбирается `AiModuleId` из разрешённых для её фракции:
   - `Citizens`: 50% `CitizenBase`, 14% `ZhekTechnician`, 12% `ScavengerBreaker`, 10% `BureaucratClerk`, 8% `TraderKeeper`, 6% `MedicSanitar`.
   - `Liquidators`: 72% `LiquidatorGuard`, 14% `ZhekTechnician`, 8% `MedicSanitar`, 6% `BureaucratClerk`.
   - `Cultists`: 85% `CultistSeam`, 15% `TraderKeeper`.
   - `Scientists`: 75% `ScientistResearcher`, 15% `MedicSanitar`, 10% `TraderKeeper`.
   - `Wild`: 70% `RaiderWild`, 30% `ScavengerBreaker`.
   - `Own`: при старте новой игры = `CitizenBase` (управляется игроком — `Decider::Human`); у завербованных спутников = `Companion`.
2. **Явный слот модуля этажа (`Б14`, `FloorSlot`):**
   Когда модуль этажа (Хрущи, Падик, Блейм, НИИ) расставляет население через `floor_slots()`, слот указывает фильтр `{zone, faction, aiModule, count}`. Например: «в комнату КПП — 2 × `LiquidatorGuard`», «в медблок — 1 × `MedicSanitar`», «в лавку — 1 × `TraderKeeper`». Сразу прописывается `RoomAnchors::work = zone` — и профессия оживает на своём месте с первого кадра этажа!

---
## 4. ИИ-МОДУЛЬ «СПУТНИК» (`ai_companion`) — СИСТЕМНЫЕ «СВОИ» ПО `CANON S19`

> **Слово владельца (2026-12-04, `CANON S19`):**
> *«Найм норм + компаньоны: будут NPC, которые могут стать компаньонами — через условия, диалоговую систему и т. д.; по сути просто меняют фракцию; НО ВАЖНО НЕ НАХАРДКОДИТЬ, А СИСТЕМНО.»*
> **Каноническая форма (`CANON S19`):** вступление в `Faction::Own` — исход узла диалога (`Б13`) → строка действия «сменить фракцию» с условием `conditions.csv` (`Б10`) → дверь смены фракции записи на ступени фракций (`L8`); следование за командиром — ИИ-модуль `AiModuleId::Companion` (`Б19`), который назначает тот же исход; обида — только слот «кто меня ударил» (`S27.17 п.4`), **фракция назад не откатывается!**

### 4.1. Полный сквозной цикл вербовки без единого костыля

Никакого `bool isCompanion`, никакого `Entity g_companion`, никаких «особых квестовых флагов» в `main.cpp`. Вся вербовка — это **три существующих элемента базиса (`Б10` + `Б13` + `Б19`) и одна дверь в `L8`**:

```
[Игрок жмёт E на NPC]
      │
      ▼
[dialogues.csv (З8 / Б13, ступень L8)]
  Узел: recruit_offer
  Условие показа ответа (conditions.csv, Б10):
    • !in_faction:other:own              (ещё не «Свой»)
    • rel_ge:self:other:25               (фракция дружелюбна, либо долг желания З7в!)
    • bag:self:ruble:500   ИЛИ  desire_done:other  (наём за стоимость / дружба после помощи)
    • own_squad_lt:3                     (мягкий потолок отряда — макс. 3 спутника, чтобы не забить кабину лифта 2×2!)
      │
      ▼  [Игрок выбирает: «Пойдём со мной, прикроешь спину»]
[Исход ответа: action:recruit_own (L8 → дверь faction_join_own)]
  1. Если наём платный — честная передача оплаты через inventory_move (Б12).
  2. faction_set(pool, npcId, Faction::Own)     ← ступень L8: меняет фракцию записи в NpcPool (НАВСЕГДА, без отката!)
  3. pool.set_ai_module(npcId, AiModuleId::Companion) ← назначает мозг спутника (едет в сейв!)
  4. Навешивает POD-компонент CompanionOrder{leader = playerHandle, stance = Follow, rules = WeaponsFree}
  5. Публикует факт в шину (при желании — реплика speech_lines.csv «Договорились, иду за тобой»).
```

#### Почему это 100% системно и выживает при вселении (`S7`) и перезагрузке (`S8`)

1. **Привязка по `NpcHandle`, а не по `Entity`:** `CompanionOrder::leader` хранит `NpcHandle` командира (`uint32_t` с поколением, `npc_pool.h:31`), а при переезде на новый этаж или загрузке `F9` проход воплощения находит сущность лидера по `NpcHandle` (или по активному `CameraTag`, если тело принадлежит `Faction::Own` — если игрок вселился в своего спутника, бывший командир и остальные «Свои» автоматически перестраиваются вокруг нового носителя камеры фракции `Own`!).
2. **Честная политика фракций:** поскольку спутник реально стал членом `Faction::Own`, вся игра начинает работать на него **бесплатно**:
   - Мобы (`kMobVsFaction[Own] = -100`) и Дикие (`rel(Wild, Own) = -50`) одинаково атакуют и игрока, и спутника;
   - Если игрок по глупости выстрелил в своего спутника — срабатывает ТОЛЬКО личный слот `CombatMemory::lastAttacker` (`S27.17 п.4`) с коротким предупреждением/порогом случайного попадания (см. §4.2), а **фракция `Own` назад не откатывается** (канон `CANON S19` 2026-12-04);
   - Спутник стреляет через ту же `ranged_step`, дерётся через `melee_step`, получает опыт `deed_xp_step` и сам тратит очки перков/атрибутов в `growth_step` (`З6в`) — твой напарник реально **прокачивается** вместе с тобой в забеге!

---

### 4.2. Пять главных болезней спутников в играх и их беспощадное лечение в C++23

Любой игрок, прошедший Skyrim, Fallout, Stalker или Half-Life 2, знает, почему 90% игровых спутников хочется пристрелить через 10 минут. Ниже — все 5 болезней и точные механизмы в GigaHrush 2, которые делают спутника **кайфовым боевым товарищем**, а не ходячей пробкой.

#### Болезнь №1: «Встал в дверном проёме и запер тебя с Тварью в комнате»
- **Почему случается:** простейший follow-ИИ идёт прямо в `leaderPos`, останавливается в радиусе 1.8 м прямо в узком дверном проёме (ширина 1–2 м) и намертво перекрывает выход игроку.
- **Системное лечение (`companion_yield_way`):**
  - Целевая позиция следования — НЕ точка под ногами лидера, а **точка за спиной-сбоку на `2.2 м`** (`-leaderFwd * 1.8f + leaderRight * sideSign * 1.1f`, где `sideSign = (npcId & 1) ? +1 : -1` — двое спутников сами встают клином слева и справа, не толкаясь!).
  - **Закон уступки прохода:** каждый тик, если расстояние до лидера `< 2.4 м` И вектор скорости лидера направлен на спутника (`dot(leaderVelDir, toCompanion) > 0.65f`) ИЛИ спутник стоит в клетке двери (`door_at`) / на оси взгляда лидера ближе `1.6 м`:
    - Спутник мгновенно заявляет `SteerRank::Errand` (или `Fight` при обстреле) `target_dir(perpAwayFromAxis, kWalkSpeedMps * 1.1f)` — **сам отступает на полтора шага вбок/назад**, освобождая проём!
  - Сторож края `steer_off_edge` гарантирует, что, уступая дорогу на Блейме, спутник не шагнёт в бездну.

#### Болезнь №2: «Дал спутнику дробовик — он разнёс мне затылок» (Friendly Fire)
- **Почему случается:** `ai_fight_step` сейчас жмёт курок, как только видит `Senses.foe`, не проверяя, кто стоит между стволом и врагом.
- **Системное лечение (`friendly_in_line_of_fire`, общее для ВСЕХ стрелков!):**
  - Перед спуском курка (`hand_trigger`) стрелок проверяет отрезок `eye → aimPoint` на пересечение с капсулами всех живых тел на слое, у которых `!is_hostile(self, other)` (в первую очередь `Faction::Own` и `CameraTag`):
    - Проекция `t = dot(toAlly, shotDir)`; если `0.0f < t < distToFoe` и перпендикулярное расстояние до луча `dPerp < allyHalfRadius + 0.35f` (для дробовика с `pellets > 1`: `+ distToAlly * spread * 0.6f`) → **Спуск ЗАПРЕЩЁН!**
  - Что делает спутник вместо выстрела в спину? Он НЕ стоит истуканом: он вычисляет знак смещения союзника относительно луча и делает **тактический боковой шаг в противоположную сторону** (`target_dir(clearSide, kWalkSpeedMps)`), чтобы вынести ствол из-за плеча игрока и открыть чистую линию огня!
  - Для гранат (`Д4`): спутник никогда не кидает гранату, если до лидера или любого члена `Own` ближе `blastRadius + 2.5 м` от точки приземления.

#### Болезнь №3: «Забыл спутника на 6-м этаже, когда поехал в лифте»
- **Как устроен лифт сейчас (`src/game/elevator.cpp`, `CANON S27.12`):**
  Сейчас `ride_elevator(reg, pool, registry, player, ...)` переносит только одну сущность `player`, меняя её `pool.cx/cy/cz` и `tr.layer = dstLayer`. А по `CANON S27.12` (*«всё едет; житель, приехавший в кабине, становится жителем этажа прибытия той же дверью, что миграция макросима»*), кабина лифта `2×2` клетки — агностичный физический столб!
- **Системное лечение (посадка + агностичный переезд кабины):**
  1. **Рефлекс посадки в кабину:** как только лидер заходит в зону с тегом лифта (`kRoomTagElevator` / клетки шахты `fast_hub_cell`), у спутника в режиме `Follow` снимается дистанция отставания `2.2 м` → он **бегом (`kRunSpeedMps`) заходит внутрь кабины** и прижимается к свободному углу кабины `2×2` (слоты углов по `index % 3`: `(-0.5, -0.5)`, `(+0.5, -0.5)`, `(-0.5, +0.5)` относительно центра кабины), чтобы не перекрывать пульт вызова!
  2. **Агностичный `ride_elevator_cabin`:** при отбытии лифта переносятся ВСЕ живые воплощённые сущности, стоящие в клетках этой кабины `2×2` (включая спутников и даже случайно зашедшего жителя или моба — `CANON S27.12`!):
     - Для каждого пассажира с `NpcRef`: зовётся единая дверь смены этажа `pool.set_floor(id, dstFloor)` (та же, что у миграции макросима!), обновляются `cx/cy/cz` с сохранением локального смещения внутри кабины, переносится `tr.layer = dstLayer`, обнуляются `Velocity` и `Impact`, и **тело НЕ развоплощается** при выгрузке старого этажа.
  3. **Страховка «не успел забежать»:** если спутник в режиме `Follow` был в радиусе 10 м от лифта, но замешкался за дверью при нажатии кнопки — он НЕ исчезает и НЕ телепортируется читерно на пол-карты: он честно остаётся на старом этаже (его запись жива в `pool` с `floor = fromFloor`, видна в журнале/статусе отряда), либо игрок просто ждёт 2 секунды, пока напарник заскочит в кабину перед отправкой (подсказка на пульте лифта: `СВОИ В КАБИНЕ: 1/2`).

#### Болезнь №4: «Спутник сдох от жажды с полной флягой в рюкзаке или воюет кулаками, когда я дал ему Калаш»
- **Системное лечение (100% на существующих дверях ядра!):**
  - **Автономный быт из сумки:** в `AiModuleId::Companion` базовый спрос нужд (`eat`, `drink`, `heal`) работает через стандартную `serve_begin` **из собственной сумки** (`carried_offer`) — как только в бою затишье (`mem.foe == null` и прошло `> 3 с` после выстрела), спутник сам пьёт воду, ест тушёнку и бинтуется (`Д6`), если предмет лежит у него в `Inventory`!
  - **Честный обмен снаряжением через бартер (`Б12`):** у спутника в диалоге есть кнопка «Снаряжение / Обмен» — это обычный `barter_commit`, но при `faction(other) == Faction::Own` **курс обмена = подарок без требования оплаты** (`freeTransfer = true` для членов `Own`!). Игрок кидает спутнику АК-74, 3 магазина `5.45`, бронежилет и 2 аптечки.
  - **Мгновенная реакция `ai_equip_step`:** при изменении сумки спутника (флаг `equipDirty` или ускоренный период `30 тиков = 0.24 с` для `Companion` вместо 250 тиков) `ai_equip_step` тут же берёт лучший заряженный ствол, надевает броню и кладёт гранату в ПКМ-руку — игрок **сразу видит в руках спутника выданный ему автомат** (`П2`)!
  - **Подбор патронов и аптечек:** если у спутника `< 1` магазина к его стволу и рядом (`< 6 м`) на полу или в открытом трупе лежат подходящие патроны (`def->ammo`), вне боя он подходит и подбирает их.

#### Болезнь №5: «Перегруженное тактическое колесо-монстр на пол-экрана»
- **Канон интерфейса (`AGENTS.md`, CRT-аппаратура):** никаких RPG-колец и микроменеджмента на 20 кнопок.
- **Ровно 4 коротких команды через диалог-узел `companion_orders` (`dialogues.csv`, `Б13`) + одна быстрая радиокоманда (при желании клавиша-переключатель «Свои: За мной / Стой»):**

| Режим (`CompanionStance`) | Поведение модуля `AiModuleId::Companion` | Когда нужен игроку |
|---|---|---|
| `Follow` («Держись рядом») | Идёт за лидером в радиусе `2.2..4.5 м` (через `steer_pursue` по зонам, если лидер ушёл в другую комнату), заходит в лифт, прикрывает огнём. | 90% времени исследования этажей. |
| `HoldZone` («Держи эту комнату») | Запоминает `anchors.work = currentRoom`. Патрулирует/охраняет эту комнату, стреляет по врагам на входе, ест/спит на месте, НЕ уходит за лидером. | «Прикрой дверь / останься в герме, я сбегаю за ключом». |
| `HoldFire` («Огонь только в ответ») | Подфлаг `rules = ReturnFireOnly`: не стреляет первым по нейтралам/спящим мобам (не срывает стелс и не провоцирует лишний шум), открывает огонь, только если атакован лидер или сам спутник (`lastHitTick`). | Разведка, обход Скульптуры или тёмного коридора. |
| `Dismiss` («Разойтись / Жди на этом этаже») | Переводит `aiModule` обратно в `CitizenBase` (или `LiquidatorGuard`), но оставляет в `Faction::Own` (или отпускает по выбору диалога) — союзник продолжает жить на этаже как обычный житель «Своих»! | Слишком много народу в отряде / хочешь оставить гарнизон «Своих» на базовом этаже. |

#### POD-компонент и хранение спутника (`src/game/ai_module.h`)

```cpp
enum class CompanionStance : std::uint8_t {
    Follow = 0,     // следовать за лидером (клином 2.2 м, садиться в лифт)
    HoldZone = 1,   // удерживать комнату holdRoom
    CoverRear = 2,  // держаться на 4.5 м позади, прикрывать тыл
};

enum CompanionRule : std::uint8_t {
    kCompRuleWeaponsFree  = 0u,
    kCompRuleReturnFire   = 1u << 0, // не стрелять первым, пока не атакованы
    kCompRuleNoGrenades   = 1u << 1, // запрет гранат в узких местах
    kCompRuleLootAmmo     = 1u << 2, // подбирать патроны к своему стволу
};

struct CompanionOrder {
    NpcHandle leader = kInvalidHandle; // чей спутник (переживает лифт и сейв!)
    RoomId holdRoom = kNoRoom;         // комната для HoldZone
    CompanionStance stance = CompanionStance::Follow;
    std::uint8_t rules = kCompRuleLootAmmo;
};
GIGA_ROW(giga::game::CompanionOrder);
GIGA_ROW_BYTES(giga::game::CompanionOrder, 8);
```

- Всего **8 байт** POD на тело спутника + секция в `run.sav` (по `NpcHandle` спутника → `CompanionOrder` — на 3 спутников это буквально `36 байт` в сейве!).

---
## 5. БЕСТИАРИЙ 68 МОБОВ БЕЗ ХАРДКОДА: 12 ИИ-МОДУЛЕЙ ХИЩНИКОВ + ТАБЛИЦА СПОСОБНОСТЕЙ `actions.csv` (`Д5`)

> **Слово владельца (2026-12-04, `master-plans-audit-2026-12-04.md` п.4 + `CANON S29.3 п.7`):**
> *«Мобы переходят на таблицу мобов, эффекты и ИИ-модули; реген в воде — легаси, не чинить!»*
> *«Способности — это и пси, и всякие действия: писать, сидеть, есть — все действия вообще, плюс у мобов... одна таблица `actions.csv`!»*

### 5.1. Диагноз старого бестиария: почему 46 `MobBehaviour` — тупик

Сейчас в `src/game/mob_table.h:44-57` объявлено **46 значений `MobBehaviour`** («по одному значению на каждый вид моба»). Из них:
- **19** размазаны по switch-веткам в `mob_behaviour.cpp`, `perceive.cpp`, `wander.cpp` и `combat.cpp`;
- **21** — вообще мёртвый текст (никто в C++ их не читает: `WeakWallBreach`, `LampPowered`, `DrainArmor`, `WaterPressureLine`, `RangedClause`, `SourceSwarm`, `SlimeScavenger`, `SlimeStrider`, `MeatGrowth`, `BlackWaterWake`, `RoomBoundAberration`, `LastSoundBeam`, `ScrapWake`, `BaitLine`, `SecondBeat`, `HostParasite`, `NetPossessor`, `FalsePatrol`, `DefensiveNeutral`, `WetLineShot`, `FogSwimmer`, `ParasiteLeader` — проза из ГХ1 без механики!);
- **5 видов** прошиты хардкодом `if (kind == MobKind::...)` прямо в `src/app/main.cpp` (`tools/content_ledger.txt`: `Lampovy`, `Lampoglaz`, `SporeCarpet`, `TonkayaTen`, `GlubinnayaTen`), причём вспышка Лампоглаза (`main.cpp:6262-6277`) и кислотная аура Ковра (`main.cpp:6280-6294`) бьют **ТОЛЬКО `player`** (грубейшее нарушение `S7`/`S29.4`!);
- **Выстрел моба (`mob_attack_step@combat.cpp:616-651`)** — вторая реализация стрельбы без линии огня (`sub_march` не зовётся — мобы стреляют сквозь стены!), без разброса, без шума в `NoiseField` и с жёстким приоритетом носителя камеры (`player` ищется первым на строках `482-490`, и если `playerClose`, моб игнорирует всех жителей рядом!).

**Решение `Б19` + `Д4` + `Д5`:**
1. Все **68 видов** `data/mobs.csv` чисто раскладываются на **12 ортогональных ИИ-модулей хищников** (тактика движения, выбора цели и позиционирования) × **строки способностей в `data/actions.csv`** (доставка: контакт, снаряд, аура, взгляд, карв-таран, пролив материи, спавн приплода) × **числа строки `mobs.csv` + `effects.csv`** (прежний `monster_traits.*` снесён `57f2eec9`; дальность зрения, слух, скорость, броня, приманки, силы лазанья `S30`, строка света `lights.csv`).
2. **Все 5 строк `tools/content_ledger.txt` вычёркиваются до нуля (`GIGA_CONTENT_WALL = 0`).**
3. **Вся ветка мобьего регена в воде (`main.cpp:6250-6259`) сносится без переноса.**

---

### 5.2. Полная декомпозиция ВСЕХ 68 видов `data/mobs.csv` на 12 ИИ-модулей

Ни один из 68 видов `data/mobs.csv` не пропущен. Проверено построчно (строки 2..69 `data/mobs.csv` на `HEAD 22bcd6cd`):

| # | ИИ-модуль (`AiModuleId`) | Виды `data/mobs.csv` (все 68 шт.) | Тактика движения и охоты (`run_tactic` / `add_demand`) | Способности `actions.csv` (`abilities`) + флаги/данные |
|---|---|---|---|---|
| **1** | `MobSwarmPack` *(Стайный фланкер и окружитель — 8 видов)* | `SBORKA`, `ZOMBIE`, `KRYSNOZHKA`, `DIKIY_MERTVYAK`, `POMOYNY_ROY`, `GREEN_DOG`, `SWARM`, `GNOME` | Работают пачкой (`pack_mode = crowd`). Кольцо окружения (`slot = (id*LCG ^ victim) & 7`, `r = 1.65 м`) или клещи-фланг (`±1.7 м` перпендикулярно, 1 из 4 режет за спину). При виде цели `GREEN_DOG` даёт **вой стаи** (`mob_pack_howl` — публикует шум-зов, переводя `CombatMemory` соседей своей пачки в тревогу!). Тяга к комнатам с едой/трупами (`BaitBit`). `DIKIY_MERTVYAK` при ранении снижает темп до `0.96×`, но толкает толпу (`knockback`). | `maul`, `mob_pack_howl` (для `GREEN_DOG`), `mob_shove` (для `DIKIY_MERTVYAK`), `mob_chip_wall` (для `GNOME`). Флаг `FoodBait` у едоков. |
| **2** | `MobBruiserWall` *(Стенной боец и элитный дуэлянт — 7 видов)* | `TVAR`, `SHOVNIK`, `PANELNIK`, `KOSTOREZ`, `SAFEGUARD`, `NIGHTMARE`, `ZHORNAYA_TVAR` | Держатся кромки стен (`AiFlag::WallBias` → `body_wall_adjacent` даёт баф урона/брони через стоячий контекстный эффект `wall_brace` в `effects.csv`!). `KOSTOREZ` и `SAFEGUARD` перед ударом делают **читаемый силовой замах** (`mob_heavy_cleave`, `windup_ms = 420 мс`, телеграф позой + шаг вперёд). `ZHORNAYA_TVAR` перебивает преследование при запахе еды/мяса на полу (`BaitBit::Meat`), но при рывке промахивается вперёд по инерции! | `maul`, `mob_heavy_cleave` (`KOSTOREZ`/`SAFEGUARD`/`NIGHTMARE`), `mob_wall_reach` (`PANELNIK` — увеличенный охват у стены 3.5 м), `mob_scent_lunge` (`ZHORNAYA_TVAR`). |
| **3** | `MobBreacherJuggernaut` *(Стенолом и тяжёлый таран — 4 вида)* | `BETONOED`, `BETONNIK`, `POLZUN`, `ZAKALENNAYA_ARMATURA` | Не обходят закрытую дверь или хлипкую перегородку! Если `steer_to_zone` упёрся в закрытую дверь или стену с твёрдостью `< breachPower`, а за ней в 6 м цель/шум — запускают способность **`mob_wall_breach`** (`actions.csv` → `CarveProposal` + `carve_roll`, ломает гипсокартон/дерево/кирпич и двери с грохотом в `NoiseField`!). `BETONNIK` и `ZAKALENNAYA_ARMATURA` давят прямой коридор как танки (высокий резист кинетики `72%` в колонках `mobs.csv`; старый `monster_traits.csv` снесён `57f2eec9`). | `maul`, `mob_wall_breach` (`BETONOED`, `BETONNIK`), `mob_slam_stagger` (`POLZUN`, `ZAKALENNAYA_ARMATURA`). Флаг `kAiModBreaksWalls`. |
| **4** | `MobStalkerShadow` *(Засадник темноты, эха и спины — 6 видов)* | `SHADOW`, `BEZEKHIY`, `TONKAYA_TEN`, `GLUBINNAYA_TEN`, `LISHENNYY`, `LAMPOVY` | Тяга к комнатам с **низким светом** (член СРЕДА в `room_supply`, кроме `LAMPOVY` и `LISHENNYY`, которые, наоборот, охотятся НА свет фонаря/лампы!). `TONKAYA_TEN` и `GLUBINNAYA_TEN` несут флаг `AiFlag::CloakStill` (полупрозрачны, пока скорость `< 0.5 м/с` — **убирает хардкод `main.cpp:6296`!**). `TONKAYA_TEN` кайтит назад в тёмную комнату, заманивая жертву под `GLUBINNAYA_TEN`. `BEZEKHIY` глухой (`hearMult = 0`), подбирается в дверных проёмах и бьёт в спину с бонусом `×1.55` (`facing_damage_mult`). `LAMPOVY` несёт колонку `light = mob_lampovy` (`lights.csv` — **убирает `main.cpp:647`!**). | `maul`, `mob_backstab` (`BEZEKHIY`), `mob_light_drain` (`LAMPOVY`/`LISHENNYY` — временный дебаф разброса/ослепления). Флаг `AiFlag::CloakStill`. |
| **5** | `MobWeepingSculpture` *(Квантовый замиратель на взгляде — 1 культовый вид)* | `SCULPTURE` | **Эталонный ужас Гигахруща.** Флаги `AiFlag::GazeLocksMove \| AiFlag::GazeLocksAct` (уже живы в `gaze_lock_step@mob_behaviour.cpp:101-144` — нужно только добавить `sub_march` проверку заслонения, иначе игрок «держит» Скульптуру взглядом сквозь бетонную стену!). Пока на Скульптуру смотрит ХОТЯ БЫ ОДИН живой человек (игрок, спутник или житель с чистой линией взгляда) — она каменная статуя. Стоит отвернуться, моргнуть при вспышке или зайти за угол — **скорость 17 м/с**, глухой скрежет бетона (`NoiseSource::HeavyStep`), смертельный контакт `1000 dmg`! | `maul` (мгновенный смертельный захват при контакте), `AiFlag::GazeLocksMove \| GazeLocksAct` + обязательный `sight_blocked` в `gaze_lock_step`! |
| **6** | `MobAmbushMimic` *(Мимик, мебель, ложный лифт и самозванец — 7 видов)* | `PSEUDOLIFT`, `SPORE_CARPET`, `REBAR`, `RZHAVNIK`, `NELYUD`, `BLACK_LIQUIDATOR`, `OBZHIVALSHCHIK` | До раскрытия ведут себя **спящими / маскирующимися**: `SPORE_CARPET`, `REBAR`, `RZHAVNIK` имеют малый радиус пробуждения (`2.15..6.0 м`) и не двигаются, пока жертва не наступит рядом или не начнёт лутать ящик в их комнате! `PSEUDOLIFT` ждёт у шахты лифта и захлопывает ловушку при входе в его клетку. `NELYUD` и `BLACK_LIQUIDATOR` патрулируют походкой обычного жителя (`kWalkSpeedMps`, выглядят как свои на дистанции > 6 м), а на близкой дистанции или при выстреле сбрасывают маскировку и идут в яростный ближний бой! `OBZHIVALSHCHIK` привязан к `anchors.home` (одна квартира) и агрессивно защищает её на любой шум за стеной. | `maul`, `mob_spore_aura` (`SPORE_CARPET`, доставка `aura`, радиус `2.15 м`, `Fire 4 + spore_haze` по ВСЕМ телам — **убирает `main.cpp:6280`!**), `mob_mimic_snap` (`PSEUDOLIFT`, `REBAR`, `RZHAVNIK`). |
| **7** | `MobSpitterControl` *(Дальнобойный стрелок и контролёр — 6 видов)* | `PAUPSINA`, `EYE`, `ROBOT`, `TRUBNYY_AVTOMAT`, `PARAGRAPH`, `LAMPOGLAZ` | **Все 6 переходят на ЕДИНУЮ дверь стрельбы (`ranged_step`/`ability_step` с честной линией огня `sub_march` и телеграфом `windup_ms`)!** Никакой стрельбы сквозь стены! Держат дистанцию `[minRange, shotRange]`: если жертва ближе `minRange`, отходят вбок-назад (`WebSpitter` стрейф `kWebStandoff = 7.25 м`, `±3.5 м`). `PAUPSINA` стреляет паутиной (`hit_effects = web_root|web`, замедляет и жителей, и игрока). `LAMPOGLAZ` несёт `light = mob_lampoglaz` (`lights.csv` — **убирает `main.cpp:649`!**) и способность `mob_flash_nova` (`aura`, 14 м, накладывает `flash` на ВСЕ смотрящие тела с чистым `sub_march` — **убирает `main.cpp:6262`!**). `ROBOT` и `TRUBNYY_AVTOMAT` дают короткую очередь + паузу охлаждения. | `shot` (общая дверь с `sub_march` + шум), `mob_web_shot` (`PAUPSINA`), `mob_flash_nova` (`LAMPOGLAZ`), `mob_psi_clause` (`PARAGRAPH`). |
| **8** | `MobTurretRooted` *(Стационарная турель, растение и слепой луч — 5 видов)* | `IDOL`, `KANTSELYARSKIY_IDOL`, `BORSHCHEVIK`, `BLOOD_PLANT`, `SLEPOGLAZ` | `AiFlag::Immobile` (`speed = 0`, не заявляют ход, только поворот `Look`/`Aim`). `IDOL` и `KANTSELYARSKIY_IDOL` бьют пси-разрядами на открытой линии (прячься за шкаф/колонну!). `SLEPOGLAZ` слепой (`fovCos > 1.0`, `hearMult = 2.0`) — стреляет **точно по координате последнего громкого шума** в `NoiseField` (можно отвлечь броском болта/бутылки или пройти крадучись!). `BORSHCHEVIK` и `BLOOD_PLANT` накладывают жгучую/кровавую ауру вблизи (`aura`) и уязвимы к огню (`mobs.csv`/`effects.csv`: `FIRE`, пол урона `44%/38%` от maxHp; прежний `monster_traits.csv` снесён `57f2eec9`). | `shot` (`IDOL`, `KANTSELYARSKIY_IDOL`), `mob_sound_beam` (`SLEPOGLAZ`), `mob_burn_aura` (`BORSHCHEVIK`), `mob_blood_spores` (`BLOOD_PLANT`). |
| **9** | `MobBlobOozeWater` *(Слизь, вода, пролив материи и нейтральный падальщик — 6 видов)* | `SLIMEVIK`, `SLIME_WOMAN`, `LOTOCHNIK`, `VODYANOY_KOSHMAR`, `CHERNOSLIZ`, `GNILUSHKA` | Тянутся к **мокрым клеткам и лужам** (через колонку среды `mobs.csv`/`effects.csv`; старый `monster_traits.csv` снесён `57f2eec9`). При движении/ударе `SLIME_WOMAN` и `CHERNOSLIZ` способны **разливать материю в мир** (`mob_ooze_trail` / `pour_matter` 1–2 атома слизи/кислоты, интеграция с автоматом `S16`!). `SLIME_WOMAN` вешает `hit_effects = zhelemish_skin_slow` (возвращаем с источником по `master-plans-audit`!). `SLIMEVIK` и `GNILUSHKA` — **оборонительно-нейтральные** (`kAiModDefensiveNeutral`): первыми не нападают, пока их не ударят (`mem.lastAttacker != null`) или не залезут вплотную на `1.2 м`! `LOTOCHNIK` уже очищен от хардкода в `main.cpp` (`57f2eec9`) — его водная регенерация ложится в эффект контакта воды `S29 Ш4`. | `maul`, `shot` (`CHERNOSLIZ`), `mob_ooze_pour` (`SLIME_WOMAN`, `CHERNOSLIZ`), `mob_psi_drown` (`VODYANOY_KOSHMAR`). |
| **10** | `MobSprinterBurst` *(Рывковый спринтер, туманник и фазер — 5 видов)* | `TRESKOTNIK`, `SPIRIT`, `LOZHNYY_DUKH`, `TUMANNIK`, `FOG_SHARK` | Цикличная динамика «затаился → взрывной рывок → откат». `TRESKOTNIK` сохраняет свой чёткий 3-фазный цикл `Windup (0.35 с, 0×) → Sprint (0.62 с, 3.25×, урон 1.45×) → Stagger (1.35 с, 0×)` — идеально читается на слух и глаз! `FOG_SHARK` и `TUMANNIK` ускоряются в клетках газа/тумана (`medium` агрегат, но `FOG_SHARK` мгновенно гибнет от огня — `FIRE 100%` строкой данных `mobs.csv`/`effects.csv`). `SPIRIT` и `LOZHNYY_DUKH` (`AiFlag::Flying`) фланкуют через двери и щели; `LOZHNYY_DUKH` намеренно заходит с обратной стороны закрытой двери (`steer_to_zone` соседней комнаты). | `maul`, `mob_fracture_burst` (`TRESKOTNIK`), `mob_fog_dash` (`TUMANNIK`, `FOG_SHARK`), `mob_phase_blink` (`SPIRIT`, короткий шаг-рывок с окном `Acting`). |
| **11** | `MobHiveSpawner` *(Матка-спавнер и паразит-командир — 5 видов)* | `MATKA`, `KHOROVAYA_MATKA`, `MUKHOZHUK_HOST`, `HEAD_SLUG`, `SOBRANNYY` | Медленные якорные угрозы, которые держат комнату и плодят давление. `MATKA` и `KHOROVAYA_MATKA` в бою запускают способность **`mob_spawn_brood`** (`actions.csv`, `dur_ms = 5500`, телеграфный стон/хор в `NoiseField` → спавнит 2 `SBORKA` при жёстком капе `<= 6` живых потомков на матку и контроле `kMobBudgetCap = 4096` — закрывает Р3 №21!). `MUKHOZHUK_HOST` в бою издаёт командный импульс, накладывая на ближайших мобов временный эффект скорости (`+20%` на 4 с). `HEAD_SLUG` и `SOBRANNYY` стремятся к одиночным жертвам; `SOBRANNYY` при низком HP орёт, сзывая ближайшую толпу `ZOMBIE`. | `maul`, `mob_spawn_brood` (`MATKA`, `KHOROVAYA_MATKA`), `mob_rally_aura` (`MUKHOZHUK_HOST`), `mob_parasite_latch` (`HEAD_SLUG`). |
| **12** | `MobBossHerald` *(Босс-командир, бюрократ-псионик и глубинный червь — 8 видов)* | `JIRNYAK`, `HERALD`, `CREATOR`, `CHERVIE_AVATAR`, `PROTOKOLNIK`, `PECHATEED`, `KONTORSHCHIK`, `OLGOY` | Многофазные элитные хищники и боссы с комбинированной тактикой «дальний обстрел + зональное давление + сближение». `JIRNYAK`, `HERALD`, `CREATOR` чередуют секторный веерный залп (`mob_fan_volley`, 3 снаряда с телеграфом `windup_ms = 900..1250 мс`) и тяжёлую ударную волну при попытке игрока подойти вплотную (`mob_shockwave`). `CHERVIE_AVATAR` усиливается рядом с работающим терминалом/щитком (`anchors.work`). `PECHATEED`, `KONTORSHCHIK`, `PROTOKOLNIK` агрессивно чуют носителей бумаг/документов (`BaitBit::Document`, увеличенный радиус детекции `24..28 м`!). `OLGOY` — тяжёлый червь коллекторов (`terrain = WET`, `reach = 2.96 м`, разрывает на трубах и в воде с `wetDmg = 1.44×`). | `maul`, `shot`, `mob_fan_volley` (`JIRNYAK`, `HERALD`, `CREATOR`), `mob_shockwave` (`CREATOR`, `HERALD`), `mob_psi_drain` (`PROTOKOLNIK`, `CHERVIE_AVATAR`), `mob_worm_bite` (`OLGOY`). |

**Контроль полноты (сверено арифметикой):** `8 + 7 + 4 + 6 + 1 + 7 + 6 + 5 + 6 + 5 + 5 + 8 = 68` видов. **100% `data/mobs.csv` покрыто без единого исключения и без единого `if (kind == MobKind::...)` в коде!**

---

### 5.3. Расширение `data/actions.csv` (`Д4–Д6`) и `data/mobs.csv`: точные CSV-схемы

#### Новые колонки `data/actions.csv` (переход к единой таблице способностей `CANON S29.3 п.7`)

Сейчас `data/actions.csv` имеет 7 колонок (`id,name,slot,verb,dur_ms,break_mask,note`) и 10 строк. Для полного закрытия `Д4–Д6` добавляем **ровно 6 ортогональных колонок** (все ссылки — по имени строки, проверяются `tools/gen_action_table.py`):

| Колонка | Формат / словарь | Смысл |
|---|---|---|
| `delivery` | `none \| contact \| projectile \| self \| aura \| gaze \| carve \| pour \| spawn` | **Форма доставки эффекта (`Д4`).** Убирает выбор эффекта веткой функции! |
| `deed_verb` | имя строки `verbs.csv` или пусто | Какое деяние S19 публикует строка (`strike`, `heal`, `work`, `craft`, `toilet` — по `core-closure.md §Б7`). |
| `cost` | `none \| round \| carrier \| fill \| psi:N \| item:verb` | Чем платит дверь (`Д1б` + `Д6` пси; для `round`/`fill` — после переезда `magCount` в единое число заряда экземпляра!). |
| `range_m` | float (`0` = от носителя) | Радиус ауры, дистанция контакта/взгляда или макс. дальность способности. |
| `effects` | `eff1\|eff2\|eff3` (имена `effects.csv`) | До 3 эффектов, применяемых `effect_apply` при контакте/попадании. |
| `pose` | имя позы (`body_pose.cpp`) | Процедурная поза тела на время окна (`S28.3`/`Д6`: `aim`, `swing`, `heal`, `sit`, `work`, `howl`, `channel`). |

#### Ключевые новые строки `data/actions.csv` (`Д5` мобы + `Д6` быт/лечение/пси)

```csv
id,name,slot,verb,dur_ms,break_mask,delivery,deed_verb,cost,range_m,effects,pose,note
heal_self,перевязка,body,heal,3500,leave|hurt|lock,self,heal,carrier,0,med_heal_small,heal,Ш2/Д6: единая дверь лечения для игрока и жителя
heal_other,помощь раненому,body,heal,3500,leave|hurt|lock,contact,heal,carrier,1.8,med_heal_small,heal,Д6: санитар лечит союзника на глазах (S19 +10)
sit_rest,сидеть,body,sleep,15000,leave|hurt|lock,self,,none,0,,sit,Д6: навес мебели с позой (якорь S20.3)
work_station,работа на точке,body,work,12000,leave|hurt|lock,self,work,none,0,,work,Д6: техник у щитка / учёный у терминала / клерк за столом
loot_body,обыск,body,,1200,leave|hurt|lock,contact,rob,none,1.8,,,артельщик/спутник берёт вещи с трупа
psi_pulse,пси-импульс,hand,,900,hand|lock,projectile,strike,psi:15,24,spore_haze,channel,Д6: пси-предметы впервые читают пси и бьют не кулаком!
mob_pack_howl,вой стаи,body,,950,lock,aura,,none,18,,howl,Д5: Зелёная собака будит пачку через NoiseField
mob_wall_breach,пролом стены,body,,1600,lock,carve,strike,none,2.2,,swing,Д5: Бетоноед/Бетонник карвит слабую стену/дверь
mob_flash_nova,вспышка,body,,1100,lock,aura,strike,none,14,flash,channel,Д5: Лампоглаз слепит ВСЕ смотрящие тела с чистым sub_march
mob_spore_aura,споровая волна,body,,800,lock,aura,strike,none,2.15,spore_haze,idle,Д5: Ковёр бьёт и травит ВСЕ тела в клетке (снос main.cpp:6280)
mob_ooze_pour,пролив слизи,body,,700,lock,pour,,none,1.5,,idle,Д5: Жижевая/Чернослиз льют 1-2 атома материи в автомат S16
mob_spawn_brood,выводок,body,,5500,lock,spawn,,none,2.5,,howl,Д5: Матка спавнит до 2 Сборок с капом 6 и контролем 4096
mob_fan_volley,веерный залп,body,,2200,target|lock,projectile,strike,none,32,,aim,Д5: Жирняк/Вестник/Творец — 3 снаряда веером
mob_shockwave,ударная волна,body,,1400,lock,aura,strike,none,4.5,web_root,swing,Д5: ближний отброс боссов при входе игрока вплотную
```

#### Новые колонки `data/mobs.csv` (чистый перенос данных, 0 хардкода в `main.cpp`)

| Колонка `mobs.csv` | Поле в `MobDef` | Назначение |
|---|---|---|
| `ai_module` | `std::uint8_t aiModule` (вместо `behaviour`) | Имя одного из 12 модулей `MobSwarmPack .. MobBossHerald`. |
| `abilities` | плотный индекс `kMobAbilityAt[]` + `kMobAbilityList[]` (как `mob_hit_effects`!) | Список имён способностей из `actions.csv` через `\|`. |
| `light` | `LightId` (`lights.csv` или пусто) | Сносит `main.cpp:647` (`Lampovy`) и `main.cpp:649` (`Lampoglaz`)! |
| `sight_m` | `std::uint8_t sightM` (0 = дефолт класса 20 м) | Сносит 14 хардкод-веток `behaviour_aggro_radius@mob_behaviour.cpp:76-94`! |
| `legs_e3`, `grip_e3` | `std::uint16_t` (доли веса для `Climb`, `S30` п.8) | Даёт мобам честное `Climb`! Паупсина/Тварь лазают по стенам (`grip = 0.85`), Сборка прыгает по ступенькам (`legs = 0.90`), а Бетонник/Ползун (`grip = 0.0`) не лезут на стены вовсе — всё по одному закону гравитации `S30`, **конец мгновенной ступеньки на атом (Р6 №37)**! |

---

### 5.4. Снятие `S30` долгов и бага слуха `NoiseField` для живой экологии мобов

1. **`Climb` для мобов (`code-revision.md` Р6 №37):** при спавне моба в `spawn_mob_at@src/game/mob_spawn.cpp` на сущность кладётся стандартный компонент `Climb`, чьи `legs` и `grip` считаются от `def.massG * kStdGravityMps2 * (def.legsE3 / 1000.f)` — ровно той же формулой, что у жителей в `body_forces@embody.h`. Вся физика движения в `sim/physics.cpp` сразу начинает вести мобов по одному закону «падение наоборот».
2. **Честная цена обрыва и вертикали в `ZoneNav` (`S30` п.6, Р6 №38):** рёбра графа зон хранят тип перехода (`Flat`, `StepUp`, `ClimbWall`, `DropSafe`, `DropLethal`); вес ребра = время перехода (`1.0`, `1/legs`, `1/grip`, `dropTime + fallDamagePenalty`). Моб с `grip = 0` автоматически обходит стену через проём, а Паупсина с `grip = 0.9` спускается с потолка и лезет через перегородку прямо за игроком!
3. **Починка бага `NoiseField` (`NpcId` vs `entt`, Р3 №20):** в `encumbrance.cpp:~182` заменить публикацию `nr->id` на `static_cast<std::uint32_t>(entt::to_integral(e))` — чтобы совпадало с `combat.cpp:1774` и фильтром `perceive.cpp:252`. Сразу можно безопасно включить публикацию `NoiseSource::Melee` (`master-plans-audit` №3) и громкого бега, и Слепоглаз / Дикие / Ликвидаторы начнут честно охотиться на звук драки и шагов, никогда не агрясь на собственный топот!
4. **Проверка заслонения в `gaze_lock_step` (`mob_behaviour.cpp:129`):** добавить вызов `!sight_blocked(grid, eye_of(p), eye_of(m))` после проверки конуса `gaze_holds`. Теперь закрытая дверь или стена честно **снимают замок взгляда со Скульптуры** — и за закрытой дверью ты слышишь, как она начинает скрестись и ломиться к проёму!

---
## 6. ЗАВЕРШЕНИЕ БОЕВОЙ ЛИНИИ `Д2г–Д6`: ТАКТИКА, БЛИЖНИЙ БОЙ, ГРАНАТЫ, БЫТ И УКРЫТИЯ

Вся боевая линия Линии Б (`effects.md` Д2г–Д6 + `shooter.md` Ш3–Ш6) складывается в **шесть чистых, последовательных инкрементов**, каждый из которых проверяется живым прогоном с прибором `[boi]` и `[smert]`.

### 6.1. Шаг `Д2г`: Единая дверь ближнего боя `melee_step` + снос `faction_feud_step`

**Проблема сегодня:** `player_melee_step@src/game/combat.cpp:1881-2022` ищет `CameraTag`, бьёт только `MobRef` и использует `camera_forward`; рядом `faction_feud_step@src/game/faction_relations.cpp:127-244` дерётся между жителями через хеш-лицензию `1/64`, слепой шар `8 м` сквозь стены, сырой `apply_damage` мимо `act_start` и костыль пола `50% HP`.

**Точная форма лечения:**
1. **Заявка ближнего удара `MeleeTrigger` (POD 8 Б, аналогично `HandTrigger`):**
   ```cpp
   struct MeleeTrigger {
       std::uint32_t tick = 0;
       Entity preferredTarget = entt::null; // entt::null = ближайший в конусе Look (для человека)
   };
   GIGA_ROW(giga::game::MeleeTrigger);
   GIGA_ROW_BYTES(giga::game::MeleeTrigger, 8);
   ```
   Игрок (ввод ЛКМ с ближним оружием/кулаками) и ИИ (ветка ближнего боя в `ai_fight_step`/`ai_tactic_step`) пишут **одно и то же**: `melee_trigger(reg, e, tick, target)`.
2. **Единая дверь `melee_step` (бывшая `player_melee_step`, убирается `CameraTag`):**
   - Обходит все живые тела с активным `MeleeTrigger` этого тика (кроме `Dead`/`Corpse` и запертых `ActLock`!).
   - Берет взгляд из `Look::dir` (а не `camera_forward` — и игрок, и NPC смотрят одним компонентом!) и глаз из `body_eye` (изотропно по `GravityFrame`).
   - Ищет ближайшую живую цель (`MobRef` ИЛИ `NpcRef`, кроме себя!) в дистанции `reach = wp->reachMm * 0.001f + kMeleeReachSlack`, внутри конуса `kMeleeFacingDot = 0.35f` и с чистым `sub_march(eye, targetEye)` (никаких ударов сквозь стены!).
   - Если цели нет, а впереди стена (и тело — носитель камеры или `kAiModBreaksWalls`) — карвит стену (`CarveProposalQueue`), как и раньше.
   - Наносит урон `apply_damage`, открывает окно `act_start(act, kActSwing, ActCarrier{.lenMs = swingCd}, tick)`, списывает износ `wear_equipped`, публикует шум `NoiseSource::Melee` (`r = 8 м`, тяжесть `2`, ключ `entt::to_integral(e)` — после починки бага Р3 №20!).
3. **Защита от ловушки ревью `Д2в` (`bc348a20`):**
   - Ветка ближнего боя живёт прямо внутри **`ai_fight_step` / `ai_tactic_step`** (который в `main.cpp:6018` стоит **СТРОГО ДО `serve_step`!**) и заявляет `SteerRank::Fight` **КАЖДЫЙ ТИК**, пока враг виден:
     - Если нет заряженного ствола (`sockets == 0`) и тело решает драться (вооружено клинком или загнано в угол):
       - Дистанция `<= reach`: заявляет `SteerRank::Fight` (`target_hold()`) + `melee_trigger(reg, e, tick, foe)`;
       - Дистанция `> reach`: заявляет `SteerRank::Fight` через `steer_pursue(..., kRunSpeedMps, SteerRank::Fight, walk)`!
   - Поскольку заявка идёт **каждый тик до `serve_step`**, `serve_step` рвёт трапезу/сон ровно один раз и больше не перезапускает окно (предметы из сумки не сгорают!).
4. **Снос легаси в том же коммите:**
   - Вырезаются целиком `faction_feud_step`, `nearest_faction_foe`, `npc_seeks_fight`, `kFeudRadius`, `kFeudShare`, `kFeudMinHpPct`, `isFatalFeud`.
   - Вычёркиваются из `tools/ladder_ledger.txt`: `up src/game/sight_probe.h faction_relations`, `cycle faction_relations`!

---

### 6.2. Шаг `Д2д`: Срез вражды снизу (`faction = 14 → 0` на Лестнице `S33`)

**Проблема сегодня:** `src/game/perceive.cpp` (`L7`) включает `faction_relations.h` (`L8`) ради вызова `bodies_hostile(rel, pool, selfId, otherId)`. Это даёт `up = 1` и `faction = 6` в `tools/ladder_ledger.txt`.

**Каноническая форма (`CANON S33 п.5` — «число, записанное верхней ступенью в носитель нижней»):**
1. В нейтральном заголовке `src/game/faction.h` (`T`) объявляется POD-структура:
   ```cpp
   // 6-битная маска враждебных фракций для каждой из 6 фракций (6 байт POD)
   struct FactionHostileCache {
       std::uint8_t hostileBits[kFactionCount] = {};
       bool hostile(std::uint8_t a, std::uint8_t b) const noexcept {
           return a < kFactionCount && b < kFactionCount &&
                  ((hostileBits[a] >> b) & 1u) != 0u;
       }
   };
   GIGA_ROW(giga::game::FactionHostileCache);
   ```
2. Ступень `L8` (`faction_relations_sync_cache(rel, cache)`) пересчитывает эти 6 байт при старте и после любого `add_mutual` (цена — 36 сравнений раз в событие!).
3. В `perceive_step` (`L7`) вместо `const FactionRelations& rel` передаётся `const FactionHostileCache& hostiles` (`T`, без включения `L8`!). Проверка «враг ли» для пары `(self, other)`:
   - Фракционная вражда: `hostiles.hostile(selfFaction, otherFaction)`;
   - **ПЛЮС личная обида `S27.17 п.4`:** `selfMem.lastAttacker == other` (если `other` ударил меня на этом этаже — он мой враг, даже если его фракция в матрице ещё нейтральна; для спутника `Own` срабатывает только после 2-го преднамеренного попадания, и фракцию не откатывает!).
4. Из `tools/ladder_ledger.txt` вычёркиваются: `up src/game/perceive.cpp faction_relations`, `faction src/game/perceive.cpp 4`, `faction src/game/perceive.h 2`!

---

### 6.3. Четыре критических фикса огня (без которых перестрелки ломаются)

Перед расширением тактики закрываются 4 точечных бага, найденных ревью `Д2в` и разведкой кода:

1. **Дульный вынос сквозь стены (`combat.h:190` `kMuzzleForward = 1.7f`):**
   В `muzzle_point@combat.cpp:59-77` перед рождением пули делается короткий `sub_march(grid, eye, desiredMuzzle, hit)`: если на отрезке `eye → muzzle` есть стена/дверь — пуля рождается в точке контакта (или сразу наносит карв этой стене), а **НЕ пролетает сквозь бетонную перегородку!**
2. **Единый глаз в `ranged_step` (`combat.cpp:1722-1730`):**
   Заменить `body_eye_height` + ручной `gf.axis` на единый `body_eye(tr.pos, box->half, gf)` (`embody.h`), как в `perceive.cpp` и `look.h` — иначе при боковой гравитации точка взгляда и точка вылета пули расходятся.
3. **Проверка `ActLock` в `ranged_step` (`combat.cpp:1649`) и `melee_step`:**
   `if (locked_now<ActLock>(reg, shooter, tick)) continue;` — оглушённый или запертый взглядом больше не стреляет.
4. **Анти-каскад вражды от дробовика (риск ревью `Д2в`):**
   Сейчас каждая из 8 дробин дробовика, задевшая нейтрального прохожего, публикует отдельное деяние `Strike` (`-2` отношения → 1 залп = `-16`!).
   **Лечение двойное:**
   - **Причина:** `friendly_in_line_of_fire` в `ai_tactic_step` не даёт стрелку спускать курок сквозь союзников и нейтралов;
   - **Следствие:** в `projectile_step` (или `apply_damage`) ставить короткое окно дедупликации `Strike` по паре `(source, target)` внутри одного тика/выстрела (1 залп дробовика = **1** деяние `Strike`, а не 8!).

---

### 6.4. Ощущение «живого ума» в перестрелке (`Ш4` + `Д4`): обнаружение, прицел, память, гранаты, укрытия

Именно эти пять дешёвых (O(1) на тело!) механизмов превращают перестрелку в **напряжённую дуэль уровня S.T.A.L.K.E.R. / F.E.A.R.**:

1. **Накопитель обнаружения `CombatMemory::detectE3` (0..1000, X-Ray):**
   - Когда враг попал в конус зрения с чистым `sub_march` в `perceive_step`, `detectE3` растёт за период `kPerceivePeriod` (64 мс):
     ```
     gain = 220 * clamp(lightAtTarget, 0.25, 1.5) * (1.0 + targetSpeed / kWalkSpeedMps * 0.6)
                * clamp(1.4 - dist / sightM, 0.35, 1.4)
     ```
   - На дистанции 4 м при ярком свете бегущего врага замечают за **~0.18 с** (мгновенный рефлекс!); в полумраке на 20 м крадущегося — за **~0.9–1.4 с**!
   - Если враг выстрелил рядом (`NoiseSource::Gunshot`) или ударил (`lastHitTick`) — `detectE3` мгновенно прыгает до `1000`.
   - Порог открытия огня — `detectE3 >= 1000`; при `400..999` тело уже разворачивает `Look` в сторону подозрительного силуэта (предупредительная реплика «Эй, кто там?!» — и игрок физически видит, что его **сейчас заметят**!).
   - Вне конуса `detectE3` убывает на `150/с`.

2. **Инерция прицела `Look` (Q3 `VIEW_MAXCHANGE` + UT `AdjustAim`):**
   - В `look_step@src/game/look.h:81-93` вместо мгновенного `look->dir = desiredDir` поворачиваем `look->dir` к `desiredDir` с ограниченной угловой скоростью `kAimTurnRadPerSec = 4.5f * (0.75f + 0.05f * agi)` (≈ 260°/с у обывателя, ≈ 360°/с у ветерана ОГЛ).
   - Спуск курка `hand_trigger` разрешён, только когда `dot(look->dir, dirToAim) >= 0.965f` (угол ≤ 15°).
   - **Эффект для игрока:** если ты резко выскочил из-за угла вбок — ствол врага физически не успевает довернуться за 1 кадр, первые пули бьют в бетонную стену рядом с твоим плечом, высекая искры и пыль (`carve`), давая тебе честные 0.35 секунды на реакцию — **без подкрученных «нарочных промахов»!**

3. **Память `LastSeenPos` + подавление + фланг:**
   - Враг скрылся за колонной (`sen->foe == null`), но `tick - mem.lastSeenTick < 500` (4 секунды):
     - Первые `1.5 с` стрелок (`LiquidatorGuard`, `RaiderWild`, `Companion`) держит `Aim = mem.lastSeenPos` и при запасе магазина `> 40%` делает 1–2 сдерживающих выстрела по углу укрытия (если `sub_march` к точке на 0.4 м перед углом чист);
     - Следующие `2.5 с` идёт к зоне `lastSeenPos` через `steer_pursue` (или кидает гранату, если есть в ПКМ!).
   - Если прошло `> 4 с` без контакта — боевая память гаснет, тело возвращается к патрулю/делам.

4. **Гранаты ПКМ-рукой у NPC (`throw_step`, `Д4`):**
   - Обобщаем `player_throw_step@combat.cpp:1806-1879` → `throw_step` для **любого тела** по `hand_triggered(reg, e, tick, 1)` (если в ПКМ-руке `ranged_is_explosive`, а `ai_equip_step@ai.cpp:812-832` УЖЕ кладёт лучшую гранату в ПКМ-руку каждого жителя!).
   - Условия броска в `ai_tactic_step` (`RaiderWild`, `LiquidatorGuard`, `Companion` без флага `NoGrenades`):
     1) Враг скрылся за укрытием (`lastSeenPos` свежий `< 2 с`) ИЛИ рядом с `foe` ≥ 2 врагов;
     2) Дистанция строго в безопасном коридоре `[7.0 м, 18.0 м]`;
     3) В радиусе `6.5 м` от точки приземления нет ни одного союзника;
     4) Свободная траектория вверх-вперёд (`!sight_blocked(grid, eye, eye + fwd * 3.0f)` — не кидает гранату в стену прямо перед носом!).
   - При броске публикуется крик `NoiseSource::Alarm` («ГРАНАТА!»), давая игроку и жителям `fuseMs` (2–3 с) на отскок!

5. **Лёгкий поиск укрытия на 8 лучах (0 запечённых мегабайт, O(1) при перезарядке/ранении):**
   - Когда стрелок перезаряжается (`acting_what == kActReload`), ранен (`HP < 45%`) или попал под подавление (`tick - mem.lastHitTick < 125`), он НЕ стоит столбом посреди коридора:
   - Делает **один** проход по 8 соседним точкам в радиусе `3..5 м` в плоскости `GravityFrame` (с шагом 45°): ищет проходимую точку (`!steer_off_edge`), из которой `sight_blocked(grid, candEye, foeEye) == true` (т. е. стена/колонна реально перекрывает линию огня врага!).
   - Нашёл — заявляет `SteerRank::Fight` (`target_dir(toCover, kRunSpeedMps)`), прячется за угол на время перезарядки, а как только затвор щёлкнул — снова выглядывает на линию огня!

---

### 6.5. Шаг `Д4` (мобий выстрел в единую дверь), `Д6` (лечение/сидеть/работа/пси) и `room_supply`

1. **Единая дверь доставки (`ability_step`, `Д4–Д5`):**
   - Новый чистый проход `ability_step` (в `combat.cpp` или `src/game/ability.cpp`, ступень `L7`) обрабатывает все окна `Acting`, чья строка `actions.csv` имеет `delivery != none`:
     - `projectile`: выпускает снаряд через `spawn_projectile_dir` **ТОЛЬКО после проверки `sub_march(eye, targetEye)`**, с разбросом и публикацией шума (мобы больше не стреляют сквозь стены и делят код с `ranged_step`!);
     - `aura`: сканирует живые тела в `range_m` (с `sub_march`, если аура зрительная — `mob_flash_nova`), применяет `effects` и урон **ВСЕМ враждебным телам** (и игроку, и жителям, и спутникам!);
     - `carve`: кладёт `CarveProposal` в `CarveProposalQueue` (Бетоноед ломает стену/дверь!);
     - `pour`: зовёт `pour_matter` (Слизь/Кислота в автомат `S16`);
     - `spawn`: зовёт `spawn_mob_at` с контролем капа потомков и `kMobBudgetCap = 4096` (Р3 №21);
     - `self` / `contact`: применяет `effects` (лечение `heal_self` / `heal_other`, бафы, пси).
   - Приоритет `CameraTag` в выборе жертвы мобом (`mob_attack_step@combat.cpp:480-490, 545-568`) **выжигается полностью** — мобы выбирают цель из `Senses.foe` (`perceive_step`), как и жители!

2. **Замыкание быта и пси (`Д6` + `S29 Ш2`):**
   - **Лечение одной дверью (`heal_apply`):** все 4 старых прямых писателя HP вверх (`use_best_heal`, `use_heal_item` и др.) сводятся в единую дверь `heal_apply(reg, pool, target, amount, source)` + строка `heal_self` / `heal_other` в `actions.csv`. Раненые жители и спутники наконец-то реально лечатся бинтами и аптечками!
   - **Позы глаголов и защита таблицы (Р1 №4):** в `src/game/body_pose.cpp` на `kVerbPoses` ставится `GIGA_TABLE_BY_ENUM(kVerbPoses, &VerbPoseRow::verb, kVerbCount)` (закрывает баг 20 строк при 21 глаголе `fulfil`!) и добавляются позы `heal`, `sit`, `work`, `channel`, `howl`.
   - **Пси-способности:** 20 пси-предметов в `items.csv` получают колонку `actions = psi_pulse` (или профильную строку `actions.csv` с `cost = psi:N`) — `hand_verb` больше не роняет их в кулачный `Swing`, и бар пси впервые оживает в геймплее!

3. **Досборка предложения комнат `room_supply` (`CANON S12.4`, Р3 №24):**
   Сейчас `src/game/room_supply.h` считает только пропы (`supply_add_interact`) и предметы (`supply_add_item`). Добавляем три недостающих члена на бейке/периодическом обновлении (раз в 125 тиков, без затрат в горячем тике):
   - **СРЕДА:** средний уровень света комнаты (`light_bake`) → темнота (`< 0.2`) повышает `nest` для теневых мобов и снижает `shelter`/`social` для людей; наличие жидкости/лужи повышает `nest` для водных мобов (`MobBlobOozeWater`);
   - **ФОРМА:** число выходов (`ZoneNav` степень узла) + площадь → тупик с 1 дверью и `kRoomTagHermetic` даёт высокий `shelter`, а проходной узел — высокий `patrol`;
   - **НАРОД:** `room_occupants` (уже считается в `rooms_occupants_rebuild@place.cpp:331`!) → 2..6 живых дружественных людей в комнате дают ненулевое предложение `social` — жильцы сами тянутся туда, где уже собрались соседи, без единого скрипта!

---

## 7. 28 АТОМАРНЫХ ТИКЕТОВ (`AI-01..AI-28`) И ПРОТОКОЛ ЖИВОГО ПРИБОРНОГО ПОДТВЕРЖДЕНИЯ

> **Правило исполнения:** каждый тикет — 1 атомарный коммит в `main` (или worktree Линии Б → rebase → `main`), собираемый без единого предупреждения (`/W4` / `-Wall -Wextra`), с зелёным `ctest` (`source_rules`, `ladder`, `game_test` — без добавления новых `add_test` в `GIGA_TESTS`!), снижающий или сохраняющий потолки `GIGA_COMMENTS` и ведомости `tools/ladder_ledger.txt` / `tools/content_ledger.txt`, и несущий в теле коммита числовой замер живого прогона (`--shot` / `[boi]` / `[smert]` / `[vedenie]`).

### Волна 1: Снятие багов-блокеров и завершение боевого фундамента (`Д2г–Д2д` + фиксы огня)

| Тикет | Базис / План | Ступень S33 | Файлы | Суть и чёткий критерий готовности | Живой прибор (§90.1) |
|---|---|---|---|---|---|
| **AI-01** | Р3 №20, Р1 №4 | `B`, `L7` | `encumbrance.cpp`, `body_pose.cpp` | 1) Исправить публикацию шума шагов: `NpcId` → `entt::to_integral(e)` (совпадает с `perceive.cpp:252`). 2) Поставить `GIGA_TABLE_BY_ENUM` на `kVerbPoses` (добавить `fulfil` и позы `heal`/`sit`/`work`). | `ctest` зелёный; при `NoiseSource::Melee` житель не поворачивается на свой удар. |
| **AI-02** | Ш3/Д2 (фиксы огня) | `L7` | `combat.h`, `combat.cpp`, `look.h` | 1) Марш `eye → muzzle` в `muzzle_point` (0 прострелов тонкой стены). 2) Унифицировать глаз в `ranged_step` через `body_eye`. 3) Проверка `ActLock` в `ranged_step`. 4) Дедупликация `Strike` на 1 залп дробовика (анти-каскад вражды). | `[boi]` этажи 6/4/5, 3200 кадров: `враждуют пар фракций` стабильно = 6, `0` выстрелов в `ActLock`. |
| **AI-03** | **Д2г** (Ш6) | `L7`, `L8` | `combat.h`, `combat.cpp`, `ai.cpp`, `faction_relations.{h,cpp}`, `main.cpp`, `ladder_ledger.txt` | Ввести POD `MeleeTrigger`, обобщить `player_melee_step` → `melee_step` (любое тело по любому телу, `Look::dir`, `sub_march`, `NoiseSource::Melee`). Ветка ближнего боя в `ai_fight_step` (КАЖДЫЙ тик ДО `serve_step`!). **Снести `faction_feud_step` целиком** + вычеркнуть `cycle faction_relations` и `up sight_probe.h`. | `[boi]` + `[smert]` этажи 6/4/5: удары идут через `act_start(swing)`, 0 срывов трапезы в цикл, `ladder` `up` −1, `cycle` −1. |
| **AI-04** | **Д2д** (S33 п.5) | `T`, `L7`, `L8` | `faction.h`, `faction_relations.{h,cpp}`, `perceive.{h,cpp}`, `main.cpp`, `ladder_ledger.txt` | Ввести `FactionHostileCache` (6 Б POD в `faction.h`), синхронизировать из L8. Перевести `perceive_step` на чтение байт-маски + слота личной обиды `lastAttacker`. Вычеркнуть `up perceive.cpp` и `faction perceive.*` (`6` строк!). | `ctest ladder`: `up` −1, `faction` 14 → 8; прибор `[boi]` до/после бит-в-бит по врагам. |
| **AI-05** | Ш4 (боевая память + прицел) | `L7` | `ai_module.h` [NEW ч.1], `perceive.cpp`, `look.h`, `combat.cpp` | Завести POD `CombatMemory` (40 Б: `lastSeenPos`, `coverPos`, `lastAttacker`, `detectE3`, `tacticState`). Писать `lastAttacker` из `apply_damage` (S27.17 п.4). Ввести инерцию поворота `Look` (`VIEW_MAXCHANGE`) + накопитель `detectE3` в `perceive_step`. | `[boi]` + `[zrenie]`: время до 1-го выстрела на Блейме 0.3–1.2 с; бой переживает заслонение на 4 с. |
| **AI-06** | Ш4 + **Д4** (дружеств. огонь + гранаты + укрытия) | `L7` | `combat.{h,cpp}`, `ai.cpp` | 1) Добавить `friendly_in_line_of_fire` + стрейф-обход союзника до спуска курка. 2) Обобщить `player_throw_step` → `throw_step` для любого тела по `HandTrigger` (ПКМ-граната). 3) Добавить 8-лучевой поиск укрытия при перезарядке/HP < 45%. | `[boi]`: 0 дружественных попаданий по `Own`, зафиксированы броски гранат NPC и уход за угол на перезарядке. |

### Волна 2: Каркас `Б19` (реестр ИИ-модулей) и Смерть 13-интентного словаря

| Тикет | Базис / План | Ступень S33 | Файлы | Суть и чёткий критерий готовности | Живой прибор (§90.1) |
|---|---|---|---|---|---|
| **AI-07** | **Б19** (реестр) | `T`, `P`, `S` | `ai_module_id.h` [NEW], `npc_pool.{h,cpp}`, `save.cpp`, `ladder_rungs.txt` | Объявить `AiModuleId` (`u8`), таблицу имён `kAiModuleNames`, колонку `aiModule_` в `NpcPool` (+1 Б/строку), сериализацию в `run.sav` (бамп версии). Занести `ai_module_id` (`T`) и `ai_module` (`L7`) в `tools/ladder_rungs.txt`. | `ctest` + `--action save` / `--action load` в двух процессах: `aiModule` сохраняется бит-в-бит. |
| **AI-08** | **Б19** (швы + `CitizenBase`) | `L7` | `ai_module.{h,cpp}` [NEW], `ai_modules/residents.cpp` [NEW], `place.cpp`, `ai.cpp` | Создать `kAiModules[]` (`GIGA_TABLE_BY_ENUM`), подключить шов 1 (`add_demand` в `place_errand_step`), шов 2 (`ai_tactic_step` вместо `ai_fight_step` до `serve_step`), шов 3 (`score_item` в `ai_equip_step`). Реализовать `CitizenBase` и POD `RoomAnchors` (8 Б). | Этаж 6 `--shot` 3200 кадров: жители живут по одной сумме, убегают в герму при `danger`, стреляют при угрозе. |
| **AI-09** | Р2 №8–14, Р6 №40 | `L7`, `S` | `ai.{h,cpp}`, `speech.cpp`, `hud_ui.cpp`, `needs.h`, `main.cpp`, `tests/suite_utilai.inl` | **СМЕРТЬ 13-ИНТЕНТНОГО СЛОВАРЯ:** перевести `speech.cpp`, `hud_ui.cpp`, `ai_panic_publish_step`, `ai_patrol_step` и `boi_census` на `ErrandPlan::verb` + `Steer::rank` + `CombatMemory`. **Снести `IntentId`, `score_intents`, `Perception`, `AiBrain`, `AiMemory`, `MemoryKind`, `kFactionTraits` и лишние параметры `needs_step`!** | `ctest` зелёный; `-64 МиБ` мёртвой памяти `AiMemory`; `[boi]` на этаже 4 показывает `0` фантомных «решили бой» при 0 врагов! |
| **AI-10** | Р3 №23, Р3 №24 | `L6`, `L7` | `room_supply.{h,cpp}`, `place.cpp`, `ai_modules/residents.cpp` | 1) Добавить члены СРЕДА (свет/вода), ФОРМА (тупик/герма), НАРОД (`occupants` → `social`) в `room_supply`. 2) Снести сломанный `ai_patrol_step` — перевести патруль на глагол `kVerbPatrol` в единой сумме `place_errand_step`. | `[vedenie]` + `[place]`: доля прибытий наряда > 80%, жильцы сами собираются в освещённых комнатах с людьми. |

### Волна 3: Живые профессии жителей (10 ИИ-модулей) и `Д6` (лечение/сидеть/работа/пси)

| Тикет | Базис / План | Ступень S33 | Файлы | Суть и чёткий критерий готовности | Живой прибор (§90.1) |
|---|---|---|---|---|---|
| **AI-11** | **Д6** (`S29 Ш2`) | `T`, `L7` | `data/actions.csv`, `action_table.*`, `combat.cpp`, `serve.cpp`, `main.cpp` | Добавить колонки `delivery,deed_verb,cost,range_m,effects,pose` в `actions.csv` + строки `heal_self`, `heal_other`, `sit_rest`, `work_station`, `loot_body`, `psi_pulse`. Ввести единую дверь `heal_apply`, снести все прямые писатели HP вверх (`use_best_heal`/`use_heal_item`). | `[needs]` + `[heal]`: раненый житель бинтуется с позой `heal`; игрок лечится той же строкой. |
| **AI-12** | **Б19** (боевые профессии) | `L7`, `T` | `ai_modules/residents.cpp`, `data/loot_profiles.csv`, `population.cpp` | Реализовать `LiquidatorGuard` (пары, подавление, зов по `NoiseSource::Alarm`), `RaiderWild` (засады по шуму, гранаты, откат при HP < 35%), `CultistSeam` (инверсия `shelter`, открытие гермодверей в Самосбор!). Профили лута и веса рождения по фракциям. | `[boi]` этажи 6/4/Блейм: перестрелки пар ОГЛ с Дикими и мобами, броски гранат, срабатывание тревоги. |
| **AI-13** | **Б19** (гражданские профессии) | `L7` | `ai_modules/residents.cpp`, `door_crowd.cpp` | Реализовать `TraderKeeper` (охрана лавки, крик тревоги, отказ обидчику), `MedicSanitar` (поиск и лечение раненых союзников `heal_other` + деяние `kVerbHeal`), `ZhekTechnician` (работа у щитков, закрытие гермодверей), `ScavengerBreaker` (лутание трупов `profit`/`haul`), `ScientistResearcher`, `BureaucratClerk`. | Лог `[deed]` + `[needs]`: санитары лечат раненых (+10 реп), артельщики лутают трупы, техники закрывают герму. |
| **AI-14** | **Б14** (слоты профессий) | `M` | `floor_spec.h`, `floor_stream.cpp`, `floors/*` | Поддержать фильтр `AiModuleId` в слотах населения этажа (`Б14`) + автоматическую прописку `RoomAnchors::work` на комнату слота (КПП → `LiquidatorGuard`, лавка → `TraderKeeper`, медпункт → `MedicSanitar`). | Перепись профессий в логе старта этажей 6/4/5: каждый пост занят своим модулем. |
| **AI-15** | **Д6** (пси-способности) | `T`, `L7` | `data/items.csv`, `equip.cpp`, `ability.cpp` [NEW] | Привязать пси-предметы к `psi_pulse` / пси-строкам `actions.csv` (`cost = psi:N`). `hand_verb` возвращает `HandVerb::Ability` вместо `Swing`; `ability_step` списывает пси и доставляет эффект. | Живой прогон: учёный/игрок с пси-предметом тратит бар пси и применяет эффект вместо удара кулаком. |

### Волна 4: Системный спутник «Свои» (`CANON S19`)

| Тикет | Базис / План | Ступень S33 | Файлы | Суть и чёткий критерий готовности | Живой прибор (§90.1) |
|---|---|---|---|---|---|
| **AI-16** | **S19** (вербовка L8) | `T`, `L8`, `P` | `faction_relations.{h,cpp}`, `condition.{h,cpp}`, `dialogues.csv` (З8), `barter.cpp` | 1) Дверь L8 `faction_join_own(pool, reg, npcId, leaderHandle)` (меняет фракцию на `Faction::Own` без отката + ставит `AiModuleId::Companion` + вешает `CompanionOrder`). 2) Новые атомы `conditions.csv` (`in_faction`, `rel_ge`, `own_squad_lt`). 3) Узлы вербовки и приказов в `dialogues.csv`. 4) Бесплатный обмен (`chargeMultE3 = payMultE3 = 0`) в `barter_terms_for(Faction::Own)`. | Диалог вербовки → запись становится `Own`, в бартере передаётся АК + патроны за 0 ₽, спутник сразу берёт АК в руки (`ai_equip_step` 30 тиков). |
| **AI-17** | **Б19** (`Companion`) | `L7`, `S` | `ai_modules/companion.cpp` [NEW], `ai_module.h`, `save.cpp` | Реализовать `AiModuleId::Companion`: построение клином 2.2 м позади лидера, **закон уступки прохода** (отходит из дверей/с линии хода лидера), проверка дружественного луча + боковой шаг для выстрела, автономное питание/питьё/лечение из сумки, 4 режима `CompanionStance`/`CompanionRule`, секция `CompanionOrder` в `run.sav`. | Сцена прогона с 2 спутниками: 0 застреваний в дверях, 0 friendly-fire по игроку, выживание после `F5`/`F9`. |
| **AI-18** | **S27.12** (лифт 2×2) | `L7`, `M` | `elevator.{h,cpp}`, `ai_modules/companion.cpp`, `main.cpp` | 1) Рефлекс посадки: при входе лидера в зону лифта спутники в `Follow` бегом заходят в свободные углы кабины `2×2`. 2) Обобщить `ride_elevator` → переезд всех живых тел внутри столба кабины `2×2` с `pool.set_floor(id, dstFloor)` и сохранением локального смещения. 3) Индикатор на пульте лифта `СВОИ В КАБИНЕ: K/N`. | `--action ride` со спутником: спутник приезжает на этаж 5 вместе с игроком, его `pool.floor == 5`, продолжает бой. |

### Волна 5: Бестиарий 68 мобов, `Д4–Д5`, `S30` для мобов и `GIGA_CONTENT_WALL = 0`

| Тикет | Базис / План | Ступень S33 | Файлы | Суть и чёткий критерий готовности | Живой прибор (§90.1) |
|---|---|---|---|---|---|
| **AI-19** | **Д4** (доставка + мобий выстрел) | `L7` | `ability.{h,cpp}`, `combat.{h,cpp}`, `perceive.cpp` | Реализовать `ability_step` (доставки `projectile`, `aura`, `carve`, `pour`, `spawn`, `contact`). Перевести выстрел моба из `mob_attack_step` на общую дверь с честным `sub_march` и шумом. **Снести приоритет `CameraTag` в `mob_attack_step`** — цель берётся из `Senses.foe`! | `[boi]` + `[smert]`: 0 мобьих выстрелов сквозь стены; мобы одинаково бьют ближайшего жителя и игрока. |
| **AI-20** | **Д5** (`GIGA_CONTENT_WALL → 0`) | `T`, `L7`, `S` | `data/mobs.csv`, `tools/gen_mob_table.py`, `mob_table.h`, `main.cpp`, `tools/content_ledger.txt` | 1) Добавить колонки `light`, `abilities`, `sight_m` в `mobs.csv` + бит `AiFlag::CloakStill`. 2) Перевести свет `Lampovy`/`Lampoglaz` на `lights.csv`, вспышку и споровую ауру на `actions.csv` (бьют ВСЕ тела!), маскировку теней на `CloakStill`. 3) **Снести реген в воде `main.cpp:6250-6259` и все 5 веток `MobKind::*` в `main.cpp`!** Вычеркнуть все 5 строк `content_ledger.txt`. | `source_rules`: **`GIGA_CONTENT_WALL = 0`**; Лампоглаз слепит и жителя, и игрока; Ковёр бьёт обоих. |
| **AI-21** | **S30** (силы и `Climb` мобам) | `T`, `L6`, `L7` | `data/mobs.csv`, `mob_spawn.cpp`, `zone_nav.{h,cpp}`, `sim/physics.cpp` | Добавить `legs_e3`, `grip_e3` в `mobs.csv`, вешать `Climb` на мобов в `spawn_mob_at` (`body_forces` от `massG`). Ввести время вертикальных/обрывных рёбер в `ZoneNav` (Р6 №37–38). Убрать мгновенный телепорт мобов на ступеньку. | `--action vedenie`: Паупсина лезет на стену, Бетонник обходит; 0 вечно застрявших мобов на краю. |
| **AI-22** | **Б19** (мобы ч.1: стая, стена, таран, тень) | `T`, `L7` | `ai_modules/bestiary.cpp` [NEW], `data/mobs.csv`, `mob_behaviour.cpp` | Реализовать модули `MobSwarmPack` (8 видов + `mob_pack_howl`), `MobBruiserWall` (7 видов + `mob_heavy_cleave`), `MobBreacherJuggernaut` (4 вида + `mob_wall_breach` с `CarveProposal`), `MobStalkerShadow` (6 видов + `mob_backstab`). | Живой прогон: Зелёная собака воем будит стаю; Бетоноед проламывает гипсокартонную стену/дверь к игроку! |
| **AI-23** | **Б19** (мобы ч.2: Скульптура, мимики, турели, стрелки) | `L7` | `ai_modules/bestiary.cpp`, `mob_behaviour.cpp`, `data/mobs.csv` | Реализовать `MobWeepingSculpture` (добавить `sight_blocked` в `gaze_lock_step`!), `MobAmbushMimic` (7 видов: `PSEUDOLIFT`, `SPORE_CARPET`, `NELYUD`, `BLACK_LIQUIDATOR`), `MobSpitterControl` (6 видов), `MobTurretRooted` (5 видов, вкл. `SLEPOGLAZ` по последнему шуму!). | Прогон: Скульптура замирает только на чистой линии взгляда; Слепоглаз стреляет на шум выстрела/шага в другой точке. |
| **AI-24** | **Б19** (мобы ч.3: слизь, спринтеры, матки, боссы) | `L7` | `ai_modules/bestiary.cpp`, `data/mobs.csv`, `mob_spawn.cpp` | Реализовать `MobBlobOozeWater` (6 видов + пролив слизи `pour_matter` + нейтральность `SLIMEVIK`/`GNILUSHKA`), `MobSprinterBurst` (5 видов), `MobHiveSpawner` (5 видов + `mob_spawn_brood` с жёстким контролем капа `kMobBudgetCap = 4096` — Р3 №21!), `MobBossHerald` (8 видов + `mob_fan_volley`/`mob_shockwave`). | Прогон: Матка рожает Сборок в рамках капа 4096; Жижевая льёт лужи материи; `SLIMEVIK` не бьёт первым. |
| **AI-25** | **Д5** (снос `MobBehaviour`) | `T`, `L7` | `mob_table.h`, `mob_behaviour.{h,cpp}`, `data/mobs.csv`, `tools/gen_mob_table.py`, `combat.cpp`, `wander.cpp` | Перевести все 68 строк `data/mobs.csv` на `ai_module` и `abilities`. **Снести `enum class MobBehaviour` (46 значений, вкл. 21 мёртвое) и все switch-костыли по `MobBehaviour`!** | `ctest` зелёный; 0 упоминаний `MobBehaviour` в `src/`; `sizeof(MobDef) == 44`. |

### Волна 6: Финальная полировка, приборы экологии и зачистка хвостов

| Тикет | Базис / План | Ступень S33 | Файлы | Суть и чёткий критерий готовности | Живой прибор (§90.1) |
|---|---|---|---|---|---|
| **AI-26** | Р6 №43 *(Р3 №22 `MoveLock` в сейве/HUD уже закрыт на `HEAD`: `effect_restore@effect.cpp` + `draw_status@hud_ui.cpp`)* | `T`, `L7`, `S` | `data/effects.csv`, `effect.{h,cpp}` | Добавить колонку `context` (`conditions.csv`) в `effects.csv` — противогаз наконец смягчает споры/газ! | Прогон в противогазе на Ковре: споры не накладываются. |
| **AI-27** | Р2 №18, Р3 №19 | `T`, `B`, `L8` | `tools/gen_mob_table.py`, `wander.h`, `witness.cpp`, `noise.cpp` | 1) Генерировать `kMobMedianSpeedMps` из `mobs.csv` в `gen_mob_table.py` (выведенная константа!), заменить `15.0f` на `kPackEpochTicks / kSimHz`. 2) Свести расчёт дистанции слуха в `witness.cpp` и `noise.cpp` в одну функцию `noise_distance`. | `source_rules` зелёный; `0` расхождений слуха свидетеля и `NoiseField`. |
| **AI-28** | **Прибор экологии `[eko]`** | `S` | `src/app/main.cpp` (прибор печати без вердикта — по `master-plans-audit`!) | Добавить периодическую строку телеметрии `[eko]` (раз в 500 тиков рядом с `[boi]` и `[smert]`): распределение живых тел по `AiModuleId`, число активных `CombatMemory`, выстрелы/попадания/гранаты/лечения/взломы стен/спавны выводка, статус спутников `Own`, `0` застрявших в дверях. | Полный прогон 5000 кадров на этажах 6, 4, 5 + поездка со спутником + Самосбор: полная живая картина в логе! |

---

### Протокол живого подтверждения (обязательный чеклист приёмки перед закрытием `Б19` и `Д2г–Д6`)

Никакой «зелёный юнит-тест» сам по себе не закрывает ИИ (`AGENTS.md`, `problems.md §90`). Волна считается принятой только при прохождении **пяти живых сценариев**:

1. **Сценарий «Перестрелка на Блейме / Этаже 6» (`--shot --floor 6 --frames 3200`):**
   - В `[boi]` идут реальные выстрелы И удары ближнего боя; `враждуют пар фракций == 6` (нет каскада нейтралов от дробовика); стрелки прячутся на перезарядке, кидают гранаты за угол и держат `lastSeenPos` 4 секунды.
2. **Сценарий «Живой Дом — 10 профессий» (`--shot --floor 6 --frames 5000`):**
   - В логе `[eko]` и глазами: пары `LiquidatorGuard` патрулируют и бегут на выстрелы/крики; `MedicSanitar` перевязывает раненого с позой `heal`; `ScavengerBreaker` лутает труп; при Самосборе `ZhekTechnician` захлопывает гермодверь, `CitizenBase` прячется внутри, а `CultistSeam` идёт к двери снаружи.
3. **Сценарий «Поход со спутником „Свои“» (интерактивный прогон + `--action ride` + F5/F9):**
   - Вербовка через диалог → передача АК и аптечки в бартере за 0 ₽ → спутник тут же экипирует АК → уступает проход в двери → в бою не стреляет в спину (делает боковой шаг) → сам бинтуется после ранения → заходит в кабину `2×2` и едет на следующий этаж → переживает `F5`/`F9`.
4. **Сценарий «Ужасы Бестиария» (`--shot --floor 4 --frames 3200` + тестовая арена):**
   - Скульптура замирает ТОЛЬКО при чистой линии взгляда (за дверью рвётся к тебе!); Бетоноед ломает стену; Зелёная собака воем будит стаю; Слепоглаз бьёт по шуму выстрела; Лампоглаз и Ковёр бьют и жителей, и игрока; `GIGA_CONTENT_WALL = 0`.
5. **Чистота стен и храповиков:**
   - `ctest --output-on-failure` 100% зелёный (`10 add_test` не выросло);
   - `ladder`: `up` упал на 2 (`perceive`, `sight_probe`), `faction` упал с 14 до 8, `cycle` упал (вычеркнут `faction_relations`), 0 новых `up`/циклов;
   - `GIGA_CONTENT_WALL = 0`; `GIGA_COMMENTS` не выше потолка; 0 предупреждений компилятора на MSVC `/W4` и Clang `-Wall -Wextra`.

---

## ПРИЛОЖЕНИЕ А. ЭТАЛОННЫЕ C++23 ШВЫ И ГОТОВЫЕ CSV-БЛОКИ ДЛЯ КОДЕРОВ

> В коде ниже намеренно соблюдён закон `GIGA_COMMENTS` (только 3 вида однострочных комментариев — вывод числа, ширина типа или ловушка), `-fno-exceptions -fno-rtti`, 0 аллокаций в тике `125 Гц` и тороидальная изотропия (`wrap_delta3`, `GravityFrame`).

### А.1. Проверка дружественного огня и боковой шаг-стрейф (`friendly_in_line_of_fire`)

```cpp
struct FriendlyBlock {
    bool blocked = false;
    float clearSign = 1.0f; // +1 или -1 вдоль правого вектора стрелка — куда шагнуть для чистого сектора
};

FriendlyBlock friendly_in_line_of_fire(const Registry& reg, const NpcPool& pool,
                                       const FactionHostileCache& hostiles,
                                       LayerId layer, Entity shooter,
                                       std::uint8_t shooterFaction,
                                       const vec3& eye, const vec3& aimPoint,
                                       const GravityFrame& gf,
                                       float coneSpread, bool isShotgun) noexcept {
    FriendlyBlock out{};
    const vec3 delta = wrap_delta3(eye, aimPoint, kWorldExtent);
    const float dist2 = dot(delta, delta);
    if (dist2 < 1e-4f) return out;
    const float dist = std::sqrt(dist2);
    const vec3 dir = delta * (1.0f / dist);

    // Правый единичный вектор в плоскости ходьбы гравифрейма (без литерала Z).
    const vec3 up = frame_up(gf);
    vec3 right = cross(dir, up);
    const float rLen2 = dot(right, right);
    right = rLen2 > 1e-6f ? right * (1.0f / std::sqrt(rLen2)) : vec3{1.0f, 0.0f, 0.0f};

    auto view = reg.view<const Transform, const NpcRef>();
    for (auto other : view) {
        if (other == shooter) continue;
        if (reg.any_of<Dead, Corpse>(other)) continue;
        const Transform& otr = view.get<const Transform>(other);
        if (otr.layer != layer) continue;

        const NpcId oid = view.get<const NpcRef>(other).id;
        if (!pool.valid(oid) || !pool.alive(oid)) continue;
        const auto ofac = static_cast<std::uint8_t>(pool.faction(oid) % kFactionCount);
        if (hostiles.hostile(shooterFaction, ofac)) continue; // врага сквозь цель не жалеем

        const vec3 toAlly = wrap_delta3(eye, otr.pos, kWorldExtent);
        const float t = dot(toAlly, dir);
        if (t <= 0.1f || t >= dist) continue;

        const vec3 closest = dir * t;
        const vec3 perp = toAlly - closest;
        const float perp2 = dot(perp, perp);

        const AABB* box = reg.try_get<const AABB>(other);
        const float halfR = box != nullptr ? std::max(box->half.x, box->half.y) : 0.4f;
        // 0.35 м — запас плеча; для дроби расширяем на половину конуса разлёта.
        const float margin = halfR + 0.35f + (isShotgun ? t * coneSpread * 0.6f : 0.0f);
        if (perp2 < margin * margin) {
            out.blocked = true;
            // Шагаем в сторону, противоположную смещению союзника от луча.
            out.clearSign = dot(perp, right) >= 0.0f ? -1.0f : 1.0f;
            return out;
        }
    }
    return out;
}
```

### А.2. Тактический проход спутника `companion_tactic` (уступка прохода + лифт + бой без friendly-fire)

```cpp
bool companion_tactic(AiTacticCtx& ctx) noexcept {
    const CompanionOrder* ord = ctx.reg.try_get<const CompanionOrder>(ctx.self);
    if (ord == nullptr) return false;

    const Entity leader = find_leader_on_layer(ctx.reg, ctx.pool, ctx.tr.layer, ord->leader);
    const bool leaderHere = leader != entt::null && !ctx.reg.any_of<Dead, Corpse>(leader);
    const Transform* ltr = leaderHere ? ctx.reg.try_get<const Transform>(leader) : nullptr;

    // 1. УСТУПКА ПРОХОДА: если лидер идёт прямо на спутника или спутник застрял в проёме < 2.2 м.
    if (ltr != nullptr) {
        const vec3 fromLeader = wrap_delta3(ltr->pos, ctx.tr.pos, kWorldExtent);
        const float d2 = dot(fromLeader, fromLeader);
        if (d2 < 2.2f * 2.2f) {
            const Velocity* lvel = ctx.reg.try_get<const Velocity>(leader);
            const vec3 ltan = lvel ? steer_tangent(ctx.gf, lvel->v.x, lvel->v.y, lvel->v.z) : vec3{};
            const float lv2 = dot(ltan, ltan);
            const bool inDoor = cell_has_door(ctx.reg, ctx.tr.layer, ctx.tr.pos);
            if (inDoor || (lv2 > 0.25f && dot(ltan, fromLeader) > 0.65f * std::sqrt(lv2 * d2 + 1e-6f))) {
                const vec3 side = steer_tangent(ctx.gf, -ltan.y, ltan.x, 0.0f);
                const float sideSign = (ctx.npcId & 1u) ? 1.0f : -1.0f;
                const vec3 away = normalize_or(side * sideSign + fromLeader * 0.4f, fromLeader);
                if (!steer_off_edge(ctx.ground, ctx.tr.pos, half_of(ctx.reg, ctx.self), away)) {
                    steer_claim(ctx.reg, ctx.self, ctx.tick, SteerRank::Fight,
                                target_dir(away, kWalkSpeedMps * 1.15f));
                    return true;
                }
            }
        }
    }

    // 2. ПОСАДКА В КАБИНУ ЛИФТА 2x2: лидер вошёл в шахту — спутник в Follow бежит в свободный угол.
    if (ltr != nullptr && ord->stance == CompanionStance::Follow &&
        room_has_tag_at(ctx.rooms, ltr->pos, kRoomTagElevator)) {
        const vec3 slotPos = elevator_corner_slot(ltr->pos, ctx.npcId);
        const vec3 toSlot = wrap_delta3(ctx.tr.pos, slotPos, kWorldExtent);
        if (dot(toSlot, toSlot) > 0.35f * 0.35f) {
            Target move{};
            if (steer_pursue(ctx.reg, ctx.self, ctx.zones, ctx.gf, ctx.ground,
                             ctx.tr.pos, toSlot, toSlot, kRunSpeedMps, SteerRank::Fight, move)) {
                steer_claim(ctx.reg, ctx.self, ctx.tick, SteerRank::Fight, move);
                return true;
            }
        } else {
            steer_claim(ctx.reg, ctx.self, ctx.tick, SteerRank::Fight, target_hold());
            return true;
        }
    }

    // 3. БОЙ С ПРОВЕРКОЙ ПРАВИЛ ОГНЯ И ДРУЖЕСТВЕННОГО ЛУЧА.
    const bool returnFireOnly = (ord->rules & kCompRuleReturnFire) != 0u;
    const bool provoked = (ctx.tick - ctx.mem.lastHitTick < 500u) ||
                          (leaderHere && leader_hit_recently(ctx.reg, leader, ctx.tick, 500u));
    if (!returnFireOnly || provoked) {
        if (run_standard_gun_or_melee_tactic(ctx, (ord->rules & kCompRuleNoGrenades) == 0u))
            return true;
    }

    // 4. СЛЕДОВАНИЕ КЛИНОМ (2.2 м позади-сбоку) ИЛИ УДЕРЖАНИЕ КОМНАТЫ.
    if (ord->stance == CompanionStance::Follow && ltr != nullptr) {
        const Look* llook = ctx.reg.try_get<const Look>(leader);
        const vec3 lfwd = llook ? steer_tangent(ctx.gf, llook->dir.x, llook->dir.y, llook->dir.z)
                                : vec3{1.0f, 0.0f, 0.0f};
        const vec3 lrt = cross(normalize_or(lfwd, vec3{1.0f, 0.0f, 0.0f}), frame_up(ctx.gf));
        const float side = (ctx.npcId & 1u) ? 1.0f : -1.0f;
        const vec3 goal = ltr->pos - normalize_or(lfwd, vec3{1, 0, 0}) * 1.8f + lrt * (1.1f * side);
        const vec3 toGoal = wrap_delta3(ctx.tr.pos, goal, kWorldExtent);
        const float d2 = dot(toGoal, toGoal);
        if (d2 > 1.2f * 1.2f) {
            const float spd = d2 > 6.0f * 6.0f ? kRunSpeedMps : kWalkSpeedMps;
            Target move{};
            if (steer_pursue(ctx.reg, ctx.self, ctx.zones, ctx.gf, ctx.ground,
                             ctx.tr.pos, toGoal, toGoal, spd, SteerRank::Patrol, move)) {
                steer_claim(ctx.reg, ctx.self, ctx.tick, SteerRank::Patrol, move);
                return true;
            }
        }
    }
    return false; // вне боя и на дистанции — отдаём тело place_errand_step (попить/поесть/перевязаться!)
}
```

### А.3. Готовые строки `data/loot_profiles.csv` для 10 профессий (`Б18` × `Б19`)

```csv
id,faction,module,budget_pct,items_min,items_max,w_misc,w_weapon,w_food,w_medicine,w_ammo,w_tool,w_drink,w_key,w_note,w_wear,mags_per_gun,note
citizen_base,Citizens,citizen_base,90,0,3,100,15,120,80,40,60,120,0,80,10,1,обыватель: быт и редкий короткоствол для самообороны
liq_guard,Liquidators,liquidator_guard,320,2,4,40,900,80,180,220,120,80,0,40,350,3,патруль ОГЛ: автомат/ПП + 3 магазина + броня + бинт
trader_keeper,Citizens,trader_keeper,260,3,6,200,250,250,250,200,200,250,0,100,150,2,лавочник: широкий ассортимент + подприлавочный ствол
medic_sanitar,Citizens,medic_sanitar,160,2,4,60,40,80,900,40,120,100,0,60,80,1,санитар: приоритет аптечек и бинтов для heal_other
zhek_tech,Citizens,zhek_technician,140,1,3,100,180,80,80,40,800,100,0,80,120,1,техник ЖЭК: инструмент/лом/фонарь и спецовка
scavenger,Citizens,scavenger_breaker,190,2,5,250,350,150,150,250,300,120,0,100,200,2,артельщик: сборный хабар, ствол и 2 магазина
cultist_seam,Cultists,cultist_seam,130,1,3,180,120,60,60,80,450,60,0,220,120,1,культист Шва: пси-инструмент, клинок, записки
raider_wild,Wild,raider_wild,300,2,4,60,1400,80,100,300,120,80,0,20,250,2,дикий мародёр: ствол, граната, патроны
scientist,Scientists,scientist_researcher,180,2,4,120,80,80,300,60,700,100,0,250,150,1,научный: детекторы, пси, аптечки, бумаги
clerk_office,Citizens,bureaucrat_clerk,110,1,3,150,0,100,80,0,60,120,0,500,40,0,клерк: документы и паёк, без оружия
```

### А.4. Скелет узлов `data/dialogues.csv` (`З8` / `Б13`) для вербовки и команд Спутнику

```csv
id,entry_verb,target_filter,cond,text_ru,opt1_text,opt1_cond,opt1_out,opt2_text,opt2_cond,opt2_out,opt3_text,opt3_cond,opt3_out,opt4_text,opt4_cond,opt4_out
recruit_friendly,talk,any_society,can_recruit_free,"Слушай, одному здесь долго не протянуть. Возьмёшь в напарники?",Пошли вместе (в «Свои»),own_squad_lt_3,action:recruit_own,Пока нет,,close,,,,,,
recruit_hire,talk,any_society,can_recruit_paid,"За пять сотен прикрою спину и пойду с тобой хоть в лифт.",Держи 500 ₽ — идём,bag_rub_500|own_squad_lt_3,action:hire_own_500,Дорого,,close,,,,,,
comp_root,talk,faction:own,,"Командир, какие указания?",Держись рядом,,action:comp_follow,Держи эту комнату,,action:comp_hold,Огонь только в ответ,,action:comp_toggle_roe,Снаряжение (обмен),,barter
```

*(Конец документа — `C:\gigahrush2\Docs\MASTER_PLAN_AI_MODULES_COMPANIONS_AND_BESTIARY.md` готов к непосредственному запуску Волн 1–6.)*
