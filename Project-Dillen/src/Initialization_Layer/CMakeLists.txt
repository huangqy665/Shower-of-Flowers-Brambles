dillen_add_component(
    project_dillen_initialization
    SOURCES
        archive.hpp
        catalog_archive.cpp
        catalog_archive.hpp
        native_archive.cpp
        native_archive.hpp
        input_manifest.cpp
        input_manifest.hpp
        prepared_content.cpp
        prepared_content.hpp
        product_store.cpp
        product_store.hpp
        session_builder.cpp
        session_declaration_loader.cpp
        session_declaration_loader.hpp
        standalone_session.cpp
        standalone_session.hpp
        standalone_memory_profile.cpp
        standalone_memory_profile.hpp
        world_clock.cpp
        world_clock.hpp
    PUBLIC_LINKS dillen::connector dillen::world dillen::runtime dillen::persistence
)
add_library(dillen::initialization ALIAS project_dillen_initialization)
target_compile_features(project_dillen_initialization PRIVATE cxx_std_20)
file(GLOB_RECURSE product_sources CONFIGURE_DEPENDS
    "${PROJECT_SOURCE_DIR}/src/*.cpp" "${PROJECT_SOURCE_DIR}/src/*.hpp"
    "${PROJECT_SOURCE_DIR}/lib/lua/src/*.c" "${PROJECT_SOURCE_DIR}/lib/lua/src/*.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${product_sources})
set(product_abi "dillen.products.v1;${CMAKE_SYSTEM_PROCESSOR};${CMAKE_CXX_COMPILER_ID};${CMAKE_CXX_COMPILER_VERSION};${CMAKE_SIZEOF_VOID_P}")
foreach(product_source IN LISTS product_sources)
    file(SHA256 "${product_source}" source_hash)
    string(APPEND product_abi "${source_hash}")
endforeach()
string(SHA256 product_key "${product_abi}")
set_source_files_properties(product_store.cpp PROPERTIES COMPILE_DEFINITIONS "DILLEN_PRODUCT_ABI=\"${product_key}\"")
if(MSVC)
    target_compile_options(project_dillen_initialization PRIVATE /bigobj)
endif()
