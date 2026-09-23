// The pointer state machine, gated inside Dillen.
//
// This came across in the interpreter's first migration, inside gui_runtime,
// and until now nothing here exercised it. That was a real gap: it is the one
// migrated piece with STATE and with ORDERING, and both are the kind of thing
// a mechanical-equivalence proof cannot speak to. A hover that fires on every
// move instead of on the crossing, a click that survives a drag, a release
// that pairs with the wrong widget -- all of those are correct-looking code
// and wrong behaviour.
//
// Worth recording why this probe exists at all rather than an extraction: the
// plan for this step was to lift the input logic out of the D3D9 host, on the
// assumption that it lived there. It does not, and never did. `GuiEventRouter`
// was already in the interpreter's own layer; what the host keeps is Win32
// message classification and window dragging, which are its own business. So
// there was nothing to extract, and the useful work was to gate what had
// silently arrived untested.
//
// Links only dillen::presentation::gui. No window, no GPU, no world.
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "gui_interpreter.hpp"
#include "gui_runtime.hpp"

namespace
{
namespace fs = std::filesystem;
using namespace dillen::presentation;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "gui event router: " << what << '\n';
        ++failures;
    }
}

std::string Names(const std::vector<gui::GuiActionEvent>& events)
{
    std::string out;
    for (const gui::GuiActionEvent& event : events)
    {
        if (!out.empty())
        {
            out += ", ";
        }
        out += event.action;
    }
    return out.empty() ? "(none)" : out;
}

bool Has(
    const std::vector<gui::GuiActionEvent>& events,
    const std::string& action
)
{
    return std::any_of(
        events.begin(),
        events.end(),
        [&](const gui::GuiActionEvent& event)
        {
            return event.action == action;
        }
    );
}

// Centres, derived from the fixture's rects.
constexpr int kButtonX = 10 + 30;
constexpr int kButtonY = 10 + 15;
constexpr int kOtherX = 100 + 30;
constexpr int kOtherY = 10 + 15;
constexpr int kSilentX = 10 + 30;
constexpr int kSilentY = 60 + 15;
constexpr int kSliderX = 10 + 20;
constexpr int kSliderY = 110 + 10;
constexpr int kEmptyX = 180;
constexpr int kEmptyY = 180;

}

int main()
{
    const fs::path fixtures =
        fs::path("Project-Dillen") / "tests" / "fixtures" / "presentation_gui";
    if (!fs::is_regular_file(fixtures / "input.gui"))
    {
        std::cerr << "gui event router: cannot find " << fixtures.string()
                  << " -- run from the repository root\n";
        return 1;
    }

    gui::GuiInterpreter interpreter;
    std::string error;
    if (!interpreter.LoadFile(fixtures / "probe.gfx", error)
        || !interpreter.LoadFile(fixtures / "input.gui", error))
    {
        std::cerr << "gui event router: the fixture was refused: " << error
                  << '\n';
        return 2;
    }
    const std::vector<gui::GuiResolvedWidget> widgets =
        interpreter.ResolveWindowLayout("input_window", {});
    Check(!widgets.empty(), "the input window resolved to nothing");

    gui::GuiEventRouter router;

    // --- hover fires on the CROSSING, not on every move --------------------
    {
        gui::GuiRuntimeInputState state;
        const std::vector<gui::GuiActionEvent> entered =
            router.ProcessMove(widgets, state, kButtonX, kButtonY);
        Check(Has(entered, "enter_a"),
            "moving onto a button produced " + Names(entered)
                + ", expected enter_a");
        Check(!Has(entered, "leave_a"),
            "entering also fired a leave");

        // A second move INSIDE the same widget must be silent. A router that
        // fired on every move would light up tooltips and hover sounds on
        // every mouse sample.
        const std::vector<gui::GuiActionEvent> again =
            router.ProcessMove(widgets, state, kButtonX + 1, kButtonY + 1);
        Check(again.empty(),
            "a second move inside the same widget produced " + Names(again)
                + ", expected nothing -- hover is a crossing, not a position");

        // Crossing to another widget leaves the first and enters the second,
        // in that order: a handler that hides a tooltip on leave must run
        // before the one that shows the next.
        const std::vector<gui::GuiActionEvent> crossed =
            router.ProcessMove(widgets, state, kOtherX, kOtherY);
        Check(crossed.size() == 2u
                && crossed[0].action == "leave_a"
                && crossed[1].action == "enter_b",
            "crossing between widgets produced " + Names(crossed)
                + ", expected leave_a then enter_b in that order");

        // Leaving to empty space leaves, and enters nothing.
        const std::vector<gui::GuiActionEvent> left =
            router.ProcessMove(widgets, state, kEmptyX, kEmptyY);
        Check(left.size() == 1u && left[0].action == "leave_b",
            "moving to empty space produced " + Names(left)
                + ", expected only leave_b");
        Check(state.hoveredKey.empty(),
            "the hovered key survived moving off every widget");
    }

    // --- press and release on the same widget: Press, Release, Click -------
    {
        gui::GuiRuntimeInputState state;
        const std::vector<gui::GuiActionEvent> pressed =
            router.ProcessPress(widgets, state, kButtonX, kButtonY);
        Check(pressed.size() == 1u && pressed[0].action == "press_a",
            "pressing produced " + Names(pressed) + ", expected press_a");
        Check(!state.pressedKey.empty(),
            "pressing did not record which widget is held");

        const std::vector<gui::GuiActionEvent> released =
            router.ProcessRelease(widgets, state, kButtonX, kButtonY);
        Check(released.size() == 2u
                && released[0].action == "release_a"
                && released[1].action == "click_a",
            "releasing on the same widget produced " + Names(released)
                + ", expected release_a then click_a");
        Check(state.pressedKey.empty() && state.pressed == nullptr,
            "the press survived its own release");
    }

    // --- press one widget, release over another: NO click ------------------
    //
    // The release still belongs to the widget that was pressed -- that is how
    // a button un-depresses when the pointer wanders off -- but the click does
    // not fire. Dragging off a button to cancel it is the oldest gesture in
    // any interface and this is the rule that implements it.
    {
        gui::GuiRuntimeInputState state;
        router.ProcessPress(widgets, state, kButtonX, kButtonY);
        const std::vector<gui::GuiActionEvent> released =
            router.ProcessRelease(widgets, state, kOtherX, kOtherY);
        Check(Has(released, "release_a"),
            "releasing elsewhere produced " + Names(released)
                + " -- the release still belongs to the pressed widget");
        Check(!Has(released, "click_a"),
            "a press on one widget and a release on another produced a click");
        Check(!Has(released, "click_b") && !Has(released, "release_b"),
            "the widget under the pointer at release time received events it "
            "was never pressed on");
    }
    {
        // Released over empty space: same rule.
        gui::GuiRuntimeInputState state;
        router.ProcessPress(widgets, state, kButtonX, kButtonY);
        const std::vector<gui::GuiActionEvent> released =
            router.ProcessRelease(widgets, state, kEmptyX, kEmptyY);
        Check(Has(released, "release_a") && !Has(released, "click_a"),
            "releasing over empty space produced " + Names(released));
    }

    // --- a widget that authors no actions is silent ------------------------
    //
    // It is hit-testable and it changes the input state, and it must still
    // produce nothing. An event with an empty action name would reach a
    // dispatcher that has no handler for it.
    {
        gui::GuiRuntimeInputState state;
        const std::vector<gui::GuiActionEvent> moved =
            router.ProcessMove(widgets, state, kSilentX, kSilentY);
        const std::vector<gui::GuiActionEvent> pressed =
            router.ProcessPress(widgets, state, kSilentX, kSilentY);
        const std::vector<gui::GuiActionEvent> released =
            router.ProcessRelease(widgets, state, kSilentX, kSilentY);
        Check(moved.empty() && pressed.empty() && released.empty(),
            "a widget with no authored actions produced events: "
                + Names(moved) + " / " + Names(pressed) + " / "
                + Names(released));
        // But the STATE still moved -- silence is about events, not about
        // the machine ignoring the widget.
        gui::GuiRuntimeInputState fresh;
        router.ProcessMove(widgets, fresh, kSilentX, kSilentY);
        Check(!fresh.hoveredKey.empty(),
            "a silent widget was not recorded as hovered -- it produces no "
            "events, but it is still what the pointer is over");
    }

    // --- the drag lifecycle, and the click it suppresses -------------------
    {
        gui::GuiRuntimeInputState state;
        const std::vector<gui::GuiActionEvent> pressed =
            router.ProcessPress(widgets, state, kSliderX, kSliderY);
        Check(Has(pressed, "press_slider"),
            "pressing the slider produced " + Names(pressed));
        Check(!state.dragging,
            "pressing alone started a drag -- a drag begins on the first move");

        // The drag moves stay INSIDE the slider's rect (x 10..50). That is
        // load-bearing: if the release landed outside, the click would be
        // suppressed because the pointer is over a different widget, and this
        // test would pass without the drag flag doing anything. Injecting a
        // fault is what found that -- the first version released at x=70 and
        // went green with the suppression removed.
        const std::vector<gui::GuiActionEvent> first =
            router.ProcessDragMove(widgets, state, kSliderX + 5, kSliderY);
        Check(state.dragging, "the first drag move did not start a drag");
        Check(first.size() >= 2u
                && first[0].action == "drag_start"
                && first[1].action == "drag_move",
            "the first drag move produced " + Names(first)
                + ", expected drag_start then drag_move");

        // Subsequent moves drag but do not start again.
        const std::vector<gui::GuiActionEvent> second =
            router.ProcessDragMove(widgets, state, kSliderX + 10, kSliderY);
        Check(!Has(second, "drag_start"),
            "a second drag move started the drag again");
        Check(Has(second, "drag_move"),
            "a second drag move produced " + Names(second));

        const std::vector<gui::GuiActionEvent> released =
            router.ProcessRelease(widgets, state, kSliderX + 10, kSliderY);
        Check(Has(released, "drag_end"),
            "ending a drag produced " + Names(released)
                + ", expected drag_end");
        Check(Has(released, "release_slider"),
            "a drag release skipped the ordinary release");
        // The point of tracking `dragging` at all: a drag is not a click.
        Check(!Has(released, "click_slider"),
            "a drag that ended over the slider also fired a click -- dragging "
            "a slider would trigger whatever clicking it does");
        Check(!state.dragging, "the drag flag survived the release");
    }
    {
        // A drag move on a widget that is NOT draggable does nothing at all,
        // and in particular does not set `dragging` -- which would silently
        // suppress the click of every ordinary button the pointer moved over
        // while held.
        gui::GuiRuntimeInputState state;
        router.ProcessPress(widgets, state, kButtonX, kButtonY);
        const std::vector<gui::GuiActionEvent> dragged =
            router.ProcessDragMove(widgets, state, kButtonX + 5, kButtonY);
        Check(dragged.empty() && !state.dragging,
            "moving while holding a non-draggable widget started a drag: "
                + Names(dragged));
        const std::vector<gui::GuiActionEvent> released =
            router.ProcessRelease(widgets, state, kButtonX, kButtonY);
        Check(Has(released, "click_a"),
            "moving the pointer inside a held button lost its click");
    }

    // --- events name their widget ------------------------------------------
    {
        gui::GuiRuntimeInputState state;
        const std::vector<gui::GuiActionEvent> pressed =
            router.ProcessPress(widgets, state, kButtonX, kButtonY);
        Check(!pressed.empty()
                && pressed[0].widget != nullptr
                && pressed[0].widget->definition != nullptr
                && pressed[0].widget->definition->name == "input_button",
            "a press event does not carry the widget it came from");
        Check(pressed[0].phase == gui::GuiActionPhase::Press,
            "a press event is not tagged as a press");
    }

    if (failures != 0)
    {
        std::cerr << "gui event router: " << failures << " failure(s)\n";
        return 3;
    }
    std::cout << "gui event router: passed (hover crossings, press/release "
                 "pairing, cancel-by-moving-off, and a drag that suppresses "
                 "its click)\n";
    return 0;
}
