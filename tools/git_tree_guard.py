#!/usr/bin/env python3
"""Сторож команд git «на всё дерево» (AGENTS.md, раздел 6).

Хук PreToolUse исполнителя на инструмент Bash (.claude/settings.json). Читает со входа JSON
вызова, разбирает строку на простые команды и отказывает кодом 2, когда команда git в этом
дереве захватывает или стирает незакоммиченные файлы всей папки: в ней работают несколько
сессий сразу, индекс и стопка stash у них общие.

Запрещено: `add -A`, `add --all`, `add .`, `add -u` без путей; `commit -a`; `stash`, кроме
`list` и `show`; `reset --hard`; `clean` без `-n`; `checkout` и `restore` с путём `.`;
`checkout -f`, `switch -f`.

Чего сторож не видит: команду, собранную переменной или подстановкой, и git, позванный из
скрипта. Чужое дерево (другой репозиторий, временная рабочая копия) он не судит. Ошибка
разбора — пропуск, а не отказ: сломанный сторож не должен останавливать работу, поэтому его
самого стережёт гейт `git_guard`.

Самопроверка:  python3 tools/git_tree_guard.py --selftest
"""
import json
import os
import re
import shlex
import subprocess
import sys

GUARD_ROOT = os.path.realpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))

SEPARATORS = ";&|()<>\n"
WRAPPERS = {"sudo", "command", "env", "time", "nohup", "exec", "nice", "builtin"}
GIT_GLOBAL_VALUE = {"-C", "-c", "--git-dir", "--work-tree", "--namespace", "--exec-path"}
WHOLE_TREE = {".", "./", ":/", "*", ":/*"}
COMMIT_SHORT_VALUE = set("mFCct")
COMMIT_LONG_VALUE = {"--message", "--file", "--reuse-message", "--reedit-message", "--author",
                     "--date", "--fixup", "--squash", "--template", "--cleanup",
                     "--pathspec-from-file", "--trailer"}


def drop_heredocs(text):
    out, waiting = [], []
    for line in text.split("\n"):
        if waiting:
            if line.strip() == waiting[0]:
                waiting.pop(0)
            continue
        out.append(line)
        for m in re.finditer(r"(?<!<)<<(?!<)-?\s*(['\"]?)([A-Za-z_][A-Za-z0-9_]*)\1", line):
            waiting.append(m.group(2))
    return "\n".join(out)


def simple_commands(text):
    lexer = shlex.shlex(drop_heredocs(text), posix=True, punctuation_chars=SEPARATORS)
    lexer.whitespace = " \t\r"
    lexer.whitespace_split = True
    current = []
    for token in lexer:
        if token and all(c in SEPARATORS for c in token):
            if current:
                yield current
            current = []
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


def commit_takes_all(args):
    skip = False
    for a in args:
        if skip:
            skip = False
            continue
        if a == "--":
            break
        if a.startswith("--"):
            if a == "--all":
                return True
            if a in COMMIT_LONG_VALUE:
                skip = True
        elif a.startswith("-") and len(a) > 1:
            for k, ch in enumerate(a[1:]):
                if ch in COMMIT_SHORT_VALUE:
                    skip = k == len(a) - 2
                    break
                if ch == "a":
                    return True
    return False


def banned(sub, args):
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
        if not dry and commit_takes_all(args):
            return "коммитит все изменённые файлы дерева"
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


def first_banned(text, cwd, root=GUARD_ROOT, top_of=toplevel):
    here = cwd
    for words in simple_commands(text):
        i = 0
        while i < len(words) and (words[i] in WRAPPERS or re.match(r"^[A-Za-z_][A-Za-z0-9_]*=", words[i])):
            i += 1
        words = words[i:]
        if not words:
            continue
        if words[0] == "cd" and len(words) > 1:
            here = resolve(here, words[1])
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
        reason = banned(words[i], words[i + 1:])
        if reason:
            return "git " + " ".join(words[i:]), reason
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
]
CASES_ALLOWED = [
    "git add src/a.cpp", "git add -- AGENTS.md tools/x.py", "git add --pathspec-from-file=list",
    "git add -u src/a.cpp", "git add -A -n", "git add -A --dry-run",
    "git commit -m 'git add -A запрещён'", "git commit -m \"x\" -- a b", "git commit -q -m x",
    "git commit --amend -m x", "git commit -m a", "git commit -F msg.txt", "git commit -a --dry-run",
    "git stash list", "git stash show -p", "git reset --soft HEAD~1", "git reset -- file",
    "git clean -n", "git clean -nd", "git checkout -- src/a.cpp", "git restore src/a.cpp",
    "git checkout main", "git -C /o add -A", "cd /o && git add -A", "echo 'git add -A'",
    "grep -n \"git add -A\" AGENTS.md", "python3 - <<'EOF'\nprint('git add -A')\nEOF",
    "cat <<EOF\ngit add -A\nEOF", "git log --oneline -5", "git diff --stat",
    "git commit -m \"$(cat <<'EOF'\nтекст: git add -A\nEOF\n)\"", "ls -a", "git push origin main",
]


def selftest():
    fake_top = lambda folder: "/r" if folder.startswith("/r") else "/o" if folder.startswith("/o") else None
    fails = []
    for line, want in [(c, True) for c in CASES_BANNED] + [(c, False) for c in CASES_ALLOWED]:
        try:
            got = first_banned(line, "/r", "/r", fake_top) is not None
        except Exception as error:
            fails.append("%r: разбор упал — %s" % (line, error))
            continue
        if got != want:
            fails.append("%r: ждали %s" % (line, "отказ" if want else "пропуск"))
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
        return 1
    print("GIT_GUARD=PASS cases=%d hook=%s" % (len(CASES_BANNED) + len(CASES_ALLOWED), hook))
    return 0


def main():
    if "--selftest" in sys.argv:
        return selftest()
    try:
        event = json.load(sys.stdin)
        line = (event.get("tool_input") or {}).get("command") or ""
        hit = first_banned(line, event.get("cwd") or os.getcwd())
    except Exception:
        return 0
    if hit is None:
        return 0
    sys.stderr.write(
        "ОТКАЗ СТОРОЖА GIT (AGENTS.md, раздел 6): «%s» — %s. В папке работают несколько сессий "
        "сразу: называй файлы среза поимённо (`git add -- <файлы>`, `git commit -- <файлы>`). "
        "Нужна именно эта команда — её выполняет владелец сам.\n" % hit)
    return 2


if __name__ == "__main__":
    sys.exit(main())
