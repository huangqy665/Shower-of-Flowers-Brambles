dillen_add_component(
    project_dillen_import_pipeline
    SOURCES
        generated_source.cpp
        generated_source.hpp
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
    PUBLIC_LINKS
        dillen::parser
        dillen::adapter
)

add_library(dillen::import_pipeline ALIAS project_dillen_import_pipeline)
