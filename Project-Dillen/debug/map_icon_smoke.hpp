#pragma once

#include "dillen_map_bridge.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace dillen::map_host {

struct MapIconSmokeFrame
{
    struct Target
    {
        int pixelX, pixelY;
        double radius;
        std::uint32_t dense;
        std::uint64_t next;
        bool front;
    };

    std::uint64_t selected{};
    std::size_t visible{};
    std::vector<Target> targets;
};

MapIconSmokeFrame ReadMapIconSmoke(dillen_map_handle handle);

}
