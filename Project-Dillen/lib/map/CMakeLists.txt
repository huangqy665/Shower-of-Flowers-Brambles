# Own all map source lists here while retaining the existing library targets.
# Map state depends on PresentationView; keeping the target avoids a new
# presentation-to-map-to-presentation dependency cycle.
# lib/CMakeLists.txt configures this directory after the owning targets.

target_sources(
    project_dillen_presentation
    PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/asset/map_boundary_groups.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/asset/map_boundary_groups.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/asset/map_byte_raster.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/asset/map_byte_raster.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/asset/map_index_raster.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/asset/map_mode.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/asset/map_mode.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/asset/parse_unsigned.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/geometry/map_view.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/geometry/map_view.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/geometry/province_centroids.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/geometry/province_centroids.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/geometry/province_projection.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/geometry/province_projection.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction/client_state.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction/client_state.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction/gpu_picking.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction/gpu_picking.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction/map_camera.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction/map_camera.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction/map_command.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction/map_command.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction/map_entity_index.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction/map_entity_index.hpp"
)

target_include_directories(
    project_dillen_presentation
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}/asset"
        "${CMAKE_CURRENT_SOURCE_DIR}/geometry"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction"
)

if(TARGET project_dillen_presentation_gl)
    target_sources(
        project_dillen_presentation_gl
        PRIVATE
            "${CMAKE_CURRENT_SOURCE_DIR}/gl/gpu_picking_gl.cpp"
            "${CMAKE_CURRENT_SOURCE_DIR}/gl/gpu_picking_gl.hpp"
    )
    target_include_directories(
        project_dillen_presentation_gl
        PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/gl"
    )
endif()

# The Godot host and its native bridge are registered after src/host.
# No SDL desktop map target remains.
