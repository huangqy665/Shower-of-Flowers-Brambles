#pragma once

#include <cstdint>
#include <vector>

namespace dillen::presentation {

struct MapLinePoint
{
    float u = 0.0f;
    float v = 0.0f;
};

struct MapLineSegment
{
    MapLinePoint first;
    MapLinePoint second;
    MapLinePoint previous;
    MapLinePoint next;
};

struct MapLineMesh
{
    std::vector<MapLineSegment> segments;

    bool Empty() const noexcept { return segments.empty(); }
};

MapLineMesh BuildCategoricalBoundaryMesh(
    const std::vector<std::uint16_t>& values,
    std::uint32_t width,
    std::uint32_t height,
    float simplificationPixels = 0.75f,
    bool includeZeroBoundary = true,
    std::uint32_t smoothingIterations = 1u
);

MapLineMesh BuildMaskBoundaryMesh(
    const std::vector<std::uint8_t>& values,
    std::uint32_t width,
    std::uint32_t height,
    float simplificationPixels = 0.75f
);

MapLineMesh BuildThinFeatureMesh(
    const std::vector<std::uint8_t>& values,
    std::uint32_t width,
    std::uint32_t height,
    float simplificationPixels = 0.5f
);

}
