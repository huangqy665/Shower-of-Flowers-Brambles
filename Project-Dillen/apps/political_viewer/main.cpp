// apps/political_viewer/main.cpp
//
// The 1936 political world, on screen.
//
// It loads the committed map together with the country Packages the importer
// wrote, and colours every province by whoever owns it. Nothing here knows the
// word "HOI3": the ownership Relation, the country Entity type and the colours
// all come out of the country_palette Presentation asset, which is why the
// same viewer would show any political world a Package cared to declare.
//
// The map viewer next door shows the same geography coloured by corpus id and
// drives a mechanism. This one has no mechanism to drive -- a 1936 snapshot is
// state, not gameplay -- so it does not tick, and there is no panel.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>
#include <map>
#include <string>
#include <vector>

#include "map_byte_raster.hpp"
#include "map_boundary_groups.hpp"
#include "map_camera_controller.hpp"
#include "map_entity_index.hpp"
#include "map_index_raster.hpp"
#include "map_renderer.hpp"
#include "map_view.hpp"
#include "overlay.hpp"
#include "map_mode.hpp"
#include "client_state.hpp"
#include "presentation_view.hpp"
#include "province_centroids.hpp"
#include "standalone_session.hpp"
#include "text_atlas.hpp"

namespace fs = std::filesystem;

using namespace dillen;

namespace
{


constexpr std::int32_t kStatusHeight = 18;
constexpr std::int32_t kStatusWidth = 320;

// The viewer talking about the viewer. The Package owns the interface; where
// the cursor is and who owns it is this program's own readout, so it draws it
// rather than putting a debug line into somebody's content.
void AppendStatusLine(
    const presentation::TextAtlas& atlas,
    const std::string& text,
    std::int32_t y,
    std::vector<presentation::OverlayQuad>& quads
)
{
    if (!atlas.IsLoaded())
    {
        return;
    }
    const presentation::ControlRect box{8, y, kStatusWidth, kStatusHeight};
    for (const presentation::TextQuad& glyph : atlas.LayoutText(text, box))
    {
        presentation::OverlayQuad quad;
        quad.x = glyph.x;
        quad.y = glyph.y;
        quad.width = glyph.width;
        quad.height = glyph.height;
        quad.atlasX = glyph.atlasX;
        quad.atlasY = glyph.atlasY;
        quad.textured = true;
        quad.colour = 0xFF9CC8FFu;
        quads.push_back(quad);
    }
}

const presentation_contract::PresentationAsset* FindAsset(
    const std::vector<presentation_contract::PresentationAsset>& assets,
    const std::string& kind
)
{
    for (const presentation_contract::PresentationAsset& asset : assets)
    {
        if (asset.kind == kind)
        {
            return &asset;
        }
    }
    return nullptr;
}

}

int main(int argc, char** argv)
{
    // The world root, because the political world lives wherever the importer
    // was told to write it. Dillen-Game's own map Package carries the demo
    // production Definition, so a Ruleset of countries alone cannot load that
    // tree -- point this at a root produced with --with-map.
    const fs::path root = argc > 1 ? fs::path(argv[1]) : fs::path("Dillen-Game");

    // Six layers, and their file names have to differ.
    //
    // A layer's virtual paths are relative to its own root, so a map holding
    // packages/contracts.dpackage and a country Package holding
    // packages/contracts.dpackage occupy THE SAME virtual path: the
    // higher-priority layer wins and the loader reports the other as having no
    // Package Manifest -- true, and silent about why. virtualPrefix looks like
    // the answer and is not: the authoring file templates are anchored at the
    // layer root (rulesets/**/*.druleset), so a prefix stops them matching at
    // all. The emitter names its four files distinctly instead.
    host::StandaloneSessionConfig config;
    const auto mount = [&config, &root](
        const char* name,
        const char* relative,
        int priority)
    {
        host::StandaloneSourceLayerConfig layer;
        layer.name = name;
        layer.root = root / relative;
        layer.priority = priority;
        config.sources.push_back(std::move(layer));
    };
    mount("world_map_contracts", "map/contracts", 0);
    mount("country_contracts", "country/contracts", 10);
    mount("world_map_content", "map/world", 100);
    mount("country_content", "country/hoi3_1936", 110);
    mount("world_map_presentation", "presentation/map_world", 200);
    mount("country_presentation", "presentation/hoi3_1936", 210);
    config.rulesets.root = {
        kernel::StableRulesetId("dillen.hoi3.1936_world_root"),
        "dillen.hoi3.1936_world_root",
        1
    };
    config.rulesets.requireExplicitPackageRoles = true;

    host::StandaloneSession session;
    host::StandaloneSessionReport report;
    std::cout << "Loading the 1936 world...\n";
    if (!session.Start(config, report))
    {
        for (const std::string& diagnostic : report.diagnostics)
        {
            std::cerr << "  " << diagnostic << '\n';
        }
        std::cerr << "political viewer: " << root.string()
                  << " did not load. Produce it with\n"
                     "  dillen_hoi3_1936_import Dillen-Game <root> "
                     "--with-map\n";
        return 1;
    }

    const presentation_contract::PresentationAsset* rasterAsset =
        FindAsset(session.PresentationAssets(), "map_index_raster");
    const presentation_contract::PresentationAsset* idAsset =
        FindAsset(session.PresentationAssets(), "map_province_ids");
    const presentation_contract::PresentationAsset* modeAsset =
        FindAsset(session.PresentationAssets(), "map_mode_set");
    const presentation_contract::PresentationAsset* fontAsset =
        FindAsset(session.PresentationAssets(), "font");
    const presentation_contract::PresentationAsset* terrainAsset =
        FindAsset(session.PresentationAssets(), "map_terrain_raster");
    const presentation_contract::PresentationAsset* terrainRawAsset =
        FindAsset(session.PresentationAssets(), "map_terrain_raw");
    const presentation_contract::PresentationAsset* waterAsset =
        FindAsset(session.PresentationAssets(), "map_water_raster");
    const presentation_contract::PresentationAsset* landCoverageAsset =
        FindAsset(session.PresentationAssets(), "map_land_coverage_raster");
    const presentation_contract::PresentationAsset* riverWidthAsset =
        FindAsset(session.PresentationAssets(), "map_river_width_raster");
    const presentation_contract::PresentationAsset* detailAsset =
        FindAsset(session.PresentationAssets(), "map_detail_texture");
    const presentation_contract::PresentationAsset* detailAlphaAsset =
        FindAsset(session.PresentationAssets(), "map_detail_alpha");
    const presentation_contract::PresentationAsset* colormapAsset =
        FindAsset(session.PresentationAssets(), "map_colormap");
    const presentation_contract::PresentationAsset* colormapCloseAsset =
        FindAsset(session.PresentationAssets(), "map_colormap_close");
    const presentation_contract::PresentationAsset* colormapNearAsset =
        FindAsset(session.PresentationAssets(), "map_colormap_near");
    const presentation_contract::PresentationAsset* politicalReliefAsset =
        FindAsset(session.PresentationAssets(), "map_political_relief");
    const presentation_contract::PresentationAsset* colormapWaterAsset =
        FindAsset(session.PresentationAssets(), "map_colormap_water");
    const presentation_contract::PresentationAsset* oceanAsset =
        FindAsset(session.PresentationAssets(), "map_ocean_texture");
    const presentation_contract::PresentationAsset* waterBlurAsset =
        FindAsset(session.PresentationAssets(), "map_water_blur");
    const presentation_contract::PresentationAsset* baseAsset =
        FindAsset(session.PresentationAssets(), "map_base_texture");
    const presentation_contract::PresentationAsset* grainNoiseAsset =
        FindAsset(session.PresentationAssets(), "map_grain_noise");
    const presentation_contract::PresentationAsset* seaNormalAsset =
        FindAsset(session.PresentationAssets(), "map_sea_normal");
    const presentation_contract::PresentationAsset* shimmerNoiseAsset =
        FindAsset(session.PresentationAssets(), "map_shimmer_noise");
    const presentation_contract::PresentationAsset* overlayTileAsset =
        FindAsset(session.PresentationAssets(), "map_overlay_tile");
    const presentation_contract::PresentationAsset* borderAtlasAsset =
        FindAsset(session.PresentationAssets(), "map_border_atlas");
    const presentation_contract::PresentationAsset* regionGroupsAsset =
        FindAsset(session.PresentationAssets(), "map_boundary_groups");
    const presentation_contract::PresentationAsset* riverBodyAsset =
        FindAsset(session.PresentationAssets(), "map_river_body_texture");
    const presentation_contract::PresentationAsset* riverMovementAsset =
        FindAsset(session.PresentationAssets(), "map_river_movement_texture");
    if (rasterAsset == nullptr || idAsset == nullptr || modeAsset == nullptr)
    {
        std::cerr << "political viewer: the Presentation Packages are "
                     "incomplete (raster, id table and map mode set are all "
                     "required)\n";
        return 2;
    }

    const presentation::MapIndexRaster raster =
        presentation::LoadMapIndexRaster(*rasterAsset);
    if (!raster)
    {
        std::cerr << "political viewer: " << raster.message << '\n';
        return 3;
    }

    std::string message;

    presentation::PresentationView view;
    view.Advance(std::make_shared<const runtime::WorldQuerySnapshot>(
        session.Runtime().Query()
    ));

    presentation::MapEntityIndex entityIndex;
    if (entityIndex.Bind(session.Catalog(), *idAsset, message)
            != presentation::MapEntityIndexStatus::Ok
        || entityIndex.Resolve(view)
            != presentation::MapEntityIndexStatus::Ok)
    {
        std::cerr << "political viewer: the entity index failed: " << message
                  << '\n';
        return 4;
    }

    presentation::MapModeSet modes;
    if (modes.Bind(session.Catalog(), *modeAsset, message)
        != presentation::MapModeStatus::Ok)
    {
        std::cerr << "political viewer: the map modes failed to bind: "
                  << message << '\n';
        return 5;
    }
    std::size_t mode = 0;
    if (modes.Refresh(view, entityIndex, mode)
        != presentation::MapModeStatus::Ok)
    {
        std::cerr << "political viewer: map mode '" << modes.Mode(mode).id
                  << "' failed to resolve against the world\n";
        return 6;
    }

    presentation::TextAtlas atlas;
    if (fontAsset != nullptr)
    {
        atlas.Load(*fontAsset, message);
    }

    // Owner lookup, for the status line.
    //
    // The projection turns ownership into colours; naming the owner needs the
    // same walk one province at a time, so it is done on demand rather than
    // cached for 14187.
    const kernel::RelationTypeId ownership =
        kernel::StableRelationTypeId("dillen.country.owns_region");
    const kernel::ComponentTypeId identity =
        kernel::StableComponentTypeId("dillen.country.identity");
    const auto identitySlot =
        session.Catalog().ResolveComponentFieldSlot(identity, 1, "source_tag");

    const auto ownerOf = [&](std::uint32_t index) -> std::string
    {
        if (index == 0 || !identitySlot)
        {
            return "--";
        }
        const kernel::EntityId province = entityIndex.EntityFor(index);
        if (!province)
        {
            return "--";
        }
        const runtime::WorldQuerySnapshot& snapshot = view.World();
        const std::vector<kernel::RelationId>& owners =
            snapshot.Relations().Incoming(ownership, province);
        if (owners.empty())
        {
            return "unowned";
        }
        const world::RelationRecord* record =
            snapshot.Relations().Find(owners.front());
        if (record == nullptr)
        {
            return "--";
        }
        const kernel::MechanismValue* tag = snapshot.Components().FindField(
            record->source,
            identity,
            *identitySlot
        );
        if (tag == nullptr)
        {
            return "--";
        }
        const auto* text = std::get_if<std::string>(&tag->data);
        return text != nullptr ? *text : std::string("--");
    };

    presentation::gl::MapRendererOptions options;
    options.resizable = true;
    options.title = "Project Dillen -- the world in 1936";
    options.windowWidth = 1280;
    options.windowHeight = 720;
    options.visible = true;

    presentation::gl::MapRenderer renderer;
    if (renderer.Open(options, raster, message)
        != presentation::gl::MapRendererStatus::Ok)
    {
        std::cerr << "political viewer: could not open a window: " << message
                  << '\n';
        return 7;
    }
    if (atlas.IsLoaded())
    {
        renderer.SetFontAtlas(atlas.Bitmap(), atlas.Width(), atlas.Height());
    }
    renderer.SetEntityIndex(&entityIndex);

    // A higher-order boundary is derived from the first declared map-mode
    // path that traverses a Relation. The viewer does not name ownership or
    // countries: any ruleset can use the same path to partition map entities
    // into administrative groups. The layer therefore remains visible while
    // terrain is blended in with T, just as the underlying partition does.
    for (std::size_t at = 0; at < modes.Count(); ++at)
    {
        const kernel::CompiledAlgorithmReadPath& path =
            modes.Mode(at).query.entityPath;
        if (path.root != kernel::AlgorithmReadRoot::SubjectEntity
            || !path.traverseRelation)
        {
            continue;
        }
        std::vector<std::uint16_t> groups(
            static_cast<std::size_t>(raster.provinceCount) + 1u, 0u);
        std::map<kernel::EntityId, std::uint16_t> groupByEntity;
        std::uint16_t nextGroup = 1u;
        const runtime::WorldQuerySnapshot& snapshot = view.World();
        for (std::uint32_t index = 1u; index <= raster.provinceCount; ++index)
        {
            const kernel::EntityId subject = entityIndex.EntityFor(index);
            if (!subject)
            {
                continue;
            }
            const std::vector<kernel::RelationId>& links =
                path.direction == kernel::AlgorithmRelationDirection::Incoming
                ? snapshot.Relations().Incoming(path.relationType, subject)
                : snapshot.Relations().Outgoing(path.relationType, subject);
            if (links.empty())
            {
                continue;
            }
            const world::RelationRecord* relation =
                snapshot.Relations().Find(links.front());
            if (relation == nullptr)
            {
                continue;
            }
            const kernel::EntityId groupEntity =
                path.direction == kernel::AlgorithmRelationDirection::Incoming
                ? relation->source
                : relation->target;
            const auto inserted = groupByEntity.emplace(groupEntity, nextGroup);
            groups[index] = inserted.first->second;
            if (inserted.second && nextGroup != 0xFFFFu)
            {
                ++nextGroup;
            }
        }
        renderer.SetCountryBoundaryGroups(groups);
        break;
    }

    if (regionGroupsAsset != nullptr)
    {
        const presentation::MapBoundaryGroups regionGroups =
            presentation::LoadMapBoundaryGroups(*regionGroupsAsset);
        if (!regionGroups || regionGroups.provinceCount != raster.provinceCount)
        {
            std::cerr << "political viewer: the Region boundary groups did "
                         "not load: "
                      << (regionGroups
                            ? "province_count does not match the map raster"
                            : regionGroups.message)
                      << '\n';
        }
        else
        {
            renderer.SetRegionBoundaryGroups(
                regionGroups.groupsByProvinceIndex);
        }
    }

    renderer.SetMapLineStyle(
        presentation::gl::MapLineKind::ProvinceBoundary,
        0.012f, 0.015f, 0.018f, 0.88f, 0.75f);
    renderer.SetMapLineStyle(
        presentation::gl::MapLineKind::RegionBoundary,
        0.004f, 0.005f, 0.007f, 0.96f, 0.86f);
    renderer.SetMapLineStyle(
        presentation::gl::MapLineKind::CountryBoundary,
        0.75f, 0.04f, 0.03f, 1.0f, 1.0f);
    renderer.SetMapLineOutlineStyle(
        presentation::gl::MapLineKind::CountryBoundary,
        0.10f, 0.01f, 0.01f, 0.0f, 0.0f);

    if (borderAtlasAsset != nullptr)
    {
        const presentation::MapTexture borderAtlas =
            presentation::LoadMapTexture(*borderAtlasAsset);
        if (borderAtlas && borderAtlas.cellsPerRow > 3u
            && borderAtlas.cellsPerColumn > 0u)
        {
            renderer.SetMapLineTextureAtlas(
                borderAtlas.rgba,
                borderAtlas.width,
                borderAtlas.height,
                borderAtlas.cellsPerRow,
                borderAtlas.cellsPerColumn);
            renderer.SetMapLineTextureStyle(
                presentation::gl::MapLineKind::ProvinceBoundary,
                1u, 0u, 0.0f, 0.40f);
            renderer.SetMapLineTextureStyle(
                presentation::gl::MapLineKind::RegionBoundary,
                17u, 0u, 0.0f, 0.38f);
            renderer.SetMapLineTextureStyle(
                presentation::gl::MapLineKind::CountryBoundary,
                1u, 1u, 1.0f, 1.0f);
        }
        else
        {
            std::cerr << "political viewer: the border atlas did not load: "
                      << borderAtlas.message << '\n';
        }
    }

    if (riverBodyAsset != nullptr)
    {
        const presentation::MapTexture riverBody =
            presentation::LoadMapTexture(*riverBodyAsset);
        if (riverBody)
        {
            renderer.SetRiverTexture(
                riverBody.rgba, riverBody.width, riverBody.height);
        }
        else
        {
            std::cerr << "political viewer: the river body texture did not "
                         "load: " << riverBody.message << '\n';
        }
    }
    if (riverMovementAsset != nullptr)
    {
        const presentation::MapTexture riverMovement =
            presentation::LoadMapTexture(*riverMovementAsset);
        if (riverMovement)
        {
            renderer.SetRiverMovementTexture(
                riverMovement.rgba, riverMovement.width,
                riverMovement.height);
        }
        else
        {
            std::cerr << "political viewer: the river movement texture did "
                         "not load: " << riverMovement.message << '\n';
        }
    }
    // The terrain and inland-water layers, if the map Package carries them.
    // Water is drawn always; terrain starts hidden (mix 0), t cycles it in.
    if (terrainAsset != nullptr)
    {
        const presentation::MapByteRaster terrain =
            presentation::LoadMapByteRaster(*terrainAsset);
        if (terrain)
        {
            std::vector<std::uint32_t> colours;
            colours.reserve(terrain.categories.size());
            for (const presentation::MapTerrainCategory& category
                : terrain.categories)
            {
                colours.push_back(category.colour);
            }
            renderer.SetTerrainRaster(
                terrain.values, terrain.width, terrain.height, colours);
            for (std::uint32_t at = 0; at < terrain.categories.size(); ++at)
            {
                if (terrain.categories[at].isWater)
                {
                    renderer.SetTerrainWaterCategory(at);
                    break;
                }
            }
        }
        else
        {
            std::cerr << "political viewer: the terrain raster did not load: "
                      << terrain.message << '\n';
        }
    }
    if (terrainRawAsset != nullptr)
    {
        const presentation::MapByteRaster terrainRaw =
            presentation::LoadMapByteRaster(*terrainRawAsset);
        if (terrainRaw)
        {
            renderer.SetTerrainRaw(
                terrainRaw.values, terrainRaw.width, terrainRaw.height);
        }
        else
        {
            std::cerr
                << "political viewer: the raw terrain raster did not load: "
                << terrainRaw.message << '\n';
        }
    }
    if (detailAsset != nullptr)
    {
        const presentation::MapTexture detail =
            presentation::LoadMapTexture(*detailAsset);
        if (detail)
        {
            renderer.SetTerrainDetail(
                detail.rgba, detail.width, detail.height,
                detail.cellsPerSide);
        }
    }
    if (detailAlphaAsset != nullptr)
    {
        const presentation::MapTexture alpha =
            presentation::LoadMapTexture(*detailAlphaAsset);
        if (alpha)
        {
            renderer.SetTerrainAlpha(alpha.rgba, alpha.width, alpha.height);
        }
    }
    if (colormapAsset != nullptr)
    {
        const presentation::MapTexture colormap =
            presentation::LoadMapTexture(*colormapAsset);
        if (colormap)
        {
            renderer.SetTerrainColormap(
                colormap.rgba, colormap.width, colormap.height);
        }
    }
    if (colormapCloseAsset != nullptr)
    {
        const presentation::MapTexture colormapClose =
            presentation::LoadMapTexture(*colormapCloseAsset);
        if (colormapClose)
        {
            renderer.SetTerrainColormapClose(
                colormapClose.rgba, colormapClose.width,
                colormapClose.height);
        }
    }
    if (colormapNearAsset != nullptr)
    {
        const presentation::MapTexture colormapNear =
            presentation::LoadMapTexture(*colormapNearAsset);
        if (colormapNear)
        {
            renderer.SetTerrainColormapNear(
                colormapNear.rgba, colormapNear.width,
                colormapNear.gridColumns, colormapNear.gridRows,
                colormapNear.nativeWidth, colormapNear.nativeHeight);
        }
    }
    if (politicalReliefAsset != nullptr)
    {
        const presentation::MapTexture politicalRelief =
            presentation::LoadMapTexture(*politicalReliefAsset);
        if (politicalRelief)
        {
            renderer.SetPoliticalRelief(
                politicalRelief.rgba, politicalRelief.width,
                politicalRelief.height);
        }
    }
    if (colormapWaterAsset != nullptr)
    {
        const presentation::MapTexture colormapWater =
            presentation::LoadMapTexture(*colormapWaterAsset);
        if (colormapWater)
        {
            renderer.SetTerrainColormapWater(
                colormapWater.rgba, colormapWater.width,
                colormapWater.height);
        }
    }
    if (oceanAsset != nullptr)
    {
        const presentation::MapTexture ocean =
            presentation::LoadMapTexture(*oceanAsset);
        if (ocean)
        {
            renderer.SetOceanTexture(ocean.rgba, ocean.width, ocean.height);
        }
    }
    if (waterBlurAsset != nullptr)
    {
        const presentation::MapTexture waterBlur =
            presentation::LoadMapTexture(*waterBlurAsset);
        if (waterBlur)
        {
            renderer.SetWaterBlurTexture(
                waterBlur.rgba, waterBlur.width, waterBlur.height);
        }
    }
    if (baseAsset != nullptr)
    {
        const presentation::MapTexture base =
            presentation::LoadMapTexture(*baseAsset);
        if (base)
        {
            renderer.SetBaseTexture(base.rgba, base.width, base.height);
        }
    }
    if (grainNoiseAsset != nullptr)
    {
        const presentation::MapTexture grainNoise =
            presentation::LoadMapTexture(*grainNoiseAsset);
        if (grainNoise)
        {
            renderer.SetGrainNoiseTexture(
                grainNoise.rgba, grainNoise.width, grainNoise.height);
        }
    }
    if (seaNormalAsset != nullptr)
    {
        const presentation::MapTexture seaNormal =
            presentation::LoadMapTexture(*seaNormalAsset);
        if (seaNormal)
        {
            renderer.SetSeaNormalTexture(
                seaNormal.rgba, seaNormal.width, seaNormal.height);
        }
    }
    if (shimmerNoiseAsset != nullptr)
    {
        const presentation::MapTexture shimmerNoise =
            presentation::LoadMapTexture(*shimmerNoiseAsset);
        if (shimmerNoise)
        {
            renderer.SetShimmerNoiseTexture(
                shimmerNoise.rgba, shimmerNoise.width, shimmerNoise.height);
        }
    }
    if (overlayTileAsset != nullptr)
    {
        const presentation::MapTexture overlayTile =
            presentation::LoadMapTexture(*overlayTileAsset);
        if (overlayTile)
        {
            renderer.SetOverlayTileTexture(
                overlayTile.rgba, overlayTile.width, overlayTile.height);
        }
    }
    if (waterAsset != nullptr)
    {
        const presentation::MapByteRaster water =
            presentation::LoadMapByteRaster(*waterAsset);
        if (water)
        {
            renderer.SetWaterRaster(
                water.values, water.width, water.height);
        }
        else
        {
            std::cerr << "political viewer: the water raster did not load: "
                      << water.message << '\n';
        }
    }
    if (landCoverageAsset != nullptr)
    {
        const presentation::MapByteRaster coverage =
            presentation::LoadMapByteRaster(*landCoverageAsset);
        if (coverage)
        {
            renderer.SetLandCoverageRaster(
                coverage.values, coverage.width, coverage.height);
        }
        else
        {
            std::cerr << "political viewer: the land coverage raster did not "
                         "load: " << coverage.message << '\n';
        }
    }
    if (riverWidthAsset != nullptr)
    {
        const presentation::MapByteRaster riverWidth =
            presentation::LoadMapByteRaster(*riverWidthAsset);
        if (riverWidth)
        {
            renderer.SetRiverWidthRaster(
                riverWidth.values, riverWidth.width, riverWidth.height);
        }
        else
        {
            std::cerr << "political viewer: the river width raster did not "
                         "load: " << riverWidth.message << '\n';
        }
    }

    // The corpus is a latitude band and never reaches the poles; the renderer
    // fills that gap with a flat colour of its own. Content says what belongs
    // there -- open ocean -- so the cap is not a different blue from the sea
    // beside it. Silent when the asset does not name one: the renderer keeps
    // its default.
    if (modes.HasPolarColour())
    {
        const std::uint32_t polar = modes.PolarColour();
        renderer.SetPolarFill(
            static_cast<float>((polar >> 16) & 0xFFu) / 255.0f,
            static_cast<float>((polar >> 8) & 0xFFu) / 255.0f,
            static_cast<float>(polar & 0xFFu) / 255.0f
        );
    }

    // The projection's palette is indexed by dense raster index and is exactly
    // as long as the map has provinces; the renderer's texture is a square, so
    // the answer is copied into it rather than handed over directly.
    const auto uploadPalette = [&]()
    {
        std::vector<std::uint32_t> palette(renderer.PaletteSize(), 0u);
        const std::vector<std::uint32_t>& source = modes.Palette();
        const std::size_t count = std::min(palette.size(), source.size());
        std::copy(source.begin(), source.begin() + count, palette.begin());
        renderer.SetPalette(palette);
    };
    uploadPalette();

    presentation::ProvinceCentroids centroids;
    if (!centroids.Build(raster))
    {
        std::cerr << "political viewer: province centroids could not be built\n";
        return 8;
    }

    presentation::MapCameraController controller(
        presentation::MapProjection{raster.width, raster.height}
    );
    // Let the view come much closer to the surface than the default -- a
    // 1936 map is read at the scale of a few provinces as often as at the
    // scale of the world.
    controller.Limits().nearDistance = 0.02;
    {
        presentation::MapCamera start;
        start.lookAtU = 0.5;
        start.lookAtV = 0.5;
        start.distance = controller.Limits().farDistance;
        start.bend = 1.0;
        controller.Reset(start);
    }

    presentation::ClientState client;
    client.camera = controller.Camera();
    client.viewportWidth = options.windowWidth;
    client.viewportHeight = options.windowHeight;

    const presentation::MapProjection map{raster.width, raster.height};

    std::cout << "\n  " << modes.Count() << " map modes declared:";
    for (std::size_t at = 0; at < modes.Count(); ++at)
    {
        std::cout << "  " << (at + 1) << ") " << modes.Mode(at).label;
    }
    std::cout << "\n  " << modes.Palette().size() - 1 << " provinces, "
              << modes.Absent() << " with no value in this mode.\n";
    std::cout
        << "\n  F1 .. F" << modes.Count() << "   switch map mode\n"
        << "  t   terrain layer (off / half / full)   "
           "rivers and lakes are always drawn\n"
        << "  middle-drag turns the globe, the wheel moves in and out.\n"
        << "  Near the equator the wheel unrolls it into a plane.\n"
        << "  hover a province to read its owner        esc  quit\n\n";

    bool running = true;
    // The minimap's locator box marks a move in progress: it shows while the
    // camera is changing and for a short grace period after, then clears so a
    // settled map is just the map.
    presentation::MapCamera lastCamera = client.camera;
    double cameraStillFor = 0.0;
    auto lastFrame = std::chrono::steady_clock::now();
    int terrainStep = 0;
    while (running)
    {
        const auto thisFrame = std::chrono::steady_clock::now();
        const double frameSeconds =
            std::chrono::duration<double>(thisFrame - lastFrame).count();
        lastFrame = thisFrame;

        const presentation::gl::MapInput input = renderer.PollInput();
        running = !input.quit;

        if (input.cycleTerrain)
        {
            // off -> half -> full -> off
            terrainStep = (terrainStep + 1) % 3;
            renderer.SetTerrainMix(static_cast<float>(terrainStep) * 0.5f);
        }
        // A different mode is a different palette and nothing else. The
        // renderer is not told which mode this is, or that modes exist.
        if (input.modeSelect >= 0
            && static_cast<std::size_t>(input.modeSelect) < modes.Count()
            && static_cast<std::size_t>(input.modeSelect) != mode)
        {
            mode = static_cast<std::size_t>(input.modeSelect);
            if (modes.Refresh(view, entityIndex, mode)
                == presentation::MapModeStatus::Ok)
            {
                uploadPalette();
            }
        }

        if (input.bendPreset >= 0.0)
        {
            controller.SetBend(input.bendPreset);
        }
        if (input.bend != 0)
        {
            controller.NudgeBend(input.bend * 0.01);
        }
        if (input.dragX != 0 || input.dragY != 0)
        {
            controller.Drag(
                static_cast<double>(input.dragX),
                static_cast<double>(input.dragY)
            );
        }
        if (input.panX != 0 || input.panY != 0)
        {
            controller.Pan(input.panX * 0.004, input.panY * 0.004);
        }
        if (input.wheel != 0.0)
        {
            double anchorU = 0.0;
            double anchorV = 0.0;
            bool anchored = false;
            const std::uint16_t under = renderer.PickAt(
                static_cast<std::uint32_t>(std::max(input.mouseX, 0)),
                static_cast<std::uint32_t>(std::max(input.mouseY, 0))
            );
            if (under != 0)
            {
                anchored = centroids.Find(under, anchorU, anchorV);
            }
            controller.Zoom(input.wheel, anchored, anchorU, anchorV);
        }
        client.camera = controller.Camera();

        const presentation::MapCamera& now = client.camera;
        const bool cameraMoved =
            now.lookAtU != lastCamera.lookAtU
            || now.lookAtV != lastCamera.lookAtV
            || now.distance != lastCamera.distance
            || now.bend != lastCamera.bend;
        cameraStillFor = cameraMoved ? 0.0 : cameraStillFor + frameSeconds;
        lastCamera = now;
        // Full while moving, held for half a second after the view settles,
        // then eased to nothing over the next fifth of a second.
        constexpr double kLocatorHold = 0.5;
        constexpr double kLocatorFade = 0.2;
        const float locatorOpacity = cameraStillFor <= kLocatorHold
            ? 1.0f
            : (cameraStillFor >= kLocatorHold + kLocatorFade
                ? 0.0f
                : static_cast<float>(
                    1.0 - (cameraStillFor - kLocatorHold) / kLocatorFade));

        if (input.resized)
        {
            client.viewportWidth = input.viewportWidth;
            client.viewportHeight = input.viewportHeight;
            renderer.Resize(input.viewportWidth, input.viewportHeight);
        }

        // Asked for, not waited for: the answer arrives a frame later rather
        // than stalling the pipeline to move a highlight.
        renderer.RequestPick(
            static_cast<std::uint32_t>(std::max(input.mouseX, 0)),
            static_cast<std::uint32_t>(std::max(input.mouseY, 0))
        );
        const std::uint16_t hovered = renderer.LastPick();
        client.selected = entityIndex.EntityFor(hovered);

        renderer.Draw(map, client.camera);

        // A flat overview in the bottom-right corner, with a box on the
        // parallel and meridian the main camera is looking down. Sized off
        // the raster's own aspect so the whole world fits without stretch.
        {
            const std::int32_t insetW = std::min<std::int32_t>(
                std::max<std::int32_t>(
                    static_cast<std::int32_t>(client.viewportWidth) / 4,
                    200),
                440);
            const std::int32_t insetH = static_cast<std::int32_t>(
                static_cast<double>(insetW) * raster.height / raster.width);
            renderer.DrawInset(
                map,
                client.camera,
                static_cast<std::int32_t>(client.viewportWidth) - insetW - 14,
                static_cast<std::int32_t>(client.viewportHeight) - insetH - 14,
                insetW,
                insetH,
                locatorOpacity
            );
        }

        if (atlas.IsLoaded())
        {
            std::vector<presentation::OverlayQuad> quads;
            const std::int32_t top =
                static_cast<std::int32_t>(client.viewportHeight)
                    - kStatusHeight - 8;
            std::string line = modes.Mode(mode).label;
            line += "   province ";
            line += hovered != 0 ? std::to_string(hovered) : std::string("--");
            line += "   owner ";
            line += ownerOf(hovered);
            AppendStatusLine(atlas, line, top, quads);
            // TEMPORARY, for the current river alignment investigation --
            // the exact camera numbers the renderer's own river shift
            // (uMapCycle/uMapOffset) is computed from, so a screenshot
            // showing misaligned rivers also carries the state that
            // produced it instead of needing it described separately.
            {
                const double diagOffset = client.camera.lookAtU - 0.5;
                const double diagMapOffsetFrac =
                    diagOffset - std::floor(diagOffset);
                char diagBuffer[192];
                std::snprintf(diagBuffer, sizeof(diagBuffer),
                    "river-diag  lookAtU=%.4f lookAtV=%.4f "
                    "mapOffsetFrac=%.4f bend=%.4f distance=%.4f",
                    client.camera.lookAtU, client.camera.lookAtV,
                    diagMapOffsetFrac, client.camera.bend,
                    client.camera.distance);
                AppendStatusLine(
                    atlas, diagBuffer, top - kStatusHeight - 4, quads);
            }
            renderer.DrawOverlay(quads);
        }

        renderer.Present();
    }

    renderer.Close();
    return 0;
}
