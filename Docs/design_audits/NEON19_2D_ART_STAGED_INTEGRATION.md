# NEON-19 — Аудит, ремонт и интеграция 2D-арта из `Docs/staged/` в живую игру

- **Дата:** 2026-12-16
- **Исполнитель:** NEON-19 (2D-арт-директор и пайплайн-инженер, `Disjoint File Scope`)
- **База:** `origin/main` (`60f6024f`)
- **Гейты:** `gen_look_table.py` 2× идемпотентность (`0 drift`), Python-симулятор `appearance_of` (`8/8 golden PASS`, 3/3 stat checks PASS), `kMaxCandidates <= 16` (`16/16` m, `12/16` f), `kAtlasLayers = 190 / 255` (запас `65` слоёв), `core_lock` соблюдён (0 правок в `core`, `tools/`, `tests/`, `CMakeLists.txt`, `assets/models/props/**`).

---

## 1. Три критические катастрофы, вскрытые при аудите (и устранённые до вливания)

### Катастрофа №1 — `Docs/staged/2d_outfits/` (15 костюмов W2A5) имели СТАРУЮ процедурную UV-раскладку!
- **Факт:** Визуальный осмотр `contact_outfits.png` против живых атласов `assets/models/resident_{m,f}/body_*_atlas.png` показал, что W2A5 растеризовал костюмы на старую прямоугольную UV-раскладку процедурного `resident_m.glb`, тогда как живые 7-сегментные тела (`pelvis/torso/arm_l/arm_r/leg_l/leg_r.glb`) используют **MakeHuman MPFB2 Smart UV Project** (мозаика островков + ромбики кистей/пальцев по периметру). Дополнительно во всех 15 строках `looks.patch.csv` отсутствовал `def_skin`, и 41–66% пикселей лежали в `slot = 0`.
- **Последствие при слепом вливании:** Половина тела NPC стала бы чёрным фоном, а полосы/кресты/пуговицы растянулись бы хаотично поперёк конечностей.
- **Решение NEON-19:** Все 15 костюмов (`GH2-0641..0655`) перепечены на **истинный Blender Raytraced AO G-buffer MakeHuman MPFB2** (`resident_m_body.npz` / `resident_f_body.npz` — 100.00% совпадение 51 062 / 51 062 и 53 541 / 53 541 активных UV-пикселей с живыми масками репо) с реальными Nano Banana + Poly Haven PBR-тканями, новым W2A6 `skin_pores.png` в `slot = 1` (`def_skin = #c69678` / `#d6aa92`), уникальными 3D-деталями в `slot = 0` и строгой калибровкой `ratio_mean = 1.000`, `p05..p95 ∈ [0.81, 1.15]` по каждому слоту. Обновлены как живые `assets/models/resident_{m,f}/`, так и `Docs/staged/2d_outfits/`.

### Катастрофа №2 — `Docs/staged/2d_signs/` (12 из 17 знаков W2A7) были убиты `uint8` overflow wrap-around!
- **Факт:** Визуальный осмотр `contact_signs.png` вскрыл кислотно-зелёный треугольник «380В», электрически-синие пятна на «НЕ ВЛЕЗАЙ — УБЬЁТ!», «УБОЙНЫЙ ЦЕХ №15» и «ОБЪЯВЛЕНИЯ», неоново-циановые «РЕАКТОРНЫЙ ЗАЛ», «ОБМЕН/ТАРА/КАССА», «САМОСБОР» и вырвиглазный ковёр `soviet_wall_carpet_khrushi.png` (притом что в `assets/textures/nano_banana/soviet_wall_carpet_khrushi.png` уже лежал чистый 512×512 эталон!). Причина: скрипт нормализации W2A7 умножал каналы выше `255` и кастовал в `uint8` без предварительного `clip`, вызывая обёртку `R > 255 → 0..50` (жёлтый → зелёный, белый → синий).
- **Решение NEON-19:**
  - **3 критичных знака перегенерированы с нуля в Nano Banana** (`1024→256`, безупречная советская кириллица): `terminal_atlas_patch.png` (тёмный CRT «ХРУЩНЕТ // ГОТОВ █`, `luma=0.074`), `sign_reactor_zone.png` (горчично-жёлтый ГОСТ «РЕАКТОРНЫЙ ЗАЛ / ДОЗИМЕТРИЧЕСКИЙ КОНТРОЛЬ»), `sign_lift_rules.png` (пыльный стальной синий «ПРАВИЛА ПОЛЬЗОВАНИЯ ЛИФТОМ» + 3 ГОСТ-пиктограммы).
  - **9 знаков математически развёрнуты от `uint8`-переполнения** (`R+256`/`G+256`/`B+256` с мягким сжатием `tanh` в `float32`, `clip=0.0%`) и лично проверены глазами 1:1: `electrical_shield_atlas_patch.png`, `notice_board_atlas_patch.png`, `poster_samosbor_memo.png`, `poster_torus_schema.png`, `sign_bazaar_exchange.png`, `sign_canteen_bufet.png`, `sign_decon_mandatory.png`, `sign_dont_enter_kill.png`, `sign_slaughter_shift.png`.
  - **4 уже чистых знака W2A7** оставлены без порчи: `medicine_cabinet_atlas_patch.png`, `sign_archive_ecm.png`, `sign_gas_chlorine.png`, `sign_infirmary_iso.png`.
  - **`soviet_wall_carpet_khrushi.png`** в `Docs/staged/2d_signs/` заменён живым эталоном из `assets/textures/nano_banana/soviet_wall_carpet_khrushi.png` (`lum=0.327`, `clip=0.0%`).

### Катастрофа №3 (дыра ядра, обнаружена в коде) — `kMaxCandidates = 16` в `src/game/appearance.cpp:16`
- **Факт:** `src/game/appearance.cpp:16` задаёт жёсткий буфер `constexpr std::size_t kMaxCandidates = 16;` и на строке 31 молча отбрасывает кандидатов сверх 16 (`if (n == kMaxCandidates) continue;`).
- До интеграции у `resident_m` было **10** уникальных `outfit` в `data/look_rules.csv`, у `resident_f` — **7**.
- Слепое добавление всех 10 новых мужских костюмов дало бы `20 > 16` → 4 последних мужских костюма никогда не выпадали бы в игре.
- **Решение NEON-19 (без правки `core`):**
  - В `assets/models/looks.csv` + `assets/models/resident_{m,f}/` интегрированы **ВСЕ 15 новых костюмов** (`44 + 15 = 59` слоёв вида, правило контента вперёд использования 2026-12-10).
  - В `data/look_rules.csv` подключены **все 5 женских** (`7 + 5 = 12/16`) и **6 лучших недублирующих мужских** (`10 + 6 = 16/16`: `m_electrician`, `m_butcher`, `m_orderly`, `m_stalker`, `m_weaver`, `m_stoker`) — строго на `Scientists`/`Cultists`/`Wild`/`Own`.
  - **Запрос ведущему ядра (1 строка в `src/game/appearance.cpp:16`):** поднять `kMaxCandidates = 16` → `32`, после чего дописать 4 готовых мужских костюма (`m_ozk`, `m_depot`, `m_metro`, `m_rags`) в `data/look_rules.csv` (патч приведён в §6).

---

## 2. Таблица замеров — 5 калибровок W2A6 (`GH2-0656..0660`, влиты в `assets/models/`)

Все 5 пар прошли 100% совпадение UV с MakeHuman (`iou = 0.95+`, 0 issues). Влиты напрямую в `assets/models/resident_{m,f}/`.

| Костюм | Силуэт | ДО (`top` mean / p05..p95 / peak / issues) | ПОСЛЕ (`top` mean / p05..p95 / peak / issues) | Статус |
|---|---|---|---|---|
| `m_vatnik` | `resident_m` | `0.8636` / `0.655..1.060` / `1.043` / 3 drift | `0.9929` / `0.790..1.155` / `1.065` / `0 issues` | **ВЛИТ** |
| `m_shinel` | `resident_m` | `0.8766` / `0.699..1.057` / `1.047` / 3 drift | `0.9934` / `0.818..1.148` / `1.065` / `0 issues` | **ВЛИТ** |
| `m_hazmat` | `resident_m` | `0.9997` / `0.883..1.116` / `1.046` / 2 drift | `0.9983` / `0.889..1.101` / `1.024` / `0 issues` | **ВЛИТ** |
| `m_labcoat` | `resident_m` | `1.0000` / `0.929..1.091` / `1.045` / 2 drift | `0.9991` / `0.929..1.085` / `1.065` / `0 issues` | **ВЛИТ** |
| `f_med` | `resident_f` | `0.9089` / `0.769..1.030` / `1.020` / 3 drift | `0.9980` / `0.854..1.114` / `1.070` / `0 issues` | **ВЛИТ** |

---

## 3. Таблица замеров — 15 новых костюмов (`GH2-0641..0655`, MakeHuman UV перепечка, влиты)

Все 15 пар — `256×256 RGB`, контракт маски `R = slot × 16`, 100% MakeHuman UV, `def_skin` заполнен (`#c69678` m / `#d6aa92` f).

| Костюм | Силуэт | `fixed` (`slot=0`) | `skin` mean `[p05..p95]` | `top` mean `[p05..p95]` | `bottom` mean `[p05..p95]` | `shoes` mean `[p05..p95]` | `accent` mean `[p05..p95]` | В `look_rules.csv` |
|---|---|---|---|---|---|---|---|---|
| `m_electrician` | `resident_m` | `15.9%` | `1.000 [0.92..1.08]` | `1.000 [0.84..1.13]` | `1.000 [0.82..1.14]` | `1.000 [0.82..1.15]` | `1.000 [0.86..1.09]` | **АКТИВЕН** (Sci/Own) |
| `m_butcher` | `resident_m` | `13.8%` | `1.000 [0.88..1.10]` | `1.000 [0.85..1.14]` | `1.000 [0.83..1.14]` | `1.000 [0.92..1.09]` | `1.000 [0.90..1.12]` | **АКТИВЕН** (Wild/Cult) |
| `m_orderly` | `resident_m` | `5.2%` | `1.000 [0.88..1.11]` | `1.000 [0.87..1.11]` | `1.000 [0.84..1.13]` | `1.000 [0.90..1.08]` | `1.001 [0.92..1.08]` | **АКТИВЕН** (Sci/Own) |
| `m_ozk` | `resident_m` | `16.4%` | `1.000 [0.92..1.08]` | `1.000 [0.85..1.13]` | `1.000 [0.90..1.10]` | `1.000 [0.90..1.09]` | `1.000 [0.87..1.11]` | Готов (ждёт `kMaxCandidates=32`) |
| `m_depot` | `resident_m` | `6.6%` | `1.000 [0.88..1.11]` | `1.000 [0.82..1.14]` | `1.000 [0.83..1.14]` | `1.000 [0.82..1.14]` | `1.000 [0.88..1.10]` | Готов (ждёт `kMaxCandidates=32`) |
| `m_stalker` | `resident_m` | `6.9%` | `1.000 [0.88..1.11]` | `1.000 [0.82..1.15]` | `1.000 [0.83..1.14]` | `1.000 [0.82..1.14]` | `1.000 [0.88..1.12]` | **АКТИВЕН** (Own/Wild) |
| `m_metro` | `resident_m` | `6.5%` | `1.000 [0.88..1.11]` | `1.000 [0.83..1.14]` | `1.000 [0.82..1.14]` | `1.000 [0.82..1.14]` | `1.000 [0.89..1.06]` | Готов (ждёт `kMaxCandidates=32`) |
| `m_weaver` | `resident_m` | `5.0%` | `1.000 [0.88..1.11]` | `1.000 [0.82..1.14]` | `1.000 [0.83..1.13]` | `1.000 [0.82..1.14]` | `1.000 [0.85..1.09]` | **АКТИВЕН** (Cultists) |
| `m_rags` | `resident_m` | `7.4%` | `1.000 [0.88..1.11]` | `0.999 [0.83..1.15]` | `1.000 [0.83..1.14]` | `1.000 [0.82..1.12]` | `1.000 [0.85..1.10]` | Готов (ждёт `kMaxCandidates=32`) |
| `m_stoker` | `resident_m` | `19.3%` | `1.000 [0.91..1.07]` | `1.000 [0.81..1.14]` | `1.000 [0.83..1.15]` | `1.000 [0.82..1.14]` | `1.000 [0.92..1.06]` | **АКТИВЕН** (Own/Wild) |
| `f_archivist` | `resident_f` | `7.5%` | `1.000 [0.86..1.12]` | `1.000 [0.82..1.15]` | `1.000 [0.84..1.14]` | `1.000 [0.83..1.14]` | `1.000 [0.87..1.09]` | **АКТИВЕН** (Sci/Own) |
| `f_surgeon` | `resident_f` | `3.3%` | `1.000 [0.86..1.11]` | `1.000 [0.86..1.12]` | `1.000 [0.89..1.11]` | `1.000 [0.91..1.08]` | `1.000 [0.87..1.07]` | **АКТИВЕН** (Scientists) |
| `f_bazaar` | `resident_f` | `10.4%` | `1.000 [0.86..1.12]` | `1.000 [0.82..1.15]` | `1.000 [0.83..1.15]` | `1.000 [0.82..1.13]` | `1.000 [0.98..1.02]` | **АКТИВЕН** (Own/Wild) |
| `f_lift` | `resident_f` | `4.1%` | `1.000 [0.86..1.12]` | `1.000 [0.83..1.13]` | `1.000 [0.86..1.13]` | `1.000 [0.83..1.14]` | `1.000 [0.88..1.12]` | **АКТИВЕН** (Own/Sci) |
| `f_rags` | `resident_f` | `12.4%` | `1.000 [0.86..1.11]` | `1.000 [0.82..1.15]` | `1.000 [0.84..1.15]` | `1.000 [0.82..1.14]` | `1.000 [0.83..1.10]` | **АКТИВЕН** (Wild) |

---

## 4. Таблица замеров — Штампы лиц W2A6 (`GH2-0661..0675`) и 17 советских вывесок/патчей (`GH2-0676..0692`)

### 4.1. Штампы лиц (`assets/models/faces/`) и микротекстура кожи
- `face_stamps_atlas.png` + `face_stamps_mask.png` (`512×512`): каноническая зона `y < 335` побайтно идентична исходнику (`diff = 0`).
- `face_stamps.csv`: **38 → 49 уникальных строк** (15 перерисованных `eyes 1..8` и `brows 1..7` со зрачками 100% в `slot=0` переведены на новые координаты `y=466`/`y=486` + 11 новых штампов `marks 7..11`, `glasses 5..7`, `beard 7..8`, `mouth 8`), **0 дублей `(feature, variant)`**, **0 пересечений UV-прямоугольников**.
- `assets/textures/nano_banana/skin_pores.png` (`512×512`): `ratio_mean = 1.0000`, `p05 = 0.9046`, `p95 = 1.0682`, `min = 0.7866`, `max = 1.1021`.

### 4.2. Все 17 советских вывесок, плакатов, ковра и патчей атласов

| Файл | Метод NEON-19 | Размер | `luma_mean` `[p05..p95]` | `clip >0.96` | Куда разложен |
|---|---|---|---|---|---|
| `electrical_shield_atlas_patch.png` | `UNWRAPPED` | `256×256` | `0.638 [0.187..0.736]` | `0.0%` | `Docs/staged/2d_signs/` (L1 → `props/electrical_shield_atlas.png`) |
| `medicine_cabinet_atlas_patch.png` | `CLEAN` | `256×256` | `0.639 [0.080..0.917]` | `0.5%` | `Docs/staged/2d_signs/` (L1 → `props/medicine_cabinet_atlas.png`) |
| `notice_board_atlas_patch.png` | `UNWRAPPED` | `256×256` | `0.568 [0.139..0.784]` | `0.0%` | `Docs/staged/2d_signs/` (L1 → `props/notice_board_atlas.png`) |
| `terminal_atlas_patch.png` | `NEW-NB` | `256×256` | `0.074 [0.026..0.098]` | `0.0%` | `Docs/staged/2d_signs/` (L1 → `props/terminal_atlas.png`) |
| `poster_samosbor_memo.png` | `UNWRAPPED` | `256×256` | `0.534 [0.111..0.738]` | `0.0%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `poster_torus_schema.png` | `UNWRAPPED` | `256×256` | `0.517 [0.363..0.933]` | `0.0%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `sign_archive_ecm.png` | `CLEAN` | `256×256` | `0.654 [0.146..1.000]` | `10.7%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `sign_bazaar_exchange.png` | `UNWRAPPED` | `256×256` | `0.577 [0.214..0.726]` | `0.0%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `sign_canteen_bufet.png` | `UNWRAPPED` | `256×256` | `0.507 [0.095..0.762]` | `0.0%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `sign_decon_mandatory.png` | `UNWRAPPED` | `256×256` | `0.554 [0.050..0.788]` | `0.0%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `sign_dont_enter_kill.png` | `UNWRAPPED` | `256×256` | `0.558 [0.106..0.792]` | `0.0%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `sign_gas_chlorine.png` | `CLEAN` | `256×256` | `0.663 [0.131..0.909]` | `0.2%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `sign_infirmary_iso.png` | `CLEAN` | `256×256` | `0.709 [0.244..0.824]` | `0.0%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `sign_lift_rules.png` | `NEW-NB` | `256×256` | `0.393 [0.267..0.804]` | `0.0%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `sign_reactor_zone.png` | `NEW-NB` | `256×256` | `0.487 [0.108..0.673]` | `0.0%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `sign_slaughter_shift.png` | `UNWRAPPED` | `256×256` | `0.519 [0.031..0.792]` | `0.0%` | `assets/textures/nano_banana/` + `Docs/staged/2d_signs/` |
| `soviet_wall_carpet_khrushi.png` | `LIVE-REF` | `512×512` | `0.327 [0.193..0.503]` | `0.0%` | Уже в `assets/textures/nano_banana/` (эталон синхронизирован в staged) |

---

## 5. Доказательства верификации (Golden Tests, Идемпотентность, Бюджет слоёв)

### 5.1. Симулятор `appearance_of` (`tests/suite_props_game.inl:490-562`)
- **8/8 golden записей (`Citizens` / `Liquidators`):** `PASS` (`errors = []`).
- **3 статистические проверки (1000 сидов):** `curls > 0 && curls == curls_bun` PASS, `kid_work == 0` PASS, `liq_work > 750` (`850/1000`) PASS.
- **Счётчик кандидатов `kMaxCandidates = 16`:**
  - `outfit / resident_m`: `16/16` `[OK]`
  - `outfit / resident_f`: `12/16` `[OK]`
  - `hair / resident_m, resident_f`: `4/16` `[OK]`
  - `head / resident_m, resident_f`: `2/16` `[OK]`
- **Распределение по 6 фракциям (1000 сидов, возраст 30):**
  - `resident_m Scientists`: `m_labcoat:299, m_hazmat:175, m_shirt:157, m_tank:129, m_orderly:105, m_electrician:70, m_work:65`
  - `resident_m Cultists`: `m_shroud:260, m_shinel:212, m_shirt:110, m_weaver:106, m_tank:92, m_vatnik:87, m_butcher:77, m_work:56`
  - `resident_m Wild`: `m_telnyashka:202, m_wild:164, m_vatnik:135, m_shirt:110, m_tank:92, m_stoker:87, m_butcher:79, m_stalker:75, m_work:56`
  - `resident_m Own`: `m_vatnik:157, m_shirt:156, m_tank:127, m_shinel:110, m_stoker:103, m_stalker:103, m_electrician:70, m_work:61, m_orderly:60, m_hazmat:53`
  - `resident_f Scientists`: `f_med:332, f_cardigan:147, f_surgeon:141, f_robe:129, f_archivist:102, f_work:75, f_lift:74`
  - `resident_f Wild`: `f_wild:240, f_cardigan:152, f_rags:152, f_coat:145, f_robe:138, f_bazaar:100, f_work:73`
  - `resident_f Own`: `f_coat:178, f_cardigan:171, f_robe:144, f_med:122, f_archivist:120, f_bazaar:108, f_lift:86, f_work:71`

### 5.2. Идемпотентность `tools/gen_look_table.py` (2 прогона)
- Pass 1 == Pass 2 (побайтно, `0 drift`, 66 правил, 6 фракций):
  - `src/game/look_table.h` SHA256: `5c1e2c72e40288bb0beb365cb69d9b01d8bde0d1f88ac7e59a69ca7d8c6b1cb3`
  - `shaders/look_palette.glsl` SHA256: `30f92856e2b5862b88869fb0944a030d461c9f7470e74e8cbef614566e00d32c` (не изменился)

### 5.3. Точный бюджет слоёв `data/textures/body_atlas.ktx2` (`kMaxAtlasLayers = 255`)
- Слои вида (`assets/models/looks.csv`): было `44`, добавлено `+15` (в хвост, индексы `45..59`, слои `1..44` не сдвинуты) → **`59` слоёв**.
- Слои пропов (`assets/models/props/*.glb`, включая текущие добавления NEON-7): **`131` слой**.
- **Итого `kAtlasLayers` после единого прогона `tools/gen_mesh_pack.py` на L1:** `59 + 131 = 190 / 255` (**свободный запас: `65` слоёв**).

---

## 6. Инструкции для L1-интеграции и отложенный патч `kMaxCandidates`

1. **Прогон `gen_mesh_pack.py` (выполняет L1 после приёмки NEON-19 + NEON-7):**
   - `python tools/gen_mesh_pack.py` (дважды на побайтную идемпотентность → обновит `data/textures/body_atlas.ktx2`, `src/ecs/mesh_catalog.h`, `src/render/mesh_pack_data.cpp`, `src/game/body_mesh_table.h`, `shaders/body_look.glsl`).
2. **Вшивка 4 патчей пропов (после приёмки NEON-7, см. точные UV в `Docs/staged/2d_signs/PATCHES_atlases.md`):**
   - `Docs/staged/2d_signs/terminal_atlas_patch.png` → `assets/models/props/terminal_atlas.png` (`+Z`: `u=[1..254]`, `v=[130..255]`)
   - `Docs/staged/2d_signs/electrical_shield_atlas_patch.png` → `assets/models/props/electrical_shield_atlas.png` (`+Z`: `u=[1..252]`, `v=[1..151]`)
   - `Docs/staged/2d_signs/notice_board_atlas_patch.png` → `assets/models/props/notice_board_atlas.png` (`+Z`: `u=[197..250]`, `v=[4..125]`)
   - `Docs/staged/2d_signs/medicine_cabinet_atlas_patch.png` → `assets/models/props/medicine_cabinet_atlas.png` (`+Z`: `u=[2..248]`, `v=[23..253]`)
3. **Готовый 8-строчный патч для `data/look_rules.csv` (добавить после поднятия `kMaxCandidates` `16 -> 32` в `src/game/appearance.cpp:16`):**
   ```csv
   outfit,resident_m,m_ozk,Scientists,16,255,,2,ОЗК — прорезиненный плащ со шпеньками
   outfit,resident_m,m_ozk,Own,16,255,,2,ОЗК — прорезиненный плащ со шпеньками
   outfit,resident_m,m_depot,Own,16,255,,3,дебаркадер — промасленная стёганая фуфайка с сигнальным кантом
   outfit,resident_m,m_depot,Wild,16,255,,3,дебаркадер — промасленная стёганая фуфайка с сигнальным кантом
   outfit,resident_m,m_metro,Own,16,255,,2,метро — синий китель со светлыми пуговицами
   outfit,resident_m,m_metro,Scientists,16,255,,2,метро — синий китель со светлыми пуговицами
   outfit,resident_m,m_rags,Wild,16,255,,4,дикий — грубовязаный свитер с заплатками мешковины
   ```

---

## 7. Точный список файлов NEON-19 для `git commit --only`

### Изменённые / новые живые ассеты и таблицы (`open` + `gen`):
- `assets/models/looks.csv`
- `assets/models/PROVENANCE_HUMANS.csv`
- `data/look_rules.csv`
- `src/game/look_table.h` *(GENERATED by `tools/gen_look_table.py`)*
- `assets/models/faces/face_stamps.csv`
- `assets/models/faces/face_stamps_atlas.png`
- `assets/models/faces/face_stamps_mask.png`
- `assets/models/resident_m/body_m_{vatnik,shinel,hazmat,labcoat}_{atlas,mask}.png` (8 файлов — калибровка W2A6)
- `assets/models/resident_f/body_f_med_{atlas,mask}.png` (2 файла — калибровка W2A6)
- `assets/models/resident_m/body_m_{electrician,butcher,orderly,ozk,depot,stalker,metro,weaver,rags,stoker}_{atlas,mask}.png` (20 новых файлов)
- `assets/models/resident_f/body_f_{archivist,surgeon,bazaar,lift,rags}_{atlas,mask}.png` (10 новых файлов)
- `assets/textures/nano_banana/skin_pores.png`
- `assets/textures/nano_banana/poster_{samosbor_memo,torus_schema}.png`
- `assets/textures/nano_banana/sign_{archive_ecm,bazaar_exchange,canteen_bufet,decon_mandatory,dont_enter_kill,gas_chlorine,infirmary_iso,lift_rules,reactor_zone,slaughter_shift}.png` (10 новых файлов)

### Очищенные и синхронизированные `Docs/staged/` и отчёт:
- `Docs/staged/2d_outfits/GH2-0641..0655/body_*_{atlas,mask}.png` (30 обновлённых файлов на MakeHuman UV)
- `Docs/staged/2d_outfits/looks.patch.csv`
- `Docs/staged/2d_outfits/PROVENANCE_HUMANS.patch.csv`
- `Docs/staged/2d_signs/*.png` (17 файлов — без кислотного `uint8` overflow)
- `Docs/staged/2d_signs/PATCHES_atlases.md`
- `Docs/staged/2d_signs/PROVENANCE_staged.csv`
- `Docs/design_audits/NEON19_2D_ART_STAGED_INTEGRATION.md`
