# Слот data/conditions.csv — GH2-0436..GH2-0445 (шард 02, T2-MED), 2026-12-16

Ветка `swarm/data-conditions-csv`: `78d7fa1` (GH2-0443), `758e261` (блоки GH2-0441/0444), этот отчёт.
Таблица: 109 строк на базе аудита → 115 после слота. Шапка `id,atoms,note` не тронута (запертая, `tools/core_lock.txt`).

## Вердикты по тикетам

- **GH2-0436 — DONE (аудит, без правок файла).** Все 109 строк валидны: `tools/cond_rows.load()` судит каждый атом против `CondAtomKind`/`CondRole` (`src/game/condition_atom.h`), `Attr` (`src/game/rpg.h:19`), id предметов (`data/items.csv`), перков, глаголов-летописи, фракций, тегов комнат (`room.h`), фаз самосбора (`samosbor.h`) и материалов. Дублей логики 0 (нормализация множеств атомов `(kind,role,neg,obj,n)` — совпадений нет). Пороги в допустимых диапазонах (attr 1..255, worn 1..3, relation −128..127, bag ≥1).
- **GH2-0437 — ALREADY_DONE.** Условие уже есть: строка `samosbor_active` (атом `samosbor:self:active:1`), судится `CondAtomKind::Samosbor` (`src/game/condition_body.cpp`, фаза против `SamosborPhase`). Заявленный `in_samosbor_active` — точный дубль логики, добавлять его запрещает GH2-0436. Диалогам убежищ (BS-02) брать существующий id `samosbor_active`.
- **GH2-0438 — BLOCKED(core-RFC).** Рассудок — `RpgStats::psi` (`src/game/rpg.h:47`, u16 «current; max is derived»); `Attr` (`rpg.h:19`: str, agi, int, cha, wil, end, vit, spd) ПСИ не содержит. Оценщик psi не читает: `body_answer` по `CondAtomKind::Attr` берёт только `r->attr[]` (`src/game/condition_body.cpp`), иного вопроса о ресурсах в словаре нет. **RFC:** атом psi-порога (вид `psi`, порог как доля от выведенного максимума — нужен и текущий, и максимум; по образцу `carry_capacity_g` в `rpg.cpp:144`). Без него `low_psi_distress` не выражается. Ядро (`src/game/*` вне floors/programs) рою запрещён.
- **GH2-0439 — BLOCKED(core-RFC).** Переносимый вес в игре считается: `carry_capacity_g` (`src/game/rpg.cpp:139,144`, `Quantity::Carry`), масса предметов — колонка `mass_g` в `items.csv`. У оценщика вопроса о весе нет: `CondAtomKind` (`condition_atom.h:14`) не содержит weight/quantity, `Bag` считает только штуки одной строки. **RFC:** атом «носимая масса ≥/≤ доли `carry_capacity_g`» (сумма `mass_g` инвентаря против ёмкости). Без него `heavy_encumbrance` не выражается.
- **GH2-0440 — RFC (частично покрыто существующими строками).** Постатечные условия уже есть: 10 строк `has_note_*` (`note_khrushi_stair_stash` … `note_blame_relay_cipher`). Агрегат «несёт любую записку/улику» одним условием не выражается: атомы строки соединяются только через И (`cond_eval`, `src/game/condition.cpp`; `kCondAtomsMax = 4`, `condition_atom.h:46`), а ИЛИ диалога ограничено `kDialogueAnyOf = 2` (`src/game/dialogue_table.h:24`). **RFC:** bag-атом по тегу предмета — у всех 10 записок `tags_all` содержит `clue|document|lore|note` (`items.csv:473-482`); вид `bag_tag:self:clue:1` закрыл бы и GH2-0444.
- **GH2-0441 — DONE (строительные блоки, `758e261`).** Добавлены `holding_axe`, `holding_liquidator_axe` (worn, `axe`/`liquidator_axe` — `items.csv:39,216`); `holding_crowbar` уже был. Реплика про тайник за штукатуркой (BS-10): `cond=holding_crowbar|holding_axe` — ровно 2 anyOf; три инструмента — два ответа с общим `next`.
- **GH2-0442 — ALREADY_DONE (дубль не кладём).** Существующий `wearing_gasmask` (`worn:self:ip4_gasmask:1`) — точный ответ «СИЗ надет»: `Worn` в `condition_body.cpp` считает предмет по всем слотам (`kPersonSlots`), слот-параметра в атоме нет, у `ip4_gasmask` `equip_slot=grasp` (`items.csv:197`). Вариант «именно на части с `FormRole::Sense`» (`src/game/prop_form_table.h:25`) атомом не выражается — если такая семантика нужна, это вопрос ядра (RFC в духе GH2-0438). Как есть — `wearing_gasmask_sense` был бы точным дублем, запрещённым GH2-0436.
- **GH2-0443 — DONE (`78d7fa1`).** `high_reputation_ally,relation:partner::70`. Отношение в оценщике фракционное: `rel->at(rel_row(me), rel_row(them))` (`src/game/faction_relations.h:11`), `rel_row` — номер фракции записи, игрок включён (`faction_relations.cpp:43`). Порог 70 — планка выше `partner_trusted` (50) и достижимая: база 50 у дружественных пар (`faction_relations.cpp:23-24`), `лечиться +10` взаимно при свидетеле (`witness.cpp:192`, `rel_delta` в `verbs.csv`).
- **GH2-0444 — DONE-блоки + RFC (`758e261`).** Три Дара Шва разложены по своим слотам: `wearing_seam_heart_clamp` (core), `wearing_veretar_lens` (sense), `wearing_copper_anchor_belt` (core) — `items.csv:483-485`, тег `gift_of_seam`. Агрегат «один из трёх» — тем же RFC про ИЛИ/тег: реакция Cultists/Scientists/Liquidators пока собирается двумя ответами (`clamp|lens`, `belt`) на один `next`.
- **GH2-0445 — DONE (аудит покрытия, без правок).** Метод: все id из `conditions.csv` против всех полей `data/*.csv` (cond-колонки `dialogue_answers.csv`/`dialogue_entries.csv`, ссылки в `quests.csv.success` и др.) плюс `cond_row("…")` в `src/`. На базе аудита: **used 109/109, unused == 0** — DoD подтверждён. После слота unused == 6 (шесть новых строк) — контент вперёд использования (AGENTS.md, слово владельца 2026-12-10); потребители — BS-02, BS-10, реакции фракций. `cond_row("…")` в `src/` — 0 упоминаний: условия читаются только из таблиц.

## Верификация (общая)

- `python3 tools/gen_condition_table.py` ×2 — sha256 совпадает на каждом шаге: `696112b2` (109, база) → `8e4accca` (110) → `9e690a0c` (115).
- `cmake -DGIGA_ROOT=. -P tools/check_core_lock.cmake` — PASS files=1399 locked=17.
- `cmake -P tools/check_source_rules.cmake` — PASS files_scanned=539.
- `cmake -P tools/check_csv_columns.cmake` — PASS covered=26/38 columns=254.
- `cmake -P tools/check_ladder.cmake` — PASS files=471, hcycle=0, scycle=0.
- CSV-гигиена: LF, UTF-8 без BOM, 0 пустых строк, 0 `#`-комментариев, шапка не тронута.
- **BLOCKED(hw):** MSVC `/W4` и GPU `--shot` — Linux-песочница, проверяет интегратор.

## Сводка RFC к ядру (не править роем)

1. **Psi-порог** (GH2-0438): вопрос о `RpgStats::psi` и его выведенном максимуме — `src/game/condition_body.cpp` (case `Attr`), `src/game/rpg.h:47`.
2. **Вес/перегруз** (GH2-0439): вопрос о сумме `mass_g` против `carry_capacity_g` — `src/game/rpg.cpp:139`.
3. **Bag по тегу** (GH2-0440, GH2-0444): атом `bag_tag` по `tags_all` предметов — снимает и агрегат записок, и Дары Шва; ИЛИ на 10 объектов ни строкой (макс. 4 атома через И), ни диалогом (`kDialogueAnyOf = 2`) не достижимо.
