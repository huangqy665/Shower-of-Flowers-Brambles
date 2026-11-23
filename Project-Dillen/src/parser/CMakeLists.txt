dillen_add_component(
    project_dillen_parser
    SOURCES
        diagnostic.cpp
        diagnostic.hpp
        delimited_source.cpp
        delimited_source.hpp
        file_catalog.cpp
        file_catalog.hpp
        native_source_layout.cpp
        native_source_layout.hpp
        parse_result.hpp
        parser_cursor.cpp
        parser_cursor.hpp
        path_pattern.cpp
        path_pattern.hpp
        parser_registry.cpp
        parser_registry.hpp
        resolver.cpp
        resolver.hpp
        source_buffer.cpp
        source_buffer.hpp
        template.hpp
        template_registry.cpp
        template_registry.hpp
        token.cpp
        token.hpp
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
    PUBLIC_LINKS
        dillen::hash_register
        dillen::source
        dillen::syntax
)

add_library(dillen::parser ALIAS project_dillen_parser)
