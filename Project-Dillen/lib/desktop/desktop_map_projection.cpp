#include "desktop_map_projection.hpp"

#include <algorithm>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>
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

struct PartitionHash
{
    std::size_t operator()(const kernel::MechanismReference& key) const noexcept
    {
        return std::hash<std::uint64_t>{}(key.value) ^ (std::hash<std::uint64_t>{}(key.type) << 1)
            ^ static_cast<std::size_t>(key.kind);
    }
};

std::vector<std::vector<std::uint32_t>> ProjectAreaLinks(const Asset& profile,
    const kernel::CompiledQueryBinding& compiled, const kernel::FrozenRuntimeCatalog& catalog,
    const presentation::MapEntityIndex& index, const runtime::WorldQuerySnapshot& world)
{
    const kernel::AlgorithmExecutionPolicy policy;
    std::vector<std::vector<std::uint32_t>> links(static_cast<std::size_t>(index.Count()) + 1);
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
                throw std::runtime_error(profile.canonicalName + ": expected map adjacency entity references");
            if (const auto neighbor = index.IndexFor(kernel::EntityId{key->value})) links[dense].push_back(neighbor);
        }
    }
    return links;
}

bool SameSource(std::optional<kernel::MechanismValue>& previous, const kernel::MechanismValue* current)
{
    if (!current) return !previous;
    if (!previous) return false;
    using Object = kernel::MechanismValue::Object;
    const auto* oldFields = std::get_if<Object>(&previous->data);
    const auto* newFields = std::get_if<Object>(&current->data);
    if (oldFields && newFields && oldFields->StorageIdentity() == newFields->StorageIdentity()) return true;
    if (!(*previous == *current)) return false;
    previous = *current;
    return true;
}

std::vector<std::uint8_t> ProjectVisibility(const std::string& query, const kernel::MechanismValue& value,
    const presentation::MapEntityIndex& index)
{
    const auto* sources = std::get_if<kernel::MechanismValue::Object>(&value.data);
    if (!sources) throw std::runtime_error(query + ": expected grouped visibility references");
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
    std::vector<std::uint8_t> result(static_cast<std::size_t>(index.Count()) + 1);
    for (std::uint32_t dense = 1; dense <= index.Count(); ++dense)
        result[dense] = visible.count(index.EntityFor(dense).value) != 0;
    return result;
}

std::vector<std::uint16_t> ProjectGroups(const Asset& profile, const std::optional<kernel::CompiledQueryBinding>& query,
    const std::optional<kernel::CompiledQueryBinding>& fallback,
    const kernel::FrozenRuntimeCatalog& catalog,
    const presentation::MapEntityIndex& index, const runtime::WorldQuerySnapshot& world)
{
    std::vector<std::uint16_t> groups(static_cast<std::size_t>(index.Count()) + 1);
    if (!query) return groups;
    std::unordered_map<kernel::MechanismReference, std::uint16_t, PartitionHash> partitions;
    const kernel::AlgorithmExecutionPolicy policy;
    for (std::uint32_t dense = 1; dense <= index.Count(); ++dense)
    {
        const auto subject = index.EntityFor(dense);
        if (!subject) continue;
        runtime::AlgorithmExecutionBudget budget(policy);
        const auto missing = [](const auto& result) {
            return result.status == runtime::QueryEvaluationStatus::Empty
                || result.status == runtime::QueryEvaluationStatus::Missing || (result && result.items.empty());
        };
        auto result = runtime::EvaluateQueryBinding(*query, world, catalog,
            {kernel::QuerySubjectKind::Entity, subject.value}, budget);
        if (missing(result) && fallback)
            result = runtime::EvaluateQueryBinding(*fallback, world, catalog,
                {kernel::QuerySubjectKind::Entity, subject.value}, budget);
        if (missing(result)) continue;
        const auto* key = result && result.items.size() == 1
            ? std::get_if<kernel::MechanismReference>(&result.items.front().value.data) : nullptr;
        if (!key || !key->value)
            throw std::runtime_error(profile.canonicalName + ": invalid boundary_group for source "
                + std::to_string(index.SourceIdFor(dense)) + ": " + result.message);
        groups[dense] = partitions.try_emplace(*key,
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
    std::unordered_set<std::uint64_t> seen;
    seen.reserve(rows->items.size());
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
        if (!row.id || !seen.insert(row.id).second)
            throw std::runtime_error("Invalid or duplicate map layer identity: " + std::to_string(row.id));
        const auto dense = row.id > UINT32_MAX ? 0u : index.IndexForSource(static_cast<std::uint32_t>(row.id));
        if (!dense) throw std::runtime_error("Map layer references unmapped source: " + declared->second);
        palette.at(dense) = colour;
    }
    pattern.clear();
}

bool DesktopMapProjector::Prepare(const Assets& assets, const std::filesystem::path& contentRoot,
    std::string& message, std::vector<std::uint8_t>* sourcePayload)
{
    message.clear();
    try
    {
        const MapAssets source(assets);
        DesktopMapProjector candidate;
        std::string why;
        if (candidate.index_.LoadSources(Located(source.ids, contentRoot), why, sourcePayload)
            != presentation::MapEntityIndexStatus::Ok)
            throw std::runtime_error(source.ids.canonicalName + ": " + why);
        if (candidate.index_.Count() != Unsigned(source.raster, "province_count", 65534))
            throw std::runtime_error(source.ids.canonicalName + ": province count does not match the raster");
        candidate.profile_ = source.profile;
        candidate.modesAsset_ = source.modes;
        candidate.fingerprint_ = source.fingerprint;
        *this = std::move(candidate);
        return true;
    }
    catch (const std::exception& error) { message = error.what(); return false; }
}

bool DesktopMapProjector::BindCatalog(const kernel::FrozenRuntimeCatalog& catalog, std::string& message)
{
    message.clear();
    if (catalog_ == &catalog) return true;
    if (catalog_) { message = "map binding belongs to a different catalog"; return false; }
    if (index_.BindCatalog(catalog, message) != presentation::MapEntityIndexStatus::Ok) return false;
    if (modes_.Bind(catalog, modesAsset_, message) != presentation::MapModeStatus::Ok) return false;
    const auto bindGroup = [&](const char* name, std::optional<kernel::CompiledQueryBinding>& compiled) {
        const auto query = std::find_if(profile_.queries.begin(), profile_.queries.end(),
            [name](const auto& item) { return item.name == name; });
        if (query == profile_.queries.end()) return true;
        std::string why;
        if (query->binding.subject != kernel::QuerySubjectKind::Entity
            || query->binding.cardinality != kernel::QueryCardinality::ZeroOrOne
            || !kernel::CompileQueryBinding(query->binding, catalog, compiled.emplace(), why))
        {
            message = profile_.canonicalName + ": expected a zero_or_one entity query for " + name + ": " + why;
            return false;
        }
        return true;
    };
    if (!bindGroup("boundary_group", boundary_) || !bindGroup("boundary_group_fallback", boundaryFallback_))
        return false;
    if (boundaryFallback_ && !boundary_)
    {
        message = profile_.canonicalName + ": boundary_group_fallback requires boundary_group";
        return false;
    }
    const auto links = std::find_if(profile_.queries.begin(), profile_.queries.end(),
        [](const auto& item) { return item.name == "area_static_links"; });
    if (links != profile_.queries.end() || profile_.properties.count("area_query"))
    {
        std::string why;
        if (links == profile_.queries.end() || links->binding.subject != kernel::QuerySubjectKind::Entity
            || links->binding.cardinality != kernel::QueryCardinality::Many
            || !kernel::CompileQueryBinding(links->binding, catalog, adjacency_.emplace(), why))
        {
            message = profile_.canonicalName + ": expected many entity area_static_links query: " + why;
            return false;
        }
    }
    catalog_ = &catalog;
    return true;
}

bool DesktopMapProjector::Bind(const Assets& assets, const std::filesystem::path& contentRoot,
    const kernel::FrozenRuntimeCatalog& catalog, std::string& message)
{
    DesktopMapProjector candidate;
    if (!candidate.Prepare(assets, contentRoot, message) || !candidate.BindCatalog(catalog, message)) return false;
    *this = std::move(candidate);
    return true;
}

void DesktopMapProjector::ClearPublication() noexcept
{
    index_.ClearResolution();
    snapshot_.reset();
    paletteDependencies_ = {};
    groupDependencies_ = {};
    linkDependencies_ = {};
    links_.clear();
    layerSource_.reset();
    iconSource_.reset();
    frameSource_.reset();
    visionSource_.reset();
    rows_.reset();
    projection_.reset();
    baseMode_.reset();
    selected_.clear();
}

std::shared_ptr<const DesktopMapProjection> DesktopMapProjector::Project(
    const runtime::WorldQuerySnapshotHandle& snapshot, std::string& message, std::string_view mode,
    const presentation::gui::GuiDataRegistry* data, const DesktopMapBindings& bindings)
{
    message.clear();
    try
    {
        if (!catalog_) throw std::runtime_error("map projection is not bound");
        if (!snapshot || !snapshot->IsPublished()) throw std::runtime_error("map projection requires a published snapshot");
        const auto selected = mode.empty() ? Property(profile_, "initial_mode") : std::string(mode);
        const auto base = modes_.Find(MapBaseMode(profile_, selected));
        if (base >= modes_.Count()) throw std::runtime_error("Unknown map mode: " + selected);
        const auto declaration = profile_.properties.find("mode_rows." + selected);
        const auto* rows = declaration != profile_.properties.end() && data ? data->FindList(declaration->second) : nullptr;
        if (declaration != profile_.properties.end() && !rows)
            throw std::runtime_error("Map layer unavailable: " + declaration->second);
        const auto requireValue = [&](const std::string& name) {
            const auto* value = bindings.value ? bindings.value(name) : nullptr;
            if (!value) throw std::runtime_error("Map query unavailable: " + name);
            return value;
        };
        const auto layers = profile_.properties.find("mode_layers." + selected);
        const auto* layer = layers == profile_.properties.end() ? nullptr : requireValue(layers->second);
        if (rows && layer) throw std::runtime_error("Conflicting map layers: " + selected);
        const auto vision = profile_.properties.find("visibility_query");
        const auto when = profile_.properties.find("visibility_when");
        const kernel::MechanismValue* visible = nullptr;
        if (vision != profile_.properties.end() && when != profile_.properties.end() && !when->second.empty()
            && (bindings.evaluate ? bindings.evaluate(when->second) : data && data->EvaluateCondition(when->second)))
            visible = requireValue(vision->second);
        const auto iconQuery = profile_.properties.find("icon_query");
        const auto iconWhen = profile_.properties.find("icon_when");
        const kernel::MechanismValue* icons = nullptr;
        if (iconQuery != profile_.properties.end() && bindings.value && iconWhen != profile_.properties.end()
            && (bindings.evaluate ? bindings.evaluate(iconWhen->second) : data && data->EvaluateCondition(iconWhen->second)))
            icons = bindings.value(iconQuery->second);
        const auto frameQuery = profile_.properties.find("icon_frame_query");
        const auto* frames = icons && frameQuery != profile_.properties.end() ? bindings.value(frameQuery->second) : nullptr;
        const bool sameIcons = SameSource(iconSource_, icons);
        const bool sameFrames = SameSource(frameSource_, frames);
        const bool current = projection_ && snapshot_ == snapshot;
        const bool sameRows = rows ? rows_ && rows_->revision == rows->revision && *rows_ == *rows : !rows_;
        const bool samePaint = selected == selected_ && sameRows && SameSource(layerSource_, layer);
        const bool sameVision = SameSource(visionSource_, visible);
        if (current && samePaint && sameVision && sameIcons && sameFrames) return projection_;
        const presentation::PresentationView view(snapshot);
        const auto resolution = index_.Resolution();
        if (!current && (index_.Resolve(view) != presentation::MapEntityIndexStatus::Ok || !index_.Resolved()))
            throw std::runtime_error("no matching map identity projection");
        const bool stableIdentity = projection_ && snapshot_ && resolution == index_.Resolution();
        const bool refreshLinks = adjacency_ && (!stableIdentity
            || (!current && !linkDependencies_.Unchanged(*snapshot_, *snapshot)));
        if (refreshLinks)
        {
            linkDependencies_ = {};
            const kernel::WorldReadScope observe(&linkDependencies_.Log());
            auto links = ProjectAreaLinks(profile_, *adjacency_, *catalog_, index_, *snapshot);
            linkDependencies_.Seal();
            if (links != links_)
            {
                links_ = std::move(links);
                ++linksRevision_;
            }
        }
        const bool refreshBase = !layer && (!stableIdentity || baseMode_ != base
            || (!current && !paletteDependencies_.Unchanged(*snapshot_, *snapshot)));
        const bool refreshGroups = !stableIdentity
            || (!current && boundary_ && !groupDependencies_.Unchanged(*snapshot_, *snapshot));
        const auto cadence = profile_.properties.find("mode_paint_on." + selected);
        const bool groupPaint = layer && cadence != profile_.properties.end() && cadence->second == "groups";
        const bool refreshDetails = !stableIdentity || !samePaint;
        if (!refreshDetails && !refreshBase && !refreshGroups && sameVision && sameIcons && sameFrames && !(layer && refreshLinks))
        {
            snapshot_ = snapshot;
            return projection_;
        }
        if (refreshBase)
        {
            paletteDependencies_ = {};
            const kernel::WorldReadScope observe(&paletteDependencies_.Log());
            if (modes_.Refresh(view, index_, base) != presentation::MapModeStatus::Ok)
                throw std::runtime_error(modesAsset_.canonicalName + ": cannot project mode " + selected);
            paletteDependencies_.Seal();
            baseMode_ = base;
        }
        auto next = std::make_shared<DesktopMapProjection>();
        next->fingerprint = fingerprint_;
        if (refreshGroups)
        {
            groupDependencies_ = {};
            const kernel::WorldReadScope observe(&groupDependencies_.Log());
            next->groups = ProjectGroups(profile_, boundary_, boundaryFallback_, *catalog_, index_, *snapshot);
            groupDependencies_.Seal();
        }
        else next->groups = projection_->groups;
        const bool refreshPaint = !stableIdentity || refreshBase || selected != selected_
            || (groupPaint ? (refreshGroups && next->groups != projection_->groups) : (!samePaint || (layer && refreshLinks)));
        if (!refreshPaint)
        {
            next->palette = projection_->palette;
            next->pattern = projection_->pattern;
        }
        else if (layer)
        {
            presentation::ComposeMapLayers(*layer, index_, links_, next->palette, next->pattern);
            rows_.reset();
            baseMode_.reset();
        }
        else
        {
            layerSource_.reset();
            next->palette = modes_.Palette();
            next->pattern = modes_.PatternPalette();
            ProjectMapColours(profile_, selected, index_, data, next->palette, next->pattern);
            if (rows) rows_ = *rows;
            else rows_.reset();
        }
        if (layer)
        {
            if (refreshDetails)
            {
                auto projected = presentation::ComposeMapIcons(*layer, index_);
                if (!projected.empty()) next->icons = std::make_shared<const DesktopMapProjection::Icons>(std::move(projected));
                const auto variantMode = profile_.properties.find("mode_tree_variants." + selected);
                if (variantMode != profile_.properties.end() && variantMode->second == "yes")
                {
                    auto variants = presentation::ComposeMapVariants(*layer, index_);
                    if (!variants.empty())
                        next->treeVariants = projection_ && projection_->treeVariants && *projection_->treeVariants == variants
                            ? projection_->treeVariants : std::make_shared<const std::vector<std::uint8_t>>(std::move(variants));
                }
            }
            else
            {
                next->icons = projection_->icons;
                next->treeVariants = projection_->treeVariants;
            }
            layerSource_ = *layer;
        }
        if (icons)
        {
            next->overlayIcons = stableIdentity && sameIcons ? projection_->overlayIcons
                : std::make_shared<const DesktopMapProjection::Icons>(presentation::ComposeMapIcons(*icons, index_));
            iconSource_ = *icons;
        }
        else iconSource_.reset();
        if (frames)
        {
            if (stableIdentity && sameFrames)
            {
                next->overlayFrames = projection_->overlayFrames;
                next->iconLevels = projection_->iconLevels;
            }
            else
            {
                DesktopMapProjection::IconFrames overrides;
                auto levels = profile_.properties.count("icon_pick_min_level")
                    ? std::make_shared<std::vector<std::uint32_t>>() : nullptr;
                for (const auto& icon : presentation::ComposeMapIcons(*frames, index_, levels.get()))
                    overrides[icon.graphic][icon.dense] = icon.frame;
                next->iconLevels = std::move(levels);
                next->overlayFrames = stableIdentity && projection_->overlayFrames && *projection_->overlayFrames == overrides
                    ? projection_->overlayFrames : std::make_shared<const DesktopMapProjection::IconFrames>(std::move(overrides));
            }
            frameSource_ = *frames;
        }
        else frameSource_.reset();
        if (visible)
        {
            next->visibility = stableIdentity && sameVision ? projection_->visibility
                : ProjectVisibility(vision->second, *visible, index_);
            visionSource_ = *visible;
        }
        else visionSource_.reset();
        selected_ = selected;
        snapshot_ = snapshot;
        projection_ = std::move(next);
        return projection_;
    }
    catch (const std::exception& error)
    {
        ClearPublication();
        message = error.what();
        return {};
    }
}

std::shared_ptr<const DesktopMapProjection> BuildDesktopMapProjection(const Assets& assets,
    const std::filesystem::path& contentRoot, const kernel::FrozenRuntimeCatalog& catalog,
    const runtime::WorldQuerySnapshot& published, std::string& message, std::string_view mode,
    const presentation::gui::GuiDataRegistry* data, const DesktopMapBindings& bindings)
{
    struct Prepared
    {
        DesktopMapProjector projector;
        std::filesystem::path root;
        kernel::RulesetFingerprint ruleset;
        presentation_contract::PresentationFingerprint presentation;
    };
    try
    {
        thread_local Prepared prepared;
        const MapAssets source(assets);
        const auto ruleset = catalog.Fingerprint();
        if (prepared.projector.Catalog() != &catalog || prepared.ruleset != ruleset
            || prepared.presentation != source.fingerprint || prepared.root != contentRoot)
        {
            Prepared candidate;
            if (!candidate.projector.Bind(assets, contentRoot, catalog, message)) return {};
            candidate.root = contentRoot;
            candidate.ruleset = ruleset;
            candidate.presentation = source.fingerprint;
            prepared = std::move(candidate);
        }
        auto result = prepared.projector.Project(std::make_shared<const runtime::WorldQuerySnapshot>(published),
            message, mode, data, bindings);
        prepared.projector.ClearPublication();
        return result;
    }
    catch (const std::exception& error) { message = error.what(); return {}; }
}

}
