import csv
from pathlib import Path

ROOT = Path("c:/gigahrush2")
def load(p):
    return list(csv.DictReader(open(ROOT / p, encoding="utf-8", newline="")))

items = {r["id"]: r for r in load("data/items.csv")}
ranged = {r["item_id"]: r for r in load("data/weapons_ranged.csv")}
cues = load("data/sound_cues.csv")
recipes = load("data/craft_recipes.csv")

focus = [
    "makarov", "karkarov_pistol", "zatychkin_pistol", "tt_pistol", "nagant",
    "ppsh", "chizh3_shotgun", "conscripts_doublebarrel", "toz_shotgun",
    "ak47", "eralashnikov_auto", "moskvin_rifle", "nosin_rifle", "tanev_svt40",
    "machinegun", "p41_heavy_mg", "losyash_rifle", "ptrs_liquidator",
    "plasma", "gauss", "ato41_atomic_flamer", "bau69", "grn420_gravizhernov", "gravity_beam_emitter",
    "ammo_9mm", "ammo_762", "ammo_shells", "ammo_energy",
]

print("=== ITEM CRAFT PARAMETERS ===")
for iid in focus:
    it = items[iid]
    print(f"  {iid:23s} val={it['value_rub']:>6} w={it['spawn_w_milli']:>4} max={it['spawn_count_max']:>2} st={it['craft_station']:9s} m/e/c/u/ch/mt/ps/mm="
          f"{it['craft_mechanics']}/{it['craft_electronics']}/{it['craft_consumables']}/{it['craft_bio']}/{it['craft_chemical']}/{it['craft_metal']}/{it['craft_psimatter']}/{it['craft_metamatter']}")

print("\n=== ALL RECIPES FOR KEY ITEMS ===")
targets = set(focus)
for r in recipes:
    out_items = set(r["recipe_items"].split("|"))
    hit = sorted(targets & out_items)
    if hit:
        print(f"  {r['source_id']:32s} unlock={r['unlock_item']:26s} cons={r['consume']} -> {hit}")

print("\n=== ALL RANGED WEAPONS WITHOUT DEDICATED SHOOT CUE (FALLING BACK TO PM 'shot') ===")
cue_shoot = {c["item"]: c["sound"] for c in cues if c["action"] == "shoot"}
for r in load("data/weapons_ranged.csv"):
    iid = r["item_id"]
    if iid not in cue_shoot:
        print(f"  {iid:24s} ammo={r['ammo_item']:15s} action={r['action']:5s} proj={r['proj_type']:8s} dmg={r['dmg']} x{r['pellets']} spd={r['proj_speed_mps']}")

print("\n=== CHECK PERKS COUNT & CONDITION ROOM ===")
perks = load("data/perks.csv")
effects = load("data/effects.csv")
conds = load("data/conditions.csv")
print(f"perks={len(perks)}, effects={len(effects)}, conds={len(conds)}")
print("Checking perk_table.h types: PerkId=u16, EffectId=u16, CondId=u16!")

print("\n=== CHECK HOW craft_disassemble WORKS FOR HIGH-TECH SALVAGE ===")
# Check items that have craft_electronics>0 or craft_metamatter>0
hi_items = [r["id"] for r in items.values() if int(r["craft_metamatter"] or 0) > 0 or int(r["craft_psimatter"] or 0) > 0]
print("Items with psi/metamatter composition (count={}):".format(len(hi_items)), hi_items[:25])
print("Check if armor_heavy / armor_liquidator / psi_stabilizer have metamatter:")
for k in ["circuit_board", "screen_unit", "keyboard_unit", "fog_detector", "unpeople_detector", "psi_stabilizer", "frozen_slime_core", "sealed_veretar_sand", "slime_motor_node", "gas_sample_ampoule", "seam_heart_clamp", "veretar_lens", "copper_anchor_belt"]:
    it = items[k]
    print(f"  {k:22s} val={it['value_rub']:>5} elec={it['craft_electronics']} chem={it['craft_chemical']} met={it['craft_metal']} psi={it['craft_psimatter']} meta={it['craft_metamatter']}")
