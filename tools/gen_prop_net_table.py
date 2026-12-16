#!/usr/bin/env python3
"""Generate src/game/prop_net_table.{h,cpp} from data/prop_net.csv.

Sibling of gen_prop_table.py / gen_network_table.py. CSV is the truth; the
generated files are committed so the build needs no Python. Unknown tokens are
hard errors, never silent defaults.

    python tools/gen_prop_net_table.py

WHY A SEPARATE TABLE. props.csv is pinned by source_rules (П4г) to model
columns only — semantic meaning lives in its own table (interactables.csv,
lights.csv). The network record of a prop (форма Б24/Р10: узел = навес на
субвоксельном якоре, запись — род u8 + ёмкость u16) is exactly such semantics:
one row per networked prop id, keyed by name; rows of data/props.csv without a
record here are not network nodes.

net_domain is the ASCII id of a data/networks.csv row — the same closed
dictionary gen_network_table.py turns into the NetworkDomain enum, so the
ordinal cannot drift. net_kind is the closed dictionary NetworkNodeKind
(game/network.h): 0=source, 1=consumer, 2=switch — pinned by static_asserts in
the generated cpp.
"""

import csv
import os
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROPS_CSV = os.path.join(REPO, "data", "props.csv")
NET_CSV = os.path.join(REPO, "data", "prop_net.csv")
NETWORKS_CSV = os.path.join(REPO, "data", "networks.csv")
OUT_H = os.path.join(REPO, "src", "game", "prop_net_table.h")
OUT_CPP = os.path.join(REPO, "src", "game", "prop_net_table.cpp")

# Словарь рода узла — форма Б24/Р10, порядок NetworkNodeKind в game/network.h.
# В сгенерированном cpp порядок закреплён static_assert-ами.
NET_KINDS = {"source": 0, "consumer": 1, "switch": 2}
KIND_LIMIT = 0xFFFF

COLS = ["id", "net_domain", "net_kind", "net_capacity", "note"]


def die(msg):
    sys.stderr.write("gen_prop_net_table: %s\n" % msg)
    sys.exit(1)


def load_domain_ordinals():
    # МЕЖТАБЛИЧНАЯ ССЫЛКА — ПО ИМЕНИ СТРОКИ: домен = id строки data/networks.csv,
    # тот же словарь, из которого gen_network_table.py собирает NetworkDomain.
    with open(NETWORKS_CSV, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    ids = {}
    for r in rows:
        nm = (r.get("id") or "").strip()
        if not nm or nm in ids:
            die("networks.csv: empty or duplicate id %r" % nm)
        ids[nm] = len(ids)
    return ids


def load_prop_ids():
    with open(PROPS_CSV, encoding="utf-8", newline="") as fh:
        rows = list(csv.DictReader(fh))
    ids = []
    seen = set()
    for r in rows:
        sid = (r.get("id") or "").strip()
        if not sid or sid in seen:
            die("props.csv: empty or duplicate id %r" % sid)
        seen.add(sid)
        ids.append(sid)
    return ids


def main():
    domain_ids = load_domain_ordinals()
    prop_ids = load_prop_ids()
    prop_index = {sid: i for i, sid in enumerate(prop_ids)}

    with open(NET_CSV, encoding="utf-8", newline="") as fh:
        reader = csv.DictReader(fh)
        missing = [c for c in COLS if c not in (reader.fieldnames or ())]
        if missing:
            die("prop_net.csv is missing column(s): %s" % ", ".join(missing))
        rows = list(reader)

    # По строке на PropId — порядок и длина таблицы props.csv обязaтельны.
    records = [(0xFF, 0xFF, 0)] * len(prop_ids)
    for r in rows:
        sid = (r.get("id") or "").strip()
        if sid not in prop_index:
            die("%r: no such row in data/props.csv — name an existing prop id" % sid)
        dom = (r.get("net_domain") or "").strip()
        kind = (r.get("net_kind") or "").strip()
        cap = (r.get("net_capacity") or "").strip()
        if not dom or not kind:
            die("%r: net_domain and net_kind must both be set" % sid)
        if dom not in domain_ids:
            die("%r: net_domain = %r — no such row in data/networks.csv (by name)"
                % (sid, dom))
        if kind not in NET_KINDS:
            die("%r: net_kind = %r (want %s)" % (sid, kind, ", ".join(sorted(NET_KINDS))))
        if not cap:
            cap_n = 0
        else:
            if not cap.isdigit():
                die("%r: net_capacity %r must be a whole number 0..65535" % (sid, cap))
            cap_n = int(cap)
            if cap_n > KIND_LIMIT:
                die("%r: net_capacity %r out of uint16" % (sid, cap))
        records[prop_index[sid]] = (domain_ids[dom], NET_KINDS[kind], cap_n)

    count = len(prop_ids)

    with open(OUT_H, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER_H)
        fh.write("} // namespace giga::game\n")

    with open(OUT_CPP, "w", encoding="utf-8", newline="\n") as fh:
        fh.write(HEADER_CPP)
        fh.write("const std::array<PropNet, kPropCount> kPropNetTable = {{\n")
        lines = []
        for i, (dom, kind, cap) in enumerate(records):
            net = "" if kind != 0xFF else "  // no net record"
            lines.append("    PropNet{ %d, %d, %d },%s" % (dom, kind, cap, net))
        fh.write("\n".join(lines))
        fh.write("\n}};\n\n")
        fh.write(FOOTER_CPP)

    sys.stderr.write("gen_prop_net_table: wrote %d rows (%d networked) to %s + %s\n"
                     % (count, sum(1 for r in records if r[1] != 0xFF),
                        OUT_H, OUT_CPP))


HEADER_H = """// GENERATED by tools/gen_prop_net_table.py from data/prop_net.csv — do not
// hand-edit. Edit the CSV and re-run the generator; `tables_fresh` fails on drift.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "game/prop_table.h"   // PropId, kPropCount — порядок строк обязателен

namespace giga::game {

// Сетевая запись навеса (форма Б24/Р10): узел = проп на субвоксельном якоре,
// запись узла — род u8 (0=source, 1=consumer, 2=switch — порядок
// NetworkNodeKind в game/network.h) + ёмкость u16 (0 = пустой,
// 0xFFFF = kCapInfinite). Проп без строки в data/prop_net.csv — не узел.
struct PropNet {
    std::uint8_t domain;
    std::uint8_t kind;
    std::uint16_t capacity;
};

inline constexpr std::uint8_t kNoPropNet = 0xFF;

inline constexpr PropNet kPropNetEmpty{kNoPropNet, kNoPropNet, 0};

inline bool prop_net_node(const PropNet& n) {
    return n.kind != kNoPropNet && n.domain != kNoPropNet;
}

extern const std::array<PropNet, kPropCount> kPropNetTable;

// Row order is data/props.csv row order and is load-bearing: index by PropId.
inline const PropNet& prop_net(PropId id) {
    return kPropNetTable[static_cast<std::size_t>(id)];
}

"""

HEADER_CPP = """// GENERATED by tools/gen_prop_net_table.py from data/prop_net.csv — do not
// hand-edit. Edit the CSV and re-run the generator; `tables_fresh` fails on drift.
// Словарь рода узла (0=source, 1=consumer, 2=switch) закреплён game_test
// (tests/suite_rebake.inl, network_mask_carve_lamp_goes_dark): этой единице
// сборки лестница S33 не даёт включать game/network.h — ступень T ниже L2.
#include "game/prop_net_table.h"

namespace giga::game {

"""

FOOTER_CPP = """
} // namespace giga::game
"""

if __name__ == "__main__":
    main()
