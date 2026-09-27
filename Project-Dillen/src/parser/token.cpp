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

TokenKind ConvertKind(const syntax::Token& token)
{
    switch (token.kind)
    {
    case syntax::TokenKind::End: return TokenKind::End;
    case syntax::TokenKind::QuotedString: return TokenKind::String;
    case syntax::TokenKind::LeftBrace: return TokenKind::LeftBrace;
    case syntax::TokenKind::RightBrace: return TokenKind::RightBrace;
    case syntax::TokenKind::Equals: return TokenKind::Equals;
    case syntax::TokenKind::Less: return TokenKind::Less;
    case syntax::TokenKind::LessEqual: return TokenKind::LessEqual;
    case syntax::TokenKind::Greater: return TokenKind::Greater;
    case syntax::TokenKind::GreaterEqual: return TokenKind::GreaterEqual;
    case syntax::TokenKind::NotEqual: return TokenKind::NotEqual;
    case syntax::TokenKind::Invalid: return TokenKind::Invalid;
    case syntax::TokenKind::BareScalar:
        if (IsDate(token.text))
        {
            return TokenKind::Date;
        }
        if (IsNumber(token.text))
        {
            return TokenKind::Number;
        }
        return TokenKind::Identifier;
    }
    return TokenKind::Invalid;
}

}

bool IsScalarToken(TokenKind kind) noexcept
{
    return kind == TokenKind::Identifier
        || kind == TokenKind::String
        || kind == TokenKind::Number
        || kind == TokenKind::Date;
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
    case TokenKind::End: return "end of file";
    case TokenKind::Identifier: return "identifier";
    case TokenKind::String: return "string";
    case TokenKind::Number: return "number";
    case TokenKind::Date: return "date";
    case TokenKind::LeftBrace: return "'{'";
    case TokenKind::RightBrace: return "'}'";
    case TokenKind::Equals: return "'='";
    case TokenKind::Less: return "'<'";
    case TokenKind::LessEqual: return "'<='";
    case TokenKind::Greater: return "'>'";
    case TokenKind::GreaterEqual: return "'>='";
    case TokenKind::NotEqual: return "'!='";
    case TokenKind::Invalid: return "invalid token";
    }
    return "unknown token";
}

Token ConvertSyntaxToken(const syntax::Token& token)
{
    return {
        ConvertKind(token),
        token.text,
        ConvertSyntaxSpan(token.span)
    };
}

SourceSpan ConvertSyntaxSpan(const syntax::SourceSpan& span) noexcept
{
    return {
        {
            span.begin.source,
            span.begin.offset,
            span.begin.line,
            span.begin.column
        },
        {
            span.end.source,
            span.end.offset,
            span.end.line,
            span.end.column
        }
    };
}

}
