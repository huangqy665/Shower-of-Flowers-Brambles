# The GUI interpreter: a declarative widget tree, resolved against data it is
# handed, with no idea where the data came from or who draws the result.
#
# Migrated from hoi3oracle/src/gui/model, where it was written as the script-GUI
# core for an injected HOI3 process. The reason it can move at all is the reason
# it is its OWN target here rather than more files inside dillen::presentation:
# it links nothing. Not the Kernel, not the World, not FreeType, not a window,
# not a graphics API -- only the standard library.
#
# That is a measured property, not an aspiration: every file compiles at
# /W4 /permissive- with zero warnings, and the only platform header anywhere in
# the layer it came from was one diagnostics file that stayed behind. Keeping it
# a separate target with an empty link list is what makes the property FAIL
# LOUDLY if it ever stops being true -- the first `#include "kernel/..."` that
# somebody adds for convenience will not link, instead of quietly making the
# interpreter depend on the simulation.
#
# What that buys, concretely: the interpreter can be gated headless, it can be
# handed synthetic data in a probe with no world at all, and the decision about
# where a widget's value comes from stays OUTSIDE it -- in the five resolver
# callbacks on GuiLayoutContext. Binding it to Dillen's Query layer is a
# separate piece of work that this target must never learn about.
dillen_add_component(
    project_dillen_presentation_gui
    SOURCES
        # The Clausewitz-format document parser, the resource tables
        # (sprites, progress bars, positions, effects, indexed maps) and the
        # widget model, plus layout resolution.
        gui_interpreter.cpp
        gui_interpreter.hpp
        # Resolved-widget runtime: condition evaluation, value/text formatting
        # and the action event queue.
        gui_runtime.cpp
        gui_runtime.hpp
        # The data side the resolvers read: typed values, list models and the
        # declarative data document the widgets bind against.
        gui_data.cpp
        gui_data.hpp
        gui_data_value.hpp
        gui_list_model.hpp
        gui_declarative_data.cpp
        gui_declarative_data.hpp
        # Named behaviours and the binding from a widget action to one.
        gui_behavior.cpp
        gui_behavior.hpp
        gui_action_bridge.cpp
        gui_action_bridge.hpp
        # The draw side, and still no graphics API in sight. The queue orders
        # visible widgets by z; the draw list turns the sprite-bearing ones
        # into (source, destination) rectangles. What a backend receives is a
        # list it can upload in order -- every decision about WHICH rectangles
        # is made here, on the CPU, where a probe can read it.
        gui_render_queue.cpp
        gui_render_queue.hpp
        gui_draw_list.cpp
        gui_draw_list.hpp
        # The last step a probe can still read: quads into vertices and
        # batches. Normalising UVs, unpacking colours and deciding where one
        # draw call ends are all arithmetic, and all of them are wrong in ways
        # a screenshot hides.
        gui_vertex_builder.cpp
        gui_vertex_builder.hpp
        # Text, placed as the SAME quads a sprite becomes -- the font's page is
        # a texture like any other, so a whole frame stays one list and one
        # vertex buffer. Glyphs come from a callback, because a font atlas
        # lives behind the Kernel and this target links nothing.
        gui_text_layout.cpp
        gui_text_layout.hpp
    # No PUBLIC_LINKS and no PRIVATE_LINKS, deliberately. See above.
    PUBLIC_INCLUDE_DIRS
        "${CMAKE_CURRENT_SOURCE_DIR}"
)

add_library(dillen::presentation::gui ALIAS project_dillen_presentation_gui)
