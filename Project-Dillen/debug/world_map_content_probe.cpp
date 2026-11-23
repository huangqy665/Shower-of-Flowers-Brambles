#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

#include "province_content_emitter.hpp"
#include "province_raster_import.hpp"

// Demo 0.8 P1b -- the committed world is exactly what the corpus produces.
//
// Dillen-Game/map/world is generated content: 14187 region Entities and 41693
// border Relations, derived from the raster in Dillen-Game/map/source. It is
// committed rather than generated at load time, because the runtime must be
// able to open a world without an importer, a bitmap, or a CSV anywhere near
// it -- that is the whole point of generating Dillen Content instead of
// reading the corpus directly.
//
// Committed generated content has one failure mode that hand-written content
// does not: it can drift from the thing it was generated from, and nobody
// reads two megabytes of table to notice. So the check is not "does it load"
// but "is it byte-for-byte what the corpus produces today". A single differing
// byte means either the corpus changed, the importer changed, or someone
// edited generated content by hand, and all three need to be seen.
//
// Set DILLEN_REGENERATE_WORLD_MAP=1 to rewrite the committed tree instead of
// checking it. That is the only supported way to change it.

namespace
{
namespace fs = std::filesystem;
using namespace dillen;

const fs::path kGameRoot = "Dillen-Game";
const fs::path kMapSourceRoot = kGameRoot / "map/source";

const std::vector<std::string>& MapReferenceFxFiles()
{
    static const std::vector<std::string> files = {
        "terrain.fx",
        "terrain_1_1.fx",
        "terrain_2_0.fx",
        "borders.fx",
        "borders_1_1.fx",
        "borders_2_0.fx",
        "beach.fx",
        "river.fx",
        "water.fx",
        "waterdot4.fx",
        "water_include.h"
    };
    return files;
}

// std::getenv is deprecated by MSVC's secure CRT (C4996), and this suite is
// built warning-clean. _dupenv_s is the sanctioned replacement there; every
// other toolchain keeps std::getenv. Silencing it with _CRT_SECURE_NO_WARNINGS
// would turn the warning off for every file in the target, not this one line.
bool EnvironmentFlagIsSet(const char* name)
{
#if defined(_MSC_VER)
    char* value = nullptr;
    std::size_t length = 0;
    if (_dupenv_s(&value, &length, name) != 0 || value == nullptr)
    {
        return false;
    }
    const bool set = std::string(value) == "1";
    std::free(value);
    return set;
#else
    const char* const value = std::getenv(name);
    return value != nullptr && std::string(value) == "1";
#endif
}

bool ReadFile(const fs::path& path, std::string& output)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream)
    {
        return false;
    }
    output.assign(
        std::istreambuf_iterator<char>(stream),
        std::istreambuf_iterator<char>()
    );
    return true;
}

// Every file the emitter writes, in a fixed order.
const std::vector<std::string>& EmittedFiles()
{
    static const std::vector<std::string> files = {
        "map/contracts/capabilities/site_development.dcapability",
        "map/contracts/components/geography.dcomponent",
        "map/contracts/components/buildings.dcomponent",
        "map/contracts/components/base_values.dcomponent",
        "map/contracts/relations/schemas/borders.drelation",
        "map/contracts/packages/contracts.dpackage",
        "production/map_world/mechanisms/production_site.dmechanism",
        "production/map_world/algorithms/production.dalgorithm",
        "production/map_world/packages/mechanisms.dpackage",
        "map/world/entities/world.dentitytable",
        "map/world/definitions/site.ddefinition",
        "map/world/spawns/world.dspawntable",
        "map/world/relations/definitions/world.drelationtable",
        "map/world/rulesets/world.druleset",
        "map/world/packages/world.dpackage",
        "presentation/map_world/assets/world_raster.dasset",
        "presentation/map_world/assets/world_province_ids.dasset",
        "presentation/map_world/assets/world_terrain.dasset",
        "presentation/map_world/assets/world_terrain_raw.dasset",
        "presentation/map_world/assets/world_water.dasset",
        "presentation/map_world/assets/world_river_width.dasset",
        "presentation/map_world/assets/world_border_atlas.dasset",
        "presentation/map_world/assets/world_terrain_detail.dasset",
        "presentation/map_world/assets/world_terrain_alpha.dasset",
        "presentation/map_world/assets/world_colormap.dasset",
        "presentation/map_world/assets/world_colormap_close.dasset",
        "presentation/map_world/assets/world_colormap_near.dasset",
        "presentation/map_world/assets/world_colormap_water.dasset",
        "presentation/map_world/assets/world_river_body.dasset",
        "presentation/map_world/assets/world_river_movement.dasset",
        "presentation/map_world/assets/world_ocean.dasset",
        "presentation/map_world/assets/world_base.dasset",
        "presentation/map_world/assets/world_sea_normal.dasset",
        "presentation/map_world/assets/world_shimmer_noise.dasset",
        "presentation/map_world/assets/world_overlay_tile.dasset",
        "presentation/map_world/assets/world_water_blur.dasset",
        "presentation/map_world/assets/world_grain_noise.dasset",
        "presentation/map_world/assets/world_political_relief.dasset",
        "presentation/map_world/assets/ui_font.dasset",
        "presentation/map_world/assets/province_panel.dasset",
        "presentation/map_world/packages/presentation.dpackage",
        // The binary payloads. Not authoring sources and not in any Package
        // content digest -- integrity rides on asset_digest in the
        // declaration -- but they are generated, so they are compared too.
        "presentation/map_world/assets/rasters/world.dmapindex",
        "presentation/map_world/assets/rasters/world.dprovinceids",
        "presentation/map_world/assets/rasters/world_terrain.dmapbytes",
        "presentation/map_world/assets/rasters/world_terrain_raw.dmapbytes",
        "presentation/map_world/assets/rasters/world_water.dmapbytes",
        "presentation/map_world/assets/rasters/world_river_width.dmapbytes",
        "presentation/map_world/assets/rasters/world_border_atlas.dtexture",
        "presentation/map_world/assets/rasters/world_detail.dtexture",
        "presentation/map_world/assets/rasters/world_alpha.dtexture",
        "presentation/map_world/assets/rasters/world_colormap.dtexture",
        "presentation/map_world/assets/rasters/world_colormap_close.dtexture",
        "presentation/map_world/assets/rasters/world_colormap_near.dtexture",
        "presentation/map_world/assets/rasters/world_colormap_water.dtexture",
        "presentation/map_world/assets/rasters/world_river_body.dtexture",
        "presentation/map_world/assets/rasters/world_river_movement.dtexture",
        "presentation/map_world/assets/rasters/world_ocean.dtexture",
        "presentation/map_world/assets/rasters/world_base.dtexture",
        "presentation/map_world/assets/rasters/world_sea_normal.dtexture",
        "presentation/map_world/assets/rasters/world_shimmer_noise.dtexture",
        "presentation/map_world/assets/rasters/world_overlay_tile.dtexture",
        "presentation/map_world/assets/rasters/world_water_blur.dtexture",
        "presentation/map_world/assets/rasters/world_grain_noise.dtexture",
        "presentation/map_world/assets/rasters/world_political_relief.dtexture",
        "presentation/map_world/assets/fonts/ui.ttf"
    };
    return files;
}

}

int main(int argumentCount, char* arguments[])
{
    fs::path temporaryOutput;
    const bool rewriting = EnvironmentFlagIsSet("DILLEN_REGENERATE_WORLD_MAP");
    if (argumentCount != 1)
    {
        if (argumentCount != 3 || std::string(arguments[1]) != "--emit-temp" || std::string(arguments[2]).empty())
        {
            std::cerr << "usage: world_map_content_probe [--emit-temp <new-directory>]\n";
            return 1;
        }
        if (rewriting)
        {
            std::cerr << "world map content: --emit-temp cannot be combined with DILLEN_REGENERATE_WORLD_MAP=1\n";
            return 1;
        }
        std::error_code error;
        temporaryOutput = fs::absolute(arguments[2], error);
        if (!error)
        {
            temporaryOutput = fs::weakly_canonical(temporaryOutput, error);
        }
        if (error || fs::exists(temporaryOutput, error) || error)
        {
            std::cerr << "world map content: temporary output must be a new directory\n";
            return 1;
        }
    }
    for (const std::string& file : MapReferenceFxFiles())
    {
        const fs::path unified = kMapSourceRoot / "fx/hoi3" / file;
        const fs::path legacy = kGameRoot
            / "presentation/corpus/hoi3/gfx/FX" / file;
        if (!fs::is_regular_file(unified) || fs::exists(legacy))
        {
            std::cerr
                << "world map content: map FX source is not unified: "
                << file << '\n';
            return 1;
        }
    }

    adapter::ProvinceRasterImportOptions importOptions;
    importOptions.raster = kMapSourceRoot / "provinces.bmp";
    importOptions.definitions = kMapSourceRoot / "definition.csv";
    // The terrain raster, which is what decides land from sea. Without
    // it the world knows only that 3547 regions have no owner, and
    // cannot say which of those are ocean.
    importOptions.terrain = kMapSourceRoot / "terrain.bmp";
    // terrain.txt turns the terrain raster's indices into named categories,
    // and rivers.bmp is the river bitmap. Both feed extra Presentation
    // rasters; both are held here byte for byte like everything else.
    importOptions.terrainDefinitions = kMapSourceRoot / "terrain.txt";
    importOptions.rivers = kMapSourceRoot / "rivers.bmp";
    // The map in Dillen-Game is already north-up, so no corpus flip. The
    // option stays because HOI3's own bitmaps are not: a corpus imported
    // straight from that game needs it set, and which way round a given
    // corpus is cannot be inferred -- it has to be stated.
    // province_raster_import_probe is the gate either way.
    importOptions.northAtImageBottom = false;

    if (!fs::exists(importOptions.raster))
    {
        std::cerr << "world map content: the map corpus is missing\n";
        return 1;
    }
    const adapter::ProvinceRasterImport imported =
        adapter::ImportProvinceRaster(importOptions);
    if (!imported)
    {
        std::cerr << "world map content: import failed: " << imported.message
                  << '\n';
        return 2;
    }

    adapter::ProvinceContentOptions options;
    // The demo's gameplay, asked for by name. Leaving it out emits a plain
    // map -- regions, borders, a raster and an id table -- which is what
    // province_map_emitter_probe loads.
    adapter::DemoProductionSlice slice;
    // The font corpus is a Presentation Package now, so its payloads sit under
    // that Package's `assets/` -- see Dillen-Game/presentation/fonts. This
    // reads one of them as a plain file; the emitter copies it into the map
    // Package it is building.
    slice.fontPath = fs::path("Dillen-Game/presentation/fonts/assets")
        / "RobotoMono-Regular.ttf";
    options.slice = slice;
    options.terrainDetailSheet =
        kMapSourceRoot / "terrain" / "texturesheet.tga";
    options.borderAtlas = kMapSourceRoot / "terrain" / "borders.tga";
    options.borderAtlasCellsPerRow = 32u;
    options.borderAtlasCellsPerColumn = 4u;
    options.terrainAlphaMap = kMapSourceRoot / "terrain" / "terrainalpha.tga";
    options.terrainColormap =
        kMapSourceRoot / "terrain" / "colormap_no_shadow.dds";
    options.terrainColormapClose = kMapSourceRoot / "terrain" / "colormap.dds";
    options.terrainColormapWater =
        kMapSourceRoot / "terrain" / "colormap_water.dds";
    options.terrainOcean = kMapSourceRoot / "terrain" / "water.dds";
    options.terrainRiverBody = kMapSourceRoot / "terrain" / "river_body.tga";
    options.terrainRiverMovement =
        kMapSourceRoot / "terrain" / "river_movement.tga";
    options.terrainBase = kMapSourceRoot / "terrain" / "base.dds";
    options.terrainSeaNormal = kMapSourceRoot / "terrain" / "sea_normal.dds";
    options.terrainShimmerNoise = kMapSourceRoot / "terrain" / "noise-2d.dds";
    options.terrainOverlayTile =
        kMapSourceRoot / "terrain" / "map_overlay_tile.dds";
    options.terrainWaterBlur =
        kMapSourceRoot / "terrain" / "water_blur_20_pixels_tilable.dds";
    options.terrainGrainNoise = kMapSourceRoot / "terrain" / "test_noise.dds";
    options.terrainPoliticalRelief =
        kMapSourceRoot / "terrain" / "colormap_political.dds";
    options.root = !temporaryOutput.empty()
        ? temporaryOutput
        : rewriting
        ? kGameRoot
        : fs::temp_directory_path() / "dillen_world_map_check";
    for (const auto* relative : {"components/buildings.dcomponent", "components/base_values.dcomponent"})
    {
        adapter::ProvinceContractSource source;
        source.relativePath = relative;
        if (!ReadFile(kGameRoot / "map/contracts" / relative, source.bytes))
        {
            std::cerr << "world map content: missing authored contract " << relative << '\n';
            return 3;
        }
        options.additionalContracts.push_back(std::move(source));
    }
    const adapter::ProvinceContentReport emitted =
        adapter::EmitProvinceContent(imported, options);
    if (!emitted)
    {
        std::cerr << "world map content: emit failed: " << emitted.message
                  << '\n';
        return 3;
    }

    if (!temporaryOutput.empty())
    {
        std::cout << "World map content: EMITTED " << temporaryOutput << " ("
                  << emitted.entities << " entities, " << emitted.relations
                  << " relations, digest " << emitted.contentDigest << ")\n";
        return 0;
    }

    if (rewriting)
    {
        std::cout << "World map content: REGENERATED " << kGameRoot << " ("
                  << emitted.entities << " entities, " << emitted.relations
                  << " relations, digest " << emitted.contentDigest << ")\n";
        return 0;
    }

    int failures = 0;
    for (const std::string& relative : EmittedFiles())
    {
        std::string fresh;
        std::string committed;
        if (!ReadFile(options.root / relative, fresh))
        {
            std::cerr << "world map content: the emitter did not write "
                      << relative << '\n';
            ++failures;
            continue;
        }
        if (!ReadFile(kGameRoot / relative, committed))
        {
            std::cerr << "world map content: " << relative
                      << " is missing from " << kGameRoot
                      << " -- regenerate with "
                         "DILLEN_REGENERATE_WORLD_MAP=1\n";
            ++failures;
            continue;
        }
        if (fresh != committed)
        {
            // Byte counts first, because a line-ending difference gives a size
            // difference and nothing else, and that is the failure this file's
            // .gitattributes entry exists to prevent.
            std::cerr << "world map content: " << relative
                      << " differs from what the corpus produces (committed "
                      << committed.size() << " bytes, fresh " << fresh.size()
                      << ")\n";
            ++failures;
        }
    }

    std::error_code error;
    if (failures == 0) fs::remove_all(options.root, error);

    if (failures != 0)
    {
        std::cerr << "world map content: " << failures << " failure(s)\n";
        return 4;
    }
    std::cout << "World map content: passed (" << EmittedFiles().size()
              << " generated files match the corpus, " << emitted.entities
              << " entities, " << emitted.relations << " relations)\n";
    return 0;
}
