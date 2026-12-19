import os, re, subprocess
from pathlib import Path

ROOT = Path("c:/gigahrush2")
ninja = (ROOT / "build-win/build.ninja").read_text(encoding="utf-8", errors="ignore")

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
    # Find build rule for this TU
    pat = re.compile(r"^build [^\n]*" + re.escape(tu.replace("/", "\\")) + r"[^\n]*\n((?:  [^\n]+\n)+)", re.M)
    m = pat.search(ninja)
    if not m:
        pat = re.compile(r"^build [^\n]*" + re.escape(tu) + r"[^\n]*\n((?:  [^\n]+\n)+)", re.M)
        m = pat.search(ninja)
    assert m, f"No ninja rule for {tu}"
    blk = m.group(1)
    inc = re.search(r"^\s*INCLUDES\s*=\s*(.+)$", blk, re.M).group(1).strip()
    defs = re.search(r"^\s*DEFINES\s*=\s*(.+)$", blk, re.M).group(1).strip()
    cmd_lines.append(f'cl.exe /nologo /Zs /utf-8 /std:c++20 /EHsc /W4 /WX /wd4244 {defs} {inc} "{ROOT / tu}" || exit /b 1')

bat = ROOT / "scratch/run_zs_62c.bat"
bat.write_text("\r\n".join(cmd_lines) + "\r\n", encoding="utf-8")
res = subprocess.run(["cmd.exe", "/c", str(bat)], cwd=str(ROOT), capture_output=True, text=True)
print("MSVC /Zs exit:", res.returncode)
if res.stdout:
    print(res.stdout.strip())
if res.stderr:
    print(res.stderr.strip())
assert res.returncode == 0
print(f"MSVC /Zs PASS: {len(tus)}/{len(tus)} EXIT=0")
