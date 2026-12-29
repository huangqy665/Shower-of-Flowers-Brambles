#include "desktop_gui.hpp"
#include "desktop_gui_paint.hpp"

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <new>
#include <set>
#include <unordered_set>

namespace dillen::desktop {
namespace {

namespace gui = presentation::gui;
using namespace detail;
using Action = gui::GuiActionContext;
using Callback = std::function<void(const Action&)>;

fs::path ArtRoot(const std::vector<presentation_contract::PresentationAsset>& assets)
{
    fs::path result = ".";
    for (const auto& asset : assets)
        if (asset.kind == "desktop_view")
        {
            const auto path = asset.properties.find("gui_asset_root");
            if (path != asset.properties.end()) result = fs::u8path(path->second);
        }
    return result;
}


void Route(std::vector<Action>& output, const WindowFrame& frame, const std::vector<gui::GuiActionEvent>& events,
    int x, int y, const Widget* oldHover = nullptr, bool allowClick = true)
{
    gui::GuiLuaActionBridge bridge;
    const ListSlot* list = nullptr;
    bridge.SetInvoker([&](std::string_view, const Action& action) {
        auto routed = action;
        if (list)
        {
            routed.listDataSource = list->dataSource;
            routed.listDataBinding = list->dataBinding;
        }
        output.push_back(std::move(routed));
        return true;
    });
    for (auto event : events)
    {
        if (!allowClick && event.phase == gui::GuiActionPhase::Click) continue;
        if (oldHover && event.phase == gui::GuiActionPhase::HoverLeave) event.widget = oldHover;
        if (event.widget && event.widget->listIndex >= 0 && !event.hasItemId)
        {
            event.hasItemId = true;
            event.itemId = event.widget->listItemId;
        }
        list = event.widget ? frame.ListSource(*event.widget) : nullptr;
        bridge.Dispatch(frame.state->runtime.Name(), event, x, y);
    }
}

const Widget* Focused(const WindowFrame& frame)
{
    for (const auto& widget : frame.pixels)
        if (widget.definition == frame.input.focusedDefinition && !frame.input.focusedKey.empty()
            && gui::GuiInputWidgetKey(widget) == frame.input.focusedKey) return &widget;
    return nullptr;
}

int CoverBottom(const WindowFrame& frame, std::size_t index, const Viewport& viewport)
{
    const auto& widget = frame.pixels[index];
    const auto& definition = *widget.definition;
    if (frame.painted[index] || Control(widget) || HasTooltip(definition)) return viewport.height;
    if (widget.depth != 0 || widget.listIndex >= 0 || !definition.moveable || definition.fullScreen) return 0;
    return definition.dragHeight <= 0 ? viewport.height : viewport.Pixel(frame.logical[index].rect.y + definition.dragHeight);
}

struct Cover
{
    Rect rect;
    bool wheelOnly = false;
};

void AddWidgetCover(std::vector<Cover>& covers, const Widget& widget, Rect clip)
{
    if (!widget.visible || !(widget.opacity > 0) || !Area(widget.rect)) return;
    if (widget.hasClipRect) clip = Intersect(clip, widget.clipRect);
    if (!Area(clip)) return;
    if (!Transformed(widget.transform))
    {
        const auto rect = Intersect(clip, widget.rect);
        if (Area(rect)) covers.push_back({rect});
        return;
    }

    if (std::abs(widget.transform.scaleX) < 0.000001f || std::abs(widget.transform.scaleY) < 0.000001f) return;
    const auto bounds = Bounds(widget);
    const auto area = Intersect(clip, {bounds.x - 1, bounds.y - 1, bounds.width + 2, bounds.height + 2});
    if (!Area(area)) return;
    const int end = area.x + area.width;
    Rect span{};
    for (int row = area.y; row < area.y + area.height; ++row)
    {
        const auto inside = [&](int column) { return Contains(widget, column, row); };
        int left = area.x, right = end;
        if (span.width && inside(span.x + span.width / 2))
        {
            left = span.x;
            right = span.x + span.width;
        }
        while (left > area.x && inside(left - 1)) --left;
        while (right < end && inside(right)) ++right;
        while (left < right && !inside(left)) ++left;
        while (left < right && !inside(right - 1)) --right;
        if (left == right) continue;
        if (span.x == left && span.width == right - left && span.y + span.height == row)
            ++span.height;
        else
        {
            if (Area(span)) covers.push_back({span});
            span = {left, row, right - left, 1};
        }
    }
    if (Area(span)) covers.push_back({span});
}

std::vector<Cover> WindowCovers(const WindowFrame& frame, const Viewport& viewport)
{
    std::vector<Cover> covers;
    covers.reserve(frame.pixels.size());
    std::unordered_set<const gui::WidgetDefinition*> listBoxes;
    for (std::size_t index = 0; index < frame.pixels.size(); ++index)
    {
        const auto& widget = frame.pixels[index];
        if (widget.definition->type == Type::ListBox) listBoxes.insert(widget.definition);
        auto clip = viewport.Screen();
        clip.height = std::min(clip.height, CoverBottom(frame, index, viewport));
        if (clip.height > 0) AddWidgetCover(covers, widget, clip);
    }
    for (const auto& slot : frame.lists)
    {
        if (!slot.enabled || slot.maximum <= 0 || !listBoxes.count(slot.definition)) continue;
        if (Area(slot.area)) covers.push_back({slot.area, true});
        if (Area(slot.scrollbar)) covers.push_back({slot.scrollbar, true});
    }
    return covers;
}

}

struct DesktopGui::Impl
{
    presentation::GuiAssetCatalog assets;
    const gui::GuiInterpreter& interpreter;
    gui::GuiBackend& renderer;
    detail::GuiTextures textures;
    detail::GuiFonts fonts;
    std::vector<DesktopImage> images;
    std::vector<DesktopOrientedGlyph> orientedGlyphs;
    detail::LabelLayer labels;
    struct Layer
    {
        detail::GuiPaint::Layer buffer;
        std::optional<std::vector<Cover>> covers;
        bool animated = false;
    };
    std::vector<Layer> layers;
    detail::GuiPaint::Layer labelLayer;
    gui::GuiVertexBuffer combined;
    std::size_t mapVertexCount = 0;
    std::uint64_t coverRevision = 0;
    std::uint64_t lastRevision = 0;
    bool labelsDirty = true, tooltipDirty = false;
    std::set<std::string> dirtyWindows;
    std::string labelDiagnostic;
    std::map<std::string, WindowState> states;
    std::set<std::string> preloaded;
    std::vector<WindowFrame> windows;
    Viewport viewport;
    gui::GuiEventRouter router;
    std::string capture, hover, focus, secondaryCapture;
    const gui::WidgetDefinition* listCapture = nullptr;
    int thumbAnchor = -1;
    bool captured = false;
    bool pointerKnown = false;
    int pointerX = -1, pointerY = -1;
    TooltipState tooltip;
    gui::WidgetDefinition surfaceTooltip;
    std::string shownTooltip;
    gui::GuiRect textArea{};
    std::chrono::steady_clock::time_point opened = std::chrono::steady_clock::now();

    Impl(const presentation::GuiAssetCatalog& catalog, const std::vector<presentation_contract::PresentationAsset>& declarations,
        const fs::path& root, gui::GuiBackend& backend) : assets(catalog), interpreter(assets.Interpreter()), renderer(backend),
        textures(interpreter, renderer, root, ArtRoot(declarations)), fonts(textures, declarations, interpreter)
    {
        for (const auto& asset : declarations)
        {
            if (asset.kind != "desktop_view") continue;
            const auto source = asset.properties.find("surface_tooltip");
            if (source == asset.properties.end()) continue;
            surfaceTooltip.name = source->second;
            surfaceTooltip.tooltipSource = source->second;
            surfaceTooltip.localizeTooltip = false;
            const auto condition = asset.properties.find("surface_tooltip_when");
            if (condition != asset.properties.end()) surfaceTooltip.visibleWhen = condition->second;
        }
        for (const auto& window : interpreter.Windows())
        {
            auto [entry, inserted] = states.try_emplace(window.name);
            if (inserted && !entry->second.runtime.Bind(interpreter, window.name))
                throw std::runtime_error("cannot bind native GUI window: " + window.name);
        }
    }

    WindowFrame* Find(std::string_view name)
    {
        const auto found = std::find_if(windows.begin(), windows.end(), [&](const auto& window) { return window.state->runtime.Name() == name; });
        return found == windows.end() ? nullptr : &*found;
    }

    struct Hit { const WindowFrame* frame = nullptr; const Widget* cover = nullptr; };

    Hit At(int x, int y, bool wheel = false) const
    {
        if (!Inside(viewport.Screen(), x, y)) return {};
        for (auto frame = windows.rbegin(); frame != windows.rend(); ++frame)
            for (std::size_t next = frame->pixels.size(); next > 0; --next)
            {
                const auto& widget = frame->pixels[next - 1];
                if (wheel && frame->WheelOverList(widget, x, y)) return {&*frame, &widget};
                if (!Contains(widget, x, y)) continue;
                if (y < CoverBottom(*frame, next - 1, viewport)) return {&*frame, &widget};
            }
        return {};
    }

    const Widget* UpdateTooltip(const Hit& hit)
    {
        const auto* target = hit.frame ? hit.frame->TooltipAt(pointerX, pointerY) : nullptr;
        if (!target || hit.frame->captions.at(target->order).tooltip.empty())
        {
            tooltip.Clear();
            shownTooltip.clear();
            return nullptr;
        }
        const bool ready = tooltip.Update(hit.frame->state->runtime.Name(), target, TooltipState::Clock::now());
        if (!ready || shownTooltip != hit.frame->captions.at(target->order).tooltip) shownTooltip.clear();
        return ready ? target : nullptr;
    }

    bool WantsText()
    {
        const auto* active = Find(focus);
        return active && router.WantsTextInput(active->input);
    }

    bool Preload(const std::vector<std::string>& names, std::string& message)
    {
        message.clear();
        std::vector<std::string> pending;
        for (const auto& name : names)
            if (!preloaded.count(name)) pending.push_back(name);
        if (pending.empty()) return true;
        std::set<std::string> loaded;
        const auto file = [&](const std::string& name) {
            int width = 0, height = 0;
            if (name.empty() || textures.File(name, width, height).empty())
                throw std::runtime_error("missing native GUI static texture: " + name);
        };
        const auto resource = [&](const std::string& name) {
            if (name.empty() || !loaded.insert(name).second) return;
            if (interpreter.FindChart(name)) return;
            if (const auto* bar = interpreter.FindProgressBar(name))
            {
                if (!bar->textureFile1.empty()) file(bar->textureFile1);
                if (!bar->textureFile2.empty()) file(bar->textureFile2);
                if (bar->textureFile1.empty() != bar->textureFile2.empty())
                    throw std::runtime_error("incomplete native GUI progress texture pair: " + name);
            }
            else if (const auto* sprite = interpreter.FindSprite(name))
            {
                int width = 0, height = 0;
                if (!textures.Size(name, width, height))
                    throw std::runtime_error("missing native GUI static sprite: " + name + " -> " + sprite->textureFile.generic_string());
                if (!sprite->maskFile.empty()) file(sprite->maskFile);
                else if (!sprite->effectFile.empty())
                {
                    gui::GuiColourEffect effect;
                    textures.Effect(*sprite, gui::GuiVisualState::Up, effect);
                }
            }
            else if (const auto* map = interpreter.FindIndexedMap(name)) file(map->textureFile.generic_string());
            else if (name.find_first_of("/\\") != std::string::npos || fs::u8path(name).has_extension()) file(name);
            else throw std::runtime_error("unregistered native GUI static resource: " + name);
        };
        if (HasTooltip(surfaceTooltip))
        {
            Widget surface;
            surface.definition = &surfaceTooltip;
            resource(TooltipDefinitionOf(interpreter, surface).spriteName);
        }
        for (const auto* definition : StaticGuiDefinitions(interpreter, pending))
        {
            std::vector<std::string> dependencies{definition->frameSpriteName,
                definition->pressedSpriteName, definition->tooltipSpriteName, definition->progressResourceName,
                definition->indexedMapResourceName, definition->markerActionSpriteName};
            if (HasStaticSprite(interpreter, *definition)) dependencies.push_back(definition->spriteName);
            if (HasTooltip(*definition))
            {
                try
                {
                    Widget widget;
                    widget.definition = definition;
                    dependencies.push_back(TooltipDefinitionOf(interpreter, widget).spriteName);
                }
                catch (const std::bad_alloc&) { throw; }
                catch (const std::exception& error)
                {
                    std::cerr << "DESKTOP_GUI_PRELOAD_WARNING " << definition->name << ": " << error.what() << std::endl;
                }
            }
            for (const auto& name : dependencies)
                try { resource(name); }
                catch (const std::bad_alloc&) { throw; }
                catch (const std::exception& error)
                {
                    std::cerr << "DESKTOP_GUI_PRELOAD_WARNING " << definition->name << ": " << error.what() << std::endl;
                }
        }
        preloaded.insert(pending.begin(), pending.end());
        return true;
    }

    void SyncText()
    {
        textArea = {};
        if (!WantsText()) return;
        const auto* target = Focused(*Find(focus));
        if (target) textArea = Bounds(*target);
    }

    bool NeedsRedraw(int width, int height, std::uint64_t revision) const
    {
        if (!revision || lastRevision != revision || width != viewport.width || height != viewport.height
            || labelsDirty || tooltipDirty || !dirtyWindows.empty()) return true;
        if (tooltip.definition && shownTooltip.empty() && TooltipState::Clock::now() - tooltip.entered
            >= std::chrono::milliseconds(tooltip.definition->tooltipDelayMilliseconds)) return true;
        return std::any_of(layers.begin(), layers.end(), [](const auto& layer) { return layer.animated; });
    }

    void Append(const gui::GuiVertexBuffer& buffer)
    {
        const auto first = combined.VertexCount();
        combined.vertices.insert(combined.vertices.end(), buffer.vertices.begin(), buffer.vertices.end());
        for (const auto& batch : buffer.batches)
        {
            combined.batches.push_back(batch);
            combined.batches.back().firstVertex += first;
        }
    }

    void Draw(const std::vector<std::string>& names, Layout layout, int width, int height, std::uint64_t revision)
    {
        if (width <= 0 || height <= 0) throw std::runtime_error("native GUI requires a positive framebuffer size");
        Viewport next(width, height, layout);
        layout.textureSize = [this](auto name, int& wide, int& high) { return textures.Size(name, wide, high); };
        layout.measureText = [this, source = fonts.Source()](const auto& text) {
            return gui::MeasureHorizontalGuiText(text, interpreter, source);
        };
        const auto time = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - opened).count();
        detail::GuiPaint paint(interpreter, textures, fonts, next, static_cast<std::uint64_t>(time));
        std::string diagnostic;
        const bool resized = viewport.width != width || viewport.height != height;
        if (labelsDirty || resized || !revision)
        {
            paint.OrientedGlyphs(orientedGlyphs);
            paint.Labels(labels, diagnostic);
            paint.Images(images);
            labelLayer = paint.FinishLayer();
        }
        if (!diagnostic.empty() && diagnostic != labelDiagnostic)
        {
            std::clog << "native GUI labels: " << diagnostic << std::endl;
            labelDiagnostic = std::move(diagnostic);
        }
        if (resized || !revision || lastRevision != revision)
        {
            std::vector<WindowFrame> drawn;
            std::vector<Layer> fresh;
            drawn.reserve(names.size());
            std::set<std::string> seen;
            for (const auto& name : names)
            {
                if (!seen.insert(name).second) continue;
                const auto* definition = interpreter.FindWindow(name, layout);
                if (!definition) throw std::runtime_error("undeclared or ambiguous native GUI window: " + name);
                if (!definition->visible || definition->opacity <= 0 || (!definition->visibleWhen.empty()
                    && layout.conditionEvaluator && !layout.conditionEvaluator(definition->visibleWhen))) continue;
                auto& state = states.at(name);
                auto& frame = drawn.emplace_back();
                frame.state = &state;
                if (auto* previous = Find(name))
                {
                    frame.input = previous->input;
                    frame.boundEdits = previous->boundEdits;
                }
                frame.LayoutWindow(layout, next);
                paint.Window(frame, layout);
                auto& layer = fresh.emplace_back();
                layer.animated = paint.Animated();
                layer.buffer = paint.FinishLayer();
            }
            const auto oldTop = windows.empty() ? std::string{} : windows.back().state->runtime.Name();
            viewport = next;
            windows.swap(drawn);
            layers.swap(fresh);
            ++coverRevision;
            if (!Find(focus)) focus.clear();
            if (!Find(hover)) hover.clear();
            if (!windows.empty())
            {
                auto& top = windows.back();
                const auto& name = top.state->runtime.Name();
                auto previous = std::find_if(drawn.begin(), drawn.end(), [&](const auto& frame) { return frame.state == top.state; });
                const bool newTop = name != oldTop;
                if (newTop)
                {
                    if (auto* old = Find(focus); old && old != &top) router.SetFocus(old->pixels, old->input, nullptr);
                    focus = name;
                }
                if ((newTop || top.input.focusedKey.empty()) && top.boundEdits.size() == 1
                    && (newTop || previous == drawn.end() || previous->boundEdits.empty()))
                {
                    const auto& key = top.boundEdits.begin()->first;
                    for (const auto& widget : top.pixels)
                        if (widget.definition->type == Type::EditBox && gui::GuiInputWidgetKey(widget) == key
                            && router.SetFocus(top.pixels, top.input, &widget)) { focus = name; break; }
                }
            }
            if (captured && !Find(capture))
            {
                listCapture = nullptr;
                captured = false;
                const auto old = states.find(capture);
                if (old != states.end()) old->second.runtime.EndMove();
                capture.clear();
            }
        }
        else
        {
            for (std::size_t index = 0; index < windows.size(); ++index)
            {
                auto& frame = windows[index];
                auto& layer = layers[index];
                if (!layer.animated && !dirtyWindows.count(frame.state->runtime.Name())) continue;
                WindowFrame replacement;
                replacement.state = frame.state;
                replacement.input = frame.input;
                replacement.boundEdits = frame.boundEdits;
                replacement.LayoutWindow(layout, next);
                paint.Window(replacement, layout);
                layer.animated = paint.Animated();
                layer.buffer = paint.FinishLayer();
                frame = std::move(replacement);
                layer.covers.reset();
                ++coverRevision;
            }
        }
        shownTooltip.clear();
        const auto hit = pointerKnown && !captured ? At(pointerX, pointerY) : Hit{};
        const auto* target = UpdateTooltip(hit);
        Widget surface;
        if (target) shownTooltip = hit.frame->captions.at(target->order).tooltip;
        else if (!hit.frame && pointerKnown && !captured && Inside(viewport.Screen(), pointerX, pointerY)
            && HasTooltip(surfaceTooltip) && (surfaceTooltip.visibleWhen.empty()
                || (layout.conditionEvaluator && layout.conditionEvaluator(surfaceTooltip.visibleWhen))))
        {
            surface.definition = &surfaceTooltip;
            surface.rect = {pointerX, pointerY, 1, 1};
            shownTooltip = TooltipTextOf(surface, layout);
            target = &surface;
        }
        if (!shownTooltip.empty()) paint.Tooltip(*target, shownTooltip, pointerX, pointerY);
        combined.vertices.clear();
        combined.batches.clear();
        paint.FlushFonts();
        Append(paint.Vertices(labelLayer));
        mapVertexCount = combined.VertexCount();
        for (auto& layer : layers) Append(paint.Vertices(layer.buffer));
        if (!shownTooltip.empty())
        {
            auto overlay = paint.FinishLayer();
            Append(paint.Vertices(overlay));
        }
        paint.Submit(renderer, combined);
        lastRevision = revision;
        labelsDirty = tooltipDirty = false;
        dirtyWindows.clear();
        SyncText();
    }

    bool Keyboard(const DesktopGuiInput& input, std::vector<Action>& output)
    {
        auto* active = Find(focus);
        if (!active && !windows.empty()) active = &windows.back();
        if (!active) return false;
        dirtyWindows.insert(active->state->runtime.Name());
        bool consumed = false;
        const auto apply = [&](const gui::GuiKeyboardResult& result) {
            consumed |= result.consumed;
            if (result.focusChanged) focus = active->input.focusedKey.empty() ? std::string{} : active->state->runtime.Name();
            Route(output, *active, result.actions, input.mouseX, input.mouseY);
            const auto* target = Focused(*active);
            if ((!result.textChanged && !result.submitted) || !result.actions.empty() || !target) return;
            Action action;
            action.windowName = active->state->runtime.Name(); action.widgetName = target->definition->name;
            action.listName = target->listName; action.listIndex = target->listIndex;
            action.hasListItemId = target->listIndex >= 0; action.listItemId = target->listItemId;
            if (const auto* list = active->ListSource(*target))
            {
                action.listDataSource = list->dataSource;
                action.listDataBinding = list->dataBinding;
            }
            action.mouseX = input.mouseX; action.mouseY = input.mouseY;
            action.parameters["target"] = target->definition->textSource;
            action.parameters["text"] = result.text;
            if (result.submitted && !target->definition->actions.onClick.empty())
            {
                action.phase = "click"; action.action = target->definition->actions.onClick; action.functionName = action.action;
            }
            else
            {
                action.fallbackOperation = result.submitted ? "text_submit" : "text_changed";
                action.phase = action.fallbackOperation;
            }
            output.push_back(std::move(action));
        };
        bool textProcessed = false;
        const auto commitText = [&] {
            if (!textProcessed)
                for (const auto& text : input.textInput) apply(router.ProcessTextInput(active->pixels, active->input, text));
            textProcessed = true;
        };
        for (const auto& key : input.keysPressed)
        {
            const auto& event = key;
            if (event.key == gui::GuiKey::Enter && router.WantsTextInput(active->input)) commitText();
            apply(router.ProcessKey(active->pixels, active->input, event));
        }
        commitText();
        if (input.hasPreedit)
            apply(router.ProcessTextEditing(active->pixels, active->input,
                input.preedit, input.preeditStart, input.preeditLength));
        SyncText();
        return consumed;
    }

    bool ScrollList(const DesktopGuiInput& input, WindowFrame* active)
    {
        if (input.pressed && active && !captured)
        {
            for (auto slot = active->lists.rbegin(); slot != active->lists.rend(); ++slot)
            {
                if (!slot->enabled || !Area(slot->track) || !Inside(slot->scrollbar, input.mouseX, input.mouseY)) continue;
                listCapture = slot->definition;
                captured = true;
                capture = active->state->runtime.Name();
                auto& state = active->state->lists.at(listCapture);
                state.wheelRemainder = 0;
                const int mouse = input.mouseY;
                thumbAnchor = -1;
                if (Inside(slot->thumb, input.mouseX, mouse)) thumbAnchor = mouse - slot->thumb.y;
                else
                {
                    const int amount = Inside(slot->track, input.mouseX, mouse) ? slot->definition->rect.height : slot->step;
                    const int delta = mouse < slot->thumb.y ? -amount : amount;
                    state.scroll.scrollOffset = static_cast<int>(std::clamp<std::int64_t>(
                        std::int64_t(state.scroll.scrollOffset) + delta, 0, slot->maximum));
                }
                break;
            }
        }
        if (!listCapture) return false;
        if (auto* owner = Find(capture); owner && thumbAnchor >= 0 && (input.leftDragged || input.released))
        {
            for (const auto& slot : owner->lists)
            {
                const int travel = slot.track.height - slot.thumb.height;
                if (slot.definition != listCapture || travel <= 0) continue;
                const auto position = std::clamp(input.mouseY - thumbAnchor - slot.track.y, 0, travel);
                owner->state->lists.at(listCapture).scroll.scrollOffset =
                    static_cast<int>(std::lround(double(position) * slot.maximum / travel));
                dirtyWindows.insert(capture);
                break;
            }
        }
        if (input.released)
        {
            capture.clear();
            captured = false;
            listCapture = nullptr;
        }
        return true;
    }

    bool Pointer(const DesktopGuiInput& input, std::vector<Action>& output)
    {
        const int x = input.mouseX, y = input.mouseY;
        if (!shownTooltip.empty() && (x != pointerX || y != pointerY || input.pressed || input.released
            || input.secondaryPressed || input.secondaryReleased || input.leftDragged || input.wheel))
            tooltipDirty = true;
        pointerKnown = true;
        pointerX = x; pointerY = y;
        const auto hit = At(x, y, input.wheel && !input.pressed && !input.released);
        UpdateTooltip(captured || input.pressed || input.released || input.wheel || input.leftDragged ? Hit{} : hit);
        auto* active = hit.frame ? Find(hit.frame->state->runtime.Name()) : nullptr;
        if (input.pressed || input.released || input.wheel || input.leftDragged || input.secondaryPressed || input.secondaryReleased)
        {
            if (active) dirtyWindows.insert(active->state->runtime.Name());
            if (!capture.empty()) dirtyWindows.insert(capture);
            if (!secondaryCapture.empty()) dirtyWindows.insert(secondaryCapture);
            if (input.pressed && !focus.empty()) dirtyWindows.insert(focus);
        }
        if (ScrollList(input, active)) return true;
        const auto* front = active ? FrontControl(*active, x, y) : nullptr;
        const bool disabled = front && !front->enabled;
        if ((input.pressed || input.released) && std::getenv("DILLEN_DESKTOP_TRACE_INPUT") != nullptr)
            std::clog << "DESKTOP_POINTER " << (input.pressed ? "press " : "release ") << x << "," << y
                << " window=" << (active ? active->state->runtime.Name() : std::string{})
                << " target=" << (front ? front->definition->name : std::string{}) << " enabled=" << !disabled
                << " captured=" << captured << std::endl;
        const bool consumed = captured || active != nullptr;
        if (input.secondaryPressed || input.secondaryReleased)
        {
            UpdateTooltip({});
            if (input.secondaryPressed) secondaryCapture = active && !disabled && !captured ? active->state->runtime.Name() : std::string{};
            auto* owner = Find(secondaryCapture);
            if (owner)
            {
                const bool valid = owner == active && !disabled && !captured;
                Route(output, *owner, router.ProcessSecondaryButton(owner->pixels, owner->input,
                    valid ? x : -1, valid ? y : -1, input.secondaryPressed), x, y);
            }
            if (input.secondaryReleased) secondaryCapture.clear();
            return consumed || owner != nullptr;
        }
        const auto move = [&](WindowFrame& frame, int px, int py) {
            const auto key = frame.input.hoveredKey;
            const auto old = frame.input.hoveredSnapshot;
            Route(output, frame, router.ProcessMove(frame.pixels, frame.input, px, py), x, y, &old);
            if (key != frame.input.hoveredKey) dirtyWindows.insert(frame.state->runtime.Name());
        };
        if (auto* old = Find(hover); old && old != active) move(*old, -1, -1);
        if (active) move(*active, disabled ? -1 : x, disabled ? -1 : y);
        hover = active ? active->state->runtime.Name() : std::string{};
        if (input.pressed)
        {
            if (auto* old = Find(capture)) old->state->runtime.EndMove();
            if (auto* old = Find(focus); old && old != active) router.SetFocus(old->pixels, old->input, nullptr);
            capture = hover; captured = active != nullptr; focus = hover;
            if (active)
            {
                auto& window = active->state->runtime;
                const bool mayMove = !front || (!HasActions(*front->definition) && front->listIndex < 0
                    && (front->definition->type == Type::Button || front->definition->type == Type::Window));
                const bool moving = !disabled && mayMove && window.BeginMove(active->logical, viewport.Logical(x), viewport.Logical(y));
                Route(output, *active, router.ProcessPress(active->pixels, active->input,
                    disabled || moving ? -1 : x, disabled || moving ? -1 : y), x, y);
            }
            SyncText();
        }
        if (auto* owner = Find(capture); captured && owner)
        {
            auto& window = owner->state->runtime;
            if (window.IsMoving() && (input.leftDragged || input.released))
                window.MoveTo(viewport.Logical(x), viewport.Logical(y));
            else if (input.leftDragged)
                Route(output, *owner, router.ProcessDragMove(owner->pixels, owner->input, x, y), x, y);
            if (input.released)
            {
                const bool match = active == owner && !disabled && (!front || SameWidget(*front, owner->input.pressedSnapshot));
                Route(output, *owner, router.ProcessRelease(owner->pixels, owner->input, x, y), x, y, nullptr, match);
                window.EndMove();
            }
        }
        if (input.released) { capture.clear(); captured = false; }
        if (active && input.wheel && std::isfinite(input.wheel))
        {
            const auto* wheelTarget = hit.cover && (hit.cover->listSlot || hit.cover->definition->type == Type::ListBox)
                ? hit.cover : front;
            for (auto slot = active->lists.rbegin(); slot != active->lists.rend(); ++slot)
            {
                const bool onBar = Inside(slot->scrollbar, x, y);
                if (!Inside(slot->area, x, y) && !onBar) continue;
                if (wheelTarget && wheelTarget->listSlot && wheelTarget->listSlot != slot->definition) continue;
                if (wheelTarget && wheelTarget->definition->type == Type::ListBox && wheelTarget->definition != slot->definition) continue;
                if (wheelTarget && wheelTarget->definition->type == Type::ScrollBar && wheelTarget->definition != slot->scrollbarDefinition) continue;
                if (!onBar && wheelTarget && !wheelTarget->listSlot && wheelTarget->definition != slot->definition) break;
                if (!slot->enabled) break;
                auto& state = active->state->lists.at(slot->definition);
                const double amount = std::clamp(state.wheelRemainder - input.wheel * slot->step, -double(slot->maximum), double(slot->maximum));
                const int whole = static_cast<int>(amount);
                state.wheelRemainder = amount - whole;
                state.scroll.scrollOffset = static_cast<int>(std::clamp(double(state.scroll.scrollOffset) + whole, 0., double(slot->maximum)));
                break;
            }
        }
        return consumed;
    }

    bool Locate(std::string_view window, std::string_view name, std::string_view list, int index, int& x, int& y) const
    {
        for (auto frame = windows.rbegin(); frame != windows.rend(); ++frame)
        {
            if (!window.empty() && frame->state->runtime.Name() != window) continue;
            for (std::size_t count = frame->pixels.size(); count; --count)
            {
                const auto& widget = frame->pixels[count - 1];
                if ((!name.empty() && widget.definition->name != name) || widget.listName != list
                    || (index >= 0 && widget.listIndex != index)) continue;
                if (name.empty() && list.empty() && widget.depth != 0) continue;
                const bool handle = widget.depth == 0 && widget.listIndex < 0 && widget.definition->moveable && !widget.definition->fullScreen;
                if (!frame->painted[count - 1] && !Control(widget) && !handle && widget.definition->type != Type::Window) continue;
                auto area = Bounds(widget);
                if (handle && widget.definition->dragHeight > 0)
                    area = Intersect(area, viewport.Pixels({frame->logical[count - 1].rect.x, frame->logical[count - 1].rect.y,
                        frame->logical[count - 1].rect.width, widget.definition->dragHeight}));
                if (std::getenv("DILLEN_DESKTOP_TRACE_LAYOUT"))
                {
                    const int centerX = area.x + area.width / 2, centerY = area.y + area.height / 2;
                    const auto hit = At(centerX, centerY);
                    const auto* front = hit.frame ? FrontControl(*hit.frame, centerX, centerY) : nullptr;
                    std::clog << "DESKTOP_LOCATE " << window << '/' << name << " bounds=" << area.x << ',' << area.y
                        << ',' << area.width << ',' << area.height << " enabled=" << widget.enabled
                        << " front=" << (hit.frame ? hit.frame->state->runtime.Name() : std::string{}) << '/'
                        << (front ? front->definition->name : std::string{}) << " condition=" << widget.definition->enabledWhen << std::endl;
                }
                if (!Area(area)) continue;
                std::vector<Rect> remaining{area};
                while (!remaining.empty())
                {
                    const auto region = remaining.back(); remaining.pop_back();
                    const int px = region.x + region.width / 2, py = region.y + region.height / 2;
                    const auto hit = At(px, py);
                    const Widget* obstacle = nullptr;
                    if (Contains(widget, px, py) && hit.frame == &*frame)
                    {
                        const auto* front = FrontControl(*frame, px, py);
                        if (Control(widget) && front != &widget) obstacle = front;
                        else if (handle && front && front != &widget) obstacle = front;
                        else if (Control(widget) || handle || widget.definition->type == Type::Window || hit.cover == &widget)
                        { x = px; y = py; return true; }
                        else obstacle = hit.cover;
                    }
                    else if (hit.frame != &*frame) obstacle = hit.cover;
                    if (!obstacle && !Transformed(widget.transform)) continue;
                    const auto add = [&](Rect part) { if (Area(part)) remaining.push_back(part); };
                    if (obstacle && !Transformed(obstacle->transform))
                    {
                        const auto blocked = Intersect(region, Bounds(*obstacle));
                        if (!Area(blocked)) continue;
                        const int right = blocked.x + blocked.width, bottom = blocked.y + blocked.height;
                        add({region.x, region.y, region.width, blocked.y - region.y});
                        add({region.x, bottom, region.width, region.y + region.height - bottom});
                        add({region.x, blocked.y, blocked.x - region.x, blocked.height});
                        add({right, blocked.y, region.x + region.width - right, blocked.height});
                    }
                    else if (region.width >= region.height && region.width > 1)
                    {
                        add({region.x, region.y, px - region.x, region.height});
                        add({px, region.y, region.x + region.width - px, region.height});
                    }
                    else if (region.height > 1)
                    {
                        add({region.x, region.y, region.width, py - region.y});
                        add({region.x, py, region.width, region.y + region.height - py});
                    }
                }
            }
        }
        return false;
    }
};

DesktopGui::DesktopGui() = default;
DesktopGui::~DesktopGui() = default;
void DesktopGui::Close() { impl_.reset(); }

bool DesktopGui::Open(const presentation::GuiAssetCatalog& catalog,
    const std::vector<presentation_contract::PresentationAsset>& assets, const fs::path& contentRoot, std::string& message,
    gui::GuiBackend& backend)
{
    try
    {
        auto candidate = std::make_unique<Impl>(catalog, assets, contentRoot, backend);
        impl_ = std::move(candidate);
        message.clear();
        return true;
    }
    catch (const std::exception& error) { message = error.what(); return false; }
}

bool DesktopGui::Preload(const std::vector<std::string>& windows, std::string& message)
{
    if (!impl_) { message = "native GUI is not open"; return false; }
    try { return impl_->Preload(windows, message); }
    catch (const std::exception& error) { message = error.what(); return false; }
}

DesktopGlyphRun DesktopGui::BitmapRun(const std::string& style, const std::string& text)
{
    DesktopGlyphRun run;
    if (!impl_ || text.empty()) return run;
    const auto* declaration = impl_->interpreter.FindBitmapFont(style);
    const auto source = impl_->fonts.Source(detail::GuiFonts::BitmapInk::Native);
    if (!declaration || !source.face(declaration->fontName, run.texture, run.metrics))
        throw std::runtime_error("missing native bitmap font: " + style);
    if (const auto* space = source.glyph(run.texture, U' ')) run.space = space->advance;
    std::size_t cursor = 0;
    while (cursor < text.size())
    {
        auto code = gui::DecodeGuiUtf8(text, cursor);
        if (declaration->effect)
        {
            if ((code >= U'a' && code <= U'z') || (code >= 0xe0 && code <= 0xfe && code != 0xf7)) code -= 32;
            else if (code == 0x161 || code == 0x153 || code == 0x17e) --code;
            else if (code == 0xff) code = 0x178;
        }
        const auto* glyph = source.glyph(run.texture, code);
        if (!glyph) return {};
        run.glyphs.push_back(*glyph);
    }
    return run;
}

void DesktopGui::SetOrientedGlyphs(std::vector<DesktopOrientedGlyph> glyphs)
{
    if (!impl_ || (impl_->orientedGlyphs.empty() && glyphs.empty())) return;
    impl_->orientedGlyphs = std::move(glyphs);
    impl_->labelsDirty = true;
}

void DesktopGui::SetImages(std::vector<DesktopImage> images)
{
    if (!impl_ || impl_->images == images) return;
    impl_->images = std::move(images);
    impl_->labelsDirty = true;
}

void DesktopGui::SetLabels(const std::vector<DesktopLabel>& labels, const std::string& font, const std::string& fallbackFont,
    int pixels, int padding, int maxLabels, int placeholderX, int placeholderY, double opacity)
{
    if (!impl_) return;
    impl_->labelsDirty = true;
    auto& layer = impl_->labels;
    layer.candidates = labels;
    layer.font = font;
    layer.fallbackFont = fallbackFont;
    layer.pixels = pixels;
    layer.padding = padding;
    layer.maxLabels = maxLabels;
    layer.placeholderX = placeholderX;
    layer.placeholderY = placeholderY;
    layer.opacity = opacity;
}

bool DesktopGui::NeedsRedraw(int width, int height, std::uint64_t revision) const
{
    return !impl_ || impl_->NeedsRedraw(width, height, revision);
}

bool DesktopGui::Draw(const std::vector<std::string>& windows, const Layout& context, int width, int height, std::string& message,
    std::uint64_t revision)
{
    if (!impl_) { message = "native GUI is not open"; return false; }
    try { impl_->Draw(windows, context, width, height, revision); }
    catch (const std::exception& error)
    {
        impl_->lastRevision = 0;
        if (!revision) impl_->labels.candidates.clear();
        message = error.what();
        return false;
    }
    if (!revision) impl_->labels.candidates.clear();
    message.clear();
    return true;
}

std::size_t DesktopGui::MapVertexCount() const { return impl_ ? impl_->mapVertexCount : 0; }

std::uint64_t DesktopGui::CoverRevision() const { return impl_ ? impl_->coverRevision : 0; }

void DesktopGui::VisitCovers(const std::function<void(gui::GuiRect, bool)>& visit) const
{
    if (!impl_ || !visit) return;
    if (impl_->captured)
    {
        visit(impl_->viewport.Screen(), false);
        return;
    }
    for (std::size_t index = 0; index < impl_->windows.size(); ++index)
    {
        auto& covers = impl_->layers[index].covers;
        if (!covers) covers = WindowCovers(impl_->windows[index], impl_->viewport);
        for (const auto& cover : *covers) visit(cover.rect, cover.wheelOnly);
    }
}

bool DesktopGui::Input(const DesktopGuiInput& input, const Callback& dispatch)
{
    if (!impl_) return false;
    std::vector<Action> actions;
    const bool wasCaptured = impl_->captured;
    const bool consumed = !input.keysPressed.empty() || !input.textInput.empty() || input.hasPreedit
        ? impl_->Keyboard(input, actions) : impl_->Pointer(input, actions);
    if (wasCaptured != impl_->captured) ++impl_->coverRevision;
    if (dispatch) for (const auto& action : actions) dispatch(action);
    return consumed;
}

bool DesktopGui::WantsTextInput() const { return impl_ && impl_->WantsText(); }

gui::GuiRect DesktopGui::TextInputRect() const { return impl_ ? impl_->textArea : gui::GuiRect{}; }

std::string DesktopGui::TooltipText() const { return impl_ ? impl_->shownTooltip : std::string{}; }

const gui::GuiObject* DesktopGui::FindGraphic(std::string_view group, std::string_view type, std::string_view name) const
{
    if (!impl_ || group.empty() || type.empty() || name.empty()) return nullptr;
    return impl_->assets.FindGraphic(group, type, name);
}

bool DesktopGui::Locate(std::string_view window, std::string_view widget, std::string_view list, int index, int& x, int& y) const
{
    return impl_ && impl_->Locate(window, widget, list, index, x, y);
}

std::optional<adapter::GuiResourcePublisher::Resource> DesktopGui::ResourceMetadata(std::string_view kind, std::string_view name) const
{
    if (!impl_ || name.empty()) return std::nullopt;
    adapter::GuiResourcePublisher::Resource result;
    result.name = std::string(name);
    if (kind == "position")
    {
        const auto* position = impl_->interpreter.FindPosition(result.name);
        if (!position) return std::nullopt;
        result.x = position->x; result.y = position->y;
    }
    else if (kind == "sprite")
    {
        const auto* sprite = impl_->interpreter.FindSprite(result.name);
        if (!sprite || sprite->frameCount <= 0 || impl_->textures.Path(sprite->textureFile.generic_string()).empty()
            || (!sprite->maskFile.empty() && impl_->textures.Path(sprite->maskFile).empty())) return std::nullopt;
        result.frames = static_cast<std::uint32_t>(sprite->frameCount);
    }
    else if (kind != "texture" || impl_->textures.Path(name).empty()) return std::nullopt;
    return result;
}

}
