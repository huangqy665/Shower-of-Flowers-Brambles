#include "hoi3_land_coverage_raster.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>
#include <utility>

namespace dillen::compatibility::hoi3::worldbuilder {

namespace {

struct Point
{
    double x = 0.0;
    double y = 0.0;
    std::uint32_t province = 0;
};

class Reader
{
public:
    Reader(const std::vector<std::uint8_t>& bytes, std::size_t begin,
        std::size_t size)
        : bytes_(bytes), cursor_(begin), end_(begin + size)
    {
    }

    bool ReadU16(std::uint16_t& value)
    {
        if (!CanRead(2u))
        {
            return false;
        }
        value = static_cast<std::uint16_t>(bytes_[cursor_])
            | (static_cast<std::uint16_t>(bytes_[cursor_ + 1u]) << 8u);
        cursor_ += 2u;
        return true;
    }

    bool ReadI16(std::int16_t& value)
    {
        std::uint16_t bits = 0;
        if (!ReadU16(bits))
        {
            return false;
        }
        std::memcpy(&value, &bits, sizeof(value));
        return true;
    }

    bool ReadU32(std::uint32_t& value)
    {
        if (!CanRead(4u))
        {
            return false;
        }
        value = static_cast<std::uint32_t>(bytes_[cursor_])
            | (static_cast<std::uint32_t>(bytes_[cursor_ + 1u]) << 8u)
            | (static_cast<std::uint32_t>(bytes_[cursor_ + 2u]) << 16u)
            | (static_cast<std::uint32_t>(bytes_[cursor_ + 3u]) << 24u);
        cursor_ += 4u;
        return true;
    }

    bool ReadFloat(float& value)
    {
        std::uint32_t bits = 0;
        if (!ReadU32(bits))
        {
            return false;
        }
        std::memcpy(&value, &bits, sizeof(value));
        return true;
    }

    bool Skip(std::size_t size)
    {
        if (!CanRead(size))
        {
            return false;
        }
        cursor_ += size;
        return true;
    }

    bool AtEnd() const noexcept
    {
        return cursor_ == end_;
    }

private:
    bool CanRead(std::size_t size) const noexcept
    {
        return cursor_ <= end_ && size <= end_ - cursor_;
    }

    const std::vector<std::uint8_t>& bytes_;
    std::size_t cursor_ = 0;
    std::size_t end_ = 0;
};

struct QuadBlock
{
    std::uint32_t id = 0;
    std::uint32_t bytes = 0;
};

bool ReadFile(
    const std::filesystem::path& path,
    std::vector<std::uint8_t>& bytes
)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        return false;
    }
    bytes.assign(
        std::istreambuf_iterator<char>(stream),
        std::istreambuf_iterator<char>());
    return stream.good() || stream.eof();
}

double Edge(const Point& first, const Point& second, double x, double y)
{
    return (second.x - first.x) * (y - first.y)
        - (second.y - first.y) * (x - first.x);
}

bool IsLandProvince(
    std::uint32_t province,
    const std::vector<std::uint8_t>& landBySourceProvince
)
{
    return province < landBySourceProvince.size()
        && landBySourceProvince[province] != 0u;
}

bool RasterizeTriangle(
    const Point& first,
    const Point& second,
    const Point& third,
    std::uint32_t width,
    std::uint32_t height,
    std::vector<std::uint16_t>& sampleMasks
)
{
    const double area = Edge(first, second, third.x, third.y);
    if (std::abs(area) < 1.0e-8)
    {
        return true;
    }

    const double minimumX = std::min({first.x, second.x, third.x});
    const double maximumX = std::max({first.x, second.x, third.x});
    const double minimumY = std::min({first.y, second.y, third.y});
    const double maximumY = std::max({first.y, second.y, third.y});
    if (!std::isfinite(minimumX) || !std::isfinite(maximumX)
        || !std::isfinite(minimumY) || !std::isfinite(maximumY)
        || maximumX - minimumX > static_cast<double>(width)
        || maximumY - minimumY > static_cast<double>(height))
    {
        return false;
    }

    const std::int64_t firstY = std::max<std::int64_t>(
        0, static_cast<std::int64_t>(std::floor(minimumY)));
    const std::int64_t lastY = std::min<std::int64_t>(
        static_cast<std::int64_t>(height) - 1,
        static_cast<std::int64_t>(std::floor(maximumY)));
    if (firstY > lastY)
    {
        return true;
    }
    const std::int64_t firstX =
        static_cast<std::int64_t>(std::floor(minimumX));
    const std::int64_t lastX =
        static_cast<std::int64_t>(std::floor(maximumX));
    const std::array<std::array<double, 2>, 16> samples = {{
        {{0.125, 0.125}}, {{0.375, 0.125}},
        {{0.625, 0.125}}, {{0.875, 0.125}},
        {{0.125, 0.375}}, {{0.375, 0.375}},
        {{0.625, 0.375}}, {{0.875, 0.375}},
        {{0.125, 0.625}}, {{0.375, 0.625}},
        {{0.625, 0.625}}, {{0.875, 0.625}},
        {{0.125, 0.875}}, {{0.375, 0.875}},
        {{0.625, 0.875}}, {{0.875, 0.875}}
    }};
    const double epsilon = std::abs(area) * 1.0e-10 + 1.0e-9;
    const bool positive = area > 0.0;

    for (std::int64_t y = firstY; y <= lastY; ++y)
    {
        for (std::int64_t x = firstX; x <= lastX; ++x)
        {
            std::uint16_t mask = 0u;
            for (std::size_t sample = 0; sample < samples.size(); ++sample)
            {
                const double sampleX = static_cast<double>(x)
                    + samples[sample][0];
                const double sampleY = static_cast<double>(y)
                    + samples[sample][1];
                const double edge0 = Edge(first, second, sampleX, sampleY);
                const double edge1 = Edge(second, third, sampleX, sampleY);
                const double edge2 = Edge(third, first, sampleX, sampleY);
                const bool inside = positive
                    ? edge0 >= -epsilon && edge1 >= -epsilon
                        && edge2 >= -epsilon
                    : edge0 <= epsilon && edge1 <= epsilon
                        && edge2 <= epsilon;
                if (inside)
                {
                    mask |= static_cast<std::uint16_t>(1u << sample);
                }
            }
            if (mask == 0u)
            {
                continue;
            }
            const std::int64_t wrapped =
                ((x % static_cast<std::int64_t>(width))
                    + static_cast<std::int64_t>(width))
                % static_cast<std::int64_t>(width);
            const std::size_t rasterY = static_cast<std::size_t>(height - 1u)
                - static_cast<std::size_t>(y);
            const std::size_t at = rasterY * width
                + static_cast<std::size_t>(wrapped);
            sampleMasks[at] |= mask;
        }
    }
    return true;
}

bool RasterizeIndexedTriangles(
    const std::vector<Point>& vertices,
    const std::vector<std::uint16_t>& indices,
    bool filterSea,
    const std::vector<std::uint8_t>& landBySourceProvince,
    std::uint32_t width,
    std::uint32_t height,
    std::vector<std::uint16_t>& sampleMasks,
    std::uint64_t& triangleCount
)
{
    for (std::size_t at = 0; at + 2u < indices.size(); at += 3u)
    {
        const std::uint16_t firstIndex = indices[at];
        const std::uint16_t secondIndex = indices[at + 1u];
        const std::uint16_t thirdIndex = indices[at + 2u];
        if (firstIndex >= vertices.size() || secondIndex >= vertices.size()
            || thirdIndex >= vertices.size())
        {
            continue;
        }
        const Point& first = vertices[firstIndex];
        const Point& second = vertices[secondIndex];
        const Point& third = vertices[thirdIndex];
        if (filterSea
            && !IsLandProvince(first.province, landBySourceProvince)
            && !IsLandProvince(second.province, landBySourceProvince)
            && !IsLandProvince(third.province, landBySourceProvince))
        {
            continue;
        }
        if (!RasterizeTriangle(
                first, second, third, width, height, sampleMasks))
        {
            return false;
        }
        ++triangleCount;
    }
    return true;
}

bool ReadIndices(
    Reader& reader,
    std::uint32_t bytes,
    std::vector<std::uint16_t>& indices
)
{
    if ((bytes & 1u) != 0u)
    {
        return false;
    }
    indices.resize(bytes / 2u);
    for (std::uint16_t& index : indices)
    {
        if (!reader.ReadU16(index))
        {
            return false;
        }
    }
    return true;
}

bool ParseBlock(
    const std::vector<std::uint8_t>& allBytes,
    std::size_t offset,
    const QuadBlock& block,
    std::uint32_t quadColumns,
    std::uint32_t width,
    std::uint32_t height,
    const std::vector<std::uint8_t>& landBySourceProvince,
    std::vector<std::uint16_t>& sampleMasks,
    std::uint64_t& terrainTriangles,
    std::uint64_t& beachTriangles
)
{
    Reader reader(allBytes, offset, block.bytes);
    const double originX = static_cast<double>(block.id % quadColumns) * 50.0
        + 25.0;
    const double originY = static_cast<double>(block.id / quadColumns) * 50.0
        + 25.0;

    std::uint32_t cachedQuadId = 0;
    std::uint32_t terrainVertexBytes = 0;
    if (!reader.ReadU32(cachedQuadId)
        || !reader.ReadU32(terrainVertexBytes)
        || cachedQuadId != block.id || terrainVertexBytes % 8u != 0u)
    {
        return false;
    }
    const std::uint32_t terrainVertexCount = terrainVertexBytes / 8u;
    std::vector<Point> terrainVertices(terrainVertexCount);
    for (Point& vertex : terrainVertices)
    {
        std::int16_t localX = 0;
        std::int16_t localY = 0;
        std::uint16_t lookupX = 0;
        std::uint16_t lookupY = 0;
        if (!reader.ReadI16(localX) || !reader.ReadI16(localY)
            || !reader.ReadU16(lookupX) || !reader.ReadU16(lookupY))
        {
            return false;
        }
        vertex.x = originX + static_cast<double>(localX) + 0.5;
        vertex.y = originY + static_cast<double>(localY) + 0.5;
        vertex.province = static_cast<std::uint32_t>(lookupX)
            + (static_cast<std::uint32_t>(lookupY) << 8u);
    }

    std::uint32_t terrainIndexBytes = 0;
    std::uint32_t terrainIndexRuns = 0;
    if (!reader.ReadU32(terrainIndexBytes)
        || !reader.ReadU32(terrainIndexRuns))
    {
        return false;
    }
    std::uint64_t decodedTerrainIndexBytes = 0;
    for (std::uint32_t run = 0; run < terrainIndexRuns; ++run)
    {
        std::uint32_t runBytes = 0;
        std::vector<std::uint16_t> indices;
        if (!reader.ReadU32(runBytes)
            || !ReadIndices(reader, runBytes, indices)
            || !RasterizeIndexedTriangles(
                terrainVertices, indices, true, landBySourceProvince,
                width, height, sampleMasks, terrainTriangles))
        {
            return false;
        }
        decodedTerrainIndexBytes += runBytes;
    }
    if (decodedTerrainIndexBytes != terrainIndexBytes)
    {
        return false;
    }

    std::uint32_t borderIndexBytes = 0;
    std::uint32_t borderVertexBytes = 0;
    if (!reader.ReadU32(borderIndexBytes)
        || !reader.Skip(borderIndexBytes)
        || !reader.ReadU32(borderVertexBytes)
        || !reader.Skip(borderVertexBytes)
        || borderVertexBytes % 12u != 0u)
    {
        return false;
    }

    std::uint32_t beachVertexBytes = 0;
    if (!reader.ReadU32(beachVertexBytes) || beachVertexBytes % 12u != 0u)
    {
        return false;
    }
    std::vector<Point> beachVertices(beachVertexBytes / 12u);
    for (Point& vertex : beachVertices)
    {
        float localX = 0.0f;
        float localY = 0.0f;
        std::uint32_t colour = 0;
        if (!reader.ReadFloat(localX) || !reader.ReadFloat(localY)
            || !reader.ReadU32(colour))
        {
            return false;
        }
        vertex.x = originX + static_cast<double>(localX);
        vertex.y = originY + static_cast<double>(localY);
        const std::uint32_t red = (colour >> 16u) & 0xFFu;
        const std::uint32_t green = (colour >> 8u) & 0xFFu;
        vertex.province = red + (green << 8u);
    }
    if (beachVertexBytes != 0u)
    {
        std::uint32_t beachIndexBytes = 0;
        std::vector<std::uint16_t> indices;
        if (!reader.ReadU32(beachIndexBytes)
            || !ReadIndices(reader, beachIndexBytes, indices)
            || !RasterizeIndexedTriangles(
                beachVertices, indices, true, landBySourceProvince,
                width, height, sampleMasks, beachTriangles))
        {
            return false;
        }
    }

    std::uint32_t metadataRecords = 0;
    if (!reader.ReadU32(metadataRecords)
        || metadataRecords
            > std::numeric_limits<std::size_t>::max() / 28u
        || !reader.Skip(static_cast<std::size_t>(metadataRecords) * 28u))
    {
        return false;
    }
    return reader.AtEnd();
}

Hoi3LandCoverageRaster Fail(
    Hoi3LandCoverageStatus status,
    std::string message
)
{
    Hoi3LandCoverageRaster result;
    result.status = status;
    result.message = std::move(message);
    return result;
}

}

Hoi3LandCoverageRaster BuildHoi3LandCoverageRaster(
    const std::filesystem::path& quadIndex,
    const std::filesystem::path& allQuads,
    std::uint32_t width,
    std::uint32_t height,
    const std::vector<std::uint8_t>& landBySourceProvince
)
{
    if (width == 0u || height == 0u || landBySourceProvince.empty())
    {
        return Fail(
            Hoi3LandCoverageStatus::DimensionMismatch,
            "the map dimensions or province classification are empty");
    }

    std::vector<std::uint8_t> indexBytes;
    std::vector<std::uint8_t> allBytes;
    if (!ReadFile(quadIndex, indexBytes) || !ReadFile(allQuads, allBytes))
    {
        return Fail(
            Hoi3LandCoverageStatus::SourceMissing,
            "the HOI3 quad cache could not be opened");
    }

    Reader indexReader(indexBytes, 0u, indexBytes.size());
    std::uint32_t blockCount = 0;
    std::uint32_t declaredBytes = 0;
    std::uint32_t maximumBlockBytes = 0;
    if (!indexReader.ReadU32(blockCount)
        || !indexReader.ReadU32(declaredBytes)
        || !indexReader.ReadU32(maximumBlockBytes)
        || declaredBytes != allBytes.size() || blockCount == 0u
        || maximumBlockBytes == 0u)
    {
        return Fail(
            Hoi3LandCoverageStatus::SourceMalformed,
            "quad_index.bin has an invalid header");
    }

    std::vector<QuadBlock> blocks(blockCount);
    std::uint64_t summedBytes = 0;
    for (QuadBlock& block : blocks)
    {
        if (!indexReader.ReadU32(block.id) || !indexReader.ReadU32(block.bytes)
            || block.bytes > maximumBlockBytes)
        {
            return Fail(
                Hoi3LandCoverageStatus::SourceMalformed,
                "quad_index.bin has an invalid block table");
        }
        summedBytes += block.bytes;
    }
    if (!indexReader.AtEnd() || summedBytes != allBytes.size())
    {
        return Fail(
            Hoi3LandCoverageStatus::SourceMalformed,
            "the quad cache block sizes do not match all_quads.bin");
    }

    Hoi3LandCoverageRaster result;
    result.width = width;
    result.height = height;
    result.blocks = blockCount;
    std::vector<std::uint16_t> sampleMasks(
        static_cast<std::size_t>(width) * height, 0u);
    const std::uint32_t quadColumns = width / 50u + 1u;
    std::size_t offset = 0u;
    for (const QuadBlock& block : blocks)
    {
        if (block.id >= quadColumns * (height / 50u + 1u)
            || !ParseBlock(
                allBytes, offset, block, quadColumns, width, height,
                landBySourceProvince, sampleMasks,
                result.terrainTriangles, result.beachTriangles))
        {
            return Fail(
                Hoi3LandCoverageStatus::SourceMalformed,
                "all_quads.bin block " + std::to_string(block.id)
                    + " is malformed");
        }
        offset += block.bytes;
    }

    result.values.resize(sampleMasks.size());
    for (std::size_t at = 0; at < sampleMasks.size(); ++at)
    {
        std::uint16_t mask = sampleMasks[at];
        std::uint32_t covered = 0u;
        while (mask != 0u)
        {
            covered += mask & 1u;
            mask >>= 1u;
        }
        result.values[at] = static_cast<std::uint8_t>(
            (covered * 255u + 8u) / 16u);
    }
    return result;
}

}
