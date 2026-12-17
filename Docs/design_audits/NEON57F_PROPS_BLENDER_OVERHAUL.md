# NEON-57F: Дефектовка и переделка 12 боевых и индустриальных пропов (Волна 6H)

## 1. Итог и границы

Проведена дефектовка 12 текущих `repo-blender` и настенных пропов из `HEAD` через Cycles-рендер с двух сторон (`+X` и `-X`) и слепого `flash`-критика:

- **9 пропов пересобраны с нуля** в `Blender 5.2` с многосоставной геометрией, фасками, `Cycles DIFFUSE + Cycles AO (32 spp)` и советскими текстурами 1980-х от `Nano Banana`: `foam_grenade_6p10`, `grenade`, `brass_knuckles`, `pill_pack`, `blood_blob`, `device_box`, `filing_cabinet`, `stone_idol`, `flood_lamp`.
- **3 настенных пропа сохранили исходную геометрию `HEAD`** (`electrical_shield`, `medicine_cabinet`, `notice_board` — слепой критик подтвердил уровень Steam на их реальном фасаде `-X`), их атласы откалиброваны под `prop.frag` (`gamma 2.2`, `RGBA A=0`, `0.00% <1%`, `0.00% clip`; на `medicine_cabinet` снижена пересвеченная эмаль `lin_mean 0.499 → 0.349`).
- Суммарная геометрия 12 пропов выросла с `8 216` до `17 337` треугольников (`×2.11`), при этом все 12 `.glb` сохранили габарит (`dSz <= 0.0008 мм`), центр (`dCen = 0.0000 мм`), `1` узел `<id>` без смещения, поворота и масштаба, и сокеты (`[]`) 1:1 с `HEAD`.
- `assets/models/props/PROVENANCE.csv`, `tools/gen_mesh_pack.py`, `medkit.*` и чужие зоны не трогались. Готовые 64-символьные SHA-256 и CSV-строки для `PROVENANCE.csv` приведены в §4.

## 2. Таблица ДО → ПОСЛЕ (все 12 пропов)

| Проп | Статус | `tris` ДО → ПОСЛЕ | `dSz` / `dCen` vs `HEAD` | Атлас `256×256` (`prop.frag` `gamma 2.2`) | Что изменено |
|---|---|---|---|---|---|
| `foam_grenade_6p10` | `REBUILD` | `650 → 1572` | `0.0006` / `0.0000 мм` | `RGBA A=0`, `mean=0.118`, `p05=0.059`, `<1%=0%`, `clip=0%` | Ребристый корпус 24 грани, 4 сопла, запал с красной пломбой, скоба, шплинт с кольцом и трафарет `6П10 • ПЕНА`. |
| `grenade` | `REBUILD` | `650 → 2912` | `0.0007` / `0.0000 мм` | `RGBA A=0`, `mean=0.108`, `p05=0.074`, `<1%=0%`, `clip=0%` | Настоящая Ф-1: 40 выпуклых гранёных чугунных квадратов `8×5` поверх ядра, гекс-гайка УЗРГМ, плавная 11-узловая скоба, ушко шплинта и круглое кольцо. |
| `brass_knuckles` | `REBUILD` | `650 → 1976` | `0.0007` / `0.0000 мм` | `RGBA A=0`, `mean=0.133`, `p05=0.066`, `<1%=0%`, `clip=0%` | 4 гладких овальных кольца `20×10`, дуга ударной кромки, плавный ладонный упор без лишних перемычек и состаренная тёплая латунь. |
| `pill_pack` | `REBUILD` | `668 → 2144` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.340`, `p05=0.054`, `<1%=0%`, `clip=0%` | Фольгированный блистер `ЭТАПЕРАЗИН • 10 ТАБЛ.` с бортиком, перфорацией и 10 молочно-белыми круглыми таблетками с фаской и риской. |
| `blood_blob` | `REBUILD` | `680 → 1264` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.091`, `p05=0.025`, `<1%=0%`, `clip=0%` | Сглаженный `subdiv=3` кластер из 7 асимметричных органических долей, 4 извитых жильных жгута, влажный багровый контраст вместо `37%` чёрного. |
| `device_box` | `REBUILD` | `600 → 1112` | `0.0003` / `0.0000 мм` | `RGBA A=0`, `mean=0.283`, `p05=0.036`, `<1%=0%`, `clip=0%` | Советский стрелочный тестер `Ц4315`: утопленное окно шкалы `V Ω mA`, поворотный тумблер, 4 кнопки, 3 гнезда щупов, проволочная скоба; чёрный провал `51.4% → 0.00%`. |
| `filing_cabinet` | `REBUILD` | `720 → 2104` | `0.0007` / `0.0000 мм` | `RGBA A=0`, `mean=0.157`, `p05=0.066`, `<1%=0%`, `clip=0%` | Цельнометаллический шкаф `КАРТОТЕКА • ОВБ` (вместо проволочного стеллажа): цоколь, карниз, 4 ящика с приоткрытым вторым, 8 стальных ручек, латунные рамки `ДЕЛА № 1-48` и замок. |
| `stone_idol` | `REBUILD` | `749 → 880` | `0.0008` / `0.0000 мм` | `RGBA A=0`, `mean=0.104`, `p05=0.048`, `<1%=0%`, `clip=0%` | Цельный базальтовый идол без оторванных осколков: ступенчатый алтарь, грудная стела с резьбой, надбровная дуга, глазницы, трёхрогая корона. |
| `flood_lamp` | `REBUILD` | `650 → 1596` | `0.0005` / `0.0000 мм` | `RGBA A=0`, `mean=0.322`, `p05=0.052`, `<1%=0%`, `clip=0%` | Литой алюминиевый плафон с рёбрами охлаждения, 6 болтами рамы, рифлёным янтарно-белым стеклом, чистой 3D-решёткой и кабельным вводом; чёрный провал `50.0% → 0.00%`. |
| `medicine_cabinet` | `CALIB` | `700 → 700` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.349`, `p05=0.066`, `<1%=0%`, `clip=0%` | Геометрия `HEAD` сохранена (`-X` фасад `АПТЕЧКА` с крестом и замком), яркость эмали опущена `0.499 → 0.349`, `<1%` убран до `0.00%`. |
| `notice_board` | `CALIB` | `700 → 700` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.280`, `p05=0.026`, `<1%=0%`, `clip=0%` | Геометрия `HEAD` сохранена (`-X` рама `ОБЪЯВЛЕНИЯ` с листовками и кнопками), выставлен пол `sRGB >= 32`, `<1%` убран `0.7% → 0.00%`. |
| `electrical_shield` | `CALIB` | `749 → 749` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.237`, `p05=0.047`, `<1%=0%`, `clip=0%` | Геометрия `HEAD` сохранена (`-X` щиток `380В` с молнией и вентиляцией), выставлен пол `sRGB >= 32`, `<1%` убран `0.2% → 0.00%`. |

## 3. Цикл слепого `flash`-критика (дефектовка → v1 → v2)

1. **Дефектовка `HEAD` (`wave6h_before_front.png` + `wave6h_flip_sheet.png`):** выявлено, что `electrical_shield`, `medicine_cabinet` и `notice_board` несут качественный фасад на `-X` (`KEEP` + калибровка яркости), тогда как остальные 9 пропов имели примитивы, битую геометрию или провалы в чёрный `21–51%`.
2. **Ревью v1 (`wave6h_after_v1.png`):** критик поставил `8/12 PASS` и отбраковал 4 пропа:
   - `grenade`: сглаженная вафля читалась гладким яйцом, ломаная скоба УЗРГМ.
   - `brass_knuckles`: бугры на стыках колец, лишняя перемычка в ладони, глиняный тон.
   - `pill_pack`: тёмно-серые «гайки» с диагональным швом нормалей на куполах.
   - `blood_blob`: угловатый низкополигональный вид сухого мятого камня.
   - Плюс два замечания: сдвиг надписи `6П10 • ПЕНА` влево и мягкий UV постамента `stone_idol`.
3. **Правки и ревью v2 (`wave6h_after_v2.png`):** все 4 `FIX` и оба замечания закрыты; повторный вердикт слепого `flash`-критика — **`12/12 PASS`**.

## 4. Строки для слияния в `assets/models/props/PROVENANCE.csv`

```csv
blood_blob,repo-blender+nano_banana,blood_blob_samosbor_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,1264,256x256,eb4afd081579cd34318db6a8a22cfd3d7c687570c7a8df44202de020dbb79494,69a77c4e08e0b1e4c2e4d5f25bf9f79ff3f1374981ecbc50983bc3a0d81e2cf7,,,"NEON-57F wave6h: smooth subdiv-3 multi-lobe biomass + 4 sinew tendrils, Cycles AO 32, RGBA A=0, gamma 2.2"
brass_knuckles,repo-blender+nano_banana,brass_knuckles_cast_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,1976,256x256,e9f65a0e04c21d68186a896bd11845c5c073a83b0ffba90fba67274873ee02e2,5ee0463df45d0d9bd0169548ed53d63bfd86948620a558f05cf2ceec00d2ffb1,,,"NEON-57F wave6h: cast brushed brass 4 oval rings + smooth palm arch + strike brow, Cycles AO 32, RGBA A=0, gamma 2.2"
device_box,repo-blender+nano_banana,device_box_c4315_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,1112,256x256,c4807584d1361238bec026f52a137a9711e832172fa01a0d56037bf6ec1845ee,bd86043e704f754782744f7529226b00cc311eeb3423e4b3fe4f1c4a8bea986b,,,"NEON-57F wave6h: Soviet C4315 analog multimeter + dial + rotary knob + jacks + bail, Cycles AO 32, RGBA A=0, gamma 2.2"
electrical_shield,polyhaven,utility_box_01,https://polyhaven.com/a/utility_box_01,CC0-1.0,James Ray Cock,749,256x256,55e1940fc9e71b54b23d0cbaa4b9411a6646509f6c02db779afc7101b6d6db55,718fdd4a54aaf1c0318d92eef448f20d4038246fa2843570d3d90581b037c915,Docs/staged/2d_signs/electrical_shield_atlas_patch.png,673c7f9369c57a361795c9fc3e3aff7271354652f9dd7d2731249abd5e7e498f,"NEON-57F wave6h: HEAD mesh kept, RGBA A=0 gamma 2.2 floor >=32 (<1%=0.00%)"
filing_cabinet,repo-blender+nano_banana,filing_cabinet_ovb_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,2104,256x256,ad5410f9a9e9aa79997c0ae55400ef2fd7f156a8646e64e891418c3fc7dc7268,003d41f9a2dba00796fcb517362cd6f75613ac180c51e078d13d61f2f3c68763,,,"NEON-57F wave6h: Soviet steel archival cabinet + 4 drawers + handles + brass labels, Cycles AO 32, RGBA A=0, gamma 2.2"
flood_lamp,repo-blender+nano_banana,flood_lamp_nbp_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,1596,256x256,9ea3916f9852db9831923dcf9a5ded5554dd5d560c86664543485dff26200f6d,254c4a89bd41842806d2ccb7765a91bf4d9dfaf662d6b28a4d3cc0d68a9a34f7,,,"NEON-57F wave6h: Soviet industrial bulkhead lamp + fluted glass + 3D wire cage + yoke, Cycles AO 32, RGBA A=0, gamma 2.2"
foam_grenade_6p10,repo-blender+nano_banana,foam_grenade_6p10_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,1572,256x256,6ff047af55208cf243d267b4f6d07aa2de687ad5aba12e12ee6253a946ab8eb4,217739bf1a091cecf810c3d39ebb1b43d255c9555ba311cb682abe931f06d03b,,,"NEON-57F wave6h: Soviet 6P10 ribbed canister + UZRGM lever + pin ring + red stripe, Cycles AO 32, RGBA A=0, gamma 2.2"
grenade,repo-blender+nano_banana,f1_lemonka_uzrgm_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,2912,256x256,4cc3a0ca7823ca269aed1fd80e0b1fc904f3cd518c1491d48215ec2a1a46e03a,47477503dcce1121127960497424ad85b61a2105570cc690b66c441a61103250,,,"NEON-57F wave6h: Soviet F-1 40-block waffle jacket + smooth UZRGM lever + eyelet + ring, Cycles AO 32, RGBA A=0, gamma 2.2"
medicine_cabinet,polyhaven,medical_box,https://polyhaven.com/a/medical_box,CC0-1.0,Ulan Cabanilla,700,256x256,a6e5d0374b6d89357f712372d6e058a78cfb069e8d4a210acc05ae3738afd784,f66c6f2c7616a37e370f1ea8ebcc8fb42c3d813e6356a8cb1701e33f0d7059d4,Docs/staged/2d_signs/medicine_cabinet_atlas_patch.png,fe8835ad137bed976aec325c2245f8a1a7b2863527c07072d327ef79b0e77b1c,"NEON-57F wave6h: HEAD mesh kept, RGBA A=0 enamel gamma 2.2 calibrated (lin_mean 0.499->0.349, <1%=0.00%)"
notice_board,polyhaven,hanging_picture_frame_02,https://polyhaven.com/a/hanging_picture_frame_02,CC0-1.0,James Ray Cock,700,256x256,70e18416b658cf26a92dbc778e2945401cd7360642bfad74b8d8d68ee966cf39,7f8a1413e8cd9b42130b55dfb0f86566d47ea83104357274fad2d5eb648ce630,Docs/staged/2d_signs/notice_board_atlas_patch.png,350febbddbeb5474baeca506fd870ca1262ad90b88df4ce4773abc03d8aa39e1,"NEON-57F wave6h: HEAD mesh kept, RGBA A=0 gamma 2.2 floor >=32 (<1%=0.00%)"
pill_pack,repo-blender+nano_banana,pill_pack_etaperazin_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,2144,256x256,3eae01a4f7fe6912366dbd1f2185ab516d0a0dfd9e4359494b8d0cea4ac88d4c,a791f913e9eb40017e53d51ad7eb2c029dd484cd31f514a466baced99c9be7a5,,,"NEON-57F wave6h: Soviet foil blister + 10 pole-fanned ivory scored tablets, Cycles AO 32, RGBA A=0, gamma 2.2"
stone_idol,repo-blender+nano_banana,stone_idol_basalt_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,880,256x256,b33831fbe88f072fdc4a28d2db16fffcf306a7be4441ebcf0c9b404c24455f96,61145d18a82b511bebcdd1fb2d1b5bc0534b10faae805bbc2b53a440c07c1bf2,,,"NEON-57F wave6h: solid carved basalt ritual totem + altar + rune stele + horned crest, Cycles AO 32, RGBA A=0, gamma 2.2"
```

## 5. Верификация и список файлов зоны 6H

- Загрузчик движка `tools/gen_mesh_pack.py::prop_model()`: `12/12 PASS` (точный `tris`, `0` сокетов `1:1` с `HEAD`, `dSz <= 0.0008 мм`, `dCen = 0.0000 мм`).
- `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_CORE_BOUNDARY_AUTHOR=marko1olo -P tools/check_core_lock.cmake` -> `GIGA_CORE_LOCK=PASS`.
- Изменённые файлы зоны 6H для `git commit --only` (`22` файла):
  - `assets/models/props/blood_blob.glb`, `assets/models/props/blood_blob_atlas.png`
  - `assets/models/props/brass_knuckles.glb`, `assets/models/props/brass_knuckles_atlas.png`
  - `assets/models/props/device_box.glb`, `assets/models/props/device_box_atlas.png`
  - `assets/models/props/electrical_shield_atlas.png`
  - `assets/models/props/filing_cabinet.glb`, `assets/models/props/filing_cabinet_atlas.png`
  - `assets/models/props/flood_lamp.glb`, `assets/models/props/flood_lamp_atlas.png`
  - `assets/models/props/foam_grenade_6p10.glb`, `assets/models/props/foam_grenade_6p10_atlas.png`
  - `assets/models/props/grenade.glb`, `assets/models/props/grenade_atlas.png`
  - `assets/models/props/medicine_cabinet_atlas.png`
  - `assets/models/props/notice_board_atlas.png`
  - `assets/models/props/pill_pack.glb`, `assets/models/props/pill_pack_atlas.png`
  - `assets/models/props/stone_idol.glb`, `assets/models/props/stone_idol_atlas.png`
  - `Docs/design_audits/NEON57F_PROPS_BLENDER_OVERHAUL.md`
