# Mechanical enforcement of the AGENTS.md source rules that no compiler on this
# host can enforce: core and game without platform headers, the floor-module walls
# and their word list, torus distance, content named in code, the comment law.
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
# because without it every doc comment naming a banned token would fire.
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
            # tree naming a banned token would fire.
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
# scanned. Every rule below was bypassed there. So the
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
# THREE file sets need guarding, not one. GIGA_ALL_FILES drives the candidate index
# below; GIGA_CORE_FILES and GIGA_GAME_FILES name the layering sets. Guarding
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
    "the candidate index of every rule below")

_giga_cxx_candidates(GIGA_CORE_CANDIDATES src/world src/sim src/ecs src/core)
_giga_require_covered(GIGA_CORE_CANDIDATES GIGA_CORE_FILES "GIGA_CORE_FILES"
    "the giga_core no-platform-header rule")

_giga_cxx_candidates(GIGA_GAME_CANDIDATES src/game)
_giga_require_covered(GIGA_GAME_CANDIDATES GIGA_GAME_FILES "GIGA_GAME_FILES"
    "the giga_game headless rule")

# Единый быстрый индекс кандидатов по GIGA_ALL_FILES (один file(READ) на файл
# + C++ string(FIND)), чтобы тяжёлые генерируемые файлы вроде mesh_pack_data.cpp
# не проходили через _giga_read_lines и десятки regex'ов впустую.
set(_cand_core_plat "")
set(_cand_game_plat "")
set(_cand_floor_macro "")
set(_cand_wrap_delta "")
set(_cand_satiate "")
set(_cand_act_window "")
set(_cand_bubble "")

string(LENGTH "${GIGA_ROOT}/" _giga_root_pfx_len)
foreach(_f IN LISTS GIGA_ALL_FILES)
    file(READ "${_f}" _raw)
    string(SUBSTRING "${_f}" ${_giga_root_pfx_len} -1 _frel)

    string(FIND "${_raw}" "GIGA_FLOOR_" _p)
    if(_p GREATER_EQUAL 0)
        list(APPEND _cand_floor_macro "${_f}")
    endif()

    if(_frel MATCHES "^src/")
        string(FIND "${_raw}" "wrap_delta" _p)
        if(_p GREATER_EQUAL 0)
            list(APPEND _cand_wrap_delta "${_f}")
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

# ---- Rule 4: giga_core must not see the platform --------------------------
_giga_scan(_cand_core_plat "include[ \t]*[<\"](SDL3?/|vulkan/|imgui|GLFW/)"
    "giga_core (src/world, src/sim, src/ecs, src/core) must not include SDL, Vulkan, ImGui or GLFW — that is what keeps the sim headless-testable and embeddable (AGENTS.md: Core stays dependency-free).")

# ---- Rule 5: giga_game must stay headless --------------------------------
_giga_scan(_cand_game_plat "include[ \t]*[<\"](SDL3?/|vulkan/|imgui|GLFW/)"
    "src/game (giga_game) must not include platform headers — the society sim has to run without a GPU via giga_headless (AGENTS.md: Gameplay macro-systems live in giga_game).")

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
# Гейт заголовка props.csv (CANON S32 П4г): таблица держит ТОЛЬКО модель (и ВВ
# до эпика «всё — материя»); любая колонка смысла (interact/verbs/craft_station/
# light*/flicker) валит сборку.
set(_giga_props_csv "${GIGA_ROOT}/data/props.csv")
if(EXISTS "${_giga_props_csv}")
    file(STRINGS "${_giga_props_csv}" _giga_props_head LIMIT_COUNT 1 ENCODING UTF-8)
    set(_giga_props_want
        "id,name,shape,mat,mass_g,size_x_m,size_y_m,size_z_m,fill_mat,fill_kg")
    if(NOT "${_giga_props_head}" STREQUAL "${_giga_props_want}")
        list(APPEND GIGA_FAILURES
            "data/props.csv:1: шапка props.csv обязана содержать только колонки модели (`${_giga_props_want}`), получено `${_giga_props_head}` (смысл живёт в interactables.csv/lights.csv, П4г)")
    endif()
endif()
# ---- Rule: РАССТОЯНИЕ ДО НАБЛЮДАТЕЛЯ ЧИТАЕТ ТОЛЬКО `presence` --------------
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
# БЕЛЫЙ СПИСОК ПОИМЁННЫЙ, и он печатается. Сегодня в нём ДВА файла — владелец вопроса:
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
# отказ.
set(GIGA_PRESENCE_OWNER
    "src/sim/presence.h"
    "src/sim/presence.cpp")
foreach(_po IN LISTS GIGA_PRESENCE_OWNER)
    if(NOT EXISTS "${GIGA_ROOT}/${_po}")
        list(APPEND GIGA_FAILURES
            "${_po}:1: владельца вопроса «где наблюдатель» нет на месте — запрет на камерные радиусы в sim/game ослеп и охраняет пустоту. Либо система присутствия переехала и правило устарело, либо она снесена: и то и другое решает человек, молчать нельзя.")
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
                "${_bubble_rel}:${_ln}: '${CMAKE_MATCH_2}' — чтение расстояния до наблюдателя в sim/game. Симуляция ИЗОТРОПНА: каждый воплощённый получает проход независимо от расстояния до игрока. Удешевлять по удалённости можно ТОЛЬКО через систему присутствия [sim/presence.h]: presence_register с уровнем, классом, бюджетом и ЗАМЕРЕННОЙ ценой штуки, и только если суспенд КОММУТИРУЕТ с миром. Регистрировать потребителя, чей выход читают навигация, клиренс, нужды или решатель, нельзя вовсе — это решение владельца. Геймплейный радиус (`playerPos` обыска и охоты) — другой предмет и он жив.")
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
    "game/prop_light.h"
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
set(_awin_want "cstddef" "cstdint" "vector" "core/math.h" "game/room.h" "world/destruct.h"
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

# (е-м) ОКНО МОДУЛЯ МОЗГА: модуль src/game/brains/<имя>/ видит игру только через
# game/brains/brain_window.h и свою папку; файл вне папки модуля судится тем же правилом.
file(GLOB_RECURSE _brain_module_files "${GIGA_ROOT}/src/game/brains/*.h" "${GIGA_ROOT}/src/game/brains/*.cpp")
list(REMOVE_ITEM _brain_module_files "${GIGA_ROOT}/src/game/brains/brain_window.h")
file(GLOB _brain_entries LIST_DIRECTORIES true "${GIGA_ROOT}/src/game/brains/*")
set(_brain_mods 0)
foreach(_be IN LISTS _brain_entries)
    if(IS_DIRECTORY "${_be}")
        math(EXPR _brain_mods "${_brain_mods} + 1")
    endif()
endforeach()
foreach(_bf IN LISTS _brain_module_files)
    file(RELATIVE_PATH _bf_rel "${GIGA_ROOT}" "${_bf}")
    set(_bf_self "")
    if(_bf_rel MATCHES "^src/game/brains/([^/]+)/")
        set(_bf_self "${CMAKE_MATCH_1}")
    endif()
    file(STRINGS "${_bf}" _bf_incs ENCODING UTF-8
         REGEX "^[ \t]*#[ \t]*include[ \t]*\"[^\"]+\"")
    foreach(_bi IN LISTS _bf_incs)
        if(NOT _bi MATCHES "^[ \t]*#[ \t]*include[ \t]*\"([^\"]+)\"")
            continue()
        endif()
        set(_bi "${CMAKE_MATCH_1}")
        if(_bi STREQUAL "game/brains/brain_window.h"
           OR _bi MATCHES "${_win_allowed_prefix}"
           OR (NOT _bf_self STREQUAL "" AND _bi MATCHES "^game/brains/${_bf_self}/"))
            continue()
        endif()
        list(APPEND GIGA_FAILURES
            "${_bf_rel}:1: модуль мозга включает `${_bi}` мимо окна. Модуль живёт в src/game/brains/<имя>/ и пишет мир словами из game/brains/brain_window.h и субстратом (world/, core/, ecs/, sim/), а новая дверь идёт в окно на виду со строкой в tools/check_source_rules.cmake.")
    endforeach()
endforeach()
set(_bwin_want_brain_window "bit" "cstdint" "core/math.h" "core/row_law.h" "game/brain_face.h"
    "game/equip.h" "game/interact_table.h" "game/ranged_table.h" "game/steer_rank.h"
    "game/weapon_table.h")
foreach(_bw IN ITEMS brain_window)
    file(STRINGS "${GIGA_ROOT}/src/game/brains/${_bw}.h" _bwin_incs ENCODING UTF-8
         REGEX "^[ \t]*#[ \t]*include")
    set(_bwin_have "")
    foreach(_wi IN LISTS _bwin_incs)
        if(_wi MATCHES "^[ \t]*#[ \t]*include[ \t]*[\"<]([^\">]+)[\">]")
            list(APPEND _bwin_have "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    if(NOT "${_bwin_have}" STREQUAL "${_bwin_want_${_bw}}")
        string(JOIN ", " _bwin_have_s ${_bwin_have})
        string(JOIN ", " _bwin_want_s ${_bwin_want_${_bw}})
        list(APPEND GIGA_FAILURES
            "src/game/brains/${_bw}.h:1: список включений окна мозга разошёлся с закреплённым — есть `${_bwin_have_s}`, закреплено `${_bwin_want_s}`. Правка окна расширяет каждый модуль мозга: закрепи её здесь тем же коммитом.")
    endif()
endforeach()
if(_brain_mods LESS 2)
    list(APPEND GIGA_FAILURES
        "src/game/brains:1: модулей мозга ${_brain_mods} при закреплённом минимуме 2 — стена окна мозга на пустом каталоге прошла бы вхолостую.")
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
# Вид модуля судится замыканием СВОЕГО окна: модуль этажа чужого окна не видит, и его
# локальное имя не делает словом имя из окна мозга.
set(_mw_root_floor "game/floor_window.h" "game/anomalies/anomaly_window.h")
set(_mw_root_anomaly "game/floor_window.h" "game/anomalies/anomaly_window.h")
set(_mw_root_brain "game/brains/brain_window.h")
set(_mw_files_floor ${_floor_module_files})
set(_mw_files_anomaly ${_anom_module_files})
set(_mw_files_brain ${_brain_module_files})
set(_mw_hdrs_all "")
set(_mw_decl_all "")
set(_mw_used "")
set(_mw_kind_counts "")
foreach(_k IN ITEMS floor anomaly brain)
    set(_mw_queue ${_mw_root_${_k}})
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
        if(NOT DEFINED _mw_hdecl_${_mw_h})
            set(_mw_hd "")
            file(READ "${GIGA_ROOT}/src/${_mw_h}" _mw_body)
            string(REPLACE ";" "," _mw_body "${_mw_body}")
            string(REGEX REPLACE "(struct|class|enum)([ \t]+)\\[\\[[a-z]+\\]\\][ \t]*" "\\1\\2" _mw_body "${_mw_body}")
            string(REPLACE "[" "(" _mw_body "${_mw_body}")
            string(REPLACE "]" ")" _mw_body "${_mw_body}")
            string(REPLACE "\n" ";" _mw_body "${_mw_body}")
            foreach(_l IN LISTS _mw_body)
                if(_l MATCHES "^[A-Za-z_][^(,=]*[ \t*&]([a-z_][a-z0-9_]*)[ \t]*\\(")
                    list(APPEND _mw_hd "${CMAKE_MATCH_1}")
                elseif(_l MATCHES "^using[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]*=")
                    list(APPEND _mw_hd "${CMAKE_MATCH_1}")
                elseif(_l MATCHES "^(inline[ \t]+)?constexpr[^=(]*[ \t*&]([A-Za-z_][A-Za-z0-9_]*)[ \t]*(\\([^)]*\\))?[ \t]*[={]")
                    list(APPEND _mw_hd "${CMAKE_MATCH_2}")
                elseif(_l MATCHES ",[ \t]*$" AND NOT _l MATCHES "{")
                    continue() # предварительное объявление `struct X;` — тип живёт не здесь
                elseif(_l MATCHES "^(struct|enum class|enum|class)[ \t]+([A-Za-z_][A-Za-z0-9_]*)")
                    list(APPEND _mw_hd "${CMAKE_MATCH_2}")
                endif()
            endforeach()
            set(_mw_hdecl_${_mw_h} "${_mw_hd}")
        endif()
        list(APPEND _mw_decl ${_mw_hdecl_${_mw_h}})
    endforeach()
    if(_mw_decl)
        list(REMOVE_DUPLICATES _mw_decl)
        list(REMOVE_ITEM _mw_decl return if for while switch sizeof static_assert operator)
    endif()
    foreach(_fm IN LISTS _mw_files_${_k})
        file(READ "${_fm}" _mw_text)
        string(REGEX REPLACE "//[^\n]*" " " _mw_text "${_mw_text}")
        string(REGEX REPLACE "[^A-Za-z0-9_.>]+" " " _mw_text " ${_mw_text} ")
        string(REGEX MATCHALL " [A-Za-z_][A-Za-z0-9_]*" _mw_found "${_mw_text}")
        if(_mw_found)
            list(REMOVE_DUPLICATES _mw_found)
            foreach(_t IN LISTS _mw_found)
                string(SUBSTRING "${_t}" 1 -1 _t)
                set(_mw_seen_${_k}_${_t} 1)
            endforeach()
        endif()
    endforeach()
    set(_mw_kind_n 0)
    foreach(_w IN LISTS _mw_decl)
        if(DEFINED _mw_seen_${_k}_${_w})
            list(APPEND _mw_used "${_w}")
            math(EXPR _mw_kind_n "${_mw_kind_n} + 1")
        endif()
    endforeach()
    list(APPEND _mw_kind_counts "${_k}=${_mw_kind_n}")
    list(APPEND _mw_hdrs_all ${_mw_hdrs})
    list(APPEND _mw_decl_all ${_mw_decl})
endforeach()
list(REMOVE_DUPLICATES _mw_used)
list(REMOVE_DUPLICATES _mw_hdrs_all)
list(REMOVE_DUPLICATES _mw_decl_all)
foreach(_w IN LISTS _mw_used)
    list(FIND _mw_want "${_w}" _mw_at)
    if(_mw_at LESS 0)
        list(APPEND GIGA_FAILURES
            "tools/module_words.txt:1: НОВОЕ СЛОВО ЯЗЫКА МОДУЛЯ `${_w}` — модуль этажа, аномалии или мозга зовёт имя игрового слоя вне закрытого списка. Расширение языка — решение: впиши слово в tools/module_words.txt и таблицу markoaudit/plans/module-language.md тем же коммитом, либо обойдись словами списка.")
    endif()
endforeach()
foreach(_w IN LISTS _mw_want)
    list(FIND _mw_used "${_w}" _mw_at)
    if(_mw_at LESS 0)
        list(APPEND GIGA_FAILURES
            "tools/module_words.txt:1: УСТАРЕЛО СЛОВО `${_w}` — ни один модуль этажа, аномалии или мозга им не пользуется (или его больше нет в окне), вычеркни.")
    endif()
endforeach()
list(LENGTH _mw_hdrs_all _mw_hdr_n)
list(LENGTH _mw_decl_all _mw_decl_n)
list(LENGTH _mw_used _mw_used_n)
if(_mw_hdr_n LESS 10 OR _mw_decl_n LESS 100 OR _mw_used_n LESS 20)
    list(APPEND GIGA_FAILURES
        "tools/check_source_rules.cmake:1: слова окна: заголовков ${_mw_hdr_n}, имён ${_mw_decl_n}, употреблено ${_mw_used_n} — разбор ослеп")
endif()
string(JOIN " " _mw_kind_counts_s ${_mw_kind_counts})
message("GIGA_MODULE_WORDS headers=${_mw_hdr_n} declared=${_mw_decl_n} used=${_mw_used_n} ${_mw_kind_counts_s}")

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
    "пропуск через стену модулей этажей выдаёт только CMakeLists.txt: GIGA_FLOOR_SELF_<имя> — папке модуля, GIGA_FLOOR_SEAM — шву. Нужен модулю чужой код — скопируй его в свою папку, а нужен общему коду модуль — иди через таблицы шва floor_gen.cpp.")

# (б) в CMakeLists.txt: строки с пропуском закреплены дословно.
file(STRINGS "${GIGA_ROOT}/CMakeLists.txt" _floor_cm_lines ENCODING UTF-8
     REGEX "GIGA_FLOOR_(SEAM|SELF_)")
set(_floor_cm_allowed
    "set(GIGA_FLOOR_SEAM_SOURCES src/game/floor_gen.cpp)"
    "set_property(SOURCE \${GIGA_FLOOR_SEAM_SOURCES} APPEND PROPERTY COMPILE_DEFINITIONS GIGA_FLOOR_SEAM)"
    "COMPILE_DEFINITIONS \"GIGA_FLOOR_SELF_\${_floor_name}\")")
set(_floor_cm_seen 0)
foreach(_cl IN LISTS _floor_cm_lines)
    string(STRIP "${_cl}" _cl)
    if(_cl MATCHES "^#")
        continue()
    endif()
    list(FIND _floor_cm_allowed "${_cl}" _cl_at)
    if(_cl_at LESS 0)
        list(APPEND GIGA_FAILURES
            "CMakeLists.txt:1: незакреплённый пропуск через стену модулей этажей — `${_cl}`. Шов — ровно floor_gen.cpp. Расширить шов — решение владельца: правится здесь, в tools/check_source_rules.cmake, на виду.")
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
#
# Mechanics: every src/ line mentioning wrap_delta opens a window of 4 lines
# above to 7 below (the shape of one distance computation). The window's
# wrapped axes are the first arguments of its wrap_delta_f calls; its raw axes
# are same-axis bare subtractions (`a.y - b.y`). Wrapping SOME axes while
# subtracting ANOTHER bare is the finding. A window that wraps nothing is NOT:
# purely local math is allowed to be flat; the crime is mixing.
#
# Any finding fails at its line: wrap the missing axis.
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
        list(APPEND GIGA_FAILURES
            "${_rel}:${_lineno}: incomplete toroidal triple — this window wraps [${_ws}] but subtracts [${_ms}] bare. Wrap the missing axis with wrap_delta_f (AGENTS.md: x/y/z wrap).")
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

# ---- Rule: КОНТЕНТ НЕ НАЗЫВАЕТСЯ В КОДЕ -----------------------------------------
# Строка таблицы — контент: код ядра и оболочки зовёт систему (поведение, канал, столбец), а не имя
# строки (BASIS, раздел 7: «Система знает системы, а не контент другой системы»). Имя строки в коде:
#   перечислитель перечисления строк — `MobKind::Имя`, `SoundRow::Имя`, `PropId::Имя`;
#   поиск строки по имени — `interact_row(…)`, `light_row(…)`, `material_row(…)`, `container_row(…)`;
#   константа строки действия `kAct<Имя>` из action_table.h;
#   род интерактора `InteractKind::Имя` — имя вещи в роли словаря.
# Стена на нуле, весь src/ кроме модулей этажей: MobKind, FloorKind, ContainerKind, ParticleKind и поиск
# по строковому литералу `*_by_name("…")`, `*_by_string("…")`, `*_cond("…")`.
# Храповики, число только вниз: ядро и отдельно оболочка — остальные имена строк. Тела модулей контента
# (этажи, программы, аномалии, мозги) называют строки по закону: их ростер и есть контент.
# Словари столбцов (значение из закрытого списка генератора) — закон: по ним код ветвится свободно.
# Сторожа слепоты: каждое перечисление сгенерированных файлов стоит в одном из списков; шаблоны находят
# имена в модулях этажей; имена действий прочитаны из заголовка; файлов ядра не меньше сотни.
set(GIGA_CONTENT_NAMES_CEILING 46)
set(GIGA_CONTENT_NAMES_SHELL_CEILING 13)
set(_cw_zero MobKind FloorKind ContainerKind ParticleKind)
set(_cw_debt PropId PoseId FormId SoundRow InteractKind)
set(_cw_dict ActCost AnomalyMode PropPoint DesignWhen DialogueShow DialogueCover LookKind FormPrim
    FormRole FormOrgan QuestSource CueFrom VerbDoor MatPhase)
set(_cw_opaque InteractId LightId)
list(JOIN _cw_zero "|" _cw_zero_alt)
list(JOIN _cw_debt "|" _cw_debt_alt)
set(_cw_b "[^A-Za-z0-9_]")
set(_cw_re_zero "${_cw_b}(${_cw_zero_alt})::[A-Z][A-Za-z0-9_]*")
set(_cw_re_debt "${_cw_b}(${_cw_debt_alt})::[A-Z][A-Za-z0-9_]*")
set(_cw_re_row "${_cw_b}(interact|light|material|container)_row[ \t\n]*[(]")
set(_cw_re_lit "${_cw_b}[a-z][a-z0-9_]*(_by_name|_by_string|_cond)[ \t\n]*[(][ \t\n]*\"")
set(_cw_re_act "${_cw_b}kAct[A-Z][A-Za-z0-9_]*")
set(_cw_acts "")
if(EXISTS "${GIGA_ROOT}/src/game/action_table.h")
    file(STRINGS "${GIGA_ROOT}/src/game/action_table.h" _cw_lines
         REGEX "^inline constexpr ActionId k[A-Za-z0-9_]+ = [0-9]+")
    foreach(_cw_x IN LISTS _cw_lines)
        string(REGEX REPLACE "^inline constexpr ActionId (k[A-Za-z0-9_]+) .*" "\\1" _cw_x "${_cw_x}")
        list(APPEND _cw_acts "${_cw_x}")
    endforeach()
endif()
set(_cw_core 0)
set(_cw_shell 0)
set(_cw_wall 0)
set(_cw_files 0)
set(_cw_floor_names 0)
set(_cw_floor_rows 0)
set(_cw_seen "")
set(_cw_where_core "")
set(_cw_where_shell "")
file(GLOB_RECURSE _cw_all RELATIVE "${GIGA_ROOT}"
    "${GIGA_ROOT}/src/*.h" "${GIGA_ROOT}/src/*.cpp" "${GIGA_ROOT}/src/*.inl")
foreach(_cw_f IN LISTS _cw_all)
    file(READ "${GIGA_ROOT}/${_cw_f}" _cw_t)
    if(_cw_t MATCHES "^// GENERATED by tools/gen_[a-z_]+\\.py")
        string(REGEX MATCHALL "enum class [A-Za-z0-9]+ :" _cw_e "${_cw_t}")
        foreach(_cw_x IN LISTS _cw_e)
            string(REGEX REPLACE "enum class ([A-Za-z0-9]+) :" "\\1" _cw_x "${_cw_x}")
            list(APPEND _cw_seen "${_cw_x}")
        endforeach()
        continue()
    endif()
    # `;` и скобки рассыпают список CMake; комментарий — текст о контенте, а не код.
    string(REPLACE ";" "," _cw_t "\n${_cw_t}")
    string(REGEX REPLACE "[][\\\\]" " " _cw_t "${_cw_t}")
    string(REGEX REPLACE "//[^\n]*" "" _cw_t "${_cw_t}")
    if(_cw_f MATCHES "^src/game/floors/")
        string(REGEX MATCHALL "${_cw_re_debt}" _cw_h "${_cw_t}")
        list(LENGTH _cw_h _cw_n)
        math(EXPR _cw_floor_names "${_cw_floor_names} + ${_cw_n}")
        string(REGEX MATCHALL "${_cw_re_row}" _cw_h "${_cw_t}")
        list(LENGTH _cw_h _cw_n)
        math(EXPR _cw_floor_rows "${_cw_floor_rows} + ${_cw_n}")
        continue()
    endif()
    string(REGEX MATCHALL "${_cw_re_zero}" _cw_h "${_cw_t}")
    list(FILTER _cw_h EXCLUDE REGEX "::Count$")
    string(REGEX MATCHALL "${_cw_re_lit}" _cw_h2 "${_cw_t}")
    foreach(_cw_x IN LISTS _cw_h _cw_h2)
        math(EXPR _cw_wall "${_cw_wall} + 1")
        string(REGEX REPLACE "^[^A-Za-z0-9_]" "" _cw_x "${_cw_x}")
        string(REGEX REPLACE "[ \t\n]+" "" _cw_x "${_cw_x}")
        list(APPEND GIGA_FAILURES
            "${_cw_f}: '${_cw_x}' — конкретный контент назван в коде. Код знает системы (поведение, канал, столбец), строку выбирает таблица. Приведи к системе или снеси.")
    endforeach()
    if(_cw_f MATCHES "^src/game/programs/" OR _cw_f MATCHES "^src/game/(anomalies|brains)/[^/]+/")
        continue()
    endif()
    string(REGEX MATCHALL "${_cw_re_debt}" _cw_h "${_cw_t}")
    list(FILTER _cw_h EXCLUDE REGEX "::Count$")
    list(LENGTH _cw_h _cw_n)
    string(REGEX MATCHALL "${_cw_re_row}" _cw_h "${_cw_t}")
    list(LENGTH _cw_h _cw_n2)
    math(EXPR _cw_n "${_cw_n} + ${_cw_n2}")
    string(REGEX MATCHALL "${_cw_re_act}" _cw_h "${_cw_t}")
    foreach(_cw_x IN LISTS _cw_h)
        string(REGEX REPLACE "^[^A-Za-z0-9_]" "" _cw_x "${_cw_x}")
        if(_cw_x IN_LIST _cw_acts)
            math(EXPR _cw_n "${_cw_n} + 1")
        endif()
    endforeach()
    if(_cw_f MATCHES "^src/(core|world|sim|ecs|game)/")
        math(EXPR _cw_files "${_cw_files} + 1")
        math(EXPR _cw_core "${_cw_core} + ${_cw_n}")
        if(_cw_n GREATER 0)
            list(APPEND _cw_where_core "${_cw_f} ${_cw_n}")
        endif()
    else()
        math(EXPR _cw_shell "${_cw_shell} + ${_cw_n}")
        if(_cw_n GREATER 0)
            list(APPEND _cw_where_shell "${_cw_f} ${_cw_n}")
        endif()
    endif()
endforeach()
list(REMOVE_DUPLICATES _cw_seen)
list(LENGTH _cw_seen _cw_enums)
foreach(_cw_x IN LISTS _cw_seen)
    if(NOT _cw_x IN_LIST _cw_zero AND NOT _cw_x IN_LIST _cw_debt AND NOT _cw_x IN_LIST _cw_dict AND NOT _cw_x IN_LIST _cw_opaque)
        list(APPEND GIGA_FAILURES "контент в коде: перечисление ${_cw_x} сгенерированной таблицы не названо ни в одном списке правила — впиши его род в tools/check_source_rules.cmake: строки (имя строки в коде запрещено) либо словарь столбца (закрытый список генератора)")
    endif()
endforeach()
foreach(_cw_x IN LISTS _cw_zero _cw_debt _cw_dict _cw_opaque)
    if(NOT _cw_x IN_LIST _cw_seen)
        list(APPEND GIGA_FAILURES "контент в коде: перечисления ${_cw_x} в сгенерированных файлах нет — строка списка правила устарела")
    endif()
endforeach()
list(LENGTH _cw_acts _cw_act_n)
if(_cw_floor_names LESS 1000 OR _cw_floor_rows LESS 500 OR _cw_act_n EQUAL 0 OR _cw_files LESS 100)
    list(APPEND GIGA_FAILURES "контент в коде: правило ослепло — в модулях этажей найдено имён строк ${_cw_floor_names} и поисков строки ${_cw_floor_rows}, имён действий ${_cw_act_n}, файлов ядра ${_cw_files}")
endif()
if(_cw_core GREATER GIGA_CONTENT_NAMES_CEILING)
    list(JOIN _cw_where_core ", " _cw_where_core)
    list(APPEND GIGA_FAILURES "имён строк контента в коде ядра ${_cw_core} > потолка ${GIGA_CONTENT_NAMES_CEILING} — число только вниз: код зовёт систему, строку выбирает таблица. По файлам: ${_cw_where_core}")
endif()
if(_cw_shell GREATER GIGA_CONTENT_NAMES_SHELL_CEILING)
    list(JOIN _cw_where_shell ", " _cw_where_shell)
    list(APPEND GIGA_FAILURES "имён строк контента в коде оболочки ${_cw_shell} > потолка ${GIGA_CONTENT_NAMES_SHELL_CEILING} — число только вниз. По файлам: ${_cw_where_shell}")
endif()
message("GIGA_CONTENT_WALL wall=${_cw_wall}/0 core=${_cw_core}/${GIGA_CONTENT_NAMES_CEILING} shell=${_cw_shell}/${GIGA_CONTENT_NAMES_SHELL_CEILING} enums=${_cw_enums} acts=${_cw_act_n} floor_names=${_cw_floor_names} floor_rows=${_cw_floor_rows} files=${_cw_files}")

# ---- Rule: ИГРОК НЕ ОСОБЕННЫЙ; ЯДРО НЕ ПЕЧАТАЕТ — храповики -------------------------
# Игрок — тело, чей мозг — пульт ввода (AGENTS.md, «Игрок не особенный»): слово player в ядре законно
# только в месте ввода — пакет команды, место ввода этажа, лицо мозга. Остальные строки — развилки
# по телу с вводом и их проводка: число только вниз. Чего счёт не видит: особость без слова
# (сравнение с местом ввода под другим именем, компонент только у тела с вводом).
# Ядро само в поток не печатает: печать — дело хозяина программы; до одной двери журнала — храповик
# вызовов, на нуле — стена компилятора. snprintf в буфер — не печать.
# Сгенерированное и тела модулей контента в счёт не идут.
set(GIGA_PLAYER_LINES_CEILING 86)
set(GIGA_CORE_PRINTS_CEILING 87)
set(_pp_seat "^src/game/(player_command|brain|brain_face|core)\\.h$")
set(_pp_re_print "[^A-Za-z0-9_](v?f?printf|f?puts|putchar|perror)[ \t]*[(]|[^A-Za-z0-9_](cout|cerr|clog|println)[^A-Za-z0-9_]|std::print[ \t]*[(]")
set(_pp_re_player "\n[^\n]*([Pp]layer|PLAYER)[^\n]*")
# Самопроверка шаблонов на фикстурах, обе полярности: слепой шаблон красит гейт, а не молчит.
string(REGEX MATCHALL "${_pp_re_print}" _pp_fx
    "\n n = snprintf(b, 4, f), fprintf(stderr, f), std::cout << 1, vsnprintf(b, 2, f, ap), printf (f), my_printf(1), std::print(f), puts(s)")
list(LENGTH _pp_fx _pp_fx_n)
if(NOT _pp_fx_n EQUAL 5)
    list(APPEND GIGA_FAILURES "САМОПРОВЕРКА: шаблон печати нашёл ${_pp_fx_n} вызовов в фикстуре, ждали 5")
endif()
string(REGEX MATCHALL "${_pp_re_player}" _pp_fx "\n int topLayer = 1,\n auto p = floor.player,\n PlayerMelee m,\n swapLayer(a)")
list(LENGTH _pp_fx _pp_fx_n)
if(NOT _pp_fx_n EQUAL 2)
    list(APPEND GIGA_FAILURES "САМОПРОВЕРКА: шаблон слова player нашёл ${_pp_fx_n} строк в фикстуре, ждали 2")
endif()
set(_pp_player 0)
set(_pp_seat_lines 0)
set(_pp_prints 0)
set(_pp_files 0)
set(_pp_where_player "")
set(_pp_where_print "")
file(GLOB_RECURSE _pp_all RELATIVE "${GIGA_ROOT}"
    "${GIGA_ROOT}/src/core/*.h" "${GIGA_ROOT}/src/core/*.cpp" "${GIGA_ROOT}/src/core/*.inl"
    "${GIGA_ROOT}/src/world/*.h" "${GIGA_ROOT}/src/world/*.cpp" "${GIGA_ROOT}/src/world/*.inl"
    "${GIGA_ROOT}/src/ecs/*.h" "${GIGA_ROOT}/src/ecs/*.cpp" "${GIGA_ROOT}/src/ecs/*.inl"
    "${GIGA_ROOT}/src/sim/*.h" "${GIGA_ROOT}/src/sim/*.cpp" "${GIGA_ROOT}/src/sim/*.inl"
    "${GIGA_ROOT}/src/game/*.h" "${GIGA_ROOT}/src/game/*.cpp" "${GIGA_ROOT}/src/game/*.inl")
foreach(_pp_f IN LISTS _pp_all)
    if(_pp_f MATCHES "^src/game/(floors|programs)/" OR _pp_f MATCHES "^src/game/(anomalies|brains)/[^/]+/")
        continue()
    endif()
    file(READ "${GIGA_ROOT}/${_pp_f}" _pp_t)
    if(_pp_t MATCHES "^// GENERATED by tools/gen_[a-z_]+\\.py")
        continue()
    endif()
    math(EXPR _pp_files "${_pp_files} + 1")
    string(REPLACE ";" "," _pp_t "\n${_pp_t}")
    string(REGEX REPLACE "[][\\\\]" " " _pp_t "${_pp_t}")
    string(REGEX REPLACE "\n[ \t]*//[^\n]*" "\n" _pp_t "${_pp_t}")
    string(REGEX MATCHALL "${_pp_re_print}" _pp_h "${_pp_t}")
    list(LENGTH _pp_h _pp_n)
    math(EXPR _pp_prints "${_pp_prints} + ${_pp_n}")
    if(_pp_n GREATER 0)
        list(APPEND _pp_where_print "${_pp_f} ${_pp_n}")
    endif()
    string(REGEX MATCHALL "${_pp_re_player}" _pp_h "${_pp_t}")
    list(LENGTH _pp_h _pp_n)
    if(_pp_f MATCHES "${_pp_seat}")
        math(EXPR _pp_seat_lines "${_pp_seat_lines} + ${_pp_n}")
    else()
        math(EXPR _pp_player "${_pp_player} + ${_pp_n}")
        if(_pp_n GREATER 0)
            list(APPEND _pp_where_player "${_pp_f} ${_pp_n}")
        endif()
    endif()
endforeach()
if(_pp_files LESS 200 OR _pp_seat_lines LESS 4)
    list(APPEND GIGA_FAILURES "счёт слова player и печати ослеп: файлов ядра ${_pp_files}, строк со словом в файлах места ввода ${_pp_seat_lines} — место ввода переименовано или обход не видит ядра, поправь правило")
endif()
if(_pp_player GREATER GIGA_PLAYER_LINES_CEILING)
    list(JOIN _pp_where_player ", " _pp_where_player)
    list(APPEND GIGA_FAILURES "строк ядра со словом player вне места ввода ${_pp_player} > потолка ${GIGA_PLAYER_LINES_CEILING} — число только вниз: игрок — тело с мозгом «ввод», закон для него тот же, что для всех. По файлам: ${_pp_where_player}")
endif()
if(_pp_prints GREATER GIGA_CORE_PRINTS_CEILING)
    list(JOIN _pp_where_print ", " _pp_where_print)
    list(APPEND GIGA_FAILURES "вызовов печати в ядре ${_pp_prints} > потолка ${GIGA_CORE_PRINTS_CEILING} — число только вниз: ядро в поток не печатает, факт идёт в шину или в запись. По файлам: ${_pp_where_print}")
endif()
message("GIGA_CORE_TEXT player=${_pp_player}/${GIGA_PLAYER_LINES_CEILING} seat_lines=${_pp_seat_lines} prints=${_pp_prints}/${GIGA_CORE_PRINTS_CEILING} files=${_pp_files}")

# ── КОММЕНТАРИИ (AGENTS.md) ───────────────────────────────────────────────────
# Стены на нуле: комментарий на строке с кодом, блок длиннее двух строк, строка длиннее
# 128 знаков, `/* */` не именем аргумента, шапка файла, дата/§/S-номер.
# Количество — храповик на число строк-комментариев, в ядре и отдельно в оболочке с шейдерами и
# тестами: число только вниз. Сверх храповика строка допустима, пока доля не выше одной на 32 строки
# кода: снос кода гейт не краснит, рост кода даёт место новому комментарию. Модули контента (этажи,
# программы, тела аномалий и мозгов) судятся по форме, а в счёт не идут: бюджет ядра от роста
# контента не растёт. Сгенерированное (первая строка `// GENERATED by tools/gen_*.py`) вне суда.
# Потолки доски ядра (tools/code_map.py --numbers): судит гейт ladder, рост стережёт ceilings.
# Двери и писатели считаются по системам чертежа, а не по файлам; SPLIT — пары систем в одном модуле.
set(GIGA_BOARD_DOORS_CEILING 443)
set(GIGA_BOARD_TEST_DOORS_CEILING 0)
set(GIGA_BOARD_ORPHAN_DOORS_CEILING 0)
set(GIGA_BOARD_WRITERS_CEILING 68)
set(GIGA_BOARD_SPLIT_CEILING 15)
# Изменяемые данные ядра по объектным файлам: STATE — глобалы и статика функций, SCRATCH — списки thread_local.
set(GIGA_BOARD_STATE_CEILING 9)
set(GIGA_BOARD_SCRATCH_CEILING 37)
set(GIGA_BOARD_JOINTS_CEILING 304)
# 32 строки-комментария на 1024 строки кода = одна на 32: доля судит только рост сверх храповика числа.
set(GIGA_COMMENTS_PER_1024_CEILING 32)
set(GIGA_COMMENTS_CORE_CEILING 1102)
set(GIGA_COMMENTS_REST_CEILING 607)
# Векторы {0,0,±1} в роли вертикали в ядре и оболочке: судит tools/check_isotropy.py, число только вниз.
set(GIGA_ISOTROPY_LITERALS_CEILING 18)
# Место этажа одно (FloorPlace, BASIS теорема, условие 1): копии вёдер тел — только вниз.
set(GIGA_PLACE_COPIES_CEILING 3)
file(GLOB_RECURSE _gc_files RELATIVE "${GIGA_ROOT}"
    "${GIGA_ROOT}/src/*.h" "${GIGA_ROOT}/src/*.cpp" "${GIGA_ROOT}/src/*.inl"
    "${GIGA_ROOT}/shaders/*.vert" "${GIGA_ROOT}/shaders/*.frag"
    "${GIGA_ROOT}/shaders/*.comp" "${GIGA_ROOT}/shaders/*.glsl"
    "${GIGA_ROOT}/tests/*.cpp" "${GIGA_ROOT}/tests/*.inl")
set(_gc_core 0)
set(_gc_core_code 0)
set(_gc_rest 0)
set(_gc_rest_code 0)
set(_gc_content 0)
set(_gc_tails 0)
set(_gc_judged 0)
# Длина меряется знаками, а не байтами: байты продолжения UTF-8 (128..191) вырезаются до счёта.
set(_gc_cont_codes "")
foreach(_gc_i RANGE 128 191)
    list(APPEND _gc_cont_codes ${_gc_i})
endforeach()
string(ASCII ${_gc_cont_codes} _gc_cont)
string(REPEAT "[^\n]" 127 _gc_rep127)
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
    # Строки и символьные литералы вырезаются: `//` внутри них комментарием не является.
    string(REGEX REPLACE "'([^'\\\\\n]|\\\\.)'" "''" _bs "${_b}")
    string(REGEX REPLACE "\"([^\"\\\\\n]|\\\\.)*\"" "\"\"" _bs "${_bs}")
    string(REGEX REPLACE "[][]" " " _bs "${_bs}")
    string(REGEX MATCHALL "\n[ \t]*[^ \t\n/][^\n]*//" _m "${_bs}")
    list(LENGTH _m _nt)
    string(REGEX REPLACE "[][\\\\]" "|" _bc "${_b}")
    string(REGEX MATCHALL "\n[ \t]*[^ \t\n]" _m "${_bc}")
    list(LENGTH _m _nb)
    math(EXPR _code "${_nb} - ${_n}")
    if(_f MATCHES "^src/game/(floors|programs)/" OR _f MATCHES "^src/game/(anomalies|brains)/[^/]+/")
        math(EXPR _gc_content "${_gc_content} + ${_n}")
    elseif(_f MATCHES "^src/(core|world|sim|ecs|game)/")
        math(EXPR _gc_core "${_gc_core} + ${_n}")
        math(EXPR _gc_core_code "${_gc_core_code} + ${_code}")
    else()
        math(EXPR _gc_rest "${_gc_rest} + ${_n}")
        math(EXPR _gc_rest_code "${_gc_rest_code} + ${_code}")
    endif()
    math(EXPR _gc_tails "${_gc_tails} + ${_nt}")
    if(_nt GREATER 0)
        list(APPEND GIGA_FAILURES "${_f}: комментарий на строке с кодом (${_nt}) — комментарий стоит отдельной строкой над кодом (AGENTS.md)")
    endif()
    string(REGEX REPLACE "/\\*[A-Za-z_][A-Za-z0-9_]*=?\\*/" "" _bk "${_bs}")
    if(_bk MATCHES "/\\*")
        list(APPEND GIGA_FAILURES "${_f}: блочный комментарий `/* */` — только имя аргумента, заметка идёт строкой `//` над кодом (AGENTS.md)")
    endif()
    string(REGEX REPLACE "[${_gc_cont}]" "" _bu "${_b}")
    if(_bu MATCHES "\n[ \t]*//${_gc_rep127}")
        list(APPEND GIGA_FAILURES "${_f}: строка-комментарий длиннее 128 знаков — сократи или разбей на две (AGENTS.md)")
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
endforeach()
math(EXPR _gc_core_share "${_gc_core_code} * ${GIGA_COMMENTS_PER_1024_CEILING} / 1024")
math(EXPR _gc_rest_share "${_gc_rest_code} * ${GIGA_COMMENTS_PER_1024_CEILING} / 1024")
# Предел — больший из храповика числа и доли: красно, только когда строк больше обоих.
set(_gc_core_cap ${GIGA_COMMENTS_CORE_CEILING})
if(_gc_core_share GREATER _gc_core_cap)
    set(_gc_core_cap ${_gc_core_share})
endif()
set(_gc_rest_cap ${GIGA_COMMENTS_REST_CEILING})
if(_gc_rest_share GREATER _gc_rest_cap)
    set(_gc_rest_cap ${_gc_rest_share})
endif()
if(_gc_core GREATER _gc_core_cap)
    list(APPEND GIGA_FAILURES "в ядре строк-комментариев ${_gc_core}: больше храповика ${GIGA_COMMENTS_CORE_CEILING} и больше доли ${_gc_core_share} (одна на 32 строки кода ядра, кода ${_gc_core_code}): пройди новые строки и сними пересказ кода (AGENTS.md)")
endif()
if(_gc_rest GREATER _gc_rest_cap)
    list(APPEND GIGA_FAILURES "в оболочке, шейдерах и тестах строк-комментариев ${_gc_rest}: больше храповика ${GIGA_COMMENTS_REST_CEILING} и больше доли ${_gc_rest_share} (одна на 32 строки кода, кода ${_gc_rest_code}): пройди новые строки и сними пересказ кода (AGENTS.md)")
endif()
if(_gc_core_code LESS 10000 OR _gc_rest_code LESS 10000)
    list(APPEND GIGA_FAILURES "суд комментариев насчитал кода ${_gc_core_code} в ядре и ${_gc_rest_code} вне его — счёт ослеп")
endif()
if(_gc_judged LESS 100)
    list(APPEND GIGA_FAILURES "суд комментариев прочёл ${_gc_judged} файлов — обход ослеп")
endif()
message("GIGA_COMMENTS files=${_gc_judged} generated=${_gc_gen_n} core=${_gc_core}/${_gc_core_cap} core_ratchet=${GIGA_COMMENTS_CORE_CEILING} core_share=${_gc_core_share} rest=${_gc_rest}/${_gc_rest_cap} rest_ratchet=${GIGA_COMMENTS_REST_CEILING} rest_share=${_gc_rest_share} content=${_gc_content} tails=${_gc_tails}/0")

# Копии вёдер: строки кода с именем типа CellBins вне его заголовка; комментарий копией не считается.
# Статику ядра считает доска по объектным файлам (гейт ladder: state, scratch) — текстом её не видно.
set(_gp_copies 0)
set(_gp_home 0)
file(GLOB_RECURSE _gp_files RELATIVE "${GIGA_ROOT}"
    "${GIGA_ROOT}/src/*.h" "${GIGA_ROOT}/src/*.cpp" "${GIGA_ROOT}/src/*.inl")
foreach(_gp_rel IN LISTS _gp_files)
    # Счёт по тексту файла, а не по списку строк: `;` и скобки в строке кода рассыпают список CMake.
    file(READ "${GIGA_ROOT}/${_gp_rel}" _gp_text)
    string(REPLACE ";" "," _gp_text "\n${_gp_text}")
    string(REGEX REPLACE "[][]" " " _gp_text "${_gp_text}")
    string(REGEX REPLACE "\n[ \t]*//[^\n]*" "\n" _gp_text "${_gp_text}")
    string(REGEX MATCHALL "\n[^\n]*CellBins" _gp_hits "${_gp_text}")
    list(LENGTH _gp_hits _n)
    if(_gp_rel MATCHES "^src/sim/cell_bins\\.h$")
        set(_gp_home ${_n})
    else()
        math(EXPR _gp_copies "${_gp_copies} + ${_n}")
    endif()
endforeach()
if(_gp_home EQUAL 0)
    list(APPEND GIGA_FAILURES "счёт копий вёдер ослеп: в src/sim/cell_bins.h нет имени CellBins — тип переименован или перенесён, поправь правило")
endif()
if(_gp_copies GREATER GIGA_PLACE_COPIES_CEILING)
    list(APPEND GIGA_FAILURES "упоминаний CellBins вне sim/cell_bins.h ${_gp_copies} > потолка ${GIGA_PLACE_COPIES_CEILING}: соседей тел даёт место этажа FloorPlace (BASIS), новой копии вёдер не заводить")
endif()
message("GIGA_PLACE copies=${_gp_copies}/${GIGA_PLACE_COPIES_CEILING} home=${_gp_home}")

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
# order, and keep the `=` spellings — history/specs/05 §2.1 quotes them.
message("GIGA_SOURCE_RULES=PASS files_scanned=${GIGA_FILES_SCANNED}")
