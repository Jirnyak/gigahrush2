import csv, random
from pathlib import Path

ROOT = Path("c:/gigahrush2")
items = list(csv.DictReader(open(ROOT / "data/items.csv", encoding="utf-8")))
ranged = {r["item_id"]: r for r in csv.DictReader(open(ROOT / "data/weapons_ranged.csv", encoding="utf-8"))}
profiles = {r["id"]: r for r in csv.DictReader(open(ROOT / "data/loot_profiles.csv", encoding="utf-8"))}

CATS = ["MISC", "WEAPON", "FOOD", "MEDICINE", "AMMO", "TOOL", "DRINK", "KEY", "NOTE"]
CAT_COLS = ["w_misc", "w_weapon", "w_food", "w_medicine", "w_ammo", "w_tool", "w_drink", "w_key", "w_note"]
CAPS = {0: 90, 1: 450, 2: 4000}

# Test hypothetical values
overrides = {
    "ammo_energy": {"spawn_w_milli": 22, "value_rub": 580},
    "plasma": {"spawn_w_milli": 24, "value_rub": 18500},
    "gauss": {"spawn_w_milli": 16, "value_rub": 26000},
}

it_by_id = {r["id"]: r for r in items}

def item_val(r):
    return overrides[r["id"]]["value_rub"] if r["id"] in overrides else int(r["value_rub"] or 0)

def item_w(r):
    return overrides[r["id"]]["spawn_w_milli"] if r["id"] in overrides else int(r["spawn_w_milli"] or 0)

def bundle_cost(r, mags):
    iid = r["id"]
    v = item_val(r)
    rg = ranged.get(iid)
    if not rg or rg["ammo_item"] == iid or mags == 0:
        return v
    av = item_val(it_by_id[rg["ammo_item"]])
    return v + int(rg["magazine"]) * mags * av

def sim(prof_id, band, trials=1500):
    p = profiles[prof_id]
    mean_b = int(CAPS[band] * int(p["budget_pct"]) / 100)
    cat_pct = {c: int(p[col]) for c, col in zip(CATS, CAT_COLS)}
    imin, imax = int(p["items_min"]), int(p["items_max"])
    mags = int(p["mags_per_gun"])
    cash_pct = int(p["cash_pct"])
    rng = random.Random(42)
    hits = {k: 0 for k in ("plasma", "gauss", "ak47", "chizh3_shotgun", "makarov", "ammo_energy")}
    for _ in range(trials):
        left = rng.randint(0, 2 * mean_b) if mean_b > 0 else 0
        if cash_pct > 0 and left > 0:
            left -= (left * cash_pct // 100)
        n = rng.randint(imin, imax) if imax > 0 else 0
        got_this = set()
        for _ in range(n):
            pool = []
            tot = 0
            for r in items:
                w0 = item_w(r)
                if w0 <= 0: continue
                if bundle_cost(r, mags) > left: continue
                w = w0 * cat_pct[r["category"]]
                if w > 0:
                    pool.append((w, r))
                    tot += w
            if tot == 0:
                break
            pick = rng.randrange(tot)
            acc = 0
            chosen = None
            for w, r in pool:
                acc += w
                if pick < acc:
                    chosen = r
                    break
            cnt = 1
            smax = int(chosen["spawn_count_max"] or 1)
            stk = int(chosen["stack_max"] or 1)
            val = item_val(chosen)
            if stk > 1 and chosen["id"] not in ranged:
                cnt = rng.randint(1, 3)
                if val > 0:
                    cnt = max(1, min(cnt, left // val))
            left -= val * cnt
            if chosen["id"] in hits:
                got_this.add(chosen["id"])
            rg = ranged.get(chosen["id"])
            if rg and rg["ammo_item"] != chosen["id"] and mags > 0:
                av = item_val(it_by_id[rg["ammo_item"]])
                want = int(rg["magazine"]) * mags
                fit = left // av if av > 0 else want
                want = max(0, min(want, fit))
                left -= av * want
                if rg["ammo_item"] in hits and want > 0:
                    got_this.add(rg["ammo_item"])
        for k in got_this:
            hits[k] += 1
    return {k: round(100.0 * v / trials, 2) for k, v in hits.items()}

tests = [
    ("crate_padic_fuse_stash", 1),
    ("crate_khrushi_basement_stash", 0),
    ("crate_metro_armory", 0),
    ("crate_reactor_core_safe", 0),
    ("crate_archive_cryo_case", 1),
    ("crate_blame_relay_pod", 1),
    ("crate_weapon", 0),
    ("crate_weapon", 1),
    ("crate_weapon", 2),
    ("crate_safe", 2),
    ("crate_substation_hv_locker", 2),
    ("crate_cryo_vault_safe", 2),
    ("liquidators_padic", 1),
    ("liquidators_substation", 2),
]
for pid, b in tests:
    res = sim(pid, b)
    print(f"  {pid:28s} B{b}: {res}")
