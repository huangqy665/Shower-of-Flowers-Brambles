dillen_add_component(
    project_dillen_host
    SOURCES
        cli_inspector.cpp
        cli_inspector.hpp
        declared_session.cpp
        declared_session.hpp
        standalone_session.cpp
        standalone_session.hpp
        standalone_memory_profile.cpp
        standalone_memory_profile.hpp
        world_clock.cpp
        world_clock.hpp
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
    PUBLIC_LINKS
        dillen::connector
        dillen::world
        dillen::runtime
        dillen::persistence
)

add_library(dillen::host ALIAS project_dillen_host)
if(WIN32 AND MSVC)
    target_sources(project_dillen_host INTERFACE
        "$<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:${PROJECT_SOURCE_DIR}/cmake/windows_heap.manifest>"
    )
endif()

add_executable(project_dillen_cli standalone_main.cpp "${CMAKE_CURRENT_SOURCE_DIR}/../../Launcher/main.cpp")
dillen_configure_target(project_dillen_cli)
target_link_libraries(project_dillen_cli PRIVATE dillen::host)
set_target_properties(
    project_dillen_cli
    PROPERTIES
        OUTPUT_NAME "project-dillen"
        RUNTIME_OUTPUT_DIRECTORY "${PROJECT_BINARY_DIR}/bin"
)
