dillen_add_component(
    project_dillen_runtime
    SOURCES
        algorithm_execution_budget.cpp
        algorithm_execution_budget.hpp
        algorithm_runtime.cpp
        algorithm_runtime.hpp
        bytecode_transaction.cpp
        bytecode_transaction.hpp
        execution_profile.hpp
        read_path.cpp
        read_path.hpp
        query_evaluator.cpp
        query_evaluator.hpp
        semantic_algorithm_executor.cpp
        semantic_algorithm_executor.hpp
        controlled_script_vm.cpp
        controlled_script_vm.hpp
        declarative_algorithm_vm.cpp
        declarative_algorithm_vm.hpp
        kernel_runtime.cpp
        kernel_runtime.hpp
        prepared_lua.cpp
        prepared_lua.hpp
        context_call_runtime.cpp
        mechanism_scheduler.cpp
        mechanism_scheduler.hpp
        world_query_snapshot.cpp
        world_query_snapshot.hpp
    PUBLIC_INCLUDE_DIRS "${CMAKE_CURRENT_SOURCE_DIR}"
    PUBLIC_LINKS
        dillen::kernel
        dillen::world
)

add_library(dillen::runtime ALIAS project_dillen_runtime)
target_link_libraries(project_dillen_runtime PRIVATE dillen::lua)

# Stackless semantic continuations require C++20 only in the Runtime library.
target_compile_features(project_dillen_runtime PRIVATE cxx_std_20)
