dillen_add_component(
    project_dillen_frontend
    SOURCES
        initial_world_program.hpp
        language_document.cpp
        language_document.hpp
        language_frontend.cpp
        language_frontend.hpp
        language_ids.hpp
        language_syntax.cpp
        language_syntax.hpp
        lua_document.cpp
        lua_document.hpp
        native_source_layout.cpp
        native_source_layout.hpp
    PUBLIC_LINKS
        dillen::parser
)

add_library(dillen::frontend ALIAS project_dillen_frontend)
target_link_libraries(project_dillen_frontend PRIVATE dillen::lua)
