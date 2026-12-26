#!/usr/bin/env python3
"""Цепочки стендов: каждая строка запуска STANDS.md исполняется без окна (AGENTS.md, раздел 4).

Закон: цепочка `--exec` записи стенда — фразы текстового клиента этой головы, и ни одной из них
клиент не отказывает. Отказ — команды нет, строки таблицы нет, аргумент не разобран: стенд протух,
владелец потеряет на нём запуск. Отказ деяния (`[deed] отказ`) — исход игры, его не судят.

  python3 tools/check_stands.py <giga_headless> [STANDS.md]

Запись стенда узнают по строке `**Запуск**`, строку запуска — по пути к gigahrush2 в начале строки;
из неё берутся --floor, --seed и --exec "…". Сторож слепоты: строк запуска столько же, сколько
записей с «Запуском»; разбор сверяется с фикстурой каждый прогон. Число fold — у скольких сцен
запись после «свернуть и поднять» равна себе: печатается, не судится. Чего прибор не видит:
команды из шагов «Сделать» — их набирает владелец.
"""
import concurrent.futures
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MARK = re.compile(r"^\*\*Запуск\*\*", re.M)
LAUNCH = re.compile(r"^\S*gigahrush2(?:\.exe)?[ \t]+(.*)$", re.M)
DONE = re.compile(r"сценарий исполнен: команд (\d+), отказов (\d+)")
REFUSED = re.compile(r"^\[konsol\] t=\d+ ERR > (.*)$", re.M)
CHAIN_SEC = 600

FIXTURE = """## А
**Запуск** (в меню)
```bash
./build/gigahrush2 --floor 19 --seed 1337 --prof ~/a.log --exec "god; wait 5" > ~/o.log 2>&1
```
`./build-core/giga_headless <этаж>` в тексте правил строкой запуска не считается.
## Б
**Запуск**
```bash
./build/gigahrush2 --seed 7 --exec "god"
```
"""
FIXTURE_ROWS = [(4, "19", "1337", "god; wait 5"), (10, None, "7", "god")]


def parse(text):
    """Строки запуска: номер строки файла, этаж, сид, цепочка; чего в строке нет — None."""
    rows = []
    for m in LAUNCH.finditer(text):
        part = {}
        for key, shape in (("floor", r"(\d+)"), ("seed", r"(\d+)"), ("exec", r'"([^"]*)"')):
            hit = re.search(r"--%s[ \t=]+%s" % (key, shape), m.group(1))
            part[key] = hit.group(1) if hit else None
        rows.append((text.count("\n", 0, m.start()) + 1, part["floor"], part["seed"], part["exec"]))
    return rows


def run_chain(binary, cwd, row):
    line, floor, seed, chain = row
    if floor is None or seed is None or chain is None:
        return ["стр. %d: строка запуска не разобрана — нужны --floor N, --seed N и --exec \"…\"" % line], 0, 0
    try:
        out = subprocess.run([binary, floor, "1", seed, "--exec", chain], cwd=cwd,
                             capture_output=True, timeout=CHAIN_SEC)
    except subprocess.TimeoutExpired:
        return ["стр. %d: цепочка не кончилась за %d с" % (line, CHAIN_SEC)], 0, 0
    except OSError as error:
        return ["стр. %d: прибор без окна не запустился — %s" % (line, error)], 0, 0
    log = (out.stdout + out.stderr).decode("utf-8", "replace")
    done = DONE.search(log)
    if not done:
        tail = " / ".join(l for l in log.strip().split("\n")[-2:])
        return ["стр. %d: прибор без окна не довёл сценарий до конца (код %d): %s"
                % (line, out.returncode, tail[:300])], 0, 0
    fails = ["стр. %d: отказ — %s" % (line, said[:300]) for said in REFUSED.findall(log)]
    if int(done.group(2)) != len(fails):
        fails.append("стр. %d: отказов %s, а строк отказа в выводе %d — прибор и его печать разошлись"
                     % (line, done.group(2), len(fails)))
    return fails, int(done.group(1)), 1 if out.returncode == 0 else 0


def main():
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        return 1
    binary = os.path.abspath(args[0])
    stands = args[1] if len(args) > 1 else os.path.join(ROOT, "STANDS.md")
    fails = []
    if parse(FIXTURE) != FIXTURE_ROWS or len(MARK.findall(FIXTURE)) != 2:
        fails.append("САМОПРОВЕРКА: разбор фикстуры = %r" % (parse(FIXTURE),))
    if not os.path.isfile(binary):
        fails.append("нет прибора без окна: %s" % binary)
    try:
        text = open(stands, encoding="utf-8").read()
    except OSError as error:
        text = ""
        fails.append("очередь стендов не прочитана — %s" % error)
    rows, marks = parse(text), len(MARK.findall(text))
    if marks != len(rows):
        fails.append("записей с «Запуском» %d, строк запуска %d — разбор ослеп: строка запуска начинается "
                     "с пути к gigahrush2" % (marks, len(rows)))
    commands = folded = 0
    if not fails:
        with tempfile.TemporaryDirectory() as cwd, \
                concurrent.futures.ThreadPoolExecutor(min(4, os.cpu_count() or 2)) as pool:
            for bad, said, fold in pool.map(lambda row: run_chain(binary, cwd, row), rows):
                fails += bad
                commands += said
                folded += fold
    for f in fails:
        print("- " + f)
    if fails:
        print("GIGA_STANDS=FAIL violations=%d" % len(fails))
        return 3
    print("GIGA_STANDS=PASS stands=%d commands=%d refused=0 fold=%d/%d" % (len(rows), commands, folded, len(rows)))
    return 0


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
