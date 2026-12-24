#include <iostream>
#include <string>
#include <vector>

#include "diagnostic.hpp"
#include "parser_cursor.hpp"
#include "source_buffer.hpp"
#include "syntax_parser.hpp"
#include "token.hpp"

namespace
{

bool CheckLexer()
{
    const std::string text =
        "# header\r\n"
        "owner = CHI\n"
        "neutrality < 50\n"
        "start = 1936.1.1\n"
        "name = \"quoted value\"\n"
        "block = { 1 nested = { active = yes } }\n";
    dillen::parser::SourceBuffer source(
        1,
        "probe/test.txt",
        "probe/test.txt",
        text
    );
    const dillen::syntax::ParseResult parsed =
        dillen::syntax::ParseStructuredText(text, source.Id());
    const std::vector<dillen::syntax::Token>& tokens =
        parsed.document.tokens;

    using dillen::syntax::TokenKind;
    return parsed.Succeeded()
        && dillen::source::IsValidSourceDocumentIdentity(source.Identity())
        && source.Identity().id == 1
        && source.Identity().canonicalPath == "probe/test.txt"
        && source.Identity().contentDigest
            == dillen::source::ComputeSourceContentDigest(text)
        && tokens.size() == 25
        && tokens[0].kind == TokenKind::BareScalar
        && tokens[0].text == "owner"
        && tokens[4].kind == TokenKind::Less
        && tokens[5].kind == TokenKind::BareScalar
        && tokens[8].kind == TokenKind::BareScalar
        && tokens[11].kind == TokenKind::QuotedString
        && tokens[11].text == "quoted value"
        && tokens[0].span.begin.line == 2
        && tokens[0].span.begin.column == 1
        && parsed.document.root.entries.size() == 5
        && parsed.document.root.entries[4].value
        && parsed.document.root.entries[4].value->entries.size() == 2;
}

bool CheckCursor()
{
    const std::string text =
        "owner = CHI\n"
        "neutrality <= 50\n"
        "start = 1936.1.1\n"
        "enabled = yes\n"
        "ignored = { one two nested = { value = 3 } }\n";
    dillen::parser::SourceBuffer source(
        2,
        "probe/cursor.txt",
        "probe/cursor.txt",
        text
    );
    dillen::parser::DiagnosticBag diagnostics;
    dillen::parser::ParserCursor cursor(source, diagnostics);
    dillen::parser::Token token;
    dillen::parser::Token value;
    dillen::parser::RelationOperator relation;
    std::int64_t integer = 0;
    dillen::parser::ClausewitzDate date;
    bool enabled = false;

    if (!cursor.ReadKey(token)
        || token.text != "owner"
        || !cursor.ReadRelation(relation)
        || relation != dillen::parser::RelationOperator::Assign
        || !cursor.ReadScalar(value)
        || value.text != "CHI"
        || !cursor.ReadKey(token)
        || token.text != "neutrality"
        || !cursor.ReadRelation(relation)
        || relation != dillen::parser::RelationOperator::LessEqual
        || !cursor.ReadInt64(integer)
        || integer != 50
        || !cursor.ReadKey(token)
        || !cursor.ReadRelation(relation)
        || !cursor.ReadDate(date)
        || date.year != 1936
        || date.month != 1
        || date.day != 1
        || !cursor.ReadKey(token)
        || !cursor.ReadRelation(relation)
        || !cursor.ReadBool(enabled)
        || !enabled
        || !cursor.ReadKey(token)
        || token.text != "ignored"
        || !cursor.ReadRelation(relation)
        || !cursor.SkipBlock()
        || !cursor.AtEnd())
    {
        return false;
    }
    return !diagnostics.HasErrors();
}

bool CheckDiagnostics()
{
    dillen::parser::SourceBuffer source(
        3,
        "probe/bad.txt",
        "probe/bad.txt",
        "name = \"unterminated"
    );
    const dillen::syntax::ParseResult parsed =
        dillen::syntax::ParseStructuredText(source.Bytes(), source.Id());
    return parsed.diagnostics.size() == 1
        && parsed.diagnostics[0].code == "syntax.unterminated_string"
        && parsed.diagnostics[0].span.begin.line == 1;
}

bool CheckUnifiedSuperset()
{
    const std::string text =
        "color = 0xff204060; heading = 1.0f\n"
        "values = { 1 \"gfx\\\\FX\\\\button.fx\" }\n";
    const dillen::syntax::ParseResult parsed =
        dillen::syntax::ParseStructuredText(text, 4);
    if (!parsed.Succeeded()
        || parsed.document.root.entries.size() != 3
        || !parsed.document.root.entries[2].value
        || parsed.document.root.entries[2].value->entries.size() != 2)
    {
        return false;
    }
    const dillen::syntax::Node& values =
        *parsed.document.root.entries[2].value;
    return parsed.document.root.entries[0].value->scalar.text == "0xff204060"
        && parsed.document.root.entries[1].value->scalar.text == "1.0f"
        && dillen::syntax::DecodeQuotedString(
            values.entries[1].value->scalar.text
        ) == "gfx\\FX\\button.fx";
}

bool CheckTokenStreamRecovery()
{
    const std::string text = "value = 1 } section = { child = 2";
    const dillen::syntax::ParseResult strict =
        dillen::syntax::ParseStructuredText(text, 5);
    const dillen::syntax::ParseResult tokens =
        dillen::syntax::ParseStructuredText(
            text,
            5,
            dillen::syntax::ParseMode::TokensOnly
        );
    return !strict.Succeeded()
        && tokens.Succeeded()
        && tokens.document.tokens.size() == 11;
}

bool CheckStructuredGroups()
{
    std::string text;
    for (std::size_t index = 0; index < 2048; ++index)
        text += std::to_string(index) + " = { field = { value = \"}\" } } # }\r\n";
    std::size_t seen = 0;
    std::size_t groups = 0;
    bool valid = true;
    const auto collect = [&](const dillen::syntax::Node& root) {
        ++groups;
        for (const auto& entry : root.entries)
        {
            if (!entry.key || entry.key->text != std::to_string(seen)
                || entry.span.begin.line != seen + 1 || entry.span.begin.source != 8) valid = false;
            ++seen;
        }
    };
    if (!dillen::syntax::VisitStructuredGroups(text, 8, collect).empty() || !valid || seen != 2048 || groups < 2)
        return false;
    text += "last = { field = yes";
    const auto issues = dillen::syntax::VisitStructuredGroups(text, 8, [](const auto&) {});
    return issues.size() == 1 && issues[0].code == "syntax.unterminated_block"
        && issues[0].span.begin.line == 2049;
}

bool CheckStructuralDiagnosticLocations()
{
    const dillen::syntax::ParseResult unclosed =
        dillen::syntax::ParseStructuredText(
            "outer = {\n inner = { value = yes\n", 6
        );
    const dillen::syntax::ParseResult missingValue =
        dillen::syntax::ParseStructuredText(
            "controls = \n controls = 1178\n", 7
        );
    return unclosed.diagnostics.size() == 1
        && unclosed.diagnostics[0].code == "syntax.unterminated_block"
        && unclosed.diagnostics[0].span.begin.line == 2
        && unclosed.diagnostics[0].span.begin.column == 10
        && missingValue.diagnostics.size() == 1
        && missingValue.diagnostics[0].code == "syntax.expected_value"
        && missingValue.diagnostics[0].span.begin.line == 1
        && missingValue.diagnostics[0].span.begin.column == 10;
}

}

int main()
{
    if (!CheckLexer())
    {
        std::cerr << "Parser lexer probe failed\n";
        return 1;
    }
    if (!CheckCursor())
    {
        std::cerr << "Parser cursor probe failed\n";
        return 2;
    }
    if (!CheckDiagnostics())
    {
        std::cerr << "Parser diagnostic probe failed\n";
        return 3;
    }
    if (!CheckUnifiedSuperset())
    {
        std::cerr << "Unified syntax superset probe failed\n";
        return 4;
    }
    if (!CheckTokenStreamRecovery())
    {
        std::cerr << "Token stream recovery probe failed\n";
        return 5;
    }
    if (!CheckStructuralDiagnosticLocations())
    {
        std::cerr << "Parser structural diagnostic locations failed\n";
        return 6;
    }
    if (!CheckStructuredGroups())
    {
        std::cerr << "Parser grouped structured text probe failed\n";
        return 7;
    }
    std::cout << "Parser syntax probe: passed\n";
    return 0;
}
