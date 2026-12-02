#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

#include "gui_button_effect.hpp"
#include "gui_runtime.hpp"
#include "gui_vertex_builder.hpp"

namespace {

namespace gui = dillen::presentation::gui;

void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

}

int main()
{
    try
    {
        const std::string sourcePath = "Dillen-Game/presentation/gfx/FX/buttonstate.fx";
        std::string message;
        dillen::presentation::GuiButtonStateEffect shader;
        Require(dillen::presentation::LoadGuiButtonStateEffect(sourcePath, shader, message), message);
        std::ifstream input(sourcePath, std::ios::binary);
        std::string changed{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        changed.replace(changed.find("0.1"), 3, "0.3");
        Require(!dillen::presentation::CompileGuiButtonStateEffect(changed, shader, message)
            && message.find("gui.effect_unsupported") == 0, "unknown shader was silently approximated");
        Require(!dillen::presentation::LoadGuiButtonStateEffect("absent_shader.fx", shader, message),
            "missing shader was silently accepted");

        gui::GuiInterpreter politics;
        Require(politics.LoadFile("Dillen-Game/presentation/interface/country_politics.gfx", message), message);
        const auto* portrait = politics.FindSprite("GFX_empty_position");
        Require(portrait && !portrait->effectFile.empty(), "native minister placeholder lost its FX");
        const auto portraitFx = politics.ResolveAssetPath(portrait->effectFile, "Dillen-Game/presentation");
        dillen::presentation::GuiButtonStateEffect interpolated;
        Require(dillen::presentation::LoadGuiButtonStateEffect(portraitFx, interpolated, message), message);
        for (auto visual : {gui::GuiVisualState::Up, gui::GuiVisualState::Over,
                 gui::GuiVisualState::Down, gui::GuiVisualState::Disabled})
        {
            auto point = shader.Sample(visual);
            const auto linear = interpolated.Sample(visual);
            Require(point.sampler == gui::GuiSampler::PointWrap && linear.sampler == gui::GuiSampler::LinearWrap,
                "native FX lost its per-draw sampler");
            point.sampler = linear.sampler;
            Require(point == linear, "interpolated button changed the native colour operation");
        }
        std::ifstream linearInput(portraitFx, std::ios::binary);
        std::string mixed{std::istreambuf_iterator<char>(linearInput), std::istreambuf_iterator<char>()};
        mixed.replace(mixed.find("MagFilter = Linear"), sizeof("MagFilter = Linear") - 1, "MagFilter = Point");
        Require(!dillen::presentation::CompileGuiButtonStateEffect(mixed, interpolated, message)
            && message.find("gui.effect_unsupported") == 0, "unverified mixed filter accepted as a known button FX");
        Require(!dillen::presentation::LoadGuiButtonStateEffect("Dillen-Game/presentation/gfx/FX/progress.fx", interpolated, message)
            && message.find("gui.effect_unsupported") == 0, "progress FX accepted as a button FX");

        gui::GuiInterpreter interpreter;
        Require(interpreter.LoadFile("Dillen-Game/presentation/interface/core.gfx", message), message);
        const auto* sprite = interpreter.FindSprite("GFX_button_standard_511");
        Require(sprite && sprite->frameCount == 1 && !sprite->effectFile.empty(), "native button lost its effect declaration");
        gui::WidgetDefinition button;
        button.type = gui::WidgetType::Button;
        button.spriteName = sprite->name;
        gui::GuiResolvedWidget first;
        first.definition = &button;
        first.rect = {20, 30, 250, 28};
        first.listName = "choices";
        first.listIndex = 0;
        first.listItemId = 100;
        button.actions.onClick = "choose";
        auto second = first;
        second.rect.y += 30;
        second.listIndex = 1;
        second.listItemId = 101;
        std::vector<gui::GuiResolvedWidget> widgets{first, second};
        gui::GuiRuntimeInputState state;
        gui::GuiEventRouter router;
        gui::GuiDrawListContext context;
        context.inputState = &state;
        context.textureSize = [](std::string_view, int& width, int& height) { width = 250; height = 28; return true; };
        context.spriteEffect = [&](const auto&, auto visual, auto& effect) { effect = shader.Sample(visual); return true; };
        const auto draw = [&] {
            gui::GuiDrawListReport report;
            auto quads = gui::BuildGuiDrawList(interpreter, gui::BuildGuiRenderQueue(widgets, {}), context, report);
            Require(quads.size() == 2 && report.unresolvedEffect == 0, "button effect did not reach the draw list");
            Require(quads[0].source.width == 250 && quads[0].source.height == 28, "state fabricated atlas frames");
            return quads;
        };
        Require(draw()[0].effect.additive[0] == 0.0f, "up state changed the source colour");
        router.ProcessMove(widgets, state, 30, 40);
        Require(draw()[0].effect.additive[0] == 0.1f && draw()[1].effect.additive[0] == 0.0f,
            "hover was applied to a different stable list item");
        router.ProcessPress(widgets, state, 30, 40);
        Require(draw()[0].effect.additive[0] == -0.1f, "down did not subtract the source shader's RGB offset");
        router.ProcessMove(widgets, state, 30, 70);
        Require(draw()[0].effect.additive[0] == 0.0f && draw()[1].effect.additive[0] == 0.1f,
            "leaving a pressed button retained its down state");
        Require(router.ProcessRelease(widgets, state, 30, 70).size() == 0, "release on a different row executed a choice");
        widgets[0].enabled = false;
        auto quads = draw();
        Require(quads[0].effect.grayscale && quads[0].effect.grayscaleWeights[1] == 0.715160f
            && quads[0].colour == 0xffffffffu, "disabled used an invented opacity instead of luminance");
        const auto vertices = gui::BuildGuiVertices(quads, context.textureSize);
        Require(vertices.batches.size() == 2 && vertices.batches[0].effect.grayscale
            && !vertices.batches[1].effect.grayscale, "batching leaked an effect to the next widget");
        context.spriteEffect = [](const auto&, auto, auto&) { return false; };
        gui::GuiDrawListReport rejected;
        Require(gui::BuildGuiDrawList(interpreter, gui::BuildGuiRenderQueue(widgets, {}), context, rejected).empty()
            && rejected.unresolvedEffect == 2, "unsupported effect was drawn as a successful state");

        Require(interpreter.LoadSource("movable.gui", R"(
            guiTypes = { windowType = { name = draggable_content moveable = yes
                position = { x = 40 y = 50 } size = { x = 300 y = 240 } clipChildren = yes
                guiButtonType = { name = backdrop position = { x = 0 y = 0 } size = { x = 300 y = 240 } }
                textBoxType = { name = heading text = title position = { x = 20 y = 20 } size = { x = 160 y = 30 } }
                guiButtonType = { name = choice onClick = choose enabled = no
                    position = { x = 20 y = 180 } size = { x = 100 y = 28 } }
            } }
        )", message), message);
        gui::GuiWindowRuntime window;
        Require(window.Bind(interpreter, "draggable_content"), "generic movable window did not bind");
        const auto original = window.ResolveLayout();
        gui::WidgetDefinition covering;
        covering.type = gui::WidgetType::Button;
        gui::GuiResolvedWidget coveringWidget;
        coveringWidget.definition = &covering;
        coveringWidget.rect = {40, 50, 300, 240};
        auto covered = original;
        covered.push_back(coveringWidget);
        Require(!window.BeginMove(covered, 70, 80), "drag passed through a foreground window");
        Require(!window.BeginMove(original, 65, 240), "disabled action button became a drag surface");
        Require(window.BeginMove(original, 70, 80) && window.MoveTo(137, 124), "background/title drag did not start");
        const auto moved = window.ResolveLayout();
        Require(moved.size() == original.size(), "moving changed the widget tree");
        for (std::size_t index = 0; index < original.size(); ++index)
        {
            Require(moved[index].rect.x == original[index].rect.x + 67
                && moved[index].rect.y == original[index].rect.y + 44, "child draw/hit geometry did not move together");
            if (original[index].hasClipRect)
                Require(moved[index].clipRect.x == original[index].clipRect.x + 67
                    && moved[index].clipRect.y == original[index].clipRect.y + 44, "clip was left at its old position");
        }
        const auto text = window.BuildTextCommands();
        Require(!text.empty() && text.front().rect.x == 127 && text.front().rect.y == 114,
            "text placement used a second geometry source");
        window.EndMove();
        Require(!window.MoveTo(500, 500) && window.OffsetX() == 67, "released drag kept moving");
        Require(window.Definition()->rect.x == 40 && window.Definition()->rect.y == 50,
            "moving overwrote authored native geometry");
        Require(window.Bind(interpreter, "draggable_content") && window.OffsetX() == 0,
            "rebinding retained stale drag placement");
        Require(interpreter.LoadSource("drag_band.gui", R"(
            guiTypes = { windowType = { name = explicit_band moveable = yes dragHeight = 30
                position = { x = 10 y = 10 } size = { x = 200 y = 200 }
            } }
        )", message), message);
        Require(window.Bind(interpreter, "explicit_band"), "explicit drag band did not bind");
        const auto band = window.ResolveLayout();
        Require(!window.BeginMove(band, 30, 100) && window.BeginMove(band, 30, 20),
            "authored dragHeight was ignored");
        std::cout << "native GUI interaction: passed (FX source, four states, stable items, batching, drag, text and clips)\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "native GUI interaction: " << error.what() << '\n';
        return 1;
    }
}
