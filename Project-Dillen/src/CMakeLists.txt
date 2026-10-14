if(DILLEN_BUILD_STANDALONE_RUNTIME)
    # Declared first: it is the bottom of the graph and links nothing.
    add_subdirectory(hash_register)
    add_subdirectory(source)
    add_subdirectory(syntax)
    add_subdirectory(kernel)
    add_subdirectory(presentation_contract)
    add_subdirectory(world)
    add_subdirectory(runtime)
    add_subdirectory(persistence)
    add_subdirectory(parser)
    add_subdirectory(parser/parsers/dillen)
    add_subdirectory(adapter/map)
    if(DILLEN_BUILD_PRESENTATION)
        # The GUI interpreter depends only on the shared syntax frontend. It is
        # declared before presentation so the dependency still runs one way:
        # Presentation -> GUI interpreter, never GUI interpreter -> Kernel or
        # Runtime.
        add_subdirectory(presentation/gui)
        add_subdirectory(adapter/interaction)
        add_subdirectory(presentation)
        if(DILLEN_BUILD_MAP_RENDERER)
            add_subdirectory(presentation/gl)
        endif()
    endif()
    add_subdirectory(host)

    # NOTE: dillen::presentation is built but deliberately NOT linked into
    # dillen::standalone.
    #
    # The property this buys, stated exactly: NOTHING AUTHORITATIVE DEPENDS ON
    # PRESENTATION. dillen::standalone does not link it, and
    # architecture_guard_probe fails the build if any module includes one of
    # its headers, so removing it is a mechanical deletion -- the directory,
    # the add_subdirectory line just above, and the probes that test it --
    # rather than a refactor of anything that matters.
    #
    # DILLEN_BUILD_PRESENTATION=OFF is the same statement made at configure
    # time: no presentation targets, no probes that need them, and none of the
    # third-party sources that exist only for them. That option is what makes
    # the deletability claim checkable rather than asserted -- a pure
    # standalone build stopped carrying FreeType the moment it existed.
    #
    # Linking presentation here would lose the real property the moment
    # anything convenient leaked across, and nothing would notice. A probe that
    # needs it links dillen::presentation on its own.
    add_library(project_dillen_standalone INTERFACE)
    add_library(dillen::standalone ALIAS project_dillen_standalone)
    target_link_libraries(
        project_dillen_standalone
        INTERFACE
            dillen::kernel
            dillen::hash_register
            dillen::source
            dillen::syntax
            dillen::world
            dillen::runtime
            dillen::persistence
            dillen::parser
            dillen::authoring
    )

endif()
