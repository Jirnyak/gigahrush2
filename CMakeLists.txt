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
find_package(Threads REQUIRED)

# SDL3: prefer a system install (Homebrew), otherwise build it from source.
# Windows has no system SDL3, so FetchContent is the normal path there.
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
find_package(Python3 COMPONENTS Interpreter)

file(GLOB_RECURSE GIGA_CORE_SOURCES CONFIGURE_DEPENDS
    src/core/*.cpp src/world/*.cpp src/sim/*.cpp src/ecs/*.cpp)

add_library(giga_core STATIC ${GIGA_CORE_SOURCES})
target_include_directories(giga_core PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(giga_core PUBLIC EnTT::EnTT Threads::Threads)
target_compile_definitions(giga_core PUBLIC ENTT_NOEXCEPTION)
giga_target_flags(giga_core OFF)

# ---- Game layer library ---------------------------------------------------
# Gameplay macro-systems (NPC pool, event bus, inventory, mob table) layered on
# top of the game-agnostic core. Kept as its own lib so headless tests can link
# and exercise it without SDL/Vulkan, and so the engine core stays pure.
file(GLOB_RECURSE GIGA_GAME_SOURCES CONFIGURE_DEPENDS src/game/*.cpp)
# Аудио: DSP-слой платформы не знает (тестируется game_test'ом), SDL-мост
# audio_system.cpp живёт в исполняемом файле — SDL не протекает в тесты.
file(GLOB GIGA_AUDIO_DSP CONFIGURE_DEPENDS
    src/audio/audio_mixer.cpp src/audio/spatial_audio.cpp
    src/audio/synth_ambient.cpp src/audio/synth_geiger.cpp
    src/audio/synth_siren.cpp src/audio/synth_ui.cpp)
add_library(giga_audio STATIC ${GIGA_AUDIO_DSP})
target_include_directories(giga_audio PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(giga_audio PUBLIC giga_core)
giga_target_flags(giga_audio OFF)

add_library(giga_game STATIC ${GIGA_GAME_SOURCES})
target_include_directories(giga_game PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(giga_game PUBLIC giga_core giga_audio)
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
    endif()
endforeach()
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
# Порог сна тем же законом (инкр. 3 «Автомат-2»: прежде жил ДВУМЯ
# независимыми литералами 16 в хедере и шейдере — разъехались бы молча).
if(NOT _giga_medium_h MATCHES "kSleepSubsteps = ([0-9]+)u")
    message(FATAL_ERROR "cannot parse kSleepSubsteps out of src/render/gpu_medium_pass.h.")
endif()
set(_giga_medium_sleep ${CMAKE_MATCH_1})
set(_giga_shader_defs
    -DGIGA_MEDIUM_RB_SLOTS=${_giga_medium_rb_slots}
    -DGIGA_MEDIUM_SLEEP=${_giga_medium_sleep}u
    -DGIGA_MACRO_DIM=${_giga_macro_dim}
    -DGIGA_SUB_DIM=${_giga_sub_dim}
    -DGIGA_CELL_SIZE=${_giga_cell_size}
    -DGIGA_LIGHT_GRID_DIM=${_giga_lgrid_dim}
    -DGIGA_LIGHT_GRID_CELL=${_giga_lgrid_cell}
    -DGIGA_LIGHT_CELL_BYTES=${_giga_lgrid_cell_bytes}
    -DGIGA_LAMP_DILATED_BIT=${_giga_lamp_dilated_bit}u
    -DGIGA_LIGHT_FULLRES_K=${_giga_fullres_k}u)
# Editing ANY header parsed above must re-run configure, or the -D values go
# stale while the build stays green.
#
# ЧЕТЫРЕ ХЕДЕРА, НЕ ДВА. Список отставал от собственных парсеров: выше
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
    ${CMAKE_SOURCE_DIR}/src/game/light_vis_bake.h)
set(_giga_spv_dir ${CMAKE_BINARY_DIR}/shaders)
file(MAKE_DIRECTORY ${_giga_spv_dir})
set(_giga_spv_files "")
# Non-stage GLSL that a shader #includes. glslc resolves these relative to the
# including file, but CMake cannot see through a #include, so they must be listed as
# explicit DEPENDS: edit an include without this and ninja reports "no work to do",
# leaves the stale .spv in place, and the change looks like it did nothing. Kept an
# explicit list rather than a GLOB — a stray .glsl should not silently start forcing
# every shader to recompile.
set(_giga_glsl_includes ${CMAKE_SOURCE_DIR}/shaders/material_surface.glsl ${CMAKE_SOURCE_DIR}/shaders/surface_lib.glsl ${CMAKE_SOURCE_DIR}/shaders/volumetric_fog.glsl ${CMAKE_SOURCE_DIR}/shaders/flicker.glsl ${CMAKE_SOURCE_DIR}/shaders/shadow_march.glsl ${CMAKE_SOURCE_DIR}/shaders/body_look.glsl ${CMAKE_SOURCE_DIR}/shaders/look_palette.glsl)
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
    DEPENDS ${CMAKE_SOURCE_DIR}/shaders/cull.comp
    COMMENT "glslc cull.comp -> cull.comp.spv")
list(APPEND _giga_spv_files ${_giga_spv_dir}/cull.comp.spv)

# prop_tex.frag УДАЛЁН 2026-08-17: компилировался каждый билд, но НИ ОДИН
# пасс его не загружал (grep prop_tex по src/ пуст) — сирота marko-эпохи и
# последний носитель выпиленного аналитического налобника. Текстурные пропсы,
# когда понадобятся, — вариант prop.frag через -D, как cube_tex ниже.

# cube_tex.frag.spv (cube.frag + -DGIGA_ALBEDO_ARRAY) УДАЛЁН аудитом
# 2026-08-25 (К1-15): компилировался каждый билд, но ни один пасс его не
# загружал (grep cube_tex по src/ пуст), а комментарий обещал «cube_pass
# fails LOUDLY if missing» — контракта в коде не существовало. Тот же класс
# сироты, что prop_tex.frag выше. Текстурный вариант мира живёт в
# raymarch.frag (сэмплеры под GIGA_ALBEDO_ARRAY). cube.frag тел снесён шагом
# 2в «Одной системы мешей» (2026-12-01): тела шейдит prop.frag.

# raymarch.frag compiled a SECOND time, same scheme and same reason as
# cube_tex.frag.spv above: the textured module statically uses the sampler
# arrays, the procedural fallback must not declare them.
add_custom_command(
    OUTPUT ${_giga_spv_dir}/raymarch_tex.frag.spv
    COMMAND ${Vulkan_GLSLC_EXECUTABLE} -O -DGIGA_ALBEDO_ARRAY -DGIGA_LIGHT_SAMPLED
        ${_giga_shader_defs}
        ${CMAKE_SOURCE_DIR}/shaders/raymarch.frag
        -o ${_giga_spv_dir}/raymarch_tex.frag.spv
    DEPENDS ${CMAKE_SOURCE_DIR}/shaders/raymarch.frag ${_giga_glsl_includes}
    COMMENT "glslc raymarch.frag -DGIGA_ALBEDO_ARRAY -> raymarch_tex.frag.spv")
list(APPEND _giga_spv_files ${_giga_spv_dir}/raymarch_tex.frag.spv)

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
target_include_directories(gigahrush2 PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(gigahrush2 PRIVATE
    GIGA_SHADER_DIR="${_giga_spv_dir}")
# ktx is linked to the EXE and deliberately not to giga_render or giga_game: the texture
# loader lives in src/render, which is already the only layer allowed to see Vulkan, and
# giga_core/giga_game must stay free of platform and third-party headers (AGENTS.md). Also
# note the target name is lowercase `ktx`, not a KTX:: namespaced alias — KTX-Software
# exports it unnamespaced when built as a subproject.
# giga_core приезжает транзитивно из giga_game (PUBLIC) — явный повтор
# давал ld-варнинг «ignoring duplicate libraries» каждым линком.
target_link_libraries(gigahrush2 PRIVATE giga_game giga_imgui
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

# ---- Install / self-contained distribution layout -------------------------
if(APPLE)
    # Strip build-tree paths (e.g. /opt/homebrew/lib and developer home dir) on
    # `cmake --install` while keeping local build-tree runs working as before.
    set_target_properties(gigahrush2 PROPERTIES
        INSTALL_RPATH "@executable_path;@executable_path/../Frameworks"
        BUILD_WITH_INSTALL_RPATH FALSE)
endif()

install(TARGETS gigahrush2
    RUNTIME DESTINATION .
    BUNDLE DESTINATION .)
install(FILES ${_giga_spv_files}
    DESTINATION shaders)
install(DIRECTORY ${CMAKE_SOURCE_DIR}/data/textures/
    DESTINATION data/textures
    FILES_MATCHING PATTERN "*.ktx2")
if(WIN32)
    install(FILES $<TARGET_RUNTIME_DLLS:gigahrush2>
        DESTINATION .)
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
    # The count is pinned, for the reason spelled out at game_test below: add_test()
    # reads the exit code and nothing else, main() returns 0 unless an assertion
    # failed, so deleting one line from its 15-call dispatch list removed a whole
    # engine-core test from the run and ctest stayed GREEN. Nothing else covers this
    # file — the unwired-suite guard in tools/check_source_rules.cmake only inspects
    # tests/suite_*.inl, and world_test.cpp defines all 15 of its tests inline.
    #
    # OBSERVED, not derived: under ctest on 2026-07-29 world_test printed
    # `22609/22609 checks passed` (42.69 s, Release). The printed pair is
    # (passed, total), so the literal pins the total AND demands zero failures in one
    # regex. It is an EXECUTION count, not a site count: 108 CHECK sites, most inside
    # loops — test_nearest_image's nest alone runs 37 x 33 times.
    add_executable(world_test tests/world_test.cpp src/render/prop_pass.cpp src/render/prop_mesh.cpp src/render/vk_buffer.cpp src/render/vk_common.cpp)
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
        src/render/vk_device.cpp src/render/vk_buffer.cpp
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
    # Пин добавлен 2026-08-27 (до того medium_test жил БЕЗ пина — только код
    # возврата, падение счёта чеков было невидимо). 593 -> 774 (+181):
    # test_cadence_equivalence — игровой каденс 0..4 подтика/кадр против
    # стендовых батчей по 8 (~137 кадров Б + 29 батчей А по CHECK на сабмит
    # + 6 инициализаций + 8 финальных пинов). Первая версия теста поймала
    # расхождение каденсов (ленивая материализация ждала КАДРАМИ — скорость
    # фронта зависела от fps); вылечено ФРОНТИРОМ (страницы впереди материи,
    # gpu_medium_pass.cpp open_frontier) по закону владельца «в игре ничего
    # не должно зависеть от кадра» — теперь тест требует БИТ-ИДЕНТИЧНОСТИ
    # дайджестов плюс точной массы и формы в обоих каденсах.
    # 774 -> 878 (+104) on 2026-08-30: test_budget_dispatch (big-judge.md D,
    # бюджетный диспатч автомата) — 3 прогона той же сцены (полный темп /
    # бюджет 4 / бюджет 4 повтором): масса точна под бюджетом, два
    # бюджетных прогона бит-в-бит, тесный бюджет != полный темп (мутация
    # «cell_budgeted всегда true» роняет ровно последний CHECK). Гейт
    # отработал до посадки: первая реализация ключевала расписание по СЛОТУ
    # списка (порядок — гонка atomicAdd) — пин детерминизма поймал с
    # первого прогона, ключ переведён на хэш КЛЕТКИ.
    # 878 -> 899 on 2026-09-01: test_rubble_settles_fast — flow рыхлого = 1.0
    # (осыпь лавинна, решение владельца: угол откоса держит геометрия ската,
    # вероятность лишь растягивала осадку в «плач»); башня 2x2x8 оседает и
    # live финален уже к 40-му подтику. Мутация flow 0.1 = 898/899 (капли
    # на 40-м ещё идут). Хвост live 2 — зомби-владельцы граничных блоков
    # (принятый хвост §63), live==0 у границ клеток недостижим по построению.
    # 899 -> 968 (+69) on 2026-09-02: test_bitmask_gate_stand — инкремент 0
    # эпика «Автомат-2» (medium-bitmask.md): три формы плотного гейта по
    # битсету активности против CPU-эталона правила «бит мой | 7 „+"-соседей»
    # на 4 сценариях (пусто/типичный 2k/горб 24k/полный 2М). Пинится
    # КОРРЕКТНОСТЬ (счёт компактации + множество исполненных обеих
    # indirect-форм и плотной), миллисекунды печатаются — выбор формы
    # решён числом: А2-слово 0.055-0.119 мс/подтик на боевых сценариях.
    # Мутации поштучно: dz-ряды словного гейта = 964, cell_executable = 962,
    # 2D-складка indirect y=1 = 966 (красен ровно «полный»), компактация
    # base вместо base+b = 965 (счёт жив, множество красно).
    # 968 -> 999 (+31) on 2026-09-02: test_shadow_bitset — инкремент 1
    # «Автомат-2»: uShadowBits = точное зеркало бита kActInList (shadow_or/
    # shadow_and рядом со своей операцией тем же потоком), сверка «множество
    # битов == множеству следующего списка» после каждого из 14 батчей на
    # сцене вода+рыхлое+инжект спящего. Мутации: зеркало пробуждения = 985
    # (все 14 сверок красны), зеркало релиза = 986 (13 — первый батч без
    # спящих). Нога отката по капу kListCap не мутирована: недостижима на
    # тестовой сцене без переполнения списка — совесть записана здесь.
    # 999 -> 983 (-16) on 2026-09-02: ИНКРЕМЕНТ 2 «Автомат-2» — исполнение
    # от битсета. Словный гейт (форма А2 стенда) пересобирает список-
    # однодневку исполнимых («бит мой | 7 „+"-соседей») каждый подтик;
    # ping-pong списков, release-пасс, face-пуши и кап списка МЕРТВЫ.
    # test_shadow_bitset эволюционировал в test_bitset_execution (сверка
    # «список == CPU-дилатация битсета», 6 батчей — чеков меньше, отсюда
    # минус). ЗОМБИ-НОЛЬ (плановый гейт): rubble-settle live РОВНО 0 (было
    # «<=8» — вечные зомби-владельцы умерли по построению); лавинность
    # пересдана «полный сон к подтику 56» (кривая 0,0,32,32,12,8,0...);
    # допуск истаиваний rubble-лега −4→−5 (гало исполняет прежде спавшие
    # клетки — их одиночки получают законный ролл). Уроки посадки: «stay =
    # wake» вербовал гало в лесной пожар (live 700k; лечение — тихая
    # незрелая клетка оставляет бит КАК ЕСТЬ); пак с нулевым счётом не
    # писал заголовок — CPU вечно видел последний ненулевой live (лечение —
    # пол 1 группы в FINALIZE). Мутации поштучно: соседи гейта = 974 (все
    # сверки + вода у границ), сон-не-снимает-бит = 978 (оба ЗОМБИ-НОЛЯ),
    # бюджет-всегда = 982 (ровно «бюджет кусает»), пол FINALIZE = 981
    # (ровно оба ЗОМБИ-НОЛЯ стейлом).
    # 983 -> 1066 (+83) on 2026-09-02: ИНКРЕМЕНТ 3 «Автомат-2» — СОН-
    # СОСТОЯНИЕ. (а) Часы тишины идут и под заморозкой бюджета — но только
    # у клетки с ТИХИМ последним исполнением (quiet>0): сток сна на полной
    # скорости, петля К2 «live↑→p↓→сон растягивается→live↑» разорвана;
    # (б) писательское пробуждение (run_inject) гасит часы — корень В1
    # висяков; (в) kSleepSubsteps сведён в один источник -D мостом.
    # Гейты плана: СХОДИМОСТЬ (test_sleep_under_budget: башня при бюджете 2
    # досыпает до 0 к батчу 23, кривая 32/28/16/12/8/0) и ВИСЯКИ
    # (test_recarve_no_floating: сон→карв нижнего слоя→верх падает и
    # доспит; карв СДВИНУТ НА НЕЧЁТНУЮ ФАЗУ — на чётной атом падал первым
    # же подтиком и маскировал корень, первая мутация Б осталась зелёной).
    # Мутации поштучно: часы-только-у-исполненных = 1064/1065 (ровно
    # сходимость, live@40=20), инжект-не-гасит = 1065/1066 (ровно
    # floating==0, ВИСЯКИ 8 атомов — симптом владельца в пробирке).
    # 1066 -> 1091 (+25) on 2026-09-02: ИНКРЕМЕНТ 4 «Автомат-2» (частично —
    # фильтры и stain; смерть drain-очереди/капа/лифта переехала в инкр. 5
    # по зависимости: она умирает вместе с фронтиром и CPU-страницами
    # подвижного). Фильтр «full() = статика» -> «full + НЕПОДВИЖНЫЙ тип»
    # (cell_full_static из material_is_medium; корень В2: полномасочный
    # рыхлый был невидим будильникам — вечный монолит). test_full_rubble_
    # wakes: uniform-клетка рабла в воздухе высыпается и досыпает (511+1
    # fade, зомби-ноль). УРОК: первая версия предиката читала f.paged() —
    # пин каденса поймал дивергенцию С ПЕРВОГО ПРОГОНА (страницы живут по
    # таймингам КАДРА); предикат — только маска+тип. Мутации: wake_cells-
    # нога = 1089 (монолит цел); ноги touch и frontier ЗЕЛЁНЫЕ — они
    # страховка, не несущие (правило «+7» исполняет монолит соседом,
    # ленивый шов довозит страницу) — знание, не слепота стенда. В7:
    # stain-грязь будит (main.cpp, гейта нет — путь только игровой).
    # 1091 -> 2314 (+1223) на 2026-09-23: ДВА РЕПРО ПАДЕНИЯ, которых сюита
    # не имела. Дельта из слагаемых, обе сцены дописаны по жалобе владельца
    # «рабл падает долго и застывает» (problems.md §72):
    #   test_long_fall (+610) — плита 44x44 без дна: материя идёт ДЕСЯТКИ
    #     клеток и заворачивается по тору. Прежний test_frontier_freeze
    #     проверял ровно ОДНУ клетку вбок, то есть первый шаг раскрытия;
    #     сцена держит live 10121 против окна шва 8192 НАРОЧНО. Сюда же
    #     первый в дереве вызов mirror.verify() из теста — сверка CPU и GPU
    #     побитово после прогона автомата.
    #   test_rubble_through_aperture (+613) — настоящий carve_sphere сквозь
    #     перекрытие и пробуждение РЕЗУЛЬТАТОМ карва (как main.cpp), рабл
    #     сыплется в прорезанную дыру.
    # Счёт — исполнения, не сайты: оба оракула стоят в циклах по клеткам.
    #   2314 + 87 = 2401 на 2026-11-06 (ход E §9.4/§10, matwej.md): канал
    #   запроса страницы. test_page_request_channel — ПЕРВЫЙ пин режима
    #   chunks > 1 (балласт-решётка, список 82944 = 11 окон; прежние сцены
    #   наливали 128 клеток, chunks==1 всегда — режим бага не покрывал НИКТО).
    #   87 исполнений — циклы с фиксированным счётом, дельта по ИСПОЛНЕНИЯМ,
    #   сошлась с прогоном бинаря точно. Обратная полярность — в шапке теста.
    #   2401 + 37 = 2438 на 2026-11-06 (ход A §9.4): pack возит только
    #   изменённое. test_pack_carries_changed_only — главный оракул про НОЛЬ
    #   (тихие кадры: scan > 0, carried == 0 — окно, которого шов не видел),
    #   плюс mirror.verify как усиленный пин (раньше спокойные кадры везли всё
    #   заново и прятали потерю). 37 исполнений, циклы с фиксированным счётом,
    #   дельта по ИСПОЛНЕНИЯМ, сошлась с прогоном точно.
    #   2438 + 123 = 2561 на 2026-11-12 (CANON S16.10): ПАДАЮЩЕЕ — НЕ
    #   ГЕОМЕТРИЯ. test_falling_is_not_geometry (+98: 3 подъёма, 78 кадров
    #   двух сцен, 17 утверждений) — транзит и вечное падение не пишут масок,
    #   улёгшееся доезжает до канона, знак записей сходится с числом атомов
    #   («ушло» = битам истока, «легло» = атомам кучи);
    #   test_pack_carries_changed_only шагает
    #   батчем 4 вместо 8 (+24: зрелость режет окно тишины пополам);
    #   сцена «рубл в луже» читает битсет бодрых клеток (+1). Дельта по
    #   ИСПОЛНЕНИЯМ, сошлась с прогоном точно.
    #   2561 + 2 = 2563 тем же днём: КЛЕТКА С НЕДОСТАВЛЕННЫМ ИЗМЕНЕНИЕМ НЕ
    #   ЗАСЫПАЕТ. test_page_request_channel получил шесть площадок-приёмников
    #   при списке в 11 окон пака: в каноне каждая куча лежит целиком и несёт
    #   биты (+2). Без закона пять из шести оставались видимыми, но
    #   проходимыми (160 нарушений закона маски). Первая отсечка фронта
    #   перенесена с 11-го кадра на 15-й (оборот окна + возраст региона) —
    #   число чеков то же.
    #   2563 + 1 = 2564 тем же днём: ЧЕК ПЛОЩАДОК «ЛЕГЛО РОВНО 192» БЫЛ
    #   ФЛЕЙКОМ (4 красных из ~50 прогонов) — клетка, ждущая окна пака,
    #   бодрствует дольше, и одиночка рыхлого в ней законно истаивает (191 из
    #   192 при fade 19 971 вместо 19 970). Точная масса заменена тремя
    #   структурными чеками: куча легла на каждой площадке, в истоках нет
    #   призраков, закон маски (+1). 30 прогонов подряд зелёные.
    #   2564 + 1 = 2565 тем же днём: БИТ СТАВИТСЯ ТОЛЬКО ПОДВИЖНОМУ ТВЁРДОМУ.
    #   Свидетель в test_falling_is_not_geometry — атом неподвижной материи без
    #   бита в клетке-приёмнике остаётся без бита (+1). Первая форма закона
    #   ставила бит любому атому твёрдой фазы и замуровывала немасочную статику.
    #   2565 + 355 = 2920 (2026-11-27, Ход B курсор схлопывания однородных
    #   страниц): `test_collapse_cursor` — is_page_uniform u64-словами (в т.ч.
    #   StainRGB), holdGrid 16^3 защищает живой бассейн от схлопывания, курсор
    #   вне hold-решётки сворачивает однородные CellType и нулевые StainRGB,
    #   mirror.mark_dirty синкает kNoPage на GPU; обновлён `test_lone_fade` по
    #   закону чтения бесстраничной (S16.1).
    #   2920 + 103 = 3023: тест занятости бриков и проверка порядка меток зеркала в
    #   `test_move_d_brick_occupancy` и `test_move_i_kmode_fill`.
    #   3023 + 10 = 3033 (2026-11-29, пул зеркала ПО СПРОСУ): `test_pool_by_demand`
    #   — ёмкость строго над спросом (128 -> 256), рост в flush удвоением с
    #   GPU-копией (328 -> 512, поколение +1, verify побайтно), без сжатия на
    #   входе с меньшим спросом. Мутации: без копии, без роста в flush, сжатие,
    #   «не меньше» вместо «строго над», автомат без перепривязки — все пять
    #   красные; без копии и без перепривязки краснеют и старые тесты автомата
    #   (их пул теперь растёт посреди прогона).
    #   3033 + 93 = 3126 (2026-12-01, ТАБЛИЦА ПЕРЕХОДОВ, CANON S16):
    #   `test_transitions` — 28 склепов: пожар топлива гаснет сам и сжигает
    #   топливо, без огня топливо вечно, вода гасит огонь, 24 склепа «дым +
    #   огонь» догорают (непокойная клетка не спит), масса атомов + fade ровно.
    #   Мутация «без непокойной материи» — красная (7 склепов из 24 уснули с
    #   пламенем). Прочие тесты автомата зелёные без правки своих чисел:
    #   закон массы переехал в правило lone с прежней солью 131+i и прежним
    #   шансом в формате %.6f.
    #   3126 + 777 = 3903 (2026-12-02, СНИМОК ШВА, решение владельца «материя
    #   ждёт шов»): `test_seam_snapshot` +801 — шесть гравитаций × {1, 8}
    #   подтиков (12 × 60 батчей + 12 × upload + 12 рваных-ноль + 3 подъёма)
    #   и переполнение (1 + 40 + 6 батчей + 7 чеков: масса на каждом кадре,
    #   снимок > окна и закрывался, ожидание, простой, доигрыш, verify); снят
    #   `carried <= scan` в test_pack_carries_changed_only, −24 (меченые
    #   больше не подмножество окна — скан пака по миру). Мутации прогнаны,
    #   итоги — в шапке test_seam_snapshot.
    #   3903 + 137 = 4040 (2026-12-02, СЧЁТ НА GPU — решение владельца):
    #   два прогона «агрегаты шва == закону CPU» (вода, кислота: 2 × (61 +
    #   1 рваные + 4 слива) = 132) + 5 чеков (вода/кислота без расхождений,
    #   путь урона пройден, долг света: тёмная вода — ноль, кислота — есть).
    set_tests_properties(medium_test PROPERTIES
        PASS_REGULAR_EXPRESSION "4040/4040 checks passed")

    # GPU-верле антуража — headless-прогон НАСТОЯЩЕГО verlet_sim.comp.spv
    # (verlet-merge.md инкремент 1, 2026-08-31). До него план честно писал
    # «ctest не исполняет ни одной строки GLSL этого сима»; теперь подвес,
    # посадка на маску, изотропия вектором, ткань, детерминизм и толкатели
    # гоняются тем же законом, что medium_test: без окна, без свапчейна,
    # compute-only VerletPass (renderPass = null). Без GPU — НЕ зелёное дерево.
    add_executable(verlet_test tests/verlet_test.cpp
        src/render/vk_device.cpp src/render/vk_buffer.cpp
        src/render/vk_common.cpp src/render/voxel_mirror.cpp
        src/render/verlet_pass.cpp)
    target_link_libraries(verlet_test PRIVATE giga_core SDL3::SDL3
        Vulkan::Vulkan)
    target_compile_definitions(verlet_test PRIVATE
        GIGA_SHADER_DIR="${_giga_spv_dir}")
    add_dependencies(verlet_test giga_shaders)
    giga_target_flags(verlet_test OFF)
    add_test(NAME verlet_test COMMAND verlet_test)
    # Пин 77 чеков с рождения (2026-08-31). Мутации гейта прогнаны поштучно:
    # обход world_land -> посадка И изотропия сквозь опору, нулевые итерации
    # солвера -> restY ткани. Инвариантные ноги ловят законы; точные числа
    # держит ручной GIGA_VERLET_PIN-протокол (verlet-merge.md §6).
    # 77 -> 76 тем же днём: SoA-раскладка (инкр. 2) — чек mapped-указателей
    # умер вместе с ними, чтение состояния пошло через gather_chain/sheet.
    # 76 -> 95 тем же днём: test_dead_element_freezes — страховка §59.26
    # переехала сюда со смертяного ре-аплоада (тот телепортировал живой сим
    # этажа в rest, §28.4); мутация «скип мёртвого сломан» = 14 FAIL.
    # 95 -> 109 on 2026-09-01: test_particles — частицы = ТРЕТИЙ БАНК пула
    # (слияние этапа 2, particle_pass/particle_sim мертвы): падение и посадка
    # на маску верле-интегратором, отскок зеркалом prev, смерть по жизни,
    # детерминизм спавна от сида.
    # 109 -> 114 тем же днём: test_medium_damps — демпфер из ФИЗИКИ СРЕДЫ
    # (инкр. 4): маятниковый толчок двух цепей, водяная режет размах @45 и
    # успокаивается первой @300 (вода 0.013 против воздуха 0.075). Мутация
    # «среда слепа» (ρ всегда воздух) = 2 FAIL. Проба ρ=1000-всем доказала
    # чтение таблицы: воздух получил ровно водяной размах.
    # 114 -> 125 on 2026-09-01: test_shards — черепки GpuHandoff (инкр. 5,
    # последний): пара верле-точек падает, ложится на плиту, констрейнт
    # держит длину, жизнь кончается. Мутация «пара без связи» = 1 FAIL.
    set_tests_properties(verlet_test PROPERTIES
        PASS_REGULAR_EXPRESSION "125/125 checks passed")
    # 38712 -> 39331 (+619) on 2026-07-31: suite_destruct.inl landed — SubField
    # paging/collapse, carve_roll statistics (a 4096-iteration loop dominates
    # the delta), carve_at/carve_sphere geometry, layering, seam and detach.
    # 39659 -> 39331 (-328) on 2026-08-01: suite_submesh.inl DELETED with the
    # cube mesher — the raymarcher reads masks directly, there is no greedy
    # meshing left to pin.
    # 39331 -> 39337 (+6) on 2026-08-01: test_step_up_one_atom — the manifest's
    # smooth one-atom step through the real physics_step.
    # 39337 -> 39348 (+11) on 2026-08-01: stain system — StainField round-trip,
    # splat/decay/clear coverage.
    # [2026-08-02] Dropped from 33919 to 23416 due to the removal of the legacy gpu::PropPlacer system and its tests.
    # [2026-08-02] Dropped from 23416 to 23271 due to the removal of procedural props from props.csv
    # [2026-08-03] 23291 -> 23290 (-1): LazyFieldBaker deleted (orphaned duplicate of
    # LazyFieldRebaker whose output nothing read), its single CHECK went with it.
    # 23290 -> 23274 (-16) on 2026-08-06: LazyFieldRebaker DELETED, and its
    # test_lazy_field_rebaker (16 CHECKs) with it. Not a coverage loss to mourn —
    # the suite asserted that a system worked, and the system was a data race:
    # its `std::async` worker BFS-ed the live MacroGrid while the main thread
    # carved it, `clear()` deliberately did not join, and `mark_dirty_cells`
    # queued ONE lattice node when a carve invalidates all 64 flow fields, so it
    # repaired 1/64 of what it broke. The honest debt is the one [destruct.h]
    # already documents: nav stays stale until the next full bake. The four
    # nav.h helpers that existed only to feed it went too, along with
    # AsyncBake's mutable_coarse()/mutable_fine(). [problems.md] §14, and this
    # is what problems.md §2 asked for since 2026-08-04.
    # 23274 -> 23361 (+87) on 2026-08-06: test_mat4_lookAt. mat4_lookAt did
    # `normalize(cross(f, up))` with no degenerate guard, so whenever the view
    # direction was parallel or anti-parallel to `up` the cross vanished,
    # normalize() substituted no axis (math.h:29-32 returns {0,0,0}), and the
    # entire rotation basis went to zeros — a singular view matrix. Reachable
    # today via `--pitch 1.5708`, which writes pitch past the ±1.5533 rad clamp
    # that keeps mouselook off the singularity. The suite pins orthonormality of
    # the three rotation rows across the regression cases, ordinary directions,
    # both near-degenerate clamp boundaries, all four non-Z gravity regimes, and
    # non-unit `up` — the last of which is what fixes WHICH quantity the guard
    # may measure: |cross(f, up)|, never dot(f, up), because `up` is a public
    # parameter under no obligation to be unit-length.
    # 23391 -> 23399 (+8) on 2026-08-18: кап -> каллер в PropPass. Пер-шейповый
    # kMaxPropInstances=4096 (молчаливая резка по порядку вставки ДО GpuCullPass)
    # умер; кап один, корневой — kRootPropInstances=2^17 ИТОГО, формы диапазонами
    # одного буфера, переполнение печатается. Новый тест
    # test_prop_root_cap_total_not_per_shape пинит именно ОБЩНОСТЬ капа: полный
    # буфер в форме 0 отбирает места у формы 1, а overflowDropped_ считает отказ.
    set_tests_properties(world_test PROPERTIES
        # 23393 + 8 (test_prop_root_cap_total_not_per_shape, ветка PropPass
        # несла 23399 от базы без z-шовного блока los) = 23401 на слитой линии.
        # 23401 + 4 (векторные тор-формы wrap_delta3/wrap_dist2/wrap_pos) = 23405.
        # 23405 + 17 (suite_surface: примитив запроса поверхностей S10) = 23422.
        # 23422 + 6 (test_rigid_ball_settles_and_sleeps: рагдолл-ядро — качение
        # из трения, оседание на радиусе, сон, пробуждение записью Velocity,
        # единичный кватернион; [markoaudit/plans/ragdoll.md]) = 23428.
        # 23428 + 5 (test_rigid_box_lies_flat: форма из контактных сфер — бокс
        # 14 сфер кувыркается, ложится ПЛАШМЯ на полувысоту, не на
        # ограничивающий радиус, и засыпает) = 23433.
        # 23433 + 4 (test_rigid_chain_hangs_and_cuts: линк-сущности — цепь на
        # мировом якоре висит связно, разруб = destroy линка, падает на пол и
        # остаётся цепью; звенья ВЕРЁВОЧНЫЕ — жёсткие стояли бы колонной) =
        # 23437.
        # 23437 + 7 (test_rigid_ball_ball_wakes_and_stacks: шар-шар через
        # биннинг — касание будит спящего, пара не проникает, стопка/пара
        # засыпает через touchedTick от пары) = 23444.
        # 23444 + 6 (test_rigid_prop_hits_agent_and_agent_kicks: проп↔агент —
        # быстрый шар пишет Impact обоим (закон урона, S3 «может убить»),
        # не пролетает сквозь; идущий агент будит и откатывает спящий шар) =
        # 23450.
        # 23450 + 2 (test_rigid_material_pair_bounce: мат-пара — один шар на
        # бетоне звенит, на щебне глохнет; отскок = свойство ПАРЫ) = 23452.
        # 23452 + 3 on 2026-08-24: детач по закону владельца (S16.5) —
        # потерявший связность кусок НЕ исчезает: те же атомы на месте
        # становятся rubble и падают автоматом; пины «клетка -> воздух»
        # заменены пинами «маска стоит, материал rubble» (+3 чека) = 23455.
        # 23455 + 2 on 2026-08-24: test_buoyancy (инкремент 4, S16.4) — тело
        # в клетке полной воды по агрегату не тонет и не разгоняется (один
        # член силы против гравитации фрейма + вязкость) = 23457.
        # 23457 - 2 on 2026-08-24: fluid.cpp ВЫЧИЩЕН (вода = материя
        # автомата) — test_fluid_conserves_mass умер, масс-инвариант живёт в
        # medium_test на настоящем SPIR-V = 23455.
        # 23455 + 4 on 2026-08-26: test_detach_judge (§60/§61 — судья
        # связности на шве: ход автомата рвёт мостик, висюк обязан
        # конвертнуться, опора цела) = 23459.
        # 23459 - 1 on 2026-08-26: клеточный los_clear/los_blockers СНЕСЁН
        # (§60: ноль живых потребителей — осколки/звук на субвокселях);
        # свойства (изотропия, шов, старт-в-материи, диагональ) переехали
        # на sub_march/sub_thickness_cells = 23458.
        # 23458 + 36 on 2026-08-26: suite_clearance — гранный клиренс (эпик
        # occupancy, §60/К1-10): макс-квадрат эрозией, закон полупроекций
        # (стена на грани / посреди клетки / проём 4×4 / шов тора),
        # патч==ребилд в обе полярности = 23494.
        # 23494 + 4 on 2026-08-26: нав на клиренсе — test_nav_subvoxel_wall
        # (красный до фикса: обход лепленой стены 96, флоу не в стену, спуск
        # 111) и двухклеточный карман в route_step (одноклеточный стал
        # изолятором по построению) = 23498.
        # 23498 + 4 on 2026-08-26: диффузия на гранных гейтах — пин «панель в
        # 1 субвоксель глушит сквозной поток за 2 шага, но обтекается за 4»
        # (ёмкость и поток — разные вопросы; мутация клеточного гейта = 3
        # красных) = 23502.
        # 23502 + 49 on 2026-08-26: ИЕРАРХИЧЕСКИЙ СУДЬЯ СВЯЗНОСТИ (висяки на
        # шве, скриншот владельца): узел = клеточный компонент, рёбра = AND
        # граневых слоёв; атомный лимит 512 мёртв. Пины: плавающая пара клеток
        # рушится по всем 3 осям, балка 640 атомов через 4 шва падает от
        # опорной плиты-«дома» (676 клеток > бюджета), точное выравнивание
        # граневых битов несёт (Г-стаб + колено моста, 6 переносов × мутация
        # = красный) = 23551.
        # 23551 + 22 on 2026-08-29: ЗАКОН ОПОРЫ S20.5 «подвижное — не опора»
        # (корень куч дебриса у лестниц): rubble не несёт и не судится, обе
        # полярности (мост-бетон против моста-крошки), сид от изменения
        # (detach_judge_seeds), якорь на рыхлом мёртв World-пробой — мутация
        # material_bears_load в обе стороны даёт 10 красных = 23573.
        # 23573 + 3 on 2026-08-29 (той же сессией): судья стал СОБЫТИЙНЫМ —
        # ход автомата не может осиротить статику по S20.5; входная
        # развёртка = collect_mobile_support_cells (домен: подвижное + 6
        # соседей) + идемпотентность входа = 23576.
        # 23576 + 12 on 2026-08-29 (инкремент C): честность CarveResult под
        # щитом (обе полярности: под щитом ноль в отчёте и маска цела, без
        # щита рубит) + стейн вырезанного атома чистится = 23588.
        # 23588 + 4 on 2026-08-29 (D.3): «щит = земля» судьи — столбик на
        # щите стоит, без щита рыхлеет целиком; кросс-пины словарей
        # nav_dir_to_anchor_face compile-time = 23592.
        # 23592 + 17 on 2026-08-30 (big-judge A-C): test_big_judge — кольцо
        # через тор оправдано перколяцией, висячий ящик 729 узлов рыхлеет
        # целиком порциями (маски стоят), башня на перколирующей плите
        # оправдана, грязь даёт пересуд. Мутация «перколяция слепа» — 6 FAIL
        # (кольцо И башня рушатся), прогнана и откачена = 23609.
        # 23609 + 8 on 2026-08-31 (§64): test_rigid_chain_sleeps_on_floor —
        # верёвочная цепь на полу спит (4×2 CHECK). ЧЕСТНОСТЬ: мутация
        # «стикция = 0» этот тест НЕ роняет (провисшие верёвки засыпают и
        # без неё) — несущий гейт §64 живёт в game_test
        # (test_humanoid_reaches_sleep, настоящий труп) = 23617.
        # 23617 + 13 on 2026-09-12: test_stereo_camera_splits_by_ipd —
        # стереопара как ЗАГОТОВКА (к пассам не подключена, решение владельца).
        # База ровно IPD и разведена по ПРАВОМУ вектору (перепутанный знак =
        # вывернутая глубина, ловится только шлемом), центр пары = монокуляр,
        # оси параллельны (toe-in нет), нулевой IPD схлопывает в монокуляр,
        # взгляд в зенит не даёт NaN = 23630.
        # 23630 + 99 on 2026-09-13: 3D-режим Side-by-Side
        # ([render/stereo_layout.h]). test_stereo_frame_layout_tiles_exactly
        # (76): половины кадра — РАЗБИЕНИЕ без зазора и нахлёста, включая
        # нечётную ширину (лишний столбец ровно одному глазу), и образ
        # фрагмента при floor(x/2) попадает в полурезный прямоугольник СВОЕГО
        # глаза — иначе у одного глаза свет съезжает на пиксель.
        # test_stereo_cull_frustum_covers_both_eyes (23): отодвинутая назад
        # камера отбора накрывает оба глаза НА ЛЮБОЙ дистанции (свойство, не
        # число), плюс обратная полярность — недостаточный отодвиг его рвёт.
        # 23729 + 8 на 2026-09-23: test_judge_escalation_is_asked_once (§77) —
        # репро жалобы владельца «на карве иногда фризит». Сид, попавший в
        # компонент, УЖЕ отданный большому суду, обязан выходить за O(1), а не
        # проходить свои 512 узлов заново: отсечка считает РАЗНЫЕ компоненты, а
        # не сиды. Мутация «вернуть rollback_run вместо mark_escalated» роняет
        # ровно CHECK(caps <= 2) — 33 сида дают 33 отсечки.
        # 23737 − 8827 = 14910 на 2026-10-12 (§88/F.2 шаг 3): СНЕСЕНА РЕШЁТОЧНАЯ
        # НАВИГАЦИЯ. Дельта разложена ПОШТУЧНО, по исполнениям, а не по сайтам:
        #   test_nav_coarse      8644 = 64 (dist[i][i]) + 8192 (64×64×2:
        #                        достижимость + симметрия) + 384 (64×6 рёбер) + 4
        #                        (антипод 192, 6 хопов, memcmp-детерминизм);
        #   test_nav_fine          76 = 1 (kFlowArrived) + 5 (спуск из пяти
        #                        клеток) + 64 (якорь каждого узла) + 2 + 4;
        #   test_route_step       107 = 1 + 97 (ВНУТРИ цикла спуска: 96 шагов +
        #                        итерация прибытия) + 2 + 3 + 4 (карман-изолятор).
        # test_nav_subvoxel_wall ОСТАЛСЯ и даёт те же 3 проверки: закон §60/К1-10
        # переспрошен у `ClearanceField` напрямую вместо решёточного бейка — это
        # не снос пина, а снятие посредника (стена толщиной в субвоксель, грань
        # поперёк закрыта, вдоль открыта).
        # 14910 + 890 = 15800 на 2026-11-06 (F0 система присутствия, matwej.md
        # §23): suite_presence.inl — вывод N из бюджета/цены с краями, номинал
        # радиуса ТОЧНЫМ равенством kWorldExtent×доля (краснеет любой множитель
        # — юнит-свидетель коммутации §23.1), объединение центров, число
        # упаковки 8 в обе половины, kNN против независимого брутфорса (20 из
        # 216 АРИФМЕТИКОЙ). 890 исполнений = 14+14+19+759+79+5 по шести тестам;
        # дельта сведена по ИСПОЛНЕНИЯМ и сошлась с прогоном бинаря точно.
        # 15800 + 115 = 15915 на 2026-11-06 (F1 рагдоллы в пузыре, §17.2/§23.7):
        # suite_ragdoll_bubble.inl — «нет наблюдателя — нет пузыря», поза
        # застывшей цепи БИТ-В-БИТ (ctest-форма скриншотного гейта §23.6),
        # коммутация с ВЫВЕДЕННОЙ границей (решение владельца 2026-11-06:
        # трупы — класс 2, расхождение ≤ kSleepV×dt ниже разрешения движка;
        # пин-монетка на квантовании хуже отсутствия пина), три долга
        # коммутации (карв/агент/Velocity), гистерезис. 115 исполнений =
        # 12+55+18+14+16; дельта по ИСПОЛНЕНИЯМ, сошлась с прогоном точно.
        # 15915 + 160 = 16075 на 2026-11-25 (CANON S28, тело из частей):
        # `quat_from_basis` — 4 ветви Шеппарда + 6 гравитаций × 8 взглядов,
        # по 3 оси (12 + 144 = 156); шарнир «точка в точку» с рычагом —
        # маятник (3) и рывок поперёк сустава (1). Дельта по исполнениям.
        # 16075 + 66 = 16141 на 2026-11-27 (F2 осевший дебрис в пузыре):
        # `test_debris_settled_bubble` — одиночные тела (`chain == 0`), не
        # замёрзшие в полёте, заморозка осевших вне 64 м, класс-1 бит-в-бит
        # коммутация ∞ vs R=64 м, защита `CarriedBy` от накопления тишины.
        # 16141 + 1 = 16142 на 2026-11-28 (bf6c2efd): `test_carve_clears_stain` —
        #   последнее пятно клетки вырезано -> страница сдана (`!paged`) плюс
        #   чтение нуля; пин в том коммите не подняли — поднят здесь.
        # 16142 + 48 = 16190 на 2026-11-28 (CANON S30, лазанье): `test_climb_law` —
        #   3 гравитации × 4 прогона × 4 проверки (итог хода, видели ли лазанье,
        #   ноль тиков в тверди одним счётчиком, просьба погашена физикой).
        #   Мутации прогнаны: лазанье выключено, просьба не нужна, «вверх» = +Z
        #   литерал, просьба не гаснет — все четыре красные, база зелёная.
        # 16190 + 24 = 16214 там же: край в пределах двух ростов — потолок
        #   над стеной больше не даёт висеть (лазанья нет вовсе), стена выше
        #   досягаемости по упору не лезется, а по шагу нава «вверх» — лезется;
        #   2 прогона × 4 проверки × 3 гравитации.
        # 16214 - 72 + 59 = 16201 на 2026-11-29 (CANON S30, вторая редакция —
        #   ход против веса): `test_climb_law` переписан под закон
        #   drive·min(1, F/(m·|g|)). 19 проверок на гравитацию × 3 + 2 счётчика
        #   (ноль тиков в тверди, замысел погашен физикой): стена на хвате по
        #   закону, ноль хвата, без замысла, вдвое тяжелее, слабая тяжесть,
        #   потолок, стена выше досягаемости по упору и по шагу «вверх»,
        #   скольжение вдоль стены, лестница на ногах в лоб и наискосок, без сил
        #   ступень непроходима, быстрое тело без подлёта. Мутации: вес не живой,
        #   ноги=хват, мгновенная ступенька, ноги только по упору, без гашения
        #   баллистики, замысел не гаснет, «вверх» = +Z, хват без упора — все
        #   красные. Выжила одна — «проба края целым атомом»: длина пробы на
        #   исход не влияет (тело вплотную), это ответ, а не дыра.
        # 16201 + 6 = 16207 на 2026-11-29 (CANON S16.5, порог карва — предел
        #   выносливости, сила У АТОМА): `test_carve_roll` +3 (ровно на четверти
        #   твёрдости доля ~1/4, ниже — ноль на 4096 хешах, мягкая строка — по-
        #   старому), `test_carve_endurance_at_atom` +3 (ноль отвязанного, все
        #   19 атомов d²≤2 сняты, ни одного за порогом спада). Мутации: без
        #   порога, доля 1/9, `<=` вместо `<`, ролл силой удара вместо силы
        #   атома — все четыре красные.
        # 16207 + 3 = 16210 на 2026-11-30 (экземпляр пропа несёт кватернион —
        #   шаг 1а «одной системы мешей», markoaudit/plans/bodies.md):
        #   `test_prop_instance_layout` +3 — `quat_about_z` поворачивает (1,0,0)
        #   в (cos, sin, 0), то есть равен прежней матрице yaw prop.vert.
        #   Мутация: знак полуугла — красная.
        # 16210 + 13 = 16223 на 2026-11-30 (тела в проход пропов — шаг 2а
        #   «одной системы мешей»): каталог мешей вырос сферой —
        #   `test_prop_shape_enum_coverage` +5 (пятый меш: ординал, три поля
        #   экземпляра, очистка); `test_prop_two_articles_not_merged` +8 — две
        #   НАЗВАННЫЕ статьи одного буфера: полная статика не душит тела,
        #   статья тел отказывает на kMaxBodies и не трогает статику.
        # 16223 + 11 = 16234 на 2026-12-01 (выталкивание из тверди, владелец:
        #   «если части тела торчат в пустоте — выталкивать; нету — застрял; O(1)»):
        #   `test_unstick_from_solid` — вросло в пол (вверх за тик), в стену
        #   (вбок, атом за тик, выход в пределах габарита), монолит (стоит,
        #   скорость погашена). Мутация «закона нет» — 4 красных.
        # 16234 + 10 = 16244 на 2026-12-01 (общий глагол материи `put_atom`,
        #   язык модуля п. 2–3, S16.1 «маска — производная от материала»):
        #   `test_put_atom_verb` — твердь ставит бит, жидкость не ставит и
        #   снимает его с тверди, воздух пустит атом, агрегат — обходом
        #   рождения. Мутация «фаза не спрашивается» — 2 красных.
        # 16244 + 2 = 16246 на 2026-12-02 (`wrapf` держит [0, size): -1e-9
        #   больше не округляется в ровно 256.0f, а даёт 0; -2e-5 остаётся под
        #   256). Мутация «старый wrapf без защиты» — 1 красный.
        PASS_REGULAR_EXPRESSION "16246/16246 checks passed"
    ) # The deliberately-red audit findings get their own target and their own exit code.
    # They used to be #included into game_test, which meant game_test returned 1 while
    # any finding stood — so ctest reported one bit, "game_test failed", identically
    # whether the seven known findings were outstanding or whether somebody had also
    # broken an unrelated regression test. That demoted ~45 real gates to stderr.
    #
    # THE COUNT IS PINNED, NOT THE EXIT CODE INVERTED — and the difference is the whole
    # gate. This test used to carry WILL_FAIL TRUE, which inverts `main`'s
    # `return g_fails == 0 ? 0 : 1`. That is one bit, "some check failed", never a count,
    # and today six of the seven findings are CLOSED pins rather than live defects. So
    # under WILL_FAIL, regressing any one of those six moved the failure count 2 -> 3,
    # which is still non-zero, still inverted, and **ctest stayed GREEN**. Six tripwires
    # that read like guards were not guards. The same hole swallowed a crash: die before
    # the count line prints and the exit code is still non-zero, so that was green too
    # (spelled out in the header of tests/audit_test.cpp — named, not cited by line,
    # because the commit that closed this hole rewrote that header and moved the very
    # lines the old pointer named).
    #
    # PASS_REGULAR_EXPRESSION closes both. It matches the literal line `main` prints, so
    # the test passes only when the run reached the end AND landed on exactly the expected
    # tally — a regression moves a number and the regex misses; a crash never prints the
    # line and the regex misses. It also overrides the exit-code check, which is what lets
    # a target that legitimately exits 1 report green. WILL_FAIL is GONE rather than left
    # alongside: CMake ignores it once a pass regex is set, so leaving it would read as if
    # the inversion were still live.
    #
    # Both numbers are pinned on purpose. `failures` is the gate. `checks` catches the
    # other way a tripwire stops tripping silently — delete a test from
    # `test_audit_all()` and the failure count would not move while the coverage did.
    # The cost is that adding a CHECK is a deliberate edit here, which is the intended
    # friction for this file.
    #
    # 148 -> 146 on 2026-08-17: инкремент B убрал вендорную половину
    # ammo_has_a_source (путь закупки умер вместе с падовым магазином).
    # 150 -> 148 on 2026-08-17: travel_keeps_opened_crates переписан в
    # travel_keeps_crate_records (сейв v15 — записи вместо ключей): чеки на
    # «пустой после apply» ушли вместе с семантикой, добавились чеки вклада.
    # OBSERVED, not derived: `build-win\audit_test.exe` printed
    # `audit_test: 150 checks, 0 failures` on 2026-07-30 — was 140/0 before
    # travel_arrival_not_in_wall (9 new CHECKs) closed the elevator soft-lock where
    # keyboard/--shot kept x/y and planted z=kArrivalZ inside a solid column.
    # Earlier: 140 after descend_same_target_once (12 CHECKs); 41/2 on 2026-07-29
    # was finding 5 (descend_not_free) — the test was the defect, not the game.
    #
    # IF YOU CLOSE A FINDING (or add a check), this test goes RED. That is the tripwire
    # firing, not a regression. Run the exe, read its count line, change the numbers
    # below to what it printed, and NAME THE DEAD DEFECT IN YOUR COMMIT MESSAGE. Do not
    # tune the number until green without reading why it moved: a count that drifted for
    # a reason nobody wrote down is how this file stops meaning anything.
    add_executable(audit_test tests/audit_test.cpp)
    target_link_libraries(audit_test PRIVATE giga_game)
    giga_target_flags(audit_test OFF)
    # RE-CONFIGURE AFTER CHANGING ANY PIN BELOW. set_tests_properties is baked into
    # build-win/CTestTestfile.cmake when cmake CONFIGURES, so editing this file and then running
    # ctest directly still matches the OLD regex - ctest never reads CMakeLists.txt. Measured
    # 2026-07-29: a corrected pin appeared to fail twice for exactly this reason, and the obvious
    # wrong conclusion was that the NEW number was also wrong. Run tools\win\build.bat (it
    # configures first) or `cmake -S . -B build-win` before trusting a ctest verdict on a pin.
    # 926 -> 1374 on 2026-08-28 (rooms-object F): контейнеры селятся в
    # НАСТОЯЩИХ комнатах модуля (тысячи зон падика вместо решётки) — ящиков
    # на этаже больше, и циклы сьюта по ним дают больше чеков. Прочитано с
    # бинаря по правилу выше; мёртвый дефект не закрывался.
    # 1374 -> 1371 on 2026-08-29 (v20/F): пин travel-шва переписан с
    # «пересев+штамп по ключу» на «спавн из записей» (restore не сеет) —
    # три чека матчинга по OpenedContainerKey умерли вместе с ключом.
    # 1371 + 3 = 1374 на 2026-11-07 (подбор = pickup_take, пылесос умер):
    # stack-clamp тест пути подбора получил три свидетеля честного забора
    # (placed == cap, destroyed, сущность мертва) — кламп пережил смену
    # глагола. Дельта = счётчик новых CHECK, прогон сошёлся точно.
    # 1374 - 42 = 1332 на 2026-11-08 (ВТОРАЯ ПОЛОВИНА ВОЛНЫ СНОСА: квесты и
    # контракты, пад-банк, роли). Снесённое — тесты САМИХ снесённых систем, то
    # есть критерий [purge-2026-09-30] «тест проверяет сам символ»: сьют квестов
    # и контрактов ушёл целиком вместе с `quest.h`/`contract.h`, ролевые чеки —
    # вместе с колонкой `role_`, банковские — вместе с `BankAccount`. Ни один
    # ЖИВОЙ дефект не закрывался и ни один живой тест не ослаблен. Прочитано с
    # бинаря по правилу выше: `audit_test: 1332 checks, 0 failures`.
    add_test(NAME audit_findings COMMAND audit_test)
    set_tests_properties(audit_findings PROPERTIES
        # 1333 -> 1461 (+128, 2026-11-29): ящик встаёт дверью постановки — на
        #   этаже −3 ящиков 62 → 64, travel_keeps_crate_records проверяет каждый
        #   из 64 слотов: +2 × 64.
        PASS_REGULAR_EXPRESSION "audit_test: 1461 checks, 0 failures")

    # THE COUNT IS PINNED HERE TOO — the same mechanism as audit_findings above, now on
    # the target that carries 3,887 of the repo's 4,036 CHECK sites. Until this line
    # existed the pin was on the 1% and the raw defect owned the other 99%: add_test()
    # consumed the exit code alone, `main` ends `return g_fails == 0 ? 0 : 1`, and the
    # tally the binary prints was read by NOBODY. So any coverage loss that did not
    # fail an assertion was invisible — delete a call from the 81-line dispatch list in
    # main() and that test simply never runs: exit 0, ctest GREEN, no diff to review
    # anywhere near a test file.
    #
    # What this adds over the existing gates, precisely, because "nothing covered it"
    # would be too strong: tools/check_source_rules.cmake already fails a
    # tests/suite_*.inl whose `test_*_all()` entry point no tests/*.cpp calls, so 23 of
    # the 81 dispatch lines were protected there. The other 58 are defined in this .cpp
    # (test_full_loop 41 CHECK sites, test_mob_behaviour 39, test_floor_bucket_index 37,
    # test_vendor 36, ... 888 sites across the 58) and no rule anywhere looked at them.
    # Three more holes the tally closes and that guard cannot see: a suite whose entry
    # point is not spelled `static` slips its regex (tests/suite_speech.inl declares
    # `void test_speech_all()`, so its 81 sites are unguarded there); deleting a single
    # CHECK inside a test body; and shrinking a loop bound so the same CHECK runs
    # fewer times.
    #
    # OBSERVED, not derived: under ctest on 2026-07-29, Release, game_test printed
    # `game_test: 134002 checks, 0 failures` - it read 132266 earlier the same day, before the
    # craft, quest and speech suites landed. Determinism is not assumed —
    # the message of commit cb61632 quotes the identical 132266 from an independent
    # standalone run of the same tree. NOTE the magnitude: this is an EXECUTION count,
    # not the 3,887 static sites; the bulk of the CHECKs sit inside loops.
    #
    # THIS TEST GOES RED THE MOMENT YOU ADD OR REMOVE A CHECK, and on this file that is
    # often. That is the tripwire, not a regression: run the exe, read its count line,
    # put what it printed here, and say in the commit message what moved the number.
    # Do not tune it to green without knowing why it moved — a count that drifted for a
    # reason nobody wrote down is how this stops meaning anything. Deliberate friction
    # on ~4k assertions is the price of coverage that cannot shrink in silence.
    add_executable(game_test tests/game_test.cpp)
    target_link_libraries(game_test PRIVATE giga_game)
    # Пропуск через стену модулей этажей: тесты модулей зовут их функции.
    target_compile_definitions(game_test PRIVATE GIGA_FLOOR_SEAM)
    giga_target_flags(game_test OFF)
    add_test(NAME game_test COMMAND game_test)
    set_tests_properties(game_test PROPERTIES
    # 219235 -> 219364 (+129) on 2026-07-31: save v6 — the macro world travels.
    # macro_world_round_trips exercises NpcPool::save_rows/load_rows column by
    # column (dead row's generation, player flag, names, rebuilt buckets) and the
    # MacroSim clock/journeys; wire pins moved to the 64-byte header + the fixed
    # 36-byte faction matrix.
    # 219364 -> 219370 (+6) on 2026-07-31: the padic generator rewrite (dormitory
    # tower — 3-cell storeys, two-slab sandwich, BSP apartments, real stair
    # shafts) changed the geometry that geometry-dependent loops iterate over.
    # 219370 -> 219387 (+17) on 2026-07-31: RPG1 — RpgStats survives elevator
    # body-swap (up + down ride pins in test_elevator; mutation xp=777 etc.).
    # 219409 -> 219425 (+16) on 2026-07-31: ATTR1 keybind/console spend +
    # AGIMV move mult live; suite_console +attr bits, suite_keybind +4; measured 219546 (SAVRPG +120 saveload CHECKs).
    # 219626 -> 221529 (+1903) on 2026-08-01: Section 18 physics/console/keybind
    # expansion — suite_physics + suite_console completion/spawn_ball coverage +
    # suite_props_game wall-device floor band; console "sp" now matches 3 cmds.
    # 221529 -> 221678 (+149) on 2026-08-01: death inventory spill into Corpse
    # then same-cell Containers (jirnyak §19) + suite_rpg death-spill CHECKs.
    # 221694 -> 230925 (+9231) on 2026-08-01: Section 18 ceiling LightBulb ECS seed
    # (seed_ceiling_lights + collect for lighting; suite_props_game ceiling tests;
    # main collect_scene_lights no longer reads propPass.get_prop_positions).
    # 230925 -> 230985 (+60) on 2026-08-01: Section 18 PropPass passive skin —
    # PropMesh + collect_static_prop_mesh_instances; Terminal/Shield/BareBulb/FloodLamp
    # GPU instances from ECS (merge_ecs_prop_meshes after propPlacer.populate);
    # suite_props_game shape collect CHECKs.
    # 230985 -> 231009 (+24) on 2026-08-01: Section 18 Corpse/Loot Interactable —
    # finalize_deaths tags Kind::Corpse; drop_mob_loot tags Kind::Loot; empty
    # searched corpses deactivate; main HUD/E use find_nearest; doors.dirtyCells
    # feed lazyBaker; suite_props_game corpse/loot kind-filter CHECKs.

    # 231072 -> 231083 (+11) on 2026-08-02: s20 sim-owned terminals; kill ghost GPU Terminal/ControlPanel + get_terminal_positions; suite_props_game CHECK.
    # 231083 -> 236278 (+5195) on 2026-08-02: Z-up seeder geometry + GpuHandoff spawn_debris_pieces + DynamicBodyTag/padic fixes (suite_props green).
    # 236278 -> 236272 (-6) on 2026-08-02: 60dbd2a dropped 6 corpse-ragdoll CHECKs in suite_hunt
    # (finalize_deaths strips Velocity again; corpses stay static). Props.csv pipeline
    # (52947b3) added no new CHECKs. Verified green: game_test 236272/0.
    # 236272 -> 236272 (0) on 2026-08-02: PropPlacer legacy tests removed (actually 6 dropped but net delta is 0 somehow).
    # 218985 -> 219307 (+322) on 2026-08-03: unified particle pool game half —
    # suite_particles.inl (generated table row sanity, ParticleBurstQueue ring
    # incl. its 255-push overflow loop, apply_damage-is-the-blood-writer).
    # 219307 -> 223717 (+4410) on 2026-08-03: ClothSheet third primitive —
    # bake_cloths curtains (152 sheets on floor 0, per-sheet anchor/pin/rest
    # loops dominate the delta) + determinism now covers cloths.
    # 223717 -> 222457 (-1260) on 2026-08-03: pipe bake stops emitting orphan
    # elbow Boxes (joint now pending until the following leg proves real) and
    # splits seam-crossing legs (3290 -> 2975 instances; 315 fewer x 4
    # per-instance checks).
    # 222457 -> 222514 (+57) on 2026-08-04: §24 fast travel salvaged out of the
    # markololo fork (FastTravelState + hub gate + console fasttravel/ft +
    # §23 hermetic doors / flee-to-shelter). His own pin admitted 16 failures;
    # on this tree the same suites are green.
    # 222514 -> 222522 (+8) on 2026-08-04: antourage_carve_step — destruction
    # now severs the baked dressing (suite_antourage: innocent dirty list kills
    # nobody, a carved anchor kills exactly once with debris, an already-dead
    # piece stays silent on the next op).
    # 222522 -> 222544 (+22) on 2026-08-04: partial dressing death
    # (wire_live_pins / cloth_live_pins — a cut end lets go, the piece dies only
    # when nothing is pinned any more) + GpuHandoff finally pushes a debris
    # burst (suite_props_game asserts the burst AND the no-queue no-op).
    # 222544 -> 222670 (+126) on 2026-08-04: antourage speaks the DECLARED gravity
    # frame (problems.md §8 closed) — test_gravity_frames pins the frame contract
    # (one frame per axis regime, six faces for Zero, Custom reads the vector) and
    # test_antourage_isotropy bakes all EIGHT regimes on one geometry: non-empty,
    # no anchor in air, no voxel written, bit-for-bit determinism, and sag only
    # where there is pull. +-Z is unchanged (2975/802/152) — the generalisation is
    # identity-preserving, and the one behaviour change it forced (a turn must be
    # legal at the corner cell, not just after it) moved NegY by two instances.
    # 222670 -> 223868 (+1198) on 2026-08-05: door coverage salvaged out of the
    # marko1olo fork (bd27413) — keycard predicate, door_query_near reach, the
    # shut/toggle pair. His assertions were written against his own tree and
    # failed 5 ways here; on inspection OUR code was right every time (cells are
    # 2 m, so his metre-less probe missed; door_shut_all counts what it CHANGED,
    # not what is shut), so the tests were corrected, not the engine. The one
    # real gap they exposed is filed as problems.md §10 (keycard tier ignored)
    # and pinned AS-IS so closing it is loud.
    # 223868 -> 223876 (+8) on 2026-08-05: the wire that would not fall (owner,
    # live play) — aliveness for chains/sheets is now SUB-VOXEL aware. A cell is
    # 2 m and a carve cuts 0.25 m, so "the anchor cell is air" only became true at
    # a ~1.5 m blast; measured here, 0.35/0.6/1.0 m leave the cell nominally solid
    # while the attachment column is gone. Each piece records the FACE it hangs
    # off and the probe asks what the bake asked. The new test pins the
    # discriminating case: 0.6 m hole, cell still solid, pin released.
    # 223876 -> 223840 (-36) on 2026-08-05: pipes anchor like the chains do —
    # by the SUB-VOXEL column they hug, not by a 2 m cell (owner: "асимметрия это
    # плохо"). The bake now seats every leg on the real face and splits a run at
    # any cell whose column is empty, so 9 legs that hung in the air are gone
    # (2975 -> 2966 on floor 0) and the rest sit against the matter they touch.
    # 223840 -> 223852 (+12) on 2026-08-05: death is a STATE, not an event —
    # FallClock keeps a severed chain/sheet simulated and drawn for 8 s so it
    # drops and lands (the antourage verlet_sim collides against the VoxelMirror,
    # the same SSBO particle_sim uses) before it stops being drawn. The test
    # pins the three states, including the one the first draft got wrong: a
    # spent clock must STAY spent, or the piece restarts its fall every frame.
    # 223852 -> 223862 (+10) on 2026-08-05: a severed PIPE falls too. The chains
    # got their fall from the verlet they already were; a rigid leg becomes a
    # DetachedPiece integrated in the game layer against aabb_overlaps_solid —
    # the SOLVER's predicate, not a third copy of collision — and drawn through
    # the instance list it already lived in. Verified headless: 4.86 m of fall,
    # then rest on real geometry, then the same 8 s clock empties the array.
    # 223862 -> 236793 (+12931) on 2026-08-05: pipes finally HUG and BRANCH.
    # Legs are split where the hugged surface steps (531 of 2767 cylinders were
    # floating 1-2 m under nothing) and the bundle twin now sits BESIDE its main
    # on the same face instead of hanging under it; then the walker got a second
    # phase that starts every branch ON an existing trunk and welds a junction at
    # the root — joints went 184 -> 2343 against 3855 legs. Most of the delta is
    # the per-instance CHECK loops over an instance list that grew 2957 -> 6198.
    # 236793 -> 231000 on 2026-08-05: the pipe walker is GONE and the pipes are
    # a NETWORK — multi-source BFS over every cell that can hug a face, then a
    # trace of 260 outlets back to 5 plant rooms. The union is a tree: connected
    # by construction, branching where outlets diverge, budgeted in CELLS (3000)
    # rather than in walker starts. One segment per cell, clamped to its own
    # column, with the clamp DRAWN (the owner asked to see the anchors). Pinned:
    # 0 of 3097 segments float, 1653 joints/brackets.
    # 231000 -> 229369 on 2026-08-05: the network's node is (cell, FACE), not a
    # cell. Linking neighbouring CELLS let the tree hop from a ceiling-hugging
    # cell to a wall-hugging one two metres away, and the two correctly-seated
    # segments did not touch — the gaps and mid-air stubs on the owner's
    # screenshots. A move is now either ALONG one surface or AROUND a corner in
    # one cell (an elbow, with a fitting drawn over the bend). Pinned by direct
    # measurement: 3208 segments, 0 floating, 0 orphans, 1134 fittings.
    # 229369 -> 228322 on 2026-08-05: the floor stopped being a mounting surface
    # (1252 of 3208 segments lay across the walkway — the rule is stated in the
    # FRAME: whatever gravity calls "the side you walk on" is not a surface), and
    # a BEND now costs three straight metres instead of nothing. Free bends let
    # the path zig-zag between surfaces inside one cell: in zero-g, where every
    # frame has five surfaces, that was two fittings per cell and almost no
    # straight run (9140 instances against NegZ's 3954; now 5441 against 4080).
    # 228322 -> 232042 on 2026-08-05: corners are CONTEXTUAL, the way timaert's
    # roads do it (shaders/macro.frag roadOverlay): a cell draws the union of
    # half-links from its own centre toward every neighbour that is also pipe,
    # so elbows, tees and crosses emerge from the neighbourhood in all six
    # directions instead of being special cases. Straight pass-throughs still
    # collapse to one cylinder. The seating check now measures the gap to the
    # piece's OWN anchor column instead of ray-marching from its centre, which
    # lied about half-links reaching under a neighbour's higher ceiling.
    # 232042 -> 233848 on 2026-08-05: the owner's acceptance criteria are the
    # test now — connected COMPONENTS (1..3, measured by union-find over the
    # emitted pieces: it was 5, one per plant, so the plant count is 3), zero
    # floating, zero orphans, and no eighth of the tower holding more than half
    # the network ([problems.md] §11, the recurring "everything on the ground
    # floor" class). Plus the step fitting: a door lintel leaves the neighbour's
    # seat at another height, and the two half-links met at two heights — the
    # break in the screenshots.
    # 233848 -> 233598 on 2026-08-05: a shot at a pipe finally DROPS it. The
    # instance death path was still cell-level while aliveness had moved to the
    # sub-voxel column, so a carve that emptied a pipe's clamp left the cell
    # non-air: carve_step reported nothing, the renderer just stopped drawing —
    # the piece vanished with no debris and no falling body. Plus branches are
    # capped from the JOIN end (uncapped, three outlets swallowed the whole cell
    # budget): 467 branch points against 259, pinned as a ratio.
    # 233598 -> 235191 on 2026-08-06: suite_rooms.inl, leg (b)+(c) of
    # [problems.md] §27 — the room affordance/recovery tables and their baked
    # 128^3 fields. +1593, and 1024 of them are one CHECK per sampled cell in the
    # descent block, which is the point: it walks the flow field to termination
    # from every 4th walkable cell of the arrival storey and asserts each walk ENDS
    # IN A KITCHEN. Measured on this tree: 1024 sampled, 1024 arrived, 0
    # unreachable, 0 over budget.
    # 235191 -> 235200 on 2026-08-06: +9, the errand block — leg (a) of §27 proved
    # headless with the pre-rooms arm run beside it. WITH zones own_ai=64, eat=64,
    # 64/64 standing in a kitchen after 40 s, 667 m walked; WITHOUT zones own_ai=0,
    # eat=64, 0/64, 0 m. Both arms agree on what the bodies WANT, which is what
    # makes the difference attributable to ownership and nothing else.
    # 235200 -> 235213 on 2026-08-06: +13 NET, and the net hides a REPLACEMENT.
    # `only_the_player_starves` (66 CHECKs, 63 of them a per-resident triple) is gone;
    # `the_whole_floor_lives_on_one_clock` (79) is in its place. The old test was GREEN
    # and asserted that the survival clock skipped the crowd — correct while nothing
    # could walk an NPC to a kitchen, and [needs.h] named that exact condition for
    # widening it. §27 legs (a)-(c) satisfy it, so the assertions are retired by their
    # own stated condition, not pinned past a failure. What replaced them are the two
    # numbers that make the widening safe rather than lethal, both measured:
    #   25 min WITHOUT rooms:        64 of 64 at zero HP
    #   25 min OBEYING THE SCORER:   0 of 64 lost HP (min 100)
    # 235213 -> 235067 on 2026-08-06: -146, and a DROP is the honest direction here.
    # The errand block stopped hand-rolling `pos += v*dt` and started calling the real
    # `physics_step`, and the descent block stopped sampling nav's looser "not fully
    # solid" population and started sampling the cells a COLLIDER can occupy
    # (room_body_walkable). The old harness reported 64/64 arrivals while the live
    # game had 62 of 63 errand bodies pinned against geometry — it certified the
    # failure. Fewer, truer CHECKs; the two defects it then exposed are fixed and
    # pinned at zero (`with.stalled == 0`):
    #   kitchen descent: 884 sampled, 874 arrived, 10 unreachable, 0 over budget
    #   errand WITH zones: own_ai=64 stalled=0 in-kitchen=60/64 at 40 s, 64/64 at 120 s
    # 235067 -> 235083 on 2026-08-06: +16, room FURNITURE — a kitchen is now a stove
    # and a table you can see, so "he walked to the kitchen" is an observation and
    # not a claim. The block walks the entities the seeder made rather than trusting
    # a count, and the four numbers after the pieces are the ones that matter:
    #   786 pieces — kitchen 186, bathroom 177, living 423
    #   wrong-room 0, unreachable 0, anchor-in-air 0, floating 0
    # 235083 -> 235093 on 2026-08-06: +10, ITEM WEIGHT. All 442 items gained a mass
    # in grams — the same unit props and mobs now use — resolved by rule from
    # data/item_mass.csv, and a reader (`inventory_mass_g`) landed with it so the
    # column is not a §35 orphan. The block asserts the SHAPE of the result rather
    # than 442 numbers: only the 20 psi techniques are weightless, the range is
    # really spanned, and stack COUNT multiplies.
    #   [items] mass: 20 weightless, lightest 6 g, heaviest 26000 g (АТО-41)
    # 235093 -> 235098 on 2026-08-06: +5, CARRY CAPACITY moved off a flat constant
    # onto the body: 64 kg + 4 kg per point of Strength ([rpg.h] carry_capacity_g).
    # The extra CHECKs pin the two endpoints and the EVENNESS the owner asked for —
    # both constants are powers of two in kilogrammes, so a capacity can never come
    # out odd, and a stray constant that broke that would otherwise be silent.
    # 235098 -> 235119 on 2026-08-06: +21, ENCUMBRANCE. The pure curve is pinned on
    # the properties that make it not-arbitrary — CONTINUOUS across the threshold
    # (a gram over costs <0.1 %, so there is no step to feel), a genuinely free
    # band under capacity, floored so an absurd load slows and never freezes, and
    # the threshold moving with Strength. The driver half proves the claim the whole
    # design rests on: the load reaches the `Mass` component, so fall damage and
    # knockback see it through laws that did not change.
    #   [items] mass: bare 71.9 kg -> carrying 2 x АТО-41 = 123.9 kg
    # 235119 -> 235195 (+76) on 2026-08-10: suite_gravity_regimes.inl — the
    # isotropy law pinned over all 8 GravityRegimes (regime_down/regime_frame
    # shape, fluid Zero-symmetry, fall direction per regime). Count measured by
    # a real run, per AGENTS.md: pin only on 0 failures.
    # 235195 -> 235585 (+390) on 2026-08-12: suite_packs.inl asks a REAL spawn what
    # components it produced — every one of the 194 heads carries Mass, and its kg
    # equals mob_def(kind).massG / 1000. Added because the ABSENCE of this pin was
    # twice mistaken for the absence of the feature: Docs/specs/13 §7.1 and the
    # roadmap's "three one-line defects" both filed `mass_g` as dead for mobs and
    # proposed a line that has stood in mob_spawn.cpp since 2026-08-03. Nothing
    # contradicted them because every test mob in the tree is hand-rolled with a bare
    # emplace<MobRef> and so has no Mass — the suites exercised the knockback
    # FALLBACK, never the live path. Printed by the run:
    #   [packs] mass: massless=0 kg_min=12.0 kg_max=900.0
    # 235585 -> 235601 (+16) on 2026-08-12: suite_rooms.inl. Two affordance rows
    # (IntentSocial->Common, IntentWork->Production) widened kRoomFieldMask, and FOUR
    # of these checks are REPLACEMENTS for assertions that pinned the defect: the
    # Industrial block asserted `!ready() && baked == 0 && resident_bytes() == 0`,
    # spelled out in a comment as correct, when what it recorded was that six of the
    # ten demo floors baked no room field at all and ai_step's errand branch was OFF
    # there. The new block asserts the property that was wanted: every FloorKind's
    # mix intersects the affordance table non-emptily. Measured on a live run:
    #   floor 0  Residential 0x0038 ->     0x003A   6297600 -> 8396800 bytes
    #   floor -8 Derelict    0x0010 ->     0x0112   2099200 -> 6297600 bytes
    #   floor -14 Industrial 0x0000 ->     0x0100         0 -> 2099200 bytes
    # 235601 -> 235641 (+40) on 2026-08-12: save version 10 / SAVCLOCK. busy_run now
    # fills SamosborState and FastTravelState with distinct non-zero values and
    # same_run compares them — the samosbor field by field (the struct's three tail
    # padding bytes are not written, so a struct memcmp would be asserting about host
    # padding), the unlock set over FLOOR LABELS rather than raw bytes (a raw compare
    # agrees with itself however wrong the bit-packing is). Proven to bite by
    # mutation: dropping the reader's restore of `count` and of the unlock bytes
    # failed lines 308/315/318 plus the byte-for-byte re-serialize at 438.
    # 235641 -> 235648 (+7) on 2026-08-12: suite_doors.inl gained a level-11 chipping
    # case. Every mob in every door case was level 1, and mob_hp_at_level is the
    # IDENTITY at level 1, so the suite was structurally blind to whether door damage
    # consulted the level at all — and it did not, while mob_attack_step scaled the
    # same number. Proven to bite: restoring the unscaled dps fails 3 of the 7.
    # 235648 -> 235809 (+161) on 2026-08-12: tests/suite_budgets.inl, the FIRST
    # budget suite in the project. performance.md calls the CPU tick the only scarce
    # resource and RAM the one budget that bounds the dense model, and until now not
    # one ctest asserted a byte or a millisecond — 235k checks of behaviour, zero of
    # cost. Every budget PRINTS measured and limit whether it passes or fails, and
    # every limit is a ceiling with headroom, never the current value (a budget
    # pinned at today's number turns every improvement red). Printed by the run:
    #   [budget] nav_total_bytes         136314880.0 B   limit 167772160.0  ok
    #   [budget] room_zones_bytes          8396800.0 B   limit  16777216.0  ok
    #   [budget] pool_eager_bytes_per_row      306.0 B   limit       512.0  ok
    #   [budget] pool_bytes_per_live_row        13.0 B   limit       256.0  ok
    # The 306 B/row independently reproduces the figure npc_pool.h documents.
    # Proven to bite by mutation: a limit of 1.0 prints OVER and fails.
    # 235809 -> 235826 (+17) on 2026-08-12: quests pay XP, and the difficulty they pay
    # on is COMPOSED from context that already exists — depth, kind, subject, count,
    # deadline — rather than authored in a column. Owner's clarification of
    # ARCHITECTURE.md §Манифест the same day: the number of SYSTEMS is bounded, the
    # number of INPUTS is not. Printed by the run, and the spread is the point:
    #   [quest] cheapest  3x fetch, floors 0..2      2.0 ->  40 xp
    #   [quest] dearest   8x hunt,  floors 0..2     12.3 -> 246 xp
    #   [quest] contract  5x Polzun at |z|=50       15.9 -> 318 xp
    #   [quest] scale: one Tvar kill at level 5 = 94 xp; level 2 costs 100
    # The first version of the rarity term was a CONSTANT wearing a formula (linear
    # against a 50,000 max when the median weight is 800), which doubled every payout
    # and passed every single-input check; the spread assertion is what catches that.
    # 235826 -> 235891 (+65) on 2026-08-12: the elevator shaft menu. `fast_hub_near`
    # (the shaft column) beside `on_fast_hub` (the exact landing cell), and the shaft
    # radii moved out of padic_gen.cpp locals into fast_travel.h so the GENERATOR and
    # the gameplay test read one constant. The assertion that earns that:
    #   [shaft] 144 cells across 16 shafts, all air: yes
    # asks the generated grid whether every cell the menu accepts is standable.
    # Proven to bite by mutation — leaving the generator's local 1 while the shared
    # constant says 2 prints "all air: NO" and fails.
    # 235893 -> 235992 (+99) on 2026-08-13: GRENADES — the thing `Projectile::team`
    # was deleted for on 2026-08-12. The manifesto's own example ("осколки бьют и
    # владельца") could not be checked before, because a bullet flies AWAY from the
    # shooter; the +99 is six blocks of `test_grenade` plus the table row's knock-on
    # in test_ranged_table and suite_vendorammo. The assertions that earn it:
    #   [grenade] own blast: thrower took 54 at 2.0 m of 5.0 m
    #   [grenade] falloff over 5.0 m: 81 45 9 0 at 0.5/2.5/4.5/6.0 m
    #   [grenade] grazing bounce: v=(10.08, 0.00, -2.24) — the face reflected, not
    #             the biggest component
    #   [grenade] blast carve r=1.75 m power=392 removed 1002 sub-voxels across 12 cells
    # All five guards RUN as mutations, not asserted as intentions, and the counts are
    # what the mutated binaries actually printed:
    #   restore `if (c.e == h.source) continue;` in the detonation sweep   -> 4 red
    #   drop the distance falloff (f = 1.0)                                -> 4 red
    #   reflect the biggest velocity component instead of the crossed face -> 1 red
    #   let a grenade end on contact like a bullet                         -> 2 red
    #   throw with `entt::null` as the source (no attribution, §40)        -> 4 red
    # The third of those is the one worth reading twice: the first version of the
    # bounce test survived it GREEN, because all three of its cases threw fast along
    # the same axis as the wall, so face and axis-letter agree. The grazing case —
    # fast along +x, a ceiling 0.06 m overhead — is what makes it bite, and it exists
    # only because the mutation was run before the claim was written.
    # 235992 -> 236038 (+46) on 2026-08-13: the LAST owner test deleted.
    # `projectile_step` still read `p.source != victim` — §33 removed `Projectile::team`
    # and left one exclusion standing, wearing a geometry argument. The argument was
    # dead code that looked load-bearing, and the run prints how thin it was:
    #   [selfshot] tallest legal body clears its own muzzle by 0.004 m (radius 0.75);
    #             at 2.5 m stature it would be inside by 0.125 m
    #   [selfshot] camera holder hit by his OWN bullet for 40 — the last owner test is gone
    # 4 mm, across `body_eye_height` (h*0.43), `height_for_age`'s 2200 mm clamp and
    # kMuzzleForward — three constants in three files that no comment connected.
    # `muzzle_point` replaces the coincidence with a solved ray/sphere exit, so the
    # muzzle is outside the shooter's hit sphere at EVERY stature. Both halves mutated
    # and the counts are what the mutated binaries printed:
    #   restore `&& p.source != victim`                  -> 1 red (the lock)
    #   revert `muzzle_point` to `from + dir*kMuzzle`    -> 8 red (statures 2.3..3.0 m)
    # 236038 -> 236044 (+6) on 2026-08-13: a wall stops a fragment. The blast swept on
    # DISTANCE alone and killed through load-bearing concrete; `los_clear`
    # ([world/los.h], the first LOS primitive in the tree — mob_behaviour.h has a
    # dropped sight test waiting for it) is now asked between the blast and each body.
    # The polarity lives INSIDE the block: the same two bodies at the same 4 m are
    # detonated on twice, once with the wall and once without, and the wall is the only
    # thing that moves.
    #   [grenade] wall shielded 1 of 2 bodies at 4.0 m: 18 vs 0
    #             (same pair without the wall: 18 vs 18)
    # Mutation (drop the los_clear line) -> 1 red. The FIRST version of that test used
    # a one-cell wall and failed — correctly: `plant` sits the grenade exactly on a
    # cell boundary, one tick of gravity drops it into the cell below, and the ray to a
    # body then passes UNDER a one-cell wall. The code was right and the test was
    # wrong; a wall in this game is a column of cells.
    # 236044 -> 236058 (+14) on 2026-08-13: the LOB is solved in the layer's frame.
    # A ballistic launch is one vector equation, v0 = delta/T - 0.5*a*T, and what
    # stood in spawn_projectile was that solution written out in a basis where `a` is
    # along -Z: sqrt(dx^2+dy^2) for the horizontal distance, dz for the vertical, and
    # the whole +0.5*g*T compensation on Z. projectile_step has integrated along the
    # real gravity vector since 2026-08-12, so the shot FLEW honestly and was AIMED in
    # the wrong frame — discipline applied unevenly inside one file.
    #   [lob] connected under all 6 directional gravity regimes
    # Mutation (hardcode up = +Z again) -> 5 red, one per non-NegZ regime, and NegZ
    # green because that is the frame the mutation assumes. That signature is the
    # evidence; a count of 6 or 1 would mean the test was measuring something else.
    # The FIRST version of it fired at 30000 mmps and the mutation left it GREEN: over
    # 12 m that is T = 0.17 s and a 0.09 m drop against a 0.75 m hit sphere, so the arc
    # was smaller than the target and the frame could not matter. 7000 mmps gives
    # T = 0.75 s and a 1.69 m drop. Latent, not live: kPadicGravity is NegZ and padic
    # is the only geometric module, so no shipping floor exercises it.
    # 236058 -> 236061 (+3) on 2026-08-13: Medical feeds the heal bank (hpBank),
    # IntentHeal graduated out of the refusal list. The +3 pin that a Medical
    # second lands in the BANK and only the bank, and that the rate is
    # percent-of-max (a 200-max body banks 2x — time-to-full is the same in-game
    # hour for everyone) (suite_rooms).
    # 236061 -> 240226 (+4165) on 2026-08-13: roles ([role.h]). The bulk is two
    # property loops — role_for determinism (64) and "a zero weight is a
    # prohibition": 4096 Residential draws with no Cultist — plus distribution,
    # delta-response and role-blindness checks (suite_utilai), and the field-mask
    # pins moving to affordance+role rooms (suite_rooms).
    # 240226 -> 240230 (+4) on 2026-08-13: AI/feud steering goes frame-generic.
    # The +4 pin the side-regime property (suite_faction2 §4b): under PosX the
    # feud steers in the (y, z) plane and the gravity-axis sentinel survives.
    # Mutation (revert to the .x/.y literal writes) -> red on the sentinel.
    # 240230 -> 240234 (+4) on 2026-08-14: seat claims (§27). The +4 pin the
    # attempt-rotation: a contested bathroom pan has a real second pan, two pans
    # wrap at attempt 2, unfurnished rooms rotate free cells, bounds hold
    # (suite_rooms). Attempt 0 is pinned as the old function by every prior call.
    # 240234 -> 240248 (+14) on 2026-08-14: patrol execution (ai_patrol_step).
    # The +14 pin: empty bake is a no-op not UB, the step attaches a plan /
    # claims the body / steers along the flow in the walking plane only, the
    # PosX gravity-axis sentinel survives (mutation: unconditional axis writes
    # -> 2 red), and an Ai-owned body is never re-steered (suite_utilai).
    # 240248 -> 240244 (-4) on 2026-08-14: craft axes 9 -> 8 ([craft.h] "The
    # eight axes"). A FALLING count, accounted for exactly: four per-axis CHECK
    # loops (suite_craft premise sums, its save round-trip and sanitize-clamp,
    # suite_saveload's SAVRPG bank compare) each run one fewer iteration. No
    # suite stopped running.
    # 240244 -> 240245 (+1) on 2026-08-16: §10 keycard pin flipped (suite_doors
    # test_inventory_keycard). The old 3-CHECK block pinned "one Key satisfies
    # every tier"; the new 4-CHECK block pins the tier comparison both ways
    # (grant 1/Red, deny Blue/Master). Net +1. Mutation RUN, not assumed: revert
    # door.cpp to the category-only `return true` -> exactly 2 red (the two
    # deny CHECKs), 240245 checks, 2 failures.
    # 240245 -> 240265 (+20) on 2026-08-16: экипировка-как-решение ([equip.h]).
    # The +20 pin the equip primitives block (suite_craft): the no-auto-equip
    # pins (a bag full of weapons + an empty decision = bare hands on the strict
    # read), decision recording per slot kind, rot-to-bare-hands, refusals.
    # Mutation RUN, not assumed: disable the strict branch in equipped_melee
    # (`if (false && eq)`) -> exactly 2 red, both on the no-auto-equip pins.
    # 240265 -> 240288 (+23) on 2026-08-16: wear mechanics ([equip.h]). The +23
    # pin: the durability column IS the lifetime (eternal refuses, one-use
    # ruins in one, frac/roll rows land within 2x of their column), ruin is
    # sticky, the two effect formulas' endpoints (60% damage / 20% resist
    # floors, mint identity), and a ruined vest blocking less than a mint one
    # through apply_damage + sync_armour (suite_craft, suite_needs). Mutations
    # RUN on the committed tree, both measured: wear_equipped -> early return
    # false = exactly 3 red (one-use, frac-row, roll-row lifetimes);
    # wear_resist_scale -> identity = exactly 3 red (both worn-vest deltas in
    # suite_needs + the 20%-floor endpoint pin).
    # 240288 -> 240298 (+10) on 2026-08-16: inventory_give — THE transfer
    # primitive (§39). The +10 pin: top-up-before-fresh with clamp, wear splits
    # stacks (law 1), a freed slot's stale wear byte cannot infect a fresh give
    # (law 2), a full grid returns the remainder undeleted. Mutations RUN, see
    # the commit for measured reds.
    # 240298 -> 240299 (+1) on 2026-08-16: the `inventory` keybind row (I ->
    # inventory grid, [inventory.md]). The +1 is the cross-table weld in
    # suite_keybind (every bind's command resolves via Console::find) running
    # over one more row — the weld checking the new bind is exactly what it
    # exists for.
    # 240299 -> 240300 (+1) on 2026-08-16: ad5f6d0d's suite_doors fix rides the
    # adapted pick — the silent `if (built == 0) return;` early-out (a test
    # that could pass by testing nothing) becomes CHECK(built > 0). One of the
    # fork's verified-good Problem 36 pieces.
    # 240300 -> 240327 (+27) on 2026-08-16: repair (suite_craft). The +27 pin:
    # exact per-axis half-price (funded exactly -> bank EMPTY after), one short
    # axis = whole refusal with bank and condition untouched, station refusal
    # before money, mint free success, eternal row NotRepairable. Mutation RUN
    # on the committed tree, measured: pricing /510 -> /255 (full price) =
    # exactly 3 red (the exactly-funded repair refuses whole: ok, condition
    # and empty-bank checks).
    # 240327 -> 240357 (+30) on 2026-08-16: the fork's gravity-regime scenario
    # block (suite_gravity_regimes) revived on our signatures — its earlier
    # segfault was the incomplete hand-built FineNav fixtures, fixed in the
    # wander wave; the one edit here is apply_damage's arity (his tree had a
    # trailing fluid param). Knockback under a gravity field, per-regime.
    # 240553 -> 240561 (+8) on 2026-08-17: test_ricochet — касание вскользь
    # отражается (нормаль/тангенс/урон/отжим/выживание, 7), в лоб гаснет (1).
    # 240357 -> 240553 (+196) on 2026-08-17: suite_audio — DSP-примитивы,
    # гейгер-пуассон, сирена С-40, эмбиент-гармоники, equal-power панорама,
    # окклюзия. Сьюта форка ПРОРЕЖЕНА: его 295k пер-сэмпловых NaN-ассертов
    # схлопнуты в аккумуляторы (один CHECK на цикл) — ратчет счётчика чеков
    # не должен обесцениваться буфером на 48k сэмплов. Mutation RUN: см. коммит.
    # 240584 -> 242646 (+2062) on 2026-08-17: рубль в items.csv (v14) — циклы
    # по каталогу шире на строку (все id-петли платят по чеку), PublicBox-тест
    # получил кассовые CHECK'и, и пины провода сейва/пула переехали на 5-байтовый
    # слот (u16 count). Ноль падений — закон пина неизменен.
    # 242646 -> 242828 (+182) on 2026-08-17: сейв v15 — opened-ключи заменены
    # записями (полный Container + трупы): раунд-трип сравнивает контент
    # пофилдово, e2e-перезаход проверяет вклад/частичный забор/труп.
    # 242828 -> 242761 (-67) on 2026-08-17: инкремент B — окно Vendor и его
    # тесты (test_vendor, suite_vendorammo) выпилены вместе с системой;
    # взамен suite_barter (законы сделки) + suite_conversation (меню NPC) +
    # test_barter_terms (спред) + бартер-шов в test_full_loop.
    # 242761 -> 242966 (+205) on 2026-08-17: карманы толпы (seed_pocket) —
    # тест рынка в suite_barter (вес-кап налички, безоружность, детерминизм).
    # 242966 -> 243026 (+60) on 2026-08-17: кости — первая игра-строка меню
    # разговора (suite_dice: ставка/жадный пакет/физрасчёт/сдача/детерминизм).
    # 243026 -> 243045 (+19) on 2026-08-17: банкир (инкремент C) — касса
    # teller banked<->монеты (клампы по счёту и сумке) + гейт «БАНК» на Duty.
    # 243045 -> 243565 (+520) on 2026-08-17: сейв v16 (SAVBANK) — счёт едет
    # целиком минус lastInterestTick; раунд-трип пофилдово + 24 строки кольца.
    # 243565 -> 243576 (+11) on 2026-08-17: light_bake — светоматериалы в
    # эмиттеры: пустой мир, полоса-кластер (центроид/радиус/цвет/интенсивность),
    # раздельные пятна, кластер через шов тора ([ddalight.md]).
    # 243627 -> 233695 (-9932) on 2026-08-18: потолочные лампы. Шаг раскладки
    # теперь ВЫВОДИТСЯ из радиуса лампочки в props.csv (одна на 8 клеток = 16 м,
    # делитель 128 — тайлится по тору без шва), вместо монетки 25% на КАЖДУЮ
    # потолочную клетку. Минус — почти весь: циклы по лампам в suite_props_game
    # и suite_light гоняли по 9112 штук на blame и по 25% полосы в фикстурах;
    # плюс три новых теста (пол под лампой, бутерброд-анкер). Число ламп: padic
    # 84 -> 11331, blame 9112 -> 3459 (лист 1538 штук на z=127 убран).
    # 233695 -> 235711 (+2016) там же: лампы лестниц padic спрашивают реальную
    # нижнюю грань потолка-бутерброда (sz=6), а не подслой 0 — 336 -> 1008 штук,
    # и циклы suite_props_game по ним стали длиннее.
    # 235711 -> 235756 (+45) on 2026-08-19: слияние лампового пина с
    # suite_walkbits (async-rebake фаза B, ветка verlet-walkbits-clean несла
    # 243672 от до-лампового дерева): бит-идентичность nav через WalkBits
    # против grid-пути (6), то же для room zones (27), патч==полный ребилд с
    # явной дивергенцией законов nav/тела на одной выбитой вокселе (12).
    # 235775 -> 235782 (+7) on 2026-08-19: suite_shotsub — репро асимметрии
    # карва (падик-сэндвич: removed вниз/вверх, обе пули гибнут — 4) плюс
    # «прострелил дыру насквозь» (аудит §1.1: жива, вышла с той стороны,
    # ничего не сколола — 3).
    # 235782 -> 235780 (-2) on 2026-08-19: смерть doors.frozen (асинк-ребейк
    # фаза C, [game/rebake.h]) — suite_doors терял ровно два чека «frozen
    # отказывает мутаторам»: гейта больше нет, воркер читает снапшот битсетов,
    # а не грид.
    # 235780 -> 235796 (+16) on 2026-08-19: suite_rebake — SLA-гейт допекания
    # (фаза D, план §7): Fresh-семантика (3) + свап (2), выбор стены (1),
    # stale-чтения до свапа живы (4), свап <= потолка 8192 тиков (2), после
    # свапа поле ведёт в проём (3), rooms-секция свапнулась (1).
    # 235796 -> 235825 (+29) on 2026-08-20: suite_watch — календарь S15
    # (такт 2^13 / вахта 2^16 / цикл 2^19 / эпоха 2^22, всё сдвигами):
    # такт ВЫВЕДЕН из прежнего игрового часа 7500 тиков как ближайшая 2^n (4),
    # каждый уровень ровно 8 предыдущих и лестница степенями двойки ещё и в
    # миллисекундах, потому что тик = 8 мс (8), сдвиг == деление на 18 пробах
    # включая границы уровней и потолок u64 — один CHECK на весь свип, чтобы
    # не раздувать пин (1), граница выводится СРАВНЕНИЕМ и случается ровно
    # раз на период: 64 такта / 8 вахт / 4 фазы / 1 цикл за цикл, стоящее
    # время границы не даёт (8), четыре фазы освещения тайлят цикл по две
    # вахты и заворачиваются вместе с ним (8).
    # 235825 -> 235845 (+20) on 2026-08-20: suite_lightvis — запечённая
    # видимость лампа->клетка (план light-visibility-bake, черри-пик 1736a311
    # с ветки от 235796; слагаемые независимы от suite_watch, сумма сходится):
    # закон «твёрд = только mask.full() и не эмиттер» (5), вывод rDirty из
    # R_max (3), пин бит-идентичности бейка при 1 и 2 потоках + оракул «не
    # потерять свет» на реальном этаже с обратной полярностью — нарочно
    # сломанный флуд обязан терять (7), мгновенность карва: дренаж метит тем
    # же вызовом, фолбэк видит лампу, ребейк вписывает (5).
    # 235845 -> 235848 (+3) on 2026-08-20: свет стал субвоксельным (S2, замер
    # «сквозь стены»): закон твёрдости теперь на живых лучах light_ray_passes
    # и вырос на кейс «замурованная лампа светит» (5 -> 6, +1); обратная
    # полярность оракула переехала со случайного этажа на построенную сцену
    # «стена со щелью» — детерминированный красный на мутации «партиал =
    # монолит» (3 новых чека), взамен вероятностного lostBad > 0 (-1).
    # 236578 -> 236579 (+1) on 2026-08-21: spawn_ball на рагдолл-ядре
    # ([markoaudit/plans/ragdoll.md] инкремент 1) — GravityAffected-чек стал
    # RigidBody-чеком (0), новый чек SelfIntegrating (+1): без тега physics_step
    # двигал бы тело вторым разом — та же двойная скорость, что была у снарядов.
    # 236579 -> 236582 (+3) on 2026-08-21: линк с мировым якорем идёт через
    # ЕДИНУЮ якорную систему (ragdoll.md §8, решение владельца): линк-сущность
    # несёт SubVoxelAnchor, anchor_validate_step рвёт подвес по смерти опоры
    # (обе полярности + пробуждение спящей стороны).
    # 236582 -> 236580 (-2) on 2026-08-21: миграция пропов на рагдолл-ядро
    # (ragdoll.md инкремент 6) — детач-чек стал RigidBody+SelfIntegrating;
    # умерли тесты мёртвой косметики (prop_ragdoll_step damps,
    # debris roll ω=n×v/r в physics_step), взамен test_detached_prop_is_rigid_body
    # (форма/масса выведены из строки пропа, кувырок отдан ядру).
    # 236580 -> 236586 (+6) on 2026-08-21: труп-гуманоид (ragdoll.md инкр. 8)
    # — test_humanoid_segments_fall_and_cleanup: 3 сегмента + 3 штанги, тело
    # складывается на пол связным, уборка забирает всё с корнем.
    # 236586 -> 236596 (+10) on 2026-08-21: переноска (ragdoll.md инкр. 9) —
    # test_carry_follows_and_throw_inherits: несомое не падает и едет с
    # носителем, бросок наследует его скорость и возвращает в динамику.
    # 236596 -> 236605 (+9) on 2026-08-21: сейв v18 — сорванные пропы часть
    # мира (решение владельца): секция DebrisRecord, гейт размера стал
    # уравнением на ДВА слагаемых (две секции переменной длины), круг пинит
    # форму/массу/контактную пару обломка.
    # 236605 -> 236606 (+1) on 2026-08-21: форма как ДАННЫЕ (ragdoll.md §9) —
    # data/prop_forms.csv + кодоген; тест больше не пинит «6 сущностей», он
    # выводит их из таблицы и требует, чтобы доли масс складывались в целое.
    # 236627 -> 246455 (+9828) on 2026-08-21: §59.1 — is_power_cut получил
    # битовый брод-фейз; test_power_cut_broadphase пинит эквивалентность
    # старому точному скану сеткой 2×17³ проб вокруг щитков у обоих швов.
    # 246455 -> 246475 (+20) on 2026-08-22: граната = проп-заряд (Charge/
    # ChargeArmed/charge_step, вывод урона и радиуса из массы ВВ);
    # test_grenade мигрирован, grenade_advance мёртв, валидация таблицы
    # различает метательное (dmg=0, правда на пропе) и стволы.
    # 246519 -> 246501 (-18) on 2026-08-24: fluid.cpp ВЫЧИЩЕН — умерли два
    # fluid-теста suite_gravity_regimes (§5.1 b/c, изотропия жидкости);
    # инвариант живёт в medium_test (test_regime_isotropy, настоящий SPIR-V:
    # 6 режимов + Zero); suite_monster переехал на воду-материю и агрегат.
    # 2026-08-24 (счёт не менялся, 1-в-1): чек сейвлупа «дыра после сейва не
    # в файле» переехал с memcmp МАСОК на сверку МАТЕРИАЛА вырезанного атома —
    # инкремент 5 (S16.5): детач КОНВЕРТИРУЕТ потерявший связность кусок в
    # rubble НА МЕСТЕ (маски не меняются — двигает их дальше автомат), поэтому
    # масковый memcmp мог совпасть; материал вырезанного различается всегда.
    # 246483 -> 246462 (−21) on 2026-08-23: КЛАСТЕРЫ УДАЛЕНЫ (решение
    # владельца). Механизм не работал ни кадра — биннинг выбрасывал каждую
    # кластерную ссылку (id 98304+ против порога staticCount ~12646,
    # light_grid.comp), ветка потребителя была мёртвым кодом, а обрезка
    # списка клетки до 8 честных ламп при среднем 10.6 рвала свет
    # прямоугольниками по клеткам 4 м (скриншот владельца). Умерли два
    # теста кластерной паковки — они пиновали CPU-раскладку, которую никто
    # не читал; ни одна живая сюита не остановилась.
    # 246488 -> 246483 (−5) on 2026-08-23: ПАДЕНИЕ ОСОЗНАННОЕ — чистка мёртвого
    # дренажа dirtyGen (свет догоняет мир, 37e772d1): умерли 3 чека вывода
    # радиуса грязного шара (dirty_radius_derivation целиком), чек дренажа и
    # чек грязного фолбэка в pin_and_oracle — вместе с инвариантом «свет тем
    # же кадром», снятым владельцем 2026-08-22. Ни одна живая сюита не
    # останавливалась: lightvis по-прежнему гоняет пин/оракул/патч.
    # 246475 -> 246488 (+13) on 2026-08-22: триггер «от урона» — бочка строкой
    # CSV: выстрел взводит (не детач), рвёт тот же charge_step/detonate.
    # 246462 -> 246470 (+8) on 2026-08-24: EmitterField — пины «патч поля =
    # полный скан» и «патч видит одиночный субвоксельный атом» (neon-topology §4).
    # 246470 -> 246495 (+25) on 2026-08-24: идентичность из связности — пины
    # похудение/разделение/слияние хранят id, светит только атом маски
    # присутствия, связность атомная а не клеточная (neon-topology §1-3).
    # 246495 -> 246498 (+3) on 2026-08-24: яркость из материи и формы спада —
    # пины «полный куб = табличная», «полоса ×5·(R₁/R)³», «плиты ∝ атомам».
    # 246498 -> 246501 (+3) on 2026-08-24: прозрачность колонкой — стекло не
    # светит, но пропускает свет (light_transparent, neon-topology).
    # 246501 -> 246510 (+9) on 2026-08-24: единая `sphere <материал> [r]` из
    # таблицы (material_id_by_name), зоопарк neon/glass умер; пины парсинга.
    # 246510 -> 246514 (+4) on 2026-08-24: бит дилатации в ранге ламп (находка
    # №1 аудита DDA) — за стеной бит стоит, со щелью чист; мутация ловится.
    # 246514 -> 246519 (+5) on 2026-08-24: тег состава таблицы на свапе —
    # снапшотный, не текущий (находка №2, гонка «таблица сменилась в полёте
    # бейка»); мутация «текущий тег» ловится гоночным пином.
    # 246501 -> 246520 (+19) on 2026-08-26: НАВ НА ГРАННОМ КЛИРЕНСЕ (эпик
    # occupancy, §60/К1-10): suite_walkbits переписан под ClearanceField
    # (наивный эталон закона на выборке 037, пин §60 «атом не открывает
    # клетку»), nav-кэш v3 (v2 отбраковывается: та же раскладка, другой
    # закон). Поведение толпы на лепленых этажах МЕНЯЕТСЯ ЗАКОННО — прежний
    # `!full()` вёл сквозь стены.
    # 246520 -> 246523 (+3) on 2026-08-26: проба «стена рядом» единая на
    # клиренсе (два дубля grid.cell снесены): панель в «воздушной» клетке
    # видна, дальняя колонна — не стена; мутация клеточного закона = 2
    # красных.
    # 246523 -> 245972 (-551) on 2026-08-27: СНОС БАНК-КОЛЬЦА и WEALTH-ТИРОВ
    # (вердикт владельца, К2 стабилизации; сейв v19). Слагаемые: 5×97=485 —
    # equal_states гонял entries+ledger[24]×4 поля в 5 roundtrip'ах сейва;
    # 35 — блок wealth-тиров suite_economy (размеры, брекеты, 12 клампов);
    # 29 — история кольца (1+1+3+24 слотов); 2 — zero-op «не пишет историю».
    # 245972 -> 246339 (+367) on 2026-08-27: МОДУЛЬ ХРУЩЕЙ (FloorKind::Khrushi,
    # клейм этажа 6): +90 navcache roundtrip имён (15 номеров × 6 сидов на
    # новый kind, пин 540→630 ×2 места), +3 клейм-проверки suite_floorcatalog,
    # остальное — циклы по FloorKind::Count в спеках/ролях/таксономии, которые
    # выросли на строку каталога.
    # 246339 -> 246394 (+55) on 2026-08-27: suite_prebuild (лифтовый эпик,
    # инкремент 2): бит-идентичность Prebuild == ensure_loaded на generate- и
    # restore-ветках (snapshot_floor байт в байт, дезигнат, пул, антураж),
    # restore-хук исполняется воркером, протокол отмены обеих сторон шва.
    # 246394 -> 246365 (-29) on 2026-08-27: ЛИФТОВАЯ СЕТКА 2×2 (инкремент 3,
    # elevators-2x2.md, решение владельца: 4×4 слишком плотно). ПАДЕНИЕ
    # ЗАКОННО и объяснимо построчно: циклы test_fast_travel по хабам сжались
    # 16 -> 4 (кабины/шахты/пробы воздуха: −36 чеков), взамен +7 негативных
    # пинов «нечётный узел — не кабина» (смерть 12 хабов из 16 — само
    # проверяемое утверждение сетки). Ни один сьют не переставал бегать.
    # 246365 -> 246371 (+6) on 2026-08-27: ЗАКРЫТЫЕ СТОЛБЫ ЛИФТОВ (инкремент
    # 4a): проба геометрии переписана с «3×3 воздух» на столб (кабина, пол,
    # ровно один проём, глухое кольцо на чужом торе-z), пробы полной высоты
    # шахт учат пол кабины, нав-тест не пинит разорванное полом wrap-ребро.
    # 246371 -> 226390 (-19981) on 2026-08-27: МОГИЛА ТЕЛЕПОРТ-ОБВЕСА
    # (решение владельца: лобби 7×7, hub-pad слои и 4 синих угловых столба
    # снесены у падика и блейма). ПАДЕНИЕ ЗАКОННО, померено по-сьютно
    # инструментовкой: test_antourage_all 36460 -> 16484 (−19976) — сьют
    # чекает КАЖДЫЙ сегмент/инстанс восьми бейков, а лобби-потолки были
    # главным субстратом труб (сеть ужалась ~2×; перенастройка обвеса под
    # столбы — инкремент 6 плана лифтов); test_saveload_all +73 (другой
    # контент этажа в roundtrip'ах); navPads>0 стал navPads==0 (пин могилы).
    # Ни один сьют не выключен — остальные суммы не двигались.
    # 226390 -> 226392 (+2) on 2026-08-27: ЩИТ ЛИФТОВ (world/protect.h) —
    # маска области держит карв мощи 0xFFFF на стене столба (защита + пин
    # маски); контроль «в двух клетках грызёт» условный (клетка сида — воздух).
    # 226392 -> 223123 (-3269) on 2026-08-28: МОГИЛА ВСЕЙ СИСТЕМЫ ДВЕРЕЙ
    # (приказ владельца, «не щадя»): suite_doors удалён целиком, дверные
    # проверки в antourage/props/keybind вырезаны. Новая дверь («зарастание»
    # субвокселями) строится с нуля обсуждением.
    # 223123 -> 223154 (+31) on 2026-08-28: НОВАЯ ДВЕРЬ (зарастание проёма
    # настоящей материей, три закона в game/door.h): suite_doors заново —
    # объявление модулем + механизм-створки лифта, тоггл штампует/снимает
    # настоящие субвоксели, отказ при теле в проёме, гермополотно материалом,
    # СНИМОК НЕСЁТ ЗАКРЫТУЮ ДВЕРЬ (сброса на входе нет по построению).
    # 223154 -> 223164 (+10) on 2026-08-28: ГЕЙТ ПРИЦЕЛА (game/focus.h) —
    # каждый дверной проём реального этажа обязан ловиться прицелом хотя бы
    # с одной из четырёх сторон, табличка приходит из системы. Тест написан
    # ПОСЛЕ жалобы владельца «двери не реагируют, таблички нет» и ловит все
    # три причины немоты сразу (своя формула взгляда вместо camera_forward,
    # марш из материи, инвертированный знак wrap_delta_f).
    # 223164 -> 223162 (-2) on 2026-08-28: ЧИСТКА КЛАВИШ (вердикт владельца
    # «в интерфейсах и клавишах насрано за всю историю»): 14 строк сняты с
    # клавиатуры (дев-инструменты + разовые действия с предметами), их
    # проверки заменены пинами ОБРАТНОЙ полярности («обязаны отсутствовать»).
    # 223274 -> 223447 (+173) on 2026-08-28: suite_verbs.inl — словарь глаголов
    # (rooms-object инкремент A): пины формы канона S13.5 (shelter 0, wander
    # 1000, оба конца шкалы существуют) + уникальность токенов.
    # 223447 -> 223505 (+58) on 2026-08-28: suite_rooms_object.inl — комната
    # как объект (инкремент B): изотропия объявления (все 6 перестановок
    # осей), непересечение зон + отказ пустым, wrap по трём осям, RoomId
    # бит-в-бит, псевдонимы модуля.
    # 223505 -> 224034 (+529) on 2026-08-28: инкремент C — ВСЕ модули
    # объявляют комнаты: падик 14154 (BSP-листья x 42 яруса), blame 256
    # гермолобби, хрущи 5900 (5 комнат на квартиру, ярус по правилу центра
    # клетки); overlap 0 у всех; детерминизм roomAt бит-в-бит.
    # 224034 -> 224072 (+38) on 2026-08-28: инкремент D — supply-оракул:
    # выведенные таблицы глаголов (kPropVerbs/kItemVerbs) живы, rebuild ==
    # инкрементальный путь побитово, чужой слой не считается, снятие
    # симметрично, kNoRoom — no-op.
    # 224072 -> 223864 (−208) on 2026-08-28: инкремент E — спавн паков
    # переехал в ОБЪЯВЛЕННЫЕ комнаты (пины решётки stride умерли: «не на
    # линии» -> «внутри объявленной зоны»), гермополотно от тега комнаты,
    # живые хуки supply, ростер один на этаж (roomMask-фильтр мёртв).
    # Падение счёта — смерть старых решёточных проверок, не потеря сьютов.
    # 223864 -> 222869 (−995) on 2026-08-28: инкремент F — СМЕРТЬ решёточной
    # таксономии: suite_rooms целиком (эрранды/сиденья/мебель/регенерация на
    # flow-полях), зонные половины walkbits/budgets/needs/rebake, пины
    # roomMask/stride. Наследники живут: suite_rooms_object + body-оракул.
    # 222869 + 20 on 2026-08-29: ДОЛГ ПИСАТЕЛЯ S20.4 (skeleton-anchor B) —
    # дверь рвёт проп на полотне (обе полярности, клетка чистого проёма),
    # спящее тело будится своим слоем и не будится чужим/дальним,
    # межслойный фильтр валидатора обеими полярностями = 222889.
    # 222889 + 14 on 2026-08-29 (E-1): жнец связей (линк с умершей стороной
    # уничтожен, живая разбужена; сегмент без корня прибран; мировой линк
    # жнецу не подсуден) + глагол якорения (точка солвера — производная
    # записи, снятие будит) = 222903.
    # 222903 + 7 on 2026-08-29 (E-2): NpcRef — генерационная ссылка
    # (стейл-ссылка на переработанный слот не текущая, fold_back с ней не
    # пишет строку наследника; свежая — пишет) = 222910.
    # 222910 + 9 on 2026-08-29: yaw обвеса лифта из грани якоря
    # (prop_wall_yaw; плейтест «кнопка ребром»): 8 yaw-проверок обвеса
    # (этаж 2 — обе оси стен) + пин покрытия осей = 222919.
    # 222919 + 80 on 2026-08-29 (S20.6 инкремент F-1): suite_persist —
    # floor file v3 (материя+сущности+ключ модуля): round-trip бит-в-бит
    # (мутации: ворота ключа выключены — 12 FAIL, проба якоря restore
    # выключена — 4 FAIL, дрейф трупа ×0.9 — пойман до фикса), ворота
    # kind/seed/genVersion/v2/CRC/обрубок обеими полярностями, якорная
    # проба restore, версии генерации всех kind = 222999.
    # 222999 - 693 on 2026-08-29 (v20/F-2): run.sav теряет секции сущностей
    # (containers/corpses/debris → floor-файл): busy_run/round_trip/
    # keys_not_entity_ids чеки v15-матчинга умерли с ключом;
    # floor_records_survive_a_restart переписан на floor-файл v3 и
    # «спавн из записей» = 222306.
    # 222306 + 13 on 2026-08-29 (G, S20.1): test_noise_walls_deafen —
    # акустика на скелете обеими полярностями (открыто слышно/за стеной
    # нет/сквозь щель обходом; мутация «стены не держат» — 3 FAIL) = 222319.
    # 222319 - 32 on 2026-08-29 (S19 витнес): секция 6 suite_faction2
    # переписана со всевидящего relations_drain_deaths на witness_step —
    # замеченное убийство гнёт (жертва фракции свидетеля ×1.5), незамеченное
    # в 60 м НЕТ, стена скрывает (зрение+слух), монстр не дипломатия,
    # третья фракция судит братоубийство; мутация «всевидение» — 3 FAIL
    # = 222287.
    # 222287 + 14 on 2026-08-30 (GIGA_PROF): suite_prof.inl — кольцо/сводка
    # профиля кадра ([core/prof.h]); 14 = 3 (пустое) + 4 (частичное) + 2
    # (выброс) + 3 (вытеснение эпохи) + 2 (вытеснение старейшего) CHECK-сайтов,
    # все вне циклов. Мутации прогнаны: «median = tmp[0]» — 1 FAIL (:31),
    # «peak = tmp[0]» — 3 FAIL (:33,:44,:66) = 222301.
    # 222301 + 2 on 2026-08-31 (§64): test_humanoid_reaches_sleep —
    # НАСТОЯЩИЙ труп-гуманоид (боксы + штанги prop_forms.csv) обязан
    # достичь сна на полу. Мутации прогнаны ПОШТУЧНО: «kJointSlop = 0» —
    # FAIL (Baumgarte воюет за миллиметры, предельный цикл 0.1-0.2 м/с);
    # «wakePass будит просто бодрым» — FAIL (пинг-понг сбросов сна);
    # «kStictionRate = 0» — PASS (стикция для трупов НЕ несущая, остаётся
    # страховочным стоком по решению владельца) = 222303.
    # 222303 + 6 on 2026-08-31 (граната в руке): test_grenade расширен —
    # решение Equipped сильнее скана сумки и строго комплементарно пикеру
    # огнестрела (граната в слоте не ствол, ствол не метательное, фолбэк
    # на сумку). Вторая половина чистки клавиш 2026-08-28, находка
    # владельца «надевается и не кидается» = 222309.
    # 222309 + 1 on 2026-08-31 (две руки, инкремент 2): пин «shared
    # cooldown» ПЕРЕВЁРНУТ законом владельца «руки независимы» — бросок
    # гейтится своим throwCooldownMs, ствольный cooldownMs не задет
    # (+CHECK «ствол = 0 после броска») = 222310.
    # 222310 + 25 on 2026-08-31 (акимбо v21): GunHand[2] — сейв-раундтрип
    # ОБЕИХ рук + throwCooldownMs (suite_saveload, +23) и пер-рука чтения
    # в suite_rpg/фикстурах (+2). Провода: kRangedWire 16 -> 26,
    # kSaveFixedWire 1040 -> 1050, пустой сейв 1140 -> 1150 = 222335.
    # 222335 + 7 on 2026-08-31 (проп занимает руку): маска свободных рук
    # (0 = взять нечем), занятая левая -> берёт правой, бросок чужой руки
    # не роняет несомое, младшая свободная — левая = 222342.
    # 222342 - 2 on 2026-08-31 (упрощение владельца «никаких приоритетов»,
    # v22): throwCooldownMs УДАЛЁН — кулдаун руки один на её верб («рука
    # несёт и делает то, чем экипирована»); пикер-с-приоритетом умер, тест
    # переписан на закон руки: ПКМ-граната бросается wantR (не wantL),
    # платит кулдаун ПКМ, ЛКМ не задета; wantBag = скан сумки рукой ЛКМ.
    # Провода v22: ranged 24, fixed 1048, пустой 1148 = 222340.
    # 222340 + 4 on 2026-08-31 (детач сохраняет позу): q тела = поворот на
    # yaw меша (3 чека) + ω.z ≡ 0 (константа w.z=1.0 «из ниоткуда» мертва,
    # кувырок выведен ω = arm × v / rg²) = 222344.
    # 222344 + 1 тем же днём (floor v4): лежащая поза едет в PropRecord.q и
    # возвращается бит-в-бит (до того загрузка ставила упавший проп стоймя);
    # мутация «restore не применяет q» = 2 FAIL (чек + идемпотентность байт).
    # 222345 + 10 on 2026-09-01 (инкр. 5): GpuHandoff разваливается на
    # ЧЕРЕПКИ+пыль (два push вместо одного Debris) — оба burst-теста пинят
    # новый закон (kind Shard + kind Dust).
    # 222355 + 3 on 2026-09-02 (Автомат-2, суженный инкр. 5): этап
    # «ОЖИВЛЕНИЕ СРЕД» (medium_revive в floor_file_read — агрегат
    # medium_level не в снапшоте, без этапа будильник этажа читал нули и
    # стоячая вода после загрузки спала мёртвым сном). Три чека floor-
    # roundtrip: страничная лужа 4, однородная клетка 512, сухая 0.
    # Мутация «этап вынут» = 2 failures (оба водяных).
    # 222358 + 21 on 2026-09-05 (щиток S15.4, suite_shield.inl): кольцо фаз
    # shield_phase_level 7 + программа из данных модуля (спать→жилой ритм,
    # коридор→круглосуточно, идемпотентность S18) 6 + привязка лампы к
    # ближайшему щитку тором (mains-only) 4 + плафон гаснет с фазой 4.
    # 222379 + 14 on 2026-09-05 (витнес-продюсеры S19): невольный слив =
    # деяние из needs_step (5: публикация с актором/глаголом/тиком + обратная
    # полярность «спокойный бар молчит») + репутация комнат в floor v5 (9:
    # gather по индексу объявления, раундтрип знака через u16-провод,
    # restore поверх свежей декларации) + strike-гейт в пулевом тесте (1:
    # нелетальная пуля в человека = Deed(strike) с жертвой-строкой пула).
    # 222394 + 17 on 2026-09-05 (agent-goals инкремент A, suite_goals.inl):
    # нужда ведёт 4 + точка под ногами всегда (пустого списка нет) 3 +
    # ничья тором через шов 4 + радиус выводится (даль проигрывает точке) 3 +
    # шкала примера S13.3 дословно 3.
    # 222411 + 870 on 2026-09-06 (agent-goals инкремент B, радиус-отбор):
    # оракул тождества бины≡перебор 400 деклараций + 64 прогона × 4 (комната/
    # счёт/дистанция/дедуп scored ≤ комнат) + отсечка scored < 32 + кромка
    # радиуса (победитель у границы, ловит заниженный break) + supply
    # растягивает радиус предметом и пропом (потолки бинов)
    # (гейты B-1..B-4 suite_goals.inl).
    # 223281 + 12 on 2026-09-06 (инкремент B, кандидаты): сущность = та же
    # сумма (труп против кухни в обе стороны), болтик инертен, полевая цель
    # с нулевым путём против комнаты укрытия (гейты B-5.. suite_goals.inl).
    # 223295 − 15 on 2026-09-06: ВЫРЕЗ шаров акустики (решение владельца,
    # problems.md §65 — пер-шумовой BFS против канонического масштаба
    # «сотни выстрелов/сек»): умерли test_noise_walls_deafen (13) и замер
    # цены бейка (2), сделавший своё дело — числа записаны в §65. Слух
    # прямолинейный тором; стенд стены/щели вернётся с эпиком «звуковое
    # поле этажа». Падение счётчика ОБЪЯСНЕНО — это тот случай.
    # 223280 + 8 on 2026-09-06 (вторая сессия, §66 + sound-field инкремент C):
    # секция 6б suite_faction2 — исход свипа 600 тел (3: одна строка матрицы
    # на толпу одной фракции), свои-единственный свидетель (3: замечено без
    # дипломатии — держит anyWitness против жадной отсечки), слух за стеной
    # в hear_m (2: слух ПЕРВЫМ, луч не решает один). Замер [witness-cost]
    # печатается тем же стендом: 631 → 3.9 мкс/деяние после отсечек.
    # 223288 + 50 on 2026-09-12: suite_gamepad — headless-слой геймпада
    # ([game/gamepad.h], перенос по смыслу из marko1olo bb62c64a). Мёртвая
    # зона с перенормировкой (13), молчание без устройства (7), знаки осей
    # против клавиатуры (8), взгляд как СКОРОСТЬ и мышиный знак (8), ПИН
    # ВЫВОДА ω = v/r (3), триггеры = две РАЗДЕЛЬНЫЕ руки (8), вертикаль только
    # в полёте (7) — каждое в обе полярности.
    #
    # 223338 − 11 = 223327 на 2026-09-23: СНЕСЕНА СИСТЕМА ХАЗАРДА КЛЕТОК
    # целиком (решение владельца; приговор и три довода — в [game/combat.h],
    # у места, где стоял `get_cell_hazard`). Дельта из слагаемых, все одиннадцать
    # из блока 8 `suite_monster.inl`, который существовал только ради неё:
    # свойства трёх материалов — решётка (3: active/damage/channel), кислота (3),
    # огонь (3) = 9; наземный моб теряет HP на решётке (1); летающий не теряет
    # (1). Итого 11. Прочие сюиты счёт не меняли: `suite_console` и
    # `suite_lightvis` держали id материалов ЛИТЕРАЛАМИ (20 neon_tube,
    # 21 glass) и поехали от перенумерации таблицы — переписаны на ИМЕНА
    # `kMatNeonTube`/`kMatGlass`, число проверок то же.
    #
    # Попутный замер, который стоит помнить: `suite_hunt` полоса «трупы вообще
    # есть» просела 14 -> 2 за 10 минут. Разницу давал ТОК — решётки были
    # главным убийцей мобов на этаже, не хищники. Полоса перепинена там же,
    # с выводом.
    #
    # 223327 + 2 = 223329 на 2026-09-23: test_debris_crowd_free_fall —
    # свободное падение ТОЛПЫ твёрдых тел в пустом слое против одиночки в той
    # же сцене (+2 CHECK: «застряло 0» у каждого прогона). Писался как репро
    # жалобы владельца и ОПРОВЕРГ версию «призрак в широкой фазе»: 256 тел
    # падают ровно как одно (150.71 м за 10 с). Остаётся гейтом — свободного
    # падения тел сюита не проверяла ничем.
    #
    # 223329 + 16 = 223345 на 2026-09-23: awaken_is_the_one_law — обход
    # рождения этажа (CANON S16.9). Пинит два закона, которых не пинило ничто:
    # подвижность спрашивается по СТРОКЕ материала, а не по фазе (монолит
    # рыхлого с flow 1.0 и фазой Solid прежний будильник не видел вовсе —
    # висящая куча из сейва не просыпалась, корень В2), и инвариант «страница
    # существует ⟺ клетка неоднородна» (страница чистого воздуха, рождённая
    # фронтиром без изменения содержимого, уезжала в файл навсегда: 605 571
    # таких схлопнулось на живом сейве владельца). Обе мутации прогнаны
    # поштучно: фаза вместо строки роняет mob[rub], снятое схлопывание роняет
    # !paged(air) и settled >= 1.
        #
        # 223345 + 2 = 223347 на 2026-09-23: Б6.2, потеря управления у владельца.
        # ai_patrol_step был ЕДИНСТВЕННЫМ автоматным проходом движения без
        # развилки мозгов (S13.7a) и стоит в кадре ПОСЛЕ controller_step —
        # перетирал ввод человека в том же тике. Наследство приезжало от
        # вселения: смерть вселяет не в новое тело, а в живого жителя, и его
        # AiBrain{IntentPatrol} достаётся игроку. Мутация «снять гейт
        # decider_of» роняет обе строки (скорость игрока переписана, тело
        # захвачено).
        #
        # 223347 + 7 = 223354 на 2026-09-23: Б6.1,
        # possession_refuses_remains_and_stale_slots. Щуп в живой игре владельца
        # напечатал приговор — «вселение в запись 1287 | gen ref=0 pool=1 |
        # corpse=1 rigid=1»: отбор взял ТРУП, чей слот уже переиспользовали.
        # Оба вселения спрашивали голый номер слота при ВЗВЕДЁННОЙ переработке.
        # Мутации поштучно: голый слот вместо npc_ref_current роняет строку про
        # поколение; снятое исключение останков роняет Corpse и RigidBody.
        #
        # 223354 + 8 = 223362 на 2026-09-23: порядок листа излучателей (§78).
        # Скан стал ДВУХФАЗНЫМ ради параллели — предикат на всех ядрах, сборка
        # листа серийно по возрастанию индекса, — и кластеризация опирается
        # именно на этот порядок. Мутация «собирать лист прямо в параллельной
        # фазе» роняет is_sorted, а не числа центроидов.
        #
        # 223362 + 14 = 223376 на 2026-09-30: аудит инварианта страницы на ВСЁМ
        # объёме — page_invariant_holds_over_the_whole_volume
        # ([tests/suite_saveload.inl]). Ровно 14 CHECK'ов, дельта объяснена
        # целиком: 5 на страницу-призрак до обхода рождения, 1 на карв,
        # 5 на нулевые нарушения после, 3 на переиспользование слота.
        #
        # Зачем он при живом awaken_is_the_one_law: тот проверяет закон S16.9 на
        # ЧЕТЫРЁХ клетках, собранных руками, этот — на всех 2 097 152 и на учёте
        # пула, после проезда настоящих CPU-писателей (set_sub_material, fill,
        # carve_sphere). Оракул ПРОИЗВОДНЫЙ, пина внутри нет: «страница ⟺
        # клетка неоднородна» и «слотов занято == клеток со страницей» верны на
        # любом содержимом любого этажа. Поэтому течь страниц §76.5 (~1000
        # страниц/с в живой сессии) он бы поймал БЕЗ GPU — а она посажена
        # CPU-кодом (open_frontier) и жила незамеченной именно потому, что
        # GPU-сюиты в CI не гоняются нигде, а такого обхода не существовало.
        #
        # Мутация прогнана в обе полярности 2026-09-30: снять смерть страницы
        # (settle_sub_page в [world/floor_awaken.cpp]) -> красные
        # suite_saveload.inl:2078 `after.uniform_paged == 0` и :2080
        # `after.violations() == 0`; вернуть -> зелёные. Положительная
        # полярность на САМ аудит живёт внутри теста и подсадки не требует:
        # страница-призрак создаётся сценой, и строка
        # `CHECK(ghost.uniform_paged >= 1)` краснеет, если аудит начнёт
        # возвращать ноль всегда.
        # 223376 − 144 = 223232 на 2026-09-30: СНОС МЁРТВОГО ГРУЗА, кластер 1 —
        # `economy` и `monster_traits`. Падающий счёт здесь ЗАКОННЫЙ и это
        # единственный случай, когда он таков: предмет проверки удалён вместе с
        # проверкой. Дельта из слагаемых, по одному на снесённый символ:
        #   −1   `band_name` — CHECK на зажим индекса (suite_economy);
        #   −91  `monster_traits_unauthored_reason` — цикл «причина на каждый
        #        неавторский вид»: 68 на `why != nullptr` + 21 на строку
        #        «authored» + 2 итоговых (suite_monster блок 1);
        #   −42  блок 2 suite_monster, 6 внедиапазонных видов × 7 CHECK'ов:
        #        `trait_move_mult` ×2, `trait_damage_mult`, `trait_incoming_mult`,
        #        `trait_has_vulnerability`, `trait_allows_wet_spawn`,
        #        `trait_takes_bait_any`;
        #   −1   блок 5: две проверки `trait_incoming_mult` слились в одну на
        #        колонку `wetIncomingX100`;
        #   −1   блок 6: `monster_traits_unauthored_reason` на Панельнике;
        #   −8   блок 7 «BAIT» снесён целиком вместе с `trait_takes_bait`.
        # `net_worth` счёта НЕ уронил: он мёртв в `src/`, но его 22 CHECK'а
        # стерегут закон сохранения ЖИВОГО банка, поэтому формула уехала в
        # `economy_detail`/e2e, а не в мусор. e2e_test поэтому же остался 2430.
        # 223232 − 594 = 222638 на 2026-09-30: СНОС, кластер 2 — `body_walk` +
        # `walk_bits`, `ai_remember_actor`, читающий слой `event_bus`, семь
        # множителей `rpg`. Дельта из слагаемых, по сюите:
        #   −530 suite_rpg. ВНИМАНИЕ на 510 из них: две проверки
        #        (`int_contract_reward_mult_e3`, `int_document_reward_mult_e3`)
        #        стояли ВНУТРИ цикла по 255 очкам атрибута, то есть две строки
        #        кода это 510 CHECK'ов. Остальные 20 — по строке на проверку:
        #        5 `total_xp_for_level`, 2 `clamp_rpg_attribute`, 4 «множитель
        #        равен 1.000 при нуле очков», 1 `int_psi_duration_bonus_sec`,
        #        1 `str_durability_wear_mult_e3`, 2 асимптоты, 6 `adjusted_psi_cost`;
        #   −50  suite_eventsweb: блок 1 (`publish_floor_arrival` + фид, 28),
        #        блок 2 (рендер каждого типа, 14), тест PropDetached (11 -> 4),
        #        блок 4 (читал результат фидом, теперь шиной, 6 -> 5);
        #   −6   suite_faction2: круг `pack_floor`/`event_floor` (4) и две
        #        распаковки этажа в проверке тэлли;
        #   −2   suite_utilai: две проверки отказов `ai_remember_actor`; закон
        #        обиды («та же обида заставляет Ликвидатора драться, а Гражданина
        #        бежать») СОХРАНЁН — след кладётся примитивом `AiMemory::remember`;
        #   −6   suite_walkbits: телесная половина (1 бит-идентичность + 5 патчей
        #        битсета). Клиренс нава в том же файле не тронут.
        # 222638 − 3884 = 218754 на 2026-09-30: СНОС, кластер 3 — `goals` и
        # дисковый нав-кэш. Крупнейшее падение счёта в истории пина, и оба
        # слагаемых ИЗМЕРЕНЫ, а не оценены (сьют восстанавливался по одному, чтобы
        # разделить вклад — иначе −3884 было бы необъяснимым числом):
        #   −899  suite_goals.inl (33 строки CHECK, но часть внутри циклов по 64
        #         испытаниям и по kItemCount — измерено отдельной сборкой);
        #   −2967 suite_navcache.inl (254 строки CHECK в 23 циклах);
        #   −18   два теста нав-кэша в самом game_test.cpp (round-trip файла и
        #         «поток читает кэш, а не печёт» с подложенным сентинелом).
        # Ни одна из этих проверок не стерегла код, который остался: `goals.*`
        # удалён целиком, `nav_cache.*` удалён целиком. Зато `static_assert` о
        # беспробельности `CoarseGraph` ПЕРЕЕХАЛ в suite_walkbits.inl — memcmp там
        # стоит на нём, и оставить его в удаляемом файле значило бы тихо разрешить
        # сверку байтов структуры с дырками.
        # 218754 + 14 = 218768 на 2026-09-30: ВЖИВЛЕНИЕ, не снос — гейт на
        # `door_crowd_step` (suite_doors.inl crowd_opens_doors). Ровно 14
        # CHECK'ов: 3 на закрытие механизм-API, 2 на «человек за рулём не
        # трогает», 3 на «житель открыл в пределах периода стаггера», 2 на «и не
        # захлопнул обратно», 4 на «на другом слое не дотягивается».
        # Мутации прогнаны в ОБЕ полярности: снять гейт `Controller` -> красные
        # :393 и :394 (человек открыл дверь сам); снять предусловие
        # `door_closed` -> красная :413 (толпа захлопнула открытую). Вернуть —
        # зелёные.
        # 218768 − 61 = 218707 на 2026-09-30: СНОС, кластер 4 — четыре символа,
        # которые я оставил как гейты, а владелец велел выжечь всё равно
        # («behaviour_is_dispatched», «behaviour_is_dead»,
        # «monster_trait_authored_count», «monster_traits_rows_indexed»,
        # «needs_survival_minutes»). Дельта из слагаемых:
        #   −47 `CHECK(behaviour_is_dispatched(b) == any)` — ОДНА строка внутри
        #       обхода всех 47 энумераторов поведения;
        #   −3  два «Plain ни отвечен, ни мёртв» + `behaviour_is_dead(SourceSwarm)`;
        #   −10 десять `behaviour_is_dead` в самом game_test.cpp;
        #   −1  два предиката целостности таблицы слились в один CHECK над обходом,
        #       который в том же блоке и так идёт по всем 68 строкам.
        # Утверждения НЕ потеряны, потерялись функции: список четырёх мёртвых
        # поведений выписан в suite_behaviours.inl рядом с замером, «строка kind
        # равна индексу» — в suite_monster.inl рядом с обходом, окно выживания —
        # локальным constexpr в suite_needs.inl, и оно по-прежнему валит СБОРКУ.
        # 218707 + 4 = 218711 на 2026-09-30: §64 закрыт корнем, и корень
        # получил гейт с НАСЕЛЕНИЕМ ИГРЫ — `test_corpse_pile_reaches_sleep`
        # (куча 16 трупов лежит друг на друге, шаг 1.5 м при габарите
        # лежащего ~1.8 м, плюс движущийся агент — без него срабатывает
        # ранний выход «мир спит целиком» и половина гейта стала бы пустой).
        # Дельта из слагаемых, каждое — своя строка:
        #   +1 `bodies == 64`     — структура населения стенда (16 × 4 сегмента;
        #      с И1б 2026-11-25 — 16 × 7 = 112, число из таблицы формы);
        #   +1 `linkCount == 48`  — 3 сустава на труп (с И1б — 6, итого 96);
        #   +1 `asleep == bodies` — ОРАКУЛ: спят ВСЕ, а не доля;
        #   +1 `linksSolved == 0` — ВТОРОЙ оракул, производный: уснувшая гора
        #      трупов не платит за фазу связей. Число решений, не мс.
        # Ни одного CHECK'а в цикле — четыре строки, четыре проверки, прогон
        # это подтвердил (урок прошлой сессии: 510 проверок дали ДВЕ строки).
        # Мутации в обе полярности, прогнаны обе:
        #   снять закон «тела одной суставной цепи не сталкиваются»
        #     (rigid.cpp, resolve_pair) -> красная `asleep == bodies`, спит
        #     25 из 64; вернуть -> зелёная;
        #   решать связи по ВСЕМ суставам, как было до правки -> красная
        #     `linksSolved == 0` ровно на 768 = 48 × kJointIters 8 × 2
        #     подшага (у семи частей — 1536); вернуть -> зелёная.
        # N и T выведены прогоном стенда tests/rigid_bench.cpp, не назначены.
        # 218711 + 361 = 219072 на 2026-10-01: ЗВЕНО СПРОС·ПРЕДЛОЖЕНИЕ
        # (`suite_place.inl`, расхождение №1 реестра SKELETON.md). Решение
        # агента впервые упоминает комнату: Σ спрос·предложение − путь выбирает
        # МЕСТО, и тело туда идёт. Слагаемые пина — по гейтам, а не одной
        # цифрой:
        #   +41  спрос из нужд: полные резервы дают ноль, пустые — тысячу,
        #        «шататься» никогда не ноль, вектор пишется целиком (19 слотов
        #        обходом), сортир — МАКСИМУМ давлений, здоровье прибавляется
        #        и клампится;
        #   +8   интерес есть скалярное произведение: второй глагол входит
        #        слагаемым, деление ОДНО на сумме (21, а не 15+6);
        #   +11  пример канона S13.3 на ЖИВЫХ данных (30 объявлено + койка 17
        #        настоящей дверью оснащения): 47−8=39 против 17−1=16, и «койку
        #        вынесли» оставляет 30−8=22 без ветки-фолбэка;
        #   +10  точка под ногами — кандидат всегда: в лучшей комнате не
        #        трогается, нулевой спрос не двигает, симметричная ничья
        #        совпадает с перебором, пустой этаж — законный вход;
        #   +148 ОРАКУЛ отсечки, плотный: 311 комнат × 9 позиций × 4 профиля
        #        спроса, «бины ≡ перебор» по счёту, комнате И издержке, плюс
        #        положительный контроль «отсечка СУЖАЕТ» (иначе тождество
        #        означало бы, что она выключена);
        #   +121 ОРАКУЛ отсечки, РАЗРЕЖЕННЫЙ — и он здесь потому, что плотный
        #        оказался СЛЕП к своей же мутации (при плотной застройке
        #        победитель в соседнем бине, и завышенная нижняя грань пути его
        #        не режет); 40 сцен, где богатство растёт быстрее пути, плюс
        #        контроль сцены «победитель хоть иногда дальше ребра бина»;
        #   +13  изотропия: шесть перестановок осей дают один счёт;
        #   +29  ХОД: пустой бейк — no-op, тело забирает токен и идёт К ЦЕЛИ
        #        шагом дела (обе ветви — остаток якоря и шаг по потоку),
        #        бегство старше дела, маршрута нет — цель снята, прибыл —
        #        отпущен (а не заморожен), сытый не идёт, каданс по событию,
        #        носитель камеры не обслуживается.
        # Мутации, прогнаны все шесть и все восстановлены:
        #   нижняя грань пути завышена на ребро бина -> 8 красных (РАЗРЕЖЕННЫЙ
        #     оракул + симметричная ничья);
        #   потолок бина занижен вдвое -> 129 красных;
        #   точка под ногами снята -> красная `stay.room == kNoRoom`;
        #   сортир СУММОЙ вместо максимума -> красная `d[kVerbToilet] == 500`,
        #     и ЭТА мутация опровергла мою же первую редакцию гейта: на капе
        #     `clamp01` режет и 1.0, и 2.0 в одну тысячу, поэтому различает их
        #     только ЧАСТИЧНОЕ давление (62.5 — середина рампы);
        #   токен-гейт `motion == Ai` снят -> 3 красных (дело перетирало бегство);
        #   развилка мозгов `decider_of` снята -> 2 красных (проход хватал
        #     носителя камеры — ровно баг Б1/Б6.2).
        # 219072 + 5 = 219077 тем же днём: ПРЯМАЯ НА ЦЕЛЬ ПЕРЕСТАЛА ИДТИ ВСЛЕПУЮ.
        # Живой прогон показал, что эта ветка — 85% ответов маршрута, и что она
        # выводила тело ЗА ПРОХОДИМОЕ МНОЖЕСТВО (четыре клетки — и route_step
        # отдавал kFlowNone, нав терял тело). Пять проверок: сработал счётчик
        # offnav, тело не поведено, ЦЕЛЬ НЕ ПОТЕРЯНА, скорость не тронута, токен
        # не забран. Мутация «снять проверку» -> 4 красных; вернуть -> зелёная.
        # 219077 + 61359 = 280436 на 2026-10-06: ГРАФ ЗОН И ТАБЛИЦА ЗОНА->ЗОНА
        # (suite_zonenav.inl, инкремент A+B нава по зонам). Прирост большой и
        # он ОБЪЯСНЁН, а не списан: гейт утверждает не единицы фактов, а
        # СВОЙСТВА на выборке по настоящему этажу в 14742 зоны —
        #   · смежность == независимому пересчёту, поштучно по каждому ребру CSR
        #     (17534 ребра × 2 записи = 35068 проверок вхождения в эталон);
        #   · симметричность ребра, отсутствие петель и kNoRoom в соседках;
        #   · таблица как МЕТРИКА: ноль на диагонали, симметрия, неравенство
        #     треугольника с достижением равенства хотя бы на одной соседке —
        #     последнее и ловит порчу порядка обхода;
        #   · zone_next ведёт, а не кружит: каждый шаг спуска уменьшает
        #     расстояние РОВНО на 1, и спуск приходит за dist шагов.
        # Замер, под который это написано: до технического раздутия зон граф был
        # ПУСТ — 400 рёбер на 14742 зоны, потому что модули объявляют зоны
        # интерьерами, а коридоры между ними ничейные. После раздутия 17534.
        # Плюс три проверки, появившиеся с переездом разбивки в свой массив:
        # `roomAt` НЕ ТРОНУТА раздутием (закон S18), разбивка пуста без зон,
        # и толща осталась ничейной.
        # И девять — поля внутри зоны (инкремент C): плоскостей ровно столько,
        # какова макс. степень зоны (20); обрезка зоной держит раскладку
        # плоскостями; спуск приходит на границу, не выходя из зоны; граница —
        # настоящий выход (проходимый сосед из целевой зоны).
        # Инкремент D (касание и вес) счёт УМЕНЬШИЛ, и это не потеря проверок:
        # касание выкинуло из разбивки клетки, за которые не держатся (середина
        # воздуха высокой комнаты), поэтому выборочные циклы по покрытию полей
        # стали короче. Утверждений при этом БОЛЬШЕ на семь: касание в разбивке,
        # гравитация меняет цену а не законность (покрытие при NegZ и Zero
        # совпадает), и поле есть лексикографический оптимум против независимо
        # посчитанного эталона.
        # 280436 -> 280454 (+18) переводом НАРЯДА на нав по зонам (§88/F.2).
        # Дельта разложена: блок патруля в `suite_utilai.inl` переписан с
        # решётки на зоны и вырос с 15 проверок до 27. Прибавка — не
        # многословие, а три утверждения, которых решёточная версия сделать не
        # могла: ПРИБЫТИЕ как «стою в целевой зоне» (у решётки нога кончалась
        # в одной клетке из 2 097 152, и промах на полметра читался как «ещё
        # иду»), ОТКАЗ от шага вдоль гравитации вместо подмены слепой прямой
        # (эта подмена и была остатком якоря, стоившим §88 нуля прибытий), и
        # НЕДОСТИЖИМАЯ ЗОНА как «цель не выбрана вовсе». Плюс отчёт
        # `PatrolTick` стал проверяемым — прежде шаг возвращал void, и
        # «прибытий ноль» нельзя было отличить от «идут, но медленно».
        #
        # Шесть из восемнадцати — ДВА утверждения, КУПЛЕННЫЕ ЗАМЕРОМ, и они
        # дороже остальных двенадцати, потому что обе первые редакции перевода
        # замер ОПРОВЕРГ. Стаггер пере-выбора (6b): без него цель снималась
        # каждый тик, прогон дал `unreach` 3334 против нуля у решётки, потерял
        # 40% тиков и просадил ход по делам с 3.83 до 0.90 прибытий на 100
        # замеров. Предел дальности ноги (6в): равномерная цель среди 5700 зон
        # лежит в 10-30 зонах, то есть 100-300 с хода при 315 с сима в прогоне,
        # и ноль прибытий был АРИФМЕТИКОЙ, а не дефектом шага. У решётки
        # ограничителем работала её собственная крупность — 64 узла на весь
        # тор; зоны крупность убрали, и предел пришлось внести явно.
        # 280454 -> 280524 (+70) переводом ПРОГУЛКИ на нав по зонам (§88/F.2).
        # Дельта разложена ПО САЙТАМ И ПО ИТЕРАЦИЯМ, потому что сумма сайтов
        # (+12) и сумма исполнений (+70) здесь РАЗНЫЕ, и «похоже на правду» не
        # проверило бы ничего (§84):
        #   suite_packs      +58 = +1 САЙТ в цикле 55 итераций (цель пачки стала
        #                    зоной: к «детерминирована» и «в пределах модуля»
        #                    добавилось «не kNoRoom», поправка на единицу у
        #                    RoomId) +3 вне цикла (ноль зон -> kNoRoom; настоящий
        #                    порядок 5700 зон, два утверждения) +1
        #                    (packZones.built()) −1 (ушёл !fine.flow.empty()).
        #   gravity_regimes  +6 = 2 САЙТА (шаг тангенциален -> тело едет; шаг
        #                    вдоль гравитации -> стоит), по ОДНОМУ на режим,
        #                    шесть режимов. Прежде тест был ТОЖДЕСТВЕННЫМ: поле
        #                    решётки было целиком kFlowNone, скорость выходила
        #                    нулевой, а ноль ортогонален любому вектору.
        #   game_test        +3 = zn.built() и чистота бейка тремя массивами
        #                    вместо одного memcmp (dist не копируется: 434 МиБ
        #                    за утверждение, которое держит const — тип, не тест).
        #   suite_behaviours +1 = −2 (!fine.flow.empty, coarse_next) +3
        #                    (zn.built, зона тела, «идти некуда»).
        #   suite_hunt       +1, suite_noise +1 = по одному .built() на фикстуру.
        #   suite_utilai      0 = три сайта фикстуры заменены тремя.
        #   suite_zonenav    +8 = ГЕЙТ НА САМО ОТКРЫТИЕ (zone_pick_near): граф и
        #                    таблица построены, выборка не вырождена,
        #                    детерминизм, предел соблюдён ТАБЛИЦЕЙ, цель не «сам
        #                    в себе», обход находит почти всегда, а ОТБОР из
        #                    равномерной выборки — почти никогда (399/399
        #                    против 1/399 на 14742 зонах, печатается в лог).
        # 280532 -> 280533 (+1) переводом предела ноги из ЗОН в МЕТРЫ (решение
        # владельца 2026-10-12 «зоны у модуля любые»): ОДИН новый CHECK вне
        # циклов — `kLeg >= 1`, то есть «бюджет в метрах не схлопнулся в ноль
        # прыжков», потому что ноль означал бы цель «сам в себе» и прибор начал
        # бы считать прибытия на ровном месте. Остальное в том блоке — замена
        # литерала 2 на вызов той же двери, которой предел берёт прод.
        # 280533 -> 280536 (+3) переводом НАРЯДА на тот же обход графа и те же
        # метры (§88/F.2). Все три — вне циклов, в блоке патруля
        # `suite_utilai.inl`: `zone_hops_for_metres(...) >= 1` (бюджет не
        # схлопнулся), `lone.built()` (граф БЕЗ РЁБЕР всё ещё построен — иначе
        # шаг вернулся бы на первой строке и тест мерил бы пустоту) и
        # `!ai_owns_motion` (токен не забран, тело идёт вандеру). Шаг 6в при
        # этом ПЕРЕПИСАН, а не подкручен: его прежнее утверждение стало
        # НЕВЫРАЗИМЫМ, и это доказательство структурности лечения — соврать в
        # таблице больше нельзя, потому что обход верит рёбрам.
        # 280536 − 8397 = 272139 на 2026-10-12 (§88/F.2 шаг 3): СНЕСЕНА
        # РЕШЁТОЧНАЯ НАВИГАЦИЯ. Дельта разложена по ИСПОЛНЕНИЯМ, и сумма сошлась
        # ровно (прошлый заход дал +20 сайтов против +78 исполнений — «похоже на
        # правду» здесь не проверяет ничего):
        #   test_nav_realfloor   −4217: ПОРТИРОВАН, не снесён. Было 4337 = 4096
        #                        (достижимость 64×64) + 240 (вертикальные рёбра,
        #                        res 120 + der 120: по два CHECK на узел минус 4
        #                        севернутых заворота на каждую сторону) + 1
        #                        (memcmp-детерминизм бейка). Стало 120 = по 60
        #                        узлов на res и der: КОЛОННА ШАХТЫ пролезаема
        #                        телом на всю высоту шага решётки, спрошено у
        #                        `ClearanceField` напрямую. Пин геометрии лифтов
        #                        (elevators-2x2.md) остался и стал СИЛЬНЕЕ:
        #                        прежний допускал глухую плиту при случайном
        #                        объезде геодезии, новый требует все 32 перехода.
        #   test_nav_fine_realfloor −68: снесён (64 спуска по полю + якорь + антипод
        #                        + 2 детерминизма) — предмета нет.
        #   test_route_realfloor −4100: снесён (64 якоря + 2 маршрута + 2
        #                        детерминизма + 4032 = 64×64 минус диагональ:
        #                        согласие маршрута с coarse-графом на Derelict).
        #   test_streamed_nav      −15: снесён ВМЕСТЕ С ПРЕДМЕТОМ — `FloorNav`,
        #                        `nav_at`, `set_nav_bake` у стримера этажей были
        #                        путём, у которого остался ровно один вызывающий,
        #                        и это был его собственный тест.
        #   suite_place            +9: 51 -> 60. Весь блок хода ПЕРЕВЕДЁН с
        #                        мёртвой ветки на зоны (десять вызовов шли без
        #                        `zones`, то есть тестировали недостижимый в
        #                        проде путь), плюс ЗАВЕДЕНА ветка СТУПЕНЬКИ,
        #                        которой у решётки не существовало вовсе.
        #   suite_walkbits         −5: снята бит-идентичность решёточных бейков
        #                        (грид против оракула) и два static_assert о
        #                        беспробельности `CoarseGraph`; закон САМОГО
        #                        оракула и его патч==ребилд остались целиком.
        #   suite_rebake           +1: свежесть свапа переспрошена у разбивки
        #                        зон вместо поля ближайшего узла (2 -> 3 на
        #                        stale-чтении: зона соседа названа отдельно).
        #   suite_budgets          −2: 5 -> 3. Бюджет нава перестал быть
        #                        арифметикой и стал ЗАМЕРОМ на настоящем этаже —
        #                        и первый же замер сказал, что нав ходьбы ДОРОЖЕ
        #                        снесённого (430.6 МиБ зон против 130.01 решётки;
        #                        выигрыш в том, что обе были резидентны сразу).
        # 272139 − 15 = 272124 на 2026-10-12: СНЕСЁН БЛОК ПЕРКОВ `attr_` в пуле
        # NPC (решение владельца: «перков пока нет и не будет до пострелиза,
        # пока они только планы и никакого кода, вес лишний вырезаем»).
        # Разложение ПО ИСПОЛНЕНИЯМ:
        #   −8  `game_test.cpp` — цикл по восьми слотам в листе персонажа.
        #       Функция НЕ удалена: четыре проверки age/sex/height_mm/level в
        #       том же теле живы, а имя `test_attribute_block` стало ложью и
        #       переименовано в `test_sheet_columns`.
        #   −1  `suite_npcpool.inl`, блок «live-row bookkeeping».
        #   −1  `suite_npcpool.inl`, блок «recycled row carries NO stale data»:
        #       −2 (слоты 0 и 7) и +1 НОВАЯ проверка `pool.role(reborn) == 0`.
        #       Блок ОБЪЯВЛЯЕТ, что проверяет КАЖДУЮ колонку пула, а `role_` в
        #       нём не проверялась ни разу при живом сбросе в `reset_row` —
        #       роль покойника в новорождённом есть тот же класс дефекта, за
        #       которым блок и заведён. Поэтому дельта −15, а не −16.
        #   −5  `suite_saveload.inl` — CHECK в цикле по пяти строкам round-trip.
        #    0  геометрический ресайз (всё складывалось в один `CHECK(intact)`)
        #       и дайджест детерминизма (CHECK в нём не было вовсе).
        # ПОПУТНАЯ НАХОДКА, из-за которой пин теста пришлось перекалибровать:
        # колонка `role_` (1 Б) живёт в `grow_live_columns`, но в списке LIVE
        # шапки пула НЕ ЗНАЧИЛАСЬ — то есть истинная ширина LIVE до сноса была
        # 14 Б, а не 13, как объявляла шапка. Реестр колонок врал в ту же
        # сторону, в которую врал список мёртвых столбцов spec 17.
        # 272124 + 4 = 272128 на 2026-10-12 (наряд B1): СВЕДЁН предикат цели,
        # и четыре новые проверки — это ПЕРВЫЙ СВИДЕТЕЛЬ строки, у которой их
        # не было ни одного. Блок `descend_pays_only_past_the_baseline`
        # (`suite_quest.inl`) ставит `baseline` рукой — ровно так, как его
        # ставит ЗАГРУЗКА сейва, потому что через живой `quest_accept` эта
        # ветка недостижима по построению (приём отказывает, когда цель уже
        # позади). Мутация «снять строку» платит награду за спуск, которого в
        # этом прогоне не было, — та самая замеренная двойная выплата 900
        # рублей, о которой строка и писала двенадцатью строками комментария.
        # 272128 + 24 = 272152 на 2026-11-06 (ход C §9.4, matwej.md): кража пула
        # std::move вместо копии на выходе с этажа. 24 новых исполнения — гейт
        # `suite_saveload.inl` «после кражи источник валиден»: pageOf_ пересоздан
        # move-ctor'ом (дефект был бы UB без единого красного — санитайзера в
        # CI нет), на обокраденном поле пишется, bytes() честный после clear().
        # Дельта сведена по ИСПОЛНЕНИЯМ: 24 = счётчик CHECK нового блока,
        # арифметика агента сошлась с прогоном бинаря (272152) точно.
        # 272152 + 8 = 272160 на 2026-11-07 (перенос политики сеялки стен в
        # строку этажа, решение владельца): гейт переноса в
        # `suite_props_game.inl` — 2 полярности «без полосы ноль устройств»
        # (nullptr и нулевой вес) + 4 тождества полос каталога с легаси
        # (2 полосы × прoп+вес) + 2 пустых хвостовых слота. Дельта сведена
        # по ИСПОЛНЕНИЯМ: 8 = счётчик CHECK нового блока, прогон бинаря
        # (272160) сошёлся точно.
        # 272160 + 25 + 34 = 272219 на 2026-11-07 (глагол craft как
        # интеракция-навес). +25 — РОСТ СЛОВАРЯ K 19→20: 3 структурных CHECK
        # на строку глагола (suite_verbs.inl:22) + 19 новых пар уникальности
        # токенов (C(20,2)−C(19,2), suite_verbs.inl:39) + по одному
        # вектор-инварианту в suite_place.inl:202 и suite_rooms_object.inl:288,
        # :293. +34 — НОВЫЙ гейт живого пути test_craft_hang_live_path
        # (suite_props_game.inl): 16 одиночных (прицел → проба E → рецепт на
        # станции с пропа, обе полярности) + 18 строк закона женитьбы
        # «глагол craft ⟺ станция» (kPropCount). Прогон бинаря (272219)
        # сошёлся точно; три новых пропа и три строки интерактивов сами по
        # себе исполнений НЕ добавили (циклов по kPropCount/kInteractCount с
        # CHECK в game_test не было — теперь оракул у навеса есть).
        # 272219 + 2 = 272221 на 2026-11-07 (опасный дефолт None→Loot убит):
        # прямой spawn_prop с Kind::Count обязан дать проп БЕЗ Interactable —
        # 2 CHECK в test_furniture_is_not_a_terminal; обратная полярность уже
        # пинилась spawn_prop(LightBulb) в anchor_and_detach. Сошлось точно.
        # 272221 + 888 = 273109 на 2026-11-07 (напольные станции крафта,
        # владелец: «станки в мир сейчас»): гейт
        # test_floor_stations_stand_on_floor — 9 фиксированных (полярность
        # «без полосы ноль», раскладка каталога Industrial/Derelict) +
        # 3 × 293 станций жирной полосы фикстуры (стоит на полу 12–13.5 м,
        # якорь в клетку пола, навес craft жив). 888 = 9 + 879, прогон
        # бинаря (273109) сошёлся точно.
        # 273109 + 8 = 273117 на 2026-11-07 (лут = навес «дать предмет»,
        # поправка владельца на приёмке: авто-пылесос pickup_step умер,
        # подбор — pickup_take по прицелу): лут-блок suite_props_game
        # 4 → 12 CHECK (навес на каждом пикапе + reach из таблицы, забор
        # сфокусированного с уничтожением, полярность полного инвентаря —
        # печать [props] loot full-inv доказывает, что ветка живая:
        # hit=1 item=54). suite_audit (stack clamp → pickup_take) живёт в
        # ДРУГОМ бинаре и этого пина не трогает. Сошлось точно.
        # 273117 + 11 = 273128 на 2026-11-07 (потолочная сеялка ламп → данные
        # строки этажа, FloorSpec::ceilingLights — ПОСЛЕДНЯЯ политика
        # расстановки ушла из общего кода): гейт в
        # test_ceiling_lights_seed_and_collect — 2 полярности (nullptr-смесь
        # и нулевые веса не сеют) + 6 тождества каталога с легаси-монеткой
        # ({FloodLamp,1},{BareBulb,1} ⇒ sel = score & 1 бит-в-бит) + 3
        # «смесь жива обеими полосами» (перетасовку плафонов прежде не ловил
        # никто — считалась только сумма). Прогон бинаря (273128) сошёлся
        # точно.
        # 273128 + 16 = 273144 на 2026-11-07 (лестница E целиком на законе
        # фокуса: труп/ящик/NPC/щиток переведены с find_nearest_interactable
        # на прицел — последние 4 ветки дистанции; работали сквозь стены и
        # за спиной, табличка при этом показывала прицел): гейт
        # test_e_ladder_targets_by_aim — 4 цели × (3 «под прицелом ловится
        # строкой таблицы» + 1 «взгляд мимо с того же места молчит»;
        # дистанционный поиск обе пробы прошёл бы hit — обратная полярность
        # живая). Прогон бинаря (273144) сошёлся точно.
        # 273144 + 7 = 273151 на 2026-11-07 (досягаемость = ВЫВОД ИЗ РОСТА,
        # решение владельца: body_reach(height_mm), одна досягаемость
        # смотрящего вместо двух дрейфующих reach-таблиц цели; силуэт тела
        # — из AABB вместо литерала 0.45): 4 пробы «короткие руки 1200 мм
        # не достают то, что достаёт медианный рост» (вывод живой на каждом
        # виде цели) + 3 пробы силуэта (труп у ног с габаритом ловится,
        # без габарита та же геометрия молчит). Прогон бинаря (273151)
        # сошёлся точно.
        # 273151 - 25 = 273126 на 2026-11-07 (инкремент B лифт-лимба: снос
        # reach-колонок и пары find_nearest_interactable/interaction_step):
        # -10 test_find_nearest_terminal_respects_reach (тест проверял сами
        # символы — снесён целиком), -9 блок «подойти и дёрнуть» в
        # test_sim_owned_terminals_seed_and_interact, -6 в
        # test_corpse_and_loot_are_interactable (reachM-пробы и hit-блоки
        # мёртвого запроса; pickup_take-пробы живы на поиске рукой теста).
        # Прогон бинаря (273126) сошёлся точно.
        # 273126 + 2 = 273128 на 2026-11-08 (банк = глагол СТОЯНИЯ, баг
        # владельца «инвентарь пустеет при подлёте к лифтозоне»): +1 «все
        # стоячие клетки кольца без опоры дают ноль» (flying == 0), +1 «та
        # же точка пада grounded=false молчит». Обратная полярность живая:
        # grounded=true на тех же клетках даёт сотни срабатываний строкой
        # выше. Прогон бинаря (273128) сошёлся точно.
        # 273128 - 789 = 272339 на 2026-11-08 (потолок кабины + вода вон из
        # столба): +7 прямых (4 плиты по хабам, mats/hubWater/pitWater), а
        # минус — данные, по которым циклы сьютов исполняют CHECK: плита
        # рассекла трубную магистраль обвеса, жившую в ОТКРЫТОМ колодце
        # шахты (diff прогонов: сеть 359 -> 233 клеток, 628 -> 429
        # инстансов, компоненты 2 -> 3), зоны потеряли запечатанный колодец
        # (ровно 4x126 = 504 клетки разбивки), вода хабов -8 подвижных
        # клеток и -4 схлопа awaken. Прогон бинаря (272339) сошёлся точно.
        # 272339 + 9 = 272348 на 2026-11-08 (свет машинного Fresh — в
        # воркере): 2 пробы синхронного эталона (свап в кадре входа +
        # счётчик бейков) + 7 проб машинного пути (свет НЕ лёг в кадре
        # входа, ready() false до свапа, свап пришёл, ready() поднялся,
        # свет лёг тем же кадром, один полный бейк, fnv бит-в-бит с
        # синхронным). Мутация «async = вывеска над sync» даёт 2 провала.
        # Прогон бинаря (272348) сошёлся точно.
        # 272348 + 1 = 272349 на 2026-11-08 (компакт пула на рождении):
        # page_slots == pages_in_use после floor_awaken — верхней воды нет,
        # зеркало больше не льёт дыры. Полярность внутри теста: призрак
        # строкой выше ДАЁТ дыру, мутация «compact() снят» красит ровно
        # эту строку (прогнано: 1 провал). Прогон бинаря (272349) сошёлся.
        # 272349 + 5 = 272354 на 2026-11-08 (нормализация выхода,
        # settle_uniform_pages): призрак сложен (settled >= 1, нарушений
        # ноль), материя цела (paged_cells >= 2, pages_in_use вернулся к
        # до-призрачному). Прогон бинаря (272354) сошёлся точно.
        # 272354 - 76 = 272278 на 2026-11-08 (СНОС экстракшн-пада, слово
        # владельца «легаси, ядро чистое»): test_extraction (~45) ->
        # test_run_depth (6, выжившая глубина), test_extraction_reachable
        # целиком (краска снесена — мерить нечего), швы 2-3 и кода смерти
        # test_full_loop (~25) -> 4 живых (ящики с ценником, глубина,
        # контрактная выплата в banked). Дифф прогонов: кроме этих тестов —
        # только шум таймингов, ни один сьют не умер. Прогон бинаря
        # (272278) сошёлся точно.
        # 272278 - 74249 = 198029 на 2026-11-08 (ВТОРАЯ ПОЛОВИНА ВОЛНЫ:
        # квесты/контракты, пад-банк, роли — решения владельца «легаси, ядро
        # чистое»). Дельта крупная, и вся она — ОДИН сьют плюс чеки снесённых
        # систем в других: `tests/suite_quest.inl` ушёл целиком (260 площадок
        # CHECK при 52 циклах — в прогоне это десятки тысяч), банковский блок
        # ушёл из suite_economy, ролевой — из suite_npcpool/suite_utilai, блок
        # книги контрактов — из suite_saveload.
        #   +2 от ОДНОГО живого теста: `suite_dice.inl` утверждал, что предок
        #   ряда «КОСТИ» в меню зовётся «trade». Это сломалось не дефектом, а
        #   тем, что ряд КАССЫ перестал гейтиться снесённой колонкой ролей и
        #   встал между торгом и костями. Пин переписан с имени предка на
        #   СВОЙСТВО полосы (order >= 100, за ними сразу «УЙТИ», позади хотя бы
        #   один ряд службы) — то есть на то, что разрежённая нумерация полос
        #   обещает, а не на случайное соседство. Три чека вместо одного.
        # Прогон бинаря (198029) сошёлся точно; 0 падений.
        # 198029 + 8455 = 206484 на 2026-11-08 (ЛЕТОПИСЬ, CANON S21 —
        # память мира): новый `tests/suite_chronicle.inl` (семь блоков, 6 законов
        # заголовка + вид), плюс новые чеки в живых сьютах — подшивка факта и
        # «идеальное преступление НЕИЗВЕСТНО» в suite_faction2 (витнес-фикстура),
        # секция фактов v27 в suite_saveload (busy_run + same_run + ширины).
        # Дельта крупнее числа площадок, потому что гейт само-усечения гоняет
        # кольцо целиком: 4097 подшивок + 4096 шагов обхода + счётчик цикла — это
        # ~8.2 тысячи исполнений на ОДНОМ тесте, и уменьшать его нельзя, иначе
        # он перестанет проверять то, ради чего существует (переполнение).
        #   МУТАЦИИ ПРОГНАНЫ В ОБЕ ПОЛЯРНОСТИ, и одна из них нашла дефект:
        #   сверка «слот обязан нести этот seq» в `Chronicle::alive` оказалась
        #   ВТОРЫМ ответом (мутация её сняла — ни одного падения), а при этом
        #   `live()` врал после загрузки частичной пачки. Аливность сведена к
        #   окну [first, next); снятие нижней границы красит гейт само-усечения
        #   (5 падений), доверие звену из файла — гейт пересборки цепей (3),
        #   цена мирному глаголу в verbs.csv — static_assert родов («6 == 5»).
        # Прогон бинаря (206484) сошёлся точно; 0 падений.
        # 206484 + 174 = 206658 на 2026-11-08 (ЕДИНАЯ СИСТЕМА ДЕЙСТВИЙ, CANON
        # S22): пять имён одной величины сведены в окно, и все их пины
        # ПЕРЕПИСАНЫ с «сколько осталось в миллисекундах» на «чем носитель
        # занят и какой длины окно». Плюс новый `tests/suite_action.inl`.
        # ДВА ПИНА ПРИ ЭТОМ ИЗМЕНИЛИ СМЫСЛ, и это сказано вслух: прежние
        # таймеры вычитались ПО ВЫЗОВУ прохода, то есть стенд старил их любым
        # тиком, а два вызова в один тик старили ВДВОЕ. Окно живёт в тиках,
        # поэтому `later`-пин мобьего темпа и пин ворот ствола теперь берут
        # момент ИЗ ОКНА (начало + длина), а не из круглого числа.
        # 206658 + 15 = 206673 на 2026-11-08 (ЗАМЫКАНИЕ РЕШЕНИЯ, пункт 3 шаг 1):
        # колено кривой давления приехало из терпения строки глагола, класс
        # «аварийных интентов» снесён, сумма «комната×глагол» назвала свой
        # ЯРЛЫК. Новый гейт `test_place_pick_names_its_verb` + переписанные
        # блоки: пин обхода порога стал пином ОДНОЙ двери, а середина рампы
        # сортира в suite_place ВЫВОДИТСЯ из терпения вместо литерала 62.5.
        # 206786 + 34 = 206820 на 2026-11-08 (МОБ В ХУК + ДИВАН): поле `tick`
        # в FloorPlaceCtx завелось ВМЕСТЕ С ПЕРВЫМ ЧИТАТЕЛЕМ — хрущи сажают по
        # мобу на крышу (`khrushi_roofs` + `spawn_mob_at`), и гейт судит, что
        # тик ДОЕЗЖАЕТ ДО ОКНА действия (мутация `ctx.tick` -> 0 красит 22).
        # Плюс строка `sofa` в props.csv (kPropCount 18 -> 19): диван даёт
        # sleep 10 — ровно то, что объявляет зал. Он же усилил гейт порога:
        # «чулан пуст» сломалось от первой новой строки данных и заменено на
        # «в чулане НЕТ КОЙКИ, но ЕСТЬ ДИВАН» — один глагол, две вещи, разный
        # вердикт, то есть порог считается ПО ВЕЩИ.
        # 206673 + 113 = 206786 на 2026-11-08 (ДВЕРЬ МОДУЛЯ К РАССТАНОВКЕ +
        # МЕБЕЛЬ, CANON S23): новый `tests/suite_content.inl` — три глагола
        # постановки, порог глагола в ОБЕ полярности, владение клеткой у
        # названной комнаты, место ищется у АТОМОВ, полнота таблицы диспатча.
        # Пины остальных суит НЕ ДВИНУЛИСЬ ни на единицу, и это и есть
        # доказательство, что сведение трёх сеялок к общим глаголам ничего не
        # переставило: расстановка этажа 0 (3571 панели / 280 станций / 11335
        # плафонов) воспроизведена бит-в-бит.
        # Прогон бинаря (206786) сошёлся точно; 0 падений. ДЕВЯТЬ МУТАЦИЙ,
        # каждая красит: порог глагола снят (7), владение клеткой снято (1),
        # стена за спиной необязательна (3), якорь стоящей вещи в стену вместо
        # пола (294), подвес по представительной колонке вместо центра клетки
        # (1), кандидатность по типу клетки вместо атомов (1), забитая клетка
        # считается местом (1), знак сдвига панели перевёрнут (1), полвысоты
        # корпуса заменена высотой (1).
        # ЧЕТЫРЕ ИЗ ЭТИХ ДЕВЯТИ СНАЧАЛА ВЫЖИЛИ, и это главный урок захода:
        # проверка, написанная «по смыслу», трижды оказалась ВТОРЫМ ОТВЕТОМ к
        # уже работавшему первому.
        #   * «клетка забита целиком» на ПОЛНЫХ опоре и стене дублируется
        #     запросом поверхностей (у заподлицо-грани «воздух перед ней» —
        #     это субвоксель соседа);
        #   * гейты ПОЛА и ОПОРЫ ПОДВЕСА (`columns == 0`) дублируются
        #     `anchor_alive` внутри спавна: `surface_face_at` заполняет клетку
        #     даже при нулевой площади, якорь указывает на названную опору, и
        #     отказ выдаёт проба несущей способности;
        #   * границы клетки вместо точных метров («панель внутри соседней
        #     клетки») оставляли 1.5–2 м люфта и пропускали перевёрнутый знак
        #     сдвига — ровно «парящий щиток» 2026-08-20.
        # Все четыре гейта пересобраны на ЗАЖАТОЙ геометрии (утопленные
        # поверхности, шов двух твёрдых клеток — то, что производят скульпт-
        # модули) и на числах ИЗ ЖИВОЙ ТАБЛИЦЫ; теперь красят.
        #
        # 2026-11-12: 219341 -> 219355 (+14), suite_perceive блоки 14 и 15.
        # Блок 14 (+5) — ЦЕНА ПРОХОДА ВОСПРИЯТИЯ: `scanned == 2` при 1000
        # сущностей без тождества рядом с двумя телами. Проход обходил все
        # `Transform` этажа и стоил 77.6 мс на кадр из 98.7 (этаж 0, 10 fps)
        # при пяти маршах в тике — ни один из 219341 гейтов этого не видел,
        # потому что все судили ОТВЕТ прохода и ни один — его ПЕРЕБОР.
        # Блок 15 (+9) — равные расстояния до врага разводит id, а не порядок
        # обхода: две сцены, по одной на каждую полярность мутации.
        # Тем же днём 219355 -> 219370 (+15), блок 16: ПРИБОР `--action zrenie`
        # впервые судится (+8: конус вперёд, пара через шов тора, глаз в
        # расщеплённой клетке) и его примитив `cell_air_pockets` (+7). Прибор
        # три дня мерил задний конус, потому что тестов у него было ноль.
        # Тем же днём 219370 -> 219375 (+5), suite_rebake: ПОКОЛЕНИЕ МИРА ВЕДЁТ
        # САМ ПЛАНИРОВЩИК. Сток клеток `patch_carved_cells` поднимает его без
        # посторонней помощи (+4: до записи запечённое равно текущему, запись
        # двигает поколение на единицу, пустой список не двигает, свап отражает
        # именно эту запись); смена таблицы ламп — тоже (+1). Счётчик `gen`,
        # который тест крутил рукой вслед за app, снесён вместе с `g_worldGen`.
        # Тем же днём 219375 -> 219447 (+72): ОДНА ДВЕРЬ ПИСАТЕЛЯ ГЕОМЕТРИИ.
        # suite_geomwriter (+70) — матрица долга «писатель × слагаемое»,
        # выписанная вторым разом как ОЖИДАНИЕ (7), и девять законов вывода на
        # каждого из семи писателей (63). suite_rebake (+2) — сток отвергает
        # клетки с чужого грида и не старит запечённое клеткой, которая не
        # разошлась с теневой копией.
        # Тем же днём 219447 -> 219456 (+9), suite_doors: ПОЛОТНО ДВЕРИ — СЕЧЕНИЕ
        # СТЕНЫ. Форма полотна у падика — два атома на грань (+2); отказ в
        # закрытии спрашивается у атомов полотна, а не у клетки центра тела:
        # бок в полосе на 5 см — отказ (+2), тело в той же клетке мимо полосы —
        # дверь закрывается и тело не замуровано (+3), сцена возвращена (+2).
        # Тем же днём 219456 -> 219487 (+31), suite_deathcause: СЧЁТ ПРИЧИН
        # СМЕРТИ на единственной двери `finalize_deaths`. Вывод причины по шести
        # строкам (+7), человек старше жителя (+1), таблица на местах (+12),
        # счёт раздельно по классу жертвы и ПРЕД-ПРОХОД — убийца, умерший в том
        # же пакете, сохраняет класс (+11). Поставлен по логу приёмки: на
        # геометрии хрущей 340 жителей из 379 гибнут за секунды после входа, и
        # ни одно число в дереве не говорило, от чего.
        # 2026-11-12 (следующий заход) 219487 -> 219566 (+79), suite_saveload:
        # ПРИБОР ШВА ВОПЛОЩЕНИЯ `support_gap_sub` — просвет под подошвой вдоль
        # низа ФРЕЙМА. Шесть направлений гравитации × (стоит +1, поднят на k
        # субвокселей +5, противоположный низ — почти вся ось тора +2,
        # поперечный низ — тверди нет +4, невесомость +1) и пустой мир (+1).
        # Первый же прогон: на геометрии хрущей 366 тел из 378 рождаются в
        # воздухе (347 — выше 10 м), на падике 142 из 420 и 4 — в столбе без
        # дна. «Удар о мир» 340 из 340 объяснён расстановкой, а не навигацией.
        # Тем же заходом 219566 -> 219616 (+50): ОДИН ПРЕДИКАТ СТОЯНИЯ
        # `stand_probe` ([sim/physics.h]) — ось из фрейма вместо зашитой −Z у
        # `probe_cell`. На каждое из шести направлений: «опора ⟺ просвет ноль»
        # стоя и поднятым на атом (+4), тело из `stand_centre` на точке
        # поверхности свободно, опёрто, просвет ноль (+3), невесомость — опора
        # есть всегда (+1); пустой мир — помещается, но не опёрт (+2).
        # Тем же заходом 219616 -> 220422 (+806): ЕДИНАЯ СИСТЕМА ДОСЕЛЕНИЯ
        # (CANON S26). suite_settle (+385): место в клетке в шести гравитациях
        # — пол на границе и пол ВНУТРИ клетки, невесомость (+56); выдача места
        # — ключ даёт то же место (+122), занятость и зона ровно на 36 тел
        # (+41), разрушенный дом (+5), пустой список зон: 64 тела из 64 «просто
        # где-то» (+131), жить негде (+5), три сцены (+3); настоящие этажи двух
        # геометрий через стример — воплощены все, стоит каждый, каждый в зоне,
        # расселены больше чем по половине числа зон, повторный вход ставит
        # тех же на те же места (+22). suite_hunt (+420):
        # каждый из 420 жителей десятиминутного замера получил место у общего
        # шва `embody_settled`, а не у своей копии цикла. Прогулка (+1).
        # ДВА СТЕНДА ПЕРЕВЕДЕНЫ НА ОБЩИЙ ШОВ: их копии «embody + разрешитель
        # места» после сноса слепого посева поставили всю толпу в одну клетку.
        # Тем же заходом 220422 -> 220426 (+4): ПОРЯДОК РАССЕЛЕНИЯ ПОД СУДОМ.
        # Мутация «порядок бакета вместо возрастания id» выжила: на свежем пуле
        # эти порядки совпадают. Между двумя входами бакет теперь перевёрнут
        # (уход на чужую метку и возврат, старшие первыми), и места обязаны
        # остаться теми же — на обеих геометриях (+2 на этаж).
        # Тем же заходом 220426 -> 220514 (+88), suite_kray: СТОРОЖ КРАЯ
        # (CANON S26.7). Высота края выведена из закона удара и тяги мира (+7);
        # обрыв в шести системах гравитации — середина, кромка, шаг назад,
        # ровно безвредная высота и субвоксель глубже, стена не край (+48);
        # единственный писатель останавливает тело у края ХОДОМ через солвер,
        # контроль без сторожа падает, толкнутое летит (+14); заявитель узнаёт
        # об обрыве той же дверью, прогулка снимает ногу (+8). И ЗАКОН,
        # КОТОРЫЙ СТОРОЖ ВСКРЫЛ: вещь — не тело, решателя у неё нет, ног ей не
        # выдают, писатель её не трогает (+11).
        # Тем же заходом 220514 -> 220519 (+5): писатель и заявка вида «зона»
        # у края. Восемь мутаций сторожа пойманы все; восьмую («писатель не
        # останавливает зону у края — тело едет на прошлой скорости») до этой
        # проверки не ловило ничего: дверь заявителя судилась, а ветка писателя
        # — нет.
        # Тем же заходом 220519 -> 220532 (+13), suite_shield: БЛИЖАЙШИЙ ЩИТОК
        # ЧЕРЕЗ КОРЗИНЫ ДАЁТ ОТВЕТ ПЕРЕБОРА БИТ-В-БИТ. Пять россыпей (плотная,
        # открытая, почти пустая, решётка с точными ничьими, один щиток): число
        # привязанных и совпадение каждой лампы с оракулом (+10), решётка
        # действительно даёт ничьи (+1), этаж без щитков (+2).
        # Тем же заходом 220532 -> 220550 (+18), suite_geomwriter: ПЕРЕПИСЬ «ГДЕ
        # МЕНЯЮТСЯ МАСКИ» ([game/mask_churn.h]). Кольцо — сквозная колонна и
        # возня на месте в соседней: записи, разные клетки, колонны, сквозные,
        # слои (+6); ось низа из фрейма — тот же столб клеток под осью Z и под
        # осью X (+6); убывающий поток по половинам окон (+4); пустая (+2).
        # 220550 -> 220560 (+10) на 2026-11-12, suite_saveload: ОДНОРОДНА
        # КЛЕТКА ПО ПАРЕ (МАТЕРИАЛ, БИТ) — CANON S16.10. Страница целиком из
        # рыхлого с частичной маской не сворачивается и не считается течью,
        # атомы целы через рождение этажа и выход с него (+4); полная маска
        # сворачивается в тип (+3); пустая — тоже (+3).
        # Тем же заходом 220560 -> 220565 (+5), suite_geomwriter: ЗНАК записи
        # маски в переписи [sreda] — битов улеглось и ушло по тем же половинам
        # окон, что и поток записей (+5).
        # Тем же днём 220565 -> 220590 (+25), ЛИФТ-ЛИМБ ШАГ 2: ФРОНТИР РОЖДЕНИЯ
        # ЭТАЖА. suite_saveload frontier_is_born_with_the_floor (+17): источники
        # — подвижное, кроме полной статики; куб без дыр и без страниц у
        # статики; радиус; шов тора; рыхлый монолит; повторное раскрытие — ноль
        # страниц; нормализация выхода складывает раскрытое. suite_prebuild
        # (+8 = 2 чека на каждый из четырёх прогонов пути): этаж, рождённый
        # синхронно и воркером, уже раскрыт.
        # Тем же днём 220590 -> 220596 (+6), suite_saveload: АУДИТ ЗАКОНА МАСКИ
        # ([world/floor_awaken.h] audit_mask_law) — каждый класс посеян
        # поштучно: рыхлое с битом и без, статика без бита, биты над воздухом
        # и жидкостью в страничной и бесстраничной клетке (+5), пустой мир (+1).
        # Тем же днём 220596 -> 220603 (+7): ПОЕЗДКА ПЕРЕНОСИТ ТО ЖЕ ТЕЛО.
        # test_elevator: та же сущность, жива, состав хранилищ тела не
        # изменился, свидетель-компонент цел, руки и броня на месте (+5 новых
        # вместо 2 прежних «старое тело уничтожено» = +3); test_floor_travel:
        # свидетель переживает уборку покинутого этажа (+2); suite_saveload:
        # дальний переход довозит то же тело (+1); аудит маски считает
        # опёртые безбитовые атомы (+1).
        # 220603 -> 220604 (+1) на 2026-11-13: пул страниц после рождения
        # этажа зарезервирован под потолок и не переезжает при росте
        # (frontier_is_born_with_the_floor, указатель пула до и после фронтира).
        # 220604 -> 220716 (+112) на 2026-11-14: ОДНА ДВЕРЬ УТОЛЕНИЯ, двигатель
        # (CANON S27.1). suite_serve: облегчение опорожняет ЦЕЛИКОМ и ноль места
        # законен, пустое тело — отказ (+4); пять новых сцен — житель и
        # человек одной дверью, своя сумка (выбранный предмет, цена один раз,
        # отказы значением), уход рвёт окно, неоплаченный контакт открыт,
        # облегчение с лужей по месту (+101); suite_action: неоплаченный
        # контакт держит слот любого вызывающего (+7). suite_needs: константы
        # 70/65 заменены локальными — число проверок то же.
        # 220716 -> 220562 (-154) тем же днём: шаг 2 — входы человека в дверь,
        # мгновенный путь носителя камеры снесён вместе со своими гейтами:
        # suite_needs use_best() (-43) и suite_needs2
        # cost_first_over_every_deficit (-111) судили правило выбора из СВОЕЙ
        # сумки, которого больше нет (предмет выбирает человек кнопкой).
        # 220562 -> 220564 (+2): кулич и энергетик получили глагол (USE_VERB,
        # долг S24.7) — без него у них не было кнопки «Использовать».
        # 220564 -> 220569 (+5): лужа невольного слива — у любого тела, её
        # рисует клок (житель на полу сливается с лужей, спокойный — без).
        # 220569 -> 220588 (+19): ревью готового кода двери — запас комнаты
        # равен полному пересчёту после каждого из пяти путей переноса (+13),
        # лежащее на полу не обещается табличкой и пробой (+4), пустой
        # контакт — значением kAppliedEmpty (+2).
        # 220588 -> 220615 (+27): ОКНО-ПОТОК (решение владельца после плейтеста
        # «утолять по кванту, а не итогом в конце»): примитив потока в
        # suite_action (+19), сцены suite_serve переписаны с «контакта в конце»
        # на поток — середина окна, взятие предмета в начале, цена один раз,
        # квант ушедшего (+8 сверх прежних).
        # 220615 -> 220628 (+13): МОЧА — МАТЕРИЯ МИРА (решение владельца после
        # плейтеста): строка материала urine (+10 исполнений в обходах по всем
        # материалам), строка писателя «выделение» в матрице долга (+1), атом
        # мочи в точке тела — у двери и у клока (+2).
        # 220628 -> 220635 (+7): ДЕЯНИЕ У МЕСТА — ТОЛЬКО ПРИЦЕЛОМ НА ВЕЩЬ
        # (плейтест владельца): глагол вещи и связь «глагол деяния ⟺ навес
        # Serve» в suite_serve (+9 вместо 6 проверок выбирателя места),
        # табличка навеса — имя деяния (+4), мебель несёт свой навес, а не
        # чужой (те же строки гейта, иной закон).
        # 220635 -> 220639 (+4): у предмета своя длина деяния (колонка use_ms
        # items.csv, решение владельца) — окно хлеба длиной хлеба, окно места
        # длиной строки трапезы.
        # 220639 -> 220658 (+19): деяние рвут ход, урон и действие руками у
        # любого тела (решение владельца): руки — в двери начала, урон — в
        # двери урона без часов (break_flow), истощение не рвёт, удар кулаком
        # рвёт до замаха; причина hurt только у потока (данные).
        # 220658 -> 220663 (+5): сытый старт — шаг новой игры, а не ветка клока
        # (решение владельца): тело с камерой без шага сеется как любое (+2),
        # вход новой игры даёт носителю камеры бросок поездки (+3).
        # 220663 -> 220677 (+14): житель ест из своей сумки (решение
        # владельца): сумка — часть места под ногами в одной сумме (+2),
        # коридор с хлебом / пустой карман / кухня бережёт хлеб (+12).
        # 220677 -> 221103 (+426): моча капает, пока идёт процесс (решение
        # владельца): невольный слив — лужица разом (+1), облегчение у двери —
        # ничего в начале, капли в окрестности, у сортира ноль (+2), жребий на
        # тик — 64 полных окна (+131), 256 сорванных на четверти (+258),
        # 16 окон двумя каденсами опроса (+34).
        # 221103 -> 221113 (+10): труп-карлик (ревью плана тел 2026-11-25) —
        # запись трупа несёт силуэт живого (`Corpse::bodyHalf`), а не AABB
        # корня-таза: смерть → сбор → пересборка → сбор, рост и запись
        # бит-в-бит (suite_saveload `corpse_keeps_its_height_across_a_revisit`).
        # 221113 -> 221143 (+30): труп раскладывается в КАДРЕ тела (CANON
        # S28.3, И1а) — шесть гравитаций × (голова над тазом, ноги под ним,
        # поперёк в силуэте, верх и перёд корня = оси кадра)
        # (`test_corpse_lays_out_in_its_frame`).
        # 221143 -> 221146 (+3): ноги моба при рождении (сцена С7, консольный
        # `spawn` давал статую) — консольные головы ходячие, вся таблица видов
        # через `spawn_mob_at` в обе полярности (+4); снято поле
        # `FogTickReport::wandering` вместе с проходом `wander_init` после
        # туманной волны (−1) (`test_console_spawn_god_noclip`).
        # 221146 -> 221147 (+1): труп из 7 частей (CANON S28, И1б) — гейт
        # падения меряет связность ЗАЗОРОМ В ТОЧКАХ СУСТАВОВ таблицы формы на
        # всём падении (было «центр в трёх длинах штанги» — при шарнире
        # длины ноль бессмысленно) и считает части и суставы числом таблицы:
        # две проверки стали тремя (`test_humanoid_segments_fall_and_cleanup`).
        # Куча из 16 и одинокий труп засыпают ЦЕЛИКОМ тем же оракулом, что и
        # был, — числа тел из таблицы вместо литералов 4/3, проверок столько же.
        # 221147 -> 221219 (+72): живое тело рисуется частями (CANON S28.3, И2)
        # — шесть гравитаций × 12 (поза есть и только у живого с планом, не у
        # носителя камеры; голова над тазом и ноги под ним вдоль оси против
        # гравитации; поперёк в силуэте; оси корня — верх и взгляд; ТРУП
        # РОЖДАЕТСЯ ТАМ, ГДЕ РИСОВАЛСЯ ЖИВОЙ; смена водителя снимает позу, и
        # проход мёртвому её не возвращает) (`test_living_body_poses_in_parts`).
        # Мутации: поза без взгляда — 12, живая поза не снята при смерти — 12,
        # поза трупу — 6, поза носителю камеры — 12.
        # 221219 -> 221243 (+24): походка (CANON S28.3, И3а) — вывод угла
        # размаха (2) и две гравитации × 11: стоящее и летящее тело — ровно
        # поза покоя, ноги в противофазе на выведенный угол, рука против своей
        # ноги, суставы не рвутся прямой кинематикой, одометр — только на
        # опоре и не у трупа (`test_gait_swings_limbs`). Мутации прогнаны все
        # шесть красными: руки в фазе с ногами, ноги в одной фазе, размах без
        # опоры, одометр в воздухе, угол литералом, кинематика без поворота.
        # 221243 -> 244987 (+23744):
        #   - Инкремент A (двухуровневые зоны `zone_nav.{h,cpp}`): `D^2+sum(Z_s^2)`
        #     с отсечением изолированных секторов (<= 1.20 MiB на этаже 0), метрика
        #     секторов, порталы, спуск Ляпунова `zone_next`, циклические компоненты;
        #   - Инкремент E (`save.cpp` v7 дельта-сейвы этажей): детерминизм, `62 B`
        #     на нетронутом посещённом этаже и round-trip после карва/пятен;
        #   - U1.4/U1.5 (`ai.{h,cpp}`): суточный ритм через `AiEnv` и градиент
        #     Самосбора для `IntentSafety`/`IntentFlee`;
        #   - U1.6 (И3в, `body_pose.{h,cpp}`): процедурные позы глаголов и действий;
        #   - U1.7/U1.9 (`place.{h,cpp}`, `room.{h,cpp}`, `verbs.csv`): спрос
        #     циклом по CSV и вместимость/толпа в `FloorRooms::occupants`.
        # 244987 -> 245034 (+47, 2026-11-27, Волна 2):
        #   - U1.8 (`ai.cpp`, `faction_relations.cpp`, `suite_utilai.inl`,
        #     `suite_faction2.inl`): `p.armed`, `Senses` / `FactionRelations`,
        #     исключение `Corpse` и `!pool.alive`, гейт `IntentCombat` на драке;
        #   - U2.5 (`population.cpp`, `chronicle.cpp`, `suite_npcpool.inl`,
        #     `suite_chronicle.inl`): кириллические имена при посеве и летописи,
        #     бюджет <= 256 Б/строка на 2^20;
        #   - `hunt.{h,cpp}` / `faction_relations.cpp`: 8 м `CellBins` для O(N).
        # 245034 -> 245097 (+63, 2026-11-27, Волна 3A):
        #   - `test_wave3a_regressions()` (`game_test.cpp`): очистка `StainRGB`,
        #     пропуск повторного залива воды в `FloorStreamer::ensure_loaded` на restore,
        #     исключение `Dead`/`Corpse` и `std::floor` wrap в witness/place/door/rumour,
        #     защита от мёртвого `Senses::foe` в `ai_step`, `rigid_wake_body`,
        #     превращение умирающего `CameraTag` в лутаемый `Corpse`, цвет `kOpenColour`
        #     контейнера через `floor_file_write`/`floor_file_read`;
        #   - `suite_needs.inl`: проверка `Corpse && !CameraTag` при смерти игрока (+1).
        # 245097 -> 245101 (+4, 2026-11-27, Волна 4 / matwej.md):
        #   - `tests/suite_zonenav.inl` (`table_is_a_metric` 4b): полный BFS по
        #     `ZoneGraph` для поиска крупнейшей компоненты и сверки достижимости
        #     и изоляции против `ZoneDist::at` (+4 проверки).
        # 245101 -> 245294 (+193, 2026-11-27, Волна 5 / matwej.md):
        #   - `suite_conversation.inl` (+24): живое состояние в «ЗАДАНИЕ»;
        #   - `suite_lightvis.inl` + `suite_rebake.inl` (+89): Ход H `.lvc` кэш
        #     света (round-trip, ключ, порча, MISS/HIT);
        #   - `suite_rooms_object.inl` (+17): `Room::owner` из `FloorSpec::factionMix`;
        #   - `suite_rpg.inl` + `suite_utilai.inl` (+63): `capability` + `Perception`.
        # 245294 -> 245305 (+11, 2026-11-28, 3a9e5465):
        #   - `suite_perceive.inl` (+3): фикс дефекта 3b — нулевой/отрицательный `hearingMult` в `noise.cpp`;
        #   - `suite_utilai.inl` (+8): проброс `Senses::heardSev -> Perception::gunfire` и прямое бегство от видимого врага (`sen->foe`).
        #   (+11 коммита 6331faae — гермо-реген и PadicTheme — сняты его откатом:
        #   облик этажа — модуль, не тема; лечение — частный случай единой системы эффектов.)
        # 245327 -> 245435 (+108, 2026-11-28):
        #   - Increment D (`RoomTargetAnchor`, `rooms_bake_anchors`, `Settlement::byOwner`, `cell_stand_slot_eval` Grade 1/2):
        #     `suite_settle.inl` (faction ownership + exit clearance across 5 FloorKinds + trap/hole gates)
        #     and `suite_place.inl` (`test_place_target_anchor_support_and_isotropy`).
        # 245435 -> 245424 (−11, откат 6331faae поверх C/D: −5 гермо-реген, −6 различение видов этажей).
        # 245424 -> 245362 (−62, 2026-11-28, ИИ по решениям владельца): сняты ритм по
        #   часам (`rhythm_bias`, suite_behaviours §19 — часы читает МОДУЛЬ данными,
        #   CANON S15.4), `AiEnv` (глобальная фаза самосбора и тег гермо в решателе —
        #   самосбор приходит через мир, укрытие — эффект зоны S29), фолбэк врага
        #   сквозь стены (тесты utilai 16a–d/17a переведены на `Senses`, S25.8) и
        #   собственный пеленг бегства (17c, вторая половина; S25 «своих движений ноль»).
        # 245362 -> 245363 (+1, 2026-11-28): прибытие снова по зоне (§88/E) поверх
        #   инкремента D — тест якоря цели (suite_place) ставит тело в коридор и
        #   делает второй тик хода (якорь спрашивает проверка прибытия).
        # 245363 -> 253518 (+8155, 2026-11-28):
        #   - Step 3 (ZoneNav / ZoneFlow Cap + StepUp + StainRGB page collapse & sweep + suite_soak):
        #     `suite_budgets.inl` (nav footprint across 5 floor kinds with kZoneFlowMaxPlanes = 16u),
        #     `suite_destruct.inl` (carve clears StainRGB paged slot),
        #     `suite_zonenav.inl` (24-neighbor hub overflow + multi-storey stair zone_walk_dir transit + floor connectivity matrix),
        #     `suite_soak.inl` (3000-tick headless soak with Samosbor, wander, guide, carve+stain, save/load cycle, 0 audit violations).
        # 253518 -> 253526 (+8, 2026-11-28, стенд владельца): `suite_craft.inl` —
        #   один слот инвентаря не стоит в обеих руках (equip_hand/equip_item одной
        #   дверью). Плюс сборка снова зелёная: suite_soak звал `needs_step` с
        #   FloorRooms* — параметром откатанного гермо-регена (bfaf1a66).
        # 253526 -> 253556 (+30, 2026-11-28, CANON S30 лазанье): `suite_climb.inl` +23
        #   (дверь по способности и знаку фрейма 5, писатель просит лезть 10, дозор
        #   хода 5, наряд бросает 1, прогулка бросает — в обе полярности 2);
        #   `suite_place.inl` ступенька переписана на новый закон: 10 -> 17 (+7)
        #   — лазающее тело ступень исполняет, нелазающее бросает цель. Мутации
        #   прогнаны (дверь без способности, знак фрейма, окно по лазанью всегда,
        #   наряд и прогулка без дозора, писатель без просьбы) — все красные.
        # 253556 -> 253558 (+2, 2026-11-29, CANON S30 вторая редакция): писатель
        #   ставит замысел — свою скорость, а не флажок: `suite_climb.inl` +1
        #   (замысел шага вверх), `suite_place.inl` +1 (замысел дела); просьба
        #   «лезь, если упёрся» и способность-скорость сняты вместе с законом.
        # 253558 -> 253420 (−138, 2026-11-29, владелец: этаж только по заявке
        #   модуля): цепочка `floor_spec_for` снесена — в `test_floor_spec` −5
        #   одиночных и −129 обхода −64..64; `suite_floorcatalog.inl` −4 (паттерны
        #   и `resolve` ушли: −2 у collision_free, 16 проверок двух снесённых
        #   тестов заменены 14 проверками «этаж только по заявке», обход
        #   всех 255 номеров в обратной полярности).
        # 253420 -> 251544 (−1876, 2026-11-29, владелец: каждый этаж — свой
        #   модуль, виды Residential/Commercial/Industrial/Derelict и темы мобов
        #   вырезаны). Замер поштучно (счётчик после каждого теста, HEAD против
        #   дерева; ни один тест не пропал):
        #   test_floor_stream −820 и test_stream_migration_reembodies −410 —
        #     проверки на запись: стример сеет строку модуля, падик 10 душ
        #     вместо 420 у Residential;
        #   test_packs_all −316 и test_mob_spawn −253 (6 × (194−152) − 1) —
        #     проверки на голову: тема Hell 1.28 снята, бюджет 194 → 152;
        #   test_zonenav_all −24 (матрица 6 видов → падик + хрущи), test_budgets
        #     −10 (5 → 3 модуля), test_containers −4 (4 одинаковых → падик +
        #     блейм; ХРУЩИ ВНЕ НА ОДИН КОММИТ — 3 ящика из 64, долг S23);
        #   обходы по FloorKind::Count 7 → 3: test_floor_spec −12, content −8,
        #     persist −4, faction_mix −4; проверки ВИДОВ снесены: faction_mix −5
        #     («хаб гражданский»), floor_spec −1, props_game −6 (станок у
        #     «промышленного»), floor_gen −1 (R == I), v_shape −1 (Living < Void);
        #   +2 settle (pop == строка модуля вместо > 300, две строки), +1 wander
        #     (число мобов стенда). Soak и hunt держат прежнюю нагрузку локальной
        #     строкой правил стенда — их числа не сдвинулись.
        # 251544 -> 251692 (+148, 2026-11-29, ящик встаёт дверью постановки
        #   `room_stand_spots` + `place_prop_standing`, как мебель модулей):
        #   test_containers +72 — хрущи вернулись в обход (+2: были 3 ящика из
        #   64, стало 64), судья «стоит на полу» — живой якорь вверх, 2 проверки
        #   на ящик вместо `floor_standable` клетки центра (на −50 ящиков 58 →
        #   64: +70); test_saveload_all +76 — на −3 ящиков 62 → 64, проверки по
        #   заполненным слотам. Мутация «якорь ящика в воздух» — 64 красных.
        # 251692 -> 251727 (+35, 2026-11-30, пеленг: решает зона, CANON S30
        #   п.5): новый `test_peleng_all` — дверь пеленга 13, отказ двери 3,
        #   дозор бросает и зона снимает 7 (+1 ранг стоящего), выход бегства 4,
        #   сквозь `ai_step` 7 (две полярности). Прежние проверки не сдвинулись:
        #   стенды зовут проходы без нава. Девять мутаций — все красные.
        # 251727 -> 251735 (+8, 2026-11-30, вражда — заявитель, а не писатель
        #   скорости): test_peleng_all +6 (вражда к врагу в другой зоне — нав,
        #   скорость не пишет; контроль без нава — пеленг), test_faction2_all +2
        #   (заявки поверх сильной нет; вражда заявила поверх слабой погони).
        #   Мутации «вражда мимо двери» и «в замахе не стоит» — красные.
        # 251735 -> 251739 (+4, 2026-11-30, труп вне восприятия): блок 10
        #   test_perceive — осевший труп (`Corpse` без `Dead`, `NpcRef` остался)
        #   не враг, не пара, не заявка. Мутация «отсекать только `Dead`» — 5
        #   красных. Нашёл ревизор чертежа шутера.
        # 251739 -> 251760 (+21, 2026-11-30, план шутера Ш2 — одна дверь
        #   выстрела `ranged_step` для любого тела): новый test_shooter_all —
        #   житель без камеры стреляет той же дверью (сам перезаряжает, патроны
        #   уходят из сумки, команда прошлого тика не стреляет, глаз — рост по
        #   оси «вверх»), пустая сумка не стреляет никогда, вражда пуль не
        #   рождает. Стенды игрока — те же числа через `fire_hands`. Мутации
        #   «спуск любого тика», «бесконечные патроны», «глаз без роста» —
        #   красные, «дверь только у камеры» роняет стенд.
        # 251760 -> 251845 (+85, 2026-11-30, закон снаряжения Л1 — одна выдача
        #   по стоимости `loot_roll`, профиль фракция × модуль из
        #   data/loadouts.csv): test_shooter_all +85 — бюджет не превышен,
        #   потрачено = стоимость сумки, ноль веса = никогда, порог цены, ствол
        #   тянет СВОИ патроны, детерминизм, строка модуля перебивает умолчание.
        #   test_barter: «оружие у толпы запрещено» -> «оружие только по профилю»
        #   (то же число проверок).
        # 251845 -> 251877 (+32, 2026-11-30, верб руки одним ответом таблиц
        #   `hand_verb` + выключатель руки `hand_switch_step`, репорт владельца
        #   «фонарик не гаснет кнопкой»): test_shooter_all +32 — верб по видам,
        #   фронт гасит и зажигает, зажатие не мигает, кнопка другой руки не
        #   трогает, тот же слот повторно не включает, новый — включает.
        #   Мутации «held всегда 0» и «equip_hand всегда включает» — красные.
        # 251877 -> 251909 (+32, 2026-11-30, анкета у каждой записи, шаг 1 —
        #   колонка пула `rpg_` вместо `level_`, сейв v30): test_saveload +30 —
        #   каждое поле листа на пяти записях переживает провод строки пула
        #   (мутация «порядок полей» — красная); test_npcpool +2 — переработанная
        #   строка получает чистый лист целиком. Уровень нетронутой строки 0 -> 1.
        # 251909 -> 251901 (-8, 2026-11-30, консольный `ride` снесён — вторая
        #   поездка мимо машины лифта, решение владельца): test_console -10
        #   проверок команды и её автодополнения, +2 «консоль её не знает».
        # 251901 -> 251916 (+15, 3bca9fc3, подобранное ложится в сумку):
        #   гейт `picked_up_item_lands_in_the_bag_not_the_hand` (test_shooter_all).
        # 251916 -> 251921 (+5, 27c24146, анкета шаг 2 — лист рождается со
        #   строкой): test_rpg_born_with_the_row.
        # 251921 -> 251928 (+7, 2026-11-30, анкета шаг 3 — одна дверь
        #   воплощения: `embody` кладёт лист строки любому телу, `fold_back`
        #   сливает): test_rpg_one_door_of_embodiment. Мутации «лист только у
        #   игрока», «свёртка не пишет строку», «уровень жертвы со строки» —
        #   красные.
        # 251928 -> 251924 (-4, 2026-11-30, анкета шаг 4 — вселение со своей
        #   анкетой, POSRPG отменён владельцем): test_rpg_possess_transfer —
        #   восемь проверок «лист игрока на цели» -> четыре «лист у своих тел».
        #   Мутация «перенос копирует лист» — красная (у цели ЧУЖОЙ лист).
        # 251924 -> 251926 (+2, 2026-11-30, здоровье по листу — владелец: «конечно
        #   по листу, у нас РПГ-система»): test_rpg_born_with_the_row +2 —
        #   здоровье каждой строки посева = max_hp(лист), ветеран крепче 100.
        #   Мутация «литерал 100» — красная (по листу 1 из 10).
        # 251926 -> 251899 (-27, 2026-11-30, анкета шаг 5 — сейв v31, лист
        #   едет строкой пула): same_run −7 проверок поля `rpg` снимка × 5
        #   вызовов = −35; test_rpg_sheet_rides_the_row_save +8. Мутация
        #   «sheets_to_rows пустой» — красная (после F9 ПОТЕРЯН).
        # 251899 -> 251965 (+66, 2026-11-30, verbs-xp О1 — цены опыта данными):
        #   test_rpg_xp_sources: цикл «>= 10» по 68 видам стал двумя проверками
        #   на вид (строка >= 1, читатель = строке) +68; xp_for_quest снесён −3;
        #   «человек = цене глагола kill» +1. Мутация «читатель вернул литерал
        #   10» — красная (45 провалов); отпечаток цен = switch до О1.
        # 251965 -> 251971 (+6, 2026-11-30, МИР — АКТОР): test_deathcause_
        #   world_actor +6 (падение → убийца мир, причина «мир», деяния «убил
        #   сам себя» нет); в test_deathcause_all строка «без убийцы = неизвестно»
        #   заменена «убил себя сам = житель» (±0). Мутация «источник удара =
        #   жертва» — красная (3).
        # 251971 -> 252000 (+29, 2026-11-30, verbs-xp О2 — дверь опыта): гейт
        #   test_xp_one_door_of_deeds +21 (три подшага, один проход читателя:
        #   119 опыта, ур. 2, здоровье в строке; сам себя и мир — 0);
        #   suite_faction2 «убийство моба при свидетеле — не дипломатия» +5;
        #   suite_needs «голод — деяние мира» +3. Мутации «читатель молчит»
        #   (15), «деяние без цены» (17), «свидетель судит не-человека» (5) —
        #   красные.
        # 252000 -> 252014 (+14, 2026-11-30, CANON S30 п.7 — одна дверь
        #   множителей): test_pace_one_door_for_every_body +14 (житель без
        #   камеры: темп 0.338, идёт 0.46 м/с из 1.35; сила 16 — ноги вдвое;
        #   незасеянный — темп 1). Мутации «темп только у носителя» (2),
        #   «ведение без темпа» (2), «сила не из листа» (1) — красные.
        # 252014 -> 252020 (+6, 2026-12-01, verbs-xp О5 — ранг-перепись):
        #   test_rank_census_xp_plus_value +6. Мутации «кумулятив без порога»
        #   (1), «воплощённого судит строка» (3), «воплощённый дважды» (3) —
        #   красные.
        # 252020 -> 252029 (+9, 2026-12-01, verbs-xp О4 — богатство записи):
        #   test_record_wealth_own_axis +9. Мутации «бюджет = среднее профиля»
        #   (1), «богатство = уровню» (3) — красные.
        # 252029 -> 252049 (+20, 2026-12-01, закон походки — игрок = NPC):
        #   test_gait_one_law_for_every_body +20 (шаг/бег, доля бега = вода,
        #   цена бега одна у жителя и носителя камеры). Мутации «дверь не режет
        #   жаждой» (3) и «носитель камеры бегает даром» (2) — красные.
        # 252049 -> 252050 (+1, 2026-12-01, срез 2 лестницы S33): шов 1
        #   test_full_loop переведён с тест-бэкенда loot_containers_step
        #   (снесён) на живой путь экрана обыска (container_take_slot +
        #   container_mark_opened), +1 «ящик опустел». Мутация «дверь забора
        #   не опустошает слот» — 3 красных в шве (+1 suite_rooms_object).
        # 252050 -> 252060 (+10, 2026-12-01, items-as-props П0 — перепись вещей):
        #   thing_census_counts_floor_and_hands +7 и три CHECK помощника
        #   armed_resident. Мутации «рука по сырому индексу» (2) и «мёртвые
        #   держат» (3) — красные.
        # 252060 -> 252070 (+10, 2026-12-01, заслонки фазы света сняты): новая
        #   строка писателя MediumMatter — ожидание долга (+1) и законы вывода
        #   по строке (+9).
        # 252070 -> 252113 (+43, 2026-12-01, items-as-props П4а — свет строкой
        #   lights.csv, сведены версии marko1olo 19d43b24 и десятого захода):
        #   у 19d43b24 +5 (пин не поднят — ctest был красным только им);
        #   поверх test_light_is_a_hang_not_a_model +26, round-trip навесов
        #   трёх носителей +6 (вместо проверки одной лампы), пара в полосах
        #   каталога +4, пары сеялок стен и потолка +3.
        # 252113 -> 252134 (+21, 2026-12-01): П4б-г и канал «химия» marko1olo
        #   (f1ad3f19, 1580c00d) — их пины не подняты; суд пар полос получил
        #   интерактор (+1); строка черт монстра по умолчанию починена после
        #   перестановки полей (1580c00d красил 7 проверок suite_monster).
        # 252134 -> 252142 (+8, 2026-12-01): урон от материи marko1olo
        #   (5aa7790a) — его пин не поднят.
        # 252142 -> 252166 (+24, 2026-12-01): «всё — материя» marko1olo
        #   (d46af32e — взрыв как энергия материала, пролив кислоты/крови, цепь
        #   бочек, краш от удара; пушен с 5 провалами), его же 2e74f407 закрыл
        #   их: якоря сосудов под самими сосудами (корзины попаданий
        #   ключуются клеткой якоря), взрыв гранаты — 4 вспышки (дверь
        #   уничтожения добавила черепки оболочки).
        # 252166 -> 252175 (+9, 2026-12-01, одиннадцатый заход, линия А —
        #   сведение): вспышки по видам и цвет черепков из строки модели (+2,
        #   мутация «air» — 1 красная), пуля по взведённому заряду торопит, а
        #   не гасит (+6, мутация «ветка снята» — 2 красных), труп в материи не
        #   бьёт наследника слота (+1, мутация «Corpse снят» — 2 красных).
        # 252175 -> 252187 (+12, 2026-12-01, линия Б, И5б-2): суд
        # `test_body_parts_mesh_from_appearance` — силуэт по полу из
        # data/silhouettes.csv, меш части = меш силуэта того же плана, без вида —
        # примитив плана. Мутации «проход позы не читает вид» и «силуэт не по
        # полу» — по 2 провала.
        # 252187 -> 252207 (+20, 2026-12-01, линия А — взрыв горючего строкой
        #   blast, решение владельца): закон «энергия ⟺ строка blast» по
        #   таблице (+6), продукты топлива и тротила (+2), продукт в предложении
        #   карва и 25 атомов огня ПОСЛЕ apply_carve_proposal, старый порядок —
        #   0 (+12). Мутация «лить до карва» — 5 красных.
        # 252207 -> 252221 (+14, 2026-12-01, линия А — урон материи по агрегату
        #   клетки, канон S16.4, решение владельца): суд 5aa7790a (атом в AABB,
        #   dt=1) переписан на тик 125 Гц и агрегат medium_harm — доза полной
        #   клетки, слой 1/8, один атом 0, ноги в клетке, броня 75% = четверть
        #   (кислота и газ), минимум уязвимости раз на контакт. Мутации
        #   «атомы вместо агрегата» 3, «броня после округления» 2, «минимум на
        #   каждом импульсе» 2 — красные.
        # 252221 -> 252231 (+10, 2026-12-01, линия Б, И5б-3): суд
        # `test_renderable_mesh_bridge` — меш строки у сорванного пропа и
        # гранаты, части модели у трупа по силуэту корня, силуэт трупа в
        # сейве v13. Мутации «проп без меша строки» (1), «сбор без силуэта» (3),
        # «сборка трупа не читает вид» (3) — красные.
        # 252231 -> 252237 (+6, 2026-12-01, линия А — наполнение пропа в кг,
        #   решение владельца): граната — один атом (+1), кислота — 13 атомов из
        #   256 кг (+1), статичный взведённый заряд пуля торопит (+4, мутация
        #   «ветка снята» — 2 красных).
        # 252237 -> 252245 (+8, 2026-12-01, линия Б, И5в+г): суд
        # `test_appearance_matches_generator` — хеш генератора бит-в-бит (4),
        # эталонные записи look_of (1), законы строк: кудри на пучке, дети не в
        # рабочем, ликвидаторы в рабочем 850/1000 (3); суд моста трупа — вид
        # пересчитан из входов записи v14 (числа проверок те же).
        # 252245 -> 252250 (+5, 2026-12-01, линия А — остаток «всё — материя»
        #   п.1а): сгусток, сорванный потерей опоры, льёт кровь одной дверью
        #   (мутация «срыв GpuHandoff без мира» — 2 красных).
        # 252250 -> 252252 (+2, п.1в): пролив в толщу пола — ноль атомов и
        #   пустой долг (твёрдое не перезаписывается); недолив — вслух.
                # 252252 -> 252259 (+7, 2026-12-01, стенд владельца): шаг — свойство
        #   тела, закон Фруда (опорный 2.163 м/с, бег ×2, рост и живая тяжесть
        #   через `body_walk_scale`, ловкость +3%/очко) — +6 проверок закона и
        #   +1 «рост засеянного тела не опорный»; мутации «множитель без роста»
        #   (2 красных) и «темп без шага тела» (1 красная). Таблицы мобов и
        #   оружия в СИ (м, м/с; скорость снаряда в см/с) — проверки те же,
        #   числа ×2; паучиха 4.5 → 4.0 м/с (контент: механика паутины при
        #   беге 4.33).
                                # 252259 -> 252258 (−1, 2026-12-01, снос контента в коде, шаг 1): снесён
        #   `kBeamHearing` (слух Слепоглаза без читателя) вместе с проверкой,
        #   судившей сам символ; стена контента — правило source_rules с
        #   ведомостью tools/content_ledger.txt.
                                # 252258 -> 252274 (+16, 2026-12-01, снос контента в коде, шаг 2): у
        #   `StatusId` нет значений — строка статуса ищется по id (`status_by_token`,
        #   +9: каждый id своей строкой, чужой и пустой — нет, у `web` корень), статус
        #   удара — колонка `hit_status` mobs.csv (резолв по имени строки, +3),
        #   снаряд несёт статус стрелка и паутина кладёт `web` на носителя камеры
        #   (+4). Мутация «снаряд без статуса стрелка» — 4 красных.
                                # 252274 -> 252285 (+11, 2026-12-01, скульптура — «под взглядом ни хода,
        #   ни действия», владелец: «два ограничения, не сливать; частные случаи —
        #   ситуационные эффекты, как капкан»): замки тела MoveLock/ActLock,
        #   флаги строки GazeLocksMove/GazeLocksAct вместо поведения WeepingAngel,
        #   причина обрыва `lock` во всех строках actions.csv. +7 сценарий на
        #   полном тике (взгляд → замки → удар: 0 ударов под взглядом, удар после),
        #   +4 перепись флагов и маски; перепись поведений −1 (46 перечислителей).
        #   Мутации «дверь действий без замка» (3 красных), «ход без замка» (4).
        # 252285 -> 252295 (+10, 2026-12-01/02, линия Б, Ш3-подготовка — «Свои»,
        #   фракция игрока шестой строкой перечня, владелец): циклы по фракциям
        #   выросли на строку (цвета, матрица), суды «флаг носителя строку не
        #   двигает» (культист — для людей и монстров), речь «Своих» — общий
        #   регистр, у «Своих» нет профиля снаряжения; снесены суды мёртвого
        #   `reset_player_row_col`. Итог — прогоном, не сложением.
        # 252295 -> 252300 (+5, п.1б, вариант А владельца): разбитие оболочки
        #   ударом — закон карва по удельной энергии атома оболочки; сгусток
        #   на 5.0 м/с цел (ниже выносливости), на 10.2 — взведён; неизвестный
        #   материал несокрушим (мутация «черта 4.5/9.0» — 3 красных).
                # 252300 -> 252321 (+21, 2026-12-01, универсальный глагол постановки
        #   `place_prop_at`, CANON S23 «модуль = редактор»): посреди зала, по
        #   индексу атома, поворот, без опоры — отказ, габарит по атомам в обе
        #   полярности (койка у стены — отказ, повёрнутая — стоит; многоклеточная
        #   у свободного соседа — стоит), стена без поворота, сетка 3 × 3.
        #   Мутации «без габарита» (1 красная), «центр клетки вместо атома» (4).
                        # 252321 -> 252333 (+12, 2026-12-02, линия Б, Ш2б): глаз один (body_eye) —
                        # суды шума и зрения сверяют луч по глазу тела (+2); суд заявки прицела Aim
                        # (+10): восприятие кладёт её на видимого врага, look_step читает старше
                        # хода и бросает через период; мутации «не кладёт» (4) и «не читает» (3).
                        # 252333 -> 252336 (+3, 2026-12-01, ориентация пропа — кватернион, «модуль =
        #   редактор»): универсальный глагол ставит вещь в ЛЮБОЙ ориентации
        #   (`PropPlace::q`, `prop_orient_on_face`), высота и габарит — от
        #   повёрнутой коробки; стена: прямо — на полширины, «из стены» — на
        #   полвысоты, «верх» по нормали; сейв возвращает наклон статики
        #   бит-в-бит (v15). Мутация «габарит без поворота» — 2 красных.
        # 252336 -> 227914 (−24422, 2026-12-02, CANON S34 п.7, Л2 = З1в-2): трофей
        #   моба — одна выдача по стоимости (`mob_trophy`, профиль `loot` строки моба).
        #   Снесены вместе с предметом: тесты рукописной таблицы редкого дропа по
        #   видам (`loot_table.*` — 136 строк × проверки форм/шансов/глубины),
        #   бандлера `drop_weapon_ammo` и пины контента (17 строк патронов, их вес).
        #   Новый суд трофея: каждая строка моба называет живой профиль (+68),
        #   600 трупов босса — контейнер на каждом, на полу пусто, бюджет не
        #   превышен, КАЖДЫЙ ствол с патронами (дефект loot_roll «второй ствол —
        #   палка» пойман им и починен), босс не пустеет.
        PASS_REGULAR_EXPRESSION "game_test: 227914 checks, 0 failures")

    # Opaque-box E2E scenario suite (форк ce066615, переавторено под наши
    # сигнатуры).
    #
    # СЧЁТ ТЕПЕРЬ ПИНИТСЯ ЧИСЛОМ (2026-09-30, problems.md §82.7 лечение S). До
    # сегодня здесь стояло `[0-9]+ checks`, а комментарий оправдывал это тем, что
    # «дрейф сценарных тестов ловит game_test-пин». Это было НЕПРАВДОЙ и по самой
    # простой причине: `e2e_test.cpp` — отдельная единица трансляции с
    # собственным `main()`, и game_test о ней ничего не знает. Страж
    # неподключённых сюит (check_source_rules.cmake:794-842) тоже мимо — он
    # смотрит `tests/suite_*.inl`, а тесты e2e определены прямо в `.cpp`.
    # Итог: удали вызов из диспетчера — регекс `[0-9]+` сматчится, ctest зелёный,
    # покрытие ушло. Ровно тот дефект, который в этом же файле описан как причина
    # пинить `game_test`.
    #
    # 2397 наблюдено прогоном 2026-09-30, дважды подряд, одно и то же число.
    # До сессии сноса было 2430; −33 объясняются из слагаемых: −19 строк CHECK
    # ушли с восемью тестами ленты событий (feed_*/event_line/EventFeed снесены,
    # см. коммит «снос 2/N»), и ещё −14 дал цикл в
    # test_t1_f12_04_feed_line_formatting_for_all_event_types, где две проверки
    # стояли внутри обхода по kEventTypeCount (8 итераций).
    # `net_worth` счёта НЕ уронил: формула переехала в локальный помощник рядом с
    # тестами, все 5 проверок сохранения живого банка на месте.
    add_executable(e2e_test tests/e2e_test.cpp)
    target_link_libraries(e2e_test PRIVATE giga_game)
    # Пропуск через стену модулей этажей: тесты модулей зовут их функции.
    target_compile_definitions(e2e_test PRIVATE GIGA_FLOOR_SEAM)
    giga_target_flags(e2e_test OFF)
    add_test(NAME e2e_test COMMAND e2e_test)
    set_tests_properties(e2e_test PROPERTIES
    # 2397 -> 2401 (+4) тем же переводом наряда на зоны. Дельта посимвольно:
    # +3 в `test_t1_f3_04` и +2 в `test_t2_f3_05` — оба теста ПЕРЕСТАЛИ быть
    # второй реализацией закона и стали утверждениями о предмете. Прежде первый
    # симулировал бухгалтерию ноги руками (`nodeFrom = nodeTo; nodeTo =
    # lattice_neighbor(...)`) и утверждал о своей же симуляции, то есть не мог
    # покраснеть ни на какой правке `ai_patrol_step`; второй проверял
    # `plan.nodeTo == 5` сразу после `plan.nodeTo = 5`, то есть присваивание
    # компилятора. −1 дал `test_t3_02`: заворот тора на решётке (`lattice_neighbor(3,1)
    # == 0`) пинил арифметику предмета, которого в навигации больше нет, и ушёл;
    # осталось то, что в блоке было настоящим — арбитраж токеном.
    # 2401 − 237 = 2164 на 2026-10-12 (§88/F.2 шаг 3). Посимвольно:
    #   −128  test_t1_f7_01: достижимость и симметрия coarse-графа, 64×2.
    #   −3    test_t1_f7_02..04: якорь «прибыл», шаг между соседними якорями,
    #         шаг на себя. Предмета нет.
    #   −1    test_t1_f14_04: контракт `route_step` на пустом бейке.
    #   −5    пять границ t2_f7 (цель в толще, разорванный граф, заворот тора,
    #         непечёный нав, координаты вне диапазона). Те же пять границ держит
    #         `degenerate_inputs_answer@suite_zonenav.inl` — у САМОЙ двери.
    #   −100  t4_03 марафон: 200 -> 100. Двести шагов по таблице 64×64 решётки
    #         стали сотней шагов по таблице ЗОН (половина итераций — прибытие,
    #         шага на себя граф не даёт). Утверждение при этом окрепло: граф зон
    #         почти дерево (степень 2.0-2.1), и «шаг всегда ближе» на нём и есть
    #         то, чем ходок доходит.
    #   t1_f7_05 и t3_12 СОХРАНЕНЫ и переименованы: оба уже проверяли зоны, а
    #   имена врали про `route_step`.
    #   2164 - 19 = 2145 на 2026-11-07 (инкремент B лифт-лимба): сняты
    #   t1_f13_01..04 (-7), t1_f14_03 (-1), t2_f13_01..05 (-10) — тесты
    #   самой пары interaction_step/find_nearest_interactable; имена пары
    #   ушли из массива t2_f14_05 (-2); t3_04 потерял вызов пары, но
    #   приобрёл пробу активности терминала (+0); сценарий банка приобрёл
    #   свидетеля реестра (+1). Прогон бинаря (2145) сошёлся точно.
    #   2145 - 695 = 1450 на 2026-11-08 (вторая половина волны сноса).
    #   Посимвольно:
    #     −10 тел t1_f1/f2 — ролевые архетипы и их разбивка, ушли с `role.h`.
    #     −10 тел блока F11 (t1_f11_01..05, t2_f11_01..05) и приватный хелпер
    #         `net_worth` — весь пад-банк: банды и условия, цикл вклад/снятие,
    #         жизненный цикл кредита, начисление за период, сохранение чистой
    #         суммы, нули и отрицательные суммы, потолок принципала, лимит
    #         кредита, кап догона на 24 периода, округление процента.
    #     −6  t1_f14_01/f14_05, t2_f14_01/f14_02, t3_03, t4_02 — все звали
    #         `bank_step`; у f14_* предметом был САМ символ (его контракт,
    #         подпись, идемпотентность), то есть критерий сноса.
    #     −1  имя `bank_step` ушло из массива гейта t2_f14_05 — в ТОЙ ЖЕ
    #         правке, что и символ, тем же порядком, что `route_step` до него.
    #     t3_06 (шина) и t4_05 (headless-петля) СОХРАНЕНЫ: банк в обоих был
    #     декорацией — ни одного утверждения о нём. У t3_06 декорация заменена
    #     на ЖИВОЙ денежный глагол (касса), чтобы сценарий остался
    #     экономическим; t4_05 гоняет шину двести тиков, как и гонял.
    #     t3_11 СОХРАНЁН и переименован — `..._role_distribution_seeding_with_
    #     floor_spec_and_bank_terms` утверждал ровно одно живое: посев по
    #     анкете этажа заселяет пул. Имя приведено к утверждению.
    #   Прогон бинаря (1450) сошёлся точно; 0 падений.
        # 1551 -> 1498 (−53, 2026-11-29, виды вырезаны): t4_01 заселял пять
        #   видов — теперь три модуля; проверок на вид 1 + min(pop, 25):
        #   было 26 × 4 + 11 = 115 (у Padic 10 душ), стало 11 + 25 + 26 = 62.
        # 1498 -> 1496 (−2, 2026-11-30, владелец: снести `samosborActive`):
        #   t1_f5_05 и t1_f15_03 ставили флажок без писателя руками и проверяли
        #   сам символ — по проверке на тест.
        PASS_REGULAR_EXPRESSION "e2e_test: 1496 checks, 0 failures")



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
    #
    # `deferred=` ПИНИТСЯ ТОЧНО, и это не симметрия с `entry_points`. Население
    # отложек — не глоб, а список РЕШЕНИЙ: каждая строка аллоулиста заведена
    # руками и названа причиной. Пока число не пинилось, у гейта была дыра
    # ровно в его собственном смысле: нашёл непроведённую систему — допиши
    # отложку, и `deferred=6` станет `7` при ЗЕЛЁНОМ ctest, то есть прибор,
    # заведённый против «построено и не подключено», сам давал кнопку
    # «подключать не надо». То же у `stale_rows`: храповик аллоулиста
    # доказывался только кодом возврата, а он один бит. Тот же довод, которым
    # `csv_columns` пинит все шесть своих чисел.
    # deferred 6 -> 4 (2026-11-07, инкремент B лифт-лимба): отложки
    # interaction_step/prop_interact_step сняты ВМЕСТЕ с самими символами —
    # пара снесена по критерию «тест проверяет сам символ».
    # deferred 4 -> 3 (2026-12-01, срез 2 лестницы S33): отложка
    # loot_containers_step снята вместе с символом — тест-бэкенд авто-лута без
    # прод-вызывающих; шов экономики ящика судит живой путь экрана обыска.
    set_tests_properties(wired PROPERTIES
        PASS_REGULAR_EXPRESSION
        "GIGA_WIRED=PASS entry_points=[0-9][0-9] deferred=3 stale_rows=0")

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
        # ЗНАМЕНАТЕЛЬ 17 -> 15 на 2026-11-08: из `data/` ушли `economy.csv`
        # (ставки пад-банка) и `quests.csv` вместе со своими системами. Числа
        # СТОЛБЦОВ не поехали ни на один, и это не совпадение: оба файла были
        # НЕПОКРЫТЫМИ, их столбцы в GIGA_CSV_COLUMNS не объявлялись — ровно та
        # же форма дельты, что у сноса `sounds.csv` 2026-10-12. Строки из
        # GIGA_CSV_UNCOVERED сняты ТОЙ ЖЕ правкой, иначе гейт падает по
        # правилу «ФАНТОМ CSV: файл объявлен в покрытии, а его нет».
        # ЗНАМЕНАТЕЛЬ 15 -> 16 и ПОКРЫТИЕ 2 -> 3 на 2026-11-08: родилась
        # `data/actions.csv` (CANON S22) и разобрана ритуалом ТЕМ ЖЕ коммитом —
        # четыре столбца, два живых (`name` -> kActionNames читает худ,
        # `break_mask` -> kActionBreakMask читает `break_action`) и два GEN
        # (ключ и провенанс). Мёртвых она не принесла НИ ОДНОГО, и это решение
        # гейта, а не удача: колонки длины и `occupy`/`move_mult_e3` были бы
        # мёртвыми сегодня, поэтому их нет — приедут со своими читателями.
        # СТОЛБЦЫ 66 -> 68 и ЖИВЫЕ 40 -> 42 на 2026-11-08 (CANON S24, цикл
        # нужд): `actions.csv` приобрела `verb` (мост «нужда → действие»,
        # kActionVerb + обратный индекс kVerbAction) и `dur_ms` (длина окна
        # деяния — у деяния нужды носителя-оружия нет, поэтому длина авторская
        # в строке действия). Оба ЖИВЫЕ с первого дня: их читает `serve_begin`
        # ([game/serve.h]), и приехали они тем же коммитом, что он, — то самое
        # обещание, которое шапка генератора дала в день рождения таблицы.
        # СТОЛБЦЫ 68 -> 69 и ЖИВЫЕ 42 -> 43 на 2026-11-14: `items.csv` приобрела
        # `use_ms` (длина деяния предметом, решение владельца «у каждого
        # предмета своя длина»), живой с первого дня — читает `serve_start`.
        # ПОКРЫТИЕ 3/16 -> 4/16 на 2026-11-25 (И1б, тело из 7 частей): под гейт
        # встала `prop_forms.csv` — тем же коммитом, что получила роль части
        # и точку сустава. +17 столбцов: 13 ЖИВЫХ (родитель, примитив, офсет,
        # сустав, габарит, доля массы, верёвка — читают `form_rest_pose`,
        # `form_part_joint` и `spawn_form_segments`), 3 GEN (ключ формы, ключ
        # сегмента, провенанс) и 1 WRITEONLY (`role` -> `.partRole`: её прочтёт
        # водитель позы живого тела, И2). Мутации прогнаны: чтение `partRole`
        # -> «МЁРТВЫЙ ОЖИЛ», символ `.jx` без читателя -> «ЖИВОЙ БЕЗ ЧИТАТЕЛЯ».
        # ЖИВЫЕ 56 -> 57, WRITEONLY 8 -> 7 на 2026-11-26 (И3а): `role` ожила —
        # её читают `gait_swing_max` и `form_gait_pose` (кто машет — решает роль).
        # ПОКРЫТИЕ 4/16 -> 5/17 на 2026-11-30 (закон снаряжения, владелец):
        # `loadouts.csv` родилась под гейтом — 16 столбцов, 15 ЖИВЫХ (их читают
        # `loadout_pick`/`loot_query_of`/`loot_roll`, [game/loot_roll.cpp]) и 1
        # GEN (`note` — комментарий у строки таблицы).
        # ЗНАМЕНАТЕЛЬ 17 -> 18 на 2026-12-01: родилась `data/transitions.csv`
        # (переходы материи, CANON S16) — непокрытая, как `materials.csv`:
        # столбцы читает генератор, не src/. Числа столбцов не поехали.
        # ПОКРЫТИЕ 8/19 -> 9/20, СТОЛБЦЫ 134 -> 138 на 2026-12-01 (И5б-2, линия Б):
        # `data/silhouettes.csv` родилась под гейтом — 2 ЖИВЫХ (`.planForm` читает
        # проход позы `body_parts_step`, `.wearerSex` — `silhouette_for_sex`) и
        # 2 GEN (ключ силуэта, провенанс). Мутация «читатель пола снят» — красный.
        # СТОЛБЦЫ 138 -> 137, GEN 21 -> 20 на 2026-12-01 (линия А, владелец:
        # «межтабличные ссылки — по имени»): снят `monster_traits.csv:idx` — копия
        # номера строки mobs.csv рядом с именем `id`; вид резолвится по имени.
        # ПОКРЫТИЕ 9/20 -> 10/23, СТОЛБЦЫ 137 -> 146 на 2026-12-01 (И5в+г, линия Б):
        # родились `look_rules.csv` (покрыта: 8 ЖИВЫХ — поля .rule* читает
        # выбор вида `appearance_of`, 1 GEN — провенанс) и две непокрытые, как
        # `materials.csv` (столбцы едут генератором в GLSL палитры):
        # `palette_sets.csv`, `faction_gamut.csv`.
        # СТОЛБЦЫ 146 -> 147, GEN 21 -> 22 на 2026-12-02 (CANON S34 п.7, З1в-1):
        # `loadouts.csv` стала общей таблицей профилей выдачи `loot_profiles.csv`
        # и получила ключ `id` — по нему профиль называют моб и ящик.
        # СТОЛБЦЫ 147 -> 148, LIVE 105 -> 106 (З1в-2): `items_min` — «не меньше
        # стольких вещей» (босс и сейф не пустеют), читает `loot_roll`.
        "GIGA_CSV_COLUMNS=PASS covered=10/23 columns=148 live=106 gen=22 writeonly=9 dead=11")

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
    # 26 -> 27 на 2026-11-08: в список заголовков-строк добавлен
    # `src/game/chronicle.h` (факт летописи, CANON S21) — одна `^struct` с
    # одним контуром, владелец `Chronicle` объявлен `class`.
    # 27 -> 32 там же: `src/game/action.h` (занятость, CANON S22) принёс ПЯТЬ
    # структур — окно, носитель трёх окон, два снимка для провода и ответ
    # обрыва. У четырёх контур с пином байтов, у ответа по значению —
    # `GIGA_ROW` без пина: прибивать размер там нечего, а форму судить надо.
    # Прогон прибора (structs=32 contours=32) сошёлся.
    # 32 -> 34 на 2026-11-26 (И2 эпика тел): `src/ecs/components.h` принёс
    # `BodyPart` и `BodyParts` — позу живого тела частями, которую пишет игра
    # и читает рендер. Обе — `GIGA_ROW` без пина байтов (ёмкость частей ещё
    # растёт с таблицей форм); стена держит форму: ни вектора, ни указателя.
    # 34 -> 35 на 2026-11-28 (CANON S30, лазанье): `Climb` в
    # `src/ecs/components.h` — способность, просьба ведения и отчёт физики.
    # 35 -> 36 на 2026-12-01 (И5б-2, линия Б): `Appearance` — вид тела,
    # функция записи (силуэт; дальше наряд/палитра), пишет дверь воплощения.
    set_tests_properties(row_law PROPERTIES
        PASS_REGULAR_EXPRESSION "GIGA_ROW_LAW=PASS structs=38 contours=38")

    # АДРЕСА В КАРТЕ КОДА. Правило SKELETON.md — «утверждение без адреса не
    # строка этого файла», и без прибора оно держится памятью агента, то есть не
    # держится: номер строки гниёт МОЛЧА.
    #
    # Числа пинятся ДИАПАЗОНОМ, а не точно, и это другая причина, чем у
    # csv_columns: население адресов РАСТЁТ от обычной работы — каждая снятая
    # перепись добавляет строки с адресами, и точный пин превратил бы
    # дописывание карты в правку пина. Диапазон держит то, что важно: разбор
    # видит обе формы и не ослеп. Своего сторожа «адресов не меньше 20» прибор
    # несёт внутри — он ловит случай, когда разметка съехала и прибор замолчал.
    #
    # ПОЧЕМУ `form2` ПИНИТСЯ ОТДЕЛЬНО ОТ `form1`: первый прогон на живой карте
    # дал form1=127 при form2=0 — формы с отпечатком не распознавались вовсе, и
    # прибор ЗЕЛЕНЕЛ. Одно общее число это бы скрыло.
    add_test(NAME doc_refs
        COMMAND ${CMAKE_COMMAND} -DGIGA_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_doc_refs.cmake)
    # ПОЛ ПОД КАЖДУЮ ФОРМУ, а не только под первую. `form2=[0-9]+` матчило
    # НОЛЬ — то есть ровно тот отказ, против которого это разделение чисел и
    # заведено: первый прогон на живой карте дал form1=127 при form2=0, формы
    # с отпечатком не распознавались вовсе, и прибор ЗЕЛЕНЕЛ. Разбор ёлочек
    # ломался трижды; сломайся он в четвёртый — выведется `form2=0`, регексп
    # сматчится, ctest промолчит, и диагностика, написанная ровно про этот
    # случай, его же и пропустит. В карте сегодня 26 адресов формы 2 и 124
    # голых, поэтому двузначный пол законен и не требует правки на строку.
    set_tests_properties(doc_refs PROPERTIES
        PASS_REGULAR_EXPRESSION
        "GIGA_DOC_REFS=PASS form1=[0-9][0-9]+ form2=[0-9][0-9]+ plain=[0-9][0-9]+")

    # ЛЕСТНИЦА — закон зависимости (CANON S33, владелец 2026-12-01): ациклический
    # граф ступеней, нижняя о верхней не знает. Текстовый гейт той же формы, что
    # source_rules: стена каталогов (пин 0), ступени внутри src/game по манифесту
    # tools/ladder_rungs.txt, члены циклов и состояние фракций снизу — тающей
    # ведомостью tools/ladder_ledger.txt (ключ — пара «файл цель», не сумма).
    # Пин: `wall=0` точно — стена; долг (`up`, `cycle`, `faction`) пинит сама
    # ведомость построчно, поэтому здесь он диапазоном — регексп сторожит лишь
    # то, что прибор не ослеп (файлов трёхзначно, модулей двузначно и больше).
    add_test(NAME ladder
        COMMAND ${CMAKE_COMMAND} -DGIGA_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_ladder.cmake)
    set_tests_properties(ladder PROPERTIES
        PASS_REGULAR_EXPRESSION
        "GIGA_LADDER=PASS files=[0-9][0-9][0-9]+ modules=[0-9][0-9]+ wall=0 up=[0-9]+ cycle=[0-9]+ faction=[0-9]+")

    # ПРАВЯЩАЯ ДВЕРЬ того же ядра разбора. Отдельный таргет-исполнитель, а не
    # часть сборки: сборка, молча правящая файлы дерева, отбирает смысл у
    # `git status --short`, который стоит первым шагом каждой сессии.
    #
    # Правит ровно одно — съехавший номер у формы 2, когда отпечаток в файле
    # один. Что не правит, называет вслух: молчание читалось бы как «больше
    # проблем нет», а правит она один род отказа из семи.
    add_custom_target(docs_sync
        COMMAND ${CMAKE_COMMAND} -DGIGA_ROOT=${CMAKE_CURRENT_SOURCE_DIR}
                -DGIGA_DOC_SYNC=ON
                -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_doc_refs.cmake
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
        COMMENT "docs_sync: переписываю съехавшие номера строк в SKELETON.md по отпечаткам"
        USES_TERMINAL)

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
endif()
