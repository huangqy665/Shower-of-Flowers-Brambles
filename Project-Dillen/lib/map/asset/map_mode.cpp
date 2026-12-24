#include "map_mode.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>

#include "algorithm_execution_budget.hpp"
#include "algorithm_execution_policy.hpp"
#include "fixed_point.hpp"
#include "parse_unsigned.hpp"
#include "query_evaluator.hpp"

namespace dillen::presentation {

namespace {

const presentation_contract::PresentationAssetNode* Child(
    const presentation_contract::PresentationAssetNode& node,
    const std::string& key
)
{
    for (const presentation_contract::PresentationAssetNode& child : node.children)
    {
        if (child.key == key)
        {
            return &child;
        }
    }
    return nullptr;
}

bool ReadSigned(const std::string& text, std::int64_t& out)
{
    if (text.empty())
    {
        return false;
    }
    const bool negative = text[0] == '-';
    std::uint64_t magnitude = 0;
    if (!ParseUnsignedDecimal(
            negative ? text.substr(1) : text,
            0x7FFFFFFFFFFFFFFFull,
            magnitude))
    {
        return false;
    }
    out = negative
        ? -static_cast<std::int64_t>(magnitude)
        : static_cast<std::int64_t>(magnitude);
    return true;
}

// 0x00RRGGBB as content writes it, to the 0xAABBGGRR the palette texture
// wants. One conversion, in one place, so a mode's declared colour and the
// pixel it produces cannot drift apart.
std::uint32_t PackColour(std::uint64_t declared)
{
    return 0xFF000000u
        | ((declared & 0xFFull) << 16)
        | static_cast<std::uint32_t>(declared & 0xFF00ull)
        | static_cast<std::uint32_t>((declared >> 16) & 0xFFull);
}

bool ReadColour(
    const presentation_contract::PresentationAssetNode& node,
    const std::string& key,
    std::uint32_t& out
)
{
    const presentation_contract::PresentationAssetNode* child = Child(node, key);
    if (child == nullptr || child->block)
    {
        return false;
    }
    std::uint64_t declared = 0;
    if (!ParseUnsignedDecimal(child->value, 0xFFFFFFull, declared))
    {
        return false;
    }
    out = PackColour(declared);
    return true;
}

std::uint32_t Blend(std::uint32_t low, std::uint32_t high, std::int64_t num,
                    std::int64_t den)
{
    if (den <= 0)
    {
        return low;
    }
    const std::int64_t clamped = num < 0 ? 0 : (num > den ? den : num);
    std::uint32_t out = 0xFF000000u;
    for (int shift = 0; shift <= 16; shift += 8)
    {
        const std::int64_t a = (low >> shift) & 0xFF;
        const std::int64_t b = (high >> shift) & 0xFF;
        const std::int64_t mixed = a + (b - a) * clamped / den;
        out |= static_cast<std::uint32_t>(mixed & 0xFF) << shift;
    }
    return out;
}

// What a mode does with the value its Query read.
//
// Shared by both ways of declaring that Query -- the inline read path and a
// named one. It was inline in Bind until the second way existed; leaving it
// there would have meant a mode written one way and a mode written the other
// could disagree about what `ramp` means, which is not a difference anybody
// would go looking for.
bool ReadModeMapping(
    const presentation_contract::PresentationAssetNode& node,
    CompiledMapMode& mode,
    std::string& message
)
{
    if (!ReadColour(node, "absent", mode.absent))
    {
        message = "map mode '" + mode.id + "' must declare an absent "
            "colour: without one, a province the path reads nothing for "
            "cannot be told from one whose answer is zero";
        return false;
    }
    const presentation_contract::PresentationAssetNode* mapping = Child(node, "mapping");
    if (mapping == nullptr || !mapping->block)
    {
        message = "map mode '" + mode.id + "' has no mapping";
        return false;
    }
    const presentation_contract::PresentationAssetNode* kind = Child(*mapping, "kind");
    const std::string kindText = kind != nullptr ? kind->value : "";
    if (kindText == "value")
    {
        mode.mapping = MapModeMappingKind::Value;
        return true;
    }
    if (kindText == "lookup")
    {
        mode.mapping = MapModeMappingKind::Lookup;
        for (const presentation_contract::PresentationAssetNode& entry : mapping->children)
        {
            if (entry.key != "entry" || !entry.block)
            {
                continue;
            }
            const presentation_contract::PresentationAssetNode* value =
                Child(entry, "value");
            MapModeLookupEntry row;
            if (value == nullptr
                || !ReadSigned(value->value, row.value)
                || !ReadColour(entry, "colour", row.colour))
            {
                message = "map mode '" + mode.id
                    + "' has a lookup entry without a value and a colour";
                return false;
            }
            mode.lookup.push_back(row);
            mode.colourByValue.emplace(row.value, row.colour);
        }
        if (mode.lookup.empty())
        {
            message = "map mode '" + mode.id + "' looks up nothing";
            return false;
        }
        return true;
    }
    if (kindText == "ramp")
    {
        mode.mapping = MapModeMappingKind::Ramp;
        const presentation_contract::PresentationAssetNode* low = Child(*mapping, "low");
        const presentation_contract::PresentationAssetNode* high = Child(*mapping, "high");
        if (low == nullptr || high == nullptr
            || !ReadSigned(low->value, mode.rampLow)
            || !ReadSigned(high->value, mode.rampHigh)
            || !ReadColour(*mapping, "low_colour", mode.rampLowColour)
            || !ReadColour(*mapping, "high_colour", mode.rampHighColour))
        {
            message = "map mode '" + mode.id + "' has an incomplete ramp";
            return false;
        }
        if (mode.rampHigh <= mode.rampLow)
        {
            message = "map mode '" + mode.id
                + "' has a ramp whose high is not above its low";
            return false;
        }
        return true;
    }
    message = "map mode '" + mode.id + "' has mapping kind '"
        + kindText + "', which is not value, lookup or ramp";
    return false;
}

}

MapModeStatus MapModeSet::Bind(
    const kernel::FrozenRuntimeCatalog& catalog,
    const presentation_contract::PresentationAsset& asset,
    std::string& message
)
{
    *this = {};

    if (!catalog.IsFrozen())
    {
        message = "the Runtime Catalog is not frozen";
        return MapModeStatus::CatalogNotFrozen;
    }
    if (asset.kind != "map_mode_set")
    {
        message = "asset '" + asset.canonicalName + "' is a " + asset.kind;
        return MapModeStatus::AssetInvalid;
    }

    // Optional. What the renderer paints where the corpus has no ground at
    // all -- the poles a latitude band never reaches. Content's call, not the
    // renderer's; a malformed value is a mistake worth stopping for rather
    // than a silent fall-back to whatever colour the renderer shipped with.
    const auto polar = asset.properties.find("polar_colour");
    if (polar != asset.properties.end())
    {
        std::uint64_t declared = 0;
        if (!ParseUnsignedDecimal(polar->second, 0xFFFFFFull, declared))
        {
            message = "the map mode set's polar_colour is not a 0x00RRGGBB "
                "value";
            return MapModeStatus::AssetInvalid;
        }
        polarColour_ = static_cast<std::uint32_t>(declared);
        hasPolarColour_ = true;
    }

    using Query = presentation_contract::PresentationAssetQuery;
    std::unordered_map<std::string, const Query*> declarations;
    std::unordered_map<const Query*, kernel::CompiledQueryBinding> bindings;
    declarations.reserve(asset.queries.size());
    for (const auto& query : asset.queries) declarations.emplace(query.name, &query);
    const auto compile = [&](const Query* query, kernel::CompiledQueryBinding& output, std::string& why) {
        auto [entry, inserted] = bindings.try_emplace(query);
        if (inserted && !kernel::CompileQueryBinding(query->binding, catalog, entry->second, why)) return false;
        output = entry->second;
        return true;
    };
    for (const presentation_contract::PresentationAssetNode& node : asset.content)
    {
        if (node.key != "mode" || !node.block)
        {
            continue;
        }
        CompiledMapMode mode;

        const presentation_contract::PresentationAssetNode* id = Child(node, "id");
        const presentation_contract::PresentationAssetNode* label = Child(node, "label");
        if (id == nullptr || id->value.empty())
        {
            message = "a map mode has no id";
            return MapModeStatus::ModeInvalid;
        }
        mode.id = id->value;
        mode.label = label != nullptr ? label->value : mode.id;
        for (const auto& field : node.children)
        {
            if (field.key != "pattern_query") continue;
            const auto declared = declarations.find(field.value);
            if (declared == declarations.end() || declared->second->binding.subject != kernel::QuerySubjectKind::Entity)
            {
                message = "unknown Entity pattern query: " + field.value;
                return MapModeStatus::ModeInvalid;
            }
            kernel::CompiledQueryBinding compiled;
            if (!compile(declared->second, compiled, message))
                return MapModeStatus::PathUnresolved;
            mode.patternQueries.push_back(std::move(compiled));
        }
        if (!modeById_.emplace(mode.id, modes_.size()).second)
        {
            message = "two map modes are both called '" + mode.id + "'";
            return MapModeStatus::ModeInvalid;
        }

        // --- a named Query, or the inline read path ------------------------
        //
        // `query = <name>` points at one of the asset's own `queries`, which
        // the authoring parser read with the same ParseSemanticScope that
        // reads an Algorithm's Scopes. That is what lets a mode walk two
        // relations, or filter what it walks, without a Scope reader living
        // in this file -- and a second reader over the untyped node tree is
        // exactly what this avoids: it would agree with the real one on the
        // day it was written.
        //
        // The inline `component` / `component_field` / `relation` form stays.
        // It is one hop, it is what every existing mode writes, and a Scope
        // is what you reach for when one hop is not enough.
        const presentation_contract::PresentationAssetNode* named = Child(node, "query");
        if (named != nullptr)
        {
            const auto entry = declarations.find(named->value);
            const auto* declared = entry == declarations.end() ? nullptr : entry->second;
            if (declared == nullptr)
            {
                message = "map mode '" + mode.id + "' names query '"
                    + named->value + "', which the asset does not declare";
                return MapModeStatus::ModeInvalid;
            }
            // A map mode colours ONE province at a time, so its Query must
            // answer about that province. A Query declared for a Mechanism
            // instance would be handed a province id and fault on every
            // frame; saying so here costs one comparison and saves that.
            if (declared->binding.subject != kernel::QuerySubjectKind::Entity)
            {
                message = "map mode '" + mode.id + "' names query '"
                    + named->value + "', which is not about an Entity";
                return MapModeStatus::ModeInvalid;
            }
            std::string namedWhy;
            if (!compile(declared, mode.query, namedWhy))
            {
                message = "map mode '" + mode.id + "' query '" + named->value
                    + "': " + namedWhy;
                return MapModeStatus::PathUnresolved;
            }
            if (!ReadModeMapping(node, mode, message))
            {
                return MapModeStatus::ModeInvalid;
            }
            modes_.push_back(std::move(mode));
            continue;
        }

        kernel::AlgorithmReadPathDefinition path;
        path.root = kernel::AlgorithmReadRoot::SubjectEntity;
        path.terminal = kernel::AlgorithmReadTerminal::ComponentField;
        path.reduce = kernel::AlgorithmReduce::RequireOne;

        const presentation_contract::PresentationAssetNode* component =
            Child(node, "component");
        const presentation_contract::PresentationAssetNode* field =
            Child(node, "component_field");
        const presentation_contract::PresentationAssetNode* version =
            Child(node, "component_version");
        if (component == nullptr || field == nullptr || version == nullptr)
        {
            message = "map mode '" + mode.id + "' must name a component, a "
                "component_field and a component_version";
            return MapModeStatus::ModeInvalid;
        }
        path.component = kernel::StableComponentTypeId(component->value);
        path.componentField = field->value;
        std::uint64_t schemaVersion = 0;
        if (!ParseUnsignedDecimal(version->value, 0xFFFFFFFFull, schemaVersion)
            || schemaVersion == 0)
        {
            message = "map mode '" + mode.id
                + "' has an invalid component_version";
            return MapModeStatus::ModeInvalid;
        }

        // Optional hop. A political mode reads the OWNER's colour, which is
        // one incoming Relation away from the province.
        const presentation_contract::PresentationAssetNode* relation =
            Child(node, "relation");
        if (relation != nullptr)
        {
            const presentation_contract::PresentationAssetNode* direction =
                Child(node, "relation_direction");
            path.traverseRelation = true;
            path.relationType =
                kernel::StableRelationTypeId(relation->value);
            path.direction = (direction != nullptr
                && direction->value == "incoming")
                ? kernel::AlgorithmRelationDirection::Incoming
                : kernel::AlgorithmRelationDirection::Outgoing;
        }

        std::string why;
        kernel::QueryBindingDefinition query;
        query.subject = kernel::QuerySubjectKind::Entity;
        query.entityPath = path;
        query.declaration = node.span;
        query.componentVersion = static_cast<std::uint32_t>(schemaVersion);
        if (!kernel::CompileQueryBinding(
                query,
                catalog,
                mode.query,
                why))
        {
            message = "map mode '" + mode.id + "': " + why;
            return MapModeStatus::PathUnresolved;
        }

        // --- the mapping --------------------------------------------------
        if (!ReadModeMapping(node, mode, message))
        {
            return MapModeStatus::ModeInvalid;
        }

        modes_.push_back(std::move(mode));
    }

    if (modes_.empty())
    {
        message = "the map mode set declares no modes";
        return MapModeStatus::NoModes;
    }
    catalog_ = &catalog;
    bound_ = true;
    return MapModeStatus::Ok;
}

std::size_t MapModeSet::Find(const std::string& id) const noexcept
{
    const auto found = modeById_.find(id);
    return found == modeById_.end() ? modes_.size() : found->second;
}

MapModeStatus MapModeSet::Refresh(
    const PresentationView& view,
    const MapEntityIndex& map,
    std::size_t mode
)
{
    if (!bound_ || catalog_ == nullptr)
    {
        return MapModeStatus::AssetInvalid;
    }
    if (mode >= modes_.size())
    {
        return MapModeStatus::ModeOutOfRange;
    }
    if (!view.IsBound())
    {
        return MapModeStatus::ViewNotBound;
    }
    if (!map.IsBound())
    {
        return MapModeStatus::MapIndexNotBound;
    }

    const CompiledMapMode& rule = modes_[mode];
    palette_.assign(static_cast<std::size_t>(map.Count()) + 1u, 0u);
    patternPalette_.assign(rule.patternQueries.empty() ? 0 : palette_.size(), 0u);
    absent_ = 0;
    const kernel::AlgorithmExecutionPolicy policy;

    for (std::uint32_t index = 1; index <= map.Count(); ++index)
    {
        const kernel::EntityId province = map.EntityFor(index);
        if (!province)
        {
            palette_[index] = rule.absent;
            ++absent_;
            continue;
        }
        // One budget per province, sized for a fan-out this rule could
        // plausibly make. A projection is not a Tick and cannot commit
        // anything, but the read path charges for fan-out and a shared budget
        // would make the fourteen thousandth province behave differently from
        // the first.
        runtime::AlgorithmExecutionBudget budget(policy);
        for (const auto& pattern : rule.patternQueries)
        {
            const auto colour = runtime::EvaluateQueryBinding(pattern, view.World(), *catalog_,
                {kernel::QuerySubjectKind::Entity, province.value}, budget);
            if (colour.status == runtime::QueryEvaluationStatus::Empty || colour.status == runtime::QueryEvaluationStatus::Missing)
                continue;
            if (!colour || colour.items.size() > 1) return MapModeStatus::ModeInvalid;
            if (colour.items.empty()) continue;
            const auto* packed = std::get_if<std::int64_t>(&colour.items.front().value.data);
            if (!packed || *packed < 0 || *packed > 0xFFFFFF || patternPalette_[index])
                return MapModeStatus::ModeInvalid;
            patternPalette_[index] = PackColour(static_cast<std::uint64_t>(*packed));
        }
        const runtime::QueryEvaluationResult read =
            runtime::EvaluateQueryBinding(
                rule.query,
                view.World(),
                *catalog_,
                {kernel::QuerySubjectKind::Entity, province.value},
                budget
            );
        if (!read)
        {
            palette_[index] = rule.absent;
            ++absent_;
            continue;
        }
        // Read paths carry values at the internal fixed-point scale; a colour
        // and a lookup key are whole numbers, so they come back here rather
        // than being compared against a scaled constant.
        std::int64_t value = 0;
        if (!kernel::InternalToInteger(read.scaled, value))
        {
            palette_[index] = rule.absent;
            ++absent_;
            continue;
        }

        switch (rule.mapping)
        {
        case MapModeMappingKind::Value:
            palette_[index] = PackColour(
                static_cast<std::uint64_t>(value) & 0xFFFFFFull);
            break;
        case MapModeMappingKind::Lookup:
        {
            const auto found = rule.colourByValue.find(value);
            if (found != rule.colourByValue.end())
                palette_[index] = found->second;
            else
            {
                palette_[index] = rule.absent;
                ++absent_;
            }
            break;
        }
        case MapModeMappingKind::Ramp:
            palette_[index] = Blend(
                rule.rampLowColour,
                rule.rampHighColour,
                value - rule.rampLow,
                rule.rampHigh - rule.rampLow
            );
            break;
        }
    }
    return MapModeStatus::Ok;
}

namespace {

using LayerValue = kernel::MechanismValue;
using LayerFields = LayerValue::Object;
using LayerList = LayerValue::List;

std::uint32_t LayerNumber(const LayerValue& value, std::uint32_t limit)
{
    const auto* number = std::get_if<std::int64_t>(&value.data);
    if (!number || *number < 0 || static_cast<std::uint64_t>(*number) > limit)
        throw std::invalid_argument("Invalid map layer number");
    return static_cast<std::uint32_t>(*number);
}

std::uint32_t LayerOption(const LayerFields& fields, const char* key, std::uint32_t fallback, std::uint32_t limit)
{
    const auto found = fields.find(key);
    return found == fields.end() ? fallback : LayerNumber(found->second, limit);
}

template<class Visit>
void VisitCells(const LayerValue& cells, const MapEntityIndex& map, const Visit& visit, unsigned depth = 0)
{
    if (depth > 16) throw std::invalid_argument("Map layer nesting limit exceeded");
    if (const auto* list = std::get_if<LayerList>(&cells.data))
    {
        for (const auto& item : *list) VisitCells(item, map, visit, depth + 1);
        return;
    }
    const auto* row = std::get_if<LayerFields>(&cells.data);
    const auto& key = row ? row->at("cell") : cells;
    std::uint32_t dense = 0;
    if (const auto* entity = std::get_if<kernel::MechanismReference>(&key.data))
    {
        if (entity->kind == kernel::MechanismReferenceKind::Entity)
            dense = map.IndexFor(kernel::EntityId{entity->value});
    }
    else dense = map.IndexForSource(LayerNumber(key, UINT32_MAX));
    if (!dense) throw std::invalid_argument("Map layer references an unmapped cell");
    visit(dense, row);
}

std::vector<std::uint32_t> MapLevels(const LayerFields& fields, const MapEntityIndex& map)
{
    const auto count = static_cast<std::size_t>(map.Count()) + 1;
    std::vector<std::uint32_t> levels(count);
    if (const auto bands = fields.find("levels"); bands != fields.end())
        for (const auto& item : std::get<LayerList>(bands->second.data))
        {
            const auto& band = std::get<LayerFields>(item.data);
            const auto level = LayerOption(band, "level", 0, 255);
            VisitCells(band.at("cells"), map, [&](auto dense, const LayerFields* row) {
                levels[dense] = std::max(levels[dense], row ? LayerOption(*row, "level", level, 255) : level);
            });
        }
    return levels;
}

std::vector<MapModeIcon> LayerIcons(const LayerFields& fields, const MapEntityIndex& map,
    const std::vector<std::uint32_t>* levels)
{
    std::vector<MapModeIcon> icons;
    const auto markers = fields.find("icons");
    if (markers == fields.end()) return icons;
    std::vector<const LayerFields*> ordered;
    for (const auto& item : std::get<LayerList>(markers->second.data))
        ordered.push_back(&std::get<LayerFields>(item.data));
    std::stable_sort(ordered.begin(), ordered.end(), [](const auto* first, const auto* second) {
        return LayerOption(*first, "order", 0, UINT32_MAX) < LayerOption(*second, "order", 0, UINT32_MAX);
    });
    std::vector<std::uint32_t> detailLevels;
    std::vector<std::size_t> emitted(static_cast<std::size_t>(map.Count()) + 1);
    std::size_t ordinal = 0;
    for (const auto* entry : ordered)
    {
        const auto& group = *entry;
        ++ordinal;
        const auto& graphic = std::get<std::string>(group.at("graphic").data);
        if (graphic.empty()) throw std::invalid_argument("Empty map icon graphic");
        const auto detail = LayerOption(group, "detail_level", 0, 255);
        if (detail && !levels)
        {
            detailLevels = MapLevels(fields, map);
            levels = &detailLevels;
        }
        const auto offset = [&](const char* key) {
            const auto found = group.find(key);
            const auto value = found == group.end() ? 0 : std::get<std::int64_t>(found->second.data);
            if (value < INT32_MIN || value > INT32_MAX) throw std::invalid_argument("Invalid map icon offset");
            return static_cast<std::int32_t>(value);
        };
        const auto right = offset("right"), down = offset("down");
        const auto type = group.find("graphic_type");
        const auto anchor = group.find("anchor");
        VisitCells(group.at("cells"), map, [&](auto dense, const LayerFields* row) {
            const bool absolute = row && (row->count("x_milli") || row->count("y_milli"));
            if (!absolute && emitted[dense] == ordinal) return;
            emitted[dense] = ordinal;
            MapModeIcon icon;
            icon.graphic = graphic;
            icon.dense = dense;
            icon.right = right;
            icon.down = down;
            if (type != group.end()) icon.graphicType = std::get<std::string>(type->second.data);
            if (anchor != group.end()) icon.anchor = std::get<std::string>(anchor->second.data);
            if (absolute)
                icon.centre = MapModeIcon::Point{
                    static_cast<double>(std::get<std::int64_t>(row->at("x_milli").data)) / 1000.0,
                    static_cast<double>(std::get<std::int64_t>(row->at("y_milli").data)) / 1000.0};
            if (row && (!detail || (*levels)[dense] >= detail))
            {
                icon.frame = LayerOption(*row, "frame", 0, INT32_MAX);
                icon.scaleMilli = LayerOption(*row, "scale_milli", 1000, INT32_MAX);
            }
            icons.push_back(std::move(icon));
        });
    }
    return icons;
}

}

std::vector<MapModeIcon> ComposeMapIcons(const kernel::MechanismValue& document, const MapEntityIndex& map,
    std::vector<std::uint32_t>* levels)
{
    const auto& fields = std::get<LayerFields>(document.data);
    if (levels) *levels = MapLevels(fields, map);
    return LayerIcons(fields, map, levels);
}

std::vector<std::uint8_t> ComposeMapVariants(const kernel::MechanismValue& document, const MapEntityIndex& map)
{
    const auto& fields = std::get<LayerFields>(document.data);
    std::vector<std::uint8_t> variants;
    for (const auto& item : std::get<LayerList>(fields.at("layers").data))
    {
        const auto& layer = std::get<LayerFields>(item.data);
        const auto cells = layer.find("cells");
        if (cells == layer.end()) continue;
        VisitCells(cells->second, map, [&](auto dense, const LayerFields* row) {
            if (!row || !row->count("tree_variant")) return;
            if (variants.empty()) variants.resize(static_cast<std::size_t>(map.Count()) + 1);
            variants[dense] = static_cast<std::uint8_t>(LayerNumber(row->at("tree_variant"), 1));
        });
    }
    return variants;
}

void ComposeMapLayers(const kernel::MechanismValue& document, const MapEntityIndex& map,
    const std::vector<std::vector<std::uint32_t>>& links, std::vector<std::uint32_t>& palette,
    std::vector<std::uint32_t>& pattern, std::vector<MapModeIcon>* icons)
{
    const auto& fields = std::get<LayerFields>(document.data);
    const auto count = static_cast<std::size_t>(map.Count()) + 1;
    const auto alpha = LayerOption(fields, "alpha", 255, 255) << 24;
    const auto dimBelow = LayerOption(fields, "dim_below", 0, 255);
    const auto background = LayerNumber(fields.at("background"), 0xffffff);
    const auto levels = MapLevels(fields, map);
    if (icons) *icons = LayerIcons(fields, map, &levels);

    std::vector<std::uint32_t> ground(count, background), stripes(count, background);
    if (const auto scale = fields.find("scale"); scale != fields.end())
    {
        const auto& colours = std::get<LayerList>(scale->second.data);
        for (std::size_t dense = 1; dense < count; ++dense)
            ground[dense] = stripes[dense] = LayerNumber(colours.at(levels[dense]), 0xffffff);
    }
    std::vector<unsigned> channels(count);
    for (const auto& item : std::get<LayerList>(fields.at("layers").data))
    {
        const auto& layer = std::get<LayerFields>(item.data);
        const auto minimum = LayerOption(layer, "min_level", 0, 255);
        const auto maximum = LayerOption(layer, "max_level", 255, 255);
        const auto channel = LayerOption(layer, "channel", 3, 3);
        if (!channel || minimum > maximum) throw std::invalid_argument("Invalid map layer filter");
        const auto paint = [&](std::uint32_t dense, std::uint32_t colour) {
            if (levels[dense] < minimum || levels[dense] > maximum) return;
            if ((channel & 1) || !(channels[dense] & 1)) ground[dense] = colour;
            if ((channel & 2) || !(channels[dense] & 2)) stripes[dense] = colour;
            channels[dense] |= channel;
        };

        const auto domain = layer.find("domain");
        const auto swatches = layer.find("swatches");
        const auto ramp = layer.find("ramp");
        const auto colour = LayerOption(layer, "colour", UINT32_MAX, 0xffffff);
        std::vector<std::uint32_t> queue, distances;
        if (domain != layer.end())
        {
            if (links.size() != count) throw std::invalid_argument("Map layer requires adjacency");
            distances.resize(count, UINT32_MAX - 1);
            VisitCells(domain->second, map, [&](auto dense, const LayerFields*) { distances[dense] = UINT32_MAX; });
        }
        const auto seed = [&](std::uint32_t dense, std::uint32_t rgb) {
            if (rgb == UINT32_MAX) throw std::invalid_argument("Missing map layer colour");
            if (domain != layer.end())
            {
                if (distances[dense] == UINT32_MAX - 1) return;
                if (distances[dense] == UINT32_MAX)
                {
                    distances[dense] = 0;
                    queue.push_back(dense);
                }
            }
            paint(dense, rgb);
        };
        if (swatches != layer.end())
        {
            const auto& colours = std::get<LayerList>(swatches->second.data);
            const auto& groups = std::get<LayerList>(layer.at("cells").data);
            for (std::size_t index = 0; index < std::min(groups.size(), colours.size()); ++index)
            {
                const auto rgb = LayerNumber(colours[index], 0xffffff);
                VisitCells(groups[index], map, [&](auto dense, const LayerFields*) { seed(dense, rgb); });
            }
        }
        else if (ramp != layer.end())
        {
            const auto limit = LayerNumber(ramp->second, UINT32_MAX);
            if (!limit) throw std::invalid_argument("Empty map layer ramp");
            const auto& slots = std::get<LayerList>(layer.at("slots").data);
            const auto cycle = LayerOption(layer, "cycle", 0, UINT32_MAX);
            const auto offset = LayerOption(layer, "offset", 0, UINT32_MAX);
            const auto cycleSlot = LayerOption(layer, "cycle_slot", 0, UINT32_MAX);
            std::vector<std::uint32_t> totals(count);
            VisitCells(layer.at("cells"), map, [&](auto dense, const LayerFields* row) {
                if (!row) throw std::invalid_argument("Missing map layer sample");
                const auto slot = LayerNumber(slots.at(levels[dense]), UINT32_MAX);
                const auto& weights = std::get<LayerList>(row->at("weights").data);
                std::uint64_t weight = LayerNumber(weights.at(slot), UINT32_MAX);
                if (cycle && slot == cycleSlot)
                {
                    const auto& key = std::get<kernel::MechanismReference>(row->at("id").data);
                    weight *= std::min<std::uint64_t>(UINT32_MAX, key.value % cycle + offset);
                }
                totals[dense] += static_cast<std::uint32_t>(std::min<std::uint64_t>(limit - totals[dense], weight));
                if (totals[dense])
                    paint(dense, Blend(LayerNumber(row->at("low"), 0xffffff),
                        LayerNumber(row->at("colour"), 0xffffff), totals[dense], limit) & 0xffffff);
            });
        }
        else VisitCells(layer.at("cells"), map, [&](auto dense, const LayerFields* row) {
            seed(dense, row ? LayerOption(*row, "colour", colour, 0xffffff) : colour);
        });
        if (domain != layer.end())
        {
            const auto radius = LayerOption(layer, "radius", UINT32_MAX, UINT32_MAX);
            for (std::size_t head = 0; head < queue.size(); ++head)
            {
                const auto dense = queue[head];
                if (distances[dense] >= radius) continue;
                for (auto neighbor : links[dense])
                {
                    if (distances.at(neighbor) != UINT32_MAX) continue;
                    distances[neighbor] = distances[dense] + 1;
                    queue.push_back(neighbor);
                    paint(neighbor, channel == 2 ? stripes[dense] : ground[dense]);
                }
            }
            if (const auto adjacent = layer.find("adjacent_groups"); adjacent != layer.end())
            {
                std::unordered_map<std::uint64_t, std::vector<std::uint32_t>> groups;
                std::vector<bool> assigned(count);
                VisitCells(adjacent->second, map, [&](auto dense, const LayerFields* row) {
                    if (!row) throw std::invalid_argument("Missing adjacent group");
                    if (assigned[dense] || distances[dense] != UINT32_MAX - 1) return;
                    const auto& group = std::get<kernel::MechanismReference>(row->at("group").data);
                    if (!group.value) throw std::invalid_argument("Invalid adjacent group");
                    groups[group.value].push_back(dense);
                    assigned[dense] = true;
                });
                for (const auto& entry : groups)
                {
                    std::unordered_map<std::uint32_t, std::uint32_t> borders;
                    for (auto dense : entry.second)
                        for (auto neighbor : links[dense])
                            if (distances.at(neighbor) < UINT32_MAX - 1)
                                ++borders[channel == 2 ? stripes[neighbor] : ground[neighbor]];
                    if (borders.empty()) continue;
                    const auto best = std::max_element(borders.begin(), borders.end(), [](const auto& left, const auto& right) {
                        return left.second != right.second ? left.second < right.second : left.first > right.first;
                    });
                    for (auto dense : entry.second) paint(dense, best->first);
                }
            }
        }
    }

    palette.resize(count);
    pattern.resize(count);
    palette[0] = pattern[0] = 0;
    for (std::size_t dense = 1; dense < count; ++dense)
    {
        const auto source = map.SourceIdFor(static_cast<std::uint32_t>(dense));
        const auto canonical = map.IndexForSource(source);
        const auto sample = canonical ? canonical : dense;
        const auto pack = [&](std::uint32_t rgb) {
            if (levels[sample] < dimBelow) rgb = (rgb >> 1) & 0x7f7f7f;
            return alpha | (PackColour(rgb) & 0xffffff);
        };
        palette[dense] = pack(ground[sample]);
        pattern[dense] = pack(stripes[sample]);
    }
    if (palette == pattern) pattern.clear();
}

}
