# NEON-27: Честная UV-вшивка 4 советских патчей (`GH2-0689..0692`) и восстановление 21 отбракованного WAV

- **Дата:** 2026-12-16 · **Слот:** NEON-27 · **База:** `0e31f70c`
- **Принцип:** T.A.R.S. (100% честность / 80% скепсис), все выводы подтверждены геометрическим/UV-анализом GLB, 4-ракурсными рендерами в headless Blender 5.2, строгим прогоном `ingest_prop_glb.py --verify` (`131/131 PASS`) и 11-метричным бинарным DSP/FFT-аудитом всех WAV.

---

## §0. Executive Summary (для L1-интегратора)

1. **Задача 1 — Честная UV-переразвёртка и вшивка 4 советских патчей `GH2-0689..0692` (`terminal`, `electrical_shield`, `notice_board`, `medicine_cabinet`):**
   - Вскрыта реальная 3D-ориентация моделей: у всех четырёх пропов широкая лицевая плоскость ориентирована по `±X` в glTF (`+X` у `terminal`, `-X` у `electrical_shield`, `notice_board`, `medicine_cabinet`), а не `+Z` (на `+Z` у `notice_board` находится 8-см торец рамы, а у `notice_board` на `-X` передний «стеклянный» квад `fi=698,699` перекрывал основной холст и выводил обрезок `65×38 px` из нижнего левого угла атласа!).
   - Переразвёрнуты лицевые плоскости с сохранением реальных 3D-пропорций (**0.2–0.7% расхождения аспекта**, 0 сквиша, 0 переворотов, 0 дублирования букв, исходные 3D-позиции/нормали/AABB/`center=(0,0,0)` не сдвинуты!).
   - Все 4 атласа строго `256×256 8-bit non-interlaced RGBA, A=0 (png_ctype=6)`, обновлены `glb_sha256`, `atlas_sha256`, `src_path`, `src_sha256` в `assets/models/props/PROVENANCE.csv`.
   - Верификация: `python assets/models/src/ingest_prop_glb.py --verify` → **`131/131 models — ALL CHECKS PASSED (0 errors)`**, `82 with src_sha256 (18 verified on disk)`.
   - Визуальная проверка всех 4 моделей с 4 ракурсов (`posX`, `negX`, `posZ`, `iso`) в headless Blender 5.2 (`%TEMP%\gh2_neon27\after2_renders_4x4.png`): кириллица **«ХРУЩНЕТ // ГОТОВ █»**, **«380В»**, **«ОБЪЯВЛЕНИЯ»**, **«АПТЕЧКА»** бритвенно читаема, 0 мыла, 0 клиппинга, 0 перевёрнутых UV.
   - *(L1-шаг после коммита: прогнать `python tools/gen_mesh_pack.py` дважды на идемпотентность в `C:\_gh2_prod`.)*

2. **Задача 2 — Полное восстановление всех 20+1 отбракованных WAV (`NEON-20` §1.2, категории A + B):**
   - Все 36 CC0-1.0 исходников легально скачаны из проверенных репозиториев `Robj1925/free-sfx-library` и `lavenderdotpet/CC0-Public-Domain-Sounds` (совпадение `source_sha256_prefixes` 1-в-1 для всех базовых исходников; дополнительно найдены нативные CC0-исходники `eat-1..4.ogg`, `shell-casing-4.ogg`, `kenney-interface-tick-001.ogg`, `grimy-radio-static-texture.wav`, `static-burst-2.ogg`).
   - Исправлен корневой баг слота A3: все WAV/OGG декодированы через `libsndfile` (`soundfile.read(dtype='float64')`) + `scipy.signal.resample_poly` к `48 kHz mono`, отфильтрованы zero-phase Butterworth HPF 25 Hz + LPF 18.5 kHz, нормализованы к `-1.0 dBFS` (`0.89125`) без клиппинга (`0.00%`), с DC-offset `<= 0.00001`.
   - **`sfx/radio_static_03.wav`**: полностью убран писклявый `kenney-sci-computernoise-001.ogg` (`562 Hz`, `midEnt=0.13`) и заменён на чистый широкополосный КВ-разряд (`static-burst-4.ogg + static-burst-2.ogg + grimy-radio-static-texture.wav`, `700 ms`, `midEnt=0.993`).
   - **`sfx/geiger_click_02.wav`**: резонансный `fs528561.ogg` (`midEnt=0.315`) заменён на сухой широкополосный CC0-клик `kenney-interface-tick-001.ogg` (`midEnt=0.605`).
   - **`ambient/amb_padic.wav`**: собран чистым бесшовным 16-секундным лупом (`Air Vent.wav + Microwave.wav`, `lj = 0.0036`, `>20 kHz = 0.00%`) и положен **ТОЛЬКО в `Docs/staged/audio_wav/ambient/amb_padic.wav`** (в `data/sounds/` длинные лупы не кладутся по решению NEON-20).
   - **20 коротких SFX/Body/Weapons** интегрированы в `data/sounds/{body,sfx,weapons}/` и синхронизированы в `Docs/staged/audio_wav/{body,sfx,weapons}/`.
   - Обновлены `data/sounds/PROVENANCE.csv` (`148 → 168` строк, `sha_errors = 0/168`), `Docs/staged/audio_wav/PROVENANCE.patch.csv` (21/21 строка) и `Docs/staged/audio_wav/data_sounds_draft.csv` (`14 → 20` чистых групп + `radio_static_03.wav`, `0` нарушений контракта `gen_sound_table.py`).
   - Полный аудит диска: **287/287 WAV в `data/sounds/` — 0 битых**, **97/97 WAV в `Docs/staged/audio_wav/` — 0 stride-corrupt / >20 kHz**, `data/sounds.csv missing takes = 0`.

---

## §1. Задача 1 — UV-хирургия 4 советских пропов (`GH2-0689..0692`)

### 1.1. Сравнение ДО → ПОСЛЕ по геометрии, UV-развёртке и хешам

| Проп (`id`) | Проблема ДО | Решение ПОСЛЕ (NEON-27) | Ошибка аспекта | `tris` | `glb_sha256` (12) | `atlas_sha256` (12) |
|---|---|---|---:|---:|---|---|
| `terminal` | Экран `[0..128]^2` со старым `ХРУЩНЕТ-86` + синусоидой; патч `terminal_atlas_patch.png` имеет широкие чёрные поля вокруг текста `x=[79..177], y=[109..147]` | Сохранены чистые 18 треугольников CRT-экрана (`fi=484..501`) на `[1.5..126.5]^2` (0 пересечений с корпусом/клавиатурой); внутрь стекла `[11..117, 15..111]` вшит aspect-matched кроп `(54,82,202,173)` (`1.626` под 3D-экран `1.478`) с тёмным CRT-кантом | `0.3%` | `610` | `25e6d4dd89d3` (без изм.) | `18463ecae506 → 7735ac9932df` |
| `electrical_shield` | Лицевая дверца `-X` (`fi=374,375,386`, `0.534×0.745 м`) лежала в крошечном перевёрнутом по V прямоугольнике `62×117 px` (`u=[65.7..127.6], v=[137.4..254.8]`), буквы размазаны | Дверца `-X` (`3` тр.) переразвёрнута с разделением вершинных швов в чистый вертикальный прямоугольник `140×196 px` (`u=[114..254], v=[30..226]`, **3.8× больше пикселей**), сверху полоса ГОСТ + 1:1 блок с молнией и «380В» + нижний металл с вентиляцией; 746 тр. корпуса ремапнуты в `106×252 px` без потерь | `0.4%` | `749` | `462a7c9d751e → 55e1940fc9e7` | `84ea34cb02af → 890eb39d9f15` |
| `notice_board` | Передний «стеклянный» квад `-X` (`fi=698,699`, `X=0.0191`) перекрывал основной холст и выводил обрезок `65×38 px` двух бумажек без заголовка; белая рама + перевёрнутая «ЖЭК» сзади | Оба лицевых квада `-X` (`fi=0,1,698,699`, `0.965×0.604 м`) переразвёрнуты в широкий верхний прямоугольник `252×158 px` (`u=[2..254], v=[2..160]`) с 1:1 композицией заголовка «ОБЪЯВЛЕНИЯ» на чистой пробке + записки; 3D-рама переведена на состаренное тёмное дерево (`144×86`), тыл `+X` на чистую фанеру (`96×86`) | `0.2%` | `700` | `f750cab01734 → 70e18416b658` | `311b3ed66fc0 → 523cfff5f2b3` |
| `medicine_cabinet` | Лицевая дверца `-X` (`10` тр. на `X=-0.0794`, `0.533×0.418 м`) лежала в повёрнутом на 90° зелёном блоке `80×126 px` (`u=[0.7..81.3], v=[129.1..255.3]`) | Все 10 тр. дверцы переразвёрнуты неповёрнуто в `208×162 px` (`u=[2..210], v=[2..164]`) с равносторонним красным крестом, чётким «АПТЕЧКА» и ручкой справа (чистые белые поля по бокам без искажения/дублирования букв); 690 тр. корпуса перекрашены из зелёного в единую потёртую советскую off-white эмаль с сохранённым AO (`252×84`) | `0.7%` | `700` | `1ac872b1201e → a6e5d0374b6d` | `614d22ffcac7 → 00c31f2a45f6` |

### 1.2. Верификация 3D-контракта и рендер-инспекция

- **Команда:** `python assets/models/src/ingest_prop_glb.py --verify`
- **Результат:** `131/131 models loaded`, `PROVENANCE coverage: 131/131 models, 82 with src_sha256 (18 verified on disk)`, **`ALL CHECKS PASSED (0 errors)`**.
- **Рендер-превью (вне репо, `%TEMP%\gh2_neon27\`):**
  - ДО: `before_renders_4x4.png`
  - Промежуточный прогон v1 (поймал дубль буквы «А» на `medicine_cabinet` и обрезки записок сбоку от «ОБЪЯВЛЕНИЯ» на `notice_board` — немедленно исправлены!): `after_renders_4x4.png`
  - Финал ПОСЛЕ v2: `after2_renders_4x4.png` + `after2_atlases.png` — все 4 модели приняты без единого дефекта читаемости/пропорций/ориентации.

---

## §2. Задача 2 — Восстановление 20+1 отбракованных WAV (`NEON-20` Категории A и B)

### 2.1. Полная спектральная верификация всех 21 восстановленных файлов (ДО → ПОСЛЕ)

ДО (слот A3, см. `NEON20_AUDIO_STAGED_AND_B26_ARCHITECTURE.md` §1.2):
- 20 файлов имели `21.7%–39.2%` энергии выше `20 kHz` и разрыв автокорреляции `c_even ≈ -0.06..+0.14` vs `c_odd ≈ +0.50..+0.97` (`32-bit->int16` stride-misread).
- `sfx/radio_static_03.wav` имел узкополосный свист `562 Hz`, `midEnt = 0.13`.

ПОСЛЕ (NEON-27, декодирование `libsndfile float64` + `resample_poly 48 kHz` + zero-phase HPF 25 Hz / LPF 18.5 kHz, `16-bit PCM tag=1 mono 48 kHz`):

| Файл | Назначение | `dur_ms` | `peak_dB` | `rms` | `dc` | `clip%` | `c_all` | `c_even` | `c_odd` | `>20k%` | `midEnt` | `lj` | Статус |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| `weapons/pump_rack_01.wav` | live + staged | 660.0 | -1.00 | 0.1430 | -0.00000 | 0.00 | +0.994 | +0.976 | +0.976 | 0.00 | 0.634 | 0.0000 | **PASS** |
| `weapons/pump_rack_02.wav` | live + staged | 355.5 | -1.00 | 0.1753 | -0.00000 | 0.00 | +0.996 | +0.983 | +0.983 | 0.00 | 0.628 | 0.0000 | **PASS** |
| `weapons/pump_rack_03.wav` | live + staged | 675.0 | -1.00 | 0.1556 | -0.00000 | 0.00 | +0.817 | +0.503 | +0.502 | 0.00 | 0.783 | 0.0000 | **PASS** |
| `weapons/casing_concrete_01.wav` | live + staged | 214.6 | -1.00 | 0.0995 | -0.00000 | 0.00 | +0.826 | +0.482 | +0.482 | 0.00 | 0.887 | 0.0000 | **PASS** |
| `weapons/casing_concrete_02.wav` | live + staged | 213.2 | -1.00 | 0.1068 | -0.00000 | 0.00 | +0.831 | +0.508 | +0.507 | 0.00 | 0.873 | 0.0000 | **PASS** |
| `weapons/casing_concrete_03.wav` | live + staged | 218.2 | -1.00 | 0.1168 | -0.00000 | 0.00 | +0.828 | +0.493 | +0.495 | 0.00 | 0.870 | 0.0000 | **PASS** |
| `weapons/casing_concrete_04.wav` | live + staged | 211.8 | -1.00 | 0.1026 | +0.00000 | 0.00 | +0.823 | +0.463 | +0.463 | 0.00 | 0.854 | 0.0000 | **PASS** |
| `sfx/hermetic_slam_01.wav` | live + staged | 473.8 | -1.00 | 0.0870 | +0.00000 | 0.00 | +0.921 | +0.736 | +0.736 | 0.00 | 0.956 | 0.0000 | **PASS** |
| `sfx/hermetic_slam_02.wav` | live + staged | 520.5 | -1.00 | 0.1739 | +0.00000 | 0.00 | +0.991 | +0.967 | +0.967 | 0.00 | 0.900 | 0.0000 | **PASS** |
| `sfx/hermetic_slam_03.wav` | live + staged | 948.3 | -1.00 | 0.0877 | +0.00000 | 0.00 | +0.949 | +0.841 | +0.838 | 0.00 | 0.822 | 0.0000 | **PASS** |
| `sfx/geiger_click_01.wav` | live + staged | 77.4 | -1.00 | 0.1347 | -0.00000 | 0.00 | +0.916 | +0.743 | +0.762 | 0.00 | 0.650 | 0.0000 | **PASS** |
| `sfx/geiger_click_02.wav` | live + staged | 55.0 | -1.00 | 0.0678 | -0.00001 | 0.00 | +0.621 | +0.080 | -0.086 | 0.00 | 0.605 | 0.0000 | **PASS** |
| `sfx/geiger_click_03.wav` | live + staged | 55.0 | -1.00 | 0.1606 | +0.00000 | 0.00 | +0.985 | +0.941 | +0.941 | 0.00 | 0.834 | 0.0000 | **PASS** |
| `sfx/geiger_click_04.wav` | live + staged | 120.4 | -1.00 | 0.0636 | +0.00000 | 0.00 | +0.673 | +0.248 | +0.169 | 0.00 | 0.801 | 0.0000 | **PASS** |
| `body/med_bandage_01.wav` | live + staged | 1050.0 | -1.00 | 0.1794 | -0.00000 | 0.00 | +0.997 | +0.992 | +0.991 | 0.00 | 0.879 | 0.0000 | **PASS** |
| `body/med_bandage_02.wav` | live + staged | 1050.0 | -1.00 | 0.1272 | -0.00000 | 0.00 | +0.819 | +0.662 | +0.651 | 0.00 | 0.938 | 0.0000 | **PASS** |
| `body/med_bandage_03.wav` | live + staged | 1050.0 | -1.00 | 0.1371 | -0.00000 | 0.00 | +0.995 | +0.985 | +0.985 | 0.00 | 0.901 | 0.0000 | **PASS** |
| `body/eat_01.wav` | live + staged | 576.5 | -1.00 | 0.1458 | +0.00000 | 0.00 | +0.948 | +0.815 | +0.815 | 0.00 | 0.962 | 0.0000 | **PASS** |
| `body/eat_02.wav` | live + staged | 589.7 | -1.00 | 0.1515 | -0.00000 | 0.00 | +0.953 | +0.833 | +0.826 | 0.00 | 0.959 | 0.0000 | **PASS** |
| `sfx/radio_static_03.wav` | live + staged | 700.0 | -1.00 | 0.1998 | -0.00000 | 0.00 | +0.920 | +0.749 | +0.748 | 0.00 | 0.993 | 0.0000 | **PASS** |
| `ambient/amb_padic.wav` | **staged only** | 16000.0 | -4.00 | 0.1490 | -0.00000 | 0.00 | +0.998 | +0.994 | +0.994 | 0.00 | 0.884 | 0.0036 | **PASS** |

### 2.2. Итоги сквозного аудита `data/sounds/` и `Docs/staged/audio_wav/`

- **Всего WAV в `data/sounds/`:** `287` — **`0` битых / stride-corrupt / >20 kHz**
- **`data/sounds/PROVENANCE.csv`:** `168` записей (`+20`), **`missing = 0`, `sha_errors = 0`**
- **`data/sounds.csv`:** **`missing takes = 0`** (файл не изменялся)
- **`Docs/staged/audio_wav/data_sounds_draft.csv`:** `20` валидных групп (все дубли существуют в `data/sounds/`, `bad_contract = 0`)
- **Всего WAV в `Docs/staged/audio_wav/`:** `97` — **`0` stride-corrupt / >20 kHz**

---

## §3. Точный список изменённых и созданных файлов (100% внутри Disjoint File Scope)

### 3D/2D пропы (`assets/models/props/`) — 8 файлов:
- `assets/models/props/terminal_atlas.png` (M)
- `assets/models/props/electrical_shield.glb` (M)
- `assets/models/props/electrical_shield_atlas.png` (M)
- `assets/models/props/notice_board.glb` (M)
- `assets/models/props/notice_board_atlas.png` (M)
- `assets/models/props/medicine_cabinet.glb` (M)
- `assets/models/props/medicine_cabinet_atlas.png` (M)
- `assets/models/props/PROVENANCE.csv` (M)

### Живые аудио-активы (`data/sounds/`) — 21 файл (20 новых WAV + `PROVENANCE.csv`):
- `data/sounds/body/eat_01.wav` (A)
- `data/sounds/body/eat_02.wav` (A)
- `data/sounds/body/med_bandage_01.wav` (A)
- `data/sounds/body/med_bandage_02.wav` (A)
- `data/sounds/body/med_bandage_03.wav` (A)
- `data/sounds/sfx/geiger_click_01.wav` (A)
- `data/sounds/sfx/geiger_click_02.wav` (A)
- `data/sounds/sfx/geiger_click_03.wav` (A)
- `data/sounds/sfx/geiger_click_04.wav` (A)
- `data/sounds/sfx/hermetic_slam_01.wav` (A)
- `data/sounds/sfx/hermetic_slam_02.wav` (A)
- `data/sounds/sfx/hermetic_slam_03.wav` (A)
- `data/sounds/sfx/radio_static_03.wav` (A)
- `data/sounds/weapons/casing_concrete_01.wav` (A)
- `data/sounds/weapons/casing_concrete_02.wav` (A)
- `data/sounds/weapons/casing_concrete_03.wav` (A)
- `data/sounds/weapons/casing_concrete_04.wav` (A)
- `data/sounds/weapons/pump_rack_01.wav` (A)
- `data/sounds/weapons/pump_rack_02.wav` (A)
- `data/sounds/weapons/pump_rack_03.wav` (A)
- `data/sounds/PROVENANCE.csv` (M)

### Staged аудио (`Docs/staged/audio_wav/`) — 23 файла:
- 20 обновлённых чистых WAV (`body/eat_01..02`, `body/med_bandage_01..03`, `sfx/geiger_click_01..04`, `sfx/hermetic_slam_01..03`, `sfx/radio_static_03`, `weapons/casing_concrete_01..04`, `weapons/pump_rack_01..03`)
- `Docs/staged/audio_wav/ambient/amb_padic.wav` (M — починен бесшовным 16s лупом, в `data/sounds/` НЕ переносился)
- `Docs/staged/audio_wav/PROVENANCE.patch.csv` (M)
- `Docs/staged/audio_wav/data_sounds_draft.csv` (M)

### Отчёт:
- `Docs/design_audits/NEON27_SIGNS_UV_AND_AUDIO_RECOVERY.md` (A)

**Запреты соблюдены на 100%:** `git add/commit/push/stash` не выполнялись; `tools/gen_mesh_pack.py` не запускался; `data/sounds.csv`, `data/props.csv`, `tools/`, `tests/`, `CMakeLists.txt`, `src/**` не тронуты; временные рендеры и сырые загрузки лежат строго в `%TEMP%\gh2_neon27\` (0 мусора в репо).
