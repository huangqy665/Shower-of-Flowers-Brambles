#pragma once

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

#include "parser_cursor.hpp"

namespace dillen::frontend {

struct NamedCoordinate
{
    std::string_view owner;
    std::string_view name;
    double horizontal;
    double vertical;
};

std::vector<NamedCoordinate> ParseNamedCoordinates(std::string_view text, std::string_view group);

struct SyntaxNode
{
    bool block = false;
    parser::Token scalar;
    parser::SourceSpan span;
    std::vector<SyntaxNode> values;
    std::vector<parser::Token> keys;
    std::vector<parser::Token> items;
};

//This header file defines the frontend syntax binding layer and typed configuration/property reading helper 
//interfaces under the dillen::frontend namespace. 
//Its main job is to convert the underlying syntax 
//tree (syntax::Node) and parser cursor (parser::ParserCursor) 
//into more easily verifiable structured nodes, and to uniformly 
//extract and validate strongly-typed fields (strings, integers, booleans, floats) 
//while reporting error messages.
struct ParsedRoot
{
    parser::Token keyword;
    SyntaxNode body;
};

bool BindNode(
    const syntax::Node& source,
    SyntaxNode& output,
    parser::ParserCursor& cursor
);

bool ParseRoot(
    parser::ParserCursor& cursor,
    ParsedRoot& output
);

bool IsKeyAllowed(
    std::string_view key,
    std::initializer_list<std::string_view> allowed
);

bool RejectUnknown(
    const SyntaxNode& block,
    std::initializer_list<std::string_view> allowed,
    parser::ParserCursor& cursor,
    std::string_view context
);

std::vector<std::size_t> FindAll(
    const SyntaxNode& block,
    std::string_view key
);

const SyntaxNode* FindUnique(
    const SyntaxNode& block,
    std::string_view key,
    parser::ParserCursor& cursor,
    bool required
);

bool RequireScalar(
    const SyntaxNode* node,
    parser::ParserCursor& cursor,
    std::string_view property,
    parser::Token& output
);

bool ReadStringProperty(
    const SyntaxNode& block,
    std::string_view key,
    parser::ParserCursor& cursor,
    std::string& output,
    bool required = true
);

bool ParseUnsigned(
    const parser::Token& token,
    std::uint64_t maximum,
    std::uint64_t& output,
    parser::ParserCursor& cursor
);

bool ReadUInt32Property(
    const SyntaxNode& block,
    std::string_view key,
    parser::ParserCursor& cursor,
    std::uint32_t& output,
    bool required = true
);

bool ReadInt32Property(
    const SyntaxNode& block,
    std::string_view key,
    parser::ParserCursor& cursor,
    std::int32_t& output,
    bool required = true
);

bool ParseBooleanToken(
    const parser::Token& token,
    bool& output,
    parser::ParserCursor& cursor
);

bool ReadBoolProperty(
    const SyntaxNode& block,
    std::string_view key,
    parser::ParserCursor& cursor,
    bool& output,
    bool required = true
);

bool ParseDoubleToken(
    const parser::Token& token,
    double& output,
    parser::ParserCursor& cursor
);

}
