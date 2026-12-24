#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <memory>

#include "dillen_map_bridge.h"

namespace dillen::map_host {

struct RenderSnapshot;

struct HoverResult {
    int pixelX{}, pixelY{};
    std::uint64_t revision{};
    std::uint16_t dense{};
};

class SurfaceRenderer {
public:
    SurfaceRenderer(dillen_map_handle handle, const std::filesystem::path& package);
    ~SurfaceRenderer();
    void Draw(const RenderSnapshot& frame, float delta);
    std::uint32_t Pick(int pixelX, int pixelY);
    void QueueHover(int pixelX, int pixelY, std::uint64_t revision);
    std::optional<HoverResult> PollHover();
    std::size_t DrawCalls() const;
    std::size_t VisibilityUploads() const;
private:
    struct State;
    std::unique_ptr<State> state_;
};

}
