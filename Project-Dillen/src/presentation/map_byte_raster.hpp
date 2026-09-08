#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "presentation_asset.hpp"

namespace dillen::presentation {

// Loads a one-byte-per-pixel map raster a Presentation Package declares --
// terrain category or river presence, the same shape and the same integrity
// story as the province index raster: a text declaration parsed like any
// source, plus a binary payload the file catalog never classifies, bound to
// the declaration only by asset_digest, verified here before it is decoded.
//
// The payload is run-length encoded as (value : uint8, count : uint16
// little-endian) over the flat raster, split at 65535.

enum class MapByteRasterStatus
{
    Ok,
    AssetKindMismatch,
    PropertyMissing,
    PropertyInvalid,
    PayloadMissing,
    PayloadDigestMismatch,
    PayloadMalformed,
    DimensionMismatch
};

// One entry of world_terrain's flattened `terrain_category_<n>` table.
struct MapTerrainCategory
{
    std::string name;
    // 0x00RRGGBB, as terrain.txt wrote it.
    std::uint32_t colour = 0;
    bool isWater = false;
};

struct MapByteRaster
{
    MapByteRasterStatus status = MapByteRasterStatus::Ok;
    std::string message;

    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // width * height, top-down, in the same row order as the index raster.
    std::vector<std::uint8_t> values;
    // Populated only for a map_terrain_raster; the byte at each pixel is a
    // position in this table, or 0xFF for an unclassified pixel.
    std::vector<MapTerrainCategory> categories;

    explicit operator bool() const noexcept
    {
        return status == MapByteRasterStatus::Ok;
    }
};

// `kind` must be "map_terrain_raster" or "map_water_raster". The category
// table is read only for the former.
MapByteRaster LoadMapByteRaster(const kernel::PresentationAsset& asset);

// A raw RGBA8 image payload -- the terrain detail sheet or its blend map.
// Same digest-before-decode story; no encoding to unpack, the payload is
// width * height * 4 bytes exactly.
struct MapTexture
{
    MapByteRasterStatus status = MapByteRasterStatus::Ok;
    std::string message;
    // For a plain texture, the whole image. For a tiled array
    // (map_colormap_near), ONE layer's dimensions -- every layer is this
    // same size, padding included; see gridColumns/gridRows.
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    // 0 unless the asset declares cells_per_side (the detail sheet does).
    std::uint32_t cellsPerSide = 0;
    // Optional rectangular atlas layout. Border style atlases use cells that
    // are not square, so cells_per_side would lose information.
    std::uint32_t cellsPerRow = 0;
    std::uint32_t cellsPerColumn = 0;
    // 0 unless the asset declares grid_columns/grid_rows (map_colormap_near
    // does) -- then rgba holds gridColumns * gridRows consecutive
    // width * height * 4 layers, row-major (layer = row * gridColumns +
    // column), and nativeWidth/nativeHeight are the TRUE pixel size of the
    // source the tiles were sliced from (needed to map a UV into a tile
    // without reaching into an edge tile's zero-padding -- see
    // PackTextureTiles in the emitter for why).
    std::uint32_t gridColumns = 0;
    std::uint32_t gridRows = 0;
    std::uint32_t nativeWidth = 0;
    std::uint32_t nativeHeight = 0;
    std::vector<std::uint8_t> rgba;

    explicit operator bool() const noexcept
    {
        return status == MapByteRasterStatus::Ok;
    }
};

// `kind` must be "map_detail_texture", "map_detail_alpha", "map_colormap",
// "map_colormap_close", "map_colormap_near" or "map_colormap_water" (plus
// the other map_* texture kinds the renderer declares -- see the .cpp).
MapTexture LoadMapTexture(const kernel::PresentationAsset& asset);

}
