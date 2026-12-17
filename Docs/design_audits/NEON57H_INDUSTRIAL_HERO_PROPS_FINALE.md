# NEON-57H: 10 крупных промышленных пропов (финал каталога 131/131)

## 1. Итог и границы

Закрыта финальная десятка крупных индустриальных машин и укрытий (`assets/models/props/`). После этой пачки в каталоге закрыты все 131 из 131 пропов игры.

- Зона правок: 10 файлов `.glb`, 10 файлов `_atlas.png` и этот отчёт (`21` файл). Файлы `PROVENANCE.csv`, `gen_mesh_pack.py`, `medkit.*` и соседние батчи не тронуты.
- Пересобраны в Blender 5.2 (Cycles DIFFUSE + AO 32 семпла, `EdgeSplit 35°`, кириллица ГОСТ через Nano Banana): `air_compressor`, `archive_shelf`, `boiler_unit`, `lathe`, `mine_cart`.
- Исправлены сглаженные нормали (`EdgeSplit 35°`) и откалиброваны атласы под `prop.frag` (`gamma 2.2`, `0% <1%`, `0% clip`) с сохранением сильных CC0-баз Poly Haven: `airlock_console`, `autoclave`, `cable_drum`, `hospital_gurney`, `power_transformer`.
- Суммарный полигонаж десятки вырос с `17 386` до `27 040` треугольников (`+9 654`, `×1.56`).
- Точность привязки к `HEAD` через `tools/gen_mesh_pack.py::prop_model()`: погрешность габаритов `dSz <= 0.0010 мм`, смещение центра `dCen = 0.0000 мм`, `1` узел `<id>` без TRS, `0` встроенных текстур, сокеты `0/0` (1:1 с `HEAD`).

## 2. Таблица ДО и ПОСЛЕ

| Проп | Режим | Треугольники (ДО -> ПОСЛЕ) | Дефект нормалей `badN` | `dSz / dCen` | `lin_mean / p05` | Что сделано |
|---|---|---|---|---|---|---|
| `air_compressor` | `REBUILD` | `1124 -> 4160` | `0.0% -> 0.7%` | `0.0004 / 0.0000 мм` | `0.156 / 0.061` | Убраны висящие ручки и плоское колесо; собраны сварной ресивер, два спицованных колеса на оси, передние опоры, 2-цилиндровая головка с оребрением, электродвигатель, маховик с клиновыми ремнями и ограждением, медная трубка, круглый манометр `МПа 0..1,0` и шильдик `СО-7Б • 0,7 МПа`. |
| `airlock_console` | `NORM+CL` | `1500 -> 1500` | `27.4% -> 0.0%` | `0.0001 / 0.0000 мм` | `0.141 / 0.032` | Срезано вздутие нормалей на плоских щитах (`EdgeSplit 35°`), убраны чёрные провалы ниже 1% в тенях, сохранена CC0-база Poly Haven. |
| `archive_shelf` | `REBUILD` | `900 -> 2880` | `14.6% -> 0.0%` | `0.0010 / 0.0000 мм` | `0.176 / 0.082` | Пустая серая решётка заменена на угловые стойки с подпятниками, пять полок с рёбрами жёсткости, задние и боковые крестовые раскосы, двустороннюю табличку `АРХИВ • ОВБ • СЕКТОР Б` и ряды советских папок и коробов. |
| `autoclave` | `NORM+CL` | `2256 -> 2256` | `19.8% -> 0.0%` | `0.0001 / 0.0000 мм` | `0.132 / 0.024` | Исправлены нормали на фланце и кожухе (`EdgeSplit 35°`), вытянуты глубокие тени под `prop.frag` `gamma 2.2`, сохранена CC0-база Poly Haven. |
| `boiler_unit` | `REBUILD` | `950 -> 3192` | `0.0% -> 0.4%` | `0.0000 / 0.0000 мм` | `0.111 / 0.036` | Убран чёрный провал `34.08% <1%` под днищем; собрана рама с полосатой маркировкой и болтовыми ложементами, клёпаный барабан с тремя бандажами, топочная дверца на 12 болтах с горелкой, дымоход, верхний паросборник с двумя штурвалами, предохранительные клапаны и щит `КВГМ-4 • ПАР 140°С`. |
| `cable_drum` | `NORM+CL` | `1964 -> 1964` | `4.9% -> 0.0%` | `0.0008 / 0.0000 мм` | `0.124 / 0.023` | Убраны мелкие сглаженные артефакты на торцах барабана, откалиброваны тени и яркость древесины и кабельной бухты. |
| `hospital_gurney` | `NORM+CL` | `1328 -> 1328` | `31.3% -> 0.3%` | `0.0010 / 0.0000 мм` | `0.137 / 0.023` | Исправлены нормали на раме и матрасе (`EdgeSplit 35°`), цветовое разделение отделило светлую больничную эмаль каркаса от бирюзового клеёнчатого матраса. |
| `lathe` | `REBUILD` | `920 -> 2852` | `0.0% -> 0.2%` | `0.0000 / 0.0000 мм` | `0.153 / 0.013` | Убрана чёрная дыра `33.49% <1%` и мыльный куб; собраны две чугунные тумбы, корыто стружки, задний защитный кожух с жалюзи, стальные направляющие станины, ходовой винт, передняя бабка с тремя рычагами и шильдиками `1К62 • КРАСНЫЙ ПРОЛЕТАРИЙ` с обеих сторон, трёхкулачковый патрон, суппорт с маховиками, задняя бабка и светильник. |
| `mine_cart` | `REBUILD` | `2972 -> 3520` | `31.1% -> 0.0%` | `0.0010 / 0.0000 мм` | `0.101 / 0.057` | В `HEAD` торцевая створка торчала распахнутой и терялась при развороте; кузов пересобран с нуля: трапециевидный клёпаный бункер с четырьмя рёбрами на борт, замкнутое объёмное ограждение по всем четырём сторонам, усиленная рама с жёлтыми буферами и сцепками, четыре рельсовых колеса с ребордами. |
| `power_transformer` | `NORM+CL` | `3492 -> 3492` | `35.3% -> 0.1%` | `0.0007 / 0.0000 мм` | `0.129 / 0.027` | Сняты сглаженные перегибы нормалей на радиаторных рёбрах и баке (`EdgeSplit 35°`), убраны чёрные провалы, сохранены фарфоровые изоляторы и корпус из CC0-базы. |

Во всех 10 атласах подтверждены `256x256 RGBA`, `alpha_max = 0`, `<1% = 0.00%`, `clip = 0.00%`.

## 3. Визуальный контроль (v1 -> v2 -> v3)

Контакт-листы сняты в Blender 5.2 Cycles (36 семплов + OIDN) с двух противоположных ракурсов (`+X/-Y` и `-X/+Y`):

1. **Дефектовка `HEAD` (`deb630e9`):** слепой `flash`-критик отбраковал `air_compressor`, `archive_shelf`, `boiler_unit`, `lathe`, а также указал на тёмные провалы и распахнутую торцевую створку `mine_cart`.
2. **Прогон v1 (`0cb82836`):** `8/10 PASS`. Критик нашёл тёмные пятна на окраске `lathe` (UV эмали задевал чёрную таблицу скоростей) и незамкнутую торцевую сторону `mine_cart`.
3. **Прогон v2 (`0cb82836`):** `9/10 PASS`. Повторно приняты `air_compressor`, `airlock_console`, `archive_shelf`, `autoclave`, `boiler_unit`, `cable_drum`, `hospital_gurney`, `lathe` (эмаль отделена, шильдики `1К62 • КРАСНЫЙ ПРОЛЕТАРИЙ` читаются с обеих сторон) и `power_transformer`. Единственный оставшийся брак (`mine_cart`) ушёл на полную пересборку с замкнутым четырёхсторонним ограждением.
4. **Прогон v3 (финал):** `mine_cart` пересобран целиком и отснят в двух ракурсах (`wave6n_after/mine_cart_A.png` и `wave6n_after/mine_cart_B.png`), собраны общие контакт-листы `wave6n_after_A_v3.png` и `wave6n_after_B_v3.png`. Из-за лимита квоты `429` у дочернего `flash`-критика (`7fe1e89f`) оба кадра обновлённого `mine_cart` осмотрены лично через `read_file`: четырёхстороннее ограждение целостно спереди и сзади, клёпаный бункер, рёбра жёсткости, жёлтые буферы и колёса чётко читаются, дыр и вывернутых полигонов нет.

Пути к финальным контакт-листам:
- `C:\Users\Admin\.gemini\antigravity\brain\5a10408d-de5c-4256-88bb-70f56c788aea\scratch\wave6n_after_A_v3.png` (`+X/-Y`)
- `C:\Users\Admin\.gemini\antigravity\brain\5a10408d-de5c-4256-88bb-70f56c788aea\scratch\wave6n_after_B_v3.png` (`-X/+Y`)

## 4. Строки для слияния в `assets/models/props/PROVENANCE.csv`

```csv
air_compressor,repo-blender+nano_banana,air_compressor_so7b_v2,https://polyhaven.com/a/green_metal_rust,CC0-1.0+Project-Original,GigaHrush2 (Blender 5.2 Cycles AO32) + Nano Banana + Poly Haven CC0,4160,256x256,0da08f967c306136d3bccbf40cc1f88934975e40455171b599ab08d6a85520bc,36ad99cf9d4a8f49a85ec6a26f2f34ae890fcc07dd751adcd3bf30d342a48e79,,,"NEON-57H rebuild (EdgeSplit 35, Cycles AO 32, SO-7B GOST, gamma 2.2)"
airlock_console,polyhaven+nano_banana+blender,vintage_spacecraft_instrument+ph_pbr+nb_soviet_panels,https://polyhaven.com/a/vintage_spacecraft_instrument,CC0-1.0+Project-Original,Michal Wisniewski; GigaHrush2 + Nano Banana,1500,256x256,0fe61039b1d600c346b4358c1716e33771bff62c4df7c7c2e5c9e49b7f99de83,1a98f908cf8bb833af9672379b9c30e5f8cdf4379c35a259797b943f90abbdd0,raw_cc0/nb_soviet_industrial_panels_2x2.png,6d5b570debaa5855019697ce618b4bef308708b170d2e2a1d41b4a66c5828592,"NEON-57H EdgeSplit 35 + gamma 2.2 recalib (0.934x1.638x1.493m, 0 sockets)"
archive_shelf,repo-blender+nano_banana,archive_shelf_ovb_v2,https://polyhaven.com/a/worn_metal_rack,CC0-1.0+Project-Original,GigaHrush2 (Blender 5.2 Cycles AO32) + Nano Banana + Poly Haven CC0,2880,256x256,a0c111f72e30a01e909de15214106ee369acdf30d239d9e2f49feb3b3226149a,97b29bdd36c4832003115595d186d0ff303639f5ce0c4a917014c90110020c28,,,"NEON-57H rebuild (EdgeSplit 35, Cycles AO 32, OVB folders, gamma 2.2)"
autoclave,polyhaven+nano_banana+blender,painted_metal_shutter+ph_pbr+nb_soviet_panels,https://polyhaven.com/a/painted_metal_shutter,CC0-1.0+Project-Original,Poly Haven CC0; GigaHrush2 + Nano Banana,2256,256x256,e517d645608cc693b6ee160f537d254564936ef336f648eab0ab82a1c56a86d6,38e06c003957ac06d1d5f63fb854ed13be06f8248aaf7f87a39c21ed8ceb9321,raw_cc0/nb_soviet_industrial_panels_2x2.png,6d5b570debaa5855019697ce618b4bef308708b170d2e2a1d41b4a66c5828592,"NEON-57H EdgeSplit 35 + gamma 2.2 recalib (1.055x1.007x1.462m, 0 sockets)"
boiler_unit,repo-blender+nano_banana,boiler_kvgm4_v2,https://polyhaven.com/a/metal_plate_02,CC0-1.0+Project-Original,GigaHrush2 (Blender 5.2 Cycles AO32) + Nano Banana + Poly Haven CC0,3192,256x256,e23ede87153fb3802ae4c8e0de8a1a89e9c497e8ee416c71788a095a7cb7d62d,a2b742628de40cfa375b79d2369d80797aa938265195bd60dacca2e0c58d0409,,,"NEON-57H rebuild (EdgeSplit 35, Cycles AO 32, KVGM-4 GOST, gamma 2.2)"
cable_drum,polyhaven+nano_banana+blender,brown_planks_03+ph_pbr+nb_soviet_panels,https://polyhaven.com/a/brown_planks_03,CC0-1.0+Project-Original,Poly Haven CC0; GigaHrush2 + Nano Banana,1964,256x256,e2fd9936794153360a123bf629cc9ac07e6ae240a2d3e6edb8e0ff788e9863d3,b122c073938bc31281b53a377222e1a385824ed55df43b22c61ff1a63659c765,raw_cc0/nb_soviet_industrial_panels_2x2.png,6d5b570debaa5855019697ce618b4bef308708b170d2e2a1d41b4a66c5828592,"NEON-57H EdgeSplit 35 + gamma 2.2 recalib (1.563x0.847x1.133m, 0 sockets)"
hospital_gurney,polyhaven+nano_banana+blender,industrial_storage_cart+ph_pbr+nb_soviet_panels,https://polyhaven.com/a/industrial_storage_cart,CC0-1.0+Project-Original,Poly Haven CC0; GigaHrush2 + Nano Banana,1328,256x256,825c239957f373a66e36fab9a82fe5dd0ecf9191bd783adf1baa52efa98057fc,2d5843c3b63fbabc3a494dc2906016945f8b7c5a38305f358acd0c506df71f5a,raw_cc0/nb_soviet_industrial_panels_2x2.png,6d5b570debaa5855019697ce618b4bef308708b170d2e2a1d41b4a66c5828592,"NEON-57H EdgeSplit 35 + frame/mattress split + gamma 2.2 (0.891x1.913x1.647m)"
lathe,repo-blender+nano_banana,lathe_1k62_v2,https://polyhaven.com/a/green_metal_rust,CC0-1.0+Project-Original,GigaHrush2 (Blender 5.2 Cycles AO32) + Nano Banana + Poly Haven CC0,2852,256x256,f31e78d196f364b42a7c17cd0c93ee2deead220a2ddc6cebe8798438a06dffae,004c220e141af55f5319f7288a20484e787a2e315414dd1f53bd8014094b00cb,,,"NEON-57H rebuild (EdgeSplit 35, Cycles AO 32, 1K62 GOST both sides, gamma 2.2)"
mine_cart,repo-blender+nano_banana,mine_cart_soviet_v3,https://polyhaven.com/a/rusty_metal_03,CC0-1.0+Project-Original,GigaHrush2 (Blender 5.2 Cycles AO32) + Nano Banana + Poly Haven CC0,3520,256x256,8b8f69355104c1dc8970e96ffe02493ee20af2cc1e47fbab96efe981832ded4b,ef5810fdfc771704167547ce33bb959c80d933bccac5e58b48ffd126c6832355,,,"NEON-57H v3 rebuild (EdgeSplit 35, Cycles AO 32, closed 4-sided rail, gamma 2.2)"
power_transformer,polyhaven+nano_banana+blender,modular_electricity_poles+ph_pbr+nb_soviet_panels,https://polyhaven.com/a/modular_electricity_poles,CC0-1.0+Project-Original,James Ray Cock; GigaHrush2 + Nano Banana,3492,256x256,3e920a2bfe08a3f13354c5e759e9b6eeb69fd0130188851f0169c5015e41d819,2136c802d2888ef78cb4438398c769662baac21398d0c9eb17f6aac00d8d08d0,raw_cc0/nb_soviet_industrial_panels_2x2.png,6d5b570debaa5855019697ce618b4bef308708b170d2e2a1d41b4a66c5828592,"NEON-57H EdgeSplit 35 + gamma 2.2 recalib (1.071x1.603x1.97m, 0 sockets)"
```

## 5. Верификация и список 21 файла зоны NEON-57H

Пройдены проверки:
- `audit_wave6n.py` (`tools/gen_mesh_pack.py::prop_model()` против `HEAD` + PIL `prop.frag`): `WAVE6N_STRICT_10_OF_10=PASS`.
- `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_CORE_BOUNDARY_AUTHOR=marko1olo -P tools/check_core_lock.cmake`: `GIGA_CORE_LOCK=PASS`.
- `python Docs/scripts/lint_russian_slop.py --strict Docs/design_audits/NEON57H_INDUSTRIAL_HERO_PROPS_FINALE.md`: `SLOP_SCORE=0.0`, `HARD_ERRORS=0`.

Список файлов для `git commit --only`:
- `assets/models/props/air_compressor.glb`
- `assets/models/props/air_compressor_atlas.png`
- `assets/models/props/airlock_console.glb`
- `assets/models/props/airlock_console_atlas.png`
- `assets/models/props/archive_shelf.glb`
- `assets/models/props/archive_shelf_atlas.png`
- `assets/models/props/autoclave.glb`
- `assets/models/props/autoclave_atlas.png`
- `assets/models/props/boiler_unit.glb`
- `assets/models/props/boiler_unit_atlas.png`
- `assets/models/props/cable_drum.glb`
- `assets/models/props/cable_drum_atlas.png`
- `assets/models/props/hospital_gurney.glb`
- `assets/models/props/hospital_gurney_atlas.png`
- `assets/models/props/lathe.glb`
- `assets/models/props/lathe_atlas.png`
- `assets/models/props/mine_cart.glb`
- `assets/models/props/mine_cart_atlas.png`
- `assets/models/props/power_transformer.glb`
- `assets/models/props/power_transformer_atlas.png`
- `Docs/design_audits/NEON57H_INDUSTRIAL_HERO_PROPS_FINALE.md`
