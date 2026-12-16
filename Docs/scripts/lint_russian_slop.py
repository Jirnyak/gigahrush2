#!/usr/bin/env python3
"""
GigaHrush 2 Russian AI-Slop & Narrative Quality Linter.
Checks data/*.csv, assets/lore/*.tsv, AND Markdown articles/wiki/docs against
Docs/WRITING_AND_NARRATIVE_BIBLE.md.

Usage:
    python Docs/scripts/lint_russian_slop.py
    python Docs/scripts/lint_russian_slop.py data/items.csv
    python Docs/scripts/lint_russian_slop.py --strict Docs/design_audits/NEON45_BACKGROUNDS_V1_V2_AND_PORTRAITS_V5_ZG3.md
"""
import argparse
import csv
import os
import re
import sys
from collections import Counter

TARGETS = [
    ("data/speech_lines.csv", ",", 2, True, False, False),
    ("data/dialogue_nodes.csv", ",", 4, False, False, False),
    ("data/dialogue_answers.csv", ",", 1, False, False, False),
    ("data/items.csv", ",", 36, False, False, True),
    ("data/quests.csv", ",", 5, False, False, True),
    ("data/perks.csv", ",", 6, False, False, True),
    ("assets/lore/bloknet_board.tsv", "\t", 6, False, False, False),
    ("assets/lore/bloknet_feed.tsv", "\t", 8, False, False, False),
]

META_JARGON_RE = re.compile(
    r"(?:#-?\d+\b|\b[ТT][123]\b|\bS[123]\b|\bE[0-4]\b|\bлут\w*|\bспавн\w*|\bбафф\w*|\bдебафф\w*|\bквест\w*|\bкрафт\w*|\bнпс\b|\bмоб(?:а|у|ом|е|ы|ов|ам|ами|ах)?\b|\bпроскок\w*)",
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
    (re.compile(r"при\s+достаточной\s+силе", re.I), "wiki-slop: при достаточной силе"),
    (re.compile(r"вскрывается\s+механически", re.I), "wiki-slop: вскрывается механически"),
    (re.compile(r"здоровый\s+ты\s+бугай", re.I), "cliche: карикатура бугай"),
    (re.compile(r"\b(?:ты\s+в\s+порядке|звучит\s+как\s+план|прикрою\s+т(?:вою|ебе)\s+спину|нет\s+времени\s+объяснять|мы\s+справимся,\s*я\s+обещаю|у\s+нас\s+проблемы)\b", re.I), "dubbing-calque: голливудский дубляж"),
    (re.compile(r"дело\s+не\s+в\s+[^,.;!?]+,\s*а\s+в", re.I), "llm-formula: дело не в X, а в Y"),
    (re.compile(r"это\s+не\s+просто\s+", re.I), "llm-formula: это не просто X"),
    (re.compile(r"\b(?:стоит\s+отметить|важно\s+понимать|следует\s+учитывать|не\s+секрет,\s*что|в\s+конечном\s+счёте|подводя\s+итог)\b", re.I), "llm-filler: вводный костыль"),
]

AI_LEXICON_RE = re.compile(
    r"\b(?:является|являются|представляет\s+собой|служит\s+для|обеспечива\w+|осуществля\w+|способству\w+|демонстриру\w+|характеризу\w+|предназначен\w*|реализу\w+|данный|данного|данном|данную|ключев\w+|неотъемлем\w+|трансформац\w+|синерги\w+|парадигм\w+|иммерсивн\w+)\b",
    re.IGNORECASE,
)

# Ilyakhov & Sarycheva ("Pishi, sokraschay 2025") expository prose detectors
VERBAL_NOUN_LINK_RE = re.compile(
    r"\b(?:осуществля\w+|производ\w+|обеспечива\w+|реализу\w+|провод\w+|оказыва\w+)\s+[а-яё]{4,}(?:ие|ия|ию|ку|ок|ацию|ение|ность)\b",
    re.IGNORECASE,
)
BUREAUCRACY_RE = re.compile(
    r"\b(?:в\s+целях|в\s+рамках|в\s+соответствии\s+с|во\s+избежание|посредством|ввиду|вышесказанн\w+|ниженазванн\w+|надлежащ\w+|при\s+наличии|по\s+истечении|установленн\w+\s+поряд\w+|факт\s+неисполнения|истребова\w+|за\s+неимением|настоящим|проведена\s+работа|принять\s+меры|давать\s+указание|иметь\s+место|уведомительн\w+|удостоверя\w+|таков\w+)\b",
    re.IGNORECASE,
)
ZAUM_RE = re.compile(
    r"\b(?:деструктивн\w+|паттерн\w*|аутентичн\w+|эскалац\w+|эскалир\w+|монитор(?:и|я|им|ишь|ит|ят|ьте)\w*|минимизирова\w+|нивелирова\w+|легитимн\w+|стагнац\w+|консюмер\w+|инсинуац\w+|приоритизац\w+|гештальт\w*|абьюзив\w+|нарцисс\w*|фрустрац\w+|триггери\w+|тектоническ\w+|титаническ\w+|феноменальн\w+|эпохальн\w+|драматическ\w+\s+(?:рост|спад|снижен))\b",
    re.IGNORECASE,
)
AMPLIFIER_RE = re.compile(
    r"\b(?:очень|максимально|абсолютно|совершенно|крайне|невероятно|по-настоящему|исключительно|беспрецедентно|потрясающ\w*|эталонн\w*)\s+[а-яё\-]+",
    re.IGNORECASE,
)
TIME_PARASITE_RE = re.compile(
    r"^(?:в\s+наши\s+дни|в\s+современном\s+мире|в\s+последнее\s+время)\b",
    re.IGNORECASE,
)
VAGUE_RE = re.compile(
    r"(?:\b(?:более|около|примерно|не\s+менее|чуть\s+более)\s+\d+|\b(?:некий|некая|некое|некие|какой-то|какая-то|кое-что|кое-какие|различн\w+)\b)",
    re.IGNORECASE,
)
INTRO_PARASITE_RE = re.compile(
    r"\b(?:кстати|в\s+принципе|на\s+самом\s+деле|как\s+известно|очевидно,\s*что|на\s+сегодняшний\s+день|между\s+прочим|на\s+минуточку|мягко\s+говоря|с\s+полной\s+уверенностью|в\s+свою\s+очередь)\b",
    re.IGNORECASE,
)
SENT_SPLIT_RE = re.compile(r"(?<=[.!?])\s+")
INLINE_CODE_RE = re.compile(r"`[^`]*`")
MID_BOLD_RE = re.compile(r"^[^#\-*|>0-9].{6,}?\*\*[А-Яа-яЁёA-Za-z0-9]")

SMELL_PAIR_RE = re.compile(
    r"(?:пахнет|тянет|несёт)\s+[а-яё\-]+(?:\s+[а-яё\-]+){0,2}\s+и\s+[а-яё\-]+",
    re.IGNORECASE,
)
HAIKU_2SENT_RE = re.compile(r"^[^.!?]{5,42}\.\s+[^.!?]{4,36}\.$")
ZNACHIT_RE = re.compile(r"(?:,\s*значит\s*,|\.\s*Значит,)", re.IGNORECASE)
NE_X_A_Y_RE = re.compile(r"\bне\s+[^,.;!?]{2,32},\s*а\s+", re.IGNORECASE)
APHORISM_TAIL_RE = re.compile(r"\.\s+[А-ЯЁ][а-яё\-]+(?:\s+[а-яё\-]+){1,4}\.$")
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
    for rel, sep, col, no_digits, is_md, is_expository in TARGETS:
        if norm.endswith(rel):
            return sep, col, no_digits, is_md, is_expository
    if norm.endswith(".md") or norm.endswith(".txt"):
        return None, -1, False, True, True
    if norm.endswith(".tsv"):
        return "\t", -1, False, False, False
    return ",", -1, False, False, False


def has_choppy_streak(text: str, streak_len: int = 4, max_words: int = 6) -> bool:
    sents = [s.strip() for s in SENT_SPLIT_RE.split(text) if s.strip()]
    if len(sents) < streak_len:
        return False
    run = 0
    for s in sents:
        words = re.findall(r"[А-Яа-яЁёA-Za-z0-9\-]+", s)
        if 1 <= len(words) <= max_words:
            run += 1
            if run >= streak_len:
                return True
        else:
            run = 0
    return False


def load_rows(path: str):
    sep, col, no_digits, is_md, is_expository = detect_spec(path)
    rows = []
    if is_md:
        in_code = False
        with open(path, "r", encoding="utf-8") as f:
            for line_no, raw in enumerate(f, start=1):
                s = raw.strip()
                if s.startswith("```"):
                    in_code = not in_code
                    continue
                if in_code or not s or s.startswith("|---") or s.startswith(">"):
                    continue
                if re.search(r"[А-Яа-яЁё]{3,}", s):
                    rows.append((line_no, s))
        return rows, False, True, True

    with open(path, "r", encoding="utf-8", newline="") as f:
        reader = csv.reader(f, delimiter=sep)
        header = next(reader, None)
        if header is None:
            return [], no_digits, False, is_expository
        if col < 0:
            for cand in ("desc_ru", "text_ru", "ru", "body_ru", "body", "note", "text"):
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
    return rows, no_digits, False, is_expository


def lint_file(path: str, strict: bool = False) -> int:
    if not os.path.exists(path):
        print(f"[SKIP] missing: {path}")
        return 0
    rows, no_digits, is_md, is_expository = load_rows(path)
    n = len(rows)
    if n == 0:
        print(f"=== {path}: 0 text rows ===")
        return 0

    em_dash = 0
    haiku = 0
    znachit = 0
    ne_a = 0
    smell_pair = 0
    apho_tail = 0
    crutch_rows = 0
    qmark = 0
    ellipsis = 0
    choppy_rows = 0
    mid_bold_rows = 0
    meta_hits = []
    banned_hits = []
    ai_lex_hits = []
    digit_hits = []
    verbal_hits = []
    bureau_hits = []
    zaum_hits = []
    amp_hits = []
    vague_hits = []
    intro_hits = []
    crutch_counts = Counter()

    for line_no, raw_text in rows:
        # Ignore code spans in Markdown so quoted terms/banned examples don't false-positive.
        text = INLINE_CODE_RE.sub("", raw_text) if is_md else raw_text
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
        if APHORISM_TAIL_RE.search(text):
            apho_tail += 1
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

        if not is_md:
            m = META_JARGON_RE.search(text)
            if m:
                meta_hits.append((line_no, m.group(0), text[:90]))

        for rx, label in HARD_BANNED_PHRASES:
            if rx.search(text):
                banned_hits.append((line_no, label, text[:90]))

        for m_lex in AI_LEXICON_RE.finditer(text):
            ai_lex_hits.append((line_no, m_lex.group(0), text[:90]))

        if no_digits and re.search(r"[0-9]", text):
            digit_hits.append((line_no, text[:90]))

        if is_expository:
            for rx, bucket in (
                (VERBAL_NOUN_LINK_RE, verbal_hits),
                (BUREAUCRACY_RE, bureau_hits),
                (ZAUM_RE, zaum_hits),
                (AMPLIFIER_RE, amp_hits),
                (VAGUE_RE, vague_hits),
                (INTRO_PARASITE_RE, intro_hits),
            ):
                for m_e in rx.finditer(text):
                    bucket.append((line_no, m_e.group(0), text[:90]))
            if TIME_PARASITE_RE.search(text):
                intro_hits.append((line_no, "time-parasite", text[:90]))
            if has_choppy_streak(text):
                choppy_rows += 1
            if is_md and MID_BOLD_RE.match(raw_text):
                mid_bold_rows += 1

    p_dash = 100.0 * em_dash / n
    p_haiku = 100.0 * haiku / n
    p_nea = 100.0 * ne_a / n
    p_smell = 100.0 * smell_pair / n
    p_apho = 100.0 * apho_tail / n
    p_crutch = 100.0 * crutch_rows / n
    p_q = 100.0 * qmark / n
    p_ell = 100.0 * ellipsis / n

    score = (
        max(0.0, p_dash - 15.0) * 1.5
        + max(0.0, p_haiku - 6.0) * 2.5
        + len(meta_hits) * 3.0
        + len(banned_hits) * 4.0
        + len(ai_lex_hits) * 2.5
        + len(verbal_hits) * 1.5
        + len(bureau_hits) * 1.5
        + len(zaum_hits) * 1.2
        + len(amp_hits) * 0.8
        + len(intro_hits) * 0.8
        + choppy_rows * 2.0
        + max(0.0, p_smell - 1.0) * 3.0
        + max(0.0, p_crutch - 8.0) * 1.5
    )

    print(f"=== {path} (N={n}) | SLOP_SCORE={score:.1f} (target < 10.0) ===")
    print(
        f"  em_dash(—): {em_dash} ({p_dash:.1f}% vs <=15%) | "
        f"haiku(X. Y.): {haiku} ({p_haiku:.1f}% vs <=6%) | "
        f"ne_X_a_Y: {ne_a} ({p_nea:.1f}%) | tail_aphorism: {apho_tail} ({p_apho:.1f}%)"
    )
    print(
        f"  ai_lexicon: {len(ai_lex_hits)} | smell_pair: {smell_pair} ({p_smell:.1f}%) | "
        f"crutch_props: {crutch_rows} ({p_crutch:.1f}%) | ?={p_q:.1f}% ...={p_ell:.1f}%"
    )
    if is_expository:
        print(
            f"  ILYAKHOV_2025: verbal_links={len(verbal_hits)} | bureaucracy={len(bureau_hits)} | "
            f"zaum={len(zaum_hits)} | amplifiers={len(amp_hits)} | intro_fillers={len(intro_hits)} | "
            f"vague={len(vague_hits)} | choppy_4+={choppy_rows} | mid_bold_md={mid_bold_rows}"
        )
    print(
        f"  HARD_ERRORS: meta_jargon={len(meta_hits)} | banned_phrases={len(banned_hits)} | digits={len(digit_hits)}"
    )
    if ai_lex_hits:
        print("  sample ai_lexicon:")
        for ln, tok, snip in ai_lex_hits[:5]:
            print(f"    L{ln} [{tok}]: {snip}")
    if verbal_hits or bureau_hits or zaum_hits:
        print("  sample ilyakhov_2025:")
        for ln, tok, snip in (verbal_hits + bureau_hits + zaum_hits)[:5]:
            print(f"    L{ln} [{tok}]: {snip}")
    if meta_hits:
        print("  sample meta_jargon:")
        for ln, tok, snip in meta_hits[:4]:
            print(f"    L{ln} [{tok}]: {snip}")
    if banned_hits:
        print("  sample banned_phrases:")
        for ln, lbl, snip in banned_hits[:4]:
            print(f"    L{ln} [{lbl}]: {snip}")

    if strict and (
        meta_hits
        or banned_hits
        or ai_lex_hits
        or digit_hits
        or verbal_hits
        or bureau_hits
        or p_dash > 15.0
        or p_haiku > 6.0
    ):
        return 1
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Lint Russian game text, lore, articles, and wiki for AI slop.")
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
