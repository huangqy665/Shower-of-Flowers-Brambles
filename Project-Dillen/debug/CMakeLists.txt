# Map-module debug probes.
#
# Split out of tests/CMakeLists.txt so the map GL renderer, its content
# pipeline and its interaction/camera math have their own probe area,
# separate from both the generic Kernel/Gameplay probes and the generic
# Presentation/GUI probes (window, control tree, data binding) that remain in
# tests/ -- those are a different subsystem that happens to share the
# dillen::presentation library target, not part of this split.
#
# Existing data/camera probes use the shared dillen_add_probe helper.

if(DILLEN_BUILD_STANDALONE_RUNTIME)
    add_executable(port_link_import "port_link_import.cpp")
    dillen_configure_target(port_link_import)
    target_link_libraries(port_link_import PRIVATE dillen::map_adapter dillen::syntax)
    add_executable(province_terrain_import "province_terrain_import.cpp")
    dillen_configure_target(province_terrain_import)
    target_link_libraries(province_terrain_import PRIVATE dillen::map_adapter dillen::syntax)
    # No presentation dependency: raw raster import and the headless map
    # scale/performance probe both build without a window or a GL context.
    dillen_add_probe(province_raster_import_probe dillen::map_adapter)
    dillen_add_probe(world_map_scale_probe dillen::host)

    if(DILLEN_BUILD_PRESENTATION)
        dillen_add_probe(world_map_content_probe dillen::map_adapter)
        dillen_add_probe(
            province_map_emitter_probe
            dillen::map_adapter
            dillen::host
        )
        dillen_add_probe(
            map_command_probe
            dillen::host
            dillen::presentation
            dillen::persistence
        )
        dillen_add_probe(map_view_probe dillen::presentation)
        dillen_add_probe(tga_image_probe dillen::presentation)
        dillen_add_probe(dds_image_probe dillen::presentation)
        dillen_add_probe(
            map_mode_probe
            dillen::host
            dillen::presentation
        )
        dillen_add_probe(
            map_camera_controller_probe
            dillen::presentation
        )
        dillen_add_probe(
            province_centroids_probe
            dillen::presentation
            dillen::map_adapter
        )
        dillen_add_probe(
            world_map_durability_probe
            dillen::host
            dillen::presentation
            dillen::persistence
        )
        if(TARGET project_dillen_map_gui)
            target_link_libraries(map_mode_probe PRIVATE project_dillen_map_gui)
            target_compile_definitions(map_mode_probe PRIVATE DILLEN_PROBE_DESKTOP_MAP_PROJECTOR)
            if(TARGET project_dillen_desktop)
                target_link_libraries(map_mode_probe PRIVATE project_dillen_desktop)
                target_compile_features(map_mode_probe PRIVATE cxx_std_20)
                target_compile_definitions(map_mode_probe PRIVATE DILLEN_PROBE_SURFACE_STATE)
            endif()
            add_executable(gui_renderer_smoke gui_renderer_smoke.cpp)
            dillen_configure_target(gui_renderer_smoke)
            target_link_libraries(gui_renderer_smoke PRIVATE project_dillen_map_gui)
            if(TARGET project_dillen_graphics)
                add_custom_target(map_host_smoke
                    COMMAND "$<TARGET_FILE:project_dillen_cli>" --window --session "${DILLEN_GRAPHICS_SESSION}"
                        --graphics-package "${PROJECT_BINARY_DIR}/bin/$<CONFIG>/map.dgl" --headless --smoke
                    DEPENDS project_dillen_graphics
                    VERBATIM)
            endif()
        endif()
        dillen_add_probe(
            map_index_raster_probe
            dillen::host
            dillen::presentation
            dillen::map_adapter
        )
        dillen_add_probe(
            province_projection_probe
            dillen::host
            dillen::presentation
        )
    endif()
endif()
