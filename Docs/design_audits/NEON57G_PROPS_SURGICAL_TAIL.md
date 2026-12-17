# NEON-57G: Дефектовка и апгрейд 12 оставшихся пропов (Волна 6M)

## 1. Итог и границы

Проведена двухракурсная (`+X/-Y` и `-X/+Y`) дефектовка 12 пропов хвоста каталога из `HEAD` через `Blender 5.2 Cycles` и слепого `flash`-критика:

- **5 пропов пересобраны с нуля** в `Blender 5.2` (`Cycles DIFFUSE + Cycles AO 32 spp`, советские текстуры `Nano Banana` и ГОСТ-трафареты): `ammo_box`, `armor_vest_6b2`, `napalm_canister`, `thermos`, `toxic_canister`.
- **2 пропа починены по геометрии нормалей** (`EdgeSplit 35°` на верхних плоских крышках без потери `tris`) и очищены в текстурах: `boiler_control_cabinet`, `water_barrel` (убрана битая нижняя зона крышки в атласе и сломанные сглаженные нормали крышки).
- **3 CC0-пропа сохранили исходный меш `HEAD`** и прошли чистку иностранщины и перекалибровку атласа: `fuel_canister` (`0.071 → 0.134` + `БЕНЗИН`), `gas_cylinder` (удалён сине-зелёный логотип `"S"`, нанесён трафарет `ПРОПАН`), `radiator` (`<1%` снижен с `38.75%` до `0.00%`).
- **2 `KEEP` пропа сохранили исходный меш `HEAD`** с мягким полом теней (`sRGB >= 32`): `concrete_breaker_grenade`, `diesel_generator`.
- Суммарная геометрия 12 пропов: `11 042 → 14 880` треугольников. Все 12 `.glb` сохранили габарит (`dSz <= 0.0009 мм`), центр (`dCen = 0.0000 мм`), `1` узел `<id>` без смещения, поворота и масштаба, и сокеты (`[]`) 1:1 с `HEAD`.
- Все 12 атласов приведены к `256×256 RGBA` с альфой `A = 0` (`slot 0`), `0.00%` провалов в чёрный (`lin < 0.01`) и `0.00%` пересвета (`sRGB > 0.96`) под `prop.frag` (`pow(rgb, 2.2)`).
- `assets/models/props/PROVENANCE.csv`, `tools/gen_mesh_pack.py`, `medkit.*` и чужие зоны не трогались.

## 2. Таблица ДО → ПОСЛЕ (все 12 пропов)

| Проп | Статус | `tris` ДО → ПОСЛЕ | `dSz` / `dCen` vs `HEAD` | Атлас `256×256` (`prop.frag` `gamma 2.2`) | Что изменено |
|---|---|---|---|---|---|
| `ammo_box` | `REBUILD` | `549 → 640` | `0.0008` / `0.0000 мм` | `RGBA A=0`, `mean=0.121`, `p05=0.054`, `<1%=0%`, `clip=0%` | Убрана натовская латиница и рваная щель крышки; собран цельный цинк с плотной крышкой, ручкой, защёлкой и чётким трафаретом `7,62 ПС / 440 ШТ · 84` с двух сторон. |
| `armor_vest_6b2` | `REBUILD` | `612 → 1960` | `0.0006` / `0.0000 мм` | `RGBA A=0`, `mean=0.119`, `p05=0.055`, `<1%=0%`, `clip=0%` | Убран «бочонок с кирпичами ДЗ» и `26.38%` чёрного провала; собран советский 6Б2 с плоскими горизонтальными простёганными пакетами, плечевыми лямками и боковыми стропами. |
| `napalm_canister` | `REBUILD` | `649 → 824` | `0.0009` / `0.0000 мм` | `RGBA A=0`, `mean=0.128`, `p05=0.051`, `<1%=0%`, `clip=0%` | Убран клон меша `fuel_canister`, латиница `"20 L"` и темнота `0.030`; собран ребристый химбидон с трубчатой рамой, Т-крышкой и лентой `НАПАЛМ • ОГНЕОПАСНО`. |
| `thermos` | `REBUILD` | `550 → 1228` | `0.0007` / `0.0000 мм` | `RGBA A=0`, `mean=0.141`, `p05=0.067`, `<1%=0%`, `clip=0%` | Убрана покорёженная фляга и пересвет `0.316`; собран советский бирюзовый термос с орнаментом `ГОСТ 86`, кружкой-крышкой и скобой-ручкой. |
| `toxic_canister` | `REBUILD` | `750 → 2364` | `0.0007` / `0.0000 мм` | `RGBA A=0`, `mean=0.122`, `p05=0.053`, `<1%=0%`, `clip=0%` | Убран кривой воротник и темнота `0.047`; собран защитно-зелёный баллон с двумя резиновыми кольцами, вентилем с маховиком, жёлтой полосой и знаком `ХЛОР • ЯД`. |
| `boiler_control_cabinet` | `NORM+FLR` | `2440 → 2440` | `0.0007` / `0.0000 мм` | `RGBA A=0`, `mean=0.125`, `p05=0.021`, `<1%=0%`, `clip=0%` | Починены сломанные нормали наклонной крыши (`EdgeSplit 35°`), убран остаток `<1%=0.84% → 0.00%`. |
| `water_barrel` | `NORM+CLN` | `798 → 798` | `0.0002` / `0.0000 мм` | `RGBA A=0`, `mean=0.096`, `p05=0.065`, `<1%=0%`, `clip=0%` | Починены сглаженные нормали верхней крышки (`EdgeSplit 35°`), заменён битый радиальный участок атласа крышки чистой синей сталью. |
| `fuel_canister` | `RECALIB` | `649 → 649` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.134`, `p05=0.075`, `<1%=0%`, `clip=0%` | Поднята яркость `0.071 → 0.134` в читаемый красный тон, нанесён вертикальный трафарет `БЕНЗИН`. |
| `gas_cylinder` | `RECALIB` | `899 → 899` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.123`, `p05=0.060`, `<1%=0%`, `clip=0%` | Затёрт чужеродный логотип `"S"`, нанесён белый ГОСТ-трафарет `ПРОПАН`, убран клиппинг `0.03% → 0.00%`. |
| `radiator` | `RECALIB` | `900 → 900` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.188`, `p05=0.043`, `<1%=0%`, `clip=0%` | Меш МС-140 сохранён, вытянуты межрёберные чёрные провалы `<1%=38.75% → 0.00%` в чистую эмаль. |
| `concrete_breaker_grenade` | `KEEP+FLR` | `550 → 550` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.099`, `p05=0.030`, `<1%=0%`, `clip=0%` | Геометрия `HEAD` сохранена, поднят пол теней `<1%=0.11% → 0.00%`. |
| `diesel_generator` | `KEEP+FLR` | `1656 → 1656` | `0.0000` / `0.0000 мм` | `RGBA A=0`, `mean=0.116`, `p05=0.024`, `<1%=0%`, `clip=0%` | Геометрия `HEAD` сохранена, поднят пол теней в нишах `<1%=0.78% → 0.00%`. |

## 3. Цикл слепого `flash`-критика (дефектовка → v1 → v2 → v3)

1. **Дефектовка `HEAD` (`wave6m_before_A.png` + `wave6m_before_B.png`):** выявлены натовская латиница на `ammo_box`, логотип `"S"` на `gas_cylinder`, провалы `<1%` на `radiator` (`38.75%`) и `armor_vest_6b2` (`26.38%`), темнота `0.030` и клон меша на `napalm_canister`, кривой воротник на `toxic_canister` и покорёженная форма `thermos`.
2. **Ревью v1 (`wave6m_after_{A,B}_v1.png`):** `9/12 PASS`. Критик отбраковал `ammo_box` (нависающая крышка `HEAD` резала трафарет `7,62 ПС`), плюс рябь на крышках `water_barrel` и `boiler_control_cabinet`.
3. **Правка v2 + v3 (`wave6m_after_{A,B}_v3.png`):** `ammo_box` пересобран с нуля в `Blender 5.2` (цельная крышка и читаемый трафарет с двух сторон), на `water_barrel` и `boiler_control_cabinet` исправлены сглаженные нормали крышек (`EdgeSplit 35°`), контакт-листы отрендерены на `48 spp` с `OpenImageDenoise`.
4. **Финальный вердикт слепого `flash`-критика по `wave6m_after_A_v3.png` и `wave6m_after_B_v3.png`:** **`12/12 PASS`**.

## 4. Строки для слияния в `assets/models/props/PROVENANCE.csv`

```csv
ammo_box,repo-blender+nano_banana,ammo_box_762ps_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,640,256x256,d811af43f0b63d2655968347737312d7128ca9fa5790ba68d40a1d34e3309937,087714a07f1afba20374f33832b17d67d89882293746e5f26fa6697c7e89e99d,,,"NEON-57G wave6m: Soviet steel 7.62 PS ammo box + lid + latch + handle, Cycles AO 32, RGBA A=0, gamma 2.2"
armor_vest_6b2,repo-blender+nano_banana,armor_vest_6b2_zh81_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,1960,256x256,8cb0427e97213e87809a68e3d3c045eebf85139885df9dc22da5aab73e1188a6,747d9bea1e74b65ce8bf7c60f7bd40f6452858b253ce9734d0e23d6ef30838c5,,,"NEON-57G wave6m: Soviet 6B2 quilted avizent vest + straps + buckles, Cycles AO 32, RGBA A=0, gamma 2.2"
boiler_control_cabinet,polyhaven+nano_banana+blender,power_box_01+ph_pbr+nb_soviet_panels,https://polyhaven.com/a/power_box_01,CC0-1.0+Project-Original,Poly Haven CC0; GigaHrush2 + Nano Banana,2440,256x256,52284f4e59c88cdb310cd12e6aa201604566aae0e47afdc3d40caecdedb0c0c8,31d4439036a21966bcf6cc890632357af49d49db42fca7bb8343adb9ef2c875a,raw_cc0/nb_soviet_industrial_panels_2x2.png,6d5b570debaa5855019697ce618b4bef308708b170d2e2a1d41b4a66c5828592,"NEON-57G wave6m: roof normals fixed (EdgeSplit 35), RGBA A=0 floor >=32 (<1%=0.00%)"
concrete_breaker_grenade,polyhaven,stick_grenade,https://polyhaven.com/a/stick_grenade,CC0-1.0,singaii,550,256x256,7aeb6cb11cb84329c9c69c8e6dfbe8b8f2295deb29c929e93869b9f543d00714,f6b3662578d16c1bf72c4e19629162c474816a46b75595b7ec3ce1aaf9815d73,,,"NEON-57G wave6m: HEAD mesh kept, RGBA A=0 floor >=32 (<1%=0.00%)"
diesel_generator,polyhaven+nano_banana+blender,portable_generator+ph_pbr+nb_soviet_panels,https://polyhaven.com/a/portable_generator,CC0-1.0+Project-Original,Poly Haven CC0; GigaHrush2 + Nano Banana,1656,256x256,aa4012592194d3c683d2273bf4efb10126d775796ead87fcb747d639dc350f5c,57d17a1b98b02ffe4fdef5d5a4a73a83c1857aac3270c2dfbaceebe90e36e571,raw_cc0/nb_soviet_industrial_panels_2x2.png,6d5b570debaa5855019697ce618b4bef308708b170d2e2a1d41b4a66c5828592,"NEON-57G wave6m: HEAD mesh kept, RGBA A=0 floor >=32 (<1%=0.00%)"
fuel_canister,polyhaven,metal_jerrycan,https://polyhaven.com/a/metal_jerrycan,CC0-1.0,Sean Buckley,649,256x256,8b8a71eefd0d41c8913ff3ce0e6d0c228c239572a970e47c0de5a0353ad0bff5,65c9a64fde16ffc432ca549784d846b974ec68d4ac51be1b065943c874de2d63,,,"NEON-57G wave6m: HEAD mesh kept, brightened red + Soviet BENZIN stencil, RGBA A=0 gamma 2.2"
gas_cylinder,polyhaven,propane_tank,https://polyhaven.com/a/propane_tank,CC0-1.0,Slinc,899,256x256,773d069ec10a57a06eb4fbd15dde63b2d8cdc9cb015f1054363a319e9837a3ec,b34f26ea01678de2a8c1a9e3117340d8b5091b8f635de27e1a092a25cb9326d6,,,"NEON-57G wave6m: HEAD mesh kept, S-logo purged + GOST PROPAN stencil, RGBA A=0 gamma 2.2"
napalm_canister,repo-blender+nano_banana,napalm_bidon_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,824,256x256,6b92ab400d0b5497890cce5d90c44e3eec9950b14cacb957a8e9f1c9ec2d75ff,31d5c624d1b0a5d07bac82f69fa1234d4d799fe959099c26c8cb6328470b2c2d,,,"NEON-57G wave6m: ribbed Soviet chemical tank + roll-cage + wingnut cap + NAPALM band, Cycles AO 32, RGBA A=0"
radiator,repo-blender,radiator_ms140,https://polyhaven.com/a/painted_metal_shutter,CC0-1.0+Project-Original,"GigaHrush2 (Blender) + Poly Haven CC0 textures (painted_metal_shutter, rusty_metal_03)",900,256x256,c7c772c60953acf28283c6c634413ce4d7358821405ed0950d2b52e93899e64a,3c199937f1b88336b3dae98950a2906ef7d5c10e79a7665858aeb3e7da7e4392,assets/models/props/radiator.blend,7f066e1b5e567685bf6585a1339715365c53f240d9b0fce13396664131ae6e61,"NEON-57G wave6m: HEAD mesh kept, lifted 38.75% black crevices to 0.00%, RGBA A=0 gamma 2.2"
thermos,repo-blender+nano_banana,thermos_gost86_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,1228,256x256,8e41f13fc71fd16d3beff9f9f77cc187593e9f6294e64afa0cc01ccc9fddb4bf,4d74e9bfc78d154eabc25b3a998f2ec4b263293def53542a65a44ce3b8d6163c,,,"NEON-57G wave6m: Soviet teal enameled thermos + GOST 86 band + cup lid + D-handle, Cycles AO 32, RGBA A=0"
toxic_canister,repo-blender+nano_banana,toxic_chlorine_cylinder_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2) + Nano Banana,2364,256x256,fd6a6011100523fa459ea3e7bd998f7751ecd2dd4b7382cdd54aeacc59c23f45,5dea08a5f09f80999fda98273efc518f45a6608fedc6bc6e4ffbfe5037e76b62,,,"NEON-57G wave6m: Soviet chlorine cylinder + rubber bumpers + valve handwheel + CHLORINE skull band, Cycles AO 32, RGBA A=0"
water_barrel,polyhaven,barrel_03,https://polyhaven.com/a/barrel_03,CC0-1.0,Serhii Khromov,798,256x256,86f8ccba5d43b80dcaff0b35ea1c4a1cb6c68d6cda50ef4eae4fcd3a317e7907,2fae6d00eb82248b226050b44cb51e9f157ff23a61b10f0f245f45aa617f05fd,,,"NEON-57G wave6m: lid normals fixed (EdgeSplit 35) + lid atlas cleaned, RGBA A=0 gamma 2.2"
```

## 5. Верификация и список файлов зоны 6M

- Загрузчик движка `tools/gen_mesh_pack.py::prop_model()`: `12/12 PASS` (точные `tris`, `0` сокетов `1:1` с `HEAD`, `dSz <= 0.0009 мм`, `dCen = 0.0000 мм`).
- `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_CORE_BOUNDARY_AUTHOR=marko1olo -P tools/check_core_lock.cmake` -> `GIGA_CORE_LOCK=PASS`.
- Контакт-листы v3:
  - `C:\Users\Admin\.gemini\antigravity\brain\5a10408d-de5c-4256-88bb-70f56c788aea\scratch\wave6m_after_A_v3.png`
  - `C:\Users\Admin\.gemini\antigravity\brain\5a10408d-de5c-4256-88bb-70f56c788aea\scratch\wave6m_after_B_v3.png`
- Изменённые файлы зоны 6M для `git commit --only` (`20` файлов):
  - `assets/models/props/ammo_box.glb`, `assets/models/props/ammo_box_atlas.png`
  - `assets/models/props/armor_vest_6b2.glb`, `assets/models/props/armor_vest_6b2_atlas.png`
  - `assets/models/props/boiler_control_cabinet.glb`, `assets/models/props/boiler_control_cabinet_atlas.png`
  - `assets/models/props/concrete_breaker_grenade_atlas.png`
  - `assets/models/props/diesel_generator_atlas.png`
  - `assets/models/props/fuel_canister_atlas.png`
  - `assets/models/props/gas_cylinder_atlas.png`
  - `assets/models/props/napalm_canister.glb`, `assets/models/props/napalm_canister_atlas.png`
  - `assets/models/props/radiator_atlas.png`
  - `assets/models/props/thermos.glb`, `assets/models/props/thermos_atlas.png`
  - `assets/models/props/toxic_canister.glb`, `assets/models/props/toxic_canister_atlas.png`
  - `assets/models/props/water_barrel.glb`, `assets/models/props/water_barrel_atlas.png`
  - `Docs/design_audits/NEON57G_PROPS_SURGICAL_TAIL.md`
