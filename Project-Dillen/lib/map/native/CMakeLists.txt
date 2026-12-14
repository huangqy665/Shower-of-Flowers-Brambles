# This directory is configured after the C++ runtime targets exist.
add_library(project_dillen_map_gui STATIC
    dillen_gui_bridge.cpp dillen_gui_bridge.h dillen_gui_session.hpp
    dillen_gui_jpeg.cpp
    desktop_map_projection.cpp desktop_map_projection.hpp
    "${CMAKE_CURRENT_SOURCE_DIR}/../../desktop/desktop_gui.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../desktop/desktop_model.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../desktop/desktop_model_storage.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../desktop/desktop_profile.cpp")
dillen_configure_target(project_dillen_map_gui)
target_link_libraries(project_dillen_map_gui PUBLIC
    dillen::host dillen::presentation dillen::interaction_adapter)
target_include_directories(project_dillen_map_gui PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../../desktop")
set_target_properties(project_dillen_map_gui PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN YES)
add_library(project_dillen_map_native SHARED dillen_map_bridge.cpp dillen_map_bridge.h
    map_area_layout.cpp map_area_layout.hpp
    map_text_layer.cpp map_text_layer.hpp)
dillen_configure_target(project_dillen_map_native)
target_compile_definitions(project_dillen_map_native PRIVATE DILLEN_MAP_BRIDGE_BUILD)
target_link_libraries(project_dillen_map_native PRIVATE project_dillen_map_gui)
target_include_directories(project_dillen_map_native PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
if(WIN32)
    target_link_libraries(project_dillen_map_gui PRIVATE gdi32)
endif()
set_target_properties(project_dillen_map_native PROPERTIES
    OUTPUT_NAME dillen_map_bridge
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
    LIBRARY_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/map-host/native"
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/map-host/native")
add_library(dillen::map_native ALIAS project_dillen_map_native)

set(DILLEN_MAP_GODOT_PROJECT "${CMAKE_CURRENT_SOURCE_DIR}/../godot" CACHE PATH "Dillen Godot project directory")
set(DILLEN_GODOT_EXECUTABLE "" CACHE FILEPATH "Path to the Godot .NET executable (needed to run the map)")
if(NOT DILLEN_GODOT_EXECUTABLE)
    find_program(_DILLEN_GODOT NAMES godot-mono godot4-mono godot Godot)
    if(_DILLEN_GODOT)
        set(DILLEN_GODOT_EXECUTABLE "${_DILLEN_GODOT}" CACHE FILEPATH "Path to the Godot .NET executable" FORCE)
    endif()
endif()

if(DILLEN_BUILD_MANAGED_MAP)
    find_program(DILLEN_DOTNET_EXECUTABLE NAMES dotnet REQUIRED)
    execute_process(COMMAND "${DILLEN_DOTNET_EXECUTABLE}" --list-sdks
        RESULT_VARIABLE _dotnet_result OUTPUT_VARIABLE _dotnet_sdks)
    if(NOT _dotnet_result EQUAL 0 OR NOT _dotnet_sdks MATCHES "(^|\n)([89]|[1-9][0-9]+)\\.")
        message(FATAL_ERROR "The managed map needs a .NET SDK (8 or newer), not just the runtime. Set DILLEN_DOTNET_EXECUTABLE or turn off DILLEN_BUILD_MANAGED_MAP.")
    endif()
    if(NOT DILLEN_GODOT_EXECUTABLE OR NOT EXISTS "${DILLEN_GODOT_EXECUTABLE}")
        message(WARNING "Launching --window requires Godot .NET. Set DILLEN_GODOT_EXECUTABLE or pass --godot.")
    endif()
    # Running a source project with Godot --path loads the Debug assembly.
    # This is independent of the C++ native library's Debug/Release choice.
    add_custom_target(project_dillen_map_managed ALL
        COMMAND "${CMAKE_COMMAND}" -E env --unset=LIB "${DILLEN_DOTNET_EXECUTABLE}" build "${DILLEN_MAP_GODOT_PROJECT}/Dillen.Map.csproj"
            --configuration Debug --nologo
        WORKING_DIRECTORY "${DILLEN_MAP_GODOT_PROJECT}"
        COMMENT "Building the OpenHOI3-derived Godot map host"
        VERBATIM)
    add_dependencies(project_dillen_map_managed project_dillen_map_native)
endif()

if(TARGET project_dillen_cli)
    target_sources(project_dillen_cli PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../desktop/map_host_launcher.cpp")
    target_include_directories(project_dillen_cli PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../desktop")
    if(WIN32)
        target_link_libraries(project_dillen_cli PRIVATE shell32)
    endif()
    target_compile_definitions(project_dillen_cli PRIVATE
        DILLEN_GODOT_ENABLED
        "DILLEN_GODOT_PROJECT_DIR=\"${DILLEN_MAP_GODOT_PROJECT}\""
        "DILLEN_GODOT_NATIVE_LIBRARY=\"$<TARGET_FILE:project_dillen_map_native>\""
        "DILLEN_GODOT_EXECUTABLE=\"${DILLEN_GODOT_EXECUTABLE}\"")
    add_dependencies(project_dillen_cli project_dillen_map_native)
    if(TARGET project_dillen_map_managed)
        add_dependencies(project_dillen_cli project_dillen_map_managed)
    endif()
endif()
