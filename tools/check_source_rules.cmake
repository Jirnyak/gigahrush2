# Mechanical enforcement of the AGENTS.md source rules that no compiler on this
# host can enforce.
#
# WHY THIS EXISTS
# ---------------
# AGENTS.md mandates no exceptions and no RTTI. On Clang/GCC the compiler enforces
# both (-fno-exceptions -fno-rtti). On MSVC only RTTI ports across (/GR-): the STL
# is unsupported under _HAS_EXCEPTIONS=0, so the Windows build compiles /EHsc and
# the no-throw rule degrades to code discipline. Consequence, before this check
# existed: add a `throw` and the Windows build stays green while the macOS build
# fails — the defect ships to the other host. See tools/win/README.md §1.
#
# This script closes that gap. It is a text gate, not a compiler, so it also
# covers the layering invariants a compiler would only catch as a link error much
# later.
#
# RUN IT
# ------
#   cmake -P tools/check_source_rules.cmake
#   cmake -DGIGA_ROOT=/path/to/repo -P tools/check_source_rules.cmake
#
# It is registered as the ctest `source_rules`, so `ctest` and
# `tools\win\build.bat` both run it. If `source_rules` is missing from your ctest
# listing, the add_test() wiring in CMakeLists.txt was lost — re-add it rather
# than assuming the rules are still enforced.
#
# ESCAPE HATCH
# ------------
# A line containing the literal `giga-check: allow` is skipped. Use it for a
# genuine false positive (a banned word inside a string literal or a /* */ block)
# and say why on the same line. It is greppable on purpose: `rg "giga-check"`
# lists every exemption in the tree.
#
# KNOWN LIMITS (honest, not hidden)
# ---------------------------------
# `//` comments are stripped and lines opening with `*` are skipped, so ordinary
# doc comments are safe. Full /* */ state is NOT tracked, and string literals are
# not parsed. A banned token inside a block comment or a string will be flagged;
# that is a deliberate false-positive-over-false-negative choice. Use the escape
# hatch.
#
# The line is truncated at the first `//`, EXCEPT a `//` immediately preceded by
# `:` — that is a URI scheme separator, not a comment.
#
# That exception closed this file's one named FALSE NEGATIVE on 2026-08-12.
# Previously `const char* u = "http://x"; throw y;` hid its `throw`, because the
# line was cut inside the string literal. It was recorded as latent (no line in the
# tree carried a banned token after a `://`) and it was doubly unreachable, since
# the scan did not read past a file's first bracket at all. Repairing the scan made
# the hole live, so it was closed in the same commit; the truncation itself stays,
# because without it every doc comment naming `throw` or `catch` would fire.
#
# Still NOT handled, and named so the next reader knows the boundary: a `//` inside
# a string literal that is not part of a URI (`"a//b"`). Closing that needs a real
# string-literal parser, and the bias of this file — false positive over false
# negative — makes it a poor trade.

cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED GIGA_ROOT)
    get_filename_component(GIGA_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
else()
    get_filename_component(GIGA_ROOT "${GIGA_ROOT}" ABSOLUTE)
endif()

set(GIGA_FAILURES "")
set(GIGA_FILES_SCANNED 0)

# Emulated word boundary: the line is padded with one space on each side, then a
# token is bracketed by a non-identifier character. This is what keeps
# `try_emplace`, `entry`, `geometry` and `TryGet` from tripping the `try` rule.
set(GIGA_TOKEN_LHS "[^A-Za-z0-9_]")
set(GIGA_TOKEN_RHS "[^A-Za-z0-9_]")

# Read a file into a real list of lines, safely.
#
# file(STRINGS) is unusable here and the reason is worth writing down: it extracts
# printable-ASCII runs, so a non-ASCII byte ends the current "string" and starts a
# new element. src/game/item_table.cpp carries 6608 UTF-8 Cyrillic lead bytes, so
# one source line arrived as several list elements and every line number after it
# drifted — measured, data/items.csv reported 2465 rows instead of 446. Separately,
# `;` is CMake's list separator, so a line containing one would split as well.
# All three hazards are neutralised here.
#
# THE THIRD ONE COST THIS GATE ITS ENTIRE REACH, 2026-07-28 to 2026-08-12.
# CMake's list expansion does not split on a `;` that sits inside square brackets —
# `[` opens a protected span and the split stops there, permanently, because C++
# never closes it in a balanced way. Measured on this host:
#
#     string(REPLACE "\n" ";" v "a\nb\nc\nd")          -> list length 4
#     string(REPLACE "\n" ";" v "a\nb [0, size)\nc\nd") -> list length 2
#
# So every file was scanned only as far as its FIRST bracket, and in C++ that is a
# lambda, a subscript, an attribute or a `[0, n)` in a header comment — i.e. line 1
# or 2. src/core/wrap.h yielded 2 "lines" for 56. Verified by mutation on the day it
# was found: a `throw` planted at wrap.h line 1 or 2 was caught, the SAME `throw` at
# line 3, 5, 10, 20, 40, 60 or appended at EOF was not, in src/sim/physics.cpp,
# src/core/wrap.h and tests/suite_speech.inl alike. Rules 1-5 and 7 were therefore
# blind over essentially the whole tree — the no-exceptions rule that MSVC cannot
# enforce and that this file exists to enforce included.
#
# This is the failure mode the .inl hole comment below already names — "a check that
# silently sees nothing" — arriving a second time through a different door, and it is
# why files_scanned alone was never enough to trust: 245 files were opened, and
# almost none of them were read past their first bracket.
#
# The brackets are put back line by line in _giga_scan, so every rule still matches
# against the exact source text and a future rule may contain a literal bracket.
macro(_giga_split_lines _raw_var _out)
    set(_giga_raw "${${_raw_var}}")
    string(REPLACE ";" "@GIGA_SEMI@" _giga_raw "${_giga_raw}")
    string(REPLACE "[" "@GIGA_LB@" _giga_raw "${_giga_raw}")
    string(REPLACE "]" "@GIGA_RB@" _giga_raw "${_giga_raw}")
    string(REPLACE "\r" "" _giga_raw "${_giga_raw}")
    # Each line is terminated with a marker BEFORE the separator, so that a blank
    # source line becomes the one-character element `@GIGA_EOL@` rather than the
    # empty string. `foreach(x IN LISTS l)` silently drops empty elements, so blank
    # lines used to vanish and every reported line number after the first blank line
    # was too low — the second, quieter half of the bracket defect above, and the
    # reason a finding could name a line that holds nothing. A trailing newline still
    # produces one empty tail element, which is dropped, so no phantom final line.
    string(REPLACE "\n" "@GIGA_EOL@;" _giga_raw "${_giga_raw}")
    set(${_out} "${_giga_raw}")
endmacro()

macro(_giga_read_lines _path _out)
    file(READ "${_path}" _giga_file_raw)
    _giga_split_lines(_giga_file_raw ${_out})
endmacro()

# Undo _giga_read_lines' neutralisation for one line, in place. Split first, restore
# second: the placeholders exist only to survive CMake's list parsing, and every rule
# below is written against real source text.
macro(_giga_restore_line _var)
    string(REPLACE "@GIGA_EOL@" "" ${_var} "${${_var}}")
    string(REPLACE "@GIGA_SEMI@" ";" ${_var} "${${_var}}")
    string(REPLACE "@GIGA_LB@" "[" ${_var} "${${_var}}")
    string(REPLACE "@GIGA_RB@" "]" ${_var} "${${_var}}")
endmacro()

# _giga_scan(<file-list-var> <regex> <message>)
macro(_giga_scan _list_var _regex _message)
    foreach(_file IN LISTS ${_list_var})
        file(READ "${_file}" _preRaw)
        if(NOT " ${_preRaw} " MATCHES "${_regex}")
            continue()
        endif()
        _giga_split_lines(_preRaw _lines)
        set(_lineno 0)
        foreach(_raw IN LISTS _lines)
            math(EXPR _lineno "${_lineno} + 1")
            _giga_restore_line(_raw)

            # Skip explicit exemptions.
            string(FIND "${_raw}" "giga-check: allow" _exempt)
            if(_exempt GREATER_EQUAL 0)
                continue()
            endif()

            # Skip continuation lines of a doc block ( * ... ).
            string(STRIP "${_raw}" _stripped)
            if(_stripped MATCHES "^\\*")
                continue()
            endif()

            # Drop a trailing // comment.
            #
            # `://` is NOT a comment, and until 2026-08-12 this truncated on it
            # anyway. That was the file's one named FALSE NEGATIVE (see the header):
            # `const char* u = "http://x"; throw y;` hid its `throw`, because the
            # line was cut at the `//` inside the string literal. It was recorded as
            # latent — no line in the tree had a banned token after a `://` — and it
            # was ALSO unreachable in practice, since the scan never read past a
            # file's first bracket at all. Repairing the scan made this hole live, so
            # it is closed in the same breath.
            #
            # The rule is narrow ON PURPOSE: only a `//` immediately preceded by `:`
            # is skipped over, because that is a URI scheme separator and nothing
            # else in C++ spells it. A general string-literal parser would be the
            # thorough fix and is not worth it here — the bias of this file is
            # false-positive over false-negative (a banned token inside a comment or
            # a string IS flagged, and the escape hatch is the answer), so the only
            # hole worth closing is the one that hides a token, not one that shows an
            # extra. Truncation itself must stay: without it every doc comment in the
            # tree naming `throw` or `catch` would fire.
            set(_cut -1)
            set(_scan "${_raw}")
            set(_base 0)
            while(TRUE)
                string(FIND "${_scan}" "//" _rel)
                if(_rel LESS 0)
                    break()
                endif()
                math(EXPR _abs "${_base} + ${_rel}")
                set(_isUri FALSE)
                if(_abs GREATER 0)
                    math(EXPR _prevAt "${_abs} - 1")
                    string(SUBSTRING "${_raw}" ${_prevAt} 1 _prev)
                    if(_prev STREQUAL ":")
                        set(_isUri TRUE)
                    endif()
                endif()
                if(NOT _isUri)
                    set(_cut ${_abs})
                    break()
                endif()
                math(EXPR _base "${_abs} + 2")
                string(LENGTH "${_raw}" _rawLen)
                if(_base GREATER_EQUAL _rawLen)
                    break()
                endif()
                math(EXPR _restLen "${_rawLen} - ${_base}")
                string(SUBSTRING "${_raw}" ${_base} ${_restLen} _scan)
            endwhile()
            if(_cut EQUAL 0)
                continue()
            elseif(_cut GREATER 0)
                string(SUBSTRING "${_raw}" 0 ${_cut} _raw)
            endif()

            if(" ${_raw} " MATCHES "${_regex}")
                file(RELATIVE_PATH _rel "${GIGA_ROOT}" "${_file}")
                # A `;` inside the message would be read as a list separator and
                # split one finding across two output lines. Neutralise it here so
                # future messages cannot reintroduce the bug.
                string(REPLACE ";" "," _safe_message "${_message}")
                list(APPEND GIGA_FAILURES "${_rel}:${_lineno}: ${_safe_message}")
            endif()
        endforeach()
    endforeach()
endmacro()

# ---- File sets -------------------------------------------------------------
# EXTENSIONS: .cpp, .h AND .inl. The .inl arrived late and was the biggest hole
# this gate ever had. tests/*.inl is not a marginal file type here — it is where
# the bulk of the test code lives: measured 2026-07-29, 18 files, ~530 KB, 10468
# lines, every one of them compiled into game_test via #include and NONE of them
# scanned. Every rule below was bypassed there, including the no-exceptions rule
# that MSVC cannot enforce, which is the whole reason this script exists. So the
# rule for the file sets is: match by C++ *translation content*, not by the
# habitual extension pair. A new extension (.ipp, .hpp, .tcc) belongs in every
# glob here on the day it lands, not after the next audit finds it.
#
# giga_core: the headless, dependency-free simulation substrate.
file(GLOB_RECURSE GIGA_CORE_FILES
    "${GIGA_ROOT}/src/world/*.cpp" "${GIGA_ROOT}/src/world/*.h" "${GIGA_ROOT}/src/world/*.inl"
    "${GIGA_ROOT}/src/sim/*.cpp"   "${GIGA_ROOT}/src/sim/*.h"   "${GIGA_ROOT}/src/sim/*.inl"
    "${GIGA_ROOT}/src/ecs/*.cpp"   "${GIGA_ROOT}/src/ecs/*.h"   "${GIGA_ROOT}/src/ecs/*.inl"
    "${GIGA_ROOT}/src/core/*.cpp"  "${GIGA_ROOT}/src/core/*.h"  "${GIGA_ROOT}/src/core/*.inl")

# giga_game: the game layer. Links core, must stay headless-testable.
file(GLOB_RECURSE GIGA_GAME_FILES
    "${GIGA_ROOT}/src/game/*.cpp" "${GIGA_ROOT}/src/game/*.h"
    "${GIGA_ROOT}/src/game/*.inl")

file(GLOB_RECURSE GIGA_ALL_FILES
    "${GIGA_ROOT}/src/*.cpp" "${GIGA_ROOT}/src/*.h" "${GIGA_ROOT}/src/*.inl"
    "${GIGA_ROOT}/tests/*.cpp" "${GIGA_ROOT}/tests/*.h" "${GIGA_ROOT}/tests/*.inl")

list(LENGTH GIGA_ALL_FILES GIGA_FILES_SCANNED)
if(GIGA_FILES_SCANNED EQUAL 0)
    message(FATAL_ERROR
        "check_source_rules: scanned 0 files under ${GIGA_ROOT}/src. "
        "Wrong GIGA_ROOT, or the layout moved — a check that silently sees "
        "nothing is worse than no check.")
endif()

# ---- Guard: no C++ file may sit outside the scanned set --------------------
# The .inl hole was silent for as long as it existed: nothing here objected to
# 18 files of unscanned C++, because the gate only ever knew about the two
# extensions somebody typed in 2026-07-28. Fixing the instance (.inl above) does
# not fix the class, so this fails the check the moment a C++ file with any other
# conventional extension appears under src/ or tests/ and is therefore invisible
# to a rule that ought to see it.
#
# THREE file sets need guarding, not one. GIGA_ALL_FILES drives rules 1-3 and 6;
# GIGA_CORE_FILES and GIGA_GAME_FILES drive the layering rules 4 and 5. Guarding
# only GIGA_ALL_FILES rebuilds the same hole one level down: add `.ipp` to
# GIGA_ALL_FILES alone and the guard goes quiet while the layering rules stay
# blind to every `.ipp` under src/world and src/game. So each of the three sets
# is cross-checked separately, and the finding names the set that is blind.
#
# The extension list is POSITIVE and lives here ONCE — only C++-shaped
# extensions — so adding docs, CSVs or scripts under tests/ cannot trip it, and
# there is no second copy of the list to forget. Copy-pasted extension lists are
# what produced the .inl hole; one list plus a loop is the fix for the class.
#
# Do NOT add upper-case spellings (.H, .CPP). Measured 2026-07-29 on this
# Windows host: cmsys::Glob is case-INSENSITIVE here, so `*.h` already matches
# `UPPER.H`, and adding `*.H` would match the same file twice — doubling
# files_scanned and scanning every line twice. Whether the macOS host globs
# case-sensitively was NOT measured; if it does, a `Foo.H` there is invisible to
# both the scan and this guard. No such file exists in the tree today.
#
# Measured 2026-07-29, src/ and tests/ contain exactly three extensions —
# .cpp, .h, .inl — and all three are globbed above, so this guard is silent
# today by construction. When it does fire, the fix is one glob pattern in the
# File sets block above, never deleting the guard.
set(GIGA_CXX_EXTS cpp cc cxx c++ h hpp hh hxx inl ipp tcc ixx cppm)

# _giga_cxx_candidates(<out-var> <dir>...)
# Every C++-shaped file under the given repo-relative dirs, recursively.
macro(_giga_cxx_candidates _out)
    set(_giga_pats "")
    foreach(_giga_dir IN ITEMS ${ARGN})
        foreach(_giga_ext IN LISTS GIGA_CXX_EXTS)
            list(APPEND _giga_pats "${GIGA_ROOT}/${_giga_dir}/*.${_giga_ext}")
        endforeach()
    endforeach()
    file(GLOB_RECURSE ${_out} ${_giga_pats})
endmacro()

# _giga_require_covered(<candidates-var> <scanned-var> <set-name> <what-it-drives>)
macro(_giga_require_covered _cands _scanned _set_name _what)
    foreach(_cand IN LISTS ${_cands})
        list(FIND ${_scanned} "${_cand}" _in_scan)
        if(_in_scan LESS 0)
            file(RELATIVE_PATH _rel "${GIGA_ROOT}" "${_cand}")
            list(APPEND GIGA_FAILURES
                "${_rel}:1: this C++ file is invisible to ${_set_name} (${_what}) — its extension is missing from that glob in the File sets block of tools/check_source_rules.cmake. That is how tests/*.inl bypassed every rule (throw, catch, try, dynamic_cast, typeid, GLM/Eigen, BOM) for its entire life. Add the extension to EVERY glob in that block plus GIGA_CXX_EXTS, then re-run.")
        endif()
    endforeach()
endmacro()

_giga_cxx_candidates(GIGA_TU_CANDIDATES src tests)
_giga_require_covered(GIGA_TU_CANDIDATES GIGA_ALL_FILES "GIGA_ALL_FILES"
    "the no-exceptions, no-RTTI, GLM/Eigen and BOM rules")

_giga_cxx_candidates(GIGA_CORE_CANDIDATES src/world src/sim src/ecs src/core)
_giga_require_covered(GIGA_CORE_CANDIDATES GIGA_CORE_FILES "GIGA_CORE_FILES"
    "the giga_core no-platform-header rule")

_giga_cxx_candidates(GIGA_GAME_CANDIDATES src/game)
_giga_require_covered(GIGA_GAME_CANDIDATES GIGA_GAME_FILES "GIGA_GAME_FILES"
    "the giga_game headless rule")

# Единый быстрый индекс кандидатов по GIGA_ALL_FILES (один file(READ) на файл
# + C++ string(FIND)), чтобы тяжёлые генерируемые файлы вроде mesh_pack_data.cpp
# не проходили через _giga_read_lines и десятки regex'ов впустую.
set(_cand_throw "")
set(_cand_catch "")
set(_cand_try "")
set(_cand_dyncast "")
set(_cand_typeid "")
set(_cand_glm "")
set(_cand_eigen "")
set(_cand_core_plat "")
set(_cand_game_plat "")
set(_cand_floor_macro "")
set(_cand_dead_room "")
set(_cand_dead_nav "")
set(_cand_dead_perk "")
set(_cand_wrap_delta "")
set(_cand_mobkind "")
set(_cand_actions "")
set(_cand_satiate "")
set(_cand_act_window "")
set(_cand_bubble "")

string(LENGTH "${GIGA_ROOT}/" _giga_root_pfx_len)
foreach(_f IN LISTS GIGA_ALL_FILES)
    file(READ "${_f}" _raw)
    string(SUBSTRING "${_f}" ${_giga_root_pfx_len} -1 _frel)

    string(FIND "${_raw}" "throw" _p)
    if(_p GREATER_EQUAL 0)
        list(APPEND _cand_throw "${_f}")
    endif()
    string(FIND "${_raw}" "catch" _p)
    if(_p GREATER_EQUAL 0)
        list(APPEND _cand_catch "${_f}")
    endif()
    string(FIND "${_raw}" "try" _p)
    if(_p GREATER_EQUAL 0 AND " ${_raw} " MATCHES "${GIGA_TOKEN_LHS}try${GIGA_TOKEN_RHS}")
        list(APPEND _cand_try "${_f}")
    endif()
    string(FIND "${_raw}" "dynamic_cast" _p)
    if(_p GREATER_EQUAL 0)
        list(APPEND _cand_dyncast "${_f}")
    endif()
    string(FIND "${_raw}" "typeid" _p)
    if(_p GREATER_EQUAL 0)
        list(APPEND _cand_typeid "${_f}")
    endif()
    string(FIND "${_raw}" "glm/" _p)
    if(_p GREATER_EQUAL 0)
        list(APPEND _cand_glm "${_f}")
    endif()
    string(FIND "${_raw}" "Eigen/" _p)
    if(_p GREATER_EQUAL 0)
        list(APPEND _cand_eigen "${_f}")
    endif()
    string(FIND "${_raw}" "GIGA_FLOOR_" _p)
    if(_p GREATER_EQUAL 0)
        list(APPEND _cand_floor_macro "${_f}")
    endif()

    string(FIND "${_raw}" "floor_room_" _p1)
    string(FIND "${_raw}" "RoomBit" _p2)
    string(FIND "${_raw}" "bake_room_zones" _p3)
    if(_p1 GREATER_EQUAL 0 OR _p2 GREATER_EQUAL 0 OR _p3 GREATER_EQUAL 0)
        list(APPEND _cand_dead_room "${_f}")
    endif()

    string(FIND "${_raw}" "CoarseGraph" _p1)
    string(FIND "${_raw}" "FineNav" _p2)
    string(FIND "${_raw}" "bake_coarse" _p3)
    string(FIND "${_raw}" "bake_fine" _p4)
    string(FIND "${_raw}" "bake_nearest" _p5)
    string(FIND "${_raw}" "route_step" _p6)
    string(FIND "${_raw}" "coarse_next" _p7)
    if(_p1 GREATER_EQUAL 0 OR _p2 GREATER_EQUAL 0 OR _p3 GREATER_EQUAL 0 OR
       _p4 GREATER_EQUAL 0 OR _p5 GREATER_EQUAL 0 OR _p6 GREATER_EQUAL 0 OR
       _p7 GREATER_EQUAL 0)
        list(APPEND _cand_dead_nav "${_f}")
    endif()

    string(FIND "${_raw}" "kAttrSlots" _p1)
    string(FIND "${_raw}" "attrs" _p2)
    string(FIND "${_raw}" "attr_" _p3)
    if(_p1 GREATER_EQUAL 0 OR _p2 GREATER_EQUAL 0 OR _p3 GREATER_EQUAL 0)
        if(_raw MATCHES "(^|[^A-Za-z0-9_`])(kAttrSlots([^A-Za-z0-9_`]|$)|attrs[ \t]*\\(|attr_([^A-Za-z0-9_`]|$))")
            list(APPEND _cand_dead_perk "${_f}")
        endif()
    endif()

    if(_frel MATCHES "^src/")
        string(FIND "${_raw}" "wrap_delta" _p)
        if(_p GREATER_EQUAL 0)
            list(APPEND _cand_wrap_delta "${_f}")
        endif()
        string(FIND "${_raw}" "MobKind::" _p)
        if(_p GREATER_EQUAL 0)
            list(APPEND _cand_mobkind "${_f}")
        endif()
        string(FIND "${_raw}" "shotAction" _p1)
        string(FIND "${_raw}" "\"--action\"" _p2)
        if(_p1 GREATER_EQUAL 0 OR _p2 GREATER_EQUAL 0)
            list(APPEND _cand_actions "${_f}")
        endif()

        if(_frel MATCHES "^src/(app|render)/.*\\.(cpp|h)$")
            string(FIND "${_raw}" "relieve_needs" _p1)
            string(FIND "${_raw}" "effect_land" _p2)
            string(FIND "${_raw}" "needs_satisfy" _p3)
            if(_p1 GREATER_EQUAL 0 OR _p2 GREATER_EQUAL 0 OR _p3 GREATER_EQUAL 0)
                list(APPEND _cand_satiate "${_frel}")
            endif()
        endif()

        if(NOT _frel STREQUAL "src/game/action.h" AND _frel MATCHES "\\.(cpp|h)$")
            string(FIND "${_raw}" "startTick" _p1)
            string(FIND "${_raw}" "durTicks" _p2)
            string(FIND "${_raw}" "applyTicks" _p3)
            string(FIND "${_raw}" "ActWindow" _p4)
            if(_p1 GREATER_EQUAL 0 OR _p2 GREATER_EQUAL 0 OR _p3 GREATER_EQUAL 0 OR _p4 GREATER_EQUAL 0)
                list(APPEND _cand_act_window "${_frel}")
            endif()
        endif()

        if(_frel MATCHES "^src/(sim|game)/" AND
           NOT _frel STREQUAL "src/sim/presence.h" AND
           NOT _frel STREQUAL "src/sim/presence.cpp")
            string(FIND "${_raw}" "Player" _p1)
            string(FIND "${_raw}" "player" _p2)
            string(FIND "${_raw}" "Radius" _p3)
            string(FIND "${_raw}" "radius" _p4)
            string(FIND "${_raw}" "camPos" _p5)
            string(FIND "${_raw}" "cam_pos" _p6)
            if(_p1 GREATER_EQUAL 0 OR _p2 GREATER_EQUAL 0 OR _p3 GREATER_EQUAL 0 OR
               _p4 GREATER_EQUAL 0 OR _p5 GREATER_EQUAL 0 OR _p6 GREATER_EQUAL 0)
                list(APPEND _cand_bubble "${_f}")
            endif()
        endif()

        set(_is_core FALSE)
        set(_is_game FALSE)
        if(_frel MATCHES "^src/(world|sim|ecs|core)/")
            set(_is_core TRUE)
        elseif(_frel MATCHES "^src/game/")
            set(_is_game TRUE)
        endif()
        if(_is_core OR _is_game)
            string(FIND "${_raw}" "SDL" _p1)
            string(FIND "${_raw}" "vulkan/" _p2)
            string(FIND "${_raw}" "imgui" _p3)
            string(FIND "${_raw}" "GLFW/" _p4)
            if(_p1 GREATER_EQUAL 0 OR _p2 GREATER_EQUAL 0 OR _p3 GREATER_EQUAL 0 OR _p4 GREATER_EQUAL 0)
                if(_is_core)
                    list(APPEND _cand_core_plat "${_f}")
                else()
                    list(APPEND _cand_game_plat "${_f}")
                endif()
            endif()
        endif()
    endif()
endforeach()

# ---- Rule 1: no exceptions (the one MSVC cannot enforce) --------------------
_giga_scan(_cand_throw "${GIGA_TOKEN_LHS}throw${GIGA_TOKEN_RHS}"
    "`throw` is banned (AGENTS.md: No exceptions). MSVC compiles /EHsc and will NOT catch this — the macOS build would. Return a status or assert instead.")
_giga_scan(_cand_catch "${GIGA_TOKEN_LHS}catch${GIGA_TOKEN_RHS}"
    "`catch` is banned (AGENTS.md: No exceptions). The tree is built -fno-exceptions on Clang/GCC.")
_giga_scan(_cand_try "${GIGA_TOKEN_LHS}try${GIGA_TOKEN_RHS}"
    "`try` block is banned (AGENTS.md: No exceptions). Note `try_emplace`/`try_lock` are fine and do not match this rule.")

# ---- Rule 2: no RTTI -------------------------------------------------------
_giga_scan(_cand_dyncast "${GIGA_TOKEN_LHS}dynamic_cast${GIGA_TOKEN_RHS}"
    "`dynamic_cast` is banned (AGENTS.md: No RTTI). Use the type_tag<T>() pattern in src/world/field.h.")
_giga_scan(_cand_typeid "${GIGA_TOKEN_LHS}typeid${GIGA_TOKEN_RHS}"
    "`typeid` is banned (AGENTS.md: No RTTI). Use the type_tag<T>() pattern in src/world/field.h.")

# ---- Rule 3: core ships its own math --------------------------------------
_giga_scan(_cand_glm "include[ \t]*[<\"]glm/"
    "GLM is banned. giga_core ships its own math in src/core/math.h (AGENTS.md: Core stays dependency-free).")
_giga_scan(_cand_eigen "include[ \t]*[<\"]Eigen/"
    "Eigen is banned. giga_core ships its own math in src/core/math.h (AGENTS.md: Core stays dependency-free).")

# ---- Rule 4: giga_core must not see the platform --------------------------
_giga_scan(_cand_core_plat "include[ \t]*[<\"](SDL3?/|vulkan/|imgui|GLFW/)"
    "giga_core (src/world, src/sim, src/ecs, src/core) must not include SDL, Vulkan, ImGui or GLFW — that is what keeps the sim headless-testable and embeddable (AGENTS.md: Core stays dependency-free).")

# ---- Rule 5: giga_game must stay headless --------------------------------
_giga_scan(_cand_game_plat "include[ \t]*[<\"](SDL3?/|vulkan/|imgui|GLFW/)"
    "src/game (giga_game) must not include platform headers — the society sim has to run without a GPU via game_test (AGENTS.md: Gameplay macro-systems live in giga_game).")

# ---- Rule 6: no UTF-8 BOM --------------------------------------------------
# /utf-8 became load-bearing the moment the content tables landed: measured
# 2026-07-28, src/game/item_table.cpp carries 6608 UTF-8 Cyrillic lead bytes and
# mob_table.cpp 644, across 47 files with non-ASCII content. With the source
# charset pinned by /utf-8 a BOM buys nothing, and it breaks glslc and any tool
# expecting a bare prefix. Same measurement found 82 source files with 0 invalid
# UTF-8 sequences and 0 BOMs — this rule is what keeps that true.
file(GLOB_RECURSE GIGA_BOM_FILES
    "${GIGA_ROOT}/src/*.cpp" "${GIGA_ROOT}/src/*.h" "${GIGA_ROOT}/src/*.inl"
    "${GIGA_ROOT}/tests/*.cpp" "${GIGA_ROOT}/tests/*.h" "${GIGA_ROOT}/tests/*.inl"
    "${GIGA_ROOT}/shaders/*.vert" "${GIGA_ROOT}/shaders/*.frag"
    "${GIGA_ROOT}/shaders/*.comp" "${GIGA_ROOT}/shaders/*.glsl")
foreach(_file IN LISTS GIGA_BOM_FILES)
    file(READ "${_file}" _head LIMIT 3 HEX)
    if(_head STREQUAL "efbbbf")
        file(RELATIVE_PATH _rel "${GIGA_ROOT}" "${_file}")
        list(APPEND GIGA_FAILURES
            "${_rel}:1: UTF-8 BOM. Save as UTF-8 without BOM — /utf-8 already pins the source charset, see tools/win/README.md section 4.")
    endif()
endforeach()

# ---- Rule 7: generated content tables must match their CSV -----------------
# src/game/item_table.cpp and mob_table.cpp are GENERATED from data/*.csv by
# tools/gen_*_table.py. The compiler cannot see CSV drift: edit a CSV, forget to
# re-run the generator, and the build stays green on a table that no longer
# matches the data. `mob_table.h` carries a static_assert against a literal 69,
# which guards a hand-edit of the generated file but says nothing about the CSV.
# This rule closes that: CSV data rows must equal the count the header declares.
#
# Assumes one row per line (no quoted embedded newlines). That holds today —
# items.csv is 447 lines for 446 items — and if it ever stops holding, this check
# reports a mismatch, which is the outcome you want: someone looks.
#
# _giga_csv_vs_header(<csv> <header> <count-regex> <label>)
macro(_giga_csv_vs_header _csv _header _regex _label)
    if(EXISTS "${GIGA_ROOT}/${_csv}" AND EXISTS "${GIGA_ROOT}/${_header}")
        _giga_read_lines("${GIGA_ROOT}/${_csv}" _csv_lines)
        set(_rows 0)
        foreach(_l IN LISTS _csv_lines)
            _giga_restore_line(_l)
            string(STRIP "${_l}" _ls)
            if(NOT _ls STREQUAL "")
                math(EXPR _rows "${_rows} + 1")
            endif()
        endforeach()
        math(EXPR _rows "${_rows} - 1")   # drop the CSV header row

        file(READ "${GIGA_ROOT}/${_header}" _hdr)
        if(_hdr MATCHES "${_regex}")
            set(_declared "${CMAKE_MATCH_1}")
            if(NOT _declared EQUAL _rows)
                list(APPEND GIGA_FAILURES
                    "${_header}:1: ${_label} count drift — ${_csv} has ${_rows} data rows but the generated header declares ${_declared}. Re-run the generator in tools/ and commit the regenerated table. Never hand-edit the generated .cpp.")
            endif()
        else()
            list(APPEND GIGA_FAILURES
                "${_header}:1: ${_label} count declaration not found — the generator's output shape changed, so this drift check is now blind. Fix the regex in tools/check_source_rules.cmake rather than deleting the rule.")
        endif()
    endif()
endmacro()

_giga_csv_vs_header("data/items.csv" "src/game/item_count.h"
    "kItemCount[ \t]*=[ \t]*([0-9]+)" "item")
_giga_csv_vs_header("data/mobs.csv" "src/game/mob_kind.h"
    "kMobKindCount[ \t]*=[ \t]*([0-9]+)" "mob kind")
_giga_csv_vs_header("data/loot_profiles.csv" "src/game/loot_profile_table.h"
    "kLootProfileCount[ \t]*=[ \t]*([0-9]+)u" "loot profile")
# Melee weapons were shipping OUTSIDE this gate — a third generated table with the
# same drift hazard as the other two and none of the protection. Add every new
# CSV-generated table here at the same time as the generator, not afterwards.
_giga_csv_vs_header("data/weapons_melee.csv" "src/game/melee_count.h"
    "kMeleeCount[ \t]*=[ \t]*([0-9]+)" "melee weapon")
# And the very next table did exactly what the note above warns against: ranged
# weapons shipped outside this gate. Found by an audit, not by the gate — which is the
# whole argument for the gate.
_giga_csv_vs_header("data/weapons_ranged.csv" "src/game/ranged_count.h"
    "kRangedCount[ \t]*=[ \t]*([0-9]+)" "ranged weapon")
# Источники рецептов (craft_recipes.csv) — комментарий генератора годами утверждал,
# что эта сверка есть; её не было. Заведена с генерируемым счётом (CANON S34, З1).
_giga_csv_vs_header("data/craft_recipes.csv" "src/game/craft_count.h"
    "kCraftSourceCount[ \t]*=[ \t]*([0-9]+)" "craft source")
_giga_csv_vs_header("data/containers.csv" "src/game/container_kind.h"
    "kContainerKindCount[ \t]*=[ \t]*([0-9]+)" "container kind")
_giga_csv_vs_header("data/sounds.csv" "src/game/sound_table.h"
    "kSoundCount[ \t]*=[ \t]*([0-9]+)" "sound")
_giga_csv_vs_header("data/sound_cues.csv" "src/game/sound_cue_table.h"
    "kSoundCueCount[ \t]*=[ \t]*([0-9]+)" "sound cue")
_giga_csv_vs_header("data/anomalies.csv" "src/game/anomaly_table.h"
    "kAnomalyCount[ \t]*=[ \t]*([0-9]+)" "anomaly")
_giga_csv_vs_header("data/networks.csv" "src/game/network_table.h"
    "kNetworkCount[ \t]*=[ \t]*([0-9]+)u" "network")
_giga_csv_vs_header("data/poses.csv" "src/game/pose_table.h"
    "kPoseCount[ \t]*=[ \t]*([0-9]+)u" "pose")
_giga_csv_vs_header("data/speech_grammar.csv" "src/game/speech_grammar_table.h"
    "kSpeechGrammarCount[ \t]*=[ \t]*([0-9]+)" "speech grammar")
_giga_csv_vs_header("data/bloknet_grammar.csv" "src/app/bloknet_grammar_table.h"
    "kBloknetGrammarCount[ \t]*=[ \t]*([0-9]+)" "bloknet grammar")
# Materials — tools/gen_material_table.py, ONE ROW PER CellType in
# data/materials.csv driving four generated artifacts (materials.h,
# material_props.h, material_table.h, material_surface.glsl). The GLSL carries
# the declared row count (this macro is file(READ) + regex, so the language is
# irrelevant); kMatCount in the generated C++ is the same number by
# construction, so one gate covers all four outputs.
_giga_csv_vs_header("data/materials.csv" "shaders/material_surface.glsl"
    "kMaterialCsvRows[ \t]*=[ \t]*([0-9]+)" "material surface")
# Каталог текстур: строка ⟺ три файла в data/textures, поставщик, лицензия и источник не пусты.
set(_giga_tex_csv "${GIGA_ROOT}/data/textures.csv")
if(EXISTS "${_giga_tex_csv}")
    set(_giga_tex_named "")
    file(READ "${GIGA_ROOT}/tools/gen_mesh_pack.py" _giga_gmp)
    if(_giga_gmp MATCHES "OUT_ATLAS = os\\.path\\.join\\(REPO, \"data\", \"textures\", \"([^\"]+)\"\\)")
        list(APPEND _giga_tex_named "${CMAKE_MATCH_1}")
    else()
        list(APPEND GIGA_FAILURES
            "tools/gen_mesh_pack.py:1: OUT_ATLAS не найден — сверка каталога текстур не знает файл атласа")
    endif()
    _giga_read_lines("${_giga_tex_csv}" _giga_tex_lines)
    set(_giga_tex_ln 0)
    set(_giga_tex_rows 0)
    foreach(_l IN LISTS _giga_tex_lines)
        math(EXPR _giga_tex_ln "${_giga_tex_ln} + 1")
        _giga_restore_line(_l)
        if(_giga_tex_ln EQUAL 1)
            if(NOT _l MATCHES "^id,albedo_file,normal_file,roughness_file,tile_scale,srgb,provider,license,source,")
                list(APPEND GIGA_FAILURES
                    "data/textures.csv:1: шапка сменилась — сверка каталога текстур разбирает столбцы по месту, поправь её в tools/check_source_rules.cmake")
                break()
            endif()
            continue()
        endif()
        if(_l STREQUAL "")
            continue()
        endif()
        if(NOT _l MATCHES "^([^,]*),([^,]*),([^,]*),([^,]*),[^,]*,[^,]*,([^,]*),([^,]*),([^,]*),")
            list(APPEND GIGA_FAILURES "data/textures.csv:${_giga_tex_ln}: строка не разбирается")
            continue()
        endif()
        set(_giga_tex_id "${CMAKE_MATCH_1}")
        set(_giga_tex_files "${CMAKE_MATCH_2}" "${CMAKE_MATCH_3}" "${CMAKE_MATCH_4}")
        set(_giga_tex_prov "${CMAKE_MATCH_5}")
        set(_giga_tex_lic "${CMAKE_MATCH_6}")
        set(_giga_tex_src "${CMAKE_MATCH_7}")
        math(EXPR _giga_tex_rows "${_giga_tex_rows} + 1")
        foreach(_f IN LISTS _giga_tex_files)
            if(_f STREQUAL "" OR NOT EXISTS "${GIGA_ROOT}/data/textures/${_f}")
                list(APPEND GIGA_FAILURES
                    "data/textures.csv:${_giga_tex_ln}: строка «${_giga_tex_id}» называет файл «${_f}», которого нет в data/textures")
            endif()
            list(APPEND _giga_tex_named "${_f}")
        endforeach()
        if(_giga_tex_prov STREQUAL "" OR _giga_tex_lic STREQUAL "" OR _giga_tex_src STREQUAL "")
            list(APPEND GIGA_FAILURES
                "data/textures.csv:${_giga_tex_ln}: строка «${_giga_tex_id}» без поставщика, лицензии или источника")
        endif()
    endforeach()
    if(_giga_tex_rows EQUAL 0)
        list(APPEND GIGA_FAILURES "data/textures.csv:1: ни одной строки — сверка каталога текстур ничего не судит")
    endif()
    file(GLOB _giga_tex_disk RELATIVE "${GIGA_ROOT}/data/textures" "${GIGA_ROOT}/data/textures/*.ktx2")
    foreach(_f IN LISTS _giga_tex_disk)
        list(FIND _giga_tex_named "${_f}" _giga_tex_at)
        if(_giga_tex_at EQUAL -1)
            list(APPEND GIGA_FAILURES
                "data/textures/${_f}:1: файл без строки data/textures.csv — каталог грузится целиком, лишний файл не судится лицензией")
        endif()
    endforeach()
    list(LENGTH _giga_tex_disk _giga_tex_nfiles)
    message("GIGA_TEXTURES rows=${_giga_tex_rows} files=${_giga_tex_nfiles}")
endif()
# Props table (jirnyak.md §21) — same drift hazard as items/mobs/weapons.
_giga_csv_vs_header("data/props.csv" "src/game/prop_table.h"
    "kPropCount[ \t]*=[ \t]*([0-9]+)" "prop")
# Гейт заголовка props.csv (CANON S32 П4г): таблица держит ТОЛЬКО модель (и ВВ
# до эпика «всё — материя»); любая колонка смысла (interact/verbs/craft_station/
# light*/flicker) валит сборку.
set(_giga_props_csv "${GIGA_ROOT}/data/props.csv")
if(EXISTS "${_giga_props_csv}")
    file(STRINGS "${_giga_props_csv}" _giga_props_head LIMIT_COUNT 1 ENCODING UTF-8)
    set(_giga_props_want
        "id,name,shape,fall_mode,mat,mass_g,size_x_m,size_y_m,size_z_m,fill_mat,fill_kg")
    if(NOT "${_giga_props_head}" STREQUAL "${_giga_props_want}")
        list(APPEND GIGA_FAILURES
            "data/props.csv:1: шапка props.csv обязана содержать только колонки модели (`${_giga_props_want}`), получено `${_giga_props_head}` (смысл живёт в interactables.csv/lights.csv, П4г)")
    endif()
endif()
# Lights table (CANON S32 П4а) — light rows decoupled from prop models.
_giga_csv_vs_header("data/lights.csv" "src/game/light_table.h"
    "kLightCount[ \t]*=[ \t]*([0-9]+)" "light")
# Interactables table — kInteractCount equals CSV rows (meaning + behavior kind).
_giga_csv_vs_header("data/interactables.csv" "src/game/interact_table.h"
    "kInteractCount[ \t]*=[ \t]*([0-9]+)" "interactable")
# Формы составных тел (ragdoll.md §9) — строки СЕГМЕНТОВ, а не форм: индекс
# сегмента внутри формы это ссылка родителя, поэтому дрейф строк ломает
# топологию тела молча. Гейт считает строки CSV против kFormSegCount.
_giga_csv_vs_header("data/prop_forms.csv" "src/game/prop_form_table.h"
    "kFormSegCount[ \t]*=[ \t]*([0-9]+)" "prop form segment")
# ЧАСТЕЙ НА ТЕЛО У РЕНДЕРА = САМАЯ ДЛИННАЯ ФОРМА ТАБЛИЦЫ (CANON S28, И1б
# эпика тел, 2026-11-25). Кап инстансов тел (статья `kMaxBodies` динамического
# набора прохода пропов, [render/prop_pass.h]) выводится из числа частей
# тела (живого и мёртвого — план один), а рендер `src/game` не видит
# (слоение), поэтому число стоит у него своей константой `kPartsPerBody` — и связать её с
# генерированным `kMaxFormSegs` может только этот текстовый гейт. Без него
# форма из восьми частей молча обрезала бы потолок трупов на треть.
set(_giga_bp "${GIGA_ROOT}/src/render/prop_pass.h")
set(_giga_pf "${GIGA_ROOT}/src/game/prop_form_table.h")
if(EXISTS "${_giga_bp}" AND EXISTS "${_giga_pf}")
    file(READ "${_giga_bp}" _giga_bp_text)
    file(READ "${_giga_pf}" _giga_pf_text)
    if(_giga_bp_text MATCHES "kPartsPerBody[ \t]*=[ \t]*game::kMaxFormSegs[ \t]*;")
        # число взято у таблицы компилятором — сверять текстом нечего
    elseif(_giga_bp_text MATCHES "kPartsPerBody[ \t]*=[ \t]*([0-9]+)")
        set(_giga_bp_n "${CMAKE_MATCH_1}")
        if(_giga_pf_text MATCHES "kMaxFormSegs[ \t]*=[ \t]*([0-9]+)")
            if(NOT _giga_bp_n EQUAL CMAKE_MATCH_1)
                list(APPEND GIGA_FAILURES
                    "src/render/prop_pass.h:1: kPartsPerBody = ${_giga_bp_n}, а самая длинная форма таблицы kMaxFormSegs = ${CMAKE_MATCH_1} (data/prop_forms.csv). Кап инстансов и потолок застывших трупов выведены из этого числа — поправь его и вывод капа вместе.")
            endif()
        else()
            list(APPEND GIGA_FAILURES
                "src/game/prop_form_table.h:1: kMaxFormSegs не найден — генератор форм сменил вид вывода, и гейт частей трупа ослеп. Почини регулярку в tools/check_source_rules.cmake, а не удаляй правило.")
        endif()
    else()
        list(APPEND GIGA_FAILURES
            "src/render/prop_pass.h:1: kPartsPerBody не найден — вывод капа тел сменил вид, и гейт частей трупа ослеп. Почини регулярку, а не удаляй правило.")
    endif()
else()
    # Файл пропал — гейт не молчит: кап однажды уже переезжал (body_pass.cpp →
    # prop_pass.h, шаг 2 «Одной системы мешей»), и при переезде без правки пути
    # EXISTS выше тихо снимал бы правило целиком.
    list(APPEND GIGA_FAILURES
        "tools/check_source_rules.cmake:1: нет src/render/prop_pass.h или src/game/prop_form_table.h — гейт частей на тело ослеп. Кап тел переехал? Перенеси путь сюда, а не удаляй правило.")
endif()
set(_giga_mt "${GIGA_ROOT}/src/game/mob_table.h")
if(EXISTS "${_giga_bp}" AND EXISTS "${_giga_mt}")
    file(READ "${_giga_bp}" _giga_bp_text2)
    file(READ "${_giga_mt}" _giga_mt_text)
    if(_giga_bp_text2 MATCHES "kActorContract[ \t]*=[ \t]*([0-9]+)")
        set(_giga_ac_n "${CMAKE_MATCH_1}")
        if(_giga_mt_text MATCHES "kMobBudgetCap[ \t]*=[ \t]*([0-9]+)")
            if(NOT _giga_ac_n EQUAL CMAKE_MATCH_1)
                list(APPEND GIGA_FAILURES
                    "src/render/prop_pass.h:1: kActorContract = ${_giga_ac_n}, а kMobBudgetCap = ${CMAKE_MATCH_1} (src/game/mob_table.h). Живой кап тел рендера и игры обязан совпадать.")
            endif()
        else()
            list(APPEND GIGA_FAILURES
                "src/game/mob_table.h:1: kMobBudgetCap не найден — гейт контракта живых тел ослеп.")
        endif()
    else()
        list(APPEND GIGA_FAILURES
            "src/render/prop_pass.h:1: kActorContract не найден — гейт контракта живых тел ослеп.")
    endif()
else()
    list(APPEND GIGA_FAILURES
        "tools/check_source_rules.cmake:1: нет src/render/prop_pass.h или src/game/mob_table.h — гейт контракта живых тел ослеп.")
endif()
# Particles table — the unified GPU pool's type vocabulary. Same ordinal-ABI
# law as interactables (ParticleBurst stores the row index), same drift hazard.
_giga_csv_vs_header("data/particles.csv" "src/game/particle_table.h"
    "kParticleKindCount[ \t]*=[ \t]*([0-9]+)" "particle")
# Verb vocabulary (CANON S12.2-S12.3, rooms-object gate A) — K = kVerbCount is
# the length of EVERY verb-indexed vector (prop offer, item satisfy, room
# declared/supply, agent demand, deed price); a row added without a re-run
# would leave every one of them short.
_giga_csv_vs_header("data/verbs.csv" "src/game/verb_table.h"
    "kVerbCount[ \t]*=[ \t]*([0-9]+)" "verb")
# Словарь действий (CANON S22) — id действия едет в сейве внутри `Acting`, и
# строка, дописанная без перегенерации, сдвинула бы смысл сохранённых окон.
_giga_csv_vs_header("data/actions.csv" "src/game/action_table.h"
    "kActionCount[ \t]*=[ \t]*([0-9]+)" "action")
# Эффекты (CANON S29, S34 З4): номер строки едет в сейве слотами тела носителя камеры.
_giga_csv_vs_header("data/effects.csv" "src/game/effect_table.h"
    "kEffectCount[ \t]*=[ \t]*([0-9]+)" "effect")
# Перки (S34 Б8): номер строки — бит листа, едет в сейве строкой пула.
_giga_csv_vs_header("data/perks.csv" "src/game/perk_table.h"
    "kPerkCount[ \t]*=[ \t]*([0-9]+)" "perk")
_giga_csv_vs_header("data/conditions.csv" "src/game/condition_table.h"
    "kCondCount[ \t]*=[ \t]*([0-9]+)" "condition")
_giga_csv_vs_header("data/names.csv" "src/game/name_table.h"
    "kNameRowCount[ \t]*=[ \t]*([0-9]+)" "name")
# Желания (S34 Б11): номер строки едет в сейве строкой таблицы желаний.
_giga_csv_vs_header("data/quests.csv" "src/game/quest_table.h"
    "kQuestCount[ \t]*=[ \t]*([0-9]+)" "quest")
_giga_csv_vs_header("data/dialogue_nodes.csv" "src/game/dialogue_table.h"
    "kDialogueNodeRows[ \t]*=[ \t]*([0-9]+)" "dialogue node")
_giga_csv_vs_header("data/dialogue_answers.csv" "src/game/dialogue_table.h"
    "kDialogueAnswerCount[ \t]*=[ \t]*([0-9]+)" "dialogue answer")
_giga_csv_vs_header("data/dialogue_entries.csv" "src/game/dialogue_table.h"
    "kDialogueEntryCount[ \t]*=[ \t]*([0-9]+)" "dialogue entry")

# ---- Rule: решёточная таксономия комнат МЕРТВА (rooms-object F) -------------
# Комнаты — объекты модуля (game/room.h, roomAt-раскраска); хеш «вида» по
# решётке, RoomBit и flow-поля по виду не воскресают ни под каким именем.
# Проверять код, не комментарии-эпитафии: только строки с вызовом/типом.
foreach(_dead_sym floor_room_mask floor_room_stride RoomBit bake_room_zones)
    foreach(_f IN LISTS _cand_dead_room)
        file(READ "${_f}" _dead_raw)
        string(FIND "${_dead_raw}" "${_dead_sym}" _dp)
        if(_dp LESS 0)
            continue()
        endif()
        _giga_split_lines(_dead_raw _dead_lines)
        set(_ln 0)
        foreach(_l IN LISTS _dead_lines)
            math(EXPR _ln "${_ln} + 1")
            _giga_restore_line(_l)
            if(_l MATCHES "${_dead_sym}[ \t]*\\(" OR _l MATCHES "${_dead_sym}::")
                list(APPEND GIGA_FAILURES
                    "${_f}:${_ln}: '${_dead_sym}' воскрес — решёточная таксономия комнат умерла (rooms-object F, CANON S12.2); комнаты объявляет модуль в game/room.h.")
            endif()
        endforeach()
    endforeach()
endforeach()

# ---- Rule: РЕШЁТОЧНАЯ НАВИГАЦИЯ МЕРТВА (§88/F.2 шаг 3, 2026-10-12) --------
# Нав ходьбы ОДИН — граф зон ([game/zone_nav.h]), и дверь «куда шагнуть» одна:
# `zone_walk_dir`. Решётка 4×4×4 как ОСНОВА ХОДЬБЫ снесена: `CoarseGraph`,
# `FineNav`, оба бейка, `route_step`, `coarse_next`, поле ближайшего узла.
#
# ПОЧЕМУ НАДГРОБИЕ, А НЕ ПАМЯТЬ РЕВЬЮЕРА: этот предмет уже возвращался. 85%
# ответов старой двери были неисполнимы (замер 2026-10-01: `+z` 637 256 против
# 143 тыс. горизонтальных), и три захода подряд лечили СЛЕДСТВИЕ — выбор цели,
# предел дальности, стаггер, — пока причина лежала в оракуле без понятия ОПОРЫ.
# Воскресшая `bake_fine` вернула бы ровно это, и вернула бы молча.
#
# Решётка САМА жива и законна в [world/lattice.h] и [game/fast_travel.h] —
# хабы лифтов и быстрых перемещений; `kNavDir` жив словарём направлений. Здесь
# запрещена только НАВИГАЦИОННАЯ роль.
#
# Проверять КОД, не эпитафии: вызов `sym(`, квалификатор `sym::`, либо тип в
# объявлении (`CoarseGraph g`, `FineNav& f`). Строка с символом в бэктиках или
# кавычках — текст о покойнике, и краснеть на нём значило бы запретить
# надгробия.
foreach(_dead_nav CoarseGraph FineNav bake_coarse bake_fine bake_nearest route_step coarse_next)
    foreach(_f IN LISTS _cand_dead_nav)
        file(READ "${_f}" _dead_nav_raw)
        string(FIND "${_dead_nav_raw}" "${_dead_nav}" _dp)
        if(_dp LESS 0)
            continue()
        endif()
        _giga_split_lines(_dead_nav_raw _dead_nav_lines)
        set(_ln 0)
        foreach(_l IN LISTS _dead_nav_lines)
            math(EXPR _ln "${_ln} + 1")
            _giga_restore_line(_l)
            if(_l MATCHES "${_dead_nav}[ 	]*\\(" OR _l MATCHES "${_dead_nav}::"
               OR _l MATCHES "${_dead_nav}[ 	]+[a-zA-Z_]" OR _l MATCHES "${_dead_nav}[ 	]*[&*][ 	]*[a-zA-Z_]")
                list(APPEND GIGA_FAILURES
                    "${_f}:${_ln}: '${_dead_nav}' воскрес — решёточная НАВИГАЦИЯ умерла (§88/F.2 шаг 3): поля потока печены над оракулом без понятия ОПОРЫ, 85% их ответов были неисполнимы. Нав ходьбы один: zone_walk_dir в game/zone_nav.h. Латтис лифтов в world/lattice.h это не затрагивает.")
            endif()
        endforeach()
    endforeach()
endforeach()

# ---- Rule: БЕЗЫМЯННЫЙ БЛОК АТРИБУТОВ В ПУЛЕ МЁРТВ (владелец 2026-10-12) ------
# В NpcPool жил безымянный восьмислотовый блок атрибутов/перков: `kAttrSlots` = 8,
# колонка `attr_`, аксессор `attrs()` — один писатель (посев), ноль читателей; снесён
# 2026-10-12 (сейв 23 -> 24). Перки вернулись иначе — маской `RpgStats::perks` и
# строками data/perks.csv с читателем `body_quantity` (CANON S34 Б8, 2026-12-03);
# правило стережёт не перки, а безымянный блок без читателя.
#
# ПОЧЕМУ НАДГРОБИЕ, А НЕ ПАМЯТЬ РЕВЬЮЕРА: этот предмет был НЕВИДИМ ровно потому,
# что компилировался. 8 Б × 1 048 576 строк = 8 МиБ таблицы и 8 Б в каждой строке
# сейва при ОДНОМ писателе и НУЛЕ читателей — греп по аксессору давал только посев
# и тесты. Воскресшая колонка вернёт ту же цену, и вернёт её МОЛЧА: ни один тест не
# краснеет от лишней колонки в пуле, а бюджеты в [suite_budgets.inl] — потолки
# (512 Б/строка EAGER, 256 Б/голова LIVE), им 8 Б незаметны. Поэтому запрет
# машинный. Воскрешать можно — но тогда вместе с ЧИТАТЕЛЕМ в том же коммите, и
# правило снимается руками, с объяснением, кто читает.
#
# НЕ ПУТАТЬ С ЖИВЫМИ ОДНОКОРЕННЫМИ. `RpgStats::attr[3]` и `spend_attr_point`
# ([game/rpg.h], [game/rpg.cpp]) — ДРУГОЙ предмет: str/agi/int игрока, живые,
# читаемые боёвкой и носимым весом, в сейве. `VkVertexInputAttributeDescription
# attrs[]` ([render/prop_pass.cpp]) — вершинные атрибуты
# Vulkan. Кейбинды `attr_str/agi/int` — дев-прокачка. Поэтому матч УЗКИЙ:
#   * `kAttrSlots` как ЦЕЛОЕ слово (константу не «вызывают», `sym(`/`sym::` её не
#     поймают, нужна граница слова);
#   * `attrs(` — ВЫЗОВ аксессора, не `attrs[` (массив Vulkan так и пишется);
#   * `attr_` как целое слово — `attr_of`, `attr_str`, `spend_attr_point` имеют
#     после подчёркивания букву и отсекаются этим же условием.
#
# Символ в бэктиках исключён явно (`[^A-Za-z0-9_`]` слева): текст о сносе не краснеет.
foreach(_f IN LISTS _cand_dead_perk)
    _giga_read_lines("${_f}" _dead_perk_lines)
    set(_ln 0)
    foreach(_l IN LISTS _dead_perk_lines)
        math(EXPR _ln "${_ln} + 1")
        _giga_restore_line(_l)
        set(_perk_hit "")
        if(_l MATCHES "(^|[^A-Za-z0-9_`])kAttrSlots([^A-Za-z0-9_`]|$)")
            set(_perk_hit "kAttrSlots")
        elseif(_l MATCHES "(^|[^A-Za-z0-9_`])attrs[ \t]*\\(")
            set(_perk_hit "attrs()")
        elseif(_l MATCHES "(^|[^A-Za-z0-9_`])attr_([^A-Za-z0-9_`]|$)")
            set(_perk_hit "attr_")
        endif()
        if(NOT _perk_hit STREQUAL "")
            file(RELATIVE_PATH _perk_rel "${GIGA_ROOT}" "${_f}")
            list(APPEND GIGA_FAILURES
                "${_perk_rel}:${_ln}: '${_perk_hit}' воскрес — безымянный блок атрибутов в NpcPool снесён 2026-10-12 решением владельца (8 Б x 2^20 = 8 МиБ таблицы, один писатель, НОЛЬ читателей). Перки живут маской RpgStats::perks и строками data/perks.csv ([game/rpg.h]); RpgStats::attr, spend_attr_point и вершинные attrs Vulkan ([render/prop_pass.cpp]) — другие предметы, они живы.")
        endif()
    endforeach()
endforeach()

# ---- Rule: РАССТОЯНИЕ ДО НАБЛЮДАТЕЛЯ ЧИТАЕТ ТОЛЬКО `presence` --------------
# (matwej.md §23.6 «Единственность» + §23.6 «Изотропия не нарушена», инкремент
#  H из §21; решение владельца 2026-11-05, правило поставлено с F0 2026-11-06.)
#
# ЗАКОН. Симуляция в этом движке ИЗОТРОПНА: каждый воплощённый получает проход
# независимо от расстояния до игрока (CANON S16; подтверждено и уроком ГХ1
# `alife.md:536` — «дешёвый бой, кэш целей и локальные кулдауны решений — это
# механики производительности, а НЕ отсутствие жизни»). Удешевлять по
# удалённости законно ТОЛЬКО презентации и только через систему присутствия
# ([sim/presence.h]), которая несёт критерий допуска (суспенд обязан
# коммутировать с миром), белый список потребителей и вывод своих чисел.
# Поэтому чтение «как далеко наблюдатель» в `src/sim/` и `src/game/` вне этой
# системы запрещено машинно.
#
# ПОЧЕМУ ПРАВИЛО СТОИТ СЕЙЧАС, А НЕ ПОСЛЕ ПЕРВОГО НАРУШЕНИЯ — ЭТО ЗАМЕР, А НЕ
# ОСТОРОЖНОСТЬ. На 2026-11-06 греп по `src/` на все спеллинги ниже даёт НОЛЬ:
# ад-хок пузырей в дереве нет ни одного (единственный живой камерный радиус —
# отбор ламп в [app/main.cpp] — тем же коммитом переехал на регистрацию в
# системе). То есть правило ставится на ПУСТОЕ поле, где его обратная
# полярность проверяема, а не на уже засранное, где его пришлось бы ослаблять
# белым списком из пяти позиций. Окно закрывается само: сделай сначала
# рагдоллы, потом свет, потом дебрис — и к моменту системы радиусов будет три,
# один из них в симуляции, потому что никто не сличал дайджест.
#
# ЧТО ИМЕННО ЗАПРЕЩЕНО, И ЧТО ЗДЕСЬ НЕ ЗАПРЕЩЕНО. Запрещены имена, которые
# означают «расстояние/радиус ОТ НАБЛЮДАТЕЛЯ как бюджет симуляции», и имя
# камеры в слоях, которые камеру знать не должны (`camPos` — ровно то имя, под
# которым ад-хок радиус света и жил). НЕ запрещено и остаться обязано:
#   * `playerPos` — живые употребления в [game/loot.cpp]: это ГЕЙМПЛЕЙ, а не
#     бюджет — обыск трупа ограничен длиной руки игрока, который сам этот обыск
#     начал. Изотропия этим не нарушена: радиус применяется к обоим концам.
#   * камерная МАТЕМАТИКА в [sim/camera.h] — матрицы вида и проекции. Камера
#     как фрейм законна в ядре (её читают app и render); незаконна камера как
#     ПРИЧИНА считать меньше.
#   * эпитафии: символ в бэктиках исключён слева и справа — краснеть на
#     объяснении запрета значило бы запретить объяснение, а запрет без
#     объяснения обходят.
#   * `giga-check: allow` с причиной на той же строке — та же лазейка, что у
#     всего файла, и она греппируема.
#
# БЕЛЫЙ СПИСОК ПОИМЁННЫЙ (§23.6: «список зарегистрированных — белый,
# поимённый, и он печатается»). Сегодня в нём ДВА файла — владелец вопроса:
#   * src/sim/presence.h
#   * src/sim/presence.cpp
# Сказано вслух: на 2026-11-06 оба файла проходят правило и БЕЗ исключения —
# исключение объявляет ВЛАДЕЛЬЦА вопроса, а не прикрывает нарушение.
#
# F1 ЛЁГ И НЕ ПОТРЕБОВАЛ ЗАПИСИ В ЭТОТ СПИСОК — и это замер формы правила, а
# не везение. Пузырь рагдоллов живёт в [sim/rigid.cpp], то есть внутри области
# запрета, и ни одного спеллинга ниже там нет: решатель членства НЕ СЧИТАЕТ
# расстояние сам, он СПРАШИВАЕТ `presence_query`. Ровно это правило и должно
# было вынудить — «не знай, где игрок, спроси того, кто владеет вопросом».
# Если следующему потребителю исключение ПОНАДОБИТСЯ, это сигнал, что он
# пишет свой радиус, а не пользуется чужим.
#
# ПРАВИЛО ДВУСТОРОННЕЕ, и это не украшение: если `presence` исчезнет, запрет
# останется зелёным навсегда и будет охранять пустоту — ровно «проверка,
# которая молча ничего не видит», класс дефекта, который этот файл уже ловил
# дважды (дыра `.inl` и дыра скобок). Поэтому отсутствие владельца вопроса —
# отказ. Та же форма, что у правила баннера самосбора ниже.
set(GIGA_PRESENCE_OWNER
    "src/sim/presence.h"
    "src/sim/presence.cpp")
foreach(_po IN LISTS GIGA_PRESENCE_OWNER)
    if(NOT EXISTS "${GIGA_ROOT}/${_po}")
        list(APPEND GIGA_FAILURES
            "${_po}:1: владельца вопроса «где наблюдатель» нет на месте — запрет на камерные радиусы в sim/game ослеп и охраняет пустоту. Либо система присутствия переехала и правило устарело, либо она снесена: и то и другое решает человек (matwej.md §24.8), молчать нельзя.")
    endif()
endforeach()

file(GLOB_RECURSE GIGA_BUBBLE_FILES
    "${GIGA_ROOT}/src/sim/*.cpp"  "${GIGA_ROOT}/src/sim/*.h"  "${GIGA_ROOT}/src/sim/*.inl"
    "${GIGA_ROOT}/src/game/*.cpp" "${GIGA_ROOT}/src/game/*.h" "${GIGA_ROOT}/src/game/*.inl")
foreach(_po IN LISTS GIGA_PRESENCE_OWNER)
    list(REMOVE_ITEM GIGA_BUBBLE_FILES "${GIGA_ROOT}/${_po}")
endforeach()

# ОДИН проход по строке на все спеллинги, а не тринадцать проходов по файлу:
# альтернация внутри группы, а имя сработавшего символа достаётся из
# CMAKE_MATCH_2 — так сообщение называет ТО, что нашлось, и не врёт про
# остальные двенадцать.
set(GIGA_BUBBLE_RE "(^|@GIGA_NB@)(distToPlayer|dist_to_player|playerDist|player_dist|nearPlayer|near_player|kSimRadius|simRadius|sim_radius|activeRadius|active_radius|camPos|cam_pos)(@GIGA_NB@|$)")
# @GIGA_NB@ = «не часть идентификатора и не бэктик». Вынесено в подстановку,
# чтобы класс символов стоял в правиле ОДИН раз: две копии разъехались бы, и
# граница слова начала бы работать с одной стороны.
string(REPLACE "@GIGA_NB@" "[^A-Za-z0-9_`]" GIGA_BUBBLE_RE "${GIGA_BUBBLE_RE}")
foreach(_bf IN LISTS _cand_bubble)
    file(READ "${_bf}" _bubble_raw)
    if(NOT _bubble_raw MATCHES "${GIGA_BUBBLE_RE}")
        continue()
    endif()
    _giga_split_lines(_bubble_raw _bubble_lines)
    set(_ln 0)
    foreach(_l IN LISTS _bubble_lines)
        math(EXPR _ln "${_ln} + 1")
        _giga_restore_line(_l)
        string(FIND "${_l}" "giga-check: allow" _bubble_exempt)
        if(_bubble_exempt GREATER_EQUAL 0)
            continue()
        endif()
        if(_l MATCHES "${GIGA_BUBBLE_RE}")
            file(RELATIVE_PATH _bubble_rel "${GIGA_ROOT}" "${_bf}")
            list(APPEND GIGA_FAILURES
                "${_bubble_rel}:${_ln}: '${CMAKE_MATCH_2}' — чтение расстояния до наблюдателя в sim/game. Симуляция ИЗОТРОПНА: каждый воплощённый получает проход независимо от расстояния до игрока (matwej.md §23.6, инкремент H). Удешевлять по удалённости можно ТОЛЬКО через систему присутствия [sim/presence.h]: presence_register с уровнем, классом, бюджетом и ЗАМЕРЕННОЙ ценой штуки, и только если суспенд КОММУТИРУЕТ с миром (§23.1). Регистрировать потребителя, чей выход читают навигация, клиренс, нужды или решатель, нельзя вовсе — это решение владельца (§24.8). Геймплейный радиус (`playerPos` обыска и охоты) — другой предмет и он жив.")
        endif()
    endforeach()
endforeach()

# ---- Rule: УТОЛЕНИЕ — ОДНОЙ ДВЕРЬЮ ДЛЯ ЛЮБОГО ТЕЛА (CANON S27.1) ------------
# До 2026-11-14 дверей было две: житель утолялся окном `Acting` в игровом слое,
# а носитель камеры — мгновенно, прямо из приложения (`use_best_food/drink` со
# вторым списанием HP в main.cpp, клавиша P — голый вызов клока нужд оттуда же).
# Компилятор возврат той двери не поймает: примитивы клока (`relieve_needs`,
# `effect_land`, `needs_satisfy`) живы — ими пользуется сама дверь. Поэтому
# закон текстом: в оболочке (src/app, src/render) их ВЫЗОВА нет — оболочка
# зовёт только дверь `serve_*` ([game/serve.h]). Строки-комментарии не судятся
# (регекс отбрасывает строки, начинающиеся с `//`): история в прозе законна.
foreach(_giga_shell IN LISTS _cand_satiate)
    file(STRINGS "${GIGA_ROOT}/${_giga_shell}" _giga_satiate ENCODING UTF-8
         REGEX "^[ \t]*([^/ \t]|/[^/]).*(relieve_needs|effect_land|needs_satisfy)\\(")
    foreach(_giga_line IN LISTS _giga_satiate)
        string(STRIP "${_giga_line}" _giga_line)
        list(APPEND GIGA_FAILURES
            "${_giga_shell}: оболочка утоляет нужду мимо двери — `${_giga_line}`. Утоление одно для любого тела: окно `Acting` через `serve_start` ([game/serve.h], CANON S27.1); мгновенный путь носителя камеры снесён 2026-11-14.")
    endforeach()
endforeach()

# ---- Rule: ОКНО ДЕЙСТВИЯ ОТКРЫВАЕТ ОДНА ДВЕРЬ `act_start` (CANON S29.3 п.7, Д1) --
# Другой функции открытия нет — её не позовёшь. Текст ловит обход руками вне `action.h`:
# запись времени окна через член (`.durTicks =`, `->startTick +=`, `++`) и сборку `ActWindow{`.
foreach(_giga_act IN LISTS _cand_act_window)
    file(STRINGS "${GIGA_ROOT}/${_giga_act}" _giga_act_hits ENCODING UTF-8
         REGEX "^[ \t]*([^/ \t]|/[^/]).*([.>](startTick|durTicks|applyTicks)[ \t]*([-+]?=[^=]|\\+\\+|--)|ActWindow[ \t]*\\{)")
    foreach(_giga_line IN LISTS _giga_act_hits)
        string(STRIP "${_giga_line}" _giga_line)
        list(APPEND GIGA_FAILURES
            "${_giga_act}: окно действия пишется мимо двери — `${_giga_line}`. Окно открывает одна дверь `act_start` ([game/action.h]): строка `data/actions.csv` + носитель `ActCarrier`.")
    endforeach()
endforeach()

# ---- Rule: ДОЛГ ПИСАТЕЛЯ ГЕОМЕТРИИ ПЛАТИТСЯ В ОДНОМ МЕСТЕ (CANON S20.4) ------
# Всякая запись в мир — карв, дверь, автомат среды, кисть, оба суда, грязь —
# платит долг перед производными мира ОДНОЙ дверью ядра: `core_geometry_changed`
# в `src/game/core.cpp`; что именно она должна, выводится из трёх фактов строки
# писателя ([game/geom_writer.h]). Ядро платит своё — свет, диффузию,
# перепечку, опоры, тела; оболочка по эху той же двери платит только за
# видеокарту: зеркало вокселей и будильник автомата.
#
# Сторожит ТЕКСТ, и правило двустороннее:
#   * слагаемое ядра встречается в `src/game/core.cpp` ровно раз: больше —
#     второй хвост, меньше — дверь перестала его платить;
#   * в файлах `src/app` слагаемых ядра нет вовсе: оболочка закон мира не платит;
#   * слагаемые оболочки стоят в `src/app` ровно столько раз, сколько названо:
#     `mediumPass.wake_cells(` — дважды: эхо двери плюс будильник входа на этаж
#     (он будит ВСЕ клетки со средой при смене слоя и писателем не является).
#
# Счёт идёт БАЙТАМИ по `file(READ)` (разность длин текста до и после вырезания
# иголки): `file(STRINGS)` рвёт UTF-8, а REGEX MATCHALL рассыпается на `;`.
# Комментарий с иголкой внутри тоже считается — это сознательно: упомянуть
# вызов со скобкой в комментарии значит оставить заготовку второго хвоста.
set(_giga_core_sink "${GIGA_ROOT}/src/game/core.cpp")
if(NOT EXISTS "${_giga_core_sink}")
    list(APPEND GIGA_FAILURES
        "src/game/core.cpp:1: файла двери писателя геометрии нет на месте — правило единой двери ослепло. Либо файл переехал и правило устарело, либо дверь снесена: решает человек, молчать нельзя.")
else()
    file(READ "${_giga_core_sink}" _giga_sink_text)
    file(GLOB _giga_app_files "${GIGA_ROOT}/src/app/*.cpp" "${GIGA_ROOT}/src/app/*.h")
    list(LENGTH _giga_app_files _giga_app_count)
    if(_giga_app_count LESS 20)
        list(APPEND GIGA_FAILURES
            "src/app: файлов оболочки найдено ${_giga_app_count} — обход правила долга писателя геометрии ослеп.")
    endif()
    set(_giga_app_text "")
    foreach(_giga_app_f IN LISTS _giga_app_files)
        file(READ "${_giga_app_f}" _giga_app_t)
        string(APPEND _giga_app_text "${_giga_app_t}")
    endforeach()
    # иголка | где искать | сколько раз
    set(_giga_debt_calls
        "patch_carved_cells(|core|1"
        "rigid_wake_dirty_cells(|core|1"
        "anchor_validate_step(|core|1"
        "patch_emitter_field(|core|1"
        "patch_carved_cells(|app|0"
        "rigid_wake_dirty_cells(|app|0"
        "anchor_validate_step(|app|0"
        "patch_emitter_field(|app|0"
        "voxelMirror.mark_dirty(|app|1"
        "mediumPass.wake_cells(|app|2")
    foreach(_giga_pair IN LISTS _giga_debt_calls)
        string(REPLACE "|" ";" _giga_pair_list "${_giga_pair}")
        list(GET _giga_pair_list 0 _giga_needle)
        list(GET _giga_pair_list 1 _giga_where)
        list(GET _giga_pair_list 2 _giga_want)
        if(_giga_where STREQUAL "core")
            set(_giga_hay "${_giga_sink_text}")
            set(_giga_hay_name "src/game/core.cpp")
        else()
            set(_giga_hay "${_giga_app_text}")
            set(_giga_hay_name "src/app")
        endif()
        string(LENGTH "${_giga_hay}" _giga_hay_len)
        string(REPLACE "${_giga_needle}" "" _giga_hay_cut "${_giga_hay}")
        string(LENGTH "${_giga_hay_cut}" _giga_cut_len)
        string(LENGTH "${_giga_needle}" _giga_needle_len)
        math(EXPR _giga_have
             "(${_giga_hay_len} - ${_giga_cut_len}) / ${_giga_needle_len}")
        if(NOT _giga_have EQUAL _giga_want)
            list(APPEND GIGA_FAILURES
                "${_giga_hay_name}: `${_giga_needle}` встречается ${_giga_have} раз(а) при законных ${_giga_want}. Долг писателя геометрии платится ОДНОЙ дверью `core_geometry_changed` (CANON S20.4, game/geom_writer.h): больше — появился второй хвост писателя, меньше — дверь перестала платить слагаемое; слагаемое ядра в оболочке — закон мира в оболочке.")
        endif()
    endforeach()
    string(FIND "${_giga_sink_text}" "std::uint32_t core_geometry_changed(" _giga_door_at)
    if(_giga_door_at LESS 0)
        list(APPEND GIGA_FAILURES
            "src/game/core.cpp:1: двери `core_geometry_changed` нет — долг писателя геометрии некому платить (CANON S20.4).")
    endif()
endif()

# ---- Rule: СТЕНА МОДУЛЕЙ ЭТАЖЕЙ ([floors.md] §Module folders, CANON S10/S11) --
# Решение владельца 2026-11-28/29: облик этажа — только своя папка-модуль;
# модули не пересекаются; код, нужный двум этажам, — копия в каждом («повторить
# код в новом модуле — благо»), а общий слой «тем» поверх этажей убивает проект.
#
# Стену держит КОМПИЛЯТОР: CMakeLists.txt даёт .cpp папки src/game/floors/<имя>/
# определение GIGA_FLOOR_SELF_<имя>, шву регистрации и тестам — GIGA_FLOOR_SEAM,
# а манифест модуля без своего пропуска падает на #error. Этот блок сторожит
# то, чего компилятор не видит:
#   (а) стена стоит в КАЖДОМ заголовке модуля — новый заголовок без неё открыл
#       бы модуль всему дереву;
#   (б) пропуск не выдают себе руками: #define/#undef GIGA_FLOOR_SELF_*/
#       GIGA_FLOOR_SEAM в исходниках запрещён (прочие GIGA_FLOOR_* — чужие
#       макросы), а в CMakeLists.txt пропуск стоит только в
#       закреплённых строках;
#   (в) в корне floors/ нет файлов, и каждая папка — модуль: манифест <имя>.h и
#       строка реестра data/floors.csv. «Общая папка утилит этажей» и есть слой тем;
#   (г) заголовок, который включает модуль, включает и общий код вне папок
#       модулей (не тесты и не своя .cpp): заголовок, нужный ТОЛЬКО модулям, —
#       тот же слой тем, вынесенный из floors/. Исключение одно — само окно;
#   (е) ОКНО (2026-11-29, образец — окно модуля сквада timaert): файл модуля
#       включает из игрового слоя только game/floor_window.h, плюс субстрат
#       мира (world/, core/, ecs/, sim/), свою папку и <стандартное>; список
#       включений самого окна закреплён дословно — новое в окне расширяет
#       каждый модуль разом и правится здесь, на виду; модулей не меньше
#       трёх — пустой каталог иначе прошёл бы вхолостую.
# Замер 2026-11-29: 24 общих заголовка в модулях, у каждого ≥ 1 потребитель в
# движке (меньше всех у world/lattice.h — fast_travel.h); правило молчит.
set(_floors_root "${GIGA_ROOT}/src/game/floors")
file(GLOB _floor_entries LIST_DIRECTORIES true "${_floors_root}/*")
file(STRINGS "${GIGA_ROOT}/data/floors.csv" _floor_reg_rows ENCODING UTF-8)
set(_floor_module_files "")
foreach(_fe IN LISTS _floor_entries)
    file(RELATIVE_PATH _fe_rel "${GIGA_ROOT}" "${_fe}")
    if(NOT IS_DIRECTORY "${_fe}")
        list(APPEND GIGA_FAILURES
            "${_fe_rel}:1: файл в корне src/game/floors/ — вне папки модуля он ничей: общий для этажей код и есть слой тем. Код модуля живёт в src/game/floors/<имя>/, код для двух этажей — копией в каждом (floors.md §Module folders).")
        continue()
    endif()
    get_filename_component(_fname "${_fe}" NAME)
    if(NOT EXISTS "${_fe}/${_fname}.h")
        list(APPEND GIGA_FAILURES
            "${_fe_rel}:1: папка без манифеста ${_fname}.h — каждая папка в src/game/floors/ есть модуль этажа (манифест + заявка номера), а «общая папка этажей» есть слой тем (floors.md §Module folders).")
    endif()
    set(_floor_reg_at -1)
    foreach(_frr IN LISTS _floor_reg_rows)
        if(_frr MATCHES "^-?[0-9]+,${_fname},")
            set(_floor_reg_at 0)
        endif()
    endforeach()
    if(_floor_reg_at LESS 0)
        list(APPEND GIGA_FAILURES
            "${_fe_rel}:1: модуль `${_fname}` не поставлен ни на один этаж — в data/floors.csv нет строки `<номер>,${_fname},…`. Папка, которую реестр не ставит на этаж, — не этаж (core-closure Э1).")
    endif()
    _giga_cxx_candidates(_fm_files "src/game/floors/${_fname}")
    foreach(_fm IN LISTS _fm_files)
        list(APPEND _floor_module_files "${_fm}")
        if(_fm MATCHES "\\.(cpp|cc|cxx)$")
            continue()
        endif()
        file(READ "${_fm}" _fm_text)
        string(FIND "${_fm_text}"
            "#if !defined(GIGA_FLOOR_SELF_${_fname}) && !defined(GIGA_FLOOR_SEAM)"
            _floor_wall_at)
        if(_floor_wall_at LESS 0)
            file(RELATIVE_PATH _fm_rel "${GIGA_ROOT}" "${_fm}")
            list(APPEND GIGA_FAILURES
                "${_fm_rel}:1: заголовок модуля `${_fname}` без стены — нужна строка `#if !defined(GIGA_FLOOR_SELF_${_fname}) && !defined(GIGA_FLOOR_SEAM)` с #error (образец — манифест ${_fname}.h). Без неё модуль виден чужим модулям и общему коду.")
        endif()
    endforeach()
endforeach()

# (е) ОКНО МОДУЛЯ: что файл модуля вправе включить.
set(_win_allowed_prefix "^(world|core|ecs|sim)/")
foreach(_fm IN LISTS _floor_module_files)
    file(RELATIVE_PATH _fm_rel "${GIGA_ROOT}" "${_fm}")
    string(REGEX MATCH "^src/game/floors/([^/]+)/" _fm_self "${_fm_rel}")
    set(_fm_self "${CMAKE_MATCH_1}")
    file(STRINGS "${_fm}" _fm_incs ENCODING UTF-8
         REGEX "^[ \t]*#[ \t]*include[ \t]*\"[^\"]+\"")
    foreach(_mi IN LISTS _fm_incs)
        if(NOT _mi MATCHES "^[ \t]*#[ \t]*include[ \t]*\"([^\"]+)\"")
            continue()
        endif()
        set(_mi "${CMAKE_MATCH_1}")
        if(_mi STREQUAL "game/floor_window.h" OR _mi MATCHES "${_win_allowed_prefix}"
           OR _mi MATCHES "^game/floors/${_fm_self}/")
            continue()
        endif()
        list(APPEND GIGA_FAILURES
            "${_fm_rel}:1: модуль включает `${_mi}` мимо окна. Модуль пишет этаж языком игры из game/floor_window.h (двери, словари, глаголы) и субстратом мира (world/, core/, ecs/, sim/) — а нужна новая дверь игры — её добавляют В ОКНО на виду (список закреплён в tools/check_source_rules.cmake), а не включают в модуль в обход.")
    endforeach()
endforeach()
set(_win_want
    "game/antourage/antourage.h" "game/fast_travel.h" "game/floor_crates.h" "game/floor_seam.h"
    "game/interact_table.h" "game/light_table.h"
    "game/mob_spawn.h" "game/network.h" "game/prop_light.h" "game/prop_net_table.h"
    "game/prop_system.h" "game/room.h")
file(STRINGS "${GIGA_ROOT}/src/game/floor_window.h" _win_incs ENCODING UTF-8
     REGEX "^[ \t]*#[ \t]*include")
set(_win_have "")
foreach(_wi IN LISTS _win_incs)
    if(_wi MATCHES "^[ \t]*#[ \t]*include[ \t]*[\"<]([^\">]+)[\">]")
        list(APPEND _win_have "${CMAKE_MATCH_1}")
    endif()
endforeach()
if(NOT "${_win_have}" STREQUAL "${_win_want}")
    # `;` списка рассыпал бы сообщение на несколько «нарушений» — склеиваем.
    string(JOIN ", " _win_have_s ${_win_have})
    string(JOIN ", " _win_want_s ${_win_want})
    list(APPEND GIGA_FAILURES
        "src/game/floor_window.h:1: список включений окна модуля разошёлся с закреплённым — есть `${_win_have_s}`, закреплено `${_win_want_s}`. Новое в окне расширяет КАЖДЫЙ модуль разом: правка окна — решение, закрепи её здесь, в tools/check_source_rules.cmake, тем же коммитом.")
endif()
set(_win_mods 0)
foreach(_fe IN LISTS _floor_entries)
    if(IS_DIRECTORY "${_fe}")
        math(EXPR _win_mods "${_win_mods} + 1")
    endif()
endforeach()
if(_win_mods LESS 3)
    list(APPEND GIGA_FAILURES
        "src/game/floors:1: модулей этажей ${_win_mods} при закреплённом минимуме 3 — гейт стены и окна на пустом каталоге прошёл бы вхолостую.")
endif()

# (е-п) ОКНО МОДУЛЯ ПРОГРАММЫ (S34 Б13 «Сеанс и плеер»): модуль src/game/programs/<имя>
# видит игру только через game/program_window.h, как модуль этажа — через своё окно.
file(GLOB _prog_files "${GIGA_ROOT}/src/game/programs/*.h" "${GIGA_ROOT}/src/game/programs/*.cpp")
foreach(_pf IN LISTS _prog_files)
    file(RELATIVE_PATH _pf_rel "${GIGA_ROOT}" "${_pf}")
    file(STRINGS "${_pf}" _pf_incs ENCODING UTF-8
         REGEX "^[ \t]*#[ \t]*include[ \t]*\"[^\"]+\"")
    foreach(_pi IN LISTS _pf_incs)
        if(NOT _pi MATCHES "^[ \t]*#[ \t]*include[ \t]*\"([^\"]+)\"")
            continue()
        endif()
        set(_pi "${CMAKE_MATCH_1}")
        if(_pi STREQUAL "game/program_window.h" OR _pi MATCHES "${_win_allowed_prefix}"
           OR _pi MATCHES "^game/programs/")
            continue()
        endif()
        list(APPEND GIGA_FAILURES
            "${_pf_rel}:1: модуль программы включает `${_pi}` мимо окна. Модуль пишет мир словами из game/program_window.h и субстратом (world/, core/, ecs/, sim/); новая дверь — в окно на виду, со строкой в tools/check_source_rules.cmake.")
    endforeach()
endforeach()
set(_pwin_want
    "game/item_table.h" "game/npc_pool.h" "game/program_table.h" "game/session_types.h")
file(STRINGS "${GIGA_ROOT}/src/game/program_window.h" _pwin_incs ENCODING UTF-8
     REGEX "^[ \t]*#[ \t]*include")
set(_pwin_have "")
foreach(_wi IN LISTS _pwin_incs)
    if(_wi MATCHES "^[ \t]*#[ \t]*include[ \t]*[\"<]([^\">]+)[\">]")
        list(APPEND _pwin_have "${CMAKE_MATCH_1}")
    endif()
endforeach()
if(NOT "${_pwin_have}" STREQUAL "${_pwin_want}")
    string(JOIN ", " _pwin_have_s ${_pwin_have})
    string(JOIN ", " _pwin_want_s ${_pwin_want})
    list(APPEND GIGA_FAILURES
        "src/game/program_window.h:1: список включений окна программы разошёлся с закреплённым — есть `${_pwin_have_s}`, закреплено `${_pwin_want_s}`. Правка окна расширяет каждый модуль программы: закрепи её здесь тем же коммитом.")
endif()
list(LENGTH _prog_files _prog_n)
if(_prog_n LESS 2)
    list(APPEND GIGA_FAILURES
        "src/game/programs:1: файлов модулей программ ${_prog_n} при закреплённом минимуме 2 — стена окна программы на пустом каталоге прошла бы вхолостую.")
endif()

# (е-а) ОКНО МОДУЛЯ АНОМАЛИИ: модуль src/game/anomalies/<имя>/ видит игру только через
# game/anomalies/anomaly_window.h и свою папку; чужой модуль аномалии ему не виден.
file(GLOB _anom_entries LIST_DIRECTORIES true "${GIGA_ROOT}/src/game/anomalies/*")
set(_anom_module_files "")
set(_anom_mods 0)
foreach(_ae IN LISTS _anom_entries)
    if(IS_DIRECTORY "${_ae}")
        math(EXPR _anom_mods "${_anom_mods} + 1")
        file(GLOB_RECURSE _ae_files "${_ae}/*.h" "${_ae}/*.cpp")
        list(APPEND _anom_module_files ${_ae_files})
    endif()
endforeach()
foreach(_af IN LISTS _anom_module_files)
    file(RELATIVE_PATH _af_rel "${GIGA_ROOT}" "${_af}")
    string(REGEX MATCH "^src/game/anomalies/([^/]+)/" _af_self "${_af_rel}")
    set(_af_self "${CMAKE_MATCH_1}")
    file(STRINGS "${_af}" _af_incs ENCODING UTF-8
         REGEX "^[ \t]*#[ \t]*include[ \t]*\"[^\"]+\"")
    foreach(_ai IN LISTS _af_incs)
        if(NOT _ai MATCHES "^[ \t]*#[ \t]*include[ \t]*\"([^\"]+)\"")
            continue()
        endif()
        set(_ai "${CMAKE_MATCH_1}")
        if(_ai STREQUAL "game/anomalies/anomaly_window.h" OR _ai MATCHES "${_win_allowed_prefix}"
           OR _ai MATCHES "^game/anomalies/${_af_self}/")
            continue()
        endif()
        list(APPEND GIGA_FAILURES
            "${_af_rel}:1: модуль аномалии включает `${_ai}` мимо окна. Модуль пишет мир словами из game/anomalies/anomaly_window.h и субстратом (world/, core/, ecs/, sim/); новая дверь — в окно на виду, со строкой в tools/check_source_rules.cmake.")
    endforeach()
endforeach()
set(_awin_want "cstddef" "cstdint" "vector" "core/math.h" "world/destruct.h"
    "world/material_props.h" "world/types.h" "world/world.h")
file(STRINGS "${GIGA_ROOT}/src/game/anomalies/anomaly_window.h" _awin_incs ENCODING UTF-8
     REGEX "^[ \t]*#[ \t]*include")
set(_awin_have "")
foreach(_wi IN LISTS _awin_incs)
    if(_wi MATCHES "^[ \t]*#[ \t]*include[ \t]*[\"<]([^\">]+)[\">]")
        list(APPEND _awin_have "${CMAKE_MATCH_1}")
    endif()
endforeach()
if(NOT "${_awin_have}" STREQUAL "${_awin_want}")
    string(JOIN ", " _awin_have_s ${_awin_have})
    string(JOIN ", " _awin_want_s ${_awin_want})
    list(APPEND GIGA_FAILURES
        "src/game/anomalies/anomaly_window.h:1: список включений окна аномалии разошёлся с закреплённым — есть `${_awin_have_s}`, закреплено `${_awin_want_s}`. Правка окна расширяет каждый модуль аномалии: закрепи её здесь тем же коммитом.")
endif()
if(_anom_mods LESS 1)
    list(APPEND GIGA_FAILURES
        "src/game/anomalies:1: модулей аномалий ${_anom_mods} при закреплённом минимуме 1 — стена окна аномалии на пустом каталоге прошла бы вхолостую.")
endif()

# (е2) СЛОВА ОКНА — закрытый список (метод timaert R39, 2026-12-04). Окно (е)
# закреплено заголовками, но через них модулю видно ~390 имён игрового слоя; язык
# модуля — те, которыми модули пользуются, и он закрыт манифестом
# tools/module_words.txt. Слово — имя, объявленное с НУЛЕВОГО отступа (функция,
# тип, константа) в игровом заголовке из транзитивного замыкания окна; употребление —
# идентификатор в файле модуля не после `.`/`->`. Новое — красный, неупотребляемое —
# красный: список не врёт ни в одну сторону.
set(_mw_want "")
file(STRINGS "${GIGA_ROOT}/tools/module_words.txt" _mw_lines ENCODING UTF-8)
foreach(_l IN LISTS _mw_lines)
    if(_l MATCHES "^[ \t]*#" OR _l MATCHES "^[ \t]*$")
        continue()
    endif()
    if(_l MATCHES "^([A-Za-z_][A-Za-z0-9_]*)([ \t]|$)")
        list(APPEND _mw_want "${CMAKE_MATCH_1}")
    else()
        list(APPEND GIGA_FAILURES "tools/module_words.txt:1: строка не разобрана: '${_l}'")
    endif()
endforeach()
set(_mw_queue "game/floor_window.h" "game/anomalies/anomaly_window.h")
set(_mw_hdrs "")
while(_mw_queue)
    list(POP_FRONT _mw_queue _mw_h)
    list(FIND _mw_hdrs "${_mw_h}" _mw_at)
    if(_mw_at GREATER -1 OR NOT EXISTS "${GIGA_ROOT}/src/${_mw_h}")
        continue()
    endif()
    list(APPEND _mw_hdrs "${_mw_h}")
    file(STRINGS "${GIGA_ROOT}/src/${_mw_h}" _mw_inc ENCODING UTF-8
         REGEX "^[ \t]*#[ \t]*include[ \t]*\"game/")
    foreach(_i IN LISTS _mw_inc)
        if(_i MATCHES "\"(game/[^\"]+)\"")
            list(APPEND _mw_queue "${CMAKE_MATCH_1}")
        endif()
    endforeach()
endwhile()
list(REMOVE_ITEM _mw_hdrs "game/floor_window.h")
set(_mw_decl "")
foreach(_mw_h IN LISTS _mw_hdrs)
    file(READ "${GIGA_ROOT}/src/${_mw_h}" _mw_body)
    string(REPLACE ";" "," _mw_body "${_mw_body}")
    string(REPLACE "[" "(" _mw_body "${_mw_body}")
    string(REPLACE "]" ")" _mw_body "${_mw_body}")
    string(REPLACE "\n" ";" _mw_body "${_mw_body}")
    foreach(_l IN LISTS _mw_body)
        if(_l MATCHES "^[A-Za-z_][^(,=]*[ \t*&]([a-z_][a-z0-9_]*)[ \t]*\\(")
            list(APPEND _mw_decl "${CMAKE_MATCH_1}")
        elseif(_l MATCHES "^using[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]*=")
            list(APPEND _mw_decl "${CMAKE_MATCH_1}")
        elseif(_l MATCHES "^(inline[ \t]+)?constexpr[^=(]*[ \t*&]([A-Za-z_][A-Za-z0-9_]*)[ \t]*(\\([^)]*\\))?[ \t]*[={]")
            list(APPEND _mw_decl "${CMAKE_MATCH_2}")
        elseif(_l MATCHES ",[ \t]*$" AND NOT _l MATCHES "{")
            continue() # предварительное объявление `struct X;` — тип живёт не здесь
        elseif(_l MATCHES "^(struct|enum class|enum|class)[ \t]+([A-Za-z_][A-Za-z0-9_]*)")
            list(APPEND _mw_decl "${CMAKE_MATCH_2}")
        endif()
    endforeach()
endforeach()
list(REMOVE_DUPLICATES _mw_decl)
list(REMOVE_ITEM _mw_decl return if for while switch sizeof static_assert operator)
foreach(_fm IN LISTS _floor_module_files _anom_module_files)
    file(READ "${_fm}" _mw_text)
    string(REGEX REPLACE "//[^\n]*" " " _mw_text "${_mw_text}")
    string(REGEX REPLACE "[^A-Za-z0-9_.>]+" " " _mw_text " ${_mw_text} ")
    string(REGEX MATCHALL " [A-Za-z_][A-Za-z0-9_]*" _mw_found "${_mw_text}")
    if(_mw_found)
        list(REMOVE_DUPLICATES _mw_found)
        foreach(_t IN LISTS _mw_found)
            string(SUBSTRING "${_t}" 1 -1 _t)
            set(_mw_seen_${_t} 1)
        endforeach()
    endif()
endforeach()
set(_mw_used "")
foreach(_w IN LISTS _mw_decl)
    if(DEFINED _mw_seen_${_w})
        list(APPEND _mw_used "${_w}")
        list(FIND _mw_want "${_w}" _mw_at)
        if(_mw_at LESS 0)
            list(APPEND GIGA_FAILURES
                "tools/module_words.txt:1: НОВОЕ СЛОВО ЯЗЫКА МОДУЛЯ `${_w}` — модуль этажа или аномалии зовёт имя игрового слоя вне закрытого списка. Расширение языка — решение: впиши слово в tools/module_words.txt и таблицу markoaudit/plans/module-language.md тем же коммитом, либо обойдись словами списка.")
        endif()
    endif()
endforeach()
foreach(_w IN LISTS _mw_want)
    list(FIND _mw_used "${_w}" _mw_at)
    if(_mw_at LESS 0)
        list(APPEND GIGA_FAILURES
            "tools/module_words.txt:1: УСТАРЕЛО СЛОВО `${_w}` — ни один модуль этажа или аномалии им не пользуется (или его больше нет в окне), вычеркни.")
    endif()
endforeach()
list(LENGTH _mw_hdrs _mw_hdr_n)
list(LENGTH _mw_decl _mw_decl_n)
list(LENGTH _mw_used _mw_used_n)
if(_mw_hdr_n LESS 10 OR _mw_decl_n LESS 100 OR _mw_used_n LESS 20)
    list(APPEND GIGA_FAILURES
        "tools/check_source_rules.cmake:1: слова окна: заголовков ${_mw_hdr_n}, имён ${_mw_decl_n}, употреблено ${_mw_used_n} — разбор ослеп")
endif()
message("GIGA_MODULE_WORDS headers=${_mw_hdr_n} declared=${_mw_decl_n} used=${_mw_used_n}")

# (д) КАЖДЫЙ ЭТАЖ — СВОЙ МОДУЛЬ (владелец 2026-11-29): значения FloorKind —
# ровно папки src/game/floors/*, один к одному. Здесь жили четыре архетипа без
# папки (Residential/Commercial/Industrial/Derelict) — все рисовались падиком
# под разными правилами, и это была щель для тем. Значение без папки или папка
# без значения — красный.
file(READ "${GIGA_ROOT}/src/game/floor_kind.h" _fk_text)
string(REGEX MATCH "enum class FloorKind[^{]*\\{([^}]*)\\}" _fk_enum "${_fk_text}")
set(_fk_body "${CMAKE_MATCH_1}")
string(REGEX REPLACE "//[^\n]*" "" _fk_body "${_fk_body}")
string(REGEX MATCHALL "[A-Za-z_][A-Za-z0-9_]*" _fk_names "${_fk_body}")
list(REMOVE_ITEM _fk_names Count)
set(_fk_folders "")
foreach(_fe IN LISTS _floor_entries)
    if(IS_DIRECTORY "${_fe}")
        get_filename_component(_fname "${_fe}" NAME)
        list(APPEND _fk_folders "${_fname}")
    endif()
endforeach()
list(LENGTH _fk_names _fk_n)
if(_fk_n EQUAL 0)
    list(APPEND GIGA_FAILURES
        "src/game/floor_kind.h:1: не нашёл значений enum class FloorKind — прибор слеп, правило «вид = папка модуля» не проверено.")
endif()
foreach(_fk IN LISTS _fk_names)
    string(TOLOWER "${_fk}" _fk_low)
    list(FIND _fk_folders "${_fk_low}" _fk_at)
    if(_fk_at LESS 0)
        list(APPEND GIGA_FAILURES
            "src/game/floor_kind.h:1: FloorKind::${_fk} без папки src/game/floors/${_fk_low}/ — вид этажа без своего модуля есть тема (владелец 2026-11-29: каждый этаж — свой модуль). Новый облик — новая папка с манифестом и заявкой, а не значение энума.")
    endif()
endforeach()
foreach(_fname IN LISTS _fk_folders)
    set(_fk_has FALSE)
    foreach(_fk IN LISTS _fk_names)
        string(TOLOWER "${_fk}" _fk_low)
        if(_fk_low STREQUAL _fname)
            set(_fk_has TRUE)
        endif()
    endforeach()
    if(NOT _fk_has)
        list(APPEND GIGA_FAILURES
            "src/game/floors/${_fname}:1: папка модуля без значения FloorKind — шов не может отдать её строки (таблицы floor_gen.cpp ключатся видом). Добавь значение с именем папки.")
    endif()
endforeach()

_giga_scan(_cand_floor_macro "#[ \t]*(define|undef)[ \t]+GIGA_FLOOR_(SELF_|SEAM)"
    "пропуск через стену модулей этажей выдаёт только CMakeLists.txt: GIGA_FLOOR_SELF_<имя> — папке модуля, GIGA_FLOOR_SEAM — шву и тестам. Нужен модулю чужой код — скопируй его в свою папку, а нужен общему коду модуль — иди через таблицы шва floor_gen.cpp/floor_catalog.cpp.")

# (б) в CMakeLists.txt: строки с пропуском закреплены дословно.
file(STRINGS "${GIGA_ROOT}/CMakeLists.txt" _floor_cm_lines ENCODING UTF-8
     REGEX "GIGA_FLOOR_(SEAM|SELF_)")
set(_floor_cm_allowed
    "set(GIGA_FLOOR_SEAM_SOURCES src/game/floor_gen.cpp src/game/floor_catalog.cpp)"
    "set_property(SOURCE \${GIGA_FLOOR_SEAM_SOURCES} APPEND PROPERTY COMPILE_DEFINITIONS GIGA_FLOOR_SEAM)"
    "COMPILE_DEFINITIONS \"GIGA_FLOOR_SELF_\${_floor_name}\")"
    "target_compile_definitions(game_test PRIVATE GIGA_FLOOR_SEAM)")
set(_floor_cm_seen 0)
foreach(_cl IN LISTS _floor_cm_lines)
    string(STRIP "${_cl}" _cl)
    if(_cl MATCHES "^#")
        continue()
    endif()
    list(FIND _floor_cm_allowed "${_cl}" _cl_at)
    if(_cl_at LESS 0)
        list(APPEND GIGA_FAILURES
            "CMakeLists.txt:1: незакреплённый пропуск через стену модулей этажей — `${_cl}`. Шов — ровно floor_gen.cpp и floor_catalog.cpp, пропуск тестов — game_test. Расширить шов — решение владельца: правится здесь, в tools/check_source_rules.cmake, на виду.")
    else()
        math(EXPR _floor_cm_seen "${_floor_cm_seen} + 1")
    endif()
endforeach()
list(LENGTH _floor_cm_allowed _floor_cm_need)
if(NOT _floor_cm_seen EQUAL _floor_cm_need)
    list(APPEND GIGA_FAILURES
        "CMakeLists.txt:1: стена модулей этажей разобрана — из ${_floor_cm_need} закреплённых строк пропуска найдено ${_floor_cm_seen}. Без GIGA_FLOOR_SELF_<имя> модули не соберутся, без шва — тоже. Верни строки, а не снимай #error.")
endif()

# (г) заголовок модуля из общего кода обязан иметь потребителя в общем коде.
# Однократный проход по _inc_files одновременно собирает _floor_engine_incs
# и проверяет форму каждого #include (правило Г5 ниже), чтобы не читать
# 200k-строчный mesh_pack_data.cpp через file(STRINGS) дважды.
set(_inc_dirs "core|world|ecs|sim|game|app|render|input|audio")
file(GLOB_RECURSE _inc_files
    "${GIGA_ROOT}/src/*.cpp" "${GIGA_ROOT}/src/*.h" "${GIGA_ROOT}/src/*.inl"
    "${GIGA_ROOT}/tests/*.cpp" "${GIGA_ROOT}/tests/*.h" "${GIGA_ROOT}/tests/*.inl"
    "${GIGA_ROOT}/tools/*.cpp")
set(_floor_engine_incs "")
set(_inc_seen 0)
set(_inc_form_failures "")
foreach(_file IN LISTS _inc_files)
    string(SUBSTRING "${_file}" ${_giga_root_pfx_len} -1 _rel)
    set(_is_engine FALSE)
    if(_rel MATCHES "^src/" AND NOT _rel MATCHES "^src/game/floors/")
        set(_is_engine TRUE)
        get_filename_component(_ef_stem "${_file}" NAME_WE)
    endif()
    file(STRINGS "${_file}" _incs REGEX "^[ \t]*#[ \t]*include" ENCODING UTF-8)
    foreach(_l IN LISTS _incs)
        math(EXPR _inc_seen "${_inc_seen} + 1")
        if(_is_engine AND _l MATCHES "^[ \t]*#[ \t]*include[ \t]*\"([^\"]+)\"")
            set(_ei "${CMAKE_MATCH_1}")
            get_filename_component(_ei_stem "${_ei}" NAME_WE)
            if(NOT _ei_stem STREQUAL _ef_stem)
                list(APPEND _floor_engine_incs "${_ei}")
            endif()
        endif()
        set(_bad "")
        if(_l MATCHES "\\.\\.")
            set(_bad "«..» в пути включения")
        elseif(_l MATCHES "^[ \t]*#[ \t]*include[ \t]*<(${_inc_dirs})/")
            set(_bad "проектный каталог в угловых скобках — пиши \"<каталог>/…\"")
        elseif(_l MATCHES "^[ \t]*#[ \t]*include[ \t]*\"")
            if(NOT _l MATCHES "^[ \t]*#[ \t]*include[ \t]*\"(${_inc_dirs})/[A-Za-z0-9_/]+\\.(h|inl)\"")
                if(NOT (_rel MATCHES "^tests/" AND _l MATCHES "^[ \t]*#[ \t]*include[ \t]*\"[A-Za-z0-9_]+\\.inl\""))
                    set(_bad "кавычки — только проект в форме \"<каталог>/…\", чужое — в угловых скобках")
                endif()
            endif()
        endif()
        if(NOT _bad STREQUAL "")
            string(STRIP "${_l}" _ls)
            list(APPEND _inc_form_failures "${_rel}: ${_bad}: ${_ls}")
        endif()
    endforeach()
endforeach()
list(REMOVE_DUPLICATES _floor_engine_incs)
foreach(_fm IN LISTS _floor_module_files)
    file(RELATIVE_PATH _fm_rel "${GIGA_ROOT}" "${_fm}")
    file(STRINGS "${_fm}" _fm_incs ENCODING UTF-8
         REGEX "^[ \t]*#[ \t]*include[ \t]*\"[^\"]+\"")
    foreach(_mi IN LISTS _fm_incs)
        if(NOT _mi MATCHES "^[ \t]*#[ \t]*include[ \t]*\"([^\"]+)\"")
            continue()
        endif()
        set(_mi "${CMAKE_MATCH_1}")
        if(_mi MATCHES "^game/floors/")
            continue()
        endif()
        if(_mi STREQUAL "game/floor_window.h")
            continue() # окно и есть вход только для модулей — по замыслу
        endif()
        # ГЛАГОЛ ЯДРА (владелец 2026-12-02, «язык модуля = глаголы ядра»):
        # заголовок ЯДРА (world/core/sim/ecs), который пока включают только
        # модули, — примитив движка (запись материи `world/matter_stamp.h`, закон
        # S16.1 в одном доме), а не «слой тем». «Модульность важнее DRY» остаётся
        # законом для ОБЛИКА этажа: заголовок src/game только для модулей —
        # по-прежнему красное.
        if(_mi MATCHES "^(world|core|sim|ecs)/")
            continue()
        endif()
        list(FIND _floor_engine_incs "${_mi}" _mi_at)
        if(_mi_at LESS 0)
            list(APPEND GIGA_FAILURES
                "${_fm_rel}:1: модуль включает `${_mi}`, а вне папок модулей его не включает никто — это код только для этажей, слой тем поверх модулей. Перенеси его копией в папку модуля (каждому свою) или сделай примитивом движка, которым пользуется и сам движок (floors.md §Module folders).")
        endif()
    endforeach()
endforeach()

# ---- Rule: ОДНА ФОРМА ВКЛЮЧЕНИЯ (S35 п.9, гайка Г5) ---------------------------
# Кавычки — только проект и только «"<каталог>/…"»; угловые скобки — только чужое и
# не вправе назвать проектный каталог; «..» запрещено. Иначе `<game/x.h>`, `"../game/x.h"`
# и голое `"x.h"` пробивают и лестницу, и окна модулей: их гейты читают каталог из пути.
# В tests/ кавычками законно и имя соседнего `.inl` — сюита собирается включением.
if(_inc_form_failures)
    list(APPEND GIGA_FAILURES ${_inc_form_failures})
endif()
if(_inc_seen LESS 500)
    list(APPEND GIGA_FAILURES "правило формы включения: строк #include ${_inc_seen} — разбор ослеп")
endif()
message("GIGA_INCLUDE_FORM lines=${_inc_seen}")

# ---- Rule 8: incomplete toroidal triple (AGENTS.md: x/y/z wrap) -------------
# The world wraps on all three axes, and the failure mode this rule exists for
# is PARTIAL wrapping: a distance computed with wrap_delta_f on two axes and a
# bare subtraction on the third. Every such window is a seam bug — the entity
# 2 m across the seam reads as ~254 m away on the unwrapped axis.
# markoaudit/systems/05-torus.md §1.2 lists the live instances and their
# symptoms (interaction/loot/possession blind at the y seam, hearing and 3D
# audio deaf through the z seam, grenade and ricochet leaving the world).
#
# Mechanics: every src/ line mentioning wrap_delta opens a window of 4 lines
# above to 7 below (the shape of one distance computation). The window's
# wrapped axes are the first arguments of its wrap_delta_f calls; its raw axes
# are same-axis bare subtractions (`a.y - b.y`). Wrapping SOME axes while
# subtracting ANOTHER bare is the finding. A window that wraps nothing is NOT:
# purely local math is allowed to be flat; the crime is mixing. Ported
# 2026-08-18 from the audit's python scan, whose 11 hits were each verified by
# hand with 0 false positives (05-torus.md §7.3-B).
#
# THE BASELINE BELOW IS A RATCHET, NOT AN ALLOWLIST. The known violations are
# recorded as file|wrapped|raw signatures with a count. Anything new fails at
# its line. Fixing one fails too — with a message telling you to shrink the
# baseline in the same commit — so the number can only go down. Do not add
# rows; wrap the missing axis instead (three wrap_delta_f calls today,
# wrap_delta3 once src/core/wrap.h grows the vector form the audit proposes).
file(GLOB_RECURSE GIGA_TRIPLE_FILES
    "${GIGA_ROOT}/src/*.cpp" "${GIGA_ROOT}/src/*.h" "${GIGA_ROOT}/src/*.inl")

# 2026-08-18: los.cpp / noise.cpp / spatial_audio.cpp rows deleted — their z
# axes wrap now (owner's verdict; the "z does not wrap" comments cited AGENTS.md
# for the opposite of what it says). The ratchet held: 11 -> 8.
# 2026-08-19: BASELINE EMPTY. All 11 original windows rewritten on the wrap.h
# vector forms (wrap_dist2) or wrapped honestly (los/noise/audio z). The
# ratchet's whole arc: 11 -> 8 -> 7 -> 0 in two days. Keep the list empty —
# rule 8 above now fails ANY new incomplete triple at its exact line.
set(GIGA_TRIPLE_BASELINE "")

set(GIGA_TRIPLE_HITS "")   # "<sig>@@@<relpath>:<line>" — sig plus the exact spot
set(GIGA_TRIPLE_SIGS "")   # "<relpath>|wrapped=..|raw=.." — one entry per finding
set(GIGA_TRIPLE_WINDOWS 0)

foreach(_file IN LISTS _cand_wrap_delta)
    _giga_read_lines("${_file}" _lines)
    # Candidate lines first, so the windowing below touches only the ~150
    # wrap_delta sites instead of every line of every file.
    set(_cands "")
    set(_ix 0)
    foreach(_ln IN LISTS _lines)
        string(FIND "${_ln}" "wrap_delta" _wd)
        if(_wd GREATER_EQUAL 0)
            string(FIND "${_ln}" "giga-check: allow" _ex)
            if(_ex LESS 0)
                list(APPEND _cands ${_ix})
            endif()
        endif()
        math(EXPR _ix "${_ix} + 1")
    endforeach()
    if(_cands STREQUAL "")
        continue()
    endif()
    list(LENGTH _lines _n)
    file(RELATIVE_PATH _rel "${GIGA_ROOT}" "${_file}")
    set(_skip -1)
    foreach(_i IN LISTS _cands)
        # After a finding the scan jumps past its window (the python original
        # did the same), so one mixed computation is one finding, not four
        # overlapping ones.
        if(_i LESS _skip)
            continue()
        endif()
        math(EXPR _lo "${_i} - 4")
        if(_lo LESS 0)
            set(_lo 0)
        endif()
        math(EXPR _hi "${_i} + 8")
        if(_hi GREATER _n)
            set(_hi ${_n})
        endif()
        math(EXPR _wlen "${_hi} - ${_lo}")
        list(SUBLIST _lines ${_lo} ${_wlen} _wl)
        list(JOIN _wl "\n" _win)
        _giga_restore_line(_win)
        # `;` must not survive into the regex input: MATCHALL returns its
        # matches AS A LIST, so a match containing a semicolon (`a.y - b.y;` —
        # i.e. almost every statement-final subtraction) is split at it and the
        # per-match recapture below sees a fragment with no boundary character
        # and silently extracts nothing. Found by mutation on landing day: the
        # scan saw 1 of the 11 known violations, and the 10 it missed were
        # exactly the statement-final ones. `#` keeps the boundary property
        # ([^A-Za-z0-9_]) and appears in no pattern here.
        string(REPLACE ";" "#" _win "${_win}")
        math(EXPR GIGA_TRIPLE_WINDOWS "${GIGA_TRIPLE_WINDOWS} + 1")

        # Axes this window wraps: first argument of each wrap_delta_f call.
        string(REGEX MATCHALL "wrap_delta_f[ \t\r\n]*\\([ \t\r\n]*[^,]*\\.([xyz])" _wm "${_win}")
        set(_wrapped "")
        foreach(_m IN LISTS _wm)
            string(REGEX MATCH "[xyz]$" _ax "${_m}")
            list(APPEND _wrapped "${_ax}")
        endforeach()
        if(_wrapped STREQUAL "")
            continue()
        endif()
        list(REMOVE_DUPLICATES _wrapped)

        # Axes this window subtracts bare: `<expr>.a - <expr>.a`, same axis on
        # both sides. The trailing non-identifier class is the manual word
        # boundary CMake regex lacks — without it `a.z - b.zoom` would read as
        # a bare z. The window is padded with one space so a subtraction on the
        # last line still has its boundary character.
        set(_raws "")
        string(REGEX MATCHALL "[A-Za-z0-9_.]*\\.([xyz])[ \t]*-[ \t]*[A-Za-z_][A-Za-z0-9_.]*\\.([xyz])[^A-Za-z0-9_]" _rm "${_win} ")
        foreach(_m IN LISTS _rm)
            string(REGEX MATCH "\\.([xyz])[ \t]*-[ \t]*[A-Za-z_][A-Za-z0-9_.]*\\.([xyz])[^A-Za-z0-9_]$" _mm "${_m}")
            if(CMAKE_MATCH_1 STREQUAL CMAKE_MATCH_2)
                list(APPEND _raws "${CMAKE_MATCH_1}")
            endif()
        endforeach()
        if(_raws STREQUAL "")
            continue()
        endif()
        list(REMOVE_DUPLICATES _raws)

        set(_missing "")
        foreach(_ax IN LISTS _raws)
            list(FIND _wrapped "${_ax}" _inw)
            if(_inw LESS 0)
                list(APPEND _missing "${_ax}")
            endif()
        endforeach()
        if(_missing STREQUAL "")
            continue()
        endif()
        list(SORT _wrapped)
        list(SORT _missing)
        list(JOIN _wrapped "," _ws)
        list(JOIN _missing "," _ms)
        math(EXPR _lineno "${_i} + 1")
        set(_sig "${_rel}|wrapped=${_ws}|raw=${_ms}")
        list(APPEND GIGA_TRIPLE_HITS "${_sig}@@@${_rel}:${_lineno}")
        list(APPEND GIGA_TRIPLE_SIGS "${_sig}")
        set(_skip ${_hi})
    endforeach()
endforeach()

# Blindness guard, same reasoning as files_scanned: the tree carries ~150+
# wrap_delta call sites, so a window count below 50 means the glob or the
# window logic broke and the rule is asserting nothing.
if(GIGA_TRIPLE_WINDOWS LESS 50)
    message(FATAL_ERROR
        "check_source_rules rule 8: only ${GIGA_TRIPLE_WINDOWS} wrap_delta "
        "windows scanned, the tree has ~150+. The scan went blind — fix the "
        "scan, do not delete it. A check that silently sees nothing is worse "
        "than no check.")
endif()

set(_uniq "${GIGA_TRIPLE_SIGS}")
if(NOT _uniq STREQUAL "")
    list(REMOVE_DUPLICATES _uniq)
endif()

set(_bsigs "")
set(_bcounts "")
foreach(_b IN LISTS GIGA_TRIPLE_BASELINE)
    string(REGEX MATCH "^(.*)\\|([0-9]+)$" _dummy "${_b}")
    list(APPEND _bsigs "${CMAKE_MATCH_1}")
    list(APPEND _bcounts "${CMAKE_MATCH_2}")
endforeach()

foreach(_sig IN LISTS _uniq)
    set(_cnt 0)
    foreach(_s IN LISTS GIGA_TRIPLE_SIGS)
        if(_s STREQUAL _sig)
            math(EXPR _cnt "${_cnt} + 1")
        endif()
    endforeach()
    list(FIND _bsigs "${_sig}" _bi)
    set(_bcnt 0)
    if(_bi GREATER_EQUAL 0)
        list(GET _bcounts ${_bi} _bcnt)
    endif()
    if(_cnt GREATER _bcnt)
        # Name every site of this signature: the developer's new line is among
        # them, and the baseline count in the message says how many are old.
        foreach(_h IN LISTS GIGA_TRIPLE_HITS)
            string(FIND "${_h}" "${_sig}@@@" _pos)
            if(_pos EQUAL 0)
                string(REPLACE "${_sig}@@@" "" _at "${_h}")
                list(APPEND GIGA_FAILURES
                    "${_at}: incomplete toroidal triple — this window wraps [${_sig}] but subtracts another axis bare. ${_cnt} such windows in this file, baseline allows ${_bcnt}. Wrap the missing axis with wrap_delta_f (AGENTS.md: x/y/z wrap, symptoms in markoaudit/systems/05-torus.md §1.2). Never widen GIGA_TRIPLE_BASELINE.")
            endif()
        endforeach()
    elseif(_cnt LESS _bcnt)
        list(APPEND GIGA_FAILURES
            "tools/check_source_rules.cmake:1: torus-triple ratchet — signature [${_sig}] now has ${_cnt} windows, baseline says ${_bcnt}. You fixed one: shrink that row of GIGA_TRIPLE_BASELINE in the SAME commit so the ratchet keeps holding at the new, lower number.")
    endif()
endforeach()

foreach(_bsig IN LISTS _bsigs)
    list(FIND _uniq "${_bsig}" _fi)
    if(_fi LESS 0)
        list(APPEND GIGA_FAILURES
            "tools/check_source_rules.cmake:1: torus-triple ratchet — baseline row [${_bsig}] matches nothing in the tree any more. All its windows are fixed: delete the row in the SAME commit, so the baseline never outlives the defects it records.")
    endif()
endforeach()

message("GIGA_TORUS_TRIPLE windows_scanned=${GIGA_TRIPLE_WINDOWS}")

# ---- Rule 9: grid-size literals are banned in shaders ----------------------
# CMakeLists.txt parses kMacroDim/kSubDim/kCellSize out of src/world/types.h
# (and the light-grid shape out of src/render/gpu_light_grid.h) at configure
# time and passes them to every glslc call as GIGA_* -D macros. That block is
# the ONLY legal source of the world's shape in GLSL. Before it existed the
# numbers were retyped per shader and drifted: prop.frag divided by a
# hand-computed 76.8 where the C++ side passes 64, and shadow_march.glsl
# carried a "lockstep" copy nothing enforced. The macroisation itself was
# proven behaviour-preserving on landing day: all 25 .spv byte-identical
# before/after.
#
# Banned spellings: 128 (any fraction), 127 (the wrap mask 128-1), float 256.x
# (the world extent). Bare integer 256 stays legal — light_grid.comp's
# sTile[256] is a workgroup tile, not the world. 0.25/2.0/64 are NOT banned:
# they are common as colours, phases and workgroup sizes, and a rule that
# cries wolf gets an allow-comment pasted on reflex, which is worse than no
# rule. `#define GIGA_` is banned so an in-file define cannot shadow the -D.
file(GLOB GIGA_SHADER_FILES
    "${GIGA_ROOT}/shaders/*.vert" "${GIGA_ROOT}/shaders/*.frag"
    "${GIGA_ROOT}/shaders/*.comp" "${GIGA_ROOT}/shaders/*.glsl")
list(LENGTH GIGA_SHADER_FILES _giga_shader_count)
if(_giga_shader_count LESS 10)
    message(FATAL_ERROR
        "check_source_rules rule 9: only ${_giga_shader_count} shader files "
        "globbed — the tree has 25+. The glob went blind; fix it, do not "
        "delete the rule.")
endif()
# A regex passed INTO _giga_scan is macro-substituted and therefore parsed
# twice, so a `\\.` written here reaches the engine as a bare `.` (any char) —
# measured on landing day: the 256 rule matched `sTile[256]` and `256u`.
# Bracket classes `[.]` survive both parses; never use backslash escapes in
# these arguments.
# СУФФИКС ЛИТЕРАЛА — ДЫРА, ЧЕРЕЗ КОТОРУЮ ПРАВИЛО ПРОПУСКАЛО СВОЙ ЖЕ ДЕФЕКТ.
# Хвостовой класс `[^A-Za-z0-9_...]` исключает БУКВЫ, а `u`/`U`/`f`/`F` — буквы:
# `127)` ловилось, `127u` проходило насквозь. Замерено 2026-09-23 прогоном
# регулярок через `cmake -P` на пробных строках, и дефект был НЕ гипотетический
# — `shaders/medium_sim.comp:279` нёс декод сетки `ci & 127u` со сдвигами 7/14
# при зелёном гейте, то есть ровно ту «маску, пережившую изменение размера
# сетки», ради которой правило и написано. Суффикс теперь СЪЕДАЕТСЯ явной
# группой перед хвостом, так что литерал опознаётся в любой записи.
#
# Почему не запрещён hex (`0x7F`, `0x80`): в дереве они законны и не про сетку
# — `0x7Fu` это потолок семибитного счётчика тишины, `0x7FEB352Du` — константа
# хеша, `0x80000000u` — бит-страж страницы. Запрет кричал бы волком на три
# честные строки, а правило само предупреждает абзацем выше, чем это кончается.
_giga_scan(GIGA_SHADER_FILES "[^A-Za-z0-9_.]128([.][0-9]*)?[uUfF]?[^A-Za-z0-9_]"
    "grid literal 128 is banned in shaders — use GIGA_MACRO_DIM (passed via -D from CMakeLists, parsed out of src/world/types.h). Retyped copies of the grid are how prop.frag ended up dividing by 76.8 against the C++ side's 64.")
_giga_scan(GIGA_SHADER_FILES "[^A-Za-z0-9_.]127[uU]?[^A-Za-z0-9_.]"
    "wrap-mask literal 127 is banned in shaders — spell it (GIGA_MACRO_DIM - 1) so the mask cannot outlive a grid resize.")
_giga_scan(GIGA_SHADER_FILES "[^A-Za-z0-9_.]256[.][0-9]*[fF]?[^A-Za-z0-9_]"
    "world-extent literal 256.x is banned in shaders — derive it: float(GIGA_MACRO_DIM) * GIGA_CELL_SIZE.")
# GIGA_-prefixed FEATURE switches (GIGA_ALBEDO_ARRAY, GIGA_SHADOW_SET,
# GIGA_VOLUMETRIC_GRID_BINDINGS) are an existing in-shader convention and stay
# legal; only the six grid macros owned by CMakeLists may not be shadowed.
_giga_scan(GIGA_SHADER_FILES "#[ \t]*define[ \t]+GIGA_(MACRO_DIM|SUB_DIM|CELL_SIZE|LIGHT_GRID_DIM|LIGHT_GRID_CELL|LIGHT_CELL_BYTES)"
    "defining this grid macro inside a shader is banned — it would silently shadow the -D value CMakeLists parsed out of the C++ headers. The build system is the only writer of the six GIGA_ grid macros.")

# ---- Verdict ---------------------------------------------------------------
# ---- Guard: every test suite must be compiled by somebody ------------------
# A `tests/suite_*.inl` reaches a compiler only if some `tests/*.cpp` names it in
# an `#include`, and it reaches ctest only if its `test_*_all()` entry point is
# actually called. Neither is enforced by the build, and nothing else in this
# file could notice: the globs above happily SCAN an .inl that no translation
# unit parses, so a dead suite satisfies every rule here while asserting nothing.
#
# Not hypothetical, and the instance is worse than the WILL_FAIL defect that
# prompted this audit. `tests/suite_navcache.inl` is 733 lines with 104 CHECK
# sites and was born dead: commit 56c9c6a added src/game/nav_cache.cpp,
# src/game/nav_cache.h and the suite, and did NOT touch tests/game_test.cpp, so
# the `#include` was never written. That commit's subject says "pinned".
# CORRECTED 2026-07-29: an earlier version of this comment said "floor_stream.cpp
# calls nav_cache on every floor load". That is FALSE and it was the whole
# justification for the urgency. src/game/floor_stream.cpp gates the entire path
# on `if (!navCacheDir_.empty())`, the only caller of set_nav_cache_dir
# (src/game/floor_stream.h:95) anywhere in the tree is tests/game_test.cpp:3765,
# src/app/main.cpp never sets it, and floor_stream.h:200 labels the field
# `// empty = on-disk nav cache disabled`. The app uses a separate nav::AsyncBake
# path instead. Accurately: nav_cache is reachable from production code and
# enabled only by a test. The rule below is still worth having — 733 lines of
# uncompiled assertions is a defect regardless of who calls the subject — but it
# is a testing-integrity defect, not a live gameplay one. For
# scale: WILL_FAIL at least caught 1 transition in 7; this caught 0 in 104.
#
# Needs no compiler, which is the point — it is a text rule that would have
# failed the day 56c9c6a landed.
#
# ESCAPE HATCH, deliberately in-file rather than a central allowlist: a suite
# still being written carries a comment LINE STARTING with
# `// giga-check: unwired-suite` plus a reason. Keeping the exemption next to
# the code means it is deleted by the same edit that wires the suite up,
# instead of rotting in a list nobody re-reads — which is the failure mode of
# every allowlist that only ever grows. Line-start is REQUIRED: a plain
# substring match let ordinary prose mentioning the token ("the exemption is
# GONE, do not re-add it") silently disable the gate for that file.
file(GLOB GIGA_SUITE_FILES "${GIGA_ROOT}/tests/suite_*.inl")
file(GLOB GIGA_TEST_TUS "${GIGA_ROOT}/tests/*.cpp")

set(GIGA_TU_TEXT "")
foreach(_tu IN LISTS GIGA_TEST_TUS)
    file(READ "${_tu}" _tu_body)
    string(APPEND GIGA_TU_TEXT "${_tu_body}")
endforeach()

foreach(_suite IN LISTS GIGA_SUITE_FILES)
    get_filename_component(_suite_name "${_suite}" NAME)
    file(RELATIVE_PATH _suite_rel "${GIGA_ROOT}" "${_suite}")
    file(READ "${_suite}" _suite_body)

    # An exemption is a directive LINE: `// giga-check: unwired-suite <reason>`. Match it
    # only when the directive is the leading content of a `//` comment (optionally after
    # whitespace), never mid-prose. A plain string(FIND) over the whole body could not tell
    # a live directive from a comment that merely QUOTES the string, so a WIRED header
    # saying "the exemption is gone" would silently exempt the suite and skip its
    # wired/`reached` audit (the suite_economy.inl false positive, fixed in 742b638).
    set(_suite_exempt FALSE)
    string(REGEX MATCHALL "(^|\n)[ \t]*//[ \t]*giga-check: unwired-suite[ \t]" _suite_exempt_hits "${_suite_body}")
    if(_suite_exempt_hits)
        set(_suite_exempt TRUE)
    endif()
    if(_suite_exempt)
        message("unwired-suite-exempt=${_suite_rel}")
        continue()
    endif()

    string(FIND "${GIGA_TU_TEXT}" "#include \"${_suite_name}\"" _suite_included)
    if(_suite_included EQUAL -1)
        list(APPEND GIGA_FAILURES
            "${_suite_rel}:1: compiled by NOBODY — no tests/*.cpp contains #include \"${_suite_name}\", so every assertion in it is dead text. Add the include to the right test translation unit AND call its test_*_all() from that file's main. If it is still being written, put a line starting `// giga-check: unwired-suite <reason>` in it and delete that line when you wire it up.")
        continue()
    endif()

    # Included, so it compiles. Now check it is actually REACHED: an entry point
    # nobody calls is the same defect one layer in, and the compiler is perfectly
    # happy to build a static function that is never invoked.
    # Match on `void ` alone, which subsumes `static void ` - do NOT require `static`.
    # Measured 2026-07-29: 22 of the 23 entry points are `static void`, and exactly one is bare
    # `void` (tests/suite_speech.inl:612 `void test_speech_all()`). Requiring `static` made that
    # one suite's 81 CHECK sites invisible to the dispatch half of this guard, which is the same
    # class of defect the guard exists to catch - a check that silently sees nothing. Found by an
    # agent auditing the guard rather than by the guard itself, which is the argument for auditing
    # new gates instead of trusting them because they are new.
    string(REGEX MATCHALL "void test_[A-Za-z0-9_]*_all\\(\\)" _entries "${_suite_body}")
    foreach(_entry_decl IN LISTS _entries)
        string(REGEX REPLACE "^void " "" _entry "${_entry_decl}")
        string(REGEX REPLACE "\\(\\)$" "" _entry "${_entry}")
        string(FIND "${GIGA_TU_TEXT}" "${_entry}();" _entry_called)
        if(_entry_called EQUAL -1)
            list(APPEND GIGA_FAILURES
                "${_suite_rel}:1: ${_entry}() is defined but never called from any tests/*.cpp — the suite is compiled and then skipped. Dispatch it from the relevant main().")
        endif()
    endforeach()
endforeach()

# ---- Rule: ГЕНЕРАТОР ПИШЕТ ТАБЛИЦУ С LF НА ЛЮБОЙ ОС (2026-11-13) ------------
#
# Питон в текстовом режиме переводит "\n" в разделитель строк ХОЗЯИНА: на
# Windows выход генератора без `newline="\n"` ложится с CRLF, и `tables_fresh`,
# сверяющий выход ПОБАЙТНО с закоммиченным LF-файлом, краснеет — на маке при
# этом зелено всё. Так `gen_action_table.py` и `gen_verb_table.py` держали
# Windows-лег красным с 2026-11-06, а увидеть это мог только CI зеркала, который
# сам лежал по квоте артефактов. Правило — текстовое, на любой машине: каждое
# открытие на запись в `tools/gen_*.py` обязано назвать `newline="\n"`.
# Только `"w"`: в двоичном режиме параметра `newline` нет, и он не нужен.
# Строки с `;` file(STRINGS) расщепил бы, но открытия на запись их не несут,
# а REGEX отбирает ровно их — поэтому без номера строки, с самим текстом.
file(GLOB GIGA_TABLE_GENERATORS RELATIVE "${GIGA_ROOT}" "${GIGA_ROOT}/tools/gen_*.py")
foreach(_gen IN LISTS GIGA_TABLE_GENERATORS)
    file(STRINGS "${GIGA_ROOT}/${_gen}" _gen_writes REGEX "open\\(.*[\"']w[\"']")
    foreach(_w IN LISTS _gen_writes)
        if(NOT _w MATCHES "newline=[\"]\\\\n[\"]")
            string(STRIP "${_w}" _w)
            list(APPEND GIGA_FAILURES
                "${_gen}: открытие на запись без newline=\"\\n\" — на Windows таблица ляжет с CRLF и tables_fresh покраснеет: `${_w}`")
        endif()
    endforeach()
endforeach()

# --- ДВА ПРОЕКТА НЕ ПЕРЕСЕКАЮТСЯ (решение владельца 2026-10-06) ---------------
#
# Браузерная ГИГАХРУЩ на TypeScript живёт в СВОЁМ репозитории
# (`Jirnyak/gigahrush`). Этот — C++23-движок, и пересекаться они не должны «нигде
# и никак».
#
# ПОВОД — НЕ ГИПОТЕЗА, А СЛУЧИВШЕЕСЯ. Ветка `backup/origin-main-2026-08-06`
# держала 902 коммита браузерного проекта, влитых сюда мержами («merge: integrate
# gitlab main», «Merge branch 'main' of marko1olo/gigahrush»): в её вершине лежало
# 1342 файла `.ts` рядом с 206 C++. В main это НЕ попало (проверено
# принадлежностью: ни один из мержей загрязнения не предок main), ветка снесена
# 2026-10-06 в обоих remote. Но память о том, что так делать нельзя, — не защита:
# защита — вот этот прибор.
#
# Почему именно такой список: он ловит не «похожее на веб», а ЯДРО чужого
# проекта — его язык (`.ts`/`.tsx`) и его манифесты сборки. `index.html` НЕ
# запрещён сознательно: это лендинг ЭТОГО проекта («GIGAHRUSH 2 sequel with C++23
# 3D engine»), и запрет по расширению `.html` пинал бы его наравне с чужим кодом.
# ЛОЖНОЕ СРАБАТЫВАНИЕ, НАЙДЕННОЕ ПРОГОНОМ ЭТОГО ЖЕ ГЕЙТА, А НЕ РЕВЬЮ: CMake зовёт
# свои файлы штампов `compiler_depend.ts` — расширение то же, TypeScript ни при чём,
# и первый прогон дал десятки отказов из `build/`. Поэтому артефакты сборки
# исключены ПО ПУТИ, а не по содержимому: `build/` не репозиторий, он продукт.
# Записано здесь, потому что «гейт, который ловит сам себя», — это ровно та
# стоимость, которую обещает каждый новый прибор, и платить её дважды незачем.
file(GLOB_RECURSE GIGA_FOREIGN_TS
     RELATIVE "${GIGA_ROOT}"
     "${GIGA_ROOT}/*.ts" "${GIGA_ROOT}/*.tsx")
list(FILTER GIGA_FOREIGN_TS EXCLUDE REGEX "^build")
foreach(_f IN LISTS GIGA_FOREIGN_TS)
    list(APPEND GIGA_FAILURES
        "${_f}:1: TypeScript в C++-репозитории — браузерная ГИГАХРУЩ живёт в Jirnyak/gigahrush, и два проекта не пересекаются (решение владельца 2026-10-06). Прецедент: 902 коммита чужого проекта, влитых мержем.")
endforeach()
foreach(_manifest package.json package-lock.json tsconfig.json wrangler.toml)
    if(EXISTS "${GIGA_ROOT}/${_manifest}")
        list(APPEND GIGA_FAILURES
            "${_manifest}:1: манифест сборки чужого (браузерного) проекта в C++-репозитории — два проекта не пересекаются (решение владельца 2026-10-06).")
    endif()
endforeach()

# ---- Rule: КОНТЕНТ НЕ НАЗЫВАЕТСЯ В КОДЕ (владелец 2026-12-01) ----------------
# «Главное чтобы паучиха не была захардкожена в ядро — кроме систем ядра; если
# есть что-то такое — сноси». Конкретный моб и эффект — СТРОКИ таблиц
# (data/mobs.csv, data/effects.csv); код знает только системы — поведение, канал,
# флаг, колонку, — которые контент выбирает строкой. Запрещено `MobKind::<Имя>`
# (кроме `Count`) в src/ вне модулей этажей (контент по закону:
# ростер этажа называет своих мобов) и генерируемых таблиц (*_table.cpp). Тесты
# судят конкретные строки законно и не сканируются.
#
# Ведомость tools/content_ledger.txt — пары «файл имя», ТОЛЬКО ТАЕТ: новая пара
# краснеет, пара без живой строки краснеет («вычеркни тем же коммитом»). Комментарий
# (после `//`, строка с `*`) — текст о контенте, не код, и не судится.
set(_giga_cl_path "${GIGA_ROOT}/tools/content_ledger.txt")
set(_giga_cl_keys "")
if(EXISTS "${_giga_cl_path}")
    # Через _giga_read_lines, а не file(STRINGS): `;` в комментарии ведомости
    # рассыпал бы строку на элементы списка (ловушка MATCHALL/списков CMake).
    _giga_read_lines("${_giga_cl_path}" _giga_cl_rows)
    foreach(_row IN LISTS _giga_cl_rows)
        _giga_restore_line(_row)
        if(_row MATCHES "^[ \t]*#" OR _row MATCHES "^[ \t]*$")
            continue()
        endif()
        if(_row MATCHES "^([^ \t]+)[ \t]+(MobKind::[A-Za-z0-9_]+)[ \t]*$")
            list(APPEND _giga_cl_keys "${CMAKE_MATCH_1}|${CMAKE_MATCH_2}")
        else()
            list(APPEND GIGA_FAILURES
                "tools/content_ledger.txt:1: строка ведомости не по форме «файл MobKind::Имя»: '${_row}'")
        endif()
    endforeach()
else()
    list(APPEND GIGA_FAILURES
        "tools/content_ledger.txt:1: ведомости стены контента нет — стена без ведомости видит всё и молчит о долге.")
endif()
set(_giga_cl_seen "")
set(_giga_cl_hits 0)
foreach(_f IN LISTS _cand_mobkind)
    file(RELATIVE_PATH _rel "${GIGA_ROOT}" "${_f}")
    if(_rel MATCHES "^src/game/floors/" OR _rel MATCHES "_table\\.cpp$")
        continue()
    endif()
    file(READ "${_f}" _giga_cl_raw)
    if(NOT _giga_cl_raw MATCHES "MobKind::[A-Z]")
        continue()
    endif()
    _giga_split_lines(_giga_cl_raw _giga_cl_lines)
    set(_ln 0)
    foreach(_l IN LISTS _giga_cl_lines)
        math(EXPR _ln "${_ln} + 1")
        _giga_restore_line(_l)
        string(STRIP "${_l}" _ls)
        if(_ls MATCHES "^(\\*|//)")
            continue()
        endif()
        string(FIND "${_l}" "//" _cpos)
        if(_cpos GREATER -1)
            string(SUBSTRING "${_l}" 0 ${_cpos} _l)
        endif()
        string(REGEX MATCHALL "MobKind::[A-Z][A-Za-z0-9_]*" _hits "${_l}")
        foreach(_h IN LISTS _hits)
            if(_h MATCHES "::Count$")
                continue()
            endif()
            math(EXPR _giga_cl_hits "${_giga_cl_hits} + 1")
            set(_key "${_rel}|${_h}")
            list(FIND _giga_cl_keys "${_key}" _ki)
            if(_ki EQUAL -1)
                list(APPEND GIGA_FAILURES
                    "${_rel}:${_ln}: '${_h}' — конкретный контент назван в коде. Код знает системы (поведение, канал, флаг, колонку), строку выбирает таблица. Приведи к системе или снеси (владелец 2026-12-01), ведомость tools/content_ledger.txt только тает.")
            else()
                list(APPEND _giga_cl_seen "${_key}")
            endif()
        endforeach()
    endforeach()
endforeach()
foreach(_key IN LISTS _giga_cl_keys)
    list(FIND _giga_cl_seen "${_key}" _si)
    if(_si EQUAL -1)
        string(REPLACE "|" " " _row "${_key}")
        list(APPEND GIGA_FAILURES
            "tools/content_ledger.txt:1: пара '${_row}' больше не живёт в коде — вычеркни её тем же коммитом (ведомость только тает).")
    endif()
endforeach()
list(LENGTH _giga_cl_keys _giga_cl_n)
message("GIGA_CONTENT_WALL ledger=${_giga_cl_n} names_in_code=${_giga_cl_hits}")

# ── ТЕСТЫ — ЗАКРЫТЫЙ СПИСОК (AGENTS.md, закон 2026-12-02) ──────────────────
# Новый файл в tests/ или новый add_test — красный: тест вводится только после
# обсуждения с владельцем. Снос вычёркивает строку тем же коммитом; список тает.
set(GIGA_TEST_FILES
    game_test.cpp macro_bench.cpp medium_test.cpp perceive_bench.cpp rigid_bench.cpp
    sim_bench.cpp suite_action.inl suite_antourage.inl suite_barter.inl
    suite_budgets.inl suite_chronicle.inl suite_clearance.inl
    suite_climb.inl suite_content.inl suite_craft.inl suite_deathcause.inl
    suite_destruct.inl suite_doors.inl
    suite_economy.inl suite_eventsweb.inl suite_faction2.inl suite_floor_modules.inl suite_floorcatalog.inl
    suite_geomwriter.inl suite_gravity_regimes.inl suite_isotropy.inl suite_keybind.inl
    suite_kray.inl suite_lightbake.inl suite_lightvis.inl suite_loottable.inl
    suite_macrosim.inl suite_needs.inl suite_noise.inl
    suite_npcpool.inl suite_packs.inl suite_particles.inl suite_peleng.inl
    suite_perceive.inl suite_persist.inl suite_place.inl suite_prebuild.inl
    suite_presence.inl suite_props.inl suite_props_game.inl suite_ragdoll_bubble.inl
    suite_rebake.inl suite_rooms_object.inl suite_rpg.inl
    suite_saveload.inl
    suite_serve.inl suite_session.inl suite_settle.inl suite_shooter.inl
    suite_shotsub.inl suite_soak.inl
    suite_speech.inl suite_surface.inl suite_utilai.inl suite_verbs.inl
    suite_zonenav.inl verlet_test.cpp world_test.cpp zone_fixture.inl)
set(GIGA_TEST_NAMES
    world_test medium_test verlet_test game_test source_rules wired tables_fresh
    csv_columns row_law ladder ladder_acyclic core_lock)
file(GLOB _gt_found RELATIVE "${GIGA_ROOT}/tests" "${GIGA_ROOT}/tests/*")
foreach(_f IN LISTS _gt_found)
    list(FIND GIGA_TEST_FILES "${_f}" _gti)
    if(_gti EQUAL -1)
        list(APPEND GIGA_FAILURES "tests/${_f}: новый тест вне закрытого списка — вводится только после обсуждения с владельцем (AGENTS.md); закон, который проверяет компилятор, — static_assert в коде игры")
    endif()
endforeach()
foreach(_f IN LISTS GIGA_TEST_FILES)
    if(NOT EXISTS "${GIGA_ROOT}/tests/${_f}")
        list(APPEND GIGA_FAILURES "tests/${_f}: файла нет — вычеркни его из GIGA_TEST_FILES тем же коммитом (список только тает)")
    endif()
endforeach()
file(STRINGS "${GIGA_ROOT}/CMakeLists.txt" _gt_calls REGEX "add_test[ \t]*\\(")
set(_gt_names)
foreach(_l IN LISTS _gt_calls)
    if(_l MATCHES "^[ \t]*#")
        continue()
    endif()
    if(_l MATCHES "add_test[ \t]*\\(NAME ([A-Za-z0-9_]+)")
        list(APPEND _gt_names "${CMAKE_MATCH_1}")
    else()
        list(APPEND GIGA_FAILURES "CMakeLists.txt: add_test без NAME — закрытый список тестов не видит такую регистрацию")
    endif()
endforeach()
foreach(_n IN LISTS _gt_names)
    list(FIND GIGA_TEST_NAMES "${_n}" _gti)
    if(_gti EQUAL -1)
        list(APPEND GIGA_FAILURES "CMakeLists.txt: add_test ${_n} вне закрытого списка GIGA_TEST_NAMES — новый тест только после обсуждения с владельцем (AGENTS.md)")
    endif()
endforeach()
foreach(_n IN LISTS GIGA_TEST_NAMES)
    list(FIND _gt_names "${_n}" _gti)
    if(_gti EQUAL -1)
        list(APPEND GIGA_FAILURES "CMakeLists.txt: тест ${_n} из GIGA_TEST_NAMES не зарегистрирован — вычеркни строку тем же коммитом")
    endif()
endforeach()
list(LENGTH GIGA_TEST_FILES _gt_nf)
list(LENGTH _gt_names _gt_nn)
message("GIGA_TESTS files=${_gt_nf} ctest=${_gt_nn}")

# ── КОММЕНТАРИИ: ТРИ ОДНОСТРОЧНЫХ РОДА (AGENTS.md, закон 2026-12-02) ─────────
# Блок длиннее двух строк, шапка файла, дата/§/S-номер в комментарии и хвост
# у #include краснеют без ведомости; счёт строк и хвостов — потолок, только вниз.
# Сгенерированное (первая строка `// GENERATED by tools/gen_*.py`) вне суда.
# Потолки доски ядра (tools/code_map.py --numbers): судит гейт ladder, рост стережёт core_lock.
set(GIGA_BOARD_DOORS_CEILING 662)
set(GIGA_BOARD_TEST_DOORS_CEILING 10)
set(GIGA_BOARD_ORPHAN_DOORS_CEILING 4)
set(GIGA_BOARD_WRITERS_CEILING 196)
set(GIGA_COMMENT_LINES_CEILING 1922)
set(GIGA_COMMENT_TAILS_CEILING 1782)
set(GIGA_TEST_COMMENT_LINES_CEILING 2306)
set(GIGA_TEST_COMMENT_TAILS_CEILING 1485)
set(_gct_lines 0)
set(_gct_tails 0)
file(GLOB_RECURSE _gc_files RELATIVE "${GIGA_ROOT}"
    "${GIGA_ROOT}/src/*.h" "${GIGA_ROOT}/src/*.cpp" "${GIGA_ROOT}/src/*.inl"
    "${GIGA_ROOT}/shaders/*.vert" "${GIGA_ROOT}/shaders/*.frag"
    "${GIGA_ROOT}/shaders/*.comp" "${GIGA_ROOT}/shaders/*.glsl"
    "${GIGA_ROOT}/tests/*.cpp" "${GIGA_ROOT}/tests/*.inl")
set(_gc_lines 0)
set(_gc_tails 0)
set(_gc_judged 0)
set(_gc_gen_n 0)
foreach(_f IN LISTS _gc_files)
    file(READ "${GIGA_ROOT}/${_f}" _head LIMIT 64)
    if(_head MATCHES "^// GENERATED by tools/gen_[a-z_]+\\.py")
        math(EXPR _gc_gen_n "${_gc_gen_n} + 1")
        continue()
    endif()
    file(READ "${GIGA_ROOT}/${_f}" _b)
    math(EXPR _gc_judged "${_gc_judged} + 1")
    string(REPLACE ";" "," _b "\n${_b}")
    string(REGEX REPLACE "\n[ \t]*//[ \t]*giga-check:[^\n]*" "\n" _b "${_b}")
    string(REGEX MATCHALL "\n[ \t]*//" _m "${_b}")
    list(LENGTH _m _n)
    string(REGEX MATCHALL "\n[ \t]*[^ \t\n/][^\n]*[^:\n]//" _m "${_b}")
    list(LENGTH _m _nt)
    if(_f MATCHES "^tests/")
        math(EXPR _gct_lines "${_gct_lines} + ${_n}")
        math(EXPR _gct_tails "${_gct_tails} + ${_nt}")
    else()
        math(EXPR _gc_lines "${_gc_lines} + ${_n}")
        math(EXPR _gc_tails "${_gc_tails} + ${_nt}")
    endif()
    if(_b MATCHES "\n[ \t]*//[^\n]*\n[ \t]*//[^\n]*\n[ \t]*//")
        list(APPEND GIGA_FAILURES "${_f}: комментарий длиннее двух строк — закон трёх однострочных (AGENTS.md); история живёт в git, закон в CANON")
    endif()
    if(_b MATCHES "^\n([ \t]*(#pragma once|#ifndef [A-Za-z0-9_]+|#define [A-Za-z0-9_]+|#version [0-9]+[^\n]*)?[ \t]*\n)*[ \t]*//")
        list(APPEND GIGA_FAILURES "${_f}: шапка файла — закон трёх однострочных (AGENTS.md)")
    endif()
    if(_b MATCHES "//[^\n]*(20[0-9][0-9]-[01][0-9]-[0-3][0-9]|§ ?[0-9]|[^A-Za-z0-9_]S[0-9][0-9]?([.][0-9]+)?[^A-Za-z0-9_.])")
        list(APPEND GIGA_FAILURES "${_f}: дата, § или S-номер в комментарии — история живёт в git (AGENTS.md)")
    endif()
    if(_b MATCHES "\n[ \t]*#[ \t]*include[^\n]*//")
        list(APPEND GIGA_FAILURES "${_f}: хвост у #include — это утверждение о чужом файле (AGENTS.md)")
    endif()
endforeach()
if(_gc_lines GREATER GIGA_COMMENT_LINES_CEILING)
    list(APPEND GIGA_FAILURES "строк-комментариев ${_gc_lines} > потолка ${GIGA_COMMENT_LINES_CEILING}: число только вниз — нужна новая строка, сними лишнюю (AGENTS.md)")
endif()
if(_gc_tails GREATER GIGA_COMMENT_TAILS_CEILING)
    list(APPEND GIGA_FAILURES "хвостовых комментариев ${_gc_tails} > потолка ${GIGA_COMMENT_TAILS_CEILING}: число только вниз (AGENTS.md)")
endif()
if(_gct_lines GREATER GIGA_TEST_COMMENT_LINES_CEILING)
    list(APPEND GIGA_FAILURES "строк-комментариев в tests/ ${_gct_lines} > потолка ${GIGA_TEST_COMMENT_LINES_CEILING}: число только вниз (AGENTS.md)")
endif()
if(_gct_tails GREATER GIGA_TEST_COMMENT_TAILS_CEILING)
    list(APPEND GIGA_FAILURES "хвостовых комментариев в tests/ ${_gct_tails} > потолка ${GIGA_TEST_COMMENT_TAILS_CEILING}: число только вниз (AGENTS.md)")
endif()
message("GIGA_TEST_COMMENTS lines=${_gct_lines}/${GIGA_TEST_COMMENT_LINES_CEILING} tails=${_gct_tails}/${GIGA_TEST_COMMENT_TAILS_CEILING}")
message("GIGA_COMMENTS files=${_gc_judged} generated=${_gc_gen_n} lines=${_gc_lines}/${GIGA_COMMENT_LINES_CEILING} tails=${_gc_tails}/${GIGA_COMMENT_TAILS_CEILING}")

# Сценарий стенда — слова консоли в --exec, не ветка в оболочке; счёт равен потолку, на нуле — стена.
set(GIGA_ACTIONS_CEILING 0)
set(_ga_n 0)
foreach(_f IN LISTS _cand_actions)
    file(READ "${_f}" _b)
    string(REPLACE ";" "," _b "${_b}")
    string(REGEX MATCHALL "shotAction|\"--action\"" _m "${_b}")
    list(LENGTH _m _k)
    math(EXPR _ga_n "${_ga_n} + ${_k}")
endforeach()
if(_ga_n GREATER GIGA_ACTIONS_CEILING)
    list(APPEND GIGA_FAILURES "сценарии --action: ${_ga_n} упоминаний shotAction/\"--action\" > потолка ${GIGA_ACTIONS_CEILING} — сценарий стенда пишется словами консоли в --exec, ветка в main.cpp запрещена (владелец: «говно-сценарии прямо в main — это нам урок»)")
elseif(_ga_n LESS GIGA_ACTIONS_CEILING)
    list(APPEND GIGA_FAILURES "сценарии --action: ${_ga_n} упоминаний < потолка ${GIGA_ACTIONS_CEILING} — опусти GIGA_ACTIONS_CEILING до ${_ga_n} тем же коммитом")
endif()
message("GIGA_ACTIONS mentions=${_ga_n}/${GIGA_ACTIONS_CEILING}")

# Ловушка: GLOB собирает любой .cpp из каталога, даже неотслеженный, — снесённый файл из старой рабочей копии молча возвращается в сборку.
set(GIGA_GRAVES
    "src/game/samosbor.cpp" "src/game/samosbor.h"
    "src/sim/diffusion.cpp" "src/sim/diffusion.h"
    "src/game/growth.cpp" "src/game/growth.h"
    "src/game/brains/brain_registry.cpp" "src/game/brains/brain_registry.h"
    "tests/suite_samosbor.inl" "tests/suite_samosbor2.inl"
    "tests/suite_samosborhud.inl" "tests/suite_diffusion.inl")
set(_gg_back 0)
foreach(_g IN LISTS GIGA_GRAVES)
    if(EXISTS "${GIGA_ROOT}/${_g}")
        math(EXPR _gg_back "${_gg_back} + 1")
        list(APPEND GIGA_FAILURES "снесённый файл вернулся: ${_g} — он снят словом владельца и лежит в истории git; сотри его из рабочего каталога, в индекс не добавляй (AGENTS.md, «Рабочий каталог целиком не коммитится»)")
    endif()
endforeach()
list(LENGTH GIGA_GRAVES _gg_n)
if(_gg_n LESS 12)
    list(APPEND GIGA_FAILURES "список снесённых файлов GIGA_GRAVES короче 12 строк (${_gg_n}): строки из него не вычёркивают")
endif()
message("GIGA_GRAVES listed=${_gg_n} back=${_gg_back}")

list(LENGTH GIGA_FAILURES GIGA_FAILURE_COUNT)
if(GIGA_FAILURE_COUNT GREATER 0)
    message("GIGA_SOURCE_RULES=FAIL")
    foreach(_f IN LISTS GIGA_FAILURES)
        message("- ${_f}")
    endforeach()
    message(FATAL_ERROR
        "${GIGA_FAILURE_COUNT} source-rule violation(s). These are AGENTS.md hard "
        "rules; fix the code, do not weaken the check. For a genuine false "
        "positive add `giga-check: allow` on the line with a reason.")
endif()

# One line, not two, and that is the whole point. Both tokens are load-bearing for
# the ctest pin in CMakeLists.txt: the verdict proves a rule was actually asserted,
# the count proves the glob still saw the tree. CTest's PASS_REGULAR_EXPRESSION is a
# single regex over the whole output and a list of them ORs rather than ANDs, so the
# only way to demand BOTH is to emit them adjacent. Keep them on one line, in this
# order, and keep the `=` spellings — Docs/specs/05 §2.1 and problems.md quote them.
message("GIGA_SOURCE_RULES=PASS files_scanned=${GIGA_FILES_SCANNED}")
