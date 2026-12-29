#pragma once

#include "dillen_map_bridge.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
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
    bool countersVisible{};
    std::size_t counterStacks{};
    std::vector<Target> targets;
    std::vector<Target> orderTargets;
    std::uint32_t selectedSource{};
    bool ordersOpen{};
    std::string mission;

    template<class Registry>
    std::uint32_t InspectOrders(const Registry& data)
    {
        ordersOpen = data.ResolveBool("military.tactical.open");
        mission = data.ResolveText("military.detail.mission");
        if (!std::getenv("DILLEN_SMOKE_NAVAL_ORDERS") || ordersOpen || mission != "naval_rebase") return 0;
        const auto location = data.ResolveNumber("military.location");
        if (!(location > 0 && location <= UINT32_MAX && std::trunc(location) == location))
            throw std::runtime_error("Naval order has no current location");
        return static_cast<std::uint32_t>(location);
    }

    template<class Project>
    void CheckHarbourPath(const std::vector<float>& paths, double mapWidth,
        std::uint32_t departure, std::uint32_t arrival, Project project) const
    {
        constexpr std::size_t header = 6;
        std::size_t checked = 0;
        for (std::size_t cursor = 0; cursor < paths.size();)
        {
            const double count = paths[cursor];
            if (paths.size() - cursor < header || !(count >= 2 && count == std::trunc(count)
                && count <= (paths.size() - cursor - header) / 2))
                throw std::runtime_error("Invalid map path packet");
            const bool chosen = paths[cursor + 1] == 1.f;
            const auto first = cursor + header;
            cursor = first + 2 * static_cast<std::size_t>(count);
            if (!chosen) continue;
            if (++checked > 1 || count < 3)
                throw std::runtime_error("Expected one selected harbour route through water");
            for (auto index = first; index < cursor; index += 2)
            {
                if (!std::isfinite(paths[index]) || !std::isfinite(paths[index + 1])
                    || (index > first && std::abs(paths[index] - paths[index - 2]) > mapWidth * 0.5 + 0.001))
                    throw std::runtime_error("Invalid or unwrapped naval route segment");
            }
            const auto check = [&](std::size_t offset, std::uint32_t dense) {
                int pixelX = 0, pixelY = 0;
                const auto port = std::find_if(orderTargets.begin(), orderTargets.end(),
                    [dense](const Target& hit) { return hit.dense == dense; });
                if (port == orderTargets.end() || !project(paths[offset], paths[offset + 1], pixelX, pixelY))
                    throw std::runtime_error("Missing visible port or path endpoint " + std::to_string(dense));
                std::clog << "DILLEN_PORT_PATH dense=" << dense << " points=" << count
                          << " icon=" << port->pixelX << ',' << port->pixelY
                          << " path=" << pixelX << ',' << pixelY << std::endl;
                if (std::abs(port->pixelX - pixelX) > 1 || std::abs(port->pixelY - pixelY) > 1)
                    throw std::runtime_error("Naval route does not meet its port icon");
            };
            check(first, departure);
            check(cursor - 2, arrival);
        }
        if (!checked) throw std::runtime_error("Missing selected naval route");
    }
};

MapIconSmokeFrame ReadMapIconSmoke(dillen_map_handle handle);

}
