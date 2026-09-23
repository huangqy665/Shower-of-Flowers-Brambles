dillen_add_component(
    project_dillen_external
    SOURCES
        external_document.cpp
        external_document.hpp
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
    PUBLIC_LINKS
        dillen::source
)

add_library(dillen::external ALIAS project_dillen_external)
