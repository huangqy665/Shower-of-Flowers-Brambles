#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace dillen::compatibility::hoi3::worldbuilder {

enum class Hoi3LandCoverageStatus
{
    Ok,
    SourceMissing,
    SourceMalformed,
    DimensionMismatch
};

struct Hoi3LandCoverageRaster
{
    Hoi3LandCoverageStatus status = Hoi3LandCoverageStatus::Ok;
    std::string message;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> values;
    std::uint32_t blocks = 0;
    std::uint64_t terrainTriangles = 0;
    std::uint64_t beachTriangles = 0;

    explicit operator bool() const noexcept
    {
        return status == Hoi3LandCoverageStatus::Ok;
    }
};

Hoi3LandCoverageRaster BuildHoi3LandCoverageRaster(
    const std::filesystem::path& quadIndex,
    const std::filesystem::path& allQuads,
    std::uint32_t width,
    std::uint32_t height,
    const std::vector<std::uint8_t>& landBySourceProvince
);

}
