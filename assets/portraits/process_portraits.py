#!/usr/bin/env python3
"""Deterministic post-processing, calibration, provenance, and 6x4 contact sheet builder
for the GigaHrush 2 portrait pack (V5 + ZG3, 24 portraits).

Usage:
  python assets/portraits/process_portraits.py --src <dir_with_raw_nano_banana_images>
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import math
from pathlib import Path
from typing import Dict, List, Optional, Tuple

from PIL import Image, ImageDraw, ImageEnhance, ImageFont

PORTRAIT_SPEC: List[Tuple[str, str, str, str, str]] = [
    # (portrait_id, category, faction, role_or_bg, prompt_summary)
    ("player_str_loader", "player_bg", "own", "bg_str_loader", "Stocky late-30s Soviet depot rigger in dark quilted bushlat, wool sweater, leather strap, soot on cheekbones, warm amber depot lamp"),
    ("player_agi_courier", "player_bg", "own", "bg_agi_courier", "Lean mid-20s Soviet vent/metro runner in faded olive-grey windbreaker and coarse grey wool scarf, cold DRL fluorescent tube"),
    ("player_int_engineer", "player_bg", "own", "bg_int_engineer", "Gaunt early-40s Soviet KIPiA mainframe engineer in wire/horn-rimmed glasses, dark navy khalat, pen in pocket, cold fluorescent"),
    ("player_cha_broker", "player_bg", "own", "bg_cha_broker", "Shrewd 45yo Soviet bazaar broker in dark grey rabbit-fur ushanka and brown sheepskin tulup collar, sly squint, warm stairwell bulb"),
    ("player_wil_hermit", "player_bg", "own", "bg_wil_hermit", "Intense late-30s Samosbor survivor in coarse frayed grey wool turtleneck and olive canvas coat, scarred temple, cold concrete"),
    ("player_end_stoker", "player_bg", "own", "bg_end_stoker", "Sinewy early-40s boiler stoker in knit worker cap, singed ochre canvas brezentovaya roba, soot on nose, dim furnace-amber light"),
    ("player_vit_orderly", "player_bg", "own", "bg_vit_orderly", "Tired early-30s infirmary orderly in stained off-white medical khalat over dark telogreika, gauze mask on neck, pale fluorescent"),
    ("player_spd_scavenger", "player_bg", "own", "bg_spd_scavenger", "Wiry 30s collector scavenger in damp hooded canvas storm jacket (shtormovka) with bakelite lantern strap on neck, wet tunnel"),
    ("cit_resident_m1", "faction_pool", "citizens", "resident_male", "Exhausted 40s Soviet panel-block resident man in worn wool sweater and flat cap under dim stairwell bulb"),
    ("cit_resident_f1", "faction_pool", "citizens", "resident_female", "Stern 50s Soviet woman in dark wool headscarf (platok) and heavy drab coat, tired resolute eyes"),
    ("cit_elder_m1", "faction_pool", "citizens", "elder_male", "Weathered 65yo Soviet block elder in round spectacles, faded knitted vest over collared shirt, deep wrinkles"),
    ("liq_trooper_m1", "faction_pool", "liquidators", "trooper_male", "Hardened Soviet liquidator trooper in steel SSh-68 helmet and olive-drab canvas hazmat jacket, soot and grime"),
    ("liq_hazmat_m1", "faction_pool", "liquidators", "hazmat_male", "Grim Soviet liquidator wearing weathered grey rubber GP-5/IP-4 gas mask with scratched round glass lenses and olive hood"),
    ("liq_officer_m1", "faction_pool", "liquidators", "officer_male", "Stern 45yo Soviet liquidator sergeant in faded wool shinel greatcoat and plain dark olive cap without insignia"),
    ("sci_researcher_m1", "faction_pool", "scientists", "researcher_male", "Pale gaunt 35yo Soviet NII researcher in dull off-white lab coat and thick-rimmed glasses under cold DRL light"),
    ("sci_biohazard_f1", "faction_pool", "scientists", "biohazard_female", "Focused 35yo Soviet female lab technician in protective goggles, cloth respirator pulled to chin, stained white lab coat"),
    ("sci_chief_m1", "faction_pool", "scientists", "chief_male", "Grey-haired 60yo Soviet laboratory chief in worn lab coat over dark turtleneck, heavy bags under stern eyes"),
    ("cul_acolyte_m1", "faction_pool", "cultists", "acolyte_male", "Hollow-eyed Seam cultist acolyte in frayed dark burlap/canvas hood, ritual ash smudges and healed cheek scars"),
    ("cul_prophet_m1", "faction_pool", "cultists", "prophet_male", "Emaciated feverish-eyed Soviet Seam preacher with candle soot on forehead, matted beard, dark wax-stained robe"),
    ("wild_raider_m1", "faction_pool", "wild", "raider_male", "Scarred tunnel raider in torn dirty ushanka, stained rag bandana around neck, battered quilted vatnik"),
    ("wild_mutant_m1", "faction_pool", "wild", "mutant_male", "Samosbor-warped human with gaunt ash-grey skin, deeply sunken haunted eyes, cracked dry lips, ragged coat"),
    ("key_bazaar_boss", "key_npc", "own", "bazaar_boss", "Heavy-set 55yo Bazaar Boss in dark astrakhan/fur hat and thick leather-trimmed winter coat, calculating gaze"),
    ("key_clinic_doc", "key_npc", "own", "clinic_doc", "Exhausted 50yo Infirmary Chief Surgeon with surgical spectacles pushed onto forehead, stained white smock, pale fluorescent"),
    ("key_lift_dispatcher", "key_npc", "own", "lift_dispatcher", "Weathered 45yo Lift Shaft Dispatcher in worn Bakelite Soviet radio headset around neck/ears and grey technician jacket"),
]

TARGET_SIZE = 256
LUMA_MIN = 45.0
LUMA_MAX = 135.0
P95_MAX = 240.0
P05_MIN = 6.0


def luma_stats(img: Image.Image) -> Tuple[float, float, float]:
    gray = img.convert("L")
    hist = gray.histogram()
    total = sum(hist)
    mean = sum(i * c for i, c in enumerate(hist)) / total

    def pct(p: float) -> float:
        target = total * p
        acc = 0
        for i, c in enumerate(hist):
            acc += c
            if acc >= target:
                return float(i)
        return 255.0

    return mean, pct(0.05), pct(0.95)


def center_crop_square(img: Image.Image) -> Image.Image:
    w, h = img.size
    side = min(w, h)
    left = (w - side) // 2
    top = (h - side) // 2
    return img.crop((left, top, left + side, top + side))


def calibrate_portrait(img: Image.Image) -> Image.Image:
    out = img.convert("RGB")
    mean, p05, p95 = luma_stats(out)

    # Only adjust if outside strict UI readability bounds.
    if mean < LUMA_MIN:
        gain = min(1.35, (LUMA_MIN + 8.0) / max(mean, 1.0))
        out = ImageEnhance.Brightness(out).enhance(gain)
        mean, p05, p95 = luma_stats(out)
    elif mean > LUMA_MAX:
        gain = max(0.70, (LUMA_MAX - 8.0) / max(mean, 1.0))
        out = ImageEnhance.Brightness(out).enhance(gain)
        mean, p05, p95 = luma_stats(out)

    if p95 > P95_MAX or p05 < P05_MIN:
        # Soft shoulder/toe lift to prevent pure white blowouts or crushed black holes.
        lo = 6.0 if p05 < P05_MIN else 0.0
        hi = 238.0 if p95 > P95_MAX else 255.0
        lut = [int(round(lo + (hi - lo) * (v / 255.0))) for v in range(256)]
        out = out.point(lut * 3)

    return out


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    h.update(path.read_bytes())
    return h.hexdigest()


def find_source_image(src_dirs: List[Path], portrait_id: str) -> Optional[Path]:
    candidates: List[Path] = []
    for d in src_dirs:
        if not d.exists():
            continue
        for ext in ("*.png", "*.jpg", "*.jpeg", "*.webp"):
            for p in d.glob(ext):
                stem = p.stem.lower()
                if stem == portrait_id or stem.startswith(portrait_id + "_"):
                    candidates.append(p)
    if not candidates:
        return None
    candidates.sort(key=lambda p: p.stat().st_mtime, reverse=True)
    return candidates[0]


def build_contact_sheet(
    out_dir: Path,
    results: Dict[str, Dict[str, str]],
) -> Path:
    cols, rows = 6, 4
    cell_w, cell_h = 276, 316
    pad = 12
    header_h = 44
    sheet_w = cols * cell_w + pad * 2
    sheet_h = header_h + rows * cell_h + pad * 2

    sheet = Image.new("RGB", (sheet_w, sheet_h), (18, 20, 22))
    draw = ImageDraw.Draw(sheet)
    font = ImageFont.load_default()

    ready_count = sum(1 for r in results.values() if r["status"] == "ready")
    draw.text(
        (pad, 14),
        f"GIGAHRUSH 2 PORTRAIT PACK (V5+ZG3) | READY: {ready_count}/24 | 256x256 + 64x64 UI PREVIEW",
        fill=(185, 220, 175),
        font=font,
    )

    for idx, (pid, cat, faction, role, _) in enumerate(PORTRAIT_SPEC):
        r = idx // cols
        c = idx % cols
        x0 = pad + c * cell_w
        y0 = header_h + pad + r * cell_h
        box_x = x0 + 10
        box_y = y0 + 6

        meta = results[pid]
        if meta["status"] == "ready":
            im = Image.open(out_dir / f"{pid}.png").convert("RGB")
            sheet.paste(im, (box_x, box_y))
            # Embed a 64x64 UI readability inset in bottom-right corner with 1px dark border
            thumb = im.resize((64, 64), Image.Resampling.LANCZOS)
            tx, ty = box_x + 256 - 66, box_y + 256 - 66
            draw.rectangle((tx - 2, ty - 2, tx + 65, ty + 65), fill=(12, 14, 16), outline=(140, 180, 130))
            sheet.paste(thumb, (tx, ty))
            draw.rectangle((box_x - 1, box_y - 1, box_x + 256, box_y + 256), outline=(95, 130, 90))
            label2 = f"[{faction}] L={meta['mean_luma']} p05={meta['p05']} p95={meta['p95']}"
            col1 = (210, 235, 205)
            col2 = (150, 175, 150)
        else:
            draw.rectangle((box_x, box_y, box_x + 255, box_y + 255), fill=(28, 30, 33), outline=(72, 62, 62))
            draw.line((box_x, box_y, box_x + 255, box_y + 255), fill=(48, 42, 42))
            draw.line((box_x + 255, box_y, box_x, box_y + 255), fill=(48, 42, 42))
            draw.text((box_x + 48, box_y + 112), "PENDING NANO BANANA", fill=(195, 130, 110), font=font)
            draw.text((box_x + 62, box_y + 128), "QUOTA RESET (429)", fill=(155, 110, 100), font=font)
            label2 = f"[{faction}] {role} (pending_quota)"
            col1 = (170, 165, 160)
            col2 = (125, 118, 115)

        draw.text((box_x, box_y + 262), pid, fill=col1, font=font)
        draw.text((box_x, box_y + 278), label2, fill=col2, font=font)

    sheet_path = out_dir / "portraits_contact_sheet.png"
    sheet.save(sheet_path, format="PNG", optimize=True)
    return sheet_path


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--src", action="append", default=[], help="Source directories containing raw Nano Banana images")
    parser.add_argument("--out", default=str(Path(__file__).resolve().parent), help="Output assets/portraits directory")
    args = parser.parse_args()

    out_dir = Path(args.out).resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    src_dirs = [Path(s).resolve() for s in args.src]

    results: Dict[str, Dict[str, str]] = {}
    failures: List[str] = []

    for pid, cat, faction, role, prompt_summary in PORTRAIT_SPEC:
        dst = out_dir / f"{pid}.png"
        src = find_source_image(src_dirs, pid)
        if src is not None:
            with Image.open(src) as raw:
                cropped = center_crop_square(raw)
                resized = cropped.resize((TARGET_SIZE, TARGET_SIZE), Image.Resampling.LANCZOS)
                calibrated = calibrate_portrait(resized)
                calibrated.save(dst, format="PNG", optimize=True)

        if dst.exists():
            with Image.open(dst) as check_im:
                w, h = check_im.size
                mode = check_im.mode
                mean, p05, p95 = luma_stats(check_im)
            digest = sha256_file(dst)
            if (w, h) != (TARGET_SIZE, TARGET_SIZE) or mode != "RGB":
                failures.append(f"{pid}: bad dims/mode {w}x{h} {mode}")
            if not (LUMA_MIN <= mean <= LUMA_MAX and p95 <= P95_MAX and p05 >= P05_MIN):
                failures.append(f"{pid}: luma out of bounds mean={mean:.1f} p05={p05:.1f} p95={p95:.1f}")
            results[pid] = {
                "portrait_id": pid,
                "category": cat,
                "faction": faction,
                "role_or_bg": role,
                "file": f"assets/portraits/{pid}.png",
                "status": "ready",
                "width": str(w),
                "height": str(h),
                "mean_luma": f"{mean:.1f}",
                "p05": f"{p05:.0f}",
                "p95": f"{p95:.0f}",
                "sha256": digest,
                "prompt_summary": prompt_summary,
            }
        else:
            results[pid] = {
                "portrait_id": pid,
                "category": cat,
                "faction": faction,
                "role_or_bg": role,
                "file": f"assets/portraits/{pid}.png",
                "status": "pending_quota",
                "width": "0",
                "height": "0",
                "mean_luma": "",
                "p05": "",
                "p95": "",
                "sha256": "",
                "prompt_summary": prompt_summary,
            }

    manifest_path = out_dir / "portraits_manifest.csv"
    with manifest_path.open("w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(
            f,
            fieldnames=[
                "portrait_id", "category", "faction", "role_or_bg",
                "file", "status", "width", "height", "mean_luma", "p05", "p95", "sha256",
            ],
        )
        writer.writeheader()
        for pid, *_ in PORTRAIT_SPEC:
            row = {k: results[pid][k] for k in writer.fieldnames}
            writer.writerow(row)

    prov_path = out_dir / "PROVENANCE.csv"
    with prov_path.open("w", encoding="utf-8", newline="") as f:
        writer = csv.DictWriter(
            f,
            fieldnames=[
                "portrait_id", "file", "source", "model", "license", "status", "sha256", "prompt_summary",
            ],
        )
        writer.writeheader()
        for pid, *_ in PORTRAIT_SPEC:
            r = results[pid]
            writer.writerow({
                "portrait_id": pid,
                "file": r["file"],
                "source": "internal:image-generator",
                "model": "gemini-nano-banana-3",
                "license": "project-original",
                "status": r["status"],
                "sha256": r["sha256"],
                "prompt_summary": r["prompt_summary"],
            })

    sheet_path = build_contact_sheet(out_dir, results)
    ready = [r for r in results.values() if r["status"] == "ready"]
    print(f"PORTRAITS_PROCESSED ready={len(ready)}/24 pending={24 - len(ready)} sheet={sheet_path}")
    for r in ready:
        print(
            f"  OK {r['portrait_id']:22s} {r['width']}x{r['height']} "
            f"mean={r['mean_luma']} p05={r['p05']} p95={r['p95']} sha256={r['sha256'][:16]}..."
        )
    if failures:
        print("FAILURES:")
        for msg in failures:
            print("  " + msg)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
