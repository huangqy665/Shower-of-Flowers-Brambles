#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "../native_map_view.hpp"
#include "gui_query_publisher.hpp"
#include "gui_text_layout.hpp"
#include "map_label_fade.hpp"

namespace dillen::apps {

struct NativeMapLabelsContext
{
    const presentation::gui::GuiInterpreter& interpreter;
    presentation::gui::GuiFontSource fonts;
    presentation::gui::GuiLayoutContext layout;
    int drawableWidth = 0;
    int drawableHeight = 0;
    std::uint64_t textRevision = 0;
    std::vector<presentation::gui::GuiRect> excludedRects;
    std::uint64_t milliseconds = 0;
    double presentationScale = 1.0;
};

class NativeMapLabels
{
public:
    void Bind(const std::vector<presentation_contract::PresentationAsset>& assets,
        const kernel::FrozenRuntimeCatalog& catalog)
    {
        bound_ = false;
        hasSnapshot_ = false;
        prepared_ = false;
        layers_.clear();
        styles_.clear();
        diagnostics_.clear();
        rows_ = 0;
        fallbackLabels_ = 0;
        drawnEntities_.clear();
        std::map<std::string, const Asset*> declarations;
        for (const auto& asset : assets)
            if (!declarations.emplace(asset.canonicalName, &asset).second)
                Fail("duplicate presentation asset: " + asset.canonicalName);
        std::map<std::string, Asset> selected;
        std::uint32_t budget = 0;
        for (const auto& asset : assets)
        {
            if (asset.kind != "map_text_layer") continue;
            const auto& properties = asset.properties;
            ValidateKeys(properties, {"rows_asset", "rows_query", "subject_role", "font_asset", "font_style",
                "localization_prefix", "anchor", "collision", "priority", "z_order", "query_budget",
                "visibility", "fade_in_milliseconds", "fade_out_milliseconds", "font_filter",
                "fallback_font_style", "placeholder_atlas_x", "placeholder_atlas_y"}, asset.canonicalName);
            Layer layer;
            layer.name = asset.canonicalName;
            layer.source = asset.source.virtualPath;
            layer.query = Required(properties, "rows_query", layer.name);
            layer.role = Required(properties, "subject_role", layer.name);
            layer.font = Required(properties, "font_style", layer.name);
            if (properties.count("fallback_font_style") || properties.count("placeholder_atlas_x") || properties.count("placeholder_atlas_y"))
            {
                layer.fallbackFont = Required(properties, "fallback_font_style", layer.name);
                layer.placeholderX = Integer(properties, "placeholder_atlas_x", layer.name, 0, 65535);
                layer.placeholderY = Integer(properties, "placeholder_atlas_y", layer.name, 0, 65535);
                styles_.insert(layer.fallbackFont);
            }
            const auto& filter = Required(properties, "font_filter", layer.name);
            if (filter != "nearest" && filter != "linear") Fail(layer.name + ": unsupported font filter");
            layer.prefix = Required(properties, "localization_prefix", layer.name);
            if (Required(properties, "visibility", layer.name) != "distance_band")
                Fail(layer.name + ": unsupported map label visibility");
            layer.fadeIn = static_cast<std::uint32_t>(Integer(properties, "fade_in_milliseconds", layer.name, 1, 60000));
            layer.fadeOut = static_cast<std::uint32_t>(Integer(properties, "fade_out_milliseconds", layer.name, 1, 60000));
            if (Required(properties, "anchor", layer.name) != "entity_centroid")
                Fail(layer.name + ": unsupported anchor (requires an explicitly bound map entity)");
            if (Required(properties, "collision", layer.name) != "stable_id")
                Fail(layer.name + ": unsupported collision order");
            layer.priority = Integer(properties, "priority", layer.name, -100000, 100000);
            layer.zOrder = Integer(properties, "z_order", layer.name, -100000, 100000);
            budget = std::max(budget, static_cast<std::uint32_t>(Integer(properties, "query_budget", layer.name, 1, 100000000)));
            const auto& font = FindAsset(declarations, Required(properties, "font_asset", layer.name));
            if (font.kind != "font" || font.assetPath.empty()) Fail(layer.name + ": missing declared font payload");
            layer.face = std::filesystem::path(font.assetPath).stem().string();
            const auto& queryAsset = FindAsset(declarations, Required(properties, "rows_asset", layer.name));
            if (queryAsset.kind != "gui_query_binding"
                || Required(queryAsset.properties, "subject_role", queryAsset.canonicalName) != layer.role)
                Fail(layer.name + ": rows must reference a matching gui_query_binding subject role");
            const presentation_contract::PresentationAssetQuery* query = nullptr;
            for (const auto& candidate : queryAsset.queries)
                if (candidate.name == layer.query)
                {
                    if (query) Fail(layer.name + ": duplicate rows query");
                    query = &candidate;
                }
            if (!query || query->binding.subject != kernel::QuerySubjectKind::World
                || query->binding.cardinality != kernel::QueryCardinality::Many)
                Fail(layer.name + ": rows query must be a world-subject collection");
            auto inserted = selected.emplace(queryAsset.canonicalName, queryAsset);
            if (inserted.second) inserted.first->second.queries.clear();
            auto& selectedQueries = inserted.first->second.queries;
            if (std::none_of(selectedQueries.begin(), selectedQueries.end(), [&](const auto& existing) { return existing.name == layer.query; }))
                selectedQueries.push_back(*query);
            for (const auto& node : asset.content)
            {
                if (node.key != "band" || !node.block) Fail(layer.name + ": expected a distance band");
                std::map<std::string, std::string> fields;
                for (const auto& field : node.children)
                    if (field.block || !fields.emplace(field.key, field.value).second)
                        Fail(layer.name + ": band fields must be unique scalars");
                ValidateKeys(fields, {"distance_min", "distance_max", "font_pixels", "padding_pixels", "max_labels"}, layer.name);
                Band band;
                band.minimum = Number(fields, "distance_min", layer.name);
                band.maximum = Number(fields, "distance_max", layer.name);
                band.pixels = Number(fields, "font_pixels", layer.name);
                band.padding = Integer(fields, "padding_pixels", layer.name, 0, 4096);
                band.limit = static_cast<std::size_t>(Integer(fields, "max_labels", layer.name, 1, 100000));
                if (band.minimum < 0.0 || band.maximum <= band.minimum || band.pixels <= 0.0 || band.pixels > 512.0)
                    Fail(layer.name + ": invalid distance or font size");
                layer.bands.push_back(band);
            }
            if (layer.bands.empty()) Fail(layer.name + ": no distance bands");
            std::sort(layer.bands.begin(), layer.bands.end(), [](const auto& first, const auto& second) { return first.minimum < second.minimum; });
            for (std::size_t index = 1; index < layer.bands.size(); ++index)
                if (layer.bands[index].minimum < layer.bands[index - 1].maximum)
                    Fail(layer.name + ": overlapping distance bands");
            styles_.insert(layer.font);
            layers_.push_back(std::move(layer));
        }
        if (layers_.empty()) Fail("no map_text_layer declarations loaded");
        std::sort(layers_.begin(), layers_.end(), [](const auto& first, const auto& second) {
            return first.priority != second.priority ? first.priority > second.priority : first.name < second.name;
        });
        std::vector<Asset> queryAssets;
        for (auto& asset : selected) queryAssets.push_back(std::move(asset.second));
        std::string message;
        if (!publisher_.Bind(queryAssets, catalog, message)) Fail(message);
        policy_.instructionBudget = budget;
        catalog_ = &catalog;
        session_ = nullptr;
        bound_ = true;
    }

    bool Refresh(const host::StandaloneSession& session)
    {
        if (!bound_ || !session.IsReady() || &session.Catalog() != catalog_)
            Fail("Refresh requires Bind against the ready session catalog");
        const auto& world = session.Runtime().Query();
        if (hasSnapshot_ && session_ == &session && SameStamp(stamp_, world.Stamp())) return false;
        hasSnapshot_ = false;
        rows_ = 0;
        std::map<std::string, runtime::QuerySubject> subjects;
        for (const auto& layer : layers_)
        {
            subjects[layer.role] = {kernel::QuerySubjectKind::World, 0};
        }
        publisher_.Publish(world, session.Catalog(), subjects, data_, policy_);
        for (auto& layer : layers_)
        {
            const auto result = publisher_.Results().find(layer.query);
            if (result == publisher_.Results().end()) Fail(layer.name + ": rows query was not published");
            if (!result->second && result->second.status != runtime::QueryEvaluationStatus::Empty)
                Fail(layer.source + ":" + std::to_string(result->second.span.begin.line)
                    + "/" + layer.query + ": " + result->second.message);
            std::vector<Row> candidate;
            for (const auto& item : result->second.items)
            {
                const auto* sourceId = std::get_if<std::int64_t>(&item.value.data);
                if (item.subject.kind != kernel::AlgorithmSemanticScopeSubjectKind::Entity
                    || !item.subject.id || !sourceId || *sourceId <= 0)
                    Fail(layer.source + "/" + layer.query + ": expected map entity and positive integer localisation identity");
                Row row;
                row.entity = kernel::EntityId{item.subject.id};
                row.key = layer.prefix + std::to_string(*sourceId);
                candidate.push_back(std::move(row));
            }
            std::sort(candidate.begin(), candidate.end(), [](const auto& first, const auto& second) { return first.entity.value < second.entity.value; });
            const bool unchanged = candidate.size() == layer.rows.size()
                && std::equal(candidate.begin(), candidate.end(), layer.rows.begin(), [](const auto& first, const auto& second) {
                    return first.entity.value == second.entity.value && first.key == second.key;
                });
            if (!unchanged)
            {
                layer.rows = std::move(candidate);
                layer.visibleRows.clear();
                prepared_ = false;
            }
            rows_ += layer.rows.size();
        }
        stamp_ = world.Stamp();
        session_ = &session;
        hasSnapshot_ = true;
        return true;
    }

    std::vector<presentation::gui::GuiDrawQuad> BuildText(const NativeMapView& map, const NativeMapLabelsContext& context)
    {
        if (!bound_ || !hasSnapshot_) Fail("BuildText requires Bind and Refresh");
        std::vector<presentation::gui::GuiDrawQuad> output;
        drawnEntities_.clear();
        if (!map.IsOpen() || !SameStamp(stamp_, map.Stamp()) || context.drawableWidth <= 0 || context.drawableHeight <= 0)
            return output;
        if (!context.layout.hasRootClientRect || context.layout.rootClientRect.width <= 0 || context.layout.rootClientRect.height <= 0)
            Fail("BuildText requires an explicit GUI viewport");
        if (!std::isfinite(context.presentationScale) || context.presentationScale <= 0.0)
            Fail("BuildText requires a positive uniform presentation scale");
        const double distance = map.Camera().distance;
        bool anyVisible = false;
        for (auto& layer : layers_)
        {
            const auto band = std::find_if(layer.bands.rbegin(), layer.bands.rend(), [&](const Band& candidate) {
                return distance >= candidate.minimum && distance <= candidate.maximum;
            });
            layer.inBand = band != layer.bands.rend();
            if (layer.inBand) layer.lastBand = static_cast<std::size_t>(band.base() - layer.bands.begin() - 1);
            if (layer.fade.Update(layer.inBand, context.milliseconds, layer.fadeIn, layer.fadeOut) > 0.0)
                anyVisible = true;
            else
                layer.visibleRows.clear();
        }
        if (!anyVisible) return output;
        if (!prepared_ || interpreter_ != &context.interpreter || textRevision_ != context.textRevision)
            Prepare(context);
        const auto viewport = context.layout.rootClientRect;
        std::vector<presentation::gui::GuiRect> occupied = context.excludedRects;
        for (auto& layer : layers_)
        {
            if (layer.fade.Opacity() <= 0.0) continue;
            const auto& band = layer.bands[layer.lastBand];
            const auto drawRow = [&](const Row& row) {
                NativeMapScreenPoint screen;
                if (row.quads.empty() || !map.ProjectEntity(row.entity, screen)) return false;
                const double scale = band.pixels / row.lineHeight;
                const double centerX = viewport.x + screen.pixelX / context.presentationScale;
                const double centerY = viewport.y + screen.pixelY / context.presentationScale;
                const double originX = centerX - (row.bounds.x + row.bounds.width * 0.5) * scale;
                const double originY = centerY - (row.bounds.y + row.bounds.height * 0.5) * scale;
                const auto bounds = Transform(row.bounds, originX, originY, scale);
                const presentation::gui::GuiRect padded{bounds.x - band.padding, bounds.y - band.padding,
                    bounds.width + band.padding * 2, bounds.height + band.padding * 2};
                if (!Contains(viewport, padded) || std::any_of(occupied.begin(), occupied.end(), [&](const auto& other) { return Overlaps(padded, other); })) return false;
                const auto before = output.size();
                for (const auto& glyph : row.quads)
                {
                    auto quad = glyph;
                    quad.destination = Transform(glyph.destination, originX, originY, scale);
                    quad.hasClip = true;
                    quad.clip = viewport;
                    const auto alpha = static_cast<std::uint32_t>(std::lround((quad.colour >> 24) * layer.fade.Opacity()));
                    if (!alpha) continue;
                    quad.colour = (quad.colour & 0x00ffffffu) | (alpha << 24);
                    quad.order = output.size();
                    output.push_back(std::move(quad));
                }
                if (output.size() == before) return false;
                occupied.push_back(padded);
                drawnEntities_.push_back(row.entity);
                return true;
            };
            if (layer.inBand)
            {
                layer.visibleRows.clear();
                for (std::size_t index = 0; index < layer.rows.size() && layer.visibleRows.size() < band.limit; ++index)
                    if (drawRow(layer.rows[index])) layer.visibleRows.push_back(index);
            }
            else
            {
                for (const auto index : layer.visibleRows) drawRow(layer.rows[index]);
            }
        }
        return output;
    }

    const std::set<std::string>& FontStyles() const { return styles_; }
    const std::vector<std::string>& Diagnostics() const { return diagnostics_; }
    std::size_t CachedRows() const { return rows_; }
    std::size_t FallbackLabels() const { return fallbackLabels_; }
    std::size_t DrawnLabels() const { return drawnEntities_.size(); }
    const std::vector<kernel::EntityId>& DrawnEntities() const { return drawnEntities_; }
    double Opacity() const
    {
        double result = 0.0;
        for (const auto& layer : layers_) result = std::max(result, layer.fade.Opacity());
        return result;
    }

private:
    using Asset = presentation_contract::PresentationAsset;
    using Rect = presentation::gui::GuiRect;
    struct Band
    {
        double minimum = 0.0, maximum = 0.0, pixels = 0.0;
        int padding = 0;
        std::size_t limit = 0;
    };
    struct Row
    {
        kernel::EntityId entity;
        std::string key;
        Rect bounds;
        int lineHeight = 0;
        std::vector<presentation::gui::GuiDrawQuad> quads;
    };
    struct Layer
    {
        std::string name, source, query, role, font, face, prefix, fallbackFont;
        int priority = 0, zOrder = 0, placeholderX = -1, placeholderY = -1;
        std::uint32_t fadeIn = 0, fadeOut = 0;
        MapLabelFade fade;
        bool inBand = false;
        std::size_t lastBand = 0;
        std::vector<std::size_t> visibleRows;
        std::vector<Band> bands;
        std::vector<Row> rows;
    };

    [[noreturn]] static void Fail(const std::string& message) { throw std::runtime_error("map labels: " + message); }
    static const Asset& FindAsset(const std::map<std::string, const Asset*>& assets, const std::string& name)
    {
        const auto found = assets.find(name);
        if (found == assets.end()) Fail("missing asset: " + name);
        return *found->second;
    }
    static const std::string& Required(const std::map<std::string, std::string>& fields, const std::string& name, const std::string& owner)
    {
        const auto found = fields.find(name);
        if (found == fields.end() || found->second.empty()) Fail(owner + ": missing " + name);
        return found->second;
    }
    static void ValidateKeys(const std::map<std::string, std::string>& fields, const std::set<std::string>& allowed, const std::string& owner)
    {
        for (const auto& field : fields)
            if (!allowed.count(field.first)) Fail(owner + ": unsupported property " + field.first);
    }
    static double Number(const std::map<std::string, std::string>& fields, const std::string& name, const std::string& owner)
    {
        const auto& text = Required(fields, name, owner);
        std::size_t consumed = 0;
        double value = 0.0;
        try { value = std::stod(text, &consumed); }
        catch (const std::exception&) { Fail(owner + ": invalid numeric " + name); }
        if (consumed != text.size() || !std::isfinite(value)) Fail(owner + ": invalid numeric " + name);
        return value;
    }
    static int Integer(const std::map<std::string, std::string>& fields, const std::string& name, const std::string& owner, int minimum, int maximum)
    {
        const double value = Number(fields, name, owner);
        if (value < minimum || value > maximum || value != std::floor(value)) Fail(owner + ": invalid integer " + name);
        return static_cast<int>(value);
    }
    static bool SameStamp(const runtime::WorldQueryStamp& first, const runtime::WorldQueryStamp& second)
    {
        return first.publication == second.publication && first.tick == second.tick && first.revision == second.revision;
    }
    static bool Contains(const Rect& outer, const Rect& inner)
    {
        return inner.x >= outer.x && inner.y >= outer.y
            && static_cast<std::int64_t>(inner.x) + inner.width <= static_cast<std::int64_t>(outer.x) + outer.width
            && static_cast<std::int64_t>(inner.y) + inner.height <= static_cast<std::int64_t>(outer.y) + outer.height;
    }
    static bool Overlaps(const Rect& first, const Rect& second)
    {
        return first.width > 0 && first.height > 0 && second.width > 0 && second.height > 0
            && first.x < static_cast<std::int64_t>(second.x) + second.width
            && second.x < static_cast<std::int64_t>(first.x) + first.width
            && first.y < static_cast<std::int64_t>(second.y) + second.height
            && second.y < static_cast<std::int64_t>(first.y) + first.height;
    }
    static Rect Transform(const Rect& rect, double originX, double originY, double scale)
    {
        const auto pixel = [](double value) {
            if (!std::isfinite(value) || value < -100000000.0 || value > 100000000.0) Fail("text coordinate out of range");
            return static_cast<int>(std::lround(value));
        };
        const int left = pixel(originX + rect.x * scale), top = pixel(originY + rect.y * scale);
        const int right = pixel(originX + (static_cast<double>(rect.x) + rect.width) * scale);
        const int bottom = pixel(originY + (static_cast<double>(rect.y) + rect.height) * scale);
        return {left, top, right - left, bottom - top};
    }
    void Prepare(const NativeMapLabelsContext& context)
    {
        if (!context.layout.localizationResolver || !context.fonts.face || !context.fonts.glyph)
            Fail("BuildText requires localisation and font providers");
        prepared_ = false;
        diagnostics_.clear();
        fallbackLabels_ = 0;
        for (auto& layer : layers_)
        {
            presentation::gui::GuiFontFace metrics;
            std::string face;
            const auto* style = context.interpreter.FindBitmapFont(layer.font);
            if (!style || style->fontName != layer.face)
                Fail(layer.name + ": font style does not match the declared bitmap font asset");
            if (!context.fonts.face(style->fontName, face, metrics))
                Fail(layer.name + ": declared bitmap font has not been loaded");
            if (metrics.lineHeight <= 0) Fail(layer.name + ": invalid font line height");
            auto fallbackSource = context.fonts;
            std::string fallbackFace;
            presentation::gui::GuiFontFace fallbackMetrics;
            if (!layer.fallbackFont.empty())
            {
                const auto* donor = context.interpreter.FindBitmapFont(layer.fallbackFont);
                if (!donor) Fail(layer.name + ": unknown fallback font style " + layer.fallbackFont);
                if (!context.fonts.face(donor->fontName, fallbackFace, fallbackMetrics) || fallbackMetrics.lineHeight <= 0)
                {
                    fallbackFace.clear();
                    diagnostics_.push_back(layer.name + ": fallback font unavailable: " + donor->fontName);
                }
                fallbackSource.face = [&](std::string_view requested, std::string& resolved, presentation::gui::GuiFontFace& result) {
                    if (requested != layer.face) return context.fonts.face(requested, resolved, result);
                    resolved = fallbackFace;
                    result = fallbackMetrics;
                    return true;
                };
            }
            std::size_t missingText = 0, missingGlyph = 0;
            std::string firstMissingText, firstMissingGlyph;
            presentation::gui::WidgetDefinition definition;
            definition.type = presentation::gui::WidgetType::Text;
            for (auto& row : layer.rows)
            {
                row.quads.clear();
                const auto text = context.layout.localizationResolver(row.key);
                if (text.empty() || text == row.key)
                {
                    if (!missingText++) firstMissingText = row.key;
                    continue;
                }
                presentation::gui::GuiTextCommand command;
                command.definition = &definition;
                command.text = text;
                command.font = layer.font;
                command.zOrder = layer.zOrder;
                command.rect = {0, 0, presentation::gui::MeasureGuiText(text, face, context.fonts), metrics.lineHeight};
                presentation::gui::GuiTextLayoutReport report;
                auto quads = presentation::gui::BuildGuiTextQuads({command}, context.interpreter, context.fonts, report);
                if (report.unresolvedFont) Fail(layer.name + ": unresolved text font");
                row.lineHeight = metrics.lineHeight;
                if (!layer.fallbackFont.empty() && (report.missingGlyphs || std::any_of(quads.begin(), quads.end(), [&](const auto& quad) {
                    return quad.texture == face && quad.source.x == layer.placeholderX && quad.source.y == layer.placeholderY;
                })))
                {
                    if (fallbackFace.empty())
                    {
                        if (!missingGlyph++) firstMissingGlyph = row.key;
                        continue;
                    }
                    command.rect = {0, 0, presentation::gui::MeasureGuiText(text, fallbackFace, fallbackSource), fallbackMetrics.lineHeight};
                    report = {};
                    quads = presentation::gui::BuildGuiTextQuads({command}, context.interpreter, fallbackSource, report);
                    row.lineHeight = fallbackMetrics.lineHeight;
                    if (!report.missingGlyphs && !quads.empty()) ++fallbackLabels_;
                }
                if (report.missingGlyphs || quads.empty())
                {
                    if (!missingGlyph++) firstMissingGlyph = row.key;
                    continue;
                }
                int left = std::numeric_limits<int>::max(), top = std::numeric_limits<int>::max();
                int right = std::numeric_limits<int>::min(), bottom = std::numeric_limits<int>::min();
                for (const auto& quad : quads)
                {
                    left = std::min(left, quad.destination.x);
                    top = std::min(top, quad.destination.y);
                    right = std::max(right, quad.destination.x + quad.destination.width);
                    bottom = std::max(bottom, quad.destination.y + quad.destination.height);
                }
                row.bounds = {left, top, right - left, bottom - top};
                row.quads = std::move(quads);
            }
            if (missingText) diagnostics_.push_back(layer.source + ": missing CSV labels=" + std::to_string(missingText) + ", first=" + firstMissingText);
            if (missingGlyph) diagnostics_.push_back(layer.source + ": labels with missing/empty glyphs=" + std::to_string(missingGlyph) + ", first=" + firstMissingGlyph);
        }
        interpreter_ = &context.interpreter;
        textRevision_ = context.textRevision;
        prepared_ = true;
    }

    adapter::GuiQueryPublisher publisher_;
    presentation::gui::GuiDataRegistry data_;
    kernel::AlgorithmExecutionPolicy policy_;
    const kernel::FrozenRuntimeCatalog* catalog_ = nullptr;
    const host::StandaloneSession* session_ = nullptr;
    const presentation::gui::GuiInterpreter* interpreter_ = nullptr;
    runtime::WorldQueryStamp stamp_;
    std::uint64_t textRevision_ = 0;
    std::vector<Layer> layers_;
    std::set<std::string> styles_;
    std::vector<std::string> diagnostics_;
    std::size_t rows_ = 0, fallbackLabels_ = 0;
    std::vector<kernel::EntityId> drawnEntities_;
    bool bound_ = false, hasSnapshot_ = false, prepared_ = false;
};

}
