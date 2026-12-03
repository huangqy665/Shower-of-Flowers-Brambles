#include "terrain_definitions.hpp"

#include <charconv>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "syntax_parser.hpp"

namespace dillen::adapter {

namespace {

std::string Text(const syntax::Token& token)
{
    return token.kind == syntax::TokenKind::QuotedString
        ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
}

const syntax::Node* Find(const syntax::Node& node, const std::string& key)
{
    for (const auto& entry : node.entries)
        if (entry.key && Text(*entry.key) == key
            && entry.relation == syntax::RelationOperator::Assign)
            return entry.value.get();
    return nullptr;
}

std::vector<long> Numbers(const syntax::Node& block)
{
    std::vector<long> result;
    for (const auto& entry : block.entries)
    {
        if (entry.key || !entry.value || entry.value->kind != syntax::NodeKind::Scalar)
            continue;
        const auto text = entry.value->scalar.text;
        long value = 0;
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
        if (parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size())
            result.push_back(value);
    }
    return result;
}

bool IsYes(const syntax::Node* node)
{
    if (!node || node->kind != syntax::NodeKind::Scalar) return false;
    const auto text = Text(node->scalar);
    return text == "yes" || text == "true" || text == "1";
}

}

bool ParseTerrainDefinitions(
    const std::filesystem::path& path,
    TerrainDefinitions& out,
    std::string& message
)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        message = path.string() + ": could not be opened";
        return false;
    }
    const std::string text((std::istreambuf_iterator<char>(file)),
        std::istreambuf_iterator<char>());
    const auto parsed = syntax::ParseStructuredText(text);
    if (!parsed.Succeeded())
    {
        const auto& diagnostic = parsed.diagnostics.front();
        message = path.string() + ":" + std::to_string(diagnostic.span.begin.line)
            + ": " + diagnostic.message;
        return false;
    }
    const auto& root = parsed.document.root;
    const auto* categories = Find(root, "categories");
    if (!categories || categories->kind != syntax::NodeKind::Block)
    {
        message = path.string() + ": no categories block";
        return false;
    }
    TerrainDefinitions candidate;
    candidate.categoryByIndex.fill(-1);
    std::vector<std::pair<std::string, std::size_t>> byName;
    for (const auto& entry : categories->entries)
    {
        if (!entry.key || entry.relation != syntax::RelationOperator::Assign
            || !entry.value || entry.value->kind != syntax::NodeKind::Block)
            continue;
        TerrainCategory category;
        category.name = Text(*entry.key);
        const auto* colour = Find(*entry.value, "color");
        if (colour && colour->kind == syntax::NodeKind::Block)
        {
            const auto rgb = Numbers(*colour);
            if (rgb.size() >= 3)
            {
                const auto clamp = [](long value) -> std::uint8_t {
                    return static_cast<std::uint8_t>(value < 0 ? 0 : (value > 255 ? 255 : value));
                };
                category.red = clamp(rgb[0]);
                category.green = clamp(rgb[1]);
                category.blue = clamp(rgb[2]);
            }
        }
        category.isWater = IsYes(Find(*entry.value, "is_water"));
        byName.emplace_back(category.name, candidate.categories.size());
        candidate.categories.push_back(std::move(category));
    }
    if (candidate.categories.empty())
    {
        message = path.string() + ": categories block is empty";
        return false;
    }
    for (const auto& entry : root.entries)
    {
        if (!entry.key || Text(*entry.key) == "categories"
            || !entry.value || entry.value->kind != syntax::NodeKind::Block)
            continue;
        const auto* type = Find(*entry.value, "type");
        const auto* colour = Find(*entry.value, "color");
        if (!type || type->kind != syntax::NodeKind::Scalar
            || !colour || colour->kind != syntax::NodeKind::Block)
            continue;
        const auto name = Text(type->scalar);
        for (const auto& category : byName)
        {
            if (category.first != name) continue;
            for (const auto index : Numbers(*colour))
                if (index >= 0 && index < 256)
                    candidate.categoryByIndex[static_cast<std::size_t>(index)]
                        = static_cast<std::int16_t>(category.second);
            break;
        }
    }
    out = std::move(candidate);
    message.clear();
    return true;
}

}
