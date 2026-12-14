# Independent GL helpers, built only with DILLEN_BUILD_LEGACY_GL_HELPERS.
# lib/map registers the GPU picking sources after this target is created.
dillen_add_component(
    project_dillen_presentation_gl
    SOURCES
        # The GUI backend remains independent of the map surface.
        gui_renderer.cpp
        gui_renderer.hpp
    PUBLIC_LINKS
        dillen::presentation
        dillen::presentation::gui
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
)

target_link_libraries(
    project_dillen_presentation_gl
    PRIVATE SDL3::SDL3-static
)

add_library(
    dillen::presentation::gl
    ALIAS project_dillen_presentation_gl
)
