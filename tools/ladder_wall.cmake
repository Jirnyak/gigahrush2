# ЛЕСТНИЦА КОМПИЛЯТОРОМ — правящая дверь закона tools/ladder_law.cmake (CANON S33).
#
# Общего корня включений `src/` у единиц сборки ядра и оболочки нет. При конфигурации
# для каждого заголовка `src/<путь>` пишется пересылка `<сборка>/ladder/see/<класс>/<путь>`
# (класс — каталог вне game или ступень модуля game по tools/ladder_rungs.txt), и каждая
# единица сборки получает корни только своего класса и тех, кого класс вправе знать.
# Включение вверх или вбок находит заголовок лишь в корне `deny`, а там — `#error` с
# именем ступени. Заголовок без класса и исходник вне лестницы — отказ конфигурации.
#
# Чего стена не видит (держит гейт ladder и правило формы включения source_rules):
# заголовок нижней ступени, включающий верхний, если его включают только сверху;
# включение относительным путём `"../game/x.h"` — компилятор ищет рядом с файлом
# раньше корней.

include("${CMAKE_CURRENT_LIST_DIR}/ladder_law.cmake")

set(GIGA_LADDER_ROOT "${CMAKE_BINARY_DIR}/ladder")
set(_giga_rungs_file "${CMAKE_SOURCE_DIR}/tools/ladder_rungs.txt")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_giga_rungs_file}")
ladder_read_manifest("${_giga_rungs_file}")
if(_manifest_errors)
    list(JOIN _manifest_errors "\n  " _giga_manifest_text)
    message(FATAL_ERROR "ЛЕСТНИЦА: манифест не разобран:\n  ${_giga_manifest_text}")
endif()

function(_giga_ladder_write path body)
    set(_old "")
    if(EXISTS "${path}")
        file(READ "${path}" _old)
    endif()
    if(NOT _old STREQUAL body)
        file(WRITE "${path}" "${body}")
    endif()
endfunction()

function(giga_ladder_roots)
    file(GLOB_RECURSE _hdrs CONFIGURE_DEPENDS RELATIVE "${CMAKE_SOURCE_DIR}/src"
         "${CMAKE_SOURCE_DIR}/src/*.h" "${CMAKE_SOURCE_DIR}/src/*.inl"
         "${CMAKE_SOURCE_DIR}/src/*.inc")
    list(LENGTH _hdrs _count)
    if(_count LESS 200)
        message(FATAL_ERROR "ЛЕСТНИЦА: заголовков src/ всего ${_count} — обход ослеп")
    endif()
    foreach(_c IN LISTS LADDER_DIRS LADDER_CLASSES)
        if(NOT _c STREQUAL "game")
            file(MAKE_DIRECTORY "${GIGA_LADDER_ROOT}/see/${_c}")
        endif()
    endforeach()
    set(_want "")
    foreach(_h IN LISTS _hdrs)
        ladder_file_class("${_h}" _c)
        if(_c STREQUAL "")
            message(FATAL_ERROR
                "ЛЕСТНИЦА: src/${_h} — каталог или модуль без ступени; впиши модуль в tools/ladder_rungs.txt (S33: у каждого модуля одна ступень)")
        endif()
        set(_see "${GIGA_LADDER_ROOT}/see/${_c}/${_h}")
        set(_deny "${GIGA_LADDER_ROOT}/deny/${_h}")
        _giga_ladder_write("${_see}" "#include \"${CMAKE_SOURCE_DIR}/src/${_h}\"\n")
        _giga_ladder_write("${_deny}"
            "#error \"ЛЕСТНИЦА (CANON S33): ${_h} стоит на ступени ${_c} - этой единице сборки знать её нельзя (tools/ladder_rungs.txt)\"\n")
        list(APPEND _want "${_see}" "${_deny}")
    endforeach()
    file(GLOB_RECURSE _have "${GIGA_LADDER_ROOT}/*")
    list(REMOVE_ITEM _have ${_want})
    if(_have)
        file(REMOVE ${_have})
    endif()
endfunction()

function(giga_ladder_wall)
    foreach(_s IN LISTS ARGN)
        get_filename_component(_abs "${_s}" ABSOLUTE)
        file(RELATIVE_PATH _rel "${CMAKE_SOURCE_DIR}/src" "${_abs}")
        ladder_file_class("${_rel}" _c)
        if(_rel MATCHES "^\\.\\." OR _c STREQUAL "")
            message(FATAL_ERROR
                "ЛЕСТНИЦА: исходник ${_s} не стоит на лестнице — каталог вне src/ или модуль без ступени (tools/ladder_rungs.txt)")
        endif()
        ladder_sees("${_c}" _sees)
        set(_dirs "")
        foreach(_x IN LISTS _sees)
            list(APPEND _dirs "${GIGA_LADDER_ROOT}/see/${_x}")
        endforeach()
        list(APPEND _dirs "${GIGA_LADDER_ROOT}/deny")
        set_property(SOURCE "${_abs}" APPEND PROPERTY INCLUDE_DIRECTORIES ${_dirs})
    endforeach()
endfunction()
