#pragma once

#include "map_snapshot.hpp"

namespace dillen::map_host {

class MapSession
{
public:
    MapSession(dillen_map_handle borrowed_handle, SDL_Window* window, int width, int height);
    ~MapSession();
    MapSession(const MapSession&) = delete;
    MapSession& operator=(const MapSession&) = delete;

    void handle_event(const SDL_Event& event);
    void pulse(double elapsed_seconds, int width, int height);
    std::shared_ptr<const RenderSnapshot> latest() const;
    std::optional<SDL_Point> request_pick(const RenderSnapshot& snapshot);
    bool pick_is_click() const noexcept;
    void submit_pick(std::uint32_t dense_id);
    void submit_hover(SDL_Point pixel, std::uint64_t view_revision, std::uint32_t dense_id);
    void draw_gui(const RenderSnapshot& snapshot);
    void change_mode(std::string mode);
    void step();
    void toggle();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
