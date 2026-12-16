> Зеркало артефакта art_HfQAarSZ (Obvious), HEAD исследования 01de89c. Источник истины по содержанию — артефакт; сюда положено, чтобы знания исследования жили в репо рядом с кодом.

# Исследование для спеки OD-1: touch-points шести вилок

**Режим:** read-only, код не менялся, ветки не создавались.
**HEAD исследования:** `01de89c` (вершина `origin/main`, `git fetch` на `cmp_Wn0bP2pL`). Это на 3 коммита новее HEAD аудита `8789ce0`.

## Что изменилось после 8789ce0 (влияет на адреса аудита)

Слились: PR #25 — триггеры Б27 (`9a82d83`), PR #26 — гейт ацикличности S33 (`25f1fab`), PR #27 — решения пачки 7 в core-closure (`01de89c`).

Затронуты именно файлы вилок:

- **`data/verbs.csv` / `verb_table.h`** — `kVerbCount` 21→**23** (`verb_table.h:49`): добавлены `samosbor`=21 и `samosbor_end`=22 (`verb_table.h:46-47`). Адреса строк в `verb_table.h` после 21-й позиции в аудите устарели.
- **`chronicle.h/.cpp`** — новые читатели `chronicle_floor_recent` (`chronicle.cpp:178-196`, объявление `chronicle.h:142-145`); число помнимых родов фактов 5→7 (`chronicle.cpp:17` static_assert).
- **`save.h/.cpp`, `app_save_bridge.*`** — `kSaveVersion` 51→**52** (`save.h:43`), в сейве появилась append-only секция «журнал повторов триггеров» (см. вилку 2).
- **`core-closure.md`** — добавлены «Решения пачки 7 — Обвязка» (см. вилку 6).

Не менялись: `barter.cpp/h`, `deed.cpp/h`, `rpg.cpp`, `mob_table.cpp`, `floor_registry.h`, `floor_catalog.h`, `desire.cpp`, `combat.cpp`, `needs_step.cpp`, `serve.cpp`, `macro_sim.h/.cpp`.

---

## Вилка 1. Деяние trade

### barter_commit — сигнатура и что на руках

- Объявление: `barter.h:55`; определение: `barter.cpp:138-186`.
- Сигнатура: `BarterPreview barter_commit(Inventory& own, const Equipped* ownEq, Inventory& their, const Equipped* theirEq, const BarterOffer& offer, const BarterTerms& terms, std::int64_t credit)`.
- Возвращает `BarterPreview`, который уже содержит **стоимость сделки**: `takeCost`, `givePay`, `cash = takeCost - givePay` (`barter.cpp:130`), `creditUsed`, `covered`, `ok`, `anyMarked` (`barter.cpp:130-137`). Всё нужное для фильтра по стоимости и для факта — на руках, ничего дополнительно считать не надо.
- **Единственный вызывающий** — консольная команда: `app_console_cmds.cpp:1197`; успешная сделка — ветка `if (done.ok)` (`app_console_cmds.cpp:1213`, вывод `[торг]` с `takeCost/givePay/creditUsed`). Издателя-игрового пути (NPC↔NPC, диалог) не существует — бартер сегодня доступен только через консоль.

### Паттерн вызова deed_publish у других издателей

- Сигнатура: `deed.h:17` — `deed_publish(EventBus& bus, VerbId verb, Entity actor, NpcHandle victim, const vec3& pos, std::uint64_t tick, std::uint32_t xp)`; инлайн-перегрузка `deed.h:19-23` берёт XP из `kVerbXp[verb]` и молча игнорирует `verb >= kVerbCount`.
- Тело (`deed.cpp:9-28`): верб + макро-клетка позиции пакуются в `ev.c`, XP — в `ev.d` (clamp u16 65535), актор — `ev.a`, жертва — `ev.b`. Не-человек-жертва — `kDeedNotPerson = 0xFFFFFFFE` (`deed.h:13`).
- Издатели:
  - `combat.cpp:164` — strike: `deed_publish(*c.bus, kVerbStrike, source, npc_handle(v->id, v->gen), c.at, c.tick)` (XP из таблицы).
  - `combat.cpp:246` — kill: XP передаётся явно (`price`).
  - `desire.cpp:297` — fulfil: `deed_publish(*c.bus, kVerbFulfil, c.executor, customer, tf ? tf->pos : vec3{}, c.tick, out.xp)` — XP из `quests.csv` (`out.xp = kQuestTable[...].fulfilXp`, `desire.cpp:266,273`).
  - `needs_step.cpp:40` — toilet: жертва `kInvalidHandle` (не человек).
  - `serve.cpp:239` — serve: `deed_publish(*ctx.bus, verb, e, whom, pos, ctx.tick)` — verb приходит из `serve_item_verb` (`serve.h:74`).
- Для trade: актор — `Entity` игрока/NPC, жертва — контрагент как `NpcHandle` (у издателей есть образец получения хэндла: `npc_handle(v->id, v->gen)`, `combat.cpp:164`); pos — позиция сделки; XP — `kVerbXp[kVerbTrade]` (сегодня 0, `verbs.csv` колонка xp у trade = 0).

### Фильтр по стоимости — аналог порога

- **Аналога порога стоимости в издателях деяний нет** (в `combat.cpp`, `desire.cpp`, `needs_step.cpp`, `serve.cpp` порогов нет — деяния публикуются безусловно при событии). Ближайшие механизмы фильтрации: `kDeedNotPerson` (`deed.h:13`) по жертве и u16-clamp XP (`deed.cpp`). Решение о пороге — за спекой; в коде место для него — между `barter_commit` и `deed_publish`, данные (`p.takeCost`, `p.givePay`) уже вычислены.

### КРИТИЧЕСКОЕ ОГРАНИЧЕНИЕ: rep_delta=0 у trade роняет факт

- `Chronicle::file` (`chronicle.cpp:14-17`): факт с нулевым окном памяти **не записывается** — `if (fact_window_ticks(kind) == 0) return false;`.
- Окно выводится из `rep_delta`: `fact_window_ticks` (`chronicle.h:22-27`) = 0 при `|kVerbRepDelta| == 0`.
- У `trade` в `verbs.csv` (строка 7) `rep_delta = 0` → **даже если barter вызовет deed_publish и потребитель зальёт факт в летопись, летопись его молча выронит.** Деяние дойдёт до EventBus (потребители XP/свидетеля), но не до ленты, которую читают триггеры Б27 и окна памяти.
- У новых `samosbor`/`samosbor_end` эта проблема решена ненулевым `rep_delta` (-16 / +1, `verbs.csv:23-24`) — это готовый образец: глагол-факт обязан иметь ненулевую rep-цену, даже если свидетелем она не потребляется (`verbs.csv:23`, примечание: «rep-дельта — только цена окна памяти»).
- Колонки `verbs.csv` для публикации trade есть все (13 колонок, строка заполнена); `kVerbTrade = 6` (`verb_table.h:31`).

---

## Вилка 2. Макрожурнал

### Устройство колец

- `Chronicle` (`chronicle.h:62-120`): два кольца в одном классе.
  - Факты: `kCapacity = 4096` (`chronicle.h:64`), `Fact` = 25 Б по проводу (`kFactWire`, `chronicle.h:56`; поля `chronicle.h:47-55`). Переполнение: `if (next_ - first_ > kCapacity) ++first_` (`chronicle.cpp:20-21`) — старые факты забываются.
  - Макрособытия: `kMacroCapacity = 256` (`chronicle.h:65`), `MacroEvent` = ровно 24 Б (`static_assert sizeof == 24`, `macro_sim.h:48`). Переполнение аналогично (`chronicle.cpp:46-47`).
- `MacroEventKind` (`macro_sim.h:15-25`): Birth, DeathOldAge, DeathAccident, Marriage, Migration, LevelMilestone, YearTurned — **боевых/мировых родов нет** (подтверждено на HEAD).
- Писатели макрокольца: `MacroSim` эмитит пачками до `kMacroEventCap = 64` (`macro_sim.h:236`); мост `chronicle_macro_ingest` (`chronicle.cpp:273-283`), вызов — `main.cpp:2428`. Читатели: `chronicle_macro_recent` (`chronicle.cpp:284+`), обход `macro_nth` (`chronicle.h:93-97`); потребители на HEAD — консоль/телеметрия (аудит §Б17).
- Писатели факт-кольца: найденный на HEAD путь — триггерная дверь `file_fact` (`trigger.cpp:412-413`, `ctx.chron->file(...)`), строки `samosbor_fact`/`samosbor_end_fact` (`data/triggers.csv:2-3`). Мост «EventBus Deed → chron->file» триггерами не покрыт и напрямую в коде не найден — отдельный потребитель деяний, пишущий в летопись, на HEAD отсутствует (согласуется с вилкой 1: publish есть, а автора факта из деяния — нет).

### Сериализация: что уже в сейве

- `SaveState` (`save.h:261-281`): `facts` (`std::vector<Fact>`) — сериализуется полностью (`save.cpp:713` write, `920-921` read; `h.factCount` в заголовке). `macroBlob` (`save.h:272`) — блоб `MacroSim::save_state` (`macro_sim.cpp:813-853`): собственный magic `kMacroBlobMagic`, без поля версии; `load_state` проверяет magic и размеры (`macro_sim.cpp:855+`). Запись в сейв — `app_save_bridge.cpp:238` (`ctx.macroSim.save_state(ctx.runState.macroBlob)`).
- **Макрокольцо хроники в сейв не едет**: `save_facts`/`load_facts` (`chronicle.cpp:76-100`) касаются только факт-кольца; `macroRing_` при `init()` обнуляется (`chronicle.cpp:38-40`) — макроистория умирает при загрузке. Подтверждает вилку аудита.
- **`kSaveVersion`** = 52 (`save.h:43`); проверка — жёсткая, **механизма миграции нет**: `save.cpp:785` `if (h.version != kSaveVersion) return fail(BadVersion)`. Бамп = старые сейвы отвергаются. Последний бамп 51→52 сделал Б27.

### Образец append-only секции в сейве (уже есть)

Журнал повторов триггеров (Б27, версия 52) — готовый паттерн:

- Элемент: `TriggerJournalEntry` (`trigger.h:46`), провод 4+8=12 Б; лимит `kTriggerJournalMax = 512` (`trigger.h:154`).
- Заголовок: `h.journalCount` (`save.h:93`, wire заголовка 72→76, `save.h:97`).
- Запись: **последняя секция payload, читается с конца** — «ничто в середине layout не съезжает» (`save.cpp:732-737`); чтение с конца (`save.cpp:836-850`); guard размера на чтении (`save.cpp:806`, `818-820`); проводный расчёт в `save_bytes_for` (`save.h:147-150`).
- Второй образец: `facts` — append-only по непрерывному `seq`, валидация при загрузке (`chronicle.cpp:83-91`: seq монотонны, `first_/next_` восстанавливаются).

### Факты для решения о минимальном макрожурнале (решение за спекой)

- Существующие лимиты-прецеденты: 512 строк × 12 Б (тригжурнал), 4096 × 25 Б (факты). 24 Б × 4096 ≈ 96 КБ — верхняя граница, если копировать ёмкость факт-кольца; 24 Б × 512 = 12 КБ — если тригжурнала.
- Компрессии в сейве нет ни в одной секции; ближайшее к упаковке — struct-of-arrays блоб `MacroSim` (`macro_sim.cpp:818-853`). Усечение — единственный известный коду механизм («читается с конца», лимит по kMax).
- Валидация при загрузке — по magic/размерам/непрерывности seq (два образца выше); версий секций нет, только глобальный `kSaveVersion`.

---

## Вилка 3. Сироты verbs.csv (profit, nest, hunt)

### Все вхождения

- `data/verbs.csv`: `nest` — строка 14, `haul` — 16, `hunt` — 15, `profit` — 17.
- `src/` — только сгенерированные таблицы (позиционные массивы): `verb_table.h` (все 10 колонковых массивов, позиции 13/14/16), `action_table.h:131-134` (звук «—»), `pose_table.h:94-97` (позы nest/hunt/profit).
- Тест: `tests/suite_rooms_object.inl:206` — `CHECK(item_verbs(bread)[kVerbProfit] == item_def(bread).value)` — единственный семантический читатель profit (вектор глаголов предмета выводится из `use_a`/`value_rub` items.csv; механику вывода `gen_item_table` я не вскрывал — отмечено как непроверенное).
- **Нюанс, которого нет в аудите:** `nest` имеет читателя через условие — `conditions.csv:84` `in_nest_room` (атом `room:self:nest:1`), компилируется в `condition_table.h:100,221`, используется диалогом `dialogue_answers.csv:156` («ЛОГОВО ТВАРЕЙ»). Снос строки `nest` сломает генерацию `condition_table` (контракт генераторов: неизвестный токен — hard error, docstring `gen_verb_table.py`) и диалог.
- `haul`: вне таблиц читателей в `src/` тоже нет (grep пуст) — статус тот же, что у сирот аудита, хотя аудит его не называл. Факт — к сведению спеки.
- Другие ссылки на имена сирот в `data/`: только `poses.csv:14-17`.

### Генерация и цена сноса

- `tools/gen_verb_table.py`: CSV — истина, заголовок коммитится, ctest `source_rules` сверяет число строк с `kVerbCount` (docstring; workflow `.github/workflows/source-rules.yml`).
- **Id — порядковый номер строки, STABLE BY CONTRACT, закон «только append»** (docstring: «a new verb is appended, never inserted (same law as materials.csv)»); сейвируемые структуры «keyed on these ordinals». Удаление средней строки сдвигает Id всех последующих глаголов (strike 17, kill 18, rob 19, craft 20, fulfil 21→…, samosbor*) — это ломает позиционные массивы (`kVerbNeedMask`, `action_table.h`, `pose_table.h`, векторы предметов) и формат сейва.
- Пересечения с Б28: ветки `b28`/`verb` в репо нет (`git branch -a` пусто по маске). План `markoaudit/plans/verbs-xp.md` (О3) заводит **новые** глаголы `live`/`travel` append'ом — с существующими сиротами не пересекается. Безопасный на main сценарий по правилам репо (§0 п.6 «закладка сносит предка тем же шагом») — тема спеки; фактические препятствия: `in_nest_room` (см. выше), тест `:206`, контракт стабильности Id.

---

## Вилка 4. Каталог этажей

### Текущая форма

- `floor_registry.h:12` — `ModuleId = std::uint16_t` (индекс модуля уже u16); `floor_registry.h:13-16` — **диапазон номеров этажей**: `kMinFloor = -127`, `kMaxFloor = 127`, `kFloorSlots = kMaxFloor - kMinFloor + 1` (255). Узкое место — не тип индекса (u16), а i8-диапазон номеров и фикс-массивы под него.
- `floor_catalog.h:15,32-33` — `kMaxClaims = kFloorSlots`, `claims_[kFloorSlots]`, `hasClaim_[kFloorSlots]`; `slot_of` через `FloorRegistry::valid_number` (`floor_catalog.h:29-31`).

### Полный список touch-points kFloorSlots / диапазона

| Место | Что завязано |
|---|---|
| `floor_registry.h:64` | `numberToModule_[kFloorSlots]` |
| `floor_catalog.h:15,32,33` | лимит заявок, два массива |
| `console.cpp:339,341,563,565` | scratch-буферы и обходы диапазона |
| `save.cpp:674-676` | комментарий-предупреждение: widening меняет структуру и формат |
| `save.cpp:1289-1290` | `static_assert(kMaxLoadHops >= kFloorSlots)` — держать вместе |
| `fast_travel.h:119` | битовая маска `(kFloorSlots + 7) / 8` → `kFastTravelWire` (в сейве, `save.h:277`) |
| `npc_pool.cpp:65`, `npc_pool.h:283,288` | `floorBuckets_` по слотам, `kInvalidBucketSlot` |
| `macro_sim.cpp:225-232,244` | `static_assert(kFloorSlots == 255)` точный, `<= 32767` (индекс i16), карты индексов |

### Сериализация каталога

- **Каталог заявок в сейве не живёт**: `FloorCatalog` строится из `data/floors.csv` при старте (`floor_catalog.cpp:33-37` `build_default_floor_catalog`; отказ при конфликте — `app_floor_setup.cpp:42`). В сейв едут: состояние этажа-снимками (`snapshot_floor`, `save.cpp:1876`) с собственным `kFloorFileVersion` (`save.cpp:2272,2296`), и `FastTravelState` — тот зависит от `kFloorSlots` через `fast_travel.h:119`, т.е. расширение диапазона **меняет провод сейва** (см. предупреждение `save.cpp:674-676`).
- Решение владельца о потолках u16 уже есть (core-closure §0а п.6, RT-13 — «потолки u8→u16 одобрены», ветка `marko/core-u16-ids`) — контекст для выбора формы.

---

## Вилка 5. XP-система

### Источники XP сегодня

- NPC-убийство: `xp_for_npc_kill` (`rpg.cpp:281-283`) = `scale_kill_xp(kVerbXp[kVerbKill], npcLevel)`; множители `scale_kill_xp` (`rpg.cpp:36-44`). Число — из `verbs.csv` колонка `xp` (kill=10, у остальных 0 — проверено по всему файлу).
- Монстры: `xp_for_monster_kill` (`rpg.cpp:278`) — `killXp` из строки `mobs.csv`.
- Квестовый fulfil-XP: **живёт в `quests.csv`** (колонки `id,source,success,xp,bonus,note`; строки fetch_need=45, fetch_heal=40), компилируется в `QuestDef::fulfilXp` (`quest_table.h:25`), читается в `desire.cpp:266,273` и передаётся в `deed_publish` явно (`desire.cpp:297-298`). Переезда в `verbs.csv:xp` в коде нет — вопрос вилки 6 аудита остаётся решением спеки.
- Зачисление: `award_xp` (`rpg.cpp:285+`) через лист `Quantity::Xp`.

### Компоненты для формулы base + danger + cost

| Компонент | Где данные | Статус |
|---|---|---|
| base (цена деяния) | `verbs.csv:xp` → `kVerbXp` (`verb_table.h:304`); для мобов `mobs.csv:killXp` | есть |
| danger (опасность этажа) | **Колонки в `floors.csv` нет** (заголовок: `number,module,start,ride_ms,door,shaft,note`). Danger выводится: `FloorSpec::hostility` (`floor_spec.h:20`, приходит из спецификации модуля, не CSV) → `danger_for_hostility` (`mob_spawn.cpp:257-263`, 0..1 → 1..5) → потребители `app_floor_setup.cpp:109`, `mob_spawn.cpp:275,524` | есть производным путём; отдельная колонка — решение Р13 (core-closure §0а п.4: ecology_anchor/econ_band отклонены в пользу единой колонки опасности) |
| враждебность → уровень | `mob_level_for_floor` (`mob_table.cpp:939-949`): `1 + depth01*8 + (dg-1)*0.55`, clamp 1..12, уровень не ниже authored danger | есть |
| cost (стоимость предметов) | `item_def(...).value` (items.csv `value_rub`); износ — `worn_value` (`item_charge.h:40`); стоимость лота — `BarterPreview.takeCost/givePay` (`barter.cpp:120-137`) | есть |
| XP-компоненты в таблицах | планы: глаголы несут xp сами после Б28 (verbs-xp.md О1), фоновые `live`/`travel` с xp (verbs-xp.md О3) | в данных только kill=10 |

Формула base+danger+cost собирается **без новых колонок** (danger — производный вызов `danger_for_hostility(spec.hostility)`); новая колонка опасности в `floors.csv` нужна только если спека примет Р13 как источник.

---

## Вилка 6. Core-closure: структура и что дописывать

- Файл: `markoaudit/plans/core-closure.md` (пути `Docs/core-closure.md` не существует — в аудите адрес указан приблизительно).
- Структура: §0а «Кандидаты ядра от линии marko1olo» (строка 2257), §0 «Правило аттрактора» (2278), §1 «Базис — сводная таблица» (2299), **§2 «Формы» (2338)** с подразделами `### БN. Название`.
- Формат записи в §2 (образец — Б3, строки 2356-2374): буллеты **«Форма: …» / «Сегодня: …» (с адресами файл:строка) / «Закладка: …»** + датированные вставки «Решение владельца ДД.ММ.ГГ: …» и «Попутный дефект — закрыт … (З3)». Ссылки на код в тексте — `` `имя@файл:строка` ``.
- Коммит `01de89c` (PR #27) уже занёс «Решения пачки 7 — Обвязка»: Б2/Б4/Б5/Б8/Б16 — «ЕСТЬ», S28 (cut_link), Б6/Р5 (с условием), Б7 (этапы Б28), Б22/ЗВ4 (триггер-строки Б27), Б25/Я4б (⏳), S25, S12, S33. Итог: «27 из 27 базисных закрыты решениями».
- **Режимов смерти (Iron Man / загрузка / воплощение) в файле нет** — grep по «Iron Man/режим» находит только чужие «режимы» (аномалий, гравитации). Подраздел Б16 (строка 3032) решений 16.12 о посмертии не содержит. Вилка аудита №1 подтверждена: решения 16.12 о смерти — в переписке, не в репо; место — §2/Б16 в формате выше.
- Шесть вилок аудита (§5) в файле не записаны — добавлять в том же стиле («Решение владельца 16.12/…» после разбора), фактура для них — этот документ.

---

## Резюме для отчёта

1. HEAD `01de89c` (3 коммита новее 8789ce0): слились триггеры Б27 и пачка 7 — затронуты `verb_table.h` (kVerbCount=23, +samosbor*), `chronicle.*` (+chronicle_floor_recent), сейв (v52, +журнал триггеров).
2. Вилка 1: `barter_commit` (`barter.cpp:138-186`) уже держит стоимость сделки; единственный издатель деяний — паттерн `deed_publish` с 6 издателями; **но `rep_delta=0` у trade → `Chronicle::file` факт молча уронит** (`chronicle.cpp:14-17` + `chronicle.h:22-27`) — окно памяти выводится из rep_delta.
3. Вилка 2: миграций в сейве нет вообще (`save.cpp:785` — hard reject); append-only образцы уже в v52 — журнал триггеров (512×12 Б, последняя секция с конца, `save.cpp:732-850`) и факты (4096×25 Б, непрерывный seq). Макрокольцо (256×24 Б) в сейв не едет, `MacroSim` блоб — без версии.
4. Вилка 3: снос сирот небесплатен — `nest` жив в `conditions.csv:84` (`in_nest_room`) и диалоге (`dialogue_answers.csv:156`), `profit` — в тесте `suite_rooms_object.inl:206`; Id глаголов STABLE BY CONTRACT, удаление строки сдвигает хвост и ломает формат сейва; ветки Б28 в репо нет.
5. Вилки 4-6: kFloorSlots=255 — это i8-диапазон этажей, touch-points — 8 групп, сейв ломается через `fast_travel.h:119`; XP: base (verbs/mobs.csv) + danger (производный `danger_for_hostility`, колонки в floors.csv нет — Р13) + cost (items value/worn_value) — формула собирается без новых данных; core-closure §2 — формат «Форма/Сегодня/Закладка» с датированными решениями, режимов смерти и шести вилок в нём нет.
