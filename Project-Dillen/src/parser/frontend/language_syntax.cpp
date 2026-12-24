#include "language_syntax.hpp"

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

#include "syntax_parser.hpp"

namespace dillen::frontend {

using parser::ParserCursor;
using parser::Token;

std::vector<NamedCoordinate> ParseNamedCoordinates(std::string_view text, std::string_view group)
{
    const auto coordinate = [](const syntax::Node& node, std::string_view key) -> std::optional<double> {
        for (const auto& member : node.entries)
        {
            if (!member.key || member.key->text != key || !member.value) continue;
            const auto token = member.value->scalar.text;
            if (token.empty()) return {};
            double value = 0;
            const auto end = token.data() + token.size();
            const auto result = std::from_chars(token.data(), end, value);
            if (result.ec == std::errc{} && result.ptr == end && std::isfinite(value)) return value;
        }
        return {};
    };
    std::vector<NamedCoordinate> result;
    const auto diagnostics = syntax::VisitStructuredGroups(text, 0, [&](const syntax::Node& root) {
        for (const auto& owner : root.entries)
        {
            if (!owner.key || !owner.value) continue;
            for (const auto& field : owner.value->entries)
            {
                if (!field.key || field.key->text != group || !field.value) continue;
                for (const auto& named : field.value->entries)
                {
                    if (!named.key || !named.value) continue;
                    const auto horizontal = coordinate(*named.value, "x");
                    const auto vertical = coordinate(*named.value, "y");
                    if (horizontal && vertical)
                        result.push_back({owner.key->text, named.key->text, *horizontal, *vertical});
                }
            }
        }
    });
    if (!diagnostics.empty())
        throw std::runtime_error("Invalid coordinate document at line "
            + std::to_string(diagnostics.front().span.begin.line) + ": " + diagnostics.front().message);
    return result;
}


bool BindNode(
    const syntax::Node& source,
    SyntaxNode& output,
    ParserCursor& cursor
)
{
    const auto initialize = [](
        const syntax::Node& from,
        SyntaxNode& to)
    {
        to.block = from.kind == syntax::NodeKind::Block;
        to.span = parser::ConvertSyntaxSpan(from.span);

        if (!to.block)
        {
            to.scalar =
                parser::ConvertSyntaxToken(from.scalar);
        }
    };

    struct Frame
    {
        const syntax::Node* source;
        SyntaxNode* target;
        std::size_t nextEntry = 0;
    };

    initialize(source, output);

    if (!output.block)
        return true;

    std::vector<Frame> work;
    work.reserve(128);
    work.push_back({&source, &output, 0});

    while (!work.empty())
    {
        Frame& frame = work.back();

        if (frame.nextEntry == frame.source->entries.size())
        {
            work.pop_back();
            continue;
        }

        const syntax::Entry& entry =
            frame.source->entries[frame.nextEntry++];

        if (!entry.value)
        {
            cursor.Diagnostics().Error(
                "parser.unexpected_token",
                "authoring entry has no value",
                parser::ConvertSyntaxSpan(entry.span)
            );
            return false;
        }

        if (!entry.key)
        {
            if (entry.value->kind != syntax::NodeKind::Scalar)
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.unexpected_bare_value",
                    "bare blocks are not allowed in authoring documents",
                    parser::ConvertSyntaxSpan(entry.span)
                );
                return false;
            }

            frame.target->items.push_back(
                parser::ConvertSyntaxToken(entry.value->scalar)
            );
            continue;
        }

        const Token key =
            parser::ConvertSyntaxToken(*entry.key);

        if (!entry.relation
            || *entry.relation
                != syntax::RelationOperator::Assign)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.assignment_required",
                "authoring properties must use '='",
                key.span
            );
            return false;
        }

        frame.target->keys.push_back(key);
        frame.target->values.emplace_back();

        SyntaxNode* child =
            &frame.target->values.back();

        initialize(*entry.value, *child);

        if (child->block)
        {
            work.push_back({
                entry.value.get(),
                child,
                0
            });
        }
    }

    return true;
}


bool ParseRoot(ParserCursor& cursor, ParsedRoot& output)
{
    if (!cursor.Valid())
    {
        for (const parser::Diagnostic& issue : cursor.Diagnostics().All())
        {
            if (issue.code == "syntax.unterminated_block")
            {
                cursor.Diagnostics().Error(
                    "dillen.authoring.unterminated_block",
                    "unexpected end of file inside authoring block",
                    issue.span
                );
                break;
            }
        }
        return false;
    }
    const syntax::Node& document = cursor.SyntaxDocument().root;
    if (document.entries.empty()
        || !document.entries.front().key
        || !document.entries.front().relation
        || *document.entries.front().relation
            != syntax::RelationOperator::Assign)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.root_assignment_required",
            "authoring document root must use '='",
            parser::ConvertSyntaxSpan(document.span)
        );
        return false;
    }
    const syntax::Entry& root = document.entries.front();
    output.keyword = parser::ConvertSyntaxToken(*root.key);
    if (!root.value || root.value->kind != syntax::NodeKind::Block)
    {
        cursor.Diagnostics().Error(
            "parser.unexpected_token",
            "authoring document root must be a block",
            output.keyword.span
        );
        return false;
    }
    if (!BindNode(*root.value, output.body, cursor))
    {
        return false;
    }
    while (!cursor.AtEnd()
        && cursor.Peek().span.end.offset <= root.value->span.end.offset)
    {
        cursor.Consume();
    }
    return true;
}

bool IsKeyAllowed(
    std::string_view key,
    std::initializer_list<std::string_view> allowed
)
{
    return std::find(allowed.begin(), allowed.end(), key)
        != allowed.end();
}

bool RejectUnknown(
    const SyntaxNode& block,
    std::initializer_list<std::string_view> allowed,
    ParserCursor& cursor,
    std::string_view context
)
{
    for (const Token& key : block.keys)
    {
        if (!IsKeyAllowed(key.text, allowed))
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.unknown_property",
                "unknown " + std::string(context)
                    + " property: " + std::string(key.text),
                key.span
            );
            return false;
        }
    }
    if (!block.items.empty())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.unexpected_bare_value",
            "bare values are not allowed in " + std::string(context),
            block.items.front().span
        );
        return false;
    }
    return true;
}

std::vector<std::size_t> FindAll(
    const SyntaxNode& block,
    std::string_view key
)
{
    std::vector<std::size_t> matches;
    for (std::size_t index = 0; index < block.keys.size(); ++index)
    {
        if (block.keys[index].text == key)
        {
            matches.push_back(index);
        }
    }
    return matches;
}

const SyntaxNode* FindUnique(
    const SyntaxNode& block,
    std::string_view key,
    ParserCursor& cursor,
    bool required
)
{
    const std::vector<std::size_t> matches = FindAll(block, key);
    if (matches.size() > 1)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.duplicate_property",
            "property appears more than once: " + std::string(key),
            block.keys[matches[1]].span
        );
        return nullptr;
    }
    if (matches.empty())
    {
        if (required)
        {
            cursor.Diagnostics().Error(
                "dillen.authoring.required_property_missing",
                "required property is missing: " + std::string(key),
                block.span
            );
        }
        return nullptr;
    }
    return &block.values[matches.front()];
}

bool RequireScalar(
    const SyntaxNode* node,
    ParserCursor& cursor,
    std::string_view property,
    Token& output
)
{
    if (node == nullptr)
    {
        return false;
    }
    if (node->block)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.scalar_required",
            "property requires a scalar value: " + std::string(property),
            node->span
        );
        return false;
    }
    output = node->scalar;
    return true;
}

bool ReadStringProperty(
    const SyntaxNode& block,
    std::string_view key,
    ParserCursor& cursor,
    std::string& output,
    bool required
)
{
    const SyntaxNode* node = FindUnique(block, key, cursor, required);
    if (node == nullptr)
    {
        return !required && !cursor.Diagnostics().HasErrors();
    }
    Token token;
    if (!RequireScalar(node, cursor, key, token))
    {
        return false;
    }
    output = std::string(token.text);
    return true;
}

bool ParseUnsigned(
    const Token& token,
    std::uint64_t maximum,
    std::uint64_t& output,
    ParserCursor& cursor
)
{
    std::string text(token.text);
    errno = 0;
    char* end = nullptr;
    const unsigned long long value = std::strtoull(
        text.c_str(),
        &end,
        0
    );
    if (errno == ERANGE
        || end != text.c_str() + text.size()
        || value > maximum)
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.unsigned_integer_required",
            "expected a non-negative integer in range",
            token.span
        );
        return false;
    }
    output = static_cast<std::uint64_t>(value);
    return true;
}

bool ReadUInt32Property(
    const SyntaxNode& block,
    std::string_view key,
    ParserCursor& cursor,
    std::uint32_t& output,
    bool required
)
{
    const SyntaxNode* node = FindUnique(block, key, cursor, required);
    if (node == nullptr)
    {
        return !required && !cursor.Diagnostics().HasErrors();
    }
    Token token;
    std::uint64_t value = 0;
    if (!RequireScalar(node, cursor, key, token)
        || !ParseUnsigned(
            token,
            std::numeric_limits<std::uint32_t>::max(),
            value,
            cursor))
    {
        return false;
    }
    output = static_cast<std::uint32_t>(value);
    return true;
}

bool ReadInt32Property(
    const SyntaxNode& block,
    std::string_view key,
    ParserCursor& cursor,
    std::int32_t& output,
    bool required 
)
{
    const SyntaxNode* node = FindUnique(block, key, cursor, required);
    if (node == nullptr)
    {
        return !required && !cursor.Diagnostics().HasErrors();
    }
    Token token;
    if (!RequireScalar(node, cursor, key, token))
    {
        return false;
    }
    std::string text(token.text);
    errno = 0;
    char* end = nullptr;
    const long long value = std::strtoll(text.c_str(), &end, 10);
    if (errno == ERANGE
        || end != text.c_str() + text.size()
        || value < std::numeric_limits<std::int32_t>::min()
        || value > std::numeric_limits<std::int32_t>::max())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.signed_integer_required",
            "expected a signed 32-bit integer",
            token.span
        );
        return false;
    }
    output = static_cast<std::int32_t>(value);
    return true;
}

bool ParseBooleanToken(
    const Token& token,
    bool& output,
    ParserCursor& cursor
)
{
    if (token.text == "yes" || token.text == "true")
    {
        output = true;
        return true;
    }
    if (token.text == "no" || token.text == "false")
    {
        output = false;
        return true;
    }
    cursor.Diagnostics().Error(
        "dillen.authoring.boolean_required",
        "expected yes/no or true/false",
        token.span
    );
    return false;
}

bool ReadBoolProperty(
    const SyntaxNode& block,
    std::string_view key,
    ParserCursor& cursor,
    bool& output,
    bool required
)
{
    const SyntaxNode* node = FindUnique(block, key, cursor, required);
    if (node == nullptr)
    {
        return !required && !cursor.Diagnostics().HasErrors();
    }
    Token token;
    return RequireScalar(node, cursor, key, token)
        && ParseBooleanToken(token, output, cursor);
}

bool ParseDoubleToken(
    const Token& token,
    double& output,
    ParserCursor& cursor
)
{
    std::string text(token.text);
    errno = 0;
    char* end = nullptr;
    output = std::strtod(text.c_str(), &end);
    if (errno == ERANGE || end != text.c_str() + text.size())
    {
        cursor.Diagnostics().Error(
            "dillen.authoring.number_required",
            "expected a numeric value",
            token.span
        );
        return false;
    }
    return true;
}

}
