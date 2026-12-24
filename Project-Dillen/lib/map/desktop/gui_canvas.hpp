#pragma once

#include "map_session.hpp"
#include "../../presentation/gl/gui_renderer.hpp"

namespace dillen::map_host {

void check_bridge(dillen_map_handle handle, std::int32_t status);
bool covers_camera(const GuiFrame& frame, SDL_Point pixel, bool wheel);

class GuiCapture
{
public:
    void capture(dillen_map_handle handle, RenderSnapshot& snapshot,
        const RenderSnapshot* previous, std::uint32_t acknowledged);

private:
    std::vector<std::uint64_t> revisions_;
};

class GuiCanvas
{
public:
    explicit GuiCanvas(SDL_Window* window);
    ~GuiCanvas();

    void draw(const RenderSnapshot& snapshot);

private:
    void text_input(const dillen_gui_info& info);
    void upload(const RenderSnapshot& snapshot);

    SDL_Window* window_;
    presentation::gl::GuiRenderer renderer_;
    std::vector<std::uint64_t> revisions_;
    std::uint32_t uploaded_{};
    std::shared_ptr<const GuiFrame> frame_;
    SDL_Rect box_{};
    SDL_Rect input_area_{};
    bool editing_{};
};

}
