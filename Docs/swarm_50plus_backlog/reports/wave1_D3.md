# ВОЛНА 1 · ОТЧЁТ СЛОТА D3 — `data/dialogue_nodes.csv` + `data/dialogue_answers.csv` (GH2-0311..GH2-0345)

Слот D3 · Tier T2-MED · Дата: 2026-12-16 · База: `origin/main` (`1019165` на старте правок,
перед пушем перечитан). Обязательное чтение исполнено дословно: `AGENTS.md`,
`Docs/00_CORE_LAW_READ_FIRST.md`, `Docs/PROMT_DOLBEZHKI_GH2_COMPACT.md` (все 666 строк),
`00_SWARM_50PLUS_ONBOARDING_AND_LOCK_RULES.md` (§3 потолки), все 35 строк тикетов §2 шарда 02,
`README.md`, `jirnyak.md`, шапка `CANON.md`, `CONTINUE.md` §Ветка и пуши, `tools/gen_dialogue_table.py`
(538 строк, до EOF), `tools/cond_rows.py` (функция `check`), `src/game/conversation.{h,cpp}`
(слоты/ `{bark}`), аудиты 19 §2.4C и 22 §2.3.

## СКОУП И ЧИСЛА ДО -> ПОСЛЕ

- Эксклюзивный скоуп соблюдён: правки только `data/dialogue_nodes.csv`, `data/dialogue_answers.csv`
  и производное `src/game/dialogue_table.h` (генерат по контракту коммитится) + этот отчёт.
- Шапки (`#header`) не тронуты; строки данных LF, UTF-8 без BOM; ссылки по имени.
- Узлы: 254 -> 254 (ПОТОЛОК `DialogueId` u8 ЗАБИТ — новых id не создать, `tools/gen_dialogue_table.py:181`).
- Строки узлов: 1359 -> 1359; строки-ответы: 311 -> **312** (единственная новая — GH2-0338).
- Правки текстов: 14 строк узлов (11 lore-баз + 3 голоса) + 1 ответ.

## КЛЮЧЕВОЙ ФАКТ ДЛЯ ВСЕХ ТИКЕТОВ «СОЗДАТЬ УЗЕЛ»

`DialogueId = std::uint8_t`, `kNoDialogue = 0xFF` (`src/game/dialogue_table.h:18-19`, пишет генератор).
Занято **254/254** уникальных id (`python3` подсчёт по CSV); генератор умирает на `len(order) >= NO_DIALOGUE`
(`tools/gen_dialogue_table.py:181`). Любой тикет со словами «создать подменю-узел» (0312, 0315, 0320, 0321, 0322,
0343 `quest_more`) к этому моменту уже исполнен другими коммитами ЛИБО не выражается без правки ядра —
это не заплатка в CSV, а потолок формы данных (см. RFC-заметку в NOTES).

## ВЕРДИКТЫ ПО ТИКЕТАМ

Формат: TICKET | FILES | VERIFIED | NOTES.

### GH2-0311 — честные 15 ярусов вместо «логистики горизонтов» (ИСПОЛНЕН СЛОТОМ)
- FILES: `data/dialogue_nodes.csv` (строка `ask_routes,liquidators`, :612), `src/game/dialogue_table.h`.
- VERIFIED: фраза «Логистика горизонтов от #-2 до #15» заменена на «Ярусов в стояке пятнадцать: от
  #-1 Метро и #-2 Реактора до #15. Где обвал — перегон меняется.» — 206 байт <= 240. Остаток вранья
  «шесть горизонтов» из `Audit 19 §2.4C` снят ранее коммитом `0a17125` (узел `lore_archive_vault/scientists`
  и ветки `brief_*`); строка :612 была последним «горизонтам» в блоке 610–615 — исполнена этим слотом.
  Полный проход по файлу: слов «горизонт» в смысле счёта этажей больше нет (остаточные 23 вхождения —
  «за горизонт тора» (Блейм, мегаструктура) и канцелярит `scientists`, не счётчик этажей).
- NOTES: `dialogue_nodes.csv:610-615` из тикета = блок `ask_routes` на HEAD после сдвига строк.

### GH2-0312..0314 — подменю `ask_deep_floors`, ветки `ask_metro`/`ask_reactor` (ALREADY_DONE)
- VERIFIED: ALREADY_DONE (`a9b55c4`, в `origin/main`). `ask_deep_floors` — 4 опции (3 ветки + НАЗАД,
  [data/dialogue_answers.csv:186-190]); `ask_metro`/`ask_reactor` — по 4; лор-узлы `lore_metro_marble`,
  `lore_metro_vagons`, `lore_metro_zavaly`, `lore_reactor_bshu`, `lore_reactor_moat`, `lore_reactor_dose`
  по 5 фракций ([data/dialogue_nodes.csv:1230-1276]). `ask_floors` не тронут (10/16).
- NOTES: ген ×2 sha256 совпал на этой базе.

### GH2-0315..0317 — подменю `ask_upper_floors`, Санчасть/Подстанция (ALREADY_DONE)
- VERIFIED: ALREADY_DONE (`2b91e7d`). `ask_upper_floors` — 5 опций (:216-227); `ask_infirmary`,
  `ask_substation` — по 4; `lore_infirmary_quarantine` (бокс №2, `note_infirmary_box2` синхронен),
  `lore_substation_rust_tin` — кислота по ржавчине/олову, синхронно с `substation_gen.cpp:368,383`
  (`m.rust`/`m.tin`; адрес :473-478 из аудита 22 протух — строки переехали, материя та же).

### GH2-0318..0319 — Базар и Скотобойня (ALREADY_DONE)
- VERIFIED: ALREADY_DONE (`f714367`). `ask_bazaar`/`ask_slaughterhouse` — по 4 опции; лор 5 фракций:
  `lore_bazaar_shanghai`, `lore_bazaar_lavki`, `lore_bazaar_lathe`, `lore_bazaar_smuggle`,
  `lore_slaughter_drains`, `lore_slaughter_blood_acid`, `lore_slaughter_water` (BS-10 диегетично:
  «Кровь с кислотой даёт удушливый газ… вода осадит облако» — без тех-жаргона).

### GH2-0320 — подменю `ask_chemistry` (BLOCKED: потолок узлов; содержание уже в игре)
- VERIFIED: BLOCKED(форма данных). Новый узел не создать — `DialogueId` 254/254 (см. шапку отчёта).
  Шесть правил из тикета УЖЕ звучат с существующих узлов (проверено grep-ом по файлу):
  штукатурка ломом — `lore_khrushi/wild` (:267), `status_calm/citizens` (:1156), `lore_metro/wild`;
  кислота по ржавчине — `lore_substation_rust_tin` (:1300-1305), `lore_infirmary_storage` (:1226);
  метан + огонь — `lore_methane_warn` (:672-677); топливо по воде — `lore_shortcuts/wild` (:253)
  («солярка плавает плёнкой по воде — кинь спичку»); токсичный газ + вода — `lore_slaughter_water`
  (:1313-1318); спирт — `lore_smuggle` (:167+), `lore_infirmary_autoclave`. Цифр урона и мета-жаргона 0.
- NOTES: единственное, чего нет — отдельного меню-сборника. Форма «химия одним узлом» — вопрос
  владельцу (потолок `DialogueId`); по существу правила озвучены, дубль-системы не плодил.

### GH2-0321 — подменю `ask_seam_gifts` (BLOCKED: потолок узлов)
- VERIFIED: BLOCKED(форма данных). Условия всех трёх Даров валидны для диалогового читателя
  (`cond_rows.check`: `wearing_seam_heart_clamp`/`wearing_veretar_lens`/`wearing_copper_anchor_belt`
  — VALID), но реакция требует СВОЕГО текстового узла — id нет. `ask_deep` забит 16/16, `ask_deep_floors`
  — 4/16, но вешать дар Шва на чужой лор-узел («про метро») — враньё, не делал.
- NOTES: тот же потолок `DialogueId` — RFC-заметка внизу отчёта.

### GH2-0322..0324 — угрозы: Псевдолифт, Самосбор, каменные твари (ALREADY_DONE)
- VERIFIED: ALREADY_DONE (`cc4d268`). `ask_survival` добит 15->16 (:60-75): ПРО ПОДМЕШЕННЫЙ ЛИФТ ->
  `lore_pseudolift` (приметы: без вызова, озон, красная щель, сбитое табло — BS-10), ПРО РАЗНЫЙ САМОСБОР ->
  `lore_samosbor_kinds` (правило засова BS-02), ПРО КАМЕННЫХ ТВАРЕЙ -> `lore_stone_threats`
  (Бетонник/Скульптура/Бетоноед). Отдельное `ask_threats` не заводилось — потолок `DialogueId`
  (честно зафиксировано в теле `cc4d268`).

### GH2-0325..0328 — оживление мёртвых условий, 8 из 11 (ALREADY_DONE)
- VERIFIED: ALREADY_DONE (`b28087b`, в `origin/main`; проверено `git show b28087b -- data/dialogue_answers.csv`).
  Заведены 10 условий: `partner_citizen`/`partner_liquidator`/`partner_cultist`/`partner_scientist`/
  `partner_wild` — через `partner_faction_fork` в `ask_standing` (5 веток `lore_who_*` + запасной выход);
  `in_kitchen` -> `kitchen_talk` в `ask_status`; `holding_bunker_lantern` -> `lore_bunker_lantern`,
  `holding_soldering_iron` -> `lore_soldering_iron`, `wearing_cultist_robe` -> `lore_cultist_robe`,
  `wearing_heavy_armor` -> `lore_heavy_armor` — в `ask_gear_tips` (8/16, потолок не задет).
- NOTES: GH2-0325 просил ещё и «в `chat`» — `chat` несёт `{bark}` (AMBIENT-речь фракции), фракция
  там уже звучит по условию узла; отдельная ветка не нужна — судьи `Audit 22 §2.3` «условие реально
  используется» выполнены.

### GH2-0329 — `in_kitchen` и `own_item` (РАЗДЕЛЬНО: in_kitchen ALREADY_DONE; own_item — не дефект CSV)
- VERIFIED: `in_kitchen` — ALREADY_DONE (`b28087b`, `ask_status` -> `kitchen_talk`, 5 голосов).
  `own_item` в диалогах невыразимо языком: `cond_rows.check(..., DIALOGUE)` отказывает —
  «'own_item' asks @item — dialogue names no item, the condition would never hold» (условие
  параметризовано предметом замка, у диалога такого слота нет). НО аудит 22 §2.3 протух:
  `own_item` имеет живых читателей — `data/interactables.csv:20` (`safe`) и `:25` (`locked_locker`),
  заведены `9153703`. Список «11 мёртвых условий» закрыт полностью: 10 в диалогах, 1 — в интеракабелях.
- NOTES: тикет DoD «0 из 11 условий не остаётся неиспользуемым» — ВЫПОЛНЕН на HEAD; вешать `own_item`
  на диалог невозможно без правки ядра (слот предмета в conversation) — не обходил.

### GH2-0330..0331 — кости (2-е фразы) и гермотревога (ALREADY_DONE)
- VERIFIED: ALREADY_DONE (`cc4d268`). `d_win`/`d_lose` получили ответы (сыграть ещё/банкир/хватит),
  узлы `d_win2`/`d_lose2` — вторые характерные фразы по 5 фракций; блок гермотревоги:
  `meeting,В ГЕРМОТРЕВОГЕ` (`in_hermetic_samosbor`) -> `hermetic_panic` -> `hermetic_debate`
  (спор об открытии засова, BS-02) -> `lore_hs`.

### GH2-0332 — наводки на `note_khrushi_stair_stash` и `note_padic_cult_chalk` (ИСПОЛНЕН СЛОТОМ)
- FILES: `data/dialogue_nodes.csv` (`lore_khrushi`, `lore_padic` — базовые тексты), `src/game/dialogue_table.h`.
- VERIFIED: «Свежая заплатка у марша — бей ломом: за ней тайник» (синхронно с текстом записки
  `data/items.csv:473`), 239 байт; «За сгоревшим щитком на третьей площадке видели свёрток»
  (синхронно с `items.csv:481`), 226 байт. Узлы достижимы (`ask_floors_living` — 6/16).
- NOTES: тикет называл несуществующие узлы `ask_khrushi`/`ask_padic` — их нет; носители — живые
  `lore_khrushi`/`lore_padic`, тайники `#6`/`#4` подтверждены по CSV предметов.

### GH2-0333 — наводки на `note_boiler_valve_sabotage` и `note_collector_acid_bypass` (ИСПОЛНЕН СЛОТОМ)
- FILES: `data/dialogue_nodes.csv` (`lore_boiler_steam`, `lore_collector_acid`), `src/game/dialogue_table.h`.
- VERIFIED: «Рапорт смены про сорванную задвижку лежит у котлов» (239 байт, синхронно `items.csv:474`
  — рапорт про задвижку № 3); «Обходчик оставил заметку про обход кислоты — искали её в ящиках
  у эстакад» (233 байта, синхронно `items.csv:476`). `ask_boiler` 7/16, `ask_collector` 6/16 — не тронуты.

### GH2-0334 — наводки на `note_archive_missing_shift` и `note_depot_dead_drop` (ИСПОЛНЕН СЛОТОМ)
- FILES: `data/dialogue_nodes.csv` (`lore_archive_vault`, `lore_depot_tunnels`), `src/game/dialogue_table.h`.
- VERIFIED: «Опись ночной смены так и осталась в сейфовой у стеллажа 4-Б» (229 байт, синхронно
  `items.csv:477` и `react_note_archive`); «У тупикового вагона тихо, а ЗИП в нём, сказывают, жив»
  (186 байт, синхронно `items.csv:480`). `ask_archive` 7/16, `ask_depot` 6/16.

### GH2-0335 — наводки на `note_hydro_quarantine_order` и `note_blame_relay_cipher` (ИСПОЛНЕН СЛОТОМ)
- FILES: `data/dialogue_nodes.csv` (`lore_hydro_sanlock`, `lore_blame`), `src/game/dialogue_table.h`.
- VERIFIED: «Приказ о карантине висит у шлюза, с ним и запас угля» (192 байта, синхронно `items.csv:478`);
  «В релейных будках гудит шифровка без питания — не сняли её» (239 байт, синхронно `items.csv:482`).
  `ask_hydroponics` 6/16; вторую наводку несёт `lore_blame` (достижим из `ask_floors_deep` и `ask_deep_floors`).

### GH2-0336 — стилистическая вычистка `meeting`/`q_*` (ALREADY_DONE)
- VERIFIED: ALREADY_DONE (`f98b2ae`). Узлы `q_nowork`/`q_broke`/`q_ask_*`/`q_rest` — живой советский
  говор по 5 фракций (проверено чтением строк :10-77); 0 строк > 240 байт.

### GH2-0337 — отклики в `deed_fork`/`relation_fork` (ALREADY_DONE)
- VERIFIED: ALREADY_DONE (`702ef0f`). `deed_fork` — 5 веток: лечение (`deed_healer`), убийство
  (`deed_killer`), грабёж (`deed_robber`), драка (`deed_brawler`), чистая летопись; `relation_fork` —
  4 ветки (`partner_trusted`/`friendly`/`hostile`/нейтрал). Все `cond` валидны по `conditions.csv`.
- NOTES: «диверсия» из тикета не выражается — в `conditions.csv` нет `deed_sabotage`; закрытый
  словарь не расширял (новое значение — слово владельцу). Четыре поступка из летописи покрыты.

### GH2-0338 — памятка о 4-цветных стояках и звуковом компасе (ИСПОЛНЕН СЛОТОМ)
- FILES: `data/dialogue_nodes.csv` (`lore_lifts` — базовый текст), `data/dialogue_answers.csv`
  (новая опция `ask_routes,ПРО ЦВЕТА И ЗВУК СТОЯКОВ`), `src/game/dialogue_table.h`.
- VERIFIED: `lore_lifts` переписан: «Стояки различай по лампам: красный, синий, янтарный, белый.
  Гул котлов ведёт в темноте. Гудит реле впустую — ищи запасную лестницу.» — 237 байт. Цвета —
  по BS-04/Аудит 21 §4 (`lift_beacon_red/cyan`, `sodium_depot_lamp`, `quartz_uv_lamp` — 4 оси
  `kLatticeCount = 4`); звуковой компас — гул котлов `#7`/трансформаторов `#13`. Новая опция
  в `ask_routes` (13 -> **14**, потолок 16 не задет, `ask_block`/`ask_floors` не тронуты) ведёт
  на существующий узел — 0 недостижимых, ген ×2 sha256 совпал, `kDialogueAnswerCount` 311 -> 312.
- NOTES: термин «тор» в репликах не звучит — «стояки» (0 мета-терминов).

### GH2-0339 — ценность бумажных улик у торговцев (ИСПОЛНЕН СЛОТОМ)
- FILES: `data/dialogue_nodes.csv` (`lore_bazaar` — базовый текст), `src/game/dialogue_table.h`.
- VERIFIED: «Обрывок путевой схемы, синька реле, бирка с задвижки — бумажные улики там дороже
  стволов» — 222 байта. Все три улики — РЕАЛЬНЫЕ предметы: `track_diagram_scrap` (`items.csv:411`),
  `relay_diagram` (`items.csv:331`), `valve_tag` (`items.csv:420`), BS-03. 0 недостижимых узлов.

### GH2-0340 — мел и сигнальные шашки как метки (ИСПОЛНЕН СЛОТОМ, с заменой фантома)
- FILES: `data/dialogue_nodes.csv` (`lore_bazaar_shanghai` — базовый текст), `src/game/dialogue_table.h`.
- VERIFIED: «Мели кресты у лавок, шашкой меть проход — без метки ходишь кругами» — 220 байт.
  Мел — реальный `chalk` (`items.csv:78`, штамп в `StainRGB`, `src/world/destruct.cpp:124`), BS-04.
- NOTES: предмета `flare` в `items.csv` НЕТ (проверено grep-ом) — тикет называл фантом; шашка
  взята реальная `smoke_candle_check` («Дымовая шашка проверки тяги», `items.csv:388`) — замена
  заземлена, не выдумана. 0 мета-терминов («128³», «тор»).

### GH2-0341 — скрипт-проверка всех строк `dialogue_nodes.csv` (ВЫПОЛНЕН СЛОТОМ)
- VERIFIED: python-скрипт по всему файлу (1359 строк): TODO/FIXME — **0**; непарных кавычек — **0**;
  `\r` — **0**; строк `ru` > 240 байт UTF-8 — **0**. Заголовок не менялся (`git diff` — только строки данных).

### GH2-0342 — скрипт-проверка `dialogue_answers.csv` (ВЫПОЛНЕН СЛОТОМ)
- VERIFIED: 312 строк: `max_options_per_node` = **16** (`ask_block` 14, `ask_floors` 10, `ask_survival` 16,
  `ask_deep` 16 — потолок не задет никем); битых ссылок `next` — **0**, `menu` — **0**; все `cond`
  валидны у читателя DIALOGUE (`cond_rows.check`) — **0** отказов; `door`/`on` — судит генератор
  (пройден ×2). `core_lock` PASS (`GIGA_CORE_LOCK=PASS files=1463 … locked=17`).

### GH2-0343 — ветка про квесты GH2-0302..0310 в `quest` (BLOCKED: квесты не существуют)
- VERIFIED: BLOCKED(вышестоящий тикет). В игре ровно 1 квест `fetch_need` (`data/quests.csv`, 1 строка);
  GH2-0302..0310 закрыты вердиктом BLOCKED(core) в `Docs/swarm_50plus_backlog/reports/GH2-0301_0310_quests_rfc.md`
  (генератор `gen_quest_table.py:31,66-71` роняет любую новую строку). Диалоговые наводки на
  несуществующие квесты — враньё лора, не делал. Узел `quest` 12/16 — слот есть, контента нет.
- NOTES: вернуться к тикету сразу после слова владельца по квестам (RFC уже оформлен слотом §1).

### GH2-0344 — 10 грубых реплик-отказов при низком отношении (ИСПОЛНЕН СЛОТОМ: 5+база, вторая пятёрка — потолок)
- FILES: `data/dialogue_nodes.csv` (`lore_rel_hostile`: база + голоса `liquidators`, `scientists`),
  `src/game/dialogue_table.h`.
- VERIFIED: узел `lore_rel_hostile` (отношение < -10, из `relation_fork`) переписан на грубые:
  база «Память у нас крепкая — сам виноват…» (139 байт), `citizens` «Отойди от нашего тамбура!»,
  `liquidators` «Знаем мы твои делишки…», `cultists` «Уйди с порога, пока тишина не ответила»,
  `scientists` «Протокол тебе не писан? Доверия — ниже плинтуса…» (канцелярит «Уровень доверия
  отрицательный» снят), `wild` «Ты ещё смеешь подходить?». Итого 5 грубых фракционных + грубая база.
- NOTES: вторые по 2 на фракцию не выразимы: генератор отказывает второму голосовому ряду узла
  («second voice row for %r», `tools/gen_dialogue_table.py:192-193`), новых узлов нет (254/254).
  Десятая строка потребовала бы правку ядра/формы — RFC-заметка ниже, не обходил.

### GH2-0345 — BFS-проверка достижимости графа (ВЫПОЛНЕН СЛОТОМ)
- VERIFIED: BFS от `dialogue_entries.csv` (`social,npc,,meeting`) по опциям с учётом `menu`-переходов:
  **достижимо 254/254 узлов, сирот — 0**. Двойная защита: явный скрипт этого отчёта + собственная
  проверка генератора (`no entry leads to: …`, `tools/gen_dialogue_table.py:346-353`) — оба прохода чистые.

## ГЕЙТЫ (ЗАМЕРЕНО НА ЭТОМ ДЕРЕВЕ)

- `python3 tools/gen_dialogue_table.py` ×2 — sha256 `src/game/dialogue_table.h` совпал
  (`03edc8fa…a54` после первой правки, финальный — после добора GH2-0338; повторный прогон байт-в-байт).
- `cmake -DGIGA_ROOT=. -P tools/check_core_lock.cmake` — **PASS** (`locked=17`, шапки нетронуты).
- `GIGA_ROOT=. cmake -P tools/check_csv_columns.cmake` — **PASS** (`covered=30/42 columns=284 live=229 gen=45 writeonly=2 dead=8`).
- `check_tables_fresh` — падает на `tools/gen_sound_table.py` («materials.csv water: … step_water»)
  **на ЧИСТОМ дереве тоже** (проверено `git stash`): дефект вне скоупа D3, уже зафиксирован слотом D1
  (`wave1_D1.md` NOTES п.1). Свежесть СВОЕЙ таблицы доказана напрямую: gen ×2 sha256 match.
- Сборка/ctest ядра в этой среде недоступны (нет macOS/MSVC-тулчейна); CSV-правки компиляции не требуют.

## RFC-ЗАМЕТКА (не обход стены — вопрос владельцу)

**Потолок `DialogueId` (u8, 254 id) забит — 254/254.** Тикеты §2 шарда 02, требующие новых узлов
(подменю `ask_chemistry`, `ask_seam_gifts`, вторые грубые реплики, будущие ветки), больше не выражаются
строками CSV. Форма данных — вопрос владельцу: расширение `DialogueId` до u16 (`src/game/dialogue_table.h:18`,
пишет `tools/gen_dialogue_table.py`) — правка генератора (класс `core`, `tools/**`), рою запрещена.
До слова владельца новые темы вешать только ответами существующих узлов (≤16 на узел) — как сделано
в GH2-0338. Попутный факт для аудита 22 §2.3: пункт «11 мёртвых условий» закрыт — `own_item` имеет
живых читателей `data/interactables.csv:20,25` (заведены `9153703`), в диалогах невыразим по Reader-правилу
`cond_rows.py` (спрашивает `@item`).

## ПРОТОКОЛ

- Коммиты: `feat(swarm/D3): GH2-0311+0332..0335+0338..0340+0344 наводки на записки, честные ярусы, цвета стояков, грубые отказы` — CSV ×2 + генерат + этот отчёт одним пушем.
- Пуш: `git pull --rebase origin main` -> прямо в `origin main`, без PR (CI мёртв — биллинг, слово владельца).
