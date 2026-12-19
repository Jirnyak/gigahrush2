import csv
from pathlib import Path

ROOT = Path("c:/gigahrush2")
items = {r["id"]: r for r in csv.DictReader(open(ROOT / "data/items.csv", encoding="utf-8"))}
ranged = {r["item_id"]: r for r in csv.DictReader(open(ROOT / "data/weapons_ranged.csv", encoding="utf-8"))}
profiles = {r["id"]: r for r in csv.DictReader(open(ROOT / "data/loot_profiles.csv", encoding="utf-8"))}

print("=== ALL WEAPON + AMMO ITEMS (value_rub, spawn_w_milli, bundle_cost@2mags) ===")
for r in items.values():
    if r["category"] in ("WEAPON", "AMMO"):
        iid = r["id"]
        val = int(r["value_rub"] or 0)
        w = int(r["spawn_w_milli"] or 0)
        bc2 = val
        if iid in ranged and ranged[iid]["ammo_item"] != iid:
            am = ranged[iid]["ammo_item"]
            bc2 += int(ranged[iid]["magazine"]) * 2 * int(items[am]["value_rub"] or 0)
        if val >= 2000 or w == 0 or r["ammo_id"] == "ammo_energy":
            print(f"  {iid:24s} cat={r['category']:6s} val={val:>6} w={w:>5} bc2={bc2:>6} ammo={r['ammo_id']}")

print("\n=== MAX BUDGET (2 * cap * pct / 100) OF KEY HIGH-TECH / WEAPON CRATES ===")
caps = {0: 90, 1: 450, 2: 4000}
checks = [
    ("crate_weapon", 0), ("crate_weapon", 1), ("crate_weapon", 2),
    ("crate_reactor_core_safe", 0),
    ("crate_archive_vault", 1),
    ("crate_blame_relay_pod", 1),
    ("crate_substation_hv_locker", 2),
    ("crate_clinic_bio_locker", 2),
    ("crate_cryo_vault_safe", 2),
    ("crate_safe", 0), ("crate_safe", 1), ("crate_safe", 2),
    ("crate_armory", 0), ("crate_armory", 1), ("crate_armory", 2),
]
for pid, band in checks:
    if pid in profiles:
        p = profiles[pid]
        pct = int(p["budget_pct"])
        raw = caps[band] * pct / 100.0
        mx = 2.0 * raw
        print(f"  {pid:28s} B{band} cap={caps[band]:>4} pct={pct:>4}% -> mean={raw:>7.0f}₽ max={mx:>7.0f}₽ w_wpn={p['w_weapon']} w_ammo={p['w_ammo']}")
