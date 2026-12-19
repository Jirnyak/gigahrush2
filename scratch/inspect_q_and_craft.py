import csv

with open("data/dialogue_nodes.csv", encoding="utf-8") as f:
    nodes = list(csv.DictReader(f))

prefixes = ("q_", "lore_craft", "lore_barter", "lore_scout", "lore_heavy", "lore_crowbar", "lore_wrench")
for n in nodes:
    if n["id"].startswith(prefixes) or n["id"] in ("lore_bazaar_lavki", "lore_bazaar_lathe", "lore_depot_tunnels", "lore_metro"):
        if not n["voice"] or n["voice"] in ("citizens", "liquidators"):
            print(f"[{n['id']}] ({n['voice'] or 'DEF'}) {n['ru']}")

print("\n=== CHECK DESIRE / QUEST IN CITIZENS_KHRUSHI ===")
with open("data/loot_profiles.csv", encoding="utf-8") as f:
    for r in csv.DictReader(f):
        if r["id"] == "citizens_khrushi":
            print(r)

print("\n=== CHECK HOW MANY SLOTS HAVE MENU / BYTES ===")
with open("data/dialogue_nodes.csv", encoding="utf-8") as f:
    over = [(r["id"], r["voice"], len(r["ru"].encode("utf-8"))) for r in csv.DictReader(f) if len(r["ru"].encode("utf-8")) > 240]
print("Over 240B in dialogue_nodes.csv:", over)
