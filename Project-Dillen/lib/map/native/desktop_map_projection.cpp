#include "desktop_map_projection.hpp"

#include <algorithm>
#include <map>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <utility>

#include "algorithm_execution_budget.hpp"
#include "gui_data.hpp"
#include "map_mode.hpp"
#include "parse_unsigned.hpp"
#include "query_evaluator.hpp"

namespace dillen::desktop {

namespace {

using Asset = presentation_contract::PresentationAsset;
using Assets = std::vector<Asset>;

const std::string& Property(const Asset& asset, const char* key)
{
    const auto entry = asset.properties.find(key);
    if (entry == asset.properties.end() || entry->second.empty())
        throw std::runtime_error(asset.canonicalName + ": missing " + key);
    return entry->second;
}

std::uint32_t Unsigned(const Asset& asset, const char* key, std::uint32_t limit)
{
    std::uint64_t number = 0;
    if (!presentation::ParseUnsignedDecimal(Property(asset, key), limit, number))
        throw std::runtime_error(asset.canonicalName + ": invalid " + key);
    return static_cast<std::uint32_t>(number);
}

const Asset& Profile(const Assets& assets)
{
    const Asset* profile = nullptr;
    for (const auto& asset : assets)
        if (asset.kind == "desktop_map")
        {
            if (profile) throw std::runtime_error("multiple desktop_map declarations");
            profile = &asset;
        }
    if (!profile) throw std::runtime_error("missing desktop_map declaration");
    return *profile;
}

const Asset& Reference(const Assets& assets, const Asset& profile, const char* key, const char* kind)
{
    const auto& name = Property(profile, key);
    const auto found = std::find_if(assets.begin(), assets.end(),
        [&](const Asset& asset) { return asset.canonicalName == name; });
    if (found == assets.end() || found->kind != kind)
        throw std::runtime_error(profile.canonicalName + ": " + key + " requires " + kind + " asset " + name);
    return *found;
}

Asset Located(Asset asset, const std::filesystem::path& root)
{
    // Match the native-path representation expected by the existing loaders;
    // the authored payload text is UTF-8 and is decoded explicitly first.
    auto directory = std::filesystem::path(asset.source.physicalDirectory);
    const auto payload = std::filesystem::u8path(asset.assetPath);
    if (!asset.assetPath.empty() && directory.is_relative())
    {
        if (directory.empty() || std::filesystem::is_regular_file(root / directory / payload)
            || !std::filesystem::is_regular_file(directory / payload))
            directory = root / directory;
        asset.source.physicalDirectory = std::filesystem::absolute(directory).lexically_normal().string();
    }
    asset.assetPath = payload.string();
    return asset;
}

struct MapAssets
{
    explicit MapAssets(const Assets& assets) : profile(Profile(assets)),
        raster(Reference(assets, profile, "raster", "map_index_raster")),
        ids(Reference(assets, profile, "source_ids", "map_province_ids")),
        modes(Reference(assets, profile, "mode_set", "map_mode_set")),
        fingerprint(presentation_contract::ComputePresentationFingerprint({profile, raster, ids, modes})) {}

    const Asset& profile;
    const Asset& raster;
    const Asset& ids;
    const Asset& modes;
    presentation_contract::PresentationFingerprint fingerprint;
};

std::vector<std::uint16_t> ProjectGroups(const Asset& profile, const kernel::FrozenRuntimeCatalog& catalog,
    const presentation::MapEntityIndex& index, const runtime::WorldQuerySnapshot& world)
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
        throw std::runtime_error(profile.canonicalName + ": expected a zero_or_one entity boundary_group query: " + why);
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
        groups[dense] = partitions.try_emplace(std::make_tuple(key->kind, key->type, key->value),
            static_cast<std::uint16_t>(partitions.size() + 1)).first->second;
    }
    return groups;
}

}

std::string MapBaseMode(const Asset& profile, const std::string& mode)
{
    const auto found = profile.properties.find("mode_base." + mode);
    return found == profile.properties.end() ? mode : found->second;
}

void ProjectMapColours(const Asset& profile, const std::string& mode, const presentation::MapEntityIndex& index,
    const presentation::gui::GuiDataRegistry* data, std::vector<std::uint32_t>& palette, std::vector<std::uint32_t>& pattern)
{
    const auto declared = profile.properties.find("mode_rows." + mode);
    if (declared == profile.properties.end()) return;
    const auto* rows = data ? data->FindList(declared->second) : nullptr;
    if (!rows) throw std::runtime_error("Map layer unavailable: " + declared->second);
    const auto& red = Property(profile, "mode_red");
    const auto& green = Property(profile, "mode_green");
    const auto& blue = Property(profile, "mode_blue");
    std::unordered_map<std::uint64_t, std::uint32_t> colours;
    colours.reserve(rows->items.size());
    for (const auto& row : rows->items)
    {
        const auto channel = [&](const std::string& field) {
            const auto* raw = row.Find(field);
            const auto* value = raw ? std::get_if<std::int64_t>(raw) : nullptr;
            if (!value || *value < 0 || *value > 255)
                throw std::runtime_error("Invalid map colour: " + declared->second + "." + field);
            return static_cast<std::uint32_t>(*value);
        };
        const auto colour = 0xFF000000u | channel(red) | channel(green) << 8 | channel(blue) << 16;
        if (!row.id || !colours.emplace(row.id, colour).second)
            throw std::runtime_error("Invalid or duplicate map layer identity: " + std::to_string(row.id));
    }
    pattern.clear();
    for (std::uint32_t dense = 1; dense <= index.Count(); ++dense)
    {
        const auto found = colours.find(index.SourceIdFor(dense));
        if (found == colours.end()) continue;
        palette.at(dense) = found->second;
        colours.erase(found);
    }
    if (!colours.empty()) throw std::runtime_error("Map layer references unmapped source: " + declared->second);
}

std::shared_ptr<const DesktopMapProjection> BuildDesktopMapProjection(const Assets& assets,
    const std::filesystem::path& contentRoot, const kernel::FrozenRuntimeCatalog& catalog,
    const runtime::WorldQuerySnapshot& published, std::string& message, std::string_view mode,
    const presentation::gui::GuiDataRegistry* data)
{
    message.clear();
    try
    {
        if (!published.IsPublished()) throw std::runtime_error("map projection requires a published snapshot");
        const MapAssets source(assets);
        presentation::PresentationView view(std::make_shared<const runtime::WorldQuerySnapshot>(published));
        presentation::MapEntityIndex index;
        std::string why;
        if (index.Bind(catalog, Located(source.ids, contentRoot), why) != presentation::MapEntityIndexStatus::Ok)
            throw std::runtime_error(source.ids.canonicalName + ": " + why);
        if (index.Count() != Unsigned(source.raster, "province_count", 65534)
            || index.Resolve(view) != presentation::MapEntityIndexStatus::Ok || !index.Resolved())
            throw std::runtime_error(source.ids.canonicalName + ": no matching map identity projection");
        presentation::MapModeSet modes;
        if (modes.Bind(catalog, source.modes, why) != presentation::MapModeStatus::Ok)
            throw std::runtime_error(source.modes.canonicalName + ": " + why);
        const auto selected = mode.empty() ? Property(source.profile, "initial_mode") : std::string(mode);
        if (modes.Refresh(view, index, modes.Find(MapBaseMode(source.profile, selected))) != presentation::MapModeStatus::Ok)
            throw std::runtime_error(source.modes.canonicalName + ": cannot project mode " + selected);
        auto projection = std::make_shared<DesktopMapProjection>();
        projection->fingerprint = source.fingerprint;
        projection->palette = modes.Palette();
        projection->pattern = modes.PatternPalette();
        ProjectMapColours(source.profile, selected, index, data, projection->palette, projection->pattern);
        projection->groups = ProjectGroups(source.profile, catalog, index, view.World());
        return projection;
    }
    catch (const std::exception& error) { message = error.what(); return {}; }
}

}
