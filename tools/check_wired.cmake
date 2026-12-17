# A system that exists and nothing calls — the "unwired system" defect class, as a
# text gate that needs no compiler.
#
# ORIGIN, stated because the idea is not mine: this is `tools/check_wired.cmake` from
# marko1olo's branch (2026-08-13), the one thing out of 39 commits that survived
# review. The idea is right and the project has paid for it repeatedly — a `*_step`
# with a header, a definition, tests and no caller reads as implemented and is not.
# `MobDef::projType` sat write-only for months; the utility-AI scorer shipped with
# stubbed inputs; `diffusion_step` is in that state today.
#
# TWO HOLES WERE CLOSED BEFORE ADOPTING IT, and both are defects this tree already
# knows by name:
#
#   1. **The definition counted as a call.** The original searched every src/*.cpp for
#      `func(` and called the function wired if it found one — but a function's own
#      DEFINITION matches that, and so does a call it makes to itself. Measured: it
#      passed `diffusion_step`, which is declared, defined, called twice from inside
#      diffusion.cpp and called by NOTHING else — while main.cpp:2857 carries a note
#      saying exactly that. A gate that misses the one case it is named for is §46 all
#      over again ("вызов есть, эффекта нет"). A call now has to come from a file
#      OTHER than the one holding the definition.
#
#   2. **Reading stopped at the first `[`.** The original neutralised `;` but not
#      brackets, which is precisely the defect problems.md §46 fixed in
#      check_source_rules.cmake: CMake splits a list inside `[ ]`, so every line after
#      a file's first bracket vanished. The neutralisation is ported from the sibling
#      gate rather than re-invented.
#
# A deferral is DECLARED, with its reason, in GIGA_DEFERRED_ENTRY_POINTS below. That
# is the whole point of the mechanism: "not wired yet" is a written decision with an
# owner, not the absence of a check.
#
# ---------------------------------------------------------------------------
# ТРИ ДЫРЫ ЗАКРЫТЫ 2026-09-30 (problems.md §82.7 — «ложное покрытие гейтов»)
# ---------------------------------------------------------------------------
# Гейт покрывал 5.6% поверхности и в двух местах врал. Дыры — по убыванию цены:
#
#   3. **ВЫЗОВ ПОД `getenv` СЧИТАЛСЯ СВЯЗНОСТЬЮ.** Самая дорогая: именно из-за
#      неё вся конструкция `goals_pick` (380 строк, фундамент S13) числилась
#      проведённой, имея ровно один вызов внутри `if (goalsDbg && ...)`. Отладочная
#      печать под переменной окружения — НЕ жизнь системы: игрок её не запускает,
#      и «работает» такая система ровно у того, кто выставил переменную. Гейт
#      теперь находит переменные, чьё значение пришло из `getenv`, и не засчитывает
#      вызовы внутри блоков, открытых условием по такой переменной.
#
#   2. **ПОПУЛЯЦИЯ ЗАДАНА СОГЛАШЕНИЕМ ОБ ИМЕНИ.** Была `*_step`/`*_tick`, стала
#      `*_step`/`*_tick`/`*_tick_at`/`*_advance`/`*_sim`. Суффикс `_at` делал
#      `samosbor_fog_tick_at` НЕВИДИМЫМ при объявленном отложенном сиблинге
#      `samosbor_fog_tick` — то есть имя решало, смотрит гейт или нет. 42 -> 45
#      точек входа. Это по-прежнему соглашение, а не решение: 577 свободных
#      функций `src/game/*.h` + `src/world/*.h` вне зоны гейта. Честная граница
#      названа здесь, чтобы следующий читатель не принял PASS за «всё покрыто».
#
#   1. **АЛЛОУЛИСТ НЕ ИМЕЛ ХРАПОВИКА** и накопил ДВА ФАНТОМА — `cellular_step` и
#      `fluid_step`, символов которых в дереве нет вообще (живы были только
#      эпитафии в комментариях). Строка отложки, которой больше ничто не
#      соответствует, теперь роняет гейт: приём взят у правила 8
#      check_source_rules.cmake:681-687, где он работает с самого начала. Именно
#      его отсутствие и позволило отложке пережить свой предмет.
#
# Run standalone:  cmake -P tools/check_wired.cmake
cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED GIGA_ROOT)
    get_filename_component(GIGA_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

# Entry points that are KNOWINGLY not called yet. Each carries the reason and the
# document that owns the decision. Adding a row here is a statement; leaving a system
# out of it is a build failure.
# ФОРМА СТРОКИ: `символ:причина`, и в причине НЕ ДОЛЖНО БЫТЬ `;`. Это не стиль,
# а ловушка [cmake-text-gate-traps], проверенная здесь руками 2026-09-30: CMake
# склеивает аргументы `set()` через `;`, поэтому точка с запятой ВНУТРИ кавычек
# разрывает строку на два элемента списка, и храповик ниже начинает судить
# обломок «problems.md §52» как отдельную отложку. Валидатор сразу за списком
# роняет гейт на любой строке не той формы — чтобы правило держалось проверкой,
# а не этим абзацем.
set(GIGA_DEFERRED_ENTRY_POINTS
    # loot_containers_step: отложка снята 2026-12-01 ВМЕСТЕ с символом (срез 2
    # лестницы S33) — тест-бэкенд авто-лута, прод-вызывающих не было; шов
    # экономики ящика в game_test переведён на живой путь экрана обыска.
    # --- found by this gate on the day it was adopted, 2026-08-13 ---------------
    #
    # Nine systems, not two. Seven of these were INVISIBLE to the version this gate
    # was lifted from, because it counted a function's own definition as a call; they
    # appeared the moment that hole was closed. Each is declared in a header, defined
    # in a .cpp, and (six of the seven) covered by a test — and NOTHING in src/ calls
    # it. That is the shape "implemented" and "running" have when they come apart.
    #
    # They are listed rather than fixed because wiring nine systems is nine separate
    # decisions, each needing a place in the tick order. problems.md §52 owns the
    # list; a row leaving this file means the system got wired or got deleted.
    # НЕ отложка, а слепое пятно гейта: diffusion_tick вживлён в тик (main.cpp),
    # и он — единственный законный вызывающий diffusion_step ([diffusion.h]
    # прямо запрещает звать шаг мимо драйвера). Оба вызова лежат в diffusion.cpp,
    # а гейт одноуровневый: «вызов из файла определения не считается». Снять эту
    # строку можно, только научив гейт транзитивной проводке — не раньше.
    "diffusion_step:зовётся ТОЛЬКО diffusion_tick'ом из своего же файла по контракту, tick вживлён — main.cpp"
    # Тот же класс, что diffusion_step, и оба появились от расширения регекса
    # 2026-09-30: функция зовётся ТОЛЬКО из своего файла, но её вызывающий —
    # живая точка тика. Гейт одноуровневый и транзитивной проводки не видит.
    "samosbor_fog_tick_at:зовётся ТОЛЬКО samosbor_fog_tick'ом из своего же файла, тот вживлён в тик — main.cpp"
    # 2026-12-09: `needs_advance` снята — `needs_step` переехал в needs_step.cpp, проводка видна напрямую.
    # 2026-10-01: СТРОКА `route_step` СНЯТА — отложка пережила свою ПРИЧИНУ.
    # Она гласила «целевой шаг по флоу-полю отложен к #13», и это было верно, пока
    # у двери не было прод-вызывающего. Потом он появился (ход по делам), а
    # 2026-10-12 сам `route_step` снесён вместе с решёткой (§88/F.2 шаг 3):
    # дверь «куда шагнуть» теперь одна — `zone_walk_dir` — и у неё прод-
    # вызывающих три (дело, наряд, прогулка). Абзац ниже про дыру храповика
    # остаётся в силе: он про механику гейта, а не про этот символ.
    #
    # ДЫРА ХРАПОВИКА, НАЙДЕННАЯ ПРИ ЭТОМ И ЗАМЕРЕННАЯ, а не предположенная:
    # `stale_rows` краснеет, когда отложка пережила свой СИМВОЛ (ни один
    # заголовок его больше не объявляет), и НЕ краснеет, когда отложка пережила
    # свою ПРИЧИНУ (символ вживлён, а строка всё ещё утверждает «не позван»).
    # Прогон 2026-10-01 это подтвердил: с вживлённым `route_step` гейт печатал
    # `stale_rows=0`. Снятие строки и есть лечение этого случая; общего лечения
    # (сверять отложку с фактом проводки) здесь НЕТ, и оно названо долгом, а не
    # замазано — [history/SKELETON.md] XIV.
    # interaction_step / prop_interact_step: отложки сняты 2026-11-07 — пара
    # СНЕСЕНА (инкремент B лифт-лимба, критерий «тест проверяет сам символ»).
)

# Line splitting that survives `;` AND `[ ]`. Ported from check_source_rules.cmake,
# where problems.md §46 records why the brackets matter.
macro(_giga_read_lines _path _out)
    file(READ "${_path}" _giga_raw)
    string(REPLACE ";" "@GIGA_SEMI@" _giga_raw "${_giga_raw}")
    string(REPLACE "[" "@GIGA_LB@" _giga_raw "${_giga_raw}")
    string(REPLACE "]" "@GIGA_RB@" _giga_raw "${_giga_raw}")
    string(REPLACE "\r" "" _giga_raw "${_giga_raw}")
    string(REPLACE "\n" ";" _giga_raw "${_giga_raw}")
    set(${_out} "${_giga_raw}")
endmacro()

# Разбор одной строки `.cpp`, уже прошедшей быстрый отбор по суффиксу имени:
# достаём совпадения regex'ом один раз и сверяем с O(1)-таблицей `_is_active_*`,
# вместо вложенного цикла по всем точкам входа.
macro(_giga_record_line _line_var _c_file _fenced)
    string(STRIP "${${_line_var}}" _stripped)
    set(_is_comment FALSE)
    if(_stripped MATCHES "^//")
        set(_is_comment TRUE)
    endif()
    string(REGEX MATCHALL "[A-Za-z0-9_]+_(step|tick|tick_at|advance|sim)[ \t]*\\(" _hits "${${_line_var}}")
    foreach(_h IN LISTS _hits)
        string(REGEX REPLACE "[ \t]*\\($" "" _fn "${_h}")
        if(NOT DEFINED _is_active_${_fn})
            continue()
        endif()
        # A DEFINITION starts at column 0 (a return type, or `namespace::name`); a CALL is
        # always indented, because it lives inside a function body. That is the whole
        # discriminator, and it holds because this tree writes definitions unindented.
        if(_def_file_${_fn} STREQUAL "")
            if(${_line_var} MATCHES "^[A-Za-z_][^ \t]*.*[ \t*&:]${_fn}[ \t]*\\(" OR
               ${_line_var} MATCHES "^${_fn}[ \t]*\\(")
                set(_def_file_${_fn} "${_c_file}")
            endif()
        endif()
        # Вызов под `getenv` не считается связностью (§82.7), как и вызов в файле
        # определения (проверяется ниже при сверке с `_def_file_${_fn}`).
        if(NOT _is_comment AND NOT ${_fenced} EQUAL 1)
            list(LENGTH _call_files_${_fn} _ncalls)
            if(_ncalls LESS 2)
                list(FIND _call_files_${_fn} "${_c_file}" _cf_idx)
                if(_cf_idx LESS 0)
                    list(APPEND _call_files_${_fn} "${_c_file}")
                endif()
            endif()
        endif()
    endforeach()
endmacro()

# --- 1. every `*_step` / `*_tick` declared in a header ------------------------
file(GLOB_RECURSE header_files "${GIGA_ROOT}/src/*.h")
set(functions_to_check "")

foreach(h_file IN LISTS header_files)
    file(STRINGS "${h_file}" _h_hits REGEX "_(step|tick|tick_at|advance|sim)[ \t]*\\(" ENCODING UTF-8)
    if(NOT _h_hits)
        continue()
    endif()
    foreach(line IN LISTS _h_hits)
        string(STRIP "${line}" stripped)
        # Skip comment lines: a `// ... foo_step(` mention is prose, not a declaration.
        if(stripped MATCHES "^//" OR stripped MATCHES "^\\*")
            continue()
        endif()
        if(stripped MATCHES "([A-Za-z0-9_]+_(step|tick|tick_at|advance|sim))[ \t]*\\(")
            list(APPEND functions_to_check "${CMAKE_MATCH_1}")
        endif()
    endforeach()
endforeach()

list(REMOVE_DUPLICATES functions_to_check)
list(LENGTH functions_to_check entry_count)

# --- 1b. ХРАПОВИК АЛЛОУЛИСТА: строка, которой больше ничто не соответствует --
#
# Отложка обязана умереть вместе со своим предметом. Без этой проверки она
# переживает его молча — и дерево получает документ, описывающий систему,
# которой нет: ровно так `cellular_step` и `fluid_step` простояли фантомами,
# пока §82.7 не пересчитал их руками. Приём — правила 8
# (check_source_rules.cmake:681-687), перенесён дословно по смыслу.
#
# Роняет гейт, а не предупреждает: «предупреждение, которое никто не читает» —
# это и есть то, чем была отложка без храповика.
set(stale_rows "")
set(malformed_rows "")
foreach(deferred_item IN LISTS GIGA_DEFERRED_ENTRY_POINTS)
    # Форма строки проверяется ПЕРВОЙ и отдельно: обломок, отколотый точкой с
    # запятой, формы не имеет, и без этой проверки он молча уехал бы в храповик
    # как «отложка без предмета». Пустой ответ regex'а здесь неотличим от
    # осмысленного, поэтому судим ВХОД, а не выход.
    if(NOT deferred_item MATCHES "^[A-Za-z0-9_]+:.")
        list(APPEND malformed_rows "${deferred_item}")
        continue()
    endif()
    string(REGEX MATCH "^[A-Za-z0-9_]+" _row_func "${deferred_item}")
    list(FIND functions_to_check "${_row_func}" _fi)
    if(_fi LESS 0)
        list(APPEND stale_rows "${_row_func}")
    endif()
endforeach()

# --- 1c / 2. ВЫЗОВ ПОД `getenv` — НЕ СВЯЗНОСТЬ; ОСТАЛЬНЫЕ — БЫСТРЫМ ПРОХОДОМ --
#
# Для `.cpp` без `getenv` достаточно отбора `file(STRINGS ... REGEX)` (C++-скорость
# внутри CMake). Для `.cpp` с `getenv` считаем забор за ОДИН линейный проход без
# O(N^2) `list(GET _mask)` и без `REGEX MATCHALL` на каждой строке:
#
#   A. имена, чьё значение пришло из `getenv` — `... имя = ... getenv(...)`;
#   B. строка `if (...)`, упоминающая такое имя (или сам `getenv`), открывает
#      забор; его протяжённость — по счёту фигурных скобок от этой строки, пока
#      глубина не вернётся к исходной. `if` без `{` держит забор до конца
#      однострочника или на одну следующую строку (или переходит в скобочный,
#      если следующая строка открывает `{`).
#
# Скобки в строковых литералах и комментариях счёт сбивают — и это сознательно
# безопасная сторона: лишняя длина забора обнуляет ЗАКОННЫЙ вызов и роняет гейт
# ГРОМКО, тогда как противоположная ошибка вернула бы ровно ту тихую дыру, ради
# которой правило и написано.
file(GLOB_RECURSE cpp_files "${GIGA_ROOT}/src/*.cpp")
set(failures 0)

set(active_funcs "")
foreach(func IN LISTS functions_to_check)
    set(is_deferred FALSE)
    foreach(deferred_item IN LISTS GIGA_DEFERRED_ENTRY_POINTS)
        if(deferred_item MATCHES "^${func}:")
            set(is_deferred TRUE)
            break()
        endif()
    endforeach()
    if(NOT is_deferred)
        list(APPEND active_funcs "${func}")
        set(_is_active_${func} 1)
        set(_def_file_${func} "")
        set(_call_files_${func} "")
    endif()
endforeach()

foreach(c_file IN LISTS cpp_files)
    file(STRINGS "${c_file}" _hit_lines REGEX "_(step|tick|tick_at|advance|sim)[ \t]*\\(" ENCODING UTF-8)
    if(NOT _hit_lines)
        continue()
    endif()
    file(STRINGS "${c_file}" _getenv_lines REGEX "getenv[ \t]*\\(" ENCODING UTF-8)
    if(NOT _getenv_lines)
        foreach(line IN LISTS _hit_lines)
            _giga_record_line(line "${c_file}" 0)
        endforeach()
        continue()
    endif()

    set(_env_names "")
    foreach(_gl IN LISTS _getenv_lines)
        if(_gl MATCHES "([A-Za-z_][A-Za-z0-9_]*)[ \t]*=[^=]*getenv[ \t]*\\(")
            list(APPEND _env_names "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _env_names)

    _giga_read_lines("${c_file}" _lines)
    set(_depth 0)
    set(_fence_at -1)      # глубина, на которой забор закрывается; -1 = нет забора
    set(_fence_bare FALSE) # `if` без `{` — забор ровно на тело этой/следующей строки
    foreach(line IN LISTS _lines)
        set(_inside 0)
        set(_fence_opened_here FALSE)
        if(NOT _fence_at EQUAL -1)
            set(_inside 1)
        endif()
        # Открытие забора смотрим ДО учёта скобок этой строки.
        if(_fence_at EQUAL -1)
            string(FIND "${line}" "if" _pif)
            if(NOT _pif EQUAL -1)
                string(STRIP "${line}" _ls)
                if(NOT _ls MATCHES "^//" AND _ls MATCHES "if[ \t]*\\(")
                    set(_is_env FALSE)
                    if(_ls MATCHES "getenv[ \t]*\\(")
                        set(_is_env TRUE)
                    endif()
                    if(NOT _is_env)
                        foreach(_n IN LISTS _env_names)
                            string(FIND "${_ls}" "${_n}" _pn)
                            if(NOT _pn EQUAL -1)
                                if(_ls MATCHES "[^A-Za-z0-9_]${_n}[^A-Za-z0-9_]" OR
                                   _ls MATCHES "\\(${_n}\\)")
                                    set(_is_env TRUE)
                                    break()
                                endif()
                            endif()
                        endforeach()
                    endif()
                    if(_is_env)
                        set(_fence_at ${_depth})
                        set(_inside 1)
                        set(_fence_opened_here TRUE)
                        string(FIND "${_ls}" "{" _pbrace)
                        if(_pbrace EQUAL -1)
                            set(_fence_bare TRUE)
                        endif()
                    endif()
                endif()
            endif()
        endif()

        if(line MATCHES "_(step|tick|tick_at|advance|sim)[ \t]*\\(")
            _giga_record_line(line "${c_file}" ${_inside})
        endif()

        set(_nob 0)
        string(FIND "${line}" "{" _pob)
        if(NOT _pob EQUAL -1)
            string(LENGTH "${line}" _l0)
            string(REPLACE "{" "" _t "${line}")
            string(LENGTH "${_t}" _l1)
            math(EXPR _nob "${_l0} - ${_l1}")
        endif()
        set(_ncb 0)
        string(FIND "${line}" "}" _pcb)
        if(NOT _pcb EQUAL -1)
            string(LENGTH "${line}" _l0)
            string(REPLACE "}" "" _t "${line}")
            string(LENGTH "${_t}" _l1)
            math(EXPR _ncb "${_l0} - ${_l1}")
        endif()
        if(NOT _nob EQUAL 0 OR NOT _ncb EQUAL 0)
            math(EXPR _depth "${_depth} + ${_nob} - ${_ncb}")
        endif()
        if(NOT _fence_at EQUAL -1)
            if(_fence_bare)
                if(_fence_opened_here)
                    if(_ls MATCHES "@GIGA_SEMI@$")
                        set(_fence_bare FALSE)
                        set(_fence_at -1)
                    endif()
                elseif(_nob GREATER 0)
                    set(_fence_bare FALSE)   # тело всё-таки в скобках
                else()
                    set(_fence_bare FALSE)
                    set(_fence_at -1)        # одна строка тела — и забор кончился
                endif()
            endif()
            if(NOT _fence_at EQUAL -1 AND _depth LESS_EQUAL ${_fence_at} AND _ncb GREATER 0)
                set(_fence_at -1)
            endif()
        endif()
    endforeach()
endforeach()

foreach(func IN LISTS active_funcs)
    set(found FALSE)
    foreach(_cf IN LISTS _call_files_${func})
        if(NOT _cf STREQUAL "${_def_file_${func}}")
            set(found TRUE)
            break()
        endif()
    endforeach()

    if(NOT found)
        message(WARNING
            "Unwired entry point: ${func} — declared in a header, but no src/*.cpp "
            "outside its own definition file calls it. Wire it, or add it to "
            "GIGA_DEFERRED_ENTRY_POINTS in this file WITH the reason and the document "
            "that owns the decision.")
        math(EXPR failures "${failures} + 1")
    endif()
endforeach()

foreach(_row IN LISTS malformed_rows)
    message(WARNING
        "Malformed deferral row: [${_row}] — a row must read `symbol:reason` and must "
        "not contain `;`, which CMake turns into a list separator INSIDE the quotes. "
        "Fix the row; the ratchet below cannot judge a fragment.")
    math(EXPR failures "${failures} + 1")
endforeach()

foreach(_row IN LISTS stale_rows)
    message(WARNING
        "Stale deferral row: ${_row} — GIGA_DEFERRED_ENTRY_POINTS declares it not "
        "wired yet, but no header declares such an entry point any more. The system "
        "was wired or deleted; delete the row in the SAME commit, so a deferral "
        "never outlives its subject.")
    math(EXPR failures "${failures} + 1")
endforeach()

list(LENGTH stale_rows stale_count)
list(LENGTH GIGA_DEFERRED_ENTRY_POINTS deferred_count)
if(failures GREATER 0)
    message(FATAL_ERROR
        "GIGA_WIRED=FAIL (${failures} problems) entry_points=${entry_count} "
        "stale_rows=${stale_count}")
else()
    message(STATUS
        "GIGA_WIRED=PASS entry_points=${entry_count} deferred=${deferred_count} "
        "stale_rows=0")
endif()
