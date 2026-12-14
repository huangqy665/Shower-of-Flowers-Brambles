dillen_add_component(
    project_dillen_interaction_adapter
    SOURCES
        native_interaction_panel.cpp
        native_interaction_panel.hpp
        gui_query_publisher.cpp
        gui_query_publisher.hpp
        gui_binding_value.hpp
        gui_text_publisher.cpp
        gui_text_publisher.hpp
        gui_resource_publisher.cpp
        gui_resource_publisher.hpp
        gui_list_publisher.cpp
        gui_list_publisher.hpp
        gui_command_router.cpp
        gui_command_router.hpp
        gui_console_binding.cpp
        gui_console_binding.hpp
        gui_condition_binding.cpp
        gui_condition_binding.hpp
        gui_binary_table.cpp
        gui_binary_table.hpp
        gui_session_operations.cpp
        gui_session_operations.hpp
    PUBLIC_LINKS
        dillen::frontend
        dillen::runtime
        dillen::host
        dillen::kernel
        dillen::presentation_contract
        dillen::presentation::gui
    PRIVATE_LINKS
        dillen::hash_register
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_library(dillen::interaction_adapter ALIAS project_dillen_interaction_adapter)
