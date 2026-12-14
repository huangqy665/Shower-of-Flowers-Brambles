cmake_minimum_required(VERSION 3.20)

project(ProjectDillen VERSION 1.0.0 LANGUAGES CXX)

include(CTest)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(DillenTargets)

option(
    DILLEN_BUILD_STANDALONE_RUNTIME
    "Build the standalone Dillen parser, kernel, world and runtime"
    ON
)
option(
    DILLEN_BUILD_PRESENTATION
    "Build the presentation layer and the dependencies only it needs"
    ON
)
option(
    DILLEN_BUILD_MAP_RENDERER
    "Build the OpenHOI3-derived Godot map host and Dillen native bridge"
    OFF
)
option(DILLEN_BUILD_LEGACY_GL_HELPERS "Build the independent SDL/OpenGL GUI and picking helpers" OFF)
option(DILLEN_BUILD_MANAGED_MAP "Build the Godot C# map project with the native bridge" ON)

if(DILLEN_BUILD_MAP_RENDERER)
    # The C++ runtime is linked into the native library loaded by Godot.
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

# The renderer is a backend for the presentation layer; it cannot exist
# without it.
if(DILLEN_BUILD_MAP_RENDERER AND
   (NOT DILLEN_BUILD_STANDALONE_RUNTIME OR NOT DILLEN_BUILD_PRESENTATION))
    message(FATAL_ERROR
        "DILLEN_BUILD_MAP_RENDERER requires "
        "DILLEN_BUILD_STANDALONE_RUNTIME and DILLEN_BUILD_PRESENTATION"
    )
endif()

dillen_define_project_options()

# Third-party sources exist for the presentation layer and nothing else, so a
# build without it configures none of them.
#
# FreeType turns font bytes into CPU coverage bitmaps. The Godot host consumes
# those bitmaps through the native GUI bridge; SDL is only an optional legacy
# helper and is not required by the map renderer.
add_subdirectory(lib)
add_subdirectory(src)
if(DILLEN_BUILD_MAP_RENDERER)
    add_subdirectory(lib/map/native)
endif()
# Applications guard themselves.
#
# This used to be behind DILLEN_BUILD_MAP_RENDERER, because the only
# application here needed a window. A headless content generator does not, and
# leaving the whole directory behind the renderer switch would mean one could
# only be configured alongside SDL, a display and a GPU.

if(BUILD_TESTING)
    add_subdirectory(tests)
    # The map module's own debug probes -- see debug/CMakeLists.txt for why
    # they are not in tests/.
    add_subdirectory(debug)
endif()
