#include "token.hpp"

#include <cctype>
#include <cstdlib>
#include <string>

namespace dillen::parser {

namespace {

bool IsNumber(std::string_view text)
{
    if (text.empty())
    {
        return false;
    }

    std::string value(text);
    char* end = nullptr;
    std::strtod(value.c_str(), &end);

    return end == value.c_str() + value.size();
}

bool IsDate(std::string_view text)
{
    int componentCount = 0;
    bool hasDigit = false;

    for (char character : text)
    {
        if (std::isdigit(static_cast<unsigned char>(character)))
        {
            hasDigit = true;
            continue;
        }

        if (character != '.' || !hasDigit || componentCount >= 2)
        {
            return false;
        }

        ++componentCount;
        hasDigit = false;
    }

    return componentCount == 2 && hasDigit;
}

}

ScalarKind ClassifyScalarToken(const Token& token)
{
    if (token.kind == TokenKind::QuotedString)
    {
        return ScalarKind::String;
    }

    if (token.kind != TokenKind::BareScalar)
    {
        return ScalarKind::NotScalar;
    }
    if (IsDate(token.text))
    {
        return ScalarKind::Date;
    }

    if (IsNumber(token.text))
    {
        return ScalarKind::Number;
    }

    return ScalarKind::Identifier;
}

bool IsScalarToken(TokenKind kind) noexcept
{
    return kind == TokenKind::BareScalar
        || kind == TokenKind::QuotedString;
}

bool IsRelationToken(TokenKind kind) noexcept
{
    return kind == TokenKind::Equals
        || kind == TokenKind::Less
        || kind == TokenKind::LessEqual
        || kind == TokenKind::Greater
        || kind == TokenKind::GreaterEqual
        || kind == TokenKind::NotEqual;
}

std::string_view TokenKindName(TokenKind kind) noexcept
{
    switch (kind)
    {
    case TokenKind::End:          return "end of file";
    case TokenKind::BareScalar:   return "scalar";
    case TokenKind::QuotedString: return "string";
    case TokenKind::LeftBrace:    return "'{'";
    case TokenKind::RightBrace:   return "'}'";
    case TokenKind::Equals:       return "'='";
    case TokenKind::Less:         return "'<'";
    case TokenKind::LessEqual:    return "'<='";
    case TokenKind::Greater:      return "'>'";
    case TokenKind::GreaterEqual: return "'>='";
    case TokenKind::NotEqual:     return "'!='";
    case TokenKind::Invalid:      return "invalid token";
    }

    return "unknown token";
}

std::string_view TokenKindName(const Token& token)
{
    switch (ClassifyScalarToken(token))
    {
    case ScalarKind::Identifier: return "identifier";
    case ScalarKind::String:     return "string";
    case ScalarKind::Number:     return "number";
    case ScalarKind::Date:       return "date";
    case ScalarKind::NotScalar:  return TokenKindName(token.kind);
    }

    return TokenKindName(token.kind);
}

Token ConvertSyntaxToken(const syntax::Token& token) noexcept
{
    return token;
}

SourceSpan ConvertSyntaxSpan(const syntax::SourceSpan& span) noexcept
{
    return span;
}

}
