import csv
from pathlib import Path

ROOT = Path("c:/gigahrush2")
profiles = list(csv.DictReader(open(ROOT / "data/loot_profiles.csv", encoding="utf-8")))
items = {r["id"]: r for r in csv.DictReader(open(ROOT / "data/items.csv", encoding="utf-8"))}

caps = {0: 90, 1: 450, 2: 4000}
print("=== MAX BUDGET ACROSS ALL PROFILES BY BAND ===")
for band, cap in caps.items():
    top = sorted([(2 * cap * int(p["budget_pct"]) / 100.0, p["id"], p["w_weapon"], p["w_ammo"]) for p in profiles if int(p["w_weapon"]) > 0 or int(p["w_ammo"]) > 0], reverse=True)[:10]
    print(f"Band {band} (cap={cap}):")
    for mx, pid, ww, wa in top:
        print(f"  {pid:30s} max={mx:>8.0f}₽ w_wpn={ww:>3} w_ammo={wa:>3}")

print("\n=== PROFILES WITH w_ammo > 0 ===")
ammo_profs = [(p["id"], int(p["budget_pct"]), int(p["w_ammo"])) for p in profiles if int(p["w_ammo"]) > 0]
print(f"Total profiles with w_ammo > 0: {len(ammo_profs)}")
for pid, pct, wa in ammo_profs[:25]:
    print(f"  {pid:30s} pct={pct:>4}% w_ammo={wa:>3}")

print("\n=== PROFILES WITH w_weapon > 0 ===")
wpn_profs = [(p["id"], int(p["budget_pct"]), int(p["w_weapon"])) for p in profiles if int(p["w_weapon"]) > 0]
print(f"Total profiles with w_weapon > 0: {len(wpn_profs)}")
for pid, pct, ww in wpn_profs:
    if "citizens" not in pid and "cultists" not in pid and "scientists" not in pid:
        print(f"  {pid:30s} pct={pct:>4}% w_weapon={ww:>3}")
