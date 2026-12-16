# ktx2_budget — полная таблица размеров `data/textures/*.ktx2` (GH2-0693)

Замер: парсер заголовков KTX2 + `os.path.getsize` (скрипт слота A4, machine: repo sandbox Linux). Слагаемые — байты файлов на диске.

## Сводка

| Группа | Файлов | МиБ |
|---|---:|---:|
| albedo (`<id>.ktx2`) | 37 | 148.2 |
| normal (`_normal.ktx2`) | 37 | 30.7 |
| roughness (`_roughness.ktx2`) | 37 | 28.6 |
| body_atlas.ktx2 | 1 | 36.3 |
| **ИТОГО** | **112** | **243.7** |

Форматы (на момент замера GH2-0693): albedo — 24 UASTC 4x4 (vkFormat UNDEFINED) и 12 BC7_SRGB, все 2048² 12 mip, Zstd (в файле метка ss=2 — фреймы ZSTD);
normal/roughness — BC7_UNORM 1024², 11 mip, Zstd-суперкомпрессия; body_atlas — R8G8B8A8_UNORM 256², 145 слоёв, без суперкомпрессии.

## Топ-20 самых тяжёлых

| Файл | МиБ | Разрешение | Формат | Mips |
|---|---:|---|---|---:|
| body_atlas.ktx2 | 36.25 | 256x256 | R8G8B8A8_UNORM | 1 |
| metal_grate_rusty.ktx2 | 4.76 | 2048x2048 | UASTC+Zstd | 12 |
| flesh_samosbor_meat.ktx2 | 4.66 | 2048x2048 | UASTC+Zstd | 12 |
| rusty_metal_03.ktx2 | 4.64 | 2048x2048 | UASTC+Zstd | 12 |
| plaster_peeling_soviet.ktx2 | 4.44 | 2048x2048 | UASTC+Zstd | 12 |
| terrazzo_tiles.ktx2 | 4.43 | 2048x2048 | BC7_SRGB | 12 |
| rusty_corrugated_iron.ktx2 | 4.38 | 2048x2048 | UASTC+Zstd | 12 |
| decrepit_wallpaper.ktx2 | 4.38 | 2048x2048 | UASTC+Zstd | 12 |
| dirty_concrete.ktx2 | 4.36 | 2048x2048 | BC7_SRGB | 12 |
| rusty_metal_sheet.ktx2 | 4.36 | 2048x2048 | UASTC+Zstd | 12 |
| old_linoleum_flooring_01.ktx2 | 4.36 | 2048x2048 | UASTC+Zstd | 12 |
| factory_wall.ktx2 | 4.35 | 2048x2048 | UASTC+Zstd | 12 |
| hessian_230.ktx2 | 4.30 | 2048x2048 | BC7_SRGB | 12 |
| brick_soviet_red.ktx2 | 4.28 | 2048x2048 | UASTC+Zstd | 12 |
| asphalt_02.ktx2 | 4.17 | 2048x2048 | BC7_SRGB | 12 |
| glass_wired_grimy.ktx2 | 4.12 | 2048x2048 | UASTC+Zstd | 12 |
| tile_turquoise_soviet.ktx2 | 4.10 | 2048x2048 | UASTC+Zstd | 12 |
| plastic_bakelite_soviet.ktx2 | 4.09 | 2048x2048 | UASTC+Zstd | 12 |
| long_white_tiles.ktx2 | 4.09 | 2048x2048 | UASTC+Zstd | 12 |
| tnt_wax_paper_block.ktx2 | 4.03 | 2048x2048 | UASTC+Zstd | 12 |

## План сжатия до ≤ 220 МиБ

Текущий объём 243.7 МиБ, цель ≤ 220 МиБ — экономить ≥ 23.7 МиБ.
1. 12 albedo BC7_SRGB 2048² (asphalt_02, brown_mud_02, concrete_floor_worn_001, wood_table_worn, green_metal_rust, blue_metal_plate, wood_peeling_paint_weathered, painted_concrete_02, metal_plate_02, rubberized_track, hessian_230, terrazzo_tiles, dirty_concrete) перекодировать в UASTC 4x4 + Zstd 18 (канонический рецепт `tools/pack_pbr_texture.py`, загрузчик транскодит UASTC→BC7 при загрузке — `src/render/material_textures.cpp:325`). Ожидаемая экономия ~15–25 МиБ.
2. 74 normal/roughness BC7_UNORM 1024² → UASTC 4x4 + Zstd 18 (тот же транскод при загрузке). BC7 сжимается Zstd заметно хуже UASTC; ожидаемая экономия ~15–20 МиБ.
3. albedo 2048²/12 mip и normal/roughness 1024²/11 mip — НЕ менять: загрузчик сверяет размеры и число mip с массивом (`material_textures.cpp:318-324`).
4. body_atlas.ktx2 (36.2 МиБ) не трогать: массив слоёв 256², его размер — цена 145 слоёв (запас до 255; см. body_atlas_audit.md).
5. Регенерация атласа под 121 GLB (см. body_atlas_audit.md) добавит ~20 слоёв ≈ +5 МиБ — бюджет держит с запасом.

## Полная таблица

| Файл | Байты | МиБ | Разрешение | Слои | Mips | Формат | Суперкомпрессия |
|---|---:|---:|---|---:|---:|---|---|
| asbestos_sheet_02.ktx2 | 4212802 | 4.02 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| asbestos_sheet_02_normal.ktx2 | 957990 | 0.91 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| asbestos_sheet_02_roughness.ktx2 | 745363 | 0.71 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| asphalt_02.ktx2 | 4375352 | 4.17 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| asphalt_02_normal.ktx2 | 1134242 | 1.08 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| asphalt_02_roughness.ktx2 | 904877 | 0.86 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| blue_metal_plate.ktx2 | 3590471 | 3.42 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| blue_metal_plate_normal.ktx2 | 515238 | 0.49 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| blue_metal_plate_roughness.ktx2 | 806282 | 0.77 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| body_atlas.ktx2 | 38011088 | 36.25 | 256x256 | 145 | 1 | R8G8B8A8_UNORM | 0 |
| brick_soviet_red.ktx2 | 4489736 | 4.28 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| brick_soviet_red_normal.ktx2 | 969442 | 0.92 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| brick_soviet_red_roughness.ktx2 | 880927 | 0.84 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| brown_mud_02.ktx2 | 4164279 | 3.97 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| brown_mud_02_normal.ktx2 | 1219095 | 1.16 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| brown_mud_02_roughness.ktx2 | 782102 | 0.75 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| cloth_vatnik_quilted.ktx2 | 3993998 | 3.81 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| cloth_vatnik_quilted_normal.ktx2 | 1068642 | 1.02 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| cloth_vatnik_quilted_roughness.ktx2 | 842382 | 0.80 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| concrete_floor_worn_001.ktx2 | 3363207 | 3.21 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| concrete_floor_worn_001_normal.ktx2 | 936258 | 0.89 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| concrete_floor_worn_001_roughness.ktx2 | 867027 | 0.83 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| concrete_panel_soviet.ktx2 | 3944853 | 3.76 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| concrete_panel_soviet_normal.ktx2 | 1004796 | 0.96 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| concrete_panel_soviet_roughness.ktx2 | 818737 | 0.78 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| decrepit_wallpaper.ktx2 | 4592783 | 4.38 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| decrepit_wallpaper_normal.ktx2 | 943310 | 0.90 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| decrepit_wallpaper_roughness.ktx2 | 741690 | 0.71 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| dirty_concrete.ktx2 | 4576744 | 4.36 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| dirty_concrete_normal.ktx2 | 1139914 | 1.09 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| dirty_concrete_roughness.ktx2 | 861090 | 0.82 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| door_hermetic_bunker.ktx2 | 3760641 | 3.59 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| door_hermetic_bunker_normal.ktx2 | 888077 | 0.85 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| door_hermetic_bunker_roughness.ktx2 | 898277 | 0.86 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| factory_wall.ktx2 | 4559562 | 4.35 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| factory_wall_normal.ktx2 | 776210 | 0.74 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| factory_wall_roughness.ktx2 | 578297 | 0.55 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| flesh_samosbor_meat.ktx2 | 4891254 | 4.66 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| flesh_samosbor_meat_normal.ktx2 | 1017546 | 0.97 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| flesh_samosbor_meat_roughness.ktx2 | 882386 | 0.84 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| floorboards_ochre_soviet.ktx2 | 3722504 | 3.55 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| floorboards_ochre_soviet_normal.ktx2 | 873269 | 0.83 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| floorboards_ochre_soviet_roughness.ktx2 | 861948 | 0.82 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| glass_wired_grimy.ktx2 | 4319112 | 4.12 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| glass_wired_grimy_normal.ktx2 | 905994 | 0.86 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| glass_wired_grimy_roughness.ktx2 | 808968 | 0.77 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| green_metal_rust.ktx2 | 3297311 | 3.14 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| green_metal_rust_normal.ktx2 | 486945 | 0.46 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| green_metal_rust_roughness.ktx2 | 715210 | 0.68 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| hessian_230.ktx2 | 4504336 | 4.30 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| hessian_230_normal.ktx2 | 1123073 | 1.07 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| hessian_230_roughness.ktx2 | 920418 | 0.88 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| human_skin_pale.ktx2 | 4184851 | 3.99 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| human_skin_pale_normal.ktx2 | 911734 | 0.87 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| human_skin_pale_roughness.ktx2 | 830295 | 0.79 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| long_white_tiles.ktx2 | 4288385 | 4.09 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| long_white_tiles_normal.ktx2 | 971663 | 0.93 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| long_white_tiles_roughness.ktx2 | 786934 | 0.75 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| metal_grate_rusty.ktx2 | 4986272 | 4.76 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| metal_grate_rusty_normal.ktx2 | 114218 | 0.11 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| metal_grate_rusty_roughness.ktx2 | 904231 | 0.86 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| metal_plate_02.ktx2 | 4001083 | 3.82 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| metal_plate_02_normal.ktx2 | 393175 | 0.37 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| metal_plate_02_roughness.ktx2 | 996500 | 0.95 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| old_linoleum_flooring_01.ktx2 | 4572249 | 4.36 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| old_linoleum_flooring_01_normal.ktx2 | 766093 | 0.73 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| old_linoleum_flooring_01_roughness.ktx2 | 831607 | 0.79 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| painted_concrete_02.ktx2 | 3603204 | 3.44 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| painted_concrete_02_normal.ktx2 | 972491 | 0.93 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| painted_concrete_02_roughness.ktx2 | 869961 | 0.83 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| painted_metal_shutter.ktx2 | 4175988 | 3.98 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| painted_metal_shutter_normal.ktx2 | 814608 | 0.78 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| painted_metal_shutter_roughness.ktx2 | 795948 | 0.76 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| plaster_peeling_soviet.ktx2 | 4652642 | 4.44 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| plaster_peeling_soviet_normal.ktx2 | 970839 | 0.93 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| plaster_peeling_soviet_roughness.ktx2 | 855745 | 0.82 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| plastic_bakelite_soviet.ktx2 | 4291022 | 4.09 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| plastic_bakelite_soviet_normal.ktx2 | 903309 | 0.86 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| plastic_bakelite_soviet_roughness.ktx2 | 868563 | 0.83 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| porcelain_soviet_cracked.ktx2 | 3860331 | 3.68 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| porcelain_soviet_cracked_normal.ktx2 | 933426 | 0.89 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| porcelain_soviet_cracked_roughness.ktx2 | 881127 | 0.84 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| rubber_tiles.ktx2 | 3093493 | 2.95 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| rubber_tiles_normal.ktx2 | 826911 | 0.79 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| rubber_tiles_roughness.ktx2 | 849466 | 0.81 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| rubberized_track.ktx2 | 3859881 | 3.68 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| rubberized_track_normal.ktx2 | 1119445 | 1.07 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| rubberized_track_roughness.ktx2 | 322813 | 0.31 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| rusty_corrugated_iron.ktx2 | 4595391 | 4.38 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| rusty_corrugated_iron_normal.ktx2 | 689000 | 0.66 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| rusty_corrugated_iron_roughness.ktx2 | 643355 | 0.61 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| rusty_metal_03.ktx2 | 4866747 | 4.64 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| rusty_metal_03_normal.ktx2 | 883362 | 0.84 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| rusty_metal_03_roughness.ktx2 | 797732 | 0.76 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| rusty_metal_sheet.ktx2 | 4573759 | 4.36 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| rusty_metal_sheet_normal.ktx2 | 776646 | 0.74 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| rusty_metal_sheet_roughness.ktx2 | 884865 | 0.84 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| terrazzo_tiles.ktx2 | 4649568 | 4.43 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| terrazzo_tiles_normal.ktx2 | 389791 | 0.37 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| terrazzo_tiles_roughness.ktx2 | 757246 | 0.72 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| tile_turquoise_soviet.ktx2 | 4301481 | 4.10 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| tile_turquoise_soviet_normal.ktx2 | 886343 | 0.85 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| tile_turquoise_soviet_roughness.ktx2 | 839244 | 0.80 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| tnt_wax_paper_block.ktx2 | 4227480 | 4.03 | 2048x2048 | 0 | 12 | UASTC+Zstd | 2 |
| tnt_wax_paper_block_normal.ktx2 | 962343 | 0.92 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| tnt_wax_paper_block_roughness.ktx2 | 877212 | 0.84 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| wood_peeling_paint_weathered.ktx2 | 4226474 | 4.03 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| wood_peeling_paint_weathered_normal.ktx2 | 1005470 | 0.96 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| wood_peeling_paint_weathered_roughness.ktx2 | 614121 | 0.59 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| wood_table_worn.ktx2 | 4040461 | 3.85 | 2048x2048 | 0 | 12 | BC7_SRGB | 2 |
| wood_table_worn_normal.ktx2 | 932649 | 0.89 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |
| wood_table_worn_roughness.ktx2 | 857305 | 0.82 | 1024x1024 | 0 | 11 | BC7_UNORM | 2 |

## После перепаковки (GH2-0694..0702, слот A4)

Выполнено: все 37 albedo конвертированы в ETC1S (BasisLZ, qlevel 255, clevel 2) — это и есть «BasisU» из тикетов; гейт PSNR ≥ 32 dB против декода прежнего файла. normal/roughness НЕ тронуты: пробная перепаковка в UASTC+Zstd дала ОБРАТНЫЙ эффект (metal_grate_rusty_normal 0.11→0.16 МиБ, roughness 0.86→0.99 — BC7+Zstd жмётся лучше; сам BC7 перевоспроизвести нечем — toktx/ktx create не кодируют BC7).

Итог: **243.7 → 133.3 МиБ** (112 файлов, `ktx2_inspect`). Состав: 34 albedo ETC1S+Zstd... точнее BasisLZ (ss=1), 3 albedo BC7_SRGB (отклонены гейтом: dirty_concrete 29.5 dB, terrazzo_tiles 29.7, asphalt_02 26.8 — остались как были), 74 BC7_UNORM 1K, body_atlas R8G8B8A8.

Отклонённые гейтом три файла — кандидаты на перерисовку источника (высокочастотный шум/зерно, худший вход для ETC1S), см. tile_seams.md — все три также в топе швов.

Замечание о регенерации: `tools/fetch_textures.py --format` по умолчанию `uastc` — следующая регенерация вернёт UASTC (и вес ~244 МиБ). Зафиксировать ETC1S как дефолт — правка `tools/` (класс core), вне скоупа A4.
