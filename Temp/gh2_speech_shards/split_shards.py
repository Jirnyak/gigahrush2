#!/usr/bin/env python3
"""Split speech_lines.csv (6357 rows) + dialogue_{nodes,answers}.csv (1947 rows)
into 8 balanced shards and generate VALID_VOCAB.txt for the flash tagger swarm.
"""

import csv
import math
import os

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT_DIR = os.path.dirname(os.path.abspath(__file__))

SPEECH_CSV = os.path.join(REPO, "data", "speech_lines.csv")
SPEECH_EN_CSV = os.path.join(REPO, "assets", "lore", "speech_lines_en.csv")
DLG_NODES_CSV = os.path.join(REPO, "data", "dialogue_nodes.csv")
DLG_ANSWERS_CSV = os.path.join(REPO, "data", "dialogue_answers.csv")
COND_CSV = os.path.join(REPO, "data", "conditions.csv")
VERB_CSV = os.path.join(REPO, "data", "verbs.csv")
CAST_CSV = os.path.join(REPO, "Docs", "voiceover", "voice_cast.csv")

EMOTIONS_17 = [
    "neutral", "shout", "panic", "fear", "pain", "sleepy", "question",
    "aftermath", "hunger", "thirst", "relief", "work", "pa", "hypnotic",
    "whisper", "threat", "command",
]


def fnv1a64(text: str) -> int:
    h = 0xCBF29CE484222325
    for b in text.encode("utf-8"):
        h ^= b
        h = (h * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return h


def write_valid_vocab():
    with open(COND_CSV, encoding="utf-8", newline="") as f:
        conds = list(csv.DictReader(f))
    with open(VERB_CSV, encoding="utf-8", newline="") as f:
        verbs = list(csv.DictReader(f))
    with open(CAST_CSV, encoding="utf-8", newline="") as f:
        cast = list(csv.DictReader(f))

    lines = []
    lines.append("# GIGAHRUSH 2 — VALID VOCABULARY FOR CAUSAL SPEECH & DIALOGUE TAGGING")
    lines.append("# ZERO INVENTED IDS ALLOWED! Every non-empty value MUST appear verbatim below.\n")

    lines.append("## 1. FLAGS BITMASK (pipe-separated names OR integer 0..15; output pipe-separated names or empty)")
    lines.append("# Output format in CSV `flags` column: empty OR pipe-separated subset of:")
    lines.append("Loud         = 1  (bit 0: shouts, combat yells, loud alarms, panic screams — FORBIDDEN in HIDE!)")
    lines.append("Whisper      = 2  (bit 1: hushed warnings, secrets, stealth/HIDE, nest/lair, cult whispers — 44 dB)")
    lines.append("ExpectReply  = 4  (bit 2: questions '?', callouts, checks, banter prompts expecting neighbor reply)")
    lines.append("OncePerFloor = 8  (bit 3: rare unique floor lore, specific named anecdotes, unique rumors)\n")

    lines.append("## 2. PRIORITY (`prio`, integer 0..3)")
    lines.append("0 = general background/ambient/need/routine line with no specific condition/event trigger")
    lines.append("1 = room/environment/darkness/tool/wear/weather/routine state trigger")
    lines.append("2 = partner/faction/armor/weapon/reputation/deed/banter-reply trigger")
    lines.append("3 = acute lethal hazard (gas/acid/fire/methane/samosbor active) OR acute witnessed event (kill/strike/rob/combat/flee)\n")

    lines.append("## 3. INTENSITY (`intensity`, integer 1..3)")
    lines.append("1 = calm / hushed / tired / routine / dry")
    lines.append("2 = tense / firm / urgent / irritated / questioning / strained")
    lines.append("3 = extreme / screaming / panicked / agony / roaring command / deadly threat\n")

    lines.append("## 4. VALID EMOTIONS (17 TTS V2 acted keys — MUST pick exactly one!)")
    lines.append(", ".join(EMOTIONS_17) + "\n")

    lines.append("## 5. VALID VERBS (`on_verb` and `after_verb` — from data/verbs.csv, 26 total; empty if none)")
    lines.append("# NOTE: 'warn', 'alarm', 'calm', 'threaten', 'insult', 'steal' DO NOT EXIST in verbs.csv!")
    lines.append("# Use REAL verbs: safety (warn/caution), combat (alarm/fight/threat), shelter (samosbor/hide/hermetic),")
    lines.append("# flee (panic/run), social (banter/question/calm/reassure), trade (barter/deal/debt), heal (med/aid),")
    lines.append("# kill/strike/rob (violence/crime/witness), work/patrol/craft/store, eat/drink/sleep/toilet,")
    lines.append("# samosbor/samosbor_end, nest/hunt/haul/profit/fulfil/wander.")
    for v in verbs:
        lines.append(f"  {v['id']:14s} | {v['name']} | speech_group={v.get('speech_group','')} | {v.get('note','')[:80]}")
    lines.append("")

    lines.append("## 6. VALID CONDITIONS (`when` — from data/conditions.csv, 154 total; empty if none)")
    for c in conds:
        lines.append(f"  {c['id']:28s} | {c['atoms']:42s} | {c.get('note','')[:75]}")
    lines.append("")

    lines.append("## 7. VALID ACTOR ARCHETYPES (`actor_archetype` — from Docs/voiceover/voice_cast.csv, 28 total)")
    for a in cast:
        lines.append(
            f"  {a['voice_id']:22s} | {a['faction']:12s} | {a['gender']} {a['age']:>2s} | "
            f"{a['register']:15s} | {a['cadence_style']:20s} | dsp={a['dsp_default']}"
        )
    lines.append("")

    lines.append("## 8. REPLY TAGS (`reply_tag` — closed semantic banter chain tag, empty or one of 16 tags)")
    lines.append("  hazard_gas, hazard_fire, hazard_dark, samosbor_alert, hermetic_check,")
    lines.append("  guard_challenge, threat_standoff, crime_witness, medic_help, trade_offer,")
    lines.append("  food_water_ask, shift_check, rumor_floor, cult_whisper, radio_signal, general_banter\n")

    vocab_path = os.path.join(OUT_DIR, "VALID_VOCAB.txt")
    with open(vocab_path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print(f"Wrote {vocab_path} ({len(conds)} conds, {len(verbs)} verbs, {len(cast)} actors)")


def split_speech():
    en_map = {}
    with open(SPEECH_EN_CSV, encoding="utf-8", newline="") as f:
        for r in csv.DictReader(f):
            en_map[int(r["row_idx"])] = r["text_en"].strip()

    with open(SPEECH_CSV, encoding="utf-8", newline="") as f:
        rows = list(csv.DictReader(f))

    n = len(rows)
    assert len(en_map) == n, f"EN/RU mismatch: {len(en_map)} vs {n}"

    num_shards = 6
    chunk = math.ceil(n / num_shards)
    for s in range(num_shards):
        start = s * chunk
        end = min(n, (s + 1) * chunk)
        out_path = os.path.join(OUT_DIR, f"in_speech_{s+1:02d}.csv")
        with open(out_path, "w", encoding="utf-8", newline="") as f:
            w = csv.writer(f)
            w.writerow(["row_idx", "text_hash", "situation", "faction", "text_ru", "text_en"])
            for idx in range(start, end):
                r = rows[idx]
                txt = r["text_ru"].strip()
                w.writerow([
                    idx,
                    hex(fnv1a64(txt)),
                    r["situation"].strip(),
                    r["faction"].strip(),
                    txt,
                    en_map[idx],
                ])
        print(f"Wrote {out_path}: rows {start}..{end-1} ({end - start} rows)")


def split_dialogue():
    combined = []
    with open(DLG_NODES_CSV, encoding="utf-8", newline="") as f:
        for idx, r in enumerate(csv.DictReader(f)):
            txt = (r.get("ru") or "").strip()
            combined.append({
                "source_table": "dialogue_nodes",
                "row_idx": idx,
                "key_id": (r.get("id") or "").strip(),
                "faction": (r.get("voice") or "ANY").strip().upper() or "ANY",
                "existing_cond": "",
                "text_ru": txt,
                "text_hash": hex(fnv1a64(txt)),
                "note": (r.get("note") or "").strip(),
            })

    with open(DLG_ANSWERS_CSV, encoding="utf-8", newline="") as f:
        for idx, r in enumerate(csv.DictReader(f)):
            txt = (r.get("ru") or "").strip()
            combined.append({
                "source_table": "dialogue_answers",
                "row_idx": idx,
                "key_id": (r.get("node") or "").strip(),
                "faction": "PLAYER",
                "existing_cond": (r.get("cond") or "").strip(),
                "text_ru": txt,
                "text_hash": hex(fnv1a64(txt)),
                "note": (r.get("note") or "").strip(),
            })

    n = len(combined)
    mid = math.ceil(n / 2)
    for s, sl in enumerate([combined[:mid], combined[mid:]]):
        out_path = os.path.join(OUT_DIR, f"in_dlg_{s+1:02d}.csv")
        with open(out_path, "w", encoding="utf-8", newline="") as f:
            w = csv.writer(f)
            w.writerow([
                "source_table", "row_idx", "key_id", "faction",
                "existing_cond", "text_hash", "text_ru", "note",
            ])
            for item in sl:
                w.writerow([
                    item["source_table"], item["row_idx"], item["key_id"],
                    item["faction"], item["existing_cond"], item["text_hash"],
                    item["text_ru"], item["note"],
                ])
        print(f"Wrote {out_path}: {len(sl)} rows")


if __name__ == "__main__":
    write_valid_vocab()
    split_speech()
    split_dialogue()
