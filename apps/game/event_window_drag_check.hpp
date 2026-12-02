#pragma once

#include "frontend.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace dillen::apps {

template<class Dispatch, class Rebuild>
void CheckPlayerEventWindowDrag(SDL_Window* shell, PlayerFrontend& frontend,
    presentation::gui::GuiWindowRuntime& window, Dispatch dispatch, Rebuild rebuild)
{
    namespace gui = presentation::gui;
    const auto require = [](bool passed, const char* message) { if (!passed) throw std::runtime_error(message); };
    const auto drain = [&] {
        SDL_Event pending{};
        int received;
        while ((received = SDL_PeepEvents(&pending, 1, SDL_GETEVENT, SDL_EVENT_FIRST, SDL_EVENT_LAST)) > 0)
            dispatch(pending);
        require(received == 0, "event drag: SDL event queue failed");
    };
    const auto pump = [&] { SDL_PumpEvents(); drain(); };
    const auto push = [&](SDL_Event input) {
        require(SDL_PushEvent(&input), "event drag: SDL did not queue input");
        drain();
    };
    const auto id = SDL_GetWindowID(shell);
    const auto synchronizePointer = [&](int horizontal, int vertical) {
        pump();
        int width = 0, height = 0;
        require(SDL_GetWindowSize(shell, &width, &height), "event drag: SDL window size unavailable");
        const double scale = PlayerUiViewport::Fit(width, height).scale;
        const SDL_FPoint target{static_cast<float>(horizontal * scale), static_cast<float>(vertical * scale)};
        const bool inside = target.x >= 0 && target.x < width && target.y >= 0 && target.y < height;
        const auto deadline = SDL_GetTicks() + 2000;
        SDL_FPoint local{}, actual{};
        do
        {
            SDL_WarpMouseInWindow(shell, target.x, target.y);
            pump();
            if (!inside) return target;
            SDL_GetMouseState(&local.x, &local.y);
            actual = local;
#ifdef _WIN32
            int originX = 0, originY = 0;
            require(SDL_GetWindowPosition(shell, &originX, &originY), "event drag: SDL client origin unavailable");
            SDL_GetGlobalMouseState(&actual.x, &actual.y);
            actual.x -= static_cast<float>(originX);
            actual.y -= static_cast<float>(originY);
#endif
            if (SDL_GetMouseFocus() == shell && SDL_GetKeyboardFocus() == shell
                && std::abs(local.x - target.x) <= 1 && std::abs(local.y - target.y) <= 1
                && std::abs(actual.x - target.x) <= 1 && std::abs(actual.y - target.y) <= 1) return target;
            SDL_Delay(5);
        } while (SDL_GetTicks() < deadline);
        std::ostringstream message;
        message << "event drag: pointer did not settle in SDL window " << id << " target=" << target.x << ',' << target.y
            << " SDL=" << local.x << ',' << local.y << " cursor=" << actual.x << ',' << actual.y
            << " mouseFocus=" << (SDL_GetMouseFocus() == shell) << " keyboardFocus=" << (SDL_GetKeyboardFocus() == shell);
        throw std::runtime_error(message.str());
    };
    const auto pointer = [&](SDL_EventType type, int horizontal, int vertical, Uint8 button = SDL_BUTTON_LEFT) {
        const auto target = synchronizePointer(horizontal, vertical);
        SDL_Event input{};
        input.type = type;
        if (type == SDL_EVENT_MOUSE_MOTION)
        {
            input.motion.windowID = id;
            input.motion.x = target.x;
            input.motion.y = target.y;
        }
        else
        {
            input.button.windowID = id; input.button.button = button;
            input.button.down = type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            input.button.x = target.x;
            input.button.y = target.y;
        }
        push(input);
    };
    const auto root = [&]() -> gui::GuiResolvedWidget {
        const auto found = std::find_if(frontend.modalWidgets.begin(), frontend.modalWidgets.end(), [&](const auto& widget) {
            return widget.visible && widget.enabled && widget.definition && widget.definition->type == gui::WidgetType::Window
                && widget.definition->name == window.Name();
        });
        require(found != frontend.modalWidgets.end(), "event drag: no active native window root");
        return *found;
    };
    const auto option = [&]() -> gui::GuiResolvedWidget {
        const auto found = std::find_if(frontend.modalWidgets.begin(), frontend.modalWidgets.end(), [](const auto& widget) {
            return widget.visible && widget.enabled && widget.listName == "event_options" && widget.listIndex >= 0;
        });
        require(found != frontend.modalWidgets.end(), "event drag: no interactive native event option");
        return *found;
    };
    const auto captured = [&] { return (SDL_GetWindowFlags(shell) & SDL_WINDOW_MOUSE_CAPTURE) != 0; };
    const auto initialRoot = root();
    require(initialRoot.definition->moveable && !initialRoot.definition->fullScreen, "event drag: expected native moveable=1");
    const int grabX = initialRoot.rect.x + 6, grabY = initialRoot.rect.y + 6;
    require(SDL_RaiseWindow(shell), "event drag: cannot raise acceptance window");
    synchronizePointer(grabX, grabY);

    struct ActionRestore {
        PlayerFrontend& frontend;
        decltype(PlayerFrontend::action) previous;
        ~ActionRestore() { frontend.action = std::move(previous); }
    } restore{frontend, frontend.action};
    const auto choice = option();
    int clicks = 0;
    frontend.action = [&](const gui::GuiActionEvent& action) {
        require(action.phase == gui::GuiActionPhase::Click && action.action == "event.choose" && action.hasItemId
            && action.itemId == choice.listItemId && action.sourceListName == choice.listName,
            "event drag: unexpected GUI action");
        ++clicks;
    };
    const int deltaX = 67, deltaY = choice.rect.height + 24;
    const auto before = frontend.modalWidgets;
    const auto textBefore = frontend.modalText;
    require(!textBefore.empty(), "event drag: native event text missing");
    pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, grabX - 12, grabY - 12);
    require(!window.IsMoving(), "event drag: press outside the window started a drag");
    pointer(SDL_EVENT_MOUSE_BUTTON_UP, grabX - 12, grabY - 12);
    pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, grabX, grabY, SDL_BUTTON_RIGHT);
    require(!window.IsMoving(), "event drag: right button started a drag");
    pointer(SDL_EVENT_MOUSE_BUTTON_UP, grabX, grabY, SDL_BUTTON_RIGHT);
    pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, grabX, grabY);
    require(window.IsMoving() && captured(), "event drag: native background did not capture the mouse");
    pointer(SDL_EVENT_MOUSE_BUTTON_UP, grabX, grabY, SDL_BUTTON_MIDDLE);
    require(window.IsMoving() && captured(), "event drag: unrelated button release stole capture");
    pointer(SDL_EVENT_MOUSE_MOTION, -12, -8);
    require(window.IsMoving() && root().rect.x == initialRoot.rect.x - 12 - grabX,
        "event drag: captured motion outside the client was lost");
    pointer(SDL_EVENT_MOUSE_BUTTON_UP, grabX + deltaX, grabY + deltaY);
    require(!window.IsMoving() && !captured() && clicks == 0, "event drag: release leaked capture or activated an option");
    rebuild();
    const auto shifted = [&](const auto& prior, const auto& current) {
        require(prior.size() == current.size(), "event drag: rebuilding changed native layout membership");
        for (std::size_t index = 0; index < prior.size(); ++index)
            require(prior[index].definition == current[index].definition && prior[index].rect.x + deltaX == current[index].rect.x
                && prior[index].rect.y + deltaY == current[index].rect.y, "event drag: widget/text/hit layout did not follow placement");
    };
    shifted(before, frontend.modalWidgets);
    shifted(textBefore, frontend.modalText);
    const auto moved = option();
    const int optionX = moved.rect.x + moved.rect.width / 2, optionY = moved.rect.y + moved.rect.height / 2;
    require(!moved.hasClipRect || (moved.clipRect.x == choice.clipRect.x + deltaX && moved.clipRect.y == choice.clipRect.y + deltaY),
        "event drag: option clip stayed at the old placement");
    pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, optionX, optionY);
    require(!window.IsMoving() && frontend.Input().pressed && frontend.Input().pressedSnapshot.listItemId == choice.listItemId,
        "event drag: moved option did not win the press");
    pointer(SDL_EVENT_MOUSE_BUTTON_UP, grabX + deltaX, grabY + deltaY);
    require(clicks == 0, "event drag: release outside an option clicked it");
    pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, grabX + deltaX, grabY + deltaY);
    if (!window.IsMoving() || !captured())
    {
        const auto rect = root().rect;
        const auto* hit = gui::HitTestGuiWidgets(frontend.modalWidgets, grabX + deltaX, grabY + deltaY);
        SDL_Log("event drag: second press=(%d,%d) root=(%d,%d) hit=%s mouseFocus=%d keyboardFocus=%d moving=%d captured=%d",
            grabX + deltaX, grabY + deltaY, rect.x, rect.y, hit && hit->definition ? hit->definition->name.c_str() : "(none)",
            SDL_GetMouseFocus() == shell, SDL_GetKeyboardFocus() == shell, window.IsMoving(), captured());
    }
    require(window.IsMoving() && captured(), "event drag: second capture failed");
    SDL_Event lost{};
    lost.type = SDL_EVENT_WINDOW_FOCUS_LOST; lost.window.windowID = id;
    push(lost);
    pointer(SDL_EVENT_MOUSE_MOTION, optionX, optionY);
    pointer(SDL_EVENT_MOUSE_BUTTON_UP, optionX, optionY);
    require(!window.IsMoving() && !captured() && clicks == 0 && root().rect.x == initialRoot.rect.x + deltaX,
        "event drag: focus loss left capture, movement or a pending click");
    pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, optionX, optionY);
    pointer(SDL_EVENT_MOUSE_BUTTON_UP, optionX, optionY);
    require(clicks == 1, "event drag: moved option did not dispatch exactly once");

    const auto toggleConsole = [&] {
        SDL_Event toggle{};
        toggle.type = SDL_EVENT_KEY_DOWN; toggle.key.windowID = id;
        toggle.key.scancode = SDL_SCANCODE_GRAVE; toggle.key.key = SDLK_GRAVE; toggle.key.down = true;
        push(toggle);
    };
    pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, grabX + deltaX, grabY + deltaY);
    toggleConsole();
    require(frontend.data.ResolveBool("app.console") && !window.IsMoving() && !captured(),
        "event drag: opening the console retained event capture");
    pointer(SDL_EVENT_MOUSE_BUTTON_UP, optionX, optionY);
    pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, grabX + deltaX, grabY + deltaY);
    require(!window.IsMoving(), "event drag: covered event window captured through the console");
    pointer(SDL_EVENT_MOUSE_BUTTON_UP, -12, -8);
    toggleConsole();
    pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, grabX + deltaX, grabY + deltaY);
    require(window.IsMoving() && captured(), "event drag: uncovered window did not regain input");
    pointer(SDL_EVENT_MOUSE_BUTTON_UP, -12, -8);
    require(!window.IsMoving() && !captured() && clicks == 1, "event drag: release outside client leaked capture or click");

    const auto original = window;
    require(window.Bind(frontend.Interpreter(), "console_entry_wnd"), "event drag: native fixed-window declaration missing");
    frontend.modalWidgets = window.ResolveLayout(frontend.Context(frontend.data));
    frontend.modalText.clear();
    frontend.Layout();
    const auto fixed = root();
    require(!fixed.definition->moveable && !fixed.definition->fullScreen && fixed.rect.width > 2 && fixed.rect.height > 2,
        "event drag: expected visible non-fullscreen native moveable=0 control");
    pointer(SDL_EVENT_MOUSE_BUTTON_DOWN, fixed.rect.x + 1, fixed.rect.y + 1);
    require(!window.IsMoving() && !captured(), "event drag: moveable=0 acquired capture");
    pointer(SDL_EVENT_MOUSE_MOTION, fixed.rect.x + 50, fixed.rect.y + 30);
    pointer(SDL_EVENT_MOUSE_BUTTON_UP, fixed.rect.x + 50, fixed.rect.y + 30);
    require(window.OffsetX() == 0 && window.OffsetY() == 0 && clicks == 1, "event drag: fixed window moved or clicked");
    window = original;
    rebuild();
}

}
