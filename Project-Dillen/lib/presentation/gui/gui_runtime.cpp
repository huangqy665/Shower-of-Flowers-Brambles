#include "gui_runtime.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <unordered_set>
#include <utility>

#include "gui_data.hpp"

namespace dillen::presentation::gui
{

namespace
{

std::string WidgetKey(const GuiResolvedWidget* widget)
{
    if (!widget || !widget->definition)
    {
        return {};
    }

    if (!widget->listName.empty())
    {
        if (widget->listSlot) return GuiInputWidgetKey(*widget);
        return widget->listName
            + "#"
            + (widget->listItemId != 0 ? std::to_string(widget->listItemId)
                : std::to_string(widget->listIndex))
            + "#"
            + widget->definition->name;
    }

    return widget->definition->name;
}

bool ValidateEditText(std::string_view text)
{
    for (std::size_t offset = 0; offset < text.size();)
    {
        const auto lead = static_cast<unsigned char>(text[offset]);
        std::size_t length = 0;
        std::uint32_t codepoint = 0;
        if (lead < 0x80) { length = 1; codepoint = lead; }
        else if (lead >= 0xC2 && lead <= 0xDF) { length = 2; codepoint = lead & 0x1F; }
        else if (lead >= 0xE0 && lead <= 0xEF) { length = 3; codepoint = lead & 0x0F; }
        else if (lead >= 0xF0 && lead <= 0xF4) { length = 4; codepoint = lead & 0x07; }
        else return false;
        if (length > text.size() - offset) return false;
        for (std::size_t continuation = 1; continuation < length; ++continuation)
        {
            const auto byte = static_cast<unsigned char>(text[offset + continuation]);
            if ((byte & 0xC0) != 0x80) return false;
            codepoint = (codepoint << 6) | (byte & 0x3F);
        }
        if ((length == 2 && codepoint < 0x80)
            || (length == 3 && codepoint < 0x800)
            || (length == 4 && codepoint < 0x10000)
            || codepoint > 0x10FFFF
            || (codepoint >= 0xD800 && codepoint <= 0xDFFF)
            || codepoint < 0x20 || (codepoint >= 0x7F && codepoint <= 0x9F)) return false;
        offset += length;
    }
    return true;
}

std::size_t CodepointCount(std::string_view text)
{
    return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](unsigned char byte) {
        return (byte & 0xC0) != 0x80;
    }));
}

std::size_t CodepointOffset(std::string_view text, std::size_t index)
{
    std::size_t current = 0;
    for (std::size_t offset = 0; offset < text.size(); ++offset)
    {
        if ((static_cast<unsigned char>(text[offset]) & 0xC0) == 0x80) continue;
        if (current == index) return offset;
        ++current;
    }
    return text.size();
}

bool IsInputAvailable(const GuiResolvedWidget& widget)
{
    if (!widget.definition || !widget.visible || !widget.enabled || widget.opacity <= 0.0f
        || widget.rect.width <= 0 || widget.rect.height <= 0
        || widget.transform.scaleX == 0.0f || widget.transform.scaleY == 0.0f) return false;
    if (!widget.hasClipRect) return true;
    const auto& clip = widget.clipRect;
    return clip.width > 0 && clip.height > 0
        && widget.rect.x < clip.x + clip.width && widget.rect.y < clip.y + clip.height
        && widget.rect.x + widget.rect.width > clip.x && widget.rect.y + widget.rect.height > clip.y;
}

bool IsFocusable(const GuiResolvedWidget& widget)
{
    if (!IsInputAvailable(widget) || widget.definition->draggable) return false;
    const auto type = widget.definition->type;
    return type == WidgetType::EditBox || type == WidgetType::Button || type == WidgetType::Checkbox;
}

const GuiResolvedWidget* HitTestRuntimeWidgets(
    const std::vector<GuiResolvedWidget>& widgets, int mouseX, int mouseY, bool hover)
{
    const auto* original = hover ? HitTestGuiHoverWidgets(widgets, mouseX, mouseY)
        : HitTestGuiWidgets(widgets, mouseX, mouseY);
    for (auto iterator = widgets.rbegin(); iterator != widgets.rend(); ++iterator)
    {
        if (&*iterator == original) return original;
        if (!IsInputAvailable(*iterator)) continue;
        const auto type = iterator->definition->type;
        if (type != WidgetType::EditBox && type != WidgetType::Checkbox) continue;
        if (iterator->hasClipRect)
        {
            const auto& clip = iterator->clipRect;
            if (mouseX < clip.x || mouseY < clip.y || mouseX >= clip.x + clip.width
                || mouseY >= clip.y + clip.height) continue;
        }
        if (PointInsideTransformedWidget(*iterator, mouseX, mouseY)) return &*iterator;
    }
    return original;
}

const GuiResolvedWidget* FindFocusedWidget(
    const std::vector<GuiResolvedWidget>& widgets, const GuiRuntimeInputState& state)
{
    if (state.focusedKey.empty()) return nullptr;
    const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
        return widget.definition == state.focusedDefinition
            && IsFocusable(widget) && GuiInputWidgetKey(widget) == state.focusedKey;
    });
    return found == widgets.end() ? nullptr : &*found;
}

std::string Trim(std::string value)
{
    const auto notSpace = [](unsigned char character)
    {
        return !std::isspace(character);
    };
    value.erase(
        value.begin(),
        std::find_if(value.begin(), value.end(), notSpace)
    );
    value.erase(
        std::find_if(
            value.rbegin(),
            value.rend(),
            notSpace
        ).base(),
        value.end()
    );
    return value;
}

std::string Lower(std::string value)
{
    std::transform(
        value.begin(),
        value.end(),
        value.begin(),
        [](unsigned char character)
        {
            return static_cast<char>(std::tolower(character));
        }
    );
    return value;
}

bool IsTruthy(const std::string& value)
{
    const std::string normalized = Lower(Trim(value));
    return normalized == "yes"
        || normalized == "true"
        || normalized == "1"
        || normalized == "on";
}

std::vector<std::string> SplitExpression(
    const std::string& expression,
    const std::string& separator
)
{
    std::vector<std::string> parts;
    size_t start = 0;
    size_t position = expression.find(separator);
    while (position != std::string::npos)
    {
        parts.push_back(expression.substr(start, position - start));
        start = position + separator.size();
        position = expression.find(separator, start);
    }
    parts.push_back(expression.substr(start));
    return parts;
}

std::string ReplaceItemId(
	std::string value,
	uint64_t itemId
)
{
	constexpr std::string_view placeholder = "{id}";
	const std::string replacement = std::to_string(itemId);
	std::size_t position = value.find(placeholder);
	while (position != std::string::npos)
	{
		value.replace(position, placeholder.size(), replacement);
		position = value.find(
			placeholder,
			position + replacement.size()
		);
	}
	return value;
}

}

std::string GuiInputWidgetKey(const GuiResolvedWidget& widget)
{
    if (!widget.definition || widget.definition->name.empty()) return {};
    std::string key;
    for (const auto& part : {widget.definition->parent, widget.listName,
        std::to_string(widget.listItemId), widget.listItemId == 0 ? std::to_string(widget.listIndex) : std::string{},
        widget.definition->name, std::to_string(static_cast<int>(widget.definition->type))})
    {
        key += std::to_string(part.size()) + ":" + part;
    }
    if (widget.listSlot) key += "@" + std::to_string(reinterpret_cast<std::uintptr_t>(widget.listSlot));
    return key;
}

void GuiTextEditState::ClearPreedit()
{
    preedit_.clear();
    preeditStart_ = 0;
    preeditLength_ = 0;
}

bool GuiTextEditState::ReplaceSelection(std::string_view text)
{
    const auto start = std::min(anchor_, caret_);
    const auto firstByte = CodepointOffset(text_, start);
    const auto lastByte = CodepointOffset(text_, std::max(anchor_, caret_));
    const std::string replacement(text);
    const bool changed = text_.compare(firstByte, lastByte - firstByte, replacement) != 0;
    text_.replace(firstByte, lastByte - firstByte, replacement);
    anchor_ = caret_ = start + CodepointCount(replacement);
    ClearPreedit();
    return changed;
}

std::vector<GuiTextEditVisual> BuildGuiTextEditVisuals(
    const std::vector<GuiResolvedWidget>& widgets,
    const GuiRuntimeInputState& state,
    const GuiLayoutContext& context)
{
    std::vector<GuiTextEditVisual> visuals;
    const auto* focused = FindFocusedWidget(widgets, state);
    for (const auto& widget : widgets)
    {
        if (!widget.definition || widget.definition->type != WidgetType::EditBox
            || !widget.visible || widget.opacity <= 0.0f) continue;
        const auto& definition = *widget.definition;
        GuiTextEditVisual visual;
        visual.widgetKey = GuiInputWidgetKey(widget);
        auto& command = visual.command;
        command.definition = &definition;
        command.rect = widget.rect;
        command.font = definition.font;
        command.fontSize = definition.fontSize > 0 ? definition.fontSize : std::max(12, widget.rect.height * 2 / 3);
        const auto alignment = Lower(definition.alignment);
        if (alignment == "center" || alignment == "centre") command.alignment = GuiTextAlignment::Center;
        else if (alignment == "right") command.alignment = GuiTextAlignment::Right;
        command.lineSpacing = definition.lineSpacing;
        command.wrap = definition.wrap;
        std::copy_n(definition.textColor, 3, command.color);
        command.zOrder = widget.zOrder;
        command.listName = widget.listName;
        command.listIndex = widget.listIndex;
        command.listItemId = widget.listItemId;
        command.hasClipRect = true;
        command.clipRect = widget.rect;
        if (widget.hasClipRect)
        {
            const auto right = std::min(widget.rect.x + widget.rect.width, widget.clipRect.x + widget.clipRect.width);
            const auto bottom = std::min(widget.rect.y + widget.rect.height, widget.clipRect.y + widget.clipRect.height);
            command.clipRect.x = std::max(widget.rect.x, widget.clipRect.x);
            command.clipRect.y = std::max(widget.rect.y, widget.clipRect.y);
            command.clipRect.width = std::max(0, right - command.clipRect.x);
            command.clipRect.height = std::max(0, bottom - command.clipRect.y);
        }
        const auto found = state.textEdits.find(visual.widgetKey);
        if (found != state.textEdits.end() && found->second.Definition() == widget.definition && IsFocusable(widget))
        {
            const auto& edit = found->second;
            command.text = edit.Text();
            visual.focused = focused == &widget;
            if (visual.focused)
            {
                visual.caretCodepoint = edit.Caret();
                visual.selectionStartCodepoint = std::min(edit.Anchor(), edit.Caret());
                visual.selectionLengthCodepoints = std::max(edit.Anchor(), edit.Caret()) - visual.selectionStartCodepoint;
                if (!edit.Preedit().empty())
                {
                    const auto firstByte = CodepointOffset(command.text, visual.selectionStartCodepoint);
                    const auto lastByte = CodepointOffset(command.text, visual.selectionStartCodepoint + visual.selectionLengthCodepoints);
                    command.text.replace(firstByte, lastByte - firstByte, edit.Preedit());
                    visual.preeditStartCodepoint = visual.selectionStartCodepoint;
                    visual.preeditLengthCodepoints = CodepointCount(edit.Preedit());
                    visual.caretCodepoint = visual.preeditStartCodepoint + edit.PreeditStart();
                    visual.selectionStartCodepoint = visual.caretCodepoint;
                    visual.selectionLengthCodepoints = edit.PreeditLength();
                }
            }
        }
        else if (widget.initialEditText && (widget.listIndex >= 0 ||
            (!context.textResolver && !context.localizationResolver && !context.localizeStaticText)))
            command.text = *widget.initialEditText;
        else command.text = context.ResolveCaption(definition, widget.listItemId);
        visuals.push_back(std::move(visual));
    }
    return visuals;
}

void GuiConditionEnvironment::Set(
    std::string name,
    std::string value
)
{
    values_[Lower(Trim(std::move(name)))] = Trim(std::move(value));
}

void GuiConditionEnvironment::SetBool(
    std::string name,
    bool value
)
{
    Set(std::move(name), value ? "true" : "false");
}

bool GuiConditionEnvironment::Evaluate(
    std::string_view expression
) const
{
    std::string value = Trim(std::string(expression));
    if (value.empty())
    {
        return true;
    }

    const std::vector<std::string> orParts = SplitExpression(value, "||");
    if (orParts.size() > 1)
    {
        for (const std::string& part : orParts)
        {
            if (Evaluate(part))
            {
                return true;
            }
        }
        return false;
    }

    const std::vector<std::string> andParts = SplitExpression(value, "&&");
    if (andParts.size() > 1)
    {
        for (const std::string& part : andParts)
        {
            if (!Evaluate(part))
            {
                return false;
            }
        }
        return true;
    }

    if (value.front() == '!')
    {
        return !Evaluate(value.substr(1));
    }

    const size_t equalPosition = value.find("==");
    const size_t notEqualPosition = value.find("!=");
    const size_t operatorPosition = equalPosition != std::string::npos
        ? equalPosition
        : notEqualPosition;
    if (operatorPosition != std::string::npos)
    {
        const bool notEqual = notEqualPosition != std::string::npos
            && notEqualPosition == operatorPosition;
        const std::string left = Lower(Trim(
            value.substr(0, operatorPosition)
        ));
        std::string right = Trim(value.substr(
            operatorPosition + 2
        ));
        if (right.size() >= 2
            && ((right.front() == '"' && right.back() == '"')
                || (right.front() == '\'' && right.back() == '\'')))
        {
            right = right.substr(1, right.size() - 2);
        }

        const auto iterator = values_.find(left);
        const std::string actual = iterator == values_.end()
            ? left
            : Lower(Trim(iterator->second));
        const bool equal = actual == Lower(right);
        return notEqual ? !equal : equal;
    }

    std::string key = Lower(Trim(value));
    if (key.size() >= 2
        && key.front() == '('
        && key.back() == ')')
    {
        return Evaluate(key.substr(1, key.size() - 2));
    }

    const auto iterator = values_.find(key);
    if (iterator != values_.end())
    {
        return IsTruthy(iterator->second);
    }

    return IsTruthy(key);
}

GuiListRuntimeState& GuiListRuntimeStore::Get(
    std::string_view listName
)
{
    return states_[std::string(listName)];
}

const GuiListRuntimeState* GuiListRuntimeStore::Find(
    std::string_view listName
) const
{
    const auto iterator = states_.find(std::string(listName));
    return iterator == states_.end()
        ? nullptr
        : &iterator->second;
}

void GuiListRuntimeStore::ScrollBy(
    std::string_view listName,
    int delta,
    int maximumScroll
)
{
    GuiListRuntimeState& state = Get(listName);
    state.scrollOffset = std::clamp(
        state.scrollOffset + delta,
        0,
        std::max(0, maximumScroll)
    );
}

void GuiListRuntimeStore::Clear()
{
    states_.clear();
}

namespace
{

bool ContainsCustomType(
    const gui::WidgetDefinition& widget,
    std::string_view customType
)
{
    if (widget.type == gui::WidgetType::Custom
        && (widget.customType == customType
            || (widget.customType.empty()
                && widget.name == customType)))
    {
        return true;
    }

    for (const gui::WidgetDefinition& child : widget.children)
    {
        if (ContainsCustomType(child, customType))
        {
            return true;
        }
    }

    return false;
}

std::string FindFirstWidgetNameRecursive(
    const gui::WidgetDefinition& widget,
    gui::WidgetType type
)
{
    if (widget.type == type && !widget.name.empty())
    {
        return widget.name;
    }

    for (const gui::WidgetDefinition& child : widget.children)
    {
        const std::string name = FindFirstWidgetNameRecursive(
            child,
            type
        );
        if (!name.empty())
        {
            return name;
        }
    }

    return {};
}

}

bool GuiWindowRuntime::Bind(
    const gui::GuiInterpreter& interpreter,
    std::string_view windowName
)
{
    moving_ = false;
    offsetX_ = 0;
    offsetY_ = 0;
    if (!interpreter.FindWindow(std::string(windowName)))
    {
        interpreter_ = nullptr;
        windowName_.clear();
        return false;
    }

    interpreter_ = &interpreter;
    windowName_ = windowName;
    return true;
}

bool GuiWindowRuntime::BindFirstWindowWithCustomType(
    const gui::GuiInterpreter& interpreter,
    std::string_view customType
)
{
    for (const gui::WindowDefinition& window : interpreter.Windows())
    {
        if (ContainsCustomType(window, customType))
        {
            return Bind(interpreter, window.name);
        }
    }

    interpreter_ = nullptr;
    windowName_.clear();
    return false;
}

const gui::WindowDefinition* GuiWindowRuntime::Definition() const
{
    return IsBound()
        ? interpreter_->FindWindow(windowName_)
        : nullptr;
}

GuiLayoutContext GuiWindowRuntime::WithPlacement(const GuiLayoutContext& context) const
{
    auto placed = context;
    placed.windowOffsetX += offsetX_;
    placed.windowOffsetY += offsetY_;
    return placed;
}

bool GuiWindowRuntime::BeginMove(const std::vector<GuiResolvedWidget>& widgets, int mouseX, int mouseY)
{
    moving_ = false;
    const auto root = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
        return widget.definition && widget.definition->type == WidgetType::Window && widget.definition->name == windowName_;
    });
    const auto* window = root == widgets.end() ? nullptr : root->definition;
    if (!window || !window->moveable || window->fullScreen) return false;
    if (root == widgets.end() || !root->visible || !root->enabled || root->opacity <= 0.0f
        || !PointInsideTransformedWidget(*root, mouseX, mouseY)) return false;
    if (window->dragHeight > 0 && mouseY >= root->rect.y + window->dragHeight) return false;
    const auto owns = [&](const WidgetDefinition* target) {
        std::function<bool(const WidgetDefinition&)> contains = [&](const auto& definition) {
            if (&definition == target) return true;
            return std::any_of(definition.children.begin(), definition.children.end(), contains);
        };
        return contains(*window);
    };
    for (auto iterator = widgets.rbegin(); iterator != widgets.rend(); ++iterator)
    {
        if (!iterator->definition || !iterator->visible || iterator->opacity <= 0.0f
            || !PointInsideTransformedWidget(*iterator, mouseX, mouseY)) continue;
        if (iterator->hasClipRect)
        {
            const auto& clip = iterator->clipRect;
            if (mouseX < clip.x || mouseY < clip.y || mouseX >= clip.x + clip.width
                || mouseY >= clip.y + clip.height) continue;
        }
        if (!owns(iterator->definition)) return false;
        const auto& definition = *iterator->definition;
        const auto& actions = definition.actions;
        if (iterator->listIndex >= 0 || definition.draggable
            || (definition.type == WidgetType::ListBox && definition.HasListHitSurface()) || definition.type == WidgetType::ScrollBar
            || definition.type == WidgetType::Checkbox || definition.type == WidgetType::EditBox
            || definition.type == WidgetType::Custom || definition.type == WidgetType::IndexedMap
            || !actions.onClick.empty() || !actions.onRightClick.empty() || !actions.onPress.empty() || !actions.onRelease.empty()
            || !actions.onHoverEnter.empty() || !actions.onHoverLeave.empty()
            || !actions.onDragStart.empty() || !actions.onDrag.empty() || !actions.onDragEnd.empty()) return false;
        if (iterator->definition == window) break;
    }
    startMouseX_ = mouseX;
    startMouseY_ = mouseY;
    startOffsetX_ = offsetX_;
    startOffsetY_ = offsetY_;
    moving_ = true;
    return true;
}

bool GuiWindowRuntime::MoveTo(int mouseX, int mouseY)
{
    if (!moving_) return false;
    offsetX_ = startOffsetX_ + mouseX - startMouseX_;
    offsetY_ = startOffsetY_ + mouseY - startMouseY_;
    return true;
}

std::string GuiWindowRuntime::FindFirstWidgetName(
    gui::WidgetType type
) const
{
    const gui::WindowDefinition* window = Definition();
    return window
        ? FindFirstWidgetNameRecursive(*window, type)
        : std::string{};
}

std::vector<gui::GuiResolvedWidget> GuiWindowRuntime::ResolveLayout(
    const gui::GuiLayoutContext& context
) const
{
    return IsBound()
        ? interpreter_->ResolveWindowLayout(windowName_, WithPlacement(context))
        : std::vector<gui::GuiResolvedWidget>{};
}

std::vector<gui::GuiResolvedWidget>
GuiWindowRuntime::InstantiateListWidgets(
    std::string_view listName,
    std::size_t itemCount,
    int scrollOffset,
    const gui::GuiLayoutContext& context,
    const gui::WidgetDefinition* listSlot
) const
{
    return IsBound()
        ? interpreter_->InstantiateListWidgets(
            windowName_,
            std::string(listName),
            itemCount,
            scrollOffset,
            WithPlacement(context),
            listSlot
        )
        : std::vector<gui::GuiResolvedWidget>{};
}

std::vector<gui::GuiTextCommand> GuiWindowRuntime::BuildTextCommands(
    const gui::GuiLayoutContext& context
) const
{
    return IsBound()
        ? interpreter_->BuildTextCommands(windowName_, WithPlacement(context))
        : std::vector<gui::GuiTextCommand>{};
}

std::vector<gui::GuiTextCommand>
GuiWindowRuntime::BuildListTextCommands(
    std::string_view listName,
    const gui::GuiLayoutContext& context,
    const gui::WidgetDefinition* listSlot
) const
{
    return IsBound()
        ? interpreter_->BuildListTextCommands(
            windowName_,
            std::string(listName),
            WithPlacement(context),
            listSlot
        )
        : std::vector<gui::GuiTextCommand>{};
}

bool GuiWindowRuntime::ResolveListBinding(
    std::string_view listName,
    gui::GuiListBinding& output,
    const gui::GuiLayoutContext& context,
    const gui::WidgetDefinition* listSlot
) const
{
    return IsBound()
        && interpreter_->ResolveListBinding(
            windowName_,
            std::string(listName),
            output,
            WithPlacement(context),
            listSlot
        );
}

GuiListRuntimeLayout GuiWindowRuntime::BuildListRuntimeLayout(
    std::string_view listName,
    const GuiListModel& model,
    const GuiListRuntimeState& runtime,
    const GuiRuntimeInputState& inputState,
    const gui::GuiLayoutContext& context,
    const gui::WidgetDefinition* listSlot
) const
{
    return IsBound()
        ? BuildGuiListRuntimeLayout(
            *interpreter_,
            windowName_,
            listName,
            model,
            runtime,
            inputState,
            WithPlacement(context),
            listSlot
        )
        : GuiListRuntimeLayout{};
}

GuiListRuntimeLayout BuildGuiListRuntimeLayout(
    const gui::GuiInterpreter& interpreter,
    std::string_view windowName,
    std::string_view listName,
    const GuiListModel& model,
    const GuiListRuntimeState& runtime,
    const GuiRuntimeInputState& inputState,
    const gui::GuiLayoutContext& context,
    const gui::WidgetDefinition* listSlot
)
{
    GuiListRuntimeLayout output;
    const std::string window(windowName);
    const std::string list(listName);
    gui::GuiListBinding binding;
    if (!interpreter.ResolveListBinding(
        window,
        list,
        binding,
        context,
        listSlot
    ))
    {
        return output;
    }

    output.viewport = binding.viewport;
    output.clipRect = binding.clipRect;
    output.scrollbar = binding.scrollbar;
    output.scrollbarTrackSprite = binding.trackName;
    output.scrollbarThumbSprite = binding.sliderName;
    output.minimumScrollbarThumbSize = binding.minimumThumbSize;

	std::vector<std::size_t> visibleItemIndices;
	visibleItemIndices.reserve(model.items.size());
	const std::string itemFilterValue =
		!binding.itemFilterValueSource.empty() && context.textResolver
			? context.textResolver(binding.itemFilterValueSource)
			: std::string{};
	for (std::size_t index = 0; index < model.items.size(); ++index)
	{
		const GuiListItem& item = model.items[index];
		bool visible = true;
		if (const GuiDataValue* value = item.Find("visible"))
		{
			visible = GuiDataValueToBool(*value);
		}
		if (visible)
		{
			if (const GuiDataValue* condition = item.Find("visiblewhen"))
			{
				visible = !context.conditionEvaluator
					|| context.conditionEvaluator(
						GuiDataValueToText(*condition)
					);
			}
		}
		if (visible
			&& !binding.itemFilterField.empty()
			&& !binding.itemFilterValueSource.empty())
		{
			const GuiDataValue* field = item.Find(binding.itemFilterField);
			visible = field
				&& GuiDataValueToText(*field) == itemFilterValue;
		}
		if (visible)
		{
			visibleItemIndices.push_back(index);
		}
	}

    const int rowCount = visibleItemIndices.empty()
        ? 0
        : static_cast<int>(
			(visibleItemIndices.size()
				+ static_cast<size_t>(binding.columns) - 1)
                / static_cast<size_t>(binding.columns)
        );

    output.rowStep = binding.rowStep;
	const std::string layoutMode = Lower(binding.layoutMode);
	const bool freeLayout = layoutMode == "polar"
		|| layoutMode == "radial"
		|| layoutMode == "overlap"
		|| layoutMode == "markers"
		|| layoutMode == "semicircle";
    output.contentHeight = freeLayout
		? binding.viewport.height
		: rowCount > 0
			? binding.leadingSpacing + (rowCount - 1) * binding.rowStep + binding.item.height
			: 0;
    const int capacity = binding.wholeRows ? std::max(0, binding.viewport.height / binding.rowStep) : rowCount;
    output.maximumScroll = binding.wholeRows
        ? (capacity ? std::max(0, rowCount - capacity) * binding.rowStep : 0)
        : std::max(0, output.contentHeight - binding.viewport.height);
    output.scrollOffset = std::clamp(
        runtime.scrollOffset,
        0,
        output.maximumScroll
    );
    const int firstRow = binding.wholeRows ? output.scrollOffset / binding.rowStep : 0;
    if (binding.wholeRows) output.scrollOffset = firstRow * binding.rowStep;

	std::unordered_set<uint64_t> disabledItemIds;
	const GuiListModel* disabledItems = nullptr;
	if (!binding.disabledByListName.empty() && context.listResolver)
	{
		disabledItems = context.listResolver(binding.disabledByListName);
		if (disabledItems)
		{
			for (const GuiListItem& item : disabledItems->items)
			{
				disabledItemIds.insert(item.id);
			}
		}
	}

    auto items =
        interpreter.InstantiateListItems(
            window,
            list,
			visibleItemIndices.size(),
            context,
            listSlot
        );
    if (binding.wrapRows && context.measureText && binding.columns == 1 && !binding.wholeRows && !freeLayout)
    {
        std::int64_t extra = 0;
        for (auto& item : items)
        {
            if (!item.definition || item.index >= visibleItemIndices.size()) continue;
            const auto& row = model.items[visibleItemIndices[item.index]];
            auto scoped = context;
            scoped.textResolver = [&](std::string_view key) {
                if (key == "item.text") return row.text;
                if (key == "item.id") return std::to_string(row.id);
                if (key.substr(0, 5) != "item.") return context.textResolver ? context.textResolver(key) : std::string{};
                const auto* field = row.Find(key.substr(5));
                return field ? GuiDataValueToText(*field) : std::string{};
            };
            const auto top = item.rect.y + extra;
            const auto minimum = item.rect.height;
            for (const auto& child : item.definition->children)
            {
                if (!child.wrap || child.type != WidgetType::Text || child.rect.width <= 0) continue;
                GuiTextCommand text;
                text.definition = &child;
                text.rect = child.rect;
                if (listSlot && listSlot->scrollToEnd)
                    text.rect.width = std::clamp(binding.viewport.width - child.rect.x, 1, child.rect.width);
                text.text = scoped.ResolveCaption(child, row.id);
                text.font = child.font;
                text.fontSize = child.fontSize;
                text.lineSpacing = child.lineSpacing;
                text.wrap = true;
                const auto height = std::int64_t(child.rect.y) + context.measureText(text).height;
                if (height > std::numeric_limits<int>::max()) throw std::overflow_error("GUI list row exceeds layout bounds");
                item.rect.height = std::max(item.rect.height, static_cast<int>(height));
            }
            extra += item.rect.height - minimum;
            if (top + item.rect.height > std::numeric_limits<int>::max()
                || output.contentHeight + extra > std::numeric_limits<int>::max())
                throw std::overflow_error("GUI list exceeds layout bounds");
            item.rect.y = static_cast<int>(top);
        }
        output.contentHeight += static_cast<int>(extra);
        output.maximumScroll = std::max(0, output.contentHeight - binding.viewport.height);
        output.scrollOffset = std::clamp(runtime.scrollOffset, 0, output.maximumScroll);
    }
    output.items.reserve(items.size());
    for (const gui::GuiListItemLayout& item : items)
    {
		if (!item.definition || item.index >= visibleItemIndices.size())
        {
            continue;
        }

		const std::size_t modelIndex = visibleItemIndices[item.index];
		const GuiListItem& modelItem = model.items[modelIndex];
		bool enabled = item.enabled;
		if (const GuiDataValue* value = modelItem.Find("enabled"))
		{
			enabled = enabled && GuiDataValueToBool(*value);
		}
		if (const GuiDataValue* condition = modelItem.Find("enabledwhen"))
		{
			enabled = enabled
				&& (!context.conditionEvaluator
					|| context.conditionEvaluator(
						GuiDataValueToText(*condition)
					));
		}
		enabled = enabled
			&& disabledItemIds.find(modelItem.id)
				== disabledItemIds.end();
		if (enabled
			&& disabledItems
			&& !binding.disabledMatchField.empty()
			&& !binding.disabledFilterField.empty()
			&& !binding.disabledFilterValueSource.empty())
		{
			const GuiDataValue* itemMatch = modelItem.Find(
				binding.disabledMatchField
			);
			const std::string filterValue = context.textResolver
				? context.textResolver(
					binding.disabledFilterValueSource
				)
				: std::string{};
			if (itemMatch && !filterValue.empty())
			{
				const std::string matchValue = GuiDataValueToText(
					*itemMatch
				);
				for (const GuiListItem& disabled : disabledItems->items)
				{
					const GuiDataValue* disabledMatch = disabled.Find(
						binding.disabledMatchField
					);
					const GuiDataValue* disabledFilter = disabled.Find(
						binding.disabledFilterField
					);
					if (disabledMatch
						&& disabledFilter
						&& GuiDataValueToText(*disabledMatch)
							== matchValue
						&& GuiDataValueToText(*disabledFilter)
							== filterValue)
					{
						enabled = false;
						break;
					}
				}
			}
		}

		auto resolveItemSprite = [&modelItem, &context](
			const std::string& source,
			const std::string& fallback,
			const std::string& valuePrefix
		)
		{
			constexpr std::string_view prefix = "item.";
			if (source.rfind(prefix, 0) == 0)
			{
				const GuiDataValue* value = modelItem.Find(
					source.substr(prefix.size())
				);
				return value
					? GuiDataValueToText(*value)
					: std::string{};
			}
			if (!source.empty())
			{
				std::string value = ReplaceItemId(source, modelItem.id);
				if (context.textResolver)
				{
					const std::string resolved = context.textResolver(value);
					if (!resolved.empty())
					{
						value = resolved;
					}
				}
				return valuePrefix.empty()
					? value
					: valuePrefix + value;
			}
			return fallback;
		};
		const std::string normalSprite = resolveItemSprite(
			item.definition->spriteSource,
			item.definition->spriteName,
			item.definition->spriteValuePrefix
		);
		std::string pressedSprite = resolveItemSprite(
			item.definition->pressedSpriteSource,
			item.definition->pressedSpriteName,
			item.definition->spriteValuePrefix
		);
		if (pressedSprite.empty())
		{
			pressedSprite = normalSprite;
		}

		auto position = item.rect;
		if (layoutMode == "overlap")
		{
			const int available = std::max(0, binding.viewport.width - binding.item.width);
			const int step = visibleItemIndices.size() < 2 ? 0
				: std::min(binding.item.width + binding.spacing, available / static_cast<int>(visibleItemIndices.size() - 1));
			position.x = binding.viewport.x + static_cast<int>(item.index) * step;
			position.y = binding.viewport.y;
		}
		else if (layoutMode == "markers")
		{
			const auto coordinate = [](const GuiDataValue* value) -> std::optional<int64_t> {
				if (const auto* integer = std::get_if<int64_t>(value))
				{
					if (*integer >= INT32_MIN && *integer <= INT32_MAX) return *integer;
				}
				if (const auto* number = std::get_if<double>(value))
				{
					if (std::isfinite(*number) && *number >= INT32_MIN && *number <= INT32_MAX)
						return std::llround(*number);
				}
				return {};
			};
			const auto horizontal = coordinate(modelItem.Find(item.definition->markerXSource));
			const auto vertical = coordinate(modelItem.Find(item.definition->markerYSource));
			if (!horizontal || !vertical) continue;
			const auto left = binding.viewport.x + *horizontal;
			const auto top = binding.viewport.y + *vertical + binding.leadingSpacing;
			if (left < INT32_MIN || left > INT32_MAX || top < INT32_MIN || top > INT32_MAX
				|| left + position.width <= binding.clipRect.x || top + position.height <= binding.clipRect.y
				|| left >= binding.clipRect.x + binding.clipRect.width || top >= binding.clipRect.y + binding.clipRect.height) continue;
			position.x = static_cast<int>(left);
			position.y = static_cast<int>(top);
		}

        output.items.push_back({
            item.definition,
			modelIndex,
            modelItem.id,
            position,
            item.visible && (!binding.wholeRows || (item.index >= static_cast<std::size_t>(firstRow)
                && item.index < static_cast<std::size_t>(firstRow + capacity))),
            enabled,
            modelItem.id == runtime.selectedItemId
                || (inputState.pressed != nullptr
                    && inputState.pressedSnapshot.listName == list
                    && (!listSlot || inputState.pressedSnapshot.listSlot == listSlot)
                    && (inputState.pressedSnapshot.listItemId
                        ? inputState.pressedSnapshot.listItemId == modelItem.id
                        : inputState.pressedSnapshot.listIndex == static_cast<int>(modelIndex))),
			item.zOrder,
			normalSprite,
			pressedSprite
        });
    }

    return output;
}

namespace
{

void SetActionSource(GuiActionEvent& event, const GuiResolvedWidget& widget)
{
    event.sourceWidgetName = widget.definition ? widget.definition->name : std::string{};
    event.sourceListName = widget.listName;
    event.sourceListIndex = widget.listIndex;
    event.hasItemId = widget.listIndex >= 0 && widget.listItemId != 0;
    if (event.hasItemId) event.itemId = widget.listItemId;
}

void AddAction(
    std::vector<GuiActionEvent>& output,
    const GuiResolvedWidget* widget,
    GuiActionPhase phase,
    const std::string& action
)
{
    if (widget && !action.empty())
    {
        GuiActionEvent event{widget, phase, action};
        SetActionSource(event, *widget);
        output.push_back(std::move(event));
    }
}

std::string FormatNumber(double value)
{
	std::ostringstream stream;
	stream << std::fixed << std::setprecision(6) << value;
	std::string output = stream.str();
	while (!output.empty() && output.back() == '0')
	{
		output.pop_back();
	}
	if (!output.empty() && output.back() == '.')
	{
		output.pop_back();
	}
	return output.empty() ? "0" : output;
}

bool AttachDragParameters(
	GuiActionEvent& event,
	const GuiResolvedWidget& widget,
	const std::vector<GuiResolvedWidget>& widgets,
	const GuiRuntimeInputState& state,
	int mouseX,
	int mouseY
)
{
	const gui::WidgetDefinition& definition = *widget.definition;
	SetActionSource(event, widget);
	gui::GuiRect track = widget.rect;
	const auto* bar = widget.scrollbarOwner;
	const bool onTrack = bar && definition.name == bar->trackName && !bar->sliderName.empty();
	const auto sameRow = [&](const GuiResolvedWidget& candidate) {
		return candidate.listName == widget.listName && candidate.listSlot == widget.listSlot
			&& (widget.listItemId ? candidate.listItemId == widget.listItemId : candidate.listIndex == widget.listIndex);
	};
	const auto* thumb = &widget;
	if (onTrack)
	{
		const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& candidate) {
			return candidate.visible && candidate.definition && candidate.scrollbarOwner == bar
				&& candidate.definition->name == bar->sliderName && sameRow(candidate);
		});
		if (found == widgets.end()) return false;
		thumb = &*found;
	}
	else if (!definition.dragTrackName.empty())
	{
		const auto named = [&](const GuiResolvedWidget& candidate) {
			return candidate.visible && candidate.definition && candidate.definition->name == definition.dragTrackName
				&& (!bar || candidate.scrollbarOwner == bar);
		};
		auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& candidate) {
			return named(candidate) && sameRow(candidate);
		});
		if (found == widgets.end() && !widget.listName.empty())
			found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& candidate) {
				return named(candidate) && candidate.listName.empty();
			});
		if (found == widgets.end()) return false;
		track = found->rect;
	}
	const std::string axis = Lower(definition.dragAxis);
	const bool vertical = axis == "vertical" || axis == "y";
	const double thumbLength = vertical ? thumb->rect.height : thumb->rect.width;
	const double grab = onTrack ? thumbLength / 2.0 : (vertical ? state.dragGrabOffsetY : state.dragGrabOffsetX);
	const double mousePosition = (vertical ? mouseY : mouseX) - grab;
	const double trackStart = vertical ? track.y : track.x;
	const double trackLength = (vertical ? track.height : track.width) - thumbLength;
	double normalized = trackLength > 0 ? std::clamp((mousePosition - trackStart) / trackLength, 0.0, 1.0)
		: bar ? 0.0 : std::clamp(mousePosition - trackStart, 0.0, 1.0);
	if (definition.dragInverted)
	{
		normalized = 1.0 - normalized;
	}
	double minimum = definition.dragMinimum;
	double maximum = definition.dragMaximum;
	if (maximum < minimum)
	{
		std::swap(minimum, maximum);
	}
	double value = minimum + normalized * (maximum - minimum);
	if (definition.dragStep > 0.0f)
	{
		const double steps = bar && std::floor(definition.dragStep) == definition.dragStep
			? std::floor(std::nearbyint(value - minimum) / definition.dragStep)
			: std::round((value - minimum) / definition.dragStep);
		value = minimum + steps * definition.dragStep;
		value = std::clamp(value, minimum, maximum);
		normalized = maximum > minimum
			? (value - minimum) / (maximum - minimum)
			: 0.0;
	}

	event.parameters["normalized"] = FormatNumber(normalized);
	event.parameters["value"] = FormatNumber(value);
	event.parameters["dragx"] = std::to_string(mouseX);
	event.parameters["dragy"] = std::to_string(mouseY);
	event.parameters["deltax"] = std::to_string(
		mouseX - state.dragStartMouseX
	);
	event.parameters["deltay"] = std::to_string(
		mouseY - state.dragStartMouseY
	);
	event.parameters["stepdeltax"] = std::to_string(
		mouseX - state.dragLastMouseX
	);
	event.parameters["stepdeltay"] = std::to_string(
		mouseY - state.dragLastMouseY
	);
	if (!definition.dragValueSource.empty())
	{
		event.parameters["target"] = definition.dragValueSource;
	}
	if (definition.dragSteps > 0)
	{
		const int stepIndex = std::clamp(
			static_cast<int>(std::lround(
				normalized * (definition.dragSteps - 1)
			)) + 1,
			1,
			definition.dragSteps
		);
		event.parameters["stepindex"] = std::to_string(stepIndex);
	}
	return true;
}

}

bool GuiEventRouter::SynchronizeInput(
    const std::vector<GuiResolvedWidget>& widgets, GuiRuntimeInputState& state) const
{
    const bool lostFocus = !state.focusedKey.empty() && !FindFocusedWidget(widgets, state);
    if (lostFocus)
    {
        const auto found = state.textEdits.find(state.focusedKey);
        if (found != state.textEdits.end()) found->second.ClearPreedit();
        state.focusedKey.clear();
        state.focusedDefinition = nullptr;
    }
    std::unordered_map<std::string, const WidgetDefinition*> editableKeys;
    for (const auto& widget : widgets)
    {
        if (IsFocusable(widget) && widget.definition->type == WidgetType::EditBox)
            editableKeys.emplace(GuiInputWidgetKey(widget), widget.definition);
    }
    for (auto iterator = state.textEdits.begin(); iterator != state.textEdits.end();)
    {
        const auto current = editableKeys.find(iterator->first);
        if (current == editableKeys.end() || current->second != iterator->second.definition_)
            iterator = state.textEdits.erase(iterator);
        else ++iterator;
    }
    const auto synchronizePointer = [&](std::string& key, const GuiResolvedWidget*& pointer,
        GuiResolvedWidget& snapshot) {
        const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
            return !key.empty() && widget.definition && widget.definition == snapshot.definition
                && widget.visible && widget.enabled && widget.opacity > 0.0f && WidgetKey(&widget) == key;
        });
        if (found == widgets.end())
        {
            key.clear();
            pointer = nullptr;
            snapshot = {};
        }
        else
        {
            pointer = &*found;
            snapshot = *found;
        }
    };
    synchronizePointer(state.hoveredKey, state.hovered, state.hoveredSnapshot);
    synchronizePointer(state.pressedKey, state.pressed, state.pressedSnapshot);
    if (state.pressedKey.empty()) state.dragging = false;
    return lostFocus;
}

void GuiEventRouter::ResetInput(GuiRuntimeInputState& state) const
{
    state = {};
}

bool GuiEventRouter::SetFocus(
    const std::vector<GuiResolvedWidget>& widgets, GuiRuntimeInputState& state,
    const GuiResolvedWidget* target) const
{
    SynchronizeInput(widgets, state);
    std::string key;
    if (target)
    {
        const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
            return &widget == target;
        });
        if (found == widgets.end() || !IsFocusable(*found)) return false;
        key = GuiInputWidgetKey(*found);
        if (key.empty()) return false;
        if (found->definition->type == WidgetType::EditBox && state.textEdits.find(key) == state.textEdits.end())
        {
            const auto initial = found->initialEditText ? *found->initialEditText : GuiLayoutContext{}.ResolveCaption(*found->definition);
            if (!SetEditText(widgets, state, *found, initial)) return false;
        }
    }
    if (state.focusedKey != key)
    {
        const auto previous = state.textEdits.find(state.focusedKey);
        if (previous != state.textEdits.end())
        {
            previous->second.ClearPreedit();
            previous->second.anchor_ = previous->second.caret_;
        }
        state.focusedKey = std::move(key);
    }
    state.focusedDefinition = target ? target->definition : nullptr;
    return true;
}

bool GuiEventRouter::SetEditText(
    const std::vector<GuiResolvedWidget>& widgets, GuiRuntimeInputState& state,
    const GuiResolvedWidget& target, std::string_view text) const
{
    SynchronizeInput(widgets, state);
    const auto found = std::find_if(widgets.begin(), widgets.end(), [&](const auto& widget) {
        return &widget == &target;
    });
    if (found == widgets.end() || !IsFocusable(*found)
        || found->definition->type != WidgetType::EditBox || !ValidateEditText(text)) return false;
    const auto key = GuiInputWidgetKey(*found);
    if (key.empty()) return false;
    auto& edit = state.textEdits[key];
    edit.definition_ = found->definition;
    edit.text_ = text;
    edit.anchor_ = edit.caret_ = CodepointCount(text);
    edit.ClearPreedit();
    return true;
}

bool GuiEventRouter::SetTextSelection(
    const std::vector<GuiResolvedWidget>& widgets, GuiRuntimeInputState& state,
    std::size_t anchor, std::size_t caret) const
{
    SynchronizeInput(widgets, state);
    const auto found = state.textEdits.find(state.focusedKey);
    if (found == state.textEdits.end()) return false;
    auto& edit = found->second;
    const auto length = CodepointCount(edit.text_);
    edit.anchor_ = std::min(anchor, length);
    edit.caret_ = std::min(caret, length);
    edit.ClearPreedit();
    return true;
}

const GuiTextEditState* GuiEventRouter::FocusedText(const GuiRuntimeInputState& state) const
{
    const auto found = state.textEdits.find(state.focusedKey);
    return found == state.textEdits.end() ? nullptr : &found->second;
}

bool GuiEventRouter::WantsTextInput(const GuiRuntimeInputState& state) const
{
    return FocusedText(state) != nullptr;
}

GuiKeyboardResult GuiEventRouter::ProcessTextInput(
    const std::vector<GuiResolvedWidget>& widgets, GuiRuntimeInputState& state, std::string_view text) const
{
    GuiKeyboardResult result;
    result.focusChanged = SynchronizeInput(widgets, state);
    const auto found = state.textEdits.find(state.focusedKey);
    if (found == state.textEdits.end()) return result;
    result.consumed = true;
    result.widgetKey = state.focusedKey;
    auto& edit = found->second;
    if (!ValidateEditText(text)) result.error = "EditBox input must be single-line UTF-8 text";
    else if (!text.empty()) result.textChanged = edit.ReplaceSelection(text);
    result.text = edit.Text();
    return result;
}

GuiKeyboardResult GuiEventRouter::ProcessTextEditing(
    const std::vector<GuiResolvedWidget>& widgets, GuiRuntimeInputState& state,
    std::string_view preedit, int start, int length) const
{
    GuiKeyboardResult result;
    result.focusChanged = SynchronizeInput(widgets, state);
    const auto found = state.textEdits.find(state.focusedKey);
    if (found == state.textEdits.end()) return result;
    result.consumed = true;
    result.widgetKey = state.focusedKey;
    auto& edit = found->second;
    if (!ValidateEditText(preedit)) result.error = "EditBox preedit must be single-line UTF-8 text";
    else
    {
        edit.preedit_ = preedit;
        const auto count = CodepointCount(preedit);
        edit.preeditStart_ = std::min(static_cast<std::size_t>(std::max(0, start)), count);
        edit.preeditLength_ = std::min(static_cast<std::size_t>(std::max(0, length)), count - edit.preeditStart_);
    }
    result.text = edit.Text();
    return result;
}

GuiKeyboardResult GuiEventRouter::ProcessKey(
    const std::vector<GuiResolvedWidget>& widgets, GuiRuntimeInputState& state, const GuiKeyEvent& event) const
{
    GuiKeyboardResult result;
    result.focusChanged = SynchronizeInput(widgets, state);
    if (event.key == GuiKey::Unknown || event.alt || (event.control && event.key != GuiKey::SelectAll)) return result;
    const auto* focused = FindFocusedWidget(widgets, state);
    if (event.key == GuiKey::Tab)
    {
        std::vector<const GuiResolvedWidget*> candidates;
        for (const auto& widget : widgets)
        {
            if (IsFocusable(widget) && !GuiInputWidgetKey(widget).empty()) candidates.push_back(&widget);
        }
        std::stable_sort(candidates.begin(), candidates.end(), [](const auto* left, const auto* right) {
            return left->order < right->order;
        });
        if (candidates.empty()) return result;
        result.consumed = true;
        if (event.repeat) return result;
        auto current = std::find(candidates.begin(), candidates.end(), focused);
        const auto currentIndex = static_cast<std::size_t>(current - candidates.begin());
        const std::size_t index = current == candidates.end()
            ? (event.shift ? candidates.size() - 1 : 0)
            : event.shift ? (currentIndex == 0 ? candidates.size() - 1 : currentIndex - 1)
                : (currentIndex + 1) % candidates.size();
        const auto previous = state.focusedKey;
        const auto* edit = FocusedText(state);
        result.cancelComposition = edit && !edit->Preedit().empty();
        if (!SetFocus(widgets, state, candidates[index]))
        {
            result.cancelComposition = false;
            result.error = "EditBox focus requires a valid single-line UTF-8 binding";
        }
        result.focusChanged = result.focusChanged || previous != state.focusedKey;
        result.widgetKey = state.focusedKey;
        return result;
    }
    if (!focused) return result;
    result.widgetKey = state.focusedKey;
    const auto editable = state.textEdits.find(state.focusedKey);
    auto* edit = editable == state.textEdits.end() ? nullptr : &editable->second;
    if (edit) result.text = edit->Text();
    if (event.key == GuiKey::Escape)
    {
        result.consumed = true;
        if (edit && !edit->Preedit().empty())
        {
            edit->ClearPreedit();
            result.cancelComposition = true;
        }
        else if (!event.repeat)
        {
            SetFocus(widgets, state, nullptr);
            result.focusChanged = true;
        }
        return result;
    }
    if (edit && !edit->Preedit().empty())
    {
        result.consumed = true;
        return result;
    }
    if (event.key == GuiKey::Text)
    {
        result.consumed = edit != nullptr;
        return result;
    }
    if (event.key == GuiKey::Enter || event.key == GuiKey::Space)
    {
        if (edit)
        {
            result.consumed = true;
            result.submitted = event.key == GuiKey::Enter && !event.repeat;
        }
        else if (!edit && !focused->definition->actions.onClick.empty())
        {
            result.consumed = true;
            if (!event.repeat) AddAction(result.actions, focused, GuiActionPhase::Click, focused->definition->actions.onClick);
        }
        return result;
    }
    if (!edit) return result;
    result.consumed = true;
    const auto count = CodepointCount(edit->text_);
    switch (event.key)
    {
    case GuiKey::SelectAll:
        edit->anchor_ = 0;
        edit->caret_ = count;
        break;
    case GuiKey::Left:
    case GuiKey::Right:
    case GuiKey::Home:
    case GuiKey::End:
        if (event.key == GuiKey::Home) edit->caret_ = 0;
        else if (event.key == GuiKey::End) edit->caret_ = count;
        else if (!event.shift && edit->anchor_ != edit->caret_)
            edit->caret_ = event.key == GuiKey::Left ? std::min(edit->anchor_, edit->caret_)
                : std::max(edit->anchor_, edit->caret_);
        else if (event.key == GuiKey::Left && edit->caret_ > 0) --edit->caret_;
        else if (event.key == GuiKey::Right && edit->caret_ < count) ++edit->caret_;
        if (!event.shift) edit->anchor_ = edit->caret_;
        break;
    case GuiKey::Backspace:
    case GuiKey::Delete:
        if (edit->anchor_ == edit->caret_)
        {
            if (event.key == GuiKey::Backspace && edit->caret_ > 0) --edit->anchor_;
            else if (event.key == GuiKey::Delete && edit->caret_ < count) ++edit->anchor_;
        }
        result.textChanged = edit->ReplaceSelection({});
        break;
    default:
        result.consumed = false;
        break;
    }
    result.text = edit->Text();
    return result;
}

std::vector<GuiActionEvent> GuiEventRouter::ProcessMove(
    const std::vector<GuiResolvedWidget>& widgets,
    GuiRuntimeInputState& state,
    int mouseX,
    int mouseY
) const
{
    SynchronizeInput(widgets, state);
    std::vector<GuiActionEvent> output;
    const GuiResolvedWidget* target = HitTestRuntimeWidgets(
        widgets,
        mouseX,
        mouseY,
        true
    );

    const std::string targetKey = WidgetKey(target);
    if (targetKey == state.hoveredKey)
    {
        return output;
    }

    if (!state.hoveredKey.empty())
    {
        AddAction(
            output,
            &state.hoveredSnapshot,
            GuiActionPhase::HoverLeave,
            state.hoveredSnapshot.definition
                ? state.hoveredSnapshot.definition
                    ->actions.onHoverLeave
                : std::string{}
        );
    }

    if (target && target->definition)
    {
        AddAction(
            output,
            target,
            GuiActionPhase::HoverEnter,
            target->definition->actions.onHoverEnter
        );
    }

    state.hovered = target;
    state.hoveredKey = targetKey;
    if (target)
    {
        state.hoveredSnapshot = *target;
    }
    else
    {
        state.hoveredSnapshot = {};
    }
    return output;
}

std::vector<GuiActionEvent> GuiEventRouter::ProcessDragMove(
	const std::vector<GuiResolvedWidget>& widgets,
	GuiRuntimeInputState& state,
	int mouseX,
	int mouseY
) const
{
	SynchronizeInput(widgets, state);
	std::vector<GuiActionEvent> output;
	if (state.pressedKey.empty()
		|| !state.pressedSnapshot.definition
		|| !state.pressedSnapshot.definition->draggable)
	{
		return output;
	}

	if (!state.dragging)
	{
		state.dragging = true;
		GuiActionEvent start{
			&state.pressedSnapshot,
			GuiActionPhase::DragStart,
			state.pressedSnapshot.definition->actions.onDragStart
		};
		const bool startBound = AttachDragParameters(
			start,
			state.pressedSnapshot,
			widgets,
			state,
			state.dragStartMouseX,
			state.dragStartMouseY
		);
		if (startBound && !start.action.empty())
		{
			output.push_back(std::move(start));
		}
	}

	GuiActionEvent drag{
		&state.pressedSnapshot,
		GuiActionPhase::Drag,
		state.pressedSnapshot.definition->actions.onDrag
	};
	const bool dragBound = AttachDragParameters(
		drag,
		state.pressedSnapshot,
		widgets,
		state,
		mouseX,
		mouseY
	);
	if (dragBound && !drag.action.empty())
	{
		output.push_back(std::move(drag));
	}
	state.dragLastMouseX = mouseX;
	state.dragLastMouseY = mouseY;
	return output;
}

std::vector<GuiActionEvent> GuiEventRouter::ProcessPress(
    const std::vector<GuiResolvedWidget>& widgets,
    GuiRuntimeInputState& state,
    int mouseX,
    int mouseY
) const
{
    SynchronizeInput(widgets, state);
    std::vector<GuiActionEvent> output;
    state.pressed = HitTestRuntimeWidgets(
        widgets,
        mouseX,
        mouseY,
        false
    );
    state.pressedKey = WidgetKey(state.pressed);
    state.secondaryPressedKey.clear();
    if (state.pressed)
    {
        state.pressedSnapshot = *state.pressed;
		state.dragStartMouseX = mouseX;
		state.dragStartMouseY = mouseY;
		state.dragLastMouseX = mouseX;
		state.dragLastMouseY = mouseY;
		state.dragGrabOffsetX = mouseX - state.pressed->rect.x;
		state.dragGrabOffsetY = mouseY - state.pressed->rect.y;
		state.dragging = false;
    }
    else
    {
        state.pressedSnapshot = {};
    }

    if (!SetFocus(widgets, state, state.pressed && IsFocusable(*state.pressed) ? state.pressed : nullptr))
        SetFocus(widgets, state, nullptr);

    if (state.pressed && state.pressed->definition)
    {
        AddAction(
            output,
            state.pressed,
            GuiActionPhase::Press,
            state.pressed->definition->actions.onPress
        );
		if (state.pressed->definition->draggable && state.pressed->definition->actions.onDragStart.empty())
		{
			GuiActionEvent drag{
				state.pressed,
				GuiActionPhase::Drag,
				state.pressed->definition->actions.onDrag
			};
			const bool pressBound = AttachDragParameters(
				drag,
				*state.pressed,
				widgets,
				state,
				mouseX,
				mouseY
			);
			if (pressBound && !drag.action.empty())
			{
				output.push_back(std::move(drag));
			}
		}
    }

    return output;
}

std::vector<GuiActionEvent> GuiEventRouter::ProcessRelease(
    const std::vector<GuiResolvedWidget>& widgets,
    GuiRuntimeInputState& state,
    int mouseX,
    int mouseY
) const
{
    SynchronizeInput(widgets, state);
    std::vector<GuiActionEvent> output;
    const GuiResolvedWidget* target = HitTestRuntimeWidgets(
        widgets,
        mouseX,
        mouseY,
        false
    );
    const GuiResolvedWidget* pressed = state.pressedKey.empty()
        ? nullptr
        : &state.pressedSnapshot;
    const std::string targetKey = WidgetKey(target);

    if (pressed && pressed->definition)
    {
		if (state.dragging && pressed->definition->draggable)
		{
			GuiActionEvent dragEnd{
				pressed,
				GuiActionPhase::DragEnd,
				pressed->definition->actions.onDragEnd
			};
			const bool endBound = AttachDragParameters(
				dragEnd,
				*pressed,
				widgets,
				state,
				mouseX,
				mouseY
			);
			if (endBound && !dragEnd.action.empty())
			{
				output.push_back(std::move(dragEnd));
			}
		}
        AddAction(
            output,
            pressed,
            GuiActionPhase::Release,
            pressed->definition->actions.onRelease
        );

        if (!state.dragging && state.pressedKey == targetKey)
        {
            AddAction(
                output,
                pressed,
                GuiActionPhase::Click,
                pressed->definition->actions.onClick
            );
        }
    }

    state.pressed = nullptr;
    state.pressedKey.clear();
	state.dragging = false;
    return output;
}

std::vector<GuiActionEvent> GuiEventRouter::ProcessSecondaryButton(
    const std::vector<GuiResolvedWidget>& widgets, GuiRuntimeInputState& state,
    int mouseX, int mouseY, bool pressed
) const
{
    SynchronizeInput(widgets, state);
    const auto* target = HitTestRuntimeWidgets(widgets, mouseX, mouseY, false);
    const bool bound = state.pressedKey.empty() && target && target->definition && !target->definition->actions.onRightClick.empty();
    std::vector<GuiActionEvent> events;
    if (pressed) state.secondaryPressedKey = bound ? GuiInputWidgetKey(*target) : std::string{};
    else
    {
        if (bound && state.secondaryPressedKey == GuiInputWidgetKey(*target))
            AddAction(events, target, GuiActionPhase::Click, target->definition->actions.onRightClick);
        state.secondaryPressedKey.clear();
    }
    return events;
}

int GetClickedListIndex(
    const std::vector<GuiActionEvent>& events,
    std::string_view listName
)
{
    for (const GuiActionEvent& event : events)
    {
        if (event.phase != GuiActionPhase::Click
            || !event.widget
            || event.widget->listName != listName)
        {
            continue;
        }

        return event.widget->listIndex;
    }

    return -1;
}

}
