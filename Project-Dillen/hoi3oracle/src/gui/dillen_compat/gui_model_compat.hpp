#pragma once

// Compatibility shim: the GUI interpreter now lives in Dillen.
//
// `src/gui/model` used to hold the interpreter. It moved to
// Project-Dillen/src/presentation/gui, because that is where it is going to be
// maintained -- it is Dillen's GUI interpreter now, and this platform is one of
// its two consumers rather than its owner.
//
// The move is source-level, not binary. This platform builds Win32/x86 and
// Dillen builds x64, so the two could never share a compiled library even if
// the CMake projects were joined. What is shared is the SOURCE: this
// subsystem's CMakeLists compiles the same .cpp files, from the one canonical
// directory, with this platform's own flags. That is the whole point of the
// shim -- two copies of eleven thousand lines would drift, and drift between
// an injected reverse-engineering host and the product interpreter is exactly
// the kind that stays invisible until a widget behaves differently in one of
// them.
//
// Two things changed in the move that this file undoes for callers here:
//
//  1. The headers are `.hpp` now, which is Dillen's convention and also the
//     only extension its architecture guard recognises. The old `.h` names in
//     this directory forward to them, so no file in data/, runtime/, lua/ or
//     d3d9/ needed editing.
//
//  2. Everything is inside `dillen::presentation::gui`. Before the move, only
//     the interpreter itself had a namespace and the other twelve files were at
//     global scope. The declarations below restore `gui::X` and the names
//     this platform spells unqualified.
//
// The using-directive is a wildcard, which is normally the wrong tool in a
// header. It is the right one here, and the reason is worth writing down: the
// set of names this platform spells unqualified is NOT reliably enumerable. I
// tried enumerating it and the list was wrong -- `GuiDataValue` is not declared
// in a form a "struct at column zero" scan finds, so it was missing, and the
// first build failed with a member of type `std::unordered_map` losing its
// value type twenty lines from anything that mentioned the move. A wildcard
// cannot have that failure mode.
//
// What a wildcard CAN do is create an ambiguity, and it did: `IndexedMapColorStop`
// existed both in the interpreter (holding a GuiRgbaColor, as the document
// declared it) and in this platform's runtime/gui_indexed_map_core.h (holding
// an IndexedMapColor, the rasteriser's resolved bytes). Different types, and
// the code already distinguished them by namespace -- until d3d9's indexed-map
// widget, which includes both headers, started seeing the interpreter's name
// unqualified through this directive.
//
// The platform's one was renamed to IndexedMapRampStop. Qualification was not
// an option: a using-directive makes the nominated names appear in the nearest
// enclosing namespace that contains both, which here is the global one, so
// `::IndexedMapColorStop` is ambiguous exactly like the bare spelling. If
// another collision appears, rename on THIS side for the same reason -- the
// interpreter's names are the shared ones and this platform's are local.
//
// Every header is pulled in before the directive because this file is included
// from eight different forwarding headers with no fixed order between them, and
// a caller that got only one of them would be missing the rest.

#include "gui_action_bridge.hpp"
#include "gui_behavior.hpp"
#include "gui_data.hpp"
#include "gui_data_value.hpp"
#include "gui_declarative_data.hpp"
#include "gui_interpreter.hpp"
#include "gui_list_model.hpp"
#include "gui_runtime.hpp"

// `gui` has to stay a REAL namespace, not an alias.
//
// An alias was the obvious thing and it does not work: this platform's
// runtime/gui_custom_widget.h opens `namespace gui` itself, to put
// GuiCustomInputEvent and friends beside the interpreter's types. Before the
// move those were the same namespace -- one reopened by two subsystems -- and
// nothing said so out loud. Declaring an alias called `gui` makes that reopen
// illegal (MSVC C2757: a symbol with this name already exists, so it cannot be
// used as a namespace name), and every `gui::` in the translation units that
// reach gui_custom_widget.h then fails somewhere far from the cause.
//
// So `gui` is declared as a namespace that nominates Dillen's. Qualified lookup
// follows using-directives, so `gui::GuiResolvedWidget` resolves into
// dillen::presentation::gui, while this platform's own `namespace gui { ... }`
// blocks stay legal and keep contributing their own members. Both halves of the
// name keep working, which is what "the move changed no call site here" has to
// mean.
namespace gui
{
using namespace dillen::presentation::gui;
}

using namespace dillen::presentation::gui;
