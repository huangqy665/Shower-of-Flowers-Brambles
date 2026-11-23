#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "province_raster_import.hpp"

namespace dillen::adapter {

// Writes an imported province map out as Dillen Content.
//
// The output is a Content Package: one Component Schema, one Relation Schema,
// one entity table and one relation table, plus a manifest and a ruleset. Four
// content files for a world of 14187 Entities and 41693 Relations -- which is
// the entire reason the table forms exist. One file per object would put 55880
// entries in the Source Lock and hash every one of them into the Ruleset
// Fingerprint.
//
// This is an offline step. The runtime never sees a raster, a CSV or this
// emitter; it sees Dillen Content like any other, and the Package's content
// digest seals it.

// The demo's own gameplay, kept apart from the map.
//
// WHY THIS IS A SEPARATE STRUCT AND AN OPTIONAL ONE
//
// What a province raster gives you is geography: regions, the borders between
// them, and the picture. That is general, it is what any map needs, and it is
// what this emitter can honestly claim to be an Adapter FOR.
//
// A production site on every region, an algorithm that multiplies its level by
// its corpus id, a Capability Contract called site_development and a panel
// with two buttons are none of those things. They are one demo's gameplay, and
// an emitter that always produced them would be a demo generator wearing the
// name of a map Adapter -- every future map would arrive with a production
// mechanic welded on, and the only way to find that out would be to read nine
// hundred lines.
//
// So the slice is optional and named for what it is. Leave it out and the
// output is a map: contracts, regions, borders, a raster and an id table, a
// Ruleset that loads them, and NOTHING ELSE -- no mechanism package, no
// spawns, no interface. province_map_emitter_probe loads exactly that and
// checks the world comes up with zero mechanism instances, which is the only
// way "the general half stands on its own" is a fact rather than a claim.
struct DemoProductionSlice
{
    std::string mechanismPackageName = "dillen.map.production";
    std::string mechanismName = "dillen.map.production_site";
    std::string mechanismDefinitionName = "dillen.map.site";
    std::string algorithmName = "dillen.map.production_algorithm";
    std::string spawnPrefix = "dillen.map.site_";
    // The role through which a site claims its region. Named once here and
    // declared to the Presentation Package, so a host never has to know it.
    std::string subjectRoleName = "province";
    std::string capabilityName = "dillen.map.site_development";
    std::string capabilityOperation = "adjust_level";
    std::string fontAssetName = "dillen.map.ui_font";
    // The UI font, copied into the Presentation Package with a digest of its
    // own. Optional even within the slice: leave it empty and the interface
    // has no captions rather than failing to emit.
    std::filesystem::path fontPath;
};

struct ProvinceContractSource
{
    std::string relativePath;
    std::string bytes;
};

struct ProvinceContentOptions
{
    // Root of a Dillen game tree. The emitter owns only map/contracts,
    // map/world, production/map_world and presentation/map_world beneath it;
    // regeneration never removes unrelated game Packages or source corpora.
    std::filesystem::path root;
    std::vector<ProvinceContractSource> additionalContracts;
    // Names are content decisions, so they are parameters rather than
    // constants baked into the emitter.
    std::string packageName = "dillen.map.world";
    std::string rulesetName = "dillen.map.world_root";
    std::string entityTypeName = "dillen.map.region";
    std::string namePrefix = "dillen.map.region_";
    std::string componentName = "dillen.map.geography";
    std::string relationName = "dillen.map.borders";
    std::string relationNamePrefix = "dillen.map.border_";
    std::string presentationPackageName = "dillen.map.world.presentation";
    std::string rasterAssetName = "dillen.map.world_raster";
    // Emitted only when the import carried the corresponding pixels -- a plain
    // corpus with no terrain.txt or rivers.bmp produces neither asset.
    std::string terrainAssetName = "dillen.map.world_terrain";
    // ProvinceRasterImport::terrainRawByPixel -- terrain.bmp's own raw byte,
    // not collapsed to a terrainCategories position. See that field's own
    // comment: the real terrain shader indexes texturesheet.tga's atlas by
    // this raw byte directly (col = byte % 16, row = byte / 16), not by the
    // broad category, so ground-texture selection needs it kept apart from
    // terrainAssetName's raster rather than folded into it.
    std::string terrainRawAssetName = "dillen.map.world_terrain_raw";
    std::string waterAssetName = "dillen.map.world_water";
    std::string riverWidthAssetName = "dillen.map.world_river_width";
    std::string landCoverageAssetName = "dillen.map.world_land_coverage";
    // Optional source-neutral coverage, one byte per imported map pixel.
    // Source-specific adapters may derive it from their own geometry caches;
    // this generic emitter only validates and serializes the result.
    std::vector<std::uint8_t> landCoverageByPixel;
    std::string borderAtlasAssetName = "dillen.map.world_border_atlas";
    // HOI3's authored 32x4 border direction/coverage atlas (borders.tga).
    // The original renderer combines it with generated classification data;
    // it does not draw a uniform hard-coded stroke. Dillen keeps its stable
    // smoothed geometry and applies this authored coverage across the stroke.
    // Empty -> the generic renderer keeps its uniform vector fallback.
    std::filesystem::path borderAtlas;
    std::uint32_t borderAtlasCellsPerRow = 32;
    std::uint32_t borderAtlasCellsPerColumn = 4;
    std::string detailAssetName = "dillen.map.world_terrain_detail";
    std::string terrainAlphaAssetName = "dillen.map.world_terrain_alpha";
    // The corpus's terrain detail sheet and blend map -- HOI3's
    // map/source/terrain/texturesheet.tga and terrainalpha.tga. The sheet's
    // own real terrain shader
    // (map/source/fx/hoi3/terrain_2_0.fx, GenerateTiles) reveals
    // its true layout: a 16x16 grid of 128x128 cells (2048x2048 native),
    // indexed directly by terrain.bmp's raw byte (col = byte % 16,
    // row = byte / 16), not by a downsampled/curated handful of cells --
    // `detailSheetSize` must stay a multiple of 16 for that math to land on
    // whole pixels. Left at the sheet's own native 2048 by default: 16 MB
    // for the correct, full-resolution atlas is a small price against the
    // alternative (blurring cells that are meant to look distinct). Both
    // empty -> neither asset.
    std::filesystem::path terrainDetailSheet;
    std::filesystem::path terrainAlphaMap;
    std::uint32_t detailSheetSize = 2048;
    std::uint32_t detailCellsPerSide = 16;
    std::string colormapAssetName = "dillen.map.world_colormap";
    // HOI3's own baked land colour -- map/source/terrain/colormap_no_shadow.dds
    // (BC2). It carries no water of its own; the runtime paints it on land
    // only and leaves the sea to the layers that already colour it. Empty ->
    // no asset.
    std::filesystem::path terrainColormap;
    std::string colormapCloseAssetName = "dillen.map.world_colormap_close";
    // map/source/terrain/colormap.dds -- the same baked land art as
    // terrainColormap, at exactly 3x its linear resolution (5613x2159 against
    // 1872x720; colormap_no_shadow.dds is this file's own downscale). HOI3
    // itself keeps both: the low-res one for the pulled-back view, this one
    // for up close, where the low-res one is not blurred by grain sitting on
    // top of it so much as it is simply out of resolution to give. Downscaled
    // here too (48 MB raw is not owed to a world map), but only to 2x
    // terrainColormap's size rather than folded down to match it -- the
    // whole point is that it still has more to show up close. Empty -> no
    // asset, and the runtime falls back to terrainColormap at every zoom.
    std::filesystem::path terrainColormapClose;
    std::string colormapNearAssetName = "dillen.map.world_colormap_near";
    // The SAME source as terrainColormapClose (not re-read from disk twice),
    // sliced into a grid of colormapNearTileSize square tiles at the
    // source's own native resolution -- no downscale at all, unlike
    // terrainColormapClose -- and packed as consecutive layers of one
    // texture array. Phase 3 of the LOD/material plan: the "near" tier the
    // user asked for is genuinely tiled/chunked rather than one more
    // (still finite) baked image, so it does not run into the same
    // magnify-a-fixed-number-of-pixels blur terrainColormapClose does at
    // the closest reachable camera distance. Edge tiles that run past the
    // source's real bounds are zero-padded in the packed buffer; the
    // shader that samples this array computes its UV from nativeWidth/
    // nativeHeight (below), so it can never actually reach into that
    // padding. Only built when terrainColormapClose is also set (its
    // decode is shared); leave colormapNearAssetName as-is and this still
    // emits nothing if terrainColormapClose is empty.
    std::uint32_t colormapNearTileSize = 1024;
    std::string colormapWaterAssetName = "dillen.map.world_colormap_water";
    // map/source/terrain/colormap_water.dds -- full raster resolution,
    // uncompressed. Downscaled the same way the sheet is; the runtime paints
    // it where the terrain raster says water, nowhere else. Empty -> no asset.
    std::filesystem::path terrainColormapWater;
    std::string oceanAssetName = "dillen.map.world_ocean";
    // map/source/terrain/water.dds -- a small seamless wave pattern, tiled
    // over open water the way the detail sheet tiles over land. Emitted at
    // its native size; it is already a single tile, not a sheet to downscale.
    std::filesystem::path terrainOcean;
    std::string riverBodyAssetName = "dillen.map.world_river_body";
    // map/source/terrain/river_body.tga -- confirmed against a live capture
    // of the real game's own river draw call (D3D9 shader ps_0x54D38122
    // 495EC49F, sampler "BaseTexture", CLAMP-addressed) to be the STATIC
    // half of the river brush: it does not scroll, and its alpha controls
    // coverage. The .tga is
    // used rather than river_body.dds so this reads through the same
    // uncompressed-TGA decoder as texturesheet.tga and terrainalpha.tga,
    // with no DXT-compression format to handle. Empty -> rivers fall back
    // to a flat-coloured line.
    std::filesystem::path terrainRiverBody;
    std::string riverMovementAssetName = "dillen.map.world_river_movement";
    // map/source/terrain/river_movement.tga -- the SAME live capture
    // identifies this as the shader's "AnimatedTexture" (WRAP-addressed,
    // scrolled along the generated geometry's length over time in the real
    // game's own vertex shader). Its ALPHA channel, not river_body's, is
    // what the real shader uses to decide how much of the water colour
    // shows through vs. river_body's own colour, and its RGB is added on
    // top as a bright flow highlight -- river_body alone is a shape/shading
    // layer, this is the one that actually reads as "flowing". Empty ->
    // rivers fall back to a flat-coloured line, same as terrainRiverBody
    // empty.
    std::filesystem::path terrainRiverMovement;
    std::string baseAssetName = "dillen.map.world_base";
    // map/source/terrain/base.dds -- a faint neutral grain with no category
    // of its own, tiled over the whole map (land and water both) as a
    // uniform material texture. Empty -> no asset.
    std::filesystem::path terrainBase;
    std::string seaNormalAssetName = "dillen.map.world_sea_normal";
    // map/source/terrain/sea_normal.dds -- a tangent-space normal map, tiled
    // over open water as a cheap stand-in for real specular lighting: the
    // renderer has no light or camera model, so a fixed direction is dotted
    // against this instead. Empty -> no asset.
    std::filesystem::path terrainSeaNormal;
    std::string shimmerNoiseAssetName = "dillen.map.world_shimmer_noise";
    // map/source/terrain/noise-2d.dds -- tiled at a different scale than the
    // normal map, so the glint it drives does not repeat in an obvious grid.
    // Empty -> no asset.
    std::filesystem::path terrainShimmerNoise;
    std::string overlayTileAssetName = "dillen.map.world_overlay_tile";
    // map/source/terrain/map_overlay_tile.dds -- a large, soft cloud-shadow
    // pattern with no category or mode of its own, tiled at a much coarser
    // scale than base.dds over the whole map as a second, bigger-grained
    // shading layer. Empty -> no asset.
    std::filesystem::path terrainOverlayTile;
    std::string waterBlurAssetName = "dillen.map.world_water_blur";
    // map/source/terrain/water_blur_20_pixels_tilable.dds -- a second,
    // softer ocean detail tile, coarser than water.dds, blended in at low
    // weight to break up the fine wave grain's own repeat at a zoomed-out
    // view. Empty -> no asset.
    std::filesystem::path terrainWaterBlur;
    std::string grainNoiseAssetName = "dillen.map.world_grain_noise";
    // map/source/terrain/test_noise.dds -- a clean black/white noise, folded
    // into base.dds's grain at a different tiling as a second octave, so its
    // own tiling does not read as a grid either. Empty -> no asset.
    std::filesystem::path terrainGrainNoise;
    std::string politicalReliefAssetName = "dillen.map.world_political_relief";
    // map/source/terrain/colormap_political.dds -- confirmed by a matching
    // crop against colormap.dds to be a desaturated, same-geometry relief
    // shading of the same baked art (mean abs channel diff ~67 on an
    // otherwise identical crop; colormap.dds itself is coloured, this one is
    // flat grey with the same ridges and shadows). Meant to shade the flat
    // political colour, not replace it -- see the renderer's
    // uPoliticalRelief comment for why it is blended in at a narrow, capped
    // range rather than a direct multiply. Downscaled to
    // colormap_no_shadow.dds's own 1872x720: this is a shading multiplier,
    // not something a viewer reads detail out of, so it does not need
    // colormap.dds's extra resolution. Empty -> no asset.
    std::filesystem::path terrainPoliticalRelief;

    // Absent for a plain map. See DemoProductionSlice.
    std::optional<DemoProductionSlice> slice;
};

enum class ProvinceContentStatus
{
    Ok,
    RootNotWritable,
    WriteFailed
};

struct ProvinceContentReport
{
    ProvinceContentStatus status = ProvinceContentStatus::Ok;
    std::string message;
    std::uint32_t entities = 0;
    std::uint32_t relations = 0;
    std::uint64_t bytes = 0;
    std::uint32_t files = 0;
    // The digest the emitted manifest carries. Recomputed from the files just
    // written, so a caller can compare it against a previous run and see
    // whether the corpus produced identical content.
    std::string contentDigest;
    // The presentation payload, verified on its own rather than through the
    // Package content digest -- 24 MB of binary is not an authoring source and
    // the file catalog never classifies it.
    std::string rasterDigest;
    std::uint64_t rasterBytes = 0;
    std::uint32_t rasterRuns = 0;
    // The terrain and river payloads, each verified on its own the same way
    // the index raster is. Zero when the import carried no such pixels.
    std::string terrainDigest;
    std::uint64_t terrainBytes = 0;
    std::uint32_t terrainRuns = 0;
    std::string terrainRawDigest;
    std::uint64_t terrainRawBytes = 0;
    std::uint32_t terrainRawRuns = 0;
    std::string waterDigest;
    std::uint64_t waterBytes = 0;
    std::uint32_t waterRuns = 0;
    std::string riverWidthDigest;
    std::uint64_t riverWidthBytes = 0;
    std::uint32_t riverWidthRuns = 0;
    std::string landCoverageDigest;
    std::uint64_t landCoverageBytes = 0;
    std::uint32_t landCoverageRuns = 0;
    std::string borderAtlasDigest;
    std::uint64_t borderAtlasBytes = 0;
    std::string detailDigest;
    std::uint64_t detailBytes = 0;
    std::string terrainAlphaDigest;
    std::uint64_t terrainAlphaBytes = 0;
    std::string colormapDigest;
    std::uint64_t colormapBytes = 0;
    std::string colormapCloseDigest;
    std::uint64_t colormapCloseBytes = 0;
    std::string colormapNearDigest;
    std::uint64_t colormapNearBytes = 0;
    std::string colormapWaterDigest;
    std::uint64_t colormapWaterBytes = 0;
    std::string oceanDigest;
    std::uint64_t oceanBytes = 0;
    std::string riverBodyDigest;
    std::uint64_t riverBodyBytes = 0;
    std::string riverMovementDigest;
    std::uint64_t riverMovementBytes = 0;
    std::string baseDigest;
    std::uint64_t baseBytes = 0;
    std::string seaNormalDigest;
    std::uint64_t seaNormalBytes = 0;
    std::string shimmerNoiseDigest;
    std::uint64_t shimmerNoiseBytes = 0;
    std::string overlayTileDigest;
    std::uint64_t overlayTileBytes = 0;
    std::string waterBlurDigest;
    std::uint64_t waterBlurBytes = 0;
    std::string grainNoiseDigest;
    std::uint64_t grainNoiseBytes = 0;
    std::string politicalReliefDigest;
    std::uint64_t politicalReliefBytes = 0;
    std::uint32_t spawns = 0;
    std::string fontDigest;
    std::uint64_t fontBytes = 0;
    // The raster's index -> source_id table, carried the same way and for the
    // same reason: it is not an authoring source and the digest is the only
    // thing binding the declaration to the bytes.
    std::string provinceIdDigest;
    std::uint64_t provinceIdBytes = 0;

    explicit operator bool() const noexcept
    {
        return status == ProvinceContentStatus::Ok;
    }
};

ProvinceContentReport EmitProvinceContent(
    const ProvinceRasterImport& imported,
    const ProvinceContentOptions& options
);

}
