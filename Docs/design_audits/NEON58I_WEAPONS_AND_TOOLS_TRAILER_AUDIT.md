# NEON-58I: Дефектовка и переработка 12 стволов, инструментов и снаряжения под крупный план трейлера

В волне `NEON-58I` проверены 12 крупных ассетов для рук персонажа и декабрьского трейлера Steam в `assets/models/props/`: `ak47`, `makarov`, `bolt_rifle`, `chainsaw`, `jackhammer`, `axe`, `crowbar`, `knife`, `hammer`, `wrench`, `gasmask`, `flashlight`. Перед правками все 12 моделей проверены через `tools/gen_mesh_pack.py::prop_model()` против `HEAD` (у всех 12 в `HEAD` сокеты пустые `{}`, сохранён 1:1 хват `(0,0,0)` и направление рабочего конца `-Y` Blender в `+Z` glTF) и отрендерены в Cycles с двух ракурсов (`scratch/wave6n_work/base_12_hero_grid.png`, `scratch/wave6n_work/base_12_alt_grid.png`).

Общий файл `assets/models/props/PROVENANCE.csv`, `data/props.csv`, `tools/gen_mesh_pack.py`, `medkit.*` и чужие зоны (`6A..6L`, `6M_PROPS`) не тронуты.

## Итоги дефектовки 12 пропов

- **Оставлен из `HEAD` без правок (`1 KEEP`):** `crowbar` (500 трис, кованая тёмная сталь с потёртостями, `0.0%` провалов и клиппинга).
- **Откалиброваны и перетекстурированы без правки `.glb` (`4 RETEXTURE_CALIB`):** `bolt_rifle` (снят провал теней с `50.1%` до `0.0%` при сохранении силуэта Мосина и обмотки приклада), `axe` (`0.3%` провала убрано до `0.0%`), `hammer` (`1.0%` провала убрано до `0.0%`), `wrench` (меловая белая краска переведена в промасленную кованую сталь с выраженными гранями).
- **Пересобраны с нуля в Blender 5.2 + Cycles DIFFUSE/AO 32 сэмпла (`7 REBUILD`):**
  - `ak47`: заменён игрушечный серый каркас на советский АКМ с воронёной ствольной коробкой, ребристой покатой крышкой, левой планкой «ласточкин хвост», правым переводчиком огня и затворной рамой, цельным фанерным прикладом и цевьём с продольной текстурой берёзы, наклонной бакелитовой рукоятью, изогнутым 30-патронным рожком, газовой трубкой, шомполом, намушником и скошенным компенсатором.
  - `makarov`: заменена угловатая заготовка с торчащей трубкой на ПМ со скруглённым воронёным затвором, 10 задними насечками, правым окном выброса гильз, левым флажком предохранителя, курком, овальной спусковой скобой и цельной красно-коричневой бакелитовой рукоятью с рифлением и советской звездой.
  - `chainsaw`: убрана «плоская лопатка» и игрушечный ящик; собрана промышленная бензопила в тёмно-красной ободранной эмали с рёбрами охлаждения цилиндра, глушителем, кожухом стартера, трубчатой рамой, шиной без дыр и 29 объёмными зубьями цепи.
  - `jackhammer`: убран современный аккумуляторный шуруповёрт; собран пневматический отбойный молоток «МО-2Б» с ребристым чугунным цилиндром, стяжными шпильками, вертикальной и поперечной Т-рукояткой, стопорной пружиной, латунным штуцером и шестигранной пикой со стальным остриём.
  - `knife`: заменён «нож для масла» на советский штык-нож 6Х4 с клинком «боуи», долом, пилой на обухе, стальной гардой, бакелитовой рукоятью и навершием.
  - `gasmask`: убран мятый многогранник с плоскими белыми кругами; собран советский ГП-5 с гладким резиновым шлемом, стальными оправами и тёмными дымчатыми стёклами, ребристой металлической клапанной коробкой и оливковым цилиндрическим фильтром с читаемой надписью «ГП-5 / ЕО-18К».
  - `flashlight`: убран жёлтый пластиковый фонарик с висящей проволокой; собран штампованный советский фонарь КБС в тёмно-защитном металле со стальным ободком отражателя, утопленной стеклянной линзой, бронзовым ползунком, кнопкой Морзе и задней скобой.

## Таблица ДО → ПОСЛЕ и контроль контракта

Все 11 изменённых пропов прошли проверку `tools/gen_mesh_pack.py::prop_model()` и `read_png()` против `git show HEAD`: погрешность габарита `0.0000 мм`, смещение центра `0.0000 мм`, сокеты `{} == {}`, ровно один узел `<id>` без матриц (`transform`), атласы строго `256×256` RGBA с `alpha_max = 0`.

| Предмет (`id`) | Статус | Треугольники ДО → ПОСЛЕ | Провал `<1%` / клип ДО → ПОСЛЕ | Узел и сокеты vs HEAD | Вердикт QA |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `ak47` | `REBUILD` | `1349 → 1792` | `0.0% / 0.0% → 0.0% / 0.0%` | `1:ak47`, `{}` | `PASS` |
| `makarov` | `REBUILD` | `1449 → 1072` | `0.0% / 0.0% → 0.0% / 0.0%` | `1:makarov`, `{}` | `PASS` |
| `bolt_rifle` | `RETEXTURE_CALIB` | `1149 → 1149` | `50.1% / 0.0% → 0.0% / 0.0%` | `1:bolt_rifle`, `{}` | `PASS` |
| `chainsaw` | `REBUILD` | `1149 → 1344` | `0.1% / 0.0% → 0.0% / 0.0%` | `1:chainsaw`, `{}` | `PASS` |
| `jackhammer` | `REBUILD` | `800 → 1496` | `0.1% / 0.0% → 0.0% / 0.0%` | `1:jackhammer`, `{}` | `PASS` |
| `axe` | `RETEXTURE_CALIB` | `550 → 550` | `0.3% / 0.0% → 0.0% / 0.0%` | `1:axe`, `{}` | `PASS` |
| `crowbar` | `KEEP` | `500 → 500` | `0.0% / 0.0%` | без изменений | `PASS` |
| `knife` | `REBUILD` | `499 → 428` | `0.0% / 0.0% → 0.0% / 0.0%` | `1:knife`, `{}` | `PASS` |
| `hammer` | `RETEXTURE_CALIB` | `500 → 500` | `1.0% / 0.0% → 0.0% / 0.0%` | `1:hammer`, `{}` | `PASS` |
| `wrench` | `RETEXTURE_CALIB` | `500 → 500` | `0.0% / 0.0% → 0.0% / 0.0%` | `1:wrench`, `{}` | `PASS` |
| `gasmask` | `REBUILD` | `899 → 1700` | `0.0% / 0.0% → 0.0% / 0.0%` | `1:gasmask`, `{}` | `PASS` |
| `flashlight` | `REBUILD` | `580 → 920` | `58.5% / 5.1% → 0.0% / 0.0%` | `1:flashlight`, `{}` | `PASS` |

## Трёхкруговой визуальный контроль слепого критика

Контакт-листы двух ракурсов (`scratch/wave6n_work/after_12_hero_grid.png` и `scratch/wave6n_work/after_12_alt_grid.png`) трижды проверялись слепым `flash`-критиком:
1. Круг 1: `6 PASS / 6 FIX`. Критик принял `bolt_rifle`, `axe`, `crowbar`, `knife`, `hammer`, `wrench` и отловил брак на 6 пересборках (`chainsaw` дыра на носке шины, `jackhammer` нижний блок и перевёрнутый конус пики, `gasmask` валик под подбородком и белёсые оправы, `flashlight` светлый корпус и жёлтая кнопка, `ak47` и `makarov` перекосы рукоятей и стороны выброса).
2. Круг 2: `10 PASS / 2 FIX`. Прошли `chainsaw`, `jackhammer`, `gasmask` и `flashlight`. На `ak47` и `makarov` найден и устранён знак поворота вокруг оси X на бакелитовых рукоятях и крышке магазина, убрана V-щель под бобровым хвостом ПМ и выровнен скат крышки ствольной коробки АКМ.
3. Круг 3: **`12/12 PASS, 0 FIX`**.
4. Гейт `cmake -DGIGA_ROOT=C:/gigahrush2 -DGIGA_WRITER=marko1olo -P tools/check_core_lock.cmake`: **`GIGA_CORE_LOCK=PASS`**.

## Файлы для `git commit --only`

18 ассетов (`7` `.glb` и `11` `_atlas.png`) плюс этот отчёт:
- `assets/models/props/ak47.glb`, `assets/models/props/ak47_atlas.png`
- `assets/models/props/makarov.glb`, `assets/models/props/makarov_atlas.png`
- `assets/models/props/chainsaw.glb`, `assets/models/props/chainsaw_atlas.png`
- `assets/models/props/jackhammer.glb`, `assets/models/props/jackhammer_atlas.png`
- `assets/models/props/knife.glb`, `assets/models/props/knife_atlas.png`
- `assets/models/props/gasmask.glb`, `assets/models/props/gasmask_atlas.png`
- `assets/models/props/flashlight.glb`, `assets/models/props/flashlight_atlas.png`
- `assets/models/props/bolt_rifle_atlas.png`
- `assets/models/props/axe_atlas.png`
- `assets/models/props/hammer_atlas.png`
- `assets/models/props/wrench_atlas.png`
- `Docs/design_audits/NEON58I_WEAPONS_AND_TOOLS_TRAILER_AUDIT.md`

## Строки для слияния в `assets/models/props/PROVENANCE.csv`

```csv
ak47,repo-blender,ak47_akm_birch_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1792,256x256,7aeea9bc9bb59e42d8971a39e4fbda17fc2b630c1007c613cbd27869740becbf,62b96cce5dbff14c41ac93fc5108d0509a89dc4c4fc1377355429b2bc46e9db3,scratch/build_wave6n_weapons.py,wave6n_cycles_ao,cycles_ao_32s_512to256_akm_a0
makarov,repo-blender,makarov_pm_bakelite_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1072,256x256,3fc40d0920c7d42edba8423d788046874b730f98bb0dc6b4eee69ddaeda3fdce,55a8d12687998479b16eace1808b00d2343439516d8175aa0ef8fdab9f3f2884,scratch/build_wave6n_weapons.py,wave6n_cycles_ao,cycles_ao_32s_512to256_star_banner_a0
chainsaw,repo-blender,chainsaw_soviet_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1344,256x256,182d30bd3ead06129db4d68e6f08bb97c494f3c922c03f6aae33c88b81556e1d,ba2e757c5b31cd7ded174a7634939641abe2791f572d5ea1710647e635656902,scratch/build_wave6n_weapons.py,wave6n_cycles_ao,cycles_ao_32s_512to256_teeth_a0
jackhammer,repo-blender,jackhammer_mo2b_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1496,256x256,f55bf36c430f232deb0fab8eaa34c7e862d1266fd4b8181c7cc045fb73dc63a9,5e6226055d576256009a3d5202fc5eaf6704dbc3cf7fd223be0df37cfb30554f,scratch/build_wave6n_weapons.py,wave6n_cycles_ao,cycles_ao_32s_512to256_pneumatic_a0
knife,repo-blender,knife_6kh4_bayonet_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),428,256x256,f0566f2e0f34ac83b40ec89e630c8ad4c20233a882eeabca20d60752729bb03f,7ee9648696a383a7072ff2c1a8800e693b263d2e57438dd2288385b1c2c9b0b4,scratch/build_wave6n_weapons.py,wave6n_cycles_ao,cycles_ao_32s_512to256_bayonet_a0
gasmask,repo-blender,gasmask_gp5_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),1700,256x256,4c537ce4b300b8a1c88a2dbf1a96660f38a3ec757968d43392c6279273e2aacf,72db1f0ef411f5cebecdabdca96967c98e424c6974fc181ca79564709e2c2178,scratch/build_wave6n_weapons.py,wave6n_cycles_ao,cycles_ao_32s_512to256_gp5_banner_a0
flashlight,repo-blender,flashlight_kbs_v2,blender52+nanobanana,Project-Original,GigaHrush2 (Blender 5.2 + Nano Banana),920,256x256,978c242fd69917c8ca54d5272c53464eff26c8cbc26a29cd24daa49ebfcd5631,c0bf7394792cf7f46eeaf31676329bd8724cb1507f164a6c2d9455aea9aa482e,scratch/build_wave6n_weapons.py,wave6n_cycles_ao,cycles_ao_32s_512to256_kbs_a0
bolt_rifle,polyhaven,bolt_action_rifle_7_62,https://polyhaven.com/a/bolt_action_rifle_7_62,CC0-1.0,Mateusz Sadek,1149,256x256,3c4aa8d1636cc7d2d7940ecd771c8ae143cbf32760e1857280f9772b2d5676a5,e7a487cb73bfe44fe724483f959a75f43367c0dc453d3004a3cb3cfa6d930686,scratch/prepare_wave6n_textures.py,wave6n_retex_calib,lift_shadow_crush_gamma22_a0
axe,polyhaven,wooden_axe,https://polyhaven.com/a/wooden_axe,CC0-1.0,Ulan Cabanilla,550,256x256,ebf99eb975cff3dac35738ad239b5502c998d3c2524fc96ba36955f8cc81ff58,7161270ea0e87c10ad7108690ad7679e158a7c6023828361a3910976c292c479,scratch/prepare_wave6n_textures.py,wave6n_retex_calib,lift_shadow_crush_gamma22_a0
hammer,polyhaven,cross_pein_hammer,https://polyhaven.com/a/cross_pein_hammer,CC0-1.0,Tics,500,256x256,7d0ef6f7d6c48f01ca860502a54a3225136847737fb553beabf3855b8c63da4b,372d0e37a1ea160126c2c0a021dc5f544b3f1e26166977857d134e8d1842a9c3,scratch/prepare_wave6n_textures.py,wave6n_retex_calib,lift_shadow_crush_gamma22_a0
wrench,polyhaven,combination_wrench,https://polyhaven.com/a/combination_wrench,CC0-1.0,BKS,500,256x256,c0f7a18173f65e73a343ed21576176347da0bbe9560765a5d19af6fd5555926f,b49626e1a8bc11d9191a5a7cadb8e0aa6bffca76974f64349ce075e658c5a6a0,scratch/prepare_wave6n_textures.py,wave6n_retex_calib,dark_oiled_forged_steel_gamma22_a0
```
