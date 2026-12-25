#!/usr/bin/env python3
"""Generate src/game/pose_table.h from data/poses.csv.

ПОЗА (CANON S28.7, core-closure.md Б25 Я4б): строка сама называет свои сегменты и их
углы. `id` называют `actions.csv:pose` (у действия с глаголом — сам глагол) и
`items.csv:carry`. Порядок строк — номер позы.

`segs` — ключи через `;`, каждый `фаза: сегменты`: с этой доли окна мотор ведёт тело в эти
углы, ход между ключами — его же, кончилось окно — ведёт к удержанию. Один ключ пишут без
фазы.
Сегменты — через `|`, каждый `водитель[:n]=pitch[/yaw[/swing[/look]]]` (задать
местный поворот) или `водитель[:n]→водитель[:m]` (навести ось сегмента на узел своего
дерева — Б25, второе слово позы):
  водитель — значение закрытого словаря `data/prop_forms.csv:role` (core, rigid, sense,
  grasp, support, chain); без номера — все сегменты этого водителя;
  `:n` — только у водителя с гнёздами: номер гнезда, считая от гнезда, которое держит
  вещь (вход позы, не строка): `grasp:0` — держащая рука, `grasp:1` — следующая;
  pitch — рад: у корпуса и головы плюс — наклон вперёд, у руки минус — подъём вперёд и
  вверх, у ноги минус — подгиб, плюс — отвод назад;
  yaw — рад к оси тела (у боковых сегментов — зеркально по стороне сустава);
  swing — рад, размах качания (`cycle_freq` качаний за окно; 0 — тело не качается);
  look — доля наклона взгляда, на которую сегмент идёт за ним (1 — целиком).
Пропущенные хвостовые числа — нули.
Наведение: ось сегмента (от сустава к дальнему концу) смотрит на дальний конец целевого
узла той же формы; `:m` у цели считается от держащего гнезда, как и `:n` у источника
(`grasp:1→grasp:0` — вторая рука на кисть держащей). Углы наведённого сегмента
выводит ядро из позы цели; чисел у него нет.

Отказы: дубль или не-идентификатор `id`; сегмент не по грамматике; водитель не из
словаря; номер у водителя без гнёзд или за числом гнёзд формы; угол вне ±π; `look` вне
±2; цель наведения — сам сегмент или водитель с гнёздами без номера; ключ пуст, первый
не с нуля, фазы не растут или вышли за окно.

    python tools/gen_pose_table.py
"""

import csv
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gen_prop_form_table import ROLES  # noqa: E402  закрытый словарь водителей формы

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CSV_PATH = os.path.join(REPO, "data", "poses.csv")
FORMS_CSV = os.path.join(REPO, "data", "prop_forms.csv")
OUT_H = os.path.join(REPO, "src", "game", "pose_table.h")

COLS = ["id", "segs", "cycle_freq", "note"]
PI = 3.14159265
NUM = r"-?\d+(?:\.\d+)?"
SEG_RE = re.compile(r"([a-z]+)(?::(\d+))?=(%s)(?:/(%s))?(?:/(%s))?(?:/(%s))?$"
                    % (NUM, NUM, NUM, NUM))
KEY_RE = re.compile(r"\s*(\d(?:\.\d+)?):\s+(\S.*)$")
AIM_RE = re.compile(r"([a-z]+)(?::(\d+))?→([a-z]+)(?::(\d+))?$")


def die(msg):
    sys.stderr.write("gen_pose_table: %s\n" % msg)
    sys.exit(1)


def camel(ident):
    return "".join(p.capitalize() for p in ident.split("_"))


def socket_drivers():
    """Водители, у сегментов которых есть гнёзда, и наибольшее число гнёзд одной формы."""
    with open(FORMS_CSV, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    drivers = set()
    per_form = {}
    for r in rows:
        sock = (r["socket"] or "").strip()
        if sock:
            drivers.add(r["role"].strip())
            per_form.setdefault(r["form"].strip(), set()).add(int(sock))
    return drivers, max((len(v) for v in per_form.values()), default=0)


def check_driver(where, drv, num, drivers, most):
    if drv not in ROLES:
        die("%s: driver %r — one of %s (data/prop_forms.csv:role)"
            % (where, drv, "|".join(ROLES)))
    if num is not None:
        if drv not in drivers:
            die("%s: %s has no sockets in data/prop_forms.csv — drop :%s" % (where, drv, num))
        if int(num) >= most:
            die("%s: %s:%s — forms have at most %d sockets" % (where, drv, num, most))


def parse_segs(where, text, drivers, most):
    segs = []
    if not text:
        return segs
    for part in text.split("|"):
        a = AIM_RE.match(part.strip())
        if a:
            drv, num, tdrv, tnum = a.groups()
            check_driver(where, drv, num, drivers, most)
            check_driver(where, tdrv, tnum, drivers, most)
            if tdrv in drivers and tnum is None:
                die("%s: %s — target %s has sockets, name one: %s:n" % (where, part, tdrv, tdrv))
            if (drv, num) == (tdrv, tnum):
                die("%s: %s aims at itself" % (where, part))
            segs.append((drv, num, ["0", "0", "0", "0"], (tdrv, tnum)))
            continue
        m = SEG_RE.match(part.strip())
        if not m:
            die("%s: segment %r — want driver[:n]=pitch[/yaw[/swing[/look]]] "
                "or driver[:n]→driver[:m]" % (where, part))
        drv, num, *vals = m.groups()
        check_driver(where, drv, num, drivers, most)
        vals = [v if v is not None else "0" for v in vals]
        for name, v in zip(("pitch", "yaw", "swing"), vals[:3]):
            if abs(float(v)) > PI:
                die("%s: %s %s %s is beyond ±π rad" % (where, part, name, v))
        if abs(float(vals[3])) > 2.0:
            die("%s: %s look %s is beyond ±2" % (where, part, vals[3]))
        segs.append((drv, num, vals, None))
    return segs


def parse_keys(where, text, drivers, most):
    """Ключи строки: [(фаза в тысячных окна, сегменты), ...]."""
    parts = text.split(";")
    if len(parts) == 1:
        return [(0, parse_segs(where, text, drivers, most))]
    keys = []
    for part in parts:
        m = KEY_RE.match(part)
        if not m:
            die("%s: key %r — want phase: segments" % (where, part))
        phase = round(float(m.group(1)) * 1000.0)
        if phase >= 1000 or (phase <= keys[-1][0] if keys else phase != 0):
            die("%s: key %r — phases start at 0, grow and stay below 1" % (where, part))
        keys.append((phase, parse_segs(where, m.group(2).strip(), drivers, most)))
    return keys


def load_rows():
    with open(CSV_PATH, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        if reader.fieldnames != COLS:
            die("header must be %s, got %s" % (",".join(COLS), reader.fieldnames))
        rows = list(reader)
    if not rows:
        die("no rows")
    if len(rows) > 255:
        die("%d rows — the pose number is one byte" % len(rows))
    drivers, most = socket_drivers()
    seen = set()
    for i, r in enumerate(rows, start=2):
        pid = (r["id"] or "").strip()
        if not re.fullmatch(r"[a-z][a-z0-9_]*", pid):
            die("row %d: id %r is not a snake_case identifier" % (i, pid))
        if pid in seen:
            die("row %d: duplicate id %r" % (i, pid))
        seen.add(pid)
        r["id"] = pid
        where = "row %d (%s)" % (i, pid)
        r["keys"] = parse_keys(where, (r["segs"] or "").strip(), drivers, most)
        raw = (r["cycle_freq"] or "").strip()
        if not re.fullmatch(r"\d+\.\d+", raw) or not (0.0 <= float(raw) <= 16.0):
            die("%s: cycle_freq %r — a decimal in [0..16]" % (where, raw))
        r["cycle_freq"] = raw
        r["note"] = (r["note"] or "").strip()
    return rows


def load_poses():
    """Словарь поз для генераторов, называющих позу: имя строки -> перечислитель PoseId."""
    return {r["id"]: camel(r["id"]) for r in load_rows()}


def lit(text):
    return repr(float(text)) + "f"


def sock_lit(num):
    return ("%su" % num) if num is not None else "kPoseEverySocket"


def main():
    rows = load_rows()
    max_segs = max(1, max(len(segs) for r in rows for _, segs in r["keys"]))
    max_keys = max(len(r["keys"]) for r in rows)

    L = []
    L.append("// GENERATED by tools/gen_pose_table.py from data/poses.csv — do not")
    L.append("// hand-edit. Edit the CSV and re-run the generator; `tables_fresh`")
    L.append("// fails on drift.")
    L.append("#pragma once")
    L.append("")
    L.append("#include <cstddef>")
    L.append("#include <cstdint>")
    L.append("")
    L.append("#include \"game/prop_form_table.h\"")
    L.append("")
    L.append("namespace giga::game {")
    L.append("")
    L.append("// Номер гнезда у сегмента позы не задан — все сегменты его водителя.")
    L.append("inline constexpr std::uint8_t kPoseEverySocket = 0xFFu;")
    L.append("inline constexpr std::size_t kPoseMaxSegs = %du;" % max_segs)
    L.append("inline constexpr std::size_t kPoseMaxKeys = %du;" % max_keys)
    L.append("")
    L.append("struct PoseSeg {")
    L.append("    FormRole driver = FormRole::Count;")
    L.append("    std::uint8_t socket = kPoseEverySocket; // от гнезда, держащего вещь")
    L.append("    float pitch = 0.0f; // рад: корпус и голова + вперёд, рука - вперёд и вверх")
    L.append("    float yaw = 0.0f;   // рад к оси тела, у боковых сегментов зеркально")
    L.append("    float swing = 0.0f; // рад, размах качания")
    L.append("    float look = 0.0f;  // доля наклона взгляда, на которую сегмент идёт за ним")
    L.append("    FormRole aim = FormRole::Count; // наведение: водитель цели, Count — углы строки")
    L.append("    std::uint8_t aimSocket = kPoseEverySocket; // гнездо цели от держащего вещь")
    L.append("};")
    L.append("")
    L.append("struct PoseKey {")
    L.append("    PoseSeg seg[kPoseMaxSegs]{};")
    L.append("    std::uint16_t phaseE3 = 0; // доля окна, с которой ключ ведёт тело")
    L.append("    std::uint8_t segCount = 0;")
    L.append("};")
    L.append("")
    L.append("struct PoseDef {")
    L.append("    PoseKey key[kPoseMaxKeys]{};")
    L.append("    std::uint8_t keyCount = 0;")
    L.append("    float cycleFreq = 0.0f; // качаний за окно")
    L.append("};")
    L.append("")
    L.append("enum class PoseId : std::uint8_t {")
    for k, r in enumerate(rows):
        L.append("    %s = %d," % (camel(r["id"]), k))
    L.append("    Count")
    L.append("};")
    L.append("inline constexpr std::size_t kPoseCount = %du;" % len(rows))
    L.append("")
    L.append("inline constexpr PoseDef kPoseTable[kPoseCount] = {")
    for r in rows:
        keys = []
        for phase, segs in r["keys"]:
            cells = []
            for drv, num, vals, aim in segs:
                cells.append("{FormRole::%s, %s, %s, %s, %s, %s, FormRole::%s, %s}"
                             % (camel(drv), sock_lit(num),
                                lit(vals[0]), lit(vals[1]), lit(vals[2]), lit(vals[3]),
                                camel(aim[0]) if aim else "Count",
                                sock_lit(aim[1] if aim else None)))
            keys.append("{{%s}, %d, %d}" % (", ".join(cells), phase, len(segs)))
        tail = ("  // " + r["id"] + (": " + r["note"] if r["note"] else ""))
        L.append("    {{%s}, %d, %sf},%s" % (", ".join(keys), len(keys), r["cycle_freq"], tail))
    L.append("};")
    L.append("")
    L.append("} // namespace giga::game")
    text = "\n".join(L) + "\n"
    with open(OUT_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(text)
    sys.stderr.write("gen_pose_table: %d poses -> %s\n" % (len(rows), os.path.relpath(OUT_H, REPO)))


if __name__ == "__main__":
    main()
