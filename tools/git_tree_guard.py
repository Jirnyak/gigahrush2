#!/usr/bin/env python3
"""Сторож команд git «на всё дерево» (AGENTS.md, раздел 6).

Хук PreToolUse исполнителя на инструмент Bash (.claude/settings.json). Читает со входа JSON
вызова, разбирает строку на простые команды и отказывает кодом 2, когда команда git в этом
дереве захватывает или стирает незакоммиченные файлы всей папки: в ней работают несколько
сессий сразу, индекс и стопка stash у них общие.

Запрещено: `add -A`, `add --all`, `add .`, `add -u` без путей; `commit -a` и `commit` без
названных файлов (вне слияния); `stash`, кроме
`list` и `show`; `reset --hard`; `clean` без `-n`; `checkout`, `restore` и `rm` с путём `.`;
`checkout -f`, `switch -f`; `pull`, `rebase` и `merge` с `--autostash`; `push` дерева без
отметки зелёной полной проверки (её ставит tools/green_stamp.py; пачка из одних `.md` отметки
не требует; судят тот коммит, который пушат, — источник refspec, без него HEAD: отмеченный
коммит уходит строкой `git push origin <хеш>:main`, даже когда голова уже ушла вперёд);
`push` в одной строке с командой, двигающей HEAD (`commit`, `pull`, `rebase` и
родня): голову сторож судит до запуска строки. То же правило отметки вне исполнителя включает
git-хук tools/hooks/pre-push.

Разбор идёт внутрь `sh -c`, `eval`, `$( )` и обратных кавычек. Чего сторож не видит: команду,
собранную переменной, и git, позванный из файла скрипта. Чужое дерево (другой репозиторий,
временная рабочая копия) он не судит. Строку, которую не смог разобрать, пропускает; об упавшем
скрипте хук предупреждает и работу не стопорит, а сам скрипт стережёт гейт `git_guard`.

Самопроверка:  python3 tools/git_tree_guard.py --selftest
"""
import json
import os
import re
import shlex
import subprocess
import sys

GUARD_ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

SEPARATORS = ";&|()<>\n`"
WRAPPERS = {"sudo", "command", "env", "time", "nohup", "exec", "nice", "builtin", "xargs"}
KEYWORDS = {"if", "then", "else", "elif", "fi", "do", "done", "while", "until", "{", "}", "!"}
SHELLS = {"sh", "bash", "zsh", "dash"}
GIT_GLOBAL_VALUE = {"-C", "-c", "--git-dir", "--work-tree", "--namespace", "--exec-path"}
WHOLE_TREE = {".", "./", ":/", "*", ":/*"}
COMMIT_SHORT_VALUE = set("mFCct")
COMMIT_SHORT_GLUED = set("uS")
COMMIT_LONG_VALUE = {"--message", "--file", "--reuse-message", "--reedit-message", "--author",
                     "--date", "--fixup", "--squash", "--template", "--cleanup",
                     "--pathspec-from-file", "--trailer"}
HEREDOC_AT = re.compile(r"<<-?[ \t]*(?:'([^'\n]+)'|\"([^\"\n]+)\"|\\?([A-Za-z_][\w.-]*))")


def clean(text):
    """Текст без тел heredoc, без комментариев и без переносов строки через `\\`.

    Кавычки учитываются: `<<` и `#` внутри строки — не heredoc и не комментарий. `#` открывает
    комментарий только в начале слова; `<<` внутри арифметики `(( ))` — сдвиг.
    """
    text = text.replace("\\\n", "")
    out, quote, word_start, arith, waiting, i, n = [], "", True, 0, [], 0, len(text)
    while i < n:
        c = text[i]
        if quote:
            if c == "\\" and quote == '"' and i + 1 < n:
                out.append(text[i:i + 2])
                i += 2
                continue
            if c == quote:
                quote = ""
            out.append(c)
            i += 1
            continue
        if c == "\\" and i + 1 < n:
            out.append(text[i:i + 2])
            i += 2
            word_start = False
            continue
        if c in "'\"":
            quote = c
            out.append(c)
            i += 1
            word_start = False
            continue
        if text.startswith("((", i):
            arith += 1
            out.append("((")
            i += 2
            word_start = True
            continue
        if arith and text.startswith("))", i):
            arith -= 1
            out.append("))")
            i += 2
            word_start = True
            continue
        if c == "#" and word_start:
            while i < n and text[i] != "\n":
                i += 1
            continue
        if c == "<" and not arith and text.startswith("<<", i) and not text.startswith("<<<", i) \
                and (i == 0 or text[i - 1] != "<"):
            m = HEREDOC_AT.match(text, i)
            if m:
                waiting.append(m.group(1) or m.group(2) or m.group(3))
                out.append(" ")
                i = m.end()
                word_start = True
                continue
        if c == "\n" and waiting:
            out.append("\n")
            i += 1
            while waiting and i < n:
                end = text.find("\n", i)
                line = text[i:end if end >= 0 else n]
                i = end + 1 if end >= 0 else n
                if line.strip() == waiting[0]:
                    waiting.pop(0)
            word_start = True
            continue
        out.append(c)
        word_start = c in " \t" + SEPARATORS
        i += 1
    return "".join(out)


def substitutions(word):
    """Тексты подстановок `$( )` и обратных кавычек внутри слова."""
    i = 0
    while True:
        i = word.find("$(", i)
        if i < 0:
            break
        depth, k = 1, i + 2
        while k < len(word) and depth:
            depth += (word[k] == "(") - (word[k] == ")")
            k += 1
        yield word[i + 2:k - 1 if depth == 0 else k]
        i = k
    for m in re.finditer(r"`([^`]*)`", word):
        yield m.group(1)


def events(text):
    """Простые команды по порядку; между ними — скобки подоболочек `(` и `)`."""
    lexer = shlex.shlex(clean(text), posix=True, punctuation_chars=SEPARATORS)
    lexer.whitespace = " \t\r"
    lexer.whitespace_split = True
    lexer.commenters = ""
    current = []
    for token in lexer:
        if token and all(c in SEPARATORS for c in token):
            if current:
                yield current
            current = []
            for c in token:
                if c in "()":
                    yield c
        else:
            current.append(token)
    if current:
        yield current


def split_args(args):
    """Короткие буквы, длинные флаги и пути; после `--` всё — пути."""
    shorts, longs, paths = set(), set(), []
    for i, a in enumerate(args):
        if a == "--":
            paths.extend(args[i + 1:])
            break
        if a.startswith("--"):
            longs.add(a.split("=", 1)[0])
        elif a.startswith("-") and len(a) > 1:
            shorts.update(a[1:])
        else:
            paths.append(a)
    return shorts, longs, paths


def commit_parse(args):
    """Флаг «всё дерево», названные пути и флаги коммита; значения опций пропускаются."""
    takes_all, paths, flags, skip = False, [], set(), False
    for i, a in enumerate(args):
        if skip:
            skip = False
            continue
        if a == "--":
            paths.extend(args[i + 1:])
            break
        if a.startswith("--"):
            name = a.split("=", 1)[0]
            flags.add(name)
            takes_all = takes_all or name == "--all"
            if name == "--pathspec-from-file":
                paths.append(a)
            if a in COMMIT_LONG_VALUE:
                skip = True
        elif a.startswith("-") and len(a) > 1:
            for k, ch in enumerate(a[1:]):
                if ch in COMMIT_SHORT_GLUED:
                    break
                if ch in COMMIT_SHORT_VALUE:
                    skip = k == len(a) - 2
                    break
                flags.add(ch)
                takes_all = takes_all or ch == "a"
        else:
            paths.append(a)
    return takes_all, paths, flags


def in_progress(folder):
    """Идёт слияние, перенос или откат: такой коммит путей не принимает."""
    try:
        out = subprocess.run(["git", "-C", folder, "rev-parse", "--git-dir"],
                             capture_output=True, text=True, timeout=5)
    except (OSError, subprocess.SubprocessError):
        return False
    git_dir = out.stdout.strip()
    if out.returncode != 0 or not git_dir:
        return False
    git_dir = git_dir if os.path.isabs(git_dir) else os.path.join(folder, git_dir)
    return any(os.path.exists(os.path.join(git_dir, n))
               for n in ("MERGE_HEAD", "CHERRY_PICK_HEAD", "REVERT_HEAD", "rebase-merge", "rebase-apply"))


def banned(sub, args, merging=False):
    shorts, longs, paths = split_args(args)
    dry = "--dry-run" in longs
    if sub == "add":
        if dry or "n" in shorts:
            return None
        if "--all" in longs or "A" in shorts or "--no-ignore-removal" in longs:
            return "берёт в индекс всё дерево"
        if any(p in WHOLE_TREE for p in paths):
            return "берёт в индекс каталог целиком"
        if ("u" in shorts or "--update" in longs) and not paths:
            return "берёт в индекс все изменённые файлы дерева"
    elif sub == "commit":
        takes_all, named, flags = commit_parse(args)
        if dry:
            return None
        if takes_all:
            return "коммитит все изменённые файлы дерева"
        rewording = "--amend" in flags and ("--only" in flags or "o" in flags)
        if not named and not rewording and not merging:
            return "коммитит весь индекс, а он у сессий папки общий: назови файлы после `--`"
    elif sub == "stash":
        if not paths or paths[0] not in ("list", "show"):
            return "стопка stash общая на папку, а запись в неё уводит чужие правки"
    elif sub == "reset":
        if "--hard" in longs:
            return "стирает незакоммиченные правки всего дерева"
    elif sub == "clean":
        if not (dry or "n" in shorts):
            return "удаляет неотслеживаемые файлы"
    elif sub in ("checkout", "restore", "switch"):
        if any(p in WHOLE_TREE for p in paths):
            return "возвращает к индексу всё дерево"
        if sub != "restore" and ("f" in shorts or "--force" in longs or "--discard-changes" in longs):
            return "стирает незакоммиченные правки всего дерева"
    elif sub == "rm":
        if any(p in WHOLE_TREE for p in paths):
            return "убирает из индекса всё дерево"
    elif sub in ("pull", "rebase", "merge"):
        if "--autostash" in longs:
            return "прячет в stash правки всего дерева, чужие тоже"
    return None


def git_out(folder, *args):
    try:
        out = subprocess.run(["git", "-C", folder] + list(args), capture_output=True, text=True, timeout=5)
    except (OSError, subprocess.SubprocessError):
        return None
    return out.stdout.strip() if out.returncode == 0 else None


def stamp_path(folder):
    """Файл отметок зелёной полной проверки: строки «хеш дерева, коммит, время»."""
    common = git_out(folder, "rev-parse", "--git-common-dir")
    if not common:
        return None
    common = common if os.path.isabs(common) else os.path.join(folder, common)
    return os.path.join(common, "giga-green-stamps")


def stamped_trees(folder):
    path = stamp_path(folder)
    try:
        return [line.split()[0] for line in open(path, encoding="utf-8") if line.split()]
    except (OSError, TypeError):
        return []


NO_STAMP = ("нет отметки зелёной проверки. Запусти `python3 tools/green_stamp.py` "
            "(на Windows — `tools\\win\\green.bat`), затем пуш; пачку из одних `.md` прибор проверяет "
            "без сборки, за секунды: гейты `docs`, `ladder` и `stands`")
HEAD_MOVERS = {"commit", "merge", "pull", "rebase", "cherry-pick", "revert", "am", "reset"}
SAME_LINE = ("стоит в одной строке с `git %s`: сторож судит голову до запуска строки и новой головы "
             "не видит. Пуш — отдельной командой")


def push_blocked(folder, commit="HEAD", base=None):
    """Причина отказа в пуше коммита или None. Не смог спросить git — пропуск."""
    tree = git_out(folder, "rev-parse", commit + "^{tree}")
    if not tree:
        return None
    if base is None:
        base = git_out(folder, "rev-parse", "--abbrev-ref", "--symbolic-full-name", "@{u}") or "origin/main"
    if git_out(folder, "rev-parse", "--verify", "--quiet", base + "^{commit}") is None:
        return None
    # То же дерево, что уже лежит на той стороне: пушить нечего, судить нечего.
    if tree == git_out(folder, "rev-parse", base + "^{tree}"):
        return None
    if tree in stamped_trees(folder):
        return None
    # Голова ушла на чужой коммит из одних документов — отметку ставит быстрая дорога, сторож зовёт её сам.
    if tree == git_out(folder, "rev-parse", "HEAD^{tree}") and docs_stamp(folder) and tree in stamped_trees(folder):
        return None
    return "у дерева " + (commit if commit == "HEAD" else commit[:9]) + " " + NO_STAMP


def docs_stamp(folder):
    """Быстрая отметка головы прибором отметки: только если разница с отмеченным деревом — одни документы
    и STANDS.md тот же (секунды). Не успела или быстрой дороги нет — False, и пуш получает обычный отказ."""
    tool = os.path.join(folder, "tools", "green_stamp.py")
    try:
        out = subprocess.run([sys.executable, "-B", tool, "--docs-only"], cwd=folder, capture_output=True, timeout=7)
    except (OSError, subprocess.SubprocessError):
        return False
    return out.returncode == 0


PUSH_VALUE_FLAGS = {"-o", "--push-option", "--repo", "--receive-pack", "--exec"}
PUSH_WHOLE = {"--all", "--mirror", "--tags", "--branches"}


def pushed_commits(args):
    """Что пушат, по словам команды: источник каждого refspec; без refspec — HEAD."""
    words, skip = [], False
    for a in args:
        if skip:
            skip = False
        elif a in PUSH_VALUE_FLAGS:
            skip = True
        elif a in PUSH_WHOLE:
            return ["HEAD"]
        elif not a.startswith("-"):
            words.append(a)
    out = []
    for spec in words[1:]:
        src = spec.lstrip("+").split(":", 1)[0]
        # `:ветка` удаляет ветку на той стороне: дерева, которое судить, у такого пуша нет.
        if src:
            out.append("HEAD" if "$" in src or "`" in src else src)
    return out if words[1:] else ["HEAD"]


def pre_push(lines, folder):
    """Хук git pre-push: строки «локальная ссылка, её хеш, удалённая ссылка, её хеш»."""
    for line in lines:
        parts = line.split()
        if len(parts) != 4 or set(parts[1]) == {"0"}:
            continue
        remote_sha = None if set(parts[3]) == {"0"} else parts[3]
        reason = push_blocked(folder, parts[1], remote_sha)
        if reason:
            return reason
    return None


def toplevel(folder):
    try:
        out = subprocess.run(["git", "-C", folder, "rev-parse", "--show-toplevel"],
                             capture_output=True, text=True, timeout=5)
    except (OSError, subprocess.SubprocessError):
        return None
    top = out.stdout.strip()
    return os.path.realpath(top) if out.returncode == 0 and top else None


def resolve(base, target):
    target = os.path.expanduser(target)
    if "$" in target or "`" in target:
        return base
    return os.path.normpath(os.path.join(base, target))


def first_banned(text, cwd, root=GUARD_ROOT, top_of=toplevel, dir_exists=os.path.isdir,
                 merging_of=in_progress, push_judge=push_blocked, depth=0, moved=None):
    here, saved = cwd, []
    # Команды строки, двигающие HEAD этого дерева: общий список на все вложенные разборы.
    moved = [] if moved is None else moved
    for words in events(text):
        if words == "(":
            saved.append(here)
            continue
        if words == ")":
            here = saved.pop() if saved else here
            continue
        if depth < 4:
            for word in words:
                for inner in substitutions(word):
                    hit = first_banned(inner, here, root, top_of, dir_exists, merging_of, push_judge,
                                       depth + 1, moved)
                    if hit:
                        return hit
        i, wrapped = 0, False
        while i < len(words) and (words[i] in WRAPPERS or words[i] in KEYWORDS
                                  or re.match(r"^[A-Za-z_][A-Za-z0-9_]*=", words[i])):
            wrapped = wrapped or words[i] in WRAPPERS
            i += 1
        words = words[i:]
        if wrapped:
            for k, w in enumerate(words):
                if os.path.basename(w) in SHELLS | {"git", "eval"}:
                    words = words[k:]
                    break
        if not words:
            continue
        if words[0] == "cd":
            # Несуществующий каталог оболочка не откроет: следующая команда пойдёт в прежнем.
            if len(words) > 1 and dir_exists(resolve(here, words[1])):
                here = resolve(here, words[1])
            continue
        inner = None
        if words[0] == "eval":
            inner = " ".join(words[1:])
        elif os.path.basename(words[0]) in SHELLS:
            for k, w in enumerate(words[1:], 1):
                if re.match(r"^-[A-Za-z]*c$", w) and k + 1 < len(words):
                    inner = words[k + 1]
                    break
        if inner is not None:
            hit = first_banned(inner, here, root, top_of, dir_exists, merging_of, push_judge,
                               depth + 1, moved) if depth < 4 else None
            if hit:
                return hit
            continue
        if os.path.basename(words[0]) != "git":
            continue
        folder, i = here, 1
        while i < len(words) and words[i].startswith("-"):
            if words[i] == "-C" and i + 1 < len(words):
                folder = resolve(folder, words[i + 1])
            i += 2 if words[i] in GIT_GLOBAL_VALUE else 1
        if i >= len(words) or top_of(folder) != root:
            continue
        reason = banned(words[i], words[i + 1:], words[i] == "commit" and merging_of(folder))
        if reason:
            return "git " + " ".join(words[i:]), reason, "tree"
        if words[i] in HEAD_MOVERS:
            moved.append(words[i])
        if words[i] == "push":
            shorts, longs, _ = split_args(words[i + 1:])
            if "--dry-run" in longs or "n" in shorts:
                continue
            reason = SAME_LINE % moved[0] if moved else None
            for commit in [] if reason else pushed_commits(words[i + 1:]):
                reason = reason or push_judge(folder, commit)
            if reason:
                return "git " + " ".join(words[i:]), reason, "push"
    return None


CASES_BANNED = [
    "git add -A", "git add --all", "git add .", "cd src && git add .", "git add -u",
    "git add -Av", "git commit -am 'x'", "git commit -a -m x", "git commit --all -m x",
    "git commit -m 'msg' -a", "git commit -qam x", "git stash", "git stash push", "git stash -u",
    "git stash pop", "git stash drop 'stash@{0}'", "git reset --hard", "git reset --hard HEAD~1",
    "git clean -fd", "git checkout -- .", "git checkout .", "git restore .",
    "git restore --staged .", "git checkout -f", "git switch --discard-changes main",
    "git -C /r add -A", "cd /o && git -C /r add -A", "true; git add -A",
    "git status && git add -A", "sudo git add -A", "FOO=1 git add -A", "/usr/bin/git add -A",
    "# заметка\ngit add -A", "git status\ngit commit -a -m x", "(cd /r/src; git add .)",
    "cat > f <<'EOF' && git add -A\nтекст\nEOF",
    "echo a#b; git add -A", "git reset \\\n  --hard", "git add ./", "git add '*'",
    "git checkout -- ./", "git stash clear", "sudo -u x git add -A", "env -i git add -A",
    "bash -c 'git add -A'", "sh -c \"cd src && git commit -am x\"", "bash -lc 'git stash'",
    "eval 'git add -A'", "x=$(git add -A)", "`git add -A`", "echo \"$(git stash)\"",
    "echo \"`git add -A`\"", "git --no-pager add -A", "if true; then git add -A; fi",
    "for f in a b; do git add -A; done", "while true; do git stash; done", "{ git add -A; }",
    "! git add -A", "git status&&git add -A", "git add -A 2>&1 | tail -3",
    "cat <<'END-OF'\nтекст\nEND-OF\ngit add -A", "git pull --rebase --autostash",
    "git rebase --autostash origin/main", "git rm -r --cached .", "git add -Af",
    "echo x | xargs git add -A", "git status # заметка\ngit add -A",
    "git status # don't\ngit add -A", "curl http://x/y#frag && git reset --hard",
    "echo \"a << EOF\"\ngit add -A", "x=$((1 << n))\ngit add -A", "(( n = 1 << 3 ))\ngit add -A",
    "(cd /o && ls); git add -A", "cd /nowhere; git add -A", "(cd /o; (cd /o/x; ls)); git stash",
    "cat <<EOF\nтекст\nEOF\ngit clean -fd",
    "git commit -m x", "git commit -q -m 'msg'", "git commit --amend -m x", "git commit -F msg.txt",
    "git commit --allow-empty -m x", "git commit", "git add -- a.cpp && git commit -m x",
]
CASES_ALLOWED = [
    "git add src/a.cpp", "git add -- AGENTS.md tools/x.py", "git add --pathspec-from-file=list",
    "git add -u src/a.cpp", "git add -A -n", "git add -A --dry-run",
    "git commit -m 'git add -A запрещён' -- a.cpp", "git commit -m \"x\" -- a b", "git commit -q -m x -- a.cpp",
    "git commit --amend --only -m x", "git commit -m a -- b.cpp", "git commit -F msg.txt -- a.cpp", "git commit -a --dry-run",
    "git stash list", "git stash show -p", "git reset --soft HEAD~1", "git reset -- file",
    "git clean -n", "git clean -nd", "git checkout -- src/a.cpp", "git restore src/a.cpp",
    "git checkout main", "git -C /o add -A", "cd /o && git add -A", "echo 'git add -A'",
    "grep -n \"git add -A\" AGENTS.md", "python3 - <<'EOF'\nprint('git add -A')\nEOF",
    "cat <<EOF\ngit add -A\nEOF", "git log --oneline -5", "git diff --stat",
    "git commit -m \"$(cat <<'EOF'\nтекст: git add -A\nEOF\n)\" -- a.cpp", "ls -a", "git push origin main",
    "cat <<'END-OF'\ngit add -A\nEND-OF", "git commit -m \"it's fine # не комментарий\" -- a.cpp",
    "git log --format='%h #%s' -3", "# git reset --hard", "git status # git reset --hard",
    "echo a#b; git log -1", "git commit -ma -- src/a.cpp", "git commit --message -a -- src/a.cpp",
    "git commit -m x -- -a", "cat > f <<-EOF\n\tgit clean -fd\n\tEOF\ngit status",
    "bash -c 'git status'", "echo \"$(git rev-parse --short HEAD)\"", "git pull --rebase",
    "git rm --cached src/a.cpp", "for f in a b; do git add -- \"$f\"; done",
    "sh tools/build.sh -c release", "git commit -uall -m x -- a.cpp", "git commit -Skey -m x -- a.cpp",
    "(cd /o && git add -A); git status", "echo \"a << EOF\"\ngit status",
    "cat <<< 'git add -A'", "x=$((1 << n)); git status",
    "git commit -m x a.cpp", "git commit --pathspec-from-file=list -m x", "git commit --amend -o -m x",
    "git commit --dry-run",
]


def selftest():
    posix = lambda folder: folder.replace("\\", "/")
    fake_top = lambda folder: "/r" if posix(folder).startswith("/r") else "/o" if posix(folder).startswith("/o") else None
    fake_dir = lambda folder: posix(folder).startswith(("/r", "/o"))
    fails = []
    for line, want in [(c, True) for c in CASES_BANNED] + [(c, False) for c in CASES_ALLOWED]:
        try:
            got = first_banned(line, "/r", "/r", fake_top, fake_dir, lambda folder: False,
                               lambda folder, commit: None) is not None
        except Exception as error:
            fails.append("%r: разбор упал — %s" % (line, error))
            continue
        if got != want:
            fails.append("%r: ждали %s" % (line, "отказ" if want else "пропуск"))
    if first_banned("git commit -m x", "/r", "/r", fake_top, fake_dir, lambda folder: True,
                    lambda folder, commit: None) is not None:
        fails.append("коммит без путей во время слияния должен проходить")
    no_stamp = lambda folder, commit: "нет отметки"
    for line, want in (("git push origin main", True), ("git push", True), ("cd /r && git push mirror main", True),
                       ("git push --dry-run origin main", False), ("git push -n", False),
                       ("git -C /o push", False), ("git fetch origin", False)):
        got = first_banned(line, "/r", "/r", fake_top, fake_dir, lambda folder: False, no_stamp) is not None
        if got != want:
            fails.append("%r без отметки: ждали %s" % (line, "отказ" if want else "пропуск"))
    same_line = (("git commit -m x -- a.cpp && git push", True), ("git commit -m x -- a.cpp; git push origin main", True),
                 ("bash -c 'git commit -m x -- a.cpp && git push'", True),
                 ("git commit -m x -- a.cpp && bash -c 'git push'", True), ("git pull --rebase && git push", True),
                 ("git push && git commit -m x -- a.cpp", False), ("git commit -m x -- a.cpp && git push -n", False),
                 ("git -C /o commit -m x -- a.cpp && git push", False), ("git status && git push", False))
    for line, want in same_line:
        got = first_banned(line, "/r", "/r", fake_top, fake_dir, lambda folder: False, lambda folder, commit: None) is not None
        if got != want:
            fails.append("%r при отметке: ждали %s" % (line, "отказ" if want else "пропуск"))
    # Судят то, что пушат: отметка стоит у abc1234, живая HEAD ушла вперёд и отметки не имеет.
    pinned = lambda folder, commit: None if commit == "abc1234" else "нет отметки"
    by_commit = (("git push origin abc1234:main", False), ("git push origin +abc1234:refs/heads/main", False),
                 ("git push -o ci.skip origin abc1234:main", False), ("git push origin :old", False),
                 ("git push", True), ("git push origin", True), ("git push origin main", True),
                 ("git push origin HEAD:main", True), ("git push origin deadbee:main", True),
                 ("git push origin abc1234:main other:x", True), ("git push --all origin", True),
                 ("git push origin $X:main", True), ("git push origin abc1234:main --tags", True))
    for line, want in by_commit:
        got = first_banned(line, "/r", "/r", fake_top, fake_dir, lambda folder: False, pinned) is not None
        if got != want:
            fails.append("%r при отметке у abc1234: ждали %s" % (line, "отказ" if want else "пропуск"))
    head_only = lambda folder, commit: None if commit == "HEAD" else "нет отметки"
    if first_banned("git push origin $X:main", "/r", "/r", fake_top, fake_dir, lambda folder: False,
                    head_only) is not None:
        fails.append("источник refspec с переменной оболочки должен судиться как HEAD")
    hook = "off"
    try:
        settings = json.load(open(os.path.join(GUARD_ROOT, ".claude", "settings.json"), encoding="utf-8"))
        for entry in settings.get("hooks", {}).get("PreToolUse", []):
            if "Bash" in entry.get("matcher", "") and any(
                    "git_tree_guard.py" in h.get("command", "") for h in entry.get("hooks", [])):
                hook = "on"
    except (OSError, ValueError):
        pass
    if hook != "on":
        fails.append(".claude/settings.json: хук PreToolUse на Bash не зовёт tools/git_tree_guard.py")
    for f in fails:
        print("- " + f)
    if fails:
        print("GIT_GUARD=FAIL violations=%d" % len(fails))
        return 3
    print("GIT_GUARD=PASS cases=%d hook=%s" % (len(CASES_BANNED) + len(CASES_ALLOWED) + 9 + len(same_line)
                                               + len(by_commit), hook))
    return 0


def main():
    if "--selftest" in sys.argv:
        return selftest()
    if "--pre-push" in sys.argv:
        try:
            reason = pre_push(sys.stdin.read().split("\n"), os.getcwd())
        except Exception:
            return 0
        if reason:
            sys.stderr.write("ОТКАЗ В ПУШЕ (AGENTS.md, раздел 5): %s.\n" % reason)
            return 2
        return 0
    try:
        event = json.load(sys.stdin)
        line = (event.get("tool_input") or {}).get("command") or ""
        hit = first_banned(line, event.get("cwd") or os.getcwd())
    except Exception:
        return 0
    if hit is None:
        return 0
    command, reason, kind = hit
    advice = "" if kind == "push" else (
        " В папке работают несколько сессий сразу: называй файлы среза поимённо "
        "(`git add -- <файлы>`, `git commit -- <файлы>`). Нужна именно эта команда — её выполняет "
        "владелец сам.")
    sys.stderr.write("ОТКАЗ СТОРОЖА GIT (AGENTS.md, раздел 6): «%s» — %s.%s Строка не исполнена: ни одна её "
                     "команда не запущена.\n" % (command, reason, advice))
    return 2


if __name__ == "__main__":
    # Консоль Windows не обязана уметь кириллицу: вывод всегда UTF-8.
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8", errors="replace")
        sys.stderr.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
