# The bottom of the dependency graph.
#
# No PUBLIC_LINKS, deliberately: this module owns the arithmetic every other
# module's identities are built out of, so anything it could reach would
# become something the whole engine depends on. architecture_guard_probe
# declares it with an empty allowed-include set for the same reason.
dillen_add_component(
    project_dillen_hash_register
    SOURCES
        hash_primitive.hpp
        hash_primitive.cpp
        fingerprint_mixer.hpp
        symbol_registry.hpp
        symbol_registry.cpp
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_library(dillen::hash_register ALIAS project_dillen_hash_register)
