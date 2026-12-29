#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>

#include "dds_image.hpp"
#include "gui_data.hpp"
#include "gui_condition_groups.hpp"
#include "gui_draw_list.hpp"
#include "gui_runtime.hpp"
#include "gui_text_layout.hpp"
#include "package_content_digest.hpp"
#include "syntax_parser.hpp"
#include "masked_sprite.hpp"
#include "image_binding.hpp"
#include "../lib/desktop/desktop_gui_layout.hpp"

namespace {

namespace gui = dillen::presentation::gui;

void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

void CheckNativeLobbyGeometry()
{
    namespace desktop = dillen::desktop::detail;
    using Rect = gui::GuiRect;
    const std::filesystem::path root = "Dillen-Game/presentation";
    gui::GuiInterpreter interpreter;
    std::string message;
    for (const auto* file : {"core.gfx", "temp_frontend.gfx", "core.gui", "temp_frontend.gui", "menubar.gui", "lobby.gui"})
        Require(interpreter.LoadFile(root / "interface" / file, message), message);
    Require(interpreter.LoadFile(root.parent_path() / "assembly/bindings/lobby/assets/start_bindings.gui", message), message);
    Require(interpreter.LoadSource("frame_links.gui", R"(
        guiBindings = { windowBinding = { name = lobby widgetBinding = {
            name = bookmarks_list path = bookmarks/bookmarks_list itemTemplate = bookmark_entry
        } } }
        guiTypes = { windowType = { name = holder orientation = UPPER_RIGHT position = { x=-287 y=15 }
            size = { x=260 y=180 } clipChildren=yes
            windowType = { name = nested position={ x=20 y=12 } size={ x=190 y=120 }
                windowType = { name = fill fullScreen=yes size={ x=3 y=3 }
                    listboxType = { name = cards orientation=UPPER_RIGHT position={ x=-95 y=5 } size={ x=80 y=70 }
                        background=console_background borderSize={ x=3 y=11 } offset={ x=-7 y=9 }
                        scrollbartype=standardlistbox_slider spacing=2 itemTemplate=bookmark_entry dataSource="{cards.view}" }
                }
            }
        } }
    )", message), message);

    gui::GuiDataRegistry data;
    for (const auto* flag : {"app.idle", "app.start_page", "app.bookmarks", "start.ready"}) data.Set(flag, true);
    data.Set("start.heading", "A");
    data.Set("start.country_title", "A");
    gui::GuiListModel model;
    for (int index = 0; index < 6; ++index)
    {
        gui::GuiListItem item;
        item.id = 101 + index;
        item.fields["icon"] = std::string("GFX_bg_startdate_1936");
        item.fields["title"] = item.fields["date"] = std::string("A");
        model.items.push_back(std::move(item));
    }
    data.SetList("start.bookmarks", model);
    data.SetList("other.bookmarks", model);
    data.Set("cards.view", "start.bookmarks");
    std::map<std::string, std::pair<int, int>> dimensions;
    const auto textureSize = [&](std::string_view sprite, int& width, int& height) {
        auto [size, inserted] = dimensions.try_emplace(std::string(sprite));
        if (inserted)
        {
            const auto path = interpreter.ResolveTexture(size->first, root);
            if (!path.empty() && std::filesystem::is_regular_file(path))
            {
                const auto image = dillen::presentation::LoadDds(path.string());
                if (image) size->second = {static_cast<int>(image.width), static_cast<int>(image.height)};
            }
        }
        width = size->second.first;
        height = size->second.second;
        return width > 0 && height > 0;
    };
    gui::GuiDrawListContext draw;
    draw.textureSize = textureSize;
    draw.spriteEffect = [](const auto&, auto, auto&) { return true; };
    gui::GuiFontSource fonts;
    fonts.face = [](std::string_view style, std::string& face, gui::GuiFontFace& metrics) {
        face = std::string(style); metrics = {12, 9}; return true;
    };
    fonts.outlineFace = [&](const auto& font, auto& face, auto& metrics) { return fonts.face(font.fontName, face, metrics); };
    const gui::GuiGlyphBox glyph{0, 0, 6, 8, 0, 8, 6};
    fonts.glyph = [&](std::string_view, char32_t) { return &glyph; };
    const auto expect = [](Rect actual, Rect wanted, const std::string& label) {
        const auto show = [](Rect rect) { return std::to_string(rect.x) + "," + std::to_string(rect.y) + " "
            + std::to_string(rect.width) + "x" + std::to_string(rect.height); };
        Require(actual.x == wanted.x && actual.y == wanted.y && actual.width == wanted.width && actual.height == wanted.height,
            label + ": got " + show(actual) + ", expected " + show(wanted));
    };
    struct Screen { int width, height, logicalWidth, logicalHeight; Rect firstCard, play; };
    for (const Screen screen : {
        Screen{1600, 900, 1600, 900, {5, 55, 240, 44}, {1358, 750, 240, 76}},
        Screen{1280, 800, 1600, 1000, {4, 44, 192, 35}, {1086, 680, 192, 61}},
        Screen{1365, 720, 1706, 900, {4, 44, 192, 35}, {1171, 600, 192, 61}},
        Screen{1200, 750, 1600, 1000, {4, 41, 180, 33}, {1019, 638, 180, 57}}})
    {
        auto layout = data.MakeLayoutContext();
        layout.textureSize = textureSize;
        layout.hasRootClientRect = true;
        layout.rootClientRect = {0, 0, 1600, 900};
        desktop::Viewport viewport(screen.width, screen.height, layout);
        desktop::WindowState state;
        Require(state.runtime.Bind(interpreter, "lobby"), "native lobby missing");
        desktop::WindowFrame frame;
        frame.state = &state;
        frame.LayoutWindow(layout, viewport);
        const auto find = [&](std::string_view name, int row = -1) -> const desktop::Widget& {
            const auto found = std::find_if(frame.logical.begin(), frame.logical.end(), [&](const auto& widget) {
                return widget.definition->name == name && widget.listIndex == row;
            });
            Require(found != frame.logical.end(), "missing lobby geometry: " + std::string(name));
            return *found;
        };
        const auto queue = gui::BuildGuiRenderQueue(frame.logical, {});
        const auto painted = [&](const desktop::Widget& widget) {
            const auto command = std::find_if(queue.begin(), queue.end(), [&](const auto& entry) {
                return entry.widget == &widget && entry.type != gui::GuiRenderCommandType::Text;
            });
            Require(command != queue.end(), "missing draw command: " + widget.definition->name);
            gui::GuiDrawListReport report;
            const auto quads = gui::BuildGuiDrawList(interpreter, {*command}, draw, report);
            Require(quads.size() == 1 && !report.unresolvedTexture && !report.unresolvedEffect, "missing art: " + widget.definition->name);
            const auto& quad = quads.front();
            const auto area = viewport.Pixels(quad.destination);
            auto visible = desktop::Intersect(area, viewport.Screen());
            if (quad.hasClip) visible = desktop::Intersect(visible, viewport.Pixels(quad.clip));
            const auto& target = frame.pixels.at(&widget - frame.logical.data());
            expect(target.rect, area, "paint/hit rectangle: " + widget.definition->name);
            expect(desktop::Bounds(target), visible, "paint/hit clipping: " + widget.definition->name);
            return visible;
        };
        const auto hit = [&](int x, int y, const desktop::Widget* wanted) {
            const auto* target = desktop::FrontControl(frame, x, y);
            Require(target == (wanted ? &frame.pixels.at(wanted - frame.logical.data()) : nullptr),
                "wrong lobby hit at " + std::to_string(x) + "," + std::to_string(y)
                + ": " + (target ? target->definition->name : "none"));
        };
        const auto textHit = [&](const desktop::Widget& label, const desktop::Widget* target, Rect backdrop) {
            const auto& caption = frame.captions.at(label.order).text;
            gui::GuiTextLayoutReport report;
            const auto quads = gui::BuildGuiTextQuads({caption}, interpreter, fonts, report);
            Require(quads.size() == 1, "missing text quad: " + label.definition->name);
            const auto ink = viewport.Pixels(quads.front().destination);
            expect(desktop::Intersect(ink, backdrop), ink, "text outside its background: " + label.definition->name);
            if (quads.front().hasClip)
                expect(desktop::Intersect(ink, viewport.Pixels(quads.front().clip)), ink, "clipped text: " + label.definition->name);
            hit(ink.x + ink.width / 2, ink.y + ink.height / 2, target);
        };
        const auto click = [&](const desktop::Widget& widget, Rect art) {
            const int x = art.x + art.width - 1, y = art.y + art.height / 2;
            hit(x, y, &widget);
            gui::GuiRuntimeInputState input;
            gui::GuiEventRouter router;
            router.ProcessPress(frame.pixels, input, x, y);
            const auto events = router.ProcessRelease(frame.pixels, input, x, y);
            Require(std::any_of(events.begin(), events.end(), [&](const auto& event) {
                return event.phase == gui::GuiActionPhase::Click && event.widget->definition == widget.definition
                    && event.action == widget.definition->actions.onClick
                    && event.itemId == widget.listItemId;
            }), "no click at the painted edge of " + widget.definition->name);
        };
        const int wide = screen.logicalWidth;
        expect(find("lobby").rect, {0, 0, wide, screen.logicalHeight}, "fullscreen lobby");
        expect(viewport.Pixels(find("lobby").rect), viewport.Screen(), "framebuffer edge");
        expect(find("bookmarks_list").rect, {-5, 44, 235, 342}, "authored outer list");
        const auto secondTab = painted(find("cgm_tab"));
        const auto firstTab = painted(find("newgame_tab"));
        hit(firstTab.x + firstTab.width / 2, firstTab.y + firstTab.height / 2, &find("newgame_tab"));
        hit(secondTab.x + secondTab.width / 2, secondTab.y + secondTab.height - 1, &find("cgm_tab"));
        for (int index = 0; index < 6; ++index)
        {
            const auto& card = find("bookmark", index);
            const auto& row = find("bookmark_entry", index);
            expect(row.rect, {5, 56 + 44 * index, 320, 42}, "row template extent");
            expect(card.rect, {5, 55 + 44 * index, 240, 44}, "selected sprite frame");
            Require(card.listSlot == find("bookmarks_list").definition && card.listItemId == model.items[index].id,
                "borrowed a sibling list slot or lost the row ID");
            const auto art = painted(card);
            expect(art, viewport.Pixels(card.rect), "clipped bookmark art");
            if (!index)
            {
                expect(art, screen.firstCard, "first bookmark pixels");
                Require(art.y >= secondTab.y + secondTab.height, "first card overlaps second tab row");
            }
            textHit(find("title", index), &card, art);
            textHit(find("date", index), &card, art);
            click(card, art);
            hit(art.x + art.width, art.y + art.height / 2, nullptr);
        }
        expect(find("year_label").rect, {wide / 2 - 300, 10, 600, 30}, "top-center heading");
        textHit(find("year_label"), nullptr, painted(find("frontend_selected_scenario_bg")));
        expect(find("singleplayer").rect, {wide - 260, -10, 200, 340}, "upper-right parent origin");
        expect(find("frontend_selected_bg").rect, {wide - 253, 0, 256, 200}, "country card outside nominal parent");
        textHit(find("selected_nation_label"), nullptr, painted(find("frontend_selected_bg")));
        const auto& play = find("play_button");
        const auto playArt = painted(play);
        expect(playArt, screen.play, "lower-right Play pixels");
        click(play, playArt);
        hit(playArt.x + playArt.width, playArt.y + playArt.height / 2, nullptr);

        gui::GuiListBinding binding;
        Require(interpreter.ResolveListBinding("holder", "cards", binding, layout), "nested list binding");
        expect(binding.viewport, {wide - 169, 35, 320, 64}, "row inset relative to nested fullscreen parent");
        expect(binding.scrollbar, {wide - 99, 41, 16, 70}, "offset moves only the scrollbar");
        expect(binding.clipRect, {wide - 169, 35, 142, 64}, "ancestor clip retained beyond nominal list width");
        const auto holder = interpreter.ResolveWindowLayout("holder", layout);
        const auto* background = gui::HitTestGuiWidgets(holder, wide - 172, 32);
        Require(background && background->definition->name == "cards", "nonempty list background lost its hit surface");
        const auto holderQueue = gui::BuildGuiRenderQueue(holder, {});
        gui::GuiDrawListReport backgroundReport;
        const auto patches = gui::BuildGuiDrawList(interpreter, holderQueue, draw, backgroundReport);
        Rect backgroundArt{};
        for (const auto& patch : patches)
            if (patch.texture == "console_background") backgroundArt = desktop::Unite(backgroundArt, viewport.Pixels(patch.destination));
        expect(backgroundArt, viewport.Pixels(background->rect), "list background incorrectly moved with its rows or scrollbar");
        desktop::WindowState holderState;
        Require(holderState.runtime.Bind(interpreter, "holder"), "nested window missing");
        desktop::WindowFrame holderFrame;
        holderFrame.state = &holderState;
        holderFrame.LayoutWindow(layout, viewport);
        Require(holderFrame.WheelOverList(*background, viewport.Pixel(wide - 30), viewport.Pixel(35))
            && !holderFrame.WheelOverList(*background, viewport.Pixel(wide - 30), viewport.Pixel(30)),
            "scrollable gutter must receive wheels only inside the clipped content");
        const auto rows = interpreter.InstantiateListWidgets("holder", "cards", model.size(), 0, layout);
        const auto* edge = gui::HitTestGuiWidgets(rows, wide - 28, 53);
        Require(edge && edge->listItemId == 101 && !gui::HitTestGuiWidgets(rows, wide - 27, 53),
            "row widget hit crossed its parent's visible edge");
        const int cardX = viewport.Pixel(wide - 50), cardY = viewport.Pixel(53);
        gui::GuiEventRouter router;
        router.ProcessPress(holderFrame.pixels, holderFrame.input, cardX, cardY);
        const auto clicks = router.ProcessRelease(holderFrame.pixels, holderFrame.input, cardX, cardY);
        Require(std::any_of(clicks.begin(), clicks.end(), [&](const auto& event) {
            const auto* slot = event.widget ? holderFrame.ListSource(*event.widget) : nullptr;
            return event.phase == gui::GuiActionPhase::Click && event.sourceListName == "cards"
                && event.hasItemId && event.itemId == 101 && slot && slot->dataBinding == "{cards.view}"
                && slot->dataSource == "start.bookmarks";
        }), "native row click lost the slot, resolved data source or stable identity");
        router.ProcessPress(holderFrame.pixels, holderFrame.input, cardX, cardY);
        data.Set("cards.view", "other.bookmarks");
        desktop::WindowFrame switched;
        switched.state = &holderState;
        switched.input = holderFrame.input;
        switched.LayoutWindow(layout, viewport);
        const auto released = router.ProcessRelease(switched.pixels, switched.input, cardX, cardY);
        Require(std::none_of(released.begin(), released.end(), [](const auto& event) {
            return event.phase == gui::GuiActionPhase::Click;
        }), "press was retargeted to the same ID in a different data source");
        data.Set("cards.view", "start.bookmarks");
        std::cout << "lobby geometry " << screen.width << "x" << screen.height << ": first card "
            << screen.firstCard.x << "," << screen.firstCard.y << "; Play " << playArt.x << "," << playArt.y << '\n';
    }
}

void CheckNativeTooltipGeometry()
{
    namespace desktop = dillen::desktop::detail;
    gui::GuiInterpreter interpreter;
    std::string message;
    for (const auto* file : {"core.gfx", "core.gui", "eu3dialog.gfx", "eu3dialog.gui", "topbar.gui"})
        Require(interpreter.LoadFile(std::string("Dillen-Game/presentation/interface/") + file, message), message);
    Require(interpreter.LoadSource("tooltip_binding.gui", R"(
        guiBindings = { windowBinding = { name = topbar
            widgetBinding = { name = icon_energy_small tooltipSource = topbar.energy.tooltip }
        } }
        spriteTypes = { spriteType = { name = dynamic_placeholder } }
        guiTypes = {
            windowType = { name = tooltip_owner position={ x=-280 y=25 } size={ x=260 y=180 } orientation=UPPER_RIGHT
                windowType = { name = nested position={ x=20 y=15 } size={ x=180 y=100 } clipChildren=yes
                    guiButtonType = { name = disabled position={ x=10 y=10 } size={ x=120 y=30 }
                        enabled=no tooltipSource=detail.selected tooltipDelay=150 onClick=must_not_dispatch }
                    iconType = { name = nested_icon position={ x=140 y=40 } size={ x=70 y=30 }
                        tooltipText=STATIC_KEY localizeTooltip=yes }
                }
                listboxType = { name = cards position={ x=0 y=125 } size={ x=240 y=40 }
                    dataSource=cards itemTemplate=tooltip_card }
                iconType = { name = flag spriteType=dynamic_placeholder spriteSource=dynamic.flag }
            }
            windowType = { name = tooltip_card size={ x=200 y=35 }
                guiButtonType = { name = row size={ x=180 y=35 } tooltipSource=item.help }
            }
            windowType = { name = unused_tooltip_window
                iconType = { name = not_reachable spriteType=not_a_required_resource }
            }
        }
    )", message), message);
    gui::GuiDataRegistry data;
    data.Set("detail.selected", "disabled tooltip");
    data.Set("detail.71", "stable tooltip");
    data.Set("topbar.energy.tooltip", std::string("\xC2\xA7") + "YRESOURCE\nVALUE 12.5");
    gui::GuiListModel model;
    gui::GuiListItem item;
    item.id = 71;
    item.fields["help"] = std::string("localized row 12.5");
    model.items.push_back(std::move(item));
    data.SetList("cards", std::move(model));
    const auto textureSize = [&](std::string_view name, int& width, int& height) {
        const auto path = interpreter.ResolveTexture(std::string(name), "Dillen-Game/presentation");
        if (path.empty() || !std::filesystem::is_regular_file(path)) return false;
        auto image = dillen::presentation::LoadMaskedSpriteImage(path);
        Require(bool(image), "missing native GUI texture: " + path.string());
        width = static_cast<int>(image.width); height = static_cast<int>(image.height);
        return true;
    };
    const auto find = [&](const desktop::WindowFrame& frame, std::string_view name) -> const desktop::Widget& {
        const auto found = std::find_if(frame.pixels.begin(), frame.pixels.end(), [&](const auto& widget) {
            return widget.definition->name == name;
        });
        Require(found != frame.pixels.end(), "missing tooltip fixture widget: " + std::string(name));
        return *found;
    };
    for (const auto size : {std::pair{1600, 900}, std::pair{1280, 800}, std::pair{1365, 720}})
    {
        auto layout = data.MakeLayoutContext();
        layout.textureSize = textureSize;
        layout.hasRootClientRect = true;
        layout.rootClientRect = {0, 0, 1600, 900};
        layout.localizeStaticText = true;
        layout.localizationResolver = [](std::string_view key) {
            return key == "STATIC_KEY" ? std::string("translated tooltip") : std::string{};
        };
        desktop::Viewport viewport(size.first, size.second, layout);
        desktop::WindowState owner;
        Require(owner.runtime.Bind(interpreter, "tooltip_owner"), "missing tooltip owner");
        desktop::WindowFrame frame;
        frame.state = &owner;
        frame.LayoutWindow(layout, viewport);
        const auto& disabled = find(frame, "disabled");
        const int disabledX = disabled.rect.x + disabled.rect.width / 2;
        const int disabledY = disabled.rect.y + disabled.rect.height / 2;
        Require(frame.TooltipAt(disabledX, disabledY) == &disabled && !disabled.enabled,
            "disabled tooltip lost its native nested/DPI hit rectangle");
        gui::GuiEventRouter router;
        Require(router.ProcessPress(frame.pixels, frame.input, disabledX, disabledY).empty()
            && router.ProcessRelease(frame.pixels, frame.input, disabledX, disabledY).empty(),
            "disabled tooltip enabled an action");
        Require(frame.captions.at(disabled.order).tooltip == "disabled tooltip", "disabled tooltip source was not resolved");
        const auto& icon = find(frame, "nested_icon");
        Require(frame.TooltipAt(icon.rect.x + 1, icon.rect.y + 1) == &icon,
            "clipped tooltip icon was not hoverable");
        Require(frame.TooltipAt(icon.clipRect.x + icon.clipRect.width + 1, icon.rect.y + 1) == nullptr,
            "tooltip escaped its parent clip");
        Require(frame.captions.at(icon.order).tooltip == "translated tooltip", "static tooltip did not use localization");
        const auto& row = find(frame, "row");
        Require(frame.captions.at(row.order).tooltip == "localized row 12.5", "list tooltip lost its row scope");
        Require(frame.TooltipAt(row.rect.x + 1, row.rect.y + 1) == &row, "list tooltip lost its offset");
        auto stable = disabled;
        auto indexedDefinition = *disabled.definition;
        indexedDefinition.tooltipSource = "detail.{id}";
        stable.definition = &indexedDefinition;
        stable.listItemId = 71;
        Require(desktop::TooltipTextOf(stable, layout) == "stable tooltip", "tooltip source did not resolve stable item id");
        stable.listItemId = 72;
        Require(desktop::TooltipTextOf(stable, layout).empty(), "missing tooltip source leaked a key or placeholder");

        desktop::TooltipState timer;
        const auto entered = desktop::TooltipState::Clock::time_point{};
        Require(!timer.Update("owner", &disabled, entered)
            && !timer.Update("owner", &disabled, entered + std::chrono::milliseconds(149))
            && timer.Update("owner", &disabled, entered + std::chrono::milliseconds(150)),
            "tooltip delay does not survive stationary hover frames");
        Require(!timer.Update("other", &disabled, entered + std::chrono::milliseconds(151)),
            "tooltip timer crossed window identity");
        Require(!timer.Update({}, nullptr, entered + std::chrono::milliseconds(999)) && !timer.definition,
            "hidden tooltip retained its owner");
        stable = disabled;
        stable.listName = "cards"; stable.listItemId = 71; stable.listIndex = 0;
        Require(!timer.Update("owner", &stable, entered), "new list tooltip inherited an old delay");
        stable.listIndex = 4;
        Require(timer.Update("owner", &stable, entered + std::chrono::milliseconds(150)),
            "list reorder restarted a stable item tooltip");
        stable.listItemId = 72;
        Require(!timer.Update("owner", &stable, entered + std::chrono::milliseconds(151)),
            "replacement list item inherited another tooltip delay");

        auto style = desktop::TooltipDefinitionOf(interpreter, disabled);
        Require(style.font == "Arial12" && style.rect.width == 400 && style.textBorderX == 16
            && style.textBorderY == 16 && style.spriteName == "ToolTip" && style.nineSlice.left == 16,
            "tooltip presentation diverged from core.gui/core.gfx");
        const auto rect = desktop::TooltipBounds(layout.rootClientRect, {1520, 950, 30, 20}, {0, 0, 400, 100},
            {}, layout.rootClientRect.width - 1, layout.rootClientRect.height - 1);
        const auto pixels = viewport.Pixels(rect);
        Require(pixels.x >= 0 && pixels.y >= 0 && pixels.x + pixels.width <= size.first + 1
            && pixels.y + pixels.height <= size.second + 1, "tooltip clamp applied DPI twice");
        const auto above = desktop::TooltipBounds({0, 0, 1600, 900}, {500, 300, 40, 20}, {3, 5, 400, 100}, "above", 0, 0);
        Require(above.x == 503 && above.y == 195 && above.width == 400 && above.height == 100,
            "tooltip authored placement or offset was ignored");

        desktop::WindowState dialog;
        Require(dialog.runtime.Bind(interpreter, "DefaultInfoDialog"), "native info dialog missing");
        desktop::WindowFrame modal;
        modal.state = &dialog;
        modal.LayoutWindow(layout, viewport);
        const auto& background = find(modal, "Background");
        const auto& root = find(modal, "DefaultInfoDialog");
        Require(background.rect.x == root.rect.x && background.rect.y == root.rect.y
            && background.rect.width == root.rect.width && background.rect.height == root.rect.height,
            "dialog tiled background used texture dimensions instead of its native parent size");
        Require(modal.TooltipAt(background.rect.x + 10, background.rect.y + 10) == nullptr,
            "native dialog background failed to mask a lower tooltip");
        const auto& title = find(modal, "Title");
        const auto& logical = modal.logical.at(&background - modal.pixels.data());
        Require(title.rect.width == root.rect.width && logical.rect.width == 500 && logical.rect.height == 280,
            "dialog background/text coordinates diverged");
        gui::GuiDrawListContext draw;
        draw.textureSize = textureSize;
        draw.spriteEffect = [](const auto&, auto, auto&) { return true; };
        gui::GuiDrawListReport report;
        const auto quads = gui::BuildGuiDrawList(interpreter, {{gui::GuiRenderCommandType::Button, &logical}}, draw, report);
        desktop::Rect painted{};
        for (const auto& quad : quads) painted = desktop::Unite(painted, quad.destination);
        Require(!report.unresolvedTexture && quads.size() == 9 && painted.x == logical.rect.x
            && painted.y == logical.rect.y && painted.width == 500 && painted.height == 280,
            "native dialog background lost its nine-slice paint bounds");
    }
    const auto dependencies = desktop::StaticGuiDefinitions(interpreter, {"tooltip_owner", "topbar"});
    const auto includes = [&](std::string_view name) {
        return std::any_of(dependencies.begin(), dependencies.end(), [&](const auto* definition) { return definition->name == name; });
    };
    Require(includes("tooltip_owner") && includes("nested") && includes("tooltip_card") && includes("row")
        && includes("ToolTip") && !includes("not_reachable"), "GUI preload escaped its declared dependency closure");
    const auto flag = std::find_if(dependencies.begin(), dependencies.end(), [](const auto* definition) { return definition->name == "flag"; });
    Require(flag != dependencies.end() && !desktop::HasStaticSprite(interpreter, **flag),
        "dynamic empty sprite placeholder became a static preload failure");
    const auto energy = std::find_if(dependencies.begin(), dependencies.end(), [](const auto* definition) { return definition->name == "icon_energy_small"; });
    Require(energy != dependencies.end(), "native topbar tooltip target missing");
    desktop::Widget target;
    target.definition = *energy;
    Require(desktop::TooltipTextOf(target, data.MakeLayoutContext()) == data.ResolveText("topbar.energy.tooltip"),
        "bound native tooltip was translated twice or lost its formatting/parameters");
}

void CheckMaskedSpriteComposition()
{
    namespace graphics = dillen::presentation;
    const std::filesystem::path root = "Dillen-Game/presentation";
    std::string message;
    graphics::MaskedSpriteOptions options;
    Require(graphics::LoadMaskedSpriteEffect(root / "gfx/FX/maskedflag.fx", options.effect, message), message);
    Require(static_cast<bool>(options.effect) && !options.effect.GreyDown(), "native masked FX was not validated");
    graphics::MaskedSpriteEffect greyEffect;
    Require(graphics::LoadMaskedSpriteEffect(root / "gfx/FX/maskedflag_greydown.fx", greyEffect, message), message);
    Require(greyEffect.GreyDown(), "greydown masked FX lost its distinct state semantics");
    std::ifstream input(root / "gfx/FX/maskedflag.fx", std::ios::binary);
    Require(static_cast<bool>(input), "native masked FX source missing");
    const std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    std::string unixSource;
    for (std::size_t index = 0; index < bytes.size(); ++index)
        if (bytes[index] != '\r' || index + 1 == bytes.size() || bytes[index + 1] != '\n')
            unixSource.push_back(bytes[index]);
    std::string windowsSource;
    for (const auto character : unixSource)
    {
        if (character == '\n') windowsSource.push_back('\r');
        windowsSource.push_back(character);
    }
    graphics::MaskedSpriteEffect compiled;
    Require(graphics::CompileMaskedSpriteEffect(unixSource, compiled, message)
        && compiled.digest == options.effect.digest, "LF masked FX changed validated semantics");
    Require(graphics::CompileMaskedSpriteEffect(windowsSource, compiled, message)
        && compiled.digest == options.effect.digest, "CRLF masked FX changed validated semantics");
    const auto assignment = unixSource.find("OutColor.a = MaskColor.a;");
    Require(assignment != std::string::npos, "native masked FX alpha assignment missing");
    unixSource.replace(assignment, std::string("OutColor.a = MaskColor.a;").size(), "OutColor.a = 1.0;");
    Require(!graphics::CompileMaskedSpriteEffect(unixSource, compiled, message) && !compiled
        && message.find("gui.masked_effect_unsupported") != std::string::npos,
        "altered masked FX was accepted or retained a previously valid effect");

    const auto solid = [](std::uint32_t width, std::uint32_t height, std::array<std::uint8_t, 4> colour) {
        graphics::MaskedSpriteImage image;
        image.width = width; image.height = height;
        image.rgba.resize(static_cast<std::size_t>(width) * height * 4);
        for (std::size_t offset = 0; offset < image.rgba.size(); offset += 4)
            std::copy(colour.begin(), colour.end(), image.rgba.begin() + offset);
        return image;
    };
    const auto pixel = [](const graphics::MaskedSpriteImage& image, std::uint32_t column, std::uint32_t row) {
        const auto offset = (static_cast<std::size_t>(row) * image.width + column) * 4;
        return std::array<std::uint8_t, 4>{image.rgba.at(offset), image.rgba.at(offset + 1),
            image.rgba.at(offset + 2), image.rgba.at(offset + 3)};
    };
    auto frame = solid(1, 1, {0, 0, 0, 0});
    const auto mask = solid(1, 1, {11, 22, 33, 128});
    const auto source = solid(1, 1, {180, 60, 30, 0});
    const auto cutout = graphics::ComposeMaskedSprite(frame, mask, source, options);
    Require(cutout && pixel(cutout, 0, 0) == std::array<std::uint8_t, 4>{180, 60, 30, 128},
        "masked sprite must use source RGB and mask alpha, ignoring source alpha and mask RGB");
    frame = solid(1, 1, {10, 200, 240, 128});
    const auto layered = graphics::ComposeMaskedSprite(frame, mask, source, options);
    Require(layered && pixel(layered, 0, 0) == std::array<std::uint8_t, 4>{67, 153, 170, 192},
        "frame must alpha-composite over the masked flag, not under it or replace its alpha");
    frame = solid(1, 1, {10, 200, 240, 255});
    auto stateOptions = options;
    stateOptions.state = gui::GuiVisualState::Over;
    const auto framedHover = graphics::ComposeMaskedSprite(frame, mask, source, stateOptions);
    Require(framedHover && framedHover.rgba == frame.rgba, "flag hover recoloured the opaque frame");
    stateOptions.effect = greyEffect;
    stateOptions.state = gui::GuiVisualState::Down;
    const auto grey = graphics::ComposeMaskedSprite(solid(1, 1, {0, 0, 0, 0}), mask, source, stateOptions);
    Require(grey && grey.rgba[0] == grey.rgba[1] && grey.rgba[1] == grey.rgba[2] && grey.rgba[3] == 128,
        "greydown state did not preserve the mask alpha while grayscaling the flag");

    const auto centered = graphics::ComposeMaskedSprite(solid(4, 4, {0, 0, 0, 0}),
        solid(2, 2, {255, 255, 255, 255}), source, options);
    Require(centered && centered.width == 4 && centered.height == 4 && centered.offsetX == 0 && centered.offsetY == 0,
        "smaller mask changed frame dimensions or layout origin");
    for (std::uint32_t row = 0; row < 4; ++row)
        for (std::uint32_t column = 0; column < 4; ++column)
            Require(pixel(centered, column, row) == (column >= 1 && column <= 2 && row >= 1 && row <= 2
                ? std::array<std::uint8_t, 4>{180, 60, 30, 255} : std::array<std::uint8_t, 4>{0, 0, 0, 0}),
                "smaller mask was stretched or not centered inside the frame");
    const auto expanded = graphics::ComposeMaskedSprite(solid(2, 2, {0, 200, 0, 255}),
        solid(4, 4, {255, 255, 255, 255}), source, options);
    Require(expanded && expanded.width == 4 && expanded.height == 4 && expanded.offsetX == -1 && expanded.offsetY == -1,
        "larger mask was cropped or its frame-relative offset was lost");
    for (std::uint32_t row = 0; row < 4; ++row)
        for (std::uint32_t column = 0; column < 4; ++column)
            Require(pixel(expanded, column, row) == (column >= 1 && column <= 2 && row >= 1 && row <= 2
                ? std::array<std::uint8_t, 4>{0, 200, 0, 255} : std::array<std::uint8_t, 4>{180, 60, 30, 255}),
                "smaller frame was stretched instead of centered over the larger mask");

    auto asymmetric = solid(3, 2, {0, 0, 0, 0});
    for (std::size_t index = 0; index < 6; ++index) asymmetric.rgba[index * 4] = static_cast<std::uint8_t>((index + 1) * 10);
    auto markedFrame = solid(3, 2, {0, 0, 0, 0});
    markedFrame.rgba[2] = 255; markedFrame.rgba[3] = 255;
    auto rotatedOptions = options;
    rotatedOptions.rotationRadians = -1.5708;
    const auto rotated = graphics::ComposeMaskedSprite(markedFrame, solid(3, 2, {0, 0, 0, 255}), asymmetric, rotatedOptions);
    Require(rotated && rotated.width == 2 && rotated.height == 3 && rotated.offsetX == 0.5 && rotated.offsetY == -0.5
        && rotated.rgba == std::vector<std::uint8_t>{40, 0, 0, 255, 0, 0, 255, 255,
            50, 0, 0, 255, 20, 0, 0, 255, 60, 0, 0, 255, 30, 0, 0, 255},
        "native -1.5708 radians must turn clockwise after Y-up projection, including the frame");
    rotatedOptions.rotationRadians = 1.5708;
    const auto counterclockwise = graphics::ComposeMaskedSprite(markedFrame, solid(3, 2, {0, 0, 0, 255}), asymmetric, rotatedOptions);
    Require(counterclockwise && counterclockwise.width == 2 && counterclockwise.height == 3
        && counterclockwise.rgba == std::vector<std::uint8_t>{30, 0, 0, 255, 60, 0, 0, 255,
            20, 0, 0, 255, 50, 0, 0, 255, 0, 0, 255, 255, 40, 0, 0, 255},
        "native positive quarter turn used screen-space instead of Y-up rotation");
    for (const double angle : {-1.5708, 1.5708, 3.141592653589793})
    {
        rotatedOptions.rotationRadians = angle;
        const auto unsupportedGeometry = graphics::ComposeMaskedSprite(markedFrame, mask, source, rotatedOptions);
        Require(!unsupportedGeometry && unsupportedGeometry.rgba.empty()
            && unsupportedGeometry.message == "gui.masked_rotation_unsupported: nonzero rotation requires equal frame and mask dimensions",
            "unequal frame/mask rotation guessed an unsupported shared pivot");
    }
    const auto missing = graphics::ComposeMaskedSprite(frame, mask, {}, options);
    Require(!missing && missing.rgba.empty() && missing.message.find("gui.masked_source_invalid") != std::string::npos,
        "missing explicit flag source drew a frame-only substitute");
    auto limited = options;
    limited.maxOutputPixels = 5;
    const auto overBudget = graphics::ComposeMaskedSprite(markedFrame, mask, source, limited);
    Require(!overBudget && overBudget.rgba.empty() && overBudget.message == "gui.masked_image_budget_exceeded",
        "masked sprite ignored its output pixel budget");
    auto unvalidated = options;
    unvalidated.effect = {};
    Require(!graphics::ComposeMaskedSprite(frame, mask, source, unvalidated), "masked sprite accepted an unvalidated shader");
    rotatedOptions.rotationRadians = 0.3;
    const auto unsupportedRotation = graphics::ComposeMaskedSprite(frame, mask, source, rotatedOptions);
    Require(!unsupportedRotation && unsupportedRotation.message.find("gui.masked_rotation_unsupported") != std::string::npos,
        "unsupported native rotation was silently rounded to a quarter turn");

    gui::GuiInterpreter interpreter;
    Require(interpreter.LoadFile(root / "interface/core.gfx", message), message);
    const auto nativeSource = graphics::LoadMaskedSpriteImage(interpreter.ResolveAssetPath("gfx/flags/CHI.tga", root));
    Require(static_cast<bool>(nativeSource), nativeSource.message);
    for (const auto* name : {"GFX_thinshield", "GFX_largeshield", "GFX_minishield"})
    {
        const auto* sprite = interpreter.FindSprite(name);
        Require(sprite && !sprite->maskFile.empty(), std::string("native masked sprite missing: ") + name);
        const auto nativeFrame = graphics::LoadMaskedSpriteImage(interpreter.ResolveTexture(name, root));
        const auto nativeMask = graphics::LoadMaskedSpriteImage(interpreter.ResolveAssetPath(sprite->maskFile, root));
        Require(static_cast<bool>(nativeFrame), nativeFrame.message);
        Require(static_cast<bool>(nativeMask), nativeMask.message);
        const bool thin = std::string_view(name) == "GFX_thinshield";
        const bool mini = std::string_view(name) == "GFX_minishield";
        Require(nativeFrame.width == (thin ? 66u : mini ? 32u : 128u) && nativeFrame.height == (thin ? 51u : mini ? 32u : 128u)
            && nativeMask.width == (thin ? 66u : mini ? 40u : 64u) && nativeMask.height == (thin ? 51u : mini ? 26u : 64u),
            std::string("native decoded frame/mask dimensions changed: ") + name);
        graphics::MaskedSpriteOptions nativeOptions;
        Require(graphics::LoadMaskedSpriteEffect(interpreter.ResolveAssetPath(sprite->effectFile, root), nativeOptions.effect, message), message);
        const auto composed = graphics::ComposeMaskedSprite(nativeFrame, nativeMask, nativeSource, nativeOptions);
        Require(composed && composed.width == std::max(nativeFrame.width, nativeMask.width)
            && composed.height == std::max(nativeFrame.height, nativeMask.height)
            && composed.offsetX == (mini ? -4.0 : 0.0) && composed.offsetY == 0.0,
            std::string("native decoded sprite failed composition: ") + name);
        nativeOptions.rotationRadians = -1.5708;
        const auto turned = graphics::ComposeMaskedSprite(nativeFrame, nativeMask, nativeSource, nativeOptions);
        if (!thin)
        {
            Require(!turned && turned.rgba.empty()
                && turned.message == "gui.masked_rotation_unsupported: nonzero rotation requires equal frame and mask dimensions",
                std::string("native unequal frame/mask rotation was silently accepted: ") + name);
            continue;
        }
        Require(turned && turned.width == composed.height && turned.height == composed.width
            && turned.offsetX == (static_cast<double>(nativeFrame.width) - turned.width) * 0.5
            && turned.offsetY == (static_cast<double>(nativeFrame.height) - turned.height) * 0.5,
            std::string("native decoded sprite lost rotated layout offsets: ") + name);
        for (std::uint32_t row = 0; row < composed.height; ++row)
            for (std::uint32_t column = 0; column < composed.width; ++column)
                Require(pixel(composed, column, row) == pixel(turned, composed.height - 1 - row, column),
                    std::string("native decoded flag/frame did not rotate clockwise after Y-up projection: ") + name);
    }
}

void CheckWidgetBindingPaths()
{
    gui::GuiInterpreter interpreter;
    std::string message;
    Require(interpreter.LoadSource("binding_paths.gui", R"(
        guiTypes = { windowType = { name = root size = { x = 600 y = 400 }
            textBoxType = { name = unique text = original }
            windowType = { name = primary position = { x = 10 y = 20 }
                guiButtonType = { name = exit position = { x = 3 y = 4 } size = { x = 50 y = 25 } }
            }
            windowType = { name = secondary guiButtonType = { name = exit } }
            windowType = { name = duplicate_parent guiButtonType = { name = exit } }
            windowType = { name = duplicate_parent guiButtonType = { name = other } }
            windowType = { name = duplicate_leaf
                guiButtonType = { name = exit } guiButtonType = { name = exit }
            }
        } }
    )", message), message);
    const auto originalWindowCount = interpreter.Windows().size();
    Require(interpreter.LoadSource("valid_binding_paths.gui", R"(
        guiBindings = { windowBinding = { name = root
            widgetBinding = { name = unique textSource = title tooltipSource = title.details }
            widgetBinding = { name = exit path = primary/exit onClick = chosen }
        } }
    )", message), message);
    const auto* root = interpreter.FindWindow("root");
    Require(root && root->children.size() == 6 && interpreter.Windows().size() == originalWindowCount,
        "path binding changed the native tree or registered extra windows");
    Require(root->children[0].textSource == "title" && root->children[0].tooltipSource == "title.details"
        && root->children[1].children[0].actions.onClick == "chosen"
        && root->children[2].children[0].actions.onClick.empty()
        && interpreter.FindWindow("primary")->children[0].actions.onClick.empty(),
        "path binding did not target only the original root subtree");
    Require(root->children[1].rect.x == 10 && root->children[1].rect.y == 20
        && root->children[1].children[0].rect.x == 3 && root->children[1].children[0].rect.y == 4
        && root->children[1].children[0].rect.width == 50 && root->children[1].children[0].rect.height == 25,
        "path binding changed original parent or child geometry");
    for (const auto* invalid : {
        "name = exit onClick = changed",
        "name = absent onClick = changed",
        "name = exit path = exit onClick = changed",
        "name = exit path = primary/absent onClick = changed",
        "name = wrong path = primary/exit onClick = changed",
        "path = primary/exit onClick = changed",
        "name = exit path = duplicate_parent/exit onClick = changed",
        "name = exit path = duplicate_leaf/exit onClick = changed",
        "name = exit path = PRIMARY/exit onClick = changed",
        "name = exit path = \"\" onClick = changed",
        "name = exit path = /primary/exit onClick = changed",
        "name = exit path = primary/exit/ onClick = changed",
        "name = exit path = primary//exit onClick = changed",
        "name = exit path = ./primary/exit onClick = changed",
        "name = exit path = primary/../primary/exit onClick = changed",
        "name = exit path = { primary/exit } onClick = changed",
        "name = exit path = primary/exit path = secondary/exit onClick = changed",
        "name = exit path = primary/exit position = { x = 99 y = 99 }"})
    {
        const std::string source = std::string(R"(guiBindings = {
            windowBinding = { name = root visibleWhen = changed
                widgetBinding = { name = unique textSource = changed }
                widgetBinding = { name = exit path = primary/exit onClick = changed }
            }
            windowBinding = { name = root widgetBinding = { )") + invalid + " } } }";
        Require(!interpreter.LoadSource("invalid_binding_path.gui", source, message) && !message.empty(),
            std::string("invalid or ambiguous path binding accepted: ") + invalid);
        Require(interpreter.FindWindow("root") == root && root->visibleWhen.empty()
            && root->children[0].textSource == "title" && root->children[1].children[0].actions.onClick == "chosen"
            && root->children[2].children[0].actions.onClick.empty()
            && interpreter.Windows().size() == originalWindowCount,
            "failed path binding partially committed this or an earlier window binding");
    }
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/temp_frontend.gui", message), message);
    Require(interpreter.LoadSource("native_root_path.gui", R"(
        guiBindings = { windowBinding = { name = country_selection_panel
            widgetBinding = { name = exit_button path = mainmenu_panel/exit_button onClick = native.quit }
        } }
    )", message), message);
    const auto* nativeRoot = interpreter.FindWindow("country_selection_panel");
    const auto nativeMenu = std::find_if(nativeRoot->children.begin(), nativeRoot->children.end(),
        [](const auto& child) { return child.name == "mainmenu_panel"; });
    Require(nativeMenu != nativeRoot->children.end(), "native main menu subtree is missing");
    const auto nativeExit = std::find_if(nativeMenu->children.begin(), nativeMenu->children.end(),
        [](const auto& child) { return child.name == "exit_button"; });
    Require(nativeExit != nativeMenu->children.end() && nativeExit->actions.onClick == "native.quit",
        "path binding missed the actual native main menu exit button");
}

void CheckExternalListTemplate()
{
    gui::GuiInterpreter interpreter;
    std::string message;
    Require(interpreter.LoadSource("board.gui", R"(
        guiTypes = {
            windowType = { name = board size = { x = 200 y = 100 }
                listboxType = { name = tray position = { x = 25 y = 30 } size = { x = 110 y = 42 } spacing = 2 }
            }
            windowType = { name = card position = { x = 7 y = 9 } size = { x = 100 y = 20 }
                textBoxType = { name = caption position = { x = 2 y = 3 } size = { x = 60 y = 8 } }
                textBoxType = { name = detail position = { x = 2 y = 11 } size = { x = 60 y = 8 } }
                guiButtonType = { name = pick position = { x = 72 y = 2 } size = { x = 20 y = 14 } }
            }
        }
    )", message), message);
    for (const auto* spelling : {"template", "itemTemplate"})
        Require(interpreter.LoadSource("slot.gui", std::string(R"(
            guiBindings = { windowBinding = { name = board widgetBinding = { name = tray dataSource = feed )")
            + spelling + " = card } } }", message), message);
    Require(interpreter.LoadSource("card_bindings.gui", R"(
        guiBindings = { windowBinding = { name = card visibleWhen = item.visible
            widgetBinding = { name = caption textSource = item.text }
            widgetBinding = { name = detail textSource = item.description }
            widgetBinding = { name = pick tooltipSource = item.description onClick = choose enabledWhen = "screen.ready && item.enabled" }
        } }
    )", message), message);
    gui::GuiWindowRuntime board;
    Require(board.Bind(interpreter, "board") && interpreter.Windows().size() == 2 && board.Definition()->children.size() == 1,
        "linking a row added a second slot, resource or window");
    const auto* card = interpreter.FindWindow("card");
    gui::GuiDataRegistry data;
    gui::GuiListModel model;
    const auto add = [&](std::uint64_t id, const char* text, bool visible, bool enabled) {
        gui::GuiListItem item;
        item.id = id; item.text = text;
        item.fields["visible"] = visible; item.fields["enabled"] = enabled;
        item.fields["description"] = item.text + " details";
        model.items.push_back(std::move(item));
    };
    add(45, "Hidden", false, true); add(73, "First", true, true);
    add(18, "Second", true, false); add(90, "Third", true, true);
    data.SetList("feed", model);
    data.Set("screen.ready", true);
    data.Set("item.visible", false); data.Set("item.enabled", true); data.Set("item.description", "ambient");
    const auto context = data.MakeLayoutContext();
    gui::GuiListBinding binding;
    Require(board.ResolveListBinding("tray", binding, context) && binding.valid && binding.templateName == "card"
        && binding.viewport.x == 25 && binding.viewport.y == 30 && binding.viewport.width == 110 && binding.viewport.height == 42
        && binding.item.width == 100 && binding.item.height == 20 && binding.spacing == 2,
        "existing list slot did not resolve the external geometry independently of item visibility");
    const auto layout = board.BuildListRuntimeLayout("tray", model, {}, {}, context);
    Require(layout.items.size() == 3 && layout.items[0].definition == card && layout.items[0].itemId == 73
        && layout.items[0].itemIndex == 1 && layout.items[0].rect.y == 30 && layout.items[0].enabled
        && layout.items[1].itemId == 18 && layout.items[1].rect.y == 52 && !layout.items[1].enabled,
        "geometry, identity or eligibility escaped the filtered row sequence");
    const auto text = board.BuildListTextCommands("tray", context);
    const auto hasText = [&](const char* name, const char* value, std::uint64_t id, int index, int top) {
        return std::any_of(text.begin(), text.end(), [&](const auto& command) {
            return command.definition && command.definition->name == name && command.text == value && command.listItemId == id
                && command.listIndex == index && command.listName == "tray" && command.rect.y == top && command.hasClipRect;
        });
    };
    Require(text.size() == 6 && hasText("caption", "First", 73, 1, 33) && hasText("detail", "Second details", 18, 2, 63)
        && std::none_of(text.begin(), text.end(), [](const auto& command) { return command.listItemId == 45; }),
        "external text commands used a global field, hidden row or wrong placement");
    const auto widgets = board.InstantiateListWidgets("tray", model.size(), 0, context);
    const auto pick = [&](const auto& rows, std::uint64_t id) {
        return std::find_if(rows.begin(), rows.end(), [&](const auto& widget) {
            return widget.definition == &card->children.back() && widget.listItemId == id;
        });
    };
    const auto first = pick(widgets, 73), second = pick(widgets, 18);
    Require(first != widgets.end() && second != widgets.end() && pick(widgets, 45) == widgets.end()
        && first->visible && first->enabled && second->visible && !second->enabled && first->rect.x == 97
        && first->definition->tooltipSource == "item.description" && first->clipRect.height == 42,
        "original child controls were not resolved with the current row's identity, clip and state");
    gui::GuiEventRouter router;
    gui::GuiRuntimeInputState input;
    const auto click = [&](const auto& button) {
        router.ProcessPress(widgets, input, button.rect.x + 1, button.rect.y + 1);
        return router.ProcessRelease(widgets, input, button.rect.x + 1, button.rect.y + 1);
    };
    const auto selected = click(*first), disabled = click(*second);
    Require(std::any_of(selected.begin(), selected.end(), [](const auto& event) {
        return event.phase == gui::GuiActionPhase::Click && event.action == "choose" && event.hasItemId && event.itemId == 73
            && event.sourceWidgetName == "pick" && event.sourceListName == "tray" && event.sourceListIndex == 1;
    }) && std::none_of(disabled.begin(), disabled.end(), [](const auto& event) { return event.action == "choose"; }),
        "external list click lost its source item or accepted a disabled row");
    const auto scrolled = board.InstantiateListWidgets("tray", model.size(), layout.maximumScroll, context);
    const auto last = pick(scrolled, 90);
    Require(last != scrolled.end() && last->rect.y == 54 && last->listIndex == 3, "scrolling changed item identity or ignored the slot");
    for (const auto* invalid : {"name = tray template = missing", "name = tray template = board",
            "name = board template = card", "name = tray template = card itemTemplate = card"})
        Require(!interpreter.LoadSource("bad_slot.gui", std::string("guiBindings = { windowBinding = { name = board widgetBinding = { ")
            + invalid + " } } }", message) && board.Definition()->children.front().templateName == "card",
            "invalid template link replaced a working slot binding");
}

void CheckWrappedListRows()
{
    gui::GuiInterpreter interpreter;
    std::string message;
    Require(interpreter.LoadSource("wrapped.gui", R"(
        guiTypes = {
            windowType = { name = board size = { x = 220 y = 110 }
                listboxType = { name = lines position = { x = 20 y = 15 } size = { x = 170 y = 42 } spacing = 2 }
            }
            windowType = { name = line size = { x = 128 y = 16 }
                instantTextBoxType = { name = caption position = { x = -20 y = 0 } font = body maxWidth = 180 maxHeight = 16 }
            }
        }
        guiBindings = {
            windowBinding = { name = board widgetBinding = { name = lines dataSource = feed itemTemplate = line wrap = yes clipHorizontal = no } }
            windowBinding = { name = line widgetBinding = { name = caption textSource = "status.{id}" wrap = yes } }
        }
    )", message), message);
    gui::GuiDataRegistry data;
    gui::GuiListModel model;
    model.items.resize(2);
    model.items[0].id = 41;
    model.items[1].id = 27;
    data.SetList("feed", model);
    data.Set("status.41", "long");
    data.Set("status.27", "short");
    auto context = data.MakeLayoutContext();
    context.measureText = [](const gui::GuiTextCommand& text) {
        Require(text.wrap && text.rect.width == 180 && text.font == "body", "row measured without native text geometry");
        return gui::GuiTextExtent{text.text == "long" ? 45 : 15, 15};
    };
    gui::GuiWindowRuntime board;
    Require(board.Bind(interpreter, "board"), "missing wrapping board");
    gui::GuiListRuntimeState scroll;
    scroll.scrollOffset = 100;
    const auto layout = board.BuildListRuntimeLayout("lines", model, scroll, {}, context);
    Require(layout.items.size() == 2 && layout.items.front().rect.height == 45 && layout.items.back().rect.y == 62
        && layout.contentHeight == 63 && layout.scrollOffset == 21, "wrapped list overlapped or hid its final line");
    const auto widgets = board.InstantiateListWidgets("lines", model.size(), layout.scrollOffset, context);
    Require(std::any_of(widgets.begin(), widgets.end(), [](const auto& widget) {
        return widget.listItemId == 41 && widget.definition->name == "caption" && widget.rect.height == 45;
    }), "wrapped text lost its expanded hit rectangle");
    data.Set("status.41", "short");
    const auto compact = board.BuildListRuntimeLayout("lines", model, scroll, {}, context);
    Require(compact.items.back().rect.y == 33 && !compact.maximumScroll && !compact.scrollOffset,
        "short replacements kept a stale wrapped height");
}

void CheckNativeWholeRows()
{
    namespace desktop = dillen::desktop::detail;
    const std::filesystem::path root = "Dillen-Game/presentation";
    gui::GuiInterpreter interpreter;
    std::string message;
    for (const auto* file : {"core.gfx", "core.gui", "country_diplomacy.gfx", "country_diplomacy.gui",
            "country_politics.gfx", "country_politics.gui"})
        Require(interpreter.LoadFile(root / "interface" / file, message), message);
    Require(interpreter.LoadSource("framed_rows.gui", R"(
        guiTypes = {
            windowType = { name = framed_rows size = { x=400 y=100 } clipChildren=yes
                listboxType = { name = offset_rows position = { x=10 y=2 } size = { x=300 y=45 }
                    spacing=3 borderSize={ x=4 y=12 } offset={ x=-7 y=9 } scrollbartype=standardlistbox_slider }
            }
        }
    )", message), message);
    Require(interpreter.LoadSource("whole_rows.gui", R"(
        guiBindings = {
            windowBinding = { name = framed_rows
                widgetBinding = { name = offset_rows itemTemplate = current_law_entry dataSource = feed wholeRows = yes }
            }
            windowBinding = { name = country_diplomacy
                widgetBinding = { name = decisions_listbox template = diplomatic_decision_entry dataSource = feed wholeRows = yes }
            }
            windowBinding = { name = country_politics
                widgetBinding = { name = laws_listbox itemTemplate = current_law_entry dataSource = feed wholeRows = yes }
            }
            windowBinding = { name = diplomatic_decision_entry
                widgetBinding = { name = name textSource = item.text }
                widgetBinding = { name = select_button onClick = choose }
            }
            windowBinding = { name = current_law_entry
                widgetBinding = { name = category textSource = item.text }
                widgetBinding = { name = select_button onClick = choose }
            }
        }
    )", message), message);
    gui::GuiListModel model;
    for (std::uint64_t id = 100; id <= 110; ++id) model.items.push_back({id, "row", {}});
    model.items.front().fields["visible"] = false;
    gui::GuiDataRegistry data;
    data.SetList("feed", model);
    auto context = data.MakeLayoutContext();
    std::map<std::string, std::pair<int, int>> dimensions;
    for (const auto* sprite : {"GFX_button_diplo_decision", "GFX_info_diplo_decision", "GFX_law_button"})
    {
        const auto image = dillen::presentation::LoadDds(interpreter.ResolveTexture(sprite, root).string());
        Require(static_cast<bool>(image), std::string("missing native list sprite: ") + sprite);
        dimensions[sprite] = {static_cast<int>(image.width), static_cast<int>(image.height)};
    }
    context.textureSize = [&](std::string_view sprite, int& width, int& height) {
        const auto found = dimensions.find(std::string(sprite));
        if (found == dimensions.end()) return false;
        width = found->second.first;
        height = found->second.second;
        return true;
    };
    desktop::Viewport viewport(1600, 900, context);
    gui::GuiListBinding offset;
    Require(interpreter.ResolveListBinding("framed_rows", "offset_rows", offset, context)
            && offset.viewport.x == 14 && offset.viewport.y == 6 && offset.rowStep == 20
            && offset.scrollbar.x == 303 && offset.scrollbar.y == 11,
        "list offset moved the rows or borderSize.y replaced the first inset");
    const auto clipped = interpreter.InstantiateListWidgets("framed_rows", "offset_rows", model.size(), 0, context);
    Require(std::any_of(clipped.begin(), clipped.end(), [](const auto& widget) {
        return widget.definition->name == "select_button" && widget.listItemId == 101 && widget.rect.y == -5
            && widget.hasClipRect && widget.clipRect.y == 0 && desktop::Bounds(widget).height == 15;
    }), "whole rows lost ancestor clipping or were cut at the list inset");
    for (const bool decisions : {true, false})
    {
        const auto* name = decisions ? "decisions_listbox" : "laws_listbox";
        const int capacity = decisions ? 6 : 8;
        desktop::WindowState state;
        Require(state.runtime.Bind(interpreter, decisions ? "country_diplomacy" : "country_politics"), "missing list owner");
        gui::GuiListBinding binding;
        Require(state.runtime.ResolveListBinding(name, binding, context) && binding.wholeRows
                && binding.rowStep == 20 && binding.viewport.x == binding.clipRect.x + 10
                && binding.viewport.y == binding.clipRect.y + 10, "border inset was used as a clipping edge or row gap");
        gui::GuiListRuntimeState scroll;
        scroll.scrollOffset = 1000;
        const auto last = state.runtime.BuildListRuntimeLayout(name, model, scroll, {}, context);
        Require(last.maximumScroll == (10 - capacity) * 20 && last.scrollOffset == last.maximumScroll
                && std::count_if(last.items.begin(), last.items.end(), [](const auto& entry) { return entry.visible; }) == capacity
                && last.items.back().visible && last.items.back().itemId == 110,
            "whole-row paging counted hidden entries, clipped the last row or used spacing");
        const auto page = state.runtime.InstantiateListWidgets(name, model.size(), 29, context);
        const auto button = std::find_if(page.begin(), page.end(), [](const auto& widget) {
            return widget.definition->name == "select_button";
        });
        Require(button != page.end() && button->listItemId == 102 && button->listIndex == 2
                && button->rect.y == binding.clipRect.y - 1 && !button->hasClipRect,
            "scrolling failed to align a whole row or clipped its negative button offset");
        desktop::WindowFrame frame;
        frame.state = &state;
        frame.LayoutWindow(context, viewport);
        const auto first = [&](std::string_view control) -> const desktop::Widget& {
            const auto found = std::find_if(frame.pixels.begin(), frame.pixels.end(), [&](const auto& widget) {
                return widget.listName == name && widget.listItemId == 101 && widget.definition->name == control;
            });
            Require(found != frame.pixels.end(), "missing first whole-row control: " + std::string(control));
            Require(desktop::Bounds(*found).height == found->rect.height, "first row control was clipped at its origin");
            return *found;
        };
        const auto& caption = first(decisions ? "name" : "category");
        Require(caption.rect.y == binding.viewport.y - (decisions ? 5 : 7)
                && caption.rect.x == binding.viewport.x - (decisions ? 0 : 3),
            "negative text offsets were rebased");
        if (decisions) Require(first("info_icon").rect.height == 24, "decision icon was cropped");
        const auto& pick = first("select_button");
        Require(pick.rect.height == (decisions ? 24 : 20) && pick.rect.y == binding.clipRect.y - 1
                && desktop::Contains(pick, pick.rect.x + 1, pick.rect.y), "upper button pixels were not hittable");
    }
}

void CheckSpriteSizingPolicies()
{
    gui::GuiInterpreter interpreter;
    std::string message;
    for (const auto* file : {"core.gfx", "eu3dialog.gfx", "province_interface.gfx"})
        Require(interpreter.LoadFile(std::string("Dillen-Game/presentation/interface/") + file, message), message);
    Require(interpreter.LoadSource("sprite_sizing.gui", R"(
        guiTypes = { windowType = { name = sizing size = { x = 500 y = 400 }
            iconType = { name = default_slot spriteType = GFX_event_no_image
                spriteSource = image spriteValuePrefix = GFX_provinceview_ }
            iconType = { name = declared_slot spriteType = GFX_event_no_image spriteSizing = declared
                spriteSource = image spriteValuePrefix = GFX_provinceview_ }
            iconType = { name = selected_slot spriteType = GFX_event_no_image spriteSizing = selected
                spriteSource = image spriteValuePrefix = GFX_provinceview_ }
            iconType = { name = source_only spriteSource = image spriteValuePrefix = GFX_provinceview_ }
            iconType = { name = authored_slot spriteType = GFX_event_no_image spriteSizing = selected
                spriteSource = image spriteValuePrefix = GFX_provinceview_ size = { x = 80 y = 40 } }
        } }
    )", message), message);
    gui::GuiLayoutContext context;
    std::string selected = "industry";
    int reads = 0;
    context.textResolver = [&](std::string_view source) {
        Require(source == "image", "sprite sizing changed the declared source");
        ++reads;
        return selected;
    };
    context.textureSize = [&](std::string_view name, int& width, int& height) {
        const auto image = dillen::presentation::LoadDds(
            interpreter.ResolveTexture(std::string(name), "Dillen-Game/presentation").string());
        Require(static_cast<bool>(image), image.message);
        width = static_cast<int>(image.width);
        height = static_cast<int>(image.height);
        return true;
    };
    const auto verify = [&](bool hasSelection) {
        reads = 0;
        const auto widgets = interpreter.ResolveWindowLayout("sizing", context);
        Require(reads == 5 && widgets.size() == 6, "sizing policy resolved dynamic sources more than once");
        for (const auto& widget : widgets)
        {
            const auto& definition = *widget.definition;
            if (definition.type == gui::WidgetType::Window) continue;
            int width = 224, height = 342;
            if (definition.name == "authored_slot") { width = 80; height = 40; }
            else if (hasSelection && (definition.name == "selected_slot" || definition.name == "source_only"))
            { width = 36; height = 24; }
            else if (!hasSelection && definition.name == "source_only") { width = 0; height = 0; }
            Require(widget.rect.width == width && widget.rect.height == height,
                "wrong intrinsic sizing policy for " + definition.name);
            Require(widget.spriteName == (hasSelection ? "GFX_provinceview_industry" : ""),
                "sizing policy changed selected sprite rendering or empty-source fallback");
        }
    };
    verify(true);
    for (const auto* invalid : {"unknown", "\"\"", "{ selected }"})
    {
        const auto source = std::string(R"(guiBindings = { windowBinding = { name = sizing
            widgetBinding = { name = default_slot spriteSizing = selected }
            widgetBinding = { name = declared_slot spriteSizing = )") + invalid + " } } }";
        Require(!interpreter.LoadSource("invalid_sprite_sizing.gui", source, message) && !message.empty(),
            "invalid sprite sizing policy was accepted");
        verify(true);
    }
    selected.clear();
    verify(false);
}

void CheckProvincePanelDeclarations()
{
    const auto read = [](const char* path) {
        std::ifstream input(path, std::ios::binary);
        Require(static_cast<bool>(input), std::string("missing province declaration: ") + path);
        return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    };
    const auto child = [](const dillen::syntax::Node& node, std::string_view key) -> const dillen::syntax::Node& {
        const dillen::syntax::Node* found = nullptr;
        for (const auto& entry : node.entries)
            if (entry.key && entry.key->text == key)
            {
                Require(!found && entry.value, "duplicate or empty province declaration field: " + std::string(key));
                found = entry.value.get();
            }
        Require(found != nullptr, "missing province declaration field: " + std::string(key));
        return *found;
    };
    const auto source = read("Dillen-Game/assembly/bindings/province/assets/view.dasset");
    const auto parsed = dillen::syntax::ParseStructuredText(source);
    Require(parsed.Succeeded(), "province view declaration is not valid structured text");
    const auto& properties = child(child(parsed.document.root, "presentation_asset"), "properties");
    Require(child(properties, "adjacent_template").scalar.text == "adj_member"
        && child(properties, "adjacent_path").scalar.text == "adj"
        && child(properties, "core_template").scalar.text == "prov_claims_entry"
        && child(properties, "cores_path").scalar.text == "claims",
        "province adjacency or core bindings no longer target their actual native slots");
    Require(child(properties, "adjacent_action").scalar.text == "province.select"
        && child(properties, "hide_controller_when_owner").scalar.text == "yes",
        "province selection action or duplicate-controller flag policy is missing");
    Require(child(properties, "picture_path").scalar.text == "terrain"
        && child(properties, "picture_directory").scalar.text == "gfx/interface/prov_pictures"
        && child(properties, "picture_prefix").scalar.text == "provimg_"
        && child(properties, "picture_extension").scalar.text == ".dds"
        && child(properties, "picture_fit").scalar.text == "cover"
        && child(properties, "terrain_query").scalar.text == "province.terrain"
        && child(properties, "terrain_sprite_prefix").scalar.text == "GFX_terrainimg_",
        "province picture must use its original slot and an explicit source-ID resource rule");
    const int filled = std::stoi(std::string(child(properties, "filled_level_frame").scalar.text));
    Require(child(properties, "empty_level_visible").scalar.text == "no",
        "unbuilt levels must hide the marker and expose the original empty slot");
    const auto marker = dillen::presentation::LoadDds("Dillen-Game/presentation/gfx/interface/prov_building_plupp.dds");
    Require(marker && marker.width == 48 && marker.height == 16 && filled == 1,
        "native level marker declaration or DDS frame layout changed");
    const auto green = [&](int frame) {
        const auto offset = (8 * marker.width + (frame - 1) * 16 + 8) * 4;
        return marker.rgba[offset + 1] > marker.rgba[offset] + 25
            && marker.rgba[offset + 1] > marker.rgba[offset + 2] + 25;
    };
    Require(green(filled), "built levels must retain the green native frame");
    const auto queriesSource = read("Dillen-Game/assembly/bindings/province/assets/values.dasset");
    const auto queriesParsed = dillen::syntax::ParseStructuredText(queriesSource);
    Require(queriesParsed.Succeeded(), "province queries are not valid structured text");
    const auto keyedContent = [](const auto& self, const dillen::syntax::Node& node) -> bool {
        for (const auto& entry : node.entries)
            if (!entry.key || !entry.value || !self(self, *entry.value)) return false;
        return true;
    };
    Require(keyedContent(keyedContent, queriesParsed.document.root),
        "presentation query content must contain keyed entries, never bare relation lists");
    const auto& queries = child(child(queriesParsed.document.root, "presentation_asset"), "queries");
    for (const auto* name : {"province.adjacent_borders", "province.adjacent_connections",
            "province.adjacent_border_surfaces", "province.adjacent_connection_surfaces"})
    {
        const bool surface = std::string_view(name).find("_surfaces") != std::string_view::npos;
        const bool border = std::string_view(name).find("_border") != std::string_view::npos;
        const dillen::syntax::Node* adjacent = nullptr;
        for (const auto& entry : queries.entries)
            if (entry.value && child(*entry.value, "name").scalar.text == name)
            {
                Require(!adjacent, "duplicate adjacency query identity");
                adjacent = entry.value.get();
            }
        Require(adjacent && child(*adjacent, "cardinality").scalar.text == "many"
            && child(*adjacent, "component_field").scalar.text == (surface ? "is_sea" : "source_id")
            && child(*adjacent, "missing").scalar.text == "fault",
            "adjacency must use authoritative source IDs and preserve missing-field faults");
        const auto& relation = child(child(child(*adjacent, "scope"), "steps"), "relation");
        Require(child(relation, "direction").scalar.text == "both", "adjacency lost reverse border endpoints");
        Require(child(relation, "type").scalar.text == (border
                ? "dillen.map.borders" : "dillen.map.connection"),
            "adjacency must use separate single-type queries for the authoritative relations");
    }
}

void CheckNativeProvincePictures()
{
    namespace graphics = dillen::presentation;
    const std::filesystem::path root = "Dillen-Game/presentation";
    std::vector<std::filesystem::path> photos;
    for (const auto& entry : std::filesystem::directory_iterator(root / "gfx/interface/prov_pictures"))
    {
        if (!entry.is_regular_file() || entry.path().extension() != ".dds") continue;
        const auto stem = entry.path().stem().string();
        Require(stem.rfind("provimg_", 0) == 0 && stem.size() > 8 && stem[8] != '0'
            && std::all_of(stem.begin() + 8, stem.end(), [](char digit) { return digit >= '0' && digit <= '9'; }),
            "province photo is not named by a positive source ID: " + entry.path().string());
        const auto image = dillen::presentation::LoadDds(entry.path().string());
        Require(image && image.width > 0 && image.height > 0,
            "province photo failed actual DDS decoding: " + entry.path().string() + ": " + image.message);
        photos.push_back(entry.path());
    }
    std::sort(photos.begin(), photos.end());
    Require(photos.size() >= 2, "new province pictures are missing");
    gui::GuiInterpreter interpreter;
    std::string message;
    Require(interpreter.LoadFile(root / "interface/province_interface.gfx", message), message);
    Require(interpreter.LoadFile(root / "interface/province_interface.gui", message), message);
    for (const auto* category : {"ocean", "mountain", "forest", "woods", "marsh", "plains", "urban", "hills", "jungle", "desert", "arctic"})
    {
        const auto sprite = std::string("GFX_terrainimg_") + category;
        Require(interpreter.FindSprite(sprite) != nullptr, "missing native terrain GFX: " + sprite);
        const auto path = interpreter.ResolveTexture(sprite, root);
        const auto image = dillen::presentation::LoadDds(path.string());
        Require(image && image.width == 256 && image.height == 152,
            "native terrain GFX must resolve to its real 256x152 texture: " + path.string());
        if (std::string_view(category) == "mountain")
            Require(path.filename() == "prov_terrain_mountains.dds", "terrain filename was guessed instead of resolved through GFX");
    }
    gui::GuiLayoutContext layout;
    layout.hasRootClientRect = true;
    layout.rootClientRect = {0, 0, 1600, 900};
    layout.orientationUsesParentOrigin = true;
    layout.textureSize = [&](std::string_view name, int& width, int& height) {
        if (name != "GFX_terrainimg_plains") return false;
        const auto image = dillen::presentation::LoadDds(interpreter.ResolveTexture(std::string(name), root).string());
        if (!image) return false;
        width = static_cast<int>(image.width); height = static_cast<int>(image.height);
        return true;
    };
    auto widgets = interpreter.ResolveWindowLayout("province_view", layout);
    const auto found = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
        return widget.definition && widget.definition->name == "terrain";
    });
    Require(found != widgets.end() && found->rect.width == 256 && found->rect.height == 152,
        "province photo lost the native GUI/GFX rectangle");
    auto picture = *found;
    picture.hasClipRect = true;
    picture.clipRect = {0, 500, 256, 200};
    gui::WidgetDefinition overlayDefinition;
    overlayDefinition.type = gui::WidgetType::ColorBox;
    gui::GuiResolvedWidget overlay;
    overlay.definition = &overlayDefinition;
    overlay.visible = true;
    overlay.rect = {0, 660, 256, 16};
    overlay.order = picture.order + 1;
    gui::GuiDrawListContext context;
    context.textureSize = layout.textureSize;
    std::size_t loads = 0;
    const auto load = [&](const auto& path, int& width, int& height) {
        ++loads;
        const auto image = dillen::presentation::LoadDds(path.string());
        Require(static_cast<bool>(image), image.message);
        width = static_cast<int>(image.width); height = static_cast<int>(image.height);
        return path.generic_string();
    };
    for (const auto& path : {photos.front(), photos.back()})
    {
        gui::GuiDrawListReport report;
        const auto quads = graphics::BuildImageDrawList(interpreter, gui::BuildGuiRenderQueue({picture, overlay}, {}),
            context, {{picture, path, "cover"}}, load, report);
        Require(report.unresolvedTexture == 0 && quads.size() == 2 && quads.front().texture == path.generic_string()
            && quads.back().texture.empty(), "dynamic photo must replace, not cover later native overlays");
        const auto& photo = quads.front();
        Require(photo.destination.x == picture.rect.x && photo.destination.y == picture.rect.y
            && photo.destination.width == 256 && photo.destination.height == 152
            && photo.source.width == 256 && photo.source.height == 152 && photo.source.y == 14
            && photo.hasClip && photo.clip.y == picture.clipRect.y,
            "256x180 photos must preserve aspect and fill the native slot without moving its clip or overlays");
    }
    picture.visible = false;
    gui::GuiDrawListReport hiddenReport;
    const auto hidden = graphics::BuildImageDrawList(interpreter, gui::BuildGuiRenderQueue({picture}, {}),
        context, {{picture, photos.front(), "cover"}}, load, hiddenReport);
    Require(hidden.empty() && loads == 2, "hidden photo must not load or reuse the previous selection");
    std::cout << "province pictures: " << photos.size() << " DDS decoded; native slot, crop, layers and hidden selection passed\n";
}

void CheckNativeAdjacentSprites()
{
    std::ifstream input("Dillen-Game/assembly/bindings/province/assets/view.dasset", std::ios::binary);
    const std::string source{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    const auto parsed = dillen::syntax::ParseStructuredText(source);
    Require(parsed.Succeeded(), "native adjacency view declaration is invalid");
    const auto child = [](const dillen::syntax::Node& node, std::string_view key) -> const dillen::syntax::Node& {
        const dillen::syntax::Node* found = nullptr;
        for (const auto& entry : node.entries)
            if (entry.key && entry.key->text == key)
            {
                Require(!found && entry.value, "duplicate or missing adjacency declaration value");
                found = entry.value.get();
            }
        Require(found != nullptr, "missing adjacency declaration: " + std::string(key));
        return *found;
    };
    const auto& asset = child(parsed.document.root, "presentation_asset");
    const auto& properties = child(asset, "properties");
    Require(child(properties, "adjacent_sprite_source").scalar.text == "item.adjacent_sprite"
        && child(properties, "adjacency_source_format").scalar.text == "counted_adjacency_le32_v1",
        "adjacency source or native sprite binding contract changed");
    const auto path = std::filesystem::path("Dillen-Game") / child(properties, "adjacency_source").scalar.text;
    std::ifstream cache(path, std::ios::binary);
    Require(static_cast<bool>(cache), "declared adjacency type source is missing");
    const std::string bytes{std::istreambuf_iterator<char>(cache), std::istreambuf_iterator<char>()};
    Require(dillen::kernel::ComputeContentDigest(bytes) == child(properties, "adjacency_source_digest").scalar.text,
        "adjacency source bytes no longer match the declared type-source digest");
    const auto& content = child(asset, "content");
    struct Kind { const char* code; const char* surface; const char* sprite; const char* texture; const char* title; };
    const Kind kinds[] = {
        {"0", "land", "GFX_provinceview_passable", "adj_open.dds", "PV_PASSABLE"},
        {"0", "sea", "GFX_provinceview_ocean", "adj_ocean.dds", "PV_OCEAN"},
        {"1", "", "GFX_provinceview_strait", "adj_strait.dds", "PV_STRAIT"},
        {"2", "", "GFX_provinceview_river", "adj_river.dds", "PV_RIVER"},
        {"3", "", "GFX_provinceview_impassable", "adj_impassable.dds", ""}
    };
    gui::GuiInterpreter interpreter;
    std::string message;
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/province_interface.gfx", message), message);
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/province_interface.gui", message), message);
    Require(interpreter.LoadFile("Dillen-Game/assembly/bindings/province/assets/province_bindings.gui", message), message);
    gui::GuiWindowRuntime runtime;
    Require(runtime.Bind(interpreter, "adj_member"), "native adjacency row is missing");
    Require(runtime.Definition()->rect.width == 64 && runtime.Definition()->rect.height == 16,
        "adjacency row geometry changed");
    gui::GuiLayoutContext context;
    std::string selected;
    int sourceReads = 0;
    context.textResolver = [&](std::string_view key) {
        Require(key == "item.adjacent_sprite", "adjacency icon reads an undeclared source");
        ++sourceReads;
        return selected;
    };
    context.textureSize = [&](std::string_view name, int& width, int& height) {
        const auto image = dillen::presentation::LoadDds(interpreter.ResolveTexture(std::string(name), "Dillen-Game/presentation").string());
        Require(static_cast<bool>(image), image.message);
        width = static_cast<int>(image.width);
        height = static_cast<int>(image.height);
        return true;
    };
    const auto icon = [](const auto& widgets) -> const gui::GuiResolvedWidget& {
        const auto found = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
            return widget.definition && widget.definition->name == "adj_icon";
        });
        Require(found != widgets.end(), "native adjacency icon disappeared");
        return *found;
    };
    for (const auto& kind : kinds)
    {
        const dillen::syntax::Node* descriptor = nullptr;
        for (const auto& entry : content.entries)
        {
            if (!entry.key || entry.key->text != "adjacency_type" || !entry.value
                || child(*entry.value, "value").scalar.text != kind.code) continue;
            if (std::string_view(kind.surface).size() && child(*entry.value, "surface").scalar.text != kind.surface) continue;
            Require(!descriptor, "ambiguous adjacency type mapping");
            descriptor = entry.value.get();
        }
        Require(descriptor && child(*descriptor, "sprite").scalar.text == kind.sprite,
            "native adjacency type maps to the wrong sprite");
        if (std::string_view(kind.title).size())
            Require(child(*descriptor, "title").scalar.text == kind.title
                && child(*descriptor, "description").scalar.text == std::string(kind.title) + "_DESC",
                "adjacency tooltip lost its original CSV keys");
        selected = kind.sprite;
        sourceReads = 0;
        const auto widgets = runtime.ResolveLayout(context);
        const auto& resolved = icon(widgets);
        Require(sourceReads == 1 && resolved.spriteName == selected
            && resolved.rect.x == -3 && resolved.rect.y == -3 && resolved.rect.width == 24 && resolved.rect.height == 24,
            "adjacency sprite changed native geometry or was resolved more than once");
        Require(interpreter.ResolveTexture(selected, "Dillen-Game/presentation").filename() == kind.texture,
            "adjacency sprite no longer points to its original DDS");
        const auto text = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) {
            return widget.definition && widget.definition->name == "adj_text";
        });
        Require(text != widgets.end() && text->rect.x == 20 && text->rect.y == 3
            && text->rect.width == 55 && text->rect.height == 16,
            "adjacency click label moved from the native slot");
    }
    selected.clear();
    const auto missing = runtime.ResolveLayout(context);
    auto hidden = icon(missing);
    Require(hidden.spriteName.empty(), "missing adjacency type retained the previous row's sprite");
    hidden.visible = false;
    const std::vector<gui::GuiResolvedWidget> hiddenWidgets{hidden};
    Require(gui::BuildGuiRenderQueue(hiddenWidgets, {}).empty(),
        "an unavailable adjacency type must not display the native passable placeholder");
}

void CheckNativeBuildingSprites()
{
    gui::GuiInterpreter interpreter;
    std::string message;
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/province_interface.gfx", message), message);
    Require(interpreter.LoadFile("Dillen-Game/presentation/interface/province_interface.gui", message), message);
    Require(interpreter.LoadFile("Dillen-Game/assembly/bindings/province/assets/province_bindings.gui", message), message);
    gui::GuiWindowRuntime runtime;
    Require(runtime.Bind(interpreter, "building_member"), "native building template is missing");
    Require(runtime.Definition()->rect.width == 64 && runtime.Definition()->rect.height == 22,
        "building binding changed native row geometry");
    gui::GuiLayoutContext context;
    std::string selected;
    int sourceReads = 0;
    context.textResolver = [&](std::string_view key) {
        Require(key == "item.sprite", "building template did not use its declared sprite source");
        ++sourceReads;
        return selected;
    };
    context.textureSize = [&](std::string_view name, int& width, int& height) {
        const auto path = interpreter.ResolveTexture(std::string(name), "Dillen-Game/presentation");
        const auto image = dillen::presentation::LoadDds(path.string());
        Require(static_cast<bool>(image), image.message);
        width = static_cast<int>(image.width);
        height = static_cast<int>(image.height);
        return true;
    };
    const auto icon = [](const std::vector<gui::GuiResolvedWidget>& widgets) -> const gui::GuiResolvedWidget& {
        const auto found = std::find_if(widgets.begin(), widgets.end(),
            [](const auto& widget) { return widget.definition->name == "building_icon"; });
        Require(found != widgets.end(), "native building icon disappeared");
        return *found;
    };
    gui::GuiDrawListContext drawContext;
    drawContext.textureSize = context.textureSize;
    for (const auto* key : {"industry", "infra", "land_fort", "coastal_fort", "anti_air",
        "air_base", "naval_base", "radar_station", "nuclear_reactor", "rocket_test"})
    {
        selected = std::string("GFX_provinceview_") + key;
        sourceReads = 0;
        const auto widgets = runtime.ResolveLayout(context);
        const auto& building = icon(widgets);
        Require(sourceReads == 1 && building.spriteName == selected
            && building.rect.width == 36 && building.rect.height == 24,
            "dynamic building sprite retained the 64x64 placeholder size or was resolved twice");
        Require(building.definition->spriteName == "GFX_provinceview_supply"
            && building.definition->rect.width == 0 && building.definition->rect.height == 0,
            "dynamic sizing rewrote the original building sprite or authored geometry");
        gui::GuiDrawListReport report;
        const auto quads = gui::BuildGuiDrawList(interpreter, gui::BuildGuiRenderQueue(widgets, {}), drawContext, report);
        const auto drawn = std::find_if(quads.begin(), quads.end(),
            [&](const auto& quad) { return quad.texture == selected; });
        Require(report.unresolvedTexture == 0 && drawn != quads.end()
            && drawn->source.width == 36 && drawn->source.height == 24
            && drawn->destination.width == building.rect.width && drawn->destination.height == building.rect.height,
            "native building draw size and hit geometry disagree");
        int visibleMarkers = 0;
        for (int index = 0; index < 10; ++index)
        {
            const auto name = "plupp_" + std::to_string(index);
            const auto marker = std::find_if(widgets.begin(), widgets.end(),
                [&](const auto& widget) { return widget.definition->name == name; });
            Require(marker != widgets.end() && marker->rect.width == 16 && marker->rect.height == 16
                && marker->rect.x == 31 + 8 * index && marker->rect.y == 4,
                "native level marker frame size or eight-pixel spacing changed");
            auto definition = *marker->definition;
            const bool filledLevel = index < 3;
            definition.frame = 1;
            auto projected = *marker;
            projected.definition = &definition;
            projected.visible = projected.visible && filledLevel;
            const std::vector<gui::GuiResolvedWidget> projectedWidgets{projected};
            const auto markerQuads = gui::BuildGuiDrawList(interpreter,
                gui::BuildGuiRenderQueue(projectedWidgets, {}), drawContext, report);
            if (!filledLevel)
            {
                Require(!projected.visible && markerQuads.empty(),
                    "unbuilt level marker must be hidden rather than draw a gray or orange frame");
                continue;
            }
            ++visibleMarkers;
            Require(projected.visible && markerQuads.size() == 1 && markerQuads.front().source.x == 0
                && markerQuads.front().source.y == 0 && markerQuads.front().source.width == 16
                && markerQuads.front().source.height == 16 && markerQuads.front().destination.width == 16
                && markerQuads.front().destination.height == 16,
                "built level marker must retain green frame 1 and native geometry");
        }
        Require(visibleMarkers == 3, "a level-three building must show only its first three level markers");
    }
    selected.clear();
    sourceReads = 0;
    const auto fallbackWidgets = runtime.ResolveLayout(context);
    Require(sourceReads == 1 && icon(fallbackWidgets).spriteName.empty()
        && icon(fallbackWidgets).rect.width == 64 && icon(fallbackWidgets).rect.height == 64,
        "empty sprite source reused a previous row or lost the native fallback");
    Require(interpreter.LoadSource("building_prefix_binding.gui", R"(
        guiBindings = { windowBinding = { name = building_member
            widgetBinding = { name = building_icon spriteValuePrefix = GFX_provinceview_ }
        } }
    )", message), message);
    selected = "industry";
    sourceReads = 0;
    const auto prefixedWidgets = runtime.ResolveLayout(context);
    Require(sourceReads == 1 && icon(prefixedWidgets).spriteName == "GFX_provinceview_industry"
        && icon(prefixedWidgets).rect.width == 36 && icon(prefixedWidgets).rect.height == 24,
        "sprite prefix was applied only after intrinsic layout sizing");
    selected.clear();
    const auto emptyPrefixWidgets = runtime.ResolveLayout(context);
    Require(icon(emptyPrefixWidgets).spriteName.empty() && icon(emptyPrefixWidgets).rect.width == 64,
        "empty dynamic value became a prefix-only sprite instead of the native fallback");
    auto noResolver = context;
    noResolver.textResolver = {};
    const auto unresolvedWidgets = runtime.ResolveLayout(noResolver);
    Require(icon(unresolvedWidgets).spriteName.empty() && icon(unresolvedWidgets).rect.width == 64,
        "missing text resolver changed native sprite fallback sizing");
}

void CheckNativeOrientationAndText()
{
    gui::GuiInterpreter interpreter;
    const auto requireRect = [](const gui::GuiRect& actual, const gui::GuiRect& expected, const std::string& message) {
        Require(actual.x == expected.x && actual.y == expected.y
            && actual.width == expected.width && actual.height == expected.height, message);
    };
    struct OrientationCase { const char* name; int nativeX; int nativeY; int legacyX; int legacyY; };
    const OrientationCase orientations[] = {
        {"UPPER_LEFT", 65, 180, 65, 180}, {"UPPER_RIGHT", 865, 180, 855, 180},
        {"LOWER_LEFT", 65, 780, 65, 760}, {"LOWER_RIGHT", 865, 780, 855, 760},
        {"CENTER", 465, 480, 425, 450}, {"CENTRE", 465, 480, 425, 450},
        {"CENTER_UP", 465, 180, 425, 180}, {"CENTER_DOWN", 465, 780, 425, 760},
        {"CENTER_LEFT", 65, 480, 65, 450}, {"CENTER_RIGHT", 865, 480, 855, 450}
    };
    gui::WidgetDefinition child;
    child.rect = {-35, -20, 80, 60};
    for (const auto& orientation : orientations)
    {
        child.orientation = orientation.name;
        requireRect(interpreter.ResolveChildRect({100, 200, 800, 600}, child, true),
            {orientation.nativeX, orientation.nativeY, 80, 60},
            std::string("native anchor offset changed: ") + orientation.name);
        requireRect(interpreter.ResolveChildRect({100, 200, 800, 600}, child),
            {orientation.legacyX, orientation.legacyY, 80, 60},
            std::string("default legacy orientation changed: ") + orientation.name);
    }
    std::string message;
    Require(interpreter.LoadSource("native_anchor_regression.gui", R"(
        spriteTypes = {
            spriteType = { name = backdrop texturefile = backdrop.dds }
            spriteType = { name = framed texturefile = framed.dds noOfFrames = 2 }
        }
        guiTypes = {
            windowType = { name = centered position = { x = -256 y = -206 }
                size = { x = 512 y = 512 } orientation = CENTER
                xOffsetSource = shift_x yOffsetSource = shift_y
                guiButtonType = { name = nested_button position = { x = 4 y = 10 } size = { x = 40 y = 18 }
                    xOffsetSource = shift_y }
            }
            windowType = { name = bottom_right position = { x = -140 y = -90 }
                size = { x = 100 y = 60 } orientation = LOWER_RIGHT }
            windowType = { name = fullscreen fullScreen = yes size = { x = 320 y = 960 }
                iconType = { name = background position = { x = -800 y = -600 }
                    orientation = CENTER spriteType = backdrop }
                iconType = { name = right_icon position = { x = -120 y = 24 }
                    orientation = UPPER_RIGHT spriteType = framed }
            }
            windowType = { name = localized size = { x = 300 y = 200 }
                textBoxType = { name = static_label text = STATIC_KEY }
                textBoxType = { name = dynamic_label textSource = payload }
                textBoxType = { name = explicit_label textSource = payload localized = yes }
                textBoxType = { name = keyed_label text = ignored localizationKey = EXPLICIT_KEY }
                textBoxType = { name = identical_label localizationKey = OK }
                textBoxType = { name = missing_static text = UNKNOWN_KEY }
                textBoxType = { name = missing_keyed text = STATIC_KEY localizationKey = UNKNOWN_KEY }
                textBoxType = { name = missing_dynamic textSource = selected_key localized = yes }
                textBoxType = { name = numeric_label textSource = amount }
                editBoxType = { name = draft textSource = payload size = { x = 100 y = 20 } }
                editBoxType = { name = unused_edit text = UNKNOWN_KEY size = { x = 100 y = 20 } }
                windowType = { name = static_row size = { x = 100 y = 20 }
                    textBoxType = { name = static_caption text = STATIC_KEY size = { x = 100 y = 20 } } }
                windowType = { name = dynamic_row size = { x = 100 y = 20 }
                    textBoxType = { name = dynamic_caption textSource = item.caption size = { x = 100 y = 20 } } }
                guiButtonType = { name = raw_row size = { x = 100 y = 20 } }
                guiButtonType = { name = missing_option buttonText = STATIC_KEY textSource = item.absent localized = yes size = { x = 100 y = 20 } }
                listboxType = { name = static_rows size = { x = 100 y = 60 } itemTemplate = static_row dataSource = items }
                listboxType = { name = dynamic_rows size = { x = 100 y = 60 } itemTemplate = dynamic_row dataSource = items }
                listboxType = { name = raw_rows size = { x = 100 y = 60 } itemTemplate = raw_row dataSource = items }
                listboxType = { name = absent_rows size = { x = 100 y = 60 } itemTemplate = missing_option dataSource = items }
            }
        }
    )", message), message);
    gui::GuiLayoutContext native;
    Require(!native.orientationUsesParentOrigin && !native.localizeStaticText, "native host flags changed legacy defaults");
    native.hasRootClientRect = true;
    native.rootClientRect = {100, 200, 1600, 900};
    native.windowOffsetX = 7;
    native.windowOffsetY = 9;
    requireRect(interpreter.ResolveRootRect("centered", native), {-249, -197, 512, 512},
        "legacy root placement changed without opt-in");
    native.orientationUsesParentOrigin = true;
    requireRect(interpreter.ResolveRootRect("centered", native), {651, 453, 512, 512},
        "native centered root subtracts its size twice or loses drag offsets");
    requireRect(interpreter.ResolveRootRect("bottom_right", native), {1567, 1019, 100, 60},
        "native lower-right root interprets negative offsets as insets");
    requireRect(interpreter.ResolveRootRect("fullscreen", native), {100, 200, 1600, 900},
        "fullscreen root no longer uses the actual client rectangle");
    auto withoutClient = native;
    withoutClient.hasRootClientRect = false;
    requireRect(interpreter.ResolveRootRect("centered", withoutClient), {-249, -197, 512, 512},
        "native root invented a parent rectangle when none was supplied");
    auto shifted = native;
    shifted.valueResolver = [](std::string_view key) { return key == "shift_x" ? 20.0 : -5.0; };
    requireRect(interpreter.ResolveRootRect("centered", shifted), {671, 448, 512, 512},
        "dynamic window position lost its parent anchor or drag offsets");
    const auto shiftedWidgets = interpreter.ResolveWindowLayout("centered", shifted);
    Require(shiftedWidgets.size() == 2, "shifted window lost its child button");
    requireRect(shiftedWidgets.back().rect, {670, 458, 40, 18}, "root and child offsets must each apply once");
    shifted.hasRootClientRect = false;
    requireRect(interpreter.ResolveRootRect("centered", shifted), {-229, -202, 512, 512},
        "root offset requires a client rectangle");
    native.textureSize = [](std::string_view name, int& width, int& height) {
        if (name == "backdrop") { width = 1600; height = 1200; return true; }
        if (name == "framed") { width = 240; height = 90; return true; }
        return false;
    };
    const auto checkSprites = [&](const gui::GuiLayoutContext& context, int backgroundX, int backgroundY, int rightX) {
        const auto widgets = interpreter.ResolveWindowLayout("fullscreen", context);
        const auto background = std::find_if(widgets.begin(), widgets.end(),
            [](const auto& widget) { return widget.definition->name == "background"; });
        const auto right = std::find_if(widgets.begin(), widgets.end(),
            [](const auto& widget) { return widget.definition->name == "right_icon"; });
        Require(background != widgets.end() && right != widgets.end(), "native auto-sized sprites disappeared");
        requireRect(background->rect, {backgroundX, backgroundY, 1600, 1200},
            "auto-sized centered background reapplied the wrong anchor rule");
        requireRect(right->rect, {rightX, 224, 120, 90}, "frame size inference changed the right anchor offset");
        Require(background->definition->rect.width == 0 && background->definition->rect.x == -800
            && right->definition->rect.width == 0 && right->definition->rect.x == -120,
            "size inference rewrote native sprite geometry");
    };
    checkSprites(native, 100, 50, 1580);
    auto legacy = native;
    legacy.orientationUsesParentOrigin = false;
    checkSprites(legacy, -700, -550, 1700);

    gui::GuiDataRegistry data;
    data.Set("payload", "DYNAMIC_KEY");
    data.Set("selected_key", "UNKNOWN_KEY");
    data.Set("amount", std::int64_t{37});
    gui::GuiListModel items;
    gui::GuiListItem item;
    item.id = 37;
    item.text = "STATIC_KEY";
    item.fields["caption"] = std::string("DYNAMIC_KEY");
    items.items.push_back(std::move(item));
    data.SetList("items", std::move(items));
    auto textContext = data.MakeLayoutContext();
    textContext.localizationResolver = [](std::string_view key) {
        if (key == "OK") return std::string(key);
        return key == "STATIC_KEY" || key == "EXPLICIT_KEY" || key == "DYNAMIC_KEY"
            ? "translated:" + std::string(key) : std::string{};
    };
    for (const bool nativeText : {false, true})
    {
        textContext.localizeStaticText = nativeText;
        const auto labels = interpreter.BuildTextCommands("localized", textContext);
        const auto expectText = [&](std::string_view name, std::string_view text) {
            const auto label = std::find_if(labels.begin(), labels.end(),
                [&](const auto& command) { return command.definition->name == name; });
            Require(label != labels.end() && label->text == text, "wrong localization for " + std::string(name));
        };
        expectText("static_label", nativeText ? "translated:STATIC_KEY" : "STATIC_KEY");
        expectText("dynamic_label", "DYNAMIC_KEY");
        expectText("explicit_label", "translated:DYNAMIC_KEY");
        expectText("keyed_label", "translated:EXPLICIT_KEY");
        expectText("identical_label", "OK");
        expectText("numeric_label", "37");
        if (!nativeText) expectText("missing_static", "UNKNOWN_KEY");
        Require(std::none_of(labels.begin(), labels.end(), [&](const auto& command) {
            const auto& name = command.definition->name;
            return (nativeText && name == "missing_static") || name == "missing_keyed" || name == "missing_dynamic";
        }), "a missing translation fell back to the key or prototype caption");
        const auto staticRows = interpreter.BuildListTextCommands("localized", "static_rows", textContext);
        const auto dynamicRows = interpreter.BuildListTextCommands("localized", "dynamic_rows", textContext);
        Require(staticRows.size() == 1 && staticRows.front().listItemId == 37
            && staticRows.front().text == (nativeText ? "translated:STATIC_KEY" : "STATIC_KEY"),
            "static row text did not respect the localization opt-in");
        Require(dynamicRows.size() == 1 && dynamicRows.front().listItemId == 37
            && dynamicRows.front().text == "DYNAMIC_KEY", "dynamic item text was automatically localized");
        const auto rawRows = interpreter.BuildListTextCommands("localized", "raw_rows", textContext);
        Require(rawRows.size() == 1 && rawRows.front().text == "STATIC_KEY"
            && interpreter.BuildListTextCommands("localized", "absent_rows", textContext).empty(),
            "row text was retranslated or a missing option used the prototype button label");
        const std::vector<std::string> captions{"UNKNOWN_KEY"};
        const auto supplied = interpreter.BuildListTextCommands("localized", "raw_rows", captions, textContext);
        Require(supplied.size() == 1 && supplied.front().text == captions.front()
            && interpreter.BuildListTextCommands("localized", "absent_rows", captions, textContext).empty(),
            "supplied row captions ignored their declared localization mode");
    }
    const auto widgets = interpreter.ResolveWindowLayout("localized", textContext);
    const auto draft = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) { return widget.definition->name == "draft"; });
    gui::GuiRuntimeInputState input;
    gui::GuiEventRouter router;
    Require(draft != widgets.end() && router.SetEditText(widgets, input, *draft, "STATIC_KEY"), "could not set player draft");
    const auto edits = gui::BuildGuiTextEditVisuals(widgets, input, textContext);
    Require(edits.size() == 2 && std::all_of(edits.begin(), edits.end(), [](const auto& edit) {
        return edit.command.definition->name == "draft" ? edit.command.text == "STATIC_KEY" : edit.command.text.empty();
    }), "edit rendering translated player input or exposed a missing static key");
    const auto emptyEdit = std::find_if(widgets.begin(), widgets.end(), [](const auto& widget) { return widget.definition->name == "unused_edit"; });
    Require(emptyEdit != widgets.end() && router.SetFocus(widgets, input, &*emptyEdit)
        && router.FocusedText(input) && router.FocusedText(input)->Text().empty(), "focusing an empty edit resurrected its missing key");
    textContext.localizationResolver = {};
    const auto unresolved = interpreter.BuildTextCommands("localized", textContext);
    Require(std::none_of(unresolved.begin(), unresolved.end(), [](const auto& command) {
        return command.definition->name == "keyed_label" || command.definition->name == "explicit_label"
            || command.definition->name == "static_label";
    }), "localized captions exposed their input without a localization resolver");
}

}

int main()
{
    try
    {
        CheckNativeLobbyGeometry();
        CheckWrappedListRows();
        CheckNativeTooltipGeometry();
        CheckWidgetBindingPaths();
        CheckExternalListTemplate();
        CheckNativeWholeRows();
        CheckMaskedSpriteComposition();
        CheckSpriteSizingPolicies();
        CheckProvincePanelDeclarations();
        CheckNativeProvincePictures();
        CheckNativeAdjacentSprites();
        CheckNativeOrientationAndText();
        CheckNativeBuildingSprites();
        gui::GuiInterpreter interpreter;
        std::string message;
        for (const auto* file : {"core.gfx", "eu3dialog.gfx", "eventwindow.gui"})
            Require(interpreter.LoadFile(std::string("Dillen-Game/presentation/interface/") + file, message), message);
        Require(interpreter.LoadFile("Dillen-Game/presentation/events/assets/event_pictures.gfx", message), message);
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
        data.Set("event.window", "EventWindow");
        data.Set("event.rendered_title", "localized:title_key");
        data.Set("event.rendered_subtitle", "localized:subtitle_key");
        data.Set("event.rendered_desc", "localized:description_key");
        const std::string eventTexture = "gfx/pictures/events/Bzura.tga";
        data.Set("event.image", eventTexture);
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
            return groups.Contains(condition) ? groups.Matches(condition, "CHI") : data.EvaluateCondition(condition);
        };
        context.localizationResolver = [](std::string_view key) {
            return key == "choice_0" ? std::string("山雨欲来.....") : "localized:" + std::string(key);
        };
        context.textureSize = [&](std::string_view name, int& width, int& height) {
            const auto path = interpreter.ResolveTexture(std::string(name), "Dillen-Game/presentation");
            if (name == "Bzura")
            {
                Require(path.filename() == "Bzura.tga"
                    && path == interpreter.ResolveAssetPath(eventTexture, "Dillen-Game/presentation"),
                    "native sprite and direct event picture resolved different TGA files");
                const auto image = dillen::presentation::LoadMaskedSpriteImage(path);
                Require(static_cast<bool>(image), image.message);
                width = static_cast<int>(image.width);
                height = static_cast<int>(image.height);
                return true;
            }
            Require(path.extension() == ".dds", "native TGA resource did not resolve to its actual DDS payload");
            const auto image = dillen::presentation::LoadDds(path.string());
            Require(static_cast<bool>(image), image.message);
            width = static_cast<int>(image.width);
            height = static_cast<int>(image.height);
            return true;
        };
        gui::GuiWindowRuntime runtime;
        Require(runtime.Bind(interpreter, "EventWindow"), "native window is not bindable");
        int pictureWidth = 0, pictureHeight = 0;
        Require(context.textureSize("Bzura", pictureWidth, pictureHeight) && pictureWidth == 446 && pictureHeight == 203,
            "native selected event picture was not decoded at its source dimensions");
        Require(interpreter.ValidateWindowSprites("EventWindow", context, message), message);
        const auto checkBackground = [&](const gui::GuiLayoutContext& selected, const std::string& file) {
            const auto* original = interpreter.FindWindow("EventWindow", selected);
            const auto* preview = interpreter.FindWindow("DecisionPreview", selected);
            Require(original && preview && preview->layoutVariant == original->layoutVariant
                && preview->defaultLayout == original->defaultLayout && preview->moveable == original->moveable,
                "decision preview lost the selected event layout");
            Require(selected.conditionEvaluator(original->visibleWhen), "country event window did not open for its own subject");
            data.Set("event.window", "Event_Province_Window");
            Require(!selected.conditionEvaluator(original->visibleWhen), "province event opened the country window");
            data.Set("event.window", "EventWindow");
            for (const auto* layout : {original, preview})
            {
                const auto background = std::find_if(layout->children.begin(), layout->children.end(),
                    [](const auto& widget) { return widget.name == "Background"; });
                Require(background != layout->children.end(), "event background is missing");
                const auto texture = interpreter.ResolveTexture(background->spriteName, "Dillen-Game/presentation");
                Require(texture.filename() == file && texture.parent_path().filename() == "event_bg_temp"
                        && std::filesystem::is_regular_file(texture), "event background did not resolve its native DDS");
                const auto option = std::find_if(layout->children.begin(), layout->children.end(),
                    [](const auto& widget) { return widget.name == "EventOptionButton"; });
                Require(option != layout->children.end() && option->actions.onClick ==
                        (layout == original ? "event.choose" : "player.decisions.dismiss"),
                    "read-only preview and pending event did not isolate their commands");
                Require(layout == original ? option->tooltipSource == "item.effect_tip" : option->tooltipSource.empty(),
                    "pending option effects and preview controls were not isolated");
            }
            auto four = choices;
            four.items.resize(4);
            gui::GuiListRuntimeState bottom;
            bottom.scrollOffset = 10000;
            const auto overflow = runtime.BuildListRuntimeLayout("event_options", four, bottom, {}, selected);
            Require(overflow.items.size() == 4 && overflow.rowStep == 30 && overflow.contentHeight == 118
                && overflow.maximumScroll == 118 - overflow.viewport.height && overflow.maximumScroll > 0
                && overflow.scrollOffset == overflow.maximumScroll && overflow.items.back().itemId == 103
                && overflow.items.back().visible && overflow.items.back().enabled
                && overflow.items.back().rect.y + overflow.items.back().rect.height - overflow.scrollOffset
                    == overflow.viewport.y + overflow.viewport.height,
                "fourth event choice did not scroll fully into its own viewport");
        };
        checkBackground(context, "bg_event_chi.dds");
        const auto nativeWidgets = runtime.ResolveLayout(context);
        const auto picture = std::find_if(nativeWidgets.begin(), nativeWidgets.end(),
            [](const auto& widget) { return widget.definition->name == "event_images"; });
        const auto description = std::find_if(nativeWidgets.begin(), nativeWidgets.end(),
            [](const auto& widget) { return widget.definition->name == "Description"; });
        Require(picture != nativeWidgets.end() && picture->spriteName == eventTexture
            && picture->rect.width == 224 && picture->rect.height == 342,
            "dynamic picture dimensions changed the declared native picture slot");
        for (const auto* selection : {"Bzura", ""})
        {
            data.Set("event.image", selection);
            const auto alternate = runtime.ResolveLayout(context);
            Require(std::any_of(alternate.begin(), alternate.end(), [&](const auto& widget) {
                return widget.definition == picture->definition && widget.spriteName == selection
                    && widget.definition->spriteName == "GFX_event_no_image"
                    && widget.rect.width == 224 && widget.rect.height == 342;
            }), "sprite fallback or native no-image slot changed the event layout");
        }
        data.Set("event.image", eventTexture);
        const auto rendered = runtime.BuildTextCommands(context);
        for (const auto* field : {"event.rendered_title", "event.rendered_subtitle", "event.rendered_desc"})
            Require(std::any_of(rendered.begin(), rendered.end(), [&](const auto& command) {
                return command.definition && command.definition->textSource == field
                    && !command.definition->localized && command.text == data.ResolveText(field);
            }), std::string("event text missing or localized twice: ") + field);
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
            return groups.Contains(condition) ? groups.Matches(condition, "JAP") : data.EvaluateCondition(condition);
        };
        const auto* japanese = interpreter.FindWindow("EventWindow", japaneseContext);
        checkBackground(japaneseContext, "bg_event_jap.dds");
        const auto japaneseWidgets = runtime.ResolveLayout(japaneseContext);
        const auto japanesePicture = std::find_if(japaneseWidgets.begin(), japaneseWidgets.end(), [](const auto& widget) {
            return widget.definition->name == "event_images";
        });
        const auto japaneseTitle = std::find_if(japaneseWidgets.begin(), japaneseWidgets.end(), [](const auto& widget) {
            return widget.definition->name == "Title";
        });
        Require(japanese && japanese->layoutVariant == "temp_jap"
            && japanesePicture != japaneseWidgets.end() && japanesePicture->rect.x == 500
            && japanesePicture->rect.width == 256 && japanesePicture->rect.height == 398
            && japaneseTitle != japaneseWidgets.end() && japaneseTitle->rect.x == 754 && japaneseTitle->rect.width == 48
            && japaneseTitle->definition->writingMode == "vertical_rl",
            "Japanese template did not select its own picture and vertical title layout");
        const auto japaneseList = runtime.BuildListRuntimeLayout("event_options", choices, {}, {}, japaneseContext);
        Require(japaneseList.viewport.x == 176 && japaneseList.viewport.y == 686 && japaneseList.rowStep == 30,
            "conditional templates mixed their option prototype or position resources");
        auto communistContext = context;
        communistContext.conditionEvaluator = [&](std::string_view condition) {
            return groups.Contains(condition) ? groups.Matches(condition, "CHC") : data.EvaluateCondition(condition);
        };
        const auto* communist = interpreter.FindWindow("EventWindow", communistContext);
        checkBackground(communistContext, "bg_event_chc.dds");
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
            && communistPicture->rect.width == 269 && communistPicture->rect.height == 290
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
        Require(context.textureSize("GFX_bg_event_normal", backgroundWidth, backgroundHeight)
            && backgroundWidth == 464 && backgroundHeight == 368, "normal event background did not resolve its DDS");
        data.Set("event.fields.tag", "JAP");
        for (const auto* playerTag : {"USA", "GER", "SOV", "ENG", "FRA", "UNLISTED"})
        {
            auto fallbackContext = context;
            fallbackContext.conditionEvaluator = [&](std::string_view condition) {
                Require(condition != "temp_normal", "default identity was evaluated as a country group");
                return groups.Contains(condition) ? groups.Matches(condition, playerTag) : data.EvaluateCondition(condition);
            };
            const auto* fallback = interpreter.FindWindow("EventWindow", fallbackContext);
            checkBackground(fallbackContext, "bg_event_normal.dds");
            Require(fallback && fallback->defaultLayout && fallback->layoutVariant == "temp_normal"
                && fallback->rect.width == 464 && fallback->rect.height == 368,
                "player without a declared layout did not select the explicit default independently of event tag");
            Require(interpreter.ValidateWindowSprites("EventWindow", fallbackContext, message), message);
            const auto fallbackWidgets = runtime.ResolveLayout(fallbackContext);
            const auto fallbackPicture = std::find_if(fallbackWidgets.begin(), fallbackWidgets.end(), [](const auto& widget) {
                return widget.definition->name == "event_images";
            });
            const auto fallbackDescription = std::find_if(fallbackWidgets.begin(), fallbackWidgets.end(), [](const auto& widget) {
                return widget.definition->name == "Description";
            });
            Require(fallbackPicture != fallbackWidgets.end() && fallbackPicture->rect.width == 148
                && fallbackPicture->rect.height == 202 && fallbackDescription != fallbackWidgets.end()
                && fallbackDescription->rect.width == 240 && fallbackDescription->rect.height == 202,
                "generic template inherited a dedicated layout");
            const auto fallbackList = runtime.BuildListRuntimeLayout("event_options", choices, {}, {}, fallbackContext);
            const auto fallbackLabels = runtime.BuildListTextCommands("event_options", fallbackContext);
            Require(fallbackList.items.size() == 6 && fallbackList.rowStep == 30
                && fallbackList.viewport.x == 228 && fallbackList.viewport.y == 370
                && fallbackList.viewport.width == 250 && fallbackList.viewport.height == 82
                && fallbackLabels.size() == 6 && fallbackLabels.front().text == "山雨欲来....."
                && fallbackLabels.front().alignment == gui::GuiTextAlignment::Center,
                "generic choices lost their own geometry, centering or existing binding");
            gui::GuiListRuntimeState fallbackScroll;
            fallbackScroll.scrollOffset = 10000;
            const auto fallbackScrolled = runtime.BuildListRuntimeLayout("event_options", choices, fallbackScroll, {}, fallbackContext);
            Require(fallbackScrolled.items.back().visible && fallbackScrolled.items.back().itemId == 105
                && fallbackScrolled.scrollOffset == 96, "generic choices did not scroll with stable identities");
        }
        data.Set("event.fields.tag", "USA");
        Require(interpreter.FindWindow("EventWindow", japaneseContext) == japanese && !japanese->defaultLayout,
            "event tag overrode the player's dedicated template");
        data.Set("event.fields.tag", "");
        auto missingContext = context;
        missingContext.conditionEvaluator = [](std::string_view) { return false; };
        const auto* explicitDefault = interpreter.FindWindow("EventWindow", missingContext);
        Require(explicitDefault && explicitDefault->defaultLayout && explicitDefault->layoutVariant == "temp_normal",
            "unmatched player silently selected the first dedicated template");
        missingContext.conditionEvaluator = [](std::string_view) { return true; };
        Require(runtime.ResolveLayout(missingContext).empty(), "overlapping template conditions silently selected one variant");
        Require(!interpreter.ValidateWindowSprites("EventWindow", missingContext, message),
            "ambiguous dedicated templates fell back during sprite validation");
        auto invalidTextureContext = japaneseContext;
        invalidTextureContext.textureSize = [&](std::string_view name, int& width, int& height) {
            if (name == "GFX_bg_event_jap") return false;
            return context.textureSize(name, width, height);
        };
        Require(interpreter.FindWindow("EventWindow", invalidTextureContext) == japanese
            && !interpreter.ValidateWindowSprites("EventWindow", invalidTextureContext, message)
            && message.find("temp_jap::EventWindow/Background") != std::string::npos,
            "a broken dedicated texture was silently replaced by the default");
        invalidTextureContext.conditionEvaluator = [](std::string_view) { return false; };
        invalidTextureContext.textureSize = [](std::string_view, int&, int&) { return false; };
        Require(!interpreter.ValidateWindowSprites("EventWindow", invalidTextureContext, message)
            && message.find("temp_normal::EventWindow/Background") != std::string::npos,
            "a broken default texture silently selected a dedicated layout");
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
        Require(title->textSource == "event.rendered_title" && !title->localized,
            "failed binding partially changed an existing window");
        Require(!interpreter.LoadSource("missing_layout.gui", R"(
            guiBindings = { windowBinding = { name = MissingPreview layoutFrom = MissingWindow } }
        )", message) && !interpreter.FindWindow("MissingPreview"), "an unresolved layout created a preview");
        Require(!interpreter.LoadSource("occupied_layout.gui", R"(
            guiBindings = { windowBinding = { name = EventWindow layoutFrom = DecisionPreview } }
        )", message), "a layout instance replaced its source");
        Require(!interpreter.LoadSource("duplicate_binding.gui", R"(
            guiBindings = { windowBinding = { name = EventWindow
                repeatBinding = { name = another_list template = EventOptionButton
                    stepPosition = event_option_offset dataSource = event.options }
            } }
        )", message), "duplicate template instances were accepted");

        gui::GuiInterpreter generic;
        Require(!generic.LoadSource("missing_condition.gui", "bg_event_temp = { guiTypes = {} }", message),
            "conditional template without visible was accepted");
        for (const auto* invalidDefault : {
            "bg_event_temp = { default = yes guiTypes = {} }",
            "bg_event_temp = { name = fallback default = yes visible = other guiTypes = {} }",
            "bg_event_temp = { name = fallback default = maybe guiTypes = {} }",
            "bg_event_temp = { name = fallback default = yes default = yes guiTypes = {} }",
            "bg_event_temp = { name = fallback default = yes guiTypes = {} }"})
            Require(!generic.LoadSource("invalid_default.gui", invalidDefault, message),
                "ambiguous, unnamed or empty default declaration was accepted");
        Require(generic.LoadSource("template_selection.gui", R"(
            bg_event_temp = { name = fallback default = yes guiTypes = {
                windowType = { name = selection iconType = { name = Background spriteType = good } }
            } }
            bg_event_temp = { visible = dedicated guiTypes = {
                windowType = { name = selection iconType = { name = Background spriteType = undefined } }
            } }
            spriteTypes = { spriteType = { name = good texturefile = sample.dds } }
        )", message), message);
        gui::GuiLayoutContext selectionContext;
        selectionContext.conditionEvaluator = [](std::string_view condition) { return condition == "dedicated"; };
        selectionContext.textureSize = [](std::string_view, int& width, int& height) { width = 40; height = 20; return true; };
        const auto* dedicated = generic.FindWindow("selection", selectionContext);
        Require(dedicated && dedicated->layoutVariant == "dedicated" && !dedicated->defaultLayout
            && !generic.ValidateWindowSprites("selection", selectionContext, message),
            "default declaration order or undefined dedicated GFX bypassed strict selection");
        selectionContext.conditionEvaluator = [](std::string_view) { return false; };
        Require(generic.FindWindow("selection", selectionContext)->defaultLayout
            && generic.ValidateWindowSprites("selection", selectionContext, message), message);
        const auto workingTextureSize = selectionContext.textureSize;
        selectionContext.textureSize = {};
        Require(!generic.ValidateWindowSprites("selection", selectionContext, message),
            "sprite validation succeeded without a decoder");
        selectionContext.textureSize = [](std::string_view, int& width, int& height) { width = 0; height = 20; return true; };
        Require(!generic.ValidateWindowSprites("selection", selectionContext, message),
            "sprite validation accepted invalid decoded dimensions");
        selectionContext.textureSize = workingTextureSize;
        const auto originalWindowCount = generic.Windows().size();
        for (const auto* invalidVariant : {
            "bg_event_temp = { name = another default = yes guiTypes = { windowType = { name = selection } } }",
            "bg_event_temp = { visible = dedicated guiTypes = { windowType = { name = selection } } }",
            "guiTypes = { windowType = { name = selection } }"})
            Require(!generic.LoadSource("duplicate_variant.gui", invalidVariant, message)
                && generic.Windows().size() == originalWindowCount
                && generic.FindWindow("selection", selectionContext)->defaultLayout,
                "failed variant registration modified existing default selection");
        gui::GuiInterpreter noDefault;
        Require(noDefault.LoadSource("no_default.gui", R"(
            bg_event_temp = { visible = dedicated guiTypes = { windowType = { name = selection } } }
        )", message), message);
        Require(noDefault.FindWindow("selection", selectionContext) == nullptr,
            "an implicit default was synthesized without a declaration");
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
        Require(generic.LoadSource("positioned_repeat.gui", R"(
            guiTypes = {
                windowType = { name = positioned position = { x = 10 y = 20 } size = { x = 300 y = 200 }
                    guiButtonType = { name = header_button position = { x = 45 y = 5 } size = { x = 20 y = 20 } } }
                windowType = { name = positioned_row size = { x = 180 y = 40 }
                    instantTextBoxType = { name = caption position = { x = 7 y = 3 } maxWidth = 100 maxHeight = 16 } }
                positionType = { name = origin position = { x = 37 y = 45 } }
            }
            guiBindings = { windowBinding = { name = positioned
                repeatBinding = { name = rows template = positioned_row startPosition = origin
                    stepPosition = step dataSource = items }
            } }
        )", message), message);
        const auto repeated = generic.InstantiateListItems("positioned", "rows", 2, genericContext);
        const auto positioned = generic.ResolveWindowLayout("positioned", genericContext);
        const auto* header = gui::HitTestGuiWidgets(positioned, 60, 30);
        Require(header && header->definition->name == "header_button",
            "transparent repeat container intercepted a control above its first row");
        Require(repeated.size() == 2 && repeated[0].rect.x == 47 && repeated[0].rect.y == 65
            && repeated[1].rect.x == 47 && repeated[1].rect.y == 90,
            "repeat binding lost its native start position or offset");
        Require(generic.LoadSource("grid_repeat.gui", R"(
            guiTypes = {
                windowType = { name = grid position = { x = 10 y = 20 } size = { x = 300 y = 200 } }
                guiButtonType = { name = cell size = { x = 42 y = 21 } }
                positionType = { name = column_stride position = { x = 40 y = 0 } }
                positionType = { name = row_boundary position = { x = 156 y = 25 } }
            }
            guiBindings = { windowBinding = { name = grid
                repeatBinding = { name = slots template = cell startPosition = origin
                    stepPosition = column_stride endPosition = row_boundary dataSource = items }
            } }
        )", message), message);
        const auto cells = generic.InstantiateListItems("grid", "slots", 6, genericContext);
        Require(cells.size() == 6 && cells[0].rect.x == 47 && cells[2].rect.x == 127
            && cells[3].rect.x == 47 && cells[3].rect.y == 90 && cells[5].rect.x == 127,
            "horizontal repeat ignored the declared origin, wrap boundary or row stride");
        Require(generic.LoadSource("outside_repeat.gui", R"(
            guiTypes = {
                windowType = { name = schedule position = { x = 10 y = 20 } size = { x = 400 y = 400 } }
                windowType = { name = stamp size = { x = 180 y = 80 } }
                positionType = { name = below position = { x = 9 y = 442 } }
                positionType = { name = stride position = { x = 182 y = 0 } }
            }
            guiBindings = { windowBinding = { name = schedule
                repeatBinding = { name = dates template = stamp startPosition = below
                    stepPosition = stride dataSource = items }
            } }
        )", message), message);
        const auto dates = generic.InstantiateListItems("schedule", "dates", 2, genericContext);
        const auto* schedule = generic.FindWindow("schedule", genericContext);
        Require(dates.size() == 2 && dates[0].rect.x == 19 && dates[1].rect.x == 201
            && dates[0].rect.y == 462 && dates[1].rect.y == 462
            && schedule && schedule->rect.height == 400,
            "horizontal repeat cropped external anchors or changed its uncut parent");
        Require(generic.LoadSource("marker_repeat.gui", R"(
            guiTypes = {
                windowType = { name = plot position = { x = 10 y = 20 } size = { x = 300 y = 200 }
                    overlappingElementsBoxType = { name = members position = { x = 10 y = 110 } size = { x = 60 y = 24 } }
                }
                guiButtonType = { name = marker size = { x = 18 y = 18 } }
                windowType = { name = chip size = { x = 32 y = 24 } }
            }
            guiBindings = { windowBinding = { name = plot
                repeatBinding = { name = points template = marker startPosition = origin
                    markerXSource = offset_x markerYSource = offset_y dataSource = items }
                widgetBinding = { name = members itemTemplate = chip dataSource = items
                    itemFilterField = group itemFilterValueSource = selected_group }
            } }
        )", message), message);
        gui::GuiWindowRuntime plot;
        Require(plot.Bind(generic, "plot"), "marker plot could not be bound");
        gui::GuiListModel samples;
        for (std::uint64_t id = 1; id <= 4; ++id)
        {
            gui::GuiListItem sample;
            sample.id = id;
            sample.fields["group"] = std::string(id == 2 ? "other" : "selected");
            sample.fields["offset_x"] = std::int64_t{-20};
            if (id == 1) sample.fields["offset_y"] = std::int64_t{15};
            if (id == 2) sample.fields["offset_y"] = 21.75;
            if (id == 3) sample.fields["offset_y"] = 1.0e24;
            samples.items.push_back(std::move(sample));
        }
        auto plotContext = genericContext;
        plotContext.textResolver = [](std::string_view key) { return key == "selected_group" ? "selected" : ""; };
        const auto points = plot.BuildListRuntimeLayout("points", samples, {}, {}, plotContext);
        const auto members = plot.BuildListRuntimeLayout("members", samples, {}, {}, plotContext);
        Require(points.items.size() == 2 && points.items.front().rect.x == 27 && points.items.front().rect.y == 80
            && points.items.back().rect.y == 87
            && points.maximumScroll == 0, "marker origin, negative offset or missing-coordinate handling failed");
        Require(members.items.size() == 3 && members.items[1].itemId == 3 && members.items[1].rect.x == 34
            && members.items.back().rect.x == 48 && members.items.back().rect.y == 130 && members.maximumScroll == 0,
            "overlap strip lost its filtered identity, horizontal spacing or last visible item");
        Require(!generic.LoadSource("missing_start.gui", R"(
            guiBindings = { windowBinding = { name = independent
                repeatBinding = { name = invalid_rows template = positioned_row startPosition = absent
                    stepPosition = step dataSource = items }
            } }
        )", message) && message.find("missing start position") != std::string::npos,
            "repeat binding silently ignored an unresolved start position");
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
