#!/usr/bin/env python3
"""Цена строки тика: мс на тик, мкс на тело и показатель роста цены с числом тел по каждой строке.

  python3 tools/tick_price.py <giga_headless сборки с GIGA_PROBE> [этаж] [тиков] [сид]

Закон (BASIS, раздел 1, «Теорема живого этажа»): тик этажа линеен по числу тел; нарушителя видно
замером — строка тика, чья цена на тело растёт с числом тел. Прибор гонит одну сцену дважды, с
обычным населением и с удвоенным, и по каждой строке таблицы шагов печатает цену и показатель p в
«цена ~ N^p»: около единицы — линейна, заметно больше — кандидат на разбор. Показателей два: по
живым телам и по бодрым твёрдым — у какой строки какое N, решает читающий.

Цену меряет наблюдатель шва (tools/tick_price.cpp): ядро зовёт его до и после каждой строки только
в сборке с флагом — `cmake -DGIGA_CORE_ONLY=ON -DGIGA_PROBE=ON`, готовый бинарник кладёт
`python3 tools/green_stamp.py --probe <каталог>`. Показатель считается по числу исполненных команд
процессора: оно не зависит от чужой нагрузки машины. Миллисекундам верить на свободной машине.
Чего прибор не видит: промахи кэша, фоновые потоки, видеокарту; с числом тел растёт и их
плотность — прибор их не разделяет.
"""
import math
import subprocess
import sys

CHAIN_SEC = 1800


def run(binary, scene, crowd):
    out = subprocess.run([binary] + scene + ["--price", str(crowd)], capture_output=True, timeout=CHAIN_SEC)
    head, rows = None, {}
    for line in out.stdout.decode("utf-8", "replace").splitlines():
        part = line.split("\t")
        if part[0] != "[cena]":
            continue
        if part[1] == "тиков":
            head = {"ticks": float(part[2]), "bodies": float(part[4]), "rigids": float(part[6])}
        else:
            rows[(part[1], part[2])] = (float(part[3]), float(part[4]))
    if head is None or not rows:
        raise RuntimeError("прибор не напечатал цену (код %d): собран ли он с GIGA_PROBE?" % out.returncode)
    return head, rows


def slope(c1, c2, n1, n2):
    if min(c1, c2, n1, n2) <= 0.0 or abs(math.log(n2 / n1)) < 0.05:
        return "—"
    return "%.2f" % (math.log(c2 / c1) / math.log(n2 / n1))


def main():
    args = sys.argv[1:]
    if not args or args[0].startswith("--"):
        print(__doc__)
        return 3
    scene = (args[1:4] + ["19", "4000", "1337"][len(args) - 1:])[:3]
    try:
        h1, r1 = run(args[0], scene, 1)
        h2, r2 = run(args[0], scene, 2)
    except (OSError, RuntimeError, ValueError, IndexError, subprocess.SubprocessError) as error:
        print("tick_price: замер не удался — %s" % error)
        return 3
    counted = sum(c for _, c in r1.values()) > 0.0
    total = sum(ms for ms, _ in r1.values())
    print("ЦЕНА СТРОК ТИКА — этаж %s, тиков %s, сид %s; тел %.0f → %.0f, твёрдых бодрых %.0f → %.0f; "
          "строк %d, всего %.3f мс на тик%s" % (scene[0], scene[1], scene[2], h1["bodies"], h2["bodies"],
                                               h1["rigids"], h2["rigids"], len(r1), total,
                                               "" if counted else "; счётчика команд нет — показатель по времени"))
    print("  таблица.строка — доля, мс на тик, мкс на тело, тыс. команд на тело | показатель: по телам, по твёрдым")
    for key, (ms, commands) in sorted(r1.items(), key=lambda kv: -kv[1][0]):
        ms2, commands2 = r2.get(key, (0.0, 0.0))
        a, b = (commands, commands2) if counted else (ms, ms2)
        print("  %s.%s — %.1f %%, %.4f, %.3f, %.3f | %s, %s" % (
            key[0], key[1], 100.0 * ms / total if total else 0.0, ms, ms * 1000.0 / h1["bodies"] if h1["bodies"] else 0.0,
            commands / 1000.0 / h1["bodies"] if h1["bodies"] else 0.0,
            slope(a, b, h1["bodies"], h2["bodies"]), slope(a, b, h1["rigids"], h2["rigids"])))
    return 0


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
