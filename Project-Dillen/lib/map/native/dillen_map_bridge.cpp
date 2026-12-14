#include "dillen_map_bridge.h"
#include "dillen_gui_session.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_set>
#include <iterator>
#include "desktop_profile.hpp"
#include "gui_data.hpp"
#include "gui_text_layout.hpp"
#include <utility>
#include <vector>

#include "algorithm_execution_budget.hpp"
#include "declared_session.hpp"
#include "desktop_gui.hpp"
#include "desktop_map_projection.hpp"
#include "desktop_model.hpp"
#include "gpu_picking.hpp"
#include "map_area_layout.hpp"
#include "map_byte_raster.hpp"
#include "map_camera.hpp"
#include "map_entity_index.hpp"
#include "map_mode.hpp"
#include "map_text_layer.hpp"
#include "native_source_layout.hpp"
#include "package_content_digest.hpp"
#include "parse_unsigned.hpp"
#include "province_centroids.hpp"
#include "query_evaluator.hpp"

namespace {

using namespace dillen;
using Asset = presentation_contract::PresentationAsset;
constexpr std::uint32_t kAbi = 1;
thread_local std::string creationError;

std::string Utf8(const std::filesystem::path& path)
{
    const auto value = path.generic_u8string();
    return {reinterpret_cast<const char*>(value.data()), value.size()};
}

std::string Quoted(const std::string& value)
{
    static constexpr char hex[] = "0123456789abcdef";
    std::string out = "\"";
    out.reserve(value.size() + 2);
    for (unsigned char c : value)
    {
        if (c == '"' || c == '\\') { out += '\\'; out += static_cast<char>(c); }
        else if (c < 0x20)
        {
            out += "\\u00";
            out += hex[c >> 4]; out += hex[c & 15];
        }
        else out += static_cast<char>(c);
    }
    out += '"';
    return out;
}

std::string Properties(const std::map<std::string, std::string>& values)
{
    std::string out = "{";
    bool first = true;
    for (const auto& [key, value] : values)
    {
        if (!first) out += ',';
        first = false;
        out += Quoted(key) + ':' + Quoted(value);
    }
    return out + '}';
}

const std::string& Required(const Asset& asset, const char* key)
{
    const auto at = asset.properties.find(key);
    if (at == asset.properties.end() || at->second.empty())
        throw std::runtime_error(asset.canonicalName + ": missing " + key);
    return at->second;
}

std::uint32_t Number(const Asset& asset, const char* key,
    std::uint32_t fallback = 0, bool required = false)
{
    const auto at = asset.properties.find(key);
    if (at == asset.properties.end())
    {
        if (required) throw std::runtime_error(asset.canonicalName + ": missing " + key);
        return fallback;
    }
    std::uint64_t value = 0;
    if (!presentation::ParseUnsignedDecimal(at->second, UINT32_MAX, value))
        throw std::runtime_error(asset.canonicalName + ": invalid " + key);
    return static_cast<std::uint32_t>(value);
}

Asset Located(Asset asset, const std::filesystem::path& root)
{
    // The core authoring pipeline stores physicalDirectory with path::string
    // and its existing loaders consume that native representation. Authored
    // payload paths, unlike that internal directory, originate in UTF-8 text.
    auto directory = std::filesystem::path(asset.source.physicalDirectory);
    const auto payload = std::filesystem::u8path(asset.assetPath);
    if (directory.is_relative())
    {
        if (directory.empty() || std::filesystem::is_regular_file(root / directory / payload)
            || !std::filesystem::is_regular_file(directory / payload))
            directory = root / directory;
    }
    asset.source.physicalDirectory = std::filesystem::absolute(directory).lexically_normal().string();
    asset.assetPath = payload.string();
    return asset;
}

std::vector<std::uint8_t> ReadPayload(const Asset& asset,
    std::optional<std::uint64_t> expected = {})
{
    const auto path = std::filesystem::path(asset.source.physicalDirectory) / asset.assetPath;
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (!input || size < 0 || (expected && static_cast<std::uint64_t>(size) != *expected))
        throw std::runtime_error(asset.canonicalName + ": missing or incorrectly sized payload " + Utf8(path));
    if (static_cast<std::uint64_t>(size) > static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max()))
        throw std::runtime_error(asset.canonicalName + ": payload exceeds addressable size");
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    input.seekg(0);
    auto* data = reinterpret_cast<char*>(bytes.data());
    if ((!bytes.empty() && !input.read(data, size))
        || kernel::ComputeContentDigest({data, bytes.size()}) != asset.assetDigest)
        throw std::runtime_error(asset.canonicalName + ": unreadable payload or asset_digest mismatch: " + Utf8(path));
    return bytes;
}

bool IsByteRaster(const std::string& kind)
{
    return kind == "map_terrain_raster" || kind == "map_terrain_raw"
        || kind == "map_water_raster" || kind == "map_river_width_raster"
        || kind == "map_land_coverage_raster";
}

bool IsTexture(const std::string& kind)
{
    static const std::vector<std::string> kinds = {
        "map_detail_texture", "map_detail_alpha", "map_colormap", "map_colormap_close",
        "map_colormap_water", "map_ocean_texture", "map_base_texture", "map_sea_normal",
        "map_shimmer_noise", "map_overlay_tile", "map_water_blur", "map_grain_noise",
        "map_political_relief", "map_border_atlas", "map_colormap_near",
        "map_river_body_texture", "map_river_movement_texture"};
    return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
}

struct Resource
{
    Asset asset;
    std::uint32_t bufferKind = 0;
    std::optional<presentation::MapByteRaster> raster;
    std::optional<presentation::MapTexture> texture;
    std::optional<std::vector<std::uint8_t>> raw;
};

struct AreaCaptions
{
    struct Run
    {
        std::string font, text;
        map_native::AreaLayout::Cells cells;
        std::vector<map_native::AreaGlyph> glyphs;
    };
    map_native::AreaLayout layout;
    std::map<std::string, Run> runs;
    std::optional<kernel::MechanismValue> snapshot;
    std::optional<presentation::MapCameraGpuState> previous;
    std::uint64_t revision = 0;
    std::uint32_t width = 0, height = 0;
};

struct MapCaptions
{
    struct Anchor { double longitude, latitude; std::string_view text; };
    map_native::MapTextLayer layer;
    std::vector<Anchor> anchors;
    std::vector<desktop::DesktopLabel> visible;
    std::optional<presentation::MapCameraGpuState> previous;
    double opacity = 0;
    std::uint32_t width = 0, height = 0;
};

struct MarkerCaptionStyle
{
    std::string field, font;
    double right = 0, down = 0, height = 0, maxWidth = 0;
    unsigned limit = 0;
    bool clockwise = false;
};

struct MapOverlay
{
    std::map<std::string, std::vector<MarkerCaptionStyle>> captionStyles;
    struct Stack
    {
        presentation::gui::GuiRect rect;
        double east = 0, north = 0;
        std::vector<std::uint64_t> rows;
    };
    std::vector<Stack> stacks;
    struct Badge
    {
        int centreX, centreY;
        double radius;
        std::uint64_t id;
    };
    std::vector<Badge> badges;
    std::vector<float> links;
    std::uint64_t linksRevision = 0;
    std::vector<float> paths;
    std::uint64_t pathsRevision = 0;
    std::vector<std::uint64_t> selection;
    std::uint64_t selectionRevision = 0;
    struct Gesture
    {
        int startX, startY;
        std::uint64_t pressed;
        bool append, descend;
        presentation::gui::GuiRect box{};
        bool dragging = false;
    };
    std::optional<Gesture> gesture;
    presentation::gui::GuiRect inset{};
    std::optional<presentation::MapCameraGpuState> view;
    std::uint64_t revision = 0;
    int width = 0, height = 0;
    bool pressed = false;
};

struct Bridge
{
    std::unique_ptr<host::DeclaredSession> declared;
    std::unique_ptr<map_native::GuiSession> gui;
    std::unique_ptr<MapCaptions> captions;
    AreaCaptions areas;
    std::vector<map_native::AreaLayout::Cells> areaLinks;
    MapOverlay overlay;
    std::optional<kernel::MechanismValue> visionSource;
    std::vector<std::uint8_t> vision;
    std::filesystem::path contentRoot, sessionPath;
    Asset profile, rasterAsset, idsAsset, modesAsset;
    std::vector<Resource> resources;
    presentation::MapIndexRaster raster;
    std::vector<std::uint32_t> sources, palette, pattern;
    std::map<std::uint32_t, std::uint32_t> denseBySource;
    std::vector<std::uint64_t> entities;
    std::vector<std::uint16_t> groups;
    presentation::MapEntityIndex identity;
    presentation::MapModeSet modes;
    presentation::ProvinceCentroids centroids;
    presentation::MapProjection projection{1, 1};
    presentation::MapCameraController camera{projection};
    std::string currentMode, metadata, error;
    std::uint32_t selected = 0;
    std::uint64_t publication = 0, revision = 0, guiRevision = 0;
    std::uint64_t mapWorldRevision = 0, mapTick = 0;
    std::uint64_t paletteVersion = 0, groupVersion = 0, modeVersion = 0;
    std::weak_ptr<const runtime::WorldQuerySnapshot> mapSnapshot;
    const kernel::FrozenRuntimeCatalog* boundCatalog = nullptr;
    bool prepared = false, bound = false;

    Resource& ResourceAt(std::uint32_t index)
    {
        if (index >= resources.size()) throw std::runtime_error("Map resource index is out of range");
        return resources[index];
    }
};

void ClearPublishedMap(Bridge& bridge) noexcept
{
    std::fill(bridge.palette.begin(), bridge.palette.end(), 0);
    std::fill(bridge.pattern.begin(), bridge.pattern.end(), 0);
    std::fill(bridge.groups.begin(), bridge.groups.end(), 0);
    std::fill(bridge.entities.begin(), bridge.entities.end(), 0);
    bridge.selected = 0;
    bridge.publication = 0;
    bridge.mapSnapshot.reset();
    bridge.areas = {};
    bridge.areaLinks.clear();
    bridge.vision.clear();
    bridge.visionSource.reset();
    ++bridge.paletteVersion;
    ++bridge.groupVersion;
    ++bridge.revision;
}

void SetError(Bridge* bridge, const char* message) noexcept
{
    try { (bridge ? bridge->error : creationError) = message; }
    catch (...) {}
}

template<class Work>
std::int32_t Call(dillen_map_handle handle, Work&& work) noexcept
{
    auto* bridge = static_cast<Bridge*>(handle);
    if (!bridge) { SetError(nullptr, "Map handle is null"); return 0; }
    try
    {
        bridge->error.clear();
        work(*bridge);
        return 1;
    }
    catch (const std::exception& failure)
    {
        if (bridge->declared && !bridge->declared->Session() && bridge->publication) ClearPublishedMap(*bridge);
        SetError(bridge, failure.what());
    }
    catch (...)
    {
        if (bridge->declared && !bridge->declared->Session() && bridge->publication) ClearPublishedMap(*bridge);
        SetError(bridge, "Unknown native map failure");
    }
    return 0;
}

template<class T> void CheckOutput(T* output)
{
    if (!output || output->struct_size < sizeof(T))
        throw std::runtime_error("Map ABI output structure is null or too small");
}

void Finite(double value)
{
    if (!std::isfinite(value)) throw std::runtime_error("Camera input must be finite");
}

std::string Report(const host::StandaloneSessionReport& report)
{
    std::string value = report.message;
    for (const auto& item : report.diagnostics) { value += '\n'; value += item; }
    return value.empty() ? "Dillen session failed without a diagnostic" : value;
}

const Asset& FindAsset(const std::vector<Asset>& assets, const std::string& name, const char* kind)
{
    const auto found = std::find_if(assets.begin(), assets.end(),
        [&](const Asset& candidate) { return candidate.canonicalName == name; });
    if (found == assets.end() || found->kind != kind)
        throw std::runtime_error("Expected " + std::string(kind) + " asset " + name);
    return *found;
}

void LoadStatic(Bridge& bridge)
{
    const auto& assets = bridge.declared->PresentationAssets();
    const Asset* profile = nullptr;
    for (const auto& candidate : assets)
        if (candidate.kind == "desktop_map")
        {
            if (profile) throw std::runtime_error("Multiple desktop_map declarations");
            profile = &candidate;
        }
    if (!profile) throw std::runtime_error("No desktop_map presentation asset was declared");
    bridge.profile = Located(*profile, bridge.contentRoot);
    bridge.rasterAsset = Located(FindAsset(assets, Required(*profile, "raster"), "map_index_raster"), bridge.contentRoot);
    bridge.idsAsset = Located(FindAsset(assets, Required(*profile, "source_ids"), "map_province_ids"), bridge.contentRoot);
    bridge.modesAsset = Located(FindAsset(assets, Required(*profile, "mode_set"), "map_mode_set"), bridge.contentRoot);
    bridge.raster = presentation::LoadMapIndexRaster(bridge.rasterAsset);
    if (!bridge.raster) throw std::runtime_error(bridge.rasterAsset.canonicalName + ": " + bridge.raster.message);
    if (bridge.raster.provinceCount == 0 || bridge.raster.provinceCount > 65534)
        throw std::runtime_error("Province count is outside Dillen's 16-bit dense identity contract (1..65534)");
    if (Required(bridge.idsAsset, "format") != "source_id32"
        || Number(bridge.idsAsset, "count", 0, true) != bridge.raster.provinceCount)
        throw std::runtime_error("Province source-ID table does not match the map raster");
    const std::size_t count = static_cast<std::size_t>(bridge.raster.provinceCount) + 1;
    const auto bytes = ReadPayload(bridge.idsAsset, count * 4);
    bridge.sources.assign(count, 0);
    for (std::size_t index = 0; index < count; ++index)
    {
        for (unsigned byte = 0; byte != 4; ++byte)
            bridge.sources[index] |= static_cast<std::uint32_t>(bytes[index * 4 + byte]) << (8 * byte);
        if (index != 0 && bridge.sources[index] != 0
            && !bridge.denseBySource.emplace(bridge.sources[index], static_cast<std::uint32_t>(index)).second)
            throw std::runtime_error("Duplicate source ID in province mapping");
    }
    if (bridge.sources[0] != 0) throw std::runtime_error("Province index 0 must map to no source province");
    bridge.entities.assign(count, 0);
    bridge.palette.clear();
    bridge.pattern.clear();
    bridge.groups.clear();
    if (!bridge.centroids.Build(bridge.raster)) throw std::runtime_error("Cannot build map centroids");
    bridge.projection = {bridge.raster.width, bridge.raster.height};
    bridge.camera = presentation::MapCameraController(bridge.projection);
    bridge.camera.Reset({});
    bridge.resources.clear();
    for (const auto& asset : assets)
        if (asset.kind.compare(0, 4, "map_") == 0 || asset.kind == "desktop_map")
        {
            Resource resource;
            resource.asset = Located(asset, bridge.contentRoot);
            resource.bufferKind = IsByteRaster(asset.kind) ? static_cast<std::uint32_t>(DILLEN_MAP_BYTE_RESOURCE)
                : IsTexture(asset.kind) ? static_cast<std::uint32_t>(DILLEN_MAP_TEXTURE_RESOURCE)
                : asset.assetPath.empty() ? 0u : static_cast<std::uint32_t>(DILLEN_MAP_RAW_RESOURCE);
            bridge.resources.push_back(std::move(resource));
        }
    bridge.currentMode = Required(*profile, "initial_mode");
    bridge.prepared = true;
    bridge.bound = false;
    bridge.selected = 0;
    bridge.publication = 0;
    ++bridge.revision;
}

std::vector<std::uint16_t> ProjectGroups(const Asset& profile,
    const kernel::FrozenRuntimeCatalog& catalog, const presentation::MapEntityIndex& index,
    const runtime::WorldQuerySnapshot& world)
{
    std::vector<std::uint16_t> groups(static_cast<std::size_t>(index.Count()) + 1);
    const auto query = std::find_if(profile.queries.begin(), profile.queries.end(),
        [](const auto& item) { return item.name == "boundary_group"; });
    if (query == profile.queries.end()) return groups;
    kernel::CompiledQueryBinding compiled;
    std::string why;
    if (query->binding.subject != kernel::QuerySubjectKind::Entity
        || query->binding.cardinality != kernel::QueryCardinality::ZeroOrOne
        || !kernel::CompileQueryBinding(query->binding, catalog, compiled, why))
        throw std::runtime_error(profile.canonicalName + ": expected zero_or_one entity boundary_group query: " + why);
    std::map<std::tuple<kernel::MechanismReferenceKind, std::uint64_t, std::uint64_t>, std::uint16_t> partitions;
    const kernel::AlgorithmExecutionPolicy policy;
    for (std::uint32_t dense = 1; dense <= index.Count(); ++dense)
    {
        const auto subject = index.EntityFor(dense);
        if (!subject) continue;
        runtime::AlgorithmExecutionBudget budget(policy);
        const auto result = runtime::EvaluateQueryBinding(compiled, world, catalog,
            {kernel::QuerySubjectKind::Entity, subject.value}, budget);
        if (result.status == runtime::QueryEvaluationStatus::Empty || result.status == runtime::QueryEvaluationStatus::Missing
            || (result && result.items.empty())) continue;
        const auto* key = result && result.items.size() == 1
            ? std::get_if<kernel::MechanismReference>(&result.items.front().value.data) : nullptr;
        if (!key || !key->value)
            throw std::runtime_error(profile.canonicalName + ": invalid boundary_group for source "
                + std::to_string(index.SourceIdFor(dense)) + ": " + result.message);
        const auto partition = std::make_tuple(key->kind, key->type, key->value);
        auto found = partitions.find(partition);
        if (found == partitions.end())
        {
            if (partitions.size() >= UINT16_MAX) throw std::runtime_error("Too many map boundary groups");
            found = partitions.emplace(partition, static_cast<std::uint16_t>(partitions.size() + 1)).first;
        }
        groups[dense] = found->second;
    }
    return groups;
}

std::vector<map_native::AreaLayout::Cells> ProjectAreaLinks(const Asset& profile,
    const kernel::FrozenRuntimeCatalog& catalog, const presentation::MapEntityIndex& index,
    const runtime::WorldQuerySnapshot& world)
{
    const auto query = std::find_if(profile.queries.begin(), profile.queries.end(),
        [](const auto& item) { return item.name == "area_static_links"; });
    kernel::CompiledQueryBinding compiled;
    std::string why;
    if (query == profile.queries.end() || query->binding.subject != kernel::QuerySubjectKind::Entity
        || query->binding.cardinality != kernel::QueryCardinality::Many
        || !kernel::CompileQueryBinding(query->binding, catalog, compiled, why))
        throw std::runtime_error(profile.canonicalName + ": expected many entity area_static_links query: " + why);
    const kernel::AlgorithmExecutionPolicy policy;
    std::vector<map_native::AreaLayout::Cells> links(static_cast<std::size_t>(index.Count()) + 1);
    for (std::uint32_t dense = 1; dense <= index.Count(); ++dense)
    {
        const auto subject = index.EntityFor(dense);
        if (!subject) continue;
        runtime::AlgorithmExecutionBudget budget(policy);
        const auto result = runtime::EvaluateQueryBinding(compiled, world, catalog,
            {kernel::QuerySubjectKind::Entity, subject.value}, budget);
        if (result.status == runtime::QueryEvaluationStatus::Empty || result.status == runtime::QueryEvaluationStatus::Missing) continue;
        if (!result) throw std::runtime_error(profile.canonicalName + ": area_static_links: " + result.message);
        for (const auto& item : result.items)
        {
            const auto* key = std::get_if<kernel::MechanismReference>(&item.value.data);
            if (!key || key->kind != kernel::MechanismReferenceKind::Entity)
                throw std::runtime_error(profile.canonicalName + ": expected entity links for map labels");
            if (const auto neighbor = index.IndexFor(kernel::EntityId{key->value})) links[dense].push_back(neighbor);
        }
    }
    return links;
}

void Refresh(Bridge& bridge, const char* requested)
{
    auto started = std::chrono::steady_clock::now();
    const bool profiling = std::getenv("DILLEN_DESKTOP_PROFILE") != nullptr;
    const auto checkpoint = [&](const char* stage) {
        if (!profiling) return;
        const auto now = std::chrono::steady_clock::now();
        std::clog << "DILLEN_MAP_PROFILE stage=" << stage << " elapsed_us="
            << std::chrono::duration_cast<std::chrono::microseconds>(now - started).count() << std::endl;
        started = now;
    };
    if (!bridge.prepared || !bridge.declared || !bridge.declared->Session())
        throw std::runtime_error("Select a Dillen world before requesting its map state");
    auto& session = *bridge.declared->Session();
    const auto snapshot = session.Runtime().AcquireQuerySnapshot();
    if (!snapshot || !snapshot->IsPublished()) throw std::runtime_error("The Dillen world has no published snapshot");
    const std::string mode = requested && *requested ? requested : bridge.currentMode;
    const presentation::PresentationView view(snapshot);
    if (!bridge.bound || bridge.boundCatalog != &session.Catalog())
    {
        std::string why;
        if (bridge.identity.Bind(session.Catalog(), bridge.idsAsset, why) != presentation::MapEntityIndexStatus::Ok)
            throw std::runtime_error("Map identity binding: " + why);
        if (bridge.modes.Bind(session.Catalog(), bridge.modesAsset, why) != presentation::MapModeStatus::Ok)
            throw std::runtime_error("Map mode binding: " + why);
        bridge.bound = true;
        bridge.boundCatalog = &session.Catalog();
        bridge.areas = {};
        bridge.areaLinks.clear();
    }
    const auto modeIndex = bridge.modes.Find(desktop::MapBaseMode(bridge.profile, mode));
    if (modeIndex >= bridge.modes.Count()) throw std::runtime_error("Unknown map mode: " + mode);
    if (bridge.identity.Count() != bridge.raster.provinceCount
        || bridge.identity.Resolve(view) != presentation::MapEntityIndexStatus::Ok || !bridge.identity.Resolved())
        throw std::runtime_error("The current world does not resolve the declared province identity table");
    checkpoint("identity");
    if (bridge.areaLinks.empty() && bridge.profile.properties.count("area_query"))
        bridge.areaLinks = ProjectAreaLinks(bridge.profile, session.Catalog(), bridge.identity, *snapshot);
    if (bridge.modes.Refresh(view, bridge.identity, modeIndex) != presentation::MapModeStatus::Ok)
        throw std::runtime_error("Cannot evaluate map mode " + mode);
    checkpoint("palette");
    auto groups = ProjectGroups(bridge.profile, session.Catalog(), bridge.identity, *snapshot);
    checkpoint("groups");
    std::vector<std::uint64_t> entities(static_cast<std::size_t>(bridge.identity.Count()) + 1);
    for (std::uint32_t dense = 1; dense <= bridge.identity.Count(); ++dense)
        entities[dense] = bridge.identity.EntityFor(dense).value;
    auto palette = bridge.modes.Palette();
    auto pattern = bridge.modes.PatternPalette();
    desktop::ProjectMapColours(bridge.profile, mode, bridge.identity,
        bridge.gui && bridge.gui->Available() ? &bridge.gui->Model().Data() : nullptr, palette, pattern);
    if (bridge.palette != palette || bridge.pattern != pattern)
    {
        bridge.palette = std::move(palette);
        bridge.pattern = std::move(pattern);
        ++bridge.paletteVersion;
    }
    if (bridge.groups != groups)
    {
        bridge.groups = std::move(groups);
        ++bridge.groupVersion;
    }
    bridge.entities = std::move(entities);
    if (bridge.currentMode != mode)
    {
        bridge.currentMode = mode;
        bridge.metadata.clear();
        ++bridge.modeVersion;
    }
    bridge.publication = snapshot->Publication();
    bridge.mapWorldRevision = snapshot->Revision();
    bridge.mapTick = snapshot->Tick();
    bridge.mapSnapshot = snapshot;
    ++bridge.revision;
}

std::string Categories(const Asset& asset)
{
    std::string out = "[";
    const auto count = Number(asset, "terrain_category_count");
    for (std::uint32_t i = 0; i < count; ++i)
    {
        const auto key = "terrain_category_" + std::to_string(i);
        const auto& value = Required(asset, key.c_str());
        const auto first = value.find(':');
        const auto second = first == std::string::npos ? std::string::npos : value.find(':', first + 1);
        if (first == std::string::npos || second == std::string::npos)
            throw std::runtime_error(asset.canonicalName + ": invalid terrain category metadata");
        std::uint64_t colour = 0;
        if (!presentation::ParseUnsignedDecimal(value.substr(first + 1, second - first - 1), 0xFFFFFFu, colour))
            throw std::runtime_error(asset.canonicalName + ": invalid terrain category colour");
        if (i) out += ',';
        out += "{\"name\":" + Quoted(value.substr(0, first)) + ",\"colour\":" + std::to_string(colour)
            + ",\"is_water\":" + (value.substr(second + 1) == "1" ? "true" : "false") + '}';
    }
    return out + ']';
}

std::string Metadata(const Bridge& bridge)
{
    std::ostringstream out;
    out << "{\"schema\":1,\"content_root\":" << Quoted(Utf8(bridge.contentRoot))
        << ",\"map\":{\"width\":" << bridge.raster.width
        << ",\"height\":" << bridge.raster.height << ",\"province_count\":" << bridge.raster.provinceCount
        << ",\"profile\":" << Properties(bridge.profile.properties) << "},\"current_mode\":"
        << Quoted(bridge.currentMode) << ",\"resources\":[";
    for (std::size_t i = 0; i < bridge.resources.size(); ++i)
    {
        const auto& resource = bridge.resources[i];
        const auto& asset = resource.asset;
        if (i) out << ',';
        out << "{\"index\":" << i << ",\"name\":" << Quoted(asset.canonicalName)
            << ",\"kind\":" << Quoted(asset.kind) << ",\"path\":"
            << Quoted(asset.assetPath.empty() ? std::string{} : Utf8(std::filesystem::path(asset.source.physicalDirectory) / asset.assetPath))
            << ",\"asset_digest\":" << Quoted(asset.assetDigest)
            << ",\"buffer_kind\":" << resource.bufferKind;
        for (const char* key : {"width", "height", "cells_per_side", "cells_per_row", "cells_per_column",
                "grid_columns", "grid_rows", "native_width", "native_height"})
            out << ',' << Quoted(key) << ':' << Number(asset, key);
        out << ",\"properties\":" << Properties(asset.properties)
            << ",\"categories\":" << Categories(asset) << '}';
    }
    out << "],\"modes\":[";
    for (std::size_t i = 0; i < bridge.modes.Count(); ++i)
    {
        if (i) out << ',';
        const auto& mode = bridge.modes.Mode(i);
        out << "{\"id\":" << Quoted(mode.id) << ",\"label\":" << Quoted(mode.label) << '}';
    }
    out << "],\"polar_colour\":";
    if (bridge.modes.HasPolarColour()) out << bridge.modes.PolarColour();
    else out << "null";
    out << '}';
    return out.str();
}

template<class T> void Buffer(const std::vector<T>& values, dillen_map_buffer& out,
    std::uint32_t width = 0, std::uint32_t height = 1, std::uint32_t layers = 1)
{
    out = {};
    out.struct_size = sizeof(out);
    out.element_size = sizeof(T);
    out.data = values.empty() ? nullptr : values.data();
    out.element_count = values.size();
    out.byte_count = static_cast<std::uint64_t>(values.size()) * sizeof(T);
    out.width = width ? width : static_cast<std::uint32_t>(values.size());
    out.height = height;
    out.layers = layers;
}

map_native::GuiSession& Gui(Bridge& bridge)
{
    if (!bridge.gui) bridge.gui = std::make_unique<map_native::GuiSession>();
    return *bridge.gui;
}

std::string Setting(const Bridge& bridge, const std::string& key)
{
    const auto found = bridge.profile.properties.find(key);
    return found == bridge.profile.properties.end() ? std::string{} : found->second;
}

bool Enabled(Bridge& bridge, const char* property)
{
    const auto condition = Setting(bridge, property);
    return !condition.empty() && bridge.gui->Model().Evaluate(condition, bridge.gui->Model().Data());
}

void UpdateVision(Bridge& bridge)
{
    const auto query = Setting(bridge, "visibility_query");
    if (query.empty()) return;
    std::vector<std::uint8_t> next;
    if (Enabled(bridge, "visibility_when"))
    {
        const auto* value = bridge.gui->Model().PublishedValue(query);
        const auto* sources = value ? std::get_if<kernel::MechanismValue::Object>(&value->data) : nullptr;
        if (!sources) throw std::runtime_error(query + ": expected grouped visibility references");
        if (bridge.visionSource && *bridge.visionSource == *value && bridge.vision.size() == bridge.entities.size()) return;
        std::unordered_set<std::uint64_t> visible;
        for (const auto& source : *sources)
        {
            const auto* cells = std::get_if<kernel::MechanismValue::List>(&source.second.data);
            if (!cells) throw std::runtime_error(query + ": expected a list of entity references");
            for (const auto& cell : *cells)
            {
                const auto* entity = std::get_if<kernel::MechanismReference>(&cell.data);
                if (!entity || entity->kind != kernel::MechanismReferenceKind::Entity)
                    throw std::runtime_error(query + ": invalid entity reference");
                visible.insert(entity->value);
            }
        }
        next.resize(bridge.entities.size());
        for (std::size_t index = 1; index < next.size(); ++index)
            next[index] = visible.count(bridge.entities[index]) != 0;
        bridge.visionSource = *value;
        if (std::getenv("DILLEN_DESKTOP_PROFILE") && bridge.vision.empty())
            std::clog << "DILLEN_MAP_VISION cells=" << visible.size() << " total=" << bridge.entities.size()-1 << std::endl;
    }
    else bridge.visionSource.reset();
    if (bridge.vision != next)
    {
        bridge.vision = std::move(next);
        ++bridge.paletteVersion;
    }
}

void Centre(Bridge& bridge, double longitude, double latitude)
{
    auto camera = bridge.camera.Camera();
    camera.lookAtU = longitude;
    camera.lookAtV = latitude;
    bridge.camera.Reset(camera);
}

void ApplyFocus(Bridge& bridge)
{
    const auto key = Setting(bridge, "focus_source");
    if (key.empty()) return;
    auto& data = bridge.gui->Model().Data();
    const auto* raw = data.Find(key);
    const auto* source = raw ? std::get_if<std::int64_t>(raw) : nullptr;
    if (!source || *source <= 0 || *source > UINT32_MAX) return;
    const auto found = bridge.denseBySource.find(static_cast<std::uint32_t>(*source));
    double longitude = 0, latitude = 0;
    if (found != bridge.denseBySource.end() && bridge.centroids.Find(found->second, longitude, latitude))
        Centre(bridge, longitude, latitude);
    data.Set(key, 0);
}

bool ScreenPoint(const Bridge& bridge, const presentation::MapCameraGpuState& gpu,
    double longitude, double latitude, int width, int height, int& horizontal, int& vertical)
{
    const auto& camera = bridge.camera.Camera();
    const double grid = presentation::WrapMapLongitude(longitude - camera.lookAtU + 0.5);
    const auto point = presentation::ProjectMapPoint(bridge.projection, grid, latitude, camera.bend);
    const auto& matrix = gpu.viewProjection;
    const auto clip = [&](std::size_t row) {
        return matrix[row] * point.x + matrix[row + 4] * point.y + matrix[row + 8] * point.z + matrix[row + 12];
    };
    const double depth = clip(3);
    if (depth <= 0 || std::abs(clip(0)) > depth || std::abs(clip(1)) > depth || std::abs(clip(2)) > depth) return false;
    if (camera.bend > 0)
    {
        const auto normal = presentation::MapNormal(bridge.projection, grid, latitude, camera.bend);
        if (matrix[3] * normal.x + matrix[7] * normal.y + matrix[11] * normal.z >= 0) return false;
    }
    horizontal = static_cast<int>(std::lround((1 + clip(0) / depth) * width * 0.5));
    vertical = static_cast<int>(std::lround((1 - clip(1) / depth) * height * 0.5));
    return true;
}

std::int64_t IntegerValue(const presentation::gui::GuiDataValue* value)
{
    const auto* number = value ? std::get_if<std::int64_t>(value) : nullptr;
    return number ? *number : 0;
}

std::uint64_t MarkerIdentity(const presentation::gui::GuiDataValue* value)
{
    if (!value) return 0;
    if (const auto* number = std::get_if<std::int64_t>(value)) return *number > 0 ? static_cast<std::uint64_t>(*number) : 0;
    const auto* text = std::get_if<std::string>(value);
    std::uint64_t id = 0;
    return text && presentation::ParseUnsignedDecimal(*text, UINT64_MAX, id) ? id : 0;
}

std::uint32_t VertexTint(std::uint32_t rgb)
{
    return 0xFF000000u | ((rgb & 255u) << 16) | (rgb & 0xFF00u) | ((rgb >> 16) & 255u);
}

using OverlayRow = presentation::gui::GuiListItem;

bool MarkerPoint(const Bridge& bridge, const OverlayRow& row, const std::string& field,
    double& longitude, double& latitude)
{
    const auto source = IntegerValue(row.Find(field));
    if (source <= 0 || source > UINT32_MAX) return false;
    const auto found = bridge.denseBySource.find(static_cast<std::uint32_t>(source));
    return found != bridge.denseBySource.end() && bridge.centroids.Find(found->second, longitude, latitude);
}

std::string MarkerClass(const Bridge& bridge, const OverlayRow& row)
{
    const auto* raw = row.Find(Setting(bridge, "marker_class"));
    const auto* value = raw ? std::get_if<std::string>(raw) : nullptr;
    return value ? *value : std::string{};
}

int MarkerFrame(const Bridge& bridge, const OverlayRow& row)
{
    const auto name = MarkerClass(bridge, row);
    auto frame = Number(bridge.profile, ("marker_frame." + name).c_str());
    if (IntegerValue(row.Find(Setting(bridge, "marker_count"))) > 1)
        frame = Number(bridge.profile, ("marker_multi_frame." + name).c_str(), frame);
    return static_cast<int>(frame);
}

void PublishLinks(MapOverlay& overlay, std::vector<float> links)
{
    if (overlay.links == links) return;
    overlay.links = std::move(links);
    ++overlay.linksRevision;
}

template<class Rows>
std::vector<float> MarkerLinks(const Bridge& bridge, const Rows& rows, std::uint64_t selected)
{
    std::vector<float> links;
    const auto parent = Setting(bridge, "marker_parent");
    if (!selected || parent.empty()) return links;
    const auto location = Setting(bridge, "marker_location");
    const auto parentLocation = Setting(bridge, "marker_parent_location");
    const auto width = static_cast<float>(Number(bridge.profile, "marker_link_width_milli", 0, true)) / 1000.f;
    const auto fallback = Number(bridge.profile, "marker_link_tint.default", 0, true);
    std::map<std::uint64_t, std::vector<const OverlayRow*>> children;
    std::map<std::uint64_t, const OverlayRow*> index;
    const auto& selection = bridge.overlay.selection;
    const std::unordered_set<std::uint64_t> roots(selection.begin(), selection.end());
    std::vector<std::pair<const OverlayRow*, std::size_t>> pending;
    for (const auto& row : rows)
    {
        index.emplace(row.id, &row);
        if (row.id == selected || roots.count(row.id)) pending.emplace_back(&row, 0);
        const auto id = MarkerIdentity(row.Find(parent));
        if (id) children[id].push_back(&row);
    }
    std::unordered_set<std::uint64_t> seen;
    for (std::size_t cursor = 0; cursor < pending.size(); ++cursor)
    {
        const auto [row, depth] = pending[cursor];
        if (!seen.insert(row->id).second) continue;
        if (const auto found = children.find(row->id); found != children.end())
            for (const auto* child : found->second) pending.emplace_back(child, depth + 1);
    }
    if (Setting(bridge, "marker_draw_ancestors") == "yes")
    {
        for (const auto root : selection)
        {
            auto node = index.find(root);
            while (node != index.end())
            {
                node = index.find(MarkerIdentity(node->second->Find(parent)));
                if (node == index.end() || !seen.insert(node->first).second) break;
                pending.emplace_back(node->second, 0);
            }
        }
    }
    for (const auto& [row, depth] : pending)
    {
        if (!seen.erase(row->id)) continue;
        if (Setting(bridge, "marker_link." + MarkerClass(bridge, *row)) != "yes") continue;
        double fromU, fromV, toU, toV;
        if (!MarkerPoint(bridge, *row, location, fromU, fromV) || !MarkerPoint(bridge, *row, parentLocation, toU, toV)
            || (fromU == toU && fromV == toV)) continue;
        toU -= std::round(toU - fromU);
        const auto tint = Number(bridge.profile, ("marker_link_tint." + std::to_string(depth)).c_str(), fallback);
        links.insert(links.end(), {static_cast<float>(fromU * bridge.raster.width), static_cast<float>((1 - fromV) * bridge.raster.height),
            static_cast<float>(toU * bridge.raster.width), static_cast<float>((1 - toV) * bridge.raster.height),
            width * (MarkerFrame(bridge, *row) + 1), static_cast<float>(tint)});
    }
    return links;
}

struct MarkerStyle
{
    const std::vector<MarkerCaptionStyle>* captions = nullptr;
    unsigned minTextPixels = 0;
    std::string base, mask, ranks, icons, sprite, extension;
    double zoom = 0, halfHeight = 0, aspect = 0, levelScale = 0;
    double fanWest = 0, fanNorth = 0;
    double badgeRight = 0, badgeDown = 0;
    int badgeWidth = 0, badgeHeight = 0, badgeBorder = 0;
    std::uint32_t badgeBorderColour = 0;
    int frames = 0, referenceFrame = 0;
    std::size_t limit = 0;
};

double MarkerMilli(const Bridge& bridge, const std::string& key)
{
    return Number(bridge.profile, key.c_str()) / 1000.0;
}

struct MarkerGraphic
{
    std::string name;
    const presentation::gui::GuiObject* graphic;

    MarkerGraphic(Bridge& bridge, const std::string& type, const std::string& key)
        : name(Required(bridge.profile, key.c_str())),
          graphic(bridge.gui->Frontend().FindGraphic(Setting(bridge, "marker_gfx_section"), Setting(bridge, type), name))
    {
        if (!graphic) throw std::runtime_error("Missing marker graphic: " + name);
    }

    const presentation::gui::GuiValue& Field(const std::string& key) const
    {
        for (const auto& field : graphic->fields)
            if (field.name == key) return field.value;
        throw std::runtime_error("Missing marker field: " + name + "." + key);
    }

    double Metric(const std::string& raw) const
    {
        double value = 0;
        const auto end = raw.data() + raw.size();
        const auto parsed = std::from_chars(raw.data(), end, value);
        if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value))
            throw std::runtime_error("Invalid marker metric: " + name + ": " + raw);
        return value;
    }
};

const std::vector<MarkerCaptionStyle>& MarkerCaptions(Bridge& bridge, const std::string& prefix)
{
    auto& styles = bridge.overlay.captionStyles;
    if (const auto cached = styles.find(prefix); cached != styles.end()) return cached->second;
    std::vector<MarkerCaptionStyle> result;
    const auto count = Number(bridge.profile, (prefix + "labels").c_str());
    if (!count) return styles.emplace(prefix, std::move(result)).first->second;
    const MarkerGraphic graphic(bridge, "marker_gfx_type", prefix + "gfx");
    const auto unit = MarkerMilli(bridge, "marker_gfx_unit_milli");
    const auto line = MarkerMilli(bridge, "marker_line_milli");
    for (unsigned index = 0; index < count; ++index)
    {
        const auto key = prefix + "label." + std::to_string(index + 1) + ".";
        const auto& offset = graphic.Field(Setting(bridge, key + "offset")).block;
        if (!offset || offset->fields.size() != 3)
            throw std::runtime_error("Invalid marker offset: " + graphic.name + ": " + key);
        const auto size = Setting(bridge, key + "size");
        MarkerCaptionStyle style;
        style.field = Required(bridge.profile, (key + "field").c_str());
        style.font = graphic.Field("font").scalar;
        style.right = graphic.Metric(offset->fields[0].value.scalar) * unit;
        style.down = -graphic.Metric(offset->fields[2].value.scalar) * unit;
        style.height = (size.empty() ? MarkerMilli(bridge, key + "size_milli") : graphic.Metric(graphic.Field(size).scalar)) * unit * line;
        style.maxWidth = MarkerMilli(bridge, key + "max_width_milli");
        style.limit = Number(bridge.profile, (key + "limit").c_str());
        style.clockwise = Setting(bridge, key + "clockwise") == "yes";
        if (style.height <= 0 || style.font.empty()) throw std::runtime_error("Invalid marker label: " + key);
        result.push_back(std::move(style));
    }
    return styles.emplace(prefix, std::move(result)).first->second;
}

double MarkerScale(const Bridge& bridge, const presentation::MapCameraGpuState& gpu, int height)
{
    const auto& projection = bridge.projection;
    const auto& matrix = gpu.viewProjection;
    const double focal = std::hypot(double(matrix[1]), double(matrix[5]), double(matrix[9]));
    const double distance = bridge.camera.Camera().distance;
    if (!projection.height || distance <= 0 || focal <= 0) return 0;
    return height * focal * projection.LatitudeExtent() / (projection.height * distance);
}

double MapAltitude(const Bridge& bridge, double zoom, int height)
{
    const double field = MarkerMilli(bridge, "marker_fov_milliradians");
    return zoom > 0 && field > 0 ? height / (2 * std::tan(field * 0.5) * zoom) : 0;
}

std::optional<MarkerStyle> ProjectMarkerStyle(Bridge& bridge, const presentation::MapCameraGpuState& gpu, int height)
{
    MarkerStyle style;
    style.zoom = MarkerScale(bridge, gpu, height);
    const double altitude = MapAltitude(bridge, style.zoom, height);
    if (altitude <= 0) return std::nullopt;
    if (altitude >= Number(bridge.profile, "marker_hide_at", 0, true)) return std::nullopt;
    const bool close = altitude < Number(bridge.profile, "marker_near_below", 0, true);
    std::string prefix;
    const auto family = [&](const char* name) {
        prefix = name;
        style.base = Setting(bridge, prefix + "base");
        style.mask = Setting(bridge, prefix + "mask");
        style.ranks = Setting(bridge, prefix + "ranks");
        style.icons = Setting(bridge, prefix + "icons");
        style.sprite = Setting(bridge, prefix + "sprite");
        const auto& frontend = bridge.gui->Frontend();
        return !style.icons.empty() && !style.sprite.empty()
            && frontend.ResourceMetadata("texture", style.base)
            && frontend.ResourceMetadata("texture", style.mask)
            && frontend.ResourceMetadata("texture", style.ranks);
    };
    if (!family(close ? "marker_near." : "marker_far.") && !family(close ? "marker_far." : "marker_near."))
        return std::nullopt;
    style.halfHeight = style.zoom * MarkerMilli(bridge, prefix + "scale_milli");
    if (2 * style.halfHeight < Number(bridge.profile, "marker_min_pixels", 0, true)) return std::nullopt;
    style.captions = &MarkerCaptions(bridge, prefix);
    style.minTextPixels = Number(bridge.profile, "marker_min_text_pixels");
    style.aspect = MarkerMilli(bridge, prefix + "aspect_milli");
    style.levelScale = MarkerMilli(bridge, prefix + "level_scale_milli") * MarkerMilli(bridge, "marker_counter_scale_milli");
    style.frames = static_cast<int>(Number(bridge.profile, "marker_frames", 0, true));
    style.referenceFrame = static_cast<int>(Number(bridge.profile, "marker_reference_frame", 0, true));
    style.limit = Number(bridge.profile, "marker_fan_limit", 0, true);
    if (style.frames <= 0 || style.referenceFrame < 0 || style.referenceFrame >= style.frames || !style.limit
        || style.aspect <= 0 || style.referenceFrame * style.levelScale >= 1) return std::nullopt;
    style.fanWest = style.zoom * MarkerMilli(bridge, "marker_fan_west_milli");
    style.fanNorth = style.zoom * MarkerMilli(bridge, "marker_fan_north_milli");
    style.extension = Required(bridge.profile, "marker_icon_extension");
    style.badgeRight = MarkerMilli(bridge, prefix + "badge_right_milli");
    style.badgeDown = MarkerMilli(bridge, prefix + "badge_down_milli");
    const auto length = [&](const char* key) {
        return static_cast<int>(std::lround(style.halfHeight * MarkerMilli(bridge, prefix + key)));
    };
    style.badgeWidth = length("badge_width_milli");
    style.badgeHeight = length("badge_height_milli");
    style.badgeBorder = length("badge_border_milli");
    if (style.badgeBorder)
        style.badgeBorderColour = VertexTint(Number(bridge.profile, (prefix + "badge_border_colour").c_str(), 0, true));
    return style;
}

std::string MarkerText(const OverlayRow& row, const std::string& field)
{
    const auto* raw = row.Find(field);
    const auto* text = raw ? std::get_if<std::string>(raw) : nullptr;
    return text ? *text : std::string{};
}

bool MarkerLeaf(const std::string& key)
{
    return !key.empty() && key != "." && key.find_first_of("/\\:") == std::string::npos
        && key.find("..") == std::string::npos && key.find('\0') == std::string::npos;
}

std::string MarkerIcon(const Bridge& bridge, const MarkerStyle& style, std::string key)
{
    const auto& frontend = bridge.gui->Frontend();
    const auto panel = Setting(bridge, "marker_panel_sprite");
    const auto directory = Setting(bridge, "marker_icons");
    if (!panel.empty() && key.compare(0, panel.size(), panel) == 0) key.erase(0, panel.size());
    else if (!directory.empty() && key.compare(0, directory.size(), directory) == 0
        && key.size() > directory.size() + style.extension.size()
        && key.compare(key.size() - style.extension.size(), style.extension.size(), style.extension) == 0)
    {
        const auto leaf = key.substr(directory.size());
        if (MarkerLeaf(leaf) && frontend.ResourceMetadata("texture", key)
            && frontend.ResourceMetadata("texture", style.icons + leaf)) return style.icons + leaf;
    }
    if (MarkerLeaf(key) && frontend.ResourceMetadata("sprite", style.sprite + key))
    {
        const auto alias = Setting(bridge, "marker_alias." + key);
        const auto path = style.icons + (alias.empty() ? key : alias) + style.extension;
        if (frontend.ResourceMetadata("texture", path)) return path;
    }
    return style.icons + Required(bridge.profile, "marker_anonymous") + style.extension;
}

struct MarkerViewport
{
    presentation::MapCameraGpuState camera;
    int margin, width, height;

    MarkerViewport(const MarkerStyle& style, const presentation::MapCameraGpuState& gpu, int screenWidth, int screenHeight)
        : camera(gpu)
    {
        const auto largest = style.halfHeight * (1 + (style.frames - 1 - style.referenceFrame) * style.levelScale);
        const auto spread = std::max(style.fanWest, style.fanNorth) * (style.limit - 1);
        margin = static_cast<int>(std::ceil(largest * std::max(1.0, style.aspect) + spread));
        width = screenWidth + 2 * margin;
        height = screenHeight + 2 * margin;
        for (std::size_t column = 0; column < camera.viewProjection.size(); column += 4)
        {
            camera.viewProjection[column] *= static_cast<float>(screenWidth) / width;
            camera.viewProjection[column + 1] *= static_cast<float>(screenHeight) / height;
        }
    }

    bool Project(const Bridge& bridge, double longitude, double latitude, int& horizontal, int& vertical) const
    {
        if (!ScreenPoint(bridge, camera, longitude, latitude, width, height, horizontal, vertical)) return false;
        horizontal -= margin;
        vertical -= margin;
        return true;
    }
};

presentation::gui::GuiRect MarkerRect(const MarkerStyle& style, int horizontal, int vertical, std::size_t index, int frame)
{
    const double half = style.halfHeight * (1 + (frame - style.referenceFrame) * style.levelScale);
    const auto width = std::max(1, static_cast<int>(std::lround(2 * half * style.aspect)));
    const auto height = std::max(1, static_cast<int>(std::lround(2 * half)));
    return {static_cast<int>(std::lround(horizontal - style.fanWest * index - width * 0.5)),
        static_cast<int>(std::lround(vertical - style.fanNorth * index - height * 0.5)), width, height};
}

void DrawMarkerCaptions(const MarkerStyle& style, const OverlayRow& row,
    const presentation::gui::GuiRect& rect, desktop::DesktopImage& image)
{
    const double half = rect.height * 0.5;
    for (const auto& caption : *style.captions)
    {
        const double height = half * caption.height;
        if (height < style.minTextPixels) continue;
        auto text = MarkerText(row, caption.field);
        if (text.empty()) continue;
        if (caption.limit)
        {
            std::size_t cursor = 0;
            for (unsigned index = 0; index < caption.limit && cursor < text.size(); ++index)
                presentation::gui::DecodeGuiUtf8(text, cursor);
            text.resize(cursor);
        }
        const auto left = rect.x + static_cast<int>(std::lround(rect.width * 0.5 + half * caption.right));
        const auto baseline = rect.y + static_cast<int>(std::lround(half * (1 + caption.down)));
        image.captions.push_back({std::move(text), caption.font, left, baseline, height,
            half * caption.maxWidth, caption.clockwise});
    }
}

void DrawMarkerBadge(const Bridge& bridge, const MarkerStyle& style, const OverlayRow& row,
    const presentation::gui::GuiRect& rect, std::vector<desktop::DesktopImage>& images)
{
    if (!style.badgeWidth || !style.badgeHeight) return;
    const auto badge = MarkerText(row, Setting(bridge, "marker_badge"));
    if (!MarkerLeaf(badge)) return;
    const auto path = Setting(bridge, "marker_badges") + badge + Setting(bridge, "marker_badge_extension");
    const int left = rect.x + static_cast<int>(std::lround((rect.width - style.badgeWidth + rect.height * style.badgeRight) * 0.5));
    const int top = rect.y + static_cast<int>(std::lround((rect.height - style.badgeHeight + rect.height * style.badgeDown) * 0.5));
    const int border = style.badgeBorder;
    if (border)
        images.push_back({path, left - border, top - border, style.badgeWidth + 2 * border,
            style.badgeHeight + 2 * border, style.badgeBorderColour});
    images.push_back({path, left, top, style.badgeWidth, style.badgeHeight});
}

bool MarkerBelowSelection(const std::map<std::uint64_t, std::uint64_t>& parents, std::uint64_t id,
    const std::unordered_set<std::uint64_t>& selected)
{
    for (auto remaining = parents.size(); remaining && !selected.empty(); --remaining)
    {
        const auto found = parents.find(id);
        if (found == parents.end()) break;
        id = found->second;
        if (selected.count(id)) return true;
    }
    return false;
}

void PublishPaths(MapOverlay& overlay, std::vector<float> paths)
{
    if (paths == overlay.paths) return;
    overlay.paths = std::move(paths);
    ++overlay.pathsRevision;
}

std::vector<float> MarkerPaths(const Bridge& bridge, const presentation::gui::GuiListModel* list,
    const std::unordered_set<std::uint64_t>& selection)
{
    std::vector<float> paths;
    if (!list || list->empty()) return paths;
    const auto identity = Setting(bridge, "marker_path_id");
    const auto order = Setting(bridge, "marker_path_order");
    const auto location = Setting(bridge, "marker_path_location");
    const auto origin = Setting(bridge, "marker_path_origin");
    const auto progress = Setting(bridge, "marker_path_progress");
    const auto style = Setting(bridge, "marker_path_style");
    std::map<std::uint64_t, std::map<std::int64_t, const OverlayRow*>> groups;
    for (const auto& row : list->items)
        if (const auto id = MarkerIdentity(row.Find(identity)))
            groups[id].emplace(IntegerValue(row.Find(order)), &row);
    std::map<std::uint64_t, const MapOverlay::Stack*> markers;
    for (const auto& stack : bridge.overlay.stacks)
        for (const auto id : stack.rows) markers.emplace(id, &stack);
    for (const auto& [id, route] : groups)
    {
        const auto marker = markers.find(id);
        const bool selected = selection.count(id) != 0;
        if (!selected && marker == markers.end()) continue;
        const auto rect = marker == markers.end() ? presentation::gui::GuiRect{} : marker->second->rect;
        const auto* start = route.begin()->second;
        const auto saved = paths.size();
        paths.insert(paths.end(), {static_cast<float>(route.size() + 1), selected ? 1.f : 0.f,
            static_cast<float>(IntegerValue(start->Find(progress))) / 1000.f,
            static_cast<float>(IntegerValue(start->Find(style))), static_cast<float>(rect.width), static_cast<float>(rect.height)});
        double previous = 0;
        const auto point = [&](const OverlayRow& row, const std::string& field, bool first) {
            const auto source = IntegerValue(row.Find(field));
            if (source <= 0 || source > UINT32_MAX) return false;
            const auto found = bridge.denseBySource.find(static_cast<std::uint32_t>(source));
            double longitude = 0, latitude = 0;
            if (found == bridge.denseBySource.end() || !bridge.centroids.Find(found->second, longitude, latitude)) return false;
            if (first && marker != markers.end())
            {
                longitude += marker->second->east / bridge.raster.width;
                latitude -= marker->second->north / bridge.raster.height;
            }
            if (!first) longitude -= std::round(longitude - previous);
            previous = longitude;
            paths.push_back(static_cast<float>(longitude * bridge.raster.width));
            paths.push_back(static_cast<float>((1 - latitude) * bridge.raster.height));
            return true;
        };
        bool valid = point(*start, origin, true);
        std::int64_t expected = 1;
        for (const auto& [step, row] : route)
        {
            if (!valid || step != expected++ || !point(*row, location, false))
            {
                paths.resize(saved);
                break;
            }
        }
    }
    return paths;
}

bool VisibleBadge(const OverlayRow& row, const std::string& field)
{
    const auto* value = row.Find(field);
    const auto* flag = value ? std::get_if<bool>(value) : nullptr;
    return field.empty() || (flag ? *flag : IntegerValue(value) != 0);
}

void ProjectBadges(Bridge& bridge, const presentation::MapCameraGpuState& gpu,
    std::vector<desktop::DesktopImage>& images)
{
    auto& layer = bridge.overlay;
    const auto list = Setting(bridge, "badge_list");
    if (list.empty()) return;
    const auto* rows = bridge.gui->Model().Data().FindList(list);
    if (!rows || rows->items.empty()) return;
    const double zoom = MarkerScale(bridge, gpu, layer.height);
    const double field = MarkerMilli(bridge, "marker_fov_milliradians");
    if (zoom <= 0 || field <= 0) return;
    const double altitude = layer.height / (2 * std::tan(field * 0.5) * zoom);
    const bool nearView = altitude < Number(bridge.profile, "marker_near_below", 0, true);
    const MarkerGraphic graphic(bridge, "badge_type", nearView ? "badge_near" : "badge_far");
    const double half = zoom * graphic.Metric(graphic.Field("scale").scalar);
    const auto frames = graphic.Metric(graphic.Field("noOfFrames").scalar);
    if (frames < 1 || frames > INT32_MAX || frames != std::floor(frames) || half <= 0 || half > INT32_MAX / 4)
        throw std::runtime_error("Invalid badge geometry: " + graphic.name);
    const auto size = static_cast<int>(std::lround(half * 2));
    if (size == 0) return;
    auto texture = graphic.Field("textureFile").scalar;
    std::replace(texture.begin(), texture.end(), '\\', '/');
    texture = std::filesystem::path(texture).lexically_normal().generic_string();
    const auto& font = graphic.Field("font").scalar;
    const auto fromField = Setting(bridge, "badge_from"), toField = Setting(bridge, "badge_to");
    const auto visible = Setting(bridge, "badge_visible"), label = Setting(bridge, "badge_text");
    const auto frameField = Setting(bridge, "badge_frame");
    const double offset = half * MarkerMilli(bridge, "badge_offset_milli");
    const double captionWidth = half * MarkerMilli(bridge, "badge_width_milli");
    const double fontSize = half * MarkerMilli(bridge, "badge_font_milli");
    for (const auto& row : rows->items)
    {
        if (!VisibleBadge(row, visible)) continue;
        const auto frame = IntegerValue(row.Find(frameField));
        if (frame < 0 || frame >= frames) continue;
        double fromU, fromV, toU, toV;
        if (!MarkerPoint(bridge, row, fromField, fromU, fromV) ||
            !MarkerPoint(bridge, row, toField, toU, toV)) continue;
        toU -= std::round(toU - fromU);
        const double middle = (fromU + toU) * 0.5;
        int centreX, centreY;
        if (!ScreenPoint(bridge, gpu, middle - std::floor(middle), (fromV + toV) * 0.5,
            layer.width, layer.height, centreX, centreY)) continue;
        const auto angle = fromU == toU && fromV == toV ? 0.0 :
            std::atan2((toU - fromU) * bridge.raster.width, (fromV - toV) * bridge.raster.height);
        const int labelX = centreX + static_cast<int>(std::lround(std::sin(angle) * offset));
        const int labelY = centreY - static_cast<int>(std::lround(std::cos(angle) * offset));
        desktop::DesktopImage image{texture, centreX - size / 2, centreY - size / 2, size, size};
        image.frames = static_cast<int>(frames);
        image.frame = static_cast<int>(frame);
        image.rotationDegrees = static_cast<float>(angle * 180 / 3.14159265358979323846);
        if (fontSize >= Number(bridge.profile, "marker_min_text_pixels") && row.Find(label))
        {
            auto text = MarkerText(row, label);
            if (text.empty() && std::get_if<std::int64_t>(row.Find(label)))
                text = std::to_string(IntegerValue(row.Find(label)));
            if (!text.empty())
                image.captions.push_back({std::move(text), font, labelX,
                    labelY + static_cast<int>(std::lround(fontSize * MarkerMilli(bridge, "badge_baseline_milli"))),
                    fontSize, captionWidth, false, true});
        }
        images.push_back(std::move(image));
        layer.badges.push_back({labelX, labelY, captionWidth / 2, row.id});
    }
}

void ProjectOverlay(Bridge& bridge, int width, int height)
{
    if (!bridge.gui || !bridge.gui->Available() || !width || !height || !bridge.profile.properties.count("overlay_when")) return;
    auto& layer = bridge.overlay;
    const auto& camera = bridge.camera.Camera();
    const auto gpu = presentation::BuildMapCameraGpuState(bridge.projection, camera, width, height);
    if (layer.view && layer.width == width && layer.height == height && layer.revision == bridge.guiRevision
        && layer.view->mapOffset == gpu.mapOffset && layer.view->bend == gpu.bend && layer.view->viewProjection == gpu.viewProjection) return;
    if (layer.width != width || layer.height != height) layer.gesture.reset();
    layer.view = gpu;
    layer.width = width;
    layer.height = height;
    layer.revision = bridge.guiRevision;
    layer.stacks.clear();
    layer.badges.clear();
    layer.inset = {};
    auto& gui = *bridge.gui;
    if (!Enabled(bridge, "overlay_when"))
    {
        layer.pressed = false;
        layer.gesture.reset();
        PublishLinks(layer, {});
        PublishPaths(layer, {});
        gui.Frontend().SetImages({});
        return;
    }
    const auto& data = gui.Model().Data();
    const auto scale = std::min(double(width) / gui.Profile().width, double(height) / gui.Profile().height);
    const auto pixels = [&](int value) { return static_cast<int>(std::lround(scale * value)); };
    const auto dimension = [&](const char* key) { return pixels(static_cast<int>(Number(bridge.profile, key, 0, true))); };
    const auto selected = MarkerIdentity(data.Find(Setting(bridge, "marker_selection")));
    const std::unordered_set<std::uint64_t> selection(layer.selection.begin(), layer.selection.end());
    std::vector<desktop::DesktopImage> images;
    const auto* rows = data.FindList(Setting(bridge, "marker_list"));
    auto links = rows ? MarkerLinks(bridge, rows->items, selected) : std::vector<float>{};
    if (const auto projected = rows ? ProjectMarkerStyle(bridge, gpu, height) : std::nullopt)
    {
        const auto& style = *projected;
        const auto location = Setting(bridge, "marker_location");
        const auto symbol = Setting(bridge, "marker_symbol");
        const auto anonymous = Setting(bridge, "marker_anonymous");
        const auto colourField = Setting(bridge, "marker_colour");
        const auto parent = Setting(bridge, "marker_parent");
        const auto status = Setting(bridge, "marker_status");
        const auto visibility = Setting(bridge, "marker_visible");
        const auto selectedTint = VertexTint(Number(bridge.profile, "marker_selected_colour", 0, true));
        const auto subordinateTint = VertexTint(Number(bridge.profile, "marker_subordinate_colour", 0, true));
        struct Member
        {
            const OverlayRow* row;
            std::uint32_t order;
        };
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<Member>> groups;
        std::unordered_set<std::uint32_t> selectable;
        std::map<std::uint64_t, std::uint64_t> parents;
        std::map<std::string, std::string> icons;
        const auto append = [&](const auto& list, bool interactive) {
            for (const auto& row : list.items)
            {
                const auto source = IntegerValue(row.Find(location));
                if (source <= 0 || source > UINT32_MAX || !row.id) continue;
                const auto found = bridge.denseBySource.find(static_cast<std::uint32_t>(source));
                if (found == bridge.denseBySource.end()) continue;
                if (interactive)
                {
                    if (!visibility.empty() && !IntegerValue(row.Find(visibility))) continue;
                    selectable.insert(found->second);
                    if (selected)
                        if (const auto id = MarkerIdentity(row.Find(parent))) parents.emplace(row.id, id);
                }
                else if (selectable.count(found->second)) continue;
                const auto kind = MarkerClass(bridge, row);
                const auto activity = Number(bridge.profile, ("marker_stack_status." + MarkerText(row, status)).c_str());
                const auto band = Number(bridge.profile, ("marker_stack_class." + kind).c_str(), activity);
                const auto order = Number(bridge.profile, ("marker_order." + kind).c_str(), UINT32_MAX);
                groups[{band, found->second}].push_back({&row, order});
            }
        };
        append(*rows, true);
        const auto passive = Setting(bridge, "marker_passive_list");
        if (!passive.empty())
        {
            if (const auto* other = data.FindList(passive)) append(*other, false);
        }
        const MarkerViewport viewport(style, gpu, width, height);
        for (auto& [place, stack] : groups)
        {
            const auto dense = place.second;
            double longitude = 0, latitude = 0;
            int horizontal = 0, vertical = 0;
            if (!bridge.centroids.Find(dense, longitude, latitude)) continue;
            const auto band = std::to_string(place.first);
            MapOverlay::Stack hit{};
            hit.east = MarkerMilli(bridge, "marker_east_milli." + band);
            hit.north = MarkerMilli(bridge, "marker_north_milli." + band);
            longitude += hit.east / bridge.raster.width;
            latitude -= hit.north / bridge.raster.height;
            if (!viewport.Project(bridge, longitude, latitude, horizontal, vertical)) continue;
            std::sort(stack.begin(), stack.end(), [](const Member& left, const Member& right) {
                return std::tie(left.order, left.row->id) < std::tie(right.order, right.row->id);
            });
            std::size_t cursor = 0;
            if (selectable.count(dense))
            {
                hit.rows.reserve(stack.size());
                for (const auto& member : stack)
                {
                    if (member.row->id == selected || (selection.count(member.row->id) && !selection.count(stack[cursor].row->id)))
                        cursor = hit.rows.size();
                    hit.rows.push_back(member.row->id);
                }
            }
            const bool hiddenType = hit.rows.empty() && MarkerText(*stack.front().row, symbol) == anonymous;
            const auto drawn = hiddenType ? std::size_t{1} : std::min(stack.size(), style.limit);
            for (std::size_t index = 0; index < drawn; ++index)
            {
                const auto* active = stack[(cursor + drawn - index - 1) % stack.size()].row;
                const bool topmost = index + 1 == drawn;
                const bool ranked = !MarkerClass(bridge, *active).empty();
                const int frame = ranked ? MarkerFrame(bridge, *active) : style.referenceFrame;
                const bool validFrame = ranked && frame >= 0 && frame < style.frames;
                const auto rect = MarkerRect(style, horizontal, vertical, index, validFrame ? frame : style.referenceFrame);
                if (rect.x >= width || rect.y >= height || rect.x + rect.width <= 0 || rect.y + rect.height <= 0) continue;
                const auto* colour = active->Find(colourField);
                const auto tint = colour ? VertexTint(static_cast<std::uint32_t>(IntegerValue(colour))) : 0xFFFFFFFFu;
                images.push_back({style.base, rect.x, rect.y, rect.width, rect.height, tint, style.mask});
                const auto key = MarkerText(*active, symbol);
                auto [icon, inserted] = icons.try_emplace(key);
                if (inserted) icon->second = MarkerIcon(bridge, style, key);
                images.push_back({icon->second, rect.x, rect.y, rect.width, rect.height});
                if (validFrame)
                    images.push_back({style.ranks, rect.x, rect.y, rect.width, rect.height, 0xFFFFFFFFu, {}, frame, style.frames});
                const bool chosen = selection.count(active->id) != 0;
                if (!hit.rows.empty() && (chosen || MarkerBelowSelection(parents, active->id, selection)))
                    images.push_back({style.mask, rect.x, rect.y, rect.width, rect.height,
                        chosen ? selectedTint : subordinateTint, {}, 0, 1, true});
                if (!topmost) continue;
                hit.rect = rect;
                hit.east -= style.fanWest * index / style.zoom;
                hit.north -= style.fanNorth * index / style.zoom;
                DrawMarkerBadge(bridge, style, *active, rect, images);
                DrawMarkerCaptions(style, *active, rect, images.back());
            }
            if (hit.rect.width > 0 && !hit.rows.empty()) layer.stacks.push_back(std::move(hit));
        }
    }
    PublishLinks(layer, std::move(links));
    PublishPaths(layer, MarkerPaths(bridge, data.FindList(Setting(bridge, "marker_path_list")), selection));
    ProjectBadges(bridge, gpu, images);
    if (!Setting(bridge, "inset_image").empty())
    {
        const auto left = width - dimension("inset_background_right"), top = height - dimension("inset_background_bottom");
        images.push_back({Setting(bridge, "inset_background"), left, top, dimension("inset_background_width"), dimension("inset_background_height")});
        auto& rect = layer.inset;
        rect = {width - dimension("inset_right"), height - dimension("inset_bottom"), dimension("inset_width"), dimension("inset_height")};
        images.push_back({Setting(bridge, "inset_image"), rect.x, rect.y, rect.width, rect.height});
        const int radius = pixels(8);
        images.push_back({Setting(bridge, "inset_cursor"), rect.x + static_cast<int>(camera.lookAtU * rect.width)-radius,
            rect.y + static_cast<int>(camera.lookAtV * rect.height)-radius, 2*radius, 2*radius});
    }
    gui.Frontend().SetImages(std::move(images));
}

void SetMarkerSelection(Bridge& bridge, std::vector<std::uint64_t> ids, bool fromMap)
{
    auto& layer = bridge.overlay;
    auto& gui = *bridge.gui;
    auto& data = gui.Model().Data();
    const auto listKey = Setting(bridge, "marker_selection_list");
    const auto manyKey = Setting(bridge, "marker_selection_many");
    const auto removeKey = Setting(bridge, "marker_selection_remove");
    const auto countKey = Setting(bridge, "marker_selection_count");
    const auto key = Setting(bridge, "marker_selection");
    presentation::gui::GuiListModel model;
    if (ids.size() > 1)
    {
        const auto rows = data.FindList(Setting(bridge, "marker_list"));
        std::unordered_set<std::uint64_t> valid;
        if (rows)
            for (const auto& row : rows->items) valid.insert(row.id);
        ids.erase(std::remove_if(ids.begin(), ids.end(), [&](auto id) {
            if (!valid.erase(id)) return true;
            model.items.push_back({id, {}, {}});
            return false;
        }), ids.end());
        if (ids.size() < 2) model.items.clear();
    }
    const auto* previous = data.FindList(listKey);
    const bool rowsChanged = previous ? *previous != model : !model.empty();
    const auto primary = ids.empty() ? 0 : ids.front();
    const bool changed = layer.selection != ids;
    const bool primaryChanged = MarkerIdentity(data.Find(key)) != primary;
    if (!fromMap && !changed && !rowsChanged && !primaryChanged
        && !MarkerIdentity(data.Find(removeKey)) && data.ResolveBool(manyKey) == (ids.size() > 1)) return;
    if (changed)
    {
        layer.selection = std::move(ids);
        ++layer.selectionRevision;
    }
    if (rowsChanged)
    {
        model.revision = previous ? previous->revision + 1 : 1;
        data.SetList(listKey, std::move(model));
    }
    data.Set(key, std::to_string(primary));
    data.Set(manyKey, layer.selection.size() > 1);
    data.Set(countKey, static_cast<std::int64_t>(layer.selection.size()));
    data.Set(removeKey, std::string("0"));
    if (fromMap) gui.Action(Required(bridge.profile, "marker_select"));
    else gui.Invalidate();
}

void ReconcileMarkerSelection(Bridge& bridge)
{
    const auto key = Setting(bridge, "marker_selection");
    if (key.empty() || Setting(bridge, "marker_selection_list").empty()) return;
    const auto& data = bridge.gui->Model().Data();
    const auto primary = MarkerIdentity(data.Find(key));
    const auto remove = MarkerIdentity(data.Find(Setting(bridge, "marker_selection_remove")));
    auto ids = bridge.overlay.selection;
    if (!primary || ids.empty() || ids.front() != primary || !data.ResolveBool(Setting(bridge, "marker_selection_many")))
    {
        ids.clear();
        if (primary) ids.push_back(primary);
    }
    if (remove) ids.erase(std::remove(ids.begin(), ids.end(), remove), ids.end());
    SetMarkerSelection(bridge, std::move(ids), false);
}

void CompleteMarkerGesture(Bridge& bridge, const MapOverlay::Gesture& gesture, double margin)
{
    const auto& layer = bridge.overlay;
    const auto* current = bridge.gui->Model().Data().FindList(Setting(bridge, "marker_list"));
    if (!current) return;
    std::unordered_map<std::uint64_t, const OverlayRow*> index;
    for (const auto& row : current->items) index.emplace(row.id, &row);
    const auto group = [&](std::uint64_t id) {
        const auto at = index.find(id);
        if (at == index.end()) return 0u;
        return Number(bridge.profile, ("marker_group." + MarkerClass(bridge, *at->second)).c_str());
    };
    std::vector<std::uint64_t> ids;
    if (gesture.append) ids = layer.selection;
    auto family = ids.empty() ? 0u : group(ids.front());
    if (gesture.dragging)
    {
        const auto& box = gesture.box;
        std::map<std::uint32_t, std::vector<std::uint64_t>> candidates;
        const auto location = Setting(bridge, "marker_location");
        for (const auto& row : current->items)
        {
            const auto kind = group(row.id);
            if (!kind || (family && family != kind)) continue;
            const auto source = IntegerValue(row.Find(location));
            if (source <= 0 || source > UINT32_MAX) continue;
            const auto found = bridge.denseBySource.find(static_cast<std::uint32_t>(source));
            double longitude = 0, latitude = 0;
            int centreX = 0, centreY = 0;
            if (found == bridge.denseBySource.end() || !bridge.centroids.Find(found->second, longitude, latitude)
                || !ScreenPoint(bridge, *layer.view, longitude, latitude, layer.width, layer.height, centreX, centreY)) continue;
            if (centreX >= box.x - margin && centreX <= box.x + box.width + margin
                && centreY >= box.y - margin && centreY <= box.y + box.height + margin) candidates[kind].push_back(row.id);
        }
        if (!candidates.empty())
        {
            auto& chosen = candidates.begin()->second;
            std::unordered_set<std::uint64_t> taken(ids.begin(), ids.end());
            for (const auto id : chosen) if (taken.insert(id).second) ids.push_back(id);
            family = candidates.begin()->first;
        }
    }
    else
    {
        const auto kind = group(gesture.pressed);
        if (!kind || (family && family != kind)) return;
        family = kind;
        const auto found = std::find(ids.begin(), ids.end(), gesture.pressed);
        if (found == ids.end()) ids.push_back(gesture.pressed);
        else ids.erase(found);
    }
    if (gesture.descend && !gesture.dragging && !gesture.append && !ids.empty())
    {
        const auto parent = Setting(bridge, "marker_parent");
        std::multimap<std::uint64_t, std::uint64_t> children;
        for (const auto& row : current->items)
            if (auto id = MarkerIdentity(row.Find(parent)); id && group(row.id) == family) children.emplace(id, row.id);
        std::unordered_set<std::uint64_t> taken(ids.begin(), ids.end());
        for (std::size_t cursor = 0; cursor < ids.size(); ++cursor)
        {
            const auto [first, last] = children.equal_range(ids[cursor]);
            for (auto child = first; child != last; ++child)
                if (taken.insert(child->second).second) ids.push_back(child->second);
        }
    }
    SetMarkerSelection(bridge, std::move(ids), true);
}

void OverlayPointer(Bridge& bridge, int horizontal, int vertical, std::uint32_t flags, double wheel, std::uint32_t& consumed)
{
    auto& layer = bridge.overlay;
    const auto modifiers = flags & 0x300u;
    flags &= ~0x300u;
    if (flags == DILLEN_GUI_RELEASE && layer.pressed)
    {
        layer.pressed = false;
        consumed = 1;
        return;
    }
    if (flags == DILLEN_GUI_PRESS || flags == DILLEN_GUI_SECONDARY_PRESS || wheel != 0) layer.gesture.reset();
    if (wheel != 0 || !layer.view || !Enabled(bridge, "overlay_when"))
    {
        layer.gesture.reset();
        return;
    }
    if (layer.gesture && (flags == DILLEN_GUI_DRAG || flags == DILLEN_GUI_RELEASE))
    {
        auto& gesture = *layer.gesture;
        const auto zoom = MarkerScale(bridge, *layer.view, layer.height);
        if (zoom <= 0 || !Enabled(bridge, "marker_box_when"))
        {
            layer.gesture.reset();
            consumed = 1;
            return;
        }
        const int distanceX = std::abs(horizontal - gesture.startX), distanceY = std::abs(vertical - gesture.startY);
        if (std::hypot(distanceX, distanceY) >= zoom * Number(bridge.profile, "marker_drag_threshold", 0, true))
            gesture.dragging = true;
        if (gesture.dragging)
            gesture.box = {std::min(horizontal, gesture.startX), std::min(vertical, gesture.startY), distanceX, distanceY};
        const bool take = gesture.dragging || gesture.pressed;
        if (take) consumed = 1;
        if (flags == DILLEN_GUI_RELEASE)
        {
            const auto completed = gesture;
            layer.gesture.reset();
            if (take) CompleteMarkerGesture(bridge, completed, zoom * Number(bridge.profile, "marker_box_margin", 0, true));
        }
        return;
    }
    if (consumed) return;
    const auto inside = [&](const presentation::gui::GuiRect& rect) {
        return horizontal >= rect.x && horizontal < rect.x + rect.width && vertical >= rect.y && vertical < rect.y + rect.height;
    };
    if (inside(layer.inset))
    {
        consumed = 1;
        if (flags == DILLEN_GUI_PRESS || (layer.pressed && flags == DILLEN_GUI_DRAG))
        {
            layer.pressed = true;
            Centre(bridge, (horizontal - layer.inset.x + 0.5) / layer.inset.width,
                (vertical - layer.inset.y + 0.5) / layer.inset.height);
        }
        return;
    }
    if (flags != DILLEN_GUI_PRESS) return;
    for (auto hit = layer.badges.rbegin(); hit != layer.badges.rend(); ++hit)
    {
        if (std::hypot(horizontal - hit->centreX, vertical - hit->centreY) > hit->radius) continue;
        auto& gui = *bridge.gui;
        auto& data = gui.Model().Data();
        const auto* rows = data.FindList(Setting(bridge, "badge_list"));
        if (!rows || std::none_of(rows->items.begin(), rows->items.end(), [&](const OverlayRow& row) {
            return row.id == hit->id && VisibleBadge(row, Setting(bridge, "badge_visible"));
        })) continue;
        data.Set(Required(bridge.profile, "badge_selected"), std::to_string(hit->id));
        gui.Action(Required(bridge.profile, "badge_select"));
        consumed = 1;
        layer.pressed = true;
        return;
    }
    if (!Enabled(bridge, "marker_box_when")) return;
    layer.gesture = MapOverlay::Gesture{horizontal, vertical, 0, (modifiers & 0x100u) != 0, (modifiers & 0x200u) != 0};
    for (auto stack = layer.stacks.rbegin(); stack != layer.stacks.rend(); ++stack)
    {
        if (!inside(stack->rect) || stack->rows.empty()) continue;
        consumed = 1;
        const auto current = layer.gesture->append || layer.selection.size() != 1 ? stack->rows.end()
            : std::find(stack->rows.begin(), stack->rows.end(), layer.selection.front());
        const auto next = current == stack->rows.end() || std::next(current) == stack->rows.end() ? stack->rows.begin() : std::next(current);
        layer.gesture->pressed = *next;
        return;
    }
}

void SyncGui(Bridge& bridge)
{
    if (!bridge.gui || !bridge.gui->Available()) return;
    bridge.gui->Refresh();
    if (bridge.guiRevision == bridge.gui->DataRevision()) return;
    ReconcileMarkerSelection(bridge);
    bridge.gui->Refresh();
    if (bridge.declared && bridge.declared->Session())
    {
        const auto mode = bridge.gui->Mode();
        const auto snapshot = bridge.declared->Session()->Runtime().AcquireQuerySnapshot();
        if (!snapshot || bridge.mapSnapshot.lock() != snapshot || bridge.publication != snapshot->Publication()
            || bridge.mapWorldRevision != snapshot->Revision() || bridge.mapTick != snapshot->Tick()
            || (mode && *mode != bridge.currentMode))
            Refresh(bridge, mode ? mode->c_str() : nullptr);
        UpdateVision(bridge);
        ApplyFocus(bridge);
        if (const auto source = bridge.gui->SelectedSource())
        {
            const auto found = bridge.denseBySource.find(*source);
            const auto dense = found == bridge.denseBySource.end() ? 0u : found->second;
            if (bridge.selected != dense) { bridge.selected = dense; ++bridge.revision; }
        }
    }
    else
    {
        ClearPublishedMap(bridge);
    }
    bridge.guiRevision = bridge.gui->DataRevision();
}

void InvalidateGui(Bridge& bridge)
{
    if (bridge.gui) bridge.gui->Invalidate();
}

void BindCamera(Bridge& bridge, map_native::GuiSession& gui)
{
    const auto reference = bridge.profile.properties.find("camera");
    if (reference == bridge.profile.properties.end()) return;
    const auto& query = reference->second;
    const auto field = [&](const char* name, auto type) {
        const auto* raw = gui.Model().PublishedValue(query, name);
        const auto* value = raw ? std::get_if<decltype(type)>(&raw->data) : nullptr;
        if (!value) throw std::runtime_error("Missing or invalid camera setting: " + query + "." + name);
        return *value;
    };
    const auto scale = field("unit_scale", std::int64_t{});
    if (scale <= 0 || field("projection_asset", std::string{}) != bridge.rasterAsset.canonicalName)
        throw std::runtime_error("Invalid camera scale or projection asset: " + query);
    const auto read = [&](const char* name) {
        return static_cast<double>(field(name, std::int64_t{})) / static_cast<double>(scale);
    };
    presentation::MapCameraLimits limits;
    limits.nearDistance = read("near_distance");
    limits.farDistance = read("far_distance");
    limits.equatorialBandDegrees = read("equatorial_band_degrees");
    limits.flatBelowBend = read("flat_below_bend");
    limits.globeAboveBend = read("globe_above_bend");
    limits.rotateRadiansPerPixel = read("rotate_radians_per_pixel");
    limits.panPerPixel = read("pan_per_pixel");
    limits.zoomStep = read("zoom_step");
    presentation::MapCamera initial;
    initial.lookAtU = read("look_at_u");
    initial.lookAtV = read("look_at_v");
    initial.distance = read("distance");
    initial.bend = read("bend");
    initial.orientationLocked = field("orientation_locked", false);
    initial.orientationV = read("orientation_v");
    std::string message;
    if (!presentation::ValidateMapCameraSettings(limits, initial, &message))
        throw std::runtime_error(query + ": " + message);
    bridge.camera.Limits() = limits;
    bridge.camera.Reset(initial);
}

std::unique_ptr<MapCaptions> BindCaptions(Bridge& bridge, map_native::GuiSession& gui, const std::vector<Asset>& assets)
{
    if (!bridge.declared->Session()) return {};
    auto captions = std::make_unique<MapCaptions>();
    captions->layer.Bind(assets, *bridge.declared->Session(),
        [&](std::string_view key) { return gui.Model().Localize(key); });
    for (const auto& [source, text] : captions->layer.labels)
    {
        const auto found = bridge.denseBySource.find(source);
        double longitude = 0, latitude = 0;
        if (found != bridge.denseBySource.end() && bridge.centroids.Find(found->second, longitude, latitude))
            captions->anchors.push_back({longitude, latitude, text});
    }
    if (captions->anchors.empty()) return {};
    if (std::getenv("DILLEN_DESKTOP_PROFILE"))
        std::clog << "DILLEN_MAP_LABELS anchors=" << captions->anchors.size() << std::endl;
    return captions;
}

bool RefreshAreas(Bridge& bridge, const std::string& query)
{
    using Value = kernel::MechanismValue;
    auto& labels = bridge.areas;
    const auto& model = bridge.gui->Model();
    const auto* published = model.PublishedValue(query);
    if (!published)
    {
        labels.snapshot.reset();
        labels.runs.clear();
        return true;
    }
    if (labels.snapshot && *labels.snapshot == *published) return false;
    const auto denseCells = [&](const Value& list) {
        map_native::AreaLayout::Cells cells;
        for (const auto& source : std::get<Value::List>(list.data))
        {
            const auto code = std::get<std::int64_t>(source.data);
            if (code <= 0 || code > UINT32_MAX) continue;
            const auto found = bridge.denseBySource.find(static_cast<std::uint32_t>(code));
            if (found != bridge.denseBySource.end()) cells.push_back(found->second);
        }
        return cells;
    };
    const auto& data = std::get<Value::Object>(published->data);
    const auto* previous = labels.snapshot ? std::get_if<Value::Object>(&labels.snapshot->data) : nullptr;
    const bool terrainChanged = !previous || previous->at("water") != data.at("water") || previous->at("blocked") != data.at("blocked");
    if (terrainChanged)
        labels.layout.Bind(bridge.raster, denseCells(data.at("water")), denseCells(data.at("blocked")));
    std::map<std::string, AreaCaptions::Run> fresh;
    for (const auto& area : std::get<Value::List>(data.at("areas").data))
    {
        const auto& fields = std::get<Value::Object>(area.data);
        const auto& key = std::get<std::string>(fields.at("key").data);
        const auto& styles = std::get<Value::List>(fields.at("styles").data);
        const auto anchors = denseCells(fields.at("anchors"));
        if (anchors.empty()) continue;
        AreaCaptions::Run run;
        run.text = model.Localize(key);
        if (run.text.empty()) continue;
        if (!styles.empty()) run.font = Setting(bridge, "area_font." + std::get<std::string>(styles.at(0).data));
        if (run.font.empty()) run.font = Setting(bridge, "area_font.default");
        run.cells = labels.layout.Connected(anchors.front(), denseCells(fields.at("members")), bridge.areaLinks);
        const auto old = labels.runs.find(key);
        if (!terrainChanged && old != labels.runs.end() && old->second.cells == run.cells
            && old->second.font == run.font && old->second.text == run.text)
            run.glyphs = std::move(old->second.glyphs);
        else
            run.glyphs = labels.layout.Lay(run.cells, bridge.gui->Frontend().BitmapRun(run.font, run.text));
        fresh.emplace(key, std::move(run));
    }
    labels.runs.swap(fresh);
    labels.snapshot = *published;
    if (std::getenv("DILLEN_DESKTOP_PROFILE"))
        std::clog << "DILLEN_MAP_AREAS regions=" << labels.runs.size() << " placed="
            << std::count_if(labels.runs.begin(), labels.runs.end(), [](const auto& entry) { return !entry.second.glyphs.empty(); }) << std::endl;
    return true;
}

void ProjectAreas(Bridge& bridge, std::uint32_t width, std::uint32_t height)
{
    if (!bridge.gui || !bridge.gui->Available() || !width || !height || width > 32768 || height > 32768) return;
    const auto query = Setting(bridge, "area_query");
    if (query.empty()) return;
    auto& labels = bridge.areas;
    const auto& camera = bridge.camera.Camera();
    const auto gpu = presentation::BuildMapCameraGpuState(bridge.projection, camera, width, height);
    const auto& matrix = gpu.viewProjection;
    const auto altitude = MapAltitude(bridge, MarkerScale(bridge, gpu, height), height);
    if (altitude <= Number(bridge.profile, "area_above", 0, true) || !Enabled(bridge, "area_when"))
    {
        if (labels.previous) bridge.gui->Frontend().SetOrientedGlyphs({});
        labels.previous.reset();
        return;
    }
    const bool changed = (!labels.snapshot || labels.revision != bridge.guiRevision) && RefreshAreas(bridge, query);
    labels.revision = bridge.guiRevision;
    if (!changed && labels.previous && labels.previous->bend == gpu.bend && labels.previous->mapOffset == gpu.mapOffset
        && labels.previous->viewProjection == matrix && labels.width == width && labels.height == height) return;
    using Point = std::complex<double>;
    std::vector<desktop::DesktopOrientedGlyph> glyphs;
    for (const auto& entry : labels.runs)
        for (const auto& glyph : entry.second.glyphs)
        {
            const double longitude = (glyph.centre.real() + 0.5) / bridge.raster.width;
            const double latitude = 1 - (glyph.centre.imag() + 0.5) / bridge.raster.height;
            const double grid = presentation::WrapMapLongitude(longitude - camera.lookAtU + 0.5);
            const auto project = [&](Point delta) {
                const auto point = presentation::ProjectMapPoint(bridge.projection, grid + delta.real() / bridge.raster.width,
                    latitude - delta.imag() / bridge.raster.height, camera.bend);
                const auto clip = [&](int row) {
                    return matrix[row] * point.x + matrix[row + 4] * point.y + matrix[row + 8] * point.z + matrix[row + 12];
                };
                const auto depth = clip(3);
                if (depth <= 0 || std::abs(clip(2)) > depth) return Point{-1e8, -1e8};
                return Point{(1 + clip(0) / depth) * width * 0.5, (1 - clip(1) / depth) * height * 0.5};
            };
            const auto centre = project({});
            if (centre.real() < 0 || centre.real() >= width || centre.imag() < 0 || centre.imag() >= height) continue;
            const auto along = project(glyph.tangent) - centre;
            const auto down = project(glyph.tangent * Point(0, -1)) - centre;
            const double area = std::imag(std::conj(along) * down);
            const double size = std::abs(along);
            if (area <= 0 || size <= 0 || size > width || std::abs(down) > height) continue;
            glyphs.push_back({glyph.texture, glyph.source, centre.real(), centre.imag(),
                static_cast<float>(std::arg(along) * 180 / std::acos(-1.0)), static_cast<float>(size), static_cast<float>(area / size)});
        }
    bridge.gui->Frontend().SetOrientedGlyphs(std::move(glyphs));
    labels.width = width;
    labels.height = height;
    labels.previous = gpu;
}

void ProjectCaptions(Bridge& bridge, std::uint32_t width, std::uint32_t height)
{
    if (!bridge.captions || !width || !height || width > 32768 || height > 32768) return;
    auto& captions = *bridge.captions;
    auto& layer = captions.layer;
    const auto& camera = bridge.camera.Camera();
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    auto* session = bridge.declared->Session();
    const double opacity = session ? layer.Opacity(*session, camera.distance, now) : 0;
    if (opacity <= 0)
    {
        if (!captions.previous) return;
        captions.visible.clear();
        captions.previous.reset();
    }
    else
    {
        const auto gpu = presentation::BuildMapCameraGpuState(bridge.projection, camera, width, height);
        const auto& matrix = gpu.viewProjection;
        if (!captions.previous || width != captions.width || height != captions.height
            || gpu.bend != captions.previous->bend || gpu.mapOffset != captions.previous->mapOffset
            || matrix != captions.previous->viewProjection)
        {
            captions.visible.clear();
            for (const auto& anchor : captions.anchors)
            {
                int horizontal = 0, vertical = 0;
                if (ScreenPoint(bridge, gpu, anchor.longitude, anchor.latitude, width, height, horizontal, vertical))
                    captions.visible.push_back({horizontal, vertical, anchor.text});
            }
            captions.previous = gpu;
            captions.width = width;
            captions.height = height;
        }
        else if (opacity == captions.opacity) return;
    }
    captions.opacity = opacity;
    bridge.gui->Frontend().SetLabels(captions.visible, layer.font, layer.fallbackFont, layer.pixels, layer.padding,
                                     layer.maxLabels, layer.placeholderX, layer.placeholderY, opacity);
}

bool MapOperation(Bridge& bridge, const std::string& operation,
    const presentation::gui::GuiActionContext& action, std::string& message)
{
    const auto parameter = [&](const char* key) {
        const auto value = action.parameters.find(key);
        return value == action.parameters.end() ? std::string{} : value->second;
    };
    if (operation == "cycle_view" && parameter("view") == "map")
    {
        const auto current = bridge.modes.Find(bridge.currentMode);
        if (current >= bridge.modes.Count()) { message = "Current map mode is unavailable"; return false; }
        const auto& next = bridge.modes.Mode((current + 1) % bridge.modes.Count()).id;
        Refresh(bridge, next.c_str());
        bridge.gui->SetMode(next);
        return true;
    }
    if (operation == "focus")
    {
        const auto* value = bridge.gui->Model().PublishedValue(parameter("entity_source"));
        const auto* ref = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
        if (ref && ref->kind == kernel::MechanismReferenceKind::Entity && ref->value)
        {
            const auto found = std::find(bridge.entities.begin(), bridge.entities.end(), ref->value);
            double longitude = 0, latitude = 0;
            if (found != bridge.entities.end() && bridge.centroids.Find(
                static_cast<std::uint32_t>(found - bridge.entities.begin()), longitude, latitude))
            {
                auto camera = bridge.camera.Camera();
                camera.lookAtU = longitude;
                camera.lookAtV = latitude;
                bridge.camera.Reset(camera);
                return true;
            }
        }
        message = "Map focus requires a currently published and located entity";
        return false;
    }
    message = "Unsupported map host operation: " + operation;
    return false;
}

} // namespace

extern "C" {

std::uint32_t DILLEN_MAP_CALL dillen_map_abi_version(void) { return kAbi; }

dillen_map_handle DILLEN_MAP_CALL dillen_map_create(void)
{
    try { creationError.clear(); return new Bridge(); }
    catch (const std::exception& failure) { SetError(nullptr, failure.what()); }
    catch (...) { SetError(nullptr, "Cannot create native map bridge"); }
    return nullptr;
}

void DILLEN_MAP_CALL dillen_map_destroy(dillen_map_handle handle)
{
    try { delete static_cast<Bridge*>(handle); }
    catch (...) { SetError(nullptr, "Native map destruction failed"); }
}

const char* DILLEN_MAP_CALL dillen_map_error(dillen_map_handle handle)
{
    return handle ? static_cast<Bridge*>(handle)->error.c_str() : creationError.c_str();
}

std::int32_t DILLEN_MAP_CALL dillen_map_prepare(dillen_map_handle handle,
    const char* session_path, const char* content_root)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!session_path || !*session_path) throw std::runtime_error("Session path is empty");
        const auto path = std::filesystem::absolute(std::filesystem::u8path(session_path));
        auto candidate = std::make_unique<Bridge>();
        candidate->declared = std::make_unique<host::DeclaredSession>();
        candidate->sessionPath = path;
        host::StandaloneSessionReport report;
        if (!candidate->declared->Prepare(path, report)) throw std::runtime_error(Report(report));
        candidate->contentRoot = path.parent_path();
        if (content_root && *content_root)
            candidate->contentRoot = std::filesystem::absolute(std::filesystem::u8path(content_root));
        else
            for (const auto& asset : candidate->declared->PresentationAssets())
                if (asset.kind == "desktop_view")
                {
                    const auto root = asset.properties.find("content_root");
                    if (root == asset.properties.end() || root->second.empty()) continue;
                    const auto relative = std::filesystem::u8path(root->second);
                    if (relative.has_root_path()) throw std::runtime_error("desktop_view.content_root must be relative to the session");
                    candidate->contentRoot = path.parent_path() / relative;
                }
        candidate->contentRoot = std::filesystem::weakly_canonical(candidate->contentRoot);
        LoadStatic(*candidate);
        candidate->metadata = Metadata(*candidate);
        bridge.gui.reset();
        bridge = std::move(*candidate);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_select(dillen_map_handle handle,
    std::int32_t year, std::int32_t month, std::int32_t day)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!bridge.prepared || !bridge.declared) throw std::runtime_error("Prepare a session before selecting a world");
        std::optional<parser::NativeStateDate> date;
        if (year != 0 || month != 0 || day != 0)
        {
            if (year < 0 || month < 1 || month > 12 || day < 1 || day > 31)
                throw std::runtime_error("Invalid selected date");
            date = parser::NativeStateDate{static_cast<std::uint32_t>(year), static_cast<std::uint32_t>(month), static_cast<std::uint32_t>(day)};
        }
        else
        {
            for (const auto& asset : bridge.declared->PresentationAssets())
            {
                if (asset.kind != "desktop_view") continue;
                const auto initial = asset.properties.find("initial_date");
                if (initial == asset.properties.end() || initial->second.empty()) continue;
                if (date || !parser::ParseNativeStateDate(initial->second, date.emplace()))
                    throw std::runtime_error("Invalid or ambiguous desktop_view.initial_date");
            }
        }
        host::StandaloneSessionReport report;
        const auto started = std::chrono::steady_clock::now();
        const bool profiling = std::getenv("DILLEN_DESKTOP_PROFILE") != nullptr;
        const auto phase = [&](const std::string& stage) {
            if (profiling) std::clog << "DILLEN_MAP_SELECT elapsed_ms="
                << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()
                << " stage=" << stage << std::endl;
        };
        if (!bridge.declared->Select(date, report, phase)) throw std::runtime_error(Report(report));
        phase("preview");
        Refresh(bridge, nullptr);
        bridge.metadata = Metadata(bridge);
        phase("published");
        InvalidateGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_begin(dillen_map_handle handle)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!bridge.declared) throw std::runtime_error("No prepared session");
        host::StandaloneSessionReport report;
        if (!bridge.declared->Begin(report)) throw std::runtime_error(Report(report));
        Refresh(bridge, nullptr);
        bridge.metadata = Metadata(bridge);
        InvalidateGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_set_paused(dillen_map_handle handle, std::uint32_t paused)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!bridge.declared) throw std::runtime_error("No prepared session");
        bridge.declared->SetPaused(paused != 0);
        InvalidateGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_advance(dillen_map_handle handle,
    std::uint64_t ticks, std::uint64_t* completed)
{
    if (completed) *completed = 0;
    return Call(handle, [&](Bridge& bridge) {
        if (!completed) throw std::runtime_error("Completed tick output is null");
        if (!bridge.declared) throw std::runtime_error("No prepared session");
        std::string message;
        if (!bridge.declared->Advance(ticks, *completed, message)) throw std::runtime_error(message);
        if (*completed) Refresh(bridge, nullptr);
        if (*completed) InvalidateGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_refresh(dillen_map_handle handle, const char* mode_id)
{
    return Call(handle, [&](Bridge& bridge) {
        Refresh(bridge, mode_id);
        bridge.metadata = Metadata(bridge);
        if (mode_id && *mode_id && bridge.gui) bridge.gui->SetMode(mode_id);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_get_info(dillen_map_handle handle, dillen_map_info* output)
{
    return Call(handle, [&](Bridge& bridge) {
        CheckOutput(output);
        *output = {};
        output->struct_size = sizeof(*output);
        output->abi_version = kAbi;
        output->width = bridge.raster.width;
        output->height = bridge.raster.height;
        output->province_count = bridge.raster.provinceCount;
        output->resource_count = static_cast<std::uint32_t>(bridge.resources.size());
        output->mode_count = static_cast<std::uint32_t>(bridge.modes.Count());
        output->selected_dense = bridge.selected;
        output->prepared = bridge.prepared ? 1u : 0u;
        output->world_selected = bridge.declared && bridge.declared->Session() ? 1u : 0u;
        output->begun = bridge.declared && bridge.declared->HasBegun() ? 1u : 0u;
        output->paused = !bridge.declared || bridge.declared->IsPaused() ? 1u : 0u;
        output->publication = bridge.publication;
        output->state_revision = bridge.revision;
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_layer_versions(dillen_map_handle handle,
    std::uint64_t* palette, std::uint64_t* groups, std::uint64_t* mode)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!palette || !groups || !mode) throw std::invalid_argument("Missing map layer revision output");
        *palette = bridge.paletteVersion;
        *groups = bridge.groupVersion;
        *mode = bridge.modeVersion;
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_overlay_state(dillen_map_handle handle,
    std::uint64_t* selection, std::uint64_t* links)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!selection || !links) throw std::invalid_argument("Missing overlay state output");
        *links = bridge.overlay.linksRevision;
        *selection = bridge.gui && bridge.gui->Available()
            ? MarkerIdentity(bridge.gui->Model().Data().Find(Setting(bridge, "marker_selection"))) : 0;
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_overlay_details(dillen_map_handle handle,
    std::uint64_t* paths, std::uint64_t* selection_revision, std::uint32_t* count,
    std::int32_t* left, std::int32_t* top, std::int32_t* width, std::int32_t* height)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!paths || !selection_revision || !count || !left || !top || !width || !height)
            throw std::invalid_argument("Missing overlay details output");
        const auto& layer = bridge.overlay;
        *paths = layer.pathsRevision;
        *selection_revision = layer.selectionRevision;
        *count = static_cast<std::uint32_t>(layer.selection.size());
        const auto box = layer.gesture && layer.gesture->dragging ? layer.gesture->box : presentation::gui::GuiRect{};
        *left = box.x;
        *top = box.y;
        *width = box.width;
        *height = box.height;
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_cancel_gesture(dillen_map_handle handle)
{
    return Call(handle, [&](Bridge& bridge) {
        bridge.overlay.gesture.reset();
        bridge.overlay.pressed = false;
    });
}

const char* DILLEN_MAP_CALL dillen_map_metadata_json(dillen_map_handle handle)
{
    const char* result = nullptr;
    Call(handle, [&](Bridge& bridge) {
        if (bridge.metadata.empty()) bridge.metadata = Metadata(bridge);
        result = bridge.metadata.c_str();
    });
    return result;
}

std::int32_t DILLEN_MAP_CALL dillen_map_get_buffer(dillen_map_handle handle,
    std::uint32_t kind, std::uint32_t resource_index, dillen_map_buffer* output)
{
    return Call(handle, [&](Bridge& bridge) {
        CheckOutput(output);
        switch (kind)
        {
        case DILLEN_MAP_PROVINCE_INDICES: Buffer(bridge.raster.indices, *output, bridge.raster.width, bridge.raster.height); return;
        case DILLEN_MAP_SOURCE_IDS: Buffer(bridge.sources, *output); return;
        case DILLEN_MAP_ENTITY_IDS: Buffer(bridge.entities, *output); return;
        case DILLEN_MAP_PALETTE: Buffer(bridge.palette, *output); return;
        case DILLEN_MAP_PATTERN_PALETTE: Buffer(bridge.pattern, *output); return;
        case DILLEN_MAP_VISIBILITY: Buffer(bridge.vision, *output); return;
        case DILLEN_MAP_OVERLAY_LINKS: Buffer(bridge.overlay.links, *output); return;
        case DILLEN_MAP_OVERLAY_PATHS: Buffer(bridge.overlay.paths, *output); return;
        case DILLEN_MAP_BOUNDARY_GROUPS: Buffer(bridge.groups, *output); return;
        default: break;
        }
        auto& resource = bridge.ResourceAt(resource_index);
        if (kind != resource.bufferKind || kind == 0)
            throw std::runtime_error("Requested buffer kind does not match this map resource");
        if (kind == DILLEN_MAP_BYTE_RESOURCE)
        {
            if (!resource.raster)
            {
                auto decoded = presentation::LoadMapByteRaster(resource.asset);
                if (!decoded) throw std::runtime_error(resource.asset.canonicalName + ": " + decoded.message);
                resource.raster = std::move(decoded);
            }
            Buffer(resource.raster->values, *output, resource.raster->width, resource.raster->height);
        }
        else if (kind == DILLEN_MAP_TEXTURE_RESOURCE)
        {
            if (!resource.texture)
            {
                auto decoded = presentation::LoadMapTexture(resource.asset);
                if (!decoded) throw std::runtime_error(resource.asset.canonicalName + ": " + decoded.message);
                resource.texture = std::move(decoded);
            }
            const auto& texture = *resource.texture;
            const auto layers = texture.gridColumns && texture.gridRows ? texture.gridColumns * texture.gridRows : 1;
            Buffer(texture.rgba, *output, texture.width, texture.height, layers);
        }
        else if (kind == DILLEN_MAP_RAW_RESOURCE)
        {
            if (!resource.raw) resource.raw = ReadPayload(resource.asset);
            Buffer(*resource.raw, *output);
        }
        else throw std::runtime_error("Unknown map buffer kind");
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_release_resource(dillen_map_handle handle, std::uint32_t resource_index)
{
    return Call(handle, [&](Bridge& bridge) {
        auto& resource = bridge.ResourceAt(resource_index);
        resource.raster.reset(); resource.texture.reset(); resource.raw.reset();
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_camera_configure(dillen_map_handle handle,
    std::uint32_t width, std::uint32_t height)
{
    return Call(handle, [&](Bridge& bridge) {
        if (bridge.prepared) throw std::runtime_error("A prepared map owns its projection dimensions");
        if (!width || !height) throw std::runtime_error("Invalid map projection dimensions");
        bridge.projection = {width, height};
        bridge.camera = presentation::MapCameraController(bridge.projection);
        bridge.camera.Reset({});
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_camera_reset(dillen_map_handle handle,
    double u, double v, double distance, double bend)
{
    return Call(handle, [&](Bridge& bridge) {
        Finite(u); Finite(v); Finite(distance); Finite(bend);
        if (distance <= 0 || bend < 0 || bend > 1 || v < 0 || v > 1)
            throw std::runtime_error("Invalid map camera state");
        presentation::MapCamera state;
        state.lookAtU = u; state.lookAtV = v; state.distance = distance; state.bend = bend;
        bridge.camera.Reset(state);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_camera_drag(dillen_map_handle handle, double dx, double dy)
{
    return Call(handle, [&](Bridge& bridge) { Finite(dx); Finite(dy); bridge.camera.Drag(dx, dy); });
}

std::int32_t DILLEN_MAP_CALL dillen_map_camera_zoom(dillen_map_handle handle, double notches, std::uint32_t anchor_dense)
{
    return Call(handle, [&](Bridge& bridge) {
        Finite(notches);
        double u = 0, v = 0;
        const bool anchored = bridge.centroids.Find(anchor_dense, u, v);
        bridge.camera.Zoom(notches, anchored, u, v);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_camera_pan(dillen_map_handle handle, double du, double dv)
{
    return Call(handle, [&](Bridge& bridge) { Finite(du); Finite(dv); bridge.camera.Pan(du, dv); });
}

std::int32_t DILLEN_MAP_CALL dillen_map_camera_bend(dillen_map_handle handle, double value, std::uint32_t relative)
{
    return Call(handle, [&](Bridge& bridge) {
        Finite(value);
        if (!(relative ? bridge.camera.NudgeBend(value) : bridge.camera.SetBend(value)))
            throw std::runtime_error("The camera's equatorial band prevents further flattening here");
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_get_camera(dillen_map_handle handle,
    std::uint32_t viewport_width, std::uint32_t viewport_height, dillen_map_camera_state* output)
{
    return Call(handle, [&](Bridge& bridge) {
        CheckOutput(output);
        if (!viewport_width || !viewport_height) throw std::runtime_error("Camera viewport has no area");
        const auto& camera = bridge.camera.Camera();
        const auto view = presentation::BuildMapViewMatrix(bridge.projection, presentation::CameraInGridSpace(camera));
        const auto gpu = presentation::BuildMapCameraGpuState(bridge.projection, camera, viewport_width, viewport_height);
        *output = {};
        output->struct_size = sizeof(*output);
        output->abi_version = kAbi;
        output->look_at_u = camera.lookAtU; output->look_at_v = camera.lookAtV;
        output->distance = camera.distance; output->bend = camera.bend;
        output->orientation_v = camera.orientationV;
        output->map_aspect = bridge.projection.Aspect();
        output->map_offset = presentation::WrapMapLongitude(camera.lookAtU - 0.5);
        output->latitude_degrees = bridge.camera.LookAtLatitudeDegrees();
        output->polar_padding = presentation::MapPolarPadding(bridge.projection, camera.bend);
        output->orientation_locked = camera.orientationLocked ? 1u : 0u;
        output->mode = static_cast<std::uint32_t>(bridge.camera.Mode());
        std::copy(view.begin(), view.end(), output->view_row_major);
        std::copy(gpu.viewProjection.begin(), gpu.viewProjection.end(), output->gl_view_projection_column_major);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_project(dillen_map_handle handle,
    double grid_u, double grid_v, double bend, double* position_xyz, double* normal_xyz)
{
    return Call(handle, [&](Bridge& bridge) {
        Finite(grid_u); Finite(grid_v); Finite(bend);
        if (!position_xyz || !normal_xyz) throw std::runtime_error("Map projection output is null");
        const auto point = presentation::ProjectMapPoint(bridge.projection, grid_u, grid_v, bend);
        const auto normal = presentation::MapNormal(bridge.projection, grid_u, grid_v, bend);
        if (!std::isfinite(point.x) || !std::isfinite(point.y) || !std::isfinite(point.z)
            || !std::isfinite(normal.x) || !std::isfinite(normal.y) || !std::isfinite(normal.z))
            throw std::runtime_error("Map projection overflowed for the supplied coordinates");
        position_xyz[0] = point.x; position_xyz[1] = point.y; position_xyz[2] = point.z;
        normal_xyz[0] = normal.x; normal_xyz[1] = normal.y; normal_xyz[2] = normal.z;
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_pick(dillen_map_handle handle,
    std::uint32_t dense_index, std::uint32_t select, dillen_map_pick_result* output)
{
    return Call(handle, [&](Bridge& bridge) {
        CheckOutput(output);
        if (dense_index > bridge.raster.provinceCount) throw std::runtime_error("Picked province index is outside the identity raster");
        *output = {};
        output->struct_size = sizeof(*output);
        output->dense_index = dense_index;
        output->source_id = dense_index < bridge.sources.size() ? bridge.sources[dense_index] : 0;
        output->entity_id = dense_index < bridge.entities.size() ? bridge.entities[dense_index] : 0;
        output->resolved = output->entity_id != 0 ? 1u : 0u;
        bridge.centroids.Find(dense_index, output->centroid_u, output->centroid_v);
        if (select && bridge.selected != dense_index) { bridge.selected = dense_index; ++bridge.revision; }
        if (select && bridge.gui) bridge.gui->SetSelectedSource(output->source_id);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_open(dillen_map_handle handle)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!bridge.prepared || !bridge.declared) throw std::runtime_error("Prepare a session before opening its GUI");
        std::vector<Asset> assets;
        assets.reserve(bridge.declared->PresentationAssets().size());
        for (const auto& asset : bridge.declared->PresentationAssets()) assets.push_back(Located(asset, bridge.contentRoot));
        auto candidate = std::make_unique<map_native::GuiSession>();
        candidate->Open(*bridge.declared, assets, bridge.sessionPath, bridge.contentRoot);
        auto captions = candidate->Available() ? BindCaptions(bridge, *candidate, assets) : nullptr;
        if (candidate->Available())
        {
            BindCamera(bridge, *candidate);
            candidate->Model().SetHostOperation([&bridge](const auto& operation, const auto& action, auto& message) {
                return MapOperation(bridge, operation, action, message);
            });
        }
        bridge.gui = std::move(candidate);
        bridge.captions = std::move(captions);
        bridge.areas = {};
        bridge.guiRevision = 0;
        SyncGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_close(dillen_map_handle handle)
{
    return Call(handle, [&](Bridge& bridge) { bridge.gui.reset(); bridge.captions.reset(); bridge.areas = {}; bridge.overlay = {}; bridge.guiRevision = 0; });
}

const char* DILLEN_MAP_CALL dillen_gui_status(dillen_map_handle handle)
{
    const char* status = nullptr;
    Call(handle, [&](Bridge& bridge) { status = Gui(bridge).Status().c_str(); });
    return status;
}

std::int32_t DILLEN_MAP_CALL dillen_gui_get_info(dillen_map_handle handle, dillen_gui_info* output)
{
    return Call(handle, [&](Bridge& bridge) { CheckOutput(output); Gui(bridge).Info(*output); });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_update(dillen_map_handle handle, double elapsed_seconds)
{
    return Call(handle, [&](Bridge& bridge) {
        Gui(bridge).Update(elapsed_seconds);
        SyncGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_draw(dillen_map_handle handle,
    std::uint32_t width, std::uint32_t height, dillen_gui_frame* output)
{
    return Call(handle, [&](Bridge& bridge) {
        CheckOutput(output);
        SyncGui(bridge);
        ProjectAreas(bridge, width, height);
        ProjectCaptions(bridge, width, height);
        ProjectOverlay(bridge, width, height);
        Gui(bridge).Draw(width, height, *output);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_get_texture(dillen_map_handle handle,
    std::uint32_t texture_id, dillen_gui_texture* output)
{
    return Call(handle, [&](Bridge& bridge) { CheckOutput(output); Gui(bridge).Texture(texture_id, *output); });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_pointer(dillen_map_handle handle,
    std::int32_t x, std::int32_t y, std::uint32_t flags, double wheel, std::uint32_t* consumed)
{
    if (consumed) *consumed = 0;
    return Call(handle, [&](Bridge& bridge) {
        if (!consumed) throw std::runtime_error("GUI consumed output is null");
        Gui(bridge).Pointer(x, y, flags & ~0x300u, wheel, *consumed);
        OverlayPointer(bridge, x, y, flags, wheel, *consumed);
        SyncGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_key_input(dillen_map_handle handle,
    std::uint32_t key, std::uint32_t flags, std::uint32_t scancode, std::uint32_t* consumed)
{
    if (consumed) *consumed = 0;
    return Call(handle, [&](Bridge& bridge) {
        if (!consumed) throw std::runtime_error("GUI consumed output is null");
        Gui(bridge).Key(key, flags, scancode, *consumed);
        SyncGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_text_input(dillen_map_handle handle,
    const char* text, std::uint32_t* consumed)
{
    if (consumed) *consumed = 0;
    return Call(handle, [&](Bridge& bridge) {
        if (!consumed || !text) throw std::runtime_error("GUI text input or consumed output is null");
        Gui(bridge).Text(text, false, 0, 0, *consumed);
        SyncGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_text_editing(dillen_map_handle handle,
    const char* text, std::uint32_t start, std::uint32_t length, std::uint32_t* consumed)
{
    if (consumed) *consumed = 0;
    return Call(handle, [&](Bridge& bridge) {
        if (!consumed || !text) throw std::runtime_error("GUI text input or consumed output is null");
        if (start > INT32_MAX || length > INT32_MAX) throw std::runtime_error("GUI preedit range exceeds its limits");
        Gui(bridge).Text(text, true, static_cast<int>(start), static_cast<int>(length), *consumed);
        SyncGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_secondary_pick(dillen_map_handle handle,
    std::uint32_t dense, std::uint32_t* consumed)
{
    return dillen_gui_secondary_pick_modified(handle, dense, 0, consumed);
}

std::int32_t DILLEN_MAP_CALL dillen_gui_secondary_pick_modified(dillen_map_handle handle,
    std::uint32_t dense, std::uint32_t modifiers, std::uint32_t* consumed)
{
    if (consumed) *consumed = 0;
    return Call(handle, [&](Bridge& bridge) {
        if (!consumed) throw std::runtime_error("GUI consumed output is null");
        SyncGui(bridge);
        if (!dense || dense >= bridge.entities.size() || !bridge.entities[dense] || !bridge.gui
            || !bridge.gui->Available() || !Enabled(bridge, "overlay_when") || !Enabled(bridge, "secondary_when")) return;
        const auto previous = bridge.gui->SelectedSource();
        bridge.gui->SetSelectedSource(bridge.sources.at(dense));
        try
        {
            const bool group = bridge.overlay.selection.size() > 1;
            const bool alternate = (modifiers & 0x200u) && bridge.profile.properties.count("secondary_ctrl_action");
            const char* action = alternate
                ? (group && bridge.profile.properties.count("secondary_ctrl_group_action") ? "secondary_ctrl_group_action" : "secondary_ctrl_action")
                : (group ? "secondary_group_action" : "secondary_action");
            bridge.gui->Action(Required(bridge.profile, action));
            SyncGui(bridge);
            *consumed = 1;
        }
        catch (...)
        {
            bridge.gui->SetSelectedSource(previous.value_or(0));
            throw;
        }
    });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_map_pick(dillen_map_handle handle,
    std::uint32_t dense, std::int32_t x, std::int32_t y, std::uint32_t* consumed)
{
    if (consumed) *consumed = 0;
    return Call(handle, [&](Bridge& bridge) {
        if (!consumed) throw std::runtime_error("GUI consumed output is null");
        if (dense > bridge.raster.provinceCount) throw std::runtime_error("Picked province index is outside the identity raster");
        if (!dense) return;
        if (dense >= bridge.sources.size() || dense >= bridge.entities.size() || !bridge.entities[dense])
            throw std::runtime_error("Picked province has no current Dillen Entity");
        Gui(bridge).Pick(bridge.sources[dense], x, y, *consumed);
        SyncGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_action(dillen_map_handle handle, const char* action)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!action) throw std::runtime_error("GUI action name is null");
        Gui(bridge).Action(action);
        SyncGui(bridge);
    });
}

} // extern "C"
