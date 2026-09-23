dillen_add_component(
    project_dillen_presentation_contract
    SOURCES
        presentation_asset.cpp
        presentation_asset.hpp
    PUBLIC_LINKS
        dillen::kernel
        dillen::source
        dillen::hash_register
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_library(
    dillen::presentation_contract
    ALIAS project_dillen_presentation_contract
)
