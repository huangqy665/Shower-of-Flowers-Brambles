#include "delimited_source.hpp"

#include <set>

namespace dillen::parser {

syntax::ParseResult ParseDelimitedSource(std::string_view bytes, syntax::SourceId source,
    char separator, std::string_view endRow, std::deque<std::string>& storage)
{
    syntax::ParseResult output;
    output.document.root.kind = syntax::NodeKind::Block;
    std::vector<std::string> headers;
    std::size_t offset = 0;
    std::uint32_t lineNumber = 1;
    bool ended = false;
    const auto span = [&](std::size_t start, std::size_t finish)
    {
        return syntax::SourceSpan{{source, offset + start, lineNumber, static_cast<std::uint32_t>(start + 1)},
            {source, offset + finish, lineNumber, static_cast<std::uint32_t>(finish + 1)}};
    };
    const auto token = [&](std::string text, syntax::SourceSpan location)
    {
        storage.push_back(std::move(text));
        return syntax::Token{syntax::TokenKind::BareScalar, storage.back(), location};
    };
    while (offset < bytes.size())
    {
        const auto newline = bytes.find('\n', offset);
        auto line = bytes.substr(offset, newline == std::string_view::npos ? bytes.size() - offset : newline - offset);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const auto first = line.find_first_not_of(" \t");
        if (first != std::string_view::npos && line[first] != '#')
        {
            if (ended)
            {
                output.diagnostics.push_back({"native_source.delimited_invalid", "data follows the declared terminal row", span(0, line.size())});
                return output;
            }
            if (!endRow.empty() && line == endRow) ended = true;
            else
            {
                std::vector<syntax::Token> cells;
                std::size_t column = 0;
                while (true)
                {
                    const auto start = column;
                    std::string value;
                    if (column < line.size() && line[column] == '"')
                    {
                        ++column;
                        bool closed = false;
                        while (column < line.size())
                        {
                            const char character = line[column++];
                            if (character != '"') value.push_back(character);
                            else if (column < line.size() && line[column] == '"') { value.push_back('"'); ++column; }
                            else { closed = true; break; }
                        }
                        if (!closed || (column < line.size() && line[column] != separator))
                        {
                            output.diagnostics.push_back({"native_source.delimited_invalid",
                                "quoted fields must close within one physical line and precede a separator", span(start, column)});
                            return output;
                        }
                    }
                    else
                    {
                        while (column < line.size() && line[column] != separator) value.push_back(line[column++]);
                        if (value.find('"') != std::string::npos)
                        {
                            output.diagnostics.push_back({"native_source.delimited_invalid", "quote in unquoted field", span(start, column)});
                            return output;
                        }
                    }
                    cells.push_back(token(std::move(value), span(start, column)));
                    if (column == line.size()) break;
                    ++column;
                }
                if (headers.empty())
                {
                    std::set<std::string> unique;
                    for (const auto& cell : cells)
                    {
                        if (cell.text.empty() || !unique.insert(std::string(cell.text)).second)
                        {
                            output.diagnostics.push_back({"native_source.delimited_invalid", "header names must be nonempty and unique", cell.span});
                            return output;
                        }
                        headers.emplace_back(cell.text);
                    }
                }
                else
                {
                    if (cells.size() != headers.size())
                    {
                        output.diagnostics.push_back({"native_source.delimited_invalid", "row width differs from its header", span(0, line.size())});
                        return output;
                    }
                    syntax::Entry row;
                    row.span = span(0, line.size());
                    row.key = token(std::to_string(lineNumber), row.span);
                    row.relation = syntax::RelationOperator::Assign;
                    row.value = std::make_unique<syntax::Node>();
                    row.value->kind = syntax::NodeKind::Block;
                    row.value->span = row.span;
                    for (std::size_t index = 0; index < cells.size(); ++index)
                    {
                        syntax::Entry field;
                        field.span = cells[index].span;
                        field.key = token(headers[index], field.span);
                        field.relation = syntax::RelationOperator::Assign;
                        field.value = std::make_unique<syntax::Node>();
                        field.value->span = field.span;
                        field.value->scalar = cells[index];
                        row.value->entries.push_back(std::move(field));
                    }
                    output.document.root.entries.push_back(std::move(row));
                }
            }
        }
        if (newline == std::string_view::npos) break;
        offset = newline + 1;
        ++lineNumber;
    }
    output.document.root.span = {{source, 0, 1, 1}, {source, bytes.size(), lineNumber, 1}};
    if (headers.empty()) output.diagnostics.push_back({"native_source.delimited_invalid", "a delimited source requires a header", output.document.root.span});
    return output;
}

}
