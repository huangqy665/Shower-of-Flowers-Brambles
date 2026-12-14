#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "gui_interpreter.hpp"

namespace dillen::presentation::gui
{


class GuiConditionEnvironment
{
public:
    void Set(
        std::string name,
        std::string value
    );

    void SetBool(
        std::string name,
        bool value
    );

    bool Evaluate(
        std::string_view expression
    ) const;

private:
    std::unordered_map<std::string, std::string> values_;
};

enum class GuiActionPhase
{
    HoverEnter,
    HoverLeave,
    Press,
    Release,
    Click,
    DragStart,
    Drag,
    DragEnd
};

struct GuiActionEvent
{
    const GuiResolvedWidget* widget = nullptr;
    GuiActionPhase phase = GuiActionPhase::Click;
    std::string action;
    uint64_t itemId = 0;
    bool hasItemId = false;
    std::unordered_map<std::string, std::string> parameters;
    std::string sourceWidgetName;
    std::string sourceListName;
    int sourceListIndex = -1;
};

enum class GuiKey
{
    Unknown,
    Left,
    Right,
    Home,
    End,
    Backspace,
    Delete,
    Tab,
    Enter,
    Escape,
    Space,
    Text,
    SelectAll
};

struct GuiKeyEvent
{
    GuiKey key = GuiKey::Unknown;
    bool shift = false;
    bool control = false;
    bool alt = false;
    bool repeat = false;
};

class GuiTextEditState
{
public:
    const WidgetDefinition* Definition() const { return definition_; }
    const std::string& Text() const { return text_; }
    std::size_t Caret() const { return caret_; }
    std::size_t Anchor() const { return anchor_; }
    const std::string& Preedit() const { return preedit_; }
    std::size_t PreeditStart() const { return preeditStart_; }
    std::size_t PreeditLength() const { return preeditLength_; }

private:
    friend class GuiEventRouter;
    const WidgetDefinition* definition_ = nullptr;
    std::string text_;
    std::size_t caret_ = 0;
    std::size_t anchor_ = 0;
    std::string preedit_;
    std::size_t preeditStart_ = 0;
    std::size_t preeditLength_ = 0;
    void ClearPreedit();
    bool ReplaceSelection(std::string_view text);
};

struct GuiKeyboardResult
{
    bool consumed = false;
    bool textChanged = false;
    bool submitted = false;
    bool focusChanged = false;
    bool cancelComposition = false;
    std::string error;
    std::string widgetKey;
    std::string text;
    std::vector<GuiActionEvent> actions;
};

std::string GuiInputWidgetKey(const GuiResolvedWidget& widget);

struct GuiRuntimeInputState
{
    const GuiResolvedWidget* hovered = nullptr;
    const GuiResolvedWidget* pressed = nullptr;
    GuiResolvedWidget hoveredSnapshot;
    GuiResolvedWidget pressedSnapshot;
    std::string hoveredKey;
    std::string pressedKey;
    std::string secondaryPressedKey;
	bool dragging = false;
	int dragStartMouseX = 0;
	int dragStartMouseY = 0;
	int dragLastMouseX = 0;
	int dragLastMouseY = 0;
	int dragGrabOffsetX = 0;
	int dragGrabOffsetY = 0;
    std::string focusedKey;
    const WidgetDefinition* focusedDefinition = nullptr;
    std::unordered_map<std::string, GuiTextEditState> textEdits;
};

struct GuiTextEditVisual
{
    GuiTextCommand command;
    std::string widgetKey;
    bool focused = false;
    std::size_t caretCodepoint = 0;
    std::size_t selectionStartCodepoint = 0;
    std::size_t selectionLengthCodepoints = 0;
    std::size_t preeditStartCodepoint = 0;
    std::size_t preeditLengthCodepoints = 0;
};

std::vector<GuiTextEditVisual> BuildGuiTextEditVisuals(
    const std::vector<GuiResolvedWidget>& widgets,
    const GuiRuntimeInputState& state,
    const GuiLayoutContext& context = {}
);

struct GuiListRuntimeState
{
    int scrollOffset = 0;
    uint64_t selectedItemId = 0;
};

struct GuiListItemRuntimeLayout
{
    const gui::WidgetDefinition* definition = nullptr;
    std::size_t itemIndex = 0;
    uint64_t itemId = 0;
    gui::GuiRect rect;
    bool visible = true;
    bool enabled = true;
    bool pressed = false;
	int zOrder = 0;
	std::string normalSpriteName;
	std::string pressedSpriteName;
};

struct GuiListRuntimeLayout
{
    gui::GuiRect viewport;
    gui::GuiRect clipRect;
    std::vector<GuiListItemRuntimeLayout> items;
    gui::GuiRect scrollbar;
    std::string scrollbarTrackSprite;
    std::string scrollbarThumbSprite;
    int minimumScrollbarThumbSize = 0;
    int contentHeight = 0;
    int maximumScroll = 0;
    int rowStep = 1;
    int scrollOffset = 0;
};

GuiListRuntimeLayout BuildGuiListRuntimeLayout(
    const gui::GuiInterpreter& interpreter,
    std::string_view windowName,
    std::string_view listName,
    const GuiListModel& model,
    const GuiListRuntimeState& runtime,
    const GuiRuntimeInputState& inputState,
    const gui::GuiLayoutContext& context = {},
    const gui::WidgetDefinition* listSlot = nullptr
);

class GuiListRuntimeStore
{
public:
    GuiListRuntimeState& Get(
        std::string_view listName
    );

    const GuiListRuntimeState* Find(
        std::string_view listName
    ) const;

    void ScrollBy(
        std::string_view listName,
        int delta,
        int maximumScroll
    );

    void Clear();

private:
    std::unordered_map<
        std::string,
        GuiListRuntimeState
    > states_;
};

class GuiWindowRuntime
{
public:
    bool Bind(
        const gui::GuiInterpreter& interpreter,
        std::string_view windowName
    );

    bool BindFirstWindowWithCustomType(
        const gui::GuiInterpreter& interpreter,
        std::string_view customType
    );

    bool IsBound() const
    {
        return interpreter_ != nullptr && !windowName_.empty();
    }

    const std::string& Name() const
    {
        return windowName_;
    }

    const gui::GuiInterpreter& Interpreter() const
    {
        return *interpreter_;
    }

    const gui::WindowDefinition* Definition() const;

    bool BeginMove(const std::vector<GuiResolvedWidget>& widgets, int mouseX, int mouseY);
    bool MoveTo(int mouseX, int mouseY);
    void EndMove() { moving_ = false; }
    bool IsMoving() const { return moving_; }
    int OffsetX() const { return offsetX_; }
    int OffsetY() const { return offsetY_; }

    std::string FindFirstWidgetName(
        gui::WidgetType type
    ) const;

    std::vector<gui::GuiResolvedWidget> ResolveLayout(
        const gui::GuiLayoutContext& context = {}
    ) const;

    std::vector<gui::GuiResolvedWidget> InstantiateListWidgets(
        std::string_view listName,
        std::size_t itemCount,
        int scrollOffset,
        const gui::GuiLayoutContext& context = {},
        const gui::WidgetDefinition* listSlot = nullptr
    ) const;

    std::vector<gui::GuiTextCommand> BuildTextCommands(
        const gui::GuiLayoutContext& context = {}
    ) const;

    std::vector<gui::GuiTextCommand> BuildListTextCommands(
        std::string_view listName,
        const gui::GuiLayoutContext& context = {},
        const gui::WidgetDefinition* listSlot = nullptr
    ) const;

    bool ResolveListBinding(
        std::string_view listName,
        gui::GuiListBinding& output,
        const gui::GuiLayoutContext& context = {},
        const gui::WidgetDefinition* listSlot = nullptr
    ) const;

    GuiListRuntimeLayout BuildListRuntimeLayout(
        std::string_view listName,
        const GuiListModel& model,
        const GuiListRuntimeState& runtime,
        const GuiRuntimeInputState& inputState,
        const gui::GuiLayoutContext& context = {},
        const gui::WidgetDefinition* listSlot = nullptr
    ) const;

private:
    const gui::GuiInterpreter* interpreter_ = nullptr;
    std::string windowName_;
    GuiLayoutContext WithPlacement(const GuiLayoutContext& context) const;
    int offsetX_ = 0;
    int offsetY_ = 0;
    int startMouseX_ = 0;
    int startMouseY_ = 0;
    int startOffsetX_ = 0;
    int startOffsetY_ = 0;
    bool moving_ = false;
};

class GuiEventRouter
{
public:
    bool SynchronizeInput(
        const std::vector<GuiResolvedWidget>& widgets,
        GuiRuntimeInputState& state
    ) const;

    void ResetInput(GuiRuntimeInputState& state) const;

    bool SetFocus(
        const std::vector<GuiResolvedWidget>& widgets,
        GuiRuntimeInputState& state,
        const GuiResolvedWidget* target
    ) const;

    bool SetEditText(
        const std::vector<GuiResolvedWidget>& widgets,
        GuiRuntimeInputState& state,
        const GuiResolvedWidget& target,
        std::string_view text
    ) const;

    bool SetTextSelection(
        const std::vector<GuiResolvedWidget>& widgets,
        GuiRuntimeInputState& state,
        std::size_t anchor,
        std::size_t caret
    ) const;

    const GuiTextEditState* FocusedText(const GuiRuntimeInputState& state) const;
    bool WantsTextInput(const GuiRuntimeInputState& state) const;

    GuiKeyboardResult ProcessKey(
        const std::vector<GuiResolvedWidget>& widgets,
        GuiRuntimeInputState& state,
        const GuiKeyEvent& event
    ) const;

    GuiKeyboardResult ProcessTextInput(
        const std::vector<GuiResolvedWidget>& widgets,
        GuiRuntimeInputState& state,
        std::string_view text
    ) const;

    GuiKeyboardResult ProcessTextEditing(
        const std::vector<GuiResolvedWidget>& widgets,
        GuiRuntimeInputState& state,
        std::string_view preedit,
        int start,
        int length
    ) const;

    std::vector<GuiActionEvent> ProcessMove(
        const std::vector<GuiResolvedWidget>& widgets,
        GuiRuntimeInputState& state,
        int mouseX,
        int mouseY
    ) const;

	std::vector<GuiActionEvent> ProcessDragMove(
		const std::vector<GuiResolvedWidget>& widgets,
		GuiRuntimeInputState& state,
		int mouseX,
		int mouseY
	) const;

    std::vector<GuiActionEvent> ProcessPress(
        const std::vector<GuiResolvedWidget>& widgets,
        GuiRuntimeInputState& state,
        int mouseX,
        int mouseY
    ) const;

    std::vector<GuiActionEvent> ProcessRelease(
        const std::vector<GuiResolvedWidget>& widgets,
        GuiRuntimeInputState& state,
        int mouseX,
        int mouseY
    ) const;

    std::vector<GuiActionEvent> ProcessSecondaryButton(
        const std::vector<GuiResolvedWidget>& widgets, GuiRuntimeInputState& state,
        int mouseX, int mouseY, bool pressed
    ) const;
};

int GetClickedListIndex(
    const std::vector<GuiActionEvent>& events,
    std::string_view listName
);

}
