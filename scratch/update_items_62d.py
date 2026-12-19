import csv, hashlib, subprocess
from pathlib import Path

ROOT = Path("c:/gigahrush2")

with open(ROOT / "data/items.csv", encoding="utf-8", newline="") as f:
    r = csv.reader(f)
    hdr = next(r)
    rows = list(r)

col = {name: i for i, name in enumerate(hdr)}

updates = {
    "ammo_energy": {
        "spawn_w_milli": "320",
        "spawn_count_max": "2",
    },
    "ak47": {
        "spawn_w_milli": "120",
        "desc_ru": "Старый АК-47 из довоенной оружейки. Урон 30. Точнее уставного автомата, но каждая очередь жжёт редкие 7.62.",
    },
    "chizh3_shotgun": {
        "spawn_w_milli": "180",
        "desc_ru": "Уставной помповый дробовик зачистки. Урон 16x8. Уже обреза, быстрее ТОЗа, требует дробь и право на шум.",
    },
    "plasma": {
        "value_rub": "18500",
        "spawn_w_milli": "320",
        "desc_ru": "Магнитоплазменный излучатель НИИ. Урон 115. 14.2 кг магнитной камеры: тяжёлый пробойный сгусток за редкую энергоячейку.",
    },
    "gauss": {
        "value_rub": "26000",
        "spawn_w_milli": "220",
        "desc_ru": "Рельсотрон. Урон 345. 15.8 кг катушек и конденсаторов: точный пробой на сверхзвуке за редкую энергоячейку.",
    },
}

seen = set()
for row in rows:
    iid = row[col["id"]].strip()
    if iid in updates:
        seen.add(iid)
        for k, v in updates[iid].items():
            row[col[k]] = v
assert seen == set(updates), seen

with open(ROOT / "data/items.csv", "w", encoding="utf-8", newline="") as f:
    w = csv.writer(f, lineterminator="\n")
    w.writerow(hdr)
    w.writerows(rows)

gens = [
    ("tools/gen_item_table.py", ["src/game/item_table.cpp", "src/game/item_count.h"]),
    ("tools/gen_condition_table.py", ["src/game/condition_table.h"]),
    ("tools/gen_ranged_table.py", ["src/game/ranged_table.cpp", "src/game/ranged_count.h"]),
    ("tools/gen_sound_table.py", ["src/game/sound_table.h"]),
    ("tools/gen_sound_cue_table.py", ["src/game/sound_cue_table.h"]),
    ("tools/gen_craft_table.py", ["src/game/craft_table.cpp", "src/game/craft_count.h"]),
    ("tools/gen_effect_table.py", ["src/game/effect_table.h"]),
    ("tools/gen_perk_table.py", ["src/game/perk_table.h"]),
]
for gen, outs in gens:
    subprocess.check_call(["python", gen])
    h1 = {o: hashlib.sha256((ROOT / o).read_bytes()).hexdigest() for o in outs}
    subprocess.check_call(["python", gen])
    h2 = {o: hashlib.sha256((ROOT / o).read_bytes()).hexdigest() for o in outs}
    assert h1 == h2, (gen, h1, h2)
    for o, h in h1.items():
        print(f"PARITY=True {o}: {h[:16]}")
