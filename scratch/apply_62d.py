import csv, hashlib, subprocess
from pathlib import Path

ROOT = Path("c:/gigahrush2")

def read_csv(p):
    with open(ROOT / p, encoding="utf-8", newline="") as f:
        r = csv.reader(f)
        return next(r), list(r)

def write_csv(p, hdr, rows):
    with open(ROOT / p, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f, lineterminator="\n")
        w.writerow(hdr)
        w.writerows(rows)

# 1. data/weapons_ranged.csv
r_hdr, r_rows = read_csv("data/weapons_ranged.csv")
# cols: item_id,dmg,cooldown_s,proj_speed_mps,pellets,spread_rad,magazine,ammo_item,reload_s,proj_type,fuse_s,action,note
ranged_updates = {
    "chizh3_shotgun": {
        "dmg": "16",
        "cooldown_s": "0.52",
        "proj_speed_mps": "385",
        "spread_rad": "0.135",
        "magazine": "5",
        "reload_s": "1.40",
        "note": "ЧИЖ-3 помпа 12 кал. (ствол ~510 мм ~0.94x ТОЗ): 385 м/с; сбалансированная тактическая помпа на 5 патронов",
    },
    "ak47": {
        "dmg": "30",
        "cooldown_s": "0.120",
        "spread_rad": "0.044",
        "reload_s": "1.20",
        "note": "АК-47 7.62x39 (ствол 415 мм): 715 м/с по НСД; точный контролируемый универсальный автомат",
    },
    "plasma": {
        "dmg": "115",
        "cooldown_s": "0.220",
        "proj_speed_mps": "190",
        "spread_rad": "0.032",
        "magazine": "8",
        "reload_s": "1.50",
        "note": "Магнитоплазменный сгусток (не пуля): 190 м/с; тяжёлый пробойный разряд хай-тек комплекса под энергоячейку",
    },
    "gauss": {
        "dmg": "345",
        "cooldown_s": "0.880",
        "proj_speed_mps": "1350",
        "spread_rad": "0.000",
        "magazine": "5",
        "reload_s": "1.50",
        "note": "Рельсотрон (электромагнитный разгон >3.9 М): 1350 м/с; абсолютная точность и пробой элиты",
    },
}
for row in r_rows:
    iid = row[0].strip()
    if iid in ranged_updates:
        for col, val in ranged_updates[iid].items():
            row[r_hdr.index(col)] = val
write_csv("data/weapons_ranged.csv", r_hdr, r_rows)

# 2. data/sounds.csv
s_hdr, s_rows = read_csv("data/sounds.csv")
existing_s = {r[0] for r in s_rows}
new_sounds = [
    ["pump_rack", "melee", "72", "650",
     "weapons/pump_rack_01.wav weapons/pump_rack_02.wav weapons/pump_rack_03.wav",
     "480", "1:0.12:18 2.4:0.08:10 4.8:0.05:5", "0.96", "0.07", "14", "130", "4", "1.2", "",
     "чёткий двойной ход цевья помпового ружья после выстрела и при досылании: 72 дБА на 1 м"],
    ["shot_smg", "weapon_fire", "128", "2600",
     "shots/9x18_01.wav shots/9x18_02.wav shots/9x18_03.wav shots/9x18_04.wav",
     "135", "1:0.26:65 2.2:0.32:5", "1", "0.19", "32", "145", "4", "1.0", "",
     "сухая быстрая очередь ПП и длинноствольного пистолета: 128 дБ на 1 м"],
    ["shot_plasma", "weapon_fire", "139", "3000",
     "",
     "1200", "1:0.42:95 1.5:0.32:70 2.25:0.22:45 4.1:0.14:25", "0.28", "0.22", "65", "260", "4", "1.0", "",
     "разряд магнитоплазмы (синтез): резкий высокочастотный схлоп дуги с нисходящим свистом и хрипом плазменного канала, 139 дБ на 1 м"],
    ["shot_gauss", "weapon_fire", "144", "3400",
     "",
     "2100", "0.08:0.46:110 1:0.38:45 2.4:0.26:25 5.2:0.18:14", "0.45", "0.34", "42", "290", "3", "1.0", "",
     "выстрел рельсотрона (синтез): гиперзвуковой щелчок снаряда и короткий конденсаторный удар, 144 дБ на 1 м"],
    ["shot_energy_heavy", "weapon_fire", "146", "3600",
     "",
     "680", "0.25:0.48:180 1:0.36:110 2.1:0.24:65 4.4:0.16:30", "0.32", "0.28", "95", "360", "3", "1.2", "",
     "импульс тяжёлых опытных установок (синтез): низкий басовый провал и плазменный сброс, 146 дБ на 1 м"],
]
for row in new_sounds:
    if row[0] not in existing_s:
        s_rows.append(row)
write_csv("data/sounds.csv", s_hdr, s_rows)

# 3. data/sound_cues.csv
sc_hdr, sc_rows = read_csv("data/sound_cues.csv")
existing_sc = {(r[0], r[1], r[2], r[3], r[4]) for r in sc_rows}
new_cues = [
    ["shoot", "plasma", "shot_plasma", "start", "0", "магнитоплазменный разряд"],
    ["shoot", "gauss", "shot_gauss", "start", "0", "гиперзвуковой выстрел рельсотрона"],
    ["shoot", "ato41_atomic_flamer", "shot_energy_heavy", "start", "0", "термический импульс АТО-41"],
    ["shoot", "bau69", "shot_energy_heavy", "start", "0", "тяжёлый сгусток БАУ-69"],
    ["shoot", "grn420_gravizhernov", "shot_energy_heavy", "start", "0", "гравиимпульс ГРН-420"],
    ["shoot", "gravity_beam_emitter", "shot_energy_heavy", "start", "0", "сверхскоростной гравилуч"],
    ["shoot", "losyash_rifle", "shot_762x54r", "start", "0", "тяжёлый полимерный болт"],
    ["shoot", "ppsh", "shot_smg", "start", "0", "очередь ППШ-41"],
    ["shoot", "slyoznev_pps41", "shot_smg", "start", "0", "очередь ППС-41"],
    ["shoot", "zatychkin_pistol", "shot_smg", "start", "0", "автоматический пистолет 9х18"],
    ["shoot", "tt_pistol", "shot_smg", "start", "0", "резкий выстрел ТТ 7.62х25"],
    ["shoot", "nagant", "shot_smg", "start", "0", "тугой выстрел нагана"],
    ["shoot", "chizh3_shotgun", "pump_rack", "start", "260", "помпа ЧИЖ-3: передергивание цевья после выстрела"],
    ["reload", "chizh3_shotgun", "mag_in", "end", "320", "помпа ЧИЖ-3: доснаряжение магазина в трубку"],
    ["reload", "chizh3_shotgun", "pump_rack", "end", "0", "помпа ЧИЖ-3: досыл патрона цевьём в конце перезарядки"],
    ["reload", "plasma", "electric_arc", "start", "180", "плазмаган: сброс и подзарядка конденсаторного блока"],
    ["reload", "plasma", "mag_in", "end", "0", "плазмаган: защёлка энергоячейки"],
    ["reload", "gauss", "electric_arc", "start", "200", "рельсотрон: высоковольтный заряд шины"],
    ["reload", "gauss", "bolt", "end", "0", "рельсотрон: фиксация кассеты энергоячеек"],
]
for row in new_cues:
    k = (row[0], row[1], row[2], row[3], row[4])
    if k not in existing_sc:
        sc_rows.append(row)
write_csv("data/sound_cues.csv", sc_hdr, sc_rows)

# 4. data/craft_recipes.csv — add ammo_energy to note_substation_craft
cr_hdr, cr_rows = read_csv("data/craft_recipes.csv")
for row in cr_rows:
    if row[0] == "note_substation_craft":
        items_list = row[4].split("|")
        if "ammo_energy" not in items_list:
            items_list.append("ammo_energy")
            row[4] = "|".join(items_list)
            row[5] = "Журнал дуги Подстанции: диэлектрические перчатки, пускатель ПМЕ-211, пробки, медь, шокер, фонарь ФОС, заряд пролома и энергоячейка."
write_csv("data/craft_recipes.csv", cr_hdr, cr_rows)

# 5. data/conditions.csv
c_hdr, c_rows = read_csv("data/conditions.csv")
existing_c = {r[0] for r in c_rows}
new_conds = [
    ["holding_plasma", "worn:self:plasma:1", "в слоте хвата держится магнитоплазменный излучатель"],
    ["holding_gauss", "worn:self:gauss:1", "в слоте хвата держится рельсотрон Гаусса"],
]
for r in new_conds:
    if r[0] not in existing_c:
        c_rows.append(r)
write_csv("data/conditions.csv", c_hdr, c_rows)

# 6. data/effects.csv
e_hdr, e_rows = read_csv("data/effects.csv")
existing_e = {r[0] for r in e_rows}
new_effects = [
    ["makarov_aim", "Выдержка ПМ", "spread", "inv", "0.30", "", "armed_firearm_pistol", "", "перк: -23% разброса стрельбы с ПМ"],
    ["makarov_snap", "Короткий спуск ПМ", "cooldown", "inv", "0.25", "", "armed_firearm_pistol", "", "перк: -20% отката выстрела с ПМ"],
    ["ak47_burst", "Отсечка Калашникова", "spread", "inv", "0.30", "", "armed_firearm_rifle", "", "перк: -23% разброса очереди с АК"],
    ["chizh_pump", "Ход цевья", "cooldown", "inv", "0.25", "", "armed_firearm_chizh", "", "перк: -20% отката помпы ЧИЖ"],
    ["plasma_focus", "Магнитный фокус", "spread", "inv", "0.35", "", "holding_plasma", "", "перк: -26% разброса магнитоплазмы"],
    ["gauss_cap", "Быстрый накопитель", "cooldown", "inv", "0.25", "", "holding_gauss", "", "перк: -20% отката выстрела рельсотрона"],
]
for r in new_effects:
    if r[0] not in existing_e:
        e_rows.append(r)
write_csv("data/effects.csv", e_hdr, e_rows)

# 7. data/perks.csv + assets/lore/perks_en.csv
p_hdr, p_rows = read_csv("data/perks.csv")
pe_hdr, pe_rows = read_csv("assets/lore/perks_en.csv")
assert len(p_rows) == len(pe_rows)
existing_p = {r[0] for r in p_rows}

new_perks = [
    (["pistol_sidearm_1", "Табельный ПМ", "", "makarov_aim|siphon_grip", "4", "",
      "[Штурмовик] ровная хватка короткого ствола: -23% разброса с ПМ и +18% силы ног и хвата"],
     ["pistol_sidearm_1", "Service Sidearm", "", "makarov_aim|siphon_grip", "4", "",
      "[Assault] steady short-barrel grip: -23% spread with a Makarov and +18% leg and grip strength"]),
    (["pistol_sidearm_2", "Быстрый добор", "pistol_sidearm_1", "makarov_snap|brawler_tempo", "3", "agile_4",
      "[Штурмовик] выхватываешь ПМ и бьёшь без паузы: -20% отката с ПМ и -14% общего отката; нужна ловкость 4+"],
     ["pistol_sidearm_2", "Fast Sidearm Draw", "pistol_sidearm_1", "makarov_snap|brawler_tempo", "3", "agile_4",
      "[Assault] snap-fire the Makarov without pause: -20% cooldown with a Makarov and -14% overall attack cooldown; requires Agility 4+"]),
    (["assault_ak_1", "Проходной калибр", "", "ak47_burst|chizh_pump", "4", "str_agi_2",
      "[Штурмовик] уверенный ход с автоматом и помпой: -23% разброса с Калашниковым и -20% отката с ЧИЖом; нужны сила и ловкость 2+"],
     ["assault_ak_1", "Hallway Bore", "", "ak47_burst|chizh_pump", "4", "str_agi_2",
      "[Assault] steady work with rifle and pump gun: -23% spread with a Kalashnikov and -20% cooldown with a Chizh pump; requires Strength and Agility 2+"]),
    (["assault_ak_2", "Прорыв в броне", "assault_ak_1", "guard_cadence|iron_constitution", "2", "strong_4",
      "[Штурмовик] держишь порог очередью в плотном контакте: -19% отката в гермозоне и +15% здоровья; нужна сила 4+"],
     ["assault_ak_2", "Armored Breach", "assault_ak_1", "guard_cadence|iron_constitution", "2", "strong_4",
      "[Assault] hold doorways under heavy fire: -19% cooldown in blast locks and +15% max HP; requires Strength 4+"]),
    (["hightech_emitter_1", "Магнитный фокус", "", "plasma_focus|cold_mind", "2", "smart_4",
      "[Слесарь] держишь катушки излучателя без расплыва: -26% разброса плазмы и +18% запаса ПСИ; нужен интеллект 4+"],
     ["hightech_emitter_1", "Magnetic Focus", "", "plasma_focus|cold_mind", "2", "smart_4",
      "[Mechanic] hold emitter coils steady without bloom: -26% plasma spread and +18% max Psi; requires Intellect 4+"]),
    (["hightech_emitter_2", "Разгон шины", "hightech_emitter_1", "gauss_cap|archive_terminal_psi", "1", "smart_6",
      "[Слесарь] сбрасываешь остаточный заряд рельсы на ходу: -20% отката рельсотрона и +30% ПСИ у терминала; нужен интеллект 6+"],
     ["hightech_emitter_2", "Rail Capacitor", "hightech_emitter_1", "gauss_cap|archive_terminal_psi", "1", "smart_6",
      "[Mechanic] cycle railgun capacitors fast on the move: -20% gauss cooldown and +30% max Psi at terminals; requires Intellect 6+"]),
]

for ru, en in new_perks:
    if ru[0] not in existing_p:
        p_rows.append(ru)
        pe_rows.append(en)
write_csv("data/perks.csv", p_hdr, p_rows)
write_csv("assets/lore/perks_en.csv", pe_hdr, pe_rows)

# 8. Regenerate ALL impacted tables TWICE and assert byte-identical SHA-256
gens = [
    ("tools/gen_condition_table.py", ["src/game/condition_table.h"]),
    ("tools/gen_ranged_table.py", ["src/game/ranged_table.cpp", "src/game/ranged_count.h"]),
    ("tools/gen_sound_table.py", ["src/game/sound_table.h"]),
    ("tools/gen_sound_cue_table.py", ["src/game/sound_cue_table.h"]),
    ("tools/gen_craft_table.py", ["src/game/craft_table.cpp", "src/game/craft_count.h"]),
    ("tools/gen_effect_table.py", ["src/game/effect_table.h"]),
    ("tools/gen_perk_table.py", ["src/game/perk_table.h"]),
]
for gen, outs in gens:
    subprocess.check_call(["python", gen])
    h1 = {o: hashlib.sha256((ROOT / o).read_bytes()).hexdigest() for o in outs}
    subprocess.check_call(["python", gen])
    h2 = {o: hashlib.sha256((ROOT / o).read_bytes()).hexdigest() for o in outs}
    assert h1 == h2, (gen, h1, h2)
    for o, h in h1.items():
        print(f"PARITY=True {o}: {h[:16]}")
