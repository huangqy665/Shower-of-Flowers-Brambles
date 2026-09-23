if(DILLEN_BUILD_STANDALONE_RUNTIME)
    dillen_add_probe(architecture_guard_probe)
    dillen_add_probe(source_provenance_probe dillen::source)
    dillen_add_probe(external_import_probe dillen::external)
    dillen_add_probe(mapping_profile_probe dillen::adapter)
    dillen_add_probe(mechanism_ids_probe dillen::kernel)
    # The frozen identity record. Registered with only dillen::kernel so it
    # exists in every configuration; the presentation and HOI3 sections
    # compile in when those closures are built.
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
        dillen::kernel
        dillen::world
        dillen::runtime
    )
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
    dillen_add_probe(projection_adapter_probe dillen::adapter)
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
    # The end of the provenance chain: a parse error in generated Dillen
    # source, traced back to the corpus line that caused it.
    dillen_add_probe(
        generated_source_trace_probe
        dillen::authoring
        dillen::import_pipeline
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

if(DILLEN_BUILD_HOI3_COMPATIBILITY)
    dillen_add_probe(
        mechanism_instance_store_probe
        dillen::kernel
        dillen::compatibility::hoi3_worldbuilder
    )
    dillen_add_probe(
        mechanism_transaction_probe
        dillen::kernel
        dillen::runtime
        dillen::compatibility::hoi3_worldbuilder
    )
    dillen_add_probe(
        mechanism_runtime_pipeline_probe
        dillen::kernel
        dillen::runtime
        dillen::compatibility::hoi3_worldbuilder
    )

    set(DILLEN_HOI3_PARSER_PROBES
        building_definition_slice_probe
        country_tag_slice_probe
        country_definition_slice_probe
        country_history_slice_probe
        province_region_slice_probe
        province_history_slice_probe
        unit_type_slice_probe
        technology_slice_probe
        unit_model_slice_probe
        order_of_battle_slice_probe
    )
    foreach(probe IN LISTS DILLEN_HOI3_PARSER_PROBES)
        dillen_add_probe(${probe} dillen::compatibility::hoi3_parser)
    endforeach()

    dillen_add_probe(
        static_rules_projection_probe
        dillen::authoring
        dillen::compatibility::hoi3_parser
        dillen::compatibility::hoi3_worldbuilder
    )
    dillen_add_probe(
        diplomacy_history_slice_probe
        dillen::compatibility::hoi3_parser
        dillen::compatibility::hoi3_worldbuilder
    )
    dillen_add_probe(
        war_history_slice_probe
        dillen::compatibility::hoi3_parser
        dillen::compatibility::hoi3_worldbuilder
    )
    dillen_add_probe(
        world_builder_probe
        dillen::compatibility::hoi3_worldbuilder
    )
    dillen_add_probe(
        scenario_launch_pipeline_probe
        dillen::compatibility::hoi3_parser
        dillen::compatibility::hoi3_worldbuilder
    )

    # The identity record gains the import closure's nine.
    target_link_libraries(
        stable_identity_golden_probe
        PRIVATE dillen::compatibility::hoi3_content)
    target_compile_definitions(
        stable_identity_golden_probe PRIVATE DILLEN_GOLDEN_HOI3=1)
endif()
