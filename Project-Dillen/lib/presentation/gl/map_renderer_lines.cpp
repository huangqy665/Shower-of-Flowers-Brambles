#include "map_renderer_impl.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <type_traits>
#include <vector>

namespace dillen::presentation::gl {

namespace {

template <typename Vertex>
constexpr bool HasRibbonGeometryLayout()
{
    return std::is_standard_layout_v<Vertex>
        && std::is_trivially_copyable_v<Vertex>
        && offsetof(Vertex, u) == 0u
        && offsetof(Vertex, v) == sizeof(float)
        && offsetof(Vertex, normalU) == 2u * sizeof(float)
        && offsetof(Vertex, normalV) == 3u * sizeof(float)
        && offsetof(Vertex, tangentU) == 4u * sizeof(float)
        && offsetof(Vertex, tangentV) == 5u * sizeof(float)
        && offsetof(Vertex, side) == 6u * sizeof(float)
        && offsetof(Vertex, cap) == 7u * sizeof(float);
}

static_assert(sizeof(float) == 4u);
static_assert(HasRibbonGeometryLayout<MapLineRibbonVertex>()
    && sizeof(MapLineRibbonVertex) == 10u * sizeof(float)
    && offsetof(MapLineRibbonVertex, wrapAnchorU) == 9u * sizeof(float)
    && offsetof(MapLineRibbonVertex, distance) == 8u * sizeof(float));
static_assert(HasRibbonGeometryLayout<MapCoastlineRibbonVertex>()
    && sizeof(MapCoastlineRibbonVertex) == 12u * sizeof(float)
    && offsetof(MapCoastlineRibbonVertex, wrapAnchorU) == 11u * sizeof(float)
    && offsetof(MapCoastlineRibbonVertex, landCoverage) == 8u * sizeof(float)
    && offsetof(MapCoastlineRibbonVertex, landProvince) == 9u * sizeof(float)
    && offsetof(MapCoastlineRibbonVertex, waterKind) == 10u * sizeof(float));
static_assert(HasRibbonGeometryLayout<MapProvinceCoverageRibbonVertex>()
    && sizeof(MapProvinceCoverageRibbonVertex) == 12u * sizeof(float)
    && offsetof(MapProvinceCoverageRibbonVertex, wrapAnchorU) == 11u * sizeof(float)
    && offsetof(MapProvinceCoverageRibbonVertex, firstProvince) == 8u * sizeof(float)
    && offsetof(MapProvinceCoverageRibbonVertex, secondProvince) == 9u * sizeof(float)
    && offsetof(MapProvinceCoverageRibbonVertex, blend) == 10u * sizeof(float));

template <typename Vertex>
GLsizeiptr RibbonByteSize(std::size_t vertexCount)
{
    if (vertexCount > static_cast<std::size_t>(std::numeric_limits<GLsizei>::max())
        || vertexCount > static_cast<std::size_t>(
            std::numeric_limits<GLsizeiptr>::max()) / sizeof(Vertex))
    {
        throw std::length_error("map ribbon exceeds GL buffer capacity");
    }
    return static_cast<GLsizeiptr>(vertexCount * sizeof(Vertex));
}

template <typename Vertex>
GLsizeiptr RibbonSegmentByteSize(std::size_t segmentCount)
{
    if (segmentCount > static_cast<std::size_t>(
            std::numeric_limits<GLsizei>::max()) / 6u)
    {
        throw std::length_error("map coverage exceeds GL draw capacity");
    }
    return RibbonByteSize<Vertex>(segmentCount * 6u);
}

}

void MapRenderer::Impl::UploadMapLines()
{
    if (mapLineBuffer == 0u)
    {
        return;
    }
    const std::size_t segmentCount = boundaryTopology.landBoundaryLines.segments.size();
    if (segmentCount > static_cast<std::size_t>(
            std::numeric_limits<GLsizei>::max()) / 6u)
    {
        throw std::length_error("map lines exceed GL draw capacity");
    }
    api.BindBuffer(GL_ARRAY_BUFFER, mapLineBuffer);
    api.BufferData(GL_ARRAY_BUFFER,
        RibbonByteSize<MapLineRibbonVertex>(segmentCount * 6u),
        nullptr, GL_STATIC_DRAW);
    MapLineRibbonMesh batch;
    batch.vertices.reserve(std::min(segmentCount, kMapLineRibbonBatchSegments) * 6u);
    std::size_t uploadedVertices = 0u;
    mapLineDraws.clear();
    const auto append = [&](const MapLineMesh& lines, MapLineKind kind)
    {
        // Province-pair paths meet at shared topology nodes. Extending every
        // pair with an independent square cap is what produced the dark knots
        // seen in the previous implementation; HOI3's cached border pixels and
        // Alice's border graph both use the shared node itself as the endpoint.
        MapLineDraw draw;
        draw.first = static_cast<GLint>(uploadedVertices);
        draw.kind = kind;
        for (std::size_t first = 0u; first < lines.segments.size();)
        {
            const std::size_t count = std::min(
                kMapLineRibbonBatchSegments, lines.segments.size() - first);
            batch.vertices.clear();
            AppendMapLineRibbonMesh(lines, rasterWidth, rasterHeight,
                first, count, batch, false);
            if (!batch.Empty())
            {
                api.BufferSubData(GL_ARRAY_BUFFER,
                    RibbonByteSize<MapLineRibbonVertex>(uploadedVertices),
                    RibbonByteSize<MapLineRibbonVertex>(batch.vertices.size()),
                    batch.vertices.data());
                uploadedVertices += batch.vertices.size();
            }
            first += count;
        }
        draw.count = static_cast<GLsizei>(uploadedVertices) - draw.first;
        if (draw.count != 0)
        {
            mapLineDraws.push_back(draw);
        }
    };
    append(ExcludeGroupedBoundaryMesh(
        ExcludeGroupedBoundaryMesh(BuildProvinceBoundaryMesh(boundaryTopology),
            regionBoundaryGroups), countryBoundaryGroups),
        MapLineKind::ProvinceBoundary);
    append(ExcludeGroupedBoundaryMesh(
        BuildGroupedBoundaryMesh(boundaryTopology, regionBoundaryGroups),
        countryBoundaryGroups), MapLineKind::RegionBoundary);
    append(BuildGroupedBoundaryMesh(boundaryTopology, countryBoundaryGroups),
        MapLineKind::CountryBoundary);
}

bool MapRenderer::CheckBoundaryWrap(const MapCamera& restoreCamera, double nearDistance, std::string& message)
{
    if (!IsOpen() || impl_->windowWidth < 3 || impl_->windowHeight < 3)
    { message = "boundary wrap check requires an open map and a 3x3 drawable"; return false; }
    impl_->EnsureProvinceLines();
    const auto& topology = impl_->boundaryTopology;
    const int width = static_cast<int>(topology.width), height = static_cast<int>(topology.height);
    const auto province = [&](int column, int row) {
        return topology.surfaceProvinceIndices[static_cast<std::size_t>(row) * width + column];
    };
    for (const auto& segment : topology.landBoundaryLines.segments)
    {
        const double span = std::abs(segment.first.u - segment.second.u);
        if (segment.first.v != segment.second.v || span * width < 4.0 || span >= 0.5) continue;
        const double borderU = (static_cast<double>(segment.first.u) + segment.second.u) * 0.5;
        const double oppositeU = borderU < 0.5 ? borderU + 0.5 : borderU - 0.5;
        const int borderX = static_cast<int>(borderU * width), oppositeX = static_cast<int>(oppositeU * width);
        const int row = static_cast<int>(segment.first.v * height);
        if (oppositeX < 4 || oppositeX + 4 >= width || row < 4 || row + 4 >= height) continue;
        const auto low = static_cast<std::uint16_t>(segment.group);
        const auto high = static_cast<std::uint16_t>(segment.group >> 16u);
        const auto north = province(borderX, row - 2), south = province(borderX, row + 2);
        const auto interior = province(oppositeX, row);
        if (!low || low == high || std::min(north, south) != low || std::max(north, south) != high
            || !interior || interior == low || interior == high) continue;
        bool homogeneous = true;
        for (int vertical = -4; vertical <= 4 && homogeneous; ++vertical)
            for (int horizontal = -4; horizontal <= 4; ++horizontal)
                if (province(oppositeX + horizontal, row + vertical) != interior) { homogeneous = false; break; }
        if (!homogeneous) continue;

        const MapProjection projection{topology.width, topology.height};
        MapCamera probe;
        probe.distance = nearDistance;
        probe.bend = 0.0;
        probe.lookAtV = segment.first.v;
        const auto centreX = impl_->windowWidth / 2, centreY = impl_->windowHeight / 2;
        const auto glRow = impl_->windowHeight - 1 - centreY;
        auto& api = impl_->api;
        using Pixel = std::array<std::uint16_t, 4>;
        const auto readCoverage = [&](double longitude) {
            probe.lookAtU = longitude;
            Draw(projection, probe);
            std::array<Pixel, 9> pixels{};
            pixels.fill({0, 0, 0, 65535});
            api.BindFramebuffer(GL_READ_FRAMEBUFFER, impl_->surfaceResolveFramebuffer);
            api.ReadBuffer(GL_COLOR_ATTACHMENT1);
            api.ReadPixels(centreX - 1, glRow - 1, 3, 3, GL_RGBA, GL_UNSIGNED_SHORT, pixels.data());
            api.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            return pixels;
        };
        const auto borderPixels = readCoverage(borderU);
        const auto interiorPixels = readCoverage(oppositeU);
        std::array<std::uint8_t, 4> surface{};
        api.BindFramebuffer(GL_READ_FRAMEBUFFER, impl_->surfaceResolveFramebuffer);
        api.ReadBuffer(GL_COLOR_ATTACHMENT0);
        api.ReadPixels(centreX, glRow, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, surface.data());
        api.BindFramebuffer(GL_READ_FRAMEBUFFER, 0);
        const auto surfaceId = surface[0] | (static_cast<unsigned>(surface[1]) << 8u);
        const auto picked = PickAt(centreX, centreY);
        Draw(projection, restoreCamera);
        const auto matches = std::count_if(borderPixels.begin(), borderPixels.end(), [&](const Pixel& pixel) {
            return pixel[3] && std::min(pixel[0], pixel[1]) == low && std::max(pixel[0], pixel[1]) == high;
        });
        const auto leaks = std::count_if(interiorPixels.begin(), interiorPixels.end(), [](const Pixel& pixel) { return pixel[3] != 0; });
        message = "border=(" + std::to_string(borderX) + "," + std::to_string(row) + ") pair="
            + std::to_string(low) + "/" + std::to_string(high) + " near_hits=" + std::to_string(matches)
            + "/9 far_coverage=" + std::to_string(leaks) + "/9 surface=" + std::to_string(surfaceId)
            + " land_coverage=" + std::to_string(surface[2]) + " front_pick=" + std::to_string(picked)
            + " expected=" + std::to_string(interior);
        return matches != 0 && leaks == 0 && surfaceId == interior && surface[2] >= 128 && picked == interior;
    }
    message = "no real horizontal land border with a homogeneous antipodal land interior";
    return false;
}

void MapRenderer::Impl::UploadBoundaryTopology()
{
    if (boundaryTopology.Empty()
        || surfaceIndexTexture == 0u
        || surfaceKindTexture == 0u)
    {
        return;
    }
    api.BindTexture(GL_TEXTURE_2D, surfaceIndexTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R16UI),
        static_cast<GLsizei>(boundaryTopology.width),
        static_cast<GLsizei>(boundaryTopology.height), 0,
        GL_RED_INTEGER, GL_UNSIGNED_SHORT,
        boundaryTopology.surfaceProvinceIndices.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    api.BindTexture(GL_TEXTURE_2D, surfaceKindTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R8UI),
        static_cast<GLsizei>(boundaryTopology.width),
        static_cast<GLsizei>(boundaryTopology.height), 0,
        GL_RED_INTEGER, GL_UNSIGNED_BYTE,
        boundaryTopology.surfaceKinds.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void MapRenderer::Impl::UploadBoundaryLookup()
{
    if (boundaryLookupTexture == 0u || boundaryLookup.Empty())
    {
        return;
    }
    api.BindTexture(GL_TEXTURE_2D, boundaryLookupTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R16UI),
        static_cast<GLsizei>(boundaryLookup.width),
        static_cast<GLsizei>(boundaryLookup.height), 0,
        GL_RED_INTEGER, GL_UNSIGNED_SHORT,
        boundaryLookup.packedMasks.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void MapRenderer::Impl::UploadCoastlineRibbon()
{
    if (coastlineResolveBuffer == 0u)
    {
        return;
    }
    api.BindBuffer(GL_ARRAY_BUFFER, coastlineResolveBuffer);
    api.BufferData(
        GL_ARRAY_BUFFER,
        RibbonSegmentByteSize<MapCoastlineRibbonVertex>(boundaryTopology.coastlineLines.segments.size()),
        nullptr,
        GL_STATIC_DRAW
    );
    std::size_t uploadedVertices = 0u;
    BuildCoastlineCoverageRibbonBatches(boundaryTopology, kMapLineRibbonBatchSegments,
        [&](std::size_t, std::size_t, const MapCoastlineRibbonMesh& batch)
        {
            if (batch.Empty()) return;
            api.BufferSubData(GL_ARRAY_BUFFER,
                RibbonByteSize<MapCoastlineRibbonVertex>(uploadedVertices),
                RibbonByteSize<MapCoastlineRibbonVertex>(batch.vertices.size()),
                batch.vertices.data());
            uploadedVertices += batch.vertices.size();
        });
    coastlineVertexCount = static_cast<GLsizei>(uploadedVertices);
}

void MapRenderer::Impl::UploadProvinceCoverageRibbon()
{
    if (provinceResolveBuffer == 0u)
    {
        return;
    }
    api.BindBuffer(GL_ARRAY_BUFFER, provinceResolveBuffer);
    api.BufferData(
        GL_ARRAY_BUFFER,
        RibbonSegmentByteSize<MapProvinceCoverageRibbonVertex>(boundaryTopology.landBoundaryLines.segments.size()),
        nullptr,
        GL_STATIC_DRAW
    );
    std::size_t uploadedVertices = 0u;
    BuildProvinceCoverageRibbonBatches(boundaryTopology, kMapLineRibbonBatchSegments,
        [&](std::size_t, std::size_t, const MapProvinceCoverageRibbonMesh& batch)
        {
            if (batch.Empty()) return;
            api.BufferSubData(GL_ARRAY_BUFFER,
                RibbonByteSize<MapProvinceCoverageRibbonVertex>(uploadedVertices),
                RibbonByteSize<MapProvinceCoverageRibbonVertex>(batch.vertices.size()),
                batch.vertices.data());
            uploadedVertices += batch.vertices.size();
        });
    provinceCoverageVertexCount = static_cast<GLsizei>(uploadedVertices);
}

void MapRenderer::Impl::UploadRiverRibbon()
{
    if (riverBuffer == 0u)
    {
        return;
    }
    std::vector<float> vertices;
    vertices.reserve(riverRibbon.vertices.size() * 8u);
    for (const RiverRibbonVertex& vertex : riverRibbon.vertices)
    {
        vertices.push_back(vertex.u);
        vertices.push_back(vertex.v);
        vertices.push_back(vertex.normalU);
        vertices.push_back(vertex.normalV);
        vertices.push_back(vertex.side);
        vertices.push_back(vertex.baseV);
        vertices.push_back(vertex.flowV);
        vertices.push_back(vertex.width);
    }
    api.BindBuffer(GL_ARRAY_BUFFER, riverBuffer);
    api.BufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
        vertices.empty() ? nullptr : vertices.data(),
        GL_STATIC_DRAW
    );
}

void MapRenderer::Impl::EnsureProvinceLines()
{
    if (provinceLinesBuilt)
    {
        return;
    }
    RebuildBoundaryTopology();
}

void MapRenderer::Impl::RebuildBoundaryTopology()
{
    boundaryTopology = BuildMapBoundaryTopology(
        provinceIndices,
        terrainCategories,
        inlandWaterValues,
        rasterWidth,
        rasterHeight,
        waterCategory);
    UploadBoundaryTopology();
    UploadCoastlineRibbon();
    UploadProvinceCoverageRibbon();
    provinceLinesBuilt = true;
    RebuildBoundaryHierarchy();
}

void MapRenderer::Impl::RebuildBoundaryHierarchy()
{
    if (!provinceLinesBuilt)
    {
        RebuildBoundaryTopology();
        return;
    }
    boundaryLookup = BuildMapBoundaryLookupRaster(
        boundaryTopology, regionBoundaryGroups, countryBoundaryGroups);
    UploadBoundaryLookup();
    UploadMapLines();
}

void MapRenderer::Impl::RebuildInlandWater()
{
    if (inlandWaterValues.size()
        != static_cast<std::size_t>(rasterWidth) * rasterHeight)
    {
        riverRibbon = {};
        UploadRiverRibbon();
        return;
    }

    std::vector<std::uint8_t> riverCoverage(inlandWaterValues.size(), 0u);
    std::vector<std::uint8_t> openWaterCoverage(
        inlandWaterValues.size(), 0u);
    const bool hasRiverWidths =
        riverWidthValues.size() == inlandWaterValues.size();
    bool hasLakePixel = false;
    for (std::size_t at = 0; at < inlandWaterValues.size(); ++at)
    {
        const std::uint8_t features = inlandWaterValues[at];
        const MapSurfaceKind surface = boundaryTopology.surfaceKinds.size()
                == inlandWaterValues.size()
            ? static_cast<MapSurfaceKind>(boundaryTopology.surfaceKinds[at])
            : MapSurfaceKind::Land;
        const bool inlandWater = surface == MapSurfaceKind::InlandWater;
        hasLakePixel = hasLakePixel || inlandWater;
        const bool openWater = surface != MapSurfaceKind::Land;
        openWaterCoverage[at] = openWater ? 1u : 0u;
        if ((features & 0x01u) != 0u && !openWater)
        {
            riverCoverage[at] = hasRiverWidths
                ? riverWidthValues[at]
                : 40u;
        }
    }

    const std::vector<std::uint8_t> landRiverCoverage = riverCoverage;
    const auto inBounds = [&](std::int32_t x, std::int32_t y)
    {
        return x >= 0 && y >= 0
            && x < static_cast<std::int32_t>(rasterWidth)
            && y < static_cast<std::int32_t>(rasterHeight);
    };
    for (std::uint32_t y = 0u; y < rasterHeight; ++y)
    {
        for (std::uint32_t x = 0u; x < rasterWidth; ++x)
        {
            const std::size_t at =
                static_cast<std::size_t>(y) * rasterWidth + x;
            if (landRiverCoverage[at] == 0u)
            {
                continue;
            }
            std::uint32_t riverNeighbours = 0u;
            for (std::int32_t offsetY = -1; offsetY <= 1; ++offsetY)
            {
                for (std::int32_t offsetX = -1; offsetX <= 1; ++offsetX)
                {
                    if ((offsetX == 0 && offsetY == 0)
                        || !inBounds(
                            static_cast<std::int32_t>(x) + offsetX,
                            static_cast<std::int32_t>(y) + offsetY))
                    {
                        continue;
                    }
                    const std::size_t nearAt = static_cast<std::size_t>(
                        static_cast<std::int32_t>(y) + offsetY)
                            * rasterWidth
                        + static_cast<std::uint32_t>(
                            static_cast<std::int32_t>(x) + offsetX);
                    riverNeighbours += landRiverCoverage[nearAt] != 0u
                        ? 1u
                        : 0u;
                }
            }
            if (riverNeighbours > 1u)
            {
                continue;
            }
            bool extended = false;
            for (std::int32_t offsetX = -1;
                 offsetX <= 1 && !extended; ++offsetX)
            {
                for (std::int32_t offsetY = -1;
                     offsetY <= 1 && !extended; ++offsetY)
                {
                    const std::int32_t nearX =
                        static_cast<std::int32_t>(x) + offsetX;
                    const std::int32_t nearY =
                        static_cast<std::int32_t>(y) + offsetY;
                    if ((offsetX == 0 && offsetY == 0)
                        || !inBounds(nearX, nearY))
                    {
                        continue;
                    }
                    const std::size_t nearAt =
                        static_cast<std::size_t>(nearY) * rasterWidth
                        + static_cast<std::uint32_t>(nearX);
                    if (openWaterCoverage[nearAt] == 0u)
                    {
                        continue;
                    }
                    riverCoverage[nearAt] = static_cast<std::uint8_t>(
                        std::min<std::uint32_t>(
                            static_cast<std::uint32_t>(
                                landRiverCoverage[at]) * 2u,
                            255u));
                    extended = true;
                }
            }
        }
    }

    hasWater = hasLakePixel;
    riverRibbon = BuildRiverRibbonMesh(
        riverCoverage, rasterWidth, rasterHeight, riverWidthRasterPixels);
    UploadRiverRibbon();
}

void MapRenderer::SetProvinceBorderStyle(
    float red,
    float green,
    float blue,
    float alpha,
    std::uint32_t widthPixels
)
{
    SetMapLineStyle(
        MapLineKind::ProvinceBoundary,
        red,
        green,
        blue,
        alpha,
        static_cast<float>(widthPixels));
}

void MapRenderer::SetMapLineStyle(
    MapLineKind kind,
    float red,
    float green,
    float blue,
    float alpha,
    float widthPixels
)
{
    if (impl_ == nullptr)
    {
        return;
    }
    Impl::MapLineStyle& style =
        impl_->mapLineStyles[Impl::LineStyleIndex(kind)];
    style.colour[0] = std::clamp(red, 0.0f, 1.0f);
    style.colour[1] = std::clamp(green, 0.0f, 1.0f);
    style.colour[2] = std::clamp(blue, 0.0f, 1.0f);
    style.colour[3] = std::clamp(alpha, 0.0f, 1.0f);
    style.width = std::clamp(widthPixels, 0.0f, 12.0f);
}

void MapRenderer::SetMapLineOutlineStyle(
    MapLineKind kind,
    float red,
    float green,
    float blue,
    float alpha,
    float widthPixels
)
{
    if (impl_ == nullptr)
    {
        return;
    }
    Impl::MapLineStyle& style =
        impl_->mapLineStyles[Impl::LineStyleIndex(kind)];
    style.outlineColour[0] = std::clamp(red, 0.0f, 1.0f);
    style.outlineColour[1] = std::clamp(green, 0.0f, 1.0f);
    style.outlineColour[2] = std::clamp(blue, 0.0f, 1.0f);
    style.outlineColour[3] = std::clamp(alpha, 0.0f, 1.0f);
    style.outlineWidth = std::clamp(widthPixels, 0.0f, 6.0f);
}

void MapRenderer::SetBoundaryGroups(
    const std::vector<std::uint16_t>& groupsByProvinceIndex
)
{
    SetCountryBoundaryGroups(groupsByProvinceIndex);
}

void MapRenderer::SetRegionBoundaryGroups(
    const std::vector<std::uint16_t>& groupsByProvinceIndex
)
{
    if (impl_ == nullptr || impl_->provinceIndices.empty()
        || impl_->regionBoundaryGroups == groupsByProvinceIndex)
    {
        return;
    }
    const std::uint16_t greatest = *std::max_element(
        impl_->provinceIndices.begin(), impl_->provinceIndices.end());
    if (groupsByProvinceIndex.size() <= greatest)
    {
        return;
    }
    impl_->regionBoundaryGroups = groupsByProvinceIndex;
    impl_->RebuildBoundaryHierarchy();
}

void MapRenderer::SetCountryBoundaryGroups(
    const std::vector<std::uint16_t>& groupsByProvinceIndex
)
{
    if (impl_ == nullptr || impl_->provinceIndices.empty()
        || impl_->countryBoundaryGroups == groupsByProvinceIndex)
    {
        return;
    }
    const std::uint16_t greatest = *std::max_element(
        impl_->provinceIndices.begin(), impl_->provinceIndices.end());
    if (groupsByProvinceIndex.size() <= greatest)
    {
        return;
    }
    impl_->countryBoundaryGroups = groupsByProvinceIndex;
    impl_->RebuildBoundaryHierarchy();
}

void MapRenderer::SetMapLineTextureAtlas(
    const std::vector<std::uint8_t>& rgba,
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t cellsPerRow,
    std::uint32_t cellsPerColumn
)
{
    if (impl_ == nullptr || width == 0u || height == 0u
        || cellsPerRow == 0u || cellsPerColumn == 0u
        || width % cellsPerRow != 0u || height % cellsPerColumn != 0u
        || rgba.size() != static_cast<std::size_t>(width) * height * 4u)
    {
        return;
    }
    Api& api = impl_->api;
    api.BindTexture(GL_TEXTURE_2D, impl_->mapLineTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    impl_->mapLineTextureColumns = cellsPerRow;
    impl_->mapLineTextureRows = cellsPerColumn;
    impl_->mapLineTextureStep = {1.0f / cellsPerRow, 1.0f / cellsPerColumn};
    impl_->mapLineTextureInset = {0.0f, 0.0f};
    impl_->mapLineTextureSpan = impl_->mapLineTextureStep;
    impl_->mapLineTextureColourAlpha = 0.0f;
    impl_->hasMapLineTexture = true;
}

void MapRenderer::SetMapLineTextureSampling(
    float columnStep, float rowStep, float insetU, float insetV,
    float spanU, float spanV, float colourAlphaExponent
)
{
    if (!impl_ || !impl_->hasMapLineTexture) return;
    for (const auto value : {columnStep, rowStep, insetU, insetV, spanU, spanV, colourAlphaExponent})
        if (!std::isfinite(value) || value < 0.0f) return;
    if (columnStep == 0.0f || rowStep == 0.0f || spanU == 0.0f || spanV == 0.0f
        || insetU + spanU > 1.0f || insetV + spanV > 1.0f) return;
    impl_->mapLineTextureStep = {columnStep, rowStep};
    impl_->mapLineTextureInset = {insetU, insetV};
    impl_->mapLineTextureSpan = {spanU, spanV};
    impl_->mapLineTextureColourAlpha = colourAlphaExponent;
}

void MapRenderer::SetMapLineTextureStyle(
    MapLineKind kind,
    std::uint32_t cellColumn,
    std::uint32_t cellRow,
    float repeatPixels,
    float strength
)
{
    if (impl_ == nullptr
        || cellColumn >= impl_->mapLineTextureColumns
        || cellRow >= impl_->mapLineTextureRows)
    {
        return;
    }
    Impl::MapLineStyle& style =
        impl_->mapLineStyles[Impl::LineStyleIndex(kind)];
    style.textureColumn = cellColumn;
    style.textureRow = cellRow;
    style.textureRepeat = std::max(repeatPixels, 0.0f);
    style.textureStrength = std::clamp(strength, 0.0f, 1.0f);
}

void MapRenderer::SetRiverTexture(
    const std::vector<std::uint8_t>& rgba,
    std::uint32_t width,
    std::uint32_t height
)
{
    if (impl_ == nullptr
        || rgba.size() != static_cast<std::size_t>(width) * height * 4u
        || width == 0 || height == 0)
    {
        return;
    }
    Api& api = impl_->api;
    api.BindTexture(GL_TEXTURE_2D, impl_->riverTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // CLAMP, not REPEAT -- confirmed against the real game's own river draw
    // call (address_u/address_v = D3DTADDRESS_CLAMP for this texture's
    // stage specifically, unlike SetRiverMovementTexture's). It is a
    // static shape/shading layer, not something meant to tile seamlessly
    // along the river's length.
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    impl_->hasRiverTexture = true;
}

void MapRenderer::SetRiverMovementTexture(
    const std::vector<std::uint8_t>& rgba,
    std::uint32_t width,
    std::uint32_t height
)
{
    if (impl_ == nullptr
        || rgba.size() != static_cast<std::size_t>(width) * height * 4u
        || width == 0 || height == 0)
    {
        return;
    }
    Api& api = impl_->api;
    api.BindTexture(GL_TEXTURE_2D, impl_->riverMovementTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // WRAP -- this is the texture the real shader scrolls over time (see
    // SetRiverMovementTexture's own header comment), confirmed
    // WRAP-addressed in the same live capture that confirmed
    // SetRiverTexture's CLAMP.
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    impl_->hasRiverMovementTexture = true;
}

}
