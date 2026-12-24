#pragma once

#include <memory>
#include <span>

struct dillen_map_camera_state;

namespace dillen::map_host {

class Device;
class Reader;
struct SurfaceView;

class Overlays {
public:
    explicit Overlays(Reader& reader);
    ~Overlays();

    void Draw(Device& device, const SurfaceView& view, const dillen_map_camera_state& camera,
        int mapWidth, int mapHeight, int viewportWidth, int viewportHeight,
        std::span<const float> links, std::span<const float> paths, float deltaSeconds);

private:
    struct State;
    std::unique_ptr<State> state_;
};

}
