import csv
from pathlib import Path

ROOT = Path("c:/gigahrush2")

def load_csv(p):
    with open(ROOT / p, encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f))

items = {r["id"]: r for r in load_csv("data/items.csv")}
ranged = load_csv("data/weapons_ranged.csv")
cues = load_csv("data/sound_cues.csv")
sounds = {r["id"]: r for r in load_csv("data/sounds.csv")}
effects = {r["id"]: r for r in load_csv("data/effects.csv")}
perks = load_csv("data/perks.csv")

print("=== KEY / HIGH-TECH / TRAILER WEAPONS & AMMO IN weapons_ranged.csv ===")
cue_shoot = {c["item"]: c["sound"] for c in cues if c["action"] == "shoot"}
for r in ranged:
    iid = r["item_id"]
    it = items[iid]
    am = items[r["ammo_item"]]
    dmg = int(r["dmg"] or 0) * int(r["pellets"] or 1)
    cd = float(r["cooldown_s"])
    dps = dmg / cd
    mag = int(r["magazine"])
    burst_dmg = dmg * mag
    am_val = int(am["value_rub"] or 0)
    snd = cue_shoot.get(iid, "FALLBACK:shot(PM!)")
    if r["ammo_item"] == "ammo_energy" or iid in ("makarov", "karkarov_pistol", "zatychkin_pistol", "ak47", "eralashnikov_auto", "chizh3_shotgun", "p41_heavy_mg", "machinegun", "ptrs_liquidator", "losyash_rifle", "moskvin_rifle"):
        print(f"  {iid:24s} val={it['value_rub']:>5} w={it['spawn_w_milli']:>4} st={it['craft_station']:9s} | ammo={r['ammo_item']:11s}({am_val:>3}₽) fl={am['flight_light']:14s} | dmg={dmg:>3} cd={cd:5.3f} dps={dps:6.1f} spd={r['proj_speed_mps']:>4} spr={r['spread_rad']:5s} mag={mag:>3} rel={r['reload_s']} | snd={snd}")

print("\n=== SOUND FILES ON DISK (assets/sounds) ===")
for p in sorted((ROOT / "assets/sounds").rglob("*.wav")):
    print(" ", p.relative_to(ROOT / "assets/sounds").as_posix(), p.stat().st_size)

print("\n=== WEAPON-SPECIFIC EFFECTS & QUANTITIES IN data/effects.csv ===")
q_counts = {}
for e in effects.values():
    q = e["quantity"]
    q_counts[q] = q_counts.get(q, 0) + 1
print("Effect quantities:", q_counts)
for eid, e in effects.items():
    if "ranged" in eid or "gun" in eid or "plasma" in eid or "gauss" in eid or "ak" in eid or "pistol" in eid or "rifle" in eid or "shotgun" in eid or e["quantity"] in ("spread", "cooldown"):
        print(f"  {eid:24s} qty={e['quantity']:14s} op={e['op']:4s} amt={e['amount']:>6} cond={e['cond']:24s} attr={e['attr']}")
