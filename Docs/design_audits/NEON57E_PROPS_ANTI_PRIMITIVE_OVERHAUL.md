# NEON-57E: Замена 7 примитивных 3D-пропов в `assets/models/props/` (Волна 6A)

## 1. Итог и границы

Пересобраны с нуля 7 низкополигональных болванок (`12–148 tris`) в `Blender 5.2` с многосоставной геометрией, фасками, `EdgeSplit 38°`, запеканием `Cycles DIFFUSE + Cycles AO (32 spp)` и советскими текстурами 1980-х от `Nano Banana`.

- Суммарная геометрия 7 пропов выросла с `544` до `9160` треугольников (`×16.8`).
- Габарит, центр и ориентация каждого `.glb` сверены с `HEAD`: расхождение `dSize <= 0.0006 мм`, `dCen = 0.0000 мм`, `1` узел `<id>` без смещения, поворота и масштаба, `0` сокетов (`1:1` с `HEAD`).
- Каждый `<id>_atlas.png` сохранён в `256×256 RGBA` с альфой `A = 0` (`slot 0`), откалиброван под `prop.frag` (`pow(rgb, 2.2)`): `0.00%` провалов в чёрный (`lin < 0.01`) и `0.00%` пересвета (`sRGB > 0.96`) на всех 7 пропах.
- Общий `assets/models/props/PROVENANCE.csv` и выход `tools/gen_mesh_pack.py` не трогались по команде L1 (строки `PROVENANCE.csv` приложены ниже в §4).

## 2. Таблица ДО → ПОСЛЕ

| Проп | `tris` ДО → ПОСЛЕ | Размер `.glb` (Б) | `dSize` / `dCen` vs `HEAD` | Атлас `256×256` (`gamma 2.2`) | Что собрано в `Blender 5.2` + `Nano Banana` |
|---|---|---|---|---|---|
| `medkit_box` | `44 → 948` | `2 556 → 47 044` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.218`, `p05=0.116`, `p95=0.267`, `<1%=0%`, `clip=0%` | Оранжевый футляр АИ-2: две створки с фасками и стыком, 8 боковых рёбер захвата, передняя защёлка, две петли сзади, 4 ножки, рельеф `АПТЕЧКА АИ-2` и красный крест сверху. |
| `ration_pack` | `44 → 848` | `2 556 → 44 268` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.174`, `p05=0.102`, `p95=0.219`, `<1%=0%`, `clip=0%` | Вощёный крафт-брикет ИРП с мягкой припухлостью стенок, верхним сложенным гребнем, боковыми клапанами, двумя горизонтальными стяжками, боковой петлёй бечёвки, пломбой и трафаретом `СУХОЙ ПАЁК · ИРП · ГО`. |
| `armor_heavy` | `148 → 1852` | `15 464 → 79 828` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.126`, `p05=0.052`, `p95=0.228`, `<1%=0%`, `clip=0%` | Штурмовой бронежилет ОВБ: профилированный чехол, шестигранная передняя и задняя титановые плиты с заклёпками, высокий воротник, двуслойные наплечники, ремни с пряжками, подсумки, паховый щиток и объёмная нашивка ОВБ. |
| `cash_register` | `92 → 2144` | `7 592 → 117 328` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.159`, `p05=0.011`, `p95=0.398`, `<1%=0%`, `clip=0%` | Советская механическая касса `ОКА`: выдвижной денежный ящик с латунной ручкой и замком, наклонный эмалированный корпус, блок объёмных клавиш с наклоном 32°, верхний кожух с табло `04 РУБ 20 КОП`, чековая щель и правая рукоятка. |
| `military_locker_prop` | `132 → 1412` | `10 412 → 81 716` | `0.0005` / `0.0000 мм` | `RGBA A=0`, `mean=0.156`, `p05=0.071`, `p95=0.217`, `<1%=0%`, `clip=0%` | Стальной шкаф `ШК-04 · ОВБ`: цоколь, верхний карниз, утопленная рама дверцы, 10 объёмных жалюзи вентиляции строго ниже трафарета, 3 петли слева, скоба ручки с навесным замком и боковые рёбра жёсткости. |
| `paper_doc` | `12 → 612` | `1 968 → 29 304` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.343`, `p05=0.193`, `p95=0.422`, `<1%=0%`, `clip=0%` | Картонная подложка с ярлыком, стопка из 5 сдвинутых веером листов, верхний лист с лёгким загибом угла, объёмная стальная скрепка и бланк `АКТ ПРИЁМКИ № 14` с красным оттиском ОТК. |
| `tin_can` | `72 → 1344` | `5 088 → 41 092` | `0.0006` / `0.0000 мм` | `RGBA A=0`, `mean=0.234`, `p05=0.113`, `p95=0.611`, `<1%=0%`, `clip=0%` | Гладкий цилиндр на 24 грани с двойной закаткой верхнего и нижнего шва, 4 рёбрами жёсткости, штампованными кольцами на крышках и круговой этикеткой `ТУШЁНКА · ГОСТ 5284`. |

## 3. Визуальный контроль (слепой `flash`-критик) и правки

Рендер contact-sheet в `Blender 5.2 Cycles` прошёл два прохода с независимым `flash`-критиком:

1. **Проход 1 (`wave6a_preview_v2.png`):** вердикт `7/7 PASS`, но критик нашёл три мелких просадки:
   - `armor_heavy`: тёмная грудная плита и тени под наплечниками (`lin_mean=0.087`) близки к провалу в чёрный при слабом освещении коридоров.
   - `ration_pack`: правый край надписи `ГО` прижат к сгибу сильнее левого поля у `СУХОЙ`.
   - `paper_doc`: скрепка в верхнем углу слишком тонкая и светлая.
2. **Правки и проход 2 (`wave6a_preview_v3.png`):**
   - Поднят порог `AO` и линейная яркость `armor_heavy` (`lin_mean 0.087 → 0.126`, `p05 0.035 → 0.052`).
   - Отцентрован трафарет `ration_pack` с равными боковыми полями.
   - Утолщена (`0.0018 м`) и затемнена 3D-скрепка `paper_doc`.
   - Для всех 7 атласов выставлен мягкий графитовый пол `sRGB >= 32` (`lin >= 0.0105`), что убрало `7.39%` чёрных пикселей клавиш на `cash_register` до `0.00%` по всей семёрке.
   - Повторный вердикт критика по `wave6a_preview_v3.png`: **`7/7 PASS`**.

## 4. Строки для слияния в `assets/models/props/PROVENANCE.csv`

```csv
armor_heavy,repo-blender+nano_banana,armor_heavy_ovb_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,1852,256x256,4477b2038ac76f687dc00fbda97fce966789c9ec522a10d17accb6e1e30ff1e7,5cd72a4a1748fa50ca0b651b00f3ff742b613fb194539ed553afecf58ef8e229,,,"NEON-57E wave6a: OVB cuirass + pauldrons + gorget + badge, Cycles AO 32, RGBA A=0, gamma 2.2"
cash_register,repo-blender+nano_banana,cash_register_oka_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,2144,256x256,b442248fe06b90a42b7275310315a5efd638240f6c6fdfb917528c2c0582acf9,854d48f39dd4ada3f2096e86be0f8b27a5c2eacdd003ad1d8435a4bb8bdc62c8,,,"NEON-57E wave6a: Soviet OKA cash register + 3D keypad + drawer + crank, Cycles AO 32, RGBA A=0, gamma 2.2"
medkit_box,repo-blender+nano_banana,medkit_box_ai2_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,948,256x256,a2af7a90369a0eb8e8c72cc111e5b32f0cea2fb0045912000b9151833c0bce31,3e5ac774c992a43d11db8ff6060f4bf8a43e0dd9ea1fa32ad587eb106cc2dd4b,,,"NEON-57E wave6a: Soviet AI-2 orange ribbed clamshell + clasp + hinges, Cycles AO 32, RGBA A=0, gamma 2.2"
military_locker_prop,repo-blender+nano_banana,military_locker_shk04_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,1412,256x256,5644a52ab77f02193ea68743d1769503bfff0ac794156288d754e1b0bdf6ac36,9f154474ee1fe14976ca484bb694e0aa874cbf3b53eff6b5478fcb48ba107464,,,"NEON-57E wave6a: Soviet SHK-04 OVB steel locker + 3D louvers + padlock, Cycles AO 32, RGBA A=0, gamma 2.2"
paper_doc,repo-blender+nano_banana,paper_doc_akt14_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,612,256x256,3a059635fe7aa2a9f91347c90d15f49d5d77f6e3d66a406726377d649ec70b43,8080f62bf363030451885f9f66eceb498775d470848019fc10d8343da1076c1f,,,"NEON-57E wave6a: 5 fanned GOST sheets + folder + 3D paperclip, Cycles AO 32, RGBA A=0, gamma 2.2"
ration_pack,repo-blender+nano_banana,ration_pack_irp_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,848,256x256,494eda4b0910d0e94c8aa70c5e5e37960c55a8ac6758a75241c86aaf7953dc65,6365dfdc3b28c71f7b20cbc8c35f5c88ea34b7bd7e9c1d6ebb2ea9285d76df27,,,"NEON-57E wave6a: Soviet IRP waxed kraft brick + twine bands + seal, Cycles AO 32, RGBA A=0, gamma 2.2"
tin_can,repo-blender+nano_banana,tin_can_gost5284_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,1344,256x256,a6047976828a6510d50f536654b9849d3fa99f26a5a05f26dcd0d4a47dc0ced7,a360ece8b4fee10e3ef2823bd96efe54779987d87347bf2b0dff16ceff155bf7,,,"NEON-57E wave6a: Soviet ribbed stew tin + double seams + stamped lids, Cycles AO 32, RGBA A=0, gamma 2.2"
```

## 5. Верификация и список файлов зоны 6A

- Программный загрузчик движка `tools/gen_mesh_pack.py::prop_model()` прочитал все 7 `.glb` без ошибок и подтвердил точное совпадение числа треугольников и сокетов.
- `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_CORE_BOUNDARY_AUTHOR=marko1olo -P tools/check_core_lock.cmake` -> `GIGA_CORE_LOCK=PASS`.
- Файлы зоны 6A для `git commit --only` (`15` файлов):
  - `assets/models/props/armor_heavy.glb`, `assets/models/props/armor_heavy_atlas.png`
  - `assets/models/props/cash_register.glb`, `assets/models/props/cash_register_atlas.png`
  - `assets/models/props/medkit_box.glb`, `assets/models/props/medkit_box_atlas.png`
  - `assets/models/props/military_locker_prop.glb`, `assets/models/props/military_locker_prop_atlas.png`
  - `assets/models/props/paper_doc.glb`, `assets/models/props/paper_doc_atlas.png`
  - `assets/models/props/ration_pack.glb`, `assets/models/props/ration_pack_atlas.png`
  - `assets/models/props/tin_can.glb`, `assets/models/props/tin_can_atlas.png`
  - `Docs/design_audits/NEON57E_PROPS_ANTI_PRIMITIVE_OVERHAUL.md`
