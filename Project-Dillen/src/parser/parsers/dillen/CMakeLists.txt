dillen_add_component(
    project_dillen_authoring
    SOURCES
        authoring_parser.cpp
        authoring_parser.hpp
        native_semantic_binding.cpp
        native_semantic_binding.hpp
        native_state_binding.cpp
        native_state_binding.hpp
        native_assembly_binding.cpp
        native_assembly_binding.hpp
        native_definition_binding.cpp
        native_definition_binding.hpp
        static_entity_binding.cpp
        static_entity_binding.hpp
        initial_world_program.hpp
        authoring_pipeline.cpp
        authoring_pipeline.hpp
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
    PUBLIC_LINKS
        dillen::parser
        dillen::kernel
        dillen::presentation_contract
)

add_library(dillen::authoring ALIAS project_dillen_authoring)
