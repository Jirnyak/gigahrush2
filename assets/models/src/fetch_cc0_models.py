#!/usr/bin/env python3
"""Fetch CC0 3D models (glTF + bin + textures) from the Poly Haven REST API.

Uses only official public endpoints:
  - https://api.polyhaven.com/assets?t=models
  - https://api.polyhaven.com/info/<id>
  - https://api.polyhaven.com/files/<id>

All Poly Haven assets are published under CC0 1.0 Universal.
"""
import argparse
import hashlib
import json
import os
import sys
import urllib.error
import urllib.parse
import urllib.request

API_BASE = "https://api.polyhaven.com"
USER_AGENT = "GigaHrush2-CC0AssetPipeline/1.0"


def http_get_bytes(url, timeout=30):
    req = urllib.request.Request(url, headers={"User-Agent": USER_AGENT})
    with urllib.request.urlopen(req, timeout=timeout) as resp:
        return resp.read()


def http_get_json(url, timeout=30):
    return json.loads(http_get_bytes(url, timeout=timeout).decode("utf-8"))


def md5_hex(data):
    return hashlib.md5(data).hexdigest()


def search_models(query, limit=25):
    assets = http_get_json(f"{API_BASE}/assets?t=models")
    terms = [t.strip().lower() for t in query.split() if t.strip()]
    hits = []
    for aid, info in sorted(assets.items()):
        hay = " ".join([
            aid,
            str(info.get("name", "")),
            " ".join(info.get("categories", [])),
            " ".join(info.get("tags", [])),
        ]).lower()
        if all(t in hay for t in terms):
            hits.append((aid, info))
    hits.sort(key=lambda item: (-int(item[1].get("download_count", 0)), item[0]))
    for aid, info in hits[:limit]:
        cats = ",".join(info.get("categories", []))
        tags = ",".join(info.get("tags", [])[:6])
        print(f"{aid:32s} | {info.get('name', ''):32s} | cats=[{cats}] | tags=[{tags}]")
    print(f"Total matches: {len(hits)} (showing {min(len(hits), limit)})")
    return 0


def format_authors(authors_dict):
    if not isinstance(authors_dict, dict) or not authors_dict:
        return "Poly Haven"
    parts = []
    for name, role in authors_dict.items():
        if role and str(role).lower() != "all":
            parts.append(f"{name} ({role})")
        else:
            parts.append(str(name))
    return "; ".join(parts)


def pick_gltf_entry(files_json, preferred_res):
    gltf_map = files_json.get("gltf")
    if not isinstance(gltf_map, dict) or not gltf_map:
        raise RuntimeError("Asset has no glTF package on Poly Haven")
    order = [preferred_res, "1k", "2k", "4k", "8k"]
    for res in order:
        if res in gltf_map and "gltf" in gltf_map[res]:
            return res, gltf_map[res]["gltf"]
    first_res = sorted(gltf_map.keys())[0]
    return first_res, gltf_map[first_res]["gltf"]


def download_file(url, dest_path, expected_md5=None):
    os.makedirs(os.path.dirname(dest_path), exist_ok=True)
    data = http_get_bytes(url, timeout=60)
    actual_md5 = md5_hex(data)
    if expected_md5 and actual_md5 != expected_md5:
        raise RuntimeError(f"MD5 mismatch for {url}: expected {expected_md5}, got {actual_md5}")
    with open(dest_path, "wb") as fh:
        fh.write(data)
    return len(data), actual_md5


def fetch_asset(asset_id, out_dir, res="1k", skip_non_color=True):
    info = http_get_json(f"{API_BASE}/info/{urllib.parse.quote(asset_id)}")
    files = http_get_json(f"{API_BASE}/files/{urllib.parse.quote(asset_id)}")
    chosen_res, entry = pick_gltf_entry(files, res)

    asset_dir = os.path.join(out_dir, asset_id)
    os.makedirs(asset_dir, exist_ok=True)

    gltf_url = entry["url"]
    gltf_name = os.path.basename(urllib.parse.urlparse(gltf_url).path)
    gltf_path = os.path.join(asset_dir, gltf_name)
    gltf_size, gltf_md5 = download_file(gltf_url, gltf_path, entry.get("md5"))

    with open(gltf_path, "r", encoding="utf-8") as fh:
        gltf_json = json.load(fh)

    needed_uris = set()
    for buf in gltf_json.get("buffers", []):
        uri = buf.get("uri", "")
        if uri and not uri.startswith("data:"):
            needed_uris.add(uri)

    color_image_indices = set()
    textures = gltf_json.get("textures", [])
    for mat in gltf_json.get("materials", []):
        pbr = mat.get("pbrMetallicRoughness", {})
        bct = pbr.get("baseColorTexture")
        if bct is not None and "index" in bct:
            tex = textures[bct["index"]]
            if "source" in tex:
                color_image_indices.add(tex["source"])

    images = gltf_json.get("images", [])
    for idx, img in enumerate(images):
        uri = img.get("uri", "")
        if not uri or uri.startswith("data:"):
            continue
        if skip_non_color and color_image_indices and idx not in color_image_indices:
            continue
        needed_uris.add(uri)

    includes = entry.get("include", {})
    downloaded = [{"rel": gltf_name, "url": gltf_url, "bytes": gltf_size, "md5": gltf_md5}]
    for rel_uri in sorted(needed_uris):
        inc = includes.get(rel_uri)
        if inc is None:
            raise RuntimeError(f"{asset_id}: referenced URI {rel_uri!r} missing in Poly Haven include map")
        dest = os.path.normpath(os.path.join(asset_dir, rel_uri))
        if not dest.startswith(os.path.abspath(asset_dir)):
            raise RuntimeError(f"Unsafe relative URI in glTF: {rel_uri!r}")
        sz, digest = download_file(inc["url"], dest, inc.get("md5"))
        downloaded.append({"rel": rel_uri, "url": inc["url"], "bytes": sz, "md5": digest})

    meta = {
        "source": "polyhaven",
        "asset_id": asset_id,
        "name": info.get("name", asset_id),
        "url": f"https://polyhaven.com/a/{asset_id}",
        "api_url": f"{API_BASE}/info/{asset_id}",
        "license": "CC0-1.0",
        "author": format_authors(info.get("authors")),
        "res": chosen_res,
        "gltf_file": gltf_name,
        "files": downloaded,
    }
    meta_path = os.path.join(asset_dir, "source_meta.json")
    with open(meta_path, "w", encoding="utf-8", newline="\n") as fh:
        json.dump(meta, fh, indent=2, ensure_ascii=False)
        fh.write("\n")
    return meta


def main():
    parser = argparse.ArgumentParser(description="Search and fetch CC0 3D models from Poly Haven.")
    parser.add_argument("--search", help="Search Poly Haven CC0 model catalog by keywords")
    parser.add_argument("--limit", type=int, default=25, help="Max search results to print")
    parser.add_argument("--asset", action="append", default=[], help="Poly Haven asset ID to download (repeatable)")
    parser.add_argument("--res", default="1k", choices=("1k", "2k", "4k"), help="Preferred glTF texture resolution")
    parser.add_argument("--out", default="scratch_cc0", help="Output staging directory for raw CC0 downloads")
    parser.add_argument("--all-textures", action="store_true", help="Also download normal/ARM textures")
    args = parser.parse_args()

    if args.search:
        return search_models(args.search, limit=args.limit)

    if not args.asset:
        parser.error("Specify --search <query> or at least one --asset <id>")

    out_dir = os.path.abspath(args.out)
    for aid in args.asset:
        meta = fetch_asset(aid, out_dir, res=args.res, skip_non_color=not args.all_textures)
        total_kb = sum(f["bytes"] for f in meta["files"]) / 1024.0
        print(f"Fetched {aid} ({meta['res']}, {meta['license']}, {meta['author']}): "
              f"{len(meta['files'])} files, {total_kb:.1f} KiB -> {os.path.join(out_dir, aid)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
