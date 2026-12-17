# Аудит Волны 6E: переработка `bundle.glb` и 11 низкодетальных пропов

## 1. Вскрытие раздутого `bundle.glb`

В ветке `HEAD` файл `assets/models/props/bundle.glb` весил `1 087 520` байт при `700` треугольниках. Разбор бинарного контейнера glTF показал встроенное JPEG-изображение `hessian_230` размером `1 062 404` байта внутри `bufferView 4` (`images=1`), тогда как сама геометрия занимала `23,5` КБ.

После пересборки в Blender 5.2 без встроенных текстур (`export_materials='NONE'`) размер `bundle.glb` упал до `39 300` байт (`-96,4%`), а детализация выросла с `700` до `939` треугольников. Общий вес всех 12 моделей в пачке снизился с `1 257 384` до `437 752` байт (`-65,2%`), при росте суммарной детализации с `5 528` до `11 609` треугольников (`+110,0%`).

## 2. Таблица «ДО и ПОСЛЕ» по 12 пропам

Проверка выполнена скриптом `verify_wave6e.py` через реальный загрузчик `tools/gen_mesh_pack.py::prop_model()` и `prop_to_unit()` в сравнении с `HEAD`. У всех 12 моделей ровно 1 узел `<id>`, нет сдвигов и поворотов узла, 0 встроенных изображений и совпадение пустышек-сокетов `1:1` с `HEAD` (`0` сокетов). Все 12 атласов строго `256x256`, 8-bit RGBA (`ctype=6`), `alpha_max = 0`, калибровка `gamma 2.2` под `prop.frag` без провала `<1%` и без клиппинга `>96%`.

| ID | Треугольники (ДО -> ПОСЛЕ) | Размер GLB, Б (ДО -> ПОСЛЕ) | Сдвиг центра `dCen`, м | Дельта габарита `dSz`, м | Яркость атласа `p05 / p50 / p95` | Критик v9 |
| --- | --- | --- | --- | --- | --- | --- |
| `bundle` | 700 -> 939 | 1 087 520 -> 39 300 | 0.00000 | [0.0, 0.0, 0.0] | 0.051 / 0.504 / 0.573 | PASS |
| `vial` | 376 -> 672 | 13 952 -> 25 020 | 0.00000 | [0.0, 0.0, 0.0001] | 0.051 / 0.706 / 0.813 | PASS |
| `lab_vial` | 450 -> 978 | 16 324 -> 39 508 | 0.00000 | [0.0001, 0.0, -0.0001] | 0.051 / 0.661 / 0.805 | PASS |
| `vintage_lighter` | 399 -> 1200 | 17 228 -> 57 304 | 0.00000 | [0.0001, -0.003, -0.0051] | 0.346 / 0.467 / 0.632 | PASS |
| `bread_loaf` | 420 -> 840 | 11 444 -> 21 780 | 0.00000 | [-0.0001, -0.0001, -0.0417] | 0.310 / 0.433 / 0.602 | PASS |
| `hand_tool` | 420 -> 1080 | 13 204 -> 31 060 | 0.00004 | [0.0, 0.0001, 0.0] | 0.452 / 0.509 / 0.699 | PASS |
| `tape_roll` | 420 -> 960 | 15 124 -> 35 684 | 0.00000 | [0.0001, -0.0001, 0.0001] | 0.051 / 0.432 / 0.529 | PASS |
| `food_can` | 449 -> 996 | 13 468 -> 41 280 | 0.00000 | [0.0, -0.0001, 0.0] | 0.051 / 0.663 / 0.771 | PASS |
| `reagent_sack` | 450 -> 844 | 14 192 -> 27 792 | 0.00000 | [0.0001, 0.0166, 0.0] | 0.051 / 0.627 / 0.714 | PASS |
| `spray_can` | 450 -> 1064 | 19 944 -> 37 972 | 0.00000 | [-0.0001, 0.0, 0.0] | 0.373 / 0.567 / 0.728 | PASS |
| `oil_tin` | 479 -> 1084 | 17 264 -> 51 180 | 0.00000 | [0.0001, -0.0058, -0.0042] | 0.051 / 0.569 / 0.741 | PASS |
| `glass_bottle` | 480 -> 952 | 17 060 -> 29 880 | 0.00000 | [0.0001, 0.0, 0.0001] | 0.226 / 0.409 / 0.802 | PASS |

## 3. Что изменилось в каждой модели

1. `bundle`: база CC0 `cement_bag` перетянута двумя плоскими кожаными ремнями с латунными пряжками и пеньковой верёвкой, матовый оливковый брезент без встроенного мегабайтного JPEG.
2. `vial`: цельный профиль аптечного пузырька с бирюзовой жидкостью внутри, алюминиевой обкаткой, резиновой пробкой и читаемой кириллической этикеткой «АНТИДОТ №4 • 10 МЛ / ГОСТ 17768».
3. `lab_vial`: тёмно-янтарная лабораторная склянка CC0 `chemistry_set` с корковой пробкой, металлическим кольцом на горлышке и этикеткой «РЕАКТИВ / ЯД • КИСЛОТА / ГОСТ 3118-77» без латинского `HCl`.
4. `vintage_lighter`: бензиновая зажигалка из состаренной латуни с откидной крышкой, перфорированным кожухом, колёсиком и фитилём без иностранного логотипа `TROP®` и без сетки фона в атласе.
5. `bread_loaf`: овальный советский батон нарезной с 5 диагональными надрезами, золотисто-коричневой коркой на базе CC0 `hamburger_buns` и тёмным подовым низом на чистой двухостровной развёртке.
6. `hand_tool`: слесарная отвёртка CC0 `screwdriver` с тёмно-вишнёвой рифлёной бакелитовой рукояткой, латунным кольцом и стальным жалом, направленным в `+Z` glTF (`-Y` Blender) от хвата `(0,0,0)`; латинская марка `LOUSTEY` полностью удалена.
7. `tape_roll`: советская синяя ПВХ-изолента CC0 `medical_tape` с выраженной слоистостью намотки на торцах, полой картонной гильзой и отогнутым концом ленты.
8. `food_can`: приземистая консервная банка CC0 `russian_food_cans_01` с буртиками, штампованной крышкой и чёткой этикеткой «ТУШЁНКА / ГОВЯДИНА / ГОСТ 5284».
9. `reagent_sack`: плотный крафтовый мешок CC0 `cement_bag` с зашитыми углами и двусторонним трафаретом «ГОСТ 1692 • 5 КГ / РЕАКТИВ / ХЛОР-ИЗВЕСТЬ / БЕРЕЧЬ ОТ ВЛАГИ».
10. `spray_can`: герметичный аэрозольный баллон со ступенчатым куполом и распылителем, чистая двухполосная развёртка без чёрных выпадов и этикетка «СМАЗКА / ЦИАТИМ-201 / ГОСТ 6267-74».
11. `oil_tin`: прямоугольная жестяная канистра CC0 `oil_tin` с оливковой эмалью, крышкой-горловиной и двусторонней табличкой «ГОСТ 20799 / МАСЛО / И-20А • 1 Л».
12. `glass_bottle`: тёмно-зелёная советская бутылка 0,5 л с узким горлом, стеклянным венчиком, кронен-пробкой и этикеткой «КВАС / 0,5 Л • ГОСТ».

## 4. Визуальная приёмка и ворота качества

- Студийный 4x3 контакт-лист экспортированных `.glb` + `_atlas.png`:
  `C:\Users\Admin\.gemini\antigravity\brain\1601ec69-b9ae-4acd-9a83-08696884a33f\scratch\wave6e_preview.png`
- Контакт-лист всех 12 запечённых атласов `256x256`:
  `C:\Users\Admin\.gemini\antigravity\brain\1601ec69-b9ae-4acd-9a83-08696884a33f\scratch\wave6e_atlases.png`
- Слепой визуальный критик (`Wave 6E Visual Critic v9`, модель `flash`): **12/12 PASS** (0 латиницы, 0 пересветов `#FFFFFF`, 0 чёрных атласов, 0 дыр, 0 Z-файтинга, 4 типа тары чётко разведены по силуэту).
- `verify_wave6e.py` (`tools/gen_mesh_pack.py::prop_model` + `prop_to_unit` + `read_png` + PIL): **ALL_12_PROPS_VERIFY_PASS (0 failures)**.
- `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_WRITER=marko1olo -P tools/check_core_lock.cmake`: **GIGA_CORE_LOCK=PASS**.

## 5. Готовые строки для `assets/models/props/PROVENANCE.csv`

Сам `PROVENANCE.csv` не изменялся, строки подготовлены для общей сводки L1:

```csv
bread_loaf,repo-blender,bread_loaf_baton_cc0,https://polyhaven.com/a/hamburger_buns,CC0-1.0,GigaHrush2 (Blender); CC0 crust Poly Haven hamburger_buns (Alexander Shulha),840,256x256,f789e52d92089e2405b2cf58a98fcc2bcda9d17ad4ef10dfcf70b6a0df75c3cf,e6fab11e152d2245e268a38844f79bd927e7e36c5a74f3f9aff96ac748fa6874,polyhaven/hamburger_buns/hamburger_buns_1k.gltf,2936b4d34ffc31b688e181a5067c407297b22c052e4086a1f8fbcb7d9f227ca9,"wave6e_blender: Soviet scored baton, 2-island UV, Cycles AO 0.46"
bundle,repo-blender,cement_bag_tarpaulin_bundle,https://polyhaven.com/a/cement_bag,CC0-1.0,GigaHrush2 (Blender); CC0 base Poly Haven cement_bag (PierreB3D),939,256x256,4c410f6577fed2f3f11b9196ad61215ac55b375cb3558bd3157e26ca7e29b2be,be3d7649d5a668c4955e05ec80f316132fcb346f1d81c04f58eedf224d054fbc,polyhaven/cement_bag/cement_bag_1k.gltf,60749af5830f8df1bc1388b177763b1ab09b9f40de3577d21a8c88659f6562a7,"wave6e_blender: Soviet tarpaulin bundle + leather straps + buckles, 0 embedded images, Cycles AO 0.56"
food_can,polyhaven,russian_food_cans_01,https://polyhaven.com/a/russian_food_cans_01,CC0-1.0,Kosan Aziz; Soviet GOST label GigaHrush2,996,256x256,f94eb145e12011e1a8735aa2d5332206191820c547923d8609ba94921fa4bd07,b2b214a3e1e8be6827e1c32ba9d380306197cdd6b8832c39a13783d5e6d421da,polyhaven/russian_food_cans_01/russian_food_cans_01_1k.gltf,13ac2f451403a95fda749d822e6911abc0ae2db682467b97a2da1adbaf18fada,"wave6e_blender: can_cond + lid bead + Soviet Tushonka GOST 5284 label, Cycles AO 0.52"
glass_bottle,repo-original,soviet_kvass_bottle_05l,https://polyhaven.com/a/wine_bottles_01,CC0-1.0,GigaHrush2 (Blender),952,256x256,104559aaca4ed3b3b0cf8718a91ec787bc31763ba5559647c9cee4777ab65ae8,e68c874dea843775afac6887b4e1d3eee50ed958f031f51647f57797a6058769,polyhaven/wine_bottles_01/wine_bottles_01_1k.gltf,70a8a5eabeac24cf298774aca78bbcf39145ca6bf5ebdf2f296edab73fbce039,"wave6e_blender: Soviet 0.5L dark green bottle + crown cap + Kvass GOST label, Cycles AO 0.48"
hand_tool,polyhaven,screwdriver,https://polyhaven.com/a/screwdriver,CC0-1.0,PierreB3D; Soviet bakelite/steel shaders GigaHrush2,1080,256x256,a202c7f97ff9ffb633ea699e8baf75de93bbb64b730caa298e8f096a26126849,9cc9fcffac2712f90d2f7c36089c69b2b63aaf35e33733f7b9446188192f90c6,polyhaven/screwdriver/screwdriver_1k.gltf,4b58921f68f3f158d5f46c185a3fcabe6a5e0f1c92375dfdaaf4b4296f716ba1,"wave6e_blender: Soviet bakelite screwdriver, blade +Z glTF, 0 Latin marks, Cycles AO 0.72"
lab_vial,polyhaven,chemistry_set,https://polyhaven.com/a/chemistry_set,CC0-1.0,Jiří Ptáček; Soviet GOST label GigaHrush2,978,256x256,38c35e29b598ff4cea0fe325b4f1fcb2eebb31955d39b705d99471e4e6a82a3d,9012b2380df317df660eed605e4c1df60e7a05f40aad6e3cfb24f47c892429f2,polyhaven/chemistry_set/chemistry_set_1k.gltf,e02dd6433880fd3dfab82b254a6fe909c38d5a8be184b5b21004d231c11991b6,"wave6e_blender: bottle_dark_d + cork + collar + Soviet Reaktiv GOST 3118-77 label, Cycles AO 0.52"
oil_tin,polyhaven,oil_tin,https://polyhaven.com/a/oil_tin,CC0-1.0,Niklas; Soviet GOST panels GigaHrush2,1084,256x256,2b98e97d8d93134a79f1c7ceb3bfdf5aa37145199bcf7eefe8305abd00ae3c48,c9cfe0524570f4793cfe7050e776dca07db3cafa3145284e00612ccf0c2be570,polyhaven/oil_tin/oil_tin_1k.gltf,abf6f4bae28bfdc8834e428b2d422b95b52aa532e38ee835d98e37bdaee7e69a,"wave6e_blender: oil_tin + handle + Soviet Maslo I-20A GOST 20799 panels, Cycles AO 0.52"
reagent_sack,polyhaven,cement_bag,https://polyhaven.com/a/cement_bag,CC0-1.0,PierreB3D; Soviet GOST stencil GigaHrush2,844,256x256,576fb4261f859daf128b21319d77a54978e97651f6272df22a45efae83c8ade9,cf29267495f2a0fbce0f9a5e2250d8a1ef3b3ff4afac9dc947dc2a89d72a4720,polyhaven/cement_bag/cement_bag_1k.gltf,60749af5830f8df1bc1388b177763b1ab09b9f40de3577d21a8c88659f6562a7,"wave6e_blender: cement_bag sewn corners + upright Soviet Chlor-Izvest GOST 1692 stencil, Cycles AO 0.52"
spray_can,repo-original,soviet_aerosol_ciatim201,https://polyhaven.com/a/lubricant_spray,CC0-1.0,GigaHrush2 (Blender),1064,256x256,03f5965927343a5b17480e243f5160d854a3d2ad7c149d9de86a1f8f2231c989,1b96a746cde095f9511eddbc3e7ff3a2bb336d3218012202ef895ddb40c2f47d,polyhaven/lubricant_spray/lubricant_spray_1k.gltf,2baacfe5ffad714ba6ec66516d909c29616b965c5369c0d7ad41bce7c9d4086a,"wave6e_blender: watertight stepped aerosol lathe + Soviet Smazka Ciatim-201 GOST 6267-74, Cycles AO 0.46"
tape_roll,polyhaven,medical_tape,https://polyhaven.com/a/medical_tape,CC0-1.0,Miroslav Turura; Soviet blue PVC + core GigaHrush2,960,256x256,6cd5f52a7db5f85fc667f2ac912cc2909a3620021762658b7fcee0e5c29f4b6d,dc21ab07f7fe0a808b81968c09576d0fc8458a36c5ea05e87c117769d2f6a2c2,polyhaven/medical_tape/medical_tape_1k.gltf,1f7aca83d6e4846bfd1f09e1f8b5803a87f5b97787cd70b3c1b2a6faa529d0ed,"wave6e_blender: medical_tape + Soviet blue PVC wrap + wound sides + kraft core + tail, Cycles AO 0.56"
vial,repo-original,soviet_medical_vial,https://polyhaven.com/a/hessian_230,Project-Original,GigaHrush2 (Blender),672,256x256,a071706d19d991def93c818163535efce9b1d73da5d53dfcd97aa82f3a17d9c6,bb3e4fd2885eb6181d463ce321356542274e0dcbc453389d5025d3142493e97b,assets/models/props/vial.glb,a071706d19d991def93c818163535efce9b1d73da5d53dfcd97aa82f3a17d9c6,"wave6e_blender: continuous glass ampoule lathe + crimp cap + rubber plug + Antidot-4 GOST 17768, Cycles AO 0.52"
vintage_lighter,repo-original,soviet_brass_lighter,https://polyhaven.com/a/vintage_lighter,CC0-1.0,GigaHrush2 (Blender),1200,256x256,f49c5837dc63a4df96f38cb34a974e0b1309efe1abe2f01a092934da6790c056,7d45463aa8fc994431aaaf26fd8215ed6f49b9ad5ee76047d6d2f0b35b15e4be,polyhaven/vintage_lighter/vintage_lighter_1k.gltf,5c58998fde542177d501972b3389d5de91ddc581b2c4a5dcc0f0edcfa961b75c,"wave6e_blender: watertight brass flip-top lighter + perforated chimney + wick + wheel, 0 Latin marks, Cycles AO 0.58"
```

## 6. Точный список изменённых файлов для `git commit --only`

- `assets/models/props/bundle.glb`
- `assets/models/props/bundle_atlas.png`
- `assets/models/props/vial.glb`
- `assets/models/props/vial_atlas.png`
- `assets/models/props/lab_vial.glb`
- `assets/models/props/lab_vial_atlas.png`
- `assets/models/props/vintage_lighter.glb`
- `assets/models/props/vintage_lighter_atlas.png`
- `assets/models/props/bread_loaf.glb`
- `assets/models/props/bread_loaf_atlas.png`
- `assets/models/props/hand_tool.glb`
- `assets/models/props/hand_tool_atlas.png`
- `assets/models/props/tape_roll.glb`
- `assets/models/props/tape_roll_atlas.png`
- `assets/models/props/food_can.glb`
- `assets/models/props/food_can_atlas.png`
- `assets/models/props/reagent_sack.glb`
- `assets/models/props/reagent_sack_atlas.png`
- `assets/models/props/spray_can.glb`
- `assets/models/props/spray_can_atlas.png`
- `assets/models/props/oil_tin.glb`
- `assets/models/props/oil_tin_atlas.png`
- `assets/models/props/glass_bottle.glb`
- `assets/models/props/glass_bottle_atlas.png`
- `Docs/design_audits/NEON60F_PROPS_ANTI_PRIMITIVE_OVERHAUL.md`
