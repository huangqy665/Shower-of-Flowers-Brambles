# Map-module debug probes.
#
# Split out of tests/CMakeLists.txt so the map GL renderer, its content
# pipeline and its interaction/camera math have their own probe area,
# separate from both the generic Kernel/Gameplay probes and the generic
# Presentation/GUI probes (window, control tree, data binding) that remain in
# tests/ -- those are a different subsystem that happens to share the
# dillen::presentation library target, not part of this split.
#
# This is a pure relocation: every probe here still builds and registers with
# CTest exactly as it did in tests/, same dillen_add_probe function (now
# shared, in cmake/DillenTargets.cmake), same guards, same working directory.
# Nothing here is exempt from the standard verification gate.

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
        dillen_add_probe(map_line_mesh_probe dillen::presentation)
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
        # The GL smoke target.
        #
        # It IS registered with CTest, but with a skip code rather than a pass: on
        # a machine with no GPU or no display it exits 77 and CTest reports
        # "Skipped", which is the honest answer. It used to exit 0 there and to be
        # left out of the listing entirely -- so a machine that COULD have run it
        # never did, and a renderer regression could reach a green board.
        #
        # Everything it could otherwise prove is proved headless by map_view_probe,
        # map_index_raster_probe and province_projection_probe; what only it can
        # say is that the backend turns those results into the right pixels.
        if(DILLEN_BUILD_MAP_RENDERER)
            add_executable(map_renderer_smoke "map_renderer_smoke.cpp")
            dillen_configure_target(map_renderer_smoke)
            target_link_libraries(
                map_renderer_smoke
                PRIVATE
                    dillen::host
                    dillen::presentation
                    dillen::presentation::gl
                    dillen::persistence
            )
            add_test(NAME map_renderer_smoke COMMAND map_renderer_smoke)
            set_tests_properties(
                map_renderer_smoke
                PROPERTIES
                    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/.."
                    SKIP_RETURN_CODE 77
            )

            # The GUI pass, on real pixels.
            #
            # Links SDL directly, which no other probe does, because it needs
            # a GL context and GuiRenderer deliberately does not create one --
            # in a real frame the window belongs to the host that also owns
            # the map. Everything upstream of the GL call is gated headless by
            # gui_interpreter_probe, gui_draw_list_probe and
            # gui_vertex_builder_probe; what only this can say is that the
            # state the renderer sets matches what those vertices assume.
            add_executable(gui_renderer_smoke "gui_renderer_smoke.cpp")
            dillen_configure_target(gui_renderer_smoke)
            target_link_libraries(
                gui_renderer_smoke
                PRIVATE
                    dillen::presentation::gl
                    dillen::presentation::gui
                    SDL3::SDL3-static
            )
            add_test(NAME gui_renderer_smoke COMMAND gui_renderer_smoke)
            set_tests_properties(
                gui_renderer_smoke
                PROPERTIES
                    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}/.."
                    SKIP_RETURN_CODE 77
            )
        endif()
        # TEMPORARY diagnostic, not a CTest probe -- see the header comment
        # in river_ribbon_probe.cpp. Meant to be removed once the river
        # ribbon geometry bug it was written to chase down is found.
        add_executable(river_ribbon_probe "river_ribbon_probe.cpp")
        dillen_configure_target(river_ribbon_probe)
        target_link_libraries(
            river_ribbon_probe
            PRIVATE
                dillen::host
                dillen::presentation
        )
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
