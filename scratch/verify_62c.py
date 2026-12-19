import csv, os, re, subprocess
from pathlib import Path

ROOT = Path("c:/gigahrush2")

# 1. Verify RU <-> EN 1:1 parity
def load_csv(p):
    with open(p, encoding="utf-8", newline="") as f:
        return list(csv.DictReader(f))

q_ru, q_en = load_csv(ROOT / "data/quests.csv"), load_csv(ROOT / "assets/lore/quests_en.csv")
assert len(q_ru) == len(q_en) == 26, (len(q_ru), len(q_en))
for a, b in zip(q_ru, q_en):
    assert (a["id"], a["source"], a["success"], a["xp"], a["bonus"]) == (b["id"], b["source"], b["success"], b["xp"], b["bonus"])

dn_ru, dn_en = load_csv(ROOT / "data/dialogue_nodes.csv"), load_csv(ROOT / "assets/lore/dialogue_nodes_en.csv")
assert len(dn_ru) == len(dn_en) == 1588
for i, (a, b) in enumerate(zip(dn_ru, dn_en)):
    assert (a["id"], a["voice"]) == (b["id"], b["voice"]) and int(b["row_idx"]) == i
    assert len(a["ru"].encode("utf-8")) <= 240, (a["id"], a["voice"])

da_ru, da_en = load_csv(ROOT / "data/dialogue_answers.csv"), load_csv(ROOT / "assets/lore/dialogue_answers_en.csv")
assert len(da_ru) == len(da_en) == 359
for i, (a, b) in enumerate(zip(da_ru, da_en)):
    assert a["node"] == b["id"] and int(b["row_idx"]) == i

bn_ru = (ROOT / "assets/lore/bloknet_board.tsv").read_text(encoding="utf-8").splitlines()
bn_en = (ROOT / "assets/lore/bloknet_board_en.tsv").read_text(encoding="utf-8").splitlines()
assert len(bn_ru) == len(bn_en) == 237
for r_line, e_line in zip(bn_ru, bn_en):
    rc, ec = r_line.split("\t"), e_line.split("\t")
    assert len(rc) == 7 and len(ec) == 7 and rc[:3] == ec[:3], (rc[:3], ec[:3])

print("PARITY CHECK PASS: quests=26, nodes=1588, answers=359, bloknet=236 data rows (237 lines)")

# 2. Extract INCLUDES and DEFINES from build-win/build.ninja and run cl.exe /Zs
ninja = (ROOT / "build-win/build.ninja").read_text(encoding="utf-8", errors="ignore")
inc_m = re.search(r"^\s*INCLUDES\s*=\s*(.+)$", ninja, re.M)
def_m = re.search(r"^\s*DEFINES\s*=\s*(.+)$", ninja, re.M)
includes = inc_m.group(1).strip() if inc_m else "-Isrc -Ibuild-win/_deps/entt-src/src"
defines = def_m.group(1).strip() if def_m else ""

tus = [
    "src/game/condition.cpp",
    "src/game/condition_body.cpp",
    "src/game/desire.cpp",
    "src/game/conversation.cpp",
    "src/game/speech.cpp",
    "src/game/population.cpp",
    "src/game/save.cpp",
]

vcvars = r"C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat"
if not os.path.exists(vcvars):
    for cand in [
        r"C:\Program Files\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
        r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat",
        r"C:\Program Files\Microsoft Visual Studio\2022\Professional\VC\Auxiliary\Build\vcvars64.bat",
    ]:
        if os.path.exists(cand):
            vcvars = cand
            break

cmd_lines = [f'@call "{vcvars}" >nul']
for tu in tus:
    cmd_lines.append(f'cl.exe /nologo /Zs /utf-8 /std:c++20 /EHsc /W4 /WX /wd4244 {defines} {includes} "{ROOT / tu}" || exit /b 1')
bat = ROOT / "scratch/run_zs_62c.bat"
bat.write_text("\r\n".join(cmd_lines) + "\r\n", encoding="utf-8")

res = subprocess.run(["cmd.exe", "/c", str(bat)], cwd=str(ROOT), capture_output=True, text=True)
print("MSVC /Zs exit:", res.returncode)
if res.stdout:
    print(res.stdout.strip())
if res.stderr:
    print(res.stderr.strip())
assert res.returncode == 0, "MSVC /Zs failed!"
