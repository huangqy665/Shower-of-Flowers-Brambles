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
    const auto append = [&](const MapLineMesh& mesh, MapLineKind kind)
    {
        if (mesh.Empty())
        {
            return;
        }
        MapLineDraw draw;
        draw.first = static_cast<GLint>(vertices.size() / 2u);
        draw.kind = kind;
        for (const MapLineSegment& segment : mesh.segments)
        {
            vertices.push_back(segment.previous.u);
            vertices.push_back(segment.previous.v);
            vertices.push_back(segment.first.u);
            vertices.push_back(segment.first.v);
            vertices.push_back(segment.second.u);
            vertices.push_back(segment.second.v);
            vertices.push_back(segment.next.u);
            vertices.push_back(segment.next.v);
        }
        draw.count = static_cast<GLsizei>(vertices.size() / 2u)
            - draw.first;
        mapLineDraws.push_back(draw);
    };
    append(provinceLines, MapLineKind::ProvinceBoundary);
    append(administrativeLines, MapLineKind::AdministrativeBoundary);
    append(coastlineLines, MapLineKind::Coastline);
    append(riverLines, MapLineKind::River);

    api.BindBuffer(GL_ARRAY_BUFFER, mapLineBuffer);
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
    provinceLines = BuildCategoricalBoundaryMesh(
        provinceIndices, rasterWidth, rasterHeight, 0.85f, true, 0u);
    provinceLinesBuilt = true;
    UploadMapLines();
}

void MapRenderer::Impl::RebuildCoastline()
{
    coastlineLines = {};
    administrativeLines = {};
    if (terrainCategories.size()
            != static_cast<std::size_t>(rasterWidth) * rasterHeight
        || provinceIndices.size() != terrainCategories.size()
        || waterCategory > 0xFFu)
    {
        UploadMapLines();
        return;
    }
    std::vector<std::uint8_t> water(terrainCategories.size(), 0u);
    const std::uint8_t category = static_cast<std::uint8_t>(waterCategory);
    std::uint16_t greatestProvince = 0u;
    for (const std::uint16_t province : provinceIndices)
    {
        greatestProvince = std::max(greatestProvince, province);
    }
    std::vector<std::uint32_t> waterVotes(
        static_cast<std::size_t>(greatestProvince) + 1u, 0u);
    std::vector<std::uint32_t> landVotes(
        static_cast<std::size_t>(greatestProvince) + 1u, 0u);
    for (std::size_t at = 0; at < terrainCategories.size(); ++at)
    {
        const bool inlandWater = inlandWaterValues.size()
                == terrainCategories.size()
            && (inlandWaterValues[at] & 0x02u) != 0u;
        water[at] = terrainCategories[at] == category || inlandWater
            ? 1u
            : 0u;
        const std::uint16_t province = provinceIndices[at];
        if (province == 0u)
        {
            continue;
        }
        if (water[at] != 0u)
        {
            ++waterVotes[province];
        }
        else if (terrainCategories[at] != 0xFFu)
        {
            ++landVotes[province];
        }
    }
    std::vector<std::uint16_t> landProvinceIndices = provinceIndices;
    for (std::size_t at = 0; at < landProvinceIndices.size(); ++at)
    {
        const std::uint16_t province = landProvinceIndices[at];
        if (water[at] != 0u
            || (province != 0u
                && waterVotes[province] > landVotes[province]))
        {
            landProvinceIndices[at] = 0u;
        }
    }
    provinceLines = BuildCategoricalBoundaryMesh(
        landProvinceIndices, rasterWidth, rasterHeight, 0.85f, false, 0u);
    coastlineLines = BuildMaskBoundaryMesh(
        water, rasterWidth, rasterHeight, 1.35f);
    if (!administrativeGroups.empty())
    {
        std::vector<std::uint16_t> groupsByPixel(
            landProvinceIndices.size(), 0u);
        for (std::size_t at = 0; at < landProvinceIndices.size(); ++at)
        {
            const std::uint16_t province = landProvinceIndices[at];
            if (province < administrativeGroups.size())
            {
                groupsByPixel[at] = administrativeGroups[province];
            }
        }
        administrativeLines = BuildCategoricalBoundaryMesh(
            groupsByPixel, rasterWidth, rasterHeight, 0.90f, false, 1u);
    }
    provinceLinesBuilt = true;
    UploadMapLines();
}

void MapRenderer::Impl::RebuildInlandWater()
{
    if (inlandWaterValues.size()
        != static_cast<std::size_t>(rasterWidth) * rasterHeight)
    {
        riverLines = {};
        UploadMapLines();
        return;
    }

    std::vector<std::uint8_t> lakeCoverage(inlandWaterValues.size(), 0u);
    std::vector<std::uint8_t> riverCoverage(inlandWaterValues.size(), 0u);
    bool hasLakePixel = false;
    for (std::size_t at = 0; at < inlandWaterValues.size(); ++at)
    {
        const std::uint8_t features = inlandWaterValues[at];
        if ((features & 0x02u) != 0u)
        {
            lakeCoverage[at] = 0xFFu;
            hasLakePixel = true;
        }
        const bool openWater = (features & 0x02u) != 0u
            || (terrainCategories.size() == inlandWaterValues.size()
                && waterCategory <= 0xFFu
                && terrainCategories[at]
                    == static_cast<std::uint8_t>(waterCategory));
        if ((features & 0x01u) != 0u && !openWater)
        {
            riverCoverage[at] = 0xFFu;
        }
    }

    api.BindTexture(GL_TEXTURE_2D, waterTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R8),
        static_cast<GLsizei>(rasterWidth),
        static_cast<GLsizei>(rasterHeight), 0,
        GL_RED, GL_UNSIGNED_BYTE, lakeCoverage.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    hasWater = hasLakePixel;
    riverLines = BuildThinFeatureMesh(
        riverCoverage, rasterWidth, rasterHeight, 0.65f);
    UploadMapLines();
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
    impl_->administrativeGroups = groupsByProvinceIndex;
    impl_->RebuildCoastline();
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
    style.textureRepeat = std::max(repeatPixels, 1.0f);
    style.textureStrength = std::clamp(strength, 0.0f, 1.0f);
}

}
