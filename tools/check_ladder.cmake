# ЛЕСТНИЦА — гейт закона зависимости (CANON S33). Шесть правил текстовые, без
# компилятора, той же формы, что source_rules; седьмое (board) читает объектные
# файлы сборки там, где есть nm.
#
# ЗАКОН (владелец 2026-12-01, по образцу timaert ЗАКОН ГЕНЕРАЦИИ п.6): архитектура —
# АЦИКЛИЧЕСКИЙ граф ступеней снизу вверх. Верхняя ступень вправе знать нижние,
# нижняя о верхней НЕ ЗНАЕТ. Исключения режутся; пока не срезаны — заморожены
# ведомостью, которая только тает.
#
# ЧТО СУДИТ (семь правил; у четырёх первых свой род строки, стены — на нуле):
#   W  СТЕНА КАТАЛОГОВ, пин 0. core < world < ecs < sim < game <
#      {audio | input | render} < app; соседи audio/input/render друг друга не знают.
#      Включение в каталог выше или в соседний — красный. Ведомости нет.
#   up СТУПЕНИ ВНУТРИ src/game. Манифест tools/ladder_rungs.txt даёт ступень КАЖДОМУ
#      модулю (закрытый список). Включение, которое манифест запрещает, — строка
#      ведомости tools/ladder_ledger.txt, ключ — ПАРА «файл модуль-цель».
#   cycle ЦИКЛЫ. Модуль src/game, достижимый из самого себя по включениям, — член
#      цикла; члены — закрытый список ведомости.
#   faction СОСТОЯНИЕ ФРАКЦИЙ СНИЗУ. Строки с токенами матрицы отношений в файлах
#      ступеней ниже фракций (и в таблицах, шине, анкете, макропопе) — счёт по файлу.
#   hcycle ЦИКЛЫ ЗАГОЛОВКОВ во всём src/, стена на нуле (метод timaert R41).
#   scycle ЦИКЛЫ МОДУЛЕЙ ВНЕ src/game (модуль — пара .h/.cpp одного имени), стена
#      на нуле: внутри src/game циклы судит род cycle, вне его ведомости нет.
#   board ДОСКА ЯДРА (core-closure §00.6, этап 1 замыкания): прибор tools/code_map.py
#      --numbers. Лестница на линкере — вызовы вверх и циклы вызовов между модулями,
#      стены на нуле; двери ядра (всего, только тесты, без читателя снаружи файла) и
#      лишние писатели столбцов реестра — храповики GIGA_BOARD_*_CEILING из
#      tools/check_source_rules.cmake (их рост тем же шагом краснит ceilings). Линкер
#      мерится по объектным файлам сборки GIGA_BUILD через nm; без GIGA_BUILD (копия
#      дерева, MSVC) — только писатели, строка PASS печатает board=off.
#      Дверь и писатель судятся по системе чертежа, а не по файлу (BASIS, раздел 1, «дверь
#      ядра»): дверь — внешняя функция, которую зовёт другая система, модуль вне систем,
#      тело модуля контента или клиент; писатель столбца — система. Функции, которых зовут
#      только модули своей же системы, — проводка: печать inner, без суда. pairs — пар
#      «система зовёт систему», печать. Сторожа слепоты: дверей и столбцов не меньше 64 и 32.
#      state и scratch — изменяемые данные ядра по объектным файлам (закон «глобального состояния
#      нет»): линкер называет всякую не-const переменную со статическим временем жизни, как бы её ни
#      записали; объявлена с thread_local — рабочий список потока (scratch), иначе состояние (state).
#      Оба — храповики; числа нет при board=on — разбор ослеп, красный.
#      nosys — модуль ядра без номера системы чертежа и слоя в манифесте: стена на нуле.
#      split — пар систем чертежа, не разведённых по модулям («A/B» в манифесте): храповик; судится
#      пара, а не файл — разрез модуля на той же паре числа не меняет. split_mods — таких модулей, печать.
#      wordless и wordmany — слово языка и его дверь (BASIS, раздел 1: у слова ровно одна дверь одной
#      системы): глаголов verbs.csv, которых не исполняет ни одно место ядра, — храповик; глаголов с
#      двумя местами и больше — стена на нуле. Таблицу печатает python3 tools/code_map.py --words.
#      joints — заголовки ядра, которые клиенты включают мимо стыков «вид» и «ввод»: храповик.
#
# «ЗНАНИЕ» В C++ НАЧИНАЕТСЯ С ВКЛЮЧЕНИЯ: назвать тип, позвать функцию, прочесть
# поле верхней ступени нельзя, не включив её заголовок прямо или через цепочку.
# Прямое включение каждого файла судится ровно один раз, у источника, поэтому
# цепочка не прячет нарушение — оно стоит у того звена, которое шагнуло вверх.
# Чего включение НЕ видит: чтения СОСТОЯНИЯ верха через тип, объявленный ниже, —
# отсюда правило faction (токены матрицы), и для иных ступеней такие правила
# заводятся тем же способом, когда перепись найдёт обход.
#
# ГРАНИЦА В ВЕРДИКТЕ: зелёный значит «долг не вырос», а НЕ «лестница чиста». Числа
# живого долга стоят в строке PASS рядом с вердиктом ровно затем, чтобы вторую
# фразу нельзя было прочесть из первой.
#
# ЗАПУСК:  cmake -P tools/check_ladder.cmake
#          cmake -DGIGA_ROOT=/путь -P tools/check_ladder.cmake   (копия дерева для мутаций)
# ctest: `ladder`. Обе полярности каждого правила проверены мутациями на копии
# дерева (тело коммита, где гейт заведён), а детекторы ещё и самопроверкой ниже —
# на фикстурах в памяти, каждым прогоном.

cmake_minimum_required(VERSION 3.20)

if(NOT DEFINED GIGA_ROOT OR GIGA_ROOT STREQUAL "")
    get_filename_component(GIGA_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
else()
    get_filename_component(GIGA_ROOT "${GIGA_ROOT}" ABSOLUTE)
endif()

set(LADDER_FAILURES "")

# Порядок каталогов (правило W), отношение ступеней (правило up) и разбор манифеста —
# один файл закона, общий с правящей дверью сборки tools/ladder_wall.cmake.
include("${CMAKE_CURRENT_LIST_DIR}/ladder_law.cmake")

# ---- члены циклов: модуль, достижимый из себя. Смежность — переменные
# `${prefix}<C-идентификатор модуля>`; метка обхода — номер обхода, а не список
# посещённых, чтобы проверка «был ли» стоила O(1).
function(ladder_cycle_members prefix mods out)
    set(_members "")
    set(_pass 0)
    foreach(_m IN LISTS mods)
        math(EXPR _pass "${_pass} + 1")
        string(MAKE_C_IDENTIFIER "${_m}" _mk)
        set(_queue ${${prefix}${_mk}})
        while(_queue)
            list(POP_FRONT _queue _n)
            if(_n STREQUAL _m)
                list(APPEND _members "${_m}")
                break()
            endif()
            string(MAKE_C_IDENTIFIER "${_n}" _nk)
            if(DEFINED _seen_${_nk})
                if(_seen_${_nk} EQUAL _pass)
                    continue()
                endif()
            endif()
            set(_seen_${_nk} ${_pass})
            list(APPEND _queue ${${prefix}${_nk}})
        endwhile()
    endforeach()
    set(${out} "${_members}" PARENT_SCOPE)
endfunction()

# ---- САМОПРОВЕРКА ДЕТЕКТОРОВ на фикстурах в памяти — обе полярности -------------
# Детектор, который перестал видеть, иначе зеленел бы вечно: ноль нарушений при
# сломанном разборе неотличим от чистого дерева.
set(_fixture_allowed
    "L7>L2>TRUE" "L4>L7>FALSE" "L2>L2>TRUE" "T>L7>FALSE" "T>T>TRUE"
    "L7>P>TRUE" "L8>P>TRUE" "L5>P>FALSE" "P>L8>FALSE" "P>K>TRUE"
    "L5>M>FALSE" "M>L8>TRUE" "S>M>TRUE" "B>L3>FALSE" "L3>B>TRUE"
    "K>L7>FALSE" "L0>L1>FALSE" "L8>L0>TRUE")
foreach(_case IN LISTS _fixture_allowed)
    string(REPLACE ">" ";" _c "${_case}")
    list(GET _c 0 _a)
    list(GET _c 1 _b)
    list(GET _c 2 _want)
    ladder_allowed("${_a}" "${_b}" _got)
    if(NOT _got STREQUAL _want)
        list(APPEND LADDER_FAILURES
            "tools/check_ladder.cmake:1: САМОПРОВЕРКА: ladder_allowed(${_a} -> ${_b}) = ${_got}, ждали ${_want} — детектор ступеней сломан")
    endif()
endforeach()
set(_fixture_dirs
    "world>game>FALSE" "game>world>TRUE" "audio>render>FALSE" "app>render>TRUE"
    "render>render>TRUE" "core>world>FALSE" "sim>ecs>TRUE" "ecs>sim>FALSE")
foreach(_case IN LISTS _fixture_dirs)
    string(REPLACE ">" ";" _c "${_case}")
    list(GET _c 0 _a)
    list(GET _c 1 _b)
    list(GET _c 2 _want)
    ladder_dir_ok("${_a}" "${_b}" _got)
    if(NOT _got STREQUAL _want)
        list(APPEND LADDER_FAILURES
            "tools/check_ladder.cmake:1: САМОПРОВЕРКА: ladder_dir_ok(${_a} -> ${_b}) = ${_got}, ждали ${_want} — стена каталогов слепа")
    endif()
endforeach()
# цикл a<->b виден, хвост c->a членом не считается, цепь x->y->z без цикла молчит
set(_fx_a "b")
set(_fx_b "a")
set(_fx_c "a")
set(_fx_x "y")
set(_fx_y "z")
ladder_cycle_members("_fx_" "a;b;c;x;y;z" _fx_members)
if(NOT _fx_members STREQUAL "a;b")
    string(REPLACE ";" "," _fx_members "${_fx_members}")
    list(APPEND LADDER_FAILURES
        "tools/check_ladder.cmake:1: САМОПРОВЕРКА: члены цикла фикстуры = '${_fx_members}', ждали 'a,b' — детектор циклов сломан")
endif()

# ---- манифест ступеней ------------------------------------------------------------
set(_rungs_path "${GIGA_ROOT}/tools/ladder_rungs.txt")
if(NOT EXISTS "${_rungs_path}")
    message(FATAL_ERROR "GIGA_LADDER=FAIL нет манифеста ${_rungs_path}")
endif()
ladder_read_manifest("${_rungs_path}")
list(APPEND LADDER_FAILURES ${_manifest_errors})

# ---- ведомость ---------------------------------------------------------------------
file(STRINGS "${GIGA_ROOT}/tools/ladder_ledger.txt" _ledger_lines ENCODING UTF-8)
set(_ledger_up "")
set(_ledger_cycle "")
set(_ledger_faction "")
foreach(_l IN LISTS _ledger_lines)
    if(_l MATCHES "^[ \t]*#" OR _l MATCHES "^[ \t]*$")
        continue()
    endif()
    if(_l MATCHES "^up[ \t]+([^ \t]+)[ \t]+([^ \t#]+)")
        list(APPEND _ledger_up "${CMAKE_MATCH_1}>${CMAKE_MATCH_2}")
    elseif(_l MATCHES "^cycle[ \t]+([^ \t#]+)")
        list(APPEND _ledger_cycle "${CMAKE_MATCH_1}")
    elseif(_l MATCHES "^faction[ \t]+([^ \t]+)[ \t]+([0-9]+)")
        list(APPEND _ledger_faction "${CMAKE_MATCH_1}>${CMAKE_MATCH_2}")
    else()
        list(APPEND LADDER_FAILURES "tools/ladder_ledger.txt:1: строка не разобрана: '${_l}'")
    endif()
endforeach()

# ---- обход дерева ------------------------------------------------------------------
file(GLOB_RECURSE _src RELATIVE "${GIGA_ROOT}"
     "${GIGA_ROOT}/src/*.h" "${GIGA_ROOT}/src/*.cpp"
     "${GIGA_ROOT}/src/*.inl" "${GIGA_ROOT}/src/*.inc")
list(LENGTH _src _files)


set(_found_up "")
set(_mods "")
set(_hdrs "")
set(_stems "")
set(_wall 0)
foreach(_f IN LISTS _src)
    if(NOT _f MATCHES "^src/([^/]+)/")
        continue()
    endif()
    set(_top "${CMAKE_MATCH_1}")
    if(_f MATCHES "\\.h$")
        list(APPEND _hdrs "${_f}")
    endif()
    string(REGEX REPLACE "\\.(h|cpp|inl|inc)$" "" _fstem "${_f}")
    if(NOT _top STREQUAL "game")
        list(APPEND _stems "${_fstem}")
    endif()
    if(NOT DEFINED _dir_${_top})
        list(APPEND LADDER_FAILURES "${_f}:1: каталог src/${_top} не стоит на лестнице каталогов — впиши его в check_ladder.cmake с местом")
        continue()
    endif()
    set(_game_mod "")
    if(_f MATCHES "^src/game/(.+)\\.(h|cpp|inl|inc)$")
        set(_game_mod "${CMAKE_MATCH_1}")
        string(MAKE_C_IDENTIFIER "${_game_mod}" _gk)
        if(NOT DEFINED _adj_${_gk})
            set(_adj_${_gk} "")
            list(APPEND _mods "${_game_mod}")
        endif()
        ladder_game_class("${_game_mod}" _from)
        if(_from STREQUAL "")
            list(APPEND LADDER_FAILURES "${_f}:1: МОДУЛЬ БЕЗ СТУПЕНИ '${_game_mod}' — впиши его в tools/ladder_rungs.txt (S33: у каждого модуля одна ступень)")
        endif()
    endif()
    file(STRINGS "${GIGA_ROOT}/${_f}" _incs ENCODING UTF-8
         REGEX "^[ \t]*#[ \t]*include[ \t]*\"[^\"]+\"")
    foreach(_i IN LISTS _incs)
        # `;` в хвостовом комментарии рассыпает строку: судим только сам include.
        if(NOT _i MATCHES "^[ \t]*#[ \t]*include[ \t]*\"([^\"]+)\"")
            continue()
        endif()
        set(_target "${CMAKE_MATCH_1}")
        # ДВА if, не один: в `if(X MATCHES r AND DEFINED v_${CMAKE_MATCH_1})`
        # переменная раскрывается ДО сопоставления и несёт прошлое совпадение —
        # так стена молчала на первом прогоне мутаций (world→game зеленело).
        set(_tdir "")
        if(_target MATCHES "^([^/]+)/")
            set(_tdir "${CMAKE_MATCH_1}")
        endif()
        if(NOT _tdir STREQUAL "" AND DEFINED _dir_${_tdir})
            ladder_dir_ok("${_top}" "${_tdir}" _dok)
            if(NOT _dok)
                math(EXPR _wall "${_wall} + 1")
                list(APPEND LADDER_FAILURES "${_f}:1: СТЕНА КАТАЛОГОВ: src/${_top} включает `${_target}` — каталог выше или соседний (S33 п.7)")
            endif()
        endif()
        if(EXISTS "${GIGA_ROOT}/src/${_target}")
            if(_f MATCHES "\\.h$" AND _target MATCHES "\\.h$")
                string(MAKE_C_IDENTIFIER "${_f}" _hk)
                list(APPEND _hadj_${_hk} "src/${_target}")
            endif()
            if(NOT _top STREQUAL "game" AND NOT _tdir STREQUAL "game")
                string(REGEX REPLACE "\\.(h|cpp|inl|inc)$" "" _tstem "src/${_target}")
                if(NOT _tstem STREQUAL _fstem)
                    string(MAKE_C_IDENTIFIER "${_fstem}" _sk)
                    list(APPEND _sadj_${_sk} "${_tstem}")
                endif()
            endif()
        endif()
        if(_game_mod STREQUAL "" OR NOT _target MATCHES "^game/(.+)\\.(h|cpp|inl|inc)$")
            continue()
        endif()
        set(_tmod "${CMAKE_MATCH_1}")
        if(_tmod STREQUAL _game_mod)
            continue()
        endif()
        list(APPEND _adj_${_gk} "${_tmod}")
        string(MAKE_C_IDENTIFIER "${_tmod}" _tk)
        ladder_game_class("${_tmod}" _to)
        if(_to STREQUAL "")
            continue() # цель без ступени назовёт её собственный обход
        endif()
        if(_from STREQUAL "")
            continue()
        endif()
        ladder_allowed("${_from}" "${_to}" _ok)
        if(NOT _ok)
            list(APPEND _found_up "${_f}>${_tmod}")
            set(_why_${_gk}_${_tk} "${_from} -> ${_to}")
        endif()
    endforeach()
endforeach()
list(LENGTH _mods _mod_count)

# сторожа слепоты: ноль нарушений при сломанном обходе — ложь, а не чистота
if(_files LESS 250)
    list(APPEND LADDER_FAILURES "tools/check_ladder.cmake:1: прочитано всего ${_files} файлов src/ — обход ослеп")
endif()
if(_mod_count LESS 90)
    list(APPEND LADDER_FAILURES "tools/check_ladder.cmake:1: модулей src/game всего ${_mod_count} — обход ослеп")
endif()
list(REMOVE_DUPLICATES _stems)
list(LENGTH _hdrs _hdr_count)
list(LENGTH _stems _stem_count)
if(_hdr_count LESS 100 OR _stem_count LESS 50)
    list(APPEND LADDER_FAILURES "tools/check_ladder.cmake:1: заголовков ${_hdr_count}, модулей вне src/game ${_stem_count} — обход ослеп")
endif()

# манифест без модуля — устарел
foreach(_m IN LISTS _manifest_mods)
    list(FIND _mods "${_m}" _at)
    if(_at LESS 0)
        list(APPEND LADDER_FAILURES "tools/ladder_rungs.txt:1: УСТАРЕЛА СТРОКА '${_m}' — модуля нет в src/game, вычеркни")
    endif()
endforeach()

# ---- up: сверка пар --------------------------------------------------------------
list(REMOVE_DUPLICATES _found_up)
foreach(_p IN LISTS _found_up)
    list(FIND _ledger_up "${_p}" _at)
    if(_at LESS 0)
        string(REPLACE ">" " " _ps "${_p}")
        list(APPEND LADDER_FAILURES "${_ps}: НОВОЕ НАРУШЕНИЕ ЛЕСТНИЦЫ — включение вверх (S33). Срежь по шву, рост ведомости — только словом владельца")
    endif()
endforeach()
foreach(_p IN LISTS _ledger_up)
    list(FIND _found_up "${_p}" _at)
    if(_at LESS 0)
        string(REPLACE ">" " " _ps "${_p}")
        list(APPEND LADDER_FAILURES "tools/ladder_ledger.txt:1: УСТАРЕЛА СТРОКА 'up ${_ps}' — исключения в коде нет, вычеркни (ведомость тает)")
    endif()
endforeach()
list(LENGTH _found_up _up_count)

# ---- cycle: члены циклов ---------------------------------------------------------
foreach(_m IN LISTS _mods)
    string(MAKE_C_IDENTIFIER "${_m}" _mk)
    list(REMOVE_DUPLICATES _adj_${_mk})
endforeach()
ladder_cycle_members("_adj_" "${_mods}" _cyc)
foreach(_m IN LISTS _cyc)
    list(FIND _ledger_cycle "${_m}" _at)
    if(_at LESS 0)
        list(APPEND LADDER_FAILURES "src/game/${_m}: НОВЫЙ ЧЛЕН ЦИКЛА ВКЛЮЧЕНИЙ — граф обязан быть ацикличным (S33 п.2)")
    endif()
endforeach()
foreach(_m IN LISTS _ledger_cycle)
    list(FIND _cyc "${_m}" _at)
    if(_at LESS 0)
        list(APPEND LADDER_FAILURES "tools/ladder_ledger.txt:1: УСТАРЕЛА СТРОКА 'cycle ${_m}' — модуль вышел из цикла, вычеркни (ведомость тает)")
    endif()
endforeach()
list(LENGTH _cyc _cycle_count)

# ---- hcycle / scycle: стены на нуле --------------------------------------------------
ladder_cycle_members("_hadj_" "${_hdrs}" _hcyc)
list(LENGTH _hcyc _hcycle_count)
foreach(_m IN LISTS _hcyc)
    list(APPEND LADDER_FAILURES "${_m}:1: ЦИКЛ ЗАГОЛОВКОВ — заголовок достижим из себя по включениям — стена на нуле, ведомости нет")
endforeach()
ladder_cycle_members("_sadj_" "${_stems}" _scyc)
list(LENGTH _scyc _scycle_count)
foreach(_m IN LISTS _scyc)
    list(APPEND LADDER_FAILURES "${_m}:1: ЦИКЛ МОДУЛЕЙ ВНЕ src/game — модуль (.h/.cpp) достижим из себя — режь по шву (S33 п.2), стена на нуле")
endforeach()

# ---- faction: состояние ступени фракций снизу ------------------------------------
# Токены СОСТОЯНИЯ ступени фракций — матрица отношений и её двери. Номер фракции
# в записи и словарь faction.h — числа и таблица, не состояние (S33 п.5).
set(_faction_re "(^|[^A-Za-z0-9_])(FactionRelations|bodies_hostile|hostile_pair|faction_affinity|add_mutual|reset_player_row_col)([^A-Za-z0-9_]|$)")
set(_found_faction "")
set(_faction_lines 0)
foreach(_f IN LISTS _src)
    if(NOT _f MATCHES "^src/game/(.+)\\.(h|cpp|inl|inc)$")
        continue()
    endif()
    set(_m "${CMAKE_MATCH_1}")
    string(MAKE_C_IDENTIFIER "${_m}" _mk)
    if(_m MATCHES "^floors/" OR NOT DEFINED _rung_${_mk})
        continue()
    endif()
    if(_rung_${_mk} MATCHES "^(L8|M|S)$")
        continue()
    endif()
    file(READ "${GIGA_ROOT}/${_f}" _body)
    # строки — без `;` и скобок, которые ломают список CMake
    string(REPLACE ";" "," _body "${_body}")
    string(REPLACE "[" "(" _body "${_body}")
    string(REPLACE "]" ")" _body "${_body}")
    string(REPLACE "\n" ";" _lines "${_body}")
    set(_n 0)
    foreach(_ln IN LISTS _lines)
        string(FIND "${_ln}" "//" _cut)
        if(_cut GREATER -1)
            string(SUBSTRING "${_ln}" 0 ${_cut} _ln)
        endif()
        if(_ln MATCHES "^[ \t]*\\*")
            continue()
        endif()
        if(_ln MATCHES "${_faction_re}")
            math(EXPR _n "${_n} + 1")
        endif()
    endforeach()
    if(_n GREATER 0)
        list(APPEND _found_faction "${_f}>${_n}")
        math(EXPR _faction_lines "${_faction_lines} + ${_n}")
    endif()
endforeach()
foreach(_p IN LISTS _found_faction)
    list(FIND _ledger_faction "${_p}" _at)
    if(_at LESS 0)
        string(REPLACE ">" " " _ps "${_p}")
        list(APPEND LADDER_FAILURES "${_ps}: СОСТОЯНИЕ ФРАКЦИЙ СНИЗУ — счёт строк не совпал с ведомостью (рост — нарушение, убыль — вычеркни число рукой)")
    endif()
endforeach()
foreach(_p IN LISTS _ledger_faction)
    list(FIND _found_faction "${_p}" _at)
    if(_at LESS 0)
        string(REPLACE ">" " " _ps "${_p}")
        list(APPEND LADDER_FAILURES "tools/ladder_ledger.txt:1: строка 'faction ${_ps}' не совпала с кодом — поправь число рукой (ведомость тает)")
    endif()
endforeach()

# ---- board: доска ядра -----------------------------------------------------------
if(NOT DEFINED GIGA_PYTHON OR GIGA_PYTHON STREQUAL "")
    find_program(GIGA_PYTHON NAMES python3 python)
endif()
set(_board "none")
set(_board_line "")
if(NOT GIGA_PYTHON)
    list(APPEND LADDER_FAILURES "доска ядра: нет python — tools/code_map.py не запущен, без питона гейт краснеет, а не молчит")
else()
    set(_board_build "-")
    if(DEFINED GIGA_BUILD AND NOT GIGA_BUILD STREQUAL "")
        set(_board_build "${GIGA_BUILD}")
    endif()
    execute_process(
        COMMAND "${GIGA_PYTHON}" "${GIGA_ROOT}/tools/code_map.py" --numbers "${_board_build}"
        WORKING_DIRECTORY "${GIGA_ROOT}"
        RESULT_VARIABLE _brc OUTPUT_VARIABLE _bout ERROR_VARIABLE _berr)
    string(REGEX MATCH "GIGA_BOARD [^\n]*" _board_line "${_bout}")
    if(NOT _brc EQUAL 0 OR _board_line STREQUAL "")
        list(APPEND LADDER_FAILURES "доска ядра: прибор упал (код ${_brc}): ${_berr}")
    else()
        string(REGEX MATCH "link=([a-z-]+)" _m "${_board_line}")
        set(_board "${CMAKE_MATCH_1}")
        foreach(_k up cycles doors inner test_doors orphan_doors pairs state scratch writers columns nosys split split_mods wordless wordmany joints)
            set(_b_${_k} "")
            if(_board_line MATCHES " ${_k}=([0-9]+)")
                set(_b_${_k} "${CMAKE_MATCH_1}")
            endif()
        endforeach()
        file(STRINGS "${GIGA_ROOT}/tools/check_source_rules.cmake" _bceil
             REGEX "^set\\(GIGA_BOARD_[A-Z_]+_CEILING [0-9]+\\)")
        foreach(_c IN LISTS _bceil)
            if(_c MATCHES "^set\\(GIGA_BOARD_([A-Z_]+)_CEILING ([0-9]+)\\)")
                string(TOLOWER "${CMAKE_MATCH_1}" _ck)
                set(_cap_${_ck} "${CMAKE_MATCH_2}")
            endif()
        endforeach()
        set(_board_keys writers split wordless wordmany joints)
        if(_b_columns STREQUAL "" OR _b_columns LESS 32)
            list(APPEND LADDER_FAILURES "доска ядра ослепла: столбцов реестра в обращениях найдено «${_b_columns}» — разбор писателей ничего не видит, число writers не судится")
        endif()
        if(_board STREQUAL "on")
            list(APPEND _board_keys doors test_doors orphan_doors state scratch)
            if(_b_doors STREQUAL "" OR _b_doors LESS 64)
                list(APPEND LADDER_FAILURES "доска ядра ослепла: дверей найдено «${_b_doors}» — разбор объектных файлов ничего не видит")
            endif()
            if(NOT _b_up STREQUAL "0")
                list(APPEND LADDER_FAILURES "ЛЕСТНИЦА НА ЛИНКЕРЕ: вызовов вверх ${_b_up} — стена на нуле, пары печатает python3 tools/code_map.py --core")
            endif()
            if(NOT _b_cycles STREQUAL "0")
                list(APPEND LADDER_FAILURES "ЛЕСТНИЦА НА ЛИНКЕРЕ: циклов вызовов между модулями ${_b_cycles} — стена на нуле, состав печатает python3 tools/code_map.py --core")
            endif()
        elseif(NOT _board_build STREQUAL "-")
            list(APPEND LADDER_FAILURES "доска ядра ослепла: link=${_board} при GIGA_BUILD=${_board_build} — нет объектных файлов сборки или nm")
        endif()
        if(NOT _b_nosys STREQUAL "0")
            list(APPEND LADDER_FAILURES "МОДУЛЬ БЕЗ СИСТЕМЫ ЧЕРТЕЖА: строк с дырой «${_b_nosys}» — стена на нуле: у строки tools/ladder_rungs.txt после ступени стоят номер системы BASIS.md (или «-») и слой; какие строки, печатает python3 tools/code_map.py --systems")
        endif()
        foreach(_k IN LISTS _board_keys)
            if(NOT DEFINED _cap_${_k} OR _b_${_k} STREQUAL "")
                list(APPEND LADDER_FAILURES "доска ядра: нет числа или потолка ${_k} (прибор или tools/check_source_rules.cmake)")
            elseif(_b_${_k} GREATER _cap_${_k})
                string(TOUPPER "${_k}" _ku)
                list(APPEND LADDER_FAILURES "ДОСКА ЯДРА: ${_k} ${_b_${_k}} > потолка ${_cap_${_k}} — число только вниз: новая дверь, новый писатель столбца, новая пара систем в одном модуле, новая статическая переменная ядра, новый глагол без двери или с двумя, новое включение ядра клиентом мимо стыков — вопрос владельцу и подъём GIGA_BOARD_${_ku}_CEILING отдельным шагом")
            endif()
        endforeach()
    endif()
endif()
if(_board STREQUAL "on")
    set(_board_pass "board=on link_up=${_b_up} link_cycles=${_b_cycles} doors=${_b_doors}/${_cap_doors} inner=${_b_inner} test_doors=${_b_test_doors}/${_cap_test_doors} orphan_doors=${_b_orphan_doors}/${_cap_orphan_doors} pairs=${_b_pairs} state=${_b_state}/${_cap_state} scratch=${_b_scratch}/${_cap_scratch} writers=${_b_writers}/${_cap_writers} columns=${_b_columns} nosys=${_b_nosys} split=${_b_split}/${_cap_split} split_mods=${_b_split_mods} wordless=${_b_wordless}/${_cap_wordless} wordmany=${_b_wordmany}/${_cap_wordmany} joints=${_b_joints}/${_cap_joints}")
else()
    set(_board_pass "board=${_board} writers=${_b_writers}/${_cap_writers} columns=${_b_columns} nosys=${_b_nosys} split=${_b_split}/${_cap_split} split_mods=${_b_split_mods} wordless=${_b_wordless}/${_cap_wordless} wordmany=${_b_wordmany}/${_cap_wordmany} joints=${_b_joints}/${_cap_joints}")
endif()

# ---- вердикт -----------------------------------------------------------------------
list(LENGTH LADDER_FAILURES _fail_count)
if(_fail_count GREATER 0)
    message("GIGA_LADDER=FAIL")
    foreach(_x IN LISTS LADDER_FAILURES)
        message("- ${_x}")
    endforeach()
    message(FATAL_ERROR
        "${_fail_count} нарушений лестницы (CANON S33). Срежь по шву либо получи "
        "слово владельца; детектор не ослабляй.")
endif()

# Одна строка: вердикт и числа живого долга рядом (см. ГРАНИЦА В ВЕРДИКТЕ).
message("GIGA_LADDER=PASS files=${_files} modules=${_mod_count} wall=${_wall} up=${_up_count} cycle=${_cycle_count} faction=${_faction_lines} hcycle=${_hcycle_count} scycle=${_scycle_count} ${_board_pass}")
