#!/usr/bin/env python3
"""Отметка зелёной полной проверки (AGENTS.md, раздел 5).

Полная сборка и полный ctest идут на чистой копии дерева в отдельном каталоге вне папки проекта:
чужие незакоммиченные правки и чужие каталоги сборки в проверку не попадают. При успехе в файл
отметок в каталоге git дописывается хеш проверенного дерева; сторож tools/git_tree_guard.py
пускает `git push` только для отмеченного дерева.

Дерево, которое отличается от уже отмеченного только файлами `.md`, проверяется без сборки, за
секунды: гонятся гейты, которые читают документы, — `docs`, `ladder` (чертёж BASIS.md называет
системы; половина гейта без линкера) и `stands`, если изменён STANDS.md (прибор без окна берётся из
запаса: его кладёт каждая зелёная полная проверка). Остальные гейты документов не читают и уже
доказаны отметкой того же кода. Ключи --force, --keep и --probe ведут полной дорогой.

  python3 tools/green_stamp.py              проверить HEAD и поставить отметку
  python3 tools/green_stamp.py -- <пути>    проверить срез до коммита: HEAD плюс названные файлы
        рабочей папки (пути от корня; удалённый файл тоже называют, у переименования — оба
        пути). Отметку получает это дерево: коммит тех же файлов на той же голове уже отмечен
  python3 tools/green_stamp.py --status     есть ли отметка у HEAD и пройдёт ли пуш
  python3 tools/green_stamp.py --force      проверить заново, даже если отметка есть
  python3 tools/green_stamp.py --keep <каталог> [-- <пути>]
        после зелёной проверки положить в каталог giga_headless этого дерева, пока копия занята
        нами: брать его из копии самому нельзя — её тут же перезаписывает следующая сессия.
        Дерево с отметкой проверяется заново: в копии может лежать чужая сборка
  python3 tools/green_stamp.py --probe <каталог> [-- <пути>]
        после зелёной проверки собрать из той же копии дерево ядра с флагом шва наблюдения
        (GIGA_PROBE) и положить в каталог giga_headless_probe — его гонит tools/tick_price.py
  python3 tools/green_stamp.py --build <каталог> [-- <пути>]
        только собрать это дерево и положить в каталог giga_headless и библиотеки ядра
        (libgiga_game.a, libgiga_core.a): проба компиляции и линковки вне дерева, без чужих
        полуготовых файлов рабочей папки. Гейты не гоняются, отметка не ставится
  python3 tools/green_stamp.py --docs-only
        отметить HEAD только быстрой дорогой документов (секунды); её нет — код 5. Так зовёт сторож пуша
  python3 tools/green_stamp.py --no-prints [-- <пути>]
        не снимать отпечатки сцен. Без ключа после зелёной проверки прибор снимает отпечатки семи
        сцен (tools/scene_prints.py: материя, запись этажа, запись мира) и говорит, равны ли они
        отпечаткам головы: довод «срез игру не изменил». Срез, не трогающий src/, data/ и
        генераторы, отпечатки наследует без прогона
  python3 tools/green_stamp.py --mark-built
        отметить HEAD без своей сборки: только сразу после зелёной полной сборки и ctest этого
        же дерева (так делает tools\\win\\green.bat после build.bat); при несохранённых правках
        отслеживаемых файлов отметка не ставится

Коммит и дерево закрепляются, когда подошла очередь; потолки сверяются с этим же коммитом. Чужой
коммит во время проверки её не срывает: отметку получает закреплённое, а если голова за это время
ушла, прибор говорит об этом и называет команду пуша закреплённого коммита.
Копия и каталог сборки живут в ~/.cache/giga-green/<имя>-<хеш пути>/ и переиспользуются:
переписываются только изменившиеся файлы, сборка идёт инкрементно. Копия одна, второй запуск
ждёт первого. Предупреждение компилятора в этой сборке — ошибка: закон «ноль предупреждений».
"""
import hashlib
import io
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import git_tree_guard as guard  # noqa: E402
import scene_prints  # noqa: E402

REPO = guard.GUARD_ROOT
QUEUE_WAIT_SEC = 20 * 60
KEEP_STAMPS = 50
KEEP_PRINTS = 200
KEEP_HEADLESS = 6
# сколько последних отметок смотреть в поисках дерева с тем же кодом
DOCS_LOOKBACK = 16
# что меняет игру без окна: остальное (приборы, документы, оболочка — нет, но src/ берётся целиком) отпечатков не трогает
GAME_PATHS = ("src/", "data/", "tools/gen_", "tools/giga_headless.cpp", "CMakeLists.txt")
# прежний хозяин очереди коммитит сразу после отметки: закрепить голову раньше него — проверить старое дерево
SETTLE_SEC = 12
SLICE_NOTE = ("green_stamp: отмечено дерево «голова + названные файлы, какими они лежат в папке сейчас»: их коммит "
              "без новых правок пуш примет без второго прогона; правка после отметки — новое дерево, отметь заново")


def git(*args, binary=False, env=None):
    out = subprocess.run(["git", "-C", REPO] + list(args), capture_output=True, env=env)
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


def drop(path):
    try:
        os.remove(path)
    except OSError:
        pass


def scratch_index(cache, head):
    """Временный индекс с деревом коммита head: общий индекс папки не трогается."""
    index = os.path.join(cache, "index.%d" % os.getpid())
    env = dict(os.environ, GIT_INDEX_FILE=index)
    git("read-tree", head, env=env)
    return index, env


def pin(cache, paths):
    """Закрепить, что проверяем: коммит HEAD и дерево — его собственное или с названными путями."""
    head = git("rev-parse", "HEAD")
    if not paths:
        return head, git("rev-parse", head + "^{tree}")
    index, env = scratch_index(cache, head)
    try:
        git("add", "--", *paths, env=env)
        return head, git("write-tree", env=env)
    finally:
        drop(index)


def tree_listing(tree):
    """Путь -> (режим, хеш блоба) для дерева."""
    out = {}
    for row in git("ls-tree", "-r", "-z", tree, binary=True).split(b"\0"):
        if not row:
            continue
        meta, path = row.split(b"\t", 1)
        mode, _, sha = meta.decode().split()
        out[path.decode("utf-8")] = [mode, sha]
    return out


def extract(tree, paths, dest):
    """Выписать файлы дерева в dest; время правки — сейчас, чтобы сборка их увидела."""
    now = time.time()
    chunks = [paths[i:i + 200] for i in range(0, len(paths), 200)] if paths is not None else [None]
    for chunk in chunks:
        data = git("archive", tree, *(["--"] + chunk if chunk else []), binary=True)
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


def sync(cache, tree):
    src = os.path.join(cache, "src")
    manifest_path = os.path.join(cache, "manifest.json")
    new = tree_listing(tree)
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
        extract(tree, None, src)
        changed, removed = len(new), 0
    else:
        stale = [p for p in old if p not in new]
        for p in stale:
            drop(os.path.join(src, p))
        fresh = [p for p, v in new.items() if old.get(p) != v or not os.path.lexists(os.path.join(src, p))]
        if fresh:
            extract(tree, fresh, src)
        # Git пустых папок не знает, а гейт видит в оставшейся папке модуль без строки
        for cur, _, _ in os.walk(src, topdown=False):
            if cur != src and not os.listdir(cur):
                os.rmdir(cur)
        changed, removed = len(fresh), len(stale)
    json.dump(new, open(manifest_path, "w", encoding="utf-8"))
    return src, changed, removed


def acquire(path, wait_sec):
    """Встать в очередь к копии. Замок — захват файла: ОС снимает его сама, когда процесс умер."""
    handle = open(path, "a+")
    started, told = time.time(), False
    while True:
        try:
            if os.name == "nt":
                import msvcrt
                handle.seek(0)
                msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
            if told:
                time.sleep(SETTLE_SEC)
            return handle
        except OSError:
            pass
        if time.time() - started > wait_sec:
            handle.close()
            return None
        if not told:
            print("green_stamp: копию занимает другая сессия — жду очереди (до %d мин)" % (wait_sec // 60),
                  flush=True)
            told = True
        time.sleep(3)


def run(step, cmd, log, env=None):
    print("green_stamp: %s" % step, flush=True)
    started = time.time()
    with open(log, "a", encoding="utf-8") as f:
        f.write("\n##### %s: %s\n" % (step, " ".join(cmd)))
        f.flush()
        code = subprocess.run(cmd, stdout=f, stderr=subprocess.STDOUT, env=env).returncode
    print("green_stamp:   %s, %d с" % ("готово" if code == 0 else "ПРОВАЛ (код %d)" % code,
                                       time.time() - started), flush=True)
    return code


def code_key(tree):
    """Отпечаток дерева без документов: у деревьев, которые различаются только файлами `.md`, он один."""
    rows = sorted("%s %s %s" % (path, mode, sha) for path, (mode, sha) in tree_listing(tree).items()
                  if not path.endswith(".md"))
    return hashlib.sha1("\n".join(rows).encode("utf-8")).hexdigest()


def stamp_lines(stamps):
    try:
        return [l.split() for l in open(stamps, encoding="utf-8") if l.strip()]
    except OSError:
        return []


def write_stamp(stamps, tree, commit, how):
    lines = [" ".join(parts) for parts in stamp_lines(stamps)]
    lines.append("%s %s %s %s %s" % (tree, commit, time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()), how,
                                     code_key(tree)))
    open(stamps, "w", encoding="utf-8").write("\n".join(lines[-KEEP_STAMPS:]) + "\n")


def docs_base(stamps, tree):
    """Отмеченное дерево с тем же кодом, что у tree, — или None: тогда разница не из одних документов."""
    key = code_key(tree)
    for parts in reversed(stamp_lines(stamps)[-DOCS_LOOKBACK:]):
        old = parts[0]
        if old == tree:
            continue
        if len(parts) > 4:
            old_key = parts[4]
        else:
            # отметка прежнего вида без отпечатка кода; дерево могло уйти из базы объектов
            alive = subprocess.run(["git", "-C", REPO, "cat-file", "-e", old + "^{tree}"],
                                   capture_output=True).returncode == 0
            old_key = code_key(old) if alive else None
        if old_key == key:
            return old, key
    return None, key


def headless_store(cache, key):
    return os.path.join(cache, "headless", key + (".exe" if os.name == "nt" else ""))


def store_headless(cache, build, tree):
    """Прибор без окна зелёного дерева — в запас: им судят STANDS.md пачки из одних документов."""
    name = "giga_headless" + (".exe" if os.name == "nt" else "")
    target = headless_store(cache, code_key(tree))
    os.makedirs(os.path.dirname(target), exist_ok=True)
    shutil.copy2(os.path.join(build, name), target)
    kept = sorted((os.path.join(os.path.dirname(target), f) for f in os.listdir(os.path.dirname(target))),
                  key=os.path.getmtime)
    for path in kept[:-KEEP_HEADLESS]:
        drop(path)


def failed(step, log, lines=40):
    text = open(log, encoding="utf-8", errors="replace").read().split("\n")
    print("\n".join(text[-lines:]))
    print("green_stamp: ПРОВАЛ на шаге «%s»; журнал: %s" % (step, log))
    return 1


def board_line(build):
    """Доска ядра из вывода гейта ladder: ctest вывод зелёного теста не показывает."""
    try:
        text = open(os.path.join(build, "Testing", "Temporary", "LastTest.log"),
                    encoding="utf-8", errors="replace").read()
    except OSError:
        text = ""
    found = re.findall(r"^GIGA_LADDER=PASS .*?(board=.*)$", text, re.M)
    return found[-1].strip() if found else "НЕТ строки GIGA_LADDER в журнале ctest"


def head_moved(head, paths):
    """Голова ушла, пока шла проверка: чья теперь отметка и что с ней делать."""
    now = git("rev-parse", "HEAD")
    if now == head:
        return
    ahead = subprocess.run(["git", "-C", REPO, "merge-base", "--is-ancestor", head, now]).returncode == 0
    how = "вперёд на %s коммит(ов)" % git("rev-list", "--count", head + ".." + now) if ahead else "в сторону"
    print("green_stamp: пока шла проверка, голова ушла %s: %s -> %s" % (how, head[:9], now[:9]))
    if paths:
        print("green_stamp: срез проверен поверх %s; его коммит на новой голове — другое дерево, "
              "пуш попросит отметку головы" % head[:9])
    elif ahead:
        print("green_stamp: отметка стоит у %s, у новой головы её нет. Пушить проверенное: "
              "git push origin %s:main" % (head[:9], head[:9]))
    else:
        print("green_stamp: %s больше не предок головы — отметка осталась у него, пушить нечего" % head[:9])


def prints_step(cache, build, head, tree, sliced):
    """Отпечатки сцен проверенного дерева против ближайшего предка, у которого они сняты."""
    store = os.path.join(cache, "prints")
    os.makedirs(store, exist_ok=True)

    def at(t):
        return os.path.join(store, t + ".json")

    def load(t):
        return json.load(open(at(t), encoding="utf-8"))

    base = None
    for behind, commit in enumerate(git("rev-list", "-n", "40", head).split("\n")):
        t = git("rev-parse", commit + "^{tree}")
        if behind >= (0 if sliced else 1) and t != tree and os.path.exists(at(t)):
            base = (commit[:9], t, behind)
            break
    if os.path.exists(at(tree)):
        new = load(tree)
    elif base and not any(n.startswith(GAME_PATHS) for n in git("diff", "--name-only", base[1], tree).split("\n")):
        shutil.copyfile(at(base[1]), at(tree))
        print("green_stamp: отпечатки сцен те же, что у %s: в разнице нет ни src/, ни data/, ни генераторов" % base[0])
        return
    else:
        new = scene_prints.take(os.path.join(build, "giga_headless" + (".exe" if os.name == "nt" else "")))
        json.dump(new, open(at(tree), "w", encoding="utf-8"), ensure_ascii=False, indent=1)
        old = sorted((os.path.join(store, f) for f in os.listdir(store)), key=os.path.getmtime)
        for path in old[:-KEEP_PRINTS]:
            drop(path)
    broken = [scene for scene, row in new.items() if row["свернуть и поднять"] != "сошлось"]
    if broken:
        print("green_stamp: «свернуть и поднять» не сошлось в сценах: %s" % "; ".join(broken))
    if base is None:
        print("green_stamp: отпечатки сцен сняты, сцен %d; сравнить не с чем: у последних сорока коммитов их нет" % len(new))
        return
    # с кем хотели сравнить: срез — с головой, проверка головы — с её родителем
    goal = head if sliced else head + "~1"
    same_game = not any(n.startswith(GAME_PATHS)
                        for n in git("diff", "--name-only", base[1], goal + "^{tree}").split("\n"))
    whom = ("голове %s" if sliced else "родителю %s") % git("rev-parse", "--short=9", goal) if same_game \
        else "%s — он на %d коммит(ов) раньше головы, в разницу входят и они" % (base[0], base[2])
    diff = scene_prints.compare(load(base[1]), new)
    if diff:
        print("green_stamp: отпечатки сцен: %d из %d равны %s; изменились: %s"
              % (len(new) - len(diff), len(new), whom, "; ".join(diff)))
        print("green_stamp:   по родам: %s" % scene_prints.by_kind(load(base[1]), new))
    else:
        print("green_stamp: отпечатки сцен: %d из %d равны %s" % (len(new), len(new), whom))


def keep_binary(build, dest):
    name = "giga_headless" + (".exe" if os.name == "nt" else "")
    target = os.path.join(dest, name)
    shutil.copy2(os.path.join(build, name), target)
    print("green_stamp: прибор без окна этого дерева — %s" % target)


def probe_binary(cache, dest):
    """giga_headless сборки с флагом шва наблюдения — из той же копии, вторым каталогом сборки."""
    log = os.path.join(cache, "last.log")
    build = os.path.join(cache, "build-probe")
    name = "giga_headless" + (".exe" if os.name == "nt" else "")
    configure = ["cmake", "-S", os.path.join(cache, "src"), "-B", build, "-DCMAKE_BUILD_TYPE=Release",
                 "-DGIGA_CORE_ONLY=ON", "-DGIGA_PROBE=ON", "-DCMAKE_COMPILE_WARNING_AS_ERROR=ON"]
    if os.name == "nt":
        configure += ["-G", "Ninja"]
    for step, cmd in (("конфигурация сборки с флагом шва", configure),
                      ("сборка прибора без окна с приборами шва",
                       ["cmake", "--build", build, "--target", "giga_headless", "-j", str(jobs())])):
        if run(step, cmd, log) != 0:
            return failed(step, log)
    target = os.path.join(dest, "giga_headless_probe" + (".exe" if os.name == "nt" else ""))
    shutil.copy2(os.path.join(build, name), target)
    print("green_stamp: прибор без окна с приборами шва — %s" % target)
    return 0


def check(cache, head, tree, what, sliced=False, prints=True, only_build=False):
    """Сборка и гейты копии дерева tree; 0 — зелёное. only_build — без гейтов: дерево только собирается."""
    log = os.path.join(cache, "last.log")
    open(log, "w").close()
    src, changed, removed = sync(cache, tree)
    print("green_stamp: копия %s — обновлено файлов %d, убрано %d" % (what, changed, removed), flush=True)
    build = os.path.join(cache, "build")

    # Гейт потолков сверяет копию с закреплённым коммитом через git папки: живую HEAD он не читает.
    if not only_build:
        index, env = scratch_index(cache, head)
        env.update(GIT_DIR=git("rev-parse", "--absolute-git-dir"), GIT_WORK_TREE=src)
        step = "гейт ceilings: копия против %s" % head[:9]
        try:
            code = run(step, ["cmake", "-DGIGA_ROOT=" + src, "-DGIGA_CEILINGS_BASE=" + head, "-P",
                              os.path.join(src, "tools", "check_ceilings.cmake")], log, env)
        finally:
            drop(index)
        if code != 0:
            return failed(step, log)

    configure = ["cmake", "-S", src, "-B", build, "-DCMAKE_BUILD_TYPE=Release",
                 "-DCMAKE_COMPILE_WARNING_AS_ERROR=ON"]
    if os.name == "nt":
        configure += ["-G", "Ninja"]
    for step, cmd in (("конфигурация", configure),
                      ("сборка", ["cmake", "--build", build, "-j", str(jobs())])):
        if run(step, cmd, log) != 0:
            return failed(step, log)
    warnings = [l for l in open(log, encoding="utf-8", errors="replace") if "warning:" in l or "warning C" in l]
    if warnings:
        # Не компилятор (линкер, шейдер, генератор): готовый выход повторно не строится и молчит.
        shutil.rmtree(build, ignore_errors=True)
        print("".join(warnings[:20]))
        print("green_stamp: ПРОВАЛ — предупреждений %d; каталог сборки копии снесён, чтобы повторный "
              "прогон их не пропустил; журнал: %s" % (len(warnings), log))
        return 1
    if only_build:
        return 0
    step = "гейты и тесты"
    if run(step, ["ctest", "--test-dir", build, "-j", "4", "--output-on-failure",
                  "--no-tests=error", "-E", "ceilings"], log) != 0:
        return failed(step, log)
    print("green_stamp: доска ядра, число/потолок: %s" % board_line(build))
    if prints:
        try:
            prints_step(cache, build, head, tree, sliced)
        except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
            # Отпечатки — довод, а не гейт: не снялись — отметка всё равно ставится, но об этом сказано.
            print("green_stamp: отпечатки сцен снять не удалось — %s" % error)
    return 0


def docs_check(cache, tree, base, key, what, quick=False):
    """Гейты, которые читают документы, на копии дерева без сборки; 0 — зелёное. None — нужна полная дорога.
    quick — зов сторожа пуша: цепочки стендов не гонятся и очередь не ждётся, иначе None."""
    stands_same = tree_listing(tree).get("STANDS.md") == tree_listing(base).get("STANDS.md")
    binary = headless_store(cache, key)
    # гейта stands на Windows нет: там цепочки стендов не судятся и полной проверкой
    need_stands = not stands_same and os.name != "nt"
    if need_stands and quick:
        return None
    if need_stands and not os.path.isfile(binary):
        print("green_stamp: STANDS.md изменён, а прибора без окна для этого кода в запасе нет — иду полной дорогой",
              flush=True)
        return None
    docs = os.path.join(cache, "docs")
    os.makedirs(docs, exist_ok=True)
    queue = acquire(os.path.join(docs, "queue.lock"), 0 if quick else QUEUE_WAIT_SEC)
    if queue is None:
        if quick:
            return None
        print("green_stamp: очередь к копии документов не освободилась за %d мин — запусти снова" % (QUEUE_WAIT_SEC // 60))
        return 4
    try:
        log = os.path.join(docs, "last.log")
        open(log, "w").close()
        src, changed, removed = sync(docs, tree)
        print("green_stamp: %s отличается от отмеченного дерева %s только документами — без сборки; "
              "копия документов: обновлено файлов %d, убрано %d" % (what, base[:12], changed, removed), flush=True)
        gates = [("гейт docs", ["cmake", "-DGIGA_ROOT=" + src, "-P", os.path.join(src, "tools", "check_docs.cmake")],
                  "GIGA_DOCS=PASS"),
                 ("гейт ladder без линкера (системы чертежа)",
                  ["cmake", "-DGIGA_ROOT=" + src, "-DGIGA_PYTHON=" + sys.executable, "-P",
                   os.path.join(src, "tools", "check_ladder.cmake")], "GIGA_LADDER=PASS")]
        if need_stands:
            gates.append(("гейт stands (STANDS.md изменён)",
                          [sys.executable, "-B", os.path.join(src, "tools", "check_stands.py"), binary,
                           os.path.join(src, "STANDS.md")], "GIGA_STANDS=PASS"))
        for step, cmd, verdict in gates:
            if run(step, cmd, log) != 0:
                return failed(step, log)
            # зелёный код без строки вердикта — прибор ничего не судил
            if verdict not in open(log, encoding="utf-8", errors="replace").read():
                print("green_stamp: ПРОВАЛ — шаг «%s» не напечатал %s; журнал: %s" % (step, verdict, log))
                return 1
        if not need_stands:
            print("green_stamp: гейт stands наследуется: STANDS.md тот же" if stands_same
                  else "green_stamp: гейт stands на этой системе не стоит")
        return 0
    finally:
        queue.close()


def main():
    args = sys.argv[1:]
    cut = args.index("--") if "--" in args else len(args)
    opts, paths = args[:cut], args[cut + 1:]
    keep = probe = build_to = None
    for key in ("--keep", "--probe", "--build"):
        if key in opts:
            at = opts.index(key)
            if at + 1 >= len(opts) or opts[at + 1].startswith("--"):
                sys.exit("green_stamp: у %s нет каталога" % key)
            where = os.path.abspath(opts[at + 1])
            del opts[at:at + 2]
            if "--status" in opts or "--mark-built" in opts:
                sys.exit("green_stamp: %s идёт только с проверкой копии" % key)
            os.makedirs(where, exist_ok=True)
            if key == "--keep":
                keep = where
            elif key == "--probe":
                probe = where
            else:
                build_to = where
    flags = set(opts)
    if keep or probe or build_to:
        flags.add("--force")
    if build_to and (keep or probe):
        sys.exit("green_stamp: --build только собирает; --keep и --probe идут с полной проверкой")
    key = hashlib.sha1(REPO.encode("utf-8")).hexdigest()[:8]
    cache = os.path.join(os.path.expanduser("~"), ".cache", "giga-green",
                         "%s-%s" % (os.path.basename(REPO), key))
    os.makedirs(cache, exist_ok=True)

    head, tree = pin(cache, paths)
    what = "HEAD %s" % head[:9] + (" + срез (%d путей)" % len(paths) if paths else "")
    stamps = guard.stamp_path(REPO)
    have = guard.stamped_trees(REPO)
    if "--status" in flags:
        push = "" if paths else "; пуш %s" % ("пройдёт" if guard.push_blocked(REPO) is None else "получит отказ")
        print("green_stamp: у %s отметка %s%s" % (what, "есть" if tree in have else "НЕТ", push))
        return 0 if tree in have else 1
    if tree in have and "--force" not in flags:
        print("green_stamp: у %s отметка уже есть" % what)
        return 0
    if "--mark-built" in flags:
        if paths:
            print("green_stamp: --mark-built отмечает HEAD, путей не принимает")
            return 1
        dirty = git("status", "--porcelain", "--untracked-files=no")
        if dirty:
            print("green_stamp: отметка НЕ поставлена — отслеживаемые файлы отличаются от %s:" % what)
            print("\n".join(dirty.split("\n")[:10]))
            print("green_stamp: закоммить срез и собери это дерево заново")
            return 1
        write_stamp(stamps, tree, head[:9], "built")
        print("green_stamp: отметка поставлена для %s (собрано и проверено вызывающим)" % what)
        return 0

    if "--force" not in flags:
        quick = "--docs-only" in flags
        base, key = docs_base(stamps, tree)
        code = docs_check(cache, tree, base, key, what, quick) if base and not (quick and paths) else None
        if code is not None:
            if code == 0:
                write_stamp(stamps, tree, head[:9], "docs")
                print("green_stamp: ЗЕЛЁНЫЙ — отметка поставлена для %s (дерево %s)" % (what, tree[:12]))
                if paths:
                    print(SLICE_NOTE)
                head_moved(head, paths)
            return code
        if quick:
            print("green_stamp: быстрой дороги нет — разница с отмеченным деревом не из одних документов, "
                  "изменён STANDS.md либо копия документов занята")
            return 5

    queue = acquire(os.path.join(cache, "queue.lock"), QUEUE_WAIT_SEC)
    if queue is None:
        print("green_stamp: очередь к копии не освободилась за %d мин — запусти снова" % (QUEUE_WAIT_SEC // 60))
        return 4
    try:
        head, tree = pin(cache, paths)
        what = "HEAD %s" % head[:9] + (" + срез (%d путей)" % len(paths) if paths else "")
        if tree in guard.stamped_trees(REPO) and "--force" not in flags:
            print("green_stamp: у %s отметка уже есть — её поставили, пока шла очередь" % what)
            return 0
        if build_to:
            if check(cache, head, tree, what, bool(paths), False, only_build=True) != 0:
                return 1
            got = []
            for name in ("giga_headless" + (".exe" if os.name == "nt" else ""), "libgiga_game.a", "libgiga_core.a"):
                path = os.path.join(cache, "build", name)
                if os.path.isfile(path):
                    shutil.copy2(path, os.path.join(build_to, name))
                    got.append(name)
            print("green_stamp: собрано %s — %s в %s; гейты не гонялись, отметка не ставилась"
                  % (what, ", ".join(got) or "ничего не найдено", build_to))
            return 0 if got else 1
        if check(cache, head, tree, what, bool(paths), "--no-prints" not in flags) != 0:
            return 1
        store_headless(cache, os.path.join(cache, "build"), tree)
        if keep:
            keep_binary(os.path.join(cache, "build"), keep)
        if probe and probe_binary(cache, probe) != 0:
            return 1
        write_stamp(stamps, tree, head[:9], "slice" if paths else "copy")
        print("green_stamp: ЗЕЛЁНЫЙ — отметка поставлена для %s (дерево %s)" % (what, tree[:12]))
        if paths:
            print(SLICE_NOTE)
        head_moved(head, paths)
        return 0
    finally:
        queue.close()


if __name__ == "__main__":
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
