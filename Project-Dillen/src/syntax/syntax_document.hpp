#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <utility>
#include "source_provenance.hpp"

namespace dillen::syntax {

using SourceId = source::SourceId;
using SourceLocation = source::SourceLocation;
using SourceSpan = source::SourceSpan;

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

    Node() = default;
    Node(const Node&) = delete;
    Node& operator=(const Node&) = delete;

    Node(Node&& other) noexcept
        : kind(other.kind),
          scalar(other.scalar),
          entries(std::move(other.entries)),
          span(other.span)
    {
    }

    Node& operator=(Node&& other) noexcept
    {
        if (this != &other)
        {
            ReleaseChildren();
            kind = other.kind;
            scalar = other.scalar;
            entries = std::move(other.entries);
            span = other.span;
        }
        return *this;
    }

    ~Node() noexcept
    {
        ReleaseChildren();
    }

private:
    // Temporary intrusive work list, used only while destroying a tree.
    // No heap allocations and no recursion in the destruction path.
    Node* destructionNext_ = nullptr;

    void ReleaseChildren() noexcept
    {
        Node* pending = nullptr;
        const auto detach = [&pending](Node& parent) noexcept
        {
            for (Entry& entry : parent.entries)
            {
                Node* child = entry.value.release();
                if (child != nullptr)
                {
                    child->destructionNext_ = pending;
                    pending = child;
                }
            }
            parent.entries.clear();
        };

        detach(*this);
        while (pending != nullptr)
        {
            Node* current = pending;
            pending = current->destructionNext_;
            current->destructionNext_ = nullptr;
            detach(*current);
            delete current; // current->entries is already empty
        }
    }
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
