#!/usr/bin/env python3
"""Assemble the A1 delivery into the repo: Docs/staged/props_3d/ with
GLB + atlas per prop, PROVENANCE.csv, props.csv.tail_patch.csv, and a manifest.
Ticket caps and CC0 provenance preserved. No repo registry is touched directly.
"""
import csv
import os
import shutil
import hashlib
import json
import struct

REPO = "/home/user/work/gigahrush2"
STAGED = "/tmp/gh2_a1/staged"
DEST = os.path.join(REPO, "Docs", "staged", "props_3d")
os.makedirs(DEST, exist_ok=True)

TICKETS = {
    # prop_id -> (ticket, fit_box, max_tris, node_req)
    "vial": ("GH2-0570", "0.035,0.035,0.08", 420, "CylinderZ"),
    "pill_pack": ("GH2-0571", "0.09,0.06,0.025", 360, "Box"),
    "bandage_roll": ("GH2-0572", "0.07,0.07,0.08", 420, "CylinderZ"),
    "medkit": ("GH2-0573", "0.20,0.13,0.06", 520, "Box"),
    "ammo_pack": ("GH2-0574", "0.10,0.06,0.04", 320, "Box"),
    "paper_sheet": ("GH2-0575", "0.21,0.15,0.015", 240, "Box"),
    "book_block": ("GH2-0576", "0.20,0.14,0.04", 480, "Box"),
    "key_small": ("GH2-0577", "0.08,0.025,0.012", 480, "Box"),
    "armor_vest": ("GH2-0578", "0.45,0.32,0.10", 650, "Box"),
    "meat_lump": ("GH2-0579", "0.18,0.12,0.06", 500, "Box"),
    "device_box": ("GH2-0580", "0.12,0.07,0.18", 600, "Box"),
    "jar": ("GH2-0581", "0.09,0.09,0.12", 480, "CylinderZ"),
    "bucket": ("GH2-0582", "0.28,0.28,0.30", 580, "CylinderZ"),
    "cash_register": ("GH2-0583", "0.48,0.42,0.38", 850, None),
    "military_locker_prop": ("GH2-0584", "0.85,0.50,1.85", 850, None),
    "ecm_rack": ("GH2-0585", "0.85,0.78,1.95", 920, None),
    "tape_drive": ("GH2-0586", "0.78,0.72,1.70", 900, None),
    "exhaust_fan": ("GH2-0587", "0.95,0.35,0.95", 780, None),
    "hv_busbar": ("GH2-0588", "0.90,0.42,0.75", 750, None),
    "fridge_zil": ("GH2-0589", "0.68,0.66,1.52", 850, None),
    "office_desk": ("GH2-0590", "1.45,0.75,0.78", 820, None),
    "filing_cabinet": ("GH2-0591", "0.52,0.65,1.35", 720, None),
    "archive_shelf": ("GH2-0592", "1.25,0.45,2.05", 900, None),
    "market_stall": ("GH2-0593", "1.80,0.85,2.10", 950, None),
    "market_scale": ("GH2-0594", "0.42,0.28,0.48", 700, None),
    "hand_truck": ("GH2-0595", "0.62,0.55,1.28", 780, None),
    "welding_unit": ("GH2-0596", "0.78,0.52,0.76", 850, None),
    "gas_analyzer": ("GH2-0597", "0.55,0.28,0.95", 780, None),
    "decon_shower": ("GH2-0598", "0.85,0.85,2.25", 820, None),
    "surgical_lamp": ("GH2-0599", "0.75,0.75,0.95", 820, None),
    "iv_stand": ("GH2-0600", "0.48,0.48,1.85", 680, None),
    "meat_hook_rack": ("GH2-0601", "1.40,0.40,1.95", 840, None),
    "butcher_block": ("GH2-0602", "0.95,0.75,0.88", 720, None),
    "hanging_scale": ("GH2-0603", "0.38,0.18,0.85", 650, None),
    "rail_buffer": ("GH2-0604", "1.65,1.10,1.05", 800, None),
    "metro_turnstile": ("GH2-0605", "0.35,1.05,0.98", 780, None),
    "station_booth": ("GH2-0606", "1.10,0.70,1.20", 850, None),
    "gauge_column": ("GH2-0607", "0.65,0.42,1.75", 840, None),
    "sump_pump": ("GH2-0608", "0.95,0.58,0.72", 880, None),
    "hydro_rack": ("GH2-0609", "1.65,0.72,1.75", 880, None),
    "air_compressor": ("GH2-0610", "1.15,0.55,0.92", 920, None),
}

# props.csv replacement rows for existing Box/CylinderZ primitives (block 3.1.2)
REPLACE_ROWS = {
    "vial": "vial,Флакон,Model,RagdollRoll,glass,60,,,,",
    "pill_pack": "pill_pack,Пачка,Model,RagdollRoll,plastic,120,,,,",
    "bandage_roll": "bandage_roll,Бинт,Model,RagdollRoll,cloth,140,,,,",
    "medkit": "medkit,Аптечка,Model,RagdollRoll,plastic,180,,,,",
    "ammo_pack": "ammo_pack,Патроны,Model,RagdollRoll,plastic,300,,,,",
    "paper_sheet": "paper_sheet,Лист,Model,RagdollRoll,paper,5,,,,",
    "book_block": "book_block,Справочник,Model,RagdollRoll,paper,600,,,,",
    "key_small": "key_small,Ключи,Model,RagdollRoll,steel,50,,,,",
    "armor_vest": "armor_vest,Бронежилет,Model,RagdollRoll,cloth,4200,,,,",
    "meat_lump": "meat_lump,Кусок мяса,Model,RagdollRoll,flesh,900,,,,",
    "device_box": "device_box,Прибор,Model,RagdollRoll,plastic,450,,,,",
    "jar": "jar,Банка,Model,RagdollRoll,glass,420,,,,",
    "bucket": "bucket,Ведро,Model,RagdollRoll,steel,1100,,,,",
}
# props.csv NEW tail rows for block 3.1.3
NEW_ROWS = {
    "cash_register": "cash_register,Касса Ока,Model,RagdollRoll,steel,28000,,,,",
    "military_locker_prop": "military_locker_prop,Шкаф ОВБ,Model,SimpleFall,steel,68000,,,,",
    "ecm_rack": "ecm_rack,Стойка ЭВМ,Model,SimpleFall,steel,210000,,,,",
    "tape_drive": "tape_drive,НМЛ ЕС-5017,Model,SimpleFall,steel,130000,,,,",
    "exhaust_fan": "exhaust_fan,Вытяжка,Model,SimpleFall,steel,5200,,,,",
    "hv_busbar": "hv_busbar,Изолятор 6кВ,Model,SimpleFall,porcelain,9000,,,,",
    "fridge_zil": "fridge_zil,Холодильник ЗИЛ,Model,SimpleFall,steel,72000,,,,",
    "office_desk": "office_desk,Стол канцелярский,Model,SimpleFall,wood,54000,,,,",
    "filing_cabinet": "filing_cabinet,Картотека,Model,SimpleFall,steel,48000,,,,",
    "archive_shelf": "archive_shelf,Стеллаж архива,Model,SimpleFall,steel,61000,,,,",
    "market_stall": "market_stall,Прилавок,Model,SimpleFall,steel,95000,,,,",
    "market_scale": "market_scale,Весы торговые,Model,RagdollRoll,steel,7400,,,,",
    "hand_truck": "hand_truck,Рохля,Model,SimpleFall,steel,29000,,,,",
    "welding_unit": "welding_unit,Сварочник ТДМ,Model,SimpleFall,steel,47000,,,,",
    "gas_analyzer": "gas_analyzer,Химконтроль,Model,SimpleFall,steel,8200,,,,",
    "decon_shower": "decon_shower,Душ дезактивации,Model,SimpleFall,steel,33000,,,,",
    "surgical_lamp": "surgical_lamp,Светильник операционный,Model,SimpleFall,steel,11000,,,,",
    "iv_stand": "iv_stand,Капельница,Model,SimpleFall,steel,6800,,,,",
    "meat_hook_rack": "meat_hook_rack,Рама крюков,Model,SimpleFall,steel,57000,,,,",
    "butcher_block": "butcher_block,Колода мясника,Model,SimpleFall,wood,148000,,,,",
    "hanging_scale": "hanging_scale,Весы подвесные,Model,SimpleFall,steel,3900,,,,",
    "rail_buffer": "rail_buffer,Упор рельсовый,Model,SimpleFall,steel,240000,,,,",
    "metro_turnstile": "metro_turnstile,Турникет АКП-73,Model,SimpleFall,steel,88000,,,,",
    "station_booth": "station_booth,Пульт дежурного,Model,SimpleFall,wood,34000,,,,",
    "gauge_column": "gauge_column,Манометры котла,Model,SimpleFall,steel,16000,,,,",
    "sump_pump": "sump_pump,Насос дренажный,Model,SimpleFall,steel,39000,,,,",
    "hydro_rack": "hydro_rack,Стеллаж гидропоники,Model,SimpleFall,steel,52000,,,,",
    "air_compressor": "air_compressor,Компрессор СО-7Б,Model,SimpleFall,steel,78000,,,,",
}

copied = []
prov_rows = {}
with open(os.path.join(STAGED, "PROVENANCE.csv"), "r", encoding="utf-8", newline="") as fh:
    for r in csv.DictReader(fh):
        prov_rows[r["id"]] = r

for pid, (tick, fb, cap, _oldshape) in sorted(TICKETS.items()):
    for suf in (".glb", "_atlas.png"):
        src = os.path.join(STAGED, pid + suf)
        dst = os.path.join(DEST, pid + suf)
        shutil.copyfile(src, dst)
        copied.append(dst)

# PROVENANCE.csv copy as-is (authoritative for these props)
shutil.copyfile(os.path.join(STAGED, "PROVENANCE.csv"),
                os.path.join(DEST, "PROVENANCE.csv"))

# props.csv patch: replacements + tail rows
with open(os.path.join(DEST, "props_csv_A1.patch"), "w", encoding="utf-8") as fh:
    fh.write("# A1 wave1 props.csv patch (apply at tail; do not touch locked header)\n")
    fh.write("# 1) REPLACE shape rows for block 3.1.2 ids (Box/CylinderZ -> Model):\n")
    for pid in sorted(REPLACE_ROWS):
        fh.write("-%s\n+%s\n" % (
            "id=" + pid + " shape=Box|CylinderZ", REPLACE_ROWS[pid]))
    fh.write("\n# 2) APPEND new tail rows (block 3.1.3), in ticket order:\n")
    for pid, line in sorted(NEW_ROWS.items(), key=lambda kv: TICKETS[kv[0]][0]):
        fh.write("+%s\n" % line)

# manifest
man = {"slot": "A1", "wave": 1, "tickets": "GH2-0570..GH2-0610",
       "props": {}}
for pid, (tick, fb, cap, _s) in sorted(TICKETS.items()):
    with open(os.path.join(DEST, pid + ".glb"), "rb") as fh:
        js_len = None
        magic, _, _ = struct.unpack("<III", fh.read(12))
        clen, _ = struct.unpack("<II", fh.read(8))
        js = json.loads(fh.read(clen))
    n = sum(js["accessors"][p["indices"]]["count"] // 3
            for m in js["meshes"] for p in m["primitives"])
    man["props"][pid] = {
        "ticket": tick, "tris": n, "cap": cap, "fit_box": fb,
        "node": js["nodes"][0].get("name"),
        "source": prov_rows[pid]["source"],
        "license": prov_rows[pid]["license"],
        "author": prov_rows[pid]["author"],
        "glb_sha256": prov_rows[pid]["glb_sha256"],
    }
with open(os.path.join(DEST, "MANIFEST.json"), "w", encoding="utf-8") as fh:
    json.dump(man, fh, ensure_ascii=False, indent=1)

n_over = sum(1 for p in man["props"].values() if p["tris"] > p["cap"])
print("copied %d files to Docs/staged/props_3d/" % len(copied))
print("props:", len(man["props"]), "over-cap:", n_over)
