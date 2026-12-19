import csv
from pathlib import Path

ROOT = Path("c:/gigahrush2")
items = {r["id"]: r for r in csv.DictReader(open(ROOT / "data/items.csv", encoding="utf-8"))}
ranged = {r["item_id"]: r for r in csv.DictReader(open(ROOT / "data/weapons_ranged.csv", encoding="utf-8"))}
profiles = {r["id"]: r for r in csv.DictReader(open(ROOT / "data/loot_profiles.csv", encoding="utf-8"))}

print("=== HIGH-TIER CRATE / ARMORY / SAFE PROFILES ===")
for k, r in profiles.items():
    if any(x in k for x in ("crate_weapon", "crate_reactor", "crate_substation", "crate_archive", "crate_blame", "crate_cryo", "crate_clinic", "crate_safe", "crate_armory", "crate_bazaar", "crate_metro_armory")):
        print(f"  {k:28s} pct={r['budget_pct']:>5} wpn={r['w_weapon']:>3} ammo={r['w_ammo']:>3} note={r['note'][:65]}")

print("\n=== FLOOR CRATE ASSIGNMENTS IN substation / clinic_lab / cryo_vault / reactor / archive / blame ===")
import re
for mod in ["substation", "clinic_lab", "cryo_vault", "reactor", "archive", "blame", "metro"]:
    p = ROOT / "src/game/floors" / mod / f"{mod}_module.cpp"
    if p.exists():
        txt = p.read_text(encoding="utf-8")
        crates = re.findall(r'container_row\("([^"]+)"\)', txt)
        from collections import Counter
        print(f"  {mod:12s}: {dict(Counter(crates))}")

print("\n=== CHECK VALUE/CRAFT/LOOT FOR plasma, gauss, ammo_energy, bau69, ato41, grn420, gbe ===")
for iid in ("ammo_energy", "plasma", "gauss", "ak47", "eralashnikov_auto", "chizh3_shotgun", "makarov", "bau69", "ato41_atomic_flamer", "grn420_gravizhernov", "gravity_beam_emitter"):
    it = items[iid]
    rg = ranged[iid] if iid in ranged else {}
    mag = int(rg.get("magazine", 0) or 0)
    am_val = int(items[rg["ammo_item"]]["value_rub"]) if rg else 0
    val = int(it["value_rub"])
    bc1 = val + mag * am_val
    bc2 = val + mag * 2 * am_val
    print(f"  {iid:22s} val={val:>6} w={it['spawn_w_milli']:>4} mag={mag:>2} am_val={am_val:>3} bc1={bc1:>6} bc2={bc2:>6}")
