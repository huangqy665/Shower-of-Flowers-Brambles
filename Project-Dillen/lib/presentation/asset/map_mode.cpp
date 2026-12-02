#include "map_mode.hpp"

#include <algorithm>
#include <cstdlib>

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
    bound_ = false;
    modes_.clear();
    palette_.clear();
    polarColour_ = 0;
    hasPolarColour_ = false;
    catalog_ = nullptr;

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
            const auto declared = std::find_if(asset.queries.begin(), asset.queries.end(),
                [&](const auto& candidate) { return candidate.name == field.value; });
            if (declared == asset.queries.end() || declared->binding.subject != kernel::QuerySubjectKind::Entity)
            {
                message = "unknown Entity pattern query: " + field.value;
                return MapModeStatus::ModeInvalid;
            }
            kernel::CompiledQueryBinding compiled;
            if (!kernel::CompileQueryBinding(declared->binding, catalog, compiled, message))
                return MapModeStatus::PathUnresolved;
            mode.patternQueries.push_back(std::move(compiled));
        }
        if (Find(mode.id) != modes_.size())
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
            const presentation_contract::PresentationAssetQuery* declared = nullptr;
            for (const presentation_contract::PresentationAssetQuery& candidate
                : asset.queries)
            {
                if (candidate.name == named->value)
                {
                    declared = &candidate;
                    break;
                }
            }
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
            if (!kernel::CompileQueryBinding(
                    declared->binding,
                    catalog,
                    mode.query,
                    namedWhy))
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
    for (std::size_t index = 0; index < modes_.size(); ++index)
    {
        if (modes_[index].id == id)
        {
            return index;
        }
    }
    return modes_.size();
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
        kernel::AlgorithmExecutionPolicy policy;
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
            bool found = false;
            for (const MapModeLookupEntry& entry : rule.lookup)
            {
                if (entry.value == value)
                {
                    palette_[index] = entry.colour;
                    found = true;
                    break;
                }
            }
            if (!found)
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

}
