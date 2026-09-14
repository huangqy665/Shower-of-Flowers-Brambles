#include "map_renderer_impl.hpp"

#include <algorithm>
#include <vector>

namespace dillen::presentation::gl {

void MapRenderer::Impl::UploadMapLines()
{
    if (mapLineBuffer == 0u)
    {
        return;
    }
    std::vector<float> vertices;
    mapLineDraws.clear();
    const auto append = [&](const MapLineMesh& lines, MapLineKind kind)
    {
        // Province-pair paths meet at shared topology nodes. Extending every
        // pair with an independent square cap is what produced the dark knots
        // seen in the previous implementation; HOI3's cached border pixels and
        // Alice's border graph both use the shared node itself as the endpoint.
        const MapLineRibbonMesh ribbon = BuildMapLineRibbonMesh(
            lines, rasterWidth, rasterHeight, false);
        if (ribbon.Empty())
        {
            return;
        }
        MapLineDraw draw;
        draw.first = static_cast<GLint>(vertices.size() / 9u);
        draw.count = static_cast<GLsizei>(ribbon.vertices.size());
        draw.kind = kind;
        for (const MapLineRibbonVertex& vertex : ribbon.vertices)
        {
            vertices.push_back(vertex.u);
            vertices.push_back(vertex.v);
            vertices.push_back(vertex.normalU);
            vertices.push_back(vertex.normalV);
            vertices.push_back(vertex.tangentU);
            vertices.push_back(vertex.tangentV);
            vertices.push_back(vertex.side);
            vertices.push_back(vertex.cap);
            vertices.push_back(vertex.distance);
        }
        mapLineDraws.push_back(draw);
    };
    append(provinceLines, MapLineKind::ProvinceBoundary);
    append(regionLines, MapLineKind::RegionBoundary);
    append(countryLines, MapLineKind::CountryBoundary);
    api.BindBuffer(GL_ARRAY_BUFFER, mapLineBuffer);
    api.BufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
        vertices.empty() ? nullptr : vertices.data(),
        GL_STATIC_DRAW);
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
    std::vector<float> vertices;
    vertices.reserve(coastlineRibbon.vertices.size() * 11u);
    for (const MapCoastlineRibbonVertex& vertex : coastlineRibbon.vertices)
    {
        vertices.push_back(vertex.u);
        vertices.push_back(vertex.v);
        vertices.push_back(vertex.normalU);
        vertices.push_back(vertex.normalV);
        vertices.push_back(vertex.tangentU);
        vertices.push_back(vertex.tangentV);
        vertices.push_back(vertex.side);
        vertices.push_back(vertex.cap);
        vertices.push_back(vertex.landCoverage);
        vertices.push_back(vertex.landProvince);
        vertices.push_back(vertex.waterKind);
    }
    api.BindBuffer(GL_ARRAY_BUFFER, coastlineResolveBuffer);
    api.BufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
        vertices.empty() ? nullptr : vertices.data(),
        GL_STATIC_DRAW
    );
}

void MapRenderer::Impl::UploadProvinceCoverageRibbon()
{
    if (provinceResolveBuffer == 0u)
    {
        return;
    }
    std::vector<float> vertices;
    vertices.reserve(provinceCoverageRibbon.vertices.size() * 11u);
    for (const MapProvinceCoverageRibbonVertex& vertex
         : provinceCoverageRibbon.vertices)
    {
        vertices.push_back(vertex.u);
        vertices.push_back(vertex.v);
        vertices.push_back(vertex.normalU);
        vertices.push_back(vertex.normalV);
        vertices.push_back(vertex.tangentU);
        vertices.push_back(vertex.tangentV);
        vertices.push_back(vertex.side);
        vertices.push_back(vertex.cap);
        vertices.push_back(vertex.firstProvince);
        vertices.push_back(vertex.secondProvince);
        vertices.push_back(vertex.blend);
    }
    api.BindBuffer(GL_ARRAY_BUFFER, provinceResolveBuffer);
    api.BufferData(
        GL_ARRAY_BUFFER,
        static_cast<GLsizeiptr>(vertices.size() * sizeof(float)),
        vertices.empty() ? nullptr : vertices.data(),
        GL_STATIC_DRAW
    );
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
    boundaryLookup = BuildMapBoundaryLookupRaster(
        boundaryTopology, regionBoundaryGroups, countryBoundaryGroups);
    countryLines = BuildGroupedBoundaryMesh(
        boundaryTopology, countryBoundaryGroups);
    regionLines = ExcludeGroupedBoundaryMesh(
        BuildGroupedBoundaryMesh(boundaryTopology, regionBoundaryGroups),
        countryBoundaryGroups);
    provinceLines = ExcludeGroupedBoundaryMesh(
        ExcludeGroupedBoundaryMesh(
            BuildProvinceBoundaryMesh(boundaryTopology),
            regionBoundaryGroups),
        countryBoundaryGroups);
    coastlineRibbon = BuildCoastlineCoverageRibbonMesh(boundaryTopology);
    provinceCoverageRibbon = BuildProvinceCoverageRibbonMesh(
        boundaryTopology);
    provinceLinesBuilt = true;
    UploadBoundaryTopology();
    UploadCoastlineRibbon();
    UploadProvinceCoverageRibbon();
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
    if (impl_ == nullptr || impl_->provinceIndices.empty())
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
    impl_->RebuildBoundaryTopology();
}

void MapRenderer::SetCountryBoundaryGroups(
    const std::vector<std::uint16_t>& groupsByProvinceIndex
)
{
    if (impl_ == nullptr || impl_->provinceIndices.empty())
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
    impl_->RebuildBoundaryTopology();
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
    impl_->hasMapLineTexture = true;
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
