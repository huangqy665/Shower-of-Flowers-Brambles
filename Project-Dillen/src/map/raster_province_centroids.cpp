#include "raster_province_centroids.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace dillen::adapter {

bool BuildRasterProvinceCentroids(
    std::uint32_t widthPixels,
    std::uint32_t heightPixels,
    std::uint32_t provinceCount,
    const std::vector<std::uint16_t>& indices,
    std::vector<RasterProvinceCentroid>& centroids
)
{
    centroids.clear();
    if (widthPixels == 0 || heightPixels == 0 || provinceCount == 0
        || provinceCount > std::numeric_limits<std::uint16_t>::max()
        || static_cast<std::uint64_t>(widthPixels) * heightPixels != indices.size())
    {
        return false;
    }
    constexpr double kPi = 3.14159265358979323846;
    centroids.assign(static_cast<std::size_t>(provinceCount) + 1, RasterProvinceCentroid{});
    std::vector<double> cosine(centroids.size(), 0.0);
    std::vector<double> sine(centroids.size(), 0.0);
    std::vector<double> latitude(centroids.size(), 0.0);
    std::vector<std::uint32_t> minimumColumns(centroids.size(), widthPixels);
    std::vector<std::uint32_t> maximumColumns(centroids.size(), 0);
    std::vector<std::uint32_t> minimumRows(centroids.size(), heightPixels);
    std::vector<std::uint32_t> maximumRows(centroids.size(), 0);
    const double width = static_cast<double>(widthPixels);
    const double height = static_cast<double>(heightPixels);
    std::vector<double> columnCos(widthPixels, 0.0);
    std::vector<double> columnSin(widthPixels, 0.0);
    for (std::uint32_t x = 0; x < widthPixels; ++x)
    {
        const double angle =
            2.0 * kPi * ((static_cast<double>(x) + 0.5) / width);
        columnCos[x] = std::cos(angle);
        columnSin[x] = std::sin(angle);
    }
    for (std::uint32_t y = 0; y < heightPixels; ++y)
    {
        const std::uint16_t* row =
            indices.data() + static_cast<std::size_t>(y) * widthPixels;
        const double v = (static_cast<double>(y) + 0.5) / height;
        for (std::uint32_t x = 0; x < widthPixels; ++x)
        {
            const std::uint16_t index = row[x];
            if (index == 0 || index > provinceCount)
            {
                continue;
            }
            cosine[index] += columnCos[x];
            sine[index] += columnSin[x];
            latitude[index] += v;
            ++centroids[index].pixels;
            minimumColumns[index] = std::min(minimumColumns[index], x);
            maximumColumns[index] = std::max(maximumColumns[index], x);
            minimumRows[index] = std::min(minimumRows[index], y);
            maximumRows[index] = std::max(maximumRows[index], y);
        }
    }

    for (std::size_t index = 1; index < centroids.size(); ++index)
    {
        RasterProvinceCentroid& centroid = centroids[index];
        if (centroid.pixels == 0)
        {
            continue;
        }
        centroid.widthPixels = maximumColumns[index] - minimumColumns[index] + 1;
        centroid.heightPixels = maximumRows[index] - minimumRows[index] + 1;
        const double count = static_cast<double>(centroid.pixels);
        centroid.v = latitude[index] / count;
        if (std::abs(cosine[index]) < 1e-12 && std::abs(sine[index]) < 1e-12)
        {
            centroid.u = 0.5;
            continue;
        }
        double turns = std::atan2(sine[index], cosine[index]) / (2.0 * kPi);
        turns -= std::floor(turns);
        centroid.u = turns;
        centroid.longitudeDefined = true;
    }
    return true;
}

}
