#!/usr/bin/env python3
"""Generate src/game/dialogue_table.h from data/dialogue_{nodes,answers,entries}.csv.

ДИАЛОГ УЗЛАМИ (CANON S34 Б13). Три таблицы, одно пространство имён узлов.

dialogue_nodes.csv — узел: `id`, `voice`, `show`, `menu`, `ru`, `note`.
  show=text — окно с текстом и ответами; show=fork — развилка: окна нет, берётся первый
  ответ с истинным условием (или ответ, названный итогом двери).
  `menu` — узел, чьи ответы показывает этот текст (свои ответы тогда не пишутся).
  `ru` — текст; слоты в фигурных скобках — перечисление DialogueSlot в
  src/game/dialogue_door.h или слот модуля программы (snake_case).
  Строка с `voice` (имя общества из enum Faction) — тот же узел голосом фракции
  собеседника: только `id`, `voice`, `ru`.

dialogue_answers.csv — ответ: `node`, `ru`, `cond`, `on`, `door`, `move`, `next`, `note`.
  Ответы узла идут в порядке строк. `cond` — имена data/conditions.csv через `|` (ИЛИ).
  `door` — перечисление ConvDoor или имя программы data/programs.csv (дверь Program);
  `move` — ход программы (перечисление <Module>Move её модуля), только у программы;
  `next` — узел, пусто — конец разговора.
  `on` — итог двери (перечисление <Дверь>Said, у программы — <Module><Move>Said), только
  у развилки, в которую ведёт ответ с этой дверью; такая развилка называет КАЖДЫЙ итог
  ровно раз.

dialogue_entries.csv — вход: `verb` (data/verbs.csv), `cover` (кто перед тобой),
  `cond`, `node`, `note`.

Отказы (стены формы): неизвестное имя; развилка с текстом, голосом или меню; текст без
ответов; ответ развилки с подписью или дверью; развилка по условию без безусловного
последнего ответа; дверь с итогами, ведущая не в свою развилку; итог не назван или
назван дважды; круг развилок; узел, до которого не ведёт ни один вход; два входа одной
пары (глагол, объект); неизвестный слот текста.

    python tools/gen_dialogue_table.py
"""

import csv
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import gen_program_table  # noqa: E402

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
NODES_CSV = os.path.join(REPO, "data", "dialogue_nodes.csv")
ANSWERS_CSV = os.path.join(REPO, "data", "dialogue_answers.csv")
ENTRIES_CSV = os.path.join(REPO, "data", "dialogue_entries.csv")
CONDITIONS_CSV = os.path.join(REPO, "data", "conditions.csv")
VERBS_CSV = os.path.join(REPO, "data", "verbs.csv")
DOOR_H = os.path.join(REPO, "src", "game", "dialogue_door.h")
FACTION_H = os.path.join(REPO, "src", "game", "faction.h")
OUT_PATH = os.path.join(REPO, "src", "game", "dialogue_table.h")

NODE_COLS = ["id", "voice", "show", "menu", "ru", "note"]
ANSWER_COLS = ["node", "ru", "cond", "on", "door", "move", "next", "note"]
ENTRY_COLS = ["verb", "cover", "cond", "node", "note"]

SHOWS = {"text": "Text", "fork": "Fork"}
COVERS = {"npc": "Npc"}
NO_DIALOGUE = 0xFF
ANY_OF = 2
# буфер реплики оболочки 512 Б: текст узла плюс имя предмета и два числа в слотах
MAX_TEXT_BYTES = 240


def die(msg):
    sys.stderr.write("gen_dialogue_table: %s\n" % msg)
    sys.exit(1)


def snake(name):
    return re.sub(r"(?<!^)(?=[A-Z])", "_", name).lower()


def camel(ident):
    return "".join(p.capitalize() for p in ident.split("_"))


def enum_members(text, name):
    m = re.search(r"enum\s+class\s+%s\b[^{]*\{([^}]*)\}" % name, text)
    if not m:
        return None
    body = re.sub(r"//[^\n]*", "", m.group(1))
    members = [t.split("=")[0].strip() for t in body.split(",") if t.strip()]
    return [t for t in members if t != "Count"]


def read_rows(path, cols):
    with open(path, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != cols:
            die("%s: columns %r, expected %r"
                % (os.path.basename(path), reader.fieldnames, cols))
        rows = [{k: (v or "").strip() for k, v in r.items()} for r in reader]
    for i, r in enumerate(rows):
        for k, v in r.items():
            if "\n" in v or "\r" in v:
                die("%s row %d: column %s spans lines" % (os.path.basename(path), i, k))
    return rows


def cpp_string(s):
    return '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'


def main():
    door_text = open(DOOR_H, encoding="utf-8").read()
    doors = [d for d in enum_members(door_text, "ConvDoor") or [] if d != "None"]
    if not doors or "Program" not in doors:
        die("enum class ConvDoor with Program not found in %s" % DOOR_H)
    door_name = {snake(d): d for d in doors if d != "Program"}
    prog = gen_program_table.read_interface()
    prog_index = {p["id"]: i for i, p in enumerate(prog["programs"])}
    prog_module = {p["id"]: prog["modules"][p["module"]] for p in prog["programs"]}
    clash = sorted(set(prog_index) & (set(door_name) | {"program"}))
    if clash:
        die("program id %s is a ConvDoor name" % ", ".join(clash))
    said = {}
    for d in doors:
        res = enum_members(door_text, d + "Said")
        if res is not None:
            said[d] = {snake(r): r for r in res}
    slots = enum_members(door_text, "DialogueSlot")
    if not slots:
        die("enum class DialogueSlot not found in %s" % DOOR_H)
    slot_names = [snake(s) for s in slots]
    for mod in prog["order"]:
        for sl in prog["modules"][mod]["slots"]:
            if sl in slot_names:
                die("slot {%s} of program module %s is a DialogueSlot" % (sl, mod))
    text_slots = slot_names + [sl for mod in prog["order"]
                               for sl in prog["modules"][mod]["slots"]]

    faction_text = open(FACTION_H, encoding="utf-8").read()
    factions = enum_members(faction_text, "Faction")
    if not factions or "Own" not in factions:
        die("enum class Faction with Own not found in %s" % FACTION_H)
    societies = [f.lower() for f in factions[:factions.index("Own")]]

    with open(CONDITIONS_CSV, encoding="utf-8", newline="") as fh:
        cond_rows = list(csv.DictReader(fh))
    conds = {(r["id"] or "").strip(): i for i, r in enumerate(cond_rows)}
    cond_wants_ctx = {(r["id"] or "").strip(): "@item" in (r["atoms"] or "")
                      or "@n" in (r["atoms"] or "") for r in cond_rows}
    with open(VERBS_CSV, encoding="utf-8", newline="") as fh:
        verbs = {(r["id"] or "").strip() for r in csv.DictReader(fh)}

    node_rows = read_rows(NODES_CSV, NODE_COLS)
    answer_rows = read_rows(ANSWERS_CSV, ANSWER_COLS)
    entry_rows = read_rows(ENTRIES_CSV, ENTRY_COLS)
    if not node_rows or not answer_rows or not entry_rows:
        die("each of the three tables needs at least one row")

    def check_text(where, text):
        if len(text.encode("utf-8")) > MAX_TEXT_BYTES:
            die("%s: %d bytes, cap is %d" % (where, len(text.encode("utf-8")),
                                             MAX_TEXT_BYTES))
        for name in re.findall(r"\{([^{}]*)\}", text):
            if name not in text_slots:
                die("%s: slot {%s} is neither a DialogueSlot nor a program slot (%s)"
                    % (where, name, ", ".join(text_slots)))
        if re.search(r"[{}]", re.sub(r"\{[^{}]*\}", "", text)):
            die("%s: stray brace in %r" % (where, text))

    order, node = [], {}
    for r in node_rows:
        if r["voice"]:
            continue
        nid = r["id"]
        if not re.fullmatch(r"[a-z][a-z0-9_]*", nid):
            die("node id %r is not snake_case ASCII" % nid)
        if nid in node:
            die("duplicate node %r" % nid)
        if r["show"] not in SHOWS:
            die("%s: show %r not in %s" % (nid, r["show"], ", ".join(sorted(SHOWS))))
        if r["show"] == "fork" and (r["ru"] or r["menu"]):
            die("%s: a fork shows no window — it carries neither text nor menu" % nid)
        check_text(nid, r["ru"])
        node[nid] = {"show": r["show"], "menu": r["menu"], "ru": r["ru"],
                     "voice": {}, "answers": []}
        order.append(nid)
    if len(order) >= NO_DIALOGUE:
        die("%d nodes: DialogueId is u8 and 0x%X is kNoDialogue" % (len(order), NO_DIALOGUE))
    for r in node_rows:
        if not r["voice"]:
            continue
        nid, v = r["id"], r["voice"]
        if nid not in node:
            die("voice row %s/%s: no node %r" % (nid, v, nid))
        if v not in societies:
            die("%s: voice %r is not a society (%s)" % (nid, v, ", ".join(societies)))
        if r["show"] or r["menu"]:
            die("%s/%s: a voice row carries text only — show and menu belong to the node"
                % (nid, v))
        if node[nid]["show"] == "fork":
            die("%s/%s: a fork has no text to voice" % (nid, v))
        if v in node[nid]["voice"]:
            die("%s: second voice row for %r" % (nid, v))
        if not r["ru"]:
            die("%s/%s: empty text" % (nid, v))
        check_text("%s/%s" % (nid, v), r["ru"])
        node[nid]["voice"][v] = r["ru"]

    for i, r in enumerate(answer_rows):
        nid = r["node"]
        if nid not in node:
            die("answer row %d: no node %r" % (i, nid))
        n = node[nid]
        where = "answer %d of %s" % (len(n["answers"]), nid)
        cond_ids = [c.strip() for c in r["cond"].split("|")] if r["cond"] else []
        if len(cond_ids) > ANY_OF:
            die("%s: %d conditions > %d" % (where, len(cond_ids), ANY_OF))
        for c in cond_ids:
            if c not in conds:
                die("%s: cond %r is not an id in data/conditions.csv" % (where, c))
            if cond_wants_ctx[c]:
                die("%s: cond %r asks @item or @n — dialogue carries neither, the "
                    "condition would never hold" % (where, c))
        door, program, move = None, None, None
        if r["door"] in prog_index:
            door, program = "Program", r["door"]
            moves = prog_module[program]["moves"]
            if r["move"] not in moves:
                die("%s: program %s needs a move from %s, got %r"
                    % (where, program, ", ".join(moves), r["move"]))
            move = r["move"]
        elif r["door"]:
            if r["door"] not in door_name:
                die("%s: door %r is neither a ConvDoor (%s) nor a program (%s)"
                    % (where, r["door"], ", ".join(sorted(door_name)),
                       ", ".join(sorted(prog_index))))
            door = door_name[r["door"]]
        if r["move"] and program is None:
            die("%s: move %r belongs to a program door" % (where, r["move"]))
        if r["next"] and r["next"] not in node:
            die("%s: next %r is not a node" % (where, r["next"]))
        if n["show"] == "fork":
            if r["ru"]:
                die("%s: a fork answer is not shown — no text" % where)
            if door:
                die("%s: a fork answer carries no door — one consequence per step" % where)
        else:
            if not r["ru"]:
                die("%s: an answer of a text node needs its text" % where)
            if r["on"]:
                die("%s: `on` belongs to a fork answer" % where)
            check_text(where, r["ru"])
            if "{" in r["ru"]:
                die("%s: an answer label carries no slots" % where)
        n["answers"].append({"ru": r["ru"], "conds": cond_ids, "on": r["on"],
                             "door": door, "program": program, "move": move,
                             "next": r["next"]})

    for nid in order:
        n = node[nid]
        if n["show"] == "text":
            if n["menu"]:
                if n["answers"]:
                    die("%s: names menu %r and carries its own answers" % (nid, n["menu"]))
                m = node.get(n["menu"])
                if m is None or m["show"] != "text" or m["menu"] or not m["answers"]:
                    die("%s: menu %r is not a text node with its own answers"
                        % (nid, n["menu"]))
            elif not n["answers"]:
                die("%s: a window without answers cannot be left" % nid)
        else:
            if not n["answers"]:
                die("%s: a fork without answers leads nowhere" % nid)
            on = [a["on"] for a in n["answers"]]
            if any(on) and not all(on):
                die("%s: a fork routes either by door result or by condition, not both" % nid)
            if all(on):
                for a in n["answers"]:
                    if a["conds"]:
                        die("%s: a result-routed answer carries no condition" % nid)
            elif n["answers"][-1]["conds"]:
                die("%s: the last answer of a condition fork must be unconditional" % nid)

    def shown(nid):
        n = node[nid]
        return node[n["menu"]]["answers"] if n["menu"] else n["answers"]

    def door_key(a):
        if a["door"] == "Program":
            return ("Program", a["program"], a["move"])
        return (a["door"],) if a["door"] in said else None

    def key_results(k):
        if k[0] == "Program":
            return prog_module[k[1]]["said"][k[2]]
        return list(said[k[0]])

    def key_name(k):
        return "%s.%s" % (k[1], k[2]) if k[0] == "Program" else snake(k[0])

    fork_door = {}
    for nid in order:
        if node[nid]["show"] != "text" or node[nid]["menu"]:
            continue
        for a in node[nid]["answers"]:
            k, nxt = door_key(a), a["next"]
            target_on = bool(nxt) and node[nxt]["show"] == "fork" and \
                bool(node[nxt]["answers"][0]["on"])
            if k is not None:
                if not target_on:
                    die("%s: door %s has results — its answer must lead to a fork that "
                        "names them" % (nid, key_name(k)))
                if fork_door.setdefault(nxt, k) != k:
                    die("%s: fork %r is reached by two different doors" % (nid, nxt))
            elif target_on:
                die("%s: fork %r routes by a door result, but this answer opens none"
                    % (nid, nxt))
    for nid in order:
        n = node[nid]
        if n["show"] != "fork":
            continue
        routed = bool(n["answers"][0]["on"])
        if routed and nid not in fork_door:
            die("%s: routes by a door result, but no answer with a door leads here" % nid)
        if routed:
            want = key_results(fork_door[nid])
            got = [a["on"] for a in n["answers"]]
            for g in got:
                if g not in want:
                    die("%s: %r is not a result of door %s (%s)"
                        % (nid, g, key_name(fork_door[nid]), ", ".join(want)))
            if len(set(got)) != len(got):
                die("%s: a door result is named twice" % nid)
            missing = [w for w in want if w not in got]
            if missing:
                die("%s: door %s results without an answer: %s"
                    % (nid, key_name(fork_door[nid]), ", ".join(missing)))
        for a in n["answers"]:
            nxt = a["next"]
            if nxt and node[nxt]["show"] == "fork" and node[nxt]["answers"][0]["on"]:
                die("%s: a fork cannot lead into the result fork %r" % (nid, nxt))

    def fork_cycle(start):
        stack, seen = [start], set()
        while stack:
            cur = stack.pop()
            for a in node[cur]["answers"]:
                nxt = a["next"]
                if not nxt or node[nxt]["show"] != "fork":
                    continue
                if nxt == start:
                    return True
                if nxt not in seen:
                    seen.add(nxt)
                    stack.append(nxt)
        return False

    for nid in order:
        if node[nid]["show"] == "fork" and fork_cycle(nid):
            die("%s: forks lead back to it — a circle without a window never ends" % nid)

    entries, seen_pair = [], set()
    for i, r in enumerate(entry_rows):
        where = "entry row %d" % i
        if r["verb"] not in verbs:
            die("%s: verb %r is not an id in data/verbs.csv" % (where, r["verb"]))
        if r["cover"] not in COVERS:
            die("%s: cover %r not in %s" % (where, r["cover"], ", ".join(sorted(COVERS))))
        if r["cond"] and r["cond"] not in conds:
            die("%s: cond %r is not an id in data/conditions.csv" % (where, r["cond"]))
        if r["cond"] and cond_wants_ctx[r["cond"]]:
            die("%s: cond %r asks @item or @n — dialogue entry carries neither, the "
                "condition would never hold" % (where, r["cond"]))
        if r["node"] not in node:
            die("%s: node %r is not a node" % (where, r["node"]))
        if r["node"] in fork_door:
            die("%s: node %r routes by a door result — an entry opens no door"
                % (where, r["node"]))
        pair = (r["verb"], r["cover"])
        if pair in seen_pair:
            die("%s: second entry for (%s, %s) — a tie rule with its reader comes first"
                % (where, r["verb"], r["cover"]))
        seen_pair.add(pair)
        entries.append(r)

    reach, stack = set(), [r["node"] for r in entries]
    while stack:
        cur = stack.pop()
        if cur in reach:
            continue
        reach.add(cur)
        for a in shown(cur):
            if a["next"]:
                stack.append(a["next"])
    lost = [nid for nid in order if nid not in reach]
    if lost:
        die("no entry leads to: %s" % ", ".join(lost))

    index = {nid: i for i, nid in enumerate(order)}
    first, flat = {}, []
    for nid in order:
        if node[nid]["menu"]:
            continue
        first[nid] = len(flat)
        flat.extend((nid, a) for a in node[nid]["answers"])
    if len(flat) != len(answer_rows):
        die("internal: %d answers flattened, %d rows" % (len(flat), len(answer_rows)))

    node_defs, id_defs, text_defs = [], [], []
    for nid in order:
        n = node[nid]
        src = n["menu"] or nid
        node_defs.append("    DialogueNode{%d, %d, DialogueShow::%s},  // %s"
                         % (first[src], len(node[src]["answers"]), SHOWS[n["show"]], nid))
        id_defs.append('    "%s",' % nid)
        cells = [cpp_string(n["voice"][s]) if s in n["voice"] else "nullptr"
                 for s in societies]
        cells.append(cpp_string(n["ru"]))
        text_defs.append("    {%s},  // %s" % (", ".join(cells), nid))

    answer_defs, answer_text = [], []
    for nid, a in flat:
        cs = [str(conds[c]) for c in a["conds"]] + ["kNoCond"] * (ANY_OF - len(a["conds"]))
        on = "kDialogueAnyResult"
        if a["on"]:
            k = fork_door[nid]
            if k[0] == "Program":
                on = str(key_results(k).index(a["on"]))
            else:
                on = "static_cast<std::uint8_t>(%sSaid::%s)" % (k[0], said[k[0]][a["on"]])
        prog_cell = str(prog_index[a["program"]]) if a["program"] else "kNoProgram"
        move_cell = str(prog_module[a["program"]]["moves"].index(a["move"])) \
            if a["program"] else "0"
        answer_defs.append(
            "    DialogueAnswer{{%s}, %s, ConvDoor::%s, %s, %s, %s},  // %s"
            % (", ".join(cs), on, a["door"] or "None", prog_cell, move_cell,
               str(index[a["next"]]) if a["next"] else "kNoDialogue", nid))
        answer_text.append("    %s," % cpp_string(a["ru"]))

    entry_defs = []
    for r in entries:
        entry_defs.append(
            "    DialogueEntry{kVerb%s, DialogueCover::%s, %s, %d},  // %s"
            % (camel(r["verb"]), COVERS[r["cover"]],
               str(conds[r["cond"]]) if r["cond"] else "kNoCond", index[r["node"]],
               r["node"]))

    with open(OUT_PATH, "w", encoding="utf-8", newline="\n") as fh:
        w = fh.write
        w("// GENERATED by tools/gen_dialogue_table.py from data/dialogue_nodes.csv,\n"
          "// data/dialogue_answers.csv, data/dialogue_entries.csv — do not hand-edit.\n"
          "// Edit the CSV and re-run the generator.\n"
          "#pragma once\n\n"
          "#include <array>\n#include <cstddef>\n#include <cstdint>\n\n"
          "#include \"game/condition_table.h\"\n"
          "#include \"game/dialogue_door.h\"\n"
          "#include \"game/faction.h\"\n"
          "#include \"game/program_table.h\"\n"
          "#include \"game/verb_table.h\"\n\n"
          "namespace giga::game {\n\n"
          "using DialogueId = std::uint8_t;\n"
          "inline constexpr DialogueId kNoDialogue = 0x%X;\n"
          "inline constexpr std::size_t kDialogueCount = %d;\n"
          "inline constexpr std::size_t kDialogueNodeRows = %d;\n"
          "inline constexpr std::size_t kDialogueAnswerCount = %d;\n"
          "inline constexpr std::size_t kDialogueEntryCount = %d;\n"
          "inline constexpr std::size_t kDialogueAnyOf = %d;\n\n"
          % (NO_DIALOGUE, len(order), len(node_rows), len(flat), len(entries), ANY_OF))
        w("enum class DialogueShow : std::uint8_t { Text, Fork };\n"
          "enum class DialogueCover : std::uint8_t { %s };\n\n"
          % ", ".join(COVERS.values()))
        w("struct DialogueNode {\n"
          "    std::uint16_t firstAnswer;\n"
          "    std::uint8_t answerCount;\n"
          "    DialogueShow show;\n"
          "};\n\n"
          "struct DialogueAnswer {\n"
          "    CondId anyOf[kDialogueAnyOf];\n"
          "    std::uint8_t on;\n"
          "    ConvDoor door;\n"
          "    ProgramId program;\n"
          "    std::uint8_t move;\n"
          "    DialogueId next;\n"
          "};\n\n"
          "struct DialogueEntry {\n"
          "    VerbId verb;\n"
          "    DialogueCover cover;\n"
          "    CondId cond;\n"
          "    DialogueId node;\n"
          "};\n\n")
        w("inline constexpr std::array<DialogueNode, kDialogueCount> kDialogueNodes = {{\n")
        w("\n".join(node_defs))
        w("\n}};\n\n")
        w("inline constexpr std::array<const char*, kDialogueCount> kDialogueIds = {{\n")
        w("\n".join(id_defs))
        w("\n}};\n\n")
        w("inline constexpr const char* kDialogueText[kDialogueCount][kSocietyCount + 1] = {\n")
        w("\n".join(text_defs))
        w("\n};\n\n")
        w("inline constexpr std::array<DialogueAnswer, kDialogueAnswerCount> "
          "kDialogueAnswers = {{\n")
        w("\n".join(answer_defs))
        w("\n}};\n\n")
        w("inline constexpr std::array<const char*, kDialogueAnswerCount> "
          "kDialogueAnswerText = {{\n")
        w("\n".join(answer_text))
        w("\n}};\n\n")
        w("inline constexpr std::array<DialogueEntry, kDialogueEntryCount> "
          "kDialogueEntries = {{\n")
        w("\n".join(entry_defs))
        w("\n}};\n\n")
        w("inline constexpr const char* kDialogueSlotNames[] = {\n")
        w("\n".join('    "%s",' % s for s in slot_names))
        w("\n};\n\n")
        w("inline constexpr const char* kConvDoorNames[] = {\n    \"none\",\n")
        w("\n".join('    "%s",' % snake(d) for d in doors))
        w("\n};\n\n")
        w("inline const char* dialogue_said_name(ConvDoor door, ProgramId program, "
          "std::uint8_t move, std::uint8_t said) {\n"
          "    switch (door) {\n"
          "        case ConvDoor::Program: return program_said_name(program, move, said);\n")
        for d in doors:
            if d not in said:
                continue
            w("        case ConvDoor::%s: {\n"
              "            constexpr const char* kNames[] = {%s};\n"
              "            return said < %d ? kNames[said] : \"\";\n"
              "        }\n"
              % (d, ", ".join('"%s"' % n for n in said[d]), len(said[d])))
        w("        default: break;\n"
          "    }\n"
          "    return \"\";\n"
          "}\n\n")
        w("inline const char* dialogue_text(DialogueId id, std::uint16_t faction) {\n"
          "    if (id >= kDialogueCount) return \"\";\n"
          "    const char* voiced = faction < kSocietyCount ? kDialogueText[id][faction] : nullptr;\n"
          "    return voiced != nullptr ? voiced : kDialogueText[id][kSocietyCount];\n"
          "}\n\n"
          "} // namespace giga::game\n")

    sys.stderr.write(
        "gen_dialogue_table: wrote %d nodes (%d rows), %d answers, %d entries to %s\n"
        % (len(order), len(node_rows), len(flat), len(entries), OUT_PATH))


if __name__ == "__main__":
    main()
