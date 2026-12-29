# This directory is configured after the C++ runtime targets exist.
add_library(project_dillen_map_gui STATIC
    dillen_gui_bridge.cpp ../contracts/dillen_gui_bridge.h dillen_gui_session.hpp
    dillen_gui_jpeg.cpp
    ../../desktop/desktop_map_projection.cpp ../../desktop/desktop_map_projection.hpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../../desktop/desktop_gui.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../desktop/desktop_model.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../desktop/desktop_model_storage.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../desktop/desktop_profile.cpp")
dillen_configure_target(project_dillen_map_gui)
target_link_libraries(project_dillen_map_gui PUBLIC
    dillen::host dillen::presentation dillen::interaction_adapter)
target_include_directories(project_dillen_map_gui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../contracts" "${CMAKE_CURRENT_SOURCE_DIR}/../../desktop")
set_target_properties(project_dillen_map_gui PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
add_library(project_dillen_map_native STATIC dillen_map_bridge.cpp ../contracts/dillen_map_bridge.h
    map_area_layout.cpp map_area_layout.hpp
    map_text_layer.cpp map_text_layer.hpp)
dillen_configure_target(project_dillen_map_native)
target_link_libraries(project_dillen_map_native PUBLIC project_dillen_map_gui)
target_include_directories(project_dillen_map_native PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
if(WIN32)
    target_link_libraries(project_dillen_map_gui PRIVATE gdi32)
endif()
add_library(dillen::map_native ALIAS project_dillen_map_native)

find_package(OpenGL REQUIRED)
add_library(project_dillen_desktop STATIC
    ../contracts/map_snapshot.hpp
    ../desktop/map_host_launcher.cpp
    ../desktop/map_session.cpp
    ../desktop/gui_canvas.cpp
    ../gl/surface_device.cpp
    ../gl/surface_state.cpp
    ../gl/surface_overlays.cpp
    ../gl/surface_renderer.cpp)
dillen_configure_target(project_dillen_desktop)
target_compile_features(project_dillen_desktop PRIVATE cxx_std_20)
target_include_directories(project_dillen_desktop PUBLIC "../desktop" PRIVATE "../gl")
target_link_libraries(project_dillen_desktop PRIVATE dillen::map_native
    dillen::presentation::gl SDL3::SDL3-static OpenGL::GL)
if(BUILD_TESTING)
    target_compile_definitions(project_dillen_map_native PRIVATE DILLEN_DESKTOP_SMOKE)
    target_include_directories(project_dillen_map_native PRIVATE "${PROJECT_SOURCE_DIR}/debug")
    target_compile_definitions(project_dillen_desktop PRIVATE DILLEN_DESKTOP_SMOKE)
    target_include_directories(project_dillen_desktop PRIVATE "${PROJECT_SOURCE_DIR}/debug")
endif()
target_compile_definitions(project_dillen_cli PRIVATE DILLEN_DESKTOP_ENABLED)
target_link_libraries(project_dillen_cli PRIVATE project_dillen_desktop)

if(DILLEN_GRAPHICS_SESSION)
    file(RELATIVE_PATH desktop_session "${PROJECT_BINARY_DIR}/bin" "${DILLEN_GRAPHICS_SESSION}")
    if(CMAKE_CONFIGURATION_TYPES AND NOT IS_ABSOLUTE "${desktop_session}")
        set(desktop_session "../${desktop_session}")
    endif()
    target_compile_definitions(project_dillen_desktop PRIVATE DILLEN_DEFAULT_DESKTOP_SESSION="${desktop_session}")
    find_program(DILLEN_DOTNET_EXECUTABLE NAMES dotnet REQUIRED)
    set(pack_root "${PROJECT_BINARY_DIR}/graphics/$<CONFIG>")
    if(CMAKE_CONFIGURATION_TYPES)
        set(pack_file "${PROJECT_BINARY_DIR}/bin/$<CONFIG>/map.dgl")
    else()
        set(pack_file "${PROJECT_BINARY_DIR}/bin/map.dgl")
    endif()
    set(compiler_root "${CMAKE_CURRENT_SOURCE_DIR}/../prepare")
    file(GLOB_RECURSE compiler_sources CONFIGURE_DEPENDS "${compiler_root}/*.cs")
    get_filename_component(pack_game "${DILLEN_GRAPHICS_SESSION}" DIRECTORY)
    get_filename_component(pack_game "${pack_game}" DIRECTORY)
    file(GLOB_RECURSE effect_inputs CONFIGURE_DEPENDS
        "${pack_game}/presentation/gfx/FX/*"
        "${pack_game}/assembly/map/*.dasset"
        "${pack_game}/presentation/map_world/*"
        "${pack_game}/presentation/map/*"
        "${pack_game}/presentation/interface/*.gfx"
        "${pack_game}/map/*")
    add_custom_command(OUTPUT "${pack_file}"
        COMMAND "${CMAKE_COMMAND}" -E env --unset=LIB "${DILLEN_DOTNET_EXECUTABLE}" build
            "${compiler_root}/Graphics.csproj" --configuration Release --nologo
            "--artifacts-path" "${pack_root}/compiler" -o "${pack_root}/offline"
        COMMAND "${CMAKE_COMMAND}" -E env DILLEN_INITIALIZATION_MODE=auto
            "$<TARGET_FILE:project_dillen_cli>" --session "${DILLEN_GRAPHICS_SESSION}" --export-map-input "${pack_root}/source"
        COMMAND "${CMAKE_COMMAND}" -E env DILLEN_INITIALIZATION_MODE=auto
            "${DILLEN_DOTNET_EXECUTABLE}" "${pack_root}/offline/Graphics.dll"
            --input "${pack_root}/source" --cache-root "${pack_root}/cache" --output "${pack_file}"
        DEPENDS project_dillen_cli "${compiler_root}/Graphics.csproj" ${compiler_sources} ${effect_inputs} "${DILLEN_GRAPHICS_SESSION}"
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/.."
        COMMENT "Preparing OpenHOI3 graphics for native execution"
        VERBATIM)
    add_custom_target(project_dillen_openings
        COMMAND "${CMAKE_COMMAND}" -E env DILLEN_INITIALIZATION_MODE=auto
            "$<TARGET_FILE:project_dillen_cli>" --session "${DILLEN_GRAPHICS_SESSION}" --initialize-only
        DEPENDS "${pack_file}"
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/.."
        COMMENT "Validating and preparing declared opening worlds"
        VERBATIM)
    add_custom_target(project_dillen_graphics ALL)
    add_dependencies(project_dillen_graphics project_dillen_openings)
endif()
