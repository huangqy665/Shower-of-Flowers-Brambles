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

void CheckScrollbarTrack()
{
    gui::GuiInterpreter interpreter;
    std::string error;
    const bool loaded = interpreter.LoadSource("track.gui", R"(
guiTypes = {
    windowType = {
        name = "track_window"
        size = { x = 420 y = 240 }
        scrollbarType = {
            name = bar position = { x = 184 y = 120 } size = { x = 180 y = 16 }
            horizontal = 1 borderSize = { x = 16 y = 16 } slider = thumb track = track
            guiButtonType = {
                name = track size = { x = 148 y = 16 }
                draggable = yes dragAxis = x dragMinimum = 0 dragMaximum = 1000 dragStep = 10
                onDrag = seek onDragEnd = end_seek
            }
            guiButtonType = {
                name = thumb size = { x = 24 y = 16 }
                draggable = yes dragAxis = x dragTrack = track dragValueSource = value
                dragMinimum = 0 dragMaximum = 1000 dragStep = 10
                onDragStart = begin_slide onDrag = slide onDragEnd = end_slide
            }
        }
    }
}
)", error);
    Check(loaded, "scrollbar fixture was refused: " + error);
    if (!loaded) return;
    gui::GuiLayoutContext context;
    context.valueResolver = [](std::string_view) { return 0.0; };
    const auto value = [](const auto& events, std::string_view action, std::string_view expected) {
        return std::any_of(events.begin(), events.end(), [&](const auto& event) {
            const auto field = event.parameters.find("value");
            return event.action == action && field != event.parameters.end() && field->second == expected;
        });
    };
    gui::GuiEventRouter router;
    for (const int scale : {1, 2})
    {
        auto widgets = interpreter.ResolveWindowLayout("track_window", context);
        for (auto& widget : widgets)
        {
            widget.rect.x = 53 + scale * widget.rect.x;
            widget.rect.y = 31 + scale * widget.rect.y;
            widget.rect.width *= scale;
            widget.rect.height *= scale;
        }
        const auto horizontal = [scale](int column) { return 53 + scale * column; };
        for (const int row : {31 + scale * 120, 31 + scale * 136 - 1})
        {
            gui::GuiRuntimeInputState state;
            Check(value(router.ProcessPress(widgets, state, horizontal(274), row), "seek", "500"),
                "rail press did not centre the thumb at the pointer");
            Check(value(router.ProcessDragMove(widgets, state, horizontal(305), row), "seek", "750"),
                "rail drag used the full track instead of the available thumb travel");
            Check(value(router.ProcessRelease(widgets, state, horizontal(362), row), "end_seek", "1000"),
                "rail release did not clamp at the upper stop");
            router.ProcessPress(widgets, state, horizontal(203), row);
            Check(value(router.ProcessDragMove(widgets, state, horizontal(235), row), "slide", "250"),
                "thumb lost its grab offset or rounded to a different step than the rail");
            Check(value(router.ProcessRelease(widgets, state, horizontal(161), row), "end_slide", "0"),
                "thumb release did not clamp at the lower stop");
        }
    }
}

void CheckKeyboardInput()
{
    gui::GuiInterpreter interpreter;
    std::string error;
    const bool loaded = interpreter.LoadSource("keyboard.gui", R"(
guiTypes = {
    windowType = {
        name = "keyboard_window"
        size = { x = 400 y = 300 }
        editBoxType = {
            name = "first_edit"
            text = "seed"
            position = { x = 10 y = 10 }
            size = { x = 120 y = 25 }
        }
        editBoxType = {
            name = "second_edit"
            position = { x = 10 y = 50 }
            size = { x = 120 y = 25 }
        }
        editBoxType = {
            name = "disabled_edit"
            enabled = no
            position = { x = 10 y = 90 }
            size = { x = 120 y = 25 }
        }
        guiButtonType = {
            name = "accept_button"
            position = { x = 10 y = 130 }
            size = { x = 120 y = 25 }
            onClick = "accept"
        }
    }
}
)", error);
    Check(loaded, "keyboard fixture was refused: " + error);
    if (!loaded) return;
    auto widgets = interpreter.ResolveWindowLayout("keyboard_window", {});
    const auto find = [&](const std::string& name) -> const gui::GuiResolvedWidget* {
        const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
            return widget.definition && widget.definition->name == name;
        });
        return found == widgets.end() ? nullptr : &*found;
    };
    const auto* first = find("first_edit");
    const auto* second = find("second_edit");
    const auto* button = find("accept_button");
    Check(first && second && button, "actual parsed EditBox/Button controls are missing");
    if (!first || !second || !button) return;
    gui::GuiEventRouter router;
    gui::GuiRuntimeInputState state;
    const std::string chinese = "\xE4\xB8\xAD";
    const std::string emoji = "\xF0\x9F\x98\x80";
    const std::string mixed = "A" + chinese + emoji + "B";
    const auto key = [&](gui::GuiKey value, bool shift = false, bool repeat = false) {
        return router.ProcessKey(widgets, state, {value, shift, false, false, repeat});
    };
    const auto text = [&]() {
        const auto* edit = router.FocusedText(state);
        return edit ? edit->Text() : std::string{};
    };
    const auto caret = [&]() {
        const auto* edit = router.FocusedText(state);
        return edit ? edit->Caret() : std::size_t{9999};
    };

    Check(!router.ProcessTextInput(widgets, state, "console").consumed,
        "unfocused GUI swallowed text intended for the host");
    Check(!key(gui::GuiKey::Escape).consumed && !key(gui::GuiKey::Enter).consumed,
        "unfocused GUI swallowed host Escape/Enter");
    router.ProcessPress(widgets, state, first->rect.x + 2, first->rect.y + 2);
    router.ProcessRelease(widgets, state, first->rect.x + 2, first->rect.y + 2);
    Check(state.focusedKey == gui::GuiInputWidgetKey(*first) && router.WantsTextInput(state),
        "an actionless real EditBox did not receive mouse focus");
    Check(text() == "seed" && caret() == 4, "EditBox did not initialize its authored text");
    Check(key(gui::GuiKey::Text).consumed && key(gui::GuiKey::Space).consumed && text() == "seed",
        "printable key-down leaked to game hotkeys or inserted text before TEXT_INPUT");
    Check(router.SetEditText(widgets, state, *first, mixed), "valid UTF-8 seed was rejected");
    Check(caret() == 4, "caret counts UTF-8 bytes instead of codepoints");
    key(gui::GuiKey::Left);
    Check(caret() == 3, "left did not move by one codepoint");
    Check(key(gui::GuiKey::Backspace).textChanged && text() == "A" + chinese + "B" && caret() == 2,
        "backspace split a four-byte codepoint");
    key(gui::GuiKey::Home);
    key(gui::GuiKey::Right);
    key(gui::GuiKey::Delete);
    Check(text() == "AB" && caret() == 1, "delete split a three-byte codepoint");
    key(gui::GuiKey::Home);
    Check(!key(gui::GuiKey::Backspace).textChanged, "backspace underflowed at start");
    key(gui::GuiKey::End);
    Check(!key(gui::GuiKey::Delete).textChanged, "delete overflowed at end");

    router.SetEditText(widgets, state, *first, mixed);
    key(gui::GuiKey::Left, true);
    key(gui::GuiKey::Left, true);
    Check(router.FocusedText(state)->Anchor() == 4 && caret() == 2,
        "shift-left failed to preserve the selection anchor");
    const auto replacement = router.ProcessTextInput(widgets, state, chinese);
    Check(replacement.textChanged && replacement.widgetKey == state.focusedKey
        && replacement.text == "A" + chinese + chinese && caret() == 3,
        "text input did not replace the Unicode selection");
    router.SetTextSelection(widgets, state, 3, 1);
    key(gui::GuiKey::Right);
    Check(caret() == 3 && router.FocusedText(state)->Anchor() == 3,
        "right failed to collapse a reversed selection");
    router.SetTextSelection(widgets, state, 1, 3);
    key(gui::GuiKey::Left);
    Check(caret() == 1 && router.FocusedText(state)->Anchor() == 1,
        "left failed to collapse a forward selection");
    key(gui::GuiKey::SelectAll);
    key(gui::GuiKey::Backspace);
    Check(text().empty() && caret() == 0, "select-all/backspace failed");
    Check(router.ProcessTextInput(widgets, state, mixed).textChanged, "Unicode insertion failed");
    router.SetTextSelection(widgets, state, 999, 999);
    Check(caret() == 4 && router.FocusedText(state)->Anchor() == 4, "selection did not clamp codepoint bounds");

    for (const std::string invalid : {std::string("\xC0\xAF"), std::string("\xED\xA0\x80"),
        std::string("\xF4\x90\x80\x80"), std::string("\xE4\xB8"), std::string("\x80"),
        std::string("\n"), std::string("\t"), std::string(1, '\0')})
    {
        const auto rejected = router.ProcessTextInput(widgets, state, invalid);
        Check(rejected.consumed && !rejected.error.empty() && !rejected.textChanged && text() == mixed,
            "malformed UTF-8/control input changed committed text");
        Check(!router.SetEditText(widgets, state, *first, invalid) && text() == mixed,
            "binding API accepted malformed text");
    }

    router.SetTextSelection(widgets, state, 1, 3);
    const auto editing = router.ProcessTextEditing(widgets, state, chinese + emoji, 1, 50);
    Check(editing.consumed && !editing.textChanged && text() == mixed
        && router.FocusedText(state)->PreeditStart() == 1 && router.FocusedText(state)->PreeditLength() == 1,
        "IME preedit mutated committed text or used byte offsets");
    const auto visuals = gui::BuildGuiTextEditVisuals(widgets, state);
    const auto visual = std::find_if(visuals.begin(), visuals.end(), [&](const auto& candidate) {
        return candidate.widgetKey == state.focusedKey;
    });
    Check(visual != visuals.end(), "focused EditBox did not produce a text command");
    if (visual != visuals.end())
    {
        Check(visual->focused && visual->command.text == mixed && visual->caretCodepoint == 2
            && visual->preeditStartCodepoint == 1 && visual->preeditLengthCodepoints == 2
            && visual->selectionStartCodepoint == 2 && visual->selectionLengthCodepoints == 1,
            "preedit projection appended to the tail or used committed selection/byte coordinates");
        Check(visual->command.definition == first->definition && visual->command.hasClipRect
            && visual->command.rect.x == first->rect.x && visual->command.rect.y == first->rect.y,
            "edit text projection lost its native definition/placement/clip");
        Check(text() == mixed && router.FocusedText(state)->Anchor() == 1 && caret() == 3,
            "drawing the IME preview mutated the edit draft");
    }
    Check(key(gui::GuiKey::Enter).consumed && !key(gui::GuiKey::Enter).submitted,
        "IME confirmation submitted the EditBox");
    key(gui::GuiKey::Backspace);
    key(gui::GuiKey::Left);
    Check(text() == mixed && caret() == 3, "IME candidate editing changed the committed selection");
    Check(!key(gui::GuiKey::Unknown).consumed, "IME swallowed a host-reserved key");
    const auto cancelled = key(gui::GuiKey::Escape);
    Check(cancelled.cancelComposition && !cancelled.focusChanged && router.WantsTextInput(state)
        && router.FocusedText(state)->Preedit().empty(), "first Escape did not only cancel composition");
    router.ProcessTextEditing(widgets, state, emoji, -1, -1);
    Check(router.FocusedText(state)->PreeditStart() == 0 && router.FocusedText(state)->PreeditLength() == 0,
        "negative preedit offsets were not clamped");
    const auto replacementVisuals = gui::BuildGuiTextEditVisuals(widgets, state);
    const auto replacementVisual = std::find_if(replacementVisuals.begin(), replacementVisuals.end(), [&](const auto& candidate) {
        return candidate.widgetKey == state.focusedKey;
    });
    Check(replacementVisual != replacementVisuals.end() && replacementVisual->command.text == "A" + emoji + "B",
        "preedit rendering failed to replace only the selected middle range");
    const auto committed = router.ProcessTextInput(widgets, state, chinese);
    Check(committed.textChanged && text() == "A" + chinese + "B"
        && router.FocusedText(state)->Preedit().empty(), "IME commit did not replace the original selection once");
    router.ProcessTextEditing(widgets, state, emoji, 0, 1);
    router.ProcessTextEditing(widgets, state, {}, 0, 0);
    Check(text() == "A" + chinese + "B" && router.FocusedText(state)->Preedit().empty(),
        "empty composition notification changed text");
    const auto submission = key(gui::GuiKey::Enter);
    Check(submission.consumed && submission.submitted && submission.widgetKey == state.focusedKey
        && submission.text == "A" + chinese + "B" && !key(gui::GuiKey::Enter, false, true).submitted,
        "Enter lost the focused UTF-8 draft or submitted more than once");
    Check(!router.ProcessKey(widgets, state, {gui::GuiKey::Left, false, true}).consumed,
        "unsupported modified key was swallowed");

    router.ProcessTextEditing(widgets, state, chinese, 0, 1);
    const auto tab = key(gui::GuiKey::Tab);
    Check(tab.consumed && tab.focusChanged && tab.cancelComposition
        && state.focusedKey == gui::GuiInputWidgetKey(*second), "Tab did not move/cancel IME");
    Check(state.textEdits.at(gui::GuiInputWidgetKey(*first)).Preedit().empty(), "old focus kept preedit");
    key(gui::GuiKey::Tab);
    Check(state.focusedKey == gui::GuiInputWidgetKey(*button) && !router.WantsTextInput(state),
        "Tab did not skip the disabled EditBox");
    Check(Has(key(gui::GuiKey::Enter).actions, "accept"), "Enter did not activate the declared click action");
    Check(key(gui::GuiKey::Enter, false, true).actions.empty(), "repeating Enter activated a button again");
    Check(Has(key(gui::GuiKey::Space).actions, "accept"), "Space did not activate the focused button");
    Check(!router.ProcessTextInput(widgets, state, "not-editable").consumed, "button swallowed text input");
    key(gui::GuiKey::Tab);
    Check(state.focusedKey == gui::GuiInputWidgetKey(*first), "Tab did not wrap in the supplied active window");
    key(gui::GuiKey::Tab, true);
    Check(state.focusedKey == gui::GuiInputWidgetKey(*button), "Shift-Tab did not wrap backwards");
    key(gui::GuiKey::Escape);
    Check(state.focusedKey.empty() && !key(gui::GuiKey::Escape).consumed, "Escape did not release GUI focus to host");

    router.SetFocus(widgets, state, first);
    router.ProcessTextEditing(widgets, state, chinese, 0, 1);
    auto relayout = widgets;
    router.SynchronizeInput(relayout, state);
    Check(router.WantsTextInput(state) && text() == "A" + chinese + "B", "layout rebuild lost the edit draft");
    for (auto& widget : relayout)
        if (gui::GuiInputWidgetKey(widget) == state.focusedKey) widget.enabled = false;
    Check(router.SynchronizeInput(relayout, state) && state.focusedKey.empty()
        && state.textEdits.find(gui::GuiInputWidgetKey(*first)) == state.textEdits.end(),
        "disabling focused control did not clear draft/composition/focus");
    Check(!router.ProcessTextInput(relayout, state, "late IME").consumed, "disabled control accepted late IME text");

    router.SetFocus(widgets, state, first);
    router.ProcessPress(widgets, state, button->rect.x + 1, button->rect.y + 1);
    auto disabledButton = widgets;
    for (auto& widget : disabledButton)
        if (widget.definition == button->definition) widget.enabled = false;
    const auto staleRelease = router.ProcessRelease(disabledButton, state, button->rect.x + 1, button->rect.y + 1);
    Check(staleRelease.empty() && state.pressedKey.empty() && state.focusedKey.empty(),
        "disabled control retained mouse capture or fired a late click");
    router.SetFocus(widgets, state, first);
    router.ProcessTextEditing(widgets, state, chinese, 0, 1);
    Check(router.SynchronizeInput({}, state) && state.focusedKey.empty() && state.textEdits.empty(),
        "closed window retained edit/focus/composition state");
    for (const int invalidation : {0, 1, 2})
    {
        router.SetFocus(widgets, state, first);
        router.ProcessTextEditing(widgets, state, chinese, 0, 1);
        auto hidden = widgets;
        for (auto& widget : hidden)
        {
            if (widget.definition != first->definition) continue;
            if (invalidation == 0) widget.visible = false;
            if (invalidation == 1) widget.opacity = 0.0f;
            if (invalidation == 2)
            {
                widget.hasClipRect = true;
                widget.clipRect = {500, 500, 20, 20};
            }
        }
        Check(router.SynchronizeInput(hidden, state) && state.focusedKey.empty() && state.textEdits.empty(),
            "hidden/transparent/clipped focus did not clear its editing state");
    }
    router.SetFocus(widgets, state, first);
    auto replacementDefinition = *first->definition;
    auto replaced = widgets;
    for (auto& widget : replaced)
        if (widget.definition == first->definition) widget.definition = &replacementDefinition;
    Check(router.SynchronizeInput(replaced, state) && state.textEdits.empty(),
        "a reloaded control with the same name inherited the old edit/focus state");
    router.SetFocus(widgets, state, first);
    router.ResetInput(state);
    Check(!router.WantsTextInput(state) && !router.ProcessTextInput(widgets, state, "console").consumed
        && !key(gui::GuiKey::Unknown).consumed, "console/window-focus reset retained input ownership");

    auto rows = std::vector<gui::GuiResolvedWidget>{*first, *first};
    rows[0].listName = rows[1].listName = "editable_rows";
    rows[0].listItemId = 41;
    rows[1].listItemId = 42;
    rows[0].listIndex = 0;
    rows[1].listIndex = 1;
    router.SetFocus(rows, state, &rows[0]);
    router.SetEditText(rows, state, rows[0], "row41");
    router.SetFocus(rows, state, &rows[1]);
    router.SetEditText(rows, state, rows[1], "row42");
    std::swap(rows[0], rows[1]);
    rows[0].listIndex = 0;
    rows[1].listIndex = 1;
    router.SynchronizeInput(rows, state);
    Check(text() == "row42", "list reorder moved focus/draft to a different stable item");
    const auto rowVisuals = gui::BuildGuiTextEditVisuals(rows, state);
    Check(rowVisuals.size() == 2 && rowVisuals[0].command.text == "row42"
        && rowVisuals[0].command.listItemId == 42 && rowVisuals[0].focused
        && rowVisuals[1].command.text == "row41" && !rowVisuals[1].focused,
        "edit text projection lost list item identity after reorder");
    rows.erase(rows.begin());
    Check(router.SynchronizeInput(rows, state) && state.focusedKey.empty(),
        "removed list item transferred focus to its replacement row");
    Check(state.textEdits.size() == 1 && state.textEdits.begin()->second.Text() == "row41",
        "removing a row destroyed an unrelated draft or leaked the removed draft");
}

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
        Check(!Has(pressed, "drag_move") && !Has(pressed, "drag_start"),
            "pressing the slider emitted a drag phase before movement");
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

    CheckScrollbarTrack();
    CheckKeyboardInput();

    if (failures != 0)
    {
        std::cerr << "gui event router: " << failures << " failure(s)\n";
        return 3;
    }
    std::cout << "gui event router: passed (hover crossings, press/release "
                 "pairing, cancel-by-moving-off, and a drag that suppresses "
                 "its click; keyboard focus, UTF-8 editing, selection, IME, and lifecycle cleanup)\n";
    return 0;
}
