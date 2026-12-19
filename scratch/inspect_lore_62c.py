import csv

with open("data/items.csv", encoding="utf-8") as f:
    items = {r["id"]: r for r in csv.DictReader(f)}

print("=== STARTER / QUEST CANDIDATE ITEMS ===")
for k in [
    "crowbar", "flashlight", "bunker_lantern", "duct_tape", "cleaning_kit",
    "blueprint_t1_folder", "ammo_coupon_9mm", "homemade_ammo_instruction",
    "makarov", "ammo_9mm", "chizh3_shotgun", "ammo_shells", "ak47", "ammo_762",
    "pipe_wrench", "soldering_iron", "voltage_tester", "water", "canned",
    "condensed_milk", "ai2_medkit", "bandage", "gasmask_filter", "ip4_gasmask",
    "epoxy_kit", "ammonia", "book", "burn_gel", "screwdriver", "matches",
    "knife", "axe", "weapon_blueprint_t2", "ammo_energy"
]:
    it = items.get(k)
    if it:
        print(f"  {k:26s} cat={it['category']:7s} val={it['value_rub']:>4} w={it['spawn_w_milli']:>4} st={it['craft_station']:10s} tags={it['tags_hot']}")

print("\n=== SPECIFIC DIALOGUE NODES ===")
with open("data/dialogue_nodes.csv", encoding="utf-8") as f:
    for n in csv.DictReader(f):
        if n["id"] in ("quest", "rig_fork", "breach_fork", "chat", "supply_fork", "tools_fork") or n["id"].startswith(("quest_", "lore_rig", "lore_breach", "lore_tools")):
            print(f"[{n['id']}] ({n['voice'] or 'DEF'}) {n['ru']}")

print("\n=== EXISTING ANSWERS FOR quest / tools_fork / rig_fork / breach_fork / supply_fork ===")
with open("data/dialogue_answers.csv", encoding="utf-8") as f:
    for a in csv.DictReader(f):
        if a["node"] in ("quest", "rig_fork", "breach_fork", "tools_fork", "supply_fork"):
            print(f"  {a['node']:14s}: cond={a['cond']!r} on={a['on']!r} door={a['door']!r} next={a['next']!r} ru={a['ru']!r}")

print("\n=== BLOKNET THREAD 8565 ===")
with open("assets/lore/bloknet_board.tsv", encoding="utf-8") as f:
    for r in csv.DictReader(f, delimiter="\t"):
        if r["thread_id"] == "8565" or r["parent_id"] == "8565":
            print(f"  {r['thread_id']} {r['author_tag']}: {r['title']} | {r['body']}")
