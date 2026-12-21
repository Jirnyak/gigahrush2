#!/usr/bin/env python3
"""Отметка зелёной полной проверки (AGENTS.md, раздел 5).

Полная сборка и полный ctest идут на чистой копии HEAD в отдельном каталоге вне папки проекта:
чужие незакоммиченные правки и чужие каталоги сборки в проверку не попадают. При успехе в файл
отметок в каталоге git дописывается хеш дерева HEAD; сторож tools/git_tree_guard.py пускает
`git push` только для отмеченного дерева (пачка из одних `.md` отметки не требует).

  python3 tools/green_stamp.py            проверить HEAD и поставить отметку
  python3 tools/green_stamp.py --status   есть ли отметка у HEAD
  python3 tools/green_stamp.py --force    проверить заново, даже если отметка есть
  python3 tools/green_stamp.py --mark-built
        отметить HEAD без своей сборки: только сразу после зелёной полной сборки и ctest этого
        же дерева (так делает tools\\win\\green.bat после build.bat); при несохранённых правках
        отслеживаемых файлов отметка не ставится

Копия и каталог сборки живут в ~/.cache/giga-green/<имя>-<хеш пути>/ и переиспользуются:
переписываются только изменившиеся файлы, сборка идёт инкрементно. Предупреждение компилятора
в этой сборке — провал: закон «ноль предупреждений».
"""
import hashlib
import io
import json
import os
import shutil
import subprocess
import sys
import tarfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import git_tree_guard as guard  # noqa: E402

REPO = guard.GUARD_ROOT
LOCK_STALE_SEC = 2 * 3600
KEEP_STAMPS = 50


def git(*args, binary=False):
    out = subprocess.run(["git", "-C", REPO] + list(args), capture_output=True)
    if out.returncode != 0:
        sys.exit("green_stamp: git %s: %s" % (" ".join(args), out.stderr.decode("utf-8", "replace").strip()))
    return out.stdout if binary else out.stdout.decode("utf-8").strip()


def jobs():
    try:
        n = int(subprocess.run(["sysctl", "-n", "hw.perflevel0.physicalcpu"],
                               capture_output=True, text=True).stdout.strip())
        if n > 0:
            return n
    except (OSError, ValueError):
        pass
    return max(2, (os.cpu_count() or 4) // 2)


def tree_listing():
    """Путь -> (режим, хеш блоба) для HEAD."""
    out = {}
    for row in git("ls-tree", "-r", "-z", "HEAD", binary=True).split(b"\0"):
        if not row:
            continue
        meta, path = row.split(b"\t", 1)
        mode, _, sha = meta.decode().split()
        out[path.decode("utf-8")] = [mode, sha]
    return out


def extract(paths, dest):
    """Выписать файлы HEAD в dest; время правки — сейчас, чтобы сборка их увидела."""
    now = time.time()
    chunks = [paths[i:i + 200] for i in range(0, len(paths), 200)] if paths is not None else [None]
    for chunk in chunks:
        data = git("archive", "HEAD", *(["--"] + chunk if chunk else []), binary=True)
        with tarfile.open(fileobj=io.BytesIO(data)) as tar:
            members = tar.getmembers()
            try:
                tar.extractall(dest, filter="data")
            except TypeError:
                tar.extractall(dest)
        for m in members:
            target = os.path.join(dest, m.name)
            if m.isfile() and os.path.exists(target):
                os.utime(target, (now, now))


def sync(cache):
    src = os.path.join(cache, "src")
    manifest_path = os.path.join(cache, "manifest.json")
    new = tree_listing()
    old = {}
    if os.path.isdir(src) and os.path.exists(manifest_path):
        try:
            old = json.load(open(manifest_path, encoding="utf-8"))
        except ValueError:
            old = {}
    if not old:
        shutil.rmtree(src, ignore_errors=True)
        shutil.rmtree(os.path.join(cache, "build"), ignore_errors=True)
        os.makedirs(src)
        extract(None, src)
        changed, removed = len(new), 0
    else:
        stale = [p for p in old if p not in new]
        for p in stale:
            try:
                os.remove(os.path.join(src, p))
            except OSError:
                pass
        fresh = [p for p, v in new.items() if old.get(p) != v or not os.path.lexists(os.path.join(src, p))]
        if fresh:
            extract(fresh, src)
        changed, removed = len(fresh), len(stale)
    json.dump(new, open(manifest_path, "w", encoding="utf-8"))
    return src, changed, removed


def run(step, cmd, log, cwd=None):
    print("green_stamp: %s" % step, flush=True)
    started = time.time()
    with open(log, "a", encoding="utf-8") as f:
        f.write("\n##### %s: %s\n" % (step, " ".join(cmd)))
        f.flush()
        code = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, cwd=cwd).returncode
    print("green_stamp:   %s, %d с" % ("готово" if code == 0 else "ПРОВАЛ (код %d)" % code,
                                       time.time() - started), flush=True)
    return code


def write_stamp(stamps, tree, commit, how):
    lines = []
    if os.path.exists(stamps):
        lines = [l.rstrip("\n") for l in open(stamps, encoding="utf-8") if l.strip()]
    lines.append("%s %s %s %s" % (tree, commit, time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), how))
    open(stamps, "w", encoding="utf-8").write("\n".join(lines[-KEEP_STAMPS:]) + "\n")


def tail(log, lines=40):
    text = open(log, encoding="utf-8", errors="replace").read().split("\n")
    print("\n".join(text[-lines:]))


def main():
    tree = git("rev-parse", "HEAD^{tree}")
    commit = git("rev-parse", "--short", "HEAD")
    stamps = guard.stamp_path(REPO)
    have = guard.stamped_trees(REPO)
    if "--status" in sys.argv:
        print("green_stamp: у HEAD %s отметка %s" % (commit, "есть" if tree in have else "НЕТ"))
        return 0 if tree in have else 1
    if tree in have and "--force" not in sys.argv:
        print("green_stamp: у HEAD %s отметка уже есть" % commit)
        return 0
    if "--mark-built" in sys.argv:
        dirty = git("status", "--porcelain", "--untracked-files=no")
        if dirty:
            print("green_stamp: отметка НЕ поставлена — отслеживаемые файлы отличаются от HEAD %s:" % commit)
            print("\n".join(dirty.split("\n")[:10]))
            print("green_stamp: закоммить срез и собери это дерево заново")
            return 1
        write_stamp(stamps, tree, commit, "built")
        print("green_stamp: отметка поставлена для HEAD %s (собрано и проверено вызывающим)" % commit)
        return 0

    key = hashlib.sha1(REPO.encode("utf-8")).hexdigest()[:8]
    cache = os.path.join(os.path.expanduser("~"), ".cache", "giga-green",
                         "%s-%s" % (os.path.basename(REPO), key))
    os.makedirs(cache, exist_ok=True)
    lock = os.path.join(cache, "lock")
    try:
        os.mkdir(lock)
    except FileExistsError:
        if time.time() - os.path.getmtime(lock) < LOCK_STALE_SEC:
            print("green_stamp: проверку уже ведёт другая сессия (%s). Дождись её и запусти снова." % lock)
            return 4
        os.utime(lock, None)
    try:
        log = os.path.join(cache, "last.log")
        open(log, "w").close()
        src, changed, removed = sync(cache)
        print("green_stamp: копия HEAD %s — обновлено файлов %d, убрано %d" % (commit, changed, removed), flush=True)
        build = os.path.join(cache, "build")
        configure = ["cmake", "-S", src, "-B", build, "-DCMAKE_BUILD_TYPE=Release"]
        if os.name == "nt":
            configure += ["-G", "Ninja"]
        steps = [
            ("конфигурация", configure, None),
            ("сборка", ["cmake", "--build", build, "-j", str(jobs())], None),
        ]
        for step, cmd, cwd in steps:
            if run(step, cmd, log, cwd) != 0:
                tail(log)
                print("green_stamp: ПРОВАЛ на шаге «%s»; журнал: %s" % (step, log))
                return 1
        warnings = [l for l in open(log, encoding="utf-8", errors="replace") if "warning:" in l or "warning C" in l]
        if warnings:
            print("".join(warnings[:20]))
            print("green_stamp: ПРОВАЛ — предупреждений компилятора %d; журнал: %s" % (len(warnings), log))
            return 1
        checks = [
            ("гейты и тесты", ["ctest", "--test-dir", build, "-j", "4", "--output-on-failure",
                               "--no-tests=error", "-E", "ceilings"], None),
            ("гейт ceilings по настоящему дереву", ["cmake", "-DGIGA_ROOT=" + REPO, "-P",
                                                   os.path.join(REPO, "tools", "check_ceilings.cmake")], None),
        ]
        for step, cmd, cwd in checks:
            if run(step, cmd, log, cwd) != 0:
                tail(log)
                print("green_stamp: ПРОВАЛ на шаге «%s»; журнал: %s" % (step, log))
                return 1
        if git("rev-parse", "HEAD^{tree}") != tree:
            print("green_stamp: HEAD сменился за время проверки — отметка не поставлена, запусти снова")
            return 1
        write_stamp(stamps, tree, commit, "copy")
        print("green_stamp: ЗЕЛЁНЫЙ — отметка поставлена для HEAD %s (дерево %s)" % (commit, tree[:12]))
        return 0
    finally:
        try:
            os.rmdir(lock)
        except OSError:
            pass


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
