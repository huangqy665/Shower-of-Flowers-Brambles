#include <algorithm>
#include <iostream>
#include <stdexcept>
#include <string>

#include "dds_image.hpp"
#include "gui_data.hpp"
#include "gui_condition_groups.hpp"
#include "gui_runtime.hpp"
#include "gui_text_layout.hpp"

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
        gui::GuiInterpreter interpreter;
        std::string message;
        for (const auto* file : {"core.gfx", "eu3dialog.gfx", "eventwindow.gui"})
            Require(interpreter.LoadFile(std::string("Dillen-Game/presentation/interface/") + file, message), message);
        Require(interpreter.LoadFile("Dillen-Game/presentation/events/assets/event_binding.gui", message), message);
        const auto* window = interpreter.FindWindow("EventWindow");
        const auto* row = interpreter.FindTemplate("EventOptionButton", "temp_chi");
        Require(window && window->rect.x == 112 && window->rect.y == 84
            && window->rect.width == 820 && window->rect.height == 680, "native window geometry changed");
        Require(row && row->rect.x == 406 && row->rect.y == 609 && row->font == "Arial12_black"
            && row->text == "I Do." && row->spriteName == "GFX_button_standard_511"
            && row->alignment == "center", "native button template or caption alignment was discarded");
        gui::GuiDataRegistry data;
        data.Set("event.open", true);
        data.Set("event.ready", true);
        data.Set("event.interactive", true);
        data.Set("event.fields.title", "title_key");
        data.Set("event.fields.picture", "Bzura");
        gui::GuiListModel choices;
        for (int index = 0; index < 6; ++index)
        {
            gui::GuiListItem item;
            item.id = 100 + index;
            item.fields["fields.name"] = std::string("choice_") + std::to_string(index);
            choices.items.push_back(std::move(item));
        }
        data.SetList("event.options", choices);
        auto context = data.MakeLayoutContext();
        gui::GuiConditionGroups groups;
        Require(groups.LoadFile("Dillen-Game/common/event_temp.txt", message), message);
        Require(groups.Matches("temp_chi", "CHI") && groups.Matches("temp_jap", "JAP")
            && groups.Matches("temp_chc", "CHC") && groups.Matches("temp_chc", "PRC")
            && groups.Matches("temp_chi", "CSD") && !groups.Matches("temp_chi", "JAP")
            && !groups.Matches("temp_jap", "jap"), "declared groups or case-sensitive tags were not preserved");
        context.conditionEvaluator = [&](std::string_view condition) {
            return groups.Contains(condition) ? groups.Matches(condition, "CHI") : data.ResolveBool(condition);
        };
        context.localizationResolver = [](std::string_view key) {
            return key == "choice_0" ? std::string("山雨欲来.....") : "localized:" + std::string(key);
        };
        context.textureSize = [&](std::string_view name, int& width, int& height) {
            const auto path = interpreter.ResolveTexture(std::string(name), "Dillen-Game/presentation");
            Require(path.extension() == ".dds", "native TGA resource did not resolve to its actual DDS payload");
            const auto image = dillen::presentation::LoadDds(path.string());
            Require(static_cast<bool>(image), image.message);
            width = static_cast<int>(image.width);
            height = static_cast<int>(image.height);
            return true;
        };
        gui::GuiWindowRuntime runtime;
        Require(runtime.Bind(interpreter, "EventWindow"), "native window is not bindable");
        const auto nativeWidgets = runtime.ResolveLayout(context);
        const auto picture = std::find_if(nativeWidgets.begin(), nativeWidgets.end(),
            [](const auto& widget) { return widget.definition->name == "event_images"; });
        const auto description = std::find_if(nativeWidgets.begin(), nativeWidgets.end(),
            [](const auto& widget) { return widget.definition->name == "Description"; });
        Require(picture != nativeWidgets.end() && picture->rect.width == 224 && picture->rect.height == 342,
            "dynamic picture dimensions changed the declared native picture slot");
        Require(description != nativeWidgets.end() && description->rect.width == 310 && description->rect.height == 435,
            "native maxWidth/maxHeight text-box geometry was ignored");
        const auto layout = runtime.BuildListRuntimeLayout("event_options", choices, {}, {}, context);
        Require(layout.items.size() == 6 && layout.rowStep == 30 && layout.viewport.x == 518
            && layout.viewport.y == 693 && layout.viewport.width == 250 && layout.viewport.height == 71,
            "native position resource or texture dimensions were replaced");
        Require(layout.items[0].rect.width == 250 && layout.items[0].rect.height == 28
            && layout.items[1].rect.y - layout.items[0].rect.y == 30, "button geometry and hit geometry disagree");
        const auto labels = runtime.BuildListTextCommands("event_options", context);
        Require(labels.size() == 6 && labels.front().font == "Arial12_black"
            && labels.front().text == "山雨欲来....." && labels.front().alignment == gui::GuiTextAlignment::Center,
            "root button labels lost native font, binding or centering");
        gui::GuiFontSource captionSource;
        captionSource.face = [](std::string_view, std::string& face, gui::GuiFontFace& metrics) {
            face = "caption_face";
            metrics = {16, 12};
            return true;
        };
        const gui::GuiGlyphBox captionGlyph{0, 0, 4, 8, 0, 8, 5};
        captionSource.glyph = [&](std::string_view, char32_t) { return &captionGlyph; };
        gui::GuiTextLayoutReport captionReport;
        const auto captionQuads = gui::BuildGuiTextQuads({labels.front()}, interpreter, captionSource, captionReport);
        Require(captionReport.unresolvedFont == 0 && captionReport.missingGlyphs == 0 && captionQuads.size() == 9
            && captionQuads.front().destination.x == labels.front().rect.x + (250 - 45) / 2
            && captionQuads.front().destination.y == labels.front().rect.y + (28 - 16) / 2 + 12 - 8,
            "short localized native caption is not centered in the actual button rectangle");
        auto japaneseContext = context;
        japaneseContext.conditionEvaluator = [&](std::string_view condition) {
            return groups.Contains(condition) ? groups.Matches(condition, "JAP") : data.ResolveBool(condition);
        };
        const auto* japanese = interpreter.FindWindow("EventWindow", japaneseContext);
        const auto japaneseWidgets = runtime.ResolveLayout(japaneseContext);
        const auto japanesePicture = std::find_if(japaneseWidgets.begin(), japaneseWidgets.end(), [](const auto& widget) {
            return widget.definition->name == "event_images";
        });
        const auto japaneseTitle = std::find_if(japaneseWidgets.begin(), japaneseWidgets.end(), [](const auto& widget) {
            return widget.definition->name == "Title";
        });
        Require(japanese && japanese->layoutVariant == "temp_jap"
            && japanesePicture != japaneseWidgets.end() && japanesePicture->rect.x == 500 && japanesePicture->rect.width == 232
            && japaneseTitle != japaneseWidgets.end() && japaneseTitle->rect.x == 754 && japaneseTitle->rect.width == 48
            && japaneseTitle->definition->writingMode == "vertical_rl",
            "Japanese template did not select its own picture and vertical title layout");
        const auto japaneseList = runtime.BuildListRuntimeLayout("event_options", choices, {}, {}, japaneseContext);
        Require(japaneseList.viewport.x == 176 && japaneseList.viewport.y == 686 && japaneseList.rowStep == 30,
            "conditional templates mixed their option prototype or position resources");
        auto communistContext = context;
        communistContext.conditionEvaluator = [&](std::string_view condition) {
            return groups.Contains(condition) ? groups.Matches(condition, "CHC") : data.ResolveBool(condition);
        };
        const auto* communist = interpreter.FindWindow("EventWindow", communistContext);
        const auto communistWidgets = runtime.ResolveLayout(communistContext);
        const auto communistWidget = [&](std::string_view name) {
            return std::find_if(communistWidgets.begin(), communistWidgets.end(), [&](const auto& widget) {
                return widget.definition->name == name;
            });
        };
        const auto communistBackground = communistWidget("Background");
        const auto communistPicture = communistWidget("event_images");
        const auto communistTitle = communistWidget("Title");
        const auto communistDescription = communistWidget("Description");
        Require(communist && communist->layoutVariant == "temp_chc"
            && communistBackground != communistWidgets.end() && communistBackground->definition->spriteName == "GFX_bg_event_chc"
            && communistPicture != communistWidgets.end() && communistPicture->rect.x == 144 && communistPicture->rect.y == 126
            && communistPicture->rect.width == 242 && communistPicture->rect.height == 264
            && communistTitle != communistWidgets.end() && communistTitle->rect.x == 410 && communistTitle->rect.width == 64
            && communistTitle->definition->writingMode == "vertical_rl"
            && communistDescription != communistWidgets.end() && communistDescription->rect.x == 144
            && communistDescription->rect.y == 418 && communistDescription->rect.width == 328
            && communistDescription->rect.height == 258,
            "CHC template did not use its own background, upper picture/title and lower body frames");
        const auto communistList = runtime.BuildListRuntimeLayout("event_options", choices, {}, {}, communistContext);
        Require(communistList.viewport.x == 184 && communistList.viewport.y == 686 && communistList.rowStep == 30,
            "CHC options mixed their prototype or position resource with another template");
        int backgroundWidth = 0;
        int backgroundHeight = 0;
        Require(context.textureSize("GFX_bg_event_chc", backgroundWidth, backgroundHeight)
            && backgroundWidth == 820 && backgroundHeight == 680, "CHC background did not resolve to its actual DDS");
        auto missingContext = context;
        missingContext.conditionEvaluator = [](std::string_view) { return false; };
        Require(runtime.ResolveLayout(missingContext).empty(), "undefined country silently selected the first template");
        missingContext.conditionEvaluator = [](std::string_view) { return true; };
        Require(runtime.ResolveLayout(missingContext).empty(), "overlapping template conditions silently selected one variant");
        Require(!groups.LoadSource("bad_groups.txt", "same = { A } same = { B }", message)
            && groups.Matches("temp_chi", "CHI"), "failed group loading replaced the active declarations");
        Require(!groups.LoadSource("bad_groups.txt", "a != { A }", message), "non-assignment group declaration was accepted");
        Require(!groups.LoadSource("bad_groups.txt", "a = { tag = A }", message), "a nested assignment became a tag value");
        gui::GuiListRuntimeState scrolling;
        scrolling.scrollOffset = 10000;
        const auto scrolled = runtime.BuildListRuntimeLayout("event_options", choices, scrolling, {}, context);
        Require(scrolled.items.back().visible && scrolled.items.back().itemId == 105
            && scrolled.scrollOffset == 107, "native choices did not scroll with stable identities");
        const auto title = std::find_if(window->children.begin(), window->children.end(),
            [](const auto& child) { return child.name == "Title"; });
        Require(title != window->children.end(), "native title is missing");
        Require(!interpreter.LoadSource("bad_binding.gui", R"(
            guiBindings = { windowBinding = { name = EventWindow
                widgetBinding = { name = Title textSource = changed position = { x = 0 y = 0 } }
            } }
        )", message), "binding was allowed to override native geometry");
        Require(title->textSource == "event.fields.title", "failed binding partially changed an existing window");
        Require(!interpreter.LoadSource("duplicate_binding.gui", R"(
            guiBindings = { windowBinding = { name = EventWindow
                repeatBinding = { name = another_list template = EventOptionButton
                    stepPosition = event_option_offset dataSource = event.options }
            } }
        )", message), "duplicate template instances were accepted");

        gui::GuiInterpreter generic;
        Require(!generic.LoadSource("missing_condition.gui", "bg_event_temp = { guiTypes = {} }", message),
            "conditional template without visible was accepted");
        Require(generic.LoadSource("generic.gui", R"(
            guiTypes = {
                windowType = { name = independent position = { x = 10 y = 20 } size = { x = 300 y = 200 }
                    iconType = { name = anchored spriteType = art orientation = UPPER_RIGHT } }
                guiButtonType = { name = prototype position = { x = 0 y = 100 } buttonFont = a_style buttonText = caption quadTextureSprite = art }
                guiButtonType = { name = left_caption alignment = left buttonText = caption }
                positionType = { name = step position = { x = 15 y = 25 } }
            }
            spriteTypes = { spriteType = { name = art texturefile = sample.dds } }
            guiBindings = { windowBinding = { name = independent
                repeatBinding = { name = rows template = prototype stepPosition = step dataSource = items textSource = item.label }
            } }
        )", message), message);
        Require(generic.FindTemplate("prototype")->alignment == "center"
            && generic.FindTemplate("left_caption")->alignment == "left",
            "button default centering overrides explicit alignment");
        gui::GuiLayoutContext genericContext;
        genericContext.textureSize = [](std::string_view, int& width, int& height) { width = 40; height = 20; return true; };
        const auto widgets = generic.ResolveWindowLayout("independent", genericContext);
        const auto anchored = std::find_if(widgets.begin(), widgets.end(),
            [](const auto& widget) { return widget.definition->name == "anchored"; });
        Require(anchored != widgets.end() && anchored->rect.x == 270 && anchored->rect.width == 40,
            "intrinsic texture dimensions were inferred after anchoring");
        const auto* font = interpreter.FindOutlineFont("Arial14_black");
        Require(font && font->fontName == "NSimSun" && font->height == 13 && font->charset == "GB2312",
            "native outline font declaration was discarded");
        gui::GuiFontSource source;
        bool sawDeclaration = false;
        source.outlineFace = [&](const auto& declaration, std::string& face, gui::GuiFontFace& metrics) {
            sawDeclaration = declaration.height == 13 && declaration.charset == "GB2312";
            face = "resolved_outline";
            metrics = {13, 10};
            return true;
        };
        const gui::GuiGlyphBox glyph{0, 0, 4, 8, 0, 8, 5};
        source.glyph = [&](std::string_view, char32_t) { return &glyph; };
        gui::GuiTextCommand command;
        command.definition = &*title;
        command.font = "Arial14_black";
        command.rect = {0, 0, 40, 20};
        command.text = "A";
        gui::GuiTextLayoutReport report;
        const auto quads = gui::BuildGuiTextQuads({command}, interpreter, source, report);
        Require(sawDeclaration && report.unresolvedFont == 0 && quads.size() == 1
            && (quads.front().colour & 0x00ffffffu) == 0, "outline provider lost native height, charset or colour");
        std::cout << "native GUI binding: passed (native layout, templates, actual DDS sizes, labels, scrolling, strict binding, outline styles)\n";
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "native GUI binding: " << error.what() << '\n';
        return 1;
    }
}
