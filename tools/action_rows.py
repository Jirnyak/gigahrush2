"""Строки data/actions.csv для генераторов носителей (мобы, стволы, холодное).

Носитель называет строку действия ПО ИМЕНИ; номер — порядок строки, его
выводит генератор. Разбор и проверки свойств строки — здесь одни на всех.
"""

import csv
import os

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ACTIONS_CSV = os.path.join(REPO, "data", "actions.csv")


def load():
    """id -> (номер, строка CSV)."""
    with open(ACTIONS_CSV, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    return {r["id"].strip(): (i, r) for i, r in enumerate(rows)}


def check(index, name, slot=None, deliveries=None, cost=None):
    """(номер, None) или (None, текст отказа). None у условия — не судится."""
    if name not in index:
        return None, "action %r — не id строки data/actions.csv" % name
    i, r = index[name]
    s = r["slot"].strip()
    if slot is not None and s != slot:
        return None, "action %r в слоте %r, носителю нужен %r" % (name, s, slot)
    d = r["delivery"].strip()
    if deliveries is not None and d not in deliveries:
        return None, "action %r с доставкой %r, носителю нужна %s" % (
            name, d, "|".join(deliveries))
    c = (r["cost"] or "").strip()
    if cost is not None and c != cost:
        return None, "action %r с ценой %r, носителю нужна %r" % (name, c, cost or "пусто")
    return i, None
