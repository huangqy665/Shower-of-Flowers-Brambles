#include "map_session.hpp"
#include "gui_canvas.hpp"
#include "map_camera.hpp"
#include "province_centroids.hpp"

#include <algorithm>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <utility>

namespace dillen::map_host {

void check_bridge(dillen_map_handle handle, std::int32_t status)
{
    if (status) return;
    const auto* error = dillen_map_error(handle);
    throw std::runtime_error(error && *error ? error : "Map session operation failed");
}

namespace {

enum class Action
{
    Pointer, MiddleDown, MiddleUp, Key, Text, Editing, Pick, Hover, Mode, Step, Toggle, Cancel
};

struct Input
{
    Action action = Action::Pointer;
    SDL_Point pixel{};
    SDL_FPoint motion{};
    std::uint32_t flags{}, code{}, scan{};
    double wheel{};
    std::string text;
    std::uint64_t ticket{}, view_revision{};

    bool hover() const
    {
        return action == Action::Pointer && !flags && !wheel && !scan;
    }
};

std::uint32_t semantic_key(const SDL_KeyboardEvent& event)
{
    switch (event.key)
    {
    case SDLK_LEFT: return DILLEN_GUI_KEY_LEFT;
    case SDLK_RIGHT: return DILLEN_GUI_KEY_RIGHT;
    case SDLK_HOME: return DILLEN_GUI_KEY_HOME;
    case SDLK_END: return DILLEN_GUI_KEY_END;
    case SDLK_BACKSPACE: return DILLEN_GUI_KEY_BACKSPACE;
    case SDLK_DELETE: return DILLEN_GUI_KEY_DELETE;
    case SDLK_TAB: return DILLEN_GUI_KEY_TAB;
    case SDLK_RETURN:
    case SDLK_KP_ENTER: return DILLEN_GUI_KEY_ENTER;
    case SDLK_ESCAPE: return DILLEN_GUI_KEY_ESCAPE;
    case SDLK_SPACE: return DILLEN_GUI_KEY_SPACE;
    case SDLK_A:
        if (event.mod & (SDL_KMOD_CTRL | SDL_KMOD_GUI)) return DILLEN_GUI_KEY_SELECT_ALL;
        break;
    }
    return DILLEN_GUI_KEY_UNKNOWN;
}

std::uint32_t declared_scan(SDL_Scancode scan)
{
    if ((scan >= SDL_SCANCODE_A && scan <= SDL_SCANCODE_BACKSLASH)
        || (scan >= SDL_SCANCODE_SEMICOLON && scan <= SDL_SCANCODE_SLASH)
        || (scan >= SDL_SCANCODE_F1 && scan <= SDL_SCANCODE_F12)
        || (scan >= SDL_SCANCODE_INSERT && scan <= SDL_SCANCODE_UP))
        return static_cast<std::uint32_t>(scan);
    return 0;
}

bool same_pixel(SDL_Point first, SDL_Point second)
{
    return first.x == second.x && first.y == second.y;
}

bool same_view(const RenderSnapshot& first, const RenderSnapshot& second)
{
    return first.width == second.width && first.height == second.height
        && first.camera.look_at_u == second.camera.look_at_u
        && first.camera.look_at_v == second.camera.look_at_v
        && first.camera.distance == second.camera.distance
        && first.camera.bend == second.camera.bend
        && first.camera.orientation_locked == second.camera.orientation_locked
        && first.camera.orientation_v == second.camera.orientation_v;
}

template<typename Element>
SharedArray<Element> read_array(dillen_map_handle handle, std::uint32_t kind)
{
    dillen_map_buffer buffer{};
    buffer.struct_size = sizeof(buffer);
    check_bridge(handle, dillen_map_get_buffer(handle, kind, 0, &buffer));
    if (buffer.byte_count % sizeof(Element) || buffer.byte_count > SIZE_MAX
        || (buffer.byte_count && !buffer.data))
        throw std::runtime_error("Invalid map buffer extent");
    if (!buffer.byte_count) return std::make_shared<const std::vector<Element>>();
    const auto* begin = static_cast<const Element*>(buffer.data);
    const auto count = static_cast<std::size_t>(buffer.byte_count / sizeof(Element));
    return std::make_shared<const std::vector<Element>>(begin, begin + count);
}

struct Overlay
{
    std::uint64_t paths{}, selection{};
    std::uint32_t count{};
    SDL_Rect box{};
};

class SessionState
{
public:
    explicit SessionState(dillen_map_handle handle) : handle_(handle) {}

    void initialize()
    {
        gui_ = gui_info().available != 0;
    }

    std::shared_ptr<const RenderSnapshot> project(const RenderSnapshot& request, std::uint32_t acknowledged)
    {
        auto frame = std::make_shared<RenderSnapshot>(request);
        frame->uploads.reset();
        capture_.capture(handle_, *frame, projected_ ? projected_.get() : &request, acknowledged);
        capture_links(*frame, projected_.get());
        projected_ = frame;
        return frame;
    }

    std::shared_ptr<const RenderSnapshot> run(const std::vector<Input>& commands,
        double elapsed, SDL_Point size, std::uint64_t completed, std::uint32_t acknowledged,
        const RenderSnapshot* previous, const TickDispatcher& dispatchTick)
    {
        for (const auto& command : commands)
        {
            try { dispatch(command, previous); }
            catch (const std::exception& error) { pause(error); }
        }
        if (gui_ && elapsed > 0)
        {
            try { UpdateFrame(handle_, elapsed, dispatchTick); }
            catch (const std::exception& error) { pause(error); }
        }

        auto snapshot = std::make_shared<RenderSnapshot>();
        snapshot->completed = completed;
        snapshot->width = size.x;
        snapshot->height = size.y;
        snapshot->camera.struct_size = sizeof(snapshot->camera);
        check(dillen_map_get_camera(handle_, size.x, size.y, &snapshot->camera));
        snapshot->view_revision = previous ? previous->view_revision + !same_view(*previous, *snapshot) : 1;
        snapshot->pose = previous && snapshot->view_revision == previous->view_revision
            ? previous->pose : std::make_shared<const presentation::MapCameraController>(ReadCamera(handle_));
        if (gui_) capture_.capture(handle_, *snapshot, projected_ ? projected_.get() : previous, acknowledged);
        projected_.reset();
        snapshot->state = info();
        capture_layers(*snapshot, previous);
#ifdef DILLEN_DESKTOP_SMOKE
        static const bool inspectIcons = SDL_getenv("DILLEN_SMOKE_ICONS") != nullptr
            || SDL_getenv("DILLEN_SMOKE_CHAIN_STEPS") != nullptr;
        if (inspectIcons && snapshot->state.begun)
            snapshot->icon_smoke = std::make_shared<const MapIconSmokeFrame>(ReadMapIconSmoke(handle_));
#endif
        snapshot->over_gui = over_gui_;
        snapshot->dragging = dragging_;
        snapshot->click = click_;
        return snapshot;
    }

private:
    dillen_map_handle handle_;
    GuiCapture capture_;
    std::shared_ptr<const RenderSnapshot> projected_;
    bool gui_{}, over_gui_{}, dragging_{}, selecting_{}, secondary_{}, suppress_text_{};
    std::uint32_t press_modifiers_{};
    SDL_Point press_pixel_{};
    std::uint64_t ticket_{};
    std::optional<MapClick> click_;

    void check(std::int32_t status) const
    {
        check_bridge(handle_, status);
    }

    void pause(const std::exception& error)
    {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Map session: %s", error.what());
        check(dillen_map_set_paused(handle_, 1));
    }

    dillen_gui_info gui_info() const
    {
        dillen_gui_info result{};
        result.struct_size = sizeof(result);
        check(dillen_gui_get_info(handle_, &result));
        return result;
    }

    dillen_map_info info() const
    {
        dillen_map_info result{};
        result.struct_size = sizeof(result);
        check(dillen_map_get_info(handle_, &result));
        return result;
    }

    Overlay overlay() const
    {
        Overlay result;
        auto& box = result.box;
        check(dillen_map_overlay_details(handle_, &result.paths, &result.selection,
            &result.count, &box.x, &box.y, &box.w, &box.h));
        return result;
    }

    void capture_links(RenderSnapshot& snapshot, const RenderSnapshot* previous) const
    {
        std::uint64_t selection{};
        check(dillen_map_overlay_state(handle_, &selection, &snapshot.link_revision));
        snapshot.links = !previous || previous->link_revision != snapshot.link_revision
            ? read_array<float>(handle_, DILLEN_MAP_OVERLAY_LINKS) : previous->links;
    }

    void capture_layers(RenderSnapshot& snapshot, const RenderSnapshot* previous)
    {
        const auto versions = ReadLayerVersions(handle_);
        snapshot.tick = versions.tick;
        snapshot.treeVariants = versions.treeVariants;
        snapshot.hover_enabled = versions.hoverEnabled;
        snapshot.palette_revision = versions.palette;
        snapshot.visibility_revision = versions.visibility;
        snapshot.group_revision = versions.groups;
        snapshot.mode_revision = versions.mode;
        if (!previous || previous->mode_revision != snapshot.mode_revision)
            snapshot.mode = dillen_map_current_mode(handle_);
        else
            snapshot.mode = previous->mode;
        if (!previous || previous->palette_revision != snapshot.palette_revision)
        {
            snapshot.palette = read_array<std::uint8_t>(handle_, DILLEN_MAP_PALETTE);
            snapshot.stripes = read_array<std::uint8_t>(handle_, DILLEN_MAP_PATTERN_PALETTE);
        }
        else
        {
            snapshot.palette = previous->palette;
            snapshot.stripes = previous->stripes;
        }
        snapshot.visibility = !previous || previous->visibility_revision != snapshot.visibility_revision
            ? read_array<std::uint8_t>(handle_, DILLEN_MAP_VISIBILITY) : previous->visibility;
        snapshot.groups = !previous || previous->group_revision != snapshot.group_revision
            ? read_array<std::uint16_t>(handle_, DILLEN_MAP_BOUNDARY_GROUPS) : previous->groups;
        capture_links(snapshot, previous);
        const auto details = overlay();
        snapshot.path_revision = details.paths;
        snapshot.selection_revision = details.selection;
        snapshot.selection_count = details.count;
        snapshot.box = details.box;
        snapshot.paths = !previous || previous->path_revision != snapshot.path_revision
            ? read_array<float>(handle_, DILLEN_MAP_OVERLAY_PATHS) : previous->paths;
    }

    void cancel()
    {
        check(dillen_map_cancel_gesture(handle_));
        selecting_ = false;
        click_.reset();
    }

    void gui_pointer(const Input& input)
    {
        std::uint32_t consumed{};
        if (gui_)
            check(dillen_gui_pointer(handle_, input.pixel.x, input.pixel.y, input.flags, input.wheel, &consumed));
        over_gui_ = consumed != 0;
    }

    void pointer(const Input& input)
    {
        if (dragging_ && input.scan)
        {
            check(dillen_map_camera_drag(handle_, input.motion.x, input.motion.y));
            return;
        }
        if (selecting_ && secondary_)
        {
            const double delta_x = static_cast<double>(input.pixel.x) - press_pixel_.x;
            const double delta_y = static_cast<double>(input.pixel.y) - press_pixel_.y;
            if (delta_x * delta_x + delta_y * delta_y >= 16) selecting_ = false;
        }
        gui_pointer(input);
        const auto flags = input.flags & 31u;
        if (flags == DILLEN_GUI_RELEASE || flags == DILLEN_GUI_SECONDARY_RELEASE)
        {
            if (selecting_ && !over_gui_ && secondary_ == (flags == DILLEN_GUI_SECONDARY_RELEASE))
            {
                click_ = MapClick{++ticket_, input.pixel, overlay().selection, info().begun,
                    secondary_, press_modifiers_};
            }
            selecting_ = false;
        }
        else if (flags == DILLEN_GUI_PRESS || flags == DILLEN_GUI_SECONDARY_PRESS)
        {
            secondary_ = flags == DILLEN_GUI_SECONDARY_PRESS;
            press_modifiers_ = input.flags & DILLEN_POINTER_MODIFIERS;
            selecting_ = !dragging_ && !over_gui_ && (!secondary_ || gui_);
            press_pixel_ = input.pixel;
            click_.reset();
        }
        else if (!over_gui_ && input.wheel)
        {
            click_.reset();
            check(dillen_map_camera_zoom(handle_, input.wheel, input.code));
        }
    }

    void pick(const Input& input, const RenderSnapshot* previous)
    {
        if (!click_ || click_->ticket != input.ticket) return;
        const auto pending = *click_;
        click_.reset();
        if (!previous || previous->view_revision != input.view_revision
            || pending.begun != info().begun || pending.selection_revision != overlay().selection) return;
        std::uint32_t accepted = 1;
        const auto target = gui_ && pending.secondary
            ? ResolveSecondaryTarget(handle_, input.code, pending.pixel.x, pending.pixel.y) : input.code;
        if (gui_)
        {
            if (pending.secondary)
                check(dillen_gui_secondary_pick_modified(handle_, target, pending.modifiers, &accepted));
            else
                check(dillen_gui_map_pick_modified(handle_, input.code, pending.pixel.x, pending.pixel.y, pending.modifiers, &accepted));
        }
        dillen_map_pick_result result{};
        result.struct_size = sizeof(result);
        check(dillen_map_pick(handle_, target, gui_ ? 0u : 1u, &result));
        SDL_Log("DILLEN_MAP_PICK dense=%u source=%u entity=%llu accepted=%s",
            result.dense_index, result.source_id, static_cast<unsigned long long>(result.entity_id),
            accepted ? "True" : "False");
    }

    void dispatch(const Input& input, const RenderSnapshot* previous)
    {
        std::uint32_t consumed{};
        const bool suppressed = std::exchange(suppress_text_, false);
        switch (input.action)
        {
        case Action::Cancel:
            cancel();
            dragging_ = false;
            break;
        case Action::MiddleDown:
            cancel();
            gui_pointer(input);
            dragging_ = !over_gui_;
            break;
        case Action::MiddleUp:
            dragging_ = false;
            break;
        case Action::Pointer:
            pointer(input);
            break;
        case Action::Key:
            cancel();
            check(dillen_gui_key_input(handle_, input.code, input.flags, input.scan, &consumed));
            suppress_text_ = consumed && (input.code != DILLEN_GUI_KEY_SPACE || !gui_info().wants_text_input);
            break;
        case Action::Text:
            if (!suppressed) check(dillen_gui_text_input(handle_, input.text.c_str(), &consumed));
            break;
        case Action::Editing:
            check(dillen_gui_text_editing(handle_, input.text.c_str(), input.code, input.scan, &consumed));
            break;
        case Action::Hover:
            if (gui_) PublishMapHover(handle_, dragging_ || over_gui_ ? 0u : input.code);
            break;
        case Action::Pick:
            pick(input, previous);
            break;
        case Action::Mode:
            check(dillen_map_refresh(handle_, input.text.c_str()));
            break;
        case Action::Step:
        {
            if (!info().begun) check(dillen_map_begin(handle_));
            check(dillen_map_set_paused(handle_, 0));
            std::uint64_t completed{};
            check(dillen_map_advance(handle_, 1, &completed));
            check(dillen_map_set_paused(handle_, 1));
            break;
        }
        case Action::Toggle:
        {
            const auto state = info();
            if (!state.begun) check(dillen_map_begin(handle_));
            check(dillen_map_set_paused(handle_, state.begun && !state.paused));
            break;
        }
        }
    }
};

}

struct MapSession::Impl
{
    SDL_Window* window;
    GuiCanvas canvas;
    SessionState state;
    const presentation::ProvinceCentroids anchors;
    std::optional<presentation::MapCameraController> camera;
    std::uint64_t camera_ticket{}, preview_revision = UINT64_C(1) << 63;
    bool camera_drag{};
    SDL_Thread* thread{};
    SDL_Thread* clock_thread{};
    std::mutex gate;
    std::condition_variable changed, clock_ready;
    std::function<void()> tick;
    std::exception_ptr tick_error;
    bool clock_active{}, clock_stop{};
    std::shared_ptr<const RenderSnapshot> projection_request, aligned;
    std::vector<Input> pending;
    SDL_Point viewport;
    double elapsed{};
    bool pulse_pending = true;
    bool stopping{};
    std::uint64_t submitted{};
    std::uint32_t acknowledged{};
    std::shared_ptr<const RenderSnapshot> published;
    std::exception_ptr failure;

    struct Request
    {
        SDL_Point pixel;
        std::uint64_t view_revision;
        std::uint64_t ticket;
    };
    std::optional<Request> request;
    std::uint64_t last_ticket{}, presented_view{}, last_hover_view{}, anchor_view{};
    SDL_Point last_hover{-1, -1}, anchor_pixel{-1, -1};
    std::uint32_t anchor_dense{}, hover_dense{};
    double hover_elapsed{};
    SDL_Keymod modifiers = SDL_GetModState();
    bool gui_available{}, block_hover{}, hover_enabled{};

    Impl(dillen_map_handle handle, SDL_Window* target, int width, int height)
        : window(target), canvas(target), state(handle), anchors(ReadAnchors(handle)), viewport{std::max(1, width), std::max(1, height)}
    {
        thread = start_thread("Dillen session", &worker);
    }

    SDL_Thread* start_thread(const char* name, SDL_ThreadFunction entry)
    {
        const auto properties = SDL_CreateProperties();
        if (!properties) throw std::runtime_error(SDL_GetError());
        SDL_Thread* started = nullptr;
        if (SDL_SetPointerProperty(properties, SDL_PROP_THREAD_CREATE_ENTRY_FUNCTION_POINTER,
                reinterpret_cast<void*>(entry))
            && SDL_SetPointerProperty(properties, SDL_PROP_THREAD_CREATE_USERDATA_POINTER, this)
            && SDL_SetStringProperty(properties, SDL_PROP_THREAD_CREATE_NAME_STRING, name)
            && SDL_SetNumberProperty(properties, SDL_PROP_THREAD_CREATE_STACKSIZE_NUMBER, 16 * 1024 * 1024))
            started = SDL_CreateThreadWithProperties(properties);
        SDL_DestroyProperties(properties);
        if (!started) throw std::runtime_error(SDL_GetError());
        return started;
    }

    ~Impl()
    {
        {
            std::lock_guard lock(gate);
            stopping = true;
        }
        changed.notify_all();
        SDL_WaitThread(thread, nullptr);
        if (clock_thread)
        {
            {
                std::lock_guard lock(gate);
                clock_stop = true;
            }
            clock_ready.notify_one();
            SDL_WaitThread(clock_thread, nullptr);
        }
    }

    static int SDLCALL advance_clock(void* data)
    {
        auto& self = *static_cast<Impl*>(data);
        for (;;)
        {
            std::function<void()> job;
            {
                std::unique_lock lock(self.gate);
                self.clock_ready.wait(lock, [&] { return self.clock_stop || self.tick; });
                if (self.clock_stop) return 0;
                job.swap(self.tick);
            }
            std::exception_ptr error;
            try { job(); }
            catch (...) { error = std::current_exception(); }
            {
                std::lock_guard lock(self.gate);
                self.tick_error = error;
                self.clock_active = false;
            }
            self.changed.notify_all();
        }
    }

    void advance(std::function<void()> job)
    {
        if (!clock_thread) clock_thread = start_thread("Dillen clock", &advance_clock);
        std::unique_lock lock(gate);
        tick = std::move(job);
        clock_active = true;
        clock_ready.notify_one();
        std::exception_ptr projection_error;
        while (clock_active)
        {
            changed.wait(lock, [&] { return !clock_active || (projection_request && !projection_error && !stopping); });
            if (!clock_active) break;
            auto next = projection_request;
            const auto uploaded = acknowledged;
            lock.unlock();
            std::shared_ptr<const RenderSnapshot> frame;
            try { frame = state.project(*next, uploaded); }
            catch (...) { projection_error = std::current_exception(); }
            lock.lock();
            if (projection_request == next) projection_request.reset();
            aligned = std::move(frame);
        }
        projection_request.reset();
        if (tick_error) std::rethrow_exception(tick_error);
        if (projection_error) std::rethrow_exception(projection_error);
    }

    static int SDLCALL worker(void* data)
    {
        auto& self = *static_cast<Impl*>(data);
        try { self.run(); }
        catch (...)
        {
            {
                std::lock_guard lock(self.gate);
                self.failure = std::current_exception();
                self.stopping = true;
            }
            self.changed.notify_one();
            return 1;
        }
        return 0;
    }

    void run()
    {
        state.initialize();
        std::vector<Input> commands;
        std::shared_ptr<const RenderSnapshot> previous;
        for (;;)
        {
            double interval;
            SDL_Point size;
            std::uint64_t completed;
            std::uint32_t uploaded;
            {
                std::unique_lock lock(gate);
                changed.wait(lock, [this] { return stopping || pulse_pending || !pending.empty(); });
                if (stopping) return;
                commands.swap(pending);
                completed = submitted;
                size = viewport;
                uploaded = acknowledged;
                interval = std::exchange(elapsed, 0.0);
                pulse_pending = false;
            }
            auto snapshot = state.run(commands, interval, size, completed, uploaded, previous.get(),
                [this](std::function<void()> job) { advance(std::move(job)); });
            commands.clear();
            {
                std::lock_guard lock(gate);
                published = snapshot;
                aligned.reset();
            }
            if (!previous) changed.notify_one();
            previous = std::move(snapshot);
        }
    }

    void camera_input(const Input& input)
    {
        if (input.action == Action::Cancel || input.action == Action::MiddleUp)
        {
            camera_drag = false;
            return;
        }
        const bool begin = input.action == Action::MiddleDown;
        if (!begin && !input.wheel && !(input.scan && camera_drag && input.action == Action::Pointer)) return;
        std::shared_ptr<const RenderSnapshot> frame;
        {
            std::lock_guard lock(gate);
            frame = published;
        }
        if (begin || input.wheel)
        {
            const bool covered = frame->frame && covers_camera(*frame->frame, input.pixel, input.wheel != 0);
            if (begin) camera_drag = !covered;
            if (begin || covered) return;
        }
        if (!camera || frame->completed >= camera_ticket) camera = *frame->pose;
        if (input.wheel)
        {
            double longitude{}, latitude{};
            const bool anchored = anchors.Find(input.code, longitude, latitude);
            camera->Zoom(input.wheel, anchored, longitude, latitude);
        }
        else camera->Drag(input.motion.x, input.motion.y);
        camera_ticket = submitted + 1;
        ++preview_revision;
    }

    void post(Input command)
    {
        {
            std::lock_guard lock(gate);
            if (stopping) return;
            if (command.hover() && !pending.empty() && pending.back().hover())
                pending.back() = std::move(command);
            else
                pending.push_back(std::move(command));
            ++submitted;
        }
        changed.notify_one();
    }

    void hover(std::uint32_t dense)
    {
        if (!hover_enabled || hover_dense == dense) return;
        hover_dense = dense;
        Input input;
        input.action = Action::Hover;
        input.code = dense;
        post(std::move(input));
    }

    float density() const
    {
        const float scale = SDL_GetWindowPixelDensity(window);
        return scale > 0 ? scale : 1.0f;
    }

    SDL_Point pixel(float horizontal, float vertical) const
    {
        const auto scale = density();
        return {static_cast<int>(horizontal * scale), static_cast<int>(vertical * scale)};
    }

    SDL_Point mouse() const
    {
        float horizontal{}, vertical{};
        SDL_GetMouseState(&horizontal, &vertical);
        return pixel(horizontal, vertical);
    }

    void present(const RenderSnapshot& snapshot)
    {
        presented_view = snapshot.view_revision;
        block_hover = snapshot.dragging || snapshot.over_gui;
        if (hover_enabled != snapshot.hover_enabled)
        {
            hover_enabled = snapshot.hover_enabled;
            hover_dense = 0;
            last_hover_view = 0;
        }
    }
};

MapSession::MapSession(dillen_map_handle borrowed_handle, SDL_Window* window, int width, int height)
    : impl_(std::make_unique<Impl>(borrowed_handle, window, width, height))
{
    std::unique_lock lock(impl_->gate);
    impl_->changed.wait(lock, [this] { return impl_->published || impl_->failure; });
    if (impl_->failure) std::rethrow_exception(impl_->failure);
    impl_->gui_available = impl_->published->gui.available != 0;
}

MapSession::~MapSession() = default;

void MapSession::handle_event(const SDL_Event& event)
{
    if (const auto* target = SDL_GetWindowFromEvent(&event); target && target != impl_->window) return;
    Input input;
    switch (event.type)
    {
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        impl_->modifiers = SDL_GetModState();
        return;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        impl_->modifiers = SDL_KMOD_NONE;
        impl_->anchor_view = impl_->last_hover_view = 0;
        impl_->request.reset();
        input.action = Action::Cancel;
        break;
    case SDL_EVENT_MOUSE_MOTION:
    {
        const auto& motion = event.motion;
        const auto scale = impl_->density();
        input.pixel = {static_cast<int>(motion.x * scale), static_cast<int>(motion.y * scale)};
        input.motion = {motion.xrel * scale, motion.yrel * scale};
        if (motion.state & SDL_BUTTON_LMASK) input.flags = DILLEN_GUI_DRAG;
        if (motion.state & SDL_BUTTON_MMASK) input.scan = 1;
        break;
    }
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
    {
        const auto& button = event.button;
        const bool down = event.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
        input.pixel = impl_->pixel(button.x, button.y);
        if (button.button == SDL_BUTTON_MIDDLE)
            input.action = down ? Action::MiddleDown : Action::MiddleUp;
        else
        {
            if (button.button == SDL_BUTTON_LEFT)
                input.flags = down ? DILLEN_GUI_PRESS : DILLEN_GUI_RELEASE;
            else if (button.button == SDL_BUTTON_RIGHT)
                input.flags = down ? DILLEN_GUI_SECONDARY_PRESS : DILLEN_GUI_SECONDARY_RELEASE;
            else
                return;
            if (impl_->modifiers & SDL_KMOD_SHIFT) input.flags |= DILLEN_POINTER_SHIFT;
            if (impl_->modifiers & SDL_KMOD_CTRL) input.flags |= DILLEN_POINTER_CONTROL;
        }
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL:
    {
        const auto& wheel = event.wheel;
        if (!wheel.y) return;
        input.pixel = impl_->pixel(wheel.mouse_x, wheel.mouse_y);
        input.wheel = wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -wheel.y : wheel.y;
        if (impl_->anchor_view == impl_->presented_view && same_pixel(impl_->anchor_pixel, input.pixel))
            input.code = impl_->anchor_dense;
        break;
    }
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_KEY_DOWN:
        impl_->modifiers = event.key.mod;
        if (event.type == SDL_EVENT_KEY_UP || !impl_->gui_available) return;
        input.action = Action::Key;
        input.code = semantic_key(event.key);
        input.scan = declared_scan(event.key.scancode);
        if (event.key.mod & SDL_KMOD_SHIFT) input.flags |= DILLEN_GUI_SHIFT;
        if (event.key.mod & SDL_KMOD_CTRL) input.flags |= DILLEN_GUI_CONTROL;
        if (event.key.mod & SDL_KMOD_ALT) input.flags |= DILLEN_GUI_ALT;
        if (event.key.repeat) input.flags |= DILLEN_GUI_REPEAT;
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (!impl_->gui_available || !event.text.text) return;
        input.action = Action::Text;
        input.text = event.text.text;
        break;
    case SDL_EVENT_TEXT_EDITING:
        if (!impl_->gui_available || !event.edit.text) return;
        input.action = Action::Editing;
        input.text = event.edit.text;
        input.code = static_cast<std::uint32_t>(std::max(0, event.edit.start));
        input.scan = static_cast<std::uint32_t>(std::max(0, event.edit.length));
        break;
    default:
        return;
    }
    impl_->camera_input(input);
    impl_->post(std::move(input));
}

void MapSession::pulse(double elapsed_seconds, int width, int height)
{
    impl_->hover_elapsed += elapsed_seconds;
    {
        std::lock_guard lock(impl_->gate);
        const SDL_Point size{std::max(1, width), std::max(1, height)};
        if (!same_pixel(impl_->viewport, size)) ++impl_->preview_revision;
        impl_->viewport = size;
        impl_->elapsed += elapsed_seconds;
        impl_->pulse_pending = true;
    }
    impl_->changed.notify_one();
}

std::shared_ptr<const RenderSnapshot> MapSession::latest() const
{
    auto& host = *impl_;
    std::shared_ptr<const RenderSnapshot> snapshot;
    {
        std::lock_guard lock(host.gate);
        if (host.failure) std::rethrow_exception(host.failure);
        if (host.aligned && host.aligned->view_revision == host.preview_revision) return host.aligned;
        snapshot = host.published;
    }
    const bool pending = host.camera && snapshot->completed < host.camera_ticket;
    if (!pending && snapshot->width == host.viewport.x && snapshot->height == host.viewport.y) return snapshot;
    auto preview = std::make_shared<RenderSnapshot>(*snapshot);
    preview->width = host.viewport.x;
    preview->height = host.viewport.y;
    if (pending) preview->pose = std::make_shared<const presentation::MapCameraController>(*host.camera);
    preview->camera = ProjectCamera(*preview->pose, preview->width, preview->height);
    if (same_view(*preview, *snapshot)) return snapshot;
    preview->view_revision = host.preview_revision;
    preview->camera_pending = true;
    preview->map_projected = false;
    preview->links.reset();
    {
        std::lock_guard lock(host.gate);
        if (host.aligned && host.aligned->view_revision == host.preview_revision) return host.aligned;
        if (host.clock_active && host.published == snapshot
            && (!host.projection_request || host.projection_request->view_revision != preview->view_revision))
        {
            host.projection_request = preview;
            host.changed.notify_one();
        }
    }
    return preview;
}

std::optional<SDL_Point> MapSession::request_pick(const RenderSnapshot& snapshot)
{
    auto& host = *impl_;
    host.present(snapshot);
    host.request.reset();
    if (snapshot.camera_pending || host.block_hover || SDL_GetMouseFocus() != host.window
        || snapshot.width != host.viewport.x || snapshot.height != host.viewport.y)
    {
        host.last_hover_view = 0;
        host.hover(0);
    }
    if (snapshot.camera_pending)
    {
        host.anchor_view = host.last_hover_view = 0;
        return {};
    }
    if (snapshot.width != host.viewport.x || snapshot.height != host.viewport.y)
    {
        if (snapshot.click) host.last_ticket = snapshot.click->ticket;
        host.anchor_view = host.last_hover_view = 0;
        return {};
    }
    const auto inside = [&](SDL_Point pixel) {
        return pixel.x >= 0 && pixel.y >= 0 && pixel.x < snapshot.width && pixel.y < snapshot.height;
    };
    if (snapshot.click && snapshot.click->ticket != host.last_ticket)
    {
        const auto& click = *snapshot.click;
        host.last_ticket = click.ticket;
        if (click.begun == snapshot.state.begun && click.selection_revision == snapshot.selection_revision
            && inside(click.pixel))
        {
            host.request = Impl::Request{click.pixel, snapshot.view_revision, click.ticket};
            return click.pixel;
        }
    }
    if (host.block_hover || host.hover_elapsed < 0.075 || SDL_GetMouseFocus() != host.window) return {};
    const auto pixel = host.mouse();
    if (!inside(pixel))
    {
        host.last_hover_view = 0;
        host.hover(0);
        return {};
    }
    if (host.last_hover_view == host.presented_view && same_pixel(pixel, host.last_hover)) return {};
    host.hover_elapsed = 0;
    host.last_hover_view = host.presented_view;
    host.last_hover = pixel;
    host.request = Impl::Request{pixel, host.presented_view, 0};
    return pixel;
}

bool MapSession::pick_is_click() const noexcept
{
    return impl_->request && impl_->request->ticket != 0;
}

void MapSession::submit_pick(std::uint32_t dense_id)
{
    if (!impl_->request) return;
    const auto request = *impl_->request;
    impl_->request.reset();
    if (request.view_revision != impl_->presented_view) return;
    if (!request.ticket)
    {
        submit_hover(request.pixel, request.view_revision, dense_id);
        return;
    }
    impl_->anchor_pixel = request.pixel;
    impl_->anchor_view = request.view_revision;
    impl_->anchor_dense = dense_id;
    Input command{Action::Pick};
    command.code = dense_id;
    command.ticket = request.ticket;
    command.view_revision = request.view_revision;
    impl_->post(std::move(command));
}

void MapSession::submit_hover(SDL_Point pixel, std::uint64_t view_revision, std::uint32_t dense_id)
{
    if (impl_->last_hover_view != view_revision || !same_pixel(pixel, impl_->last_hover)) return;
    if (impl_->block_hover || impl_->presented_view != view_revision || !same_pixel(pixel, impl_->mouse()))
    {
        impl_->last_hover_view = 0;
        return;
    }
    impl_->anchor_pixel = pixel;
    impl_->anchor_view = view_revision;
    impl_->anchor_dense = dense_id;
    impl_->hover(dense_id);
}

void MapSession::draw_gui(const RenderSnapshot& snapshot)
{
    impl_->present(snapshot);
    impl_->canvas.draw(snapshot);
    if (snapshot.uploads)
    {
        std::lock_guard lock(impl_->gate);
        impl_->acknowledged = snapshot.gui.texture_revision;
    }
}

void MapSession::change_mode(std::string mode)
{
    Input command{Action::Mode};
    command.text = std::move(mode);
    impl_->post(std::move(command));
}

void MapSession::step()
{
    impl_->post({Action::Step});
}

void MapSession::toggle()
{
    impl_->post({Action::Toggle});
}

}
