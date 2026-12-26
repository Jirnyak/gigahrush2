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
Цена — без первого тика: его разовая работа (подъём этажа, первая печь путей, раздача лута) стоит
отдельным столбцом и по прогону не размазывается.

Выделения памяти (закон «в тике нет выделений памяти»): наблюдатель подменяет operator new программы
и пишет каждое выделение потока тика на строку таблицы шагов. Печатается выделений и байт на тик по
строке и итог `GIGA_TICK_ALLOC`: сколько строк выделяют память в установившемся тике. Самопроверка —
пробное выделение под пробной строкой: не сосчиталось — замер не удался.
Чего прибор не видит: промахи кэша, фоновые потоки (их выделения не считаются), malloc мимо
operator new, видеокарту; с числом тел растёт и их плотность — прибор их не разделяет.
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
            head = {"ticks": float(part[2]), "bodies": float(part[4]), "rigids": float(part[6]),
                    "self": float(part[10]) if len(part) > 10 else 0.0}
        else:
            rows[(part[1], part[2])] = tuple(float(x) for x in part[3:9])
    if head is None or not rows:
        raise RuntimeError("прибор не напечатал цену (код %d): собран ли он с GIGA_PROBE?" % out.returncode)
    if head["self"] != 1.0 or any(len(r) != 6 for r in rows.values()):
        raise RuntimeError("счётчик выделений ослеп: пробное выделение сосчитано %.0f раз, ждали 1" % head["self"])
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
    counted = sum(r[1] for r in r1.values()) > 0.0
    total = sum(r[0] for r in r1.values())
    print("ЦЕНА СТРОК ТИКА — этаж %s, тиков %s, сид %s; тел %.0f → %.0f, твёрдых бодрых %.0f → %.0f; "
          "строк %d, всего %.3f мс на тик%s" % (scene[0], scene[1], scene[2], h1["bodies"], h2["bodies"],
                                               h1["rigids"], h2["rigids"], len(r1), total,
                                               "" if counted else "; счётчика команд нет — показатель по времени"))
    print("  таблица.строка — доля, мс на тик, мкс на тело, тыс. команд на тело | показатель: по телам, по твёрдым"
          " | выделений на тик, байт на тик | первый тик: мс, выделений")
    for key, (ms, commands, allocs, size, first_ms, first_allocs) in sorted(r1.items(), key=lambda kv: -kv[1][0]):
        ms2, commands2 = r2.get(key, (0.0, 0.0))[:2]
        a, b = (commands, commands2) if counted else (ms, ms2)
        print("  %s.%s — %.1f %%, %.4f, %.3f, %.3f | %s, %s | %.3f, %.0f | %.3f, %.0f" % (
            key[0], key[1], 100.0 * ms / total if total else 0.0, ms, ms * 1000.0 / h1["bodies"] if h1["bodies"] else 0.0,
            commands / 1000.0 / h1["bodies"] if h1["bodies"] else 0.0,
            slope(a, b, h1["bodies"], h2["bodies"]), slope(a, b, h1["rigids"], h2["rigids"]),
            allocs, size, first_ms, first_allocs))
    # Строка выделяет память в установившемся тике, если хоть одно выделение пришлось на прогон после первого тика.
    hot = sorted((r[2], "%s.%s" % key) for key, r in r1.items() if r[2] > 0.0)
    print("ВЫДЕЛЕНИЯ ПАМЯТИ В ТИКЕ — строк %d из %d: %s" % (
        len(hot), len(r1), ", ".join("%s %.3f" % (name, n) for n, name in reversed(hot)) or "нет"))
    print("GIGA_TICK_ALLOC rows=%d/%d allocs_per_tick=%.3f bytes_per_tick=%.0f first_tick_allocs=%.0f" % (
        len(hot), len(r1), sum(r[2] for r in r1.values()), sum(r[3] for r in r1.values()),
        sum(r[5] for r in r1.values())))
    return 0


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
