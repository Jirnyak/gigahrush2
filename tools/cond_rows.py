"""Разбор data/conditions.csv — одно ядро для генератора условий и для генераторов-читателей.

Атом пишется `[!]вид:роль:объект:n`. Вид и роль — перечислители `CondAtomKind` и
`CondRole` из src/game/condition_atom.h в нижнем регистре. У `deed` объект —
`глагол[/таблица:имя строки]` (адрес разбирает object_ref), роль `world` — любой субъект. Виды до `BodyRungEnd` —
вопросы ступени тел (их судит и читатель L7), после — ступени фракций. Читатель
(перк, замок, разговор, контекст эффекта) объявляет, что он даёт
условию: роли, предмет `@item`, «сколько» `@n`, ярус, суд каждый тик — и `check`
отказывает строке, которую он не сможет судить или не по карману тику. Второй копии
разбора нет: читатели не ищут подстрок.

Не генератор: глоб `tools/gen_*.py` его не берёт; tables_fresh копирует весь tools/.
"""

import csv
import os
import re

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "conditions.csv")
ATOM_H = os.path.join(REPO, "src", "game", "condition_atom.h")
RPG_H = os.path.join(REPO, "src", "game", "rpg.h")
PERKS_CSV = os.path.join(REPO, "data", "perks.csv")
VERBS_CSV = os.path.join(REPO, "data", "verbs.csv")
FACTION_H = os.path.join(REPO, "src", "game", "faction.h")
ROOM_H = os.path.join(REPO, "src", "game", "room.h")
OBJECT_REF_H = os.path.join(REPO, "src", "game", "object_ref.h")
ANOMALIES_CSV = os.path.join(REPO, "data", "anomalies.csv")
ANOMALY_MODES = ("called", "permanent")
ANOMALY_MODE_BASE = 32
MATERIALS_CSV = os.path.join(REPO, "data", "materials.csv")
PERSONAS_CSV = os.path.join(REPO, "data", "personas.csv")

EXPECTED_COLS = ["id", "atoms", "note"]
NO_COND = 0xFFFF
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


ITEMS = "items"
RECORDS = "personas"


def row_ids(path):
    with open(path, encoding="utf-8", newline="") as fh:
        return {(r["id"] or "").strip(): i for i, r in enumerate(csv.DictReader(fh))}


def row_tables():
    """{имя таблицы: (род и таблица литерала C++, {имя строки: номер строки с нуля})}.

    Таблица — член RowTable из object_ref.h, её файл — data/<член в snake_case>.csv; номер
    таблицы — номер члена. personas — не член: строка анкеты k — запись пула с хэндлом k.
    """
    out = {}
    for member in enum_members(open(OBJECT_REF_H, encoding="utf-8").read(), "RowTable"):
        name = re.sub(r"(?<=[a-z0-9])(?=[A-Z])", "_", member).lower()
        out[name] = ("ObjectKind::Row, RowTable::%s" % member,
                     row_ids(os.path.join(REPO, "data", name + ".csv")))
    out[RECORDS] = ("ObjectKind::Record, {}", row_ids(PERSONAS_CSV))
    return out


def object_ref(text, tables):
    """`таблица:имя строки` -> (литерал C++, имя таблицы, номер строки с нуля); иначе CondError."""
    table, colon, name = text.partition(":")
    if not colon or table not in tables:
        raise CondError("object %r is not <table>:<row> — tables: %s"
                        % (text, ", ".join(sorted(tables))))
    kind, rows = tables[table]
    if name not in rows:
        raise CondError("object %r: %r is not an id in data/%s.csv" % (text, name, table))
    return ("ObjectRef{%s, 0, %du}" % (kind, rows[name]), table, rows[name])


class Atom:
    __slots__ = ("kind", "role", "neg", "obj", "n", "attr", "ref", "body")


class Cond:
    __slots__ = ("id", "index", "atoms", "note", "roles", "item", "amount", "body", "rays")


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
    tables = row_tables()
    item_id = tables[ITEMS][-1]
    with open(PERKS_CSV, encoding="utf-8", newline="") as fh:
        perk_id = {(r["id"] or "").strip(): i for i, r in enumerate(csv.DictReader(fh))}
    with open(VERBS_CSV, encoding="utf-8", newline="") as fh:
        verb_rows = list(csv.DictReader(fh))
    verb_id = {(r["id"] or "").strip(): i for i, r in enumerate(verb_rows)}
    factions = {f.lower(): i for i, f in
                enumerate(enum_members(open(FACTION_H, encoding="utf-8").read(), "Faction"))}
    room_tags = {m.group(1).lower(): int(m.group(2)) for m in re.finditer(
        r"kRoomTag(\w+)\s*=\s*1u\s*<<\s*(\d+)", open(ROOM_H, encoding="utf-8").read())}
    with open(ANOMALIES_CSV, encoding="utf-8", newline="") as fh:
        phases = {(r["id"] or "").strip(): i for i, r in enumerate(csv.DictReader(fh))}
    if len(phases) > ANOMALY_MODE_BASE or set(phases) & set(ANOMALY_MODES):
        raise CondError("anomalies.csv: more than %d rows or a row named as a mode"
                        % ANOMALY_MODE_BASE)
    for k, mode in enumerate(ANOMALY_MODES):
        phases[mode] = ANOMALY_MODE_BASE + k
    with open(MATERIALS_CSV, encoding="utf-8", newline="") as fh:
        materials = {(r["name"] or "").strip(): int((r["id"] or "").strip())
                     for r in csv.DictReader(fh)}
    with open(PERSONAS_CSV, encoding="utf-8", newline="") as fh:
        personas = {(r["id"] or "").strip(): i for i, r in enumerate(csv.DictReader(fh))}
    if not room_tags or not phases or not factions:
        raise CondError("room tags, anomalies or factions not found in the sources")

    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != EXPECTED_COLS:
            raise CondError("columns %r, expected %r" % (reader.fieldnames, EXPECTED_COLS))
        rows = list(reader)
    if not rows:
        raise CondError("no rows")
    if len(rows) >= NO_COND:
        raise CondError("%d rows: CondId is u16 and 0x%X is kNoCond" % (len(rows), NO_COND))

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
            parts = [p.strip() for p in (t[1:] if neg else t).split(":")]
            if len(parts) < 4 or (len(parts) > 4 and parts[0] != "deed"):
                raise CondError("%s: atom %r is not kind:role:object:n" % (cid, t))
            kind, role, n = parts[0], parts[1], parts[-1]
            obj = ":".join(parts[2:-1])
            if kind not in kinds:
                raise CondError("%s: atom kind %r not in CondAtomKind (%s)"
                                % (cid, kind, ", ".join(sorted(kinds))))
            if role not in roles:
                raise CondError("%s: role %r not in CondRole (%s)"
                                % (cid, role, ", ".join(sorted(roles))))
            if (kind in WORLD_ONLY) != (role == "world") and kind not in ANY_SUBJECT:
                raise CondError(
                    "%s: %s is asked of %s — role %s; the world answers %s, any subject — %s"
                    % (cid, kind, "the floor" if kind in WORLD_ONLY else "a body",
                       "world" if kind in WORLD_ONLY else "self|partner",
                       ", ".join(sorted(WORLD_ONLY)), ", ".join(sorted(ANY_SUBJECT))))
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
                    a.ref = "ObjectRef{ObjectKind::CtxItem, {}, 0, 0u}"
                elif obj in item_id:
                    a.ref = object_ref(ITEMS + ":" + obj, tables)[0]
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
                a.ref, a.attr = "ObjectRef{}", 0
                rule = NAMED.get(kind)
                if rule is None:
                    raise CondError("%s: atom kind %r has no object rule in the generator"
                                    % (cid, kind))
                names, n_lo, n_hi, what = rule(item_id, perk_id, verb_id,
                                               factions, room_tags, phases, materials,
                                               personas)
                if names is None:
                    if obj:
                        raise CondError("%s: %s takes no object, got %r" % (cid, kind, obj))
                elif kind == "worn":
                    if obj not in names:
                        raise CondError("%s: worn %r is not an id in data/items.csv"
                                        % (cid, obj))
                    a.ref = object_ref(ITEMS + ":" + obj, tables)[0]
                elif kind == "deed":
                    verb, slash, what = obj.partition("/")
                    if verb not in names:
                        raise CondError("%s: deed verb %r is not an id in data/verbs.csv"
                                        % (cid, verb))
                    a.attr = names[verb]
                    if slash:
                        try:
                            a.ref = object_ref(what, tables)[0]
                        except CondError as e:
                            raise CondError("%s: deed %s" % (cid, e)) from None
                else:
                    if obj not in names:
                        raise CondError("%s: %s %r is not %s (%s)" % (
                            cid, kind, obj, what, ", ".join(sorted(names)) if
                            len(names) < 24 else "see the table"))
                    if names[obj] > 0xFFFF:
                        raise CondError("%s: %s %r has index %d > 65535 (u16 argument)"
                                        % (cid, kind, obj, names[obj]))
                    a.attr = names[obj]
                if a.n is None or not (n_lo <= a.n <= n_hi):
                    raise CondError("%s: %s threshold %r outside [%d, %d]"
                                    % (cid, kind, a.n, n_lo, n_hi))
                if kind == "relation" and role == "self":
                    raise CondError("%s: relation of self to self is always the diagonal — "
                                    "name the other role" % cid)
            c.atoms.append(a)
        c.roles = {a.role for a in c.atoms}
        c.item = any(a.obj == "@item" for a in c.atoms)
        c.amount = any(a.n is None for a in c.atoms)
        c.body = all(a.body for a in c.atoms)
        c.rays = any(a.kind == kinds["light"][0] for a in c.atoms)
        out[cid] = c
        order.append(c)
    return out, order, max_atoms


WORLD_ONLY = frozenset({"chroniclefloor"})
ANY_SUBJECT = frozenset({"deed"})

NAMED = {
    "level": lambda it, pk, vb, fa, rt, ph, mt, pe: (None, 1, 255, ""),
    "perk": lambda it, pk, vb, fa, rt, ph, mt, pe: (pk, 1, 1, "an id in data/perks.csv"),
    "worn": lambda it, pk, vb, fa, rt, ph, mt, pe: (it, 1, 3, "an id in data/items.csv"),
    "faction": lambda it, pk, vb, fa, rt, ph, mt, pe: (fa, 1, 1, "a Faction of faction.h"),
    "room": lambda it, pk, vb, fa, rt, ph, mt, pe: (rt, 1, 1, "a kRoomTag of room.h"),
    "offers": lambda it, pk, vb, fa, rt, ph, mt, pe: (vb, 1, 1, "an id in data/verbs.csv"),
    "anomaly": lambda it, pk, vb, fa, rt, ph, mt, pe: (
        ph, 1, 1, "an id in data/anomalies.csv or a mode (called, permanent)"),
    "medium": lambda it, pk, vb, fa, rt, ph, mt, pe: (
        mt, 1, 3, "a name in data/materials.csv"),
    "light": lambda it, pk, vb, fa, rt, ph, mt, pe: (None, 1, 2**31 - 2, ""),
    "persona": lambda it, pk, vb, fa, rt, ph, mt, pe: (
        pe, 1, 1, "an id in data/personas.csv"),
    "relation": lambda it, pk, vb, fa, rt, ph, mt, pe: (None, -128, 127, ""),
    "deed": lambda it, pk, vb, fa, rt, ph, mt, pe: (
        vb, 1, 4096, "an id in data/verbs.csv"),
    "chroniclefloor": lambda it, pk, vb, fa, rt, ph, mt, pe: (
        vb, 1, 4096, "an id in data/verbs.csv"),
}


class Reader:
    def __init__(self, name, roles=("Self",), item=False, amount=False, body=False,
                 tick=False):
        self.name, self.roles = name, frozenset(roles)
        self.item, self.amount, self.body, self.tick = item, amount, body, tick


PERK = Reader("a perk")
LOCK = Reader("a lock", item=True)
DIALOGUE = Reader("dialogue", roles=("Self", "Partner"))
EFFECT = Reader("an effect", body=True, tick=True)
TRIGGER = Reader("a trigger", roles=())


def check(conds, cid, reader):
    """None — строку можно судить у этого читателя; иначе — текст отказа."""
    c = conds.get(cid)
    if c is None:
        return "%r is not an id in data/conditions.csv" % cid
    extra = sorted(c.roles - reader.roles - {"World"})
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
    if reader.tick and c.rays:
        return ("%r asks light — a ray from every lamp of the body's light cell; %s is "
                "judged every tick, and the tick is sacred" % (cid, reader.name))
    return None
