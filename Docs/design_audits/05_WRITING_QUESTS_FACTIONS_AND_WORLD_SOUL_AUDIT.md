# АУДИТ №05: ДИАЛОГИ, КВЕСТЫ, ФРАКЦИИ, ПРЕДМЕТЫ И ДУША МИРА (*WRITING, QUESTS, FACTIONS & WORLD SOUL*)

> **Статус:** Deep Narrative & Systems Audit (`HEAD`, без правок кода, CSV и git).
> **Оптика:** *Pathologic / Мор. Утопия* (давление этики, цены и информационной асимметрии), *Disco Elysium* (субъективность голоса, провалы и ненадёжный рассказчик), *S.T.A.L.K.E.R.* (осязаемые тайники, слухи о живых точках, причина вернуться).
> **Границы:** все конкретные паки правок (`WR-01`–`WR-10`) строго отделены по [tools/core_boundary.txt](file:///C:/gigahrush2/tools/core_boundary.txt) и [tools/core_lock.txt](file:///C:/gigahrush2/tools/core_lock.txt) от `Core RFC`, требующих снятия замка ядра.

---

## 0. ИСПОЛНИТЕЛЬНОЕ РЕЗЮМЕ: МУЗЕЙ МЁРТВОГО ТЕКСТА В ЖИВОЙ СИМУЛЯЦИИ

По объёму букв GigaHrush 2 уже выглядит солидно: `980` строк реплик в [data/dialogue_nodes.csv](file:///C:/gigahrush2/data/dialogue_nodes.csv), `222` варианта ответа в [data/dialogue_answers.csv](file:///C:/gigahrush2/data/dialogue_answers.csv), `801` ситуация в [data/speech_lines.csv](file:///C:/gigahrush2/data/speech_lines.csv), `471` предмет в [data/items.csv](file:///C:/gigahrush2/data/items.csv) и `197` постов в [assets/lore/bloknet_board.tsv](file:///C:/gigahrush2/assets/lore/bloknet_board.tsv) + [assets/lore/bloknet_feed.tsv](file:///C:/gigahrush2/assets/lore/bloknet_feed.tsv). Но как только запускаешь игру, весь этот массив ощущается как **озвученная вики-справка в коридоре ЖЭКа**, а не живой мир:

| Слой мира | Что написано в контенте | Что реально исполняет движок сейчас | Где пруф |
|---|---|---|---|
| **Вход в диалог** | Разговоры, записки, терминалы, обыск, рация | **Ровно 1 вход**: `social,npc,,meeting` (`COVERS={"npc"}`) | [dialogue_entries.csv#L2](file:///C:/gigahrush2/data/dialogue_entries.csv#L2), [dialogue_table.h#L1095-L1129](file:///C:/gigahrush2/src/game/dialogue_table.h#L1095-L1129) |
| **Квесты** | Исчезнувшие смены, пробы для НИИ, поломки, контрабанда | **Ровно 1 квест**: `fetch_need` (`10 XP + value + 10 ₽`, без цели этажа) | [quests.csv#L2](file:///C:/gigahrush2/data/quests.csv#L2), [desire.cpp#L109-L154](file:///C:/gigahrush2/src/game/desire.cpp#L109-L154), [desire.cpp#L255-L265](file:///C:/gigahrush2/src/game/desire.cpp#L255-L265) |
| **Голоса фракций** | 5 обществ с разной идеологией и тайнами | 157 лор-узлов по шаблону «все знают всё», 5 стилистических скинов | [dialogue_nodes.csv#L585-L590](file:///C:/gigahrush2/data/dialogue_nodes.csv#L585-L590), [dialogue_nodes.csv#L757-L774](file:///C:/gigahrush2/data/dialogue_nodes.csv#L757-L774) |
| **Фракционная политика** | Доносы, ОВБ, скупщики, вражда, поддельные пропуска | Симметричная матрица `add_mutual`, `IntentFactionAssault = 0.0f`, `VendorKind` схлопнут в 3, 5 пропусков мёртвые | [faction_relations.cpp#L22-L39](file:///C:/gigahrush2/src/game/faction_relations.cpp#L22-L39), [vendor.cpp#L5-L14](file:///C:/gigahrush2/src/game/vendor.cpp#L5-L14), [conditions.csv#L1-L100](file:///C:/gigahrush2/data/conditions.csv#L1-L100) |
| **Предметы и лут** | 471 айтем, 10 описаний с `[E]`/`[R]`, `science_value`, `contraband_score` | `268/273` `MISC` пассивны, **10 описаний прямо врут про `[E]`/`[R]`**, 6 колонок мёртвые | [items.csv#L9-L419](file:///C:/gigahrush2/data/items.csv#L9-L419), [item_table.cpp#L1686-L1693](file:///C:/gigahrush2/src/game/item_table.cpp#L1686-L1693), [check_csv_columns.cmake#L406-L447](file:///C:/gigahrush2/tools/check_csv_columns.cmake#L406-L447) |
| **Этажи и тайники** | Ключи от шкафов, 15 спецконтейнеров, 15 лут-профилей, Блокнет о 15+ этажах | `crate_key()` **ни разу не вызван** в этажах; `#10/#11/#14/#15/#-1/#-2` нет в `floors.csv`; 0 именных NPC | [floors.csv#L1-L12](file:///C:/gigahrush2/data/floors.csv#L1-L12), [floor_crates.cpp#L47-L58](file:///C:/gigahrush2/src/game/floor_crates.cpp#L47-L58), [population.cpp#L30-L178](file:///C:/gigahrush2/src/game/population.cpp#L30-L178) |

**Главный вывод:** проблема не в «плохих авторах», а в том, что **текст написан в вакууме от симуляции**, а симуляция не отдаёт тексту и игроку крючки обратной связи. У NPC нет информационной асимметрии, у квестов нет драмы, у половины вещей нет поведения, а у этажей нет локальных секретов, которые хотелось бы разгадать и занести в память.

---

## 1. ДИАЛОГИ И ЖИВАЯ РЕЧЬ (`dialogue_*.csv`, `speech_lines.csv`, `conversation.cpp`)

### 1.1. Структурный удав: 1 вход и 16 кнопок энциклопедии

1. **Единственная дверь входа (`dialogue_entries.csv:2`):**
   `social,npc,,meeting,разговор с жителем по клавише взаимодействия`. Генератор разрешает только `COVERS={"npc"}` ([core-closure.md#L2081-L2083](file:///C:/gigahrush2/markoaudit/plans/core-closure.md#L2081-L2083)). Вы не можете заговорить с мёртвым телом, прочитать доску/табличку на стене, подслушать рацию или вскрыть диалог-сцену при чтении записки (записки в инвентаре показывают только желтую рамку и `desc_ru`, [inventory_ui.cpp#L733-L746](file:///C:/gigahrush2/src/render/inventory_ui.cpp#L733-L746)).
2. **Корневой узел `meeting` превращает живого человека в терминал FAQ ([dialogue_answers.csv#L2-L17](file:///C:/gigahrush2/data/dialogue_answers.csv#L2-L17)):**
   Кап меню `kConvMaxOptions = 16` ([conversation.h#L59](file:///C:/gigahrush2/src/game/conversation.h#L59), [conversation.cpp#L26-L34](file:///C:/gigahrush2/src/game/conversation.cpp#L26-L34)) уже забит под завязку на стартовом меню `meeting`: 5 базовых веток (`РАЗГОВОР`, `ЗАДАНИЕ`, `ТОРГ`, `РАССПРОСИТЬ`, `ИГРАТЬ`) + `УЙТИ` + **10 условных тем одновременно** (`САМОСБОР`, `ХИМЗАЩИТА`, `БРОНЯ`, `ГЕРМОШЛЮЗ`, `ГАЗ`, `ДЫМ`, `ПОТОП`, `СИРЕНА СБОРА`, `БЕЗ ПРОТИВОГАЗА`, `МЕСТНЫЙ ПОСТ`). Когда вы стоите в дыму рядом с верстаком в ИП-4 перед Самосбором, NPC предлагает вам 10 строчек-справок вместо того, чтобы просто крикнуть живую фразу в `ctx.line` или отказаться от светской беседы!
3. **В диалоге ровно 3 механических двери (`ConvDoor`):**
   В [conversation.cpp#L252-L299](file:///C:/gigahrush2/src/game/conversation.cpp#L252-L299) `conv_choose` обрабатывает только `Desire`, `Program` (`dice` / `dice_31`) и `Barter`. Нельзя передать предмет вне `fetch_need` (`ConvDoor::Deed` ещё не реализован, см. `К4–К5` в [core-closure.md#L2056](file:///C:/gigahrush2/markoaudit/plans/core-closure.md#L2056)), нельзя попросить проводника, нельзя дать взятку на проход или выкупить информацию за рубли/паёк.

### 1.2. «Симметрия пяти голосов» и нулевая информационная асимметрия

Из 195 уникальных узлов [dialogue_nodes.csv](file:///C:/gigahrush2/data/dialogue_nodes.csv) 157 лорных узлов написаны конвейерным блоком по 5 параллельных строк: `citizens`, `liquidators`, `cultists`, `scientists`, `wild`. И **каждая из 5 фракций знает одинаково исчерпывающую правду про каждый этаж, каждый прибор и каждую аномалию**. Меняется только лексический скин:

- `citizens` — *«страшно / очередь / дети / кухня / ЖЭК»*;
- `liquidators` — *«смена / сектор / доклад / опись / ОВБ»*;
- `cultists` — *«стены / шов / тишина / плита / дыхание»*;
- `scientists` — *«пробы / выборка / индекс / протокол / горизонт»*;
- `wild` — *«хабар / куш / жирный / толкануть / ствол»*.

**Убийственные примеры потери характера из-за «пятиголосия»:**
- **[dialogue_nodes.csv#L585-L590](file:///C:/gigahrush2/data/dialogue_nodes.csv#L585-L590) (`lore_archive_cryo`):** Уличный мародёр `wild` внезапно читает лекцию по криогенному оборудованию: *«В криошкафах прячут замороженные ядра и дорогие ячейки — за них учёные платят без торга»* (`L590`).
- **[dialogue_nodes.csv#L757-L762](file:///C:/gigahrush2/data/dialogue_nodes.csv#L757-L762) (`lore_hydro_lab`):** `wild` снова в курсе фармсинтеза на 9-м этаже: *«Если знаешь толк в колбах и медицине — на девятом сорвёшь самый чистый медхабар»* (`L762`).
- **[dialogue_nodes.csv#L769-L774](file:///C:/gigahrush2/data/dialogue_nodes.csv#L769-L774) (`lore_conduit_caissons`):** `citizens`, который двумя строками выше боится даже думать про первый этаж (`L764`), точно знает конструкцию каскада шлюзов внизу (`L770`).
- **[dialogue_nodes.csv#L320-L325](file:///C:/gigahrush2/data/dialogue_nodes.csv#L320-L325) (`lore_medpost`):** Ни один персонаж не врёт, не ошибается, не переводит стрелки, не скрывает тайник своей группы и не отказывается говорить с чужаком о секретном отсеке. Все 5 фракций работают бесплатными экскурсоводами.

**Эпидемия методички («нянька-инструктор»):**
Слова повелительного наклонения (`держи`, `проверяй`, `береги`) встречаются в `dialogue_nodes.csv` **58 раз**. Типичный финал реплики — не живая эмоция человека на грани срыва, а памятка по технике безопасности:
- `L242`: *«Проверяй замок заранее.»*
- `L322`: *«...должны лежать под рукой.»*
- `L324`: *«Освой базовую перевязку сам.»*
- `L587`: *«В машзал ходи в исправной экипировке.»*
- `L909` (`scientists`): *«Рекомендую освоить базовый крафт и режим питания.»* — в советском НИИ времён Самосбора лаборант использует игровое слово **«крафт»**!

### 1.3. Раскол тона и структурные обрывки в файлах

1. **Шизофрения голоса `WILD` в [data/speech_lines.csv](file:///C:/gigahrush2/data/speech_lines.csv):**
   - Строки `L57-62` — скупой, параноидальный сталкер-одиночка (*«Мешок не развязывай при чужих глазах»*, *«Старое имя оставили в списке. Новое пока не пишу»*).
   - Строки `L275-285` — карикатурная братва из анекдотов 1990-х: `L279` *«А ну, фраерок, выворачивай карманы на пол!»*, `L280` *«Лови маслину, чушка панельная!»*, `L281` *«Жмурь его, пацаны, у него хабар козырный!»*, `L284` *«Атас, братва, туман фиолетовый попёр, рви когти к шлюзу!»*. Два несовместимых мира в одной фракции.
2. **Разорванные блоки строк в `dialogue_nodes.csv`:**
   - `q_notgiven`: `text` и `citizens` лежат на `L78-79`, а `liquidators..wild` уехали в `L144-147`.
   - `lore_samosbor_signs`: `text` и `citizens` лежат на `L338-339`, а `liquidators..wild` — на `L495-498`. При ручной доливке без группировки легко потерять правки.

### 1.4. Диалоги, которые прямо врут игроку (обещают несуществующие механики)

| Строка | Узел / Фракция | Цитата из диалога | Что на самом деле в коде |
|---|---|---|---|
| [dialogue_nodes.csv#L226](file:///C:/gigahrush2/data/dialogue_nodes.csv#L226) | `lore_missing` (`liquidators`) | *«...ищи их жетоны по маршам.»* | `liquidator_token` никому нельзя сдать; квеста на пропавшую смену нет. |
| [dialogue_nodes.csv#L234](file:///C:/gigahrush2/data/dialogue_nodes.csv#L234) | `lore_samples` (`scientists`) | *«Нам нужны герметичные пробы... Оплата твёрдая, по акту.»* | `VendorKind::Scientist` ([vendor.cpp#L6](file:///C:/gigahrush2/src/game/vendor.cpp#L6)) скупает ЛЮБОЙ мусор по `0.92x`; актов нет, `science_value` мёртв. |
| [dialogue_nodes.csv#L247](file:///C:/gigahrush2/data/dialogue_nodes.csv#L247) | `lore_hermetic` (`wild`) | *«...Нужен лом или заряд.»* | Ломом нельзя отжать ни гермодверь, ни сейф (`safe`/`locked_locker` требуют `own_item`/`key`). |
| [dialogue_nodes.csv#L278-L281](file:///C:/gigahrush2/data/dialogue_nodes.csv#L278-L281) | `lore_lifts` (`text`/`cultists`) | *«Если на табло светится лишняя кнопка — лучше не жми... Кабина иногда приходит пустой и тёплой.»* | Моб `PSEUDOLIFT` в [mobs.csv](file:///C:/gigahrush2/data/mobs.csv) имеет `spawn_weight = 0` и не спавнится ни в одном этаже; живых поездок в кабине нет. |
| [dialogue_nodes.csv#L361](file:///C:/gigahrush2/data/dialogue_nodes.csv#L361) | `workshop_talk` (`citizens`) | *«Починил бы нам ручку на кухне, раз зашёл.»* | Ни в одном диалоге нельзя взять заказ на починку двери/крана/ручки. |
| [dialogue_nodes.csv#L849-L854](file:///C:/gigahrush2/data/dialogue_nodes.csv#L849-L854) | `lore_rel_hostile` (все) | *«Ты на особом учёте ОВБ. Одно резкое движение — разговор закончится очередью.»* (`relation < -10`) | Порог вражды `kHostileRelation = -50` ([faction.h#L77](file:///C:/gigahrush2/src/game/faction.h#L77)). При `-11..-49` NPC угрожает расстрелом, а строчкой ниже спокойно играет с вами в `КОСТИ` и торгует! |
| [dialogue_nodes.csv#L929-L934](file:///C:/gigahrush2/data/dialogue_nodes.csv#L929-L934) | `lore_radio_band` (все) | *«Полевая рация ловит доклады постов и чужие тревоги... узнаешь, куда ушёл патруль.»* | У `radio` ([items.csv#L313](file:///C:/gigahrush2/data/items.csv#L313)) пустой `action`, интерфейса перехвата частот и радиоэфира не существует. |
| [dialogue_nodes.csv#L945](file:///C:/gigahrush2/data/dialogue_nodes.csv#L945) | `lore_veretar_probe` (`scientists`) | *«Редчайший образец Веретара! Лаборатория заплатит высшую цену.»* | Цена `sealed_veretar_sand` ([items.csv#L356](file:///C:/gigahrush2/data/items.csv#L356)) — `260` (дешевле фонаря и ПБРОГ-1), а учёные купят его за `239 ₽` (`0.92x`) — дешевле, чем обычный `flashlight`. |

---

## 2. КВЕСТЫ, ФРАКЦИОННАЯ ПОЛИТИКА И МЁРТВЫЙ БЛОКНЕТ

### 2.1. Почему все квесты — бездушная пустышка

В [data/quests.csv#L1-L2](file:///C:/gigahrush2/data/quests.csv#L1-L2) и [src/game/quest_table.h#L15-L31](file:///C:/gigahrush2/src/game/quest_table.h#L15-L31) существует ровно **один** квест на всю игру (`kQuestCount = 1`): `fetch_need,need,has_wanted,10,10`.

Разбор [src/game/desire.h#L19-L28](file:///C:/gigahrush2/src/game/desire.h#L19-L28) и [src/game/desire.cpp#L109-L154](file:///C:/gigahrush2/src/game/desire.cpp#L109-L154) объясняет, почему игрок за 10 минут перестаёт нажимать `ЗАДАНИЕ`:
1. **Только 5 телесных нужд (`Urgent`):** `Wounded` (HP ≤ 50% → дай любую аптечку), `Thirsty` → дай пить, `Hungry` → дай есть, `NoAmmo` → дай патрон под текущий ствол, `Broken` → дай копию сломанной вещи.
2. **Ничтожная, анти-нарративная награда ([desire.cpp#L255-L265](file:///C:/gigahrush2/src/game/desire.cpp#L255-L265)):** За спасение умирающего в Самосборе вы получаете **`10 XP`** (ровно столько же, сколько за убийство одной самой слабой крысы `SBORKA` из [mobs.csv#L2](file:///C:/gigahrush2/data/mobs.csv#L2)) + `value + 10 ₽` бартерного долга. Никакой смены отношения, никакой тайны, никакого письма или ключа от тайника.
3. **Амнезия структуры `Desires`:** У желания нет ни `stage` (этап цепочки), ни `targetFloor` (сходи на 3-й и принеси бирку в 7-й), ни `reason`/`storyNote`, ни срока давности до волны Самосбора. Нельзя поссорить две фракции, нельзя прикрыть дезертира или сдать его ОВБ.

### 2.2. Политическая кастрация фракций (`faction.h`, `faction_relations.cpp`, `witness.cpp`)

1. **Симметричная амнистия (`add_mutual`):** В [src/game/faction_relations.cpp#L33-L39](file:///C:/gigahrush2/src/game/faction_relations.cpp#L33-L39) любое изменение отношений жёстко зеркалится (`at(a, b) = nv; at(b, a) = nv`). Вы не можете изобразить модель из *S.T.A.L.K.E.R.* или *New Vegas*, где `Wild` боятся вас, но считают своим поставщиком, или где `Liquidators` ненавидят `Scientists` в одностороннем порядке за засекреченные аварии.
2. **Абсурдный пакт «Культисты + Твари Самосбора»:** В [src/game/faction.h#L79-L86](file:///C:/gigahrush2/src/game/faction.h#L79-L86) `kMobVsFaction` задаёт `Cultists: +50`, а `Citizens/Liquidators/Scientists: -80`. В жилом блоке Хрущей или в коридорах культисты стоят с отношением `0` к жильцам (`kBaseFactionMatrix` [faction_relations.cpp#L22-L29](file:///C:/gigahrush2/src/game/faction_relations.cpp#L22-L29)) и **спокойно смотрят, как твари рвут мирных жителей** (или не вступают в конфликты, потому что `IntentFactionAssault = 0.0f;` в [ai.cpp#L202](file:///C:/gigahrush2/src/game/ai.cpp#L202) вообще выключен!). Конфликт Учёные vs Культисты vs Ликвидаторы vs Дикие существует **только в текстах Блокнета**, но не на карте этажей.
3. **Торговля без лица ([vendor.h#L10-L25](file:///C:/gigahrush2/src/game/vendor.h#L10-L25), [vendor.cpp#L5-L14](file:///C:/gigahrush2/src/game/vendor.cpp#L5-L14)):**
   `VendorKind` сжимает 5 фракций в 3 прайс-листа: `Scientists` (`0.92` продажи), `Wild` (`0.72`) и **единый `VendorKind::Citizen` (`0.85`) для `Citizens`, `Liquidators` и `Cultists`!** Ликвидатор платит за святую воду и патрон 12-го калибра по той же формуле, что и бабка в Хрущах за банку самогона. Специфические преференции по тегам, репутации и мёртвому `science_value` отсутствуют.
4. **Пять поддельных документов без единой проверки:**
   В `items.csv` лежат `fake_pass`, `weapon_permit_forged`, `part_ticket`, `ovb_search_warrant`, `clean_health_cert`, `forged_raionsovet_pass` — но в [data/conditions.csv#L1-L100](file:///C:/gigahrush2/data/conditions.csv#L1-L100) **ни один из них не проверяется**, и в [src/game/witness.cpp#L78-L196](file:///C:/gigahrush2/src/game/witness.cpp#L78-L196) ни один патруль не требует показать пропуск при проходе или обыске.

### 2.3. Блокнет и слухи: декорация вместо нервной системы дома

- **Слухи (`rumour.cpp`):** [src/game/rumour.cpp#L201-L313](file:///C:/gigahrush2/src/game/rumour.cpp#L201-L313) умеет генерировать всего 9 сухих статистических фраз уровня `«Тут водится %s. Их %d.»` и `«Хорошее здесь идёт до %d руб.»`. Ни один NPC не пересказывает свежую запись из `Chronicle` (кто кого зарезал у кухни, где пробили шкаф, кто потащил жёрнов).
- **Блокнет (`bloknet_ui.cpp` + `bloknet_*.tsv`):** [assets/lore/bloknet_board.tsv](file:///C:/gigahrush2/assets/lore/bloknet_board.tsv) и [bloknet_feed.tsv](file:///C:/gigahrush2/assets/lore/bloknet_feed.tsv) написаны живо и атмосферно — **это лучший текст во всей игре**, — но они полностью оторваны от реального мира:
  1. Когда игрок пишет анонимный пост в Блокнет ([bloknet_ui.cpp#L550-L638](file:///C:/gigahrush2/src/app/bloknet_ui.cpp#L550-L638)), он падает в оперативку `state.sessionPosts` — **не сохраняется на диск, не читается ни одним NPC и не порождает ни одного события**.
  2. Статические треды цитируют несуществующие места и сюжетные зацепки: `#10`, `#11`, `#14` (`L17-25`), `подвал блока 314` (`L20`), `ячейка 22-Б / крыса из 21-й` (`L39-40`), `бирка вентиля на котле №3` (`L44-46`), `412 НЕ ОТКРЫВАТЬ` ([bloknet_feed.tsv#L64](file:///C:/gigahrush2/assets/lore/bloknet_feed.tsv#L64)) — игрок вдохновляется, спускается искать и не находит **ни одной** из этих комнат, ячеек или записок!

---

## 3. ПРЕДМЕТЫ, ОПИСАНИЯ И «МУСОРНЫЙ ХЛАМ» (`data/items.csv` — 471 СТРОКА)

Распределение категорий по [data/items.csv](file:///C:/gigahrush2/data/items.csv): `MISC: 273`, `WEAPON: 91`, `FOOD: 25`, `MEDICINE: 24`, `TOOL: 21`, `AMMO: 19`, `DRINK: 10`, `NOTE: 5`, `KEY: 3`.

### 3.1. Кладбище 273 «разных» вещей и 10 прямых обманов игрока

**268 из 273 предметов `MISC`** не имеют ни `action`, ни `use_a`, ни `effects` — это пассивные иконки крафта/продажи. Хуже того, **ровно 10 предметов в `desc_ru` обещают игроку конкретные клавиши `[E]` или `[R]`, которые вообще нигде не закодированы** (проверено по всей папке `src/` — все 10 имеют `kActionCount` в `item_table.cpp` и не упоминаются в боевом/инвентарном коде):

| Строка | ID | Ложное обещание в `desc_ru` | Реальность в `item_table.cpp` |
|---|---|---|---|
| [items.csv#L9](file:///C:/gigahrush2/data/items.csv#L9) | `ammo_12g_incendiary` | *«E: выжечь близкий налёт слизи или грибницы без селектора патронов.»* | Пустой `action`, обычная 12g-пачка. |
| [items.csv#L46](file:///C:/gigahrush2/data/items.csv#L46) | `black_market_shells` | *«E: переложить в обычный подсумок, потеряв часть доказательств.»* | Пустой `action`, переложить нельзя. |
| [items.csv#L187](file:///C:/gigahrush2/data/items.csv#L187) | `homemade_9mm` | *«E: перебрать пачку в шесть пригодных 9мм, потеряв подпольный след.»* | Пустой `action`, перебрать нельзя. |
| [items.csv#L382](file:///C:/gigahrush2/data/items.csv#L382) | `slime_sample_silver` | *«E — вскрыть и попробовать на свой счет.»* | Пустой `action`, вскрыть нельзя (`slime_sample_silver_open` существует только как крафт через `govnyak_sample`!). |
| [items.csv#L383](file:///C:/gigahrush2/data/items.csv#L383) | `slime_sample_silver_open` | *«E — уничтожить остаток.»* | Пустой `action`, уничтожить нельзя. |
| [items.csv#L385](file:///C:/gigahrush2/data/items.csv#L385) | `slime_scraper` | *«Зажмите R: медленно снимает ближайшую слизь без бензина...»* | `kActionCount` ([item_table.cpp#L1554](file:///C:/gigahrush2/src/game/item_table.cpp#L1554)), R не скребёт. |
| [items.csv#L388](file:///C:/gigahrush2/data/items.csv#L388) | `smoke_candle_check` | *«E: сжечь и понять, тянет ли воздух, без газовой симуляции.»* | Пустой `action`, не поджигается. |
| [items.csv#L397](file:///C:/gigahrush2/data/items.csv#L397) | `stolen_filter_pack` | *«E: вскрыть пачку на два фильтра...»* | Пустой `action`, пачка не вскрывается. |
| [items.csv#L418](file:///C:/gigahrush2/data/items.csv#L418) | `uv_spotlight` | *«Слот инструмента, R: короткий направленный УФ-импульс по взгляду...»* | `kActionCount` ([item_table.cpp#L1689](file:///C:/gigahrush2/src/game/item_table.cpp#L1689)), импульса нет. |
| [items.csv#L419](file:///C:/gigahrush2/data/items.csv#L419) | `vacuum` | *«R: очистить область вокруг себя. Не вскрывать мешок»* | `kActionCount` ([item_table.cpp#L1693](file:///C:/gigahrush2/src/game/item_table.cpp#L1693)), не пылесосит. |

### 3.2. Шесть мёртвых колонок, копипастные веса и дубликаты

1. **6 явно мёртвых колонок в схеме ([check_csv_columns.cmake#L406-L447](file:///C:/gigahrush2/tools/check_csv_columns.cmake#L406-L447)):** `science_value` заполнена только у 2 строк (`govnyak_sample: 70`, `slime_sample_silver: 90`), `contraband_score` — у 5 строк, `deceptive_score` — у 2 строк (`L382-383`), а `name_en`, `spawn_count_max`, `tags_hot` и `ammo_id` вообще не читаются движком.
2. **Ленивая копипаста веса (`mass_g`) и цен:**
   - **109 предметов `MISC` весят ровно `200 г`**: среди них бумажный `ballot` (`L40`), `forged_ration_card`, `unsigned_order` (`L416`), `rubber_strip` (`L341`), пачка сигарет и осколок стекла! При этом `74` похожие записки весят `20 г`, а один `ruble` ([items.csv#L343](file:///C:/gigahrush2/data/items.csv#L343)) весит `1 г` (5000 ₽ на кармане весят 5 килограммов!).
   - **`18/24` лекарств — по `120 г`, `22/25` еды — по `400 г`, `9/10` напитков — по `600 г`** (даже кружка/чай и таблетки одинаковы как болванки).
3. **Сухие заглушки в духе прототипа (`<60` символов):** `ammo_762tt:12` (*«Пистолетные патроны для ТТ»*), `ammo_nagant:21`, `rubber_strip:341` (*«Черная полоска от старого уплотнителя.»*), `tt_pistol:413`, `ppsh:281`, `nagant:244` — ни фактуры, ни истории, ни детали мира.
4. **Плодящиеся сущности-клоны и абсурд в рецептах:**
   - Восемь однотипных пропусков (`fake_pass`, `forged_permit_slip`, `forged_raionsovet_pass`, `official_permit_slip`, `permanent_pass`, `temp_pass`, `raionsovet_floor_pass`, `archive_access_permit`) — большинство с категорией `MISC` вместо `NOTE`, без механики предъявления.
   - 11 банок слизи (`slime_sample_*`), 3 этикетки давности слизи, 6 бумаг Чернобога — все работают только как сырьё крафта или продажа по базовой цене.
   - В [data/craft_recipes.csv](file:///C:/gigahrush2/data/craft_recipes.csv) есть **самооткрывающиеся рецепты** (`L8`: `track_diagram_scrap` открывает сам `track_diagram_scrap`; `L11`: `relay_diagram` открывает `relay_diagram`) и абсурдный `L123`: `borrowed_kitchen_key` (кухонный ключ) открывает крафт/раскладку сгущёнки, тушёнки и сухарей!
5. **Имена-призраки в `desc_ru`:** В описаниях упоминаются конкретные персонажи, рынки и этажи, которых **нет в игре**: **Жан** ([items.csv#L61](file:///C:/gigahrush2/data/items.csv#L61) `bottled_voice`), **Яков** ([items.csv#L190](file:///C:/gigahrush2/data/items.csv#L190) `idol_chernobog`, [items.csv#L399](file:///C:/gigahrush2/data/items.csv#L399) `strange_clot`), **ряд 88** ([items.csv#L310](file:///C:/gigahrush2/data/items.csv#L310) `pushkin_shotgun`), **Теплотрасса Ноль** ([items.csv#L37](file:///C:/gigahrush2/data/items.csv#L37), [L420](file:///C:/gigahrush2/data/items.csv#L420)), **-36 горизонт** ([items.csv#L411](file:///C:/gigahrush2/data/items.csv#L411) `track_diagram_scrap`) и **автомагазин** ([items.csv#L191](file:///C:/gigahrush2/data/items.csv#L191)). Игрок ищет Якова, Жана или ряд 88 на карте — и утыкается в процедурную массовку «Петровых/Сидоровых».

---

## 4. АСИММЕТРИЯ И СЕКРЕТЫ ЭТАЖЕЙ (`#1`–`#15`, `#-1`, `#-2`)

### 4.1. Реальная таблица живых этажей против мифа

В живом [data/floors.csv#L1-L12](file:///C:/gigahrush2/data/floors.csv#L1-L12) сейчас существует ровно **11 этажей** (`#1 conduit`, `#2 depot`, `#3 collector`, `#4 padic`, `#5 blame`, `#6 khrushi`, `#7 boiler`, `#8 archive`, `#9 hydroponics`, `#12 infirmary`, `#13 substation`).
- **Этажей `#10`, `#11`, `#14`, `#15`, `#-1`, `#-2` в `data/floors.csv` и `floor_kind.h` вообще нет** (в то время как `bloknet_board.tsv` и `items.csv` активно ссылаются на 10-й, 11-й, 14-й этажи, подвалы и `-36` горизонт).

### 4.2. Пять системных дыр, убивающих «крючок любопытства»

1. **Запертые сейфы без единого ключа на всех 11 этажах:**
   Функция `crate_key()` ([src/game/floor_crates.cpp#L47-L58](file:///C:/gigahrush2/src/game/floor_crates.cpp#L47-L58)) **не вызывается ни в одном из 11 модулей этажей** (единственный вызов — в [console.cpp](file:///C:/gigahrush2/src/app/app_console_cmds.cpp)!). При этом `archive` ставит `safe` (1) и `nii_locker` (4), `conduit` ставит `guard_locker` (3) и `military_locker` (2), `depot`/`substation` — `guard_locker`, `hydroponics`/`infirmary` — `nii_locker`. В [data/interactables.csv](file:///C:/gigahrush2/data/interactables.csv) эти шкафы требуют `own_item` + `key`, но этажные модули не кладут ключ ни в тайник соседней комнаты, ни в карман трупа/босса!
2. **Все 11 этажей едят из одного корыта (`kitchen_cupboard`):**
   В [data/containers.csv#L21-L35](file:///C:/gigahrush2/data/containers.csv#L21-L35) уже созданы `15` этажных контейнеров (`depot_*`, `hydro_*`, `conduit_*`, `infirmary_*`, `substation_*`), а в [data/loot_profiles.csv#L79-L122](file:///C:/gigahrush2/data/loot_profiles.csv#L79-L122) — `15` профильных таблиц лута, но **модули этажей их не используют** и продолжают спавнить базовый `kitchen_cupboard` вперемешку с дефолтными ящиками.
3. **Ноль авторских записок и локальных тайн на полу (`spawn_prop_from_id`):**
   Ни один из 11 этажей не раскладывает конкретные лорные документы/дневники в сюжетно-значимых точках (например: `valve_tag` у задвижки в `boiler`, `stolen_archive_card` в `archive`, `track_diagram_scrap` в тупике `depot`, `quarantine_medcard` в боксе `infirmary`). Даже в `archive` (где по диалогу лежат *«дела пропавших смен»*, [dialogue_nodes.csv#L604](file:///C:/gigahrush2/data/dialogue_nodes.csv#L604)) вы найдёте случайный мусор, а не досье смены.
4. **Нулевые именные персонажи и уникальные торговцы ([population.cpp#L30-L178](file:///C:/gigahrush2/src/game/population.cpp#L30-L178)):**
   Каждый этаж заселяется равномерным генератором из 32 мужских и 32 женских ФИО. Нет ни **Жана** (скупщика `bottled_voice`), ни **Якова** (исследователя `idol_chernobog`/`strange_clot`), ни барыги на «ряду 88» в `depot` (продающего `pushkin_shotgun`), ни коменданта Хрущей, ни старшего архивариуса.
5. **Отсутствие причин возвращаться (вывернутая экономика `E0..E2`):**
   Старт всегда на `#6 khrushi` (`start=1`), ниже на `#1..#3` экономический потолок `E0 = 90`, наверху на `#12..#13` — `E2 = 4000`. Но так как внизу нет ни запертых сейфов с работающими ключами, ни редких рецептных скупщиков, ни закрытых герм с возвратным трофеем, спустившись на `#1 conduit` и выжив, вы не получаете ни одной причины тащить находку обратно в `#6` или `#8`, кроме тупого сброса в любой `0.92x`-бартер.

---

## 5. ГОТОВЫЙ ПЛАН СПАСЕНИЯ (`WR-01`–`WR-10` В `open` + `Core RFC`)

### 5.1. Боевые пакеты правок строго в `open` (`WR-01`–`WR-10`)

> **Ограничения `open` ([tools/core_boundary.txt](file:///C:/gigahrush2/tools/core_boundary.txt), [tools/core_lock.txt](file:///C:/gigahrush2/tools/core_lock.txt)):**
> Можно добавлять/править строки в `dialogue_nodes.csv`, `dialogue_answers.csv`, `speech_lines.csv`, `items.csv`, `craft_recipes.csv`, `conditions.csv`, `containers.csv`, `loot_profiles.csv`, `assets/lore/bloknet_*.tsv` и тела модулей `src/game/floors/*/` (только словами [tools/module_words.txt](file:///C:/gigahrush2/tools/module_words.txt)). **НЕЛЬЗЯ** менять шапки запертых CSV и добавлять 2-ю строку в `quests.csv` / `dialogue_entries.csv`.

#### `WR-01` — Информационная асимметрия и ложь фракций в `data/dialogue_nodes.csv`
Переписать лорные ответы, где `wild` или `citizens` внезапно читают лекции о НИИ/глубинном стволе. **Правило асимметрии:**
- `citizens` знают быт `#6/#4/#7`, но боятся и **путают или преувеличивают** слухи про `#1` и `#8` (отказываются пересказывать закрытые допуски);
- `wild` знают проходы, тайники, перекупов и цены, но **врут про безопасность шлюзов** и не знают научную терминологию;
- `scientists` говорят сухим шифром и **сквозь зубы скрывают** причины аварий в `#1` и `#9`;
- `cultists` трактуют физику этажа через теологию Шва и **молчат про свои тайники** при низком `relation`.

Готовые замены для [data/dialogue_nodes.csv](file:///C:/gigahrush2/data/dialogue_nodes.csv):
```csv
lore_archive_cryo,wild,,,"На восьмом в холодных шкафах держат какие-то стекляшки — учёные берут их без торга, но без ИП-4 там за три минуты руки к железу примерзают."
lore_hydro_lab,wild,,,"На девятом в белой комнате варят спирт с химией. Только охрана там злая: без пропуска ближе шлюза не подпустят."
lore_conduit_caissons,citizens,,,"Не был я внизу и не пойду. Кто с первого поднимался — возвращался седым и с пустым взглядом, про какие-то двойные двери шептал."
lore_archive_vault,cultists,,,"За стальными полками восьмого записаны не живые — там лежат те, кого блок вычеркнул, чтобы швы не треснули. Назовёшь имя вслух — дверь закроется сама."
lore_samples,scientists,,,"Образцы принимаются только при наличии пломбы НИИ. Посторонним пробирки на руки не выдаём — продавайте старьёвщикам, если не жалко пальцев."
```
Также вычистить слово `крафт` в `L909`:
```csv
lore_rank_green,scientists,,,"Начальный уровень допуска. Рекомендую сначала освоить сборочный верстак и норму воды."
```

#### `WR-02` — Разгрузка корня `meeting` (`kConvMaxOptions = 16`) и объединение `WILD`-голоса
- **В [data/dialogue_answers.csv](file:///C:/gigahrush2/data/dialogue_answers.csv):** убрать 7 технических ситуационных кнопок (`ХИМЗАЩИТА`, `БРОНЯ`, `ГЕРМОШЛЮЗ`, `ГАЗ`, `ДЫМ`, `ПОТОП`, `МЕСТНЫЙ ПОСТ`) из корня `meeting` (`L8-16`) внутрь подменю `ask_survival` / `ask_block` (и сделать их переходом только из одной контекстной кнопки `ОБСТАНОВКА` -> `env_fork`), оставив в корне живые `6–7` кнопок! Это сразу уберёт ощущение «меню-википедии» на каждом жителе.
- **В [data/dialogue_nodes.csv](file:///C:/gigahrush2/data/dialogue_nodes.csv):** свести расколотые блоки `q_notgiven` (`L78-79` + `L144-147`) и `lore_samosbor_signs` (`L338-339` + `L495-498`) в соседние строки; убрать наставническое «держи/проверяй/береги» там, где оно звучит как туториал; смягчить `lore_rel_hostile` (`relation < -10`) с «очереди в упор» на недоверчивый отказ (*«Спрячь руки. С тобой дел больше, чем на пару слов, не имею»*), чтобы не конфликтовать с порогом `-50`.
- **В [data/speech_lines.csv](file:///C:/gigahrush2/data/speech_lines.csv):** переписать строки `WILD` `L275-285` (`фраерок`, `чушка панельная`, `жмурь`, `атас братва`) в единый сухой сталкерско-мародёрский жаргон уровня `L57-62`:
```csv
COMBAT,WILD,"Сбросил мешок — остался цел. Других уговоров не будет!"
COMBAT,WILD,"Не дёргайся к карману — здесь стреляют раньше вопроса."
COMBAT,WILD,"Чужой в секторе! Бери его на прицел, забираем только сухое!"
FOG,WILD,"Потянуло сладким из шахты — бросай железо, к герме бегом!"
HIDE,WILD,"Сирена! Кто не успел за створку — того с собой не тащим!"
```

#### `WR-03` — Санация лжи в `data/items.csv` (10 «кнопок `[E]/[R]`» + мёртвые заглушки + веса)
Нельзя обещать игроку механику, которой нет в коде. До реализации `ПР2` (см. Core RFC-04) переписать `desc_ru` этих 10 предметов на честную фактуру, а `15` огрызкам `<60` символов дать живой текст:
- `ammo_12g_incendiary` (`L9`): *«Редкие 12 калибра с зажигательной обмазкой. Собраны в химлаборатории; горячий пыж прижигает свежую слизь при выстреле из дробовика.»* (убрать ложь про `E:`)
- `black_market_shells` (`L46`): *«Дробовые патроны со спиленной маркировкой ящика. Бьют как обычная дробь, но на любом посту ОВБ вызовут лишний допрос.»*
- `homemade_9mm` (`L187`): *«Неровная девятка из подпольной гильзоплавки. Стреляет дёшево, садит ствол грязью и ценится только у нелегальных мастеров.»*
- `slime_scraper` (`L385`): *«Тяжёлый жестяной скребок ликвидаторов с обмотанной изолентой ручкой. Холодный инструмент для срыва бурой корки вручную или сдачи на пост зачистки.»*
- `uv_spotlight` (`L418`): *«Штатный УФ-прожектор из шкафов зачистки. Держите в руке вместо обычного фонаря: резкий фиолетовый луч высвечивает тени и чёрные следы без лишнего шума.»*
- `vacuum` (`L419`): *«Тяжёлый промышленный пылесос сборки НИИ с наглухо заклеенным мешком. Внутри ещё шуршит сухая пыль с нижних горизонтов — за такую банку на 8-м платят отдельно.»*
- Заглушки (`ammo_762tt:12`, `ammo_nagant:21`, `rubber_strip:341`, `tt_pistol:413`, `ppsh:281`, `nagant:244`): заменить обрубки на 2-строчные атмосферные описания (откуда, чьи штампы, зачем берут).
- **Масса и категория (`items.csv`):** исправить 109 «200-граммовых» бумажек/осколков/бирок на `10–30 г`, `ruble:343` на `0` (или `1` -> учесть безнал, раз кассы есть в лоре; минимум — опустить бумажные доки со `200 г` до `15–20 г`), перевести все чистые записки/архивные доки (`ballot`, `bleached_document`, `book`, `hermodoor_journal`, `pump_passport`, `quarantine_medcard`, `unsigned_order`, `blueprint_t1..t3_folder`) в `category=NOTE` или единый тег `document`, чтобы игрок сразу видел их жёлтой рамкой в инвентаре!

#### `WR-04` — Чистка «имён-призраков» и абсурда в `craft_recipes.csv` + синхронизация с реальными этажами
1. Убрать/привязать к реальным этажам `#1–#9, #12, #13` фантомные ссылки в `items.csv`:
   - `bottled_voice:61`: заменить *«Жан скупает...»* на *«Архивариус на восьмом принимает только нераспечатанные банки без трещин»*;
   - `idol_chernobog:190` / `strange_clot:399`: заменить безымянного *«Якова»* на *«старшего лаборанта в лабблоке девятого этажа»* (или дождаться `NpcStory` и действительно назвать лаборанта Яковом!);
   - `pushkin_shotgun:310`: заменить *«у ряда 88»* на *«у закрытых боксов депо №2 или в шкафу зачистки»*;
   - `track_diagram_scrap:411`: заменить `под -36 горизонтом` на `под депо №2 и стволом №1`;
   - `valve_tag:420`: заменить `ТЕПЛОТРАССЫ № 0` на `КОТЕЛЬНОЙ № 7`.
2. В [data/craft_recipes.csv](file:///C:/gigahrush2/data/craft_recipes.csv): убрать самоссылки (`L8` `track_diagram_scrap -> track_diagram_scrap`, `L11` `relay_diagram -> relay_diagram`) и убрать нелогичную выдачу продуктов с `borrowed_kitchen_key` (`L123` — вместо пайков с ключа открывать вскрытие консервных ящиков или кипячение в котелке, если ключ вообще нужен рецептам).

#### `WR-05` — Соединение ключей и закрытых шкафов в `src/game/floors/*` (`open`)
Проблема нулевой награды за исследование решается **без единой правки ядра**, одними словами из `tools/module_words.txt`:
- `crate_key()` уже объявлен в [src/game/floor_window.h](file:///C:/gigahrush2/src/game/floor_window.h) и [src/game/floor_crates.cpp#L47-L58](file:///C:/gigahrush2/src/game/floor_crates.cpp#L47-L58)!
- В модулях `archive`, `conduit`, `depot`, `hydroponics`, `infirmary`, `substation` вызывать `crate_key(...)` при размещении `safe` / `nii_locker` / `military_locker` / `guard_locker`, а сам ключ (`key` / `tut_cafe_key`) класть **не рядом с дверью**, а в противоположной опасной зоне того же этажа (например: ключ от `safe` в `archive` — в промёрзшем дальнем углу криоконтура; ключ от `military_locker` в `conduit` — на верхних мостках над газовым карманом; ключ от `nii_locker` в `infirmary` — в закрытом карантинном изоляторе).

#### `WR-06` — Оживление 15 этажных контейнеров и 15 лут-профилей (`containers.csv` + `loot_profiles.csv`)
В `src/game/floors/{conduit,depot,hydroponics,infirmary,substation}/` заменить вызовы однообразного `kitchen_cupboard` на уже готовые профильные контейнеры из [data/containers.csv#L21-L35](file:///C:/gigahrush2/data/containers.csv#L21-L35) (`conduit_tool_rack`, `conduit_hazmat_bin`, `conduit_valve_box`, `depot_tool_cabinet`, `depot_fuel_locker`, `depot_dispatcher_desk`, `hydro_spore_incubator`, `hydro_seed_locker`, `hydro_filter_rack`, `infirmary_med_cabinet`, `infirmary_quarantine_locker`, `infirmary_morgue_drawer`, `substation_relay_cabinet`, `substation_hv_locker`, `substation_switch_desk`) — с донастройкой их шансов в `loot_profiles.csv#L79-L122` и `crate_by_id` в `floor_crates.cpp`.

#### `WR-07` — Авторский «Пак записок-зацепок» (10 предметов категории `NOTE` в `items.csv` + раскладка по этажам)
Добавить 10 новых `NOTE`-предметов в `data/items.csv` (масса `20 г`, `category=NOTE`, живые истории с координатами реальных тайников на этом же или соседнем этаже) и положить их через `spawn_prop_from_id` в знаковые комнаты этажей:
1. `note_khrushi_stair_stash` *(Этаж #6 Хрущи, подъезд у мусоропровода)* — записка управдома, указывающая на тайник за решёткой в `padic` `#4` (*«Спрятал две коробки к ГП-5 и отвёртку на 4-м за щитком лестницы — если смену не вернули, забирай»*).
2. `note_boiler_valve_sabotage` *(Этаж #7 Котельная, у 3-го котла)* — рапорт кочегара о срыве бирки и том, что запасной манометр и бензин унесли на `depot` `#2`.
3. `note_archive_missing_shift` *(Этаж #8 Архив, криозал)* — оборванный табель пропавшей тройки ОВБ с номером сектора в `conduit` `#1` (настоящий нарративный мост к их вещам в дальнем кессоне `#1`!).
4. `note_collector_acid_bypass` *(Этаж #3 Коллектор)* — схема обхода кислотного лотка по верхнему настилу и записка водолаза о `sealed_veretar_sand` в слепом ответвлении.
5. `note_hydro_quarantine_order` *(Этаж #9 Гидропоника)* — ссора агронома и лаборанта НИИ: кто-то унёс споровый штамм в `infirmary` `#12`, чтобы сжечь в автоклаве.
6. `note_infirmary_box2` *(Этаж #12 Санчасть)* — карта пациента изолятора №2 с признанием, что перед карантином он спрятал пистолет и аптечку АИ-2 под койкой в правом крыле.
7. `note_substation_arc_log` *(Этаж #13 Подстанция)* — журнал дежурного электрика о том, кто скрутил катушку ПМЕ-211 и зачем обесточил ветку `khrushi` `#6`.
8. `note_depot_dead_drop` *(Этаж #2 Депо)* — угольный набросок перекупа о «сбросе в канаве №2» за цистерной (ведёт к реальному запертому ящику с оружием/патронами).
9. `note_padic_cult_chalk` *(Этаж #4 Падик)* — обрывок проповеди культиста, объясняющий, почему они не трогают некоторых тварей и чем метится «тихая дверь».
10. `note_blame_relay_cipher` *(Этаж #5 Блейм)* — перфолента сталкера Блейма с предупреждением о ложных сигналах рации и тайнике плат в релейной будке.

#### `WR-08` — Живые реакции на эти записки в диалогах (`dialogue_nodes.csv` + `dialogue_answers.csv` + `conditions.csv`)
В [data/conditions.csv](file:///C:/gigahrush2/data/conditions.csv) уже поддерживаются условия `own_item`! Это значит, что **уже в `open`** можно добавить 10 новых условий в `conditions.csv` (`has_note_boiler_valve`, `has_note_archive_missing`, `has_note_hydro_quarantine`...) и 10 веток в `ask_block` / `ask_floors` через `dialogue_answers.csv`:
- принёс `note_archive_missing_shift` ликвидатору -> у него открывается специальная реплика-ответ с реакцией на гибель смены и указанием, где искать шкаф;
- принёс `note_hydro_quarantine_order` учёному -> он оправдывается, обвиняет санчасть и выдаёт подсказку про код/шкаф в `#12`;
- принёс `note_padic_cult_chalk` культисту -> он впервые признаёт тебя «слышащим шов».
Это сразу создаёт иллюзию единого расследования через 11 этажей без единой строки C++!

#### `WR-09` — Чистка географии и «крючки» в `assets/lore/bloknet_board.tsv` и `bloknet_feed.tsv`
- Убрать или перепривязать отсылки на несуществующие этажи `#10`, `#11`, `#14` и `подвал 314` (`bloknet_board.tsv:17-25`) к реально существующим `#1`–`#9`, `#12`, `#13` (`Ствол #1`, `Депо #2`, `Коллектор #3`, `Блейм #5`, `Котельная #7`, `Санчасть #12`, `Подстанция #13`).
- Связать `10–15` постов `bloknet_feed.tsv` напрямую с реальными записками из `WR-07` и тайниками из `WR-05` (игрок читает в Блокнете тред про запертый шкаф у дальней градирни на `#8` и украденный ключ у щитовой — идёт на `#8` и **реально находит этот ключ и этот шкаф!**).

#### `WR-10` — Социальная и этическая калибровка `dialogue_nodes.csv` во время Самосбора
Добавить в `samosbor_warn` / `samosbor_warn_talk` / `hermetic_talk` и ситуационные развилки дилеммы тона *Pathologic*:
- почему `citizens` в панике не пускают к щитку;
- почему `cultists` перед самой волной просят не заваривать стык и слушают трубы;
- почему `liquidators` при `samosbor_active` ругаются матом на торгашей и требуют отойти от створки, а не читают 3-строчную справку про «уплотнитель двери».

---

### 5.2. `Core RFC` (ТЗ в `core-closure.md` для хозяина ядра)

Пять точечных расширений ядра, без которых контент упрётся в потолок прототипа:

1. **`RFC-CORE-01` (Диалоги — К3 + архитектура `conversation.cpp`):**
   - Расширить `COVERS` в `gen_dialogue_table.py` с `{"npc"}` на `{"npc", "prop", "item", "corpse", "board"}` — чтобы `read` записки (`NOTE`), осмотр трупа и терминала открывали узлы из `dialogue_entries.csv` напрямую.
   - Добавить `ConvDoor::Deed` (передача квестового/нарративного предмета с реакцией `EventBus` → `Chronicle`), `ConvDoor::Intel` (покупка слуха/кода за рубли или товар) и убрать/вынести 7 технических кнопок из корня `meeting` (перенести перевод исполнения выбора из ImGui в сим-тик 125 Гц — баг `#45`).
   - Прокинуть `NpcStory` / профессию NPC (`Archivist`, `Stoker`, `Medic`, `OVB_Officer`, `Trader`) в ключ выборки `dialogue_text(...)`, чтобы старый кочегар не говорил тем же голосом, что боец ОВБ.

2. **`RFC-CORE-02` (Квесты и `Desires` — З7г):**
   - Расширить `SOURCES` в `gen_quest_table.py` с `{"need"}` на `{"need", "faction", "story", "note", "samosbor"}`.
   - Добавить в `QuestDef` / `DesireRow`: `stage`, `nextQuest`, `targetFloor`, `rewardItem`, `rewardRel` (рост/падение отношения к фракции), `failOnSamosbor` (срочные квесты во время тревоги!).
   - Реализовать 5 авторских квестовых линеек на переходе этажей (например: *«Тайна пропавшей смены #8 -> #1»*, *«Саботаж задвижки #7 -> #2»*, *«Угнанные споры #9 -> #12»*, *«Голоса в банке для Архива #8»*, *«Пломба Блейма #5»*), включая хотя бы 2 моральных выбора во время Самосбора (сдать ли заражённого / поделиться ли последним фильтром с чужим постом).

3. **`RFC-CORE-03` (Фракционная политика, пропуска и торговля — Ф1):**
   - Заменить симметричную `add_mutual` в [faction_relations.cpp#L33-L39](file:///C:/gigahrush2/src/game/faction_relations.cpp#L33-L39) на асимметричную (или разделить личное отношение к игроку `Own` и межфракционную матрицу).
   - Пересмотреть `Cultists: +50` в `kMobVsFaction` ([faction.h#L82](file:///C:/gigahrush2/src/game/faction.h#L82)): культисты не должны дружить с каждой крысой-сборкой посреди жилых кварталов; вместо этого дать им пакт со строго определёнными порождениями Шва + включить `IntentFactionAssault` для стычек `Liquidators vs Cultists/Wild`.
   - Разделить `VendorKind` на 5 самостоятельных прайсов + подключить мёртвые колонки `science_value`, `contraband_score`, `deceptive_score` (Учёные платят ×2 за `science_value` с пломбой; Дикие — ×1.5 за `contraband_score`; Ликвидаторы конфискуют контрабанду или требуют поддельный пропуск из `conditions.csv`).

4. **`RFC-CORE-04` (Оживление 10 «лгущих» предметов и `NOTE` UI — ПР2):**
   - Либо реализовать `Action` в `actions.csv` / `item_table.cpp` для `uv_spotlight` (направленный луч по теням/слизи), `vacuum` (сбор тумана), `slime_scraper` (ручная зачистка), `smoke_candle_check` (индикатор газа/тяги), `radio` (прослушивание активной сводки этажей) и распаковки `stolen_filter_pack` / `slime_sample_silver` / `homemade_9mm` / `black_market_shells`, либо оставить `WR-03` как канон без обещания кнопок.
   - Починить вес `ruble` (безналичный/нулевой вес `0 г`) и массово перевести все бумажные документы из `MISC` в `NOTE` с удобным окном чтения.

5. **`RFC-CORE-05` (Именные NPC, недостроенные этажи и живой Блокнет — Н3 / А1 / Р9):**
   - Завезти в `population.cpp` реестр `NpcStory` (~10–15 именных NPC/скупщиков с жёсткой привязкой к этажам: **Яков** на `#9` или `#8`, **Жан** в `#8`, торговец оружейки в `#2`, старший кочегар в `#7`, санитар изолятора в `#12`).
   - Закрыть разрыв этажей `#10`, `#11`, `#14`, `#15`, `#-1`, `#-2` в `data/floors.csv` (чтобы лор Блокнета перестал ссылаться в пустоту) и сохранять посты игрока из `bloknet_ui.cpp` с триггером отклика от `Chronicle` / `rumour.cpp`.

---

## 6. КРИТИЧЕСКИЙ РЕЕСТР ДЕФЕКТОВ (СВОДНАЯ ТАБЛИЦА)

| № | Домен | Дефект | Точный адрес | Категория правки |
|---|---|---|---|---|
| 1 | Диалоги | Ровно 1 вход `social,npc,,meeting`, ноль записок/трупов/терминалов | [dialogue_entries.csv#L2](file:///C:/gigahrush2/data/dialogue_entries.csv#L2) | `Core RFC-01` |
| 2 | Диалоги | Корневое меню `meeting` перегружено на 16/16 кнопок (10 энциклопедических тем) | [dialogue_answers.csv#L2-L17](file:///C:/gigahrush2/data/dialogue_answers.csv#L2-L17), [conversation.h#L59](file:///C:/gigahrush2/src/game/conversation.h#L59) | `WR-02` + `Core RFC-01` |
| 3 | Диалоги | «Пятиголосие» без тайны и асимметрии (`wild` знает криоконтур и синтез НИИ) | [dialogue_nodes.csv#L585-L590](file:///C:/gigahrush2/data/dialogue_nodes.csv#L585-L590), [L757-L774](file:///C:/gigahrush2/data/dialogue_nodes.csv#L757-L774) | `WR-01` |
| 4 | Диалоги | Ложные обещания механик: жетоны, акты НИИ, лом, псевдолифт, рация, -10 вражда | [dialogue_nodes.csv#L226](file:///C:/gigahrush2/data/dialogue_nodes.csv#L226), [L234](file:///C:/gigahrush2/data/dialogue_nodes.csv#L234), [L247](file:///C:/gigahrush2/data/dialogue_nodes.csv#L247), [L278-L281](file:///C:/gigahrush2/data/dialogue_nodes.csv#L278-L281), [L849-L854](file:///C:/gigahrush2/data/dialogue_nodes.csv#L849-L854), [L929-L945](file:///C:/gigahrush2/data/dialogue_nodes.csv#L929-L945) | `WR-01..02` + `Core RFC-01..04` |
| 5 | Речь | Раскол `WILD` (сухой сталкер `L57-62` vs гопник «фраерок/чушка» `L275-285`) + слово «крафт» у НИИ | [speech_lines.csv#L275-L285](file:///C:/gigahrush2/data/speech_lines.csv#L275-L285), [dialogue_nodes.csv#L909](file:///C:/gigahrush2/data/dialogue_nodes.csv#L909) | `WR-01`, `WR-02` |
| 6 | Квесты | Ровно 1 квест `fetch_need`; 5 телесных нужд; награда = 1 крыса (`10 XP`) | [quests.csv#L2](file:///C:/gigahrush2/data/quests.csv#L2), [desire.cpp#L109-L154](file:///C:/gigahrush2/src/game/desire.cpp#L109-L154), [L255-L265](file:///C:/gigahrush2/src/game/desire.cpp#L255-L265) | `Core RFC-02` + `WR-07..08` |
| 7 | Фракции | Симметричная `add_mutual`, `Cultists:+50` к мобам, `VendorKind` из 3 вместо 5, мёртвые пропуска | [faction_relations.cpp#L33-L39](file:///C:/gigahrush2/src/game/faction_relations.cpp#L33-L39), [faction.h#L79-L86](file:///C:/gigahrush2/src/game/faction.h#L79-L86), [vendor.cpp#L5-L14](file:///C:/gigahrush2/src/game/vendor.cpp#L5-L14), [conditions.csv#L1-L100](file:///C:/gigahrush2/data/conditions.csv#L1-L100) | `Core RFC-03` |
| 8 | Предметы | 10 описаний в `items.csv` врут про кнопки `[E]`/`[R]` при пустом `action` | [items.csv#L9](file:///C:/gigahrush2/data/items.csv#L9), [L46](file:///C:/gigahrush2/data/items.csv#L46), [L187](file:///C:/gigahrush2/data/items.csv#L187), [L382-L397](file:///C:/gigahrush2/data/items.csv#L382-L397), [L418-L419](file:///C:/gigahrush2/data/items.csv#L418-L419) | `WR-03` / `Core RFC-04` |
| 9 | Предметы | 6 мёртвых колонок (`science_value`, `contraband_score`...), `109` MISC по `200 г`, 15 заглушек `<60` симв., призраки `Жан/Яков/ряд 88`, петли `craft_recipes.csv` | [check_csv_columns.cmake#L406-L447](file:///C:/gigahrush2/tools/check_csv_columns.cmake#L406-L447), [items.csv#L61](file:///C:/gigahrush2/data/items.csv#L61), [L190](file:///C:/gigahrush2/data/items.csv#L190), [L310](file:///C:/gigahrush2/data/items.csv#L310), [craft_recipes.csv#L8-L11](file:///C:/gigahrush2/data/craft_recipes.csv#L8-L11), [L123](file:///C:/gigahrush2/data/craft_recipes.csv#L123) | `WR-03`, `WR-04` + `Core RFC-03` |
| 10 | Этажи & Блокнет | `crate_key()` не вызван в этажах; 15 контейнеров/профилей мертвы; нет `#10/#11/#14/#15/#-1/#-2`; 0 именных NPC; Блокнет в RAM | [floor_crates.cpp#L47-L58](file:///C:/gigahrush2/src/game/floor_crates.cpp#L47-L58), [containers.csv#L21-L35](file:///C:/gigahrush2/data/containers.csv#L21-L35), [floors.csv#L1-L12](file:///C:/gigahrush2/data/floors.csv#L1-L12), [population.cpp#L30-L178](file:///C:/gigahrush2/src/game/population.cpp#L30-L178), [bloknet_ui.cpp#L550-L638](file:///C:/gigahrush2/src/app/bloknet_ui.cpp#L550-L638) | `WR-05..09` + `Core RFC-05` |
