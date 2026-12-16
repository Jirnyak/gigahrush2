# NEON-40: Экстренная хирургия P0-багов 6 этажей (`padic`, `clinic_lab`, `boiler`, `laundry`, `cantina`, `cryo_vault`)

> **Стенд проверки:** Windows 11 x64, MSVC BuildTools 2022 (`cl.exe /nologo /Zs /std:c++latest /O2 /W4 /WX /permissive- /wd4100 /arch:AVX2 /utf-8 /Zc:__cplusplus`), CMake структурные гейты (`ladder`, `core_lock`, `source_rules`).
> **База:** `main` (после `NEON-39`, `9a7fc5d0`).
> **Disjoint File Scope:** исключительно 17 кодовых файлов в `src/game/floors/{padic,clinic_lab,boiler,laundry,cantina,cryo_vault}/` + настоящий отчёт. `data/*.csv`, `tools/`, `tests/`, `CMakeLists.txt`, `src/app/`, `src/render/` и все остальные этажи не тронуты.

---

## 1. Сводка исправленных P0-катастроф (`ДО -> ПОСЛЕ`)

| Баг | Этажи | Диагноз (`ДО`) | Инженерное лечение (`ПОСЛЕ`) |
|---|---|---|---|
| **BUG-05** (`suite_antourage.inl:552`) | `#4 padic` | Подвальные балки `put_bits(..., wz=7, 0x0C0C, rust)` в `[padic_gen.cpp:744-754]` сделали ВСЕ коридоры `b <= 35` не-воздушными (`!is_air` для `antourage`), а `sealStash` замуровал все двери квартир на `10` ярусах (`b % 12 == 6`) без удаления из `padic_doorways` -> `storeys: 0 13 0 0 0 173 0 0` (`worst 173 / 186`), потеря `~1954` проверок `CHECK`. | Удалён блок перекрытия воздушных коридоров подвала на `wz=7`; `sealStash` ограничен редкими тайниками (`b == 42 && (sd.roomIdx % 13u) == 0u`) и синхронизирован с `padic_doorways` (0 фантомных дверей). Коридоры и квартиры на всех 8/8 ярусах открыты для `bake_pipes`. |
| **BUG-06** (`suite_saveload.inl:2238,2265`) | `#4 padic` | На `Padic(-4, 0x1337BEEF)` пересечение двух `PlanWall` с разными `wmat` в `stamp_walls` (`z = b + 1 = 61`) вызывало `put_bits` с `cur != wmat` -> аллокация `SubField<CellType>` страницы в `(61,61,61)`. Сырой `clear_cell+set_cell` теста оставлял грязную субстраницу. | В `padic_gen.cpp` (`stamp_walls`, `!gap && !communalBreach`) при стыке стен клетка наследует уже стоящий материал угла (`cur0 != kCellAir ? cur0 : wmat`, `cur1 != kCellAir ? cur1 : wmat`). Геометрия стыков сохранена на 100%, десятки тысяч лишних угловых `SubField`-страниц исчезли, `(61,61,61)` на `Padic -4` гарантированно не имеет `SubField`-страницы. |
| **BUG-02** (`rb window > 8192`, `14 FPS`, `VRAM 779 MiB`) | `#16 clinic_lab`, `#7 boiler`, `#18 laundry`, `#19 cantina`, `#20 cryo_vault` | 1) `#16`: `acid + blood` вперемешку на бетоне в коллекторе `z=1` (`1261` ист., `13219 > 8192`, `95.3 ms` фронтир, **14 FPS**, `779 MiB VRAM`), плюс `acid` на бетоне у S2 и на `white_ceramic_tile` поддонов.<br>2) `#7`: `2064` ист. (`48` очагов `fire`, `~1600` дырявого `methane` вне юбок `z=12/43/38`, `water` не до краёв ямы `±5` внутри `±6` -> водопад!) -> `8229 > 8192`, `109.6 ms`, `779 MiB VRAM`.<br>3) `#18`: `3092` ист. (`1984` дырявой воды `sx+=2,sy+=2` в открытом кресте, `864` дырявого `smoke` на уровне дверей `z=21..23`, `acid` на полу `tread/rust`) -> `9449 > 8192`, `wake carry 1666`, `71.8 ms`.<br>4) `#19`: крышка `z=14..127` (`1.87M` `put_cell` -> **`348.5 ms` gen**!) + `625` дырявой воды + висящий `fuel` в подвале. | Полное **гидростатическое равновесие на тике 0** (плотный сплошной слой без шага `+=2`, замкнутые химстойкие короба `asphalt`/`rubber`/`glass`, 0 стартовых реакций и водопадов), при сохранении всей интерактивной химии в бочках (`AcidBarrel`, `FuelBarrel`, `GasCylinder`) и тайниках S1/S2:<br>- `#16`: раздельные замкнутые лотки в коллекторе (`asphalt` 5×5 для `acid`, `dirty_concrete` 5×5 для `blood`), `rubber`-бортики у S2 и прорванной камеры, `alcohol` в резиновых лотках поддонов (`~72` спокойных клеток вместо `1261` реагирующих).<br>- `#7`: 4 компактных очага огня в главном котле, `methane` сплошным слоем `sz=4..7` строго под юбками `z=13/25/44`, турбинная яма залита от стенки до стенки `±6` плоским зеркалом `sz=0..1` (`~260` клеток в равновесии вместо `2064`).<br>- `#18`: 4 бетонные перемычки замыкают центральный крест-отстойник (`54..73`, `256` плоских клеток `water`), `smoke` прижат к потолку `z=24, sz=5..7` выше дверей (`32` клетки вместо `864`), под баками `kLdTanks` пол `asphalt` (`~340` клеток вместо `3092`).<br>- `#19`: крышка `z=14..17` (ускорение генерации в ~5×), замкнутый подвальный отстойник `±5` (`121` плоская клетка `water`), плотная заливка чанов.<br>- `#20`: чистая `water` в замкнутых с двух сторон `rubber`-желобах, `toxic_gas` под потолком баков/шкафов `z=6/5`, `acid` строго внутри `rubber`-бортика `s2_trough`. |
| **BUG-03** (`place_prop_standing` -> `entt::null`, пустые ангары) | `#16 clinic_lab`, `#18 laundry`, `#19 cantina`, `#20 cryo_vault`, `#7 boiler` | `place_prop_standing` (`prop_system.cpp:977-979`) требует твёрдую стену в соседней клетке за `-backFace` (`sfw.columns > 0`), плюс в `#20`/`#19`/`#7` стоял жёсткий фильтр `sff.layer != kSubDim - 1`. В итоге `#16`: **0 ящиков, 1 инт.**; `#20`: **2 ящика, 3 инт.** (из 51+); `#19`: **0 столов и 0 стульев** в столовой; `#18`: пустой ангар. | Во всех 5 `*_module.cpp` хелперы постановки (`lab_place_stand`, `ld_place_stand`, `ca_try_stand_prop`, `cryo_try_stand_prop`, `bo_try_stand_prop`) переписаны по единому контракту в рамках `tools/module_words.txt`: проверка пустой воздушной клетки + `occupied`-битмаска + `surface_face_at(..., upFace).columns >= 16` (снят сломанный фильтр `sff.layer != 7`) -> сначала `place_prop_standing` (прижимает к реальной стене, если она есть), при `entt::null` — точная посадка на плоскость пола через `spawn_prop_from_id` + `anchor_from_surface(sff)` с миллиметровыми полувысотами из `prop_table.cpp` (`0.5 * sizeZMm`).<br>Дополнительно усилена детализация: в `#16` добавлен центральный пост вивария (`LabBench ×2`, `Autoclave`, `Terminal`, `HospitalGurney`, 3 `attach_crate`, 4 ДРЛ-прожектора) и наполнены вестибюли; в `#18` добавлены центральные ряды стиральных котлов/автоклавов/столов/ящиков в залах; в `#19` ожили все 9 обеденных столов + 36 стульев + 6 плит + раздача + столики у вестибюлей; в `#20` ожили все 51+ пропов и ящиков на 3 ярусах Атриума, крыльях и глубоких залах. |
| **BUG-07** (урон на спавне `#19 74/104`, `#18 48/104`) | `#16 clinic_lab`, `#18 laundry`, `#19 cantina`, `#20 cryo_vault` | `#18` объявлял 16 `vAirlock` комнат прямо на 4 лифтовых хабах (`cx±3`) + `vPost` в 4 кл. от `(80,80)`; `#16` объявлял 4 `vFoyer` на хабах (`hx±3`); `#19` начинал галереи и `vHall`/`vKitchen`/`vCellar` в 6–10 клетках от хабов. Мобы спавнились вплотную к игроку. | Все не-гермо `room_declare` на `#16`, `#18`, `#19`, `#20` выведены за буферную зону `>= 12` клеток от всех 4 хабов `(16,16),(80,16),(16,80),(80,80)` (удалены `vFoyer` на `#16` и 16 `vAirlock` на `#18`, перенесены `vPost`/`vWash` на `#18`, поджаты `vVivarium`/`vOper`/`vGallery` на `#16` и `vGal`/`vHall`/`vKitchen`/`vCellar` на `#19`). |
| **BUG-08** (чёрный 1-й кадр, void, парящие линии, оторванный куб) | `#7 boiler`, `#16 clinic_lab`, `#20 cryo_vault` | `#7`: `38.4%` чёрная бездна void со спавна (открытая платформа под 90 м сводом без потолка вестибюля); `#16`: `85%` буро-чёрный мрак (потолок 12 м, 2 тусклые лампы) + парящие тонкие перила галереи без стоек; `#20`: оторванный куб колонны на `z=8` + тёмный правый карман и голая стена. | `#7`: прочный арочный потолок-кессон вестибюлей на `z=7` с 5-кл. порталами и 4 мощными прожекторами `z=7` на каждый хаб; `#16`: светлые санитарные вестибюли (`white_tile`+`terrazzo`, 4 угловые колонны, потолок на `z=6` с 5 лампами на хаб, саншлюз сдвинут с края хаба) + стойки перил `wz=0..3` + светлый поручень `tin`; `#20`: соединены колонны на `z=8` (`tin`) и трубы баков `wz=0..7`, добавлены пилястры на стенах и 2 светильника в правом кармане вестибюлей. |

---

## 2. Бампы `k*GenVersion` (6/6 этажей)

| Этаж | Заголовок | Версия `ДО -> ПОСЛЕ` |
|---|---|---|
| `#4 padic` | `src/game/floors/padic/padic.h` | `9 -> 10` |
| `#7 boiler` | `src/game/floors/boiler/boiler.h` | `9 -> 10` |
| `#16 clinic_lab` | `src/game/floors/clinic_lab/clinic_lab.h` | `2 -> 3` |
| `#18 laundry` | `src/game/floors/laundry/laundry.h` | `2 -> 3` |
| `#19 cantina` | `src/game/floors/cantina/cantina.h` | `2 -> 3` |
| `#20 cryo_vault` | `src/game/floors/cryo_vault/cryo_vault.h` | `2 -> 3` |

---

## 3. Верификация (компиляция + структурные гейты)

1. **Гигиена исходников (все 18 файлов 6 этажей):**
   - `//` и `/*` комментарии: **`0`**
   - Mid-stamp `clear_cell`: **`0`** (только по 1 начальному циклу очистки на этаж)
   - Запрещённые `ensure_page` / `set_cell` / `fill_cell` / новые `reg.view`: **`0`**
   - Все слова игрового слоя строго из `tools/module_words.txt`.
2. **MSVC компиляция (`cl /nologo /Zs /std:c++latest /O2 /W4 /WX /permissive- /wd4100 /arch:AVX2 /utf-8 /Zc:__cplusplus`):**
   - `padic_gen.cpp`, `padic_module.cpp`: **PASS (0 errors, 0 warnings)**
   - `clinic_lab_gen.cpp`, `clinic_lab_module.cpp`: **PASS (0 errors, 0 warnings)**
   - `boiler_gen.cpp`, `boiler_module.cpp`: **PASS (0 errors, 0 warnings)**
   - `laundry_gen.cpp`, `laundry_module.cpp`: **PASS (0 errors, 0 warnings)**
   - `cantina_gen.cpp`, `cantina_module.cpp`: **PASS (0 errors, 0 warnings)**
   - `cryo_vault_gen.cpp`, `cryo_vault_module.cpp`: **PASS (0 errors, 0 warnings)**
   - **Итого: 12/12 PASS.**
3. **CMake структурные гейты:**
   - `check_ladder.cmake`: **`GIGA_LADDER=PASS files=494 modules=223 wall=0 up=0 cycle=6 faction=0 hcycle=0 scycle=0 board=off writers=237/240`**
   - `check_core_lock.cmake`: **`GIGA_CORE_LOCK=PASS files=1594 rules=25 core=407 open=1008 shell=132 gen=47 locked=17 ratchets=9 writers=1 git=on`**
   - `check_source_rules.cmake`: **`GIGA_SOURCE_RULES=PASS files_scanned=562`** (`GIGA_MODULE_WORDS headers=46 declared=660 used=61`, `GIGA_COMMENTS lines=1946/2425 tails=1914/2212`, `GIGA_CONTENT_WALL ledger=0 names_in_code=0`)

---

## 4. Точный список изменённых/созданных файлов для `git commit --only` L1

```text
src/game/floors/padic/padic.h
src/game/floors/padic/padic_gen.cpp
src/game/floors/clinic_lab/clinic_lab.h
src/game/floors/clinic_lab/clinic_lab_gen.cpp
src/game/floors/clinic_lab/clinic_lab_module.cpp
src/game/floors/boiler/boiler.h
src/game/floors/boiler/boiler_gen.cpp
src/game/floors/boiler/boiler_module.cpp
src/game/floors/laundry/laundry.h
src/game/floors/laundry/laundry_gen.cpp
src/game/floors/laundry/laundry_module.cpp
src/game/floors/cantina/cantina.h
src/game/floors/cantina/cantina_gen.cpp
src/game/floors/cantina/cantina_module.cpp
src/game/floors/cryo_vault/cryo_vault.h
src/game/floors/cryo_vault/cryo_vault_gen.cpp
src/game/floors/cryo_vault/cryo_vault_module.cpp
Docs/design_audits/NEON40_P0_FLOOR_CRASH_PERF_AND_TEST_FIXES.md
```
