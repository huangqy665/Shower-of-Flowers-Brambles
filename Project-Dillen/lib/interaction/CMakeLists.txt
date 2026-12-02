dillen_add_component(
    project_dillen_interaction_adapter
    SOURCES
        native_interaction_panel.cpp
        native_interaction_panel.hpp
        gui_query_publisher.cpp
        gui_query_publisher.hpp
    PUBLIC_LINKS
        dillen::frontend
        dillen::runtime
        dillen::kernel
        dillen::presentation_contract
        dillen::presentation::gui
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_library(dillen::interaction_adapter ALIAS project_dillen_interaction_adapter)
