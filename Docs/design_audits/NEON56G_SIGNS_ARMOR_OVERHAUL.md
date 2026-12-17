# Переработка табличек, панели лифта, брони и тележки (Волна 6I)

## 1. Дефектовка исходных файлов на диске

Перед правкой все десять текущих `.glb` и `_atlas.png` отрендерены в Blender 5.2 Cycles с двух ракурсов (фронт и три четверти) в единый контакт-лист и проверены слепым критиком. Исходный результат составил `0/10 PASS`:

- Все шесть табличек (`sign_biohazard`, `sign_boiler_steam`, `sign_high_voltage`, `sign_infirmary_quarantine`, `sign_lift_shaft`, `sign_metro_shelter`) делили один плоский картонный щит на `424` треугольника без штампованной отбортовки и без 3D-крепежа. На `sign_biohazard` вместо убойного цеха висел плакат гражданской обороны с искажённым шрифтом, а на `sign_metro_shelter` верхняя половина жестянки пустовала без эмблемы метро.
- `lift_panel` состоял из голой серой коробки с четырьмя розовыми дисками и пустым прямоугольником без шрифтов, индикатора этажа и фурнитуры.
- `armor_vest` был собран из угловатых прямоугольных кирпичей с плоской заливкой без строчки и ремней.
- `armor_cultist` выглядел как 12-гранный перевёрнутый серый конус с тором и прямоугольником спереди.
- `hand_truck` был склеен из примитивных квадратных реек без косынок на лопате и с грубыми колёсами.

## 2. Что переработано и как доведено до 10/10 PASS

1. **Шесть советских эмалированных табличек (`1060` треугольников каждая):** вместо плоской доски построена двусторонняя штампованная сталь с выпуклым вальцованным бортом, ступенчатым кантом, задними крепёжными шинами, восемью 3D-болтами с шестигранной головкой и шайбами (на лицевой и обратной стороне). `sign_biohazard` («УБОЙНЫЙ ЦЕХ / ОПАСНО! БИОЗАРАЖЕНИЕ / ТОЛЬКО В СИЗ / ВХОД СТРОГО ЗАПРЕЩЁН»), `sign_boiler_steam` («КОТЕЛЬНАЯ / ПАР ВЫСОКОГО ДАВЛЕНИЯ» с манометром) и `sign_metro_shelter` («СТАНЦИЯ МЕТРО / УКРЫТИЕ • ГЕРМОШЛЮЗ» с красной буквой «М») перерисованы с безопасными внутренними отступами, а на всех шести табличках добавлены подтёки ржавчины из-под угловых болтов и запечён Cycles AO.
2. **`lift_panel` (`1444` треугольника):** утопленный корпус из тёмной молотковой стали, матовая алюминиевая лицевая пластина с шапкой «ЛИФТ», светящийся янтарный дисплей «ЭТАЖ 04» в бакелитовой оправе, шесть пронумерованных кнопок этажей (`1–6`), красная «СТОП» и жёлтая «ВЫЗОВ» с подписями над кнопками, 3D-тумблер с защитной скобой, свинцовая пломба на проволоке, четыре угловых винта и нижний шильдик «ОСТОРОЖНО!». После проверки критика убрано перекрытие тумблером и пломбой надписей, а на экране исправлена разметка лицевого квада.
3. **`armor_vest` (`2108` треугольников):** анатомический советский бронежилет 6Б3 с простёганным оливковым сукном (`Poly Haven hessian_230` и `rough_linen`), изогнутыми плечевыми лямками, броневоротником, боковыми стяжками с латунными пряжками, четырьмя формованными подсумками под магазины с клапанами и кнопками, верхними карманами и паховым фартуком.
4. **`armor_cultist` (`2672` треугольника):** пересобран с нуля в тяжёлую плиссированную рясу с рваным подолом, открытым полым капюшоном-башлыком (без сплошного «обода»), коваными ржавыми наплечниками с бронзовыми заклёпками, двухсекционной стальной кирасой, плоским красным тканным поясом со складчатым передником и объёмными бронзовыми реликвиями (знак Шва, цепи на груди и подвесные капсулы).
5. **`hand_truck` (`1550` треугольников):** импортирована легальная CC0 1.0 модель Poly Haven `hand_truck` (гнутая трубчатая рама, косынки лопаты, ступицы и резиновые колёса), децимирована до `1550` треугольников с сохранением развёртки и выровнена по исходной ориентации и габаритам `HEAD` с точностью `0.001 мм`.

Итоговый двухракурсный контакт-лист (фронт и три четверти):
`C:\Users\Admin\.gemini\antigravity\brain\cd203de3-8278-488e-875e-e05895d4a5d0\scratch\neon56g_6i_contact_sheet.png`

Слепой критик `flash` подтвердил 10/10 PASS по всем десяти пропам (после шести целевых правок: `sign_biohazard`, `sign_boiler_steam`, `sign_metro_shelter`, `armor_cultist` и `lift_panel`).

## 3. Сводка ДО -> ПОСЛЕ и верификация контрактов

Проверка проведена реальным вызовом `tools/gen_mesh_pack.py::prop_model()` и `prop_to_unit()` против `git HEAD`, `PIL.Image.getextrema()`, проверкой `prop.frag` `gamma 2.2` (`0.0%` провалов `<0.3%` линейного света и `0.0%` клиппинга) и `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_WRITER=marko1olo -P tools/check_core_lock.cmake` (`GIGA_CORE_LOCK=PASS`).

| Модель | Треугольники ДО -> ПОСЛЕ | Размер GLB, байты | `dCen` / `dSize` против `HEAD` | Сокеты | Атлас `256x256` RGBA (`A=0`, mean RGB) | Критик (`flash`) |
|---|---:|---:|---:|---|---:|---|
| `sign_biohazard` | 424 -> 1060 | 30 332 -> 51 852 | 0.000 / 0.000 мм | 0 -> 0 | `A=0`, 107.8 | PASS |
| `sign_boiler_steam` | 424 -> 1060 | 30 340 -> 51 984 | 0.000 / 0.000 мм | 0 -> 0 | `A=0`, 93.7 | PASS |
| `sign_high_voltage` | 424 -> 1060 | 30 340 -> 51 856 | 0.000 / 0.000 мм | 0 -> 0 | `A=0`, 85.1 | PASS |
| `sign_infirmary_quarantine` | 424 -> 1060 | 30 364 -> 51 936 | 0.000 / 0.000 мм | 0 -> 0 | `A=0`, 106.6 | PASS |
| `sign_lift_shaft` | 424 -> 1060 | 30 336 -> 52 044 | 0.000 / 0.000 мм | 0 -> 0 | `A=0`, 71.8 | PASS |
| `sign_metro_shelter` | 424 -> 1060 | 30 344 -> 52 116 | 0.000 / 0.000 мм | 0 -> 0 | `A=0`, 90.6 | PASS |
| `lift_panel` | 612 -> 1444 | 39 624 -> 68 448 | 0.000 / 0.000 мм | 0 -> 0 | `A=0`, 81.1 | PASS |
| `armor_vest` | 528 -> 2108 | 38 084 -> 100 020 | 0.000 / 0.079 мм | 0 -> 0 | `A=0`, 63.3 | PASS |
| `armor_cultist` | 750 -> 2672 | 75 708 -> 111 660 | 0.000 / 0.068 мм | 0 -> 0 | `A=0`, 45.8 | PASS |
| `hand_truck` | 584 -> 1550 | 30 820 -> 96 376 | 0.000 / 0.001 мм | 0 -> 0 | `A=0`, 79.9 | PASS |

## 4. Готовые строки для переноса в `assets/models/props/PROVENANCE.csv`

```csv
armor_cultist,repo-blender+polyhaven,ryasa_kultista_shva_v2,https://polyhaven.com/a/hessian_230,CC0-1.0+Project-Original,"GigaHrush2 (Blender 5.2) + Poly Haven CC0 PBR (hessian_230, rusty_metal_03, rough_linen, metal_plate_02)",2672,256x256,1e4f52c1c651e0401d62cd1e6d3413bebe2a6aa112c4cb016b2e62be4460a646,39e19d5c95e4edc613545388bd7a95303ecc763d7f8051f4f4b7aa2e05ca6a81,,,"Wave 6I (NEON-56G): open hood, forged pauldrons, bronze relics, Cycles AO, A=0"
armor_vest,repo-blender+polyhaven,armor_vest_6b3_soviet_v2,https://polyhaven.com/a/hessian_230,CC0-1.0+Project-Original,"GigaHrush2 (Blender 5.2) + Poly Haven CC0 PBR (hessian_230, rough_linen, metal_plate_02)",2108,256x256,77891da434a4130cb6510bbbb29a35cd41babd262b90038dc55160d34251fee7,38a1fa77039b4692ca26beeb3d5bb415ca7b64580c7ebcabc96a09bb0dba4bbb,,,"Wave 6I (NEON-56G): anatomical 6B3 carrier, 4 pouches, collar, Cycles AO, A=0"
hand_truck,polyhaven,hand_truck,https://polyhaven.com/a/hand_truck,CC0-1.0,Poly Haven CC0 (hand_truck 1k),1550,256x256,edd8b6f482ab1b86a448fbd2768c0c5599f480b56946850d45a073a578a4f18f,004600cd73bd39ae113b84e436b452098b192106033866db3ff362d2e6b5ba97,polyhaven/hand_truck/hand_truck_1k.gltf,303029ba829f,"Wave 6I (NEON-56G): CC0 hand_truck decimate 1550 tris, exact HEAD fit (0.001mm), Cycles AO, A=0"
lift_panel,repo-blender+polyhaven,lift_order_panel_soviet_v2,https://polyhaven.com/a/metal_plate_02,CC0-1.0+Project-Original,"GigaHrush2 (Blender 5.2) + Poly Haven CC0 PBR (metal_plate_02)",1444,256x256,bdd42bdbbc6455841ae427f4ca83421f9a5483a5d30c6e0505f46be13e5bc840,ecd13ff11f7d17fd17165fe10d35d978cfa5762f87870c65abbf1497925444cd,,,"Wave 6I (NEON-56G): recessed panel, amber ETAZH 04, 1..6 + STOP/CALL, toggle, lead seal, Cycles AO"
sign_biohazard,polyhaven+gost,sign_biohazard_uboiny_cekh_v2,https://polyhaven.com/a/rusty_metal_03,CC0-1.0+Project-Original,"GigaHrush2 (Blender 5.2) + Poly Haven CC0 PBR (rusty_metal_03, metal_plate_02)",1060,256x256,1d56f5d1838b19521877dab1550eacdde094de53db7e60a5f79541ba4446c594,7d2ddca81886eddb7757ee997c400129b4876fd18a21a7ec1eb69b6a9b1fa4f2,,,"Wave 6I (NEON-56G): stamped rolled rim + 8 3D hex bolts, GOST UBOINY CEKH, Cycles AO"
sign_boiler_steam,polyhaven+gost,sign_boiler_steam_gost_v2,https://polyhaven.com/a/rusty_metal_03,CC0-1.0+Project-Original,"GigaHrush2 (Blender 5.2) + Poly Haven CC0 PBR (rusty_metal_03, metal_plate_02)",1060,256x256,c800cd4833eb9c0254f5930012ca19423c36dff3300c73188571ceb07da86c21,705b821ff978a35b73119a6cd1c1c9a4893221019c3f50b43d2e46ed3f658fd7,,,"Wave 6I (NEON-56G): stamped rolled rim + 8 3D hex bolts, GOST KOTELNAYA PAR, Cycles AO"
sign_high_voltage,polyhaven+gost,sign_high_voltage_6000v_v2,https://polyhaven.com/a/rusty_metal_03,CC0-1.0+Project-Original,"GigaHrush2 (Blender 5.2) + Nano Banana + Poly Haven CC0 PBR",1060,256x256,f91509eb92f91e7644871ed38120d5a910275f60156a3314c93985af7381de89,ce547acbe9411c71f1573e87f7f4a2094efc73b056a1368582a7ec61aba0a957,,,"Wave 6I (NEON-56G): stamped rolled rim + 8 3D hex bolts, GOST 6000V, Cycles AO"
sign_infirmary_quarantine,polyhaven+gost,sign_infirmary_quarantine_v2,https://polyhaven.com/a/rusty_metal_03,CC0-1.0+Project-Original,"GigaHrush2 (Blender 5.2) + Nano Banana + Poly Haven CC0 PBR",1060,256x256,39f92ce5286f0b4d497abdc1be446a4c293275b661c4c426a9be3c932c342525,6b1e7f23408f9e96f0a635a3617e2ab409b826855daaaff11bb3ef4e34432984,,,"Wave 6I (NEON-56G): stamped rolled rim + 8 3D hex bolts, GOST KARANTIN SANCHAST, Cycles AO"
sign_lift_shaft,polyhaven+gost,sign_lift_shaft_gost_v2,https://polyhaven.com/a/rusty_metal_03,CC0-1.0+Project-Original,"GigaHrush2 (Blender 5.2) + Poly Haven CC0 PBR",1060,256x256,04eee4d0f6e059bf641109f9125ff91fa7684aa25df7492ab3b2ba254ecb93b5,98cc1e170b9abc5e81a86fb21df93341b54c06f4be14fc71fb9195baaf21f3f1,,,"Wave 6I (NEON-56G): stamped rolled rim + 8 3D hex bolts, GOST GERMOSHLYUZ LIFT, Cycles AO"
sign_metro_shelter,polyhaven+gost,sign_metro_shelter_gost_v2,https://polyhaven.com/a/rusty_metal_03,CC0-1.0+Project-Original,"GigaHrush2 (Blender 5.2) + Poly Haven CC0 PBR (blue_metal_plate, rusty_metal_03)",1060,256x256,885f6dd47ba03a139b9c8b45e6415efaef66c26547deca83ef2d88d43b5ec29e,75fd0cb3b01314a39f514d3df4574e7f181ec3c3df32660e991cd31c64b3eb8d,,,"Wave 6I (NEON-56G): stamped rolled rim + 8 3D hex bolts, GOST METRO SHELTER, Cycles AO"
```

## 5. Список файлов для хирургического `git commit --only`

- `assets/models/props/sign_biohazard.glb`, `assets/models/props/sign_biohazard_atlas.png`
- `assets/models/props/sign_boiler_steam.glb`, `assets/models/props/sign_boiler_steam_atlas.png`
- `assets/models/props/sign_high_voltage.glb`, `assets/models/props/sign_high_voltage_atlas.png`
- `assets/models/props/sign_infirmary_quarantine.glb`, `assets/models/props/sign_infirmary_quarantine_atlas.png`
- `assets/models/props/sign_lift_shaft.glb`, `assets/models/props/sign_lift_shaft_atlas.png`
- `assets/models/props/sign_metro_shelter.glb`, `assets/models/props/sign_metro_shelter_atlas.png`
- `assets/models/props/lift_panel.glb`, `assets/models/props/lift_panel_atlas.png`
- `assets/models/props/armor_vest.glb`, `assets/models/props/armor_vest_atlas.png`
- `assets/models/props/armor_cultist.glb`, `assets/models/props/armor_cultist_atlas.png`
- `assets/models/props/hand_truck.glb`, `assets/models/props/hand_truck_atlas.png`
- `Docs/design_audits/NEON56G_SIGNS_ARMOR_OVERHAUL.md`
