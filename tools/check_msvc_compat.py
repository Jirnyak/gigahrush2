#!/usr/bin/env python3
"""
Fast cross-platform MSVC 19.44 vs Apple Clang compatibility checker for GigaHrush 2.

Catches traps that pass on Apple Clang (-std=c++23 -Wall -Wextra -Werror)
but fail on Windows MSVC (/std:c++latest /W4 /WX /permissive-), and vice versa:
  1. CONSTEVAL_UNCOND_CALL: `consteval` functions with an unconditional top-level
     call to a non-constexpr function after a loop with `continue`/nested loop
     (causes MSVC error C3615 on every TU that includes the header, e.g.
     origin/main:src/game/room.h:231 `spawn_cond`).
  2. GCC_CLANG_EXT: unguarded `__attribute__`, `typeof`, `__typeof__`,
     `__extension__`, `__builtin_*`, `__PRETTY_FUNCTION__`, `__int128`,
     `__restrict__`, `#warning`, GNU case ranges `case A ... B:`.
  3. POSIX_UNGUARDED: unguarded POSIX headers (`<unistd.h>`, `<sys/mman.h>`,
     `<pthread.h>`, `<dlfcn.h>`, `<fcntl.h>`) or APIs (`ssize_t`, `fsync`,
     `strcasecmp`, `strncasecmp`, `setenv`, `unsetenv`, `localtime_r`,
     `gmtime_r`, `clock_gettime`, `strptime`) outside `#ifndef _WIN32`.
  4. MSVC_UNARY_MINUS_UNSIGNED: unary minus applied to an unsigned integer
     literal (MSVC error C4146 even without /WX).
  5. MSVC_M_PI: `M_PI` / `M_PI_2` / `M_PI_4` / `M_SQRT2` / `M_E` without
     `_USE_MATH_DEFINES`.
  6. MSVC_NO_UNIQUE_ADDRESS: `[[no_unique_address]]` without
     `[[msvc::no_unique_address]]` (silently ignored by MSVC, breaks sizeof).
  7. ALT_OPERATOR_TOKEN: C++ alternative operator tokens (`and`, `or`, `not`,
     `bitand`, `bitor`, `xor`, `not_eq`).
  8. HEADER_MISSING_STD_INCLUDE: `.h` headers relying on libc++ transitive
     includes for `<algorithm>`, `<cmath>`, `<cstring>`, `<cstdio>`, `<limits>`.
  9. UTF8_BOM: UTF-8 BOM at byte 0.

Usage:
    python tools/check_msvc_compat.py
    python tools/check_msvc_compat.py --git-ref origin/main
    python tools/check_msvc_compat.py --paths src/game/room.h
    python tools/check_msvc_compat.py --strict-consteval
"""
from __future__ import annotations

import argparse
import os
import pathlib
import re
import subprocess
import sys
import time
from dataclasses import dataclass
from typing import Iterable, List, Optional, Sequence, Tuple

CXX_EXTS = {".h", ".hpp", ".hh", ".hxx", ".cpp", ".cc", ".cxx", ".inl", ".ipp"}

# Fast single-pass comment + string literal stripper (preserves line count).
_COMMENT_OR_STR_RE = re.compile(
    r"//[^\n]*|/\*[\s\S]*?\*/|\"(?:\\[\s\S]|[^\"\\])*\"|'(?:\\[\s\S]|[^'\\])*'"
)

_PREPROC_RE = re.compile(r"^\s*#\s*(if|ifdef|ifndef|elif|else|endif)\b(.*)$")
_WIN_MACRO_RE = re.compile(r"\b(_WIN32|_MSC_VER)\b")
_POSIX_MACRO_RE = re.compile(r"\b(__GNUC__|__clang__|__APPLE__|__linux__|__unix__)\b")
_NOT_WIN_EXPR_RE = re.compile(r"!\s*defined\s*\(\s*(_WIN32|_MSC_VER)\s*\)")
_DEF_WIN_EXPR_RE = re.compile(r"(?<!\!)\bdefined\s*\(\s*(_WIN32|_MSC_VER)\s*\)")
_DEF_POSIX_EXPR_RE = re.compile(
    r"(?<!\!)\bdefined\s*\(\s*(__GNUC__|__clang__|__APPLE__|__linux__|__unix__)\s*\)"
)

_GCC_EXT_RE = re.compile(
    r"\b(__attribute__|__typeof__|typeof\s*\(|__extension__|__builtin_|__PRETTY_FUNCTION__|__int128|__restrict__)\b"
)
_CASE_RANGE_RE = re.compile(r"\bcase\s+[^:\n]+?\s+\.\.\.\s+[^:\n]+?:")
_HASH_WARNING_RE = re.compile(r"^\s*#\s*warning\b")
_POSIX_API_RE = re.compile(
    r"\b(ssize_t|fsync|strcasecmp|strncasecmp|setenv|unsetenv|localtime_r|gmtime_r|clock_gettime|strptime)\b"
)
_POSIX_HDR_RE = re.compile(
    r"^\s*#\s*include\s*<(unistd\.h|sys/mman\.h|pthread\.h|dlfcn\.h|fcntl\.h)>"
)
_M_PI_RE = re.compile(r"\b(M_PI|M_PI_2|M_PI_4|M_SQRT2|M_E)\b")
_UNARY_MINUS_U_RE = re.compile(
    r"(?:^|[=(,:?!&|^~+\-*/%<>{;\[]|\breturn\b|\bcase\b)\s*-\s*(?:0[xX][0-9a-fA-F]+|[0-9]+)(?:[uU][lL]{0,2}|[lL]{1,2}[uU])\b"
)
_ALT_TOK_RE = re.compile(r"\b(and|or|not|bitand|bitor|xor|not_eq)\b")
_NO_UNIQUE_ADDR_RE = re.compile(r"\[\[\s*no_unique_address\s*\]\]")

_CONSTEVAL_RE = re.compile(r"\bconsteval\b[^{;]*\{")
_INCLUDE_STD_RE = re.compile(r"^\s*#\s*include\s*<([^>]+)>", re.MULTILINE)
_USE_MATH_DEFINES_RE = re.compile(r"^\s*#\s*define\s+_USE_MATH_DEFINES\b", re.MULTILINE)

_STD_HEADER_RULES: Tuple[Tuple[str, re.Pattern[str]], ...] = (
    (
        "algorithm",
        re.compile(
            r"\bstd::(min|max|clamp|sort|stable_sort|fill|copy|find|lower_bound|upper_bound|unique|reverse|swap_ranges)\b"
        ),
    ),
    (
        "cmath",
        re.compile(
            r"\bstd::(sqrt|sin|cos|tan|atan2|asin|acos|floor|ceil|round|fabs|pow|exp|log|log2|fmod|isfinite|isnan|hypot)\b"
        ),
    ),
    (
        "cstring",
        re.compile(r"\bstd::(memcpy|memset|memcmp|memmove|strlen|strcmp|strncmp)\b"),
    ),
    (
        "cstdio",
        re.compile(r"\bstd::(snprintf|fprintf|printf|vsnprintf)\b"),
    ),
    ("limits", re.compile(r"\bstd::numeric_limits\b")),
)

# Quick byte-level prefilter for large generated files (> 64 KiB).
_LARGE_FILE_BYTES = 64 * 1024
_FAST_PREFILTER_BYTES = (
    b"consteval",
    b"__attribute__",
    b"__typeof__",
    b"typeof",
    b"__extension__",
    b"__builtin_",
    b"__PRETTY_FUNCTION__",
    b"__int128",
    b"__restrict__",
    b"#warning",
    b"ssize_t",
    b"fsync",
    b"strcasecmp",
    b"strncasecmp",
    b"setenv",
    b"localtime_r",
    b"gmtime_r",
    b"clock_gettime",
    b"strptime",
    b"unistd.h",
    b"sys/mman.h",
    b"pthread.h",
    b"dlfcn.h",
    b"fcntl.h",
    b"M_PI",
    b"M_SQRT2",
    b"no_unique_address",
)


@dataclass
class Finding:
    severity: str  # "ERROR" or "WARN"
    code: str
    path: str
    line: int
    message: str


def _strip_repl(m: re.Match[str]) -> str:
    s = m.group(0)
    nl = s.count("\n")
    return ("\n" * nl) if nl else " "


def strip_comments_and_strings(text: str) -> str:
    return _COMMENT_OR_STR_RE.sub(_strip_repl, text)


def compute_non_win_guards(raw_lines: Sequence[str]) -> List[bool]:
    """Track `#ifdef _WIN32` / `#if defined(_MSC_VER)` / `#elif defined(__GNUC__)`."""
    stack: List[Tuple[str, bool]] = []
    out: List[bool] = []
    for raw in raw_lines:
        m = _PREPROC_RE.match(raw)
        if m:
            kw, expr = m.group(1), m.group(2).strip()
            if kw == "ifdef":
                if _WIN_MACRO_RE.search(expr):
                    stack.append(("win", True))
                elif _POSIX_MACRO_RE.search(expr):
                    stack.append(("posix", True))
                else:
                    stack.append(("other", True))
            elif kw == "ifndef":
                if _WIN_MACRO_RE.search(expr):
                    stack.append(("win", False))
                else:
                    stack.append(("other", True))
            elif kw == "if":
                if _NOT_WIN_EXPR_RE.search(expr):
                    stack.append(("win", False))
                elif _DEF_WIN_EXPR_RE.search(expr):
                    stack.append(("win", True))
                elif _DEF_POSIX_EXPR_RE.search(expr):
                    stack.append(("posix", True))
                else:
                    stack.append(("other", True))
            elif kw == "elif":
                if stack:
                    if _DEF_POSIX_EXPR_RE.search(expr):
                        stack[-1] = ("posix", True)
                    elif _DEF_WIN_EXPR_RE.search(expr):
                        stack[-1] = ("win", True)
                    elif _NOT_WIN_EXPR_RE.search(expr):
                        stack[-1] = ("win", False)
                    elif stack[-1][0] == "win":
                        stack[-1] = ("win", not stack[-1][1])
                    else:
                        stack[-1] = ("other", True)
            elif kw == "else":
                if stack:
                    k, active = stack[-1]
                    if k in ("win", "posix"):
                        stack[-1] = (k, not active)
            elif kw == "endif":
                if stack:
                    stack.pop()
        non_win = any(
            (k == "win" and not active) or (k == "posix" and active)
            for k, active in stack
        )
        out.append(non_win)
    return out


def _match_delim(text: str, open_pos: int, open_ch: str, close_ch: str) -> int:
    depth = 0
    n = len(text)
    i = open_pos
    while i < n:
        ch = text[i]
        if ch == open_ch:
            depth += 1
        elif ch == close_ch:
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return n - 1


def _find_non_constexpr_decls(clean: str) -> set[str]:
    """Collect simple `void foo();` declarations (no constexpr/consteval) in the same file."""
    decls: set[str] = set()
    for m in re.finditer(
        r"(?:^|[;\n}])\s*(?:inline\s+)?void\s+([A-Za-z_][A-Za-z0-9_]*)\s*\(\s*(?:void)?\s*\)\s*;",
        clean,
    ):
        prefix_start = max(0, m.start() - 32)
        prefix = clean[prefix_start : m.start()]
        if "constexpr" not in prefix and "consteval" not in prefix:
            decls.add(m.group(1))
    return decls


def _split_top_level_stmts(body: str) -> List[Tuple[int, str, str]]:
    """
    Split a C++ compound statement into top-level statements.
    Returns list of (relative_offset, kind, text) where kind is one of:
      'loop', 'if', 'return', 'other'
    Handles `for (...) { ... }`, `for (...) stmt;`, `if (...) ...`.
    """
    stmts: List[Tuple[int, str, str]] = []
    n = len(body)
    i = 0
    while i < n:
        while i < n and body[i].isspace():
            i += 1
        if i >= n:
            break
        start = i
        if body[i] == "{":
            end = _match_delim(body, i, "{", "}")
            stmts.append((start, "block", body[start : end + 1]))
            i = end + 1
            continue

        # Check leading keyword
        kw_m = re.match(r"([A-Za-z_][A-Za-z0-9_]*)\b", body[i:])
        kw = kw_m.group(1) if kw_m else ""
        if kw in ("for", "while", "if", "switch"):
            p = i + len(kw)
            while p < n and body[p].isspace():
                p += 1
            if p < n and body[p] == "(":
                close_p = _match_delim(body, p, "(", ")")
                p = close_p + 1
                while p < n and body[p].isspace():
                    p += 1
                if p < n and body[p] == "{":
                    end = _match_delim(body, p, "{", "}")
                    i = end + 1
                else:
                    # Single-statement body (may itself be nested if/for)
                    semi = _find_stmt_end(body, p)
                    i = semi + 1
                # Attach optional `else` branch for `if`
                if kw == "if":
                    while True:
                        q = i
                        while q < n and body[q].isspace():
                            q += 1
                        if body[q : q + 4] == "else" and (
                            q + 4 >= n or not (body[q + 4].isalnum() or body[q + 4] == "_")
                        ):
                            q += 4
                            while q < n and body[q].isspace():
                                q += 1
                            if q < n and body[q] == "{":
                                i = _match_delim(body, q, "{", "}") + 1
                            else:
                                i = _find_stmt_end(body, q) + 1
                        else:
                            break
                kind = "loop" if kw in ("for", "while") else kw
                stmts.append((start, kind, body[start:i]))
                continue

        # Simple statement terminated by ';' at paren/brace depth 0
        semi = _find_stmt_end(body, i)
        txt = body[start : semi + 1].strip()
        kind = "return" if kw == "return" else "other"
        stmts.append((start, kind, txt))
        i = semi + 1
    return stmts


def _find_stmt_end(body: str, start: int) -> int:
    n = len(body)
    i = start
    pdepth = 0
    bdepth = 0
    while i < n:
        ch = body[i]
        if ch == "(":
            pdepth += 1
        elif ch == ")":
            pdepth = max(0, pdepth - 1)
        elif ch == "{":
            bdepth += 1
        elif ch == "}":
            if bdepth > 0:
                bdepth -= 1
                if bdepth == 0 and pdepth == 0:
                    return i
        elif ch == ";" and pdepth == 0 and bdepth == 0:
            return i
        i += 1
    return n - 1


def check_consteval_msvc_c3615(
    rel: str,
    clean: str,
    raw_lines: Sequence[str],
    strict_consteval: bool,
    findings: List[Finding],
) -> None:
    non_cx_decls = _find_non_constexpr_decls(clean)
    for m in _CONSTEVAL_RE.finditer(clean):
        fn_line = clean[: m.start()].count("\n") + 1
        if _is_exempt(raw_lines, fn_line):
            continue
        open_brace = m.end() - 1
        close_brace = _match_delim(clean, open_brace, "{", "}")
        body_start = open_brace + 1
        body = clean[body_start:close_brace]
        stmts = _split_top_level_stmts(body)

        saw_loop = False
        loop_had_complex_exit = False
        for rel_off, kind, txt in stmts:
            stmt_line = clean[: body_start + rel_off].count("\n") + 1
            if _is_exempt(raw_lines, stmt_line):
                continue
            if kind == "loop":
                saw_loop = True
                # Detect patterns that trigger MSVC 19.44 C3615 when followed by
                # an unconditional non-constexpr tail call:
                #   - `continue` inside loop (leaves return outside `if`), OR
                #   - nested `for` inside loop, OR
                #   - any call to a declared non-constexpr error function inside loop.
                # Note: a simple `while (*a && *a == *b)` string compare with a
                # direct `if (...) return ...;` still compiles on MSVC 19.44
                # (e.g. `container_row`), so that case is emitted as WARN unless
                # `--strict-consteval` is set.
                inner_for_loops = len(re.findall(r"\bfor\s*\(", txt))
                has_continue = bool(re.search(r"\bcontinue\s*;", txt))
                has_non_cx_inside = any(
                    re.search(rf"\b{re.escape(fn)}\s*\(", txt) for fn in non_cx_decls
                )
                if inner_for_loops >= 2 or has_continue or has_non_cx_inside:
                    loop_had_complex_exit = True
                continue

            if kind == "other":
                call_m = re.match(r"^([A-Za-z_][A-Za-z0-9_:]*)\s*\(", txt)
                if not call_m:
                    continue
                callee = call_m.group(1).split("::")[-1]
                is_error_trap = (
                    callee in non_cx_decls
                    or callee.startswith("no_such_")
                    or callee.endswith("_needs_body")
                    or callee.endswith("_row_missing")
                )
                if not is_error_trap:
                    continue
                if saw_loop and (loop_had_complex_exit or strict_consteval):
                    findings.append(
                        Finding(
                            severity="ERROR",
                            code="CONSTEVAL_UNCOND_CALL",
                            path=rel,
                            line=stmt_line,
                            message=(
                                f"unconditional call `{callee}()` after loop in `consteval` "
                                f"(line {fn_line}) triggers MSVC C3615; guard with "
                                f"`if (found == kSentinel) {callee}();`"
                            ),
                        )
                    )
                elif saw_loop:
                    findings.append(
                        Finding(
                            severity="WARN",
                            code="CONSTEVAL_TAIL_CALL",
                            path=rel,
                            line=stmt_line,
                            message=(
                                f"unconditional tail call `{callee}()` after loop in `consteval` "
                                f"(line {fn_line}) is fragile on MSVC (C3615 if loop gains "
                                f"`continue`/nested loop); prefer `if (found == ...) {callee}();`"
                            ),
                        )
                    )
                else:
                    findings.append(
                        Finding(
                            severity="ERROR",
                            code="CONSTEVAL_UNCOND_CALL",
                            path=rel,
                            line=stmt_line,
                            message=(
                                f"unconditional call `{callee}()` on entry path of `consteval` "
                                f"(line {fn_line}) triggers MSVC C3615"
                            ),
                        )
                    )


def _is_exempt(raw_lines: Sequence[str], line_no: int) -> bool:
    if 1 <= line_no <= len(raw_lines):
        raw = raw_lines[line_no - 1]
        return "msvc-check: allow" in raw or "giga-check: allow" in raw
    return False


def scan_text(
    rel: str,
    raw_bytes: bytes,
    strict_consteval: bool,
    findings: List[Finding],
) -> None:
    if raw_bytes.startswith(b"\xef\xbb\xbf"):
        findings.append(
            Finding(
                severity="ERROR",
                code="UTF8_BOM",
                path=rel,
                line=1,
                message="UTF-8 BOM at byte 0 (forbidden by repo source rules)",
            )
        )

    # Fast bypass for large generated data files (>64 KiB, non-headers) that
    # contain none of the tracked portability tokens.
    if (
        len(raw_bytes) > _LARGE_FILE_BYTES
        and not rel.endswith(".h")
        and not rel.endswith(".hpp")
        and not any(tok in raw_bytes for tok in _FAST_PREFILTER_BYTES)
    ):
        return

    text = raw_bytes.decode("utf-8", errors="replace")
    raw_lines = text.splitlines()
    clean = strip_comments_and_strings(text)
    clean_lines = clean.splitlines()
    non_win_guards = compute_non_win_guards(raw_lines)
    has_use_math_defines = bool(_USE_MATH_DEFINES_RE.search(text))

    for idx, line in enumerate(clean_lines):
        ln = idx + 1
        raw_line = raw_lines[idx] if idx < len(raw_lines) else ""
        if "msvc-check: allow" in raw_line or "giga-check: allow" in raw_line:
            continue
        non_win = non_win_guards[idx] if idx < len(non_win_guards) else False

        if not non_win:
            m = _GCC_EXT_RE.search(line)
            if m:
                findings.append(
                    Finding(
                        severity="ERROR",
                        code="GCC_CLANG_EXT",
                        path=rel,
                        line=ln,
                        message=(
                            f"unguarded GCC/Clang extension `{m.group(1)}` outside "
                            f"`#if defined(__GNUC__) || defined(__clang__)`"
                        ),
                    )
                )
            if _CASE_RANGE_RE.search(line):
                findings.append(
                    Finding(
                        severity="ERROR",
                        code="GCC_CLANG_EXT",
                        path=rel,
                        line=ln,
                        message="GNU case range `case A ... B:` is rejected by MSVC",
                    )
                )
            if _HASH_WARNING_RE.match(raw_line):
                findings.append(
                    Finding(
                        severity="ERROR",
                        code="GCC_CLANG_EXT",
                        path=rel,
                        line=ln,
                        message="unguarded `#warning` directive is non-standard on older MSVC",
                    )
                )
            pm = _POSIX_HDR_RE.match(raw_line)
            if pm:
                findings.append(
                    Finding(
                        severity="ERROR",
                        code="POSIX_UNGUARDED",
                        path=rel,
                        line=ln,
                        message=f"POSIX header `<{pm.group(1)}>` outside `#ifndef _WIN32`",
                    )
                )
            am = _POSIX_API_RE.search(line)
            if am:
                findings.append(
                    Finding(
                        severity="ERROR",
                        code="POSIX_UNGUARDED",
                        path=rel,
                        line=ln,
                        message=f"POSIX symbol `{am.group(1)}` outside `#ifndef _WIN32`",
                    )
                )

        if _NO_UNIQUE_ADDR_RE.search(line) and "msvc::no_unique_address" not in line:
            findings.append(
                Finding(
                    severity="ERROR",
                    code="MSVC_NO_UNIQUE_ADDRESS",
                    path=rel,
                    line=ln,
                    message=(
                        "`[[no_unique_address]]` is ignored by MSVC without "
                        "`[[msvc::no_unique_address]]` (breaks sizeof/GIGA_ROW_BYTES)"
                    ),
                )
            )

        if not has_use_math_defines:
            mm = _M_PI_RE.search(line)
            if mm:
                findings.append(
                    Finding(
                        severity="ERROR",
                        code="MSVC_M_PI",
                        path=rel,
                        line=ln,
                        message=(
                            f"`{mm.group(1)}` is undefined on MSVC without `_USE_MATH_DEFINES`; "
                            f"use `std::numbers` or `constexpr float`"
                        ),
                    )
                )

        um = _UNARY_MINUS_U_RE.search(line)
        if um:
            findings.append(
                Finding(
                    severity="ERROR",
                    code="MSVC_UNARY_MINUS_UNSIGNED",
                    path=rel,
                    line=ln,
                    message=(
                        f"unary minus on unsigned literal (`{um.group(0).strip()}`) "
                        f"triggers MSVC error C4146"
                    ),
                )
            )

        at = _ALT_TOK_RE.search(line)
        if at:
            findings.append(
                Finding(
                    severity="ERROR",
                    code="ALT_OPERATOR_TOKEN",
                    path=rel,
                    line=ln,
                    message=(
                        f"C++ alternative operator token `{at.group(1)}` "
                        f"(use `&&`/`||`/`!`/`&`/`|`/`^`/`!=` for MSVC portability)"
                    ),
                )
            )

    if "consteval" in clean:
        check_consteval_msvc_c3615(rel, clean, raw_lines, strict_consteval, findings)

    # Header self-containment: libc++ often transitively pulls <algorithm>/<cmath>/<cstring>.
    if rel.endswith(".h") or rel.endswith(".hpp"):
        incs = set(_INCLUDE_STD_RE.findall(text))
        for hdr, rx in _STD_HEADER_RULES:
            if hdr in incs:
                continue
            hm = rx.search(clean)
            if hm:
                ln = clean[: hm.start()].count("\n") + 1
                if not _is_exempt(raw_lines, ln):
                    findings.append(
                        Finding(
                            severity="ERROR",
                            code="HEADER_MISSING_STD_INCLUDE",
                            path=rel,
                            line=ln,
                            message=(
                                f"header uses `{hm.group(0)}` without `#include <{hdr}>` "
                                f"(MSVC STL transitive includes differ from libc++)"
                            ),
                        )
                    )


def iter_worktree_files(root: pathlib.Path, paths: Sequence[str]) -> Iterable[Tuple[str, bytes]]:
    for rel_str in paths:
        target = root / rel_str
        if not target.exists():
            continue
        if target.is_file():
            if target.suffix in CXX_EXTS:
                yield target.relative_to(root).as_posix(), target.read_bytes()
        else:
            for p in sorted(target.rglob("*")):
                if p.suffix in CXX_EXTS and p.is_file():
                    yield p.relative_to(root).as_posix(), p.read_bytes()


def iter_git_ref_files(
    root: pathlib.Path, git_ref: str, paths: Sequence[str]
) -> Iterable[Tuple[str, bytes]]:
    cmd = ["git", "-C", str(root), "ls-tree", "-r", "-l", git_ref, "--", *paths]
    out = subprocess.check_output(cmd).decode("utf-8", errors="replace")
    # Format: `<mode> <type> <object> <size>\t<path>`
    items: List[Tuple[str, str, int]] = []
    for line in out.splitlines():
        if "\t" not in line:
            continue
        meta, rel = line.split("\t", 1)
        rel = rel.strip()
        if pathlib.Path(rel).suffix not in CXX_EXTS:
            continue
        parts = meta.split()
        if len(parts) < 4:
            continue
        oid = parts[2]
        size = int(parts[3]) if parts[3].isdigit() else 0
        # Skip multi-megabyte generated mesh blobs (> 2 MiB) when streaming from git.
        if size > 2 * 1024 * 1024 and not rel.endswith(".h"):
            continue
        items.append((oid, rel, size))
    if not items:
        return
    # Batch in chunks of 64 objects via communicate() to avoid Windows pipe deadlock.
    chunk_size = 64
    for base in range(0, len(items), chunk_size):
        chunk = items[base : base + chunk_size]
        req = "".join(f"{oid}\n" for oid, _, _ in chunk).encode("utf-8")
        proc = subprocess.Popen(
            ["git", "-C", str(root), "cat-file", "--batch"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
        )
        stdout_bytes, _ = proc.communicate(req)
        pos = 0
        total = len(stdout_bytes)
        for _, rel, _ in chunk:
            nl = stdout_bytes.find(b"\n", pos)
            if nl < 0:
                break
            hdr = stdout_bytes[pos:nl].decode("utf-8", errors="replace").split()
            pos = nl + 1
            if len(hdr) < 3 or hdr[1] == "missing":
                continue
            sz = int(hdr[2])
            data = stdout_bytes[pos : pos + sz]
            pos += sz + 1  # trailing LF
            if pos > total + 1:
                break
            yield f"{git_ref}:{rel}", data


def main(argv: Optional[Sequence[str]] = None) -> int:
    ap = argparse.ArgumentParser(
        description="Fast MSVC vs Apple Clang C++23 compatibility checker."
    )
    ap.add_argument(
        "--root",
        default=str(pathlib.Path(__file__).resolve().parent.parent),
        help="Repository root directory (default: repo root)",
    )
    ap.add_argument(
        "--paths",
        nargs="+",
        default=["src", "tests"],
        help="Relative files or directories to scan (default: src tests)",
    )
    ap.add_argument(
        "--git-ref",
        default=None,
        help="Scan files at a git revision instead of working tree (e.g. origin/main)",
    )
    ap.add_argument(
        "--strict-consteval",
        action="store_true",
        help="Treat fragile consteval tail-calls (WARN) as ERROR",
    )
    ap.add_argument(
        "--show-warnings",
        action="store_true",
        help="Print WARN findings in addition to ERROR findings",
    )
    args = ap.parse_args(argv)

    t0 = time.perf_counter()
    root = pathlib.Path(args.root).resolve()
    findings: List[Finding] = []
    scanned = 0

    if args.git_ref:
        source_iter = iter_git_ref_files(root, args.git_ref, args.paths)
    else:
        source_iter = iter_worktree_files(root, args.paths)

    for rel, raw_bytes in source_iter:
        scanned += 1
        scan_text(rel, raw_bytes, args.strict_consteval, findings)

    elapsed_ms = (time.perf_counter() - t0) * 1000.0
    errors = [f for f in findings if f.severity == "ERROR"]
    warns = [f for f in findings if f.severity == "WARN"]

    for f in errors:
        print(f"[ERROR][{f.code}] {f.path}:{f.line}: {f.message}")
    if args.show_warnings:
        for f in warns:
            print(f"[WARN][{f.code}] {f.path}:{f.line}: {f.message}")

    target_desc = f"git:{args.git_ref}" if args.git_ref else "worktree"
    print(
        f"[msvc-compat] scanned {scanned} files ({target_desc}) in {elapsed_ms:.0f} ms: "
        f"{len(errors)} error(s), {len(warns)} warning(s)"
    )
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
