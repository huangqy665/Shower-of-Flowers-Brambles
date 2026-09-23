dillen_add_component(
    project_dillen_source
    SOURCES
        source_diagnostic.cpp
        source_diagnostic.hpp
        source_provenance.cpp
        source_provenance.hpp
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_library(dillen::source ALIAS project_dillen_source)
