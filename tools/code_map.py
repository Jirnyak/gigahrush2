import collections
import csv
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "src")
EXT = (".h", ".cpp", ".inl", ".inc")
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"([^"]+)"', re.M)
DOOR = re.compile(r"`([A-Za-z_][A-Za-z_0-9:~]*)@src/([^`\s]+)`")
RUNG_LINE = re.compile(r"^([A-Za-z0-9_/]+)[ \t]+(L[0-8]|T|B|K|P|M|S)([ \t]|$)")
SYSTEM_LINE = re.compile(r"^([A-Za-z0-9_/]+)[ \t]+(?:L[0-8]|[TBKPMS-])[ \t]+(\d+(?:/\d+)?|-)[ \t]+(этаж|башня|клиент|контент|прибор)([ \t]|$)")
# Система чертежа — строка таблицы `| 12 | **Анкета** |` либо подзаголовок `### Система 12. Анкета`.
SYSTEM_ROW = re.compile(r"^(?:\| (\d+) \| \*\*(.+?)\*\*|#{2,6} Система (\d+)[.:—– \t]+(.+?)[ \t]*$)", re.M)
WORD_LINE = re.compile(r"^([A-Za-z_]\w*)(?:[ \t]|$)")
DIR_ORDER = ["core", "world", "ecs", "sim", "game", "audio", "input", "render", "app"]
DIR_RANK = {"core": 0, "world": 1, "ecs": 2, "sim": 3, "game": 4,
            "audio": 5, "input": 5, "render": 5, "app": 6}
RUNG_ORDER = ["T", "B", "K", "L0", "L1", "L2", "L3", "L4", "L5", "L6", "L7", "L8", "P", "M", "S"]
RUNG_NAME = {
    "T": "таблица", "B": "шина", "K": "анкета", "L0": "каркас", "L1": "материя",
    "L2": "поля", "L3": "якорь и физика", "L4": "пропы", "L5": "навесы", "L6": "зоны",
    "L7": "тела", "L8": "фракции", "P": "макропоп", "M": "сборщик", "S": "оболочка",
}
RAW_CALL = re.compile(r"(?:\.|->)\s*(?:template\s+)?([A-Za-z_]\w*)\s*(?:<[^;(){}]{0,80}?>)?\s*\(")
REG_CALL = re.compile(r"(?:\.|->)\s*(?:template\s+)?(emplace_or_replace|get_or_emplace|emplace|replace|patch|remove|erase|insert|try_get|get|view|group|all_of|any_of)\s*<")
REG_SHAPE = {"emplace", "emplace_or_replace", "get_or_emplace", "replace", "patch", "remove", "erase", "insert"}
REG_REACH = {"get", "try_get", "view", "group"}
STD_CALLS = {"size", "push_back", "empty", "begin", "end", "data", "clear", "reserve", "resize",
             "emplace_back", "back", "front", "count", "find", "insert", "erase", "pop_back", "fill",
             "assign", "at", "swap", "test", "set", "reset", "any", "none", "all", "flip", "c_str",
             "length", "substr", "append", "rbegin", "rend"}
CPP_WORDS = {"if", "for", "while", "switch", "return"}
CLASS_HEAD = re.compile(r"\b(class|struct)\s+(?:alignas\s*\([^)]*\)\s*)?([A-Za-z_]\w*)(?:\s+final)?\s*(?::[^;{}()]*)?\{")
NAMESPACE = re.compile(r"\bnamespace\s+([A-Za-z_][\w:]*)\s*\{")
WORD = re.compile(r"[A-Za-z_]\w*")
MODULE_DIRS = ("game/floors/", "game/anomalies/", "game/programs/", "game/brains/")
# Стыки (BASIS, раздел 1): клиенту открыты заголовки стыков «вид» и «ввод»; src/core — общий язык, не мир.
CLIENT_DIRS = ("render/", "app/", "audio/", "input/")
JOINT_HEADERS = {"game/player_command.h"}
MODULE_FOLDERS = ("game/floors/", "game/anomalies/")
DOOR_DOCS = ["CANON.md", "AGENTS.md", "history/markoaudit/plans/basis-cut-2026-12-17.md",
             "history/markoaudit/plans/module-language.md", "plans/ladder.md",
             "history/markoaudit/plans/effects.md", "history/markoaudit/plans/shooter.md",
             "history/markoaudit/plans/items-as-props.md"]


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


def systems():
    """Модуль -> (номер системы чертежа или «-», слой); имена систем — строки таблиц BASIS.md."""
    out = {}
    for line in read(os.path.join(ROOT, "tools", "ladder_rungs.txt")).splitlines():
        m = SYSTEM_LINE.match(line)
        if m:
            out[m.group(1)] = (m.group(2), m.group(3))
    return out, {a or c: b or d for a, b, c, d in SYSTEM_ROW.findall(read(os.path.join(ROOT, "BASIS.md")))}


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
    print("\nДальше: tools/code_map.py <модуль src/game | каталог | файл> | --doors | --words | --systems <сборка>")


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


def bare(text):
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    return re.sub(r'"(?:\\.|[^"\\])*"', '""', text)


def unit_of(rel):
    node = node_of(rel)
    if node.startswith(MODULE_FOLDERS) and node.count("/") >= 3:
        return "/".join(node.split("/")[:3])
    if node.startswith("game/"):
        return node
    return os.path.splitext(rel)[0]


def window_board(files):
    mods = sorted({rel.split("/")[2] for rel in files if rel.startswith("game/floors/")})
    heads = collections.defaultdict(set)
    calls = collections.defaultdict(set)
    total = collections.Counter()
    for rel, text in files.items():
        if not rel.startswith("game/floors/"):
            continue
        mod = rel.split("/")[2]
        for m in INCLUDE.finditer(text):
            if not m.group(1).startswith("game/floors/"):
                heads[m.group(1)].add(mod)
        for m in RAW_CALL.finditer(bare(text)):
            if m.group(1) not in STD_CALLS and m.group(1) not in CPP_WORDS:
                calls[m.group(1)].add(mod)
                total[m.group(1)] += 1
    print("ОКНО МОДУЛЯ ЭТАЖА — модулей %d. Что тело модуля включает и зовёт мимо game/floor_window.h:" % len(mods))
    outside = sorted(h for h in heads if h != "game/floor_window.h")
    print("  заголовков вне окна %d: %s" % (len(outside), ", ".join(
        "%s×%d" % (h, len(heads[h])) for h in outside)))
    raw = [n for n in total if len(calls[n]) * 2 >= len(mods)]
    print("  методов через . и -> у половины модулей и больше — %d (имя×вызовов): %s" % (
        len(raw), ", ".join("%s×%d" % (n, total[n]) for n in sorted(raw, key=lambda n: -total[n]))))


def column_writers(files):
    writers = collections.defaultdict(set)
    for rel, text in files.items():
        unit = unit_of(rel)
        text = bare(text)
        for m in REG_CALL.finditer(text):
            i = m.end()
            depth = 1
            while i < len(text) and depth and text[i] not in ";{}":
                depth += (text[i] == "<") - (text[i] == ">")
                i += 1
            if depth or not text[i:i + 8].lstrip().startswith("("):
                continue
            part = ""
            level = 0
            parts = []
            for ch in text[m.end():i - 1]:
                level += (ch in "<(") - (ch in ">)")
                if ch == "," and not level:
                    parts.append(part)
                    part = ""
                else:
                    part += ch
            parts.append(part)
            for part in parts:
                part = part.strip()
                name = part.replace("const ", "").strip().split("::")[-1]
                if not re.fullmatch(r"[A-Z]\w*", name):
                    continue
                if m.group(1) in REG_SHAPE or (m.group(1) in REG_REACH and not part.startswith("const ")):
                    writers[name].add(unit)
                else:
                    writers.setdefault(name, set())
    return writers


def writer_board(files, quiet=False):
    """Писатель столбца — сторона (система чертежа), а не файл: разрез модуля внутри системы числа не меняет."""
    side = system_map(files)[5]
    writers = {name: {side(u) for u in units} for name, units in column_writers(files).items()}
    pairs = sum(len(w) for w in writers.values())
    excess = sum(max(0, len(w) - 1) for w in writers.values())
    single = sum(1 for w in writers.values() if len(w) <= 1)
    if quiet:
        return excess, len(writers)
    print("ХОЗЯИН СОСТОЯНИЯ — типов в обращениях к реестру %d, с одним писателем %d; пар «тип — система с изменяемым доступом» %d, избыток над одним хозяином %d." % (
        len(writers), single, pairs, excess))
    top = sorted(writers, key=lambda n: (-len(writers[n]), n))[:12]
    print("  больше всех писателей: " + ", ".join("%s×%d" % (n, len(writers[n])) for n in top))
    return excess, len(writers)


def symbols(obj, flags):
    out = subprocess.run(["nm"] + flags + [obj], capture_output=True, text=True).stdout
    return [line for line in out.splitlines() if line.strip()]


def class_index(files):
    classes, spaces = collections.defaultdict(list), set()
    for rel, text in files.items():
        text = re.sub(r"'(?:\\.|[^'\\\n])'", "' '", bare(text))
        for m in NAMESPACE.finditer(text):
            spaces.update(m.group(1).split("::"))
        for m in CLASS_HEAD.finditer(text):
            if not re.search(r"\benum\s*$", text[max(0, m.start() - 20):m.start()]):
                classes[m.group(2)].append((rel, text, m.end(), m.group(1)))
    return classes, spaces


def member_access(text, start, kind):
    access = "private" if kind == "class" else "public"
    out = collections.defaultdict(set)
    depth, paren, stmt, i, n = 1, 0, start, start, len(text)
    while i < n and depth:
        ch = text[i]
        word = WORD.match(text, i) if depth == 1 and not paren else None
        if ch in "{}":
            depth += 1 if ch == "{" else -1
            stmt = i + 1
        elif ch in "()":
            paren += 1 if ch == "(" else -1
        elif ch == ";" and depth == 1 and not paren:
            stmt = i + 1
        elif word and not (text[i - 1].isalnum() or text[i - 1] in "_~"):
            j = word.end()
            while j < n and text[j].isspace():
                j += 1
            if word.group(0) in ("public", "private", "protected") and text[j:j + 1] == ":" and text[j:j + 2] != "::":
                access = word.group(0)
                stmt = i = j + 1
                continue
            if text[j:j + 1] == "(":
                out[word.group(0)].add("public" if re.search(r"\bfriend\b", text[stmt:i]) else access)
            i = word.end()
            continue
        i += 1
    return out


def scope_split(head):
    parts, depth, cur, j = [], 0, "", 0
    while j < len(head):
        if not depth and head.startswith("::", j):
            parts.append(cur)
            cur, j = "", j + 2
            continue
        depth += (head[j] == "<") - (head[j] == ">")
        cur, j = cur + head[j], j + 1
    return parts + [cur]


def member_kind(plain, src, classes, spaces, cache):
    op = re.search(r"(?:^|::)operator\b", plain)
    if op:
        return "plain" if scope_split(plain[:op.start()])[-1] in spaces else "unparsed"
    depth = 0
    for i, ch in enumerate(plain):
        depth += (ch == "<") - (ch == ">")
        if ch == "(" and not depth:
            break
    else:
        return "plain"
    parts = scope_split(plain[:i])
    if len(parts) < 2 or parts[-2] in spaces:
        return "plain"
    owner, name = parts[-2].split("<")[0], parts[-1]
    if name in (owner, "~" + owner):
        return "ctor"
    found = classes.get(owner, [])
    near = [c for c in found if os.path.splitext(c[0])[0] == os.path.splitext(src)[0]]
    pick = near if len(near) == 1 else found if len(found) == 1 else []
    if "<" in parts[-2] or not pick:
        return "unparsed"
    rel, text, start, kind = pick[0]
    if (rel, start) not in cache:
        cache[(rel, start)] = member_access(text, start, kind)
    access = cache[(rel, start)].get(name)
    if not access:
        return "unparsed"
    return "private" if access <= {"private", "protected"} else "public"


# Объект LTO (биткод) зовёт всё изменяемое «LTO,DATA»; родной объект Mach-O делит по секциям, а переменную
# потока называет в __thread_vars (её начальное значение `$tlv$init` и метки `ltmpN` — не переменные).
DATA_SECTION = re.compile(r"\((?:LTO,(?:DATA|BSS|COMMON)|__DATA,__(?:data|bss|common|thread_vars))\)")
DATA_NOISE = re.compile(r"^ltmp\d+$|\$tlv\$init$")
LIB_DATA = ("entt::", "std::", "guard variable for ", "typeinfo ", "vtable ", "thread-local ")


def state_board(core, files):
    """Изменяемые данные ядра по объектным файлам (закон «глобального состояния нет»).

    Линкер называет всякую не-const переменную со статическим временем жизни, как бы её ни записали:
    `g_x`, `static T x` в функции, `thread_local` с `static` и без. Род судит текст файла-хозяина:
    объявлена с `thread_local` — рабочий список потока (scratch), иначе состояние (state). Не нашёл
    объявления — состояние. Библиотечная машинерия (entt, std, сторожа инициализации) в счёт не идёт.
    Возвращает (state, scratch, в телах модулей, строки) либо None, когда разбор ослеп.
    """
    seen, owners = 0, {}
    for obj, src in core:
        for line in symbols(obj, ["-m"]):
            if DATA_SECTION.search(line) and not DATA_NOISE.search(line.split()[-1]):
                seen += 1
                owners.setdefault((line.split()[-1], src[4:] if "non-external" in line else ""), src[4:])
    if seen < 64:
        return None
    syms = sorted({sym for sym, _ in owners})
    plain = dict(zip(syms, subprocess.run(["c++filt"], input="\n".join(syms), capture_output=True,
                                          text=True).stdout.splitlines()))
    state = scratch = modules = 0
    rows = []
    for (sym, _), rel in sorted(owners.items(), key=lambda kv: (kv[1], kv[0][0])):
        name = plain[sym]
        if name.startswith(LIB_DATA):
            continue
        var = name.rsplit("::", 1)[-1]
        local = re.search(r"\bthread_local\b[^;{}()]*\b%s\b" % re.escape(var), bare(files.get(rel, "")))
        if rel.startswith(MODULE_DIRS):
            kind = "модуль"
            modules += 1
        elif local:
            kind = "scratch"
            scratch += 1
        else:
            kind = "state"
            state += 1
        rows.append((kind, rel, name.replace("giga::", "").replace("game::", "").replace("(anonymous namespace)::", "")))
    return state, scratch, modules, rows


def link_board(files, rung_of, build=None, quiet=False):
    if build == "-":
        return {"link": "off"}
    base = os.path.join(build or os.path.join(ROOT, "build"), "CMakeFiles")
    if shutil.which("nm") is None or shutil.which("c++filt") is None:
        return {"link": "off-nm"}
    groups = collections.defaultdict(list)
    for target in sorted(os.listdir(base)) if os.path.isdir(base) else []:
        root = os.path.join(base, target)
        for cur, _, names in os.walk(root):
            for name in names:
                rel = os.path.relpath(os.path.join(cur, name), root).replace(os.sep, "/")
                if name.endswith(".o") and os.path.exists(os.path.join(ROOT, rel[:-2])):
                    groups[target].append((os.path.join(cur, name), rel[:-2]))
    core = groups.get("giga_core.dir", []) + groups.get("giga_game.dir", [])
    if not core:
        if not quiet:
            print("ДВЕРИ — объектных файлов сборки нет (build/CMakeFiles/giga_game.dir): собери и повтори.")
        return {"link": "off-objects"}
    above = [o for t, objs in groups.items() for o in objs
             if t in ("giga_audio.dir", "gigahrush2.dir")]
    tests = [o for t, objs in groups.items() for o in objs
             if t.endswith(("_test.dir", "_bench.dir"))]
    home, origin = {}, {}
    for obj, src in core:
        for line in symbols(obj, ["-gUm"]):
            if "weak" not in line:
                home.setdefault(line.split()[-1], unit_of(src[4:]))
                origin.setdefault(line.split()[-1], src[4:])
    game_use = collections.defaultdict(set)
    test_use = set()
    for obj, src in core + above:
        for line in symbols(obj, ["-gu"]):
            game_use[line.split()[-1]].add(unit_of(src[4:]))
    for obj, _ in tests:
        test_use.update(line.split()[-1] for line in symbols(obj, ["-gu"]))
    names = sorted(home)
    plain = dict(zip(names, subprocess.run(
        ["c++filt"], input="\n".join(names), capture_output=True, text=True).stdout.splitlines()))
    tally = collections.Counter()
    up = collections.defaultdict(set)
    graph = collections.defaultdict(set)
    classes, spaces = class_index(files)
    cache = {}
    kinds = collections.Counter()
    rows = []
    side = system_map(files)[5]
    linked = set()
    for sym, unit in home.items():
        users = {u for u in game_use.get(sym, ()) if u != unit}
        for user in users:
            graph[user].add(unit)
            if is_up(user, unit, rung_of):
                up[(user, unit)].add(plain[sym].split("(")[0].split("::")[-1])
        if not plain[sym].startswith("giga::") or unit.startswith(MODULE_DIRS):
            continue
        kind = member_kind(plain[sym], origin[sym], classes, spaces, cache)
        if kind == "private" and (users or sym in test_use):
            kind = "private-reached"
        kinds[kind] += 1
        if kind in ("ctor", "private"):
            continue
        rows.append((unit, plain[sym].split("(")[0].replace("giga::", "").replace("game::", ""), users))
        # Дверь — вход в систему снаружи: зовёт другая сторона. Вызов внутри стороны — проводка, не дверь.
        alien = {side(u) for u in users} - {side(unit)}
        linked.update((a, side(unit)) for a in alien if a.isdigit() and side(unit).isdigit())
        tally["зовёт чужая сторона" if alien else "проводка системы" if users
              else "только тесты" if sym in test_use else "никто снаружи своего файла"] += 1
    cyc = [c for c in sccs(sorted(set(graph) | {v for vs in graph.values() for v in vs}), graph) if len(c) > 1]
    out = {"link": "on", "up": len(up), "cycles": len(cyc),
           "doors": sum(tally.values()) - tally["проводка системы"], "inner": tally["проводка системы"],
           "test_doors": tally["только тесты"], "orphan_doors": tally["никто снаружи своего файла"],
           "pairs": len(linked), "rows": rows}
    data = state_board(core, files)
    if data is not None:
        out["state"], out["scratch"] = data[0], data[1]
    if quiet:
        return out
    if data is None:
        print("СОСТОЯНИЕ — изменяемых данных в объектных файлах ядра не найдено: разбор ослеп.")
    else:
        print("СОСТОЯНИЕ — изменяемых данных ядра по линкеру: состояние %d, рабочих списков потока %d; в телах модулей %d." % data[:3])
        for kind, rel, name in data[3]:
            if kind != "scratch":
                print("  %s: %s — %s" % (kind, rel, name.split("(")[0] + ("…::" + name.rsplit("::", 1)[-1] if "(" in name else "")))
    print("ДВЕРИ — входов в систему ядра снаружи %d: зовёт другая система, сборщик, тело модуля или клиент %d, только тесты %d, никто снаружи своего файла %d." % (
        out["doors"], tally["зовёт чужая сторона"], tally["только тесты"], tally["никто снаружи своего файла"]))
    print("  не двери: проводка внутри системы — внешних функций, которых зовут только модули своей же системы, %d; пар «система зовёт систему» %d." % (
        out["inner"], out["pairs"]))
    print("  не двери: конструкторов и деструкторов %d, приватных методов без вызова снаружи %d; остались дверями: приватных, которых зовут снаружи, %d, методов, чью секцию разбор не определил, %d (классов разобрано %d)." % (
        kinds["ctor"], kinds["private"], kinds["private-reached"], kinds["unparsed"], len(cache)))
    print("ЛЕСТНИЦА НА ЛИНКЕРЕ — вызовов вверх (пар модулей) %d, циклов вызовов между модулями %d." % (len(up), len(cyc)))
    for (user, unit), syms in sorted(up.items()):
        print("  ↑ [%s] %s → [%s] %s: %s" % (
            class_of(user, rung_of).split("/")[0], user, class_of(unit, rung_of).split("/")[0], unit,
            ", ".join(sorted(syms))))
    for comp in cyc:
        print("  ⇄ " + ", ".join(comp))
    return out


def core_board(files, rung_of):
    print("Доска ядра: числа сняты с исходников и объектных файлов сборки, нигде не хранятся.")
    window_board(files)
    writer_board(files)
    link_board(files, rung_of)


def joint_includes(files):
    """Включения заголовков ядра клиентами мимо стыков: «каталог клиента -> число»; GPU-ядро — не клиент."""
    rows, clients = collections.Counter(), 0
    for rel, text in files.items():
        if not rel.startswith(CLIENT_DIRS) or rel.startswith("render/gpu_medium_pass"):
            continue
        clients += 1
        for m in INCLUDE.finditer(text):
            inc = m.group(1)
            if inc in files and inc.split("/", 1)[0] in DIR_ORDER[1:5] and inc not in JOINT_HEADERS:
                rows["input/text" if rel.startswith("input/text/") else rel.split("/", 1)[0]] += 1
    # Меньше полусотни файлов клиентов — обход ослеп: числа нет, гейт краснеет на его отсутствии.
    return rows if clients >= 50 else None


def board_numbers(files, rung_of, build):
    nums = link_board(files, rung_of, build, quiet=True)
    nums["writers"], nums["columns"] = writer_board(files, quiet=True)
    holes, split = system_map(files)[3:5]
    nums["nosys"], nums["split"], nums["split_mods"] = len(holes), len(split_pairs(split)), len(split)
    verbs, _, count, sites = word_count(files)
    # Разбор ничего не нашёл — чисел нет, и гейт краснеет на их отсутствии.
    if verbs and sites:
        nums["wordless"], nums["wordmany"] = count[0], count[2]
    joints = joint_includes(files)
    if joints is not None:
        nums["joints"] = sum(joints.values())
    # inner, pairs, columns и split_mods — печать без потолка: проводка внутри систем, связность систем,
    # сторож слепоты счёта писателей, число модулей на двух системах
    keys = ["link", "up", "cycles", "doors", "inner", "test_doors", "orphan_doors", "pairs", "state", "scratch",
            "writers", "columns", "nosys", "split", "split_mods", "wordless", "wordmany", "joints"]
    print("GIGA_BOARD " + " ".join("%s=%s" % (k, nums[k]) for k in keys if k in nums))


def word_units():
    """Слово языка -> модуль ядра: заголовок раздела tools/module_words.txt."""
    out, unit = [], ""
    for line in read(os.path.join(ROOT, "tools", "module_words.txt")).splitlines():
        head = re.match(r"^# --- (\S+)\.h", line)
        if head:
            unit = head.group(1)
        elif WORD_LINE.match(line):
            out.append((WORD_LINE.match(line).group(1), unit))
    return out


def system_map(files):
    """Системы чертежа по модулям: «узел -> номер», имена систем, модули ядра, дыры и двойные."""
    system_of, names = systems()

    def at(unit):
        mod = unit[5:] if unit.startswith("game/") else unit
        if mod.startswith("floors/"):
            return "модули этажа"
        if unit.split("/", 1)[0] in ("audio", "input", "render", "app"):
            return "клиент"
        # Папка модуля сложена unit_of в один узел: строка манифеста называет её файл
        row = system_of.get(mod) or system_of.get(mod + "/" + mod.split("/")[-1])
        return row[0].split("/")[0] if row else "?"

    def side(unit):
        """Сторона суда «вход в систему снаружи» (BASIS, раздел 1, «дверь ядра»): номер системы чертежа;
        тела модулей контента — одна сторона, клиенты — одна; модуль вне систем — сам себе сторона."""
        mod = unit[5:] if unit.startswith("game/") else unit
        row = system_of.get(mod) or system_of.get(mod + "/" + mod.split("/")[-1])
        num = at(unit)
        if num == "модули этажа" or (row and row[1] == "контент"):
            return "контент"
        return unit if num in ("-", "?") else num

    core = {u for u in {unit_of(rel) for rel in files}
            if u.split("/", 1)[0] in DIR_ORDER[:5] and not u.startswith("game/floors/")}
    holes = ["%s: строки с системой и слоем нет" % u for u in sorted(core) if at(u) == "?"]
    holes += ["%s: системы %s в таблицах BASIS.md нет" % (m, num) for m, (num, _) in sorted(system_of.items())
              if any(n not in names for n in num.split("/") if n != "-")]
    # Строку модуля src/game без файла ловит гейт ladder; нижние каталоги он не судит
    holes += ["%s: строка без модуля" % m for m in sorted(system_of)
              if "/" in m and m.split("/", 1)[0] in DIR_ORDER[:4] and m not in core]
    if len(names) < 30:
        holes.append("BASIS.md: строк систем в таблицах %d — чертёж не прочитан" % len(names))
    split = sorted((m, num) for m, (num, _) in system_of.items() if "/" in num)
    return at, names, core, holes, split, side


def split_pairs(split):
    """Пары систем, не разведённые по модулям: судится пара, а не файл — разрез модуля на той же паре числа не меняет."""
    return {tuple(sorted(num.split("/"), key=int)) for _, num in split}


def system_board(files, rung_of, build):
    at, names, core, holes, split, side = system_map(files)

    def label(num):
        return "%s %s" % (num, names[num]) if num in names else {"-": "вне систем", "?": "без номера"}.get(num, num)

    def order(num):
        return (0, int(num)) if num.isdigit() else (1, num)

    def group(unit):
        return "контент" if side(unit) == "контент" else at(unit)

    link = link_board(files, rung_of, build, quiet=True)
    linked = link["link"] == "on"
    mods, doors, words = collections.defaultdict(list), collections.Counter(), collections.Counter()
    for u in sorted(core):
        mods[at(u)].append(u[5:] if u.startswith("game/") else u)
    for _, unit in word_units():
        words[at(unit)] += 1
    cell = collections.defaultdict(set)
    inner = collections.Counter()
    for unit, name, users in link.get("rows", ()):
        alien = {u for u in users if side(u) != side(unit)}
        doors[at(unit)] += bool(alien) or not users
        inner[at(unit)] += bool(users) and not alien
        for user in alien:
            cell[(group(user), at(unit))].add(name)
    raw = column_writers(files)
    hands = {name: {side(u) for u in who} for name, who in raw.items()}
    columns = collections.Counter(g for who in raw.values() for g in {group(u) for u in who})
    print("ДОСКА ПО СИСТЕМАМ — модулей ядра %d, дверей %s, слов %d; столбцов, которые пишут две системы и больше, %d из %d."
          % (len(core), link["doors"] if linked else "нет (объектных файлов нет: %s)" % link["link"],
             sum(words.values()), sum(len(w) > 1 for w in hands.values()), len(hands)))
    print("  № система — модулей, дверей, проводки внутри системы, слов, столбцов пишет: модули")
    for num in sorted(set(mods) | set(names), key=order):
        print("  %s — %d, %d, %d, %d, %d: %s" % (label(num), len(mods[num]), doors[num], inner[num], words[num],
                                               columns[num], ", ".join(mods[num]) or "—"))
    if linked:
        print("СИСТЕМА × СИСТЕМА — кто зовёт → чьи двери (число): имена; пар «система зовёт систему» %d" % link["pairs"])
        for (a, b), syms in sorted(cell.items(), key=lambda kv: (order(kv[0][0]), order(kv[0][1]))):
            print("  %s → %s (%d): %s" % (label(a), label(b), len(syms), ", ".join(sorted(syms))))
    print("СТОЛБЦЫ ДВУХ СИСТЕМ И БОЛЬШЕ — тип: системы-писатели")
    for name, who in sorted(hands.items(), key=lambda kv: (-len(kv[1]), kv[0])):
        if len(who) > 1:
            print("  %s: %s" % (name, ", ".join(label(n) for n in sorted(who, key=order))))
    joints = joint_includes(files) or {}
    print("СТЫКИ — заголовков ядра клиенты включают мимо стыков %d: %s; стыки: %s" % (
        sum(joints.values()), ", ".join("%s %d" % kv for kv in sorted(joints.items(), key=lambda kv: -kv[1])),
        ", ".join(sorted(JOINT_HEADERS))))
    print("МОДУЛИ НА ДВУХ СИСТЕМАХ — %d, пар систем, не разведённых по модулям, %d: режутся по шву, на доске стоят за первой"
          % (len(split), len(split_pairs(split))))
    for mod, num in split:
        print("  %s: %s" % (mod, " и ".join(label(n) for n in num.split("/"))))
    for hole in holes:
        print("- " + hole)
    print("GIGA_SYSTEMS=%s modules=%d systems=%d nosys=%d split=%d split_mods=%d" % (
        "FAIL" if holes else "PASS", len(core), len(names), len(holes), len(split_pairs(split)), len(split)))
    return 1 if holes else 0


FUNCTION = re.compile(r"^(?:[A-Za-z_][^\n;{}()]*?[ *&])([A-Za-z_][\w:]*)\(", re.M)
CASE = re.compile(r"\bcase\s+VerbDoor::(\w+)\s*:")
DOOR_TEST = re.compile(r"==\s*VerbDoor::(\w+)")
VERB_NAME = re.compile(r"\bkVerb([A-Z]\w*)\b")
CALL = re.compile(r"\b([a-z_]\w*)\s*\(")


def camel(ident):
    return "".join(p.capitalize() for p in ident.split("_"))


def closing(text, i):
    depth = 0
    for j in range(i, len(text)):
        depth += (text[j] == "{") - (text[j] == "}")
        if not depth:
            return j
    return len(text)


def functions(text):
    """Функции файла: (имя, тело). Определение стоит с нулевой колонки, как во всём дереве."""
    out = []
    for m in FUNCTION.finditer(text):
        depth, j = 0, m.end() - 1
        while j < len(text):
            depth += (text[j] == "(") - (text[j] == ")")
            j += 1
            if not depth:
                break
        brace = re.match(r"[\s\w]*\{", text[j:])
        if brace:
            start = j + brace.end() - 1
            out.append((m.group(1).split("::")[-1], text[start:closing(text, start) + 1]))
    return out


def case_bodies(body):
    """Ветки switch по дверям: (двери одной ветки, её тело)."""
    marks = list(CASE.finditer(body))
    out, group = [], []
    for i, m in enumerate(marks):
        group.append(m.group(1))
        end = marks[i + 1].start() if i + 1 < len(marks) else len(body)
        depth = 0
        for j in range(m.end(), end):
            depth += (body[j] == "{") - (body[j] == "}")
            if depth < 0:
                end = j
                break
        text = body[m.end():end]
        if text.strip():
            out.append((group, text))
            group = []
    return out


def word_doors(files, verbs):
    """Слово -> места кода, которые его исполняют.

    Дверь тела и мира исполняет ветка switch или сравнение по VerbDoor. Глаголы, которые ветка либо
    названная ею функция перечисляет поимённо, — все её слова; не перечислила — все слова двери.
    Слово без двери в таблице исполняет функция, которая кладёт его фактом (deed_publish).
    """
    ids = {camel(v): v for v, _ in verbs}
    door_of = dict(verbs)
    known = {camel(d) for _, d in verbs}
    out = {v: set() for v, _ in verbs}
    core = {rel: functions(bare(text)) for rel, text in files.items()
            if rel.startswith("game/") and rel.endswith(".cpp") and not text.startswith("// GENERATED")}
    bodies = collections.defaultdict(list)
    for fs in core.values():
        for name, body in fs:
            bodies[name].append(body)

    def named(text, door):
        return {ids[n] for n in VERB_NAME.findall(text) if n in ids and camel(door_of[ids[n]]) == door}

    def put(door, words, where):
        for v, d in verbs:
            if camel(d) == door and (not words or v in words):
                out[v].add(where)

    sites = 0
    for rel, fs in core.items():
        for fn, body in fs:
            at = "%s:%s" % (os.path.basename(rel), fn)
            for doors, text in case_bodies(body):
                if re.fullmatch(r"\s*(break|return [\w:]+)\s*;\s*", text):
                    continue
                sites += 1
                for door in doors:
                    words = named(text, door)
                    if not words:
                        for call in CALL.findall(text):
                            for inner in bodies.get(call, []):
                                words |= named(inner, door)
                    put(door, words, at)
            for door in DOOR_TEST.findall(body):
                if door in known and door != "None":
                    sites += 1
                    put(door, named(body, door), at)
            if re.search(r"\bdeed_publish\s*\(", body):
                for v in named(body, "None"):
                    out[v].add(at)
    return out, sites


def word_count(files):
    """Глаголы verbs.csv по числу мест ядра, которые их исполняют: (глаголы, места слов, счёт 0/1/2+, мест всего)."""
    with open(os.path.join(ROOT, "data", "verbs.csv"), encoding="utf-8", newline="") as f:
        verbs = [(r["id"].strip(), r["door"].strip()) for r in csv.DictReader(f)]
    out, sites = word_doors(files, verbs)
    return verbs, out, collections.Counter(min(len(at), 2) for at in out.values()), sites


def word_board(files):
    verbs, out, count, sites = word_count(files)
    print("СЛОВО -> ДВЕРЬ: глагол verbs.csv, его столбец door, места ядра, которые его исполняют")
    for v, door in verbs:
        n = len(out[v])
        print("  %s %-11s %-8s %d  %s" % (" " if n == 1 else "✗", v, door, n, ", ".join(sorted(out[v])) or "—"))
    blind = not verbs or not sites
    red = blind or count[0] or count[2]
    if blind:
        print("разбор ничего не нашёл: сменилась форма verbs.csv или switch по VerbDoor — чини прибор")
    print("GIGA_WORDS=%s verbs=%d one=%d zero=%d many=%d sites=%d"
          % ("FAIL" if red else "PASS", len(verbs), count[1], count[0], count[2], sites))
    return 1 if red else 0


def main():
    files = load_files()
    graph = file_graph(files)
    rung_of = rungs()
    if len(sys.argv) > 1 and sys.argv[1] == "--core":
        core_board(files, rung_of)
        return 0
    if len(sys.argv) > 1 and sys.argv[1] == "--numbers":
        board_numbers(files, rung_of, sys.argv[2] if len(sys.argv) > 2 else None)
        return 0
    if len(sys.argv) > 1 and sys.argv[1] == "--systems":
        return system_board(files, rung_of, sys.argv[2] if len(sys.argv) > 2 else None)
    if len(sys.argv) > 1 and sys.argv[1] == "--words":
        return word_board(files)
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
