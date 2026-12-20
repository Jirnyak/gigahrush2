#!/usr/bin/env python3
"""Verify GigaHrush 2 GH2VPK1 voicepacks (V2 + V3 + V5) and speech coverage.

Checks binary integrity (header, CRC32, sorted uint64 keys, bounds, overlaps,
framed raw Opus packets vs OggS), release manifest SHA-256 hashes, coverage of
data/speech_lines.csv, data/dialogue_nodes.csv, assets/lore/unique_npc_speech_ru.csv,
assets/lore/zombie_khton_vocal_ru.csv, and C++ signed-char FNV-1a 64-bit pitfall
on Cyrillic UTF-8.

Usage:
    python tools/verify_voicepacks.py --packs-dir data/voicepacks
"""

from __future__ import annotations

import argparse
import bisect
import csv
import hashlib
import json
import struct
import sys
import zlib
from collections import Counter
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
AUDIT_DIR = REPO_ROOT / "tools" / "tts_voiceover" / "audit"

MANIFEST_FILES = [
    AUDIT_DIR / "voicepacks_v2_release_2026_12_19.json",
    AUDIT_DIR / "voicepacks_v3_release_2026_12_20.json",
    AUDIT_DIR / "voicepacks_v5_release_2026_12_20.json",
]

REQUIRED_PACKS = [
    ("v2", "ru", "voice_ru_v2.vpk"),
    ("v2", "en", "voice_en_v2.vpk"),
    ("v3", "ru", "voice_unique_v3_ru.vpk"),
    ("v3", "en", "voice_unique_v3_en.vpk"),
    ("v5", "ru", "voice_reactive_v5_ru.vpk"),
    ("v5", "en", "voice_reactive_v5_en.vpk"),
]

HDR_STRUCT = struct.Struct("<8sHH4sIIII")
ENTRY_STRUCT = struct.Struct("<QIIHBB4x")

FNV_OFFSET_64 = 0xCBF29CE484222325
FNV_PRIME_64 = 0x100000001B3
MASK_64 = 0xFFFFFFFFFFFFFFFF


def fnv1a64_unsigned(text: str) -> int:
    h = FNV_OFFSET_64
    for b in text.encode("utf-8"):
        h ^= b
        h = (h * FNV_PRIME_64) & MASK_64
    return h


def fnv1a64_signed_char_bug(text: str) -> int:
    """Simulates C++ bug: h ^= static_cast<uint64_t>(*p) when char is signed."""
    h = FNV_OFFSET_64
    for b in text.encode("utf-8"):
        sb = b - 256 if b >= 128 else b
        h ^= sb & MASK_64
        h = (h * FNV_PRIME_64) & MASK_64
    return h


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        while True:
            chunk = f.read(1 << 20)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest().upper()


def load_release_expectations() -> dict[str, dict]:
    expected: dict[str, dict] = {}
    for mf in MANIFEST_FILES:
        if not mf.exists():
            continue
        data = json.loads(mf.read_text(encoding="utf-8-sig"))
        tag = data.get("release_tag", mf.stem)
        for p in data.get("packs", []):
            name = p["name"]
            if name.endswith(".vpk"):
                expected[name] = {
                    "sha256": str(p.get("sha256", "")).upper(),
                    "bytes": int(p.get("bytes", 0)),
                    "clips": int(p.get("clips", 0)),
                    "release_tag": tag,
                }
    return expected


def check_vpk_binary(vpk_path: Path, exp: dict | None) -> dict:
    res: dict = {
        "name": vpk_path.name,
        "exists": vpk_path.exists(),
        "errors": [],
    }
    if not vpk_path.exists():
        res["errors"].append("file missing")
        return res

    file_size = vpk_path.stat().st_size
    res["bytes"] = file_size
    res["sha256"] = sha256_file(vpk_path)

    if exp:
        res["release_tag"] = exp["release_tag"]
        res["sha256_match"] = res["sha256"] == exp["sha256"]
        res["bytes_match"] = file_size == exp["bytes"]
        if not res["sha256_match"]:
            res["errors"].append(
                f"SHA256 mismatch: got {res['sha256']} != exp {exp['sha256']}"
            )
        if not res["bytes_match"]:
            res["errors"].append(f"size mismatch: got {file_size} != exp {exp['bytes']}")

    with vpk_path.open("rb") as f:
        hdr_bytes = f.read(HDR_STRUCT.size)
        if len(hdr_bytes) != HDR_STRUCT.size:
            res["errors"].append("truncated header")
            return res
        magic, ver, flags, lang_raw, entry_count, idx_off, data_off, hdr_crc = (
            HDR_STRUCT.unpack(hdr_bytes)
        )
        res["magic_ok"] = magic == b"GH2VPK1\x00"
        res["version"] = ver
        res["flags"] = flags
        res["lang"] = lang_raw.rstrip(b"\x00").decode("ascii", errors="replace")
        res["entry_count"] = entry_count
        res["index_offset"] = idx_off
        res["data_offset"] = data_off
        res["data_aligned_64"] = (data_off % 64) == 0

        if not res["magic_ok"]:
            res["errors"].append(f"bad magic {magic!r}")
            return res
        if ver != 1:
            res["errors"].append(f"unexpected version {ver}")
        if idx_off != 32:
            res["errors"].append(f"unexpected indexOffset {idx_off}")
        if not res["data_aligned_64"]:
            res["errors"].append(f"dataOffset {data_off} not 64B aligned")

        f.seek(idx_off)
        idx_bytes = f.read(entry_count * ENTRY_STRUCT.size)
        if len(idx_bytes) != entry_count * ENTRY_STRUCT.size:
            res["errors"].append("truncated index table")
            return res

        hdr_no_crc = HDR_STRUCT.pack(
            magic, ver, flags, lang_raw, entry_count, idx_off, data_off, 0
        )
        calc_crc = zlib.crc32(hdr_no_crc + idx_bytes) & 0xFFFFFFFF
        res["header_crc_ok"] = calc_crc == hdr_crc
        if not res["header_crc_ok"]:
            res["errors"].append(
                f"headerCrc32 mismatch: calc {hex(calc_crc)} != file {hex(hdr_crc)}"
            )

        keys: list[int] = []
        voice_counts: Counter[int] = Counter()
        gender_counts: Counter[int] = Counter()
        spans: list[tuple[int, int]] = []
        strictly_sorted = True
        oob_count = 0
        ogg_magic_count = 0
        opus_framed_ok = 0
        opus_framed_bad = 0
        total_packets = 0
        max_pkt_len = 0
        min_dur_ms = 65535
        max_dur_ms = 0

        prev_key = -1
        for i in range(entry_count):
            off = i * ENTRY_STRUCT.size
            key, rel_off, byte_size, dur_ms, voice_idx, gender_tag = (
                ENTRY_STRUCT.unpack_from(idx_bytes, off)
            )
            if key <= prev_key:
                strictly_sorted = False
            prev_key = key
            keys.append(key)
            voice_counts[voice_idx] += 1
            gender_counts[gender_tag] += 1
            if dur_ms < min_dur_ms:
                min_dur_ms = dur_ms
            if dur_ms > max_dur_ms:
                max_dur_ms = dur_ms

            abs_off = data_off + rel_off
            if byte_size == 0 or abs_off + byte_size > file_size:
                oob_count += 1
                continue
            spans.append((rel_off, rel_off + byte_size))

            f.seek(abs_off)
            blob = f.read(byte_size)
            if blob[:4] == b"OggS":
                ogg_magic_count += 1

            pos = 0
            clip_pkts = 0
            ok = True
            while pos + 2 <= byte_size:
                pkt_len = struct.unpack_from("<H", blob, pos)[0]
                pos += 2
                if pkt_len == 0 or pos + pkt_len > byte_size:
                    ok = False
                    break
                if pkt_len > max_pkt_len:
                    max_pkt_len = pkt_len
                pos += pkt_len
                clip_pkts += 1
            if ok and pos == byte_size and clip_pkts > 0:
                opus_framed_ok += 1
                total_packets += clip_pkts
            else:
                opus_framed_bad += 1

        spans.sort()
        overlaps = 0
        for j in range(1, len(spans)):
            if spans[j][0] < spans[j - 1][1]:
                overlaps += 1

        res["strictly_sorted"] = strictly_sorted
        res["oob_count"] = oob_count
        res["overlaps"] = overlaps
        res["ogg_magic_clips"] = ogg_magic_count
        res["opus_framed_ok"] = opus_framed_ok
        res["opus_framed_bad"] = opus_framed_bad
        res["total_opus_packets"] = total_packets
        res["max_opus_packet_bytes"] = max_pkt_len
        res["dur_ms_range"] = [min_dur_ms, max_dur_ms] if entry_count else [0, 0]
        res["voice_idx_unique"] = len(voice_counts)
        res["voice_idx_min_max"] = (
            [min(voice_counts), max(voice_counts)] if voice_counts else [0, 0]
        )
        res["gender_tags"] = dict(sorted(gender_counts.items()))
        res["keys_set"] = set(keys)
        res["keys_sorted"] = keys

        if not strictly_sorted:
            res["errors"].append("clipKey index not strictly sorted ascending")
        if oob_count:
            res["errors"].append(f"{oob_count} entries out of bounds")
        if overlaps:
            res["errors"].append(f"{overlaps} overlapping data spans")
        if opus_framed_bad:
            res["errors"].append(f"{opus_framed_bad} clips failed raw Opus framing")
        if exp and entry_count != exp["clips"]:
            res["errors"].append(f"clip count {entry_count} != exp {exp['clips']}")

    json_path = vpk_path.with_name(vpk_path.name + ".json")
    if json_path.exists():
        j = json.loads(json_path.read_text(encoding="utf-8-sig"))
        res["json_exists"] = True
        res["json_entries"] = len(j.get("entries", []))
        res["json_by_text_hash"] = len(j.get("by_text_hash", {}))
        missing_in_bin = 0
        for e in j.get("entries", []):
            ck = int(e["clip_key"], 16)
            if ck not in res["keys_set"]:
                missing_in_bin += 1
        res["json_keys_missing_in_vpk"] = missing_in_bin
        if missing_in_bin:
            res["errors"].append(
                f"{missing_in_bin} JSON manifest clip_keys missing from binary VPK"
            )
        res["by_text_hash"] = {k.lower(): v for k, v in j.get("by_text_hash", {}).items()}
        res["json_entry_list"] = j.get("entries", [])
    else:
        res["json_exists"] = False
        res["by_text_hash"] = {}
        res["json_entry_list"] = []
        res["errors"].append(f"missing companion manifest {json_path.name}")

    return res


def normalize_hex_hash(h_str: str) -> str:
    s = (h_str or "").strip().lower()
    if not s:
        return ""
    try:
        return hex(int(s, 16))
    except ValueError:
        return s


def bin_search_key(sorted_keys: list[int], key: int) -> bool:
    idx = bisect.bisect_left(sorted_keys, key)
    return idx < len(sorted_keys) and sorted_keys[idx] == key


def main() -> int:
    ap = argparse.ArgumentParser(description="Verify GH2VPK1 voicepacks and coverage")
    ap.add_argument(
        "--packs-dir",
        type=Path,
        default=REPO_ROOT / "data" / "voicepacks",
        help="Directory containing .vpk and .vpk.json files (default: data/voicepacks)",
    )
    ap.add_argument("--json-out", type=Path, default=None)
    args = ap.parse_args()

    packs_dir: Path = args.packs_dir
    if not packs_dir.exists():
        print(f"[ERR] packs dir not found: {packs_dir}", file=sys.stderr)
        return 2

    expectations = load_release_expectations()
    results: dict[str, dict] = {}
    print(f"=== GH2VPK1 Verification: {packs_dir} ===")
    any_err = False
    for tier, lang, name in REQUIRED_PACKS:
        p = packs_dir / name
        r = check_vpk_binary(p, expectations.get(name))
        results[f"{tier}_{lang}"] = r
        status = "PASS" if not r["errors"] else f"FAIL ({'; '.join(r['errors'])})"
        if r["errors"]:
            any_err = True
        print(
            f"[{status}] {name}: clips={r.get('entry_count',0)} "
            f"bytes={r.get('bytes',0)} sha256_ok={r.get('sha256_match')} "
            f"crc_ok={r.get('header_crc_ok')} sorted={r.get('strictly_sorted')} "
            f"oob={r.get('oob_count')} overlaps={r.get('overlaps')} "
            f"oggS={r.get('ogg_magic_clips')} opus_ok={r.get('opus_framed_ok')}/{r.get('entry_count',0)} "
            f"max_pkt={r.get('max_opus_packet_bytes')}B "
            f"voice_idx={r.get('voice_idx_min_max')} gender_tags={r.get('gender_tags')}"
        )

    def build_overlay(lang: str):
        bth: dict[str, tuple[str, dict]] = {}
        clips_by_hash: dict[str, set[str]] = {}
        for tier in ("v2", "v3", "v5"):
            r = results[f"{tier}_{lang}"]
            for k, v in r.get("by_text_hash", {}).items():
                nk = normalize_hex_hash(k)
                bth[nk] = (tier, v)
            for e in r.get("json_entry_list", []):
                trh = normalize_hex_hash(e.get("text_ru_hash", ""))
                if trh:
                    clips_by_hash.setdefault(trh, set()).add(e.get("voice_id", ""))
        return bth, clips_by_hash

    bth_ru, voices_ru = build_overlay("ru")
    bth_en, voices_en = build_overlay("en")

    speech_csv = REPO_ROOT / "data" / "speech_lines.csv"
    meta_csv = REPO_ROOT / "assets" / "lore" / "speech_causal_meta.csv"
    speech_rows = list(csv.DictReader(speech_csv.open("r", encoding="utf-8", newline="")))
    meta_by_row: dict[int, dict] = {}
    if meta_csv.exists():
        for r in csv.DictReader(meta_csv.open("r", encoding="utf-8", newline="")):
            meta_by_row[int(r["row_idx"])] = r

    ru_hit = 0
    en_hit = 0
    ru_tier = Counter()
    en_tier = Counter()
    meta_ck_hit_ru = 0
    meta_ck_hit_en = 0
    meta_hash_match = 0
    multi_voice_rows = 0
    misses_ru: list[dict] = []
    misses_en: list[dict] = []
    signed_bug_match = 0

    for i, row in enumerate(speech_rows):
        text_ru = (row.get("text_ru") or "").strip()
        h_u = hex(fnv1a64_unsigned(text_ru))
        h_s = hex(fnv1a64_signed_char_bug(text_ru))
        if h_u == h_s:
            signed_bug_match += 1

        meta = meta_by_row.get(i)
        if meta:
            if normalize_hex_hash(meta.get("text_hash", "")) == h_u:
                meta_hash_match += 1
            ck_str = (meta.get("vpk_clip_key") or "").strip()
            if ck_str:
                ck = int(ck_str, 16)
                if any(
                    bin_search_key(results[f"{t}_ru"]["keys_sorted"], ck)
                    for t in ("v5", "v3", "v2")
                ):
                    meta_ck_hit_ru += 1
                if any(
                    bin_search_key(results[f"{t}_en"]["keys_sorted"], ck)
                    for t in ("v5", "v3", "v2")
                ):
                    meta_ck_hit_en += 1

        if h_u in bth_ru:
            tier, info = bth_ru[h_u]
            ck = int(info["clip_key"], 16)
            if bin_search_key(results[f"{tier}_ru"]["keys_sorted"], ck):
                ru_hit += 1
                ru_tier[tier] += 1
            else:
                misses_ru.append({"row": i, "reason": "clip_key not in bin", "text": text_ru})
        else:
            misses_ru.append(
                {
                    "row": i,
                    "sit": row.get("situation"),
                    "fac": row.get("faction"),
                    "hash": h_u,
                    "meta_has": meta.get("vpk_has_ru_v2") if meta else None,
                    "text": text_ru,
                }
            )

        if h_u in bth_en:
            tier, info = bth_en[h_u]
            ck = int(info["clip_key"], 16)
            if bin_search_key(results[f"{tier}_en"]["keys_sorted"], ck):
                en_hit += 1
                en_tier[tier] += 1
            else:
                misses_en.append({"row": i, "reason": "clip_key not in bin", "text": text_ru})
        else:
            misses_en.append(
                {
                    "row": i,
                    "sit": row.get("situation"),
                    "fac": row.get("faction"),
                    "hash": h_u,
                    "text": text_ru,
                }
            )

        if len(voices_ru.get(h_u, ())) > 1:
            multi_voice_rows += 1

    print("\n=== Coverage: data/speech_lines.csv ===")
    print(f"Total rows: {len(speech_rows)}")
    print(
        f"RU overlay (V5>V3>V2) by text_ru_hash -> binary clipKey: "
        f"{ru_hit}/{len(speech_rows)} ({100.0*ru_hit/len(speech_rows):.2f}%) tiers={dict(ru_tier)}"
    )
    print(
        f"EN overlay (V5>V3>V2) by text_ru_hash -> binary clipKey: "
        f"{en_hit}/{len(speech_rows)} ({100.0*en_hit/len(speech_rows):.2f}%) tiers={dict(en_tier)}"
    )
    print(f"speech_causal_meta text_hash exact match: {meta_hash_match}/{len(speech_rows)}")
    print(
        f"speech_causal_meta vpk_clip_key in binary VPK: "
        f"RU={meta_ck_hit_ru}/{len(speech_rows)}, EN={meta_ck_hit_en}/{len(speech_rows)}"
    )
    print(f"Lines with >1 distinct voice_id in RU overlay: {multi_voice_rows}")
    if misses_ru:
        print(f"Sample RU misses ({len(misses_ru)} total):")
        for m in misses_ru[:10]:
            print(" ", m)

    dlg_csv = REPO_ROOT / "data" / "dialogue_nodes.csv"
    dlg_static = 0
    dlg_hit_ru = 0
    dlg_hit_en = 0
    if dlg_csv.exists():
        for r in csv.DictReader(dlg_csv.open("r", encoding="utf-8", newline="")):
            txt = (r.get("ru") or "").strip()
            if not txt or "{" in txt:
                continue
            dlg_static += 1
            th = hex(fnv1a64_unsigned(txt))
            if th in bth_ru:
                t, info = bth_ru[th]
                if bin_search_key(results[f"{t}_ru"]["keys_sorted"], int(info["clip_key"], 16)):
                    dlg_hit_ru += 1
            if th in bth_en:
                t, info = bth_en[th]
                if bin_search_key(results[f"{t}_en"]["keys_sorted"], int(info["clip_key"], 16)):
                    dlg_hit_en += 1
        print("\n=== Coverage: data/dialogue_nodes.csv (static lines) ===")
        print(f"RU: {dlg_hit_ru}/{dlg_static} ({100.0*dlg_hit_ru/max(1,dlg_static):.2f}%)")
        print(f"EN: {dlg_hit_en}/{dlg_static} ({100.0*dlg_hit_en/max(1,dlg_static):.2f}%)")

    def check_lore_csv(rel_path: str, label: str):
        p = REPO_ROOT / rel_path
        rows = list(csv.DictReader(p.open("r", encoding="utf-8", newline="")))
        h_ru = 0
        h_en = 0
        miss_ru = []
        for idx, r in enumerate(rows):
            txt = (r.get("text_ru") or "").strip()
            th = hex(fnv1a64_unsigned(txt))
            if th in bth_ru:
                t, info = bth_ru[th]
                if bin_search_key(results[f"{t}_ru"]["keys_sorted"], int(info["clip_key"], 16)):
                    h_ru += 1
                else:
                    miss_ru.append((idx, r.get("id"), "bin miss"))
            else:
                miss_ru.append((idx, r.get("id"), th, txt[:40]))
            if th in bth_en:
                t, info = bth_en[th]
                if bin_search_key(results[f"{t}_en"]["keys_sorted"], int(info["clip_key"], 16)):
                    h_en += 1
        print(f"\n=== Coverage: {label} ({rel_path}) ===")
        print(f"RU: {h_ru}/{len(rows)} ({100.0*h_ru/max(1,len(rows)):.2f}%)")
        print(f"EN: {h_en}/{len(rows)} ({100.0*h_en/max(1,len(rows)):.2f}%)")
        if miss_ru:
            print(f"Sample misses ({len(miss_ru)}): {miss_ru[:5]}")
        return {"total": len(rows), "ru_hit": h_ru, "en_hit": h_en, "misses": miss_ru[:10]}

    unpc_stats = check_lore_csv("assets/lore/unique_npc_speech_ru.csv", "Unique NPCs")
    mob_stats = check_lore_csv("assets/lore/zombie_khton_vocal_ru.csv", "Creatures/Zombies/Khton")

    sample_text = (speech_rows[0]["text_ru"] or "").strip()
    hu_s = fnv1a64_unsigned(sample_text)
    hs_s = fnv1a64_signed_char_bug(sample_text)
    ascii_sample = "Hello world"
    print("\n=== FNV-1a 64-bit Signed vs Unsigned char Proof ===")
    print(
        f"ASCII {ascii_sample!r}: unsigned={hex(fnv1a64_unsigned(ascii_sample))} "
        f"signed={hex(fnv1a64_signed_char_bug(ascii_sample))} "
        f"equal={fnv1a64_unsigned(ascii_sample)==fnv1a64_signed_char_bug(ascii_sample)}"
    )
    print(f"Cyrillic row 0 {sample_text!r}:")
    print(f"  UTF-8 bytes[:6]: {list(sample_text.encode('utf-8')[:6])}")
    print(f"  unsigned uint8_t (Python & correct C++): {hex(hu_s)}")
    print(f"  signed char bug (C++ *p sign-extended):  {hex(hs_s)}")
    print(
        f"Rows where signed-char bug matches unsigned across {len(speech_rows)}: "
        f"{signed_bug_match}/{len(speech_rows)}"
    )

    cast_csv = REPO_ROOT / "tools" / "tts_voiceover" / "voice_cast.csv"
    cast_rows = list(csv.DictReader(cast_csv.open("r", encoding="utf-8", newline="")))
    cast_idx_by_id = {r["voice_id"].strip(): i for i, r in enumerate(cast_rows)}
    print("\n=== voice_cast.csv vs VPK voice_idx Check ===")
    print(f"voice_cast.csv count: {len(cast_rows)}")
    for tier in ("v2", "v3", "v5"):
        r = results[f"{tier}_ru"]
        mismatches = 0
        sample_mm = []
        bin_by_key = {}
        p = packs_dir / r["name"]
        with p.open("rb") as f:
            hdr = HDR_STRUCT.unpack(f.read(HDR_STRUCT.size))
            f.seek(hdr[5])
            idx_bytes = f.read(hdr[4] * ENTRY_STRUCT.size)
            for i in range(hdr[4]):
                k, _ro, _bs, _dm, vidx, gt = ENTRY_STRUCT.unpack_from(
                    idx_bytes, i * ENTRY_STRUCT.size
                )
                bin_by_key[k] = (vidx, gt)
        for e in r.get("json_entry_list", []):
            vid = e.get("voice_id", "")
            ck = int(e["clip_key"], 16)
            bvidx, bgt = bin_by_key.get(ck, (-1, -1))
            jvidx = int(e.get("voice_idx", -1))
            cvidx = cast_idx_by_id.get(vid, -1)
            if bvidx != jvidx or (cvidx != -1 and bvidx != cvidx):
                mismatches += 1
                if len(sample_mm) < 5:
                    sample_mm.append(
                        (e.get("id"), vid, f"cast={cvidx}", f"json={jvidx}", f"bin={bvidx}", f"bin_gt={bgt}")
                    )
        print(f"  {r['name']}: voice_idx mismatches={mismatches}/{len(r.get('json_entry_list', []))}")
        for s in sample_mm:
            print("    ", s)

    v2_sources = Counter(
        e.get("id", "").split("_", 1)[0] for e in results["v2_ru"].get("json_entry_list", [])
    )
    print(f"\n=== V2 clip ID prefixes ===\n  {dict(v2_sources)}")

    if args.json_out:
        summary = {
            "packs_dir": str(packs_dir),
            "packs": {
                k: {
                    kk: vv
                    for kk, vv in v.items()
                    if kk not in ("keys_set", "keys_sorted", "by_text_hash", "json_entry_list")
                }
                for k, v in results.items()
            },
            "speech_lines": {
                "total": len(speech_rows),
                "ru_hit": ru_hit,
                "en_hit": en_hit,
                "ru_tiers": dict(ru_tier),
                "en_tiers": dict(en_tier),
                "meta_hash_match": meta_hash_match,
                "meta_clip_key_ru": meta_ck_hit_ru,
                "meta_clip_key_en": meta_ck_hit_en,
                "multi_voice_rows": multi_voice_rows,
                "misses_ru_count": len(misses_ru),
                "misses_en_count": len(misses_en),
            },
            "dialogue_nodes": {
                "static_total": dlg_static,
                "ru_hit": dlg_hit_ru,
                "en_hit": dlg_hit_en,
            },
            "unique_npc": unpc_stats,
            "creatures": mob_stats,
            "fnv_signed_bug_matches": signed_bug_match,
        }
        args.json_out.parent.mkdir(parents=True, exist_ok=True)
        args.json_out.write_text(json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")

    return 1 if any_err else 0


if __name__ == "__main__":
    raise SystemExit(main())
