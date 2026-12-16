#!/usr/bin/env python3
# ГЕЙТ S33: «ЛЕСТНИЦА — АЦИКЛИЧЕСКИЙ ГРАФ СТУПЕНЕЙ» — судит сами СТУПЕНИ, не модули.
#
# Разделение труда с гейтом `ladder` (tools/check_ladder.cmake): там ступеням
# сведены МОДУЛИ src/game (циклы включений — род `cycle`), здесь суждается
# СОБСТВЕННО граф ступеней — то, что до сих пор жило только прозой
# (markoaudit/plans/ladder.md, порядок закладки core-closure.md §5) и законом
# `ladder_allowed` в tools/ladder_law.cmake. Зависимости ступеней объявляются
# машиночитаемо, блоком `ladder-acyclic: begin/end` в markoaudit/plans/ladder.md:
#
#     L7: L6 P
#     T:
#
# Строка — «ступень: знает…» (пробелы); пустой хвост, «-» или «—» — ступень ни от
# кого не зависит. `#` — хвостовой комментарий. Всё вне блока не судится.
#
# СТРОГОСТЬ (гейт, который молчит, хуже отсутствующего):
#   - блок обязан существовать и быть непустым;
#   - дубликат ступени или дубликат зависимости — красный;
#   - ссылка на ступень вне блока — красная (несуществующая ступень);
#   - набор ступеней сверяется с законом: LADDER_CLASSES в tools/ladder_law.cmake.
#     Лишняя в блоке — красная, забытая в блоке — красная: расхождение прозы,
#     блока и закона ловится здесь, а не на следующем стенде;
#   - цикл печатает ПУТЬ целиком: «a → b → c → a».
#
# ЗАПУСК
# ------
#   python3 tools/check_ladder_acyclic.py                 # чертёж по умолчанию
#   python3 tools/check_ladder_acyclic.py путь/к/файлу    # иной файл с блоком
#
# Зарегистрирован как ctest `ladder_acyclic`; тот же вызов стоит шагом в
# .github/workflows/source-rules.yml — одно определение в обоих местах.

import re
import sys
from pathlib import Path

DEFAULT_PLAN = Path(__file__).resolve().parent.parent / "markoaudit" / "plans" / "ladder.md"
LAW_FILE = Path(__file__).resolve().parent.parent / "tools" / "ladder_law.cmake"
BEGIN = "ladder-acyclic: begin"
END = "ladder-acyclic: end"
LINE_RE = re.compile(r"^([A-Za-z0-9_]+)\s*:\s*(.*)$")
# Минимум ступеней: лестница сегодня несёт 15 классов (L0..L8, T, B, K, P, M, S).
# Число — сторож слепоты, а не точный пин: когда закон заведёт новую ступень,
# блок вырастет вместе с ним; меньше восьми блок судить не может.
MIN_RUNGS = 8


def parse_block(text: str) -> tuple[dict[str, list[str]], list[str]]:
    """Читает блок begin/end. Возвращает {ступень: [зависимости]} и список ошибок."""
    errors: list[str] = []
    begin_at = text.find(BEGIN)
    if begin_at < 0:
        return {}, [f"блок не найден: маркера '{BEGIN}' в файле нет — гейт ослеп"]
    end_at = text.find(END, begin_at)
    if end_at < 0:
        return {}, [f"блок не закрыт: маркера '{END}' после '{BEGIN}' нет"]
    # Тело — строго между переводом строки после begin и «<!--» строки end:
    # хвост строки-маркера («(S33; судит …) -->») судить нельзя — это разметка,
    # а не ступень, и без этой отрезки он падает в разбор «строкой блока».
    body = text[begin_at + len(BEGIN):end_at]
    newline = body.find("\n")
    open_bracket = body.rfind("<!--")
    if open_bracket < 0:
        open_bracket = len(body)
    if newline >= 0 and newline < open_bracket:
        body = body[newline + 1:open_bracket]
    else:
        body = body[:open_bracket]

    rungs: dict[str, list[str]] = {}
    for lineno, raw in enumerate(body.splitlines(), start=1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        match = LINE_RE.match(line)
        if not match:
            errors.append(f"строка {lineno} блока не разобрана: '{raw.strip()}'")
            continue
        rung, deps_raw = match.group(1), match.group(2).strip()
        if rung in rungs:
            errors.append(f"ступень '{rung}' объявлена дважды")
            continue
        deps: list[str] = []
        if deps_raw not in ("", "-", "—"):
            for dep in deps_raw.split():
                if dep in deps:
                    errors.append(f"ступень '{rung}': зависимость '{dep}' названа дважды")
                else:
                    deps.append(dep)
        rungs[rung] = deps
    if not rungs and not errors:
        errors.append("блок пуст — судить нечего")
    return rungs, errors


def check_against_law(rungs: dict[str, list[str]]) -> list[str]:
    """Набор ступеней блока против LADDER_CLASSES закона — в обе стороны."""
    if not LAW_FILE.is_file():
        return [f"закон не найден: {LAW_FILE} — сверка ступеней ослепла"]
    match = re.search(r"set\(LADDER_CLASSES\s+([^)]+)\)", LAW_FILE.read_text(encoding="utf-8"))
    if not match:
        return [f"{LAW_FILE.name}: set(LADDER_CLASSES ...) не найден — сверка ступеней ослепла"]
    law = set(match.group(1).split())
    declared = set(rungs)
    errors = []
    for rung in sorted(declared - law):
        errors.append(f"ступень '{rung}' есть в блоке, но нет в законе (LADDER_CLASSES)")
    for rung in sorted(law - declared):
        errors.append(f"ступень '{rung}' есть в законе (LADDER_CLASSES), но не объявлена в блоке")
    return errors


def check_dangling(rungs: dict[str, list[str]]) -> list[str]:
    """Ссылка на необъявленную ступень — красная, даже если графа без неё ациклично."""
    declared = set(rungs)
    return [
        f"ссылка на несуществующую ступень: '{dep}' (в строке ступени '{rung}')"
        for rung, deps in sorted(rungs.items())
        for dep in deps
        if dep not in declared
    ]


def find_cycle(rungs: dict[str, list[str]]) -> list[str] | None:
    """DFS трёх цветов; возвращает путь цикла ['a', 'b', 'c', 'a'] или None."""
    WHITE, GRAY, BLACK = 0, 1, 2
    color = dict.fromkeys(rungs, WHITE)
    parent: dict[str, str | None] = {}

    def cycle_path(node: str, dep: str) -> list[str]:
        # Цикл: dep → … → node → dep — от вершины стека (node) вверх по родителям
        # до входа (dep); путь от самого dep был бы пуст у корневого цикла.
        if dep == node:
            return [node, node]
        walk, cur = [node], node
        while cur != dep:
            cur = parent[cur]
            walk.append(cur)
        return [dep] + walk[-2::-1] + [dep]

    for root in sorted(rungs):
        if color[root] != WHITE:
            continue
        color[root] = GRAY
        parent[root] = None
        stack = [root]
        while stack:
            node = stack[-1]
            # Ссылки на необъявленные ступени не переходят: их отдельно
            # печатает check_dangling, здесь они не узел графа.
            unvisited = [
                dep for dep in rungs.get(node, [])
                if dep in rungs and color[dep] != BLACK
            ]
            if not unvisited:
                color[node] = BLACK
                stack.pop()
                continue
            dep = unvisited[0]
            if color[dep] == GRAY:
                return cycle_path(node, dep)
            if color[dep] == WHITE:
                color[dep] = GRAY
                parent[dep] = node
                stack.append(dep)
    return None


def main() -> int:
    plan = Path(sys.argv[1]) if len(sys.argv) > 1 else DEFAULT_PLAN
    if not plan.is_file():
        print(f"GIGA_LADDER_ACYCLIC=FAIL")
        print(f"- чертёж не найден: {plan}")
        return 1

    errors = []
    rungs, parse_errors = parse_block(plan.read_text(encoding="utf-8"))
    errors += parse_errors

    if rungs:
        errors += check_against_law(rungs)
        errors += check_dangling(rungs)
        if len(rungs) < MIN_RUNGS:
            errors.append(f"ступеней в блоке {len(rungs)} — меньше {MIN_RUNGS}, гейт ослеп")
        cycle = find_cycle(rungs)
        if cycle:
            errors.append("ЦИКЛ СТУПЕНЕЙ: " + " → ".join(cycle))

    if errors:
        print("GIGA_LADDER_ACYCLIC=FAIL")
        for err in errors:
            print(f"- {err}")
        print(f"({plan}: блок ladder-acyclic, закон — tools/ladder_law.cmake, S33)")
        return 1

    edges = sum(len(deps) for deps in rungs.values())
    print(f"GIGA_LADDER_ACYCLIC=PASS rungs={len(rungs)} edges={edges} ({plan.name})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
