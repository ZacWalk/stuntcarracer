cmake_minimum_required(VERSION 3.21)

project(stuntcarracer LANGUAGES CXX VERSION 1.0.0)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Statically linked CRT, so the executable runs with no redistributable. Set
# before the platform layer is pulled in, so it is built the same way.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# GCC keeps CMake's defaults: -g for Debug, -O3 for Release.
# Release and RelWithDebInfo are compiled for speed with full inlining (/O2 /Ob2).
# CMake's MSVC RelWithDebInfo downgrades /O2's implied /Ob2 to /Ob1; replace /Ob1
# with /Ob2 for C and C++ before any library is added.
if(MSVC)
    set(CMAKE_CXX_FLAGS_DEBUG "/Od /Zi /RTC1 /D_DEBUG")
    set(CMAKE_CXX_FLAGS_RELEASE "/O2 /Ob2 /Oi /Ot /Oy /GT /GF /Gy /fp:fast /Zi /DNDEBUG")
    foreach(_scr_lang IN ITEMS C CXX)
        if(DEFINED CMAKE_${_scr_lang}_FLAGS_RELWITHDEBINFO)
            string(REGEX REPLACE "(^| )/Ob1( |$)" "\\1/Ob2\\2"
                CMAKE_${_scr_lang}_FLAGS_RELWITHDEBINFO "${CMAKE_${_scr_lang}_FLAGS_RELWITHDEBINFO}")
        endif()
    endforeach()
endif()

# libdesktop's pin is in cmake/dd-dependencies.json. A sibling ../libdesktop checkout is built in its place when there
# is one, so a local edit there reaches this build at once; CI and a fresh clone build the pin.
option(DD_SIBLINGS "Build a dependency from the sibling checkout its declaration names, where one exists" ON)
include(FetchContent)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dependencies.cmake")
dd_load_dependencies("${CMAKE_CURRENT_SOURCE_DIR}/cmake/dd-dependencies.json")

# Track data, samples and road textures are compiled in as byte arrays and
# looked up by file name — see platform::embedded_resource_data.
file(GLOB SCR_TRACKS  "${CMAKE_CURRENT_SOURCE_DIR}/Tracks/*.bin")
file(GLOB SCR_SOUNDS  "${CMAKE_CURRENT_SOURCE_DIR}/Sounds/*.wav")
file(GLOB SCR_BITMAPS "${CMAKE_CURRENT_SOURCE_DIR}/Bitmap/*.bmp")

libdesktop_add_app(stuntcarracer
    SOURCES
        src/game.backdrop.cpp
        src/game.cpp
        src/game.drive.cpp
        src/game.opponent.cpp
        src/game.tests.cpp
        src/game.track.cpp
        src/game_view.cpp
        src/main.cpp
        src/render.scene.cpp
    ICON src/res/stuntcarracer.ico
    DESCRIPTION "Stunt Car Racer"
    OUTPUT_NAME stunt-car-racer-64
    EMBED       ${SCR_TRACKS} ${SCR_SOUNDS} ${SCR_BITMAPS}
)

target_link_libraries(stuntcarracer PRIVATE libdesktop::ui)

target_include_directories(stuntcarracer PRIVATE src)
if(MSVC)
    target_compile_options(stuntcarracer PRIVATE /W4 /MP)

    target_link_options(stuntcarracer PRIVATE
        /DEBUG
        $<$<CONFIG:Release>:/OPT:REF>
        $<$<CONFIG:Release>:/OPT:ICF>
    )
else()
    target_compile_options(stuntcarracer PRIVATE -Wall -Wextra)
endif()

set_target_properties(stuntcarracer PROPERTIES
    DEBUG_POSTFIX d
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}/exe"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG "${CMAKE_SOURCE_DIR}/exe"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_SOURCE_DIR}/exe"
)

include(CTest)
if(BUILD_TESTING)
    add_executable(stuntcarracer_tests tests/smoke.cpp)
    if(MSVC)
        target_compile_options(stuntcarracer_tests PRIVATE /W4)
    else()
        target_compile_options(stuntcarracer_tests PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME stuntcarracer_unit COMMAND stuntcarracer_tests)
    set_tests_properties(stuntcarracer_unit PROPERTIES TIMEOUT 30 LABELS "stuntcarracer;headless")

    add_test(NAME stuntcarracer_selftest COMMAND stuntcarracer -test)
    set_tests_properties(stuntcarracer_selftest PROPERTIES TIMEOUT 120 LABELS "stuntcarracer;headless")

    # The game's agent session, driven as an agent drives it, out of sight.
    libdesktop_add_agent_test(stuntcarracer LABELS "stuntcarracer;headless")
    find_package(Python3 3.9 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME stuntcarracer-mcp
            COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/test_mcp_session.py"
                    "${libdesktop_SOURCE_DIR}/tools" "$<TARGET_FILE:stuntcarracer>")
        set_tests_properties(stuntcarracer-mcp PROPERTIES LABELS "stuntcarracer;headless" TIMEOUT 120)
        if(NOT WIN32)
            set_tests_properties(stuntcarracer-mcp PROPERTIES ENVIRONMENT "SDL_VIDEODRIVER=offscreen;SDL_AUDIO_DRIVER=dummy")
        endif()
    endif()
endif()