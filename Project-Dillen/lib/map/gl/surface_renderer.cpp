#include "surface_renderer.hpp"

#include "surface_device.hpp"
#include "surface_overlays.hpp"
#include "map_snapshot.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace dillen::map_host {
namespace {

constexpr std::string_view terrain = "terrain_2_0.fx";
constexpr std::string_view waterMap = "map/terrain/colormap_water.dds";
constexpr std::string_view lookup0 = "@surface/lookup0";
constexpr std::string_view lookup1 = "@surface/lookup1";
constexpr std::string_view sea0 = "@surface/sea0";
constexpr std::string_view sea1 = "@surface/sea1";
constexpr std::string_view fog = "@surface/fog";
constexpr std::string_view borderLookup = "@surface/borders";

template<class Value>
std::span<const Value> Values(const SharedArray<Value>& array)
{
    return array ? std::span<const Value>(*array) : std::span<const Value>{};
}

template<class Value>
std::span<const Value> NativeBuffer(dillen_map_handle handle, std::uint32_t kind, int width, int height)
{
    dillen_map_buffer buffer{};
    buffer.struct_size = sizeof(buffer);
    if (!dillen_map_get_buffer(handle, kind, 0, &buffer))
        throw std::runtime_error(dillen_map_error(handle));
    const auto count = static_cast<std::size_t>(width) * height;
    if (!buffer.data || buffer.element_size != sizeof(Value) || buffer.element_count != count ||
        buffer.byte_count != count * sizeof(Value) || buffer.width != static_cast<std::uint32_t>(width) ||
        buffer.height != static_cast<std::uint32_t>(height))
        throw std::runtime_error("Graphics package and native map buffer dimensions differ");
    return {static_cast<const Value*>(buffer.data), count};
}

SurfaceBounds ReadBounds(Reader& reader)
{
    return {reader.Float(), reader.Float(), reader.Float(), reader.Float()};
}

struct Instances {
    std::vector<SliceInstance> items;
    BatchRange range;
};

struct TilePart {
    SurfaceBounds bounds{};
    Slice mesh{};
};

struct Tile {
    std::array<float, 4> placement, rectangle;
    TilePart land, beach, border;

    void Append(const SurfaceView& view, const TilePart& part, Instances& instances) const
    {
        if (!part.mesh.count)
            return;
        const auto copies = view.cull(part.bounds, placement[0]);
        SliceInstance instance{part.mesh, placement, rectangle, view.shift(placement[0])};
        for (std::size_t index = 0; index < copies.copy_shift.size(); ++index) {
            if (!(copies.mask & (1u << index)))
                continue;
            instance.tile[3] = copies.copy_shift[index];
            instances.items.push_back(instance);
        }
    }
};

struct TileGroup {
    std::vector<Tile> tiles;
    Instances land, beach;
};

struct Patch {
    float middle;
    SurfaceBounds bounds;
    Slice mesh;
};

struct CopiedBatches {
    std::array<std::array<Instances, 3>, 3> batches;
    bool empty = true;

    void Clear()
    {
        for (auto& nearest : batches)
            for (auto& copies : nearest)
                copies.items.clear();
        empty = true;
    }

    void Append(const SurfaceView& view, float middle, unsigned mask, Slice mesh)
    {
        if (!mesh.count || !mask)
            return;
        const auto nearest = 1 + std::lround(view.shift(middle) / view.dillen_map_parameters[0]);
        for (std::size_t index = 0; index < SurfaceCopies::copy_shift.size(); ++index)
            if (mask & (1u << index))
                batches[nearest][index].items.push_back({mesh});
        empty = false;
    }

    void Stage(Device& device)
    {
        for (auto& nearest : batches)
            for (auto& copies : nearest)
                copies.range = device.Stage(copies.items);
    }

    void Draw(Device& device, const SurfaceView& view, bool waterBorder = false) const
    {
        for (int nearest = 0; nearest < 3; ++nearest) {
            const float shift = static_cast<float>(nearest - 1) * view.dillen_map_parameters[0];
            bool bound = false;
            for (std::size_t index = 0; index < SurfaceCopies::copy_shift.size(); ++index) {
                const auto& instances = batches[nearest][index];
                if (instances.items.empty())
                    continue;
                if (!bound) {
                    if (waterBorder)
                        device.Set("WorldViewProjectionMatrix", view.world_view_projection(shift));
                    else
                        device.Set("WorldMatrix", surface_translation(shift, 0.f, 0.f));
                    bound = true;
                }
                device.Set("dillen_copy_shift", SurfaceCopies::copy_shift[index]);
                device.Batch(instances.range);
            }
        }
    }
};

struct PatchLayer {
    std::vector<Patch> patches;
    CopiedBatches visible;

    void Cull(const SurfaceView& view)
    {
        visible.Clear();
        for (const auto& patch : patches)
            visible.Append(view, patch.middle, view.cull(patch.bounds, patch.middle).mask, patch.mesh);
    }
};

struct TreeMaterial {
    std::string texture;
    CopiedBatches visible;
};

struct TreeTile {
    SurfaceBounds bounds;
    float middle;
    std::vector<std::pair<int, Slice>> meshes;
    bool visible = false;
    bool held = false;
};

}

struct SurfaceRenderer::State {
    Device device;
    SurfaceSettings settings;
    SurfaceLookups lookups;
    SurfaceView view{};
    std::unique_ptr<Overlays> overlays;
    std::string graphicalMode;
    std::string patternGroundMode;
    float patternScale = 1.f;
    SurfacePattern pattern;
    std::array<float, 4> polarColour{0.24f, 0.31f, 0.38f, 1.f};
    SliceInstance polar{};
    BatchRange polarRange{};
    std::size_t visibilityUploads{};
    int tileSize{};
    BorderTopology topology;
    bool worldSelected{}, begun{};
    std::map<std::uint32_t, TileGroup> tileGroups;
    std::vector<Patch> sea;
    Instances visibleSea, visibleBorders;
    PatchLayer rivers, mouths, surf, waterBorders;
    std::vector<TreeMaterial> treeMaterials;
    std::vector<TreeTile> treeTiles;
    std::vector<TreeTile*> treeSlots{16, nullptr};
    SharedArray<std::uint8_t> palette, stripes, visibility, appliedVariants;
    bool variantSurface = false;
    SharedArray<std::uint16_t> groups;
    std::uint64_t paletteRevision{}, groupRevision{}, viewRevision{};
    std::uint32_t selection{};
    int style = -1;
    double waterTime = 0.0;

    State(dillen_map_handle handle, const std::filesystem::path& package)
    {
        Reader reader(package);
        std::array<char, 8> signature{};
        reader.Read(signature.data(), signature.size());
        if (std::string_view(signature.data(), signature.size()) != "DILGL005")
            throw std::runtime_error("Unsupported map graphics package signature (rebuild project_dillen_graphics)");
        settings.width = reader.Int();
        settings.height = reader.Int();
        const auto sourceIds = reader.Array<std::uint32_t>(65535);
        const auto colour = reader.UInt();
        const auto digest = reader.String();
        if (!handle || settings.width <= 0 || settings.height <= 0 || sourceIds.size() < 2 ||
            digest.empty() || digest != dillen_map_digest(handle))
            throw std::runtime_error("Graphics package does not match the current map digest or dimensions");
        const auto sources = NativeBuffer<std::uint32_t>(handle, DILLEN_MAP_SOURCE_IDS,
                                                        static_cast<int>(sourceIds.size()), 1);
        if (!std::ranges::equal(sources, sourceIds))
            throw std::runtime_error("Graphics package and native dense province identities differ");
        for (int groups = reader.Count(128); groups; --groups)
        {
            const auto name = reader.String();
            const auto indices = reader.Array<std::uint32_t>(static_cast<int>(sourceIds.size()));
            const auto points = reader.Array<double>(static_cast<int>(indices.size() * 2));
            if (points.size() != indices.size() * 2 || name.find('\0') != std::string::npos)
                throw std::runtime_error("Malformed graphics icon anchor group");
            if (!dillen_map_set_icon_anchors(handle, name.c_str(), indices.data(), points.data(),
                    static_cast<std::uint32_t>(indices.size())))
                throw std::runtime_error(dillen_map_error(handle));
        }
        graphicalMode = dillen_map_graphical_mode(handle);
        if (colour != 0xffffffffu)
            polarColour = {static_cast<float>((colour >> 16) & 255) / 255.f,
                           static_cast<float>((colour >> 8) & 255) / 255.f,
                           static_cast<float>(colour & 255) / 255.f, 1.f};
        const auto raster = NativeBuffer<std::uint16_t>(handle, DILLEN_MAP_PROVINCE_INDICES,
                                                        settings.width, settings.height);
        device.Prepare(reader, settings.width, settings.height, raster);
        ReadSurface(reader, sourceIds.size());
        patternGroundMode = reader.String();
        patternScale = reader.Float();
        if (!std::isfinite(patternScale) || patternScale < 0.f || patternScale > 1.f)
            throw std::runtime_error("Invalid surface pattern scale");
        overlays = std::make_unique<Overlays>(reader);
        reader.End();
        device.Seal();
    }

    void ReadSurface(Reader& reader, std::size_t provinceCount)
    {
        if (reader.Int() != settings.width || reader.Int() != settings.height)
            throw std::runtime_error("Surface dimensions do not match graphics header");
        tileSize = reader.Int();
        const int treeSize = reader.Int();
        if (tileSize <= 0 || treeSize <= 0)
            throw std::runtime_error("Invalid surface tile size");
        settings.terrain_sheet_heights = reader.Array<float>();
        settings.border_heights = reader.Array<float>();
        settings.border_cutoff = reader.Float();
        static_assert(sizeof(BorderCorner) == 3 && sizeof(BorderJunction) == 32);
        topology.initial = reader.Array<BorderCorner>();
        topology.junctions = reader.Array<BorderJunction>(static_cast<int>(topology.initial.size()));
        if (static_cast<std::size_t>(reader.Count(65535)) != provinceCount)
            throw std::runtime_error("Surface province count does not match graphics header");
        topology.provinces.resize(provinceCount);
        for (auto& province : topology.provinces) {
            province.edges = reader.Array<std::int32_t>();
            province.corners = reader.Array<std::uint32_t>();
        }
        topology.validate();
        treeMaterials.resize(reader.Count());
        for (auto& material : treeMaterials) {
            reader.String();
            material.texture = reader.String();
            reader.Float();
        }
        ReadTiles(reader);
        ReadPatches(reader, sea);
        ReadPatches(reader, waterBorders.patches);
        ReadPatches(reader, rivers.patches, &mouths.patches);
        ReadPatches(reader, surf.patches);
        ReadTrees(reader, treeSize);
        const int markCount = reader.Count();
        for (int index = 0; index < markCount; ++index) {
            reader.Int();
            reader.Int();
            device.Mesh(reader);
        }
        constexpr int texels = SurfaceLookups::raster_size * SurfaceLookups::raster_size;
        auto seaSamples = reader.Array<std::uint16_t>(texels);
        auto fogSamples = reader.Array<std::uint16_t>(texels * 4);
        lookups.prepare_samples(settings.width, settings.height, provinceCount,
                                std::move(seaSamples), std::move(fogSamples));
        polar.mesh = device.Mesh(reader);
    }

    void ReadTiles(Reader& reader)
    {
        const int count = reader.Count();
        for (int index = 0; index < count; ++index) {
            const auto texture = device.Tile(reader.Int());
            const float middleX = static_cast<float>(reader.Int());
            const float middleY = static_cast<float>(reader.Int());
            Tile tile{};
            tile.placement = {middleX, middleY, static_cast<float>(texture.layer), 0.f};
            tile.rectangle = {static_cast<float>(reader.Int()) - 2.f, static_cast<float>(reader.Int()) - 2.f,
                              static_cast<float>(reader.Int()) + 4.f, static_cast<float>(reader.Int()) + 4.f};
            tile.land.bounds = ReadBounds(reader).translated(middleX, middleY);
            tile.beach.bounds = ReadBounds(reader).translated(middleX, middleY);
            tile.border.bounds = ReadBounds(reader).translated(middleX, middleY);
            tile.land.mesh = device.Mesh(reader);
            if (reader.Bool())
                tile.beach.mesh = device.Mesh(reader);
            if (reader.Bool())
                tile.border.mesh = device.Mesh(reader);
            tileGroups[texture.array].tiles.push_back(tile);
        }
    }

    void ReadPatches(Reader& reader, std::vector<Patch>& patches, std::vector<Patch>* exits = nullptr)
    {
        const int count = reader.Count();
        patches.reserve(count);
        for (int index = 0; index < count; ++index) {
            const int tile = reader.Int();
            auto& target = exits && tile < 0 ? *exits : patches;
            target.push_back({static_cast<float>(reader.Int()), ReadBounds(reader), device.Mesh(reader)});
        }
    }

    void ReadTrees(Reader& reader, int treeSize)
    {
        const auto columns = static_cast<std::size_t>(settings.width / treeSize) + 1;
        const float size = static_cast<float>(treeSize);
        const int count = reader.Count();
        for (int index = 0; index < count; ++index) {
            const int batches = reader.Count();
            if (!batches)
                continue;
            const float left = static_cast<float>(index % columns) * size;
            const float bottom = static_cast<float>(index / columns) * size;
            auto& tile = treeTiles.emplace_back();
            tile.bounds = {left, bottom, left + size, bottom + size};
            tile.middle = left + static_cast<float>(treeSize / 2);
            tile.meshes.reserve(batches);
            for (int batch = 0; batch < batches; ++batch) {
                const int type = reader.Int();
                if (type < 0 || static_cast<std::size_t>(type) >= treeMaterials.size())
                    throw std::runtime_error("Invalid tree material index");
                const auto cells = reader.Array<std::int32_t>();
                const auto mesh = device.Mesh(reader);
                device.RegisterVariants(mesh, cells, topology.provinces.size());
                tile.meshes.emplace_back(type, mesh);
            }
        }
    }

    void UpdateLookups(const RenderSnapshot& frame, int nextStyle)
    {
        const bool active = frame.state.begun != 0;
        const auto nextPattern = SurfacePattern::resolve(frame.mode, patternGroundMode,
            !Values(frame.stripes).empty(), active, patternScale);
        const bool paletteChanged = style < 0 || paletteRevision != frame.palette_revision ||
            palette != frame.palette || stripes != frame.stripes || pattern != nextPattern;
        const bool visionChanged = style < 0 || visibility != frame.visibility;
        if (visionChanged) {
            lookups.set_fog(Values(frame.visibility));
            device.Update(fog, SurfaceLookups::raster_size, SurfaceLookups::raster_size, lookups.fog);
            visibility = frame.visibility;
        }
        if (paletteChanged || style != nextStyle ||
            (visionChanged && (nextStyle == 0 || nextPattern.obscured != 1.f))) {
            lookups.set_colours(Values(frame.palette), Values(frame.stripes), Values(frame.visibility),
                                nextStyle, frame.state.selected_dense, paletteChanged, nextPattern);
            if (paletteChanged) {
                constexpr int raster = SurfaceLookups::raster_size;
                device.Update(sea0, raster, raster, lookups.sea0);
                device.Update(sea1, raster, raster, lookups.sea1);
                palette = frame.palette;
                stripes = frame.stripes;
                pattern = nextPattern;
                paletteRevision = frame.palette_revision;
            }
            selection = frame.state.selected_dense;
            constexpr int size = SurfaceLookups::lookup_size;
            device.Update(lookup0, size, size, lookups.lookup0);
            device.Update(lookup1, size, size, lookups.lookup1);
        } else if (selection != frame.state.selected_dense) {
            lookups.select_dense(frame.state.selected_dense);
            for (auto dense : {selection, frame.state.selected_dense}) {
                device.UpdatePixel(lookup0, dense, lookups.lookup0);
                device.UpdatePixel(lookup1, dense, lookups.lookup1);
            }
            selection = frame.state.selected_dense;
        }
        const bool selectedWorld = frame.state.world_selected != 0;
        const bool resetBorders = style < 0 || worldSelected != selectedWorld || begun != active;
        if (resetBorders || groups != frame.groups || groupRevision != frame.group_revision) {
            lookups.set_borders(topology, Values(frame.groups), resetBorders || !active);
            constexpr int size = SurfaceLookups::border_size;
            device.Update(borderLookup, size, size, lookups.borders);
            groups = frame.groups;
            groupRevision = frame.group_revision;
            worldSelected = selectedWorld;
            begun = active;
        }
        style = nextStyle;
    }

    void CullTrees()
    {
        for (auto& material : treeMaterials)
            material.visible.Clear();
        if (!view.trees_shown)
            return;
        for (auto& tile : treeTiles) {
            const auto& area = tile.bounds;
            tile.visible = area.left < view.dillen_map_parameters[0] && area.bottom < view.dillen_map_parameters[1] &&
                           view.sees_tile(area.left, area.bottom, area.right - area.left);
            tile.held = false;
        }
        for (auto& slot : treeSlots) {
            if (slot && slot->visible)
                slot->held = true;
            else
                slot = nullptr;
        }
        std::size_t freeSlot = 0;
        for (auto& tile : treeTiles) {
            if (!tile.visible || tile.held)
                continue;
            while (freeSlot < treeSlots.size() && treeSlots[freeSlot])
                ++freeSlot;
            if (freeSlot == treeSlots.size())
                treeSlots.push_back(&tile);
            else
                treeSlots[freeSlot] = &tile;
            ++freeSlot;
        }
        for (const auto* tile : treeSlots) {
            if (!tile)
                continue;
            const auto mask = view.cull(tile->bounds, tile->middle).mask;
            for (const auto& [type, mesh] : tile->meshes)
                treeMaterials[type].visible.Append(view, tile->middle, mask, mesh);
        }
    }

    void Cull()
    {
        device.BeginVisibility();
        polarRange = device.Stage(std::span<const SliceInstance>(&polar, 1));
        visibleBorders.items.clear();
        for (auto& entry : tileGroups) {
            auto& group = entry.second;
            group.land.items.clear();
            group.beach.items.clear();
            for (const auto& tile : group.tiles) {
                tile.Append(view, tile.land, group.land);
                tile.Append(view, tile.beach, group.beach);
                if (view.borders_shown)
                    tile.Append(view, tile.border, visibleBorders);
            }
            group.land.range = device.Stage(group.land.items);
            group.beach.range = device.Stage(group.beach.items);
        }
        visibleBorders.range = device.Stage(visibleBorders.items);
        visibleSea.items.clear();
        for (const auto& patch : sea)
            if (patch.mesh.count && view.cull(patch.bounds, 0.f, true).mask)
                visibleSea.items.push_back({patch.mesh});
        visibleSea.range = device.Stage(visibleSea.items);
        rivers.Cull(view);
        mouths.Cull(view);
        surf.Cull(view);
        waterBorders.Cull(view);
        CullTrees();
        rivers.visible.Stage(device);
        mouths.visible.Stage(device);
        surf.visible.Stage(device);
        waterBorders.visible.Stage(device);
        for (auto& material : treeMaterials) material.visible.Stage(device);
        device.UploadVisibility();
        ++visibilityUploads;
    }

    void MapDimensions(std::string_view texture)
    {
        const auto [width, height] = device.Dimensions(texture);
        device.Set("ColorMapWidth", static_cast<float>(width));
        device.Set("ColorMapHeight", static_cast<float>(height));
        device.Set("ColorMapTextureWidth", static_cast<float>(width));
        device.Set("ColorMapTextureHeight", static_cast<float>(height));
        device.Set("MapWidth", static_cast<float>(settings.width));
        device.Set("MapHeight", static_cast<float>(settings.height));
    }

    void DrawTerrain(bool beach)
    {
        static constexpr std::array<std::string_view, 4> landTechniques{
            "TerrainShader_Graphical", "TerrainShader_Graphical", "TerrainShader_General", "TerrainShader_General_Low"
        };
        static constexpr std::array<std::string_view, 4> beachTechniques{
            "BeachShader_Graphical", "BeachShader_Graphical", "BeachShader_General", "BeachShader_General_Low"
        };
        device.Use(terrain, beach ? beachTechniques[view.way] : landTechniques[view.way]);
        MapDimensions("map/terrain/colormap.dds");
        device.Set("BorderWidth", static_cast<float>(tileSize));
        device.Set("BorderHeight", static_cast<float>(tileSize));
        device.Texture("tex0", "map/terrain/base.dds");
        device.Texture("tex2", lookup0);
        device.Texture("tex3", lookup1);
        device.Texture("tex4", (style == 0 || variantSurface) ? "map/terrain/colormap.dds" : "map/terrain/colormap_political.dds");
        device.Texture("tex5", view.level ? "map/terrain/map_overlay_tile.dds" : "map/terrain/noise_test2.dds");
        device.Texture("tex6", view.level ? "map/terrain/texturesheet2.tga" : "map/terrain/texturesheet.tga");
        device.Texture("tex7", "map/terrain/stripes.dds");
        for (const auto& [texture, group] : tileGroups) {
            const auto& instances = beach ? group.beach : group.land;
            if (!instances.items.empty()) {
                device.BindTile(texture);
                device.Batch(instances.range);
            }
        }
    }

    void DrawRivers()
    {
        if (rivers.visible.empty && mouths.visible.empty)
            return;
        device.Use("river.fx", "RiverShader");
        MapDimensions(waterMap);
        device.Set("AbsoluteWorldMatrix", surface_translation(0.f, 0.f, 0.f));
        device.Texture("tex1", "map/terrain/river_movement.tga");
        device.Texture("tex3", waterMap);
        if (!rivers.visible.empty) {
            device.Texture("tex0", "map/terrain/river_body.tga");
            rivers.visible.Draw(device, view);
        }
        if (!mouths.visible.empty) {
            device.Texture("tex0", "map/terrain/river_exit.dds");
            mouths.visible.Draw(device, view);
        }
    }

    void DrawBorders()
    {
        if (visibleBorders.items.empty())
            return;
        device.Use(terrain, "TerrainShader_Border");
        const auto picture = view.border_picture == 0 ? "map/terrain/borders.tga" :
            "map/terrain/borders" + std::to_string(view.border_picture + 1) + ".tga";
        device.Texture("tex2", picture);
        device.Texture("tex4", borderLookup);
        device.Batch(visibleBorders.range);
    }

    void DrawSea()
    {
        if (visibleSea.items.empty())
            return;
        device.Use("water.fx", view.level ? "WaterFar" : "WaterNear");
        const auto dimensions = device.Dimensions(waterMap);
        const float width = static_cast<float>(dimensions.first);
        const float height = static_cast<float>(dimensions.second);
        device.Set("MinMaxUV", std::array{0.5f / width, 0.5f / height, (width - 0.5f) / width, (height - 0.5f) / height});
        device.Set("CameraPosition", view.sea_camera_position);
        device.Set("ViewProjectionMatrix", view.sea_view_projection);
        device.Set("Time", -static_cast<float>(waterTime));
        device.Texture("ColorTex", waterMap);
        device.Texture("OverlayTex", "map/terrain/map_overlay_tile.dds");
        device.Texture("NormalTex", "map/terrain/sea_normal.dds");
        device.Texture("FOWTex", fog);
        device.Texture("color0", sea0);
        device.Texture("color1", sea1);
        device.Texture("stripes", "map/terrain/stripes.dds");
        device.Batch(visibleSea.range);
    }

    void DrawSurf()
    {
        if (surf.visible.empty)
            return;
        device.Use("beach.fx", view.level ? "BeachShaderColor" : "BeachShader");
        device.Set("vWaterHeight", 0.31f);
        device.Texture("tex0", "map/terrain/shore.tga");
        device.Texture("tex1", view.level ? "map/terrain/shore_alpha_outline.tga" : "map/terrain/shore_alpha.tga");
        device.Texture("tex2", "map/terrain/shore_alpha.tga");
        surf.visible.Draw(device, view);
    }

    void DrawWaterBorders()
    {
        if (waterBorders.visible.empty)
            return;
        device.Use("borders_2_0.fx", "WaterBorderShader");
        device.Texture("tex1", "map/terrain/water_borders.dds");
        device.Texture("tex3", "map/terrain/water_diag_borders.dds");
        waterBorders.visible.Draw(device, view, true);
    }

    void DrawTrees()
    {
        if (!view.trees_shown || treeMaterials.empty())
            return;
        device.Use(terrain, "TreeShader");
        device.Set("vAlpha", 1.f);
        device.Set("BorderWidth", static_cast<float>(tileSize));
        device.Set("BorderHeight", static_cast<float>(tileSize));
        device.Set("AbsoluteWorldMatrix", surface_translation(0.f, 0.f, 0.f));
        for (const auto& material : treeMaterials) {
            if (material.visible.empty)
                continue;
            device.Texture("tex0", material.texture);
            material.visible.Draw(device, view);
        }
    }

    void Draw(const RenderSnapshot& frame, float delta)
    {
        if (frame.width <= 0 || frame.height <= 0)
            return;
        waterTime = std::fmod(waterTime + delta, 100.0);
        const int nextStyle = surface_style(frame.mode, graphicalMode);
        const bool variants = frame.treeVariants && !frame.treeVariants->empty();
        if (style != nextStyle || variants != variantSurface || !frame.view_revision || viewRevision != frame.view_revision) {
            variantSurface = variants;
            view = make_surface_view(settings, frame.camera, frame.width, frame.height, variants ? 0 : nextStyle);
            Cull();
            viewRevision = frame.view_revision;
        }
        if (view.trees_shown && appliedVariants != frame.treeVariants) {
            device.ApplyVariants(Values(appliedVariants), Values(frame.treeVariants));
            appliedVariants = frame.treeVariants;
        }
        UpdateLookups(frame, nextStyle);
        device.Begin(view, static_cast<float>(waterTime), frame.width, frame.height);
        if (view.polar_visible && polar.mesh.count) {
            device.Use("dillen", "Polar");
            device.Set("dillen_polar_colour", polarColour);
            device.Batch(polarRange);
        }
        DrawTerrain(false);
        DrawTerrain(true);
        DrawRivers();
        DrawBorders();
        DrawSea();
        DrawSurf();
        DrawWaterBorders();
        DrawTrees();
        overlays->Draw(device, view, frame.camera, settings.width, settings.height, frame.width, frame.height,
                       Values(frame.links), Values(frame.paths), delta);
        device.Present();
    }
};

SurfaceRenderer::SurfaceRenderer(dillen_map_handle handle, const std::filesystem::path& package)
    : state_(std::make_unique<State>(handle, package)) {}

SurfaceRenderer::~SurfaceRenderer() = default;

void SurfaceRenderer::Draw(const RenderSnapshot& frame, float delta)
{
    state_->Draw(frame, delta);
}

void SurfaceRenderer::QueueHover(int pixelX, int pixelY, std::uint64_t revision)
{
    state_->device.QueueHover(pixelX, pixelY, revision);
}

std::optional<HoverResult> SurfaceRenderer::PollHover()
{
    return state_->device.PollHover();
}

std::uint32_t SurfaceRenderer::Pick(int pixelX, int pixelY)
{
    return state_->device.Pick(pixelX, pixelY);
}

std::size_t SurfaceRenderer::VisibilityUploads() const
{
    return state_->visibilityUploads;
}

std::size_t SurfaceRenderer::DrawCalls() const
{
    return state_->device.DrawCalls();
}

}
