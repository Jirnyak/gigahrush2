import collections
import os
import re
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src")
EXT = (".h", ".cpp", ".inl", ".inc")
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"([^"]+)"', re.M)
DOOR = re.compile(r"`([A-Za-z_][A-Za-z_0-9:~]*)@src/([^`\s]+)`")
RUNG_LINE = re.compile(r"^([A-Za-z0-9_/]+)[ \t]+(L[0-8]|T|B|K|P|M|S)([ \t]|$)")
DIR_ORDER = ["core", "world", "ecs", "sim", "game", "audio", "input", "render", "app"]
DIR_RANK = {"core": 0, "world": 1, "ecs": 2, "sim": 3, "game": 4,
            "audio": 5, "input": 5, "render": 5, "app": 6}
RUNG_ORDER = ["T", "B", "K", "L0", "L1", "L2", "L3", "L4", "L5", "L6", "L7", "L8", "P", "M", "S"]
RUNG_NAME = {
    "T": "таблица", "B": "шина", "K": "анкета", "L0": "каркас", "L1": "материя",
    "L2": "поля", "L3": "якорь и физика", "L4": "пропы", "L5": "навесы", "L6": "зоны",
    "L7": "тела", "L8": "фракции", "P": "макропоп", "M": "сборщик", "S": "оболочка",
}
DOOR_DOCS = ["CANON.md", "AGENTS.md", "markoaudit/plans/core-closure.md",
             "markoaudit/plans/module-language.md", "markoaudit/plans/ladder.md",
             "markoaudit/plans/effects.md", "markoaudit/plans/shooter.md",
             "markoaudit/plans/items-as-props.md"]


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


def load_files():
    files = {}
    for root, _, names in os.walk(SRC):
        for name in names:
            if name.endswith(EXT):
                full = os.path.join(root, name)
                files[os.path.relpath(full, SRC).replace(os.sep, "/")] = read(full)
    return files


def file_graph(files):
    graph = {rel: set() for rel in files}
    for rel, text in files.items():
        for m in INCLUDE.finditer(text):
            if m.group(1) in files and m.group(1) != rel:
                graph[rel].add(m.group(1))
    return graph


def rungs():
    out = {}
    for line in read(os.path.join(ROOT, "tools", "ladder_rungs.txt")).splitlines():
        m = RUNG_LINE.match(line.strip())
        if m:
            out[m.group(1)] = m.group(2)
    return out


def node_of(rel):
    top = rel.split("/", 1)[0]
    if top == "game":
        return os.path.splitext(rel)[0]
    return top


def class_of(node, rung_of):
    if node.startswith("game/"):
        mod = node[5:]
        if mod.startswith("floors/"):
            return "M"
        return rung_of.get(mod, "?")
    return node


def sccs(nodes, graph):
    index, low, stack, on, out, counter = {}, {}, [], set(), [], [0]

    def visit(v):
        index[v] = low[v] = counter[0]
        counter[0] += 1
        stack.append(v)
        on.add(v)
        for w in sorted(graph[v]):
            if w not in index:
                visit(w)
                low[v] = min(low[v], low[w])
            elif w in on:
                low[v] = min(low[v], index[w])
        if low[v] == index[v]:
            comp = []
            while True:
                w = stack.pop()
                on.discard(w)
                comp.append(w)
                if w == v:
                    break
            out.append(sorted(comp))

    sys.setrecursionlimit(20000)
    for v in sorted(nodes):
        if v not in index:
            visit(v)
    return out


def condense(graph):
    comps = sccs(list(graph), graph)
    rep = {}
    for comp in comps:
        for v in comp:
            rep[v] = comp[0]
    cg = {c[0]: set() for c in comps}
    for a, bs in graph.items():
        for b in bs:
            if rep[a] != rep[b]:
                cg[rep[a]].add(rep[b])
    return cg, rep, [c for c in comps if len(c) > 1]


def depth_of(graph):
    cg, rep, _ = condense(graph)
    memo = {}

    def depth(v):
        if v not in memo:
            memo[v] = 1 + max((depth(w) for w in cg[v]), default=-1)
        return memo[v]
    return {v: depth(rep[v]) for v in graph}


def closure(graph):
    cg, rep, _ = condense(graph)
    memo = {}

    def down(v):
        if v not in memo:
            acc = set()
            for w in cg[v]:
                acc.add(w)
                acc |= down(w)
            memo[v] = acc
        return memo[v]
    members = collections.defaultdict(set)
    for v in graph:
        members[rep[v]].add(v)
    out = {}
    for v in graph:
        reach = set()
        for c in down(rep[v]):
            reach |= members[c]
        reach |= members[rep[v]] - {v} if len(members[rep[v]]) > 1 else set()
        out[v] = reach
    return out


def reduce(graph):
    cg, rep, _ = condense(graph)
    below = closure(cg)
    out = {}
    for v, ws in graph.items():
        ext = {w for w in ws if rep[w] != rep[v]}
        out[v] = {w for w in ext
                  if not any(rep[w] in below[rep[u]] for u in ext if rep[u] != rep[w])}
    return out


def allowed(a, b):
    if a in ("M", "S") or b in ("T", "B", "K", "L0"):
        return True
    if a.startswith("L") and b.startswith("L"):
        return int(b[1]) <= int(a[1])
    if a.startswith("L") and b == "P":
        return int(a[1]) >= 7
    return a == "P" and b == "P"


def is_up(a, b, rung_of):
    if a.startswith("game/") and b.startswith("game/"):
        ca, cb = class_of(a, rung_of), class_of(b, rung_of)
        return "?" not in (ca, cb) and not allowed(ca, cb)
    ra = DIR_RANK.get(a.split("/", 1)[0], -1)
    rb = DIR_RANK.get(b.split("/", 1)[0], -1)
    return rb > ra or (rb == ra and a.split("/", 1)[0] != b.split("/", 1)[0])


def module_graph(files, graph):
    mg = collections.defaultdict(set)
    for rel in files:
        mg[node_of(rel)]
    for a, bs in graph.items():
        for b in bs:
            na, nb = node_of(a), node_of(b)
            if na != nb:
                mg[na].add(nb)
    return dict(mg)


def stem_graph(files, graph):
    sg = collections.defaultdict(set)
    for rel in files:
        sg[os.path.splitext(rel)[0]]
    for a, bs in graph.items():
        for b in bs:
            sa, sb = os.path.splitext(a)[0], os.path.splitext(b)[0]
            if sa != sb:
                sg[sa].add(sb)
    return dict(sg)


def heading_label(doc, line):
    text = line.lstrip("#").strip()
    m = re.match(r"^(S\d+(?:\.\d+)?)\b", text)
    if doc == "CANON.md" and m:
        return "CANON " + m.group(1)
    m = re.match(r"^(Б\d+|З\d+[а-я]?|Д\d+[а-я]?|П\d+[а-я]?|Ш\d+)\b", text)
    short = os.path.splitext(os.path.basename(doc))[0]
    if m:
        return "%s %s" % (short, m.group(1))
    return "%s «%s»" % (short, re.split(r":| — |\(", text)[0].strip()[:40])


def law_doors(files):
    doors = collections.defaultdict(list)
    for doc in DOOR_DOCS:
        path = os.path.join(ROOT, doc)
        if not os.path.exists(path):
            continue
        label = os.path.splitext(os.path.basename(doc))[0]
        for line in read(path).splitlines():
            if line.startswith("#"):
                label = heading_label(doc, line)
                continue
            for d in DOOR.finditer(line):
                sym, rel = d.group(1), d.group(2)
                entry = (sym, label)
                if entry not in doors[rel]:
                    doors[rel].append(entry)
    return doors


def door_alive(sym, rel, files):
    text = files.get(rel)
    if text is None:
        return False
    return re.search(r"(^|[^A-Za-z0-9_])%s([^A-Za-z0-9_]|$)" % re.escape(sym.split("::")[-1]), text) is not None


def door_text(entries, rel, files):
    parts = []
    for sym, where in entries:
        mark = "" if door_alive(sym, rel, files) else " ✗нет в файле"
        parts.append("%s (%s)%s" % (sym, where, mark))
    return "; ".join(parts)


def sort_key(node, rung_of):
    cls = class_of(node, rung_of)
    if node.startswith("game/"):
        return (DIR_ORDER.index("game"), RUNG_ORDER.index(cls) if cls in RUNG_ORDER else 99, node)
    return (DIR_ORDER.index(node) if node in DIR_ORDER else 99, 0, node)


def show(node):
    return node[5:] if node.startswith("game/") else node + "/"


def overview(files, graph, rung_of, doors):
    mg = module_graph(files, graph)
    red = reduce(mg)
    depth = depth_of(mg)
    users = collections.Counter(b for bs in mg.values() for b in bs)
    _, rep, mod_cycles = condense(mg)
    cyc_id = {}
    for i, comp in enumerate(mod_cycles, 1):
        for v in comp:
            cyc_id[v] = i
    file_cycles = [c for c in sccs(list(graph), graph) if len(c) > 1]
    hgraph = {r: {b for b in bs if b.endswith(".h")} for r, bs in graph.items() if r.endswith(".h")}
    header_cycles = [c for c in sccs(list(hgraph), hgraph) if len(c) > 1]
    sg = stem_graph(files, graph)
    stem_cycles = [c for c in condense(sg)[2] if not all(s.startswith("game/") for s in c)]
    n_doors = sum(len(v) for v in doors.values())
    dead_doors = sum(1 for rel, es in doors.items() for s, _ in es if not door_alive(s, rel, files))
    print("Карта кода: граф включений src/ — файлов %d, связей %d; узлов %d (модули src/game "
          "по манифесту tools/ladder_rungs.txt, прочее — каталогом); циклов между файлами %d, "
          "между заголовками %d, членов цикла модулей %d; дверей в законах %d (мёртвых %d). "
          "Выведена из кода, нигде не хранится."
          % (len(files), sum(len(v) for v in graph.values()), len(mg), len(file_cycles),
             len(header_cycles), sum(len(c) for c in mod_cycles), n_doors, dead_doors))
    ups = sorted((a, b) for a, bs in mg.items() for b in bs if is_up(a, b, rung_of))
    print("Включений вверх по ступеням %d (пары модулей; гейт ladder судит пары «файл модуль»)." % len(ups))
    print("Строка: [объявленная ступень | выводимая глубина] узел — файлов, включают; ⇄N — "
          "член цикла N (+k — его рёбер внутри цикла); → прямые зависимости вне цикла после "
          "транзитивного сокращения; ↑ — включение вверх.")
    groups = collections.defaultdict(list)
    for node in mg:
        groups[class_of(node, rung_of) if node.startswith("game/") else "dir:" + node].append(node)
    order = ["dir:" + d for d in DIR_ORDER[:4]] + RUNG_ORDER + ["?"] + ["dir:" + d for d in DIR_ORDER[5:]]
    for key in order:
        if key not in groups:
            continue
        if key.startswith("dir:"):
            print("\nкаталог src/%s (ранг стены %d)" % (key[4:], DIR_RANK[key[4:]]))
        else:
            print("\n%s — %s" % (key, RUNG_NAME.get(key, "без ступени")))
        for node in sorted(groups[key], key=lambda n: sort_key(n, rung_of)):
            nfiles = sum(1 for r in files if node_of(r) == node)
            tag = ""
            if node in cyc_id:
                inner = sum(1 for w in mg[node] if rep[w] == rep[node])
                tag = " ⇄%d+%d" % (cyc_id[node], inner)
            deps = ", ".join(show(d) + ("↑" if is_up(node, d, rung_of) else "")
                             for d in sorted(red[node] | {u for u in mg[node] if is_up(node, u, rung_of)},
                                             key=lambda d: sort_key(d, rung_of))) or "—"
            cls = class_of(node, rung_of) if node.startswith("game/") else str(DIR_RANK.get(node, "?"))
            print("  [%s|%d] %s%s — файлов %d, включают %d → %s"
                  % (cls, depth[node], show(node), tag, nfiles, users[node], deps))
    if mod_cycles:
        print("\nЦиклы модулей src/game (снимает только порядок внутри ступени, S33 п.2):")
        for i, comp in enumerate(mod_cycles, 1):
            print("  ⇄%d (%d): %s" % (i, len(comp), ", ".join(show(c) for c in comp)))
    if stem_cycles:
        print("\nЦиклы модулей вне src/game (пара .h/.cpp — один модуль):")
        for comp in stem_cycles:
            print("  " + " ⇄ ".join(comp))
    if header_cycles:
        print("\nЦиклы между заголовками:")
        for comp in header_cycles:
            print("  " + " ⇄ ".join(comp))
    print("\nДальше: tools/code_map.py <модуль src/game | каталог | файл> | --doors")


def cone(target, files, graph, rung_of, doors):
    mg = module_graph(files, graph)
    node = target if target in mg else ("game/" + target if "game/" + target in mg else None)
    if node is None and target in files:
        node = node_of(target)
    if node is None:
        print("нет такого модуля, каталога или файла под src/: " + target)
        return 1
    below = closure(mg)
    depth = depth_of(mg)
    rev = {n: set() for n in mg}
    for a, bs in mg.items():
        for b in bs:
            rev[b].add(a)
    above = closure(rev)
    cls = class_of(node, rung_of) if node.startswith("game/") else "стена %d" % DIR_RANK.get(node, -1)
    rels = sorted(r for r in files if node_of(r) == node)
    print("%s — ступень %s (%s), выводимая глубина %d; файлы: %s"
          % (show(node), cls, RUNG_NAME.get(cls, "каталог"), depth[node], ", ".join(rels)))
    print("вниз: прямых %d, всего %d" % (len(mg[node]), len(below[node])))
    for dep in sorted(mg[node], key=lambda d: (-depth[d], d)):
        print("  [%s|%d] %s%s" % (class_of(dep, rung_of) if dep.startswith("game/") else dep, depth[dep],
                                show(dep), " ↑ВВЕРХ" if is_up(node, dep, rung_of) else ""))
    print("вверх: прямых %d, всего %d" % (len(rev[node]), len(above[node])))
    for user in sorted(rev[node], key=lambda u: (depth[u], u)):
        print("  [%s|%d] %s" % (class_of(user, rung_of) if user.startswith("game/") else user, depth[user], show(user)))
    for rel in rels:
        if rel in doors:
            print("двери %s: %s" % (rel, door_text(doors[rel], rel, files)))
    return 0


def all_doors(doors, files):
    for rel in sorted(doors):
        print(rel + ("" if rel in files else " ✗файла нет"))
        for sym, where in doors[rel]:
            mark = "" if door_alive(sym, rel, files) else " ✗нет в файле"
            print("  %s — %s%s" % (sym, where, mark))


def main():
    files = load_files()
    graph = file_graph(files)
    rung_of = rungs()
    doors = law_doors(files)
    arg = sys.argv[1] if len(sys.argv) > 1 else ""
    if arg.startswith("src/"):
        arg = arg[4:]
    arg = arg.rstrip("/")
    if not arg:
        overview(files, graph, rung_of, doors)
        return 0
    if arg == "--doors":
        all_doors(doors, files)
        return 0
    return cone(arg, files, graph, rung_of, doors)


if __name__ == "__main__":
    sys.exit(main())
