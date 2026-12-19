import csv, hashlib, subprocess
from pathlib import Path

ROOT = Path("c:/gigahrush2")

def read_csv_rows(path):
    with open(path, encoding="utf-8", newline="") as f:
        r = csv.reader(f)
        return next(r), list(r)

def write_csv_rows(path, header, rows):
    with open(path, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(header)
        w.writerows(rows)

# 1. Fix CHIZH -> Chizh in bloknet_board_en.tsv + refine 9002 escalation mention (Kalashnikov -> plasma/gauss)
bne = ROOT / "assets/lore/bloknet_board_en.tsv"
txt = bne.read_text(encoding="utf-8").replace("CHIZH", "Chizh")
txt = txt.replace(
    "After that hit the Market and Hydroponics or drop to Metro.",
    "After that hit the Market and Hydroponics or drop to Metro for a Kalashnikov and solid armor."
).replace(
    "burn gel, and PSI stabilizers.",
    "burn gel, and PSI stabilizers, where energy cells and plasma hardware lie locked behind armored doors."
)
bne.write_text(txt, encoding="utf-8")

bn = ROOT / "assets/lore/bloknet_board.tsv"
btxt = bn.read_text(encoding="utf-8").replace(
    "Потом уже поднимайтесь на Базар и в Оранжерею или спускайтесь в Метро.",
    "Потом уже поднимайтесь на Базар и в Оранжерею или спускайтесь в Метро за Калашом и крепкой бронёй."
).replace(
    "геля от ожогов и стабилизаторов ПСИ не суйтесь — скрутит на первом же пролёте.",
    "геля от ожогов и стабилизаторов ПСИ не суйтесь — скрутит на первом же пролёте, зато за бронедверями там уже лежат энергоячейки и плазма."
)
bn.write_text(btxt, encoding="utf-8")

# 2. Add lore_arms_tier to dialogue_nodes + EN + dialogue_answers + EN
new_tier_nodes = [
    ("lore_arms_tier", "", "text", "ask_gear_tips",
     "На Базаре хватает девятки и дроби. Калаш нужен под броню, а ячейки плазмы ждут на Подстанции и в Реакторе.",
     "Nines and buckshot handle the Market fine. Bring a Kalashnikov against armor, while plasma cells wait at the Substation and Reactor.",
     "переход на автомат, плазму и гаусс на дальних ярусах"),
    ("lore_arms_tier", "citizens", "", "",
     "Простые жильцы такое в руках не держат, отдача плечо выбьет. Разве что охрана да старые сталкеры внизу.",
     "Ordinary folks don't touch hardware like that, the kick alone breaks your shoulder. Only patrol regulars and deep-tier scavengers run them.",
     ""),
    ("lore_arms_tier", "liquidators", "", "",
     "В бетоне бери дробовик или Калаш. Плазма жрёт редкие энергоячейки со щитовых Подстанции и сейфа под турбинами.",
     "Take a shotgun or Kalashnikov for concrete patrols. Plasma burns scarce energy cells from Substation relays and the turbine safe.",
     ""),
    ("lore_arms_tier", "cultists", "", "",
     "Тяжёлый огонь жжёт плоть и стекло вокруг. Неси такое вниз лишь тогда, когда простой свинец уже бессилен.",
     "Heavy fire sears glass and flesh alike. Carry that power down only where honest lead bounces off.",
     ""),
    ("lore_arms_tier", "scientists", "", "",
     "На верхних пролётах берите нарезной автомат, а плазму берегите строго под энергоячейки нижнего яруса.",
     "On upper threats step up to a rifled automatic, and ration plasma strictly to deep-tier energy cells.",
     ""),
    ("lore_arms_tier", "wild", "", "",
     "Накопишь схем, бери Калаш на Базаре и трави сталь на Подстанции. Там в ящиках лежат ячейки и гаусс.",
     "Stack blueprints, grab a Kalashnikov at the Market, and etch steel at the Substation. Their lockers hold energy cells and gauss rigs.",
     ""),
]

dn_hdr, dn_rows = read_csv_rows(ROOT / "data/dialogue_nodes.csv")
dne_hdr, dne_rows = read_csv_rows(ROOT / "assets/lore/dialogue_nodes_en.csv")
existing_dn = {(r[0], r[1]) for r in dn_rows}

for nid, voice, show, menu, ru, en, note in new_tier_nodes:
    if len(ru.encode("utf-8")) > 240:
        raise SystemExit(f"UTF-8 > 240B: {nid} {voice}")
    if (nid, voice) not in existing_dn:
        idx = str(len(dn_rows))
        dn_rows.append([nid, voice, show, menu, ru, note])
        dne_rows.append([idx, nid, voice, en])

write_csv_rows(ROOT / "data/dialogue_nodes.csv", dn_hdr, dn_rows)
write_csv_rows(ROOT / "assets/lore/dialogue_nodes_en.csv", dne_hdr, dne_rows)

da_hdr, da_rows = read_csv_rows(ROOT / "data/dialogue_answers.csv")
dae_hdr, dae_rows = read_csv_rows(ROOT / "assets/lore/dialogue_answers_en.csv")
paired = [[ru_r[:], en_r[:]] for ru_r, en_r in zip(da_rows, dae_rows)]
existing_da = {(r[0], r[6]) for r, _ in paired}

if ("ask_gear_tips", "lore_arms_tier") not in existing_da:
    for i, (r, _) in enumerate(paired):
        if r[0] == "ask_gear_tips" and r[6] == "ask_block" and not r[2]:
            paired.insert(i, [
                ["ask_gear_tips", "Когда переходить на автомат или плазму?", "", "", "", "", "lore_arms_tier", "эскалация вооружения от пистолета к автомату и хай-теку"],
                ["0", "ask_gear_tips", "When should I move up to a rifle or plasma?"],
            ])
            break

new_da, new_dae = [], []
for idx, (r, e) in enumerate(paired):
    e[0] = str(idx)
    e[1] = r[0]
    new_da.append(r)
    new_dae.append(e)
write_csv_rows(ROOT / "data/dialogue_answers.csv", da_hdr, new_da)
write_csv_rows(ROOT / "assets/lore/dialogue_answers_en.csv", dae_hdr, new_dae)

for gen, out in [
    ("tools/gen_condition_table.py", "src/game/condition_table.h"),
    ("tools/gen_quest_table.py", "src/game/quest_table.h"),
    ("tools/gen_dialogue_table.py", "src/game/dialogue_table.h"),
]:
    subprocess.check_call(["python", gen])
    h1 = hashlib.sha256((ROOT / out).read_bytes()).hexdigest()
    subprocess.check_call(["python", gen])
    h2 = hashlib.sha256((ROOT / out).read_bytes()).hexdigest()
    assert h1 == h2
    print(f"{out}: parity=True sha={h1[:16]}")
