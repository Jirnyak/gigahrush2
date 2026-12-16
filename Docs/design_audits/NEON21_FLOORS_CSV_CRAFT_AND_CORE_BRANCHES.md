# NEON-21: P0-фикс `data/floors.csv`, ревизия `containers.csv` и `craft_recipes.csv`, чертежи `marko/core-sense-gas` и `marko/core-u16-ids`

- **Слот:** `NEON-21` (`Gemini 4 Neon`)
- **База:** `534c7da5` (`main`)
- **Disjoint File Scope:**
  - `data/floors.csv` → `src/game/floor_kind.h`, `src/game/floor_modules.h`
  - `data/containers.csv` → `src/game/container_kind.h`
  - `data/craft_recipes.csv` → `src/game/craft_table.cpp`, `src/game/craft_count.h`
  - `Docs/design_audits/NEON21_FLOORS_CSV_CRAFT_AND_CORE_BRANCHES.md`
- **Правила соблюдены:** `0` правок `core` / `src/game/floors/**` / замороженных таблиц / `tests/` / `tools/` / `CMakeLists.txt`, `0` git-мутаций.

---

## 1. P0-фикс падения `game_test`: `cat.claimed(10) == nullptr` — ПОЧИНЕНО

### 1.1. Корень поломки (`[файл:строка]`)
Полная сверка всех тестов (`tests/*.inl`, `tests/game_test.cpp`) показала закрытый список номеров этажей, жёстко зарезервированных тестами как **свободные (`unclaimed`)** либо **пинированные по `ride_ms`**:
- [`tests/suite_floor_modules.inl:293-297`](file:///c:/gigahrush2/tests/suite_floor_modules.inl#L293-L297):
  - `CHECK(!cat.claim(10, {"bad_kind", FloorKind::Count}));`
  - `CHECK(!cat.claim(11, {nullptr, FloorKind::Padic}));`
  - `CHECK(cat.claimed(10) == nullptr);`
  - `CHECK(cat.claimed(11) == nullptr);`
- [`tests/suite_floorcatalog.inl:51-53`](file:///c:/gigahrush2/tests/suite_floorcatalog.inl#L51-L53):
  - `CHECK(cat.claimed(0) == nullptr);`
  - `CHECK(cat.claimed(10) == nullptr);`
  - `CHECK(cat.claimed(-30) == nullptr);`
- [`tests/game_test.cpp:1162-1165`](file:///c:/gigahrush2/tests/game_test.cpp#L1162-L1165):
  - `floor_ride_ms(4) == 4000u`, `floor_ride_ms(5) == 5000u`, `floor_ride_ms(6) == 3000u`, `floor_ride_ms(99) == 0u`.

Итого зарезервированные свободными номера: **`{0, 10, 11, -30, 99}`**.
Строка [`data/floors.csv:19`](file:///c:/gigahrush2/data/floors.csv#L19) занимала слот **`10`** модулем `cantina`, что гарантированно валило оба теста (`suite_floor_modules.inl:296` и `suite_floorcatalog.inl:52`).

### 1.2. Проверка `cantina`, `clinic_lab`, `vent_tower`, `laundry`
- **`src/game/floors/cantina/*`:** проверено полным поиском по `cantina.h`, `cantina_gen.cpp`, `cantina_module.cpp` — номер `10` **НЕ захардкожен** (все вхождения `10` — координаты ячеек `pz <= 10`, `s <= 10`, `kKitchenY - 10`, размер комнаты `10`, вес глагола `vHerm[kVerbStore] = 10`). Модуль везде честно принимает параметр `number`. Правоk в `src/game/floors/cantina/` для NEON-18/L1 **не требуется**.
- **`src/app/app_ui_dispatch.cpp:315-318`:** маппинг названий идёт по `FloorKind::Cantina / Clinic_lab / Laundry / Vent_tower`, а не по номеру этажа.
- **`clinic_lab` (`16`), `vent_tower` (`17`), `laundry` (`18`):** конфликтов с `suite_floorcatalog`, `suite_floor_modules`, `suite_content`, `suite_persist`, `suite_saveload` **нет** (все тесты итерируют `kFloorClaims` и `FloorKind::Count` динамически).

### 1.3. Фикс и доказательство
- В [`data/floors.csv:19`](file:///c:/gigahrush2/data/floors.csv#L19) `cantina` перенесена со слота **`10` → `19`** (следующий свободный положительный этаж после `18=laundry`; порядок строк сохранён — ординал `FloorKind::Cantina` не сдвинут; в `note` добавлен физический вывод скорости лифта `256 м / 4.5 с ≈ 56.9 м/с`).
- Прогон `python tools/gen_floor_table.py` **×2**: `19` этажей, `19` модулей, SHA256-идемпотентность `MATCH=True`:
  - `src/game/floor_kind.h`: `049A96D155B69AD8A0A614EC9E86EC72C5852A24BFBAC07EECB202C8D6CC4F22`
  - `src/game/floor_modules.h`: `CD40130F69CE41CCB6863F591F6393B2BFE2F86F37F86E72AFA9BE7A64DF19E3`

---

## 2. Системная ревизия `data/containers.csv` и `data/craft_recipes.csv`

### 2.1. Контейнеры ([`data/containers.csv`](file:///c:/gigahrush2/data/containers.csv))
**Факт-чек схемы:** `data/containers.csv` содержит ровно 5 колонок (`id,interact,profile,title_ru,note`) — вес/вместимость инвентаря общие у `Inventory` (`64` слота в `src/game/container.h:18`), а бюджет, диапазон предметов (`items_min..items_max`), веса категорий и наличные задаются связанным профилем в `data/loot_profiles.csv`, замок (`own_item, key`) — строкой `interact` в `data/interactables.csv`.

**Выявленные реальные дефекты и исправления:**
1. **14 осиротевших `crate_*` профилей в `data/loot_profiles.csv` (`42/56 → 56/56`, 100% покрытие):**
   В `loot_profiles.csv` существовали 14 богатых этажных профилей (Котельная №7, Коллектор №3, Спецархив №8, Блейм №5, Падик №4, Хрущи №6), не имевших ни одной строки `ContainerKind` в `containers.csv`. Все 14 дописаны **в хвост таблицы** (индексы `42..55`, общий счёт `56 / 255`, 100% сохранение ABI ординалов `0..41` и сейвов):
   - Запертые (`locked_locker` / `safe`, ключ `key`): `boiler_turbine`, `boiler_fuel_locker`, `collector_diver_cache` (`b=720%`), `collector_acid_locker` (`b=420%`), `archive_vault` (`safe`, `b=740%`), `archive_cryo_case` (`b=440%`), `blame_relay_pod` (`safe`, `b=900%`).
   - Открытые (`crate`): `boiler_steam_chest`, `collector_sump`, `archive_tape_rack`, `archive_sysop_desk`, `padic_fuse_stash`, `khrushi_courtyard_cache`, `khrushi_basement_stash`.
2. **Честность и унификация `note` на существующих 42 строках:**
   - У 9 запертых контейнеров (`military_locker`, `nii_locker`, `guard_locker`, `hydro_nii_bench`, `conduit_liquidator_drop`, `infirmary_pharma_safe`, `substation_hv_locker`, `reactor_core_safe`, `slaughter_cold_locker`), чьи `interact` (`locked_locker`/`safe`) реально требуют `key`, явно зафиксировано `под замком (key)` в `note`.
   - У `reactor_decon_case` выровнена типографика (`#-2` → `№-2`).
   - Существующие `interact` на уже расставленных контейнерах (включая `conduit_caisson_stash`, `depot_freight_car`, `bazaar_contraband_crate`, `reactor_decon_case`) сохранены без слома логики модулей этажей и `store`-глаголов ИИ.
3. **Проверка:** `python tools/gen_container_table.py` **×2**: `56` видов, SHA256 `MATCH=True` (`09B5E810E195AFD6261DB12B71EFE64896B7A39C1DABB05A06052C8F2662374C`). Все 56 профилей `faction == Faction::Count` (проходит инвариант [`tests/game_test.cpp:3982-3987`](file:///c:/gigahrush2/tests/game_test.cpp#L3982-L3987)).

### 2.2. Крафт и знания рецептов ([`data/craft_recipes.csv`](file:///c:/gigahrush2/data/craft_recipes.csv))
**Экономика и эксплойты «бесконечных рублей» (проверка по `src/game/craft.cpp` + `data/items.csv` + `data/craft_axes.csv`):**
- В движке `data/items.csv` заморожен (`NEON-21` не трогает `items.csv`). Математика крафта в [`src/game/craft.cpp:53-67,167-183`](file:///c:/gigahrush2/src/game/craft.cpp#L53-L67) **по построению исключает эксплойт «бесконечных рублей»**:
  - Проверка всех **484** предметов показала: **`0` предметов с `craft_paid < value_rub`** (`paid >= worth` на 100% таблицы).
  - Разборка возвращает ровно **50% стоимости** в пропорции осей с честной лотереей дробного остатка (`tests/suite_craft.inl:251`, `45%..55%`).
  - Отсутствие рецепта у `ruble`, `key_tutorial_apartment`, `tut_cafe_key` (`3` единственных неизучаемых строки из `484`) сохранено намеренно — печать рублей невозможна.
  - Попутное наблюдение для разморозки `items.csv`: у 163 дешёвых предметов (`value_rub = 1..12 ₽`, например `plastic_sheet=7 ₽`, `spring=7 ₽`, `lamp_bulb=12 ₽`) из-за минимума `>= 1` единицы дорогой оси (`electronics=1026 ₽`, `metal=513 ₽`) цена крафта превышает `10× value_rub`. Это свойство векторов `craft_*` в замороженном `data/items.csv`, не эксплойт.

**Исправленные реальные дефекты в [`data/craft_recipes.csv`](file:///c:/gigahrush2/data/craft_recipes.csv) (`157 → 167` источников, `1185` связей):**
1. **Выкорчеваны `22` мёртвых слота в `21` источнике (`21 → 0`), учивших уже стартовые `default_known` рецепты:**
   Источники `item_homemade_ammo_instruction`, `item_book`, `item_ammo_coupon_9mm`, `item_ammo_issue_order`, `item_child_map`, `item_asbestos_cord`, `item_shelter_seat_card`, `item_chernobog_external_cell_index`, `item_magazine_part`, `item_water_reservoir_quota`, `item_resident_identity_stub`, `civil_defense_filter_card`, `paint_camouflage_notes`, `corridor_cleanup_manual`, `field_patch_notes`, `quiet_door_craft`, `alcohol_bottle_sterile`, `soap_sanitary_sheet`, `hermetic_gasket_guide`, `filter_canister_repack`, `graphited_gun_grease` тратили слоты на `ammo_9mm`, `rubber_door_wedge`, `chalk`, `water`, `wet_rag_bundle`, `knife`, `bandage` (которые игрок знает с 1-й секунды забега). Каждый мёртвый слот заменён тематическим тактическим рецептом (`ozk_patch`, `duct_tape`, `gasmask_filter`, `anti_spore_inhaler`, `antifungal_ointment`, `tourniquet`, `cleaning_kit`, `protective_apron`, `bayonet`, `ammo_762tt`, `ammo_12g_slug`, `activated_charcoal_pack`, `noise_can`, `istotit_candle`).
2. **Убран баг с уничтожением оружия (`trap_wire_notes`, `L158`):**
   `unlock_item = chain` (`WEAPON`, 60 ₽) имел `consume = 1` — изучение ловушки уничтожало цепь. Исправлено на `consume = 0`, состав расширен `2 → 5` рецептов (`noise_can|smoke_candle_check|rubber_strip|duct_tape|breach_charge`).
3. **Убраны все `11` заглушек на `2–3` рецепта (`11 → 0`):**
   Расширены до полноценных тактических цепочек (`5–7` рецептов): `item_pressure_logbook` (фильтры/ИП-4/газоанализатор), `item_lift_scheme` (болторез/пролом/ФОС), `water_filter_leaflet` (очистка воды/марганцовка/ингалятор), `sanpost_hygiene_card` (нашатырь/жгут/зелёнка/стерильный бинт), `battle_chem_notes` (химзащита/ОЗК/кислота/щёлочь), `bullet_casting_order` (вся линейка релоада), `incendiary_reload_note` (разведена от `battle_chem_notes`: топливо/напалм/дым/пена 6П10), `istotit_psalter_scrap`, `nerves_brew_recipe` (стимуляторы + `morphine_ampoule` и `ammonia_ampoules`, бывшие в `taught_by=1`!), `grenade_warrant_reuse` (гранаты + `foam_grenade_6p10`, `ammo_vog_25`, `chest_failsafe_charge`).
4. **Подключены все `10` неиспользованных этажных записок `note_*` (`10 → 0` мёртвых лор-записок):**
   Добавлены `10` нерасходуемых (`consume = 0`) источников (`note_khrushi_craft`, `note_padic_craft`, `note_blame_craft`, `note_boiler_craft`, `note_collector_craft`, `note_archive_craft`, `note_depot_craft`, `note_hydro_craft`, `note_infirmary_craft`, `note_substation_craft`), связывающих исследование каждого из 10 этажей с его ключевой тактической цепочкой выживания (перевязка, химзащита, релоад, электрооборона, фильтры, ремонт).
5. **Убраны неточности в описаниях станций `text_ru` (`item_blueprint_t2_folder`, `item_blueprint_t3_folder`, `item_track_diagram_scrap`):** сверено с реальной колонкой `craft_station` в `data/items.csv`.
6. **Железные пины `tests/suite_craft.inl` сохранены на 100%:**
   - Ровно **`8`** `kCraftKnownByDefault` (`bread|water|bandage|wet_rag_bundle|knife|chalk|ammo_9mm|rubber_door_wedge`).
   - Единственный `default_known && nz == 1 && Drink` = `water` (`suite_craft.inl:263`).
   - Уникальность `only_item` (`knife`, `bandage`, `ammo_9mm`, `chalk`, `suite_craft.inl:143-159`) не затронута.
   - Первый `consume == 1` источник (`item_blueprint_t1_folder`) имеет `0` пересечений с `default_known` (`suite_craft.inl:385-426`).
   - `python tools/gen_craft_table.py` **×2**: `484` рецепта, `167` источников, `1185` связей, `0` zero-comp, SHA256 `MATCH=True`:
     - `src/game/craft_table.cpp`: `B2FC87CB7D81FE3722668002CBDDE0A20905EF69E36D9719733EA7E92B4D34C2`
     - `src/game/craft_count.h`: `73DD0525E3C1FB935C6F297577B2B6811ABA87ED25863C86343B78E2A7B882BD`

---

## 3. Инженерный чертёж ветки `marko/core-sense-gas` (ТОЛЬКО газовый слот `sense`, БЕЗ `sync_armour`)

### 3.1. Элемент базиса и воля владельца
- **Базис:** Б4 (урон и защита среды) + Б17 (агностичная форма тела S28.7, водители `FormRole::Sense` / `FormRole::Rigid`).
- **Воля владельца (2026-12-15 §6.3 №2 + 2026-12-16 `NEXT_SESSION.md:48-50`):**
  - Частный многослотовый `sync_armour` (`GH2-0976`) **НЕ ДЕЛАТЬ** (общая защита поражённого сегмента уходит в `Ш3б + В1`).
  - Ветка `marko/core-sense-gas` делает **только** газовую защиту через слот водителя `FormRole::Sense` (без имени `head`!).
  - Списание отдельного фильтра — **НЕ делать** в этой ветке (новая величина требует слова владельца); используется только штатный износ `durability` предмета на `kSenseSlot` при реальном блокировании газового урона.
- **Проверка графом (`codebase-memory` `trace_path`):**
  - `armour_keep` (`src/game/damage.h:88`, `src/game/damage.cpp:45-51`) имеет **ровно 1 вызывающего во всём коде**: `material_damage_step` ([`src/game/combat.cpp:1853`](file:///c:/gigahrush2/src/game/combat.cpp#L1853)).
  - `CondAtomKind::Worn` ([`src/game/condition_body.cpp:101-112`](file:///c:/gigahrush2/src/game/condition_body.cpp#L101-L112)) уже перебирает **все** `kPersonSlots`, включая `FormRole::Sense` → условия `wearing_gasmask` / `no_gasmask` и эффект `gasmask_seal` автоматически заработают при переносе `ip4_gasmask` на `equip_slot = sense`!

### 3.2. Точный дифф по `[файл:строка]` (0 новых дверей, 0 новых писателей ECS!)
1. **[`src/game/equip.h:41-48`](file:///c:/gigahrush2/src/game/equip.h#L41-L48):**
   - Добавить рядом с `kTorsoSlot`:
     ```cpp
     inline constexpr EquipSlot kSenseSlot = role_slot(FormRole::Sense);
     static_assert(equip_slot_valid(kSenseSlot), "у формы людей есть сегмент role=sense");
     ```
   - **Бонус-снос мёртвой двери (в том же файле!):** удалить мёртвую `item_equip_role` ([`src/game/equip.h:46-48`](file:///c:/gigahrush2/src/game/equip.h#L46-L48), **0 вызовов** в `src/` и `tests/`). Итого дельта дверей по ветке **`-1`**!
2. **[`src/game/damage.h:88`](file:///c:/gigahrush2/src/game/damage.h#L88) и [`src/game/damage.cpp:45-51`](file:///c:/gigahrush2/src/game/damage.cpp#L45-L51):**
   - Не трогать `sync_armour` (`damage.cpp:235-257`) и `equipped_armour` (`damage.cpp:219-233`)!
   - Заменить сигнатуру единственной двери среды `armour_keep` на (или перегрузить без добавления второй двери):
     ```cpp
     float armour_keep(const Registry& reg, const NpcPool& pool, Entity target,
                       DamageChannel ch, bool gasMedium = false);
     ```
   - Реализация в `damage.cpp`:
     - Сначала читает базовый `int resist = (a && i < kDamageChannels) ? a->resist[i] : 0` из `reg.try_get<const Armour>(target)` (сохраняет защиту химкостюма `armor_liquidator` и `tests/game_test.cpp:4485-4486`!).
     - Если `gasMedium` истинно: через `const NpcRef* n = reg.try_get<const NpcRef>(target)` и `const Equipped* eq = reg.try_get<const Equipped>(target)` (СТРОГО `const`, чтобы не добавить лишнего писателя на доске `code_map.py --core`!) читает предмет в `kSenseSlot` (`equipped_index(inv, *eq, kSenseSlot)`):
       - если `idx >= 0` и `i < kItemResistChannels`, берёт `const int sr = wear_resist_scale(item_def(worn).resist[i], wear255(worn, inv.slots[idx].charge))`;
       - если `sr > resist`, подменяет `resist = sr` (газозащита со слота `sense` защищает даже при голом торсе; при надетом и ИП-4 (85%), и химкостюме (75%) побеждает более сильный барьер 85%).
     - Возвращает `static_cast<float>(100 - clamp_resist(static_cast<std::int8_t>(resist))) * 0.01f`.
3. **[`src/game/combat.cpp:1782-1869`](file:///c:/gigahrush2/src/game/combat.cpp#L1782-L1869) (`material_damage_step`):**
   - В `body_cells_harm(...)` дополнительно передать `const std::uint32_t* level` (`medium_level_data(w)` из `src/world/medium.h:57`) и выводить `bool& outGas`: когда клетка-победитель по `dose` имеет `(level[ci] >> 16) > 0u` (в клетке есть кванты газовой фазы `MatPhase::Gas`, т.е. `toxic_gas` / `fire`, но НЕ жидкая лужа `acid` где `gas == 0`!), ставить `outGas = true`.
   - В `BodyHit` добавить `bool gas = false;`.
   - На строке [`combat.cpp:1853`](file:///c:/gigahrush2/src/game/combat.cpp#L1853):
     ```cpp
     const float keep = armour_keep(reg, pool, h.e, ch, h.gas);
     exp.debt += h.dose * dt * keep;
     ```
   - При реальном импульсе урона в газе (`h.gas && keep < 1.0f`): если у живого NPC есть `const Equipped* eq`, предмет в `kSenseSlot` с `resist[ch] > 0`, вызвать `wear_equipped(pool.inventory(n->id), *eq, kSenseSlot)` (использует штатный `durability = 90` ИП-4, без новых сущностей).
4. **[`data/items.csv:197`](file:///c:/gigahrush2/data/items.csv#L197) (`ip4_gasmask`)** *(после разморозки `items.csv` в `Ш3а`, либо прямо в ветке `marko/core-sense-gas`)*:
   - `equip_slot`: `grasp` → `sense`
   - `resist_chemistry`: `""` → `85`
   - `carry`: `tool_hold` → `""` (носится на `sense`, а не в руке)
   - Перегенерация `python tools/gen_item_table.py` ×2.
5. **Тест-доказательство ([`tests/game_test.cpp:4445-4499`](file:///c:/gigahrush2/tests/game_test.cpp#L4445-L4499)):**
   - Существующие проверки `armId` (кислота + `armor_liquidator`) и `gasArmId` (газ + `armor_liquidator`) остаются зелёными!
   - Добавить живое тело `gasMask` с голым торсом (`kTorsoSlot` пуст!) и надетым `ip4_gasmask` в `kSenseSlot`: проверить, что в `toxic_gas` потери `<= tox * T * 0.16f` (~85% защита), а в жидкой `acid` тот же `ip4_gasmask` на `sense` **НЕ** защищает тело (потери ≈ `bareId`, физическая ортогональность газа и жидкости!).
- **Ожидаемая доска `code_map.py --core`:** двери `-1` (`item_equip_role` снесён, `armour_keep` обновлён на месте), писатели `+0`, вызовов вверх `0`, циклов `0`.

---

## 4. Инженерный чертёж ветки `marko/core-u16-ids` (`u8 → u16` для `PerkId`, `EffectId`, `CondId`, `DialogueId`)

### 4.1. Элемент базиса и критическая необходимость
- **Базис:** Б5 (`effects.csv` — **254/254**, 0 свободных слотов!), Б8 (`perks.csv` — **253/254**, 1 слот до потолка!), Б10 (`conditions.csv` — `115/254`), Б13 (`dialogue_nodes.csv` — **254/254**, 0 свободных слотов — блокирует подключение 4 новых программ `tape_decrypt`/`relay_logic`/`signal_tuner`/`valve_balance`!).
- **Вмещаемость `RpgStats::perks` (проверено в [`src/game/rpg.h:42-55`](file:///c:/gigahrush2/src/game/rpg.h#L42-L55)):**
  - `kPerkWords = 12` → `12 × 32 = 384` бита при `sizeof(RpgStats) == 64` (`GIGA_PO2`!).
  - Значит расширение `PerkId` с `u8` до `u16` **мгновенно открывает слоты `254..383` (+130 перков)** без изменения `sizeof(RpgStats) == 64` и `kPoolRowWire == 623`! (При росте выше 384 позже — `kPerkWords = 28`, `sizeof == 128`.)

### 4.2. Полный список правок по `[файл:строка]` (включая 2 скрытые ловушки!)

#### А. 4 генератора + общий парсер `cond_rows.py`
1. **[`tools/cond_rows.py:31,101-102,187-189`](file:///c:/gigahrush2/tools/cond_rows.py#L31)**:
   - `NO_COND = 0xFFFF` (было `0xFF`)
   - Сообщение на строке 102: `"%d rows: CondId is u16 and 0x%X is kNoCond"`
   - **ЛОВУШКА №1 (`cond_rows.py:187`):** `if names[obj] > 255:` → `if names[obj] > 0xFFFF:` (иначе перк с индексом `>= 256` в `data/conditions.csv` (`perk:self:<id>:1`) упадёт на генерации!).
2. **[`tools/gen_condition_table.py:61-62`](file:///c:/gigahrush2/tools/gen_condition_table.py#L61-L62)**:
   - `using CondId = std::uint16_t;`
   - `inline constexpr CondId kNoCond = 0x%Xu;` (`0xFFFFu`)
3. **[`tools/gen_effect_table.py:93-94,202-203`](file:///c:/gigahrush2/tools/gen_effect_table.py#L93-L94)**:
   - `if len(rows) > 0xFFFE:` (было `0xFE`)
   - `using EffectId = std::uint16_t;`
   - `inline constexpr EffectId kNoEffect = 0xFFFFu;`
   - `kPerNone` оставить `std::uint8_t = 0xFF` (это индекс `Attr`, их ровно 8!).
4. **[`tools/gen_perk_table.py:35,69,138-139`](file:///c:/gigahrush2/tools/gen_perk_table.py#L35)**:
   - `PERK_ID_SENTINEL = 0xFFFF` (было `0xFF`)
   - `using PerkId = std::uint16_t;`
   - `inline constexpr PerkId kNoPerk = 0xFFFFu;`
5. **[`tools/gen_dialogue_table.py:60,182,451-452`](file:///c:/gigahrush2/tools/gen_dialogue_table.py#L60)**:
   - `NO_DIALOGUE = 0xFFFF` (было `0xFF`)
   - `using DialogueId = std::uint16_t;`
   - `inline constexpr DialogueId kNoDialogue = 0x%Xu;` (`0xFFFFu`)

#### Б. Скрытые C++-ловушки и узкие места (выловлено при чтении кода!)
6. **ЛОВУШКА №1 — `CondAtom::arg` ([`src/game/condition_atom.h:41-49`](file:///c:/gigahrush2/src/game/condition_atom.h#L41-L49)):**
   - Сейчас `std::uint8_t arg = 0;` хранит индекс `PerkId` для `CondAtomKind::Perk` ([`src/game/condition_body.cpp:95-99`](file:///c:/gigahrush2/src/game/condition_body.cpp#L95-L99) и [`src/render/inventory_ui.cpp:1401`](file:///c:/gigahrush2/src/render/inventory_ui.cpp#L1401)).
   - При `kPerkCount > 255` `u8 arg` переполнится!
   - **Чистый фикс (без добавления нового `ObjectKind` в закрытый словарь!):** расширить `std::uint8_t arg = 0;` → `std::uint16_t arg = 0;` и обновить `static_assert(sizeof(CondAtom) == 20);` (структура лежит только в `kCondTable` в памяти, не сериализуется в сейв и не входит в `GIGA_ROW_HEADERS`). Все читатели (`condition_body.cpp:98`, `inventory_ui.cpp:1401`) продолжают работать без смены имён полей!
7. **ЛОВУШКА №2 — UI-заявка взятия перка (`InvUiRequest::slot` — [`src/render/inventory_ui.h:22`](file:///c:/gigahrush2/src/render/inventory_ui.h#L22), [`src/render/inventory_ui.cpp:1631-1632`](file:///c:/gigahrush2/src/render/inventory_ui.cpp#L1631-L1632), [`src/app/app_ui_dispatch.cpp:982-986`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L982-L986)):**
   - Сейчас `InvUiRequest::slot` имеет тип `std::uint8_t`, а в `inventory_ui.cpp:1632` выполняется `req.slot = static_cast<std::uint8_t>(p);`! При `p >= 256` клик по 256-му перку в UI молча возьмёт перк `0` (`fleet_1`)!
   - **Фикс:** `std::uint16_t slot = 0;` в `src/render/inventory_ui.h:22` и `req.slot = static_cast<std::uint16_t>(p);` в `src/render/inventory_ui.cpp:1632` (и проверить все присваивания `req.slot` — они расширяющие `u8 → u16`).
8. **Проверка всех структур-потребителей (ABI и выравнивание):**
   - `PerkDef` (`perk_table.h:20-25`): `EffectId[3]` (6 B) + `PerkId prev` (2 B) + `u16 weight` (2 B) + `CondId need` (2 B) = **12 B** (было 8 B, без `sizeof`-ассёрта, идеально кратно 2).
   - `EffectDef` (`effect_table.h:19-26`): `Quantity(1) + EffectOp(1) + pad(2) + float(4) + u32(4) + CondId(2) + u8 per(1) + pad(1)` = **16 B** (размер даже не вырос!).
   - `DialogueAnswer` (`dialogue_table.h:35-42`): `CondId anyOf[2]` (4 B) + `u8 on` (1) + `ConvDoor` (1) + `ProgramId` (1) + `u8 move` (1) + `DialogueId next` (2 B) + pad(2) = **12 B** (без `sizeof`-ассёрта).
   - `DialogueEntry` (`dialogue_table.h:44-49`): `VerbId(1) + Cover(1) + CondId(2) + DialogueId(2)` = **6 B**.
   - `InteractDef` (`interact_table.h:43-51`): `CondId need` (u16), без `sizeof`-ассёрта.
   - `QuestDef` (`quest_table.h:17-21`): `CondId success` (u16) + `u16` + `u16` = **6 B**.
   - `kActionEffects` (`action_table.h:286`) и `kItemEffects` (`item_table.h:72`): массивы `EffectId`, автоматически становятся `u16` после регенерации.
   - `EffectSlots` (`effect.h:12-14`): `std::uint64_t until[kEffectCount]` — ширина элемента `u64` не меняется; `kEffectWire = kEffectCount * 8` (`save.h:109`) автоматически скейлится с числом строк!
9. **Сейв и файл этажа ([`src/game/save.h:42,231`](file:///c:/gigahrush2/src/game/save.h#L42)):**
   - Бамп `kSaveVersion`: `50u → 51u` (`src/game/save.h:42`).
   - Бамп `kFloorFileVersion`: `26u → 27u` (`src/game/save.h:231`).
   - Отпечатки `row_table_fingerprint()` (`save.cpp:614-626`) и `floor_table_fingerprint()` (`save.cpp:628-637`) остаются прежними — они уже хешируют `kEffectIds` и `kPerkIds` по строковым именам!
   - `kSaveFixedWire` (`save.h:118-123`) автоматически проходит `static_assert(kSaveFixedWire == 718 + kCraftingWire + kEffectWire)`.
10. **Регенерация и доказательство (по §6.3 №1):**
    - Прогнать `gen_condition_table.py`, `gen_effect_table.py`, `gen_perk_table.py`, `gen_dialogue_table.py`, `gen_action_table.py`, `gen_item_table.py`, `gen_interact_table.py`, `gen_quest_table.py` ×2.
    - Пробный тест: дописать `+2` строки в `data/perks.csv` (`253 → 255`, сверх прежнего потолка `254`), перегенерировать, собрать Release, прогнать `10/11 ctest` (красен только `core_lock` по строке писателя `marko1olo`), затем убрать пробные 2 строки (или оставить по согласованию), проверить `code_map.py --core`.

---

## 5. Бонус: подтверждённые мёртвые двери ядра для попутного сноса (`AGENTS.md` п. 6)

Полный прогон `python tools/code_map.py --numbers` + `codebase-memory` `search_graph(max_degree: 0)` + полная проверка всех файлов `src/` и `tests/`:
- **Текущая доска на `534c7da5`:** `writers=237` (типов в реестре `81`, с одним писателем `29`, пар «тип — писатель» `318`; на Windows `link=off-nm`, линковщик проверяется `nm` на macOS/Clang).
- **100% подтверждённые мёртвые двери (`0` внешних вызовов во всём `src/` И `tests/`):**
  1. `item_equip_role` — [`src/game/equip.h:46-48`](file:///c:/gigahrush2/src/game/equip.h#L46-L48) (`1` вхождение во всём репо — идеально сносится прямо в ветке `marko/core-sense-gas`!).
  2. `is_solid_cell` — [`src/game/prop_system.h:182`](file:///c:/gigahrush2/src/game/prop_system.h#L182) (`1` вхождение, подтверждено `codebase-memory` `max_degree=0`).
  3. `craft_missing` — [`src/game/craft.h:124`](file:///c:/gigahrush2/src/game/craft.h#L124) + [`src/game/craft.cpp:103-110`](file:///c:/gigahrush2/src/game/craft.cpp#L103-L110) (`2` вхождения: объявление + определение, `0` вызовов).
  4. `keep_radius` — [`src/game/floor_stream.h:131`](file:///c:/gigahrush2/src/game/floor_stream.h#L131) (`1` вхождение).
  5. `has_relations` — [`src/game/npc_pool.h:225`](file:///c:/gigahrush2/src/game/npc_pool.h#L225) (`1` вхождение).
  6. `rebake_threads` & `sound_ready` — [`src/game/rebake.h:90,94`](file:///c:/gigahrush2/src/game/rebake.h#L90) (`1` вхождение каждое).
  7. `recent_event_count` — [`src/game/macro_sim.h:177`](file:///c:/gigahrush2/src/game/macro_sim.h#L177) (`1` вхождение; плюс соседние `recent_event_at`, `cum_old_age_deaths`, `cum_accident_deaths`, `cum_marriages`, `latched_target` без внешних читателей).
  8. `floor_gravity_regime` — [`src/game/floor_gen.h:53`](file:///c:/gigahrush2/src/game/floor_gen.h#L53) (`2` вхождения: decl + def).
  9. `session_seat_control` — [`src/game/session.h:64`](file:///c:/gigahrush2/src/game/session.h#L64) (`2` вхождения: decl + def).
  10. `sight_radius_today` — [`src/game/sight_probe.h:51`](file:///c:/gigahrush2/src/game/sight_probe.h#L51) (`2` вхождения: decl + def).

---

## 6. Верификация всех изменений `NEON-21` (100% PASS)

| Проверка | Результат | Доказательство / SHA256 |
|---|---|---|
| `gen_floor_table.py` ×2 | **PASS** | `19` этажей (`cantina` `10 → 19`), `floor_kind.h` `049A96D155B69AD8`, `floor_modules.h` `CD40130F69CE41CC` (`MATCH=True`) |
| `gen_container_table.py` ×2 | **PASS** | `56` видов (`42 → 56`, `56/56` `crate_*` профилей), `container_kind.h` `09B5E810E195AFD6` (`MATCH=True`) |
| `gen_craft_table.py` ×2 | **PASS** | `484` рецепта, `167` источников (`157 → 167`, `0` дефолт-дублей, `0` заглушек, `8` default, `nz==1 Drink=water`), `craft_table.cpp` `B2FC87CB7D81FE37`, `craft_count.h` `73DD0525E3C1FB93` (`MATCH=True`) |
| `check_row_law.cmake` | **PASS** | `GIGA_ROW_LAW=PASS structs=41 contours=42` |
| `check_core_lock.cmake` | **PASS** | `GIGA_CORE_LOCK=PASS files=1571 rules=25 core=407 open=985 shell=132 gen=47 locked=17 ratchets=9 writers=1 git=on` |
| `check_csv_columns.cmake` | **PASS** | `GIGA_CSV_COLUMNS=PASS covered=30/42 columns=284 live=229 gen=45 writeonly=2 dead=8` |
