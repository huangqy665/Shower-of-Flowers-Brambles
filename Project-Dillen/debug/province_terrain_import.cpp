#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "province_raster_import.hpp"
#include "syntax_parser.hpp"

namespace {

using dillen::adapter::ProvinceRasterImport;
using dillen::syntax::Node;
using dillen::syntax::NodeKind;
using dillen::syntax::RelationOperator;
using dillen::syntax::TokenKind;

void Require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

std::string Read(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    Require(static_cast<bool>(input), "cannot read " + path.generic_string());
    std::string bytes{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
    Require(!input.bad(), "read failed: " + path.generic_string());
    return bytes;
}

std::string NormalizeLf(std::string_view bytes)
{
    std::string normalized;
    normalized.reserve(bytes.size());
    for (std::size_t index = 0; index < bytes.size(); ++index)
    {
        if (bytes[index] == '\r')
        {
            if (index + 1 < bytes.size() && bytes[index + 1] == '\n') ++index;
            normalized.push_back('\n');
        }
        else normalized.push_back(bytes[index]);
    }
    return normalized;
}

dillen::syntax::ParseResult Parse(std::string_view bytes, const std::string& source)
{
    auto parsed = dillen::syntax::ParseStructuredText(bytes);
    if (!parsed.Succeeded())
    {
        const auto& issue = parsed.diagnostics.front();
        throw std::runtime_error(source + ":" + std::to_string(issue.span.begin.line)
            + ":" + std::to_string(issue.span.begin.column) + ": " + issue.code + ": " + issue.message);
    }
    return parsed;
}

std::string Scalar(const Node& node)
{
    Require(node.kind == NodeKind::Scalar, "expected scalar at line " + std::to_string(node.span.begin.line));
    return node.scalar.kind == TokenKind::QuotedString
        ? dillen::syntax::DecodeQuotedString(node.scalar.text) : std::string(node.scalar.text);
}

const Node* Find(const Node& block, std::string_view name)
{
    Require(block.kind == NodeKind::Block, "expected block for " + std::string(name));
    const Node* found = nullptr;
    for (const auto& entry : block.entries)
    {
        if (!entry.key || entry.key->text != name) continue;
        Require(!found, "duplicate key " + std::string(name));
        Require(entry.relation == RelationOperator::Assign && entry.value,
            "expected assignment for " + std::string(name));
        found = entry.value.get();
    }
    return found;
}

const Node& Required(const Node& block, std::string_view name)
{
    const auto* found = Find(block, name);
    Require(found != nullptr, "missing " + std::string(name));
    return *found;
}

std::vector<const Node*> Values(const Node& block)
{
    Require(block.kind == NodeKind::Block, "expected value list");
    std::vector<const Node*> values;
    for (const auto& entry : block.entries)
    {
        Require(!entry.key && !entry.relation && entry.value && entry.value->kind == NodeKind::Scalar,
            "expected unkeyed scalar at line " + std::to_string(entry.span.begin.line));
        values.push_back(entry.value.get());
    }
    return values;
}

template<class Integer>
Integer IntegerValue(std::string_view text)
{
    Integer value = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    Require(parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size(),
        "invalid integer " + std::string(text));
    return value;
}

std::uint32_t Identifier(std::string_view text)
{
    const auto identity = IntegerValue<std::uint32_t>(text);
    Require(identity != 0, "province identifier must be positive");
    return identity;
}

void CheckKeys(const Node& block, const std::set<std::string>& allowed)
{
    Require(block.kind == NodeKind::Block, "expected configuration block");
    std::set<std::string> seen;
    for (const auto& entry : block.entries)
    {
        Require(entry.key && entry.relation == RelationOperator::Assign && entry.value,
            "configuration requires named assignments");
        const std::string name(entry.key->text);
        Require(allowed.count(name) != 0, "unsupported rule " + name);
        Require(seen.insert(name).second, "duplicate rule " + name);
    }
}

struct TerrainRules
{
    std::int32_t negativeOffset = -10;
    std::int32_t positiveOffset = 9;
    std::set<std::uint32_t> pointSamples;
};

TerrainRules ParseRules(std::string_view bytes)
{
    const auto parsed = Parse(bytes, "province_terrain_rules.txt");
    CheckKeys(parsed.document.root, {"province_terrain_rules"});
    const auto& block = Required(parsed.document.root, "province_terrain_rules");
    const std::map<std::string, std::string> policies = {
        {"version", "1"}, {"anchor", "text_position"}, {"fallback", "unit"},
        {"sea_anchor", "effective_unit"}, {"coordinates", "north_at_bottom"},
        {"sea_text_override", "copy_to_unit"}, {"position_override_order", "source"},
        {"raster_coordinates", "north_at_top"}, {"integer_conversion", "truncate"},
        {"window_bounds", "skip_outside"}, {"window_membership", "current_province"},
        {"category_order", "terrain_txt"}, {"tie_break", "first"}, {"no_votes", "fallback"},
        {"land_water", "first_nonwater"}, {"sea_terrain", "sampled"},
        {"missing_position", "native_bbox_defaults"}, {"invalid_category", "error"},
        {"default_bbox", "raster_inclusive_min_max"}, {"default_unit", "bbox_integer_center"},
        {"default_text_offset_y", "-2"}, {"default_zero_center", "both_one"}, {"missing_pixels", "error"}
    };
    std::set<std::string> allowed{"window", "point_sample"};
    for (const auto& policy : policies) allowed.insert(policy.first);
    CheckKeys(block, allowed);
    for (const auto& policy : policies)
        Require(Scalar(Required(block, policy.first)) == policy.second,
            "unsupported " + policy.first + "; expected " + policy.second);
    const auto& window = Required(block, "window");
    CheckKeys(window, {"negative", "positive"});
    TerrainRules rules;
    rules.negativeOffset = IntegerValue<std::int32_t>(Scalar(Required(window, "negative")));
    rules.positiveOffset = IntegerValue<std::int32_t>(Scalar(Required(window, "positive")));
    Require(rules.negativeOffset >= -1024 && rules.negativeOffset <= 0
        && rules.positiveOffset >= 0 && rules.positiveOffset <= 1024, "invalid or excessive sampling window");
    for (const auto* value : Values(Required(block, "point_sample")))
        Require(rules.pointSamples.insert(Identifier(Scalar(*value))).second, "duplicate point_sample identifier");
    return rules;
}

struct Point
{
    float horizontal = 0;
    float vertical = 0;
};

struct Positions
{
    std::optional<Point> unit;
    std::optional<Point> text;
    bool textAfterUnit = true;
};

float Coordinate(const Node& node)
{
    const auto text = Scalar(node);
    float coordinate = 0;
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), coordinate);
    Require(parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size() && std::isfinite(coordinate),
        "invalid coordinate " + text);
    return coordinate;
}

std::optional<Point> Position(const Node& block, std::string_view name)
{
    const auto* point = Find(block, name);
    if (!point) return std::nullopt;
    return Point{Coordinate(Required(*point, "x")), Coordinate(Required(*point, "y"))};
}

std::map<std::uint32_t, Positions> ParsePositions(std::string_view bytes)
{
    const auto parsed = Parse(bytes, "positions.txt");
    std::map<std::uint32_t, Positions> positions;
    for (const auto& entry : parsed.document.root.entries)
    {
        Require(entry.key && entry.relation == RelationOperator::Assign && entry.value,
            "positions.txt requires province assignments");
        const auto identity = Identifier(entry.key->text);
        try
        {
            Positions overrides{Position(*entry.value, "unit"), Position(*entry.value, "text_position")};
            const auto* unit = Find(*entry.value, "unit");
            const auto* textPosition = Find(*entry.value, "text_position");
            overrides.textAfterUnit = !unit || !textPosition || textPosition->span.begin.offset > unit->span.begin.offset;
            Require(positions.emplace(identity, overrides).second, "duplicate position entry");
        }
        catch (const std::exception& error)
        {
            throw std::runtime_error("positions.txt:" + std::to_string(entry.span.begin.line)
                + ": province " + std::to_string(identity) + ": " + error.what());
        }
    }
    return positions;
}

std::set<std::uint32_t> ValidateRaster(const ProvinceRasterImport& raster)
{
    Require(static_cast<bool>(raster), "raster import failed: " + raster.message);
    Require(raster.width && raster.height, "empty raster dimensions");
    const auto pixelCount = static_cast<std::uint64_t>(raster.width) * raster.height;
    Require(pixelCount == raster.indexRaster.size() && pixelCount == raster.terrainByPixel.size(),
        "province and terrain rasters have incompatible dimensions");
    Require(!raster.terrainCategories.empty() && raster.terrainCategories.size() <= 255,
        "terrain categories missing or exceed the category-byte range");
    std::set<std::string> names;
    for (const auto& category : raster.terrainCategories)
        Require(!category.name.empty() && names.insert(category.name).second, "empty or duplicate terrain category");
    Require(!raster.sourceIdByIndex.empty() && raster.sourceIdByIndex.front() == 0,
        "invalid province raster sentinel");
    std::set<std::uint32_t> identifiers;
    for (std::size_t index = 1; index < raster.sourceIdByIndex.size(); ++index)
        Require(raster.sourceIdByIndex[index] && identifiers.insert(raster.sourceIdByIndex[index]).second,
            "invalid or duplicate raster province identifier");
    for (const auto index : raster.indexRaster)
        Require(index < raster.sourceIdByIndex.size(), "invalid dense province index");
    return identifiers;
}

std::map<std::uint32_t, Positions> NativeDefaultPositions(const ProvinceRasterImport& raster)
{
    struct Bounds
    {
        std::uint32_t minimumColumn = std::numeric_limits<std::uint32_t>::max();
        std::uint32_t minimumOriginalRow = std::numeric_limits<std::uint32_t>::max();
        std::uint32_t maximumColumn = 0;
        std::uint32_t maximumOriginalRow = 0;
        bool present = false;
    };
    std::vector<Bounds> bounds(raster.sourceIdByIndex.size());
    for (std::uint32_t row = 0; row < raster.height; ++row)
    {
        const auto originalRow = raster.height - 1 - row;
        for (std::uint32_t column = 0; column < raster.width; ++column)
        {
            const auto dense = raster.indexRaster[static_cast<std::size_t>(row) * raster.width + column];
            if (!dense) continue;
            auto& extent = bounds[dense];
            extent.minimumColumn = std::min(extent.minimumColumn, column);
            extent.maximumColumn = std::max(extent.maximumColumn, column);
            extent.minimumOriginalRow = std::min(extent.minimumOriginalRow, originalRow);
            extent.maximumOriginalRow = std::max(extent.maximumOriginalRow, originalRow);
            extent.present = true;
        }
    }
    std::map<std::uint32_t, Positions> positions;
    for (std::size_t dense = 1; dense < bounds.size(); ++dense)
    {
        const auto& extent = bounds[dense];
        if (!extent.present) continue;
        auto centerColumn = static_cast<std::int64_t>(extent.minimumColumn)
            + (static_cast<std::int64_t>(extent.maximumColumn) - extent.minimumColumn + 1) / 2;
        auto centerOriginalRow = static_cast<std::int64_t>(extent.minimumOriginalRow)
            + (static_cast<std::int64_t>(extent.maximumOriginalRow) - extent.minimumOriginalRow + 1) / 2;
        if (centerColumn == 0 || centerOriginalRow == 0) centerColumn = centerOriginalRow = 1;
        const Point center{static_cast<float>(centerColumn), static_cast<float>(centerOriginalRow)};
        positions.emplace(raster.sourceIdByIndex[dense], Positions{center, Point{center.horizontal, center.vertical - 2.0f}});
    }
    return positions;
}

std::pair<std::int64_t, std::int64_t> PixelPoint(const std::optional<Point>& point,
    const ProvinceRasterImport& raster, const std::string& name)
{
    Require(point.has_value(), "missing " + name);
    Require(std::isfinite(point->horizontal) && std::isfinite(point->vertical)
        && point->horizontal >= 0 && point->vertical >= 0
        && static_cast<double>(point->horizontal) < raster.width
        && static_cast<double>(point->vertical) < raster.height, "out-of-bounds " + name);
    return {static_cast<std::int64_t>(point->horizontal), static_cast<std::int64_t>(point->vertical)};
}

Positions ResolvePositions(const Positions& defaults, const Positions& overrides, bool isSea,
    const ProvinceRasterImport& raster)
{
    if (overrides.unit) PixelPoint(overrides.unit, raster, "explicit unit");
    if (overrides.text) PixelPoint(overrides.text, raster, "explicit text_position");
    auto resolved = defaults;
    if (overrides.unit) resolved.unit = overrides.unit;
    if (overrides.text)
    {
        resolved.text = overrides.text;
        if (isSea && (!overrides.unit || overrides.textAfterUnit))
            resolved.unit = Point{std::trunc(overrides.text->horizontal), std::trunc(overrides.text->vertical)};
    }
    return resolved;
}

std::size_t PixelOffset(const ProvinceRasterImport& raster, std::int64_t column, std::int64_t originalRow)
{
    const auto row = static_cast<std::int64_t>(raster.height) - 1 - originalRow;
    return static_cast<std::size_t>(row) * raster.width + static_cast<std::size_t>(column);
}

std::size_t CategoryAt(const ProvinceRasterImport& raster, std::size_t offset)
{
    const auto category = raster.terrainByPixel.at(offset);
    Require(category != 255 && category < raster.terrainCategories.size(),
        "unclassified or invalid terrain category at north-up raster offset " + std::to_string(offset));
    return category;
}

std::size_t Classify(std::uint32_t identity, bool isSea, const Positions& positions,
    const ProvinceRasterImport& raster, const TerrainRules& rules)
{
    const auto fallback = PixelPoint(positions.unit, raster, "unit");
    auto selected = CategoryAt(raster, PixelOffset(raster, fallback.first, fallback.second));
    if (rules.pointSamples.count(identity))
    {
        const auto anchor = PixelPoint(positions.text, raster, "text_position");
        selected = CategoryAt(raster, PixelOffset(raster, anchor.first, anchor.second));
    }
    else if (!isSea)
    {
        const auto anchor = PixelPoint(positions.text, raster, "text_position");
        std::vector<std::uint64_t> votes(raster.terrainCategories.size(), 0);
        for (std::int64_t horizontal = rules.negativeOffset; horizontal <= rules.positiveOffset; ++horizontal)
        {
            for (std::int64_t vertical = rules.negativeOffset; vertical <= rules.positiveOffset; ++vertical)
            {
                const auto column = anchor.first + horizontal;
                const auto originalRow = anchor.second + vertical;
                if (column < 0 || originalRow < 0 || column >= raster.width || originalRow >= raster.height) continue;
                const auto offset = PixelOffset(raster, column, originalRow);
                const auto denseIndex = raster.indexRaster.at(offset);
                if (raster.sourceIdByIndex.at(denseIndex) != identity) continue;
                ++votes[CategoryAt(raster, offset)];
            }
        }
        std::uint64_t maximum = 0;
        for (std::size_t category = 0; category < votes.size(); ++category)
        {
            if (votes[category] > maximum)
            {
                maximum = votes[category];
                selected = category;
            }
        }
    }
    if (!isSea && raster.terrainCategories.at(selected).isWater)
    {
        const auto nonwater = std::find_if(raster.terrainCategories.begin(), raster.terrainCategories.end(),
            [](const auto& category) { return !category.isWater; });
        Require(nonwater != raster.terrainCategories.end(), "land sampled water but no nonwater category exists");
        selected = static_cast<std::size_t>(nonwater - raster.terrainCategories.begin());
    }
    return selected;
}

struct Edit
{
    std::size_t begin = 0;
    std::size_t end = 0;
    std::string replacement;
};

std::string Quote(std::string_view value)
{
    std::string quoted = "\"";
    for (const auto character : value)
    {
        if (character == '\\' || character == '"') quoted.push_back('\\');
        Require(character != '\r' && character != '\n' && character != '\t', "invalid category name whitespace");
        quoted.push_back(character);
    }
    return quoted + '"';
}

std::string ApplyEdits(const std::string& bytes, std::vector<Edit> edits)
{
    std::sort(edits.begin(), edits.end(), [](const auto& first, const auto& second) { return first.begin < second.begin; });
    std::string output;
    output.reserve(bytes.size());
    std::size_t cursor = 0;
    for (const auto& edit : edits)
    {
        Require(edit.begin >= cursor && edit.end >= edit.begin && edit.end <= bytes.size(), "overlapping table edits");
        output.append(bytes, cursor, edit.begin - cursor);
        output += edit.replacement;
        cursor = edit.end;
    }
    output.append(bytes, cursor, bytes.size() - cursor);
    return output;
}

std::string EmitTable(const std::string& original, const std::map<std::uint32_t, Positions>& positions,
    const ProvinceRasterImport& raster, const TerrainRules& rules)
{
    const auto rasterIds = ValidateRaster(raster);
    const auto defaultPositions = NativeDefaultPositions(raster);
    const auto bytes = NormalizeLf(original);
    const auto parsed = Parse(bytes, "world.dentitytable");
    Require(parsed.document.root.entries.size() == 1, "expected one entity_table");
    const auto& table = Required(parsed.document.root, "entity_table");
    Require(Scalar(Required(table, "entity_type")) == "dillen.map.region", "unexpected world entity type");
    std::size_t totalColumns = 0;
    std::size_t geographyEnd = 0;
    std::optional<std::size_t> sourceColumn;
    std::optional<std::size_t> seaColumn;
    std::optional<std::size_t> terrainColumn;
    const Node* geographyColumns = nullptr;
    for (const auto& entry : table.entries)
    {
        if (!entry.key || entry.key->text != "component") continue;
        Require(entry.relation == RelationOperator::Assign && entry.value, "invalid component assignment");
        const auto& columns = Required(*entry.value, "columns");
        const auto values = Values(columns);
        const bool geography = Scalar(Required(*entry.value, "type")) == "dillen.map.geography";
        std::set<std::string> names;
        if (geography)
        {
            Require(!geographyColumns && !values.empty(), "duplicate or empty geography component");
            geographyColumns = &columns;
        }
        for (const auto* value : values)
        {
            const auto name = Scalar(*value);
            Require(names.insert(name).second, "duplicate component column " + name);
            ++totalColumns;
            if (!geography) continue;
            if (name == "source_id") sourceColumn = totalColumns;
            else if (name == "is_sea") seaColumn = totalColumns;
            else if (name == "terrain") terrainColumn = totalColumns;
        }
        if (geography) geographyEnd = totalColumns;
    }
    Require(geographyColumns && sourceColumn && seaColumn, "missing authoritative source_id/is_sea columns");
    std::vector<Edit> edits;
    if (!terrainColumn)
    {
        const auto lastColumn = Values(*geographyColumns).back()->span.end.offset;
        edits.push_back({lastColumn, lastColumn, " terrain"});
    }
    const auto& rows = Required(table, "rows");
    Require(rows.kind == NodeKind::Block && !rows.entries.empty(), "missing authoritative geography rows");
    std::set<std::uint32_t> seenSources;
    std::set<std::string> seenRows;
    std::size_t gaps = 0;
    std::ostringstream gapDetails;
    for (const auto& entry : rows.entries)
    {
        Require(entry.key && entry.key->text == "row" && entry.relation == RelationOperator::Assign && entry.value,
            "invalid geography row at line " + std::to_string(entry.span.begin.line));
        const auto values = Values(*entry.value);
        Require(values.size() == totalColumns + 1, "column count mismatch at line " + std::to_string(entry.span.begin.line));
        Require(seenRows.insert(Scalar(*values.front())).second, "duplicate entity row identity");
        const auto identity = Identifier(Scalar(*values[*sourceColumn]));
        Require(seenSources.insert(identity).second, "duplicate source_id " + std::to_string(identity));
        const auto seaValue = IntegerValue<unsigned>(Scalar(*values[*seaColumn]));
        Require(seaValue <= 1, "is_sea must be 0 or 1 for " + std::to_string(identity));
        try
        {
            Require(rasterIds.count(identity) != 0, "source_id missing from raster definitions");
            const auto defaults = defaultPositions.find(identity);
            Require(defaults != defaultPositions.end(), "no province pixels for native position defaults");
            const auto position = positions.find(identity);
            const auto resolved = ResolvePositions(defaults->second,
                position == positions.end() ? Positions{} : position->second, seaValue != 0, raster);
            const auto category = Classify(identity, seaValue != 0, resolved, raster, rules);
            const auto value = Quote(raster.terrainCategories.at(category).name);
            if (terrainColumn)
            {
                const auto& span = values[*terrainColumn]->span;
                edits.push_back({span.begin.offset, span.end.offset, value});
            }
            else
            {
                const auto offset = values[geographyEnd]->span.end.offset;
                edits.push_back({offset, offset, " " + value});
            }
        }
        catch (const std::exception& error)
        {
            ++gaps;
            if (gaps <= 20) gapDetails << "\nworld.dentitytable:" << entry.span.begin.line
                << ": province " << identity << ": " << error.what();
        }
    }
    Require(seenSources == rasterIds, "world table and raster definition province sets differ");
    for (const auto identity : rules.pointSamples)
        Require(seenSources.count(identity) != 0, "point_sample is not a world province: " + std::to_string(identity));
    Require(gaps == 0, "terrain classification failed for " + std::to_string(gaps)
        + " provinces (first 20 shown); no table emitted" + gapDetails.str());
    return ApplyEdits(bytes, std::move(edits));
}

template<class Action>
void ExpectFailure(Action action, std::string_view expected)
{
    try
    {
        action();
    }
    catch (const std::exception& error)
    {
        Require(std::string_view(error.what()).find(expected) != std::string_view::npos,
            "self-test unexpected error: " + std::string(error.what()));
        return;
    }
    throw std::runtime_error("self-test expected rejection: " + std::string(expected));
}

void NativeDefaultsSelfTest()
{
    ProvinceRasterImport raster;
    raster.width = 8;
    raster.height = 8;
    raster.sourceIdByIndex = {0, 7, 41, 83, 84, 85, 86};
    raster.indexRaster.assign(64, 0);
    raster.terrainByPixel.assign(64, 2);
    raster.terrainCategories = {{"ocean", 0, 0, 255, true}, {"mountain", 0, 0, 0, false}, {"plains", 0, 0, 0, false}};
    const auto provincePixel = [&](std::int64_t column, std::int64_t originalRow, std::uint16_t dense) {
        raster.indexRaster[PixelOffset(raster, column, originalRow)] = dense;
    };
    provincePixel(1, 2, 1);
    provincePixel(2, 2, 1);
    provincePixel(1, 3, 1);
    provincePixel(6, 6, 1);
    provincePixel(2, 1, 2);
    provincePixel(3, 4, 2);
    provincePixel(0, 5, 3);
    provincePixel(5, 0, 4);
    provincePixel(7, 7, 5);
    ValidateRaster(raster);
    const auto defaults = NativeDefaultPositions(raster);
    const auto pointIs = [](const std::optional<Point>& point, float horizontal, float vertical) {
        return point && point->horizontal == horizontal && point->vertical == vertical;
    };
    Require(pointIs(defaults.at(7).unit, 4, 4) && pointIs(defaults.at(7).text, 4, 2),
        "inclusive asymmetric bbox or original-y conversion failed");
    Require(pointIs(defaults.at(41).unit, 3, 3) && pointIs(defaults.at(85).unit, 7, 7),
        "even bbox or single-pixel center failed");
    Require(pointIs(defaults.at(83).unit, 1, 1) && pointIs(defaults.at(84).unit, 1, 1)
        && pointIs(defaults.at(83).text, 1, -1), "zero center must reset both coordinates before text offset");
    Require(defaults.count(86) == 0, "empty province must not receive invented defaults");
    raster.terrainByPixel[PixelOffset(raster, 4, 2)] = 0;
    raster.terrainByPixel[PixelOffset(raster, 2, 5)] = 0;
    raster.terrainByPixel[PixelOffset(raster, 6, 1)] = 1;
    const TerrainRules rules;
    Require(Classify(7, true, ResolvePositions(defaults.at(7), {}, true, raster), raster, rules) == 2,
        "sea without explicit text must sample default unit, not default text");
    Require(Classify(83, true, ResolvePositions(defaults.at(83), {}, true, raster), raster, rules) == 2,
        "unused default sea text must not replace valid unit");
    const Positions unitOnly{Point{6, 1}, std::nullopt};
    const Positions textOnly{std::nullopt, Point{2.9f, 5.9f}};
    const auto landUnit = ResolvePositions(defaults.at(7), unitOnly, false, raster);
    const auto landText = ResolvePositions(defaults.at(7), textOnly, false, raster);
    Require(pointIs(landUnit.text, 4, 2) && pointIs(landText.unit, 4, 4), "land overrides changed another field's defaults");
    Require(Classify(7, true, ResolvePositions(defaults.at(7), unitOnly, true, raster), raster, rules) == 1,
        "explicit sea unit without text was discarded");
    const auto seaText = ResolvePositions(defaults.at(7), textOnly, true, raster);
    Require(pointIs(seaText.unit, 2, 5) && Classify(7, true, seaText, raster, rules) == 0,
        "explicit sea text must synchronize truncated unit");
    const auto ordered = ParsePositions("7 = { text_position = { x = 2.9 y = 5.9 } unit = { x = 6 y = 1 } } "
        "41 = { unit = { x = 6 y = 1 } text_position = { x = 2.9 y = 5.9 } }");
    Require(Classify(7, true, ResolvePositions(defaults.at(7), ordered.at(7), true, raster), raster, rules) == 1
        && Classify(7, true, ResolvePositions(defaults.at(7), ordered.at(41), true, raster), raster, rules) == 0,
        "sea unit/text overrides ignored source order");
    ExpectFailure([&] { ResolvePositions(defaults.at(7), Positions{Point{8, 1}, textOnly.text}, true, raster); }, "explicit unit");
    ExpectFailure([&] { ResolvePositions(defaults.at(7), Positions{unitOnly.unit, Point{8, 1}, false}, true, raster); }, "explicit text_position");
}

void SelfTest()
{
    NativeDefaultsSelfTest();
    ProvinceRasterImport raster;
    raster.width = 40;
    raster.height = 40;
    raster.sourceIdByIndex = {0, 7, 41};
    raster.indexRaster.assign(1600, 2);
    raster.terrainByPixel.assign(1600, 255);
    raster.terrainCategories = {{"ocean", 0, 0, 255, true}, {"mountain", 0, 0, 0, false}, {"plains", 0, 0, 0, false}};
    raster.seaByIndex = {0, 1, 0};
    const auto pixel = [&](std::int64_t column, std::int64_t originalRow, std::uint16_t province, std::uint8_t category) {
        const auto offset = PixelOffset(raster, column, originalRow);
        raster.indexRaster[offset] = province;
        raster.terrainByPixel[offset] = category;
    };
    const Positions positions{Point{30.9f, 2.9f}, Point{20.9f, 20.9f}};
    TerrainRules rules;
    pixel(30, 2, 1, 2);
    pixel(30, 37, 1, 0);
    Require(Classify(7, false, positions, raster, rules) == 2, "no-vote unit fallback or y conversion failed");
    pixel(10, 10, 1, 2);
    pixel(29, 29, 1, 2);
    pixel(20, 20, 1, 1);
    pixel(30, 20, 1, 1);
    pixel(9, 20, 1, 1);
    pixel(20, 30, 1, 1);
    pixel(20, 9, 1, 1);
    Require(Classify(7, false, positions, raster, rules) == 2, "20x20 asymmetric window failed");
    pixel(29, 29, 2, 255);
    Require(Classify(7, false, positions, raster, rules) == 1, "category-order tie or province mask failed");
    rules.pointSamples.insert(7);
    pixel(20, 20, 1, 2);
    pixel(10, 10, 1, 1);
    pixel(29, 29, 1, 1);
    Require(Classify(7, false, positions, raster, rules) == 2, "declared point sample failed");
    pixel(20, 20, 1, 0);
    Require(Classify(7, false, positions, raster, rules) == 1, "land-water fallback failed");
    const auto seaPositions = ResolvePositions(positions, Positions{std::nullopt, positions.text}, true, raster);
    Require(Classify(7, true, seaPositions, raster, rules) == 0, "sea text sample failed");
    pixel(20, 20, 1, 2);
    Require(Classify(7, true, seaPositions, raster, rules) == 2, "sea sampled category was overridden");
    ExpectFailure([&] { Classify(7, false, Positions{std::nullopt, positions.text}, raster, rules); }, "missing unit");
    ExpectFailure([&] { Classify(7, false, Positions{positions.unit, std::nullopt}, raster, rules); }, "missing text_position");
    ExpectFailure([&] { ResolvePositions(positions, Positions{std::nullopt, Point{40, 0}}, true, raster); }, "out-of-bounds");
    rules.pointSamples.clear();
    pixel(10, 10, 1, 255);
    ExpectFailure([&] { Classify(7, false, positions, raster, rules); }, "invalid terrain category");
    pixel(30, 2, 1, 255);
    ExpectFailure([&] { Classify(7, false, positions, raster, rules); }, "invalid terrain category");
    raster.indexRaster.assign(1600, 2);
    raster.terrainByPixel.assign(1600, 255);
    pixel(30, 2, 1, 2);
    pixel(39, 0, 1, 1);
    Require(Classify(7, false, Positions{positions.unit, Point{0, 0}}, raster, rules) == 2, "window wrapped at map edge");
    pixel(20, 20, 1, 2);
    pixel(5, 5, 2, 0);
    const std::map<std::uint32_t, Positions> tablePositions = {{7, positions}, {41, {std::nullopt, Point{5, 5}}}};
    const std::string table = "# geometry must survive\r\nentity_table = {\r\n"
        " entity_type = dillen.map.region\r\n name_prefix = fixture_\r\n"
        " component = { type = dillen.map.geography schema_version = 1 columns = { center_x source_id is_sea width_pixels } }\r\n"
        " component = { type = fixture.other schema_version = 1 columns = { flag } }\r\n"
        " rows = {\r\n row = { 100 12.50 7 0 8 yes } # first\r\n row = { 200 90.00 41 1 3 no }\r\n }\r\n}\r\n";
    auto expected = NormalizeLf(table);
    const auto replaceOnce = [](std::string& bytes, const std::string& oldValue, const std::string& newValue) {
        const auto offset = bytes.find(oldValue);
        Require(offset != std::string::npos, "self-test replacement missing");
        bytes.replace(offset, oldValue.size(), newValue);
    };
    replaceOnce(expected, "width_pixels }", "width_pixels terrain }");
    replaceOnce(expected, "8 yes", "8 \"plains\" yes");
    replaceOnce(expected, "3 no", "3 \"ocean\" no");
    Require(EmitTable(table, tablePositions, raster, rules) == expected, "table preservation or authoritative is_sea failed");
    Require(EmitTable(expected, tablePositions, raster, rules) == expected, "terrain append is not idempotent");
    auto stale = expected;
    replaceOnce(stale, "\"plains\"", "\"obsolete\"");
    Require(EmitTable(stale, tablePositions, raster, rules) == expected, "existing terrain replacement failed");
    auto duplicate = expected;
    replaceOnce(duplicate, "width_pixels terrain", "width_pixels terrain terrain");
    ExpectFailure([&] { EmitTable(duplicate, tablePositions, raster, rules); }, "duplicate component column");
    auto missingPositions = tablePositions;
    missingPositions.erase(7);
    pixel(30, 10, 1, 2);
    Require(EmitTable(table, missingPositions, raster, rules) == expected, "missing province positions must use native defaults");
    missingPositions[7] = Positions{std::nullopt, positions.text};
    Require(EmitTable(table, missingPositions, raster, rules) == expected, "missing unit must use native default");
    missingPositions[7] = Positions{positions.unit, std::nullopt};
    Require(EmitTable(table, missingPositions, raster, rules) == expected, "missing text must use native default");
    auto emptyProvinceRaster = raster;
    emptyProvinceRaster.indexRaster.assign(1600, 2);
    ExpectFailure([&] { EmitTable(table, tablePositions, emptyProvinceRaster, rules); }, "no province pixels");
    const auto parsedPositions = ParsePositions("7 = { unit = { x = 30.9 y = 2.9 } text_position = { x = 20.9 y = 20.9 } }");
    Require(parsedPositions.at(7).unit.has_value() && parsedPositions.at(7).text.has_value(), "position parser failed");
    ExpectFailure([] { ParsePositions("7 = {} 7 = {}"); }, "duplicate position");
    ExpectFailure([] { ParsePositions("7 = { unit = { x = nan y = 1 } }"); }, "invalid coordinate");
    const std::string ruleBytes = "province_terrain_rules = { version = 1 anchor = text_position fallback = unit "
        "sea_anchor = effective_unit sea_text_override = copy_to_unit position_override_order = source "
        "coordinates = north_at_bottom raster_coordinates = north_at_top "
        "integer_conversion = truncate window = { negative = -10 positive = 9 } window_bounds = skip_outside "
        "window_membership = current_province category_order = terrain_txt tie_break = first no_votes = fallback "
        "land_water = first_nonwater sea_terrain = sampled missing_position = native_bbox_defaults invalid_category = error "
        "default_bbox = raster_inclusive_min_max default_unit = bbox_integer_center default_text_offset_y = -2 "
        "default_zero_center = both_one missing_pixels = error point_sample = { 7 } }";
    const auto parsedRules = ParseRules(ruleBytes);
    Require(parsedRules.negativeOffset == -10 && parsedRules.positiveOffset == 9 && parsedRules.pointSamples.count(7), "rule parser failed");
    auto badRules = ruleBytes;
    replaceOnce(badRules, "north_at_bottom", "north_at_top");
    ExpectFailure([&] { ParseRules(badRules); }, "unsupported coordinates");
    Require(NormalizeLf("first\r\nsecond\rthird\n") == "first\nsecond\nthird\n", "LF normalization failed");
    std::cerr << "province terrain self-test passed\n";
}

}

int main(int count, char** arguments)
{
    try
    {
        if (count == 2 && std::string_view(arguments[1]) == "--self-test")
        {
            SelfTest();
            return 0;
        }
        Require(count == 3 && (std::string_view(arguments[1]) == "--emit" || std::string_view(arguments[1]) == "--check"),
            "usage: province_terrain_import --emit|--check <game-root> | --self-test");
        const std::filesystem::path root(arguments[2]);
        const auto rules = ParseRules(Read(root / "map/source/province_terrain_rules.txt"));
        const auto positions = ParsePositions(Read(root / "map/source/positions.txt"));
        const auto table = Read(root / "map/world/entities/world.dentitytable");
        dillen::adapter::ProvinceRasterImportOptions options;
        options.raster = root / "map/source/provinces.bmp";
        options.definitions = root / "map/source/definition.csv";
        options.terrain = root / "map/source/terrain.bmp";
        options.terrainDefinitions = root / "map/source/terrain.txt";
        options.northAtImageBottom = false;
        const auto raster = dillen::adapter::ImportProvinceRaster(options);
        const auto output = EmitTable(table, positions, raster, rules);
        if (std::string_view(arguments[1]) == "--emit")
        {
            std::cout << output;
            Require(static_cast<bool>(std::cout), "table output failed");
        }
        else Require(NormalizeLf(table) == output, "world.dentitytable terrain differs; apply --emit output before freezing");
        std::cerr << "province terrain: provinces=" << raster.Count() << " categories=" << raster.terrainCategories.size()
            << " geometry=" << raster.width << 'x' << raster.height << " point_samples=" << rules.pointSamples.size()
            << " unclassified_raster_pixels=" << raster.terrainUnclassifiedPixels << " unknown_province_colours=" << raster.unknown.size() << '\n';
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << "province terrain import: " << error.what() << '\n';
        return 1;
    }
}
