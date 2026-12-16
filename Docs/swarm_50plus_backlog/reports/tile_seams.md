# tile_seams — 2×2 тайлинг-швы 37 albedo (GH2-0705)

Метрика `border_diff_rms`: среднеквадратичное отклонение (0..255, RGB, mip 0) между левой и правой кромками (`lr`) и верхней/нижней (`tb`). Чем меньше — тем незаметнее шов при тайлинге.

| id | border_diff_rms lr | tb |
|---|---:|---:|
| asphalt_02 | 24.0 | 27.5 |
| terrazzo_tiles | 21.4 | 21.2 |
| dirty_concrete | 18.4 | 18.4 |
| wood_peeling_paint_weathered | 6.7 | 13.2 |
| brown_mud_02 | 12.9 | 10.1 |
| old_linoleum_flooring_01 | 12.7 | 12.2 |
| hessian_230 | 12.4 | 11.9 |
| decrepit_wallpaper | 11.4 | 7.7 |
| rubberized_track | 11.1 | 10.6 |
| rubber_tiles | 10.6 | 2.4 |
| metal_grate_rusty | 9.7 | 10.1 |
| wood_table_worn | 5.1 | 9.7 |
| plaster_peeling_soviet | 6.8 | 7.4 |
| flesh_samosbor_meat | 6.2 | 6.8 |
| metal_plate_02 | 6.0 | 6.6 |
| asbestos_sheet_02 | 6.3 | 5.0 |
| rusty_metal_sheet | 6.0 | 5.3 |
| rusty_corrugated_iron | 5.3 | 3.9 |
| brick_soviet_red | 3.7 | 5.2 |
| painted_metal_shutter | 4.9 | 3.9 |
| rusty_metal_03 | 4.8 | 3.7 |
| long_white_tiles | 4.2 | 4.5 |
| plastic_bakelite_soviet | 3.8 | 4.0 |
| human_skin_pale | 3.3 | 4.0 |
| concrete_floor_worn_001 | 3.6 | 3.9 |
| factory_wall | 2.2 | 3.6 |
| painted_concrete_02 | 3.3 | 3.5 |
| concrete_panel_soviet | 2.9 | 3.1 |
| tnt_wax_paper_block | 2.6 | 2.7 |
| blue_metal_plate | 2.0 | 2.7 |
| glass_wired_grimy | 2.6 | 2.4 |
| porcelain_soviet_cracked | 2.3 | 2.5 |
| green_metal_rust | 1.7 | 2.1 |
| door_hermetic_bunker | 1.9 | 1.9 |
| tile_turquoise_soviet | 1.6 | 1.6 |
| cloth_vatnik_quilted | 1.2 | 1.3 |
| floorboards_ochre_soviet | 0.7 | 0.7 |

## Топ-5 самых шовных (кандидаты на перерисовку)

- **asphalt_02** — lr 24.0, tb 27.5 (255-шкала; у каноничных тайлов ~2–6).
- **terrazzo_tiles** — lr 21.4, tb 21.2 (255-шкала; у каноничных тайлов ~2–6).
- **dirty_concrete** — lr 18.4, tb 18.4 (255-шкала; у каноничных тайлов ~2–6).
- **wood_peeling_paint_weathered** — lr 6.7, tb 13.2 (255-шкала; у каноничных тайлов ~2–6).
- **brown_mud_02** — lr 12.9, tb 10.1 (255-шкала; у каноничных тайлов ~2–6).

Замечание: шов — свойство SOURCE-фотографии (Poly Haven), правится перерисовкой кромок в источнике и перепаковкой (`tools/pack_pbr_texture.py`), не в ktx2 руками. Асфальт/терраццо/грязный бетон — фоторефересы без сведения кромок.
