#pragma once

#include <string_view>

#include "source_buffer.hpp"
#include "syntax_document.hpp"

namespace dillen::parser {

using TokenKind = syntax::TokenKind;
using RelationOperator = syntax::RelationOperator;
using Token = syntax::Token;

enum class ScalarKind
{
    NotScalar,
    Identifier,
    String,
    Number,
    Date
};

ScalarKind ClassifyScalarToken(const Token& token);

bool IsScalarToken(TokenKind kind) noexcept;
bool IsRelationToken(TokenKind kind) noexcept;

std::string_view TokenKindName(TokenKind kind) noexcept;
std::string_view TokenKindName(const Token& token);

Token ConvertSyntaxToken(const syntax::Token& token) noexcept;
SourceSpan ConvertSyntaxSpan(const syntax::SourceSpan& span) noexcept;

}
