# Applications.
#
# Deliberately NOT under src/. architecture_guard_probe walks src/ and resolves
# every quoted include to an owning module; an executable that wires several
# libraries together is not one of them, and nothing links it.
#
# Each application is guarded by what it actually needs rather than the
# directory being guarded as a whole.

if(DILLEN_BUILD_STANDALONE_RUNTIME)
    add_executable(dillen_native_world native_world/main.cpp)
    target_link_libraries(dillen_native_world PRIVATE dillen::host)
    dillen_configure_target(dillen_native_world)
endif()

# Need a window, a display and a GPU.
if(DILLEN_BUILD_MAP_RENDERER)
    add_executable(dillen_map_viewer map_viewer/main.cpp)
    target_link_libraries(
        dillen_map_viewer
        PRIVATE
            dillen::host
            dillen::presentation
            dillen::presentation::gl
    )
    dillen_configure_target(dillen_map_viewer)

    add_subdirectory(political_viewer)
    add_subdirectory(map_mode_debug)
    add_subdirectory(event_test)
    add_subdirectory(game)
endif()
