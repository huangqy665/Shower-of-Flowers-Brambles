add_executable(dillen_event_test main.cpp font_backend.cpp font_backend.hpp)
dillen_configure_target(dillen_event_test)
target_link_libraries(
    dillen_event_test
    PRIVATE
        dillen::host
        dillen::interaction_adapter
        dillen::presentation
        dillen::presentation::gl
        SDL3::SDL3-static
)

if(WIN32)
    target_link_libraries(dillen_event_test PRIVATE gdi32)
endif()

if(BUILD_TESTING)
    add_test(NAME event_interactive_check COMMAND dillen_event_test --check)
    set_tests_properties(event_interactive_check PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/..")
endif()
