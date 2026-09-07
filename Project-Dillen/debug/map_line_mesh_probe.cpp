#include <cstdint>
#include <iostream>
#include <vector>

#include "map_line_mesh.hpp"

namespace {

int failures = 0;

void Check(bool condition, const char* message)
{
    if (!condition)
    {
        std::cerr << "map line mesh: " << message << '\n';
        ++failures;
    }
}

}

int main()
{
    constexpr std::uint32_t width = 8u;
    constexpr std::uint32_t height = 8u;
    std::vector<std::uint16_t> regions(width * height, 1u);
    for (std::uint32_t y = 0; y < height; ++y)
    {
        for (std::uint32_t x = 0; x < width; ++x)
        {
            if (x >= y)
            {
                regions[static_cast<std::size_t>(y) * width + x] = 2u;
            }
        }
    }
    const dillen::presentation::MapLineMesh boundary =
        dillen::presentation::BuildCategoricalBoundaryMesh(
            regions, width, height, 0.8f);
    Check(!boundary.Empty(), "categorical boundary was empty");
    bool hasDiagonal = false;
    for (const auto& segment : boundary.segments)
    {
        const float deltaU = segment.second.u - segment.first.u;
        const float deltaV = segment.second.v - segment.first.v;
        hasDiagonal = hasDiagonal
            || (deltaU != 0.0f && deltaV != 0.0f);
        Check(segment.first.u >= 0.0f && segment.first.u <= 1.0f
                  && segment.first.v >= 0.0f && segment.first.v <= 1.0f
                  && segment.second.u >= 0.0f && segment.second.u <= 1.0f
                  && segment.second.v >= 0.0f && segment.second.v <= 1.0f,
              "boundary coordinate escaped map space");
    }
    Check(hasDiagonal, "stair boundary was not simplified into a diagonal");

    std::vector<std::uint8_t> mask(width * height, 0u);
    for (std::uint32_t at = 1u; at + 1u < width; ++at)
    {
        mask[static_cast<std::size_t>(at) * width + at] = 1u;
    }
    const dillen::presentation::MapLineMesh outline =
        dillen::presentation::BuildMaskBoundaryMesh(
            mask, width, height, 0.5f);
    const dillen::presentation::MapLineMesh centre =
        dillen::presentation::BuildThinFeatureMesh(
            mask, width, height, 0.5f);
    Check(!outline.Empty(), "mask outline was empty");
    Check(!centre.Empty(), "thin feature centreline was empty");

    constexpr std::uint32_t riverWidth = 24u;
    constexpr std::uint32_t riverHeight = 16u;
    std::vector<std::uint8_t> thickRiver(riverWidth * riverHeight, 0u);
    for (std::uint32_t x = 2u; x + 2u < riverWidth; ++x)
    {
        const std::uint32_t centreY = 3u + x / 3u;
        for (std::int32_t offset = -2; offset <= 2; ++offset)
        {
            const std::uint32_t y = static_cast<std::uint32_t>(
                static_cast<std::int32_t>(centreY) + offset);
            thickRiver[static_cast<std::size_t>(y) * riverWidth + x] = 1u;
        }
    }
    const dillen::presentation::MapLineMesh thickRiverCentre =
        dillen::presentation::BuildThinFeatureMesh(
            thickRiver, riverWidth, riverHeight, 0.65f);
    Check(!thickRiverCentre.Empty(), "thick river skeleton was empty");
    bool thickRiverHasDiagonal = false;
    for (const auto& segment : thickRiverCentre.segments)
    {
        thickRiverHasDiagonal = thickRiverHasDiagonal
            || (segment.first.u != segment.second.u
                && segment.first.v != segment.second.v);
    }
    Check(thickRiverHasDiagonal,
          "thick stair river was not reduced to a smooth diagonal path");

    std::vector<std::uint8_t> island(width * height, 0u);
    for (std::uint32_t y = 1u; y + 1u < height; ++y)
    {
        for (std::uint32_t x = 1u; x + 1u < width; ++x)
        {
            const int dx = static_cast<int>(x) - 4;
            const int dy = static_cast<int>(y) - 4;
            island[static_cast<std::size_t>(y) * width + x] =
                std::abs(dx) + std::abs(dy) <= 3 ? 1u : 0u;
        }
    }
    const dillen::presentation::MapLineMesh islandBoundary =
        dillen::presentation::BuildMaskBoundaryMesh(
            island, width, height, 1.1f);
    bool closedBoundaryHasDiagonal = false;
    for (const auto& segment : islandBoundary.segments)
    {
        closedBoundaryHasDiagonal = closedBoundaryHasDiagonal
            || (segment.first.u != segment.second.u
                && segment.first.v != segment.second.v);
    }
    Check(closedBoundaryHasDiagonal,
          "closed stair boundary was not simplified into diagonals");

    Check(dillen::presentation::BuildCategoricalBoundaryMesh(
              regions, width - 1u, height).Empty(),
          "invalid categorical dimensions were accepted");
    Check(dillen::presentation::BuildMaskBoundaryMesh(
              mask, 0u, height).Empty(),
          "zero-width mask was accepted");

    if (failures != 0)
    {
        return 1;
    }
    std::cout << "Map line mesh: passed\n";
    return 0;
}
