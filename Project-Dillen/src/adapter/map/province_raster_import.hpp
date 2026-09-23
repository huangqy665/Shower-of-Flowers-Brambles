#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "terrain_definitions.hpp"

namespace dillen::adapter {

// Imports a province map held as a colour raster plus a colour/id table.
//
// This is the shape every grand-strategy province map ships in: one bitmap
// where each province is a flat colour region, and one table mapping those
// colours to identifiers. Nothing here understands HOI3, or any other game --
// there is no scenario, no country, no terrain semantics. It reads pixels and
// a CSV and produces indices and an adjacency graph, which is why it lives in
// the generic corpus-importer layer rather than the HOI3 compatibility tree.
//
// The adjacency graph is DERIVED, not read. A corpus adjacency file carries
// only the exceptions -- straits, canals, tunnels -- because the ordinary case
// is implied by two provinces sharing a border in the raster. Deriving it is
// the only way to get a complete neighbour graph, and it is a scan of the
// bitmap: for every pixel, compare against the neighbour to its right and the
// one below.

enum class ProvinceRasterImportStatus
{
    Ok,
    RasterMissing,
    RasterUnsupported,
    DefinitionsMissing,
    DefinitionsInvalid,
    ColourNotDefined,
    TooManyProvinces
};

struct ProvinceRasterImportOptions
{
    std::filesystem::path raster;
    std::filesystem::path definitions;
    // The corpus's terrain raster, if it has one.
    //
    // Optional, and the map is complete without it: leaving it out produces
    // the geography that has always been produced. Given, every province is
    // classified land or sea, which is the difference between a world that
    // has 3547 "unowned" regions and one that knows which of those are ocean.
    //
    // It is a path rather than a flag because whether a corpus HAS a terrain
    // raster, and which index in it means water, are facts about that corpus.
    std::filesystem::path terrain;
    // The palette index terrain uses for water. HOI3's is 254; a different
    // corpus is free to differ, and nothing here assumes otherwise.
    std::uint8_t terrainSeaIndex = 254;
    // The corpus's `terrain.txt`, if it has one. Given alongside `terrain`, it
    // turns the terrain raster's palette indices into named categories and a
    // per-pixel category raster; without it only the water/land split above is
    // produced. `is_water` in the file overrides `terrainSeaIndex`.
    std::filesystem::path terrainDefinitions;
    // The corpus's `rivers.bmp`, if it has one. An 8-bit raster like terrain:
    // HOI3's uses 254 for land and 255 for sea, every other index a river
    // pixel. Optional and independent of the terrain options -- but note that
    // the water raster below also picks up lakes from the terrain
    // classification, so it is produced even with no rivers.bmp.
    std::filesystem::path rivers;
    std::uint8_t riversLandIndex = 254;
    std::uint8_t riversSeaIndex = 255;
    std::uint8_t riversFirstNonChannelIndex = 250;
    std::uint8_t riversSourceIndex = 0;
    std::uint8_t riversMergeIndex = 1;
    // Runtime width bytes use 1/128 of a source-raster pixel. HOI3's
    // ordinary river indices are tenths of a pixel, as confirmed from its
    // generated D3D9 river vertices: index 6 is about 0.6 pixels wide,
    // index 9 about 0.9, and index 10 about 1.0.
    std::uint32_t riversWidthNumerator = 128;
    std::uint32_t riversWidthDenominator = 10;
    std::uint8_t riversSourceWidth = 40;
    // A world map's left and right edges meet. Off by default only because a
    // regional map's do not.
    bool wrapHorizontally = true;
    // Whether the image is stored with geographic NORTH at its bottom.
    //
    // This is not the BMP row order. BMP row order is a storage detail and is
    // decoded from the header; this is a statement about the image, and the
    // two are independent -- conflating them would silently mirror any corpus
    // whose convention differs.
    //
    // HOI3's own province bitmaps display with north at the bottom, so a
    // corpus taken straight from that game needs this on. The map shipped in
    // Dillen-Game has been turned the right way up already, so it does not.
    //
    // Which way round a given corpus is cannot be inferred -- both
    // orientations decode to a valid raster -- so it is stated rather than
    // guessed, and province_raster_import_probe checks the result against
    // named landmarks in either direction.
    //
    // It belongs here rather than in the renderer for the reason the whole
    // separation exists: the LOGICAL geographic space has to be right, and
    // the renderer is only allowed to bend it.
    bool northAtImageBottom = false;
};

// A raster colour that is not a province, with the pixels it covers.
//
// There are two different situations here and collapsing them loses the
// distinction that matters:
//
//   * UNASSIGNED -- the definition table lists the colour but leaves its id
//     empty. That is the corpus stating outright that the colour is not a
//     province. The reference corpus does this for 57 colours.
//   * UNKNOWN -- the colour is absent from the table entirely. Nothing claimed
//     it and nothing disclaimed it, so it is either an artefact (the reference
//     corpus has a handful of single-pixel ones, plus white) or a sign that
//     the raster and the table have drifted apart.
//
// Both become index 0 in the raster, because neither is a province. They are
// reported separately so a caller can hold the second to a much tighter bound
// than the first -- "the import succeeded" is not a useful check on its own.
struct NonProvinceColour
{
    std::uint32_t packed = 0;
    std::uint64_t pixels = 0;
};

struct ProvinceAdjacency
{
    // Dense indices, always first < second, and the vector is sorted and
    // deduplicated. Both properties are load-bearing: content generated from
    // this must be byte-identical across runs and platforms.
    std::uint32_t first = 0;
    std::uint32_t second = 0;
};

struct ProvinceRasterImport
{
    ProvinceRasterImportStatus status = ProvinceRasterImportStatus::Ok;
    std::string message;

    std::uint32_t width = 0;
    std::uint32_t height = 0;

    // Dense index 0 means "no province" -- it is the value the raster carries
    // where a colour has no id, and it is the value a renderer's id texture
    // reads outside the map. Real provinces occupy 1..Count().
    //
    // The dense index is what everything downstream uses: the id texture
    // stores it, the palette is indexed by it, and the Runtime Catalog maps
    // it to an EntityId. sourceIdByIndex is the one place the corpus
    // numbering survives.
    //
    // The reference corpus happens to be contiguous 1..14187, so index and
    // id coincide there. Nothing may rely on that: a corpus with retired
    // province ids is entirely ordinary, and the point of the dense index is
    // that the raster stays 16-bit and the palette gap-free regardless.
    std::vector<std::uint32_t> sourceIdByIndex;
    std::vector<std::uint16_t> indexRaster;

    // 1 where the province is water, 0 where it is land, indexed by the same
    // dense index as sourceIdByIndex. Empty when no terrain raster was given.
    //
    // Decided by majority of the province's own pixels. A coastal province is
    // whichever it mostly is, which is the only answer a single flag can give
    // and the one the corpus itself behaves as if it were giving: HOI3's own
    // sea zones are entirely water and its land provinces almost entirely
    // land, so the majority is not close except in a handful of cases.
    std::vector<std::uint8_t> seaByIndex;
    std::uint32_t seaProvinces = 0;
    std::uint32_t landProvinces = 0;
    std::vector<ProvinceAdjacency> adjacency;

    // Per-pixel terrain, width * height, top-down and in the same row order as
    // indexRaster. Each byte is a position in `terrainCategories`, or 0xFF for
    // a pixel whose terrain index no tile definition claimed (HOI3's off-map
    // frame, mostly). Empty unless BOTH `terrain` and `terrainDefinitions`
    // were given.
    std::vector<std::uint8_t> terrainByPixel;
    // The SAME pixels, but terrain.bmp's own raw byte, not collapsed through
    // terrain.txt's tile definitions to a `terrainCategories` position.
    // terrain.txt's fine-grained tile definitions (mountain1..8, field1..16,
    // ...) each pin one such byte to both a broad category (what
    // terrainByPixel carries) AND a texturesheet.tga atlas cell -- the
    // corpus's own real terrain shader
    // (map/source/fx/hoi3/terrain_2_0.fx,
    // GenerateTiles) indexes that atlas directly by this raw byte
    // (col = byte % 16, row = byte / 16), not by the broad category, so
    // ground-texture selection needs this array, kept apart from
    // terrainByPixel rather than replacing it: the broad category is still
    // what water/gameplay classification and the flat fallback colour read.
    // Same size and row order as terrainByPixel; empty under the same
    // condition.
    std::vector<std::uint8_t> terrainRawByPixel;
    std::vector<TerrainCategory> terrainCategories;
    // How many pixels fell to 0xFF -- a corpus whose terrain.txt and
    // terrain.bmp have drifted apart shows up here as a large number.
    std::uint64_t terrainUnclassifiedPixels = 0;

    // Per-pixel inland-water features, width * height, same row order.
    // Bit 0 is a river pixel from rivers.bmp; bit 1 is terrain-classified
    // inland water. Keeping the source roles separate is required by
    // Presentation: a river is a stroked channel while a lake is a filled
    // surface, and recovering that distinction from a boolean union is not
    // reliable at coasts or river mouths. Flow direction is still dropped.
    // riverWidthByPixel stores full channel width in 1/128 raster-pixel
    // units; source and merge pixels use the rules in the import options.
    // Empty unless `rivers` was given or terrain was classified.
    std::vector<std::uint8_t> waterByPixel;
    std::vector<std::uint8_t> riverWidthByPixel;
    std::uint64_t waterPixels = 0;

    // Both sorted by packed colour, so they are reproducible like everything
    // else.
    std::vector<NonProvinceColour> unassigned;
    std::vector<NonProvinceColour> unknown;

    std::uint64_t borderPixels = 0;

    std::uint32_t Count() const noexcept
    {
        return sourceIdByIndex.empty()
            ? 0
            : static_cast<std::uint32_t>(sourceIdByIndex.size() - 1);
    }

    explicit operator bool() const noexcept
    {
        return status == ProvinceRasterImportStatus::Ok;
    }
};

ProvinceRasterImport ImportProvinceRaster(
    const ProvinceRasterImportOptions& options
);

}
