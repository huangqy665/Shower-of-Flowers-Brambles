#include "map_text_layer.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <map>
#include <stdexcept>
#include <variant>

#include "gui_query_publisher.hpp"
#include "gui_text_publisher.hpp"
#include "standalone_session.hpp"

namespace dillen::map_native {
namespace {

using Asset = presentation_contract::PresentationAsset;
using Assets = std::vector<Asset>;
using Fields = std::map<std::string, std::string>;
namespace gui = presentation::gui;

[[noreturn]] void Fail(const std::string& message)
{
    throw std::runtime_error("map_text_layer: " + message);
}

const std::string& Required(const Fields& fields, const char* key)
{
    const auto found = fields.find(key);
    if (found == fields.end() || found->second.empty()) Fail(std::string("missing ") + key);
    return found->second;
}

template<class Number>
Number Read(const Fields& fields, const char* key, Number minimum, Number maximum)
{
    const auto& text = Required(fields, key);
    const auto* end = text.data() + text.size();
    Number value{};
    const auto parsed = std::from_chars(text.data(), end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || !std::isfinite(value) || value < minimum || value > maximum)
        Fail(std::string("invalid ") + key + ": " + text);
    return value;
}

const Asset& Reference(const Assets& assets, const Fields& fields, const char* key, const char* kind)
{
    const auto& name = Required(fields, key);
    const Asset* found = nullptr;
    for (const auto& asset : assets)
        if (asset.canonicalName == name)
        {
            if (found || asset.kind != kind) Fail(std::string("invalid ") + key + ": " + name);
            found = &asset;
        }
    if (!found) Fail(std::string("missing ") + key + ": " + name);
    return *found;
}

const std::string& ScalarQuery(const Asset& asset)
{
    if (asset.queries.size() != 1 || asset.queries.front().binding.subject != kernel::QuerySubjectKind::World
        || asset.queries.front().binding.cardinality != kernel::QueryCardinality::ExactlyOne)
        Fail(asset.canonicalName + ": expected one exactly_one world query");
    return asset.queries.front().name;
}

std::string FormatOutput(const Asset& asset, const std::string& source)
{
    std::string output;
    for (const auto& node : asset.content)
    {
        if (node.key != "format") continue;
        std::string name, input;
        for (const auto& field : node.children)
        {
            if (field.key == "name") name = field.value;
            if (field.key == "source") input = field.value;
        }
        if (input != source) continue;
        if (!output.empty()) Fail(asset.canonicalName + ": ambiguous format for " + source);
        output = name;
    }
    if (output.empty()) Fail(asset.canonicalName + ": missing format for " + source);
    return output;
}

std::int64_t Integer(const gui::GuiDataRegistry& data, const std::string& key)
{
    const auto* value = std::get_if<std::int64_t>(data.Find(key));
    if (!value) Fail("expected integer output: " + key);
    return *value;
}

void ReadStyle(MapTextLayer& layer, const Assets& assets, const Asset& style)
{
    const auto& properties = style.properties;
    if (Required(properties, "font_filter") != "nearest" || Required(properties, "visibility") != "distance_band"
        || Required(properties, "anchor") != "entity_centroid" || Required(properties, "collision") != "stable_id")
        Fail(style.canonicalName + ": unsupported label style");
    if (Reference(assets, properties, "font_asset", "font").assetPath.empty()) Fail("missing font payload");
    layer.font = Required(properties, "font_style");
    if (properties.count("fallback_font_style") || properties.count("placeholder_atlas_x") || properties.count("placeholder_atlas_y"))
    {
        layer.fallbackFont = Required(properties, "fallback_font_style");
        layer.placeholderX = Read(properties, "placeholder_atlas_x", 0, 65535);
        layer.placeholderY = Read(properties, "placeholder_atlas_y", 0, 65535);
    }
    if (style.content.size() != 1 || style.content.front().key != "band" || !style.content.front().block)
        Fail(style.canonicalName + ": expected one distance band");
    Fields band;
    for (const auto& field : style.content.front().children)
        if (field.block || !band.emplace(field.key, field.value).second) Fail("invalid band field: " + field.key);
    layer.minimumDistance = Read(band, "distance_min", 0.0, std::numeric_limits<double>::max());
    layer.maximumDistance = Read(band, "distance_max", 0.0, std::numeric_limits<double>::max());
    if (band.size() != 5 || layer.maximumDistance <= layer.minimumDistance) Fail("invalid distance band");
    layer.pixels = Read(band, "font_pixels", 1, 512);
    layer.padding = Read(band, "padding_pixels", 0, 4096);
    layer.maxLabels = Read(band, "max_labels", 1, 100000);
}

}

struct MapTextLayer::Impl
{
    adapter::GuiQueryPublisher sources;
    adapter::GuiTextPublisher text;
    std::string role, query, invalid, textName;
    adapter::GuiQueryPublisher fade;
    adapter::GuiTextPublisher visibility;
    gui::GuiDataRegistry frame;
    kernel::AlgorithmExecutionPolicy policy;
    std::string fadeName, inBand, rowPolicy;
    bool initialized = false, previousInBand = true;
    std::int64_t previousUnits = 0, previousTime = 0;
};

MapTextLayer::MapTextLayer() = default;
MapTextLayer::~MapTextLayer() = default;
MapTextLayer::MapTextLayer(MapTextLayer&&) noexcept = default;
MapTextLayer& MapTextLayer::operator=(MapTextLayer&&) noexcept = default;

void MapTextLayer::Bind(const Assets& assets, host::StandaloneSession& session)
{
    MapTextLayer next;
    const Asset* desktop = nullptr;
    const Asset* style = nullptr;
    for (const auto& asset : assets)
    {
        if (asset.kind == "desktop_map")
        {
            if (desktop) Fail("multiple desktop_map declarations");
            desktop = &asset;
        }
        if (asset.kind == "map_text_layer")
        {
            if (style) Fail("multiple text layers are not supported");
            style = &asset;
        }
    }
    if (!style && (!desktop || !desktop->properties.count("text_layer")))
    {
        *this = std::move(next);
        return;
    }
    if (!desktop) Fail("missing desktop_map");
    const auto& links = desktop->properties;
    style = &Reference(assets, links, "text_layer", "map_text_layer");
    if (!session.IsReady()) Fail("requires a ready session");
    ReadStyle(next, assets, *style);
    const auto& properties = style->properties;
    const auto& rows = Reference(assets, properties, "rows_asset", "gui_query_binding");
    const auto& query = Required(properties, "rows_query");
    const auto& role = Required(properties, "subject_role");
    const auto selected = std::find_if(rows.queries.begin(), rows.queries.end(),
        [&](const auto& candidate) { return candidate.name == query; });
    if (Required(rows.properties, "subject_role") != role || selected == rows.queries.end()
        || selected->binding.subject != kernel::QuerySubjectKind::World
        || selected->binding.cardinality != kernel::QueryCardinality::Many)
        Fail("expected a matching world collection: " + query);
    const auto& sources = Reference(assets, links, "label_sources", "gui_query_binding");
    const auto& invalid = ScalarQuery(sources);
    const auto& text = Reference(assets, links, "label_text", "gui_text_binding");
    const auto& fade = Reference(assets, links, "label_fade", "gui_query_binding");
    const auto& visibility = Reference(assets, links, "label_visibility", "gui_text_binding");
    next.impl_ = std::make_unique<Impl>();
    auto& state = *next.impl_;
    state.policy.instructionBudget = Read(properties, "query_budget", 1, 100000000);
    state.fadeName = ScalarQuery(fade);
    state.inBand = FormatOutput(visibility, "map.frame.distance");
    state.rowPolicy = FormatOutput(visibility, state.fadeName + ".opacity_units");
    state.frame.Set("map.band.distance_min", next.minimumDistance);
    state.frame.Set("map.band.distance_max", next.maximumDistance);
    state.frame.Set("map.layer.fade_in_milliseconds", Read(properties, "fade_in_milliseconds", 1, 60000));
    state.frame.Set("map.layer.fade_out_milliseconds", Read(properties, "fade_out_milliseconds", 1, 60000));
    std::string message;
    state.role = role;
    state.query = query;
    state.invalid = invalid;
    state.textName = text.canonicalName;
    if (!state.sources.Bind({rows, sources}, session.Catalog(), message) || !state.text.Bind({text}, message)
        || !state.fade.Bind({fade}, session.Catalog(), message) || !state.visibility.Bind({visibility}, message))
        Fail(message);
    *this = std::move(next);
}

void MapTextLayer::Publish(host::StandaloneSession& session,
    const std::function<std::string(std::string_view)>& localize)
{
    if (!impl_) return;
    auto& state = *impl_;
    const auto& query = state.query;
    const auto& invalid = state.invalid;
    auto queries = state.sources;
    auto captions = state.text;
    gui::GuiDataRegistry data;
    queries.Publish(session.Runtime().Query(), session.Catalog(), {{state.role, {kernel::QuerySubjectKind::World, 0}}},
        data, state.policy);
    for (const auto& [name, result] : queries.Results())
        if (!result && !(name == query && result.status == runtime::QueryEvaluationStatus::Empty))
            Fail(name + ": " + result.message);
    const auto* list = data.FindList(query);
    if (!list || Integer(data, invalid) != 0) Fail(query + ": invalid label sources");
    state.frame.Set(invalid, 0);
    for (const auto& item : queries.Results().at(query).items)
        if (item.subject.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity || !item.subject.id)
            Fail(query + ": expected stable entity identities");
    captions.Publish(data, localize);
    list = data.FindList(query);
    if (!list) Fail(query + ": missing label rows");
    std::vector<const gui::GuiListItem*> ordered;
    ordered.reserve(list->items.size());
    for (const auto& row : list->items) ordered.push_back(&row);
    std::sort(ordered.begin(), ordered.end(), [](const auto* left, const auto* right) { return left->id < right->id; });
    decltype(labels) next;
    next.reserve(ordered.size());
    for (const auto* row : ordered)
    {
        const auto* source = std::get_if<std::int64_t>(row->Find("value"));
        const auto* present = std::get_if<std::string>(row->Find("has_label"));
        if (!source || *source <= 0 || *source > std::numeric_limits<std::uint32_t>::max()) Fail(query + ": invalid source ID");
        if (!present || (*present != "yes" && *present != "no")) Fail(state.textName + ": invalid has_label");
        if (*present == "no") continue;
        const auto* label = std::get_if<std::string>(row->Find("label"));
        if (!label || label->empty()) Fail(state.textName + ": missing label");
        next.emplace_back(static_cast<std::uint32_t>(*source), *label);
    }
    labels = std::move(next);
    state.initialized = false;
    state.previousInBand = true;
    state.previousTime = 0;
    state.previousUnits = 0;
}

double MapTextLayer::Opacity(const runtime::WorldQuerySnapshot& world, const kernel::FrozenRuntimeCatalog& catalog,
    double distance, std::int64_t nowMs)
{
    if (!impl_) return 0;
    if (!world.IsPublished() || !std::isfinite(distance) || nowMs < 0) Fail("invalid frame inputs");
    auto& state = *impl_;
    auto& data = state.frame;
    data.Set("map.frame.distance", distance);
    data.Set("map.frame.initialized", state.initialized);
    data.Set("map.frame.previous_in_band", state.previousInBand);
    data.Set("map.frame.previous_units", state.previousUnits);
    data.Set("map.frame.previous_ms", state.previousTime);
    data.Set("map.frame.now_ms", nowMs);
    state.fade.Publish(world, catalog, {}, data, state.policy);
    const auto& result = state.fade.Results().at(state.fadeName);
    if (!result) Fail(state.fadeName + ": " + result.message);
    const auto scale = Integer(data, state.fadeName + ".scale");
    const auto units = Integer(data, state.fadeName + ".opacity_units");
    if (scale <= 0 || units < 0 || units > scale) Fail("invalid fade output");
    state.visibility.Publish(data, {});
    const auto inBand = data.ResolveText(state.inBand);
    const auto policy = data.ResolveText(state.rowPolicy);
    if ((inBand != "yes" && inBand != "no") || (policy != "clear" && policy != "candidates" && policy != "retained"))
        Fail("invalid label visibility: " + inBand + "/" + policy);
    state.initialized = true;
    state.previousInBand = inBand == "yes";
    state.previousTime = nowMs;
    state.previousUnits = units;
    return policy == "clear" ? 0.0 : static_cast<double>(units) / static_cast<double>(scale);
}

}
