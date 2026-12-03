dillen_add_component(
    project_dillen_presentation
    SOURCES
        client_state.cpp
        client_state.hpp
        control_tree.cpp
        control_tree.hpp
        mechanism_panel.cpp
        mechanism_panel.hpp
        overlay.cpp
        overlay.hpp
        frozen_presentation_catalog.cpp
        frozen_presentation_catalog.hpp
        gui_asset_catalog.cpp
        gui_asset_catalog.hpp
        presentation_compiler.cpp
        presentation_compiler.hpp
        presentation_schema.cpp
        presentation_schema.hpp
        presentation_view.cpp
        presentation_view.hpp
        text_atlas.cpp
        text_atlas.hpp
        # asset/ -- compiles a Presentation asset (a declared map_* kind) into
        # a runtime lookup or a decoded texture. Nothing here is map-specific
        # data itself, only the loading/decoding of it.
        asset/map_index_raster.cpp
        asset/map_index_raster.hpp
        asset/map_boundary_groups.cpp
        asset/map_boundary_groups.hpp
        asset/map_byte_raster.cpp
        asset/map_byte_raster.hpp
        asset/map_mode.cpp
        asset/map_mode.hpp
        asset/parse_unsigned.hpp
        asset/tga_image.cpp
        asset/tga_image.hpp
        asset/bitmap_font.cpp
        asset/bitmap_font.hpp
        asset/dds_image.cpp
        asset/dds_image.hpp
        asset/gui_button_effect.cpp
        asset/gui_button_effect.hpp
        asset/masked_sprite.hpp
        asset/image_binding.hpp
        asset/localisation_csv.cpp
        asset/localisation_csv.hpp
        # geometry/ -- map-space math and geometry generation, all of it
        # headless-testable: no GL, no window, no GPU.
        geometry/map_view.cpp
        geometry/map_view.hpp
        geometry/province_projection.cpp
        geometry/province_projection.hpp
        geometry/province_centroids.cpp
        geometry/province_centroids.hpp
        geometry/map_line_mesh.cpp
        geometry/map_line_mesh.hpp
        # interaction/ -- turns camera gestures and picks into camera state,
        # commands and identity, ahead of anything the GL backend does with
        # them.
        interaction/map_camera_controller.cpp
        interaction/map_camera_controller.hpp
        interaction/map_command.cpp
        interaction/map_command.hpp
        interaction/map_entity_index.cpp
        interaction/map_entity_index.hpp
        interaction/debug_console.cpp
        interaction/debug_console.hpp
    PUBLIC_LINKS
        dillen::hash_register
        dillen::kernel
        dillen::presentation_contract
        dillen::world
        dillen::runtime
        dillen::presentation::gui
    PRIVATE_LINKS
        dillen::map_adapter
        freetype
    # Every subdirectory is on the same public include path as the root, so
    # an existing #include "map_byte_raster.hpp" (in gl/, apps/, debug/,
    # adapter/) keeps resolving unchanged -- this split moved files, not
    # names, and no call site anywhere had to change because of it.
    PUBLIC_INCLUDE_DIRS
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/asset"
        "${CMAKE_CURRENT_SOURCE_DIR}/geometry"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction"
)

add_library(dillen::presentation ALIAS project_dillen_presentation)
