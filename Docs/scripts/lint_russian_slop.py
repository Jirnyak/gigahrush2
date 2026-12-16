#!/usr/bin/env python3
"""
GigaHrush 2 Russian AI-Slop & Narrative Quality Linter.
Checks data/*.csv and assets/lore/*.tsv against Docs/WRITING_AND_NARRATIVE_BIBLE.md.
Usage:
    python Docs/scripts/lint_russian_slop.py
    python Docs/scripts/lint_russian_slop.py data/speech_lines.csv
    python Docs/scripts/lint_russian_slop.py --strict data/dialogue_nodes.csv
"""
import argparse
import csv
import os
import re
import sys
from collections import Counter

TARGETS = [
    ("data/speech_lines.csv", ",", 2, True),
    ("data/dialogue_nodes.csv", ",", 4, False),
    ("data/dialogue_answers.csv", ",", 1, False),
    ("assets/lore/bloknet_board.tsv", "\t", 6, False),
    ("assets/lore/bloknet_feed.tsv", "\t", 8, False),
]

META_JARGON_RE = re.compile(
    r"(?:#-?\d+\b|\b[ТT][123]\b|\bS[123]\b|\bE[0-4]\b|\bлут\w*|\bспавн\w*|\bбафф\w*|\bдебафф\w*|\bквест\w*|\bкрафт\w*|\bнпс\b|\bмоб\w*)",
    re.IGNORECASE,
)

HARD_BANNED_PHRASES = [
    (re.compile(r"говори\s+коротко", re.I), "cliche: говори коротко"),
    (re.compile(r"докладывай\s+коротко", re.I), "cliche: докладывай коротко"),
    (re.compile(r"времени\s+в\s+обрез", re.I), "cliche: времени в обрез"),
    (re.compile(r"про\s+что\s+хочешь\s+знать", re.I), "cliche: про что хочешь знать"),
    (re.compile(r"о\s+чём\s+хочешь\s+слышать", re.I), "cliche: о чём хочешь слышать"),
    (re.compile(r"сектор\s+на\s+контроле", re.I), "cliche: сектор на контроле"),
    (re.compile(r"обходится\s+дорого", re.I), "cliche: обходится дорого"),
    (re.compile(r"обычно\s+это\s+перед\s+бедой", re.I), "cliche: перед бедой"),
    (re.compile(r"кто\s+вернулся\s*[—-]\s*тот\s+богат", re.I), "cliche: кто вернулся — тот богат"),
    (re.compile(r"лучше\s+не\s+задерживаться", re.I), "cliche: лучше не задерживаться"),
    (re.compile(r"хорошего\s+здесь\s+мало", re.I), "cliche: хорошего здесь мало"),
    (re.compile(r"при\s+достаточной\s+силе", re.I), "cliche: учебник (при достаточной силе)"),
    (re.compile(r"вскрывается\s+механически", re.I), "cliche: учебник (вскрывается механически)"),
    (re.compile(r"здоровый\s+ты\s+бугай", re.I), "cliche: карикатура (здоровый ты бугай)"),
    (re.compile(r"дело\s+не\s+в\s+[^,.;!?]+,\s*а\s+в", re.I), "llm-formula: дело не в X, а в Y"),
    (re.compile(r"это\s+не\s+просто\s+", re.I), "llm-formula: это не просто X"),
]

SMELL_PAIR_RE = re.compile(
    r"(?:пахнет|тянет|несёт)\s+[а-яё\-]+(?:\s+[а-яё\-]+){0,2}\s+и\s+[а-яё\-]+",
    re.IGNORECASE,
)
HAIKU_2SENT_RE = re.compile(r"^[^.!?]{5,42}\.\s+[^.!?]{4,36}\.$")
ZNACHIT_RE = re.compile(r"(?:,\s*значит\s*,|\.\s*Значит,)", re.IGNORECASE)
NE_X_A_Y_RE = re.compile(r"\bне\s+[^,.;!?]{2,32},\s*а\s+", re.IGNORECASE)
CRUTCH_WORDS = [
    "стояк",
    "талон",
    "печат",
    "жэк",
    "ведро",
    "протокол",
    "резинк",
    "хлорк",
    "ржавчин",
]


def detect_spec(path: str):
    norm = path.replace("\\", "/")
    for rel, sep, col, no_digits in TARGETS:
        if norm.endswith(rel):
            return sep, col, no_digits
    if norm.endswith(".tsv"):
        return "\t", -1, False
    return ",", -1, False


def lint_file(path: str, strict: bool = False) -> int:
    if not os.path.exists(path):
        print(f"[SKIP] missing: {path}")
        return 0
    sep, col, no_digits = detect_spec(path)
    rows = []
    with open(path, "r", encoding="utf-8", newline="") as f:
        reader = csv.reader(f, delimiter=sep)
        header = next(reader, None)
        if header is None:
            return 0
        if col < 0:
            for cand in ("text_ru", "ru", "body_ru", "body", "text"):
                if cand in header:
                    col = header.index(cand)
                    break
            if col < 0:
                col = len(header) - 1
        for line_no, row in enumerate(reader, start=2):
            if len(row) > col:
                text = row[col].strip()
                if text and not text.startswith("{"):
                    rows.append((line_no, text))

    n = len(rows)
    if n == 0:
        print(f"=== {path}: 0 text rows ===")
        return 0

    em_dash = 0
    haiku = 0
    znachit = 0
    ne_a = 0
    smell_pair = 0
    crutch_rows = 0
    qmark = 0
    ellipsis = 0
    meta_hits = []
    banned_hits = []
    digit_hits = []
    crutch_counts = Counter()

    for line_no, text in rows:
        low = text.lower()
        if "—" in text:
            em_dash += 1
        if HAIKU_2SENT_RE.match(text):
            haiku += 1
        if ZNACHIT_RE.search(text):
            znachit += 1
        if NE_X_A_Y_RE.search(text):
            ne_a += 1
        if SMELL_PAIR_RE.search(text):
            smell_pair += 1
        if "?" in text:
            qmark += 1
        if "..." in text or "…" in text:
            ellipsis += 1

        has_crutch = False
        for w in CRUTCH_WORDS:
            if w in low:
                crutch_counts[w] += 1
                has_crutch = True
        if has_crutch:
            crutch_rows += 1

        m = META_JARGON_RE.search(text)
        if m:
            meta_hits.append((line_no, m.group(0), text[:90]))

        for rx, label in HARD_BANNED_PHRASES:
            if rx.search(text):
                banned_hits.append((line_no, label, text[:90]))

        if no_digits and re.search(r"[0-9]", text):
            digit_hits.append((line_no, text[:90]))

    p_dash = 100.0 * em_dash / n
    p_haiku = 100.0 * haiku / n
    p_zn = 100.0 * znachit / n
    p_nea = 100.0 * ne_a / n
    p_smell = 100.0 * smell_pair / n
    p_crutch = 100.0 * crutch_rows / n
    p_q = 100.0 * qmark / n
    p_ell = 100.0 * ellipsis / n

    score = (
        max(0.0, p_dash - 15.0) * 1.5
        + max(0.0, p_haiku - 6.0) * 2.5
        + len(meta_hits) * 3.0
        + len(banned_hits) * 4.0
        + max(0.0, p_smell - 1.0) * 3.0
        + max(0.0, p_crutch - 8.0) * 1.5
    )

    print(f"=== {path} (N={n}) | SLOP_SCORE={score:.1f} (target < 10.0) ===")
    print(
        f"  em_dash(—): {em_dash} ({p_dash:.1f}% vs <=15%) | "
        f"haiku(X. Y.): {haiku} ({p_haiku:.1f}% vs <=6%) | "
        f"znachit: {znachit} ({p_zn:.1f}%) | ne_X_a_Y: {ne_a} ({p_nea:.1f}%)"
    )
    print(
        f"  smell_pair: {smell_pair} ({p_smell:.1f}% vs <=1%) | "
        f"crutch_props: {crutch_rows} ({p_crutch:.1f}% vs <=8%) | "
        f"questions(?): {qmark} ({p_q:.1f}%) | ellipsis(...): {ellipsis} ({p_ell:.1f}%)"
    )
    print(
        f"  HARD_ERRORS: meta_jargon={len(meta_hits)} | banned_phrases={len(banned_hits)} | digits={len(digit_hits)}"
    )
    if crutch_counts:
        print(f"  crutch_top: {crutch_counts.most_common(6)}")
    if meta_hits:
        print("  sample meta_jargon:")
        for ln, tok, snip in meta_hits[:6]:
            print(f"    L{ln} [{tok}]: {snip}")
    if banned_hits:
        print("  sample banned_phrases:")
        for ln, lbl, snip in banned_hits[:6]:
            print(f"    L{ln} [{lbl}]: {snip}")

    if strict and (meta_hits or banned_hits or digit_hits or p_dash > 15.0 or p_haiku > 6.0):
        return 1
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Lint Russian game text for AI slop.")
    ap.add_argument("files", nargs="*", help="Optional files to lint (default: all repo text files)")
    ap.add_argument("--strict", action="store_true", help="Exit 1 if hard errors or thresholds exceeded")
    args = ap.parse_args()

    files = args.files if args.files else [t[0] for t in TARGETS]
    rc = 0
    for p in files:
        rc |= lint_file(p, strict=args.strict)
    return rc


if __name__ == "__main__":
    sys.exit(main())
