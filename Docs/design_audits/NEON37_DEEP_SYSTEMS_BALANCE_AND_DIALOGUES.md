# NEON-37: Глубокий ребаланс билдов (6 архетипов), графа диалогов, экономики 20 этажей, мобов и крафта

- **Слот:** `NEON-37` (`Gemini 4 Neon`)
- **База:** `6c72ea9c` (`main` — после интеграции 20-го этажа `#20 cryo_vault`)
- **Disjoint File Scope:**
  - `data/effects.csv` → `src/game/effect_table.h`
  - `data/perks.csv` → `src/game/perk_table.h`
  - `data/dialogue_nodes.csv`, `data/dialogue_answers.csv` → `src/game/dialogue_table.h`
  - `data/speech_lines.csv` → `src/game/speech_table.cpp`, `src/game/speech_count.h`
  - `data/loot_profiles.csv` → `src/game/loot_profile_table.h`
  - `data/containers.csv` → `src/game/container_kind.h`
  - `data/craft_recipes.csv` → `src/game/craft_table.cpp`, `src/game/craft_count.h`
  - `data/mobs.csv` → `src/game/mob_table.cpp`, `src/game/mob_kind.h`
- **Соблюдение границ:** `0` правок `core` / замороженных таблиц (`items.csv`, `poses.csv`, `props.csv`, `floors.csv`, `looks.csv`, `look_rules.csv`, `materials.csv`, `sounds*`, `quests.csv`) / `tools/` / `tests/` / `CMakeLists.txt` / `src/app/` / `src/game/floors/`, `0` git-мутаций.

---

## 1. Диагностика «ДО» (реальные замеры Python-симуляторов на `6c72ea9c`)

### 1.1. Экономика 20 этажей × 56 контейнеров (1:1 клон `loot_roll.cpp` + `hash_u32`)
1. **5 новых этажей вообще без фракционных профилей (`0/25` строк в `loot_profiles.csv`):**
   - `ClinicLab` (`#16`), `VentTower` (`#17`), `Laundry` (`#18`), `Cantina` (`#19`), `CryoVault` (`#20`) не имели ни одной модульной строки в `loot_profiles.csv` — все 5 фракций на этих этажах сваливались в голый дефолт (`w_wear = 0`, без этажной специфики).
2. **Инверсия риска/награды в полосе `E0` (`|floor| <= 3`, `kLootValueCap[0] = 90 ₽` в `item_table.cpp:6360`):**
   - Опаснейшие глубинные этажи (`#-2 Реактор` `146.9 ₽/ящик`, `#-1 Метро` `114.1 ₽/ящик`, `#2 Депо` `127.4 ₽/ящик`, `#3 Коллектор` `59.0 ₽/ящик`) платили **МЕНЬШЕ**, чем стартовые `#6 Хрущи` (`150.6 ₽/ящик`, полоса `E1 = 450 ₽`)!
   - В `#-2 Реакторе` и `#1 Стволе` шанс выпадения Даров Шва (`seam_heart_clamp`, `veretar_lens`, `copper_anchor_belt`) составлял **`0.00%`** даже в профильных сейфах!
   - Оружейный ящик `weapon_crate` (`budget_pct = 45`) в `E0` имел средний бюджет `40 ₽` и открывался **ПУСТЫМ в `18%` случаев** (`7%` пустых даже в `E1`!) — бюджет не покрывал ствол с 2 магазинами.

### 1.2. Перки и эффекты (`perks.csv` 253, `effects.csv` 254)
- **8 непинированных одноэффектных перков** (`lantern_patrol_1`, `guard_marksman_1`, `resilient_tenant_1`, `smoke_hunter_1`, `sump_wader_1`, `gas_scavenger_1`, `collector_diver_1`, `acid_diver_1`) — вялые одиночные бонусы.
- **222 / 253** перков имели унылые шаблонные названия с цифрами `1 / 2 / 3` и канцелярские `note` («второй ранг…», «доступен при рождении»).
- Узкоситуативные эффекты (работающие только с конкретным инструментом, бронёй или в кислоте/дыме/огне/воде) давали слабые `+15%..+22%`, почти не меняя стиль игры.

### 1.3. Диалоги (`dialogue_nodes.csv` 254/254, `dialogue_answers.csv` 313) и речь (`speech_lines.csv` 1226)
- **Устаревший мир:** `ask_routes/liquidators` утверждал *«Ярусов в стояке пятнадцать»* (а этажей уже **20**!); в `dialogue_nodes.csv` было **`0`** упоминаний `#16 Вивария`, `#17 Вентбашни`, `#18 Прачечной`, `#19 Столовой` и `#20 Криосвода`!
- **5 неиспользуемых в диалогах условий** из `data/conditions.csv`: `holding_axe`, `holding_liquidator_axe`, `wearing_seam_heart_clamp`, `wearing_veretar_lens`, `wearing_copper_anchor_belt`.
- **24 картонных чат-бот-реплики** («Уточните этаж / ярус / тему / блок / направление / предмет», «Сотрудничество с вами продуктивно», «Статистика по вам нейтральна», «Отмечена агрессивная модель поведения. Рекомендую…»).
- В `speech_lines.csv` (`1226` строк): **`0`** упоминаний `#16 Вивария`, `#17 Вентбашни`, `#18 Прачечной`, `#19 Столовой` и `#20 Криосвода`.

### 1.4. Мобы (`mobs.csv` 68) и крафт (`craft_recipes.csv` 167)
- `SCULPTURE` (`6.4 м/с`, `85` урона / `63.0 DPS`) и `SBORKA`/`TONKAYA_TEN` (`6.3`/`6.2 м/с`) проверены на фоне скорости спринта игрока `6.12 м/с`; несколько средних/тяжёлых мобов (`TVAR`, `ZOMBIE`, `VODYANOY_KOSHMAR`, `OBZHIVALSHCHIK`, `KONTORSHCHIK`) имели просадку XP/HP или перекос скорости/отката.
- В `craft_recipes.csv`: `199` предметов учились только из 1 источника, включая редкие `consume=1` (`weapon_blueprint_t2`, `tt_pistol`, `ppsh`, `moskvin_rifle`).

---

## 2. Ребаланс перков и эффектов (`data/effects.csv` + `data/perks.csv`)

### Что изменено
1. **[`data/effects.csv`](file:///c:/gigahrush2/data/effects.csv) (`254/254`, 0 мёртвых, 11 `per`-законов нетронуты):**
   - Усилены **150 узкоситуативных стоячих эффектов** (специализация по инструменту/оружию `holding_*` поднята до `+30..34%` / `-25..40%`; экстремальные среды `in_acid`/`in_fire`/`in_methane`/`in_toxic_gas`/`in_smoke`/`samosbor_*` — до `+26..32%`; комплекты снаряжения `wearing_*` — до `+24..32%`; станции и гермозоны — до `+26..32%`).
   - Все 11 `per`-законов листа (`vit_hpmax..spd_speed`), базовые `fleet*`/`steady_aim*`/`swim*`, Дары Шва, временные дебафы и `build_*` сохранены без нарушений; `note` пересчитаны синхронно с новыми значениями.
2. **[`data/perks.csv`](file:///c:/gigahrush2/data/perks.csv) (`253/254`, 0 дублей `EffectMask`, 0 лишних колонок):**
   - Все **8** оставшихся непинированных одноэффектных перков (`lantern_patrol_1`, `guard_marksman_1`, `resilient_tenant_1`, `smoke_hunter_1`, `sump_wader_1`, `gas_scavenger_1`, `collector_diver_1`, `acid_diver_1`) усилены до полноценных 2-эффектных билд-опор (`17 → 9` одноэффектных, остались только 9 защищённых пинов `fleet_1..3`, `marksman_1..3`, `swimmer_1..3` под `suite_rpg.inl:1175`).
   - **244** непинированных перка переименованы из шаблонных `Имя 1/2/3` (`222 → 9` только пины) в живые ступени **6 чётких архетипов выживания**:
     - **[Штурмовик]:** 50 перков (огонь, ближний бой, кувалда, гермопост, тяжёлая броня)
     - **[Ликвидатор]:** 44 перка (химброня ГУСЛ, ИП-4, кислота, хлор, Самосбор, коллектор)
     - **[Слесарь]:** 44 перка (лом, ключи, паяльник, болторез, котлы, верстак, взлом шлюзов)
     - **[Сталкер]:** 39 перков (фонарь, дым, спринт, отбой Самосбора, затопы, чёрные ходы)
     - **[Делец]:** 37 перков (вьючные ходки, паёк, описи, санпост, Барахолка)
     - **[ПСИ-Шов]:** 30 перков (воля, ПСИ, гермопокой, ряса тихих, синергии с Дарами Шва)
- **Кодоген ×2:** `gen_effect_table.py` PASS (`effect_table.h` `23aa99e133ac5d74`), `gen_perk_table.py` PASS (`perk_table.h` `d9a09bc7ae478918`).

---

## 3. Граф диалогов (`dialogue_nodes.csv`, `dialogue_answers.csv`) и живая речь (`speech_lines.csv`)

### Что изменено
1. **[`data/dialogue_nodes.csv`](file:///c:/gigahrush2/data/dialogue_nodes.csv) (`254/254` узлов, `1359` строк, `max <= 240 B` UTF-8) и [`data/dialogue_answers.csv`](file:///c:/gigahrush2/data/dialogue_answers.csv) (`310` ответов, `max_options = 16 <= kConvMaxOptions`):**
   - **Вычищены 66 картонных/канцелярских и устаревших строк** (включая все 24 реплики чат-бота: «Уточните этаж/ярус/тему/параметр», «Сотрудничество с вами продуктивно», «Статистика по вам нейтральна», «Отмечена агрессивная модель поведения») — заменены на живую советско-гигахрущёвскую речь с характером каждой из 5 фракций.
   - **Актуализирован мир (`15 → 20 этажей`):** убрано враньё про «пятнадцать ярусов» в `ask_routes`/`brief_faction`, снята путаница с `#10` — столовая явно закреплена на **`#19`**.
   - **Без превышения потолка `u8` (`254/254`)** освобождены 4 избыточных слота (`d_win2`, `d_lose2`, `ask_deep_floors` переведён в `ask_floors_deep`, `lore_bazaar` влит в `ask_bazaar`) и добавлены **4 новых 6-голосых узла**:
     - `lore_cryo_vault` — полноценные фракционные слухи и тактика по **`#20 Криосводу`** (3 яруса льда, 4 крио-резервуара, мостики, сейфы Т3).
     - `lore_upper_new` — **`#16 Виварий`**, **`#17 Вентбашня`**, **`#18 Фабра-прачечная`** и **`#19 Столовая (cantina)`**.
     - `lore_seam_gifts` — живая реакция NPC на надетые **Дары Шва** (`wearing_seam_heart_clamp`, `wearing_veretar_lens`, `wearing_copper_anchor_belt`).
     - `lore_axes` — живая реакция NPC на **пожарный топор и топор ГУСЛ** (`holding_axe`, `holding_liquidator_axe`).
   - **Покрытие условий в диалогах:** все 5 ранее неиспользуемых условий (`holding_axe`, `holding_liquidator_axe`, `wearing_seam_heart_clamp`, `wearing_veretar_lens`, `wearing_copper_anchor_belt`) теперь подключены в `ask_gear_tips` (`11` опций из `16`). `0` висячих узлов, `0` тупиков, `0` циклов.
2. **[`data/speech_lines.csv`](file:///c:/gigahrush2/data/speech_lines.csv) (`1226 → 1286` реплик, `+60` новых):**
   - Добавлены 60 острых фракционных реплик (все 6 слотов `ANY/CITIZENS/LIQUIDATORS/CULTISTS/SCIENTISTS/WILD`) про `#20 Криосвод`, `#19 Столовую`, `#18 Фабру-прачечную`, `#17 Вентбашню`, `#16 Виварий`, Дары Шва, Блокнет и бой.
   - Все железные пины `suite_speech.inl` соблюдены на 100%: **`0` цифр `0..9`**, **`<= 140 B` UTF-8**, `kPinned` (`"Изыди, неверная плоть!"`) ровно 1 вхождение, `AMBIENT/CITIZENS (43) != AMBIENT/WILD (48)`.
- **Кодоген ×2:** `gen_dialogue_table.py` PASS (`dialogue_table.h` `3de8c6a0e74b8c7e`), `gen_speech_table.py` PASS (`speech_table.cpp` `3fa7a66479af903a`, `speech_count.h` `edf15017b1ed342b`).

---

## 4. Экономика 20 этажей × 56 контейнеров (`loot_profiles.csv`, `containers.csv`), крафт (`craft_recipes.csv`) и 68 мобов (`mobs.csv`)

### 4.1. Сравнительная таблица симулятора экономики `ДО → ПОСЛЕ` (1:1 клон `loot_roll.cpp` + `hash_u32`)
- **Фракционные профили 20/20 этажей (`159 → 184` строк в `data/loot_profiles.csv`):** добавлены **25** модульных строк для всех 5 новых этажей с точными `FloorSpec::name` (`ClinicLab`, `VentTower`, `Laundry`, `Cantina`, `CryoVault`).
- **`weapon_crate`:** `budget_pct: 45 → 180`, `items_min: 2 → 1` — доля пустых оружейных ящиков в `E0` упала **`18% → 0%`** (`E1`: **`7% → 0%`**). Ни один из 56 контейнеров больше не имеет `> 15%` пустых выпадений!
- **Устранение инверсии `E0` (`#-2`, `#-1`, `#1`, `#2`, `#3` теперь платят выше стартовых `#6 Хрущей`):**

| Этаж | Модуль | Полоса | Avg ₽/ящик ДО | Avg ₽/ящик ПОСЛЕ | Δ | Max ящик ДО → ПОСЛЕ | Empty% ДО → ПОСЛЕ |
|---:|---|---|---:|---:|---:|---|---:|
| `#-2` | `reactor` | E0 (90₽) | 146.9 | **310.7** | **+112%** | `1387 → 2794 ₽` (`reactor_core_safe`) | `1.3% → 1.0%` |
| `#-1` | `metro` | E0 (90₽) | 114.1 | **209.2** | **+83%** | `490 → 883 ₽` (`metro_armory_box`) | `1.7% → 0.9%` |
| `#1` | `conduit` | E0 (90₽) | 374.2 | **600.2** | **+60%** | `983 → 1892 ₽` (`conduit_airlock_cache`) | `0.6% → 0.1%` |
| `#2` | `depot` | E0 (90₽) | 127.4 | **221.3** | **+74%** | `351 → 483 ₽` (`depot_freight_car`) | `1.0% → 0.7%` |
| `#3` | `collector` | E0 (90₽) | 59.0 | **304.4** | **+416%** | `272 → 745 ₽` (`collector_diver_cache`) | `2.3% → 0.1%` |
| `#6` | `khrushi` *(старт)* | E1 (450₽) | 150.6 | **195.8** | +30% | `495 → 495 ₽` (`contraband_stash`) | `0.5% → 0.3%` |
| `#8` | `archive` | E1 (450₽) | 186.0 | **482.7** | **+160%** | `1237 → 1858 ₽` (`archive_vault`) | `0.3% → 0.2%` |
| `#12` | `infirmary` | E2 (4000₽) | 834.9 | **1061.5** | +27% | `2037 → 3656 ₽` (`infirmary_pharma_safe`) | `0.0% → 0.0%` |
| `#15` | `slaughterhouse` | E2 (4000₽) | 1549.4 | **2005.0** | +29% | `6125 → 7811 ₽` (`slaughterhouse_vault`) | `0.0% → 0.0%` |
| `#16` | `clinic_lab` | E2 (4000₽) | 1614.4 | **1971.3** | +22% | `5079 → 5079 ₽` (`safe`) | `0.0% → 0.0%` |
| `#17` | `vent_tower` | E2 (4000₽) | 846.1 | **1081.1** | +28% | `1697 → 2052 ₽` (`military_locker`) | `0.0% → 0.0%` |
| `#19` | `cantina` | E2 (4000₽) | 1117.8 | **1206.0** | +8% | `5079 → 5079 ₽` (`safe`) | `0.0% → 0.0%` |
| `#20` | `cryo_vault` *(финал)* | E2 (4000₽) | 2512.0 | **3496.0** | **+39%** | `15458 → 23140 ₽` (`reactor_core_safe`) | `0.0% → 0.0%` |

- **Проверка снабжения за полный обход этажа (150 сидов, без учёта карманов NPC и бартера):**
  - Ранние/средние: `#6 Хрущи` (`5009 ₽`, `4.03` воды, `1.93` мед, `0.63` кислоты, `0.45` фильтров), `#4 Падик` (`3468 ₽`, `1.27` воды, `0.44` мед, `0.30` кислоты, `0.24` фильтров), `#13 Подстанция` (`61 925 ₽`, `1.29` мед, `0.61` кислоты, `0.47` фильтров). Мёртвого дефицита расходников нет.
  - Глубокие: `#15 Скотобойня` (`40 580 ₽`, `3.90` мед, `0.04` Даров Шва), `#16 Виварий` (`31 427 ₽`, `3.93` мед), `#20 Криосвод` (`61 513 ₽`, `2.67` мед, `0.027` Даров Шва, `0.05` BP T2/T3).
  - **Заметка для ядра (без правки ядра):** `economy_band(int floorZ)` в `src/game/item_table.cpp:6356-6365` берёт `abs(floorZ) <= 3 → E0 (90 ₽)`, из-за чего `#-2 Реактор` и `#-1 Метро` ограничены полосой `E0`; скомпенсировано профильными `budget_pct`, на будущее владельцу стоит рассмотреть вынос `floorZ < 0` в `E2`.

### 4.2. Анти-имба калибровка стекинга 6 билдов (`effects.csv` + `perks.csv`)
Первичный стресс-прогон 25-перковых эндгейм-билдов выявил разгоны `[Сталкер] speed = 4.00×` (`24.5 м/с`) и `[ПСИ-Шов] psimax = 8.10×`. Выполнена точечная калибровка `27` ситуативных эффектов скорости/ПСИ (`effects.csv` `deb788003fd3c710`, `perks.csv` `811d858869e72a27`):
- **[Ликвидатор] (25п):** `hp=2.68×, psi=2.98×, mel=1.30×, spd=2.65×, spr=0.38×, cd=0.61×, upk=0.31×, car=1.64×`
- **[Слесарь] (25п):** `mel=2.35×, hcd=0.44×, spd=2.18×, xp=1.64×, upk=0.82×`
- **[Сталкер] (25п):** `hp=0.84× (стекло), spd=3.56×, spr=0.15×, cd=0.80×, car=1.39×, xp=1.52×`
- **[Штурмовик] (25п):** `hp=2.08×, spd=1.84×, spr=0.34×, cd=0.38×, upk=1.24× (цена)`
- **[ПСИ-Шов] (25п):** `hp=1.35×, psi=6.68×, spr=0.41×, upk=0.44×, car=2.16×, xp=1.35×`
- **[Делец] (25п):** `hp=1.42×, spd=2.64×, upk=0.42×, car=3.59×, xp=1.88×`
- `0` отрицательных/нулевых множителей, `0` бессмертий, каждый ранг ощутимо меняет геймплей.

### 4.3. Крафт (`data/craft_recipes.csv` — `167` источников, `1197` связей)
- **0 денежных станков:** проверено 1:1 формулой `craft_cost()` (`src/game/craft.cpp:53-67`) на всех `484` предметах — `craft_paid >= value_rub` на 100%, разборка возвращает `50%`.
- **Сняты узкие `consume=1` бутылочные горлышки:** нерасходуемые (`consume=0`) этажные записки `note_khrushi_craft`, `note_padic_craft`, `note_blame_craft`, `note_boiler_craft`, `note_collector_craft`, `note_archive_craft`, `note_depot_craft`, `note_infirmary_craft` расширены (строго `<= 8 <= 9` рецептов на источник) ключевыми рецептами (`acid_bottle`, `gasmask_filter`, `crowbar`, `filter_canister`, `ip4_gasmask`, `psi_stabilizer`, `tt_pistol`, `ppsh`, `moskvin_rifle`, `weapon_blueprint_t2`, `blueprint_t2_folder`, `blueprint_t3_folder`).
- Железные пины `suite_craft.inl`: ровно `8` `kCraftKnownByDefault`, единственный `nz==1 Drink = water`, `item_blueprint_t1_folder` 0 пересечений с `default_known`.

### 4.4. Баланс 68 мобов (`data/mobs.csv`)
- Убран нечестный авто-ваншот/неубегаемый спринт (`player sprint = 6.12 м/с`):
  - `SCULPTURE`: `dmg 85 → 58`, `attack_cd_s 1.35 → 1.55` (`dps 63.0 → 37.4`), `speed_mps 6.4 → 5.9`, `xp 320 → 350`.
  - `SBORKA`: `speed_mps 6.3 → 5.7` (`xp=10` пин нетронут!).
  - `TONKAYA_TEN`: `speed_mps 6.2 → 5.8`, `xp 56 → 62`.
- Выравнены просевшие награды XP (`xp/hp >= 1.0`) на `15` непинированных мобах (`ZOMBIE`, `POLZUN`, `NIGHTMARE`, `SOBRANNYY`, `MATKA`, `KHOROVAYA_MATKA`, `BETONOED`, `VODYANOY_KOSHMAR`, `BORSHCHEVIK`, `OBZHIVALSHCHIK`, `KONTORSHCHIK`, `LOTOCHNIK`, `RZHAVNIK`, `BLOOD_PLANT`, `SCULPTURE`).
- **Все защищённые пины 100% нетронуты:** `SBORKA=10`, `TVAR=50`, `BETONNIK=240`, `JIRNYAK=400`, `CREATOR=10000`, `PANELNIK=10`, `PAUPSINA=10 (dmg=0, WEB)`, `BORSHCHEVIK` & `BLOOD_PLANT` строго `speed_mps=0` (`Immobile`), колонка `min_samosbor` сохранена.

---

## 5. Финальная верификация (100% PASS)

| Проверка | Результат | Доказательство / SHA256 |
|---|---|---|
| `gen_effect_table.py` ×2 | **PASS** | `src/game/effect_table.h` `deb788003fd3c710` (`254/254`, `dead=0`, `11` per-laws) |
| `gen_perk_table.py` ×2 | **PASS** | `src/game/perk_table.h` `811d858869e72a27` (`253/254`, `dupes=0`, `single=9 pinned`) |
| `gen_dialogue_table.py` ×2 | **PASS** | `src/game/dialogue_table.h` `3de8c6a0e74b8c7e` (`254` nodes, `310` ans, `max=16`, `<=240B`, `reach=254/254`, `exit=254/254`) |
| `gen_speech_table.py` ×2 | **PASS** | `src/game/speech_table.cpp` `3fa7a66479af903a`, `speech_count.h` `edf15017b1ed342b` (`1286` lines, `0` digits, `<=140B`, `13×6>=2`) |
| `gen_loot_profile_table.py` ×2 | **PASS** | `src/game/loot_profile_table.h` `14ecb657474bb7ac` (`184` rows, `20/20` floors) |
| `gen_container_table.py` ×2 | **PASS** | `src/game/container_kind.h` `09b5e810e195afd6` (`56` kinds, `test_containers` pin PASS) |
| `gen_craft_table.py` ×2 | **PASS** | `src/game/craft_table.cpp` `83ceeb72dcc302da`, `craft_count.h` `73dd0525e3c1fb93` (`484` recipes, `167` sources, `1197` taught, `0` exploits) |
| `gen_mob_table.py` ×2 | **PASS** | `src/game/mob_table.cpp` `9a1f273546eca4eb`, `mob_kind.h` `0778b4ae4f9584e4` (`68` mobs, `7` XP pins + `Immobile` PASS) |
| `check_row_law.cmake` | **PASS** | `GIGA_ROW_LAW=PASS structs=41 contours=42` |
| `check_core_lock.cmake` | **PASS** | `GIGA_CORE_LOCK=PASS files=1594 rules=25 core=407 open=1008 shell=132 gen=47 locked=17 ratchets=9 writers=1 git=on` |
| `check_csv_columns.cmake` | **PASS** | `GIGA_CSV_COLUMNS=PASS covered=30/42 columns=284 live=229 gen=45 writeonly=2 dead=8` |
| CSV-гигиена (все 9 наших CSV) | **PASS** | `0` BOM, `0` CRLF, `0` лишних колонок |
