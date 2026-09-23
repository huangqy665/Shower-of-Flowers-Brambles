// A TEMPORARY diagnostic tool (not registered with CTest -- see the bottom
// of debug/CMakeLists.txt), written to answer one question with real data
// instead of guessing further: does BuildRiverRibbonMesh, run against the
// actual committed world_water raster, ever produce a strip with an
// implausibly large jump between two consecutive same-side vertices?
// map_renderer_smoke never actually calls SetWaterRaster, so its 42
// crash-free frames proved nothing about the river ribbon pipeline
// specifically -- this loads the real raster directly, without a window or
// a GL context, and inspects the CPU-side mesh on its own.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "map_byte_raster.hpp"
#include "map_line_mesh.hpp"
#include "standalone_session.hpp"

namespace fs = std::filesystem;
using namespace dillen;

namespace
{

const presentation_contract::PresentationAsset* FindAsset(
    const std::vector<presentation_contract::PresentationAsset>& assets,
    const std::string& kind
)
{
    for (const presentation_contract::PresentationAsset& asset : assets)
    {
        if (asset.kind == kind)
        {
            return &asset;
        }
    }
    return nullptr;
}

}

int main()
{
    const fs::path root = "Dillen-Game";

    host::StandaloneSessionConfig config;
    const auto mount = [&config, &root](
        const char* name, const char* relative, int priority)
    {
        host::StandaloneSourceLayerConfig layer;
        layer.name = name;
        layer.root = root / relative;
        layer.priority = priority;
        config.sources.push_back(std::move(layer));
    };
    mount("world_map_contracts", "map/contracts", 0);
    mount("world_map_mechanisms", "production/map_world", 50);
    mount("world_map_content", "map/world", 100);
    mount("world_map_presentation", "presentation/map_world", 200);
    config.rulesets.root = {
        kernel::StableRulesetId("dillen.map.world_root"),
        "dillen.map.world_root",
        1
    };
    config.rulesets.requireExplicitPackageRoles = true;

    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    if (!session.Start(config, report))
    {
        for (const std::string& diagnostic : report.diagnostics)
        {
            std::cerr << "  " << diagnostic << '\n';
        }
        std::cerr << "river ribbon probe: the world did not load\n";
        return 1;
    }

    const presentation_contract::PresentationAsset* waterAsset =
        FindAsset(session.PresentationAssets(), "map_water_raster");
    const presentation_contract::PresentationAsset* riverWidthAsset =
        FindAsset(session.PresentationAssets(), "map_river_width_raster");
    if (waterAsset == nullptr || riverWidthAsset == nullptr)
    {
        std::cerr << "river ribbon probe: missing river raster assets\n";
        return 2;
    }
    const presentation::MapByteRaster water =
        presentation::LoadMapByteRaster(*waterAsset);
    if (!water)
    {
        std::cerr << "river ribbon probe: water raster did not load: "
                  << water.message << '\n';
        return 3;
    }
    const presentation::MapByteRaster riverWidth =
        presentation::LoadMapByteRaster(*riverWidthAsset);
    if (!riverWidth || riverWidth.width != water.width
        || riverWidth.height != water.height)
    {
        std::cerr << "river ribbon probe: river width raster did not load\n";
        return 3;
    }
    std::cout << "water raster: " << water.width << "x" << water.height
              << " (" << water.values.size() << " bytes)\n";

    std::vector<std::uint8_t> riverCoverage(water.values.size(), 0u);
    std::size_t riverPixels = 0;
    for (std::size_t at = 0; at < water.values.size(); ++at)
    {
        if ((water.values[at] & 0x01u) != 0u)
        {
            riverCoverage[at] = riverWidth.values[at];
            ++riverPixels;
        }
    }
    std::cout << "river-bit pixels: " << riverPixels << '\n';

    const presentation::RiverRibbonMesh ribbon =
        presentation::BuildRiverRibbonMesh(
            riverCoverage, water.width, water.height, 4.0f);
    std::cout << "ribbon: " << ribbon.vertices.size() << " vertices, "
              << ribbon.strips.size() << " strips\n";

    // Does the ribbon's own (u,v) actually sit near a REAL river pixel in
    // the source raster, or has it drifted off to somewhere else entirely?
    // Checked independently of any camera, shader or pan logic -- this is
    // the CPU mesh's own absolute position against the data it was built
    // from.
    {
        const auto isRiverPixel = [&](std::int32_t x, std::int32_t y)
        {
            if (x < 0 || y < 0
                || x >= static_cast<std::int32_t>(water.width)
                || y >= static_cast<std::int32_t>(water.height))
            {
                return false;
            }
            const std::size_t at = static_cast<std::size_t>(y)
                * water.width + static_cast<std::size_t>(x);
            return riverCoverage[at] != 0u;
        };
        std::size_t checked = 0;
        std::size_t offRiver = 0;
        constexpr std::int32_t kSearchRadius = 1;
        float worstDistancePixels = 0.0f;
        std::size_t worstVertexIndex = 0;
        for (std::size_t at = 0; at < ribbon.vertices.size(); at += 2u)
        {
            ++checked;
            const std::int32_t px = static_cast<std::int32_t>(
                ribbon.vertices[at].u * static_cast<float>(water.width));
            const std::int32_t py = static_cast<std::int32_t>(
                ribbon.vertices[at].v * static_cast<float>(water.height));
            bool near = false;
            for (std::int32_t dy = -kSearchRadius;
                 dy <= kSearchRadius && !near; ++dy)
            {
                for (std::int32_t dx = -kSearchRadius;
                     dx <= kSearchRadius && !near; ++dx)
                {
                    if (isRiverPixel(px + dx, py + dy))
                    {
                        near = true;
                    }
                }
            }
            if (!near)
            {
                ++offRiver;
                // Distance to the single nearest actual river pixel,
                // searched a bit further out just for this report.
                for (std::int32_t radius = kSearchRadius + 1;
                     radius <= 200; ++radius)
                {
                    bool found = false;
                    for (std::int32_t dy = -radius; dy <= radius; ++dy)
                    {
                        for (std::int32_t dx = -radius; dx <= radius; ++dx)
                        {
                            if (std::abs(dx) != radius
                                && std::abs(dy) != radius)
                            {
                                continue;
                            }
                            if (isRiverPixel(px + dx, py + dy))
                            {
                                found = true;
                                break;
                            }
                        }
                        if (found)
                        {
                            break;
                        }
                    }
                    if (found)
                    {
                        if (static_cast<float>(radius) > worstDistancePixels)
                        {
                            worstDistancePixels = static_cast<float>(radius);
                            worstVertexIndex = at;
                        }
                        break;
                    }
                }
            }
        }
        std::cout << "centreline vertices checked against source raster: "
                  << checked << ", more than " << kSearchRadius
                  << "px from any real river pixel: " << offRiver << '\n';
        if (offRiver != 0)
        {
            std::cout << "worst case: vertex " << worstVertexIndex
                      << " at (" << ribbon.vertices[worstVertexIndex].u
                      << "," << ribbon.vertices[worstVertexIndex].v
                      << ") is >= " << worstDistancePixels
                      << "px from the nearest real river pixel\n";
        }
    }

    float worstDu = 0.0f;
    float worstDv = 0.0f;
    std::size_t worstStripFirst = 0;
    std::size_t worstAt = 0;
    std::size_t anomalies = 0;
    for (const auto& strip : ribbon.strips)
    {
        for (std::uint32_t at = strip.first + 2u;
             at < strip.first + strip.count; at += 2u)
        {
            const float du = ribbon.vertices[at].u - ribbon.vertices[at - 2u].u;
            const float dv = ribbon.vertices[at].v - ribbon.vertices[at - 2u].v;
            if (std::fabs(du) > 0.02f || std::fabs(dv) > 0.02f)
            {
                ++anomalies;
                if (std::fabs(du) + std::fabs(dv)
                    > std::fabs(worstDu) + std::fabs(worstDv))
                {
                    worstDu = du;
                    worstDv = dv;
                    worstStripFirst = strip.first;
                    worstAt = at;
                }
            }
        }
    }
    std::cout << "anomalous consecutive jumps (>0.02 uv): " << anomalies
              << '\n';
    if (anomalies != 0)
    {
        std::cout << "worst: strip@" << worstStripFirst << " vertex "
                  << worstAt << " du=" << worstDu << " dv=" << worstDv
                  << " from (" << ribbon.vertices[worstAt - 2u].u << ","
                  << ribbon.vertices[worstAt - 2u].v << ") to ("
                  << ribbon.vertices[worstAt].u << ","
                  << ribbon.vertices[worstAt].v << ")\n";
    }

    // A strip whose OWN span (max minus min u, ignoring wrap) exceeds
    // about half a map width is exactly the case the per-strip uMapCycle
    // fix cannot safely handle (see kRiverVertexShader's own comment) --
    // report the largest one seen, if any.
    float worstSpan = 0.0f;
    std::size_t worstSpanStrip = 0;
    for (const auto& strip : ribbon.strips)
    {
        float minU = 1.0f;
        float maxU = 0.0f;
        for (std::uint32_t at = strip.first;
             at < strip.first + strip.count; ++at)
        {
            minU = std::min(minU, ribbon.vertices[at].u);
            maxU = std::max(maxU, ribbon.vertices[at].u);
        }
        if (maxU - minU > worstSpan)
        {
            worstSpan = maxU - minU;
            worstSpanStrip = strip.first;
        }
    }
    std::cout << "largest strip u-span: " << worstSpan
              << " (strip@" << worstSpanStrip << ")\n";

    return 0;
}
