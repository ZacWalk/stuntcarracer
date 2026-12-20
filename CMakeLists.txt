cmake_minimum_required(VERSION 3.21)

project(stuntcarracer LANGUAGES C VERSION 1.1.0)

# compile_commands.json for the static analysers (.csa.psd1), listing the game's sources as well as the libraries'.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
option(DD_SANITIZE "Instrument the application, tests and dependencies with AddressSanitizer" OFF)
if(DD_SANITIZE)
    if(MSVC)
        foreach(_lang IN ITEMS C CXX)
            string(REGEX REPLACE "/RTC[1csu]+" "" CMAKE_${_lang}_FLAGS_DEBUG "${CMAKE_${_lang}_FLAGS_DEBUG}")
        endforeach()
        add_compile_options(/fsanitize=address)
        add_link_options(/INCREMENTAL:NO)
    elseif(CMAKE_C_COMPILER_ID STREQUAL "GNU")
        add_compile_options(-fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address,undefined)
    else()
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address)
    endif()
endif()

# Statically linked CRT, so the executable runs with no redistributable. Set
# before the platform layer is pulled in, so it is built the same way.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# GCC keeps CMake's defaults: -g for Debug, -O3 for Release.
# Release and RelWithDebInfo are compiled for speed with full inlining (/O2 /Ob2).
# CMake's MSVC RelWithDebInfo downgrades /O2's implied /Ob2 to /Ob1; replace /Ob1
# with /Ob2 for C before any library is added.
if(MSVC)
    foreach(_scr_lang IN ITEMS C)
        if(DEFINED CMAKE_${_scr_lang}_FLAGS_RELWITHDEBINFO)
            string(REGEX REPLACE "(^| )/Ob1( |$)" "\\1/Ob2\\2"
                CMAKE_${_scr_lang}_FLAGS_RELWITHDEBINFO "${CMAKE_${_scr_lang}_FLAGS_RELWITHDEBINFO}")
        endif()
    endforeach()
endif()

# dd's C settings, the same script in every repository: dd_c_target(target) on every first-party C target.
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dd-c.cmake")

# libdesktop's pin is in cmake/dd-dependencies.json. A sibling ../libdesktop checkout is built in its place when there
# is one, so a local edit there reaches this build at once; CI and a fresh clone build the pin.
option(DD_SIBLINGS "Build a dependency from the sibling checkout its declaration names, where one exists" ON)
include(FetchContent)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dependencies.cmake")
dd_load_dependencies("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dd-dependencies.json")
if(NOT TARGET libdesktop::draw)
    message(FATAL_ERROR "Stunt Car Racer needs libdesktop's C17 views and draw API. The selected libdesktop is the old C++ API; use a sibling C17 libdesktop checkout until a published C17 revision is pinned.")
endif()

# Track data, samples and road textures are compiled in and looked up by file name through sys's resources
# (sys_resource_bytes).
file(GLOB SCR_TRACKS  "${CMAKE_CURRENT_SOURCE_DIR}/Tracks/*.bin")
file(GLOB SCR_SOUNDS  "${CMAKE_CURRENT_SOURCE_DIR}/Sounds/*.wav")
file(GLOB SCR_BITMAPS "${CMAKE_CURRENT_SOURCE_DIR}/Bitmap/*.bmp")

# What the game is, and the tests build it too: everything but the entry, scr_main.c.
set(SCR_GAME_SOURCES
    src/scr_backdrop.c
    src/scr_drive.c
    src/scr_game.c
    src/scr_game.h
    src/scr_opponent.c
    src/scr_scene.c
    src/scr_scene.h
    src/scr_track.c
    src/scr_view.c
    src/scr_view.h
)

# The simulation must give the same bits on every build as the golden digests record them (tests/race_tests.c): keep
# MSVC's /fp:precise, never /fp:fast, and keep GCC and Clang from fusing a multiply and an add.
set(SCR_FP_OPTIONS "")
if(NOT MSVC)
    set(SCR_FP_OPTIONS -ffp-contract=off)
endif()

libdesktop_add_app(stuntcarracer
    SOURCES
        src/scr_main.c
        ${SCR_GAME_SOURCES}
    ICON src/res/stuntcarracer.ico
    DESCRIPTION "Stunt Car Racer"
    OUTPUT_NAME stunt-car-racer-64
    EMBED       ${SCR_TRACKS} ${SCR_SOUNDS} ${SCR_BITMAPS}
)
dd_c_target(stuntcarracer)
target_link_libraries(stuntcarracer PRIVATE libdesktop::ui)
target_include_directories(stuntcarracer PRIVATE src include)
target_compile_options(stuntcarracer PRIVATE ${SCR_FP_OPTIONS})
if(MSVC)
    target_compile_options(stuntcarracer PRIVATE /MP /fp:precise)
    target_link_options(stuntcarracer PRIVATE
        /DEBUG
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>
    )
endif()

set_target_properties(stuntcarracer PROPERTIES
    DEBUG_POSTFIX d
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/exe"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${PROJECT_SOURCE_DIR}/exe"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${PROJECT_SOURCE_DIR}/exe"
)
if(DD_SANITIZE)
    set_target_properties(stuntcarracer PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/exe"
        RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_CURRENT_BINARY_DIR}/exe")
endif()

include(CTest)
if(BUILD_TESTING)
    # The game's suites, one program over the game's sources (tests/stuntcarracer_tests.h), a test for each suite. The
    # tracks and the golden digests are fixtures, read from the repository.
    add_executable(stuntcarracer_tests
        tests/command_tests.c
        tests/dd_test.h
        tests/physics_tests.c
        tests/race_tests.c
        tests/scene_tests.c
        tests/stuntcarracer_tests.h
        tests/stuntcarracer_tests_main.c
        ${SCR_GAME_SOURCES}
    )
    dd_c_target(stuntcarracer_tests)
    target_include_directories(stuntcarracer_tests PRIVATE src include tests)
    target_link_libraries(stuntcarracer_tests PRIVATE libdesktop::platform libdesktop::ui libdesktop::draw)
    target_compile_options(stuntcarracer_tests PRIVATE ${SCR_FP_OPTIONS})
    if(MSVC)
        target_compile_options(stuntcarracer_tests PRIVATE /fp:precise)
    endif()
    foreach(suite IN ITEMS physics commands scene race)
        add_test(NAME stuntcarracer-${suite}
            COMMAND stuntcarracer_tests --data "${CMAKE_CURRENT_SOURCE_DIR}" "${suite}.*")
        set_tests_properties(stuntcarracer-${suite} PROPERTIES TIMEOUT 120 LABELS "stuntcarracer;headless")
    endforeach()

    # The vendored dd.h and dd_test.h are dd's own (cmake/dd-h.cmake).
    add_test(NAME dd-h COMMAND ${CMAKE_COMMAND} -DROOT=${PROJECT_SOURCE_DIR} -P ${PROJECT_SOURCE_DIR}/cmake/dd-h.cmake)
    set_tests_properties(dd-h PROPERTIES LABELS "stuntcarracer;headless")

    # dd's allocation-site test: no C source of the game's calls the C runtime's allocator, or passes it on. The
    # tests' runner, tests/dd_test.h, takes its tally's memory from malloc, as every repository's does.
    add_test(NAME alloc-sites COMMAND "${CMAKE_COMMAND}" "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}" "-DDIRS=src;tests"
        "-DALLOWED=tests/dd_test.h" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/alloc-sites.cmake")
    set_tests_properties(alloc-sites PROPERTIES LABELS "stuntcarracer;headless" TIMEOUT 60
        PASS_REGULAR_EXPRESSION "alloc-sites: [1-9][0-9]* C files checked, none allocates outside the base")

    # The game's agent session, driven as an agent drives it, out of sight.
    libdesktop_add_agent_test(stuntcarracer LABELS "stuntcarracer;headless")
    find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME stuntcarracer-mcp
            COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/test_mcp_session.py"
                    "${libdesktop_SOURCE_DIR}/tools" "$<TARGET_FILE:stuntcarracer>")
        set_tests_properties(stuntcarracer-mcp PROPERTIES LABELS "stuntcarracer;headless" TIMEOUT 120)
        if(APPLE)
            set_tests_properties(stuntcarracer-mcp PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
        elseif(NOT WIN32)
            set_tests_properties(stuntcarracer-mcp PROPERTIES
                ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIO_DRIVER=dummy;DBUS_SESSION_BUS_ADDRESS=disabled:")
        endif()
    endif()
endif()