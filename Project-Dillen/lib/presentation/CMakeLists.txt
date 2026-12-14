dillen_add_component(
    project_dillen_presentation
    SOURCES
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
        # Shared image, font and GUI assets.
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
        # Generic console tooling; map interactions are registered by lib/map.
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
    # lib/map adds its public include directories to this same target.
    PUBLIC_INCLUDE_DIRS
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/asset"
        "${CMAKE_CURRENT_SOURCE_DIR}/interaction"
)

add_library(dillen::presentation ALIAS project_dillen_presentation)
