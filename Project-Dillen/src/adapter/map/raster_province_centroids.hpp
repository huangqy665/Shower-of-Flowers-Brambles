#pragma once

#include <cstdint>
#include <vector>

namespace dillen::adapter {

struct RasterProvinceCentroid
{
    double u = 0.0;
    double v = 0.0;
    std::uint64_t pixels = 0;
    bool longitudeDefined = false;
    std::uint32_t widthPixels = 0;
    std::uint32_t heightPixels = 0;
};

bool BuildRasterProvinceCentroids(
    std::uint32_t widthPixels,
    std::uint32_t heightPixels,
    std::uint32_t provinceCount,
    const std::vector<std::uint16_t>& indices,
    std::vector<RasterProvinceCentroid>& centroids
);

}
