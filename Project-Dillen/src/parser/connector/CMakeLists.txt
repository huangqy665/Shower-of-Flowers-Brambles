dillen_add_component(
    project_dillen_connector
    SOURCES
        semantic_lowering.cpp
        authoring_parser.hpp
        language_connector.cpp
        language_connector.hpp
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
        source_identity.hpp
        session_declaration.cpp
        session_declaration.hpp
        authoring_pipeline.cpp
        authoring_pipeline.hpp
    PUBLIC_LINKS
        dillen::frontend
        dillen::kernel
        dillen::presentation_contract
)

add_library(dillen::connector ALIAS project_dillen_connector)
add_library(dillen::authoring ALIAS project_dillen_connector)
