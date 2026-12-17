#!/usr/bin/env python3
"""
GigaHrush 2 English Transcreation, AI-Slop & Voiceover Contract Linter.
Checks English localization CSVs against Docs/WRITING_AND_NARRATIVE_BIBLE.md (Part XIX),
engine byte/slot/digit/duplicate contracts, and 1:1 RU source alignment.

Usage:
    python Docs/scripts/lint_english_slop.py
    python Docs/scripts/lint_english_slop.py --strict
    python Docs/scripts/lint_english_slop.py --strict assets/lore/speech_lines_en.csv
"""
import argparse
import csv
import os
import re
import sys
from collections import Counter

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

TARGETS = {
    "assets/lore/speech_lines_en.csv": {
        "ru_path": "data/speech_lines.csv",
        "expected_cols": ["row_idx", "situation", "faction", "text_en"],
        "ru_text_col": "text_ru",
        "en_text_col": "text_en",
        "key_map": [("situation", "situation"), ("faction", "faction")],
        "max_bytes": 140,
        "no_digits": True,
        "no_dupes": True,
        "no_double_quotes": True,
        "check_speech_internal": True,
    },
    "assets/lore/dialogue_nodes_en.csv": {
        "ru_path": "data/dialogue_nodes.csv",
        "expected_cols": ["row_idx", "id", "voice", "en"],
        "ru_text_col": "ru",
        "en_text_col": "en",
        "key_map": [("id", "id"), ("voice", "voice")],
        "max_bytes": 240,
        "no_digits": False,
        "no_dupes": False,
        "no_double_quotes": False,
        "check_speech_internal": False,
    },
    "assets/lore/dialogue_answers_en.csv": {
        "ru_path": "data/dialogue_answers.csv",
        "expected_cols": ["row_idx", "id", "en"],
        "ru_text_col": "ru",
        "en_text_col": "en",
        "key_map": [("id", "node")],
        "max_bytes": 240,
        "no_digits": False,
        "no_dupes": False,
        "no_double_quotes": False,
        "check_speech_internal": False,
    },
}

EXTRA_SPECS = {
    "assets/lore/perks_en.csv": {
        "ru_path": "data/perks.csv",
        "expected_cols": ["id", "name_en", "prev", "effects", "weight", "requires", "note_en"],
        "ru_text_cols": ["name", "note"],
        "en_text_cols": ["name_en", "note_en"],
        "key_map": [
            ("id", "id"),
            ("prev", "prev"),
            ("effects", "effects"),
            ("weight", "weight"),
            ("requires", "requires"),
        ],
        "max_bytes": 240,
        "no_digits": False,
        "no_dupes": False,
        "no_double_quotes": False,
        "check_speech_internal": False,
    },
    "assets/lore/bloknet_feed_en.tsv": {
        "ru_path": "assets/lore/bloknet_feed.tsv",
        "delimiter": "\t",
        "expected_cols": [
            "id",
            "parent_id",
            "category",
            "condition_tag",
            "min_severity",
            "floor_tag",
            "author",
            "title_en",
            "body_en",
        ],
        "ru_text_cols": ["title_ru", "body_ru"],
        "en_text_cols": ["title_en", "body_en"],
        "slot_cols_ru": ["floor_tag", "author", "title_ru", "body_ru"],
        "slot_cols_en": ["floor_tag", "author", "title_en", "body_en"],
        "key_map": [
            ("id", "id"),
            ("parent_id", "parent_id"),
            ("category", "category"),
            ("condition_tag", "condition_tag"),
            ("min_severity", "min_severity"),
        ],
        "max_bytes": 1024,
        "no_digits": False,
        "no_dupes": False,
        "no_double_quotes": False,
        "check_speech_internal": False,
        "check_cyrillic_all_cols": True,
    },
    "assets/lore/bloknet_board_en.tsv": {
        "ru_path": "assets/lore/bloknet_board.tsv",
        "delimiter": "\t",
        "expected_cols": [
            "board",
            "thread_id",
            "parent_id",
            "floor_tag",
            "author_tag",
            "title",
            "body",
        ],
        "ru_text_cols": ["title", "body"],
        "en_text_cols": ["title", "body"],
        "key_map": [
            ("board", "board"),
            ("thread_id", "thread_id"),
            ("parent_id", "parent_id"),
        ],
        "max_bytes": 1024,
        "no_digits": False,
        "no_dupes": False,
        "no_double_quotes": False,
        "check_speech_internal": False,
        "check_cyrillic_all_cols": True,
    },
}

AI_SLOP_WORDS_RE = re.compile(
    r"\b(?:"
    r"delve|delves|delved|delving|tapestry|tapestries|testament|underscore|underscores|underscored|underscoring|"
    r"beacon|beacons|unleash|unleashes|unleashed|unleashing|realm|realms|crucible|labyrinthine|symphony|"
    r"foster|fosters|fostered|fostering|leverage|leverages|leveraged|leveraging|"
    r"facilitate|facilitates|facilitated|facilitating|utilize|utilizes|utilized|utilizing|"
    r"ensure|ensures|ensured|ensuring|seamless|seamlessly|nuanced|intricate|enigmatic|unyielding|relentless|relentlessly|"
    r"embark|embarks|paramount|pivotal|myriad|palpable|kaleidoscope|camaraderie"
    r")\b",
    re.IGNORECASE,
)

AI_SLOP_PHRASES = [
    (re.compile(r"\bwhispers\s+of\b", re.I), "ai-slop: whispers of"),
    (re.compile(r"\bechoes\s+of\b", re.I), "ai-slop: echoes of"),
    (re.compile(r"\bin\s+the\s+shadows\s+of\b", re.I), "ai-slop: in the shadows of"),
    (re.compile(r"\bstark\s+reminder\b", re.I), "ai-slop: stark reminder"),
    (re.compile(r"\bmore\s+than\s+just\b[^.;!?]+(?:—|--|,)\s*it(?:'s|\s+is)\b", re.I), "ai-slop: more than just X — it's Y"),
    (re.compile(r"\bnot\s+just\b[^.;!?]+,\s*it(?:'s|\s+is)\b", re.I), "ai-slop: not just X, it's Y"),
    (re.compile(r"\bit\s+isn't\b[^.;!?]+;\s*it(?:'s|\s+is)\b", re.I), "ai-slop: it isn't X; it's Y"),
    (re.compile(r"\bat\s+its\s+core\b", re.I), "ai-slop: at its core"),
    (re.compile(r"\bserves\s+as\s+a\b", re.I), "ai-slop: serves as a"),
    (re.compile(r"\bstands\s+as\s+a\b", re.I), "ai-slop: stands as a"),
]

KLYUKVA_RE = re.compile(
    r"\b(?:comrades?|babushkas?|blyat|cyka|suka|motherland|matryoshka|balalaika|gulag|kremlin)\b",
    re.IGNORECASE,
)
VODKA_RE = re.compile(r"\bvodka\b", re.IGNORECASE)

MCU_CLICHE_PATTERNS = [
    (re.compile(r"\bcopy\s+that\b", re.I), "mcu/military: copy that"),
    (re.compile(r"\broger\s+that\b", re.I), "mcu/military: roger that"),
    (re.compile(r"\bmoving\s+to\s+intercept\b", re.I), "mcu/military: moving to intercept"),
    (re.compile(r"\byou(?:'ve|\s+have)\s+got\s+to\s+be\s+kidding\b", re.I), "mcu: you've got to be kidding"),
    (re.compile(r"\bthat\s+just\s+happened\b", re.I), "mcu: that just happened"),
    (re.compile(r"\blet(?:'s|\s+us)\s+do\s+this\b", re.I), "mcu: let's do this"),
    (re.compile(r"\bnever\s+better\b", re.I), "mcu: never better"),
    (re.compile(r"\bwe(?:'re|\s+are)\s+(?:gonna|going\s+to)\s+get\s+through\s+this\b", re.I), "mcu: get through this"),
    (re.compile(r"\bsounds\s+like\s+a\s+plan\b", re.I), "mcu: sounds like a plan"),
    (re.compile(r"\bi(?:'ve|\s+have)\s+got\s+your\s+back\b", re.I), "mcu: got your back"),
    (re.compile(r"\bno\s+time\s+to\s+explain\b", re.I), "mcu: no time to explain"),
    (re.compile(r"\bwe(?:'ve|\s+have)\s+got\s+company\b", re.I), "mcu: got company"),
    (re.compile(r"\block\s+and\s+load\b", re.I), "mcu/military: lock and load"),
    (re.compile(r"\boscar\s+mike\b", re.I), "mcu/military: oscar mike"),
    (re.compile(r"\btango\s+down\b", re.I), "mcu/military: tango down"),
    (re.compile(r"\btangos\b", re.I), "mcu/military: tangos"),
    (re.compile(r"\bhostiles\b", re.I), "mcu/military: hostiles"),
]

TTS_ABBREV_RE = re.compile(r"\b(?:etc\.|e\.g\.|i\.e\.|approx\.|lvl\b)", re.IGNORECASE)
BROKEN_ITEM_ARTICLE_RE = re.compile(r"\b(?:a|an)\s+\{item\}", re.IGNORECASE)

GLOSSARY_BAN_PATTERNS = [
    (re.compile(r"\bself[- ]assembly\b", re.I), "glossary: use Samosbor (not Self-Assembly)"),
    (re.compile(r"\bauto[- ]gathering\b", re.I), "glossary: use Samosbor (not Auto-Gathering)"),
    (re.compile(r"\bgiga[- ]khrushchevka\b", re.I), "glossary: use GigaHrush / The Block"),
    (re.compile(r"\bsoviet\s+tower\b", re.I), "glossary: use GigaHrush / The Block"),
    (re.compile(r"\bfloor\s*#-?\d+\b", re.I), "glossary: no 'Floor #N' in-world"),
    (re.compile(r"\bzone\s+\d+\b", re.I), "glossary: no 'Zone N' in-world"),
    (re.compile(r"\bsafety\s+door\b", re.I), "glossary: use Blast Door / Hermetic Door / seal"),
    (re.compile(r"\bmetal\s+gate\b", re.I), "glossary: use Blast Door / Hermetic Door / seal"),
    (re.compile(r"\braiders?\b", re.I), "glossary: use Ferals / Scavs / Strays (not Raiders)"),
    (re.compile(r"\bbandits?\b", re.I), "glossary: use Ferals / Scavs / Strays (not Bandits)"),
    (re.compile(r"\bice\s+dungeon\b", re.I), "glossary: use Cold Vault / Cryo Block"),
    (re.compile(r"\bmeat\s+room\b", re.I), "glossary: use Abattoir / Hook Floor"),
    (re.compile(r"\bdry\s+cleaners?\b", re.I), "glossary: use Washhouse / Decon Laundry"),
    (re.compile(r"\bshop\s+hub\b", re.I), "glossary: use Market / Barter Floor"),
    (re.compile(r"\bfurnace\s+level\b", re.I), "glossary: use Boiler Room / Heat Plant"),
    (re.compile(r"\bwind\s+level\b", re.I), "glossary: use Air Shaft / Vent Tower"),
    (re.compile(r"\bsatanists?\b", re.I), "glossary: use Wall-Touched / Cultists"),
    (re.compile(r"\bdark\s+brotherhood\b", re.I), "glossary: use Wall-Touched / Cultists"),
]

META_JARGON_RE = re.compile(
    r"(?:#-?\d+\b|\bT[123]\b|\bS[123]\b|\bE[0-4]\b|\bloot(?:ing|ed|s)?\b|\bspawn(?:ing|ed|s)?\b|\bbuff(?:s|ed)?\b|\bdebuff(?:s|ed)?\b|\bquests?\b|\bnpcs?\b|\btoroid\b|\blayerid\b|\bvoxels?\b)",
    re.IGNORECASE,
)
SPEECH_INTERNAL_RE = re.compile(r"\b(?:seed|toroid|layerid|voxel)\b", re.IGNORECASE)
CYRILLIC_RE = re.compile(r"[А-Яа-яЁё]")
SLOT_RE = re.compile(r"\{([^{}]*)\}")
CAPS_PHRASE_RE = re.compile(r"\b[A-Z]{3,}(?:\s+[A-Z]{3,})+\b")
CAPS_LONG_WORD_RE = re.compile(r"\b[A-Z]{5,}\b")
ALLOWED_CAPS_WORDS = {"GUSL", "BSHU", "EPSN"}


def normalize_rel(path: str) -> str:
    abs_p = os.path.abspath(path)
    try:
        rel = os.path.relpath(abs_p, REPO_ROOT)
    except ValueError:
        rel = path
    return rel.replace("\\", "/")


def resolve_spec(path: str):
    rel = normalize_rel(path)
    is_tsv = rel.lower().endswith(".tsv")
    for table in (TARGETS, EXTRA_SPECS):
        for k, spec in table.items():
            if rel == k or rel.endswith("/" + k):
                return rel, spec
    return rel, {
        "ru_path": None,
        "delimiter": "\t" if is_tsv else ",",
        "expected_cols": None,
        "ru_text_col": None,
        "en_text_col": None,
        "key_map": [],
        "max_bytes": 1024 if is_tsv else 240,
        "no_digits": False,
        "no_dupes": False,
        "no_double_quotes": False,
        "check_speech_internal": False,
        "check_cyrillic_all_cols": is_tsv,
    }


def _open_table_reader(f, is_tsv: bool, delimiter: str):
    if is_tsv or delimiter == "\t":
        return csv.reader(f, delimiter="\t", quoting=csv.QUOTE_NONE)
    return csv.reader(f, delimiter=delimiter)


def _read_dict_rows(path: str, is_tsv: bool):
    with open(path, "r", encoding="utf-8", newline="") as rf:
        reader = _open_table_reader(rf, is_tsv, "\t" if is_tsv else ",")
        hdr = next(reader, None)
        if not hdr:
            return []
        return [dict(zip(hdr, row)) for row in reader if len(row) == len(hdr)]


def lint_file(path: str, strict: bool = False) -> int:
    if not os.path.exists(path):
        print(f"[ERROR] missing file: {path}")
        return 1

    rel, spec = resolve_spec(path)
    is_tsv = rel.lower().endswith(".tsv") or spec.get("delimiter") == "\t"
    delimiter = spec.get("delimiter", "\t" if is_tsv else ",")

    ru_rows = None
    if spec["ru_path"]:
        ru_abs = os.path.join(REPO_ROOT, spec["ru_path"])
        if os.path.exists(ru_abs):
            ru_rows = _read_dict_rows(ru_abs, ru_abs.lower().endswith(".tsv"))

    struct_hits = []
    slot_hits = []
    byte_hits = []
    digit_hits = []
    quote_hits = []
    dupe_hits = []
    cyrillic_hits = []
    ai_hits = []
    klyukva_hits = []
    mcu_hits = []
    glossary_hits = []
    meta_hits = []
    caps_hits = []
    clone_hits = []
    vodka_count = 0
    node_voices = {}

    em_dash = 0
    qmark = 0
    ellipsis = 0
    non_empty = 0
    seen_norm = {}

    with open(path, "r", encoding="utf-8", newline="") as ef:
        reader = _open_table_reader(ef, is_tsv, delimiter)
        header = next(reader, None)
        if header is None:
            print(f"[ERROR] {rel}: empty table")
            return 1
        expected_cols = spec["expected_cols"]
        if expected_cols and header != expected_cols:
            struct_hits.append((1, f"header {header!r} != expected {expected_cols!r}"))
        en_text_cols = spec.get("en_text_cols")
        if en_text_cols:
            text_col_indices = [header.index(c) for c in en_text_cols if c in header]
            if not text_col_indices:
                text_col_indices = [len(header) - 1]
        else:
            en_col = spec.get("en_text_col")
            en_col_idx = header.index(en_col) if en_col in header else len(header) - 1
            text_col_indices = [en_col_idx]
        expected_len = len(expected_cols) if expected_cols else len(header)

        en_rows = []
        for line_no, raw_row in enumerate(reader, start=2):
            if len(raw_row) != expected_len:
                struct_hits.append((line_no, f"column count {len(raw_row)} != {expected_len}"))
                continue
            for cell in raw_row:
                if "\n" in cell or "\r" in cell:
                    struct_hits.append((line_no, "embedded newline in field"))
            row_dict = dict(zip(header, raw_row))
            cell_texts = [raw_row[i] for i in text_col_indices]
            en_rows.append((line_no, row_dict, cell_texts))

    if ru_rows is not None and len(en_rows) != len(ru_rows):
        struct_hits.append((0, f"row count {len(en_rows)} != RU count {len(ru_rows)}"))

    ru_text_cols = spec.get("ru_text_cols") or ([spec["ru_text_col"]] if spec.get("ru_text_col") else [])
    en_text_col_names = spec.get("en_text_cols") or ([spec["en_text_col"]] if spec.get("en_text_col") else [])
    slot_cols_ru = spec.get("slot_cols_ru") or ru_text_cols
    slot_cols_en = spec.get("slot_cols_en") or en_text_col_names

    for idx, (line_no, row_dict, cell_texts) in enumerate(en_rows):
        stripped_cells = [c.strip() for c in cell_texts]
        text = " ".join(c for c in stripped_cells if c)
        if "row_idx" in row_dict:
            if row_dict["row_idx"].strip() != str(idx):
                struct_hits.append((line_no, f"row_idx {row_dict['row_idx']!r} != {idx}"))

        ru_row = ru_rows[idx] if (ru_rows is not None and idx < len(ru_rows)) else None
        if ru_row is not None:
            for en_k, ru_k in spec["key_map"]:
                ev = (row_dict.get(en_k) or "").strip()
                rv = (ru_row.get(ru_k) or "").strip()
                if ev != rv:
                    struct_hits.append((line_no, f"key {en_k}={ev!r} != RU {ru_k}={rv!r}"))
            if len(ru_text_cols) == len(stripped_cells):
                for rc_name, en_val in zip(ru_text_cols, stripped_cells):
                    ru_val = (ru_row.get(rc_name) or "").strip()
                    if bool(ru_val) != bool(en_val):
                        struct_hits.append(
                            (line_no, f"empty mismatch ({rc_name}): RU empty={not ru_val}, EN empty={not en_val}")
                        )
            elif ru_text_cols:
                ru_joined = " ".join((ru_row.get(c) or "").strip() for c in ru_text_cols).strip()
                if bool(ru_joined) != bool(text):
                    struct_hits.append((line_no, f"empty mismatch: RU empty={not ru_joined}, EN empty={not text}"))

        if spec.get("check_cyrillic_all_cols"):
            full_row_text = " ".join(row_dict.values())
            if CYRILLIC_RE.search(full_row_text):
                cyrillic_hits.append((line_no, full_row_text[:90]))

        if not text:
            continue
        non_empty += 1

        # Byte limit per checked text cell
        for cell_val in stripped_cells:
            if not cell_val:
                continue
            nbytes = len(cell_val.encode("utf-8"))
            if nbytes > spec["max_bytes"]:
                byte_hits.append((line_no, nbytes, cell_val[:90]))

        # Slots 1:1 parity
        en_slot_src = (
            " ".join((row_dict.get(c) or "") for c in slot_cols_en) if slot_cols_en else text
        )
        en_slots = Counter(SLOT_RE.findall(en_slot_src))
        if ru_row is not None and slot_cols_ru:
            ru_slot_src = " ".join((ru_row.get(c) or "") for c in slot_cols_ru)
            ru_slots = Counter(SLOT_RE.findall(ru_slot_src))
            if en_slots != ru_slots:
                slot_hits.append((line_no, f"EN slots {dict(en_slots)} != RU slots {dict(ru_slots)}", text[:80]))
        if re.search(r"[{}]", SLOT_RE.sub("", en_slot_src)):
            slot_hits.append((line_no, "stray brace", text[:80]))

        # Digits & quotes & duplicates
        if spec["no_digits"] and re.search(r"[0-9]", text):
            digit_hits.append((line_no, text[:90]))
        if spec["no_double_quotes"] and '"' in text:
            quote_hits.append((line_no, text[:90]))
        if spec["no_dupes"]:
            norm = re.sub(r"\s+", " ", text.lower())
            if norm in seen_norm:
                dupe_hits.append((line_no, seen_norm[norm], text[:90]))
            else:
                seen_norm[norm] = line_no

        # Cyrillic leakage
        if not spec.get("check_cyrillic_all_cols") and CYRILLIC_RE.search(text):
            cyrillic_hits.append((line_no, text[:90]))

        # Rhythm stats
        if "—" in text or "--" in text:
            em_dash += 1
        if "?" in text:
            qmark += 1
        if "..." in text or "…" in text:
            ellipsis += 1

        # AI slop
        for m in AI_SLOP_WORDS_RE.finditer(text):
            ai_hits.append((line_no, f"word:{m.group(0)}", text[:90]))
        for rx, lbl in AI_SLOP_PHRASES:
            if rx.search(text):
                ai_hits.append((line_no, lbl, text[:90]))

        # Klyukva
        for m in KLYUKVA_RE.finditer(text):
            klyukva_hits.append((line_no, m.group(0), text[:90]))
        vodka_count += len(VODKA_RE.findall(text))

        # MCU / US-military clichés
        for rx, lbl in MCU_CLICHE_PATTERNS:
            if rx.search(text):
                mcu_hits.append((line_no, lbl, text[:90]))

        # Glossary violations
        for rx, lbl in GLOSSARY_BAN_PATTERNS:
            if rx.search(text):
                glossary_hits.append((line_no, lbl, text[:90]))

        # Meta-jargon & engine internals
        for m in META_JARGON_RE.finditer(text):
            meta_hits.append((line_no, m.group(0), text[:90]))
        for m in TTS_ABBREV_RE.finditer(text):
            meta_hits.append((line_no, f"abbrev:{m.group(0)}", text[:90]))
        for m in BROKEN_ITEM_ARTICLE_RE.finditer(text):
            slot_hits.append((line_no, f"broken article before {{item}}: {m.group(0)}", text[:80]))
        if spec["check_speech_internal"]:
            for m in SPEECH_INTERNAL_RE.finditer(text):
                meta_hits.append((line_no, f"internal:{m.group(0)}", text[:90]))

        # ALL-CAPS check for TTS safety
        text_no_slots = SLOT_RE.sub("", text)
        m_caps = CAPS_PHRASE_RE.search(text_no_slots)
        if m_caps:
            caps_hits.append((line_no, m_caps.group(0), text[:90]))
        else:
            for m_w in CAPS_LONG_WORD_RE.finditer(text_no_slots):
                if m_w.group(0) not in ALLOWED_CAPS_WORDS:
                    caps_hits.append((line_no, m_w.group(0), text[:90]))

        # Track faction variants per node id for cross-faction clone detection
        if "id" in row_dict and "voice" in row_dict:
            v_name = row_dict["voice"].strip()
            if v_name:
                nid = row_dict["id"].strip()
                toks = {w for w in re.findall(r"[a-z']+", text_no_slots.lower()) if len(w) >= 3}
                node_voices.setdefault(nid, []).append((line_no, v_name, toks, text[:70]))

    for nid, entries in node_voices.items():
        for i in range(len(entries)):
            ln1, v1, t1, s1 = entries[i]
            if len(t1) < 4:
                continue
            for j in range(i + 1, len(entries)):
                ln2, v2, t2, s2 = entries[j]
                if len(t2) < 4:
                    continue
                union = len(t1 | t2)
                jac = (len(t1 & t2) / union) if union else 0.0
                if jac >= 0.72:
                    clone_hits.append((ln1, ln2, f"{nid}:{v1}/{v2} jac={jac:.2f}", s1, s2))

    n = max(non_empty, 1)
    p_dash = 100.0 * em_dash / n
    p_q = 100.0 * qmark / n
    p_ell = 100.0 * ellipsis / n
    vodka_excess = max(0, vodka_count - 2)

    score = (
        max(0.0, p_dash - 12.0) * 1.5
        + len(ai_hits) * 3.0
        + len(klyukva_hits) * 4.0
        + vodka_excess * 3.0
        + len(mcu_hits) * 4.0
        + len(glossary_hits) * 3.0
        + len(meta_hits) * 3.0
        + len(caps_hits) * 2.0
        + len(cyrillic_hits) * 5.0
        + len(struct_hits) * 5.0
        + len(slot_hits) * 5.0
        + len(byte_hits) * 5.0
        + len(digit_hits) * 5.0
        + len(quote_hits) * 3.0
        + len(dupe_hits) * 5.0
        + len(clone_hits) * 2.0
    )

    hard_errors = (
        len(struct_hits)
        + len(slot_hits)
        + len(byte_hits)
        + len(digit_hits)
        + len(quote_hits)
        + len(dupe_hits)
        + len(cyrillic_hits)
        + len(ai_hits)
        + len(klyukva_hits)
        + vodka_excess
        + len(mcu_hits)
        + len(glossary_hits)
        + len(meta_hits)
        + len(caps_hits)
        + len(clone_hits)
    )

    print(f"=== {rel} (rows={len(en_rows)}, non_empty={non_empty}) | SLOP_SCORE={score:.1f} (target < 3.0) ===")
    print(
        f"  em_dash: {em_dash} ({p_dash:.1f}% vs <=12%) | ?={p_q:.1f}% | ...={p_ell:.1f}% | vodka={vodka_count}"
    )
    print(
        f"  HARD_ERRORS={hard_errors}: struct={len(struct_hits)} | slots={len(slot_hits)} | "
        f"bytes>{spec['max_bytes']}={len(byte_hits)} | digits={len(digit_hits)} | quotes={len(quote_hits)} | "
        f"dupes={len(dupe_hits)} | cyrillic={len(cyrillic_hits)} | faction_clones={len(clone_hits)}"
    )
    print(
        f"  STYLE_ERRORS: ai_slop={len(ai_hits)} | klyukva={len(klyukva_hits)} | "
        f"mcu={len(mcu_hits)} | glossary={len(glossary_hits)} | meta={len(meta_hits)} | all_caps={len(caps_hits)}"
    )

    def show_samples(name, items):
        if items:
            print(f"  sample {name}:")
            for item in items[:6]:
                print("   ", item)

    show_samples("struct", struct_hits)
    show_samples("slots", slot_hits)
    show_samples("bytes", byte_hits)
    show_samples("digits", digit_hits)
    show_samples("quotes", quote_hits)
    show_samples("dupes", dupe_hits)
    show_samples("cyrillic", cyrillic_hits)
    show_samples("ai_slop", ai_hits)
    show_samples("klyukva", klyukva_hits)
    show_samples("mcu", mcu_hits)
    show_samples("glossary", glossary_hits)
    show_samples("meta", meta_hits)
    show_samples("all_caps", caps_hits)
    show_samples("faction_clones", clone_hits)

    if strict and (hard_errors > 0 or p_dash > 12.0 or score >= 3.0):
        return 1
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Lint GigaHrush 2 English transcreation CSVs.")
    ap.add_argument("files", nargs="*", help="CSV files to lint (default: all 3 EN localization CSVs)")
    ap.add_argument("--strict", action="store_true", help="Exit 1 on any hard error or threshold breach")
    args = ap.parse_args()

    files = args.files if args.files else [os.path.join(REPO_ROOT, p) for p in TARGETS]
    rc = 0
    for p in files:
        rc |= lint_file(p, strict=args.strict)
    return rc


if __name__ == "__main__":
    sys.exit(main())
