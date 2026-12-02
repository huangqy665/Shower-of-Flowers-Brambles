add_executable(dillen_event_test main.cpp font_backend.cpp font_backend.hpp session_map.hpp ../native_world_inspector.hpp)
dillen_configure_target(dillen_event_test)
target_link_libraries(
    dillen_event_test
    PRIVATE
        dillen::host
        dillen::persistence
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
    add_test(NAME event_historical_world_check COMMAND dillen_event_test --world 1936.1.1 --subject CHI --check)
    set_tests_properties(event_historical_world_check PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/.." TIMEOUT 600)
    add_test(NAME native_world_session_window_check COMMAND dillen_event_test --world 1936.1.1 --subject CHI --session-smoke)
    set_tests_properties(native_world_session_window_check PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/.." TIMEOUT 1500 RUN_SERIAL TRUE)
    add_test(NAME native_country_lifecycle_window_check COMMAND dillen_event_test --world 1936.1.1 --subject CHI --lifecycle-smoke)
    add_test(NAME native_military_window_check COMMAND dillen_event_test --world 1936.1.1 --subject CHI --military-smoke)
    add_test(NAME native_simulation_window_check COMMAND dillen_event_test --world 1936.1.1 --subject CHI --simulation-smoke)
    add_test(NAME native_diplomacy_window_check COMMAND dillen_event_test --world 1936.1.1 --subject CHI --round10-diplomacy-smoke)
    add_test(NAME native_ai_policy_window_check COMMAND dillen_event_test --world 1936.1.1 --subject CHI --round11-policy-smoke)
    set_tests_properties(native_ai_policy_window_check PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/.." TIMEOUT 1800 RUN_SERIAL TRUE)
    set_tests_properties(native_diplomacy_window_check PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/.." TIMEOUT 1800 RUN_SERIAL TRUE)
    set_tests_properties(native_simulation_window_check PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/.." TIMEOUT 1800 RUN_SERIAL TRUE)
    set_tests_properties(native_military_window_check PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/.." TIMEOUT 1500 RUN_SERIAL TRUE)
    set_tests_properties(native_country_lifecycle_window_check PROPERTIES WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/.." TIMEOUT 1500 RUN_SERIAL TRUE)
endif()
