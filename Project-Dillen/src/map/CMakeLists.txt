dillen_add_component(
    project_dillen_map_adapter
    SOURCES
        raster_province_centroids.cpp
        raster_province_centroids.hpp
        province_content_emitter.cpp
        province_content_emitter.hpp
        province_raster_import.cpp
        province_raster_import.hpp
        terrain_definitions.cpp
        terrain_definitions.hpp
    PUBLIC_LINKS
        dillen::kernel
        dillen::syntax
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_library(dillen::map_adapter ALIAS project_dillen_map_adapter)
