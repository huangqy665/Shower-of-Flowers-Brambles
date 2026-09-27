#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace dillen::syntax {

using SourceId = std::uint32_t;

struct SourceLocation
{
    SourceId source = 0;
    std::size_t offset = 0;
    std::uint32_t line = 1;
    std::uint32_t column = 1;
};

struct SourceSpan
{
    SourceLocation begin;
    SourceLocation end;
};

enum class TokenKind
{
    End,
    BareScalar,
    QuotedString,
    LeftBrace,
    RightBrace,
    Equals,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    NotEqual,
    Invalid
};

enum class RelationOperator
{
    Assign,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
    NotEqual
};

struct Token
{
    TokenKind kind = TokenKind::End;
    std::string_view text;
    SourceSpan span;
};

enum class NodeKind
{
    Scalar,
    Block
};

struct Node;

struct Entry
{
    std::optional<Token> key;
    std::optional<RelationOperator> relation;
    std::unique_ptr<Node> value;
    SourceSpan span;
};

struct Node
{
    NodeKind kind = NodeKind::Scalar;
    Token scalar;
    std::vector<Entry> entries;
    SourceSpan span;
};

struct Document
{
    Node root;
    std::vector<Token> tokens;
};

struct Diagnostic
{
    std::string code;
    std::string message;
    SourceSpan span;
};

struct ParseResult
{
    Document document;
    std::vector<Diagnostic> diagnostics;

    bool Succeeded() const noexcept
    {
        return diagnostics.empty();
    }
};

}
