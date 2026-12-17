# Аудит Волны 6G: финальная зачистка последних 12 пропов каталога (131/131)

## 1. Дефектовка исходных моделей из `HEAD`

Двухракурсная проверка в Cycles (`wave6g_head_front.png`, `wave6g_head_back.png`, `wave6g_head_atlases.png`) через слепого критика вскрыла системные дефекты у всех 12 оставшихся пропов (`0 KEEP`, `3 CALIBRATE_ATLAS`, `9 REBUILD`):

1. `vacuum_cleaner`: вместо советского пылесоса в каталоге лежала латунная паяльная лампа `brass_blowtorch`.
2. `shark_scale`: вместо акульей чешуи лежала тропическая раковина улитки `lambis_shell`.
3. `tracked_zhernov`: вместо гусеничного жернова лежал поршневой компрессор на колёсах с латинским клеймом `...JBO`/`...JBS` и рваными шипами децимации.
4. `lab_bench`: обычный деревянный стол без химостойкой столешницы, раковины, тумб с ящиками и штатива.
5. `acid_canister`: красная бензиновая канистра с английской наклейкой `"The Old Man"`.
6. `circuit_board`: современная материнская плата ПК с кулером CPU, рваной децимацией и 50,2% чёрного провала в атласе.
7. `water_valve`: примитивная болванка с левитирующим красным кольцом без спиц и глухими торцами трубы.
8. `street_lamp`: смятый полый конус без плафона, 25% чёрного поля в атласе.
9. `bare_bulb`: чёрная гранёная груша с 50,1% чёрного поля в атласе.
10. `steel_ball`: сфера с латунным ремнём и заклёпками, 35% чёрного фона в атласе.
11. `welding_unit`: 50% чёрного провала в атласе и смятые редукторы.
12. `trophy_cup`: потир без боковых ручек и постамента с пересветом на внутренней кромке чаши.

Все 12 моделей пересобраны в Blender 5.2 (Cycles DIFFUSE + AO 32 сэмпла, заливка пустот атласа `flood_fill_empty_bg`, калибровка `gamma 2.2` под `prop.frag`, `export_materials='NONE'`).

## 2. Таблица «ДО и ПОСЛЕ» по 12 пропам

Проверка выполнена скриптом `verify_wave6g.py` через `tools/gen_mesh_pack.py::prop_model()`, `prop_to_unit()` и `read_png()` в сравнении с `HEAD`. У всех 12 моделей ровно 1 узел `<id>`, нет сдвигов и поворотов узла, 0 встроенных изображений, совпадение пустышек-сокетов `1:1` с `HEAD` (`0` сокетов). Все 12 атласов строго `256x256`, 8-bit RGBA (`ctype=6`), `alpha_max = 0`, `dark% = 0.0%`, `clip% = 0.0%`.

| ID | Треугольники (ДО -> ПОСЛЕ) | Размер GLB, Б (ДО -> ПОСЛЕ) | Сдвиг центра `dCen`, м | Дельта габарита `dSz`, м | Яркость атласа `p05 / p50 / p95` | Критик v3 |
| --- | --- | --- | --- | --- | --- | --- |
| `circuit_board` | 1449 -> 1260 | 96 296 -> 58 200 | 0.00000 | 0.00007 | 0.328 / 0.442 / 0.624 | PASS |
| `lab_bench` | 952 -> 1260 | 43 184 -> 59 628 | 0.00000 | 0.00000 | 0.298 / 0.436 / 0.603 | PASS |
| `shark_scale` | 650 -> 1256 | 25 372 -> 37 432 | 0.00000 | 0.00007 | 0.254 / 0.447 / 0.580 | PASS |
| `steel_ball` | 760 -> 1216 | 64 784 -> 28 448 | 0.00000 | 0.00010 | 0.372 / 0.414 / 0.467 | PASS |
| `street_lamp` | 650 -> 1480 | 30 460 -> 66 460 | 0.00000 | 0.00005 | 0.303 / 0.394 / 0.827 | PASS |
| `tracked_zhernov` | 1778 -> 1420 | 182 528 -> 69 752 | 0.00000 | 0.00004 | 0.301 / 0.552 / 0.757 | PASS |
| `trophy_cup` | 650 -> 1300 | 23 068 -> 50 564 | 0.00000 | 0.00004 | 0.331 / 0.514 / 0.671 | PASS |
| `vacuum_cleaner` | 749 -> 1420 | 34 712 -> 57 784 | 0.00000 | 0.00006 | 0.358 / 0.581 / 0.829 | PASS |
| `water_valve` | 750 -> 1420 | 68 484 -> 63 316 | 0.00000 | 0.00010 | 0.236 / 0.360 / 0.470 | PASS |
| `welding_unit` | 849 -> 1850 | 40 972 -> 88 616 | 0.00000 | 0.00007 | 0.345 / 0.660 / 0.815 | PASS |
| `acid_canister` | 650 -> 940 | 30 656 -> 35 348 | 0.00000 | 0.00009 | 0.321 / 0.721 / 0.802 | PASS |
| `bare_bulb` | 549 -> 1344 | 24 796 -> 45 224 | 0.00000 | 0.00010 | 0.283 / 0.668 / 0.791 | PASS |

Суммарный вес всех 12 моделей снизился с `667 280` до `660 772` байт при росте суммарной детализации с `10 436` до `16 166` треугольников (`+54,9%`).

## 3. Что сделано в каждой модели

1. `vacuum_cleaner`: культовый советский цилиндрический пылесос «РАКЕТА» на хромированных полозьях с бирюзовой молотковой эмалью, защёлками, красной кнопкой, бакелитовой ручкой, плавно уложенным гофрированным шлангом и закреплённой сбоку насадкой.
2. `lab_bench`: советская химическая рабочая станция с тёмной кислотостойкой столешницей, утопленной мойкой и изогнутым краном, верхней полкой с 3 склянками и двумя стальными тумбами с 6 выдвижными ящиками на лицевой стороне.
3. `acid_canister`: ребристая кислотно-оливковая химканистра с чёрной резьбовой пробкой, утопленной ручкой и двусторонней табличкой «КИСЛОТА / ОПАСНО • ЕДКОЕ / ГОСТ 4204 • 25 Л» без единой латинской буквы.
4. `tracked_zhernov`: гусеничный дробильный агрегат с 4 катками на борт, зубастым передним барабаном-жерновом, засыпным бункером, задним кожухом двигателя с глушителем и трафаретом «ЖЕРНОВ-2 / БЕРЕГИ РУКИ!» на обоих бортах.
5. `water_valve`: чугунная задвижка с 4 болтами на фланцах, утопленным тёмным каналом трубы с обеих сторон, латунным сальником, штоком и облупленным красным 5-спицевым маховиком.
6. `welding_unit`: газосварочная тележка на двух колёсах с голубым кислородным и белым ацетиленовым баллонами по ГОСТ 949-73 («КИСЛОРОД», «АЦЕТИЛЕН»), латунными редукторами с манометрами и двумя бухтами шлангов.
7. `circuit_board`: советская плата из зелёного текстолита с открытой шелкографией «К155 • СССР», микросхемами в DIP-корпусах с выводами, электролитическими конденсаторами, тороидом, золотыми ламелями разъёма и чистой паечной стороной с тыла.
8. `street_lamp`: советский эмалированный светильник с консольным кронштейном, белым внутренним отражателем, матовым плафоном и наружной проволочной решёткой с зазором от стекла.
9. `bare_bulb`: подвесная «лампочка Ильича» с плетёным проводом, чёрным карболитовым патроном Е27, рельефной резьбой латунного цоколя и пыльной тёплой колбой.
10. `trophy_cup`: патинированный латунный кубок с двумя круглыми S-образными ручками, тёмным постаментом и двусторонней табличкой «АРЕНА / 1 МЕСТО».
11. `shark_scale`: изогнутая бронированная чешуя с 5 продольными килями, гладким органическим шейдингом и зернистой текстурой пористой кости и эмали.
12. `steel_ball`: тяжёлый литой шар с экваториальным литейным швом, питтингом ржавого металла и двусторонним трафаретом «96 КГ».

## 4. Визуальная приёмка и ворота качества

- Финальный 4x3 контакт-лист (фронт 3/4):
  `C:\Users\Admin\.gemini\antigravity\brain\1601ec69-b9ae-4acd-9a83-08696884a33f\scratch\wave6g_v3_front.png`
- Финальный 4x3 контакт-лист (тыл/сверху):
  `C:\Users\Admin\.gemini\antigravity\brain\1601ec69-b9ae-4acd-9a83-08696884a33f\scratch\wave6g_v3_back.png`
- Финальный контакт-лист 12 атласов `256x256`:
  `C:\Users\Admin\.gemini\antigravity\brain\1601ec69-b9ae-4acd-9a83-08696884a33f\scratch\wave6g_v3_atlases.png`
- Слепой визуальный критик (`Wave 6G Visual Critic v3`): **12/12 PASS** (0 латиницы, 0 `#000000`, 0 `#FFFFFF`, 0 дыр, 0 висящих деталей).
- `verify_wave6g.py`: **ALL_12_WAVE6G_VERIFY_PASS (0 failures)** (`dCen = 0.00000`, `dSz <= 0.00010`, `alpha_max = 0`, `dark% = 0.0%`, `clip% = 0.0%`).
- Класс файлов в `tools/core_boundary.txt`: все 24 изменённых файла в `assets/models/props/` и этот отчёт относятся к классу `open` (0 нарушений границ ядра; локальный отказ `check_core_lock.cmake` в общем рабочем дереве вызван чужим файлом `tools/check_source_rules.cmake` от параллельной волны NEON-59L).

## 5. Готовые строки для `assets/models/props/PROVENANCE.csv`

```csv
acid_canister,repo-blender,soviet_acid_canister_25l,Project-Original,CC0-1.0,GigaHrush2 (Blender),940,256x256,946a402131544d612ac03953d1274e0b111d953b355bb730157ac39919591689,50cd4147a99b20c87bd0b6e2476ee27efeac8e623b1ded75c3b3b89d6f0302ab,assets/models/props/acid_canister.glb,946a402131544d612ac03953d1274e0b111d953b355bb730157ac39919591689,"wave6g_blender: ribbed Soviet acid canister + KISLOTA GOST 4204 stencil, Cycles AO 0.52"
bare_bulb,repo-blender,soviet_lampochka_ilyicha,Project-Original,CC0-1.0,GigaHrush2 (Blender),1344,256x256,fdeaaac2a1decdbedb3db69bd30aff357a81443e565953073c8126977cc8f1ff,0f552205f54ff887e24461a4969a27ac53bdb1917b35710123eda8538f64b35d,assets/models/props/bare_bulb.glb,fdeaaac2a1decdbedb3db69bd30aff357a81443e565953073c8126977cc8f1ff,"wave6g_blender: Soviet E27 hanging bulb with physical Edison threads + phenolic socket, Cycles AO 0.48"
circuit_board,repo-blender,soviet_pcb_k155,Project-Original,CC0-1.0,GigaHrush2 (Blender),1260,256x256,ac1cb0e76abc3b09082fd358da2903cb4fdf6ebdf97e3b7810deef33f47328d7,3c5082c54f3fc1549cb8b6d1dceb55bd62444d39e65d91db200fdd2829075adb,assets/models/props/circuit_board.glb,ac1cb0e76abc3b09082fd358da2903cb4fdf6ebdf97e3b7810deef33f47328d7,"wave6g_blender: 1980s Soviet K155 PCB + DIP ICs + K50 caps + separate solder back, Cycles AO 0.60"
lab_bench,repo-blender,soviet_chemistry_lab_bench,Project-Original,CC0-1.0,GigaHrush2 (Blender),1260,256x256,9559e228140af1bfed515a48ff8e5a448142cb6ae5e69a795071102c47c60de8,07a034f2623bcc65c4b4078959712ee7a6053a70d21deb84b14686449f8b2dc6,assets/models/props/lab_bench.glb,9559e228140af1bfed515a48ff8e5a448142cb6ae5e69a795071102c47c60de8,"wave6g_blender: Soviet lab workstation + slate top + sink/faucet + reagent shelf + 6 drawers, Cycles AO 0.60"
shark_scale,repo-blender,mutant_shark_dermal_scale,Project-Original,CC0-1.0,GigaHrush2 (Blender),1256,256x256,24684a07a73e298fe8ba24b6af2d536916d6410bfabca8972614508e481b51bd,d1bcc546bdbc84ec167e55a59276bcf5dddff674efe9816fb4b543e6216c6f3a,assets/models/props/shark_scale.glb,24684a07a73e298fe8ba24b6af2d536916d6410bfabca8972614508e481b51bd,"wave6g_blender: 5-keel organic mutant shark dermal scale plate, Cycles AO 0.58"
steel_ball,repo-blender,soviet_mill_steel_ball_96kg,Project-Original,CC0-1.0,GigaHrush2 (Blender),1216,256x256,5144dad417508a2fbdfccd0b6732ba2b8e5a4ddc43b1773124181133618ba6ac,c13f902b8d201e66f822e852b7f4175174a3210fdb8e62cf69b734d970374349,assets/models/props/steel_ball.glb,5144dad417508a2fbdfccd0b6732ba2b8e5a4ddc43b1773124181133618ba6ac,"wave6g_blender: cast 96kg iron mill ball + equatorial seam + pitted rust + 96 KG stencil, Cycles AO 0.45"
street_lamp,repo-blender,soviet_nsp_dome_lamp,Project-Original,CC0-1.0,GigaHrush2 (Blender),1480,256x256,de1622890aae0ccc6babbbca58c8e53119f038efc4d4e9a60f9c8e2934c36cda,a18a2e34d6aa73f204d56ad4dd7f4702ca6d7be89f5013126b2fb0cc5c39d583,assets/models/props/street_lamp.glb,de1622890aae0ccc6babbbca58c8e53119f038efc4d4e9a60f9c8e2934c36cda,"wave6g_blender: Soviet enameled dome streetlight + frosted glass + external wire cage, Cycles AO 0.52"
tracked_zhernov,repo-blender,soviet_tracked_zhernov_2,Project-Original,CC0-1.0,GigaHrush2 (Blender),1420,256x256,3500f4fbf905e31cc1557adb8b9ff2d5d438f4e5f1f9673556abb95f996065e4,5b8626bdbe18a61a15bc3e65d25c9ce72be372fe1dbb3e728eea755b1d12812b,assets/models/props/tracked_zhernov.glb,3500f4fbf905e31cc1557adb8b9ff2d5d438f4e5f1f9673556abb95f996065e4,"wave6g_blender: Soviet tracked millstone crawler + fluted drum + hopper + ZHERNOV-2 stencil, Cycles AO 0.60"
trophy_cup,repo-blender,soviet_arena_trophy_cup,Project-Original,CC0-1.0,GigaHrush2 (Blender),1300,256x256,7829ad3a3733ee6a55e1b618e6be7934e3db440db937789bd219aaac0f307eca,19e565a4d92fd34ee979e6057104faf6d0a723a7259e9711c24cb091b6e8c4c6,assets/models/props/trophy_cup.glb,7829ad3a3733ee6a55e1b618e6be7934e3db440db937789bd219aaac0f307eca,"wave6g_blender: patinated brass 2-handle arena chalice + plinth + ARENA 1 MESTO plaque, Cycles AO 0.62"
vacuum_cleaner,repo-blender,soviet_raketa_vacuum_cleaner,Project-Original,CC0-1.0,GigaHrush2 (Blender),1420,256x256,5c673a4c4fa2d2ad78b624187635941ffab9da215e0add00032ea78e8168eaab,44d176b2dc9152745f8827770160ede9c9b7ff5f27416648f3c28c1d7c830ad8,assets/models/props/vacuum_cleaner.glb,5c673a4c4fa2d2ad78b624187635941ffab9da215e0add00032ea78e8168eaab,"wave6g_blender: Soviet Raketa sled vacuum + coiled hose + clipped wand/nozzle, Cycles AO 0.58"
water_valve,repo-blender,soviet_cast_iron_gate_valve,Project-Original,CC0-1.0,GigaHrush2 (Blender),1420,256x256,e183604b1b62fb917592c68104ac7d89ab00fcc5c9c0a912827c2d9d904b011e,de618c5840f3ba5779f6fb589f1128edf66c8e0c65ae07030eff4ca0370f7edf,assets/models/props/water_valve.glb,e183604b1b62fb917592c68104ac7d89ab00fcc5c9c0a912827c2d9d904b011e,"wave6g_blender: hollow-bore flanged cast-iron gate valve + brass stem + 5-spoke red wheel, Cycles AO 0.62"
welding_unit,repo-blender,soviet_gas_welding_cart,Project-Original,CC0-1.0,GigaHrush2 (Blender),1850,256x256,d6c1f68b009b29f2b5b805a65c982fb5f3e06d3ef55fa29c34fae36099f1bbda,d6a87b60041112b5f4c314b5f2bccf92d12ac34469bcfd404e41a9640cfd5944,assets/models/props/welding_unit.glb,d6c1f68b009b29f2b5b805a65c982fb5f3e06d3ef55fa29c34fae36099f1bbda,"wave6g_blender: Soviet GOST 949-73 oxygen/acetylene cart + dual gauge regulators + coiled hoses, Cycles AO 0.56"
```

## 6. Точный список 25 файлов для `git commit --only`

- `assets/models/props/circuit_board.glb`
- `assets/models/props/circuit_board_atlas.png`
- `assets/models/props/lab_bench.glb`
- `assets/models/props/lab_bench_atlas.png`
- `assets/models/props/shark_scale.glb`
- `assets/models/props/shark_scale_atlas.png`
- `assets/models/props/steel_ball.glb`
- `assets/models/props/steel_ball_atlas.png`
- `assets/models/props/street_lamp.glb`
- `assets/models/props/street_lamp_atlas.png`
- `assets/models/props/tracked_zhernov.glb`
- `assets/models/props/tracked_zhernov_atlas.png`
- `assets/models/props/trophy_cup.glb`
- `assets/models/props/trophy_cup_atlas.png`
- `assets/models/props/vacuum_cleaner.glb`
- `assets/models/props/vacuum_cleaner_atlas.png`
- `assets/models/props/water_valve.glb`
- `assets/models/props/water_valve_atlas.png`
- `assets/models/props/welding_unit.glb`
- `assets/models/props/welding_unit_atlas.png`
- `assets/models/props/acid_canister.glb`
- `assets/models/props/acid_canister_atlas.png`
- `assets/models/props/bare_bulb.glb`
- `assets/models/props/bare_bulb_atlas.png`
- `Docs/design_audits/NEON60G_FINAL_PROPS_SWEEP.md`
