#include "map_renderer_impl.hpp"

#include <cstring>
#include <vector>

namespace dillen::presentation::gl {

namespace {

std::vector<std::uint8_t> PackAtlasLayers(
    const std::vector<std::uint8_t>& rgba,
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t cellsPerSide
)
{
    if (cellsPerSide == 0 || width == 0 || height == 0
        || width % cellsPerSide != 0 || height % cellsPerSide != 0
        || rgba.size() != static_cast<std::size_t>(width) * height * 4u)
    {
        return {};
    }

    const std::uint32_t cellWidth = width / cellsPerSide;
    const std::uint32_t cellHeight = height / cellsPerSide;
    const std::size_t rowBytes = static_cast<std::size_t>(cellWidth) * 4u;
    const std::size_t layerBytes = rowBytes * cellHeight;
    std::vector<std::uint8_t> layers(rgba.size());

    for (std::uint32_t cellY = 0; cellY < cellsPerSide; ++cellY)
    {
        for (std::uint32_t cellX = 0; cellX < cellsPerSide; ++cellX)
        {
            const std::uint32_t layer = cellY * cellsPerSide + cellX;
            for (std::uint32_t row = 0; row < cellHeight; ++row)
            {
                const std::size_t sourceOffset =
                    (static_cast<std::size_t>(cellY * cellHeight + row)
                        * width
                        + cellX * cellWidth)
                    * 4u;
                const std::size_t destinationOffset =
                    static_cast<std::size_t>(layer) * layerBytes
                    + static_cast<std::size_t>(row) * rowBytes;
                std::memcpy(
                    layers.data() + destinationOffset,
                    rgba.data() + sourceOffset,
                    rowBytes
                );
            }
        }
    }
    return layers;
}

}

void MapRenderer::SetTerrainRaster(
    const std::vector<std::uint8_t>& categories,
    std::uint32_t width,
    std::uint32_t height,
    const std::vector<std::uint32_t>& colours
)
{
    if (impl_ == nullptr
        || categories.size()
            != static_cast<std::size_t>(width) * height
        || width != impl_->rasterWidth
        || height != impl_->rasterHeight)
    {
        return;
    }
    Api& api = impl_->api;
    api.BindTexture(GL_TEXTURE_2D, impl_->terrainTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R8UI),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RED_INTEGER, GL_UNSIGNED_BYTE, categories.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // 0x00RRGGBB from content to RGBA8 memory order (R,G,B,A), one texel per
    // category, up to 32.
    std::uint32_t texels[32];
    for (std::size_t at = 0; at < 32; ++at)
    {
        const std::uint32_t c = at < colours.size() ? colours[at] : 0u;
        texels[at] = 0xFF000000u
            | ((c & 0xFFu) << 16)
            | (c & 0xFF00u)
            | ((c >> 16) & 0xFFu);
    }
    api.BindTexture(GL_TEXTURE_2D, impl_->terrainPaletteTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8), 32, 1, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, texels
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    impl_->hasTerrain = true;
    impl_->terrainCategories = categories;
    impl_->RebuildBoundaryTopology();
    impl_->RebuildInlandWater();
}

void MapRenderer::SetProvinceEnvironment(
    const std::vector<std::uint8_t>& environmentRgb
)
{
    if (impl_ == nullptr
        || environmentRgb.size()
            != static_cast<std::size_t>(impl_->paletteSide)
                * impl_->paletteSide * 3u)
    {
        return;
    }
    Api& api = impl_->api;
    api.BindTexture(GL_TEXTURE_2D, impl_->provinceEnvironmentTexture);
    api.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGB8),
        static_cast<GLsizei>(impl_->paletteSide),
        static_cast<GLsizei>(impl_->paletteSide), 0,
        GL_RGB, GL_UNSIGNED_BYTE, environmentRgb.data()
    );
    api.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    impl_->hasProvinceEnvironment = true;
}

void MapRenderer::SetMapVisibilityRaster(
    const std::vector<std::uint8_t>& visibility,
    std::uint32_t width,
    std::uint32_t height
)
{
    if (impl_ == nullptr
        || visibility.size() != static_cast<std::size_t>(width) * height
        || width == 0u || height == 0u)
    {
        return;
    }
    Api& api = impl_->api;
    api.BindTexture(GL_TEXTURE_2D, impl_->mapVisibilityTexture);
    api.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RED, GL_UNSIGNED_BYTE, visibility.data()
    );
    api.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    impl_->hasMapVisibility = true;
}

void MapRenderer::SetTerrainMix(float mix)
{
    if (impl_ != nullptr)
    {
        impl_->terrainMix = mix < 0.0f ? 0.0f : (mix > 1.0f ? 1.0f : mix);
    }
}

void MapRenderer::SetTerrainRaw(
    const std::vector<std::uint8_t>& raw,
    std::uint32_t width,
    std::uint32_t height
)
{
    if (impl_ == nullptr
        || raw.size() != static_cast<std::size_t>(width) * height
        || width != impl_->rasterWidth
        || height != impl_->rasterHeight)
    {
        return;
    }
    Api& api = impl_->api;
    api.BindTexture(GL_TEXTURE_2D, impl_->terrainRawTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R8UI),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RED_INTEGER, GL_UNSIGNED_BYTE, raw.data()
    );
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    impl_->hasTerrainRaw = true;
}

void MapRenderer::SetTerrainDetail(
    const std::vector<std::uint8_t>& rgba,
    std::uint32_t width,
    std::uint32_t height,
    std::uint32_t cellsPerSide
)
{
    if (impl_ == nullptr
        || rgba.size() != static_cast<std::size_t>(width) * height * 4u
        || width == 0 || height == 0 || cellsPerSide == 0
        || width % cellsPerSide != 0 || height % cellsPerSide != 0)
    {
        return;
    }
    const std::vector<std::uint8_t> layers = PackAtlasLayers(
        rgba, width, height, cellsPerSide);
    if (layers.empty())
    {
        return;
    }
    const std::uint32_t cellWidth = width / cellsPerSide;
    const std::uint32_t cellHeight = height / cellsPerSide;
    const std::uint32_t layerCount = cellsPerSide * cellsPerSide;
    Api& api = impl_->api;
    api.BindTexture(GL_TEXTURE_2D_ARRAY, impl_->detailTexture);
    api.TexImage3D(
        GL_TEXTURE_2D_ARRAY, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(cellWidth),
        static_cast<GLsizei>(cellHeight),
        static_cast<GLsizei>(layerCount), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, layers.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D_ARRAY);
    api.TexParameteri(
        GL_TEXTURE_2D_ARRAY,
        GL_TEXTURE_MIN_FILTER,
        GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_REPEAT);
    impl_->hasDetail = true;
    impl_->detailCells = static_cast<std::int32_t>(cellsPerSide);
}

void MapRenderer::SetTerrainAlpha(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->detailAlphaTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

void MapRenderer::SetTerrainColormap(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->colormapTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    impl_->hasColormap = true;
}

void MapRenderer::SetTerrainColormapClose(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->colormapCloseTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    impl_->hasColormapClose = true;
}

void MapRenderer::SetTerrainColormapNear(
    const std::vector<std::uint8_t>& rgba,
    std::uint32_t tileSize,
    std::uint32_t columns,
    std::uint32_t rows,
    std::uint32_t nativeWidth,
    std::uint32_t nativeHeight
)
{
    if (impl_ == nullptr || tileSize == 0 || columns == 0 || rows == 0
        || nativeWidth == 0 || nativeHeight == 0
        || rgba.size() != static_cast<std::size_t>(tileSize) * tileSize * 4u
            * columns * rows)
    {
        return;
    }
    Api& api = impl_->api;
    api.BindTexture(GL_TEXTURE_2D_ARRAY, impl_->colormapNearTexture);
    api.TexImage3D(
        GL_TEXTURE_2D_ARRAY, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(tileSize), static_cast<GLsizei>(tileSize),
        static_cast<GLsizei>(columns * rows), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    // The shader performs one global bilinear sample with texelFetch so the
    // four contributing texels may come from different array layers. A
    // per-layer mip chain cannot preserve continuity across those boundaries.
    api.TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api.TexParameteri(GL_TEXTURE_2D_ARRAY, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    api.TexParameteri(
        GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(
        GL_TEXTURE_2D_ARRAY, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    impl_->colormapNearColumns = static_cast<float>(columns);
    impl_->colormapNearRows = static_cast<float>(rows);
    impl_->colormapNearTileSize = static_cast<float>(tileSize);
    impl_->colormapNearNativeWidth = static_cast<float>(nativeWidth);
    impl_->colormapNearNativeHeight = static_cast<float>(nativeHeight);
    impl_->hasColormapNear = true;
}

void MapRenderer::SetPoliticalRelief(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->politicalReliefTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    impl_->hasPoliticalRelief = true;
}

void MapRenderer::SetTerrainColormapWater(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->colormapWaterTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    impl_->hasColormapWater = true;
}

void MapRenderer::SetOceanTexture(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->oceanTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    impl_->hasOcean = true;
}

void MapRenderer::SetWaterBlurTexture(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->waterBlurTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    impl_->hasWaterBlur = true;
}

void MapRenderer::SetBaseTexture(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->baseTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    impl_->hasBase = true;
}

void MapRenderer::SetGrainNoiseTexture(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->grainNoiseTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    impl_->hasGrainNoise = true;
}

void MapRenderer::SetSeaNormalTexture(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->seaNormalTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    impl_->hasSeaNormal = true;
}

void MapRenderer::SetShimmerNoiseTexture(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->shimmerNoiseTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    impl_->hasShimmerNoise = true;
}

void MapRenderer::SetOverlayTileTexture(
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
    api.BindTexture(GL_TEXTURE_2D, impl_->overlayTileTexture);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_RGBA8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RGBA, GL_UNSIGNED_BYTE, rgba.data()
    );
    api.GenerateMipmap(GL_TEXTURE_2D);
    api.TexParameteri(
        GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    // 0 when unsupported/unqueried -- see the Open() comment.
    if (impl_->maxAnisotropy > 0.0f)
    {
        api.TexParameterf(
            GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT,
            impl_->maxAnisotropy);
    }
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    impl_->hasOverlayTile = true;
}

void MapRenderer::SetTerrainWaterCategory(std::uint32_t category)
{
    if (impl_ != nullptr)
    {
        impl_->waterCategory = category;
        impl_->RebuildBoundaryTopology();
        impl_->RebuildInlandWater();
    }
}

void MapRenderer::SetWaterRaster(
    const std::vector<std::uint8_t>& water,
    std::uint32_t width,
    std::uint32_t height
)
{
    if (impl_ == nullptr
        || water.size() != static_cast<std::size_t>(width) * height
        || width != impl_->rasterWidth
        || height != impl_->rasterHeight)
    {
        return;
    }
    impl_->inlandWaterValues = water;
    impl_->RebuildBoundaryTopology();
    impl_->RebuildInlandWater();
}

void MapRenderer::SetLandCoverageRaster(
    const std::vector<std::uint8_t>& coverage,
    std::uint32_t width,
    std::uint32_t height
)
{
    if (impl_ == nullptr
        || coverage.size() != static_cast<std::size_t>(width) * height
        || width != impl_->rasterWidth
        || height != impl_->rasterHeight)
    {
        return;
    }
    Api& api = impl_->api;
    api.BindTexture(GL_TEXTURE_2D, impl_->landCoverageTexture);
    api.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    api.TexImage2D(
        GL_TEXTURE_2D, 0, static_cast<GLint>(GL_R8),
        static_cast<GLsizei>(width), static_cast<GLsizei>(height), 0,
        GL_RED, GL_UNSIGNED_BYTE, coverage.data()
    );
    api.PixelStorei(GL_UNPACK_ALIGNMENT, 4);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    api.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    impl_->hasLandCoverage = true;
}

void MapRenderer::SetRiverWidthRaster(
    const std::vector<std::uint8_t>& riverWidth,
    std::uint32_t width,
    std::uint32_t height
)
{
    if (impl_ == nullptr
        || riverWidth.size() != static_cast<std::size_t>(width) * height
        || width != impl_->rasterWidth
        || height != impl_->rasterHeight)
    {
        return;
    }
    impl_->riverWidthValues = riverWidth;
    impl_->RebuildInlandWater();
}

double MapRenderer::PolarPad() const noexcept
{
    return impl_ == nullptr ? 0.0 : impl_->polarPad;
}

}
