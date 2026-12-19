import csv, hashlib, subprocess
from pathlib import Path

ROOT = Path("c:/gigahrush2")

with open(ROOT / "data/dialogue_nodes.csv", encoding="utf-8", newline="") as f:
    r = csv.reader(f)
    hdr = next(r)
    rows = list(r)

menus = {
    "lore_first_hour": ("ask_survival", "первые шаги новичка в Хрущах"),
    "lore_desire_barter": ("ask_survival", "работа долга и обмена без наличных"),
    "lore_first_gun": ("ask_gear_tips", "первое оружие и боеприпасы"),
}
for row in rows:
    if row[0] in menus and not row[1]:
        row[3], row[5] = menus[row[0]]

with open(ROOT / "data/dialogue_nodes.csv", "w", encoding="utf-8", newline="") as f:
    w = csv.writer(f, lineterminator="\n")
    w.writerow(hdr)
    w.writerows(rows)

for gen, out in [
    ("tools/gen_condition_table.py", "src/game/condition_table.h"),
    ("tools/gen_quest_table.py", "src/game/quest_table.h"),
    ("tools/gen_dialogue_table.py", "src/game/dialogue_table.h"),
]:
    subprocess.check_call(["python", gen])
    h1 = hashlib.sha256((ROOT / out).read_bytes()).hexdigest()
    subprocess.check_call(["python", gen])
    h2 = hashlib.sha256((ROOT / out).read_bytes()).hexdigest()
    print(f"{out}: parity={h1 == h2} sha={h1[:16]}")
