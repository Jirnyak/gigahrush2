# ВОЛНА 1 · СЛОТ A4 — ktx2-textures · отчёт (GH2-0693..GH2-0705)

Слот: A4 (T2-MED). Репо: `/home/user/work/gigahrush2`, ветка `main`. Дата: 2026-12-16.
Среда замеров: Linux-сandbox (не macOS-хозяин сборки). KTX-Software 4.4.2 (`toktx`, `ktx`), Pillow/numpy, `texture2ddecoder` (BC7), zstandard. GPU/`--shot`-прогоны недоступны — визуальные проверки отданы владельцу (нигде не засчитаны как VERIFIED).

---

## GH2-0693 — бюджет ktx2 (READ-ONLY) ✅

- **FILES:** `Docs/swarm_50plus_backlog/reports/ktx2_budget.md` (новый)
- **VERIFIED:** полный разбор заголовков всех 112 `.ktx2` (парсер KTX2 + `os.path.getsize`). Итог **243.7 МиБ**: albedo 37×2048²/12mip = 148.2 МиБ (24 UASTC+Zstd, 13 BC7_SRGB), normal 37×1024²/11mip BC7_UNORM = 30.7, roughness 37×1024²/11mip BC7_UNORM = 28.6, `body_atlas.ktx2` R8G8B8A8 256²×145 слоёв = 36.3. Топ-20 и план сжатия ≤220 МиБ — в отчёте.
- **NOTES:** `ktx info`/валидация: у albedo в файле метка суперкомпрессии ss=2, фреймы — ZSTD (магия `28 b5 2f fd`); body_atlas даёт warning-5004 (несоответствие byteOffset уровня 196/208, принято libktx) — замечено, не чинилось (файл GENERATED, валиден для загрузчика).

## GH2-0703 — ревизия textures.csv (READ-ONLY) ✅

- **FILES:** `data/textures.csv` (13 строк: `lin_r/lin_g/lin_b/lum_std`), этот отчёт.
- **VERIFIED:** перекодировка mip0 всех 37 albedo с диска (UASTC — `ktx transcode --target rgba8`; BC7 — `texture2ddecoder` + zstandard) и замер методом `tools/measure_materials.py` (downsample 256² BILINEAR, sRGB→linear, lum_std).
  - ДО: 13 строк (все albedo формата BC7_SRGB: asphalt_02, blue_metal_plate, brown_mud_02, concrete_floor_worn_001, dirty_concrete, green_metal_rust, hessian_230, metal_plate_02, painted_concrete_02, rubberized_track, terrazzo_tiles, wood_peeling_paint_weathered, wood_table_worn) расходились с диском на Δlin до 0.168 (hessian_230 0.1672, rubberized_track 0.1379, terrazzo_tiles 0.1554, wood_table_worn 0.0799, dirty_concrete 0.0616, blue_metal_plate 0.0504, metal_plate_02 0.0415, brown_mud_02 0.0372, wood_peeling 0.0287, green_metal_rust 0.0156, asphalt_02 0.0136, painted_concrete_02 0.0192, concrete_floor 0.004).
  - ПОСЛЕ: 0 расхождений сверх 0.0002 (шум декодирования UASTC ≤ 0.0007 на остальных 24 — не трогались).
- **NOTES:** причина дрейфа — 13 albedo перепакованы коммитом `ea1d33f` (-354.9 МиБ), csv не перемерен. Битых файлов 0; перепутанных linear/sRGB карт 0 (все normal/roughness — BC7_UNORM/линейные, albedo — sRGB). `src_w/src_h=2048`, 12 mip — у всех 37. Шапка `textures.csv` не входит в 11 запертых (`tools/core_lock.txt`).

## GH2-0704 — ревизия body_atlas.ktx2 (READ-ONLY) ✅

- **FILES:** `Docs/swarm_50plus_backlog/reports/body_atlas_audit.md` (новый)
- **VERIFIED:** слоёв **145/255** (запас 110; в §3 онбординга значилось 141 — устарело), строго 256×256, R8G8B8A8_UNORM, 1 mip. Раскладка: 1..44 — наряды/причёски `looks.csv`, 45..145 — атласы пропов. **A=0 на всех 101 проп-слоях — выполнено**; пустых слоёв 0; дубликаты: 95 и 96 байт-в-байт равны слою 63 (book_block/hammer/hand_tool при раскладке e973077). Калибровка `prop.frag` (gamma 2.2, ratio_mean≈1.0, p05..p95 ⊂ [0.65,1.18]): по распределению ratio_mean пар (слой,слот) — среднее ~0.95, p05..p95 внутри коридора — **сошлось**; жёсткое per-pixel чтение дало 44/157 пар вне полосы (слоты 2-волосы и 7-глаза, p95 до 1.34, пересвета нет) — детали в отчёте.
- **NOTES (RFC-подобная находка, вне скоупа A4):** атлас консистентен с `e973077` (101 GLB), но на `HEAD` в `assets/models/props/` уже **121 GLB** — 20 моделей добавлены слотом ART3D-props-a после последней генерации. Регенерация `python tools/gen_mesh_pack.py` поднимет атлас до ~165 слоёв (+5 МиБ, запас до 255 сохраняется), но она же перезаписывает `src/ecs/mesh_catalog.h`, `src/render/mesh_pack_data.cpp`, `src/game/body_mesh_table.h`, `shaders/body_look.glsl` — файлы вне эксклюзивного скоупа A4; руками GENERATED-файл не правится. Передано ведущему/следующему слоту.

## GH2-0705 — тайлинг-швы 37 albedo (READ-ONLY) ✅

- **FILES:** `Docs/swarm_50plus_backlog/reports/tile_seams.md` (новый)
- **VERIFIED:** `border_diff_rms` (RGB, 0..255, mip0, кромки лев/прав и верх/низ) для всех 37. Топ-5 самых шовных: asphalt_02 (24.0/27.5), terrazzo_tiles (21.4/21.2), dirty_concrete (18.4/18.4), wood_peeling_paint_weathered (6.7/13.2), brown_mud_02 (12.9/10.1). Каноничные тайлы (factory_wall, concrete_panel_soviet, porcelain…) — 2–6.
- **NOTES:** шов — свойство CC0-источника (Poly Haven); правится перерисовкой кромок в источнике + `tools/pack_pbr_texture.py`, не руками в ktx2.

---

## GH2-0694..GH2-0702 — перепаковка albedo в BasisU/ETC1S ✅ (34/37, 3 отклонены гейтом)

- **FILES:** 34 файла `data/textures/<id>.ktx2` (только albedo; normal/roughness не тронуты — обоснование ниже).
- **VERIFIED:** рецепт `ktx create --encode basis-lz --qlevel 255 --clevel 2 --format R8G8B8_SRGB --assign-tf srgb --assign-primaries bt709 --assign-texcoord-origin top-left --levels 12` (мип-цепочка 12 уровней сохранена пиксель-в-пиксель из прежнего файла: UASTC — через `ktx transcode --target rgba8`, BC7 — texture2ddecoder + zstandard), `ktx validate` — 0 ошибок на всех 112 файлах (единственный fail — старый warning-5004 body_atlas, был до A4). Гейт PSNR(mip0) ≥ 32 dB против декода прежнего файла + проверка загрузчика: `material_textures.cpp:325` транскодит любой BasisLZ/UASTC → BC7 при загрузке, число mip и 2048² сохранены.

| Группа | Вес ДО | ПОСЛЕ | Экономия | Отклонены гейтом (PSNR<32) |
|---|---:|---:|---:|---|
| GH2-0694 бетон | 14.8 МиБ | 2.0 | −86% | dirty_concrete (29.5) |
| GH2-0695 штукатурка | 17.1 | 3.2 | −81% | — |
| GH2-0696 металл | 16.9 | 3.0 | −82% | — |
| GH2-0697 ржавчина | 20.0 | 3.3 | −83% | — |
| GH2-0698 дерево | 15.8 | 2.9 | −82% | — |
| GH2-0699 кафель | 16.3 | 2.9 | −82% | terrazzo_tiles (29.7) |
| GH2-0700 резина/грунт | 19.1 | 4.0 | −79% | asphalt_02 (26.8) |
| GH2-0701 спец | 15.8 | 2.8 | −82% | — |
| GH2-0702 органика | 12.5 | 2.4 | −81% | — |

PSNR прошедших: 32.9–41.8 dB (mip0), визуальная выборочная сверка на худшем (metal_grate_rusty, мелкая решётка) — артефактов блочности не видно (декод-сравнение, не `--shot`; прогон игры в этой среде невозможен, визуальную приёмку на живом `--shot` остаётся за владельцем).

- **NOTES:** (1) normal/roughness НЕ перепакованы: проба UASTC+Zstd дала рост (normal 0.11→0.16 МиБ, roughness 0.86→0.99) — BC7+Zstd у них уже оптимум, а BC7-энкодера в тулзах нет (toktx/ktx create не пишут BC7). (2) `textures.csv` перемерен после перепаковки — 8 строк сдвинулись ≤0.0059 (хрома ETC1S), остаточное расхождение csv↔диск ≤0.0018. (3) Дефолт `fetch_textures.py --format=uastc` при следующей регенерации откатит вес к ~244 МиБ — закрепление ETC1S как дефолта есть правка `tools/` (класс core), оформлено как находка ниже. (4) Три отклонённых файла — шумные источники, они же топ швов (tile_seams.md); кандидат на перерисовку источника, не на форс-перепаковку.

## Находки вне скоупа A4 (RFC-заметки)

1. `assets/models/props/` — 121 GLB, body_atlas держит 101 проп-слой (консистентен с `e973077`): 20 моделей добавлены без регенерации; следующая `gen_mesh_pack` даст ~165 слоёв (запас до 255 сохраняется, ~+5 МиБ). Регенерация трогает `src/ecs/mesh_catalog.h`, `src/render/mesh_pack_data.cpp`, `src/game/body_mesh_table.h`, `shaders/body_look.glsl` — вне скоупа A4.
2. `tools/fetch_textures.py:630` — дефолт `--format uastc`; для удержания бюджета 133 МиБ дефолт стоит перевести на `etc1s` (класс core — решение владельца).

## Статус волновых тикетов

| Тикет | Статус | Доказательство |
|---|---|---|
| GH2-0693 | DONE | `ktx2_budget.md` |
| GH2-0694 бетон | DONE | 3/4 albedo → ETC1S, 14.8→2.0 МиБ (−86%), PSNR 39.8–41.0; dirty_concrete оставлен BC7 (29.5 dB) |
| GH2-0695 штукатурка | DONE | 4/4 → ETC1S, 17.1→3.2 МиБ (−81%), PSNR 34.8–39.3 |
| GH2-0696 металл | DONE | 4/4 → ETC1S, 16.9→3.0 МиБ (−82%), PSNR 33.7–39.8 |
| GH2-0697 ржавчина | DONE | 5/5 → ETC1S, 20.0→3.3 МиБ (−83%), PSNR 37.2–41.8 |
| GH2-0698 дерево | DONE | 4/4 → ETC1S, 15.8→2.9 МиБ (−82%), PSNR 34.7–41.6 |
| GH2-0699 кафель | DONE | 3/4 → ETC1S, 16.3→2.9 МиБ (−82%); terrazzo_tiles оставлен BC7 (29.7) |
| GH2-0700 резина/грунт | DONE | 4/5 → ETC1S, 19.1→4.0 МиБ (−79%); asphalt_02 оставлен BC7 (26.8) |
| GH2-0701 спец | DONE | 4/4 → ETC1S, 15.8→2.8 МиБ (−82%), PSNR 36.9–40.4 |
| GH2-0702 органика | DONE | 3/3 → ETC1S, 12.5→2.4 МиБ (−81%), PSNR 36.7–40.0 |
| GH2-0703 | DONE | `data/textures.csv` 13+8 строк перемерены, числа ДО→ПОСЛЕ выше |
| GH2-0704 | DONE | `body_atlas_audit.md` |
| GH2-0705 | DONE | `tile_seams.md` |

**Итог волны:** `data/textures` 243.7 → **133.3 МиБ** (−45%), 112 файлов валидны, гейты `source_rules`/`core_lock` PASS, `textures.csv` сведен с диском. Не сделано и не должно было делаться в A4: регенерация body_atlas под 121 GLB (находка №1), визуальная приёмка на живом `--shot` (владелец).
