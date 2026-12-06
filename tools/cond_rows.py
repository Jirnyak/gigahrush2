"""Разбор data/conditions.csv — одно ядро для генератора условий и для генераторов-читателей.

Атом пишется `[!]вид:роль:объект:n`. Вид и роль — перечислители `CondAtomKind` и
`CondRole` из src/game/condition_atom.h в нижнем регистре. Виды до `BodyRungEnd` —
вопросы ступени тел (их судит и читатель L7), после — ступени фракций. Читатель
(перк, замок, разговор, сдача желания, контекст эффекта) объявляет, что он даёт
условию: роли, предмет `@item`, «сколько» `@n`, ярус — и `check` отказывает строке,
которую он не сможет судить. Второй копии разбора нет: читатели не ищут подстрок.

Не генератор: глоб `tools/gen_*.py` его не берёт; tables_fresh копирует весь tools/.
"""

import csv
import os
import re

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "conditions.csv")
ITEMS_CSV = os.path.join(REPO, "data", "items.csv")
ATOM_H = os.path.join(REPO, "src", "game", "condition_atom.h")
RPG_H = os.path.join(REPO, "src", "game", "rpg.h")

EXPECTED_COLS = ["id", "atoms", "note"]
NO_COND = 0xFF
RUNG_END = "BodyRungEnd"


class CondError(Exception):
    pass


def enum_members(text, name):
    m = re.search(r"enum\s+class\s+%s\s*:\s*std::uint8_t\s*\{([^}]*)\}" % name, text)
    if not m:
        raise CondError("enum class %s not found" % name)
    body = re.sub(r"//[^\n]*", "", m.group(1))
    members = [t.split("=")[0].strip() for t in body.split(",") if t.strip()]
    return [t for t in members if t not in ("Count", "None")]


class Atom:
    __slots__ = ("kind", "role", "neg", "obj", "n", "attr", "ref", "body")


class Cond:
    __slots__ = ("id", "index", "atoms", "note", "roles", "item", "amount", "body")


def load():
    atext = open(ATOM_H, encoding="utf-8").read()
    kind_list = enum_members(atext, "CondAtomKind")
    if RUNG_END not in kind_list:
        raise CondError("CondAtomKind has no %s boundary" % RUNG_END)
    cut = kind_list.index(RUNG_END)
    kinds = {k.lower(): (k, i < cut) for i, k in enumerate(kind_list) if k != RUNG_END}
    roles = {r.lower(): r for r in enum_members(atext, "CondRole")}
    m = re.search(r"kCondAtomsMax\s*=\s*(\d+)", atext)
    if not m:
        raise CondError("kCondAtomsMax not found in %s" % ATOM_H)
    max_atoms = int(m.group(1))
    rpg_text = open(RPG_H, encoding="utf-8").read()
    if re.search(r"enum\s+class\s+Attr[^}]*=\s*[1-9]", rpg_text):
        raise CondError("Attr in rpg.h carries an explicit non-zero value — numbering "
                        "by order breaks")
    attrs = {a.lower(): i for i, a in enumerate(enum_members(rpg_text, "Attr"))}
    with open(ITEMS_CSV, encoding="utf-8", newline="") as fh:
        item_id = {(r["id"] or "").strip(): i + 1 for i, r in enumerate(csv.DictReader(fh))}

    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != EXPECTED_COLS:
            raise CondError("columns %r, expected %r" % (reader.fieldnames, EXPECTED_COLS))
        rows = list(reader)
    if not rows:
        raise CondError("no rows")
    if len(rows) >= NO_COND:
        raise CondError("%d rows: CondId is u8 and 0x%X is kNoCond" % (len(rows), NO_COND))

    out, order = {}, []
    for i, r in enumerate(rows):
        cid = (r["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", cid):
            raise CondError("row %d: id %r is not snake_case ASCII" % (i, cid))
        if cid in out:
            raise CondError("row %d: duplicate id %r" % (i, cid))
        text = (r["atoms"] or "").strip()
        toks = [t.strip() for t in text.split("|")] if text else []
        if not toks:
            raise CondError("%s: a condition names at least one atom" % cid)
        if len(toks) > max_atoms:
            raise CondError("%s: %d atoms > %d" % (cid, len(toks), max_atoms))
        c = Cond()
        c.id, c.index, c.atoms, c.note = cid, i, [], (r["note"] or "").strip()
        for t in toks:
            neg = t.startswith("!")
            parts = t[1:].split(":") if neg else t.split(":")
            if len(parts) != 4:
                raise CondError("%s: atom %r is not kind:role:object:n" % (cid, t))
            kind, role, obj, n = (p.strip() for p in parts)
            if kind not in kinds:
                raise CondError("%s: atom kind %r not in CondAtomKind (%s)"
                                % (cid, kind, ", ".join(sorted(kinds))))
            if role not in roles:
                raise CondError("%s: role %r not in CondRole (%s)"
                                % (cid, role, ", ".join(sorted(roles))))
            a = Atom()
            a.kind, a.role, a.neg, a.obj = kinds[kind][0], roles[role], neg, obj
            a.body = kinds[kind][1]
            if n == "@n":
                if kind != "bag":
                    raise CondError("%s: @n is a bag threshold only, not %r" % (cid, kind))
                a.n = None
            else:
                try:
                    a.n = int(n)
                except ValueError:
                    raise CondError("%s: threshold %r is neither an integer nor @n"
                                    % (cid, n)) from None
            if kind == "bag":
                if a.n is not None and a.n < 1:
                    raise CondError("%s: bag threshold %d < 1 is always true" % (cid, a.n))
                if obj == "@item":
                    a.ref = "ObjectRef{ObjectKind::CtxItem, 0, 0, 0u}"
                elif obj in item_id:
                    a.ref = "ObjectRef{ObjectKind::Item, 0, 0, %du}" % item_id[obj]
                else:
                    raise CondError("%s: item %r is neither an id in data/items.csv nor "
                                    "@item" % (cid, obj))
                a.attr = 0
            elif kind == "attr":
                if obj not in attrs:
                    raise CondError("%s: attribute %r not in Attr of rpg.h (%s)"
                                    % (cid, obj, ", ".join(sorted(attrs))))
                if a.n < 1:
                    raise CondError("%s: attr threshold %d < 1 is always true" % (cid, a.n))
                if a.n > 255:
                    raise CondError("%s: attr threshold %d > 255 (u8 attribute) is always "
                                    "false" % (cid, a.n))
                a.ref = "ObjectRef{}"
                a.attr = attrs[obj]
            else:
                raise CondError("%s: atom kind %r has no object rule in the generator"
                                % (cid, kind))
            c.atoms.append(a)
        c.roles = {a.role for a in c.atoms}
        c.item = any(a.ref.startswith("ObjectRef{ObjectKind::CtxItem") for a in c.atoms)
        c.amount = any(a.n is None for a in c.atoms)
        c.body = all(a.body for a in c.atoms)
        out[cid] = c
        order.append(c)
    return out, order, max_atoms


class Reader:
    def __init__(self, name, roles=("Self",), item=False, amount=False, body=False):
        self.name, self.roles = name, frozenset(roles)
        self.item, self.amount, self.body = item, amount, body


PERK = Reader("a perk")
LOCK = Reader("a lock", item=True)
DIALOGUE = Reader("dialogue", roles=("Self", "Partner"))
HAND_OVER = Reader("the hand-over", item=True, amount=True)


def check(conds, cid, reader):
    """None — строку можно судить у этого читателя; иначе — текст отказа."""
    c = conds.get(cid)
    if c is None:
        return "%r is not an id in data/conditions.csv" % cid
    extra = sorted(c.roles - reader.roles)
    if extra:
        return ("%r asks the role %s — %s has no such body, the condition would never "
                "hold" % (cid, "/".join(r.lower() for r in extra), reader.name))
    if c.item and not reader.item:
        return ("%r asks @item — %s names no item, the condition would never hold"
                % (cid, reader.name))
    if c.amount and not reader.amount:
        return ("%r asks @n — %s names no amount, the condition would never hold"
                % (cid, reader.name))
    if reader.body and not c.body:
        return ("%r asks a question of the faction rung — %s is judged on the body rung"
                % (cid, reader.name))
    return None
