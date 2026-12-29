#pragma once

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

#include "gui_data.hpp"
#include "gui_runtime.hpp"

namespace dillen::desktop::detail {

namespace gui = presentation::gui;
using Rect = gui::GuiRect;
using Widget = gui::GuiResolvedWidget;
using Type = gui::WidgetType;
using Layout = gui::GuiLayoutContext;

inline Rect Intersect(Rect first, Rect second)
{
    const int left = std::max(first.x, second.x), top = std::max(first.y, second.y);
    return {left, top, std::max(0, std::min(first.x + first.width, second.x + second.width) - left),
        std::max(0, std::min(first.y + first.height, second.y + second.height) - top)};
}

inline bool Area(Rect rect) { return rect.width > 0 && rect.height > 0; }
inline bool Inside(Rect rect, int x, int y)
{
    return x >= rect.x && y >= rect.y && x < rect.x + rect.width && y < rect.y + rect.height;
}

inline Rect Unite(Rect first, Rect second)
{
    if (!Area(first)) return second;
    if (!Area(second)) return first;
    const int left = std::min(first.x, second.x), top = std::min(first.y, second.y);
    return {left, top, std::max(first.x + first.width, second.x + second.width) - left,
        std::max(first.y + first.height, second.y + second.height) - top};
}

struct Viewport
{
    int width = 0, height = 0;
    double scale = 1;

    Viewport() = default;
    Viewport(int wide, int high, Layout& context) : width(wide), height(high)
    {
        const auto design = context.hasRootClientRect && Area(context.rootClientRect)
            ? context.rootClientRect : Rect{0, 0, wide, high};
        scale = std::min(double(width) / design.width, double(height) / design.height);
        context.hasRootClientRect = true;
        context.rootClientRect = {design.x, design.y, static_cast<int>(std::lround(width / scale)),
            static_cast<int>(std::lround(height / scale))};
        context.orientationUsesParentOrigin = true;
    }

    int Pixel(int position) const { return static_cast<int>(std::lround(position * scale)); }
    int Logical(int position) const
    {
        const auto edge = (position + 0.5) / scale;
        return static_cast<int>(position < 0 ? std::floor(edge) : std::ceil(edge) - 1);
    }
    Rect Pixels(Rect rect) const
    {
        return {Pixel(rect.x), Pixel(rect.y), Pixel(rect.x + rect.width) - Pixel(rect.x),
            Pixel(rect.y + rect.height) - Pixel(rect.y)};
    }
    Rect Screen() const { return {0, 0, width, height}; }
};

inline bool Transformed(const gui::GuiTransform2D& transform)
{
    return transform.rotationDegrees != 0 || transform.scaleX != 1 || transform.scaleY != 1 || transform.flipX || transform.flipY;
}

struct Affine
{
    double pivotX, pivotY, xx, xy, yx, yy;

    explicit Affine(const Widget& widget)
    {
        const auto& transform = widget.transform;
        pivotX = widget.rect.x + widget.rect.width * transform.pivotX;
        pivotY = widget.rect.y + widget.rect.height * transform.pivotY;
        const double angle = transform.rotationDegrees * 3.14159265358979323846 / 180;
        const double horizontal = transform.scaleX * (transform.flipX ? -1 : 1);
        const double vertical = transform.scaleY * (transform.flipY ? -1 : 1);
        xx = horizontal * std::cos(angle); xy = -vertical * std::sin(angle);
        yx = horizontal * std::sin(angle); yy = vertical * std::cos(angle);
    }

    std::pair<double, double> Point(double x, double y) const
    {
        return {pivotX + xx * (x - pivotX) + xy * (y - pivotY), pivotY + yx * (x - pivotX) + yy * (y - pivotY)};
    }
};

inline Rect Bounds(const Widget& widget)
{
    auto rect = widget.rect;
    if (Transformed(widget.transform) && Area(rect))
    {
        Affine transform(widget);
        double left = std::numeric_limits<double>::max(), right = -left, bottom = -left, top = left;
        for (auto x : {rect.x, rect.x + rect.width})
            for (auto y : {rect.y, rect.y + rect.height})
            {
                const auto point = transform.Point(x, y);
                left = std::min(left, point.first); right = std::max(right, point.first);
                top = std::min(top, point.second); bottom = std::max(bottom, point.second);
            }
        rect = {static_cast<int>(std::floor(left)), static_cast<int>(std::floor(top)),
            static_cast<int>(std::ceil(right) - std::floor(left)), static_cast<int>(std::ceil(bottom) - std::floor(top))};
    }
    return widget.hasClipRect ? Intersect(rect, widget.clipRect) : rect;
}

inline void ChangeBounds(Widget& widget, Rect rect)
{
    if (!Area(rect)) return;
    if (Transformed(widget.transform))
    {
        widget.transform.pivotX = (widget.rect.x + widget.rect.width * widget.transform.pivotX - rect.x) / rect.width;
        widget.transform.pivotY = (widget.rect.y + widget.rect.height * widget.transform.pivotY - rect.y) / rect.height;
    }
    widget.rect = rect;
}

inline bool Contains(const Widget& widget, int x, int y)
{
    return widget.visible && widget.opacity > 0 && (!widget.hasClipRect || Inside(widget.clipRect, x, y))
        && gui::PointInsideTransformedWidget(widget, x, y);
}

inline bool HasActions(const gui::WidgetDefinition& definition)
{
    const auto& binding = definition.actions;
    return definition.draggable || !binding.onClick.empty() || !binding.onRightClick.empty() || !binding.onPress.empty()
        || !binding.onRelease.empty() || !binding.onHoverEnter.empty() || !binding.onHoverLeave.empty()
        || !binding.onDragStart.empty() || !binding.onDrag.empty() || !binding.onDragEnd.empty();
}

inline bool HasTooltip(const gui::WidgetDefinition& definition)
{
    return !definition.tooltip.empty() || !definition.tooltipSource.empty() || !definition.tooltipLocalizationKey.empty();
}

inline std::string TooltipTextOf(const Widget& widget, const Layout& context)
{
    const auto& definition = *widget.definition;
    if (!HasTooltip(definition)) return {};
    gui::WidgetDefinition caption;
    caption.text = definition.tooltip;
    caption.textSource = definition.tooltipSource;
    caption.localizationKey = definition.tooltipLocalizationKey;
    caption.localized = definition.localizeTooltip;
    return context.ResolveCaption(caption, widget.listItemId);
}

struct TooltipState
{
    using Clock = std::chrono::steady_clock;
    const gui::WidgetDefinition* definition = nullptr;
    std::string window, key;
    Clock::time_point entered{};

    void Clear() { definition = nullptr; window.clear(); key.clear(); entered = {}; }

    bool Update(std::string_view owner, const Widget* target, Clock::time_point now)
    {
        if (!target || !target->definition || !HasTooltip(*target->definition)) { Clear(); return false; }
        const auto nextKey = gui::GuiInputWidgetKey(*target);
        if (definition != target->definition || window != owner || key != nextKey)
        {
            definition = target->definition;
            window = owner;
            key = nextKey;
            entered = now;
        }
        return now >= entered && now - entered >= std::chrono::milliseconds(definition->tooltipDelayMilliseconds);
    }
};

inline gui::WidgetDefinition TooltipDefinitionOf(const gui::GuiInterpreter& interpreter, const Widget& target)
{
    const auto& owner = *target.definition;
    const auto* native = interpreter.FindTemplate("ToolTip");
    gui::WidgetDefinition definition;
    definition.type = Type::Text;
    definition.name = native ? native->name : owner.name;
    definition.spriteName = !owner.tooltipSpriteName.empty() ? owner.tooltipSpriteName
        : native && !native->spriteName.empty() ? native->spriteName : native ? native->name : std::string{};
    definition.font = !owner.tooltipFont.empty() ? owner.tooltipFont : native ? native->font : std::string{};
    definition.fontSize = owner.tooltipFontSize > 0 ? owner.tooltipFontSize : native ? native->fontSize : 0;
    definition.rect.width = owner.tooltipRect.width > 0 ? owner.tooltipRect.width : native ? native->rect.width : 0;
    definition.rect.height = owner.tooltipRect.height;
    definition.textBorderX = owner.tooltipPadding > 0 ? owner.tooltipPadding : native ? native->textBorderX : 0;
    definition.textBorderY = owner.tooltipPadding > 0 ? owner.tooltipPadding : native ? native->textBorderY : 0;
    definition.nineSlice = owner.tooltipNineSlice.Enabled() ? owner.tooltipNineSlice
        : native && native->nineSlice.Enabled() ? native->nineSlice
        : gui::GuiNineSliceInsets{definition.textBorderX, definition.textBorderY, definition.textBorderX, definition.textBorderY};
    definition.scaleMode = owner.tooltipScaleMode;
    definition.wrap = owner.tooltipWrap;
    definition.lineSpacing = owner.tooltipLineSpacing;
    definition.textPlacement = gui::GuiTextPlacement::FittedBox;
    std::copy_n(owner.tooltipTextColor, 3, definition.textColor);
    if (definition.font.empty() || definition.rect.width <= 0 || definition.spriteName.empty())
        throw std::runtime_error("missing native tooltip template or explicit presentation: " + owner.name);
    return definition;
}

inline Rect TooltipBounds(Rect viewport, Rect anchor, Rect requested, std::string_view placement, int x, int y)
{
    const int width = std::min(requested.width, viewport.width), height = std::min(requested.height, viewport.height);
    int left = x + requested.x, top = y + requested.y;
    if (placement == "above" || placement == "top") { left = anchor.x + requested.x; top = anchor.y - height - requested.y; }
    else if (placement == "below" || placement == "bottom") { left = anchor.x + requested.x; top = anchor.y + anchor.height + requested.y; }
    else if (placement == "left") { left = anchor.x - width - requested.x; top = anchor.y + requested.y; }
    else if (placement == "right") { left = anchor.x + anchor.width + requested.x; top = anchor.y + requested.y; }
    else
    {
        if (left + width > viewport.x + viewport.width) left = x - width - requested.x;
        if (top + height > viewport.y + viewport.height) top = y - height - requested.y;
    }
    return {std::clamp(left, viewport.x, viewport.x + viewport.width - width),
        std::clamp(top, viewport.y, viewport.y + viewport.height - height), width, height};
}

inline std::vector<const gui::WidgetDefinition*> StaticGuiDefinitions(const gui::GuiInterpreter& interpreter,
    const std::vector<std::string>& names)
{
    std::vector<std::pair<const gui::WidgetDefinition*, std::string>> pending;
    std::vector<const gui::WidgetDefinition*> output;
    std::unordered_map<const gui::WidgetDefinition*, std::unordered_set<std::string>> seen;
    for (const auto& name : names)
    {
        const auto& indices = interpreter.WindowIndices(name);
        if (indices.empty()) throw std::runtime_error("undeclared native GUI preload window: " + name);
        for (const auto index : indices)
        {
            const auto& window = interpreter.Windows()[index];
            pending.emplace_back(&window, window.layoutVariant);
        }
    }
    while (!pending.empty())
    {
        const auto [definition, variant] = std::move(pending.back());
        pending.pop_back();
        auto& variants = seen[definition];
        if (!variants.insert(variant).second) continue;
        if (variants.size() == 1) output.push_back(definition);
        for (const auto& child : definition->children) pending.emplace_back(&child, variant);
        for (const auto* name : {&definition->templateName, &definition->scrollBarName})
        {
            if (name->empty()) continue;
            if (const auto* prototype = interpreter.FindTemplate(*name, variant)) pending.emplace_back(prototype, variant);
            for (const auto index : interpreter.WindowIndices(*name))
            {
                const auto& window = interpreter.Windows()[index];
                pending.emplace_back(&window, window.layoutVariant);
            }
        }
        if (HasTooltip(*definition))
            if (const auto* tooltip = interpreter.FindTemplate("ToolTip")) pending.emplace_back(tooltip, std::string{});
    }
    return output;
}

inline bool HasStaticSprite(const gui::GuiInterpreter& interpreter, const gui::WidgetDefinition& definition)
{
    if (definition.spriteName.empty()) return false;
    if (definition.spriteSource.empty() && definition.portraitSource.empty()) return true;
    const auto* sprite = interpreter.FindSprite(definition.spriteName);
    if (!sprite || sprite->textureFile.empty()) return false;
    return !sprite->maskFile.empty() || definition.spriteSizing == gui::GuiSpriteSizing::Declared;
}

inline bool Control(const Widget& widget)
{
    const auto& definition = *widget.definition;
    return definition.type != Type::MarkerLayer && (HasActions(definition) || definition.type == Type::Button
        || definition.type == Type::Checkbox || definition.type == Type::EditBox || definition.type == Type::ScrollBar
        || (definition.type == Type::ListBox && definition.HasListHitSurface())
        || definition.type == Type::Custom || definition.type == Type::IndexedMap);
}

struct WindowState
{
    struct ListState
    {
        gui::GuiListRuntimeState scroll;
        double wheelRemainder = 0;
        std::uint64_t lastItem = 0;
        std::uint64_t revealedItem = 0;
        std::string revealRequest;
        std::string dataSource;
    };
    gui::GuiWindowRuntime runtime;
    std::map<const gui::WidgetDefinition*, ListState> lists;
};

struct ListSlot
{
    const gui::WidgetDefinition* definition;
    const gui::WidgetDefinition* scrollbarDefinition;
    Rect area, scrollbar;
    bool enabled;
    int maximum, step;
    std::string dataSource, dataBinding;
    Rect track{}, thumb{};
};

struct Caption
{
    gui::GuiTextCommand text;
    std::string image;
    std::string tooltip;
};

inline std::string WithId(std::string value, const gui::GuiListItem* row)
{
    if (!row) return value;
    const auto id = std::to_string(row->id);
    for (auto at = value.find("{id}"); at != std::string::npos; at = value.find("{id}", at + id.size()))
        value.replace(at, 4, id);
    return value;
}

inline gui::GuiTextCommand CaptionOf(const Widget& widget, const Layout& context,
    const gui::GuiListItem* row, bool rowRoot)
{
    gui::GuiTextCommand text;
    const auto& definition = *widget.definition;
    const bool buttonCaption = definition.type == Type::Button || (definition.type == Type::Checkbox
        && (!definition.text.empty() || !definition.textSource.empty() || !definition.localizationKey.empty()));
    if (definition.type != Type::Text && definition.type != Type::EditBox && !buttonCaption) return text;
    text.definition = &definition;
    std::optional<std::string> rowValue;
    if (row && rowRoot && definition.textSource.empty() && definition.text.empty()) rowValue = row->text;
    text.text = context.ResolveCaption(definition, widget.listItemId, std::move(rowValue));
    text.rect = widget.rect; text.clipRect = widget.clipRect; text.hasClipRect = widget.hasClipRect;
    text.font = definition.font; text.fontSize = definition.fontSize;
    text.zOrder = widget.zOrder; text.opacity = widget.opacity;
    text.wrap = definition.wrap; text.lineSpacing = definition.lineSpacing;
    text.listName = widget.listName; text.listIndex = widget.listIndex; text.listItemId = widget.listItemId;
    std::copy_n(definition.textColor, 3, text.color);
    if (definition.alignment == "center" || definition.alignment == "centre"
        || (definition.alignment.empty() && buttonCaption)) text.alignment = gui::GuiTextAlignment::Center;
    else if (definition.alignment == "right") text.alignment = gui::GuiTextAlignment::Right;
    return text;
}

inline void Definitions(const gui::WidgetDefinition& root, std::unordered_set<const gui::WidgetDefinition*>& output)
{
    if (!output.insert(&root).second) return;
    std::vector<const gui::WidgetDefinition*> pending{&root};
    while (!pending.empty())
    {
        const auto* node = pending.back();
        pending.pop_back();
        for (const auto& child : node->children)
            if (output.insert(&child).second) pending.push_back(&child);
    }
}

struct WindowFrame
{
    WindowState* state = nullptr;
    gui::GuiRuntimeInputState input;
    std::vector<Widget> logical, pixels;
    std::vector<Caption> captions;
    std::vector<ListSlot> lists;
    std::vector<bool> painted;
    std::map<std::string, std::string> boundEdits;

    const ListSlot* ListSource(const Widget& widget) const
    {
        if (!widget.listSlot || widget.listIndex < 0) return nullptr;
        const auto found = std::find_if(lists.begin(), lists.end(), [&](const ListSlot& slot) {
            return slot.definition == widget.listSlot;
        });
        return found == lists.end() ? nullptr : &*found;
    }

    const Widget* TooltipAt(int x, int y) const
    {
        for (std::size_t next = pixels.size(); next > 0; --next)
        {
            const auto& widget = pixels[next - 1];
            if (!Contains(widget, x, y)) continue;
            if (HasTooltip(*widget.definition)) return &widget;
            if (Control(widget) || (painted[next - 1] && widget.definition->type != Type::Text)) return nullptr;
        }
        return nullptr;
    }

    bool WheelOverList(const Widget& widget, int x, int y) const
    {
        return widget.definition->type == Type::ListBox && std::any_of(lists.begin(), lists.end(), [&](const ListSlot& slot) {
            return slot.definition == widget.definition && slot.enabled && slot.maximum > 0
                && (Inside(slot.area, x, y) || Inside(slot.scrollbar, x, y));
        });
    }

    void Add(Widget widget, const Layout& context, const gui::GuiListItem* row = nullptr, bool rowRoot = false)
    {
        if (!widget.visible || widget.opacity <= 0 || (widget.hasClipRect && !Area(widget.clipRect))) return;
        const auto& definition = *widget.definition;
        if (!definition.tintSource.empty() && context.textResolver)
        {
            const auto source = context.textResolver(WithId(definition.tintSource, row));
            std::uint32_t color = 0;
            const auto parsed = std::from_chars(source.data(), source.data() + source.size(), color);
            if (parsed.ec == std::errc{} && parsed.ptr == source.data() + source.size()) widget.imageTint = color;
        }
        if (context.valueResolver)
        {
            const auto value = [&](const std::string& key) { return static_cast<float>(context.valueResolver(WithId(key, row))); };
            if (!definition.rotationSource.empty()) widget.transform.rotationDegrees = value(definition.rotationSource);
            if (!definition.transformScaleSource.empty())
                widget.transform.scaleX = widget.transform.scaleY = value(definition.transformScaleSource);
            if (!definition.transformScaleXSource.empty()) widget.transform.scaleX = value(definition.transformScaleXSource);
            if (!definition.transformScaleYSource.empty()) widget.transform.scaleY = value(definition.transformScaleYSource);
        }
        if (const auto* sprite = state->runtime.Interpreter().FindSprite(definition.spriteName);
            sprite && !sprite->maskFile.empty()) widget.transform.rotationDegrees *= -180.0f / 3.14159265358979323846f;
        widget.order = captions.size();
        auto text = CaptionOf(widget, context, row, rowRoot);
        if (definition.type == Type::EditBox) widget.initialEditText = text.text;
        auto image = widget.definition->portraitSource.empty() || !context.textResolver ? std::string{}
            : context.textResolver(WithId(widget.definition->portraitSource, row));
        captions.push_back({std::move(text), std::move(image), TooltipTextOf(widget, context)});
        logical.push_back(std::move(widget));
    }

    void AddListBar(const Widget& slot, ListSlot& list, const Layout& context, int offset)
    {
        const auto* bar = state->runtime.Interpreter().FindTemplate(slot.definition->scrollBarName);
        const auto bounds = list.scrollbar;
        if (!bar || bar->type != Type::ScrollBar || bar->horizontalScroll || !Area(bounds)) return;
        const int size = std::min(bar->rect.height, bounds.height / 3);
        if (size <= 0) return;
        list.scrollbarDefinition = bar;
        list.track = {bounds.x, bounds.y + size, bounds.width, bounds.height - 2 * size};
        const int travel = list.track.height - size;
        const int position = list.maximum ? static_cast<int>(std::lround(double(offset) * travel / list.maximum)) : 0;
        list.thumb = {bounds.x, list.track.y + position, bounds.width, size};
        const auto addPart = [&](const std::string& name, Rect rect) {
            const auto part = std::find_if(bar->children.begin(), bar->children.end(),
                [&](const auto& child) { return child.name == name; });
            if (part == bar->children.end()) return;
            Widget widget;
            widget.definition = &*part;
            widget.spriteName = part->spriteName;
            widget.rect = rect;
            widget.depth = slot.depth + 1;
            widget.opacity = slot.opacity;
            widget.zOrder = slot.zOrder + bar->zOrder;
            widget.enabled = list.enabled && list.maximum > 0;
            Add(std::move(widget), context);
        };
        addPart(bar->trackName, list.track);
        addPart(bar->rightButtonName, {bounds.x, bounds.y, bounds.width, size});
        addPart(bar->leftButtonName, {bounds.x, bounds.y + bounds.height - size, bounds.width, size});
        addPart(bar->sliderName, list.thumb);
    }

    void AddList(const Widget& slot, const gui::GuiListDefinitionParts& parts, const Layout& context, const Rect& owner)
    {
        const auto& definition = *slot.definition;
        const auto& binding = definition.dataSource.empty() ? definition.name : definition.dataSource;
        const auto* model = context.listResolver ? context.listResolver(binding) : nullptr;
        if (!model || model->empty()) return;
        const auto source = context.dataPathResolver ? context.dataPathResolver(binding) : binding;
        if (source.empty() || source.find_first_of("{}") != std::string::npos || context.listResolver(source) != model)
            throw std::runtime_error("unresolved native GUI list data source: " + definition.name + " -> " + binding);
        auto& runtime = state->runtime;
        auto& listState = state->lists[slot.definition];
        if (listState.dataSource != source)
        {
            if (input.pressedSnapshot.listSlot == slot.definition)
            {
                input.pressed = nullptr;
                input.pressedKey.clear();
                input.pressedSnapshot = {};
                input.dragging = false;
            }
            listState.dataSource = source;
            listState.lastItem = 0;
            listState.revealedItem = 0;
            listState.revealRequest.clear();
        }
        auto& scroll = listState.scroll;
        if (definition.scrollToEnd && listState.lastItem != model->items.back().id)
        {
            listState.lastItem = model->items.back().id;
            listState.wheelRemainder = 0;
            scroll.scrollOffset = std::numeric_limits<int>::max();
        }
        auto layout = runtime.BuildListRuntimeLayout(definition.name, *model, scroll, input, context, slot.definition);
        if (!definition.revealItemSource.empty() && context.textResolver)
        {
            const auto key = context.textResolver(definition.revealItemSource);
            const auto request = definition.revealRequestSource.empty() ? std::string{} : context.textResolver(definition.revealRequestSource);
            std::uint64_t target = 0;
            const auto end = key.data() + key.size();
            const auto parsed = std::from_chars(key.data(), end, target);
            if (parsed.ec != std::errc{} || parsed.ptr != end || !target)
                listState.revealedItem = 0;
            else if (target != listState.revealedItem || request != listState.revealRequest)
            {
                const auto entry = std::find_if(layout.items.begin(), layout.items.end(),
                    [&](const auto& item) { return item.itemId == target; });
                if (entry != layout.items.end())
                {
                    const auto top = entry->rect.y - layout.viewport.y;
                    const auto bottom = top + entry->rect.height;
                    int position = layout.scrollOffset;
                    if (top < position) position = top;
                    else if (bottom > position + layout.viewport.height) position = bottom - layout.viewport.height;
                    if (definition.wholeRows && position > layout.scrollOffset)
                        position += layout.rowStep - 1;
                    scroll.scrollOffset = std::clamp(position, 0, layout.maximumScroll);
                    if (definition.wholeRows && scroll.scrollOffset != layout.scrollOffset)
                        layout = runtime.BuildListRuntimeLayout(definition.name, *model, scroll, input, context, slot.definition);
                    else layout.scrollOffset = scroll.scrollOffset;
                    listState.revealedItem = target;
                    listState.revealRequest = request;
                }
            }
        }
        scroll.scrollOffset = definition.wholeRows
            ? std::clamp(scroll.scrollOffset, 0, layout.maximumScroll) : layout.scrollOffset;
        Rect clip = layout.clipRect;
        const bool nested = slot.listSlot && definition.layoutMode == "overlap";
        if (nested) clip = slot.hasClipRect ? Intersect(slot.rect, slot.clipRect) : slot.rect;
        if (!definition.wholeRows && !definition.clipHorizontal && owner.width > 0)
        {
            clip.x = owner.x;
            clip.width = owner.width;
            if (slot.hasClipRect) clip = Intersect(clip, slot.clipRect);
        }
        if (!Area(clip)) return;
        const bool inheritClip = definition.wholeRows && !definition.clipChildren;
        lists.push_back({slot.definition, parts.scrollbar, clip, slot.hasClipRect ? Intersect(layout.scrollbar, slot.clipRect) : layout.scrollbar,
            slot.enabled, layout.maximumScroll, layout.rowStep, source, binding});
        std::unordered_set<const gui::WidgetDefinition*> local;
        if (parts.localTemplate) Definitions(*parts.localTemplate, local);
        for (const auto& entry : layout.items)
        {
            auto destination = entry.rect;
            if (nested)
            {
                destination.x += slot.rect.x - layout.viewport.x;
                destination.y += slot.rect.y - layout.viewport.y;
            }
            destination.y -= layout.scrollOffset;
            if (!entry.visible || (!inheritClip && !Area(Intersect(destination, clip)))) continue;
            const auto& row = model->items.at(entry.itemIndex);
            if (!row.id) throw std::runtime_error("native GUI list row has no stable ID: " + definition.name);
            gui::GuiDataRegistry fields;
            fields.SetConditions(context.conditions);
            for (const auto& field : row.fields) fields.Set("item." + field.first, field.second);
            fields.Set("item.text", row.text); fields.Set("item.id", std::to_string(row.id));
            auto scoped = context;
            scoped.textResolver = [&](std::string_view key) {
                return key.substr(0, 5) == "item." ? fields.ResolveText(key)
                    : context.textResolver ? context.textResolver(key) : std::string{};
            };
            scoped.valueResolver = [&](std::string_view key) {
                return key.substr(0, 5) == "item." ? fields.ResolveNumber(key)
                    : context.valueResolver ? context.valueResolver(key) : 0.;
            };
            scoped.conditionEvaluator = [&](std::string_view expression) {
                return fields.EvaluateCondition(expression, [&](std::string_view clause) -> std::optional<bool> {
                    if (!context.conditionEvaluator || clause.substr(0, 5) == "item.") return std::nullopt;
                    return context.conditionEvaluator(clause);
                });
            };
            auto widgets = local.empty() ? runtime.Interpreter().ResolveWindowLayout(definition.templateName, scoped)
                : runtime.ResolveLayout(scoped);
            const auto root = std::find_if(widgets.begin(), widgets.end(), [&](const Widget& widget) {
                return widget.definition == entry.definition;
            });
            if (root == widgets.end() || !root->visible) continue;
            const auto origin = *root;
            const int dx = destination.x - origin.rect.x, dy = destination.y - origin.rect.y;
            for (auto& widget : widgets)
            {
                if (!local.empty() && !local.count(widget.definition)) continue;
                widget.rect.x += dx; widget.rect.y += dy;
                if (definition.wrap && (widget.definition == origin.definition
                    || (widget.definition->type == Type::Text && widget.definition->wrap)))
                {
                    widget.rect.height += destination.height - origin.rect.height;
                    if (definition.scrollToEnd && widget.rect.width > 0)
                        widget.rect.width = std::clamp(layout.viewport.width - (widget.rect.x - destination.x), 1, widget.rect.width);
                }
                widget.clipRect.x += dx; widget.clipRect.y += dy;
                if (!inheritClip || slot.hasClipRect)
                {
                    const auto limit = inheritClip ? slot.clipRect : clip;
                    widget.clipRect = widget.hasClipRect ? Intersect(widget.clipRect, limit) : limit;
                    widget.hasClipRect = true;
                }
                widget.enabled = slot.enabled && entry.enabled && widget.enabled;
                widget.opacity *= local.empty() ? slot.opacity
                    : origin.opacity > 0 ? slot.opacity * origin.definition->opacity / origin.opacity : 0;
                widget.zOrder += entry.zOrder - origin.zOrder;
                widget.listIndex = static_cast<int>(entry.itemIndex); widget.listItemId = entry.itemId; widget.listName = definition.name;
                widget.listSlot = slot.definition;
                if (widget.definition == origin.definition && !entry.normalSpriteName.empty() && widget.spriteName.empty())
                    widget.spriteName = entry.normalSpriteName;
                Add(std::move(widget), scoped, &row, &widget == &*root);
            }
        }
        if (!parts.scrollbar && (definition.scrollToEnd || layout.maximumScroll > 0))
            AddListBar(slot, lists.back(), context, layout.scrollOffset);
    }

    void LayoutWindow(const Layout& context, const Viewport& viewport)
    {
        auto base = state->runtime.ResolveLayout(context);
        if (base.empty()) return;
        std::stable_sort(base.begin(), base.end(), [](const auto& first, const auto& second) { return first.order < second.order; });
        std::unordered_set<const gui::WidgetDefinition*> prototypes;
        std::map<const gui::WidgetDefinition*, gui::GuiListDefinitionParts> parts;
        for (const auto& slot : base)
            if (slot.definition->type == Type::ListBox && !slot.definition->templateName.empty())
            {
                const auto resolved = state->runtime.Interpreter().ListDefinition(*base.front().definition, slot.definition->name, slot.definition);
                if (resolved.localTemplate) Definitions(*resolved.localTemplate, prototypes);
                parts.emplace(slot.definition, resolved);
            }
        for (const auto& widget : base)
        {
            if (prototypes.count(widget.definition) || !widget.visible || widget.opacity <= 0) continue;
            Add(widget, context);
            if (const auto found = parts.find(widget.definition); found != parts.end())
                AddList(widget, found->second, context, base.at(found->second.windowOrder).rect);
        }
        const auto count = logical.size();
        for (std::size_t index = 0; index < count; ++index)
        {
            if (!logical[index].listSlot || logical[index].definition->layoutMode != "overlap") continue;
            const auto slot = logical[index];
            const auto* parent = ListSource(slot);
            const auto* rows = parent && context.listResolver ? context.listResolver(parent->dataSource) : nullptr;
            if (!rows || static_cast<std::size_t>(slot.listIndex) >= rows->items.size()) continue;
            const auto& row = rows->items[slot.listIndex];
            if (row.id != slot.listItemId) continue;
            auto scoped = context;
            scoped.textResolver = [&](std::string_view key) {
                if (key.substr(0, 5) != "item.") return context.textResolver ? context.textResolver(key) : std::string{};
                const auto* value = row.Find(key.substr(5));
                return value ? gui::GuiDataValueToText(*value) : std::string{};
            };
            const auto found = parts.find(slot.definition);
            if (found != parts.end()) AddList(slot, found->second, scoped, slot.hasClipRect ? slot.clipRect : slot.rect);
        }
        std::stable_sort(logical.begin(), logical.end(), [](const auto& first, const auto& second) {
            return first.zOrder < second.zOrder || (first.zOrder == second.zOrder && first.order < second.order);
        });
        pixels = logical;
        painted.resize(pixels.size());
        for (auto& widget : pixels)
        {
            widget.rect = viewport.Pixels(widget.rect);
            widget.clipRect = widget.hasClipRect ? Intersect(viewport.Pixels(widget.clipRect), viewport.Screen()) : viewport.Screen();
            widget.hasClipRect = true;
        }
        for (auto& list : lists)
        {
            list.area = Intersect(viewport.Pixels(list.area), viewport.Screen());
            list.scrollbar = Intersect(viewport.Pixels(list.scrollbar), viewport.Screen());
            list.track = viewport.Pixels(list.track);
            list.thumb = viewport.Pixels(list.thumb);
        }
    }
};

inline const Widget* FrontControl(const WindowFrame& frame, int x, int y)
{
    const auto* native = gui::HitTestGuiWidgets(frame.pixels, x, y);
    for (auto it = frame.pixels.rbegin(); it != frame.pixels.rend(); ++it)
    {
        if (&*it == native) break;
        if (((!it->enabled && Control(*it)) || it->definition->type == Type::EditBox
            || it->definition->type == Type::Checkbox) && Contains(*it, x, y)) return &*it;
    }
    return native;
}

}
