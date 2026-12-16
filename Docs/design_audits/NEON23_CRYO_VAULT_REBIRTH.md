# NEON-23: Полная перестройка staged-этажа `cryo_vault` («Хладокомбинат-Бункер / Криосвод») — ВЕРДИКТ: **GO**

- **Дата:** 2026-12-16 · **Слот:** NEON-23 · **Скоуп:** `Docs/staged/gh2_new_floor_cryo_vault/{cryo_vault.h,cryo_vault_gen.cpp,cryo_vault_module.cpp,README.md}` + `Docs/design_audits/NEON23_CRYO_VAULT_REBIRTH.md`
- **Статус:** **GO — готов к вливанию в `src/game/floors/cryo_vault/`** (после утверждения номера этажа владельцем в `data/floors.csv`, без правок ядра, строго в закрытом словаре `tools/module_words.txt`)
- **Принцип:** Закон Гнилого Зерна + T.A.R.S. (100% честность / 80% скепсис; 0 косметических заплаток — полная перестройка с нуля и верификация реальным компилятором `MSVC cl.exe /Zs /W4 /WX` + 3D-симулятором).

---

## §0. Executive Summary (ДО → ПОСЛЕ по всем 10 дефектам C1–C10 из аудита NEON-20)

Все 10 блокирующих дефектов, вскрытых NEON-20 в [NEON20_AUDIO_STAGED_AND_B26_ARCHITECTURE.md](NEON20_AUDIO_STAGED_AND_B26_ARCHITECTURE.md) §2.2, **ликвидированы полностью**:

| # | Дефект из аудита NEON-20 | Было (`NO-GO`, `28aad6b7`) | Стало (`GO`, `NEON-23`) | Доказательство |
|---|---|---|---|---|
| **C1** | **0 источников света** | `attach_prop_light = 0`, `light_row = 0` — чёрный экран 0% яркости | **160 живых источников света** (**150** потолочных ламп `simulated_lights_ok = 150/150` + **10** терминалов с `light_row("terminal")`, бюджет `kCryoMaxLights = 240u`): 4-цветные маяки стояков (`lift_beacon_cyan`, `sodium_depot_lamp`, `quartz_uv_lamp`, `lift_beacon_red`), `cherenkov_blue` у баков, `welding_floodlight` с 38-м свода, `drl_fluorescent`, `duty_lantern`, `bunker_cage_lamp`, `emergency_red_plafon` | `cryo_vault_module.cpp` + 3D-валидатор: `simulated_lights_ok=150, failed=0` |
| **C2** | **Hub 0 `(16,16)` пробивал Гермозал 0 + наложение комнат** | `kCryoHalls[0] = {14..26, 14..26}` поверх шахты `(16,16)`, спавн в замурованном зале | Все 4 вестибюля `13×13` (`hx±6, hy±6`) свободны на `z=3..7` и `z=9..13`, **0 коллизий** на радиусе `±4` вокруг всех 4 шахт; все залы вынесены в дуальные центры тора `(48,48)`, `(112,48)`, `(48,112)`, `(112,112)` | 3D-валидатор: `0` коллизий хабов; `overlap_cells = 0`; `min_hub_dist = 16` клеток (32 м `>= 12`) |
| **C3** | **Hub 3 `(80,80)` врезался в стену лаборатории `{82..94,78..88}`** | Дырявая стена у лифта, пропы фойе внутри чужой комнаты | Все 4 вестибюля симметрично разведены с лабораториями и залами (`min_dist >= 16..24` клеток); в каждом вестибюле 100% пропов и настенных знаков стоят в чистом воздухе у твёрдых опор | 3D-валидатор: `stand_ok=131, stand_fail=0, wall_ok=24, wall_fail=0` |
| **C4** | **Непроходимый подпол `z=1` (1.0 м клиренс)** | Вода `sz=0..3` в `z=1` под сплошной плитой `z=2` — 1.0 м при росте 1.8 м | **Нижний дренажный тоннель-крест на `z=3..4`** под 4 подмостовыми переходами `z=5` (**ровно 2 полные макроклетки = 4.0 м чистого клиренса**), сухая центральная дорожка `tread` и открытые кислотостойкие (`asphalt`/`rubber`) боковые желоба конденсата `sz=0` | 3D-валидатор: 0 блокировок на `z=3..4` по всем 4 подмостовым переходам |
| **C5** | **Все 4 пандуса сломаны (`cryo_stamp_ramp:398`)** | Неверная ось маски для `dy!=0` + заливка `kCryoAllBits` до `wz-1`, затиравшая предыдущие ступени | **6 математически верифицированных пандусов**: 4 марша `T12` (`z=3↔9`) по всем 4 направлениям (`+X, -X, +Y, -Y`) + 2 марша `T23` (`z=9↔15`) по `+X, +Y`. Штампуется строго тонкий срез `sliceMask` толщиной 1 субвоксель по оси хода (`dx!=0 → sx`, `dy!=0 → sy`) на высотах `[topH-2..topH]` без затирания соседей | Субвоксельный валидатор: 6/6 пандусов, `ΔtopH ∈ {0, 1}` субвоксель (`<=0.25 м`), `0` перезаписей, стык вровень `h0→h1`, клиренс `>= 2` макроклеток (`4..10 м`) |
| **C6** | **Утечка `toxic_gas` на 1-м тике (нет крышки `z=7`)** | 4 бакам не хватало крышки `z=7` → мгновенная утечка 24,576 атомов в зал | Все **4 центральных крио-резервуара** (`kCryoTanks[0..3]`) имеют кислотостойкое дно `z=2` (`asphalt` + `rubber`), стенки `z=3..6` (`glass` + угловые стойки `tin`) и **монолитную крышку `z=7`** (`tin` по периметру + `glass` в центре `2×2`). Все **3 S3-шкафа** закрыты крышкой `z=6` | 3D-валидатор: 0 открытых граней (дно, 4 стороны, крышка) для всех 4 баков и 3 шкафов S3 |
| **C7** | **Фейковые секреты S1 и S2** | S1 — открытый 2-клеточный проём; S2 — обычная дверь на `E` | **S1 (`34..40 × 24..28, z=9..12`)** наглухо замурован `plaster` в стене Яруса 2 (`y=29`) со стеклянной щелью `glass` (`x=37, z=10, wz=2..3`), красным плафоном внутри и сигнальной трубой `pipe_metal` + `rubble` снаружи. **S2 (`101..107 × 61..65, z=3..7`)** — глухая `asphalt`-камера **без `Doorway`**, вход заварен тонкой ржавой переборкой `rust` (`x=100, y=62..64`, травится кислотой в `rubble_rust` за 1.8 с по `data/transitions.csv:22`), перед ней лоток `asphalt` с `acid` + `AcidBarrel` + `AcidCanister` | 3D-валидатор: `0` открытых ячеек периметра у S1 и S2, `0` дверей `Doorway` на S1/S2 |
| **C8** | **3 запрещённых `// namespace` → красный `source_rules`** | 3 комментария `// namespace` | **0 комментариев (`// = 0`, `/* = 0`)** во всех 3 C++-файлах, `0` UTF-8 BOM, `0` кириллических литералов | Статический скан + `cl /Zs /W4 /WX` |
| **C9** | **155,696 вызовов `put_atom` (>350 мс hitch)** | 128,000 в невидимом подполе + 24,576 в баках + 3,072 в S3 + 48 в S2 | Ровно **11,232 вызова `put_atom`** (**−92.8%**, снижение в **13.9×**, строго `< 15,000`): 4 бака (`6,912`) + дренажные желоба (`3,456`) + кислотный лоток S2 (`288`) + 3 шкафа S3 (`576`). Вся твёрдая геометрия строится через быстрые `put_cell`/`put_bits` | Точный подсчёт валидатором: `put_atom_exact = 11232` |
| **C10** | **Ложь в отчёте, лифтовые двери в воздухе, голый старт** | 4 `Doorway` у лифтов в воздухе; 0 панорамы на старте | **16 реальных `Doorway`** (все сидят в твёрдых стенах с перемычкой `z=5` и косяками по бокам; 0 лифтовых дверей — их штампует ядро); **4 диагональные смотровые галереи с панорамным остеклением `glass`** от всех 4 вестибюлей в 38-метровый Крио-Атриум; **51 живой контейнер с `attach_crate` (`0` немых ящиков)** | 3D-валидатор: `doorways=16 PASS`, `mute_containers=0`, `stand_ok=131/131` |

---

## §1. Архитектурные метрики нового `cryo_vault`

### 1.1. Состав файлов и чистота исходников
| Файл | Строк | Байт | `//` | `/*` | Запрещённые вызовы (`ensure_page`/`set_cell`/`fill_cell`/`reg.view`/`network_add_*`) |
|---|---:|---:|---:|---:|---:|
| `Docs/staged/gh2_new_floor_cryo_vault/cryo_vault.h` | 103 | 2,730 | 0 | 0 | 0 |
| `Docs/staged/gh2_new_floor_cryo_vault/cryo_vault_gen.cpp` | 1,019 | 37,986 | 0 | 0 | 0 |
| `Docs/staged/gh2_new_floor_cryo_vault/cryo_vault_module.cpp` | 830 | 42,112 | 0 | 0 | 0 |
| `Docs/staged/gh2_new_floor_cryo_vault/README.md` | 37 | 7,272 | 0 | 0 | — |

*(Единственный вызов `g.clear_cell` находится в стартовой очистке свежего `MacroGrid` в `generate_cryo_vault_floor`, идентично эталонным `reactor_gen.cpp:965` и `boiler_gen.cpp`.)*

### 1.2. Пространственная схема 3 ярусов + дренажного контура
- **Ярус 1 (`z = 3`, пол `z = 2`, `kCryo_vaultGroundCoord = 3`):**
  - 4 просторных лифтовых вестибюля `(16,16)`, `(80,16)`, `(16,80)`, `(80,80)` (`13×13`, высота 10 м) с диагональными смотровыми витражами (`glass`) прямо в Атриум.
  - Центральный 38-метровый Крио-Атриум `(48,48)` (`30..66 × 30..66`, `z = 3..18`) с 4 герметичными стеклянными крио-резервуарами (`toxic_gas` в NW/SE, `acid` в NE/SW) и нижним дренажным тоннелем-крестом (клиренс `z = 3..4` = 4.0 м под подмостовыми переходами `z = 5`).
  - 4 периметральных крыла Атриума (Северный Саншлюз `Hermetic`, Южный Медпост `Hermetic`, Западная Щитовая/Слесарка, Восточная Крио-Лаборатория).
  - 2 глубинных гермо-криозала хранения (`(104..120, 40..56)` и `(40..56, 104..120)`), 4-отсечный Техблок `(112,112)` (Компрессорная, НИИ Криобиологии, Медсанблок `Hermetic`, Оружейная/Склад ГО `Hermetic`), Секрет S2 (кислотная бронекамера) и 3 герметичных клапанных шкафа S3.
- **Ярус 2 (`z = 9`, пол `z = 8`, клиренс `z = 9..13` = 10.0 м):**
  - Кольцевая смотровая галерея вокруг Атриума + **4 диагональных стальных мостика** (`±1, ±1`) к центральному подвесному БЩУ `(45..51, 45..51)` над крышками крио-баков.
  - 4 верифицированных пандуса `T12` (`+X, -X, +Y, -Y`), верхние вестибюли всех 4 лифтов и замурованный `plaster`-тайник **S1** (`34..40 × 24..28`).
- **Ярус 3 (`z = 15`, пол `z = 14`, клиренс `z = 15..18` = 8.0 м):**
  - Верхняя кольцевая крановая антресоль (`32..64 × 32..64`) + 2 поперечных крановых моста (`x = 47..49`, `y = 47..49`) с 4 прожекторами `welding_floodlight` и 2 верифицированными пандусами `T23` (`+X, +Y`).

### 1.3. Комнаты, станции и контейнеры
- **`room_declare`:** **26 комнат** (4 квадранта Атриума, 3 ветки дренажного тоннеля, 4 периметральных крыла, 2 глубоких криозала, 4 отсека Техблока, S2, БЩУ Яруса 2, 4 борта галереи Яруса 2, S1, 2 крановых палубы Яруса 3), все с `floor_room_owner`, `overlapCells = 0`, `min_hub_dist = 16` клеток (32 м).
- **Станции:** `Terminal` ×10 (все с `interact_row("terminal")` + `light_row("terminal")`), `Workbench` ×2, `Lathe` ×2, `LabBench` ×3, `KitchenTable` ×1, `ToiletPan` ×2, `Sink` ×2, `BedCot` ×1, `Bench` ×9, `DrinkingFountain` ×4.
- **Контейнеры (`attach_crate`):** **51 контейнер** (`SupplyCrate`, `WoodBox`, `MedicineCabinet` — 17 профилей из `data/containers.csv`: `guard_locker`, `shelter_reserve`, `nii_locker`, `slaughter_cold_locker`, `switchboard_box`, `workshop_cabinet`, `boiler_box`, `plumber_closet`, `med_cabinet`, `infirmary_pharma_safe`, `infirmary_triage_tray`, `military_locker`, `weapon_crate`, `safe`, `reactor_core_safe`, `technical_closet`, `reactor_decon_case`), **0 немых ящиков**.
- **Мебель и знаки:** `MetalChair`, `Radiator`, `NoticeBoard`, `Autoclave`, `HospitalGurney`, `PowerTransformer`, `BoilerUnit`, `ElectricalShield`, `WaterValve`, `CableDrum`, `Bucket`, `ReagentSack`, `AcidBarrel`, `AcidCanister`, `GasCylinder`, `SignDanger6000v`, `SignBiohazard`, `SignLiftShaft`, `SignQuarantine`, `SignHighVoltage`, `SignInfirmaryQuarantine`.

---

## §2. Доказательная верификация (реальные прогоны)

### 2.1. Компиляция `MSVC cl.exe /Zs /W4 /WX` (точные флаги `build-win/build.ninja`)
Стенд: Windows 11 x64, Visual Studio MSVC `cl.exe` (`-std:c++latest /O2 /Ob2 /DNDEBUG /W4 /WX /permissive- /GR- /arch:AVX2 /utf-8 /Zc:__cplusplus -DGIGA_FLOOR_SELF_cryo_vault`, все реальные include-пути `build-win/ladder/see/*` + `entt`, с временным теневым `floor_kind.h` в scratch, добавляющим лишь `FloorKind::Cryo_vault`):
```text
[cl /Zs /WX] cryo_vault_gen.cpp
cryo_vault_gen.cpp
[cl /Zs /WX] cryo_vault_module.cpp
cryo_vault_module.cpp
[cl /Zs /WX] BOTH FILES CLEAN: 0 ERRORS, 0 WARNINGS
```

### 2.2. Гейт словаря модуля `(е2)` `tools/module_words.txt`
Точная реплика парсера `tools/check_source_rules.cmake:1163-1241` по транзитивному замыканию `src/game/floor_window.h`:
```text
[e2 module_words] hdrs=46 decls=660 used=39 violations=[]
```
- **0 нарушений**, ни одного нового слова вне `tools/module_words.txt`.
- Все строковые `material_row(...)`, `light_row(...)`, `container_row(...)`, `interact_row(...)` проверены против живых `data/{materials,lights,containers,interactables}.csv` (`0` неизвестных строк).

### 2.3. Полный 3D-валидатор геометрии, субвоксельных пандусов и расстановки
```text
=== CRYO_VAULT VALIDATOR REPORT ===
Static: {'mute_containers': 0, 'allowed_module_words_count': 61}
Geometry: {'rooms': 26, 'overlap_cells': 0, 'min_hub_dist': 16, 'doorways': 16, 'ramps': 6, 'put_atom_exact': 11232}
Placements: {'hang_call_sites': 60, 'stand_call_sites': 89, 'wall_call_sites': 11, 'crate_call_sites': 37, 'simulated_lights_ok': 150, 'simulated_lights_failed': 0, 'failed_light_samples': []}
ALL CHECKS PASSED 100%!
[props placement] stand_ok=131 stand_fail=0 wall_ok=24 wall_fail=0
FULL VERIFICATION PASS (e2 + props + MSVC cl /Zs /W4 /WX)!
```

---

## §3. Точный список файлов для L1-интегратора

**Изменённые / созданные в скоупе NEON-23 (готовы к `git commit --only`):**
1. `Docs/staged/gh2_new_floor_cryo_vault/cryo_vault.h`
2. `Docs/staged/gh2_new_floor_cryo_vault/cryo_vault_gen.cpp`
3. `Docs/staged/gh2_new_floor_cryo_vault/cryo_vault_module.cpp`
4. `Docs/staged/gh2_new_floor_cryo_vault/README.md`
5. `Docs/design_audits/NEON23_CRYO_VAULT_REBIRTH.md`

**Вне скоупа NEON-23 (не трогались):** `src/game/floors/**`, `data/*.csv`, `tools/`, `tests/`, `CMakeLists.txt`, `src/app/**`, `src/render/**`.
После одобрения номера этажа владельцем (`#-3`) L1 переносит 3 файла в `src/game/floors/cryo_vault/`, добавляет строку в `data/floors.csv`, прогоняет `tools/gen_floor_table.py` ×2, прописывает `tools/ladder_rungs.txt` + `CMakeLists.txt` и снимает живые RTX 3060 `--shot` кадры.
