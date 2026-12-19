# Аудит и пересборка 3D-мобов под трейлер (NEON-58J)

## 1. Задача и условия стенда

Пересобраны все 10 силуэтов мобов (`68` сегментов `.glb`, `10` текстур `body_default_atlas.png`, `10` масок `body_default_mask.png`) в тоне `GAME.md` §2 п. 6: гроздья глаз, сырая плоть, рёбра, битый бетон и ржавая арматура без мультяшности и мыльного `vnoise`.

- **Режим Blender 5.2:** строго CPU Cycles (`scene.cycles.device = 'CPU'`, `threads = 4`, приоритет `BelowNormal`). Видеокарта RTX 3060 не нагружалась, чтобы не мешать рендеру английской озвучки Chatterbox V3.
- **Слои атласа (`kBodyAtlasLayers <= 255`):** все 10 атласов и масок заменены на месте поверх существующих записей `assets/models/looks.csv` (`71` строка, `0` новых слоёв).
- **Контракт `tools/gen_mesh_pack.py` и `data/prop_forms.csv`:** у каждого сегмента ровно `1` узел `<seg>` без сдвигов и поворотов, все вершины лежат внутри `seg_box` (`maxU <= 0.493`), нормали валидны (`badN = 0`), опоры стоят на уровне пола `HEAD` (`world_Z_min = -0.883..-0.891`, у левитирующего `mob_eye` `-0.742`).
- **Калибровка `prop.frag` (`gamma 2.2`):** все 10 `body_default_atlas.png` строго `256x256` RGBA с `alpha_max = 0`, провалы `<1%` и пересвет клиппинга равны `0.0%`, все 10 `body_default_mask.png` имеют `R = 0` (`slot = 0` fixed, защита от случайного фракционного перекраса).
- **Слепой контроль качества:** семь раундов двухракурсного рендера (`FRONT 3/4` и `BACK 3/4`) со слепым критиком на модели `flash` довели итог с `0/10` (`HEAD`) до **`10/10 PASS`**.

## 2. Сводка ДО и ПОСЛЕ по всем 10 мобам

| # | Силуэт | Форма | Сегм. | Tris (ДО -> ПОСЛЕ) | Verts (ДО -> ПОСЛЕ) | `maxU` | `world_Z_min` | `<1%` / `clip` | `A` / `mask` | QA |
|---|---|---|---|---|---|---|---|---|---|---|
| 01 | `mob_sborka` | `crawler` | 7 | `2872 -> 4782` | `1530 -> 5038` | `0.493` | `-0.8853` | `0.0% / 0.0%` | `0 / 0` | `PASS` |
| 02 | `mob_zombie` | `hunched` | 7 | `2914 -> 5632` | `1541 -> 5661` | `0.492` | `-0.8908` | `0.0% / 0.0%` | `0 / 0` | `PASS` |
| 03 | `mob_tvar` | `stalker` | 7 | `3112 -> 5506` | `1678 -> 9850` | `0.493` | `-0.8836` | `0.0% / 0.0%` | `0 / 0` | `PASS` |
| 04 | `mob_green_dog` | `quadruped` | 7 | `2860 -> 3700` | `1542 -> 8995` | `0.493` | `-0.8833` | `0.0% / 0.0%` | `0 / 0` | `PASS` |
| 05 | `mob_eye` | `eye` | 5 | `1856 -> 5182` | `976 -> 7410` | `0.493` | `-0.7420` | `0.0% / 0.0%` | `0 / 0` | `PASS` |
| 06 | `mob_lampovy` | `hunched` | 7 | `2724 -> 6744` | `1450 -> 7837` | `0.493` | `-0.8908` | `0.0% / 0.0%` | `0 / 0` | `PASS` |
| 07 | `mob_robot` | `automaton` | 7 | `3708 -> 4432` | `1974 -> 9692` | `0.493` | `-0.8896` | `0.0% / 0.0%` | `0 / 0` | `PASS` |
| 08 | `mob_pechateed` | `hunched` | 7 | `2092 -> 5904` | `1112 -> 6961` | `0.492` | `-0.8908` | `0.0% / 0.0%` | `0 / 0` | `PASS` |
| 09 | `mob_pomoyny_roy` | `hunched` | 7 | `2816 -> 6072` | `1496 -> 13911` | `0.492` | `-0.8908` | `0.0% / 0.0%` | `0 / 0` | `PASS` |
| 10 | `mob_betonnik` | `hulk` | 7 | `5050 -> 5616` | `2757 -> 13141` | `0.493` | `-0.8909` | `0.0% / 0.0%` | `0 / 0` | `PASS` |

## 3. Что исправлено в каждом силуэте

1. **`mob_sborka`:** прямые палки заменены четырьмя трёхсуставными хитиновыми лапами с кровавыми узлами и костяными косами до уровня пола (`-0.885`), добавлен череп с гроздью из пяти глаз, клыками и рёбрами по брюху.
2. **`mob_zombie`:** убран мыльный серый ком; сшита рваная простёганная телогрейка с пятнами грязи и крови, раскрытой грудной клеткой с обломками рёбер, запавшими глазницами, костлявыми кистями и советскими сапогами.
3. **`mob_tvar`:** убраны гладкие сферы на тазу и плечах; собран угловатый тощий хищник с расщеплённой челюстью, шестью глазами, асимметричными костяными шипами на спине, открытыми рёбрами и длинными серповидными когтями.
4. **`mob_green_dog`:** медвежий силуэт из `HEAD` пересобран в приземистого мутировавшего пса с угловатой мордой, рваными ушами, пятнистой болотно-гнилостной шкурой, обнажёнными рёбрами на боках и четырёхпалыми лапами.
5. **`mob_eye`:** крупный налитый кровью глаз зажат в ржавое стальное кольцо с четырьмя крюками-ретракторами, сверху закреплён сварной хомут с арматурой, на затылке стоят стальные стяжки, все нижние щупальца входят на `8 см` в нижний узел без воздушных зазоров.
6. **`mob_lampovy`:** проработан грязный складчатый резиновый костюм Л-1, клетка-фонарь с тёплой нитью накаливания на голове, два полосатых баллона на спине, гофрированные шланги через плечи, пятипалые перчатки и резиновые сапоги.
7. **`mob_robot`:** сохранена маркировка `РТ-84 / ОПАСНО`, добавлены гофрированные пыльники суставов, трёхкулачковые клешни, трафаретный задний реакторный барабан с хомутами и трубками вместо диагональной трубы из `HEAD`.
8. **`mob_pechateed`:** вместо сросшейся руки-вантуза из `HEAD` собраны две сочленённые руки в синем суконном пальто с грязным фартуком, советский противогаз ГП-5 с коробкой и шлангом, кожаный ранец, папка дел в левой руке и тяжёлая стальная печать-кувалда в правой.
9. **`mob_pomoyny_roy`:** нечитаемая масса из `HEAD` пересобрана в сгорбленного носителя в рваной грязной мешковине с ремнями, черепом с глазами и клыками, плотно пришитыми предплечьями и угловатым спинным ульем со ржавой арматурой и костями.
10. **`mob_betonnik`:** тяжёлые сколотые бетонные плиты с арматурными стыками обрамляют глубокую грудную полость с сырой плотью и крупным глазом, на голове сделан бункерный козырёк со смотровой щелью, со спины торчат согнутые прутья арматуры.

## 4. Контакт-листы ДО и ПОСЛЕ (2 ракурса CPU Cycles)

- **ДО (`HEAD` перед):** `C:\Users\Admin\.gemini\antigravity\brain\e6441a49-25ed-4708-98f2-ba0ff2ed5f6c\scratch\wave6j_work\mobs_10_front_grid.png`
- **ДО (`HEAD` тыл):** `C:\Users\Admin\.gemini\antigravity\brain\e6441a49-25ed-4708-98f2-ba0ff2ed5f6c\scratch\wave6j_work\mobs_10_back_grid.png`
- **ПОСЛЕ (финал перед):** `C:\Users\Admin\.gemini\antigravity\brain\e6441a49-25ed-4708-98f2-ba0ff2ed5f6c\scratch\wave6j_work\after_mobs_10_front_grid.png`
- **ПОСЛЕ (финал тыл):** `C:\Users\Admin\.gemini\antigravity\brain\e6441a49-25ed-4708-98f2-ba0ff2ed5f6c\scratch\wave6j_work\after_mobs_10_back_grid.png`

## 5. Список файлов для `git commit --only`

Всего `89` файлов (строго в изолированной зоне):
- `assets/models/mob_sborka/{pelvis,torso,head,arm_l,arm_r,leg_l,leg_r}.glb`, `body_default_atlas.png`, `body_default_mask.png`
- `assets/models/mob_zombie/{pelvis,torso,head,arm_l,arm_r,leg_l,leg_r}.glb`, `body_default_atlas.png`, `body_default_mask.png`
- `assets/models/mob_tvar/{pelvis,torso,head,arm_l,arm_r,leg_l,leg_r}.glb`, `body_default_atlas.png`, `body_default_mask.png`
- `assets/models/mob_green_dog/{pelvis,torso,head,arm_l,arm_r,leg_l,leg_r}.glb`, `body_default_atlas.png`, `body_default_mask.png`
- `assets/models/mob_eye/{pelvis,torso,head,arm_l,arm_r}.glb`, `body_default_atlas.png`, `body_default_mask.png`
- `assets/models/mob_lampovy/{pelvis,torso,head,arm_l,arm_r,leg_l,leg_r}.glb`, `body_default_atlas.png`, `body_default_mask.png`
- `assets/models/mob_robot/{pelvis,torso,head,arm_l,arm_r,leg_l,leg_r}.glb`, `body_default_atlas.png`, `body_default_mask.png`
- `assets/models/mob_pechateed/{pelvis,torso,head,arm_l,arm_r,leg_l,leg_r}.glb`, `body_default_atlas.png`, `body_default_mask.png`
- `assets/models/mob_pomoyny_roy/{pelvis,torso,head,arm_l,arm_r,leg_l,leg_r}.glb`, `body_default_atlas.png`, `body_default_mask.png`
- `assets/models/mob_betonnik/{pelvis,torso,head,arm_l,arm_r,leg_l,leg_r}.glb`, `body_default_atlas.png`, `body_default_mask.png`
- `Docs/design_audits/NEON58J_MOBS_TRAILER_OVERHAUL.md`

## 6. Строки для обновления `assets/models/PROVENANCE_MOBS.csv`

```csv
silhouette,file,source,license,url,glb_sha256,tris,verts
mob_sborka,assets/models/mob_sborka/pelvis.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,f3ebc0dec05852e3613d60b37e3ecf5f078adb9d810215a3e4e9b5291f7d2fa0,816,979
mob_sborka,assets/models/mob_sborka/torso.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,a25dacdbac06edbd63e82475dc9089c6e5137261d8847441eb726a34b5e47c18,548,595
mob_sborka,assets/models/mob_sborka/head.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,b300ab088587ac43c8721b79cc9f5ddedad2679be13511b0fed88230fe4493eb,1506,1412
mob_sborka,assets/models/mob_sborka/arm_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,00730581f927f276602764334084ac4ed1ff59e8ef822cd5bfbfe68c38aaf96b,478,497
mob_sborka,assets/models/mob_sborka/arm_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,99b76d275c33024b3d32c23c03e869d02eb97b228b786ab7f84727a1470ddeb9,478,507
mob_sborka,assets/models/mob_sborka/leg_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,31b68723902fe87a3bd5abd7d5c28ad1e936a2d3b8e93c4928fb1512dc268533,478,527
mob_sborka,assets/models/mob_sborka/leg_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,40ca9f541203c72fdb01fb8c290a7115f1bdb7df980ca6623552af32df690dc3,478,521
mob_zombie,assets/models/mob_zombie/pelvis.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,93df1eb149a29f56f44f08cdf0a84a25115c255ca5c9b5f5aaaf1cb16fd54beb,380,336
mob_zombie,assets/models/mob_zombie/torso.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,81aa49be6b1fce2c3c5a42477bfa85976a1e86411be468c1305142084119f0b9,1636,1660
mob_zombie,assets/models/mob_zombie/head.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,807b716d2ff43c792063f95255f2c9136e6dec204137553da71eacfe48344c44,928,985
mob_zombie,assets/models/mob_zombie/arm_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,c91c7148ba9902582ce16b60f7bf893eb57a0ae52e31906c07af8c6043de7ccd,676,734
mob_zombie,assets/models/mob_zombie/arm_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,38f8b1c702fd1c513dc8a3a9afd0a0c77e441ffad10a68582130a6962523762e,676,731
mob_zombie,assets/models/mob_zombie/leg_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,26e062fe0b8fa87839d8f12b2564e8c361fda5f66ef7e9654feada953051aea2,668,609
mob_zombie,assets/models/mob_zombie/leg_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,1c18c6ad1b755a7fab2da153f8d62dace4884931a59176eb02a3dd63e786628f,668,606
mob_tvar,assets/models/mob_tvar/pelvis.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,a8852cd4c0024f3c1966c19223497f81ae2b348ddfd25fbf5af7ffa68a3c4da2,382,863
mob_tvar,assets/models/mob_tvar/torso.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,3db405cc6b7028e55fe24b037bc977280c6fdf47aef7288fa62c1eb1ca690ff9,1136,1820
mob_tvar,assets/models/mob_tvar/head.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,191decf0858af95cd7da77a45762c79e183b708c107e057c362a4f9d35257375,1628,1508
mob_tvar,assets/models/mob_tvar/arm_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,793b1b4bc126fbd6b2437d9b4f0715261635b121a85eed4c5a802ad89d888a45,606,1409
mob_tvar,assets/models/mob_tvar/arm_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,3cb1d235a1979e4038c7696caa583520b39c25df0d9a536823eb9f7ea19b7c3e,606,1400
mob_tvar,assets/models/mob_tvar/leg_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,cb837886524e6edbba60eca0e2da39991322a00dbe2595503b9eff5f18953ace,574,1424
mob_tvar,assets/models/mob_tvar/leg_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,5f3d82dbf49373ceb82989906258d0324971e4f53b96bc30a414a46335014576,574,1426
mob_green_dog,assets/models/mob_green_dog/pelvis.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,294880a02987588d5e979f9074056e30e33137514f388fa4517789ae32a45d92,362,1017
mob_green_dog,assets/models/mob_green_dog/torso.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,067e89d35c5aa67e18d13c9539a3d9de26af5d8e905db01723b96fb73d877b14,410,946
mob_green_dog,assets/models/mob_green_dog/head.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,39b645540a631a0e4322d5eda678dd9175e75dfc6e44bda1a4c0d438f6de8b2a,704,1114
mob_green_dog,assets/models/mob_green_dog/arm_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,a9737f5436f7e01fa78feeecffb7252062d76971f1d45effb7e9efa87c9585ef,556,1486
mob_green_dog,assets/models/mob_green_dog/arm_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,1cf216dd334e197c83caa56eefae99adc4684b21fd50907a9107fc60853f390a,556,1486
mob_green_dog,assets/models/mob_green_dog/leg_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,333c6303ea07b66bc8b0233d5033803934c8c34f604f6fdad5b8288674f1c4f2,556,1473
mob_green_dog,assets/models/mob_green_dog/leg_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,b0dccfd710ecdedf08035cc01933bed2a0ce285381977129893aba2a67a0af91,556,1473
mob_eye,assets/models/mob_eye/pelvis.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,9c6b62c78c670824022fe33c36014a27a41fe694cff8b9c385f8c4bcac2e03f3,1392,2061
mob_eye,assets/models/mob_eye/torso.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,76ad7bbeb1ced54cff3ba101094d485ca9af9238b118c5e3e3571fba8cec80ae,1018,2631
mob_eye,assets/models/mob_eye/head.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,0f1a484c09336a2f5b545bfa8a18bd303b943a443a3f028358bc52c05ef7cec4,300,640
mob_eye,assets/models/mob_eye/arm_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,f9ab0595302ba9da72f866f893016a3156e09786dd252d457c8a2611a5935d7d,1236,1038
mob_eye,assets/models/mob_eye/arm_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,cba918fa0848f75d891f76b35894752209d7ff38e997cf153d63f7c0bcf3ddef,1236,1040
mob_lampovy,assets/models/mob_lampovy/pelvis.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,040073e5b52543a950f5fdcbd1480d7e2360e0f74803c13881e3495adc63c98f,432,555
mob_lampovy,assets/models/mob_lampovy/torso.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,cb39fd8895ccdac3fd5a352370e448519a685f56f0d534a36dfb4ebfe11fdf1e,2228,2582
mob_lampovy,assets/models/mob_lampovy/head.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,0068f6c3c0bc0c5f60a9279c7f629b5f0db431c7f975de0f6ea848d48323bfc1,1064,1711
mob_lampovy,assets/models/mob_lampovy/arm_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,8e2b2a1a4f6ac0c03450e45edf722d8b1e945a0b26da340a4c6043494eb67813,754,779
mob_lampovy,assets/models/mob_lampovy/arm_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,463063905230e71662f9e17449a438a3598e1b0321ee9c80b0b8cc747652367f,754,751
mob_lampovy,assets/models/mob_lampovy/leg_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,777cbf182547f1721b227a3e3ca764d14ba2d94bb31c83cf04e1209285d6971a,756,715
mob_lampovy,assets/models/mob_lampovy/leg_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,b59ebbae68c47d2cd31d8a5fa9425a074c3120d9b11053a6413298fd92328d02,756,744
mob_robot,assets/models/mob_robot/pelvis.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,6d91d7be71b6d7fd7e80edf467ac86afd89611824e1b6e5957e97836c2cd60cf,328,472
mob_robot,assets/models/mob_robot/torso.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,a48ba801338e0e9515fb36e4ef5ce3b545eeac2f0dbaae091b98fee1d9a50afa,1412,3140
mob_robot,assets/models/mob_robot/head.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,05712afb63cd64665bd62dd599d073648b09f9d2250381855a23d4de09cf5f6e,396,490
mob_robot,assets/models/mob_robot/arm_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,319e605ad2c21c851b17b05fb5731dfe22fa9243a441d7e7f6ef5b8c0ea6b2e5,548,1422
mob_robot,assets/models/mob_robot/arm_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,32cc306537f1ee7d15e3b29ae61567dfa623109bcf689f3e1165f1c9bd3df05c,548,1427
mob_robot,assets/models/mob_robot/leg_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,3f6b5aaf140e82fad039f1632b01f718dd204cec3fab72d2b34a13bf73b8e099,600,1368
mob_robot,assets/models/mob_robot/leg_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,2d8b4ffabc35c608fdf4c605e66a1aabdd3e70330cc2ffab051268ea4ef3ec40,600,1373
mob_pechateed,assets/models/mob_pechateed/pelvis.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,fc4986c108bc6df2982f1e125613bda9e6b4689045b2e547fac7ac4546e93279,364,348
mob_pechateed,assets/models/mob_pechateed/torso.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,c05c08fea3039ee3113087b7bc2e5be13bac2a9e851f5fb15668e862aff43929,1016,1410
mob_pechateed,assets/models/mob_pechateed/head.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,bfc0e7ab19e322190134b9a8b9e024cf0c85484f33b94c2ded3f0bb554064462,1378,1605
mob_pechateed,assets/models/mob_pechateed/arm_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,2b095a66642cdd1402740c31aa00dd637f0be237edcd4e005203889bd24596ee,930,1150
mob_pechateed,assets/models/mob_pechateed/arm_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,26bec5689ea234fecec67581de285547135c54900dea1dc04320ac2da3298595,792,1056
mob_pechateed,assets/models/mob_pechateed/leg_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,b03670fa15201a31b3bf9ac80c08e97a062d73d170289722fcd98be233d8e085,712,699
mob_pechateed,assets/models/mob_pechateed/leg_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,7eed7b8616ee3765548be52d1a464499b2663037e0198ffc39b5a6081c95537f,712,693
mob_pomoyny_roy,assets/models/mob_pomoyny_roy/pelvis.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,c027fc2cbcb1578a57c64b22d968a2e3f6ffd3606727842debd3844175b8ccbc,440,1070
mob_pomoyny_roy,assets/models/mob_pomoyny_roy/torso.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,92bea7166d3a71b15921d5cb44e30087f668559b84ea20f5c198a4837e0af96b,1646,3658
mob_pomoyny_roy,assets/models/mob_pomoyny_roy/head.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,9a905e790996e0ad085aef33a0fc0f1fa70c0124383cb05f415e6322fc2f0ef2,1402,2306
mob_pomoyny_roy,assets/models/mob_pomoyny_roy/arm_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,db2875393732b1025e94769322319d11de39a52dc2994aae38bf9e0ce0191ed3,642,1666
mob_pomoyny_roy,assets/models/mob_pomoyny_roy/arm_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,90fde73f220e0bb6b54c1070e78f4c7b07c6dc7481c209cda474f38f8797ef67,642,1666
mob_pomoyny_roy,assets/models/mob_pomoyny_roy/leg_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,36d87172ef74fc6f9ad6e73f514a0a0f40e2cb4900a0f86e7089cd5db93ff046,650,1775
mob_pomoyny_roy,assets/models/mob_pomoyny_roy/leg_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,1457f77119bc935e0b8211da1fb8593281b8c7fbed2942e890752f7145c6b2fd,650,1770
mob_betonnik,assets/models/mob_betonnik/pelvis.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,d547fe352b1bd27763aa7a6521f1a0dafb8e13cf542c820eb3136366bc6cc62d,476,1278
mob_betonnik,assets/models/mob_betonnik/torso.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,5dee334d04f22fae1b4e49f2e1b355e04f111c18ee9039126b6259388857b556,2416,4883
mob_betonnik,assets/models/mob_betonnik/head.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,57d1ede37292633fbdf86b23358be86e3fbb706c82a528323de97ae23bc95e60,636,1464
mob_betonnik,assets/models/mob_betonnik/arm_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,01be339b05d173590f7f97ba11fe6cfb9900279c5942505330ca67e1d046269a,656,1650
mob_betonnik,assets/models/mob_betonnik/arm_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,bf99006632127dda0f09a629da0f9736952a3c982760d3884cd5a9f9ecb63be8,656,1660
mob_betonnik,assets/models/mob_betonnik/leg_l.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,ddfa7cb71a4963416afcd7532519241e26a30ee027741ba608232379fb97d4c6,388,1092
mob_betonnik,assets/models/mob_betonnik/leg_r.glb,Project-Original Blender 5.2 + Nano Banana + Cycles CPU AO,CC0-1.0 / Project-Original,local/neon58j,04e63d5afac8a2680c1c59016e8a3041915023c47b75eb5e6af259f70b2891ae,388,1114
```
