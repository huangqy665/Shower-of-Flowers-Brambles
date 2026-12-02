#include "province_centroids.hpp"
#include "raster_province_centroids.hpp"

namespace dillen::presentation {

bool ProvinceCentroids::Build(const MapIndexRaster& raster)
{
    built_ = false;
    count_ = 0;
    centroids_.clear();
    std::vector<adapter::RasterProvinceCentroid> computed;
    if (!raster || !adapter::BuildRasterProvinceCentroids(
            raster.width, raster.height, raster.provinceCount, raster.indices, computed))
    {
        return false;
    }
    count_ = raster.provinceCount;
    centroids_.reserve(computed.size());
    for (const auto& centroid : computed)
    {
        centroids_.push_back({centroid.u, centroid.v, centroid.pixels});
    }
    built_ = true;
    return true;
}

bool ProvinceCentroids::Find(
    std::uint32_t provinceIndex,
    double& u,
    double& v
) const
{
    if (!built_
        || provinceIndex == 0
        || provinceIndex >= centroids_.size()
        || centroids_[provinceIndex].pixels == 0)
    {
        return false;
    }
    u = centroids_[provinceIndex].u;
    v = centroids_[provinceIndex].v;
    return true;
}

std::uint64_t ProvinceCentroids::Pixels(std::uint32_t provinceIndex) const
{
    if (!built_ || provinceIndex >= centroids_.size())
    {
        return 0;
    }
    return centroids_[provinceIndex].pixels;
}

}
