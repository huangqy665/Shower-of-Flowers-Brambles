dillen_add_component(
    project_dillen_syntax
    SOURCES
        syntax_document.hpp
        syntax_parser.cpp
        syntax_parser.hpp
    PUBLIC_LINKS
        dillen::source
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_library(dillen::syntax ALIAS project_dillen_syntax)
