// The GUI interpreter, gated inside Dillen.
//
// Written fresh rather than carried over from hoi3oracle, because the gate has
// to say something about THIS tree: that the interpreter compiled here, in
// Dillen's namespace and against Dillen's flags, still reads a vanilla
// Clausewitz .gui document and resolves it. The move was mechanical -- ten
// thousand lines, three intentional edits -- so the risk is not that the logic
// changed, it is that nothing here would notice if it had.
//
// The property this defends is the architectural one, not a pixel one. The
// interpreter is a separate target with an EMPTY link list: no Kernel, no
// World, no window, no graphics API. It cannot fetch a value, look up a string,
// or decide whether a control is visible -- it can only ASK, through the five
// callbacks on GuiLayoutContext. So the assertions below are mostly about what
// it asks and what it does with the answer, because that is the seam the whole
// migration exists to preserve: binding it to Dillen's Query layer must be a
// matter of filling in those callbacks, never of teaching this code about the
// simulation.
//
// Everything expected here is derivable from tests/fixtures/presentation_gui,
// not read back out of the implementation.
#include <algorithm>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "gui_interpreter.hpp"

namespace
{
namespace fs = std::filesystem;
using namespace dillen::presentation;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "gui interpreter: " << what << '\n';
        ++failures;
    }
}

const gui::GuiResolvedWidget* Find(
    const std::vector<gui::GuiResolvedWidget>& widgets,
    const std::string& name
)
{
    for (const gui::GuiResolvedWidget& widget : widgets)
    {
        if (widget.definition != nullptr && widget.definition->name == name)
        {
            return &widget;
        }
    }
    return nullptr;
}

}

int main()
{
    const fs::path fixture =
        fs::path("Project-Dillen") / "tests" / "fixtures" / "presentation_gui"
            / "probe.gui";
    if (!fs::is_regular_file(fixture))
    {
        std::cerr << "gui interpreter: cannot find " << fixture.string()
                  << " -- run from the repository root\n";
        return 1;
    }

    gui::GuiInterpreter interpreter;
    std::string error;
    if (!interpreter.LoadFile(fixture, error))
    {
        std::cerr << "gui interpreter: the fixture was refused: " << error
                  << '\n';
        return 2;
    }
    for (const std::string& diagnostic : interpreter.LoadDiagnostics())
    {
        std::cerr << "gui interpreter: load diagnostic: " << diagnostic << '\n';
        ++failures;
    }

    // --- the vanilla element vocabulary ------------------------------------
    //
    // windowType / iconType / instantTextBoxType / guiButtonType / listboxType
    // are the names the real corpus uses. Mapping them is the first thing the
    // interpreter does and the first thing a bad move would break.
    Check(
        interpreter.Windows().size() == 1u,
        "expected one window in the fixture, got "
            + std::to_string(interpreter.Windows().size())
    );
    const gui::WindowDefinition* window =
        interpreter.FindWindow("probe_window");
    if (window == nullptr)
    {
        std::cerr << "gui interpreter: probe_window was not collected\n";
        return 3;
    }

    // --- the five seams, answered from outside -----------------------------
    //
    // Each callback records what it was asked for. The interpreter knows none
    // of these strings; they exist only in the fixture.
    std::vector<std::string> conditionsAsked;
    std::vector<std::string> textsAsked;
    std::vector<std::string> valuesAsked;
    std::vector<std::string> keysAsked;

    gui::GuiLayoutContext context;
    context.conditionEvaluator = [&](std::string_view expression)
    {
        conditionsAsked.emplace_back(expression);
        return expression == "probe.shown";
    };
    context.textResolver = [&](std::string_view source)
    {
        textsAsked.emplace_back(source);
        return source == "caption" ? std::string("Resolved Caption")
                                   : std::string();
    };
    context.valueResolver = [&](std::string_view source)
    {
        valuesAsked.emplace_back(source);
        return source == "probe.count" ? 42.0 : 0.0;
    };
    context.localizationResolver = [&](std::string_view key)
    {
        keysAsked.emplace_back(key);
        return key == "PROBE_LABEL" ? std::string("Localised Label")
                                    : std::string();
    };

    const std::vector<gui::GuiResolvedWidget> widgets =
        interpreter.ResolveWindowLayout("probe_window", context);
    Check(!widgets.empty(), "resolving the window produced no widgets");

    // Every element the fixture declares came through with its name intact.
    for (const char* name : {
             "probe_icon", "probe_caption", "probe_label",
             "probe_button_shown", "probe_button_hidden", "probe_track",
             "probe_thumb", "probe_list"})
    {
        Check(
            Find(widgets, name) != nullptr,
            std::string("the fixture's '") + name + "' did not resolve"
        );
    }

    // Types, mapped from the vanilla spellings.
    const auto typeOf = [&](const char* name)
    {
        const gui::GuiResolvedWidget* widget = Find(widgets, name);
        return widget == nullptr || widget->definition == nullptr
            ? gui::WidgetType::Unknown
            : widget->definition->type;
    };
    Check(typeOf("probe_icon") == gui::WidgetType::Image,
        "iconType did not map to Image");
    Check(typeOf("probe_caption") == gui::WidgetType::Text,
        "instantTextBoxType did not map to Text");
    Check(typeOf("probe_button_shown") == gui::WidgetType::Button,
        "guiButtonType did not map to Button");
    Check(typeOf("probe_list") == gui::WidgetType::ListBox,
        "listboxType did not map to ListBox");

    // --- layout arithmetic --------------------------------------------------
    //
    // The window sits at (10,20) and every child is UPPER_LEFT, so a child's
    // resolved rect is the window origin plus its own declared offset. The
    // fixture states both halves; nothing here is read back from the code.
    const gui::GuiResolvedWidget* icon = Find(widgets, "probe_icon");
    if (icon != nullptr)
    {
        Check(
            icon->rect.x == 10 + 5 && icon->rect.y == 20 + 7,
            "probe_icon resolved to (" + std::to_string(icon->rect.x) + ","
                + std::to_string(icon->rect.y)
                + "), expected the window origin plus its own offset"
        );
    }
    const gui::GuiResolvedWidget* list = Find(widgets, "probe_list");
    if (list != nullptr)
    {
        Check(
            list->rect.x == 10 + 200 && list->rect.y == 20 + 90
                && list->rect.width == 150 && list->rect.height == 120,
            "probe_list did not take its declared position and size"
        );
    }

    // --- visibility really comes from the evaluator -------------------------
    //
    // Two buttons differing only in their condition string. Asserting both is
    // what separates a working evaluator from one whose result is dropped: if
    // the answer were ignored, both would be visible (or both hidden) and a
    // single-sided assertion would still pass.
    const gui::GuiResolvedWidget* shown = Find(widgets, "probe_button_shown");
    const gui::GuiResolvedWidget* hidden = Find(widgets, "probe_button_hidden");
    if (shown != nullptr && hidden != nullptr)
    {
        Check(shown->visible,
            "the button whose condition answered true is not visible");
        Check(!hidden->visible,
            "the button whose condition answered false is still visible --"
            " the evaluator's answer is being ignored");
    }
    Check(
        std::find(conditionsAsked.begin(), conditionsAsked.end(),
            "probe.shown") != conditionsAsked.end()
        && std::find(conditionsAsked.begin(), conditionsAsked.end(),
            "probe.hidden") != conditionsAsked.end(),
        "the interpreter did not ask about both condition strings"
    );

    // --- text, which is a SECOND pass -------------------------------------
    //
    // Worth stating because it is not obvious and this probe got it wrong
    // first: resolving the layout asks about conditions and about drag values
    // -- the two things that change geometry -- and about nothing else. No
    // string is fetched during layout. Text and localization are reached only
    // by BuildTextCommands. That split is a real property, not an accident: a
    // caller can lay a window out before it has a single string ready. So the
    // string assertions come after the second pass rather than being relaxed
    // into "asked at some point".
    const std::vector<gui::GuiTextCommand> commands =
        interpreter.BuildTextCommands("probe_window", context);

    // Each seam was reached, with exactly the string the document names. A
    // resolver that is never called is the failure mode that leaves a UI
    // silently blank.
    Check(
        std::find(textsAsked.begin(), textsAsked.end(), "caption")
            != textsAsked.end(),
        "textSource never reached the text resolver"
    );
    Check(
        std::find(keysAsked.begin(), keysAsked.end(), "PROBE_LABEL")
            != keysAsked.end(),
        "localizationKey never reached the localization resolver"
    );
    // The value seam is different from the other three, and the difference is
    // worth stating: a resolved NUMBER is only consumed where it changes
    // geometry -- a draggable thumb positioned along its track. Everywhere
    // else a value binding is carried on the definition for a backend to read,
    // which means the interpreter never calls the resolver for it. Asserting
    // "the value resolver was called" on a text box would have been asserting
    // something this design does not do; the fixture drives the case that
    // actually exists instead.
    //
    // The expected position is arithmetic on the fixture: the track starts at
    // 10+200 and is 100 wide, the thumb is 20 wide, the range is 0..100, and
    // the resolver answers 42. So the thumb sits at 210 + round(0.42 * 80).
    Check(
        std::find(valuesAsked.begin(), valuesAsked.end(), "probe.count")
            != valuesAsked.end(),
        "the drag value source never reached the value resolver"
    );
    const gui::GuiResolvedWidget* thumb = Find(widgets, "probe_thumb");
    const gui::GuiResolvedWidget* track = Find(widgets, "probe_track");
    if (thumb != nullptr && track != nullptr)
    {
        Check(
            track->rect.x == 210 && track->rect.width == 100,
            "the track is not where the fixture puts it"
        );
        Check(
            thumb->rect.x == 210 + 34,
            "the thumb resolved to x=" + std::to_string(thumb->rect.x)
                + ", expected 244 -- the resolved value is not positioning it"
        );
    }

    // --- the answers are used, not merely collected -------------------------
    //
    // Asking and then discarding would satisfy everything above. The text
    // commands are where the resolved strings have to show up, and neither
    // string appears anywhere in the fixture.
    const auto carries = [&](const std::string& text)
    {
        return std::any_of(
            commands.begin(),
            commands.end(),
            [&](const gui::GuiTextCommand& command)
            {
                return command.text.find(text) != std::string::npos;
            }
        );
    };
    Check(carries("Resolved Caption"),
        "the resolved caption never reached a text command");
    Check(carries("Localised Label"),
        "the localised label never reached a text command");

    // --- hit testing --------------------------------------------------------
    //
    // A point inside the visible button belongs to it. A point inside the
    // HIDDEN button must not, which is the same claim about visibility made
    // from the input side rather than the draw side.
    const gui::GuiResolvedWidget* picked =
        gui::HitTestGuiWidgets(widgets, 10 + 12 + 4, 20 + 90 + 4);
    Check(
        picked != nullptr && picked->definition != nullptr
            && picked->definition->name == "probe_button_shown",
        "a point inside the visible button did not pick it"
    );
    const gui::GuiResolvedWidget* pickedHidden =
        gui::HitTestGuiWidgets(widgets, 10 + 12 + 4, 20 + 120 + 4);
    Check(
        pickedHidden == nullptr
            || pickedHidden->definition == nullptr
            || pickedHidden->definition->name != "probe_button_hidden",
        "a hidden button was picked by a hit test"
    );

    // --- no context at all --------------------------------------------------
    //
    // A caller that supplies no resolvers must get a laid-out tree rather than
    // a crash. This is the case every future consumer hits first, before it has
    // anything to bind to.
    const std::vector<gui::GuiResolvedWidget> bare =
        interpreter.ResolveWindowLayout("probe_window", {});
    Check(!bare.empty(),
        "resolving with no resolvers produced nothing");
    const gui::GuiResolvedWidget* bareIcon = Find(bare, "probe_icon");
    Check(
        bareIcon != nullptr && bareIcon->rect.x == 10 + 5,
        "layout changed when the resolvers were absent -- geometry must not"
        " depend on the data callbacks"
    );

    if (failures != 0)
    {
        std::cerr << "gui interpreter: " << failures << " failure(s)\n";
        return 4;
    }
    std::cout << "gui interpreter: passed (" << widgets.size()
              << " widgets resolved from a vanilla .gui document, "
              << conditionsAsked.size() << " conditions, "
              << textsAsked.size() << " text and "
              << valuesAsked.size() << " value bindings asked of the caller)\n";
    return 0;
}
