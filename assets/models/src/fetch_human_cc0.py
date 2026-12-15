#!/usr/bin/env python3
"""Fetch CC0 1.0 human anatomy meshes, rigs, morph targets, and headwear for GigaHrush 2.

Sources (all strictly CC0 1.0 Universal / Public Domain):
  1. MakeHuman / MPFB2 bundled data assets (pinned GitHub commit):
     - base.obj (MakeHuman hm08 anatomical base mesh)
     - basemesh_vertex_groups.json (anatomical vertex groups)
     - rig.game_engine.json + weights.game_engine.json (game-engine skeleton & LBS weights)
     - macrodetails + head morph targets (.target.gz)
     License: CC0-1.0 (see makehumancommunity/mpfb2 LICENSE.md section C).
  2. Poly Haven REST API:
     - old_gas_mask (Michal Wisniewski, CC0-1.0) for 3D head_gasmask variant.
  3. Optional (--with-system-assets):
     - makehuman_system_assets_cc0.zip (official MakeHuman CC0 asset pack).

Usage:
  python assets/models/src/fetch_human_cc0.py --out C:/Users/Admin/AppData/Local/Temp/gh2_humans_raw
"""
import argparse
import hashlib
import json
import os
import sys
import urllib.parse
import urllib.request
import zipfile

USER_AGENT = "GigaHrush2-CC0HumanPipeline/1.0"
MPFB2_REPO = "makehumancommunity/mpfb2"
MPFB2_COMMIT = "232321450cb8f1090efb30dd70465c6749dc94d6"
MPFB2_RAW = f"https://raw.githubusercontent.com/{MPFB2_REPO}/{MPFB2_COMMIT}"
MPFB2_URL = f"https://github.com/{MPFB2_REPO}/tree/{MPFB2_COMMIT}/src/mpfb/data"

MPFB2_FILES = [
    ("LICENSE.md", "LICENSE.md"),
    ("src/mpfb/data/3dobjs/base.obj", "mpfb2/base.obj"),
    ("src/mpfb/data/mesh_metadata/basemesh_vertex_groups.json", "mpfb2/basemesh_vertex_groups.json"),
    ("src/mpfb/data/rigs/standard/rig.game_engine.json", "mpfb2/rig.game_engine.json"),
    ("src/mpfb/data/rigs/standard/weights.game_engine.json", "mpfb2/weights.game_engine.json"),
    ("src/mpfb/data/targets/macrodetails/universal-male-young-averagemuscle-averageweight.target.gz",
     "mpfb2/targets/universal-male-young.target.gz"),
    ("src/mpfb/data/targets/macrodetails/universal-male-old-averagemuscle-averageweight.target.gz",
     "mpfb2/targets/universal-male-old.target.gz"),
    ("src/mpfb/data/targets/macrodetails/caucasian-male-young.target.gz",
     "mpfb2/targets/caucasian-male-young.target.gz"),
    ("src/mpfb/data/targets/macrodetails/caucasian-male-old.target.gz",
     "mpfb2/targets/caucasian-male-old.target.gz"),
    ("src/mpfb/data/targets/macrodetails/universal-female-young-averagemuscle-averageweight.target.gz",
     "mpfb2/targets/universal-female-young.target.gz"),
    ("src/mpfb/data/targets/macrodetails/universal-female-old-averagemuscle-averageweight.target.gz",
     "mpfb2/targets/universal-female-old.target.gz"),
    ("src/mpfb/data/targets/macrodetails/caucasian-female-young.target.gz",
     "mpfb2/targets/caucasian-female-young.target.gz"),
    ("src/mpfb/data/targets/macrodetails/caucasian-female-old.target.gz",
     "mpfb2/targets/caucasian-female-old.target.gz"),
    ("src/mpfb/data/targets/head/head-round.target.gz",
     "mpfb2/targets/head-round.target.gz"),
    ("src/mpfb/data/targets/head/head-fat-incr.target.gz",
     "mpfb2/targets/head-fat-incr.target.gz"),
    ("src/mpfb/data/targets/head/head-age-incr.target.gz",
     "mpfb2/targets/head-age-incr.target.gz"),
]

POLYHAVEN_API = "https://api.polyhaven.com"
POLYHAVEN_ASSETS = ["old_gas_mask"]
SYSTEM_ASSETS_URL = (
    "https://files2.makehumancommunity.org/asset_packs/"
    "makehuman_system_assets/makehuman_system_assets_cc0.zip"
)


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as fh:
        for chunk in iter(lambda: fh.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def http_get(url, timeout=60):
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read()


def download_cached(url, dest_path, force=False, expected_md5=None):
    os.makedirs(os.path.dirname(dest_path), exist_ok=True)
    if not force and os.path.isfile(dest_path) and os.path.getsize(dest_path) > 0:
        return os.path.getsize(dest_path), sha256_file(dest_path), True
    data = http_get(url, timeout=120)
    if expected_md5:
        actual_md5 = hashlib.md5(data).hexdigest()
        if actual_md5 != expected_md5:
            raise RuntimeError(f"MD5 mismatch for {url}: {actual_md5} != {expected_md5}")
    with open(dest_path, "wb") as fh:
        fh.write(data)
    return len(data), sha256_bytes(data), False


def fetch_mpfb2(out_dir, force=False):
    records = []
    for repo_rel, local_rel in MPFB2_FILES:
        url = f"{MPFB2_RAW}/{repo_rel}"
        dest = os.path.join(out_dir, local_rel.replace("/", os.sep))
        sz, digest, cached = download_cached(url, dest, force=force)
        tag = "cached" if cached else "fetched"
        print(f"  [mpfb2:{tag}] {local_rel:48s} | {sz:9d} B | sha256={digest[:12]}")
        records.append({
            "source": "makehuman-mpfb2",
            "asset_id": os.path.basename(local_rel),
            "repo_path": repo_rel,
            "local_rel": local_rel,
            "url": url,
            "license": "CC0-1.0",
            "author": "MakeHuman Team (makehumancommunity.org)",
            "bytes": sz,
            "sha256": digest,
        })
    return records


def format_ph_authors(authors):
    if not isinstance(authors, dict) or not authors:
        return "Poly Haven"
    out = []
    for k, v in authors.items():
        if v and str(v).lower() != "all":
            out.append(f"{k} ({v})")
        else:
            out.append(str(k))
    return "; ".join(out)


def fetch_polyhaven_asset(asset_id, out_dir, res="1k", force=False):
    info = json.loads(http_get(f"{POLYHAVEN_API}/info/{urllib.parse.quote(asset_id)}").decode("utf-8"))
    files = json.loads(http_get(f"{POLYHAVEN_API}/files/{urllib.parse.quote(asset_id)}").decode("utf-8"))
    gltf_map = files.get("gltf", {})
    chosen = next((r for r in (res, "1k", "2k") if r in gltf_map and "gltf" in gltf_map[r]), None)
    if chosen is None:
        raise RuntimeError(f"Poly Haven {asset_id}: no glTF package available")
    entry = gltf_map[chosen]["gltf"]
    asset_dir = os.path.join(out_dir, "polyhaven", asset_id)
    os.makedirs(asset_dir, exist_ok=True)

    gltf_url = entry["url"]
    gltf_name = os.path.basename(urllib.parse.urlparse(gltf_url).path)
    gltf_path = os.path.join(asset_dir, gltf_name)
    sz, digest, cached = download_cached(gltf_url, gltf_path, force=force, expected_md5=entry.get("md5"))
    print(f"  [polyhaven:{'cached' if cached else 'fetched'}] {asset_id}/{gltf_name:32s} | {sz:9d} B | sha256={digest[:12]}")

    with open(gltf_path, "r", encoding="utf-8") as fh:
        gjs = json.load(fh)

    needed = set()
    for buf in gjs.get("buffers", []):
        uri = buf.get("uri", "")
        if uri and not uri.startswith("data:"):
            needed.add(uri)
    textures = gjs.get("textures", [])
    color_imgs = set()
    for mat in gjs.get("materials", []):
        bct = mat.get("pbrMetallicRoughness", {}).get("baseColorTexture")
        if bct is not None and "index" in bct and "source" in textures[bct["index"]]:
            color_imgs.add(textures[bct["index"]]["source"])
    for idx, img in enumerate(gjs.get("images", [])):
        uri = img.get("uri", "")
        if uri and not uri.startswith("data:") and (not color_imgs or idx in color_imgs):
            needed.add(uri)

    includes = entry.get("include", {})
    sub_files = [{"rel": gltf_name, "url": gltf_url, "bytes": sz, "sha256": digest}]
    for rel_uri in sorted(needed):
        inc = includes.get(rel_uri)
        if inc is None:
            raise RuntimeError(f"{asset_id}: missing include entry for {rel_uri}")
        dest = os.path.normpath(os.path.join(asset_dir, rel_uri))
        if not dest.startswith(os.path.abspath(asset_dir)):
            raise RuntimeError(f"Unsafe path in glTF: {rel_uri}")
        fsz, fdig, fcache = download_cached(inc["url"], dest, force=force, expected_md5=inc.get("md5"))
        print(f"  [polyhaven:{'cached' if fcache else 'fetched'}] {asset_id}/{rel_uri:32s} | {fsz:9d} B | sha256={fdig[:12]}")
        sub_files.append({"rel": rel_uri, "url": inc["url"], "bytes": fsz, "sha256": fdig})

    return {
        "source": "polyhaven",
        "asset_id": asset_id,
        "local_rel": f"polyhaven/{asset_id}/{gltf_name}",
        "url": f"https://polyhaven.com/a/{asset_id}",
        "license": "CC0-1.0",
        "author": format_ph_authors(info.get("authors")),
        "bytes": sz,
        "sha256": digest,
        "files": sub_files,
    }


def fetch_system_assets(out_dir, force=False):
    zip_path = os.path.join(out_dir, "makehuman_system_assets_cc0.zip")
    sz, digest, cached = download_cached(SYSTEM_ASSETS_URL, zip_path, force=force)
    print(f"  [mh-pack:{'cached' if cached else 'fetched'}] makehuman_system_assets_cc0.zip | {sz:9d} B | sha256={digest[:12]}")
    extract_dir = os.path.join(out_dir, "makehuman_system_assets")
    os.makedirs(extract_dir, exist_ok=True)
    extracted = 0
    with zipfile.ZipFile(zip_path, "r") as zf:
        for name in zf.namelist():
            if any(name.startswith(p) for p in ("proxymeshes/", "clothes/", "hair/")):
                zf.extract(name, extract_dir)
                extracted += 1
    print(f"  [mh-pack] extracted {extracted} files into {extract_dir}")
    return {
        "source": "makehuman-system-assets",
        "asset_id": "makehuman_system_assets_cc0.zip",
        "local_rel": "makehuman_system_assets_cc0.zip",
        "url": SYSTEM_ASSETS_URL,
        "license": "CC0-1.0",
        "author": "MakeHuman Community",
        "bytes": sz,
        "sha256": digest,
    }


def main():
    parser = argparse.ArgumentParser(description="Fetch CC0 human meshes, rigs, morph targets, and headwear.")
    parser.add_argument("--out", default=os.path.join(os.environ.get("TEMP", "."), "gh2_humans_raw"),
                        help="Output directory for raw CC0 downloads")
    parser.add_argument("--res", default="1k", choices=("1k", "2k"), help="Poly Haven texture resolution")
    parser.add_argument("--with-system-assets", action="store_true",
                        help="Also download 280 MB official makehuman_system_assets_cc0.zip")
    parser.add_argument("--force", action="store_true", help="Re-download even if cached files exist")
    args = parser.parse_args()

    out_dir = os.path.abspath(args.out)
    os.makedirs(out_dir, exist_ok=True)
    print(f"Fetching CC0 human assets into {out_dir}")

    records = fetch_mpfb2(out_dir, force=args.force)
    for aid in POLYHAVEN_ASSETS:
        records.append(fetch_polyhaven_asset(aid, out_dir, res=args.res, force=args.force))
    if args.with_system_assets:
        records.append(fetch_system_assets(out_dir, force=args.force))

    manifest = {
        "pipeline": "GigaHrush2 CC0 Human Pipeline",
        "mpfb2_commit": MPFB2_COMMIT,
        "mpfb2_url": MPFB2_URL,
        "license_policy": "CC0-1.0 / Public Domain only",
        "assets": records,
    }
    mpath = os.path.join(out_dir, "manifest.json")
    with open(mpath, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(manifest, fh, indent=2, ensure_ascii=False)
        fh.write("\n")
    print(f"Done. Wrote manifest ({len(records)} assets) -> {mpath}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
