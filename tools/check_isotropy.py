#!/usr/bin/env python3
"""Суд изотропии (AGENTS.md, раздел 4): вертикаль литералом в ядре и оболочке.

Оси x, y, z равноправны; «вниз» — режим гравитации этажа (`regime_down`) или вектор поля
гравитации. Код, который считает вертикалью ось z, верен при одном режиме из восьми.

Прибор судит роль, а не текст `z + 1`:
- сосед клетки по z: вызов с аргументами `(x, y, z ± 1)`, рядом с которым нет таких же
  обращений по x и по y (перебор всех шести соседей изотропен) — стена на нуле;
- точка со сдвигом по z: `{p.x, p.y, p.z ± число}` — стена на нуле;
- вектор `{0, 0, ±1}`, рядом с которым нет ортов по x и по y (таблица шести направлений
  изотропна) — храповик `GIGA_ISOTROPY_LITERALS_CEILING` из tools/check_source_rules.cmake.

Чего прибор не видит: вертикаль, собранную иначе (`vec3(0, 0, 1)`, `.z += 1` отдельной
строкой), шейдеры и модули контента — модуль этажа сам объявляет свой режим.

Запуск:  python3 tools/check_isotropy.py [--list]      самопроверка идёт при каждом запуске
"""
import os
import re
import sys

ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
WINDOW = 8

ARG = r"[^(),;{}]*"
NEIGHBOR_Z = re.compile(r"\(\s*" + ARG + r"\b\w*x\w*\b\s*,\s*" + ARG + r"\b\w*y\w*\b\s*,\s*" + ARG
                        + r"\b\w*z\w*\s*[+-]\s*1\b\s*[,)]")
NEIGHBOR_X = re.compile(r"\b\w*x\w*\s*[+-]\s*1\b\s*,")
NEIGHBOR_Y = re.compile(r",\s*" + ARG + r"\b\w*y\w*\s*[+-]\s*1\b\s*,")
ZERO, ONE = r"-?0(?:\.0*)?f?", r"-?1(?:\.0*)?f?"
UNIT_Z = re.compile(r"\{\s*" + ZERO + r"\s*,\s*" + ZERO + r"\s*,\s*" + ONE + r"\s*\}")
UNIT_X = re.compile(r"\{\s*" + ONE + r"\s*,\s*" + ZERO + r"\s*,\s*" + ZERO + r"\s*\}")
UNIT_Y = re.compile(r"\{\s*" + ZERO + r"\s*,\s*" + ONE + r"\s*,\s*" + ZERO + r"\s*\}")
NAME = r"[\w.\->\[\]]+"
POINT_Z = re.compile(r"[({]\s*" + NAME + r"\.x\s*,\s*" + NAME + r"\.y\s*,\s*" + NAME
                     + r"\.z\s*[+-]\s*[0-9.]+f?\s*[)}]")


def code_lines(text):
    """Строки без комментариев и без содержимого строковых литералов."""
    text = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m.group(0)), text, flags=re.S)
    out = []
    for line in text.split("\n"):
        line = re.sub(r"\"(?:[^\"\\]|\\.)*\"", '""', line)
        line = re.sub(r"'(?:[^'\\]|\\.)'", "''", line)
        cut = line.find("//")
        out.append(line if cut < 0 else line[:cut])
    return out


def judge(text):
    """Список (род, номер строки, строка)."""
    lines = code_lines(text)
    hits = []
    for i, line in enumerate(lines):
        near = "\n".join(lines[max(0, i - WINDOW): i + WINDOW + 1])
        if NEIGHBOR_Z.search(line) and not (NEIGHBOR_X.search(near) and NEIGHBOR_Y.search(near)):
            hits.append(("neighbor_z", i + 1, line.strip()))
        if POINT_Z.search(line):
            hits.append(("point_z", i + 1, line.strip()))
        if UNIT_Z.search(line) and not (UNIT_X.search(near) and UNIT_Y.search(near)):
            hits.append(("literal", i + 1, line.strip()))
    return hits


def judged(rel):
    if re.match(r"src/game/(floors|programs)/", rel) or re.match(r"src/game/(anomalies|brains)/[^/]+/", rel):
        return False
    return rel.endswith((".h", ".cpp", ".inl"))


FIXTURES = [
    ("if (grid.cell(x, y, z + 1) == kAir) return;", {"neighbor_z": 1}),
    ("mark(x + 1, y, z);\nmark(x, y + 1, z);\nmark(x, y, z + 1);", {}),
    ("const CellStep d = regime_down(r);\nif (grid.cell(x + d.x, y + d.y, z + d.z) == kAir) return;", {}),
    ("vec3 up{0.0f, 0.0f, 1.0f};", {"literal": 1}),
    ("const vec3 down = vec3{0, 0, -1};", {"literal": 1}),
    ("static const ivec3 kDirs[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};", {}),
    ("probe = {pp.x, pp.y, pp.z - 1.0f};", {"point_z": 1}),
    ("const vec3 feet = pos + down * 0.5f;", {}),
    ("// сосед сверху: grid.cell(x, y, z + 1) и вектор {0, 0, 1}", {}),
    ("log(\"up = {0, 0, 1}\");", {}),
    ("vec3 scale{0.5f, 0.5f, 1.0f};", {}),
]


def selftest():
    wrong = []
    for text, want in FIXTURES:
        got = {}
        for kind, _, _ in judge(text):
            got[kind] = got.get(kind, 0) + 1
        if got != want:
            wrong.append("%r: ждали %s, вышло %s" % (text[:60], want, got))
    return wrong


def ceiling():
    text = open(os.path.join(ROOT, "tools", "check_source_rules.cmake"), encoding="utf-8").read()
    m = re.search(r"set\(GIGA_ISOTROPY_LITERALS_CEILING ([0-9]+)\)", text)
    return int(m.group(1)) if m else None


def main():
    fails = ["САМОПРОВЕРКА: " + w for w in selftest()]
    cap = ceiling()
    if cap is None:
        fails.append("tools/check_source_rules.cmake: нет GIGA_ISOTROPY_LITERALS_CEILING")
        cap = 0
    files, hits = 0, []
    for folder, _, names in os.walk(os.path.join(ROOT, "src")):
        for name in names:
            path = os.path.join(folder, name)
            rel = os.path.relpath(path, ROOT).replace(os.sep, "/")
            if not judged(rel):
                continue
            text = open(path, encoding="utf-8", errors="replace").read()
            if re.match(r"// GENERATED by tools/gen_[a-z_]+\.py", text):
                continue
            files += 1
            hits.extend((kind, rel, line_no, line) for kind, line_no, line in judge(text))
    count = {k: sum(1 for h in hits if h[0] == k) for k in ("neighbor_z", "point_z", "literal")}
    if files < 200:
        fails.append("прочитано файлов %d — обход ослеп" % files)
    for kind, what in (("neighbor_z", "сосед клетки по z"), ("point_z", "точка со сдвигом по z")):
        for _, rel, line_no, line in sorted(h for h in hits if h[0] == kind):
            fails.append("%s:%d: %s — вертикаль литералом: возьми шаг `regime_down` или вектор "
                         "гравитации (AGENTS.md, изотропия): %s" % (rel, line_no, what, line[:90]))
    if count["literal"] > cap:
        fails.append("векторов {0,0,±1} в роли вертикали %d при потолке %d — новый возьми из "
                     "`regime_down` или поля гравитации; все места печатает --list"
                     % (count["literal"], cap))
    if "--list" in sys.argv or count["literal"] > cap:
        for _, rel, line_no, line in sorted(h for h in hits if h[0] == "literal"):
            print("  %s:%d: %s" % (rel, line_no, line[:100]))
    for f in fails:
        print("- " + f)
    if fails:
        print("GIGA_ISOTROPY=FAIL violations=%d" % len(fails))
        return 3
    print("GIGA_ISOTROPY=PASS files=%d neighbor_z=0 point_z=0 literals=%d/%d"
          % (files, count["literal"], cap))
    return 0


if __name__ == "__main__":
    # Консоль Windows не обязана уметь кириллицу: вывод всегда UTF-8.
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
