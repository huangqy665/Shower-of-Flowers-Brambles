#include <algorithm>
#include <iostream>
#include <string>

#include "authoring_parser.hpp"
#include "component_schema.hpp"
#include "entity_definition_registry.hpp"
#include "parser_cursor.hpp"
#include "source_buffer.hpp"

namespace {

using namespace dillen;

template <typename Document>
bool Parse(
    std::uint32_t sourceId,
    const std::string& sourceText,
    bool (*parserFunction)(parser::ParserCursor&, parser::ParseArtifact&),
    Document& output,
    parser::DiagnosticBag& diagnostics
)
{
    const parser::SourceBuffer source(
        sourceId, "probe/source.txt", "probe/source.txt", sourceText
    );
    parser::ParserCursor cursor(source, diagnostics);
    parser::ParseArtifact artifact;
    if (!parserFunction(cursor, artifact)
        || !cursor.AtEnd() || diagnostics.HasErrors()) return false;
    const Document* document = artifact.As<Document>();
    if (!document) return false;
    output = *document;
    return true;
}

const kernel::EntityComponentDefinition* FindComponent(
    const kernel::EntityDefinition& entity,
    kernel::ComponentTypeId type
)
{
    const auto found = std::find_if(
        entity.components.begin(), entity.components.end(),
        [type](const kernel::EntityComponentDefinition& component)
        {
            return component.type == type;
        }
    );
    return found == entity.components.end() ? nullptr : &*found;
}

}

int main()
{
    parser::DiagnosticBag diagnostics;
    authoring::ComponentSchemaDocument identity;
    if (!Parse(
            801,
            R"(component_schema = {
                name = sample.identity
                version = 1
                fields = {
                    field = { name = tag kind = string required = yes }
                }
            })",
            authoring::ParseComponentSchema, identity, diagnostics))
    {
        std::cerr << "Identity Component Schema did not parse\n";
        return 1;
    }
    authoring::ComponentSchemaDocument state;
    if (!Parse(
            802,
            R"(component_schema = {
                name = sample.state
                version = 1
                fields = {
                    field = {
                        name = flags
                        kind = object
                        required = yes
                        default = { object = {} }
                    }
                    field = {
                        name = tokens
                        kind = list
                        list_element_kind = string
                        required = yes
                        default = { list = { initial } }
                    }
                }
            })",
            authoring::ParseComponentSchema, state, diagnostics))
    {
        std::cerr << "Structured Component defaults did not parse\n";
        return 2;
    }
    kernel::ComponentSchemaRegistry schemas;
    const kernel::ComponentTypeId stateType = state.value.type;
    if (schemas.Register(std::move(identity.value))
            != kernel::ComponentSchemaRegisterResult::Added
        || schemas.Register(std::move(state.value))
            != kernel::ComponentSchemaRegisterResult::Added)
    {
        std::cerr << "Structured Component Schema was rejected\n";
        return 3;
    }
    schemas.Freeze();
    authoring::EntityTableDocument table;
    if (!Parse(
            803,
            R"(entity_table = {
                entity_type = sample.actor
                name_prefix = sample.actor.
                component = {
                    type = sample.identity
                    schema_version = 1
                    columns = { tag }
                }
                component = {
                    type = sample.state
                    schema_version = 1
                    columns = {}
                }
                rows = { row = { alpha "A" } }
            })",
            authoring::ParseEntityTable, table, diagnostics)
        || table.value.size() != 1)
    {
        std::cerr << "Default-only Entity Table component did not parse\n";
        return 4;
    }
    kernel::EntityDefinitionRegistry entities;
    kernel::EntityDefinition first = table.value.front();
    first.source.sourceName = "probe";
    if (entities.Declare(std::move(first), schemas)
        != kernel::EntityDefinitionDeclareResult::Added)
    {
        std::cerr << "Default-only Entity Table component was rejected\n";
        return 5;
    }
    authoring::EntityDefinitionDocument explicitEntity;
    if (!Parse(
            804,
            R"(entity_definition = {
                name = sample.actor.beta
                entity_type = sample.actor
                components = {
                    component = {
                        type = sample.state
                        schema_version = 1
                        fields = {
                            flags = { object = { active = yes } }
                        }
                    }
                }
            })",
            authoring::ParseEntityDefinition, explicitEntity, diagnostics))
    {
        std::cerr << "Structured Entity Component field did not parse\n";
        return 6;
    }
    explicitEntity.value.source.sourceName = "probe";
    if (entities.Declare(
            std::move(explicitEntity.value), schemas)
        != kernel::EntityDefinitionDeclareResult::Added)
    {
        std::cerr << "Structured Entity Component field was rejected\n";
        return 7;
    }
    const kernel::EntityTypeId actorType = kernel::StableEntityTypeId(
        "sample.actor"
    );
    const kernel::EntityDefinition* alpha = entities.Find(
        actorType, "sample.actor.alpha"
    );
    const kernel::EntityDefinition* beta = entities.Find(
        actorType, "sample.actor.beta"
    );
    const auto* alphaState = alpha ? FindComponent(*alpha, stateType) : nullptr;
    const auto* betaState = beta ? FindComponent(*beta, stateType) : nullptr;
    if (!alphaState || !betaState
        || alphaState->fields.at("flags")
            != kernel::MechanismValue(kernel::MechanismValue::Object{})
        || betaState->fields.at("flags") != kernel::MechanismValue(
            kernel::MechanismValue::Object{{
                "active", kernel::MechanismValue(true)
            }})
        || alphaState->fields.at("tokens") != kernel::MechanismValue(
            kernel::MechanismValue::List{
                kernel::MechanismValue("initial")
            }))
    {
        std::cerr << "Structured Component values or defaults were lost\n";
        return 8;
    }
    parser::DiagnosticBag invalidDiagnostics;
    authoring::ComponentSchemaDocument invalid;
    if (Parse(
            805,
            R"(component_schema = {
                name = sample.invalid
                version = 1
                fields = {
                    field = {
                        name = flags
                        kind = object
                        default = { list = { wrong } }
                    }
                }
            })",
            authoring::ParseComponentSchema, invalid,
            invalidDiagnostics))
    {
        std::cerr << "Mismatched structured default was accepted\n";
        return 9;
    }
    bool foundTypeMismatch = false;
    for (const parser::Diagnostic& diagnostic : invalidDiagnostics.All())
    {
        foundTypeMismatch = foundTypeMismatch
            || diagnostic.code == "dillen.authoring.typed_value_invalid";
    }
    if (!foundTypeMismatch)
    {
        std::cerr << "Structured default mismatch lost its diagnostic\n";
        return 10;
    }
    parser::DiagnosticBag requiredDiagnostics;
    authoring::ComponentSchemaDocument required;
    if (!Parse(
            806,
            R"(component_schema = {
                name = sample.required
                version = 1
                fields = {
                    field = { name = value kind = integer required = yes }
                }
            })",
            authoring::ParseComponentSchema, required,
            requiredDiagnostics))
    {
        std::cerr << "Required Component Schema did not parse\n";
        return 11;
    }
    kernel::ComponentSchemaRegistry requiredSchemas;
    if (requiredSchemas.Register(std::move(required.value))
        != kernel::ComponentSchemaRegisterResult::Added)
    {
        std::cerr << "Required Component Schema was rejected\n";
        return 12;
    }
    requiredSchemas.Freeze();
    kernel::EntityDefinition missing = table.value.front();
    missing.id = kernel::StableEntityDefinitionId(
        actorType, "sample.actor.missing"
    );
    missing.canonicalName = "sample.actor.missing";
    missing.source.sourceName = "probe";
    missing.components.clear();
    missing.components.push_back({
        kernel::StableComponentTypeId("sample.required"), 1, {}
    });
    if (entities.Declare(std::move(missing), requiredSchemas)
        != kernel::EntityDefinitionDeclareResult::RequiredFieldMissing)
    {
        std::cerr << "Default-only Component hid a missing required field\n";
        return 13;
    }
    std::cout << "Structured Component authoring probe: passed\n";
    return 0;
}
