#include "gui_condition_groups.hpp"

#include <fstream>
#include <iterator>

#include "syntax_parser.hpp"

namespace dillen::presentation::gui {

bool GuiConditionGroups::LoadFile(const std::filesystem::path& path, std::string& message)
{
    std::ifstream stream(path, std::ios::binary);
    if (!stream) { message = "cannot read condition groups: " + path.string(); return false; }
    const std::string bytes{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
    if (stream.bad()) { message = "cannot read condition groups: " + path.string(); return false; }
    return LoadSource(path.generic_string(), bytes, message);
}

bool GuiConditionGroups::LoadSource(std::string_view path, std::string_view bytes, std::string& message)
{
    const auto parsed = syntax::ParseStructuredText(bytes);
    if (!parsed.Succeeded())
    {
        message = std::string(path) + ":" + std::to_string(parsed.diagnostics.front().span.begin.line)
            + ": " + parsed.diagnostics.front().message;
        return false;
    }
    decltype(groups_) candidate;
    for (const auto& entry : parsed.document.root.entries)
    {
        const auto fail = [&] {
            message = std::string(path) + ":" + std::to_string(entry.span.begin.line)
                + ": condition groups require unique named lists of scalar values";
            return false;
        };
        if (!entry.key || entry.relation != syntax::RelationOperator::Assign
            || !entry.value || entry.value->kind != syntax::NodeKind::Block) return fail();
        const auto name = entry.key->kind == syntax::TokenKind::QuotedString
            ? syntax::DecodeQuotedString(entry.key->text) : std::string(entry.key->text);
        if (name.empty() || candidate.count(name)) return fail();
        std::set<std::string, std::less<>> values;
        for (const auto& item : entry.value->entries)
        {
            if (item.key || !item.value || item.value->kind != syntax::NodeKind::Scalar) return fail();
            const auto& token = item.value->scalar;
            auto value = token.kind == syntax::TokenKind::QuotedString
                ? syntax::DecodeQuotedString(token.text) : std::string(token.text);
            if (value.empty()) return fail();
            values.insert(std::move(value));
        }
        candidate.emplace(name, std::move(values));
    }
    groups_ = std::move(candidate);
    message.clear();
    return true;
}

bool GuiConditionGroups::Contains(std::string_view group) const
{
    return groups_.find(group) != groups_.end();
}

bool GuiConditionGroups::Matches(std::string_view group, std::string_view value) const
{
    const auto found = groups_.find(group);
    return found != groups_.end() && found->second.find(value) != found->second.end();
}

}
