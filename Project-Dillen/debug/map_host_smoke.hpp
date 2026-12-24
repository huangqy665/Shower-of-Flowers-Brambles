#pragma once

#include "../lib/map/desktop/map_session.hpp"
#include "../lib/map/gl/surface_renderer.hpp"
#include <SDL3/SDL_opengl.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace dillen::map_host {

class DesktopSmoke
{
public:
    bool LobbyFrame(const RenderSnapshot& snapshot) const
    {
        return stage_ == Stage::Panel && snapshot.completed >= pending_;
    }

    bool NearFrame() const { return stage_ == Stage::Stable && frames_ == 60; }

    void Observe(const HoverResult& result)
    {
        if (stage_ != Stage::Hover || result.revision != view_ ||
            result.pixelX != land_.x || result.pixelY != land_.y) return;
        if (result.dense != hover_dense_) throw std::runtime_error("Asynchronous map pick changed province identity");
        SDL_Log("DILLEN_HOVER_READY dense=%u", static_cast<unsigned>(result.dense));
        hover_ready_ = true;
    }

    bool Update(const RenderSnapshot& snapshot, MapSession& session, SurfaceRenderer& surface)
    {
        if (stage_ == Stage::Done) return true;
        if (SDL_GetTicks() - started_ > 300000)
            throw std::runtime_error(std::string("Map host smoke timed out: ") + waiting_);
        const auto& state = snapshot.state;
        if (!state.prepared || !snapshot.gui.available || !snapshot.frame || snapshot.gui.quit_requested)
            throw std::runtime_error("Map host smoke requires a prepared session with a live desktop GUI");
        if (stage_ < Stage::Play && state.begun)
            throw std::runtime_error("World started before the lobby Play click");
        if (stage_ == Stage::Commit && snapshot.camera_pending && snapshot.tick < 24)
        {
            ++pending_frames_;
            if (snapshot.map_projected) ++aligned_frames_;
        }
        if (snapshot.camera_pending || snapshot.completed < pending_) return false;
        pending_ = snapshot.completed;

        const SDL_Point centre{snapshot.width / 2, snapshot.height / 2};
        const auto scale = [this](int offset) { return static_cast<int>(SDL_lround(offset * scale_)); };
        switch (stage_)
        {
        case Stage::Menu:
        {
            auto* window = SDL_GL_GetCurrentWindow();
            if (!window || !snapshot.gui.logical_width || !snapshot.gui.logical_height || state.selected_dense)
                throw std::runtime_error("Invalid initial menu, viewport or SDL context");
            window_id_ = SDL_GetWindowID(window);
            density_ = SDL_GetWindowPixelDensity(window);
            scale_ = (std::min)(double(snapshot.width) / snapshot.gui.logical_width,
                                double(snapshot.height) / snapshot.gui.logical_height);
            if (!window_id_ || density_ <= 0 || scale_ <= 0)
                throw std::runtime_error("Invalid map host smoke window dimensions");
            Motion(session, {centre.x - scale(309), centre.y + scale(250)});
            Next(Stage::SinglePlayer, "main menu button");
            break;
        }
        case Stage::SinglePlayer:
            if (!snapshot.over_gui) throw std::runtime_error("Single-player button did not receive menu hover");
            menu_revision_ = snapshot.gui.frame_revision;
            Click(session, {centre.x - scale(309), centre.y + scale(250)});
            Next(Stage::Lobby, "single-player lobby");
            break;
        case Stage::Lobby:
            if (snapshot.click) throw std::runtime_error("Single-player click leaked through the menu");
            if (!state.world_selected || snapshot.gui.frame_revision == menu_revision_) break;
            view_ = snapshot.view_revision;
            Drag(session, {scale(90), scale(60)}, SDL_BUTTON_MIDDLE);
            if (session.latest()->view_revision != view_)
                throw std::runtime_error("Camera preview ignored the bookmark panel");
            Next(Stage::Panel, "bookmark panel");
            break;
        case Stage::Panel:
            if (!snapshot.over_gui || snapshot.view_revision != view_ || snapshot.dragging)
                throw std::runtime_error("Lobby bookmark panel did not block the camera drag");
            SDL_Log("DILLEN_LOBBY_READY");
            Space(session);
            Drag(session, centre, SDL_BUTTON_RIGHT);
            Next(Stage::RightDrag, "lobby keyboard and secondary drag");
            break;
        case Stage::RightDrag:
            if (snapshot.click || snapshot.view_revision != view_ || !state.paused)
                throw std::runtime_error("Lobby Space or secondary drag affected the camera, selection or clock");
            Drag(session, centre, SDL_BUTTON_MIDDLE, SDL_getenv("DILLEN_SMOKE_OOB") || SDL_getenv("DILLEN_SMOKE_ICONS")
                ? SDL_Point{-96, 32} : SDL_Point{30, 18});
            if (session.latest()->view_revision == view_)
                throw std::runtime_error("Middle drag blocked on the simulation");
            Next(Stage::Pan, "middle-button pan");
            break;
        case Stage::Pan:
            if (snapshot.view_revision == view_ || snapshot.dragging)
                throw std::runtime_error("Middle drag did not move and release the map camera");
            distance_ = snapshot.camera.distance;
            Zoom(session, centre);
            if (!(session.latest()->camera.distance < distance_))
                throw std::runtime_error("Zoom blocked on the simulation");
            SDL_Log("DILLEN_CAMERA_IMMEDIATE drag=1 zoom=1 shield=1");
            Next(Stage::Zoom, "wheel zoom");
            break;
        case Stage::Zoom:
            if (!(snapshot.camera.distance < distance_) || state.selected_dense)
                throw std::runtime_error("Wheel did not zoom into an unselected lobby map");
            Next(Stage::Pick, "map pick");
            Click(session, centre);
            break;
        case Stage::Pick:
            if (snapshot.click)
            {
                if (snapshot.click->secondary || snapshot.click->begun)
                    throw std::runtime_error("Unexpected map pick in the lobby");
                ticket_ = snapshot.click->ticket;
                land_ = snapshot.click->pixel;
                break;
            }
            if (state.selected_dense)
            {
                if (!ticket_ || state.selected_dense > state.province_count || !state.world_selected)
                    throw std::runtime_error("Lobby selection did not originate from a valid map pick");
                SDL_Log("DILLEN_LOBBY_PICK ticket=%llu dense=%u",
                        static_cast<unsigned long long>(ticket_), state.selected_dense);
                view_ = snapshot.view_revision;
                hover_dense_ = surface.Pick(land_.x,land_.y);
                if (!hover_dense_) throw std::runtime_error("Missing identity at the selected province");
                surface.QueueHover(land_.x,land_.y,view_);
                Next(Stage::Hover, "asynchronous hover");
                break;
            }
            if (!ticket_ && !snapshot.over_gui)
                throw std::runtime_error("Map click did not produce a picking request");
            if (attempt_ == candidates_.size())
                throw std::runtime_error("No visible map pick selected a playable lobby province");
            ticket_ = 0;
            {
                const auto offset = candidates_[attempt_++];
                Click(session, {centre.x + scale(offset.x), centre.y + scale(offset.y)});
            }
            break;
        case Stage::Hover:
            if (!hover_ready_) break;
            distance_ = snapshot.camera.distance;
            for (int step = 0; step < 32; ++step) Zoom(session, land_);
            Next(Stage::Near, "near map");
            break;
        case Stage::Near:
            if (!(snapshot.camera.distance < distance_))
                throw std::runtime_error("Map did not approach the selected province");
            distance_ = snapshot.camera.distance;
            Zoom(session, land_);
            Next(Stage::Limit, "camera distance limit");
            break;
        case Stage::Limit:
            if (snapshot.camera.distance != distance_)
                throw std::runtime_error("Camera did not reach the declared near limit");
            SDL_Log("DILLEN_MAP_NEAR distance=%.6f", distance_);
            uploads_ = surface.VisibilityUploads();
            stable_since_ = SDL_GetTicks();
            Next(Stage::Stable, "retained GPU commands");
            break;
        case Stage::Stable:
            if (uploads_ != surface.VisibilityUploads() || !surface.DrawCalls())
                throw std::runtime_error("Static view rebuilt or dropped the visible surface");
            if (++frames_ <= 60) break;
            SDL_Log("DILLEN_GL_STABLE frames=60 visibility_uploads=0 map_draws=%zu elapsed_ms=%llu",
                surface.DrawCalls(),static_cast<unsigned long long>(SDL_GetTicks() - stable_since_));
            Click(session, {snapshot.width - scale(123), snapshot.height - scale(113)});
            Next(Stage::Play, "paused game after Play");
            break;
        case Stage::Play:
            if (snapshot.click) throw std::runtime_error("Play click leaked through the lobby");
            if (!state.begun) break;
            if (!state.world_selected || !state.paused)
                throw std::runtime_error("Play did not enter a paused world");
            if (state.selected_dense) break;
            Motion(session, {scale(269), scale(35)});
            Next(Stage::Topbar, "paused game topbar");
            break;
        case Stage::Topbar:
            if (!snapshot.over_gui || !state.begun || !state.world_selected || !state.paused)
                throw std::runtime_error("Paused world did not present an interactive topbar");
            SDL_Log("DILLEN_MAP_WORLD begun=True paused=True");
            if (SDL_getenv("DILLEN_SMOKE_ICONS"))
            {
                Click(session, {snapshot.width - scale(1280 - layers_[11].pixel), snapshot.height - scale(146)});
                Next(Stage::IconAir, "air map icons");
                break;
            }
            if (SDL_getenv("DILLEN_SMOKE_OOB"))
            {
                Click(session, {snapshot.width - scale(100), scale(103)});
                Next(Stage::CommandPanel, "outliner command panel");
                break;
            }
            if (SDL_getenv("DILLEN_SMOKE_CLOCK"))
            {
                Space(session);
                Next(Stage::Clock, "simulation clock");
                break;
            }
            if (SDL_getenv("DILLEN_SMOKE_LAYERS"))
            {
                Click(session, {snapshot.width - scale(1280 - layers_[0].pixel), snapshot.height - scale(146)});
                Next(Stage::Layers, "map layer menu");
                break;
            }
            Next(Stage::PanelStart, "desktop panels");
            break;
        case Stage::CommandPanel:
        {
            if (snapshot.click || !snapshot.selection_count) throw std::runtime_error("Outliner did not select a unit");
            const std::string_view mode = SDL_getenv("DILLEN_SMOKE_OOB");
            menu_revision_ = snapshot.gui.frame_revision;
            if (mode == "child")
                Click(session, {scale(120), scale(410)});
            else if (mode == "nested")
                Click(session, {scale(120), scale(480)});
            else if (mode == "tree")
                Click(session, {scale(9), scale(200)});
            Next(Stage::CommandHover, "command panel layout");
            break;
        }
        case Stage::CommandHover:
        {
            const std::string_view mode = SDL_getenv("DILLEN_SMOKE_OOB");
            if (snapshot.click || !snapshot.selection_count) throw std::runtime_error("Command panel click escaped to the map");
            if (mode != "root" && snapshot.gui.frame_revision == menu_revision_)
                throw std::runtime_error("Command panel click did not refresh the layout");
            Motion(session, {scale(mode == "tree" ? 518 : 145), scale(220)});
            Next(Stage::CommandCapture, "command panel hit test");
            break;
        }
        case Stage::CommandCapture:
            if (snapshot.click || !snapshot.over_gui || !snapshot.selection_count)
                throw std::runtime_error("Command panel does not cover its native bounds");
            SDL_Log("DILLEN_OOB_READY selection=%u", snapshot.selection_count);
            stage_ = Stage::Done;
            return true;
        case Stage::IconAir:
        {
            if (snapshot.mode != "air" || !snapshot.icon_smoke)
                throw std::runtime_error("Air map not available for icon picking");
            const auto& sample = *snapshot.icon_smoke;
            const auto target = std::find_if(sample.targets.begin(), sample.targets.end(), [&](const auto& icon) {
                return icon.front == tested_harbour_ && icon.dense == (tested_harbour_ ? 5681u : 5621u)
                    && icon.pixelX > scale(360) && icon.pixelX < snapshot.width - scale(75)
                    && icon.pixelY > scale(230) && icon.pixelY < snapshot.height - scale(160);
            });
            if (target == sample.targets.end())
            {
                if (++icon_zooms_ > 9) throw std::runtime_error("No visible selectable base at inspected distances");
                Zoom(session, centre, -1.0f);
                break;
            }
            icon_ = *target;
            SDL_Log("DILLEN_ICON_HIT dense=%u pixel=%d,%d radius=%.2f visible=%zu", icon_.dense, icon_.pixelX, icon_.pixelY, icon_.radius, sample.visible);
            Click(session, {icon_.pixelX, icon_.pixelY});
            Next(Stage::IconSelected, "base click");
            break;
        }
        case Stage::IconSelected:
        {
            if (!snapshot.icon_smoke || snapshot.click || snapshot.selection_count != 1 || snapshot.icon_smoke->selected != icon_.next)
                throw std::runtime_error("Base click did not select its displayed resident");
            const auto& targets = snapshot.icon_smoke->targets;
            const auto next = std::find_if(targets.begin(), targets.end(), [&](const auto& hit) {
                return hit.front == icon_.front && hit.dense == icon_.dense && hit.pixelX == icon_.pixelX && hit.pixelY == icon_.pixelY;
            });
            if (next == targets.end() || next->next == icon_.next)
                throw std::runtime_error("Missing second resident in the base rotation");
            icon_ = *next;
            Click(session, {icon_.pixelX, icon_.pixelY});
            Next(Stage::IconCycle, "base rotation");
            break;
        }
        case Stage::IconCycle:
        {
            if (!snapshot.icon_smoke || snapshot.click || snapshot.selection_count != 1 || snapshot.icon_smoke->selected != icon_.next)
                throw std::runtime_error("Repeated base click did not rotate the resident");
            SDL_Event event{};
            event.key.type = SDL_EVENT_KEY_DOWN;
            event.key.windowID = window_id_;
            event.key.scancode = SDL_SCANCODE_LSHIFT;
            event.key.key = SDLK_LSHIFT;
            event.key.mod = SDL_KMOD_LSHIFT;
            session.handle_event(event);
            ++pending_;
            Click(session, {icon_.pixelX, icon_.pixelY});
            event.key.type = SDL_EVENT_KEY_UP;
            event.key.mod = SDL_KMOD_NONE;
            session.handle_event(event);
            Next(Stage::IconShift, "shift on selected base");
            break;
        }
        case Stage::IconShift:
            if (!snapshot.icon_smoke || snapshot.click || snapshot.selection_count != 1 || snapshot.icon_smoke->selected != icon_.next)
                throw std::runtime_error("Shift on a selected base changed the selection");
            if (!tested_harbour_)
            {
                tested_harbour_ = true;
                Next(Stage::IconAir, "foreground airport");
                break;
            }
            Click(session, {snapshot.width - scale(1280 - layers_[2].pixel), snapshot.height - scale(146)});
            Next(Stage::IconClear, "weather mode clears icon targets");
            break;
        case Stage::IconClear:
            if (snapshot.mode != "weather" || !snapshot.icon_smoke || !snapshot.icon_smoke->targets.empty())
                throw std::runtime_error("Weather retained stale building hit targets");
            SDL_Log("DILLEN_ICON_READY click=1 cycle=1 shift=1 stale=0");
            stage_ = Stage::Done;
            return true;
        case Stage::Layers:
            SDL_Log("DILLEN_LAYER expected=%s actual=%s", layers_[layer_].name, snapshot.mode.c_str());
            if (snapshot.mode != layers_[layer_].name)
                throw std::runtime_error("Map layer click did not change the active mode");
            if (++layer_ < layers_.size())
            {
                Click(session, {snapshot.width - scale(1280 - layers_[layer_].pixel), snapshot.height - scale(146)});
                break;
            }
            Next(Stage::PanelStart, "desktop panels");
            break;
        case Stage::PanelStart:
            if (!SDL_getenv("DILLEN_SMOKE_PANELS"))
            {
                stage_ = Stage::Done;
                return true;
            }
            previous_area_ = Sample(centre);
            menu_revision_ = snapshot.gui.frame_revision;
            Click(session, {scale(panels_[0].pixel),scale(40)});
            Next(Stage::PanelOpened, "native panel");
            break;
        case Stage::PanelOpened:
        {
            const auto current = Sample(centre);
            std::size_t changed = 0;
            for (std::size_t pixel = 0; pixel < current.size(); ++pixel)
                changed += current[pixel] != previous_area_[pixel];
            SDL_Log("DILLEN_PANEL panel=%s changed=%zu",panels_[panel_].name,changed);
            if (snapshot.click || !snapshot.over_gui || snapshot.gui.frame_revision == menu_revision_ ||
                changed < current.size() / 5)
                throw std::runtime_error("Panel did not repaint its content after a topbar click");
            menu_revision_ = snapshot.gui.frame_revision;
            Click(session, {centre.x + scale(483),centre.y - scale(304)});
            Next(Stage::PanelClosed, "return to map");
            break;
        }
        case Stage::PanelClosed:
        {
            const auto closed = Sample(centre);
            std::size_t changed = 0;
            for (std::size_t pixel = 0; pixel < closed.size(); ++pixel)
                changed += closed[pixel] != previous_area_[pixel];
            SDL_Log("DILLEN_PANEL_CLOSE panel=%s changed=%zu",panels_[panel_].name,changed);
            if (snapshot.click || snapshot.gui.frame_revision == menu_revision_ || changed > closed.size() / 5)
                throw std::runtime_error("Closing a panel did not restore the map");
            if (++panel_ == panels_.size())
            {
                stage_ = Stage::Done;
                return true;
            }
            menu_revision_ = snapshot.gui.frame_revision;
            previous_area_ = closed;
            Click(session, {scale(panels_[panel_].pixel),scale(40)});
            Next(Stage::PanelOpened, "native panel");
            break;
        }
        case Stage::Clock:
            if (state.paused) throw std::runtime_error("Clock did not resume");
            if (snapshot.tick < 23)
            {
                session.pulse(60, snapshot.width, snapshot.height);
                break;
            }
            if (snapshot.tick != 23) throw std::runtime_error("Clock skipped day-end probe");
            stable_since_ = SDL_GetTicks();
            session.pulse(60, snapshot.width, snapshot.height);
            Next(Stage::Busy, "day-end transaction");
            break;
        case Stage::Busy:
        {
            if (snapshot.tick != 23) throw std::runtime_error("Day-end finished before the busy camera probe");
            if (SDL_GetTicks() - stable_since_ < 300) break;
            const auto start = SDL_GetTicksNS();
            Drag(session, centre, SDL_BUTTON_MIDDLE);
            const auto panned = session.latest();
            Zoom(session, centre, -1.f);
            const auto zoomed = session.latest();
            if (!panned->camera_pending || !zoomed->camera_pending || zoomed->tick != 23
                || panned->camera.look_at_u == snapshot.camera.look_at_u
                || zoomed->camera.distance <= panned->camera.distance)
                throw std::runtime_error("Camera did not move during day-end");
            SDL_Log("DILLEN_CAMERA_BUSY tick=23 drag_zoom_us=%llu",
                static_cast<unsigned long long>((SDL_GetTicksNS() - start) / 1000));
            distance_ = zoomed->camera.distance;
            Next(Stage::Commit, "ordered camera acknowledgement");
            break;
        }
        case Stage::Commit:
            if (snapshot.tick < 24 || !aligned_frames_ || snapshot.camera.distance != distance_)
                throw std::runtime_error("Day-end camera handoff failed");
            SDL_Log("DILLEN_CAMERA_HANDOFF tick=%llu pending_frames=%zu aligned=%zu elapsed_ms=%llu",
                static_cast<unsigned long long>(snapshot.tick), pending_frames_, aligned_frames_,
                static_cast<unsigned long long>(SDL_GetTicks() - stable_since_));
            Space(session);
            Next(Stage::Paused, "pause after day-end");
            break;
        case Stage::Paused:
            if (!state.paused) throw std::runtime_error("Clock did not pause after day-end");
            stage_ = Stage::Done;
            return true;
        case Stage::Done:
            return true;
        }
        return false;
    }

private:
    enum class Stage { Menu, SinglePlayer, Lobby, Panel, RightDrag, Pan, Zoom, Pick, Hover, Near, Limit, Stable,
        Play, Topbar, CommandPanel, CommandHover, CommandCapture, IconAir, IconSelected, IconCycle, IconShift, IconClear,
        Layers, PanelStart, PanelOpened, PanelClosed, Clock, Busy, Commit, Paused, Done };
    struct Layer { int pixel; const char* name; };
    static constexpr std::array<Layer, 16> layers_{{
        {915, "terrain"}, {936, "simplified_terrain"}, {975, "weather"}, {996, "intel"}, {1017, "revolt"},
        {1038, "diplomatic"}, {1059, "region"}, {1081, "supply"}, {1101, "infrastructure"}, {1123, "victorypoints"},
        {1143, "theatre"}, {1164, "air"}, {1185, "naval"}, {1206, "strength"}, {1228, "resources"}, {956, "political"}
    }};
    static constexpr std::array<Layer, 6> panels_{{
        {373, "diplomacy"}, {470, "production"}, {569, "research"},
        {669, "politics"}, {768, "espionage"}, {855, "theatre"}
    }};
    using Region = std::array<std::uint32_t,96*64>;
    static Region Sample(SDL_Point centre)
    {
        Region result{};
        glReadBuffer(GL_BACK);
        glReadPixels(centre.x - 48,centre.y - 32,96,64,GL_RGBA,GL_UNSIGNED_BYTE,result.data());
        if (glGetError() != GL_NO_ERROR) throw std::runtime_error("Panel frame produced an OpenGL error");
        return result;
    }
    Region previous_area_{};
    std::size_t layer_{}, panel_{};
    std::uint32_t hover_dense_{};
    bool hover_ready_{};
    SDL_Point land_{};
    MapIconSmokeFrame::Target icon_{};
    bool tested_harbour_{};
    int icon_zooms_{};
    static constexpr std::array<SDL_Point, 8> candidates_{{
        {220, -158}, {120, -150}, {-90, -110}, {0, -180},
        {160, -80}, {-150, -150}, {80, -220}, {-100, 40}
    }};
    Stage stage_ = Stage::Menu;
    const char* waiting_ = "start menu";
    std::size_t frames_{}, uploads_{}, pending_frames_{}, aligned_frames_{};
    Uint64 stable_since_{}, started_ = SDL_GetTicks();
    std::uint64_t pending_{}, menu_revision_{}, view_{}, ticket_{};
    std::size_t attempt_{};
    SDL_WindowID window_id_{};
    float density_{};
    double scale_{}, distance_{};

    void Next(Stage stage, const char* waiting)
    {
        stage_ = stage;
        waiting_ = waiting;
    }

    float Coordinate(int pixel) const { return (static_cast<float>(pixel) + 0.5f) / density_; }

    void Button(MapSession& session, SDL_Point point, Uint8 button, bool down)
    {
        SDL_Event event{};
        event.button.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
        event.button.windowID = window_id_;
        event.button.button = button;
        event.button.down = down;
        event.button.clicks = 1;
        event.button.x = Coordinate(point.x);
        event.button.y = Coordinate(point.y);
        session.handle_event(event);
        ++pending_;
    }

    void Click(MapSession& session, SDL_Point point)
    {
        Button(session, point, SDL_BUTTON_LEFT, true);
        Button(session, point, SDL_BUTTON_LEFT, false);
    }

    void Motion(MapSession& session, SDL_Point point, SDL_MouseButtonFlags buttons = 0, SDL_Point delta = {})
    {
        SDL_Event event{};
        event.motion.type = SDL_EVENT_MOUSE_MOTION;
        event.motion.windowID = window_id_;
        event.motion.state = buttons;
        event.motion.x = Coordinate(point.x);
        event.motion.y = Coordinate(point.y);
        event.motion.xrel = static_cast<float>(delta.x) / density_;
        event.motion.yrel = static_cast<float>(delta.y) / density_;
        session.handle_event(event);
        ++pending_;
    }

    void Drag(MapSession& session, SDL_Point point, Uint8 button, SDL_Point movement = {30, 18})
    {
        const SDL_Point end{point.x + movement.x, point.y + movement.y};
        Button(session, point, button, true);
        Motion(session, end, SDL_BUTTON_MASK(button), movement);
        Button(session, end, button, false);
    }

    void Zoom(MapSession& session, SDL_Point point, float direction = 1.f)
    {
        SDL_Event event{};
        event.wheel.type = SDL_EVENT_MOUSE_WHEEL;
        event.wheel.windowID = window_id_;
        event.wheel.mouse_x = Coordinate(point.x);
        event.wheel.mouse_y = Coordinate(point.y);
        event.wheel.y = direction;
        session.handle_event(event);
        ++pending_;
    }

    void Space(MapSession& session)
    {
        SDL_Event event{};
        event.key.type = SDL_EVENT_KEY_DOWN;
        event.key.windowID = window_id_;
        event.key.scancode = SDL_SCANCODE_SPACE;
        event.key.key = SDLK_SPACE;
        event.key.down = true;
        session.handle_event(event);
        ++pending_;
        event.key.type = SDL_EVENT_KEY_UP;
        event.key.down = false;
        session.handle_event(event);
    }
};

}
