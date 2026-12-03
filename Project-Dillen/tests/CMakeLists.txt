if(DILLEN_BUILD_STANDALONE_RUNTIME)
    # The native-world executable is optional in frontend-test builds.
    # Register its startup test only when the executable target exists.
    if(TARGET dillen_native_world)
        add_test(
            NAME native_world_startup
            COMMAND ${CMAKE_COMMAND}
                "-DNATIVE_EXE=$<TARGET_FILE:dillen_native_world>"
                "-DCONTENT_ROOT=${PROJECT_SOURCE_DIR}/../Dillen-Game"
                "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/native_world_startup"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/native_world_startup.cmake"
        )
        set_tests_properties(native_world_startup PROPERTIES TIMEOUT 600)
    endif()
    dillen_add_probe(architecture_guard_probe)
    dillen_add_probe(source_provenance_probe dillen::source)
    dillen_add_probe(native_source_layout_probe dillen::frontend)
    dillen_add_probe(native_state_timeline_probe dillen::frontend)
    dillen_add_probe(native_state_binding_probe dillen::authoring dillen::world)
    dillen_add_probe(native_state_session_probe dillen::host)
    dillen_add_probe(native_assembly_session_probe dillen::host dillen::persistence)
    dillen_add_probe(native_event_session_probe dillen::host dillen::persistence)
    dillen_add_probe(semantic_object_probe dillen::host dillen::persistence)
    dillen_add_probe(context_program_probe dillen::runtime dillen::world)
    dillen_add_probe(structured_component_authoring_probe dillen::authoring)
    add_executable(native_corpus_inventory "native_corpus_inventory.cpp")
    dillen_configure_target(native_corpus_inventory)
    target_link_libraries(native_corpus_inventory PRIVATE dillen::parser dillen::authoring)
    dillen_add_probe(
        native_semantic_binding_probe
        dillen::authoring
        dillen::parser
    )
    dillen_add_probe(mechanism_ids_probe dillen::kernel)
    dillen_add_probe(persistent_collections_probe dillen::kernel)
    # The frozen identity record. Registered with only dillen::kernel so it
    # exists in every configuration; the presentation section compiles in
    # when that closure is built.
    dillen_add_probe(stable_identity_golden_probe dillen::kernel)
    dillen_add_probe(symbol_registry_probe dillen::kernel)
    dillen_add_probe(
        content_digest_golden_probe
        dillen::kernel
        dillen::presentation_contract
    )
    dillen_add_probe(
        diagnostic_naming_probe
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(mechanism_registry_probe dillen::kernel)
    dillen_add_probe(static_definition_registry_probe dillen::kernel)
    dillen_add_probe(static_definition_composition_probe dillen::kernel)
    dillen_add_probe(
        static_definition_authoring_probe
        dillen::authoring
        dillen::runtime
    )
    dillen_add_probe(static_definition_table_authoring_probe dillen::authoring)
    dillen_add_probe(algorithm_semantic_ir_probe dillen::kernel)
    dillen_add_probe(
        semantic_authoring_probe
        dillen::authoring
        dillen::kernel
    )
    dillen_add_probe(
        semantic_scope_effect_probe
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(
        semantic_interaction_probe
        dillen::authoring
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(
        semantic_static_definition_scope_probe
        dillen::authoring
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(
        algorithm_fault_span_probe
        dillen::authoring
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(
        semantic_query_scope_probe
        dillen::authoring
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    # Temporary diagnostic setting.
    # This probe includes recursive Context Condition tests.
    # Remove after the Runtime Executor becomes non-recursive.
    if(MSVC AND TARGET semantic_query_scope_probe)
        target_link_options(
            semantic_query_scope_probe
            PRIVATE "/STACK:8388608"
        )
    endif()
    dillen_add_probe(
        query_scope_binding_probe
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(
        presentation_query_authoring_probe
        dillen::authoring
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(
        politics_reference_probe
        dillen::authoring
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(
        espionage_reference_probe
        dillen::authoring
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(ruleset_composition_probe dillen::kernel)
    dillen_add_probe(runtime_catalog_probe dillen::kernel)
    dillen_add_probe(
        algorithm_runtime_probe
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(fixed_point_probe dillen::kernel)
    dillen_add_probe(algorithm_lifecycle_fault_probe dillen::runtime)
    dillen_add_probe(persistence_replay_probe dillen::persistence)
    dillen_add_probe(
        entity_world_slice_probe
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(declarative_algorithm_vm_probe dillen::runtime)
    dillen_add_probe(
        capability_invocation_probe
        dillen::kernel
        dillen::world
        dillen::runtime
        dillen::persistence
    )
    dillen_add_probe(
        scale_probe
        dillen::kernel
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(
        thread_contract_probe
        dillen::kernel
        dillen::world
        dillen::runtime
        dillen::persistence
    )
    dillen_add_probe(
        controlled_script_probe
        dillen::runtime
        dillen::persistence
        dillen::authoring
    )
    dillen_add_probe(parser_syntax_probe dillen::parser)
    dillen_add_probe(parser_pipeline_probe dillen::parser)
    dillen_add_probe(
        authoring_pipeline_probe
        dillen::authoring
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(
        authoring_compile_golden_probe
        dillen::authoring
        dillen::kernel
        dillen::persistence
    )
    dillen_add_probe(
        dsl_read_operand_probe
        dillen::authoring
        dillen::world
        dillen::runtime
    )
    dillen_add_probe(
        demo_0_5_vertical_slice_probe
        dillen::host
    )
    dillen_add_probe(
        authoring_frontend_golden_probe
        dillen::authoring
        dillen::kernel
        dillen::persistence
    )
    dillen_add_probe(
        authoring_diagnostic_contract_probe
        dillen::authoring
        dillen::parser
    )
    # Everything in this block needs the presentation layer, so none of it
    # is registered without it. That is what makes
    # DILLEN_BUILD_PRESENTATION=OFF a real configuration rather than a
    # switch that breaks the build: a pure standalone tree carries no
    # presentation targets, no probes for them and none of the third-party
    # sources that exist only to serve them. The map-rendering-specific
    # probes that used to sit in this file now live in debug/ instead --
    # see debug/CMakeLists.txt.
    if(DILLEN_BUILD_PRESENTATION)
        dillen_add_probe(native_gui_binding_probe dillen::presentation)
        dillen_add_probe(native_topbar_flag_probe dillen::presentation dillen::authoring)
        dillen_add_probe(native_gui_interaction_probe dillen::presentation)
        dillen_add_probe(
            native_interaction_panel_probe
            dillen::host
            dillen::interaction_adapter
            dillen::presentation
        )
        dillen_add_probe(
            gui_query_publisher_probe
            dillen::interaction_adapter
            dillen::presentation_contract
            dillen::world
        )
        # Links dillen::presentation explicitly. dillen::standalone deliberately
        # does not, so this is the only target in the tree that pulls it in.
        dillen_add_probe(
            presentation_boundary_probe
            dillen::host
            dillen::presentation
        )
        dillen_add_probe(
            text_atlas_probe
            dillen::host
            dillen::presentation
        )
        dillen_add_probe(
            control_query_binding_probe
            dillen::authoring
            dillen::kernel
            dillen::world
            dillen::runtime
            dillen::presentation
        )

        # The identity record gains presentation's two local hashes.
        target_link_libraries(
            stable_identity_golden_probe PRIVATE dillen::presentation)
        target_compile_definitions(
            stable_identity_golden_probe PRIVATE DILLEN_GOLDEN_PRESENTATION=1)
        dillen_add_probe(
            bitmap_font_probe
            dillen::host
            dillen::presentation
        )
        dillen_add_probe(
            font_package_probe
            dillen::host
            dillen::presentation
        )
        # Links ONLY the interpreter. Not dillen::presentation, not
        # dillen::host -- the target has an empty link list and this probe is
        # the demonstration that it is usable that way: a GUI document resolved
        # with no world, no catalog and no window anywhere in the process.
        dillen_add_probe(
            gui_interpreter_probe
            dillen::presentation::gui
        )
        dillen_add_probe(
            gui_draw_list_probe
            dillen::presentation::gui
        )
        dillen_add_probe(
            gui_vertex_builder_probe
            dillen::presentation::gui
        )
        dillen_add_probe(
            gui_event_router_probe
            dillen::presentation::gui
        )
        dillen_add_probe(
            gui_text_layout_probe
            dillen::presentation::gui
        )
        dillen_add_probe(
            gui_corpus_coverage_probe
            dillen::presentation::gui
        )
        dillen_add_probe(
            gui_asset_catalog_probe
            dillen::presentation
        )
        dillen_add_probe(localisation_csv_probe dillen::presentation)
        dillen_add_probe(debug_console_probe dillen::presentation)
        dillen_add_probe(
            gui_product_path_probe
            dillen::host
            dillen::presentation
        )
        dillen_add_probe(
            control_tree_probe
            dillen::host
            dillen::presentation
        )
        dillen_add_probe(
            client_state_probe
            dillen::host
            dillen::presentation
            dillen::persistence
        )
        dillen_add_probe(presentation_binding_probe dillen::host)
        # A runtime Query Binding failure names the line it was
        # written on -- checked against the real .dasset, not against
        # a number the probe invented.
        dillen_add_probe(
            query_fault_span_probe
            dillen::host
            dillen::presentation
        )
    endif()
    dillen_add_probe(standalone_host_probe dillen::host)
    dillen_add_probe(dillen_demo_1_0_probe dillen::host)
endif()
