#!/usr/bin/env python3
"""Spot-check tagged corpus, check reply_tag/on_verb cohesion, and export missing_voice_queue.csv."""
import collections
import csv
import json
import os
import random

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SHARD_DIR = os.path.dirname(os.path.abspath(__file__))

with open(os.path.join(REPO, "data", "speech_lines.csv"), encoding="utf-8") as f:
    src = list(csv.DictReader(f))
with open(os.path.join(REPO, "assets", "lore", "speech_causal_meta.csv"), encoding="utf-8") as f:
    meta = list(csv.DictReader(f))
with open(os.path.join(REPO, "data", "dialogue_nodes.csv"), encoding="utf-8") as f:
    dn = list(csv.DictReader(f))
with open(os.path.join(REPO, "data", "dialogue_answers.csv"), encoding="utf-8") as f:
    da = list(csv.DictReader(f))
with open(os.path.join(REPO, "assets", "lore", "dialogue_causal_meta.csv"), encoding="utf-8") as f:
    dmeta = list(csv.DictReader(f))

random.seed(123)
print("=== SPOT CHECK 20 RANDOM SPEECH LINES ===")
for idx in random.sample(range(len(meta)), 20):
    m = meta[idx]
    print(f"[{idx:4d}] {m['situation']:7s}/{m['faction']:11s} p={m['prio']} w={m['when']:21s} on={m['on_verb']:8s} af={m['after_verb']:8s} fl={m['flags']:18s} emo={m['emotion']:9s} act={m['actor_archetype']:14s} | {src[idx]['text_ru'][:62]}")

print("\n=== CHECK REPLY COHESION BY (on_verb, reply_tag) ===")
prompt_tags = collections.Counter()
reply_tags = collections.Counter()
for m in meta:
    if "ExpectReply" in m["flags"] and m["after_verb"]:
        prompt_tags[(m["after_verb"], m["reply_tag"])] += 1
    if m["on_verb"]:
        reply_tags[(m["on_verb"], m["reply_tag"])] += 1

for (v, rt), cnt in prompt_tags.most_common(20):
    rcnt = reply_tags[(v, rt)]
    tot_v = sum(c for (vv, _), c in reply_tags.items() if vv == v)
    print(f"  ({v:10s}, {rt:16s}): prompts={cnt:4d} | exact_tag_replies={rcnt:4d} | verb_total_replies={tot_v:4d}")

# Export missing_voice_queue.csv for TTS V2 incremental render
missing_path = os.path.join(SHARD_DIR, "missing_voice_queue.csv")
missing_rows = []
for m in dmeta:
    if m["vpk_has_ru_v2"] == "0":
        idx = int(m["row_idx"])
        if m["source_table"] == "dialogue_nodes":
            txt = dn[idx]["ru"].strip()
            if not txt or txt == "{bark}":
                continue
            reason = "templated_placeholder" if "{" in txt else "missing_static_node"
        else:
            txt = da[idx]["ru"].strip()
            if not txt:
                continue
            reason = "player_answer_optional"
        missing_rows.append({
            "source_table": m["source_table"],
            "row_idx": m["row_idx"],
            "key_id": m["key_id"],
            "faction": m["faction"],
            "text_hash": m["text_hash"],
            "emotion": m["emotion"],
            "actor_archetype": m["actor_archetype"],
            "intensity": m["intensity"],
            "reason": reason,
            "text_ru": txt,
        })

with open(missing_path, "w", encoding="utf-8", newline="\n") as f:
    w = csv.DictWriter(f, fieldnames=[
        "source_table", "row_idx", "key_id", "faction", "text_hash",
        "emotion", "actor_archetype", "intensity", "reason", "text_ru"
    ])
    w.writeheader()
    w.writerows(missing_rows)

print(f"\nExported {len(missing_rows)} rows to {missing_path}")
print("By reason:", collections.Counter(r["reason"] for r in missing_rows))
