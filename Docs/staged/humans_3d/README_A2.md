# STAGED-партия слота A2 · 3D-люди и головные уборы (GH2-0611..0625)

Слот A2 роя GH2, волна 1, режим STAGED. Ничего из `assets/` и `data/` в этой
партии не тронуто; реестры — патчами. Числа и метод — `VEDOMOST_A2.md`.

## Состав

```
resident_m/arm_l.glb, arm_r.glb              — руки, кисть у гнезда (§5.5)  [0611]
resident_f/arm_l.glb, arm_r.glb              — то же                        [0613]
resident_m/head_hardhat.glb + атлас*         — каска «Труд»                 [0615]
resident_m/head_ip4.glb + атлас*             — шлем-маска ИП-4              [0616]
resident_m/head_ssh68.glb + атлас*           — стальная каска СШ-68         [0617]
resident_f/head_medcap.glb + атлас*          — медколпак + марлевая повязка [0618]
resident_m/head_hood.glb + атлас*            — капюшон культиста (m)        [0619]
resident_f/head_hood.glb + атлас*            — капюшон культиста (f)        [0619]
resident_m/head_beanie.glb + атлас*          — шапка-петушок с отворотом    [0620]
resident_m/head_welder.glb + атлас*          — поднятый щиток сварщика      [0621]
resident_f/head_beret.glb + атлас*           — берет набекрень              [0622]
resident_m/head_ushanka.glb                  — шов затылка закрыт           [0623]
resident_f/head_kerchief.glb + атлас*        — косинка под подбородком      [0625]
looks_patch.csv                              — 9 строк в assets/models/looks.csv
PROVENANCE_HUMANS_patch.csv                  — 15 строк (заменить/добавить по ключу)
VEDOMOST_A2.md                               — замеры §5.5 + порядок вливания
```

\* атласы названы по конвенции looks.csv `<layout>_<name>_atlas.png` / `_mask.png`,
256×256, RGB 8-бит; слои встают в `body_atlas.ktx2` генератором (141 → 150
слоёв, потолок 255).

GH2-0612/0614 (ноги) — аудит без правок: подошвы уже стоят ровно на z=0
(u_lo = −0.5000), вердикт в VEDOMOST_A2.md §4. GH2-0624 (head_cap) — аудит,
геометрия/UV правки BLOCKED (нет визуальной петли), см. VEDOMOST_A2.md §3.

## Верификация партии

`python3 tools/gen_mesh_pack.py` при временной интеграции партии (атласы,
GLB, строки looks) проходит всю модель и останавливается ровно на строке
`HAND_OFF_LEDGER: кисть уже у гнезда — вычеркни …` — ожидаемое поведение:
ведомость гасится правом Л1 при вливании (VEDOMOST_A2.md §5).
