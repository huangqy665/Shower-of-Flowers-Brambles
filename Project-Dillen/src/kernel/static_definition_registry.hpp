#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "static_definition.hpp"
#include "static_definition_schema.hpp"

namespace dillen::kernel {

enum class StaticDefinitionDeclareResult
{
    Added,
    InvalidDefinition,
    SchemasNotFrozen,
    SchemaMissing,
    UnknownField,
    FieldValueInvalid,
    RequiredFieldMissing,
    DuplicateDefinition,
    IdCollision,
    Frozen
};

enum class StaticDefinitionFreezeIssueCode
{
    ReferenceMissing,
    ReferenceTypeMismatch
};

struct StaticDefinitionFreezeIssue
{
    StaticDefinitionFreezeIssueCode code =
        StaticDefinitionFreezeIssueCode::ReferenceMissing;
    StaticDefinitionId definition;
    std::string fieldPath;
    StaticDefinitionId target;
};

struct StaticDefinitionFreezeReport
{
    std::vector<StaticDefinitionFreezeIssue> issues;

    bool Success() const noexcept;
};

class StaticDefinitionRegistry
{
public:
    StaticDefinitionDeclareResult Declare(
        StaticDefinition definition,
        const StaticDefinitionSchemaRegistry& schemas
    );
    void Clear();
    bool Freeze(StaticDefinitionFreezeReport& report);
    bool IsFrozen() const noexcept;
    std::size_t Size() const noexcept;
    const StaticDefinition* Find(StaticDefinitionId id) const;
    const StaticDefinition* Find(
        StaticDefinitionTypeId type,
        std::string_view canonicalName
    ) const;
    const StaticDefinition* Resolve(
        const MechanismReference& reference
    ) const;
    const std::vector<StaticDefinition>& All() const noexcept;

private:
    friend struct InitializationAccess;
    void RebuildIndex();

    std::vector<StaticDefinition> definitions_;
    std::map<StaticDefinitionId, std::size_t> indexById_;
    bool frozen_ = false;
};

}
