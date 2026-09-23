#include "building_definition_parser.hpp"

#include <string>
#include <unordered_map>
#include <utility>

namespace dillen::parser::hoi3 {

namespace {

bool ExpectAssignment(
    ParserCursor& cursor,
    const Token& key
)
{
    RelationOperator relation;
    if (!cursor.ReadRelation(relation))
    {
        return false;
    }
    if (relation != RelationOperator::Assign)
    {
        cursor.Diagnostics().Error(
            "hoi3.building.expected_assignment",
            "building definitions must use '='",
            key.span
        );
        return false;
    }
    return true;
}

}

bool ParseBuildingDefinitions(
    ParserCursor& cursor,
    ParseArtifact& artifact
)
{
    BuildingDefinitionDocument document;
    std::unordered_map<std::string, SourceSpan> names;
    while (!cursor.AtEnd())
    {
        Token name;
        if (!cursor.ReadKey(name))
        {
            return false;
        }
        if (name.kind != TokenKind::Identifier)
        {
            cursor.Diagnostics().Error(
                "hoi3.building.name_invalid",
                "building name must be an identifier",
                name.span
            );
            return false;
        }
        if (!ExpectAssignment(cursor, name)
            || !cursor.Expect(
                TokenKind::LeftBrace,
                nullptr,
                "for building definition"))
        {
            return false;
        }

        const auto nameResult = names.emplace(
            std::string(name.text),
            name.span
        );
        if (!nameResult.second)
        {
            cursor.Diagnostics().Error(
                "hoi3.building.name_duplicate",
                "duplicate building name; first declared on line "
                    + std::to_string(nameResult.first->second.begin.line),
                name.span
            );
            return false;
        }

        BuildingDefinitionDeclaration declaration;
        declaration.name = std::string(name.text);
        declaration.nameSpan = name.span;
        std::unordered_map<std::string, SourceSpan> keys;
        while (!cursor.ConsumeIf(TokenKind::RightBrace))
        {
            if (cursor.AtEnd())
            {
                cursor.Diagnostics().Error(
                    "hoi3.building.unterminated",
                    "unexpected end of file in building definition",
                    name.span
                );
                return false;
            }
            Token key;
            if (!cursor.ReadKey(key))
            {
                return false;
            }
            if (key.kind != TokenKind::Identifier)
            {
                cursor.Diagnostics().Error(
                    "hoi3.building.field_key_invalid",
                    "building field name must be an identifier",
                    key.span
                );
                return false;
            }
            // A repeated key inside one building would make the entry's value
            // depend on which occurrence won. The corpus does not do this;
            // rejecting it keeps that from becoming a silent last-wins rule.
            const auto keyResult = keys.emplace(
                std::string(key.text),
                key.span
            );
            if (!keyResult.second)
            {
                cursor.Diagnostics().Error(
                    "hoi3.building.field_duplicate",
                    "duplicate building field '" + std::string(key.text)
                        + "'; first declared on line "
                        + std::to_string(keyResult.first->second.begin.line),
                    key.span
                );
                return false;
            }
            if (!ExpectAssignment(cursor, key))
            {
                return false;
            }
            Token value;
            if (!cursor.ReadScalar(value))
            {
                return false;
            }
            // Nested blocks are not part of this file's shape. Saying so is
            // better than half-reading one: a building whose payload is a
            // block means the corpus grew a form this slice does not model,
            // and that has to be a build failure rather than lost data.
            if (value.kind != TokenKind::Identifier
                && value.kind != TokenKind::Number
                && value.kind != TokenKind::String)
            {
                cursor.Diagnostics().Error(
                    "hoi3.building.field_value_invalid",
                    "building field '" + std::string(key.text)
                        + "' must be a scalar",
                    value.span
                );
                return false;
            }
            BuildingFieldDeclaration field;
            field.key = std::string(key.text);
            field.value = std::string(value.text);
            field.valueKind = value.kind;
            field.keySpan = key.span;
            field.valueSpan = value.span;
            declaration.fields.push_back(std::move(field));
        }
        if (declaration.fields.empty())
        {
            cursor.Diagnostics().Error(
                "hoi3.building.field_set_empty",
                "building definition must declare at least one field",
                name.span
            );
            return false;
        }
        document.declarations.push_back(std::move(declaration));
    }

    if (document.declarations.empty())
    {
        cursor.Diagnostics().Error(
            "hoi3.building.document_empty",
            "common/buildings.txt contains no building definitions"
        );
        return false;
    }
    artifact.value = std::move(document);
    return true;
}

}
