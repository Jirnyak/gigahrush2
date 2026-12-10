# Steam Early Access packaging, WIN32 subsystem, CPack, and CPUID AVX2 guard isolation.
# Included from top-level CMakeLists.txt right after `gigahrush2` is declared and
# `giga_target_flags(gigahrush2 ON)` has run.

include_guard(GLOBAL)

set(GIGA_VERSION_MAJOR 0)
set(GIGA_VERSION_MINOR 1)
set(GIGA_VERSION_PATCH 0)
set(GIGA_VERSION_TWEAK 0)
set(GIGA_VERSION_STRING
    "${GIGA_VERSION_MAJOR}.${GIGA_VERSION_MINOR}.${GIGA_VERSION_PATCH}")
set(GIGA_VERSION_FULL
    "${GIGA_VERSION_MAJOR}.${GIGA_VERSION_MINOR}.${GIGA_VERSION_PATCH}.${GIGA_VERSION_TWEAK}")

option(GIGA_RELEASE_PACKAGE
    "Install rules, WIN32 subsystem and CPack for Steam depot" OFF)
option(GIGA_WIN32_SUBSYSTEM
    "Use Windows WIN32 GUI subsystem (hides cmd.exe) when GIGA_RELEASE_PACKAGE=ON" ON)
option(GIGA_BUNDLE_CRT
    "Bundle MSVC system runtime DLLs in release package (OFF for Steam Common Redistributables)" OFF)

# ---- B6: CPUID AVX2 guard isolation (always active) -----------------------
# `gigahrush2` compiles with /arch:AVX2 (MSVC) or -mavx2 -mfma (GCC/Clang x86_64).
# MSVC x64 has no `/arch:SSE2` override to undo `/arch:AVX2` on a single source
# file (cl.exe ignores /arch:SSE2 with D9002), so `src/app/cpuid_guard.cpp` is
# detached from `gigahrush2` into a baseline static library `giga_cpuid_guard`
# without AVX2 and without LTO/IPO; GCC/Clang also get explicit -mno-avx2 flags.
set(_giga_cpuid_src "${CMAKE_SOURCE_DIR}/src/app/cpuid_guard.cpp")
if(TARGET gigahrush2 AND EXISTS "${_giga_cpuid_src}")
    get_target_property(_giga_app_srcs gigahrush2 SOURCES)
    if(_giga_app_srcs)
        list(FILTER _giga_app_srcs EXCLUDE REGEX "(^|/)src/app/cpuid_guard\\.cpp$")
        set_target_properties(gigahrush2 PROPERTIES SOURCES "${_giga_app_srcs}")
    endif()

    add_library(giga_cpuid_guard STATIC "${_giga_cpuid_src}")
    target_include_directories(giga_cpuid_guard PRIVATE "${CMAKE_SOURCE_DIR}/src")
    target_compile_definitions(giga_cpuid_guard PRIVATE GIGA_CPUID_GUARD_ISOLATED=1)
    if(MSVC)
        target_compile_options(giga_cpuid_guard PRIVATE
            /W4 /EHsc /permissive- /wd4100 /GR-)
    else()
        target_compile_options(giga_cpuid_guard PRIVATE
            -Wall -Wextra -Wno-unused-parameter -fno-rtti -fno-exceptions)
        if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|i[3-6]86|x86")
            set_source_files_properties("${_giga_cpuid_src}" PROPERTIES
                COMPILE_OPTIONS "-mno-avx;-mno-avx2;-mno-fma;-mno-bmi;-mno-bmi2")
        endif()
    endif()
    set_target_properties(giga_cpuid_guard PROPERTIES
        INTERPROCEDURAL_OPTIMIZATION OFF
        INTERPROCEDURAL_OPTIMIZATION_RELEASE OFF
        INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO OFF)
    if(WIN32)
        target_link_libraries(giga_cpuid_guard PRIVATE user32)
    endif()
    target_link_libraries(gigahrush2 PRIVATE giga_cpuid_guard)
endif()

# ---- macOS install RPATH (dev & release) ----------------------------------
if(APPLE AND TARGET gigahrush2)
    set_target_properties(gigahrush2 PROPERTIES
        INSTALL_RPATH "@executable_path;@executable_path/../Frameworks"
        BUILD_WITH_INSTALL_RPATH FALSE)
endif()

# ---- Release target properties (WIN32 subsystem / .rc / macOS .app) -------
if(GIGA_RELEASE_PACKAGE AND TARGET gigahrush2)
    if(WIN32)
        if(GIGA_WIN32_SUBSYSTEM)
            set_target_properties(gigahrush2 PROPERTIES WIN32_EXECUTABLE TRUE)
            if(MSVC)
                # Keep standard `int main(int, char**)` entry under /SUBSYSTEM:WINDOWS.
                target_link_options(gigahrush2 PRIVATE "/ENTRY:mainCRTStartup")
            endif()
        endif()

        set(_giga_win_rc "${CMAKE_SOURCE_DIR}/assets/gigahrush2.rc")
        if(EXISTS "${_giga_win_rc}")
            target_sources(gigahrush2 PRIVATE "${_giga_win_rc}")
            set_source_files_properties("${_giga_win_rc}" PROPERTIES
                COMPILE_DEFINITIONS
                    "GIGA_VERSION_MAJOR=${GIGA_VERSION_MAJOR};GIGA_VERSION_MINOR=${GIGA_VERSION_MINOR};GIGA_VERSION_PATCH=${GIGA_VERSION_PATCH};GIGA_VERSION_TWEAK=${GIGA_VERSION_TWEAK};GIGA_VERSION_STRING=\"${GIGA_VERSION_FULL}\"")
            if(EXISTS "${CMAKE_SOURCE_DIR}/assets/gigahrush2.ico")
                set_property(SOURCE "${_giga_win_rc}" APPEND PROPERTY
                    COMPILE_DEFINITIONS
                        "GIGA_APP_ICON_RC_PATH=\"${CMAKE_SOURCE_DIR}/assets/gigahrush2.ico\"")
            endif()
        endif()
    elseif(APPLE)
        set_target_properties(gigahrush2 PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_BUNDLE_NAME "GigaHrush 2"
            MACOSX_BUNDLE_GUI_IDENTIFIER "com.tenevikgames.gigahrush2"
            MACOSX_BUNDLE_BUNDLE_VERSION "${GIGA_VERSION_FULL}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${GIGA_VERSION_STRING}"
            MACOSX_BUNDLE_INFO_STRING "GigaHrush 2 ${GIGA_VERSION_STRING}")
        if(EXISTS "${CMAKE_SOURCE_DIR}/assets/gigahrush2.icns")
            set_target_properties(gigahrush2 PROPERTIES
                MACOSX_BUNDLE_ICON_FILE "gigahrush2.icns")
            install(FILES "${CMAKE_SOURCE_DIR}/assets/gigahrush2.icns"
                DESTINATION "gigahrush2.app/Contents/Resources")
        endif()
    endif()
endif()

# ---- Install layout (flat for dev/Win/Linux; Contents/Resources for macOS .app)
if(TARGET gigahrush2)
    set(_giga_res_prefix "")
    if(APPLE AND GIGA_RELEASE_PACKAGE)
        set(_giga_res_prefix "gigahrush2.app/Contents/Resources/")
    endif()

    install(TARGETS gigahrush2
        RUNTIME DESTINATION .
        BUNDLE DESTINATION .)

    set(_giga_pkg_spv_files ${_giga_spv_files})
    if(GIGA_RELEASE_PACKAGE AND _giga_pkg_spv_files)
        list(FILTER _giga_pkg_spv_files EXCLUDE REGEX "/bitmask_stand\\.comp\\.spv$")
    endif()
    if(_giga_pkg_spv_files)
        install(FILES ${_giga_pkg_spv_files}
            DESTINATION "${_giga_res_prefix}shaders")
    endif()

    if(IS_DIRECTORY "${CMAKE_SOURCE_DIR}/data/textures")
        install(DIRECTORY "${CMAKE_SOURCE_DIR}/data/textures/"
            DESTINATION "${_giga_res_prefix}data/textures"
            FILES_MATCHING PATTERN "*.ktx2")
    endif()

    if(IS_DIRECTORY "${CMAKE_SOURCE_DIR}/data/sounds")
        install(DIRECTORY "${CMAKE_SOURCE_DIR}/data/sounds/"
            DESTINATION "${_giga_res_prefix}data/sounds"
            FILES_MATCHING
                PATTERN "*.wav"
                PATTERN "*.ogg"
                PATTERN "*.opus"
                PATTERN "*.flac")
    endif()

    if(IS_DIRECTORY "${CMAKE_SOURCE_DIR}/assets/fonts")
        install(DIRECTORY "${CMAKE_SOURCE_DIR}/assets/fonts/"
            DESTINATION "${_giga_res_prefix}assets/fonts"
            FILES_MATCHING
                PATTERN "*.ttf"
                PATTERN "*.otf"
                PATTERN "*.ttc"
                PATTERN "LICENSE.txt")
    endif()

    if(IS_DIRECTORY "${CMAKE_SOURCE_DIR}/assets/lore")
        install(DIRECTORY "${CMAKE_SOURCE_DIR}/assets/lore/"
            DESTINATION "${_giga_res_prefix}assets/lore"
            FILES_MATCHING
                PATTERN "*.tsv")
    endif()

    if(WIN32)
        install(FILES $<TARGET_RUNTIME_DLLS:gigahrush2>
            DESTINATION .)
        if(GIGA_RELEASE_PACKAGE AND GIGA_BUNDLE_CRT)
            set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION .)
            include(InstallRequiredSystemLibraries)
        endif()
    endif()

    if(APPLE AND GIGA_RELEASE_PACKAGE)
        set(GIGA_MACOS_MOLTENVK_ICD "" CACHE FILEPATH
            "Optional MoltenVK_icd.json to stage into Contents/Resources/vulkan/icd.d")
        if(GIGA_MACOS_MOLTENVK_ICD AND EXISTS "${GIGA_MACOS_MOLTENVK_ICD}")
            install(FILES "${GIGA_MACOS_MOLTENVK_ICD}"
                DESTINATION "${_giga_res_prefix}vulkan/icd.d")
        endif()
    endif()
endif()

# ---- CPack (Steam / standalone archive) -----------------------------------
if(GIGA_RELEASE_PACKAGE)
    set(CPACK_PACKAGE_NAME "GigaHrush2")
    set(CPACK_PACKAGE_VENDOR "TENEVIK GAMES")
    set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "GigaHrush 2")
    set(CPACK_PACKAGE_VERSION_MAJOR ${GIGA_VERSION_MAJOR})
    set(CPACK_PACKAGE_VERSION_MINOR ${GIGA_VERSION_MINOR})
    set(CPACK_PACKAGE_VERSION_PATCH ${GIGA_VERSION_PATCH})
    set(CPACK_PACKAGE_VERSION "${GIGA_VERSION_STRING}")
    set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
    set(CPACK_VERBATIM_VARIABLES YES)

    if(WIN32)
        set(CPACK_GENERATOR "ZIP")
        set(CPACK_PACKAGE_FILE_NAME
            "gigahrush2-${GIGA_VERSION_STRING}-win64")
    elseif(APPLE)
        set(CPACK_GENERATOR "DragNDrop")
        set(CPACK_DMG_VOLUME_NAME "GigaHrush 2")
        set(CPACK_DMG_FORMAT "UDZO")
        set(CPACK_PACKAGE_FILE_NAME
            "gigahrush2-${GIGA_VERSION_STRING}-macos-${CMAKE_SYSTEM_PROCESSOR}")
    else()
        set(CPACK_GENERATOR "TGZ")
        set(CPACK_PACKAGE_FILE_NAME
            "gigahrush2-${GIGA_VERSION_STRING}-linux-${CMAKE_SYSTEM_PROCESSOR}")
    endif()

    include(CPack)
endif()
