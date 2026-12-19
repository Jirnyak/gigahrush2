import csv

for path, label in [("data/dialogue_nodes.csv", "RU"), ("assets/lore/dialogue_nodes_en.csv", "EN")]:
    print(f"=== {label}: lore_craft_benches / lore_barter_prices / lore_khrushi ===")
    with open(path, encoding="utf-8") as f:
        for r in csv.DictReader(f):
            if r["id"] in ("lore_craft_benches", "lore_barter_prices", "lore_khrushi"):
                print(f"  {r['id']:20s} [{r['voice'] or 'DEF':11s}] {r['ru']}")

with open("data/conditions.csv", encoding="utf-8") as f:
    conds = list(csv.DictReader(f))
print(f"\nTotal conditions: {len(conds)}")
print("Last 5 conditions:", [(c["id"], c["atoms"]) for c in conds[-5:]])

with open("assets/lore/bloknet_board.tsv", encoding="utf-8") as fb, open("assets/lore/bloknet_board_en.tsv", encoding="utf-8") as fbe:
    lb = fb.read().splitlines()
    le = fbe.read().splitlines()
print(f"\nbloknet_board RU={len(lb)} lines, EN={len(le)} lines")
print("Last 3 EN bloknet:", [x[:90] for x in le[-3:]])
