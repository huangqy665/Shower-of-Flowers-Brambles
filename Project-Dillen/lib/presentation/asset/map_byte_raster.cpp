#include "map_byte_raster.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include "package_content_digest.hpp"

namespace dillen::presentation {

namespace {

MapByteRaster Fail(MapByteRasterStatus status, std::string message)
{
    MapByteRaster raster;
    raster.status = status;
    raster.message = std::move(message);
    return raster;
}

bool ReadUnsigned(
    const presentation_contract::PresentationAsset& asset,
    const std::string& key,
    std::uint32_t& output,
    std::string& message
)
{
    const auto entry = asset.properties.find(key);
    if (entry == asset.properties.end() || entry->second.empty())
    {
        message = "property '" + key + "' is missing";
        return false;
    }
    std::uint64_t value = 0;
    for (const char character : entry->second)
    {
        if (character < '0' || character > '9')
        {
            message = "property '" + key + "' is not a number";
            return false;
        }
        value = value * 10 + static_cast<std::uint64_t>(character - '0');
        if (value > 0xFFFFFFFFull)
        {
            message = "property '" + key + "' is out of range";
            return false;
        }
    }
    output = static_cast<std::uint32_t>(value);
    return true;
}

// `name:packedColour:isWater`
bool ParseCategory(const std::string& text, MapTerrainCategory& out)
{
    const std::size_t first = text.find(':');
    if (first == std::string::npos)
    {
        return false;
    }
    const std::size_t second = text.find(':', first + 1);
    if (second == std::string::npos)
    {
        return false;
    }
    out.name = text.substr(0, first);
    const std::string colour = text.substr(first + 1, second - first - 1);
    const std::string water = text.substr(second + 1);
    if (out.name.empty() || colour.empty())
    {
        return false;
    }
    char* end = nullptr;
    const unsigned long packed = std::strtoul(colour.c_str(), &end, 10);
    if (end == colour.c_str() || *end != '\0' || packed > 0xFFFFFFul)
    {
        return false;
    }
    out.colour = static_cast<std::uint32_t>(packed);
    out.isWater = water == "1";
    return true;
}

}

MapByteRaster LoadMapByteRaster(const presentation_contract::PresentationAsset& asset)
{
    const bool terrain = asset.kind == "map_terrain_raster";
    if (!terrain && asset.kind != "map_water_raster"
        && asset.kind != "map_terrain_raw"
        && asset.kind != "map_river_width_raster"
        && asset.kind != "map_land_coverage_raster")
    {
        return Fail(
            MapByteRasterStatus::AssetKindMismatch,
            "asset '" + asset.canonicalName + "' is a " + asset.kind
        );
    }

    const auto format = asset.properties.find("format");
    if (format == asset.properties.end())
    {
        return Fail(MapByteRasterStatus::PropertyMissing,
            "property 'format' is missing");
    }
    if (format->second != "byte8_rle")
    {
        return Fail(MapByteRasterStatus::PropertyInvalid,
            "unknown raster format '" + format->second + "'");
    }

    MapByteRaster raster;
    std::string message;
    if (!ReadUnsigned(asset, "width", raster.width, message)
        || !ReadUnsigned(asset, "height", raster.height, message))
    {
        return Fail(MapByteRasterStatus::PropertyInvalid, message);
    }
    if (raster.width == 0 || raster.height == 0)
    {
        return Fail(MapByteRasterStatus::PropertyInvalid,
            "the raster has no area");
    }

    if (terrain)
    {
        std::uint32_t count = 0;
        if (!ReadUnsigned(asset, "terrain_category_count", count, message))
        {
            return Fail(MapByteRasterStatus::PropertyInvalid, message);
        }
        for (std::uint32_t at = 0; at < count; ++at)
        {
            const auto entry = asset.properties.find(
                "terrain_category_" + std::to_string(at));
            MapTerrainCategory category;
            if (entry == asset.properties.end()
                || !ParseCategory(entry->second, category))
            {
                return Fail(MapByteRasterStatus::PropertyInvalid,
                    "terrain_category_" + std::to_string(at)
                        + " is missing or malformed");
            }
            raster.categories.push_back(std::move(category));
        }
    }

    const std::filesystem::path payload =
        std::filesystem::path(asset.source.physicalDirectory)
            / asset.assetPath;
    std::string bytes;
    {
        std::ifstream stream(payload, std::ios::binary);
        if (!stream)
        {
            return Fail(MapByteRasterStatus::PayloadMissing,
                "payload " + payload.string() + " could not be opened");
        }
        bytes.assign(
            std::istreambuf_iterator<char>(stream),
            std::istreambuf_iterator<char>()
        );
    }

    // Before decoding, not after: a payload that fails its digest is a
    // different file, not a raster with a problem.
    const std::string digest = kernel::ComputeContentDigest(bytes);
    if (digest != asset.assetDigest)
    {
        return Fail(MapByteRasterStatus::PayloadDigestMismatch,
            "payload digest " + digest + " does not match the declared "
                + asset.assetDigest);
    }

    if ((bytes.size() % 3) != 0)
    {
        return Fail(MapByteRasterStatus::PayloadMalformed,
            "the payload is not a whole number of (value, count) runs");
    }

    const std::size_t expected =
        static_cast<std::size_t>(raster.width) * raster.height;
    raster.values.reserve(expected);
    for (std::size_t cursor = 0; cursor < bytes.size(); cursor += 3)
    {
        const auto byte = [&bytes](std::size_t at)
        {
            return static_cast<std::uint32_t>(
                static_cast<unsigned char>(bytes[at]));
        };
        const std::uint8_t value = static_cast<std::uint8_t>(byte(cursor));
        const std::uint32_t run = byte(cursor + 1) | (byte(cursor + 2) << 8);
        if (run == 0)
        {
            return Fail(MapByteRasterStatus::PayloadMalformed,
                "the payload contains a zero-length run");
        }
        if (raster.values.size() + run > expected)
        {
            return Fail(MapByteRasterStatus::DimensionMismatch,
                "the payload describes more pixels than "
                    + std::to_string(raster.width) + "x"
                    + std::to_string(raster.height));
        }
        raster.values.insert(raster.values.end(), run, value);
    }
    if (raster.values.size() != expected)
    {
        return Fail(MapByteRasterStatus::DimensionMismatch,
            "the payload describes " + std::to_string(raster.values.size())
                + " pixels, expected " + std::to_string(expected));
    }
    return raster;
}

MapTexture LoadMapTexture(const presentation_contract::PresentationAsset& asset)
{
    MapTexture texture;
    const auto fail = [&texture](MapByteRasterStatus status, std::string message)
    {
        texture.status = status;
        texture.message = std::move(message);
        return texture;
    };

    if (asset.kind != "map_detail_texture" && asset.kind != "map_detail_alpha"
        && asset.kind != "map_colormap" && asset.kind != "map_colormap_close"
        && asset.kind != "map_colormap_water"
        && asset.kind != "map_ocean_texture" && asset.kind != "map_base_texture"
        && asset.kind != "map_sea_normal" && asset.kind != "map_shimmer_noise"
        && asset.kind != "map_overlay_tile" && asset.kind != "map_water_blur"
        && asset.kind != "map_grain_noise"
        && asset.kind != "map_political_relief"
        && asset.kind != "map_border_atlas"
        && asset.kind != "map_colormap_near"
        && asset.kind != "map_river_body_texture"
        && asset.kind != "map_river_movement_texture")
    {
        return fail(MapByteRasterStatus::AssetKindMismatch,
            "asset '" + asset.canonicalName + "' is a " + asset.kind);
    }
    const auto format = asset.properties.find("format");
    if (format == asset.properties.end() || format->second != "rgba8")
    {
        return fail(MapByteRasterStatus::PropertyInvalid,
            "the texture is not rgba8");
    }
    std::string message;
    if (!ReadUnsigned(asset, "width", texture.width, message)
        || !ReadUnsigned(asset, "height", texture.height, message))
    {
        return fail(MapByteRasterStatus::PropertyInvalid, message);
    }
    if (texture.width == 0 || texture.height == 0)
    {
        return fail(MapByteRasterStatus::PropertyInvalid,
            "the texture has no area");
    }
    const auto cells = asset.properties.find("cells_per_side");
    if (cells != asset.properties.end())
    {
        std::uint32_t value = 0;
        if (ReadUnsigned(asset, "cells_per_side", value, message))
        {
            texture.cellsPerSide = value;
        }
    }
    const auto cellsPerRow = asset.properties.find("cells_per_row");
    if (cellsPerRow != asset.properties.end())
    {
        std::uint32_t value = 0;
        if (ReadUnsigned(asset, "cells_per_row", value, message))
        {
            texture.cellsPerRow = value;
        }
    }
    const auto cellsPerColumn = asset.properties.find("cells_per_column");
    if (cellsPerColumn != asset.properties.end())
    {
        std::uint32_t value = 0;
        if (ReadUnsigned(asset, "cells_per_column", value, message))
        {
            texture.cellsPerColumn = value;
        }
    }
    // A tiled array (map_colormap_near): all four are always declared
    // together, so finding one is enough to look for the rest.
    const auto gridColumns = asset.properties.find("grid_columns");
    if (gridColumns != asset.properties.end())
    {
        std::uint32_t value = 0;
        if (ReadUnsigned(asset, "grid_columns", value, message))
        {
            texture.gridColumns = value;
        }
        if (ReadUnsigned(asset, "grid_rows", value, message))
        {
            texture.gridRows = value;
        }
        if (ReadUnsigned(asset, "native_width", value, message))
        {
            texture.nativeWidth = value;
        }
        if (ReadUnsigned(asset, "native_height", value, message))
        {
            texture.nativeHeight = value;
        }
    }
    const std::filesystem::path payload =
        std::filesystem::path(asset.source.physicalDirectory)
            / asset.assetPath;
    std::string bytes;
    {
        std::ifstream stream(payload, std::ios::binary);
        if (!stream)
        {
            return fail(MapByteRasterStatus::PayloadMissing,
                "payload " + payload.string() + " could not be opened");
        }
        bytes.assign(
            std::istreambuf_iterator<char>(stream),
            std::istreambuf_iterator<char>()
        );
    }
    const std::string digest = kernel::ComputeContentDigest(bytes);
    if (digest != asset.assetDigest)
    {
        return fail(MapByteRasterStatus::PayloadDigestMismatch,
            "payload digest " + digest + " does not match the declared "
                + asset.assetDigest);
    }
    const std::size_t layers = texture.gridColumns > 0 && texture.gridRows > 0
        ? static_cast<std::size_t>(texture.gridColumns) * texture.gridRows
        : 1u;
    const std::size_t expected =
        static_cast<std::size_t>(texture.width) * texture.height * 4u * layers;
    if (bytes.size() != expected)
    {
        return fail(MapByteRasterStatus::DimensionMismatch,
            "the payload is " + std::to_string(bytes.size())
                + " bytes, expected " + std::to_string(expected));
    }
    texture.rgba.assign(bytes.begin(), bytes.end());
    return texture;
}

}
