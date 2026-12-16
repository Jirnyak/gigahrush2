# NEON-34: Глубокий рентген, хирургия и Steam-апгрейд 6 старых этажей (Пачка 1)

**Область (Disjoint File Scope):**
- `src/game/floors/khrushi/{khrushi.h,khrushi_gen.cpp,khrushi_module.cpp}`
- `src/game/floors/conduit/{conduit.h,conduit_gen.cpp,conduit_module.cpp}`
- `src/game/floors/depot/{depot.h,depot_gen.cpp,depot_module.cpp}`
- `src/game/floors/collector/{collector.h,collector_gen.cpp,collector_module.cpp}`
- `src/game/floors/archive/{archive.h,archive_gen.cpp,archive_module.cpp}`
- `src/game/floors/hydroponics/{hydroponics.h,hydroponics_gen.cpp,hydroponics_module.cpp}`

**Стенд верификации:** Windows 11, MSVC 19.44 (`cl.exe /nologo /Zs /O2 /Ob2 /DNDEBUG -std:c++latest /W4 /WX /permissive- /wd4100 /GR- /arch:AVX2 /utf-8 /Zc:__cplusplus` с точными `DEFINES`/`INCLUDES` и `GIGA_FLOOR_SELF_*` из `build-win/build.ninja`), Python-аудиторы инвариантов и 3D-перекрытий комнат, CMake-гейты (`check_ladder.cmake`, `check_core_lock.cmake`, `check_source_rules.cmake`).

---

## 1. Сводная матрица ДО → ПОСЛЕ по всем 6 этажам

| Этаж | `GenVersion` ДО → ПОСЛЕ | Перекрытия `room_declare` ДО → ПОСЛЕ | Мин. дист. не-гермо комнаты от хаба ДО → ПОСЛЕ | Немые ящики ДО → ПОСЛЕ | Подключённые профили `NEON-21` | Ключевые устранённые P0-дефекты |
|---|---|---|---|---|---|---|
| `#6 khrushi` | `11 → 12` | `0 → 0` | мирные жильцы (`Wild=0`) | `0 → 0` | `khrushi_courtyard_cache`, `khrushi_basement_stash` | Перепутанные оси `b.axis` подоконников и карнизов на всех домах; ~55 дублей ламп `emergency_red_plafon` в одной клетке с ДРЛ подъездов; 16 `StreetLamp` на асфальте; бюджет комнатных ламп `175 → 80`; живая советская сцена у лифта |
| `#1 conduit` | `7 → 8` | `0 → 0` | `3 → 9` | `0 → 0` | `conduit_caisson_stash`, `conduit_airlock_cache`, `conduit_liquidator_drop` | 8 не-гермо комнат в 3 кл. от лифтов; 32 мёртвые лампы на высоте 56 м (`z=28`) + маяки на 58 м (`z=29`); 2 мёртвые лампы ОВБ на пустом `z=12`; висячие полки `z=3,wz=7` над дренажем; мёртвая запись в `z=1`; слепой `SignLiftShaft` (`face=2→3`); телеграф тайника S1 (`glass` щель + свет + `Crowbar`); бюджет `280 → 155` |
| `#2 depot` | `11 → 12` | `2 → 0` | `15 → 15` | `0 → 0` | `depot_tool_bay`, `depot_fuel_crib`, `depot_freight_car` | Фейковая химия: кислота в ямах наливалась на `water` и жрала стенки `dirty_concrete`/`wood`/`rust` на тике 0 → изолированные `asphalt`-отстойники; 2 перекрытия `sanblock ↔ naveA`; сдвиг координат `kDpS2Candidates`; `Sink` без интерактора; 8 мёртвых ламп кранов + 18 мёртвых на `z=3`; щитки/вентили внутри ямы на `z=2` |
| `#3 collector` | `7 → 8` | `0 → 0` | `19 → 19` | `1 → 0` | `collector_sump`, `collector_diver_cache`, `collector_acid_locker` | Немой `WoodBox` без `attach_crate` в `kind==3`; фейковая химия кислоты в 4 тупиках (стенки `dirty_concrete` и рампы `tread`/`dirty_concrete` жрались на тике 0) + `rust`-поддон под кислотным чаном + пролив кислоты `crackedVat` в воду/бетон → `asphalt`/`plastic`; мёртвые лампы ротонды (`z=10→12`) и S2 (`z=11→12`) |
| `#8 archive` | `7 → 8` | `5 → 0` | `2 → 10` | `0 → 0` | `archive_vault`, `archive_tape_rack`, `archive_cryo_case`, `archive_sysop_desk` | 5 перекрытий комнат (включая `cryo_1` внутри `kArAquaEast`, тройное `zone_4↔wc↔s1_cand_2`, `zone_0↔chief`); 8 не-гермо фойе в `dist=2` от хабов; 0 ДРЛ/кварца в ВЦ ЭВМ и крио-дворах; 6 пропов мебели/станций без `attach_prop_interact`; `SignLiftShaft` `face=2→3`; бюджет `264 → 165` |
| `#9 hydroponics` | `6 → 7` | `0 → 0` | `3 → 8` | `0 → 0` | `hydro_seed_vault`, `hydro_sanitary_lock`, `hydro_nii_bench` | Причина смерти за 2–5 с на спавне (`NEON-20`): 8 не-гермо комнат (`Wild` вес 4/11) в 3 кл. от лифтов → перенесены на `dist >= 8`; труба орошения `z=3,wz=0` заливала кабину лифта `(16,16)` → уложена заподлицо в `z=2,wz=7` вне хаба; рассинхрон химии кислоты в `acidDome` (кислота лилась на `ceramic_tile`); полная тьма на восточных хабах `(80,16)/(80,80)` и коридоре `x=80` (потолок `z=17`, лампы висели в пустоте `z=10`); 12 мёртвых натриевых ламп куполов (`z=15→17`); висячее стекло `z=16`; `SignLiftShaft` `face=2→3`; бюджет `288 → 165` |

---

## 2. Детальный разбор по каждому этажу

### 2.1. `#6 khrushi` — Лицо игры в Steam (`khrushi.h`, `khrushi_gen.cpp`, `khrushi_module.cpp`)

**Что вскрыто:**
1. **[P0 Геометрия фасадов]** В `khrushi_gen.cpp:613-619`, `641-645` и `686-690` были инвертированы оси `b.axis` / `!b.axis` при штамповке подоконников, продольных карнизов крыши и торцевых карнизов (плюс несимметричная маска `0x0000808080808080ull`). В результате на каждой хрущёвке подоконники и карнизы сдвигались ВДОЛЬ стены поперёк окон и врезались в дверные проёмы подъездов, вместо того чтобы выступать наружу от фасада.
2. **[P0 Свет и `light_grid`]** В каждом подъезде висели ДВЕ лампы в одной и той же макроклетке `(e.x, e.y, 4)`: `drl_fluorescent` (`khrushi_module.cpp:1270`) и дублирующий `emergency_red_plafon` (`khrushi_module.cpp:1718`), создавая ~45–55 паразитных источников. Кроме того, строки `1471-1494` ставили 16 подвесных `PropId::StreetLamp` (`GpuHandoff`) прямо на асфальт (`place_prop_standing` на `kKhrushiSlabZ`), а потолок комнатных ламп составлял `175u` — суммарно ~430+ ламп на этаж.
3. **[P1 Контент `NEON-21` и 1-й кадр]** Новые тематические контейнеры `khrushi_courtyard_cache` и `khrushi_basement_stash` не использовались вообще. У лифтового хаба `(16,16)` стояли только станки и ящики без советских дворовых ориентиров (скамьи, питьевого фонтанчика, доски объявлений).

**Что исправлено и улучшено:**
- `khrushi.h:29`: поднят `kKhrushiGenVersion` `11 → 12`.
- `khrushi_gen.cpp:611-620, 637-646, 682-691`: исправлены оси и маски (`0x0080808080808000ull`, `kEdgeX0`/`kEdgeX7`, `kEdgeY0`/`kEdgeY7`) — подоконники и карнизы всех зданий теперь строго снаружи фасада и не перекрывают входы.
- `khrushi_module.cpp`:
  - Удалён дубль `emergency_red_plafon` в клетке ДРЛ подъезда (~50 ламп) и 16 лежащих на асфальте `StreetLamp`; `kKhMaxRoomLamps` сбалансирован `175u → 80u` с сохранением тёплых окон нижних этажей и контрастных маяков хабов.
  - Красный аварийный плафон оставлен эксклюзивным телеграфом тайников-пеналов S1 во дворах (`1523`).
  - Подключены `khrushi_courtyard_cache` (дворовые углы `yard_corner`, не-лифтовые узлы, тайники-пеналы S1, часть дворовых `SupplyCrate`) и `khrushi_basement_stash` (ящики у пеналов/дворовых коллекторов с топливом и 1-го этажа кладовок жилых домов `rboxes[0].z <= kKhrushiGroundCoord`).
  - У каждого из 4 лифтовых хабов добавлена живая советская микро-сцена 1-го кадра: `Bench` (`bench`), `DrinkingFountain` (`drinking_fountain`) и настенная `NoticeBoard` на угловом столбе.

---

### 2.2. `#1 conduit` — Ствол Самосбора (`conduit.h`, `conduit_gen.cpp`, `conduit_module.cpp`)

**Что вскрыто:**
1. **[P0 Безопасность спавна]** В `conduit_gen.cpp:948-949` 8 не-герметичных зон `vCaisson` объявлялись в `dist = 3` от 4 лифтов при агрессивном `FloorSpec` (`{1, 5, 2, 1, 2}`).
2. **[P0 Стратосферный свет и промахи]** 32 прожектора рукавов (`conduit_module.cpp:170-185`) висели на `z=28` (56 м высоты) и 4 маяка хабов на `z=29` (58 м) при радиусе ламп 10.5–22 м — свет вообще не доходил до пола (`z=3`). Лампы 2 постов ОВБ (`conduit_module.cpp:400`) вешались на `z=12`, где над постами `{36,56}`/`{100,56}` пустой воздух (молчаливый провал). `kCnMaxLights = 280u`.
3. **[P1 Геометрия и телеграф S1]** `cn_stamp_drain_ramps` (`253-260`) оставлял висящие в воздухе полки `z=3, wz=7` вдоль раструбов дренажа; `cn_stamp_pipe_labyrinth:588-591` делал мёртвую запись в уже сплошной `z=1`; `SignLiftShaft` (`122`) смотрел `face=2u` (`+Y`) внутрь шахты; гипсовый тайник `kCnPlasterStash` был полностью глухим без визуального телеграфа.

**Что исправлено и улучшено:**
- `conduit.h:27`: поднят `kConduitGenVersion` `7 → 8`.
- `conduit_gen.cpp`:
  - Висячие полки дренажа заменены на защитные бортики-перила `z=3, wz=0..2` (`kCnRailN`/`kCnRailS`).
  - Удалена мёртвая запись в `z=1`.
  - Над выходом из каждого из 4 лифтовых хабов (`hx+4, hy`) и над обоими постами ОВБ (`{36,56}`, `{100,56}`) добавлены несущие балки-порталы на рабочей высоте `z=7`.
  - В южной стене `kCnPlasterStash` (`y=18, x=61, z=4`) сделана смотровая стеклянная щель (`wz=2..3`, `m.glass`).
  - 8 прилифтовых не-герметичных `hub_caisson` перенесены в безопасные зоны (`dist >= 9` от любого лифта, 0 перекрытий).
- `conduit_module.cpp`:
  - `kCnMaxLights` сжат `280u → 155u`; убраны 32 стратосферные лампы `z=28`; маяки хабов и лампы постов ОВБ перенесены на рабочие порталы `z=7`.
  - Исправлен `SignLiftShaft` (`face = 2u → 3u`).
  - Внутрь `kCnPlasterStash` повешен тёплый `duty_lantern` (`61, 20, 7`), а снаружи у трещины положен `PropId::Crowbar` (`61, 17, 2`).

---

### 2.3. `#2 depot` — Подземное депо (`depot.h`, `depot_gen.cpp`, `depot_module.cpp`)

**Что вскрыто:**
1. **[P0 Фейковая химия кислоты]** `depot_gen.cpp:976-987` заливал кислоту `acid` (`z=2, sz=3..4`) прямо поверх воды (`cWater` разбавляет кислоту за 8 с по `transitions.csv:151`), вплотную к стенкам `dirty_concrete` (крошится за 4.3 с), деревянным шпалам `wood` (3.5 с) и ржавым перемычкам `rust` (1.8 с).
2. **[P0 Перекрытия `room_declare`]** Обе комнаты санузлов `sanblock_48` (`51, 41, 3×3`) и `sanblock_112` (`51, 105, 3×3`) полностью сидели внутри `naveBoxes[0]` (`0, ny-13, 128×11`).
3. **[P1 Координаты S2, свет, интерактор и фикстуры]** `kDpS2Candidates` (`{64,16}, {0,80}, ...`) были сдвинуты на `+1` от `kS2Candidates` в `depot_gen.cpp` (`{63,16}, {127,80}, ...`), и камеры S2 стояли без света и без телеграфа кислоты; `Sink` в санблоках не имел `interact_row("sink")`; 8 аварийных ламп кранов вешались на пустой `cx` вместо балки `cx-1`; 18 попыток ламп на `z=3` вдоль путей проваливались в воздух; `WaterValve`/`ElectricalShield` вешались в `z=2` внутрь смотровой ямы.

**Что исправлено и улучшено:**
- `depot.h:27`: поднят `kDepotGenVersion` `11 → 12`.
- `depot_gen.cpp`:
  - Кислотные карманы смотровых ям изолированы кислотостойким `mats().asphalt` по дну (`z=0, wz=7`), боковым стенкам (`ty±1, z=1..2`) и торцевым переборкам от воды (`xm==19, 29`); из них исключены `wood`/`rust` и `cWater`, заливается чистая `cAcid`.
  - `naveBoxes[0]` разрезан на 3 непересекающихся бокса вокруг `sanBox` (`0` перекрытий `room_declare`).
- `depot_module.cpp`:
  - `kDpS2Candidates` синхронизированы с `depot_gen.cpp`; в S2 поставлены `depot_fuel_crib`, аварийный `emergency_red_plafon` (`z=7`) и внешний телеграф `AcidCanister` (`cx, cy+5`).
  - В санблоках подключён `interact_row("sink")`.
  - Исправлены 8 аварийных ламп на кранах (`cx → cx-1`), удалены 18 мёртвых попыток на `z=3`, `WaterValve`/`ElectricalShield` перенесены на кирпичные опоры `z=4` (`pilX = 48 + (ti & 1)*64, ty±2`).

---

### 2.4. `#3 collector` — Затопленный коллектор (`collector.h`, `collector_gen.cpp`, `collector_module.cpp`)

**Что вскрыто:**
1. **[P0 Немой ящик]** В `collector_module.cpp:496-509` (`kind == 3`) `PropId::WoodBox` спавнился без `attach_crate`.
2. **[P0 Фейковая химия кислоты]** В 4 кислотных тупиках `kAcidDeadEnds` боковые стенки `z=1..2` были из `dirty_concrete` (4.3 с), а рампы выхода внутри тупика (`575-578`) — из `tread`/`dirty_concrete`, разъедаемых кислотой на тике 0. Поддоны под кислотными чанами (`880-884`) были из `rust` (1.8 с), а `crackedVat` (`1181-1185`) проливал кислоту прямо в воду/бетон канала на `z=2`.
3. **[P0 Пропущены 3 контейнера `NEON-21` и мёртвые лампы]** `collector_sump`, `collector_diver_cache` и `collector_acid_locker` не использовались. Лампа ротонды (`303`) целилась в пустой `z=10`, а красный плафон тайника S2 (`845`) целился в пустой `z=11` вместо настила `z=12`.

**Что исправлено и улучшено:**
- `collector.h:27`: поднят `kCollectorGenVersion` `7 → 8`.
- `collector_gen.cpp`:
  - Стенки всех 4 кислотных тупиков (`z=1..2`, кольцо `±4`) облицованы кислотостойким `mats().asphalt`; рампы внутри кислотных тупиков строятся из `mats().plastic` (ступени) + `mats().asphalt` (основание).
  - `stamp_vat_drip_tray` для кислотных чанов использует `mats().asphalt`; при кислотном `crackedVat` лужа кислоты скапливается на кислотостойком поддоне `z=12, sz=0..1` (меньше `put_atom` и 0 разъедания бетона/воды; топливный `crackedVat` сохраняет плёнку на воде `z=2`).
- `collector_module.cpp`:
  - Исправлен немой `WoodBox` в `kind == 3` → подключён `collector_sump`.
  - Подключены все 3 профиля `NEON-21`: `collector_sump` (отстойники `kind==4`, `kind==3`, вдоль каналов), `collector_diver_cache` (тайники S2 за протравливаемой решёткой и ротонда `kind==1`), `collector_acid_locker` (гермошлюзы `herm`, помосты у кислотных чанов и вдоль каналов).
  - Исправлены высоты ламп ротонды (`bcx-2, bcy-2, 12`) и телеграфа S2 (`z=11 → 12`).

---

### 2.5. `#8 archive` — Машзал ЕС-ЭВМ и Спецархив (`archive.h`, `archive_gen.cpp`, `archive_module.cpp`)

**Что вскрыто:**
1. **[P0 5 перекрытий `room_declare` и спавн у лифтов]** `cryo_1` (`{100,100,104,104}`) физически врезался внутрь восточного аквариума ЭВМ `kArAquaEast` (`{88,72,118,104}`); тройное перекрытие `zone_4 ↔ wc ↔ s1_cand_2`; перекрытие `zone_0 ↔ chief`; 8 не-герметичных `foyerW/E` находились в `dist=2` от лифтов.
2. **[P0 Пропущены 4 контейнера `NEON-21` и плоский свет ВЦ]** Не использовались `archive_vault`, `archive_tape_rack`, `archive_cryo_case`, `archive_sysop_desk`. В машзалах ЕС-ЭВМ и крио-дворах отсутствовали холодные `drl_fluorescent` и `quartz_uv_lamp` (только янтарный `duty_lantern`); `kArMaxLights = 264u`.
3. **[P1 Интеракторы и знаки]** 6 пропов мебели/станций в фойе (`185-218`) и кабинете начальника (`728-733`) не имели `attach_prop_interact`; `SignLiftShaft` (`135`) смотрел `face=2u` внутрь шахты.

**Что исправлено и улучшено:**
- `archive.h:27`: поднят `kArchiveGenVersion` `7 → 8`.
- `archive_gen.cpp`:
  - `kArCryoYards[1]` вынесен из аквариума на `{100, 106, 104, 110}`; `zone_4` сдвинут на `{42, 106}`, `s1_cand_2` на `{22, 106, 27, 110}`, `chief` на `(57, 30, 6×5)` (освобождено место от стеллажей) → **0 перекрытий `room_declare`**!
  - 8 прилифтовых `foyerW/E` перенесены в 4 безопасные зоны на `dist >= 10` от хабов.
- `archive_module.cpp`:
  - Подключены все 4 профиля `NEON-21`: `archive_vault` (тайник S1 и подпольные S3), `archive_tape_rack` (оба аквариума ЭВМ и подпольные S3), `archive_cryo_case` (все 4 крио-двора и S1), `archive_sysop_desk` (кабинет начальника, читальные залы, аквариум ЭВМ и предбанник S1).
  - В аквариумах ЕС-ЭВМ установлен холодный ртутный свет `drl_fluorescent`, в 4 крио-дворах — ледяной `quartz_uv_lamp`; `kArMaxLights` сжат `264u → 165u` с шагом сетки каньона `% 3`.
  - Подключены `attach_prop_interact` для `Sofa`, `LabBench`, `BedCot`, `Bench`, `KitchenTable`; `SignLiftShaft` развёрнут наружу (`face=3u`).

---

### 2.6. `#9 hydroponics` — Био-оранжерея (`hydroponics.h`, `hydroponics_gen.cpp`, `hydroponics_module.cpp`)

**Что вскрыто:**
1. **[P0 Смерть на спавне за 2–5 с — баг `NEON-20`!]** `kHydroponicsRules` имеет веса фракций `{3, 2, 1, 4, 1}` (36% враждебных `Wild`), а `hydroponics_gen.cpp:868-869` объявлял 8 открытых не-герметичных комнат `vGallery` в `dist = 3` (6 м) от дверей всех 4 лифтов! Более того, `hp_stamp_irrigation_pipes` (`607`) заливал сплошной пластиковый порог `z=3, wz=0` прямо внутри кабины лифта `(16,16)` и на выходе из всех 4 хабов.
2. **[P0 Полная тьма на восточных хабах и в куполах]** В `hydroponics_gen.cpp:301` полоса `x ∈ [74, 86]` имеет потолок `roofZ = 17`, но `hp_place_hubs_and_galleries:97-105` и `hp_place_service_and_secret_s1:575` вешали все лампы на пустой `cz = 10`, оставляя хабы `(80,16)`, `(80,80)` и весь восточный коридор в полной темноте. А в куполах 12 периметральных натриевых прожекторов (`260-271`) вешались на пустой `cz = 15` при `domeZ = 17` (`edgeDist = 3`).
3. **[P0 Рассинхрон химии кислоты и висячее стекло]** `hp_stamp_terraces_and_catwalks` клал кислотостойкие `asphalt`/`plastic` только при `x > midX && y > midY`, тогда как `hydroponics_apply_rules` в `acidDome` лил кислоту при `x > midX` (включая `y < midY` на уязвимый `ceramic_tile`!) без торцевых заглушек. На `z=16` (`635-638`) висели неподпёртые столбики стекла.

**Что исправлено и улучшено:**
- `hydroponics.h:27`: поднят `kHydroponicsGenVersion` `6 → 7`.
- `hydroponics_gen.cpp`:
  - 8 прилифтовых не-герметичных `hub_galW/E` перенесены в безопасные галереи на `dist >= 8` от любого лифтового хаба (`0` перекрытий, безопасный спавн!).
  - `hp_stamp_irrigation_pipes` обходит зону хаба (`±2`) и укладывает 2-субвоксельную пластиковую направляющую заподлицо в пол `z=2, wz=7`.
  - `hp_stamp_terraces_and_catwalks` синхронизирован с `acidDome` (`number, seed`) и облицовывает ВСЕ кислотные желоба `asphalt` + бортики/торцы `plastic` (`0` разъедания керамики/почвы на тике 0).
  - Удалены висячие столбики стекла на `z=16`.
- `hydroponics_module.cpp`:
  - `kHpMaxLights` сжат `288u → 165u`.
  - Вычислен реальный `hubCeilZ = (hx >= 74 && hx <= 86) ? 17 : 10` для хабов, маяков орошения и восточного коридора `x=80` — восточные хабы и магистрали теперь реально освещены.
  - 12 периметральных натриевых ламп куполов подняты с пустого `z=15` на реальный свод `z=17`; сетка УФ-ламп куполов оптимизирована (5 контрастных точек на купол вместо 9).
  - `SignLiftShaft` развёрнут наружу (`face=3u`); терминалам отдыха `brTerm` добавлен `light_row("terminal")`.

---

## 3. Протокол верификации

1. **MSVC `/Zs /W4 /WX` (точные `DEFINES`/`FLAGS`/`INCLUDES` из `build-win/build.ninja`):**
   - `khrushi/khrushi_gen.cpp` — **PASS**
   - `khrushi/khrushi_module.cpp` — **PASS**
   - `conduit/conduit_gen.cpp` — **PASS**
   - `conduit/conduit_module.cpp` — **PASS**
   - `depot/depot_gen.cpp` — **PASS**
   - `depot/depot_module.cpp` — **PASS**
   - `collector/collector_gen.cpp` — **PASS**
   - `collector/collector_module.cpp` — **PASS**
   - `archive/archive_gen.cpp` — **PASS**
   - `archive/archive_module.cpp` — **PASS**
   - `hydroponics/hydroponics_gen.cpp` — **PASS**
   - `hydroponics/hydroponics_module.cpp` — **PASS**
   - **ИТОГ: `12/12 PASS` (0 errors, 0 warnings).**
2. **Python-аудиторы инвариантов и геометрии:**
   - `0` комментариев `//` / `/*`, `0` запрещённых вызовов (`fill_cell`/`set_cell`/`ensure_page`/`drop_page`), строго `1` initial `clear_cell` на этаж.
   - `0` перекрытий `room_declare` по всем 6 этажам (`depot`: `2 → 0`, `archive`: `5 → 0`).
   - Минимальная дистанция не-герметичной комнаты от хаба: `conduit` `3 → 9`, `archive` `2 → 10`, `hydroponics` `3 → 8`, `depot` `15`, `collector` `19`.
   - `0` немых ящиков (`collector`: `1 → 0`).
   - Все 9 целевых профилей контейнеров `NEON-21` + профильные контейнеры `depot`/`conduit`/`hydroponics` подключены и валидны по `data/containers.csv`.
   - Объём `put_atom` не вырос ни на одном этаже (на `depot`, `collector`, `hydroponics` — снижен).
3. **CMake-гейты:**
   - `cmake -DGIGA_ROOT=C:/gigahrush2 -P tools/check_ladder.cmake` — **PASS** (`GIGA_LADDER=PASS files=494 modules=223 wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 writers=237/240`)
   - `cmake -DGIGA_ROOT=C:/gigahrush2 -P tools/check_core_lock.cmake` — **PASS** (`GIGA_CORE_LOCK=PASS files=1594 rules=25 core=407 open=1008 shell=132 gen=47 locked=17 ratchets=9`)
   - `cmake -DGIGA_ROOT=C:/gigahrush2 -P tools/check_source_rules.cmake` — **PASS** (`GIGA_SOURCE_RULES=PASS files_scanned=562`, `GIGA_MODULE_WORDS used=61`, `GIGA_CONTENT_WALL ledger=0 names_in_code=0`, `GIGA_COMMENTS lines=1947/2425 tails=1915/2212`)
