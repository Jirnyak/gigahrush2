# NEON-58H: Дефектовка и переработка 18 пропов окружения и приборов (Волна 6L)

В Волне 6L проверена выборка из 18 заметных пропов окружения и снаряжения в `assets/models/props/`. Работа прошла в два круга: сначала отрендерен базовый контакт-лист из `HEAD` (`scratch/wave6l_work/baseline_18_grid.png`) и разобран слепым `flash`-критиком, затем пересобраны и откалиброваны все отбракованные позиции с повторным контролем спереди и сзади (`scratch/wave6l_work/after_18_grid.png`, `scratch/wave6l_work/after_14_back_grid.png`).

Общий файл `assets/models/props/PROVENANCE.csv`, `data/props.csv`, `tools/gen_mesh_pack.py`, `medkit.*` и зоны Волн 6A/6B/6D/6E/6G/6H/6I не тронуты.

## Итоги дефектовки 18 пропов

Из 18 проверенных моделей распределение такое:
- **Оставлены из `HEAD` без правок (`4 KEEP`):** `bed_cot` (950 трис, панцирная сетка, `0.0%` провалов и клиппинга), `office_desk` (819 трис, двухтумбовый советский стол, `0.0% / 0.0%`), `water_barrel` (798 трис, чёткая синяя 200-литровая бочка, `0.0% / 0.0%`), `dossier_folder` (1249 трис, чистая папка с ручкой, `0.0% / 0.0%`).
- **Перетекстурированы и откалиброваны под `prop.frag` без правки `.glb` (`3 RETEXTURE_CALIB`):** `wood_box` (убрана латинская надпись «W E C», заменена на состаренный дуб, тёмный провал снижен с `2.0%` до `0.0%`), `supply_crate` (новая светлая сосна переведена в потёртый армейский оливковый ящик), `fuel_barrel` (подняты тени с `16.1%` провала и `0.1%` клиппинга до читаемой с 15 м красной огнеопасной бочки).
- **Пересобраны с нуля в Blender 5.2 + Nano Banana + Cycles DIFFUSE/AO 32 сэмпла (`11 REBUILD`):** `workbench`, `sofa`, `metal_chair`, `bench`, `kitchen_stove`, `sink` (удалён мусорный меш `Cylinder.003`), `toilet_pan` (удалён мусорный меш `toilet`), `padic_stair_bulb`, `acid_barrel`, `dosimeter`, `field_radio`.

## Таблица ДО → ПОСЛЕ и проверка контракта

Все 14 изменённых пропов прошли проверку `tools/gen_mesh_pack.py::prop_model()` и `read_png()` против `git show HEAD`: погрешность габарита `0.0000 мм`, смещение центра `0.0000 мм`, сокеты `[] == []`, ровно один узел `<id>` без матриц (`transform`), атласы строго `256×256` RGBA с `alpha_max = 0`.

| Предмет (`id`) | Статус | Треугольники ДО → ПОСЛЕ | Провал `<1%` / клип ДО → ПОСЛЕ | Узел и сокеты vs HEAD | Что сделано |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `wood_box` | `RETEXTURE_CALIB` | `750 → 750` | `2.0% / 0.0% → 0.0% / 0.0%` | `1:wood_box`, `[]` | Снесена латиница «W E C», доски переведены в потёртый дуб, оставлены железные уголки |
| `supply_crate` | `RETEXTURE_CALIB` | `800 → 800` | `0.0% / 0.0% → 0.0% / 0.0%` | `1:supply_crate`, `[]` | Светлая сосна заменена на состаренный армейский оливковый ящик с потёртостями |
| `workbench` | `REBUILD` | `849 → 1260` | `0.0% / 0.0% → 0.0% / 0.0%` | `1:workbench`, `[]` | Стальной уголковый каркас, дубовая столешница, полка, 2 выдвижных ящика, борт и 3D-тиски |
| `bed_cot` | `KEEP` | `950 → 950` | `0.0% / 0.0%` | без изменений | Подтверждена чистая советская панцирная кровать |
| `sofa` | `REBUILD` | `850 → 1536` | `19.7% / 0.0% → 0.0% / 0.0%` | `1:sofa`, `[]` | Советский диван-книжка с простёганной клетчатой обивкой, деревянными подлокотниками и скошенными ножками |
| `metal_chair` | `REBUILD` | `850 → 1008` | `0.0% / 0.0% → 0.0% / 0.0%` | `1:metal_chair`, `[]` | Трубчатый стальной каркас со стяжкой, гнутая берёзовая фанера сиденья и спинки, заклёпки |
| `office_desk` | `KEEP` | `819 → 819` | `0.0% / 0.0%` | без изменений | Подтверждён чистый советский конторский стол |
| `bench` | `REBUILD` | `630 → 1080` | `3.0% / 0.0% → 0.0% / 0.0%` | `1:bench`, `[]` | Чугунные боковины с подлокотниками, три рейки сиденья и две рейки спинки в зелёной краске, болты |
| `kitchen_stove` | `REBUILD` | `847 → 1672` | `51.7% / 0.6% → 0.0% / 0.0%` | `1:kitchen_stove`, `[]` | Газовая плита «Брест»: 4 чугунные конфорки с решётками, 5 ручек кранов, читаемая дверца духовки и ручка |
| `sink` | `REBUILD` | `800 → 1500` | `0.0% / 0.0% → 0.0% / 0.0%` | `1:sink`, `[]` | Удалён `Cylinder.003`; полая раковина со сливом, высокий хромированный гусак, вентили, чугунный сифон и кронштейны |
| `toilet_pan` | `REBUILD` | `849 → 856` | `3.9% / 0.0% → 0.0% / 0.0%` | `1:toilet_pan`, `[]` | Удалён `toilet`; полая фаянсовая чаша со следом ржавчины, ножка, задний бачок с крышкой и кнопкой слива |
| `padic_stair_bulb` | `REBUILD` | `850 → 1384` | `0.0% / 5.8% → 0.0% / 0.0%` | `1:padic_stair_bulb`, `[]` | Подъездный светильник НББ: чугунное основание с ушками, ребристый матовый плафон, защитная проволочная клетка |
| `water_barrel` | `KEEP` | `798 → 798` | `0.0% / 0.0%` | без изменений | Подтверждена синяя бочка воды, чётко отличимая с 15 м |
| `fuel_barrel` | `RETEXTURE_CALIB` | `749 → 749` | `16.1% / 0.1% → 0.0% / 0.0%` | `1:fuel_barrel`, `[]` | Убран провал теней и клиппинг, насыщенный красный цвет читается с 15 м при свете фонаря |
| `acid_barrel` | `REBUILD` | `750 → 996` | `8.1% / 0.0% → 0.0% / 0.0%` | `1:acid_barrel`, `[]` | 200-литровая химбочка с рёбрами жёсткости, пробками, жёлто-зелёной окраской, шевроном и надписью «КИСЛОТА ОПАСНО H2SO4» |
| `dosimeter` | `REBUILD` | `650 → 484` | `51.9% / 0.0% → 0.0% / 0.0%` | `1:dosimeter`, `[]` | Военный радиометр ДП-5В: читаемая шкала «мР/ч» с красным сектором, шильдик «ДП-5В», ручка диапазонов, зонд и кабель |
| `dossier_folder` | `KEEP` | `1249 → 1249` | `0.0% / 0.0%` | без изменений | Подтверждена чистая папка-дело с ручкой |
| `field_radio` | `REBUILD` | `1249 → 664` | `50.0% / 0.0% → 0.0% / 0.0%` | `1:field_radio`, `[]` | Радиостанция Р-105М: две защитные скобы, панель «МГц 36-46» и «Р-105М», ручки настройки, решётка динамика, ручка переноски |

## Двойной визуальный контроль через слепого критика

1. На первом рендере (`after_18_grid.png` + `after_14_back_grid.png`) слепой `flash`-критик принял 16 из 18 моделей и забраковал две: `sink` (пересечение задней полки смесителя с полостью чаши дало тёмный треугольник внутри и торчащие сзади скобы) и `acid_barrel` (надпись «КИСЛОТА ОПАСНО» обрезалась на левом краю цилиндра), плюс указал на слабо видимый кабель `dosimeter` и пятно AO сзади бачка `toilet_pan`.
2. Чаша `sink` сдвинута вперёд до полного зазора от полки смесителя, добавлена центральная розетка слива и пересобраны треугольные кронштейны; UV цилиндра `acid_barrel` повёрнут на `-135°` с компактной вёрсткой так, чтобы вся надпись «КИСЛОТА ОПАСНО H2SO4» стояла по центру с обеих сторон; усилен кабель и шильдик `dosimeter`, вынесен плоский бачок `toilet_pan`.
3. Повторный осмотр обновлённых `after_18_grid.png` и `after_14_back_grid.png` слепым `flash`-критиком: **`18/18 PASS, 0 FIX`**.
4. Гейт `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_WRITER=marko1olo -P tools/check_core_lock.cmake`: **`GIGA_CORE_LOCK=PASS`**.

## Файлы для `git commit --only`

25 ассетов (11 обновлённых `.glb` и 14 `_atlas.png`) плюс этот отчёт:
- `assets/models/props/wood_box_atlas.png`
- `assets/models/props/supply_crate_atlas.png`
- `assets/models/props/fuel_barrel_atlas.png`
- `assets/models/props/workbench.glb`, `assets/models/props/workbench_atlas.png`
- `assets/models/props/sofa.glb`, `assets/models/props/sofa_atlas.png`
- `assets/models/props/metal_chair.glb`, `assets/models/props/metal_chair_atlas.png`
- `assets/models/props/bench.glb`, `assets/models/props/bench_atlas.png`
- `assets/models/props/kitchen_stove.glb`, `assets/models/props/kitchen_stove_atlas.png`
- `assets/models/props/sink.glb`, `assets/models/props/sink_atlas.png`
- `assets/models/props/toilet_pan.glb`, `assets/models/props/toilet_pan_atlas.png`
- `assets/models/props/padic_stair_bulb.glb`, `assets/models/props/padic_stair_bulb_atlas.png`
- `assets/models/props/acid_barrel.glb`, `assets/models/props/acid_barrel_atlas.png`
- `assets/models/props/dosimeter.glb`, `assets/models/props/dosimeter_atlas.png`
- `assets/models/props/field_radio.glb`, `assets/models/props/field_radio_atlas.png`
- `Docs/design_audits/NEON58H_ENV_PROPS_DEFEKT_AND_OVERHAUL.md`

## Строки для слияния в `assets/models/props/PROVENANCE.csv`

```csv
wood_box,polyhaven,wooden_crate_02,https://polyhaven.com/a/wooden_crate_02,CC0-1.0,James Ray Cock (modeling); Jurita Burger (graphic design),750,256x256,6639b434e80d145ecfebc21e6f128bc4a60ac90f1d73476934241573b15ab5ed,2091955215cf8f95568c682147f6aa31a7a44f3774426129d340365d3efe68f4,scratch/prepare_wave6l_textures.py,wave6l_retex_calib,strip_wec_latin_oak_gamma22_a0
supply_crate,polyhaven,wooden_crate_01,https://polyhaven.com/a/wooden_crate_01,CC0-1.0,James Ray Cock,800,256x256,502b1ee26ac5611fa84e99bd30d1d6bfb5cc7eb7c1cbd9c1f6d17dcd6da24d52,a23eafec868d897f9b74c4e6461d902fbe470627d9a863f6ef1157e797597d91,scratch/prepare_wave6l_textures.py,wave6l_retex_calib,soviet_olive_weathered_gamma22_a0
fuel_barrel,polyhaven,Barrel_01,https://polyhaven.com/a/Barrel_01,CC0-1.0,Jorge Camacho,749,256x256,f9c5841a84b3c375a9e53fbdb03727b386008b94fa6dbf82b8a1886d33ac879b,de22b3b65cf52bf76be026e06125f96f9684946c8d4b2cde6403b43ecbe36441,scratch/prepare_wave6l_textures.py,wave6l_retex_calib,crimson_15m_readability_gamma22_a0
workbench,repo-blender,workbench_vise_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1260,256x256,9ab54b741b6fe7e18304ce337d8d4bbfcf24a821f497534816c0b930c428c88f,c69e2c461247ba7b59d3fb2b8fce97c91e819cd04ff487fc66ac038f4c58a1a0,scratch/build_wave6l_props.py,wave6l_cycles_ao,cycles_ao_32s_512to256_vise_a0
sofa,repo-blender,sofa_knizhka_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1536,256x256,031b2c449cee9d9ad3276b3fdc90851298b1267a9523b42a12a7d791dfdf9237,f4520b9496c948471f2e11917e3f1b5e118dfa7a8314c9cecca7f39cf7675797,scratch/build_wave6l_props.py,wave6l_cycles_ao,cycles_ao_32s_512to256_plaid_a0
metal_chair,repo-blender,metal_chair_plywood_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1008,256x256,17abaf56a4f9008607ba02c868c359822ccf746984624d8403d62c4b0bcc09cb,2f4f97cc216c64a2f340d457ec710a3bac53214d34e82689590473b9abd77fe5,scratch/build_wave6l_props.py,wave6l_cycles_ao,cycles_ao_32s_512to256_tubular_a0
bench,repo-blender,bench_cast_iron_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1080,256x256,59260e5f3fcff0fbd3a8b9f4b80b2a05e54ef485adbe6d3ab452cffc57c6f30d,1565dea00056643872e0368550708303b9ce680af82986e6f571f24e5e7b5352,scratch/build_wave6l_props.py,wave6l_cycles_ao,cycles_ao_32s_512to256_slats_a0
kitchen_stove,repo-blender,kitchen_stove_brest_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1672,256x256,12056bf2f18a87f43812b1073acca1e55c32eff6e952e8e6bebecdc6427a7546,9581b107bb69f89dc0fd1657df68004ac5348e6e9cc19d3e9fe7a6493bc92305,scratch/build_wave6l_props.py,wave6l_cycles_ao,cycles_ao_32s_512to256_banner_a0
sink,repo-blender,sink_gooseneck_ptrap_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1500,256x256,0ab1609879917ef04c734029dea799d949cfc3f93d3cf13d5062587bbc5be731,bfcc3670891ef4d9d1e0e68ced478284f706be07f46b1a0a9e6d42302a1532cb,scratch/build_wave6l_props.py,wave6l_cycles_ao,cycles_ao_32s_512to256_hollow_a0
toilet_pan,repo-blender,toilet_pan_cistern_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),856,256x256,48c36c58581dcb4ec1e1a53067e0375334db73d9f2efecd8620350642cc06664,b8050195518597011f329bcb2a248590fbe4863cbdd149eb274cf0872467afab,scratch/build_wave6l_props.py,wave6l_cycles_ao,cycles_ao_32s_512to256_hollow_a0
padic_stair_bulb,repo-blender,padic_stair_bulb_nbb_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1384,256x256,8b4207572f410c2aae817a486af63761387ef986d528473ddf9aeb1dfcd72bb2,f8d1c488d9f2c0648bea56d1fd1a905b4d36b29dae0f2547cf897d82c67ff550,scratch/build_wave6l_props.py,wave6l_cycles_ao,cycles_ao_32s_512to256_cage_a0
acid_barrel,repo-blender,acid_barrel_h2so4_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),996,256x256,99aaba680d22f8db3a352e4eba794607660c5339a22509c84696f31e532f58cb,fe1b44470581d875a1721b92addbb445d35fd9201b90151fda28f2341794c9ae,scratch/build_wave6l_props.py,wave6l_cycles_ao,cycles_ao_32s_512to256_banner_a0
dosimeter,repo-blender,dosimeter_dp5v_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),484,256x256,bd413900a340b472892345736faf61eeb1c8ff50391c0deb71308fd8ac0d3757,1a111f7b673360ef2a6bdf4653d88efd82b567b7e0e41f7ba080699d70573874,scratch/build_wave6l_props.py,wave6l_cycles_ao,cycles_ao_32s_512to256_banner_a0
field_radio,repo-blender,field_radio_r105m_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),664,256x256,3cc7973931dde596a689a43416de149b1e64ad3f5e9c36257208aba1d464d60f,92b6a6dd7d73c9f0ec4add08b47869e7aa184b17ab690d34fec8a3ffe80eabe8,scratch/build_wave6l_props.py,wave6l_cycles_ao,cycles_ao_32s_512to256_banner_a0
```
