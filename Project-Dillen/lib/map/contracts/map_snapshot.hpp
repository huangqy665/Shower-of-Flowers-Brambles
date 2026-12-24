#pragma once

#include "dillen_gui_bridge.h"
#ifdef DILLEN_DESKTOP_SMOKE
#include "map_icon_smoke.hpp"
#endif

#include <SDL3/SDL.h>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace dillen::map_host {

template<typename Element>
using SharedArray = std::shared_ptr<const std::vector<Element>>;

struct MapClick
{
    std::uint64_t ticket;
    SDL_Point pixel;
    std::uint64_t selection_revision;
    std::uint32_t begun;
    bool secondary;
    std::uint32_t modifiers;
};

struct GuiFrame;
struct GuiUploads;

struct RenderSnapshot
{
    dillen_map_info state{};
    dillen_map_camera_state camera{};
    std::shared_ptr<const presentation::MapCameraController> pose;
    bool camera_pending{}, map_projected{}, hover_enabled{};
    int width{}, height{};
    std::string mode;
    SharedArray<std::uint8_t> palette, stripes, visibility, treeVariants;
    SharedArray<std::uint16_t> groups;
    SharedArray<float> links, paths;
    std::uint64_t palette_revision{}, visibility_revision{}, group_revision{}, mode_revision{};
    std::uint64_t link_revision{}, path_revision{}, view_revision{}, selection_revision{};
    std::uint32_t selection_count{};
#ifdef DILLEN_DESKTOP_SMOKE
    std::shared_ptr<const MapIconSmokeFrame> icon_smoke;
#endif
    SDL_Rect box{};
    dillen_gui_info gui{};
    std::shared_ptr<const GuiFrame> frame;
    std::shared_ptr<const GuiUploads> uploads;
    bool over_gui{}, dragging{};
    std::optional<MapClick> click;
    std::uint64_t completed{}, tick{};
};

}
