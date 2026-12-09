# GIGAHRUSH 2 — МАСТЕР-ПЛАН БЭКЕНДА, ЯДРА И ЗАМЫКАНИЯ ФОРМ S34

> **Где правда, а где план (§89.1 п.11, §90, S34):**  
> Замысел игры держит [CANON.md](../CANON.md) (S1–S34), замыкание 20 форм ядра ведёт [core-closure.md](../markoaudit/plans/core-closure.md), живую карту кода сверяет [SKELETON.md](../SKELETON.md), а очередность дня держит [NEXT_SESSION.md](../NEXT_SESSION.md). Этот файл **не спорит с каноном** — это прикладной инженерный чертёж бэкенда на **2026-12-04 (`HEAD ecedd1e4`)**. Его задача простая: чтобы любой кодер открыл нужную главу и без блужданий увидел **зачем эта система нужна игре, какая реальная мина лежит в коде и как именно её собрать в C++23**, не ломая Лестницу S33 и не изобретая заново то, что уже сидит в `main`.
>
> **Зачем переписан с `2e74f407` на `ecedd1e4` (дельта 2026-12-01..12-04):**  
> За трое суток от `a68a2492` до `ecedd1e4` ядро сделало качественный скачок: владелец утвердил **Базис Ядра S34 (`Б1–Б20`)**, закрыты шаги **З1а/б/в-1/в-2, З2, З3, З4 (эффекты S29!), З5 (перки!), З6а/б/в (условия и замок!), З6г-1/З6г-2 (процедурные предметы `ItemInstances` и `items.sav`!)**, посажены **S16.3 снимок шва**, **«Всё — материя»**, **выталкивание из тверди `a7dc7a0d`**, **кватернион пропа v15 и `place_prop_at`**, **фракция игрока `Faction::Own` («Свои»)** и **Ш2б (`Aim` + `body_eye`)**, а также введены храповики **`GIGA_COMMENTS`** и **`GIGA_TESTS`** и **снят запрет на рефакторинг `main.cpp`**. Все устаревшие черновики из прошлых редакций (`ActorEffects` 400 Б, `charges.csv`, `HandGrasp`, `Faction::Player`, `status.h`, `v8/v11`, `kMatCount=38/43`) выжжены целиком.
>
> **Маркеры точности (ноль домыслов):**
> - `symbol@path` — реальный символ и файл, сверенный на `HEAD ecedd1e4`.
> - **`[CLOSED IN CODE]`** — уже работает в `main`; опираться на живую сигнатуру, не переделывать с нуля.
> - **`[NEW]`** / **`[MODIFY]`** — проектируемый новый код или правка существующего.
> - Законы движка едины для каждого байта: **C++23**, **`-fno-exceptions -fno-rtti`**, **0 `virtual`**, **0 аллокаций в тике 125 Гц**, **POD-строки `GIGA_ROW` / `GIGA_ROW_BYTES`**, **степени двойки `GIGA_PO2`**, **изотропный тор `wrap_macro`/`wrap_delta3` + `GravityFrame`**, **ациклическая Лестница S33**, **без миграций сейвов до Early Access** (новая версия = новые сейвы), **`GIGA_COMMENTS`** (только 3 вида однострочников!), **`GIGA_TESTS`** (новый файл теста / `add_test` — только с согласия владельца!), и **честный DoD (§90.1): живой прогон с приборным числом в логе**.

---

## ОГЛАВЛЕНИЕ

1. [Точка отсчёта на 2026-12-04 (`HEAD ecedd1e4`): Базис S34 (`Б1–Б20`) и карта `[CLOSED IN CODE]`](#1-точка-отсчёта-на-2026-12-04-head-ecedd1e4-базис-s34-б1б20-и-карта-closed-in-code)
2. [Замыкание Лестницы S33 (`up=8→0, faction=14→0, cycle=25→0`) и распил `main.cpp` по живым швам](#2-замыкание-лестницы-s33-up80-faction140-cycle250-и-распил-maincpp-по-живым-швам)
3. [Критический путь S34: Желания-квесты (`З7`, `Б11`+`Б12`) и Диалог узлами (`З8`, `Б13`)](#3-критический-путь-s34-желания-квесты-з7-б11б12-и-диалог-узлами-з8-б13)
4. [Действие = Способность (`Д1–Д6`, `Б7`), Шутер (`Ш3/Ш6`), Заряд в `ItemSlot::pad_` и Вещь-Проп (`S32 П1→П2в`)](#4-действие--способность-д1д6-б7-шутер-ш3ш6-заряд-в-itemslotpad_-и-вещь-проп-s32-п1п2в)
5. [Кризис и Выживание: Самосбор (`З9`, `Б15`), Единая выборка атома и Дыхание (`S31`), Цикл Забега (`З10`, `Б16`)](#5-кризис-и-выживание-самосбор-з9-б15-единая-выборка-атома-и-дыхание-s31-цикл-забега-з10-б16)
6. [Экономика (`Б18`), Манекен (`Б14`), Календарь и Макропоп (`З12`, `Б17`), ИИ-модули (`Б19`) и Хвосты Линии А](#6-экономика-б18-манекен-б14-календарь-и-макропоп-з12-б17-ии-модули-б19-и-хвосты-линии-а)
7. [Как честный Базис S34 рождает 100+ часов историй без ручных скриптов](#7-как-честный-базис-s34-рождает-100-часов-историй-без-ручных-скриптов)
8. [Реестр 44 атомарных нарядов (`T-01` .. `T-44`) с привязкой к `Б1–Б20` и ступеням S33](#8-реестр-44-атомарных-нарядов-t-01--t-44-с-привязкой-к-б1б20-и-ступеням-s33)
9. [Протокол Живого Плана, Правило Двух Линий и Законы `GIGA_COMMENTS` / `GIGA_TESTS`](#9-протокол-живого-плана-правило-двух-линий-и-законы-giga_comments--giga_tests)

---

## 1. ТОЧКА ОТСЧЁТА НА 2026-12-04 (`HEAD ecedd1e4`): БАЗИС S34 (`Б1–Б20`) И КАРТА `[CLOSED IN CODE]`

### 1.1. Живые цифры дерева (сняты напрямую на `HEAD ecedd1e4`)

Чтобы не спорить на глазок, вот реальная сводка гейтов и форматов на момент правки этого плана:

- **`ctest 11/11`** (после чистки тестов `0efb9446` снесены раздутые `e2e_test` и `audit_test`, а оставшийся список заперт храповиком `GIGA_TESTS`):
  - `game_test`: **225 584 checks, 0 failures** (`CMakeLists.txt:712`)
  - `world_test`: **16 086/16 086 checks passed** (`CMakeLists.txt:702`)
  - `medium_test`: **4 040/4 040 checks passed** (`CMakeLists.txt:680` — включает S16.3 `test_seam_snapshot`)
  - `verlet_test`: **125/125 checks passed** (`CMakeLists.txt:700`)
  - `row_law`: **`GIGA_ROW_LAW=PASS structs=36 contours=36`** (`CMakeLists.txt:878`)
  - `ladder`: **`GIGA_LADDER=PASS files=351 modules=133 wall=0 up=8 cycle=25 faction=14`** (`cmake -P tools/check_ladder.cmake`)
  - `source_rules`: **`GIGA_SOURCE_RULES=PASS files_scanned=422`** (`GIGA_TESTS files=71 ctest=11`, `GIGA_COMMENTS lines=3631/3632 tails=3051/3055`, `GIGA_TEST_COMMENTS lines=3111/3111 tails=1978/1979`, `GIGA_CONTENT_WALL ledger=5 names_in_code=6`, `GIGA_TORUS_TRIPLE windows_scanned=141`).
  - Также зелёные: `wired`, `tables_fresh`, `csv_columns`, `doc_refs`.
- **Форматы данных и сейвов (`src/game/save.h`):**
  - `kSaveVersion = 37u` (`save.h:40`) — включает `simTick`, `EffectSlots`, `RpgStats::perks` (28 Б), `Fact` с `NpcHandle`, 8-байтные `ItemSlot` (провод 7 Б).
  - `kFloorFileVersion = 17u` (`save.h:220`) — включает кватернион `PropRecord::q` (v15), `ItemId` u32 (v16), `PropRecord::needItem` (v17).
  - `items.sav` (`kItemsMagic = 'GH2I'`, `kItemsFileVersion = 1u`, `save.h:236-244`) — мировая таблица процедурных экземпляров предметов слота (пишется с каждым сейвом и файлом этажа, **не откатывается при F9**, чтобы счётчик номеров не выдал дубликат ключа из старого файла этажа).
- **Материалы и оболочка:**
  - `kMatCount = 45` (`src/world/materials.h:68`): 29 строк `data/materials.csv` (`0..28`, где `acid=23, smoke=24, blood=25, fire=26, fuel=27, tnt=28`) + 16 сгенерированных рыхлых двойников (`29..44`: `rubble_concrete..rubble_tnt`). **Мина:** никогда не проверяйте «рыхлое ли это» условием `id >= 23` — туда попадут кислота, кровь, огонь и тротил! Всегда используйте `kMatRubbleOf` и `material_is_medium@src/world/material_props.h`.
  - `src/app/main.cpp`: **9 676 строк** (`int main()` с L1618 — похудел на 3 150 строк после срезки протухших комментариев).

---

### 1.2. Базис Ядра S34 (`Б1–Б20`): 20 форм, из которых собирается 99% игры

Смысл решения владельца от 2026-12-02 (`core-closure.md` §0) предельно прагматичен: **хватит плодить частные костыли под каждую фичу — замыкаем 20 универсальных форм**, после чего новый моб, квест, замок, имплант, перк, этаж или диалог добавляется **строками данных, с нулём правок C++**. Любой новый тикет обязан назвать свой элемент `Б1–Б20`; если задача не ложится ни в один — идём к владельцу **до кода**, а не городим обходной путь.

| # | Элемент базиса | Каноническая форма на `HEAD ecedd1e4` | Статус | Что осталось до полного замыкания |
|---|---|---|---|---|
| **Б1** | Мир этажа | Глаголы окна `src/game/floor_window.h` (`module-language.md`): `put_atom`, `place_prop_at`, `attach_prop_*`, `room_declare` | ЧАСТИЧНО | Трассы антуража, ящик/предмет в точку, тест соответствия этажей (стенд) |
| **Б2** | Время | Одно число `simTick` (u64, 125 Гц), лестница `core/watch.h` | ЧАСТИЧНО | **`З2 ✓`** (`simTick` в сейве). Осталось: календарь `2^8/2^18/2^19/2^22` (`З12`) и отказ от мс-отсчёта самосбора (`З9`) |
| **Б3** | Адрес объекта | `ObjectRef@src/game/object_ref.h` (8 Б POD, `T`: `kind, floor, id`) + `NpcHandle` в фактах | ЧАСТИЧНО | **`З3 ✓`**, **`З6 ✓`** (`Item`, `Room`, `CtxItem`). Добавить `Npc`, `Mob`, `Faction`, `Floor`, `Wish` по мере читателей (`З7`) |
| **Б4** | Величина тела | `Quantity@src/game/quantity.h` (заголовок кода, `T`) + свёртка на чтении `body_quantity@src/game/effect.h` | **ЕСТЬ (`З4 ✓`)** | Расширять закрытый enum по мере живых читателей (урон, темп, вес, HP/PSI, потоки, каналы) в `Д4–Д6` |
| **Б5** | Эффект | `data/effects.csv` + `EffectSlots` на ЛЮБОМ теле (`uint64_t until[kEffectCount]`) | **ЕСТЬ (`З4 ✓`)** | Добавить контекст-условие `requires` (`Б10`), потоки (кровотечение/аптечка/удушье) и зону-укрытие (`З9`, `Д6`) |
| **Б6** | Носитель | Строка любой таблицы называет эффекты/действия по имени (`mobs.csv`, `perks.csv`) | ЧАСТИЧНО | Подключить колонки `effects`/`actions` у `items.csv`, зон (`hermetic`), материалов (`breathable`) и навесов (`Д4–Д6`, `З9`) |
| **Б7** | Действие (способность) | Одна таблица `data/actions.csv` для всех тел и способностей (CANON S29.3 п.7) | ЧАСТИЧНО | Линия Б: **`Д1–Д6`** (единая дверь начала, Ш3/Ш6, доставка колонкой, спецмеханики мобов, лечение/сидеть/пси) |
| **Б8** | Перк | `RpgStats::perks` = `u32[4]` (128 бит), `data/perks.csv`, `take_perk`/`pick_perk`, `growth_step` (L8) | **ЕСТЬ (`З5 ✓`, `З6в ✓`)** | Контентное наполнение + колонки черты/действия/реакции только с первым живым читателем |
| **Б9** | Деяние и факт | `data/verbs.csv` + `deed_publish` (`B`) + `witness_step` + `Chronicle` (`L8`) с `NpcHandle` | **ЕСТЬ (`З3 ✓`)** | Публикация `kVerbTrade` в `barter_commit` (`З7`), фильтр `sinceSeq` в `chronicle_recent` (`З7`) |
| **Б10** | Условие | `data/conditions.csv` (`[!]вид:роль:объект:n`), `CondAtom` (16 Б), оценщик `cond_eval` (`L8`) | **ЕСТЬ (`З6 ✓`)** | Новые атомы (`alive`, `in_room`, `on_floor`, `level`, `perk`, `rel`, `samosbor`, `fact`) и роли (`partner/giver/target`) в `З7–З8` |
| **Б11** | Желание (квест) | Плоская таблица желаний мира (`WorldWishes`) + `data/quests.csv` — прогресса нет, судит `cond_eval` | **НЕТ** | **`З7` — СЛЕДУЮЩИЙ ГЛАВНЫЙ ШАГ БАЗИСА!** (Раздел 3.1) |
| **Б12** | Сделка | Атомарный `barter_commit@src/game/barter.h` (он же сдача «принеси» и оплата квеста) | ЧАСТИЧНО | **`З7б`**: частичные стопки (`uint16_t qty[64]`) без дюпа + деяние `kVerbTrade` (Раздел 3.2) |
| **Б13** | Диалог | Узлы `data/dialogues.csv`, вход `(глагол, объект)`, выбор самого узкого правила, `conversation` на `L8` | **НЕТ** | **`З8`**: снос `kConvOptions` и ~40 русских строк из C++, колонка портрета (Раздел 3.3) |
| **Б14** | Население этажа | Слоты-манекены `<модуль>_slots` + `MobBand` + теги `kRoomTagMobs`/`kRoomTagNpcs` | **НЕТ** | **`З11`** (стенд) + свод 4 копий сборки прибытия в `main.cpp` в одну дверь |
| **Б15** | Самосбор | Расписание `(seed, simTick)`, `data/samosbor.csv`, реакция `FloorSpec`, `GeomWriter::Samosbor`, укрытие-эффект | ЧАСТИЧНО | **`З9`** (Раздел 5.1) + единая выборка атома и дыхание (`S31`, Раздел 5.2) |
| **Б16** | Цикл забега | 4 точки автосейва (НЕ на смерти!), экран смерти → меню → продолжить | ЧАСТИЧНО | **`З10`** (Раздел 5.3) + решение коллизии F9 и уникальных ключей `Б20` |
| **Б17** | Макропоп (A-Life) | Пул `2^20` живёт холодными тиками `2^8 / 2^22`, фоновый опыт `live`/`travel`, бессмертие `NpcDesign` | ЧАСТИЧНО | **`З12`** + $O(\text{budget})$ курсор демографии (Раздел 6.3) |
| **Б18** | Экономика и лут | `value_rub`, одна выдача `loot_roll`, `data/loot_profiles.csv`, трофей = содержимое тела | ЧАСТИЧНО | **`З1в-1/2 ✓`**. Осталось: **`З1в-3`** (ящики и `cash_pct`) + **`З1г`** (починка крафта, Раздел 6.1) |
| **Б19** | ИИ-модуль (профессия) | Реестр код-модулей (номер у записи пула) — источник слагаемых одной суммы S13bis | ЧАСТИЧНО | **После `Д2`**: реестр модулей, снос 13 полиномов `score_intents`, 6 слагаемых `RoomRecord` (Раздел 6.4) |
| **Б20** | Процедурный предмет | `ItemId` u32 (`строка 16б + экземпляр 16б`), `ItemInstances` (`items.sav`), `NeedItem` (L5) | **ЕСТЬ (`З6г ✓`)** | Новые читатели поверх готовой формы: записки желаний (`З7`), деталь «починить» с тратой, моды |

---

### 1.3. Справочник `[CLOSED IN CODE на HEAD ecedd1e4]` — что УЖЕ построено и как этим пользоваться

За дни `a68a2492..ecedd1e4` в `main` легло столько реального кода, что главная опасность для нового агента — **пробовать спроектировать заново то, что уже работает**, или опираться на устаревшие заметки. Вот живые контракты, которые уже лежат на диске:

1. **Эффекты и величины тела (`З4 ✓`, закрывает Ш1/Д3 — `src/game/quantity.h`, `src/game/effect.h`, `data/effects.csv`):**
   - **Никакого 400-байтного кэша `ActorEffects`!** На теле живёт сверхлёгкий `struct EffectSlots { std::uint64_t until[kEffectCount] = {}; };` (`effect.h:12`, без декрементов — срок проверяется сравнением с `simTick`).
   - Величины — закрытый enum кода `Quantity@src/game/quantity.h` (`Speed`, `Spread`), операции `EffectOp` (`Pct`, `Root`).
   - Одна дверь записи `effect_apply(reg, e, id, tick)` и **одна дверь чтения со свёрткой на лету** `body_quantity(reg, e, q, tick)` — складывает доли `max(0, 1 + Σ pct)` из временных `EffectSlots` И стоячих эффектов перков `RpgStats::perks`. Работает на **любом** теле (игрок, житель, моб).
   - `status.*`, `Slowed`, `playerStatus` **снесены полностью** (`599117cd`).
2. **Перки и рост жителей (`З5 ✓`, `З6в ✓` — `src/game/rpg.h`, `src/game/growth.h`, `data/perks.csv`):**
   - `RpgStats@src/game/rpg.h:26` стал **28 Б** (`perks[4]` = 128 бит). Очки перков **не хранятся** — считаются как `level / kPerkEveryLevels - perks_taken` (`kPerkEveryLevels = 4`).
   - Вход защищён маской `PerkMask`: `take_perk(r, p, allowed)` и `pick_perk(r, seed, allowed)` не дадут обойти требование `requires` в `perks.csv`.
   - Трата очков у жителей вынесена в проход **`growth_step@src/game/growth.h` (ступень `L8`)** — вызывается в `main.cpp:3807` сразу после `deed_xp_step`, потому что оценка `requires` требует `cond_eval` (`L8`), а `deed_xp_step` живёт на `L7`.
3. **Условия и адреса объектов (`З6а/б/в ✓` — `src/game/object_ref.h`, `src/game/condition_atom.h`, `src/game/condition.h`, `data/conditions.csv`):**
   - `ObjectRef@src/game/object_ref.h:15` — **8 Б POD** (`ObjectKind { None, Item, Room, CtxItem }`, `int16_t floor`, `uint32_t id`).
   - `CondAtom@src/game/condition_atom.h:23` — **16 Б POD** (`CondAtomKind { None, Bag, Attr }`, `CondRole { Self }`, `negate`, `attr`, `n`, `ObjectRef obj`); строка `data/conditions.csv` держит до 4 атомов через И (`[!]вид:роль:объект:n`).
   - `cond_eval(const CondCtx&, CondId)` (`L8`) — чистая функция, ничего не хранит.
   - `inventory_count@src/game/inventory.h:66` — точный счёт конкретного `ItemId`; `inventory_count_of_row@inventory.h:76` — вопрос «есть ли предмет этой строки каталога вообще» (только для проверки условия `bag`, **никогда** для списания — иначе дюп!).
4. **Процедурный предмет — строка + экземпляр (`З6г-1/З6г-2 ✓` — `src/game/inventory.h`, `src/game/item_instance.h`, `src/game/item_need.h`):**
   - `ItemId` стал **`enum class : std::uint32_t`** (`item_row(id)` — низ 16 бит 1-based строка `items.csv`, `item_inst(id)` — верх 16 бит номер экземпляра; `0` = обычный предмет). `ItemSlot` = **8 Б** (в `pad_` зарезервирован байт под заряд линии Б!), `Inventory` = **512 Б**, провод клетки = **7 Б**.
   - `ItemInstances@src/game/item_instance.h:22` хранит `std::vector<ItemInstance>` (`12 Б`: `uint16_t row`, `ObjectRef bound`), кап `kItemInstanceCap = 0xFFFFu`, рождение через `item_born(t, parent, bound)`, чтение через `item_instance_of(t, id)` (проверяет родителя — поздний номер мягко деградирует в обычную строку).
   - Навес `NeedItem@src/game/item_need.h` (`L5`) хранит нужный `ItemId` прямо на сущности сейфа/двери (едет в `PropRecord` v17). Сейфы на этаже уже получают свои уникальные ключи в другом незапертом ящике этажа и сужаются строкой `own_item` (`bag:self:@item:1`).
5. **Время, Летопись и Генерация таблиц (`З1а/б/в-1/в-2 ✓`, `З2 ✓`, `З3 ✓`):**
   - `SaveState::simTick` едет в `run.sav` (v33+); окна `Acting` хранят тик начала, `ActingSnap` и перебазировка летописи удалены.
   - `Fact@src/game/chronicle.h:46` хранит `NpcHandle subject/object` (чеканится из `NpcRef`, а не пула, потому что смерть поднимает поколение раньше публикации деяния!); `handle_owns_row@npc_pool.h:136` отличает умершего (`†`) от переработанного слота («забытый #id»); `chronicle_recent` уже принимает `NpcHandle who` и `kVerbCount`.
   - `MobKind` генерируется из `mobs.csv`; счёт строк `items/craft/ranged/melee/speech` — в `*_count.h`; `loot_table.*` снесён, трофей моба идёт одной дверью `mob_trophy@src/game/loot.h` по `data/loot_profiles.csv`.
6. **Фракция игрока `Faction::Own` («Свои») и Прицел Ш2б (`23fd28cb` ✓ — `src/game/faction.h`, `src/game/look.h`):**
   - Шестая фракция **уже существует** и называется **`Faction::Own`** (`faction.h:16`, `kFactionCount = 6`, `kSocietyCount = 5`, `kRelFactionCount = 6`, `kMobVsFaction[5] = -100`). `rel_row@faction_relations.h:51` читает номер фракции без флага `is_player`! **Важное решение владельца:** «Своим» делает только старт новой игры; **вселение фракцию не меняет** (маскировка культистом работает!).
   - **`Aim@src/game/look.h:27`** (`16 Б` POD: `{ vec3 point; uint32_t tick; }`, `kAimFreshTicks = 8`) и единый глаз **`body_eye@src/game/embody.h`** уже работают в `look_step` (прицел старше хода!).
7. **Материя, Шов S16.3, Физика и Стенд (`edaceff1..c2b50fe8` ✓):**
   - **П4(а–г) + «Всё — материя»:** `lights.csv` + `prop_light` (L5), `interactables.csv` + `interactor` (L5), наполнение пропа `fill_kg` / `prop_fill_atoms`, `blast` в `transitions.csv` (продукт льётся после карва), урон материи по агрегату `medium_harm` + `armour_keep`, оболочка пропа бьётся ударом законом `carve_roll` (`c76e1ee3`), сгусток при срыве льёт кровь (`7f8d8493`). **`Charge` растворён** — `ChargeArmed` стал просто таймером фитиля `{atTick, source, channel}`.
   - **S16.3 Снимок шва:** скан пака по всему миру `run_pack_scan`, долг шва `kCntSeamOwe` (автомат ждёт шов, не теряя кванты на +Z/+X), догон `take_frozen_substeps()`, агрегаты на GPU `kMatDigestFlags`.
   - **Стенд:** `put_atom@src/world/matter_stamp.h`, `place_prop_at@src/game/prop_system.h:140` с кватернионом `PropPlace::q` (этаж v15), **выталкивание тела из тверди `a7dc7a0d`** (шесть точек коробки).
   - **Линия Б визуал (2в + И5а–г):** единый `prop.frag`, каталог мешей `mesh_catalog.h`, `silhouettes.csv`, `Renderable::mesh`, атлас `body_atlas.ktx2`, `look_rules.csv`, `faction_gamut.csv`.

---

### 1.4. Главные незакрытые блокеры ядра прямо сейчас (честная картина на `HEAD ecedd1e4`)

Если убрать всё уже построенное, до по-настоящему замкнутой, живой игры, в которую хочется провалиться на 100 часов, остались **10 конкретных узлов**:

1. **Желания-квесты и частичный бартер (`З7`, `Б11`+`Б12`)** — в игре нет ни одного квеста, нет записок-квестов, а бартер (`uint64_t` маска) не умеет отсыпать 5 патронов из пачки в 30.
2. **Диалог данными (`З8`, `Б13`)** — разговор зашит в C++ (`kConvOptions` + ~40 русских строк «ЗАДАНИЯ» в `conversation.cpp`), и сам модуль сидит на `L7`, откуда не может вызвать `cond_eval` (`L8`).
3. **Единая дверь действий и стреляющие жители (`Д1–Д6`, `Ш3/Ш6`, `Б7`)** — вооружённые жители до сих пор не стреляют (0 XP в прогоне!), ближний удар игрока пролетает сквозь жителя (`view<MobRef>`), 46 поведений мобов захардкожены в C++, заряд магазина висит на руке и пропадает при свёртке (`ItemSlot::pad_` пуст).
4. **Вещь на полу и в руке (`S32 П1→П2в`)** — предмет на полу всё ещё золотой куб (`spawn_pickup`), брошенная граната идёт отдельным `thrownPropId`, а оружие в руке не рисуется в `BodyParts` (фонарь всё ещё светит от литералов камеры).
5. **Самосбор-система и Дыхание (`З9`, `Б15`, `S31`)** — таймер самосбора в мс сбрасывается лифтом (`samosbor_enter_floor` в `main.cpp:2728,9450`), `playerSheltered = false` зашито в `main.cpp:4956`, Печать бьёт только камеру, щит гермы пускает добавление атомов, а замурованное тело не задыхается (нет единой выборки атома у части тела `S31`).
6. **Цикл забега (`З10`, `Б16`) и коллизия F9 с ключами `Б20`** — выход из игры теряет прогресс, при смерти вместо экрана и меню идёт тихое вселение, а откат `run.sav` при F9 без отката `floor_*.sav` способен навсегда стереть уникальный ключ от сейфа.
7. **Хвост шва S16.3, `door_crowd_step` (28% CPU!) и чистка `zone_nav` / `save.cpp`** — на этаже 4 закрытие снимка `med_apply` бьёт пачкой 9–11k страниц за 8–12 мс (кэш/TLB пула 1.5 ГБ); `door_crowd_step` делает два линейных скана всех дверей; в `zone_nav.h` висят отвергнутые 7 векторов `overflow*`, а `bake_zone_nav` теряет `cancel`; сохранение этажа каждый раз генерирует базовый `World` заново.
8. **Экономика ящиков (`З1в-3`), сломанный крафт (`З1г`) и Манекен этажа (`З11`, `Б14`)** — ящики всё ещё бросаются отдельным `roll_in_room`, изучение чертежей мертво с `ed0ef4d3` (214 из 443 рецептов заперты!), сборка прибытия скопирована в `main.cpp` 4 раза.
9. **Календарь `2^8/2^22`, Макропоп О3 (`З12`, `Б17`) и ИИ-модули профессий (`Б19`)** — макросим живёт по `daysPerTick=7` (год за 104 с) и крутит O(N) скан всего пула без фонового роста; у жителей нет ИИ-модулей профессий, а в `ai.cpp` всё ещё живут 13 старых полиномов `score_intents`.
10. **Остаток Лестницы S33 (`up=8, cycle=25, faction=14`), `CabinManifest` 2×2 лифта и распил `main.cpp`** — лифт перевозит только носителя камеры (оставляя попутчиков и груз на старом этаже), а `main.cpp` (9 676 строк) держит в одном теле ввод, сейв-I/O, лифт-машину, 4 копии входа на этаж и аудио-мост.

---

## 2. ЗАМЫКАНИЕ ЛЕСТНИЦЫ S33 (`up=8→0, faction=14→0, cycle=25→0`) И РАСПИЛ `main.cpp` ПО ЖИВЫМ ШВАМ

### 2.1. Где стоит Лестница на `HEAD ecedd1e4` (133 модуля)

Гейт `cmake -P tools/check_ladder.cmake` прямо сейчас показывает:
```text
GIGA_LADDER=PASS files=351 modules=133 wall=0 up=8 cycle=25 faction=14
```

Всё, что строилось по S34 (`effect`, `growth`, `condition`, `condition_atom`, `condition_table`, `effect_table`, `perk_table`, `object_ref`, `quantity`, `item_instance`, `item_need`, `*_count`), легло **с нулём новых нарушений** — число модулей выросло со 115 до 133, а долг ведомости `tools/ladder_ledger.txt` не сдвинулся ни на единицу. Это лучшее доказательство, что закон S33 работает как реальный конструктивный инструмент, а не бумажная формальность.

```mermaid
flowchart BT
    L0["L0 КАРКАС (floor_registry, fast_travel)"]
    L1["L1 МАТЕРИЯ (geom_writer)"]
    L2["L2 ПОЛЯ + ОБЪЯВЛЕНИЕ ЗОН (room, light_bake, light_vis_bake, flicker)"]
    L3["L3 ЯКОРЬ И ФИЗИКА (particles + src/sim)"]
    L4["L4 ПРОПЫ (prop_system, antourage)"]
    L5["L5 НАВЕСЫ (container, charge, door, focus, craft, prop_light, item_need, interactor)"]
    L6["L6 ЗОНЫ: ЖИЗНЬ (room_supply, zone_nav)"]
    L7["L7 ТЕЛА (42 модуля: action, effect, ai, combat, look, guide, perceive, place, serve...)"]
    L8["L8 ФРАКЦИИ И УСЛОВИЯ (faction_relations, witness, chronicle, condition, growth, rumour; + conversation в З8, wishes в З7)"]
    
    T["T ТАБЛИЦЫ (34 модуля: quantity, object_ref, condition_atom, *_table, *_count)"]
    B["B ШИНА (event_bus, noise, deed)"]
    K["K АНКЕТА (inventory, item_instance, rpg)"]
    P["P МАКРОПОП (npc_pool, macro_sim, population, loot_roll)"]
    M["M СБОРЩИК (floor_gen, floor_catalog, floor_seam, floor_dress, floor_window, floor_stream, rebake, floors/*)"]
    S["S ОБОЛОЧКА (save, console, keybind, gamepad, mask_churn + src/app)"]

    L0 --> L1 --> L2 --> L3 --> L4 --> L5 --> L6 --> L7 --> L8
    L7 -.->|"канал записи"| P
    L8 -.->|"канал записи"| P
    L8 --> M --> S
```

---

### 2.2. Построчный план снятия всех 8 `up` и всех 14 `faction` (привязка к реальным шагам)

Ни одно исключение не режется «ради красивой цифры» — каждое естественно отмирает вместе со своей фичей:

| # | Строка в `tools/ladder_ledger.txt` | Что тянет вверх | Как и когда срезаем по делу | Эффект |
|---|---|---|---|---|
| **U1** | `up src/game/container.cpp room_supply` (`L5→L6`) | Прямой вызов `supply_item_at` при изменении ящика | Публикуем факт `EventType::ItemTransferred` в шину `EventBus` (`B`); `room_supply_drain_step` (`L6`) дренирует его ДО `place_pick`. Бит-в-бит равенство с `rooms_supply_rebuild`. | `up: 8→7` |
| **U2** | `up src/game/prop_system.cpp room_supply` (`L4→L6`) | Прямой вызов `supply_prop_at` при срыве/гибели пропа | `PropDetached` уже летит в `EventBus`! Переводим оба конца на шину `B` → `room_supply_drain_step` (`L6`). | `up: 7→6` |
| **U3** | `up src/game/prop_system.cpp body_pose` (`L4→L7`) | В файле пропа лежат функции тел (`spawn_form_segments`, `carry_nearest_body`, `drop_carried`, `destroy_body_segments`) | Переносим их в `body_pose.{h,cpp}` (`L7`). `prop_system` (`L4`) становится чистой моделью пропа и **выходит из цикла**! | `up: 6→5`, `cycle: 25→24` |
| **U4** | `up src/game/room_supply.cpp loot` (`L6→L7`) | Компонент `Pickup` объявлен в `loot.h` (`L7`), а читает его запас комнаты (`L6`) | Уходит сам на шаге **S32 П1**: навес лежащей вещи `ItemDrop` живёт на ступени **`L5`** (`src/game/item_drop.h`). `container` и `room_supply` **выходят из цикла**! | `up: 5→4`, `cycle: 24→22` |
| **U5** | `up src/game/sight_probe.h faction_relations` (`L7→L8`) | Прибор читает константу `kFeudRadius` из `faction_relations.h` | Уходит в **Д2 / Ш3**: старая драка `faction_feud_step` и лицензия `npc_seeks_fight` / `kFeudRadius` сносятся целиком! | `up: 4→3` |
| **U6** | `up src/game/perceive.cpp faction_relations` (`L7→L8`) | `bodies_hostile` читает матрицу `FactionRelations` напрямую (`6` строк `faction`) | Уходит в **Д2 / Ш3** по S33 п.5 («число верха в носителе низа»): ступень `L8` обновляет плоский 8-байтный `HostilityMask` (`T` / `reg.ctx()` или колонка пула). `perceive` проверяет `(mask[fA] & (1u << fB)) != 0` за 1 инструкцию без `L8`! `faction_relations` **выходит из цикла**! | `up: 3→2`, `faction: 14→8`, `cycle: 22→21` |
| **U7** | `up src/game/macro_sim.cpp faction_relations` (`P→L8`) | Спящая `faction_affinity` читает матрицу (`8` строк `faction`) | В **З12** передаём в `MacroSim::step` плоский POD-срез `const MacroFactionMatrix*` (`int8_t cell[8][8]`, `P`/`T`), заполненный сверху из `FactionRelations`. | `up: 2→1`, **`faction: 8→0`** |
| **U8** | `up src/game/population.cpp floor_gen` (`P→M`) | `population.cpp` тянет `floor_ground_z` из сборщика | Передаём `groundZ` параметром из сборщика `floor_stream.cpp` (`M`) либо читаем из `FloorSpec` (`T`). | **`up: 1→0`** |

---

### 2.3. Разрыв внутреннего цикла ступени тел `L7` (`cycle: 21 → 0`, `ladder.md` §3 п.16)

После срезов `U1–U6` из 25 циклических модулей выходят все четыре «чужих» (`prop_system` L4, `container` L5, `room_supply` L6, `faction_relations` L8). Остаётся **ровно 21 модуль внутри `L7`** — и владелец уже сформулировал правильный внутренний порядок ступени тел (`NEXT_SESSION.md:249-252`, `ladder.md` §3 п.16):

> **Каноническая ось внутри `L7` (снизу вверх):**  
> **`L7a` Тело (тождество, `Dead`/`Corpse`, `kWorldActor`, физиология/эффекты) → `L7b` Восприятие (`perceive`, `sight_probe`, `look`, `prey`) → `L7c` Решение (`ai`, `place`, `hunt`, `patrol`, `wander`) → `L7d` Действие (бой `combat`, утоление `serve`, подбор `loot`, бросок, `barter`, `guide` ведение, `door_crowd`) → `L7e` Вид (`body_pose`, `appearance`, `speech`).**

*(Обратите внимание: `conversation` в шаге **З8** вообще уходит из `L7` на **`L8`**, потому что диалог обязан вызывать оценщик условий `cond_eval@condition.h` и видеть желания `Б11`!)*

**Мины, которые сегодня замыкают 21 модуль в один клубок, и как они режутся в 2 коммита (после согласования с Линией Б после её Ш3):**
1. **`body_id.h` `[NEW]` (`L7a`):** вынести `NpcRef`, `MobRef`, `Dead`, `Corpse`, `kWorldActor`, `entity_health`, `Decider`/`decider_of` и `kImpactFreeSpeed` в крошечный чистый заголовок без включений `L7`. Это сразу обрывает 15+ рёбер назад в `combat.h`, `embody.h`, `mob_spawn.h` и `ai.h` (включая ветку `CameraTag` в `look_step`, о которой писала Линия Б!).
2. **`damage_door` (`apply_damage` / `apply_heal`):** вынести чистую дверь изменения HP из гигантского `combat.cpp` в отдельный низкоуровневый лист `L7a` (`damage.h` или рядом с `effect.h`). Тогда `needs`, `impact`, `samosbor`, `serve` перестают включать `combat.h`! *(Старый `monster_traits.*` уже снесён `57f2eec9`.)*
3. **Ребро `combat → ai/place/wander/patrol`:** `finalize_deaths` не лезет руками в планы ИИ — оно ставит `Dead` и кидает `NpcDied`/`Deed` в `EventBus`. Все проходы ИИ уже фильтруют `!any_of<Dead, Corpse>`.
4. **Пары `samosbor ↔ mob_spawn` и `place ↔ serve`:** `samosbor` вызывает `mob_spawn` (а не наоборот — скаляр интенсивности передаётся аргументом); `place` и `serve` проверяют занятость напрямую через `Acting@src/game/action.h`, который лежит ниже обоих.

Результат: **`GIGA_LADDER=PASS wall=0 up=0 cycle=0 faction=0`** — ведомость пуста и превращается в автоматический бетонный забор на каждый будущий коммит.

---

### 2.4. Инкрементальный распил `src/app/main.cpp` (9 676 строк — запрет снят 2026-12-02!)

Владелец 2026-12-02 **официально снял ошибочный запрет на рефакторинг** (`AGENTS.md`, `problems.md §90`, `master-plans-audit-2026-12-01.md` п.12): распил `src/app/main.cpp` по реальным швам разрешён **инкрементально, с зелёным `ctest` на каждом шаге и без бессмысленных строковых храповиков**.

Почему это прямо сейчас экономит дни работы (а не просто «наводит красоту»):
- Сегодня в `main.cpp` **сборка прибытия на этаж скопирована 4 раза** (`arrive_head` / `arrive_after_ride` / `shotRide` / `load_run`) — любая новая система (`З11` слоты манекена, `З9` расписание самосбора, `З7` желания) вынуждает править 4 похожих блока и ловить рассинхрон на F9!
- Там же замурованы десятки `static`-переменных внутри `int main()`, которые ломают сброс состояния при «Новой игре» и «В главное меню» (`З10`).

**6 реальных швов выноса в `src/app/` (каждый — свободные функции над плоским POD `AppState`/`FrameIntents`, никаких God-классов с методами и `virtual`!):**

| Шов | Новый модуль `src/app/` `[NEW]` | Что переезжает из `main.cpp` | Практическая польза сразу |
|---|---|---|---|
| **M1** | `save_io.{h,cpp}` | Пути слотов, `write_run`/`read_run`, `write_items`/`read_items` (`items.sav`), фоновая запись `floor_*.sav` + переиспользуемый `baselineScratch` | Разблокирует **З10** (4 точки автосейва + чистый выход) и убирает хитч F5 (перегенерация baseline `World`) |
| **M2** | `floor_arrival.{h,cpp}` | **Единая дверь сборки прибытия** вместо 4 копий (`arrive_refresh`, `arrive_upload`, `rooms_declare`, `stamp_shield_programs`, `add_body`) | Разблокирует **З11** (слоты манекена), чинит расхождения `load_run` vs `ride_elevator` vs `--shot` |
| **M3** | `lift_machine.{h,cpp}` | Автомат `LiftRide` (`Idle/Prebuilding/WaitFresh/Stalled`), `start_lift_ride`, `step_lift_ride`, стыковка с `CabinManifest` | Убирает дубль `shotRide`, даёт чистое место под проезд попутчиков и груза 2×2 |
| **M4** | `audio_bridge.{h,cpp}` | Дренаж `EventBus`/`NoiseField`/`NetworkField` (`src/game/network.h`; прежний `PowerGridState` снесён `6e359f3c`) в `AudioSystem` | Чисто подключает 4 мёртвых голоса (`MonsterGrowl`, `ElectricSpark`, `ItemPickup`, `MeleeHit`), `set_grid_intensity` и приглушение через `SoundField` без нарушения стены `game → audio` |
| **M5** | `ui_screens.{h,cpp}` | Главное меню, меню паузы с кнопкой «В главное меню», экран смерти (`З10`), журнал желаний `(J)` (`З7`), панель диалога узлов (`З8`) | Вынимает весь ImGui-поток экранов из главного цикла; обнуляет `static`-залипания между забегами |
| **M6** | `sim_loop.{h,cpp}` | Тело фиксированного подшага 125 Гц (`step_sim_tick`) с явным `SimCtx&` | Делает порядок проходов (`samosbor → perceive → ai → combat → physics → finalize_deaths → witness → deed_xp → growth`) читаемым на одном экране! |

**Золотое правило распила:** один коммит = перенос ОДНОГО шва без смешивания с новой логикой; только после зелёного `ctest` и совпадения `--shot` в этот чистый файл ложится новая фича.

---

## 3. КРИТИЧЕСКИЙ ПУТЬ S34: ЖЕЛАНИЯ-КВЕСТЫ (`З7`, `Б11`+`Б12`) И ДИАЛОГ УЗЛАМИ (`З8`, `Б13`)

> **Почему это сейчас главный приоритет ядра (`NEXT_SESSION.md:47`):**  
> У нас уже есть 128³ мир, живая толпа с анкетами и перками, летопись с хэндлами, оценщик условий `cond_eval` и уникальные процедурные предметы `ItemInstances`. Но игрок всё ещё не может **взять поручение у раненого соседа, найти записку-наводку на трупе или отсыпать в торге ровно 3 бинта из стопки**. Замыкание **`З7` + `З8`** превращает технодемку систем в полноценную RPG-песочницу, где сюжетные цепочки и процедурные подряды складываются **строками CSV без единой правки C++**.

---

### 3.1. `З7` — Желания-квесты (`Б11`), `quests.csv`, записки-экземпляры (`Б20`) и `NpcDesign`

#### Зачем именно «желания без прогресса», а не старая квест-машина
В 2026-11-08 старые `quest.h`/`contract.h` сожгли не просто так: они держали собственный счётчик «собрано 2 из 3» и втихую воровали предметы из рюкзака при проверке (`bugs.md` «инвентарь пустеет»). Вместо второй памяти мира владелец утвердил **гибрид с перевесом на состояние (`core-closure.md` §Б11)**:
- **У желания нет поля `progress` и нет стадий.** Хранится только сама **договорённость** (кто хочет, чего хочет, кто взялся, когда выдано, что обещано в награду). Выполнено ли оно — каждый раз честно отвечает `cond_eval@src/game/condition.h` в момент вопроса.
- **Почему отдельная плоская таблица мира, а не колонка `NpcPool`?** Слоты пула перерабатываются (`set_recycling(true)`). Если заказчик погиб и его слот переродился в нового жильца, колонка пула стёрла бы желание. А закон сюжета (`plot-spine.md` §4) требует: **у каждого шага есть выход при смерти любого участника** (награда у трупа, сдача наследнику, авто-закрытие или провал).
- **Носитель — только точка входа, не хранилище:** живой заказчик, записка в кармане трупа (экземпляр `Б20`!), терминал/доска объявлений — всё это разные двери диалога, указывающие на **одну и ту же строку `WishId`** в мировой таблице. Прочитал записку или поговорил → стал исполнителем (`assignee`). Умер исполнитель → `assignee` сбрасывается в `kInvalidHandle`, желание снова открыто для мира (или другого жителя в будущем).
- **Журнал `(J)`** ничего своего не хранит: это просто отфильтрованный список строк мировой таблицы, где `assignee == playerHandle`.

#### Расширение существующих `ObjectRef` (`Б3`), `CondAtom` (`Б10`), `Chronicle` (`Б9`) и `NpcFlag` (`P`)

Чтобы `cond_eval` умел судить не только «ключ в сумке» и «ловкость ≥ 2», расширяем уже построенные в `З6` формы ровно на те роды/атомы, у которых в `З7` появляется живой читатель (нулевых «запасов впрок» не заводим!):

```cpp
// [MODIFY] src/game/object_ref.h (ступень T — размер 8 Б сохраняется!)
enum class ObjectKind : std::uint8_t {
    None = 0,
    Item,       // уже есть: id = item_bits(ItemId)
    Room,       // уже есть: floor + RoomId
    CtxItem,    // уже есть: @item из CondCtx
    Npc,        // [NEW З7]: id = NpcHandle (хэндл с поколением!)
    Mob,        // [NEW З7]: id = MobKind (для «убей/очисти»)
    Faction,    // [NEW З7]: id = static_cast<uint32_t>(Faction)
    Floor,      // [NEW З7]: floor = метка этажа
    Wish,       // [NEW З7]: id = WishId (привязка записки Б20 к желанию!)
    Count
};
// sizeof(ObjectRef) остаётся РОВНО 8 Б!

// [MODIFY] src/game/condition_atom.h (ступень T — размер 16 Б сохраняется!)
enum class CondAtomKind : std::uint8_t {
    None = 0,
    Bag,        // уже есть: вещь в сумке (для Item — exact или row, см. ниже)
    Attr,       // уже есть: атрибут >= n
    Alive,      // [NEW З7]: роль жива (handle_valid) — `!alive:target` = «убит»!
    InRoom,     // [NEW З7]: роль в комнате с тегом / конкретной RoomId
    OnFloor,    // [NEW З7]: роль на этаже floor
    Level,      // [NEW З7]: уровень листа >= n
    Perk,       // [NEW З7]: has_perk(role, PerkId)
    FactionRel, // [NEW З7]: отношение(role, obj.Faction) >= n
    RoomClear,  // [NEW З7]: в целевой комнате (этаж+RoomId) 0 живых мобов
    FactSince,  // [NEW З7]: в Chronicle есть факт(verb, subject=role, sinceSeq)
    Count
};

enum class CondRole : std::uint8_t {
    Self = 0,   // открывающий / исполнитель / игрок
    Partner,    // [NEW З7/З8]: собеседник в диалоге
    Giver,      // [NEW З7]: заказчик желания (NpcHandle)
    Target,     // [NEW З7]: цель желания (из Wish::target)
    Count
};
```

> **Ловушка с `NpcDesign` (`src/game/npc_pool.h:84`):**  
> Бит `1u << 2` в `NpcFlag` сегодня **свободен** (`NpcAlive=1<<0`, `NpcEmbodied=1<<1`, `NpcPlayer=1<<3`). Возвращаем **`NpcDesign = 1u << 2`** ровно туда — **+0 байт на миллион записей**! В `macro_sim.cpp` старость и фоновая смерть пропускают записи с `pool.is_design(id)` (убить сюжетного NPC можно честно в живом бою на этаже, но фоновая статистика его не сотрёт).

> **Ловушка с `Chronicle::chronicle_recent` (`src/game/chronicle.h:132`):**  
> Для квеста «сделай на глазах у свидетелей ПОСЛЕ того как взялся» добавляем в `chronicle_recent` **один необязательный параметр** `std::uint32_t sinceSeq = 0` (не четвёртый запрос S21.4!). Прошлые факты с `f.seq < sinceSeq` пропускаются — нельзя сдать «убей публично» прошлым вчерашним убийством.

#### POD-таблица желаний мира (`[NEW] src/game/wish.h`, ступень `L8`)

```cpp
// [NEW] src/game/wish.h (ступень L8 — читает cond_eval, Chronicle, NpcPool)
#pragma once
#include <cstdint>
#include "core/po2.h"
#include "core/row_law.h"
#include "game/inventory.h"
#include "game/npc_pool.h"
#include "game/object_ref.h"
#include "game/quest_table.h" // [NEW] QuestId, QuestDef, QuestDeathPolicy (T)

namespace giga::game {

using WishId = std::uint16_t;
inline constexpr WishId kInvalidWish = 0xFFFFu;

// Ёмкость выведена: до ~100 активных этажей × 2–4 желания + запас на сюжетные цепочки
inline constexpr std::uint32_t kWorldWishCap = 512u;

enum class WishState : std::uint8_t {
    Free = 0,    // пустой слот
    Open,        // ждёт исполнителя (висит у заказчика / в записке / на доске)
    Taken,       // есть живой исполнитель (assignee)
    Done,        // закрыто успешно (хранится для next-цепочек или освобождается)
    Failed,      // провалено (истёк срок или политика смерти заказчика)
};

// Ровно 48 Б: ноль «прогресса», только договорённость + sinceSeq для фактов летописи
struct Wish {
    std::uint64_t issuedTick = 0;            //  0: simTick выдачи (срок = issuedTick + durTicks)
    NpcHandle     giver      = kInvalidHandle; //  8: заказчик (с поколением!)
    NpcHandle     assignee   = kInvalidHandle; // 12: кто взялся (kInvalidHandle = никто)
    ObjectRef     target{};                  // 16: цель (Item / Npc / Room / Mob)
    ItemId        rewardItem = kInvalidItem; // 24: обещанный предмет (или kInvalidItem)
    std::uint32_t sinceSeq   = 0;            // 28: Chronicle::filed() в момент взятия
    std::int32_t  rewardRub  = 0;            // 32: обещанные рубли (списываются из кармана заказчика!)
    std::uint16_t targetQty  = 0;            // 36: сколько штук (для «принеси N»)
    QuestId       questId    = 0;            // 38: строка data/quests.csv
    std::uint16_t gen        = 0;            // 40: поколение слота (ловит протухшие записки Б20!)
    WishState     state      = WishState::Free; // 42
    std::uint8_t  flags      = 0;            // 43: бит 0 = procedural, бит 1 = paid
    std::uint32_t pad_       = 0;            // 44
};

class WorldWishes {
public:
    Wish rows[kWorldWishCap]{};
    std::uint16_t activeCount = 0;

    WishId create(QuestId qid, NpcHandle giver, const ObjectRef& target,
                  std::uint16_t qty, std::int32_t rewardRub, ItemId rewardItem,
                  std::uint64_t simTick, std::uint32_t chronSeq);
    bool take(WishId id, NpcHandle who, std::uint32_t chronSeq);
    void release_dead_assignees(const NpcPool& pool);
};

// Чистая проверка статуса желания в момент вопроса через cond_eval (L8)
enum class WishEval : std::uint8_t { Active = 0, ReadyToTurnIn, Failed };
WishEval wish_eval(const WorldWishes& wishes, WishId id, const CondCtx& ctx,
                   std::uint64_t simTick);

// Первая живая процедурная закладка: рождает желание «принеси» прямо из UrgentNeed (conversation.cpp)
WishId wish_from_urgent_need(WorldWishes& wishes, const NpcPool& pool,
                             NpcId partner, std::uint64_t simTick,
                             std::uint32_t chronSeq);

} // namespace giga::game
GIGA_ROW_BYTES(giga::game::Wish, 48);
GIGA_PO2(giga::game::kWorldWishCap);
```

#### Как записка-квест ложится на `Б20` без новой системы
Никакого `NoteComponent` и отдельной таблицы записок! В `data/items.csv` есть строка-родитель `note` (вес спавна 0, как у `key`). Когда модуль этажа или событие рождает записку к желанию `wid`:
```cpp
ObjectRef ref{ObjectKind::Wish, /*floor=*/floorNum, /*id=*/wid};
ItemId noteItem = item_born(itemInstances, kItemNote, ref);
```
Всё! Записка едет через `Inventory`, `Container`, труп, `spawn_pickup`, `items.sav` и `barter_commit` **как обычный предмет `ItemId`**. Игрок открывает её («Использовать» / диалог с предметом `З8`) → `item_instance_of` отдаёт `ObjectKind::Wish` + `wid` → `wishes.take(wid, playerHandle, chron.filed())` → желание появилось в Журнале `(J)`!

#### Схема `data/quests.csv` (`[NEW]`, `tools/gen_quest_table.py`, ступень `T`)
Минимальные живые колонки (никаких мёртвых колонок без читателя!):
`id,name,ok_cond,fail_cond,on_giver_death,reward_xp,next,dur_tacts,note`
- `on_giver_death`: `auto_close` (по умолчанию — «без сдачи», цель выполнена и награда/опыт упали сразу или лежат в трупе), `fail` (провал при гибели заказчика), `heir` (сдать любому живому той же фракции на этаже).
- **Первая живая строка на закладке:** `urgent_fetch` («Срочная нужда») — слоты `target` (бинт/вода/еда/патроны под ствол из `probe_partner@conversation.cpp`), `targetQty`, `rewardRub` (честно ограничен реальными рублями заказчика!) заполняет `wish_from_urgent_need`. Как только игрок передаёт нужную вещь в `barter_commit`, условие `ok_cond` (`bag:giver:@item:n`) становится истинным и желание закрывается **тем же актом сделки**!

> **Критическая ловушка `З7` — защита от «забрал награду, а товар не отдал»:**  
> Для желания «принеси» сдача — **не кнопка «выдать деньги из воздуха»**, а **одна транзакция с реальным инвентарём заказчика** (`barter_commit` или атомарный `wish_turn_in`, списывающий `rewardRub`/`rewardItem` из `pool.inventory(giver)` и перекладывающий `targetQty` в `pool.inventory(giver)`). Если у заказчика нет рублей в сумке (пропил или обобрали) — он честно говорит это в диалоге и может расплатиться вещами из сумки.

---

### 3.2. `З7б` — Бартер частичных стопок (`Б12`) и деяние сделки (`Б9`)

Сегодня `barter_preview`/`barter_commit@src/game/barter.h:31-39` принимают две 64-битные маски `ownMarks`/`theirMarks`. На живой игре это сразу боль: у тебя пачка 60 патронов 7.62, а нужно продать 15 или отдать 2 бинта по желанию — приходится отдавать всю стопку.

```cpp
// [MODIFY] src/game/barter.h (ступень L7; без аллокаций, без float в рублях)
struct BarterOffer {
    std::uint16_t qty[kInvSlots] = {}; // 64 × 2 Б = 128 Б; 0 = слот не участвует

    void clear() { for (auto& q : qty) q = 0; }
    bool any() const {
        for (auto q : qty) if (q > 0) return true;
        return false;
    }
    static BarterOffer from_mask(const Inventory& inv, std::uint64_t mask) {
        BarterOffer o{};
        for (int i = 0; i < kInvSlots; ++i)
            if (((mask >> i) & 1u) != 0 && inv.slots[i].count > 0)
                o.qty[i] = inv.slots[i].count;
        return o;
    }
};
GIGA_ROW_BYTES(giga::game::BarterOffer, 128);
```

**Четыре реальные мины, которые кодер обязан обойти в `barter.cpp`:**
1. **Защита от дюпа частичной стопки:** всегда зажимать `const uint16_t q = std::min(offer.qty[i], slot.count);` и снимать ровно `q` с сохранением `slot.condition` и `slot.pad_` (заряд!).
2. **Уникальные экземпляры `Б20` (`item_inst(slot.item) != 0`):** ключ № 7 или записка квеста в сумке не складываются со строкой каталога и списываются **только по полному 32-битному `ItemId`**, никогда через `inventory_count_of_row`!
3. **Защита надетого слота:** если слот указан в `Equipped` и `q >= slot.count` → `equippedBlocked = true`; если у игрока в слоте 3 гранаты и он продаёт 1 (`q < slot.count`), сделка законно проходит.
4. **Деяние сделки `kVerbTrade` (`Б9`):** при успешном `barter_commit` с ненулевым товарооборотом публикуется `deed_publish(..., kVerbTrade, ...)`. В `data/verbs.csv` у `trade` цена опыта **`xp = 0`** (`verbs-xp.md` — награда торговли деньги, не фарм опыта перекидыванием рубля!), но факт сделки виден миру и может закрывать желания `Б11`!

UX в `src/render/inventory_ui.h`: **ЛКМ = `+1`**, **ПКМ = `-1`**, **Shift+ЛКМ = вся стопка**, **Ctrl+ЛКМ = половина**, **Колесо мыши = `±1` / `±10`** (ноль всплывающих модалок!).

---

### 3.3. `З8` — Диалог узлами (`Б13`), `dialogues.csv` и переезд `conversation` на `L8`

Откройте `src/game/conversation.cpp:118-269`: там прямо сейчас зашиты **~40 русских строк про «бинт», «флягу» и «подряды»** плюс статический массив указателей на функции `kConvOptions[]` (`talk/quest/trade/teller/dice/leave`). К тому же `conversation` сидит на ступени **`L7`**, откуда по закону Лестницы S33 **запрещено вызывать `cond_eval` (`L8`) и читать `WorldWishes` (`L8`)**!

**Что делает `З8` (закрывая форму `Б13` и снося всё легаси C++ тем же коммитом):**
1. **Переезд `conversation` с `L7` на `L8`** в `tools/ladder_rungs.txt` (никто в `L7` не включает `conversation.h` — проверено, это чисто верхний диалоговый слой!).
2. **Таблица `data/dialogues.csv` `[NEW]`** + генератор `tools/gen_dialogue_table.py` → `src/game/dialogue_table.{h,cpp}` (`T`):
   - Колонки узла: `id,entry_verb,match_kind,match_id,cond,portrait,text,opt1..opt4`
   - Каждый из до 4 ответов `optK` кодируется компактно: `метка|условие|исход` (например: `Взяться|!has_wish|take_wish`, `Торг||barter`, `Кости|has_dice|dice`, `Дальше|agile|node:secret_pass`, `Уйти||close`).
   - Исходы (`DialogueOutcome`, закрытый enum `T`): `GotoNode`, `StartAction` (строка `actions.csv`!), `OpenBarter`, `OpenTeller`, `OpenDice`, `TakeWish`, `TurnInWish`, `SpeakAmbient` (берёт живую фразу из `speech_lines.csv`), `Close`.
3. **Алгоритм входа — «самое узкое истинное правило» (образец timaert M-555):**
   - Вход всегда задаётся парой **`(глагол, объект)`**: поговорить с NPC, прочитать записку-предмет (`note`), открыть доску объявлений/терминал.
   - У каждого входного узла вычисляется **вес специфичности**:
     - Конкретный `NpcId`/сюжетный слот = **4**
     - Конкретная строка предмета/навеса (`note`, `safe_terminal`) = **3**
     - ИИ-модуль/профессия (`Б19`) = **2**
     - Фракция (`Citizens..Own`) = **1**
     - Общий fallback (`*`) = **0**
   - Проходим входные узлы с подходящим `entry_verb`, отбираем те, где `match` совпал И `cond_eval(ctx, node.cond) == true`, берём **максимальную специфичность** (при равенстве — первый в CSV).
   - **Взаимодействие = частный случай диалога:** если у выбранного узла ровно 1 доступный ответ с мгновенным исходом и пустым текстом — он исполняется сразу без лишнего клика.
4. **Портреты (`NEXT_SESSION.md:328-331`):** колонка `portrait` называет имя картинки из кропнутых спрайтов художника ГигаХруща 1 (13 спрайтов с открытыми лицами; **`WORKER69` (NSFW) НЕ включать без отдельного слова владельца!**). В коде C++ — **ноль имён файлов портретов**.
5. **Снос легаси в том же коммите:** `kConvOptions[]`, `faction_urgent_line` и весь 150-строчный `switch (p.faction)` из `conversation.cpp` **удаляются целиком**. Меню «Разговор / Задание / Торг / Касса / Кости / Уйти» становится строками `data/dialogues.csv`. `data/speech_lines.csv` при этом остаётся жить как генератор фоновых реплик (и вызывается исходом `SpeakAmbient`).

---

## 4. ДЕЙСТВИЕ = СПОСОБНОСТЬ (`Д1–Д6`, `Б7`), ШУТЕР (`Ш3/Ш6`), ЗАРЯД В `ItemSlot::pad_` И ВЕЩЬ-ПРОП (`S32 П1→П2в`)

### 4.1. Одна таблица способностей `data/actions.csv` (`Д1–Д6`, Линия Б, `Б7`)

Владелец 2026-12-02 дал прямой фокус Линии Б (`effects.md` §«Действие = способность»): **пси, стрельба, удар, лечение, сидеть на диване, плюнуть паутиной, ослепить вспышкой — это НЕ шесть разных систем, а строки ОДНОЙ таблицы `data/actions.csv`**. Носитель (моб, ствол, предмет, перк, навес мебели) просто называет имена своих строк.

*(Напоминание: **`Д3` = `Ш1` (`effects.csv`, `EffectSlots`, `body_quantity`) УЖЕ ЗАКРЫТ в `З4`** (`599117cd`)! Не перепроектировать его заново — опираться напрямую на `effect_apply` и `body_quantity@src/game/effect.h`!)*

#### `Д1` — Единая дверь начала действия (`act_begin`)
Сегодня дверь *времени* одна (`acting_begin@src/game/action.h`), а двери *действия* нет: 6 разных функций (`ranged_step`, `player_throw_step`, `player_melee_step`, `mob_attack_step`, `mob_spawn`, `serve_start`) сами решают, в какой слот класть окно, откуда брать длительность, когда контактный кадр и какой глагол `verbs.csv` публиковать.

**Что меняется в `data/actions.csv` и `src/game/action.{h,cpp}` `[MODIFY]`:**
- Новые колонки `data/actions.csv`: `slot` (`HandL/HandR/Body`), `delivery` (`Contact/Projectile/Self/Aura/Gaze/Flow`), `contact_e3` (доля окна до контактного кадра, 0 = мгновенно), `cost_stat` (`none/ammo/water/psi/item`), `cost_val`, `effects` (до 3 имён строк `effects.csv`), `deed_verb` (имя строки `verbs.csv`, например `shoot`/`swing` → `strike`!), `pose` (имя позы/гнезда).
- **Единая дверь `bool act_begin(const ActRequest& req)`:** берёт `(body, actionId, carrier, target, simTick)` → выводит длительность (из строки или из носителя-оружия × `body_quantity`), проверяет цену (`cost_stat`), открывает окно `Acting` и при наступлении контактного кадра сама публикует `deed_publish(..., def.deedVerb, ...)`.
- На шаге **Д1** поведение остаётся **бит-в-бит** прежним — 6 стартёров просто сводятся к вызову `act_begin`.

#### `Д2` = `Ш3 + Ш1` — Жители реально стреляют, бьются и копят опыт (`Faction::Own` + `HostilityMask` + `LastAttacker`)

На `HEAD ecedd1e4` два больших куска уже готовы: **`Faction::Own = 5` (`23fd28cb`)** и **`Aim@src/game/look.h` + `body_eye@src/game/embody.h` (Ш2б)**! Вот чего конкретно не хватает, чтобы на Хрущах и Блейме наконец вспыхнули честные перестрелки и жители начали набирать уровни:

1. **Фикс бага `p.armed` (`NEXT_SESSION.md:304`):** сегодня `perceive`/`ai` считает тело вооружённым, даже если в сумке лежит ствол **с нулём патронов**. В итоге житель идёт в бой с пустой трубой вместо того, чтобы взять нож или убежать. Починить проверку: «вооружён огнестрелом» ⟺ есть ствол И `(маг > 0 || патронов в сумке > 0)`.
2. **Срез `U5` и `U6` (`faction: 14 → 8`) через `HostilityMask` поверх живой `Faction::Own`:**
   - Вводим крошечный 8-байтный POD **`HostilityMask`** (`[NEW] src/game/hostility_mask.h`, ступень **`T`**): `std::uint8_t rowMask[8] = {};`, где бит `b` в `rowMask[a]` равен `1` ⟺ `FactionRelations::hostile(a, b)`.
   - Ступень `L8` (`faction_relations.cpp`) обновляет `HostilityMask` при `reset`, `add_mutual` и `load_run` (и кладёт в `reg.ctx()`).
   - `perceive.cpp` (`L7`) больше НЕ включает `faction_relations.h`: проверяет враждебность за 1 такт `(mask.rowMask[fA] & (1u << fB)) != 0` ИЛИ по личному слоту **`LastAttacker`** (`[NEW]`, CANON S27.17 п.4 — 1 слот на теле `{Entity who; uint64_t tick;}`: пишется `apply_damage`, гаснет со сменой этажа, свидетели не заражаются!).
   - **Найм и предательство в `Faction::Own`:** через диалог `З8` + сделку `Б12` (или спасение лечением `kVerbHeal`) житель меняет фракцию на `Faction::Own` (`pool.set_faction(ally, Faction::Own)`) — и с нулём спецкода прикрывает тебя огнём! Дружественный удар вешает `LastAttacker` и выбивает напарника обратно в исходную фракцию. *(Помним правило владельца: вселение `embody` фракцию НЕ меняет!)*
3. **Пересмотр рангов `SteerRank@src/game/guide.h` (мина `uint8_t quitRanks`!):**
   - **Осторожно, реальная мина:** в `SteerRank` вместе с `None` уже **8 значений**, а маска отказов `SteerProgress::quitRanks` — `uint8_t` (ровно 8 бит)! Поэтому боевой ранг НЕ добавляется 9-м значением — он **заменяет/переименовывает `Feud`** и ставится **выше `Errand`/`Patrol`, но ниже `Flee`** (ответ владельца 2026-12-02: «Ранг боя выше дел — да»).
4. **Решатель боя и стрельба (`ai_combat_step`, `L7`):**
   - Кто стреляет — **ВСЕ, у кого есть ствол с патронами** (ответ владельца 2026-12-02: «Фракции — как в Сталкере: мирные тоже отстреливаются от врагов, запрета в коде не заводить!»).
   - Если `perceive` видит врага + есть линия огня (`sub_march@world/los.h`, стаггер 4–8 тиков только для бойцов с кандидатом!) + нет союзника в конусе перед стволом (`dot > 0.96 && distAlly < distFoe`, иначе боковой стрейф!) → решатель пишет `Aim{foeCenter, simTick}` и `HandTrigger` → существующая `ranged_step` стреляет честно с отдачей, трассером, шумом и расходом патронов!
   - Нет патронов → достаёт ближнее оружие и идёт в **`swing` через `Д1`**; безоружный или при низком HP → `Flee`.
   - **Снос в том же коммите:** `faction_feud_step`, `npc_seeks_fight`, `kFeudRadius`, `kFeudShare` сносятся целиком!
   - **Живой пруф `Д2`:** `--shot` на Блейме и Хрущах печатает `[smert]` по причинам, выстрелы и попадания в минуту, время до первого выстрела, и впервые в истории проекта **`[rpg] нажили опыт K > 0`** у жителей!

#### Заряд экземпляра в `ItemSlot::pad_` (`src/game/inventory.h:33`, `core-closure.md` §2 «попутно»)
Откройте `src/game/inventory.h:28-35`: после перехода `ItemId` на `u32` клетка `ItemSlot` имеет 8-й свободный байт `std::uint8_t pad_ = 0;`. Сегодня патроны в магазине живут на компоненте руки `GunHand` — свернулся житель на выходе с этажа (`fold_back`), продал ствол в бартере или выронил его при смерти → заряженный магазин испарился!
- Переименовываем `ItemSlot::pad_` → **`std::uint8_t charge = 0;`** (оставляя `sizeof(ItemSlot) == 8`, провод клетки `kItemSlotWire`: `7 → 8 Б`, `kSaveVersion` +1).
- Для огнестрела `charge` хранит `0..255` патронов в магазине, для фонарика — `0..255` остатка батареи. Магазин и батарея автоматически переживают переезд, `fold_back`, бартер, ящик и выпадение на пол в `П2в`!

#### `Д4` (= `Ш6`), `Д5` и `Д6` — Единый удар, спецмеханики мобов и Пси/Лечение/Сидеть
1. **`Д4` (Доставка колонкой + `Ш6` удар по любому телу):**
   - `player_melee_step@src/game/combat.cpp` сегодня сканирует только `view<MobRef>` — кулак игрока насквозь пролетает через жителя и долбит стену за ним! Переводим на общую дверь `melee_step` для ЛЮБОГО тела (`NpcRef` + `MobRef`), публикуя `kVerbStrike` из строки `swing` в `actions.csv`.
   - Мобий выстрел (`mob_attack_step`) переводится на ту же доставку `Projectile`, что и жительский выстрел; у строки `data/mobs.csv` появляется колонка `actions` по имени.
2. **`Д5` (Спецмеханики мобов строками — обнуление `GIGA_CONTENT_WALL`!):**
   - Сегодня `GIGA_CONTENT_WALL ledger=5 names_in_code=6` держит 5 веток по виду моба в `main.cpp` (аура споровика, вспышка лампоглаза, реген в воде и др.), а `mob_behaviour.h` хранит **21 мёртвое поведение без единой строки кода**.
   - Переводим живые спецмеханики (паутина, вспышка, рывок, упор в стену, реген в воде как поле-эффект `Ш4`) в строки `actions.csv` / `effects.csv`, работающие на **любое тело**; числа дистанций переносим в `mobs.csv`; **21 мёртвое значение `MobBehaviour` сносим**, ведомость `content_ledger` обнуляется до `0`!
3. **`Д6` (Новые строки способностей):**
   - **Лечение (`heal`):** аптечка и бинт идут окном `serve_start` + `actions.csv` → поток эффекта HP+ / снятия кровотечения; `use_best_heal` / `use_heal_item` сносятся. Раненый житель сам достаёт бинт и перевязывается!
   - **Сидеть (`sit`):** навес дивана/стула (`pose_node=seat` уже лежит в `data/interactables.csv:19`!) запускает строку-поток с позой.
   - **Пси (`psi_*`):** 20 пси-предметов в `items.csv` называют свои строки `actions.csv` с `cost_stat=psi` — вместо удара кулаком они реально применяют пси-эффекты, и `RpgStats::psi` впервые становится живым боевым ресурсом!

---

### 4.2. S32 «Вещь и навес» (`П1 → П2 → П2б → П2в`, Линия А+Б)

Стенд уже снял главный блокер `П1`: **`place_prop_at@src/game/prop_system.h:140` (с кватернионом, этаж v15) и `Renderable::mesh` (`6fc4d104`) УЖЕ в `main`!** Вторую функцию постановки пропа не заводить.

1. **`П1` — Лежащая вещь = проп своей строки (`U4` уходит сам!):**
   - В `data/items.csv` добавляется колонка `prop` (имя строки из `data/props.csv`; много предметов могут ссылаться на один проп — 8 разных ключей от сейфов используют один проп `key`!).
   - Создаём крошечный навес **`[NEW] src/game/item_drop.h`** (ступень **`L5`**, `8 Б` POD: `{ ItemId item; uint16_t count; uint8_t condition; uint8_t charge; }`, `GIGA_ROW_BYTES(..., 8)`).
   - `spawn_pickup` (`loot.cpp`) больше не строит золотой куб `kPickupHalf`: он вызывает **`place_prop_at`** / `spawn_prop`, перекрывает массу `RigidBody` значением `item.massG * count`, вешает `ItemDrop` (`L5`) и `attach_prop_interact(..., kInteractLoot)`.
   - Сносится `thrownPropId@src/game/ranged_table.h`: брошенная граната — это тот же `spawn_pickup` + фитиль `ChargeArmed` + начальный импульс!
   - **Выигрыш по Лестнице S33:** `room_supply.cpp` (`L6`) читает `ItemDrop` (`L5`) вместо `Pickup` (`L7`) → **срезан `U4`**, а `container` и `room_supply` выходят из цикла (`cycle: -2`)!
2. **`П2` — Вещь в руке без костыля `HandGrasp` (уточнение владельца 2026-12-02):**
   - **Жёсткий запрет из аудита:** отдельной спец-сущности/компонента `HandGrasp` с дочерним пропом в руке **не заводим!** У вещи одна правда: пока она в руке — она запись `ItemSlot` в `Inventory`.
   - Показ и удержание сводятся через **единую систему якорения (CANON S20.3) к конечности** и дозапись сегмента меша вещи в гнездо `grasp` компонента `BodyParts` (подняв `kMaxBodyParts` с 8 до 32 по S28.7) прямо внутри `body_pose_step`. Рендер `body_instances.cpp` продолжает читать **только `BodyParts`** (стена `render → Equipped` = 0!).
   - Одна функция **`body_socket_world(const BodyParts&, uint8_t socket)`** отдаёт мировую точку кисти сразу трём потребителям: мешу в руке, конусу фонаря (`data/lights.csv` `kLightFlashlight`, **сносятся литералы `0.28/0.30/0.10` от камеры в `main.cpp`!** — теперь фонарь светит из руки ЛЮБОГО жителя!) и переноске груза `CarriedBy`.
3. **`П2б` — Носитель камеры рисуется теми же руками (S28.6):**
   - В `collect_body_instances` снимаем глобальный `if (CameraTag) continue;` — скрываем только сегменты `Driver::Sense` (голову). **Запрет S28.6:** предплечье крутится от общего `Aim`/`Look` тела, **никогда** от `CameraTag::pitch`!
4. **`П2в` — Смерть роняет вещь из гнезда на пол (S28.4):**
   - В `finalize_deaths` до переноса `Inventory` в `Container` трупа изымаем предметы из непустых слотов `Equipped` и роняем их на пол через `spawn_pickup` в `body_socket_world` с импульсом скорости кисти — вместе с остатком патронов в `ItemSlot::charge`! **Ловушка:** удалять из `Inventory` СТРОГО ДО копирования в труп, иначе дюп автомата (ловит `thing_census` `[вещь]`).

---

## 5. КРИЗИС И ВЫЖИВАНИЕ: САМОСБОР (`З9`, `Б15`), ЕДИНАЯ ВЫБОРКА АТОМА И ДЫХАНИЕ (`S31`), ЦИКЛ ЗАБЕГА (`З10`, `Б16`)

### 5.1. `З9` — Самосбор (`Б15`): расписание мира, `samosbor.csv`, `GeomWriter::Samosbor` и укрытие для всех

Сегодня Самосбор всё ещё работает как «таймер вокруг игрока»: уезжаешь на лифте на соседний этаж — `samosbor_enter_floor` (`src/app/main.cpp:2728, 9450`) сбрасывает часы; семь вариантов (`Classic..Veretar`) зашиты 5-байтными литералами в `samosbor.cpp`; на печати строка `bool playerSheltered = false;` (`src/app/main.cpp:4956`) бьёт ТОЛЬКО носителя камеры и плевать хотела на закрытую гермодверь; а щит гермокомнаты не пускает удаление атомов, но позволяет волне залить её изнутри.

**Как `З9` приводит Самосбор в единый базис S34 (`core-closure.md` §Б15):**

1. **Расписание = чистая функция `(floorSeed, simTick)`, а не лифт-таймер (`Б2`):**
   - Фаза волны (`Calm / Warning / Active`) и её вариант считаются детерминированно из `(floorSeed, simTick)` в тиках 125 Гц по существующей монотонной кривой глубины `|z|` (`samosbor_duty01`).
   - **Игровой смысл:** нельзя «сбросить» сирену, прыгнув в лифт на `-1` и обратно — когда вернёшься через минуту, на этаже уже вовсю идёт активная фаза! Наоборот, ты можешь заехать на этаж и с открытием створок лифта сразу попасть под ревун.
   - Оба вызова `samosbor_enter_floor` в `main.cpp` и 17-байтный мс-отсчёт `phaseMs`/`phaseTotalMs`/`activeMs` в `SaveState` **сносятся**; в сейве остаётся только `samosborCycles` (счёт пережитых волн для `samosbor_allows_kind`) и латч `sealedWaveId` (чтобы одна волна не била Печатью дважды после F9).
2. **`data/samosbor.csv` `[NEW]` (`tools/gen_samosbor_table.py`, ступень `T`) + реакция в `FloorSpec`:**
   - 7 зашитых вариантов `kSamosborVariants` из `samosbor.cpp` переезжают в `data/samosbor.csv`: `id,name_ru,weight,dur_mult_e3,seal_before_end_ms,fog_mul_e3,hp_dmg,psi_dmg,pour_mat,pour_rate,corrode_hardness,shield_kill_pct,effect_id`.
   - В `FloorSpec` (`src/game/floor_spec.h`) добавляются поля реакции этажа: множитель интенсивности, маска допустимых видов волн, флаг сирен. Туманный спавн читает ростер из **`MobBand` модуля** (а не из номера этажа!).
3. **Рантайм-штамп материи с долгом: `GeomWriter::Samosbor` (`src/game/geom_writer.h`, `L1`):**
   - `put_atom@src/world/matter_stamp.h` остаётся чистым глаголом генератора. Для рантайм-эффектов волны (пролив воды/кислоты/крови в `Wet`/`Meat`, разъедание слабых перегородок с `hardness < corrode_hardness` в `Veretar`, пробой электросети `NetworkField@src/game/network.h` в `Electric`; прежний `PowerGridState` вырезан `6e359f3c`) добавляем новую строку **`GeomWriter::Samosbor`** в `kGeomWriterRows@src/game/geom_writer.h`.
   - Писатель отдаёт грязные клетки наверх тем же единым долгом мира S20.4 (зеркало, будильник автомата, якоря, допекание), что и карв боя.
   - **Обязательная поправка щита гермы (`ProtectMask`):** сегодня щит (`stamp_lift_protection@floor_gen.cpp`) блокирует только *снятие* атомов. Расширяем его до единого закона S27.9: **под битом `ProtectMask` ни один писатель не имеет права ни удалить, ни ДОБАВИТЬ атом**. Гермокомната и шахта лифта физически непроницаемы для волн Самосбора.
4. **Укрытие = стоячий эффект зоны (`S29 Ш3`) и Печать всем от `kWorldActor`:**
   - Убираем `bool playerSheltered = false;` (`main.cpp:4956`).
   - Вводим чистый предикат **`room_is_sheltered(const World&, const FloorRooms&, const Doors&, RoomId)`** (`L6`): истинно ⟺ `(room.tags & kRoomTagHermetic) != 0` И все двери периметра этой комнаты закрыты (`door_closed`).
   - Во время волны любое живое тело (`NpcRef`, `MobRef`, носитель камеры) внутри такой комнаты получает стоячий эффект `hermetic_shelter` в свёртке `effect.h`.
   - В момент печати `tr_.sealed` урон `hp_dmg`/`psi_dmg` (пси — через дверь эффекта, не голым вычитанием!) и строка `effect_id` накладываются **от `kWorldActor` на КАЖДОЕ живое тело слоя вне укрытия**. Теперь жители реально бегут в герму не ради декорации, а чтобы не сдохнуть!
5. **Пробуждение спящего LOS-гейта в `samosbor_census` (`src/game/samosbor.h:269`):**
   - Сегодня `samosbor_census` оставляет `withLos = 0`, и ограничитель `kThreatBackoffLos = 3` спит. Поскольку `samosbor_census` вызывается всего раз в 2 секунды, для 2–10 мобов внутри `withinOuter` честно пускаем луч `sub_march@src/world/los.h` (~0.03 мс раз в 2 с!) — туман перестаёт спавнить мобов прямо на глазах у игрока.

---

### 5.2. Единая выборка атома у части тела и Дыхание (`S31`, `module-language.md` п.8)

Владелец 2026-12-02 дал гениально лаконичное сведение (`core-closure.md:152-159`): **попадание пули/удара в часть тела (S31), контактный урон от материи (`medium_harm`) и дыхание — это ОДИН И ТОТ ЖЕ вопрос: «какой материал лежит в субвокселе у точки этой части тела?»**.

1. **Дыхание (делается ДО разрушительных волн Самосбора!):**
   - В `data/materials.csv` добавляется 1 колонка **`breathable`** (`1` только у `air`, `0` у воды, дыма, токсичного газа, кислоты, огня и всей твёрдой/рыхлой материи).
   - В `data/effects.csv` добавляется строка **`suffocate`** (поток урона HP через 6–8 с нехватки воздуха, от `kWorldActor`).
   - Любое живое тело раз в 0.25 с спрашивает субвоксель в точке своей головы (`body_eye@src/game/embody.h` / сегмент `Driver::Sense`): если `!material_breathable(mat)` (и нет противогаза/фильтра через условие `requires` для газов — вода и бетон душат даже в противогазе!) → тикает запас кислорода и вешается `suffocate`.
   - **Стыковка с `a7dc7a0d` (выталкивание из тверди):** если волна или обвал накрыли тело и выталкивание в пределах габарита нашло выход — тело выскочило; если завалило намертво — оно честно задыхается через эту же единую систему без единой спец-ветки «урон завала»!
2. **Поатомный слой тел `BodyAtomLayer` (`[NEW] src/world/body_atom_layer.h`, `L1/L3` — строгий S31, 0 OBB-костылей!):**
   - Разреженные 8³ субвоксельные страницы (как `StainField`), в каждой клетке `uint32_t ownerTag` (20 бит слот тела, 5 бит индекс сегмента `BodyParts` `0..31`, 7 бит поколение/род `Living/Corpse/Prop`).
   - Бодрые тела и пропы растрируются в слой; спящие/застывшие штампуются один раз при засыпании.
   - `sub_march@src/world/los.h` в одном луче проверяет геометрию И `BodyAtomLayer` — пуля попадает ровно в тот субвоксель головы/ноги/руки/трупа/пропа, который стоял на траектории.

---

### 5.3. `З10` — Цикл Забега (`Б16`) и честное решение коллизии `F9` + ключи `Б20`

Сегодня в `main.cpp` сразу две дыры, бьющие по игроку в первую же сессию:
- Выход по крестику окна (и отсутствие кнопки «В главное меню» в паузе) **теряет весь прогресс** после последнего `F5` или лифта (`save_run_now` не вызывается!).
- Если игрок ни разу не ездил на лифте и погиб — автосейва старта забега нет, а вместо экрана смерти происходит тихое вселение в случайного жителя (против S27.17 п.2).

**Что закрывает `З10` (после выноса шва `M1` `save_io` и `M5` `ui_screens`):**
1. **Ровно 4 точки автосейва (`save_run_now` + `flush_floor_write()` + `items.sav`):**
   1. Старт нового забега (сразу после рождения стартового этажа и игрока).
   2. Прибытие лифтом на новый этаж (когда `WaitFresh` завершён и створки открываются).
   3. Окончание активной фазы Самосбора (`tr_.activeEnded`).
   4. Выход из игры (крестик окна / Quit) и новая кнопка паузы **«В главное меню»**.
   - **Железный запрет:** на **смерти** автосейв **НИКОГДА** не пишется!
2. **Экран смерти по умолчанию (S27.17 п.2):**
   - При гибели носителя камеры (`Dead` на `player`) появляется честный CRT-экран смерти: кто/что убило (`death_cause`: враг или `kWorldActor`), сколько тактов/смен прожил, место в `[rank]`.
   - Кнопки: **«Продолжить с последнего автосейва»** и **«В главное меню»** (режим «Перехват/Вселение» остаётся отдельной опцией в настройках/консоли, НЕ умолчанием).
3. **Коллизия `F9` и уникальных ключей `Б20` (`core-closure.md:472-476`) — реальная мина для владельца:**
   - Сценарий, пойманный ревью `З6г-2`: игрок на этаже 6 берёт уникальный ключ № 7 от сейфа → уезжает на этаж 4 (`floor_6.sav` переписан на диск **без ключа № 7**!) → нажимает `F9` (загружает `run.sav`, снятый **до** взятия ключа). В загруженном `run.sav` ключа ещё нет, а в `floor_6.sav` его уже нет — ключ пропал из вселенной, сейф не открыть! (`items.sav` при этом правильно не откатывается, чтобы номера не переиспользовались).
   - **Два чистых решения (выбрать с владельцем в `З10`):**
     - **Путь А (материалистический — рекомендуется):** сейф — это обычный проп из металла (`Всё — материя`); потерял ключ (или пришёл со взрывчаткой/инструментом) — **вскрывай сейф разрушением оболочки** (громко, дорого по ресурсу и свидетелям, но без софтлока!). При этом автосейв при прибытии лифтом гарантирует, что в штатном цикле забега `run.sav` и `floor_*.sav` всегда совпадают.
     - **Путь Б (транзакционная консистентность слота):** изменения этажей между двумя `run.sav` пишутся во временную папку слота `pending_floors/` и атомарно коммитятся в `floors/` **только вместе с записью `run.sav`** — тогда `F9` честно откатывает и сумку, и ящики покинутых этажей.

---

## 6. ЭКОНОМИКА (`Б18`), МАНЕКЕН (`Б14`), КАЛЕНДАРЬ И МАКРОПОП (`З12`, `Б17`), ИИ-МОДУЛИ (`Б19`) И ХВОСТЫ ЛИНИИ А

### 6.1. `З1в-3` и `З1г` (`Б18`): дожим единого лута и починка мёртвого крафта

- **`З1в-3` (Ящики и наличные одной выдачей `loot_roll`):** карман жителя и трофей моба уже ходят через `loot_roll` + `data/loot_profiles.csv` (`e23ec105`). Остался последний старый бросок — ящики (`roll_in_room`, `kContainerCapPct`, `roll_cash` в `container.cpp`), где глубокий тайник на `-26` выдавал 12 015 ₽ из 13 562 ₽ одними купюрами и 2–6% сейфов клали пустой ствол без патронов!
  - Переводим 4 вида ящиков (`PublicBox`, `RoomStash`, `Safe`, `WeaponCrate`) на строки `data/loot_profiles.csv` с колонкой **`cash_pct`** (единая доля наличных от бюджета вместо трёх захардкоженных формул), сносим `roll_in_room`/`kContainerCapPct`/`roll_cash`, и сверяем замер 4000 бросков против сохранённой базы в `core-closure.md` §Б18!
- **`З1г` (Крафт без легаси — живая поломка с `ed0ef4d3`!):**
  1. **Починить изучение чертежей:** с коммита `ed0ef4d3` изучение чертежей мертво — тир крафта у игрока навечно `0`, из-за чего **214 из 443 рецептов физически заперты**! Завести честную заявку из окна крафта/использования чертежа в сим.
  2. **Фикс `slot_for_one` → `inventory_give`:** новый скрафченный предмет сегодня сливается в уже изношенную стопку и теряет состояние. Перевести на общую `inventory_give`.
  3. **Банк материалов — у записи пула (не синглтон забега!):** игрок не особенный (S7); крафтить у верстака сможет и житель (`Б19`), а материалы переживают переключение тела.
  4. **Чистка пинов контента в `suite_craft`:** сегодня добавление одной строки в `data/items.csv` краснит тесты крафта — переписать проверки на свойства таблицы, снести 14 мёртвых источников без читателя.

---

### 6.2. `З11` (`Б14` + `Б1`): Население этажа манекенами (`module-language.md` п.4–6)

Сегодня этажи 4, 5 и 6 делят один ростер мобов по номеру этажа, а «прибить сюжетного NPC в конкретную комнату» вообще невозможно без костыля.
- **Слот-манекен:** чистая функция модуля `<модуль>_slots(floorNum, seed, out)`, вызываемая **на каждом входе на этаж** (вместе с `rooms_declare`). Строка слота: `{ RoomId zone, optional<vec3> point, filter (фракция / ИИ-модуль / MobKind / конкретная запись по имени), count }`.
- **Ростер данными:** полоса `MobBand` в `FloorSpec` (имена мобов из `mobs.csv` с весами) + теги зон `kRoomTagMobs` / `kRoomTagNpcs` (вместо мёртвого `kRoomTagNest`).
- **Обязательное условие перед `З11`:** свести 4 копии сборки прибытия в `main.cpp` в одну дверь (`M2` `src/app/floor_arrival.{h,cpp}`), иначе слоты придётся втыкать в четыре места сразу!
- **Черта доказательства заморозки ядра (`core-closure.md:534`):** собрать первый тестовый этаж **только глаголами `floor_window.h`** + цепочку из данных (слот сюжетной записи → диалог `З8` → «принеси» `З7` → «убей» `З7` → ответ под перком `З5`/`З6`) с **нулём правок ядра**!

---

### 6.3. `З12` (`Б2`+`Б17`): Календарь `2^8 / 2^18 / 2^19 / 2^22` и бюджетный Холодный миллион

Сегодня `macro_sim.cpp` крутит `kMacroPeriodTicks = 250` (`daysPerTick = 7` → год пролетает за 104 секунды игры!) и делает полный линейный скан по всему `NpcPool` на каждом макрошаге.
1. **Календарь степеней двойки от `simTick` (S27.14 / S27.18):**
   - Макрошаг = **$2^8 = 256$ тиков** (`2.048 с`).
   - Смена = **$2^{18} = 262\,144$ тиков** (`~35 мин`).
   - Сутки (цикл света щитков) = **$2^{19}$ тиков** (`~70 мин`).
   - Год = **$2^{22} = 4\,194\,304$ тиков** (`~9.32 ч = 16 384` макрошага).
   - Ставки смертности/рождаемости в `macro_sim.cpp` уже годовые — меняется только доля года на шаг (`1 / 16384`).
2. **Фоновый опыт О3 (`verbs-xp.md`):** добавляем глаголы `live` и `travel` в конец `data/verbs.csv` с колонкой `xp` (калибровка владельца: **за 1 сим-год фоновый житель доходит до ~10-го уровня**), начисляем той же дверью `award_xp` (а на уровне — трата `npc_spend_attrs` + `npc_spend_perks` по `perk_free_mask`!). Холодные жители по всему дому реально матереют, пока ты ползаешь по этажам.
3. **Бюджетный скан $O(\text{budget})$ на 1 000 000 записей:** заменяем полный скан на курсор `demographyCursor_` по **`4096` записей за макрошаг** (`< 0.08 мс` при 1M пула!), храним `lastVisitStep_` (u16) и при визите/воплощении докручиваем точный $\Delta$-интервал $1 - (1 - y_p)^{\Delta / 16384}$, **пропуская записи с `NpcDesign`** (`З7`)!

---

### 6.4. `Б19` (после `Д2`): ИИ-модули профессий поверх одной суммы S13bis и 6 слагаемых комнаты

Вместо второго решателя поверх `place_pick` (старые 13 полиномов `score_intents` в `ai.cpp` подлежат сносу!) профессия/социальная роль становится **ИИ-модулем в реестре** (номер модуля — 1-байтная колонка в `NpcPool`, +1 МиБ на миллион):
- Модуль — это чистая функция-источник: читает свою запись + контекст мира и докладывает **слагаемые спроса в `demand[kVerbCount]`** (20 реальных глаголов `data/verbs.csv`) + называет свой профиль выдачи (`loot_profiles.csv`) и строки действий (`actions.csv`).
- **6 стартовых модулей:** *Обыватель* (1:1 сегодняшний житель на закладке!), *Медик* (`+heal` раненых союзников через `Д6` → деяние `kVerbHeal` → рост отношений при свидетелях!), *Ликвидатор* (`+patrol`, стягивание на `NoiseField`), *Торговец* (`+trade`, использует уже живой `vendor_kind_for@vendor.h:57`), *Мародёр* (`+profit`, обыск свежих трупов, игнорирует отрицательную `RoomRecord::rep`), *Техник* (`+work`, `+craft`, ремонт узлов электросети через `NetworkField@src/game/network.h`; прежний `PowerGridState` вырезан `6e359f3c`).
- **Дожим 6 слагаемых комнаты (`RoomRecord@src/game/room.h`, 8 Б → 16 Б):** добавляем живые байты среды/формы/народа (`light01`, `hazard01`, `panic01` с анти-лавинным $\alpha = 0.65 < 1$, `hostileMask`, `doorCount`/`doorClosed`), включаем чтение **`RoomRecord::rep`** в `place_cost` (мирные обходят кровавые комнаты, мародёры туда тянутся!).
- **Чистота шума и тора:** 4-байтный `ActorKey` (`T`) снимает коллизию `NpcId` vs `entt::entity` в `Noise::actor`; в `room_at_pos@room_supply.cpp` заменяем целочисленное усечение на `std::floor` + `wrap_macro`.

---

### 6.5. Хвосты Линии А: Шов S16.3 (`med_apply`), 28% CPU в `door_crowd_step`, `zone_nav`, `CabinManifest` и §64в

Здесь собраны **самые дорогие по кадрам и UX узлы Линии А**, каждый из которых проверен реальными замерами:

1. **Хвост шва S16.3 (`med_apply` 8–12 мс пачкой на этаже 4, `NEXT_SESSION.md:216-226`):**
   - **Причина (не догадка, а число):** на этаже 4 закрытие снимка `kCntSeamOwe` кладёт разом 9–11 тысяч страниц за один кадр (~1 мкс на холодную страницу в 1.5-гигабайтном пуле канона = промахи L3/TLB!). Пересчёт агрегатов уже на GPU (`kMatDigestFlags`).
   - **Лечение в 2 шага:**
     1. Сразу (0 рисков): программный prefetch (`_mm_prefetch` на `+6` страниц вперёд по списку `snapCis_`) и сортировка `snapCis_` по `slot` (линейный проход по памяти пула вместо хаотических прыжков по 1.5 ГБ!).
     2. Если после сортировки+prefetch p90 на этаже 4 всё ещё > 3 мс: параллельный разбор закрытия снимка по ядрам через явный неглобальный `JobPool*` (согласовать с владельцем исключение из «`parallel_for` только бейк», по пометке на пересмотрение 2026-12-02).
   - **Параллельно замерить две мины S16:** (а) встречный шов CPU→GPU (карв/налив поверх канона, отстающего на `kRbRegions` кадров); (б) замена CPU `open_frontier` R=6 на CPU-банк свободных слотов `freeBankBuf_` + GPU `atomicAdd` (строго без GPU free-list и без сжатия пула VRAM!) + добить 186 216 немаскированных статических атомов S16.10.
2. **`door_crowd_step@src/game/door_crowd.cpp:25-28` (**28% сэмплера CPU в §87.8**!):**
   - Сейчас на каждого жителя (1/16 стаггер) делается `door_query_near` (линейный скан ВСЕХ дверей этажа!), а для закрытой двери — `door_toggle_near` (**ВТОРОЙ** линейный скан всех дверей!).
   - **Фикс:** `door_toggle_at(w, doors, id, ...)` (мгновенно режет работу вдвое) + плоский пространственный индекс **`DoorBins`** (32³ корзины по `(cx>>2, cy>>2, cz>>2)` с wrap `& 31` на шве тора, строится один раз при `door_declare`). `kProfDoors` рухнет с 28% до `< 1%`!
3. **Готовые чистки `zone_nav` и `save.cpp`:**
   - ~~Снести отвергнутый §89.4 потолок `kZoneFlowMaxPlanes = 16u` и 7 векторов `overflow*`~~ — **уже закрыто на `HEAD`** (`ZoneFlow::planes@src/game/zone_nav.h:155-157` выделяет плоскости по максимальной степени зоны).
   - Пробросить `const std::atomic<bool>* cancel = nullptr` из `bake_zone_nav@src/game/zone_nav.cpp:980` в `bake_zone_dist` (`zone_nav.cpp:985`), `bake_zone_partition` и `bake_zone_flow` (переезды лифтом перестанут ждать старый бейк).
   - Убрать перегенерацию базового `World` на каждом сохранении этажа (`save.cpp` — передавать переиспользуемый `World* baselineScratch` фонового потока записи!).
   - Поставить **`static_assert(kMatCount <= 64)`** на шве с UBO рендера (`albedo[64]` при живых `45` материалах!), проверить граничный баг округления **`wrapf(-1e-9f, 256.0f) == 256.0f`** в `src/core/wrap.h` (на пересмотрение 2026-12-02), и подключить 4 недостижимых голоса аудио (`MonsterGrowl`, `ElectricSpark`, `ItemPickup`, `MeleeHit` + чтение `refDist`/`maxDist`/`rolloff` + `set_grid_intensity` через шов `M4` `audio_bridge`).
4. **`CabinManifest` лифта 2×2 (`S27.12` / `S27.17 п.5`):**
   - Ввести POD `CabinManifest` (`<= 64` пассажиров: `Entity`, `localOffset`, `vel`, `NpcId`, целые цепи `RigidBody::chain` чтобы не резать трупы пополам!).
   - Захватываем содержимое объёма кабины 3×3×3 до `leave_current_floor`, вешаем временный тег `InLiftTransitTag` (чтобы `save_floor` не сохранил дубликат на старом этаже!), переносим на `dstLayer` в `wrap3(dstOrigin + localOffset)`, прописываем живых попутчиков в новый этаж (`pool.set_floor`), будим физику, снимаем тег. Камеру не крутим: створки открываются с реальной стороны `LiftEntrance::side` нового этажа!
5. **Физика §64в (статическое трение и цепочечное усыпление):**
   - `chain_sleep_step` в `src/sim/rigid.cpp`: синхронное усыпление цепи трупа, когда средняя энергия всех звеньев ниже порога `kSleepV^2` 32 тика подряд.
   - Статическое трение — **строго двухфазно**: сначала суррогат хеш-кэша контактов (4096 слотов) с допуском `< 0.08 мс/тик` на 512 телах, и только после зелёного замера — warm-start $(J_n, \vec{J}_t)$ и конус Кулона (оракул: ящик стоит на 25° бетона и съезжает на 38°).

---

## 7. КАК ЧЕСТНЫЙ БАЗИС S34 РОЖДАЕТ 100+ ЧАСОВ ИСТОРИЙ БЕЗ РУЧНЫХ СКРИПТОВ

Вся ценность 20 форм `Б1–Б20` в том, что игровые истории возникают **из столкновения честных правил мира**, а не из заскриптованных катсцен:

1. **Охота за ключом № 7 (`Б20` + `Б11` + `Д2`):** ты находишь запертый сейф на 6-м этаже («ОТКРЫТЬ СЕЙФ № 7»), а в другом конце этажа находишь труп мародёра с запиской-экземпляром и этим самым ключом — или слышишь перестрелку (`NoiseField` + `Д2`) и выкупаешь нужный ключ у выжившего через частичный бартер (`Б12`) за 12 патронов и бинт!
2. **Сирена Самосбора и закрытая перед носом гермодверь (`Б15` + `S30` + `Б19`):** рюкзак забит на 90%, воет сирена (функция от `simTick`, лифтом не сбросишь!), бег 6.0 м/с выжигает `Needs::water`. Ты долетаешь до гермы, но жители внутри уже закрыли `kMatDoorHermetic` (чтобы получить эффект `hermetic_shelter` и пережить Печать от `kWorldActor`!). Либо успеваешь скинуть тяжёлый ящик пропом на пол (`П1`) и добежать, либо заперт снаружи в `Electric`-волне с одним фонариком из гнезда `grasp` (`П2`)!
3. **Завал и последние 8 секунд воздуха (`a7dc7a0d` + `S31` + `transitions.csv`):** простреленная топливная бочка (`fuel_barrel`) заливает коридор огнём (`fuel + fire → fire`), дым (`smoke`, `breathable=0`) поднимается под потолок; взрыв рушит перегородку, заваливая проход рыхлым бетоном. Если успел выскочить по `a7dc7a0d` — живой, если замуровало или ушёл под воду — тикает честное удушье `suffocate` на голову.
4. **Перестрелки с настоящим счётом патронов (`Д2` + `ItemSlot::charge` + `П2в`):** у дикого на галерее Блейма реально кончаются патроны в магазине (`ItemSlot::charge`), он бросает пустой ствол или переключается на арматуру (`Д4/Ш6`), а если ты его снял — его автомат вылетает из руки пропом на пол (`П2в`) ровно с теми 7 патронами, что остались в рожке!
5. **Хрупкое братство в `Faction::Own` (`S19` + `LastAttacker` + `CabinManifest`):** ты вылечил раненого ликвидатора (`Д6` `heal` при свидетелях), нанял его в «Свои» (`Faction::Own`), вы вдвоём едете в тесной кабине 2×2 (`CabinManifest`), в которую в последний момент залетает мутант. В панике ты задеваешь напарника очередью — `LastAttacker` (S27.17 п.4) в упор превращает товарища во врага в четырёх квадратных метрах железа!
6. **Живой подпольный социум (`З7` + `З8` + `З12` + `Б19`):** пока ты спускался на `-26` и поднимался обратно, холодный макросим (`З12` О3) прокачал твоего старого знакомого торговца на 6-м этаже, он пережил 3 волны Самосбора, купил новую броню, а его срочная нужда `UrgentNeed` сменилась на нехватку фильтров или патронов — и в узлах диалога `З8` он сам даёт новое желание `З7`, которое закрывается честной передачей 5 штук товара в бартере `З7б`.
7. **Честная цена риска (`З10`):** смерть не стирает забег на первом этаже и не перебрасывает тебя в случайного прохожего — ты возвращаешься к последнему автосейву (лифт или конец Самосбора), чувствуя реальный вес каждой вылазки в глубину.
8. **Советский сюрреализм быта (`S19` + `Chronicle` + `RoomRecord::rep`):** житель без туалета проливает `kMatUrine` в коридоре на глазах свидетелей, роняет репутацию комнаты, в соседнем подъезде уже травят слухи (`rumour.h`), а ты в это время выигрываешь в кости (`src/game/programs/dice.{h,cpp}`) последние рубли у техника, который должен был чинить выбитый тобой же узел электросети (`NetworkField`)!

---

## 8. РЕЕСТР 44 АТОМАРНЫХ НАРЯДОВ (`T-01` .. `T-44`) С ПРИВЯЗКОЙ К `Б1–Б20` И СТУПЕНЯМ S33

> **Общие правила на КАЖДЫЙ тикет ниже (не повторяются в каждом пункте, чтобы не плодить воду):**
> 1. **Базис S34:** каждый тикет явно называет свой элемент `Б1–Б20` и в том же коммите обновляет статус в `markoaudit/plans/core-closure.md` §1 и в этом документе.
> 2. **Храповик `GIGA_COMMENTS` (`3631/3632`):** никаких шапок файлов, дат, номеров §/S и пересказа кода — только 3 вида однострочников (вывод числа, ширина/знак типа, ловушка), и если нужна новая строка — сними лишнюю рядом!
> 3. **Храповик `GIGA_TESTS` (71 файл, 11 `add_test`):** **новый файл в `tests/` или новый `add_test` запрещён без слова владельца!** Инварианты формы клади в `static_assert` прямо в коде самой игры; проверки законов добавляй в существующие сюиты только если это названный закон ядра (а главный DoD всегда — **живой прогон `--shot` / `--action` с приборным числом**, §90.1!).
> 4. **Лестница S33:** новый модуль `src/game` → строка в `tools/ladder_rungs.txt`; срезал исключение → вычеркни строку из `tools/ladder_ledger.txt` тем же коммитом; `ctest 11/11` зелёный перед пушем.
> 5. **Сейвы до EA:** никаких миграций старых сейвов — при изменении провода просто поднимай `kSaveVersion` или `kFloorFileVersion` (номер файла этажа поднимает только Линия А!).

---

### ВОЛНА 0: РЕЛИЗНЫЕ ХОТФИКСЫ CPU, ЧИСТКА НАВ/СЕЙВА И ПЕРВЫЕ ШВЫ `main.cpp` (Линия А)

##### `T-01` — Шов `M1` (`src/app/save_io.{h,cpp}`) + переиспользуемый `baselineScratch` на F5
- **Базис:** `Б16` | **Линия:** А | **Depends:** —
- **Суть:** Вынести `write_run`/`read_run`/`write_items`/`read_items` и фоновую запись `floor_*.sav` из `main.cpp` в чистый модуль `src/app/save_io.{h,cpp}`, одновременно убрав перегенерацию нового 60-мегабайтного `World` на каждом сохранении этажа (`World* baselineScratch` фонового воркера).
- **Файлы:** `[NEW] src/app/save_io.{h,cpp}`, `[MODIFY] src/game/save.{h,cpp}`, `src/app/main.cpp`, `CMakeLists.txt`.
- **Точный контракт:** `floor_file_write(..., const World* baseline)` получает буфер воркера (один `World`, перезаписываемый `generate_floor` без новых аллокаций); побитовая идентичность `floor_*.sav` v17 до и после правки.
- **Ступень S33:** `src/app` (`S`), дельта `0/0/0/0`.
- **Ловушки:** Детерминированно чистить `baselineScratch` перед вторым сохранением другого этажа; не трогать порядок записи `items.sav` (после всех проверок сейва, провал записи = провал сейва!).
- **Живой пруф:** Серия 5× F5 подряд на Хрущах: `[save]` время главного потока и пик RSS упали, SHA-256 `floor_6.sav` и `items.sav` совпали бит-в-бит; `ctest 11/11`.

##### `T-02` — Оптимизация `door_crowd_step` (**28% сэмплера CPU в §87.8**): `door_toggle_at` + `DoorBins` 32³
- **Базис:** `Б1` | **Линия:** А | **Depends:** —
- **Суть:** Убрать двойной линейный проход по всем дверям на каждого жителя (`door_crowd.cpp:25-28`), сбив `kProfDoors` с ~28% до `< 1%`.
- **Файлы:** `[MODIFY] src/game/door.{h,cpp}`, `src/game/door_crowd.cpp`.
- **Точный контракт:** `bool door_toggle_at(World&, Doors&, std::uint32_t doorId, const Registry&, LayerId, std::vector<std::uint32_t>& dirty)` + плоский индекс `DoorBins` (32³ корзины `(cx>>2, cy>>2, cz>>2)` в `Doors`, строится раз при `door_declare`, 0 аллокаций в тике; `door_query_near` смотрит только 27 соседних корзин).
- **Ступень S33:** `door` (`L5`), `door_crowd` (`L7`), дельта `0/0/0/0`.
- **Ловушки:** Тороидальный wrap координат корзин `& 31` на шве `0/127`! Нажатие `E` игроком обязано находить ровно ту же дверь, что линейный скан.
- **Живой пруф:** `--shot --frames 400` на этажах 4 и 6: `[prof] doors` падает более чем в 10×, число открытий совпадает с эталоном до правки; `ctest 11/11`.

##### ~~`T-03` — Снос отвергнутого капа `kZoneFlowMaxPlanes = 16u` и 7 векторов `overflow*`~~ *(ЗАКРЫТО на `HEAD`: `ZoneFlow::planes@src/game/zone_nav.h`)*
- **Базис:** `Б1` | **Линия:** А | **Depends:** —
- **Суть:** Убрать отклонённый владельцем потолок плоскостей (`§89.4`) и `std::lower_bound` в `ZoneFlow::at`, вернув плоское $O(1)$ чтение `dir[slot * kMacroCells + ci]`.
- **Файлы:** `[MODIFY] src/game/zone_nav.{h,cpp}`.
- **Ступень S33:** `zone_nav` (`L6`), строго отрицательный `git diff`, дельта `0/0/0/0`.
- **Ловушки:** Проверить `[nav]` объём ОЗУ `ZoneNav::bytes()` на этажах 4/5/6 (особенно хаб-зоны со степенью > 16).
- **Живой пруф:** `--shot` этажей 4/5/6: `[nav]` показывает `planes == maxDegree`, `0` недостижимых зон, память в бюджете; `ctest 11/11`.

##### `T-04` — Проброс `cancel` из `bake_zone_nav` в `bake_zone_dist` (`src/game/zone_nav.cpp:985`)
- **Базис:** `Б1` | **Линия:** А | **Depends:** `T-03`
- **Суть:** Передать `const std::atomic<bool>* cancel = nullptr` из `bake_zone_nav` в `bake_zone_dist`, `bake_zone_partition` и `bake_zone_flow`, чтобы смена этажа мгновенно прерывала старый фоновый бейк.
- **Файлы:** `[MODIFY] src/game/zone_nav.{h,cpp}`, `src/game/rebake.cpp`.
- **Ступень S33:** `zone_nav` (`L6`), `rebake` (`M`), дельта `0/0/0/0`.
- **Ловушки:** При срабатывании `cancel` обязательно обнулить `out = ZoneNav{}` (`!out.built()`), чтобы `RebakeScheduler` никогда не свапнул полузапечённый граф.
- **Живой пруф:** Быстрая серия переездов лифтом `6 → 4 → 5 → 6`: время остановки фонового воркера `< 10 мс`; `ctest 11/11`.

##### `T-05` — Щит `kMatCount <= 64` на шве UBO + аудит `wrapf(-1e-9f, 256.0f)` + `std::floor` в `room_at_pos`
- **Базис:** `Б1` | **Линия:** А | **Depends:** —
- **Суть:** Запереть молчаливый потолок 64 слотов в `albedo[64]` (сейчас уже `kMatCount = 45`!), починить граничный баг `wrapf(-1e-9f, 256.0f) == 256.0f` в `src/core/wrap.h` (на пересмотрении 2026-12-02) и заменить усечение `(int)` на `std::floor` перед `wrap_macro` в `room_at_pos@room_supply.cpp`.
- **Файлы:** `[MODIFY] tools/gen_material_table.py`, `src/render/material_table.h`, `src/core/wrap.h`, `src/game/room_supply.cpp`.
- **Точный контракт:** `static_assert(kMatCount <= 64, "albedo[64] UBO cap exceeded — migrate to SSBO");` прямо на шве рендера; в `wrapf`: `if (r >= extent) r = 0.0f;` с `static_assert` / проверкой граничного `-1e-9f`.
- **Ступень S33:** `core`, `room_supply` (`L6`), дельта `0/0/0/0`.
- **Живой пруф:** `--shot` этажей 4/5/6: отпечатки `[запас]` равны эталону, отрицательные координаты у шва `0/256 м` попадают в нужную клетку; `ctest 11/11`.

##### `T-06` — Шов `M4` (`src/app/audio_bridge.{h,cpp}`): 4 недостижимых голоса + `refDist/maxDist` + `set_grid_intensity`
- **Базис:** `Б1` | **Линия:** А | **Depends:** —
- **Суть:** Вынести аудио-мост из `main.cpp`, оживить 4 готовых, но невызываемых голоса (`MonsterGrowl`, `ElectricSpark`, `ItemPickup`, `MeleeHit`) и подключить `set_grid_intensity` к `NetworkField@src/game/network.h` *(чтение `refDist/maxDist` уже на `HEAD`, прежний `PowerGridState` вырезан `6e359f3c`)*.
- **Файлы:** `[NEW] src/app/audio_bridge.{h,cpp}`, `[MODIFY] src/app/main.cpp`, `src/audio/audio_system.cpp`, `CMakeLists.txt`.
- **Ступень S33:** Стена `game → audio` остаётся строго **0** (всё через `EventBus`/`NoiseField` в `app`!).
- **Ловушки:** Звук — строго производная физики мира, не клавиш ввода; закрытая дверь глушит звук автоматически через субвоксельный трассёр `MacroGrid`, никаких спец-веток «гермо-lowpass» (решение владельца 2026-12-02).
- **Живой пруф:** Интерактивный прогон + лог `[audio]`: слышны все 4 голоса, шаги затихают намного раньше выстрела, саботаж щитка меняет гул сети; `ctest 11/11`.

---

### ВОЛНА 1: КРИТИЧЕСКИЙ ПУТЬ S34 — ЖЕЛАНИЯ (`З7`), БАРТЕР (`З7б`), ДИАЛОГ УЗЛАМИ (`З8`)

##### `T-07` — Расширение `ObjectRef` (`Б3`), `CondAtom` (`Б10`), `sinceSeq` в `Chronicle` (`Б9`) и возврат `NpcDesign`
- **Базис:** `Б3, Б9, Б10, Б11` | **Линия:** Базис | **Depends:** —
- **Суть:** Расширить уже существующие `ObjectRef` (8 Б) и `CondAtom` (16 Б) на роды `Npc/Mob/Faction/Floor/Wish`, роли `Partner/Giver/Target` и живые атомы (`Alive`, `InRoom`, `OnFloor`, `Level`, `Perk`, `FactionRel`, `RoomClear`, `FactSince`); добавить необязательный `sinceSeq = 0` в `chronicle_recent`; вернуть `NpcDesign = 1u << 2` в свободный бит `NpcFlag@npc_pool.h:84`.
- **Файлы:** `[MODIFY] src/game/object_ref.h`, `src/game/condition_atom.h`, `src/game/condition.{h,cpp}`, `tools/gen_condition_table.py`, `src/game/chronicle.{h,cpp}`, `src/game/npc_pool.h`.
- **Точный контракт:** `static_assert(sizeof(ObjectRef) == 8); static_assert(sizeof(CondAtom) == 16);` остаются без роста! `pool.is_design(id)` / `pool.set_design(id, true)` в `npc_pool.h`.
- **Ступень S33:** `T`, `L8`, `P`, дельта `0/0/0/0`.
- **Ловушки:** `NpcHandle` в `ObjectKind::Npc` обязателен (никакого голого `NpcId`!); в `FactSince` проверять `f.seq >= sinceSeq`, чтобы старые факты до взятия квеста не засчитывались.
- **Живой пруф:** `--action zamok` и `--action perki` без регрессий; проверка оценки нового атома `!alive:target` на живом трупе в логе; `ctest 11/11`.

##### `T-08` — `З7а`: `data/quests.csv` (`T`) + плоская таблица желаний мира `Wish`/`WorldWishes` (`L8`, сейв v38)
- **Базис:** `Б11` | **Линия:** Базис | **Depends:** `T-07`
- **Суть:** Посадить форму желания-квеста (договорённость без поля «прогресс»): `data/quests.csv` + генератор `tools/gen_quest_table.py` (`T`), плоская таблица `WorldWishes` (`kWorldWishCap = 512`, `Wish` = 48 Б POD под `GIGA_ROW_BYTES`) на ступени `L8` и сериализация в `SaveState` (`kSaveVersion`: `37u → 38u`, отпечаток id в `rowFingerprint`!).
- **Файлы:** `[NEW] data/quests.csv`, `[NEW] tools/gen_quest_table.py`, `[NEW] src/game/quest_table.{h,cpp}`, `[NEW] src/game/wish.{h,cpp}`, `[MODIFY] src/game/save.{h,cpp}`, `tools/ladder_rungs.txt`, `tools/check_source_rules.cmake`, `tools/check_csv_columns.cmake`, `CMakeLists.txt`.
- **Точный контракт:** `Wish` (48 Б), `WorldWishes::create/take/release_dead_assignees`, `wish_eval(wishes, id, ctx, simTick)` через `cond_eval`. Первая строка `quests.csv`: `urgent_fetch`.
- **Ступень S33:** `quest_table` → `T`, `wish` → `L8`. Дельта `0/0/0/0`.
- **Ловушки:** Не добавлять поле `progress`! Смерть исполнителя сбрасывает `assignee = kInvalidHandle`, а смерть заказчика судится колонкой `on_giver_death` (`auto_close` / `fail` / `heir`).
- **Живой пруф:** Round-trip `F5 → перезапуск → F9` с активным желанием (сохраняются `issuedTick`, `giver`, `assignee`, `sinceSeq`); `ctest 11/11`.

##### `T-09` — `З7б`: Бартер частичных стопок (`BarterOffer` 128 Б POD) + деяние сделки `kVerbTrade` (`Б12`)
- **Базис:** `Б9, Б12` | **Линия:** Базис / А | **Depends:** —
- **Суть:** Перевести `barter_preview`/`barter_commit` с `uint64_t` маски на точное количество `uint16_t qty[kInvSlots]` (`BarterOffer`, 128 Б POD), добавить UX `±1 / Half / All` в `inventory_ui.h` и публикацию `deed_publish(..., kVerbTrade, ...)` (`xp = 0`).
- **Файлы:** `[MODIFY] src/game/barter.{h,cpp}`, `src/render/inventory_ui.h`, `src/app/main.cpp`.
- **Точный контракт:** `GIGA_ROW_BYTES(giga::game::BarterOffer, 128);` атомарный staging на копиях, `q = min(offer.qty[i], slot.count)`, уникальные `ItemId` (`item_inst != 0`) снимаются строго по полному 32-битному id, сохранение `condition` и `pad_`.
- **Ступень S33:** `barter` (`L7`), дельта `0/0/0/0`.
- **Ловушки:** Защита от продажи последней надетой единицы; рубль (`kItemRuble`) не даёт «товарооборота» для пустой публикации `kVerbTrade`; при переполнении 64/64 слотов полный откат обеих сторон.
- **Живой пруф:** Отдать ровно 5 из 30 патронов в торге → осталось 25, сдача и `[вещь]` 1:1, событие `kVerbTrade` прошло в шине; `ctest 11/11`.

##### `T-10` — `З7в`: Процедурное желание из `UrgentNeed`, записка-экземпляр `Б20`, сдача сделкой и Журнал `(J)`
- **Базис:** `Б11, Б12, Б20` | **Линия:** Базис | **Depends:** `T-08`, `T-09`
- **Суть:** Оживить первую полную игровую петлю желаний: `wish_from_urgent_need` рождает «принеси бинт/воду/еду/патроны» прямо из живой нужды `probe_partner`, строка-родитель `note` в `items.csv` (вес спавна 0) умеет рождаться экземпляром `item_born(..., ObjectRef{Wish, floor, wid})`, передача товара в `barter_commit` (или `wish_turn_in` из реальной сумки заказчика) закрывает желание, а Журнал `(J)` показывает активные желания носителя камеры.
- **Файлы:** `[MODIFY] data/items.csv`, `src/game/wish.{h,cpp}`, `src/game/barter.cpp`, `src/game/conversation.cpp`, `src/app/main.cpp`.
- **Ступень S33:** `wish` (`L8`), `item_instance` (`K`), дельта `0/0/0/0`.
- **Ловушки:** Награда рублями обязана списываться из **реального кармана заказчика** (`inventory_count(giverInv, kItemRuble)`) — денег из воздуха нет! Протухшая записка (поколение `Wish::gen` не совпало) честно говорит «устарело».
- **Живой пруф:** `--action kvest` / живой прогон на Хрущах: раненый житель рождает `urgent_fetch`, игрок отдаёт бинт в торге → желание закрыто, деньги перешли из сумки жителя, `[вещь]` сохранён, запись исчезла из `(J)`; `ctest 11/11`.

##### `T-11` — `З8а`: `data/dialogues.csv` (`T`), генератор `gen_dialogue_table.py` и переезд `conversation` на `L8`
- **Базис:** `Б13` | **Линия:** Базис | **Depends:** `T-10`
- **Суть:** Посадить форму узлов диалога в данных (`data/dialogues.csv` → `dialogue_table.{h,cpp}`, `T`) и перенести модуль `conversation` с `L7` на `L8` в `tools/ladder_rungs.txt`, чтобы диалог законно вызывал `cond_eval` и `WorldWishes`.
- **Файлы:** `[NEW] data/dialogues.csv`, `[NEW] tools/gen_dialogue_table.py`, `[NEW] src/game/dialogue_table.{h,cpp}`, `[MODIFY] tools/ladder_rungs.txt`, `tools/check_source_rules.cmake`, `tools/check_csv_columns.cmake`, `CMakeLists.txt`.
- **Точный контракт:** Генератор на сборке валидирует ссылки на `conditions.csv`, `actions.csv`, `items.csv`, `factions`, и существование всех `node:*` переходов (опечатка = красный билд!).
- **Ступень S33:** `dialogue_table` → `T`, `conversation` `L7 → L8`. Дельта `0/0/0/0`.
- **Ловушки:** Проверить, что ни один файл `L7` не включает `conversation.h` (иначе `ladder` немедленно поймает ребро вверх).
- **Живой пруф:** `ctest 11/11` (включая `ladder`, `tables_fresh`, `csv_columns`).

##### `T-12` — `З8б`: Движок самого узкого правила `(глагол, объект)`, снос `kConvOptions` и ~40 строк из C++, портреты GH1
- **Базис:** `Б13` | **Линия:** Базис | **Depends:** `T-11`
- **Суть:** Переписать `conversation.{h,cpp}` на выбор самого узкого истинного узла `data/dialogues.csv` (конкретная запись > предмет/навес > модуль > фракция > общий), снести `kConvOptions[]`, `faction_urgent_line` и 150-строчный `switch` из C++; подключить колонку портрета (13 спрайтов GH1 с открытыми лицами; **WORKER69 не брать!**).
- **Файлы:** `[MODIFY] src/game/conversation.{h,cpp}`, `data/dialogues.csv`, `src/render/conversation_ui.h`, `src/app/main.cpp`.
- **Ступень S33:** `conversation` (`L8`), строго отрицательный `git diff` в `conversation.cpp`, дельта `0/0/0/0`.
- **Ловушки:** Узел с 1 мгновенным ответом без текста исполняется сразу (взаимодействие = частный случай диалога); чтение записки-квеста (`note`) и разговор с NPC идут через один вход `conv_open(verb, objectRef)`.
- **Живой пруф:** Разговор с 3 разными фракциями + открытие записки-квеста + выдача/сдача желания `З7` целиком через узлы `dialogues.csv`, портрет виден, в C++ ноль зашитых реплик «ЗАДАНИЯ»; `ctest 11/11`.

##### `T-13` — Шов `M5` (`src/app/ui_screens.{h,cpp}`): вынос экранов паузы, смерти, журнала `(J)` и диалога из `main.cpp`
- **Базис:** `Б13, Б16` | **Линия:** А | **Depends:** `T-12`
- **Суть:** Вытащить ImGui-экраны из `main.cpp` в чистые свободные функции `src/app/ui_screens.{h,cpp}` поверх плоского POD-состояния (заодно убить локальные `static` экранов, залипавшие при рестарте забега!).
- **Файлы:** `[NEW] src/app/ui_screens.{h,cpp}`, `[MODIFY] src/app/main.cpp`, `CMakeLists.txt`.
- **Ступень S33:** `src/app` (`S`), дельта `0/0/0/0`.
- **Ловушки:** Строго сохранять CRT-стиль `taste.md` (`WindowRounding = 0.0f`, фосфорно-зелёный на почти чёрном); не смешивать вынос с изменением логики `З10`.
- **Живой пруф:** Прогон всех экранов (главное меню, пауза, диалог, бартер, журнал `(J)`), проверка глазами; `ctest 11/11`.

---

### ВОЛНА 2: ДЕЙСТВИЕ = СПОСОБНОСТЬ (`Д1–Д6`), ШУТЕР (`Ш3/Ш6`) И ЗАРЯД В `ItemSlot::pad_` (Линия Б)

##### `T-14` — `Д1`: Единая дверь начала действия `act_begin` и расширение `data/actions.csv`
- **Базис:** `Б7` | **Линия:** Б | **Depends:** —
- **Суть:** Добавить в `data/actions.csv` колонки `slot`, `delivery`, `contact_e3`, `cost_stat`, `cost_val`, `effects`, `deed_verb`, `pose`; ввести одну дверь `act_begin` в `src/game/action.{h,cpp}` и перевести на неё все 6 существующих стартёров (`ranged_step`, `player_throw_step`, `player_melee_step`, `mob_attack_step`, `mob_spawn`, `serve_start`).
- **Файлы:** `[MODIFY] data/actions.csv`, `tools/gen_action_table.py`, `src/game/action_table.{h,cpp}`, `src/game/action.{h,cpp}`, `src/game/combat.cpp`, `src/game/mob_spawn.cpp`, `src/game/serve.cpp`.
- **Ступень S33:** `action_table` (`T`), `action` (`L7`), дельта `0/0/0/0`.
- **Ловушки:** Поведение на шаге `Д1` обязано остаться **бит-в-бит** прежним — не смешивать с балансом `Д2`! Генератор обязан проверять все ссылки `effects` и `deed_verb` по `effects.csv`/`verbs.csv`.
- **Живой пруф:** `--shot` этажа 6 до и после — счётчики боёв, утоления и пины `game_test` совпадают бит-в-бит; `ctest 11/11`.

##### `T-15` — Заряд экземпляра в `ItemSlot::pad_` → `charge` (`src/game/inventory.h:33`, сейв +1)
- **Базис:** `Б7, Б20` | **Линия:** Б (сейв-версия согласуется) | **Depends:** `T-14`
- **Суть:** Переименовать 8-й байт клетки сумки `ItemSlot::pad_` в `std::uint8_t charge = 0;` (`sizeof(ItemSlot)` остаётся 8 Б, `kItemSlotWire`: `7 → 8 Б`) и хранить там патроны в магазине огнестрела и заряд фонарика, чтобы они переживали `fold_back`, бартер, ящики и смерть!
- **Файлы:** `[MODIFY] src/game/inventory.h`, `src/game/combat.cpp`, `src/game/barter.cpp`, `src/game/save.{h,cpp}`, `src/app/main.cpp`.
- **Ступень S33:** `inventory` (`K`), дельта `0/0/0/0`.
- **Ловушки:** Проверить все места сравнения слотов при стаковании (`inventory_give`): заряженный ствол (одиночный, `stackMax = 1`) не стакуется, но при переносе между сумкой/ящиком/трупом `charge` обязан ехать вместе с `condition`!
- **Живой пруф:** Зарядить 7 патронов в ПМ → положить в ящик → F5/F9 → достать → в магазине ровно 7 патронов; `ctest 11/11`.

##### `T-16` — Срез `U5` + `U6` (`faction: 14→8`): `HostilityMask` (`T`) поверх живой `Faction::Own` + `LastAttacker`
- **Базис:** `Б7, Б9` | **Линия:** Б | **Depends:** `T-14`
- **Суть:** Ввести 8-байтный POD `HostilityMask` (`T`, обновляется ступенью `L8` из `FactionRelations` на каждом изменении/загрузке) и личный слот обидчика `LastAttacker` (`L7`, CANON S27.17 п.4 — гаснет со сменой этажа, свидетели не заражаются!). Отвязать `perceive.cpp` от `faction_relations.h`.
- **Файлы:** `[NEW] src/game/hostility_mask.h`, `[MODIFY] src/game/faction_relations.{h,cpp}`, `src/game/perceive.{h,cpp}`, `src/game/combat.cpp`, `src/app/main.cpp`, `tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Точный контракт:** `GIGA_ROW_BYTES(giga::game::HostilityMask, 8);` `GIGA_ROW_BYTES(giga::game::LastAttacker, 16);` (опора на уже существующую **`Faction::Own = 5`** в `faction.h:16`!).
- **Ступень S33:** `hostility_mask` → `T`. Ведомость: **`up: -1` (`U6`), `faction: 14 → 8`, `cycle: 25 → 24`** (`faction_relations` выходит из цикла!).
- **Ловушки:** Обновлять `HostilityMask` при `reset()`, `add_mutual()` И `perform_load_run()`!
- **Живой пруф:** `ctest ladder` фиксирует `faction=8`, `faction_relations` вне цикла; агрессия и ответный огонь по `LastAttacker` работают; `ctest 11/11`.

##### `T-17` — `Д2` (= `Ш3 + Ш1`): Жители реально стреляют, бьются и наживают опыт (снос `faction_feud_step`, срез `U5`)
- **Базис:** `Б7` | **Линия:** Б | **Depends:** `T-15`, `T-16`
- **Суть:** Дать вооружённым жителям честный бой: починить `p.armed` (ствол без патронов ≠ огнестрел!), ввести бой в сумму S13.2 и переставить боевой ранг в `SteerRank` выше `Errand`/`Patrol` и ниже `Flee` (заменив `Feud`, не переполняя 8-битный `quitRanks`!), писать живой `Aim@look.h` + `HandTrigger` с проверкой `sub_march` и защитой от дружественного огня (боковой стрейф!), драку без ствола пустить строкой `swing` через `Д1`. **Снести** `faction_feud_step`, `npc_seeks_fight`, `kFeudRadius`, `kFeudShare` (заодно срезав `U5`!).
- **Файлы:** `[MODIFY] src/game/ai.{h,cpp}`, `src/game/perceive.{h,cpp}`, `src/game/guide.{h,cpp}`, `src/game/combat.cpp`, `src/game/faction_relations.{h,cpp}`, `src/game/sight_probe.h`, `src/app/main.cpp`, `tools/ladder_ledger.txt`.
- **Ступень S33:** Ведомость: **`up: -1` (`U5` снят!)**.
- **Ловушки:** Стаггер `sub_march` (4–8 тиков) только для бойцов, уже видящих кандидата в радиусе! Все жители со стволом и патронами стреляют (никакого запрета «мирный не стреляет», ответ владельца 2026-12-02).
- **Живой пруф:** 60-секундный `--shot` на Блейме и Хрущах: в логе `[smert]` по причинам, выстрелы/попадания/мин, время до первого выстрела, расход `ItemSlot::charge` и **`[rpg] нажили опыт K > 0`** у жителей; `ctest 11/11`.

##### `T-18` — `Д4` (= `Ш6`): Доставка колонкой + общий ближний удар по `NpcRef` и `MobRef` + мобий выстрел одной дверью
- **Базис:** `Б7` | **Линия:** Б | **Depends:** `T-17`
- **Суть:** Обобщить `player_melee_step` → `melee_step` (бьёт и `NpcRef`, и `MobRef`, больше не пролетает сквозь жителя в стену!), публиковать `kVerbStrike` из строки `swing`; перевести мобий выстрел (`shot`) на единую доставку `Projectile` и добавить колонку `actions` по имени в `data/mobs.csv`.
- **Файлы:** `[MODIFY] data/mobs.csv`, `tools/gen_mob_table.py`, `src/game/combat.{h,cpp}`, `src/game/action.{h,cpp}`, `src/app/main.cpp`.
- **Ступень S33:** `combat` (`L7`), дельта `0/0/0/0`.
- **Ловушки:** Удар кулаком по живому жителю обязан повесить `LastAttacker` и опубликовать `kVerbStrike` в шину (свидетель S19 немедленно реагирует!).
- **Живой пруф:** Удар кулаком/ломом по жителю на Хрущах наносит урон, вешает `LastAttacker` и вызывает реакцию свидетелей; мобий снаряд летит той же дверью `Projectile`; `ctest 11/11`.

##### `T-19` — `Д5`: Спецмеханики мобов строками `actions.csv` / `effects.csv` + обнуление `GIGA_CONTENT_WALL` (`5→0`)
- **Базис:** `Б5, Б6, Б7` | **Линия:** Б | **Depends:** `T-18`
- **Суть:** Перенести все 5 веток по видам мобов из `main.cpp` (аура споровика, вспышка лампоглаза, реген лоточника в воде, рывок, упор в стену) в строки `data/actions.csv` / `data/effects.csv` на ЛЮБОЕ тело; перенести числа преследования в колонки `data/mobs.csv`; снести **21 мёртвое поведение** из `mob_behaviour.h` и очистить `tools/content_ledger.txt` до `0`!
- **Файлы:** `[MODIFY] data/actions.csv`, `data/effects.csv`, `data/mobs.csv`, `src/game/mob_behaviour.{h,cpp}`, `src/app/main.cpp`, `tools/content_ledger.txt`.
- **Ступень S33:** `mob_behaviour` (`L7`), строго отрицательный `git diff` в `main.cpp` и `mob_behaviour.h`, `GIGA_CONTENT_WALL ledger=0`.
- **Ловушки:** Исправить баг целочисленного округления регена в воде (`int16(1.35*0.13+0.5) == 0`) через честный дробный аккумулятор потока эффекта.
- **Живой пруф:** `source_rules` печатает `GIGA_CONTENT_WALL ledger=0`; в прогоне споровик и лампоглаз бьют и жителей, и игрока одинаково; `ctest 11/11`.

##### `T-20` — `Д6`: Новые строки способностей — лечение `heal`, поза `sit` и пси-действия (`cost_stat=psi`)
- **Базис:** `Б4, Б5, Б7` | **Линия:** Б | **Depends:** `T-19`
- **Суть:** Завести строки `heal` (аптечка/бинт через `serve_start` + поток HP+, **снести `use_best_heal`/`use_heal_item`**!), `sit` (читает существующий `pose_node=seat` из `interactables.csv`!) и пси-способности (20 пси-предметов в `items.csv` называют свои строки и тратят `RpgStats::psi` вместо удара кулаком!).
- **Файлы:** `[MODIFY] data/actions.csv`, `data/effects.csv`, `data/items.csv`, `src/game/quantity.h`, `src/game/effect.{h,cpp}`, `src/game/serve.cpp`, `src/game/equip.cpp`, `src/game/loot.{h,cpp}`, `src/app/main.cpp`.
- **Ступень S33:** `quantity` (`T`), `effect` (`L7`), дельта `0/0/0/0`.
- **Ловушки:** Раненый житель на Хрущах обязан реально лечиться бинтом из сумки или в комнате с аптечками через ту же кнопку/дверь, что игрок!
- **Живой пруф:** `--shot` на Хрущах: `[needs]/[heal]` показывает живое лечение жителей; использование пси-артефакта тратит `RpgStats::psi` и вешает пси-эффект; `ctest 11/11`.

---

### ВОЛНА 3: S32 ВЕЩЬ И НАВЕС (`П1 → П2в`) + ХВОСТ ШВА S16.3 (Линия А+Б)

##### `T-21` — `S32 П1` (срезает `U4`, `cycle: -2`!): Лежащая вещь = проп через `place_prop_at`, снос золотого куба и `thrownPropId`
- **Базис:** `Б1, Б6` | **Линия:** А | **Depends:** `T-15`
- **Суть:** Добавить колонку `prop` в `data/items.csv` (имя модели `data/props.csv`), создать навес `ItemDrop` (`[NEW] src/game/item_drop.h`, `L5`, 8 Б POD), перевести `spawn_pickup` на УЖЕ ГОТОВЫЙ `place_prop_at` + `Renderable::mesh` + массу `mass_g * count`, снести золотой куб (`kPickupHalf`/`kPickupColor`) и `thrownPropId` (брошенная граната = `spawn_pickup` + `ChargeArmed`). Поднять `kFloorFileVersion` (`17u → 18u`, только Линия А!).
- **Файлы:** `[NEW] src/game/item_drop.h`, `[MODIFY] data/items.csv`, `tools/gen_item_table.py`, `data/weapons_ranged.csv`, `src/game/loot.{h,cpp}`, `src/game/room_supply.cpp`, `src/game/combat.cpp`, `src/game/save.{h,cpp}`, `tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Ступень S33:** `item_drop` → `L5`. Ведомость: **`up: -1` (`U4` снят!), `cycle: -2` (`container` и `room_supply` выходят из цикла!)**.
- **Ловушки:** Цикл «выбросил → пнул физикой → F5 → F9 → подобрал» обязан сохранять `[вещь]` 1:1 вместе с `ItemId` экземпляра `Б20` и `ItemSlot::charge`!
- **Живой пруф:** Скриншот 5 выброшенных предметов на Хрущах — лежат 3D-пропы (0 золотых кубов), граната катится и взрывается одной дверью `destroy_prop`; `ctest 11/11`.

##### `T-22` — `S32 П2`: Гнездо руки `grasp` в `BodyParts` (32 части, БЕЗ `HandGrasp`!) + свет фонаря из кисти
- **Базис:** `Б6` | **Линия:** Б | **Depends:** `T-21`
- **Суть:** Поднять `kMaxBodyParts` `8 → 32` (S28.7), дописывать меш вещи из `Equipped` прямо в сегмент гнезда `grasp` внутри `body_pose_step` (через единое якорение S20.3, **никакой отдельной сущности `HandGrasp`!**), ввести `body_socket_world` и перевести свет фонаря (`lights.csv`, **снести литералы `0.28/0.30/0.10` камеры в `main.cpp`!**) и `CarriedBy` в точку кисти любого тела.
- **Файлы:** `[MODIFY] src/ecs/components.h`, `data/prop_forms.csv`, `src/game/body_pose.{h,cpp}`, `src/render/body_instances.cpp`, `src/app/main.cpp`.
- **Ступень S33:** `body_pose` (`L7`), стена `render → Equipped` = 0.
- **Ловушки:** Никаких литералов эмиссива фонаря и никаких хардкодных имён «левая/правая» в коде (S28.7); проверить кап `PropPass` на 4096 телах.
- **Живой пруф:** Скриншот жителя с автоматом и жителя с включённым фонарём в тёмном подъезде — свет реально идёт из точки кисти; `ctest 11/11`.

##### `T-23` — `S32 П2б + П2в`: Носитель камеры руками (S28.6) + выпадение вещи из гнезда при смерти (S28.4)
- **Базис:** `Б6` | **Линия:** А+Б | **Depends:** `T-22`
- **Суть:** Снять в `collect_body_instances` пропуск `CameraTag` (скрывая только сегменты `Driver::Sense` головы; предплечье крутится от `Aim`/`Look`, **никогда** от `CameraTag::pitch`!), и в `finalize_deaths` ронять вещь из `Equipped` пропом (`spawn_pickup`) из `body_socket_world` с сохранением `ItemSlot::charge` ДО копирования сумки в труп.
- **Файлы:** `[MODIFY] src/render/body_instances.cpp`, `src/game/body_pose.cpp`, `src/game/combat.cpp`.
- **Ступень S33:** `combat` (`L7`), дельта `0/0/0/0`.
- **Ловушки:** Удалять слот из `Inventory` СТРОГО ДО копирования сумки в `Container` трупа (иначе дюп — поймает `[вещь]`!).
- **Живой пруф:** Скриншот от 1-го лица с оружием и взглядом на ноги без клиппинга `zNear`; убийство вооружённого жителя роняет ствол с остатком магазина на пол, сумма `[вещь]` 1:1; `ctest 11/11`.

##### `T-24` — Хвост шва S16.3 (`med_apply` 8–12 мс на этаже 4) + аудит встречного шва CPU→GPU
- **Базис:** `Б1` | **Линия:** А | **Depends:** —
- **Суть:** Снять промахи L3/TLB при закрытии пачки 9–11 тыс. страниц на этаже 4 (`NEXT_SESSION.md:218-225`): отсортировать `snapCis_` по индексу слота пула + добавить `_mm_prefetch` (+6 страниц вперёд) в цикле `apply_readback`; при необходимости и с согласия владельца распараллелить закрытие по ядрам через локальный `JobPool*`. Замерить встречный шов CPU→GPU (карв/налив по клетке, двигавшейся на GPU последние `kRbRegions` кадров) и перепроверить шаткость `padLawBreak` в `medium_test`.
- **Файлы:** `[MODIFY] src/render/gpu_medium_pass.{h,cpp}`, `src/world/medium.h`.
- **Ступень S33:** `render`, дельта `0/0/0/0`.
- **Ловушки:** Никакого сжатия пула страниц VRAM посреди сессии и никакого GPU free-list; `medium_test` `4040/4040` обязан проходить стабильно 10/10 прогонов!
- **Живой пруф:** Release `--prof --floor 4` 2400 кадров: `med_apply` p90 и пики закрытия пачки измеримо упали против базы `3.6–4.5 мс / пики 8–12 мс`; `ctest 11/11`.

---

### ВОЛНА 4: КРИЗИС, ДЫХАНИЕ `S31`, САМОСБОР (`З9`) И ЦИКЛ ЗАБЕГА (`З10`)

##### `T-25` — Единая выборка атома у головы и Дыхание (`S31`, `module-language.md` п.8 — ДО разрушительных волн!)
- **Базис:** `Б4, Б5, Б6` | **Линия:** А / Стенд | **Depends:** `T-20`
- **Суть:** Добавить колонку `breathable` в `data/materials.csv` (`1` только у `air`, `0` у воды, дыма, газа, кислоты, тверди) и строку `suffocate` в `data/effects.csv`; любое живое тело раз в 0.25 с проверяет субвоксель в точке своей головы (`body_eye` / сегмент `Driver::Sense`) — не дышится → удушье от `kWorldActor`. В паре с выталкиванием `a7dc7a0d` честно решает завал и затопление!
- **Файлы:** `[MODIFY] data/materials.csv`, `tools/gen_material_table.py`, `data/effects.csv`, `src/game/combat.cpp` (рядом с `material_damage_step`), `src/game/effect.cpp`.
- **Ступень S33:** `combat`/`effect` (`L7`), дельта `0/0/0/0`.
- **Ловушки:** Противогаз (через `requires` в `effects.csv`) защищает от газов/дыма, но НЕ от воды и бетона; мёртвые тела не дышат и не получают повторного урона.
- **Живой пруф:** Погружение головы в воду или завал бетоном на тестовом этаже: через 6–8 с тикает `[эффект] suffocate`, смерть вменяется `kWorldActor`; `ctest 11/11`.

##### `T-26` — `З9а`: Самосбор — расписание `(floorSeed, simTick)` без сброса лифтом + `data/samosbor.csv` + `FloorSpec`
- **Базис:** `Б2, Б15` | **Линия:** Базис / А | **Depends:** `T-25`
- **Суть:** Перевести фазу и вариант Самосбора на детерминированную функцию от `(floorSeed, simTick)` в тиках 125 Гц, снести оба вызова `samosbor_enter_floor` в `main.cpp:2728, 9450` и 17-байтный мс-отсчёт `phaseMs` в сейве (`kSaveVersion` +1); вынести 7 вариантов из литералов `samosbor.cpp` в `data/samosbor.csv` (`tools/gen_samosbor_table.py`, `T`); добавить поля реакции этажа и ростер `MobBand` в `FloorSpec`.
- **Файлы:** `[NEW] data/samosbor.csv`, `[NEW] tools/gen_samosbor_table.py`, `[NEW] src/game/samosbor_table.{h,cpp}`, `[MODIFY] src/game/samosbor.{h,cpp}`, `src/game/floor_spec.h`, `src/game/save.{h,cpp}`, `src/app/main.cpp`, `tools/ladder_rungs.txt`, `tools/check_source_rules.cmake`, `tools/check_csv_columns.cmake`.
- **Ступень S33:** `samosbor_table` → `T`, дельта `0/0/0/0`.
- **Ловушки:** Сохранить монотонную кривую глубины `samosbor_duty01` (S27.17); латч `sealedWaveId` в сейве не даёт одной волне ударить Печатью дважды после F9.
- **Живой пруф:** Уехать на лифте в разгар `Warning`, подождать 35 с и вернуться — на этаже честно идёт `Active`, а не сброшенный таймер; `ctest 11/11`.

##### `T-27` — `З9б`: Укрытие эффектом зоны (`S29 Ш3`) + Печать всем от `kWorldActor` + щит `ProtectMask` на добавление
- **Базис:** `Б5, Б15` | **Линия:** Базис / А | **Depends:** `T-26`
- **Суть:** Снести `bool playerSheltered = false;` (`main.cpp:4956`)! Ввести `room_is_sheltered` (`L6`: `kRoomTagHermetic` + все двери комнаты закрыты по `door_closed`), давать стоячий эффект `hermetic_shelter` ЛЮБОМУ живому телу внутри; на печати `tr_.sealed` бить от `kWorldActor` ВСЕ живые тела вне укрытия (пси через дверь эффекта!); расширить `ProtectMask` на запрет **добавления** атомов любым писателем.
- **Файлы:** `[NEW] src/game/shelter.h`, `[MODIFY] data/effects.csv`, `src/world/destruct.cpp`, `src/world/matter_stamp.h`, `src/game/samosbor.{h,cpp}`, `src/app/main.cpp`, `tools/ladder_rungs.txt`.
- **Ступень S33:** `shelter` → `L6`, дельта `0/0/0/0`.
- **Ловушки:** Житель в герме при открытой гермодвери НЕ укрыт — закрыл дверь → укрыт; проверять это и для жителя, и для носителя камеры.
- **Живой пруф:** `--shot` этажа 6 с форсированной волной Самосбора: жители вне гермы получают Печать от `kWorldActor`, в закрытой герме — 0 урона; попытка пролить материю внутрь `ProtectMask` отвергается; `ctest 11/11`.

##### `T-28` — `З9в`: `GeomWriter::Samosbor` (`L1`), 7 видов волн по данным, `NetworkField` + живой LOS-гейт `samosbor_census`
- **Базис:** `Б15` | **Линия:** А | **Depends:** `T-27`
- **Суть:** Добавить строку `GeomWriter::Samosbor` в `kGeomWriterRows@src/game/geom_writer.h` (рантайм-штамп/пролив/коррозия волны с долгом мира S20.4, строго обходя `ProtectMask`), оживить 7 вариантов `data/samosbor.csv` (`Wet`, `Electric` через `NetworkField@src/game/network.h`, `Meat`, `Maronary`, `Istotit`, `Veretar`; старый `PowerGridState` вырезан `6e359f3c`) и пробудить спящий LOS-гейт в `samosbor_census@samosbor.h:269` через `sub_march@world/los.h`.
- **Файлы:** `[MODIFY] src/game/geom_writer.h`, `src/game/samosbor.{h,cpp}`, `src/game/network.{h,cpp}`, `src/app/main.cpp`.
- **Ступень S33:** `geom_writer` (`L1`), `samosbor` (`L7`), дельта `0/0/0/0`.
- **Ловушки:** Не звать `samosbor_fog_tick` под `if (samosbor_active(st))` (классическая ловушка утечки ~470 голов при `activeEnded`!); `sub_march` в `samosbor_census` только для уже отфильтрованных `withinOuter`.
- **Живой пруф:** Прогон `Wet` / `Electric` / `Veretar` волн: в `[fog]` `withLos > 0` работает, в `Wet` льются лужи, в `Electric` гаснут щитки, гермокомната нетронута; `ctest 11/11`.

##### `T-29` — `З10`: Цикл Забега (`Б16`: 4 точки автосейва, экран смерти → меню → продолжить) + решение коллизии `F9` / `Б20`
- **Базис:** `Б16, Б20` | **Линия:** Базис / А | **Depends:** `T-01`, `T-13`, `T-26`
- **Суть:** Посадить 4 автосейва (`save_run_now` + `flush_floor_write()` + `items.sav`): (1) старт нового забега, (2) прибытие лифтом, (3) окончание волны Самосбора, (4) чистый выход из окна и новая кнопка «В главное меню» в паузе. **Никогда не сохранять на смерти!** При смерти по умолчанию открывать экран смерти (причина, такты, место в `[rank]`) → «Продолжить с автосейва» / «В главное меню» (вселение — отдельный режим). Закрыть с владельцем коллизию `F9` + уникальные ключи `Б20` (сейф как разрушимая материя ИЛИ транзакционный `pending_floors/`).
- **Файлы:** `[MODIFY] src/app/save_io.{h,cpp}`, `src/app/ui_screens.{h,cpp}`, `src/app/main.cpp`.
- **Ступень S33:** `src/app` (`S`), дельта `0/0/0/0`.
- **Ловушки:** После «В главное меню» → «Новая игра» ни одна переменная прежнего забега (желания, таймеры, `NetworkField`) не должна протечь в новый слот!
- **Живой пруф:** Начать забег → пройти 20 м (без лифта!) → погибнуть → нажать «Продолжить» → забег жив со стартового автосейва; закрыть окно крестиком → перезапустить → позиция и сумка сохранены; `ctest 11/11`.

##### `T-30` — Поатомный слой тел `BodyAtomLayer` (STRICTLY CANON S31 — без OBB/AABB-костылей!)
- **Базис:** `Б4, Б7` | **Линия:** Б | **Depends:** `T-22`, `T-25`
- **Суть:** Построить разреженный 8³ субвоксельный слой тел (`[NEW] src/world/body_atom_layer.{h,cpp}`, по образу `StainField`), в который штампуются сегменты `BodyParts`, рагдоллы и пропы (спящие — 1 раз при засыпании), и подключить его в единый `sub_march@src/world/los.h`: пуля и ближний удар честно попадают в конкретный субвоксель головы/ноги/руки/трупа/пропа!
- **Файлы:** `[NEW] src/world/body_atom_layer.{h,cpp}`, `[MODIFY] src/world/los.{h,cpp}`, `src/game/combat.cpp`, `src/app/main.cpp`.
- **Ступень S33:** `src/world` (`L1`), стена `world → game` строго **0** (слой хранит только `uint32_t ownerTag` без игровых типов!).
- **Ловушки:** Жёстко мерить время растрирования бодрых тел (`< 0.4 мс/тик` на 400 тел на Хрущах); попадание по голове вешает крит/контузию через `effects.csv`, по ноге — перелом/замедление.
- **Живой пруф:** Выстрелы в голову и в ногу на Хрущах дают разные эффекты по реальным субвокселям сегментов, труп честно ловит пулю; `ctest 11/11`.

---

### ВОЛНА 5: ЭКОНОМИКА (`З1в-3`, `З1г`), МАНЕКЕН (`З11`), КАЛЕНДАРЬ/МАКРОПОП (`З12`) И ИИ-МОДУЛИ (`Б19`)

##### `T-31` — `З1в-3`: Ящики и наличные единым законом `loot_roll` (`cash_pct`, снос `roll_in_room`)
- **Базис:** `Б18` | **Линия:** Базис | **Depends:** —
- **Суть:** Перевести 4 вида ящиков (`PublicBox`, `RoomStash`, `Safe`, `WeaponCrate`) на строки `data/loot_profiles.csv` с новой колонкой `cash_pct`, снести `roll_in_room`, `kContainerCapPct` и `roll_cash` из `container.cpp` (закрыв дыру «ствол без патронов» и «90% тайника — одни купюры»).
- **Файлы:** `[MODIFY] data/loot_profiles.csv`, `tools/gen_loot_profile_table.py`, `src/game/loot_roll.{h,cpp}`, `src/game/container.{h,cpp}`.
- **Ступень S33:** `loot_roll` (`P`), `container` (`L5`), дельта `0/0/0/0`.
- **Ловушки:** Не сломать размещение уникальных ключей сейфов `Б20` в незапертых ящиках этажа (`--action zamok`!).
- **Живой пруф:** Прогон вне-деревного замера 4000 бросков на этажах 6/0/−26/−50 против базы §Б18: 0% стволов без патронов, адекватная доля наличных, `[замок]` 8/8; `ctest 11/11`.

##### `T-32` — `З1г`: Крафт без легаси (оживить 214/443 рецептов, `inventory_give`, банк у записи, чистка `suite_craft`)
- **Базис:** `Б18` | **Линия:** Базис | **Depends:** `T-15`
- **Суть:** Починить мёртвое с `ed0ef4d3` изучение чертежей (заявкой окна в сим), заменить `slot_for_one` на `inventory_give` (новый предмет больше не портится об изношенную стопку!), перенести банк материалов крафта с синглтона забега на запись пула (`NpcPool`, сейв +1), убрать 14 мёртвых источников и переписать пины контента в `suite_craft` на свойства.
- **Файлы:** `[MODIFY] src/game/craft.{h,cpp}`, `src/game/npc_pool.{h,cpp}`, `src/game/save.{h,cpp}`, `src/app/craft_ui.h`, `src/app/main.cpp`, `tests/suite_craft.inl`.
- **Ступень S33:** `craft` (`L5`), `npc_pool` (`P`), дельта `0/0/0/0`.
- **Ловушки:** Проверить пробу «добавил новую строку в `data/items.csv` → перегенерировал → `ctest 11/11` зелёный без правки тестов!».
- **Живой пруф:** Изучить чертёж в игре → тир вырос, рецепты разблокировались, скрафченный предмет имеет `condition == 255`; `ctest 11/11`.

##### `T-33` — Шов `M2` (`floor_arrival`) + `З11` Манекен этажа (`Б14`) + первый тестовый этаж черты заморозки (`Б1`)
- **Базис:** `Б1, Б14` | **Линия:** Стенд / А | **Depends:** `T-01`, `T-12`
- **Суть:** Свести 4 копии сборки прибытия в `main.cpp` в одну дверь `src/app/floor_arrival.{h,cpp}`; добавить `<модуль>_slots(floor, seed, out)`, `MobBand` в `FloorSpec`, теги `kRoomTagMobs`/`kRoomTagNpcs` (снести мёртвый `kRoomTagNest`); собрать **доказательный тестовый этаж только глаголами `floor_window.h`** + цепочку «слот сюжетной записи → диалог `З8` → квест `З7` → перк `З5`» с нулём правок ядра!
- **Файлы:** `[NEW] src/app/floor_arrival.{h,cpp}`, `[MODIFY] src/game/floor_window.h`, `src/game/floor_spec.h`, `src/game/room.h`, `src/game/population.{h,cpp}`, `src/game/mob_spawn.cpp`, `src/app/main.cpp`.
- **Ступень S33:** `M` и `S`, дельта `0/0/0/0`.
- **Ловушки:** Слоты манекена обязаны вызываться на КАЖДОМ входе на этаж (как `rooms_declare`), а не только на первой генерации (мобы и позиции тел в дампе не лежат!).
- **Живой пруф:** Заход на тестовый этаж: сюжетный NPC сидит в своём слоте, выдаёт и принимает цепочку желаний `З7`/`З8`, `[voploshenie]` 0 в воздухе; `ctest 11/11`.

##### `T-34` — `З12а` + срезы `U7`/`U8` (`faction: 8→0, up: →0`!): Календарь `2^8 / 2^18 / 2^19 / 2^22` + развязка Макропопа
- **Базис:** `Б2, Б17` | **Линия:** Базис / А | **Depends:** `T-16`, `T-21`
- **Суть:** Перевести `macro_sim` и `core/watch.h` на календарь степеней двойки от `simTick` (шаг `2^8`, смена `2^18`, свет `2^19`, год `2^22 ≈ 9.32 ч`, снос `daysPerTick=7` и `kMacroPeriodTicks=250`), и одновременно развязать `macro_sim` от `faction_relations` (`MacroFactionMatrix` POD 72 Б) и `population` от `floor_gen` (`groundZ` параметром) — **полностью обнулив `up` и `faction` в ведомости Лестницы!**
- **Файлы:** `[MODIFY] src/core/watch.h`, `src/game/macro_sim.{h,cpp}`, `src/game/population.{h,cpp}`, `src/game/floor_stream.cpp`, `src/app/main.cpp`, `tools/ladder_ledger.txt`.
- **Ступень S33:** Ведомость: **`up: → 0`, `faction: 8 → 0`** (остаётся только чистый цикл внутри `L7`!).
- **Ловушки:** Сохранить бит-в-бит детерминизм хешей макросима; не ломать смену фаз щитка `watch_light_phase`.
- **Живой пруф:** `ctest ladder` показывает `up=0 faction=0`; `[macro]` печатает шаг `2^8` и длину года ~9.32 ч; `ctest 11/11`.

##### `T-35` — `З12б`: Бюджетная $O(\text{budget})$ демография на 1M записей + фоновый опыт О3 (`live`/`travel`) + защита `NpcDesign`
- **Базис:** `Б17` | **Линия:** Базис / А | **Depends:** `T-07`, `T-34`
- **Суть:** Заменить O(N) скан всего пула на кольцевой курсор `demographyCursor_` по `4096` записей/шаг (`< 0.08 мс` на 1 000 000 записей!) с точной $\Delta$-смертностью и пропуском `NpcDesign`; добавить глаголы `live` и `travel` в конец `data/verbs.csv` и начислять фоновый опыт О3 той же дверью `award_xp` (+ трата очков `npc_spend_attrs`/`npc_spend_perks` по `perk_free_mask`).
- **Файлы:** `[MODIFY] data/verbs.csv`, `src/game/macro_sim.{h,cpp}`, `src/game/embody.cpp` (catch-up при воплощении), `src/game/save.{h,cpp}`.
- **Ступень S33:** `macro_sim` (`P`), дельта `0/0/0/0`.
- **Ловушки:** Проверить калибровку владельца: за 1 сим-год фоновый житель доходит до ~10-го уровня; записи с `NpcDesign` не умирают от старости никогда!
- **Живой пруф:** Прогон макросима на 1 000 000 записей: шаг `< 0.08 мс`, за симулированный год средний уровень живой записи ≈ 10, `0` умерших `NpcDesign`; `ctest 11/11`.

##### `T-36` — `Б19а`: ИИ-модули профессий поверх суммы S13bis (6 профилей) + снос 13 полиномов `score_intents`
- **Базис:** `Б19` | **Линия:** Б | **Depends:** `T-17`, `T-20`
- **Суть:** Завести реестр ИИ-модулей профессий (`[NEW] src/game/ai_module.{h,cpp}`, `L7`, 1-байтная колонка `aiMod_` в `NpcPool`): *Обыватель*, *Медик*, *Ликвидатор*, *Торговец*, *Мародёр*, *Техник* — каждый добавляет слагаемые в `demand[kVerbCount]` одной суммы `place_pick`; после подтверждения замером вырезать 13 устаревших полиномов `score_intents` из `ai.cpp`!
- **Файлы:** `[NEW] src/game/ai_module.{h,cpp}`, `[MODIFY] src/game/npc_pool.{h,cpp}`, `src/game/place.{h,cpp}`, `src/game/ai.{h,cpp}`, `src/game/serve.cpp`, `src/game/save.{h,cpp}`, `tools/ladder_rungs.txt`.
- **Ступень S33:** `ai_module` → `L7`, отрицательный дифф в `ai.cpp`.
- **Ловушки:** Первый модуль (*Обыватель*) обязан воспроизводить сегодняшнего жителя бит-в-бит; Медик, лечащий другого, публикует `kVerbHeal` (поднимая отношения при свидетелях!).
- **Живой пруф:** 60-секундный `--shot` на Хрущах: `[ai]` показывает распределение по 6+ разным глаголам (`work/heal/trade/patrol/profit/craft`), техник чинит выбитый щиток, в покое >85% идут шагом; `ctest 11/11`.

##### `T-37` — `Б19б`: Замыкание 6 слагаемых `RoomRecord` (8→16 Б), чтение `RoomRecord::rep` и слухи с `vendor_kind_for`
- **Базис:** `Б19` | **Линия:** А+Б | **Depends:** `T-28`, `T-36`
- **Суть:** Расширить `RoomRecord@src/game/room.h` до 16 Б (`light01`, `hazard01`, `panic01` с демпфированием $\alpha=0.65 < 1$, `hostileMask`, `doorCount`/`doorClosed`), подключить штраф отрицательной `RoomRecord::rep` в `place_cost` (мирные обходят кровавые комнаты, мародёры тянутся!), и запитать `rumour.h` от уже существующей `vendor_kind_for@src/game/vendor.h:57`.
- **Файлы:** `[MODIFY] src/game/room.{h,cpp}`, `src/game/place.cpp`, `src/game/rumour.cpp`, `src/app/main.cpp`.
- **Точный контракт:** `GIGA_ROW_BYTES(giga::game::RoomRecord, 16);`
- **Ступень S33:** `room` (`L2`), `place` (`L7`), `rumour` (`L8`), дельта `0/0/0/0`.
- **Ловушки:** Спектральный радиус распространения паники между соседними комнатами строго $< 1$ — никакой вечной панической лавины!
- **Живой пруф:** После перестрелки в жилой комнате её `rep` падает и мирные обходят её, а при выбитом щитке (`light01 -> 0`) туда стягиваются мобы; `ctest 11/11`.

---

### ВОЛНА 6: ФИНАЛ ЛЕСТНИЦЫ S33 (`0/0/0/0`), `CabinManifest`, GPU `freeBankBuf_`, ФИЗИКА §64в И ШВЫ `M3/M6`

##### `T-38` — Срез `U1` + `U2` + `ActorKey` (`T`, 4 Б): перевод `container` и `prop_system` → `room_supply` на `EventBus`
- **Базис:** `Б1, Б9` | **Линия:** А | **Depends:** `T-05`
- **Суть:** Убрать включения вверх `container.cpp → room_supply` (`U1`) и `prop_system.cpp → room_supply` (`U2`) через публикацию `ItemTransferred` / `PropDetached` в нейтральную шину `EventBus` (`B`) и проход `room_supply_drain_step` (`L6`) ДО `place_pick`; заодно ввести 4-байтный `ActorKey` (`T`) для снятия коллизии `NpcId` vs `entt::entity` в `Noise::actor`.
- **Файлы:** `[NEW] src/game/actor_key.h`, `[MODIFY] src/game/event_bus.h`, `src/game/noise.h`, `src/game/container.cpp`, `src/game/prop_system.cpp`, `src/game/room_supply.{h,cpp}`, `src/app/main.cpp`, `tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Ступень S33:** `actor_key` → `T`. Ведомость: **`up: -2` (`U1`, `U2` сняты!)**.
- **Живой пруф:** `--shot` этажей 4/5/6: отпечаток `[запас]` совпадает с оракулом `rooms_supply_rebuild` бит-в-бит; `ctest 11/11`.

##### `T-39` — Срез `U3` (`cycle: -1`): вынос рагдолла и переноски тел из `prop_system` (`L4`) в `body_pose` (`L7`)
- **Базис:** `Б1` | **Линия:** А+Б | **Depends:** `T-38`
- **Суть:** Перенести функции ступени тел (`spawn_form_segments`, `carry_nearest_body`, `drop_carried`, `destroy_body_segments`) из `prop_system.{h,cpp}` (`L4`) в `body_pose.{h,cpp}` (`L7`), выведя `prop_system` из цикла!
- **Файлы:** `[MODIFY] src/game/prop_system.{h,cpp}`, `src/game/body_pose.{h,cpp}`, `src/game/combat.cpp`, `src/game/embody.cpp`, `src/app/main.cpp`, `tools/ladder_ledger.txt`.
- **Ступень S33:** Ведомость: **`up: -1` (`U3` снят!), `cycle: -1` (`prop_system` вышел из цикла!)**.
- **Живой пруф:** Убийство, рагдолл и переноска трупа работают идентично до правки; `ctest 11/11`.

##### `T-40` — Распил внутреннего цикла `L7` (`ladder.md` §3 п.16) → **`GIGA_LADDER=PASS wall=0 up=0 cycle=0 faction=0`**!
- **Базис:** `Б1` | **Линия:** А+Б (после `T-17` и `T-39`) | **Depends:** `T-17`, `T-34`, `T-39`
- **Суть:** Закрепить внутренний порядок ступени тел (Тело `body_id.h` + `damage_door` → Восприятие → Решение → Действие → Вид): вынести общие POD-теги `NpcRef/MobRef/Dead/Corpse/kWorldActor/entity_health/Decider/kImpactFreeSpeed` в `body_id.h`, отделить чистую дверь `apply_damage/apply_heal`, развязать `samosbor ↔ mob_spawn`, `place ↔ serve` (через `Acting`) и вырезать обратные вызовы ИИ из `combat.cpp`. **Обнулить `tools/ladder_ledger.txt` до `0/0/0/0`!**
- **Файлы:** `[NEW] src/game/body_id.h`, `[MODIFY] src/game/{combat,embody,mob_spawn,ai,guide,impact,samosbor,place,serve,look,needs,encumbrance,perceive,settle,loot,wander,patrol,hunt}.{h,cpp}`, `tools/ladder_rungs.txt`, `tools/ladder_ledger.txt`.
- **Ступень S33:** **`wall=0 up=0 cycle=0 faction=0`** — пустая ведомость становится вечной стеной на все будущие коммиты!
- **Живой пруф:** 60-секундный `--shot` Хрущи + Блейм: все счётчики `[rpg]`, `[темп]`, `[smert]`, `[вещь]` совпадают с базой; `ctest 11/11`.

##### `T-41` — Шов `M3` (`lift_machine`) + `CabinManifest` 2×2 лифта (попутчики, мобы, трупы, гранаты едут вместе!)
- **Базис:** `Б1, Б17` | **Линия:** А | **Depends:** `T-21`, `T-33`
- **Суть:** Вынести автомат `LiftRide` из `main.cpp` в `src/app/lift_machine.{h,cpp}`, переименовать `dir → floorDelta` в `ride_elevator`, унифицировать `shotRide` и посадить **`CabinManifest`** (`[NEW] src/game/cabin_manifest.h`, `L7`, `CabinPassenger` = 36 Б POD, до 64 пассажиров + целые цепи `RigidBody::chain` + `InLiftTransitTag` чтобы `save_floor` не дублировал груз!).
- **Файлы:** `[NEW] src/game/cabin_manifest.h`, `[NEW] src/app/lift_machine.{h,cpp}`, `[MODIFY] src/game/elevator.{h,cpp}`, `src/game/floor_stream.cpp`, `src/game/save.cpp`, `src/app/main.cpp`, `tools/ladder_rungs.txt`, `CMakeLists.txt`.
- **Ступень S33:** `cabin_manifest` → `L7`, `lift_machine` → `S`. Дельта `0/0/0/0`.
- **Ловушки:** Тороидальный захват объёма кабины 3×3×3 через `wrap_delta3`; прописка живых попутчиков на новый этаж `pool.set_floor(id, dstFloor)`; камеру не крутить, открывать реальную створку `LiftEntrance::side` нового этажа!
- **Живой пруф:** Завести напарника (`Faction::Own`), бросить на пол автомат `П1` и взведённую гранату в кабину → приехать на этаж 4 → все трое (и обломки) прибыли вместе, на этаже 6 дубликатов 0; `ctest 11/11`.

##### `T-42` — GPU-аллокатор S16.9 (`freeBankBuf_` + GPU `atomicAdd`, снос `open_frontier` R=6) + 186 216 атомов S16.10
- **Базис:** `Б1` | **Линия:** А | **Depends:** `T-24`
- **Суть:** Заменить CPU-скан `open_frontier` R=6 (4–8 мс и пустые спекулятивные air-страницы) на CPU-банк свободных слотов `freeBankBuf_` (4096 слотов из `SubField::free_list_`, занулённых `kModeFill`) + `atomicCompSwap`/`atomicAdd` в `medium_sim.comp` + `allocLogDev_` → `SubField::bind_preallocated_slot` (строго БЕЗ GPU free-list и БЕЗ сжатия пула VRAM!); закрыть 186 216 немаскированных статических атомов в генераторах этажей (`floor_awaken` + `world_test`).
- **Файлы:** `[MODIFY] shaders/medium_sim.comp`, `src/render/gpu_medium_pass.{h,cpp}`, `src/world/sub_field.h`, `src/world/floor_awaken.cpp`, генераторы `src/game/floors/*`.
- **Ступень S33:** `world`/`render`/`M`, дельта `0/0/0/0`.
- **Ловушки:** Fallback на существующий Ход E (`pageReqDev_`) при исчерпании 4096 слотов за кадр; `medium_test` `4040/4040` зелёный 10/10 прогонов!
- **Живой пруф:** `--prof --floor 4` 2400 кадров: `applyFrontierMs` = `0.0 мс`, пул страниц держит плато, `0` немаскированных статических атомов на этажах 4/5/6; `ctest 11/11`.

##### `T-43` — Физика §64в (`chain_sleep_step` + двухфазное статическое трение) и структурное обрушение плит (`structural_stress`)
- **Базис:** `Б1` | **Линия:** А | **Depends:** `T-42`
- **Суть:** Добавить синхронное усыпление цепи трупа `chain_sleep_step` в `src/sim/rigid.cpp`; замерить суррогат `ContactCache` (4096 слотов, допуск `< 0.08 мс/тик` на 512 телах) и при зелёном замере включить warm-start трения покоя Кулона от `material_hardness`; добавить `structural_stress` (`L1`, по грязным клеткам карва вдоль `regime_down` и `ProtectMask`) с порционным обрушением перекрытий в `kMatRubbleOf[mat]` ($\le 256$ клеток/тик).
- **Файлы:** `[NEW] src/world/structural_stress.{h,cpp}`, `[MODIFY] src/sim/rigid.{h,cpp}`, `src/world/destruct.cpp`.
- **Ступень S33:** `src/world`, `src/sim`, дельта `0/0/0/0`.
- **Ловушки:** 100% изотропность по `regime_down` (S1 — никаких `z - 1`!); `ProtectMask` (шахты лифтов и гермы) никогда не обрушается!
- **Живой пруф:** Стенд склона (ящик стоит на 25° бетона и съезжает на 38°), плотная куча трупов спит, подрыв опорных колонн хрущёвки плавно обрушивает плиту без хитчей; `ctest 11/11`.

##### `T-44` — Шов `M6` (`src/app/sim_loop.{h,cpp}`) и финальная проверка черты заморозки ядра S34 (`Б1–Б20`)
- **Базис:** `Б1–Б20` | **Линия:** А | **Depends:** `T-29`, `T-33`, `T-40`, `T-41`
- **Суть:** Вынести тело фиксированного сим-шага 125 Гц из `main.cpp` в чистый `src/app/sim_loop.{h,cpp}` с явным `SimCtx&` (порядок проходов ядра читается на одном экране, `main.cpp` похудел ниже 2 500 строк!), и провести сквозной контрольный прогон всех 20 форм `Б1–Б20` на Хрущах, Блейме, Падике и тестовом этаже черты заморозки.
- **Файлы:** `[NEW] src/app/sim_loop.{h,cpp}`, `[MODIFY] src/app/main.cpp`, `CMakeLists.txt`, `markoaudit/plans/core-closure.md`, `Docs/MASTER_PLAN_BACKEND_AND_SYSTEMS.md`.
- **Ступень S33:** `GIGA_LADDER=PASS wall=0 up=0 cycle=0 faction=0`.
- **Живой пруф:** Все 20 строк `Б1–Б20` в `core-closure.md` отмечены «ЕСТЬ», сквозная тестовая цепочка (этаж окном → слот → диалог → квест-бартер → перестрелка с опытом → Самосбор → лифт 2×2 с напарником → автосейв) пройдена в живом бинарнике с нулём правок ядра; `ctest 11/11`.

---

## 9. ПРОТОКОЛ ЖИВОГО ПЛАНА, ПРАВИЛО ДВУХ ЛИНИЙ И ЗАКОНЫ `GIGA_COMMENTS` / `GIGA_TESTS`

Чтобы этот документ не протух через неделю (как случилось со старыми планами), каждый исполнитель работает по одному короткому ритуалу:

### 9.1. Алгоритм закрытия любого тикета (`T-01` .. `T-44`)
1. **Сверка перед кодом:** `git fetch && git rebase origin/main`, проверить статус тикета и его элемента `Б#` в `core-closure.md` §1 и в этом файле. Если задача касается чужой линии или поднимает `kFloorFileVersion` — короткое согласование с хозяином линии ДО кода.
2. **Один тикет = один чистый коммит прямо в `main`:**
   - Никаких обходных путей рядом со старым кодом: закладка новой формы (`З7`, `З8`, `З9`, `Д1–Д6`, `П1`) **сносит своего предка в том же коммите** (`core-closure.md` §0 п.6).
   - Любая правка `data/*.csv` сопровождается регенерацией `tools/gen_*.py` в том же коммите (`tables_fresh` + `csv_columns` зелёные).
   - Новый модуль `src/game` → строка в `tools/ladder_rungs.txt`; срезал нарушение → вычеркнул строку в `tools/ladder_ledger.txt`.
3. **Законы `GIGA_COMMENTS` и `GIGA_TESTS` (обязательно на каждом коммите!):**
   - В `src/` + `shaders/` потолок комментариев сегодня **`3631/3632`** (запас 1 строка!). Разрешены **только 3 однострочника**: (1) вывод числа у константы, (2) почему такая ширина/знак типа, (3) ловушка «так, а не иначе, потому что сломается X». Никаких шапок файлов, дат, номеров §/S и пересказа очевидного кода.
   - Список тестов (`71` файл в `tests/`, `11` `add_test`) **закрыт**. Новый тест-файл или `add_test` — только с прямого согласия владельца. Вместо тестов-пустышек ставь **`static_assert`** прямо в коде игры и гоняй живой прибор (`--shot` / `--action`) с числом в логе!
4. **Честный DoD (§90.1) и синхронное обновление плана:**
   - Прогнать `ctest` (`11/11`, 0 предупреждений компилятора!) + **живой прогон игры с приборным числом из графы «Живой пруф»** + прогнать минимум 1 мутацию (сломать инвариант → убедиться, что прибор/гейт покраснел → откатить).
   - **В том же коммите** пометить тикет как **`[DONE <short-sha>]`** в этом файле, обновить таблицу §1 в `markoaudit/plans/core-closure.md` и запустить `cmake --build build --target docs_sync` (если правился `SKELETON.md`).

### 9.2. Разграничение зон (Правило Двух Линий + Стенд + Базис)
- **Свой worktree и свой `build/` на каждую параллельную линию** (никогда не компилировать и не запускать `glslc`/`ctest` вдвоём в одном `build/`!).
- **Базис (`З7–З10, З12, З1в-3, З1г`):** `wish`, `quest_table`, `dialogue_table`, `conversation`, `condition*`, `object_ref`, `item_instance`, `barter`, `loot_roll`, `craft`, `macro_sim`, `samosbor`.
- **Линия А (ядро материи, вещи П1, шов S16.3, CPU-хотфиксы, `kFloorFileVersion`):** `prop_system`, `item_drop`, `room_supply`, `door*`, `zone_nav`, `gpu_medium_pass`, `medium_sim.comp`, `save`, `elevator`, `cabin_manifest`, `floors/*`. **Только Линия А (или по прямому согласию с ней) поднимает `kFloorFileVersion`!**
- **Линия Б (действия `Д1–Д6`, шутер `Ш3/Ш6`, меши и П2–П2в):** `action*`, `effect*`, `ai*`, `combat`, `look`, `perceive`, `guide`, `body_pose`, `equip`, `embody`, `mob_behaviour`, `src/render/*`, `shaders/*` (кроме `medium_sim.comp`).
- **Стенд (`Б1`, `Б14` / `З11`):** `floor_window`, `floor_spec`, `matter_stamp`, тестовые этажи.
- **Общие горячие файлы** (`src/app/main.cpp`, `src/ecs/components.h`, `CMakeLists.txt`, `tools/ladder_ledger.txt`, `tools/ladder_rungs.txt`, `SKELETON.md`, `core-closure.md`, `NEXT_SESSION.md`): править маленькими коммитами, часто ребейзиться; конфликт пина `game_test` в `CMakeLists.txt` **никогда не сливать текстом** — переснять число реальным прогоном `game_test` на объединённом дереве!
