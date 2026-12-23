"""Строки вида assets/models/looks.csv — одна нумерация слоёв атласа для генераторов.

Номер строки (с единицы, 0 — нет) — слой атласа и номер в kLookRows; пару «голова × причёска»
запись жителя хранит этим же номером.

Не генератор: глоб `tools/gen_*.py` его не берёт; tables_fresh копирует весь tools/.
"""

import csv
import os

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
LOOKS_CSV = os.path.join(REPO, "assets", "models", "looks.csv")
LOOK_KINDS = ("outfit", "hair")


def look_layers():
    with open(LOOKS_CSV, encoding="utf-8", newline="") as fh:
        return [r for r in csv.DictReader(fh)
                if r["kind"].strip() in LOOK_KINDS and r["silhouette"].strip()]


def layer_numbers():
    """{(вид, силуэт, раскладка, имя): слой}."""
    return {tuple(r[c].strip() for c in ("kind", "silhouette", "layout", "name")): k + 1
            for k, r in enumerate(look_layers())}
