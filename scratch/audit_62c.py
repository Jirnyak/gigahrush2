import csv, sys
from collections import Counter, defaultdict

def load_csv(path):
    with open(path, encoding="utf-8") as f:
        return list(csv.DictReader(f))

items = {r["id"]: r for r in load_csv("data/items.csv")}
conds = load_csv("data/conditions.csv")
quests = load_csv("data/quests.csv")
nodes = load_csv("data/dialogue_nodes.csv")
answers = load_csv("data/dialogue_answers.csv")
entries = load_csv("data/dialogue_entries.csv")

print("=== QUESTS SUMMARY ===")
cond_by_id = {c["id"]: c for c in conds}
for q in quests:
    cid = q["success"]
    atom = cond_by_id.get(cid, {}).get("atom0", "")
    item_id = atom.split(":")[2] if atom.startswith("bag:self:") else "?"
    it = items.get(item_id, {})
    val = it.get("value_rub", "?")
    print(f"  {q['id']:24s} src={q['source']:5s} item={item_id:26s} val={val:>5} xp={q['xp']:>3} bonus={q['bonus']:>4}")

print("\n=== DIALOGUE TREE OVERVIEW ===")
print(f"Entries: {len(entries)} | Node rows: {len(nodes)} | Answers: {len(answers)}")
node_by_id = defaultdict(list)
for n in nodes:
    node_by_id[n["id"]].append(n)
print(f"Unique nodes: {len(node_by_id)}")

ans_by_node = defaultdict(list)
for a in answers:
    ans_by_node[a["node"]].append(a)

text_nodes = [nid for nid, rows in node_by_id.items() if rows[0]["show"] == "text"]
menu_sizes = sorted([(len(ans_by_node[nid]), nid) for nid in text_nodes], reverse=True)
print("Top 20 menu sizes (max kConvMaxOptions=24):", menu_sizes[:20])

print("\n=== TEXT NODES WITH THEIR ANSWERS (STARTER / LORE / HUB) ===")
for nid in node_by_id:
    rows = node_by_id[nid]
    if rows[0]["show"] == "text" and not rows[0]["menu"]:
        ans_list = ans_by_node[nid]
        if any(k in nid for k in ("meet", "ask", "lore", "help", "work", "quest", "barter", "craft", "gun", "ammo", "samosbor", "floor", "surv", "khrush", "tip", "start", "gear", "med", "workshop")):
            print(f"NODE [{nid}] ({len(ans_list)} opts) ru={rows[0]['ru'][:90]!r}")
            for a in ans_list:
                print(f"   -> opt ru={a['ru']!r} cond={a['cond']!r} door={a['door']!r} move={a['move']!r} next={a['next']!r}")
