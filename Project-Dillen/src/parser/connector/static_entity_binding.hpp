#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "component_schema.hpp"
#include "diagnostic.hpp"
#include "entity_definition.hpp"
#include "relation_definition.hpp"
#include "source_buffer.hpp"
#include "static_definition.hpp"
#include "static_definition_schema.hpp"

namespace dillen::authoring {

struct StaticEntityFieldBinding
{
    std::string target;
    std::string sourceField;
    std::uint32_t packedBits = 0;
    bool omitMissing = false;
    parser::SourceSpan sourceSpan;
    bool sourceDefinition = false;
};

struct StaticEntityComponentBinding
{
    std::string typeName;
    std::uint32_t schemaVersion = 0;
    std::vector<StaticEntityFieldBinding> fields;
    parser::SourceSpan sourceSpan;
};

struct StaticEntityTableBinding
{
    std::string staticTypeName;
    std::string staticPackageName;
    std::uint32_t staticSchemaVersion = 0;
    std::string identityField;
    std::string matchField;
    std::string matchValue;
    std::string entityTypeName;
    std::string namePrefix;
    std::vector<StaticEntityComponentBinding> components;
    parser::SourceSpan sourceSpan;
    std::string identityEncoding;
};

bool BindStaticEntityTable(
    const StaticEntityTableBinding& binding,
    const std::vector<const kernel::StaticDefinition*>& definitions,
    const kernel::StaticDefinitionSchema& sourceSchema,
    const kernel::ComponentSchemaRegistry& schemas,
    std::vector<kernel::EntityDefinition>& output,
    parser::DiagnosticBag& diagnostics
);

struct StaticRelationTableBinding
{
    std::string staticTypeName;
    std::string staticPackageName;
    std::uint32_t staticSchemaVersion = 0;
    std::string identityField;
    std::string membersField;
    std::string relationName;
    std::uint32_t schemaVersion = 0;
    std::string namePrefix;
    std::string sourceTypeName;
    std::string targetTypeName;
    std::string sourcePrefix;
    std::string targetPrefix;
    parser::SourceSpan sourceSpan;
    std::string sourceIdentityEncoding;
    std::string repeatedSources;
    std::string matchField;
    std::string matchValue;
};

bool BindStaticRelationTable(
    const StaticRelationTableBinding& binding,
    const std::vector<const kernel::StaticDefinition*>& definitions,
    const kernel::StaticDefinitionSchema& schema,
    std::vector<kernel::RelationDefinition>& output,
    parser::DiagnosticBag& diagnostics
);

}
