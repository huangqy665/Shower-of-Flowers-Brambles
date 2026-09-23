dillen_add_component(
    project_dillen_adapter
    SOURCES
        adapter_migration.cpp
        adapter_migration.hpp
        mapping_profile.cpp
        mapping_profile.hpp
        projection_artifact.cpp
        projection_artifact.hpp
    PUBLIC_LINKS
        dillen::kernel
        dillen::source
        dillen::external
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_library(dillen::adapter ALIAS project_dillen_adapter)

add_subdirectory(map)
