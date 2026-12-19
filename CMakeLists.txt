# 3.21 is a hard floor, not a preference: MSVC gained a CXX23 mapping in CMake
# 3.21 (3.20 rejects CMAKE_CXX_STANDARD 23 outright), and $<TARGET_RUNTIME_DLLS>
# — which stages SDL3.dll beside the exe on Windows — is also 3.21.
cmake_minimum_required(VERSION 3.21)

# C is enabled ONLY because libktx is a C library and its targets ask CMake for C
# compiler features; without it the generate step dies with "No known features for C
# compiler" AFTER a successful 321-second configure, which reads like a toolchain fault
# rather than a missing language. No first-party source is C — every file under src/ is
# C++23 — and giga_target_flags() only ever touches CXX targets, so this widens what CMake
# may probe and nothing about how this engine is compiled.
project(gigahrush2 LANGUAGES CXX C)

# ---------------------------------------------------------------------------
# gigahrush2 — universal voxel core engine.
#
# This is the *engine core*, not a game: a monolithic 128^3 macro world, 8^3
# sub-voxel masks per cell, runtime-registered typed scalar fields, vector
# gravity, a 4D level stack, swept-AABB physics, cellular fluid, and an
# attachable ECS camera/controller. Rendering is a minimal-but-real Vulkan
# backend (MoltenVK on macOS) that actually opens a window and draws the world
# as instanced cubes with an ImGui overlay. Gameplay content is intentionally
# left for game teams to layer on top via ECS components + systems.
#
# Dependencies:
#   - Vulkan                  -> system (Homebrew / LunarG SDK) via find_package
#   - SDL3                    -> system if present, else pinned via FetchContent
#   - EnTT, Dear ImGui        -> pinned via FetchContent
# No GLM: the engine ships its own dependency-free math in src/core/math.h.
#
# Platforms: macOS (Clang + MoltenVK) and Windows (MSVC + LunarG Vulkan SDK).
# See tools/win/ for the Windows build entry point.
# ---------------------------------------------------------------------------

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

option(GIGA_ASAN "Build with Address + UB sanitizers" OFF)
option(GIGA_BUILD_TESTS "Build the engine unit tests" ON)
option(GIGA_CORE_ONLY "Только ядро: giga_core, giga_game, их тесты и гейты — без оболочки, шейдеров, Vulkan, SDL, ImGui и KTX" OFF)

if(NOT MSVC)
    add_compile_options($<$<CONFIG:Release>:-O3> $<$<CONFIG:RelWithDebInfo>:-O2>)
    if(GIGA_ASAN)
        add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer
            -fno-sanitize=vptr -g)
        add_link_options(-fsanitize=address,undefined)
    endif()
else()
    # /utf-8 is load-bearing now, not merely defensive: src/game/mob_table.cpp and
    # item_table.cpp are generated with Cyrillic name literals, so the source
    # charset has to be pinned rather than inferred from the host's ANSI codepage.
    # (It started as insurance — measured, the emitted bytes were byte-identical
    # with and without it — and became necessary the moment the content tables
    # landed.) On a DBCS locale a multi-byte character can also swallow the
    # following quote and break the parse outright.
    # NOMINMAX is load-bearing: <SDL3/SDL.h> can reach <windows.h>, whose
    # min/max macros collide with the std::min/max/clamp used in core/math.h,
    # sim/fluid.cpp, render/vk_swapchain.cpp and input/input.cpp.
    # /permissive- НЕ ЗДЕСЬ, а в giga_target_flags() ниже — ЗАМЕРЕНО, а не из
    # вкуса: директорная опция наследуется каждым подпроектом FetchContent, и
    # basisu внутри KTX-Software (external/basisu/encoder/cppspmd_sse.h:496,508)
    # возвращает временный объект неконстантной ССЫЛКОЙ — старое нестандартное
    # расширение MSVC, которое /permissive- как раз и выключает. Сборка на
    # раннере 2026-09-12 умирала там error C2440, строго по той же причине, по
    # которой LTO ниже намеренно не директорная: наша политика третьей стороне
    # не навязывается. Своим целям conformance-режим остаётся — все до одной
    # проходят через giga_target_flags(), кроме giga_imgui, а это тоже чужой код.
    add_compile_options(/utf-8 /Zc:__cplusplus /MP)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if(GIGA_ASAN)
        add_compile_options(/fsanitize=address)
    endif()
endif()

# Link-time optimization, probed once and applied per-target below. It is
# deliberately NOT set as a directory variable: those are inherited by every
# FetchContent subproject, which would push /GL (or -flto) through all of SDL3
# and Dear ImGui — slow to build and a less-tested compile path for platform C.
include(CheckIPOSupported)
set(_giga_ipo FALSE)
if(NOT MSVC)
    check_ipo_supported(RESULT _giga_ipo OUTPUT _giga_ipo_msg)
endif()

# ---- Per-target policy -----------------------------------------------------
# One place instead of five near-identical if(MSVC) blocks. Applies our warning
# level, the conformance mode, the RTTI decision, and LTO — so third-party
# targets get none of it.
#
# `rtti` controls whether the target may use RTTI. The no-exceptions rule
# (AGENTS.md) is enforced by the compiler on Clang/GCC only: MSVC's STL is not
# supportable under _HAS_EXCEPTIONS=0 (it rewrites every STL catch block to
# `else if (0)`, so vector::at terminates instead of throwing, and mixing the
# macro across TUs is an undiagnosable ODR violation). On MSVC we therefore
# compile /EHsc and the rule reverts to code discipline. Consequence worth
# remembering: the macOS build is the mechanical enforcer — introduce a throw
# and macOS catches it while Windows stays green. See tools/win/README.md.
function(giga_target_flags tgt rtti)
    if(MSVC)
        target_compile_options(${tgt} PRIVATE /W4 /EHsc
            /permissive-  # conformance-режим — ТОЛЬКО своим (см. выше)
            /wd4100  # unreferenced formal parameter (== -Wno-unused-parameter)
        )
        if(NOT rtti)
            target_compile_options(${tgt} PRIVATE /GR-)
        endif()
    else()
        target_compile_options(${tgt} PRIVATE -Wall -Wextra -Wno-unused-parameter)
        if(NOT rtti)
            target_compile_options(${tgt} PRIVATE -fno-rtti -fno-exceptions)
        endif()
    endif()
    # ---- Architecture baseline — the ONE place per-ISA flags live ------------
    # Two shipping platforms, two ISAs: Windows/Linux are x86-64 and get AVX2+FMA
    # (the fork's Windows perf work, kept); macOS is arm64 where NEON is the
    # compiler default and no flag exists or is needed. Any future per-ISA flag
    # goes HERE, not next to its feature — that is how this stays one decision
    # instead of an accretion of scattered gates.
    # STEAM MINSPEC CALL, deliberately open: /arch:AVX2 makes the binary refuse
    # pre-2013 x86 CPUs (a few % of the Steam survey). Revisit before shipping;
    # the compromise then is a lower baseline or runtime dispatch, decided on a
    # sim_bench measurement, not here.
    if(MSVC)
        target_compile_options(${tgt} PRIVATE /arch:AVX2)
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
        target_compile_options(${tgt} PRIVATE -mavx2 -mfma)
    endif()
    if(_giga_ipo)
        # Release only. MSVC adds /INCREMENTAL to RelWithDebInfo, which conflicts
        # with the /LTCG that IPO implies (LNK4075); LTO also defeats the point
        # of a fast-iteration debug-info build.
        set_property(TARGET ${tgt} PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
        if(NOT MSVC)
            set_property(TARGET ${tgt} PROPERTY
                INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
        endif()
    endif()
endfunction()

# ---- Third-party (pinned) -------------------------------------------------
include(FetchContent)
set(FETCHCONTENT_UPDATES_DISCONNECTED ON CACHE BOOL
    "Reuse populated FetchContent deps without network updates" FORCE)

FetchContent_Declare(EnTT
    GIT_REPOSITORY https://github.com/skypjack/entt.git
    GIT_TAG v3.14.0 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(EnTT)
# Сторонние заголовки EnTT подключаем как SYSTEM (-isystem), чтобы GCC 13/14/15
# не падал на -Werror=ignored-qualifiers в entt/entity/sparse_set.hpp при
# сохранении 100% -Werror / /WX на собственном коде (P1 RFC-2).
if(TARGET EnTT)
    get_target_property(_giga_entt_inc EnTT INTERFACE_INCLUDE_DIRECTORIES)
    if(_giga_entt_inc)
        set_target_properties(EnTT PROPERTIES
            INTERFACE_SYSTEM_INCLUDE_DIRECTORIES "${_giga_entt_inc}")
    endif()
endif()

if(NOT GIGA_CORE_ONLY)
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.5 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(imgui)

# libktx — reads the KTX2 texture containers in data/textures/ and transcodes them.
#
# WHY A LIBRARY AND NOT A HAND-ROLLED READER. The committed maps are UASTC 4x4 with
# supercompressionScheme 2 (Zstd), so a level is a zstd stream of UASTC blocks that has to
# be inflated AND transcoded before the GPU can see it — the payload has
# vkFormat = VK_FORMAT_UNDEFINED, so there is deliberately nothing to hand
# VkImageCreateInfo until the transcode has happened. That transcode is a real
# entropy-coded format conversion, not a memcpy, and writing it by hand would be a
# thousand lines of someone else's already-tested work. See data/textures/README.md for the
# measured container contract.
#
# The trade was made knowingly: UASTC+Zstd is 25.06 MiB in git for the six bound materials
# against 32.00 MiB for the same six as raw BC7. The raw path needs no library at all, so if
# this dependency ever becomes a problem, `tools/fetch_textures.py --format bc7` regenerates
# a library-free pack and the loader keeps only its container parsing.
#
# Everything off but the transcoder: KTX_FEATURE_WRITE and the tools would pull in a writer
# and a CLI this engine never calls, and the tests would add a target to every build.
set(KTX_FEATURE_TESTS       OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_TOOLS       OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_STATIC_LIBRARY ON CACHE BOOL "" FORCE)
set(KTX_FEATURE_WRITE       OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_DOC         OFF CACHE BOOL "" FORCE)
set(KTX_FEATURE_LOADTEST_APPS OFF CACHE BOOL "" FORCE)
set(BASISU_SUPPORT_ENCODER  OFF CACHE BOOL "" FORCE)
FetchContent_Declare(ktx
    GIT_REPOSITORY https://github.com/KhronosGroup/KTX-Software.git
    GIT_TAG v4.4.0 GIT_SHALLOW TRUE)
# C++17 НА ВРЕМЯ ktx, и это не вкусовщина. CMAKE_CXX_STANDARD — директорная
# переменная: она читается при создании КАЖДОЙ цели, включая чужие, поэтому
# basisu внутри KTX собирался нашим C++23 (замерено: compile_commands.json
# даёт -std=c++2b на basisu_kernels_sse.cpp). А в C++23 действует P2266
# «simpler implicit move»: `return dst;` при параметре `vfloat&& dst` стал
# xvalue и больше НЕ привязывается к возвращаемому `vfloat&` —
# external/basisu/encoder/cppspmd_sse.h:496 и :508 делают ровно это.
# MSVC правило реализовал и падает error C2440; AppleClang его не применяет,
# поэтому macOS собирался зелёным и дефект был не виден с этой стороны.
# Библиотеке 2019 года наш стандарт не нужен и не обещан — тот же принцип,
# по которому ей не достаются ни LTO, ни /permissive-.
set(_giga_cxx_std_save ${CMAKE_CXX_STANDARD})
set(CMAKE_CXX_STANDARD 17)
FetchContent_MakeAvailable(ktx)
set(CMAKE_CXX_STANDARD ${_giga_cxx_std_save})
# И ОТДЕЛЬНО /permissive (без минуса) той же ktx: наш /permissive- — тоже
# директорный, и basisu 2019 года строгого режима не переживает. Два фикса про
# одну библиотеку, но про РАЗНОЕ — стандарт и режим соответствия; ни один не
# заменяет другой.
if(MSVC AND TARGET ktx)
    target_compile_options(ktx PRIVATE /permissive)
endif()

# ---- System dependencies --------------------------------------------------
# Vulkan is always a system dependency: MoltenVK via Homebrew on macOS, the
# LunarG SDK on Windows (set VULKAN_SDK). glslc ships with both.
find_package(Vulkan REQUIRED)
if(NOT Vulkan_GLSLC_EXECUTABLE)
    message(FATAL_ERROR "glslc not found. macOS: brew install shaderc. "
        "Windows: install the LunarG Vulkan SDK and set VULKAN_SDK.")
endif()

# Threads is a CORE dependency: the nav bake job system (src/core/jobs.h) fans
# its 64 per-node BFS across std::thread. Found here so giga_core can link it.
endif()
find_package(Threads REQUIRED)

# SDL3: prefer a system install (Homebrew), otherwise build it from source.
# Windows has no system SDL3, so FetchContent is the normal path there.
if(NOT GIGA_CORE_ONLY)
find_package(SDL3 QUIET CONFIG)
if(NOT SDL3_FOUND)
    message(STATUS "SDL3 not found on the system — fetching from source.")
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.12 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(SDL3)
endif()

set(IMGUI_SOURCES
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp)

# ---- Engine core library --------------------------------------------------
# Everything except the app entry point and rendering lives here so tests can
# link the simulation core without pulling in SDL/Vulkan/ImGui.
# src/core is header-only today (math.h, wrap.h, jobs.h) but is globbed anyway,
# so the first .cpp added there is compiled instead of silently ignored.
# ---- Кодоген таблиц: ГЕЙТ СЛЕДИТ, А НЕ ЧЕЛОВЕК -----------------------------
# Закон владельца 2026-09-24: «надо гарантировать, чтобы все технические таблицы
# компилировались автоматически, а то ещё за этим следить».
#
# Следит ctest `tables_fresh` (tools/check_tables_fresh.cmake): он гоняет все
# tools/gen_*.py в копии дерева и сверяет выход с закоммиченным ПОБАЙТНО. Почему
# гейт, а не add_custom_command на каждый генератор, и почему у гейта нет спеки
# входов, которой можно соврать — написано в шапке самого гейта. Короткая
# версия: выход генераторов коммитится по контракту «the generated header is
# committed so the build needs no Python», и ломать этот контракт не за что —
# сборка не должна ни мутировать дерево, ни требовать питона, ни гоняться с
# glslc за shaders/material_surface.glsl. Помнить про перегенерацию не надо, но
# помнит гейт, а не сборка.
#
# Питон здесь ТОЛЬКО ИНСТРУМЕНТ: он генерирует код и гоняет гейт. В рантайме и
# в поставке его нет, игра собирается и запускается без него (разрешение
# владельца 2026-09-30: «если чисто как тул, то я снимаю запрет»).
#
# Ищем БЕЗ REQUIRED — терять СБОРКУ на машине без питона незачем, таблицы
# закоммичены. Но гейт при этом регистрируется ВСЕГДА и в его отсутствие
# КРАСНЕЕТ, а не исчезает: тестов в ctest ровно девять на любой машине. Гейт,
# который может молча не зарегистрироваться, — это тот же дефект, за который
# дерево уже платило (enable_testing() стоял внутри if(GIGA_BUILD_TESTS), и
# ctest печатал зелёные 8/8 на бинарниках прошлой сборки). Пропавший тест не
# виден в отчёте; красный — виден.
endif()
find_package(Python3 COMPONENTS Interpreter)

# ---- Лестница компилятором (CANON S33) -------------------------------------
# Общего корня включений src/ у ядра и оболочки НЕТ: каждая их единица сборки видит
# заголовки только своего класса и тех, кого класс вправе знать (tools/ladder_wall.cmake
# из манифеста tools/ladder_rungs.txt). Весь src/ одним корнем — цель giga_src, её
# линкуют только тесты и приборы: они над лестницей.
include(tools/ladder_wall.cmake)
giga_ladder_roots()
add_library(giga_src INTERFACE)
target_include_directories(giga_src INTERFACE ${CMAKE_SOURCE_DIR}/src)

file(GLOB_RECURSE GIGA_CORE_SOURCES CONFIGURE_DEPENDS
    src/core/*.cpp src/world/*.cpp src/sim/*.cpp src/ecs/*.cpp)

add_library(giga_core STATIC ${GIGA_CORE_SOURCES})
giga_ladder_wall(${GIGA_CORE_SOURCES})
target_link_libraries(giga_core PUBLIC EnTT::EnTT Threads::Threads)
target_compile_definitions(giga_core PUBLIC ENTT_NOEXCEPTION)
giga_target_flags(giga_core OFF)

# ---- Game layer library ---------------------------------------------------
# Gameplay macro-systems (NPC pool, event bus, inventory, mob table) layered on
# top of the game-agnostic core. Kept as its own lib so headless tests can link
# and exercise it without SDL/Vulkan, and so the engine core stays pure.
file(GLOB_RECURSE GIGA_GAME_SOURCES CONFIGURE_DEPENDS src/game/*.cpp)
# Аудио: DSP-слой платформы не знает, SDL-мост audio_system.cpp живёт в
# исполняемом файле — SDL не протекает в тесты.
file(GLOB GIGA_AUDIO_DSP CONFIGURE_DEPENDS
    src/audio/audio_mixer.cpp src/audio/basis_transcode.cpp src/audio/spatial_audio.cpp)
add_library(giga_audio STATIC ${GIGA_AUDIO_DSP})
giga_ladder_wall(${GIGA_AUDIO_DSP})
target_link_libraries(giga_audio PUBLIC giga_core)
giga_target_flags(giga_audio OFF)

add_library(giga_game STATIC ${GIGA_GAME_SOURCES})
giga_ladder_wall(${GIGA_GAME_SOURCES})
target_link_libraries(giga_game PUBLIC giga_core)
giga_target_flags(giga_game OFF)

# ---- Стена модулей этажей ([floors.md] §Module folders, CANON S10/S11) -----
# Папка src/game/floors/<имя>/ — модуль. Каждый её .cpp получает определение
# GIGA_FLOOR_SELF_<имя>, а манифест модуля без СВОЕГО определения или без
# GIGA_FLOOR_SEAM падает на #error. Так модуль не может включить чужой модуль,
# а общий код — заглянуть в модуль мимо шва регистрации. Шов — две строки ниже:
# floor_gen.cpp (таблицы диспетча) и floor_catalog.cpp (заявки номеров); тесты
# модулей получают тот же пропуск на своих таргетах. Новая папка подхватывается
# сама (GLOB с CONFIGURE_DEPENDS), а наличие стены в каждом заголовке модуля и
# отсутствие ручных #define GIGA_FLOOR_* сторожит ctest source_rules.
file(GLOB GIGA_FLOOR_MODULE_DIRS LIST_DIRECTORIES true CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/src/game/floors/*)
foreach(_floor_dir IN LISTS GIGA_FLOOR_MODULE_DIRS)
    if(IS_DIRECTORY "${_floor_dir}")
        get_filename_component(_floor_name "${_floor_dir}" NAME)
        file(GLOB_RECURSE _floor_srcs CONFIGURE_DEPENDS "${_floor_dir}/*.cpp")
        set_property(SOURCE ${_floor_srcs} APPEND PROPERTY
            COMPILE_DEFINITIONS "GIGA_FLOOR_SELF_${_floor_name}")
        # Предупреждение в модуле этажа — ошибка сборки на обеих платформах (этап 1 замыкания, владелец 2026-12-15)
        set_property(SOURCE ${_floor_srcs} APPEND PROPERTY
            COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/WX,-Werror>")
    endif()
endforeach()
# Тела модулей аномалий: предупреждение — ошибка сборки, как у модулей этажей.
file(GLOB_RECURSE GIGA_ANOMALY_MODULE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/src/game/anomalies/*.cpp)
if(GIGA_ANOMALY_MODULE_SOURCES)
    set_property(SOURCE ${GIGA_ANOMALY_MODULE_SOURCES} APPEND PROPERTY
        COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/WX,-Werror>")
endif()
# Шов — РОВНО эти два файла, и обе строки закреплены дословно в source_rules:
# расширить шов (дать ещё одному файлу общего кода видеть модули) — решение,
# которое видно в дифе гейта, а не тихая строка в CMake.
set(GIGA_FLOOR_SEAM_SOURCES src/game/floor_gen.cpp src/game/floor_catalog.cpp)
set_property(SOURCE ${GIGA_FLOOR_SEAM_SOURCES} APPEND PROPERTY COMPILE_DEFINITIONS GIGA_FLOOR_SEAM)

# ---- Shader compilation (GLSL -> SPIR-V) ----------------------------------
# Grid constants are PARSED OUT OF THE C++ HEADERS at configure time and handed
# to every glslc call as -D macros, so GLSL and C++ cannot disagree about the
# world's shape. Before 2026-08-18 the numbers were retyped as literals in the
# shaders and drifted exactly the way retyped numbers do: prop.frag divided by
# a hand-computed 76.8 where the C++ side passes 64 (markoaudit-systems.md
# §1.8), and shadow_march.glsl carried its own "lockstep" copy that nothing
# enforced. Rule 9 of tools/check_source_rules.cmake bans the literals from
# shaders/, so this block is the ONLY source. Parsing failures are FATAL on
# purpose: a silent default here would be a fifth copy of the number.
if(NOT GIGA_CORE_ONLY)
file(READ ${CMAKE_SOURCE_DIR}/src/world/types.h _giga_types_h)
if(NOT _giga_types_h MATCHES "kMacroDim = ([0-9]+)")
    message(FATAL_ERROR "cannot parse kMacroDim out of src/world/types.h — the "
        "declaration moved. Fix the regex here; do not hardcode the value.")
endif()
set(_giga_macro_dim ${CMAKE_MATCH_1})
if(NOT _giga_types_h MATCHES "kSubDim = ([0-9]+)")
    message(FATAL_ERROR "cannot parse kSubDim out of src/world/types.h.")
endif()
set(_giga_sub_dim ${CMAKE_MATCH_1})
if(NOT _giga_types_h MATCHES "kCellSize = ([0-9.]+)f")
    message(FATAL_ERROR "cannot parse kCellSize out of src/world/types.h.")
endif()
set(_giga_cell_size ${CMAKE_MATCH_1})
file(READ ${CMAKE_SOURCE_DIR}/src/render/gpu_light_grid.h _giga_lgrid_h)
if(NOT _giga_lgrid_h MATCHES "kGridDimX = ([0-9]+)")
    message(FATAL_ERROR "cannot parse kGridDimX out of src/render/gpu_light_grid.h.")
endif()
set(_giga_lgrid_dim ${CMAKE_MATCH_1})
if(NOT _giga_lgrid_h MATCHES "kGridDimY = ${_giga_lgrid_dim}" OR
   NOT _giga_lgrid_h MATCHES "kGridDimZ = ${_giga_lgrid_dim}")
    message(FATAL_ERROR "light grid is no longer cubic (gpu_light_grid.h "
        "kGridDimX/Y/Z differ) — volumetric_fog.glsl assumes one dimension; "
        "teach it three before changing this.")
endif()
if(NOT _giga_lgrid_h MATCHES "kGridCellMeters = ([0-9.]+)f")
    message(FATAL_ERROR "cannot parse kGridCellMeters out of src/render/gpu_light_grid.h.")
endif()
set(_giga_lgrid_cell ${CMAKE_MATCH_1})
# Байты клетки светосетки — КОРНЕВАЯ константа раскладки LightGridCell
# (решение владельца: 256 Б = счётчик + 63 id, light-visibility-bake.md).
# Шейдеры выводят число слотов сами: GIGA_LIGHT_CELL_BYTES / 4 - 1.
if(NOT _giga_lgrid_h MATCHES "kGridCellBytes = ([0-9]+)")
    message(FATAL_ERROR "cannot parse kGridCellBytes out of src/render/gpu_light_grid.h.")
endif()
set(_giga_lgrid_cell_bytes ${CMAKE_MATCH_1})
# (Кластерный регион таблицы удалён 2026-08-23 вместе с самим механизмом:
# он не работал ни кадра — биннинг выбрасывал все ссылки, — и рвал свет
# прямоугольниками по клеткам светосетки. Дефайн шейдеру больше не нужен.)
# Бит дилатации в id запечённого списка (находка №1 аудита 2026-08-23):
# CPU-константа живёт в light_vis_bake.h, шейдер получает тот же бит дефайном.
file(READ ${CMAKE_SOURCE_DIR}/src/game/light_vis_bake.h _giga_lvis_h)
if(NOT _giga_lvis_h MATCHES "kLampDilatedBit = (0x[0-9A-Fa-f]+)u")
    message(FATAL_ERROR "cannot parse kLampDilatedBit out of src/game/light_vis_bake.h.")
endif()
set(_giga_lamp_dilated_bit ${CMAKE_MATCH_1})
# Гибрид света: топ-K полнорезных маршей пикселя, хвост — полурезный полупасс
# (gpu_light_grid.h kFullResLights, решение владельца 2026-08-24).
if(NOT _giga_lgrid_h MATCHES "kFullResLights = ([0-9]+)")
    message(FATAL_ERROR "cannot parse kFullResLights out of src/render/gpu_light_grid.h.")
endif()
set(_giga_fullres_k ${CMAKE_MATCH_1})
# Капы петли мир-автомата — из gpu_medium_pass.h тем же законом (аудит
# 2026-08-25, К1-12: medium_sim.comp перепечатывал числа с комментарием
# «зеркало» — синхронность держалась верой; прецедент дрейфа — prop.frag
# 76.8 против 64). kLiveCap/GIGA_MEDIUM_LIST_CAP УМЕРЛИ уборкой
# «Автомат-2» (кап списка невозможен по построению — однодневка на 2М).
file(READ ${CMAKE_SOURCE_DIR}/src/render/gpu_medium_pass.h _giga_medium_h)
if(NOT _giga_medium_h MATCHES "kRbSlotCap = ([0-9]+)")
    message(FATAL_ERROR "cannot parse kRbSlotCap out of src/render/gpu_medium_pass.h.")
endif()
set(_giga_medium_rb_slots ${CMAKE_MATCH_1})
if(NOT _giga_medium_h MATCHES "kRbSumCap = ([0-9]+)u")
    message(FATAL_ERROR "cannot parse kRbSumCap out of src/render/gpu_medium_pass.h.")
endif()
set(_giga_medium_rb_sums ${CMAKE_MATCH_1})
# Порог сна тем же законом (инкр. 3 «Автомат-2»: прежде жил ДВУМЯ
# независимыми литералами 16 в хедере и шейдере — разъехались бы молча).
if(NOT _giga_medium_h MATCHES "kSleepSubsteps = ([0-9]+)u")
    message(FATAL_ERROR "cannot parse kSleepSubsteps out of src/render/gpu_medium_pass.h.")
endif()
set(_giga_medium_sleep ${CMAKE_MATCH_1})
file(READ ${CMAKE_SOURCE_DIR}/src/core/colour.h _giga_colour_h)
if(NOT _giga_colour_h MATCHES "kDisplayGamma = ([0-9.]+)f")
    message(FATAL_ERROR "cannot parse kDisplayGamma out of src/core/colour.h.")
endif()
set(_giga_gamma ${CMAKE_MATCH_1})
file(READ ${CMAKE_SOURCE_DIR}/src/game/flicker.h _giga_flicker_h)
if(NOT _giga_flicker_h MATCHES "Crt += ([0-9]+)")
    message(FATAL_ERROR "cannot parse FlickerProfile::Crt out of src/game/flicker.h.")
endif()
set(_giga_flicker_crt ${CMAKE_MATCH_1})
set(_giga_shader_defs
    -DGIGA_GAMMA=${_giga_gamma}
    -DGIGA_MEDIUM_RB_SLOTS=${_giga_medium_rb_slots}
    -DGIGA_MEDIUM_RB_SUMS=${_giga_medium_rb_sums}u
    -DGIGA_MEDIUM_SLEEP=${_giga_medium_sleep}u
    -DGIGA_MACRO_DIM=${_giga_macro_dim}
    -DGIGA_SUB_DIM=${_giga_sub_dim}
    -DGIGA_CELL_SIZE=${_giga_cell_size}
    -DGIGA_LIGHT_GRID_DIM=${_giga_lgrid_dim}
    -DGIGA_LIGHT_GRID_CELL=${_giga_lgrid_cell}
    -DGIGA_LIGHT_CELL_BYTES=${_giga_lgrid_cell_bytes}
    -DGIGA_LAMP_DILATED_BIT=${_giga_lamp_dilated_bit}u
    -DGIGA_LIGHT_FULLRES_K=${_giga_fullres_k}u
    -DGIGA_FLICKER_CRT=${_giga_flicker_crt}u)
# Editing ANY header parsed above must re-run configure, or the -D values go
# stale while the build stays green.
#
# ПЯТЬ ХЕДЕРОВ, НЕ ДВА (пятый — гамма цвета, src/core/colour.h). Список отставал от собственных парсеров: выше
# вычитываются ещё `kLampDilatedBit` из game/light_vis_bake.h и
# `kRbSlotCap`/`kSleepSubsteps` из render/gpu_medium_pass.h, а здесь их не
# было. Отсюда расхождение ровно того рода, против которого весь блок и
# написан, только тише: правка `kSleepSubsteps = 16u` на `32u` пересобирает
# C++ (ninja видит зависимость по хедеру), но НЕ переконфигурирует cmake —
# `-DGIGA_MEDIUM_SLEEP` остаётся прежним, `.spv` не перекомпилируются, и
# CPU считает 32 подтика сна там, где GPU считает 16. Молчит не код, а
# система сборки.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/src/world/types.h
    ${CMAKE_SOURCE_DIR}/src/render/gpu_light_grid.h
    ${CMAKE_SOURCE_DIR}/src/render/gpu_medium_pass.h
    ${CMAKE_SOURCE_DIR}/src/game/light_vis_bake.h
    ${CMAKE_SOURCE_DIR}/src/core/colour.h
    ${CMAKE_SOURCE_DIR}/src/game/flicker.h)
set(_giga_spv_dir ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${_giga_spv_dir})
set(_giga_spv_files "")
# Non-stage GLSL that a shader #includes. glslc resolves these relative to the
# including file, but CMake cannot see through a #include, so they must be listed as
# explicit DEPENDS: edit an include without this and ninja reports "no work to do",
# leaves the stale .spv in place, and the change looks like it did nothing. Kept an
# explicit list rather than a GLOB — a stray .glsl should not silently start forcing
# every shader to recompile.
set(_giga_glsl_includes ${CMAKE_SOURCE_DIR}/shaders/material_surface.glsl ${CMAKE_SOURCE_DIR}/shaders/material_look.glsl ${CMAKE_SOURCE_DIR}/shaders/surface_lib.glsl ${CMAKE_SOURCE_DIR}/shaders/volumetric_fog.glsl ${CMAKE_SOURCE_DIR}/shaders/flicker.glsl ${CMAKE_SOURCE_DIR}/shaders/shadow_march.glsl ${CMAKE_SOURCE_DIR}/shaders/eye_medium.glsl ${CMAKE_SOURCE_DIR}/shaders/body_look.glsl ${CMAKE_SOURCE_DIR}/shaders/look_palette.glsl)
foreach(_sh prop.vert prop.frag raymarch.vert raymarch.frag wire.vert wire.frag particle.vert particle.frag cloth.vert cloth.frag shard.vert shard.frag post_pass.vert post_pass.frag)
    # raymarch.frag — потребитель полурезного света (сэмплит полупасс вместо
    # собственного surface_light); производитель — raymarch_light ниже.
    set(_giga_sh_extra "")
    if(_sh STREQUAL "raymarch.frag")
        set(_giga_sh_extra -DGIGA_LIGHT_SAMPLED)
    endif()
    add_custom_command(
        OUTPUT ${_giga_spv_dir}/${_sh}.spv
        COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O ${_giga_sh_extra} ${_giga_shader_defs}
            ${CMAKE_SOURCE_DIR}/shaders/${_sh}
            -o ${_giga_spv_dir}/${_sh}.spv
        DEPENDS ${CMAKE_SOURCE_DIR}/shaders/${_sh} ${_giga_glsl_includes}
        COMMENT "glslc ${_sh}")
    list(APPEND _giga_spv_files ${_giga_spv_dir}/${_sh}.spv)
endforeach()

# ПОЛУРЕЗНЫЙ СВЕТОВОЙ ПОЛУПАСС (ddalight.md, решение владельца 2026-08-24
# после опровержения квад-теней): третий модуль raymarch.frag — производитель
# света на полразрешения (свой первичный DDA + surface_light со всеми
# теневыми лучами), фрагментов вчетверо меньше при любом разрешении рендера.
add_custom_command(
    OUTPUT ${_giga_spv_dir}/raymarch_light.frag.spv
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O -DGIGA_LIGHT_HALF ${_giga_shader_defs}
        ${CMAKE_SOURCE_DIR}/shaders/raymarch.frag
        -o ${_giga_spv_dir}/raymarch_light.frag.spv
    DEPENDS ${CMAKE_SOURCE_DIR}/shaders/raymarch.frag ${_giga_glsl_includes}
    COMMENT "glslc raymarch.frag -DGIGA_LIGHT_HALF -> raymarch_light.frag.spv")
list(APPEND _giga_spv_files ${_giga_spv_dir}/raymarch_light.frag.spv)

# GPU compute volumetric light grid shader.
add_custom_command(
    OUTPUT ${_giga_spv_dir}/light_grid.comp.spv
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O --target-env=vulkan1.0 ${_giga_shader_defs}
        ${CMAKE_SOURCE_DIR}/shaders/light_grid.comp
        -o ${_giga_spv_dir}/light_grid.comp.spv
    DEPENDS ${CMAKE_SOURCE_DIR}/shaders/light_grid.comp
    COMMENT "glslc light_grid.comp -> light_grid.comp.spv")
list(APPEND _giga_spv_files ${_giga_spv_dir}/light_grid.comp.spv)

# gas_sim.comp УМЕР (инкремент 4, S16.6: хардкод каналов газа запрещён) —
# газ теперь материя мира-автомата, строка toxic_gas в materials.csv.

# МИР-АВТОМАТ (CANON S16): Margolus-правило движения материи прямо в
# каноническом pagePool зеркала ([gpu_medium_pass.h]). Включает таблицы
# материалов — material_surface.glsl в DEPENDS, как у растровых шейдеров.
add_custom_command(
    OUTPUT ${_giga_spv_dir}/medium_sim.comp.spv
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O --target-env=vulkan1.0 ${_giga_shader_defs}
        ${CMAKE_SOURCE_DIR}/shaders/medium_sim.comp
        -o ${_giga_spv_dir}/medium_sim.comp.spv
    DEPENDS ${CMAKE_SOURCE_DIR}/shaders/medium_sim.comp
        ${CMAKE_SOURCE_DIR}/shaders/material_surface.glsl
    COMMENT "glslc medium_sim.comp -> medium_sim.comp.spv")
list(APPEND _giga_spv_files ${_giga_spv_dir}/medium_sim.comp.spv)

# СТЕНД инкремента 0 эпика «Автомат-2» (markoaudit/plans/medium-bitmask.md):
# замер плотного гейта по битсету активности, потребитель — только
# medium_test (боевой пайплайн не трогает).
add_custom_command(
    OUTPUT ${_giga_spv_dir}/bitmask_stand.comp.spv
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O --target-env=vulkan1.0 ${_giga_shader_defs}
        ${CMAKE_SOURCE_DIR}/shaders/bitmask_stand.comp
        -o ${_giga_spv_dir}/bitmask_stand.comp.spv
    DEPENDS ${CMAKE_SOURCE_DIR}/shaders/bitmask_stand.comp
    COMMENT "glslc bitmask_stand.comp -> bitmask_stand.comp.spv")
list(APPEND _giga_spv_files ${_giga_spv_dir}/bitmask_stand.comp.spv)

# GPU verlet for antourage: wires AND cloth, one shader (chain = lattice, H=1).
add_custom_command(
    OUTPUT ${_giga_spv_dir}/verlet_sim.comp.spv
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O --target-env=vulkan1.0 ${_giga_shader_defs}
        ${CMAKE_SOURCE_DIR}/shaders/verlet_sim.comp
        -o ${_giga_spv_dir}/verlet_sim.comp.spv
    DEPENDS ${CMAKE_SOURCE_DIR}/shaders/verlet_sim.comp
    COMMENT "glslc verlet_sim.comp -> verlet_sim.comp.spv")
list(APPEND _giga_spv_files ${_giga_spv_dir}/verlet_sim.comp.spv)

# particle_sim.comp МЁРТВ (2026-09-01): частицы — третий банк verlet_sim.comp.

# GPU compute prop frustum culling shader.
add_custom_command(
    OUTPUT ${_giga_spv_dir}/cull.comp.spv
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O --target-env=vulkan1.0 ${_giga_shader_defs}
        ${CMAKE_SOURCE_DIR}/shaders/cull.comp
        -o ${_giga_spv_dir}/cull.comp.spv
    DEPENDS ${CMAKE_SOURCE_DIR}/shaders/cull.comp ${CMAKE_SOURCE_DIR}/shaders/surface_lib.glsl
    COMMENT "glslc cull.comp -> cull.comp.spv")
list(APPEND _giga_spv_files ${_giga_spv_dir}/cull.comp.spv)

# Текстурный вариант (-DGIGA_ALBEDO_ARRAY) — отдельный SPIR-V: он статически берёт массивы сэмплеров, процедурный объявлять их не должен.
add_custom_command(
    OUTPUT ${_giga_spv_dir}/raymarch_tex.frag.spv
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O -DGIGA_ALBEDO_ARRAY -DGIGA_LIGHT_SAMPLED
        ${_giga_shader_defs}
        ${CMAKE_SOURCE_DIR}/shaders/raymarch.frag
        -o ${_giga_spv_dir}/raymarch_tex.frag.spv
    DEPENDS ${CMAKE_SOURCE_DIR}/shaders/raymarch.frag ${_giga_glsl_includes}
    COMMENT "glslc raymarch.frag -DGIGA_ALBEDO_ARRAY -> raymarch_tex.frag.spv")
list(APPEND _giga_spv_files ${_giga_spv_dir}/raymarch_tex.frag.spv)

add_custom_command(
    OUTPUT ${_giga_spv_dir}/prop_tex.frag.spv
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O -DGIGA_ALBEDO_ARRAY -DGIGA_TEX_SET=0
        ${_giga_shader_defs}
        ${CMAKE_SOURCE_DIR}/shaders/prop.frag
        -o ${_giga_spv_dir}/prop_tex.frag.spv
    DEPENDS ${CMAKE_SOURCE_DIR}/shaders/prop.frag ${_giga_glsl_includes}
    COMMENT "glslc prop.frag -DGIGA_ALBEDO_ARRAY -DGIGA_TEX_SET=0 -> prop_tex.frag.spv")
list(APPEND _giga_spv_files ${_giga_spv_dir}/prop_tex.frag.spv)


add_custom_target(giga_shaders DEPENDS ${_giga_spv_files})

# ---- Rendering + app shell ------------------------------------------------
# GLOB_RECURSE, matching giga_core/giga_game. A plain file(GLOB) silently drops
# any .cpp added in a subdirectory, and the symptom is a link error far from the
# cause.
file(GLOB_RECURSE GIGA_RENDER_SOURCES CONFIGURE_DEPENDS src/render/*.cpp)
file(GLOB_RECURSE GIGA_APP_SOURCES CONFIGURE_DEPENDS
    src/app/*.cpp src/input/*.cpp src/audio/audio_system.cpp)

# Dear ImGui is third-party: its own target with default warnings, so our
# zero-warning policy applies to *our* code only and never has to be relaxed
# to accommodate vendored sources.
add_library(giga_imgui STATIC ${IMGUI_SOURCES})
target_include_directories(giga_imgui PUBLIC
    ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(giga_imgui PUBLIC SDL3::SDL3 Vulkan::Vulkan)

add_executable(gigahrush2 ${GIGA_APP_SOURCES} ${GIGA_RENDER_SOURCES})
add_dependencies(gigahrush2 giga_shaders)
giga_ladder_wall(${GIGA_APP_SOURCES} ${GIGA_RENDER_SOURCES})
target_compile_definitions(gigahrush2 PRIVATE
    GIGA_SHADER_DIR="${_giga_spv_dir}")
# ktx is linked to the EXE and deliberately not to giga_render or giga_game: the texture
# loader lives in src/render, which is already the only layer allowed to see Vulkan, and
# giga_core/giga_game must stay free of platform and third-party headers (AGENTS.md). Also
# note the target name is lowercase `ktx`, not a KTX:: namespaced alias — KTX-Software
# exports it unnamespaced when built as a subproject.
# giga_core приезжает транзитивно из giga_game (PUBLIC) — явный повтор
# давал ld-варнинг «ignoring duplicate libraries» каждым линком.
target_link_libraries(gigahrush2 PRIVATE giga_game giga_audio giga_imgui
    SDL3::SDL3 Vulkan::Vulkan ktx)
target_include_directories(gigahrush2 PRIVATE ${ktx_SOURCE_DIR}/include)
# RTTI is permitted in the app shell (ON) — only the core/game libs forbid it.
giga_target_flags(gigahrush2 ON)

# Windows needs the runtime DLLs (SDL3.dll) beside the executable.
if(WIN32)
    add_custom_command(TARGET gigahrush2 POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:gigahrush2> $<TARGET_FILE_DIR:gigahrush2>
        COMMAND_EXPAND_LISTS
        COMMENT "Staging runtime DLLs next to gigahrush2")
endif()

# ---- Packaging, install layout, WIN32 subsystem, CPack & B6 CPUID guard ----
include(cmake/GigaPackaging.cmake)
endif()

# ---- Tests ----------------------------------------------------------------
# enable_testing() СТОИТ СНАРУЖИ `if(GIGA_BUILD_TESTS)` — и это не стиль, а
# гейт. Когда он стоял внутри, выключение тестов приводило к тому, что CMake
# переставал ПИСАТЬ build/CTestTestfile.cmake, но и не УДАЛЯЛ старый: файл
# переживал переконфигурацию, ctest находил его и запускал бинарники прошлой
# сборки. Замерено 2026-09-23 в рабочем дереве владельца: `GIGA_BUILD_TESTS`
# стоял OFF, `grep -c game_test build/Makefile` = 0 (сборка не производила ни
# одной тестовой цели и молчала), а ctest печатал зелёные 8/8 на бинарниках от
# 13-15 сентября. Это ровно «зелёная сюита на устаревших бинарниках» — класс
# дефекта, которым соседний проект закрыл целую сессию (problems.md §22).
# Снаружи `if` CMake перезаписывает CTestTestfile.cmake БЕЗ тестов, и ctest
# честно отвечает «No tests were found» вместо зелёного вранья.
enable_testing()

if(GIGA_BUILD_TESTS)
    # Пин — число исполненных CHECK, а не код возврата: иначе молча выпавшая проверка не видна.
    if(NOT GIGA_CORE_ONLY)
    add_executable(world_test tests/world_test.cpp src/render/prop_pass.cpp src/render/prop_mesh.cpp src/render/mesh_pack_data.cpp src/render/vk_buffer.cpp src/render/mem_tally.cpp src/render/vk_common.cpp)
    target_link_libraries(world_test PRIVATE giga_core Vulkan::Vulkan)



    giga_target_flags(world_test OFF)
    add_test(NAME world_test COMMAND world_test)

    # Мир-автомат (S16): headless GPU-прогон. CANON S16.3 — headless значит
    # «без окна», НЕ «без GPU»: автомат обязан гоняться Vulkan compute без
    # свапчейна прямо в ctest, машина без GPU-устройства — НЕ зелёное дерево
    # (решение владельца 2026-08-21). Линкует нужные render-исходники напрямую
    # по прецеденту world_test выше (src/render — не библиотека, и заводить её
    # ради одного теста — вторая система). SDL3 нужен vk_device.cpp как
    # заголовок (ensure_moltenvk_icd/SDL_setenv), окно не создаётся.
    add_executable(medium_test tests/medium_test.cpp
        src/render/vk_device.cpp src/render/vk_buffer.cpp src/render/mem_tally.cpp
        src/render/vk_common.cpp src/render/voxel_mirror.cpp
        src/render/gpu_medium_pass.cpp)
    target_link_libraries(medium_test PRIVATE giga_core SDL3::SDL3
        Vulkan::Vulkan)
    # Автомат (инкремент 2) гоняется в ctest настоящим SPIR-V — тем же, что
    # играет: тест видит каталог шейдеров сборки и ждёт их компиляции.
    target_compile_definitions(medium_test PRIVATE
        GIGA_SHADER_DIR="${_giga_spv_dir}")
    add_dependencies(medium_test giga_shaders)
    giga_target_flags(medium_test OFF)
    add_test(NAME medium_test COMMAND medium_test)
    set_tests_properties(medium_test PROPERTIES
        PASS_REGULAR_EXPRESSION "4343/4343 checks passed")

    # GPU-верле антуража — headless-прогон НАСТОЯЩЕГО verlet_sim.comp.spv
    # (verlet-merge.md инкремент 1, 2026-08-31). До него план честно писал
    # «ctest не исполняет ни одной строки GLSL этого сима»; теперь подвес,
    # посадка на маску, изотропия вектором, ткань, детерминизм и толкатели
    # гоняются тем же законом, что medium_test: без окна, без свапчейна,
    # compute-only VerletPass (renderPass = null). Без GPU — НЕ зелёное дерево.
    add_executable(verlet_test tests/verlet_test.cpp
        src/render/vk_device.cpp src/render/vk_buffer.cpp src/render/mem_tally.cpp
        src/render/vk_common.cpp src/render/voxel_mirror.cpp
        src/render/verlet_pass.cpp)
    target_link_libraries(verlet_test PRIVATE giga_core SDL3::SDL3
        Vulkan::Vulkan)
    target_compile_definitions(verlet_test PRIVATE
        GIGA_SHADER_DIR="${_giga_spv_dir}")
    add_dependencies(verlet_test giga_shaders)
    giga_target_flags(verlet_test OFF)
    add_test(NAME verlet_test COMMAND verlet_test)
    set_tests_properties(verlet_test PROPERTIES
        PASS_REGULAR_EXPRESSION "100/100 checks passed")
    set_tests_properties(world_test PROPERTIES
        PASS_REGULAR_EXPRESSION "16238/16238 checks passed"
    )
    # Пин запекается при конфигурации: после его правки — cmake -S . -B build, иначе ctest судит старым.
    endif()
    add_executable(game_test tests/game_test.cpp
        src/app/bloknet_proc.cpp src/app/bloknet_grammar_table.cpp)
    target_link_libraries(game_test PRIVATE giga_game)
    # Пропуск через стену модулей этажей: тесты модулей зовут их функции.
    target_compile_definitions(game_test PRIVATE GIGA_FLOOR_SEAM)
    giga_target_flags(game_test OFF)
    add_test(NAME game_test COMMAND game_test)
    set_tests_properties(game_test PROPERTIES
        PASS_REGULAR_EXPRESSION "game_test: 56466 checks, 0 failures")




    # Text gate for the AGENTS.md rules that no compiler enforces on every host.
    # The load-bearing one is no-exceptions: MSVC's STL is unsupported under
    # _HAS_EXCEPTIONS=0, so Windows compiles /EHsc and a `throw` would fail only
    # the macOS build — the defect would ship to the other host. This makes both
    # hosts reject it. Also covers no-RTTI, the GLM/Eigen ban, and the layering
    # invariant that giga_core and giga_game never include SDL/Vulkan/ImGui.
    # Rationale, known limits and the `giga-check: allow` escape hatch live in
    # tools/check_source_rules.cmake. Needs no build, so it is cheap and runs first.
    #
    # Pinned to its last printed line instead of its exit code — the count as a FLOOR,
    # not an exact count, and that difference is deliberate rather than lazy.
    # `files_scanned=N` is the final statement of the script and is reached only after
    # the zero-violations verdict, so matching it proves the run completed AND found
    # nothing: any violation raises FATAL_ERROR and the line is never printed. The
    # three-digit class then puts a floor of 100 under the scanned set, which upgrades
    # the script's own `EQUAL 0` guard — a broken glob that silently scans four files is
    # green today and red here. OBSERVED 2026-07-29: `files_scanned=167`.
    #
    # The count ALONE was the whole pin until 2026-08-12, and Docs/specs/05 §2.1 was
    # right to call that a gate you cannot fail: it asserted that the script ran, never
    # that it found nothing. Swap the FATAL_ERROR for a WARNING and every rule in the
    # file goes dark while ctest stays green, because a three-digit count still prints.
    # So the verdict token is now pinned beside the count. It is one regex and not two
    # because CTest ORs a list of PASS_REGULAR_EXPRESSIONs — two entries would mean
    # "either", i.e. strictly weaker than what is here; hence the script emits both
    # tokens on one line so a single regex can demand both.
    #
    # This does NOT make the pin sufficient on its own, and the honest limit belongs
    # here rather than in a commit message: the pin still cannot tell a rule that found
    # nothing from a rule that inspects nothing (§2.2's `://` truncation is exactly
    # that, and stays a known false negative). Reverse-polarity mutation is what proves
    # the gate bites, and it is run by hand.
    #
    # Running it is not a formality — it is what exposed, on 2026-08-12, that the whole
    # script had been reading only the first line or two of every file since it was
    # written. A `throw` planted at the TOP of src/sim/physics.cpp was caught; the same
    # `throw` at line 3, 20, 40, or appended at EOF was not, in three different files.
    # Cause and repair are documented at length in tools/check_source_rules.cmake
    # (CMake stops splitting a list at the first `[`). AFTER the repair, measured the
    # same day: wrap.h:40 and physics.cpp:302 both reported, at the exact line, and the
    # clean tree gives GIGA_SOURCE_RULES=PASS files_scanned=245 in ~12 s.
    #
    # So: re-run the mutation whenever this script is edited, and plant it in the
    # MIDDLE of a file, never at the top. A gate that has never failed is
    # indistinguishable from a gate that does not work, and this one was the latter for
    # its entire life while printing a three-digit file count every run.
    #
    # An exact count would be WRONG here, unlike game_test. src/ is GLOB_RECURSE with
    # CONFIGURE_DEPENDS, so every new .cpp in the engine moves this number for reasons
    # that have nothing to do with source rules, and the only available fix would be to
    # retype the number — training precisely the reflex the audit_findings comment above
    # warns against, on a test where the drift is meaningless. The work an exact count
    # would do is already done, and done better, inside the script: the guard that
    # cross-checks every C++-shaped file under src/ and tests/ against the scanned set
    # names the file that went blind instead of just reporting that a total moved.
    add_test(NAME source_rules
        COMMAND ${CMAKE_COMMAND} -DGIGA_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_source_rules.cmake)
    set_tests_properties(source_rules PROPERTIES
        PASS_REGULAR_EXPRESSION "GIGA_SOURCE_RULES=PASS files_scanned=[0-9][0-9][0-9]")

    # A system that exists and nothing calls. Text gate, no compiler, same shape as
    # source_rules above — and lifted, with two holes closed, from the one commit of
    # marko1olo's 39 that survived review (2026-08-13; the other 38 are recorded in
    # problems.md §51-53 and the branch is kept at tag marko1olo-main-2026-08-13).
    #
    # `entry_points=` is pinned as a RANGE and not an exact count, for the reason
    # source_rules gives above: src/ is GLOB_RECURSE, so an exact number would be a
    # merge conflict on every new `*_step` and would train the reflex of retyping it.
    # What the pin has to catch is the gate going blind — a scan that finds ZERO entry
    # points would still print PASS, and two digits is what forbids that.
    add_test(NAME wired
        COMMAND ${CMAKE_COMMAND} -DGIGA_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_wired.cmake)
    # deferred пинится точно: иначе новая отложка «подключать не надо» проходит зелёной.
    set_tests_properties(wired PROPERTIES
        PASS_REGULAR_EXPRESSION
        "GIGA_WIRED=PASS entry_points=[0-9][0-9] deferred=0 stale_rows=0")

    # Закоммиченная таблица обязана совпадать со своим генератором. Третий
    # текстовый гейт той же формы — компилятора не требует, живёт на голом
    # раннере рядом с source_rules. Разбор дефекта, ради которого он написан
    # (item_table.cpp и prop_table.cpp отставали от verbs.csv 26 дней при
    # зелёном дереве), и причина, по которой у гейта НЕТ спеки входов — в шапке
    # tools/check_tables_fresh.cmake.
    #
    # Оба числа в PASS пиним ДИАПАЗОНОМ, по той же причине, что у source_rules и
    # wired: точное число стало бы конфликтом слияния на каждый новый генератор
    # и приучило бы его перепечатывать. Ловить пин обязан ослепший глоб —
    # прогон, нашедший ноль генераторов или ноль файлов, иначе напечатал бы
    # PASS. Внутренние сторожи (generators LESS 15, compared LESS 300) ловят то
    # же самое строже и называют, ЧТО ослепло.
    # Регистрируется БЕЗУСЛОВНО. Если питона нет, GIGA_PYTHON приедет пустым и
    # гейт упадёт со внятной строкой — см. комментарий у find_package выше.
    add_test(NAME tables_fresh
        COMMAND ${CMAKE_COMMAND} -DGIGA_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -DGIGA_PYTHON=${Python3_EXECUTABLE}
                -DGIGA_TMP=${CMAKE_CURRENT_BINARY_DIR}/tables_fresh_tmp
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_tables_fresh.cmake)
    set_tests_properties(tables_fresh PROPERTIES
        PASS_REGULAR_EXPRESSION
        "GIGA_TABLES_FRESH=PASS generators=[0-9][0-9] files_compared=[0-9][0-9][0-9]")

    # Столбец CSV без читателя — числом, а не догадкой. ЧЕТВЁРТЫЙ текстовый гейт
    # той же формы, и последний недостающий: tables_fresh стережёт, что таблица
    # соответствует своей CSV, а этот — что у столбца CSV есть кому её ЧИТАТЬ.
    # Разбор (spec 17 §2.3 врал в семи местах из четырнадцати, семь столбцов
    # monster_traits.csv стали write-only сносом 2026-09-30) — в шапке
    # tools/check_csv_columns.cmake.
    #
    # ЗДЕСЬ ЧИСЛА ПИНЯТСЯ ТОЧНО, в отличие от трёх гейтов выше, и разница
    # обоснована, а не случайна. У source_rules/wired/tables_fresh население —
    # GLOB по src/, поэтому точное число было бы конфликтом слияния на каждый
    # новый .cpp и приучило бы его перепечатывать. Здесь население — столбцы двух
    # CSV: они не плодятся от нового кода, меняются редко и каждое изменение
    # ОСМЫСЛЕННО. Поэтому:
    #   * dead= выросло       — в CSV завели столбец под систему, которой нет;
    #   * dead= упало         — столбец подключили, и пин обязан упасть ТЕМ ЖЕ
    #                           коммитом (храповик: иначе ctest красный);
    #   * writeonly= выросло  — читателя снесли, данные стали мёртвым грузом;
    #   * writeonly= упало    — колонку оживили.
    # Каждый из четырёх случаев — решение, которое обязано быть видно в дифе.
    # НАБЛЮДЁННЫЙ ПРОГОН 2026-10-12: covered=2/17 columns=62 live=38 gen=5
    # writeonly=7 dead=12.
    #
    # `covered=2/17` пинится тоже, и это главное число строки: оно говорит, что
    # гейт смотрит ДВА файла данных из семнадцати. PASS здесь НЕ означает «все
    # столбцы проекта проверены» — граница названа числом, чтобы её нельзя было
    # прочитать как отсутствие границы.
    #
    # ЗНАМЕНАТЕЛЬ 18 → 17 (2026-10-12): `data/sounds.csv` снесён вместе с
    # сэмплным путём звука — композитора нет, демо выходит без звука (решение
    # владельца), а файл был 14 байт: одна шапка и ноль строк. Это ровно тот
    # случай, под который заведён храповик покрытия: удаление файла данных
    # обязано быть видно в дифе ОДНОЙ правкой числа, а не тихо. Проверено
    # мутацией в обе полярности в тот же день: снять строку из
    # GIGA_CSV_UNCOVERED, не удалив файл → «НОВЫЙ CSV»; удалить файл, оставив
    # строку → «ФАНТОМ CSV». Числа столбцов не поехали, и это не совпадение:
    # файл был НЕПОКРЫТЫМ, его столбцы в GIGA_CSV_COLUMNS не объявлялись.
    add_test(NAME csv_columns
        COMMAND ${CMAKE_COMMAND} -DGIGA_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_csv_columns.cmake)
    set_tests_properties(csv_columns PROPERTIES
        PASS_REGULAR_EXPRESSION
        "GIGA_CSV_COLUMNS=PASS covered=34/49 columns=317 live=251 gen=52 writeonly=6 dead=8")

    # ПОЛНОТА КОНТУРА СТРОКИ МИРА. Разделение труда: ЗАКОН формы типа судит
    # компилятор (`GIGA_ROW@src/core/row_law.h` — vector/string/map/unique_ptr/
    # virtual внутри строки мира НЕ СОБИРАЮТСЯ, замерено мутацией), а этот гейт
    # закрывает единственную дыру стены — новый тип можно завести, просто не
    # позвав макрос.
    #
    # Оба числа в PASS пинятся ТОЧНО, и это законно: население не растёт от
    # кода само — заголовки-строки перечислены в самом приборе положительным
    # списком, и новая строка там есть запись решения владельца. Пин в обе
    # стороны: завели строку мира без контура — красный; снесли структуру и
    # оставили контур-сироту — тоже красный.
    add_test(NAME row_law
        COMMAND ${CMAKE_COMMAND} -DGIGA_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_row_law.cmake)
    set_tests_properties(row_law PROPERTIES
        PASS_REGULAR_EXPRESSION "GIGA_ROW_LAW=PASS structs=41 contours=42")

    # ЛЕСТНИЦА — закон зависимости (CANON S33, владелец 2026-12-01): ациклический
    # граф ступеней, нижняя о верхней не знает. Текстовый гейт той же формы, что
    # source_rules: стена каталогов (пин 0), ступени внутри src/game по манифесту
    # tools/ladder_rungs.txt, члены циклов и состояние фракций снизу — тающей
    # ведомостью tools/ladder_ledger.txt (ключ — пара «файл цель», не сумма).
    # Пин: `wall=0` точно — стена; долг (`up`, `cycle`, `faction`) пинит сама
    # ведомость построчно, поэтому здесь он диапазоном — регексп сторожит лишь
    # то, что прибор не ослеп (файлов трёхзначно, модулей двузначно и больше).
    # Доска ядра (правило board): линкер мерится по объектным файлам этой сборки через nm;
    # у MSVC объектов .o и nm нет — там судятся только писатели, и пин это допускает.
    if(MSVC OR GIGA_CORE_ONLY)
        set(_giga_board_build "")
        set(_giga_board_pin "board=off writers=[0-9]+/[0-9]+")
    else()
        set(_giga_board_build "-DGIGA_BUILD=${CMAKE_CURRENT_BINARY_DIR}")
        set(_giga_board_pin "board=on link_up=0 link_cycles=0 doors=[0-9]+/[0-9]+ test_doors=[0-9]+/[0-9]+ orphan_doors=[0-9]+/[0-9]+ writers=[0-9]+/[0-9]+")
    endif()
    add_test(NAME ladder
        COMMAND ${CMAKE_COMMAND} -DGIGA_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -DGIGA_PYTHON=${Python3_EXECUTABLE} ${_giga_board_build}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_ladder.cmake)
    set_tests_properties(ladder PROPERTIES
        PASS_REGULAR_EXPRESSION
        "GIGA_LADDER=PASS files=[0-9][0-9][0-9]+ modules=[0-9][0-9]+ wall=0 up=[0-9]+ cycle=[0-9]+ faction=[0-9]+ hcycle=0 scycle=0 ${_giga_board_pin}")

    # ГРАФ СТУПЕНЕЙ — вторая дверь S33: род `cycle` выше судит циклы модулей,
    # эта — сам граф ступеней, машиночитаемый блок `ladder-acyclic` в
    # markoaudit/plans/ladder.md. Прибор — python3, стандартная библиотека;
    # вызов в CI (.github/workflows/source-rules.yml) совпадает дословно, чтобы
    # локальный прогон и CI-определение не разъехались.
    add_test(NAME ladder_acyclic
        COMMAND ${Python3_EXECUTABLE} tools/check_ladder_acyclic.py
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
    set_tests_properties(ladder_acyclic PROPERTIES
        PASS_REGULAR_EXPRESSION "GIGA_LADDER_ACYCLIC=PASS rungs=[0-9]+ edges=[0-9]+")

    # Класс каждого файла, отпечатки запертых файлов ядра и шапок таблиц, потолки против HEAD.
    # Числа пинятся диапазоном: точный счёт краснел бы на каждом новом файле и замке;
    # регексп сторожит, что прибор не ослеп (файлов сотни, замков не ноль, git на месте).
    add_test(NAME core_lock
        COMMAND ${CMAKE_COMMAND} -DGIGA_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_core_lock.cmake)
    set_tests_properties(core_lock PROPERTIES
        PASS_REGULAR_EXPRESSION
        "GIGA_CORE_LOCK=PASS files=[0-9][0-9][0-9]+ rules=[0-9][0-9]+ core=[0-9][0-9]+ open=[0-9][0-9]+ shell=[0-9][0-9]+ gen=[0-9][0-9]+ locked=[1-9][0-9]* ratchets=[0-9]+ writers=[0-9]+ git=(on|merge|shallow)")

    # Honest crowd benchmark: real floor + 16k wandering agents + real physics.
    # An executable, not a ctest (it measures, it doesn't pass/fail). Runs at the
    # global Release -O3 so the numbers reflect an optimized build. Threads come
    # in transitively via giga_core now; kept explicit here to document the need.
    # X-Ray blueprint: оффлайн-карты этажа (структура/зоны/популяция/нав/
    # опасность/пропсы) в PNG — диагностика генератора и алайфа без запуска
    # игры. Порт форка 16004b86, адаптирован к тору 128^3.
    add_executable(xray_map tools/xray_map.cpp)
    target_link_libraries(xray_map PRIVATE giga_game Threads::Threads)
    giga_target_flags(xray_map OFF)

    add_executable(sim_bench tests/sim_bench.cpp)
    target_link_libraries(sim_bench PRIVATE giga_game Threads::Threads)
    giga_target_flags(sim_bench OFF)

    # Стенд §64 «куча трупов»: населением ИГРЫ, а не одним трупом на статике.
    # Не ctest по той же причине, что sim_bench — это прибор, из чисел которого
    # выводятся пороги гейта, а не утверждение о них.
    add_executable(rigid_bench tests/rigid_bench.cpp)
    target_link_libraries(rigid_bench PRIVATE giga_game)
    giga_target_flags(rigid_bench OFF)

    # Стенд масштаба восприятия: проход `perceive_step` на тысячах тел на
    # настоящем этаже, цена марша отдельно от цены перебора. Поставлен под
    # вопрос владельца 2026-11-12 «луч или не луч при тысячах мобов/NPC и 10к
    # активных объектов»: живая игра держит ~500 тел и на этот вопрос не
    # отвечает. Прибор, не ctest, — по той же причине, что два стенда выше.
    add_executable(perceive_bench tests/perceive_bench.cpp)
    target_link_libraries(perceive_bench PRIVATE giga_game)
    giga_target_flags(perceive_bench OFF)

    # Macro-society benchmark: advance the FULL 2^20 population one coarse tick at a
    # time and report ms/tick. Like sim_bench an executable, not a ctest -- it is a
    # measurement tool, and a benchmark that fails the build on a slow machine is a
    # benchmark nobody runs.
    #
    # Uses giga_target_flags() rather than the branch raw if(NOT MSVC)
    # target_compile_options: the helper is the one place that knows this project
    # cannot use -fno-exceptions on MSVC (the STL is unsupported under
    # _HAS_EXCEPTIONS=0), so hand-rolling the flags per target is how that deviation
    # gets forgotten.
    add_executable(macro_bench tests/macro_bench.cpp)
    target_link_libraries(macro_bench PRIVATE giga_game)
    giga_target_flags(macro_bench OFF)

    set(_giga_above_all game_test xray_map sim_bench rigid_bench perceive_bench macro_bench)
    if(NOT GIGA_CORE_ONLY)
        list(APPEND _giga_above_all world_test medium_test verlet_test)
    endif()
    foreach(_giga_above IN LISTS _giga_above_all)
        target_link_libraries(${_giga_above} PRIVATE giga_src)
    endforeach()
endif()
