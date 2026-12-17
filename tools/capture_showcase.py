#!/usr/bin/env python3
"""Automated 9-shot Visual QA Showcase capture & metrics harness for GigaHrush 2.

Captures a comprehensive multi-floor, multi-lighting, multi-VRAM showcase matrix
through the engine's real headless capture pipeline (`gigahrush2 --shot ... --frames N
--floor F --exec "..." --save-dir <isolated>`), inspects every rendered PNG with
Pillow + NumPy, parses `[gpu-shot]` / `[cpu-shot]` / `[report]` / `[konsol]` telemetry
from stderr, flags visual regressions automatically, and emits machine-readable
`showcase_report.json` + critic-ready `showcase_report.md`.

Verified CLI flags (src/app/main.cpp):
    --shot <png>        Capture path
    --frames <N>        Number of submitted frames before capture
    --floor <F>         Start floor (4=padic, 5=blame, 6=khrushi)
    --exec "<cmds>"     Semicolon-separated console commands (src/game/console.cpp)
    --ride <N>          Optional elevator floor descents before capture
    --save-dir <dir>    Isolated save directory so player slots never collide
    --no-crt / --no-hud Optional presentation toggles
    GIGA_TEX_MIP_SKIP   0=2K native, 1=1K low-VRAM, 2=512 ultra-low-VRAM

Examples:
    python tools/capture_showcase.py --help
    python tools/capture_showcase.py --list
    python tools/capture_showcase.py --dry-run
    python tools/capture_showcase.py --shots f4_padic_corridor,f6_khrushi_street
    python tools/capture_showcase.py --exe build-win/Release/gigahrush2.exe --out C:/Temp/gh2_qa
    python tools/capture_showcase.py --analyze-only C:/Temp/gh2_qa
"""

from __future__ import annotations

import argparse
from dataclasses import asdict, dataclass, field
import datetime as dt
import json
import math
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import time
from typing import Dict, List, Optional, Sequence, Tuple

try:
    import numpy as np
    from PIL import Image
except ImportError:
    np = None  # type: ignore[assignment]
    Image = None  # type: ignore[assignment]


REPO_ROOT = Path(__file__).resolve().parent.parent

# Verified console command verbs registered in src/game/console.cpp
KNOWN_CONSOLE_VERBS = frozenset({
    "prop",
    "crate",
    "give",
    "drop",
    "use",
    "deal",
    "answer",
    "wait",
    "gear",
    "equip",
    "unequip",
    "attr",
    "perk",
    "pos",
    "goto",
    "need",
    "find",
    "look",
    "effect",
    "npc",
    "macro",
    "net",
    "lift_time",
    "materials",
    "spawn",
    "sphere",
    "carve",
    "carry",
    "bloknet",
})

# Verified floor numbers claimed in data/floors.csv (all 20 playable floors)
VALID_FLOORS = frozenset({
    -2, -1, 1, 2, 3, 4, 5, 6, 7, 8, 9, 12, 13, 14, 15, 16, 17, 18, 19, 20
})

# Default warning thresholds for automated visual regression triage
WARN_BLACK_PCT = 65.0
WARN_CLIPPED_PCT = 20.0
WARN_FLAT_STD = 3.0
WARN_MAGENTA_PCT = 0.50


@dataclass(frozen=True)
class ShowcaseShot:
    """Declarative specification for one showcase QA scene."""

    shot_id: str
    floor: int
    floor_name: str
    title: str
    category: str
    frames: int
    mip_skip: int
    exec_script: str
    inspect_focus: str
    ride: int = 0
    no_hud: bool = False
    no_crt: bool = False


SHOWCASE_MATRIX: Tuple[ShowcaseShot, ...] = (
    ShowcaseShot(
        shot_id="f4_padic_corridor",
        floor=4,
        floor_name="padic",
        title="Floor 4 (Padic) — Lit Corridor & Stairwell Vista",
        category="interior_corridor",
        frames=240,
        mip_skip=0,
        exec_script="goto 28 16 21; look 0.06 -0.04; wait 30; pos",
        inspect_focus=(
            "Residential storey (b=21 >= 18) lit hallway & stairwell mouth: painted concrete walls, "
            "terrazzo corridor & stair treads, overhead bulb falloff, zero tiling grid, CRT/HUD readability."
        ),
    ),
    ShowcaseShot(
        shot_id="f4_padic_room_items",
        floor=4,
        floor_name="padic",
        title="Floor 4 (Padic) — Lit Room Props, Crate & Weapons Close-Up",
        category="interior_props",
        frames=240,
        mip_skip=0,
        exec_script=(
            "goto 37 25 21; look -2.15 0.0; prop terminal; "
            "look -0.95 0.0; crate weapon_crate; "
            "goto 37 24 21; look 0.00 0.0; drop ak47 1; drop axe 1; "
            "goto 38 24 21; look 0.00 0.0; drop crowbar 1; "
            "goto 36 24 21; look 0.00 0.0; drop hammer 1; "
            "give flashlight 1; equip flashlight rmb; "
            "goto 37 26 21; look -1.57 -0.22; wait 30; pos"
        ),
        inspect_focus=(
            "Spacious lit residential room (x=34..41, y=22..27, b=21) viewed from +Y looking -Y: "
            "front-facing 3D terminal CRT/keyboard, front-facing military supply crate, and broadside "
            "3D .glb weapons/tools (AK-47, axe, crowbar, hammer) on parquet."
        ),
    ),
    ShowcaseShot(
        shot_id="f5_blame_megastructure",
        floor=5,
        floor_name="blame",
        title="Floor 5 (Blame) — Industrial Megastructure Vista",
        category="megastructure",
        frames=240,
        mip_skip=0,
        exec_script=(
            "goto 38 48 23; give flashlight 1; equip flashlight rmb; "
            "look -0.20 0.10; wait 40; pos"
        ),
        inspect_focus=(
            "Elevated open town platform (z=23) overlooking cyclopean concrete & brick megastructure wall, "
            "cantilevered industrial gallery with floodlights, recessed shaft window, and slab_tan deck "
            "without black-void collapse."
        ),
    ),
    ShowcaseShot(
        shot_id="f6_khrushi_street",
        floor=6,
        floor_name="khrushi",
        title="Floor 6 (Khrushi) — Courtyard & Street Exterior (2K Native)",
        category="exterior_street",
        frames=240,
        mip_skip=0,
        exec_script="goto 15 32 3; look 0.60 0.12; wait 30; pos",
        inspect_focus=(
            "Unobstructed street vista (zero pole occlusion): 10-storey brick & panel facades, "
            "lit apartment windows, asphalt road, sidewalks, receding streetlamps, overhead wires, "
            "and torus night atmosphere (2K baseline)."
        ),
    ),
    ShowcaseShot(
        shot_id="f6_khrushi_apartment",
        floor=6,
        floor_name="khrushi",
        title="Floor 6 (Khrushi) — Lit Apartment Interior & Furniture",
        category="interior_apartment",
        frames=240,
        mip_skip=0,
        exec_script="goto 29 40 3; look 0.85 -0.06; wait 30; pos",
        inspect_focus=(
            "Brightly lit Soviet apartment interior with ceiling bulb, textured plaster & brick walls, "
            "window looking out onto lit street/buildings, hexagonal linoleum floor, and room furniture."
        ),
    ),
    ShowcaseShot(
        shot_id="f6_weapons_gear",
        floor=6,
        floor_name="khrushi",
        title="Floor 6 (Khrushi) — Staged 3D Weapons, HUD Hands, Terminal & Soviet Gear",
        category="weapons_gear",
        frames=240,
        mip_skip=0,
        exec_script=(
            "goto 18 34 3; look -2.15 0.0; prop terminal; "
            "look -0.95 0.0; crate weapon_crate; "
            "goto 18 33 3; look 0.00 0.0; drop ak47 1; drop makarov 1; "
            "goto 19 33 3; look 0.00 0.0; drop crowbar 1; drop axe 1; "
            "goto 18 33 3; look 0.00 0.0; drop hammer 1; "
            "give ak47 1; give ammo_762 30; give flashlight 1; "
            "equip ak47; equip flashlight rmb; "
            "goto 18 35 3; look -1.57 -0.24; wait 50; pos"
        ),
        inspect_focus=(
            "Lit grey concrete sidewalk showcase viewed from +Y looking -Y: front-facing 3D terminal "
            "CRT/keyboard, front-facing supply crate, broadside 3D .glb weapons/tools (AK-47, Makarov, "
            "crowbar, axe, hammer), and HUD hand indicators (LMB AK-47, RMB flashlight)."
        ),
    ),
    ShowcaseShot(
        shot_id="f6_mip1_1k",
        floor=6,
        floor_name="khrushi",
        title="Floor 6 (Khrushi) — 1K Low-VRAM Parity Check (GIGA_TEX_MIP_SKIP=1)",
        category="vram_parity_1k",
        frames=240,
        mip_skip=1,
        exec_script="goto 15 32 3; look 0.60 0.12; wait 30; pos",
        inspect_focus=(
            "Exact side-by-side comparison vs f6_khrushi_street (2K): VRAM savings "
            "and acceptable surface detail retention at 1K (mip skip 1)."
        ),
    ),
    ShowcaseShot(
        shot_id="f6_mip2_512",
        floor=6,
        floor_name="khrushi",
        title="Floor 6 (Khrushi) — 512 Ultra-Low-VRAM Parity Check (GIGA_TEX_MIP_SKIP=2)",
        category="vram_parity_512",
        frames=240,
        mip_skip=2,
        exec_script="goto 15 32 3; look 0.60 0.12; wait 30; pos",
        inspect_focus=(
            "Exact side-by-side comparison vs f6_khrushi_street (2K) and f6_mip1_1k (1K): "
            "minimum-spec VRAM budget and zero broken normals/mip artefacts at 512."
        ),
    ),
    ShowcaseShot(
        shot_id="f6_bloknet_ui",
        floor=6,
        floor_name="khrushi",
        title="Floor 6 (Khrushi) — Khrushnet Blok-Board CRT Terminal UI",
        category="crt_ui",
        frames=240,
        mip_skip=0,
        exec_script="goto 15 32 3; look 0.60 0.12; bloknet; wait 15; pos",
        inspect_focus=(
            "Khrushnet Blok-Board CRT terminal overlay over clean F6 street backdrop: Soviet-punk "
            "phosphor green/amber KIPiA styling, 0px rounding, crisp Cyrillic legibility, zero glyph "
            "clipping or overlap."
        ),
    ),
)

ALL20_HERO_MATRIX: Tuple[ShowcaseShot, ...] = (
    ShowcaseShot(
        shot_id="hero_f-2_reactor",
        floor=-2,
        floor_name="reactor",
        title="Floor -2 (Reactor) — BShU Upper Control Ring Over Cherenkov Core",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 34 48 14; look 0.00 -0.18; wait 30; pos",
        inspect_focus=(
            "Upper BShU observation ring (z=14) looking east through glazed control portal into "
            "Cherenkov-lit reactor core (48,48): glowing coolant moat, cooling conduits, upper "
            "flank cover, and cold-vs-emergency light contrast."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f-1_metro",
        floor=-1,
        floor_name="metro",
        title="Floor -1 (Metro) — Station Platform, Abandoned Train Cars & Tunnel Red",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 14 22 3; look 0.28 -0.04; wait 30; pos",
        inspect_focus=(
            "Marble south platform (x=14, y=22, z=3) looking ENE across tracks and abandoned "
            "metro cars toward opposite platform and red-lit tunnel mouth: clear depth >24m, "
            "warm sodium/DRL platform vs red emergency tunnel contrast."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f1_conduit",
        floor=1,
        floor_name="conduit",
        title="Floor 1 (Conduit) — Mid-Tier Catwalk & Glazed Methane Aquarium",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 26 24 13; look -0.35 -0.10; wait 30; pos",
        inspect_focus=(
            "Elevated steel catwalk (z=13, y=24) overlooking glazed gas aquarium (28..42, 10..22): "
            "layered pipes, industrial rails, caisson depth >22m, and glowing gas pockets behind glass."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f2_depot",
        floor=2,
        floor_name="depot",
        title="Floor 2 (Depot) — Overhead Crane Gantry Over Brick Track Nave",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 28 48 20; look 0.04 -0.22; wait 30; pos",
        inspect_focus=(
            "High crown gantry (z=20, y=48) sweeping east down the vaulted brick repair nave: "
            "receding inspection pits, water/fuel shimmer below, crane rails, sodium vs DRL depth."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f3_collector",
        floor=3,
        floor_name="collector",
        title="Floor 3 (Collector) — Elevated Canal Catwalk Into Flooded Rotunda",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 36 44 13; look 0.30 -0.18; wait 30; pos",
        inspect_focus=(
            "Upper steel catwalk (z=13, y=44) looking ENE into the flooded vaulted rotunda (48,48): "
            "diagonal rotunda bridges, submerged drainage canals, pipe arches, warm/cold light split."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f4_padic",
        floor=4,
        floor_name="padic",
        title="Floor 4 (Padic) — Multi-Storey Stairwell & Lit Residential Hallway",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 28 16 21; look 0.06 -0.04; wait 30; pos",
        inspect_focus=(
            "Residential storey (z=21) corridor & stairwell vista: worn terrazzo, painted Soviet "
            "panel walls, warm stair bulb vs cold DRL contrast, zero clipping."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f5_blame",
        floor=5,
        floor_name="blame",
        title="Floor 5 (Blame) — Megastructure Abyss Vista & Cantilevered Galleries",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 38 48 23; give flashlight 1; equip flashlight rmb; look -0.20 0.10; wait 40; pos",
        inspect_focus=(
            "Elevated town deck (z=23) overlooking cyclopean concrete/brick megastructure shaft, "
            "cantilevered galleries, red/cyan beacons, and abyss depth >40m."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f6_khrushi",
        floor=6,
        floor_name="khrushi",
        title="Floor 6 (Khrushi) — Courtyard Street, Lit Windows & S1 Kiosk Approach",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 15 32 3; look 0.60 0.12; wait 30; pos",
        inspect_focus=(
            "Unobstructed Soviet courtyard street vista (z=3): 10-storey panel/brick facades, "
            "warm porch bulbs vs cold stairwells, streetlamps, overhead wires, clear sky depth."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f7_boiler",
        floor=7,
        floor_name="boiler",
        title="Floor 7 (Boiler) — Mid-Tier Catwalk Facing 20m Central Boiler Furnace",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 28 38 15; look 0.45 -0.05; wait 30; pos",
        inspect_focus=(
            "West catwalk (z=15) looking NE toward the monumental central boiler cylinder (48,48): "
            "glowing firebox slits, spiral ramp, diagonal shields below, warm sodium vs blue shadows."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f8_archive",
        floor=8,
        floor_name="archive",
        title="Floor 8 (Archive) — Tier-2 Computer Hall Balcony Over Server Aquarium",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 26 24 11; look 0.00 -0.16; wait 30; pos",
        inspect_focus=(
            "Upper catwalk rim (z=11) inside West EVM Aquarium (24..54, 8..40) looking east across "
            "receding magnetic-tape racks, glazed server walls, and cold/amber telemetry lighting."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f9_hydroponics",
        floor=9,
        floor_name="hydroponics",
        title="Floor 9 (Hydroponics) — Central Greenhouse Catwalk Over Bio-Terraces",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 28 43 11; look 0.08 -0.16; wait 30; pos",
        inspect_focus=(
            "Elevated glass-railed catwalk (z=11, y=43) cutting east across Dome 0 (22..64, 22..64): "
            "layered irrigated soil beds below, glazed greenhouse ribs, quartz UV vs warm grow lights."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f12_infirmary",
        floor=12,
        floor_name="infirmary",
        title="Floor 12 (Infirmary) — Tier-2 Quarantine Atrium & Glazed Isolation Boxes",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 33 44 11; look 0.05 -0.18; wait 30; pos",
        inspect_focus=(
            "Balcony rim (z=11, x=33) overlooking West Quarantine Atrium well (34..54, 34..54): "
            "stacked glazed isolation wards, alcohol spills below, sterile quartz UV vs emergency red."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f13_substation",
        floor=13,
        floor_name="substation",
        title="Floor 13 (Substation) — High-Voltage Catwalk & 52m Transformer Vault",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 32 48 15; look 0.05 -0.14; wait 30; pos",
        inspect_focus=(
            "Elevated steel catwalk (z=15, y=48) looking east across the soaring transformer hall: "
            "overhead busbars, vertical cable conduits, massive transformers below, welding/sodium contrast."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f14_bazaar",
        floor=14,
        floor_name="bazaar",
        title="Floor 14 (Bazaar) — Multi-Tier Shanghai Market Well & Warm Stall Glow",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 36 46 13; look 0.05 -0.22; wait 30; pos",
        inspect_focus=(
            "Tier-3 market balcony (z=13, x=36) overlooking the multi-storey well (38..54, 38..54): "
            "stacked merchant stalls, glazed displays, plaster/rust backwalls, warm amber bustle."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f15_slaughterhouse",
        floor=15,
        floor_name="slaughterhouse",
        title="Floor 15 (Slaughterhouse) — High Catwalk Over Suspended Acid Vats",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 48 24 18; look 1.57 -0.22; wait 30; pos",
        inspect_focus=(
            "High axial catwalk (z=18, x=48) looking north down the vaulted butcher nave: "
            "suspended glass-bottom acid vats flanked by red beacons, Cherenkov underglow, floor troughs."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f16_clinic_lab",
        floor=16,
        floor_name="clinic_lab",
        title="Floor 16 (Clinic Lab) — Observation Gallery Over Glazed Vivarium",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 51 101 9; look -1.25 -0.16; wait 30; pos",
        inspect_focus=(
            "North observation gallery (z=9, clear of parapet/ward walls) looking SSE into the "
            "vivarium hall: breakable glass quarantine chambers, central fortified triage post, "
            "sterile quartz UV vs breached red alarm glow."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f17_vent_tower",
        floor=17,
        floor_name="vent_tower",
        title="Floor 17 (Vent Tower) — Upper Ring Balcony Facing Giant Exhaust Turbine",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 52 64 27; look 0.00 -0.14; wait 30; pos",
        inspect_focus=(
            "Tier-3 inner ring catwalk (z=27, x=52, y=64) looking east across the central exhaust "
            "shaft (64,64): huge turbine blades, multi-tier rings above and below, red/UV depth."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f18_laundry",
        floor=18,
        floor_name="laundry",
        title="Floor 18 (Laundry) — Upper Drying Deck Over Steam Cross & Acid Lofts",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 63 40 13; look 1.57 -0.12; wait 30; pos",
        inspect_focus=(
            "Upper steel deck (z=13, x=63) looking north down the central drainage cross toward "
            "elevated glass steam chambers and acid tanks: sodium bridge pools, vertical depth >30m."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f19_cantina",
        floor=19,
        floor_name="cantina",
        title="Floor 19 (Cantina) — Grand Dining Hall, Serving Counters & Hot Kitchen",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 25 40 3; look 0.00 -0.04; wait 30; pos",
        inspect_focus=(
            "West entrance of the grand Soviet dining hall (z=3, x=25, y=40 — clear of tables, "
            "columns at 30/50, and western barriers at y=35/45) looking east across checkered tiles, "
            "dining tables, serving counters (x=56), glazed pass-through, and warm sodium kitchen glow."
        ),
    ),
    ShowcaseShot(
        shot_id="hero_f20_cryo_vault",
        floor=20,
        floor_name="cryo_vault",
        title="Floor 20 (Cryo Vault) — Tier-2 Ring Over Glazed Pressurized Cryo-Tanks",
        category="hero_all20",
        frames=240,
        mip_skip=0,
        exec_script="goto 33 48 9; look 0.05 -0.14; wait 30; pos",
        inspect_focus=(
            "West Tier-2 atrium ring (z=9, x=33, y=48) looking east across the central cryo atrium "
            "(48,48): breakable glass-walled pressurized cryo-tanks with pipe hoops, BShU island, "
            "Cherenkov blue vs pulsing red corner beacons."
        ),
    ),
)

ALL_SHOTS_MATRIX: Tuple[ShowcaseShot, ...] = SHOWCASE_MATRIX + ALL20_HERO_MATRIX
SHOT_BY_ID: Dict[str, ShowcaseShot] = {s.shot_id: s for s in ALL_SHOTS_MATRIX}

SHOT_SETS: Dict[str, Tuple[ShowcaseShot, ...]] = {
    "core9": SHOWCASE_MATRIX,
    "all20": ALL20_HERO_MATRIX,
    "full": ALL_SHOTS_MATRIX,
}


@dataclass
class ImageMetrics:
    width: int = 0
    height: int = 0
    file_bytes: int = 0
    mean_luma: float = 0.0
    p50_luma: float = 0.0
    p95_luma: float = 0.0
    pct_black: float = 0.0
    pct_clipped: float = 0.0
    color_std: float = 0.0
    pct_magenta: float = 0.0
    finite: bool = True


@dataclass
class TelemetryMetrics:
    gpu_name: str = ""
    gpu_frame_ms: Optional[float] = None
    gpu_frame_peak_ms: Optional[float] = None
    gpu_frame_dropped: Optional[int] = None
    gpu_passes_ms: Dict[str, float] = field(default_factory=dict)
    cpu_wall_median_ms: Optional[float] = None
    cpu_wall_p90_ms: Optional[float] = None
    cpu_wall_peak_ms: Optional[float] = None
    vram_alloc_mib: Optional[float] = None
    vram_device_local_size_mib: Optional[float] = None
    vram_device_local_budget_mib: Optional[float] = None
    vram_device_local_used_mib: Optional[float] = None
    vram_spill_warning: bool = False
    scene_floor: Optional[int] = None
    scene_pos: Optional[List[float]] = None
    scene_yaw: Optional[float] = None
    scene_pitch: Optional[float] = None
    shot_saved: bool = False
    console_errors: List[str] = field(default_factory=list)
    font_warnings: List[str] = field(default_factory=list)


@dataclass
class ShotResult:
    shot_id: str
    floor: int
    floor_name: str
    title: str
    category: str
    mip_skip: int
    frames: int
    inspect_focus: str
    command: List[str]
    env_overrides: Dict[str, str]
    png_path: str
    log_path: str
    status: str  # DRY_RUN | PASS | WARN | FAIL
    return_code: Optional[int] = None
    wall_sec: float = 0.0
    image: Optional[ImageMetrics] = None
    telemetry: TelemetryMetrics = field(default_factory=TelemetryMetrics)
    warnings: List[str] = field(default_factory=list)


def discover_executable(repo_root: Path) -> Optional[Path]:
    """Locate a built gigahrush2 binary across standard Windows/POSIX build dirs."""
    candidates = [
        repo_root / "build-win" / "Release" / "gigahrush2.exe",
        repo_root / "build-win" / "RelWithDebInfo" / "gigahrush2.exe",
        repo_root / "build-win" / "Debug" / "gigahrush2.exe",
        repo_root / "build-win" / "gigahrush2.exe",
        repo_root / "build" / "Release" / "gigahrush2.exe",
        repo_root / "build" / "gigahrush2.exe",
        repo_root / "build" / "gigahrush2",
        repo_root / "build-release" / "gigahrush2",
    ]
    for path in candidates:
        if path.is_file():
            return path
    return None


def validate_shot_spec(shot: ShowcaseShot) -> List[str]:
    """Validate shot configuration against verified engine CLI & console contracts."""
    errors: List[str] = []
    if shot.floor not in VALID_FLOORS:
        errors.append(
            f"{shot.shot_id}: floor {shot.floor} not in claimed floors {sorted(VALID_FLOORS)}"
        )
    if shot.frames <= 0:
        errors.append(f"{shot.shot_id}: frames must be > 0 (got {shot.frames})")
    if shot.mip_skip not in (0, 1, 2):
        errors.append(f"{shot.shot_id}: mip_skip must be 0, 1, or 2 (got {shot.mip_skip})")
    if shot.ride < 0:
        errors.append(f"{shot.shot_id}: ride must be >= 0 (got {shot.ride})")

    cmds = [c.strip() for c in shot.exec_script.split(";") if c.strip()]
    if not cmds:
        errors.append(f"{shot.shot_id}: exec_script is empty")
    for cmd in cmds:
        parts = cmd.split()
        verb = parts[0]
        if verb not in KNOWN_CONSOLE_VERBS:
            errors.append(
                f"{shot.shot_id}: unknown console verb '{verb}' in '{cmd}'"
            )
        if verb == "goto":
            if len(parts) not in (2, 4):
                errors.append(f"{shot.shot_id}: invalid goto syntax '{cmd}'")
        elif verb == "look":
            if len(parts) not in (2, 3):
                errors.append(f"{shot.shot_id}: invalid look syntax '{cmd}'")
        elif verb == "wait":
            if len(parts) != 2 or not parts[1].isdigit():
                errors.append(f"{shot.shot_id}: invalid wait syntax '{cmd}'")
    return errors


def build_command(
    exe_path: str,
    shot: ShowcaseShot,
    png_path: Path,
    save_dir: Path,
    frames_override: Optional[int],
    ride_override: Optional[int],
    force_no_crt: bool,
    force_no_hud: bool,
) -> Tuple[List[str], Dict[str, str]]:
    """Construct the exact gigahrush2 CLI command and environment overrides."""
    frames = frames_override if frames_override is not None else shot.frames
    ride = ride_override if ride_override is not None else shot.ride

    cmd: List[str] = [
        exe_path,
        "--shot",
        str(png_path),
        "--frames",
        str(frames),
        "--floor",
        str(shot.floor),
        "--save-dir",
        str(save_dir),
        "--no-sound",
    ]
    if ride > 0:
        cmd.extend(["--ride", str(ride)])
    if force_no_crt or shot.no_crt:
        cmd.append("--no-crt")
    if force_no_hud or shot.no_hud:
        cmd.append("--no-hud")
    if shot.exec_script.strip():
        cmd.extend(["--exec", shot.exec_script.strip()])

    env_overrides = {"GIGA_TEX_MIP_SKIP": str(shot.mip_skip)}
    return cmd, env_overrides


def inspect_png(png_path: Path) -> ImageMetrics:
    """Compute Rec.709 luminance, black/clipped coverage, color std, and magenta check."""
    if Image is None or np is None:
        raise RuntimeError(
            "Pillow and NumPy are required for PNG inspection (pip install pillow numpy)"
        )

    file_bytes = png_path.stat().st_size
    with Image.open(png_path) as im:
        rgb = im.convert("RGB")
        width, height = rgb.size
        arr = np.asarray(rgb, dtype=np.float32)

    if arr.size == 0:
        return ImageMetrics(width=width, height=height, file_bytes=file_bytes, finite=False)

    finite = bool(np.all(np.isfinite(arr)))
    luma = 0.2126 * arr[:, :, 0] + 0.7152 * arr[:, :, 1] + 0.0722 * arr[:, :, 2]

    mean_luma = float(np.mean(luma))
    p50_luma = float(np.percentile(luma, 50))
    p95_luma = float(np.percentile(luma, 95))
    pct_black = float(np.mean(luma < 4.0) * 100.0)
    pct_clipped = float(np.mean(luma > 251.0) * 100.0)
    color_std = float(np.mean(np.std(arr.reshape(-1, 3), axis=0)))

    magenta_mask = (arr[:, :, 0] > 220.0) & (arr[:, :, 1] < 40.0) & (arr[:, :, 2] > 220.0)
    pct_magenta = float(np.mean(magenta_mask) * 100.0)

    return ImageMetrics(
        width=width,
        height=height,
        file_bytes=file_bytes,
        mean_luma=round(mean_luma, 2),
        p50_luma=round(p50_luma, 2),
        p95_luma=round(p95_luma, 2),
        pct_black=round(pct_black, 2),
        pct_clipped=round(pct_clipped, 2),
        color_std=round(color_std, 2),
        pct_magenta=round(pct_magenta, 3),
        finite=finite,
    )


_RE_GPU_FRAME = re.compile(
    r"\[gpu-shot\]\s+frame\s+([0-9.]+)\s+ms\s+peak\s+([0-9.]+)\s+drop\s+(\d+)"
)
_RE_GPU_PASS = re.compile(
    r"\[gpu-shot\]\s+([A-Za-z0-9_-]+)\s+([0-9.]+)\s+ms\s+peak\s+([0-9.]+)"
)
_RE_CPU_WALL = re.compile(
    r"\[cpu-shot\]\s+wall frame median\s+([0-9.]+)\s+ms\s+p90\s+([0-9.]+)\s+peak\s+([0-9.]+)"
)
_RE_REPORT_GPU = re.compile(r"\[report\]\s+GPU:\s+([^|]+)")
_RE_REPORT_ALLOC = re.compile(r"\[report\]\s+наши аллокации:\s+([0-9.]+)\s+МиБ")
_RE_REPORT_HEAP = re.compile(
    r"\[report\]\s+куча\s+\d+:\s+([0-9.]+)\s+МиБ\s+DEVICE_LOCAL"
    r"(?:\s*\|\s*бюджет\s+([0-9.]+)\s+МиБ,\s*занято всеми\s+([0-9.]+)\s+МиБ)?"
)
_RE_SHOT_SCENE = re.compile(
    r"\[shot-scene\]\s+floor\s+(-?\d+)\s+pos\s+([-0-9.]+)\s+([-0-9.]+)\s+([-0-9.]+)"
    r"\s+yaw\s+([-0-9.]+)\s+pitch\s+([-0-9.]+)"
)
_RE_SHOT_SAVED = re.compile(r"^shot:\s+saved\s+->", re.MULTILINE)
_RE_KONSOL_ERR = re.compile(r"\[konsol\][^\n]*\bERR\b[^\n]*")
_RE_FONT_WARN = re.compile(
    r"(?:missing font|font.*(?:fail|missing|not found)|шрифт.*(?:не найден|ошибка))",
    re.IGNORECASE,
)


def parse_stderr_telemetry(stderr_text: str) -> TelemetryMetrics:
    """Extract GPU/CPU timings, VRAM MiB, scene pose, and errors from engine stderr."""
    t = TelemetryMetrics()

    m_gpu = _RE_REPORT_GPU.search(stderr_text)
    if m_gpu:
        t.gpu_name = m_gpu.group(1).strip()

    m_frame = _RE_GPU_FRAME.search(stderr_text)
    if m_frame:
        t.gpu_frame_ms = float(m_frame.group(1))
        t.gpu_frame_peak_ms = float(m_frame.group(2))
        t.gpu_frame_dropped = int(m_frame.group(3))

    for m_pass in _RE_GPU_PASS.finditer(stderr_text):
        pass_name = m_pass.group(1)
        if pass_name != "frame":
            t.gpu_passes_ms[pass_name] = float(m_pass.group(2))

    m_cpu = _RE_CPU_WALL.search(stderr_text)
    if m_cpu:
        t.cpu_wall_median_ms = float(m_cpu.group(1))
        t.cpu_wall_p90_ms = float(m_cpu.group(2))
        t.cpu_wall_peak_ms = float(m_cpu.group(3))

    # Take the latest [report] allocation snapshot (captured after floor load)
    alloc_matches = _RE_REPORT_ALLOC.findall(stderr_text)
    if alloc_matches:
        t.vram_alloc_mib = float(alloc_matches[-1])

    heap_matches = _RE_REPORT_HEAP.findall(stderr_text)
    if heap_matches:
        size_s, budget_s, used_s = heap_matches[-1]
        t.vram_device_local_size_mib = float(size_s)
        if budget_s:
            t.vram_device_local_budget_mib = float(budget_s)
        if used_s:
            t.vram_device_local_used_mib = float(used_s)

    if "[report] ВНИМАНИЕ: просим" in stderr_text:
        t.vram_spill_warning = True

    m_scene = _RE_SHOT_SCENE.search(stderr_text)
    if m_scene:
        t.scene_floor = int(m_scene.group(1))
        t.scene_pos = [
            float(m_scene.group(2)),
            float(m_scene.group(3)),
            float(m_scene.group(4)),
        ]
        t.scene_yaw = float(m_scene.group(5))
        t.scene_pitch = float(m_scene.group(6))

    t.shot_saved = bool(_RE_SHOT_SAVED.search(stderr_text))
    t.console_errors = [m.group(0).strip() for m in _RE_KONSOL_ERR.finditer(stderr_text)]

    for line in stderr_text.splitlines():
        if _RE_FONT_WARN.search(line):
            t.font_warnings.append(line.strip())

    return t


def evaluate_warnings(
    img: Optional[ImageMetrics],
    tel: TelemetryMetrics,
    return_code: Optional[int],
    png_exists: bool,
) -> Tuple[str, List[str]]:
    """Compute automated warning flags and shot verdict (PASS / WARN / FAIL)."""
    warnings: List[str] = []
    fatal = False

    if return_code is not None and return_code != 0:
        warnings.append(f"FAIL: engine exited with non-zero code {return_code}")
        fatal = True
    if not png_exists or img is None:
        warnings.append("FAIL: PNG screenshot not produced")
        fatal = True
    else:
        if not img.finite or not all(
            math.isfinite(v)
            for v in (img.mean_luma, img.p50_luma, img.p95_luma, img.color_std)
        ):
            warnings.append("WARN: NaN/magenta/flat (non-finite pixel values)")
        if img.color_std < WARN_FLAT_STD:
            warnings.append(
                f"WARN: NaN/magenta/flat (flat frame color_std={img.color_std:.2f} < {WARN_FLAT_STD})"
            )
        if img.pct_magenta >= WARN_MAGENTA_PCT:
            warnings.append(
                f"WARN: NaN/magenta/flat (magenta sentinel pixels={img.pct_magenta:.2f}%)"
            )
        if img.pct_black > WARN_BLACK_PCT:
            warnings.append(
                f"WARN: >{WARN_BLACK_PCT:.0f}% near-black "
                f"(pct_black={img.pct_black:.1f}% — check camera angle or lighting!)"
            )
        if img.pct_clipped > WARN_CLIPPED_PCT:
            warnings.append(
                f"WARN: >{WARN_CLIPPED_PCT:.0f}% clipped white "
                f"(pct_clipped={img.pct_clipped:.1f}% — overexposed!)"
            )

    if tel.font_warnings:
        warnings.append(
            f"WARN: missing font ({len(tel.font_warnings)} stderr warning(s))"
        )
    if tel.console_errors:
        warnings.append(
            f"WARN: --exec console error ({len(tel.console_errors)} ERR line(s): "
            f"{tel.console_errors[0]})"
        )
    if tel.vram_spill_warning:
        warnings.append("WARN: VRAM allocation exceeds PCIe spill threshold ([report])")

    if fatal:
        return "FAIL", warnings
    if warnings:
        return "WARN", warnings
    return "PASS", warnings


def run_shot(
    exe_path: str,
    shot: ShowcaseShot,
    out_dir: Path,
    frames_override: Optional[int],
    ride_override: Optional[int],
    force_no_crt: bool,
    force_no_hud: bool,
    timeout_sec: int,
    dry_run: bool,
) -> ShotResult:
    """Execute (or dry-run) one showcase capture and analyze its outputs."""
    png_path = out_dir / f"{shot.shot_id}.png"
    log_path = out_dir / f"{shot.shot_id}.stderr.log"
    save_dir = out_dir / "saves" / shot.shot_id

    cmd, env_overrides = build_command(
        exe_path=exe_path,
        shot=shot,
        png_path=png_path,
        save_dir=save_dir,
        frames_override=frames_override,
        ride_override=ride_override,
        force_no_crt=force_no_crt,
        force_no_hud=force_no_hud,
    )
    eff_frames = frames_override if frames_override is not None else shot.frames

    if dry_run:
        return ShotResult(
            shot_id=shot.shot_id,
            floor=shot.floor,
            floor_name=shot.floor_name,
            title=shot.title,
            category=shot.category,
            mip_skip=shot.mip_skip,
            frames=eff_frames,
            inspect_focus=shot.inspect_focus,
            command=cmd,
            env_overrides=env_overrides,
            png_path=str(png_path),
            log_path=str(log_path),
            status="DRY_RUN",
        )

    if save_dir.exists():
        shutil.rmtree(save_dir, ignore_errors=True)
    save_dir.mkdir(parents=True, exist_ok=True)
    if png_path.exists():
        png_path.unlink()

    env = os.environ.copy()
    env.update(env_overrides)

    t0 = time.monotonic()
    stderr_text = ""
    rc: Optional[int] = None
    try:
        proc = subprocess.run(
            cmd,
            cwd=str(REPO_ROOT),
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            errors="replace",
            timeout=timeout_sec,
            check=False,
        )
        rc = proc.returncode
        stderr_text = proc.stderr
        if proc.stdout:
            stderr_text = f"[stdout]\n{proc.stdout}\n[stderr]\n{proc.stderr}"
    except subprocess.TimeoutExpired as exc:
        rc = -1
        partial = exc.stderr if isinstance(exc.stderr, str) else ""
        stderr_text = f"TIMEOUT after {timeout_sec}s\n{partial}"
    wall_sec = round(time.monotonic() - t0, 2)

    with open(log_path, "w", encoding="utf-8", newline="\n") as lf:
        lf.write(stderr_text)

    tel = parse_stderr_telemetry(stderr_text)
    png_exists = png_path.is_file()
    img = inspect_png(png_path) if png_exists else None
    status, warnings = evaluate_warnings(img, tel, rc, png_exists)

    return ShotResult(
        shot_id=shot.shot_id,
        floor=shot.floor,
        floor_name=shot.floor_name,
        title=shot.title,
        category=shot.category,
        mip_skip=shot.mip_skip,
        frames=eff_frames,
        inspect_focus=shot.inspect_focus,
        command=cmd,
        env_overrides=env_overrides,
        png_path=str(png_path),
        log_path=str(log_path),
        status=status,
        return_code=rc,
        wall_sec=wall_sec,
        image=img,
        telemetry=tel,
        warnings=warnings,
    )


def analyze_existing(shots: Sequence[ShowcaseShot], out_dir: Path) -> List[ShotResult]:
    """Re-inspect existing PNG + stderr logs in out_dir without launching Vulkan."""
    results: List[ShotResult] = []
    for shot in shots:
        png_path = out_dir / f"{shot.shot_id}.png"
        log_path = out_dir / f"{shot.shot_id}.stderr.log"
        stderr_text = (
            log_path.read_text(encoding="utf-8", errors="replace")
            if log_path.is_file()
            else ""
        )
        tel = parse_stderr_telemetry(stderr_text)
        png_exists = png_path.is_file()
        img = inspect_png(png_path) if png_exists else None
        status, warnings = evaluate_warnings(img, tel, 0 if png_exists else 1, png_exists)
        results.append(
            ShotResult(
                shot_id=shot.shot_id,
                floor=shot.floor,
                floor_name=shot.floor_name,
                title=shot.title,
                category=shot.category,
                mip_skip=shot.mip_skip,
                frames=shot.frames,
                inspect_focus=shot.inspect_focus,
                command=[],
                env_overrides={"GIGA_TEX_MIP_SKIP": str(shot.mip_skip)},
                png_path=str(png_path),
                log_path=str(log_path),
                status=status,
                return_code=0 if png_exists else 1,
                image=img,
                telemetry=tel,
                warnings=warnings,
            )
        )
    return results


def _file_uri(path_str: str) -> str:
    return Path(path_str).resolve().as_uri()


def _fmt_opt(val: Optional[float], suffix: str = "", digits: int = 2) -> str:
    if val is None:
        return "—"
    return f"{val:.{digits}f}{suffix}"


def write_reports(
    out_dir: Path,
    results: Sequence[ShotResult],
    exe_path: str,
    dry_run: bool,
) -> Tuple[Path, Path]:
    """Emit showcase_report.json and critic-ready showcase_report.md."""
    out_dir.mkdir(parents=True, exist_ok=True)
    json_path = out_dir / "showcase_report.json"
    md_path = out_dir / "showcase_report.md"

    now_iso = dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    counts = {
        "total": len(results),
        "pass": sum(1 for r in results if r.status == "PASS"),
        "warn": sum(1 for r in results if r.status == "WARN"),
        "fail": sum(1 for r in results if r.status == "FAIL"),
        "dry_run": sum(1 for r in results if r.status == "DRY_RUN"),
    }

    payload = {
        "generated_utc": now_iso,
        "repo_root": str(REPO_ROOT),
        "executable": exe_path,
        "out_dir": str(out_dir),
        "dry_run": dry_run,
        "summary": counts,
        "shots": [asdict(r) for r in results],
    }
    with open(json_path, "w", encoding="utf-8", newline="\n") as jf:
        json.dump(payload, jf, indent=2, ensure_ascii=False)
        jf.write("\n")

    lines: List[str] = [
        "# GigaHrush 2 — Visual QA Showcase Report",
        "",
        f"- **Generated (UTC):** `{now_iso}`",
        f"- **Executable:** `{exe_path}`",
        f"- **Output Directory:** `{out_dir}`",
        f"- **Mode:** `{'DRY_RUN' if dry_run else 'LIVE_CAPTURE'}`",
        (
            f"- **Summary:** `{counts['total']}` shots — "
            f"PASS: `{counts['pass']}`, WARN: `{counts['warn']}`, "
            f"FAIL: `{counts['fail']}`, DRY_RUN: `{counts['dry_run']}`"
        ),
        "",
        "## 1. Showcase Metrics Matrix",
        "",
        (
            "| Shot | Floor | MipSkip | Status | Res | Mean/P50/P95 Luma | "
            "Black% | Clip% | ColorStd | GPU ms | VRAM MiB | Warnings |"
        ),
        "|---|---|---|---|---|---|---|---|---|---|---|---|",
    ]

    for r in results:
        if r.image:
            res = f"{r.image.width}x{r.image.height}"
            luma = f"{r.image.mean_luma:.1f}/{r.image.p50_luma:.1f}/{r.image.p95_luma:.1f}"
            blk = f"{r.image.pct_black:.1f}%"
            clp = f"{r.image.pct_clipped:.1f}%"
            cstd = f"{r.image.color_std:.1f}"
        else:
            res = luma = blk = clp = cstd = "—"
        gpu_ms = _fmt_opt(r.telemetry.gpu_frame_ms, " ms")
        vram = _fmt_opt(r.telemetry.vram_alloc_mib, " MiB", 1)
        warn_s = "; ".join(r.warnings) if r.warnings else "OK"
        shot_link = (
            f"[{r.shot_id}]({_file_uri(r.png_path)})"
            if Path(r.png_path).is_file()
            else f"`{r.shot_id}`"
        )
        lines.append(
            f"| {shot_link} | F{r.floor} ({r.floor_name}) | {r.mip_skip} | **{r.status}** | "
            f"{res} | {luma} | {blk} | {clp} | {cstd} | {gpu_ms} | {vram} | {warn_s} |"
        )

    lines.extend([
        "",
        "## 2. Independent Visual Critic Inspection Packet",
        "",
        (
            "Hand these clickable PNG paths to **fresh Independent Visual Critic subagents** "
            "(see `Docs/VISUAL_QA_SHOWCASE_PROTOCOL.md`). Every critic MUST inspect each PNG "
            "directly via `read_file` and score all 8 hard axes (`1..10`, minimum `7/10` + "
            "zero Sev-1/Sev-2 defects for `VISUAL_VERDICT = PASS`):"
        ),
        "",
    ])

    for idx, r in enumerate(results, 1):
        png_uri = _file_uri(r.png_path)
        log_uri = _file_uri(r.log_path)
        lines.append(f"### {idx}. `{r.shot_id}` — {r.title}")
        lines.append(f"- **PNG:** [{Path(r.png_path).name}]({png_uri})")
        lines.append(f"- **Stderr Log:** [{Path(r.log_path).name}]({log_uri})")
        lines.append(f"- **Focus:** {r.inspect_focus}")
        if r.env_overrides:
            env_str = " ".join(f"{k}={v}" for k, v in sorted(r.env_overrides.items()))
            lines.append(f"- **Env:** `{env_str}`")
        if r.command:
            cmd_str = " ".join(shlex.quote(c) for c in r.command)
            lines.append(f"- **Command:** `{cmd_str}`")
        if r.warnings:
            lines.append("- **Automated Warnings:**")
            for w in r.warnings:
                lines.append(f"  - `{w}`")
        lines.append("")

    with open(md_path, "w", encoding="utf-8", newline="\n") as mf:
        mf.write("\n".join(lines))

    return json_path, md_path


def parse_shot_selection(spec: str, shot_set: Optional[str] = None) -> List[ShowcaseShot]:
    """Parse `--set <core9|all20|full>` and `--shots all` or comma-separated shot IDs."""
    cleaned = spec.strip()
    if shot_set:
        key = shot_set.strip().lower()
        if key not in SHOT_SETS:
            valid_sets = ", ".join(sorted(SHOT_SETS))
            raise ValueError(f"Unknown set '{shot_set}'. Valid sets: {valid_sets}")
        base = SHOT_SETS[key]
        if not cleaned or cleaned.lower() == "all":
            return list(base)
    if not cleaned or cleaned.lower() == "all":
        return list(SHOWCASE_MATRIX)
    if cleaned.lower() in SHOT_SETS:
        return list(SHOT_SETS[cleaned.lower()])
    selected: List[ShowcaseShot] = []
    for token in cleaned.split(","):
        sid = token.strip()
        if not sid:
            continue
        if sid not in SHOT_BY_ID:
            valid = ", ".join(s.shot_id for s in ALL_SHOTS_MATRIX)
            raise ValueError(f"Unknown shot '{sid}'. Valid shots: {valid}")
        selected.append(SHOT_BY_ID[sid])
    if not selected:
        raise ValueError("No shots selected.")
    return selected


def default_output_dir() -> Path:
    stamp = dt.datetime.now().strftime("%Y%m%d_%H%M%S")
    return Path(tempfile.gettempdir()) / f"gigahrush2_showcase_{stamp}"


def build_arg_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        prog="capture_showcase.py",
        description=(
            "Automated 9-shot Visual QA Showcase capture & metrics harness for GigaHrush 2. "
            "Captures Floors 4/5/6 interiors, exteriors, props, weapons, 2K/1K/512 VRAM parity "
            "shots, and Khrushnet Blok-Board CRT UI, inspects PNGs with PIL/NumPy, parses "
            "[gpu-shot]/[report] telemetry, and emits showcase_report.json + critic-ready "
            "showcase_report.md."
        ),
    )
    parser.add_argument(
        "--exe",
        default=None,
        help="Path to gigahrush2.exe / gigahrush2 binary (auto-detected if omitted).",
    )
    parser.add_argument(
        "--set",
        dest="shot_set",
        choices=("core9", "all20", "full"),
        default=None,
        help=(
            "Named capture preset: 'core9' (legacy 9-shot F4/F5/F6 + VRAM/CRT QA), "
            "'all20' (all 20 playable floors Steam hero camera tour), or 'full' (all 29 shots). "
            "Defaults to 'core9' when omitted."
        ),
    )
    parser.add_argument(
        "--shots",
        default="all",
        help=(
            "Comma-separated shot IDs to run, preset name ('core9', 'all20', 'full'), "
            "or 'all' (uses --set if given, else legacy 9 showcase shots). "
            "Use --list to see all shot IDs."
        ),
    )
    parser.add_argument(
        "--list",
        action="store_true",
        help="List showcase shots (for --set if given, or both core9 and all20 sets), then exit.",
    )
    parser.add_argument(
        "--out",
        default=None,
        help=(
            "Output directory for PNGs, logs, and reports "
            "(default: system temp dir outside the git repository)."
        ),
    )
    parser.add_argument(
        "--frames",
        type=int,
        default=None,
        help="Override --frames N for all selected shots (default: 240 per shot).",
    )
    parser.add_argument(
        "--ride",
        type=int,
        default=None,
        help="Optional --ride N elevator descents passed to gigahrush2.",
    )
    parser.add_argument(
        "--no-crt",
        action="store_true",
        help="Pass --no-crt to gigahrush2 (default: keep CRT active for authentic QA).",
    )
    parser.add_argument(
        "--no-hud",
        action="store_true",
        help="Pass --no-hud to gigahrush2 (default: keep HUD active for Cyrillic/UI QA).",
    )
    parser.add_argument(
        "--timeout",
        type=int,
        default=120,
        help="Per-shot subprocess timeout in seconds (default: 120).",
    )
    parser.add_argument(
        "--dry-run",
        action="store_true",
        help=(
            "Validate shot specs, CLI flags, and --exec commands and print the exact "
            "invocations without launching Vulkan."
        ),
    )
    parser.add_argument(
        "--analyze-only",
        default=None,
        metavar="DIR",
        help="Re-run PNG/log inspection and regenerate reports for an existing capture DIR.",
    )
    return parser


def print_shot_list(shot_set: Optional[str] = None) -> None:
    if shot_set:
        matrix = SHOT_SETS[shot_set]
        print(f"GigaHrush 2 Visual QA Showcase Set '{shot_set}' ({len(matrix)} shots):")
        for idx, s in enumerate(matrix, 1):
            print(
                f"  {idx:2d}. {s.shot_id:<26} F{s.floor:<3} ({s.floor_name:<14}) "
                f"mip={s.mip_skip} frames={s.frames}  | {s.title}"
            )
            print(f"      --exec \"{s.exec_script}\"")
        return
    print(f"GigaHrush 2 Visual QA Showcase Matrix — core9 ({len(SHOWCASE_MATRIX)} shots):")
    for idx, s in enumerate(SHOWCASE_MATRIX, 1):
        print(
            f"  {idx:2d}. {s.shot_id:<26} F{s.floor:<3} ({s.floor_name:<14}) "
            f"mip={s.mip_skip} frames={s.frames}  | {s.title}"
        )
        print(f"      --exec \"{s.exec_script}\"")
    print(f"\nGigaHrush 2 Steam Hero Tour — all20 ({len(ALL20_HERO_MATRIX)} shots, use --set all20):")
    for idx, s in enumerate(ALL20_HERO_MATRIX, 1):
        print(
            f"  {idx:2d}. {s.shot_id:<26} F{s.floor:<3} ({s.floor_name:<14}) "
            f"mip={s.mip_skip} frames={s.frames}  | {s.title}"
        )
        print(f"      --exec \"{s.exec_script}\"")


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = build_arg_parser()
    args = parser.parse_args(argv)

    if args.list:
        print_shot_list(args.shot_set)
        return 0

    try:
        shots = parse_shot_selection(args.shots, args.shot_set)
    except ValueError as exc:
        sys.stderr.write(f"capture_showcase: {exc}\n")
        return 2

    if args.frames is not None and args.frames <= 0:
        sys.stderr.write("capture_showcase: --frames must be > 0\n")
        return 2
    if args.ride is not None and args.ride < 0:
        sys.stderr.write("capture_showcase: --ride must be >= 0\n")
        return 2

    validation_errors: List[str] = []
    for s in shots:
        validation_errors.extend(validate_shot_spec(s))
    if validation_errors:
        for err in validation_errors:
            sys.stderr.write(f"capture_showcase: INVALID SPEC: {err}\n")
        return 2

    if args.analyze_only:
        out_dir = Path(args.analyze_only).resolve()
        if not out_dir.is_dir():
            sys.stderr.write(f"capture_showcase: --analyze-only dir not found: {out_dir}\n")
            return 2
        if Image is None or np is None:
            sys.stderr.write(
                "capture_showcase: Pillow and NumPy are required (pip install pillow numpy)\n"
            )
            return 2
        results = analyze_existing(shots, out_dir)
        json_path, md_path = write_reports(out_dir, results, exe_path="(analyze-only)", dry_run=False)
        print(f"Analyzed {len(results)} shots in {out_dir}")
        print(f"  JSON: {json_path}")
        print(f"  MD:   {md_path}")
        return 1 if any(r.status == "FAIL" for r in results) else 0

    out_dir = Path(args.out).resolve() if args.out else default_output_dir()

    if args.exe:
        exe_path = str(Path(args.exe))
        if not args.dry_run and not Path(exe_path).is_file():
            sys.stderr.write(f"capture_showcase: executable not found: {exe_path}\n")
            return 2
    else:
        found = discover_executable(REPO_ROOT)
        if found is not None:
            exe_path = str(found)
        elif args.dry_run:
            exe_path = str(REPO_ROOT / "build-win" / "Release" / "gigahrush2.exe")
        else:
            sys.stderr.write(
                "capture_showcase: could not locate gigahrush2 binary in build-win/ or build/; "
                "pass --exe <path>\n"
            )
            return 2

    if not args.dry_run and (Image is None or np is None):
        sys.stderr.write(
            "capture_showcase: Pillow and NumPy are required for PNG metrics "
            "(pip install pillow numpy)\n"
        )
        return 2

    if args.dry_run:
        print(f"[DRY-RUN] Validated {len(shots)}/{len(ALL_SHOTS_MATRIX)} showcase specs (0 errors).")
        print(f"[DRY-RUN] Executable: {exe_path}")
        print(f"[DRY-RUN] Output dir: {out_dir}")
        for idx, s in enumerate(shots, 1):
            r = run_shot(
                exe_path=exe_path,
                shot=s,
                out_dir=out_dir,
                frames_override=args.frames,
                ride_override=args.ride,
                force_no_crt=args.no_crt,
                force_no_hud=args.no_hud,
                timeout_sec=args.timeout,
                dry_run=True,
            )
            env_s = " ".join(f"{k}={v}" for k, v in sorted(r.env_overrides.items()))
            cmd_s = " ".join(shlex.quote(tok) for tok in r.command)
            print(f"  [{idx}/{len(shots)}] {s.shot_id} (F{s.floor} {s.floor_name}, mip={s.mip_skip})")
            print(f"       env: {env_s}")
            print(f"       cmd: {cmd_s}")
        print("[DRY-RUN] OK — all CLI flags and console commands verified.")
        return 0

    out_dir.mkdir(parents=True, exist_ok=True)
    results: List[ShotResult] = []
    for idx, s in enumerate(shots, 1):
        print(
            f"[{idx}/{len(shots)}] Capturing {s.shot_id} "
            f"(F{s.floor} {s.floor_name}, mip_skip={s.mip_skip})..."
        )
        r = run_shot(
            exe_path=exe_path,
            shot=s,
            out_dir=out_dir,
            frames_override=args.frames,
            ride_override=args.ride,
            force_no_crt=args.no_crt,
            force_no_hud=args.no_hud,
            timeout_sec=args.timeout,
            dry_run=False,
        )
        results.append(r)
        luma_s = (
            f"mean={r.image.mean_luma:.1f} blk={r.image.pct_black:.1f}%"
            if r.image
            else "no-png"
        )
        gpu_s = _fmt_opt(r.telemetry.gpu_frame_ms, "ms")
        vram_s = _fmt_opt(r.telemetry.vram_alloc_mib, "MiB", 1)
        print(f"       -> {r.status} ({r.wall_sec:.1f}s) | {luma_s} | gpu={gpu_s} | vram={vram_s}")
        for w in r.warnings:
            print(f"       !! {w}")

    json_path, md_path = write_reports(out_dir, results, exe_path=exe_path, dry_run=False)
    print(f"\nShowcase capture complete -> {out_dir}")
    print(f"  JSON report: {json_path}")
    print(f"  MD report:   {md_path}")

    if any(r.status == "FAIL" for r in results):
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
