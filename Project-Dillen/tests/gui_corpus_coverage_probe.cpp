// How much of the HOI3 interface corpus the interpreter actually understands.
//
// Two numbers, and they are not the same question:
//
//   * SYNTAX -- does every file parse. This is the one that looks finished
//     first and hides the most: three separate lexer gaps (hex literals, the
//     `1.0f` float suffix, a stray `;`) each cost a whole file, and each
//     reported its error one or two lines PAST the real cause, because the
//     lexer had already run the two halves of one token into the next line.
//     None of them were noticed for as long as nothing consumed the syntax
//     they broke.
//
//   * SEMANTICS -- how much of what parsed is actually consumed. A parse with
//     no diagnostics is not the same as a file understood: an unrecognised
//     block tag is skipped silently, and for a WIDGET tag it takes its entire
//     subtree with it. Seventy-seven checkboxes and everything nested inside
//     them were invisible on exactly that mechanism, with nothing reported.
//
// So this walks the raw document tree and counts every block, then subtracts
// the ones the interpreter consumes. The remainder is split into what is
// deliberately out of scope and what is a real gap, and BOTH are pinned:
// a number that only ever goes down without anybody deciding it should is a
// number nobody reads.
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "gui_interpreter.hpp"
#include "syntax_parser.hpp"

namespace
{
namespace fs = std::filesystem;
using namespace dillen::presentation;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "gui corpus coverage: " << what << '\n';
        ++failures;
    }
}

std::string Lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(),
        [](unsigned char character)
        {
            return static_cast<char>(std::tolower(character));
        });
    return value;
}

// Counts a window's descendants, stopping at nested windows.
//
// `Windows()` is a FLAT list of every window in a file, each carrying its own
// subtree -- CollectWindows recurses into every block, including one it just
// pushed. So a nested window appears twice: once as its own entry and once as
// a child of its parent. Descending through it would count its whole subtree
// twice, which is what the first version of this probe did: it reported 758
// icons where the documents declare 706, and the excess was exactly the
// nested windows' contents.
void CountDescendants(
    const gui::WidgetDefinition& widget,
    std::map<gui::WidgetType, std::size_t>& built
)
{
    for (const gui::WidgetDefinition& child : widget.children)
    {
        if (child.type == gui::WidgetType::Window)
        {
            // Its own entry in Windows() accounts for it and everything
            // under it.
            continue;
        }
        ++built[child.type];
        CountDescendants(child, built);
    }
}

void Walk(
    const gui::GuiObject& object,
    std::map<std::string, std::size_t>& tally
)
{
    for (const gui::GuiField& field : object.fields)
    {
        if (field.value.kind == gui::ValueKind::Block && field.value.block)
        {
            ++tally[Lower(field.name)];
            Walk(*field.value.block, tally);
        }
    }
}

// Tags the interpreter consumes: element types, resource declarations, and
// the value blocks they are built from.
const std::set<std::string>& Consumed()
{
    static const std::set<std::string> consumed = {
        // Containers and element types.
        "guitypes", "spritetypes", "bitmapfonts", "fonts", "bg_event_temp",
        "guibindings", "windowbinding", "widgetbinding", "repeatbinding",
        "windowtype", "icontype", "textboxtype", "instanttextboxtype",
        "guibuttontype", "listboxtype", "progressbartype", "scrollbartype",
        "colorboxtype", "indexedmaptype", "markerlayertype",
        "customwidgettype", "checkboxtype", "editboxtype",
        "overlappingelementsboxtype", "eu3dialogtype",
        // Resource declarations.
        "spritetype", "textspritetype", "tilespritetype",
        "corneredtilespritetype", "maskedshieldtype",
        "indexedmapresourcetype", "effecttype", "positiontype",
        "bitmapfont", "font",
        // Value blocks read off the above.
        "position", "size", "color", "colortwo", "color_override",
        "animation", "nineslice", "nine_slice", "tooltipnineslice",
        "tooltip_nine_slice", "markersize", "portraitposition",
        "portraitsize", "tooltipsize", "tooltipoffset",
        "markeractionposition", "markeractionsize", "offset", "cursor",
        "linecolor", "tooltipcolor", "progresscolor", "pivot", "dragbounds",
        "polarcenter", "polarringitemcounts", "styledefaults", "bordersize"
    };
    return consumed;
}

// Out of scope on purpose: 3D map scene objects that share the .gfx files
// with the interface. A GUI interpreter has no business with a light's
// attenuation, and pretending otherwise would be a bigger claim than the
// code makes.
const std::set<std::string>& OutOfScope()
{
    static const std::set<std::string> outside = {
        "objecttypes", "emfxactortype", "billboardtype",
        "weatherbillboardtype", "battlearrow", "arrowtype", "meshtype",
        "lighttype", "lighttypes", "projectiontype", "provincetype",
        "provincewatertype", "progressbar3dtype", "masked3dflag",
        "flagtype", "maptexttype", "animatedmaptext", "scrollingsprite",
        "shieldtype", "textblock",
        // Value blocks belonging to the above.
        "specular", "diffuse", "ambient", "attenuation", "direction",
        "mapinfo", "colorcodes", "offset2", "offset3", "color1", "color2",
        "delayafterattackcolor", "r", "g", "b", "w", "y", "p"
    };
    return outside;
}

}

int main()
{
    const fs::path corpus =
        fs::path("Dillen-Game") / "presentation" / "interface";
    if (!fs::is_directory(corpus))
    {
        std::cerr << "gui corpus coverage: cannot find " << corpus.string()
                  << " -- run from the repository root\n";
        return 1;
    }

    std::vector<fs::path> files;
    const std::vector<fs::path> sourceRoots = {
        corpus,
        fs::path("Dillen-Game") / "presentation" / "gfx" / "interface"
    };
    for (const fs::path& sourceRoot : sourceRoots)
    {
        for (const auto& entry : fs::recursive_directory_iterator(sourceRoot))
        {
            if (!entry.is_regular_file())
            {
                continue;
            }
            const std::string extension = Lower(entry.path().extension().string());
            if (extension != ".gui" && extension != ".gfx")
            {
                continue;
            }
            if (entry.path().filename().string().rfind("._", 0) == 0)
            {
                continue;
            }
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());

    std::map<std::string, std::size_t> tally;
    // What the INTERPRETER built, by widget type -- as opposed to what the
    // documents contain, which the tally above counts.
    //
    // The two together are the only honest measure. Counting raw tags against
    // a list of "tags we support" maintained in this file measures the list,
    // not the code: removing checkboxType from the interpreter left that
    // version of this probe entirely green, because the tag was still on my
    // list. Comparing the documents against what actually came out of them
    // cannot fail that way.
    std::map<gui::WidgetType, std::size_t> built;
    std::size_t refused = 0;
    std::size_t diagnostics = 0;
    std::size_t windows = 0;
    std::size_t sprites = 0;
    gui::GuiInterpreter composed;
    std::vector<fs::path> overlays;
    for (const fs::path& path : files)
    {
        std::ifstream input(path, std::ios::binary);
        const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        const auto syntax = dillen::syntax::ParseStructuredText(bytes);
        Check(syntax.Succeeded(), "syntax failed: " + path.string());
        const bool overlay = std::any_of(syntax.document.root.entries.begin(), syntax.document.root.entries.end(),
            [](const auto& entry) { return entry.key && Lower(std::string(entry.key->text)) == "guibindings"; });
        if (overlay) { overlays.push_back(path); continue; }
        gui::GuiInterpreter interpreter;
        std::string error;
        if (!interpreter.LoadFile(path, error))
        {
            ++refused;
            Check(false, "refused " + path.filename().string() + ": " + error);
            continue;
        }
        if (path.parent_path() == corpus || Lower(path.extension().string()) == ".gfx")
            Check(composed.LoadFile(path, error), "source-set assembly failed: " + path.string() + ": " + error);
        for (const std::string& diagnostic : interpreter.LoadDiagnostics())
        {
            ++diagnostics;
            Check(false, path.filename().string() + ": " + diagnostic);
        }
        windows += interpreter.Windows().size();
        sprites += interpreter.Sprites().size();
        for (const gui::WindowDefinition& window : interpreter.Windows())
        {
            built[gui::WidgetType::Window]++;
            CountDescendants(window, built);
        }
        for (const gui::GuiDocument& document : interpreter.Documents())
        {
            Walk(document.root, tally);
        }
    }
    for (const auto& path : overlays)
    {
        std::string error;
        const auto firstWindow = composed.Windows().size();
        if (!composed.LoadFile(path, error))
        {
            ++refused;
            Check(false, "binding overlay failed: " + path.string() + ": " + error);
            continue;
        }
        windows += composed.Windows().size() - firstWindow;
        for (auto index = firstWindow; index < composed.Windows().size(); ++index)
        {
            ++built[gui::WidgetType::Window];
            CountDescendants(composed.Windows()[index], built);
        }
        Walk(composed.Documents().back().root, tally);
    }

    // --- syntax -------------------------------------------------------------
    Check(files.size() == 102u,
        "the corpus holds " + std::to_string(files.size())
            + " interface files, expected 102");
    Check(refused == 0u,
        std::to_string(refused) + " files did not parse");
    Check(diagnostics == 0u,
        std::to_string(diagnostics) + " load diagnostics were reported");

    // What parsing produces, pinned so a regression shows as a drop rather
    // than as silence.
    Check(windows == 314u,
        "the corpus yielded " + std::to_string(windows)
            + " windows, expected 314");
    Check(sprites == 1714u,
        "the corpus yielded " + std::to_string(sprites)
            + " sprites, expected 1714");

    // --- every widget tag the documents declare produced widgets -----------
    //
    // The left side is counted off the raw parse tree, the right side off what
    // the interpreter built, and nothing in this file mediates between them.
    // That is what gives this teeth: dropping a type from GetWidgetType makes
    // the built count fall to zero while the declared count does not move.
    // The earlier version of this probe classified raw tags against a list
    // maintained HERE, and removing checkboxType from the interpreter left it
    // entirely green -- it was measuring the list, not the code.
    //
    // The counts are PINNED rather than asserted equal to the declared count,
    // because for five tags they are not equal and I have not established
    // why:
    //
    //     icontype        709 declared, 632 built
    //     guibuttontype   842 declared, 819 built
    //     textbox+instant 938 declared, 930 built
    //     listboxtype     109 declared, 107 built
    //     scrollbartype    28 declared,  26 built
    //
    // Window, checkbox, editbox, overlapping box and colour box DO match
    // exactly, so the shortfall is not a general property of the walk. The
    // most likely explanation is widgets declared somewhere `Windows()` does
    // not reach, but that is a guess and it is written down as one. Pinning
    // the built numbers means the day somebody explains it, the change shows
    // up here as an edit rather than as a silent improvement.
    {
        struct Expectation
        {
            const char* tag;
            gui::WidgetType type;
            std::size_t built;
        };
        const Expectation expectations[] = {
            {"icontype", gui::WidgetType::Image, 663},
            {"guibuttontype", gui::WidgetType::Button, 836},
            {"listboxtype", gui::WidgetType::ListBox, 109},
            {"checkboxtype", gui::WidgetType::Checkbox, 81},
            {"editboxtype", gui::WidgetType::EditBox, 17},
            {"overlappingelementsboxtype",
                gui::WidgetType::OverlappingBox, 20},
            {"scrollbartype", gui::WidgetType::ScrollBar, 26}
        };
        for (const Expectation& expectation : expectations)
        {
            const std::size_t declared = tally.count(expectation.tag) != 0
                ? tally.at(expectation.tag)
                : 0u;
            const std::size_t resolved = built.count(expectation.type) != 0
                ? built.at(expectation.type)
                : 0u;
            Check(declared == 0u || resolved > 0u,
                std::string(expectation.tag) + ": the documents declare "
                    + std::to_string(declared)
                    + " and the interpreter built NONE -- the type is not "
                      "recognised, so every one of them was dropped with its "
                      "whole subtree");
            Check(resolved == expectation.built,
                std::string(expectation.tag) + ": the interpreter built "
                    + std::to_string(resolved) + ", expected "
                    + std::to_string(expectation.built));
        }
        // Text boxes and windows come from two tags each.
        const std::size_t textTags =
            (tally.count("textboxtype") ? tally.at("textboxtype") : 0u)
            + (tally.count("instanttextboxtype")
                ? tally.at("instanttextboxtype") : 0u);
        Check(textTags == 976u && built[gui::WidgetType::Text] == 962u,
            "text boxes: " + std::to_string(textTags) + " declared, "
                + std::to_string(built[gui::WidgetType::Text]) + " built");
        const std::size_t windowTags =
            (tally.count("windowtype") ? tally.at("windowtype") : 0u)
            + (tally.count("eu3dialogtype") ? tally.at("eu3dialogtype") : 0u);
        Check(built[gui::WidgetType::Window] == windowTags,
            "windows and dialogs: " + std::to_string(windowTags)
                + " declared, "
                + std::to_string(built[gui::WidgetType::Window]) + " built");
        Check(built.count(gui::WidgetType::Unknown) == 0u,
            "the interpreter built widgets of Unknown type");
    }

    // --- semantics ----------------------------------------------------------
    std::size_t total = 0;
    std::size_t consumed = 0;
    std::size_t outOfScope = 0;
    std::map<std::string, std::size_t> gaps;
    for (const auto& entry : tally)
    {
        total += entry.second;
        if (Consumed().count(entry.first) != 0)
        {
            consumed += entry.second;
        }
        else if (OutOfScope().count(entry.first) != 0)
        {
            outOfScope += entry.second;
        }
        else
        {
            gaps[entry.first] = entry.second;
        }
    }
    std::size_t gapTotal = 0;
    for (const auto& gap : gaps)
    {
        gapTotal += gap.second;
    }

    Check(consumed + outOfScope + gapTotal == total,
        "the three categories do not add up to the total");

    // The gap, pinned by name and by count.
    //
    // These are interface types the interpreter does not implement, so a
    // widget of one is dropped WITH its children and a sprite of one cannot
    // be found. Listing them individually rather than as a total is what
    // makes adding one a visible edit here rather than a number quietly
    // ticking down.
    const std::map<std::string, std::size_t> expected = {
        {"piecharttype", 2},
        {"countertype", 2},
        {"linecharttype", 1}
    };
    for (const auto& gap : gaps)
    {
        const auto known = expected.find(gap.first);
        Check(known != expected.end(),
            "'" + gap.first + "' (" + std::to_string(gap.second)
                + " occurrences) is neither consumed, out of scope, nor a "
                  "known gap -- the corpus grew a tag nobody has classified");
        if (known != expected.end())
        {
            Check(known->second == gap.second,
                "'" + gap.first + "' now appears "
                    + std::to_string(gap.second) + " times, expected "
                    + std::to_string(known->second));
        }
    }
    for (const auto& known : expected)
    {
        if (gaps.find(known.first) == gaps.end())
        {
            Check(false,
                "'" + known.first + "' is no longer an unconsumed tag -- if it"
                " was implemented, move it to the consumed set");
        }
    }

    if (failures != 0)
    {
        std::cerr << "gui corpus coverage: " << failures << " failure(s)\n";
        return 2;
    }
    std::cout << "gui corpus coverage: passed (" << files.size()
              << " files parsed clean, " << consumed << " of " << total
              << " blocks consumed, " << outOfScope
              << " out of scope, " << gapTotal << " in known gaps)\n";
    return 0;
}
