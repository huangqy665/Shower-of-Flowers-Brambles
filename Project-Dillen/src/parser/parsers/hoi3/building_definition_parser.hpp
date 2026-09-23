#pragma once

#include <string>
#include <vector>

#include "building_definition_slice.hpp"
#include "parse_result.hpp"
#include "parser_cursor.hpp"

namespace dillen::parser::hoi3 {

// One `key = value` pair inside one building block, kept as written.
//
// The parser does not decide which keys are meaningful: it reads the pairs the
// file contains and hands them on with their spans. Classifying them is the
// slice's job, which is what lets an unknown key be reported against the line
// it is on rather than silently dropped here.
struct BuildingFieldDeclaration
{
    std::string key;
    std::string value;
    TokenKind valueKind = TokenKind::Identifier;
    SourceSpan keySpan;
    SourceSpan valueSpan;
};

struct BuildingDefinitionDeclaration
{
    std::string name;
    SourceSpan nameSpan;
    std::vector<BuildingFieldDeclaration> fields;
};

struct BuildingDefinitionDocument
{
    std::vector<BuildingDefinitionDeclaration> declarations;
};

bool ParseBuildingDefinitions(
    ParserCursor& cursor,
    ParseArtifact& artifact
);

}
