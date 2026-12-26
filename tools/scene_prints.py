#!/usr/bin/env python3
"""Отпечатки сцен: материя, запись этажа и запись мира семи сцен прибора без окна — одной командой.

  python3 tools/scene_prints.py <giga_headless>                  снять и напечатать таблицу
  python3 tools/scene_prints.py <giga_headless> <giga_headless>  снять с двух сборок и сравнить
  python3 tools/scene_prints.py <giga_headless> --save <файл>    снять и записать
  python3 tools/scene_prints.py <giga_headless> --against <файл> снять и сравнить с записанным

Сцены называет сам прибор (`giga_headless --scenes`), отпечатки он же печатает строками
`[otpechatok]`: здесь только прогон в несколько потоков, разбор и сравнение. Равенство отпечатков —
довод «срез игру не изменил»; неравенство доводом против среза не служит. Код возврата: 0 — снято
(и равно, если сравнивали), 1 — отличается, 3 — снять не удалось.
"""
import concurrent.futures
import json
import os
import re
import subprocess
import sys
import tempfile

PRINT = re.compile(r"^\[otpechatok\] (тик 0|после тиков): (материя|запись этажа|запись мира)\b.*отпечаток ([0-9a-f]{16})\s*$",
                   re.M)
FOLD = re.compile(r"^\[otpechatok\] свернуть и поднять, (запись этажа|запись мира): (.*)$", re.M)
# Пять отпечатков сцены и два суда «свернуть и поднять»: меньше — прибор сцену не довёл или сменил печать.
KEYS = ["тик 0: материя", "тик 0: запись этажа", "после тиков: материя", "после тиков: запись мира",
        "после тиков: запись этажа"]
SCENE_SEC = 900


def scenes(binary):
    out = subprocess.run([binary, "--scenes"], capture_output=True, text=True, timeout=60)
    rows = [line.split() for line in out.stdout.splitlines() if line.strip()]
    if out.returncode != 0 or not rows or any(len(r) != 3 for r in rows):
        raise RuntimeError("прибор без окна не назвал сцены (код %d)" % out.returncode)
    return rows


def take_scene(binary, cwd, scene):
    out = subprocess.run([binary] + scene, cwd=cwd, capture_output=True, timeout=SCENE_SEC)
    log = (out.stdout + out.stderr).decode("utf-8", "replace")
    row = {"%s: %s" % (when, what): digest for when, what, digest in PRINT.findall(log)}
    folds = FOLD.findall(log)
    row["свернуть и поднять"] = "сошлось" if len(folds) == 2 and all(v.startswith("записи равны") for _, v in folds) \
        else "НЕ СОШЛОСЬ (код %d)" % out.returncode
    missing = [k for k in KEYS if k not in row]
    if missing:
        raise RuntimeError("сцена %s: нет отпечатков %s (код %d)" % (" ".join(scene), ", ".join(missing), out.returncode))
    return row


def take(binary):
    """Сцена «этаж тиков сид» -> пять отпечатков и суд «свернуть и поднять»."""
    binary = os.path.abspath(binary)
    rows = scenes(binary)
    with tempfile.TemporaryDirectory() as cwd, \
            concurrent.futures.ThreadPoolExecutor(min(len(rows), os.cpu_count() or 2)) as pool:
        got = list(pool.map(lambda scene: take_scene(binary, cwd, scene), rows))
    return {" ".join(scene): row for scene, row in zip(rows, got)}


def compare(base, new):
    """Отличия по сценам: список «сцена (что изменилось)»; пустой — равны."""
    out = []
    for scene in sorted(set(base) | set(new)):
        if scene not in base or scene not in new:
            out.append("%s (сцена есть только в %s)" % (scene, "новом" if scene in new else "прежнем"))
            continue
        diff = [k for k in KEYS + ["свернуть и поднять"] if base[scene].get(k) != new[scene].get(k)]
        if diff:
            out.append("%s (%s)" % (scene, ", ".join(diff)))
    return out


def by_kind(base, new):
    """Сколько сцен сошлось по каждому роду отпечатка: смена версии записи не прячет ту же материю."""
    scenes = sorted(set(base) & set(new))
    return ", ".join("%s %d из %d" % (k, sum(base[s].get(k) == new[s].get(k) for s in scenes), len(scenes))
                     for k in KEYS + ["свернуть и поднять"])


def table(prints):
    lines = ["сцена (этаж тиков сид) — " + " | ".join(KEYS) + " | свернуть и поднять"]
    for scene, row in prints.items():
        lines.append("%s — %s | %s" % (scene, " | ".join(row[k] for k in KEYS), row["свернуть и поднять"]))
    return "\n".join(lines)


def main():
    args = sys.argv[1:]
    save = against = None
    for key in ("--save", "--against"):
        if key in args:
            at = args.index(key)
            if at + 1 >= len(args):
                print("scene_prints: у %s нет файла" % key)
                return 3
            if key == "--save":
                save = args[at + 1]
            else:
                against = args[at + 1]
            del args[at:at + 2]
    if not args or len(args) > 2 or any(a.startswith("--") for a in args):
        print(__doc__)
        return 3
    try:
        new = take(args[-1])
        base = take(args[0]) if len(args) == 2 else json.load(open(against, encoding="utf-8")) if against else None
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        print("scene_prints: снять не удалось — %s" % error)
        return 3
    print(table(new))
    if save:
        json.dump(new, open(save, "w", encoding="utf-8"), ensure_ascii=False, indent=1)
    if base is None:
        return 0
    diff = compare(base, new)
    print("ОТПЕЧАТКИ СЦЕН: %d из %d равны%s" % (len(new) - len(diff), len(new),
                                               "" if not diff else "; отличаются: " + "; ".join(diff)))
    if diff:
        print("  по родам: " + by_kind(base, new))
    return 1 if diff else 0


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
