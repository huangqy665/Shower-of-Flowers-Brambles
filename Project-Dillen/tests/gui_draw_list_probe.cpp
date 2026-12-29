// The GUI draw list: resolved widgets turned into rectangles, with no GPU.
//
// This is the second half of "the interface, reduced to a list of rectangles"
// -- the first half being presentation/overlay.hpp, which does the same for
// the control-tree panel. Every decision about WHICH rectangle goes where is
// made on the CPU and is readable here; a backend uploads the list in order
// and decides nothing.
//
// What makes that worth gating rather than eyeballing: a sprite drawn at the
// wrong source rect, a nine-slice with a one-pixel seam, or a disabled button
// dimmed by alpha instead of brightness are all invisible in a screenshot and
// exact in an assertion. None of them need a window to check.
//
// Like gui_interpreter_probe, this links ONLY dillen::presentation::gui. The
// texture sizes come from a callback the probe answers, because the
// interpreter knows a sprite declaration and only whoever decoded the page
// knows its dimensions -- the same seam the five layout resolvers are.
#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <unordered_set>
#include <vector>

#include "gui_draw_list.hpp"
#include "gui_interpreter.hpp"
#include "gui_render_queue.hpp"
#include "gui_data.hpp"

namespace
{
namespace fs = std::filesystem;
using namespace dillen::presentation;

int failures = 0;

void Check(bool condition, const std::string& what)
{
    if (!condition)
    {
        std::cerr << "gui draw list: " << what << '\n';
        ++failures;
    }
}

std::string Show(const gui::GuiRect& rect)
{
    return "(" + std::to_string(rect.x) + "," + std::to_string(rect.y) + " "
        + std::to_string(rect.width) + "x" + std::to_string(rect.height) + ")";
}

bool Same(const gui::GuiRect& first, const gui::GuiRect& second)
{
    return first.x == second.x && first.y == second.y
        && first.width == second.width && first.height == second.height;
}

// Every quad a named widget produced, in list order.
std::vector<const gui::GuiDrawQuad*> QuadsFor(
    const std::vector<gui::GuiDrawQuad>& quads,
    const std::vector<gui::GuiRenderCommand>& commands,
    const std::string& name
)
{
    // The draw list does not carry the widget back, so the association is by
    // z and order, which the queue assigns per command. That is enough here
    // because the fixture gives every widget a distinct (z, order).
    std::vector<const gui::GuiDrawQuad*> found;
    for (const gui::GuiRenderCommand& command : commands)
    {
        if (command.widget == nullptr
            || command.widget->definition == nullptr
            || command.widget->definition->name != name)
        {
            continue;
        }
        for (const gui::GuiDrawQuad& quad : quads)
        {
            if (quad.zOrder == command.zOrder && quad.order == command.order)
            {
                found.push_back(&quad);
            }
        }
    }
    return found;
}

}

int main()
{
    const fs::path fixtures =
        fs::path("Project-Dillen") / "tests" / "fixtures" / "presentation_gui";
    if (!fs::is_regular_file(fixtures / "draw.gui"))
    {
        std::cerr << "gui draw list: cannot find " << fixtures.string()
                  << " -- run from the repository root\n";
        return 1;
    }

    // --- the geometry, on its own ------------------------------------------
    //
    // Checked before anything is loaded, because these are the pieces every
    // assertion further down depends on, and a failure here would otherwise
    // surface as a wrong rectangle three layers away.
    {
        int first = 0;
        int second = 0;
        gui::FitSlicePair(100, 8, 8, first, second);
        Check(first == 8 && second == 8,
            "margins that fit were not kept exactly");

        // The property that matters when they do not fit: the pair sums to
        // EXACTLY the total. Rounding each independently is what opens a
        // one-pixel seam between nine-slice patches.
        for (const int total : {1, 2, 3, 5, 7, 9, 10, 15})
        {
            gui::FitSlicePair(total, 8, 8, first, second);
            Check(first + second == total,
                "a squeezed 8/8 pair over " + std::to_string(total)
                    + " summed to " + std::to_string(first + second)
                    + ", not the total -- a seam would open here");
            Check(first >= 0 && second >= 0,
                "a squeezed pair produced a negative margin");
        }
        // Asymmetric margins keep their proportion.
        gui::FitSlicePair(10, 30, 10, first, second);
        Check(first + second == 10 && first > second,
            "a 3:1 squeeze did not keep the larger margin larger, got "
                + std::to_string(first) + "/" + std::to_string(second));

        gui::FitSlicePair(0, 8, 8, first, second);
        Check(first == 0 && second == 0, "a zero total produced margins");
    }
    {
        // 64x64 into 80x20 fits to 20x20, centred horizontally.
        const gui::GuiRect fitted =
            gui::ContainRect({10, 40, 80, 20}, 64, 64);
        Check(Same(fitted, {40, 40, 20, 20}),
            "ContainRect gave " + Show(fitted) + ", expected (40,40 20x20)");
        // A wider-than-tall source in a taller box fits by width.
        const gui::GuiRect wide = gui::ContainRect({0, 0, 40, 100}, 80, 40);
        Check(Same(wide, {0, 40, 40, 20}),
            "ContainRect on a wide source gave " + Show(wide));
    }
    {
        Check(gui::ResolveScaleMode("contain") == gui::GuiScaleMode::Contain
                && gui::ResolveScaleMode("PreserveAspect")
                    == gui::GuiScaleMode::Contain
                && gui::ResolveScaleMode("none") == gui::GuiScaleMode::Center
                && gui::ResolveScaleMode("center") == gui::GuiScaleMode::Center
                && gui::ResolveScaleMode("") == gui::GuiScaleMode::Stretch
                && gui::ResolveScaleMode("nonsense")
                    == gui::GuiScaleMode::Stretch,
            "the scale mode spellings the corpus uses are not all recognised");
    }
    {
        // Nine patches, and the destination edges meet exactly -- no overlap
        // and no gap, which is the whole point of doing the split as
        // coordinates rather than as nine independent rectangles.
        const std::vector<gui::GuiSlicePatch> patches =
            gui::SliceNine({0, 0, 64, 64}, {100, 10, 120, 60},
                gui::GuiNineSliceInsets{8, 8, 8, 8});
        Check(patches.size() == 9u,
            "a nine-slice that fits produced " + std::to_string(patches.size())
                + " patches, expected 9");
        if (patches.size() == 9u)
        {
            Check(Same(patches[0].destination, {100, 10, 8, 8}),
                "the top-left patch is " + Show(patches[0].destination));
            Check(Same(patches[8].destination, {212, 62, 8, 8}),
                "the bottom-right patch is " + Show(patches[8].destination));
            // Row 0's three destinations tile the full width.
            Check(patches[0].destination.width + patches[1].destination.width
                    + patches[2].destination.width == 120,
                "the top row of patches does not tile the destination width");
            Check(patches[0].source.width + patches[1].source.width
                    + patches[2].source.width == 64,
                "the top row of patches does not tile the source width");
        }
        // Squeezed narrower than its own insets: fewer patches, still tiling.
        const std::vector<gui::GuiSlicePatch> squeezed =
            gui::SliceNine({0, 0, 64, 64}, {0, 0, 10, 60},
                gui::GuiNineSliceInsets{8, 8, 8, 8});
        Check(!squeezed.empty(), "a squeezed nine-slice produced nothing");
        int widest = 0;
        for (const gui::GuiSlicePatch& patch : squeezed)
        {
            Check(patch.destination.width > 0 && patch.destination.height > 0,
                "a squeezed nine-slice emitted an empty patch");
            widest = std::max(widest,
                patch.destination.x + patch.destination.width);
        }
        Check(widest == 10,
            "a squeezed nine-slice reaches x=" + std::to_string(widest)
                + ", expected exactly 10 -- the margins no longer sum");
    }

    // --- the fixture, end to end -------------------------------------------
    gui::GuiInterpreter interpreter;
    std::string error;
    if (!interpreter.LoadFile(fixtures / "probe.gfx", error)
        || !interpreter.LoadFile(fixtures / "draw.gui", error))
    {
        std::cerr << "gui draw list: the fixture was refused: " << error
                  << '\n';
        return 2;
    }
    for (const std::string& diagnostic : interpreter.LoadDiagnostics())
    {
        std::cerr << "gui draw list: load diagnostic: " << diagnostic << '\n';
        ++failures;
    }

    const std::vector<gui::GuiResolvedWidget> widgets =
        interpreter.ResolveWindowLayout("draw_window", {});
    Check(!widgets.empty(), "the draw window resolved to nothing");
    const std::vector<gui::GuiRenderCommand> commands =
        gui::BuildGuiRenderQueue(widgets, {});
    Check(!commands.empty(), "the render queue is empty");
    // The queue is sorted by z then declaration order, so a backend can draw
    // it without sorting and a later widget covers an earlier one.
    for (std::size_t at = 1; at < commands.size(); ++at)
    {
        Check(commands[at - 1].zOrder < commands[at].zOrder
                || (commands[at - 1].zOrder == commands[at].zOrder
                    && commands[at - 1].order <= commands[at].order),
            "the render queue is not ordered by z then declaration order");
    }

    // Texture sizes, answered from here. The page is 64x64 except the strip,
    // which is four 32x32 frames side by side.
    gui::GuiDrawListContext context;
    std::vector<std::string> asked;
    context.textureSize = [&](std::string_view name, int& width, int& height)
    {
        asked.emplace_back(name);
        if (name == "GFX_probe_strip")
        {
            width = 128;
            height = 32;
            return true;
        }
        if (name == "GFX_probe_plain" || name == "GFX_probe_frame")
        {
            width = 64;
            height = 64;
            return true;
        }
        return false;
    };

    gui::GuiDrawListReport report;
    const std::vector<gui::GuiDrawQuad> quads =
        gui::BuildGuiDrawList(interpreter, commands, context, report);
    Check(!quads.empty(), "the draw list is empty");
    Check(report.quads == quads.size(),
        "the report's quad count disagrees with the list length");

    // --- one case per decision ---------------------------------------------
    {
        const auto found = QuadsFor(quads, commands, "draw_stretch");
        Check(found.size() == 1u,
            "a stretched sprite produced " + std::to_string(found.size())
                + " quads, expected 1");
        if (found.size() == 1u)
        {
            Check(Same(found[0]->source, {0, 0, 64, 64}),
                "stretch source is " + Show(found[0]->source)
                    + ", expected the whole 64x64 page");
            Check(Same(found[0]->destination, {10, 10, 80, 20}),
                "stretch destination is " + Show(found[0]->destination)
                    + ", expected the widget rect -- stretch must NOT preserve"
                      " the aspect ratio");
            Check(found[0]->texture == "GFX_probe_plain",
                "the quad does not name its sprite");
            Check(found[0]->colour == 0xFFFFFFFFu,
                "an opaque sprite is not white");
        }
    }
    {
        const auto found = QuadsFor(quads, commands, "draw_contain");
        Check(found.size() == 1u, "contain did not produce one quad");
        if (found.size() == 1u)
        {
            Check(Same(found[0]->destination, {40, 40, 20, 20}),
                "contain destination is " + Show(found[0]->destination)
                    + ", expected (40,40 20x20) -- 64x64 fitted into 80x20 and"
                      " centred");
            Check(Same(found[0]->source, {0, 0, 64, 64}),
                "contain changed the source rect; it only changes the "
                "destination");
        }
    }
    {
        const auto found = QuadsFor(quads, commands, "draw_center");
        Check(found.size() == 1u, "center did not produce one quad");
        if (found.size() == 1u)
        {
            // The page is bigger than the 20x10 box on both axes, so the
            // source is cropped from the middle: (64-20)/2 = 22, (64-10)/2 = 27.
            Check(Same(found[0]->source, {22, 27, 20, 10}),
                "center source is " + Show(found[0]->source)
                    + ", expected (22,27 20x10) -- the crop is not taken from "
                      "the middle of the page");
            Check(Same(found[0]->destination, {10, 70, 20, 10}),
                "center destination is " + Show(found[0]->destination));
        }
    }
    {
        const auto found = QuadsFor(quads, commands, "draw_frame");
        Check(found.size() == 1u, "a strip frame did not produce one quad");
        if (found.size() == 1u)
        {
            // Frame 3 of four across a 128x32 page: the third 32-wide column.
            Check(Same(found[0]->source, {64, 0, 32, 32}),
                "frame 3 of a four-frame strip is " + Show(found[0]->source)
                    + ", expected (64,0 32x32)");
        }
    }
    {
        const auto found = QuadsFor(quads, commands, "draw_nine");
        Check(found.size() == 9u,
            "a nine-slice widget produced " + std::to_string(found.size())
                + " quads, expected 9");
        if (found.size() == 9u)
        {
            for (const gui::GuiDrawQuad* quad : found)
            {
                Check(quad->texture == "GFX_probe_frame",
                    "a nine-slice patch lost its sprite name");
                Check(quad->source.width > 0 && quad->destination.width > 0,
                    "a nine-slice patch has no area");
            }
        }
    }
    {
        const auto found = QuadsFor(quads, commands, "draw_nine_squeezed");
        Check(!found.empty() && found.size() < 9u,
            "a nine-slice squeezed below its own insets produced "
                + std::to_string(found.size())
                + " quads -- expected some patches to collapse");
    }
    {
        const auto enabled = QuadsFor(quads, commands, "draw_button");
        const auto disabled = QuadsFor(quads, commands, "draw_button_disabled");
        Check(enabled.size() == 1u && disabled.size() == 1u,
            "the buttons did not each produce one quad");
        if (enabled.size() == 1u && disabled.size() == 1u)
        {
            Check(enabled[0]->colour == 0xFFFFFFFFu,
                "an enabled button is not drawn at full brightness");
            // brightness 0.5 -> 128 in each colour channel, opacity 0.25 -> 64
            // alpha. Both factors checked, because dimming by alpha alone
            // would leave a hole where the button sits over a panel edge.
            const std::uint32_t dim = disabled[0]->colour;
            Check(disabled[0]->effect.grayscale && !enabled[0]->effect.grayscale,
                "disabledGrayscale did not follow the enabled state");
            Check((dim & 0xFFu) == 128u,
                "a disabled button's red channel is "
                    + std::to_string(dim & 0xFFu)
                    + ", expected 128 -- disabledBrightness is not applied");
            Check(((dim >> 24) & 0xFFu) == 64u,
                "a disabled button's alpha is "
                    + std::to_string((dim >> 24) & 0xFFu)
                    + ", expected 64 -- disabledOpacity is not applied");
        }
    }
    {
        const auto found = QuadsFor(quads, commands, "draw_colorbox");
        Check(found.size() == 1u, "a colour box did not produce one quad");
        if (found.size() == 1u)
        {
            Check(found[0]->texture.empty()
                    && found[0]->source.width == 0
                    && found[0]->source.height == 0,
                "a colour box names a texture -- a flat fill samples nothing");
            // 1.0, 0.5, 0.0 -> 255, 128, 0 in 0xAABBGGRR.
            Check((found[0]->colour & 0xFFu) == 255u
                    && ((found[0]->colour >> 8) & 0xFFu) == 128u
                    && ((found[0]->colour >> 16) & 0xFFu) == 0u,
                "a colour box's declared colour did not survive, got 0x"
                    + std::to_string(found[0]->colour));
        }
    }
    {
        // A sprite with no declaration is SKIPPED and counted. Drawing it from
        // a guessed size would put a plausible rectangle on screen and hide a
        // content error forever.
        Check(QuadsFor(quads, commands, "draw_missing").empty(),
            "a widget naming an undeclared sprite was drawn anyway");
        Check(report.unresolvedTexture == 1u,
            "the report counted " + std::to_string(report.unresolvedTexture)
                + " unresolved sprites, expected 1");
        Check(std::find(asked.begin(), asked.end(), "GFX_probe_plain")
                != asked.end(),
            "the builder never asked for a texture size -- it is guessing");
    }

    // The list comes out in the queue's order, so a backend draws it as given.
    for (std::size_t at = 1; at < quads.size(); ++at)
    {
        Check(quads[at - 1].zOrder < quads[at].zOrder
                || (quads[at - 1].zOrder == quads[at].zOrder
                    && quads[at - 1].order <= quads[at].order),
            "the draw list is not in the queue's order");
    }

    {
        gui::GuiInterpreter meters;
        std::string meterError;
        Check(meters.LoadSource("meter.gfx", R"(spriteTypes = {
            progressbartype = { name = meter textureFile1 = "fill.dds" textureFile2 = "rest.dds" size = { x = 24 y = 8 } }
        })", meterError), "progress resource refused: " + meterError);
        Check(meters.LoadSource("meter.gui", R"(guiTypes = { windowType = {
            name = gauges size = { x = 100 y = 80 }
            iconType = { name = bar spriteType = meter position = { x = 60 y = 40 }
                valueSource = fraction rotation = -90 pivot = { x = 0 y = 1 } }
        } })", meterError), "progress layout refused: " + meterError);
        gui::GuiLayoutContext layout;
        layout.textResolver = [](std::string_view) { return std::string("0.25"); };
        auto widgets = meters.ResolveWindowLayout("gauges", layout);
        Check(widgets.size() == 2, "missing progress bar");
        if (widgets.size() == 2)
        {
            Check(widgets[1].transform.rotationDegrees == -90 && widgets[1].transform.pivotX == 0
                && widgets[1].transform.pivotY == 1, "explicit degree transform changed");
            widgets[1].clipRect = {40, 20, 20, 30};
            widgets[1].hasClipRect = true;
            gui::GuiDrawListContext draw;
            draw.textureFile = [](const std::string& file, int& width, int& height) {
                width = 48;
                height = 16;
                return file;
            };
            gui::GuiDrawListReport meterReport;
            const auto bars = gui::BuildGuiDrawList(meters, gui::BuildGuiRenderQueue(widgets, {}), draw, meterReport);
            Check(bars.size() == 2 && bars[0].destination.width == 6 && bars[0].source.width == 12
                && bars[1].destination.width == 18 && bars[1].source.x == 12 && bars[1].source.width == 36
                && bars[0].hasClip && bars[0].clip.x == 40 && bars[1].clip.width == 20,
                "rotated progress must crop the local fill, not scissor it before turning");
        }
    }

    {
        gui::GuiInterpreter battle;
        const fs::path content = "Dillen-Game";
        const auto native = content / "presentation/interface";
        if (!battle.LoadFile(native / "combat.gfx", error) || !battle.LoadFile(native / "combat.gui", error)
            || !battle.LoadFile(content / "assembly/statistics/battle_panel.gui", error))
        {
            std::cerr << "combat panel refused: " << error << '\n';
            return 3;
        }
        gui::GuiLayoutContext layout;
        layout.textResolver = [](std::string_view key) {
            return std::string(key == "item.org_share" ? "0.25" : key == "item.strength_share" ? "0.75" : "");
        };
        for (const std::string window : {"division_option", "ship_l_option", "ship_r_option", "wing_option"})
        {
            const auto row = battle.ResolveWindowLayout(window, layout);
            const auto bar = [&](std::string_view name) {
                return std::find_if(row.begin(), row.end(), [&](const auto& widget) {
                    return widget.definition && widget.definition->name == name;
                });
            };
            const auto org = bar("org_bar"), strength = bar("str_bar");
            Check(org != row.end() && strength != row.end() && org->progressValue == 0.25 && strength->progressValue == 0.75
                && org->transform.rotationDegrees == -90 && strength->transform.rotationDegrees == -90
                && org->rect.x == strength->rect.x + 6 && org->rect.y == strength->rect.y
                && gui::PointInsideTransformedWidget(*org, org->rect.x - 3, org->rect.y - 14)
                && !gui::PointInsideTransformedWidget(*strength, org->rect.x - 3, org->rect.y - 14)
                && gui::PointInsideTransformedWidget(*strength, strength->rect.x - 3, strength->rect.y - 14)
                && !gui::PointInsideTransformedWidget(*org, strength->rect.x - 3, strength->rect.y - 14)
                && !gui::PointInsideTransformedWidget(*org, org->rect.x + 10, org->rect.y + 2),
                window + ": native combat bars must be upright and individually addressable");
        }
    }

    {
        gui::GuiInterpreter charts;
        std::string chartError;
        Check(charts.LoadSource("charts.gfx", R"(spriteTypes = {
            PieChartType = { name = GFX_chart_pie size = 10 }
            LineChartType = { name = GFX_chart_line size = { x = 40 y = 24 } linewidth = 2 outline = yes allwaystransparent = no }
        })", chartError), "native chart resources refused: " + chartError);
        Check(charts.LoadSource("charts.gui", R"(guiTypes = { windowType = {
            name = charts size = { x = 120 y = 80 }
            iconType = { name = pie position = { x = 4 y = 8 } spriteType = GFX_chart_pie valueSource = slices }
            iconType = { name = line position = { x = 30 y = 8 } spriteType = GFX_chart_line valueSource = points }
        } })", chartError), "chart layout refused: " + chartError);
        gui::GuiDataRegistry data;
        gui::GuiListModel slices, points;
        for (std::uint64_t index = 0; index < 2; ++index)
        {
            gui::GuiListItem slice;
            slice.id = index + 1;
            slice.fields["value"] = 1.0;
            slice.fields["color"] = static_cast<std::int64_t>(index ? 0xFF00FF00u : 0xFF0000FFu);
            slices.items.push_back(slice);
            slice.fields["x"] = static_cast<double>(index);
            slice.fields["y"] = static_cast<double>(index);
            points.items.push_back(std::move(slice));
        }
        data.SetList("slices", slices);
        data.SetList("points", points);
        gui::GuiLayoutContext layout;
        layout.listResolver = [&](std::string_view name) { return data.FindList(name); };
        const auto widgets = charts.ResolveWindowLayout("charts", layout);
        Check(widgets.size() == 3 && widgets[1].rect.width == 20 && widgets[2].rect.width == 40,
            "native chart sizes did not reach layout");
        const auto queue = gui::BuildGuiRenderQueue(widgets, {});
        gui::GuiDrawListReport chartReport;
        const auto drawn = gui::BuildGuiDrawList(charts, queue, {}, chartReport);
        Check(chartReport.invalidChartData == 0 && !drawn.empty()
            && chartReport.unresolvedTexture == 0, "charts were not drawn through the shared draw list");
        Check(std::any_of(drawn.begin(), drawn.end(), [](const auto& quad) { return quad.colour == 0xFF00FF00u; })
            && std::any_of(drawn.begin(), drawn.end(), [](const auto& quad) { return quad.colour == 0xFF0000FFu; }),
            "chart series colors were replaced or lost");
        slices.items.front().fields["value"] = -1.0;
        data.SetList("slices", slices);
        const auto invalid = charts.ResolveWindowLayout("charts", layout);
        gui::BuildGuiDrawList(charts, gui::BuildGuiRenderQueue(invalid, {}), {}, chartReport);
        Check(chartReport.invalidChartData == 1, "invalid chart data was silently drawn");
    }

    if (failures != 0)
    {
        std::cerr << "gui draw list: " << failures << " failure(s)\n";
        return 3;
    }
    std::cout << "gui draw list: passed (" << commands.size()
              << " commands into " << quads.size()
              << " quads, " << report.unsupportedType
              << " widget types not yet emitted)\n";
    return 0;
}
