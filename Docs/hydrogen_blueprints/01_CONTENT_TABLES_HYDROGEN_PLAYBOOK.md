> **ЗАКОН ЯДРА — ПРОЧТИ ДО ЭТОГО ФАЙЛА** (вставка по слову владельца Jirnyak, 2026-12-14). Полный текст
> с примерами и строгими обоснованиями — `Docs/00_CORE_LAW_READ_FIRST.md`; выше него — только `AGENTS.md`.
> Коротко: ядро — язык, минимальный базис ортогональных агностичных систем; механики — теоремы на этом
> языке. Весь код игры, контент и системы говорят с миром только словами ядра. Повтор кода в модулях —
> благо; две системы ядра, делающие похожее, — брак, слить. Обход языка — запись материи мимо `put_*`,
> вопросы к реестру из модуля, своя система рядом с ядром, заплатка под вид — запрещён: ядро должно знать
> о себе всё. Держит компилятор: остановила сборка — не обходи, спроси владельца, какого слова не хватает.
> Правила этого файла, которые расходятся с `AGENTS.md`, недействительны.

# 01. ПЛЕЙБУК ГИДРОГЕНА: КОНТЕНТ-ТАБЛИЦЫ `data/*.csv` (GigaHrush 2)

> **Аудитория:** слабый/младший агент-исполнитель («Гидроген»), работающий в открытом контуре данных `data/*.csv`.
> **База верификации:** исходно `main` (`f52c470e` / `d48d4d14`); **актуализация `2026-12-16` (`d0d4758d`):** `data/poses.csv` стал `core`, а `data/items.csv` и нехвостовой `data/props.csv` временно заморожены на волну Жирняка `П3 → П4а` (`markoaudit/plans/marko-wave-2026-12-15.md`). Очередь задач гидрогена — в `H_WAVE_DATA_AND_AUDIO_SWEEP.md` (`H-4/H-5/H-2` закрыты, `H-1/H-3` ждут снятия заморозки `items.csv`).
> **Золотое правило:** «Контент вперёд использования — можно (владелец 2026-12-10), но ТОЛЬКО на языке ядра: существующими столбцами, ссылками по ASCII `id`, с зелёными гейтами `core_lock`, `tables_fresh`, `csv_columns`, `source_rules`, `row_law` и 0 выдуманных имён».

---

## 1. КАРТА ВСЕХ 37 ТАБЛИЦ `data/*.csv` (ОТКРЫТО vs ЗАПЕРТО `core_lock`)

По `tools/core_boundary.txt` каталог `data/` имеет класс **`open`**, но **4 таблицы** перебиты правилом `core`, а у **11 таблиц** шапка (`#header`) заперта SHA-256 в `tools/core_lock.txt` (менять названия/порядок колонок категорически запрещено — только добавлять/править строки данных!). Кроме того, `data/props.csv` имеет отдельный жёсткий гейт шапки в `tools/check_source_rules.cmake:530` и `tools/gen_prop_table.py:46`.

| № | Файл `data/*.csv` | Строк | Класс (`core_boundary`) | Шапка в `core_lock.txt` | Статус для Гидрогена | Генератор `tools/gen_*.py` | Точная шапка колонок (1:1 с диска) |
|---|---|---:|---|---|---|---|---|
| 1 | `actions.csv` | 18 | **`core`** | — | **ЗАПЕРТО (табу)** | `gen_action_table.py` | `id,name,slot,verb,dur_ms,break_mask,cost,pose,delivery,channel,effects,note` |
| 2 | `anomalies.csv` | 7 | `open` | — | **ЖДАТЬ ФОРМУ СБ1** | `gen_anomaly_table.py` | `id,mode,weight,duration_pct,spawn_pct,seal_shift_s,name_ru,effect_ru,note` |
| 3 | `conditions.csv` | 69 | `open` | **`#header` LOCK** | **ОТКРЫТО** (кап `254`) | `gen_condition_table.py` | `id,atoms,note` |
| 4 | `containers.csv` | 19 | `open` | **`#header` LOCK** | **ОТКРЫТО** | `gen_container_table.py` | `id,interact,profile,title_ru,note` |
| 5 | `craft_axes.csv` | 8 | **`core`** | **`#header` LOCK** | **ЗАПЕРТО (табу, строго 8)** | `gen_craft_table.py` | `id,name_ru,price_rub,note` |
| 6 | `craft_recipes.csv` | 107 | `open` | **`#header` LOCK** | **ОТКРЫТО** (`kind=item`) | `gen_craft_table.py` | `source_id,kind,unlock_item,consume,recipe_items,text_ru` |
| 7 | `dialogue_answers.csv` | 159 | `open` | **`#header` LOCK** | **ОТКРЫТО** | `gen_dialogue_table.py` | `node,ru,cond,on,door,move,next,note` |
| 8 | `dialogue_entries.csv` | 1 | `open` | **`#header` LOCK** | **ЖДАТЬ ФОРМУ К3** (1 пара `social,npc`) | `gen_dialogue_table.py` | `verb,cover,cond,node,note` |
| 9 | `dialogue_nodes.csv` | 687 *(137 узлов)* | `open` | — | **ОТКРЫТО** (кап `254` узла) | `gen_dialogue_table.py` | `id,voice,show,menu,ru,note` |
| 10 | `effects.csv` | 221 | `open` | — | **ОТКРЫТО** (кап `254`, свободно **33**) | `gen_effect_table.py` | `id,name,quantity,op,value,dur_ms,when,per,note` |
| 11 | `faction_gamut.csv` | 30 | `open` | — | **ЖДАТЬ ФОРМУ Ф1** | `gen_look_table.py` | `faction,slot,hue_lo,hue_hi,s_lo,s_hi,v_lo,v_hi,note` |
| 12 | `floors.csv` | 9 | `open` | — | **ТОЛЬКО С МОДУЛЕМ** (`03_*`) | `gen_floor_table.py` | `number,module,start,ride_ms,door,shaft,note` |
| 13 | `interactables.csv` | 24 | `open` | — | **ОТКРЫТО** (станции/нужды) | `gen_interact_table.py` | `id,kind,prompt,verbs,disassemble,pose_node,requires,need_item,note` |
| 14 | `items.csv` | 471 | `open` | — | **ОТКРЫТО** (числами колонок) | `gen_item_table.py` | `id,name_ru,name_en,category,value_rub,stack_max,stack_declared,spawn_w_milli,spawn_count_max,equip_slot,durability,resist_kinetic,resist_buckshot,resist_energy,resist_fire,resist_psi,resist_chemistry,science_value,contraband_score,deceptive_score,action,use_a,effects,ammo_id,craft_mechanics,craft_electronics,craft_consumables,craft_bio,craft_chemical,craft_metal,craft_psimatter,craft_metamatter,craft_station,tag_count,tags_hot,tags_all,desc_ru,mass_g,light,use_ms,par_pct,flight_light,prop` |
| 15 | `lights.csv` | 15 | `open` | **`#header` LOCK** | **ОТКРЫТО** | `gen_light_table.py` | `id,color_r_e3,color_g_e3,color_b_e3,radius_mm,intensity_e3,cone_deg,flicker,note` |
| 16 | `look_rules.csv` | 26 | `open` | — | **ОСТОРОЖНО** (привязка к `looks.csv`) | `gen_look_table.py` | `kind,silhouette,name,faction,age_min,age_max,with,weight,note` |
| 17 | `loot_profiles.csv` | 91 | `open` | **`#header` LOCK** | **ОТКРЫТО** (кап `255`, свободно **164**) | `gen_loot_profile_table.py` | `id,faction,module,budget_pct,items_min,items_max,w_misc,w_weapon,w_food,w_medicine,w_ammo,w_tool,w_drink,w_key,w_note,w_wear,mags_per_gun,cash_pct,cash_item,bank_pct,note` |
| 18 | `materials.csv` | 89 | `open` | — | **ТОЛЬКО APPEND + `rubble_*` + `detach`** | `gen_material_table.py` | `id,name,hardness,albedo_r,albedo_g,albedo_b,texture_id,family,cv,pitch,chroma_sigma,chroma_r,chroma_g,chroma_b,bump_scale,roughness,note,density_kg_m3,emissive_e3,light_radius_mm,light_intensity_e3,phase,flow,diffusion,light_transparent,dmg_channel,dmg_hps,blast_g_per_kg,sound_mps,loss_e3,step,impact,blast_sound,absorb_e3` |
| 19 | `mobs.csv` | 68 | `open` | — | **ОТКРЫТО** (числами существующих колонок; `loot` по `id`) | `gen_mob_table.py` | `id,name_ru,hp,dmg,speed_mps,attack_cd_s,melee_reach_m,is_ranged,proj_speed_mps,proj_type,tier_derived,spawn_weight,min_samosbor,pack_mode,pack_min,pack_max,pack_spread,floors_z,shot_range_m,min_range_m,windup_s,mass_g,xp,actions,loot` |
| 20 | `networks.csv` | 4 | `open` | — | **ЖДАТЬ ФОРМУ Р10** | `gen_network_table.py` | `id,content_mat,route_mat,breach_mode,nominal_level,leak_atoms_per_s,uses_phases,max_hops,name_ru,note` |
| 21 | `palette_sets.csv` | 17 | `open` | — | **ОСТОРОЖНО** (привязка к `body_look.glsl`) | `gen_look_table.py` | `set,index,r,g,b,note` |
| 22 | `particles.csv` | 6 | **`core`** | — | **ЗАПЕРТО (табу)** | `gen_particle_table.py` | `id,color_mode,color_r,color_g,color_b,emissive,gravity_mul,drag,bounce,size_m,life_s,speed_mps,comment` |
| 23 | `perks.csv` | 253 | `open` | — | **ТОЛЬКО ЗАМЕНА ДУБЛЕЙ** (кап `255`, свободно **2**!) | `gen_perk_table.py` | `id,name,prev,effects,weight,requires,note` |
| 24 | `program_dice.csv` | 2 | `open` | — | **ОТКРЫТО** (только кости) | `gen_program_table.py` | `id,dice,faces,target,hold,guard,stake_div,note` |
| 25 | `programs.csv` | 2 | `open` | — | **ЖДАТЬ ФОРМУ С2** (кроме костей) | `gen_program_table.py` | `id,module,seats,note` |
| 26 | `prop_forms.csv` | 7 | `open` | — | **НЕ ТРОГАТЬ** (связано с `kPartsPerBody`) | `gen_prop_form_table.py` | `form,seg,role,socket,parent,prim,ox,oy,oz,jx,jy,jz,sx,sy,sz,mass_frac,rope,note` |
| 27 | `props.csv` | 51 | `open` | *(гейт `source_rules`)* | **СМ. ПЛЕЙБУК 02** | `gen_prop_table.py` | `id,name,shape,fall_mode,mat,mass_g,size_x_m,size_y_m,size_z_m,fill_mat,fill_kg` |
| 28 | `quests.csv` | 1 | `open` | **`#header` LOCK** | **НЕ ДОБАВЛЯТЬ 2-ю СТРОКУ!** (`source=need` 1 шт.) | `gen_quest_table.py` | `id,source,success,xp,bonus,note` |
| 29 | `silhouettes.csv` | 2 | `open` | — | **НЕ ТРОГАТЬ** (требует ассеты тела) | `gen_look_table.py` | `silhouette,form,sex,note` |
| 30 | `sound_cues.csv` | 21 | `open` | — | **ТАБУ (линия звука ЗВ1–ЗВ8)** | `gen_sound_cue_table.py` | `action,item,sound,from,at_ms,note` |
| 31 | `sounds.csv` | 25 | `open` | — | **ТАБУ (линия звука ЗВ1–ЗВ8)** | `gen_sound_table.py` | `id,kind,level_db,life_ms,file,f0_hz,partials,glide,noise,noise_decay_ms,len_ms,pitch_var_pct,level_var_db,ref_j,note` |
| 32 | `speech_lines.csv` | 723 | `open` | **`#header` LOCK** | **ТОЛЬКО НЕ-ЭТАЖНЫЕ РЕПЛИКИ** | `gen_speech_table.py` | `situation,faction,text_ru` |
| 33 | `textures.csv` | 37 | `open` | — | **ТОЛЬКО С 3× KTX2 + лицензией** | `gen_material_table.py` | `id,albedo_file,normal_file,roughness_file,tile_scale,srgb,provider,license,source,src_w,src_h,lin_r,lin_g,lin_b,lum_std,role` |
| 34 | `transitions.csv` | 147 | `open` | **`#header` LOCK** | **ОТКРЫТО** (`touch`/`always`) | `gen_material_table.py` | `from,to,when,by,time_s,note` |
| 35 | `verbs.csv` | 21 | **`core`** | — | **ЗАПЕРТО (табу)** | `gen_verb_table.py` | `id,name,patience_e3,need,demand_weight_e3,demand_floor_e3,rel_delta,rep_delta,turf_mult_e3,victim_mult_e3,sound,xp,note` |
| 36 | `weapons_melee.csv` | 26 | `open` | — | **ОТКРЫТО** (при наличии `items.csv` + `action`) | `gen_weapon_table.py` | `item_id,dmg,range_m,cooldown_s,durability,knockback,hit_radius,action` |
| 37 | `weapons_ranged.csv` | 44 | `open` | — | **ОТКРЫТО** (дульные скорости строго в СИ) | `gen_ranged_table.py` | `item_id,dmg,cooldown_s,proj_speed_mps,pellets,spread_rad,magazine,ammo_item,reload_s,proj_type,fuse_s,action,note` |

> **⚠️ ВАЖНО ПРО `data/quests.csv` (проверено в `tools/gen_quest_table.py:31,68-71`):**
> Генератор жёстко проверяет `SOURCES = {"need": "kQuestFromNeed"}` и валит сборку при второй строке с `source=need` («second row with source 'need' — a selector column with its reader comes first»). Поэтому в `data/quests.csv` **НЕЛЬЗЯ дописывать новые строки** до расширения ядра (добавления селектора). Единственно законная правка в `quests.csv` сейчас — баланс `xp`/`bonus` или `success` существующей строки `fetch_need` (не трогать без запроса владельца). Новые квестоподобные сюжетные/обменные ветки делай через `dialogue_nodes.csv` + `dialogue_answers.csv` + `conditions.csv`!

---

## 2. ЖЁСТКИЕ СТЕНЫ, ЛИМИТЫ И ЗАМОРОЗКИ (СМЕРТЕЛЬНЫЕ ГРАБЛИ ДЛЯ ГИДРОГЕНА)

Нарушение любого из этих 9 правил = мгновенный красный `ctest` или откат Жирняком:

1. **Запрет `# ---` и комментариев в CSV:**
   - Никаких строк вида `# --- Секция ---` в `data/*.csv`! `csv.DictReader` читает их как строку данных с кривым `id`, а `check_source_rules.cmake` считает их в `k*Count` и валит гейт.
   - Пустые строки в середине/конце файла также запрещены. Конец файла — строго один `\n` (LF, UTF-8 без BOM). Поля с запятыми брать в двойные кавычки `"..."`, многострочных ячеек не допускать.
2. **Ссылки между таблицами — ТОЛЬКО по ASCII `id` (`snake_case`):**
   - Регулярка почти во всех генераторах: `^[a-z][a-z0-9_]*$`. Никаких числовых индексов, никаких заглавных букв (кроме `Faction` в `loot_profiles.csv` / `ItemCategory` в `items.csv` / `situation` в `speech_lines.csv`), никаких русских имён в ссылочных полях.
3. **Потолок `kPerkCount <= 0xFF` (`255`) — сейчас `253` строки (`tools/gen_perk_table.py:35,68`):**
   - `PerkId` = `uint8_t`, `kNoPerk = 0xFF`. На 256-й строке цикл `for (PerkId p = 0; p < kPerkCount; ++p)` становится бесконечным, поэтому в `perk_table.h` стоит `static_assert(kPerkCount <= kNoPerk)`.
   - **ПРАВИЛО ДЛЯ `perks.csv`:** НЕ дописывать новые строки сверх 255! В таблице уже **57 лишних строк в 20 группах**, делящих одинаковые наборы `EffectId` (включая **11 точных дублей `(effects, prev, requires)`** и **43 новых перка без уникального эффекта** из разбора `marko-wave-2026-12-13.md`). Так как `perk_effects()` складывает эффекты в битовую маску `EffectMask`, второй перк с тем же `EffectId` даёт телу **0 пользы**.
   - **КАК ЧИНИТЬ БЕЗ РОСТА СЧЁТЧИКА:** редактируй столбец `effects` (и при необходимости `requires`/`note`) **на месте (in-place)** у дублирующихся строк, выдавая им:
     - 3 уже существующих, но неиспользованных стоячих эффекта из `data/effects.csv`: `hermetic_fortitude_2`, `cold_mind_3`, `siphon_grip_3`;
     - до **33** новых стоячих эффектов в `data/effects.csv` (сейчас `221`, потолок `0xFE = 254` в `tools/gen_effect_table.py:93`);
     - уникальные парные/тройные комбинации существующих стоячих эффектов (до `EFFECTS_MAX = 3` через `|`), которых ещё нет ни в одном другом перке.
4. **Точные 11 живых величин `Quantity` для стоячих/временных эффектов (`src/game/quantity.h:9-54`):**
   - **11 множителей (не бары, работают в `pct` / `inv`):**
     `speed`, `spread`, `hpmax`, `psimax`, `melee`, `cooldown`, `heavycooldown`, `force`, `carry`, `xp`, `upkeep`.
   - **5 баров (ТОЛЬКО `op=bar`, пустые `dur_ms`, `when`, `per`):**
     `hp`, `food`, `water`, `sleep`, `psi`.
   - **1 блокировка движения:** `op=root` (пустой `quantity`, `value=0`, обязательный `dur_ms > 0`, пустой `when`).
   - **Математические стены `gen_effect_table.py`:**
     - `pct` строго `> -1.0` и `!= 0` (для `per != ""` только `> 0`);
     - `inv` строго `> 0.0` (делитель `1/(1 + v)` — для уменьшения `cooldown`, `heavycooldown`, `upkeep`, `spread`);
     - `when` в `effects.csv` проходит через `Reader("an effect", body=True, tick=True)` (`tools/cond_rows.py:237`) — значит **ЗАПРЕЩЕНЫ** атомы `relation`, `deed` (уровень фракций) и `light` (лучи в тике!). Разрешены только: `bag`, `attr`, `level`, `perk`, `worn`, `faction`, `room`, `offers`, `samosbor`, `medium` для роли `self`!
5. **Заморозка Блокнета (`assets/lore/*.tsv`):**
   - **ПОЛНЫЙ ЗАПРЕТ** на добавление/расширение файлов в `assets/lore/*.tsv` до формы макромира (`marko-wave-2026-12-13.md` задача #5).
6. **Заморозка «этажных» реплик в `data/speech_lines.csv`:**
   - **ЗАПРЕЩЕНО** добавлять в `speech_lines.csv` фразы про конкретные этажи («котельная», «машзал», «депо», «оранжерея», «архив», «коллектор») — сейчас у таблицы нет столбца `condition`, и такие фразы звучат в Хрущах и Падике (`marko-wave-2026-12-13.md` задача #4).
   - Разрешены ТОЛЬКО универсальные реплики по 13 ситуациям (`AMBIENT`, `HUNGER`, `THIRST`, `SLEEP`, `RELIEF`, `WOUNDED`, `FEAR`, `COMBAT`, `HIDE`, `FOG`, `AFTER`, `SOCIAL`, `WORK`) для фракций `citizens`, `liquidators`, `cultists`, `scientists`, `wild`, уместные на **любом** этаже.
7. **Стены `data/dialogue_{nodes,answers,entries}.csv` (`tools/gen_dialogue_table.py`):**
   - Уникальных узлов (`voice == ""`): сейчас **137**, потолок **254** (`kNoDialogue = 0xFF`).
   - Длина `ru` в UTF-8 строго **`<= 240` байт** (`MAX_TEXT_BYTES = 240`, т.е. ~120 кириллических символов!).
   - В `dialogue_answers.csv`: максимум **2** условия через `|` (`ANY_OF = 2`, логика ИЛИ), слоты `{...}` в тексте ответа запрещены (слоты `{item}`, `{n}`, `{debt}`, `{bark}` разрешены только в `dialogue_nodes.csv`).
   - **Достижимость:** КАЖДЫЙ новый узел обязан быть достижим из `meeting` (единственного входа `dialogue_entries.csv`), иначе `gen_dialogue_table.py` падает с `no entry leads to: ...`.
   - **`fork`-узел:** пустые `ru`, `menu`, `voice`; ответы развилки имеют пустые `ru` и `door`; последний ответ условной развилки обязан иметь пустой `cond` (безусловный фолбэк); циклы развилок запрещены.
8. **Стены `data/craft_recipes.csv` (`tools/gen_craft_table.py`):**
   - Строка `kind=default` ровно **одна** (`source_id=default_known`).
   - Все новые строки имеют `kind=item`, уникальный `unlock_item` из `data/items.csv` (1:1 — один предмет-носитель НЕ может использоваться в двух строках!), `consume` = `0` или `1`, и от `1` до **`9`** (`MAX_SOURCE_RECIPES = 9`) уникальных ID в `recipe_items` через `|`.
   - Сами пропорции ресурсов (`craft_*`) и станция (`craft_station`: пусто / `workbench` / `lathe` / `lab_bench` / `terminal`) задаются в `data/items.csv`, а не в `craft_recipes.csv`!
9. **Стены `data/transitions.csv` (`tools/gen_material_table.py:842-900`):**
   - `when` ∈ `{always, touch, blast, detach}`.
   - `from` никогда не `air`; неподвижное твёрдое (`flow==0 && diffusion==0`) не может иметь `when=always`.
   - `to` обязан быть `air` ИЛИ подвижным (`flow > 0` или `diffusion > 0`: жидкость, газ, `rubble_*`).
   - `by` обязателен при `when=touch` и пуст при `when=always`.
   - Дубль `(from, when, by)` запрещён; у одного материала не более 64 правил.
   - Не ломать **10 кислотостойких твёрдых материалов** (нужны для шлюзов/каналов этажей!): `door`, `hub_pad`, `lino`, `neon_tube`, `glass`, `asphalt`, `door_hermetic`, `tnt`, `plastic`, `rubber` — **НИКОГДА не добавлять для них `touch,acid`**!
10. **Стена `items.csv` → `props.csv` (`marko-wave-2026-12-13.md`):**
    - Не вешать `prop` предмета на тяжёлые/наполненные пропы (`napalm_canister`, `electrical_shield`), если сам предмет — мелочь/пустая тара. Для мелких предметов без своего `.glb` оставлять `bundle`.

---

## 3. ПЛАН ОЗДОРОВЛЕНИЯ `data/perks.csv` (БЕЗ РОСТА `kPerkCount = 253`)

Сейчас в `data/perks.csv` (253 строки, свободно 2) обнаружены **20 групп дублей по `EffectMask`** (**57 лишних строк**, из них **11 точных дублей `(effects, prev, requires)`**). Гидроген чинит их **в первую очередь**, заменяя `effects` in-place (не меняя `id` и не добавляя 256-ю строку!):

### 3.1. Точные дубли для немедленной перепривязки `effects` (11 групп из живого `data/perks.csv`)

| Группа дублей (строки живого `perks.csv`) | Текущий общий `effects` | Чем заменить in-place у дублей (100% валидно) |
|---|---|---|
| `armory_tuner_1` (стр.132) = `duty_electrician_1` (стр.90) | `workshop_knack` | Завести стоячий `bench_cadence` (`cooldown`, `inv`, `0.07`, `when=in_workshop`) и дать `armory_tuner_1` |
| `wrench_rigger_1` (стр.129) = `pipefitter_1` (стр.93) | `wrench_swing` | Дать `wrench_rigger_1` стоячий `pipe_wrench_force` (`force`, `pct`, `0.14`, `when=holding_pipe_wrench`) |
| `rapid_operator_1` (стр.180) = `guard_marksman_1` (стр.105) | `quick_hands` | Дать `rapid_operator_1` комбинацию `quick_hands|steady_aim` + поднять `requires=agi_int_2` |
| `crowbar_master_1` (стр.126) = `mine_digger_1` (стр.111) | `crowbar_leverage` | Дать `crowbar_master_1` существующий `crowbar_tempo` (`heavycooldown`, `inv`, `0.12`, `when=holding_crowbar`) |
| `damp_survivor_1` (стр.183) = `resilient_tenant_1` (стр.114) | `iron_constitution` | Дать `damp_survivor_1` новый стоячий `wet_grit` (`upkeep`, `inv`, `0.12`, `when=in_water`) |
| `quartermaster_1` (стр.83) = `chem_walker_1` (стр.62) | `gasmask_seal` | Дать `quartermaster_1` комбинацию `pack_mule|field_study` (`requires=in_storage`) |
| `flood_runner_1` (стр.41) = `swimmer_1` (стр.28) | `swim` | Дать `flood_runner_1` новый стоячий `flood_force` (`force`, `pct`, `0.12`, `when=in_water`) |
| `breach_point_1` (стр.60) = `guard_veteran_1` (стр.27) | `fleet|steady_aim` | Дать `breach_point_1` существующий неиспользованный `hermetic_fortitude_2` + `siphon_grip` |
| `sapper_1` (стр.81) = `ballistics_1` (стр.18) | `steady_aim` | Дать `sapper_1` существующий неиспользованный `siphon_grip_3` (`force`, `+8%`) |
| `corridor_runner_1`, `stair_climber_1`, `pipe_walker_1`, `smuggler_1`, `night_walker_1` = `fleet_1` (стр.2) | `fleet` | Развести по условиям/величинам (см. пакеты **CP-01..CP-04** ниже: `upkeep`, `carry`, `cooldown`, `psimax`, `when=holding_bunker_lantern` / `holding_flashlight` / `in_storage`) |
| `calm_breath_1`, `trigger_discipline_1`, `brace_wall_1`, `quiet_scout_1`, `iron_nerve_1` = `steady_aim` (стр.4) | `steady_aim` | Развести: `iron_nerve_1` → неиспользованный `cold_mind_3` (`psimax`, `+8%`), `trigger_discipline_1` → `quick_hands`, `brace_wall_1` → `heavy_blow_rhythm`, `quiet_scout_1` → `field_study` |

---

## 4. 28 ГОТОВЫХ КОНТЕНТ-ПАКЕТОВ ДЛЯ МЕХАНИЧЕСКОГО ИСПОЛНЕНИЯ ГИДРОГЕНОМ

> Каждый пакет ниже имеет **100% верифицированные** на диске ID предметов (`data/items.csv`), материалов (`data/materials.csv`), эффектов (`data/effects.csv`), условий (`data/conditions.csv`), узлов диалога (`data/dialogue_nodes.csv`) и модулей (`data/floors.csv`). Гидроген берёт 1–3 пакета за задачу, вносит строки строго в открытые CSV, прогоняет генераторы из §5 и сдаёт L1.

### Блок A — Эффекты (`data/effects.csv`, бюджет: +24 из 33 свободных слотов) и чистка дублей `data/perks.csv`

- **CP-01 (Эффекты для инструментальных перков — 6 строк в `data/effects.csv`):**
  1. `bench_cadence` (`Сноровка верстака`, `cooldown`, `inv`, `0.07`, `dur_ms=""`, `when=in_workshop`)
  2. `pipe_wrench_force` (`Рычаг трубного ключа`, `force`, `pct`, `0.14`, `dur_ms=""`, `when=holding_pipe_wrench`)
  3. `bolt_cutter_melee` (`Хват болтореза`, `melee`, `pct`, `0.15`, `dur_ms=""`, `when=holding_bolt_cutter`)
  4. `solder_xp` (`Школа пайки`, `xp`, `pct`, `0.12`, `dur_ms=""`, `when=holding_soldering_iron`)
  5. `lantern_aim` (`Луч ФОС`, `spread`, `pct`, `-0.14`, `dur_ms=""`, `when=holding_bunker_lantern`)
  6. `flashlight_pace` (`Шаг с фонарём`, `speed`, `pct`, `0.07`, `dur_ms=""`, `when=holding_flashlight`)
- **CP-02 (Эффекты среды и выживания — 6 строк в `data/effects.csv`):**
  1. `wet_grit` (`Закалка сыростью`, `upkeep`, `inv`, `0.12`, `dur_ms=""`, `when=in_water`)
  2. `flood_force` (`Упор в воде`, `force`, `pct`, `0.12`, `dur_ms=""`, `when=in_water`)
  3. `smoke_haste` (`Рывок в дыму`, `speed`, `pct`, `0.09`, `dur_ms=""`, `when=in_smoke`)
  4. `aftermath_recovery` (`Тишина после волны`, `upkeep`, `inv`, `0.15`, `dur_ms=""`, `when=samosbor_aftermath`)
  5. `acid_reflex` (`Отскок от лужи`, `speed`, `pct`, `0.11`, `dur_ms=""`, `when=in_acid`)
  6. `methane_alert` (`Чуткий вдох`, `psimax`, `pct`, `0.10`, `dur_ms=""`, `when=in_methane`)
- **CP-03 (Эффекты помещений и брони — 6 строк в `data/effects.csv`):**
  1. `kitchen_vigor` (`Запас пищеблока`, `hpmax`, `pct`, `0.08`, `dur_ms=""`, `when=in_kitchen`)
  2. `storage_haul` (`Спина кладовщика`, `carry`, `pct`, `0.14`, `dur_ms=""`, `when=in_storage`)
  3. `work_focus` (`Смена у пульта`, `xp`, `pct`, `0.10`, `dur_ms=""`, `when=in_work_room`)
  4. `medbay_calm` (`Хладнокровие санпоста`, `psimax`, `pct`, `0.10`, `dur_ms=""`, `when=in_medbay`)
  5. `heavy_armor_poise` (`Упор тяжёлой брони`, `force`, `pct`, `0.16`, `dur_ms=""`, `when=wearing_heavy_armor`)
  6. `cultist_trance` (`Транс рясы`, `psimax`, `pct`, `0.14`, `dur_ms=""`, `when=wearing_cultist_robe`)
- **CP-04 (Временные расходные бафы/дебафы на живых величинах — 6 строк в `data/effects.csv`):**
  1. `ammonia_snap` (`Удар нашатыря`, `spread`, `pct`, `-0.20`, `dur_ms=15000`, `when=""`) — привязать в `items.csv` к `ammonia_ampoules`
  2. `coffee_rush` (`Бодрость кофе`, `cooldown`, `inv`, `0.10`, `dur_ms=30000`, `when=""`) — привязать к `instant_coffee`
  3. `morphine_numb` (`Оцепенение морфина`, `heavycooldown`, `inv`, `0.12`, `dur_ms=25000`, `when=""`) — привязать к `morphine_ampoule`
  4. `siren_adrenaline` (`Тревожный выброс`, `speed`, `pct`, `0.12`, `dur_ms=10000`, `when=samosbor_warning`)
  5. `slime_drag` (`Вязкость слизи`, `speed`, `pct`, `-0.25`, `dur_ms=4000`, `when=no_chem_gear`)
  6. `acid_fume_cough` (`Кашель от паров`, `spread`, `pct`, `0.35`, `dur_ms=5000`, `when=in_toxic_gas_unmasked`)
- **CP-05 (In-place замена 11 точных дублей в `data/perks.csv`):** перепривязать `armory_tuner_1`, `wrench_rigger_1`, `rapid_operator_1`, `crowbar_master_1`, `damp_survivor_1`, `quartermaster_1`, `flood_runner_1`, `breach_point_1`, `sapper_1`, `night_walker_1` (`lantern_aim`), `iron_nerve_1` (`cold_mind_3`) на эффекты из **CP-01..CP-03** и неиспользованные `hermetic_fortitude_2`, `cold_mind_3`, `siphon_grip_3`. Строк остаётся строго **253**.
- **CP-06 (In-place разведение рангов `fleet_*` и `steady_aim_*` в `data/perks.csv`):** перепривязать `corridor_runner_1..3`, `stair_climber_1..3`, `pipe_walker_1..2`, `smuggler_1`, `calm_breath_1..3`, `trigger_discipline_1..3`, `brace_wall_1..2`, `quiet_scout_1..2` так, чтобы у каждого семейства перков был уникальный набор эффектов из **CP-01..CP-03** и базовых стоячих величин (`carry`, `upkeep`, `cooldown`, `heavycooldown`, `force`, `melee`, `xp`, `hpmax`, `psimax`).

### Блок B — Источники знаний крафта (`data/craft_recipes.csv`: закрываем 56 необучаемых предметов из 471!)

На сегодня `415 / 471` предметов в `data/items.csv` уже обучаются через `107` строк `craft_recipes.csv`; ровно **56** предметов не входят ни в один `recipe_items`, а **171+** `MISC`/`TOOL`-предмет свободен как уникальный `unlock_item`.

- **CP-07 (Пакет документации и пропусков ЖЭК — 1 строка `craft_recipes.csv`):**
  - `source_id`: `zhek_office_folder`, `kind`: `item`, `unlock_item`: `passport_stub` *(свободен)*, `consume`: `1`
  - `recipe_items` (8 из 56 необучаемых): `zhek_seal|forged_stamp_sheet|ministry_clean_stamp|ration_stamp_pad|container_key_label|bleached_document|book|party_portrait_pin`
- **CP-08 (Пакет оружейной и боевой канцелярии — 1 строка `craft_recipes.csv`):**
  - `source_id`: `armory_order_book`, `kind`: `item`, `unlock_item`: `confiscation_tag` *(свободен)*, `consume`: `1`
  - `recipe_items` (9): `ammo_coupon_9mm|ammo_coupon_shells|ammo_issue_order|ammo_rifle_coupon|weapon_blueprint_t2|weapon_checkout_tag|homemade_ammo_instruction|foam_grenade_act|cleanup_order_stub`
- **CP-09 (Пакет ликвидаторов и самосбора — 1 строка `craft_recipes.csv`):**
  - `source_id`: `samosbor_duty_binder`, `kind`: `item`, `unlock_item`: `forged_shelter_tally` *(свободен)*, `consume`: `1`
  - `recipe_items` (8): `liquidator_field_roster|liquidator_issue_card|samosbor_alarm_schedule|samosbor_tally|siren_instruction|hermodoor_journal|decon_completion_stamp|quarantine_medcard`
- **CP-10 (Пакет лаборатории НИИ и биопроб — 1 строка `craft_recipes.csv`):**
  - `source_id`: `nii_protocol_binder`, `kind`: `item`, `unlock_item`: `slime_age_label_violet` *(свободен)*, `consume`: `1`
  - `recipe_items` (7): `contaminated_sample_act|fibrous_capsule_cut|govnyak_sample|nii_sample_label|sample_chain_form|strange_clot|psychiatrist_referral`
- **CP-11 (Пакет инженерных чертежей и ЖКХ-узлов — 1 строка `craft_recipes.csv`):**
  - `source_id`: `chief_engineer_dossier`, `kind`: `item`, `unlock_item`: `voltage_tester` *(свободен)*, `consume`: `0`
  - `recipe_items` (8): `blueprint_t1_folder|blueprint_t2_folder|blueprint_t3_folder|pump_passport|pressure_logbook|diver_route_tag|junior_tech_case|contraband_shocker_parts`
- **CP-12 (Пакет подпольного ЧБ-0 и архивного ГУСЛ — 1 строка `craft_recipes.csv`):**
  - `source_id`: `chernobog_archive_key`, `kind`: `item`, `unlock_item`: `chernobog_confiscation_act` *(свободен)*, `consume`: `1`
  - `recipe_items` (7): `chernobog_cell_map|stolen_terminal_stamp|gusl_index_fragment|cult_supply_list|child_map|govnyak_courier_package|arena_gold_trophy`
- **CP-13 (Пакет слесаря-труборезчика — 1 строка `craft_recipes.csv`):**
  - `source_id`: `depot_pipe_manual`, `kind`: `item`, `unlock_item`: `pipe_cutter_manual` *(свободен)*, `consume`: `0`
  - `recipe_items` (5 проверенных существующих): `pipe_wrench|rubber_tube|sealant_tube|water_filter_regulator|epoxy_resin_kit`
- **CP-14 (Пакет химзащиты и фильтров — 1 строка `craft_recipes.csv`):**
  - `source_id`: `civil_defense_filter_card`, `kind`: `item`, `unlock_item`: `p14_gasmask_receipt` *(свободен)*, `consume`: `1`
  - `recipe_items` (6 проверенных существующих): `ip4_gasmask|gasmask_filter|filter_canister|filter_layer|fog_detector|alkali_powder`
- **CP-15 (Пакет полевой медицины АИ-2 — 1 строка `craft_recipes.csv`):**
  - `source_id`: `ai2_leaflet`, `kind`: `item`, `unlock_item`: `clean_health_cert` *(свободен)*, `consume`: `1`
  - `recipe_items` (6 проверенных существующих): `ai2_medkit|sterile_bandage|bandage|ammonia_ampoules|morphine_ampoule|sanitary_kit`

### Блок C — Профили лута (`data/loot_profiles.csv`, свободно 164 слота) и контейнеры (`data/containers.csv`) для новых этажей #2 Depot, #9 Hydroponics, #1 Conduit

На сегодня в `data/loot_profiles.csv` есть модульные профили для `Archive`, `Blame`, `Boiler`, `Collector`, `Khrushi`, `Padic`, но **полностью отсутствуют** профили для 3 новых этажей (`Depot`, `Hydroponics`, `Conduit`)!

- **CP-16 (5 фракционных профилей для `#2 Depot` в `data/loot_profiles.csv`):**
  `citizens_depot`, `liquidators_depot`, `cultists_depot`, `scientists_depot`, `wild_depot` (`module=Depot`, `cash_item=ruble`, уклон в `w_tool`/`w_misc`/`w_ammo` для ремонтного депо).
- **CP-17 (3 ящичных профиля для `#2 Depot` + 3 строки в `data/containers.csv`):**
  - `loot_profiles.csv` (`faction=""`, `module=""`, `bank_pct=0`): `crate_depot_tool_bay`, `crate_depot_fuel_crib`, `crate_depot_freight_car`.
  - `containers.csv`: `depot_tool_bay` (`crate`), `depot_fuel_crib` (`locked_locker`), `depot_freight_car` (`crate`).
- **CP-18 (5 фракционных профилей для `#9 Hydroponics` в `data/loot_profiles.csv`):**
  `citizens_hydroponics`, `liquidators_hydroponics`, `cultists_hydroponics`, `scientists_hydroponics`, `wild_hydroponics` (`module=Hydroponics`, `cash_item=ruble`, уклон в `w_food`/`w_medicine`/`w_drink`).
- **CP-19 (3 ящичных профиля для `#9 Hydroponics` + 3 строки в `data/containers.csv`):**
  - `loot_profiles.csv`: `crate_hydro_seed_vault`, `crate_hydro_sanitary_lock`, `crate_hydro_nii_bench`.
  - `containers.csv`: `hydro_seed_vault` (`crate`), `hydro_sanitary_lock` (`medicine_cabinet`), `hydro_nii_bench` (`locked_locker`).
- **CP-20 (5 фракционных профилей для `#1 Conduit` в `data/loot_profiles.csv`):**
  `citizens_conduit`, `liquidators_conduit`, `cultists_conduit`, `scientists_conduit`, `wild_conduit` (`module=Conduit`, `cash_item=ruble`, повышенный `budget_pct`, `w_weapon`/`w_ammo`/`w_medicine`/`w_wear`).
- **CP-21 (3 ящичных профиля для `#1 Conduit` + 3 строки в `data/containers.csv`):**
  - `loot_profiles.csv`: `crate_conduit_caisson_stash`, `crate_conduit_airlock_cache`, `crate_conduit_liquidator_drop`.
  - `containers.csv`: `conduit_caisson_stash` (`crate`), `conduit_airlock_cache` (`safe`), `conduit_liquidator_drop` (`locked_locker`).

### Блок D — Химия среды (`data/transitions.csv`)

- **CP-22 (Химия нейтрализации и тушения — 4 строки в `data/transitions.csv`):**
  1. `acid,water,touch,water,8.0` — обильная вода постепенно разбавляет кислоту (8 с, быстрее чем щёлочь бетона 12 с, но пролив сохраняет опасность в первые секунды).
  2. `napalm,smoke,touch,water,2.5` — вода гасит напалм в 50× медленнее обычного огня (2.5 с против 0.05 с), делая напалм липкой зажигательной угрозой.
  3. `toxic_gas,air,touch,fire,0.4` — открытое пламя термически вытягивает/разлагает хлор-туман в воздух за ~0.4 с.
  4. `urine,water,touch,water,2.0` — вода смывает и разбавляет лужу мочи до чистой воды за ~2.0 с (по аналогии с `blood,water,touch,water,3.0`).
  *(НЕ трогать 10 кислотостойких твёрдых материалов: `door`, `hub_pad`, `lino`, `neon_tube`, `glass`, `asphalt`, `door_hermetic`, `tnt`, `plastic`, `rubber`!)*

### Блок E — Условия (`data/conditions.csv`, свободно 185 слотов) и Диалоги (`dialogue_nodes.csv` / `dialogue_answers.csv`, свободно 117 узлов)

- **CP-23 (Новые условия предметов и состояний — 8 строк в `data/conditions.csv`):**
  1. `has_ai2_medkit` → `bag:self:ai2_medkit:1`
  2. `has_ammonia` → `bag:self:ammonia_ampoules:1`
  3. `has_epoxy_kit` → `bag:self:epoxy_resin_kit:1`
  4. `has_radio` → `worn:self:radio:1`
  5. `has_fog_detector` → `worn:self:fog_detector:1`
  6. `has_samosbor_schedule` → `bag:self:samosbor_alarm_schedule:1`
  7. `in_hermetic_samosbor` → `room:self:hermetic:1|samosbor:self:active:1`
  8. `partner_wild` → `faction:partner:wild:1`
- **CP-24 (Ветка диалога про химзащиту и аптечку АИ-2 — 4 узла + 5 ответов + голоса 5 фракций):**
  - Точка входа: добавить ответ в существующий узел `ask_survival` (`cond=has_ai2_medkit`, `next=lore_ai2_kit`) и (`cond=has_ammonia`, `next=lore_ammonia_field`) с возвратом `menu=ask_survival`.
  - Каждому узлу выдать базовую строку `voice=""` и 5 фракционных строк (`citizens`, `liquidators`, `cultists`, `scientists`, `wild`), строго `<= 240` байт UTF-8!
- **CP-25 (Ветка диалога про детектор тумана и рацию — 3 узла + 3 ответа + голоса 5 фракций):**
  - Точка входа: существующий узел `ask_deep` (`cond=has_fog_detector`, `next=lore_fog_detector`; `cond=has_radio`, `next=lore_radio_band`; `cond=has_samosbor_schedule`, `next=lore_alarm_schedule`), `menu=ask_deep`.
- **CP-26 (Ветка диалога про ремонт труб и эпоксидку — 3 узла + 3 ответа + голоса 5 фракций):**
  - Точка входа: существующий узел `ask_infra` (`cond=has_epoxy_kit`, `next=lore_epoxy_seal`; `cond=holding_pipe_wrench`, `next=lore_pipe_wrench_work`; `cond=holding_soldering_iron`, `next=lore_soldering_work`), `menu=ask_infra`.
- **CP-27 (Развилка диалога внутри гермошлюза во время активного Самосбора — 1 `fork`-узел + 3 текстовых узла):**
  - Точка входа: существующий узел `hermetic_talk` → добавить ответ `ПРО ШЛЮЗ ПРИ СБОРЕ` (`cond=in_hermetic_samosbor`, `next=hermetic_samosbor_fork`) → `fork` по `partner_liquidator` / `partner_scientist` / безусловный фолбэк (граждане/культисты) → возврат `menu=meeting`.
- **CP-28 (Универсальные НЕ-этажные реплики в `data/speech_lines.csv` — +65 строк):**
  - По 1 новой универсальной реплике на каждую пару из `13 ситуаций × 5 фракций` (`citizens`, `liquidators`, `cultists`, `scientists`, `wild`), строго БЕЗ упоминания конкретных этажей (котельной/машзала/депо/оранжереи/архива/коллектора) — только про голод, жажду, сон, тьму, фонарь, гермодверь, туман Самосбора, торг, перевязку, усталость!

---

## 5. ПОШАГОВЫЙ ПРОТОКОЛ И КОМАНДЫ ПРОВЕРКИ ГИДРОГЕНА

> **Табу воркера:** в общем `worktree` воркер **НЕ запускает** `cmake --build build-win` и **НЕ вызывает** `git add`/`commit`/`push`/`stash`. Генераторы (`tools/gen_*.py`) запускает сам воркер или L1 (в зависимости от выделенного скоупа: `src/game/*_table.*` являются `gen`-файлами — проверь свой Disjoint File Scope перед запуском!).

1. **Прочитать целевой CSV целиком (`read_file`)** + проверить шапку по таблице §1.
2. **Внести правки нативно** (`apply_edits` / `edit_file`), соблюдая LF, UTF-8 без BOM, без `# ---` и без пустых строк.
3. **Запустить нужный генератор (сухая проверка или регенерация):**
   ```powershell
   python tools/gen_condition_table.py
   python tools/gen_effect_table.py
   python tools/gen_perk_table.py
   python tools/gen_craft_table.py
   python tools/gen_loot_profile_table.py
   python tools/gen_container_table.py
   python tools/gen_dialogue_table.py
   python tools/gen_speech_table.py
   python tools/gen_material_table.py --dry-run   # без записи в src/shaders для проверки transitions.csv
   ```
4. **Прогнать быстрые текстовые CMake-гейты (без компиляции `build-win/`):**
   ```powershell
   cmake -DGIGA_ROOT=. -P tools/check_core_lock.cmake
   cmake -DGIGA_ROOT=. -P tools/check_csv_columns.cmake
   cmake -DGIGA_ROOT=. -P tools/check_source_rules.cmake
   ```
5. **Сдать L1:** точный список правленых CSV (+ перегенерированных файлов, если в скоупе), числа `ДО → ПОСЛЕ` (строки CSV, свободные слоты под `0xFF`/`0xFE`), и лог 3 CMake-гейтов (`PASS`).
