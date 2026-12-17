# NEON-58F: Переработка 9 предметных 3D-моделей (Волна 6B)

В Волне 6B заменены девять низкополигональных болванок в `assets/models/props/` на многодетальные модели Blender 5.2 с фасками, запечённым Cycles AO (`512×512` с даунсемплингом до `256×256`) и советскими 2D-развёртками Nano Banana. Зона NEON-57, `data/props.csv`, `assets/models/props/PROVENANCE.csv` и `tools/gen_mesh_pack.py` не тронуты: общий генератор и слияние провенанса выполнит L1.

## Таблица ДО → ПОСЛЕ и контроль контракта

Все девять моделей прошли `gen_mesh_pack.prop_model()`, `gen_mesh_pack.read_png()` и прямую сверку с `git show HEAD:assets/models/props/<id>.glb`. Смещение центра равно `0.000 мм`, отклонение габаритов не превышает `0.10 мм` (округление до четвёртого знака), в каждом файле ровно один узел `<id>` без transform и без лишних пустышек, каждый атлас сохранён как `256×256` RGBA с `A=0`.

| Предмет (`id`) | Треугольники ДО → ПОСЛЕ | Габарит glTF (м) | Погрешность габарита / центра vs HEAD | Средний RGB и яркость `p05..p95` | Геометрия и развёртка |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `briquette` | `108 → 1076` | `0.0896 × 0.0420 × 0.1400` | `0.095 мм / 0.000 мм` | `[97.1, 86.2, 62.8]`, `0.07..0.60` | Примятая крафт-обёртка со складками и фольгой на углу, сложенные торцевые клапаны, две перетяжки шпагатом с узлами, красный штамп «КОНЦЕНТРАТ ГОСТ 19327» |
| `loaf` | `120 → 934` | `0.1100 × 0.0488 × 0.0550` | `0.015 мм / 0.000 мм` | `[95.3, 70.0, 52.9]`, `0.08..0.52` | Формовая ржаная буханка с расклешённым низом, кантом формы, куполом и четырьмя косыми надрезами, припудренная мукой корка |
| `bandage_roll` | `112 → 1292` | `0.0700 × 0.0800 × 0.0690` | `0.064 мм / 0.000 мм` | `[137.4, 130.4, 117.4]`, `0.09..0.81` | Спиральные торцы с пустой картонной гильзой, отстающий край марли, рельефная бумажная обечайка со штампом «БИНТ ГОСТ 1172-75» |
| `bottle` | `324 → 1152` | `0.0754 × 0.2800 × 0.0744` | `0.085 мм / 0.000 мм` | `[76.2, 75.1, 46.9]`, `0.09..0.78` | Советская бутылка 0.5 л из тёмно-зелёного стекла с донным углублением, гранёной пяткой, венчиком, гофрированной пробкой, кольереткой и этикеткой «НАПИТОК ГОСТ 6687» |
| `jar` | `360 → 1402` | `0.0900 × 0.1174 × 0.0886` | `0.033 мм / 0.000 мм` | `[91.4, 81.1, 59.4]`, `0.09..0.60` | Стеклянная банка с резьбовым горлом и мутным рассолом, гофрированный крафтовый колпак на жестяной крышке, обвязка шпагатом с хвостиками, этикетка «КОНСЕРВЫ ГОСТ» |
| `bucket` | `376 → 1620` | `0.2722 × 0.3000 × 0.2406` | `0.092 мм / 0.000 мм` | `[93.3, 96.0, 93.6]`, `0.08..0.64` | Полая оцинкованная бадья с внутренними стенками, вальцованным ободом, двумя рёбрами жёсткости, вмятиной на боку, заклёпанными ушками и проволочной дужкой с деревянной ручкой |
| `meat_lump` | `192 → 606` | `0.0900 × 0.0600 × 0.0900` | `0.000 мм / 0.000 мм` | `[121.7, 72.8, 63.8]`, `0.08..0.65` | Асимметричный рваный кусок сырого мраморного мяса из трёх долей с глубоким разломом и торчащим осколком ребра |
| `meat_rune` | `144 → 1320` | `0.1800 × 0.0324 × 0.1506` | `0.058 мм / 0.000 мм` | `[93.5, 62.9, 56.0]`, `0.09..0.43` | Сшитая органическая табличка из некротической плоти с резными бороздами знака Самосбора, рубцовым кантом и восемью костяными шипами по краю |
| `medkit` | `132 → 468` | `0.1276 × 0.0564 × 0.2000` | `0.100 мм / 0.000 мм` | `[114.9, 86.6, 56.8]`, `0.12..0.61` | Металлическая аптечка с фасками, утопленным стыком крышки, двумя петлями, защёлкой, скобой для переноски и красным крестом с трафаретом «АПТЕЧКА» в `slot=0` |

## Визуальная проверка и исправленные дефекты

Контрольная 3×3 превью-сетка отрендерена в Cycles поверх финальных `.glb` и `256×256` атласов (`scratch/wave6b_work/wave6b_preview_grid.png`). На первом прогоне осмотр выявил пять артефактов запекания и пересечений:
1. `bucket`: вмятина внешней стенки пробивала внутреннюю из-за нехватки промежуточных колец. Добавлены парные внутренние кольца, чёрное пятно ушло.
2. `bandage_roll`: `solidify` на свободном язычке марли давал вывернутые нормали и перекрывал надпись. Язычок перестроен замкнутой двухсторонней лентой с выносом за обечайку и смещением вправо от букв.
3. `briquette`: торцевые клапаны пересекались с корпусом, а средний шнур закрывал штамп. Клапаны вынесены на `0.9 мм` замкнутыми призмами, перетяжка разведена к краям блока.
4. `jar`: край жестяной крышки просвечивал сквозь складки крафта. Радиус крышки уменьшен внутрь горловины колпака.
5. `bottle`: нижний край кольеретки цеплял плечо стекла. Радиус ленты поднят на `0.9 мм` над профилем горлышка.

На повторном прогоне все девять ячеек превью-сетки чистые, без чёрных пятен, клиппинга и перекосов развёртки.

## Строки для слияния в `assets/models/props/PROVENANCE.csv`

```csv
briquette,repo-blender,briquette_soviet_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1076,256x256,cc232714caa026e9d1b23286c723e999fa63166e057357622414486965bc9884,716f3c82f47c6c06268c4c22b0e749dd5e4f86c847fc68493fb1ed22fdf64ca6,scratch/build_wave6b_props.py,wave6b_cycles_ao,cycles_ao_24s_512to256_a0
loaf,repo-blender,loaf_darnitsky_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),934,256x256,0397dfb768ee2f81973525db0052c97170f075bfb2db5820c8f0a580a06ba6b5,f6be530b7e445446c7c7a46475917e3a5e1874b92dfa638f57ce9baec492b490,scratch/build_wave6b_props.py,wave6b_cycles_ao,cycles_ao_24s_512to256_a0
bandage_roll,repo-blender,bandage_gost_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1292,256x256,0391448f2b0461ad4d63cd8c9128c0558b47996a13010292288f50233f477776,0dc43d7fe6b09bfc4d2f8318bc5d68d3beb0dea214d5bfc53925c45ced823078,scratch/build_wave6b_props.py,wave6b_cycles_ao,cycles_ao_24s_512to256_a0
bottle,repo-blender,bottle_soviet_05l_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1152,256x256,742dd5dd9855cd636b6b245fc1e40fa7411589bf95e8c891b593aa4287d6ba8f,84fc64ee37a3e950b4e3efd9d402c20be848a529e4f7e42d7c4185c030ce0c72,scratch/build_wave6b_props.py,wave6b_cycles_ao,cycles_ao_24s_512to256_a0
jar,repo-blender,jar_preserve_soviet_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1402,256x256,22c410fbaa96a13ea2d31b4fc060b7eb59dea3c2b4f4b0c811ea3a5fae076fa5,ee9dc63ae25d6427ea2bd6a72a74218c45464c54a672fd7cd21805f10765d5b4,scratch/build_wave6b_props.py,wave6b_cycles_ao,cycles_ao_24s_512to256_a0
bucket,repo-blender,bucket_galvanized_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1620,256x256,7471d6cab9847453bb7424339616ca6fe1b67ec80db7cf6f07881ec2c11e9f61,456a9579c70b1967a642cbf62f5bb5f7c1ab80900183f0e8b6c74b473891431b,scratch/build_wave6b_props.py,wave6b_cycles_ao,cycles_ao_24s_512to256_a0
meat_lump,repo-blender,meat_lump_samosbor_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),606,256x256,2c2ec0bd019cdb491aec2e27a138c47dd99421b1d8f947b74a844a9503cdad11,0727b5b620d599b1e2f971cc3574e5f0f67b046426683a4fddc07a8403f37835,scratch/build_wave6b_props.py,wave6b_cycles_ao,cycles_ao_24s_512to256_a0
meat_rune,repo-blender,meat_rune_samosbor_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1320,256x256,28dee55cdb1b70fb9eedde4eac0d83a9efd6b05f9ef3af333a80b1a681912d61,6a57f5157d5ad8e54cfb9f71c7b4c893ebe136cd3507f8d1c8d60a6cc43caafc,scratch/build_wave6b_props.py,wave6b_cycles_ao,cycles_ao_24s_512to256_a0
medkit,repo-blender,medkit_soviet_box_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),468,256x256,5956102fcd084bac7a9285f9eebb00f92cc958612038fa476d2e0cccd9966965,e5ceea67a1ded8840a3009244005daa9a01217b513398edf8f99315bcdeb9a79,scratch/build_wave6b_props.py,wave6b_cycles_ao,cycles_ao_24s_512to256_a0
```
