#include "dillen_map_bridge.h"
#include "dillen_gui_session.hpp"
#ifdef DILLEN_DESKTOP_SMOKE
#include "map_icon_smoke.hpp"
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <locale>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <iterator>
#include "desktop_profile.hpp"
#include "gui_data.hpp"
#include "gui_text_layout.hpp"
#include <utility>
#include <vector>

#include "declared_session.hpp"
#include "desktop_gui.hpp"
#include "desktop_map_projection.hpp"
#include "desktop_model.hpp"
#include "gpu_picking.hpp"
#include "language_syntax.hpp"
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

std::vector<std::uint8_t> ReadPayload(const Asset& asset)
{
    const auto path = std::filesystem::path(asset.source.physicalDirectory) / asset.assetPath;
    std::ifstream input(path, std::ios::binary | std::ios::ate);
    const auto size = input.tellg();
    if (!input || size < 0)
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

struct OverlayBindings
{
    struct Badge
    {
        std::string texture, font;
        double scale = 0;
        int frames = 0;
    };
    std::map<std::string, std::vector<MarkerCaptionStyle>> captions;
    std::map<std::pair<std::string, std::string>, Badge> icons;
    Badge nearBadge, farBadge;
};

struct IconProjection
{
    struct Hit
    {
        double centreX, centreY, radius;
        const presentation::MapModeIcon* source;
    };
    struct Item
    {
        const OverlayBindings::Badge* graphic;
        const presentation::MapModeIcon* source;
        double longitude, latitude, diameter;
        std::int32_t right, down, frame;
    };
    std::shared_ptr<const desktop::DesktopMapProjection::Icons> source;
    std::shared_ptr<const desktop::DesktopMapProjection::IconFrames> frames;
    std::vector<std::pair<std::size_t, const presentation::MapModeIcon*>> animated;
    std::vector<Hit> hits;
    bool shown = false;
    std::vector<Item> items;
    std::vector<std::vector<std::size_t>> bands;
    std::vector<std::size_t> visible;
    std::optional<presentation::MapCameraGpuState> view;
    std::vector<desktop::DesktopImage> images;
    int width = 0, height = 0;
};

struct MapOverlay
{
    IconProjection baseIcons, modeIcons;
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
    struct IconChoice
    {
        std::string graphic;
        std::uint32_t dense;
        std::uint64_t id;
        bool front;
    };
    struct Gesture
    {
        int startX, startY;
        std::uint64_t pressed;
        bool append, descend;
        presentation::gui::GuiRect box{};
        bool dragging = false;
        std::optional<IconChoice> icon{};
    };
    std::optional<Gesture> gesture;
    presentation::gui::GuiRect inset{};
    std::optional<presentation::MapCameraGpuState> view;
    using ListStamps = std::array<std::pair<std::uint64_t, std::size_t>, 4>;
    ListStamps lists{};
    std::uint64_t projectedSelection = 0;
    std::uint64_t primary = 0;
    bool enabled = false;
    bool markersVisible = false;
    std::uint64_t revision = 0;
    int width = 0, height = 0;
    bool pressed = false;
};

struct MapBrush
{
    const Asset* active = nullptr;
    std::optional<kernel::MechanismValue> bands, groups;
    std::vector<std::uint32_t> colours, palette, pattern, selection;
    std::vector<std::vector<std::uint32_t>> clusters;
    std::vector<std::uint32_t> membership;
    std::vector<bool> inside;
    std::tuple<std::uint32_t, std::uint32_t, double, double, double, double, bool, bool, bool, bool, bool,
        std::uint64_t, std::uint64_t> frame;
};

struct Bridge
{
    std::unique_ptr<host::DeclaredSession> declared;
    std::unique_ptr<map_native::GuiSession> gui;
    std::unique_ptr<map_native::GuiSession> preparedGui;
    std::unique_ptr<MapCaptions> captions;
    AreaCaptions areas;
    MapOverlay overlay;
    OverlayBindings overlayBindings;
    bool guiOpen = false;
    std::vector<std::string> modeOrder;
    std::string pendingMode;
    std::filesystem::path contentRoot, sessionPath;
    std::optional<parser::NativeStateDate> initialDate;
    Asset profile, rasterAsset;
    std::vector<Asset> brushes;
    MapBrush brush;
    std::vector<Resource> resources;
    presentation::MapIndexRaster raster;
    std::vector<std::uint64_t> entities;
    desktop::DesktopMapProjector projector;
    std::shared_ptr<const desktop::DesktopMapProjection> projected = std::make_shared<desktop::DesktopMapProjection>();
    std::shared_ptr<const desktop::DesktopMapProjection> cleared = projected;
    const host::StandaloneSession* mapWorld = nullptr;
    std::uint64_t identityRevision = 0;
    map_native::AreaLayout layout;
    std::unordered_map<std::string, std::uint32_t> numbers;
    std::string resourcesJson, mapDigest;
    presentation::ProvinceCentroids centroids;
    using Anchors = std::map<std::string, std::vector<std::optional<presentation::MapModeIcon::Point>>>;
    Anchors anchors;
    presentation::MapProjection projection{1, 1};
    presentation::MapCameraController camera{projection};
    std::string currentMode, metadata, error;
    std::uint32_t selected = 0;
    std::uint64_t publication = 0, revision = 0, guiRevision = 0;
    std::uint64_t mapWorldRevision = 0, mapTick = 0;
    std::uint64_t paletteVersion = 0, visibilityVersion = 0, groupVersion = 0, modeVersion = 0;
    std::weak_ptr<const runtime::WorldQuerySnapshot> mapSnapshot;
    bool prepared = false, hoverEnabled = false;

    std::uint32_t Dense(std::uint32_t source) const
    {
        return source ? projector.Identity().IndexForSource(source) : 0;
    }

    Resource& ResourceAt(std::uint32_t index)
    {
        if (index >= resources.size()) throw std::runtime_error("Map resource index is out of range");
        return resources[index];
    }
};

void ClearPublishedMap(Bridge& bridge) noexcept
{
    if (!bridge.projected->visibility.empty()) ++bridge.visibilityVersion;
    bridge.brush = {};
    bridge.projected = bridge.cleared;
    bridge.overlay.modeIcons = {};
    bridge.overlay.baseIcons = {};
    bridge.projector.ClearPublication();
    bridge.identityRevision = 0;
    bridge.mapWorld = nullptr;
    std::fill(bridge.entities.begin(), bridge.entities.end(), 0);
    bridge.selected = 0;
    bridge.publication = 0;
    bridge.mapSnapshot.reset();
    bridge.areas = {};
    bridge.overlay.view.reset();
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

void LoadResource(Resource& resource)
{
    if (resource.bufferKind == DILLEN_MAP_BYTE_RESOURCE && !resource.raster)
    {
        auto decoded = presentation::LoadMapByteRaster(resource.asset);
        if (!decoded) throw std::runtime_error(resource.asset.canonicalName + ": " + decoded.message);
        resource.raster = std::move(decoded);
    }
    else if (resource.bufferKind == DILLEN_MAP_TEXTURE_RESOURCE && !resource.texture)
    {
        auto decoded = presentation::LoadMapTexture(resource.asset);
        if (!decoded) throw std::runtime_error(resource.asset.canonicalName + ": " + decoded.message);
        resource.texture = std::move(decoded);
    }
    else if (resource.bufferKind == DILLEN_MAP_RAW_RESOURCE && !resource.raw)
        resource.raw = ReadPayload(resource.asset);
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
        else if (candidate.kind == "desktop_map_brush") bridge.brushes.push_back(candidate);
        else if (candidate.kind == "desktop_view")
        {
            const auto initial = candidate.properties.find("initial_date");
            if (initial == candidate.properties.end() || initial->second.empty()) continue;
            if (bridge.initialDate || !parser::ParseNativeStateDate(initial->second, bridge.initialDate.emplace()))
                throw std::runtime_error("Invalid or ambiguous desktop_view.initial_date");
        }
    if (!profile) throw std::runtime_error("No desktop_map presentation asset was declared");
    bridge.profile = Located(*profile, bridge.contentRoot);
    bridge.rasterAsset = Located(FindAsset(assets, Required(*profile, "raster"), "map_index_raster"), bridge.contentRoot);
    std::vector<std::uint8_t> sourcePayload;
    std::string why;
    if (!bridge.projector.Prepare(assets, bridge.contentRoot, why, &sourcePayload)) throw std::runtime_error(why);
    for (const auto& [key, text] : profile->properties)
    {
        std::uint64_t number = 0;
        if (presentation::ParseUnsignedDecimal(text, UINT32_MAX, number))
            bridge.numbers.emplace(key, static_cast<std::uint32_t>(number));
    }
    bridge.raster = presentation::LoadMapIndexRaster(bridge.rasterAsset);
    if (!bridge.raster) throw std::runtime_error(bridge.rasterAsset.canonicalName + ": " + bridge.raster.message);
    if (bridge.raster.provinceCount == 0 || bridge.raster.provinceCount > 65534)
        throw std::runtime_error("Province count is outside Dillen's 16-bit dense identity contract (1..65534)");
    const auto& sources = bridge.projector.Identity().Sources();
    if (sources[0] != 0) throw std::runtime_error("Province index 0 must map to no source province");
    for (std::size_t index = 1; index < sources.size(); ++index)
        if (sources[index] && bridge.Dense(sources[index]) != index)
            throw std::runtime_error("Duplicate source ID in province mapping");
    bridge.entities.assign(sources.size(), 0);
    if (!bridge.centroids.Build(bridge.raster)) throw std::runtime_error("Cannot build map centroids");
    bridge.projection = {bridge.raster.width, bridge.raster.height};
    bridge.camera = presentation::MapCameraController(bridge.projection);
    bridge.camera.Reset({});
    bridge.resources.clear();
    const auto& sourceName = Required(*profile, "source_ids");
    for (const auto& asset : assets)
        if (asset.kind.compare(0, 4, "map_") == 0 || asset.kind == "desktop_map")
        {
            Resource resource;
            resource.asset = Located(asset, bridge.contentRoot);
            resource.bufferKind = IsByteRaster(asset.kind) ? static_cast<std::uint32_t>(DILLEN_MAP_BYTE_RESOURCE)
                : IsTexture(asset.kind) ? static_cast<std::uint32_t>(DILLEN_MAP_TEXTURE_RESOURCE)
                : asset.assetPath.empty() ? 0u : static_cast<std::uint32_t>(DILLEN_MAP_RAW_RESOURCE);
            if (asset.canonicalName == sourceName)
                resource.raw = std::move(sourcePayload);
            bridge.resources.push_back(std::move(resource));
        }
    bridge.currentMode = Required(*profile, "initial_mode");
    bridge.modeOrder.clear();
    bridge.pendingMode.clear();
    bridge.prepared = true;
    bridge.selected = 0;
    bridge.publication = 0;
    ++bridge.revision;
}

void BindMap(Bridge& bridge, const kernel::FrozenRuntimeCatalog& catalog)
{
    if (bridge.projector.Catalog() == &catalog && !bridge.modeOrder.empty()) return;
    std::string why;
    if (!bridge.projector.BindCatalog(catalog, why)) throw std::runtime_error("Map binding: " + why);
    const auto& modes = bridge.projector.Modes();
    std::vector<std::string> order;
    const auto declared = bridge.profile.properties.find("mode_order");
    if (declared != bridge.profile.properties.end())
    {
        std::istringstream names(declared->second);
        for (std::string name; names >> name;)
        {
            const auto base = desktop::MapBaseMode(bridge.profile, name);
            if (modes.Find(base) == modes.Count() || std::find(order.begin(), order.end(), name) != order.end()
                || (base != name && !bridge.profile.properties.count("mode_rows." + name)
                    && !bridge.profile.properties.count("mode_layers." + name)))
                throw std::runtime_error("Invalid map mode declaration: " + name);
            order.push_back(name);
        }
    }
    else for (std::size_t index = 0; index < modes.Count(); ++index) order.push_back(modes.Mode(index).id);
    if (std::find(order.begin(), order.end(), bridge.currentMode) == order.end())
        throw std::runtime_error("Initial map mode is unavailable: " + bridge.currentMode);
    bridge.modeOrder = std::move(order);
    bridge.metadata.clear();
    if (bridge.profile.properties.count("area_query")) bridge.layout.Bind(bridge.raster, {}, {});
}

void PublishCaptions(Bridge& bridge);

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
    if (bridge.projector.Catalog() != &session.Catalog()) throw std::runtime_error("Map content has not been bound");
    const auto previous = bridge.mapSnapshot.lock();
    const bool current = previous == snapshot;
    std::string why;
    const auto previousLinks = bridge.projector.LinksRevision();
    auto* model = bridge.gui && bridge.gui->Available() ? &bridge.gui->Model() : nullptr;
    const auto next = bridge.projector.Project(snapshot, why, mode, model ? &model->Data() : nullptr, {
        [&](const std::string& name) { return model ? model->PublishedValue(name) : nullptr; },
        [&](const std::string& condition) { return model && model->Evaluate(condition, model->Data()); }
    });
    if (!next) throw std::runtime_error("Map projection: " + why);
    checkpoint(bridge.projected == next ? "projection_reused" : "projection");
    const auto& identity = bridge.projector.Identity();
    if (!current)
    {
        if (bridge.mapWorld != &session || bridge.publication >= snapshot->Publication()
            || !previous || !previous->SameLineage(*snapshot))
        {
            bridge.overlay.view.reset();
            bridge.areas = {};
            PublishCaptions(bridge);
        }
        bool changed = false;
        if (bridge.identityRevision != identity.Resolution())
            for (std::uint32_t dense = 1; dense <= identity.Count(); ++dense)
                if (bridge.entities[dense] != identity.EntityFor(dense).value)
                {
                    changed = true;
                    break;
                }
        if (changed || previousLinks != bridge.projector.LinksRevision()) bridge.areas = {};
        if (changed) bridge.brush.bands.reset();
        if (changed)
            for (std::uint32_t dense = 1; dense <= identity.Count(); ++dense)
                bridge.entities[dense] = identity.EntityFor(dense).value;
        bridge.identityRevision = identity.Resolution();
        checkpoint("area_links");
    }
    if (bridge.projected != next)
    {
        if (bridge.projected->icons != next->icons || bridge.projected->overlayIcons != next->overlayIcons
            || bridge.projected->overlayFrames != next->overlayFrames)
            bridge.overlay.view.reset();
        if (bridge.cleared->palette.size() != next->palette.size() || bridge.cleared->pattern.size() != next->pattern.size())
        {
            auto empty = std::make_shared<desktop::DesktopMapProjection>();
            empty->palette.resize(next->palette.size());
            empty->pattern.resize(next->pattern.size());
            empty->groups.resize(next->groups.size());
            bridge.cleared = std::move(empty);
        }
        if (bridge.projected->palette != next->palette || bridge.projected->pattern != next->pattern)
            ++bridge.paletteVersion;
        if (bridge.projected->groups != next->groups) ++bridge.groupVersion;
        if (bridge.projected->visibility != next->visibility)
        {
            ++bridge.visibilityVersion;
            if (profiling && bridge.projected->visibility.empty())
                std::clog << "DILLEN_MAP_VISION cells=" << std::count(next->visibility.begin(), next->visibility.end(), 1)
                    << " total=" << identity.Count() << std::endl;
        }
        bridge.projected = next;
    }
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
    bridge.mapWorld = &session;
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

std::string ResourceMetadata(const Bridge& bridge)
{
    std::ostringstream out;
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
    return out.str();
}

std::string Metadata(const Bridge& bridge)
{
    std::ostringstream out;
    out << "{\"schema\":1,\"content_root\":" << Quoted(Utf8(bridge.contentRoot))
        << ",\"width\":" << bridge.raster.width << ",\"height\":" << bridge.raster.height
        << ",\"province_count\":" << bridge.raster.provinceCount << ",\"map_digest\":" << Quoted(bridge.mapDigest)
        << ",\"map\":{\"width\":" << bridge.raster.width
        << ",\"height\":" << bridge.raster.height << ",\"province_count\":" << bridge.raster.provinceCount
        << ",\"profile\":" << Properties(bridge.profile.properties) << "},\"current_mode\":"
        << Quoted(bridge.currentMode) << ",\"resources\":[";
    out << bridge.resourcesJson << "],\"modes\":[";
    for (std::size_t index = 0; index < bridge.modeOrder.size(); ++index)
    {
        if (index) out << ',';
        const auto& id = bridge.modeOrder[index];
        const auto& modes = bridge.projector.Modes();
        const auto base = modes.Find(id);
        const auto& label = base < modes.Count() ? modes.Mode(base).label : id;
        out << "{\"id\":" << Quoted(id) << ",\"label\":" << Quoted(label) << '}';
    }
    out << "],\"polar_colour\":";
    if (bridge.projector.Modes().HasPolarColour()) out << bridge.projector.Modes().PolarColour();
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

std::uint32_t Number(const Bridge& bridge, const std::string& key, std::uint32_t fallback = 0, bool required = false)
{
    const auto found = bridge.numbers.find(key);
    if (found != bridge.numbers.end()) return found->second;
    if (bridge.profile.properties.count(key)) throw std::runtime_error(bridge.profile.canonicalName + ": invalid " + key);
    if (required) throw std::runtime_error(bridge.profile.canonicalName + ": missing " + key);
    return fallback;
}

bool Enabled(Bridge& bridge, const char* property)
{
    const auto condition = Setting(bridge, property);
    return !condition.empty() && bridge.gui->Model().Evaluate(condition, bridge.gui->Model().Data());
}

bool SameValue(const kernel::MechanismValue& first, const kernel::MechanismValue& second)
{
    using Value = kernel::MechanismValue;
    if (first.data.index() != second.data.index()) return false;
    if (const auto* object = std::get_if<Value::Object>(&first.data))
        if (object->StorageIdentity() == std::get<Value::Object>(second.data).StorageIdentity()) return true;
    if (const auto* list = std::get_if<Value::List>(&first.data))
        if (list->StorageIdentity() == std::get<Value::List>(second.data).StorageIdentity()) return true;
    return first == second;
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
    const auto found = bridge.Dense(static_cast<std::uint32_t>(*source));
    double longitude = 0, latitude = 0;
    if (found && bridge.centroids.Find(found, longitude, latitude))
        Centre(bridge, longitude, latitude);
    data.Set(key, 0);
}

void ApplyZoom(Bridge& bridge)
{
    const auto key = Setting(bridge, "zoom_source");
    if (key.empty()) return;
    auto& data = bridge.gui->Model().Data();
    const auto* raw = data.Find(key);
    const auto* steps = raw ? std::get_if<std::int64_t>(raw) : nullptr;
    if (!steps || !*steps) return;
    bridge.camera.Zoom(static_cast<double>(*steps), false, 0, 0);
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
    const auto found = bridge.Dense(static_cast<std::uint32_t>(source));
    return found && bridge.centroids.Find(found, longitude, latitude);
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
    auto frame = Number(bridge, ("marker_frame." + name));
    if (IntegerValue(row.Find(Setting(bridge, "marker_count"))) > 1)
        frame = Number(bridge, ("marker_multi_frame." + name), frame);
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
    const auto width = static_cast<float>(Number(bridge, "marker_link_width_milli", 0, true)) / 1000.f;
    const auto fallback = Number(bridge, "marker_link_tint.default", 0, true);
    std::unordered_map<std::uint64_t, std::vector<const OverlayRow*>> children;
    std::unordered_map<std::uint64_t, const OverlayRow*> index;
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
        const auto tint = Number(bridge, ("marker_link_tint." + std::to_string(depth)), fallback);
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
    return Number(bridge, key) / 1000.0;
}

struct MarkerGraphic
{
    std::string name;
    const presentation::gui::GuiObject* graphic;

    MarkerGraphic(const Bridge& bridge, map_native::GuiSession& gui, const std::string& type, const std::string& id,
        const std::string& graphicType = {})
        : name(id),
          graphic(gui.Frontend().FindGraphic(Setting(bridge, "marker_gfx_section"),
              graphicType.empty() ? Setting(bridge, type) : graphicType, name))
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

std::vector<MarkerCaptionStyle> BindMarkerCaptions(const Bridge& bridge, map_native::GuiSession& gui,
    const std::string& prefix)
{
    std::vector<MarkerCaptionStyle> result;
    const auto count = Number(bridge, prefix + "labels");
    if (!count) return result;
    const MarkerGraphic graphic(bridge, gui, "marker_gfx_type", Required(bridge.profile, (prefix + "gfx").c_str()));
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
        style.limit = Number(bridge, (key + "limit"));
        style.clockwise = Setting(bridge, key + "clockwise") == "yes";
        if (style.height <= 0 || style.font.empty()) throw std::runtime_error("Invalid marker label: " + key);
        result.push_back(std::move(style));
    }
    return result;
}

OverlayBindings::Badge BindBillboard(const Bridge& bridge, map_native::GuiSession& gui,
    const std::string& id, bool caption, const std::string& graphicType = {})
{
    const MarkerGraphic graphic(bridge, gui, "badge_type", id, graphicType);
    OverlayBindings::Badge badge;
    badge.scale = graphic.Metric(graphic.Field("scale").scalar);
    double frames = 1;
    for (const auto& field : graphic.graphic->fields)
        if (field.name == "noOfFrames") frames = graphic.Metric(field.value.scalar);
    if (frames < 1 || frames > INT32_MAX || frames != std::floor(frames) || badge.scale <= 0)
        throw std::runtime_error("Invalid billboard geometry: " + graphic.name);
    badge.frames = static_cast<int>(frames);
    badge.texture = graphic.Field("textureFile").scalar;
    std::replace(badge.texture.begin(), badge.texture.end(), '\\', '/');
    badge.texture = std::filesystem::path(badge.texture).lexically_normal().generic_string();
    if (caption) badge.font = graphic.Field("font").scalar;
    return badge;
}

OverlayBindings BindOverlay(const Bridge& bridge, map_native::GuiSession& gui)
{
    OverlayBindings result;
    if (!bridge.profile.properties.count("overlay_when")) return result;
    for (const std::string prefix : {"marker_near.", "marker_far."})
    {
        const auto& frontend = gui.Frontend();
        if (!Setting(bridge, prefix + "icons").empty() && !Setting(bridge, prefix + "sprite").empty()
            && frontend.ResourceMetadata("texture", Setting(bridge, prefix + "base"))
            && frontend.ResourceMetadata("texture", Setting(bridge, prefix + "mask"))
            && frontend.ResourceMetadata("texture", Setting(bridge, prefix + "ranks")))
            result.captions.emplace(prefix, BindMarkerCaptions(bridge, gui, prefix));
    }
    if (!Setting(bridge, "badge_list").empty())
    {
        result.nearBadge = BindBillboard(bridge, gui, Required(bridge.profile, "badge_near"), true);
        result.farBadge = BindBillboard(bridge, gui, Required(bridge.profile, "badge_far"), true);
    }
    return result;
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
    if (altitude >= Number(bridge, "marker_hide_at", 0, true)) return std::nullopt;
    const bool close = altitude < Number(bridge, "marker_near_below", 0, true);
    std::string prefix;
    const auto family = [&](const char* name) {
        prefix = name;
        style.base = Setting(bridge, prefix + "base");
        style.mask = Setting(bridge, prefix + "mask");
        style.ranks = Setting(bridge, prefix + "ranks");
        style.icons = Setting(bridge, prefix + "icons");
        style.sprite = Setting(bridge, prefix + "sprite");
        const auto found = bridge.overlayBindings.captions.find(prefix);
        if (found == bridge.overlayBindings.captions.end()) return false;
        style.captions = &found->second;
        return true;
    };
    if (!family(close ? "marker_near." : "marker_far.") && !family(close ? "marker_far." : "marker_near."))
        return std::nullopt;
    style.halfHeight = style.zoom * MarkerMilli(bridge, prefix + "scale_milli");
    if (2 * style.halfHeight < Number(bridge, "marker_min_pixels", 0, true)) return std::nullopt;
    style.minTextPixels = Number(bridge, "marker_min_text_pixels");
    style.aspect = MarkerMilli(bridge, prefix + "aspect_milli");
    style.levelScale = MarkerMilli(bridge, prefix + "level_scale_milli") * MarkerMilli(bridge, "marker_counter_scale_milli");
    style.frames = static_cast<int>(Number(bridge, "marker_frames", 0, true));
    style.referenceFrame = static_cast<int>(Number(bridge, "marker_reference_frame", 0, true));
    style.limit = Number(bridge, "marker_fan_limit", 0, true);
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
        style.badgeBorderColour = VertexTint(Number(bridge, (prefix + "badge_border_colour"), 0, true));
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

bool MarkerBelowSelection(const std::unordered_map<std::uint64_t, std::uint64_t>& parents, std::uint64_t id,
    const std::unordered_set<std::uint64_t>& selected, std::unordered_map<std::uint64_t, bool>& below)
{
    if (selected.empty()) return false;
    const auto start = id;
    while (!selected.count(id))
    {
        const auto [cached, inserted] = below.emplace(id, false);
        if (!inserted && !cached->second) return false;
        if (!inserted) break;
        const auto found = parents.find(id);
        if (found == parents.end()) return false;
        id = found->second;
    }
    for (auto current = start; current != id; current = parents.at(current)) below.at(current) = true;
    return true;
}

void PublishPaths(MapOverlay& overlay, std::vector<float> paths)
{
    if (paths == overlay.paths) return;
    overlay.paths = std::move(paths);
    ++overlay.pathsRevision;
}

bool OverlayPoint(const Bridge& bridge, std::uint32_t dense, const std::string& anchor,
    double& longitude, double& latitude, std::optional<presentation::MapModeIcon::Point> centre = {})
{
    if (!centre && !anchor.empty())
    {
        const auto group = bridge.anchors.find(anchor);
        if (group != bridge.anchors.end()) centre = group->second.at(dense);
    }
    if (!centre) return bridge.centroids.Find(dense, longitude, latitude);
    longitude = centre->horizontal / bridge.projection.width;
    latitude = centre->vertical / bridge.projection.height;
    return true;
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
            const auto found = bridge.Dense(static_cast<std::uint32_t>(source));
            const auto anchor = MarkerText(row, first ? "origin_anchor" : "anchor");
            double longitude = 0, latitude = 0;
            if (!found || !OverlayPoint(bridge, found, anchor, longitude, latitude)) return false;
            if (first && anchor.empty() && marker != markers.end())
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

Bridge::Anchors ReadIconAnchors(const Bridge& bridge)
{
    Bridge::Anchors anchors;
    const auto path = Setting(bridge, "icon_anchor_path");
    if (path.empty()) return anchors;
    const auto relative = std::filesystem::u8path(path);
    const auto file = std::filesystem::weakly_canonical(bridge.contentRoot / relative);
    const auto within = file.lexically_relative(bridge.contentRoot);
    if (relative.has_root_path() || within.empty() || *within.begin() == "..")
        throw std::runtime_error("Invalid map icon anchor path");
    auto asset = bridge.profile;
    asset.source.physicalDirectory = bridge.contentRoot.string();
    asset.assetPath = within.string();
    asset.assetDigest = Required(bridge.profile, "icon_anchor_digest");
    const auto bytes = ReadPayload(asset);
    const auto& group = Required(bridge.profile, "icon_anchor_group");
    const auto& origin = Required(bridge.profile, "icon_anchor_origin");
    if (origin != "north" && origin != "south") throw std::runtime_error("Invalid map anchor origin");
    const auto document = std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    const auto count = bridge.projector.Identity().Sources().size();
    for (const auto& entry : frontend::ParseNamedCoordinates(document, group))
    {
        std::uint64_t source = 0;
        if (!presentation::ParseUnsignedDecimal(std::string(entry.owner), UINT32_MAX, source)) continue;
        const auto dense = bridge.Dense(static_cast<std::uint32_t>(source));
        if (!dense) continue;
        auto& points = anchors[std::string(entry.name)];
        if (points.empty()) points.resize(count);
        const double row = entry.vertical + 0.5;
        if (!points[dense]) points[dense] = presentation::MapModeIcon::Point{
            entry.horizontal + 0.5, origin == "south" ? bridge.raster.height - row : row};
    }
    return anchors;
}

std::string ExportIconAnchors(const Bridge& bridge)
{
    const auto groups = ReadIconAnchors(bridge);
    std::ostringstream data;
    data.imbue(std::locale::classic());
    data.precision(std::numeric_limits<double>::max_digits10);
    data << '{';
    bool firstGroup = true;
    for (const auto& [key, points] : groups)
    {
        if (!firstGroup) data << ',';
        firstGroup = false;
        data << Quoted(key) << ":[";
        bool first = true;
        for (std::size_t dense = 1; dense < points.size(); ++dense)
        {
            if (!points[dense]) continue;
            if (!first) data << ',';
            first = false;
            data << '[' << dense << ',' << points[dense]->horizontal << ',' << points[dense]->vertical << ']';
        }
        data << ']';
    }
    data << '}';
    return std::move(data).str();
}

constexpr std::size_t iconBandHeight = 64;

void IndexIcons(Bridge& bridge, IconProjection& layer,
    const std::shared_ptr<const desktop::DesktopMapProjection::Icons>& source)
{
    layer = {};
    if (!source) return;
    const auto& projection = bridge.projection;
    auto& bindings = bridge.overlayBindings.icons;
    layer.bands.resize((projection.height + iconBandHeight - 1) / iconBandHeight);
    layer.items.reserve(source->size());
    for (const auto& icon : *source)
    {
        const auto& anchor = !icon.centre && icon.anchor.empty()
            ? Setting(bridge, "icon_anchor_for." + icon.graphic) : icon.anchor;
        double longitude = 0, latitude = 0;
        if (!OverlayPoint(bridge, icon.dense, anchor, longitude, latitude, icon.centre)) continue;
        const auto key = std::make_pair(icon.graphicType, icon.graphic);
        auto found = bindings.find(key);
        if (found == bindings.end())
            found = bindings.emplace(key, BindBillboard(bridge, *bridge.gui, icon.graphic, false, icon.graphicType)).first;
        const auto& graphic = found->second;
        if (icon.frame >= static_cast<std::uint32_t>(graphic.frames))
            throw std::runtime_error("Invalid map icon frame: " + icon.graphic);
        const auto band = static_cast<std::size_t>(std::clamp(latitude * projection.height / iconBandHeight,
            0.0, static_cast<double>(layer.bands.size() - 1)));
        layer.bands[band].push_back(layer.items.size());
        layer.items.push_back({&graphic, &icon, longitude, latitude, 2 * graphic.scale * icon.scaleMilli / 1000,
            icon.right, icon.down, static_cast<std::int32_t>(icon.frame)});
    }
    layer.source = source;
}

void ProjectIconLayer(Bridge& bridge, IconProjection& layer,
    const std::shared_ptr<const desktop::DesktopMapProjection::Icons>& source,
    const std::shared_ptr<const desktop::DesktopMapProjection::IconFrames>& frames,
    const presentation::MapCameraGpuState& gpu, double zoom, std::vector<desktop::DesktopImage>& images)
{
    if (layer.source != source) IndexIcons(bridge, layer, source);
    if (!source) return;
    layer.shown = true;
    const int width = bridge.overlay.width, height = bridge.overlay.height;
    if (!layer.view || layer.width != width || layer.height != height || layer.view->mapOffset != gpu.mapOffset
        || layer.view->bend != gpu.bend || layer.view->viewProjection != gpu.viewProjection)
    {
        layer.images.clear();
        layer.animated.clear();
        layer.hits.clear();
        layer.frames.reset();
        const double hitShare = Number(bridge, "icon_pick_radius_milli") / 1000.0;
        const auto emit = [&](const IconProjection::Item& icon) {
            int horizontal, vertical;
            if (!ScreenPoint(bridge, gpu, icon.longitude, icon.latitude, width, height, horizontal, vertical)) return;
            const double diameter = zoom * icon.diameter;
            const double left = horizontal + icon.right * zoom - diameter / 2;
            const double top = vertical + icon.down * zoom - diameter / 2;
            if (diameter < 0.5 || left + diameter < 0 || top + diameter < 0 || left >= width || top >= height) return;
            if (diameter > INT32_MAX / 4) throw std::runtime_error("Invalid map icon size");
            const auto size = static_cast<int>(std::lround(diameter));
            if (hitShare > 0)
                layer.hits.push_back({left + diameter / 2, top + diameter / 2, hitShare * diameter / 2, icon.source});
            if (icon.graphic->frames > 1) layer.animated.emplace_back(layer.images.size(), icon.source);
            layer.images.push_back({icon.graphic->texture, static_cast<int>(std::lround(left)),
                static_cast<int>(std::lround(top)), size, size, 0xFFFFFFFFu, {}, icon.frame, icon.graphic->frames});
        };
        const auto& camera = bridge.camera.Camera();
        const double half = height / (2 * zoom);
        if (camera.bend == 0 && half * 2 < bridge.projection.height)
        {
            const double middle = camera.lookAtV * bridge.projection.height;
            const auto band = [&](double row) {
                return static_cast<std::size_t>(std::clamp(row / iconBandHeight, 0.0,
                    static_cast<double>(layer.bands.size() - 1)));
            };
            auto& visible = layer.visible;
            visible.clear();
            for (auto index = band(middle - half - 1); index <= band(middle + half + 1); ++index)
                visible.insert(visible.end(), layer.bands[index].begin(), layer.bands[index].end());
            std::sort(visible.begin(), visible.end());
            for (const auto index : visible) emit(layer.items[index]);
        }
        else for (const auto& icon : layer.items) emit(icon);
        layer.width = width;
        layer.height = height;
        layer.view = gpu;
    }
    if (layer.frames != frames)
    {
        for (const auto& [index, icon] : layer.animated)
        {
            auto& image = layer.images[index];
            image.frame = static_cast<int>(icon->frame);
            if (!frames) continue;
            const auto group = frames->find(icon->graphic);
            if (group == frames->end()) continue;
            const auto found = group->second.find(icon->dense);
            if (found == group->second.end()) continue;
            if (found->second >= static_cast<std::uint32_t>(image.frames))
                throw std::runtime_error("Invalid map icon frame: " + icon->graphic);
            image.frame = static_cast<int>(found->second);
        }
        layer.frames = frames;
    }
    images.insert(images.end(), layer.images.begin(), layer.images.end());
}

void ProjectModeIcons(Bridge& bridge, const presentation::MapCameraGpuState& gpu,
    std::vector<desktop::DesktopImage>& images)
{
    auto& layer = bridge.overlay;
    layer.baseIcons.shown = layer.modeIcons.shown = false;
    const double zoom = MarkerScale(bridge, gpu, layer.height);
    if (zoom <= 0) return;
    const auto hide = Number(bridge, "icon_hide_at");
    if (!hide || MapAltitude(bridge, zoom, layer.height) < hide)
        ProjectIconLayer(bridge, layer.baseIcons, bridge.projected->overlayIcons, bridge.projected->overlayFrames, gpu, zoom, images);
    ProjectIconLayer(bridge, layer.modeIcons, bridge.projected->icons, {}, gpu, zoom, images);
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
    const bool nearView = altitude < Number(bridge, "marker_near_below", 0, true);
    const auto& badge = nearView ? bridge.overlayBindings.nearBadge : bridge.overlayBindings.farBadge;
    const double half = zoom * badge.scale;
    if (half <= 0 || half > INT32_MAX / 4) throw std::runtime_error("Invalid badge geometry");
    const auto size = static_cast<int>(std::lround(half * 2));
    if (size == 0) return;
    const auto frames = badge.frames;
    const auto& texture = badge.texture;
    const auto& font = badge.font;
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
        if (fontSize >= Number(bridge, "marker_min_text_pixels") && row.Find(label))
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
    auto& gui = *bridge.gui;
    const auto& data = gui.Model().Data();
    bool dataChanged = !layer.view || layer.projectedSelection != layer.selectionRevision;
    if (dataChanged || layer.revision != bridge.guiRevision)
    {
        const auto enabled = Enabled(bridge, "overlay_when");
        const auto primary = MarkerIdentity(data.Find(Setting(bridge, "marker_selection")));
        MapOverlay::ListStamps lists{};
        if (enabled)
        {
            std::size_t index = 0;
            for (const auto* key : {"marker_list", "marker_passive_list", "marker_path_list", "badge_list"})
            {
                const auto source = Setting(bridge, key);
                const auto* list = source.empty() ? nullptr : data.FindList(source);
                if (list)
                {
                    lists[index] = {list->revision, list->size() + 1};
                    if (!list->revision && !list->empty()) dataChanged = true;
                }
                ++index;
            }
        }
        dataChanged = dataChanged || enabled != layer.enabled || primary != layer.primary || lists != layer.lists;
        layer.lists = lists;
        layer.primary = primary;
        layer.enabled = enabled;
        layer.projectedSelection = layer.selectionRevision;
        layer.revision = bridge.guiRevision;
    }
    if (!dataChanged && layer.width == width && layer.height == height
        && layer.view->mapOffset == gpu.mapOffset && layer.view->bend == gpu.bend && layer.view->viewProjection == gpu.viewProjection) return;
    if (layer.width != width || layer.height != height) layer.gesture.reset();
    layer.view = gpu;
    layer.width = width;
    layer.height = height;
    layer.stacks.clear();
    layer.badges.clear();
    layer.inset = {};
    if (!layer.enabled)
    {
        layer.pressed = false;
        layer.gesture.reset();
        layer.markersVisible = false;
        PublishLinks(layer, {});
        PublishPaths(layer, {});
        gui.Frontend().SetImages({});
        return;
    }
    const auto scale = std::min(double(width) / gui.Profile().width, double(height) / gui.Profile().height);
    const auto pixels = [&](int value) { return static_cast<int>(std::lround(scale * value)); };
    const auto dimension = [&](const char* key) { return pixels(static_cast<int>(Number(bridge, key, 0, true))); };
    const auto selected = layer.primary;
    const std::unordered_set<std::uint64_t> selection(layer.selection.begin(), layer.selection.end());
    std::vector<desktop::DesktopImage> images;
    ProjectModeIcons(bridge, gpu, images);
    const auto* rows = data.FindList(Setting(bridge, "marker_list"));
    const auto projected = rows ? ProjectMarkerStyle(bridge, gpu, height) : std::nullopt;
    if (dataChanged || layer.markersVisible != projected.has_value())
    {
        layer.markersVisible = projected.has_value();
        PublishLinks(layer, projected ? MarkerLinks(bridge, rows->items, selected) : std::vector<float>{});
    }
    if (projected)
    {
        const auto& style = *projected;
        const auto location = Setting(bridge, "marker_location");
        const auto symbol = Setting(bridge, "marker_symbol");
        const auto anonymous = Setting(bridge, "marker_anonymous");
        const auto colourField = Setting(bridge, "marker_colour");
        const auto parent = Setting(bridge, "marker_parent");
        const auto status = Setting(bridge, "marker_status");
        const auto visibility = Setting(bridge, "marker_visible");
        const auto selectedTint = VertexTint(Number(bridge, "marker_selected_colour", 0, true));
        const auto subordinateTint = VertexTint(Number(bridge, "marker_subordinate_colour", 0, true));
        struct Member
        {
            const OverlayRow* row;
            std::uint32_t order;
        };
        std::map<std::pair<std::uint32_t, std::uint32_t>, std::vector<Member>> groups;
        std::unordered_set<std::uint32_t> selectable;
        std::unordered_map<std::uint64_t, std::uint64_t> parents;
        std::unordered_map<std::uint64_t, bool> below;
        std::map<std::string, std::string> icons;
        const auto append = [&](const auto& list, bool interactive) {
            for (const auto& row : list.items)
            {
                const auto source = IntegerValue(row.Find(location));
                if (source <= 0 || source > UINT32_MAX || !row.id) continue;
                const auto found = bridge.Dense(static_cast<std::uint32_t>(source));
                if (!found) continue;
                if (interactive)
                {
                    if (!visibility.empty() && !IntegerValue(row.Find(visibility))) continue;
                    selectable.insert(found);
                    if (selected)
                        if (const auto id = MarkerIdentity(row.Find(parent))) parents.emplace(row.id, id);
                }
                else if (selectable.count(found)) continue;
                const auto kind = MarkerClass(bridge, row);
                const auto activity = Number(bridge, ("marker_stack_status." + MarkerText(row, status)));
                const auto band = Number(bridge, ("marker_stack_class." + kind), activity);
                const auto order = Number(bridge, ("marker_order." + kind), UINT32_MAX);
                groups[{band, found}].push_back({&row, order});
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
                if (!hit.rows.empty() && (chosen || MarkerBelowSelection(parents, active->id, selection, below)))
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
        const auto roster = Setting(bridge, "marker_selection_roster");
        const auto rows = data.FindList(!fromMap && !roster.empty() ? roster : Setting(bridge, "marker_list"));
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

void ExtendMarkerSelection(const Bridge& bridge, std::vector<std::uint64_t>& ids)
{
    if (ids.empty()) return;
    const auto* markers = bridge.gui->Model().Data().FindList(Setting(bridge, "marker_list"));
    if (!markers) return;
    const auto selected = std::find_if(markers->items.begin(), markers->items.end(),
        [&](const auto& row) { return row.id == ids.front(); });
    if (selected == markers->items.end()) return;
    const auto family = Number(bridge, "marker_group." + MarkerClass(bridge, *selected));
    if (!family) return;
    const auto parent = Setting(bridge, "marker_parent");
    std::unordered_map<std::uint64_t, std::vector<std::uint64_t>> children;
    for (const auto& row : markers->items)
    {
        const auto superior = MarkerIdentity(row.Find(parent));
        if (superior && Number(bridge, "marker_group." + MarkerClass(bridge, row)) == family)
            children[superior].push_back(row.id);
    }
    std::unordered_set<std::uint64_t> seen;
    std::vector<std::uint64_t> pending(ids.rbegin(), ids.rend());
    ids.clear();
    while (!pending.empty())
    {
        const auto current = pending.back();
        pending.pop_back();
        if (!seen.insert(current).second) continue;
        ids.push_back(current);
        const auto found = children.find(current);
        if (found == children.end()) continue;
        for (auto child = found->second.rbegin(); child != found->second.rend(); ++child)
            if (!seen.count(*child)) pending.push_back(*child);
    }
}

void ReconcileMarkerSelection(Bridge& bridge)
{
    const auto key = Setting(bridge, "marker_selection");
    if (key.empty() || Setting(bridge, "marker_selection_list").empty()) return;
    const auto& data = bridge.gui->Model().Data();
    const auto primary = MarkerIdentity(data.Find(key));
    const auto remove = MarkerIdentity(data.Find(Setting(bridge, "marker_selection_remove")));
    std::vector<std::uint64_t> ids;
    if (primary)
    {
        ids.push_back(primary);
        const auto* group = data.FindList(Setting(bridge, "marker_selection_list"));
        if (group && group->size() > 1 && group->items.front().id == primary
            && data.ResolveBool(Setting(bridge, "marker_selection_many")))
        {
            ids.reserve(group->size());
            for (std::size_t index = 1; index < group->size(); ++index) ids.push_back(group->items[index].id);
        }
    }
    const auto extension = Setting(bridge, "marker_selection_extend");
    if (!extension.empty())
    {
        const auto request = MarkerIdentity(data.Find(extension));
        if (request)
        {
            if (request == primary) ExtendMarkerSelection(bridge, ids);
            bridge.gui->Model().Data().Set(extension, std::string("0"));
            bridge.gui->Invalidate();
        }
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
        return Number(bridge, ("marker_group." + MarkerClass(bridge, *at->second)));
    };
    std::vector<std::uint64_t> ids;
    if (gesture.append) ids = layer.selection;
    auto family = ids.empty() ? 0u : group(ids.front());
    if (gesture.dragging)
    {
        const auto& box = gesture.box;
        std::map<std::uint32_t, std::vector<std::uint64_t>> candidates;
        const auto location = Setting(bridge, "marker_location");
        const auto exclude = Setting(bridge, "marker_box_exclude");
        for (const auto& row : current->items)
        {
            if (!exclude.empty() && IntegerValue(row.Find(exclude)) > 0) continue;
            const auto kind = group(row.id);
            if (!kind || (family && family != kind)) continue;
            const auto source = IntegerValue(row.Find(location));
            if (source <= 0 || source > UINT32_MAX) continue;
            const auto found = bridge.Dense(static_cast<std::uint32_t>(source));
            double longitude = 0, latitude = 0;
            int centreX = 0, centreY = 0;
            if (!found || !bridge.centroids.Find(found, longitude, latitude)
                || !ScreenPoint(bridge, *layer.view, longitude, latitude, layer.width, layer.height, centreX, centreY)) continue;
            if (centreX >= box.x - margin && centreX <= box.x + box.width + margin
                && centreY >= box.y - margin && centreY <= box.y + box.height + margin) candidates[kind].push_back(row.id);
        }
        if (!candidates.empty())
        {
            auto& chosen = candidates.begin()->second;
            std::unordered_set<std::uint64_t> taken(ids.begin(), ids.end());
            for (const auto id : chosen) if (taken.insert(id).second) ids.push_back(id);
        }
    }
    else
    {
        const auto kind = group(gesture.pressed);
        if (!kind || (family && family != kind)) return;
        const auto found = std::find(ids.begin(), ids.end(), gesture.pressed);
        if (found == ids.end()) ids.push_back(gesture.pressed);
        else ids.erase(found);
    }
    if (gesture.descend && !gesture.dragging && !gesture.append) ExtendMarkerSelection(bridge, ids);
    SetMarkerSelection(bridge, std::move(ids), true);
}

bool ContainsIcon(const IconProjection::Hit& hit, int horizontal, int vertical)
{
    const double across = horizontal - hit.centreX, down = vertical - hit.centreY;
    return across * across + down * down <= hit.radius * hit.radius;
}

std::optional<MapOverlay::IconChoice> IconMarkerAt(Bridge& bridge, int horizontal, int vertical)
{
    const auto& levels = bridge.projected->iconLevels;
    if (!levels || !bridge.overlay.enabled || bridge.guiRevision != bridge.gui->DataRevision()
        || !Enabled(bridge, "icon_pick_when")) return {};
    const auto minimum = Number(bridge, "icon_pick_min_level", 0, true);
    const auto& layer = bridge.overlay;
    const auto& data = bridge.gui->Model().Data();
    const auto* markers = data.FindList(Setting(bridge, "marker_list"));
    if (!markers) return {};
    const auto& sources = bridge.projector.Identity().Sources();
    for (const auto* projection : {&layer.modeIcons, &layer.baseIcons})
    {
        if (!projection->shown) continue;
        for (auto hit = projection->hits.rbegin(); hit != projection->hits.rend(); ++hit)
        {
            if (!ContainsIcon(*hit, horizontal, vertical)) continue;
            const auto& icon = *hit->source;
            const auto kind = Setting(bridge, "icon_pick_class." + icon.graphic);
            if (kind.empty())
            {
                if (projection == &layer.modeIcons) continue;
                break;
            }
            if (!icon.dense || icon.dense >= levels->size() || icon.dense >= sources.size()
                || (*levels)[icon.dense] < minimum || !sources[icon.dense]) break;
            const auto* locations = data.FindList(Setting(bridge, "icon_pick_list." + kind));
            const auto field = Setting(bridge, "icon_pick_field." + kind);
            if (!locations || field.empty()) break;
            const auto source = sources[icon.dense];
            std::unordered_set<std::uint64_t> matches;
            if (locations != markers)
            {
                for (const auto& row : locations->items)
                    if (IntegerValue(row.Find(field)) == source) matches.insert(row.id);
                if (matches.empty()) break;
            }
            std::vector<std::uint64_t> ids;
            for (const auto& row : markers->items)
            {
                if (locations == markers ? IntegerValue(row.Find(field)) != source : !matches.count(row.id)) continue;
                if (row.id && MarkerClass(bridge, row) == kind) ids.push_back(row.id);
            }
            if (ids.empty()) break;
            std::sort(ids.begin(), ids.end());
            const auto current = layer.selection.size() == 1
                ? std::find(ids.begin(), ids.end(), layer.selection.front()) : ids.end();
            const auto next = current == ids.end() ? static_cast<std::size_t>(Number(bridge, "icon_pick_start"))
                : static_cast<std::size_t>(current - ids.begin()) + 1;
            return MapOverlay::IconChoice{icon.graphic, icon.dense, ids[next % ids.size()],
                Setting(bridge, "icon_pick_front." + icon.graphic) == "yes"};
        }
    }
    return {};
}

void OverlayPointer(Bridge& bridge, int horizontal, int vertical, std::uint32_t flags, double wheel, std::uint32_t& consumed)
{
    auto& layer = bridge.overlay;
    const auto modifiers = flags & DILLEN_POINTER_MODIFIERS;
    flags &= ~static_cast<std::uint32_t>(DILLEN_POINTER_MODIFIERS);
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
        if (std::hypot(distanceX, distanceY) >= zoom * Number(bridge, "marker_drag_threshold", 0, true))
            gesture.dragging = true;
        if (gesture.dragging)
            gesture.box = {std::min(horizontal, gesture.startX), std::min(vertical, gesture.startY), distanceX, distanceY};
        const bool blocked = consumed != 0;
        const bool take = gesture.dragging || gesture.pressed || gesture.icon;
        if (take) consumed = 1;
        if (flags == DILLEN_GUI_RELEASE)
        {
            const auto completed = gesture;
            layer.gesture.reset();
            if (completed.icon && !completed.dragging)
            {
                if (blocked || (completed.append && !Enabled(bridge, "icon_pick_shift_when"))) return;
                const auto hit = IconMarkerAt(bridge, horizontal, vertical);
                if (hit && hit->dense == completed.icon->dense && hit->graphic == completed.icon->graphic
                    && hit->id == completed.icon->id)
                    SetMarkerSelection(bridge, {hit->id}, true);
            }
            else if (take) CompleteMarkerGesture(bridge, completed, zoom * Number(bridge, "marker_box_margin", 0, true));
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
    layer.gesture = MapOverlay::Gesture{horizontal, vertical, 0, (modifiers & DILLEN_POINTER_SHIFT) != 0,
        (modifiers & DILLEN_POINTER_CONTROL) != 0};
    auto icon = IconMarkerAt(bridge, horizontal, vertical);
    if (icon && icon->front)
    {
        layer.gesture->icon = std::move(icon);
        consumed = 1;
        return;
    }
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
    if (icon)
    {
        layer.gesture->icon = std::move(icon);
        consumed = 1;
    }
}

bool BrushEnabled(Bridge& bridge, const Asset& asset, const char* property)
{
    const auto found = asset.properties.find(property);
    auto& model = bridge.gui->Model();
    return found != asset.properties.end() && model.Evaluate(found->second, model.Data());
}

bool MapOffset(const Bridge& bridge, std::uint32_t origin, std::uint32_t target, double& east, double& north)
{
    double fromU = 0, fromV = 0, toU = 0, toV = 0;
    if (!origin || !bridge.centroids.Find(origin, fromU, fromV) || !bridge.centroids.Find(target, toU, toV)) return false;
    east = (toU - fromU) * bridge.raster.width;
    north = (fromV - toV) * bridge.raster.height;
    return true;
}

double MapLength(const Bridge& bridge, double east, double north, bool wrap)
{
    if (wrap)
        east = std::remainder(east, static_cast<double>(bridge.raster.width));
    return std::hypot(east, north);
}

double MapBearing(double east, double north)
{
    return std::atan2(east, north) * 180.0 / 3.14159265358979323846;
}

void AppendBrushCells(const MapBrush& brush, std::uint32_t dense, bool grouped, std::vector<std::uint32_t>& cells)
{
    if (grouped && brush.membership.at(dense))
    {
        const auto& group = brush.clusters.at(brush.membership[dense] - 1);
        for (auto member : group)
            if (brush.inside[member] || member == dense) cells.push_back(member);
    }
    else cells.push_back(dense);
}

void RefreshBrush(Bridge& bridge)
{
    using Value = kernel::MechanismValue;
    auto& brush = bridge.brush;
    auto& model = bridge.gui->Model();
    const auto source = bridge.gui->SelectedSource().value_or(0);
    const auto centre = bridge.Dense(source);
    const auto clear = [&]() {
        if (!brush.active) return;
        brush = {};
        ++bridge.paletteVersion;
        ++bridge.revision;
    };
    if (!centre || bridge.brushes.empty() || !Enabled(bridge, "overlay_when")) return clear();
    const auto found = std::find_if(bridge.brushes.begin(), bridge.brushes.end(), [&](const Asset& asset) {
        return BrushEnabled(bridge, asset, "when");
    });
    if (found == bridge.brushes.end()) return clear();
    const auto& asset = *found;
    const auto& query = Required(asset, "geometry");
    const auto* bands = model.PublishedValue(Required(asset, "bands"));
    const bool grouped = BrushEnabled(bridge, asset, "group_when");
    const bool radial = BrushEnabled(bridge, asset, "radial_when");
    const bool sector = BrushEnabled(bridge, asset, "sector_when");
    const bool connected = radial && BrushEnabled(bridge, asset, "connected_when");
    const bool unbounded = BrushEnabled(bridge, asset, "unbounded_when");
    const auto* groups = grouped ? model.PublishedValue(Required(asset, "groups")) : nullptr;
    const auto* anchor = model.PublishedValue(query, "origin");
    if (!bands || !anchor || (grouped && !groups)) return clear();
    const auto id = std::get<std::int64_t>(anchor->data);
    const auto origin = id > 0 && id <= UINT32_MAX ? bridge.Dense(static_cast<std::uint32_t>(id)) : 0;
    const auto* rows = model.Data().FindList(Required(asset, "selection_list"));
    if ((!origin && !unbounded) || !rows) return clear();
    const auto number = [&](const char* name) {
        const auto* field = model.PublishedValue(query, name);
        if (!field) throw std::runtime_error(query + ": missing " + name);
        return std::get<double>(field->data);
    };
    const auto scale = Number(asset, "units_per_pixel", 0, true);
    if (!scale) throw std::runtime_error(asset.canonicalName + ": invalid units_per_pixel");
    const auto reach = number("reach");
    const auto radius = radial ? number("radius") : 0.0;
    const auto angle = sector ? number("angle") : 0.0;
    const auto width = sector ? number("width") : 0.0;
    const auto frame = std::make_tuple(origin, centre, reach, radius, angle, width, grouped, radial, sector, connected,
        unbounded, rows->revision, bridge.projector.LinksRevision());
    const bool recolour = brush.active != &asset || !brush.bands || !SameValue(*brush.bands, *bands);
    const bool regroup = groups && (brush.active != &asset || !brush.groups || !SameValue(*brush.groups, *groups));
    if (!recolour && !regroup && brush.frame == frame) return;
    if (recolour)
    {
        presentation::ComposeMapLayers(*bands, bridge.projector.Identity(), bridge.projector.AreaLinks(),
            brush.colours, brush.pattern);
        brush.pattern.clear();
        brush.bands = *bands;
    }
    const auto count = bridge.entities.size();
    if (regroup)
    {
        brush.membership.assign(count, 0);
        brush.clusters.clear();
        for (const auto& cluster : std::get<Value::List>(std::get<Value::Object>(groups->data).at("groups").data))
        {
            auto& members = brush.clusters.emplace_back();
            for (const auto& cell : std::get<Value::List>(cluster.data))
            {
                const auto code = std::get<std::int64_t>(cell.data);
                if (code <= 0 || code > UINT32_MAX) continue;
                const auto dense = bridge.Dense(static_cast<std::uint32_t>(code));
                if (!dense) continue;
                if (!brush.membership[dense]) brush.membership[dense] = static_cast<std::uint32_t>(brush.clusters.size());
                members.push_back(dense);
            }
        }
        brush.groups = *groups;
    }
    brush.selection.clear();
    brush.inside.assign(count, false);
    brush.palette.assign(count, 0);
    const bool wraps = Number(asset, "wrap_distance") != 0;
    const auto distance = [&](double east, double north) {
        return std::floor(MapLength(bridge, east, north, wraps) * scale);
    };
    const auto low = std::fmod(angle - width * 0.5, 360.0);
    const auto high = std::fmod(angle + width * 0.5, 360.0);
    std::vector<bool> included(connected ? count : 0);
    for (std::uint32_t dense = 1; dense < count; ++dense)
    {
        double east = 0, north = 0;
        if (!bridge.entities[dense] || (!unbounded && (!MapOffset(bridge, origin, dense, east, north)
            || distance(east, north) > reach))) continue;
        brush.inside[dense] = true;
        brush.palette[dense] = brush.colours.at(dense);
        if (!radial || !rows->empty() || dense == centre || !MapOffset(bridge, centre, dense, east, north)
            || distance(east, north) > radius) continue;
        if (sector)
        {
            const auto bearing = std::fmod(MapBearing(east, north) + 360.0, 360.0);
            if (high > low ? (bearing < low || bearing > high) : (bearing < low && bearing > high)) continue;
        }
        if (connected) included[dense] = true;
        else brush.selection.push_back(dense);
    }
    if (rows->empty())
    {
        if (connected)
        {
            const auto& links = bridge.projector.AreaLinks();
            std::vector<std::uint32_t> pending{centre};
            while (!pending.empty())
            {
                const auto next = pending.back();
                pending.pop_back();
                if (next != centre && !included[next]) continue;
                included[next] = false;
                brush.selection.push_back(next);
                if (next >= links.size()) continue;
                for (auto neighbor = links[next].rbegin(); neighbor != links[next].rend(); ++neighbor)
                    if (included.at(*neighbor)) pending.push_back(*neighbor);
            }
        }
        else if (radial) brush.selection.insert(brush.selection.begin(), centre);
        else AppendBrushCells(brush, centre, grouped, brush.selection);
    }
    else for (const auto& row : rows->items)
    {
        const auto dense = bridge.Dense(static_cast<std::uint32_t>(row.id));
        if (dense) brush.selection.push_back(dense);
    }
    const auto colour = [&](const char* key) {
        const auto rgb = Number(asset, key, 0, true);
        return 0xff000000u | ((rgb & 255u) << 16) | (rgb & 0xff00u) | ((rgb >> 16) & 255u);
    };
    const auto selected = colour("selected_colour"), outside = colour("outside_colour");
    for (auto dense : brush.selection)
        brush.palette[dense] = brush.inside[dense] ? selected : outside;
    brush.frame = frame;
    brush.active = &asset;
    ++bridge.paletteVersion;
    ++bridge.revision;
}

bool ExtendBrush(Bridge& bridge, std::uint32_t dense, std::uint32_t modifiers, const char* condition)
{
    const auto& brush = bridge.brush;
    if (!(modifiers & DILLEN_POINTER_SHIFT) || !brush.active || !BrushEnabled(bridge, *brush.active, condition)) return false;
    if (brush.active->properties.count("edit_when") && !BrushEnabled(bridge, *brush.active, "edit_when")) return true;
    if (!brush.inside.at(dense)) return true;
    const auto& key = Required(*brush.active, "selection_list");
    auto& data = bridge.gui->Model().Data();
    const auto* previous = data.FindList(key);
    if (!previous) return true;
    auto cells = brush.selection;
    const auto existing = std::find(cells.begin(), cells.end(), dense);
    if (BrushEnabled(bridge, *brush.active, "toggle_when") && existing != cells.end())
    {
        if (bridge.gui->SelectedSource() == bridge.projector.Identity().Sources().at(dense)) return true;
        cells.erase(existing);
    }
    else AppendBrushCells(brush, dense, BrushEnabled(bridge, *brush.active, "group_when"), cells);
    presentation::gui::GuiListModel result;
    std::unordered_set<std::uint32_t> seen;
    for (auto cell : cells)
    {
        const auto source = bridge.projector.Identity().Sources().at(cell);
        if (source && seen.insert(source).second)
            result.items.push_back({source, {}, {{"id", static_cast<std::int64_t>(source)}}});
    }
    if (result.items == previous->items || (previous->empty() && result.items.size() == brush.selection.size())) return true;
    result.revision = previous->revision + 1;
    data.SetList(key, std::move(result));
    bridge.gui->Invalidate();
    return true;
}

void SyncGui(Bridge& bridge)
{
    if (!bridge.gui || !bridge.gui->Available()) return;
    bridge.gui->Refresh();
    if (!bridge.pendingMode.empty() && Enabled(bridge, "mode_layers_when"))
    {
        bridge.gui->SetMode(bridge.pendingMode);
        bridge.pendingMode.clear();
        bridge.gui->Refresh();
    }
    if (bridge.guiRevision == bridge.gui->DataRevision()) return;
    const bool hoverEnabled = bridge.profile.properties.count("hover_source")
        && (!bridge.profile.properties.count("hover_when") || Enabled(bridge, "hover_when"));
    if (bridge.hoverEnabled && !hoverEnabled) map_host::PublishMapHover(&bridge, 0);
    bridge.hoverEnabled = hoverEnabled;
    ReconcileMarkerSelection(bridge);
    bridge.gui->Refresh();
    if (bridge.declared && bridge.declared->Session())
    {
        const auto mode = bridge.gui->Mode();
        const auto snapshot = bridge.declared->Session()->Runtime().AcquireQuerySnapshot();
        if (!snapshot || bridge.mapSnapshot.lock() != snapshot || bridge.publication != snapshot->Publication()
            || bridge.mapWorldRevision != snapshot->Revision() || bridge.mapTick != snapshot->Tick()
            || (mode && *mode != bridge.currentMode)
            || bridge.profile.properties.count("mode_rows." + (mode ? *mode : bridge.currentMode))
            || bridge.profile.properties.count("mode_layers." + (mode ? *mode : bridge.currentMode))
            || bridge.profile.properties.count("visibility_query") || bridge.profile.properties.count("icon_query"))
            Refresh(bridge, mode ? mode->c_str() : nullptr);
        RefreshBrush(bridge);
        ApplyFocus(bridge);
        ApplyZoom(bridge);
        if (const auto source = bridge.gui->SelectedSource())
        {
            const auto dense = bridge.Dense(*source);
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

void PublishCaptions(Bridge& bridge)
{
    auto& captions = bridge.captions;
    if (!captions) return;
    auto& gui = bridge.guiOpen ? *bridge.gui : *bridge.preparedGui;
    const auto& layer = captions->layer;
    gui.Frontend().SetLabels({}, layer.font, layer.fallbackFont, layer.pixels, layer.padding,
        layer.maxLabels, layer.placeholderX, layer.placeholderY, 0);
    captions->previous.reset();
    captions->visible.clear();
    captions->anchors.clear();
    captions->layer.Publish(*bridge.declared->Session(),
        [&](std::string_view key) { return gui.Model().Localize(key); });
    for (const auto& [source, text] : captions->layer.labels)
    {
        const auto found = bridge.Dense(source);
        double longitude = 0, latitude = 0;
        if (found && bridge.centroids.Find(found, longitude, latitude))
            captions->anchors.push_back({longitude, latitude, text});
    }
    if (std::getenv("DILLEN_DESKTOP_PROFILE"))
        std::clog << "DILLEN_MAP_LABELS anchors=" << captions->anchors.size() << std::endl;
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
    if (labels.snapshot && SameValue(*labels.snapshot, *published))
    {
        labels.snapshot = *published;
        return false;
    }
    const auto denseCells = [&](const Value& list) {
        map_native::AreaLayout::Cells cells;
        for (const auto& source : std::get<Value::List>(list.data))
        {
            const auto code = std::get<std::int64_t>(source.data);
            if (code <= 0 || code > UINT32_MAX) continue;
            const auto found = bridge.Dense(static_cast<std::uint32_t>(code));
            if (found) cells.push_back(found);
        }
        return cells;
    };
    const auto& data = std::get<Value::Object>(published->data);
    const auto* previous = labels.snapshot ? std::get_if<Value::Object>(&labels.snapshot->data) : nullptr;
    const bool terrainChanged = !previous || !SameValue(previous->at("water"), data.at("water"))
        || !SameValue(previous->at("blocked"), data.at("blocked"));
    if (terrainChanged)
        bridge.layout.Bind(bridge.raster, denseCells(data.at("water")), denseCells(data.at("blocked")));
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
        run.cells = bridge.layout.Connected(anchors.front(), denseCells(fields.at("members")), bridge.projector.AreaLinks());
        const auto old = labels.runs.find(key);
        if (!terrainChanged && old != labels.runs.end() && old->second.cells == run.cells
            && old->second.font == run.font && old->second.text == run.text)
            run.glyphs = std::move(old->second.glyphs);
        else
            run.glyphs = bridge.layout.Lay(run.cells, bridge.gui->Frontend().BitmapRun(run.font, run.text));
        fresh.emplace(key, std::move(run));
    }
    labels.runs.swap(fresh);
    labels.snapshot = *published;
    if (std::getenv("DILLEN_DESKTOP_PROFILE"))
        std::clog << "DILLEN_MAP_AREAS regions=" << labels.runs.size() << " placed="
            << std::count_if(labels.runs.begin(), labels.runs.end(), [](const auto& entry) { return !entry.second.glyphs.empty(); }) << std::endl;
    return true;
}

void ProjectAreas(Bridge& bridge, std::uint32_t width, std::uint32_t height, bool refresh = true)
{
    if (!bridge.gui || !bridge.gui->Available() || !width || !height || width > 32768 || height > 32768) return;
    const auto query = Setting(bridge, "area_query");
    if (query.empty()) return;
    auto& labels = bridge.areas;
    const auto& camera = bridge.camera.Camera();
    const auto gpu = presentation::BuildMapCameraGpuState(bridge.projection, camera, width, height);
    const auto& matrix = gpu.viewProjection;
    const auto altitude = MapAltitude(bridge, MarkerScale(bridge, gpu, height), height);
    if (altitude <= Number(bridge, "area_above", 0, true) || !Enabled(bridge, "area_when"))
    {
        if (labels.previous) bridge.gui->Frontend().SetOrientedGlyphs({});
        labels.previous.reset();
        return;
    }
    const bool changed = refresh && (!labels.snapshot || labels.revision != bridge.guiRevision) && RefreshAreas(bridge, query);
    if (refresh) labels.revision = bridge.guiRevision;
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
    if (!bridge.gui || !bridge.gui->Available() || !bridge.captions || bridge.captions->anchors.empty()
        || !width || !height || width > 32768 || height > 32768) return;
    auto& captions = *bridge.captions;
    auto& layer = captions.layer;
    const auto& camera = bridge.camera.Camera();
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
    const auto world = bridge.mapSnapshot.lock();
    const auto* catalog = bridge.projector.Catalog();
    const double opacity = world && catalog ? layer.Opacity(*world, *catalog, camera.distance, now) : 0;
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
        const auto& order = bridge.modeOrder;
        const auto current = std::find(order.begin(), order.end(), bridge.currentMode);
        if (current == order.end()) { message = "Current map mode is unavailable"; return false; }
        auto next = current;
        const bool includeLayers = !bridge.profile.properties.count("mode_layers_when") || Enabled(bridge, "mode_layers_when");
        do
        {
            if (++next == order.end()) next = order.begin();
        } while (next != current && !includeLayers && bridge.projector.Modes().Find(*next) == bridge.projector.Modes().Count());
        bridge.gui->SetMode(*next);
        return true;
    }
    if (operation == "focus")
    {
        const auto* value = bridge.gui->Model().PublishedValue(parameter("entity_source"));
        const auto* ref = value ? std::get_if<kernel::MechanismReference>(&value->data) : nullptr;
        if (ref && ref->kind == kernel::MechanismReferenceKind::Entity && ref->value)
        {
            const auto dense = bridge.projector.Identity().IndexFor(kernel::EntityId{ref->value});
            double longitude = 0, latitude = 0;
            if (bridge.publication && dense && bridge.entities[dense] == ref->value
                && bridge.centroids.Find(dense, longitude, latitude))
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

void PrepareGui(Bridge& bridge)
{
    if (bridge.guiOpen || bridge.preparedGui) return;
    std::vector<Asset> assets;
    assets.reserve(bridge.declared->PresentationAssets().size());
    for (const auto& asset : bridge.declared->PresentationAssets()) assets.push_back(Located(asset, bridge.contentRoot));
    auto candidate = std::make_unique<map_native::GuiSession>();
    candidate->Prepare(*bridge.declared, assets, bridge.sessionPath, bridge.contentRoot);
    if (candidate->Available())
    {
        bridge.overlay.modeIcons = {};
        bridge.overlay.baseIcons = {};
        bridge.overlayBindings = BindOverlay(bridge, *candidate);
        auto captions = std::make_unique<MapCaptions>();
        captions->layer.Bind(assets, *bridge.declared->Session());
        if (!captions->layer.font.empty()) bridge.captions = std::move(captions);
    }
    bridge.preparedGui = std::move(candidate);
}

void RefreshWorld(Bridge& bridge)
{
    if (bridge.guiOpen && bridge.gui->Available())
    {
        InvalidateGui(bridge);
        SyncGui(bridge);
    }
    else Refresh(bridge, nullptr);
}

struct MapProgress
{
    const char* operation;
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    bool profiling = std::getenv("DILLEN_DESKTOP_PROFILE") != nullptr;

    void operator()(const std::string& stage) const
    {
        if (profiling) std::clog << operation << " elapsed_ms="
            << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()
            << " stage=" << stage << std::endl;
    }
};

void SelectOpening(Bridge& bridge, std::int32_t year, std::int32_t month, std::int32_t day, const MapProgress& phase)
{
    auto date = bridge.initialDate;
    if (year != 0 || month != 0 || day != 0)
    {
        if (year < 0 || month < 1 || month > 12 || day < 1 || day > 31)
            throw std::runtime_error("Invalid selected date");
        date = parser::NativeStateDate{static_cast<std::uint32_t>(year), static_cast<std::uint32_t>(month),
            static_cast<std::uint32_t>(day)};
    }
    host::StandaloneSessionReport report;
    if (!bridge.declared->Select(date, report, phase)) throw std::runtime_error(Report(report));
    phase("preview");
}

}

namespace dillen::map_host {

#ifdef DILLEN_DESKTOP_SMOKE
MapIconSmokeFrame ReadMapIconSmoke(dillen_map_handle handle)
{
    auto& bridge = *static_cast<Bridge*>(handle);
    const auto& layer = bridge.overlay;
    MapIconSmokeFrame result;
    result.countersVisible = layer.markersVisible;
    result.counterStacks = layer.stacks.size();
    std::uint32_t departure = 0;
    if (layer.selection.size() == 1) result.selected = layer.selection.front();
    if (bridge.gui && result.selected)
    {
        result.selectedSource = bridge.gui->SelectedSource().value_or(0);
        departure = result.InspectOrders(bridge.gui->Model().Data());
    }
    for (const auto* projection : {&layer.modeIcons, &layer.baseIcons})
    {
        if (!projection->shown) continue;
        result.visible += projection->hits.size();
        for (const auto& visible : projection->hits)
        {
            const auto across = static_cast<int>(std::lround(visible.centreX));
            const auto down = static_cast<int>(std::lround(visible.centreY));
            if (result.selected && !Setting(bridge, "secondary_icon_when." + visible.source->graphic).empty()
                && ResolveSecondaryTarget(handle, 0, across, down) == visible.source->dense)
                result.orderTargets.push_back({across, down, visible.radius, visible.source->dense, 0, false});
            if (Setting(bridge, "icon_pick_class." + visible.source->graphic).empty()) continue;
            const auto hit = IconMarkerAt(bridge, across, down);
            if (hit && hit->dense == visible.source->dense && hit->graphic == visible.source->graphic)
                result.targets.push_back({across, down, visible.radius, hit->dense, hit->id, hit->front});
        }
    }
    if (departure)
        result.CheckHarbourPath(layer.paths, bridge.raster.width, bridge.Dense(departure),
            bridge.Dense(result.selectedSource), [&](double east, double north, int& horizontal, int& vertical) {
                return layer.view && ScreenPoint(bridge, *layer.view, east / bridge.raster.width,
                    1 - north / bridge.raster.height, layer.width, layer.height, horizontal, vertical);
            });
    return result;
}
#endif

void UpdateFrame(dillen_map_handle handle, double elapsed, const TickDispatcher& dispatch)
{
    auto& bridge = *static_cast<Bridge*>(handle);
    Gui(bridge).Update(elapsed, dispatch);
    SyncGui(bridge);
}

void DrawProjected(dillen_map_handle handle, const presentation::MapCameraController& camera,
    std::uint32_t width, std::uint32_t height, dillen_gui_frame& output)
{
    auto& bridge = *static_cast<Bridge*>(handle);
    struct Restore
    {
        Bridge& bridge;
        presentation::MapCameraController saved;
        ~Restore() { bridge.camera = std::move(saved); }
    } restore{bridge, std::exchange(bridge.camera, camera)};
    ProjectAreas(bridge, width, height, false);
    ProjectCaptions(bridge, width, height);
    ProjectOverlay(bridge, width, height);
    Gui(bridge).Draw(width, height, output, false);
}

MapLayerVersions ReadLayerVersions(dillen_map_handle handle)
{
    const auto& bridge = *static_cast<const Bridge*>(handle);
    return {bridge.paletteVersion, bridge.visibilityVersion, bridge.groupVersion, bridge.modeVersion, bridge.mapTick,
        bridge.projected->treeVariants, bridge.hoverEnabled};
}

std::uint32_t ResolveSecondaryTarget(dillen_map_handle handle, std::uint32_t dense, int pixelX, int pixelY)
{
    auto& bridge = *static_cast<Bridge*>(handle);
    if (!bridge.gui || !bridge.gui->Available() || !bridge.overlay.enabled
        || bridge.guiRevision != bridge.gui->DataRevision() || !Enabled(bridge, "icon_pick_when")
        || !Enabled(bridge, "secondary_when")) return dense;
    for (const auto* layer : {&bridge.overlay.modeIcons, &bridge.overlay.baseIcons})
    {
        if (!layer->shown) continue;
        for (auto hit = layer->hits.rbegin(); hit != layer->hits.rend(); ++hit)
        {
            if (!ContainsIcon(*hit, pixelX, pixelY)) continue;
            const auto& icon = *hit->source;
            if (icon.dense && icon.dense < bridge.entities.size() && bridge.entities[icon.dense]
                && Enabled(bridge, ("secondary_icon_when." + icon.graphic).c_str())) return icon.dense;
        }
    }
    return dense;
}

void PublishMapHover(dillen_map_handle handle, std::uint32_t dense)
{
    auto& bridge = *static_cast<Bridge*>(handle);
    if (!bridge.gui || !bridge.gui->Available() || !bridge.hoverEnabled) return;
    const auto target = Setting(bridge, "hover_source");
    if (target.empty()) return;
    const auto& sources = bridge.projector.Identity().Sources();
    const std::int64_t source = dense < sources.size() && bridge.mapWorld ? sources[dense] : 0;
    auto& data = bridge.gui->Model().Data();
    if (data.Find(target) && IntegerValue(data.Find(target)) == source) return;
    data.Set(target, source);
    bridge.gui->Invalidate();
}

presentation::MapCameraController ReadCamera(dillen_map_handle handle)
{
    return static_cast<Bridge*>(handle)->camera;
}

presentation::ProvinceCentroids ReadAnchors(dillen_map_handle handle)
{
    return static_cast<Bridge*>(handle)->centroids;
}

dillen_map_camera_state ProjectCamera(const presentation::MapCameraController& controller,
    std::uint32_t viewport_width, std::uint32_t viewport_height)
{
    const auto& camera = controller.Camera();
    const auto view = presentation::BuildMapViewMatrix(controller.Projection(), presentation::CameraInGridSpace(camera));
    const auto gpu = presentation::BuildMapCameraGpuState(controller.Projection(), camera, viewport_width, viewport_height);
    dillen_map_camera_state result{};
    result.struct_size = sizeof(result);
    result.abi_version = kAbi;
    result.look_at_u = camera.lookAtU; result.look_at_v = camera.lookAtV;
    result.distance = camera.distance; result.bend = camera.bend;
    result.orientation_v = camera.orientationV;
    result.map_aspect = controller.Projection().Aspect();
    result.map_offset = presentation::WrapMapLongitude(camera.lookAtU - 0.5);
    result.latitude_degrees = controller.LookAtLatitudeDegrees();
    result.polar_padding = presentation::MapPolarPadding(controller.Projection(), camera.bend);
    result.orientation_locked = camera.orientationLocked ? 1u : 0u;
    result.mode = static_cast<std::uint32_t>(controller.Mode());
    std::copy(view.begin(), view.end(), result.view_row_major);
    std::copy(gpu.viewProjection.begin(), gpu.viewProjection.end(), result.gl_view_projection_column_major);
    return result;
}

}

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

static std::int32_t PrepareMapSession(dillen_map_handle handle, const char* session_path,
    const char* content_root, host::SessionPreparation preparation,
    std::int32_t year = 0, std::int32_t month = 0, std::int32_t day = 0)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!session_path || !*session_path) throw std::runtime_error("Session path is empty");
        const auto path = std::filesystem::absolute(std::filesystem::u8path(session_path));
        auto candidate = std::make_unique<Bridge>();
        candidate->declared = std::make_unique<host::DeclaredSession>();
        candidate->sessionPath = path;
        host::StandaloneSessionReport report;
        if (!candidate->declared->Prepare(path, report, preparation)) throw std::runtime_error(Report(report));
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
        std::string manifest = Properties(candidate->profile.properties);
        for (const auto& resource : candidate->resources)
            manifest += Quoted(resource.asset.canonicalName) + Quoted(resource.asset.kind)
                + Quoted(resource.asset.assetDigest) + Properties(resource.asset.properties);
        candidate->mapDigest = kernel::ComputeContentDigest(manifest);
        candidate->resourcesJson = ResourceMetadata(*candidate);
        std::swap(bridge, *candidate);
        try
        {
            if (preparation == host::SessionPreparation::Frozen)
            {
                const MapProgress phase{"DILLEN_MAP_PREPARE"};
                SelectOpening(bridge, year, month, day, phase);
                BindMap(bridge, bridge.declared->Session()->Catalog());
                phase("map_bound");
                PrepareGui(bridge);
                phase("gui_bound");
                RefreshWorld(bridge);
                phase("published");
            }
            bridge.metadata = Metadata(bridge);
        }
        catch (...)
        {
            std::swap(bridge, *candidate);
            throw;
        }
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_prepare(dillen_map_handle handle,
    const char* session_path, const char* content_root)
{
    return dillen_map_prepare_at(handle, session_path, content_root, 0, 0, 0);
}

std::int32_t DILLEN_MAP_CALL dillen_map_prepare_at(dillen_map_handle handle,
    const char* session_path, const char* content_root, std::int32_t year, std::int32_t month, std::int32_t day)
{
    return PrepareMapSession(handle, session_path, content_root, host::SessionPreparation::Frozen, year, month, day);
}

std::int32_t DILLEN_MAP_CALL dillen_map_export_session(dillen_map_handle handle,
    const char* session_path, const char* content_root, const char* directory)
{
    const auto prepared = PrepareMapSession(handle, session_path, content_root, host::SessionPreparation::ContentOnly);
    if (!prepared) return prepared;
    const auto result = dillen_map_export_inputs(handle, directory);
    static_cast<Bridge*>(handle)->declared.reset();
    return result;
}

const char* DILLEN_MAP_CALL dillen_map_graphical_mode(dillen_map_handle handle)
{
    const auto& properties = static_cast<Bridge*>(handle)->profile.properties;
    const auto found = properties.find("graphical_mode");
    return found == properties.end() ? "" : found->second.c_str();
}

const char* DILLEN_MAP_CALL dillen_map_current_mode(dillen_map_handle handle)
{
    return static_cast<Bridge*>(handle)->currentMode.c_str();
}

const char* DILLEN_MAP_CALL dillen_map_digest(dillen_map_handle handle)
{
    return static_cast<Bridge*>(handle)->mapDigest.c_str();
}

std::int32_t DILLEN_MAP_CALL dillen_map_export_inputs(dillen_map_handle handle, const char* directory)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!bridge.prepared || !directory || !*directory) throw std::runtime_error("Missing map input destination");
        const auto folder = std::filesystem::u8path(directory);
        std::filesystem::create_directories(folder);
        const auto write = [&](const std::string& name, const void* data, std::size_t count) {
            std::ofstream output(folder / name, std::ios::binary | std::ios::trunc);
            output.exceptions(std::ios::failbit | std::ios::badbit);
            output.write(static_cast<const char*>(data), static_cast<std::streamsize>(count));
            output.close();
        };
        const auto anchors = ExportIconAnchors(bridge);
        write("icon-anchors.json", anchors.data(), anchors.size());
        write("metadata.json", bridge.metadata.data(), bridge.metadata.size());
        const auto buffer = [&](const std::string& name, std::uint32_t kind, std::uint32_t index) {
            dillen_map_buffer data{};
            data.struct_size = sizeof(data);
            if (!dillen_map_get_buffer(handle, kind, index, &data)) throw std::runtime_error(bridge.error);
            write(name, data.data, data.byte_count);
        };
        buffer("1.bin", DILLEN_MAP_PROVINCE_INDICES, 0);
        buffer("2.bin", DILLEN_MAP_SOURCE_IDS, 0);
        for (std::uint32_t index = 0; index < bridge.resources.size(); ++index)
        {
            auto& resource = bridge.resources[index];
            if (resource.bufferKind != DILLEN_MAP_TEXTURE_RESOURCE && resource.asset.kind != "map_terrain_raw"
                && resource.asset.kind != "map_pattern_mask") continue;
            buffer("resource-" + std::to_string(index) + ".bin", resource.bufferKind, index);
            dillen_map_release_resource(handle, index);
        }
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_set_icon_anchors(dillen_map_handle handle,
    const char* key, const std::uint32_t* indices, const double* coordinates, std::uint32_t count)
{
    return Call(handle, [&](Bridge& bridge) {
        const auto extent = bridge.projector.Identity().Sources().size();
        if (!bridge.prepared || !key || !*key || !indices || !coordinates || !count || count >= extent
            || bridge.anchors.count(key))
            throw std::runtime_error("Invalid prepared map icon anchor group");
        Bridge::Anchors::mapped_type points(extent);
        for (std::uint32_t index = 0; index < count; ++index)
        {
            const auto dense = indices[index];
            const auto horizontal = coordinates[2 * index];
            const auto vertical = coordinates[2 * index + 1];
            if (!dense || dense >= extent || points[dense] || !std::isfinite(horizontal) || !std::isfinite(vertical))
                throw std::runtime_error("Invalid prepared map icon anchor");
            points[dense] = presentation::MapModeIcon::Point{horizontal, vertical};
        }
        bridge.anchors.emplace(key, std::move(points));
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_select(dillen_map_handle handle,
    std::int32_t year, std::int32_t month, std::int32_t day)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!bridge.prepared || !bridge.declared || !bridge.projector.Catalog() || (!bridge.guiOpen && !bridge.preparedGui))
            throw std::runtime_error("Prepare a session before selecting a world");
        const MapProgress phase{"DILLEN_MAP_SELECT"};
        SelectOpening(bridge, year, month, day, phase);
        if (bridge.guiOpen) bridge.gui->SyncSelectedDate();
        RefreshWorld(bridge);
        phase("published");
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_begin(dillen_map_handle handle)
{
    return Call(handle, [&](Bridge& bridge) {
        if (!bridge.declared) throw std::runtime_error("No prepared session");
        host::StandaloneSessionReport report;
        if (!bridge.mapWorld || bridge.mapWorld != bridge.declared->Session())
            throw std::runtime_error("Select and bind a world before beginning");
        if (!bridge.declared->Begin(report)) throw std::runtime_error(Report(report));
        RefreshWorld(bridge);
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
        if (*completed) RefreshWorld(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_map_refresh(dillen_map_handle handle, const char* mode_id)
{
    return Call(handle, [&](Bridge& bridge) {
        if (mode_id && *mode_id && !bridge.modeOrder.empty())
        {
            const std::string requested(mode_id);
            if (std::find(bridge.modeOrder.begin(), bridge.modeOrder.end(), requested) == bridge.modeOrder.end())
                throw std::invalid_argument("Unknown map mode: " + requested);
            bridge.pendingMode.clear();
            if (bridge.profile.properties.count("mode_layers_when")
                && bridge.projector.Modes().Find(requested) == bridge.projector.Modes().Count()
                && ((bridge.preparedGui && bridge.preparedGui->Available())
                    || (bridge.gui && bridge.gui->Available() && !Enabled(bridge, "mode_layers_when"))))
            {
                bridge.pendingMode = requested;
                return;
            }
        }
        if (bridge.gui && bridge.gui->Available() && bridge.declared && bridge.declared->Session())
        {
            if (mode_id && *mode_id) bridge.gui->SetMode(mode_id);
            else bridge.gui->Invalidate();
            SyncGui(bridge);
        }
        else Refresh(bridge, mode_id);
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
        output->mode_count = static_cast<std::uint32_t>(bridge.modeOrder.size());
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
        *palette = bridge.paletteVersion + bridge.visibilityVersion;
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
        case DILLEN_MAP_SOURCE_IDS: Buffer(bridge.projector.Identity().Sources(), *output); return;
        case DILLEN_MAP_ENTITY_IDS: Buffer(bridge.entities, *output); return;
        case DILLEN_MAP_PALETTE: Buffer(bridge.brush.active ? bridge.brush.palette : bridge.projected->palette, *output); return;
        case DILLEN_MAP_PATTERN_PALETTE: Buffer(bridge.brush.active ? bridge.brush.pattern : bridge.projected->pattern, *output); return;
        case DILLEN_MAP_VISIBILITY: Buffer(bridge.projected->visibility, *output); return;
        case DILLEN_MAP_OVERLAY_LINKS: Buffer(bridge.overlay.links, *output); return;
        case DILLEN_MAP_OVERLAY_PATHS: Buffer(bridge.overlay.paths, *output); return;
        case DILLEN_MAP_BOUNDARY_GROUPS: Buffer(bridge.projected->groups, *output); return;
        default: break;
        }
        auto& resource = bridge.ResourceAt(resource_index);
        if (kind != resource.bufferKind || kind == 0)
            throw std::runtime_error("Requested buffer kind does not match this map resource");
        LoadResource(resource);
        if (kind == DILLEN_MAP_BYTE_RESOURCE)
        {
            Buffer(resource.raster->values, *output, resource.raster->width, resource.raster->height);
        }
        else if (kind == DILLEN_MAP_TEXTURE_RESOURCE)
        {
            const auto& texture = *resource.texture;
            const auto layers = texture.gridColumns && texture.gridRows ? texture.gridColumns * texture.gridRows : 1;
            Buffer(texture.rgba, *output, texture.width, texture.height, layers);
        }
        else if (kind == DILLEN_MAP_RAW_RESOURCE)
        {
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
        *output = dillen::map_host::ProjectCamera(bridge.camera, viewport_width, viewport_height);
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
        output->source_id = dense_index < bridge.projector.Identity().Sources().size() ? bridge.projector.Identity().Sources()[dense_index] : 0;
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
        if (bridge.guiOpen) return;
        if (!bridge.preparedGui) throw std::runtime_error("GUI preparation did not complete");
        auto& candidate = *bridge.preparedGui;
        candidate.Activate();
        if (candidate.Available())
        {
            BindCamera(bridge, candidate);
            candidate.Model().SetHostOperation([&bridge](const auto& operation, const auto& action, auto& message) {
                return MapOperation(bridge, operation, action, message);
            });
        }
        bridge.gui = std::move(bridge.preparedGui);
        bridge.guiOpen = true;
        bridge.areas = {};
        bridge.guiRevision = 0;
        SyncGui(bridge);
    });
}

std::int32_t DILLEN_MAP_CALL dillen_gui_close(dillen_map_handle handle)
{
    return Call(handle, [&](Bridge& bridge) {
        if (bridge.guiOpen)
        {
            if (bridge.gui->Available())
            {
                auto& frontend = bridge.gui->Frontend();
                frontend.SetImages({});
                frontend.SetOrientedGlyphs({});
                if (bridge.captions)
                {
                    const auto& layer = bridge.captions->layer;
                    frontend.SetLabels({}, layer.font, layer.fallbackFont, layer.pixels, layer.padding,
                        layer.maxLabels, layer.placeholderX, layer.placeholderY, 0);
                }
            }
            if (bridge.brush.active)
            {
                bridge.brush = {};
                ++bridge.paletteVersion;
                ++bridge.revision;
            }
            bridge.preparedGui = std::move(bridge.gui);
            bridge.guiOpen = false;
        }
        if (bridge.captions) bridge.captions->previous.reset();
        bridge.areas = {};
        bridge.overlay = {};
        bridge.guiRevision = 0;
    });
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
        dillen::map_host::UpdateFrame(&bridge, elapsed_seconds, {});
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
        Gui(bridge).Pointer(x, y, flags & ~static_cast<std::uint32_t>(DILLEN_POINTER_MODIFIERS), wheel, *consumed);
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
            || !bridge.gui->Available() || !Enabled(bridge, "overlay_when")) return;
        const auto* brush = bridge.brush.active;
        const bool capture = brush && BrushEnabled(bridge, *brush, "secondary_when");
        if (!capture && !Enabled(bridge, "secondary_when")) return;
        if (ExtendBrush(bridge, dense, modifiers, "shift_secondary_when"))
        {
            *consumed = 1;
            SyncGui(bridge);
            return;
        }
        const auto previous = bridge.gui->SelectedSource();
        const auto selected = bridge.projector.Identity().Sources().at(dense);
        const bool retarget = capture || Enabled(bridge, "secondary_retarget_when");
        if (retarget && Enabled(bridge, "secondary_relative_when"))
        {
            *consumed = 1;
            if (!previous || *previous == selected) return;
            const auto origin = bridge.Dense(*previous);
            double east = 0, north = 0;
            if (!MapOffset(bridge, origin, dense, east, north)) return;
            const double bearing = MapBearing(east, north);
            auto& data = bridge.gui->Model().Data();
            if (capture)
            {
                const auto& key = Required(*brush, "selection_list");
                if (const auto* rows = data.FindList(key); rows && !rows->empty())
                    data.SetList(key, {{}, rows->revision + 1});
            }
            data.Set(Required(bridge.profile, "secondary_distance_milli"),
                static_cast<std::int64_t>(std::llround(MapLength(bridge, east, north, capture && Number(*brush, "wrap_distance")) * 1000.0)));
            if (Enabled(bridge, "secondary_bearing_when"))
                data.Set(Required(bridge.profile, "secondary_bearing_milli"),
                    static_cast<std::int64_t>(std::llround((bearing + 360.0) * 1000.0) % 360000));
            bridge.gui->Invalidate();
            SyncGui(bridge);
            return;
        }
        bridge.gui->SetSelectedSource(selected);
        try
        {
            const bool group = bridge.overlay.selection.size() > 1;
            const char* action = dillen::map_native::SecondaryActionKey(bridge.profile.properties, group, modifiers);
            bridge.gui->Action(Required(bridge.profile, retarget ? "secondary_retarget_action" : action));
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
    return dillen_gui_map_pick_modified(handle, dense, x, y, 0, consumed);
}

std::int32_t DILLEN_MAP_CALL dillen_gui_map_pick_modified(dillen_map_handle handle,
    std::uint32_t dense, std::int32_t x, std::int32_t y, std::uint32_t modifiers, std::uint32_t* consumed)
{
    if (consumed) *consumed = 0;
    return Call(handle, [&](Bridge& bridge) {
        if (!consumed) throw std::runtime_error("GUI consumed output is null");
        if (dense > bridge.raster.provinceCount) throw std::runtime_error("Picked province index is outside the identity raster");
        if (!dense) return;
        if (dense >= bridge.projector.Identity().Sources().size() || dense >= bridge.entities.size() || !bridge.entities[dense])
            throw std::runtime_error("Picked province has no current Dillen Entity");
        if (modifiers & DILLEN_POINTER_SHIFT) SyncGui(bridge);
        if (ExtendBrush(bridge, dense, modifiers, "shift_primary_when")) *consumed = 1;
        else Gui(bridge).Pick(bridge.projector.Identity().Sources()[dense], x, y, *consumed);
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
