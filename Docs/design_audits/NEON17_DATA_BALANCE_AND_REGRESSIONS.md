# NEON-17: Хирургия данных, баланса и регрессий `game_test` (`HEAD 60f6024f`)

- **Слот:** `NEON-17` (`Gemini 4 Neon`)
- **База:** `60f6024f` (`origin/main 2d1e18eb` + `marko/main 57e40f42`)
- **Режим:** строго `Disjoint File Scope` (`data/{mobs,sound_cues,effects,perks,loot_profiles,dialogue_nodes,dialogue_answers,speech_lines}.csv` + их генераты `src/game/*`), 0 правок `core` / замороженных таблиц / `tests/` / `tools/`, 0 git-мутаций.

---

## 1. P0 Регрессия `game_test`: `perceive Borshchevik Immobile` — ПОЧИНЕНО

### Корень поломки (`[файл:строка]`)
- Коммит Obvious-роя `6955dae1` (`GH2-0463`) заменил `speed_mps = 0` на `0.35` в [`data/mobs.csv:43`](file:///c:/gigahrush2/data/mobs.csv#L43) (`BORSHCHEVIK`) и [`data/mobs.csv:65`](file:///c:/gigahrush2/data/mobs.csv#L65) (`BLOOD_PLANT`).
- Генератор [`tools/gen_mob_table.py:141-143`](file:///c:/gigahrush2/tools/gen_mob_table.py#L141-L143) выводит флаг `AiFlag::Immobile` **строго из `speed_mps == 0.0`** (`# Immobile is derived, not authored: speed 0 means turret/plant/carpet`).
- Тест [`tests/suite_perceive.inl:1078-1082`](file:///c:/gigahrush2/tests/suite_perceive.inl#L1078-L1082) проверяет `CHECK(has_flag(mob_def(MobKind::Borshchevik).aiFlags, AiFlag::Immobile))` и посыпался на `BORSHCHEVIK` без флага `Immobile`.

### Фикс и проверка
- Возвращено `speed_mps = 0` для `BORSHCHEVIK` (`data/mobs.csv:43`) и `BLOOD_PLANT` (`data/mobs.csv:65`).
- Перегенерированы [`src/game/mob_table.cpp`](file:///c:/gigahrush2/src/game/mob_table.cpp) (`sha256=59add702937f6f22`) и [`src/game/mob_kind.h`](file:///c:/gigahrush2/src/game/mob_kind.h) (`sha256=0778b4ae4f9584e4`) — оба прогона `gen_mob_table.py` побайтно идентичны; обе записи несут `f(AiFlag::Immobile)`.
- Все 7 золотых пинов `xp` из [`tests/suite_rpg.inl:96-112`](file:///c:/gigahrush2/tests/suite_rpg.inl#L96-L112) (`SBORKA=10`, `TVAR=50`, `BETONNIK=240`, `JIRNYAK=400`, `CREATOR=10000`, `PANELNIK=10`, `PAUPSINA=10`) сохранены без изменений.

### Регрессии `game_test` ВНЕ нашего скоупа (зафиксировано для L1)
- **`cat.claimed(10) == nullptr`:** [`tests/suite_floor_modules.inl:296-297`](file:///c:/gigahrush2/tests/suite_floor_modules.inl#L296-L297) и [`tests/suite_floorcatalog.inl:52`](file:///c:/gigahrush2/tests/suite_floorcatalog.inl#L52) пинят, что этажи `10` и `11` свободны, однако [`data/floors.csv:19`](file:///c:/gigahrush2/data/floors.csv#L19) уже занял этаж `10` модулем `cantina` (и добавлены `16=clinic_lab`, `17=vent_tower`, `18=laundry`). Поскольку и `data/floors.csv`, и `tests/` вне нашего скоупа — требует решения L1/владельца (обновить тест-пин или сдвинуть номер `cantina` со слота `10`).

---

## 2. Быстрая победа `Q6 RFC-12`: Двустволка на `shot_doublebarrel` — СДЕЛАНО

- В [`data/sound_cues.csv:17`](file:///c:/gigahrush2/data/sound_cues.csv#L17) строка `conscripts_doublebarrel` перепривязана с одиночного `shot_shell` (134 дБ) на существующий двухствольный `shot_doublebarrel` (137 дБ, два удара 12/70 в `shots/shell_double_01..02.wav`).
- Перегенерирован [`src/game/sound_cue_table.h`](file:///c:/gigahrush2/src/game/sound_cue_table.h) (`tools/gen_sound_cue_table.py` ×2, `sha256=dfa6a8612f03cb6b`) — `SoundRow::ShotDoublebarrel` получил первого реального потребителя без единой правки кода (строго по `CANON S34`).
- `data/materials.csv` и `data/sounds.csv` не тронуты.

---

## 3. Разоблачение `Q6 RFC-07` + Оживление всех мёртвых эффектов, перков и условий

### Факт-чек `Q6 RFC-07` (`254/254` в `data/effects.csv`)
Отчёт `wave1_Q6_rfc_07_effect_id_u16.md` ошибочно записал **26** строк в «мёртвые». Проверка кода [`tools/gen_effect_table.py:22-24`](file:///c:/gigahrush2/tools/gen_effect_table.py#L22-L24) показала, что **11 из 26 — ЖИВЫЕ законы листа (`per` = `vit`/`wil`/`str`/`agi`/`int`/`end`/`spd`)**, которые напрямую читает `sheet_quantity()` в `src/game/rpg.cpp`:
- `vit_hpmax`, `wil_psimax`, `str_melee`, `str_heavy`, `str_force`, `str_carry`, `agi_cooldown`, `agi_spread`, `int_xp`, `end_upkeep`, `spd_speed` — **НЕ ТРОНУТЫ** (их перековка сломала бы `suite_rpg.inl` и всю ролевую математику!).

Реально мёртвых эффектов было ровно **15** (`0` ссылок в CSV, `per == ""`):
- **4 временных без накладывателя + 1 шаблонный (`pit_vigor`)** перекованы на месте (с сохранением `id` и потолка `254/254`) в сильные стоячие билд-синергии, напрямую задействующие **5 ранее неиспользуемых условий** из [`data/conditions.csv:112-116`](file:///c:/gigahrush2/data/conditions.csv#L112-L116):
  1. `spore_exhaust` → стоячий `heavycooldown inv 0.35`, `when=holding_liquidator_axe` («Замах ГУСЛ»: ускорение тяжёлого топора аварийной группы 1/1.35)
  2. `smoke_cough` → стоячий `hpmax pct 0.25`, `when=wearing_seam_heart_clamp` («Резонанс Зажима»: +25% HP при ношении Сердечного Зажима Шва)
  3. `adrenaline_melee` → стоячий `melee pct 0.28`, `when=holding_axe` («Пожарный размах»: +28% ближнего урона с пожарным топором)
  4. `field_insight` → стоячий `xp pct 0.30`, `when=wearing_veretar_lens` («Выписка Веретара»: +30% опыта за деяния при ношении Глазницы Веретара)
  5. `pit_vigor` → стоячий `hpmax pct 0.28`, `when=wearing_copper_anchor_belt` («Опора Якоря»: +28% HP при ношении Медного Якоря Ликвидатора)
- **10 остальных мёртвых стоячих эффектов** (`spore_haze`, `spore_cough`, `gas_choke`, `gas_blur`, `brawler_knuckle`, `brawler_knuckle_3`, `heavy_blow_rhythm_3`, `ration_discipline_3`, `pit_vigor_2`, `pit_fury`) полностью введены в живой оборот через `data/perks.csv`.

### Хирургия [`data/perks.csv`](file:///c:/gigahrush2/data/perks.csv) (`253/254`)
1. **Починен скрытый CSV-брак (Boy-Scout Rule):** **25 строк** (`perks.csv:31,54,62,76,81,88,90,117,126,127,129,132,135,141,162,174,189,192,195,198,204,210,222,246,249`) имели неэкранированные запятые в колонке `note` (`len(row) > 7`). Все 25 обёрнуты в RFC 4180 кавычки `"..."` → `extra_cols: 25 → 0`.
2. **Снесены оба дубля `EffectMask` (`2 → 0`):**
   - `iron_fist_1` (дублировал `block_bruiser_1`): переведён на `brawler_knuckle|brawler_knuckle_3` (+30% melee / -12% speed).
   - `pit_brawler_3` (дублировал `heavy_breaker_3`): переведён на `pit_vigor_2|heavy_blow_rhythm_3|pit_fury` (+30% force, -17% heavy cooldown / -10% xp).
3. **Усилены 9 одноэффектных перков** (не трогая базовые `fleet_1..3` / `marksman_1..3` / `swimmer_1..3` под `suite_rpg.inl:1175`):
   - `chem_walker_2` (`+gas_blur`), `chem_liquidator_1` (`+spore_exhaust`), `chem_liquidator_2` (`+ration_discipline_3`), `samosbor_responder_1` (`+spore_haze`), `fog_breacher_1` (`+gas_choke|spore_cough` — хардкор-билд Самосбора), `gusl_trooper_1` (`+pit_vigor`), `siren_evader_1` (`+smoke_cough`), `tunnel_warden_1` (`+field_insight`), `hazard_trooper_1` (`+adrenaline_melee`).
- **Итог `ДО → ПОСЛЕ`:**
  - Мёртвых эффектов в `data/effects.csv`: **`15 → 0`** (254/254 живы: 11 `per` + 243 в CSV).
  - Дублирующихся `EffectMask` в `data/perks.csv`: **`2 → 0`**.
  - Строк `perks.csv` с лишними столбцами (неэкранированные запятые): **`25 → 0`**.
  - Неиспользуемых условий в `data/conditions.csv`: **`6 → 0`** (`115/115` живы — 5 через эффекты + `high_reputation_ally` в `dialogue_answers.csv`).

---

## 4. Аудит и доводка лута, крафта, диалогов и 4 новых программ

1. **[`data/loot_profiles.csv`](file:///c:/gigahrush2/data/loot_profiles.csv) (`159` строк, `gen_loot_profile_table.py` ×2):**
   - Выравнен перекос `RT-23`: на 6 новых этажах (`Infirmary`, `Substation`, `Bazaar`, `Slaughterhouse`, `Metro`, `Reactor`) у фракций `Liquidators`/`Cultists`/`Scientists`/`Wild` уже был `w_wear = 45..130`, а на 9 старых (`Khrushi`, `Padic`, `Blame`, `Boiler`, `Collector`, `Archive`, `Depot`, `Hydroponics`, `Conduit`) оставался `w_wear = 0`. Проставлены градированные веса `w_wear = 35..110` на всех **36** модульных профилях (базовые строки `2..6` без модуля оставлены нетронутыми).
   - Проверены все 42 контейнера [`data/containers.csv`](file:///c:/gigahrush2/data/containers.csv): 0 битых ссылок на профили; 14 зарезервированных этажных `crate_*` профилей в `loot_profiles.csv` сохранены (политика «контент вперёд использования — можно»).
2. **[`data/craft_recipes.csv`](file:///c:/gigahrush2/data/craft_recipes.csv) (`157` источников):**
   - Пин [`tests/suite_craft.inl:101,263`](file:///c:/gigahrush2/tests/suite_craft.inl#L263) подтверждён без изменений: ровно `8` `kCraftKnownByDefault` (`bread|water|bandage|wet_rag_bundle|knife|chalk|ammo_9mm|rubber_door_wedge`), единственный `nz == 1` `Drink` = `water`. Единственный `unlock_item` с `spawn_w_milli == 0` (`overexposed_photo` в `incendiary_reload_note`) достижим через крафт (`item_record_exposure_notice`, `item_post_samosbor_probe_kit`, `item_veretar_sand`).
3. **Диалоги, речь и 4 новые программы (`tape_decrypt`, `relay_logic`, `signal_tuner`, `valve_balance`):**
   - **Честный разбор, почему 4 программы НЕЛЬЗЯ повесить полноценными диалоговыми деревьями в `data/dialogue_nodes.csv` сейчас:**
     1. В [`data/dialogue_nodes.csv`](file:///c:/gigahrush2/data/dialogue_nodes.csv) занято ровно **`254 / 254` уникальных узлов** (`DialogueId = uint8_t`, `NO_DIALOGUE = 0xFF` в [`tools/gen_dialogue_table.py:60,181`](file:///c:/gigahrush2/tools/gen_dialogue_table.py#L60)) — **0 свободных слотов** под стартовые/ходовые/итоговые узлы 4 программ (для каждой нужно 6–8 узлов = ~28 новых узлов).
     2. У `relay_logic` ([`src/game/programs/relay_logic.h:11-31`](file:///c:/gigahrush2/src/game/programs/relay_logic.h#L11-L31)) 17 активных ходов (`Toggle0..15 + Leave`), что превышает `kConvMaxOptions = 16` (`conversation.h:59`).
     3. Запуск терминальных программ по канону привязывается к навесам (терминал/щиток/манометр), что ждёт форму `К3` (вход разговора с навеса).
   - **Что реально сделано в рамках открытого формата:**
     - В [`data/dialogue_answers.csv`](file:///c:/gigahrush2/data/dialogue_answers.csv) в `ask_standing` (6 → 7 опций ≤ 16) подключено последнее неиспользуемое условие `high_reputation_ally` → `lore_rel_trusted` (`0` новых узлов).
     - В [`data/dialogue_nodes.csv`](file:///c:/gigahrush2/data/dialogue_nodes.csv) усилены 4 существующих узла (`lore_archive_evm`, `lore_power`, `lore_boiler_steam`, `lore_substation`, строго `<= 240 B` UTF-8) точными советскими наводками на `tape_decrypt`, `relay_logic`, `signal_tuner`, `valve_balance`.
     - В [`data/speech_lines.csv`](file:///c:/gigahrush2/data/speech_lines.csv) добавлены **12 атмосферных реплик** (`1214 → 1226`) для всех фракций про перфоленты, релейные щитки, пеленгатор и манометры контура (строго **0 цифр `0..9`** под [`tests/suite_speech.inl:74,86`](file:///c:/gigahrush2/tests/suite_speech.inl#L86), `<= 140 B` UTF-8, 0 тех-жаргона).

---

## 5. Верификация (100% PASS)

| Проверка | Результат | Доказательство / SHA256 |
|---|---|---|
| `gen_mob_table.py` ×2 | **PASS** | `mob_table.cpp` `59add702937f6f22`, `mob_kind.h` `0778b4ae4f9584e4` |
| `gen_sound_cue_table.py` ×2 | **PASS** | `sound_cue_table.h` `dfa6a8612f03cb6b` (`ShotDoublebarrel` wired) |
| `gen_effect_table.py` ×2 | **PASS** | `effect_table.h` `88b8f7ed55fb1762` (`254/254`, `dead=0`) |
| `gen_perk_table.py` ×2 | **PASS** | `perk_table.h` `37c8ea7f30bbe546` (`253/254`, `dupes=0`, `extra=0`) |
| `gen_loot_profile_table.py` ×2 | **PASS** | `loot_profile_table.h` `cbaf0d0b700f92f2` (`159` rows, `+36 w_wear`) |
| `gen_dialogue_table.py` ×2 | **PASS** | `dialogue_table.h` `e85fbecf14b519f1` (`254` nodes, `313` answers, `max=16`) |
| `gen_speech_table.py` ×2 | **PASS** | `speech_table.cpp` `874d4afe7034d8b9`, `speech_count.h` `7432ed5617ccbcdc` (`1226` lines, `0` digits, `<=140B`) |
| `check_row_law.cmake` | **PASS** | `GIGA_ROW_LAW=PASS structs=41 contours=42` |
| `check_core_lock.cmake` | **PASS** | `GIGA_CORE_LOCK=PASS files=1508` |
| `check_csv_columns.cmake` | **PASS** | `GIGA_CSV_COLUMNS=PASS covered=30/42 columns=284 live=229 gen=45` |
| 12 CSV-инвариантов (`GH2-0969`) | **PASS** | `0` BOM, `0` CRLF, `0` пустых строк, `0` `#`, `0` лишних колонок по всем `data/*.csv` |
