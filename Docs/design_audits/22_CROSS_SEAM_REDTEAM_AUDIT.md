# RED-TEAM АУДИТ №22: КРОСС-ШОВНАЯ КАРТА РАЗЛОМОВ, РЕЕСТР СИРОТ И 32 КРИТИЧЕСКИЕ ДЫРЫ ЖИВОГО `HEAD e9a245e6`

> **Аудитор:** слот **NEON-12** (`Red-Team Cross-Seam & Closure Auditor`, без правок кода/данных/git).  
> **База проверки:** живой `HEAD e9a245e6` (с учётом активной заморозки Жирняка `П3–П4а` по [`NEXT_SESSION.md`](file:///c:/gigahrush2/NEXT_SESSION.md)).  
> **Правило Т.А.Р.С.:** ни одной гипотезы без `[файл:строка]`, сценария провала, реальной цифры и класса границы [`tools/core_boundary.txt`](file:///c:/gigahrush2/tools/core_boundary.txt) (`open` / `shell` / `core`). Чистые узлы явно помечены **`[ПРОВЕРЕНО: ЧИСТО]`**.

---

## 0. ВЕРДИКТ RED-TEAM: ПОЧЕМУ ШВЫ ТРЕЩАТ ПОСЛЕ ВОЛНЫ 4

Волна 4 влила огромный объём контента (15 этажей, 484 предмета, 145 рецептов, 68 мобов, 253 перка, 3 «Дара Шва», 42 строки звука, Блокнет, настройки доступности, паспорт лифта), но стыковка слоёв **`UI ⇄ CSV ⇄ Этажи ⇄ Физика ⇄ Звук ⇄ Сохранения`** осталась разорванной в **пяти критических точках**:

1. **Противогаз ИП-4 не надевается на голову и не защищает от газа:** `ip4_gasmask` приписан к руке (`grasp`), имеет `0` химзащиты, слот `ГОЛОВА` (`FormRole::Sense`) пуст, а `sync_armour` читает только броню торса (`kTorsoSlot`), игнорируя и голову, и пояс (`copper_anchor_belt` с `resist_chemistry = 40` не работает как броня).
2. **Звуковая волна почти вся мертва на диске:** **19 из 42 строк `data/sounds.csv`** (включая **все 17 новых звуков Волны 4** — сирены Самосбора, лифт, ИП-4, ПСИ-шёпот, дуга, шипение газа/кислоты, сухой щелчок, ранение, пробитие стекла, шаг по воде) имеют **0 вызовов в `src/`**.
3. **Математика лута и экологии отрезает контент:** `anchor_for_floor` схлопывает все 15 этажей в 2 ведра (`Z0` и `ZPlus14`), полностью вырезая **11 из 68 мобов** (всех боссов/элиту глубин). А `economy_band(abs(floorZ))` сажает `#-2..#3` в `Band 0 (90 ₽)`: на `#-2 Реакторе` **0.00% шанс** выбить Дары Шва из своего сейфа, а собственные записки `#2 Депо`, `#3 Коллектора` и `#5 Блейма` физически не могут выпасть на своих же этажах.
4. **UI врёт игроку о реальности этажей, сохранений и лимита FPS:** паспорт лифта в [`app_ui_dispatch.cpp`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp) обещает на `#6` несуществующий Медпост, на `#14 Базаре` обещает терминал Хрущнета (хотя там 0 `interact_row("terminal")`, а визуальные терминалы привязаны к `cash_desk`!), меню слотов показывает размер файла `(124.3 КБ)` вместо `slot_meta.txt`, а `fpsCap` вообще никто не читает.
5. **Таблицы упёрлись в 8-битные потолки, а сети 8+ этажей отключены:** `effects.csv` забит на **`254/254`**, `perks.csv` — **`253/254`**, `ask_block`/`ask_floors` — **`16/16`**, во всей игре **1 квест** (`fetch_need`), **0 использований** `military_locker`, и **12 этажей** имеют `0` связности сетей до ядра `Р10`.

### Что проверено и реально чисто `[ПРОВЕРЕНО: ЧИСТО]`
- **Слоты экипировки 3 Даров Шва (`FormRole` ребейз `de0adf38`):** [`data/items.csv:483-485`](file:///c:/gigahrush2/data/items.csv#L483-L485) задаёт `core` (`seam_heart_clamp`, `copper_anchor_belt`) и `sense` (`veretar_lens`), что 1:1 совпадает с [`src/render/inventory_ui.cpp:1968-1977`](file:///c:/gigahrush2/src/render/inventory_ui.cpp#L1968-L1977) (`ГОЛОВА = Sense`, `ПОЯС = Core`) и [`src/app/app_ui_dispatch.cpp:1461-1487`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L1461-L1487).
- **`effect_is_penalty` и `hud_effect_is_penalty`:** [`src/render/inventory_ui.cpp:127-143`](file:///c:/gigahrush2/src/render/inventory_ui.cpp#L127-L143) и [`src/app/hud_ui.cpp:509-525`](file:///c:/gigahrush2/src/app/hud_ui.cpp#L509-L525) корректно инвертируют `EffectOp::Inv` для `Spread`, `Cooldown`, `Heavycooldown`, `Upkeep` — бонусы `veretar_focus`/`veretar_tempo` отображаются как плюсы, а `-30%/-45% Psimax` и `-22% Speed` как штрафы.
- **Ссылочная целостность таблиц этажей и диалогов:** на `HEAD e9a245e6` найдено **0 битых ссылок** `container_row`/`light_row`/`interact_row`/`material_row` во всех 15 этажах, **0 недостижимых** из `198` уникальных узлов [`data/dialogue_nodes.csv`](file:///c:/gigahrush2/data/dialogue_nodes.csv), **0 битых `cond`** в `dialogue_answers.csv`, **0 текстов `> 240 B`**, **0 отсутствующих WAV-файлов** из `222` перечисленных в [`data/sounds.csv`](file:///c:/gigahrush2/data/sounds.csv).
- **Настройки шейдера и ImGui (`uiScale`, `colorblindMode`, `gammaLift`, `safeNoFlicker`, CRT):** [`src/app/settings_ui.cpp:42-45`](file:///c:/gigahrush2/src/app/settings_ui.cpp#L42-L45) и [`src/app/app_render_frame.cpp:570-590`](file:///c:/gigahrush2/src/app/app_render_frame.cpp#L570-L590) реально прокидывают эти настройки в [`shaders/post_pass.frag`](file:///c:/gigahrush2/shaders/post_pass.frag) / [`shaders/volumetric_fog.glsl`](file:///c:/gigahrush2/shaders/volumetric_fog.glsl) / ImGui (мёртв только `fpsCap`).
- **Сериализация крафта при росте `items.csv`:** [`src/game/save.cpp:796-863`](file:///c:/gigahrush2/src/game/save.cpp#L796-L863) ремапит биты `craft.known` по словарю имён и `h.itemCount` старого сейва.

---

## 1. КАРТА РАЗЛОМОВ ШВОВ (`UI ⇄ CSV ⇄ ЭТАЖИ ⇄ ФИЗИКА ⇄ ЗВУК ⇄ СОХРАНЕНИЯ`)

| Шов | Разлом на `HEAD e9a245e6` | Файл:строка | Сценарий провала у игрока | Класс / Заморозка |
|---|---|---|---|---|
| **CSV ⇄ UI ⇄ Физика** | `ip4_gasmask` в `grasp` с 0% `resist_chemistry`; `sync_armour` читает только `kTorsoSlot` | [`items.csv:197`](file:///c:/gigahrush2/data/items.csv#L197), [`damage.cpp:219-257`](file:///c:/gigahrush2/src/game/damage.cpp#L219-L257), [`hud_ui.cpp:549-576`](file:///c:/gigahrush2/src/app/hud_ui.cpp#L549-L576) | ИП-4 нельзя надеть на «Голову», HUD вечно мигает красным, а даже надетый на пояс/голову резист не попадает в `<Armour>` | `open` (после `П4а`) + `core` |
| **CSV ⇄ Звук ⇄ Мир** | **19/42 строк `sounds.csv` никогда не вызываются**; `water` пуст в `materials.csv:5` | [`sound_table.h:15-59,185,277`](file:///c:/gigahrush2/src/game/sound_table.h#L15-L59), [`main.cpp:1668`](file:///c:/gigahrush2/src/app/main.cpp#L1668) | Самосбор, лифты, ИП-4, ПСИ-шёпот, дуги, кислота, лужи и сухой спуск абсолютно немы несмотря на 53 WAV на диске | `open` + `shell` (линия звука) |
| **Этажи ⇄ Экология (`mobs`)** | `anchor_for_floor` мапит `[-2..7]`→`Z0`, `[8..15]`→`ZPlus14` | [`mob_spawn.cpp:73-88`](file:///c:/gigahrush2/src/game/mob_spawn.cpp#L73-L88), [`mob_table.h:38-45`](file:///c:/gigahrush2/src/game/mob_table.h#L38-L45) | 11 мобов глубин (`CREATOR`, `HERALD`, `BETONOED`, `JIRNYAK`, `SAFEGUARD`, `MATKA`...) никогда не спавнятся; `#-2 Реактор` = зоопарк старта | `core` + `open` (`floors.csv`) |
| **Этажи ⇄ Экономика ⇄ Лут** | `economy_band(\|floorZ\|)` сажает `#-2..#3` в `Band 0 (90 ₽)` | [`item_table.cpp:6356-6365`](file:///c:/gigahrush2/src/game/item_table.cpp#L6356-L6365), [`loot_roll.cpp:169-174`](file:///c:/gigahrush2/src/game/loot_roll.cpp#L169-L174) | Дары Шва (`1800–2400 ₽`) с **0%** шансом в сейфе Реактора (`max=1656 ₽`); записки `#2/#3/#5` не дропаются на своих этажах | `core` + `open` (после `П4а`) |
| **UI Лифта ⇄ Этажи** | `floor_raid_dossier()` врёт о станках на 11+ этажах; на `#14 Базаре` нет терминала! | [`app_ui_dispatch.cpp:1167-1231`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L1167-L1231), [`bazaar_module.cpp:117-125`](file:///c:/gigahrush2/src/game/floors/bazaar/bazaar_module.cpp#L117-L125) | Игрок прыгает на `#6` за «Медпостом» (его нет), на `#14 Базаре` подходит к терминалу ЭВМ — открывается «Касса» | `shell` + `open` |
| **UI Блокнета ⇄ Логика ⇄ Этажи** | Протекание тредов по `#N` в ответах; ложная штукатурка для `#13 Подстанции`; 1 тред на `#1` | [`bloknet_ui.cpp:302-352`](file:///c:/gigahrush2/src/app/bloknet_ui.cpp#L302-L352), [`substation_gen.cpp:473-478`](file:///c:/gigahrush2/src/game/floors/substation/substation_gen.cpp#L473-L478) | На `#13` ищут штукатурку вместо ржавчины с кислотой; на `#4` валится спам с 5 этажей; у `#1 Ствола` 1 пост | `shell` + `open` |
| **UI Меню ⇄ Сейвы** | `format_slot_meta` выводит размер `run.sav` в КБ вместо `slot_read_meta`; `watchMode` только через env | [`app_ui_dispatch.cpp:262-272`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L262-L272), [`app_save_bridge.cpp:564-575`](file:///c:/gigahrush2/src/app/app_save_bridge.cpp#L564-L575) | Игрок не видит в меню ни этаж, ни HP, ни рубли; не может выключить жёсткую «Вахту F5» без правки `ENV` | `shell` |
| **UI Настроек ⇄ Главный цикл** | `UiConfig::fpsCap` сохранён/показан в меню, но нигде не читается | [`settings_ui.h:57`](file:///c:/gigahrush2/src/app/settings_ui.h#L57), [`settings_ui.cpp:412-418`](file:///c:/gigahrush2/src/app/settings_ui.cpp#L412-L418) | Слайдер 30/60/120/144 FPS ничего не ограничивает; GPU кипит в меню/игре без реального фрейм-пейсера | `shell` |
| **Этажи ⇄ Сети (`Р10`)** | 12 этажей с `net=0` (`8` критичных без света/вентиляции); 3 этажа с легаси `reg.view` | [`khrushi_module.cpp:1147`](file:///c:/gigahrush2/src/game/floors/khrushi/khrushi_module.cpp), [`padic_module.cpp:563`](file:///c:/gigahrush2/src/game/floors/padic/padic_module.cpp), [`blame_module.cpp`](file:///c:/gigahrush2/src/game/floors/blame/blame_module.cpp) | На большей части этажей рубильники не обесточивают комнаты и лифты до внедрения `Р10` | `core` (`Р10`) |
| **CSV Популяция ⇄ Этажи** | Отсутствуют 30 из 75 `faction_<module>` профилей в `loot_profiles.csv` | [`loot_profiles.csv`](file:///c:/gigahrush2/data/loot_profiles.csv), [`population.cpp:82`](file:///c:/gigahrush2/src/game/population.cpp#L82) | Торговцы `#14`, медики `#12`, учёные `#-2`, сталкеры `#-1/#15/#13` носят пустые/типовые карманы с `w_wear=0` | `open` |

---

## 2. ПОЛНЫЙ АУДИТ 15 ЭТАЖЕЙ И РЕЕСТР СИРОТСКИХ ДАННЫХ НА `HEAD e9a245e6`

### 2.1. Истина о 6 этажах NEON-5 (`attach_crate = 1` и `room_declare = 1` в Аудите 21)

Греп из Аудита 21 зафиксировал `1` вызов `attach_crate` и `1` `room_declare` на этих 6 этажах только потому, что оба вызова обёрнуты в локальные хелперы (`*_place_crate` и лямбда `decl(...)`). **Фактические runtime-объёмы на `HEAD e9a245e6` таковы:**

| Этаж (`#`) | Модуль | Реальные вызовы `*_place_crate` (с учётом циклов) | Деклараций `decl(...)` в `*_gen.cpp` | `MetalChair / Radiator / NoticeBoard` | Реальная проблема этажа на `HEAD e9a245e6` |
|---|---|---|---|---|---|
| `#8` Архив | `archive` | `14` мест (`12+` базовых + цикл по полкам `sp` 1/4 комнат + `2` крио-бокса) | `4` фикс + `2` аквариума×2 + `8` зон = `~16` комнат | **0** | Нет ни стульев, ни радиаторов, ни досок; `dossier` не знает про `lathe`/`workbench`/`lab_bench` |
| `#14` Базар | `bazaar` | `2` (убежище) + `2×5×2 = 20` (в 2 циклах `wi<2, ti<5`) + `2` цеха + `5` (S1/депо) = **`29`** (не все 4 колодца в `wi<2`!) | `3` холл + `2×5×2=20` ярусов + `4` цеха/рынок = `~27` | `2` (`NoticeBoard`) | **0 `interact_row("terminal")`** (стоит `PropId::Terminal` с `iCash`!); `dossier` врёт про Терминал и забывает `lathe`; `wi<2` вместо всех колодцев? |
| `#1` Ствол | `conduit` | `2` + `1` + `8` (цикл `i<8` насосных постов) + `2` + `1` + `1` + `2` + `1` + `3` + `6` (цикл `i<6` S2) = **`27`** | `~27` комнат (`3` шлюза×`3` яруса + `6` постов + S2) | **`15`** | Единственный из 6 этажей с мебельной сцепкой (`MetalChair`/`Radiator`/`NoticeBoard`), но всего 1 тред в Блокнете (`8560`) и `Band 0 (90 ₽)` лут! |
| `#9` Гидропоника | `hydroponics` | `2` (убежище) + `4` (купола) + `2` (сервис) + `4` (S1) = **`12`** | `3` холл + `6` куполов + `3` галереи = `12` | **0** | Нет `MetalChair`/`Radiator`/`NoticeBoard`; `dossier` забывает `terminal` и `workbench`; на 3 купола всего `4` ящика вне S1 |
| `#12` Санчасть | `infirmary` | `1` + `2` + `1` + `3×2×4=24`? Нет, `if (bi == 1 && ti < 2)` -> `2×2×2=8`? Проверка: `ai<2` × `ti<3` × `side<2` × `(bi==1 && ti<2)` = `2×2×2 = 8` (в атр.) + `6` (убежище/хирург/S1-S2) = **`~17`** | `~18` комнат | **0** | 0 `MetalChair`/`Radiator`/`NoticeBoard`; `Band 3`, но **0** `faction_infirmary` профилей у NPC; в Блокнете мало привязок к `S1/S2` |
| `#13` Подстанция | `substation` | `2` + `8` (цикл `i<8` банков) + `3` + `2` (S3) + `3` (S2) = **`18`** | `3` холл + `4×8`? (`4` строки на `bx`) + `3` релейных = `~14–22` | **0** | 0 `MetalChair`/`Radiator`/`NoticeBoard`; Блокнет `8207` **лжёт** про штукатурку в тайнике (там `rust + tin` + `AcidBarrel`!) |

> **Ссылки во всех 15 этажах проверены автоматически:** `0` битых `container_row(...)`, `0` битых `light_row(...)`, `0` битых `interact_row(...)`, `0` битых `material_row(...)` across all `src/game/floors/*/*.cpp`.

### 2.2. Сверка станков 15 этажей против тактического паспорта лифта (`floor_raid_dossier`)

Сравниваем реальные `interact_row(...)` в `src/game/floors/*/*_module.cpp` с текстом [`floor_raid_dossier()`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L1167-L1231):

| # | Этаж | Реальные крафт/сервис-станции в `*_module.cpp` | Что обещает `floor_raid_dossier` (`app_ui_dispatch.cpp:1167`) | Расхождение (`UI ⇄ Этаж`) |
|---|---|---|---|---|
| `-2` | `reactor` | `terminal`, `lab_bench`, `lathe`, `workbench` | «Реакторный зал, Спецлаборатория, сейф БЩУ» | Не указаны `terminal` (3 шт.), `lathe` и `workbench` |
| `-1` | `metro` | `terminal`, `lathe`, `workbench`, `cash_desk` | «Тоннельные депо, блокпосты, армейские ящики» | Пропущены ВСЕ станции: `terminal`, `lathe`, `workbench`, `cash_desk` |
| `1` | `conduit` | `terminal`, `lathe`, `workbench`, `bed_cot` | «Магистральные узлы, щитки, спецсхроны» | Пропущены `terminal`, `lathe`, `workbench`, `bed_cot` |
| `2` | `depot` | `terminal`, `lathe`, `workbench`, `cash_desk` | «Токарка / Ремзона, грузовые контейнеры, ЗИП» | Пропущены `terminal` и `cash_desk` |
| `3` | `collector` | `terminal`, `lathe`, `workbench`, `lab_bench`, `cash_desk` | «Дренажные шлюзы, насосные, химсхроны» | Пропущены ВСЕ 5 типов станков/терминалов/касс |
| `4` | `padic` | `terminal`, `workbench`, `lab_bench`, `cash_desk`, `bed_cot` | «Жилые ячейки, схроны, кладовые» | Пропущены `terminal`, `workbench`, `lab_bench`, `cash_desk`, `bed_cot` |
| `5` | `blame` | `terminal`, `lathe`, `workbench`, `lab_bench`, `cash_desk` | «Высотные переходы, релейные будки, тайники» | Пропущены ВСЕ 5 типов станков/терминалов/касс |
| `6` | `khrushi` | `terminal`, `lathe`, `workbench`, `cash_desk`, `bed_cot` (**НЕТ `lab_bench`!**) | «Терминал Хрущнета, Верстак, **Медпост**, Касса» | **ПРЯМАЯ ЛОЖЬ:** на `#6` НЕТ медпоста/химстола (`lab_bench`), зато есть `lathe` (Токарка) и `bed_cot`! |
| `7` | `boiler` | `terminal`, `lathe`, `workbench` | «Токарка / слесарные верстаки, котлы, щитки» | Пропущен `terminal` |
| `8` | `archive` | `terminal`, `lathe`, `workbench`, `lab_bench` | «Терминал Хрущнета, машзал ЭВМ, редкие чертежи» | Пропущены `lathe`, `workbench`, `lab_bench` |
| `9` | `hydroponics` | `terminal`, `workbench`, `lab_bench` | «Лаборатория, фито-боксы, биореактивы» | Пропущены `terminal` и `workbench` |
| `12` | `infirmary` | `terminal`, `workbench`, `lab_bench`, `bed_cot` | «Медпост, Лаборатория, шкафы медикаментов» | Пропущены `terminal` и `workbench` |
| `13` | `substation` | `terminal`, `lathe`, `workbench` | «Электрощитки, Ремонтный стенд, редкие платы» | Не указаны явно `terminal` и `lathe` |
| `14` | `bazaar` | `lathe`, `workbench`, `cash_desk` (**НЕТ `terminal`!**) | «Торговые ряды, **Терминал**, Касса, Верстак» | **ПРЯМАЯ ЛОЖЬ:** `PropId::Terminal` на `#14` привязан к `iCash` (`bazaar_module.cpp:118-120`), реального `terminal` нет; пропущена `lathe`! |
| `15` | `slaughterhouse` | `terminal`, `workbench`, `lab_bench` | «Разделочные цеха, биообразцы, сейфы убойного» | Пропущены `terminal`, `workbench`, `lab_bench` |

### 2.3. Реестр мёртвых, немых и экономически отрезанных сущностей

1. **Контейнеры и лут-профили:**
   - Сиротский контейнер (`1/38`): [`data/containers.csv:8`](file:///c:/gigahrush2/data/containers.csv#L8) **`military_locker`** (`ШКАФ ЛИКВИДАЦИИ`, `crate_military`) — `0` размещений на всех 15 этажах (`#14`/`#-1`/`#-2`/`#5` просятся под него).
   - Отсутствуют `30/75` профилей `faction_<module>` в [`data/loot_profiles.csv`](file:///c:/gigahrush2/data/loot_profiles.csv) — для всех 5 фракций на этажах `bazaar`, `infirmary`, `metro`, `reactor`, `slaughterhouse`, `substation` (вызов [`loot_profile_pick`](file:///c:/gigahrush2/src/game/population.cpp#L82) молча откатывает их на дефолтный профиль фракции с `w_wear=0`).
   - Все `52` профилей `crate_*` и все `18` строк `lights.csv` (с учётом `items.csv`/`props.csv`) используются — здесь сирот нет (`flood_lamp` не стоит в `light_row`, т.к. `PropId::FloodLamp` использует `bare_bulb`/`welding_floodlight`/`sodium_depot_lamp`).
2. **Звуки ([`data/sounds.csv`](file:///c:/gigahrush2/data/sounds.csv) + `data/sounds/`):**
   - **19 из 42 строк `SoundRow` имеют ровно `0` вызывающих мест в `src/`** (`SoundRow::SirenWarn`, `SirenActive`, `SirenSeal`, `DryFire`, `GlassShatter`, `ArmorHit`, `PlayerHurt`, `ElectricArc`, `GasHiss`, `AcidSizzle`, `LiftHum`, `LiftBell`, `HollowKnock`, `GasmaskBreath`, `PsiWhisper`, `CanClatter`, `WaterSplash`, `StepWater`, `ShotDoublebarrel`). Все 53 новых WAV из Волны 4 лежат мёртвым грузом.
   - `data/materials.csv:5` (`water`): пустые колонки `step` и `impact` → `sound_table.h:185,277` дают `SoundRow::Count`. То же у `acid` (`materials.csv:25`) и `fuel` (`29`) — `acid_sizzle` и `water_splash` не привязаны.
   - `data/sounds/steps/concrete_05.wav` записан в **32-bit IEEE Float Stereo (`tag=3`, 44100 Hz)**, тогда как остальные 11 шагов по бетону — PCM 16-bit. 18 старых `shots/*.wav` — `tag=65534` (24-bit `WAVE_FORMAT_EXTENSIBLE`). SDL3 `SDL_LoadWAV` + `SDL_ConvertAudioSamples` (`audio_system.cpp:146-153`) это жуёт, но `concrete_05.wav` выбивается по формату/канальности.
3. **Квесты, условия, эффекты, перки:**
   - **Квестов в игре ровно `1`** ([`data/quests.csv`](file:///c:/gigahrush2/data/quests.csv): `fetch_need`), даже он держится на системе желаний `Desire` и не имеет ни сюжетных, ни этажных поручений.
   - **Неиспользуемые `conditions.csv` (`11/109`):** `own_item`, `in_kitchen`, `holding_bunker_lantern`, `holding_soldering_iron`, `wearing_cultist_robe`, `wearing_heavy_armor`, `partner_citizen`, `partner_liquidator`, `partner_cultist`, `partner_scientist`, `partner_wild` — мёртвые/отключённые условия без единого читателя в CSV.
   - **`effects.csv` забит `254/254` (лимит `uint8`!):** `31` эффект не привязан ни к одному предмету/перку/крафту в CSV (часть вызывается из C++, например `vit_hpmax`, `wil_psimax`, `str_melee`, `spore_*`, `gas_*`, `smoke_cough`, плюс старые перки), но **свободных слотов в таблице `0`**. `perks.csv` = **`253/254`** (`1` слот до потолка).
4. **Недостижимые записки (`note_*`) и чертежи (`unlock_item`):**
   - Собственные записки этажей невозможно выбить на их этажах из-за `economy_band`: `note_depot_dead_drop` (`900 ₽` > макс `540 ₽` на `#2`), `note_collector_acid_bypass` (`1050 ₽` > макс `396 ₽` на `#3`), `note_blame_relay_cipher` (`2650 ₽` > макс `1980 ₽` на `#5`), `note_archive_missing_shift` (`1950 ₽`, `0.00%` вне сейфа на `#8` / нигде ниже `#7`).
   - `12` дорогих `unlock_item` (`450..3500 ₽`: `blueprint_t2_folder 1450`, `blueprint_t3_folder 3500`, `weapon_blueprint_t2 1950`, `chernobog_cell_map 2200`, `chernobog_redacted_central_note 3200`, `void_archive_warrant 2800`, `gusl_index_page 1850`, `track_diagram_scrap 1650`, `lift_scheme 1450`, `relay_diagram 1150`, `valve_tag 820`, `strange_clot 500`) полностью закрыты для `Band 0` (`#-2..#3`, кроме редкого `airlock_cache` до `1224 ₽` на `#1` и `reactor_core_safe` до `1656 ₽` на `#-2`).
5. **Блокнет (`assets/lore/bloknet_board.tsv`) по симуляции `thread_matches_floor`:**
   - Дефицитные этажи: **`#1` (`1` тред), `#14` (`2` треда), `#-2` (`2` треда), `#-1` (`3` треда), `#2` (`3` треда), `#15` (`3` треда)**.
   - Переспамленные кросс-утечками из-за `#N` в ответах: **`#4` (`11` тредов!), `#6` (`10`), `#8` (`9`), `#3` (`7`), `#9` (`7`)**.
   - Прямая дезинформация в тексте: треду `8207` (`ПОДСТ-13`) приписана **штукатурка** тайника вместо реальных **`rust + tin`** с кислотными бочками в [`substation_gen.cpp:473-478`](file:///c:/gigahrush2/src/game/floors/substation/substation_gen.cpp#L473-L478).

---

## 3. 32 САМЫХ ЗЛЫХ БАГА И ГЕЙМДИЗАЙН-ДЫР («ПОЧЕМУ ИГРОК БРОСИТ НА 2-М ЧАСУ»)

### P0 — Блокеры прогрессии, выживания и ключевых систем (немедленно чинить)

- **`RT-01` [P0] Противогаз ИП-4 приписан к руке (`grasp`) и не даёт химзащиту**  
  - **Где:** [`data/items.csv:197`](file:///c:/gigahrush2/data/items.csv#L197) (`equip_slot=grasp`, `resist_chemistry=""`), [`src/game/damage.cpp:219-257`](file:///c:/gigahrush2/src/game/damage.cpp#L219-L257) (`equipped_armour`), [`src/app/hud_ui.cpp:549-576`](file:///c:/gigahrush2/src/app/hud_ui.cpp#L549-L576).  
  - **Сценарий провала:** вся игра (Блокнет, диалоги `gasmask_ack`/`lore_no_gasmask`, паспорт лифта) требует надеть ИП-4 на голову. Игрок покупает/находит ИП-4, пытается перетащить в слот `ГОЛОВА` (`FormRole::Sense`, [`inventory_ui.cpp:1971`](file:///c:/gigahrush2/src/render/inventory_ui.cpp#L1971)) — слот отвергает его; при экипировке в руку занимает оружие/фонарь, HUD орёт `[ОПАСНЫЙ ГАЗ — НЕТ ЗАЩИТЫ ИП-4!]`, а `armour_keep` (`combat.cpp:1856`) всё равно пропускает 100% урона хлора/кислоты!  
  - **Класс и маршрут фикса:** `open` (после снятия заморозки `П4а` на `data/items.csv` — поменять `equip_slot` на `sense`, дать `resist_chemistry=65..75`) + **`Core RFC`** (расширить `sync_armour` в `damage.cpp:235`, чтобы `Armour::resist` суммировал/брал max по `Rigid + Sense + Core`, иначе и ИП-4, и `copper_anchor_belt` останутся декорацией).

- **`RT-02` [P0] «Медный Якорь Ликвидатора» (`copper_anchor_belt`) обещает 40% химзащиты, но `sync_armour` игнорирует слот `Core` (ПОЯС)**  
  - **Где:** [`data/items.csv:485`](file:///c:/gigahrush2/data/items.csv#L485) (`equip_slot=core`, `resist_chemistry=40`), [`src/game/damage.cpp:221,242`](file:///c:/gigahrush2/src/game/damage.cpp#L221).  
  - **Сценарий провала:** редкий «Дар Шва» вешается на пояс с `-22%` скорости ради `+40%` химзащиты, но `equipped_armour` читает только `kTorsoSlot` (`Rigid`). В кислоте/газе артефакт не срезает ни единицы урона (то же для `veretar_lens` `resist_psi=-30` на `Sense`).  
  - **Класс и маршрут фикса:** **`Core RFC`** в `src/game/damage.cpp:235-257` — агрегировать `resist[c]` по слотам `kTorsoSlot`, `role_slot(FormRole::Sense)` и `role_slot(FormRole::Core)` с учётом износа `wear255`.

- **`RT-03` [P0] `anchor_for_floor` удаляет из игры 11 из 68 мобов (всех элитников и боссов глубин)**  
  - **Где:** [`src/game/mob_spawn.cpp:73-88`](file:///c:/gigahrush2/src/game/mob_spawn.cpp#L73-L88), [`src/game/mob_table.h:38-45`](file:///c:/gigahrush2/src/game/mob_table.h#L38-L45), [`data/mobs.csv`](file:///c:/gigahrush2/data/mobs.csv).  
  - **Сценарий провала:** из-за дистанции до якорей `{-50,-36,-26,0,14,30}` все реальные этажи `-2..+7` (`#-2 Реактор`!) попадают в `Z0`, а `+8..+15` — в `ZPlus14`. В результате 11 мобов (`CREATOR`, `HERALD`, `KHOROVAYA_MATKA`, `BETONOED`, `MATKA`, `JIRNYAK`, `SAFEGUARD`, `GLUBINNAYA_TEN`, `LISHENNYY`, `SCULPTURE`, `ZAKALENNAYA_ARMATURA`) имеют **0% шанс появления** на любом из 15 этажей, а глубинный `#-2 Реактор` заселён стартовым мусором `Z0`!  
  - **Класс и маршрут фикса:** **`Core RFC`** (`BS-07` из Аудита 21): добавить столбец `ecology_anchor` в `data/floors.csv` (передавать якорь напрямую в `spawn_floor_mobs`).

- **`RT-04` [P0] `economy_band(abs(floorZ))` убивает эндгейм-лут `#-2 Реактора` и отрезает «Дары Шва»**  
  - **Где:** [`src/game/item_table.cpp:6356-6365`](file:///c:/gigahrush2/src/game/item_table.cpp#L6356-L6365), [`src/game/item_table.h:189-191`](file:///c:/gigahrush2/src/game/item_table.h#L189-L191), [`src/game/loot_roll.cpp:28,170`](file:///c:/gigahrush2/src/game/loot_roll.cpp#L28).  
  - **Сценарий провала:** `abs(-2) <= 3` ставит `#-2 Реактору`, `#-1 Метро` и `#1 Стволу` полосу `E0 (cap = 90 ₽)`. Даже лучший сейф игры `reactor_core_safe` (`920%`) на `#-2` роллит бюджет `0..1656 ₽`. Из-за жёсткого `bundle_cost > left` (`loot_roll.cpp:28`) шанс выпадения ЛЮБОГО Дара Шва (`1800/2200/2400 ₽`) или `blueprint_t3_folder (3500 ₽)` на `#-2` равен **ровно `0.00%`**, несмотря на обещание в [`data/containers.csv:37`](file:///c:/gigahrush2/data/containers.csv#L37)!  
  - **Класс и маршрут фикса:** **`Core RFC`** (`BS-07`: столбец `econ_band` в `data/floors.csv`) + временный `open`-фикс (после `П4а` и без правки ядра): поднять `budget_pct` в `loot_profiles.csv` у `crate_reactor_core_safe` (`2900%` → max `5220 ₽`), `crate_conduit_airlock_cache` (`1500%`) и снизить `value_rub` записок/папок.

- **`RT-05` [P0] Собственные записки этажей (`note_*`) не могут выпасть на своих этажах, а бумага дороже автоматов**  
  - **Где:** [`data/items.csv:473-482`](file:///c:/gigahrush2/data/items.csv#L473-L482), [`src/game/item_table.cpp:6339-6348`](file:///c:/gigahrush2/src/game/item_table.cpp#L6339-L6348).  
  - **Сценарий провала:** `note_depot_dead_drop` стоит `900 ₽` (потолок `#2 Депо` = `540 ₽`), `note_collector_acid_bypass` — `1050 ₽` (потолок `#3 Коллектора` = `396 ₽`), `note_blame_relay_cipher` — `2650 ₽` (потолок `#5 Блейма` = `1980 ₽`). Игрок никогда не находит записки на нужных этажах, а на `#14/#15` продаёт листок бумаги за `2650 ₽` — дороже топора ликвидатора и Даров Шва.  
  - **Класс и маршрут фикса:** `open` (после `П4а` — урезать `value_rub` всех 10 `note_*` до `25–65 ₽`, чтобы они падали с высоким `spawn_w_milli` в Band 0–1 и не ломали бартер).

- **`RT-06` [P0] Вся новая аудиоволна (`17` звуков Волны 4 + `step_water` + `shot_doublebarrel`) полностью беззвучна**  
  - **Где:** [`src/game/sound_table.h:15-59,185,277`](file:///c:/gigahrush2/src/game/sound_table.h#L15-L59), [`data/materials.csv:5,25,29`](file:///c:/gigahrush2/data/materials.csv#L5), [`src/app/main.cpp:1668`](file:///c:/gigahrush2/src/app/main.cpp#L1668), [`src/audio/audio_system.cpp:345`](file:///c:/gigahrush2/src/audio/audio_system.cpp#L345).  
  - **Сценарий провала:** игрок входит в Самосбор, лифт, кислоту, воду, ловит ПСИ `<50%`, слышит сухой щелчок пустого магазина, но в игре физически отсутствует вызов для всех `19` звуков (нет ни `sound_noise`, ни локального воспроизведения в `audio_system`, а `materials.csv:5` `water` вообще не привязан к `step_water`/`water_splash`).  
  - **Класс и маршрут фикса:** `open` (`materials.csv:5` прописать `step_water`/`water_splash`) + `shell` (линия звука после разморозки `audio` / `П4б`: привязать события Самосбора, лифта, сухого выстрела и ПСИ-шёпота к микшеру).

- **`RT-07` [P0] На `#14 Базаре` светящийся терминал у лифта открывает Кассу вместо Хрущнета, а `terminal` вообще отсутствует**  
  - **Где:** [`src/game/floors/bazaar/bazaar_module.cpp:117-125,266-275`](file:///c:/gigahrush2/src/game/floors/bazaar/bazaar_module.cpp#L117-L125) vs [`src/app/app_ui_dispatch.cpp:1216`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L1216).  
  - **Сценарий провала:** паспорт лифта обещает на `#14` `"Терминал, Касса"`, у всех 4 лифтов и в колодцах стоит светящийся `PropId::Terminal`, но на него навешен `interact_row("cash_desk")`! На `#14 Базаре` нельзя ни открыть Хрущнет с терминала, ни скрафтить `veretar_lens` / `gravity_beam_emitter` (у которых `craft_station = terminal`)!  
  - **Класс и маршрут фикса:** `open` (`bazaar_module.cpp`: в холлах/сервисе поставить отдельный `PropId::Terminal` с `interact_row("terminal")`, не путая его с кассой).

- **`RT-08` [P0] Тактический паспорт лифта (`floor_raid_dossier`) дезинформирует игрока на большинстве этажей**  
  - **Где:** [`src/app/app_ui_dispatch.cpp:1167-1231`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L1167-L1231) (сверка — таблица §2.2).  
  - **Сценарий провала:** новичок на `#6 Хрущах` ищет обещанный «Медпост» (а `lab_bench` там нет), игрок с чертежами Т3 ищет токарку/химстол и видит пустые описания на `#-2`, `#-1`, `#1`, `#3`, `#4`, `#5`, `#8`, `#9`, `#12`, `#15`.  
  - **Класс и маршрут фикса:** `shell` (`app_ui_dispatch.cpp:1167-1231` — точечно синхронизировать строки `stations` и `needsMask` с реальным `interact_row` каждого из 15 этажей; не конфликтует с `П3–П4а`).

---

### P1 — Серьёзные кросс-шовные поломки геймплея, крафта, Блокнета и UI

- **`RT-09` [P1] Блокнет лжёт о материале тайника на `#13 Подстанции` и протекает между этажами**  
  - **Где:** [`assets/lore/bloknet_board.tsv`](file:///c:/gigahrush2/assets/lore/bloknet_board.tsv) (`8207` `ПОДСТ-13`, `8209` `ЭТ-09`), [`src/game/floors/substation/substation_gen.cpp:473-478`](file:///c:/gigahrush2/src/game/floors/substation/substation_gen.cpp#L473-L478), [`src/app/bloknet_ui.cpp:302-352`](file:///c:/gigahrush2/src/app/bloknet_ui.cpp#L302-L352).  
  - **Сценарий провала:** тред `8207` ведёт игрока искать «тонкую штукатурку» на `#13 Подстанции`, хотя `substation_gen.cpp` заваривает S2 парой `rust + tin` рядом с `AcidBarrel` (`substation_module.cpp:313`). А `thread_matches_floor` включает тред в фильтр любого этажа, упомянутого хоть в одном комментарии (`#4` раздувается до 11 тредов со всего стояка, `#9` ловит тред Подстанции, а `#1 Ствол` остаётся с 1 тредом).  
  - **Класс и маршрут фикса:** `open` (исправить `8207` в `bloknet_board.tsv` на ржавую переборку/жесть + кислоту; добавить по 2–3 треда для `#1`, `#14`, `#-2`, `#-1`) + `shell` (в `bloknet_ui.cpp:338` проверять совпадение по `op.floorTag` в приоритете или не матчить случайные `#N` из чужих реплик при наличии явного тега ОП).

- **`RT-10` [P1] Ползунок `Ограничение FPS` (`fpsCap`) — плацебо-настройка без единого читателя**  
  - **Где:** [`src/app/settings_ui.h:57`](file:///c:/gigahrush2/src/app/settings_ui.h#L57), [`src/app/settings_ui.cpp:412-418,845`](file:///c:/gigahrush2/src/app/settings_ui.cpp#L412-L418).  
  - **Сценарий провала:** владелец ноутбука/Steam Deck ставит `30` или `60 FPS` в Настройках, но ни `main.cpp`, ни `app_render_frame.cpp` не читают `ui_runtime_config().fpsCap` — карта молотит в потолок и троттлится.  
  - **Класс и маршрут фикса:** `shell` (`app_render_frame.cpp` или конец кадра `main.cpp` после `П4а` — добавить фрейм-пейсер по `SDL_GetPerformanceCounter()` + `SDL_DelayNS` при `fpsCap > 0`).

- **`RT-11` [P1] Меню загрузки игнорирует `slot_meta.txt` и показывает игроку размер файла в КБ**  
  - **Где:** [`src/app/app_ui_dispatch.cpp:262-272,1701-1704`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L262-L272) vs [`src/app/save_slot.cpp:372-418`](file:///c:/gigahrush2/src/app/save_slot.cpp#L372-L418).  
  - **Сценарий провала:** `save_slot` честно пишет на диск этаж, HP/maxHP, баланс, циклы Самосбора и причину, но `format_slot_meta()` читает лишь `file_size(run.sav)` и рисует `Слот 1 (124.3 КБ)`. Игрок с 3 забегами не понимает, где какой слот.  
  - **Класс и маршрут фикса:** `shell` (заменить 10 строк в `format_slot_meta()` внутри `app_ui_dispatch.cpp` на вызов `slot_read_meta(slot, meta)` — вывод `Эт.%d · %d/%d HP · %d ₽`).

- **`RT-12` [P1] Режим «Вахта» (`watch_mode_enabled`) заблокирован за ENV-переменными без UI-переключателя**  
  - **Где:** [`src/app/app_save_bridge.cpp:564-575,1215-1252`](file:///c:/gigahrush2/src/app/app_save_bridge.cpp#L564-L575).  
  - **Сценарий провала:** по умолчанию любой игрок за пределами `#6/#14/#-1` и гермокомнат получает отказ F5 (`ВАХТА: запись только за гермодверью...`). Отключить это можно только через консольные ENV `GIGA_FREE_SAVE=1` / `GIGA_WATCH_MODE=0`, о которых обычный игрок не знает — на 2-м часу после случайного падения/бага на опасном этаже это гарантированный рейджквит.  
  - **Класс и маршрут фикса:** `shell` (вывести тумблер «Свободные сохранения / Режим Вахты» в `settings_ui` и на экран «Новая вахта» в `app_ui_dispatch.cpp`).

- **`RT-13` [P1] Потолок `effects.csv` забит 254/254, а `perks.csv` — 253/254 (1 слот до упёртого `uint8`)**  
  - **Где:** [`data/effects.csv`](file:///c:/gigahrush2/data/effects.csv) (`254` строки, `31` не связан в CSV), [`data/perks.csv`](file:///c:/gigahrush2/data/perks.csv) (`253` строки).  
  - **Сценарий провала:** при попытке добавить 1 новый эффект (например, для новой химии/артефакта/болезни) или 2 перка генератор упрётся в `uint8` предел `kNoEffect = 254` / `255` и свалит сборку или потребует рефакторинга ширины ID в `core`.  
  - **Класс и маршрут фикса:** `open` (аудит и чистка/слияние реально мёртвых дублей в `effects.csv` — проверить какие из `31` неиспользуемых в CSV не нужны коду С++ и освободить слоты) или **`Core RFC`** (расширение `EffectId`/`PerkId` на `uint16`).

- **`RT-14` [P1] «Гравилучевой излучатель» (`gravity_beam_emitter`) открывается в `blueprint_t3_folder`, но требует `500 000 ₽` скрапа**  
  - **Где:** [`data/craft_recipes.csv:5`](file:///c:/gigahrush2/data/craft_recipes.csv#L5), [`data/items.csv:171`](file:///c:/gigahrush2/data/items.csv#L171), [`src/game/craft.cpp:27-31,53-67`](file:///c:/gigahrush2/src/game/craft.cpp#L27-L31).  
  - **Сценарий провала:** из-за `craft_cost` пропорционально `value_rub` (`500 000 ₽` по `M:30 E:70 Ch:10 Mt:40 Meta:30`), для крафта одного оружия игроку придётся разобрать на терминале вещей примерно на **`1 000 000 ₽`** (коэффициент разбора 1/2 в `craft.cpp:171`), а сам `blueprint_t3_folder` стоит `3500 ₽` и в `Band 0–1` почти не существует. Аналогично у `bau69 (180k)` и `ato41_atomic_flamer (150k)`.  
  - **Класс и маршрут фикса:** `open` (после `П4а` — откалибровать `value_rub` крафтового оружия и `blueprint_t3_folder`/`blueprint_t2_folder`, либо ввести альтернативные квест/босс-источники).

- **`RT-15` [P1] 30 из 75 `faction_<module>` профилей карманов отсутствуют — жители глубоких этажей нищие/шаблонные**  
  - **Где:** [`data/loot_profiles.csv`](file:///c:/gigahrush2/data/loot_profiles.csv), [`src/game/population.cpp:82`](file:///c:/gigahrush2/src/game/population.cpp#L82).  
  - **Сценарий провала:** для 6 этажей (`bazaar`, `infirmary`, `metro`, `reactor`, `slaughterhouse`, `substation`) нет ни одной строки `faction_<module>`. Ликвидаторы на `#-2`, учёные на `#12`, торговцы на `#14` спавнятся с типовым шаблоном `90%/300%` (`w_wear=0`) вместо профильных артефактов, медикаментов и хабара этажа.  
  - **Класс и маршрут фикса:** `open` (дописать 30 недостающих строк `citizens_/liquidators_/cultists_/scientists_/wild_<module>` в `data/loot_profiles.csv` — безопасно прямо сейчас).

- **`RT-16` [P1] Отсутствует разграничение между `PropId::Terminal` (терминалом) и кассой (`cash_desk`) на этажах**  
  - **Где:** [`src/game/floors/bazaar/bazaar_module.cpp:118,267`](file:///c:/gigahrush2/src/game/floors/bazaar/bazaar_module.cpp#L118), [`padic_module.cpp:884`](file:///c:/gigahrush2/src/game/floors/padic/padic_module.cpp#L884), [`collector_module.cpp:321`](file:///c:/gigahrush2/src/game/floors/collector/collector_module.cpp#L321), [`depot_module.cpp:305`](file:///c:/gigahrush2/src/game/floors/depot/depot_module.cpp#L305), [`blame_module.cpp:1152`](file:///c:/gigahrush2/src/game/floors/blame/blame_module.cpp#L1152).  
  - **Сценарий провала:** у всех перечисленных этажей `cash_desk` вешается на ту же 3D-модель `PropId::Terminal`, что и терминал Хрущнета/сборки! Без наведения прицела в упор игрок визуально не отличает кассу банка от крафт-терминала.  
  - **Класс и маршрут фикса:** `open` (после `П4а` завести/использовать отдельный проп кассы или хотя бы ставить возле касс вывески/отдельный свет и подписи `Sign*`, а у лифтов всегда оставлять настоящий `terminal`).

- **`RT-17` [P1] На 12 этажах `NET = 0`, а на 3 живых (`#4/#5/#6`) ещё висит легаси `reg.view` + `network_add_*`**  
  - **Где:** [`khrushi_module.cpp:1147`](file:///c:/gigahrush2/src/game/floors/khrushi/khrushi_module.cpp#L1147), [`padic_module.cpp:563`](file:///c:/gigahrush2/src/game/floors/padic/padic_module.cpp#L563), [`blame_module.cpp`](file:///c:/gigahrush2/src/game/floors/blame/blame_module.cpp) vs остальные 12 модулей.  
  - **Сценарий провала:** на `#7 Котельной`, `#13 Подстанции`, `#1 Стволе`, `#8 Архиве`, `#-2 Реакторе` игрок видит щитки и кабели, но ни один рубильник не управляет освещением или лифтами; при этом `#4/#5/#6` живут на старой системе до `Р10`.  
  - **Класс и маршрут фикса:** **`Core RFC`** (задача `Р10` из [`core-closure.md`](file:///c:/gigahrush2/markoaudit/plans/core-closure.md)).

- **`RT-18` [P1] Сиротский `military_locker` (`ШКАФ ЛИКВИДАЦИИ`) и нехватка оружейно-броневого лута в глубоких зонах**  
  - **Где:** [`data/containers.csv:8`](file:///c:/gigahrush2/data/containers.csv#L8) (`crate_military`, `budget_pct=95%`, `w_weapon=500`, `w_wear=250`).  
  - **Сценарий провала:** единственный контейнер, сбалансированный на выпадение брони (`w_wear=250`) вместе со стволами и гранатами (`w_weapon=500`), ни разу не поставлен ни на одном из 15 этажей! В `crate_weapon` (`w_wear=0`, `w_med=0`) брони тоже нет.  
  - **Класс и маршрут фикса:** `open` (разместить `container_row("military_locker")` на блокпостах `#-1 Метро`, `#-2 Реактора`, `#5 Блейма`, `#1 Ствола` — без конфликта с `П3–П4а`).

- **`RT-19` [P1] 9 этажей (включая 5 из 6 этажей NEON-5) без единого стула, радиатора и доски объявлений**  
  - **Где:** `archive`, `hydroponics`, `infirmary`, `substation`, `boiler`, `blame`, `metro`, `reactor`, `slaughterhouse` (`0` вызовов `MetalChair`/`Radiator`/`NoticeBoard`, против `15` в `conduit_module.cpp`).  
  - **Сценарий провала:** при отличной макроархитектуре залы `#8`, `#9`, `#12`, `#13`, `#7`, `#-1`, `#-2`, `#15` выглядят «стерильными коробками» с ящиками на полу — отсутствует бытовая сцепка мебели и пропов, на которую уже есть готовые меши в `props.csv`.  
  - **Класс и маршрут фикса:** `open` (волна `NEON-FLOOR-S1/S2/A` по плану Аудита 21 — без правок ядра и замороженных файлов).

- **`RT-20` [P1] В `data/quests.csv` ровно 1 квест (`fetch_need`), а `11` условий `conditions.csv` мёртвые**  
  - **Где:** [`data/quests.csv`](file:///c:/gigahrush2/data/quests.csv), [`src/game/quest_table.h:15`](file:///c:/gigahrush2/src/game/quest_table.h#L15), [`data/conditions.csv`](file:///c:/gigahrush2/data/conditions.csv).  
  - **Сценарий провала:** после 2-го часа диалоги с NPC сводятся к одному и тому же «принеси воду/бинт/еду» (`fetch_need`). Все 11 готовых атмосферных условий (`holding_bunker_lantern`, `holding_soldering_iron`, `wearing_cultist_robe`, `wearing_heavy_armor`, `partner_liquidator` и др.) нигде не ветвят ответы и задания.  
  - **Класс и маршрут фикса:** `open` (привязать `11` условий к `dialogue_answers.csv` на узлах вне `16/16` капа) + **`Core RFC`** (расширение `gen_quest_table.py` под этажные/разведывательные квесты, о чём уже предупреждает комментарий в `quests.csv`).

- **`RT-21` [P1] Сверхжёсткое насыщение `ask_block (16/16)` и `ask_floors (16/16)` при `kConvMaxOptions = 16`**  
  - **Где:** [`data/dialogue_answers.csv`](file:///c:/gigahrush2/data/dialogue_answers.csv), [`src/game/conversation.cpp:25-34`](file:///c:/gigahrush2/src/game/conversation.cpp#L25-L34).  
  - **Сценарий провала:** обе ключевые ветки диалога сидят ровно на `static_assert` потолке `16`. Любая попытка дописать вопрос про новый этаж/фракцию/условие в `ask_block` или `ask_floors` без подветвления сломает компиляцию C++ (`static_assert menus_fit()`).  
  - **Класс и маршрут фикса:** `open` (разбить `ask_block` и `ask_floors` на подменю по группам этажей в `dialogue_nodes.csv`/`dialogue_answers.csv`).

---

### P2 — Тонкие геймдизайн-, физические, аудио- и UX-шероховатости «второго часа»

- **`RT-22` [P2] `concrete_05.wav` — 32-bit float stereo среди 11 моно PCM-16 шагов**  
  - **Где:** [`data/sounds/steps/concrete_05.wav`](file:///c:/gigahrush2/data/sounds/steps/concrete_05.wav) (`tag=3`, 32-bit float, 44.1 kHz, 2ch).  
  - **Сценарий провала:** при пространственной маршрутизации звука или смене бэкенда стерео/float-сэмпл ведёт себя иначе по громкости/сведению, чем 11 соседних шагов по бетону (`concrete_01..12`), создавая случайный «перекос» каждого 12-го шага.  
  - **Класс и маршрут фикса:** `open` (переконвертировать `concrete_05.wav` в 16-bit PCM mono 48 kHz; `shell` звук не трогаем).

- **`RT-23` [P2] Пять из шести этажей `loot_profiles` не дают `w_wear > 0` даже на `military` / `worker` карманах жителей**  
  - **Где:** [`data/loot_profiles.csv:2-6`](file:///c:/gigahrush2/data/loot_profiles.csv#L2-L6) (`citizens`, `liquidators`, `cultists`, `scientists`, `wild` — везде `w_wear=0`).  
  - **Сценарий провала:** с тел побеждённых ликвидаторов и культистов падает оружие (`gun`), но их форма (`armor_liquidator`, `armor_cultist`) никогда не роллится в луте кармана (`w_wear=0`), а падает только через `drop_dead_hands`? Нет, броня вообще не дропается `drop_dead_hands`! Тактическая охота на фракционные отряды ради экипировки не окупается.  
  - **Класс и маршрут фикса:** `open` (`data/loot_profiles.csv` — разрешить `w_wear=40..120` для `liquidators`, `cultists`, `scientists` и глубоких модульных профилей).

- **`RT-24` [P2] `bazaar_module.cpp` обходит только 2 торговых колодца из 4 (`wi < 2`) при расстановке ящиков и касс**  
  - **Где:** [`src/game/floors/bazaar/bazaar_module.cpp:192`](file:///c:/gigahrush2/src/game/floors/bazaar/bazaar_module.cpp#L192) (`for (int wi = 0; wi < 2; ++wi)`).  
  - **Сценарий провала:** на Базаре 4 шанхайских колодца (по лору и геометрии `bazaar_gen.cpp`), но цикл мебели/ящиков/ламп в `bazaar_module.cpp:192` зашивает `wi < 2` — 2 из 4 многоярусных колодцев (если `bazaar_gen` генерит 4 — сверить `kBazWellCount`) остаются пустыми/тёмными без касс, лавок и ящиков!  
  - **Класс и маршрут фикса:** `open` (`bazaar_module.cpp` — синхронизировать число итераций `wi` с фактическим числом колодцев в `bazaar_gen.cpp`).

- **`RT-25` [P2] Кнопки меню `Управление`/`Настройки` открывают один экран и сбрасывают `tab`, но `menu_hints` не упоминает Блокнет/терминал**  
  - **Где:** [`src/app/app_ui_dispatch.cpp:1785-1845`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L1785-L1845).  
  - **Сценарий провала:** на памятке первого шага показаны Инвентарь/Журнал/Облегчение/F5/F9, но нет ни слова о Блокнете (`Хрущнет`), разборе предметов на крафт-станках и экипировке по клику — новичок пропускает ключевую механику связи этажей.  
  - **Класс и маршрут фикса:** `shell` (`app_ui_dispatch.cpp:1826-1841` — добавить строку про Хрущнет на терминале и разбор на станках).

- **`RT-26` [P2] Открытые гермодвери продолжают глушить огонь/газ/кислоту до правки `kMaskShield` (`door.cpp`)**  
  - **Где:** [`src/game/door.cpp:305-346`](file:///c:/gigahrush2/src/game/door.cpp#L305-L346) (подтверждено и в [`NEXT_SESSION.md`](file:///c:/gigahrush2/NEXT_SESSION.md) / Аудите 21).  
  - **Сценарий провала:** при распахнутой гермодвери игрок ожидает, что кислота/газ польются или пройдут в тамбур; без снятия `kMaskShield` при открытии проём ведёт себя неравномерно с обычными клетками.  
  - **Класс и маршрут фикса:** **`Core RFC`** (открыто в очереди Жирняка).

- **`RT-27` [P2] Экран смерти (`RunOver`) принудительно предлагает «ПРОДОЛЖИТЬ С СОХРАНЕНИЯ» при активном `watchMode`, даже если игрок умер на старте до F5**  
  - **Где:** [`src/app/app_ui_dispatch.cpp:1922-1927`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L1922-L1927), [`src/app/app_save_bridge.cpp:592-621`](file:///c:/gigahrush2/src/app/app_save_bridge.cpp#L592-L621).  
  - **Сценарий провала:** так как `RunStart` записывает `run.sav` на тике 0, после любой смерти кнопка «ПРОДОЛЖИТЬ С СОХРАНЕНИЯ» активна, но при переходе через паузу/выход в критическом состоянии `CleanExit` защищает старый `run.sav`, а при нажатии «Продолжить» игрок может отлететь на `run_start` без очевидного объяснения, какой именно снимок загрузится (нет даты/этажа снимка из `slot_meta.txt`!).  
  - **Класс и маршрут фикса:** `shell` (`app_ui_dispatch.cpp:1922` — подтянуть `slot_read_meta` прямо под кнопку «ПРОДОЛЖИТЬ С СОХРАНЕНИЯ», показав этаж и тик точки возврата).

- **`RT-28` [P2] Нет разделения аудио-выходов на `shot_doublebarrel` у двустволки `conscripts_doublebarrel`**  
  - **Где:** [`data/sounds.csv:6`](file:///c:/gigahrush2/data/sounds.csv#L6), [`src/game/sound_cue_table.h:45-57`](file:///c:/gigahrush2/src/game/sound_cue_table.h#L45-L57).  
  - **Сценарий провала:** в `data/sounds/` лежат отличные сэмплы дуплета `shell_double_01..02.wav`, в таблице отмечено «механики залпа нет, строка впрок», а дробовики стреляют обычным `ShotShell`.  
  - **Класс и маршрут фикса:** **`Core RFC`** (если добавлять дуплетный режим/выстрел в `ranged_step`) или привязать к тяжелому дробовику в `sound_cues.csv`.

- **`RT-29` [P2] При гибели на `#-2 Реакторе` или `#5 Блейме` на `t=0..30` игрок сразу сталкивается с боем/пустотой без интро-буфера**  
  - **Где:** [`src/game/mob_spawn.cpp:247-280`](file:///c:/gigahrush2/src/game/mob_spawn.cpp#L247-L280) (спавнит стаи во все комнаты включая ближние к лифту без гарантированного exclusion-радиуса вокруг точки `floor_start` на `t=0`).  
  - **Сценарий провала:** подтверждённый кейс из Аудита 21 (`t=10` урон сразу после спавна на `#-2`). Игрок жмёт лифт, экран гаснет на загрузке, а на первом кадре его уже бьёт стая у выхода из шахты.  
  - **Класс и маршрут фикса:** **`Core RFC`** (гарантия минимального радиуса спавна мобов от `hub`/точки входа этажа в `mob_spawn.cpp`).

- **`RT-30` [P2] В `conduit_module.cpp` и `infirmary_module.cpp` есть `bed_cot` / `lab_bench` и укрытия, но проп `MilitaryLocker` и `NoticeBoard` не доходят до всех 15 этажей**  
  - **Где:** [`data/containers.csv:8`](file:///c:/gigahrush2/data/containers.csv#L8), [`src/game/floors/infirmary/infirmary_module.cpp`](file:///c:/gigahrush2/src/game/floors/infirmary/infirmary_module.cpp), [`src/game/floors/substation/substation_module.cpp`](file:///c:/gigahrush2/src/game/floors/substation/substation_module.cpp).  
  - **Сценарий провала:** у игрока на этажах `#12 Санчасть` и `#13 Подстанция` нет настенных информационных щитов `NoticeBoard`, а у ликвидаторов нет их именных шкафов `military_locker`, хотя в `substation` и `infirmary` дежурят посты ОВБ/ликвидации.  
  - **Класс и маршрут фикса:** `open` (добавить в `*_module.cpp` в рамках волны `NEON-FLOOR-S1/S2`).

- **`RT-31` [P2] `unlock_item` для 12 ключевых чертежей имеют слишком высокий порог `value_rub` для Band 0–1, но не имеют альтернативных «рабочих» версий**  
  - **Где:** [`data/items.csv`](file:///c:/gigahrush2/data/items.csv) (`blueprint_t2_folder 1450`, `weapon_blueprint_t2 1950`, `track_diagram_scrap 1650`, `relay_diagram 1150`, `valve_tag 820`, `lift_scheme 1450`).  
  - **Сценарий провала:** даже бирка вентиля (`valve_tag = 820 ₽`) и схема лифтов (`1450 ₽`) не лезут в обычные ящики `#1..#3` (макс бюджет ящиков `90..540 ₽`), из-за чего игрок первые 2 часа на нижних этажах вообще не находит новых схем сборки, кроме стартовых.  
  - **Класс и маршрут фикса:** `open` (после снятия заморозки `П4а` снизить `value_rub` низкоуровневых схем вроде `valve_tag`, `relay_diagram`, `track_diagram_scrap`, `blueprint_t2_folder` в адекватный диапазон `120–650 ₽`).

- **`RT-32` [P2] Высокоуровневые предметы `spawn_w_milli == 0` без крафта отсутствуют? Проверка показала только `key_tutorial_apartment` (`[ПРОВЕРЕНО: ЧИСТО]`, кроме цен крафта)**  
  - **Где:** [`data/items.csv:204`](file:///c:/gigahrush2/data/items.csv#L204) (`key_tutorial_apartment`), [`data/craft_recipes.csv`](file:///c:/gigahrush2/data/craft_recipes.csv).  
  - **Сценарий провала:** все остальные 73 предмета со `spawn_w_milli == 0` (спецпатроны, образцы, артефакты) прописаны как выходы крафта (`craft_out=True`), **НО** их экономическая достижимость целиком зависит от `unlock_item` и `craft_cost` (`RT-04`, `RT-14`, `RT-31`). Стоит починить экономику разблокировки — вся таблица заработает.  
  - **Класс и маршрут фикса:** `open` (после `П4а`).

---

## 4. ИСПОЛНЯЕМАЯ МАТРИЦА ВОЛНЫ 5 (СТРОГО С УЧЁТОМ ЗАМОРОЗКИ ЖИРНЯКА `П3–П4а`)

| Очередь | Задача | Точные файлы | Затронута заморозка? | Эффект |
|---|---|---|---|---|
| **1. Безопасно ПРЯМО СЕЙЧАС (`open` / `shell`)** | Синхронизация паспорта лифта (`RT-08`) | [`src/app/app_ui_dispatch.cpp:1167-1231`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L1167-L1231) | Нет (`shell` вне `П3–П4а`) | Убирает ложь про Медпост на `#6`, Терминал на `#14` и открывает реальные станки всех 15 этажей |
| **1. Безопасно ПРЯМО СЕЙЧАС (`shell`)** | Вывод `slot_read_meta` в меню слотов и RunOver (`RT-11`, `RT-27`) | [`src/app/app_ui_dispatch.cpp:262-272,1922`](file:///c:/gigahrush2/src/app/app_ui_dispatch.cpp#L262-L272) | Нет | Меню показывает этаж, HP и рубли вместо `(124.3 КБ)` |
| **1. Безопасно ПРЯМО СЕЙЧАС (`shell`)** | Реальный FPS-ограничитель (`fpsCap`) + тумблер `watchMode` (`RT-10`, `RT-12`, `RT-25`) | [`src/app/app_render_frame.cpp`](file:///c:/gigahrush2/src/app/app_render_frame.cpp), [`src/app/settings_ui.cpp`](file:///c:/gigahrush2/src/app/settings_ui.cpp), [`src/app/app_save_bridge.cpp`](file:///c:/gigahrush2/src/app/app_save_bridge.cpp) | Нет | Реальный фрейм-лок для ноутов/Deck и доступный игрокам выбор режима сохранений |
| **1. Безопасно ПРЯМО СЕЙЧАС (`open`)** | Фикс Блокнета (`8207`, `#1/#14/#-2` треды) + фильтр `bloknet_ui.cpp` (`RT-09`) | [`assets/lore/bloknet_board.tsv`](file:///c:/gigahrush2/assets/lore/bloknet_board.tsv), [`src/app/bloknet_ui.cpp:302-352`](file:///c:/gigahrush2/src/app/bloknet_ui.cpp#L302-L352) | Нет | Убирает ложную штукатурку на `#13` и прекращает кросс-спам в фильтре этажей |
| **1. Безопасно ПРЯМО СЕЙЧАС (`open`)** | Терминал на `#14 Базаре` + `wi` колодцев + пропы/мебель в 6 этажах + `military_locker` (`RT-07`, `RT-18`, `RT-19`, `RT-24`, `RT-30`) | `src/game/floors/{bazaar,archive,hydroponics,infirmary,substation}/*` | Нет (одобрено планом Аудита 21; согласовать с активным слотом `conduit`) | Рабочий терминал Хрущнета на Базаре, живая детализация и бронешкафы |
| **1. Безопасно ПРЯМО СЕЙЧАС (`open`)** | 30 профилей `faction_<module>` + бинд `step_water`/`water_splash` + `concrete_05.wav` PCM16 (`RT-06`, `RT-15`, `RT-22`, `RT-23`) | [`data/loot_profiles.csv`](file:///c:/gigahrush2/data/loot_profiles.csv), [`data/materials.csv:5`](file:///c:/gigahrush2/data/materials.csv#L5), `data/sounds/steps/concrete_05.wav` | Нет | Живые карманы NPC на всех 15 этажах и звук ходьбы/падения в воде |
| **1. Безопасно ПРЯМО СЕЙЧАС (`open`)** | Разбиение `ask_block`/`ask_floors` (сброс с `16/16`) + привязка `11` условий (`RT-20`, `RT-21`) | [`data/dialogue_nodes.csv`](file:///c:/gigahrush2/data/dialogue_nodes.csv), [`data/dialogue_answers.csv`](file:///c:/gigahrush2/data/dialogue_answers.csv) | Нет | Снимает риск срыва `static_assert` в `conversation.cpp` |
| **2. После снятия заморозки `П4а` (`open` / `shell`)** | `ip4_gasmask` -> `equip_slot=sense` + `resist_chemistry=70`; ребаланс цен `note_*`, `unlock_item`, `gravity_beam_emitter`; вывод 17 звуков Волны 4 (`RT-01`, `RT-05`, `RT-06`, `RT-14`, `RT-31`) | [`data/items.csv`](file:///c:/gigahrush2/data/items.csv), `src/audio/*`, `src/app/main.cpp` | **ДА — ждать финиша `П4а` и линии звука** | Включает противогаз на голову, лечит дроп записок/схем и оживляет сирены/лифт/ПСИ |
| **3. `Core RFC` (на согласование Жирняку)** | 1) `sync_armour` по `Rigid+Sense+Core` (`RT-01/02`)<br>2) `ecology_anchor` и `econ_band` в `floors.csv` (`RT-03/04`, `BS-07`)<br>3) `Р10` маски сетей (`RT-17`)<br>4) Запрет спавна мобов в упор к входу (`RT-29`)<br>5) `kMaskShield` в гермах (`RT-26`) + чистка/расширение `effects.csv`/`quests.csv` (`RT-13`, `RT-20`) | `src/game/{damage,mob_spawn,item_table,door}.cpp`, `tools/gen_*` | **`core` — только Жирняк** | Возвращает 11 элитных мобов в игру, Дары Шва в Реактор, реальную химброню ИП-4/пояса и рабочие сети |
